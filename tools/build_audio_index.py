#!/usr/bin/env python3
"""Write filesystem/audio/index.bin and filesystem/audio/vrom.bin for
src/audio/kof_audio.c, from the driver catalogue (tools/sound_driver.py), the
user's V-ROM (build/rom/242-v1..v4) and the pack manifest (tools/pack_audio.py).

ADPCM-A effects that play one key-on (all but the set-7 entries with a
repeat count) are played on the N64 from the original ADPCM-A data, decoded
by src/audio/adpcma.c (bit-exact with MAME 0.264's ymfm, tools/check_adpcma.py).
vrom.bin holds the union of the V-ROM spans they play (start .. start + the
bytes before ymfm's 20-bit end compare stops). The other codes (music, FM,
set-7 repeats) play their MAME 0.264 render (WAV64).

index.bin: "KOFA", u16 count, then 16-byte big-endian entries sorted by key:
  u16 key    (single-byte code: code; two-byte code: prefix << 8 | index)
  u8  kind   (1 music, 2 FM/SSG effect, 3 ADPCM-A effect)
  u8  priority (lower value = more important, 0439/0AF9)
  u8  group  (ADPCM-A: 0463 channel group, 0 any of ch 3..5, 1..3 one channel)
  u8  set, index
  u8  flags  (bit0 stereo WAV64, bit1 endless loop in the driver, bit2 WAV64
              packed, bit3 native ADPCM-A)
  u16 start, end   (ADPCM-A registers, 256-byte units)
  u8  level_pan    (register 08+ch)
  u8  0
  u32 offset of V-ROM byte start << 8 in vrom.bin"""
import json, struct, sys
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]

def length_bytes(s, e):
    return ((((e + 1) << 8) - (s << 8)) & 0xfffff)   # adpcma_length() / 2

def main():
    cat = json.loads((ROOT / 'build/audio/catalogue.json').read_text())
    man = json.loads((ROOT / 'filesystem/audio/manifest.json').read_text())['sounds']
    vrom = b''.join((ROOT / 'build/rom' / ('242-v%d.v%d' % (i, i))).read_bytes() for i in range(1, 5))
    ad = cat['adpcm_single'] + cat['adpcm_prefixed']
    native = [e for e in ad if e.get('repeat', 0) == 0]
    spans = sorted({(e['start'], e['start'] + length_bytes(e['start'] >> 8, e['end'] >> 8)) for e in native})
    ranges = []
    for s, t in spans:
        if ranges and s <= ranges[-1][1]: ranges[-1][1] = max(ranges[-1][1], t)
        else: ranges.append([s, t])
    blob = b''; where = []
    for s, t in ranges:
        assert t <= len(vrom)
        where.append((s, t, len(blob))); blob += vrom[s:t]
    def offset(addr):
        return next(o + addr - s for s, t, o in where if s <= addr < t or (s == addr == t))
    rows = []
    def add(label, e, kind, prio, group, s, n, nat=False, endless=False):
        m = man.get(label, {})
        flags = (1 if m.get('channels') == 2 else 0) | (2 if endless else 0) | (4 if 'bytes' in m and not nat else 0) | (8 if nat else 0)
        key = e['bytes'][0] if len(e['bytes']) == 1 else e['bytes'][0] << 8 | e['bytes'][1]
        st, en, lp, off = 0, 0, 0, 0
        if nat:
            st, en, lp = e['start'] >> 8, e['end'] >> 8, e['level_pan']
            off = offset(e['start']) if length_bytes(st, en) else 0
        rows.append(struct.pack('>HBBBBBBHHBBI', key, kind, prio, group, s, n, flags, st, en, lp, 0, off))
    for e in cat['music']: add('m' + e['code'], e, 1, 0, 0, 0, 0)
    for e in cat['fm_effects']: add('f' + e['code'], e, 2, e['priority'], 0, 0, 0)
    for e in ad:
        add('a' + e['code'], e, 3, e['priority'], e['group'], e['set'], e['index'], e.get('repeat', 0) == 0, e.get('repeat') == 0xFF)
    rows.sort()
    (ROOT / 'filesystem/audio/index.bin').write_bytes(b'KOFA' + struct.pack('>H', len(rows)) + b''.join(rows))
    (ROOT / 'filesystem/audio/vrom.bin').write_bytes(blob)
    print(json.dumps(dict(entries=len(rows), native_adpcma=len(native), vrom_ranges=len(ranges), vrom_bytes=len(blob))))

if __name__ == '__main__':
    main()
