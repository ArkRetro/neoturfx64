#!/usr/bin/env python3
"""tools/pul_latchframe.py CAPTURE F0 F1 LOG...: the sound commands of frames F0..F1 of a replay cartridge without
KOF_LATCH_LOG (its "KOF LATCH frame= byte=" lines, e.g. tools/pul_bench.sh's seg*.log) against MAME's writes of
0x320000 in the capture's debug.log.xz, by value and frame: MAME's frame of each is its totalcycles in the last reset
segment plus 58650953 (the 68000's count since power-on at pc=122C, tools/pul_latchcmp.py) over 202752, plus 1.
EQUAL when the window's commands are MAME's from the one that starts at the window's first frame, same values, and
the frame difference is the same for all (the histogram). Frame level only: the cycles are tools/pul_latchcmp.py's."""
import lzma, re, sys
cap, f0, f1 = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
port = []
for lg in sys.argv[4:]:
    for l in open(lg, errors='replace'):
        m = re.match(r'KOF LATCH frame=(\d+) byte=([0-9a-f]+)', l)
        if m and f0 <= int(m[1]) <= f1: port.append((int(m[1]), int(m[2], 16)))
mame, seg, rst = [], 0, []
with lzma.open(cap + '/debug.log.xz', 'rt', errors='replace') as fh:
    for l in fh:
        if l.startswith('RESET'): seg += 1; rst.append(l.strip())
        elif l.startswith('IOW') and ' a=320000 ' in l:
            m = re.search(r' d=([0-9A-F]+) c=(\d+)', l); mame.append((int(m[2]), seg, int(m[1], 16)))
OFF = 58650953
mf = [((c + OFF) // 202752 + 1, v) for c, s, v in mame if s == seg]
print(cap, 'resets', rst[:2], 'mame cmds last seg', len(mf), 'frames', mf[0][0] if mf else None, '-', mf[-1][0] if mf else None)
print('port cmds', len(port))
w = 8
st = [j for j in range(len(mf) - w) if mf[j][0] == port[0][0] + 1 and all(mf[j + k][1] == port[k][1] for k in range(w))]
print('starts', len(st))
if len(st) != 1: sys.exit(1)
j = st[0]; ds = {}
for k, (f, v) in enumerate(port):
    if j + k >= len(mf): print('past capture at', f); sys.exit(1)
    if mf[j + k][1] != v: print('VALUE DIFF at port frame', f, hex(v), 'mame', mf[j+k]); sys.exit(1)
    d = f - mf[j + k][0]; ds[d] = ds.get(d, 0) + 1
print('EQUAL values', len(port), 'frame delta histogram', ds)
