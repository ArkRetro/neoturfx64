#!/usr/bin/env python3
"""The order of .text for the VR4300's I-cache (16 KB direct-mapped, 512 lines of 32 bytes) and the place of the data
for its D-cache, from ares-cprof's line traces of the ROM (tools/icache_layout.sh; docs/CPU.md 10).

  icache_layout.py window LOG DUMPS F0 F1    an ARES_CPROF run's time between its first dump after the KOF LIVE
                                             line of F0 and its last before that of F1 (frames F0+1..F1): "from,to" in
                                             emulated ms for ARES_CPROF_ITRACE_MS; LOG the ares log (its "CPROF dump N"
                                             lines), DUMPS the profile's "D N clock" lines (the clock at 187.5 MHz,
                                             ares-cprof's: 37 500 000 a 200 ms dump interval)
  icache_layout.py move FROM.map TO.map IN OUT
                                             a trace of the build FROM.map is the link map of, moved to TO.map's build:
                                             each line by the .text input section at its first byte (name and object),
                                             at the same offset there; lines outside them keep their address;
                                             --rename SECTION=SYMBOL...: FROM's SECTION (code moved to another object)
                                             is TO's function SYMBOL, at the same offset from it
  icache_layout.py place MAP OUT.ld TRACE... [--hot N] [--depth D] [--gaps G] [--grow B] [--last-obj RE] [--together RE]
                                             the layout of MAP's build from the traces (each already of MAP's build)
  icache_layout.py check MAP LD              every section LD places has, in MAP, the size LD was made for
  icache_layout.py same LD MAP...            every section LD places is at the same address in each MAP (.text) or
                                             at the same address mod 8 KB (the data): release, replay and bench
  icache_layout.py doff MAP:DTRACE... [--rodata-off R] [--data-off D]
                                             the offsets of .rodata and .data mod 8 KB for the D-cache (8 KB
                                             direct-mapped, 512 lines of 16 bytes) from data traces (ARES_CPROF_DTRACE)
                                             of builds linked with R and D (tools/icache/ic.c dsim, dscan)

place: the sections the traces run go first, the most referenced per line first; before each, a gap of 0..G-1 lines,
the one whose lines' sets cost least against the lines placed so far, the cost the temporal relationship graph of the
N hottest lines (tools/icache/ic.c trg: w(a, b) for b referenced between two references to a among the D most recent
hot lines). Each section keeps its address mod 32 and gets its address explicitly (. = offset from .text's start):
the layout is the one of the exact code of MAP, and check says when it is not. The gaps hold sections that do not
run, each at its address too: a gap is only as long as the code that does not run can still fill, plus B bytes in all
(--grow, 0), because every 4 KB more of .text is a P ROM page fewer (kof_main.c, PAGE_SLOTS_MAX). The objects that
match --last-obj (kof_main: its code changes with the bench and replay variables) are not placed: the linker puts them
after, so that the release, replay and bench builds have the same .text. The traces are simulated before and after
(fills; kof_main's lines where they were).
The --together group's first gap is chosen for all the group's lines at their offsets from it (--no-group-cost: for
the first section's own lines only, as before). --fixed-maps MAP...: the --last-obj sections' hot lines taken where
those links (a first link with the same layout) put them, against which every gap is chosen too (chain_play_s1's
three windows, lane B5: no gain, their place moves by one to seven lines from one pass to the next).
The data (.rodata, .data, .sdata, .sbss, .bss) follow: .rodata, .data and .bss each start at a multiple of 8 KB plus
an offset (--rodata-off, --data-off from doff; .bss 0), so that the data's addresses mod 8 KB (the D-cache's sets) do
not depend on the length of .text; in each, MAP's input sections in MAP's order but the merged ones (strings,
constants) and those not in every --variants map (the bench and replay builds) with the same size, which the linker
puts after them: what changes between release, replay and bench is last.

The file is generated from runs of the ROM (never by hand)."""
import argparse, bisect, collections, hashlib, os, re, struct, subprocess, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from hot_layout import parse_map, obj_pattern

