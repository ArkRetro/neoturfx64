#!/usr/bin/env python3
"""ROM-derived files of the video test cartridge, into romfs/ (never in git;
docs/VIDEO.md). build/rom/ comes from tools/verify_rom.py, build/capture/
from tools/capture_video.py.

  romfs/fix.bin          fix tiles of 242-s1.s1 then sfix.sfix as CI4 8x8
                         (4 bytes a row, left pixel high nibble). MAME 0.264
                         draw_fixed_layer: row y of tile c at (c<<5)+y plus
                         0x10, 0x18, 0x00, 0x08 for pixel pairs 0-1, 2-3,
                         4-5, 6-7, the low nibble on the left.
  romfs/zoomy.bin        000-lo.lo as is (MAME's "zoomy" region)
  romfs/palette_lut.bin  MAME's 8-bit level for each 5-bit level, [normal
                         dark0, normal dark1, shadow dark0, shadow dark1][32],
                         read from the palette device (capture 'lut')
  romfs/frames/*.kfr     one captured frame each (src/frame_file.h)
  romfs/frames.txt       their names

  build_romfs.py [--out DIR] [SET[:FIRST-LAST] ...]   (default: romfs/, attract)
"""
import struct, sys, zlib
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
ROM = ROOT / 'build/rom'; CAP = ROOT / 'build/capture'; OUT = ROOT / 'romfs'

