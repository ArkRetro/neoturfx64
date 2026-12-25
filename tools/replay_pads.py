#!/usr/bin/env python3
"""The KOF PAD lines of a playtest's ares log (src/kof_main.c read_pads: each change of the Neo Geo inputs, at the
neo_hw frame read_pads runs in) as the C table of make KOF_REPLAY=log: kof98-native.z64 then takes those inputs at the
same frames instead of the pad's, so the run plays the same content whatever the host's timing. After the last line
the inputs go back to none (a log cut at KOF_PAD_LOG_MAX ends there).
A MAME capture's inputs.txt (the KOF_INPUTS format of tools/mame/capture_chain*.lua, e.g. build/cap/chain_vsall) in
place of the log: kof98-native-check takes its line of frame F from the power-on cycle (F - 1) * 202752
(tools/build_native_check_romfs.py inputs.bin, applied at the first port read from that cycle). read_pads runs in the
frame_end of frame k (src/native/nhw.c frames_end, before NEO.frame_no++), so its inputs hold from the cycle
(k + 1) * 202752: F's entry is frame F - 2, and every port read sees what it sees in the check. F = 1 (cycle 0) goes
to frame 0, from the cycle 202752, which changes nothing if the capture reads no port in its first frame (in
chain_vsall the first read, of 0x300001, is at cycle 7 736 262). The last state stays after the capture's end.
REPLAY_DSW: the run's DIP switches (a playtest's KOF DSW line, else 0xff; a capture's reads of 0x300001).
Usage: replay_pads.py ARES_LOG|INPUTS_TXT OUT_H (OUT_H is rewritten only if it changes)"""
import os, re, sys
from pathlib import Path
JOY = ['Up', 'Down', 'Left', 'Right', 'A', 'B', 'C', 'D']
def capture_rows(text):
    """inputs.txt: the field and bit as build_native_check_romfs.py's inputs.bin; the state after each frame's lines"""
    state, at = 0, {}
    for line in text.split('\n'):
        if not line.strip(): continue
        fr, val = int(line.split()[0]), int(line.split()[-1] == '1')
        fld = None
        if 'Coin 1 ' in line: fld = (3, 0)
        elif 'Coin 2 ' in line: fld = (3, 1)
        elif '1 Player Start' in line: fld = (2, 0)
        elif '2 Players Start' in line: fld = (2, 1)
        else:
            for pl in range(2):
                for b in range(8):
                    if f':JOY{pl + 1} P{pl + 1} {JOY[b]} ' in line: fld = (pl, b)
        assert fld, f'input not handled: {line}'
        bit = {0: 0, 1: 8, 2: 16, 3: 20}[fld[0]] + fld[1]
        state = state & ~(1 << bit) | val << bit
        at[max(fr - 2, 0)] = state
    return sorted(at.items())
rows = []
src = Path(sys.argv[1]).read_text(errors='replace')
if re.match(r'\d+ :', src): rows = capture_rows(src)
for m in re.finditer(r'KOF PAD frame=(\d+) p1=([0-9a-f]+) p2=([0-9a-f]+) start=([0-9a-f]+) coin=([0-9a-f]+)',
                     src if not rows else ''):
    f, p1, p2, st, co = int(m[1]), int(m[2], 16), int(m[3], 16), int(m[4], 16), int(m[5], 16)
    rows.append((f, p1 | p2 << 8 | st << 16 | co << 20))
if not rows: sys.exit(f'{sys.argv[1]}: no KOF PAD lines nor capture inputs')
if rows[-1][1] and not re.match(r'\d+ :', src): rows.append((rows[-1][0] + 1, 0))
# the DIP switches of the run (src/kof_main.c dsw_port): a playtest's KOF DSW line (0xff in the logs from before it,
# when the cartridges all had MAME's default); a capture's reads of 0x300001 in its debug.log (one value)
if re.match(r'\d+ :', src):
    log = Path(sys.argv[1]).parent / 'debug.log'
    run = Path(sys.argv[1]).parent / 'run.sh'
    rd = re.search(r'KOF_DSW=([0-9a-fA-F]{2})\b', run.read_text()) if run.exists() else None
    # a compressed capture (tools/cap_compact.py: debug.log.xz, the plain one sparse or gone): the DIP switches its
    # run.sh set in MAME (capture_chain's KOF_DSW, written to its cfg) instead of reading 2 GB of log at every make
    if rd and (not log.exists() or log.stat().st_blocks * 512 < log.stat().st_size // 2): log = None
    elif not log.exists(): sys.exit(f'{log}: missing, so the capture\'s DIP switches are unknown')
if re.match(r'\d+ :', src) and log is None:
    dsw = int(rd[1], 16)
elif re.match(r'\d+ :', src):
    dsw = set()
    with log.open(errors='replace') as f:
        for line in f:
            if line.startswith('IOR'):
                m = re.match(r'IOR pc=\w+ a=(\w+) d=(\w+)', line)
                if m and (m[1] == '300001' or (m[1] == '300000' and len(m[2]) > 2)): dsw.add(int(m[2], 16) & 0xff)
    if len(dsw) > 1: sys.exit(f'{log}: DIP switches read with more than one value: {sorted(dsw)}')
    dsw = dsw.pop() if dsw else 0xff
else:
    m = re.search(r'KOF DSW ([0-9a-f]{2})', src)
    dsw = int(m[1], 16) if m else 0xff
packed, pf, pv = [], 0, 0
for f, v in rows:
    assert v < 1 << 24 and f >= pf
    while f - pf > 255: pf += 255; packed.append(255 | pv << 8)
    packed.append((f - pf) | v << 8); pf, pv = f, v
out = (f'/* tools/replay_pads.py {Path(sys.argv[1]).name}: {len(rows)} changes, frames {rows[0][0]}-{rows[-1][0]}, DIP switches 0x{dsw:02x} */\n'
       f'#define REPLAY_DSW 0x{dsw:02x}\n'
       '/* each entry: the frames since the last one (low 8 bits; a longer gap as entries of the same value) and the\n'
       ' * inputs from that frame on (the high 24 bits): 4 bytes an entry, so the long captures (maxload) leave the\n'
       ' * sprite cache its memory */\n'
       + (f'#define REPLAY_PADS_ROM 1\n#define REPLAY_PADS_N {len(packed)}\n/* (the entries in rom:/replay.bin, big-endian: REPLAY_BIN) */\n'
          if os.environ.get('REPLAY_BIN') else
          'static const uint32_t replay_pads[] = {\n' + ''.join(f'    0x{e:08x}u,\n' for e in packed) + '};\n'))
# REPLAY_BIN=FILE (make KOF_REPLAY_ROM=1, a whole game's table, more than the RAM can spare): the entries in FILE, which
# goes in the cartridge's romfs, read with io_read (src/kof_main.c replay_entry)
if os.environ.get('REPLAY_BIN'):
    b = Path(os.environ['REPLAY_BIN']); data = b''.join(e.to_bytes(4, 'big') for e in packed)
    if not b.exists() or b.read_bytes() != data: b.write_bytes(data)
o = Path(sys.argv[2])
if not o.exists() or o.read_text() != out: o.write_text(out)
print(f'{o}: {len(rows)} changes, frames {rows[0][0]}-{rows[-1][0]}, DIP switches 0x{dsw:02x}')
