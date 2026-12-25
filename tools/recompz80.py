#!/usr/bin/env python3
"""Static Z80 -> C recompiler for the 242-m1 sound driver (docs/AUDIO.md).

Same method as tools/recomp68k.py: every instruction of the code map is
translated mechanically to C with one label per instruction. The body of
each instruction is MAME 0.264's own opcode function (src/z80/z80_core.h,
mechanical port of z80.cpp), called directly: the decode and the opcode
dispatch disappear, the per-access cycle accounting, R, Q, WZ and the flags
stay exactly as in MAME. Between instructions the code does what MAME's
execute_run loop does: stop when the cycle budget is spent, take NMI / IRQ
(check_interrupts), the HALT loop. Direct branches go straight to their
label; returns, JP (HL) and the like go through a switch on PC. A PC that was
not translated calls z80_fault() (or, where the includer can fetch any
address (Z80_RAM_FETCH), runs through MAME's own EXEC(op, rop()) and is
counted in z80_untranslated): nothing is guessed.

Code map: recursive descent from the reset, IRQ (0x38) and NMI (0x66)
entries, plus every PC seen in MAME traces (tools/mame/trace_z80.lua), which
supplies the targets of the indirect jumps. Only the fixed ROM 0x0000-0x7fff.

    recompz80.py ROM OUT.c [--name NAME] [TRACE.log ...]

NAME (default z80) names the function NAME_exec and its tables, so the
BIOS sound ROM (sm1, 0x0000-0x7fff until the slot switch) and the cart's
m1 can be built side by side (z80b for sm1). Only the first 32 KB of ROM
are mapped. Code the driver writes to RAM runs through z80_run_ram
(src/z80/z80_rt.h).
"""
import re, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from z80 import decode


# The driver's idle loop (242-m1 0x012B-0x0144, MAME disassembly):
#   012B ld a,($FDCA) / inc a / ld ($FDCA),a      counter FDCA += 1
#   0132 ld a,($FDDC) / ld b,a / ld a,($FDDB) / cp b / jr nz,$0155
#   013C ld a,($FD67) / ld b,a / ld a,($FD66) / cp b / jr z,$012B
# While FDDB == FDDC and FD66 == FD67 it only increments FDCA (the IRQ and
# NMI handlers change those bytes). Skipped exactly by Z80_IDLE_SKIP
# (src/z80/z80_rt.h) when the ROM holds exactly these bytes.
IDLE = [dict(head=0x012B, back=0x0144, counter=0xFDCA, eq=[(0xFDDB, 0xFDDC), (0xFD66, 0xFD67)],
             code=bytes.fromhex('3ACAFD3C32CAFD3ADCFD473ADBFDB820193A67FD473A66FDB828E5')),
# Pulstar's driver (089-m1 0x0148-0x0151, MAME disassembly):
#   0148 ei / ld a,($FE47) / ld b,a / ld a,($FE46) / cp b / jr z,$0148
# The NMI handler writes FE47 (the command ring's write index, at 0x0091) and
# the command loop FE46 (0x0158, 0x01E3): while they are equal a lap changes nothing but the
# cycle and R (A, B and F come out the same, IFF1 = IFF2 = 1). No counter
# (counter=None: Z80_IDLE_SKIP(-1, ...) writes no RAM).
        dict(head=0x0148, back=0x0151, counter=None, eq=[(0xFE46, 0xFE47)],
             code=bytes.fromhex('FB3A47FE473A46FEB828F5'))]


def cnt(d):
    return '-1' if d['counter'] is None else f'0x{d["counter"]:04X}'


def trace_pcs(path):
    pcs = set()
    for l in open(path):
        if len(l) > 5 and l[4] == ':':
            pcs.add(int(l[:4], 16))
    return pcs


def build_map(rom, seeds):
    rd = lambda a: rom[a & 0xffff] if a < 0x8000 else None
    insns = {}
    todo = sorted(seeds)
    while todo:
        a = todo.pop()
        if a in insns or a >= 0x8000:
            continue
        ins = decode(lambda x: rom[x & 0x7fff], a)
        if a + ins.size > 0x8000:
            continue
        insns[a] = ins
        nxt = [t for t in ins.targets]
        if ins.fall:
            nxt.append(a + ins.size)
        todo.extend(t for t in nxt if t not in insns)
    return insns


