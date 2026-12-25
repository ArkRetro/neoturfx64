#!/usr/bin/env python3
"""tools/p3_sim.py: P3's sound (src/audio/p3_sound.c's rules, the same code path in Python) driven by the 68000's
latch writes of a MAME run (tools/mame/p3_phase1.lua: debug.log's P3W/P3F lines and frames.tsv), mixed from
tools/p3_pack.py's WAVs (pack/wav, --keep-wav), against that run's own -wavwrite: does the right command sound at the
right time, and how far is the mix from MAME's (P3, docs/P3_SONIDO.md).

  python3 -I tools/p3_sim.py --run build/audio/p3/phase1 --pack build/audio/p3/pack --from 6000 --to 9000

Prints: the commands of the stretch and what the rule did with each (played on which channel, dropped, ignored);
per command start, the lag (samples) that best lines up the P3 mix with MAME's around it; and for the stretch the
residual energy of MAME - P3 against MAME's energy (dB), in 100 ms windows (median, worst)."""
import argparse, json, re, struct, wave
from pathlib import Path
import numpy as np

FPS = 59.185606
CLOCK68K = 12e6


def t_of(s):
    a, b = s.split('.'); return int(a) + float('0.' + b.replace(',', ''))


def writes(run):
    ftime = {int(f): t_of(t) for f, t in (l.split('\t') for l in open(run / 'frames.tsv'))}
    out, fc = [], None
    for l in open(run / 'debug.log', errors='replace'):
        m = re.match(r'P3F (\d+) (\d+)', l)
        if m: fc = (int(m[1]), int(m[2])); continue
        m = re.match(r'P3W ([0-9A-F]+) (\d+)', l)
        if m and fc and fc[0] in ftime:
            out.append((fc[0], ftime[fc[0]] + (int(m[2]) - fc[1]) / CLOCK68K, int(m[1], 16)))
    return out


