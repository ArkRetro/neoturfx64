#!/usr/bin/env python3
"""Overlays of the recompiled 68000 code on the N64 (docs/CPU.md,
"Superposiciones"): the cold chunks of tools/recomp68k.py --ovl-dir, one
object per group (build/cpu/ovl/ovl_NNN.o, compiled -G0), stay in the
cartridge. Group g runs in the window GROUPS (the generator's groups.txt:
group, window, ...) gives it, one of the N windows of W bytes of
recomp_ovl_windows in the main program's bss (src/cpu_main.c), and is linked
at that window's address against the main program's symbols (--just-symbols), since
its label tables (labs_) hold absolute addresses. Its entry ovl_NNN_entry is
first in the image.

  link_cpu_overlays.py cfg OUT.h N EXTERNS OBJ...
                                                 window size W: the largest
                                                 group linked alone, 4 KB up;
                                                 EXTERNS (a,b,...) must be what
                                                 the groups leave undefined
  link_cpu_overlays.py link ELF GROUPS OUT.bin OBJ...
                                                 link every group at its
                                                 window and pack them
  link_cpu_overlays.py externs OBJ...            symbols the groups need from
                                                 the main program

--window-bytes W: windows of W bytes; a group bigger than that takes as many
windows as its image needs from its own on (moved down to the last ones that
hold it), the runtime working them out from ovl.bin's table.

The native code's overlays (tools/native68k.py --ovl-dir, docs/CPU.md 10) use
the same format with options ahead of the command: --prefix NAT_OVL (the
header's macros), --sym nat_ovl_windows (the windows' array), --cfg PATH (the
header, for link); EXTERNS @FILE.externs writes the symbols the groups need
as a linker script of EXTERN()s for the main link (libdragon's n64.mk takes a
.externs prerequisite as -T) in place of checking a list. Every group must
reach the main program through what --no-call allows only: no jal (R_MIPS_26)
to an undefined symbol matching that regex (the calls that can load another group into
the window must go through the trampolines, tools/recomp/native_rt.h).

ovl.bin (big endian): 'KOVL', count, N, W, then per group (offset, bytes,
window), then the images, 16-byte aligned."""
import os, re, struct, subprocess, sys, tempfile
from pathlib import Path

B = Path(os.environ.get('N64_INST', '/workspace/toolchains/package/opt/libdragon')) / 'bin' / 'mips64-elf-'
SCRIPT = """ENTRY({entry})
SECTIONS {{
  . = 0xffffffff{addr:08x};
  .ovl : {{
    *(.text.ovlentry)
    *(.text .text.*)
    *(.rodata .rodata.* .rodata1)
    *(.data .data.* .sdata .sdata.*)
    *(.sbss .sbss.* .bss .bss.* COMMON)
  }}
  /DISCARD/ : {{ *(.MIPS.abiflags) *(.reginfo) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug.*) *(.eh_frame) *(.debug*) }}
}}
"""


def gid(obj):
    return int(re.search(r'ovl_(\d+)\.o$', str(obj)).group(1))


def link_one(obj, addr, out, syms=None):
    g = gid(obj)
    with tempfile.TemporaryDirectory() as td:
        ld = Path(td) / 'ovl.ld'
        ld.write_text(SCRIPT.format(entry=f'ovl_{g:03d}_entry', addr=addr))
        cmd = [f'{B}ld', '-T', str(ld), '-o', str(out), str(obj)]
        cmd += [f'--just-symbols={syms}'] if syms else ['--unresolved-symbols=ignore-all', '--noinhibit-exec']
        subprocess.run(cmd, check=True, stderr=None if syms else subprocess.DEVNULL)
        if syms:   # the entry must be the first byte of the window
            nm = subprocess.run([f'{B}nm', str(out)], check=True, capture_output=True, text=True).stdout
            ea = int(re.search(rf'^([0-9a-f]+) T ovl_{g:03d}_entry$', nm, re.M).group(1), 16) & 0xffffffff
            if ea != addr: sys.exit(f'ovl_{g:03d}: entry at {ea:#x}, window at {addr:#x}')
        binf = Path(td) / 'ovl.bin'
        subprocess.run([f'{B}objcopy', '-O', 'binary', '-j', '.ovl', str(out), str(binf)], check=True)
        return binf.read_bytes()


OPT = {'prefix': 'RECOMP_OVL', 'sym': 'recomp_ovl_windows', 'cfg': None, 'no-call': None, 'window-bytes': None}


def no_calls(objs):
    """no jal from a group to what --no-call names"""
    bad = re.compile(OPT['no-call'])
    for o in objs:
        rel = subprocess.run([f'{B}objdump', '-r', str(o)], check=True, capture_output=True, text=True).stdout
        und = {l.split()[-1] for l in subprocess.run([f'{B}nm', '-u', str(o)], check=True, capture_output=True,
                                                    text=True).stdout.splitlines() if l.strip()}
        for ln in rel.splitlines():
            f = ln.split()
            if len(f) == 3 and f[1] == 'R_MIPS_26' and f[2] in und and bad.fullmatch(f[2]):
                sys.exit(f'{o}: a direct call to {f[2]}')


