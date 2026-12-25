#!/usr/bin/env python3
"""tools/pul_rspocc.py SYMS LOG F0 F1: the RSP's busy time per VI field and per game frame in frames F0..F1 of an ares log with
ARES_RSPPROF=1 (B's ares-rsp, docs/AUDIO.md 7.2e), by microcode (SYMS: mips64-elf-nm lines of the ROM's rsp_*_text_start),
and what one picture per 16.896 ms would need (audio per time + image per picture + rspq). ares times the RSP's
pipeline (dual issue, register and load/store stalls, DMA at 3 clocks per 8 bytes) but runs the RDP at once, so
no RSP wait on a full RDP FIFO is in these figures."""
import sys, re, bisect, collections
syms = sorted((int(l.split()[0], 16) & 0x1fffffff, l.split()[2].replace('_text_start', '')) for l in open(sys.argv[1]) if 'rsp_' in l)
sa = [a for a, _ in syms]
def name(k):
    i = bisect.bisect_right(sa, k) - 1
    return syms[i][1] if i >= 0 and k - sa[i] < 0x2000 else f'{k:x}'
f0, f1 = int(sys.argv[3]), int(sys.argv[4])
AUD = {'rsp_fmeng', 'rsp_fmv', 'rsp_mix', 'rsp_mixer'}; IMG = {'rsp_colour', 'rsp_rects', 'rsp_rdpq'}
fields = []; fr = None; per = collections.defaultdict(lambda: collections.Counter()); ft = {}
for l in open(sys.argv[2], errors='replace'):
    if l.startswith('KOF FT '):
        p = l.split(); fr = int(p[2]); ft[fr] = int(p[3]); continue
    if l.startswith('RSPPROF field='):
        m = re.match(r'RSPPROF field=(\d+) halt=(\d+) busy=(\d+)(.*)', l)
        h, b = int(m[2]), int(m[3]); tot = h + b
        if not tot or fr is None or not (f0 <= fr + 1 <= f1): continue
        ms = 1000 / 60.0 / tot   # ms per clock (a VI field is 1/60 s of the RSP's clocks)
        c = collections.Counter()
        for kv in m[4].split():
            k, v = kv.split(':'); c[name(int(k, 16))] += int(v) * ms
        fields.append((b * ms, c))
        per[fr + 1].update(c); per[fr + 1]['_busy'] += b * ms; per[fr + 1]['_fields'] += 1
def st(xs):
    xs = sorted(xs); n = len(xs)
    return f'mean {sum(xs)/n:6.2f}  p95 {xs[int(0.95*(n-1))]:6.2f}  max {xs[-1]:6.2f}' if n else 'none'
print(f'frames {f0}-{f1}: {len(fields)} VI fields, {len(per)} frames')
print('per VI field (16.67 ms), RSP busy ms:', st([b for b, _ in fields]))
for g, S_ in (('audio', AUD), ('image', IMG)):
    print(f'  {g:6} per field:', st([sum(v for k, v in c.items() if k in S_) for _, c in fields]))
print('  queue/other per field:', st([sum(v for k, v in c.items() if k not in AUD | IMG) for _, c in fields]))
keys = collections.Counter()
for _, c in fields: keys.update(c)
print('  by microcode, mean ms per field:', ', '.join(f'{k} {v/len(fields):.2f}' for k, v in keys.most_common()))
# at 60 fps: audio per 16.896 ms of time + image per picture (each game frame here built one picture)
aud = [sum(v for k, v in c.items() if k in AUD) * 16.896 / 16.667 for _, c in fields]
img = [sum(v for k, v in per[f].items() if k in IMG) for f in per]
oth = [sum(v for k, v in per[f].items() if not k.startswith('_') and k not in AUD | IMG) / max(per[f]['_fields'], 1) for f in per]
print('per game frame, RSP busy ms:', st([per[f]['_busy'] for f in per]), ' (frame interval', st([ft.get(f, 0) / 1000 for f in per]) + ')')
print('  image per picture:', st(img))
ma = sum(aud) / len(aud); xa = max(aud); mi = sum(img) / len(img); xi = sorted(img)[int(0.95 * (len(img) - 1))]; xm = max(img); mo = sum(oth) / len(oth)
print(f'at 60 fps (one picture per 16.896 ms): need mean {ma + mi + mo:.2f} ms (audio {ma:.2f} + image {mi:.2f} + queue {mo:.2f}); '
      f'p95-image {ma + xi + mo:.2f}; worst {xa + xm + mo:.2f}; free mean {16.896 - (ma + mi + mo):.2f}, worst {16.896 - (xa + xm + mo):.2f}')
