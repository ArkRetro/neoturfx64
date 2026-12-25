#!/usr/bin/env python3
"""Run kof-ym-test.z64 (make -C src/audio kof-ym-test.z64) in ares and check
it against the host replay of MAME 0.264's ymfm (tools/ym2610_replay.py):
per second of output, the N64's two checksums of the int32 outputs must equal
the host's, and the CPU time of generate() is reported.
  python3 tools/test_ym_ares.py src/audio/kof-ym-test.z64 build/ym/m32"""
import argparse, json, os, re, subprocess, time
from pathlib import Path
import numpy as np
ROOT = Path(__file__).resolve().parents[1]
RATE = 55555

def run_ares(rom, log, display, timeout, done):
    env = dict(os.environ, DISPLAY=display, LD_LIBRARY_PATH='/workspace/emulator/root/usr/lib/x86_64-linux-gnu',
               VK_DRIVER_FILES='/workspace/emulator/root/usr/share/vulkan/icd.d/lvp_icd.json', LIBGL_ALWAYS_SOFTWARE='1')
    xvfb = None
    if not Path('/tmp/.X11-unix/X' + display.lstrip(':')).exists():
        xvfb = subprocess.Popen(['/workspace/emulator/root/usr/bin/Xvfb', display, '-screen', '0', '1024x768x24', '-ac', '-nolisten', 'tcp'],
                                env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(2)
    try:
        with log.open('w') as f:
            ares = subprocess.Popen(['/workspace/emulator/build/rundir/bin/ares', '--setting', 'Video/Driver=OpenGL 3.2',
                                     '--setting', 'Audio/Driver=None', '--setting', 'General/HomebrewMode=true',
                                     '--system', 'Nintendo 64', '--no-file-prompt', str(rom.resolve())],
                                    stdout=f, stderr=subprocess.STDOUT, env=env)
            end = time.monotonic() + timeout
            while time.monotonic() < end:
                text = log.read_text(errors='replace')
                if done in text or 'ASSERTION' in text.upper() or ares.poll() is not None:
                    break
                time.sleep(2)
            ares.terminate()
            try: ares.wait(timeout=10)
            except subprocess.TimeoutExpired: ares.kill(); ares.wait()
    finally:
        if xvfb: xvfb.terminate(); xvfb.wait()
    return log.read_text(errors='replace')

def main():
    p = argparse.ArgumentParser()
    p.add_argument('rom', type=Path)
    p.add_argument('work', type=Path)
    p.add_argument('--display', default=':93')
    p.add_argument('--timeout', type=int, default=1800)
    a = p.parse_args()
    text = run_ares(a.rom, a.work / 'ares-ym.log', a.display, a.timeout, 'KOF YM TEST DONE')
    secs = [tuple(map(int, m)) for m in re.findall(r'YMSEC (\d+) us=(\d+) misses=(\d+) s1=(-?\d+) s2=(-?\d+)', text)]
    ref = np.fromfile(a.work / 'ref.bin', dtype='<i4').reshape(-1, 3).astype(np.int64)
    out = []
    for sec, us, miss, s1, s2 in secs:
        blk = ref[sec * RATE:(sec + 1) * RATE].reshape(-1)
        if len(blk) < 3 * RATE: continue
        j = np.arange(1, len(blk) + 1, dtype=np.int64)
        h1 = int(blk.sum()); h2 = int((blk * j).sum())
        out.append(dict(sec=sec, us=us, misses=miss, identical=(s1, s2) == (h1, h2)))
    us = [o['us'] for o in out]
    res = dict(seconds=len(out), identical_seconds=sum(o['identical'] for o in out),
               done='KOF YM TEST DONE' in text,
               cpu_us_per_second=dict(min=min(us), median=int(np.median(us)), max=max(us)) if us else None,
               cpu_percent_max=round(max(us) / 1e4, 2) if us else None, per_second=out)
    (a.work / 'ares-ym.json').write_text(json.dumps(res, indent=1) + '\n')
    print(json.dumps({k: v for k, v in res.items() if k != 'per_second'}))

if __name__ == '__main__':
    main()
