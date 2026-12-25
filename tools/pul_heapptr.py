#!/usr/bin/env python3
"""tools/pul_heapptr.py ELF MAP STATE: where the heap tables the picture uses most really are, read from an ares state
of that build (the pointers in their static variables; tools/pul_cprof_ovl.py finds the RDRAM in the state): the sprite
cache's (spr_cache.c slot_block, slot_frame, pending, slot_held, block_slot), the colour pass's (colour.c pw, pc, ring,
table_buf, hash, words, ids) and rdp_recs. One line each: object, name, address, address mod 8 KB (the D-cache).
Their place depends on more than `end`: the holes the boot's memalign leave and cache_slots (docs/BANCO_PULSTAR.md,
Regla del heap), so tools/pul_cand.sh compares these lines with the base's (PUL_HEAP_REF).
  tools/pul_heapptr.py --cmp REF NEW: the names whose address mod 8 KB differs, with the difference; exit 1 if any"""
import sys, struct, re, os, importlib.util
from collections import Counter
if sys.argv[1] == '--cmp':
    rd = lambda p: {l.split()[1]: int(l.split()[4], 16) for l in open(p) if l.strip()}
    a, b = rd(sys.argv[2]), rd(sys.argv[3]); bad = 0
    for n in a:
        if n not in b: print(f'{n}: missing'); bad = 1
        elif a[n] != b[n]:
            d = (b[n] - a[n] + 0x1000) % 0x2000 - 0x1000; print(f'{n}: mod 8 KB {a[n]:#06x} -> {b[n]:#06x} ({d:+#x})'); bad = 1
    sys.exit(bad)
spec = importlib.util.spec_from_file_location('pc', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'pul_cprof_ovl.py'))
pc = importlib.util.module_from_spec(spec); spec.loader.exec_module(pc)
elf, mp, st = sys.argv[1:4]
m = open(mp).read(); s = open(st, 'rb').read(); o = pc.rdram_off(elf, s)
nm = pc.nm(elf); cnt = Counter(n for a, n, t in nm); one = {n: a for a, n, t in nm if cnt[n] == 1}
def word(a): return struct.unpack('>I', pc.rd(s, o, a & 0x1fffffff, 4))[0]
# ('tables' is left out: colour.c sets it on the first picture, table_buf is the same block)
for ob, names in (('spr_cache.o', ('slot_block', 'slot_frame', 'pending', 'slot_held', 'block_slot')),
                  ('colour.o', ('pw', 'pc', 'ring', 'table_buf', 'hash', 'words', 'ids')), ('rdp_lspc.o', ('rdp_recs',))):
    for n in names:
        r = re.search(r'\n \.s?bss\.' + n + r'\s*\n?\s+0x([0-9a-f]+)\s+0x[0-9a-f]+\s+\S*' + re.escape(ob), m)
        a = int(r[1], 16) if r else one.get(n)
        if a is None: sys.exit(f'{ob} {n}: not found in {mp} nor once in {elf}')
        v = word(a); print(f'{ob:12s} {n:11s} {v:#010x} mod8K {v & 0x1fff:#06x}')
