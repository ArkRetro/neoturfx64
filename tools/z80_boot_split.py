#!/usr/bin/env python3
"""Split the PCs of a power-on Z80 trace (tools/mame/run_trace_z80.sh with
FRAME -1) by the ROM mapped at 0x0000-0x7fff when each ran: the BIOS sound
ROM (sm1) or the cart's m1. Same rule as the bench (tools/z80bench/z80_bench.c):

- power-on and every machine reset map sm1 (the system latch is cleared);
- an "S v nio ... pc" line of z80sys.log (a 68000 write to latch bit 5)
  takes effect before the first instruction at PC pc once nio I/O accesses
  of the Z80 have been made (MAME logs the Z80's PC at the write; the write
  lands while the Z80 loops in RAM, where the ROM is not read);
- a reset is where the trace's total cycle count goes back to 0, and
  z80sys.log must have a RESET line at that I/O count.

    z80_boot_split.py TRACE_DIR SM1_PCS M1_PCS
writes one "XXXX:" line per PC (the format tools/recompz80.py reads).
"""
import re, sys
from pathlib import Path

IO = re.compile(r'^[0-9A-F]{4}: (in|out|ini|ind|outi|outd|otir|otdr|inir|indr)\b')


def main():
    d = Path(sys.argv[1])
    ev = []
    for l in open(d / 'z80sys.log'):
        f = l.split()
        if f[0] == 'S':
            ev.append(('S', int(f[1]), int(f[2]), int(f[5], 16)))
        else:
            ev.append(('RESET', 0, int(f[1]), None))
    nio_log = sum(1 for _ in open(d / 'z80io.log'))
    pcs = {True: set(), False: set()}
    bios = True; nio = 0; ei = 0; prev_total = None; total = None; resets = 0
    for l in open(d / 'z80trace.log'):
        if len(l) > 5 and l[4] == ':':
            pc = int(l[:4], 16)
            if prev_total is not None and total < prev_total:	# machine reset before this instruction
                assert ei < len(ev) and ev[ei][0] == 'RESET' and ev[ei][2] == nio, (ev[ei:ei + 1], nio)
                ei += 1; bios = True; resets += 1
            while ei < len(ev) and ev[ei][0] == 'S' and nio >= ev[ei][2] and pc == ev[ei][3]:
                bios = ev[ei][1] == 0; ei += 1
            if pc < 0x8000:
                pcs[bios].add(pc)
            if IO.match(l):
                nio += 1
            prev_total = total
        else:
            f = l.split()
            if len(f) == 20:
                total = int(f[19])
    assert ei == len(ev), f'{len(ev) - ei} system latch events not placed'
    assert nio == nio_log, (nio, nio_log)
    for b, path in ((True, sys.argv[2]), (False, sys.argv[3])):
        Path(path).write_text(''.join(f'{p:04X}:\n' for p in sorted(pcs[b])))
    print(f'{d}: sm1 PCs {len(pcs[True])}, m1 PCs {len(pcs[False])}, resets {resets}, I/O {nio}')


if __name__ == '__main__':
    main()
