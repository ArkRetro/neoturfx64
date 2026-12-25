#!/usr/bin/env python3
"""tools/code_pointers.py OUT.jsonl [TRACE.jsonl...]: the targets of a program's indirect JMP / JSR, read from the ROM, as
one more trace of tools/native68k.py ("edges", "entries"), for a game whose code pointers are the ROM's own longwords
(turfmast, docs/TURFMAST_NATIVO.md): object routines stored by MOVE.L #routine,(A6), VBlank jobs by LEA routine,A0,
tables of routines after MOVEA.L (d,PC,Dn.W),An / JMP (An), and routine pointers inside data scripts.

A longword or a LEA / PEA operand is taken as a routine when
  - its code, followed to its ends, decodes with no illegal, line A or line F word, stays in the ROM and shares no
    byte with code already there at another alignment; and
  - an instruction that is code names it (MOVE.L #x, MOVEA.L #x, LEA x, PEA x), or it is in a table read by MOVEA.L
    (d,PC,Dn.W),An, or it is a longword of the data and what is before it ends a routine or a jump (RTS, RTE, BRA,
    JMP: a routine starts there) or it lies beside another routine's pointer.
Too much taken only costs cartridge room: a routine nothing points to never runs. Too little stops the game on the
error screen with the address (native_rt.h NAT_NOINTERP): nothing is guessed at run time.
With traces it says how many of the targets seen there it finds without them."""
import json, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from native_funcs import load, vectors
IMG, BIOS, LIM = 'build/prog/p68k.bin', 'build/rom/sp-s2.sp1', 0x100000
lost = {}   # certain ones that do not decode: where they are named
def closure(dec, seeds):
    """recomp68k.py's, ended too at a TRAP: turfmast's TRAP #15 is an assertion, data after it (0x80B72)"""
    insns, work = {}, list(seeds)
    while work:
        a = work.pop()
        while a not in insns:
            try: i = dec.decode(a)
            except ValueError: break
            insns[a] = i; work += [t for t in i.targets if t not in insns]
            if i.flow in ('jump', 'ret', 'ijump', 'stop', 'illegal', 'trap') or i.op in ('linea', 'linef', 'trap'): break
            a += i.length
    return insns
def solve(traces, **k):
    """again from the start without the data's routines that covered one the code names, until there are none"""
    ban = set()
    while True:
        n = len(ban); r = solve1(traces, ban, **k)
        if len(ban) == n: return r
