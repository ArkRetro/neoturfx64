#!/usr/bin/env python3
"""F3 tests of pulstar.z64 in ares (lane B): the FlashRAM, the soft DIP screen, Free Play, the pads and the credit on
the logo, with the pads driven by xdotool on its own Xvfb display and the log read for the KOF lines.

  test_pulstar_ares.py STEP [--rom pulstar.z64] [--display 92] [--base build/ares-b] [--until FRAME]

ares keeps the cartridge's FlashRAM next to a copy of the ROM in BASE/run/ (AutoSaveMemory), so the steps run in
order on the same copy: 'blank' deletes it first (a FlashRAM in blank), the others keep it.
  blank   power on, START on the soft DIP screen (it comes at every power-on), no other input (with --until past 1100: START at frame 1100, Free Play: no coin), run to --until
  opts    the soft DIP screen at power-on: down x4, right x4 (DIFFICULTY LEVEL 8), down, right
          (CREDIT INDI. WITH OUT), down, right (LEVEL INDI. WITH OUT); START released and pressed: run to --until (START at 1100 as in blank)
  again   power on again: the soft DIP screen with what the FlashRAM holds, then START, run to --until
  twop    START of P2 (pad 2) at frame 1100: a two-player game; run to --until
  gameover  START at frame 1100 and no input: the game is lost to GAME OVER and BEST PILOTS; stops once the save
          requested at the BIOS's copy of the work area after it (KOF SAVE slot copy) is written, and --after frames
          more (an attract cycle: no further save), or at --until
  replay  no input from here (a make KOF_REPLAY=INPUTS KOF_REPLAY_SAVE=1 ROM plays a capture's); with --flash the
          FlashRAM starts as that file (a MAME nvram saveram: its 16-bit words byte-swapped to the 68000's order); stops
          as gameover does, then the FlashRAM's first 64 KB go to BASE/replay/flash_after.bin
  power   power on with the FlashRAM as it is, START on the soft DIP screen, stop at the KOF SAVE backup RAM line (what was loaded, its hash)
--start moves the START of blank, opts, twop and gameover from frame 1100.
BASE/data146/ares/settings.bml holds the bindings (VirtualPad1: arrows, Return START, a N64 A, b N64 B, z N64 Z,
j/k/l C left/down/right; VirtualPad2: t g f h, n START, q N64 A, w N64 B). Screenshots and the log in BASE/<step>/."""
import argparse, os, re, shutil, subprocess, time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EMU = os.environ.get('KOF_EMULATOR', '/workspace/emulator')
XD = '/usr/bin/xdotool'


# the pad inputs the steps press (the bindings in the docstring): VirtualPad1 for all, VirtualPad2 for twop
NEEDED = {'VirtualPad1': ['Pad.Up', 'Pad.Down', 'Pad.Left', 'Pad.Right', 'Start', 'A..South', 'X..West'],
          'VirtualPad2': ['Pad.Up', 'Start', 'A..South']}


def pads_unbound(bml):
    """the NEEDED inputs with no binding in ares's settings.bml (its 'Name: binding;;' lines under each pad)"""
    got, pad = {}, None
    for line in bml.read_text(errors='replace').splitlines() if bml.exists() else []:
        if line and not line[0].isspace(): pad = line.strip(); continue
        m = re.match(r'\s+([^:]+):\s*(.*?);;', line)
        if pad in NEEDED and m: got[(pad, m.group(1))] = m.group(2).strip()
    return [f'{p} {n}' for p, ns in NEEDED.items() for n in ns if not got.get((p, n))]


