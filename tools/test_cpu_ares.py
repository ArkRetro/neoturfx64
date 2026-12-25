#!/usr/bin/env python3
"""Runs the CPU benchmark cartridge (kof98-cpu.z64, src/cpu_main.c) in ares
and reports, per vertical-blank interrupt, whether the cycle count and work
RAM equal MAME's and how long the VR4300 spent running the 68000 (docs/CPU.md).
ares runs on its own Xvfb display (default :91) with a private copy of its
settings, as tools/test_video_ares.py.

  test_cpu_ares.py [--rom kof98-cpu.z64] [--display 91] [--timeout 1200] [--shot PNG]

With the timing cartridge (--rom kof98-cpu-bench.z64, docs/MISTER_BENCH.md) it
prints the cartridge's own summary lines (KOF BENCH)."""
import argparse, os, re, shutil, subprocess, sys, time
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
EMU = os.environ.get('KOF_EMULATOR', '/workspace/emulator')

def main():
    p = argparse.ArgumentParser()
    p.add_argument('--rom', type=Path, default=ROOT / 'kof98-cpu.z64')
    p.add_argument('--display', default='91'); p.add_argument('--timeout', type=float, default=1200)
    p.add_argument('--shot', type=Path, help='PNG of the ares window once the cartridge is done')
    a = p.parse_args()
    out = ROOT / 'build/ares-cpu'; out.mkdir(parents=True, exist_ok=True)
    for name in ('data146', 'config146'):
        if not (out / name).exists(): shutil.copytree(Path(EMU) / name, out / name)
    (out / 'runtime').mkdir(exist_ok=True); os.chmod(out / 'runtime', 0o700)
    env = dict(os.environ, DISPLAY=':' + a.display, XDG_DATA_HOME=str(out / 'data146'), XDG_CONFIG_HOME=str(out / 'config146'),
               XDG_RUNTIME_DIR=str(out / 'runtime'), LD_LIBRARY_PATH=EMU + '/root/usr/lib/x86_64-linux-gnu',
               VK_DRIVER_FILES=EMU + '/root/usr/share/vulkan/icd.d/lvp_icd.json', LIBGL_ALWAYS_SOFTWARE='1')
    xvfb = None
    if not Path('/tmp/.X11-unix/X' + a.display).exists():
        xvfb = subprocess.Popen(['Xvfb', ':' + a.display, '-screen', '0', '1024x768x24', '-ac', '-nolisten', 'tcp'],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(1.0)
    log_path = out / 'ares.log'; proc = None
    try:
        with log_path.open('w') as lf:
            proc = subprocess.Popen([EMU + '/build/rundir/bin/ares', '--setting', 'Video/Driver=OpenGL 3.2', '--setting', 'Audio/Driver=None',
                                     '--setting', 'General/HomebrewMode=true', '--system', 'Nintendo 64', '--no-file-prompt', str(a.rom.resolve())],
                                    stdout=lf, stderr=subprocess.STDOUT, env=env)
            t0 = time.monotonic()
            while True:
                text = log_path.read_text(errors='replace')
                if 'KOF CPU done' in text:
                    if a.shot:
                        time.sleep(3.0)
                        subprocess.run(['import', '-window', 'root', str(a.shot)], env=env, check=False)
                    break
                if 'KOF ERROR' in text or 'ASSERTION FAILED' in text: sys.exit(text[-3000:])
                if proc.poll() is not None: sys.exit('ares exited\n' + text[-2000:])
                if time.monotonic() - t0 > a.timeout: sys.exit('timeout\n' + text[-2000:])
                time.sleep(1.0)
    finally:
        if proc is not None:
            proc.terminate()
            try: proc.wait(timeout=8)
            except subprocess.TimeoutExpired: proc.kill(); proc.wait()
        if xvfb is not None: xvfb.terminate(); xvfb.wait(timeout=8)
    text = log_path.read_text(errors='replace')
    rows = [(int(n), int(ok), int(us)) for n, ok, us in re.findall(r'KOF CPU irq=(\d+) cyc=\d+ ok=(\d) us=(\d+)', text)]
    bad = [n for n, ok, _ in rows if not ok]
    us = sorted(u for n, _, u in rows if n > 0)
    done = re.search(r'KOF CPU done irqs=(\d+) bad=(\d+)', text)
    print(done.group(0))
    for line in re.findall(r'KOF BENCH .*', text): print(line)
    if us:
        print(f'{len(rows)} interrupts, {len(bad)} differ from MAME{" (first " + str(bad[0]) + ")" if bad else ""}; '
              f'68000 time per interrupt: median {us[len(us) // 2]} us, 90% {us[len(us) * 9 // 10]} us, max {us[-1]} us '
              f'(a frame is 16 896 us at 59.19 Hz)')
    sys.exit(1 if bad or int(done.group(2)) else 0)

if __name__ == '__main__':
    main()
