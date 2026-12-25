#!/usr/bin/env python3
"""tools/turf_loops.py [CUT_DIR]: the loop of every looping recording of tools/turf_render.py / turf_cut.py, measured
on the recording itself (docs/TURF_SONIDO.md, casos 2 y 3). Writes CUT_DIR/loops.json.

Looping entries: the catalogue's (build/audio/turf_catalog.json) with no end in its window ('going').
  1. The period: the catalogue's, where the driver's slot pointers gave it ('slots'); else the strongest
     repetition of the recording's 10 ms loudness envelope from 20 s on (periods of 0.3 s up to a third of it).
  2. The period to the sample: the lag around it (+-25 ms) with the largest normalised correlation between two
     stretches one period apart, at a third of the recording, mono (L + R).
  3. The error of that loop on the recording: for each 1 s block of the second pass, the lag (+-25 ms) that
     best lines it up with the block one period earlier; the largest |lag| is the drift in ms (200-m1's lost ticks
     and the tracks' own loops: 6 ms a tick), and the residual after that best alignment is given in dB.
  4. The loop's start: the earliest 0.1 s block from which every block matches the one a period later (residual
     below -20 dB or both silent), to the end of the first pass.
Nothing is chosen by ear: what is used is what was measured, and the errors go in the doc as deviations."""
import json, subprocess, sys
from pathlib import Path
import numpy as np
RATE = 55556
ROOT = Path(__file__).resolve().parent.parent


def load(f):
    raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', str(f), '-f', 's16le', '-'], capture_output=True, check=True).stdout
    return np.frombuffer(raw, '<i2').reshape(-1, 2).astype(np.float64)


def ncc(a, b):
    a = a - a.mean(); b = b - b.mean(); d = np.sqrt((a * a).sum() * (b * b).sum())
    return float((a * b).sum() / d) if d else 0.0


def best_lag(x, s, L, W, R):
    """lag d in [-R, R] maximising the correlation of x[s:s+W] and x[s+L+d:s+L+d+W] (FFT)"""
    a = x[s:s + W]; b = x[s + L - R:s + L + R + W]
    if len(b) < W + 2 * R or not a.any(): return 0, 0.0
    n = 1 << int(np.ceil(np.log2(len(b) + W)))
    c = np.fft.irfft(np.fft.rfft(b, n) * np.conj(np.fft.rfft(a, n)), n)[:2 * R + 1]
    d = int(np.argmax(c)) - R
    return d, ncc(a, x[s + L + d:s + L + d + W])


def resid_db(a, b):
    e = ((a - b) ** 2).mean(); p = (a * a).mean()
    return -120.0 if p == 0 and e == 0 else (10 * np.log10(e / p) if p else 0.0)


