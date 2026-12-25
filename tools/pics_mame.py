#!/usr/bin/env python3
"""The CRC-32 of each MAME picture of a video capture (tools/build_native_check_romfs.py's: the frame number it
ends, as nhw's NEO.frame_no, and zlib.crc32 of its RGB888 rows), one "FRAME CRC" line each, for nathost NAT_PICS
(NATHOST_PICS_MAME, tools/recomp/nat_pics.c). Reads CAP/frame_*.bin or CAP/frames_video.tar.xz.
  pics_mame.py CAP OUT"""
import sys, tarfile, zlib, struct, io
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_romfs import rgb_rows
FRAME = 202752
cap, out = Path(sys.argv[1]), Path(sys.argv[2])
fmap = {}
for line in (cap / 'frames.txt').read_text().split('\n'):
    if not line: continue
    n, sec, atto = (int(x) for x in line.split())
    c12 = (sec * 10**18 + atto) * 12; fr = FRAME * 10**12
    k = (c12 + fr // 2) // fr
    if abs(c12 - k * fr) < 10**12: fmap[k] = n
fmap[0] = 0
by_file = {n: k for k, n in fmap.items()}
def files():
    fs = sorted(cap.glob('frame_*.bin'))
    if fs:
        for f in fs: yield f.name, f.read_bytes()
        return
    with tarfile.open(cap / 'frames_video.tar.xz') as t:
        for m in t:
            if m.name.endswith('.bin') and 'frame_' in m.name: yield Path(m.name).name, t.extractfile(m).read()
res = []
for name, d in files():
    n = int(name[6:12]); k = by_file.get(n)
    if k is None or fmap.get(k - 1) != n - 1: continue
    w, h = struct.unpack_from('>HH', d, len(d) - 320 * 224 * 4 - 4); assert (w, h) == (320, 224)
    res.append((k - 1, zlib.crc32(rgb_rows(d[len(d) - 320 * 224 * 4:]))))
out.write_text(''.join(f'{k} {c:08x}\n' for k, c in sorted(res)))
print(f'{cap.name}: {len(res)} pictures')
