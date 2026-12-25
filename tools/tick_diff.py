#!/usr/bin/env python3
"""Per-tick differential check of the game variables (SPEC sections 5 and 13,
docs/SYMBOLS.md): for a power-on chain capture (tools/mame/capture_chain.lua,
e.g. chain_pv_cmb, chain_live7300, chain_kyo_iori) it takes, at every IRQ1
entry ("tick"),

  MAME: the variables out of the capture's work-RAM dump eNNNN_ram.bin (the
        Lua dump at the interrupt entry) and the interrupted PC (the return
        address on the stack);
  host: the same bytes from tools/recomp/hwchain.c (HWCHAIN_VARS, streamed
        through a FIFO), which replays the capture from power-on,

and prints the first tick where a variable differs, with both interrupted
PCs, the instructions known to write that field (docs/SYMBOLS.md, from
tools/mame/watch_ram_pcs.lua) and the other variables of that tick and the
one before. --poke IRQ,ADDR,VALUE writes one RAM byte in the host after that
tick's entry (HWCHAIN_POKE): the self-test that the check sees a divergence.

  tools/tick_diff.py build/cap/chain_pv_cmb --inputs build/cap/combat_inputs.txt
  tools/tick_diff.py CAP --poke 2000,108439,40      # injected divergence

hwchain is built from this tree into build/td (--build forces it); the 68000
program image and the BIOS come from --prog/--bios (build/prog, build/rom of
tools/build_kof98.sh). Exit status 0 when every tick matches."""
import argparse, os, re, struct, subprocess, sys, tempfile, threading
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent

# Game variables (docs/SYMBOLS.md). P1 and P2 are the two 0x200-byte player
# structures at 0x108100 and 0x108300; the offsets are the same in both.
ROUND = [
    ('frame_count', 0x10008c, 4), ('rng.calls', 0x100090, 2),
    ('round.timer', 0x10a83a, 1), ('round.timer_sub', 0x10a83b, 1),
    ('round.timer_reload', 0x10a83c, 1), ('round.timer_flags', 0x10a83d, 1),
    ('team.p1.current', 0x10a84d, 1), ('team.p1', 0x10a84e, 3), ('team.p1.order', 0x10a854, 3),
    ('team.p2.current', 0x10a85e, 1), ('team.p2', 0x10a85f, 3), ('team.p2.order', 0x10a865, 3),
    ('pad.p1', 0x10da40, 1), ('pad.p2', 0x10da41, 1),
    ('ai.pad.p1', 0x10da88, 0x18), ('ai.pad.p2', 0x10daa0, 0x18),
    ('hitstop.attacker', 0x10ebc2, 1), ('hitstop.defender', 0x10ebc3, 1), ('hitstun.defender', 0x10ebc4, 1),
]
PLAYER = [
    ('state', 0x00, 4), ('x', 0x18, 4), ('y', 0x20, 4),
    ('screen_x', 0x24, 2), ('screen_y', 0x26, 2), ('x_vel', 0x50, 4), ('y_vel', 0x58, 4),
    ('char', 0x70, 2), ('action', 0x72, 2), ('anim_timer', 0x74, 2),
    ('char_cur', 0x76, 2), ('action_cur', 0x78, 2),
    ('power', 0xe8, 2), ('health', 0x138, 2), ('damage_red', 0x13a, 2),
    ('hit_timer', 0x1d4, 1), ('power_stocks', 0x1e3, 1),
    ('box_active', 0x7c, 1), ('boxes', 0x90, 20), ('push_box', 0xa4, 5),
    ('hit_box_types', 0xaa, 4), ('hit_saved_state', 0xae, 4), ('hit_other', 0xb2, 4),
    ('hitstop', 0x124, 1), ('hitstun', 0x125, 1),
    ('stun', 0x13e, 2), ('stun_damage', 0x140, 2), ('stun_recovery', 0x176, 2),
    ('control', 0x170, 1),
]
SPANS = [(0x100100, 0x7f00), (0x10da40, 0x78), (0x10ebc2, 3), (0x10008c, 6), (0x108100, 0x400), (0x10a830, 0x40)]


