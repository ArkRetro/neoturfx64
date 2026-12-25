#!/usr/bin/env python3
"""tools/turf_vb.py CAPTURE INPUTS DSW [FROM TO] [--show N] [--replies]: turfmast's code without time (p1boot, from power-on) against
a MAME capture VBlank by VBlank, not step by step: VBlank j here is the capture's interrupt j + 4 (chain_boot,
chain_hole1), also inside the steps that take more than one (docs/TURFMAST_NATIVO.md, "Los pasos largos"). INPUTS: the capture's
(MAME frames; frame F is interrupt F - 220). At each IRQ1's entry: the work RAM (all of it but the stack below A7), the instruction
the interrupt came at, and from vidirq.bin the VRAM below 0x8600 and the palette shown."""
import collections, lzma, os, struct, subprocess, sys, tempfile
sys.path.insert(0, __file__.rsplit('/', 1)[0])
from capfiles import Ram, count
a = [x for x in sys.argv[1:] if x != '--replies']; show = 12
if '--show' in a: i = a.index('--show'); show = int(a[i + 1]); del a[i:i + 2]
cap, inp, dsw = a[:3]; lo, hi = (int(a[3]), int(a[4])) if len(a) > 4 else (531, count(cap) - 6)
OFF = 4; REC = 13 + 0x8800 * 2 + 0x1000 * 2
WAIT = {0xd59c, 0xd5a2, 0xd5a8}
tmp = tempfile.mkdtemp(dir='/dev/shm')
with open(tmp + '/in', 'w') as o:
    for l in open(inp): f, r = l.split(' ', 1); o.write(f'{int(f) - 220 - OFF} {r}')
os.mkfifo(tmp + '/v'); env = dict(os.environ, P1_DSW=dsw, P1_OUTV=tmp + '/v')
ram = Ram(cap)
if '--replies' in sys.argv:   # the sound replies the capture read (0x10ECDA), at the VBlank it read them
    env['P1_REPLY'] = tmp + '/rep'
    with open(tmp + '/rep', 'w') as o:
        for j in range(531, hi + 1): o.write('%d %x 100\n' % (j, ram.get(j + OFF + 1)[0xecda]))
    ram = Ram(cap)
p = subprocess.Popen(['build/p1/p1boot', 'build/prog/p68k.bin', 'build/rom/sp-s2.sp1', tmp + '/in', str(hi), tmp + '/ram'],
                     env=env, stderr=subprocess.DEVNULL)
vf = open(tmp + '/v', 'rb')
vid = lzma.open(cap + '/vidirq.bin.xz') if os.path.exists(cap + '/vidirq.bin.xz') else open(cap + '/vidirq.bin', 'rb')
for _ in range(OFF - 1 + int(os.environ.get('VOFF', '3'))): vid.read(REC)   # (the record of interrupt k is k + 3: the first are the BIOS's before IN counts)
st = collections.Counter(); per = {}; vper = []; pcs = []; c55 = []
rf = None; n = 0
for j in range(1, hi + 1):
    h = vf.read(4 + 0x8800 * 2 + 0x2000)
    if len(h) < 4: break
    rec = vid.read(REC)
    if j < lo: continue
    if rf is None:
        rf = open(tmp + '/ram', 'rb')
    rf.seek((j - 1) * 65552); b = b''
    while len(b) < 65552:
        x = rf.read(65552 - len(b)); b += x
        if not x: import time; time.sleep(.01)
    mj, a7 = struct.unpack_from('<I4xI', b, 4); assert mj == j
    m = b[16:]; r = ram.get(j + OFF); sp = a7 & 0xffff; n += 1
    pm, pr = (struct.unpack('>I', x[sp + 2:sp + 6])[0] & 0xffffff for x in (m, r))
    wm, wr = pm in WAIT, pr in WAIT
    st['VBlanks'] += 1; st['inside a step, the capture'] += not wr; st['inside a step, here'] += not wm
    if wm != wr: st['one at the wait and the other not'] += 1; pcs.append((j, hex(pm), hex(pr)))
    elif not wm: st['inside a step: the same instruction'] += pm == pr; st[f'inside a step: apart by at most 16 bytes'] += abs(pm - pr) <= 16
    if os.environ.get('TR') and lo <= j and (not wm or not wr): print('T', j, hex(pm), hex(pr))
    if m[0x2e55] != r[0x2e55]: st['0x102E55 different'] += 1; c55.append(j)
    if m != r:
        d = [x for x in range(0x10000) if m[x] != r[x] and not 0xf000 <= x < sp and not sp <= x < sp + 6]
        if d: st['RAM with a difference'] += 1; st['RAM with a difference, inside a step'] += not wr
        for x in d:
            e = per.setdefault(x, [j, m[x], r[x], 0, j]); e[3] += 1; e[4] = j
    v, w = h[4:4 + 0x8600 * 2], rec[13:13 + 0x8600 * 2]; q, s = h[4 + 0x11000:], rec[13 + 0x11000:]
    if v != w or q != s:
        dv = [x for x in range(0x8600) if v[2 * x:2 * x + 2] != w[2 * x:2 * x + 2]]; dp = [x for x in range(0x1000) if q[2 * x:2 * x + 2] != s[2 * x:2 * x + 2]]
        k = 'at the wait' if wr else 'inside a step'; st['picture different ' + k] += 1; vper.append((j, k, len(dv), [hex(x) for x in dv[:3]], len(dp)))
p.kill(); p.wait(); subprocess.run(['rm', '-r', tmp])
for k, v in st.items(): print(f'{k}: {v}')
print('0x102E55 different at', c55[:20]); print('waits', pcs[:20]); print('pictures', vper[:show])
runs = []
for x in sorted(per):
    e = per[x]
    if runs and runs[-1][1] == x - 1 and abs(runs[-1][2][0] - e[0]) < 2: runs[-1][1] = x; runs[-1][3] = max(runs[-1][3], e[3])
    else: runs.append([x, x, e, e[3]])
for x, y, e, k in sorted(runs, key=lambda r: r[2][0])[:show * 3]: print(f'  {0x100000 + x:06X}-{0x100000 + y:06X} first at {e[0]} ({e[1]:02x} here, {e[2]:02x} there), {k} VBlanks, last {e[4]}')
