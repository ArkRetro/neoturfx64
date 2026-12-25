#!/usr/bin/env python3
"""The overlay groups and the P ROM's 4 KB pages that each phase (the word 0x101ADC, 0-10) needs, for src/native/p1_ovl.c
p1_pre_idle, which brings them in the time that a step leaves over. From the host's runs (tools/p1_ovlseq.sh), never by hand.
  p1_preload.py use GROUPS.txt ORDERS_DIR OUT.txt   from each NAME.bin (the groups in order, 0xffff at each step) and its
                                                    NAME.use (the phase at each step, "S phase", and the pages at their first
                                                    read since the phase changed, "P page"): "phase G function" and
                                                    "phase P page", each phase's in the order of the first step that needs them
  p1_preload.py bin GROUPS.txt OUT.txt OUT.bin      the cartridge's table: big-endian u16: 11 phases, the groups' count, each
                                                    phase's two counts, then each phase's groups and pages
The groups by their first function: the numbers are those of the build's groups.txt."""
import struct, sys
from pathlib import Path
import numpy as np
NPH = 11
groups = [l.split()[2] for l in open(sys.argv[2]) if l.strip()]
if sys.argv[1] == 'use':
    G = [{} for _ in range(NPH)]; P = [{} for _ in range(NPH)]
    for b in sorted(Path(sys.argv[3]).glob('*.bin')):
        steps = []; pages = []
        for l in open(b.with_suffix('.use')):
            k, v = l.split()
            if k == 'S': steps.append(int(v))
            else: pages.append((len(steps) - 1, int(v)))
        start = []   # each step's distance from the phase's first
        for i, p in enumerate(steps): start.append(0 if i and steps[i - 1] != p or not i else start[-1] + 1)
        for i, pg in pages:
            if steps[i] < NPH: P[steps[i]][pg] = min(start[i], P[steps[i]].get(pg, 1 << 30))
        i = -1
        for g in np.fromfile(b, np.uint16).tolist():
            if g == 0xffff: i += 1; continue
            if 0 <= i < len(steps) and steps[i] < NPH: G[steps[i]][g] = min(start[i], G[steps[i]].get(g, 1 << 30))
    with open(sys.argv[4], 'w') as f:
        for p in range(NPH):
            for g, _ in sorted(G[p].items(), key=lambda x: (x[1], x[0])): f.write(f'{p} G {groups[g]}\n')
            for g, _ in sorted(P[p].items(), key=lambda x: (x[1], x[0])): f.write(f'{p} P {g}\n')
    print(' '.join(f'{p}:{len(G[p])}+{len(P[p])}' for p in range(NPH)))
else:
    num = {f: i for i, f in enumerate(groups)}; G = [[] for _ in range(NPH)]; P = [[] for _ in range(NPH)]
    for l in open(sys.argv[3]):
        p, k, v = l.split()
        if k == 'P': P[int(p)].append(int(v))
        elif v in num: G[int(p)].append(num[v])
        else: sys.exit(f'{sys.argv[3]}: no group starts with {v} in {sys.argv[2]}: made for other groups (tools/gen_p1.sh place)')
    o = [NPH, len(groups)]
    for p in range(NPH): o += [len(G[p]), len(P[p])]
    for p in range(NPH): o += G[p] + P[p]
    open(sys.argv[4], 'wb').write(struct.pack(f'>{len(o)}H', *o))
