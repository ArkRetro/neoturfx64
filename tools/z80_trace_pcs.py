#!/usr/bin/env python3
"""Reads a MAME 0.264 debugger trace of the Z80 (tools/mame/trace_pcs.lua
with KOF_TRACE_CPU=audiocpu, usually a FIFO) and writes the distinct PCs as
"ADDR:" lines (the seed format of tools/recompz80.py). The trace must start
after the last switch to the cart's m1 (a PC below 0x8000 does not say
which ROM is mapped): a machine reset inside it maps sm1 again, so the
reader fails if it sees one.
    z80_trace_pcs.py TRACE OUT"""
import re, sys
src, dst = sys.argv[1], sys.argv[2]
pcre = re.compile(r'^([0-9A-F]{4}): ')
pcs, frames, lines, resets = set(), 0, 0, []
with open(src, 'r', errors='replace') as f:
    for line in f:
        m = pcre.match(line)
        if m:
            pcs.add(m.group(1)); lines += 1
        elif line.startswith('FRAME '):
            frames = int(line.split()[1])
        elif line.startswith('RESET '):
            resets.append(int(line.split()[1]))
with open(dst, 'w') as out:
    for p in sorted(pcs, key=lambda x: int(x, 16)):
        out.write(p + ':\n')
print(f'{frames} frames, {lines} trace lines, {len(pcs)} distinct Z80 PCs, resets {resets}', file=sys.stderr)
sys.exit(1 if resets else 0)
