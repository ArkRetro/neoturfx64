#!/usr/bin/env python3
"""tools/build_start_romfs.py GAME OUT: the romfs of the start-sequence test cartridge (src/start_test.c,
`make GAME-start.z64`), all ROM-derived (never in git):
  OUT/neogeo-logo.mesh, OUT/neogeo-jingle.wav64  build/GAME/logo (tools/build_neogeo_logo.py)
  OUT/bios.bin    sp-s2.sp1 in the 68000's byte order (128 KB)
  OUT/prom.bin    the P ROM's first 64 KB as the 68000 sees them (build/prog/p68k.bin): the header and soft DIP table
  OUT/sram0.bin   the backup RAM MAME 0.264 leaves after a boot with no nvram (build/cap/chain_boot's nvram saveram,
                  word-swapped as MAME writes it, here in the 68000's byte order), as the game cartridge's sram0.bin"""
import shutil,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
game,out=sys.argv[1],Path(sys.argv[2]);out.mkdir(parents=True,exist_ok=True)
def swap(b):b=bytearray(b);b[0::2],b[1::2]=b[1::2],b[0::2];return bytes(b)
def put(name,data):
    p=out/name
    if not p.exists() or p.read_bytes()!=data:p.write_bytes(data)
for n in ('neogeo-logo.mesh','neogeo-jingle.wav64'):put(n,(ROOT/f'build/{game}/logo/{n}').read_bytes())
put('bios.bin',swap((ROOT/'build/rom/sp-s2.sp1').read_bytes()))
put('prom.bin',(ROOT/'build/prog/p68k.bin').read_bytes()[:0x10000])
s=swap((ROOT/f'build/cap/chain_boot/nvram/{game}/saveram').read_bytes())
assert len(s)==65536 and s[0x10:0x20]==b'BACKUP RAM OK !\x80',s[0x10:0x20]
put('sram0.bin',s)