class P3:
    """src/audio/p3_sound.c, step for step: channel 0 the ADPCM-B slot FCD0, channels 1-3 the ADPCM-A slots
    FBEC/FBF5/FBFE (YM2610 channels 3-5)."""
    def __init__(self, index, rate):
        self.e, self.rate = index, rate
        self.sfx_off = True                      # FE31 = FF after the driver's reset (00F2)
        self.slot = [None, None, None]          # (cmd, priority, start time)
        self.ch = [None] * 4                     # (cmd, start time) playing
        self.log = []

    def busy(self, i, t):
        s = self.slot[i]
        if s is None: return False
        e = self.e[s[0]]
        if e['flags'] & 1: return True           # a looping record: restarted by the driver, never freed
        return (t - s[2]) * self.rate < e['busy']

    def cmd(self, t, c):
        e = self.e[c]
        if c == 0x03:                            # 0D1F: reset, everything silent, FE30 = FE31 = FF
            self.ch = [None] * 4; self.slot = [None, None, None]; self.sfx_off = True; self.log.append((t, c, 'reset')); return
        if c == 0x07: self.sfx_off = False; self.log.append((t, c, 'on')); return
        if c < 0x20: self.log.append((t, c, 'system, not played')); return
        if not e['kind']: self.log.append((t, c, 'no record')); return
        if self.sfx_off: self.log.append((t, c, 'off')); return
        if e['kind'] == 2:                       # 04C3: slot FCD0, priority 0 in every record: always replaced
            self.ch[0] = (c, t); self.log.append((t, c, 'B')); return
        pick = next((i for i in range(3) if not self.busy(i, t)), None)          # 0376: the first free slot
        if pick is None:
            pick = next((i for i in range(3) if self.slot[i][1] >= e['priority']), None)   # ... or the first not more important
        if pick is None: self.log.append((t, c, 'dropped')); return
        self.slot[pick] = (c, e['priority'], t); self.ch[1 + pick] = (c, t); self.log.append((t, c, 'A%d' % pick))

    def render(self, events, t0, t1, wavs):
        n = int((t1 - t0) * self.rate); mix = np.zeros(n, np.float64)
        # each channel's play: from its start to the next start on that channel or a reset
        plays = []; cur = [None] * 4
        for t, c in events:
            before = list(self.ch); self.cmd(t, c)
            for k in range(4):
                if self.ch[k] is not before[k]:
                    if cur[k]: plays.append((k, cur[k][0], cur[k][1], t))
                    cur[k] = self.ch[k]
        for k in range(4):
            if cur[k]: plays.append((k, cur[k][0], cur[k][1], t1))
        for k, c, ts, te in plays:
            x = wavs[c]; ent = self.e[c]
            a = int(round((ts - t0) * self.rate)); b = int(round((te - t0) * self.rate))
            if b <= 0 or a >= n: continue
            want = b - a
            if ent['flags'] & 1 and want > len(x):   # loop: the file then its loop part again and again
                lo, body = ent['loop_offset'], x[ent['loop_offset']:]
                reps = (want - len(x)) // len(body) + 1
                x = np.concatenate([x] + [body] * reps)
            seg = x[:want]
            s0 = max(a, 0); mix[s0:a + len(seg)] += seg[s0 - a:min(len(seg), n - a)]
        return mix


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--run', type=Path, required=True)
    p.add_argument('--pack', type=Path, required=True)
    p.add_argument('--from', dest='f0', type=int, default=6000)
    p.add_argument('--to', dest='f1', type=int, default=9000)
    a = p.parse_args()
    info = json.loads((a.pack / 'pack.json').read_text())
    rate = next(iter(info.values()))['rate']
    raw = (a.pack / 'wav64/index.bin').read_bytes()[8:]
    index = {}
    for c in range(256):
        kind, prio, flags, _, busy, n = struct.unpack_from('>BBBBII', raw, 12 * c)
        index[c] = {'kind': kind, 'priority': prio, 'flags': flags, 'busy': busy, 'samples': n,
                    'loop_offset': info.get('%02x' % c, {}).get('loop_offset', 0)}
    wavs = {}
    for c in range(256):
        f = a.pack / 'wav' / ('%02x.wav' % c)
        if f.exists():
            w = wave.open(str(f)); wavs[c] = np.frombuffer(w.readframes(w.getnframes()), '<i2').astype(np.float64)
    ftime = {int(f): t_of(t) for f, t in (l.split('\t') for l in open(a.run / 'frames.tsv'))}
    t0, t1 = ftime[a.f0], ftime[a.f1]
    ev = [(t, c) for f, t, c in writes(a.run) if t < t1 and c != 0]
    sim = P3(index, rate)
    mix = sim.render(ev, t0, t1, wavs)
    w = wave.open(str(a.run / 'phase1.wav')); assert w.getframerate() == rate
    pcm = np.frombuffer(w.readframes(w.getnframes()), '<i2').reshape(-1, 2)[:, 0].astype(np.float64)
    ref = pcm[int(t0 * rate):int(t0 * rate) + len(mix)]
    mix = np.clip(mix, -32768, 32767)
    seen = [(t, c, what) for t, c, what in sim.log if t >= t0]
    kinds = {}
    for _, c, what in seen: kinds[what[0] if what[0] in 'AB' else what] = kinds.get(what[0] if what[0] in 'AB' else what, 0) + 1
    print('commands in frames %d-%d: %d  %s' % (a.f0, a.f1, len(seen), kinds))
    lags = []
    for t, c, what in seen:
        if what[0] not in 'AB': continue
        s = int((t - t0) * rate)
        if s < 400 or s + 4000 > len(mix): continue
        r = ref[s:s + 3000]; best = None
        for lag in range(-200, 201, 1):
            m = mix[s + lag:s + lag + 3000]
            if not m.any(): continue
            e = np.sum((r - m) ** 2)
            if best is None or e < best[1]: best = (lag, e)
        if best: lags.append(best[0])
    if lags:
        lags = np.array(lags); print('start lag P3 vs MAME (samples at %d Hz): median %d, |lag| <= 2: %d of %d, max |lag| %d'
                                      % (rate, np.median(lags), np.sum(np.abs(lags) <= 2), len(lags), np.abs(lags).max()))
    # the driver's own key-ons in the run (ym.log): each P3 play against the YM2610 key-on of its channel
    kon = []
    if (a.run / 'ym.log').exists():
        addr = {4: 0, 6: 0}
        for l in open(a.run / 'ym.log'):
            s_, at, port, d, pc = map(int, l.split()); t = s_ + at / 1e18
            if port in (4, 6): addr[port] = d
            elif port == 7 and addr[6] == 0 and not d & 0x80:
                for i in range(3):
                    if d & (8 << i): kon.append((t, 'A%d' % i))
            elif port == 5 and addr[4] == 0x10 and d == 0x80: kon.append((t, 'B'))
        ok = bad = 0; klags = []; worst = []
        for t, c, what in seen:
            if what[0] in 'AB':
                k = next((x for x in kon if t <= x[0] < t + 0.05), None)
                if k and k[1] == what:
                    ok += 1; klags.append((k[0] - t) - info['%02x' % c]['keyon_s'])
                else: bad += 1; worst.append((round(t - t0, 4), '%02X' % c, what, k and k[1]))
        klags = np.array(klags) * 1000
        print('key-ons: %d on the channel P3 chose, %d not (%s); latency vs the isolated render: median %.2f ms, '
              'min %.2f, max %.2f' % (ok, bad, worst[:8], np.median(klags), klags.min(), klags.max()))
        dropped = [(t, c) for t, c, what in seen if what == 'dropped']
        hit = sum(1 for t, c in dropped if any(t <= x[0] < t + 0.02 and x[1][0] == 'A' for x in kon))
        print('dropped by the rule: %d, of which the driver keyed on an ADPCM-A channel within 20 ms: %d' % (len(dropped), hit))
    # loudness: RMS in 10 ms windows, P3 against MAME (dB), where MAME is not near silence
    w10 = rate // 100; env = []
    for i in range(0, len(mix) - w10, w10):
        r = np.sqrt(np.mean(ref[i:i + w10] ** 2)); m = np.sqrt(np.mean(mix[i:i + w10] ** 2))
        if r > 100: env.append(20 * np.log10(max(m, 1) / r))
    env = np.abs(np.array(env))
    print('loudness per 10 ms, |P3 - MAME|: median %.2f dB, 90%% %.2f dB, 99%% %.2f dB (%d windows)'
          % (np.median(env), np.percentile(env, 90), np.percentile(env, 99), len(env)))
    win = rate // 10; res = []
    for i in range(0, len(mix) - win, win):
        r = ref[i:i + win]; d = r - mix[i:i + win]; er = np.sum(r ** 2)
        if er > 1e6: res.append(10 * np.log10(np.sum(d ** 2) / er + 1e-12))
    res = np.array(res)
    print('residual MAME-P3 per 100 ms (dB vs MAME): median %.1f, 90%% %.1f, worst %.1f, windows %d; whole stretch %.1f dB'
          % (np.median(res), np.percentile(res, 90), res.max(), len(res),
             10 * np.log10(np.sum((ref - mix) ** 2) / np.sum(ref ** 2))))


if __name__ == '__main__':
    main()
