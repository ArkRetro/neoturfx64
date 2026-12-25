#!/usr/bin/env python3
"""68000 -> native C (docs/PLAN_NATIVO.md, N1; runtime: tools/recomp/native_rt.h).

Every 68000 subroutine the traces reach (tools/native_funcs.py) becomes a C function nf_XXXXXX(void); JSR / BSR
are C calls, RTS a C return. Instruction semantics are tools/recomp68k.py's (class Gen), with these changes:
  - time: the fixed cycles of a basic block in one subtraction at its start; check points with their span (the
    most cycles the code can take until the next check point) hand over to the exact interpreter run when the
    next interrupt poll can fall before it (native_rt.h);
  - memory: work RAM directly, the rest through the bus with the instruction's start cycle and access index;
  - no dispatch by PC, no chunks: code outside the functions and code not translated runs in the interpreter.

python3 tools/native68k.py --trace build/cap/tr_play/pcs.jsonl ... --out build/native/kof98_native.c
Output is ROM-derived: never in git."""
import argparse, os, re, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import importlib.util, recomp68k as rc
from recomp68k import Gen, closure
from m68k_cycles import cycles
from native_funcs import load, vectors, recover

# the most a data-dependent part can add (tools/recomp/m68k_rt.h, Gen.insn): an upper bound only moves the
# switch to the exact run earlier, never changes a result
EXTRA_MAX = {'scc': 2, 'mulu': 32, 'muls': 32, 'divu': 136, 'divs': 156, 'bitreg': 2, 'shift': 126}
ACC = {'mr8': 1, 'mr16': 1, 'mr32': 2, 'mw8': 1, 'mw16': 1, 'mw32': 2,
       'push16': 1, 'push32': 2, 'pop16': 1, 'pop32': 2, 'mrp8': 0, 'mrp16': 0, 'mrp32': 0}
ACC_RE = re.compile(r'\b(mrp8|mrp16|mrp32|mr8|mr16|mr32|mw8|mw16|mw32|push16|push32|pop16|pop32)\(')


class MicroOffsets:
    """The MAME 0.264 microcode's data-access offsets (tools/m68k_mame_irq.py output, the same data as irqpoints.c),
    as nhw.c access_offset / seen_offset and neo_hw.c neo_mc_access_offset: for data access k of an instruction,
    its offset from the instruction start and the last bus-access end at or before it, when every path of the
    opcode's handler agrees; known when the code is generated, so the native code hands them to the glue
    (nat_nhw.c) as constants in place of nhw_access_at."""
    def __init__(self, path):
        spec = importlib.util.spec_from_file_location('m68k_irqpoints', path)
        m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
        self.handler = [0] * 0x10000
        for v, mk, hs in m.DECODE:                      # MAME init_decode_table, as nhw.c
            c = 0
            while True:
                if not self.handler[v | c]: self.handler[v | c] = hs
                c = ((c | mk) + 1) & ~mk & 0xffff
                if not c: break
        self.paths = [[(ch, acc) for t, L, wr, ch, acc in ps if t <= 200] if ps else [] for _, ps in m.HANDLERS]

    def code(self, op, k):
        """16 bits: offset + 1 | (seen + 1) << 8, 0 when either is not known (the glue then asks nhw_access_at)"""
        ps = self.paths[self.handler[op]]
        off = -1
        for ch, acc in ps:
            if len(acc) <= k: continue
            if off >= 0 and acc[k] != off: return 0
            off = acc[k]
        if off < 0: return 0
        off &= 0x7fff
        seen = -1
        for ch, acc in ps:
            if not acc: continue
            s = 0
            for e in ch:
                if e <= off: s = e
            if seen >= 0 and s != seen: return 0
            seen = s
        if seen < 0 or off > 254 or seen > 254: return 0
        return (off + 1) | (seen + 1) << 8


MC = None          # MicroOffsets, set by main
GAME = 'kof98'     # tools/game.py, set by main
OP = 0             # the opcode of the instruction being rewritten


def acc_const(k, n):
    c = 0
    for j in range(n): c |= MC.code(OP, k + j) << (16 * j)
    return f'0x{c:x}u'


def rewrite_access(lines, pc=None):
    """mr16(a) -> nat_r16(a, il_, PC_ | k << 24, ACC), k = data accesses of the instruction before this one (in
    the order Gen emits them, which is the 68000's), ACC its microcode offsets (MicroOffsets.code, one 16-bit
    half per access)."""
    k = 0; out = []
    a5t = {}       # the temporaries holding A5 plus a displacement (the address of an access below)
    for ln in lines:
        m5 = A5_TMP_RE.fullmatch(ln.strip())
        if m5: a5t[m5.group(1)] = int(m5.group(2))
        res = []; pos = 0
        for m in ACC_RE.finditer(ln):
            if m.start() < pos: continue
            name = m.group(1)
            depth = 1; j = m.end()
            while depth:
                c = ln[j]
                if c == '(': depth += 1
                elif c == ')': depth -= 1
                j += 1
            args = ln[m.end():j - 1]
            inner = rewrite_access([args], pc)[0] if ACC_RE.search(args) else args
            sep = ', ' if args.strip() else ''
            res.append(ln[pos:m.start()])
            st = 'LP_, AP_, ' if name[0] == 'p' else 'LP_, '
            fn = name[1:] if name[0] == 'm' else name
            if name.startswith('mrp'):
                # a program-space read (NGen.ninsn: a PC-relative operand): MAME 0.264 reads it through m_opcodes, so it
                # is no data access of the microcode tables (tools/m68k_mame_irq.py: m_program only); the data accesses
                # after it keep their numbers
                rf = 'r' + name[3:] + ('_rom' if (name[3:], pc) in ROM_SITES else '')
                res.append(f'nat_{rf}({st}{inner}{sep}il_, PC_ | {k}u << 24, 0x0u)')
                pos = j; continue
            # an access at A5 plus a constant: the a5 form (native_rt.h nat_r16_a5 ...), A5 and the displacement apart
            if name[0] == 'm' and A5_FAST:
                a0 = split_top(inner)[0]
                ma = A5_ADDR_RE.fullmatch(a0.strip())
                d = int(ma.group(1)) if ma else a5t.get(a0.strip())
                if d is not None:
                    fn += '_a5'; inner = f'R.a[5], {d}' + inner[len(a0):]
            if fn in ('r8', 'r16', 'r32') and (fn[1:], pc) in ROM_SITES: fn += '_rom'
            res.append(f'nat_{fn}({st}{inner}{sep}il_, PC_ | {k}u << 24, {acc_const(k, ACC[name])})')
            k += ACC[name]; pos = j
        res.append(ln[pos:]); out.append(''.join(res))
    return out


# accesses at A5 plus a displacement: kof98 keeps A5 at 0x108000 (lea $108000,a5 at 0x009c1a, 0x00a3f0, 0x00a47e ...;
# A5 at 0x108000 in every game function the captures enter), so with A5 there the address is
# a constant in work RAM and the access one load or store off the RAM's base (native_rt.h nat_r16_a5 ...); any other
# A5 takes the general path, so this only changes the time
A5_FAST = True
# reads at the instructions whose reads go to the P ROM (--rom-sites: tools/rom_sites.sh, from a capture's bus statistics;
# "SIZE PC" lines, hex PC): the P ROM path inline (native_rt.h nat_r16_rom ...); any other address the general access, so
# which sites take it only changes the time
ROM_SITES = set()
# code placement only (the generated code does the same with or without either): NATIVE_BLKCNT=1 puts NAT_BLK(pc)
# at each block's start (native_rt.h NAT_BLKCNT counts them on the host, tools/check_native.sh NATIVE_BLKCNT);
# NATIVE_BLKCOLD=FILE ("pc count" lines, the counts of those runs) marks the blocks that never ran, in functions
# that did, cold labels (the C compiler puts them out of the hot path)
BLK_CNT = os.environ.get('NATIVE_BLKCNT') == '1'
# NATIVE_NOTIME=1 (docs/P1_SIN_MAQUINA.md, P1): code without time. No cycle count (g_left), no check points and no
# exact runs, no access times (il_ 0); a wait loop on work RAM (the idle skip's two-instruction loops) calls
# nat_p1_wait(pc) on each pass that would wait (the runtime's VBlank: the IRQ1 handler as a direct call), and the
# delay loop runs out in one step. The runtime: src/native/p1hw.c (NAT_NOTIME)
NOTIME = os.environ.get('NATIVE_NOTIME') == '1'
BLK_COLD = None
if os.environ.get('NATIVE_BLKCOLD'):
    BLK_COLD = {}
    for ln in open(os.environ['NATIVE_BLKCOLD']):
        q = ln.split()
        if len(q) == 2: BLK_COLD[int(q[0], 16)] = BLK_COLD.get(int(q[0], 16), 0) + int(q[1])
A5_ADDR_RE = re.compile(r'\(R\.a\[5\] \+ (-?\d+)u\)')
A5_TMP_RE = re.compile(r'uint32_t (t\d+) = \(R\.a\[5\] \+ (-?\d+)u\);')


def split_top(s):
    """s split at its top-level commas"""
    out, depth, cur = [], 0, ''
    for c in s:
        if c in '([': depth += 1
        elif c in ')]': depth -= 1
        if c == ',' and depth == 0: out.append(cur); cur = ''
        else: cur += c
    out.append(cur)
    return out


def max_cost(i):
    base, extra = cycles(i)
    if extra is None: return base, None
    if extra[0] == 'bcc': return base, ('bcc', extra[1], extra[2])
    if extra[0] == 'dbcc': return base, ('dbcc', 10, 14)
    return base + EXTRA_MAX[extra[0]], None


