#!/usr/bin/env python3
"""tools/ym2610/fmv_sched.py: writes src/audio/rsp/rsp_fmv_sched.inc, the macros of rsp_fmv.S's pair loop.

rsp_fmv.S computes operator 1 of the next pair (stream B: the feedback chain, sample n' then n' + 1, half vectors)
while operators 2-4 of this pair run (stream A: full vectors). Each stream is the same instruction list as the
earlier one-stage-at-a-time code (OPSTAGE), with its own registers; this script only interleaves the two lists,
keeping each one's order. Rules that keep the result equal to running A and B one after the other:
  * the registers and DMEM scratch of the two streams are disjoint (below);
  * VCO (carry / not-equal) and VCC (compare) are shared: a stream's span from a carry-producing vaddc to the
    vaddc that leaves the carry at 0, and from a compare to its vmrg, is locked; while one stream is locked the
    other one issues no instruction that reads or writes VCO or VCC (vadd, vsub, vaddc, vne, veq, vlt, vmrg);
  * the accumulator: neither stream reads it (single vmudl / vmudm only).
The order: a greedy first order, then simulated annealing over swaps of neighbouring instructions of different
streams, scored in ares' RSP model (rsp.hpp: Pipeline's stalls, canDualIssue's pairs of
one scalar-unit and one vector-unit instruction).
Usage: python3 tools/ym2610/fmv_sched.py > src/audio/rsp/rsp_fmv_sched.inc
"""
import re

VFLAG = {'vadd', 'vsub', 'vaddc', 'vne', 'veq', 'vlt', 'vmrg'}


def stage(r, ph, env, halves, sc):
    """compute_volume (the earlier OPSTAGE): r = registers, ph / env = record offsets (from s5), halves = lanes
    0-3 (0), 4-7 (8) or both, sc = scratch offsets (sin, pow, mul) and the 8 scalar registers."""
    v5, v6, v7, v8, v9, v29, v30 = r
    sin, pw, mul, s = sc
    L = [f'ldv {v5}, 0, {ph}, s5', f'ldv {v5}, 8, {ph + 72}, s5',
         f'ldv {v6}, 0, {env}, s5', f'ldv {v6}, 8, {env + 72}, s5',
         'LOCK', f'vaddc {v8}, {v5}, {v29}', f'vaddc {v7}, {v8}, {v8}', f'vand {v7}, {v7}, $v31.e5',
         f'vaddc {v7}, {v7}, $v31.e1', 'UNLOCK', f'sqv {v7}, 0, {sin}, t8']
    for b in halves:
        L += [f'lhu {s[i]}, ({sin + b + 2 * i})(t8)' for i in range(4)]
        L += [f'lsv {v9}, ({b + 2 * i}), 0, {s[i]}' for i in range(4)]
    L += [f'vand {v30}, {v8}, $v02', 'LOCK', f'vne {v30}, {v30}, vzero', f'vnor {v7}, vzero, vzero',
          f'vmrg {v8}, {v7}, vzero', 'UNLOCK',
          f'vand {v30}, {v5}, $v03', 'LOCK', f'veq {v30}, {v30}, vzero', f'vmrg {v5}, {v7}, vzero', 'UNLOCK',
          f'vadd {v7}, {v9}, {v6}',
          f'vand {v30}, {v7}, $v31.e0', f'vadd {v30}, {v30}, {v30}', f'vadd {v30}, {v30}, $v31.e2',
          f'sqv {v30}, 0, {pw}, t8',
          f'vmudl {v30}, {v7}, $v31.e4', f'vadd {v30}, {v30}, {v30}', f'vadd {v30}, {v30}, $v31.e3',
          f'sqv {v30}, 0, {mul}, t8']
    for b in halves:
        L += [f'lhu {s[i]}, ({pw + b + 2 * i})(t8)' for i in range(4)]
        L += [f'lhu {s[4 + i]}, ({mul + b + 2 * i})(t8)' for i in range(4)]
        L += [f'lsv {v6}, ({b + 2 * i}), 0, {s[4 + i]}' for i in range(4)]
        L += [f'lsv {v9}, ({b + 2 * i}), 0, {s[i]}' for i in range(4)]
    L += [f'vand {v6}, {v6}, {v5}', f'vmudl {v9}, {v9}, {v6}', f'vxor {v9}, {v9}, {v8}', f'vsub {v9}, {v9}, {v8}']
    return L


