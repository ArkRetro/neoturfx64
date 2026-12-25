#!/usr/bin/env python3
"""Pack a Z80 trace window (tools/mame/run_trace_z80.sh, checked by
tools/test_z80_recomp.py, which also writes events.txt) for the N64 replay
(src/z80/test/z80_cost.c): replay.bin, big-endian:
  'Z80R', start state, end state (13 x u16 regs + R I IM IFF1 IFF2 HALT),
  n_reads, n_events, n_writes (u32), start view (64 KB), end view (64 KB),
  reads (u16 port, u8 data, u8 0), events (u32 cycle, u32 kind 1=NMI 2=IRQ 3=end of the window).
ROM-derived (views): build/ only.
    z80_replay_pack.py TRACE_DIR OUT"""
import struct, sys
from pathlib import Path
d = Path(sys.argv[1])
NAMES = ['PC','SP','AF','BC','DE','HL','IX','IY','AF2','BC2','DE2','HL2','WZ','R','I','IM','IFF1','IFF2','HALT']
def state(p):
    v = dict((k, int(x, 16)) for k, x in (l.split() for l in open(p)))
    return struct.pack('>13H6B', *[v[n] for n in NAMES])
reads, nw = [], 0
for l in open(d / 'z80io.log'):
    f = l.split()
    if f[0] == 'R': reads.append(struct.pack('>HBB', int(f[1], 16), int(f[2], 16), 0))
    else: nw += 1
ev = [struct.pack('>II', int(c), {'N': 1, 'I': 2, 'E': 3}[k]) for k, c in (l.split() for l in open(d / 'events.txt'))]
out = (b'Z80R' + state(d / 'z80snap.txt') + state(d / 'z80snap_end.txt') +
       struct.pack('>III', len(reads), len(ev), nw) + (d / 'z80mem.bin').read_bytes() +
       (d / 'z80mem_end.bin').read_bytes() + b''.join(reads) + b''.join(ev))
Path(sys.argv[2]).parent.mkdir(parents=True, exist_ok=True)
Path(sys.argv[2]).write_bytes(out)
print(f'{sys.argv[2]}: {len(reads)} reads, {len(ev)} events, {nw} writes')