NL = 1 << 23   # lines of 8 MB of RDRAM
DATA = ('.rodata', '.data', '.sdata', '.sbss', '.bss')   # n64.ld's data output sections, in their order
ALIGNED = {'.rodata': 'rodata', '.data': 'data', '.bss': None}   # those that start at a multiple of the D-cache size
DC = 0x2000   # the VR4300's D-cache: 8 KB direct-mapped, 512 lines of 16 bytes
MERGE = re.compile(r'\.(str|cst)\d')   # merged input sections (strings, constants): the linker joins them
LSPC = re.compile(r"\.bss\.0lspc")   # the sprite path's data placed for the D-cache (write_data)


def parse_out(path, name):
    """the input sections of output section NAME of a link map: (address, size, section, object)"""
    out, inside, pend = [], False, None
    for ln in open(path, errors='replace'):
        ln = ln.rstrip('\n')
        if re.match(r'^' + re.escape(name) + r'(\s|$)', ln): inside = True; continue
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
    return [x for x in out if x[1] > 0]
L = lambda ad: (ad & 0x1fffffff) >> 5


def ic_tool():
    exe = os.path.join('build', 'native', 'icache', 'ic')
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'icache', 'ic.c')
    if not os.path.exists(exe) or os.path.getmtime(exe) < os.path.getmtime(src):
        os.makedirs(os.path.dirname(exe), exist_ok=True)
        subprocess.run(['cc', '-O2', '-o', exe, src], check=True)
    return exe


def md5(path):
    h = hashlib.md5()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''): h.update(b)
    return h.hexdigest()


def cmd_window(a):
    d = None; lo = hi = None
    for ln in open(a.log, errors='replace'):
        m = re.match(r'CPROF dump (\d+)', ln)
        if m: d = int(m.group(1)); continue
        m = re.match(r'KOF LIVE frames=(\d+) ', ln)
        if m and int(m.group(1)) == a.f0 and d is not None: lo = d + 1
        if m and int(m.group(1)) == a.f1: hi = d
    clk = {int(x[1]): int(x[2]) for x in (ln.split() for ln in open(a.dumps)) if len(x) == 3 and x[0] == 'D'}
    if lo is None or hi is None or hi <= lo or lo not in clk or hi not in clk:
        sys.exit(f'{a.log}: no two dumps between the KOF LIVE lines of {a.f0} and {a.f1}')
    print(f'{clk[lo] // 187500},{clk[hi] // 187500}')


def map_syms(path):
    """the global symbols of a link map's .text: name -> address"""
    out, inside = {}, False
    for ln in open(path, errors='replace'):
        if re.match(r'^\.text\s', ln): inside = True; continue
        if inside and re.match(r'^\.\S', ln): break
        m = inside and re.match(r'^\s+0x([0-9a-f]{8,16})\s+([A-Za-z_]\w*)\s*$', ln)
        if m: out[m.group(2)] = int(m.group(1), 16)
    return out


def cmd_move(a):
    A = sorted(parse_map(a.frm)); B = {(s[2], s[3]): s for s in parse_map(a.to)}
    # --rename SECTION=SYMBOL: FROM's input section SECTION (of the object that has it, not in TO) is TO's function
    # SYMBOL (the code moved to another object): its lines at the same offset from the symbol
    if a.rename:
        sy = map_syms(a.to)
        for r in a.rename:
            sec, sym = r.split('=')
            for s in A:
                if s[2] == sec and (s[2], s[3]) not in B:
                    if sym not in sy: sys.exit(f'move: {sym} not in {a.to}')
                    B[(s[2], s[3])] = (sy[sym], s[1], s[2], s[3]); print(f'move: {s[3]}({sec}) -> {sym} {sy[sym]:#x}', file=sys.stderr)
    st = [s[0] & 0x1fffffff for s in A]
    t = np.fromfile(a.inp, dtype='<u4')
    u, inv = np.unique(t, return_inverse=True)
    nu = np.empty_like(u); same = moved = kept = 0
    for k, ln in enumerate(u):
        ad = int(ln) << 5; i = bisect.bisect_right(st, ad) - 1
        if i < 0 or ad >= st[i] + A[i][1]:   # the line's start in padding: the section that starts in it
            i += 1
            if i >= len(A) or st[i] >= ad + 32: nu[k] = ln; kept += 1; continue
            ad = st[i]
        s = A[i]; d = B.get((s[2], s[3]))
        if d is None: nu[k] = ln; kept += 1; continue
        nu[k] = ((d[0] & 0x1fffffff) + (ad - st[i])) >> 5
        if nu[k] == ln: same += 1
        else: moved += 1
    nu[inv].astype('<u4').tofile(a.out)
    print(f'{a.out}: {len(t)} entries, {len(u)} lines: {same} at the same address, {moved} moved, {kept} kept (in no '
          f'section of both)', file=sys.stderr)


