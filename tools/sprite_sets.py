#!/usr/bin/env python3
"""C-ROM tiles that each sprite set of kof98 can draw, from the 68000 program
(tools/kof98_program.py image; docs/VIDEO.md, "Precarga"). Translated from
the object sprite routine of the program:

  0x005da2  an object's set S (word +112) gives its piece table, the long at
            CPU 0x240000 + 4*S with p2 bank 1 (image 0x240000 + 4*S), and its
            animation table, the long at CPU 0x200002 + 4*S with bank 2.
  0x005f24  sprites are drawn with p2 bank 1 in the window (0x2ffffe = 1).
  0x006118  a frame entry: long offset, word w; piece = table[w & 0x3ff];
            bit 13 of w: another entry follows.
  0x00614e  piece: u8 palette add, u8 format (jump table 0x0063a8), u8
            columns, u8 rows (both 0: nothing drawn), then the format's data.
  0x0063d4.. the eleven formats (index: routine): tiles are column by column,
            a row present when its mask bit is set (masks MSB first; word
            masks for 0, 4, 5, 7, 9, byte masks for 1, 6, 8, 10; 2 and 3 have
            every row):
     0, 4  0x0063d4  long base, word masks; tiles base, base+1, ... (20 bits)
     1     0x00644a  long base, byte masks; same
     2     0x0064c0  per tile alternately (word, byte) and (byte, word): code
                     low 16 bits and a byte whose high nibble is bits 16-19
     3     0x006522  word attribute (low byte high nibble: bits 16-19), then
                     a word per tile
     5     0x006560  word masks, then format 2's stream for the present tiles
     6     0x0065e6  byte masks, aligned to a word, then format 2's stream
     7     0x006672  word attribute, word masks, a word per present tile
     8     0x0066d6  word attribute, byte masks (aligned), a word per tile
     9     0x006742  word W, word masks, a byte b per tile: code W&0xff00 | b,
                     bits 16-19 from W's low byte
     10    0x0067ae  word W, byte masks, a byte per tile, as 9
  Layout: the pieces of S, then the table of S (pointers back to them),
  ended by a long that is the address of the table of S+1 (0xffffffff after
  the last one); the pieces of S+1 follow. The tile set of
  S is every tile of every piece of its table: a superset of the frames its
  animations reach, never smaller. Bits 16-19 also take the high nibble of
  the object's attribute byte (+49 eor the entry's flips) in formats that OR
  into it: 0 in every set drawn in the captures (validated, not assumed by
  the program).

Stages (background maps, drawn by 0x0087ba/0x008882/0x007dc4):
  0x0910d4  stage = low nibble of the byte at 0x10a7ea (a5+10218); its init
            routine is the long at 0x0910ea + 4*stage (9-15: stage 0's).
  0x007b20, 0x007bba  map header at a0: word rows, word columns, word x,
            word y, then rows*columns longs (tile word, attribute word: bits
            16-19 = attribute bits 4-7).
  The maps of a stage: every `lea abs.l,a0` that reaches a call of 0x7b20 or
  0x7bba in its init code (from its entry to the next entry), whichever
  branch the variant byte 0x10a7f1 (a5+10225) takes.
Screen layouts (select, order, versus, result screens; drawn by 0x02d914):
  0x027338  called with a2 = layout, d0 = slot (object at a5+12468+256*d0,
            0x007af8), d3 = columns-1, d4 = rows-1, d5 = SCB1 address: stores
            a2 at +194, d3 at +214, d4 at +216 of the object.
  0x0119ce  copies +194 to +132 and calls 0x02d914 with d4 = (+214), d2 =
            (+216): column by column, rows of two words (tile low 16 bits,
            attribute word: bits 16-19 = its bits 4-7, the object's +48 high
            byte added to it).
  The layouts: the `lea abs.l,a2` and `moveq #n,d3` / `moveq #n,d4` before
  every `bsr.w 0x027338`, except where a2 is chosen at run time:
     0x02a7e8  0xe3b82 (set at 0x02a7b8) or 0xe3da2 (0x02a7d0)
     0x02abde  the long at 0x0e85a2 + 0x94
     0x02b888  the long at 0x0b4d24 + 4*d0, nine layouts 0x0e3fc2..0x0e4442
               (the tenth long, 0x0b4d50, is the code after the table)
  Checked against the MAME trace of frames 5300-8460: the 352 tiles written
  at 0x02d930 are all in these 27 layouts (1233 tiles).
Animated strips of a stage (drawn by 0x008906):
  0x091f52  steps the script at +194 of the object: 4-byte entries (byte
            ticks, negative: end; byte frame f, stored at +213; word offset
            o: the strip is at the offset word's address + o), the strip
            pointer at +60.
  0x008906  strip: word SCB1 address added to +112, byte columns-1, byte
            rows-1, word frame size; frame f at +6 + f*size, column by
            column, rows of two words (tile low 16 bits, attribute: bits
            16-19 = its bits 4-7).
  The scripts of a stage: every `move.l #imm,(194,a4)` or (198,a4) (the next
  script, copied to +194 at 0x091d24, 0x092442, 0x0924dc) with imm in
  0x0b0000-0x0fffff in its code (from its entry to the next entry); the
  strips are those of every entry of each script. Checked against the MAME
  trace of frames 5300-8460: the 37 tiles written at 0x00892e are stage 0's.
  Not found: the script of the stepper call at 0x092c88 (stage 8; nothing
  in the program refers to its routine at 0x092c7a).

  sprite_sets.py [--image build/prog/p68k.bin] [--out build/prog/sprite_sets.txt]
Animations: the script table of S (long at CPU 0x200002 + 4*S, bank 2),
scripts of 6-byte entries (0x005be8), frames in the frame table of S (long at
CPU 0x200002 + 4*S, bank 1, 6 bytes each, 0x005c74).

One line per set: "set S table_address pieces blocks...", "frames S
blocks..." (reachable from its scripts), "anim S script blocks...", per stage:
"stage N init_address maps blocks...", "strips N scripts blocks...",
"layout address columns rows blocks..." (1 KiB blocks of 8 tiles,
src/sprite_pack.h)."""
import argparse
from pathlib import Path

