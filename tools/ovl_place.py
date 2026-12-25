#!/usr/bin/env python3
"""Windows for the overlay groups (tools/native68k.py --ovl-place) from the order in which the code needed them.

nathost's NATHOST_OVLSEQ (native_rt.h nat_ovl_need, tools/check_native.sh NATIVE_OVL=1) writes, for one capture, every
group the code needed in its window, in order (uint16; 0xffff at each interrupt). That order does not depend on the
windows: a group is loaded when it is needed and its window holds another one, so with the windows given the loads
of a run are exactly those of the order (loads()). The groups go where the loads are fewest: c[g, h] counts the
times g was needed again after h had been needed since g's last time (with both in one window, each is a load of g);
each group then moves to the window where its c with the groups there is least, while that lowers the total, and
the result is kept only if the exact count (loads()) is lower than the windows given.

  tools/ovl_place.py --groups build/native/ovl/groups.txt --out build/native/ovl_place.txt build/meas/ovlseq_*.bin

On the N64 a group bigger than a window takes several (src/native/nat_nhw.c nat_ovl_span: its image's size over
NAT_OVL_WINDOW_BYTES, from novl.bin) and loading it puts out every group in the windows it covers; the host's build
gives every group one window, so its orders' loads do not show those. --novl PATH (a novl.bin of the same groups:
the images' sizes do not depend on their windows) makes the counts and the placement the N64's: a group's cost in a
window is its c with the groups whose windows overlap the ones it would cover, and a group of k windows goes in the
first 32 - k + 1 at most (where tools/link_cpu_overlays.py leaves it). tools/ovl_n64.py checks the novl.bin made.

groups.txt is the one of the build the orders came from (its group numbers); the output has a line per group, its
first function and its window, for native68k.py --ovl-place (which takes it for the group that starts with that
function).
"""
import argparse
import struct
import numpy as np


def read_novl(path):
    """novl.bin's table (tools/link_cpu_overlays.py link): each group's window (as linked) and size, the windows'
    count and bytes"""
    b = open(path, 'rb').read()
    if b[:3] != b'KOV': raise SystemExit(f'{path}: not a novl.bin')
    n, nw, wb = struct.unpack('>III', b[4:16])
    t = [struct.unpack('>III', b[16 + 12 * g:28 + 12 * g]) for g in range(n)]
    size = np.array([x[1] for x in t], np.int64)
    return np.array([x[2] & 0xff for x in t], np.int64), size, (size + wb - 1) // wb, nw, wb


def loads_span(seqs, win, span, skip, nw, size):
    """the N64's loads (native_rt.h nat_ovl_load: a group puts out every group in the windows it covers): total,
    past the boot, the most in one interrupt past it, the bytes loaded"""
    tot = past = mx = byt = 0
    win = win.tolist(); span = span.tolist(); size = size.tolist()
    for s, irq in seqs:
        res = [-1] * nw; cnt = {}
        for g, i in zip(s.tolist(), irq.tolist()):
            w = win[g]
            if res[w] == g: continue
            for x in range(w + span[g]):
                h = res[x]
                if h >= 0 and x + span[h] > w: res[x] = -1
            res[w] = g; tot += 1; byt += size[g]
            if i >= skip: past += 1; cnt[i] = cnt.get(i, 0) + 1
        if cnt: mx = max(mx, max(cnt.values()))
    return tot, past, mx, byt


def read_seq(path):
    v = np.fromfile(path, np.uint16)
    irq = np.cumsum(v == 0xffff)
    keep = v != 0xffff
    return v[keep].astype(np.int64), irq[keep]


def loads(seqs, win, skip):
    """the loads of each capture's order with these windows: total, past the first `skip` interrupts, the most in one
    interrupt past them"""
    tot = past = mx = 0
    for s, irq in seqs:
        if not len(s): continue
        w = win[s]
        o = np.argsort(w, kind='stable')
        ss, ww = s[o], w[o]
        new = np.ones(len(ss), bool)
        new[1:] = (ss[1:] != ss[:-1]) | (ww[1:] != ww[:-1])
        li = irq[o][new]
        tot += len(li); p = li[li >= skip]; past += len(p)
        if len(p): mx = max(mx, int(np.bincount(p).max()))
    return tot, past, mx


