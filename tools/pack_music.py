#!/usr/bin/env python3
"""Pack the kof98 music as WAV64 VADPCM stereo: intro + ONE sequencer period,
looped with --wav-loop-offset (docs/AUDIO.md §9).

Input: the MAME 0.264 renders of tools/render_sound_commands.py --rate 55555
(filesystem/audio-src-music/<label>.wav + render.json) and their sequencer
logs (build/audio/render55/*/loops.tsv, tools/mame/render_sound_commands.lua
KOF_LOOP_LOG):
  * the period P, in sequencer steps, comes from the track's jump command CB
    (handler 216B): every channel that jumps does so again P_c steps later;
    P is the LCM of the channels' P_c;
  * the loop starts at the first step s whose 11 channel blocks equal those
    of step s + P, and stays so for every later step of the window;
  * the period's duration is the emulated time between steps s and s + P in
    the render (MAME). A step is 0xD0 / tempo sequencer IRQs (2605: FD8B +=
    FD89, a step per 0xD0), the timer-A IRQ is 0x2B3 (2695: registers
    25 = 03, 24 = AC; (1024 - 0x2B3) x 144 clocks of 8 MHz = 5.994 ms), but
    an IRQ that arrives while the previous one is still running the
    sequencer only bumps FD9B (19B0..19B9) and is lost, so the time depends
    on the Z80's load; both counts are reported;
  * a song whose eleven channels all stop ends there (no loop).
The file holds [0, s0 + N): s0 is the first multiple of 32 at or after the
loop start, N the period in samples rounded to a multiple of 32 (the RSP
decoder works in 32-sample blocks); the render is resampled by FFT to the
effective rate N / period so one period is exactly N samples. audioconv64
leaves the decoder state at the loop point at zero; it is written into the
header from the decoded file (the last 8 samples before s0, per channel).

Rate per track: the energy of the render above 12 kHz and 16 kHz (the
Nyquist of 24 and 32 kHz) over the packed span is measured and reported;
--rate32 lists the tracks packed at 32 kHz (port decision).

  python3 tools/pack_music.py [--check] [--rate32 m2F ...]"""
import argparse, glob, hashlib, json, math, os, struct, subprocess, wave
from fractions import Fraction
from pathlib import Path
import numpy as np
import sys
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import wav64_vadpcm as W

# channels with jump periods whose LCM is hours (docs/AUDIO.md §9): the 243 s render is looped from 0
# (chief engineer's decision); it is not the original's cycle, so it stays pending (BUGS.md)
POLYMETRIC = {'m29', 'm51', 'm53', 'm54', 'm55'}
IRQ_S = Fraction((1024 - 0x2B3) * 144, 8_000_000)   # timer A period, s
STEP_D0 = 0xD0

def seconds(text):
    whole, _, frac = text.partition('.')
    return int(whole) + int(frac.replace(',', '')) / 1e9 if frac else float(whole)

def logs(work):
    """(batch, label) -> dict(T=[...], J=[...], P=[...]) inside the label's own window."""
    out = {}
    for f in sorted(glob.glob(str(work / '*/loops.tsv'))):
        ends = {}
        for l in open(Path(f).parent / 'render.jsonl'):
            if l.strip():
                e = json.loads(l)
                if e['kind'] == 'end':
                    ends[e['label']] = seconds(e['time'])
        for l in open(f):
            p = l.rstrip('\n').split('\t')
            kind, label = p[0], p[1]
            d = out.setdefault((Path(f).parent.name, label), dict(T=[], J=[], P=[]))
            if kind == 'T':
                t = seconds(p[4])
                if t < ends.get(label, 0):
                    d['T'].append(dict(step=int(p[2]), irq=int(p[3]), time=t, acc=int(p[5]), tempo=int(p[6]),
                                       active=int(p[7]), id=int(p[8])))
            elif kind == 'J':
                if seconds(p[6]) < ends.get(label, 0):
                    d['J'].append(dict(step=int(p[2]), chan=int(p[3]), operand=int(p[4]), target=int(p[5])))
            elif kind == 'P':
                if seconds(p[4]) < ends.get(label, 0):
                    d['P'].append(dict(step=int(p[2]), tempo=int(p[3]), time=seconds(p[4])))
    return out

