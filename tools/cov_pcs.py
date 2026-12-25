#!/usr/bin/env python3
"""Coverage reader for the MAME 0.264 instruction trace of tools/mame/trace_pcs.lua (usually a FIFO), for the
long coverage runs of docs/COVERAGE.md. Writes the same JSON lines as tools/trace_coverage.py, so recomp68k.py,
native_funcs.py and m68k_map.py read it with --trace / --cover:
  {"frame":n,"pcs":[...]}        the 68000 PCs first executed in frame n (a PC is listed once, in the first frame
                                 that runs it: the union over the frames is the trace's coverage, the per-frame
                                 sets are not the full ones of trace_coverage.py, so use it as --cover only)
  {"edges":[[src,dst,count],...]} targets of every indirect jmp/jsr seen
  {"reset":n}                    machine reset after frame n
Frames without a new PC are not written.
  cov_pcs.py TRACE OUT.jsonl [--reopen]
--reopen: the trace comes in windows (tools/mame/cov_tracewin.lua turns it on and off, each window closes the FIFO):
read window after window until the line END."""
import json, re, sys, collections
src, dst = sys.argv[1], sys.argv[2]
reopen = '--reopen' in sys.argv[3:]
pcre = re.compile(r'^([0-9A-F]{6}): (\S+)\s*(.*)$')
direct = re.compile(r'^\(?\$[0-9a-fA-F]+\)?(\.[wl])?$|^\(\$[0-9a-fA-F]+,PC\)$|^\$[0-9a-fA-F]+$')
frame, seen, new = 0, set(), set()
edges = collections.Counter()
prev_ind = None
nlines = 0
def lines():
    """the trace's lines; with --reopen every window's, until END"""
    while True:
        with open(src, 'r', errors='replace') as f:
            for line in f:
                if reopen and line.startswith('END'):
                    return
                yield line
        if not reopen:
            return
        yield 'WINDOW\n'
with open(dst, 'w') as out:
    for line in lines():
        nlines += 1
        if line == 'WINDOW\n':
            prev_ind = None; continue
        if line.startswith('FRAME '):
            if new:
                out.write(json.dumps({'frame': frame, 'pcs': sorted(new)}) + '\n'); new = set()
            frame = int(line.split()[1]); continue
        if line.startswith('RESET '):
            out.write(json.dumps({'reset': int(line.split()[1])}) + '\n'); prev_ind = None; continue
        m = pcre.match(line)
        if not m:
            continue
        pc = int(m.group(1), 16)
        if pc not in seen:
            seen.add(pc); new.add(pc)
        if prev_ind is not None:
            edges[(prev_ind, pc)] += 1; prev_ind = None
        mn = m.group(2).lower()
        if mn in ('jmp', 'jsr') and not direct.match(m.group(3).strip()):
            prev_ind = pc
    if new:
        out.write(json.dumps({'frame': frame, 'pcs': sorted(new)}) + '\n')
    out.write(json.dumps({'edges': [[a, b, n] for (a, b), n in sorted(edges.items())]}) + '\n')
print(f'{frame} frames, {len(seen)} PCs, {len(edges)} indirect edges, {nlines} trace lines', file=sys.stderr)
