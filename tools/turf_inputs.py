#!/usr/bin/env python3
"""tools/turf_inputs.py INPUTS PAIRS OUT [FIRST]: a capture's inputs (MAME frames) at the VBlanks of the logic without time that do
the same step. The interrupt of MAME's frame F is F - 220 (chain_boot, chain_hole1: START of frame 1600 is in the RAM
from interrupt 1381 on, so interrupt 1380's handler read it); PAIRS: tools/turf_cmp.py --pairs. An interrupt inside a
longer step: the next step's VBlank; one after the last pair: as far behind it as in the capture."""
import bisect, sys
P = sorted((n, j) for j, n in (map(int, l.split()) for l in open(sys.argv[2]))) or [(0, -4)]
N = [n for n, _ in P]
def at(f):
    n = f - 220; k = bisect.bisect_left(N, n)
    return P[k][1] if k < len(P) else P[-1][1] + n - P[-1][0]
with open(sys.argv[3], 'w') as o:
    for l in open(sys.argv[1]):
        f, r = l.rstrip('\n').split(' ', 1); o.write(f'{at(int(f))} {r}\n')
