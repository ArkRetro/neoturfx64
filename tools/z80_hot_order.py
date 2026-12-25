#!/usr/bin/env python3
"""Reorder the fast runs (F_xxxx blocks) of a file from tools/recompz80.py by
how often they are entered, so the ones that run lie together in the I-cache.

usage: z80_hot_order.py IN.c HOT OUT.c [HOT...]

HOT: "PC count" lines (Z80_HOOK counts from the host, nathost with
NATIVE_SND_CFLAGS='-include z80hc.h'; counts of several files are added).
Every fast run ends in a goto (post() in recompz80.py), so their order in the
source changes only where the compiler places them, not what they do. Runs
entered at least once come first, most entered first; the rest keep their
order and get the cold attribute on their label."""
import re, sys
from pathlib import Path

src, out = sys.argv[1], sys.argv[3]
hot = {}
for h in [sys.argv[2]] + sys.argv[4:]:
    for ln in Path(h).read_text().split('\n'):
        if ln.strip():
            pc, n = ln.split()
            hot[int(pc, 16)] = hot.get(int(pc, 16), 0) + int(n)
lines = Path(src).read_text().split('\n')
lab = re.compile(r'^F_([0-9A-F]{4}):$')
first = next(i for i, l in enumerate(lines) if lab.match(l))
end = max(i for i, l in enumerate(lines[:]) if l == '}' and i > first)
blocks = []
cur = None
for l in lines[first:end]:
    m = lab.match(l)
    if m:
        cur = [int(m.group(1), 16), [l]]; blocks.append(cur)
    else:
        cur[1].append(l)
for a, b in blocks:	# each block ends in a goto: no fall through into the next one
    assert b[-1].startswith('\tgoto ') or b[-1].startswith('\treturn'), (hex(a), b[-1])
warm = sorted((b for b in blocks if hot.get(b[0], 0)), key=lambda b: -hot[b[0]])
cold = [b for b in blocks if not hot.get(b[0], 0)]
mid = []
for a, b in warm:
    mid += b
for a, b in cold:
    mid += [b[0] + ' __attribute__((cold));'] + b[1:]
Path(out).write_text('\n'.join(lines[:first] + mid + lines[end:]))
print(f'{out}: {len(warm)} runs entered first, {len(cold)} cold')