def variables():
    v = list(ROUND)
    for p, base in (('p1', 0x108100), ('p2', 0x108300)):
        v += [('%s.%s' % (p, n), base + o, s) for n, o, s in PLAYER]
    return v


def projectiles(ram):
    """Objects of the list of 0x0033d0 (0x200 bytes, 0x100300-0x107fff) that a
    fighter spawned (+0x84 = 0x108100/0x108300, set at 0x005d52) and that
    carry collision boxes (+0x90): Iori's Yami Barai in chain_kyo_iori_sp."""
    out = []
    for o in range(0x100300, 0x108000, 0x200):
        b = o - 0x100000
        par = int.from_bytes(ram[b + 0x84:b + 0x88], 'big')
        rt = int.from_bytes(ram[b:b + 4], 'big')
        if par in (0x108100, 0x108300) and rt and any(ram[b + 0x90:b + 0xa4]):
            out.append((o, rt, par, int.from_bytes(ram[b + 0x18:b + 0x1a], 'big')))
    return out


def build(force):
    """hwchain of this tree, as tools/check_chain.sh builds it (build/td)."""
    W = ROOT / 'build/td'
    exe = W / 'hwchain'
    src = [ROOT / 'tools/recomp/hwchain.c']
    if exe.exists() and not force and all(exe.stat().st_mtime > s.stat().st_mtime for s in src):
        return exe
    W.mkdir(parents=True, exist_ok=True)
    cap = Path(os.environ.get('KOF_TRACE_DIR', ROOT / 'build/cap'))
    traces = [str(cap / 'tr_attract/pcs.jsonl'), str(cap / 'tr_combat/pcs.jsonl')]
    cover = []          # one --cover with every file (a second --cover replaces the first)
    for extra in ('tr_live', 'tr_live7400', 'tr_kyo_iori', 'tr_kyo_iori_sp'):
        for d in (cap, ROOT / 'build/cap'):
            if (d / extra / 'pcs.jsonl').exists():
                cover.append(str(d / extra / 'pcs.jsonl'))
                break
    if cover:
        traces += ['--cover'] + cover
    mame_src = os.environ.get('MAME_SRC', '/home/user/ws-anim-tools/mame0264')
    rc = '-DRECOMP_CHAIN_HOST -foptimize-sibling-calls'
    bus = '-Dmr8=neo_bus_mr8 -Dmr16=neo_bus_mr16 -Dmw8=neo_bus_mw8 -Dmw16=neo_bus_mw16'
    sh = f'''set -e
cd {ROOT}
python3 tools/m68k_mame_irq.py {mame_src} > {W}/m68k_irqpoints.py
python3 tools/m68k_irqtable.py {W}/m68k_irqpoints.py {W}/irqpoints.c
python3 tools/recomp68k.py --image {ARGS.prog} --bios {ARGS.bios} --trace {' '.join(traces)} --seeds a3da,a494 --out {W}/kof98_recomp.c
cc -O1 -w -DRECOMP_IRQCHECK -I tools/recomp {bus} -c src/neo/neo_hw.c -o {W}/neo_hw1.o
cc -O1 -w -c src/neo/neo_sched.c -o {W}/neo_sched.o
cc -O1 -w -c src/neo/upd4990a.c -o {W}/upd4990a.o
cc -O2 -w -I src/z80 -c tools/recomp/hwz80.c -o {W}/hwz80.o
cc -O2 -w -c src/audio/ym2610.c -o {W}/ym2610.o
ld -r -o {W}/neo_hw.o {W}/neo_hw1.o {W}/neo_sched.o {W}/upd4990a.o {W}/hwz80.o {W}/ym2610.o
cc -O1 {rc} -w -DRECOMP_IRQCHECK -I tools/recomp -o {W}/hwchain tools/recomp/hwchain.c {W}/kof98_recomp.c {W}/irqpoints.c {W}/neo_hw.o -lm
'''
    subprocess.run(['sh', '-c', sh], check=True)
    return exe


