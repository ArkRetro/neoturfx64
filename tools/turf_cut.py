#!/usr/bin/env python3
"""tools/turf_cut.py BATCH_DIR...: tools/turf_render.py's recording of a batch cut into one lossless FLAC per command
(55 556 Hz stereo, ffmpeg), then the batch's render.wav deleted (its ym.log and render.jsonl stay: the YM2610 writes
the channel and loop measures read). ROM-derived output (never in git).

A cut starts at the emulated time of the latch write of the command's last byte (the value after the mode byte, or
the 0F alone): the byte the driver acts on, so its latency from the command to the sound stays in the file, as in
tools/p3_pack.py. It ends at the entry's end (the window of tools/turf_render.py). OUT/cut.json, per command: the
start time, the window's samples (per batch cut_<batch>.json, merged; --reindex RENDER_DIR rebuilds them
from the FLACs), the last non-zero sample, and the stereo picture (L = R, one side silent)."""
import json, subprocess, sys, wave
from pathlib import Path
import numpy as np
RATE = 55556


def t_of(s):
    a, b = s.split('.'); return int(a) + float('0.' + b.replace(',', ''))


def cut(work):
    work = Path(work); out = work.parent.parent / 'cut'; out.mkdir(exist_ok=True)
    idx = {}
    w = wave.open(str(work / 'render.wav')); assert w.getframerate() == RATE and w.getnchannels() == 2
    x = np.frombuffer(w.readframes(w.getnframes()), '<i2').reshape(-1, 2)
    ev = [json.loads(l) for l in open(work / 'render.jsonl')]
    last_write, starts = {}, {}
    for e in ev:
        if e['kind'] == 'start': starts[e['label']] = True
        if e['kind'] == 'write' and e['label'] in starts: last_write[e['label']] = t_of(e['time'])
        if e['kind'] == 'end':
            lab = e['label']; t0 = last_write[lab]; a = round(t0 * RATE); b = round(t_of(e['time']) * RATE)
            seg = np.ascontiguousarray(x[a:b]); nz = np.nonzero(np.any(seg != 0, axis=1))[0]
            last = int(nz[-1]) + 1 if len(nz) else 0
            subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 's16le', '-ar', str(RATE), '-ac', '2', '-i', '-',
                            '-c:a', 'flac', str(out / f'{lab}.flac')], input=seg.tobytes(), check=True)
            idx[lab] = dict(batch=work.name, t0=t0, sample0=a, samples=len(seg), last=last,
                            lr_equal=bool((seg[:, 0] == seg[:, 1]).all()), l_silent=bool((seg[:, 0] == 0).all()),
                            r_silent=bool((seg[:, 1] == 0).all()), peak=int(np.abs(seg.astype(np.int32)).max()))
    (out / f'cut_{work.name}.json').write_text(json.dumps(idx, indent=1, sort_keys=True))   # one per batch (batches run in parallel)
    merge(out)
    (work / 'render.wav').unlink()


def info(seg):
    nz = np.nonzero(np.any(seg != 0, axis=1))[0]
    return dict(samples=len(seg), last=int(nz[-1]) + 1 if len(nz) else 0, lr_equal=bool((seg[:, 0] == seg[:, 1]).all()),
                l_silent=bool((seg[:, 0] == 0).all()), r_silent=bool((seg[:, 1] == 0).all()), peak=int(np.abs(seg.astype(np.int32)).max()))


def merge(out):
    idx = {}
    for f in sorted(out.glob('cut_b_*.json')): idx.update(json.loads(f.read_text()))
    (out / 'cut.json').write_text(json.dumps(idx, indent=1, sort_keys=True))


def reindex(render):
    """the per-batch indexes again from the FLACs and each batch's render.jsonl (once the WAVs are gone)"""
    render = Path(render); out = render.parent / 'cut'
    for work in sorted(render.glob('b_*')):
        ev = [json.loads(l) for l in open(work / 'render.jsonl')]; idx = {}; last_write = {}; started = set()
        for e in ev:
            if e['kind'] == 'start': started.add(e['label'])
            if e['kind'] == 'write' and e['label'] in started: last_write[e['label']] = t_of(e['time'])
            if e['kind'] == 'end':
                lab = e['label']
                raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', str(out / f'{lab}.flac'), '-f', 's16le', '-'], capture_output=True, check=True).stdout
                idx[lab] = dict(batch=work.name, t0=last_write[lab], sample0=round(last_write[lab] * RATE), **info(np.frombuffer(raw, '<i2').reshape(-1, 2)))
        (out / f'cut_{work.name}.json').write_text(json.dumps(idx, indent=1, sort_keys=True))
    merge(out)


if __name__ == '__main__':
    if sys.argv[1] == '--reindex': reindex(sys.argv[2])
    else:
        for d in sys.argv[1:]: cut(d)