X_, N_, Z_, V_, C_ = 16, 8, 4, 2, 1
ALLF = 31
CC_USE = {0: 0, 1: 0, 2: C_ | Z_, 3: C_ | Z_, 4: C_, 5: C_, 6: Z_, 7: Z_, 8: V_, 9: V_, 10: N_, 11: N_,
          12: N_ | V_, 13: N_ | V_, 14: N_ | V_ | Z_, 15: N_ | V_ | Z_}
NZVC = N_ | Z_ | V_ | C_
LOGIC = {'move', 'moveq', 'tst', 'clr', 'and', 'or', 'eor', 'andi', 'ori', 'eori', 'not', 'ext', 'swap',
         'cmp', 'cmpi', 'cmpa', 'cmpm', 'rol', 'ror', 'mulu', 'muls'}
ARITH = {'add', 'sub', 'addi', 'subi', 'addq', 'subq', 'neg'}
SHIFT = {'asl', 'asr', 'lsl', 'lsr'}
BIT = {'btst', 'bchg', 'bclr', 'bset'}


def flags_of(i):
    """(use, kill, eliminable): the flags an instruction reads, the ones it always overwrites, and whether its
    flag work can be left out when none of them is read afterwards."""
    op, ops = i.op, i.ops
    sr_dst = any(o[0] in ('sr', 'ccr') for o in ops)
    if sr_dst or (op == 'move' and ops and ops[0][0] == 'sr'): return ALLF, 0, False
    if i.flow in ('cond',) or i.flow == 'dbcc': return CC_USE[i.cc], 0, False
    if op.startswith('s') and i.cc is not None and i.flow not in ('cond', 'dbcc') and op not in ('swap', 'sub', 'subi', 'subq', 'subx', 'suba', 'sbcd'):
        return CC_USE[i.cc], 0, False
    if op in ('addx', 'subx', 'negx', 'abcd', 'sbcd', 'nbcd'): return X_ | Z_, 0, False
    if op in ('roxl', 'roxr'): return X_, 0, False
    if op == 'trapv': return V_, 0, False
    if op in ('movea', 'adda', 'suba', 'lea', 'pea', 'exg', 'movem', 'link', 'unlk', 'nop', 'movep'): return 0, 0, False
    if op in ('addq', 'subq') and ops[1][0] == 'a': return 0, 0, False
    if op in LOGIC: return 0, NZVC, op not in ('mulu', 'muls') or True
    if op in ARITH: return 0, ALLF, True
    if op in SHIFT: return 0, (ALLF if ops[0][0] == 'imm' else NZVC) if len(ops) > 1 else ALLF, True
    if op in BIT: return 0, Z_, True
    return ALLF, 0, False


DEAD_SUBS = [('f_logic(', 'nf_logic('), ('f_add(', 'nf_add('), ('f_sub(', 'nf_sub('), ('f_cmp(', 'nf_cmp('),
             ('f_neg(', 'nf_neg('), ('f_asl(', 'nf_lsl('), ('f_lsl(', 'nf_lsl('), ('f_asr(', 'nf_asr('),
             ('f_lsr(', 'nf_lsr('), ('f_rol(', 'nf_rol('), ('f_ror(', 'nf_ror(')]


def dead_flags(lines):
    out = []
    for ln in lines:
        if ln.startswith('R.n = 0; R.z = 1; R.v = 0; R.c = 0;') or re.match(r'R\.z = \(.*\) == 0;$', ln): continue
        for a, b in DEAD_SUBS: ln = re.sub(r'\b' + re.escape(a), b, ln)
        out.append(ln)
    return out


PART_SUBS = {'f_logic': 'nfl_logic', 'f_add': 'nfl_add', 'f_sub': 'nfl_sub', 'f_cmp': 'nfl_cmp', 'f_neg': 'nfl_neg',
             'f_lsl': 'nfl_lsl', 'f_lsr': 'nfl_lsr', 'f_asr': 'nfl_asr'}
PART_RE = re.compile(r'\b(f_logic|f_add|f_sub|f_cmp|f_neg|f_lsl|f_lsr|f_asr)\(')
# the shifts inline only with an immediate count (1-8, recomp68k.py: the literal); a count in a register stays out of line
PART_CONST = {'f_lsl', 'f_lsr', 'f_asr'}
FLAG_BIT = {'x': X_, 'n': N_, 'z': Z_, 'v': V_, 'c': C_}
SIMPLE_FLAG = re.compile(r'R\.([nzvc]) = ([^;]*);$')


def part_flags(lines, live):
    """Only the flags in live (read before the next write of each): the helpers' inline forms with the live set,
    and plain flag assignments without side effects left out when their flag is not live."""
    out = []
    for ln in lines:
        res = []; pos = 0
        for m in PART_RE.finditer(ln):
            if m.start() < pos: continue
            depth = 1; j = m.end()
            while depth:
                c = ln[j]
                if c == '(': depth += 1
                elif c == ')': depth -= 1
                j += 1
            inner = part_flags([ln[m.end():j - 1]], live)[0]
            if m.group(1) in PART_CONST and not re.fullmatch(r'[1-8]u?', split_top(inner)[1].strip()):
                res.append(ln[pos:m.end()] + inner + ')'); pos = j; continue
            res.append(ln[pos:m.start()]); res.append(f'{PART_SUBS[m.group(1)]}({inner}, {live})'); pos = j
        res.append(ln[pos:]); ln = ''.join(res)
        stmts = [x.strip() + ';' for x in ln.split(';') if x.strip()]
        if stmts and all(SIMPLE_FLAG.match(x) and not re.search(r'\b(m[rw]p?\d+|pop\d+|push\d+|nat_)\w*\(', x) for x in stmts):
            keep = [x for x in stmts if live & FLAG_BIT[SIMPLE_FLAG.match(x).group(1)]]
            if not keep: continue
            ln = ' '.join(keep)
        out.append(ln)
    return out


