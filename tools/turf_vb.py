#!/usr/bin/env python3
"""tools/turf_vb.py CAPTURE INPUTS DSW [FROM TO] [--show N] [--own-replies]: turfmast's code without time (p1boot, from
power-on; HOST=PROGRAM another) against MAME VBlank by VBlank, not step by step: VBlank j here is the interrupt j + 4 there,
also inside the steps that take more than one (docs/TURFMAST_NATIVO.md, "Los pasos largos"). CAPTURE: a chain capture
(chain_boot, chain_hole1: RAM, VRAM and palette at every IRQ1's entry) or a directory of tools/mame/probe_vb.lua (0x102E55 and
0x102E54 at every one, the memory at some). INPUTS: the capture's (MAME frames; frame F is interrupt F - 220). The sound
replies the game read there (0x10ECDA) are given here at the same VBlank (--own-replies: src/audio/snd_proto.c's). Compared:
the work RAM but the stack below A7, the instruction the interrupt came at, the VRAM below 0x8600, the palette shown."""
import collections, lzma, os, struct, subprocess, sys, tempfile
sys.path.insert(0, __file__.rsplit('/', 1)[0])
from capfiles import Ram, count
a = sys.argv[1:]; show = 12; own = '--own-replies' in a
a = [x for x in a if x != '--own-replies']
if '--show' in a: i = a.index('--show'); show = int(a[i + 1]); del a[i:i + 2]
cap, inp, dsw = a[:3]
OFF = 4; REC = 13 + 0x8800 * 2 + 0x1000 * 2; WAIT = {0xd59c, 0xd5a2, 0xd5a8, 0xc18714, 0xc1871a}
light = os.path.exists(cap + '/vb.txt')
if light:
    IN, OFF = 3, 5   # (its interrupts from power-on, one more than the chain captures' count; its inputs one VBlank later than theirs)
    T = {}
    for l in open(cap + '/vb.txt'): p = l.split(); T[int(p[0])] = tuple(int(x, 16) for x in p[1:])
    total = len(T); S = {}; f = open(cap + '/vb.bin', 'rb'); z = 4 + 0x10000 + 0x11000 + 0x2000; o = 0
    while len(h := f.read(4)) == 4: S[struct.unpack('<I', h)[0]] = o + 4; o += z; f.seek(o)
    def read(j):   # RAM, VRAM + palette or None; 102E55, inside a step, PC
        c, e, _, pc = T[j + OFF]; k = S.get(j + OFF)
        if k is None: return None, None, c, pc
        f.seek(k); r = f.read(0x10000); v = f.read(0x11000); q = bytearray(f.read(0x2000)); q[::2], q[1::2] = q[1::2], q[::2]; return r, v + q, c, pc
    reply = lambda j: T[j + OFF + 1][2]
else:
    IN = OFF; ram = Ram(cap); total = count(cap)
    vid = lzma.open(cap + '/vidirq.bin.xz') if os.path.exists(cap + '/vidirq.bin.xz') else open(cap + '/vidirq.bin', 'rb')
    for _ in range(OFF + 2): vid.read(REC)   # (the record of interrupt k is k + 3, from 1: the first are before the capture's count)
    at = 0
    def read(j):
        global at
        while at < j: rec = vid.read(REC); at += 1
        r = ram.get(j + OFF); return r, rec[13:], r[0x2e55], None
    reply = lambda j: ram2.get(j + OFF + 1)[0xecda]
    ram2 = Ram(cap)
lo, hi = (int(a[3]), int(a[4])) if len(a) > 4 else (531, total - 8); hi = min(hi, total - 8)
tmp = tempfile.mkdtemp(dir='/dev/shm')
with open(tmp + '/in', 'w') as o:
    for l in open(inp): f_, r_ = l.split(' ', 1); o.write(f'{int(f_) - 220 - IN} {r_}')
