#!/usr/bin/env python3
"""Writes the input script of the second play capture (tr_play2): two credits,
1P and 2P start on the title screen, Advanced mode for both; 1P walks its
cursor from Kyo three columns right and picks that character and the next two,
2P walks its cursor from Yuri down one row and picks that character and the
next two (the cursor moves on by itself after a pick: lane B's playtest got
Kyo, Benimaru and Daimon with A alone), both keep the default order, then a
fixed cycle of moves and buttons for each player until END (rounds 1 and 2).

This is a test stimulus chosen for the capture, not game logic. Frame
numbers as tools/inputs_kyo_iori.py (frame_done from power-on, the power-on
date of tools/mame/fixtime.c, KOF_EPOCH=1796539434). Lines: frame port field
value."""
import sys
J1, J2 = ':edge:joy:JOY1', ':edge:joy:JOY2'
ST, CO = ':edge:joy:START', ':AUDIO_COIN'
END = int(sys.argv[2]) if len(sys.argv) > 2 else 9000
ev = []
def press(f, port, field, n=4):
    ev.append((f, port, field, 1)); ev.append((f + n, port, field, 0))

press(900, CO, 'Coin 1', 15); press(940, CO, 'Coin 2', 15)
press(1000, ST, '1 Player Start', 6); press(1020, ST, '2 Players Start', 6)
# 1P: skip How to play, Advanced; the cursor on Kyo: three columns right, three picks
for f, b in ((1100, 'A'), (1180, 'A'), (1230, 'Right'), (1250, 'Right'), (1270, 'Right'),
             (1300, 'A'), (1340, 'A'), (1380, 'A')):
    press(f, J1, 'P1 ' + b)
# 2P: Advanced; the cursor appears on Yuri at ~1180: one row down, three picks
f = 1150
for b in ('A', 'Down', 'A', 'A', 'A'):
    press(f, J2, 'P2 ' + b); f += 40
# order select: keep the order of the picks
for f in (1560, 1590, 1620):
    press(f, J1, 'P1 A'); press(f + 5, J2, 'P2 A')
c1 = [('Right', 30), ('A', 6), ('B', 6), ('Left', 20), ('C', 6), ('Down', 12), ('D', 6),
      ('Up', 8), ('Right', 40), ('A', 6)]
c2 = [('Left', 24), ('B', 6), ('Down', 16), ('C', 6), ('Right', 10), ('A', 6), ('Up', 8),
      ('D', 6), ('Left', 36), ('C', 6), ('Down', 20)]
for port, pre, cyc, f in ((J1, 'P1 ', c1, 1900), (J2, 'P2 ', c2, 1905)):
    while f < END:
        for field, n in cyc:
            press(f, port, pre + field, n); f += n + 6
ev.sort()
with open(sys.argv[1], 'w') as out:
    for e in ev: out.write('%d %s %s %d\n' % e)
