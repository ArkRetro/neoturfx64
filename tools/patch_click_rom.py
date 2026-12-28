#!/usr/bin/env python3
"""tools/patch_click_rom.py IN.z64 OUT.z64 OLD_MIXER.o NEW_MIXER.o SAMPLEBUFFER.o: a delivered P1 cartridge with libdragon's
waveform_read replaced by the one of tools/patch_mixer.py (the click at a sound's end), and nothing else of the program changed.
OLD_MIXER.o is the mixer as that cartridge had it (its flags, -O2), whose waveform_read must be the program's instruction by
instruction; NEW_MIXER.o the new one with -Os and waveform_wrap_wpos inline, which must fit the old one's place (32-byte aligned).
The program is one LZ4 block: the sequences around the change are kept, the ones in it are made again, and the block is
decompressed again and compared. The segment keeps its last byte in memory, and the decompression in place is simulated."""
import struct, sys, subprocess
B = '/workspace/toolchains/package/opt/libdragon/bin/mips64-elf-'
BASE = 0x80000400
def unlz4(s):
    o = bytearray(); i = 0; seqs = []
    while True:
        st = i; op = len(o); t = s[i]; i += 1; n = t >> 4
        if n == 15:
            while True:
                b = s[i]; i += 1; n += b
                if b != 255: break
        o += s[i:i + n]; i += n
        if i >= len(s): seqs.append((op, n, 0, 0)); return o, seqs
        d = s[i] | s[i + 1] << 8; i += 2; m = (t & 15) + 4
        if t & 15 == 15:
            while True:
                b = s[i]; i += 1; m += b
                if b != 255: break
        if not 0 < d <= len(o): raise SystemExit('not an LZ4 block at %#x' % i)
        for _ in range(m): o.append(o[-d])
        seqs.append((op, n, d, m))
def ext(n):
    r = bytearray()
    while n >= 255: r.append(255); n -= 255
    r.append(n); return bytes(r)
def enc(lit, d, m):
    n = len(lit); a = min(n, 15); b = min(m - 4, 15) if d else 0
    r = bytes([a << 4 | b]) + (ext(n - 15) if a == 15 else b'') + bytes(lit)
    return r + (struct.pack('<H', d) + (ext(m - 19) if b == 15 else b'') if d else b'')
