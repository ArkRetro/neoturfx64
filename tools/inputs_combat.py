#!/usr/bin/env python3
"""Writes the fixed input script used for the combat coverage trace
(tools/mame/trace_pcs.lua KOF_INPUTS): coin and 1P start, then A presses
through team/character/order selection, then a fixed cycle of moves and
buttons for player 1. This is a test stimulus chosen for the capture, not
game logic. Lines: frame port field value."""
import sys
J1, ST, CO = ':edge:joy:JOY1', ':edge:joy:START', ':AUDIO_COIN'
ev = []
def press(f, port, field, n=4):
    ev.append((f, port, field, 1)); ev.append((f + n, port, field, 0))
press(900, CO, 'Coin 1', 15)   # earlier coins are lost while the game boots
press(1000, ST, '1 Player Start', 6)
for f in range(1150, 2600, 40):          # menus: confirm with A
    press(f, J1, 'P1 A')
cycle = [('P1 Right', 30), ('P1 A', 6), ('P1 B', 6), ('P1 Left', 20), ('P1 C', 6),
         ('P1 Down', 12), ('P1 D', 6), ('P1 Up', 8), ('P1 Right', 40), ('P1 A', 6)]
f = 2600
while f < 9000:
    for field, n in cycle:
        press(f, J1, field, n); f += n + 6
ev.sort()
with open(sys.argv[1], 'w') as out:
    for e in ev: out.write('%d %s %s %d\n' % e)