# stream A: operators 2-4 of this pair (O1 in $v10), masks from MASKBUF (t7) into $v26-$v28
RA = ['$v05', '$v06', '$v07', '$v08', '$v09', '$v29', '$v30']
SA = (0, 16, 32, ['t0', 't1', 't2', 't3', 't4', 't5', 't6', 't9'])
# stream B: operator 1 of a pair: $v12-$v14 the feedback state, $v23 ACT, $v24 FBMUL of that pair
RB = ['$v16', '$v17', '$v18', '$v19', '$v20', '$v21', '$v22']
SB = (64, 80, 96, ['a0', 'a1', 'a2', 'a3', 'v0', 'v1', 's0', 'fp'])


def stream_a():
    v7, v9, v29, v30 = '$v07', '$v09', '$v29', '$v30'
    L = ['lqv $v26, 0, 16, t7',
         f'vand {v7}, $v10, $v26', f'vmudm {v29}, {v7}, $v03']
    L += stage(RA, 24, 32, [0, 8], SA)
    L += [f'vor $v11, vzero, {v9}', 'lqv $v26, 0, 32, t7', 'lqv $v27, 0, 48, t7',
          f'vand {v7}, $v10, $v26', f'vand {v30}, $v11, $v27', f'vadd {v7}, {v7}, {v30}', f'vmudm {v29}, {v7}, $v03']
    L += stage(RA, 40, 48, [0, 8], SA)
    L += [f'vor $v15, vzero, {v9}', 'lqv $v26, 0, 64, t7', 'lqv $v27, 0, 80, t7', 'lqv $v28, 0, 96, t7',
          f'vand {v7}, $v10, $v26', f'vand {v30}, $v11, $v27', f'vadd {v7}, {v7}, {v30}',
          f'vand {v30}, $v15, $v28', f'vadd {v7}, {v7}, {v30}', f'vmudm {v29}, {v7}, $v03']
    L += stage(RA, 56, 64, [0, 8], SA)
    return L


def stream_b(ro, odd):
    """operator 1 of the pair at s5 + ro, sample n then n + 1 (the earlier code from Masked to the O1 vor); with
    `odd` samples left at that pair (s7 - ro / 72) == 1 the state after sample n is saved to FBV (odd count)"""
    v5, v6, v7, v8, v9, v29, v30 = RB
    L = ['vor $v12, vzero, $v13', 'vor $v13, vzero, $v14', f'vadd {v7}, $v12, $v13', f'vmudm {v29}, {v7}, $v24']
    L += stage(RB, ro + 8, ro + 16, [0], SB)
    L += ['LOCK', f'vne {v30}, $v23, vzero', f'vmrg $v14, {v9}, $v14', 'UNLOCK', f'sdv {v9}, 0, 112, t8',
          ['li a0, %d' % odd, 'bne s7, a0, 8f', 'li a0, %lo(FBV)', 'sqv $v12, 0, 0, a0', 'sqv $v13, 0, 16, a0',
           'sqv $v14, 0, 32, a0', '8:'],
          'vor $v12, vzero, $v13', 'vor $v13, vzero, $v14', f'vadd {v7}, $v12, $v13', f'sdv {v7}, 0, 120, t8',
          f'ldv {v7}, 8, 120, t8', f'vmudm {v29}, {v7}, $v24']
    L += stage(RB, ro + 8, ro + 16, [8], SB)
    L += ['sdv $v14, 0, 120, t8', f'ldv {v7}, 8, 120, t8', 'LOCK', f'vne {v30}, $v23, vzero',
          f'vmrg {v7}, {v9}, {v7}', 'UNLOCK', f'sdv {v7}, 8, 120, t8', 'ldv $v14, 0, 120, t8',
          f'ldv {v9}, 0, 112, t8']   # O1 of that pair: lanes 0-3 sample n, 4-7 sample n + 1
    return L


def regs(ins):
    """(defined, used) registers of one instruction: vector as 'vNN', scalar by name"""
    if isinstance(ins, list):
        return set(), set()
    op, _, rest = ins.partition(' ')
    a = [x.strip() for x in rest.split(',')]
    vec = lambda x: {x.split('.')[0][1:]} if x.startswith('$v') else set()
    if op.startswith('v'):
        d = vec(a[0])
        u = set().union(*[vec(x) for x in a[1:]])
        return d, u
    if op in ('lqv', 'ldv', 'lsv'):
        return vec(a[0]), {a[3]}
    if op in ('sqv', 'sdv', 'ssv'):
        return set(), vec(a[0]) | {a[3]}
    if op == 'lhu':
        m = re.match(r'(\w+), .*\((\w+)\)$', rest)
        return {m.group(1)}, {m.group(2)}
    return set(), set()


