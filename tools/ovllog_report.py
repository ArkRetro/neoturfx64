#!/usr/bin/env python3
"""Reads the KOF OVLLOG lines of kof98-native-ovllog.z64 (src/native/nat_ovl_log.c: one per overlay group load) and
writes, for lane A's placement of the groups:
  OUT.txt         one line per load: irq frame group window windows evicted ipc top ret, then what asked for it:
                  call SITE>TARGET (TOP is the return address of a JSR/BSR at SITE whose target is one of the
                  group's functions), back SITE (RET is the return address of a JSR/BSR at SITE: a return into the
                  group after a call out of it), or other;
  OUT-report.txt  loads per interrupt (all, and in FIRST-LAST), the groups loaded most, the (loaded, evicted)
                  pairs, the call sites and return points, in FIRST-LAST.
The instruction before TOP or RET is decoded from the program image and the BIOS (68000 bytes).
usage: tools/ovllog_report.py ARES_LOG GROUPS_TXT PROG_BIN BIOS_SP1 OUT [FIRST LAST]"""
import collections, re, sys

log, groups_txt, prog, bios_path, out = sys.argv[1:6]
first, last = (int(sys.argv[6]), int(sys.argv[7])) if len(sys.argv) > 7 else (4500, 7000)
rom = open(prog, 'rb').read()
b = open(bios_path, 'rb').read()
bios = bytes(x for i in range(0, len(b), 2) for x in (b[i + 1], b[i]))   # as nathost: the BIOS file's words swapped
groups = {}
for line in open(groups_txt):
    f = line.split()
    groups[int(f[0])] = (int(f[1]), [int(x, 16) for x in f[2:]])

def word(a):
    if a < len(rom) - 1: return rom[a] << 8 | rom[a + 1]
    if 0xc00000 <= a < 0xc00000 + len(bios) - 1: a -= 0xc00000; return bios[a] << 8 | bios[a + 1]
    return None

def s16(v): return v - 0x10000 if v & 0x8000 else v

def call_before(r):
    """the JSR/BSR whose return address is r: (its address, its target or None for an indirect JSR)"""
    w6, w4, w2 = word(r - 6), word(r - 4), word(r - 2)
    if w6 == 0x4eb9 and word(r - 4) is not None: return r - 6, (word(r - 4) << 16 | word(r - 2)) & 0xffffff
    if w4 == 0x6100: return r - 4, (r - 2 + s16(w2)) & 0xffffff
    if w4 == 0x4eba: return r - 4, (r - 2 + s16(w2)) & 0xffffff
    if w4 == 0x4eb8: return r - 4, s16(w2) & 0xffffff
    if w2 is not None and w2 >> 8 == 0x61 and w2 & 0xff: return r - 2, (r + (w2 & 0xff) - (0x100 if w2 & 0x80 else 0)) & 0xffffff
    if w2 is not None and w2 & 0xfff8 == 0x4e90: return r - 2, None   # JSR (An)
    if w4 is not None and w4 & 0xfff8 in (0x4ea8, 0x4eb0): return r - 4, None   # JSR d16(An), d8(An,Xn)
    return None

rows = []
pat = re.compile(r'KOF OVLLOG i=(-?\d+) f=(\d+) g=(\d+) w=(\d+) n=(\d+) ev=(\S+) ipc=([0-9a-f]+) top=([0-9a-f]+) ret=([0-9a-f]+)')
for line in open(log, errors='replace'):
    m = pat.search(line)
    if not m: continue
    i, f, g, w, n = (int(x) for x in m.groups()[:5])
    ev, ipc, top, ret = m.group(6), int(m.group(7), 16), int(m.group(8), 16) & 0xffffff, int(m.group(9), 16)
    entries = groups[g][1]
    kind = 'other'
    c = call_before(top) if top & 1 == 0 else None
    if c and c[1] in entries: kind = 'call %06x>%06x' % c
    else:
        c = call_before(ret) if ret and ret & 1 == 0 else None
        if c: kind = 'back %06x' % c[0]
    rows.append((i, f, g, w, n, ev, ipc, top, ret, kind))

with open(out + '.txt', 'w') as o:
    o.write('# irq frame group window windows evicted ipc top ret kind (tools/ovllog_report.py)\n')
    for r in rows: o.write('%d %d %d %d %d %s %06x %06x %06x %s\n' % r)

per = collections.Counter(r[0] for r in rows)
sel = [r for r in rows if first <= r[0] <= last]
with open(out + '-report.txt', 'w') as o:
    o.write('loads: %d in all, %d in interrupts %d-%d (%d interrupts)\n' % (len(rows), len(sel), first, last, last - first + 1))
    hist = collections.Counter(per.get(i, 0) for i in range(first, last + 1))
    o.write('interrupts by loads in %d-%d: %s\n' % (first, last, ' '.join('%d:%d' % kv for kv in sorted(hist.items()))))
    o.write('most loads in one interrupt: %s\n' % ' '.join('irq %d: %d' % kv for kv in per.most_common(10)))
    kinds = collections.Counter(r[9].split()[0] for r in sel)
    o.write('what asked for them (%d-%d): %s\n\n' % (first, last, ' '.join('%s %d' % kv for kv in kinds.most_common())))
    o.write('groups loaded most (%d-%d): loads group window windows entries\n' % (first, last))
    for g, k in collections.Counter(r[2] for r in sel).most_common(60):
        o.write('  %5d  g%-5d w%-2d n%d  %s\n' % (k, g, groups[g][0], next(r[4] for r in sel if r[2] == g), ' '.join('%06x' % e for e in groups[g][1])))
    o.write('\n(loaded, evicted) pairs (%d-%d): loads loaded evicted window\n' % (first, last))
    for (g, ev, w), k in collections.Counter((r[2], r[5], r[3]) for r in sel).most_common(60):
        o.write('  %5d  g%-5d ev %-12s w%d\n' % (k, g, ev, w))
    o.write('\ncalls into a group and returns into one (%d-%d): loads kind group\n' % (first, last))
    for (kd, g), k in collections.Counter((r[9], r[2]) for r in sel).most_common(80):
        o.write('  %5d  %-24s g%d\n' % (k, kd, g))
    o.write('\nloads per interrupt (all): irq:loads for the interrupts with loads\n')
    ks = sorted(per)
    for x in range(0, len(ks), 16): o.write('  ' + ' '.join('%d:%d' % (i, per[i]) for i in ks[x:x + 16]) + '\n')
print('%s: %d loads, %d in %d-%d' % (out, len(rows), len(sel), first, last))