BLOCK_TILES = 8           # src/sprite_pack.h KOF_SPR_BLOCK_TILES
CODE_MASK = 0x7ffff        # 64 MiB of C-ROM: 524288 tiles (MAME masks the code to the region)

def u8(m, a): return m[a]
def u16(m, a): return int.from_bytes(m[a:a + 2], 'big')
def u32(m, a): return int.from_bytes(m[a:a + 4], 'big')

def bits(mask, nbits, rows):
    """Rows present in one column: the first `rows` bits, MSB first."""
    return [(mask >> (nbits - 1 - r)) & 1 for r in range(rows)]

def piece_tiles(m, p):
    fmt, cols, rows = m[p + 1], m[p + 2], m[p + 3]
    if cols == 0 and rows == 0:
        return []
    a = p + 4
    out = []
    if fmt in (0, 1, 4):
        base = u32(m, a); a += 4
        code = ((base >> 16) & 0xf) << 16 | (base & 0xffff)
        n = 0
        for c in range(cols):
            if fmt == 1: mask = m[a]; a += 1; nb = 8
            else: mask = u16(m, a); a += 2; nb = 16
            n += sum(bits(mask, nb, rows))
        return [(code + k) & 0xfffff for k in range(n)]
    def stream(a, count):
        """format 2's alternating (word, byte) / (byte, word) records"""
        res = []
        for k in range(count):
            if k & 1 == 0: lo = u16(m, a); hi = m[a + 2]
            else: hi = m[a]; lo = u16(m, a + 1)
            a += 3
            res.append((hi >> 4) << 16 | lo)
        return res
    if fmt == 2:
        return stream(a, cols * rows)
    if fmt == 3:
        attr = u16(m, a); a += 2
        return [((attr >> 4) & 0xf) << 16 | u16(m, a + 2 * k) for k in range(cols * rows)]
    if fmt in (5, 6):
        nb = 16 if fmt == 5 else 8
        n = 0
        for c in range(cols):
            mask = u16(m, a + 2 * c) if fmt == 5 else m[a + c]
            n += sum(bits(mask, nb, rows))
        d = a + 2 * cols if fmt == 5 else (a + cols + 1) & ~1
        return stream(d, n)
    if fmt in (7, 8, 9, 10):
        w = u16(m, a)
        nb = 16 if fmt in (7, 9) else 8
        masks = a + 2
        n = 0
        for c in range(cols):
            mask = u16(m, masks + 2 * c) if nb == 16 else m[masks + c]
            n += sum(bits(mask, nb, rows))
        if fmt == 7: d = masks + 2 * cols
        elif fmt == 8: d = (a + 3 + cols) & ~1
        elif fmt == 9: d = masks + 2 * cols
        else: d = masks + cols
        hi = ((w >> 4) & 0xf) << 16
        if fmt in (7, 8):
            return [hi | u16(m, d + 2 * k) for k in range(n)]
        return [hi | (w & 0xff00) | m[d + k] for k in range(n)]
    raise ValueError(f'piece {p:06x}: format {fmt}')

