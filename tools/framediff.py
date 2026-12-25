#!/usr/bin/env python3
"""Per-frame comparison against MAME 0.264 (docs/PLAN_NATIVO.md, owner lane A).

  framediff.py compare CAPDIR DUMP [--from N] [--to N] [--stack LO-HI] [--all]
  framediff.py irqs CAPDIR...

compare: CAPDIR is a power-on chain capture (tools/mame/capture_chain*.lua,
KOF_FIRST=1: e{n}_ram.bin, the work RAM at the entry of IRQ1 n, and
debug.log, every hardware access with its cycle); DUMP is a run's per-frame
dump (src/native/framedump.h: hwchain with HWCHAIN_FRAMEDUMP=FILE, the
native runner). At every interrupt entry n both have, the work RAM is
compared, and between entries n and n+1 (frame n) the ordered hardware
accesses of each kind:
  latch    writes to the sound latch (0x320000)
  lspc     writes to the LSPC (0x3c0000-0x3c000f: VRAM address, data,
           modulo, mode, IRQ acknowledge)
  palette  writes to palette RAM (0x400000-0x401fff)
  inputs   reads of the controls, START/SELECT, coin and the Z80 reply
           (0x300000, 0x340000, 0x380000, 0x320000) with their values
  raster   reads of the LSPC mode register (0x3c0006: the raster line)
  other    every other access (system latch, bank switch, outputs...)
The first difference of each kind is printed with its frame, the address
(and its name from src/native/nram.h for the RAM), MAME's value and the
run's; with --all, every frame with a difference. The whole RAM is compared,
the 68000's stack included (as the N64 check's CRC: native code keeps it as
MAME does); --stack LO-HI, a diagnostic only, reports a range apart and does
not fail on it.

irqs: where the 68000 was when each IRQ1 came (the PC in the exception
frame on the stack of e{n}_ram.bin): in the game's wait for the VBlank
(0x00a142/0x00a146 and 0x00a180/0x00a184, `tst.b (10117,a5); beq.s`) or in
the middle of work (the frame took longer than a VBlank: what a native run
has to reproduce), and the BIOS's handler (0xc00438) apart."""
import collections, mmap, re, struct, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import capfiles

ROOT = Path(__file__).resolve().parents[1]
IDLE = {0x00a142, 0x00a146, 0x00a180, 0x00a184}


def names():
    out = {}
    try:
        for l in open(ROOT / 'src/native/nram.h'):
            m = re.match(r'#define (NRAM_\w+)\s+0x([0-9a-fA-F]+)u', l)
            if m and int(m.group(2), 16) >= 0x100000: out[int(m.group(2), 16)] = m.group(1)
    except OSError:
        pass
    return sorted(out.items())


NAMES = names()


def ram_name(a):
    best = None
    for b, n in NAMES:
        if b <= a and a - b < 0x400: best = (b, n)
    return f' ({best[1]}+0x{a - best[0]:x})' if best else ''


def kind(rw, a):
    if rw == 'W' and a in (0x320000, 0x320001): return 'latch'
    if rw == 'W' and 0x3c0000 <= a < 0x3c0010: return 'lspc'
    if rw == 'W' and 0x400000 <= a < 0x402000: return 'palette'
    if rw == 'R' and (a & ~1) in (0x300000, 0x340000, 0x380000, 0x320000): return 'inputs'
    if rw == 'R' and (a & ~1) == 0x3c0006: return 'raster'
    return 'other'


KINDS = ('latch', 'lspc', 'palette', 'inputs', 'raster', 'other')