def main():
    while sys.argv[1].startswith('--'):
        OPT[sys.argv[1][2:]] = sys.argv[2]; del sys.argv[1:3]
    P = OPT['prefix']
    cmd = sys.argv[1]
    if cmd == 'externs':
        nm = subprocess.run([f'{B}nm', '-u'] + sys.argv[2:], check=True, capture_output=True, text=True).stdout
        print(' '.join(sorted({l.split()[-1] for l in nm.splitlines() if l.strip().startswith('U ')})))
        return
    if cmd == 'cfg':
        out, n, want, objs = Path(sys.argv[2]), int(sys.argv[3]), sys.argv[4], sorted(sys.argv[5:], key=gid)
        nm = subprocess.run([f'{B}nm', '-u'] + objs, check=True, capture_output=True, text=True).stdout
        need = sorted({l.split()[-1] for l in nm.splitlines() if l.strip().startswith('U ')})
        if want.startswith('@'):              # the main link keeps these (EXTERN)
            Path(want[1:]).write_text(''.join(f'EXTERN({x})\n' for x in need))
        elif need != sorted(want.split(',')):   # the main link keeps these (--undefined)
            sys.exit(f'the groups need {",".join(need)}, CPU_OVL_EXTERNS has {want}')
        if OPT['no-call']: no_calls(objs)
        if OPT['window-bytes']: w = int(OPT['window-bytes'])
        else:
            with tempfile.TemporaryDirectory() as td:
                w = max(len(link_one(o, 0x80000000, Path(td) / 'x.elf')) for o in objs)
            w = (w + 4095) & ~4095
        out.write_text(f'/* tools/link_cpu_overlays.py cfg: {len(objs)} groups */\n'
                       f'#define {P}_WINDOWS {n}\n#define {P}_WINDOW_BYTES {w}\n')
        print(f'{out}: {len(objs)} groups, {n} windows of {w} bytes')
        return
    if cmd == 'link':
        elf, groups, out, objs = Path(sys.argv[2]), Path(sys.argv[3]), Path(sys.argv[4]), sorted(sys.argv[5:], key=gid)
        win = {int(l.split()[0]): int(l.split()[1]) for l in groups.read_text().splitlines() if l.strip()}
        cfg = Path(OPT['cfg']) if OPT['cfg'] else Path(elf).parent / 'cpu' / 'ovl_cfg.h'
        t = cfg.read_text()
        n = int(re.search(rf'{P}_WINDOWS (\d+)', t).group(1)); w = int(re.search(rf'{P}_WINDOW_BYTES (\d+)', t).group(1))
        nm = subprocess.run([f'{B}nm', str(elf)], check=True, capture_output=True, text=True).stdout
        base = int(re.search(rf'^([0-9a-f]+) [bBdD] {OPT["sym"]}$', nm, re.M).group(1), 16) & 0xffffffff
        if [gid(o) for o in objs] != list(range(len(objs))) or sorted(win) != list(range(len(objs))): sys.exit('groups are not 0..n-1')
        if max(win.values()) >= n: sys.exit(f'{groups}: a window beyond the {n} of {cfg}')
        imgs = []
        with tempfile.TemporaryDirectory() as td:
            for o in objs:
                g = gid(o)
                img = link_one(o, base + win[g] * w, Path(td) / f'{g}.elf', syms=elf)
                k = (len(img) + w - 1) // w
                if k > 1 and not OPT['window-bytes']: sys.exit(f'ovl_{g:03d}: {len(img)} bytes, window {w}')
                if k > n: sys.exit(f'ovl_{g:03d}: {len(img)} bytes, more than the {n} windows of {w}')
                if win[g] + k > n:   # a group over k windows: the last k at most
                    win[g] = n - k
                    img = link_one(o, base + win[g] * w, Path(td) / f'{g}.elf', syms=elf)
                imgs.append(img + b'\0' * (-len(img) % 16))
        head = 16 + 12 * len(imgs); head += -head % 16
        blob = bytearray(b'KOVL' + struct.pack('>III', len(imgs), n, w))
        off = head
        for g, img in enumerate(imgs): blob += struct.pack('>III', off, len(img), win[g]); off += len(img)
        blob += b'\0' * (head - len(blob))
        for img in imgs: blob += img
        out.write_bytes(bytes(blob))
        print(f'{out}: {len(imgs)} groups, {sum(map(len, imgs))} bytes, {n} windows of {w} bytes at {base:#x}')
        return
    sys.exit(__doc__)


if __name__ == '__main__':
    main()