class NGen(Gen):
    def __init__(self, insns, entries, ijmp_t):
        super().__init__(insns)
        self.entries = entries; self.ijmp_t = ijmp_t

    def call(self, t):
        return f'nf_{t:06X}();' if t in self.entries else f'nat_call_pc(0x{t:x}u);'

    def go(self, target, chunk):
        if target in chunk: return f'goto L_{target:06X};'
        return f'{{ {self.call(target)} return; }}'

    def idle_skip(self, i, t, chunk):
        """recomp68k.py's skip of a two-instruction wait loop (0x00a142 tst.b (10117,a5) / beq.s: the combat's idle
        time, some 5300 passes per interrupt), with the branch's own test in place of the recompiler's comparison of
        all the flags: here only the flags something reads are kept (flow), so the loop's TST leaves the others as
        they were and that comparison failed (the skip almost never ran). None of the flags is seen after the skip:
        it goes back to the test, which sets N, Z, V and C again (BTST: Z), and X stays. The passes are all the same
        when the branch is taken with the bytes as they are now (no interrupt is polled before the count runs out,
        so nothing changes them); whole passes come off the count while every instruction start still sees a
        positive one, so the poll happens at the same instruction and count as when every pass runs."""
        p = self.insns.get(t)
        if NOTIME and p is not None and t in chunk:
            # turfmast's two waits, without time. 0xD59C addq.w #1,($102e5a) / tst.b ($102e54) / beq (the step's start:
            # until IRQ1 has done its work): the ADDQ counts passes, a time (only 0xD5E0 touches it, a CLR); here one a
            # VBlank. 0xD672 cmp.w ($102e5c),d0 / bhi (at least 0x102CD6 VBlanks a step): only IRQ1 changes the word
            if p.op == 'addq' and p.ops[1][0] == 'absl' and (p.ops[1][1] >> 16) == 0x10 and p.addr + p.length in chunk:
                q = self.insns.get(p.addr + p.length)
                if q is not None and q.op == 'tst' and q.addr + q.length == i.addr and q.ops[0] != p.ops[1]: p = q
            elif (p.op == 'cmp' and p.ops[0][0] == 'absl' and (p.ops[0][1] >> 16) == 0x10 and p.ops[1][0] == 'd'
                    and p.addr + p.length == i.addr): return f'nat_p1_wait(0x{p.addr:x}u); '
        if t not in chunk or p is None or p.addr + p.length != i.addr: return ''
        if (p.op == 'subq' and p.size == 'l' and p.ops[0][0] == 'imm' and p.ops[0][1] == 1 and p.ops[1][0] == 'd' and i.cc == 4
                and t == p.addr):
            # a delay loop (0x00b434 move.l #$30d40,d0 / subq.l #1,d0 / bcc: the cartridge's wait for the watchdog
            # after the backup RAM's set-up): each pass takes Dn down by one and costs the SUBQ and the taken BCC;
            # the passes that the count and Dn allow come off in one step (as the wait loop above: every instruction
            # start still sees a positive count, so the poll and the watchdog's reset fall at the same instruction
            # and count), with Dn and the flags as the last of them leaves them (SUBQ #1: N and Z of the result, V
            # where it went from 0x80000000, C and X clear as the branch was taken)
            base, extra = cycles(p)
            if not base or extra is not None: return ''
            per, n = base + 10, p.ops[1][1]
            if NOTIME:   # every pass but the last at once: Dn 0 and the flags of the pass that left it there
                # (the passes' cycles go to the clock of P2's watchdog: src/native/p1hw.c nat_p1_delay)
                return (f'if (R.d[{n}]) {{ nat_p1_delay(R.d[{n}] * {per}u); R.d[{n}] = 0; R.n = 0; R.z = 1; R.v = 0; R.c = 0; R.x = 0; }} ')
            return (f'if (R.left > {per} && R.d[{n}]) {{ uint32_t k_ = (uint32_t)(R.left - 1) / {per}u; '
                    f'if (k_ > R.d[{n}]) k_ = R.d[{n}]; R.d[{n}] -= k_; R.left -= (int32_t)(k_ * {per}u); '
                    f'R.n = R.d[{n}] >> 31; R.z = R.d[{n}] == 0; R.v = R.d[{n}] == 0x7fffffffu; R.c = 0; R.x = 0; }} ')
        if p.op == 'tst': o = p.ops[0]
        elif p.op == 'btst' and p.ops[0][0] == 'imm' and i.cc in (6, 7): o = p.ops[1]
        else: return ''
        if o[0] not in ('disp', 'absw', 'absl'): return ''
        base, extra = cycles(p)
        if not base or extra is not None: return ''
        per = base + 10
        sz = 'b' if p.op == 'btst' else p.size
        a = self.ea(o, sz, [])
        last = f'{a} + {rc.NB[sz] - 1}u' if sz != 'b' else a
        if p.op == 'tst': taken = f'nat_idle_tst(w_, {rc.S[sz]}, {i.cc})'
        else: taken = f'nat_idle_z((w_ & {1 << (p.ops[0][1] & 7)}u) == 0, {i.cc})'
        if NOTIME:   # a pass that would wait: on to the next VBlank, the loop's test then runs on what it left
            return (f'if ((({a}) & 0xf00000u) == 0x100000u && (({last}) & 0xf00000u) == 0x100000u) '
                    f'{{ uint32_t w_ = {rc.RD[sz]}({a}); if ({taken}) nat_p1_wait(0x{p.addr:x}u); }} ')
        return (f'if (R.left > {per} && (({a}) & 0xf00000u) == 0x100000u && (({last}) & 0xf00000u) == 0x100000u) '
                f'{{ uint32_t w_ = {rc.RD[sz]}({a}); if ({taken}) R.left -= (R.left - 1) / {per} * {per}; }} ')

    def ninsn(self, i, body):
        op = i.op; nxt = i.addr + i.length; out = []
        if op in ('bsr', 'jsr'):
            if i.targets: t = f'0x{i.targets[0]:x}u'
            else:
                a = self.ea(i.ops[0], 'l', out); t = self.var(); out.append(f'uint32_t {t} = ({a}) & 0xffffffu;')
            out.append(f'push32(0x{nxt:x}u);')
            # an RTS that pops an address the routine pushed itself (PEA / MOVE.L ...,-(A7); RTS) jumps there
            # at the same call level: the return address is still on the stack (nat_continue)
            # NAT_BACK_: the function runs again here (its number put in by main: native_rt.h NAT_BACK)
            out.append('{ uint32_t sp_ = R.a[7]; ' + (self.call(i.targets[0]) if i.targets else f'nat_call_pc({t});') +
                       f' NAT_BACK_; if (nat_ret != 0x{nxt:x}u && R.a[7] <= sp_) nat_continue(0x{nxt:x}u, sp_); }}')
            out.append(f'if (nat_ret != 0x{nxt:x}u) {{ NAT_MISS(0x{nxt:x}u); nat_cold(); return; }}')
            return out
        if op == 'jmp':
            if i.targets: out.append(self.go(i.targets[0], body)); return out
            a = self.ea(i.ops[0], 'l', out); t = self.var(); out.append(f'uint32_t {t} = ({a}) & 0xffffffu;')
            ts = sorted(self.ijmp_t.get(i.addr, ()))
            cases = ' '.join(f'case 0x{x:x}u: goto L_{x:06X};' for x in ts if x in body)
            # the targets that are functions: a tail call into them (after the write-back of the locals)
            calls = ' '.join(f'case 0x{x:x}u: nf_{x:06X}(); return;' for x in ts if x not in body and x in self.entries)
            tail = f'switch ({t}) {{ {calls} default: nat_call_pc({t}); return; }}' if calls else f'nat_call_pc({t}); return;'
            out.append(f'switch ({t}) {{ {cases} default: {tail} }}')
            return out
        if op == 'rts':
            return ['nat_ret = pop32() & 0xffffffu; return;']
        if op == 'rte':
            return ['nat_at(il_, PC_);', '{ uint32_t sr_ = pop16(); nat_ret = pop32() & 0xffffffu; set_sr(sr_); return; }']
        if op == 'rtr':
            return ['{ uint32_t ccr_ = pop16(); nat_ret = pop32() & 0xffffffu; set_ccr(ccr_ & 0x1f); return; }']
        if op == 'stop':
            return [f'nat_fatal("STOP", 0x{i.addr:x}u); return;']
        lines = self.insn(i, body)
        if NOTIME and i.flow == 'dbcc' and i.cc == 1 and i.targets[0] == i.addr:   # DBF Dn,itself: a delay, no access and
            return [f'R.d[{i.ops[0][1]}] |= 0xffffu;']   # no flag; what its last pass leaves
        # a PC-relative source ((d16,PC), (d8,PC,Xn), also MOVEM's): the 68000 reads it in program space, MAME 0.264
        # through m_opcodes (m68000-sdf.cpp, e.g. move_w_dpc_aid_df), not as a data access; no 68000 instruction with
        # such an operand reads data memory too, so every read here is that operand's (rewrite_access mrp*)
        if any(o[0] in ('pcdisp', 'pcidx') for o in i.ops):
            lines = [re.sub(r'\bmr(8|16|32)\(', r'mrp\1(', ln) for ln in lines]
        base, _ = cycles(i)
        if base: assert lines[0] == f'R.left -= {base};', lines[0]; lines = lines[1:]
        if i.flow == 'sr': lines.insert(0, 'nat_at(il_, PC_);')
        return lines


def flow(e, body, insns, entries, ijmp_t, fin):
    """The function's successors, check points and flag liveness. fin: the flags each function needs at its start
    (FIN in main, a fixed point over the call graph).

    Flags live: the flags in R must be exact wherever an interrupt can be taken, and that is only in an exact run
    (nat_exact polls at every instruction start where R.left <= 0; the native code never polls). An exact run starts
    at a check point p with R.left > 0 (the span of the check point before covers the way to p, and to the JSR of a
    call into p) or with R exact (after a call that ended in an exact run, after an SR write, from the exact run
    itself), so its first poll comes after p's instruction: at p the flags that instruction always overwrites are
    not needed (use | (ALLF & ~kill)). A call needs what its callee needs at its start (fin, which covers the flags
    the callee leaves alone up to its return, where everything is live: a native function can return into an exact
    run); a call to code that is not a native function and every return or jump out needs every flag."""
    pcs = sorted(body)
    succ = {}; live_out_ = {}
    for p in pcs:
        i = insns[p]; nxt = p + i.length; s = []
        if i.op in ('bra', 'jmp', 'rts', 'rte', 'rtr', 'stop') or i.flow in ('illegal', 'trap') and i.op != 'trapv':
            if i.op == 'bra' or (i.op == 'jmp' and i.targets): s = [(i.targets[0], 0)]
            elif i.op == 'jmp': s = [(t, 0) for t in ijmp_t.get(p, ())]
        elif i.flow == 'cond': s = [(i.targets[0], 'taken'), (nxt, 'fall')]
        elif i.flow == 'dbcc': s = [(i.targets[0], 'taken'), (nxt, 'fall')]
        elif i.op in ('jsr', 'bsr'): s = [(nxt, 'call')]
        else: s = [(nxt, 0)]
        succ[p] = s
    cps = {e}
    for p in pcs:
        i = insns[p]
        for t, kind in succ[p]:
            if t in body and kind != 'call' and t <= p: cps.add(t)     # loop heads
        if i.op in ('jsr', 'bsr') and p + i.length in body: cps.add(p + i.length)
        if i.op == 'jmp' and not i.targets: cps.update(t for t, _ in succ[p] if t in body)
        if i.flow == 'sr' and p + i.length in body: cps.add(p + i.length)
    fl = {p: flags_of(insns[p]) for p in pcs}
    def out_of(t):       # a jump out of the function: a native function's start, else anything
        return fin.get(t, ALLF) if t in entries else ALLF
    extra = set()
    if MAX_SPAN and (MAX_SPAN_ONLY is None or e in MAX_SPAN_ONLY):
        li0, _ = liveness(pcs, succ, cps, fl, insns, body, out_of)
        c0 = set(cps)
        more_cps(pcs, succ, cps, fl, insns, body, li0)
        assert liveness(pcs, succ, cps, fl, insns, body, out_of)[0] == li0
        extra = cps - c0
    live_in, live_out_ = liveness(pcs, succ, cps, fl, insns, body, out_of)
    return pcs, succ, cps, fl, live_in, live_out_, extra


def liveness(pcs, succ, cps, fl, insns, body, out_of):
    """flow's flag liveness (live in and live out of each instruction) for the check points cps."""
    live_in = {p: 0 for p in pcs}; live_out_ = {}
    while True:
        changed = False
        for p in reversed(pcs):
            use, kill, _ = fl[p]
            i = insns[p]
            if not succ[p] or (i.op == 'jmp' and not i.targets): out_ = ALLF
            elif i.op in ('jsr', 'bsr'): out_ = out_of(i.targets[0]) if i.targets else ALLF
            else: out_ = 0
            for t, kind in succ[p]:
                if kind != 'call': out_ |= out_of(t) if t not in body else live_in[t]
            live_out_[p] = out_
            li = use | (out_ & ~kill) | ((ALLF & ~kill) if p in cps else 0)
            if li != live_in[p]: live_in[p] = li; changed = True
        if not changed: break
    return live_in, live_out_