def cmd_place(a):
    ic = ic_tool()
    allsecs = parse_map(a.map)
    last_re = re.compile(a.last_obj)
    secs = [s for s in allsecs if s[2].startswith('.text.') and not last_re.search(s[3])]   # (.boot, .text, .init,
                                                                                       # .fini: where n64.ld has them)
    t = np.concatenate([np.fromfile(p, dtype='<u4') for p in a.traces]) & (NL - 1)
    tmp = a.out + '.trace'
    t.astype('<u4').tofile(tmp)
    refs = np.bincount(t, minlength=NL)
    sref = []
    for i, (ad, sz, nm, ob) in enumerate(secs):
        l0, l1 = L(ad), L(ad + sz - 1)
        r = int(refs[l0:l1 + 1].sum())
        if r: sref.append((r / (l1 - l0 + 1), i))
    sref.sort(reverse=True)
    if a.together:   # these sections one after another, where the first of them goes, no gap between them
        tg = re.compile(a.together)
        grp = [x for x in sref if tg.search(f'{secs[x[1]][3]}({secs[x[1]][2]})')]
        if grp:
            at = sref.index(grp[0]); rest = [x for x in sref if x not in grp]
            sref = rest[:at] + grp + rest[at:]
        together = {k for _, k in grp[1:]}
        group = [k for _, k in grp]
    else:
        together = set(); group = []
    hot = np.argsort(-refs)[:a.hot]; hot = hot[refs[hot] > 0]
    with open(a.out + '.hot', 'w') as f: f.write(''.join(f'{x:x}\n' for x in hot))
    W = np.zeros((len(hot), len(hot)), dtype=np.float32); hi = {int(x): k for k, x in enumerate(hot)}
    p = subprocess.run([ic, 'trg', tmp, a.out + '.hot', str(a.depth)], capture_output=True, text=True, check=True)
    for ln in p.stdout.split('\n'):
        if not ln: continue
        x, y, w = ln.split(); i, j = hi[int(x, 16)], hi[int(y, 16)]; W[i, j] = W[j, i] = int(w)
    base = min(s[0] for s in allsecs if s[2] not in ('.boot', '.text'))   # where the placed sections start
    tstart = int(open(a.map, errors='replace').read().split('\n.text ', 1)[1].split()[0], 16)   # .text's start
    exe = {k for _, k in sref}
    lowbit = lambda x: x & -x
    cold = sorted((k for k in range(len(secs)) if k not in exe), key=lambda k: -secs[k][1])   # the gaps' fillers
    room = lambda k: secs[k][1]
    cold_left = sum(secs[c][1] for c in cold); grow = a.grow
    used = set()
    M = np.zeros((len(hot), 512), dtype=np.float32)   # the placed hot lines, one-hot on their set
    cur = base; place = []; relmap = []; cost = 0.0
    # --fixed-maps: the sections of --last-obj (not placed) where those links of the layout put them (a first link of
    # the same layout: their place depends on the length of the placed code, which the order does not change), their
    # hot lines taken in M from the start: the gaps are chosen against them too
    nfix = 0
    for fi, fm in enumerate(a.fixed_maps):
        F = {(x[2], x[3]): x[0] for x in parse_map(fm)}
        for ad, sz, nm, ob in allsecs:
            if not (nm.startswith('.text.') and last_re.search(ob)) or (nm, ob) not in F: continue
            fa = F[(nm, ob)]
            for x in range(L(ad), L(ad + sz - 1) + 1):
                nx = L(max(x << 5, ad & 0x1fffffff) - (ad & 0x1fffffff) + (fa & 0x1fffffff))
                if fi == 0: relmap += [x, nx]
                if x in hi: M[hi[x], nx & 511] = 1; nfix += 1
    if a.fixed_maps: print(f'{nfix} hot lines of --last-obj fixed where {", ".join(map(os.path.basename, a.fixed_maps))} have them')
    # --fixed-from ADDR: the hot lines from ADDR on (the overlay windows, src/native/p1_ovl.c nat_ovl_windows: past the
    # placed code) taken in M from the start too, --fixed-move bytes from where the traces have them
    if a.fixed_from:
        f0 = L(int(a.fixed_from, 0) & 0x1fffffff); mv = int(a.fixed_move, 0) >> 5; nf = 0
        for x in hi:
            if x >= f0: M[hi[x], (x + mv) & 511] = 1; nf += 1
        for x in range(f0, NL):
            if mv and refs[x]: relmap += [x, x + mv]
        print(f'{nf} hot lines from {a.fixed_from} on fixed ({mv * 32:+#x})')
    # the --together group's offsets from its first's line (each after the one before, at its own address mod 32):
    # the first's gap is chosen for the whole group's lines
    gplan, p_ = [], None
    for k in group:
        ad, sz = secs[k][0], secs[k][1]
        p_ = (ad & 31) if p_ is None else ((p_ + 31) & ~31) + (ad & 31)
        gplan.append((k, p_ >> 5)); p_ += sz
    for _, k in sref:
        ad, sz, nm, ob = secs[k]
        l0, l1 = L(ad), L(ad + sz - 1); off = ad & 31
        lines = np.arange(l0, l1 + 1)
        hk = [(j, hi[int(x)]) for j, x in enumerate(lines) if int(x) in hi]
        a0 = (cur + 31) & ~31

        def fill_for(na):   # code that does not run, in the gap (each at its own alignment: its address's low bit, to 32)
            fl = []; c_ = cur
            for c in cold:
                if na - c_ < 4: break
                al = min(32, lowbit(secs[c][0]) or 32); p0 = (c_ + al - 1) & ~(al - 1)
                if p0 + room(c) <= na: fl.append((c, p0)); c_ = p0 + room(c)
            return fl, c_
        best, bg = None, 0; fill, fc = fill_for(a0 + off)
        if k in together:   # right after the one before
            fill, fc = [], cur
        elif hk or (group and k == group[0] and a.group_cost):
            if group and k == group[0] and a.group_cost:
                gk = []
                for k2, d in gplan:
                    a2 = secs[k2][0]
                    gk += [(d + j, hi[int(x)]) for j, x in enumerate(range(L(a2), L(a2 + secs[k2][1] - 1) + 1)) if int(x) in hi]
                idx = np.array([h for _, h in gk]); rel = np.array([j for j, _ in gk])
            else:
                idx = np.array([h for _, h in hk]); rel = np.array([j for j, _ in hk])
            C = W[idx] @ M
            cs = []
            for g in range(a.gaps):
                if g and a0 + off + 32 * g - cur > cold_left + max(grow, 0): break   # no code left to fill it
                nl = L(a0 + off) + g
                cs.append((float(C[np.arange(len(idx)), (nl + rel) & 511].sum()), g))
            cs.sort()
            for c, g in cs:   # the cheapest gap that the code that does not run fills, but for --grow bytes in all
                fl, c_ = fill_for(a0 + off + 32 * g)
                if g == 0 or a0 + off + 32 * g - c_ <= max(grow, 0) + (a0 + off - cur):
                    best, bg, fill, fc = c, g, fl, c_; break
            cost += best
        na = a0 + off + 32 * bg
        for c, p0 in fill: used.add(c); cold_left -= room(c)
        if fill: cold = [c for c in cold if c not in used]
        cur = fc
        grow -= na - cur
        place.append((k, na, fill))
        nl0 = L(na)
        for j, x in enumerate(lines): relmap += [int(x), nl0 + j]
        for j, h in hk: M[h, (nl0 + j) & 511] = 1
        cur = na + room(k)
    with open(a.out, 'w') as f:
        f.write(f'/* Generated by tools/icache_layout.py (tools/icache_layout.sh): {len(place)} sections that run, '
                f'placed for the I-cache;\n * map {os.path.basename(a.map)} {md5(a.map)}\n')
        for p_ in a.traces: f.write(f' * trace {os.path.basename(p_)} {md5(p_)}\n')
        f.write(f' * data: .rodata and .data at {a.rodata_off:#x} and {a.data_off:#x} of their 8 KB (icache_layout.py doff)\n')
        f.write(' * each line: the section and the size it was placed with (tools/icache_layout.py check) */\n')
        f.write('.text : {\n  *(.boot)\n  *(.text)\n')
        for k, na, fill in place:
            for c, p0 in fill:   # each at its address too
                f.write(f'  . = {p0 - tstart:#x};\n  {obj_pattern(secs[c][3])}({secs[c][2]})   /* {secs[c][1]:#x} */\n')
            f.write(f'  . = {na - tstart:#x};\n  {obj_pattern(secs[k][3])}({secs[k][2]})   /* {secs[k][1]:#x} */\n')
        f.write('}\n')
        nd = write_data(f, a)
    open(a.out + '.rel', 'wb').write(struct.pack(f'<{len(relmap)}I', *relmap))
    print(f'{a.out}: {len(place)} sections that run ({sum(secs[k][1] for k, _, _ in place)} bytes) and '
          f'{sum(len(fl) for _, _, fl in place)} that do not in the gaps, {cur - base} bytes from {base:#x} '
          f'({a.grow - grow} in empty gaps); cost {cost:.0f}; {nd} data sections')
    for p_ in a.traces:
        b = subprocess.run([ic, 'sim', p_], capture_output=True, text=True, check=True).stdout.split()
        n = subprocess.run([ic, 'sim', p_, a.out + '.rel'], capture_output=True, text=True, check=True).stdout.split()
        print(f'  {os.path.basename(p_)}: {b[1]} entries, I-cache fills {b[3]} -> {n[3]}')
    for x in (tmp, a.out + '.hot', a.out + '.rel'): os.remove(x)


