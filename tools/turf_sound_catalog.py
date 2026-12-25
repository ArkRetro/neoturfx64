#!/usr/bin/env python3
"""tools/turf_sound_catalog.py [OUT.tsv]: the catalogue of Neo Turf Masters' sound commands (200-m1), for step 3
(docs/TURF_SONIDO.md). Numbers only: the ROM is read from build/rom at run time; the output goes to build/audio.

Each command the driver has (the song table 0x7D5E, entries 0x22-0x33; the effect tables 0x8227 for mode 10 and
0x85A7 for mode 11, 0xE0 entries each; 0x0F, the driver's own coin effect 0x24F7) is sent alone after the BIOS's
boot events (those of every capture, as tools/turf_replies.py on lane-t1) to tools/recomp/z80ymlog (MAME 0.264's Z80
core, the YM2610 of src/audio/ym2610.c), and the YM2610 writes that follow are read:
- channels: FM key-ons (0x28), SSG amplitudes (0x08-0x0A, non-zero), ADPCM-A key-ons (part 1, 0x00), ADPCM-B
  starts (0x10 bit 7);
- the end: the last key-on plus what it then plays (ADPCM: its address range at 18 518 Hz, ADPCM-B at its delta-N;
  FM and SSG: the next key-off or zero amplitude written), or "still going" at the end of the window;
- the loop, from the driver's own state (z80ymlog's slot pointers): each track loops on its own (a jump back in its
  data, opcode C2, or C4's repeats). A track's period is the mean interval between passes of the same jump, counted in
  main-loop passes (F800: one sequencer step each); the command's loop is the least common multiple of its tracks'
  periods and starts where the last of them starts looping. Passes become seconds at the mean rate measured in the same
  run: the driver drops a timer tick when two are still pending (1E91), so a pass is a little longer than a tick.
Header data from the ROM: songs' tempo byte and tracks (5 bytes: pointer, 0, priority), effects' stop list, group and
tracks (pointer, 0, priority)."""
import os, subprocess, sys, json, collections, math
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); os.chdir(ROOT)
W = 'build/z80r'; F = 202752; HZ = 12000000
BOOT = ['2754 S 0', '56036679 W 1', '56067271 S 1', '56072653 S 0', '56075385 S 0', '56687187 S 1', '56688299 W 3', '57079575 W 1',
        '57089277 S 1', '57089325 W 3']
T0 = 62000000
m = open('build/rom/200-m1.m1', 'rb').read()
p3 = lambda o: m[o] | m[o + 1] << 8 | m[o + 2] << 16

def build():
    os.makedirs(W, exist_ok=True)
    if not os.path.exists(W + '/v.bin'):
        open(W + '/v.bin', 'wb').write(b''.join(open(f'build/rom/200-v{k}.v{k}', 'rb').read() for k in (1, 2, 3, 4)))
    subprocess.run(['cc', '-O2', '-w', '-I', 'src', '-I', 'src/z80', '-I', 'tools/recomp', '-o', W + '/z80ymlog', 'tools/recomp/z80ymlog.c',
                    'tools/recomp/hwz80.c', 'src/neo/neo_sched.c', 'src/neo/upd4990a.c', 'src/audio/ym2610.c', '-lm'], check=True)

def headers():
    cmds = []
    for c in range(0x22, 0x34):
        q = p3(0x7d5e + (c - 0x20) * 4); t = []; x = q + 1
        while len(t) < 14 and p3(x): t.append((p3(x), m[x + 4])); x += 5
        cmds.append(dict(cmd='00%02X' % c, kind='song', hdr=q, tempo=m[q], tracks=len(t), prio=sorted({p for _, p in t}), stops=[], group=''))
    for bank, tb in ((0x10, 0x8227), (0x11, 0x85a7)):
        for c in range(0x20, 0x100):
            q = p3(tb + (c - 0x20) * 4)
            if not q: continue
            stops = ['%04X' % (m[q + 2 * i] | m[q + 2 * i + 1] << 8) for i in range(4) if m[q + 2 * i] | m[q + 2 * i + 1]]
            t = []; x = q + 9
            while p3(x): t.append((p3(x), m[x + 4])); x += 5
            cmds.append(dict(cmd='%02X%02X' % (bank, c), kind='effect', hdr=q, tempo='', tracks=len(t), prio=sorted({p for _, p in t}), stops=stops, group=m[q + 8]))
    cmds.append(dict(cmd='0F', kind='effect (coin, 24F7)', hdr=0x24f7, tempo='', tracks=1, prio=[m[0x24f7 + 13]], stops=[], group=m[0x24f7 + 8]))
    return cmds

