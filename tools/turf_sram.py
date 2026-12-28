#!/usr/bin/env python3
"""tools/turf_sram.py RUN_DIR: build/cap/chain_warm/init_sram.bin, the backup RAM MAME 0.264 leaves after a boot with no nvram and nothing
pressed (GAME=turfmast KOF_DSW=ff KOF_PROBE_SCRIPT=probe_vb.lua KOF_INPUTS=empty KOF_PROBE_END=1600 sh tools/mame/run_probe.sh
RUN_DIR), in the 68000's byte order: the cartridge's sram0.bin, which the options screen's changes go on (src/kof_options.c)."""
import sys
from pathlib import Path
b = (Path(sys.argv[1]) / 'nvram/turfmast/saveram').read_bytes(); s = bytearray(b); s[0::2], s[1::2] = b[1::2], b[0::2]
assert s[0x10:0x20] == b'BACKUP RAM OK !\x80', 'the BIOS did not initialise it'
o = Path(__file__).resolve().parent.parent / 'build/cap/chain_warm'; o.mkdir(parents=True, exist_ok=True); (o / 'init_sram.bin').write_bytes(s)
