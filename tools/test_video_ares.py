#!/usr/bin/env python3
"""Runs the video test cartridge (kof98-video.z64, src/main.c) in ares and
compares every frame it draws with MAME 0.264's picture (docs/VIDEO.md).

The cartridge writes, per frame, the CRC-32 of its 320x224 picture (the
middle of its 320x240 output) and the CRC of MAME's, and the full picture as
RGB888 rows when they differ; this tool checks both against
build/expected/<name>.rgb (tools/build_romfs.py) and reports the pixels that
differ. ares runs on its own Xvfb display (default :92) with a private copy
of its settings (the shared ones are never written).

  test_video_ares.py [--rom kof98-video.z64] [--display 92] [--timeout 600]
"""
import argparse, json, os, re, shutil, subprocess, sys, time, zlib
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
EMU = os.environ.get('KOF_EMULATOR', '/workspace/emulator')

def main():
    p = argparse.ArgumentParser()
    p.add_argument('--rom', type=Path, default=ROOT / 'kof98-video.z64')
    p.add_argument('--display', default='92'); p.add_argument('--timeout', type=float, default=600)
    a = p.parse_args()
    from romfs_manifest import rom_tag   # the romfs the cartridge was built from (docs/BUILD.md)
    print(f'{a.rom}: {rom_tag(a.rom)}', flush=True)
    out = ROOT / 'build/ares-video'; out.mkdir(parents=True, exist_ok=True)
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
                if 'KOF VIDEO done' in text: break
                if 'KOF ERROR' in text or 'ASSERTION FAILED' in text or 'RSP CRASH' in text:
                    sys.exit(text[-3000:])
                if proc.poll() is not None: sys.exit('ares exited\n' + text[-2000:])
                if time.monotonic() - t0 > a.timeout: sys.exit('timeout\n' + text[-2000:])
                time.sleep(0.5)
            wall = time.monotonic() - t0
    finally:
        if proc is not None:
            proc.terminate()
            try: proc.wait(timeout=8)
            except subprocess.TimeoutExpired: proc.kill(); proc.wait()
        if xvfb is not None: xvfb.terminate(); xvfb.wait(timeout=8)
    text = log_path.read_text(errors='replace')
    frames = []
    for m in re.finditer(r'KOF FRAME (\S+) rects=(\d+) writes=(\d+) crc=(\w+) expect=(\w+) match=(\d) build_us=(\d+) cache_us=(\d+) rdp_us=(\d+) colour_us=(\d+) misses=(\d+) decode_us=(\d+) lz4_in=(\d+)', text):
        name = m[1]
        exp = (ROOT / 'build/expected' / (name + '.rgb')).read_bytes()
        crc = int(m[4], 16)
        if crc == zlib.crc32(exp):
            differ = 0
        else:
            rows = {int(r[1]): bytes.fromhex(r[2]) for r in re.finditer(r'KOF ROW %s (\d+) (\w+)' % re.escape(name), text)}
            got = b''.join(rows[y] for y in range(224))
            differ = sum(1 for i in range(0, len(exp), 3) if exp[i:i + 3] != got[i:i + 3])
        frames.append(dict(name=name, rects=int(m[2]), writes=int(m[3]), equal_pixels=320 * 224 - differ, differ=differ,
                           build_us=int(m[7]), cache_us=int(m[8]), rdp_us=int(m[9]), colour_us=int(m[10]),
                           block_misses=int(m[11]), decode_us=int(m[12]), lz4_bytes_in=int(m[13])))
        print(f"{name}: {'EQUAL' if not differ else str(differ) + ' pixels differ'} rects={m[2]} build={m[7]}us cache={m[8]}us "
              f"rdp={m[9]}us colour={m[10]}us blocks={m[11]}")
    ok = frames and all(f['differ'] == 0 for f in frames)
    (out / 'result.json').write_text(json.dumps(dict(status='PASS' if ok else 'FAIL', emulator='ares', wall_seconds=round(wall, 1), frames=frames), indent=1) + '\n')
    print(f"{sum(f['differ'] == 0 for f in frames)} of {len(frames)} frames equal to MAME pixel for pixel (ares)")
    sys.exit(0 if ok else 1)

if __name__ == '__main__':
    main()