def solve1(traces, ban, heads=(0x122, 0x128, 0x12e, 0x134)):
    img, dec, insns, edges = load(IMG, BIOS, traces)
    rom = open(IMG, 'rb').read()
    w = lambda a: rom[a] << 8 | rom[a + 1]
    l = lambda a: w(a) << 16 | w(a + 2)
    # root: what brought an instruction in, unless it is certain: (rank, routine). The rank of a routine: 3, certain: the
    # code hands it to the calls that make an object (0x4C6, 0x540: A1) or a VBlank job (0xD510: A0), stores it (MOVE.L
    # #x,(An), or in IRQ2's pointer 0x102EA8), or jumps through the table that has it; 2: the code names it some other
    # way; 1: the ROM's data has it. What a routine brings in has at most its own rank. A routine that covers another at
    # a different alignment: the one of the higher rank stays, else the first
    occ, bad, root = {}, {}, {}
    def add(c, r=None):
        insns.update(c)
        for k, v in c.items():
            if r is not None: root[k] = r
            for b in range(k, k + v.length): occ[b] = k
    add(dict(insns)); add(closure(dec, set(vectors(img, dec).values()) | set(heads)))
    a = 0x400   # the first objects (0x428): {object, routine}
    while w(a) == 0x10: add({k: v for k, v in closure(dec, {l(a + 4)}).items() if k not in insns}); a += 8
    def routine(a, rk=3):
        """the new code of a routine at a, or None"""
        if a in insns: return {}
        if bad.get(a, 0) >= rk: return None
        bad[a] = rk
        if a & 1 or not 0x400 <= a < LIM or w(a) == 0: return None
        try: c = {k: v for k, v in closure(dec, {a}).items() if k not in insns}
        except Exception: return None
        if a not in c or any(v.flow == 'illegal' or v.op in ('illegal', 'linea', 'linef') or v.op.startswith('line') for v in c.values()): return None
        cl = {occ[b] for k, v in c.items() for b in range(k, k + v.length) if occ.get(b, k) != k}
        if cl:
            if any(x not in root or root[x][0] >= rk for x in cl): return None
            out = {root[x] for x in cl}; ban.update(out)   # those go, with all that came from them
            for k in [k for k, r in root.items() if r in out]:
                for b in range(k, k + insns[k].length): occ.pop(b, None)
                del insns[k], root[k]; done.discard(k)
            ent.difference_update(r for _, r in out); bad.clear()
            return routine(a, rk)
        if any(k + v.length > LIM and k < LIM for k, v in c.items()): return None
        if any(k < LIM and w(k) < 0x3a and (w(k + 2) == 0 or k + v.length in c and w(k + v.length) < 0x3a) for k, v in c.items()): return None   # (ORI.B #0 or two running: small data words)
        s = {}   # (two of its own instructions over each other)
        for k, v in c.items():
            for b in range(k, k + v.length):
                if s.setdefault(b, k) != k: return None
        del bad[a]; return c
    def ended(a):   # what is before a ends a routine
        return w(a - 2) in (0x4e75, 0x4e73, 0x4e4f) or (w(a - 2) & 0xff00 == 0x6000 and w(a - 2) & 0xff) or w(a - 4) in (0x6000, 0x4efa) \
            or w(a - 6) == 0x4ef9 or w(a - 2) & 0xfff8 == 0x4ed0
    ent, E, done, tabs = set(), {}, set(), {}; lost.clear()
    longs = [l(a) for a in range(0x400, len(rom) - 3, 2)]
    # the animation scripts (0x68618: a byte of operation, table 0x68628) hold their routines in 24 bits: 3 calls one
    # (0x68732), 0xA leaves for one (0x6886A)
    ops = {v & 0xffffff for v in longs if v >> 24 in (3, 10)}   # (some of these begin after data: 0x6F0C6)
    longs = sorted({v for v in longs + list(ops) if 0x400 <= v < LIM and not v & 1 and (v in ops or ended(v))})
    at = {}   # where the ROM's data has each longword
    for a in range(0x400, len(rom) - 3, 2):
        v = l(a)
        if 0x400 <= v < LIM and not v & 1: at.setdefault(v, []).append(a)
    def near(ent):   # longwords beside a routine's pointer in the data (a table, an {object, routine} list)
        out = set()
        for v, r in at.items():
            if v in ent: continue
            for a in r:
                if a in occ: continue
                if any(0x400 <= x < len(rom) - 3 and l(x) in ent and x not in occ for x in (a - 4, a + 4)): out.add(v); break
                if l(a - 4) >> 16 == 0x10 and l(a + 4) >> 16 == 0x10: out.add(v); break
        return sorted(out)
    while True:
        n0 = len(insns)
        for p in sorted(set(insns) - done):
            if p not in insns: continue
            done.add(p); i = insns[p]; rt = root.get(p)
            def take(v, rk):   # 1: a routine there
                if rt: rk = min(rk, rt[0])
                if (rk, v) in ban: return 0
                c = routine(v, rk)
                if c is None:
                    if rk == 3: lost[v] = p
                    return 0
                add(c, rt or (None if rk == 3 else (rk, v))); ent.add(v); return 1
            def then(r, calls):   # An goes to one of the calls, a few instructions on
                q = p + i.length
                for _ in range(6):
                    j = insns.get(q)
                    if j is None or j.op in ('lea', 'movea') and j.ops[1] == ('a', r) or j.flow == 'ret': return 0
                    if j.op in ('jsr', 'bsr', 'jmp', 'bra'): return bool(j.targets) and j.targets[0] in calls
                    q += j.length
                return 0
            def jumps(r):   # An goes to a JMP / JSR (An) of the same routine, the branches followed (0xB3BE, 0xB3DA)
                todo, seen = [p + i.length], set()
                while todo and len(seen) < 24:
                    q = todo.pop(); j = insns.get(q)
                    if j is None or q in seen: continue
                    seen.add(q)
                    if j.op in ('jmp', 'jsr') and not j.targets:
                        if w(q) & 0x3f == 0x10 | r: return 1
                        continue
                    if j.op in ('lea', 'movea') and j.ops[1] == ('a', r) or j.op in ('jsr', 'bsr', 'jmp') or j.flow in ('ret', 'trap', 'illegal'): continue
                    if j.flow != 'jump': todo.append(q + j.length)
                    todo += j.targets
                return 0
            if p >= LIM: continue
            o = i.ops[0] if i.ops else None
            if i.op in ('move', 'movea') and i.size == 'l' and o[0] == 'imm': v = o[1]
            elif i.op in ('lea', 'pea') and o[0] in ('absl', 'absw', 'pcdisp'): v = o[1] & 0xffffff
            else: v = None
            if v is not None and 0x400 <= v < LIM:
                t = i.ops[1] if len(i.ops) > 1 else None
                take(v, 3 if i.op == 'move' and (t[0] == 'ind' or t == ('absl', 0x102ea8))
                     or i.op in ('lea', 'movea') and t[0] == 'a' and jumps(t[1])
                     or i.op != 'move' and (t == ('a', 1) and then(1, (0x4c6, 0x540)) or t == ('a', 0) and then(0, (0xd510,))) else 2)
            if i.op == 'movea' and i.size == 'l' and o[0] == 'pcidx' and w(p) & 0xf1ff == 0x207b and w(p + 2) & 0x8f00 == 0:
                # a table of longwords: its routines, up to code or two longwords running that are no address (the
                # entries before the first index in use are filled with -1)
                d = w(p + 2) & 0xff; tab = p + 2 + (d - 256 if d & 128 else d)
            elif i.op == 'lea' and o[0] in ('absl', 'pcdisp'):   # LEA table,An / MOVEA.L (0,An,Dn.W),An
                tab, r, q = None, i.ops[1][1], p + i.length
                for _ in range(4):
                    j = insns.get(q)
                    if j is None: break
                    if j.op == 'movea' and j.size == 'l' and w(q) & 0xf1ff == 0x2070 | r and w(q + 2) & 0x8fff == 0: tab = o[1] & 0xffffff; break
                    q += j.length
            else: tab = None
            if tab is not None and tab < LIM:
                q = p + i.length if i.op == 'movea' else q + j.length
                while q in insns and insns[q].op == 'movem': q += insns[q].length   # (0x8376: the registers saved first)
                rk = 3 if q in insns and insns[q].op in ('jmp', 'jsr') and not insns[q].targets else 2
                a = tab; t, end, no = [], LIM, 0
                while a + 4 <= end and a not in insns and no < 2:
                    v = l(a); a += 4
                    if not (0x400 <= v < len(rom) or v >> 16 == 0x10): no += bool(t); continue
                    no = 0
                    if v >= LIM or v & 1 or not take(v, rk): continue
                    t.append(v)
                    if v >= a: end = min(end, v)
                tabs[p] = t
        if len(insns) == n0:
            for v in longs:   # the ROM's data: after the code, which decides the alignment
                c = routine(v, 1) if v not in ent and (1, v) not in ban else None
                if c is not None: add(c, (1, v)); ent.add(v)
            for v in near(ent):
                c = routine(v, 1) if (1, v) not in ban else None
                if c is not None: add(c, (1, v)); ent.add(v)
            if len(insns) == n0: break
    return insns, edges, ent, E, tabs
