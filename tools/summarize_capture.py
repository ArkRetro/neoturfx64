#!/usr/bin/env python3
"""Decode a capture_sound_latch.lua log into driver commands.

  python3 tools/summarize_capture.py build/cap1 build/audio/catalogue.json \
      --phases attract:0 select:4200 fight:4900 > build/audio/capture.json

Phase starts are MAME frame numbers taken from the capture's snapshots
(labels only: the commands keep their own frame). Every decoded command is
checked against the catalogue of tools/sound_driver.py."""
import argparse, json, re, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from sound_driver import decode

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('capture', type=Path); p.add_argument('catalogue', type=Path)
    p.add_argument('--phases', nargs='+', default=['all:0'])
    a = p.parse_args()
    cat = json.loads(a.catalogue.read_text())
    known = {}
    for k in ('music', 'fm_effects', 'adpcm_single', 'adpcm_prefixed'):
        for e in cat[k]:
            known[e['code']] = k
    stream = [(int(f), int(v, 16)) for f, pc, v in re.findall(r'LATCH frame=(\d+) pc=(\w+) value=(\w+)', (a.capture / 'debug.log').read_text())]
    cmds = decode(stream)
    phases = [(n, int(f)) for n, f in (x.split(':') for x in a.phases)]
    out = dict(capture=str(a.capture), latch_writes=len(stream), commands=[], phases={})
    for c in cmds:
        code = ''.join('%02X' % b for b in c['bytes'])
        ph = [n for n, f in phases if c['frame'] >= f][-1]
        kind = known.get(code) or ('system' if c['bytes'][0] < 0x20 else 'not_in_catalogue')
        if c['bytes'][0] == 0x14:
            kind = 'stop'
        out['commands'].append(dict(frame=c['frame'], phase=ph, code=code, kind=kind))
    for n, _ in phases:
        mine = [c for c in out['commands'] if c['phase'] == n]
        codes = sorted({c['code'] for c in mine})
        out['phases'][n] = dict(commands=len(mine), distinct=len(codes),
                                by_kind={k: sorted({c['code'] for c in mine if c['kind'] == k}) for k in sorted({c['kind'] for c in mine})})
    json.dump(out, sys.stdout, indent=1); print()

if __name__ == '__main__':
    main()
