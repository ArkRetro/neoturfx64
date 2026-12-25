#!/usr/bin/env python3
"""Runs the recompiled kof98 code on the host against a MAME 0.264 capture
(tools/mame/capture_frames.lua) and checks registers, work RAM, backup RAM
and the I/O access sequence for equality (docs/CPU.md).

For each captured vertical-blank interrupt n it builds two tests:
  irq  n : handler entry (vector 25) -> its RTE
  main n : after that RTE -> the instruction where MAME took interrupt n+1,
           then the interrupt entry itself (stacked SR/PC, vector 25)
Each run starts from MAME's state and must end in MAME's state, byte for byte.

  tools/recomp_bench.py CAPTURE_DIR [--trace pcs.jsonl ...]"""
import argparse, re, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
KEYS = ['d0', 'd1', 'd2', 'd3', 'd4', 'd5', 'd6', 'd7', 'a0', 'a1', 'a2', 'a3', 'a4', 'a5', 'a6', 'a7', 'usp', 'sr', 'pc']


def parse_log(path):
    """Yields IN/OUT events in log order, each with the I/O accesses that
    follow it (as bench lines) and whether a machine reset came after it."""
    cur = None
    for line in open(path, errors='replace'):
        if line.startswith(('IN ', 'OUT ')):
            if cur: yield cur
            f = dict(re.findall(r'(\w+)=([0-9A-Fa-f]+)', line))
            cur = {'kind': line.split()[0], 'n': int(f['n']), 'regs': [int(f[k], 16) for k in KEYS], 'io': [],
                   'visits': int(f['visits']) if 'visits' in f else None, 'reset': False}
        elif line.startswith(('IOR ', 'IOW ')) and cur is not None:
            f = dict(re.findall(r'(\w+)=([0-9A-Fa-f]+)', line))
            cur['io'].append(f'io {line[2]} {f["a"]} {f["d"]}')
        elif line.startswith('RESET') and cur is not None:
            cur['reset'] = True
    if cur: yield cur


def bank_of(img, path):
    win = Path(path).read_bytes()
    hits = [b for b in range(5) if img[0x100000 * (1 + b):0x100000 * (1 + b) + len(win)] == win]
    if len(hits) != 1:
        sys.exit(f'{path}: bank not identified ({hits})')
    return hits[0]


def regs_line(r):
    return ' '.join(f'{v:x}' for v in r)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('capture', type=Path)
    ap.add_argument('--image', type=Path, default=ROOT / 'build/prog/p68k.bin')
    ap.add_argument('--bios', type=Path, default=ROOT / 'build/rom/sp-s2.sp1')
    ap.add_argument('--trace', type=Path, nargs='*', default=[ROOT / 'build/cap/tr_attract/pcs.jsonl'])
    ap.add_argument('--visit-offset', type=int, default=1,
                    help='MAME does not count the arrival at which it takes the interrupt')
    ap.add_argument('--work', type=Path, default=ROOT / 'build/recomp')
    a = ap.parse_args()
    cap = a.capture.resolve(); work = a.work; work.mkdir(parents=True, exist_ok=True)
    img = a.image.read_bytes()
    subprocess.run([sys.executable, ROOT / 'tools/recomp68k.py', '--image', a.image, '--bios', a.bios,
                    '--trace', *a.trace, '--seeds', 'a3da,a494', '--out', work / 'kof98_recomp.c'], check=True)
    exe = work / 'bench'
    subprocess.run(['cc', '-O1', '-w', '-DRECOMP_STOPCHECK', '-I', ROOT / 'tools/recomp', '-o', exe,
                    ROOT / 'tools/recomp/bench.c', work / 'kof98_recomp.c'], check=True)
    def tests():
        prev = None
        for e in parse_log(cap / 'debug.log'):
            if prev is None: prev = e; continue
            pv, n = prev, prev['n']; p = f'{cap}/e{n:03d}'
            if pv['kind'] == 'IN' and e['kind'] == 'OUT' and e['n'] == n:
                yield f'irq{n:03d}', [
                    'start ' + regs_line(pv['regs']), f'ram {p}_in_ram.bin sram {p}_in_sram.bin',
                    f'bank {bank_of(img, p + "_in_bank.bin")}',
                    f'vec {p}_in_vec.bin', f'evec {p}_out_vec.bin',
                    f'stop {e["regs"][18]:x} {pv["regs"][15]:x} 1', *pv['io'],
                    'expect ' + regs_line(e['regs']), f'eram {p}_out_ram.bin esram {p}_out_sram.bin']
            elif pv['kind'] == 'OUT' and e['kind'] == 'IN' and e['visits'] and not pv['reset']:
                q = f'{cap}/e{e["n"]:03d}'
                ram_in = Path(q + '_in_ram.bin').read_bytes()
                sp = e['regs'][15]
                ret = int.from_bytes(ram_in[(sp + 2) & 0xffff:(sp + 6) & 0xffff], 'big')
                yield f'main{n:03d}', [
                    'start ' + regs_line(pv['regs']), f'ram {p}_out_ram.bin sram {p}_out_sram.bin',
                    f'bank {bank_of(img, p + "_out_bank.bin")}',
                    f'vec {p}_out_vec.bin', f'evec {q}_in_vec.bin',
                    f'stop {ret:x} {sp + 6:x} {e["visits"] + a.visit_offset} irq', *pv['io'],
                    'expect ' + regs_line(e['regs']), f'eram {q}_in_ram.bin esram {q}_in_sram.bin']
            elif pv['reset']:
                print(f'{pv["kind"].lower()}{n:03d}: not testable, the machine reset after it (not modelled by the bench)')
            prev = e
    ok = total = 0
    for name, lines in tests():
        total += 1
        tf = work / f'test_{cap.name}_{name}.txt'
        tf.write_text('\n'.join(lines) + '\n')
        r = subprocess.run([exe, a.image, a.bios, tf], capture_output=True, text=True)
        status = 'IDENTICAL' if r.returncode == 0 else 'FAIL'
        ok += r.returncode == 0
        print(f'{name}: {status}  {r.stdout.strip().split(": ", 1)[-1]}')
        if r.returncode: print('   ' + r.stderr.strip().replace('\n', '\n   '))
    print(f'{ok}/{total} runs identical to MAME 0.264')
    sys.exit(0 if ok == total else 1)


if __name__ == '__main__':
    main()
