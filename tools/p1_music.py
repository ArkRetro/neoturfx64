#!/usr/bin/env python3
"""tools/p1_music.py STATE CAPTURE: the music on at a P1 state (tools/p1_bench_win.sh's NAME_w.st), for make P1_SND=: the
capture's (its debug.log: MAME's writes to 0x320000) last ADPCM-B command, 80-BF, before the state's cycle; none after
an 03 (docs/P3_SONIDO.md). Out: the command in hexadecimal, or 00, and the log's last commands before the state."""
import os, re, struct, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
OFF = 8 + 4 * 18   # p1_state_t: magic, d, a, other_sp, sr, then cyc (64 bits)
st, cap = sys.argv[1:3]
b = open(st, 'rb').read(OFF + 16)
cyc = struct.unpack_from('<Q', b, OFF)[0]
log = os.path.join(cap, 'debug.log')
cat = ['cat', log] if os.path.exists(log) else ['xz', '-dc', log + '.xz']
p = subprocess.Popen(cat, stdout=subprocess.PIPE); g = subprocess.Popen(['grep', '-a', 'a=320000 '], stdin=p.stdout, stdout=subprocess.PIPE, text=True)
now, last, n = 0, [], 0
for l in g.stdout:
    m = re.search(r'd=([0-9A-F]+) c=(\d+)', l)
    if not m: continue
    d, c = int(m[1], 16) & 0xff, int(m[2]); n += 1
    if c >= cyc: break
    if d == 3: now = 0
    elif 0x80 <= d <= 0xbf: now = d
    last.append('%02X' % d)
p.kill(); g.kill()
if n == 0 or not last: sys.exit(f'{cap}: no sound command before cycle {cyc}')
print('%02X' % now, f'cycle {cyc}, {len(last)} commands before:', *last[-8:])
