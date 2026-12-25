#!/usr/bin/env python3
"""Writes the fixed input script for the Kyo vs Iori capture (SPEC fase 3,
docs/TEST_RESULTS.md): two credits, 1P start and 2P start on the title
screen, Advanced mode for both, 1P picks Kyo (the cursor starts on him) and
two more, 2P walks its cursor from Yuri (top right) to Iori (bottom left) and
picks him and two more, both keep the default order (Kyo and Iori first), then
a fixed cycle of moves and buttons for each player until frame 4600. Round 1
is Kyo vs Iori and ends in a K.O. near frame 3700.

This is a test stimulus chosen for the capture, not game logic. The frame
numbers count frame_done from power-on as tools/mame/capture_chain.lua does
(its reload guard keeps the count across the watchdog reset at frame ~290),
and they hold only for the power-on date of tools/mame/fixtime.c
(KOF_EPOCH=1796539434, 2026-12-06 06:43:54 UTC): the calendar changes the
boot and attract timing. Lines: frame port field value."""
import sys
J1, J2 = ':edge:joy:JOY1', ':edge:joy:JOY2'
ST, CO = ':edge:joy:START', ':AUDIO_COIN'
END = 4600
ev = []
def press(f, port, field, n=4):
    ev.append((f, port, field, 1)); ev.append((f + n, port, field, 0))

press(900, CO, 'Coin 1', 15); press(940, CO, 'Coin 2', 15)
press(1000, ST, '1 Player Start', 6); press(1020, ST, '2 Players Start', 6)
# 1P: skip How to play, Advanced, Kyo, Right+A twice more (third A confirms)
for f, b in ((1100, 'A'), (1140, 'A'), (1180, 'A'), (1200, 'Right'), (1220, 'A'),
             (1240, 'Right'), (1260, 'A'), (1280, 'A')):
    press(f, J1, 'P1 ' + b)
# 2P: Advanced; the cursor appears on Yuri (row 1, column 9) at ~1180
press(1150, J2, 'P2 A')
f = 1190
for _ in range(8): press(f, J2, 'P2 Left'); f += 12     # to column 1
for _ in range(3): press(f, J2, 'P2 Down'); f += 12     # to row 4: Iori
for b in ('A', 'Right', 'A', 'Right', 'A'):
    press(f, J2, 'P2 ' + b); f += 20
# order select: keep the order of the picks
for f in (1560, 1590, 1620):
    press(f, J1, 'P1 A'); press(f + 5, J2, 'P2 A')
c1 = [('Right', 30), ('A', 6), ('B', 6), ('Left', 20), ('C', 6), ('Down', 12), ('D', 6),
      ('Up', 8), ('Right', 40), ('A', 6)]
c2 = [('Left', 24), ('B', 6), ('Down', 16), ('C', 6), ('Right', 10), ('A', 6), ('Up', 8),
      ('D', 6), ('Left', 36), ('C', 6), ('Down', 20)]
# --specials (capture chain_kyo_iori_sp): each cycle starts with a quarter
# circle forward + A toward the other side (Kyo's 108 Shiki Yami Barai and
# Iori's Yami Barai, both projectiles) and a wait for it to travel
SPECIALS = '--specials' in sys.argv
def qcf(f, port, pre, fwd):
    press(f, port, pre + 'Down', 8); press(f + 4, port, pre + fwd, 10)
    press(f + 10, port, pre + 'A', 6)
    return f + 60
for port, pre, cyc, f, fwd in ((J1, 'P1 ', c1, 1900, 'Right'), (J2, 'P2 ', c2, 1905, 'Left')):
    while f < END:
        if SPECIALS:
            f = qcf(f, port, pre, fwd)
        for field, n in cyc:
            press(f, port, pre + field, n); f += n + 6
ev.sort()
with open([a for a in sys.argv[1:] if not a.startswith('--')][0], 'w') as out:
    for e in ev: out.write('%d %s %s %d\n' % e)
