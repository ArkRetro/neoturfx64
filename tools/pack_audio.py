#!/usr/bin/env python3
"""Pack the MAME 0.264 renders (tools/render_sound_commands.py) as WAV64.

Input: filesystem/audio-src/<label>.wav + render.json (48 kHz stereo).
Output: filesystem/audio/<label>.wav64 + manifest.json (ROM-derived,
gitignored). Port decisions (docs/AUDIO.md): VADPCM (audioconv64 format 1);
effects at --sfx-rate (default 24000 Hz, as the Metal Slug X port), mono
when the render is mono (L == R), stereo otherwise (panned codes); music at
--music-rate (default 24000 Hz) stereo. Resampling is an FFT band limit.
Music loops come only from the sequencer state of the render
(build/audio/render/*/ticks.jsonl, see render_sound_commands.lua): a track
without a detected loop is packed as rendered and flagged LOOP_PENDING.
ADPCM-A effects with a single key-on are not packed: the N64 decodes their
original data (tools/build_audio_index.py). Every pack is decoded with tools/wav64_vadpcm.py and checked against its
staging PCM (B43 of the Metal Slug X port); a failing pack is stored as PCM16."""
import argparse, glob, hashlib, json, os, subprocess, wave
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import numpy as np
import sys
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import wav64_vadpcm as W
SRC = 48000

def read(path):
    with wave.open(str(path)) as w:
        assert w.getframerate() == SRC and w.getnchannels() == 2 and w.getsampwidth() == 2
        return np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').reshape(-1, 2).astype(np.float64)

def write(path, pcm, rate):
    pcm = np.clip(np.round(pcm), -32768, 32767).astype('<i2')
    with wave.open(str(path), 'wb') as w:
        w.setnchannels(1 if pcm.ndim == 1 else pcm.shape[1]); w.setsampwidth(2); w.setframerate(rate); w.writeframes(pcm.tobytes())
    return pcm

def resample(x, rate, m=None):
    n = len(x); m = m or int(round(n * rate / SRC)); X = np.fft.rfft(x, axis=0); k = m // 2 + 1
    Y = np.zeros((k,) + x.shape[1:], dtype=complex); Y[:min(k, len(X))] = X[:min(k, len(X))]
    return np.fft.irfft(Y, m, axis=0) * m / n

def seconds(text):
    whole, _, frac = text.partition('.')
    return int(whole) + int(frac.replace(',', '')) / 1e9 if frac else float(whole)

def loops(work):
    """Loop/end events of the sequencer, kept only when they fall inside the
    entry's own window (render.jsonl 'end'): earlier runs also logged the
    next entry's 03 reset as an 'end'."""
    out = {}
    for f in glob.glob(str(work / '*/ticks.jsonl')):
        ends = {}
        for l in open(Path(f).parent / 'render.jsonl'):
            if l.strip():
                e = json.loads(l)
                if e['kind'] == 'end':
                    ends[e['label']] = seconds(e['time'])
        for l in open(f):
            if l.strip():
                e = json.loads(l)
                if seconds(e['time']) < ends.get(e['label'], 0):
                    out[e['label']] = e
    return out

