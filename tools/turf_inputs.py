#!/usr/bin/env python3
"""tools/turf_inputs.py INPUTS PAIRS OUT [FIRST]: a capture's inputs (MAME frames) at the VBlanks of the logic without time that do
the same step. The interrupt of MAME's frame F is F - 220 (chain_boot, chain_hole1: START of frame 1600 is in the RAM
from interrupt 1381 on, so interrupt 1380's handler read it); PAIRS: tools/turf_cmp.py --pairs. An interrupt inside a
longer step: the next step's VBlank; one after the last pair: as far behind it as in the capture.
  --pads P1BOOT_INPUTS OUT: that file as a playtest's "KOF PAD" lines, for the cartridge that takes them in place of the
pad (make turfmast-p1.z64 P1_PLAY=1 KOF_REPLAY=OUT, tools/replay_pads.py): VBlank j reads the pads of frame j - 1."""
import bisect, sys
if sys.argv[1] == '--pads':
    BIT = {'Up': 0, 'Down': 1, 'Left': 2, 'Right': 3, 'A': 4, 'B': 5, 'C': 6, 'D': 7}; v = [0, 0, 0, 0]; at = {}
    for l in open(sys.argv[2]):
        f, r = l.split(' ', 1); on = r.rstrip()[-1] == '1'
        k, b = (3, 0) if 'Coin 1 ' in r else (2, 0) if '1 Player Start' in r else (0, BIT[r.split(' P1 ')[1].split()[0]])
        v[k] = v[k] & ~(1 << b) | on << b; at[int(f) - 1] = tuple(v)
    with open(sys.argv[3], 'w') as o:
        o.write('KOF DSW bf\n')
        for f in sorted(at): o.write('KOF PAD frame=%d p1=%02x p2=%02x start=%x coin=%x\n' % (f, *at[f]))
    sys.exit()
P = sorted((n, j) for j, n in (map(int, l.split()) for l in open(sys.argv[2]))) or [(0, -4)]
N = [n for n, _ in P]
def at(f):
    n = f - 220; k = bisect.bisect_left(N, n)
    return P[k][1] if k < len(P) else P[-1][1] + n - P[-1][0]
with open(sys.argv[3], 'w') as o:
    for l in open(sys.argv[1]):
        f, r = l.rstrip('\n').split(' ', 1); o.write(f'{at(int(f))} {r}\n')
