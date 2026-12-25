#!/usr/bin/env python3
"""Compare YM2610 model samples with MAME 0.264's own WAV (-wavwrite at
-samplerate 55555, which equals the YM2610 stream rate 8 MHz / 144: no
resampler, sound.cpp optimize_resampler).

MAME's path (neogeo.cpp routes, disound.cpp mixer, speaker.cpp, sound.cpp):
  ymfm int32 -> put_int: float(v) * (1.0f / 32768)
  lspeaker: input 0 = SSG * 0.28f (copy), += FM L * 0.98f; rspeaker FM R
  finalmix: clamp to [-1, 1], s16(sample * 32767.0) (double, truncation)
(the compressor scale stays 1.0 while no sample passes 1.0: reported).
WAV sample j is stream sample mame_wav_index.wav_index()[j] (the periodic
update's sample period truncates, the stream buffer's rounds up: the view
of the second update starts one sample early).

  wav_check.py MODEL.bin MAME.wav
MODEL.bin: int32 FM L, FM R, SSG per sample (snd_loop SND_LOOP_DUMP)."""
import sys, wave
from pathlib import Path
import numpy as np
sys.path.insert(0, str(Path(__file__).resolve().parent))
from mame_wav_index import wav_index
m = np.fromfile(sys.argv[1], dtype='<i4').reshape(-1, 3)
w = wave.open(sys.argv[2])
assert w.getframerate() == 55555 and w.getnchannels() == 2 and w.getsampwidth() == 2
ref = np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').reshape(-1, 2)
f = np.float32
k = f(1.0) / f(32768)
ssg = m[:, 2].astype(f) * k * f(0.28)
mix = np.stack([ssg + m[:, 0].astype(f) * k * f(0.98), ssg + m[:, 1].astype(f) * k * f(0.98)], 1).astype(f)
over = int((np.abs(mix) > 1.0).sum())
exp = np.trunc(np.clip(mix, f(-1), f(1)).astype(np.float64) * 32767.0).astype(np.int16)
idx = np.array(wav_index(len(ref)))
n = int((idx < len(exp)).sum())
exp = exp[idx[:n]]
d = np.nonzero((exp[:n] != ref[:n]).any(1))[0]
print(f'model {len(m)} samples, MAME {len(ref)}; compared {n}; over 1.0: {over}; differing {len(d)}')
if len(d):
    print('first differing samples:', d[:10].tolist(), 'at seconds', [round(x / 55555, 4) for x in d[:3]])
    for i in d[:5]: print(i, 'model', exp[i].tolist(), 'MAME', ref[i].tolist(), 'raw', m[idx[i]].tolist())
nz = np.nonzero(ref[:n].any(1))[0]
print('nonzero MAME samples', len(nz), 'first', nz[:1].tolist())
sys.exit(1 if len(d) else 0)