def sets(m):
    tables = []
    for s in range(64):
        t = u32(m, 0x240000 + 4 * s)
        if not 0x200000 <= t < 0x300000: break
        tables.append(t)
    out = []
    lo = 0x240000 + 4 * len(tables)                 # the pieces of a set lie between the previous table and its own
    for s, t in enumerate(tables):
        if s > 0 and t == tables[0]: break          # the list wraps to set 0
        nxt = min([x for x in tables if x > t] or [0xffffffff])
        pieces = []
        while True:
            e = u32(m, t + 4 * len(pieces))
            if not lo <= e < t: break
            pieces.append(e)
        assert e == nxt, f'set {s}: table {t:06x} ends with {e:08x}, not the next table'
        lo = t + 4 * len(pieces)
        tiles = set()
        for p in pieces:
            tiles.update(c & CODE_MASK for c in piece_tiles(m, p))
        out.append((s, t, len(pieces), tiles))
    return out

def stages(m):
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from m68k import Decoder
    d = Decoder(m)
    entries = [u32(m, 0x0910ea + 4 * k) for k in range(16)]
    uniq = sorted(set(entries))
    out = []
    for st, e in enumerate(entries):
        if st > 0 and e == entries[0]: continue
        nxt = [x for x in uniq if x > e]
        end = nxt[0] if nxt else 0x092e58          # the last init routine ends at the shared 0x092e58 call target
        a, maps, leas = e, [], []
        while a < end:
            i = d.decode(a)
            if i.op == 'lea' and i.ops[0][0] == 'absl' and i.ops[1] == ('a', 0): leas.append(i.ops[0][1])
            if i.op == 'jsr':
                if i.targets and i.targets[0] in (0x7b20, 0x7bba): maps += leas
                leas = []
            a += i.length
        tiles = set()
        for h in dict.fromkeys(maps):
            rows, cols = u16(m, h), u16(m, h + 2)
            for k in range(rows * cols):
                c = h + 8 + 4 * k
                tiles.add((u16(m, c) | (u16(m, c + 2) & 0xf0) << 12) & CODE_MASK)
        out.append((st, e, list(dict.fromkeys(maps)), tiles))
    return out

def strip_script_tiles(m, p):
    """0x091f52 / 0x008906: the tiles of every strip frame a script shows."""
    tiles = set()
    while m[p] < 0x80:
        f, h = m[p + 1], p + 2 + int.from_bytes(m[p + 2:p + 4], 'big', signed=True)
        cols, rows, size = m[h + 2] + 1, m[h + 3] + 1, u16(m, h + 4)
        d = h + 6 + f * size
        tiles.update((u16(m, d + 4 * k) | (u16(m, d + 4 * k + 2) & 0xf0) << 12) & CODE_MASK for k in range(cols * rows))
        p += 4
    return tiles

def strips(m):
    """(stage, scripts, tiles) of the animated strips of each stage."""
    entries = [u32(m, 0x0910ea + 4 * k) for k in range(16)]
    uniq = sorted(set(entries))
    out = []
    for st, e in enumerate(entries):
        if st > 0 and e == entries[0]: continue
        nxt = [x for x in uniq if x > e]
        end = nxt[0] if nxt else 0x092e58
        scripts = [u32(m, a + 2) for a in range(e, end, 2)
                   if u16(m, a) == 0x297c and u16(m, a + 6) in (194, 198) and 0x0b0000 <= u32(m, a + 2) < 0x100000]
        scripts = list(dict.fromkeys(scripts))
        tiles = set()
        for p in scripts: tiles |= strip_script_tiles(m, p)
        out.append((st, scripts, tiles))
    return out

LAYOUT_CALL = 0x027338

def layouts(m):
    """(address, columns, rows, tiles) of every layout passed to 0x027338."""
    special = {0x02a7e8: [0x0e3b82, 0x0e3da2], 0x02abde: [u32(m, 0x0e85a2 + 0x94)],
               0x02b888: [u32(m, 0x0b4d24 + 4 * i) for i in range(9)]}
    found = {}
    for c in range(0, len(m) - 4, 2):
        if u16(m, c) != 0x6100 or c + 2 + int.from_bytes(m[c + 2:c + 4], 'big', signed=True) != LAYOUT_CALL: continue
        a2 = d3 = d4 = None
        p = c - 2
        while None in (a2, d3, d4) and p > c - 0x40:
            w = u16(m, p)
            if w == 0x45f9 and a2 is None: a2 = [u32(m, p + 2)]
            if w >> 8 == 0x76 and d3 is None: d3 = w & 0xff
            if w >> 8 == 0x78 and d4 is None: d4 = w & 0xff
            p -= 2
        if c in special: a2 = special[c]
        for h in a2: found[(h, d3 + 1, d4 + 1)] = None
    out = []
    for h, cols, rows in found:
        tiles = {(u16(m, h + 4 * k) | (u16(m, h + 4 * k + 2) & 0xf0) << 12) & CODE_MASK for k in range(cols * rows)}
        out.append((h, cols, rows, tiles))
    return sorted(out)

