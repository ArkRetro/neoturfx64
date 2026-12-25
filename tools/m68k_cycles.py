#!/usr/bin/env python3
"""68000 instruction timing (MC68000 User's Manual, section 8: clock periods
with no wait states), used by tools/recomp68k.py and checked against MAME
0.264 traces with --check (docs/CPU.md).

cycles(insn) returns (base, dyn) where base is the fixed part and dyn names
the run-time part the generated code adds:
  None              nothing
  ('bcc', t, nt)    t if the branch is taken, nt if not
  ('dbcc', ...)     12 condition true / 10 branch / 14 counter expired
  ('shift', k)      + k per bit of shift count (count from a register)
  ('scc',)          + 2 when the condition is true (Dn destination)
  ('bitreg',)       + 2 when the bit number is >= 16 (BCHG/BCLR/BSET on Dn)
  ('mulu',) ('muls',) ('divu',) ('divs',)   data-dependent (see m68k_rt.h)
"""
import sys

# effective address calculation time: (byte/word, long)
EA = {'d': (0, 0), 'a': (0, 0), 'ind': (4, 8), 'postinc': (4, 8), 'predec': (6, 10),
      'disp': (8, 12), 'idx': (10, 14), 'absw': (8, 12), 'absl': (12, 16),
      'pcdisp': (8, 12), 'pcidx': (10, 14), 'imm': (4, 8)}
# MOVE destination write time: (byte/word, long)
MOVE_DST = {'d': (0, 0), 'a': (0, 0), 'ind': (4, 8), 'postinc': (4, 8), 'predec': (4, 8),
            'disp': (8, 12), 'idx': (10, 14), 'absw': (8, 12), 'absl': (12, 16)}
LEA = {'ind': 4, 'disp': 8, 'idx': 12, 'absw': 8, 'absl': 12, 'pcdisp': 8, 'pcidx': 12}
PEA = {'ind': 12, 'disp': 16, 'idx': 20, 'absw': 16, 'absl': 20, 'pcdisp': 16, 'pcidx': 20}
JMP = {'ind': 8, 'disp': 10, 'idx': 14, 'absw': 10, 'absl': 12, 'pcdisp': 10, 'pcidx': 14}
JSR = {'ind': 16, 'disp': 18, 'idx': 22, 'absw': 18, 'absl': 20, 'pcdisp': 18, 'pcidx': 22}
MOVEM_M2R = {'ind': 12, 'postinc': 12, 'disp': 16, 'idx': 18, 'absw': 16, 'absl': 20, 'pcdisp': 16, 'pcidx': 18}
MOVEM_R2M = {'ind': 8, 'predec': 8, 'disp': 12, 'idx': 14, 'absw': 12, 'absl': 16}


def ea(o, size):
    return EA[o[0]][1 if size == 'l' else 0]