def bios(dec, insns):
    """the BIOS's code from the cartridge's calls, its vectors and its own tables (every indirect jump of sp-s2 is
    MOVEA.L (d,PC,Dn.W),An / JMP|JSR (An), but 0xC131A8, whose A6 the code before loads by LEA (d,PC))"""
    w = lambda a: dec.r16(a); l = lambda a: w(a) << 16 | w(a + 2)
    BI = range(0xc00000, 0xc20000); ins, ent, E, seen = {}, set(), {}, set()
    def add(v): ins.update({k: i for k, i in closure(dec, {v}).items() if k not in ins})
    for v in [l(0xc00000 + 4 * k) for k in (1, *range(2, 12), *range(24, 32))]:
        if v in BI and not v & 1: add(v); ent.add(v)
    for i in insns.values():
        for t in i.targets:
            if t in BI: add(t); ent.add(t)
    while seen != set(ins):
        for p in sorted(set(ins) - seen):
            seen.add(p); i = ins[p]
            if p not in BI: continue
            if i.op in ('lea', 'pea') and i.ops[0][0] in ('pcdisp', 'absl') and i.ops[0][1] in BI and i.ops[-1] == ('a', 6): add(i.ops[0][1]); ent.add(i.ops[0][1])
            if i.op == 'move' and i.size == 'l' and i.ops[0][0] == 'imm' and i.ops[0][1] in BI and i.ops[1] in (('ind', 7), ('predec', 7)): add(i.ops[0][1]); ent.add(i.ops[0][1])   # (0xC187BC: where an RTS goes)
            if i.op in ('jmp', 'jsr') and not i.targets and w(p) & 0x38 == 0x10 and w(p - 4) == (0x207b | (w(p) & 7) << 9):
                d = w(p - 2) & 0xff; a = p - 2 + (d - 256 if d & 128 else d); end = BI.stop
                while a < end:
                    v = l(a)
                    if v not in BI or v & 1 or any(x.flow == 'illegal' or x.op.startswith('line') for x in closure(dec, {v}).values()): break
                    add(v); ent.add(v); E[(p, v)] = 1; a += 4
                    if v >= a: end = min(end, v)
    return ins, ent, E