def fix_tiles(data):
    out = bytearray()
    for c in range(len(data) // 32):
        for y in range(8):
            for off in (0x10, 0x18, 0x00, 0x08):
                b = data[c * 32 + off + y]
                out.append((b & 0x0f) << 4 | b >> 4)
    return bytes(out)

def lut_table():
    raw = (CAP / 'lut/lut.bin').read_bytes(); assert len(raw) == 64 * 18
    t = [[0] * 32 for _ in range(4)]
    for k in range(64):
        w, p0, p1, s0, s1 = struct.unpack_from('>HIIII', raw, k * 18)
        dark, v = k >> 5, k & 31
        assert p1 == 0xff000000 and s1 == 0xff000000, 'bank 0 expected at the LUT capture'
        for col, pen in ((dark, p0), (2 + dark, s0)):
            r, g, b = pen >> 16 & 255, pen >> 8 & 255, pen & 255
            assert r == g == b, hex(pen); t[col][v] = r
    return t

def pen_rgb(word, lut, shadow):
    dark = word >> 15; col = dark + (2 if shadow else 0)
    r = (word >> 14 & 1) | (word >> 7 & 0x1e); g = (word >> 13 & 1) | (word >> 3 & 0x1e); b = (word >> 12 & 1) | (word << 1 & 0x1e)
    return 0xff000000 | lut[col][r] << 16 | lut[col][g] << 8 | lut[col][b]

def read_state(d, o):
    vram = d[o:o + 0x8800 * 2]; o += 0x8800 * 2
    pal = struct.unpack_from('>4096H', d, o); o += 0x2000
    pens = struct.unpack_from('>16384I', d, o); o += 0x10000
    fixsrc, aac, aas, aaf, aad = d[o:o + 5]; o += 5
    return dict(vram=vram, pal=pal, pens=pens, fixsrc=fixsrc, aac=aac, aas=aas, aaf=aaf, aad=aad), o

def read_capture(path):
    d = path.read_bytes(); assert d[:4] == b'KOFV' and struct.unpack_from('>I', d, 4)[0] == 2
    base, o = read_state(d, 8)
    final, o = read_state(d, o)
    n, = struct.unpack_from('>I', d, o); o += 4
    writes = [struct.unpack_from('>hHBHHH', d, o + 11 * i) for i in range(n)]; o += 11 * n
    w, h = struct.unpack_from('>HH', d, o); o += 4
    px = d[o:o + w * h * 4]; assert (w, h) == (320, 224) and len(px) == w * h * 4 and o + len(px) == len(d)
    return base, final, writes, px

def rgb_rows(px):
    """MAME's ARGB32 bitmap (native little-endian words) as RGB888 rows."""
    out = bytearray(320 * 224 * 3)
    out[0::3] = px[2::4]; out[1::3] = px[1::4]; out[2::3] = px[0::4]
    return bytes(out)

def captures(specs):
    """Capture files of each set in the order given, a set as NAME or NAME:FIRST-LAST (frames FIRST..LAST)."""
    for spec in specs:
        name, _, rng = spec.partition(':')
        first, last = (int(x) for x in rng.split('-')) if rng else (0, 1 << 30)
        files = sorted(p for p in (CAP / name).glob('frame_*.bin') if first <= int(p.stem[6:]) <= last)
        if rng: assert len(files) == last - first + 1, f'{spec}: {len(files)} captures'
        yield from files

def main():
    global OUT
    args = sys.argv[1:]
    if args[:1] == ['--out']: OUT = Path(args[1]); args = args[2:]
    OUT.mkdir(parents=True, exist_ok=True); (OUT / 'frames').mkdir(exist_ok=True)
    (OUT / 'fix.bin').write_bytes(fix_tiles(next(ROM.glob('*-s1.s1')).read_bytes()) + fix_tiles((ROM / 'sfix.sfix').read_bytes()))
    (OUT / 'zoomy.bin').write_bytes((ROM / '000-lo.lo').read_bytes())
    lut = lut_table()
    (OUT / 'palette_lut.bin').write_bytes(bytes(sum(lut, [])))
    names = []
    for cap in captures(args or ['attract']):
        base, final, writes, px = read_capture(cap)
        # The log replayed over the start state must give the end state.
        vram = list(struct.unpack('>34816H', base['vram'])); pal = list(base['pal'])
        latch = []
        for line, hpos, kind, addr, data, mask in writes:
            if kind == 1: vram[addr] = data
            elif kind == 2:
                assert mask == 0xffff, f'{cap}: palette byte write'
                pal[addr] = data
            elif kind == 4 and addr in (0, 7): latch.append((line, addr, data))
        assert struct.pack('>34816H', *vram)[:0x8600 * 2] == final['vram'][:0x8600 * 2], f'{cap}: VRAM log does not replay'
        assert tuple(pal) == final['pal'], f'{cap}: palette log does not replay'
        assert base['fixsrc'] == final['fixsrc'], f'{cap}: fix source changed in the frame (not handled)'
        # Which bank and shadow MAME drew with: the pens of the visible palette RAM.
        found = [(bank, sh) for bank in (0, 1) for sh in (0, 1)
                 if all(final['pens'][sh * 0x2000 + bank * 0x1000 + i] == pen_rgb(final['pal'][i], lut, sh) for i in range(4096))]
        assert found, f'{cap}: no bank/shadow gives the captured pens'
        bank, shadow = found[0]
        found0 = [(b, sh) for b in (0, 1) for sh in (0, 1)
                  if all(base['pens'][sh * 0x2000 + b * 0x1000 + i] == pen_rgb(base['pal'][i], lut, sh) for i in range(4096))]
        assert (bank, shadow) in found0, f'{cap}: palette bank or shadow changed in the frame (not handled): {latch}'
        name = f'{cap.parent.name}-{cap.stem[6:]}'
        rgb = rgb_rows(px)
        hdr = b'KFRM' + struct.pack('>I', int(cap.stem[6:]))
        # The auto-animation counter steps at line 256 (before this picture): the end state's is this picture's.
        regs = bytes([base['fixsrc'], final['aac'], 1 if base['aad'] else 0, shadow])
        ws = [w for w in writes if w[2] in (1, 2, 3)]
        log = b''.join(struct.pack('>hBBHH', line, kind, 0, addr, data) for line, hpos, kind, addr, data, mask in ws)
        (OUT / 'frames' / (name + '.kfr')).write_bytes(hdr + base['vram'] + struct.pack('>4096H', *base['pal']) + regs
                                                       + struct.pack('>II', zlib.crc32(rgb), len(ws)) + log)
        (ROOT / 'build/expected').mkdir(exist_ok=True); (ROOT / 'build/expected' / (name + '.rgb')).write_bytes(rgb)
        names.append(name)
        vis = sum(1 for w in ws if w[0] >= 16)
        print(f'{name}: bank {bank} shadow {shadow} fix {"cart" if base["fixsrc"] else "bios"} aa {final["aac"]}{" off" if base["aad"] else ""}'
              f' writes {len(ws)} ({vis} during the picture) crc {zlib.crc32(rgb):08x}')
    (OUT / 'frames.txt').write_text(''.join(n + '\n' for n in names))

if __name__ == '__main__':
    main()
