#!/usr/bin/env python3
"""tools/turf_vram.py CAPTURE PAIRS INPUTS DSW [REPLIES]: the VRAM (below 0x8600) and the palette bank shown of turfmast's logic
without time (p1boot) against MAME's in the capture's video frames (frames_video.tar.xz, tools/mame/capture_video.lua:
the state at the end of the picture before). PAIRS: tools/turf_cmp.py --pairs. A frame F's state is the one at the
interrupt n = F - OFF; OFF from the frame with the fewest differences, the same for all."""
import os, struct, subprocess, sys, tarfile, tempfile
sys.path.insert(0, __file__.rsplit('/', 1)[0])
from build_romfs import read_state
cap, pairs, inputs, dsw = sys.argv[1:5]
P = {n: j for j, n in (map(int, l.split()) for l in open(pairs))}
fr = {}
with tarfile.open(cap + '/frames_video.tar.xz') as t:
    for m in t: fr[int(m.name.split('_')[1][:-4])] = read_state(t.extractfile(m).read(), 8)[0]
off = [int(x) for x in os.environ.get('OFF', '218,219,220').split(',')]
want = sorted({P[f - o] for f in fr for o in off if f - o in P})
tmp = tempfile.mkdtemp(); env = dict(os.environ, P1_DSW=dsw, P1_VID=tmp + '/v', P1_VDUMP=','.join(map(str, want)))
if len(sys.argv) > 5: env['P1_REPLY'] = sys.argv[5]
subprocess.run(['build/p1/p1boot', 'build/prog/p68k.bin', 'build/rom/sp-s2.sp1', inputs, str(max(want) + 1)], env=env, stderr=subprocess.DEVNULL)
for f in sorted(fr):
    ref = struct.unpack('>34816H', fr[f]['vram']); out = []
    for o in off:
        if f - o not in P: out.append(f'{o}: not a step\'s'); continue
        d = open(f'{tmp}/v.{P[f - o]}', 'rb').read(); v = struct.unpack_from('<34816H', d); pal = struct.unpack_from('<4096H', d, 0x11000)
        dv = [a for a in range(0x8600) if v[a] != ref[a]]; dp = [a for a in range(4096) if pal[a] != fr[f]['pal'][a]]
        out.append(f'{o}: VRAM {len(dv)} {[(hex(a), hex(v[a]), hex(ref[a])) for a in dv[:3]] if dv else ""} palette {len(dp)} {[hex(a) for a in dp[:3]] if dp else ""}')
    print(f'frame {f}:', ' | '.join(out))
subprocess.run(['rm', '-r', tmp])
