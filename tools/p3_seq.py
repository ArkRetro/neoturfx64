#!/usr/bin/env python3
"""tools/p3_seq.py RUN OUT [F0 F1]: the 68000's latch writes of a tools/mame/p3_phase1.lua run (debug.log's P3W lines,
each with the frame of the P3F line before it) as src/p3test.c's seq.bin: big-endian (frame u32, byte u8, 3 x 0)
for every non-zero byte of frames F0..F1 (default all). ROM-derived (never in git)."""
import re, struct, sys
run, out = sys.argv[1], sys.argv[2]
f0, f1 = (int(sys.argv[3]), int(sys.argv[4])) if len(sys.argv) > 4 else (0, 1 << 30)
fr, rec = None, []
for l in open(run + '/debug.log', errors='replace'):
    m = re.match(r'P3F (\d+) ', l)
    if m: fr = int(m[1]); continue
    m = re.match(r'P3W ([0-9A-F]+) ', l)
    if m and fr is not None and f0 <= fr <= f1 and int(m[1], 16): rec.append((fr, int(m[1], 16)))
open(out, 'wb').write(b''.join(struct.pack('>IB3x', f, c) for f, c in rec))
print(len(rec), 'writes', rec[0][0] if rec else '-', '..', rec[-1][0] if rec else '-')
