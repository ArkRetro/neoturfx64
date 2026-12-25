#!/usr/bin/env python3
"""tools/ovl_n64.py NOVL SEQ... [--max N] [--skip I]: the N64's native overlay loads of each capture's order (nathost
NATHOST_OVLSEQ, tools/check_native.sh NATIVE_OVL=1) with the windows and sizes of a novl.bin (the cartridge's:
tools/link_cpu_overlays.py link, each group at the window it was linked at and over the windows its image takes,
native_rt.h nat_ovl_load / src/native/nat_nhw.c nat_ovl_span). One line per capture: loads, KB, the interrupts with
loads and the most in one interrupt past the boot (the first I, default 200), and the mean per interrupt in the
worst 300 (the N64's KOF NATOVL block). --max N: FAIL (exit 1) when a capture has an interrupt past the boot with
more than N loads. The host's own count (one window per group) misses the loads of a group that covers its
neighbours' windows: chain_game_s7 with 94b0768's 690 groups, 2038 loads on the host, 121825 on the N64."""
import argparse, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ovl_place import read_novl

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('novl'); ap.add_argument('seq', nargs='+')
ap.add_argument('--max', type=int); ap.add_argument('--skip', type=int, default=200)
a = ap.parse_args()
win, size, span, nw, wb = read_novl(a.novl)
win = win.tolist(); span = span.tolist(); size = size.tolist()
print(f'{a.novl}: {len(win)} groups, {nw} windows of {wb} B, {sum(1 for k in span if k > 1)} over more than one')
print(f'{"capture":18} {"IRQs":>7} {"loads":>8} {"KB":>8} {"IRQs w/":>8} {"max/IRQ":>7} {"worst300":>8}')
bad = 0
for p in a.seq:
    v = np.fromfile(p, np.uint16).tolist()
    res = [-1] * nw; irq = 0; tot = byt = 0; per = {}
    for g in v:
        if g == 0xffff: irq += 1; continue
        w = win[g]
        if res[w] == g: continue
        for x in range(w + span[g]):
            h = res[x]
            if h >= 0 and x + span[h] > w: res[x] = -1
        res[w] = g; tot += 1; byt += size[g]; per[irq] = per.get(irq, 0) + 1
    past = [c for i, c in per.items() if i >= a.skip]
    arr = np.zeros(irq + 1); 
    for i, c in per.items(): arr[i] = c
    w300 = max((arr[i:i + 300].sum() / 300 for i in range(0, max(1, irq - 299), 300)), default=0)
    mx = max(past, default=0)
    name = os.path.basename(p).rsplit('.', 1)[0]
    flag = ' FAIL' if a.max is not None and mx > a.max else ''
    bad |= bool(flag)
    print(f'{name:18} {irq:7d} {tot:8d} {byt // 1024:8d} {len(past):8d} {mx:7d} {w300:8.2f}{flag}')
if a.max is not None: print('OVL CHECK ' + ('FAIL' if bad else f'PASS (at most {a.max} loads in an interrupt past the boot)'))
sys.exit(1 if bad else 0)
