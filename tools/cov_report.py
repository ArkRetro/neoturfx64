#!/usr/bin/env python3
"""Coverage of the coverage traces (docs/COVERAGE.md) against the traces lane A already compiles from.
  cov_report.py [--base TRACE...] [--phases DRIVE_LOG] [--list OUT] NEW_TRACE...
TRACE files (or .json lists of PCs) are tools/trace_coverage.py / tools/cov_pcs.py JSON lines (.jsonl or .jsonl.xz). --base defaults to
lane A's traces of tools/check_chain.sh under build/cap (tr_attract tr_combat tr_live tr_live7400 tr_live14000
tr_kyo_iori tr_play tr_play2). Prints, for each new trace, its PCs, the PCs no base trace has (by region: cartridge
P1 0x000000-0x0fffff, BIOS 0xc00000-, work RAM 0x100000-, banked P2 0x200000-) and the routines they start in
(direct-branch closure is not needed: a PC is an instruction start); with --phases, the new PCs by the scenario
phase (the 'KOF COV ... phase NAME' lines of the driver log, or vsall's 'select side' lines: the two teams) of the frame that first ran
them. --list writes the
new PCs (hex, one per line, with the first trace and frame)."""
import argparse, collections, glob, json, lzma, os, sys

BASE = ['tr_attract', 'tr_combat', 'tr_live', 'tr_live7400', 'tr_live14000', 'tr_kyo_iori', 'tr_play', 'tr_play2']


def lines(p):
    op = lzma.open if p.endswith('.xz') else open
    with op(p, 'rt') as f:
        for l in f:
            yield json.loads(l)


def load(p):
    first = {}
    for d in lines(p):
        if 'pcs' in d:
            for pc in d['pcs']:
                first.setdefault(pc, d['frame'])
    return first


def region(pc):
    if pc < 0x100000: return 'P1'
    if pc < 0x200000: return 'RAM'
    if pc < 0xc00000: return 'P2'
    return 'BIOS'


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--base', nargs='*')
    ap.add_argument('--base-root', default='build/cap')
    ap.add_argument('--phases')
    ap.add_argument('--list')
    ap.add_argument('new', nargs='+')
    a = ap.parse_args()
    base_paths = a.base if a.base else [p for n in BASE for p in glob.glob(f'{a.base_root}/{n}/pcs.jsonl*')]
    base = set()
    for p in base_paths:
        base.update(json.load(open(p)) if p.endswith('.json') else load(p))
    print(f'base: {len(base)} PCs from {len(base_paths)} traces')
    phases = []
    if a.phases:
        teams = ['?', '?']
        for l in open(a.phases, errors='replace'):
            f = l.split()
            if len(f) >= 5 and f[0] == 'KOF' and f[1] == 'COV' and f[3] == 'phase':
                phases.append((int(f[2]), ' '.join(f[4:])))
            # vsall: 'select side S mode M: KEY KEY KEY' (KEY = char/ex/mode): the teams of the fights that follow
            if len(f) >= 9 and f[0] == 'KOF' and f[1] == 'COV' and f[3] == 'select' and f[4] == 'side':
                teams[int(f[5])] = ' '.join(f[8:11])
                phases.append((int(f[2]), f'P1 {teams[0]} | P2 {teams[1]}'))
    allnew = {}
    for p in a.new:
        first = load(p)
        new = {pc: fr for pc, fr in first.items() if pc not in base}
        by = collections.Counter(region(pc) for pc in new)
        print(f'{p}: {len(first)} PCs, {len(new)} not in the base ({", ".join(f"{k} {v}" for k, v in sorted(by.items()))})')
        if phases:
            ph = collections.Counter()
            for pc, fr in new.items():
                name = 'before'
                for f0, n in phases:
                    if f0 <= fr: name = n
                    else: break
                ph[name] += 1
            for n, c in ph.most_common():
                print(f'   {c:6d}  {n}')
        for pc, fr in new.items():
            allnew.setdefault(pc, (os.path.basename(os.path.dirname(p)), fr))
        base.update(first)
    print(f'total new: {len(allnew)}')
    if a.list:
        with open(a.list, 'w') as f:
            for pc in sorted(allnew):
                f.write('%06x %s %d\n' % (pc, *allnew[pc]))


if __name__ == '__main__':
    main()
