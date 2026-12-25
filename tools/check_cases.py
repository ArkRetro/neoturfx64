#!/usr/bin/env python3
"""What no stage capture covers, in the code without time (lane P6, docs/P1_SIN_MAQUINA.md "P6"): tools/recomp/p1boot.c
from power-on with controls made here, each step found from the run itself (the VBlank where the BIOS shows the
continue screen, ...), with DSW 0xff (credits) and 0xbf (Free Play, the cartridge's):
  continue    START (and a coin before it with credits) on each continue screen, three times; then the countdown left
              to run out: GAME OVER and the attract again;
  countdown   no continue: the countdown runs out, the attract again;
  p2join      the second player's coin and START during P1's game: in MAME 0.264 (capture p6_p2join) P2 does not
              join (the two take turns only from a two-player start); the same is asked here, and P1 plays on;
  test        the TEST switch (MAME's :TEST Service Mode) in the attract and in the game;
  demo        no control at all for DEMO VBlanks (several attract cycles).
Each run must reach its VBlank count (no error, no stop), never stand still for longer than the attract does by itself
(MAXSTILL, the BIOS's NEOGEO logo: tools/check_coin.py), and do what the scenario asks:
BIOS_USER_MODE 0x10fdaf, BIOS_PLAYER_MOD 0x10fdb6 / 0x10fdb7 (0 none, 1 playing, 2 continue screen, 3 name entry), the
logic step 0x101008, the interrupted PC of each VBlank (P1_TRACE): one outside the game's and the BIOS's waits for
more than MAXSTILL VBlanks is a handler that did not come back.
  check_cases.py [P1BOOT]   (default build/p1/p1boot; tools/p1host.sh builds it; run from the repository)"""
import os, struct, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

MAXSTILL = 474; BOOT = 700; DEMO = int(os.environ.get('DEMO', '32000'))
C1, C2 = ':AUDIO_COIN Coin 1', ':AUDIO_COIN Coin 2'
S1, S2 = ':edge:joy:START 1 Player Start', ':edge:joy:START 2 Players Start'
TEST = ':TEST Service Mode'
BOOT_ARGS = ['build/prog/p68k.bin', 'build/rom/sp-s2.sp1']


def sim(boot, ev, end, dsw):
    """p1boot over the events [(VBlank, name, value)] to VBlank end: per VBlank (mode, p1, p2, step, pc), the error"""
    with tempfile.NamedTemporaryFile('w', suffix='.txt', delete=False) as f:
        f.write(''.join(f'{a} {n} {v}\n' for a, n, v in sorted(ev)))
    p = subprocess.Popen([boot] + BOOT_ARGS + [f.name, str(end), '/dev/stdout'], stdout=subprocess.PIPE,
                         stderr=subprocess.PIPE, env=dict(os.environ, P1_DSW=dsw, P1_ALARM='900'))
    rows = []
    while True:
        h = p.stdout.read(16)
        if len(h) < 16: break
        _, j, _, a7 = struct.unpack('<IIII', h); ram = p.stdout.read(0x10000)
        if len(ram) < 0x10000: break
        s = a7 & 0xffff; pc = int.from_bytes(ram[s + 2:s + 6], 'big') & 0xffffff
        rows.append((j, ram[0xfdaf], ram[0xfdb6], ram[0xfdb7], ram[0x1008] << 8 | ram[0x1009], pc))
    err = p.stderr.read().decode().strip().split('\n')[-1]; p.wait(); os.unlink(f.name)
    return rows, err


def press(at, name):
    return [(at, name, 1), (at + 6, name, 0)]


def checks(rows, end, err):
    bad = []; last = None; since = 0; worst = (0, 0)
    for j, mode, a, b, step, pc in rows:
        if step != last: last = step; since = j
        elif j > BOOT and j - max(since, BOOT) > worst[0]: worst = (j - max(since, BOOT), j)
    if not rows or rows[-1][0] < end: bad.append(f'stopped at VBlank {rows[-1][0] if rows else 0}: {err}')
    if worst[0] > MAXSTILL: bad.append(f'stands still {worst[0]} VBlanks, to {worst[1]}')
    return bad, worst[0]


def first(rows, cond, after=0):
    return next((r[0] for r in rows if r[0] > after and cond(r)), None)


def start_game(dsw, side=0):
    """the coin (with credits) and START of player side+1 after the boot"""
    ev = press(1500, C1 if side == 0 else C2) if dsw == 'ff' else []
    return ev + press(2400, S1 if side == 0 else S2)


