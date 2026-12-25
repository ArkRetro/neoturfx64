#!/usr/bin/env python3
"""Correlate each isolated render with the gameplay capture at every real
write of that command (Metal Slug X method): the capture (capture_sound_latch
.lua, -wavwrite 48 kHz) mixes music and other effects, so the score is the
best normalised correlation of the render's first --window seconds within
-20..+80 ms of the frame in which the command's last byte was written.
A baseline draws the same renders at random capture positions.
  python3 tools/verify_sound_render.py build/cap1 build/audio/capture.json"""
import argparse, json, random, sys, wave
from pathlib import Path
import numpy as np
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from pack_audio import seconds
R = 48000

def load(p):
    with wave.open(str(p)) as w:
        return np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').reshape(-1, 2).astype(np.float64).mean(axis=1)

def best(cap, ref, at):
    n = len(ref); out = -1.0
    for d in range(-R // 50, R * 8 // 100, 24):
        s = at + d
        if s < 0 or s + n > len(cap): continue
        u = cap[s:s + n]; c = float((u * ref).sum() / np.sqrt((u * u).sum() * (ref * ref).sum() + 1e-9))
        out = max(out, c)
    return out

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('capture', type=Path); p.add_argument('summary', type=Path)
    p.add_argument('--window', type=float, default=0.25)
    a = p.parse_args()
    cap = load(a.capture / 'capture.wav')
    times = {}
    for l in open(a.capture / 'frames.jsonl'):
        e = json.loads(l); times[e['frame']] = seconds(e['time'])
    cmds = [c for c in json.loads(a.summary.read_text())['commands'] if c['kind'] in ('adpcm_prefixed', 'adpcm_single', 'fm_effects')]
    res = {}; random.seed(98)
    base = []
    for c in cmds:
        lab = ('f' if c['kind'] == 'fm_effects' else 'a') + c['code']
        ref = load(ROOT / 'filesystem/audio-src' / (lab + '.wav'))[:int(a.window * R)]
        at = int(times[c['frame'] - 1] * R)
        res.setdefault(lab, []).append(round(best(cap, ref, at), 3))
        base.append(round(best(cap, ref, random.randrange(R, len(cap) - R)), 3))
    out = dict(window_s=a.window, baseline=dict(n=len(base), median=float(np.median(base)), max=max(base)),
               sounds={k: dict(n=len(v), median=float(np.median(v)), max=max(v)) for k, v in sorted(res.items())})
    allv = [x for v in res.values() for x in v]
    out['all'] = dict(n=len(allv), median=float(np.median(allv)), above_0_5=sum(x > 0.5 for x in allv))
    print(json.dumps(out, indent=1))

if __name__ == '__main__':
    main()
