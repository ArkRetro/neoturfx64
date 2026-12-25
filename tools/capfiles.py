#!/usr/bin/env python3
"""A chain capture's files whether it is unpacked or as tools/cap_compact.py leaves it (lane C): debug.log or
debug.log.xz, and e{n}_ram.bin either in the directory or in e_chunks/e{k:05d}.tar.xz (blocks of CHUNK interrupts,
members named as MAME wrote them). Read only, nothing is unpacked to disk: a compressed capture of the whole attract
(20000 interrupts, ~5 GB unpacked) is compared in a few MB of disk.

  capfiles.py count CAPDIR     the number of interrupts with an e{n}_ram.bin (the last n + 1)"""
import lzma, re, sys, tarfile
from pathlib import Path

CHUNK = 500


def open_log(cap):
    cap = Path(cap)
    if (cap / 'debug.log').exists() and (cap / 'debug.log').stat().st_blocks * 512 >= (cap / 'debug.log').stat().st_size // 2:
        return open(cap / 'debug.log', errors='replace')
    if (cap / 'debug.log.xz').exists():
        return lzma.open(cap / 'debug.log.xz', 'rt', errors='replace')
    return open(cap / 'debug.log', errors='replace')


def _chunk_names(cap):
    d = Path(cap) / 'e_chunks'
    return sorted(d.glob('e*.tar.xz')) if d.is_dir() else []


def count(cap):
    """interrupts 0..count-1 have their e-files (the unpacked ones, else the blocks of compact.log)"""
    cap = Path(cap)
    n = sum(1 for p in cap.glob('e*_ram.bin') if p.name[1:-8].isdigit())
    if n: return n
    tot = 0
    if (cap / 'compact.log').exists():
        for l in open(cap / 'compact.log'):
            m = re.search(r'block (\d+): (\d+) interrupts', l)
            if m: tot = max(tot, int(m.group(1)) + int(m.group(2)))
    return tot


class Ram:
    """e{n}_ram.bin of interrupt n, from the directory or from its block (one block decompressed at a time)"""
    def __init__(self, cap):
        self.cap = Path(cap); self.k = None; self.data = {}

    def get(self, n):
        for nm in (f'e{n:04d}_ram.bin', f'e{n}_ram.bin'):
            p = self.cap / nm
            if p.exists(): return p.read_bytes()
        k = n // CHUNK * CHUNK
        if self.k != k:
            self.k = k; self.data = {}
            p = self.cap / 'e_chunks' / f'e{k:05d}.tar.xz'
            if p.exists():
                with tarfile.open(p) as t:
                    for m in t:
                        mm = re.match(r'e(\d+)_ram\.bin$', m.name)
                        if mm: self.data[int(mm.group(1))] = t.extractfile(m).read()
        return self.data.get(n)


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == 'count': print(count(sys.argv[2]))
    else: raise SystemExit(__doc__)
