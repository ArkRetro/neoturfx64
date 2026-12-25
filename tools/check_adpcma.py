#!/usr/bin/env python3
"""Bit-exact check of src/audio/adpcma.c against MAME 0.264's ymfm ADPCM-A
code (unmodified 3rdparty/ymfm of the MAME 0.264 source tree, --ymfm), for
every ADPCM-A effect entry of the catalogue (set 7 with repeats excluded:
the driver re-keys those). Both programs decode the user's V-ROM.
  python3 tools/check_adpcma.py --ymfm /path/mame0264/3rdparty/ymfm/src"""
import argparse, json, subprocess
from pathlib import Path
import numpy as np
ROOT = Path(__file__).resolve().parents[1]

def run(exe, vrom, lines):
    raw = subprocess.run([str(exe), str(vrom)], input=''.join(lines).encode(), capture_output=True, check=True).stdout
    out, i = [], 0
    while i < len(raw):
        n = int.from_bytes(raw[i:i + 4], 'little'); i += 4
        out.append(np.frombuffer(raw[i:i + 2 * n], dtype='<i2')); i += 2 * n
    return out

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--ymfm', type=Path, required=True)
    a = p.parse_args()
    b = ROOT / 'build'
    vrom = b / 'audio/vrom.bin'
    if not vrom.exists():
        vrom.write_bytes(b''.join((b / 'rom' / ('242-v%d.v%d' % (i, i))).read_bytes() for i in range(1, 5)))
    subprocess.run(['g++', '-O2', '-std=c++17', '-I' + str(a.ymfm), str(ROOT / 'tools/ymfm_check/adpcma_ref.cpp'),
                    str(a.ymfm / 'ymfm_adpcm.cpp'), '-o', str(b / 'adpcma_ref')], check=True)
    subprocess.run(['gcc', '-O2', '-std=c11', str(ROOT / 'tools/ymfm_check/adpcma_host.c'), str(ROOT / 'src/audio/adpcma.c'),
                    '-o', str(b / 'adpcma_host')], check=True)
    cat = json.loads((b / 'audio/catalogue.json').read_text())
    ents = [e for e in cat['adpcm_single'] + cat['adpcm_prefixed'] if e.get('repeat', 0) == 0]
    keys = sorted({(e['start'] >> 8, e['end'] >> 8, e['level_pan']) for e in ents})
    lines = ['%x %x %x\n' % k for k in keys]
    ref = run(b / 'adpcma_ref', vrom, lines); mine = run(b / 'adpcma_host', vrom, lines)
    same = int(sum(bool(len(x) == len(y) and (x == y).all()) for x, y in zip(ref, mine)))
    res = dict(entries=len(ents), distinct=len(keys), identical=same, samples=int(sum(len(x) for x in ref)))
    print(json.dumps(res))
    assert same == len(keys)

if __name__ == '__main__':
    main()
