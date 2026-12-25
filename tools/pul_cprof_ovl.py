#!/usr/bin/env python3
"""tools/pul_cprof_ovl.py: ares-cprof (lane B's ares-rsp, ARES_CPROF) by function and by frame, the overlay windows by the
group loaded in them (lane C; docs/BANCO_PULSTAR.md). ares-cprof charges each executed instruction 2 clocks (class
instr; an idle loop's branch 128) and the D-cache fill / write-back / I-cache fill / D-cache hit / uncached stalls at
the instruction's PC (index = physical address / 4); a dump is cumulative since power-on (here: since the state load).

  collect FIFO OUT.bin
      reads the dumps as they come (ARES_CPROF=FIFO) and writes, per dump, the indices whose clocks changed and the
      six differences (int32): records "n total k" + idx[k] + d[k*6]. The first dump is only the base.
  res STATE...
      nat_ovl_res (the group in each of the 32 windows, native_rt.h) and nat_ovl_loads from ares states of the
      cartridge (RDRAM kept as little-endian 32-bit words; the offset is found from ELF's .text): one line per state.
      Needs ELF= in the environment.
  report ELF NOVL OBJDIR OUT.bin LOG RES.txt F0 F1 [N]
      per function, ms per frame by class (instr, dfill, dwrite, ifill), code bytes run per frame (the distinct
      instructions with instr clocks in the frame, x4) and calls per frame (the instr clocks of its first instruction
      / 2: a loop back to the first instruction counts too). A dump belongs to the frame of the KOF FT line before its
      "CPROF dump" line. An index in nat_ovl_windows takes the name of the function of the group that nat_ovl_res
      says is in that window at the latest state saved before the dump (RES.txt: lines "STATE w0..w31 loads", the
      frame from LOG's "ARES STATE save STATE ok"); a dump between two states with different nat_ovl_loads is "mixed"
      and its clocks in the windows are counted apart. OBJDIR: build/native/ovl/obj (each ovl_NNN.o linked alone at 0
      for its symbols' offsets, as tools/link_cpu_overlays.py links it at its window).
  diff OLD.json OLD.log ELF NOVL OBJDIR OUT.bin LOG RES.txt F0 F1
      against a tools/pul_cprof.py run of another cartridge in the same frames, by function and class (the windows'
      code in one line: the older tool names it by the main ELF's symbols)."""
import sys, os, re, struct, bisect, subprocess, collections, tempfile
import numpy as np
B = '/workspace/toolchains/package/opt/libdragon/bin/mips64-elf-'
MS = 1 / (93750 * 2)
WBASE_SYM = 'nat_ovl_windows'

def nm(path):
    out = subprocess.run([B + 'nm', '-n', path], capture_output=True, text=True).stdout
    return [(int(p[0], 16), p[2], p[1]) for p in (l.split() for l in out.split('\n')) if len(p) == 3]

def collect(fifo, out):
    o = open(out, 'wb'); prev = {}; cur = None; first = True; n = tot = 0
    for l in open(fifo):
        c = l[0]
        if c == 'D':
            _, n, tot = l.split(); n = int(n); tot = int(tot); cur = {}; continue
        if c == 'E':
            if cur is None: continue
            if not first:
                idx = []; d = []
                for i, t in cur.items():
                    a = prev.get(i)
                    v = [x - y for x, y in zip(t, a)] if a else t
                    if any(v): idx.append(i); d.extend(v)
                o.write(struct.pack('<IQI', n, tot, len(idx)))
                o.write(np.array(idx, '<i4').tobytes()); o.write(np.array(d, '<i4').tobytes()); o.flush()
            first = False; prev.update(cur); cur = None; continue
        if c == 'I' or cur is None: continue
        p = l.split(); cur[int(p[0], 16)] = tuple(map(int, p[1:7]))
    o.close()

def read_bin(path):
    b = open(path, 'rb').read(); p = 0; r = []
    while p + 16 <= len(b):
        n, tot, k = struct.unpack_from('<IQI', b, p); p += 16
        idx = np.frombuffer(b, '<i4', k, p); p += 4 * k
        d = np.frombuffer(b, '<i4', 6 * k, p).reshape(k, 6); p += 24 * k
        r.append((n, idx, d))
    return r