# NATIVE_MAXSPAN=C (tools/gen_native.sh): more check points, so that a check point's span (the most cycles to the next
# one) is at most C where the code allows. The exact run that a check point starts (R.left <= its span) runs from there
# to the poll and on to the next check point with R.left above its span: in phase 5 (chain_game_s5) 70 % of the
# interpreted instructions came before the run's first poll, at the loop heads of long loop bodies (0x45f0: span 676,
# 52 instructions a run). A check point is added only where it makes no flag live (flow: the flags its instruction
# leaves alone are live at a check point), so the native code computes the same flags as without it. A port decision about speed: the exact run gives the same
# result from any check point.
MAX_SPAN = int(os.environ.get('NATIVE_MAXSPAN', '0') or 0)
# NATIVE_MAXSPAN_ONLY=HEX,HEX...: only in those functions (by start); unset or empty: in all
MAX_SPAN_ONLY = ({int(x, 16) for x in os.environ['NATIVE_MAXSPAN_ONLY'].split(',') if x}
                 if os.environ.get('NATIVE_MAXSPAN_ONLY') else None)
# Such a check point starts no block (function: the cycle blocks, and so left_ at every instruction and bus call,
# stay as without it, which tools/recomp/nat_hand.h's NAT_HAND_DIFF compares): at it left_ is short of the block's
# cycles still to come (T - P), so its check is left_ + T - P <= span and its exact run starts with them given back;
# its label (X_..., labs_) takes them again.


def spans_of(pcs, succ, cps, insns, body):
    """function()'s span of each check point (the most cycles from it to the next one or out of the function)."""
    memo = {}
    def dist(p):
        if p in memo: return memo[p]
        memo[p] = 0
        i = insns[p]; c, br = max_cost(i); best = 0
        for t, kind in succ[p]:
            ex = br[1] if br and kind == 'taken' else br[2] if br and kind == 'fall' else 0
            d = ex + (0 if kind == 'call' or t not in body or t in cps else dist(t))
            best = max(best, d)
        memo[p] = c + best
        return memo[p]
    return {p: dist(p) for p in sorted(cps)}


def more_cps(pcs, succ, cps, fl, insns, body, live_in):
    """NATIVE_MAXSPAN: while a check point's span is above MAX_SPAN, the instruction that, as a new check point,
    makes the larger of the two spans (that check point's and its own) the least, among those where a check point
    makes no flag live: the instructions whose flags left alone (ALLF & ~kill) are live there already (live_in, without
    the new check points: each one leaves the liveness as it is, so it stays valid)."""
    cand = [q for q in pcs if q not in cps and not (ALLF & ~fl[q][1] & ~live_in[q])]
    stuck = set()
    while cand:
        sp = spans_of(pcs, succ, cps, insns, body)
        over = [x for x in sp if sp[x] > MAX_SPAN and x not in stuck]
        if not over: return
        p = max(over, key=lambda x: (sp[x], -x))
        # the candidates the span of p runs through (reached from p without passing a check point)
        seen, st = set(), [p]
        while st:
            x = st.pop()
            for t, kind in succ[x]:
                if kind != 'call' and t in body and t not in cps and t not in seen: seen.add(t); st.append(t)
        best = None
        for q in cand:
            if q not in seen: continue
            s2 = spans_of(pcs, succ, cps | {q}, insns, body)
            v = max(s2[p], s2[q])
            if v < sp[p] and (best is None or v < best[0]): best = (v, q)
        if best is None: stuck.add(p); continue
        cps.add(best[1]); cand.remove(best[1])


def function(g, e, body, insns, entries, ijmp_t, fin):
    """C for the function at e."""
    global OP
    pcs, succ, cps, fl, live_in, live_out_, extra = flow(e, body, insns, entries, ijmp_t, fin)
    # left out only when nothing reads any flag the instruction may write (a shift by a register may leave X)
    may = {p: (ALLF if insns[p].op in SHIFT else fl[p][1]) for p in pcs}
    dead = {p for p in pcs if fl[p][2] and fl[p][1] and not (live_out_[p] & may[p])}
    # span: the most cycles from a check point to the next one (or out of the function)
    memo = {}
    def dist(p):
        if p in memo: return memo[p]
        memo[p] = 0
        i = insns[p]; c, br = max_cost(i); best = 0
        for t, kind in succ[p]:
            ex = br[1] if br and kind == 'taken' else br[2] if br and kind == 'fall' else 0
            d = ex + (0 if kind == 'call' or t not in body or t in cps else dist(t))
            best = max(best, d)
        memo[p] = c + best
        return memo[p]
    # loops without a check point cannot exist: every cycle has a backward edge, whose target is one
    span = {p: dist(p) for p in sorted(cps)}
    for p in pcs: dist(p)
    leaders = set(cps) - extra
    for p in pcs:
        for t, kind in succ[p]:
            if t in body and kind != 'call' and kind != 0: leaders.add(t)
            if t in body and kind == 0 and t != p + insns[p].length: leaders.add(t)
            if kind in ('fall', 'call') and t in body: leaders.add(t)
    for k, p in enumerate(pcs):
        if k == 0 or pcs[k - 1] + insns[pcs[k - 1]].length != p or not succ[pcs[k - 1]] \
                or all(t != p for t, _ in succ[pcs[k - 1]]):
            leaders.add(p)
    cpl = sorted(cps)
    out = [f'static void nf_{e:06X}(void) {{',
           f'  static const uint32_t cps_[{len(cpl)}] NAT_TAB = {{' + ','.join(f'0x{p:x}u' for p in cpl) + '};',
           f'  static const uint16_t spans_[{len(cpl)}] NAT_TAB = {{' + ','.join(str(min(span[p], 65535)) for p in cpl) + '};',
           f'  static const void *const labs_[{len(cpl)}] NAT_TAB = {{' + ','.join(f'&&{"L" if p in leaders else "X"}_{p:06X}' for p in cpl) + '};',
           '  int k_;'] + ([f'  goto L_{e:06X};'] if pcs[0] != e else [])
    ran_ = BLK_COLD is not None and any(BLK_COLD.get(q, 0) for q in leaders)
    T = 0; P = 0
    for k, p in enumerate(pcs):
        i = insns[p]
        if p in leaders:
            T = 0; q = p
            while True:
                T += cycles(insns[q])[0]
                n = q + insns[q].length
                if n not in body or n in leaders or not any(t == n for t, _ in succ[q]): break
                q = n
            P = 0
        out.append(f'//@{p:x}')
        cold_ = BLK_COLD is not None and p in leaders and ran_ and not BLK_COLD.get(p, 0)
        out.append(f'L_{p:06X}: __attribute__((cold));' if cold_ else f'L_{p:06X}:;')
        if BLK_CNT and p in leaders: out.append(f'  NAT_BLK(0x{p:x}u);')
        if p in cps and p in leaders:
            out.append(f'  if (left_ <= {span[p]}) {{ k_ = {cpl.index(p)}; goto CPX_; }}')
        elif p in cps:     # (NATIVE_MAXSPAN's, inside a block: left_ is T - P short)
            out.append(f'  if (left_ <= {span[p] - (T - P)}) {{ left_ += {T - P}; k_ = {cpl.index(p)}; goto CPX_; }}')
            out.append(f'  if (0) {{ X_{p:06X}: left_ -= {T - P}; }}')
        if p in leaders and T: out.append(f'  left_ -= {T};')
        g.tmp = 0
        lines = g.ninsn(i, body)
        if p in dead: lines = dead_flags(lines)
        elif fl[p][2] and fl[p][1]: lines = part_flags(lines, live_out_[p] & may[p])
        OP = SPACE.r16(p)
        lines = rewrite_access(lines, p)
        out.append(f'  {{ const uint32_t PC_ = 0x{p:x}u; const int32_t il_ = left_ + {T - P}; (void)PC_; (void)il_;')
        out += ['    ' + ln for ln in lines]
        out.append('  }')
        P += cycles(i)[0]
        nxt = p + i.length
        falls = [t for t, kind in succ[p] if t == nxt and kind in (0, 'fall', 'call')]
        if falls and (k + 1 >= len(pcs) or pcs[k + 1] != nxt):
            out.append('  ' + g.go(nxt, body))
    out.append(f'  SPILL_ALL return;\nCPX_: nat_cold(); k_ = nat_exact(cps_[k_], cps_, spans_, {len(cpl)}); if (k_ < 0) return; NAT_BACK_; LOAD_ goto *labs_[k_];')
    out.append('}')
    return localize(out, e, succ, body)


# registers, flags and the cycle count as locals of each function (the C compiler keeps them in machine
# registers): R holds them only at the sync points, where code outside the function reads or writes them
SYNC_RE = re.compile(r'\b(nf_[0-9A-F]{6}|nat_call_pc|nat_continue|set_sr|set_ccr|get_sr|f_[a-z0-9]+|nat_exc|m68k_[a-z_]+)\(')
REG_RE = re.compile(r'\bR\.(d|a)\[([0-7])\]|\bR\.(left|n|z|v|c|x)\b')
FLAGS = 'nzvcx'
LOCALS_MAX = 8
# the most used registers (their reads and writes in the combat's hot functions) and the cycle count stay in fixed
# machine registers across the whole generated code (N64: s0-s5, declared in the head ahead of every function; the
# host: globals), so a call between native functions copies none of them; R holds them only while the runtime's
# exact runs, the bus's re-arming of the cycle count and SR changes need them (native_rt.h NAT_G_OUT / NAT_G_IN)
GREGS = ('d0', 'd1', 'a0', 'a5', 'a7')
BACK_RE = re.compile(r' NAT_BACK\(\d+\);')
MERGE_RE = re.compile(r'(\s*)R\.d\[(\d)\] = \(R\.d\[\2\] & ~(0x[0-9a-f]+u)\) \| \(\((.*)\) & \3\);')
GOTO_L_RE = re.compile(r'\bgoto L_([0-9A-F]{6});')
CP_RE = re.compile(r'  if \(left_ <= (-?\d+)\) \{ (left_ \+= \d+; )?k_ = (\d+); goto CPX_; \}')
FLAG_HELPERS = r'f_(addx|subx|abcd|sbcd|asl|asr|lsl|lsr|rol|ror|roxl|roxr|negx)'


