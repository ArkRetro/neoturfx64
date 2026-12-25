#!/usr/bin/env python3
"""Run kof-z80-test.z64 (make -C src/audio kof-z80-test.z64) in ares: the
recompiled 242-m1 driver replays a MAME trace window on the N64 CPU and
checks itself against MAME's end state (src/z80/test/z80_cost.c).
  python3 tools/test_z80_ares.py src/audio/kof-z80-test.z64 build/z80"""
import argparse, json, re
from pathlib import Path
from test_ym_ares import run_ares

p = argparse.ArgumentParser()
p.add_argument('rom', type=Path)
p.add_argument('work', type=Path)
p.add_argument('--display', default=':93')
p.add_argument('--timeout', type=int, default=900)
a = p.parse_args()
text = run_ares(a.rom, a.work / 'ares-z80.log', a.display, a.timeout, 'KOF Z80 TEST DONE')
m = re.search(r'Z80RESULT (.*)', text)
res = dict(passed='KOF Z80 TEST PASS' in text, done='KOF Z80 TEST DONE' in text,
           result=dict(kv.split('=') for kv in m.group(1).split()) if m else None)
(a.work / 'ares-z80.json').write_text(json.dumps(res, indent=1) + '\n')
print(json.dumps(res))
