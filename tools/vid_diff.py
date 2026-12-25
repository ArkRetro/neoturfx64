#!/usr/bin/env python3
"""The KOF VIDDUMP lines of kof98-native-check (the video state at the first interrupt whose VRAM, palette or
system latch differs from the capture's) against that interrupt's record in the capture's vidirq.bin
(tools/mame/capture_chain_vidirq.lua; paired with the IN lines as tools/build_native_check_romfs.py does):
the differing words, grouped in runs.
usage: tools/vid_diff.py ARES_LOG CAPTURE_DIR"""
import re, struct, sys, bisect
from pathlib import Path
log, cap = sys.argv[1], Path(sys.argv[2])
n, vram, pal = None, [0] * 0x8800, [0] * 0x1000
for line in open(log, errors='replace'):
    m = re.search(r'KOF VIDDUMP (\d+) (vram|pal) ([0-9a-f]+) ([0-9a-f]+)', line)
    if not m: continue
    n = int(m.group(1)); a = int(m.group(3), 16); ws = [int(m.group(4)[i:i + 4], 16) for i in range(0, len(m.group(4)), 4)]
    (vram if m.group(2) == 'vram' else pal)[a:a + len(ws)] = ws
assert n is not None, 'no KOF VIDDUMP lines'
in_cyc, resets = [], []
for line in open(cap / 'debug.log', errors='replace'):
    if line.startswith('RESET '): resets.append(int(re.search(r'cyc=(\d+)', line).group(1)))
    elif line.startswith('IN n='):
        in_cyc.append(int(re.search(r' cyc=(\d+)', line).group(1)) + (resets[-1] if resets else 0))
        if len(in_cyc) > n: break
REC = 13 + 0x11000 + 0x2000
with open(cap / 'vidirq.bin', 'rb') as f: data = f.read()
rcyc = [struct.unpack_from('<Q', data, i + 4)[0] for i in range(0, len(data), REC)]
g = in_cyc[n]; j = bisect.bisect_right(rcyc, g + 200) - 1
r = data[j * REC:(j + 1) * REC]
mv = list(struct.unpack('<%dH' % 0x8800, r[13:13 + 0x11000])); mp = list(struct.unpack('<%dH' % 0x1000, r[13 + 0x11000:]))
print(f'interrupt {n}: record {j + 1}, latch {r[12]:02x}')
for name, ours, theirs in (('vram', vram, mv), ('palette', pal, mp)):
    d = [i for i in range(len(ours)) if ours[i] != theirs[i]]
    print(f'{name}: {len(d)} words differ')
    runs = []
    for i in d:
        if runs and i == runs[-1][1] + 1: runs[-1][1] = i
        else: runs.append([i, i])
    for a, b in runs[:40]:
        print(f'  {a:04x}-{b:04x} ({b - a + 1}): ours ' + ' '.join(f'{x:04x}' for x in ours[a:min(b + 1, a + 8)]) +
              '  MAME ' + ' '.join(f'{x:04x}' for x in theirs[a:min(b + 1, a + 8)]))
    if len(runs) > 40: print(f'  ... {len(runs)} runs')
