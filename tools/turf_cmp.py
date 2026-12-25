#!/usr/bin/env python3
"""tools/turf_cmp.py CAPTURE P1OUT [--steps N] [--show N]: turfmast's logic without time (tools/recomp/p1boot.c from power-on,
its OUT) against the MAME capture's work RAM at IRQ1's entry, step by step (docs/TURFMAST_NATIVO.md).

Pairing: the game's own waits. IRQ1 does the step's work only when the step before is over (0x102E54 = 0, 0xD456); the
capture's interrupts that came in with it 1 are a step that took more than a frame, and have no pair. The k-th
interrupt taken at the wait 0xD59C / 0xD672 of one side goes with the k-th of the other, from the game's first one.
Left out: the stack below A7 and the exception frame's PC (dead)."""
import struct, sys, collections
sys.path.insert(0, __file__.rsplit('/', 1)[0])
from capfiles import Ram, count
WAIT = {0xd59c, 0xd5a2, 0xd5a8, 0xd672, 0xd678}
# what counts time, not steps: 102E55 the VBlanks, 102E5A the passes of the wait 0xD59C, 102E59 / 102E5C the VBlanks since the
# step's start; 10FE8A, 10FEE4 the BIOS's VBlanks, and the calendar it reads (10FDD2-10FDD8, 10FEDD-10FEE3)
TIME = set() if '--all' in sys.argv else {0x2e55, 0x2e59, 0x2e5a, 0x2e5b, 0x2e5c, 0x2e5d, 0xfe8a, 0xfe8b, 0xfee4}
def main():
    cap, path = sys.argv[1:3]
    opt = lambda k, d: int(sys.argv[sys.argv.index(k) + 1], 0) if k in sys.argv else d
    show, limit = opt('--show', 40), opt('--steps', 1 << 30)
    ram, n = Ram(cap), -1
    total = count(cap)
    f = open(path, 'rb'); per = collections.OrderedDict(); steps = bad = 0; started = False; late = 0; lates = []
    prs = open(sys.argv[sys.argv.index('--pairs') + 1], 'w') if '--pairs' in sys.argv else None
    big = []; last = pj = None; rep = open(sys.argv[sys.argv.index('--replies') + 1], 'w') if '--replies' in sys.argv else None
    def pc_of(m, sp): return struct.unpack('>I', m[sp + 2:sp + 6])[0] & 0xffffff
    # the capture's A7 at the handler's entry: its exception frame, found as the game's stack top with a wait's PC
    def frame(m):
        for sp in range(0xf300 - 6, 0xf000, -2):
            sr = m[sp] << 8 | m[sp + 1]
            if sr & 0xf7e0 == 0x2000 and pc_of(m, sp) in WAIT: return sp
    it = iter(lambda: f.read(16), b''); first = {}
    for h in it:
        mg, j, _, a7 = struct.unpack('<IIII', h); mine = f.read(0x10000)
        sp = a7 & 0xffff
        if pc_of(mine, sp) not in WAIT: continue
        if not started: started = True; print(f'the game\'s first wait: VBlank {j} here', end='')
        # the capture's next interrupt at a wait
        while True:
            n += 1
            if n >= total: ref = None; break
            ref = ram.get(n)
            if ref is None: break
            if n < 100: continue
            q = frame(ref) if ref[sp:sp + 2] is not None else None
            at = pc_of(ref, sp) in WAIT
            if at: break
            if steps: late += 1; lates.append(n)
        if ref is None: break
        if not steps: print(f', interrupt {n} in the capture')
        steps += 1
        if prs: prs.write(f'{j} {n}\n')   # --pairs OUT: our VBlank, the capture's interrupt
        # --replies OUT: the sound replies of the capture (0x10ECDA, read at each step's IRQ1) at this side's VBlanks,
        # for p1boot's P1_REPLY: the songs run on while a step of the capture takes longer than a frame
        # and its count of VBlanks (0x102E55), which the blinks and some animations use: each step's line "VBlank reply count"
        if rep and steps > 1: rep.write(f'{pj} {ref[0xecda]:x} {pr55:x}\n')
        pr55 = ref[0x2e55]
        pj = j
        if steps > limit: break
        if mine == ref: continue
        d = [a for a in range(0x10000) if a not in TIME and mine[a] != ref[a] and not 0xf000 <= a < sp and not sp + 2 <= a < sp + 6]
        if not d: continue
        bad += 1; big.append((steps, j, n, len(d)))
        for a in d:
            e = per.get(a)
            if e is None: per[a] = [steps, n, mine[a], ref[a], 1, steps]
            else: e[4] += 1; e[5] = steps
    print(f'{steps} steps compared, {bad} with a difference, {len(per)} addresses; {late} of the capture\'s interrupts in steps longer than a frame {lates[:12]}')
    # runs of addresses with the same first step
    runs = []
    for a in sorted(per):
        e = per[a]
        if runs and runs[-1][1] == a - 1 and runs[-1][2][0] == e[0]: runs[-1][1] = a; runs[-1][3] = max(runs[-1][3], e[4])
        else: runs.append([a, a, e, e[4]])
    for lo, hi, e, k in sorted(runs, key=lambda r: r[2][0])[:show]:
        print(f'  {0x100000 + lo:06X}-{0x100000 + hi:06X} first at step {e[0]} (interrupt {e[1]}: {e[2]:02x} here, {e[3]:02x} there), {k} steps, last {e[5]}')
main()