def run(c, secs):
    ev = list(BOOT)
    if c['cmd'] == '0F': ev.append(f'{T0} W F')
    else: ev += [f'{T0} W {c["cmd"][:2]}', f'{T0 + F} W {c["cmd"][2:]}']
    o = subprocess.run([W + '/z80ymlog', 'build/rom/sm1.sm1', 'build/rom/200-m1.m1', W + '/v.bin', str(T0 + F + secs * HZ), 'slots'],
                       input='\n'.join(ev) + '\n', capture_output=True, text=True, check=True).stdout.splitlines()
    if any(l.startswith('UNMODELLED') for l in o): raise SystemExit(c['cmd'] + ': an access the sound model does not have')
    ys, rp, js, ts = [], [], [], []; passes = 0; last = None; t = 0
    for l in o:
        x = l.split()
        if x[0] == 'Y': ys.append((int(x[1]), int(x[2]), int(x[3], 16), int(x[4], 16)))
        elif x[0] == 'R': rp.append((int(x[1]), int(x[2], 16)))
        elif x[0] == 'T':
            t = int(x[1]); v = int(x[2], 16); passes += (v - last) % 256 if last is not None else 0; last = v
            if t > T0 + F: ts.append((t, passes))
        elif x[0] == 'J' and t > T0 + F: js.append((t, passes, int(x[1]), x[2], x[3]))
    return [y for y in ys if y[0] > T0], [r for r in rp if r[0] > T0], js, ts

def analyse(ys, secs):
    """channels keyed, end (s after the command; per channel: a key-on holds it until its key-off, dump or zero amplitude,
    an ADPCM sample without repeat until its end address at its rate), still going at the window's end, key-ons"""
    t1 = T0 + F; W1 = T0 + F + secs * HZ; reg = [dict(), dict()]; keys = 0; ch = set(); until = {}; pb = None; ev = []; lastb = None
    FMCH = {1: 'FM1', 2: 'FM2', 5: 'FM3', 6: 'FM4'}
    for t, part, r, v in ys:
        reg[part][r] = v
        if pb and t - pb[0] >= HZ // 500:   # ADPCM-B: delta-N is written after the start (2 ms)
            dn = reg[0].get(0x1a, 0) << 8 | reg[0].get(0x19, 0)
            dur = int(pb[1] * 512 / max(dn, 1) * 65536 / 55555.5 * HZ); lastb = (pb[0], dur)
            until['PCMB'] = W1 if pb[2] else pb[0] + dur; pb = None
        if part == 0 and r == 0x28 and (v & 7) in FMCH:
            c = FMCH[v & 7]
            if v & 0xf0:
                ch.add(c); keys += 1; until[c] = W1; b_ = (0 if (v & 7) < 4 else 1, (v & 3) - 1)
                ev.append((t, ('F', v, reg[b_[0]].get(0xa4 + b_[1]), reg[b_[0]].get(0xa0 + b_[1]))))
            else: until[c] = min(until.get(c, t), t)
        elif part == 0 and r in (8, 9, 10):
            c = 'SSG' + 'ABC'[r - 8]
            if v & 0x1f: ch.add(c); until[c] = W1
            else: until[c] = min(until.get(c, t), t)
        elif part == 1 and r == 0:
            for k in range(6):
                if v >> k & 1:
                    c = 'PCMA%d' % (k + 1)
                    if v & 0x80: until[c] = min(until.get(c, t), t)
                    else:
                        s_ = reg[1].get(0x18 + k, 0) << 8 | reg[1].get(0x10 + k, 0); e = reg[1].get(0x28 + k, 0) << 8 | reg[1].get(0x20 + k, 0)
                        ch.add(c); keys += 1; until[c] = t + int((e - s_ + 1) * 512 / 18518.5 * HZ); ev.append((t, ('A', s_, e)))
        elif part == 0 and r == 0x10:
            if v & 0x80:
                ch.add('PCMB'); keys += 1; ev.append((t, ('B', reg[0].get(0x12), reg[0].get(0x13))))
                pb = (t, (reg[0].get(0x15, 0) << 8 | reg[0].get(0x14, 0)) - (reg[0].get(0x13, 0) << 8 | reg[0].get(0x12, 0)) + 1, v & 0x10)
            else: until['PCMB'] = min(until.get('PCMB', t), t); pb = None
    end = max(until.values()) if until else t1
    going = end >= W1 - HZ
    tail = None   # a repeating ADPCM-B sample left on (0x10 with bit 4) after the last key-on: the hardware's loop
    if going and pb is None and until.get('PCMB') == W1 and all(u < W1 - HZ for c, u in until.items() if c != 'PCMB'):
        tail = ((lastb[0] - t1) / HZ, lastb[1] / HZ)
    return sorted(ch), (min(end, W1) - t1) / HZ, going, keys, ev, tail