def mame_frames(cap):
    """yields (frame, IN regs of its interrupt, {kind: [(rw, addr, data, cycle, pc)]}) in order, from frame -1 (the
    accesses before the first interrupt); the capture's debug.log or debug.log.xz (tools/capfiles.py)"""
    acc = collections.defaultdict(list); ins = {}; cur = -1
    rx = re.compile(r'^(IOR|IOW) pc=(\w+) a=(\w+) d=(\w+) c=(\d+)')
    with capfiles.open_log(cap) as f:
        for l in f:
            if l.startswith('IN n='):
                yield cur, ins, acc
                m = re.match(r'IN n=(\d+) (.*)', l); cur = int(m.group(1)); acc = collections.defaultdict(list)
                ins = dict((k, int(v, 16) if k != 'cyc' else int(v)) for k, v in re.findall(r'(\w+)=(\w+)', m.group(2)))
                continue
            m = rx.match(l)
            if m:
                rw = m.group(1)[2]; a = int(m.group(3), 16); d = int(m.group(4), 16)
                acc[kind(rw, a)].append((rw, a, d, int(m.group(5)), int(m.group(2), 16)))
    yield cur, ins, acc


def read_dump(path):
    """yields ('F', n, ram bytes) and ('A', rw, addr, data, size)"""
    # (read in order, so that the dump can be a pipe: tools/check_native.sh streams a run's dump through a FIFO,
    # never a file of over a GB on disk)
    f = open(path, 'rb', buffering=1 << 20)
    rd = f.read
    if rd(4) != b'NFD1': raise SystemExit(f'{path}: not a framedump file')
    ram = bytearray(0x10000); i = 4
    while True:
        t = rd(1)
        if not t: break
        i += 1
        if t == b'F':
            n, r, k = struct.unpack('>IcH', rd(7)); i += 7
            assert r == b'R'
            body = rd(18 * k); i += 18 * k
            for q in range(0, 18 * k, 18):
                l = (body[q] << 8 | body[q + 1]) * 16; ram[l:l + 16] = body[q + 2:q + 18]
            yield ('F', n, bytes(ram))
        elif t in (b'W', b'I'):
            a, d, s = struct.unpack('>IHB', rd(7)); i += 7
            yield ('A', 'W' if t == b'W' else 'R', a, d, s)
        else:
            raise SystemExit(f'{path}: bad record {t!r} at {i - 1}')


def drain(it):
    """the rest of a dump read to its end (a run writing into a FIFO is not cut off by a closed reader)"""
    for _ in it: pass


def compare(cap, dump, lo, hi, stack, every):
    """streams both sides frame by frame (a compressed capture of any length in little memory)"""
    cap = Path(cap)
    mf = mame_frames(cap); mcur = (-2, {}, {})
    def mame(n):                       # MAME's frame n (frames come in order)
        nonlocal mcur
        while mcur[0] < n:
            mcur = next(mf, (1 << 40, {}, {}))
        return mcur if mcur[0] == n else (n, {}, collections.defaultdict(list))
    ramf = capfiles.Ram(cap)
    first = {}; nbad = collections.Counter(); frames = 0; stack_diff = 0
    run = collections.defaultdict(list); cur = -1

    def report(k, n, msg):
        nbad[k] += 1
        if k not in first or every: print(f'frame {n}: {k}: {msg}')
        first.setdefault(k, n)

    def close_frame(n):
        if n < lo or n > hi: return
        acc = mame(n)[2]
        for k in KINDS:
            m = [(x[0], x[1], x[2]) for x in acc.get(k, [])]; r = run[k]
            if m != r:
                j = next((i for i in range(min(len(m), len(r))) if m[i] != r[i]), min(len(m), len(r)))
                mm = m[j] if j < len(m) else None; rr = r[j] if j < len(r) else None
                fmt = lambda x: 'none' if x is None else f'{x[0]} {x[1]:06x}={x[2]:x}'
                pc = f' (MAME pc {acc[k][j][4]:06x})' if j < len(m) else ''
                report(k, n, f'access {j} of {len(m)} (run {len(r)}): MAME {fmt(mm)}, run {fmt(rr)}{pc}')

    ndump = 0
    recs = read_dump(dump)
    for rec in recs:
        if rec[0] == 'A':
            # (only the frames compared: before interrupt 0 of a window capture the run has every access since
            # power-on, tens of millions in a late window, and close_frame does not compare them)
            if lo <= cur <= hi: _, rw, a, d, s = rec; run[kind(rw, a)].append((rw, a, d))
            continue
        n, ram = rec[1], rec[2]
        close_frame(cur); run = collections.defaultdict(list); cur = n
        if n < lo or n > hi: continue
        ndump += 1
        want = ramf.get(n)
        if want is None: drain(recs); break
        frames += 1
        if want != ram:
            diffs = [i for i in range(0x10000) if want[i] != ram[i]]
            body = [i for i in diffs if not (stack[0] <= 0x100000 + i <= stack[1])]
            if len(body) < len(diffs): stack_diff += 1
            if body:
                i = body[0]; a = 0x100000 + i
                report('ram', n, f'{len(body)} bytes differ, first at {a:06x}{ram_name(a)}: MAME {want[i]:02x}, run {ram[i]:02x}'
                       f' (MAME a7={mame(n)[1].get("a7", 0):06x})')
    # the last frame's accesses are not compared: the run ends at its interrupt
    print(f'{cap.name}: {frames} frames compared ({lo}..{min(hi, cur)}; the accesses after interrupt {cur} not)')
    for k in ('ram',) + KINDS:
        print(f'  {k:8s} ' + (f'{nbad[k]} frames differ, the first at {first[k]}' if nbad[k] else 'equal'))
    if stack[0] <= stack[1]: print(f'  stack    {stack_diff} frames with differences in {stack[0]:06x}-{stack[1]:06x} (not compared)')
    # both sides the same frames: a run that stopped early (or a dump past the capture's end) compares fewer
    total = capfiles.count(cap)
    ncap = max(0, min(total - 1, hi) - lo + 1)
    if ndump != ncap or frames != ncap:
        print(f'  frames   the capture has {ncap} from {lo}' + (f' to {hi}' if hi < 1 << 30 else '') + f', the dump {ndump}')
    bad = sum(nbad.values()) + (ndump != ncap or frames != ncap)
    print(f'{cap.name}: ' + ('EQUAL BY FRAME' if not bad else 'DIFFERENT'))
    return 1 if bad else 0


