#!/usr/bin/env python3
"""tools/turf_lprof.py ARES_LOG ELF: the samples of make TF_LPROF=1 (src/native/p1_n64.c: every 0.5 ms the interrupted
PC and $ra while a step has run over 25 ms) by function: per long step, and in all, the functions the PC was in and
the callers ($ra) of the leaves. A native function nf_XXXXXX is the 68000 routine at XXXXXX."""
import bisect, collections, re, subprocess, sys
log, elf = sys.argv[1], sys.argv[2]
syms = []
for ln in subprocess.run(['/workspace/toolchains/package/opt/libdragon/bin/mips64-elf-nm', '-n', elf], capture_output=True, text=True).stdout.split('\n'):
    f = ln.split()
    if len(f) == 3 and f[1] in 'tTwW': syms.append((int(f[0], 16), f[2]))
addr = [a for a, _ in syms]
def name(a):
    i = bisect.bisect_right(addr, a) - 1
    return syms[i][1] if i >= 0 else '?'
steps = collections.defaultdict(list)
for m in re.finditer(rb'KOF LPROF (\d+) ([0-9a-f]+) ([0-9a-f]+)', open(log, 'rb').read()):
    steps[int(m.group(1))].append((int(m.group(2), 16), int(m.group(3), 16)))
tot = collections.Counter(); totc = collections.Counter(); n = 0
for j in sorted(steps):
    s = steps[j]; c = collections.Counter(name(p) for p, _ in s); n += len(s)
    tot.update(c); totc.update(f'{name(p)} <- {name(r)}' for p, r in s)
    print(f'step {j}: {len(s) / 2 + 25:.0f} ms+ ({len(s)} samples):', ', '.join(f'{k} {v}' for k, v in c.most_common(6)))
print(f'\nall {n} samples ({n / 2:.0f} ms over 25 ms, {len(steps)} steps):')
for k, v in tot.most_common(25): print(f'  {v:6d} {100 * v / n:5.1f}% {k}')
print('\nwith their callers:')
for k, v in totc.most_common(25): print(f'  {v:6d} {100 * v / n:5.1f}% {k}')
