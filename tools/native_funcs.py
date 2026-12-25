#!/usr/bin/env python3
"""Function recovery for the native mode (docs/PLAN_NATIVO.md, N1).

Splits the code the traces reach (the same closure as tools/recomp68k.py) into
68000 functions: an entry is a JSR/BSR target, the target of an indirect JSR
seen in a trace, or an exception vector; its body is what is reached from the
entry by fall-through, Bcc, BRA, DBcc and direct JMP (a JMP to another entry
is a tail call), with calls stepped over. Reports what keeps a function from
being a plain C function:

  shared    instructions in more than one function's body
  ijmp      indirect JMPs (jump tables: their targets from the traces' edges)
  stack     instructions that touch A7 other than push / pop / call / return
            (dropping a return address, a stack switch, a pushed continuation)
  usp/rte   RTE / RTR / MOVE USP outside the exception handlers

python3 tools/native_funcs.py --trace build/cap/tr_play/pcs.jsonl ... [--json out]
"""
import argparse, json, sys
from collections import Counter, defaultdict
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from recomp68k import Space, SpaceDecoder, closure


def load(image, bios_path, traces):
    img = Path(image).read_bytes()[:0x100000]
    braw = Path(bios_path).read_bytes()
    bios = bytearray(len(braw)); bios[0::2] = braw[1::2]; bios[1::2] = braw[0::2]
    dec = SpaceDecoder(Space(img, bytes(bios)))
    code = lambda a: a < 0x100000 or 0xc00000 <= a < 0xd00000
    seeds, edges = set(), Counter()
    for p in traces:
        for line in open(p):
            d = json.loads(line)
            if 'pcs' in d: seeds.update(x for x in d['pcs'] if code(x))
            if 'edges' in d:
                for f, t, c in d['edges']:
                    edges[(f, t)] += c
                    if code(t): seeds.add(t)
            if 'entries' in d:   # code native code called with no function there (nathost.c nat_trace_call)
                TRACE_ENTRIES.update(x for x in d['entries'] if code(x)); seeds.update(x for x in d['entries'] if code(x))
    return img, dec, closure(dec, seeds), edges


# the traces' "entries" (load): function entries, as the runtime ran that code (nat_call_pc)
TRACE_ENTRIES = set()


def vectors(img, bios):
    """Exception vectors of the cartridge (0x000000) and of the BIOS."""
    out = {}
    for base, name in ((0, 'cart'), (0xc00000, 'bios')):
        for v in (1, 2, 25, 26, 27):    # reset PC, IRQ1-3 (autovectors 25-27)
            a = base + 4 * v
            try: t = bios.space.r16(a) << 16 | bios.space.r16(a + 2)
            except ValueError: continue
            out[f'{name}_vec{v}'] = t & 0xffffff
    return out


def a7_use(i):
    """Why an instruction touches A7 in a way a C function cannot express."""
    if i.op in ('jsr', 'bsr', 'rts', 'rte', 'rtr', 'pea', 'link', 'unlk', 'trap'): return None
    for k, o in enumerate(i.ops):
        if o[0] == 'a' and o[1] == 7:
            if i.op in ('subq', 'subi', 'sub', 'suba', 'lea') and k == len(i.ops) - 1: return 'a7-alloc'
            if i.op in ('addq', 'addi', 'add', 'adda') and k == len(i.ops) - 1: return 'a7-drop'
            if k == len(i.ops) - 1: return 'a7-load'
            return 'a7-read'
        if o[0] == 'usp': return 'usp'
    if i.op == 'lea' and i.ops[1] == ('a', 7): return 'a7-load'
    return None


