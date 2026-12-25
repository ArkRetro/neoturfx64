#!/usr/bin/env python3
"""Recompile 242-m1 (and the BIOS sound ROM sm1) and check them against
MAME 0.264 Z80 traces.

Generates build/z80/gen/kof98_z80.c (tools/recompz80.py) with the code map
seeded by the PCs of every --pcs file (traces, z80_cover.py lists), builds
the host bench (tools/z80bench/z80_bench.c) and runs it on every trace
directory (tools/mame/run_trace_z80.sh). With --bios SM1 and --boot DIR...
(power-on traces, run_trace_z80.sh FRAME -1) the PCs of each boot trace are
split by ROM (tools/z80_boot_split.py), sm1 is recompiled too
(build/z80/gen/sm1_z80.c, z80b_exec) and the boot traces run with the ROM
switches and resets of their z80sys.log. Results: build/z80/recomp.json.

    test_z80_recomp.py M1_ROM --pcs LIST... --traces DIR... [--bios SM1 --boot DIR...]
"""
import argparse, json, subprocess, sys
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]

p = argparse.ArgumentParser()
p.add_argument('rom')
p.add_argument('--pcs', nargs='*', default=[])
p.add_argument('--traces', nargs='*', default=[])
p.add_argument('--bios')
p.add_argument('--boot', nargs='*', default=[])
p.add_argument('--out', default=str(ROOT / 'build/z80'))
a = p.parse_args()
if a.boot and not a.bios:
    p.error('--boot needs --bios')
out = Path(a.out); (out / 'gen').mkdir(parents=True, exist_ok=True)
gen = out / 'gen/kof98_z80.c'
res = dict(traces={})
m1_pcs = list(a.pcs); sm1_pcs = []
for b in a.boot:
    s, m = Path(b) / 'pcs_sm1.txt', Path(b) / 'pcs_m1.txt'
    r = subprocess.run([sys.executable, str(ROOT / 'tools/z80_boot_split.py'), b, str(s), str(m)],
                       check=True, capture_output=True, text=True)
    print(r.stdout.strip())
    m1_pcs.append(str(m)); sm1_pcs.append(str(s))
r = subprocess.run([sys.executable, str(ROOT / 'tools/recompz80.py'), a.rom, str(gen)] + m1_pcs,
                   check=True, capture_output=True, text=True)
print(r.stdout.strip()); res['generator'] = r.stdout.strip()
defs = [f'-DZ80_GEN="{gen.resolve()}"']
if a.bios:
    bgen = out / 'gen/sm1_z80.c'
    r = subprocess.run([sys.executable, str(ROOT / 'tools/recompz80.py'), a.bios, str(bgen), '--name', 'z80b'] + sm1_pcs,
                       check=True, capture_output=True, text=True)
    print(r.stdout.strip()); res['generator_bios'] = r.stdout.strip()
    defs.append(f'-DZ80_GEN_BIOS="{bgen.resolve()}"')
bench = out / 'z80_bench'
subprocess.run(['gcc', '-O1', '-std=gnu11', '-I', str(ROOT / 'src/z80'), '-DZ80_SYS_H="z80_rt.h"'] + defs +
               [str(ROOT / 'tools/z80bench/z80_bench.c'), '-o', str(bench)], check=True)
ok = True
runs = [([], t, [str(Path(t) / 'events.txt')]) for t in a.traces] + [(['--bios', a.bios], t, []) for t in a.boot]
for pre, t, post in runs:
    r = subprocess.run([str(bench)] + pre + [a.rom, t] + post, capture_output=True, text=True)
    print(f'{t}:\n{r.stdout}{r.stderr}')
    res['traces'][t] = dict(rc=r.returncode, stdout=r.stdout, stderr=r.stderr)
    ok &= r.returncode == 0
(out / 'recomp.json').write_text(json.dumps(res, indent=1))
sys.exit(0 if ok else 1)