WR_RE = re.compile(r'\b([da][0-7])_\s*(?:[-+*/%&|^]|<<|>>)?=(?!=)|(?:\+\+|--)\s*([da][0-7])_|\b([da][0-7])_\s*(?:\+\+|--)')


def nfl_flags(ln):
    """the flags the nfl_ helpers of a line write: the live set, their last argument"""
    out = set()
    for m in re.finditer(r'\bnfl_(\w+)\(', ln):
        depth = 1; j = m.end(); last = m.end()
        while depth:
            c = ln[j]
            if c == '(': depth += 1
            elif c == ')': depth -= 1
            elif c == ',' and depth == 1: last = j + 1
            j += 1
        L = int(ln[last:j - 1].strip())
        out |= {f for f in FLAGS if L & FLAG_BIT[f]}
    return out


def line_writes(ln):
    w = {x for t in WR_RE.findall(ln) for x in t if x}
    w |= set(re.findall(r'\b([nzvcx])_\s*=(?!=)', ln)) | nfl_flags(ln)
    if '&a7_' in ln: w.add('a7')
    return w


def localize(out, e, succ, body):
    """Registers, flags and the cycle count as locals of the function. R holds them at the sync points only (calls,
    the check points' exact runs, SR, the out-of-line flag helpers, returns), where code outside the function reads
    or writes them; a sync point writes back the locals changed since the last one (a forward dataflow over the
    function's instructions) and reads all back after it."""
    head = [k for k, ln in enumerate(out) if ln.startswith('  int k_;')][0] + 1
    # a partial register write as one xor-and-xor (no mask constant to build)
    def merge(ln):
        m = MERGE_RE.fullmatch(ln)
        return f'{m.group(1)}R.d[{m.group(2)}] ^= (R.d[{m.group(2)}] ^ ({m.group(4)})) & {m.group(3)};' if m else ln
    out[head:-2] = [merge(ln) for ln in out[head:-2]]
    pre, segs, order = [], {}, []
    cur = None
    for ln in out[head:-2]:
        if ln.startswith('//@'):
            cur = int(ln[3:], 16); segs[cur] = []; order.append(cur); continue
        if cur is None: pre.append(ln)
        else: segs[cur].append(ln)
    stub = out[-2]
    # the most used registers and flags only (a local the C compiler cannot keep in a machine register costs a
    # stack copy at every sync point): LOCALS_MAX of them besides the cycle count
    from collections import Counter
    use = Counter()
    for ln in out[head:-2]:
        if SYNC_RE.search(ln): continue
        for m in REG_RE.finditer(ln):
            k = f'{m.group(1)}{m.group(2)}' if m.group(1) else m.group(3)
            if k[0] in 'da': use[k] += 1
    keep = {k for k, _ in Counter({k: n for k, n in use.items() if k not in GREGS}).most_common(LOCALS_MAX)} | set(FLAGS)
    def ren(m):
        k = f'{m.group(1)}{m.group(2)}' if m.group(1) else m.group(3)
        if k == 'left' or k in GREGS: return f'g_{k}'
        return f'{k}_' if k in keep else m.group(0)
    def gren(m):
        k = f'{m.group(1)}{m.group(2)}' if m.group(1) else m.group(3)
        return f'g_{k}' if k == 'left' or k in GREGS else m.group(0)
    def gsync(ln):
        return REG_RE.sub(gren, ln).replace('LP_', 'NAT_LP').replace('AP_', 'NAT_AP')
    def local(ln):
        ln = REG_RE.sub(ren, ln)
        return ln.replace('LP_', 'NAT_LP').replace('AP_', 'NAT_AP').replace('cond(', 'ncond(n_, z_, v_, c_, ')
    def classify(ln):
        names = {m.group(1) for m in SYNC_RE.finditer(ln)}
        if not names:
            ln = local(ln)
            return ('n', ln, line_writes(ln))
        # the out-of-line flag helpers (tools/recomp/m68k_rt.h f_*) read and write the flags in R only
        if all(re.fullmatch(FLAG_HELPERS, k) for k in names):
            ln = local(ln)
            return ('f', ln, line_writes(ln))
        # a conditional tail call or jump out of the function: R only on the taken path
        m = re.fullmatch(r'(\s*)if \((cond\(\d+\))\) \{ (.*return; \}) \}', ln)
        if m and 'goto' not in m.group(3) and not SYNC_RE.search(m.group(2)):
            return ('c', (m.group(1) + 'if (' + local(m.group(2)) + ') { ', gsync(m.group(3)) + ' }'),
                    set())
        # an indirect jump: the targets in the function with the locals, the rest through R
        m = re.fullmatch(r'(\s*switch \(t\d+\) \{ [^{}]*?default: )(nat_call_pc\(t\d+\); return; \}|'
                         r'switch \(t\d+\) \{ [^{}]*default: nat_call_pc\(t\d+\); return; \} \})', ln)
        if m and not REG_RE.search(ln):
            return ('c', (m.group(1), m.group(2)), set())
        if 'goto' in ln and 'switch (' not in ln: raise SystemExit(f'sync line with a jump: {ln}')
        return ('s', gsync(ln), set())
    segs = {p: [classify(ln) for ln in lines] for p, lines in segs.items()}
    # an instruction's lines can leave it before their end: a jump (goto L_...) in the middle, ahead of a sync that
    # ends the fall-through path (a conditional branch, then the call of the next instruction that is not in the
    # body; an indirect jump's targets in the function, then its call of the others); the jump's target gets the
    # dirty set at the jump (exits), not the one at the end of the lines
    def scan(d, items, exits=None):
        d = set(d)
        for kind, ln, w in items:
            if kind == 's': d = set()
            elif kind == 'f': d = (d | w) - set(FLAGS)
            else:
                d |= w
                if exits is not None:   # (an 'n' line's branch, a 'c' line's indirect jump into the function)
                    for m in GOTO_L_RE.finditer(ln if kind == 'n' else ''.join(ln)):
                        exits.setdefault(int(m.group(1), 16), set()).update(d)
        return d
    din = {p: set() for p in order}; dout = {p: None for p in order}; dexit = {p: {} for p in order}
    preds = {p: [] for p in order}
    for p in order:
        for t, kind in succ.get(p, ()):
            if t in preds: preds[t].append(p)
    changed = True
    while changed:
        changed = False
        for p in order:
            ni = set()
            for q in preds[p]:
                if dout[q] is not None: ni |= dout[q] | dexit[q].get(p, set())
            if ni != din[p] or dout[p] is None:
                ex = {}; din[p] = ni; dout[p] = scan(ni, segs[p], ex); dexit[p] = ex; changed = True
    text = '\n'.join(ln if isinstance(ln, str) else ''.join(ln) for p in order for _, ln, _ in segs[p]) + '\n'.join(pre)
    regs = sorted(set(re.findall(r'\b([da][0-7])_', text)))
    fl_used = [f for f in FLAGS if re.search(rf'\b{f}_\b', text) or 'nfl_' in text]
    allw = set().union(*(w for p in order for _, _, w in segs[p])) if order else set()
    def reg_r(r): return f'R.{r[0]}[{r[1]}]'
    def spill(d):
        return '{ ' + ' '.join([f'{reg_r(r)} = {r}_;' for r in regs if r in d] +
                               [f'R.{f} = {f}_;' for f in fl_used if f in d]) + ' }'
    load = '{ ' + ' '.join([f'{r}_ = {reg_r(r)};' for r in regs] + [f'{f}_ = R.{f};' for f in fl_used]) + ' }'
    res = out[:head]
    res.append('  ' + ' '.join([f'uint32_t {r}_;' for r in regs] + [f'uint32_t {f}_;' for f in fl_used]))
    res.append('#define LOAD_ ' + load)
    res.append('#define SPILL_ALL ' + spill(allw))
    res.append('  LOAD_')
    res += [REG_RE.sub(ren, ln) for ln in pre]
    for p in order:
        d = set(din[p])
        for kind, ln, w in segs[p]:
            m = CP_RE.fullmatch(ln) if kind == 'n' else None
            if m:
                # a check point writes back on its taken path only: a flag only that path reads is worked out there
                res.append(f'  if (__builtin_expect(left_ <= {m.group(1)}, 0)) {{ {m.group(2) or ""}{spill(d)} k_ = {m.group(3)}; goto CPX_; }}')
            elif kind == 's':
                res += ['  ' + spill(d), ln, '  LOAD_']; d = set()
            elif kind == 'c':
                res.append(ln[0] + spill(d) + ' ' + ln[1])
            elif kind == 'f':
                fd = [f for f in fl_used if f in d]
                if fd: res.append('  { ' + ' '.join(f'R.{f} = {f}_;' for f in fd) + ' }')
                res.append(ln)
                res.append('  { ' + ' '.join(f'{f}_ = R.{f};' for f in fl_used) + ' }')
                d = (d | w) - set(FLAGS)
            else:
                d |= w
                if 'return;' in ln: ln = re.sub(r'\breturn;', spill(d).replace('}', 'return; }'), ln)
                res.append(ln)
    res.append(stub)
    res.append('#undef SPILL_ALL')
    res.append('#undef LOAD_')
    res.append(out[-1])
    # the cycle count is g_left (GREGS); SR through nat_set_sr_g, which hands A7 to set_sr and back (a change of S
    # swaps the stacks)
    res[head:] = [re.sub(r'\bset_sr\(', 'nat_set_sr_g(', re.sub(r'\bleft_\b', 'g_left', ln)) for ln in res[head:]]
    if NOTIME: res = notime(res, any(lo <= e < hi for lo, hi in TIMED.get(GAME, ())), e)
    if NOTIME and GAME in PORT_HOOKS: res = port_hooks(res, PORT_HOOKS[GAME])
    return res