def recover1(insns, edges, vec, extra=()):
    """(functions: entry -> body PCs, entries, owner: PC -> entries, tails, jump-table targets per JMP,
    JMPs with no target seen)"""
    entries = set(v for v in vec.values() if v in insns) | {x for x in extra if x in insns} | {x for x in TRACE_ENTRIES if x in insns}
    callers = defaultdict(set)
    for x, i in insns.items():
        if i.op in ('jsr', 'bsr') and i.targets:
            entries.add(i.targets[0]); callers[i.targets[0]].add(x)
    for (f, t), c in edges.items():
        i = insns.get(f)
        if i and i.op == 'jsr' and t in insns: entries.add(t); callers[t].add(f)
    # a JMP to an absolute address enters a routine (the BIOS's USER call at 0x000122, SYSTEM_RETURN at
    # 0xc00444, the game's jumps between its program parts): code reached that way with no call around it
    # (after a stack reset, from the reset vector) still runs as a function
    for x, i in insns.items():
        if i.op == 'jmp' and i.targets and i.ops[0][0] in ('absw', 'absl'): entries.add(i.targets[0])
        # code addresses taken by LEA / PEA are continuations pushed for an RTS to jump to (0x0f62a6)
        if i.op in ('lea', 'pea') and i.ops[0][0] in ('absw', 'absl', 'pcdisp') and (i.ops[0][1] & 0xffffff) in insns:
            entries.add(i.ops[0][1] & 0xffffff)
    ijmp_t = defaultdict(set)
    for (f, t), c in edges.items():
        i = insns.get(f)
        if i and i.op == 'jmp' and t in insns: ijmp_t[f].add(t)
    entries = {e for e in entries if e in insns}
    owner = defaultdict(set); funcs = {}
    tails = Counter(); unk_ijmp = []
    for e in sorted(entries):
        body, work = set(), [e]
        while work:
            p = work.pop()
            while p in insns and p not in body:
                i = insns[p]
                if p != e and p in entries and i is not None:
                    # falling or branching into another entry: shared tail (counted as a tail call)
                    tails[(e, p)] += 1; break
                body.add(p)
                if i.op in ('jsr', 'bsr'): p += i.length; continue
                if i.op == 'jmp':
                    if i.targets:
                        t = i.targets[0]
                        if t in entries: tails[(e, t)] += 1
                        else: work.append(t)
                    else:
                        ts = ijmp_t.get(p, ())
                        if not ts: unk_ijmp.append(p)
                        for t in ts:
                            if t in entries: tails[(e, t)] += 1
                            else: work.append(t)
                    break
                if i.flow in ('cond', 'dbcc') or i.op == 'bra':
                    for t in i.targets:
                        if t in entries and t != e: tails[(e, t)] += 1
                        else: work.append(t)
                    if i.op == 'bra': break
                    p += i.length; continue
                if i.flow in ('ret', 'stop', 'illegal', 'ijump', 'jump'): break
                p += i.length
        funcs[e] = body
        for p in body: owner[p].add(e)
    return funcs, entries, owner, tails, ijmp_t, unk_ijmp


def ijmp_routines(insns, entries, owner, ijmp_t):
    """The targets of indirect JMPs that are routines of their own: code that, up to its returns and its jumps
    into functions, neither comes back to the JMP nor shares an instruction with its function's code before the
    JMP or with another target of it, other than by going on into it or being gone on into from it, one way only
    (an object's state routine reached through MOVEA.L n(A4),A0; JMP (A0)). As
    functions of their own (the JMP a tail call into them) they are not copied into the dispatcher's body."""
    def succ(p, stop):
        if p in stop: return []
        i = insns[p]
        if i.op in ('jsr', 'bsr'): s = [p + i.length]
        elif i.op == 'jmp': s = list(i.targets) if i.targets else list(ijmp_t.get(p, ()))
        else:
            s = list(i.targets) if i.flow in ('cond', 'dbcc') or i.op == 'bra' else []
            if i.op != 'bra' and i.flow not in ('ret', 'stop', 'illegal', 'ijump', 'jump'): s.append(p + i.length)
        return [t for t in s if t in insns and t not in entries]
    def reach(starts, stop=()):
        seen, work = set(), list(starts)
        while work:
            p = work.pop()
            if p not in seen: seen.add(p); work += succ(p, stop)
        return seen
    out = set()
    for p, ts in ijmp_t.items():
        ne = [t for t in ts if t not in entries and t in insns]
        if not ne: continue
        r = {t: reach([t]) for t in ne}
        pre = reach(list(owner.get(p, ())), stop={p})
        for t in ne:
            # code shared with another target only where one of them goes on into the other (a tail call)
            if p in r[t] or r[t] & pre or any(r[t] & r[u] and (u in r[t]) == (t in r[u]) for u in ne if u != t):
                continue
            out.add(t)
    return out


