#!/usr/bin/env python3
"""tools/neo_split.py FILE.neo|FILE.zip GAME OUT.zip: a TerraOnion .neo cartridge (or a zip holding one) into MAME's set
of GAME (tools/game.py), each file checked by size, CRC-32 and SHA-1 before anything is written.

The .neo file: 4096 bytes of header ("NEO", version 1, then the sizes of P, S, M, V1, V2 and C as little-endian words),
and the regions in that order. P is as the 68000's byte pairs swapped in the ROM files are (MAME's ROM_LOAD16_WORD_SWAP
source order) and in the CPU's address order; C is the pairs' bytes interleaved (odd ROM first). MAME's turfmast p1 has
its two megabytes the other way round (ROM_LOAD16_WORD_SWAP at 0x100000, ROM_CONTINUE at 0): the 'p1_halves' of
tools/game.py."""
import hashlib, struct, sys, zipfile, zlib
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import game as G


def regions(data):
    if data[:4] != b'NEO\x01': raise SystemExit('neo_split: not a .neo file (version 1)')
    sizes = struct.unpack('<6I', data[4:28]); at = 4096; out = []
    for s in sizes: out.append(data[at:at + s]); at += s
    if at != len(data): raise SystemExit(f'neo_split: {len(data)} bytes, the header says {at}')
    return out


def split(data, name):
    p, s, m, v1, v2, c = regions(data)
    if G.GAMES[name].get('p1_halves'): p = p[0x100000:0x200000] + p[:0x100000] + p[0x200000:]
    src = {'maincpu': p, 'fixed': s, 'audiocpu': m, 'adpcma': v1 + v2}
    pos = dict.fromkeys(src, 0); files = {}
    for n, size, crc, sha, region, off in G.roms(name, False):
        if region == 'sprites': b = c[off:off + 2 * size][::2] if not off & 1 else c[off - 1:off - 1 + 2 * size][1::2]
        else: b = src[region][pos[region]:pos[region] + size]; pos[region] += size
        if len(b) != size or zlib.crc32(b) != crc or hashlib.sha1(b).hexdigest() != sha:
            raise SystemExit(f'neo_split: {n} is not MAME\'s ({len(b)} bytes, crc {zlib.crc32(b):08x}, wanted {size}, {crc:08x})')
        files[n] = b
    return files


if __name__ == '__main__':
    if len(sys.argv) != 4 or sys.argv[2] not in G.GAMES: raise SystemExit(__doc__)
    f = Path(sys.argv[1])
    if zipfile.is_zipfile(f):
        z = zipfile.ZipFile(f); names = [n for n in z.namelist() if n.lower().endswith('.neo')]
        if len(names) != 1: raise SystemExit(f'neo_split: {len(names)} .neo files in {f}')
        data = z.read(names[0])
    else: data = f.read_bytes()
    files = split(data, sys.argv[2])
    with zipfile.ZipFile(sys.argv[3], 'w', zipfile.ZIP_DEFLATED) as o:
        for n, b in files.items(): o.writestr(zipfile.ZipInfo(n), b)
    print(f'{sys.argv[3]}: {len(files)} files, all as MAME 0.264 has them')
