#!/usr/bin/env python3
"""tools/p1_segs.py CAPTURE DIR [--addr A,B,..] [--from N] [--to N]: P1 on the host segment by segment
(docs/P1_SIN_MAQUINA.md, "Exactitud por tramos"): each segment from MAME's own machine at the first wait interrupt
after a slowdown, to the next one. First the exact run (tools/check_native.sh, NATIVE_NODIFF) with NATHOST_P1SEGS
(the states, DIR/segs/N.st), NATHOST_IRQTAB and NATHOST_P1PORTS (DIR/CAP.irqtab, DIR/CAP.ports). Then per segment
p1host from N.st for the segment's logic steps and one more (the step across the next slowdown), its work RAM at
each step against MAME's interrupt paired (as tools/p1cmp.py: the dead stack and the stacked PC left out); N.st is
deleted once compared. Out: per address, the segments and steps where it differs, the step's offset in its segment
(inside the segment, or at its last step: across the next slowdown) and the first values; with --addr, each difference at those addresses.
KEEP=1: the exact run's files kept from an earlier call."""
import os, struct, subprocess, sys, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from capfiles import Ram

def opt(k, d=None):
    return sys.argv[sys.argv.index(k) + 1] if k in sys.argv else d
cap, D = sys.argv[1], sys.argv[2]
want = [int(a, 16) - 0x100000 for a in opt('--addr', '').split(',') if a]
lo_n, hi_n = int(opt('--from', '0')), int(opt('--to', str(1 << 40)))
seg = os.path.join(D, 'segs'); os.makedirs(seg, exist_ok=True)
irqtab, ports = os.path.join(D, cap + '.irqtab'), os.path.join(D, cap + '.ports')
run = open('build/cap/%s/run.sh' % cap).read()
F = int(run.split('KOF_FIRST=')[1].split()[0])
if not (os.environ.get('KEEP') and os.path.exists(irqtab)):
    fifo = os.path.join(D, cap + '.pfifo')
    if os.path.exists(fifo): os.unlink(fifo)
    os.mkfifo(fifo)
    lo = (F - 2) * 202752
    aw = subprocess.Popen(['awk', '-v', 'lo=%d' % lo, '$2 >= lo'], stdin=subprocess.PIPE,
                          stdout=open(ports, 'w'))
    env = dict(os.environ, NATIVE_NODIFF='1', NATIVE_NSCHED='1', NATHOST_P1PORTS=fifo, NATHOST_IRQTAB=irqtab,
               NATHOST_P1SEGS=seg)
    ex = subprocess.Popen(['nice', '-n', '19', 'sh', 'tools/check_native.sh', cap], env=env,
                          stdout=open(os.path.join(D, cap + '.exact'), 'w'), stderr=subprocess.STDOUT)
    fd = os.open(fifo, os.O_RDWR)   # (never blocks; the run's end gives EOF once it closed and this is closed)
    f = os.fdopen(fd, 'rb', buffering=0)
    import select
    while True:
        r, _, _ = select.select([f], [], [], 1.0)
        if r:
            b = f.read(1 << 16)
            if b: aw.stdin.write(b); continue
        if ex.poll() is not None:
            while True:   # (what is left)
                r, _, _ = select.select([f], [], [], 0.2)
                if not r: break
                b = f.read(1 << 16)
                if not b: break
                aw.stdin.write(b)
            break
    f.close(); aw.stdin.close(); aw.wait(); os.unlink(fifo)
    if ex.returncode: sys.exit('%s: exact run failed (%s)' % (cap, os.path.join(D, cap + '.exact')))
# the interrupts: n, wait?, logic counter
irqs = []
for l in open(irqtab):
    a = l.split(); pc = int(a[2], 16)
    irqs.append((int(a[0]), 0x204c <= pc <= 0x2054, int(a[4])))
idx = {n: i for i, (n, _, _) in enumerate(irqs)}
nin = int(subprocess.check_output(['python3', 'tools/capfiles.py', 'count', 'build/cap/' + cap]))
irq0 = irqs[-1][0] - nin + 1
ram = Ram('build/cap/' + cap)
segs = sorted(int(x[:-3]) for x in os.listdir(seg) if x.endswith('.st'))
per = collections.OrderedDict(); nseg = nsteps = nbad = 0; hits = []
for si, N in enumerate(segs):
    path = os.path.join(seg, '%d.st' % N)
    if not (lo_n <= N <= hi_n) or N not in idx: os.unlink(path); continue
    N2 = segs[si + 1] if si + 1 < len(segs) else irqs[-1][0] + 1
    vs = []
    for n, w, v in irqs[idx[N]:idx.get(N2, len(irqs))]:
        if not vs or vs[-1] != v: vs.append(v)
    steps = len(vs) + 1
    p = subprocess.Popen(['./build/p1/p1host', 'build/prog/p68k.bin', 'build/rom/sp-s2.sp1', path, irqtab, ports,
                          'build/cap/%s/inputs.txt' % cap, '/dev/stdout', str(steps)], stdout=subprocess.PIPE,
                         stderr=subprocess.DEVNULL, env=dict(os.environ, P1_DSW='bf'))
    k = 0; nseg += 1; got = []
    while True:
        h = p.stdout.read(16)
        if len(h) < 16: break
        mg, j, n, a7 = struct.unpack('<IIII', h); mine = p.stdout.read(0x10000)
        off = k; k += 1
        if n == 0xffffffff: continue
        ref = ram.get(n - irq0)
        if ref is None: continue
        nsteps += 1
        if mine == ref: continue
        lo = a7 & 0xffff
        d = [a for a in range(0x10000) if mine[a] != ref[a] and not (0xf000 <= a < lo or lo + 2 <= a < lo + 6)]
        if not d: continue
        nbad += 1
        got.append((off, j, n, [(a, mine[a], ref[a]) for a in d]))
    p.wait()
    # (cross: a step compared with MAME at or after the next segment's start, across the slowdown)
    for off, j, n, d in got:
        where = 'cross' if n >= N2 else 'inside'
        for a, m, r in d:
            e = per.get(a)
            if e is None: per[a] = e = [collections.Counter(), set(), (N, j, m, r, where)]
            e[0][where] += 1; e[1].add(N)
            if a in want: hits.append((a, N, off, where, j, n, m, r, d))
    os.unlink(path)
print('%s: %d segments, %d steps compared, %d with differences' % (cap, nseg, nsteps, nbad))
print('  (cross: a step compared with MAME at or after the next segment start, across the slowdown; inside: any other)')
for a, (c, ss, (N, j, m, r, w)) in per.items():
    print('  1%05X: %d inside, %d cross, in %d segments; first segment %d step %d (%s) P1 %02x MAME %02x'
          % (a, c['inside'], c['cross'], len(ss), N, j, w, m, r))
for a, N, off, w, j, n, m, r, d in hits:
    print('  hit 1%05X segment %d offset %d (%s) step %d irq %d P1 %02x MAME %02x; the step: %s' % (a, N, off, w, j, n, m, r,
          ' '.join('1%05X:%02x/%02x' % x for x in d[:40])))