def recover(insns, edges, vec, extra=(), shared_heads=True, ijmp_split=True):
    """recover1, then (shared_heads) every place where control passes from code of one set of functions into
    code that more functions share becomes an entry of its own (a tail call), until no code is shared there:
    the shared code is then emitted once. ijmp_split: the targets of indirect JMPs that are routines of their
    own (ijmp_routines) become entries too."""
    extra = set(extra)
    while True:
        res = recover1(insns, edges, vec, extra)
        if not shared_heads: return res
        funcs, entries, owner = res[0], res[1], res[2]
        heads = set()
        for e, body in funcs.items():
            for p in body:
                i = insns[p]
                nx = [] if i.flow in ('jump', 'ret', 'ijump', 'stop', 'illegal') else [p + i.length]
                for t in list(i.targets) + nx:
                    if t in body and len(owner[t]) > 1 and owner[t] != owner[p] and t not in entries: heads.add(t)
        if ijmp_split: heads |= ijmp_routines(insns, entries, owner, res[4])
        if not heads: return res
        extra |= heads


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--image', default='build/prog/p68k.bin')
    ap.add_argument('--bios', default='build/rom/sp-s2.sp1')
    ap.add_argument('--trace', nargs='+', required=True)
    ap.add_argument('--json')
    a = ap.parse_args()
    img, dec, insns, edges = load(a.image, a.bios, a.trace)
    vec = vectors(img, dec)
    funcs, entries, owner, tails, ijmp_t, unk_ijmp = recover(insns, edges, vec)
    shared = {p for p, s in owner.items() if len(s) > 1}
    stack = defaultdict(list)
    for e, body in funcs.items():
        for p in body:
            why = a7_use(insns[p])
            if why: stack[why].append((e, p))
    handlers = set(vec.values())
    rte_out = [(e, p) for e, b in funcs.items() for p in b if insns[p].op in ('rte', 'rtr') and e not in handlers]
    orphan = set(insns) - set(owner)
    print(f'instructions {len(insns)}, functions {len(funcs)}, vectors ' +
          ', '.join(f'{k}={v:06X}' for k, v in sorted(vec.items())))
    print(f'in no function (reached only by indirect JMP or as seeds): {len(orphan)}')
    print(f'shared by more than one function: {len(shared)} instructions')
    print(f'tail calls / jumps into another entry: {len(tails)} edges')
    print(f'indirect JMPs: {sum(1 for p, i in insns.items() if i.op == "jmp" and not i.targets)}, '
          f'of them with no target in the traces: {len(set(unk_ijmp))}')
    print(f'indirect JSR sites: {sum(1 for p, i in insns.items() if i.op == "jsr" and not i.targets)}')
    for why, l in sorted(stack.items()):
        print(f'{why}: {len(l)} instructions in {len({e for e, _ in l})} functions; e.g. ' +
              ', '.join(f'{p:06X} {insns[p].text()}' for _, p in l[:6]))
    print(f'RTE/RTR outside the vectors: {len(rte_out)}; e.g. ' + ', '.join(f'{p:06X} in {e:06X}' for e, p in rte_out[:6]))
    if a.json:
        json.dump({'functions': {f'{e:06x}': sorted(b) for e, b in funcs.items()},
                   'vectors': vec, 'shared': sorted(shared), 'orphan': sorted(orphan),
                   'stack': {k: [[e, p] for e, p in v] for k, v in stack.items()}}, open(a.json, 'w'))


if __name__ == '__main__':
    main()
