#!/usr/bin/env python3
"""tools/turf_aicheck.py ARES_LOG MAME_DIR [OUT.tsv]: what the cartridge outputs, against MAME 0.264.
ARES_LOG: a replay build with make TF_AIDUMP=1 (src/audio/turf_sound.c: every AI buffer, "KOF AI n ms_left base64",
and every command with the sample it starts at, "KOF SNDCMD frame code sample"). MAME_DIR: the same inputs in
tools/mame/run_probe.sh with probe_watch.lua KOF_REPLY=1 (reply.log: the latch's bytes with their 68000 cycle) and
-wavwrite DIR/round.wav at 55 556 Hz.
For every command that starts a sound (song, effect, coin), in a window from its sample to the next one's (at most 1 s):
 - item: where the recorded item (build/audio/turf/cut, as packed) is in the output, from the command's sample (ms), its
   normalised correlation, and the drift between the window's two halves (rate);
 - mix: the output against MAME's sound from the latch write (aligned within +-80 ms), per side: level (dB), correlation,
   and the correlation with the other side (a swap shows as other > same);
 - delay: from the command's VBlank to its first sample at the DAC, the AI's queue then (ms).
And the whole output's clipped samples (|s| = 32767/-32768)."""
import base64, ctypes, difflib, re, struct, subprocess, sys, wave
from pathlib import Path
import numpy as np
sys.path.insert(0, str(Path(__file__).resolve().parent))
from turf_pack import resample, load
ROOT = Path(__file__).resolve().parent.parent
FS = 32000; MR = 55556


def port_log(p):
    bufs, left, cmds = [], [], []
    for ln in open(p, 'rb'):
        if ln.startswith(b'KOF AI '):
            _, _, n, ms, b = ln.split(b' ', 4)
            a = np.frombuffer(base64.b64decode(b.strip())[:5120], '>i2').reshape(-1, 2)
            assert int(n) == len(bufs), (int(n), len(bufs))
            bufs.append(a); left.append(int(ms))
        elif ln.startswith(b'KOF SNDCMD '):
            f = ln.split()
            if len(f) >= 5: cmds.append((int(f[2]), int(f[3], 16), int(f[4])))
    return np.concatenate(bufs).astype(np.float64), left, cmds


def events(cmds):
    """(index, word name, kind) of the commands that start a sound, by the cartridge's rules"""
    mode = 0; out = []
    for i, (fr, c, pos) in enumerate(cmds):
        if c >= 0x100: out.append((i, '%04X' % c, 'port')); continue
        if c == 0x03: mode = 0; continue
        if c == 0x01: continue
        if c == 0x0F: out.append((i, '0F', 'coin')); continue
        if c < 0x20: mode = c; continue
        if mode == 0: out.append((i, '00%02X' % c, 'song'))
        elif 0x10 <= mode <= 0x1F: out.append((i, '%02X%02X' % (mode, c), 'effect'))
        elif mode == 0x0A: out.append((i, 'fade %02X' % c, 'fade'))
    return out


def xcorr(x, y, lo, hi):
    """lag k in [lo, hi] maximising sum x[k + t] y[t] (x longer), normalised; x indexed from 0"""
    n = len(y); best = (-2, 0)
    X = np.fft.rfft(x, 1 << int(np.ceil(np.log2(len(x) + n)))); Y = np.fft.rfft(y, len(X) * 2 - 2)
    c = np.fft.irfft(X * np.conj(Y))
    ey = np.sqrt(np.sum(y * y)) or 1
    cs = np.concatenate([[0], np.cumsum(x * x)])
    for k in range(max(lo, 0), min(hi, len(x) - n) + 1):
        ex = np.sqrt(cs[k + n] - cs[k]) or 1
        v = c[k] / (ex * ey)
        if v > best[0]: best = (v, k)
    return best