def envelope_period(x, lo, hi):
    h = RATE // 100; e = np.abs(x[:len(x) // h * h]).reshape(-1, h).mean(1)
    e = e[2000:] if len(e) > 6000 else e[len(e) // 3:]
    e = e - e.mean(); n = 1 << int(np.ceil(np.log2(2 * len(e))))
    ac = np.fft.irfft(np.abs(np.fft.rfft(e, n)) ** 2, n)[:len(e) // 3]
    lo_i = max(30, int(lo * 100)); k = lo_i + int(np.argmax(ac[lo_i:min(len(ac), int(hi * 100))]))
    return k * h


def measure(x, L0):
    m = x.sum(1); R = int(0.025 * RATE); W = min(5 * RATE, L0 // 2)
    s = len(m) // 3
    if s + L0 + R + W > len(m): s = max(0, len(m) - L0 - R - W - 1)
    d, c = best_lag(m, s, L0, W, R); L = L0 + d
    # the start: blocks of 0.1 s matching a period later
    B = RATE // 10; ok = []
    for t in range(0, len(m) - L - B, B):
        a, b = m[t:t + B], m[t + L:t + L + B]
        ok.append((not a.any() and not b.any()) or resid_db(a, b) < -20)
    start = None
    for i in range(len(ok)):
        if all(ok[i:min(len(ok), i + L // B)]): start = i * B; break
    # drift over the second pass
    lags, res = [], []
    if start is not None:
        for t in range(start, min(start + L, len(m) - L - RATE - R), RATE):
            dd, cc = best_lag(m, t, L, RATE, R)
            if m[t:t + RATE].any(): lags.append(dd); res.append(resid_db(m[t:t + RATE], m[t + L + dd:t + L + dd + RATE]))
    return dict(period=L, period_s=L / RATE, corr=c, start=start, start_s=None if start is None else start / RATE,
                drift_ms=max([abs(v) for v in lags], default=None) and 1000 * max(abs(v) for v in lags) / RATE,
                lags=lags, resid_db_max=max(res, default=None), resid_db_median=float(np.median(res)) if res else None,
                passes=(len(m) - (start or 0)) / L)


def song_loop(x, s0, L0):
    """a sequenced song (200-m1's tracks, each with its own loop): the passes are alike but not the same samples, so
    the loop is measured on the 1 ms loudness envelope: the period from the driver's (catalogue) +-50 ms with the
    best correlation of the whole first pass against the second, then per 2 s block of the first pass the lag
    (+-120 ms) that best lines it up with the second pass: the timing error of looping the first pass (ms)"""
    h = 56; m = np.abs(x.sum(1)); e = m[:len(m) // h * h].reshape(-1, h).mean(1)
    s = int(round(s0 * RATE / h)); L = int(round(L0 / h)); R = 50
    best = max(range(-R, R + 1), key=lambda d: ncc(e[s:s + L], e[s + L + d:s + 2 * L + d]) if s + 2 * L + d <= len(e) else -1)
    Lb = L + best

    def blocks(Lb):
        lags = []; cs = []
        for t in range(s, s + Lb - 2000, 2000):
            a = e[t:t + 2000]
            if not a.any(): continue
            d = max(range(-120, 121), key=lambda d: ncc(a, e[t + Lb + d:t + Lb + d + 2000]))
            lags.append(d); cs.append(ncc(a, e[t + Lb + d:t + Lb + d + 2000]))
        return lags, cs
    lags, cs = blocks(Lb)
    if lags and np.median(lags):   # most blocks line up a whole number of ms away: the period is that much longer
        Lb += int(np.median(lags)); lags, cs = blocks(Lb)
    c = ncc(e[s:s + Lb], e[s + Lb:s + 2 * Lb])
    period = Lb * h
    # not before the first sound: a song whose first pass begins with silence (24: 0.772 s, no slot loops back to it,
    # its second pass sounds from the period on) would repeat that silence at every loop (the console's seam test,
    # tools/turf_aicheck.py --loops); a start inside the repeated material loops the same
    nz = np.nonzero(np.abs(x).max(1) > 50)[0]
    st = max(round(s0 * RATE), int(nz[0]) if len(nz) else 0)
    return dict(period=period, period_s=period / RATE, corr=c, start=st, start_s=st / RATE,
                drift_ms=float(max(abs(v) for v in lags)) if lags else None, drift_ms_median=float(np.median(np.abs(lags))) if lags else None,
                lags=lags, block_corr_min=min(cs) if cs else None, passes=(len(x) - s0 * RATE) / period)


def main():
    cut = Path(sys.argv[1] if len(sys.argv) > 1 else ROOT / 'build/audio/turf/cut')
    cat = {e['cmd']: e for e in json.loads((ROOT / 'build/audio/turf_catalog.json').read_text())}
    idx = json.loads((cut / 'cut.json').read_text()); out = {}
    for k in sorted(idx):
        e = cat.get(k)
        if not e or not e.get('going') or idx[k]['peak'] == 0: continue
        x = load(cut / f'{k}.flac')
        if e['kind'] == 'song' and e.get('how') == 'slots': r = song_loop(x, e['loop'][0], round(e['loop'][1] * RATE))
        elif e['kind'] == 'song':   # no loop on the recording: the song ends (its last notes), a track still going silent
            nz = np.nonzero(np.any(x != 0, axis=1))[0]
            print(k, 'ends: last sound at %.3f s of %.1f' % ((nz[-1] + 1) / RATE, len(x) / RATE)); out[k] = dict(ends=True); continue
        else:   # a looping effect (105C-105E: one ADPCM-A note re-keyed by its track, a period not whole in samples):
                # as a song, from its first period's end (the catalogue's start came from key-ons, not the slots)
            L0 = round(e['loop'][1] * RATE) if e.get('loop') else envelope_period(x.sum(1), 0.3, len(x) / RATE / 3)
            nz = np.nonzero(np.any(x != 0, axis=1))[0]; m = x.sum(1); R = int(0.025 * RATE)
            d, c = best_lag(m, len(m) // 3, L0, L0, R); L = L0 + d; st = int(nz[0]) + L
            lags = []; res = []
            for t in range(st, len(m) - 2 * L - R, L):   # every period against the next one
                dd, cc = best_lag(m, t, L, L, R); lags.append(dd); res.append(resid_db(m[t:t + L], m[t + L + dd:t + 2 * L + dd]))
            r = dict(period=L, period_s=L / RATE, corr=c, start=st, start_s=st / RATE, lags=lags,
                     drift_ms=1000 * max(abs(v) for v in lags) / RATE, drift_ms_median=1000 * float(np.median(np.abs(lags))) / RATE,
                     resid_db_max=max(res), resid_db_median=float(np.median(res)), passes=(len(m) - st) / L)
        r['how'] = e.get('how'); r['catalogue_s'] = e['loop'][1] if e.get('loop') else None
        out[k] = r
        print(k, 'period %.4f s (catalogue %s) corr %.4f start %s drift max %s median %s ms resid max %s dB block corr min %s passes %.1f' % (
            r['period_s'], r['catalogue_s'] and '%.4f' % r['catalogue_s'], r['corr'], r['start_s'] is not None and '%.3f' % r['start_s'],
            r['drift_ms'], r.get('drift_ms_median'), r.get('resid_db_max'), r.get('block_corr_min'), r['passes']), flush=True)
    (cut / 'loops.json').write_text(json.dumps(out, indent=1))


if __name__ == '__main__':
    main()
