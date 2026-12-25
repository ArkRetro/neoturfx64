#!/usr/bin/env python3
"""Render every kof98 sound command of the driver catalogue in isolation.

Catalogue: tools/sound_driver.py (read from the user's 242-m1.m1). Each batch
runs tools/mame/render_sound_commands.lua in MAME 0.264 with -wavwrite (--rate,
48 kHz by default; 55555 is the YM2610's own 8 MHz/144; stereo), under
tools/mame/fixtime.c (build/fixtime.so) when it is built: reset 03, 07, a silent gap, then the command bytes one per frame.
Window per entry:
  * ADPCM-A effects: the sample length from the driver table, (end-start+1)
    bytes x 2 nibbles at 8 MHz/432 (YM2610 ADPCM-A rate), in 59.185606 Hz
    frames rounded up, plus --margin frames;
  * FM/SSG effects and music: --fm-frames / --music-frames.
The cut runs from the first sample above --threshold after the command to the
last one (+10 ms), as in the Metal Slug X port; the status says whether the
output was still active at the end of the window (ACTIVE_AT_WINDOW_END).
Writes filesystem/audio-src/<label>.wav and render.json (ROM-derived,
gitignored). Labels: m<code> music, f<code> FM effect, a<code> ADPCM-A."""
import argparse, json, math, os, subprocess, wave
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import numpy as np
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from sound_driver import adpcm_bytes
ROOT = Path(__file__).resolve().parents[1]
RATE = 48000
FPS = 59.185606
ADPCMA_RATE = 8e6 / 432

def seconds(text):
    whole, _, frac = text.partition('.')
    return int(whole) + int(frac.replace(',', '')) / 1e9 if frac else float(whole)

def entries(cat, a):
    out = []
    for e in cat['music']:
        out.append(dict(label='m' + e['code'], kind='music', bytes=e['bytes'], frames=a.music_frames))
    for e in cat['fm_effects']:
        out.append(dict(label='f' + e['code'], kind='fm', bytes=e['bytes'], frames=a.fm_frames))
    for e in cat['adpcm_single'] + cat['adpcm_prefixed']:
        n = adpcm_bytes(e)
        if n is None:  # endless loop (set 7, repeat FF): intro and two loops
            n = (e['loop_end'] - e['start'] + 1) + 2 * (e['loop_end'] - e['loop_start'] + 1)
        out.append(dict(label='a' + e['code'], kind='adpcm', bytes=e['bytes'],
                        frames=math.ceil(n * 2 / ADPCMA_RATE * FPS) + a.margin))
    return out

def run_batch(a, batch):
    plan = ''.join('%s %s %d\n' % (e['label'], ','.join('%02X' % b for b in e['bytes']), e['frames']) for e in batch)
    work = (a.work / ('%s-%s-%d-g%d%s' % (batch[0]['label'], batch[-1]['label'], len(batch), a.gap_frames,
                                          '' if a.rate == RATE else '-r%d' % a.rate))).resolve()
    if (work / 'done').exists() and (work / 'plan.txt').read_text() == plan:
        return work  # already rendered with this exact plan
    work.mkdir(parents=True, exist_ok=True)
    for n in ('cfg', 'nvram'):
        (work / n).mkdir(exist_ok=True)
    (work / 'plan.txt').write_text(plan)
    (work / 'start.cmd').write_text('g\n')
    env = dict(os.environ, KOF_CAPTURE_DIR=str(work), KOF_RENDER_PLAN=str(work / 'plan.txt'), KOF_GAP_FRAMES=str(a.gap_frames),
               KOF_TICK_LOG='1' if batch[0]['kind'] == 'music' else '0',
               KOF_LOOP_LOG='1' if batch[0]['kind'] == 'music' else '0')
    shim = ROOT / 'build/fixtime.so'
    if shim.exists():
        env.update(LD_PRELOAD=str(shim), KOF_EPOCH=env.get('KOF_EPOCH', '1796539434'))
    cmd = [a.mame, 'kof98', '-rompath', str(a.rom_dir.resolve()), '-bios', 'euro', '-video', 'none', '-sound', 'none',
           '-samplerate', str(a.rate), '-wavwrite', str(work / 'render.wav'), '-skip_gameinfo', '-nothrottle', '-debug',
           '-debugger', 'none', '-debugscript', str(work / 'start.cmd'), '-autoboot_delay', '0',
           '-autoboot_script', str(ROOT / 'tools/mame/render_sound_commands.lua'),
           '-cfg_directory', str(work / 'cfg'), '-nvram_directory', str(work / 'nvram')]
    with (work / 'mame.log').open('w') as log:
        r = subprocess.run(cmd, cwd=work, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=7200)
    assert r.returncode == 0 and '[LUA ERROR]' not in (work / 'mame.log').read_text(), 'MAME render failed in %s' % work
    (work / 'done').write_text('ok\n')
    return work