def main():
    log, md = sys.argv[1], Path(sys.argv[2]); out = sys.argv[3] if len(sys.argv) > 3 else None
    port, left, cmds = port_log(log)
    print(f'port: {len(port)} samples ({len(port) / FS:.1f} s), {len(cmds)} commands')
    clip = int(np.sum(np.abs(port) >= 32767)); print(f'clipped samples: {clip} (peak {int(np.max(np.abs(port)))})')
    w = wave.open(str(md / 'round.wav')); assert w.getframerate() == MR
    mame = np.frombuffer(w.readframes(w.getnframes()), '<i2').reshape(-1, 2)
    mame = resample(mame, FS / MR).astype(np.float64)
    mw = [(int(m.group(3)), int(m.group(2), 16)) for m in re.finditer(r'IOW pc=(\S+) a=320000 d=(\S+) c=(\d+)', open(md / 'reply.log').read())]
    sm = difflib.SequenceMatcher(None, [c for _, c, _ in cmds], [b for _, b in mw], autojunk=False)
    pm = {}
    for a, b, n in sm.get_matching_blocks():
        for k in range(n): pm[a + k] = b + k
    print(f'commands matched with MAME: {len(pm)} of {len(cmds)} (MAME {len(mw)})')
    items = {}
    ev = events(cmds); rows = []
    for j, (i, name, kind) in enumerate(ev):
        if kind == 'fade' or i not in pm: continue
        P = cmds[i][2]; T = mw[pm[i]][0] / 12e6
        nxt = cmds[ev[j + 1][0]][2] if j + 1 < len(ev) else len(port)
        W = min(FS, nxt - P)
        if W < FS // 10 or P + W > len(port): continue
        f = ROOT / 'build/audio/turf/cut' / (name + '.flac')
        if not f.exists(): continue
        if name not in items: items[name] = resample(load(f), FS / MR).astype(np.float64)
        it = items[name][:W]
        if np.sqrt(np.mean(it ** 2)) < 30: continue   # (a silent start: nothing to place)
        pre = FS // 10
        x = port[P - pre:P + W + pre].sum(1)
        cv, k = xcorr(x, it.sum(1), 0, 2 * pre); lag = (k - pre) / FS * 1000
        drift = ''
        if W >= FS // 2:
            h = W // 2
            c1, k1 = xcorr(x, it[:h].sum(1), 0, 2 * pre); c2, k2 = xcorr(x[h:], it[h:].sum(1), 0, 2 * pre)
            drift = (k2 - k1) / FS * 1000
        # the mix against MAME's, MAME's window from the latch write, aligned within +-80 ms
        m0 = int(round(T * FS)); r = int(0.08 * FS)
        seg = port[P:P + W]
        mm = mame[m0 - r:m0 + W + r]
        mc, mk = xcorr(mm.sum(1), seg.sum(1), 0, 2 * r)
        ms = mm[mk:mk + W]
        def rms(v): return np.sqrt(np.mean(v * v)) + 1e-9
        def cc(a, b): return float(np.dot(a, b) / (np.sqrt(np.dot(a, a) * np.dot(b, b)) + 1e-9))
        dl = 20 * np.log10(rms(seg[:, 0]) / rms(ms[:, 0])); dr = 20 * np.log10(rms(seg[:, 1]) / rms(ms[:, 1]))
        same = (cc(seg[:, 0], ms[:, 0]) + cc(seg[:, 1], ms[:, 1])) / 2; swap = (cc(seg[:, 0], ms[:, 1]) + cc(seg[:, 1], ms[:, 0])) / 2
        n = P // 1280; q = left[n] + (P % 1280) / 32 if n < len(left) else float('nan')
        rows.append((cmds[i][0], name, kind, W / FS, lag, cv, drift, (mk - r) / FS * 1000, mc, dl, dr, same, swap, q))
    hdr = 'frame word kind window_s item_lag_ms item_corr drift_ms mix_lag_ms mix_corr dB_L dB_R corr_same corr_swap delay_ms'
    lines = [hdr] + [' '.join(f'{v:.3f}' if isinstance(v, float) else str(v) for v in r) for r in rows]
    if out: open(out, 'w').write('\n'.join(lines) + '\n')
    print('\n'.join(lines))
    a = np.array([[r[4], r[5], r[7], r[8], r[9], r[10], r[11], r[12], r[13]] for r in rows])
    if len(a):
        print(f'{len(rows)} windows. item lag ms: median {np.median(a[:, 0]):.2f} max |{np.max(np.abs(a[:, 0])):.2f}|; item corr median {np.median(a[:, 1]):.3f} min {np.min(a[:, 1]):.3f}')
        print(f'mix lag ms median {np.median(a[:, 2]):.1f}; mix corr median {np.median(a[:, 3]):.3f} min {np.min(a[:, 3]):.3f}')
        print(f'dB L median {np.median(a[:, 4]):+.2f} [{np.min(a[:, 4]):+.2f}, {np.max(a[:, 4]):+.2f}]; dB R median {np.median(a[:, 5]):+.2f} [{np.min(a[:, 5]):+.2f}, {np.max(a[:, 5]):+.2f}]')
        print(f'same-side corr median {np.median(a[:, 6]):.3f}, swapped {np.median(a[:, 7]):.3f}; windows with swapped > same: {int(np.sum(a[:, 7] > a[:, 6]))}')
        print(f'delay VBlank -> DAC ms: median {np.nanmedian(a[:, 8]):.1f} min {np.nanmin(a[:, 8]):.1f} max {np.nanmax(a[:, 8]):.1f}')
        d = [r[6] for r in rows if r[6] != '']
        if d: print(f'drift between halves ms: median {np.median(d):.2f} max |{np.max(np.abs(d)):.2f}| over {len(d)} windows')


if __name__ == '__main__':
    main()