# Instructions after which the interrupt condition of Z80_END can change
# (EI, DI, HALT) or that set a flag the interrupt entry reads (LD A,I,
# LD A,R): a fast run stops after them.
SPECIAL = re.compile(r'\b(op|dd|fd)_(fb|f3|76)\(|\bed_(57|5f)\(')
# I/O accesses end a fast run too: a YM2610 write that starts a timer
# expiring before the end of the budget takes the rest of the budget away,
# and so do the synchronize() calls of the NMI path (the soundlatch read
# that clears its pending flag, the NMI enable writes: snd_cpu.c, as MAME's
# synchronize() aborts the timeslice); the budget is only tested between
# runs. The run after it is chained as usual.
OUTOP = re.compile(r'\b(op_d3|op_db)\(|\bed_(40|48|50|58|60|68|70|78|a2|aa|b2|ba|41|49|51|59|61|69|71|79|a3|ab|b3|bb)\(')
# Upper bound of the cycles of one instruction (DD CB d op: 23).
MAXCYC = 32


def max_cycles(rom_path, addrs):
    """the most cycles each instruction can take, measured with MAME's own
    Z80 code over every input that decides a branch inside an instruction
    (tools/z80bench/z80_maxcyc.c)"""
    import subprocess, tempfile
    root = Path(__file__).resolve().parent.parent
    with tempfile.TemporaryDirectory() as td:
        exe = Path(td) / 'z80_maxcyc'
        subprocess.run(['gcc', '-O2', '-std=gnu11', '-w', '-I', str(root / 'src/z80'),
                        str(root / 'tools/z80bench/z80_maxcyc.c'), '-o', str(exe)], check=True)
        r = subprocess.run([str(exe), str(rom_path)], input=''.join(f'{a:04X}\n' for a in addrs),
                           capture_output=True, text=True, check=True)
    cyc = {int(a, 16): int(c) for a, c in (l.split() for l in r.stdout.splitlines())}
    assert set(cyc) == set(addrs) and all(0 < c <= MAXCYC for c in cyc.values())
    return cyc
QREAD = re.compile(r'\b(op|dd|fd)_(37|3f)\(')
RSET = re.compile(r'\bed_(4f|5f)\(')
RETI = re.compile(r'\bed_(45|4d|55|5d|65|6d|75|7d)\(')


import os
EXACT = os.environ.get('RECOMPZ80_EXACT', 'kinds')	# 'kinds' or 'labels'