env = dict(os.environ, P1_DSW=dsw, P1_OUTV=tmp + '/v', P1_OUTVFROM=str(lo)); os.mkfifo(tmp + '/v')
if not own:
    env['P1_REPLY'] = tmp + '/rep'
    with open(tmp + '/rep', 'w') as o:
        for j in range(531, hi + 1): o.write('%d %x 100\n' % (j, reply(j)))
p = subprocess.Popen([os.environ.get('HOST', 'build/p1/p1boot'), 'build/prog/p68k.bin', 'build/rom/sp-s2.sp1', tmp + '/in', str(hi + 1)], env=env, stderr=open(tmp + '/err', 'w'))
vf = open(tmp + '/v', 'rb')
st = collections.Counter(); per = {}; vper = []; pcs = []; c55 = []; rl = None
for j in range(lo, hi + 1):
    h = vf.read(8 + 0x10000 + 0x11000 + 0x2000)
    if len(h) < 8 + 0x23000: print('the host stopped at', j, open(tmp + '/err').read()[-300:]); break
    mj, a7 = struct.unpack_from('<II', h); assert mj == j
    m = h[8:8 + 0x10000]; sp = a7 & 0xffff; r, w, c, pr = read(j)
    pc = lambda x: struct.unpack('>I', x[sp + 2:sp + 6])[0] & 0xffffff
    pm = pc(m); pr = pc(r) if pr is None else pr
    st['VBlanks'] += 1; wm, wr = pm in WAIT, pr in WAIT
    st['inside a step, there'] += not wr; st['inside a step, here'] += not wm
    if os.environ.get('TRACE') and not (wm and wr): print('T', j, hex(pm), hex(pr))
    if wm != wr: st['at a wait on one side only'] += 1; pcs.append((j, hex(pm), hex(pr)))
    elif not wm: st['inside a step: the same instruction'] += pm == pr; st['inside a step: at most 16 bytes apart'] += abs(pm - pr) <= 16
    if m[0x2e55] != c: st['0x102E55 different'] += 1; c55.append(j)
    if r is None: continue
    st['memories compared'] += 1
    d = [x for x in range(0x10000) if m[x] != r[x] and not 0xf000 <= x < sp and not sp <= x < sp + 6] if m != r else []
    for x in d:
        e = per.setdefault(x, [j, m[x], r[x], 0, j]); e[3] += 1; e[4] = j
    v, q = h[8 + 0x10000:8 + 0x10000 + 0x8600 * 2], h[8 + 0x21000:]; w, s = w[:0x8600 * 2], w[0x11000:]
    if v != w or q != s:
        dv = [x for x in range(0x8600) if v[2 * x:2 * x + 2] != w[2 * x:2 * x + 2]]; dp = [x for x in range(0x1000) if q[2 * x:2 * x + 2] != s[2 * x:2 * x + 2]]
        k = 'at the wait' if wr else 'inside a step'; st['VRAM or palette different ' + k] += 1; vper.append((j, k, len(dv), [hex(x) for x in dv[:3]], len(dp)))
if os.environ.get('P1_LONGLOG'): print(''.join(l for l in open(tmp + '/err') if l.startswith(('LONG', 'IOW')) and lo <= int(l.split()[1]) <= hi))
p.kill(); p.wait(); subprocess.run(['rm', '-r', tmp])
print('; '.join(f'{k}: {v}' for k, v in st.items()))
if c55: print('0x102E55 different at', c55[:12])
if pcs: print('waits', pcs[:12])
if vper: print('pictures', vper[:show])
runs = []
for x in sorted(per):
    e = per[x]
    if runs and runs[-1][1] == x - 1 and abs(runs[-1][2][0] - e[0]) < 2: runs[-1][1] = x; runs[-1][3] = max(runs[-1][3], e[3])
    else: runs.append([x, x, e, e[3]])
for x, y, e, k in sorted(runs, key=lambda r: r[2][0])[:show * 3]: print(f'  {0x100000 + x:06X}-{0x100000 + y:06X} first at {e[0]} ({e[1]:02x} here, {e[2]:02x} there), {k} VBlanks, last {e[4]}')
