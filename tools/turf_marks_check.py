#!/usr/bin/env python3
"""tools/turf_marks_check.py CAPTURE_DIR...: the replies of src/audio/snd_proto.c's turfmast table (build/p1/
turf_replies.h, tools/turf_replies.py: each song run alone in the model of 200-m1) against what the 68000 read in a
MAME 0.264 capture with effects playing (its debug.log.xz, or tools/mame/probe_watch.lua KOF_REPLY=1's reply.log:
IOW/IOR of 0x320000 with the 68000 cycle).
For every read in the capture, the table's reply at that cycle (snd_proto.c's rules for 01, 03, modes, songs); the
reads that differ, and for each mark (0x80 and up) the frames between its first read in the capture and its first
read in the table's: the error the cartridge's marks have with effects (docs/TURF_SONIDO.md, paso 4, punto 7)."""
import re, subprocess, sys, bisect
F = 202752   # 68000 cycles a frame


def table():
    h = open('build/p1/turf_replies.h').read()
    d = {k: int(v) for k, v in re.findall(r'#define (TM_\w+) (\d+)', h)}
    first = [int(x) for x in re.search(r'tm_first\[\d+\] = \{([^}]*)\}', h).group(1).split(',')]
    ev = [(int(a), int(v, 16)) for a, v in re.findall(r'\{(\d+)u, 0x([0-9a-f]+)\}', h)]
    return d, first, ev


def main():
    d, first, ev = table()
    for cap in sys.argv[1:]:
        cmds, reads = [], []
        import os
        src = open(cap + '/reply.log') if os.path.exists(cap + '/reply.log') else \
            subprocess.Popen(['xz', '-dc', cap + '/debug.log.xz'], stdout=subprocess.PIPE, text=True, errors='replace').stdout
        for ln in src:
            m = re.match(r'IO(.) pc=(\S+) a=320000 d=(\S+) c=(\d+)', ln)
            if m: (cmds if m.group(1) == 'W' else reads).append((int(m.group(4)), int(m.group(3), 16), m.group(2)))
        # the table's replies, as snd_proto.c pushes them (from the cartridge's driver on: the first 03 after an 01)
        q = []; mode = 0; cart = False; sched = []   # sched: (cycle, value) in time order, as each push queue replaces the last
        for c, b, pc in cmds:
            if b == 0x01: sched.append((c + d['TM_SLOT'], 1, 'slot')); cart = True; continue
            if not cart: continue
            if b == 0x03: sched.append((c + d['TM_RESET'], 0, 'reset')); mode = 0; continue
            if b < 0x20:
                if b != 0x0F: mode = b
                if b == 0x02: sched.append((c + d['TM_STOP'], 0, 'stop'))
                if b in (0x04, 0x05): sched.append((c, None, 'cut'))
                continue
            if mode or first[b - 0x20] == first[b - 0x1f]: continue
            sched.append((c, None, 'cut'))
            for i in range(first[b - 0x20], first[b - 0x1f]): sched.append((c + ev[i][0], ev[i][1], 'song %02x' % b))
        # replay: a 'cut' drops the pending pushes (nq = 0)
        val = 0; pend = []; out = []
        si = 0; events = sorted([(c, i, v, k) for i, (c, v, k) in enumerate(sched)])
        # simpler: walk commands in order, keeping the pending list
        pend = []; ri = 0; cur = 0; marks_t = []; diffs = []
        cuts = [(c, i) for i, (c, v, k) in enumerate(sched) if v is None]
        # build the effective (cycle, value) list: a push is lost if a cut comes (by command time) before it fires
        cmd_time = {}
        eff = []
        order = sorted(range(len(sched)), key=lambda i: i)   # (pushes come with their command, in command order)
        last_cut = None; groups = []
        for i, (c, v, k) in enumerate(sched):
            if v is None: groups.append([c, []]); continue
            if k in ('slot', 'reset', 'stop'): groups.append([c, [(c, v, k)]]); continue
            groups[-1][1].append((c, v, k))
        for gi, (c0, pushes) in enumerate(groups):
            nxt = groups[gi + 1][0] if gi + 1 < len(groups) else 1 << 62
            eff += [(c, v, k) for c, v, k in pushes if c < nxt]
        eff.sort()
        ts = [c for c, v, k in eff]
        def tab_at(c):
            j = bisect.bisect_right(ts, c) - 1
            return eff[j][1] if j >= 0 else 0
        game = [(c, v, pc) for c, v, pc in reads if not pc.startswith('C1')]
        bad = [(c, v, tab_at(c)) for c, v, pc in game if tab_at(c) != v]
        # marks: first read of each mark value occurrence, in the capture and from the table
        def firsts(seq):
            o = []; prev = None
            for c, v in seq:
                if v != prev and v >= 0x80: o.append((c, v))
                prev = v
            return o
        mc = firsts([(c, v) for c, v, pc in game]); mt = firsts([(c, tab_at(c)) for c, v, pc in game])
        errs = []
        for (c1, v1), (c2, v2) in zip(mc, mt):
            errs.append(((c1 - c2) / F, v1, v2, c1 // F))
        print(f'{cap}: {len(cmds)} commands, {len(game)} reads by the game, {len(bad)} differ from the table;'
              f' marks {len(mc)} in the capture, {len(mt)} from the table')
        for e in errs: print('   mark %02x (table %02x) at frame %d: %+.2f frames' % (e[1], e[2], e[3], e[0]))
        if errs: print('   largest |error| %.2f frames' % max(abs(e[0]) for e in errs))


if __name__ == '__main__':
    main()
