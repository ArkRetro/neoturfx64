#!/usr/bin/env python3
"""The romfs of the native cartridge GAME.z64 (Makefile, docs/PORTING_NEW_GAME.md), all from the user's ROM, without
any trace or capture of the game but the palette levels (MAME 0.264's palette device, tools/capture_video.py lut,
the same table for every Neo Geo game: equal to kof98's capture). ROM-derived: never in git.

  OUT/p.blk            the 68000 program image (tools/game_program.py, GAME_PROM_SIZE bytes) in 4 KB pages, LZ4
                       (level 1), read by page (src/kof_main.c rom_fetch, src/native/nhw.c)
  OUT/bios.bin         the system ROM sp-s2.sp1, big-endian, a libdragon asset (level 2)
  OUT/sprites.blk      the C ROMs as CI4 tiles (tools/build_sprites.c, romfs/sprites.pak) in 1 KB blocks, level 2 (SPR_LEVEL);
                       as many tiles as MAME's sprite address mask allows (tools/game.py sprite_tiles)
  OUT/fix.blk          the S ROM's and the BIOS's sfix tiles (tools/build_romfs.py fix_tiles), a block a bank
  OUT/zoomy.bin        000-lo.lo's first 64 KB (all lspc reads), asset
  OUT/palette_lut.bin  tools/build_romfs.py lut_table (build/capture/lut/lut.bin)
  OUT/neogeo-logo.mesh, neogeo-jingle.wav64   when build/GAME/logo has them (tools/build_neogeo_logo.py)
  OUT/romfs.md5        tools/romfs_manifest.py's tag

  OUT/m1.bin, sm1.bin  the sound side's Z80 ROMs (Makefile KOF_SOUND_EXACT, the default for these games): the
                       game's m1 and the BIOS's sm1 (their first 32 KB: what stays in RDRAM), assets
  OUT/m1far.bin        the whole m1, raw: the banked windows read it by PI (src/kof_main.c m1_far_read)
  OUT/vrom.bin         the V ROMs joined in their region order (tools/game.py vroms), raw: the YM2610's ADPCM reads
                       (src/kof_main.c vrom_line, PI DMA by 256-byte line)

  build_game_romfs.py GAME OUT"""
import os, shutil, subprocess, sys
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import game as G
from build_romfs import fix_tiles, lut_table

name, out = sys.argv[1], Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
rom = ROOT / 'build/rom'
work = ROOT / 'build' / name / 'blk'; work.mkdir(parents=True, exist_ok=True)
BLK = ROOT / 'build/host/asset_blocks'
MKASSET = Path(os.environ.get('N64_INST', '/workspace/toolchains/package/opt/libdragon')) / 'bin/mkasset'
subprocess.run(['make', '-s', str(BLK.relative_to(ROOT))], cwd=ROOT, check=True)

# Pulstar's sprite blocks as LZ4: a block not in the cache is decoded within its frame, and new objects bring tens
# of them at once (docs/P1_SIN_MAQUINA.md); 3.5 MB more of cartridge
SPR_LEVEL = 1 if name == 'pulstar' else 2


def fresh(dst, src): return dst.exists() and dst.stat().st_mtime >= src.stat().st_mtime


def pack(src, bs, dst, level=2):
    if not fresh(dst, src) or int.from_bytes(dst.read_bytes()[4:8], 'big') != level:
        subprocess.run([str(BLK), 'pack', str(src), str(bs), str(level), str(dst)], check=True)
    return dst


def asset(fname, data):
    (work / fname).write_bytes(data)
    subprocess.run([str(MKASSET), '-c', '2', '-w', '256', '-o', str(out), str(work / fname)], check=True, stdout=subprocess.DEVNULL)


def put(src, fname):
    d = out / fname
    if d.exists() or d.is_symlink(): d.unlink()
    shutil.copyfile(src, d)


# the program
prog = (ROOT / 'build/prog/p68k.bin').read_bytes()
size = G.prom_size(name)
assert len(prog) >= size, f'build/prog/p68k.bin: {len(prog)} bytes, {name} needs {size}'
pbin = work / 'p.bin'
if not pbin.exists() or pbin.read_bytes() != prog[:size]: pbin.write_bytes(prog[:size])
put(pack(pbin, 4096, work / 'p.blk', 1), 'p.blk')
b = (rom / 'sp-s2.sp1').read_bytes()
s = bytearray(len(b)); s[0::2] = b[1::2]; s[1::2] = b[0::2]
asset('bios.bin', bytes(s))
# video
spr = work / 'sprites.raw'
pak = ROOT / 'romfs/sprites.pak'
if not fresh(spr, pak):
    subprocess.run([str(BLK), 'unpack-sprites', str(pak), str(spr)], check=True)
put(pack(spr, 1024, work / 'sprites.blk', SPR_LEVEL), 'sprites.blk')
fixbin = work / 'fix.bin'
fx = fix_tiles((rom / G.value(name, 'fix')).read_bytes()) + fix_tiles((rom / 'sfix.sfix').read_bytes())
if not fixbin.exists() or fixbin.read_bytes() != fx: fixbin.write_bytes(fx)
put(pack(fixbin, 4096 * 32, work / 'fix.blk'), 'fix.blk')
(out / 'palette_lut.bin').write_bytes(bytes(sum(lut_table(), [])))
asset('zoomy.bin', (rom / '000-lo.lo').read_bytes()[:0x10000])
# the 3D NEOGEO logo and its jingle
for fname in ('neogeo-logo.mesh', 'neogeo-jingle.wav64'):
    d = out / fname
    if d.exists() or d.is_symlink(): d.unlink()
    src = ROOT / 'build' / name / 'logo' / fname
    if src.exists(): shutil.copyfile(src, d)
# the sound side's ROMs (docs/AUDIO.md P4)
m1 = (rom / G.value(name, 'm1')).read_bytes()
asset('m1.bin', m1[:0x8000])   # the fixed window; the rest by PI from m1far.bin (src/kof_main.c m1_far_read)
(out / 'm1far.bin').write_bytes(m1)
asset('sm1.bin', (rom / 'sm1.sm1').read_bytes()[:0x8000])
vrom = b''.join((rom / v).read_bytes() for v in G.value(name, 'vroms').split())
vb = out / 'vrom.bin'
if not vb.exists() or vb.stat().st_size != len(vrom) or vb.read_bytes() != vrom: vb.write_bytes(vrom)
subprocess.run([sys.executable, str(ROOT / 'tools/romfs_manifest.py'), 'write', str(out), str(out.parent / 'romfs.md5')], check=True)
print(f'{out}: ' + ' '.join(f'{p.name}={p.stat().st_size}' for p in sorted(out.iterdir()) if p.is_file()))
