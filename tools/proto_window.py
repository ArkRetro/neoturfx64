#!/usr/bin/env python3
"""Which replies the 68000 reads depend on the NMI's take time (tools/
proto_events.py's runs): a reply written k Z80 cycles after the NMI, the
NMI taken 0..LMAX 68000 cycles after the latch write (the Z80 finishes the
instruction it is in: up to 22 cycles, x3, plus the attosecond part).
For every reply change, the 68000 reads whose value would differ for some
take time in that interval.
  proto_window.py RUN.err [LMAX]"""
import re, sys
LMAX = int(sys.argv[2]) if len(sys.argv) > 2 else 69
reads = []; changes = []; latch = None; nmi = None; cur = None
ev = []
for line in open(sys.argv[1]):
    if line.startswith('LATCH '):
        _, c, v = line.split(); ev.append((int(c), 0, 'L', int(v, 16)))
    elif line.startswith('Z80 INT N at '):
        z = int(line.split()[-1]); ev.append((3 * z, 1, 'N', z))
    elif line.startswith('Z80 IO W') and re.match(r'Z80 IO W ..0C ', line):
        m = re.match(r'Z80 IO W .... (..) at (\d+)', line); ev.append((3 * int(m.group(2)), 1, 'W', int(m.group(1), 16)))
    elif line.startswith('REPLYREAD '):
        p = line.split(); ev.append((int(p[1]), 2, 'Q', int(p[5], 16)))
ev.sort(key=lambda e: (e[0], e[1]))
for t, _, k, v in ev:
    if k == 'L': latch = t
    elif k == 'N': nmi = t
    elif k == 'W': changes.append((t, v, t - nmi, nmi - latch))
    else: reads.append((t, v))
import bisect
rt = [r[0] for r in reads]
bad = 0; looked = 0
for t, v, since_nmi, lat in changes:
    lo = t - lat; hi = lo + LMAX          # the write's possible 68000 times
    i = bisect.bisect_left(rt, lo); j = bisect.bisect_right(rt, hi)
    if i < j:
        looked += 1
        print('reply %02X at %d (NMI +%d, latch->NMI %d): 68000 reads in [%d, %d]: %s' % (v, t, since_nmi, lat, lo, hi, reads[i:j]))
print('reply writes %d, with a 68000 read inside their window %d' % (len(changes), looked))