def pairs(seqs, ng):
    c = np.zeros((ng, ng), np.float64)
    for s, _ in seqs:
        last = np.full(ng, -1, np.int64)
        for t, g in enumerate(s.tolist()):
            lg = last[g]
            if lg >= 0:
                m = last > lg
                c[g, m] += 1
            last[g] = t
    return c


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--groups', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--windows', type=int, default=32)
    ap.add_argument('--skip', type=int, default=200, help='interrupts from power-on not counted in "past" (the boot)')
    ap.add_argument('--novl', help="a novl.bin of these groups: the N64's spans (see above)")
    ap.add_argument('--keep', help='an earlier --out: the groups that start with its functions stay in its windows, and only '
                    'the others are placed (the windows of measured code, and the I-cache sets with them, do not move)')
    ap.add_argument('seq', nargs='+')
    a = ap.parse_args()
    first, win0 = [], []
    for ln in open(a.groups):
        f = ln.split()
        if f: win0.append(int(f[1])); first.append(f[2])
    ng, nw = len(first), a.windows
    win0 = np.array(win0, np.int64)
    seqs = [read_seq(p) for p in a.seq]
    c = pairs(seqs, ng)
    s = c + c.T
    if a.novl:
        lwin, size, span, nwb, _ = read_novl(a.novl)
        if len(size) != ng or nwb != nw: raise SystemExit(f'{a.novl}: {len(size)} groups, {nwb} windows; groups.txt has {ng}, --windows {nw}')
        cnt = lambda w_: loads_span(seqs, w_, span, a.skip, nw, size)
        r0 = cnt(lwin)
        print('as linked (novl.bin): %d loads, %d past the boot, at most %d in one interrupt, %d KB' % (r0[0], r0[1], r0[2], r0[3] // 1024))
        win0 = np.where(win0 + span > nw, nw - span, win0)   # (where the link puts the ones that do not fit)
    else:
        span = np.ones(ng, np.int64)
        cnt = lambda w_: loads(seqs, w_, a.skip)
        r0 = cnt(win0)
        print('given windows: %d loads, %d past the boot, at most %d in one interrupt' % r0[:3])
    def costs(g, win):   # g's cost in each window: its c with the placed groups whose windows overlap its own
        cost = np.full(nw, np.inf); placed = win >= 0; placed[g] = False
        hi = win + span
        for w in range(nw - int(span[g]) + 1):
            ov = placed & (win < w + span[g]) & (hi > w)
            cost[w] = s[g, ov].sum()
        return cost
    # from scratch: the groups needed most first, each to the window with least c with the groups there
    win = np.full(ng, -1, np.int64)
    kept = dict(ln.split()[:2] for ln in open(a.keep) if ln.strip()) if a.keep else {}
    for g in range(ng):
        if first[g] in kept and int(kept[first[g]]) + span[g] <= nw: win[g] = int(kept[first[g]])
    fixed = win >= 0
    if a.keep: print(f'{int(fixed.sum())} groups kept, {int((~fixed).sum())} to place')
    used = np.bincount(np.concatenate([q for q, _ in seqs]), minlength=ng)
    for g in sorted(range(ng), key=lambda g: (-used[g], g)):
        if fixed[g]: continue
        cost = costs(g, win)
        n_in = np.bincount(win[win >= 0], minlength=nw)
        win[g] = min(range(nw), key=lambda w: (cost[w], n_in[w], w))
    for it in range(50):
        moved = 0
        for g in range(ng):
            if fixed[g]: continue
            cost = costs(g, win)
            w = int(np.argmin(cost))
            if cost[w] < cost[win[g]]: win[g] = w; moved += 1
        if not moved: break
    got = cnt(win)
    print('placed: %d loads, %d past the boot, at most %d in one interrupt' % got[:3] + (', %d KB' % (got[3] // 1024) if a.novl else ''))
    if a.novl:
        for p, q in zip(a.seq, seqs):   # past 30 steps: what is still loaded again and again
            r = loads_span([q], win, span, 30, nw, size); n = max(1, int(q[1].max(initial=1)) - 30)
            print(f'  {p.split("/")[-1]}: {r[1] / n:.3f} loads per step, at most {r[2]} in one')
    best = win if a.keep or got[0] < r0[0] else win0
    with open(a.out, 'w') as f:
        for g in range(ng): f.write(f'{first[g]} {best[g]}\n')


if __name__ == '__main__':
    main()
