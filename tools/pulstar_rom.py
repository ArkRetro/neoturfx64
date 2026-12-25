#!/usr/bin/env python3
"""Pulstar P ROM analysis (docs/PULSTAR_ROM.md): checks the user's pulstar.zip / neogeo.zip by SHA-1 (MAME 0.264's
-listxml), builds the 68000-order images build/prog/pulstar_68k.bin (p1 + sp2) and build/rom/sp-s2.be (never in git)
and prints: vectors, the cartridge header, the soft DIP tables of every region with the one the euro BIOS picks
(0x116 + 4 x the byte at 0xc00401), the bank-select writes (absolute references to 0x2ffff0-0x2fffff), the BIOS
entry points the cartridge calls and the BIOS RAM variables (0x10fd80-0x10fdff) it references.
  pulstar_rom.py [ROM_DIR]   (default /home/user/roms)"""
import collections, hashlib, sys, zipfile
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
from m68k import Decoder

SHA1 = {'089-p1.p1': 'b864d0ec4184b785569ddbf67c2115b5ab86ee3e', '089-p2.sp2': 'fc5da2821a5072f2b78245fc59b6e3eeef116d16',
        'sp-s2.sp1': '4f5ed7105b7128794654ce82b51723e16e389543'}


def swap(b):
    o = bytearray(len(b)); o[0::2] = b[1::2]; o[1::2] = b[0::2]; return bytes(o)


def load(rd):
    z = zipfile.ZipFile(rd / 'pulstar.zip'); zb = zipfile.ZipFile(rd / 'neogeo.zip')
    f = {n: z.read(n) for n in ('089-p1.p1', '089-p2.sp2')}; f['sp-s2.sp1'] = zb.read('sp-s2.sp1')
    for n, h in SHA1.items():
        assert hashlib.sha1(f[n]).hexdigest() == h, f'{n}: SHA-1 differs from MAME 0.264'
    img = swap(f['089-p1.p1'] + f['089-p2.sp2']); bios = swap(f['sp-s2.sp1'])
    (ROOT / 'build/prog').mkdir(parents=True, exist_ok=True); (ROOT / 'build/rom').mkdir(parents=True, exist_ok=True)
    (ROOT / 'build/prog/pulstar_68k.bin').write_bytes(img); (ROOT / 'build/rom/sp-s2.be').write_bytes(bios)
    return img, bios


def L(b, a): return int.from_bytes(b[a:a + 4], 'big')
def W(b, a): return int.from_bytes(b[a:a + 2], 'big')


def softdip(img, p):
    name = img[p:p + 16].decode('latin1')
    t = [W(img, p + 0x10), W(img, p + 0x12)]; c = [img[p + 0x14], img[p + 0x15]]; opts = img[p + 0x16:p + 0x20]
    print(f'  0x{p:06x} name {name!r} times {[hex(x) for x in t]} counts {[hex(x) for x in c]} options {opts.hex(" ")}')
    q = p + 0x20
    def txt():
        nonlocal q
        s = img[q:q + 12]; q += 12
        return s.decode('ascii') if all(32 <= x < 127 for x in s) else s.hex(' ')
    for x in t:
        if x != 0xffff: print(f'    time {txt()!r} {x:04x}')
    for x in c:
        if x != 0xff: print(f'    count {txt()!r} {x}')
    for i, o in enumerate(opts):
        if o == 0: continue
        title = txt(); vals = [txt() for _ in range(o & 15)]
        print(f'    option {i + 1}: {title!r} default {o >> 4} = {vals[o >> 4]!r} of {vals}')
    print(f'    ends at 0x{q:06x}')


def main():
    rd = Path(sys.argv[1] if len(sys.argv) > 1 else '/home/user/roms')
    img, bios = load(rd)
    print('vectors:', ' '.join(f'{n}:{L(img, 4 * n):06x}' for n in range(32)))
    h = 0x100
    print(f'header {img[h:h + 7]!r} {img[h + 7]:02x}; NGH {W(img, 0x108):04x}; 0x10a {L(img, 0x10a):08x}; '
          f'0x10e {L(img, 0x10e):08x}; 0x112 {W(img, 0x112):04x}; 0x114 {img[0x114]:02x}; 0x115 {img[0x115]:02x}')
    regions = ['Japan', 'USA', 'Europe']
    for i, r in enumerate(regions):
        print(f'soft DIP {r}: 0x{0x116 + 4 * i:x} -> 0x{L(img, 0x116 + 4 * i):06x}')
    for off in (0x122, 0x128, 0x12e, 0x134):
        print(f'entry 0x{off:x}: {Decoder(img).decode(off).text()}')
    reg = bios[0x401]
    print(f'BIOS byte 0xc00401 = {reg} ({regions[reg] if reg < 3 else "?"}): table 0x{L(img, 0x116 + 4 * reg):06x}')
    for p in sorted({L(img, 0x116 + 4 * i) for i in range(3)}):
        softdip(img, p)
    print('bank-select references (absolute 0x2ffff0-0x2fffff):')
    d = Decoder(img)
    for i in range(0, len(img) - 4, 2):
        if 0x2ffff0 <= L(img, i) <= 0x2fffff:
            for back in (2, 4):
                try:
                    ins = d.decode(i - back)
                except ValueError:
                    continue
                if any(o[0] == 'absl' and 0x2ffff0 <= o[1] <= 0x2fffff for o in ins.ops):
                    print('  ', ins); break
    print('bank table 0xc4c6 (by object byte 31):', [W(img, 0xc4c6 + 2 * k) for k in range(18)])
    print('pointer table 0xb0002:', [hex(L(img, 0xb0002 + 4 * k)) for k in range(17)])
    c = collections.Counter(); w = collections.defaultdict(list)
    for i in range(0, len(img) - 6, 2):
        op = W(img, i)
        if op in (0x4eb9, 0x4ef9) and 0xc00000 <= L(img, i + 2) < 0xc20000:
            k = ('jsr' if op == 0x4eb9 else 'jmp', L(img, i + 2)); c[k] += 1; w[k].append(i)
    print('BIOS calls:')
    for k in sorted(c, key=lambda k: k[1]):
        print(f'  {k[0]} {k[1]:06x} x{c[k]}: {" ".join(hex(x) for x in w[k])}')
    c = collections.Counter(); w = collections.defaultdict(list)
    for i in range(0, len(img) - 4, 2):
        v = L(img, i)
        if 0x10fd80 <= v <= 0x10fdff: c[v] += 1; w[v].append(i - 2)
    print('BIOS RAM references (absolute long; address of the word before the operand):')
    for v in sorted(c):
        print(f'  {v:06x} x{c[v]}: {" ".join(hex(x) for x in w[v][:8])}')


if __name__ == '__main__':
    main()
