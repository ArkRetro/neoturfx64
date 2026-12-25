#!/usr/bin/env python3
"""Coverage of the Pulstar 68000 code by MAME 0.264 traces (docs/PULSTAR_ROM.md 8).
  pul_cov.py TRACE.jsonl[.xz]... [--out FILE]
TRACE: tools/cov_pcs.py output (tools/cov_trace.sh). Merges the traced PCs and indirect edges, then maps the fixed
P ROM (0x000000-0x0fffff) by recursive descent (tools/m68k.py) from the vectors, the header entry points, the traced
indirect targets and every traced PC, and reports: traced PCs by region (P1, the bank window, BIOS, RAM), the
routines (call targets) the map finds and those no trace entered, with the instructions they hold. --out writes the
list of routines not covered (address, instructions, callers); --listing the map's instructions ('*' = traced,
'R' = routine entry)."""
import argparse, collections, json, lzma, sys
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
from m68k import Decoder

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('traces', nargs='+'); ap.add_argument('--out'); ap.add_argument('--listing'); ap.add_argument('--image', default=str(ROOT / 'build/prog/pulstar_68k.bin'))
a = ap.parse_args()
pcs, edges, per = set(), collections.Counter(), {}
for t in a.traces:
    op = lzma.open if t.endswith('.xz') else open
    mine = set()
    with op(t, 'rt') as f:
        for l in f:
            d = json.loads(l)
            if 'pcs' in d: mine.update(d['pcs'])
            elif 'edges' in d:
                for s, x, n in d['edges']: edges[(s, x)] += n
    per[t] = mine; pcs |= mine
img = Path(a.image).read_bytes()
END = 0x100000
dec = Decoder(img[:END])
seeds = set()
for n in list(range(1, 12)) + list(range(24, 48)):
    v = int.from_bytes(img[4 * n:4 * n + 4], 'big')
    if v < END and not v & 1: seeds.add(v)
seeds |= {0x122, 0x128, 0x12e, 0x134}
seeds |= {x for (s, x) in edges if x < END}
seeds |= {p for p in pcs if p < END}
insns, routines, callers = {}, set(), collections.defaultdict(set)
work = list(seeds)
while work:
    p = work.pop()
    while 0 <= p < END and not p & 1 and p not in insns:
        try:
            i = dec.decode(p)
        except ValueError:
            break
        insns[p] = i
        for t in i.targets:
            if i.flow == 'call': routines.add(t); callers[t].add(p)
            if 0 <= t < END: work.append(t)
        if i.flow in ('jump', 'ret', 'ijump', 'stop', 'illegal') or i.op in ('linea', 'linef'):
            break
        p += i.length
for (s, x) in edges:
    if x < END: routines.add(x)
reg = collections.Counter('P1 fixed' if p < END else 'bank window' if 0x200000 <= p < 0x300000 else
                          'work RAM' if 0x100000 <= p < 0x110000 else 'BIOS' if 0xc00000 <= p < 0xd00000 else 'other' for p in pcs)
for t, m in per.items():
    print(f'{t}: {len(m)} PCs')
print(f'union: {len(pcs)} PCs: ' + ', '.join(f'{k} {v}' for k, v in sorted(reg.items())))
print(f'indirect edges: {len(edges)}')
fixed = {p for p in pcs if p < END}
nb = sum(i.length for i in insns.values()); tb = sum(insns[p].length for p in fixed if p in insns)
print(f'P1 map (vectors, header, traced PCs and indirect targets as seeds): {len(insns)} instructions, {nb} bytes; '
      f'traced {len(fixed)} instructions, {tb} bytes ({100.0 * tb / max(nb, 1):.1f}%)')
# a routine is covered if a trace ran its first instruction; its size = instructions reachable from it inside the map
# before another routine entry
unc = []
for r in sorted(routines):
    if r >= END or r in pcs: continue
    n = 0; stack = [r]; seen = set()
    while stack:
        p = stack.pop()
        if p in seen or p not in insns or (p != r and p in routines): continue
        seen.add(p); n += 1; i = insns[p]
        for t in i.targets:
            if i.flow != 'call': stack.append(t)
        if i.flow not in ('jump', 'ret', 'ijump', 'stop', 'illegal'): stack.append(p + i.length)
    unc.append((r, n, sorted(callers.get(r, ()))))
cov = sum(1 for r in routines if r < END and r in pcs)
print(f'routines in the P1 map: {sum(1 for r in routines if r < END)}; entered by a trace: {cov}; not entered: {len(unc)} '
      f'({sum(n for _, n, _ in unc)} instructions)')
ninst = sum(1 for p in insns if p not in pcs)
print(f'map instructions no trace ran: {ninst}')
if a.out:
    with open(a.out, 'w') as o:
        o.write('# routine  instructions  callers (P1 routines no trace entered; tools/pul_cov.py)\n')
        for r, n, c in unc:
            o.write(f'{r:06x} {n} {" ".join(f"{x:06x}" for x in c[:8])}\n')
if a.listing:
    with open(a.listing, 'w') as o:
        for p in sorted(insns):
            o.write(f'{"*" if p in pcs else " "}{"R" if p in routines else " "} {insns[p]!r}\n')
