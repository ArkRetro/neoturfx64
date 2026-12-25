#!/usr/bin/env python3
"""Checks snd_abort_start against MAME 0.264: every start cycle snd_loop
wrote (SND_LOOP_ABORTS) must be the cycle MAME's Z80 trace gives the start of
an instruction that writes soundlatch2 (out ($0C)) or the YM2610's register
0x27 (a write to port 5 after 0x27 went to port 4), and every such
instruction of the run must be in the list, in order.

  abort_start_check.py TRACE_DIR ABORTS_FILE

TRACE_DIR is a tools/mame/run_trace_z80.sh window: z80trace.log (a register
line with the total cycle before each instruction line; snd_loop counts its
cycles from the window's first one) and z80io.log (the port and value of each
output instruction, in order)."""
import re, sys
from pathlib import Path

trace = Path(sys.argv[1]) / 'z80trace.log'
got = [int(l) for l in open(sys.argv[2]) if l.strip()]
# the window's I/O writes in order (z80io.log "W port value ..."): one per
# output instruction of the trace, giving its port and value
writes = [(int(f[1], 16), int(f[2], 16)) for f in (l.split() for l in open(Path(sys.argv[1]) / 'z80io.log'))
          if f[0] == 'W']
OUT = re.compile(r'^[0-9A-F]{4}: (out|outi|outd|otir|otdr)\b')
want, t0, cyc, addr, w = [], None, None, None, 0
for line in open(trace):
    if len(line) > 5 and line[4] == ':':
        if OUT.match(line) and cyc is not None:
            port, v = writes[w]; w += 1
            port &= 0xff
            if port == 0x0c:
                want.append(cyc - t0)
            elif port & 0xfc == 0x04:
                if port & 3 == 0: addr = v
                elif port & 3 == 2: addr = 0x100 | v
                elif addr == 0x27: want.append(cyc - t0)
        continue
    f = line.split()
    if len(f) >= 19:
        cyc = int(f[-1])
        if t0 is None: t0 = cyc
assert w == len(writes), (w, len(writes))
n = min(len(got), len(want))
bad = [i for i in range(n) if got[i] != want[i]]
print(f'{trace.parent}: {len(got)} aborts from snd_cpu, {len(want)} aborting instructions in MAME\'s trace, '
      f'{len(bad)} start cycles differ')
for i in bad[:10]:
    print(f'  abort {i}: snd_abort_start {got[i]}, MAME {want[i]}')
sys.exit(0 if not bad and len(got) == len(want) else 1)
