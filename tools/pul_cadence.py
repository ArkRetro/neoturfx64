#!/usr/bin/env python3
"""tools/pul_cadence.py: Pulstar's logic cadence per VBlank (docs/PLAN_NATIVO.md, "Ralentizaciones del original").

The main loop 0x202e (clr.w 0x101000; addq.w #1,0x101008; jsr 0x15c8 / 0x14b8 / 0x1da6; then it waits for the IRQ1
routine 0x1ef6 to set 0x101000 = 0xffff) adds 1 to the word 0x101008 once per pass of the game's logic. The IRQ1
routine runs on every VBlank whatever the main loop does (and adds 1 to 0x101004). So between two IRQ1 captures:
  delta 0x101008 = 1  the logic advanced one step (a normal frame)
  delta 0x101008 = 0  the logic did not finish within the frame: a slowdown (the picture of the previous step again)
  delta > 1          more than one pass in one frame (never expected)

  pul_cadence.py mame CAP [OUT]          the per-IRQ table of a MAME 0.264 capture (build/cap/CAP's e{n}_ram.bin, at
                                         IRQ1): "n counter delta word count" per line into OUT (default stdout), and
                                         on stderr the summary: IRQs, frames without a logic step, the runs of them
  pul_cadence.py nfd CAP DUMP [OUT]      the same from a nathost run's NFD1 dump (tools/check_native.sh NATIVE_KEEP=1)
  pul_cadence.py compare A B             two tables (mame / nfd output): EQUAL, or DIFF and the first IRQ whose
                                         logic step differs
  pul_cadence.py ares CAP LOG            an ares run of the check cartridge on CAP (tools/test_pulstar_ares.py): the
                                         cartridge compares the CRC32 of the whole work RAM (0x100000-0x10ffff, so
                                         0x101008 too) with MAME's at every IRQ (src/kof_main.c, "RAM differs"):
                                         EQUAL when every IRQ of the capture was checked and none differs, else DIFF
                                         and the first IRQ that differs
"""
import re, struct, sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import capfiles  # noqa: E402

CNT, WORD, PROG = 0x1008, 0x1320, 0x1adc


def w(ram, o): return ram[o] << 8 | ram[o + 1]


def rows(frames):
    """frames: (n, ram) in order -> (n, counter, delta, stage word, stage count)"""
    prev = None
    for n, ram in frames:
        c = w(ram, CNT)
        yield n, c, (c - prev) & 0xffff if prev is not None else 1, w(ram, WORD), w(ram, PROG)
        prev = c


def mame_frames(cap):
    r = capfiles.Ram(cap); n = 0
    while True:
        ram = r.get(n)
        if ram is None: return
        yield n, ram; n += 1


def nfd_frames(dump):
    import framediff
    for e in framediff.read_dump(dump):
        if e[0] == 'F': yield e[1], e[2]


def table(it, out):
    f = open(out, 'w') if out else sys.stdout
    total = slow = 0; runs = []; first = None
    for n, c, d, wd, pg in it:
        f.write(f'{n} {c} {d} {wd} {pg}\n'); total += 1
        if first is None: first = n; continue        # (the first IRQ has no step before it)
        if d != 1:
            slow += d == 0
            if runs and runs[-1][1] == n - 1 and runs[-1][2] == d: runs[-1][1] = n
            else: runs.append([n, n, d, wd, pg])
    print(f'IRQs {total}, without a logic step {slow}, with more than one '
          f'{sum(r[1] - r[0] + 1 for r in runs if r[2] > 1)}', file=sys.stderr)
    for a, b, d, wd, pg in runs:
        print(f'  {a}-{b} ({b - a + 1}) delta {d} stage word {wd} count {pg}', file=sys.stderr)


def load(p):
    t = {}
    for l in open(p):
        n, c, d, *_ = l.split(); t[int(n)] = int(d)
    return t


def compare(a, b):
    A, B = load(a), load(b)
    common = sorted(set(A) & set(B))
    for n in common[1:]:
        if A[n] != B[n]:
            print(f'DIFF: first IRQ {n}: logic step {A[n]} in {a}, {B[n]} in {b}'); return 1
    if set(A) != set(B):
        print(f'DIFF: IRQs {len(A)} in {a}, {len(B)} in {b} (equal on the {len(common)} common ones)'); return 1
    print(f'EQUAL: {len(common)} IRQs'); return 0


def ares(cap, log):
    text = open(log, errors='replace').read()
    n = capfiles.count(cap) if hasattr(capfiles, 'count') else None
    lines = re.findall(r'KOF LIVE checks .*', text)
    if not lines: print('DIFF: the run did not end its checks'); return 1
    f = dict(re.findall(r'(\w+)=(\d+)', lines[-1]))
    bad = re.findall(r'KOF IRQ (\d+) RAM differs', text)
    if bad or int(f.get('ram_bad', 1)):
        print(f'DIFF: first IRQ {bad[0] if bad else "?"} (ram_bad={f.get("ram_bad")})'); return 1
    if n is not None and int(f.get('irqs', 0)) != n:
        print(f'DIFF: {f.get("irqs")} IRQs checked of {n}'); return 1
    print(f'EQUAL: {f.get("irqs")} IRQs, the whole work RAM (0x101008 included) equal at each'); return 0


if __name__ == '__main__':
    a = sys.argv[1:]
    if a[:1] == ['mame'] and len(a) in (2, 3): table(rows(mame_frames(a[1])), a[2] if len(a) == 3 else None)
    elif a[:1] == ['nfd'] and len(a) in (3, 4): table(rows(nfd_frames(a[2])), a[3] if len(a) == 4 else None)
    elif a[:1] == ['compare'] and len(a) == 3: sys.exit(compare(a[1], a[2]))
    elif a[:1] == ['ares'] and len(a) == 3: sys.exit(ares(a[1], a[2]))
    else: raise SystemExit(__doc__)
