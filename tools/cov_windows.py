#!/usr/bin/env python3
"""Frames to trace in MAME (docs/COVERAGE.md): from tools/recomp/covhost.c's DIR/interp.txt (the PCs the native
code's fallback interpreter ran, by the frame that first ran them), the frames that ran a PC no base trace has,
and those of the first fallback call into each traced PC (an indirect jump or RTS target the traces lack).
  cov_windows.py DIR [--base TRACE...]  -> DIR/frames.txt (one frame per line), and a summary
--base: as tools/cov_report.py (default lane A's traces under build/cap, plus build/cap/cov_base_pcs.json if
present, plus every DIR2/pcs.jsonl[.xz] already traced under build/cov
with the release's euro BIOS: a DIR2/bios run, e.g. the AES ones, is not in the base)."""
import argparse, glob, json, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cov_report import BASE, load

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('dir'); ap.add_argument('--base', nargs='*'); ap.add_argument('--base-root', default='build/cap')
a = ap.parse_args()
paths = a.base if a.base is not None else (
    [p for n in BASE for p in glob.glob(f'{a.base_root}/{n}/pcs.jsonl*')] + glob.glob(f'{a.base_root}/cov_base_pcs.json')
    + [p for p in glob.glob('build/cov/*/pcs.jsonl*') if not p.startswith(a.dir.rstrip('/') + '/')
       and not os.path.exists(os.path.join(os.path.dirname(p), 'bios'))])   # euro BIOS runs only (not the AES ones)
base = set()
for p in paths:
    base.update(json.load(open(p)) if p.endswith('.json') else load(p))
frames, new, unmod, calls = set(), 0, 0, 0
for l in open(os.path.join(a.dir, 'interp.txt')):
    f = l.split()
    if f[0] == 'UNMODELLED': unmod += 1; continue
    if f[0] == 'END': continue
    if f[0] == 'C':   # a fallback call into code the traces have (a new indirect jump or RTS target): its edge
        if int(f[2], 16) in base: frames.add(int(f[1])); calls += 1
        continue
    n = sum(1 for x in f[1:] if int(x, 16) not in base)
    if n: frames.add(int(f[0])); new += n
frames = sorted(frames)
with open(os.path.join(a.dir, 'frames.txt'), 'w') as o:
    o.writelines(f'{x}\n' for x in frames)
print(f'base {len(base)} PCs ({len(paths)} traces); {new} PCs not in it; {calls} fallback calls into traced PCs; '
      f'{len(frames)} frames to trace; {unmod} unmodelled events in covhost')
