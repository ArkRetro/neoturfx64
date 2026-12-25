#!/usr/bin/env python3
"""tools/p3_render.py: every Pulstar sound command the 68000 sends, recorded in isolation in MAME 0.264 from the
user's ROM (P3, docs/P3_SONIDO.md). The plan comes from the Z80 driver's catalogue (tools/pulstar_sound_driver.py,
089-m1): one entry per ADPCM-B command 80-91 and B1-B9, per ADPCM-A command C0-FF and the FM/SSG effect 7F. Each entry runs
tools/mame/render_sound_commands.lua (game-agnostic: 68000 suspended at --suspend, the driver reset 03 and the start
07 the game sends at boot, a silent gap, then the command) with -wavwrite at --rate (default 55556: the YM2610's own
output rate, 8 MHz/144) and KOF_YM_LOG=1 (every Z80 write to the YM2610, for tools/p3_pack.py's checks).
Window per entry, from the driver's record (no guess): the sample's length at its rate, the ADPCM-A rate 8 MHz/432
and the ADPCM-B rate 8 MHz/144 x delta-N/65536; a looping record twice its loop body more (the loop is checked on
the second pass), plus --margin frames. Writes OUT/<cmd>/render.wav, render.jsonl, ym.log (ROM-derived: never in git).

  python3 -I tools/p3_render.py --catalogue build/audio/pulstar_catalogue.json --out build/audio/p3/render [CMD...]"""
import argparse, json, math, os, subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FPS = 59.185606
A_RATE = 8e6 / 432
B_CLOCK = 8e6 / 144


FM_WINDOW_S = 5.0   # an FM/SSG effect (7F): its length is its sequence's, not a record field; the window only has
                    # to hold it (tools/p3_pack.py cuts at its last sound, and checks the window ends silent)


def seconds(e):
    """Playback time of a record: intro (start..end) and, looping, the loop body (loop_start..loop_end)."""
    if e['kind'] == 'fm':
        return FM_WINDOW_S, 0.0
    if e['kind'] == 'adpcma':
        n = (e['end'] - e['start'] + 1) * 2
        return n / A_RATE, (n / A_RATE if e['repeat'] == 0xFF else 0.0)
    r = B_CLOCK * e['delta_n'] / 65536
    intro = (e['end'] - e['start'] + 1) * 2 / r
    body = (e['loop_end'] - e['loop_start'] + 1) * 2 / r if e['loop'] else 0.0
    return intro, body


def render(a, cmds):
    work = a.out / cmds[0] if len(cmds) == 1 else a.out / ('batch_' + cmds[0])
    work.mkdir(parents=True, exist_ok=True)
    cat = {e['command']: e for e in json.loads(a.catalogue.read_text())}
    plan = []
    for c in cmds:
        intro, body = seconds(cat[c])
        plan.append('%s %s %d' % (c, c, math.ceil((intro + 2 * body) * FPS) + a.margin))
    (work / 'plan.txt').write_text('\n'.join(plan) + '\n')
    (work / 'start.cmd').write_text('g\n')
    env = dict(os.environ, KOF_CAPTURE_DIR=str(work), KOF_RENDER_PLAN=str(work / 'plan.txt'),
               KOF_SUSPEND_FRAME=str(a.suspend), KOF_GAP_FRAMES=str(a.gap), KOF_YM_LOG='1')
    if (ROOT / 'build/fixtime.so').exists():
        env['LD_PRELOAD'] = str(ROOT / 'build/fixtime.so'); env['KOF_EPOCH'] = '1796539434'
    cmd = [a.mame, 'pulstar', '-rompath', a.rom_dir, '-bios', 'euro', '-video', 'none', '-sound', 'none',
           '-samplerate', str(a.rate), '-wavwrite', str(work / 'render.wav'), '-skip_gameinfo', '-nothrottle', '-debug',
           '-debugger', 'none', '-debugscript', str(work / 'start.cmd'), '-autoboot_delay', '0',
           '-autoboot_script', str(ROOT / 'tools/mame/render_sound_commands.lua'),
           '-cfg_directory', str(work / 'cfg'), '-nvram_directory', str(work / 'nvram')]
    with (work / 'mame.log').open('w') as log:
        r = subprocess.run(cmd, cwd=work, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=7200)
    ok = r.returncode == 0 and '[LUA ERROR]' not in (work / 'mame.log').read_text()
    return work, ok


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--catalogue', type=Path, default=ROOT / 'build/audio/pulstar_catalogue.json')
    p.add_argument('--out', type=Path, default=ROOT / 'build/audio/p3/render')
    p.add_argument('--mame', default='/usr/games/mame')
    p.add_argument('--rom-dir', default='/home/user/roms')
    p.add_argument('--rate', type=int, default=55556)
    p.add_argument('--suspend', type=int, default=3000)
    p.add_argument('--gap', type=int, default=120)
    p.add_argument('--margin', type=int, default=30)
    p.add_argument('--jobs', type=int, default=2)
    p.add_argument('cmds', nargs='*')
    a = p.parse_args()
    cmds = a.cmds or ['%02X' % c for c in [0x7F] + list(range(0x80, 0x92)) + list(range(0xB1, 0xBA)) + list(range(0xC0, 0x100))]
    music = [c for c in cmds if c < 'C0']; sfx = [c for c in cmds if c >= 'C0']
    batches = [[c] for c in music] + [sfx[i:i + 16] for i in range(0, len(sfx), 16)]   # the effects 16 a run
    with ThreadPoolExecutor(a.jobs) as ex:
        for work, ok in ex.map(lambda b: render(a, b), batches):
            print(('OK   ' if ok else 'FAIL ') + str(work), flush=True)


if __name__ == '__main__':
    main()