B2 = 0x100000   # p2 bank 2 in the CPU window 0x200000: image = CPU + 0x100000

def anim_scripts(m, S):
    """0x005da2: the script table of S is the long at CPU 0x200002 + 4*S with
    bank 2; its entries (CPU addresses, bank 2) run to the next set's table."""
    t = u32(m, 0x300002 + 4 * S) + B2
    nxt = u32(m, 0x300002 + 4 * (S + 1)) + B2 if u32(m, 0x300002 + 4 * (S + 1)) != 0xffffffff else None
    out = []
    while (nxt is None or t + 4 * len(out) < nxt):
        p = u32(m, t + 4 * len(out))
        if not 0x200000 <= p < 0x300000: break
        out.append(p + B2)
    return out

def script_frames(m, p):
    """0x005be8: 6-byte entries; byte 0 >= 0: show frame (word +2) for that
    many ticks; 0xff restart, 0xfe hold (both end the script); 0xfd hit box,
    0xfc sound, 0xfb move, 0xfa spawn (0x005c28 table): skipped."""
    frames = []
    while True:
        b = m[p]
        if b < 0x80: frames.append(u16(m, p + 2))
        elif b in (0xff, 0xfe): return frames
        elif b not in (0xfd, 0xfc, 0xfb, 0xfa): raise ValueError(f'script {p:06x}: command {b:02x}')
        p += 6

def frame_pieces(m, S, k):
    """0x005c74: frame k of S is at the long at CPU 0x200002 + 4*S (bank 1)
    + 6*k; entries (long, word) while bit 13 of the word (0x006118)."""
    a = u32(m, 0x200002 + 4 * S) + 6 * k
    out = []
    while True:
        w = u16(m, a + 4); out.append(w & 0x3ff)
        if not w & 0x2000: return out
        a += 6

def anim_blocks(m, S, table):
    """Blocks of each script of S (by script number; animation a of an object
    is script word[a] of the word table at the long 0x0b9536 + 4*S)."""
    cache = {}
    res = []
    for p in anim_scripts(m, S):
        bl = set()
        for k in set(script_frames(m, p)):
            for idx in frame_pieces(m, S, k):
                if idx not in cache:
                    cache[idx] = {c // BLOCK_TILES for c in piece_tiles(m, u32(m, table + 4 * idx))}
                bl |= cache[idx]
        res.append(sorted(bl))
    return res

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--image', type=Path, default=Path('build/prog/p68k.bin'))
    ap.add_argument('--out', type=Path, default=Path('build/prog/sprite_sets.txt'))
    a = ap.parse_args()
    m = a.image.read_bytes()
    lines = []
    for s, t, n, tiles in sets(m):
        blocks = sorted({c // BLOCK_TILES for c in tiles})
        lines.append(f'set {s} {t:06x} {n} ' + ' '.join(map(str, blocks)))
        print(f'set {s:2d} table {t:06x}: {n} pieces, {len(tiles)} tiles, {len(blocks)} blocks')
    for s, t, n, tiles in sets(m):
        per = anim_blocks(m, s, t)
        allb = sorted(set().union(*map(set, per)))
        lines.append(f'frames {s} ' + ' '.join(map(str, allb)))
        for k, bl in enumerate(per):
            if bl: lines.append(f'anim {s} {k} ' + ' '.join(map(str, bl)))
        print(f'set {s:2d}: {len(per)} scripts, {len(allb)} blocks reachable from them, at most {max(map(len, per))} in one')
    for st, e, maps, tiles in stages(m):
        blocks = sorted({c // BLOCK_TILES for c in tiles})
        lines.append(f'stage {st} {e:06x} {len(maps)} ' + ' '.join(map(str, blocks)))
        print(f'stage {st}: init {e:06x}, {len(maps)} maps, {len(tiles)} tiles, {len(blocks)} blocks')
    for st, scripts, tiles in strips(m):
        blocks = sorted({c // BLOCK_TILES for c in tiles})
        lines.append(f'strips {st} {len(scripts)} ' + ' '.join(map(str, blocks)))
        print(f'stage {st}: {len(scripts)} strip scripts, {len(tiles)} tiles, {len(blocks)} blocks')
    for h, cols, rows, tiles in layouts(m):
        blocks = sorted({c // BLOCK_TILES for c in tiles})
        lines.append(f'layout {h:06x} {cols} {rows} ' + ' '.join(map(str, blocks)))
        print(f'layout {h:06x}: {cols}x{rows}, {len(tiles)} tiles, {len(blocks)} blocks')
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_text('\n'.join(lines) + '\n')

if __name__ == '__main__':
    main()
