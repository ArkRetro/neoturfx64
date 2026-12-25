#!/usr/bin/env python3
"""Z80 code coverage for the recompiler: every sound command of the driver
catalogue (music, FM/SSG effects, ADPCM-A) played once in MAME 0.264 with the
debugger tracing the Z80 (render_sound_commands.lua, KOF_Z80_COVER), from
the moment the 68000 is suspended (the Z80 already runs 242-m1). The trace
goes through a FIFO (it would be tens of GB) to a reader that keeps the
distinct PCs: WORK/cover_pcs.txt ("ADDR:" lines as tools/recompz80.py reads
them).

    z80_cover.py --rom-dir ROMS [--work build/z80/cover] [--music-frames N]
"""
import argparse, json, os, subprocess, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import render_sound_commands as rsc
ROOT = Path(__file__).resolve().parents[1]


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--rom-dir', type=Path, required=True)
    p.add_argument('--catalogue', type=Path, default=ROOT / 'build/audio/catalogue.json')
    p.add_argument('--work', type=Path, default=ROOT / 'build/z80/cover')
    p.add_argument('--music-frames', type=int, default=1200)
    p.add_argument('--fm-frames', type=int, default=300)
    p.add_argument('--margin', type=int, default=30)
    p.add_argument('--gap-frames', type=int, default=40)
    p.add_argument('--mame', default='/usr/games/mame')
    a = p.parse_args()
    cat = json.loads(a.catalogue.read_text())
    ents = rsc.entries(cat, a)
    w = a.work.resolve()
    for n in ('cfg', 'nvram'):
        (w / n).mkdir(parents=True, exist_ok=True)
    plan = ''.join('%s %s %d\n' % (e['label'], ','.join('%02X' % b for b in e['bytes']), e['frames']) for e in ents)
    (w / 'plan.txt').write_text(plan)
    (w / 'start.cmd').write_text('g\n')
    env = dict(os.environ, KOF_CAPTURE_DIR=str(w), KOF_RENDER_PLAN=str(w / 'plan.txt'),
               KOF_GAP_FRAMES=str(a.gap_frames), KOF_TICK_LOG='0', KOF_Z80_COVER=str(w / 'cover.log'))
    cmd = [a.mame, 'kof98', '-rompath', str(a.rom_dir.resolve()), '-bios', 'euro', '-video', 'none',
           '-sound', 'none', '-skip_gameinfo', '-nothrottle', '-debug', '-debugger', 'none',
           '-debugscript', str(w / 'start.cmd'), '-autoboot_delay', '0',
           '-autoboot_script', str(ROOT / 'tools/mame/render_sound_commands.lua'),
           '-cfg_directory', str(w / 'cfg'), '-nvram_directory', str(w / 'nvram')]
    fifo = w / 'cover.log'
    if fifo.exists():
        fifo.unlink()
    os.mkfifo(fifo)
    with (w / 'mame.log').open('w') as log:
        proc = subprocess.Popen(cmd, cwd=w, env=env, stdout=log, stderr=subprocess.STDOUT)
        pcs = set()
        with open(fifo, 'rb', buffering=1 << 20) as f:
            for l in f:
                if len(l) > 5 and l[4:5] == b':':
                    pcs.add(int(l[:4], 16))
        r = proc.wait(timeout=7200)
    assert r == 0 and '[LUA ERROR]' not in (w / 'mame.log').read_text()
    (w / 'cover_pcs.txt').write_text(''.join(f'{x:04X}:\n' for x in sorted(pcs)))
    print(f'{len(ents)} commands, {len(pcs)} distinct Z80 PCs')


if __name__ == '__main__':
    main()