def analyse(d):
    T = d['T']
    if not T:
        return dict(status='NO_STEPS')
    for t in T:
        if t['active'] == 0:
            return dict(status='END_FROM_SEQUENCER', end_step=t['step'], end_time=t['time'])
    # channel periods from the jump command
    per = {}
    for j in d['J']:
        per.setdefault((j['chan'], j['operand']), []).append(j['step'])
    chan_p = {}
    for (c, o), steps in per.items():
        diffs = sorted(set(b - a for a, b in zip(steps, steps[1:])))
        if len(diffs) == 1:
            chan_p.setdefault(c, set()).add(diffs[0])
        elif len(diffs) > 1:
            return dict(status='LOOP_PENDING', reason='channel %d operand %04X jumps at irregular steps %s' % (c, o, steps[:8]))
    if not chan_p:
        return dict(status='LOOP_PENDING', reason='no jump command repeats inside the window')
    if any(len(v) != 1 for v in chan_p.values()):
        return dict(status='LOOP_PENDING', reason='channel with two jump periods %s' % chan_p)
    P = 1
    for v in chan_p.values():
        P = P * next(iter(v)) // math.gcd(P, next(iter(v)))
    ids = {t['step']: t['id'] for t in T}
    last = T[-1]['step']
    if last - P < T[0]['step']:
        return dict(status='LOOP_PENDING', reason='period %d steps longer than the window' % P, period_steps=P)
    # loop start: first step whose blocks equal those P steps later, for all later steps
    s = None
    for k in range(last - P, T[0]['step'] - 1, -1):
        if ids.get(k) is not None and ids.get(k) == ids.get(k + P):
            s = k
        else:
            break
    if s is None:
        return dict(status='LOOP_PENDING', reason='blocks never equal one period later', period_steps=P)
    by = {t['step']: t for t in T}
    a, b = by[s], by[s + P]
    tempos = [p for p in d['P'] if a['time'] < p['time'] <= b['time']]
    nominal = Fraction(P * STEP_D0, a['tempo']) * IRQ_S
    period = b['time'] - a['time']
    loops = [round(by[k + P]['time'] - by[k]['time'], 6) for k in range(s, last - P + 1, P) if k in by and k + P in by]
    return dict(status='LOOP_POINTS_FROM_SEQUENCER', period_steps=P, channel_periods={str(c): next(iter(v)) for c, v in sorted(chan_p.items())},
                loop_step=s, loop_time=a['time'], tempo=a['tempo'], tempo_changes_in_period=len(tempos),
                period_s=period, period_irqs_counted=b['irq'] - a['irq'], timer_irqs=round(period / float(IRQ_S)),
                period_s_without_dropped_irqs=float(nominal), period_s_each_loop=loops)

def read(path):
    with wave.open(str(path)) as w:
        assert w.getnchannels() == 2 and w.getsampwidth() == 2
        return np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').reshape(-1, 2).astype(np.float64), w.getframerate()

def resample(x, n_out):
    n = len(x); X = np.fft.rfft(x, axis=0); k = n_out // 2 + 1
    Y = np.zeros((k,) + x.shape[1:], dtype=complex); Y[:min(k, len(X))] = X[:min(k, len(X))]
    return np.fft.irfft(Y, n_out, axis=0) * n_out / n

def band_energy(x, src_rate, cut):
    X = np.abs(np.fft.rfft(x, axis=0)) ** 2
    f = np.fft.rfftfreq(len(x), 1 / src_rate)
    tot = X.sum()
    return float(X[f > cut].sum() / tot) if tot else 0.0

