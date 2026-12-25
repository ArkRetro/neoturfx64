#!/usr/bin/env python3
"""tools/p1_window.py IRQTAB START [STEPS]: the heaviest stretch of STEPS (300) logic steps of a phase for the P1
measurement cartridge: the one in which MAME takes the most interrupts per step (the arcade's slowdowns), from the
exact run's interrupt START (P1's start state) to the logic counter's reset or the run's end (IRQTAB: nathost
NATHOST_IRQTAB, "n cycle stacked_pc a7 v"). Out: "n v interrupts steps": the interrupt at the main loop's wait
(0x204c-0x2054) that the stretch's first step comes after (nathost NATHOST_P1STATE=n:FILE starts P1 there), its
logic counter, and MAME's interrupts in the stretch."""
import sys
path, start = sys.argv[1], int(sys.argv[2])
W = int(sys.argv[3]) if len(sys.argv) > 3 else 300
runs = []   # [v, first interrupt, interrupts, the run's first interrupt at the wait or None]
for l in open(path):
    a = l.split(); n, pc, v = int(a[0]), int(a[2], 16), int(a[4])
    if n < start: continue
    if runs and v < runs[-1][0]: break   # (the counter's reset: the phase's end)
    if not runs or runs[-1][0] != v: runs.append([v, n, 0, None])
    r = runs[-1]; r[2] += 1
    if r[3] is None and 0x204c <= pc <= 0x2054: r[3] = n
best = None
for i in range(0, max(1, len(runs) - W)):
    if runs[i][3] is None: continue   # (P1 starts at a wait interrupt)
    s = sum(r[2] for r in runs[i:i + W])
    if best is None or s > best[0]: best = (s, i)
s, i = best
print(runs[i][3], runs[i][0], s, min(W, len(runs) - i))