def rdram_off(elf, s):
    h = subprocess.run([B + 'objdump', '-h', elf], capture_output=True, text=True).stdout
    m = re.search(r'\s\.text\s+([0-9a-f]+)\s+([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)\s', h)
    vma, off = int(m[2], 16), int(m[3], 16)  # VMA, file offset
    e = open(elf, 'rb')
    for at in range(0x50000, 0x150000, 0x10000):   # 256 B of code, not padding, found once
        e.seek(off + at); pat = e.read(256)
        if pat.count(0) > 128: continue
        sw = b''.join(pat[k:k + 4][::-1] for k in range(0, 256, 4))
        i = s.find(sw)
        if i >= 0 and s.find(sw, i + 1) < 0: return i - ((vma & 0x1fffffff) + at)
    sys.exit('RDRAM not found in the state')

def rd(s, o, phys, n):
    a = phys & ~3; e = (phys + n + 3) & ~3; raw = s[o + a:o + e]
    return b''.join(raw[k:k + 4][::-1] for k in range(0, len(raw), 4))[phys - a:phys - a + n]

def res_cmd(states):
    elf = os.environ['ELF']; sy = {n: a for a, n, t in nm(elf)}; o = None
    for st in states:
        s = open(st, 'rb').read()
        if o is None: o = rdram_off(elf, s)
        r = struct.unpack('>32h', rd(s, o, sy['nat_ovl_res'] & 0x1fffffff, 64))
        l = struct.unpack('>I', rd(s, o, sy['nat_ovl_loads'] & 0x1fffffff, 4))[0]
        print(st, *r, l, flush=True)

def group_syms(objdir, g, cache={}):
    if g in cache: return cache[g]
    with tempfile.TemporaryDirectory() as td:
        ld = os.path.join(td, 'o.ld'); out = os.path.join(td, 'o.elf')
        open(ld, 'w').write('SECTIONS { . = 0; .ovl : { *(.text.ovlentry) *(.text .text.*) *(.rodata .rodata.* .rodata1) '
                            '*(.data .data.* .sdata .sdata.*) *(.sbss .sbss.* .bss .bss.* COMMON) } /DISCARD/ : { *(.MIPS.abiflags) '
                            '*(.reginfo) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug.*) *(.eh_frame) *(.debug*) } }')
        subprocess.run([B + 'ld', '-T', ld, '-o', out, f'{objdir}/ovl_{g:03d}.o', '--unresolved-symbols=ignore-all',
                        '--noinhibit-exec'], stderr=subprocess.DEVNULL, check=False)
        s = sorted((a & 0xffffffff, n) for a, n, t in nm(out) if t in 'tT')
    cache[g] = ([a for a, _ in s], [n for _, n in s]); return cache[g]

