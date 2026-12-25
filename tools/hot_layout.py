#!/usr/bin/env python3
"""The order of the hot code in the N64 cartridge's .text, from a sampling profile of the bench (NAT_ZPROF).

  hot_layout.py LOG MAP [--out build/native/hot_layout.ld] [--late REGEX] [--cover 0.99]

LOG: the ares log of a kof98-native.z64 built with NAT_ZPROF=from,to (src/native/nat_nhw.c: the EPC every 50 us in
32-byte buckets, KOF ZPROF lines); MAP: that build's link map (build/kof98-native.map). Every input section of
.text gets the samples of the buckets it covers (shared by bytes); the sections that hold COVER of the samples go
to the start of .text (ld --section-ordering-file, Makefile NAT_LAYOUT), in two groups:

- the CPU's (everything but --late): by samples per byte, the hottest first, so that the hottest 16 KB (the VR4300's
  direct-mapped instruction cache: 512 lines of 32 bytes, an address's line is bits 5-13) never put out one another;
- the --late objects' whole (the picture's build after the CPU's frame: lspc, the sprite cache, colours, the RDP's
  LSPC; NAT_ZPROF samples the CPU's frame only, so they have no samples), after a gap that puts them on the lines
  the CPU's hot code uses least (the cache lines' CPU samples per byte, summed over the CPU group; the gap that gives
  the --late code's bytes the least of it).

The file is generated: never by hand, never in git (it names the ROM's functions)."""
import argparse, collections, re, sys

LINE, WAYS = 32, 512   # VR4300 I-cache: 16 KB direct-mapped, 32-byte lines


def parse_map(path):
    """the input sections of the .text output section: (address, size, section, object)"""
    out, inside, pend = [], False, None
    for ln in open(path, errors='replace'):
        ln = ln.rstrip('\n')
        if re.match(r'^\.text\s', ln): inside = True; continue
        if inside and re.match(r'^\.\S', ln): break
        if not inside: continue
        m = re.match(r'^ (\.\S+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$', ln)
        if m:
            out.append((int(m.group(2), 16), int(m.group(3), 16), m.group(1), m.group(4))); pend = None; continue
        m = re.match(r'^ (\.\S+)$', ln)
        if m: pend = m.group(1); continue
        m = re.match(r'^\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$', ln)
        if m and pend:
            out.append((int(m.group(1), 16), int(m.group(2), 16), pend, m.group(3))); pend = None; continue
        pend = None
    return [s for s in out if s[1] > 0]


def obj_pattern(obj):
    """the object as a linker-script file pattern: an archive member as archive:member"""
    m = re.match(r'^(.*/)?([^/(]+)\(([^)]+)\)$', obj)
    if m: return f'*{m.group(2)}:{m.group(3)}'
    return '*' + obj.split('/')[-1]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('log'); ap.add_argument('map')
    ap.add_argument('--out', default='build/native/hot_layout.ld')
    ap.add_argument('--late', default=r'/(lspc|spr_cache|colour|rdp_lspc|neo_vi)\.o$')
    ap.add_argument('--cover', type=float, default=0.99)
    a = ap.parse_args()
    t = open(a.log, errors='replace').read()
    m = re.search(r'KOF ZPROFSTART us=(\d+) frames=(\d+) total=(\d+) out=(\d+) bucket=(\d+)', t)
    if not m: sys.exit(f'{a.log}: no KOF ZPROFSTART line (a NAT_ZPROF build)')
    bk = int(m.group(5))
    hist = collections.Counter()
    for ad, n in re.findall(r'KOF ZPROF ([0-9a-f]{8}) (\d+)', t): hist[int(ad, 16)] += int(n)
    secs = parse_map(a.map)
    secs.sort()
    starts = [s[0] for s in secs]
    import bisect
    samp = collections.Counter()
    unmapped = 0
    for ad, n in hist.items():
        # the sections the bucket [ad, ad + bk) covers, the samples shared by the bytes of each
        i = bisect.bisect_right(starts, ad + bk - 1) - 1
        parts = []
        while i >= 0 and secs[i][0] + secs[i][1] > ad:
            lo, hi = max(ad, secs[i][0]), min(ad + bk, secs[i][0] + secs[i][1])
            if hi > lo: parts.append((i, hi - lo))
            if secs[i][0] <= ad: break
            i -= 1
        if not parts: unmapped += n; continue
        tot = sum(b for _, b in parts)
        for k, b in parts: samp[k] += n * b / tot
    total = sum(hist.values())
    late_re = re.compile(a.late)
    keys = sorted(samp, key=lambda k: -samp[k])
    chosen, acc = [], 0.0
    for k in keys:
        if secs[k][2] in ('.boot', '.text'): continue   # the entry point and the plain .text stay first, as n64.ld has them
        chosen.append(k); acc += samp[k]
        if acc >= a.cover * (total - unmapped): break
    dens = lambda k: samp[k] / secs[k][1]
    cpu = sorted((k for k in chosen if not late_re.search(secs[k][3])), key=lambda k: -dens(k))
    # the late objects whole (NAT_ZPROF samples the CPU's frame only: the picture's code has no samples), in their
    # own order, each byte the same weight
    late = [k for k in range(len(secs)) if late_re.search(secs[k][3]) and secs[k][2] not in ('.boot', '.text')]
    # where the CPU group puts its samples per byte on the cache's lines, from the start of the ordered code
    heat = [0.0] * WAYS
    off = 0
    for k in cpu:
        size = secs[k][1]; d = dens(k)
        for b in range(off, off + size, LINE): heat[(b // LINE) % WAYS] += d * min(LINE, off + size - b)
        off += size
    cpu_bytes = off
    # the gap before the late group: the one (in lines) that puts its samples on the coolest lines
    lprof = []
    o2 = 0
    for k in late:
        size = secs[k][1]
        for b in range(o2, o2 + size, LINE): lprof.append(min(LINE, o2 + size - b))
        o2 += size
    best, gap = None, 0
    for g in range(WAYS):
        base = (cpu_bytes // LINE + g)
        cost = sum(w * heat[(base + j) % WAYS] for j, w in enumerate(lprof))
        if best is None or cost < best: best, gap = cost, g
    with open(a.out, 'w') as f:
        f.write(f'/* Generated by tools/hot_layout.py from {a.log} and {a.map}: never by hand, never in git.\n'
                f' * {total} samples ({unmapped} outside .text); {len(cpu)} CPU sections ({cpu_bytes} bytes, '
                f'{sum(samp[k] for k in cpu):.0f} samples), {len(late)} late ones ({o2} bytes, '
                f'{sum(samp[k] for k in late):.0f} samples) after a gap of {gap} lines */\n')
        f.write('.text : {\n  *(.boot)\n  *(.text)\n')
        for k in cpu: f.write(f'  {obj_pattern(secs[k][3])}({secs[k][2]})\n')
        if late:
            f.write(f'  . = ALIGN({LINE});\n  . += {gap * LINE};\n')
            for k in late: f.write(f'  {obj_pattern(secs[k][3])}({secs[k][2]})\n')
        f.write('}\n')
    print(f'{a.out}: {len(cpu)} CPU sections, {cpu_bytes} bytes; {len(late)} late, {o2} bytes, gap {gap} lines; '
          f'{acc / max(1, total - unmapped):.1%} of the samples in .text')


if __name__ == '__main__':
    main()