def write_data(f, a):
    """the data output sections: .rodata, .data and .bss each from a multiple of the D-cache size plus its offset
    (--rodata-off, --data-off; .bss 0), so that their addresses mod 8 KB do not depend on .text's length; in each, the
    input sections in MAP's order but the merged ones (strings, constants: kof_main's join them) and those that are not
    in every --variants map with the same size (kof_main's bench and replay data), which the linker puts after: the
    release, replay and bench builds have the same data at the same addresses mod 8 KB (icache_layout.py same)"""
    n = 0
    var = [{(name, x[2], x[3]): x[1] for name in DATA for x in parse_out(m, name)} for m in a.variants]
    for name in DATA:
        f.write(f'{name} : {{\n')
        if name in ALIGNED:
            off = getattr(a, ALIGNED[name] + '_off') if ALIGNED[name] else 0
            f.write(f'  . = ALIGN({DC:#x}) + {off:#x};\n')
        secs = [x for x in parse_out(a.map, name)
                if not (MERGE.search(x[2]) or any(v.get((name, x[2], x[3])) != x[1] for v in var))]
        # the sprite path's sections .bss.0lspcNN (src/lspc.c LSPC_DATA_AT, and kof_main's, rdp_lspc's and
        # spr_cache's beside them) together in NN order, where the first of them is: the pads between its 8 KB
        # arrays then put each array, and the scalars, where lspc.c says in the D-cache (the link's own order, the
        # objects' reversed one, put the scalars among the main stack's lines)
        lspc = [x for x in secs if LSPC.match(x[2])]
        if lspc:
            at = secs.index(lspc[0]); rest = [x for x in secs if not LSPC.match(x[2])]
            secs = rest[:at] + sorted(lspc, key=lambda x: x[2]) + rest[at:]
        for ad, sz, nm, ob in secs:
            f.write(f'  {obj_pattern(ob)}({nm})   /* {sz:#x} */\n'); n += 1
        f.write('}\n')
    return n