def report(elf, novl, objdir, binf, log, resf, f0, f1, N=25, data=False):
    S = sorted((a & 0x1fffffff, n) for a, n, t in nm(elf) if t in 'tTwW')
    sa = [a for a, _ in S]; sn = [n for _, n in S]
    wb_ = next(a for a, n, t in nm(elf) if n == WBASE_SYM) & 0x1fffffff
    nv = open(novl, 'rb').read(); ng, nw, wsz = struct.unpack('>III', nv[4:16])
    gt = [struct.unpack('>III', nv[16 + 12 * g:28 + 12 * g]) for g in range(ng)]
    gwin = [x[2] & 0xff for x in gt]; gspan = [(x[1] + wsz - 1) // wsz for x in gt]
    # objects of the resident functions (the map's .text.NAME lines)
    mp = open(elf.replace('.elf', '.map')).read(); secs = []
    for m in re.finditer(r'\n \.text\S*\s*\n?\s+0x([0-9a-f]{8,16})\s+0x([0-9a-f]+)\s+(\S+)', mp):
        a = int(m[1], 16) & 0x1fffffff
        if int(m[2], 16): secs.append((a, a + int(m[2], 16), re.sub(r'^.*\(([^)]*)\)$', r'\1', m[3].split('/')[-1])))
    secs.sort(); sst = [x[0] for x in secs]; obj = {}
    for a, n in S:
        k = bisect.bisect_right(sst, a) - 1
        if k >= 0 and a < secs[k][1]: obj.setdefault(n, secs[k][2])
    # the log: frame of each dump and of each state
    fr = 0; dfr = {}; sfr = {}
    for l in open(log, errors='replace'):
        m = re.match(r'KOF FT (\d+)', l)
        if m: fr = int(m[1]); continue
        m = re.match(r'CPROF dump (\d+)', l)
        if m: dfr[int(m[1])] = fr; continue
        m = re.match(r'ARES STATE save (\S+) ok', l)
        if m: sfr[m[1]] = fr
    R = []
    for l in open(resf):
        p = l.split()
        if p[0] in sfr: R.append((sfr[p[0]], tuple(map(int, p[1:33])), int(p[33]), p[0]))
    R.sort(key=lambda x: x[0])
    dumps = read_bin(binf)
    # each dump between its state before and after (by frame: the state saved in the frame before the dump's frame
    # holds the windows at the start of the dump's frame at the latest)
    rf = [x[0] for x in R]
    def state_at(f):
        k = bisect.bisect_right(rf, f) - 1
        return R[k] if k >= 0 else None
    frames = collections.defaultdict(list)
    for n, idx, d in dumps:
        if n in dfr and n - 1 in dfr and f0 <= dfr[n] <= f1: frames[dfr[n]].append((n, idx, d))
    nf = len(frames)
    if not nf: sys.exit('no dumps in the frames')
    # key of each index: the resident function (ELF symbols) or, in the windows, the group's function (per nat_ovl_res)
    NI = 0x200001; ai = 4 * np.arange(NI, dtype=np.int64)
    fid = np.searchsorted(np.array(sa), ai, 'right') - 1
    keys = [f'{n}' for n in sn] + ['elsewhere', '(before the first symbol)']
    OB = {k: obj.get(k, '?') for k in sn}; OB['elsewhere'] = '-'; OB['(before the first symbol)'] = '-'
    fid[fid < 0] = len(sn) + 1; fid[NI - 1] = len(sn)
    ent = np.zeros(NI, bool); ok = fid < len(sn); ent[ok] = ai[ok] == np.array(sa)[fid[ok]]
    wi0, wi1 = wb_ // 4, (wb_ + nw * wsz) // 4; kid = {}
    def wmap(res, memo={}):
        if res in memo: return memo[res]
        km = np.empty(wi1 - wi0, np.int64); em = np.zeros(wi1 - wi0, bool)
        for j in range(wi1 - wi0):
            a = 4 * (wi0 + j); x = (a - wb_) // wsz; name = ob = None
            for w0 in range(x, -1, -1):
                g = res[w0]
                if g >= 0 and gwin[g] == w0 and w0 + gspan[g] > x:
                    ga, gn = group_syms(objdir, g); off = a - (wb_ + w0 * wsz)
                    k = bisect.bisect_right(ga, off) - 1
                    name = f'{gn[k] if k >= 0 else "?"} [ovl_{g:03d}]'; ob = f'ovl_{g:03d}'; em[j] = k >= 0 and ga[k] == off
                    break
            if name is None: name, ob = f'(empty window {x})', '-'
            if name not in kid: kid[name] = len(keys); keys.append(name); OB[name] = ob
            km[j] = kid[name]
        memo[res] = (km, em); return memo[res]
    tot = np.zeros(6); mixed = np.zeros(6); nmix = 0
    FA = collections.defaultdict(lambda: np.zeros(6)); BY = collections.Counter(); CA = collections.Counter()
    for f, L in sorted(frames.items()):
        st = state_at(f - 1) or state_at(f); st2 = state_at(f)
        mix = st is None or st2 is None or st[2] != st2[2]; nmix += mix
        res = (st or st2)[1]; km, em = wmap(res)
        idx = np.concatenate([x[1] for x in L]).astype(np.int64); d = np.concatenate([x[2] for x in L]).astype(np.int64)
        k = fid[idx].copy(); e = ent[idx].copy(); inw = (idx >= wi0) & (idx < wi1)
        k[inw] = km[idx[inw] - wi0]; e[inw] = em[idx[inw] - wi0]
        tot += d.sum(0)
        if mix: mixed += d[inw].sum(0)
        uk, inv = np.unique(k, return_inverse=True); acc = np.zeros((len(uk), 6)); np.add.at(acc, inv, d)
        for u, v in zip(uk.tolist(), acc): FA[u] += v
        run = d[:, 0] > 0
        pairs = np.unique(np.stack([k[run], idx[run]]), axis=1)
        for u, c in zip(*np.unique(pairs[0], return_counts=True)): BY[int(u)] += 4 * int(c)
        ce = run & e
        np_ce_k = k[ce]; np_ce_v = d[ce, 0]
        for u in np.unique(np_ce_k): CA[int(u)] += float(np_ce_v[np_ce_k == u].sum()) / 2
    if data: return nf, {keys[u]: v for u, v in FA.items()}, tot, OB
    T = tot.sum()
    print(f'frames {min(frames)}-{max(frames)}: {nf} frames, {sum(len(x) for x in frames.values())} dumps, '
          f'CPU {T * MS / nf:.2f} ms per frame; frames with an overlay load between their states: {nmix} '
          f'(their window clocks {mixed.sum() * MS / nf:.3f} ms/frame, named by the state before)')
    print('by class (ms/frame): ' + '  '.join(f'{c} {v * MS / nf:.2f}' for c, v in
                                             zip(('instr', 'dfill', 'dwrite', 'ifill', 'dhit', 'uncached'), tot)))
    print(f'\n{"#":>3s} {"function":44s} {"object":16s} {"ms/fr":>6s} {"instr":>6s} {"ifill":>6s} {"dfill":>6s} '
          f'{"dwrite":>6s} {"dhit+unc":>8s} {"B/fr":>6s} {"calls/fr":>8s}')
    ow = [(u, v) for u, v in FA.items() if OB.get(keys[u], '').startswith('ovl_')]
    print(f'in the overlay windows: {sum(v.sum() for _, v in ow) * MS / nf:.3f} ms/frame, {len(ow)} functions of '
          f'{len({OB[keys[u]] for u, _ in ow})} groups; the most: ' + ', '.join(f'{keys[u]} {v.sum() * MS / nf:.3f}'
          for u, v in sorted(ow, key=lambda x: -x[1].sum())[:5]))
    for r, (u, v) in enumerate(sorted(FA.items(), key=lambda x: -x[1].sum())[:N], 1):
        m = v * MS / nf; kk = keys[u]
        print(f'{r:3d} {kk[:44]:44s} {OB.get(kk, "?")[:16]:16s} {m.sum():6.3f} {m[0]:6.3f} {m[3]:6.3f} {m[1]:6.3f} '
              f'{m[2]:6.3f} {m[4] + m[5]:8.3f} {BY[u] / nf:6.0f} {CA[u] / nf:8.1f}')


def diff(old_json, old_log, elf, novl, objdir, binf, log, resf, f0, f1, N=30):
    """the new run (this tool's) against an older tools/pul_cprof.py run in the same frames; the older one names the
    overlay windows' code by the main ELF's symbols, so both runs' window code goes into one line"""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); import pul_cprof as OLD
    na, fa, ta = OLD.window(old_json, old_log, f0, f1)
    nb, fb, tb, OB = report(elf, novl, objdir, binf, log, resf, f0, f1, data=True)
    W = '(overlay windows)'
    A = collections.defaultdict(lambda: np.zeros(6)); Bv = collections.defaultdict(lambda: np.zeros(6))
    for k, v in fa.items(): A[W if k == '__text_end' else k] += np.array(v) * MS / na
    for k, v in fb.items(): Bv[W if OB.get(k, '').startswith('ovl_') else k] += v * MS / nb
    ta = np.array(ta) * MS / na; tb = tb * MS / nb
    C = ('instr', 'dfill', 'dwrite', 'ifill', 'dhit', 'uncached')
    print(f'old: {na} frames {ta.sum():.2f} ms/frame; new: {nb} frames {tb.sum():.2f} ms/frame')
    print(f'{"":44s} {"total":>7s} ' + ' '.join(f'{c:>8s}' for c in C))
    for lab, v in (('old', ta), ('new', tb), ('new-old', tb - ta)):
        print(f'{lab:44s} {v.sum():7.3f} ' + ' '.join(f'{x:8.3f}' for x in v))
    rows = sorted(((Bv[k] - A[k]).sum(), k) for k in set(A) | set(Bv))
    rows.sort(key=lambda r: -abs(r[0]))
    print(f'\n{"function":44s} {"old":>7s} {"new":>7s} {"new-old":>7s}  ' + ' '.join(f'd{c:>7s}' for c in C[:4]))
    for d, k in rows[:N]:
        print(f'{k[:44]:44s} {A[k].sum():7.3f} {Bv[k].sum():7.3f} {d:7.3f}  ' + ' '.join(f'{x:8.3f}' for x in (Bv[k] - A[k])[:4]))

if __name__ == '__main__':
    a = sys.argv[1:]
    if a[0] == 'collect': collect(a[1], a[2])
    elif a[0] == 'res': res_cmd(a[1:])
    elif a[0] == 'report': report(a[1], a[2], a[3], a[4], a[5], a[6], int(a[7]), int(a[8]), *(int(x) for x in a[9:10]))
    elif a[0] == 'diff': diff(a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], int(a[9]), int(a[10]))
    else: sys.exit(__doc__)
