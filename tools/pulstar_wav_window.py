#!/usr/bin/env python3
"""The sound of a window against MAME 0.264's -wavwrite (-samplerate 55555, the YM2610 stream rate: no resampler),
as tools/ym2610/wav_check.py compares a whole run: MODEL.bin is snd_cpu's samples from power-on (int32 FM L, FM R,
SSG; tools/recomp/nathost.c NATHOST_SND_DUMP), mixed as MAME does (neogeo.cpp routes, put_int, the 0.28 / 0.98
gains, s16(x * 32767.0)), and WAV sample j is stream sample mame_wav_index.wav_index()[j]. Per window (seconds
from power-on): the samples compared, how many differ, the Pearson correlation per channel and the RMS level.

  pulstar_wav_window.py MODEL.bin MAME.wav FROM_S:TO_S [FROM_S:TO_S ...]"""
import sys, wave
from pathlib import Path
import numpy as np
sys.path.insert(0, str(Path(__file__).resolve().parent / 'ym2610'))
from mame_wav_index import wav_index
RATE = 55555
m = np.memmap(sys.argv[1], dtype='<i4', mode='r').reshape(-1, 3)
w = wave.open(sys.argv[2])
assert w.getframerate() == RATE and w.getnchannels() == 2 and w.getsampwidth() == 2
nw = w.getnframes()
idx = np.array(wav_index(nw))
f = np.float32
k = f(1.0) / f(32768)
bad = 0
for win in sys.argv[3:]:
    a, b = (int(float(x) * RATE) for x in win.split(':'))
    b = min(b, nw)
    w.setpos(a)
    ref = np.frombuffer(w.readframes(b - a), dtype='<i2').reshape(-1, 2)
    j = idx[a:b]
    ok = j < len(m)
    j, ref = j[ok], ref[ok]
    s = np.asarray(m[j])
    ssg = s[:, 2].astype(f) * k * f(0.28)
    mix = np.stack([ssg + s[:, 0].astype(f) * k * f(0.98), ssg + s[:, 1].astype(f) * k * f(0.98)], 1).astype(f)
    exp = np.trunc(np.clip(mix, f(-1), f(1)).astype(np.float64) * 32767.0).astype(np.int16)
    d = int((exp != ref).any(1).sum()); bad += d
    corr = []
    for c in range(2):
        x, y = exp[:, c].astype(np.float64), ref[:, c].astype(np.float64)
        corr.append(float(np.corrcoef(x, y)[0, 1]) if x.std() and y.std() else float('nan'))
    rms = float(np.sqrt((ref.astype(np.float64) ** 2).mean()))
    print(f'{win} s: {len(ref)} samples, {d} different, correlation L {corr[0]:.6f} R {corr[1]:.6f}, MAME RMS {rms:.1f}, '
          f'nonzero {int(ref.any(1).sum())}')
sys.exit(1 if bad else 0)