def cut(a, work, batch, report):
    RATE = a.rate
    with wave.open(str(work / 'render.wav')) as w:
        assert w.getframerate() == RATE and w.getnchannels() == 2 and w.getsampwidth() == 2
        pcm = np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').reshape(-1, 2)
    events = [json.loads(l) for l in (work / 'render.jsonl').open() if l.strip()]
    for e in batch:
        mine = [x for x in events if x['label'] == e['label']]
        start = next(x for x in mine if x['kind'] == 'start'); end = next(x for x in mine if x['kind'] == 'end')
        writes = [x for x in mine if x['kind'] == 'write' and x['frame'] >= start['frame']]
        enable = [x for x in mine if x['kind'] == 'write' and x['value'] == 7][0]
        g0 = int(seconds(enable['time']) * RATE) + RATE // 4
        gap = pcm[g0:int(seconds(start['time']) * RATE)]
        entry = dict(kind=e['kind'], bytes=['%02X' % x['value'] for x in writes], command_time=seconds(writes[-1]['time']),
                     window_frames=e['frames'], gap_peak=int(np.abs(gap).max()) if len(gap) else None, batch=work.name)
        first = int(seconds(writes[-1]['time']) * RATE); last = int(seconds(end['time']) * RATE)
        seg = pcm[first:last]; loud = np.nonzero(np.abs(seg).max(axis=1) > a.threshold)[0]
        if entry['gap_peak'] is None or entry['gap_peak'] > a.threshold:
            entry['status'] = 'NOISY_GAP'
        if not len(loud):
            entry.setdefault('status', 'SILENT'); report[e['label']] = entry; continue
        on, off = int(loud[0]), min(int(loud[-1]) + 1 + RATE // 100, len(seg))
        clip = seg[on:off]
        tail = bool(np.abs(seg[-RATE // 10:]).max() > a.threshold)
        with wave.open(str(a.output / (e['label'] + '.wav')), 'wb') as w:
            w.setnchannels(2); w.setsampwidth(2); w.setframerate(RATE); w.writeframes(clip.astype('<i2').tobytes())
        entry.setdefault('status', 'ACTIVE_AT_WINDOW_END' if tail else 'OK')
        entry.update(onset_sample=first + on, latency_ms=round(on / RATE * 1000, 2), samples=len(clip), seconds=round(len(clip) / RATE, 3),
                     peak=int(np.abs(clip).max()), stereo=bool(np.abs(clip[:, 0].astype(int) - clip[:, 1]).max() > 2))
        report[e['label']] = entry

def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--rom-dir', type=Path, required=True)
    p.add_argument('--catalogue', type=Path, default=ROOT / 'build/audio/catalogue.json')
    p.add_argument('--work', type=Path, default=ROOT / 'build/audio/render')
    p.add_argument('--output', type=Path, default=ROOT / 'filesystem/audio-src')
    p.add_argument('--kinds', nargs='*', default=['music', 'fm', 'adpcm'])
    p.add_argument('--labels', nargs='*')
    p.add_argument('--batch', type=int, default=200, help='entries per MAME run')
    p.add_argument('--jobs', type=int, default=2)
    p.add_argument('--gap-frames', type=int, default=40)
    p.add_argument('--margin', type=int, default=30)
    p.add_argument('--fm-frames', type=int, default=600)
    p.add_argument('--music-frames', type=int, default=14400)
    p.add_argument('--threshold', type=int, default=48)
    p.add_argument('--mame', default='/usr/games/mame')
    p.add_argument('--rate', type=int, default=RATE, help='MAME -samplerate (55555 = YM2610 8 MHz/144)')
    a = p.parse_args()
    cat = json.loads(a.catalogue.read_text())
    todo = [e for e in entries(cat, a) if e['kind'] in a.kinds and (not a.labels or e['label'] in a.labels)]
    # Batches never mix kinds; music goes in batches of 5 (long windows).
    batches = []
    for kind in ('music', 'fm', 'adpcm'):
        sub = [e for e in todo if e['kind'] == kind]
        size = 5 if kind == 'music' else a.batch
        batches += [sub[i:i + size] for i in range(0, len(sub), size)]
    a.work.mkdir(parents=True, exist_ok=True); a.output.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(a.jobs) as ex:
        works = list(ex.map(lambda b: run_batch(a, b), batches))
    rpath = a.output / 'render.json'
    old = json.loads(rpath.read_text()) if rpath.exists() else dict(sounds={})
    assert old.get('rate', a.rate) == a.rate, 'render.json in %s is at %s Hz' % (a.output, old.get('rate'))
    report = old['sounds']
    for work, batch in zip(works, batches):
        cut(a, work, batch, report)
    rpath.write_text(json.dumps(dict(source='MAME 0.264 kof98 isolated latch render', rate=a.rate, sounds=report), indent=1) + '\n')
    from collections import Counter
    print(Counter(report[e['label']]['status'] for e in todo))

if __name__ == '__main__':
    main()
