#!/usr/bin/env python3
"""Compare the decoder (src/audio/adpcma.c, host build of check_adpcma.py)
with the MAME 0.264 renders: ymfm holds each ADPCM-A value for 3 FM samples,
so the decoded stream is sample-and-held at 48 kHz, scaled by the Neo Geo
route gain 0.98 (neogeo.cpp: ymsnd outputs 1/2 -> speakers at 0.98) and
aligned with the render (which starts at its threshold onset). Prints the
normalised correlation and the fitted gain per code.
  python3 tools/compare_adpcma_render.py [--count N]"""
import argparse, json, random, sys, wave
from pathlib import Path
import numpy as np
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import check_adpcma as C

def main():
    p = argparse.ArgumentParser(description=__doc__); p.add_argument('--count', type=int, default=0)
    a = p.parse_args()
    b = ROOT / 'build'; cat = json.loads((b / 'audio/catalogue.json').read_text())
    ents = [e for e in cat['adpcm_single'] + cat['adpcm_prefixed'] if e.get('repeat', 0) == 0 and e['end'] > e['start']]
    if a.count:
        random.seed(1); ents = random.sample(ents, a.count)
    out = C.run(b / 'adpcma_host', b / 'audio/vrom.bin', ['%x %x %x\n' % (e['start'] >> 8, e['end'] >> 8, e['level_pan']) for e in ents])
    R = 8e6 / 432; res = {}
    for e, x in zip(ents, out):
        with wave.open(str(ROOT / 'filesystem/audio-src' / ('a%s.wav' % e['code']))) as w:
            m = np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').reshape(-1, 2).astype(float)
        mm = m[:, 0 if e['level_pan'] & 0x80 else 1]
        t = np.arange(int(len(x) * 48000 / R))
        up = x[np.minimum((t * R / 48000).astype(int), len(x) - 1)].astype(float) * 0.98
        # onset: the render starts at the first sample above 48 (render_sound_commands.py)
        on = int(np.nonzero(np.abs(up) > 48)[0][0]) if (np.abs(up) > 48).any() else 0
        best = (-2, 0)
        for d in range(on - 60, on + 60):
            if d < 0: continue
            u = up[d:d + len(mm)]; v = mm[:len(u)]
            c = float((u * v).sum() / np.sqrt((u * u).sum() * (v * v).sum() + 1e-9))
            best = max(best, (c, d))
        d = best[1]; u = up[d:d + len(mm)]; v = mm[:len(u)]
        res[e['code']] = dict(corr=round(best[0], 5), offset=d - on, gain=round(float((u * v).sum() / ((u * u).sum() + 1e-9)), 4))
    c = np.array([r['corr'] for r in res.values()])
    print(json.dumps(dict(codes=len(res), corr_min=float(c.min()), corr_median=float(np.median(c)), corr_p05=float(np.percentile(c, 5)),
                          gain_median=float(np.median([r['gain'] for r in res.values()])),
                          worst=sorted(res.items(), key=lambda kv: kv[1]['corr'])[:5]), indent=1))

if __name__ == '__main__':
    main()