def placed(ld):
    """the sections LD places: (output section, pattern, section, size)"""
    out, cur = [], None
    for ln in open(ld):
        m = re.match(r'^(\.\S+) : \{', ln)
        if m: cur = m.group(1); continue
        m = re.match(r'\s+(\S+)\((\.\S+)\)\s+/\* (0x[0-9a-f]+) \*/', ln)
        if m: out.append((cur, m.group(1), m.group(2), int(m.group(3), 16)))
    return out


def cmd_check(a):
    size = {(x[2], obj_pattern(x[3])): x[1] for name in ('.text',) + DATA for x in parse_out(a.map, name)}
    bad = 0; n = 0
    for out, pat, sec, want in placed(a.ld):
        n += 1; s = size.get((sec, pat))
        if s != want:
            bad += 1
            if bad <= 10: print(f'{a.ld}: {pat}({sec}) placed with {want:#x} bytes, the build has '
                                 f'{s if s is None else hex(s)}')
    if bad: sys.exit(f'{a.ld}: {bad} of {n} sections with another size: not the layout of this code '
                     f'(tools/icache_layout.sh)')
    print(f'{a.ld}: the {n} sections it places have the sizes it was made for')


def out_start(path, name):
    m = re.search(r'\n' + re.escape(name) + r'\s+0x([0-9a-f]+)', open(path, errors='replace').read())
    return int(m.group(1), 16) & 0x1fffffff


