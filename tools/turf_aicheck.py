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
And the whole output's samples at full scale.
--loops ARES_LOG (make TF_LOOPTEST=1 TF_AIDUMP=1): each looping item's seam as the console played it, against the
item itself (tools/wav64_dec.c's decode of the packed file, end then loop start, resampled as the mixer does) and
against the recording's own second pass (build/audio/turf/cut): correlation and residual in 10 ms blocks around the
seam, and the largest sample step within 5 ms of it against the largest elsewhere (a click)."""
import base64, ctypes, difflib, re, struct, subprocess, sys, wave
from pathlib import Path
import numpy as np
sys.path.insert(0, str(Path(__file__).resolve().parent))
from turf_pack import resample, load
ROOT = Path(__file__).resolve().parent.parent
FS = 48681818 / 1521; FSI = int(FS); MR = 55556   # (FS: the NTSC console's DAC, the output's time base: tools/turf_pack.py)


def port_log(p):
    bufs, left, cmds, bad = [], [], [], []
    for ln in open(p, 'rb'):
        if ln.startswith(b'KOF AI '):
            _, _, n, ms, b = ln.split(b' ', 4)
            try: a = np.frombuffer(base64.b64decode(b.strip()), '>i2').reshape(-1, 2)
            except Exception: a = None
            if a is None or (bufs and len(a) != len(bufs[0])):   # (a line the log lost characters of: zeros, counted)
                bad.append(len(bufs)); a = np.zeros_like(bufs[0])
            assert int(n) == len(bufs), (int(n), len(bufs))
            bufs.append(a); left.append(int(ms))
        elif ln.startswith(b'KOF SNDCMD '):
            f = ln.split()
            if len(f) >= 5: cmds.append((int(f[2]), int(f[3], 16), int(f[4])))
    if bad: print(f'AI lines lost in the log: {len(bad)} (buffers {bad[:8]}), zeros in their place')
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


def loops(log):
    import json, os, tempfile
    pack = json.loads((ROOT / 'build/audio/turf/pack/pack.json').read_text())
    port, left, cmds = port_log(log)
    B = len(port) // len(left)
    tests = [(m.group(1).decode(), int(m.group(2)), int(m.group(3))) for m in re.finditer(rb'KOF LOOPTEST ([0-9a-f]{4}) (\d+) (\d+)', open(log, 'rb').read())]
    for w, b0, ff in tests:
        k = w.upper(); n = pack[k]; ch = 2 if n['stereo'] else 1
        out = port[b0 * B:(b0 + 101) * B]
        tmp = tempfile.mktemp(suffix='.raw')
        subprocess.run([str(ROOT / 'build/audio/p3/wav64_dec'), str(ROOT / f'build/audio/turf/pack/wav64/{k}.wav64'), tmp], check=True, capture_output=True)
        d = np.fromfile(tmp, '<i2').reshape(-1, ch); os.unlink(tmp)
        if ch == 1: d = np.repeat(d, 2, 1)
        fr = n['freq']; L = n['loop_start'] + n['loop_len']; ls = n['loop_start']
        o_start = max(0, int(ff * fr / FS) - int(0.1 * fr))   # (the item's sample the decode starts at: ff output samples in)
        seq = [d[o_start:L]]
        while sum(len(q) for q in seq) < int(4.5 * fr): seq.append(d[ls:L])
        ideal = resample(np.concatenate(seq), FS / fr).astype(np.float64)   # (ideal[j] is out[j + ff - o_start * FS / fr])
        seam_o = n['samples'] * FS / fr - ff       # (the first seam in out)
        sh0 = int(round(o_start * FS / fr - ff)); base = int(0.3 * FS)
        x = out[base - 256:base + FSI + 256].sum(1); y = ideal[base - sh0:base - sh0 + FSI].sum(1)
        c, kk = xcorr(x, y, 0, 512)                # (out[base - 256 + kk] ~ ideal[base - sh0])
        sh = kk - 256 + sh0                        # (out index - ideal index)
        rec = load(ROOT / f'build/audio/turf/cut/{k}.flac')
        R0 = n['loop_start_55k'] + n['loop_len_55k']   # (the recording continues: its second pass)
        rr = resample(rec[R0 - int(2.2 * MR):R0 + int(2.2 * MR)], FS / MR).astype(np.float64)
        so = int(round(seam_o))
        def blocks(ref, rseam):
            res = []
            for t in range(-200 if so > 6400 else -(so // 320) * 10, 200, 10):
                a = out[so + t * 32:so + (t + 10) * 32].sum(1); r0 = int(round(rseam)) + t * 32; bref = ref[r0:r0 + 320].sum(1)
                if len(bref) < 320: continue
                e = a - bref; res.append((t, float(np.dot(a, bref) / (np.sqrt(np.dot(a, a) * np.dot(bref, bref)) + 1e-9)), 10 * np.log10((np.dot(e, e) + 1) / (np.dot(bref, bref) + 1))))
            return res
        bi = blocks(ideal, so - sh); 
        pre_n = min(FSI, so - 256)
        cr, kr = xcorr(out[so - pre_n - 256:so + 256].sum(1), rr[int(2.2 * FS) - pre_n:int(2.2 * FS)].sum(1), 0, 512)
        br = blocks(rr, 256 - kr + int(2.2 * FS))   # (the recording's sample at out's seam)
        dd = np.abs(np.diff(out.sum(1)))
        near = dd[so - 160:so + 160].max(); far = np.percentile([dd[i:i + 320].max() for i in range(0, len(dd) - 320, 320)], 99)
        pre = [r for r in bi if r[0] < -20] or bi[:1]; post = [r for r in bi if 0 <= r[0] < 50]
        print(f'{k}: seam at out {seam_o:.1f}; vs the item: corr before {np.median([r[1] for r in pre]):.4f}, after (0-50 ms) min {min(r[1] for r in post):.4f}, residual after max {max(r[2] for r in post):.1f} dB;'
              f' vs the recording (1st pass before, 2nd after): corr before {np.median([r[1] for r in br if r[0] < 0]):.3f}, 0-200 ms after {np.median([r[1] for r in br if r[0] >= 0]):.3f}; step at seam {near:.0f} vs 99th pct elsewhere {far:.0f}')


def rms(v): return np.sqrt(np.mean(v * v)) + 1e-9
def cc(a, b): return float(np.dot(a, b) / (np.sqrt(np.dot(a, a) * np.dot(b, b)) + 1e-9))


def main():
    if sys.argv[1] == '--loops': return loops(sys.argv[2])
    global LAST
    log, md = sys.argv[1], Path(sys.argv[2]); out = sys.argv[3] if len(sys.argv) > 3 else None
    LAST = int(sys.argv[4]) if len(sys.argv) > 4 else 1 << 30   # (the last frame of the summary: where the replay is still in step with MAME)
    port, left, cmds = port_log(log)
    print(f'port: {len(port)} samples ({len(port) / FS:.1f} s), {len(cmds)} commands')
    clip = int(np.sum(np.abs(port) >= 32700)); print(f'samples at full scale (|s| >= 32700): {clip} (peak {int(np.max(np.abs(port)))})')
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
        W = min(FSI, nxt - P)
        if W < FSI // 10 or P + W > len(port): continue
        f = ROOT / 'build/audio/turf/cut' / (name + '.flac')
        if not f.exists(): continue
        if name not in items: items[name] = resample(load(f), FS / MR).astype(np.float64)
        it = items[name][:W]
        if np.sqrt(np.mean(it ** 2)) < 30: continue   # (a silent start: nothing to place)
        pre = FSI // 10
        x = port[P - pre:P + W + pre].sum(1)
        cv, k = xcorr(x, it.sum(1), 0, 2 * pre); lag = (k - pre) / FS * 1000
        # the sides against the item itself (stereo items): L with L and R with R, against crossed
        ps = port[P - pre + k:P - pre + k + W]
        isd = (cc(ps[:, 0], it[:, 0]) + cc(ps[:, 1], it[:, 1])) / 2 - (cc(ps[:, 0], it[:, 1]) + cc(ps[:, 1], it[:, 0])) / 2 \
            if rms(it[:, 0] - it[:, 1]) > 0.1 * rms(it.sum(1)) else float('nan')
        drift = ''
        if W >= FSI // 2:
            h = W // 2
            c1, k1 = xcorr(x, it[:h].sum(1), 0, 2 * pre); c2, k2 = xcorr(x[h:], it[h:].sum(1), 0, 2 * pre)
            drift = (k2 - k1) / FS * 1000
        # the mix against MAME's, MAME's window from the latch write, aligned within +-80 ms
        m0 = int(round(T * FS)); r = int(0.08 * FS)
        seg = port[P:P + W]
        mm = mame[m0 - r:m0 + W + r]
        mc, mk = xcorr(mm.sum(1), seg.sum(1), 0, 2 * r)
        ms = mm[mk:mk + W]
        dl = 20 * np.log10(rms(seg[:, 0]) / rms(ms[:, 0])); dr = 20 * np.log10(rms(seg[:, 1]) / rms(ms[:, 1]))
        same = (cc(seg[:, 0], ms[:, 0]) + cc(seg[:, 1], ms[:, 1])) / 2; swap = (cc(seg[:, 0], ms[:, 1]) + cc(seg[:, 1], ms[:, 0])) / 2
        # the sides: the correlation of L - R with MAME's (negative: swapped), where MAME's L - R is over a tenth of L + R
        dm = ms[:, 0] - ms[:, 1]; lr = cc(seg[:, 0] - seg[:, 1], dm) if rms(dm) > 0.1 * rms(ms.sum(1)) else float('nan')
        B = len(port) // len(left); n = P // B; q = left[n] + (P % B) / FS * 1000 if n < len(left) else float('nan')
        rows.append((cmds[i][0], name, kind, W / FS, lag, cv, drift, (mk - r) / FS * 1000, mc, dl, dr, same, swap, q, lr, isd))
    hdr = 'frame word kind window_s item_lag_ms item_corr drift_ms mix_lag_ms mix_corr dB_L dB_R corr_same corr_swap delay_ms lr_corr item_sides'
    lines = [hdr] + [' '.join(f'{v:.3f}' if isinstance(v, float) else str(v) for v in r) for r in rows]
    if out: open(out, 'w').write('\n'.join(lines) + '\n')
    print('\n'.join(lines))
    rows = [r for r in rows if r[0] <= LAST]
    a = np.array([[r[4], r[5], r[7], r[8], r[9], r[10], r[11], r[12], r[13]] for r in rows])
    if len(a):
        print(f'{len(rows)} windows. item lag ms: median {np.median(a[:, 0]):.2f} max |{np.max(np.abs(a[:, 0])):.2f}|; item corr median {np.median(a[:, 1]):.3f} min {np.min(a[:, 1]):.3f}')
        print(f'mix lag ms median {np.median(a[:, 2]):.1f}; mix corr median {np.median(a[:, 3]):.3f} min {np.min(a[:, 3]):.3f}')
        print(f'dB L median {np.median(a[:, 4]):+.2f} [{np.min(a[:, 4]):+.2f}, {np.max(a[:, 4]):+.2f}]; dB R median {np.median(a[:, 5]):+.2f} [{np.min(a[:, 5]):+.2f}, {np.max(a[:, 5]):+.2f}]')
        l = np.array([r[14] for r in rows]); l = l[~np.isnan(l)]
        m = np.array([r[15] for r in rows]); m = m[~np.isnan(m)]
        print(f'sides against the item (stereo items): {len(m)} windows, same-side minus crossed correlation median {np.median(m) if len(m) else float("nan"):.3f}, min {np.min(m) if len(m) else float("nan"):.3f} (negative: swapped)')
        print(f'sides: {len(l)} windows with MAME stereo (L - R over a tenth of L + R): L - R correlation median {np.median(l) if len(l) else float("nan"):.3f}, min {np.min(l) if len(l) else float("nan"):.3f} (negative: swapped)')
        print(f'delay VBlank -> DAC ms: median {np.nanmedian(a[:, 8]):.1f} min {np.nanmin(a[:, 8]):.1f} max {np.nanmax(a[:, 8]):.1f}')
        d = [r[6] for r in rows if r[6] != '']
        if d: print(f'drift between halves ms: median {np.median(d):.2f} max |{np.max(np.abs(d)):.2f}| over {len(d)} windows')


if __name__ == '__main__':
    main()
