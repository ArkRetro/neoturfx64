#!/usr/bin/env python3
"""Two MAME 0.264 runs of tools/mame/capture_frames.lua (docs/CPU.md): the
first finds the PC each vertical-blank interrupt interrupted; the second
(same inputs, so the same execution: MAME is deterministic apart from the
calendar bytes the BIOS keeps at 0x10fdd7-0x10fdd8) also counts the arrivals
at that PC, so the bench can stop on the very instruction.

  tools/capture_frames.py OUT_DIR FIRST_FRAME COUNT [--inputs FILE]"""
import argparse, os, re, subprocess
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent

def run(out, first, count, inputs, waits):
    out.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, KOF_CAPTURE_DIR=str(out), KOF_FIRST=str(first), KOF_COUNT=str(count),
               KOF_INPUTS=str(inputs or ''), KOF_WAIT_PCS=','.join(waits))
    cmd = ['/usr/games/mame', 'kof98', '-rompath', '/home/user/roms', '-bios', 'euro', '-video', 'none', '-sound', 'none',
           '-skip_gameinfo', '-nothrottle', '-debug', '-debugger', 'none', '-debuglog',
           '-debugscript', str(ROOT / 'tools/mame/start.cmd'), '-autoboot_delay', '0',
           '-autoboot_script', str(ROOT / 'tools/mame/capture_frames.lua'), '-cfg_directory', 'cfg', '-nvram_directory', 'nvram']
    with open(out / 'mame.log', 'w') as log:
        subprocess.run(cmd, cwd=out, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=1800, check=True)
    stacked = []
    for line in open(out / 'debug.log', errors='replace'):
        if line.startswith('IN '):
            f = dict(re.findall(r'(\w+)=([0-9A-Fa-f]+)', line)); n = int(f['n']); sp = int(f['a7'], 16)
            ram = (out / f'e{n:03d}_in_ram.bin').read_bytes(); o = sp & 0xffff
            stacked.append(f'{int.from_bytes(ram[o + 2:o + 6], "big"):x}')
    return stacked

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('out', type=Path); ap.add_argument('first', type=int); ap.add_argument('count', type=int)
ap.add_argument('--inputs', type=Path)
a = ap.parse_args()
out = a.out.resolve(); inputs = a.inputs.resolve() if a.inputs else None
waits = run(out / 'pass1', a.first, a.count, inputs, [])
waits2 = run(out, a.first, a.count, inputs, waits)
assert waits2 == waits[:len(waits2)], 'second run diverged'
print(f'{out}: {len(waits2)} interrupts captured; interrupted PCs {sorted(set(waits2))}')
