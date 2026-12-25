#!/usr/bin/env python3
"""Keeps a chain capture (tools/mame/capture_chain*.lua) small while MAME writes it, and unpacks it again.

  cap_compact.py pack DIR [--pid PID] [--chunk 500]
      while process PID runs (MAME), every few seconds moves each finished block of CHUNK interrupts
      (e{n}_ram.bin, e{n}_sram.bin, e{n}_bank.bin, e{n}_vec.bin for n in [k*CHUNK, (k+1)*CHUNK)) into
      DIR/e_chunks/e{k*CHUNK:05d}.tar.xz and deletes the files; after PID ends, the last block too.
      A block is finished when MAME has written an interrupt after it.
  cap_compact.py stream FILE --pid PID
      while PID runs, copies what MAME has appended to FILE into FILE.xz and punches the copied pages out of
      FILE (fallocate PUNCH_HOLE: FILE keeps its length, MAME's pwrite offsets stay right, the disk holds only the
      last page); after PID ends, the rest, then FILE is deleted. (MAME's -debuglog writes with pwrite, so a FIFO
      does not work: it retries forever.)
  cap_compact.py unpack DIR [FIRST [LAST]]
      writes back the e-files of interrupts FIRST..LAST (default all) into DIR, as MAME wrote them.
  cap_compact.py ls DIR
      the blocks, their interrupt ranges and sizes.

The tar members keep their names, so the unpacked files are bit for bit MAME's. (Used for the pulstar captures
of docs/PULSTAR_ROM.md: 4 x 64 KB per interrupt raw, a few KB once compressed.)"""
import argparse, io, os, re, subprocess, sys, tarfile, time
from pathlib import Path

KINDS = ('ram', 'sram', 'bank', 'vec')
PAT = re.compile(r'^e(\d+)_(ram|sram|bank|vec)\.bin$')


def scan(d):
    have = {}
    for n in os.listdir(d):
        m = PAT.match(n)
        if m:
            have.setdefault(int(m.group(1)), set()).add(m.group(2))
    return have


def alive(pid):
    try:
        os.kill(pid, 0)
    except OSError:
        return False
    try:   # a zombie (exited, not yet reaped) is not running
        return Path(f'/proc/{pid}/stat').read_text().split(')')[-1].split()[0] != 'Z'
    except OSError:
        return False


def pack_block(d, k, ns, width):
    out = d / 'e_chunks'; out.mkdir(exist_ok=True)
    names = [f'e{n:0{width}d}_{t}.bin' for n in ns for t in KINDS if (d / f'e{n:0{width}d}_{t}.bin').exists()]
    tmp = out / f'e{k:05d}.tar.xz.part'
    with open(tmp, 'wb') as f:
        p = subprocess.Popen(['xz', '-6', '-T1', '-c'], stdin=subprocess.PIPE, stdout=f)
        with tarfile.open(fileobj=p.stdin, mode='w|', format=tarfile.USTAR_FORMAT) as t:
            for nm in names:
                ti = t.gettarinfo(str(d / nm), arcname=nm); ti.mtime = 0; ti.uid = ti.gid = 0; ti.uname = ti.gname = ''
                with open(d / nm, 'rb') as src:
                    t.addfile(ti, src)
        p.stdin.close()
        assert p.wait() == 0
    os.replace(tmp, out / f'e{k:05d}.tar.xz')
    for nm in names:
        os.unlink(d / nm)
    return len(names)


def width_of(d):
    for n in os.listdir(d):
        m = PAT.match(n)
        if m:
            return len(m.group(1))
    return 4


def cmd_pack(a):
    d = Path(a.dir).resolve(); done = set(p.name for p in (d / 'e_chunks').glob('*.tar.xz')) if (d / 'e_chunks').exists() else set()
    while True:
        running = a.pid is not None and alive(a.pid)
        have = scan(d)
        if have:
            top = max(have); w = width_of(d)
            for k in sorted({n // a.chunk * a.chunk for n in have}):
                last_block = k + a.chunk > top
                if last_block and running:
                    continue
                ns = [n for n in range(k, k + a.chunk) if n in have]
                if ns:
                    c = pack_block(d, k, ns, w)
                    print(f'cap_compact: {d.name} block {k}: {len(ns)} interrupts, {c} files', flush=True)
        if not running:
            break
        time.sleep(5)


def punch(fd, off, length):
    import ctypes, ctypes.util
    libc = ctypes.CDLL(ctypes.util.find_library('c'), use_errno=True)
    libc.fallocate.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_longlong, ctypes.c_longlong]
    if libc.fallocate(fd, 3, off, length) != 0:   # FALLOC_FL_KEEP_SIZE | FALLOC_FL_PUNCH_HOLE
        raise OSError(ctypes.get_errno(), 'fallocate punch hole')


def cmd_stream(a):
    f = Path(a.file).resolve()
    while not f.exists():
        if not alive(a.pid):
            return
        time.sleep(1)
    with open(str(f) + '.xz', 'wb') as out:
        p = subprocess.Popen(['xz', '-' + os.environ.get('CAP_XZ_STREAM', '3'), '-T1', '-c'], stdin=subprocess.PIPE, stdout=out)
        fd = os.open(f, os.O_RDWR); pos = 0; holed = 0
        while True:
            running = alive(a.pid)
            end = os.fstat(fd).st_size
            while pos < end:
                b = os.pread(fd, min(1 << 22, end - pos), pos)
                if not b:
                    break
                p.stdin.write(b); pos += len(b)
            cut = pos & ~0xfffff
            if cut > holed:
                punch(fd, holed, cut - holed); holed = cut
            if not running:
                break
            time.sleep(2)
        os.close(fd); p.stdin.close(); assert p.wait() == 0
    os.unlink(f)
    print(f'cap_compact: {f.name}: {pos} bytes into {f.name}.xz', flush=True)


def cmd_unpack(a):
    d = Path(a.dir).resolve()
    lo = a.first if a.first is not None else 0
    hi = a.last if a.last is not None else 1 << 30
    for z in sorted((d / 'e_chunks').glob('*.tar.xz')):
        k = int(z.name[1:6])
        if k > hi:
            continue
        p = subprocess.Popen(['xz', '-dc', str(z)], stdout=subprocess.PIPE)
        with tarfile.open(fileobj=p.stdout, mode='r|') as t:
            for m in t:
                n = int(PAT.match(m.name).group(1))
                if lo <= n <= hi:
                    with open(d / m.name, 'wb') as o:
                        o.write(t.extractfile(m).read())
        p.wait()


def cmd_ls(a):
    d = Path(a.dir).resolve(); tot = 0
    for z in sorted((d / 'e_chunks').glob('*.tar.xz')):
        s = z.stat().st_size; tot += s
        print(f'{z.name} {s}')
    print(f'total {tot}')


ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
sub = ap.add_subparsers(dest='cmd', required=True)
p = sub.add_parser('pack'); p.add_argument('dir'); p.add_argument('--pid', type=int); p.add_argument('--chunk', type=int, default=500)
p = sub.add_parser('stream'); p.add_argument('file'); p.add_argument('--pid', type=int, required=True)
p = sub.add_parser('unpack'); p.add_argument('dir'); p.add_argument('first', type=int, nargs='?'); p.add_argument('last', type=int, nargs='?')
p = sub.add_parser('ls'); p.add_argument('dir')
a = ap.parse_args()
{'pack': cmd_pack, 'stream': cmd_stream, 'unpack': cmd_unpack, 'ls': cmd_ls}[a.cmd](a)