def flagop(ins):
    return isinstance(ins, list) or ins.split(' ')[0] in VFLAG


def info(ins):
    """ares' OpInfo for one instruction: vector unit, GPR / VR use and def, control registers, load / store"""
    if isinstance(ins, list):
        return None
    op = ins.split(' ')[0]
    d, u = regs(ins)
    vd = {r for r in d if r.startswith('v') and r[1:].isdigit()}
    vu = {r for r in u if r.startswith('v') and r[1:].isdigit()}
    rd, ru = d - vd, u - vu
    vc_def = {'vaddc': {'vco'}, 'vadd': {'vco'}, 'vsub': {'vco'}, 'vne': {'vco', 'vcc'}, 'veq': {'vco', 'vcc'},
              'vlt': {'vco', 'vcc'}}.get(op, set())
    vc_use = {'vadd': {'vco'}, 'vsub': {'vco'}, 'vne': {'vco'}, 'veq': {'vco'}, 'vlt': {'vco'},
              'vmrg': {'vcc'}}.get(op, set())
    return dict(vector=op.startswith('v'), vd=vd, vu=vu, rd=rd, ru=ru, vcd=vc_def, vcu=vc_use,
                load=op in ('lhu', 'lqv', 'ldv', 'lsv'), store=op in ('sqv', 'sdv', 'ssv'))


def cycles(seq):
    """cycles of a straight sequence in ares' RSP model (rsp.hpp Pipeline, canDualIssue)"""
    prev = [dict(load=False, r=set(), v=set()) for _ in range(3)]
    c, i = 0, 0
    ops = [info(x) for x in seq]

    def stall():
        nonlocal c
        prev.insert(0, dict(load=False, r=set(), v=set())); prev.pop(); c += 1
    while i < len(ops):
        o0 = ops[i]
        if o0 is None:              # a branch group: counted as a barrier of its length
            prev = [dict(load=False, r=set(), v=set()) for _ in range(3)]; c += len(seq[i]); i += 1; continue
        cur = [o0]
        if i + 1 < len(ops) and ops[i + 1] is not None:
            o1 = ops[i + 1]
            if o0['vector'] != o1['vector'] and not (o0['vd'] & (o1['vu'] | o1['vd'])) \
                    and not (o0['vcd'] & (o1['vcu'] | o1['vcd'])):
                cur.append(o1)
        i += len(cur)
        ru = set().union(*[o['ru'] for o in cur]); vu = set().union(*[o['vu'] for o in cur])
        if ru & prev[0]['r']: stall(); stall()
        elif ru & prev[1]['r']: stall()
        if vu & prev[0]['v']: stall(); stall(); stall()
        elif vu & prev[1]['v']: stall(); stall()
        elif vu & prev[2]['v']: stall()
        if any(o['store'] for o in cur):
            while prev[1]['load']: stall()
        prev.insert(0, dict(load=any(o['load'] for o in cur), r=set().union(*[o['rd'] for o in cur]),
                            v=set().union(*[o['vd'] for o in cur])))
        prev.pop(); c += 1
    return c


def tag(L, s):
    """the instructions of stream s as (instruction, stream, lock region or None, is a VCO / VCC instruction)"""
    out, reg, n = [], None, 0
    for x in L:
        if x == 'LOCK':
            reg = (s, n); n += 1
        elif x == 'UNLOCK':
            reg = None
        else:
            out.append((x, s, reg, flagop(x)))
    return out


def legal(seq, k):
    """seq[k] and seq[k + 1] (different streams) may change places: afterwards no VCO / VCC instruction of one
    stream lies inside a lock region of the other (a region runs from its first to its last instruction)"""
    x, y = seq[k], seq[k + 1]
    # y moves before x: inside x's region if x is not that region's first instruction
    if x[2] is not None and y[3] and k > 0 and any(z[2] == x[2] for z in seq[:k]):
        return False
    # x moves after y: inside y's region if y is not that region's last instruction
    if y[2] is not None and x[3] and any(z[2] == y[2] for z in seq[k + 2:]):
        return False
    return True


