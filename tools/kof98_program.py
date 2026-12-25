#!/usr/bin/env python3
"""Builds the kof98 68000 program image from the user's 242-p1.p1 and
242-p2.sp2, without MAME, exactly as MAME 0.264 holds it in ':cslot1:maincpu'
(6 MB, 68000 byte order). Check: --check DUMP compares byte for byte with
tools/mame/dump_program.lua's region dump. docs/CPU.md has the derivation.

Layout (68000 view):
  0x000000-0x0fffff  p1 descrambled (the cartridge's fixed 1 MB, CPU 0x000000)
  0x100000-0x4fffff  p2, the four 1 MB banks seen at CPU 0x200000
  0x500000-0x5fffff  copy of 0x400000-0x4fffff (MAME's leftover; the CPU only
                     sees it when the bank register holds 4)
The p1 file holds 2 MB; the CPU sees 1 MB of it. Bytes are word-swapped in
both files (MAME loads them with ROM_LOAD16_WORD_SWAP)."""
import argparse, sys
from pathlib import Path

H = 0x100000  # second half of p1 ("H" bank of the tables in docs/CPU.md)
# word offset inside a 16-byte row -> (source bank, source word offset in row)
ROW = {0x0: (0, 0x0), 0x2: (H, 0x0), 0x4: (0, 0x4), 0x6: (H, 0x4),
       0x8: (H, 0xa), 0xa: (0, 0xa), 0xc: (H, 0xe), 0xe: (0, 0xe)}

def swap16(b):
    out = bytearray(len(b)); out[0::2] = b[1::2]; out[1::2] = b[0::2]
    return bytes(out)

def p1_source(a):
    """Offset in the word-swapped p1 that holds CPU byte address a (even)."""
    if a < 0x800:
        return a
    page, half, row, w = a & ~0x1ff, a & 0x100, a & 0xf0, a & 0xe
    bank, w2 = ROW[w]
    if row == 0 and w in (0x0, 0x2):
        src_half = half                     # first two words of each half page
    elif 0x80000 <= a < 0xc0000 and bank == 0:
        src_half = half                     # 0x80000-0xbffff: low bank stays
    else:
        src_half = half ^ 0x100             # otherwise the half pages swap
    return bank + page + src_half + row + w2

def build(p1, p2):
    assert len(p1) == 0x200000 and len(p2) == 0x400000
    q = swap16(p1)
    img = bytearray(0x600000)
    for a in range(0, 0x100000, 2):
        s = p1_source(a); img[a:a + 2] = q[s:s + 2]
    img[0x100000:0x500000] = swap16(p2)
    img[0x500000:0x600000] = img[0x400000:0x500000]
    return bytes(img)

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--rom', type=Path, default=Path('build/rom'))
    ap.add_argument('--out', type=Path, default=Path('build/prog/p68k.bin'))
    ap.add_argument('--check', type=Path, nargs='*', default=[],
                    help='MAME region dumps (region_*.bin) and CPU-view dumps (cpu000000_*.bin)')
    a = ap.parse_args()
    img = build((a.rom / '242-p1.p1').read_bytes(), (a.rom / '242-p2.sp2').read_bytes())
    a.out.parent.mkdir(parents=True, exist_ok=True); a.out.write_bytes(img)
    ok = True
    for d in a.check:
        ref = d.read_bytes()
        if d.name.startswith('cpu000000'):
            # CPU view: 0x000000-0x00007f is the BIOS vector table until the
            # BIOS switches to the cartridge's vectors (REG_SWPROM)
            diff = [i for i in range(len(ref)) if ref[i] != img[i]]
            print(f'{d}: {len(diff)} bytes differ' + (f' (0x{diff[0]:x}-0x{diff[-1]:x})' if diff else ''))
            ok &= not diff or diff[-1] < 0x80
        elif d.name.startswith('cpu200000'):
            hits = [hex(o) for o in range(0x100000, 0x600000, 0x100000) if img[o:o + 0x100000] == ref]
            print(f'{d}: equal to image slice(s) {hits}'); ok &= bool(hits)
        else:
            same = ref == img
            print(f'{d}: {"identical" if same else "DIFFERENT"} ({len(ref)} bytes)'); ok &= same
    print(f'{a.out}: {len(img)} bytes')
    sys.exit(0 if ok else 1)

if __name__ == '__main__':
    main()
