#!/usr/bin/env python3
"""Catalogue of Pulstar's sound commands, read from its Z80 driver 089-m1 ("Ver 2.0 by Mr.Pac h Ber.02/02/14";
docs/AUDIO.md, sections P1-P3). Nothing is guessed: every field is a byte of the m1 at the address the driver reads.

  pulstar_sound_driver.py [--m1 build/rom/089-m1.m1] [--out build/audio/pulstar_catalogue.json]

  type table 0x5175 + command (0185): 0 ignored, 1 system (0B40, jump table 0B4D, 26 entries), 2 sequence (0F14,
  table 0x40EC), 3 ADPCM-A (01F5: map 0x52B5, 11-byte records at 0x4507 + 11n via 0361), 4 ADPCM-B (04C3: map 0x5275,
  26-byte records at 0x4867 + 26n via 0791), 5 the command [0x52F5] (08AF, table 0x416C: an FM/SSG effect, kind
  "fm", priority its record's byte 0).
  ADPCM-A record: priority, start, end (256-byte units), repeat (FF: loop), loop start, loop end, level/pan.
  ADPCM-B record: priority, start, end, loop flag (FF), loop start, loop end, delta-N, volume, byte 13, byte 14."""
import argparse, json
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--m1', type=Path, default=ROOT / 'build/rom/089-m1.m1')
    p.add_argument('--out', type=Path, default=ROOT / 'build/audio/pulstar_catalogue.json')
    a = p.parse_args()
    m = a.m1.read_bytes()
    assert m[0x3e:0x5e] == b'Ver 2.0 by Mr.Pac h Ber.02/02/14', 'not 089-m1'
    w = lambda o: m[o] | m[o + 1] << 8
    types = m[0x5175:0x5175 + 256]
    out = []
    for c in range(256):
        t = types[c]
        e = {'command': f'{c:02X}', 'type': t}
        if t == 1:
            e['routine'] = f'{w(0x0B4D + 3 * c + 1):04X}' if c < 26 else 'outside the table (0B9B...)'
        elif t == 2:
            e['sequence'] = f'{w(0x40EC + 2 * (c - 0x20)):04X}'
        elif t == 3:
            v = m[0x52B5 + c - 0xC0]
            if v >= 0xC0:
                e['sequence'] = f'{w(0x47C7 + 2 * (v - 0xC0)):04X}'
            else:
                r = m[0x4507 + 11 * v:0x4507 + 11 * v + 11]
                e.update(kind='adpcma', index=v, priority=r[0], start=w(0x4507 + 11 * v + 1) * 256,
                         end=w(0x4507 + 11 * v + 3) * 256 + 255, repeat=r[5],
                         loop_start=w(0x4507 + 11 * v + 6) * 256, loop_end=w(0x4507 + 11 * v + 8) * 256 + 255, level_pan=r[10])
        elif t == 4:
            v = m[0x5275 + c - 0x80]
            if v >= 0xC0:
                e['sequence'] = f'{w(0x4EE7 + 2 * (v - 0xC0)):04X}'
            else:
                o = 0x4867 + 26 * v; r = m[o:o + 26]
                e.update(kind='adpcmb', index=v, priority=r[0], start=w(o + 1) * 256, end=w(o + 3) * 256 + 255,
                         loop=r[5] == 0xFF, loop_start=w(o + 6) * 256, loop_end=w(o + 8) * 256 + 255,
                         delta_n=w(o + 10), volume=r[12], byte13=r[13], byte14=r[14])
        elif t == 5:   # 08AF: FM/SSG effect; its record's byte 0 the priority (FE19)
            o = w(0x416C + 2 * (c - 0x60))
            e.update(effect=f'{o:04X}', kind='fm', priority=m[o])
        out.append(e)
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_text(json.dumps(out, indent=1))
    n = {t: sum(1 for e in out if e['type'] == t) for t in range(6)}
    print(f'{a.out}: {n[1]} system, {n[2]} sequences, {n[3]} ADPCM-A, {n[4]} ADPCM-B, {n[5]} type 5, {n[0]} ignored')


if __name__ == '__main__':
    main()