def irqs(caps):
    for cap in caps:
        cap = Path(cap); c = collections.Counter(); work = []
        for l in open(cap / 'debug.log', errors='replace'):
            m = re.match(r'IN n=(\d+) pc=(\w+) .* a7=(\w+)', l)
            if not m: continue
            n = int(m.group(1)); h = int(m.group(2), 16); a7 = int(m.group(3), 16)
            ram = (cap / f'e{n:04d}_ram.bin').read_bytes()
            o = a7 - 0x100000
            ipc = struct.unpack_from('>I', ram, o + 2)[0] & 0xffffff
            if h != 0x00a3da: c['bios handler'] += 1
            elif ipc in IDLE: c['wait for VBlank'] += 1
            else: c['in the middle of work'] += 1; work.append((n, ipc))
        tot = sum(c.values())
        print(f'{cap.name}: {tot} interrupts: ' + ', '.join(f'{k} {v}' for k, v in c.most_common()))
        pcs = collections.Counter(p for _, p in work)
        for p, v in pcs.most_common(12):
            fr = [n for n, q in work if q == p]
            print(f'  {p:06x}: {v} (interrupts {fr[0]}..{fr[-1]})')


def main():
    if len(sys.argv) < 3: raise SystemExit(__doc__)
    if sys.argv[1] == 'irqs': return irqs(sys.argv[2:])
    if sys.argv[1] != 'compare' or len(sys.argv) < 4: raise SystemExit(__doc__)
    args = sys.argv[4:]; lo, hi, stack, every = 0, 1 << 30, (1, 0), False
    while args:
        o = args.pop(0)
        if o == '--from': lo = int(args.pop(0))
        elif o == '--to': hi = int(args.pop(0))
        elif o == '--stack': a, b = args.pop(0).split('-'); stack = (int(a, 16), int(b, 16))
        elif o == '--all': every = True
        else: raise SystemExit(__doc__)
    return compare(sys.argv[2], sys.argv[3], lo, hi, stack, every)


if __name__ == '__main__':
    raise SystemExit(main())