def pack(a, conv, label, info, loop):
    src, R0 = read(a.source / (label + '.wav'))
    onset = info['onset_sample'] / R0   # render time of the WAV's sample 0
    rate = 32000 if label in a.rate32 else a.rate
    entry = dict(code=''.join(info['bytes']), rate=rate, **{k: v for k, v in loop.items()})
    opus = a.codec == 'opus'
    # block of the decoder: 32 samples for the RSP VADPCM decoder; one Opus frame, in samples of the input
    # (--opus-rate/--opus-frame: 24 kHz and 512 samples, decoded at 24 kHz; audioconv64's default is 48 kHz
    # in frames of 960, i.e. 480 samples of the 24 kHz input)
    blk = (a.opus_frame * rate // (a.opus_rate or 48000) if a.opus_frame else rate // 50) if opus else 32
    if loop['status'] == 'LOOP_POINTS_FROM_SEQUENCER':
        period = loop['period_s']
        N = round(float(period) * rate / blk) * blk
        reff = N / float(period)                       # effective rate: one period = N samples
        t0 = loop['loop_time'] - onset
        # Opus keeps its decoder state across the jump back (kof_audio), so the 100 ms before the loop
        # point must already be periodic (CELT's memory: one frame of overlap and the pitch history)
        s0 = math.ceil((t0 + (0.1 if opus else 0)) * reff / blk) * blk
        end = s0 + N
        n_in = int(round(end / reff * R0))
        pad = int(R0 // 2)
        seg = src[:n_in + pad]
        out = resample(seg, int(round(len(seg) * reff / R0)))[:end]
        assert len(out) == end, (label, len(out), end)
        entry.update(loop_start=s0, loop_samples=N, effective_rate=round(reff, 3), rate_error_ppm=round((reff / rate - 1) * 1e6, 2),
                     span_s=round(end / reff, 3))
        span = src[:n_in]
        loop_args = ['--wav-loop', 'true', '--wav-loop-offset', str(s0)]
    elif loop['status'] == 'WINDOW_LOOP_PENDING':
        m = int(len(src) * rate / R0) // blk * blk     # the cut render, looped whole
        n = int(round(m * R0 / rate))
        span = src[:n]
        out = resample(span, m)
        entry.update(span_s=round(n / R0, 3), window_loop=True)
        loop_args = ['--wav-loop', 'true']
    else:
        # ends (or pending): the whole cut render, once
        n = len(src) if loop['status'] != 'END_FROM_SEQUENCER' else min(len(src), int(round((loop['end_time'] - onset + 0.5) * R0)))
        span = src[:n]
        out = resample(span, int(round(n * rate / R0)))
        entry.update(span_s=round(n / R0, 3))
        loop_args = ['--wav-loop', 'false']
    entry['energy_above_12k'] = round(band_energy(span, R0, 12000), 6)
    entry['energy_above_16k'] = round(band_energy(span, R0, 16000), 6)
    staging = a.output / 'wav'
    staging.mkdir(parents=True, exist_ok=True)
    pcm = np.clip(np.round(out), -32768, 32767).astype('<i2')
    with wave.open(str(staging / (label + '.wav')), 'wb') as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate); w.writeframes(pcm.tobytes())
    cmd = [a.opus_conv if opus else conv, '--wav-compress', '3' if opus else '1'] + (['--wav-mono'] if a.mono else []) + \
          ([] if opus and 'loop_start' in entry else loop_args) + \
          ['-o', str(a.output), str(staging / (label + '.wav'))]
    env = dict(os.environ, **({'KOF_OPUS_BITRATE': str(a.bitrate)} if a.bitrate else {}),
               **({'KOF_OPUS_RATE': str(a.opus_rate)} if a.opus_rate else {}),
               **({'KOF_OPUS_FRAME': str(a.opus_frame)} if a.opus_frame else {}),
               **({'KOF_OPUS_SPREAD_NONE': '1'} if a.spread_none else {})) if opus else None
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, env=env)
    wav64 = a.output / (label + '.wav64')
    side = a.output / (label + '.loop')
    if side.exists():
        side.unlink()
    b = bytearray(wav64.read_bytes())
    _, _, fmt, ch, _, freq, length, loop_len, start = struct.unpack('>4sbbbbiiii', bytes(b[:24]))
    entry['codec'] = 'opus' if opus else 'vadpcm'
    if opus:
        frame, maxf, bitrate = struct.unpack('>III', bytes(b[24:36]))
        scale = freq // rate
        assert fmt == 3 and ch == (1 if a.mono else 2) and frame == blk * scale and length == len(pcm) * scale, (label, fmt, ch, frame, length)
        offs = []; pos = start
        while pos < len(b):
            nb = b[pos] << 8 | b[pos + 1]
            offs.append(pos - start); pos += 2 + nb + (nb & 1)
        assert pos == len(b) and 0 <= len(offs) * frame - length < frame, (label, pos, len(b), len(offs))
        entry.update(opus_bitrate=bitrate, decoded_rate=freq)
        if entry.get('window_loop'):
            assert loop_len == length, (label, loop_len, length)
        if 'loop_start' in entry:
            # the loop: header loop_len (in decoded samples) and the byte offset of the loop's first frame,
            # from the start of the frames, in <label>.loop (read by kof_audio)
            k = s0 // blk
            b[16:20] = struct.pack('>i', N * scale)
            wav64.write_bytes(bytes(b))
            side.write_bytes(struct.pack('>II', offs[k], s0 * scale))
            entry.update(loop_frame=k, loop_byte=offs[k])
    else:
        dec = W.decode(wav64)[0]
        if 'loop_start' in entry:
            assert fmt == 1 and ch == 2 and length == end and loop_len == N, (label, fmt, ch, length, loop_len)
            # decoder state at the loop point: the 8 samples before it (one vector per channel)
            for c in range(2):
                b[32 + 16 * c:48 + 16 * c] = dec[s0 - 8:s0, c].astype('>i2').tobytes()
            wav64.write_bytes(bytes(b))
        if a.check:
            entry['vadpcm_check'] = W.check(dec, pcm, rate)
            x = dec.astype(float); y = pcm.astype(float)[:len(x)]
            entry['snr_codec_db'] = round(10 * math.log10((y ** 2).sum() / max(((x - y) ** 2).sum(), 1)), 2)
    entry.update(samples=len(pcm), bytes=wav64.stat().st_size + (side.stat().st_size if side.exists() else 0),
                 sha256=hashlib.sha256(wav64.read_bytes()).hexdigest())
    if not a.keep_staging:
        (staging / (label + '.wav')).unlink()
    return label, entry

