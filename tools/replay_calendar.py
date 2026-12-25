#!/usr/bin/env python3
"""tools/replay_calendar.py REPLAY OUT: the power-on date of a replay build (make KOF_REPLAY=...), into OUT
(the romfs's calendar.bin, read by src/kof_main.c: u16 year, then month, day, day of week (1 = Sunday), hour,
minute, second; tools/build_native_check_romfs.py writes the same for the check ROMs).

MAME takes the uPD4990A's date from the host clock when the machine starts; the captures fix it (tools/mame/fixtime.c,
KOF_EPOCH in their run.sh) and the host checks use the same (tools/check_native.sh calendar). Without calendar.bin
the N64 starts the calendar at 2000-01-01 (nhw.c nhw_init), the BIOS reads another date at boot (frame 276 of a
replay from power-on), takes other paths, and the 68000's cycles drift from MAME's: in chain_ending's replay that
moved a sound command by two frames at 35449 and the RAM split at 36867 (docs/BANCO_PULSTAR.md).

The date comes from the replay's capture: calendar.txt, else KOF_EPOCH of run.sh, in REPLAY's directory. KOF_EPOCH in
the environment (seconds, UTC) takes precedence. With none (a playtest's ares.log), OUT is removed and the build says
so: its date is the N64's default, as the release's."""
import datetime, os, re, struct, sys
from pathlib import Path

rep, out = Path(sys.argv[1]), Path(sys.argv[2])
d = rep.resolve().parent
date = None
ep = os.environ.get('KOF_EPOCH', '')
if ep:
    src = f'KOF_EPOCH={ep}'
elif (d / 'calendar.txt').exists():
    date = tuple(int(x) for x in (d / 'calendar.txt').read_text().split())
    src = str(d / 'calendar.txt')
elif (d / 'run.sh').exists() and (m := re.search(r'KOF_EPOCH=(\d+)', (d / 'run.sh').read_text())):
    ep = m[1]; src = f'{d / "run.sh"} KOF_EPOCH={ep}'
if ep:
    t = datetime.datetime.fromtimestamp(int(ep), datetime.timezone.utc)
    date = (t.year, t.month, t.day, (t.weekday() + 1) % 7 + 1, t.hour, t.minute, t.second)
if date is None:
    if out.exists(): out.unlink()
    print(f'{out}: none (no calendar.txt or KOF_EPOCH beside {rep}): the default date', file=sys.stderr)
    sys.exit(0)
assert len(date) == 7, date
data = struct.pack('>HBBBBBB', *date)
if not out.exists() or out.read_bytes() != data: out.write_bytes(data)
y, mo, dd, dw, h, mi, se = date
print(f'{out}: {y}-{mo:02d}-{dd:02d} dow {dw} {h:02d}:{mi:02d}:{se:02d} ({src})', file=sys.stderr)