if __name__ == '__main__':
    out, traces = sys.argv[1], sys.argv[2:]
    if traces:
        from collections import Counter
        ins0, _, ent0, E0, _ = solve([])
        _, _, ins_t, ed = load(IMG, BIOS, traces); T = {t for f, t in ed if t < LIM}
        miss = sorted(t for t in T if t not in ent0 and not any(x == t for _, x in E0))
        cart = [p for p in ins_t if p < LIM]
        print(f'without the traces: {sum(p < LIM for p in ins0)} instructions, {len(ent0)} routines; of the traces\' {len(T)} indirect targets {len(T) - len(miss)} found, '
              f'missing {[hex(x) for x in miss]}; of their {len(cart)} instructions {sum(p in ins0 for p in cart)} found')
    insns, _, ent, E, tabs = solve(traces)
    bi, be, bE = bios(load(IMG, BIOS, [])[1], insns); ent |= be; E.update(bE)
    print(f'BIOS: {sum(p >= 0xc00000 for p in bi)} instructions, {len(be)} routines; traced and not there', [hex(p) for p in insns if p >= 0xc00000 and p not in bi][:20])
    json.dump({'edges': [[a, b, 1] for a, b in sorted(E)], 'entries': sorted(ent)}, open(out, 'w')); open(out, 'a').write('\n')
    print(f'{out}: {sum(p < LIM for p in insns)} cartridge instructions, {len(ent)} routines, {len(tabs)} tables; tables', {hex(k): len(v) for k, v in tabs.items()})
    un = [p for p, i in insns.items() if p < LIM and i.op in ('jmp', 'jsr') and not i.targets]
    print('certain but not code:', [(hex(v), hex(q)) for v, q in sorted(lost.items()) if v not in insns])
    print('indirect sites:', len(un), 'bytes of code', sum(i.length for p, i in insns.items() if p < LIM))
