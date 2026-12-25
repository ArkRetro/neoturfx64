#!/usr/bin/env python3
"""Files of the integrated cartridges (src/kof_main.c, docs/INTEGRATION.md),
all from the user's ROM and a MAME 0.264 capture of it, never in git: OUT for
the production kof98.z64, CHECK (OUT's name + "-check", next to it) for the
validation build kof98-check.z64: OUT's files (linked) plus the CHECK/ ones
below. Each build links its own ovl.bin there (Makefile).

  Compressed with libdragon's asset level 2 (aPLib; docs/INTEGRATION.md 3.3):
  whole files read once as assets (mkasset), the ones read at random as block
  packs (tools/asset_blocks.c, src/blk_pack.h), ovl.bin by the Makefile.

  OUT/p.blk, bios.bin  tools/build_cpu_romfs.py: the 68000 program in 4 KB
                      pages, the system ROM. p.blk holds the 5 MB neo_hw is
                      given (neo_hw_init(prom, 0x500000)): the image's last
                      MB, a copy of the 5th, is never read
  CHECK/ext.bin, irq.bin   tools/build_cpu_romfs.py: the capture's outside
                      world in read order (checked against: the live Z80's
                      replies and the ports composed from the pads) and
                      MAME's cycles and RAM CRC per interrupt
  CHECK/expect.bin    per captured picture: u32 neo_hw frame number (the
                      frame_end call that hands the frame over), u32 CRC-32
                      of MAME's 320x224 picture as RGB888 rows
  OUT/sprites.blk     lane B's sprites.pak tiles in 1 KB blocks (made once in
                      build/kof98/blk/, ~11 min)
  OUT/fix.blk, zoomy.bin, palette_lut.bin   lane B's video files (fix: a
                      block a bank; zoomy: the first 64 KB, all lspc reads)
  OUT/m1.bin, sm1.bin, vrom.bin   the sound side's ROMs (build/rom/: 242-m1,
                      the BIOS's sm1 (its first 32 KB, what snd_cpu reads),
                      242-v1..v4 joined: 16 MB, raw: it does not compress)
  CHECK/z80io.bin     MAME's power-on Z80 I/O log (lane C's z80io_boot.log:
                      "R|W port value seconds attoseconds"), 16 bytes an
                      access: u8 'R'/'W', u8 value, u16 port, u32 seconds,
                      u64 attoseconds, big-endian

  OUT/calendar.bin    with --calendar "YYYY-MM-DD HH:MM:SS": the uPD4990A's
                      clock at power-on (MAME takes it from the host clock
                      when the machine starts): u16 year, then month, day,
                      day of week (1 = Sunday), hour, minute, second; without
                      it the calendar bits come from EXT

  build_kof98_romfs.py CAPTURE_DIR EXT OUT VIDEO_DIR Z80IO_LOG [--calendar DATE]

CAPTURE_DIR is a tools/mame/capture_chain_video.lua run from power-on; its
frame_N.bin files are numbered by frame_done calls, matched to the frames
neo_hw hands over by machine time as tools/recomp/hwchain.c does."""
import os, re, shutil, struct, subprocess, sys, zlib
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from build_romfs import read_capture, rgb_rows

cap, ext, out, video, zio = (Path(a) for a in sys.argv[1:6])
cal = sys.argv[sys.argv.index('--calendar') + 1] if '--calendar' in sys.argv else None
out.mkdir(parents=True, exist_ok=True)
chk = out.parent / (out.name + '-check')
chk.mkdir(parents=True, exist_ok=True)
subprocess.run([sys.executable, str(ROOT / 'tools/build_cpu_romfs.py'), str(cap), str(ext), str(out)], check=True)
for name in ('ext.bin', 'irq.bin'):
    (out / name).replace(chk / name)
(out / 'bios.bin').replace(ROOT / 'build/kof98/bios.raw')
prog = (out / 'p.bin').read_bytes()
assert len(prog) == 0x600000 and prog[0x500000:] == prog[0x400000:0x500000]
blkdir = ROOT / 'build/kof98/blk'; blkdir.mkdir(parents=True, exist_ok=True)
(blkdir / 'p.bin').write_bytes(prog[:0x500000])
(out / 'p.bin').unlink()