def pack_one(a, conv, label, info, loop):
    pcm = read(a.source / (label + '.wav'))
    music = info['kind'] == 'music'
    rate = a.music_rate if music else a.sfx_rate
    entry = dict(code=''.join(info['bytes']), kind=info['kind'], render_status=info['status'], rate=rate)
    stereo = music or info.get('stereo')
    src = pcm if stereo else pcm[:, 0]
    loop_args = ['--wav-loop', 'false']
    if music and loop and loop['kind'] == 'loop':
        # Loop from the sequencer state: tick first_tick == tick (same 11
        # channel blocks). Times are emulated times of those ticks; the WAV
        # starts at the onset (command time + latency).
        t0 = info['command_time'] + info['latency_ms'] / 1000
        s0 = int(round((seconds(loop['first_time']) - t0) * rate)); s1 = int(round((seconds(loop['time']) - t0) * rate))
        out = resample(src[:int(round((seconds(loop['time']) - t0) * SRC))], rate, s1)
        # Packed once, [0, s1): the pinned libdragon's VADPCM reader only
        # wraps whole files whose length is a multiple of 16, so how the N64
        # loops [s0, s1) is pending (docs/AUDIO.md); the points are exact.
        entry.update(loop_first_tick=loop['first_tick'], loop_tick=loop['tick'], loop_start=s0, loop_samples=s1 - s0,
                     status='LOOP_POINTS_FROM_SEQUENCER')
    else:
        out = resample(src, rate)
        if music:
            entry['status'] = 'END_FROM_SEQUENCER' if loop and loop['kind'] == 'end' else 'LOOP_PENDING'
        elif info['status'] == 'ACTIVE_AT_WINDOW_END':
            entry['status'] = 'ENDLESS_LOOP_PENDING'  # set 7 repeat FF: intro + 2 loops rendered
        else:
            entry['status'] = 'OK'
    staging = a.output / 'wav'
    out = write(staging / (label + '.wav'), out, rate)
    cmd = [conv] + ([] if stereo else ['--wav-mono']) + ['--wav-compress', '1'] + loop_args + ['-o', str(a.output), str(staging / (label + '.wav'))]
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)
    wav64 = a.output / (label + '.wav64')
    if a.check:
        dec = W.decode(wav64)[0]
        chk = W.check(dec if stereo else dec[:, 0], out, rate)
        entry['vadpcm_check'] = chk
        if not chk['ok']:
            cmd[cmd.index('--wav-compress') + 1] = '0'
            subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)
            entry['compression'] = 'pcm16 (VADPCM failed its decode check)'
    entry.update(channels=2 if stereo else 1, samples=len(out), seconds=round(len(out) / rate, 3), bytes=wav64.stat().st_size,
                 sha256=hashlib.sha256(wav64.read_bytes()).hexdigest())
    entry.setdefault('compression', 'vadpcm')
    if not a.keep_staging:
        (staging / (label + '.wav')).unlink()
    return label, entry

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source', type=Path, default=ROOT / 'filesystem/audio-src')
    p.add_argument('--output', type=Path, default=ROOT / 'filesystem/audio')
    p.add_argument('--work', type=Path, default=ROOT / 'build/audio/render')
    p.add_argument('--sfx-rate', type=int, default=24000); p.add_argument('--music-rate', type=int, default=24000)
    p.add_argument('--kinds', nargs='*', default=['music', 'fm', 'adpcm']); p.add_argument('--labels', nargs='*')
    p.add_argument('--jobs', type=int, default=2); p.add_argument('--check', action='store_true')
    p.add_argument('--keep-staging', action='store_true')
    p.add_argument('--all-adpcm', action='store_true',
                   help='also pack the ADPCM-A effects that the N64 decodes natively (comparison only)')
    a = p.parse_args()
    conv = os.path.join(os.environ.get('N64_INST', '/workspace/toolchains/package/opt/libdragon'), 'bin/audioconv64')
    render = json.loads((a.source / 'render.json').read_text())['sounds']
    lp = loops(a.work)
    (a.output / 'wav').mkdir(parents=True, exist_ok=True)
    mpath = a.output / 'manifest.json'
    manifest = json.loads(mpath.read_text())['sounds'] if mpath.exists() else {}
    # ADPCM-A effects with one key-on are decoded on the N64 from the original
    # data (src/audio/adpcma.c, tools/build_audio_index.py): no WAV64.
    cat = json.loads((ROOT / 'build/audio/catalogue.json').read_text())
    native = {'a' + e['code'] for e in cat['adpcm_single'] + cat['adpcm_prefixed'] if e.get('repeat', 0) == 0}
    todo = [(l, i) for l, i in render.items() if i['kind'] in a.kinds and (not a.labels or l in a.labels)
            and (a.all_adpcm or l not in native)]
    if not a.all_adpcm:
        for l in native:
            manifest.pop(l, None)
            (a.output / (l + '.wav64')).unlink(missing_ok=True)
    for l, i in todo:
        if i['status'] in ('SILENT', 'NOISY_GAP'):
            manifest[l] = dict(code=''.join(i['bytes']), kind=i['kind'], status=i['status'] + ': not packed')
    todo = [(l, i) for l, i in todo if i['status'] not in ('SILENT', 'NOISY_GAP')]
    with ThreadPoolExecutor(a.jobs) as ex:
        for label, entry in ex.map(lambda li: pack_one(a, conv, li[0], li[1], lp.get(li[0])), todo):
            manifest[label] = entry
    tot = {}
    for e in manifest.values():
        tot[e['kind']] = tot.get(e['kind'], 0) + e.get('bytes', 0)
    mpath.write_text(json.dumps(dict(source='tools/pack_audio.py from MAME 0.264 renders', sfx_rate=a.sfx_rate,
                                     music_rate=a.music_rate, bytes_by_kind=tot, total_bytes=sum(tot.values()),
                                     sounds=dict(sorted(manifest.items()))), indent=1) + '\n')
    print(tot, sum(tot.values()))

if __name__ == '__main__':
    main()
