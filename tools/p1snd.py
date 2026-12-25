#!/usr/bin/env python3
"""tools/p1snd.py CAPTURE EXACT CYCLE P1SND: P1's sound commands (tools/recomp/p1host.c P1_SND) against the exact
run's (nathost NATHOST_P1SND, with the cycle), both "v cmd": the byte and the logic counter (0x101008) at the write. First the exact
run's own against MAME's: the bytes of the capture's latch writes (debug.log IOW at 0x320000) begin with the exact run's last ones (all but at
most 8 at the end, after the run's last interrupt) (a window capture runs to its last interrupt; the run's earlier ones come before the window). Then
P1's, from the exact run's first write at or after CYCLE (P1's start state's: its interrupt's, nathost
NATHOST_IRQTAB) on: P1's must be that sequence's beginning, byte and step. Out: the counts and the first difference; status 1 on one."""
import lzma, re, sys

cap, exact, c0, p1f = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
def rd(path):
    r = []
    for l in open(path):
        a = l.split()
        if a[0] == 'overflow': sys.exit('%s: overflow at %s' % (path, a[1]))
        r.append((int(a[0]), int(a[1], 16), int(a[2]) if len(a) > 2 else 0))
    return r
ex, p1 = rd(exact), rd(p1f)
try: f = open(cap + '/debug.log', 'rb')
except FileNotFoundError: f = lzma.open(cap + '/debug.log.xz', 'rb')
mame = [int(re.search(rb' d=([0-9A-F]+)', l)[1], 16) & 0xff for l in f if l.startswith(b'IOW ') and b' a=320000 ' in l]
name = cap.rstrip('/').rsplit('/', 1)[-1]
# (the window's first: the exact run's from its end on are MAME's first, all but at most 8 of MAME's: those after
# the run's last interrupt)
bd = [d for _, d, _ in ex]
k = next((k for k in range(max(0, len(ex) - len(mame)), len(ex) + 1) if len(mame) - (len(ex) - k) <= 8 and bd[k:] == mame[:len(ex) - k]), None)
if k is None or len(ex) - k < len(mame) - 8:
    print('%s: the exact run\'s latch writes are not MAME\'s (%d, MAME %d in the window)' % (name, len(ex), len(mame)))
    sys.exit(1)
ref = [(v, d) for v, d, c in ex if c >= c0]
p1 = [(v, d) for v, d, _ in p1]
bad = next((i for i in range(min(len(p1), len(ref))) if p1[i] != ref[i]), None)
past = max(0, len(p1) - len(ref))   # (P1's after the exact run's end: its last step goes on past the capture's last interrupt)
print('%s: MAME\'s %d latch writes in the window = the exact run\'s %d; P1 %d from step %d,' % (name, len(mame), len(ex) - k, len(p1), p1[0][0] if p1 else -1),
      'all equal in byte and step' if bad is None else 'first difference at %d: P1 %s, exact run %s' % (bad, p1[bad], ref[bad] if bad < len(ref) else '-'),
      '(last: step %d; the exact run\'s next: %s; P1\'s after the exact run\'s end: %d)' % (p1[-1][0] if p1 else -1, ref[len(p1)] if len(ref) > len(p1) else '-', past))
sys.exit(1 if bad is not None else 0)
