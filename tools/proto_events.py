#!/usr/bin/env python3
"""Sound protocol events of a hwchain run with the live Z80 (tools/recomp/
hwchain.c with HWCHAIN_REPLY_LOG, HWCHAIN_Z80_IOPRINT, HWCHAIN_Z80_INTS):
for every NMI the Z80 takes, the latch write before it (68000 cycle), the
byte it reads, and the replies (out ($0C)) and NMI enable / disable writes
(ports 08 / 18) after it, in Z80 cycles from the NMI.
  proto_events.py RUN.err"""
import re, sys
ev = []
for line in open(sys.argv[1]):
    if line.startswith('LATCH '):
        _, c, v = line.split(); ev.append((int(c), 0, 'L', int(v, 16)))
    elif line.startswith('Z80 INT N at '):
        z = int(line.split()[-1]); ev.append((3 * z, 1, 'N', z))
    elif line.startswith('Z80 IO '):
        m = re.match(r'Z80 IO ([RW]) ([0-9A-F]{4}) ([0-9A-F]{2}) at (\d+)', line)
        rw, port, v, z = m.group(1), int(m.group(2), 16), int(m.group(3), 16), int(m.group(4))
        lo = port & 0xff
        if (rw, lo) in (('R', 0), ('W', 0x0c), ('W', 0x08), ('W', 0x18)):
            ev.append((3 * z, 1, rw + '%02X' % lo, (z, v)))
    elif line.startswith('REPLYREAD '):
        p = line.split(); ev.append((int(p[1]), 2, 'Q', int(p[5], 16)))
ev.sort(key=lambda e: (e[0], e[1]))
cur = None; last_latch = None
for t, _, k, v in ev:
    if k == 'L': last_latch = (t, v); continue
    if k == 'N':
        if cur: print(cur)
        cur = {'latch68k': last_latch, 'nmi_z': v, 'nmi68k': t, 'lat_to_nmi68k': t - last_latch[0] if last_latch else None, 'ev': []}
        continue
    if k == 'Q': continue
    z, val = v
    if cur is None: print('before any NMI', k, z, '%02X' % val); continue
    cur['ev'].append((k, '%02X' % val, z - cur['nmi_z']))
if cur: print(cur)
