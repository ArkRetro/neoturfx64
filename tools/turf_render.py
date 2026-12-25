#!/usr/bin/env python3
"""tools/turf_render.py: every turfmast sound command the game uses, recorded in isolation in MAME 0.264 from the
user's ROM (docs/TURF_SONIDO.md, paso 4; the method of tools/p3_render.py). The list is tools/turf_sound_catalog.py's
186 used commands (build/audio/turf_used.json) plus the coin 0F and the BIOS's 02 (the eyecatch's command: in 200-m1
the empty song 24DE). Each entry runs tools/mame/render_sound_commands.lua with KOF_RENDER_PREFIX=03 (the driver's
reset through the NMI, 1F4B, as the BIOS does at frame 748 of the attract; 200-m1 has no start byte), a silent gap,
then the command's bytes one per frame as 0x803F6 sends them (mode byte, then the value): -wavwrite at 55 556 Hz (the
YM2610's own rate, 8 MHz/144) and KOF_YM_LOG=1.
Window: the catalogue's length (build/audio/turf_catalog.json: an end, or the intro and one loop) and for a looping
entry two loops more, so the loop can be measured on the recording; songs without an end are capped at --song-cap s,
effects at --sfx-cap s. Writes OUT/<batch>/render.jsonl, ym.log and, by tools/turf_cut.py, OUT/../cut/<cmd>.flac (the raw render.wav is
deleted once cut, unless --keep-wav; ROM-derived: never in git).

  python3 -I tools/turf_render.py [--out build/audio/turf/render] [CMD...]"""
import argparse, json, math, os, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
FPS = 59.185606


def window(e, a):
    """seconds to record for one catalogue entry (its length, or its intro and three loop bodies)"""
    cap = a.song_cap if e['kind'] == 'song' or e.get('going') else a.sfx_cap
    if e.get('how') != 'slots' and e.get('going'): return cap   # a loop the catalogue only guessed (ADPCM-B tail, key-ons): measured here
    if e.get('loop'): return min(cap, e['loop'][0] + 3 * e['loop'][1] + 2.0)
    return min(cap, e['length'] + 1.0)


def render(a, batch, cat):
    work = a.out / ('b_' + batch[0])
    work.mkdir(parents=True, exist_ok=True)
    plan = []
    for c in batch:
        if c in ('0F', '02'): secs, b = (4.0 if c == '0F' else 3.0), c
        else: secs, b = window(cat[c], a), '%s,%s' % (c[:2], c[2:])
        plan.append('%s %s %d' % (c, b, math.ceil(secs * FPS) + a.margin))
    (work / 'plan.txt').write_text('\n'.join(plan) + '\n')
    (work / 'start.cmd').write_text('g\n')
    env = dict(os.environ, KOF_CAPTURE_DIR=str(work), KOF_RENDER_PLAN=str(work / 'plan.txt'), KOF_RENDER_PREFIX='03',
               KOF_SUSPEND_FRAME=str(a.suspend), KOF_GAP_FRAMES=str(a.gap), KOF_YM_LOG='1')
    if (ROOT / 'build/fixtime.so').exists():
        env['LD_PRELOAD'] = str(ROOT / 'build/fixtime.so'); env['KOF_EPOCH'] = '1796539434'
    cmd = [a.mame, 'turfmast', '-rompath', a.rom_dir, '-bios', 'euro', '-video', 'none', '-sound', 'none',
           '-samplerate', str(a.rate), '-wavwrite', str(work / 'render.wav'), '-skip_gameinfo', '-nothrottle', '-debug',
           '-debugger', 'none', '-debugscript', str(work / 'start.cmd'), '-autoboot_delay', '0',
           '-autoboot_script', str(ROOT / 'tools/mame/render_sound_commands.lua'),
           '-cfg_directory', str(work / 'cfg'), '-nvram_directory', str(work / 'nvram')]
    with (work / 'mame.log').open('w') as log:
        r = subprocess.run(cmd, cwd=work, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=7200)
    ok = r.returncode == 0 and '[LUA ERROR]' not in (work / 'mame.log').read_text()
    if ok and not a.keep_wav:
        import turf_cut; turf_cut.cut(work)   # the cuts, and the raw WAV deleted (the disk)
    return work, ok


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--catalogue', type=Path, default=ROOT / 'build/audio/turf_catalog.json')
    p.add_argument('--used', type=Path, default=ROOT / 'build/audio/turf_used.json')
    p.add_argument('--out', type=Path, default=ROOT / 'build/audio/turf/render')
    p.add_argument('--mame', default='/usr/games/mame'); p.add_argument('--rom-dir', default='/home/user/roms')
    p.add_argument('--rate', type=int, default=55556)
    p.add_argument('--suspend', type=int, default=1000, help='frame: after the game switched the Z80 to 200-m1 (748) and sent 00 33')
    p.add_argument('--gap', type=int, default=60); p.add_argument('--margin', type=int, default=30)
    p.add_argument('--song-cap', type=float, default=330); p.add_argument('--sfx-cap', type=float, default=70)
    p.add_argument('--jobs', type=int, default=2); p.add_argument('--keep-wav', action='store_true')
    p.add_argument('cmds', nargs='*')
    a = p.parse_args(); a.out = a.out.resolve()
    cat = {e['cmd']: e for e in json.loads(a.catalogue.read_text())}
    cmds = a.cmds or json.loads(a.used.read_text()) + ['0F']
    songs = [c for c in cmds if c.startswith('00')]; rest = [c for c in cmds if not c.startswith('00')]
    batches = [[c] for c in songs] + [rest[i:i + 24] for i in range(0, len(rest), 24)]
    with ThreadPoolExecutor(a.jobs) as ex:
        for work, ok in ex.map(lambda b: render(a, b, cat), batches):
            print(work.name, 'ok' if ok else 'FAILED', flush=True)


if __name__ == '__main__':
    main()
