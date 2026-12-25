#!/usr/bin/env python3
"""Sound-command catalogue of the kof98 Z80 driver (242-m1.m1, "Sound
Driver(ROM)Ver 1.7 98/06/16"), read from the user's ROM. Every table address
below comes from the disassembly documented in docs/AUDIO.md.

  python3 tools/sound_driver.py build/rom/242-m1.m1 > build/audio/catalogue.json
"""
import json, sys

TYPE_TABLE = 0x3038      # 0175: type of command 0x20..0xFF (index cmd-0x20)
MUSIC_TABLE = 0x329E     # 10E5: song pointer, index cmd-0x20 (0 = ignored)
FM_TABLE_PTR = 0x2E00    # 0AC0: FM/SSG effect pointers, index cmd-[0x3118]
FM_BASE = 0x3118
ADPCM_MAP_PTR = 0x2E04   # 03E7: single-byte 0xC0.. -> set-0 index
ADPCM_MAP_BASE = 0x311A
SEQ_LIMIT = 0x311B       # 01F0: set-0 index >= [0x311B] is a sequence (0618)
SEQ_TABLE_PTR = 0x2E34   # 0618: sequence pointers, index n-[0x311B]
SET_TABLE_PTR = 0x2E0E   # 0E7A..0F0D: ADPCM-A table of each set
BITMAP_PTR = 0x2E20      # 0F1A: 256-bit "code exists" map of each set
GROUP_TABLE = 0x2E38     # 0463: 2-bit channel group, 64 bytes per set
# prefix byte -> set (handlers 0E7A..0F0D; 0x14 uses table 0x2C4C too)
PREFIX_SET = {0x18: 0, 0x1A: 1, 0x1C: 2, 0x1E: 3, 0x1B: 4, 0x17: 5, 0x16: 6, 0x1D: 7, 0x19: 8}
SYSTEM = {  # jump table 0x0D7B, commands 0x00..0x1F
    0x01: "slot switch (NMI 0090 when not waiting for a parameter)",
    0x02: "0DD8: start the five sequences of 0x2724 (driver init sound)",
    0x03: "reset (NMI 0083 -> 0DC9 -> 0FFE: key off, jp 0000)",
    0x04: "1019: stop everything; music and effects disabled (FD11=FD12=FF)",
    0x05: "104A: stop music; music disabled (FD11=FF)",
    0x06: "1057: stop effects; effects disabled (FD12=FF)",
    0x07: "1064: enable music and effects (FD11=FD12=0)",
    0x08: "1070: enable music (FD11=0)",
    0x09: "1079: enable effects (FD12=0)",
    0x0A: "1082 +1 byte: F8B1=byte, FD0E=1 (0 = ignored)",
    0x0D: "10A2: clear the ADPCM-A effect slot table F9EF",
    0x0E: "10D8 +1 byte: 2656 with B=byte (0 = ignored)",
    0x0F: "10B2: stop the FM/SSG effect",
    0x11: "1096: FD0E=0, F8AF &= C7",
    0x14: "0F43 +2 bytes (prefix, code): stop that ADPCM-A effect (prefix FF: sequence)",
    0x15: "0FC7 +1 byte: set-8 bitmap is empty in kof98, so a no-op",
    0x16: "+1 byte: ADPCM-A effect of set 6", 0x17: "+1 byte: ADPCM-A effect of set 5",
    0x18: "+1 byte: set 0 (bitmap empty: no-op)", 0x19: "+1 byte: set 8 (bitmap empty: no-op)",
    0x1A: "+1 byte: ADPCM-A effect of set 1", 0x1B: "+1 byte: ADPCM-A effect of set 4",
    0x1C: "+1 byte: ADPCM-A effect of set 2", 0x1D: "+1 byte: ADPCM-A effect of set 7 (11-byte entries, 0296)",
    0x1E: "+1 byte: ADPCM-A effect of set 3",
}
PARAMS = {0x0A: 1, 0x0E: 1, 0x14: 2, 0x15: 1, **{p: 1 for p in PREFIX_SET}}

def w(m, a): return m[a] | m[a + 1] << 8

def bitmap(m, s):
    bm = w(m, BITMAP_PTR + 2 * s)
    return [n for n in range(256) if m[bm + (n >> 3)] & (0x80 >> (n & 7))]

