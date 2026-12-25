#!/usr/bin/env python3
"""tools/p1_zprof.py LOG ELF [TOP]: the routines of a P1 measurement cartridge's sampling profile (make pulstar-p1.z64
P1_ZPROF=from,to [P1_ZPROF_MIN=N]: "KOF ZPROF addr n" lines, 50 us a sample, src/native/p1_n64.c) by the ELF's
symbols (the N64 nm, N64_INST; the overlay windows are past the profile's 2.5 MB: counted apart): each one's samples, share and ms per profiled frame (the frames kept with
P1_ZPROF_MIN), the TOP (25) first."""
import bisect, collections, os, re, subprocess, sys
log, elf = sys.argv[1], sys.argv[2]
top = int(sys.argv[3]) if len(sys.argv) > 3 else 25
nm = os.path.join(os.environ.get('N64_INST', '/workspace/toolchains/package/opt/libdragon'), 'bin/mips64-elf-nm')
syms = []
for l in subprocess.run([nm, '-n', elf], capture_output=True, text=True, check=True).stdout.split('\n'):
    a = l.split()
    if len(a) == 3 and a[1] in 'tTwW': syms.append((int(a[0], 16), a[2]))
addrs = [a for a, _ in syms]
c = collections.Counter(); tot = 0; frames = None; out = 0
for l in open(log, errors='replace'):
    m = re.match(r'KOF ZPROF ([0-9a-f]{8}) (\d+)', l)
    if m:
        a, n = int(m[1], 16), int(m[2]); tot += n
        i = bisect.bisect_right(addrs, a) - 1
        c[syms[i][1] if i >= 0 else '?'] += n
        continue
    m = re.match(r'KOF ZPROFKEPT min=\d+ frames (\d+) of (\d+)', l)
    if m: frames = int(m[1]); continue
    m = re.match(r'KOF ZPROFSTART us=50 frames=(\d+) total=(\d+) out=(\d+)', l)
    if m:
        out = int(m[3])
        if frames is None: frames = int(m[1])
if not tot: sys.exit('%s: no KOF ZPROF lines' % log)
print('%d samples (%.1f ms) in %s frames: %.2f ms a frame; %d more outside the first 2.5 MB (the overlay windows: no symbol)'
      % (tot, tot * 0.05, frames, tot * 0.05 / max(1, frames or 1), out))
for k, v in c.most_common(top): print('%5.1f%% %6.2f ms  %s' % (v * 100 / tot, v * 0.05 / max(1, frames or 1), k))