def elf_fn(path, name):
    """a function's bytes, its relocations [(offset, type, symbol name, text of the string if it is one)]"""
    d = open(path, 'rb').read(); u = lambda f, o: struct.unpack_from('>' + f, d, o)
    assert d[:5] == b'\x7fELF\x01'; shoff, = u('I', 32); shn, shstr = u('HH', 48)
    S = [u('10I', shoff + 40 * i) for i in range(shn)]
    z = lambda o: d[o:d.index(b'\0', o)]
    sym = next(s for s in S if s[1] == 2); st = S[sym[6]][4]
    syms = [u('IIIBBH', sym[4] + 16 * i) for i in range(sym[5] // 16)]
    k = next(i for i, s in enumerate(syms) if z(st + s[0]) == name.encode()); f = syms[k]; sec = S[f[5]]; assert f[1] == 0
    code = bytearray(d[sec[4]:sec[4] + f[2]]); rel = next((s for s in S if s[1] == 9 and s[7] == f[5]), None); out = []; hi = {}
    for i in range(rel[5] // 8 if rel else 0):
        o, info = u('II', rel[4] + 8 * i); s = syms[info >> 8]; t = info & 255; nm = z(st + s[0]).decode()
        w, = struct.unpack_from('>I', code, o); txt = None
        if t == 4 and s[3] & 15 == 3 and s[5]: nm = z(S[shstr][4] + S[s[5]][0]).decode()   # (a section's symbol)
        if t in (5, 6): sc = S[s[5]]; assert (w & 0xffff) == 0, 'an addend'; txt = z(sc[4] + s[1]); txt = b'FILE' if txt.endswith(b'.c') else txt   # (the assert's __FILE__: the build's path)
        out.append((o, t, nm, txt))
    return bytes(code), out
def mask(code, rel):
    w = list(struct.unpack('>%dI' % (len(code) // 4), code)); m = [0xffffffff] * len(w)
    for o, t, _, _ in rel: m[o // 4] = 0xfc000000 if t == 4 else 0xffff0000
    return w, m
def find(w, prog, name):
    c, r = elf_fn(*name); f, m = mask(c, r); n = len(f)
    h = [i for i in range(0, len(prog) - n, 8) if prog[i] == f[0] and all(prog[i + k] & m[k] == f[k] & m[k] for k in range(n))]
    assert len(h) == 1, '%s: %d places' % (name[1], len(h)); return h[0] * 4, c, r
def main():
    inp, outp, oldo, newo, sbo = sys.argv[1:]; d = bytearray(open(inp, 'rb').read()); e = d.find(b'\x7fELF')
    n, = struct.unpack_from('>H', d, e + 0x2c); ph, = struct.unpack_from('>I', d, e + 0x1c)
    idx = [k for k in range(n) if (lambda q: q[0] == 1 and q[6] & 0x1000 and q[4] > 0x10000)(struct.unpack_from('>8I', d, e + ph + 32 * k))]; assert len(idx) == 1
    hdr = e + ph + 32 * idx[0]; s = struct.unpack_from('>8I', d, hdr); off, size = e + s[1], s[4]; assert s[3] == BASE
    prog, seqs = unlz4(bytes(d[off:off + size])); w = struct.unpack('>%dI' % (len(prog) // 4), prog[:len(prog) & ~3])
    at, oc, orl = find(None, w, (oldo, 'waveform_read')); disc, _, _ = find(None, w, (sbo, 'samplebuffer_discard')); assert at % 32 == 0
    # the program's address of each symbol and string, from the old function's own instructions
    addr = {'samplebuffer_discard': BASE + disc}; strs = {}; hi = {}
    for o, t, nm, txt in orl:
        x = w[(at + o) // 4]
        if t == 4: addr[nm] = 0x80000000 | (x & 0x3ffffff) << 2
        elif t == 5: hi[nm] = (x & 0xffff) << 16
    for o, t, nm, txt in orl:
        if t == 6:
            lo = w[(at + o) // 4] & 0xffff; a = hi[nm] + lo - ((lo & 0x8000) << 1); strs[txt] = a
            g = bytes(prog[a - BASE:prog.index(b'\0', a - BASE)]); assert g == txt or txt == b'FILE' and g.endswith(b'.c') and b'mixer' in g, 'a string: %r, %r' % (g, txt)
    room = (len(oc) + 31) & ~31; assert not any(prog[at + len(oc):at + room])
    nc, nrl = elf_fn(newo, 'waveform_read'); assert len(nc) <= room, 'it does not fit: %d in %d' % (len(nc), room); new = bytearray(nc.ljust(room, b'\0'))
    for o, t, nm, txt in nrl:
        x, = struct.unpack_from('>I', new, o)
        if t == 4: x = x & 0xfc000000 | addr[nm] >> 2 & 0x3ffffff
        elif t == 5: x = x & 0xffff0000 | (strs[txt] + 0x8000) >> 16 & 0xffff
        else: x = x & 0xffff0000 | strs[txt] & 0xffff
        struct.pack_into('>I', new, o, x)
    want = bytearray(prog); want[at:at + room] = new
    print('waveform_read at %#x: %d bytes, now %d of %d; %s' % (BASE + at, len(oc), len(nc), room, {k: hex(v) for k, v in addr.items()}))
    # later matches that copied from the changed bytes must not: the optimal parse from the change's start to the last of them
    a = next(i for i, q in enumerate(seqs) if q[0] + q[1] + q[3] > at); b = a
    for i in range(a, len(seqs)):
        o, l, dd, m = seqs[i]
        if o < at + room or (dd and want[o + l:o + l + m] != bytes(want[o + l - dd:o + l - dd + m] if m <= dd else (want[o + l - dd:o + l] * (m // dd + 1))[:m])): b = i
    def cut(lo, hi):                          # want[lo:hi] as sequences, the last with its literals joined to the next
        W = 8192; N = hi - lo; tab = {}
        for p in range(max(0, lo - W), hi - 3): tab.setdefault(bytes(want[p:p + 4]), []).append(p)
        best = [None] * N
        for i in range(N - 3):
            p = lo + i; bl = 0; bd = 0
            for q in reversed(tab[bytes(want[p:p + 4])]):
                if q >= p: continue
                if p - q > W: break
                k = 4
                while k < N - i and want[q + k] == want[p + k]: k += 1
                if k > bl: bl, bd = k, p - q
            if bl: best[i] = (bl, bd)
        INF = 1 << 30; cost = [0] * (N + 1); ch = [None] * (N + 1)      # (a literal 1; a match 3 and its length's bytes)
        for i in range(N - 1, -1, -1):
            cost[i] = cost[i + 1] + 1
            if best[i]:
                for k in range(4, best[i][0] + 1):
                    c = 3 + (0 if k < 19 else 1 + (k - 19) // 255) + cost[i + k]
                    if c < cost[i]: cost[i] = c; ch[i] = (k, best[i][1])
        r = []; i = 0; l0 = 0
        while i < N:
            if ch[i]: r.append((lo + l0, i - l0, ch[i][1], ch[i][0])); i += ch[i][0]; l0 = i
            else: i += 1
        return r, lo + l0
    # from the change, wider until the block is no longer than it was (the parse is a little better than the compressor's)
    A, Z = a, b
    while True:
        r, tail = cut(seqs[A][0], seqs[Z + 1][0]); o, l, dd, m = seqs[Z + 1]; q = seqs[:A] + r + [(tail, l + o - tail, dd, m)] + seqs[Z + 2:]
        blk = b''.join(enc(want[x[0]:x[0] + x[1]], x[2], x[3]) for x in q); print('sequences %d-%d made again: block %d -> %d bytes' % (A, Z, size, len(blk)))
        if len(blk) <= size: break
        A = max(0, A - 1500); Z = min(len(seqs) - 3, Z + 1500)
    got, _ = unlz4(blk); assert got == want
    def lead(sq, end, sz):                    # the least distance of the reading over the writing, in place
        i = 0; lo = 1 << 30; start = end - sz
        for o, l, dd, m in sq:
            i += len(enc(want[o:o + l], dd, m)); lo = min(lo, start + i - (o + l + m)) if i < sz else lo
        return lo
    end = s[2] + size - BASE; k = (size - len(blk)) & ~7; va = s[2] + k
    print('in place, the least lead: %d before, %d now' % (lead(seqs, end, size), lead(q, va + len(blk) - BASE, len(blk))))
    struct.pack_into('>I', d, hdr + 8, va); struct.pack_into('>I', d, hdr + 16, len(blk)); d[off:off + size] = blk.ljust(size, b'\0')
    open(outp, 'wb').write(d); i = open(inp, 'rb').read(); print('cartridge bytes changed:', sum(x != y for x, y in zip(i, d)), 'from %#x to %#x' % (next(k for k in range(len(d)) if i[k] != d[k]), off + size))
main()