# The port's own options (not the arcade's; docs/CONTROLES.md, "Barra de energía"): in the code without time only (the
# playable cartridge and its host programs), at a label of the generated code, a call of nat_port_hook(pc) (native_rt.h,
# NAT_PORT_HOOKS; its body src/native/p1hw.c) before the instruction there. pc: (to) with to an address, a non-zero
# return goes on at to instead (a label of the same function), as an instruction BRA there would; to None, the call only.
# The interpreter makes the same calls (native_rt.h nat_exact_r). With the option off every call returns 0 and changes
# nothing, so the game is the arcade's.
#   pulstar 0xCCA4: the ship's death (the alive state 0xCAF4 jumps there from 0xCB6E, a hit, and 0xCB78, the
#     terrain); 0xCB7C is where the alive state goes on when neither happened.
#   pulstar 0xCA26: the ship's state 0, a new ship; 0x974: a game's start or continue (each start calls it).
PORT_HOOKS = {'pulstar': {0xcca4: 0xcb7c, 0xca26: None, 0x974: None}}
def port_hooks(res, hooks):
    out, seen = [], set()
    labels = {ln for ln in res if re.fullmatch(r'L_[0-9A-F]{6}:;', ln)}
    for ln in res:
        out.append(ln)
        m = re.fullmatch(r'L_([0-9A-F]{6}):;', ln)
        if m and int(m.group(1), 16) in hooks:
            pc = int(m.group(1), 16); to = hooks[pc]; seen.add(pc)
            if to is None: out.append(f'  (void)nat_port_hook(0x{pc:x}u);')
            else:
                if f'L_{to:06X}:;' not in labels: raise SystemExit(f'port hook 0x{pc:x}: no label 0x{to:x} in its function')
                out.append(f'  if (__builtin_expect(nat_port_hook(0x{pc:x}u), 0)) goto L_{to:06X};')
    return out


NT_DROP = re.compile(r'\s*(if \(__builtin_expect\(g_left <= |if \(0\) \{ X_|static const (uint32_t cps_|uint16_t spans_|void \*const labs_)\[)')
# Functions of IRQ2's handler that keep the time since its first instruction, also without time elsewhere (NATIVE_NOTIME):
# p1_hcyc, and in il_ (R.ileft, at each bus access) the start of the instruction, for the VRAM writes' lines and the
# timer's next count (src/native/p1hw.c, turfmast). turfmast: 0xE41C and the routines it has in 0x102EA8 (0x63778,
# 0x6E504 on)
TIMED = {'turfmast': ((0xe41c, 0xe440), (0x63b5e, 0x63f2c), (0x6e81a, 0x6e900))}
# NATIVE_CYCPROF=1 (the host only: tools/turf_long.sh): every function counts as those of
# tools/<game>_long.txt, and adds its cycles to p1_cyc, by function
CYCPROF = os.environ.get('NATIVE_CYCPROF') == '1'
# Functions that count their cycles also without time (NATIVE_NOTIME): those that run in the steps of more than one VBlank
# (tools/turf_long.sh finds them and writes tools/<game>_long.txt). g_cyc (a machine register: s5, the count's of the build
# with time) is what is left to the next VBlank; at the check points of the build with time (NATIVE_MAXSPAN cycles apart
# at most) a function with none left takes the IRQ1 there (native_rt.h nat_p1_long). Every other function: no added code.
# A line `all': every function
def long_fns():
    f = Path(__file__).resolve().parent / f'{GAME}_long.txt'
    l = [x.split()[0] for x in open(f) if x.strip() and x[0] != '#'] if f.exists() else []
    return range(1 << 32) if 'all' in l else {int(x, 16) for x in l}
LONG = None
# ... of them, those whose bus accesses carry the count at their instruction's start (il_, R.ileft): turfmast 0x803F6, the
# game's sound commands and replies (src/native/p1hw.c snd_now)
STAMP = {'turfmast': {0x803f6}}
CP_NT = re.compile(r'  if \(__builtin_expect\(g_left <= (-?\d+), 0\)\) \{ (?:g_left \+= (\d+); )?(.*)$')
def notime_long(res, e):
    out = []; pcs = []
    for ln in res:
        m = re.match(r'\s*static const uint32_t cps_\[\d+\] NAT_TAB = \{([^}]*)\}', ln)
        if m: pcs = m.group(1).split(',')
        m = CP_NT.match(ln)
        if m:   # (native_rt.h NAT_LCK: nothing saved, no label to come back to; IRQ1's handler gives every register back)
            k = int(re.search(r'k_ = (\d+); goto CPX_', ln).group(1))
            out.append(f'  NAT_LCK({int(m.group(2) or 0)}, {pcs[k]});'); continue
        if NT_DROP.match(ln): continue
        if '\nCPX_:' in ln: out.append('  SPILL_ALL return;\nCPX_: (void)k_; SPILL_ALL return;'); continue
        ln = re.sub(r'const int32_t il_ = g_left \+ (-?\d+);', r'const int32_t il_ = g_cyc + (\1);' if CYCPROF or e in STAMP.get(GAME, ()) else 'const int32_t il_ = 0;', ln)
        ln = re.sub(r'\bg_left -= ', 'g_cyc -= ', ln)
        if 'g_left' in ln: raise SystemExit(f'NATIVE_NOTIME: a use of g_left left: {ln.strip()[:160]}')
        out.append(ln)
    return out


def notime(res, timed=False, e=0):
    """NATIVE_NOTIME: a function's lines without the cycle count, the check points and their exact runs"""
    global LONG
    if LONG is None: LONG = long_fns()
    if CYCPROF: res = [ln if '  if (0) { X_' in ln else re.sub(r'\bg_left -= ([^;]*);', rf'g_left -= \1; P1_CYC(\1, 0x{e:x}u);', ln) for ln in res]
    if (CYCPROF or e in LONG) and not timed: return notime_long(res, e)
    out = []
    for ln in res:
        if NT_DROP.match(ln): continue
        if '\nCPX_:' in ln: out.append('  SPILL_ALL return;\nCPX_: (void)k_; SPILL_ALL return;'); continue
        if timed:
            ln = re.sub(r'const int32_t il_ = g_left \+ (-?\d+);', r'const int32_t il_ = p1_hcyc - (\1);', ln)
            ln = re.sub(r'\bg_left -= ', 'p1_hcyc += ', ln)
        ln = re.sub(r'const int32_t il_ = g_left \+ -?\d+;', 'const int32_t il_ = 0;', ln)
        ln = re.sub(r'\bg_left -= [^;]*;', ';', ln)
        if 'g_left' in ln: raise SystemExit(f'NATIVE_NOTIME: a use of g_left left: {ln.strip()[:160]}')
        out.append(ln)
    return out


