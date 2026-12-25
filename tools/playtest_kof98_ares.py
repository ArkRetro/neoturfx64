#!/usr/bin/env python3
"""Playtest of kof98.z64 in ares with the pad driven by xdotool (Xvfb, no capture).

usage: tools/playtest_kof98_ares.py [--rom kof98.z64] [--display 92] [--timeout 1080] [--shot-every 15]

Inserts a coin (N64 Z), presses START, goes through the menus with A (Neo Geo A = N64 B)
and plays one round with the stick and the four buttons (docs/CONTROLES.md). The keys are
ares' bindings in build/ares-kof98/data146/ares/settings.bml (VirtualPad1): arrows, Return
(Start), B (N64 B), A (N64 A), J (C-left), K (C-down), Z (R-Trigger = N64 Z). kof_main.c
logs each change of the Neo Geo inputs (KOF PAD); screenshots go to build/ares-playtest/."""
import argparse, os, random, re, shutil, subprocess, time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EMU = os.environ.get('KOF_EMULATOR', '/workspace/emulator')
XD = '/usr/bin/xdotool'
# Neo Geo input -> X key (docs/CONTROLES.md: A/B/C/D = N64 B / A / C-left / C-down, coin = Z)
KEY = {'A': 'b', 'B': 'a', 'C': 'j', 'D': 'k', 'start': 'Return', 'coin': 'z',
       'up': 'Up', 'down': 'Down', 'left': 'Left', 'right': 'Right'}


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--rom', type=Path, default=ROOT / 'kof98.z64')
    p.add_argument('--display', default='92'); p.add_argument('--timeout', type=float, default=1080)
    p.add_argument('--shot-every', type=float, default=15)
    p.add_argument('--until', type=int, default=0, help='a replay cartridge (make KOF_REPLAY=...): no keys, run to this frame')
    a = p.parse_args()
    from romfs_manifest import rom_tag   # the romfs the cartridge was built from (docs/BUILD.md)
    print(f'{a.rom}: {rom_tag(a.rom)}', flush=True)
    base = ROOT / 'build/ares-kof98'   # its data146 has the pad bindings above
    out = ROOT / 'build/ares-playtest'; out.mkdir(parents=True, exist_ok=True)
    for name in ('data146', 'config146'):
        if not (base / name).exists(): shutil.copytree(Path(EMU) / name, base / name)
    (base / 'runtime').mkdir(exist_ok=True); os.chmod(base / 'runtime', 0o700)
    env = dict(os.environ, DISPLAY=':' + a.display, XDG_DATA_HOME=str(base / 'data146'), XDG_CONFIG_HOME=str(base / 'config146'),
               XDG_RUNTIME_DIR=str(base / 'runtime'), LD_LIBRARY_PATH=EMU + '/root/usr/lib/x86_64-linux-gnu',
               VK_DRIVER_FILES=EMU + '/root/usr/share/vulkan/icd.d/lvp_icd.json', LIBGL_ALWAYS_SOFTWARE='1')
    xvfb = None
    if not Path('/tmp/.X11-unix/X' + a.display).exists():
        xvfb = subprocess.Popen(['Xvfb', ':' + a.display, '-screen', '0', '1024x768x24', '-ac', '-nolisten', 'tcp'],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(1.0)
    log_path = out / 'ares.log'; proc = None; t0 = time.monotonic(); shots = [0, a.shot_every]
    failed = None; steps = []

    def log(): return log_path.read_text(errors='replace')

    def frame():
        m = re.findall(r'KOF LIVE frames=(\d+) ', log()); return int(m[-1]) if m else 0

    def check():
        nonlocal failed
        t = log()
        for bad in ('KOF ERROR', 'ASSERTION FAILED', 'RSP CRASH', 'KOF LIVE end'):
            if bad in t: failed = bad + '\n' + t[-2500:]; raise RuntimeError(failed)
        if proc.poll() is not None: failed = 'ares exited'; raise RuntimeError(failed)
        if time.monotonic() - t0 > a.timeout: raise TimeoutError('time limit')
        if time.monotonic() - t0 >= shots[1]:
            subprocess.run(['import', '-window', 'root', str(out / f'shot{shots[0]:03d}.png')], env=env, check=False)
            shots[0] += 1; shots[1] += a.shot_every

    def wait_frame(n):
        while frame() < n: check(); time.sleep(0.5)

    def press(*names, hold=0.25):
        keys = [KEY[n] for n in names]
        for k in keys: subprocess.run([XD, 'keydown', k], env=env, check=True)
        time.sleep(hold)
        for k in keys: subprocess.run([XD, 'keyup', k], env=env, check=True)
        time.sleep(0.25); check()

    try:
        with log_path.open('w') as lf:
            proc = subprocess.Popen([EMU + '/build/rundir/bin/ares', '--setting', 'Video/Driver=OpenGL 3.2', '--setting', 'Audio/Driver=None',
                                     '--setting', 'General/HomebrewMode=true', '--system', 'Nintendo 64', '--no-file-prompt', str(a.rom.resolve())],
                                    stdout=lf, stderr=subprocess.STDOUT, env=env)
            time.sleep(5)
            win = subprocess.check_output([XD, 'search', '--onlyvisible', '--class', 'ares'], env=env, text=True).split()[-1]
            subprocess.run([XD, 'windowfocus', '--sync', win], env=env, check=True)
            if a.until:
                wait_frame(a.until); steps.append(('until', frame())); raise RuntimeError('until')
            wait_frame(900); press('coin'); steps.append(('coin', frame()))
            wait_frame(frame() + 120); press('start'); steps.append(('start', frame()))
            for i in range(40):   # mode, team, three fighters, order, play mode: A through the menus
                wait_frame(frame() + 60); press('A')
            steps.append(('menus done', frame()))
            rnd = random.Random(98); f_end = frame() + 5400   # about one round
            while frame() < f_end:
                d = rnd.choice(['right', 'left', 'down', 'up', None, 'right'])
                b = rnd.choice(['A', 'B', 'C', 'D', None])
                names = [n for n in (d, b) if n]
                if names: press(*names, hold=rnd.choice([0.15, 0.3, 0.6]))
                else: time.sleep(0.3); check()
            steps.append(('round', frame()))
    except TimeoutError:
        steps.append(('time limit', frame()))
    except RuntimeError:
        pass
    finally:
        if proc is not None:
            subprocess.run(['import', '-window', 'root', str(out / 'end.png')], env=env, check=False)
            proc.terminate()
            try: proc.wait(timeout=8)
            except subprocess.TimeoutExpired: proc.kill(); proc.wait()
        if xvfb is not None: xvfb.terminate(); xvfb.wait(timeout=8)
    t = log()
    print('steps:', steps)
    print('pad changes:', len(re.findall(r'KOF PAD ', t)), 'latch writes:', len(re.findall(r'KOF LATCH ', t)))
    for line in re.findall(r'KOF (?:LIVE frames|ERROR|LIVE end).*', t)[-3:]: print(line[:300])
    print('FAILED: ' + failed[:1500] if failed else 'no error, assertion or stop')
    return 1 if failed else 0


if __name__ == '__main__':
    raise SystemExit(main())
