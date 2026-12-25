#!/usr/bin/env python3
"""tools/pul_cprof.py ELF FIFO OUT.json [ARES_LOG F0]: reads ares-cprof's dumps (ARES_CPROF=FIFO, lane B's ares-rsp) as they come and
keeps, per dump, the clocks charged since the previous dump by function and by class (instruction, D-cache fill,
D-cache write-back, I-cache fill, D-cache hit, uncached; tools/cprof_func.py's classes), without writing the dumps
(each is cumulative since the start: a run of hundreds of them is gigabytes). OUT.json: {"dumps": [[n, total_clocks,
{func: [6 clocks]}], ...]}. Frames come from the ares log ("CPROF dump N" between the KOF FT lines):
tools/pul_cprof.py report OUT.json ARES_LOG F0 F1 [N]: per frame (ms of CPU, 2 clocks per cycle at 93.75 MHz) in total
and by class, the N hottest functions (default 40), and the dumps of the most expensive frames apart.
tools/pul_cprof.py diff A.json A.log B.json B.log F0 F1 [N]: B against A in the same frames (two cartridges, each from
its own state), ms per frame by class, in total and by function."""
import sys, json, bisect, subprocess, collections, re
NM = '/workspace/toolchains/package/opt/libdragon/bin/mips64-elf-nm'
CL = ('instr', 'dfill', 'dwrite', 'ifill', 'dhit', 'uncached')
MS = 1 / (93750 * 2)   # clocks to ms

def syms_of(elf):
    s = []
    for l in subprocess.run([NM, '-n', elf], capture_output=True, text=True).stdout.split('\n'):
        p = l.split()
        if len(p) == 3 and p[1] in 'tTwW': s.append((int(p[0], 16) & 0x1fffffff, p[2]))
    s.sort(); return [a for a, _ in s], [n for _, n in s]

def log_frame(log):
    """the last KOF FT frame of the ares log (its tail)"""
    try:
        with open(log, 'rb') as f:
            f.seek(0, 2); n = f.tell(); f.seek(max(0, n - 65536)); t = f.read().decode('latin-1')
        m = re.findall(r'KOF FT (\d+)', t); return int(m[-1]) if m else 0
    except OSError: return 0

def collect(elf, fifo, out, log=None, f0=0):
    """with LOG and F0: the dumps while the log's last frame is before F0 are only kept raw (the newest one, the base of
    the first kept dump's difference), so a run from a state long before the window costs little"""
    addrs, names = syms_of(elf); memo = {}
    def fname(i):
        if i not in memo:
            k = bisect.bisect_right(addrs, 4 * i)
            memo[i] = 'elsewhere' if i == 0x200000 else names[k - 1] if k else '?'
        return memo[i]
    def parse(lines):
        d = {}
        for l in lines:
            if l.startswith('I '): continue
            p = l.split(); d[int(p[0], 16)] = [int(x) for x in p[1:7]]
        return d
    prev = {}; raw = []; lastraw = []; cur = None; res = []; n = tot = 0; skip = False; based = False
    for l in open(fifo):
        if l.startswith('D '):
            _, n, tot = l.split(); n = int(n); tot = int(tot); cur = {}
            skip = bool(log) and log_frame(log) < f0; raw = []
            if not skip and not based: prev = parse(lastraw); lastraw = []; based = True
            continue
        if cur is None: continue
        if l.startswith('E '):
            if skip: lastraw = raw; cur = None; continue
            fn = collections.defaultdict(lambda: [0] * 6)
            for i, t in cur.items():
                a = prev.get(i)
                v = [x - y for x, y in zip(t, a)] if a else t
                if any(v):
                    f = fn[fname(i)]
                    for k in range(6): f[k] += v[k]
            prev.update(cur); res.append([n, tot, fn]); cur = None
            if len(res) % 10 == 0: json.dump({'dumps': res}, open(out, 'w'))
            continue
        if skip: raw.append(l); continue
        if l.startswith('I '): continue
        p = l.split(); cur[int(p[0], 16)] = [int(x) for x in p[1:7]]
    json.dump({'dumps': res}, open(out, 'w'))

