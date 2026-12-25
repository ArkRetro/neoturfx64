#!/usr/bin/env python3
"""tools/turf_raster.py CAPTURE PAIRS INPUTS DSW REPLIES: IRQ2's VRAM writes of turfmast's logic without time (p1boot P1_IRQ2W)
against those of the capture's video frames (frames_video.tar.xz, their writes during the picture): the same words
in the same order, and how many lines later or earlier each one is."""
import collections, os, subprocess, sys, tarfile, tempfile, struct
sys.path.insert(0, __file__.rsplit('/', 1)[0])
from build_romfs import read_state
cap, pairs, inputs, dsw, rep = sys.argv[1:6]
P = {n: j for j, n in (map(int, l.split()) for l in open(pairs))}
tmp = tempfile.mktemp()
subprocess.run(['build/p1/p1boot', 'build/prog/p68k.bin', 'build/rom/sp-s2.sp1', inputs, str(max(P.values()) + 2)],
               env=dict(os.environ, P1_DSW=dsw, P1_REPLY=rep, P1_IRQ2W=tmp), stderr=subprocess.DEVNULL)
mine = collections.defaultdict(list)
for l in open(tmp): j, ln, a, d, *_ = l.split(); mine[int(j)].append((int(ln), int(a, 16), int(d, 16)))
os.unlink(tmp)
with tarfile.open(cap + '/frames_video.tar.xz') as t:
    for m in sorted(t, key=lambda m: m.name):
        F = int(m.name.split('_')[1][:-4]); d = t.extractfile(m).read()
        _, o = read_state(d, 8); _, o = read_state(d, o); n, = struct.unpack_from('>I', d, o); o += 4
        w = [struct.unpack_from('>hHBHHH', d, o + 11 * i) for i in range(n)]
        ref = [(l, a, v) for l, h, k, a, v, _ in w if k == 1 and a in (0x8001, 0x8201, 0x8401)]
        ref = [x for x in ref if x[0] >= 0]   # (before the picture: IRQ1's)
        for off in (221, 220):   # (the frame ends at interrupt F - 220: the VBlank after its step's)
            if F - off not in P: print(f'frame {F}: interrupt {F - off} not a step\'s'); continue
            j = P[F - off] + 1; q = [x for x in mine[j] if x[1] in (0x8001, 0x8201, 0x8401)]
            ra = [x for x in ref]; k = 0
            # the capture's IRQ1 writes to the same words come before its picture: from the end backwards
            a, b = [x[1:] for x in q], [x[1:] for x in ra][-len(q):] if q else []
            if not q and ref: k = len(ref); continue
            if a == b:
                dl = collections.Counter(x[0] - y[0] for x, y in zip(q, ra[-len(q):] if q else []))
                print(f'frame {F}: VBlank {j}, {len(q)} writes the same, lines later here {dict(dl)}'); break
        else:
            if F - 221 in P: print(f'frame {F}: differ: {len(q)} here, {len(ra)} there', q[:3], ra[-len(q):][:3], q[-2:], ra[-2:])