def scen_continue(boot, dsw, n_cont):
    """n_cont continues (coin + START or START) at each continue screen, then the countdown left to run out"""
    ev = start_game(dsw); log = []; t = 2400
    for k in range(n_cont + 1):
        rows, err = sim(boot, ev, t + 12000, dsw)
        c = first(rows, lambda r: r[2] == 2, t)
        if c is None:
            return [f'continue {k}: no continue screen by VBlank {t + 12000} (modes {rows[-1][1:4] if rows else None}: {err})'], log, 0
        log.append(f'continue screen at {c}')
        if k == n_cont: break
        ev += (press(c + 30, C1) if dsw == 'ff' else []) + press(c + 70, S1)
        rows, err = sim(boot, ev, c + 600, dsw)
        t = first(rows, lambda r: r[2] == 1, c + 70)   # (the next screen: after the game is back)
        if t is None: return [f'continue {k}: START at {c + 70} did not resume the game'], log, 0
    end = c + 6000
    rows, err = sim(boot, ev, end, dsw)
    bad, still = checks(rows, end, err)
    # each continue taken: back to playing within 300 VBlanks of its START
    starts = [a for a, n, v in ev if n == S1 and v == 1][1:]
    for s in starts:
        r = first(rows, lambda r: r[2] == 1, s)
        if r is None or r > s + 300: bad.append(f'the continue at {s} did not resume the game (first playing VBlank {r})')
        else: log.append(f'continued at {s}: playing from {r}')
    back = first(rows, lambda r: r[2] == 1, starts[-1]) if starts else 2400
    c = first(rows, lambda r: r[2] == 2, back or 2400)
    o = first(rows, lambda r: r[2] != 2, c) if c else None
    if o is None: bad.append('the last countdown did not end')
    else:
        log.append(f'countdown {c}-{o}, then mode {[r for r in rows if r[0] == o][0][1:4]}')
        a = first(rows, lambda r: r[2] == 0 and r[3] == 0, o)
        if a is None: bad.append('no GAME OVER after the countdown')
        else:
            log.append(f'GAME OVER (no player) at {a}, then {rows[-1][1:4]} at {rows[-1][0]}')
            s2 = [r[4] for r in rows if r[0] > a + 600]
            if len(set(s2)) < 100: bad.append('the attract after GAME OVER does not run')
    return bad, log, still


def scen_p2join(boot, dsw):
    ev = start_game(dsw)
    rows, err = sim(boot, ev, 4000, dsw)
    p = first(rows, lambda r: r[2] == 1, 2400)
    if p is None: return [f'P1 did not start: {err}'], [], 0
    j = p + 900
    ev += (press(j, C2) if dsw == 'ff' else []) + press(j + 40, S2)
    end = j + 4000
    rows, err = sim(boot, ev, end, dsw)
    bad, still = checks(rows, end, err)
    q = first(rows, lambda r: r[3] == 1, j)
    log = [f'P1 playing from {p}, P2 START at {j + 40}, P2 playing from {q}']
    if q is not None: bad.append(f'P2 joined at {q} (MAME: not)')
    if any(r[2] != 1 for r in rows if j <= r[0] < j + 1500): bad.append('P1 stopped playing after P2\'s START')
    return bad, log, still


def scen_test(boot, dsw, at):
    """TEST pressed at VBlank at (attract 1600 or in the game): what the BIOS does, run on for 3000 VBlanks"""
    ev = (start_game(dsw) if at > 2400 else []) + press(at, TEST)
    end = at + 3000
    rows, err = sim(boot, ev, end, dsw)
    if not rows or rows[-1][0] < end: return [f'stopped at VBlank {rows[-1][0] if rows else 0}: {err}'], [], 0
    pcs = sorted({r[5] for r in rows if r[0] > at + 30})
    modes = sorted({r[1:4] for r in rows if r[0] > at + 30})
    steps = len({r[4] for r in rows if r[0] > at + 30})
    log = [f'TEST at {at}: after it {len(pcs)} interrupted PCs (from {pcs[0]:06x} to {pcs[-1]:06x}), modes {modes[:6]}, '
           f'{steps} logic steps']
    return [], log, 0


def scen_demo(boot, dsw):
    rows, err = sim(boot, [], DEMO, dsw)
    bad, still = checks(rows, DEMO, err)
    # the attract's cycle: the VBlanks where the step counter is reset to its lowest (the eye-catcher), and the RAM
    # state at the same place of two cycles is left to the MAME comparison (tools/p1_cases.sh)
    resets = [rows[i][0] for i in range(1, len(rows)) if rows[i][4] < rows[i - 1][4]]
    modes = sorted({r[1:4] for r in rows})
    return bad, [f'{len(rows)} VBlanks, {len(resets)} step-counter resets, modes {modes}', f'resets at {resets[:40]}'], still


def run(job):
    kind, dsw = job[0], job[1]
    boot = BOOT_P1
    if kind == 'continue': r = scen_continue(boot, dsw, 3)
    elif kind == 'countdown': r = scen_continue(boot, dsw, 0)
    elif kind == 'p2join': r = scen_p2join(boot, dsw)
    elif kind == 'test': r = scen_test(boot, dsw, job[2])
    else: r = scen_demo(boot, dsw)
    return job, r


BOOT_P1 = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else 'build/p1/p1boot')


def main():
    jobs = [(k, d) for k in ('continue', 'countdown', 'p2join', 'demo') for d in ('ff', 'bf')]
    jobs += [('test', d, t) for d in ('ff', 'bf') for t in (1600, 4000)]
    fails = 0
    with ThreadPoolExecutor(int(os.environ.get('JOBS', '3'))) as ex:
        for job, (bad, log, still) in ex.map(run, jobs):
            print(f'{job[0]} DSW {job[1]}{" at " + str(job[2]) if len(job) > 2 else ""}: '
                  f'{"FAIL: " + "; ".join(bad) if bad else "ok"} (longest stand {still})', flush=True)
            for l in log: print('   ', l)
            fails += bool(bad)
    print(f'check_cases: {len(jobs)} runs, {fails} failed')
    sys.exit(1 if fails else 0)


main()
