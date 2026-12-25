# p2_mkpics.py CAP FRAMES... (env P2PICS=ROOT, PERIOD=IRQ2 counter): for each MAME picture of CAP, two frames for
# tools/p2_pics.c: NAME_mame (MAME's start and writes: the renderer's control) and NAME_p2 (what P2 draws: the state
# after the step, with the IRQ2 handler's palette words at the lines of src/native/p1hw.c p1_irq2_late)
import sys, tarfile, struct, zlib
from pathlib import Path
sys.path.insert(0, '/home/user/pul-a/tools')
from build_romfs import read_state, rgb_rows, lut_table, pen_rgb
S = Path(__import__('os').environ['P2PICS'])   # the p2_pics root
PERIOD = int(__import__('os').environ.get('PERIOD', '0'), 0)
cap = Path(sys.argv[1]); want = set(int(x) for x in sys.argv[2:]); lut = lut_table(); names = []
with tarfile.open(cap / 'frames_video.tar.xz') as t:
    for m in t:
        if not m.name.endswith('.bin') or int(Path(m.name).stem[6:]) not in want: continue
        d = t.extractfile(m).read(); base, o = read_state(d, 8); final, o = read_state(d, o)
        n, = struct.unpack_from('>I', d, o); o += 4
        writes = [struct.unpack_from('>hHBHHH', d, o + 11 * i) for i in range(n)]; o += 11 * n
        o += 4; px = d[o:o + 320 * 224 * 4]; rgb = rgb_rows(px)
        found = [(b, sh) for b in (0, 1) for sh in (0, 1) if all(final['pens'][sh * 0x2000 + b * 0x1000 + i] == pen_rgb(final['pal'][i], lut, sh) for i in range(4096))]
        shadow = found[0][1]
        ws = [w for w in writes if w[2] in (1, 2, 3)]
        log = b''.join(struct.pack('>hBBHH', line, kind, 0, addr, data) for line, hpos, kind, addr, data, mask in ws)
        nm = f'{cap.name}-{Path(m.name).stem[6:]}'
        # P2 (src/native/p1hw.c p1_irq2_late): the IRQ2 handler's palette words at DPV + k period + 354 + 4 per word
        pw = [w for w in writes if w[2] == 2 and w[0] >= 16]; p2w = [w for w in writes if w[2] == 2 and w[0] < 16]
        k = 0; i = 0
        while i < len(pw) and PERIOD:
            k += 1; t0 = 572 + k * 2 * (PERIOD + 1) + 354
            grp = []; ln0 = pw[i][0]
            while i < len(pw) and pw[i][0] <= ln0 + 1 and len(grp) < 16: grp.append(pw[i]); i += 1
            for j, w in enumerate(grp):
                line = 240 + (t0 + 4 * j) // 768; line = line - 264 if line >= 264 else line
                p2w.append((line,) + w[1:])
        p2w.sort(key=lambda w: w[0])
        log2 = b''.join(struct.pack('>hBBHH', line, kind, 0, addr, data) for line, hpos, kind, addr, data, mask in p2w)
        base2 = dict(final); base2['pal'] = base['pal']
        print(nm, 'MAME irq2 lines', sorted(set(w[0] for w in pw)), 'P2', sorted(set(w[0] for w in p2w if w[0] >= 16)))
        for tag, st, lg, nw in (('mame', base, log, len(ws)), ('p2', base2 if PERIOD else final, log2 if PERIOD else b'', len(p2w) if PERIOD else 0)):
            regs = bytes([base['fixsrc'], final['aac'], 1 if base['aad'] else 0, shadow])
            (S / 'romfs/frames' / f'{nm}_{tag}.kfr').write_bytes(b'KFRM' + struct.pack('>I', 0) + st['vram'] + struct.pack('>4096H', *st['pal']) + regs + struct.pack('>II', zlib.crc32(rgb), nw) + lg)
            (S / 'build/expected' / f'{nm}_{tag}.rgb').write_bytes(rgb); names.append(f'{nm}_{tag}')
with open(S / 'romfs/frames.txt', 'a') as f: f.write(''.join(x + '\n' for x in names))