def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--source', type=Path, default=ROOT / 'filesystem/audio-src-music')
    p.add_argument('--work', type=Path, default=ROOT / 'build/audio/render55')
    p.add_argument('--output', type=Path, default=ROOT / 'filesystem/audio')
    p.add_argument('--labels', nargs='*')
    p.add_argument('--rate32', nargs='*', default=[])
    p.add_argument('--check', action='store_true')
    p.add_argument('--codec', choices=['opus', 'vadpcm'], default='opus')
    p.add_argument('--bitrate', type=int, help='Opus bitrate (bps) for every track; default audioconv64\'s automatic one')
    p.add_argument('--opus-conv', default=str(ROOT / 'build/audioconv64/tools/audioconv64/audioconv64'),
                   help='audioconv64 built by tools/build_audioconv64.sh (reads KOF_OPUS_BITRATE)')
    p.add_argument('--opus-rate', type=int, help='rate the Opus stream is coded and decoded at (KOF_OPUS_RATE; '
                   'audioconv64\'s default 48000). 24000 = the input rate: no resample, half the decoder work')
    p.add_argument('--opus-frame', type=int, help='Opus frame in samples at --opus-rate (KOF_OPUS_FRAME; default rate/50). '
                   '512 at 24 kHz: the RSP IMDCT of tools/patch_opus_rsp.py (overlap 64, FFT 256/32; with 640 the '
                   'short block\'s FFT of 40 is wrong on the RSP, docs/AUDIO.md 9.5)')
    p.add_argument('--rate', type=int, default=24000, help='rate of the packed stream (the render is resampled to it by FFT); '
                   '24000 by default. Below 24000 the mixer resamples it to KOF_AUDIO_RATE (docs/AUDIO.md 9.9)')
    p.add_argument('--mono', action='store_true', help='mono stream (audioconv64 --wav-mono: (L + R) / 2); kof_audio '
                   'plays it as stereo with both channels equal (docs/AUDIO.md 9.9)')
    p.add_argument('--spread-none', action='store_true', help='code every frame without spreading (KOF_OPUS_SPREAD_NONE, '
                   'tools/build_audioconv64.sh): the decoder then skips exp_rotation (docs/AUDIO.md 9.9)')
    p.add_argument('--analyse-only', action='store_true')
    p.add_argument('--keep-staging', action='store_true')
    a = p.parse_args()
    conv = os.path.join(os.environ.get('N64_INST', '/workspace/toolchains/package/opt/libdragon'), 'bin/audioconv64')
    render = json.loads((a.source / 'render.json').read_text())
    lg = logs(a.work)
    labels = [l for l in sorted(render['sounds']) if not a.labels or l in a.labels]
    res = {}
    for l in labels:
        info = render['sounds'][l]
        loop = analyse(lg.get((info.get('batch'), l), dict(T=[], J=[], P=[])))
        if loop['status'] == 'LOOP_PENDING' and l in POLYMETRIC:
            loop.update(status='WINDOW_LOOP_PENDING', reason='polymetric: ' + loop.get('reason', ''))
        if info.get('status') == 'SILENT':
            res[l] = dict(status='SILENT'); continue
        if a.analyse_only:
            res[l] = loop
        else:
            res[l] = pack(a, conv, l, info, loop)[1]
        print(l, json.dumps({k: res[l].get(k) for k in ('status', 'period_steps', 'period_s', 'loop_time', 'span_s', 'bytes', 'energy_above_12k', 'energy_above_16k', 'reason')}))
    if not a.analyse_only:
        mpath = a.output / 'music.json'
        old = json.loads(mpath.read_text())['tracks'] if mpath.exists() else {}
        old.update(res)
        total = sum(v.get('bytes', 0) for v in old.values())
        mpath.write_text(json.dumps(dict(source='tools/pack_music.py from MAME 0.264 renders at %d Hz' % render['rate'],
                                         total_bytes=total, tracks=old), indent=1) + '\n')
        print('total music bytes', total)

if __name__ == '__main__':
    main()