def emit(insns, out, rom, name='z80', cyc=None):
    """One label per instruction (L_xxxx: the exact per-instruction path of
    execute_run) plus, for each straight-line run of 2+ instructions, a fast
    copy (F_xxxx) without the checks between its instructions. A fast run is
    entered only when the budget is above the most cycles the instructions
    before its last one can take (cyc, from max_cycles; MAXCYC each without
    it), so no instruction inside it can end the budget; the
    interrupt lines only change between z80_exec() calls and no instruction
    inside it changes IFF1, HALT or the EI shadow, so the interrupt test that
    was false before it stays false; after_ei / after_ldair are only read by
    that test and by the interrupt entry. The last instruction ends with the
    usual Z80_END. Z80_FAST_OK(n) is 0 in the trace bench, which compares
    every instruction and delivers interrupts from Z80_POLL."""
    addrs = sorted(insns)
    idle = {}
    for d in IDLE:
        if rom[d['head']:d['head'] + len(d['code'])] == d['code'] and d['head'] in insns and d['back'] in insns:
            idle[d['head']] = d; idle[d['back']] = d
    special = {a for a in addrs if SPECIAL.search(insns[a].body)}
    outs = {a for a in addrs if OUTOP.search(insns[a].body)}
    heads = {0x0000, 0x0038, 0x0066}
    for a in addrs:
        ins = insns[a]
        heads.update(t for t in ins.targets)
        if ins.pcw or a in special or a in outs:
            heads.add(a + ins.size)
    heads &= set(insns)
    runs = {}
    for h in sorted(heads):
        seg = [h]
        while True:
            c = seg[-1]; ins = insns[c]
            if ins.pcw or c in special or c in outs or len(seg) >= 32:
                break
            n = c + ins.size
            if n not in insns or n in heads:
                break
            seg.append(n)
        ins = insns[seg[-1]]
        if len(seg) >= 2 or (ins.pcw and seg[-1] not in special and not RETI.search(ins.body)):
            runs[h] = seg	# one branch alone: a fast copy so runs chain through it
    # exact path: one label per instruction (EXACT=labels), or one case per
    # instruction kind (m1 fetches + body), selected by z80_kind[PC] (default:
    # the same statements as the labels with the PC read at run time instead
    # of written in, so 261 cases instead of 4089 labels)
    kinds = EXACT == 'kinds'
    if kinds:
        L = lambda a: 'z_exact'
        F = lambda a: f'F_{a:04X}' if a in runs else 'z_exact'
    else:
        L = lambda a: f'L_{a:04X}'
        F = lambda a: f'F_{a:04X}' if a in runs else f'L_{a:04X}'

    def pre(a):
        return ['\tZ80_IDLE_MARK();'] if a in idle and idle[a]['head'] == a else []

    def body(a, fast=False):
        ins = insns[a]
        if fast:	# PC is known: rop() with PC++ as a store of the next PC
            rops = [f'Z80_ROPK(0x{a + k + 1:04X});' for k in range(ins.m1)]
        else:
            rops = ['rop();'] * ins.m1
        return [f'\tZ80_HOOK(0x{a:04X});', '\t' + ('Z80_OUT_START(); ' if a in outs else '') + ' '.join(rops) + ' ' + ins.body]

    def fast_body(seg):
        """the instructions of a fast run, with rop() split into its
        effects and the dead ones left out (backward liveness over the
        run): Q is read only by SCF/CCF and m_qtemp only by the copy to Q
        in rop(), the bodies only write m_qtemp (set_f); both are live at
        the end of the run. R is read only by LD A,R and written by LD R,A,
        so its increments are added up and written before those and before
        the last instruction."""
        ev = []	# ('rop', next_pc) / ('body', addr)
        for a in seg:
            ev += [('rop', a + k + 1) for k in range(insns[a].m1)] + [('body', a)]
        liveq = livet = True
        need = [None] * len(ev)
        for i in range(len(ev) - 1, -1, -1):
            kind, x = ev[i]
            if kind == 'body':
                if QREAD.search(insns[x].body):
                    liveq = True
                continue
            st = livet; livet = False	# m_qtemp = YF | XF
            cq = liveq; liveq = False	# Q = m_qtemp
            if cq:
                livet = True
            need[i] = (cq, st)
        o = []; pend = 0; line = []
        for i, (kind, x) in enumerate(ev):
            if kind == 'rop':
                if x - 1 == seg[-1]:	# first opcode byte of the last instruction
                    if pend: line.append(f'm_r += {pend};'); pend = 0
                cq, st = need[i]
                line.append(f'Z80_ROPF(0x{x:04X});')
                if cq: line.append('Q = m_qtemp;')
                if st: line.append('m_qtemp = YF | XF;')
                if x - 1 >= seg[-1]: line.append('m_r++;')
                else: pend += 1
            else:
                if RSET.search(insns[x].body) and pend:
                    line.insert(0, f'm_r += {pend};'); pend = 0
                if x in outs:	# before its fetches: the cycle the instruction starts
                    line.insert(0, 'Z80_OUT_START();')
                o += pre(x) + [f'\tZ80_HOOK(0x{x:04X});', '\t' + ' '.join(line) + ' ' + insns[x].body]
                line = []
        assert pend == 0
        return o

    def post(a, fall_label):
        """after Z80_END: where to go (fall_label: label of the next
        instruction when it does not follow in the code, or None)"""
        ins = insns[a]; o = []
        nxt = a + ins.size
        if not ins.pcw:
            if fall_label:
                o.append(f'\tgoto {fall_label};' if nxt in insns else '\tgoto z_dispatch;')
            return o
        if a in idle and idle[a]['back'] == a:
            d = idle[a]
            cond = ' && '.join(f'z80_read(0x{x:04X}) == z80_read(0x{y:04X})' for x, y in d['eq'])
            o.append(f'\tif (PC == 0x{d["head"]:04X}) {{ Z80_IDLE_SKIP({cnt(d)}, {cond}); goto {F(d["head"])}; }}')
        cands = [t for t in ins.targets if t in insns]
        if ins.fall and nxt in insns:
            cands.append(nxt)
        for t in dict.fromkeys(cands):
            o.append(f'\tif (PC == 0x{t:04X}) goto {F(t)};')
        o.append('\tgoto z_dispatch;')
        return o

    o = ['/* Generated by tools/recompz80.py from the user\'s 242-m1 ROM:',
         ' * ROM-derived, never in git. */',
         '#include Z80_SYS_H',
         '#ifndef Z80_FAST_OK',
         '#define Z80_FAST_OK(n) (m_icount > (n))',
         '#endif',
         '',
         f'static const u16 {name}_kind[0x{addrs[-1] + 1:04X}];' if kinds else '',
         f'const int {name}_recomp_insns = {len(addrs)};',
         f'void {name}_exec(void)',
         '{',
         '\tZ80_IDLE_ENTRY();\t/* z80_rt.h: forget the idle mark, unless the includer counts cycles across calls */',
         '\tZ80_POLL();',
         # the last call ended right after EI / LD A,I / LD A,R: the
         # interrupt test is false only through their shadow, so the next
         # instruction runs exact, as after them inside a call
         '\tif (m_after_ei | m_after_ldair) {' if kinds else '',
         '\t\tcheck_interrupts();' if kinds else '',
         '\t\tm_after_ei = false; m_after_ldair = false;' if kinds else '',
         '\t\tif (!m_halt) goto z_exact;' if kinds else '',
         '\t}' if kinds else '',
         'z_slow:',
         '\tcheck_interrupts();',
         '\tm_after_ei = false;',
         '\tm_after_ldair = false;',
         '\tif (m_halt) {',
         '\t\tZ80_HOOK(PC);',
         '\t\trop();',
         '\t\tPC--;',
         '\t\tif (m_icount <= 0) return;',
         '\t\tZ80_POLL();',
         '\t\tgoto z_slow;',
         '\t}',
         'z_dispatch:',
         '\tif (Z80_INTERP_ALL) goto z_exact;' if kinds else '',
         '\tswitch (PC) {']
    if kinds:
        for a in addrs:
            if a in runs:
                o.append(f'\tcase 0x{a:04X}: goto {F(a)};')
        o += ['\tdefault: goto z_exact;', '\t}']
        kid = {}
        for a in addrs:
            kid.setdefault((insns[a].m1, insns[a].body), len(kid) + 1)
        heads_i = sorted({d['head'] for d in idle.values()})
        backs_i = sorted({d['back'] for d in idle.values()})
        o += ['z_exact: {', '\tu16 a_ = PC;',
              '\tif (Z80_RAM_PC(a_)) { z80_run_ram(); Z80_END(); goto z_exact; }',
              f'\tif (a_ > 0x{addrs[-1]:04X} || !{name}_kind[a_]) {{',
              '\t\tif (Z80_INTERP_ROM) { z80_untranslated++; z80_run_ram(); Z80_END(); goto z_exact; }',
              '\t\tz80_fault(a_); return;', '\t}']
        o += [f'\tif (a_ == 0x{h:04X}) Z80_IDLE_MARK();' for h in heads_i]
        o += ['\tZ80_HOOK(a_);', f'\tswitch ({name}_kind[a_]) {{']
        for (m1, b), k in kid.items():
            o.append(f'\tcase {k}: ' + ('Z80_OUT_START(); ' if OUTOP.search(b) else '') + ' '.join(['rop();'] * m1) + ' ' + b + ' break;')
        o += ['\t}', '\tZ80_END();']
        # after EI, DI, HALT, LD A,I / LD A,R the next instruction runs
        # exact too (the label path falls through to its label): the
        # interrupt test was false only through the EI shadow or the flags
        # they set, so a fast run must not start there
        sk = sorted({kid[(insns[a].m1, insns[a].body)] for a in special})
        if sk:
            o.append('\tif (' + ' || '.join(f'{name}_kind[a_] == {k}' for k in sk) + ') goto z_exact;')
        for bk in backs_i:
            d = idle[bk]
            cond = ' && '.join(f'z80_read(0x{x:04X}) == z80_read(0x{y:04X})' for x, y in d['eq'])
            o.append(f'\tif (a_ == 0x{bk:04X} && PC == 0x{d["head"]:04X}) {{ Z80_IDLE_SKIP({cnt(d)}, {cond}); goto {F(d["head"])}; }}')
        o += ['\tgoto z_dispatch;', '\t}']
    else:
        for a in addrs:
            o.append(f'\tcase 0x{a:04X}: goto {F(a)};')
        o += ['\tdefault: if (Z80_RAM_PC(PC) || Z80_INTERP_ROM) { if (!Z80_RAM_PC(PC)) z80_untranslated++; z80_run_ram(); Z80_END(); goto z_dispatch; }',
              '\t\tz80_fault(PC); return;', '\t}']
    # exact path, one instruction at a time
    for i, a in enumerate(addrs if not kinds else []):
        ins = insns[a]
        o.append(f'{L(a)}:')
        o += pre(a) + body(a)
        o.append('\tZ80_END();')
        nxt = a + ins.size
        follows = i + 1 < len(addrs) and addrs[i + 1] == nxt
        o += post(a, None if follows else F(nxt))
    # fast runs
    for h, seg in runs.items():
        o.append(f'{F(h)}:')
        o.append(f'\tif (!Z80_FAST_OK({sum(cyc[a] if cyc else MAXCYC for a in seg[:-1])})) goto {L(h)};')
        o += fast_body(seg)
        last = seg[-1]
        li = insns[last]
        if li.pcw and last not in special and not RETI.search(li.body) and last not in idle:
            # chain to the next run while the budget is positive: the
            # interrupt test stays false and after_ei / after_ldair stay
            # clear, so Z80_END would only have tested the budget
            cands = [t for t in li.targets if t in insns]
            if li.fall and last + li.size in insns:
                cands.append(last + li.size)
            o.append('\tif (Z80_FAST_OK(0)) {')
            for t in dict.fromkeys(cands):
                o.append(f'\t\tif (PC == 0x{t:04X}) goto {F(t)};')
            o.append('\t}')
        elif not li.pcw and last not in special and last + li.size in insns:
            o.append(f'\tif (Z80_FAST_OK(0)) goto {F(last + li.size)};')
        o.append('\tZ80_END();')
        o += post(last, F(last + insns[last].size))
    o.append('}')
    if kinds:
        kt = [0] * (addrs[-1] + 1)
        for a in addrs:
            kt[a] = kid[(insns[a].m1, insns[a].body)]
        o += [f'static const u16 {name}_kind[0x{addrs[-1] + 1:04X}] = {{']
        o += ['\t' + ','.join(str(b) for b in kt[i:i + 32]) + ',' for i in range(0, len(kt), 32)]
        o += ['};']
    # the fixed ROM as a constant array: with Z80_CODE_CONST the fetches of
    # a fast run (known PC) fold to constants
    o += ['#ifdef Z80_CODE_CONST', f'static const u8 {name}_code[0x8000] = {{']
    o += ['\t' + ','.join(str(b) for b in rom[i:i + 32]) + ',' for i in range(0, 0x8000, 32)]
    o += ['};', '#endif']
    Path(out).write_text('\n'.join(o) + '\n')
    return len(runs), sum(len(r) for r in runs.values())


def main():
    args = sys.argv[1:]
    name = 'z80'
    if '--name' in args:	# names of the function and tables (two ROMs in one file set)
        i = args.index('--name'); name = args[i + 1]; del args[i:i + 2]
    rom = Path(args[0]).read_bytes()[:0x8000]
    out = args[1]
    seeds = {0x0000, 0x0038, 0x0066}
    traced = set()
    for t in args[2:]:
        traced |= trace_pcs(t)
    outside = sorted(p for p in traced if p >= 0x8000)
    insns = build_map(rom, seeds | {p for p in traced if p < 0x8000})
    missing = sorted(p for p in traced if p < 0x8000 and p not in insns)
    nruns, nrun = emit(insns, out, rom, name, max_cycles(args[0], sorted(insns)))
    print(f'{out}: {name}_exec, {len(insns)} instructions, {nruns} fast runs ({nrun} instructions) '
          f'({sum(i.size for i in insns.values())} bytes); traced PCs {len(traced)}, '
          f'outside 0x0000-0x7fff {len(outside)}, traced but not decoded {len(missing)}')


if __name__ == '__main__':
    main()
