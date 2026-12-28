#!/usr/bin/env python3
"""tools/patch_colour_sets.py IN.z64 OUT.z64: a delivered P1 cartridge whose kof_main.c set colour_table_sets = 1, with 2 sets instead (the
fix of wip/colour-bosses), and nothing else: the program (one LZ4 block in the ELF, libdragon's level 1) is decompressed, the store just before
the call of colour_init found and made a NOP in the block (the variable keeps colour.c's own 2), and the result decompressed again: only that
instruction differs."""
import struct, sys
def unlz4(s):
    o = bytearray(); src = []; i = 0          # src: each output byte's literal position in s (matches: that of their origin)
    while True:
        t = s[i]; i += 1; n = t >> 4
        if n == 15:
            while True:
                b = s[i]; i += 1; n += b
                if b != 255: break
        o += s[i:i + n]; src.extend(range(i, i + n)); i += n
        if i >= len(s): return o, src
        d = s[i] | s[i + 1] << 8; i += 2; m = (t & 15) + 4
        if t & 15 == 15:
            while True:
                b = s[i]; i += 1; m += b
                if b != 255: break
        if not 0 < d <= len(o): raise SystemExit('not an LZ4 block at %#x' % i)
        for _ in range(m): o.append(o[-d]); src.append(src[-d])
def main():
    d = bytearray(open(sys.argv[1], 'rb').read()); e = d.find(b'\x7fELF'); n = struct.unpack_from('>H', d, e + 0x2c)[0]; ph = struct.unpack_from('>I', d, e + 0x1c)[0]
    segs = [struct.unpack_from('>8I', d, e + ph + 32 * k) for k in range(n)]
    s = [q for q in segs if q[0] == 1 and q[6] & 0x1000 and q[4] > 0x10000]; assert len(s) == 1, 'program segment'
    off, va, size, msz = e + s[0][1], s[0][3], s[0][4], s[0][5]
    o, src = unlz4(bytes(d[off:off + size])); print('program %#x bytes at %#x (memory %#x)' % (len(o), va, msz))
    w = struct.unpack('>%dI' % (len(o) // 4), o[:len(o) & ~3])
    # colour_init(lut): a register stored (sw) within the 12 instructions before a call, to a word that holds 2 (colour.c's own
    # value, in .data) and that the called function reads in its first 40
    hits = []
    sx = lambda v: (v & 0xffff) - ((v & 0x8000) << 1)
    gp = {((w[i] & 0xffff) << 16) + sx(w[k]) & 0xffffffff for i in range(len(w) - 8) if w[i] >> 16 == 0x3c1c for k in range(i + 1, i + 8) if w[k] >> 16 == 0x279c}
    print('gp', [hex(g) for g in gp]); assert len(gp) == 1; gp = gp.pop()
    def addr(i, reg, imm):                     # gp's, or lui (and addiu) of reg before i
        if reg == 28: return gp + imm
        a = imm
        for j in range(i - 1, max(i - 40, -1), -1):
            x = w[j]
            if x >> 26 == 9 and (x >> 16 & 31) == reg and (x >> 21 & 31) == reg: a += sx(x)
            elif x >> 26 == 15 and (x >> 16 & 31) == reg: return (((x & 0xffff) << 16) + a) & 0xffffffff
        return None
    for i, x in enumerate(w):
        if x >> 26 != 3: continue
        for j in list(range(max(0, i - 12), i)) + [i + 1]:
            if j >= len(w): continue
            y = w[j]
            if y >> 26 != 43: continue
            a = addr(j, y >> 21 & 31, sx(y))
            if a is None or not va <= a < va + len(o) - 3 or w[(a - va) >> 2] != 2: continue
            k = j
            f = ((x & 0x3ffffff) << 2 | 0x80000000) - va >> 2
            if 0 <= f < len(w) - 40 and any(w[q] >> 26 == 35 and addr(q, w[q] >> 21 & 31, sx(w[q])) == a for q in range(f, f + 40)): hits.append((k, i, a))
    hits = sorted(set(hits)); print('found:', ['store at %#x, call at %#x, variable %#x' % (va + 4 * k, va + 4 * i, a) for k, i, a in hits])
    assert len({k for k, _, _ in hits}) == 1, 'one place expected'
    at = hits[0][0] * 4; d2 = bytearray(d)
    for q in range(at, at + 4): d2[off + src[q]] = 0
    o2, _ = unlz4(bytes(d2[off:off + size])); diff = [i for i in range(len(o)) if o[i] != o2[i]]
    print('bytes of the program changed:', [hex(va + i) for i in diff]); assert set(diff) <= set(range(at, at + 4)) and o2[at:at + 4] == bytes(4), 'other bytes share those literals'
    open(sys.argv[2], 'wb').write(d2); print('written', sys.argv[2])
main()
