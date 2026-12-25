#!/usr/bin/env python3
"""tools/p1_work.py LOG [NAME] [--skip N] [--worst K]: the work per step of a P1 measurement cartridge's run (make
pulstar-p1.z64 KOF_FRAME_LOG=1; its "KOF FT frame interval cpu z80 nhw video wait ..." lines, src/kof_main.c): step
n's work is its CPU (the native code, n's line) and the video of the picture it built (n + 1's line holds it). The
first N steps (2) are left out: the cartridge's start. Out: one line, the mean, p95 and worst (with its step) in ms,
CPU and video means, the steps over 16.896 and over 15 ms, and the K (10) worst steps with their parts."""
import re, sys
opt = lambda k, d: int(sys.argv[sys.argv.index(k) + 1]) if k in sys.argv else d
skip, K = opt('--skip', 2), opt('--worst', 10)
args = [a for i, a in enumerate(sys.argv[1:], 1) if not a.startswith('--') and sys.argv[i - 1] not in ('--skip', '--worst')]
path = args[0]; name = args[1] if len(args) > 1 else path
rows = {}
for l in open(path, errors='replace'):
    m = re.match(r'KOF FT (\d+) (\d+) (\d+) (\d+) (\d+) (\d+) (\d+)', l)
    if m: v = list(map(int, m.groups())); rows[v[0]] = v
fs = sorted(rows)
W = []
for n in fs[skip:]:
    if n + 1 in rows: c, v = rows[n][2], rows[n + 1][5]; W.append((c + v, n, c, v))
if not W: sys.exit('%s: no KOF FT lines' % path)
ws = sorted(w for w, *_ in W)
p95 = ws[min(len(ws) - 1, -(-95 * len(ws) // 100) - 1)]
mean = lambda x: sum(x) / len(x) / 1000
worst = max(W)
print('%s: %d steps, work mean %.2f p95 %.2f worst %.2f (step %d); cpu mean %.2f, video mean %.2f; over 16.896: %d, over 15: %d'
      % (name, len(W), mean([w for w, *_ in W]), p95 / 1000, worst[0] / 1000, worst[1], mean([c for _, _, c, _ in W]),
         mean([v for *_, v in W]), sum(w > 16896 for w, *_ in W), sum(w > 15000 for w, *_ in W)))
for w, n, c, v in sorted(W, reverse=True)[:K]: print('  step %d: work %.2f = cpu %.2f + video %.2f' % (n, w / 1000, c / 1000, v / 1000))
