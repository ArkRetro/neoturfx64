#!/usr/bin/env python3
"""Runs a cartridge (default turfmast.z64) in ares on its own Xvfb display for SECONDS, a screenshot every --shot-every
seconds, with a private copy of ares's settings as tools/test_kof98_ares.py; the log in OUT/ares.log. Stops early on
a KOF ERROR / assertion line or when ares exits. No input but START on the release's soft DIP screen at power-on
(src/kof_options.c: Return, bound below to START, leaves it with nothing changed).

  run_ares.py [--rom pulstar.z64] [--display 91] [--seconds 600] [--shot-every 30] [--out build/ares-run] [--until RE]"""
import argparse, os, re, shutil, subprocess, sys, time
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
EMU = os.environ.get('KOF_EMULATOR', '/workspace/emulator')


def x_alive(display):
    import socket
    s = socket.socket(socket.AF_UNIX)
    try: s.connect('/tmp/.X11-unix/X' + display); return True
    except OSError: return False
    finally: s.close()


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--rom', type=Path, default=ROOT / 'turfmast.z64')
    p.add_argument('--display', default='91'); p.add_argument('--seconds', type=float, default=600)
    p.add_argument('--shot-every', type=float, default=30); p.add_argument('--out', type=Path, default=ROOT / 'build/ares-run')
    p.add_argument('--until', help='also stop once a log line matches this regex (e.g. "KOF P1 END")')
    a = p.parse_args()
    out = a.out; out.mkdir(parents=True, exist_ok=True)
    for name in ('data146', 'config146'):
        if not (out / name).exists(): shutil.copytree(Path(EMU) / name, out / name)
    # START of VirtualPad1 on Return (ares's keyboard 0x1/0/89, as test_pulstar_ares.py's bindings) for the soft DIP
    # screen; the emulator's own data146 binds nothing
    bml = out / 'data146/ares/settings.bml'
    if bml.exists():
        t = bml.read_text(errors='replace'); i = t.find('VirtualPad1')
        if i >= 0 and t.find('  Start: ;;', i) == t.find('  Start:', i) >= 0:
            j = t.find('  Start: ;;', i); bml.write_text(t[:j] + '  Start: 0x1/0/89;;' + t[j + len('  Start: ;;'):])
    (out / 'runtime').mkdir(exist_ok=True); os.chmod(out / 'runtime', 0o700)
    env = dict(os.environ, DISPLAY=':' + a.display, XDG_DATA_HOME=str(out / 'data146'), XDG_CONFIG_HOME=str(out / 'config146'),
               XDG_RUNTIME_DIR=str(out / 'runtime'), LD_LIBRARY_PATH=EMU + '/root/usr/lib/x86_64-linux-gnu',
               VK_DRIVER_FILES=EMU + '/root/usr/share/vulkan/icd.d/lvp_icd.json', LIBGL_ALWAYS_SOFTWARE='1')
    xvfb = None
    if not x_alive(a.display):  # a socket left by a dead server does not count (Xvfb replaces its stale lock)
        xvfb = subprocess.Popen(['Xvfb', ':' + a.display, '-screen', '0', '1024x768x24', '-ac', '-nolisten', 'tcp'],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(1.0)
    log_path = out / 'ares.log'; proc = None
    try:
        with log_path.open('w') as lf:
            proc = subprocess.Popen([EMU + '/build/rundir/bin/ares', '--setting', 'Video/Driver=OpenGL 3.2', '--setting', 'Audio/Driver=None',
                                     '--setting', 'General/HomebrewMode=true', '--system', 'Nintendo 64', '--no-file-prompt', str(a.rom.resolve())],
                                    stdout=lf, stderr=subprocess.STDOUT, env=env)
            t0 = time.monotonic(); next_shot = a.shot_every; k = 0; opts = False
            while True:
                el = time.monotonic() - t0
                if el >= next_shot:
                    subprocess.run(['import', '-window', 'root', str(out / f'shot{k:03d}.png')], env=env, check=False)
                    k += 1; next_shot += a.shot_every
                text = log_path.read_text(errors='replace')
                if not opts and 'KOF OPTIONS table=' in text:
                    time.sleep(1.5); opts = True
                    win = subprocess.check_output(['/usr/bin/xdotool', 'search', '--onlyvisible', '--class', 'ares'], env=env, text=True).split()[-1]
                    subprocess.run(['/usr/bin/xdotool', 'windowfocus', '--sync', win], env=env, check=True)
                    for d in ('keydown', 'keyup'): subprocess.run(['/usr/bin/xdotool', d, 'Return'], env=env, check=True); time.sleep(0.3)
                if 'KOF ERROR' in text or 'ASSERTION FAILED' in text:
                    time.sleep(2.0); subprocess.run(['import', '-window', 'root', str(out / 'end.png')], env=env, check=False); break
                if a.until and re.search(a.until, text): time.sleep(1.0); break
                if proc.poll() is not None or el > a.seconds: break
                time.sleep(1.0)
    finally:
        if proc is not None:
            proc.terminate()
            try: proc.wait(timeout=8)
            except subprocess.TimeoutExpired: proc.kill(); proc.wait()
        if xvfb is not None: xvfb.terminate(); xvfb.wait(timeout=8)
    text = log_path.read_text(errors='replace')
    for line in re.findall(r'KOF (?:LIVE|ERROR|LOGO complete|DSW|SAVE|LAST|P1 END) .*', text)[-12:]: print(line)


if __name__ == '__main__':
    main()