def group(m, s, n):
    """0463: 2-bit channel group (0 = any of ch 3..5, 1..3 = ch 3/4/5 only)."""
    return (m[GROUP_TABLE + s * 64 + (n >> 2)] >> (2 * (n & 3))) & 3

def adpcm_entry(m, s, n):
    size = 11 if s == 7 else 6   # 0217: 6-byte entries; 0296: 11-byte entries
    a = w(m, SET_TABLE_PTR + 2 * s) + n * size
    e = m[a:a + size]
    out = dict(priority=e[0], start=(e[1] | e[2] << 8) << 8, end=((e[3] | e[4] << 8) << 8) | 0xFF,
               level_pan=e[-1], entry=a)
    if size == 11:
        # 024D/0306: repeat count (0 once start..end; FF start..loop_end then
        # loop_start..loop_end forever; k: start..loop_end, k-1 more loops,
        # then loop_end+1..end).
        out.update(repeat=e[5], loop_start=(e[6] | e[7] << 8) << 8, loop_end=((e[8] | e[9] << 8) << 8) | 0xFF)
    return out

def adpcm_bytes(e):
    """ADPCM-A bytes the channel plays for one trigger (None = endless)."""
    if e['end'] < e['start']:
        return 0
    r = e.get('repeat', 0)
    if r == 0:
        return e['end'] - e['start'] + 1
    if r == 0xFF:
        return None
    loop = e['loop_end'] - e['loop_start'] + 1
    tail = max(0, e['end'] - e['loop_end'])
    return (e['loop_end'] - e['start'] + 1) + (r - 1) * loop + tail

def catalogue(m):
    types = {}
    out = dict(source="242-m1.m1", music=[], fm_effects=[], adpcm_single=[], adpcm_prefixed=[], system={})
    for c, t in enumerate(m[TYPE_TABLE:TYPE_TABLE + 0xE0], 0x20):
        types[c] = t
    for c in range(0x20, 0x100):
        t = types[c]
        if t == 2 and w(m, MUSIC_TABLE + 2 * (c - 0x20)):
            out["music"].append(dict(code="%02X" % c, bytes=[c], song=w(m, MUSIC_TABLE + 2 * (c - 0x20))))
        elif t == 5:
            p = w(m, w(m, FM_TABLE_PTR) + 2 * (c - m[FM_BASE]))
            if p:
                out["fm_effects"].append(dict(code="%02X" % c, bytes=[c], data=p, priority=m[p + 4]))
        elif t == 3:
            n = m[w(m, ADPCM_MAP_PTR) + c - m[ADPCM_MAP_BASE]]
            e = dict(code="%02X" % c, bytes=[c], set=0, index=n)
            if n >= m[SEQ_LIMIT]:
                p = w(m, w(m, SEQ_TABLE_PTR) + 2 * (n - m[SEQ_LIMIT]))
                if not p:
                    continue
                e.update(kind="sequence", data=p, priority=m[p], group=m[p + 1] & 3)
            else:
                e.update(kind="sample", group=group(m, 0, n), **adpcm_entry(m, 0, n))
                if e["end"] < e["start"] or e["start"] == 0 and e["end"] == 0xFF:
                    e["kind"] = "empty"
            out["adpcm_single"].append(e)
    for prefix, s in sorted(PREFIX_SET.items()):
        for n in bitmap(m, s):
            e = dict(code="%02X%02X" % (prefix, n), bytes=[prefix, n], set=s, index=n, group=group(m, s, n),
                     **adpcm_entry(m, s, n))
            out["adpcm_prefixed"].append(e)
    out["system"] = {"%02X" % k: v for k, v in sorted(SYSTEM.items())}
    return out

def decode(stream):
    """Split a latch byte stream [(frame, byte)] into driver commands, with the
    parameter counts of the handlers (01AC reads one parameter byte)."""
    out, i = [], 0
    while i < len(stream):
        f, b = stream[i]
        n = PARAMS.get(b, 0) if b < 0x20 else 0
        out.append(dict(frame=f, bytes=[x for _, x in stream[i:i + 1 + n]]))
        i += 1 + n
    return out

if __name__ == "__main__":
    m = open(sys.argv[1], "rb").read()
    json.dump(catalogue(m), sys.stdout, indent=1)
    print()