def cycles(i):
    op, sz, ops = i.op, i.size, i.ops
    L = sz == 'l'
    k0 = ops[0][0] if ops else None
    if op in ('move', 'movea') and ops[1][0] in MOVE_DST and k0 not in ('sr', 'usp'):
        return 4 + ea(ops[0], sz) + MOVE_DST[ops[1][0]][1 if L else 0], None
    if op == 'move' and ops[1][0] in ('sr', 'ccr'): return 12 + ea(ops[0], 'w'), None
    if op == 'move' and k0 == 'sr': return (6 if ops[1][0] == 'd' else 8 + ea(ops[1], 'w')), None
    if op == 'move' and 'usp' in (k0, ops[1][0]): return 4, None
    if op == 'moveq': return 4, None
    if op == 'lea': return LEA[k0], None
    if op == 'pea': return PEA[k0], None
    if op in ('clr', 'neg', 'negx', 'not'):
        if k0 == 'd': return (6 if L else 4), None
        return (12 if L else 8) + ea(ops[0], sz), None
    if op == 'nbcd': return (6 if k0 == 'd' else 8 + ea(ops[0], 'b')), None
    if op == 'tst': return 4 + ea(ops[0], sz), None
    if op == 'tas': return (4 if k0 == 'd' else 14 + ea(ops[0], 'b')), None
    if i.cc is not None and op.startswith('s') and i.flow == 'seq':
        if k0 == 'd': return 4, ('scc',)
        return 8 + ea(ops[0], 'b'), None
    if op in ('add', 'sub', 'and', 'or', 'cmp', 'eor'):
        d = ops[1]
        if d[0] == 'd' and op != 'eor':
            if not L: return 4 + ea(ops[0], sz), None
            if op == 'cmp': return 6 + ea(ops[0], sz), None
            return 6 + ea(ops[0], sz) + (2 if k0 in ('d', 'a', 'imm') else 0), None
        if d[0] == 'd':  # eor Dn,Dn
            return (8 if L else 4), None
        return (12 if L else 8) + ea(d, sz), None
    if op in ('adda', 'suba'):
        if not L: return 8 + ea(ops[0], 'w'), None
        return 6 + ea(ops[0], 'l') + (2 if k0 in ('d', 'a', 'imm') else 0), None
    if op == 'cmpa': return 6 + ea(ops[0], sz), None
    if op in ('addi', 'subi', 'andi', 'ori', 'eori', 'cmpi'):
        d = ops[1]
        if d[0] in ('sr', 'ccr'): return 20, None
        if d[0] == 'd':
            if op == 'cmpi': return (14 if L else 8), None
            return (16 if L else 8), None
        if op == 'cmpi': return (12 if L else 8) + ea(d, sz), None
        return (20 if L else 12) + ea(d, sz), None
    if op in ('addq', 'subq'):
        d = ops[1]
        if d[0] == 'a': return 8, None
        if d[0] == 'd': return (8 if L else 4), None
        return (12 if L else 8) + ea(d, sz), None
    if op in ('addx', 'subx'):
        if k0 == 'd': return (8 if L else 4), None
        return (30 if L else 18), None
    if op in ('abcd', 'sbcd'): return (6 if k0 == 'd' else 18), None
    if op == 'cmpm': return (20 if L else 12), None
    if op in ('mulu', 'muls'): return 38 + ea(ops[0], 'w'), (op,)
    if op in ('divu', 'divs'): return ea(ops[0], 'w'), (op,)
    if op == 'ext' or op == 'swap': return 4, None
    if op == 'exg': return 6, None
    if op == 'link': return 16, None
    if op == 'unlk': return 12, None
    if op == 'movem':
        n = bin((ops[0] if ops[0][0] == 'regs' else ops[1])[1]).count('1')
        per = 8 if L else 4
        if ops[0][0] == 'regs': return MOVEM_R2M[ops[1][0]] + per * n, None
        return MOVEM_M2R[k0] + per * n, None
    if op == 'movep': return (24 if L else 16), None
    if op in ('btst', 'bchg', 'bclr', 'bset'):
        d = ops[1]; imm = k0 == 'imm'
        if d[0] == 'd':
            if op == 'btst': return (10 if imm else 6), None
            base = {'bchg': 8, 'bset': 8, 'bclr': 10}[op] + (4 if imm else 0)
            return base - 2, ('bitreg',)
        if op == 'btst': return (8 if imm else 4) + ea(d, 'b'), None
        return (12 if imm else 8) + ea(d, 'b'), None
    if op[:2] in ('as', 'ls', 'ro') and op[-1] in 'lr':
        if len(ops) == 1: return 8 + ea(ops[0], 'w'), None
        base = 8 if L else 6
        if ops[0][0] == 'imm': return base + 2 * ops[0][1], None
        return base, ('shift', 2)
    if op == 'bra': return 10, None
    if op == 'bsr': return 18, None
    if i.flow == 'cond': return 0, ('bcc', 10, 8 if i.size == 's' else 12)
    if i.flow == 'dbcc': return 0, ('dbcc',)
    if op == 'jmp': return JMP[k0], None
    if op == 'jsr': return JSR[k0], None
    if op == 'rts': return 16, None
    if op in ('rte', 'rtr'): return 20, None
    if op == 'nop': return 4, None
    if op == 'stop': return 4, None
    if op == 'reset': return 132, None
    if op == 'trap': return 34, None
    if op == 'chk': return 10 + ea(ops[0], 'w'), None
    if op == 'trapv': return 4, None
    if op in ('illegal', 'linea', 'linef'): return 34, None   # exception processing
    return None, ('unknown',)


def check(trace_path, image, bios):
    """Compares predicted cycles with the deltas of a MAME 'trace ... noloop'
    whose lines start with totalcycles (tools/mame/trace_cycles.lua)."""
    import re, collections
    sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parent))
    from recomp68k import Space, SpaceDecoder
    dec = SpaceDecoder(Space(image, bios))
    rows = []
    for line in open(trace_path, errors='replace'):
        m = re.match(r'^(\d+) ([0-9A-F]{6}): ', line)
        if m: rows.append((int(m.group(1)), int(m.group(2), 16)))
        elif 'interrupted' in line: rows.append(None)
    stats = collections.Counter(); bad = collections.Counter(); ex = {}
    for j in range(len(rows) - 1):
        a, b = rows[j], rows[j + 1]
        if a is None or b is None or not (a[1] < 0x100000 or a[1] >= 0xc00000): continue
        i = dec.decode(a[1]); d = b[0] - a[0]
        base, dyn = cycles(i)
        if base is None: stats['unknown'] += 1; continue
        taken = b[1] != a[1] + i.length
        if i.targets and i.targets[0] == a[1] + i.length: stats['ambiguous'] += 1; continue
        if dyn is None: pred = base
        elif dyn[0] == 'bcc': pred = dyn[1] if taken else dyn[2]
        elif dyn[0] == 'dbcc': pred = None if not taken else 10   # 12/14 need the condition
        else: pred = None
        if pred is None: stats['dynamic'] += 1; continue
        if pred == d: stats['ok'] += 1
        else:
            k = (i.op, i.size, tuple(o[0] for o in i.ops), pred, d); bad[k] += 1; ex.setdefault(k, f'{a[1]:06X} {i.text()}')
    print(dict(stats))
    for k, n in bad.most_common(40): print(n, k, ex[k])
    return not bad


if __name__ == '__main__':
    from pathlib import Path
    img = Path(sys.argv[2] if len(sys.argv) > 2 else 'build/prog/p68k.bin').read_bytes()[:0x100000]
    braw = Path('build/rom/sp-s2.sp1').read_bytes()
    bios = bytearray(len(braw)); bios[0::2] = braw[1::2]; bios[1::2] = braw[0::2]
    sys.exit(0 if check(sys.argv[1], img, bytes(bios)) else 1)