def report(js, log, f0, f1, N=40):
    d = json.load(open(js))['dumps']; byn = {x[0]: x for x in d}
    fr = 0; dumpframe = {}
    for l in open(log, errors='replace'):
        m = re.match(r'KOF FT (\d+)', l)
        if m: fr = int(m[1]); continue
        m = re.match(r'CPROF dump (\d+)', l)
        if m: dumpframe[int(m[1])] = fr   # the dump came after frame fr's KOF FT line
    sel = [n for n in sorted(dumpframe) if f0 <= dumpframe[n] <= f1 and n in byn and n - 1 in dumpframe]
    if not sel: sys.exit('no dumps in the frames')
    nf = dumpframe[sel[-1]] - dumpframe[sel[0] - 1]
    tot = [0] * 6; fn = collections.defaultdict(lambda: [0] * 6); per = []
    for n in sel:
        s = [0] * 6
        for f, v in byn[n][2].items():
            for k in range(6): fn[f][k] += v[k]; s[k] += v[k]; tot[k] += v[k]
        frames = dumpframe[n] - dumpframe[n - 1]
        per.append((sum(s) * MS / max(frames, 1), n, dumpframe[n - 1] + 1, dumpframe[n], s, frames))
    T = sum(tot)
    print(f'frames {dumpframe[sel[0] - 1] + 1}-{dumpframe[sel[-1]]}: {nf} frames, {len(sel)} dumps, CPU {T * MS / nf:.2f} ms per frame')
    print('per frame by class (ms): ' + '  '.join(f'{c} {v * MS / nf:.2f} ({100 * v / T:.0f}%)' for c, v in zip(CL, tot)))
    print(f'\n{"function":40s} {"ms/fr":>6s} {"%":>5s}  ' + ' '.join(f'{c:>8s}' for c in CL))
    for f, v in sorted(fn.items(), key=lambda x: -sum(x[1]))[:N]:
        print(f'{f[:40]:40s} {sum(v) * MS / nf:6.3f} {100 * sum(v) / T:5.1f}  ' + ' '.join(f'{x * MS / nf:8.3f}' for x in v))
    per.sort(reverse=True); k = max(1, len(per) // 10)
    hot = per[:k]; hs = [sum(p[4][c] for p in hot) for c in range(6)]; hf = sum(p[5] for p in hot)
    print(f'\nthe {k} most expensive dumps ({hf} frames: ' + ', '.join(f'{p[2]}-{p[3]}' for p in hot) + f'): {sum(hs) * MS / max(hf,1):.2f} ms per frame')
    print('  by class (ms per frame): ' + '  '.join(f'{c} {v * MS / max(hf,1):.2f}' for c, v in zip(CL, hs)))
    hfn = collections.defaultdict(lambda: [0] * 6)
    for p in hot:
        for f, v in byn[p[1]][2].items():
            for c in range(6): hfn[f][c] += v[c]
    for f, v in sorted(hfn.items(), key=lambda x: -sum(x[1]))[:15]:
        print(f'  {f[:40]:40s} {sum(v) * MS / max(hf,1):6.3f} ms/fr  ' + ' '.join(f'{x * MS / max(hf,1):7.3f}' for x in v))

if __name__ == '__main__':
    a = sys.argv[1:]
    if a[0] == 'diff': pass
    elif a[0] == 'report': report(a[1], a[2], int(a[3]), int(a[4]), *(int(x) for x in a[5:6]))
    else: collect(a[0], a[1], a[2], a[3] if len(a) > 3 else None, int(a[4]) if len(a) > 4 else 0)

def window(js, log, f0, f1):
    """(frames, {func: [6 clocks]}, [6 clocks]) of the dumps in frames F0-F1"""
    d = json.load(open(js))['dumps']; byn = {x[0]: x for x in d}
    fr = 0; df = {}
    for l in open(log, errors='replace'):
        m = re.match(r'KOF FT (\d+)', l)
        if m: fr = int(m[1]); continue
        m = re.match(r'CPROF dump (\d+)', l)
        if m: df[int(m[1])] = fr
    sel = [n for n in sorted(df) if f0 <= df[n] <= f1 and n in byn and n - 1 in df]
    nf = df[sel[-1]] - df[sel[0] - 1]; fn = collections.defaultdict(lambda: [0] * 6); tot = [0] * 6
    for n in sel:
        for f, v in byn[n][2].items():
            for k in range(6): fn[f][k] += v[k]; tot[k] += v[k]
    return nf, fn, tot

def diff(ja, la, jb, lb, f0, f1, N=40):
    """B against A in the same frames: ms per frame by class, in total and by function (the N largest differences)"""
    na, fa, ta = window(ja, la, f0, f1); nb, fb, tb = window(jb, lb, f0, f1)
    pa = lambda v: [x * MS / na for x in v]; pb = lambda v: [x * MS / nb for x in v]
    print(f'A {ja}: {na} frames, {sum(pa(ta)):.2f} ms/frame; B {jb}: {nb} frames, {sum(pb(tb)):.2f} ms/frame')
    print(f'{"":40s} {"total":>7s} ' + ' '.join(f'{c:>8s}' for c in CL))
    for lab, v in (('A', pa(ta)), ('B', pb(tb)), ('B-A', [y - x for x, y in zip(pa(ta), pb(tb))])):
        print(f'{lab:40s} {sum(v):7.3f} ' + ' '.join(f'{x:8.3f}' for x in v))
    rows = []
    for f in set(fa) | set(fb):
        a = pa(fa.get(f, [0] * 6)); b = pb(fb.get(f, [0] * 6))
        rows.append((sum(b) - sum(a), f, sum(a), sum(b), [y - x for x, y in zip(a, b)]))
    rows.sort(key=lambda r: -abs(r[0]))
    print(f'\n{"function":40s} {"A":>7s} {"B":>7s} {"B-A":>7s}  ' + ' '.join(f'd{c:>7s}' for c in CL))
    for d, f, a, b, v in rows[:N]:
        print(f'{f[:40]:40s} {a:7.3f} {b:7.3f} {d:7.3f}  ' + ' '.join(f'{x:8.3f}' for x in v))

if __name__ == '__main__' and sys.argv[1] == 'diff':
    a = sys.argv[2:]; diff(a[0], a[1], a[2], a[3], int(a[4]), int(a[5]), *(int(x) for x in a[6:7]))
