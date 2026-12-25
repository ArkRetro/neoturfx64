#!/usr/bin/env python3
"""tools/turf_replies.py OUT.h: the replies of Neo Turf Masters' sound driver (200-m1) as the 68000 reads them
(0x320000, 0x80412), for src/audio/snd_proto.c: run on the host in MAME's Z80 core (tools/recomp/z80replay.c), once for
each song, and written as times. docs/TURFMAST_NATIVO.md "Respuestas del sonido".

The driver answers no command. Its four OUT ($0C) are: 0x1E01, 0 at its start; 0x1F47, 1 after command 1 (the BIOS's
slot switch); 0x4FA4, 0 when a song starts; and 0x540A, an event of the song's own data: 0x80 + 2 x number + a bit that
alternates, the marks that the game's screens wait on (0x102EA2: 0x7B138, 0x7E302, 0x7E402).
  tools/turf_replies.py check LOG...   the replies MAME read in captures (debug.log.xz) against this program's"""
import os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); os.chdir(ROOT)
W = 'build/z80r'; F = 202752
def build():
    os.makedirs(W, exist_ok=True)
    open(W + '/v.bin', 'wb').write(b''.join(open(f'build/rom/200-v{k}.v{k}', 'rb').read() for k in (1, 2, 3, 4)))
    subprocess.run(['cc', '-O2', '-w', '-I', 'src', '-I', 'src/z80', '-I', 'tools/recomp', '-o', W + '/z80replay', 'tools/recomp/z80replay.c',
                    'tools/recomp/hwz80.c', 'src/neo/neo_sched.c', 'src/neo/upd4990a.c', 'src/audio/ym2610.c', '-lm'], check=True)
def run(ev, end):
    o = subprocess.run([W + '/z80replay', 'build/rom/sm1.sm1', 'build/rom/200-m1.m1', W + '/v.bin', str(end)], input='\n'.join(ev) + '\n',
                       capture_output=True, text=True, check=True).stdout.splitlines()
    if any('UNMODELLED' in x for x in o): raise SystemExit('an access the sound model does not have')
    g = lambda k: [tuple(int(x, 16 if n else 10) for n, x in enumerate(l.split()[1:])) for l in o if l.startswith(k)]
    return [x[0] for x in g('NMI')], g('REPLY')
# the BIOS's own events up to the cartridge's driver running, as in every capture (chain_boot): 68000 cycles
BOOT = ['2754 S 0', '56036679 W 1', '56067271 S 1', '56072653 S 0', '56075385 S 0', '56687187 S 1', '56688299 W 3', '57079575 W 1',
        '57089277 S 1', '57089325 W 3']
SECS = 200
def song(s):
    t = 62000000; n, r = run(BOOT + [f'{t} W 0', f'{t + F} W {s:X}'], t + F + SECS * 12000000)
    return s, [(c - n[-1], v) for c, v in r if c > n[-1]]
def capture(path):
    ev, rd = [], []
    x = subprocess.Popen(['xz', '-dc', path], stdout=subprocess.PIPE, text=True, errors='replace')
    for ln in x.stdout:
        m = re.match(r'IO(.) pc=\S+ a=(\S+) d=(\S+) c=(\d+)', ln)
        if not m: continue
        k, a, d, c = m.groups()
        if a == '320000': (ev.append(f'{c} W {d}') if k == 'W' else rd.append((int(c), int(d, 16))))
        elif k == 'W' and a in ('3A000B', '3A001B'): ev.append(f'{c} S {int(a == "3A001B")}')
    return ev, rd
def main():
    build()
    if sys.argv[1] == 'check':
        import bisect
        for p in sys.argv[2:]:
            ev, rd = capture(p); _, r = run(ev, rd[-1][0] + F); t = [c for c, _ in r]
            bad = [(c, v) for c, v in rd if (r[bisect.bisect_right(t, c) - 1][1] if c >= t[0] else 0) != v]
            print(f'{p}: {len(ev)} commands, {len(rd)} reads of the reply, {len(bad)} differ' + (f' (cycles {bad[0][0]}-{bad[-1][0]})' if bad else ''))
        return
    with ThreadPoolExecutor(3) as ex: res = dict(ex.map(song, range(0x20, 0x100)))
    ev, idx = [], [0]
    for s in range(0x20, 0x100): ev += res[s]; idx.append(len(ev))
    n1, r1 = run(BOOT, 62000000); base = dict(zip((56036679, 56688299, 57079575, 57089325), n1))
    t1 = [c - base[57079575] for c, v in r1 if v == 1][-1]; t3 = [c - base[57089325] for c, v in r1][-1]
    n2, r2 = run(BOOT + ['62000000 W 2'], 64000000); t2 = r2[-1][0] - n2[-1]
    with open(sys.argv[1], 'w') as f:
        f.write(f'/* tools/turf_replies.py, from 200-m1: cycles (68000) from the NMI to each reply. The songs run {SECS} s */\n'
                f'#define TM_SLOT {t1}\n#define TM_RESET {t3}\n#define TM_STOP {t2}\n'
                f'static const uint16_t tm_first[{len(idx)}] = {{{", ".join(map(str, idx))}}};\n'
                f'static const struct {{ uint32_t at; uint8_t v; }} tm_ev[{len(ev)}] = {{{", ".join(f"{{{c}u, 0x{v:02x}}}" for c, v in ev)}}};\n')
    late = [hex(s) for s, r in res.items() if r and r[-1][0] > SECS * 12000000 * .8]
    print(f'{sys.argv[1]}: {len(ev)} replies of {sum(bool(r) for r in res.values())} commands; with marks {[hex(s) for s, r in res.items() if len(r) > 1]}; still going at the end {late}; slot {t1}, start {t3}, stop {t2}')
main()