def greedy(a, b):
    """first order: the instruction whose sources wait least (a vector result read 1, 2 or 3 instructions later
    costs 3, 2 or 1 stalls, a scalar one 2 or 1), under the VCO / VCC rule; ties alternate"""
    q = [tag(a, 0), tag(b, 1)]
    out, hist, turn = [], [], 0
    open_reg = [None, None]          # the lock region a stream is inside of
    left = {}                        # instructions left in each region
    for t in q[0] + q[1]:
        if t[2] is not None:
            left[t[2]] = left.get(t[2], 0) + 1

    def cost(ins):
        d, u = regs(ins)
        c = 0
        for k, h in enumerate(hist[-3:][::-1]):
            for r in u & h:
                c = max(c, (3 - k) if r.startswith('v') and r[1:].isdigit() else max(0, 2 - k))
        return c
    while q[0] or q[1]:
        cand = []
        for s in (0, 1):
            if not q[s]:
                continue
            t = q[s][0]
            o = open_reg[1 - s]
            if o is not None and (t[3] or t[2] is not None):
                continue
            cand.append((cost(t[0]), 0 if s == turn else 1, s))
        if not cand:
            raise SystemExit('fmv_sched: deadlock')
        _, _, s = min(cand)
        t = q[s].pop(0)
        out.append(t)
        if t[2] is not None:
            left[t[2]] -= 1
            open_reg[s] = t[2] if left[t[2]] else None
        hist = (hist + [set() if isinstance(t[0], list) else regs(t[0])[0]])[-3:]
        turn = 1 - s
    return out


def interleave(a, b, iters=1500000):
    """the greedy order, then simulated annealing over swaps of neighbouring instructions of the two streams (a
    fixed seed and number of steps: the same output every run), scored by the cycles of ares' RSP model around
    the swap; the best whole sequence is kept"""
    import math, random
    rnd = random.Random(1)
    seq = greedy(a, b)
    full = lambda s: cycles([t[0] for t in s])
    cur = best = full(seq)
    keep = list(seq)
    W, n = 24, len(seq)
    for it in range(iters):
        T = max(0.05, 3.0 * (1 - it / iters))
        k = rnd.randrange(n - 1)
        if seq[k][1] == seq[k + 1][1] or isinstance(seq[k][0], list) or isinstance(seq[k + 1][0], list):
            continue
        if not legal(seq, k):
            continue
        lo, hi = max(0, k - W), min(n, k + W)
        old = cycles([t[0] for t in seq[lo:hi]])
        seq[k], seq[k + 1] = seq[k + 1], seq[k]
        d = cycles([t[0] for t in seq[lo:hi]]) - old
        if d <= 0 or rnd.random() < math.exp(-d / T):
            cur += d
            if cur < best:
                cur = full(seq)
                if cur < best:
                    best, keep = cur, list(seq)
        else:
            seq[k], seq[k + 1] = seq[k + 1], seq[k]
    check(keep)
    return [t[0] for t in keep]


def check(seq):
    """the rule on the finished order: inside each lock region no VCO / VCC instruction of the other stream"""
    span = {}
    for i, t in enumerate(seq):
        if t[2] is not None:
            span[t[2]] = (span.get(t[2], (i, i))[0], i)
    for r, (i0, i1) in span.items():
        if any(t[1] != r[0] and (t[3] or t[2] is not None) for t in seq[i0:i1 + 1]):
            raise SystemExit('fmv_sched: VCO / VCC rule broken in region %s' % (r,))


def emit(name, lst):
    print(f'.macro {name}')
    for ins in lst:
        if isinstance(ins, list):
            for x in ins:
                print(f'    {x}' if not x.endswith(':') else x)
        else:
            print(f'    {ins}')
    print('.endm\n')


if __name__ == '__main__':
    import sys
    if sys.argv[1:] == ['--cycles']:
        seq = lambda L: [x for x in L if x not in ('LOCK', 'UNLOCK')]
        print('one after the other', cycles(seq(stream_a()) + seq(stream_b(144, 3))),
              'interleaved', cycles(interleave(stream_a(), stream_b(144, 3))))
        sys.exit(0)
    print('# Generated by tools/ym2610/fmv_sched.py (the rules and the registers are there): do not edit.\n')
    seq = lambda L: [x for x in L if x not in ('LOCK', 'UNLOCK')]
    emit('FMV_OP1_FIRST', seq(stream_b(0, 1)))                 # the chunk's first pair, alone
    emit('FMV_PAIR', interleave(stream_a(), stream_b(144, 3)))  # this pair's ops 2-4 + the next pair's op 1
