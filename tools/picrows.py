#!/usr/bin/env python3
"""The KOF PICROW lines of a check cartridge's ares log (src/kof_main.c check_picture: a picture that differs from
MAME's, row by row in RGB888 hex) against MAME's picture of that frame (CAPDIR/frame_NNNNNN.bin, the frame_end that
hands over neo_hw frame F is MAME frame F + 2 in a power-on capture, as tools/build_native_check_romfs.py maps them):
the rows and columns that differ, the first pixels, and both pictures as PPM files in OUT.

  picrows.py ARES_LOG CAPDIR FRAME [--mame-frame N] [--out DIR]"""
import argparse, re, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_romfs import read_capture, rgb_rows


def main():
    p = argparse.ArgumentParser()
    p.add_argument('log'); p.add_argument('cap'); p.add_argument('frame', type=int)
    p.add_argument('--mame-frame', type=int); p.add_argument('--out', type=Path)
    a = p.parse_args()
    rows = {}
    for line in open(a.log, errors='replace'):
        m = re.match(r'KOF PICROW frame=(\d+) y=(\d+) ([0-9a-f]+)', line)
        if m and int(m.group(1)) == a.frame: rows[int(m.group(2))] = bytes.fromhex(m.group(3))
    assert len(rows) == 224, f'{len(rows)} rows of frame {a.frame} in the log'
    got = b''.join(rows[y] for y in range(224))
    mf = a.mame_frame if a.mame_frame is not None else a.frame + 2
    _, _, _, px = read_capture(Path(a.cap) / f'frame_{mf:06d}.bin')
    want = rgb_rows(px)
    bad = [(i // 3 % 320, i // 960) for i in range(0, len(want), 3) if want[i:i + 3] != got[i:i + 3]]
    print(f'frame {a.frame} (MAME {mf}): {len(bad)} pixels differ')
    if bad:
        ys = sorted({y for _, y in bad}); xs = sorted({x for x, _ in bad})
        print(f'  rows {ys[0]}-{ys[-1]} ({len(ys)}), columns {xs[0]}-{xs[-1]} ({len(xs)})')
        for x, y in bad[:12]:
            i = 3 * (y * 320 + x)
            print(f'  ({x},{y}): MAME {want[i:i + 3].hex()} run {got[i:i + 3].hex()}')
    if a.out:
        a.out.mkdir(parents=True, exist_ok=True)
        for n, d in (('mame', want), ('run', got)):
            (a.out / f'{n}_{a.frame}.ppm').write_bytes(b'P6 320 224 255\n' + d)


if __name__ == '__main__':
    main()
