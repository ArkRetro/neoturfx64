#!/usr/bin/env python3
"""YM2610 register-log replay (lane C).

Reads the ym.log written by tools/mame/render_sound_commands.lua with
KOF_YM_LOG=1 (every Z80 write to ports 04-07 from boot, with the Z80's local
time), turns it into a schedule of (sample index, port, data) at the chip's
output rate (8 MHz/144 = 55555 Hz, OPN_FIDELITY_MED as in MAME's
ym2610_device), and replays it through MAME 0.264's unmodified ymfm
(tools/ym2610/ym2610_ref.cpp, built here). MAME updates the stream up to
stream_buffer::time_to_buffer_index(t, round_up=true) before a write
(sound.cpp), so a write at t applies before sample sec*55555 +
ceil(atto / m_sample_attos), m_sample_attos = ceil(1e18 / 55555).

  ym2610_replay.py build/ym/m32 [--ymfm MAME/3rdparty/ymfm/src]
Writes schedule.bin and ref.bin (int32 FM L, FM R, SSG per sample) in that
directory and compares the replay, mixed with the Neo Geo routes (neogeo.cpp:
SSG 0.28 to both speakers, FM L/R 0.98), with MAME's -wavwrite render."""
import argparse, json, struct, subprocess, sys, wave
from pathlib import Path
import numpy as np
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
RATE = 8000000 // 144
SA = (10 ** 18 + RATE - 1) // RATE   # stream_buffer m_sample_attos (rounded up)

def schedule(log):
    out = bytearray()
    last = 0
    for line in open(log):
        sec, atto, port, data, pc = map(int, line.split())
        idx = sec * RATE + (atto + SA - 1) // SA
        assert idx >= last; last = idx
        out += struct.pack('<IBB', idx, port & 3, data)
    return bytes(out), last

def build(ymfm, exe):
    src = ROOT / 'tools/ym2610/ym2610_ref.cpp'
    if not exe.exists() or exe.stat().st_mtime < src.stat().st_mtime:
        subprocess.run(['g++', '-O2', '-std=c++14', '-I', ymfm, str(src)] + [str(Path(ymfm) / f) for f in
                       ('ymfm_opn.cpp', 'ymfm_adpcm.cpp', 'ymfm_ssg.cpp')] + ['-o', str(exe)], check=True)

def main():
    p = argparse.ArgumentParser()
    p.add_argument('work', type=Path)
    p.add_argument('--ymfm', default='/home/user/ws-anim-tools/mame0264/3rdparty/ymfm/src')
    p.add_argument('--vrom', type=Path, default=ROOT / 'build/ym/vrom_full.bin')
    a = p.parse_args()
    exe = ROOT / 'build/ym/ym2610_ref'
    build(a.ymfm, exe)
    sch, last = schedule(a.work / 'ym.log')
    (a.work / 'schedule.bin').write_bytes(sch)
    ev = [json.loads(l) for l in open(a.work / 'render.jsonl')]
    def t(s):   # "0073.463,807,999" -> seconds
        return float(s.replace(',', ''))
    end = t(ev[-1]['time'])
    total = int(end * RATE) + 1
    with open(a.work / 'ref.bin', 'wb') as f:
        subprocess.run([str(exe), str(a.vrom), str(a.work / 'schedule.bin'), str(total)], stdout=f, check=True)
    ref = np.fromfile(a.work / 'ref.bin', dtype='<i4').reshape(-1, 3).astype(np.float64)
    mix = np.stack([0.98 * ref[:, 0] + 0.28 * ref[:, 2], 0.98 * ref[:, 1] + 0.28 * ref[:, 2]], axis=1)
    with wave.open(str(a.work / 'render.wav')) as w:
        mame = np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').reshape(-1, 2).astype(np.float64)
    from pack_audio import resample
    # compare 2^20-sample windows (21.8 s at 48 kHz) of the song, aligned
    # by FFT cross-correlation
    s0 = t([e for e in ev if e['kind'] == 'start'][0]['time'])
    r = resample(mix, RATE, int(len(mix) * 48000 / RATE))
    wins = []
    n = 2 ** 20
    for st in range(int(s0 * 48000) + 48000, int(end * 48000) - n - 48000, n):
        x = mame[st:st + n, 0]; y = r[st:st + n, 0]
        X = np.fft.irfft(np.fft.rfft(x, 2 * n) * np.conj(np.fft.rfft(y, 2 * n)))
        lag = int(np.argmax(np.abs(X))); lag = lag if lag < n else lag - 2 * n
        xx = mame[st + lag:st + lag + n]; yy = r[st:st + n]
        wins.append(dict(start_s=round(st / 48000, 2), lag_48k=lag,
                         corr=round(float((xx * yy).sum() / np.sqrt((xx ** 2).sum() * (yy ** 2).sum())), 5),
                         gain=round(float((xx * yy).sum() / (yy ** 2).sum()), 4)))
    res = dict(writes=len(sch) // 6, last_write_sample=last, samples=total, rate=RATE,
               vs_mame_wav=wins,
               peak_fm=int(np.abs(ref[:, :2]).max()), peak_ssg=int(np.abs(ref[:, 2]).max()))
    (a.work / 'replay.json').write_text(json.dumps(res, indent=1) + '\n')
    print(json.dumps(res))

if __name__ == '__main__':
    main()
