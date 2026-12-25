#!/usr/bin/env python3
"""tools/icache_refit.py LD MAP OUT [OLD=NEW ...]: LD's .text placement with the sizes of MAP (a link of the code now): an entry that
grew keeps its address; each entry it now overlaps moves to the first free place at the same address mod 16 KB (its
I-cache sets) with room for it, in LD's free space or past its end; OLD=NEW renames a section (a function renamed).
The step between whole layouts (tools/icache_layout.sh) when a few hot sections grew: their neighbours keep their
places. Prints each move. (cand_5cc097f: from 3a31f33's e9c46604 with a link of 5cc097f without a layout,
.text.nhw_vram_run_copy=.text.nhw_vram_run_copy_x)
--small: a grown entry that now overlaps a larger one moves itself instead (less code past the end).
--loose=SEC,...: those sections, when they move, take the first free place with room (aligned as before), any I-cache sets.
--fill: then the gaps between LD's entries (not before the first one) take the sections of MAP that LD does not
place, largest first, each at an address aligned as in MAP (at most 32): the code that does not run, which would go
past the layout's end, in the holes instead; no placed address changes. Not the last objects' (kof_main*, diag,
ai_clock: they differ between the builds) nor a name two objects of the same file name have, nor one the link
discarded (address 0 in MAP: its place would stay empty)."""
import sys, re
ld, mp, out = sys.argv[1], sys.argv[2], sys.argv[3]
FILL = '--fill' in sys.argv[4:]; SMALL = '--small' in sys.argv[4:]
LOOSE = {x for a in sys.argv[4:] if a.startswith('--loose=') for x in a[8:].split(',')}
ren = dict(x.split('=') for x in sys.argv[4:] if '=' in x and not x.startswith('--'))
L = open(ld).read().split('\n')
t0 = L.index('.text : {'); t1 = L.index('}', t0)
s = open(mp).read(); size = {}; addr = {}; nob = {}
for m in re.finditer(r'\n \.text\.?(\S*)\s*\n?\s+0x([0-9a-f]{8,16})\s+0x([0-9a-f]+)\s+(\S+)', s):
    ob = m.group(4).split('/')[-1]; ob = re.sub(r'^(lib\w+\.a)\((.*)\)$', r'\1:\2', ob)
    k = (ob, '.text.' + m.group(1) if m.group(1) else '.text')
    size[k] = int(m.group(3), 16); addr[k] = int(m.group(2), 16); nob[k] = nob.get(k, 0) + 1
ents = []; pc = None; head = []
for ln in L[t0 + 1:t1]:
    m = re.match(r'\s*\. = (0x[0-9a-f]+);', ln)
    if m: pc = int(m.group(1), 16); continue
    m = re.match(r'\s*\*(\S+?)\((\S+)\)\s+/\* (0x[0-9a-f]+) \*/', ln)
    if not m or pc is None: head.append(ln); continue
    ob, sec, osz = m.group(1), m.group(2), int(m.group(3), 16)
    sec = ren.get(sec, sec)
    nsz = size.get((ob, sec))
    ents.append([pc, ob, sec, osz, nsz if nsz is not None else osz, nsz is None])
    pc += ents[-1][4]   # consecutive entries: as the linker puts them (all aligned already in LD)
# conflicts: an entry overlapping the next one's start
ents.sort(key=lambda e: e[0])
moved = []
i = 0
while i < len(ents) - 1:
    e = ents[i]; end = e[0] + e[4]
    if SMALL and e[4] > e[3] and i + 1 < len(ents) and ents[i + 1][0] < end and ents[i + 1][4] > e[4]:
        moved.append(ents.pop(i)); continue   # (--small) the grown entry moves, not the larger one it now overlaps
    while i + 1 < len(ents) and ents[i + 1][0] < end:
        moved.append(ents.pop(i + 1))
    i += 1
for e in moved:
    al = 32 if e[0] % 32 == 0 else (16 if e[0] % 16 == 0 else 4)
    want = e[0] % 0x4000; placed = False; loose = e[2] in LOOSE
    for k in range(len(ents)):
        lo = ents[k][0] + ents[k][4]; hi = ents[k + 1][0] if k + 1 < len(ents) else 1 << 40
        a = lo - lo % 0x4000 + want
        if a < lo: a += 0x4000
        if loose: a = (lo + al - 1) // al * al
        if a + e[4] <= hi:
            print(f'{e[1]}({e[2]}) {e[3]:#x}->{e[4]:#x}: {e[0]:#x} -> {a:#x}'); e[0] = a; ents.insert(k + 1, e); placed = True; break
    assert placed
if FILL:
    have = {(e[1], e[2]) for e in ents}
    cand = sorted((k for k in size if k not in have and k[1] != '.text' and size[k] and addr[k] and nob[k] == 1
                   and not re.match(r'(kof_main[^/]*|diag|ai_clock)\.o$', k[0]) and not k[0].startswith('crt')),
                  key=lambda k: -size[k])
    gaps = [[ents[i][0] + ents[i][4], ents[i + 1][0]] for i in range(len(ents) - 1)]
    nf = nb = 0
    for k in cand:
        al = min(32, addr[k] & -addr[k]) if addr[k] else 32
        for g in gaps:
            a = (g[0] + al - 1) // al * al
            if a + size[k] <= g[1]:
                ents.append([a, k[0], k[1], size[k], size[k], False]); g[0] = a + size[k]; nf += 1; nb += size[k]; break
    ents.sort(key=lambda e: e[0])
    print(f'fill: {nf} sections, {nb} bytes in the gaps (of {sum(g[1] - g[0] for g in gaps) + nb} free)')
for e in ents:
    if e[4] != e[3] and not e[5]: print(f'{e[1]}({e[2]}) grew {e[3]:#x} -> {e[4]:#x} at {e[0]:#x}')
o = L[:t0 + 1] + [x for x in head if x.strip()]
for e in ents: o += [f'  . = {e[0]:#x};', f'  *{e[1]}({e[2]})   /* {e[4]:#x} */']
o += L[t1:]
open(out, 'w').write('\n'.join(o))
