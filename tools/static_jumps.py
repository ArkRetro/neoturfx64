#!/usr/bin/env python3
"""tools/static_jumps.py OUT.jsonl TRACE.jsonl...: the targets of the program's jump tables, read from the P ROM, as one
more trace (native_funcs.py load: "edges", "entries"): the captures ran some of them only, and the rest (an object type or
a state no capture has) would run in the interpreter, some 10 ms a step on the N64 (docs/P1_SIN_MAQUINA.md, P8). From the
code of the traces on, until nothing new comes in, the forms the program has:
  JMP/JSR (2,PC,Dn.W) and a run of BRA.W right after it: each BRA.W is a target;
  LEA (d,PC),An / MOVEA.L (0,An,Dm.W),An, or MOVEA.L (d,PC,Dm.W),An, and JMP or JSR (An): the longwords from there on, up to the first one
  that is neither 0 (an unused entry) nor an even address of the program's fixed part, or to the first of the table's own
  targets.
Code whose decoding meets an illegal word, or an instruction already there at another alignment, is left out."""
import json, sys
import os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from native_funcs import load, vectors, recover
from recomp68k import closure
out, traces = sys.argv[1], sys.argv[2:]
img, dec, insns, edges = load('build/prog/p68k.bin', 'build/rom/sp-s2.sp1', traces)
w = lambda a: img[a] << 8 | img[a + 1]
l = lambda a: w(a) << 16 | w(a + 2)
def table(x):
    """(targets, a routine each) of the JMP/JSR at x, or None"""
    if not 8 <= x < 0x100000 - 8: return None
    if w(x) in (0x4efb, 0x4ebb) and w(x + 2) & 0x8fff == 2:
        t, a = [], x + 4
        while w(a) == 0x6000: t.append(a); a += 4
        return t
    op = w(x)
    if op & 0xfff8 in (0x4ed0, 0x4e90):
        n = op & 7
        a = None
        if w(x - 8) == (0x41fa | n << 9) and w(x - 4) == (0x2070 | n << 9 | n) and w(x - 2) & 0x8fff == 0:
            d = w(x - 6); a = x - 6 + (d - 0x10000 if d & 0x8000 else d)
        elif w(x - 4) == (0x207b | n << 9) and w(x - 2) & 0x8f80 == 0: a = x - 2 + (w(x - 2) & 0x7f)
        if a is not None:
            t, end = [], 0x100000
            while a + 4 <= end:
                v = l(a)
                if v:
                    if v & 1 or v >= 0x100000 or v < 0x400: break
                    if v > a: end = min(end, v)
                    t.append(v)
                a += 4
            return t
    return None
occ = {b: k for k, v in insns.items() for b in range(k, k + v.length)}
E, ent, bad, tabs, done = {}, set(), 0, 0, set()
while True:
    new = False
    for x in sorted(set(insns) - done):
        done.add(x)
        if insns[x].op not in ('jmp', 'jsr') or insns[x].targets: continue
        t = table(x)
        if t is None: continue
        tabs += 1
        for a in t:
            if a not in insns:
                c = {k: v for k, v in closure(dec, {a}).items() if k not in insns}
                if not c or a not in c or any(v.flow == 'illegal' or v.op in ('linea', 'linef') for v in c.values()) \
                        or any(occ.get(b, k) != k for k, v in c.items() for b in range(k, k + v.length)):
                    bad += 1; continue
                insns.update(c); new = True
                for k, v in c.items():
                    for b in range(k, k + v.length): occ[b] = k
            if (x, a) not in edges: E[(x, a)] = 1
    if not new: break
_, _, old, oedges = load('build/prog/p68k.bin', 'build/rom/sp-s2.sp1', traces); n0 = len(old)
with open(out, 'w') as f: f.write(json.dumps({'edges': [[a, b, 1] for a, b in sorted(E)]}) + '\n')
print(f'{out}: {tabs} jump tables, {len(E)} targets that the traces do not have ({bad} left out), {len(insns) - n0} instructions more than their {n0}')