def main():
    p = argparse.ArgumentParser()
    p.add_argument('step', choices=['blank', 'opts', 'again', 'twop', 'gameover', 'replay', 'power'])
    p.add_argument('--flash', type=Path, help="replay: the FlashRAM's start, a MAME saveram (64 KB, words byte-swapped)")
    p.add_argument('--rom', type=Path, default=ROOT / 'pulstar.z64')
    p.add_argument('--display', default='92'); p.add_argument('--base', type=Path, default=ROOT / 'build/ares-b')
    p.add_argument('--start', type=int, default=1100, help="the frame of START (from a blank FlashRAM the BIOS's first boot puts the title later: 2400)")
    p.add_argument('--hold', type=float, default=0.5, help='seconds START is held')
    p.add_argument('--after', type=int, default=0, help='gameover, replay: frames to run on once the save is written')
    p.add_argument('--until', type=int, default=900); p.add_argument('--timeout', type=float, default=3000)
    a = p.parse_args()
    base = a.base; run = base / 'run'; out = base / a.step
    run.mkdir(parents=True, exist_ok=True); out.mkdir(parents=True, exist_ok=True)
    for name in ('data146', 'config146'):
        if not (base / name).exists(): shutil.copytree(Path(EMU) / name, base / name)
    (base / 'runtime').mkdir(exist_ok=True); os.chmod(base / 'runtime', 0o700)
    if a.step != 'replay':   # the steps that press keys (power: START on the soft DIP screen): without the bindings the keys reach no pad
        unbound = pads_unbound(base / 'data146/ares/settings.bml')
        if unbound:
            raise SystemExit(f"{base}/data146/ares/settings.bml: no binding for {', '.join(unbound)} (a data146 copied from the "
                             "emulator has none; the bindings above, e.g. those of build/ares-b/data146): the keys would be lost")
    rom = run / 'pulstar.z64'
    if a.step == 'blank':
        for f in run.iterdir():
            if f.is_file(): f.unlink()
    shutil.copyfile(a.rom, rom)
    if a.step == 'replay' and a.flash:
        m = a.flash.read_bytes(); assert len(m) == 65536
        be = bytes(b for i in range(0, 65536, 2) for b in (m[i + 1], m[i]))
        (run / 'pulstar.flash').write_bytes(be + b'\xff' * 65536)   # (the second half: erased)
    env = dict(os.environ, DISPLAY=':' + a.display, XDG_DATA_HOME=str(base / 'data146'), XDG_CONFIG_HOME=str(base / 'config146'),
               XDG_RUNTIME_DIR=str(base / 'runtime'), LD_LIBRARY_PATH=EMU + '/root/usr/lib/x86_64-linux-gnu',
               VK_DRIVER_FILES=EMU + '/root/usr/share/vulkan/icd.d/lvp_icd.json', LIBGL_ALWAYS_SOFTWARE='1')
    xvfb = None
    if not Path('/tmp/.X11-unix/X' + a.display).exists():
        xvfb = subprocess.Popen(['Xvfb', ':' + a.display, '-screen', '0', '1024x768x24', '-ac', '-nolisten', 'tcp'],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(1.0)
    log_path = out / 'ares.log'; proc = None; t0 = time.monotonic(); failed = None; steps = []; nshot = [0]

    def log(): return log_path.read_text(errors='replace')

    def frame():
        m = re.findall(r'KOF LIVE frames=(\d+) ', log()); return int(m[-1]) if m else 0

    def shot(name):
        subprocess.run(['import', '-window', 'root', str(out / f'{nshot[0]:02d}_{name}.png')], env=env, check=False); nshot[0] += 1

    def check():
        nonlocal failed
        t = log()
        for bad in ('KOF ERROR', 'ASSERTION FAILED', 'RSP CRASH', 'KOF LIVE end'):
            if bad in t: failed = bad + '\n' + t[-2000:]; raise RuntimeError(failed)
        if proc.poll() is not None: failed = 'ares exited'; raise RuntimeError(failed)
        if time.monotonic() - t0 > a.timeout: raise TimeoutError('time limit')

    def wait_log(pat, limit=600):
        t1 = time.monotonic()
        while not re.search(pat, log()):
            check(); time.sleep(0.5)
            if time.monotonic() - t1 > limit: raise TimeoutError('no ' + pat)

    def wait_frame(n):
        while frame() < n: check(); time.sleep(0.5)

    def options_start():
        """the release's soft DIP screen at every power-on (src/kof_options.c; builds with KOF_SAVE, kof_main.c):
        START leaves it with nothing changed; the check and replay builds have none (no line before the 68000's)"""
        t1 = time.monotonic()
        while not re.search(r'KOF OPTIONS table', log()):
            check(); time.sleep(0.5)
            if re.search(r'KOF SAVE|KOF FT |KOF LATCH', log()) or time.monotonic() - t1 > 20: return
        time.sleep(1.5); shot('options'); press('Return'); steps.append(('options screen: start', frame()))

    def key(k, down):
        subprocess.run([XD, 'keydown' if down else 'keyup', k], env=env, check=True)

    def press(k, hold=0.3):
        key(k, True); time.sleep(hold); key(k, False); time.sleep(0.4); check()

    try:
        with log_path.open('w') as lf:
            proc = subprocess.Popen([EMU + '/build/rundir/bin/ares', '--setting', 'Video/Driver=OpenGL 3.2', '--setting', 'Audio/Driver=None',
                                     '--setting', 'General/HomebrewMode=true', '--system', 'Nintendo 64', '--no-file-prompt', str(rom)],
                                    stdout=lf, stderr=subprocess.STDOUT, env=env)
            time.sleep(4)
            win = subprocess.check_output([XD, 'search', '--onlyvisible', '--class', 'ares'], env=env, text=True).split()[-1]
            subprocess.run([XD, 'windowfocus', '--sync', win], env=env, check=True)
            if a.step in ('opts', 'again'):   # the soft DIP screen comes at every power-on (src/kof_options.c)
                wait_log(r'KOF LOGO complete'); shot('logo_end')
                wait_log(r'KOF OPTIONS table'); time.sleep(2); shot('options')
                if a.step == 'opts':
                    for k in ['Down'] * 4 + ['Right'] * 4 + ['Down', 'Right', 'Down', 'Right']: press(k)
                    shot('options_changed')
                press('Return'); steps.append(('options closed', frame()))
            elif a.step == 'power':
                options_start(); wait_log(r'KOF SAVE backup RAM'); time.sleep(2); a.until = 0
            elif os.environ.get('ARES_STATE_LOAD'):   # (tools/ares/state-save-load.patch) a running game: no logo, no screen
                time.sleep(5)
            else:
                wait_log(r'KOF LOGO start', 120); time.sleep(3); shot('logo')
                wait_log(r'KOF LOGO complete'); shot('logo_end')
                options_start()
            if a.until > a.start and a.step != 'replay':   # the title (Free Play: START with no coin)
                wait_frame(a.start); shot('title')
                if a.step == 'twop': press('n', 0.5); steps.append(('P2 START', frame()))
                else: press('Return', a.hold); steps.append(('P1 START', frame()))
            last = frame(); hold = None; saved = None
            while frame() < a.until:
                if a.step == 'twop' and frame() >= last + 100:
                    last = frame(); shot(f'f{last}')
                    # both pads: P1 shoots with Z, P2 with its A, and moves; the game reads the pad of the player in turn
                    hold = 'q' if hold == 'z' else 'z'; press(hold, 1.0); press('Up' if hold == 'z' else 't', 0.5)
                else:
                    check(); time.sleep(1.0)
                    if a.step in ('gameover', 'replay'):
                        t = log(); i = t.rfind('KOF SAVE slot copy')
                        if i >= 0:
                            m = re.search(r'KOF SAVE request: sectors ([0-9a-f]+)', t[i:])
                            if m and len(re.findall(r'KOF SAVE sector \d written', t[i + m.start():])) >= bin(int(m.group(1), 16)).count('1'):
                                if saved is None: saved = frame(); steps.append(('slot copy saved', saved))
                                if frame() >= saved + a.after: break
            shot('end'); steps.append(('until', frame()))
    except TimeoutError as e:
        steps.append(('time limit', str(e), frame()))
    except RuntimeError:
        pass
    finally:
        if proc is not None:
            proc.terminate()
            try: proc.wait(timeout=8)
            except subprocess.TimeoutExpired: proc.kill(); proc.wait()
        if xvfb is not None: xvfb.terminate(); xvfb.wait(timeout=8)
    t = log()
    if a.step == 'replay' and (run / 'pulstar.flash').exists():
        (out / 'flash_after.bin').write_bytes((run / 'pulstar.flash').read_bytes()[:65536])
    print('steps:', steps)
    print('save files:', sorted(f.name for f in run.iterdir()))
    for line in re.findall(r'KOF (?:SAVE|OPTIONS|DSW|PAD|LOGO complete|ERROR).*', t)[:40]: print(line[:200])
    i = t.rfind('KOF SAVE slot copy')
    if i >= 0: print('save requests after the slot copy\'s:', len(re.findall(r'KOF SAVE request', t[i:])) - 1)
    print('FAILED: ' + failed[:1500] if failed else 'no error, assertion or stop')
    return 1 if failed else 0


if __name__ == '__main__':
    raise SystemExit(main())
