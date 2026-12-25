#!/usr/bin/env python3
"""tools/turf_pcma_busy.py [RENDER_DIR]: for each song recording of tools/turf_render.py, from its ym.log (every Z80
write to the YM2610), how many of the six ADPCM-A channels are sounding at each moment, and the share of the song's
time in which all six are (docs/TURF_SONIDO.md, caso 1).

Why: 200-m1 gives an effect's note a channel by the allocator 4A03 / 4389 (ADPCM-A: 480E, the six blocks from F907):
among the channels of the note's type, an idle one first (score 2-3), else the busy channel with the largest
priority byte, only if that byte >= the effect track's (49CA). The music's priorities are 00 and FC-FF, the effects'
0A-1F. So an effect takes no music note while a channel is idle; it cuts one only when all six are sounding.
A channel sounds from its key-on (port B reg 00, bit 7 clear) until its sample's end, (end - start + 1) x 256 bytes
at 2 samples a byte and 8 MHz / 432, or a dump (reg 00, bit 7 set) or a new key-on of the channel."""
import sys
from pathlib import Path
A_RATE = 8e6 / 432


def song_stats(d):
    regs = [0] * 256; addr = 0; on = [None] * 6; ends = [0.0] * 6; t_start = None
    import json
    ev = [json.loads(l) for l in open(d / 'render.jsonl')]
    t_of = lambda s: int(s.split('.')[0]) + float('0.' + s.split('.')[1].replace(',', ''))
    w = [t_of(e['time']) for e in ev if e['kind'] == 'write']; t0 = w[-1]
    t1 = [t_of(e['time']) for e in ev if e['kind'] == 'end'][0]
    spans = []   # (start, end) per channel note
    for l in open(d / 'ym.log'):
        s, at, port, v, pc = map(int, l.split()); t = s + at / 1e18
        if port == 6: addr = v; continue
        if port != 7: continue
        regs[addr] = v
        if addr == 0 and t >= t0:
            for c in range(6):
                if v >> c & 1:
                    if on[c] is not None: spans.append((c, on[c], min(t, ends[c])))
                    on[c] = None
                    if not v & 0x80:
                        st = regs[0x10 + c] | regs[0x18 + c] << 8; en = regs[0x20 + c] | regs[0x28 + c] << 8
                        on[c] = t; ends[c] = t + (en - st + 1) * 512 / A_RATE
    for c in range(6):
        if on[c] is not None: spans.append((c, on[c], min(t1, ends[c])))
    pts = sorted([(a, 1) for c, a, b in spans] + [(b, -1) for c, a, b in spans])
    n = 0; last = t0; full = 0.0; hist = [0.0] * 7; first_full = None
    for t, k in pts:
        hist[n] += t - last
        if n == 6: full += t - last
        n += k; last = t
        if n == 6 and first_full is None: first_full = t - t0
    hist[n] += t1 - last
    per = [sum(b - a for c2, a, b in spans if c2 == c) for c in range(6)]
    return t1 - t0, full, hist, per, len(spans), first_full


if __name__ == '__main__':
    root = Path(sys.argv[1] if len(sys.argv) > 1 else 'build/audio/turf/render')
    print('song  window_s  keyons  all6_s  all6_%  first_all6_s  time_with_n_sounding_% (n=0..6)  per_channel_busy_%')
    for d in sorted(root.glob('b_00*')):
        T, full, hist, per, n, ff = song_stats(d)
        print('%s  %7.1f  %6d  %6.2f  %5.2f  %s  %s  %s' % (d.name[2:], T, n, full, 100 * full / T, '-' if ff is None else '%.1f' % ff,
              ' '.join('%.1f' % (100 * h / T) for h in hist), ' '.join('%.0f' % (100 * p / T) for p in per)))
