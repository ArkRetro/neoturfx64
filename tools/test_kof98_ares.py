#!/usr/bin/env python3
"""Runs the integrated cartridge kof98.z64 (src/kof_main.c, docs/INTEGRATION.md)
in ares from power-on with no input until the captured outside world ends,
then reports what the cartridge checked against MAME 0.264 (interrupt cycles,
work RAM, the captured pictures), the sound latch bytes it sent to the player
against the capture's (CAPTURE_DIR/debug.log, in order, with their frames)
and the times per frame. ares runs on its own Xvfb display (default :92)
with a private copy of its settings, as tools/test_cpu_ares.py.

  test_kof98_ares.py [--rom kof98.z64] [--display 92] [--timeout 3600]
                     [--capture build/cap/chain_live] [--shot-every SECONDS] [--out build/ares-kof98]"""
import argparse, os, re, shutil, subprocess, sys, time
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
EMU = os.environ.get('KOF_EMULATOR', '/workspace/emulator')

def capture_latches(cap):
    """(neo_hw frame number, byte) of every sound latch write, from the I/O log and the interrupt lines' cycles."""
    from capfiles import open_log   # (debug.log, or debug.log.xz of a compressed capture)
    out = []
    for line in open_log(cap):
        m = re.match(r'IOW pc=\w+ a=32000[01] d=(\w+) c=(\d+)', line)
        if m: out.append(int(m.group(1), 16))
    return out

def main():
    p = argparse.ArgumentParser()
    p.add_argument('--rom', type=Path, default=ROOT / 'kof98.z64')
    p.add_argument('--display', default='92'); p.add_argument('--timeout', type=float, default=3600)
    p.add_argument('--capture', type=Path, default=ROOT / 'build/cap/chain_live')
    p.add_argument('--shot-every', type=float, default=0)
    p.add_argument('--out', type=Path, default=ROOT / 'build/ares-kof98')
    a = p.parse_args()
    from romfs_manifest import rom_tag   # the romfs the cartridge was built from (docs/BUILD.md)
    print(f'{a.rom}: {rom_tag(a.rom)}', flush=True)
    out = a.out; out.mkdir(parents=True, exist_ok=True)
    for name in ('data146', 'config146'):
        if not (out / name).exists(): shutil.copytree(Path(EMU) / name, out / name)
    (out / 'runtime').mkdir(exist_ok=True); os.chmod(out / 'runtime', 0o700)
    env = dict(os.environ, DISPLAY=':' + a.display, XDG_DATA_HOME=str(out / 'data146'), XDG_CONFIG_HOME=str(out / 'config146'),
               XDG_RUNTIME_DIR=str(out / 'runtime'), LD_LIBRARY_PATH=EMU + '/root/usr/lib/x86_64-linux-gnu',
               VK_DRIVER_FILES=EMU + '/root/usr/share/vulkan/icd.d/lvp_icd.json', LIBGL_ALWAYS_SOFTWARE='1')
    xvfb = None
    from run_ares import x_alive   # (a socket left by a dead server does not count)
    if not x_alive(a.display):
        xvfb = subprocess.Popen(['Xvfb', ':' + a.display, '-screen', '0', '1024x768x24', '-ac', '-nolisten', 'tcp'],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(1.0)
    log_path = out / 'ares.log'; proc = None; failed = None
    try:
        with log_path.open('w') as lf:
            proc = subprocess.Popen([EMU + '/build/rundir/bin/ares', '--setting', 'Video/Driver=OpenGL 3.2', '--setting', 'Audio/Driver=None',
                                     '--setting', 'General/HomebrewMode=true', '--system', 'Nintendo 64', '--no-file-prompt', str(a.rom.resolve())],
                                    stdout=lf, stderr=subprocess.STDOUT, env=env)
            t0 = time.monotonic(); next_shot = a.shot_every; k = 0
            while True:
                text = log_path.read_text(errors='replace')
                el = time.monotonic() - t0
                if a.shot_every and el >= next_shot:
                    subprocess.run(['import', '-window', 'root', str(out / f'shot{k:03d}.png')], env=env, check=False)
                    k += 1; next_shot += a.shot_every
                # the bench mode (src/kof_main.c perf_frame) ends in its summary screen: six KOF BENCHSUM lines
                bench_done = text.count('KOF BENCHSUM') >= 6
                if 'KOF LIVE done' in text or bench_done or 'KOF ERROR' in text or 'ASSERTION FAILED' in text:
                    time.sleep(2.0)
                    subprocess.run(['import', '-window', 'root', str(out / 'end.png')], env=env, check=False)
                    if 'KOF LIVE done' not in text and not bench_done: failed = text[-3000:]
                    break
                if proc.poll() is not None: failed = 'ares exited\n' + text[-2000:]; break
                if el > a.timeout: failed = 'timeout\n' + text[-2000:]; break
                time.sleep(1.0)
    finally:
        if proc is not None:
            proc.terminate()
            try: proc.wait(timeout=8)
            except subprocess.TimeoutExpired: proc.kill(); proc.wait()
        if xvfb is not None: xvfb.terminate(); xvfb.wait(timeout=8)
    text = log_path.read_text(errors='replace')
    for line in re.findall(r'KOF (?:LIVE|LAST|ERROR|IRQ|BUILD|BENCHSUM|BENCH) .*', text)[-18:]: print(line)
    pics = re.findall(r'KOF PICTURE frame=(\d+) crc=\w+ expect=\w+ match=(\d)', text)
    print(f'pictures: {sum(int(m) for _, m in pics)}/{len(pics)} equal to MAME' + (f'; differ: {[f for f, m in pics if m == "0"]}' if any(m == '0' for _, m in pics) else ''))
    sent = [int(b, 16) for _, b in re.findall(r'KOF LATCH frame=(\d+) byte=(\w+)', text)]
    want = capture_latches(a.capture)
    n = min(len(sent), len(want)); first = next((i for i in range(n) if sent[i] != want[i]), None)
    print(f'sound latch: {len(sent)} bytes sent to kof_audio, the capture has {len(want)}; '
          + ('the first ' + str(n) + ' equal' if first is None else f'first difference at byte {first}: {sent[first]:02x} vs {want[first]:02x}'))
    if failed: sys.exit(failed)

if __name__ == '__main__':
    main()
