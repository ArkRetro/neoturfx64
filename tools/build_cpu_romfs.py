#!/usr/bin/env python3
"""Files of the CPU benchmark cartridge kof98-cpu.z64 (src/cpu_main.c,
docs/CPU.md), all from the user's ROM and a MAME 0.264 capture, never in git:

  romfs-cpu/p.bin     the 68000 program image (tools/kof98_program.py): the
                      fixed 1 MB is loaded, the banks are paged from the cartridge
  romfs-cpu/bios.bin  the system ROM sp-s2.sp1 as big-endian bytes
  romfs-cpu/ext.bin   the capture's outside world in read order
                      (tools/recomp/hwchain.c HWCHAIN_EXT_OUT)
  romfs-cpu/irq.bin   per vertical-blank interrupt of the capture: MAME's
                      totalcycles (u64) and the CRC-32 of work RAM (u32)

  build_cpu_romfs.py [CAPTURE_DIR] [EXT] [OUT_DIR] [SUFFIX]

OUT_DIR defaults to romfs-cpu; with SUFFIX the set's files are ext_SUFFIX.bin
and irq_SUFFIX.bin (the timing cartridge, tools/build_cpu_bench.sh)."""
import re, sys, zlib
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
cap = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'build/cap/chain_pv'
ext = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / 'build/cpu/ext_attract.bin'
out = Path(sys.argv[3]) if len(sys.argv) > 3 else ROOT / 'romfs-cpu'; out.mkdir(parents=True, exist_ok=True)
sfx = '_' + sys.argv[4] if len(sys.argv) > 4 else ''
(out / 'p.bin').write_bytes((ROOT / 'build/prog/p68k.bin').read_bytes())
b = (ROOT / 'build/rom/sp-s2.sp1').read_bytes()
s = bytearray(len(b)); s[0::2] = b[1::2]; s[1::2] = b[0::2]
(out / 'bios.bin').write_bytes(bytes(s))
(out / f'ext{sfx}.bin').write_bytes(ext.read_bytes())
irq = bytearray()
with open(cap / 'debug.log', errors='replace') as f:
    for line in f:
        if line.startswith('IN n='):
            n = int(re.search(r'n=(\d+)', line).group(1)); cyc = int(re.search(r' cyc=(\d+)', line).group(1))
            ram = (cap / f'e{n:04d}_ram.bin').read_bytes()
            irq += cyc.to_bytes(8, 'big') + zlib.crc32(ram).to_bytes(4, 'big')
(out / f'irq{sfx}.bin').write_bytes(bytes(irq))
print(f'{out}: p.bin {(out / "p.bin").stat().st_size} bytes, bios.bin, ext{sfx}.bin {ext.stat().st_size} bytes, irq{sfx}.bin {len(irq) // 12} interrupts')
