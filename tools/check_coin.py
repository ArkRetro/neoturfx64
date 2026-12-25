#!/usr/bin/env python3
"""Coins and START in the code without time (docs/P1_SIN_MAQUINA.md, "Monedas"): tools/recomp/p1boot.c from power-on, a
coin (slot 1, slot 2, service, both slots) at many VBlanks and the slot's START after it, then START's own moment moved; with DSW 0xff (credits) and 0xbf (Free Play, the cartridge's: the
BIOS takes the coin by the same way).
The BIOS leaves the game's IRQ1 for good at a coin (native_rt.h nat_p1_handler_r): when the runtime went back to the old
wait the game stood still for ever. Each run must
  - never stand still for longer than the attract does by itself: the step counter 0x101008 stops during the BIOS's
    NEOGEO logo, 474 interrupts in the MAME capture chain_attract (4958-5432, 9795-10269),
  - be in the game's title or game after the coin and in the game after START: BIOS_USER_MODE 0x10fdaf 2 and the
    player's BIOS_PLAYER_MOD 0x10fdb6 / 0x10fdb7 1.
  check_coin.py [--quick] [P1BOOT]   (default build/p1/p1boot; run from the repository; tools/check_coin.sh builds it)"""
import os, struct, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

MAXSTILL = 474; BOOT = 700
C1, C2, SV = ':AUDIO_COIN Coin 1', ':AUDIO_COIN Coin 2', ':AUDIO_COIN Service 1'
S1, S2 = ':edge:joy:START 1 Player Start', ':edge:joy:START 2 Players Start'
KINDS = {'P1': ([C1], S1, 0), 'P2': ([C2], S2, 1), 'service': ([SV], S1, 0), 'both': ([C1, C2], S2, 1), '2 coins': ([C1, 'again'], S1, 0)}

def run(job):
    boot, kind, coin, start, end, dsw = job
    names, st, pl = KINDS[kind]; ev = []
    for k, n in enumerate(names):
        at = coin
        if n == 'again': n, at = names[0], coin + 40
        ev += [(at, n, 1), (at + 6, n, 0)]
    ev += [(start, st, 1), (start + 6, st, 0)]; ev.sort()
    with tempfile.NamedTemporaryFile('w', suffix='.txt', delete=False) as f:
        f.write(''.join(f'{a} {n} {v}\n' for a, n, v in ev))
    p = subprocess.Popen([boot, 'build/prog/p68k.bin', 'build/rom/sp-s2.sp1', f.name, str(end), '/dev/stdout'],
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=dict(os.environ, P1_DSW=dsw, P1_ALARM='300'))
    last = None; since = 0; worst = (0, 0); n = 0; ram = None; mod = None
    while True:
        h = p.stdout.read(16)
        if len(h) < 16: break
        j = struct.unpack('<IIII', h)[1]; ram = p.stdout.read(0x10000)
        if len(ram) < 0x10000: break
        n = j; s = ram[0x1008:0x100a]
        if s != last: last = s; since = j
        elif j > BOOT and j - max(since, BOOT) > worst[0]: worst = (j - max(since, BOOT), j)
        if mod is None and ram[0xfdaf] == 2 and ram[0xfdb6 + pl] == 1: mod = j
    err = p.stderr.read().decode().strip().split('\n')[-1]; p.wait(); os.unlink(f.name)
    bad = []
    if n < end: bad.append(f'stopped at VBlank {n}: {err}')
    if worst[0] > MAXSTILL: bad.append(f'stands still {worst[0]} VBlanks, to {worst[1]}')
    if mod is None or mod < start: bad.append(f'START did not start the game (mode {ram[0xfdaf]}, players {ram[0xfdb6]} {ram[0xfdb7]}, first {mod})')
    return kind, coin, start, dsw, worst[0], bad

def main():
    a = [x for x in sys.argv[1:] if x != '--quick']; quick = '--quick' in sys.argv
    boot = os.path.abspath(a[0] if a else 'build/p1/p1boot'); jobs = []
    for q, kind in enumerate(KINDS):
        for t in range(845 + 31 * q, 6500, 2000 if quick else 397): jobs += [(boot, kind, t, t + 200, t + 700, d) for d in ('ff', 'bf')]
    if not quick:
        for kind in ('P1', 'P2'):
            for d in range(60, 1500, 97): jobs += [(boot, kind, 1331, 1331 + d, 1331 + d + 500, w) for w in ('ff', 'bf')]
    fails = 0; still = 0
    with ThreadPoolExecutor(int(os.environ.get('JOBS', '3'))) as ex:
        for kind, coin, start, dsw, w, bad in ex.map(run, jobs):
            still = max(still, w)
            if bad: fails += 1; print(f'DSW {dsw}, {kind}: coin {coin}, START {start}: ' + '; '.join(bad))
    print(f'check_coin: {len(jobs)} runs, {fails} failed; longest stand {still} VBlanks')
    sys.exit(1 if fails else 0)
main()