def main():
    global MC, SPACE
    sys.setrecursionlimit(100000)
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--image', default='build/prog/p68k.bin')
    ap.add_argument('--bios', default='build/rom/sp-s2.sp1')
    ap.add_argument('--trace', nargs='*', default=[], help='PC traces (none: only the seeds and the vectors, the rest of '
                    'the program in the interpreter: the trace-free build, docs/PORTING_NEW_GAME.md)')
    ap.add_argument('--game', default=os.environ.get('GAME','turfmast'), help='tools/game.py: kof98 keeps its '
                    'hand-written functions (tools/recomp/nat_hand.h); any other game only the BIOS\'s (0xc00000 on)')
    ap.add_argument('--seeds', default=None, help='more function starts (hex); default: kof98 a3da,a494, other games none')
    ap.add_argument('--out', type=Path, default=Path('build/native/kof98_native.c'))
    ap.add_argument('--irqpoints', default='build/recomp/m68k_irqpoints.py')
    ap.add_argument('--hot', type=Path, help='resident functions (tools/native_hot.sh): with --ovl-dir, the rest in overlays')
    ap.add_argument('--ovl-dir', type=Path, help='also the overlay build there: main.c (resident functions and stubs), ovl_NNN.c, groups.txt')
    ap.add_argument('--ovl-bytes', type=int, default=16000, help='C text per group (a bigger function stays resident)')
    ap.add_argument('--ovl-fn-max', type=int, help='C text of the biggest cold function in the overlays (default: any)')
    ap.add_argument('--ovl-windows', type=int, default=32)
    ap.add_argument('--ovl-profile', type=Path, help='the interrupts each function ran in (tools/native_hot.sh '
                    'build/native/ovl_prof.txt): the cold functions that ran grouped and given windows by it')
    ap.add_argument('--ovl-spike', type=int, help='with --ovl-profile: at most this many loads in an interrupt past '
                    'the boot (the functions of one with more resident)')
    ap.add_argument('--ovl-place', type=Path, help="tools/ovl_place.py's windows (a group's first function and its "
                    'window): the group that starts with that function goes there')
    ap.add_argument('--ovl-spike-from', type=int, default=200, help='the boot: interrupts from power-on not counted')
    ap.add_argument('--rom-sites', type=Path, help='tools/rom_sites.sh: the reads that take the P ROM path inline')
    a = ap.parse_args()
    if a.rom_sites and a.rom_sites.exists():
        for ln in a.rom_sites.read_text().split('\n'):
            if ln.strip() and ln[0] != '#': z, q = ln.split()[:2]; ROM_SITES.add((z, int(q, 16)))
    global GAME
    GAME = a.game
    if a.seeds is None: a.seeds = 'a3da,a494' if a.game == 'kof98' else ''
    MC = MicroOffsets(a.irqpoints)
    img, dec, insns, edges = load(a.image, a.bios, a.trace)
    SPACE = dec.space
    extra = {int(x, 16) for x in a.seeds.split(',') if x}
    insns.update({k: v for k, v in closure(dec, extra).items() if k not in insns})
    vec = vectors(img, dec)
    funcs, entries, owner, tails, ijmp_t, unk = recover(insns, edges, vec, extra)
    g = NGen(insns, entries, ijmp_t)
    es = sorted(funcs)
    head = [f'/* Generated by tools/native68k.py from the user\'s {a.game} ROM: never in git. */',
            '#include <stdint.h>',
            '#ifdef N64', 'register unsigned char *nat_rb asm("$23");  /* the work RAM (native_rt.h NAT_RB) */']
    head += [f'register {"int32_t" if k in ("left", "cyc") else "uint32_t"} g_{k} asm("${16 + j}");' for j, k in enumerate(GREGS + (('cyc',) if NOTIME else ('left',)))]
    nsv = len(GREGS) + 2
    sregs = [16 + j for j in range(len(GREGS) + 1)] + [23]
    head += ['/* nat_run: the caller\'s s registers (the file never saves them) */',
             f'#define NAT_G_NSAVE {nsv}',
             '#define NAT_G_SAVE(s) __asm__ volatile("' + '\\n\\t'.join(f'sd ${r}, {8 * j}(%0)' for j, r in enumerate(sregs)) + '" :: "r"(s) : "memory")',
             '#define NAT_G_REST(s) __asm__ volatile("' + '\\n\\t'.join(f'ld ${r}, {8 * j}(%0)' for j, r in enumerate(sregs)) + '" :: "r"(s) : "memory")',
             '#else', 'extern uint32_t ' + ', '.join(f'g_{k}' for k in GREGS) + ('; extern int32_t g_left;' if not NOTIME else '; extern int32_t g_cyc;'), '#endif']
    # no time: the hand-written functions' count (tools/recomp/nat_hand*.h) is always the same, far from any check point,
    # and their subtractions from it go nowhere (nhw's re-arm in R.left had left it below their spans once a step:
    # those runs went to the interpreter)
    if NOTIME: head += ['#define g_left ((int32_t){0x40000000})']
    rr = lambda k: f'R.{k[0]}[{k[1]}]'
    head += ['#define NAT_G_OUT do { ' + ' '.join(f'{rr(k)} = g_{k};' for k in GREGS) + ' R.left = g_left; } while (0)',
             '#define NAT_G_IN do { ' + ' '.join(f'g_{k} = {rr(k)};' for k in GREGS) + ' g_left = R.left; } while (0)',
             '#include <stdio.h>', '#include <stdlib.h>', '#include "m68k_rt.h"',
             '#include "neo/neo_hw.h"',
             '#define M68K_EXC(v, p) nat_exc_g((v), (p))',
            'int recomp_irq_poll(uint32_t pc);', f'#define NAT_NFUNCS {len(es)}']
    if NOTIME and GAME in PORT_HOOKS:   # (the interpreter's calls: native_rt.h)
        head += ['#define NAT_PORT_HOOKS 1', '#define NAT_PORT_HOOK_TO(pc) (' +
                 ' : '.join(f'(pc) == 0x{pc:x}u ? 0x{to if to is not None else 0:x}u' for pc, to in PORT_HOOKS[GAME].items()) + ' : ~0u)']
    text = {}
    # FIN: the flags each function needs at its start (flow), the least fixed point over the call graph
    fin = {e: 0 for e in es}
    while True:
        new = {e: flow(e, funcs[e], insns, entries, ijmp_t, fin)[4][e] for e in es}
        if new == fin: break
        fin = new
    for k, e in enumerate(es):
        t = function(g, e, funcs[e], insns, entries, ijmp_t, fin)
        text[e] = [t[0], f'  NAT_ENTER({k});'] + [ln.replace('NAT_BACK_;', f'NAT_BACK({k});') for ln in t[1:]]
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_text('\n'.join(main_file(a, head, es, text, [])) + '\n')
    print(f'{a.out}: {len(es)} functions, {sum(len(b) for b in funcs.values())} instructions ({len(insns)} distinct)')
    if a.ovl_dir:
        groups = overlay_groups(a, es, text)
        write_groups(a, groups, text, head)
        (a.ovl_dir / 'main.c').write_text('\n'.join(main_file(a, head, es, text, groups)) + '\n')
        nc = sum(len(grp) for grp in groups)
        print(f'{a.ovl_dir}: {nc} functions in {len(groups)} overlay groups, {len(es) - nc} resident')


def layout(a, es):
    """The functions of the hot list (tools/native_hot.sh) first, in the mean order in which they first run in an
    interrupt (its third column: what runs together lies together in the instruction cache's way), then the rest
    by address."""
    rank = {}
    if a.hot:
        for ln in a.hot.read_text().splitlines():
            f = ln.split()
            if len(f) >= 3 and not ln.startswith('#'): rank[int(f[0], 16)] = float(f[2])
    return sorted(es, key=lambda e: (0, rank[e], e) if e in rank else (1, 0, e))


def hand_fns():
    """The entries tools/recomp/nat_hand.h writes by hand (its NAT_HAND_FN lines), less those in NAT_HAND_OFF
    (environment, hex entries split by commas: the generated code for them, to measure one against the other)."""
    h = Path(__file__).resolve().parent / 'recomp' / 'nat_hand.h'
    off = {int(x, 16) for x in os.environ.get('NAT_HAND_OFF', '').split(',') if x.strip()}
    fns = {int(x, 16) for x in re.findall(r'^(?:NH_SECT[(][^)]*[)] )?NAT_HAND_FN(?:_NI)?[(]([0-9A-F]{6})[)]', h.read_text(), re.M)} - off if h.exists() else set()
    # the cartridge's hand-written functions are kof98's code: for any other game only the BIOS's (the same sp-s2.sp1)
    # and its own, in tools/recomp/nat_hand_<game>.h (included after nat_hand.h: game_hand_h)
    if GAME == 'kof98': return fns
    fns = {e for e in fns if e >= 0xc00000}
    g = game_hand_h()
    if g: fns |= {int(x, 16) for x in re.findall(r'^(?:NH_SECT[(][^)]*[)] )?NAT_HAND_FN(?:_NI)?[(]([0-9A-F]{6})[)]', g.read_text(), re.M)} - off
    return fns


def game_hand_h():
    """A game's own hand-written functions (not kof98's: those are nat_hand.h's), if it has any."""
    g = Path(__file__).resolve().parent / 'recomp' / f'nat_hand_{GAME}.h'
    return g if GAME != 'kof98' and g.exists() else None


def main_file(a, head, es, text, groups):
    """The main file: every function, or with overlay groups the resident ones and a stub per cold one."""
    cold = {e: (gi, k) for gi, grp in enumerate(groups) for k, e in enumerate(grp)}
    # what the groups call or name outside themselves: global in the main file
    export = set()
    for grp in groups:
        own = set(grp)
        for e in grp:
            export |= {int(x, 16) for x in re.findall(r'\bnf_([0-9A-F]{6})\b', '\n'.join(text[e]))} - own
    out = list(head)
    if groups:
        out += [f'#define NAT_OVL_GROUPS {len(groups)}', f'#define NAT_OVL_NWIN {a.ovl_windows}']
    # NAT_NOINTERP (turfmast's cartridge): no 68000 interpreter in the program; code that is not translated stops (native_rt.h)
    out += ['#ifndef NAT_NOINTERP', '#include "m68k_interp.h"', '#endif', '#include "native_rt.h"']
    sc = lambda e: '' if e in export else 'static '
    out += [f'{sc(e)}void nf_{e:06X}(void);' for e in es]
    # the hand-written functions (tools/recomp/nat_hand.h NAT_HAND_FN, docs/CPU.md 10 "A mano"): the resident ones
    # take the name, the generated code stays as nf_XXXXXX_g, theirs where their own path does not apply
    hand = sorted(e for e in hand_fns() if e in es and e not in cold)
    if hand:
        out += [f'static void nf_{e:06X}_g(void);' for e in hand]
        out += [f'#define NAT_HAND_K_{e:06X} {re.search(r"NAT_ENTER[(]([0-9]+)[)]", text[e][1]).group(1)}' for e in hand]
        out.append('#include "nat_hand.h"')
        if game_hand_h(): out.append(f'#include "{game_hand_h().name}"')
    # the functions in the order the hot list gives (layout(): with -fno-toplevel-reorder, Makefile NAT_OPT, the
    # order of the code in memory)
    for e in layout(a, es):
        if e in cold: out.append(f'{sc(e)}void nf_{e:06X}(void) {{ NAT_OVL_STUB({cold[e][0]}, {cold[e][1]}, 0x{e:x}u); }}')
        elif e in hand: out += [f'static void nf_{e:06X}_g(void) {{'] + text[e][1:]
        else: out += [sc(e) + text[e][0][len('static '):]] + text[e][1:]
    out.append(f'const int nat_nentries = {len(es)};')
    out.append('const uint32_t nat_entry_pc[] = {' + ','.join(f'0x{e:x}u' for e in es) + '};')
    out.append('const nat_fn_t nat_entry_fn[] = {' + ','.join(f'NAT_OVL_FN(nf_{e:06X})' if e in cold else f'nf_{e:06X}'
                                                       for e in es) + '};')
    if groups:
        out.append('const int nat_ovl_ngroups = NAT_OVL_GROUPS;')
        out.append('uint8_t nat_ovl_win[NAT_OVL_GROUPS] = {' + ','.join(str(a.win[gi]) for gi in range(len(groups))) + '};')
        out.append('uint8_t nat_ovl_span[NAT_OVL_GROUPS] = {[0 ... NAT_OVL_GROUPS - 1] = 1};')
        out.append('#ifdef NAT_OVL_HOST')
        out += [f'void ovl_{gi:03d}_entry(int k);' for gi in range(len(groups))]
        out.append('void (*const nat_ovl_entry[NAT_OVL_GROUPS])(int) = {' + ','.join(f'ovl_{gi:03d}_entry' for gi in range(len(groups))) + '};')
        out.append('#endif')
    return out


