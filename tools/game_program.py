#!/usr/bin/env python3
"""The game's 68000 program image (tools/game.py GAME) from the user's P ROMs, without MAME, exactly as MAME 0.264
holds it in ':cslot1:maincpu' (68000 byte order). Check: --check DUMP compares with tools/mame/dump_program.lua's
dumps, as tools/kof98_program.py (whose decryption kof98 needs; this calls it for that game).

pulstar (neogeo.cpp ROM_START( pulstar ), cart "rom"): ROM_LOAD16_WORD_SWAP of 089-p1.p1 at 0x000000 (1 MB, the
cartridge's fixed area at CPU 0x000000) and of 089-p2.sp2 at 0x100000 (2 MB: the banks the CPU sees at 0x200000,
neogeo_base_state::write_banksel, bank n at region offset (n + 1) * 0x100000, n = 0 or 1).

  game_program.py [--game GAME] [--rom build/rom] [--out build/prog/p68k.bin] [--check DUMP...]"""
import argparse, os, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import game as G


def swap16(b):
    out = bytearray(len(b)); out[0::2] = b[1::2]; out[1::2] = b[0::2]
    return bytes(out)


def build(name, rom):
    if name == 'kof98':
        import kof98_program
        return kof98_program.build((rom / '242-p1.p1').read_bytes(), (rom / '242-p2.sp2').read_bytes())
    img = bytearray(G.region_size(name, 'maincpu'))
    for fname, size, _, _, _, off in G.region(name, 'maincpu'):   # ROM_LOAD16_WORD_SWAP
        d = (rom / fname).read_bytes(); assert len(d) == size
        if G.GAMES[name].get('p1_halves'): d = d[0x100000:] + d[:0x100000]   # (turfmast: tools/game.py)
        img[off:off + size] = swap16(d)
    return bytes(img)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--game', default=os.environ.get('GAME', 'pulstar'))
    ap.add_argument('--rom', type=Path, default=Path('build/rom'))
    ap.add_argument('--out', type=Path, default=Path('build/prog/p68k.bin'))
    ap.add_argument('--check', type=Path, nargs='*', default=[])
    a = ap.parse_args()
    img = build(a.game, a.rom)
    a.out.parent.mkdir(parents=True, exist_ok=True); a.out.write_bytes(img)
    ok = True
    for d in a.check:
        ref = d.read_bytes()
        if d.name.startswith('cpu000000'):
            # CPU view: 0x000000-0x00007f is the BIOS vector table until the BIOS switches to the cartridge's
            diff = [i for i in range(len(ref)) if ref[i] != img[i]]
            print(f'{d}: {len(diff)} bytes differ' + (f' (0x{diff[0]:x}-0x{diff[-1]:x})' if diff else ''))
            ok &= not diff or diff[-1] < 0x80
        elif d.name.startswith('cpu200000'):
            hits = [hex(o) for o in range(0x100000, len(img), 0x100000) if img[o:o + 0x100000] == ref]
            print(f'{d}: equal to image slice(s) {hits}'); ok &= bool(hits)
        else:
            same = ref == img
            print(f'{d}: {"identical" if same else "DIFFERENT"} ({len(ref)} bytes)'); ok &= same
    print(f'{a.out}: {a.game}, {len(img)} bytes')
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
