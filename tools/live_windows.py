#!/usr/bin/env python3
"""The KOF LIVE lines of a cartridge's ares log (src/kof_main.c: one each 60 frames, means over them) by windows of
frames: per window the median of the lines' means of cpu68k, video_cpu, nhw, audio and speed (fps; 100 % is the Neo
Geo's 59,19), their worst line, the P ROM page loads, and the KOF VIDEO lines' sprite records per picture (recs).

  live_windows.py ARES_LOG [--window 600] [--from F] [--to F] [--scenes F:NAME,...]"""
import argparse, re, statistics


def main():
    p = argparse.ArgumentParser()
    p.add_argument('log'); p.add_argument('--window', type=int, default=600)
    p.add_argument('--from', dest='f0', type=int, default=0); p.add_argument('--to', type=int, default=1 << 30)
    p.add_argument('--scenes', default='')
    a = p.parse_args()
    scenes = sorted((int(s.split(':')[0]), s.split(':', 1)[1]) for s in a.scenes.split(',') if s)
    rows = []; recs = {}; frame = 0
    for line in open(a.log, errors='replace'):
        m = re.match(r'KOF LIVE frames=(\d+) ', line)
        if m:
            frame = int(m.group(1))
            v = dict(re.findall(r'(\w+)=([\d./]+)', line))
            def f(k): return float(v[k].split('/')[0])
            rows.append((frame, f('cpu68k'), f('video_cpu'), f('nhw'), f('audio'), f('speed'), int(v.get('page_loads', 0))))
        m = re.match(r'KOF VIDEO frames=\d+ .*recs=(\d+)', line)
        if m: recs[frame] = int(m.group(1))
    print('| fotogramas | escena | cpu68k µs | vídeo CPU µs | nhw µs | audio µs | velocidad fps (%) | peor ventana de 60 | páginas P ROM | registros por imagen |')
    print('|---|---|---|---|---|---|---|---|---|---|')
    w0 = (a.f0 // a.window) * a.window
    while w0 < min(a.to, rows[-1][0] if rows else 0):
        sel = [r for r in rows if w0 < r[0] <= w0 + a.window and a.f0 < r[0] <= a.to]
        if sel:
            md = [statistics.median(r[i] for r in sel) for i in range(1, 6)]
            worst = min(r[5] for r in sel)
            sc = [n for f0, n in scenes if f0 <= w0 + a.window // 2] or ['']
            rc = [recs[r[0]] for r in sel if r[0] in recs]
            print(f'| {w0 + 1}-{w0 + a.window} | {sc[-1]} | {md[0]:.0f} | {md[1]:.0f} | {md[2]:.0f} | {md[3]:.0f} | '
                  f'{md[4]:.1f} ({100 * md[4] / 59.1856:.0f} %) | {worst:.1f} | {sum(r[6] for r in sel)} | '
                  f'{statistics.median(rc) if rc else "—"} |')
        w0 += a.window


if __name__ == '__main__':
    main()
