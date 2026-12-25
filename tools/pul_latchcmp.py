#!/usr/bin/env python3
"""tools/pul_latchcmp.py CAPTURE F0 F1 LOG...: the sound commands of a replay cartridge (make KOF_LATCH_LOG=F0:F1, its
"KOF LATCHC f= c= v=" lines in the ares logs LOG...) against MAME's writes of 0x320000 in the capture's debug.log.xz
(its "IOW pc= a=320000 d= c=" lines). PASS when they are the same commands in the same order with the same 68000
time between each one and the next: the cartridge's cycles (since power-on) and MAME's totalcycles (since the last
reset, "RESET" lines) differ by one constant per writing instruction over the whole window (MAME's totalcycles at
a write is the instruction's own point, not the access's cycle: chain_play_s1's boot writes from the BIOS's 0xc1129a
and the game's 0x122c are 4 apart, with the host's tools/check_native.sh EQUAL BY FRAME there; chain_game_s2's are all
from 0x122c). Otherwise the first one that differs.

A sound command is written where the game's main loop is when it gets there, so a 68000 a few cycles off MAME
(chain_ending's replay without the capture's power-on date: docs/BANCO_PULSTAR.md) shows here first, frames before
its RAM does.

The window's first command is found in MAME's as the one where the cartridge's first values and times between
commands (up to 8 of them) start; one place only, else FAIL. MAME's interrupts are not frames (none while the BIOS
masks them), so the frames reported are the cartridge's."""
import lzma, re, sys
from pathlib import Path

cap, f0, f1 = Path(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3])
port = {}
for lg in sys.argv[4:]:
    for line in open(lg, errors='replace'):
        m = re.search(r'KOF LATCHC f=(\d+) c=(\d+) v=([0-9a-f]+)', line)
        if m and f0 <= int(m[1]) <= f1: port[int(m[2])] = (int(m[1]), int(m[3], 16))
port = sorted((c, f, v) for c, (f, v) in port.items())
mame, seg = [], 0          # (cycle, reset segment, value)
with lzma.open(cap / 'debug.log.xz', 'rt', errors='replace') as fh:
    for line in fh:
        if line.startswith('RESET'): seg += 1
        elif line.startswith('IOW') and ' a=320000 ' in line:
            m = re.search(r' d=([0-9A-F]+) c=(\d+)', line)
            mame.append((int(m[2]), seg, int(m[1], 16), line.split()[1]))
print(f'{cap.name} frames {f0}-{f1}: {len(port)} commands in the cartridge, {len(mame)} in the whole capture')
if len(port) < 2:
    print('LATCH FAIL: fewer than 2 commands in the window'); sys.exit(1)
w = min(8, len(port) - 1)
def fits(j, n):
    if j + n >= len(mame): return False
    for k in range(n + 1):
        if mame[j + k][2] != port[k][2] or mame[j + k][1] != mame[j][1]: return False
        if k and mame[j + k][3] == mame[j][3] and mame[j + k][0] - mame[j][0] != port[k][0] - port[0][0]: return False
    return True
starts = [j for j in range(len(mame)) if fits(j, w)]
if len(starts) != 1:
    print(f'LATCH FAIL: the window\'s first {w + 1} commands (frame {port[0][1]} on) are at {len(starts)} places of MAME\'s')
    sys.exit(1)
j = starts[0]; offs = {}
for k, p in enumerate(port):
    if j + k >= len(mame) or mame[j + k][1] != mame[j][1]:
        print(f'LATCH FAIL: command {k} (frame {p[1]}) past MAME\'s capture or across a reset'); sys.exit(1)
    m = mame[j + k]; off = offs.setdefault(m[3], p[0] - m[0])
    if p[2] != m[2] or p[0] - m[0] != off:
        print(f'LATCH FAIL: command {k} differs: cartridge frame {p[1]} cycle {p[0]} value {p[2]:02x}; MAME cycle '
              f'{m[0]} (+{off} = {m[0] + off}, {m[3]}) value {m[2]:02x}')
        sys.exit(1)
print(f'LATCH EQUAL: {len(port)} commands of frames {port[0][1]}-{port[-1][1]}, same values and times (MAME + {", ".join(f"{o} at {q}" for q, o in offs.items())})')