def cmd_doff(a):
    """the offsets of .rodata and .data mod 8 KB (in 16-byte lines) that cost the D-cache least on the data traces,
    each of the build whose map goes with it, built with offsets R0, D0: coordinate descent from them, each step the
    best of all 512 offsets of one region (ic dscan) with the other fixed, the ties to the lowest offset"""
    ic = ic_tool(); runs = [x.split(':', 1) for x in a.runs]
    def regions(mp, dr, dd):   # [start, end) in 16-byte lines and the move; a move (K+1) << 27 more keeps each moved
        r0, d0, b0 = (out_start(mp, x) >> 4 for x in ('.rodata', '.data', '.bss'))   # region's tags its own
        return [f'{r0:x},{d0:x},{(1 << 27) + dr:x}', f'{d0:x},{b0:x},{(2 << 27) + dd:x}']
    def cost(dr, dd):
        t = 0
        for mp, tr in runs:
            o = subprocess.run([ic, 'dsim', tr] + regions(mp, dr, dd), capture_output=True, text=True, check=True).stdout.split()
            t += int(o[o.index('fills') + 1]) + int(o[o.index('wb') + 1])
        return t
    def scan(k, dr, dd):
        tot = np.zeros(512, dtype=np.int64)
        for mp, tr in runs:
            o = subprocess.run([ic, 'dscan', tr, str(k)] + regions(mp, dr, dd),
                               capture_output=True, text=True, check=True).stdout.split('\n')
            for ln in o:
                if ln: j, f, w = map(int, ln.split()); tot[j] += f + w
        return tot
    dr = dd = 0; c0 = cost(0, 0); best = c0
    for it in range(8):
        moved = False
        for k in (0, 1):
            tot = scan(k, dr, dd); j = int(np.argmin(tot))   # argmin: the first of the lowest
            nd = (dr if k == 0 else dd) + j
            if tot[j] < best and j % 512:
                best = int(tot[j]); moved = True
                if k == 0: dr = nd % 512
                else: dd = nd % 512
        if not moved: break
    R = (a.rodata_off + 16 * dr) % DC; D = (a.data_off + 16 * dd) % DC
    print(f'D-cache fills + write-backs {c0} -> {best} ({cost(dr, dd)}): --rodata-off {R:#x} --data-off {D:#x}',
          file=sys.stderr)
    print(f'--rodata-off {R:#x} --data-off {D:#x}')