# ---- overlays (docs/CPU.md 10, "Superposiciones"): the functions not in the hot list (tools/native_hot.sh) stay in
# the cartridge, in groups of neighbouring functions; each group is a file of its own (ovl_NNN.c), linked at its
# window by tools/link_cpu_overlays.py. The main file keeps a stub per cold function (native_rt.h nat_ovl_call). Code
# in a group calls out of it through native_rt.h's trampolines, which bring the group back into its window before
# returning into it (a call can load another group into the same window); calls inside the group are direct.
OVL_CALL_RE = re.compile(r'\bnf_([0-9A-F]{6})\(\);')


def read_profile(path, skip, want):
    """tools/native_hot.sh's ovl_prof.txt: for the functions in want, the interrupts they ran in (sorted arrays; the
    captures one after another); and a mask of the first `skip` interrupts of each capture (from power-on: the boot)"""
    import numpy as np
    use, base, nfr, boots = {}, 0, 0, []
    for ln in path.read_text().splitlines():
        f = ln.split()
        if ln.startswith('#'): base += nfr; nfr = int(f[2]) + 2; boots.append(base); continue
        pc = int(f[0], 16)
        if pc not in want: continue
        rr = [tuple(map(int, r.split(':'))) for r in f[1:]]
        use[pc] = np.concatenate([np.arange(base + st, base + st + n) for st, n in rr])
    boot = np.zeros(base + nfr, bool)
    for b in boots: boot[b:b + skip] = True
    return use, boot


def frame_loads(fr, win, nfr):
    """The loads in each interrupt (an array of nfr) of groups that ran in the interrupts fr[g] (sorted arrays),
    group g in window win[g]: in each window, every group that ran in the interrupt but the one there (which, if it
    ran, ran first; then the highest-numbered other one is there)."""
    import numpy as np
    out = np.zeros(nfr, np.int32)
    for w in set(win):
        gs = [g for g in range(len(fr)) if win[g] == w]
        f = np.concatenate([fr[g] for g in gs]); g = np.concatenate([np.full(len(fr[x]), x) for x in gs])
        o = np.lexsort((g, f)); f, g = f[o].tolist(), g[o].tolist()
        res, k, n = -1, 0, len(f)
        while k < n:
            j = k
            while j < n and f[j] == f[k]: j += 1
            others = [x for x in g[k:j] if x != res]
            if others: out[f[k]] += len(others); res = max(others)
            k = j
    return out


def overlay_groups(a, es, text):
    """The cold functions in groups of at most --ovl-bytes of C (a bigger one alone) and a window per group (a.win).
    With --ovl-profile, the ones that ran first: in the order in which they first ran (what a scene needs together),
    each group then in the window whose groups ran least in the same seconds (60 interrupts) as it, the groups that
    ran most first; then the rest by address, windows in turn. --ovl-spike N: while interrupts of the profile past
    the boot (--ovl-spike-from) load more than N groups (frame_loads), the functions that ran in them are resident
    too (the round starts: some 40 functions, 240 KB of C, that run nowhere else)."""
    import numpy as np
    hot = set()
    for ln in a.hot.read_text().splitlines():
        if ln.strip() and not ln.startswith('#'): hot.add(int(ln.split()[0], 16))
    size = {e: sum(len(BACK_RE.sub('', ln)) for ln in text[e]) for e in es}   # (as before NAT_BACK)
    # a function bigger than a group is a group of its own, over more than one window (tools/link_cpu_overlays.py
    # --window-bytes); with --ovl-fn-max, a bigger one stays resident
    cold = [e for e in es if e not in hot and (a.ovl_fn_max is None or size[e] <= a.ovl_fn_max)]
    use, boot = read_profile(a.ovl_profile, a.ovl_spike_from, set(cold)) if a.ovl_profile else ({}, np.zeros(0, bool))
    nw, nfr, B = a.ovl_windows, len(boot), 60
    def pack(fs):
        groups, cur, n = [], [], 0
        for e in fs:
            if cur and n + size[e] > a.ovl_bytes: groups.append(cur); cur, n = [], 0
            cur.append(e); n += size[e]
        if cur: groups.append(cur)
        return groups
    def place(ran):
        gran = pack(sorted(ran, key=lambda e: (int(use[e][0]), e)))
        fr = [np.unique(np.concatenate([use[e] for e in g])) for g in gran]
        nb = nfr // B + 1
        W = np.zeros((nw, nb), np.float32); cnt = [0] * nw; win = [0] * len(gran)
        for gi in sorted(range(len(gran)), key=lambda gi: (-len(fr[gi]), gi)):
            u = np.bincount(fr[gi] // B, minlength=nb).astype(np.float32)
            c = np.minimum(u, W).sum(axis=1)
            w = min(range(nw), key=lambda w: (c[w], cnt[w], w))
            win[gi] = w; W[w] += u; cnt[w] += 1
        return gran, fr, win
    ran = [e for e in cold if e in use and len(use[e])]
    promoted = set()
    while True:
        gran, fr, win = place(ran)
        loads = frame_loads(fr, win, nfr)
        over = np.flatnonzero((loads > (a.ovl_spike if a.ovl_spike is not None else 1 << 30)) & ~boot)
        if not len(over): break
        new = {e for e in ran if np.isin(use[e], over, assume_unique=True).any()}
        promoted |= new; ran = [e for e in ran if e not in new]
    rest = [e for e in cold if e not in use or not len(use[e])]
    grest = pack(rest)
    if gran:
        past = loads[~boot]
        print(f'overlay profile: {len(ran)} cold functions ran, {len(gran)} groups, {int(loads.sum())} loads by it '
              f'({int(past.sum())} past the boot in {int((past > 0).sum())} interrupts, at most {int(past.max())} in '
              f'one); {len(promoted)} functions ({sum(size[e] for e in promoted)} bytes of C) resident for --ovl-spike')
    a.win = win + [(len(gran) + k) % nw for k in range(len(grest))]
    groups = gran + grest
    if a.ovl_place and a.ovl_place.exists():
        pl = {int(f[0], 16): int(f[1]) for f in (ln.split() for ln in a.ovl_place.read_text().splitlines()) if f}
        hit = [gi for gi, g in enumerate(groups) if g[0] in pl]
        for gi in hit: a.win[gi] = pl[groups[gi][0]] % nw
        print(f'overlay windows: {len(hit)} of {len(groups)} groups placed by {a.ovl_place}')
    return groups


def write_groups(a, groups, text, head):
    a.ovl_dir.mkdir(parents=True, exist_ok=True)
    for f in a.ovl_dir.glob('ovl_*.c'): f.unlink()
    lines = []
    for gi, grp in enumerate(groups):
        own = set(grp)
        body = []
        for e in grp:
            for ln in text[e]:
                ln = OVL_CALL_RE.sub(lambda m: m.group(0) if int(m.group(1), 16) in own else
                                     f'nat_ovl_x(NAT_OVL_SELF, nf_{m.group(1)});', ln)
                ln = ln.replace('nat_continue(', 'nat_ovl_cont(NAT_OVL_SELF, ').replace('nat_call_pc(', 'nat_ovl_pc(NAT_OVL_SELF, ')
                ln = ln.replace('k_ = nat_exact(', 'nat_ovl_self = NAT_OVL_SELF; k_ = nat_exact(')
                body.append(ln)
        ext = sorted({int(x, 16) for x in re.findall(r'\bnf_([0-9A-F]{6})\b', '\n'.join(body))} - own)
        src = head + [f'#define NAT_OVL_PART', f'#define NAT_OVL_SELF {gi}', '#include "native_rt.h"']
        src += [f'void nf_{e:06X}(void);' for e in ext] + [f'static void nf_{e:06X}(void);' for e in grp] + body
        src.append(f'__attribute__((section(".text.ovlentry"))) void ovl_{gi:03d}_entry(int k) {{')
        src.append('  static void (*const t_[])(void) = {' + ','.join(f'nf_{e:06X}' for e in grp) + '};')
        src.append('  t_[k]();\n}')
        (a.ovl_dir / f'ovl_{gi:03d}.c').write_text('\n'.join(src) + '\n')
        lines.append(f'{gi} {a.win[gi]} ' + ' '.join(f'{e:06x}' for e in grp))
    (a.ovl_dir / 'groups.txt').write_text('\n'.join(lines) + '\n')


if __name__ == '__main__':
    main()
