#!/usr/bin/env python3
"""Where the VR4300 spends the steady combat: the sampling profile of the
bench cartridge built with CPU_BENCH_FLAGS=-DCPU_PROF (src/cpu_main.c), read
from the ares log ("KOF PROF addr n" lines, 16-byte buckets of EPC), mapped
to the symbols of the ELF and of the overlay groups resident in each window
at the end ("KOF PROFWIN w g addr"; the group is linked again at its window,
as tools/link_cpu_overlays.py does).

  cpu_prof.py LOG ELF OVL_OBJ_DIR [TOP]

Prints the share per symbol (top TOP), per kind of symbol (recompiled chunk
of the main program, chunk of an overlay, runtime helper, hardware layer,
dispatch, libdragon...) and, for the chunks, the share per 68000 address
range is left to the caller (chunk names carry their first PC)."""
import collections, os, re, subprocess, sys, tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
import link_cpu_overlays as lco

B = lco.B


def symbols(elf):
    out = subprocess.run([f'{B}nm', '-n', '-S', '--defined-only', str(elf)], check=True, capture_output=True, text=True).stdout
    syms = []
    for l in out.splitlines():
        f = l.split()
        if len(f) == 4 and f[2].lower() in 'tw':
            syms.append((int(f[0], 16) & 0xffffffff, int(f[1], 16), f[3]))
        elif len(f) == 3 and f[1].lower() in 'tw':
            syms.append((int(f[0], 16) & 0xffffffff, 0, f[2]))
    syms.sort()
    return syms


def kind(name):
    if re.match(r'c_[0-9A-F]{6}', name): return 'chunk (main program)'
    if name.startswith('ovl:'): return 'chunk (overlay)'
    if name in ('recomp_step', 'recomp_find', 'recomp_ovl_call') or name.startswith('ovl_') : return 'dispatch / chunk entry'
    if name in ('mr8', 'mr16', 'mw8', 'mw16', 'mr32', 'mw32', 'read16', 'write16', 'access_begin') or name.startswith('neo_bus'): return 'memory access (neo_hw)'
    if name.startswith('f_') or name.startswith('cyc_') or name in ('push16', 'push32', 'pop16', 'pop32', 'get_sr', 'set_sr', 'set_ccr'): return 'runtime helpers (flags, stack)'
    if name.startswith('recomp_irq_poll') or name.startswith('neo_') or name.startswith('sched_') or name in ('raise_until', 'rearm', 'rearm_at', 'aa_until'): return 'hardware layer / interrupt poll'
    return 'other (' + name + ')'


def main():
    log, elf, objdir = sys.argv[1], sys.argv[2], Path(sys.argv[3])
    top = int(sys.argv[4]) if len(sys.argv) > 4 else 40
    hist = collections.Counter(); wins = []; total = other = 0
    for l in open(log, errors='replace'):
        m = re.search(r'KOF PROF ([0-9a-f]{8}) (\d+)', l)
        if m: hist[int(m.group(1), 16)] += int(m.group(2)); continue
        m = re.search(r'KOF PROFWIN (\d+) (-?\d+) ([0-9a-f]{8})', l)
        if m: wins.append((int(m.group(1)), int(m.group(2)), int(m.group(3), 16))); continue
        m = re.search(r'KOF PROFSTART us=(\d+) total=(\d+) other=(\d+)', l)
        if m: total, other = int(m.group(2)), int(m.group(3))
    syms = symbols(elf)
    with tempfile.TemporaryDirectory() as td:
        for w, g, addr in wins:
            if g < 0: continue
            o = objdir / f'ovl_{g:03d}.o'
            lco.link_one(o, addr, Path(td) / f'{g}.elf', syms=elf)
            for a, sz, n in symbols(Path(td) / f'{g}.elf'):
                if a >= addr: syms.append((a, sz, 'ovl:' + n))
    syms.sort()
    starts = [s[0] for s in syms]
    import bisect
    per = collections.Counter()
    for a, n in hist.items():
        i = bisect.bisect_right(starts, a) - 1
        name = syms[i][2] if i >= 0 else '?'
        if i >= 0 and syms[i][1] and a >= syms[i][0] + syms[i][1]: name = 'after ' + name
        per[name] += n
    s = sum(per.values())
    print(f'samples {total} ({s} mapped, {other} outside the first 4 MB)')
    kinds = collections.Counter()
    for n, c in per.items(): kinds[kind(n) if not kind(n).startswith('other') else 'other'] += c
    for k, c in kinds.most_common(): print(f'{100.0 * c / s:6.2f}%  {k}')
    print()
    for n, c in per.most_common(top): print(f'{100.0 * c / s:6.2f}%  {n}')


if __name__ == '__main__':
    main()