def cmd_same(a):
    """every section LD places at the same address in each map (.text) or the same address mod 8 KB (the data)"""
    maps = [{(x[2], obj_pattern(x[3])): x[0] for name in ('.text',) + DATA for x in parse_out(m, name)} for m in a.maps]
    bad = 0; secs = [x for x in placed(a.ld) if not a.text or x[0] == '.text']
    for out, pat, sec, _ in secs:
        ads = [m.get((sec, pat)) for m in maps]
        mod = 0xffffffff if out == '.text' else DC - 1
        if a.text: ads = [x for x in ads if x is not None]   # (absent from a build: its code is not linked there)
        if None in ads or len({x & mod for x in ads}) > 1:
            bad += 1
            if bad <= 10: print(f'{a.ld}: {pat}({sec}) at ' + ', '.join('none' if x is None else hex(x) for x in ads))
    if bad: sys.exit(f'{a.ld}: {bad} of {len(secs)} sections not at the same address in ' + ', '.join(a.maps))
    print(f'{a.ld}: the {len(secs)} sections it places are at the same address (.text) and the same address mod '
          f'{DC:#x} (the data) in ' + ', '.join(os.path.basename(m) for m in a.maps))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest='cmd', required=True)
    p = sp.add_parser('window'); p.add_argument('log'); p.add_argument('dumps'); p.add_argument('f0', type=int); p.add_argument('f1', type=int)
    p = sp.add_parser('move'); p.add_argument('frm'); p.add_argument('to'); p.add_argument('inp'); p.add_argument('out')
    p.add_argument('--rename', nargs='*', default=[])
    for name in ('place', 'check'):
        p = sp.add_parser(name); p.add_argument('map')
        if name == 'place': p.add_argument('out'); p.add_argument('traces', nargs='+')
        else: p.add_argument('ld')
        p.add_argument('--last-obj', default=r'kof_main[^/]*\.o$')
        p.add_argument('--together', default='')   # RE on "object(section)": those sections placed one after another
        if name == 'place':
            p.add_argument('--hot', type=int, default=3000); p.add_argument('--depth', type=int, default=1024)
            p.add_argument('--gaps', type=int, default=256); p.add_argument('--grow', type=int, default=0)
            p.add_argument('--variants', nargs='*', default=[])
            p.add_argument('--fixed-maps', nargs='*', default=[])
            p.add_argument('--fixed-from', default=''); p.add_argument('--fixed-move', default='0')
            p.add_argument('--no-group-cost', dest='group_cost', action='store_false')
            p.add_argument('--rodata-off', type=lambda x: int(x, 0), default=0)
            p.add_argument('--data-off', type=lambda x: int(x, 0), default=0)
    p = sp.add_parser('same'); p.add_argument('ld'); p.add_argument('maps', nargs='+')
    p.add_argument('--text', action='store_true', help='the .text only (a layout whose data keep the link order); a section absent from a build is not counted')
    p = sp.add_parser('doff'); p.add_argument('runs', nargs='+')
    p.add_argument('--rodata-off', type=lambda x: int(x, 0), default=0)
    p.add_argument('--data-off', type=lambda x: int(x, 0), default=0)
    a = ap.parse_args()
    {'window': cmd_window, 'move': cmd_move, 'place': cmd_place, 'check': cmd_check, 'same': cmd_same, 'doff': cmd_doff}[a.cmd](a)


if __name__ == '__main__':
    main()
