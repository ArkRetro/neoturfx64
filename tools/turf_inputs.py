#!/usr/bin/env python3
"""tools/turf_inputs.py SCRIPT [OUT]: a token input script (the tokens of tools/mame/cov_scen.lua S.script, with the
same timings) as a MAME input file ("frame port field value" lines, tools/mame/probe_watch.lua KOF_INPUTS,
tools/cov_run.sh inputs.txt). SCRIPT is the text itself or @FILE (# comments allowed). Tokens:
  wN            wait N frames
  U D L R A B C X   P1 lever / buttons (X the D button): pressed 4 frames, then 12 released
  2U ... 2X     the same for P2
  hN:K          hold P1 K (U D L R A B C X) N frames, then release (no wait); 2hN:K for P2
  S / 2S        START P1 / P2: 6 pressed + 10 released
  $ / 2$        coin 1 / 2: 15 pressed + 10 released
  T             test button: 8 + 12
  @N            wait until frame N (error if already past)
The first token runs at frame 2 (cov_scen's first wait)."""
import sys
J = {1: ':edge:joy:JOY1', 2: ':edge:joy:JOY2'}
NAMES = {'U': 'Up', 'D': 'Down', 'L': 'Left', 'R': 'Right', 'A': 'A', 'B': 'B', 'C': 'C', 'X': 'D'}

def convert(text):
    f, ev = 2, []
    def press(port, field, on, off):
        nonlocal f
        ev.append((f, port, field, 1)); f += on; ev.append((f, port, field, 0)); f += off
    for line in text.splitlines():
        for tok in line.split('#')[0].split():
            p = 1
            if tok[0] == '2' and len(tok) > 1: p, tok = 2, tok[1:]
            if tok[0] == 'w' and tok[1:].isdigit(): f += int(tok[1:])
            elif tok[0] == '@' and tok[1:].isdigit():
                n = int(tok[1:]); assert n >= f, f'@{n} already past (frame {f})'; f = n
            elif tok[0] == 'h' and ':' in tok:
                n, k = tok[1:].split(':'); press(J[p], f'P{p} {NAMES[k]}', int(n), 0)
            elif tok == 'S': press(':edge:joy:START', ['1 Player Start', '2 Players Start'][p - 1], 6, 10)
            elif tok == '$': press(':AUDIO_COIN', f'Coin {p}', 15, 10)
            elif tok == 'T': press(':TEST', 'Service Mode', 8, 12)
            elif tok in NAMES: press(J[p], f'P{p} {NAMES[tok]}', 4, 12)
            else: sys.exit(f'token {tok}')
    return ''.join(f'{a} {b} {c} {d}\n' for a, b, c, d in ev), f

if __name__ == '__main__':
    s = sys.argv[1]
    if s.startswith('@'): s = open(s[1:]).read()
    txt, end = convert(s)
    (open(sys.argv[2], 'w') if len(sys.argv) > 2 else sys.stdout).write(txt)
    print(f'end frame {end}', file=sys.stderr)
