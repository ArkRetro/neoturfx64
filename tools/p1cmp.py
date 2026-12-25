#!/usr/bin/env python3
"""P1 (docs/P1_SIN_MAQUINA.md): tools/recomp/p1host.c's work RAM at each VBlank's IRQ1 handler entry against the
MAME capture's at the interrupt paired with it (p1host's pairing: the j-th interrupt after the start that came in at a
wait). Out: the steps with differences, and per address the steps where it differs and the first values.
  p1cmp.py CAPTURE P1OUT [--show N]     (P1OUT -: p1host's output on stdin)
  --irq0 N: a window capture (KOF_FIRST > 1), whose interrupt 0 is the exact run's interrupt N"""
import sys, struct, collections
sys.path.insert(0, __file__.rsplit('/', 1)[0])
from capfiles import Ram

def main():
    cap, path = sys.argv[1], sys.argv[2]
    show = int(sys.argv[sys.argv.index('--show') + 1]) if '--show' in sys.argv else 12
    irq0 = int(sys.argv[sys.argv.index('--irq0') + 1]) if '--irq0' in sys.argv else 0
    ram = Ram(cap)
    per = collections.OrderedDict(); bad = 0; steps = 0; nowait = 0; dead_n = [0]; first = None
    with (open(path, 'rb') if path != '-' else sys.stdin.buffer) as f:
        while True:
            h = f.read(16)
            if len(h) < 16: break
            mg, j, n, a7 = struct.unpack('<IIII', h)
            assert mg == 0x52315031, 'not a P1 record'
            mine = f.read(0x10000); steps += 1
            if n == 0xffffffff: nowait += 1; continue   # (no MAME interrupt at a wait after that step)
            ref = ram.get(n - irq0) if n >= irq0 else None
            if ref is None: nowait += 1; continue
            if mine == ref: continue
            # the stack below the exception frame (dead: what MAME's extra interrupts and calls left there) and the
            # frame's PC (P1's VBlank comes at the wait's first instruction): kept apart
            lo = a7 & 0xffff
            d = [a for a in range(0x10000) if mine[a] != ref[a]]
            dead = [a for a in d if a < lo and a >= 0xf000] + [a for a in d if lo + 2 <= a < lo + 6]
            dead_n[0] += bool(dead); d = [a for a in d if a not in set(dead)]
            if not d: continue
            bad += 1
            if first is None: first = (j, n)
            for a in d:
                e = per.get(a)
                if e is None: per[a] = [j, n, mine[a], ref[a], 1, j]
                else: e[4] += 1; e[5] = j
    print(f'{cap}: {steps} steps ({nowait} without a MAME wait to compare), {dead_n[0]} only in the dead stack or the stacked PC, {bad} with other differences' + (f' (first: step {first[0]}, MAME interrupt {first[1]})' if first else ''))
    for a, (j, n, m, r, c, last) in list(per.items())[:show]:
        print(f'  1{a:05X}: {c} steps, first step {j} (irq {n}) P1 {m:02x} MAME {r:02x}, last step {last}')
    if len(per) > show: print(f'  ... {len(per)} addresses')
    print('EQUAL' if not bad else 'DIFFERENT')

main()
