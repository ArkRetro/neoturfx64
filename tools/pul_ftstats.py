#!/usr/bin/env python3
"""Per-window frame-time statistics of a Pulstar replay cartridge (make KOF_REPLAY=INPUTS KOF_FRAME_LOG=1, lane C's
bench, tools/pul_bench.sh) from its ares logs: the KOF FT lines (src/kof_main.c: frames_done, then the frame's
interval, its native code part, the Z80 and nhw parts of that, and the video, wait and sound feed of the picture
built in that call, all in us). FT n is the port's n-th emulated frame, cycles (n - 1) * 202752 from power-on: the
capture's frame n (tools/replay_pads.py), so the windows are in MAME's frame numbers.

  pul_ftstats.py [--csv OUT.csv] [--budget 16896] LOG... -- A-B[:name] ...

Several logs (segments of one run, e.g. after an ares state load): a frame's line is the last log's that has it.
Per window: frames found, mean, p50, p95, p99 and worst (with its frame) of the interval, frames over the budget
(the Neo Geo's 16 896 us), and the mean of each part (cpu = 68000 native code + bus, z80, nhw, video, wait, audio)
over all frames and over the frames over the budget. Percentiles are nearest-rank."""
import argparse, csv, math, re, sys

FT = re.compile(r'KOF FT (\d+) (\d+) (\d+) (\d+) (\d+) (\d+) (\d+) (\d+)')
PARTS = ('cpu', 'z80', 'nhw', 'video', 'wait', 'audio')


def pct(s, p):   # nearest rank on sorted s
    return s[max(0, math.ceil(p / 100 * len(s)) - 1)]


def main():
    argv = sys.argv[1:]
    if '--' not in argv: sys.exit(__doc__)
    i = argv.index('--'); opts, wins = argv[:i], argv[i + 1:]
    ap = argparse.ArgumentParser(); ap.add_argument('--csv'); ap.add_argument('--budget', type=int, default=16896)
    ap.add_argument('logs', nargs='+'); a = ap.parse_args(opts)
    ft = {}
    for lg in a.logs:
        for m in FT.finditer(open(lg, errors='replace').read()):
            v = [int(x) for x in m.groups()]; ft[v[0]] = v[1:]
    rows = []
    print(f'{"window":<22}{"n":>5}{"mean":>8}{"p50":>8}{"p95":>8}{"p99":>8}{"worst":>8}{"@frame":>9}{"over":>9}   '
          'mean cpu/z80/nhw/video/wait/audio (all | over budget)')
    for w in wins:
        rng, _, name = w.partition(':'); lo, hi = (int(x) for x in rng.split('-'))
        fs = [f for f in range(lo, hi + 1) if f in ft]
        if not fs: print(f'{w:<22} no KOF FT lines'); continue
        t = sorted(ft[f][0] for f in fs); worst = max(fs, key=lambda f: ft[f][0])
        over = [f for f in fs if ft[f][0] > a.budget]
        mp = lambda sel: [round(sum(ft[f][1 + k] for f in sel) / len(sel)) if sel else 0 for k in range(6)]
        r = dict(window=rng, name=name or rng, frames=len(fs), expected=hi - lo + 1, mean=round(sum(t) / len(t)),
                 p50=pct(t, 50), p95=pct(t, 95), p99=pct(t, 99), worst=ft[worst][0], worst_frame=worst, over=len(over),
                 **{f'{p}_mean': v for p, v in zip(PARTS, mp(fs))}, **{f'{p}_over_mean': v for p, v in zip(PARTS, mp(over))})
        rows.append(r)
        print(f'{(name or rng):<22}{len(fs):>5}{r["mean"]:>8}{r["p50"]:>8}{r["p95"]:>8}{r["p99"]:>8}{r["worst"]:>8}{worst:>9}'
              f'{len(over):>5}/{len(fs):<3}   {"/".join(map(str, mp(fs)))} | {"/".join(map(str, mp(over)))}')
    if a.csv and rows:
        with open(a.csv, 'w', newline='') as f:
            wr = csv.DictWriter(f, fieldnames=list(rows[0])); wr.writeheader(); wr.writerows(rows)


if __name__ == '__main__':
    main()