# frame_done n at power-on cycle k*202752 (line 240): fmap[k] = n (hwchain.c read_frames)
fmap = {}
for line in (cap / 'frames.txt').read_text().split('\n'):
    if not line: continue
    n, sec, atto = (int(x) for x in line.split())
    c12 = (sec * 10**18 + atto) * 12; fr = 202752 * 10**12
    k = (c12 + fr // 2) // fr
    if abs(c12 - k * fr) < 10**12: fmap[k] = n
fmap[0] = 0
by_file = {n: k for k, n in fmap.items()}
exp = bytearray()
for f in sorted(cap.glob('frame_*.bin')):
    n = int(f.stem[6:]); k = by_file.get(n)
    # hwchain.c frame_cb: frame_end of frame_no hands over the file at k = frame_no + 1 when the one before is at k - 1
    if k is None or fmap.get(k - 1) != n - 1: print(f'{f.name}: no frame_end matches it, skipped'); continue
    base, final, writes, px = read_capture(f)
    exp += struct.pack('>II', k - 1, zlib.crc32(rgb_rows(px)))
(chk / 'expect.bin').write_bytes(bytes(exp))
if (out / 'calendar.bin').exists(): (out / 'calendar.bin').unlink()
if cal:
    import datetime
    t = datetime.datetime.strptime(cal, '%Y-%m-%d %H:%M:%S')
    (out / 'calendar.bin').write_bytes(struct.pack('>HBBBBBB', t.year, t.month, t.day, (t.weekday() + 1) % 7 + 1, t.hour, t.minute, t.second))
for old in ('vbl_early.bin', 'audio', 'expect.bin', 'z80io.bin'):
    o = out / old
    if o.is_dir() and not o.is_symlink(): shutil.rmtree(o)
    elif o.exists() or o.is_symlink(): o.unlink()

BLK = ROOT / 'build/host/asset_blocks'
MKASSET = Path(os.environ.get('N64_INST', '/workspace/toolchains/package/opt/libdragon')) / 'bin/mkasset'
subprocess.run(['make', '-s', str(BLK.relative_to(ROOT))], cwd=ROOT, check=True)
def fresh(dst, src): return dst.exists() and dst.stat().st_mtime >= src.stat().st_mtime
def pack(src, bs, dst, level=2):
    # the pack's level is its header's second word (src/blk_pack.h): a pack of another level is made again
    if not fresh(dst, src) or int.from_bytes(dst.read_bytes()[4:8], 'big') != level:
        subprocess.run([str(BLK), 'pack', str(src), str(bs), str(level), str(dst)], check=True)
    return dst
def asset(name, data):
    """a whole file as a libdragon asset, level 2, the largest window (asset_load only)"""
    (blkdir / name).write_bytes(data)
    subprocess.run([str(MKASSET), '-c', '2', '-w', '256', '-o', str(out), str(blkdir / name)], check=True, stdout=subprocess.DEVNULL)
for old in ('sprites.pak', 'fix.bin', 'zoomy.bin', 'palette_lut.bin', 'm1.bin', 'sm1.bin', 'bios.bin', 'sprites.blk', 'fix.blk', 'p.blk'):
    d = out / old
    if d.exists() or d.is_symlink(): d.unlink()
spr = blkdir / 'sprites.raw'
if not fresh(spr, video / 'sprites.pak'):
    subprocess.run([str(BLK), 'unpack-sprites', str(video / 'sprites.pak'), str(spr)], check=True)
shutil.copyfile(pack(spr, 1024, blkdir / 'sprites.blk'), out / 'sprites.blk')
# the P ROM's pages at level 1 (LZ4): a page is read whenever the 68000 code reads one of the 128 not in RDRAM
# (src/kof_main.c rom_fetch), often in bursts of 20-30 in one frame; LZ4 decodes it in 0.86 ms in ares against
# 1.26 ms with aPLib (2.90 MB against 2.07 MB; docs/PERFORMANCE.md)
shutil.copyfile(pack(blkdir / 'p.bin', 4096, blkdir / 'p.blk', 1), out / 'p.blk')
shutil.copyfile(pack((video / 'fix.bin').resolve(), 4096 * 32, blkdir / 'fix.blk'), out / 'fix.blk')
shutil.copyfile(video / 'palette_lut.bin', out / 'palette_lut.bin')
asset('zoomy.bin', (video / 'zoomy.bin').read_bytes()[:0x10000])
asset('bios.bin', (ROOT / 'build/kof98/bios.raw').read_bytes())

# the 3D NEOGEO logo and its jingle (tools/build_neogeo_logo.py; without them kof98.z64 starts without the logo)
for name in ('neogeo-logo.mesh', 'neogeo-jingle.wav64'):
    d = out / name
    if d.exists() or d.is_symlink(): d.unlink()
    if (ROOT / 'build/kof98/logo' / name).exists(): shutil.copyfile(ROOT / 'build/kof98/logo' / name, d)

# the sound side's ROMs
rom = ROOT / 'build/rom'
asset('m1.bin', (rom / '242-m1.m1').read_bytes())
asset('sm1.bin', (rom / 'sm1.sm1').read_bytes()[:0x8000])
vrom = b''.join((rom / f'242-v{i}.v{i}').read_bytes() for i in range(1, 5))
assert len(vrom) == 0x1000000
(out / 'vrom.bin').write_bytes(vrom)
# MAME's power-on Z80 I/O log
zb = bytearray()
for line in zio.read_text().split('\n'):
    if not line.strip(): continue
    rw, port, val, sec, atto = line.split()
    zb += struct.pack('>BBHIQ', ord(rw), int(val, 16), int(port, 16), int(sec), int(atto))
(chk / 'z80io.bin').write_bytes(bytes(zb))
# the production files, linked into CHECK (not ovl.bin: each ELF links its own)
for f in chk.iterdir():
    if f.is_symlink() and not (out / f.name).exists(): f.unlink()   # a production file no longer made
for f in sorted(out.iterdir()):
    if f.name == 'ovl.bin': continue
    d = chk / f.name
    if d.exists() or d.is_symlink(): d.unlink()
    d.symlink_to(f.resolve())
print(f'{chk}: expect.bin {len(exp) // 8} pictures, z80io.bin {len(zb) // 16} accesses')
