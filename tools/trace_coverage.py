#!/usr/bin/env python3
"""Reads a MAME 0.264 debugger trace (tools/mame/trace_pcs.lua, usually a FIFO)
and writes, as JSON lines:
  {"frame":n,"pcs":[...]}            68000 PCs executed in frame n (0 = before
                                     the first marker); loops folded by MAME's
                                     'noloop' still count their PCs once
  {"edges":[[src,dst,count],...]}    targets of every indirect jmp/jsr seen
  {"reset":n}                        machine reset after frame n
"""
import json, re, sys, collections
src, dst = sys.argv[1], sys.argv[2]
pcre = re.compile(r'^([0-9A-F]{6}): (\S+)\s*(.*)$')
direct = re.compile(r'^\(?\$[0-9a-fA-F]+\)?(\.[wl])?$|^\(\$[0-9a-fA-F]+,PC\)$|^\$[0-9a-fA-F]+$')
frame, pcs = 0, set()
edges = collections.Counter()
prev_ind = None
with open(src, 'r', errors='replace') as f, open(dst, 'w') as out:
    for line in f:
        if line.startswith('FRAME '):
            out.write(json.dumps({'frame': frame, 'pcs': sorted(pcs)}) + '\n')
            frame = int(line.split()[1]); pcs = set(); continue
        if line.startswith('RESET '):
            out.write(json.dumps({'reset': int(line.split()[1])}) + '\n'); prev_ind = None; continue
        m = pcre.match(line)
        if not m:
            continue
        pc = int(m.group(1), 16)
        pcs.add(pc)
        if prev_ind is not None:
            edges[(prev_ind, pc)] += 1; prev_ind = None
        mn, opnd = m.group(2).lower(), m.group(3).strip()
        if mn in ('jmp', 'jsr') and not direct.match(opnd):
            prev_ind = pc
    out.write(json.dumps({'frame': frame, 'pcs': sorted(pcs)}) + '\n')
    out.write(json.dumps({'edges': [[a, b, n] for (a, b), n in sorted(edges.items())]}) + '\n')
print(f'{frame} frames, {len(edges)} indirect edges', file=sys.stderr)
