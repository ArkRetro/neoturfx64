#!/usr/bin/env python3
"""Recursive-descent map of the kof98 68000 program (docs/CPU.md).

Seeds: the cartridge vector table (0x000000-0x0000ff), the cartridge header
entry points (0x122 USER, 0x128 PLAYER_START, 0x12e DEMO_END, 0x134
COIN_SOUND: each a JMP), and optionally the targets of indirect JMP/JSR seen
in MAME traces (tools/trace_coverage.py output). Follows every direct
branch, call and fall-through; stops at RTS/RTE/RTR, JMP, indirect jumps,
STOP and illegal opcodes. Code outside 0x000000-0x0fffff (BIOS 0xc00000,
banked 0x200000) is recorded as external targets, not followed.

Writes build/map/kof98_map.json and build/map/kof98.lst (ROM-derived: never
in git) and prints the coverage figures against the traces."""
import argparse, collections, json, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from m68k import Decoder

HEADER_ENTRIES = {0x122: 'USER', 0x128: 'PLAYER_START', 0x12e: 'DEMO_END', 0x134: 'COIN_SOUND'}
VECTOR_NAMES = {1: 'reset PC', 2: 'bus error', 3: 'address error', 4: 'illegal', 5: 'zero divide',
                6: 'CHK', 7: 'TRAPV', 8: 'privilege', 9: 'trace', 10: 'line A', 11: 'line F',
                24: 'spurious', 25: 'IRQ1', 26: 'IRQ2', 27: 'IRQ3', 28: 'IRQ4', 29: 'IRQ5', 30: 'IRQ6', 31: 'IRQ7'}
FIXED_END = 0x100000


def load_traces(paths):
    pcs, edges, frames = set(), collections.Counter(), 0
    for p in paths:
        for line in open(p):
            d = json.loads(line)
            if 'pcs' in d:
                pcs.update(d['pcs']); frames = max(frames, d['frame'])
            elif 'edges' in d:
                for a, b, n in d['edges']: edges[(a, b)] += n
    return pcs, edges


def explore(dec, seeds):
    insns, routines, external = {}, set(), collections.Counter()
    callers = collections.defaultdict(set)
    work = list(seeds); routines.update(seeds)
    while work:
        a = work.pop()
        while True:
            if a in insns or not (0 <= a < FIXED_END) or a & 1:
                if not (0 <= a < FIXED_END): external[a] += 1
                break
            i = dec.decode(a); insns[a] = i
            for t in i.targets:
                if i.flow == 'call':
                    routines.add(t); callers[t].add(a)
                if 0 <= t < FIXED_END:
                    work.append(t)
                else:
                    external[t] += 1
            if i.flow in ('jump', 'ret', 'ijump', 'stop', 'illegal') or i.op in ('linea', 'linef'):
                break
            a += i.length
    return insns, routines, external, callers


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--image', type=Path, default=Path('build/prog/p68k.bin'))
    ap.add_argument('--trace', type=Path, nargs='*', default=[])
    ap.add_argument('--out', type=Path, default=Path('build/map'))
    a = ap.parse_args()
    img = a.image.read_bytes()
    dec = Decoder(img[:FIXED_END])
    vec = {}
    for n in range(64):
        v = int.from_bytes(img[n * 4:n * 4 + 4], 'big')
        vec[n] = v
    seeds = {}
    for n, v in vec.items():
        if n >= 1 and v < FIXED_END and not v & 1 and (n in VECTOR_NAMES or 32 <= n < 48):
            seeds[v] = f'vector {n} ({VECTOR_NAMES.get(n, "TRAP #%d" % (n - 32))})'
    for off, name in HEADER_ENTRIES.items():
        i = dec.decode(off)
        assert i.op == 'jmp' and i.targets, (hex(off), i.text())
        seeds[off] = f'header {name}'
    static, routines0, ext0, _ = explore(dec, seeds)
    report = {'vectors': {n: vec[n] for n in range(64)}, 'seeds': {hex(k): v for k, v in seeds.items()}}
    lines = []
    def cov(insns, pcs, label):
        fixed = {p for p in pcs if p < FIXED_END}
        hit = sum(1 for p in fixed if p in insns)
        nbytes = sum(i.length for i in insns.values())
        tb = sum(insns[p].length for p in fixed if p in insns)
        lines.append(f'{label}: {len(insns)} instructions ({nbytes} bytes) reachable; '
                     f'{len(fixed)} traced PCs in 0x000000-0x0fffff, {hit} of them in the map; '
                     f'traced bytes {tb} = {100.0 * tb / max(nbytes, 1):.1f}% of the map')
    pcs, edges = load_traces(a.trace) if a.trace else (set(), collections.Counter())
    cov(static, pcs, 'static (vectors + header)')
    # add indirect targets observed in traces, iterate to a fixed point
    seeds2 = dict(seeds)
    for (s, t), n in edges.items():
        if t < FIXED_END: seeds2.setdefault(t, f'indirect target from {s:06X}')
    insns, routines, ext, callers = explore(dec, seeds2)
    cov(insns, pcs, 'static + traced indirect targets')
    # trace PCs that the map does not reach
    missing = sorted(p for p in pcs if p < FIXED_END and p not in insns)
    other = collections.Counter('bios' if p >= 0xc00000 else 'bank' if 0x200000 <= p < 0x300000 else 'ram' if 0x100000 <= p < 0x110000 else 'other' for p in pcs if p >= FIXED_END)
    lines.append(f'traced PCs outside the fixed ROM: {dict(other)}; traced fixed-ROM PCs not reached: {len(missing)}')
    ind_sites = sorted(p for p, i in insns.items() if i.flow in ('ijump', 'icall'))
    seen_sites = {s for (s, t) in edges}
    lines.append(f'indirect jmp/jsr sites in the map: {len(ind_sites)}, with targets seen in traces: '
                 f'{sum(1 for s in ind_sites if s in seen_sites)}')
    bios = collections.Counter()
    for p, i in insns.items():
        for t in i.targets:
            if t >= 0xc00000: bios[t] += 1
    lines.append('BIOS entry points called/jumped to: ' + ', '.join(f'{t:06X}x{n}' for t, n in sorted(bios.items())))
    print('\n'.join(lines))
    a.out.mkdir(parents=True, exist_ok=True)
    report.update(summary=lines, routines=sorted(routines), bios_calls={hex(k): v for k, v in bios.items()},
                  indirect_sites={hex(s): sorted({hex(t) for (ss, t) in edges if ss == s}) for s in ind_sites},
                  missing_traced=[hex(p) for p in missing[:2000]],
                  insns={a_: [i.length, i.text()] for a_, i in sorted(insns.items())})
    (a.out / 'kof98_map.json').write_text(json.dumps(report))
    with open(a.out / 'kof98.lst', 'w') as f:
        for ad in sorted(insns):
            i = insns[ad]
            if ad in seeds2 or ad in routines:
                f.write(f'\n; ---- {ad:06X} {seeds2.get(ad, "routine")} ; callers {len(callers.get(ad, ()))}\n')
            mark = '*' if ad in pcs else ' '
            f.write(f'{mark}{ad:06X}: {i.text()}\n')


if __name__ == '__main__':
    main()