def writers(capdirs):
    """field address -> {pc: count} from ram_pcs.tsv files (watch_ram_pcs.lua)."""
    w = {}
    for d in capdirs:
        f = Path(d) / 'ram_pcs.tsv'
        if not f.exists():
            continue
        for line in open(f):
            kind, a, pc, cnt, _ = line.split()
            if kind == 'W':
                w.setdefault(int(a, 16), {})[int(pc, 16)] = int(cnt)
    return w


def mame_irqs(cap):
    """n -> interrupted PC (the long at a7+2 of the RAM dump at the entry)."""
    out = subprocess.run(['grep', '-a', '^IN n=', str(cap / 'debug.log')], capture_output=True, text=True).stdout
    a7 = {}
    for line in out.splitlines():
        m = re.match(r'IN n=(\d+) .* a7=([0-9A-F]+)', line)
        if m:
            a7[int(m.group(1))] = int(m.group(2), 16)
    return a7


def main():
    global ARGS
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('capture')
    ap.add_argument('--inputs', default='', help='input script of the capture (HWCHAIN_INPUTS)')
    ap.add_argument('--prog', default=str(ROOT / 'build/prog/p68k.bin'))
    ap.add_argument('--bios', default=str(ROOT / 'build/rom/sp-s2.sp1'))
    ap.add_argument('--poke', help='IRQ,ADDR,VALUE (hex ADDR and VALUE): injected divergence in the host')
    ap.add_argument('--last', type=int, help='last interrupt')
    ap.add_argument('--pcs', action='append', default=[], help='more directories with ram_pcs.tsv')
    ap.add_argument('--build', action='store_true')
    ARGS = ap.parse_args()
    cap = Path(ARGS.capture).resolve()
    if not ARGS.inputs and (cap / 'run.sh').exists():
        m = re.search(r'KOF_INPUTS=(\S+)', (cap / 'run.sh').read_text())
        if m and m.group(1) not in ('', "''"):
            ARGS.inputs = m.group(1).replace('$PWD', str(cap))
    exe = build(ARGS.build)
    vars_ = variables()
    rec = 8 + sum(l for _, l in SPANS)
    a7 = mame_irqs(cap)
    nirq = len(a7) if ARGS.last is None else min(len(a7), ARGS.last + 1)
    wr = writers([cap] + ARGS.pcs + [ROOT / 'build/cap/chain_kyo_iori'])

    def host_bytes(buf, addr, size):
        o = 8
        for lo, l in SPANS:
            if lo <= addr and addr + size <= lo + l:
                return buf[o + addr - lo:o + addr - lo + size]
            o += l
        raise KeyError(hex(addr))

    def mame_bytes(ram, addr, size):
        return ram[addr - 0x100000:addr - 0x100000 + size]

    tmp = tempfile.mkdtemp()
    fifo = os.path.join(tmp, 'vars')
    os.mkfifo(fifo)
    env = dict(os.environ, HWCHAIN_VARS=fifo + ',' + ','.join('%x:%x' % (a & 0xffff, l) for a, l in SPANS))
    if ARGS.inputs:
        env['HWCHAIN_INPUTS'] = ARGS.inputs
    if ARGS.poke:
        env['HWCHAIN_POKE'] = ARGS.poke
    cmd = [str(exe), ARGS.prog, ARGS.bios, str(cap)] + ([str(ARGS.last)] if ARGS.last is not None else [])
    log = open(os.path.join(tmp, 'hwchain.log'), 'w+')
    proc = subprocess.Popen(cmd, env=env, stdout=log, stderr=subprocess.STDOUT)
    prev = None
    first = None
    ticks = 0
    proj_ticks = 0
    with open(fifo, 'rb') as f:
        while True:
            buf = f.read(rec)
            if len(buf) < rec:
                break
            n, hpc = struct.unpack('<iI', buf[:8])
            ram = (cap / ('e%04d_ram.bin' % n)).read_bytes()
            sp = a7[n] & 0xffff
            mpc = int.from_bytes(ram[sp + 2:sp + 6], 'big') & 0xffffff
            ticks += 1
            proj_ticks += bool(projectiles(ram))
            diffs = [(nm, a, s) for nm, a, s in vars_ if host_bytes(buf, a, s) != mame_bytes(ram, a, s)]
            # any other byte of the spans (unnamed fields of the structures)
            if not diffs:
                for lo, l in SPANS:
                    hb, mb = host_bytes(buf, lo, l), mame_bytes(ram, lo, l)
                    if hb != mb:
                        i = next(i for i in range(l) if hb[i] != mb[i])
                        base = 0x108100 if 0x108100 <= lo + i < 0x108300 else 0x108300 if 0x108300 <= lo + i < 0x108500 else None
                        a = lo + i
                        nm = ('p%d+0x%03x' % (1 if base == 0x108100 else 2, a - base)) if base else \
                             ('obj@%06x+0x%03x' % (a - (a - 0x100100) % 0x200, (a - 0x100100) % 0x200)) if 0x100100 <= a < 0x108000 else 'ram'
                        diffs = [(nm, lo + i, 1)]
                        break
            if diffs and first is None:
                first = (n, hpc, mpc, diffs, buf, ram, prev)
                break
            prev = (n, buf, ram)
    proc.wait()
    log.seek(0)
    hlog = log.read()
    if first is None:
        print('%s: %d ticks, the %d game variables (and the %d bytes of their spans) equal to MAME at every one;'
              ' projectiles in %d ticks' % (cap.name, ticks, len(vars_), sum(l for _, l in SPANS), proj_ticks))
        tail = [l for l in hlog.splitlines() if 'IDENTICAL' in l or 'FAIL' in l]
        if tail:
            print('hwchain: ' + tail[-1])
        return 0 if ticks == nirq else 1
    n, hpc, mpc, diffs, buf, ram, prev = first
    print('%s: first divergence at tick (IRQ) %d of %d' % (cap.name, n, nirq))
    print('  interrupted PC: host %06X, MAME %06X' % (hpc, mpc))
    for nm, a, s in diffs:
        h, m = host_bytes(buf, a, s).hex(), mame_bytes(ram, a, s).hex()
        print('  %-22s %06X  host %s  MAME %s' % (nm, a, h, m))
        pcs = {}
        for b in range(a, a + s):
            for pc, c in wr.get(b, {}).items():
                pcs[pc] = pcs.get(pc, 0) + c
        if pcs:
            print('    written by (watch_ram_pcs.lua): ' + ', '.join('%06X' % pc for pc, _ in sorted(pcs.items(), key=lambda x: -x[1])[:8]))
    if prev:
        pn, pbuf, pram = prev
        print('  context, tick %d (equal) -> tick %d, MAME values:' % (pn, n))
        for nm, a, s in vars_:
            before, now = mame_bytes(pram, a, s).hex(), mame_bytes(ram, a, s).hex()
            host = host_bytes(buf, a, s).hex()
            mark = '  <-- host %s' % host if host != now else ''
            print('    %-22s %06X  %s -> %s%s' % (nm, a, before, now, mark))
    pr = projectiles(ram)
    if pr:
        print('  projectiles (MAME): ' + ', '.join('obj %06X routine %06X parent %06X x %04X' % t for t in pr))
    print('  hwchain: ' + ' | '.join(l for l in hlog.splitlines() if 'MISMATCH' in l or 'IDENTICAL' in l or 'FAIL' in l)[:400])
    return 1


if __name__ == '__main__':
    sys.exit(main())