def keyloop(ev, W1):
    """the shortest period P after which every key-on (what is keyed, not on which ADPCM-A channel) repeats, to 15 ms,
    over the window's second half, and the earliest start it holds from: for loops the slot sampling cannot see (a
    loop with a single wait in it, opcode D0 with count 0)"""
    import bisect
    if len(ev) < 6 or ev[-1][0] < (T0 + F + W1) // 2: return None
    idx = collections.defaultdict(list)
    for t, c in ev: idx[c].append(t)
    tol = HZ * 15 // 1000; t1 = T0 + F; last = ev[-1][0]
    def holds(P, a):
        for t, c in ev:
            if t < a or t + P > last: continue
            l = idx[c]; j = bisect.bisect_left(l, t + P - tol)
            if j >= len(l) or l[j] > t + P + tol: return False
        return True
    cands = sorted({last - t for t in idx[ev[-1][1]] if last - t > tol})
    mid = (t1 + last) // 2
    for P in cands:
        if last - P < mid - (last - mid) or not holds(P, mid): continue
        lo, hi = t1, mid
        while hi - lo > tol:
            m_ = (lo + hi) // 2
            if holds(P, m_): hi = m_
            else: lo = m_
        st = min(t for t, c in ev if t >= hi)
        return ((st - t1) / HZ, P / HZ)
    return None

def loops(js, ts):
    """(start s, length s, periods in passes per track, s per pass) from the slots' jumps, or None"""
    if not js or len(ts) < 2: return None
    spp = (ts[-1][0] - ts[0][0]) / max(ts[-1][1] - ts[0][1], 1) / HZ
    t1 = T0 + F; p0 = ts[0][1]
    by = collections.defaultdict(list)
    for t, p, sl, a, b in js: by[(sl, a, b)].append(p)
    per = {}; start = {}
    for (sl, a, b), ps in by.items():
        if len(ps) < 3: continue
        d = round((ps[-1] - ps[0]) / (len(ps) - 1))
        if d > per.get(sl, 0): per[sl] = d; start[sl] = ps[0] - d
    if not per: return None
    # the tracks' periods in passes are not whole (the tempo steps the sequencer on some passes only): the loop is the
    # longest, and every other must divide it (to 1 %), else the command is marked
    L = max(per.values()); ok = all(abs(L / d - round(L / d)) < .01 * L / d for d in per.values())
    st = max(start.values()) - p0
    return (max(st, 0) * spp, L * spp, per, spp, ok)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else 'build/audio/turf_catalog.tsv'
    os.makedirs(os.path.dirname(out), exist_ok=True); build()
    def one(c):
        secs = 300 if c['kind'] == 'song' else 30
        ys, rp, js, ts = run(c, secs)
        chans, length, going, nk, ev, tail = analyse(ys, secs)
        if going and c['kind'] != 'song':
            secs = 300; ys, rp, js, ts = run(c, secs); chans, length, going, nk, ev, tail = analyse(ys, secs)
        loop = loops(js, ts) if going else None
        how = 'slots' if loop else ''
        if going and not loop:
            k = keyloop(ev, T0 + F + secs * HZ)
            if k: loop = (k[0], k[1], {}, 0, True); how = 'key-ons'
            elif tail: loop = (tail[0], tail[1], {}, 0, True); how = 'ADPCM-B repeat'
        return dict(c, chans=chans, length=length, going=going, loop=loop, how=how, keys=nk, marks=sum(v != 0 for _, v in rp))
    from concurrent.futures import ThreadPoolExecutor
    with ThreadPoolExecutor(3) as ex: rows = list(ex.map(one, headers()))
    for r in rows:
        loop = r['loop']
        print(r['cmd'], r['kind'], ' '.join(r['chans']), '%.2fs' % r['length'],
              'loop %.3f+%.3f%s (%s)' % (loop[0], loop[1], '' if loop[4] else ' NOT NESTED %s' % loop[2], r['how']) if loop else ('GOING ' + r['how'] if r['going'] else ''))
    with open(out, 'w') as f:
        f.write('cmd\tkind\theader\ttempo\tgroup\tprio\tstops\ttracks\tchannels\tkeyons\tlength_s\tloop_start_s\tloop_len_s\tloop_from\treplies\n')
        for r in rows:
            f.write('\t'.join(map(str, [r['cmd'], r['kind'], '%05X' % r['hdr'], r['tempo'], r['group'], ','.join('%02X' % p for p in r['prio']),
                    ','.join(r['stops']), r['tracks'], ','.join(r['chans']), r['keys'], '%.3f' % r['length'] if not r['going'] or r['loop'] else 'going',
                    '%.3f' % r['loop'][0] if r['loop'] else '', '%.3f' % r['loop'][1] + ('' if r['loop'][4] else '!') if r['loop'] else '', r['how'], r['marks']])) + '\n')
    for r in rows:
        if r['loop']: r['loop'] = [r['loop'][0], r['loop'][1], {str(k): v for k, v in r['loop'][2].items()}, r['loop'][3], r['loop'][4]]
    json.dump(rows, open(out[:-4] + '.json', 'w'))
main()
