#!/usr/bin/env python3
"""tools/cprof_func.py PROFILE ELF A B [N]: the time ares-cprof (ARES_CPROF, lane B's build) charged per function
between its dumps A and B (dump numbers; each dump is cumulative since power-on), from ELF's symbols (nm -n).
Prints the N hottest functions (default 40): ms of emulated CPU time, share, and the parts by class (instruction,
D-cache fill, D-cache write-back, I-cache fill, D-cache hit, uncached access); the ms are per window, ares-cprof's
clocks are 2 per CPU cycle at 93.75 MHz."""
import sys, subprocess, bisect, collections
prof, elf, A, B = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
N = int(sys.argv[5]) if len(sys.argv) > 5 else 40
NM = '/workspace/toolchains/package/opt/libdragon/bin/mips64-elf-nm'
syms = []
for l in subprocess.run([NM, '-n', elf], capture_output=True, text=True).stdout.split('\n'):
    p = l.split()
    if len(p) == 3 and p[1] in 'tTwW':
        syms.append((int(p[0], 16) & 0x1fffffff, p[2]))
syms.sort(); addrs = [a for a, _ in syms]


def read(n):
    d, on = {}, False
    with open(prof) as f:
        for l in f:
            if l.startswith('D '):
                on = int(l.split()[1]) == n; continue
            if not on: continue
            if l.startswith('E '): break
            if l.startswith('I '): continue
            p = l.split(); d[int(p[0], 16)] = [int(x) for x in p[1:]]
    if not d: sys.exit('dump %d not found' % n)
    return d


da, db = read(A), read(B)
fn = collections.defaultdict(lambda: [0] * 6)
for i, t in db.items():
    a = da.get(i, [0] * 6)
    v = [x - y for x, y in zip(t, a)]
    if not any(v): continue
    name = 'elsewhere' if i == 0x200000 else syms[bisect.bisect_right(addrs, 4 * i) - 1][1] if bisect.bisect_right(addrs, 4 * i) else '?'
    f = fn[name]
    for k in range(6): f[k] += v[k]
tot = sum(sum(v) for v in fn.values())
ms = lambda c: c / 2 / 93750.0
print('total %.1f ms in the window' % ms(tot))
print('%-40s %9s %6s  %s' % ('function', 'ms', '%', 'insn dfill dwb ifill dhit unc (ms)'))
for name, v in sorted(fn.items(), key=lambda kv: -sum(kv[1]))[:N]:
    print('%-40s %9.2f %5.1f%%  %s' % (name[:40], ms(sum(v)), 100.0 * sum(v) / tot, ' '.join('%.2f' % ms(x) for x in v)))
