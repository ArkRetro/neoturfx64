#!/usr/bin/env python3
"""Static 68000 -> C recompiler (prototype, docs/CPU.md).

Translates every instruction at the given addresses (and everything reached
from them by fall-through and direct branches) mechanically to C, one label
per instruction, with the 68000's flags. Code is split in chunks of
consecutive instructions; a chunk function takes the PC to enter at and
returns the next PC whenever control leaves it (indirect jump, RTS/RTE,
branch to another chunk). recomp_step(pc) finds the chunk. A PC that was not
translated returns PC_FAULT: nothing is guessed.

Input: the program image (tools/kof98_program.py), the BIOS (user's
sp-s2.sp1), and seed PCs: the map's routines and the PCs of MAME traces.
Output: build/recomp/kof98_recomp.c (ROM-derived, never in git).

With -DRECOMP_STOPCHECK every instruction first checks the bench's stop
point (recomp_stop_pc / recomp_stop_sp), so the host bench can end a run at
the exact instruction where MAME took an interrupt. With -DRECOMP_IRQCHECK
it instead records each instruction's start (R.ileft, R.ipc) and, once the
down-counter R.left reaches 0, asks the chained bench / hardware layer
whether an interrupt or the watchdog reset happens at this boundary
(tools/recomp/chain.c)."""
import argparse, json, re, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from m68k import Decoder
from m68k_cycles import cycles

M = {'b': '0xffu', 'w': '0xffffu', 'l': '0xffffffffu'}
S = {'b': '0x80u', 'w': '0x8000u', 'l': '0x80000000u'}
NB = {'b': 1, 'w': 2, 'l': 4}
RD = {'b': 'mr8', 'w': 'mr16', 'l': 'mr32'}
WR = {'b': 'mw8', 'w': 'mw16', 'l': 'mw32'}


class Space:
    """Fixed ROM 0x000000-0x0fffff, BIOS 0xc00000-0xcfffff (128 KB mirrored)."""
    def __init__(self, img, bios):
        self.img = img; self.bios = bios
    def r16(self, a):
        a &= 0xffffff
        if a < 0x100000: return self.img[a] << 8 | self.img[a + 1]
        if 0xc00000 <= a < 0xd00000:
            o = a & 0x1ffff; return self.bios[o] << 8 | self.bios[o + 1]
        raise ValueError(f'no code at {a:06X}')


class SpaceDecoder(Decoder):
    def __init__(self, space):
        self.space = space
    def r16(self, a):
        return self.space.r16(a)


class Gen:
    def __init__(self, insns):
        self.insns = insns
        self.tmp = 0

    def var(self):
        self.tmp += 1; return f't{self.tmp}'

    # ---- effective addresses -------------------------------------------------
    def ea(self, o, size, out):
        """Emit address computation (with ±An side effects); return C expr."""
        k = o[0]
        if k == 'ind': return f'R.a[{o[1]}]'
        if k in ('postinc', 'predec'):
            step = 2 if (o[1] == 7 and size == 'b') else NB[size]
            v = self.var()
            if k == 'postinc':
                out.append(f'uint32_t {v} = R.a[{o[1]}]; R.a[{o[1]}] += {step};')
            else:
                out.append(f'R.a[{o[1]}] -= {step}; uint32_t {v} = R.a[{o[1]}];')
            return v
        if k == 'disp': return f'(R.a[{o[1]}] + {o[2]}u)'
        if k in ('idx', 'pcidx'):
            x = f'R.{o[3]}[{o[4]}]'
            if not o[5]: x = f'SX16({x})'
            base = f'R.a[{o[1]}]' if k == 'idx' else f'0x{o[1]:x}u'
            v = self.var()
            out.append(f'uint32_t {v} = {base} + {o[2] & 0xffffffff:#x}u + {x};')
            return v
        if k in ('absw', 'absl', 'pcdisp'): return f'0x{o[1] & 0xffffffff:x}u'
        raise ValueError(o)

    def src(self, o, size, out):
        """Value of a source operand (fully evaluated into a temp)."""
        k = o[0]
        if k == 'd': return f'(R.d[{o[1]}] & {M[size]})'
        if k == 'a': return f'(R.a[{o[1]}] & {M[size]})'
        if k == 'imm': return f'0x{o[1] & 0xffffffff:x}u'
        a = self.ea(o, size, out)
        v = self.var(); out.append(f'uint32_t {v} = {RD[size]}({a});')
        return v

    def dst(self, o, size, out):
        """Prepare a destination; returns (read_expr, write(val) -> stmt)."""
        k = o[0]
        if k == 'd':
            n = o[1]
            if size == 'l':
                return f'R.d[{n}]', lambda val: f'R.d[{n}] = {val};'
            return f'(R.d[{n}] & {M[size]})', lambda val: f'R.d[{n}] = (R.d[{n}] & ~{M[size]}) | (({val}) & {M[size]});'
        if k == 'a':
            n = o[1]
            return f'R.a[{n}]', lambda val: f'R.a[{n}] = {val};'
        a = self.ea(o, size, out)
        av = self.var(); out.append(f'uint32_t {av} = {a};')
        if k == 'predec' and size == 'l' and self.cur_op == 'move':
            # MOVE.L to -(An): the 68000 writes the low word first
            return f'{RD[size]}({av})', lambda val: f'{{ uint32_t v_ = {val}; mw16({av} + 2, (uint16_t)v_); mw16({av}, (uint16_t)(v_ >> 16)); }}'
        return f'{RD[size]}({av})', lambda val: f'{WR[size]}({av}, {val});'

    # ---- control flow ----------------------------------------------------------
    def go(self, target, chunk):
        if target in chunk: return f'goto L_{target:06X};'
        return f'return 0x{target:x}u;'

    def idle_skip(self, i, t, chunk):
        """A wait loop of two instructions, a test of work RAM and a branch
        back to it (e.g. 0x00a142 tst.b (10117,a5) / beq.s): once the branch
        is taken and the test of the bytes as they are now gives exactly the
        flags the branch saw (they can come from before an interrupt handler
        that changed the bytes: RTE returns to the branch), every further
        iteration is the same until the poll of the next interrupt, so whole
        iterations are taken off the count as long as every instruction start
        still sees a positive count; the poll then happens at the same
        instruction and count as when every iteration runs. The extra read is
        of work RAM, which has no side effects."""
        p = self.insns.get(t)
        if t not in chunk or p is None or p.addr + p.length != i.addr: return ''
        if p.op == 'tst': o = p.ops[0]
        elif p.op == 'btst' and p.ops[0][0] == 'imm': o = p.ops[1]
        else: return ''
        if o[0] not in ('disp', 'absw', 'absl'): return ''
        base, extra = cycles(p)
        if not base or extra is not None: return ''
        per = base + 10
        sz = 'b' if p.op == 'btst' else p.size
        a = self.ea(o, sz, [])
        last = f'{a} + {NB[sz] - 1}u' if sz != 'b' else a
        if p.op == 'tst':
            same = f'((v_ & {S[sz]}) != 0) == R.n && (v_ == 0) == R.z && !R.v && !R.c'
        else:
            same = f'((v_ & {1 << (p.ops[0][1] & 7)}u) == 0) == R.z'
        return (f'if (R.left > {per} && (({a}) & 0xf00000u) == 0x100000u && (({last}) & 0xf00000u) == 0x100000u) '
                f'{{ uint32_t v_ = {RD[sz]}({a}); if ({same}) R.left -= (R.left - 1) / {per} * {per}; }} ')

    # ---- one instruction -------------------------------------------------------
    def insn(self, i, chunk):
        out = []; op = i.op; sz = i.size; nxt = i.addr + i.length
        self.cur_op = op
        ops = i.ops
        m, s = M.get(sz, ''), S.get(sz, '')
        if op in ('move', 'movea') and ops[1][0] not in ('sr', 'ccr', 'usp') and ops[0][0] not in ('sr', 'usp'):
            v = self.src(ops[0], sz, out)
            if op == 'movea':
                val = f'SX16({v})' if sz == 'w' else v
                out.append(f'R.a[{ops[1][1]}] = {val};')
            else:
                t = self.var(); out.append(f'uint32_t {t} = {v};')
                _, w = self.dst(ops[1], sz, out)
                out.append(f'f_logic({t}, {m}, {s});'); out.append(w(t))
        elif op == 'move' and ops[1][0] == 'ccr':
            v = self.src(ops[0], 'w', out); out.append(f'set_ccr({v} & 0x1f);')
        elif op == 'move' and ops[1][0] == 'sr':
            v = self.src(ops[0], 'w', out); out.append(f'set_sr({v});')
        elif op == 'move' and ops[0][0] == 'sr':
            r, w = self.dst(ops[1], 'w', out)
            if ops[1][0] != 'd': out.append(f'(void){r};')  # 68000 reads before writing
            out.append(w('get_sr()'))
        elif op == 'move' and ops[1][0] == 'usp':
            out.append(f'R.other_sp = R.a[{ops[0][1]}];')
        elif op == 'move' and ops[0][0] == 'usp':
            out.append(f'R.a[{ops[1][1]}] = R.other_sp;')
        elif op == 'moveq':
            out.append(f'R.d[{ops[1][1]}] = f_logic(0x{ops[0][1]:x}u, 0xffffffffu, 0x80000000u);')
        elif op == 'lea':
            a = self.ea(ops[0], 'l', out); out.append(f'R.a[{ops[1][1]}] = {a};')
        elif op == 'pea':
            a = self.ea(ops[0], 'l', out); t = self.var(); out.append(f'uint32_t {t} = {a};'); out.append(f'push32({t});')
        elif op == 'clr':
            r, w = self.dst(ops[0], sz, out)
            if ops[0][0] != 'd': out.append(f'(void){r};')  # 68000 CLR reads first
            out.append('R.n = 0; R.z = 1; R.v = 0; R.c = 0;'); out.append(w('0'))
        elif op == 'tst':
            v = self.src(ops[0], sz, out); out.append(f'f_logic({v}, {m}, {s});')
        elif op in ('add', 'sub', 'and', 'or', 'eor', 'addi', 'subi', 'andi', 'ori', 'eori', 'addq', 'subq') and ops[1][0] not in ('sr', 'ccr'):
            base = op.rstrip('iq') if op not in ('ori', 'eori') else op[:-1]
            if op in ('addq', 'subq') and ops[1][0] == 'a':
                sign = '+' if op == 'addq' else '-'
                out.append(f'R.a[{ops[1][1]}] {sign}= {ops[0][1]}u;')
            else:
                v = self.src(ops[0], sz, out); t = self.var(); out.append(f'uint32_t {t} = {v};')
                r, w = self.dst(ops[1], sz, out)
                d = self.var(); out.append(f'uint32_t {d} = {r};')
                if base in ('add', 'sub'):
                    out.append(w(f'f_{base}({d}, {t}, {m}, {s})'))
                else:
                    cop = {'and': '&', 'or': '|', 'eor': '^'}[base]
                    out.append(w(f'f_logic({d} {cop} {t}, {m}, {s})'))
        elif op in ('andi', 'ori', 'eori') and ops[1][0] in ('sr', 'ccr'):
            cop = {'andi': '&', 'ori': '|', 'eori': '^'}[op]
            if ops[1][0] == 'sr': out.append(f'set_sr(get_sr() {cop} 0x{ops[0][1]:x}u);')
            else: out.append(f'set_ccr((get_sr() {cop} 0x{ops[0][1]:x}u) & 0x1f);')
        elif op in ('cmp', 'cmpi'):
            v = self.src(ops[0], sz, out); t = self.var(); out.append(f'uint32_t {t} = {v};')
            d = self.src(ops[1], sz, out); out.append(f'f_cmp({d}, {t}, {m}, {s});')
        elif op == 'cmpa':
            v = self.src(ops[0], sz, out)
            if sz == 'w': v = f'SX16({v})'
            out.append(f'f_cmp(R.a[{ops[1][1]}], {v}, 0xffffffffu, 0x80000000u);')
        elif op == 'cmpm':
            a = self.src(ops[0], sz, out); t = self.var(); out.append(f'uint32_t {t} = {a};')
            b = self.src(ops[1], sz, out); out.append(f'f_cmp({b}, {t}, {m}, {s});')
        elif op in ('adda', 'suba'):
            v = self.src(ops[0], sz, out)
            if sz == 'w': v = f'SX16({v})'
            out.append(f'R.a[{ops[1][1]}] {"+" if op == "adda" else "-"}= {v};')
        elif op in ('addx', 'subx', 'abcd', 'sbcd'):
            ssz = sz
            v = self.src(ops[0], ssz, out); t = self.var(); out.append(f'uint32_t {t} = {v};')
            r, w = self.dst(ops[1], ssz, out); d = self.var(); out.append(f'uint32_t {d} = {r};')
            if op in ('addx', 'subx'): out.append(w(f'f_{op}({d}, {t}, {m}, {s})'))
            else: out.append(w(f'f_{op}({d}, {t})'))
        elif op in ('neg', 'negx', 'not', 'nbcd'):
            r, w = self.dst(ops[0], sz, out); d = self.var(); out.append(f'uint32_t {d} = {r};')
            if op == 'not': out.append(w(f'f_logic(~{d}, {m}, {s})'))
            elif op == 'nbcd': out.append(w(f'f_sbcd(0, {d})'))
            else: out.append(w(f'f_{op}({d}, {m}, {s})'))
        elif op == 'ext':
            n = ops[0][1]
            if sz == 'w': out.append(f'R.d[{n}] = (R.d[{n}] & 0xffff0000u) | f_logic(SX8(R.d[{n}]), 0xffffu, 0x8000u);')
            else: out.append(f'R.d[{n}] = f_logic(SX16(R.d[{n}]), 0xffffffffu, 0x80000000u);')
        elif op == 'swap':
            n = ops[0][1]; out.append(f'R.d[{n}] = f_logic(R.d[{n}] >> 16 | R.d[{n}] << 16, 0xffffffffu, 0x80000000u);')
        elif op == 'exg':
            a, b = ops; ra = f'R.{a[0]}[{a[1]}]'; rb = f'R.{b[0]}[{b[1]}]'
            t = self.var(); out.append(f'uint32_t {t} = {ra}; {ra} = {rb}; {rb} = {t};')
        elif op in ('mulu', 'muls'):
            v = self.src(ops[0], 'w', out); n = ops[1][1]
            out.append(f'R.left -= cyc_{op}({v});')
            if op == 'mulu': out.append(f'R.d[{n}] = f_logic(({v}) * (R.d[{n}] & 0xffffu), 0xffffffffu, 0x80000000u);')
            else: out.append(f'R.d[{n}] = f_logic((uint32_t)((int32_t)(int16_t){v} * (int32_t)(int16_t)R.d[{n}]), 0xffffffffu, 0x80000000u);')
        elif op in ('divu', 'divs'):
            v = self.src(ops[0], 'w', out); n = ops[1][1]; t = self.var()
            out.append(f'uint32_t {t} = {v};')
            out.append(f'if (!{t}) return M68K_EXC(5, 0x{nxt:x}u);')
            out.append(f'R.left -= cyc_{op}(R.d[{n}], {t});')
            if op == 'divu':
                out.append(f'{{ uint32_t q = R.d[{n}] / {t}, r = R.d[{n}] % {t};')
                out.append(f'  if (q > 0xffff) {{ R.v = 1; R.n = 1; R.c = 0; }}  /* overflow: MAME 0.264 sets N, V */')
                out.append(f'  else {{ R.d[{n}] = r << 16 | q; R.n = (q >> 15) & 1; R.z = q == 0; R.v = 0; R.c = 0; }} }}')
            else:
                out.append(f'{{ int32_t dv = (int32_t)R.d[{n}], sv = (int16_t){t};')
                out.append(f'  if (dv == INT32_MIN && sv == -1) {{ R.v = 1; R.n = 1; R.c = 0; }} else {{')
                out.append(f'  int32_t q = dv / sv, r = dv % sv;')
                out.append(f'  if (q < -32768 || q > 32767) {{ R.v = 1; R.n = 1; R.c = 0; }}')
                out.append(f'  else {{ R.d[{n}] = ((uint32_t)r & 0xffffu) << 16 | ((uint32_t)q & 0xffffu); R.n = q < 0; R.z = q == 0; R.v = 0; R.c = 0; }} }} }}')
        elif op in ('btst', 'bchg', 'bclr', 'bset'):
            if ops[0][0] == 'imm': bit = f'{ops[0][1]}u'
            else: bit = f'R.d[{ops[0][1]}]'
            if ops[1][0] == 'd':
                n = ops[1][1]; b = self.var(); out.append(f'uint32_t {b} = 1u << ({bit} & 31);')
                if op != 'btst': out.append(f'if (({bit} & 31) >= 16) R.left -= 2;')
                out.append(f'R.z = (R.d[{n}] & {b}) == 0;')
                if op == 'bchg': out.append(f'R.d[{n}] ^= {b};')
                if op == 'bclr': out.append(f'R.d[{n}] &= ~{b};')
                if op == 'bset': out.append(f'R.d[{n}] |= {b};')
            else:
                b = self.var(); out.append(f'uint32_t {b} = 1u << ({bit} & 7);')
                if op == 'btst':
                    v = self.src(ops[1], 'b', out); out.append(f'R.z = ({v} & {b}) == 0;')
                else:
                    r, w = self.dst(ops[1], 'b', out); d = self.var(); out.append(f'uint32_t {d} = {r};')
                    out.append(f'R.z = ({d} & {b}) == 0;')
                    e = {'bchg': f'{d} ^ {b}', 'bclr': f'{d} & ~{b}', 'bset': f'{d} | {b}'}[op]
                    out.append(w(e))
        elif op.startswith('s') and i.cc is not None and op[1:] in ('t', 'f', 'hi', 'ls', 'cc', 'cs', 'ne', 'eq', 'vc', 'vs', 'pl', 'mi', 'ge', 'lt', 'gt', 'le'):
            r, w = self.dst(ops[0], 'b', out)
            if ops[0][0] != 'd': out.append(f'(void){r};')  # 68000 Scc reads first
            else: out.append(f'if (cond({i.cc})) R.left -= 2;')
            out.append(w(f'cond({i.cc}) ? 0xffu : 0u'))
        elif i.flow == 'dbcc':
            n = ops[0][1]
            out.append(f'if (!cond({i.cc})) {{ uint32_t w_ = (R.d[{n}] - 1) & 0xffffu; R.d[{n}] = (R.d[{n}] & 0xffff0000u) | w_;')
            out.append(f'  if (w_ != 0xffffu) {{ R.left -= 10; {self.go(i.targets[0], chunk)} }}')
            out.append('  R.left -= 14; } else R.left -= 12;')
        elif op in ('bra', 'bsr') or i.flow == 'cond':
            t = i.targets[0]
            if op == 'bsr': out.append(f'push32(0x{nxt:x}u);')
            if i.flow == 'cond':
                out.append(f'if (cond({i.cc})) {{ R.left -= 10; {self.idle_skip(i, t, chunk)}{self.go(t, chunk)} }}')
                out.append(f'R.left -= {8 if i.size == "s" else 12};')
            else: out.append(self.go(t, chunk))
        elif op in ('jmp', 'jsr'):
            a = self.ea(ops[0], 'l', out)
            t = self.var(); out.append(f'uint32_t {t} = {a};')
            if op == 'jsr': out.append(f'push32(0x{nxt:x}u);')
            if i.targets: out.append(self.go(i.targets[0], chunk))
            else: out.append(f'return {t} & 0xffffffu;')
        elif op == 'rts':
            out.append('return pop32() & 0xffffffu;')
        elif op == 'rte':
            out.append('{ uint32_t sr_ = pop16(); uint32_t pc_ = pop32(); set_sr(sr_); return pc_ & 0xffffffu; }')
        elif op == 'rtr':
            out.append('{ uint32_t ccr_ = pop16(); uint32_t pc_ = pop32(); set_ccr(ccr_ & 0x1f); return pc_ & 0xffffffu; }')
        elif op == 'link':
            n = ops[0][1]; out.append(f'push32(R.a[{n}]); R.a[{n}] = R.a[7]; R.a[7] += {ops[1][1]}u;')
        elif op == 'unlk':
            n = ops[0][1]; out.append(f'R.a[7] = R.a[{n}]; R.a[{n}] = pop32();')
        elif op == 'movem':
            n = NB[sz]
            if ops[0][0] == 'regs':
                mask, o = ops[0][1], ops[1]
                regs = [i_ for i_ in range(16) if mask >> i_ & 1]
                if o[0] == 'predec':
                    a = self.var(); out.append(f'uint32_t {a} = R.a[{o[1]}];')
                    for r in reversed(regs):
                        reg = f'R.{"da"[r >> 3]}[{r & 7}]'
                        if sz == 'l':   # 68000: low word first (seen in MAME 0.264 bus logs)
                            out.append(f'{a} -= 4; mw16({a} + 2, (uint16_t){reg}); mw16({a}, (uint16_t)({reg} >> 16));')
                        else:
                            out.append(f'{a} -= 2; mw16({a}, (uint16_t){reg});')
                    out.append(f'R.a[{o[1]}] = {a};')
                else:
                    e = self.ea(o, sz, out); a = self.var(); out.append(f'uint32_t {a} = {e};')
                    for r in regs:
                        reg = f'R.{"da"[r >> 3]}[{r & 7}]'
                        out.append(f'{WR[sz]}({a}, {reg}); {a} += {n};')
            else:
                o, mask = ops[0], ops[1][1]
                regs = [i_ for i_ in range(16) if mask >> i_ & 1]
                if o[0] == 'postinc':
                    a = self.var(); out.append(f'uint32_t {a} = R.a[{o[1]}];')
                else:
                    e = self.ea(o, sz, out); a = self.var(); out.append(f'uint32_t {a} = {e};')
                for r in regs:
                    reg = f'R.{"da"[r >> 3]}[{r & 7}]'
                    val = f'SX16(mr16({a}))' if sz == 'w' else f'mr32({a})'
                    out.append(f'{reg} = {val}; {a} += {n};')
                # the 68000 reads one more word after the last one (MAME 0.264 m68000-sdf.cpp movem_*_list: ldmr2 /
                # ldmr5 read the next word before the end test), an access of the bus like the others
                out.append(f'(void)mr16({a});')
                if o[0] == 'postinc': out.append(f'R.a[{o[1]}] = {a};')
        elif op == 'movep':
            if ops[0][0] == 'd':
                dn, (_, an, disp) = ops[0][1], ops[1]
                a = self.var(); out.append(f'uint32_t {a} = R.a[{an}] + {disp}u;')
                shifts = [24, 16, 8, 0] if sz == 'l' else [8, 0]
                for k, sh in enumerate(shifts): out.append(f'mw8({a} + {2 * k}, (uint8_t)(R.d[{dn}] >> {sh}));')
            else:
                (_, an, disp), dn = ops[0], ops[1][1]
                a = self.var(); out.append(f'uint32_t {a} = R.a[{an}] + {disp}u;')
                if sz == 'l':
                    out.append(f'R.d[{dn}] = (uint32_t)mr8({a}) << 24 | (uint32_t)mr8({a} + 2) << 16 | (uint32_t)mr8({a} + 4) << 8 | mr8({a} + 6);')
                else:
                    out.append(f'R.d[{dn}] = (R.d[{dn}] & 0xffff0000u) | (uint32_t)mr8({a}) << 8 | mr8({a} + 2);')
        elif op == 'tas':
            r, w = self.dst(ops[0], 'b', out); d = self.var(); out.append(f'uint32_t {d} = {r};')
            out.append(f'f_logic({d}, 0xffu, 0x80u);'); out.append(w(f'{d} | 0x80u'))
        elif op == 'chk':
            v = self.src(ops[0], 'w', out); n = ops[1][1]
            out.append(f'if ((int16_t)R.d[{n}] < 0 || (int16_t)R.d[{n}] > (int16_t){v}) return M68K_EXC(6, 0x{nxt:x}u);')
        elif op[:2] in ('as', 'ls', 'ro') and op[-1] in 'lr' and op not in ('rol_',):
            kind = op
            if len(ops) == 1:   # memory, one bit
                r, w = self.dst(ops[0], 'w', out); d = self.var(); out.append(f'uint32_t {d} = {r};')
                out.append(w(f'f_{kind}({d}, 1, 0xffffu, 0x8000u)'))
            else:
                cnt = f'{ops[0][1]}u' if ops[0][0] == 'imm' else f'(R.d[{ops[0][1]}] & 63)'
                if ops[0][0] != 'imm': out.append(f'R.left -= 2 * {cnt};')
                r, w = self.dst(ops[1], sz, out)
                out.append(w(f'f_{kind}({r}, {cnt}, {m}, {s})'))
        elif op == 'trap':
            out.append(f'return M68K_EXC({32 + ops[0][1]}, 0x{nxt:x}u);')
        elif op == 'trapv':
            out.append(f'if (R.v) return M68K_EXC(7, 0x{nxt:x}u);')
        elif op == 'stop':
            out.append(f'set_sr(0x{ops[0][1]:x}u); R.stopped = 1; R.pc = 0x{nxt:x}u; return PC_STOP;')
        elif op == 'reset':
            out.append('m68k_reset_instruction();')
        elif op == 'nop':
            pass
        elif op in ('illegal', 'linea', 'linef'):
            vec = {'illegal': 4, 'linea': 10, 'linef': 11}[op]
            out.append(f'return M68K_EXC({vec}, 0x{i.addr:x}u);')
        else:
            raise NotImplementedError(f'{i.addr:06X} {i.text()}')
        base, _ = cycles(i)
        if base is None: raise NotImplementedError(f'{i.addr:06X} {i.text()}: no timing')
        if base: out.insert(0, f'R.left -= {base};')
        return out


def closure(dec, seeds):
    insns = {}
    work = list(seeds)
    while work:
        a = work.pop()
        while a not in insns:
            try:
                i = dec.decode(a)
            except ValueError:
                break
            insns[a] = i
            for t in i.targets:
                if t not in insns: work.append(t)
            if i.flow in ('jump', 'ret', 'ijump', 'stop', 'illegal') or i.op in ('linea', 'linef'):
                break
            a += i.length
    return insns


def static_entries(dec, insns):
    """--static: more entries from the code itself, beyond the traces: every
    even cartridge or BIOS address that a translated instruction carries as a
    long immediate (move.l #routine,(a4): a continuation stored for later) or
    as the absolute / PC-relative operand of LEA, PEA, JMP, JSR or MOVE, and
    what is reached from it, until nothing new comes in. A candidate whose
    code meets an illegal or line A/F word (data, most likely) or would
    overlap an instruction already there at another alignment is left out:
    every PC keeps one decode, and if the code does run there it is the
    interpreter's (m68k_interp.h). Code that never runs costs only size.
    Returns the instructions added (they get chunks of their own)."""
    def code(a): return (a < 0x100000 or 0xc00000 <= a < 0xd00000) and not a & 1
    occ = {}
    for k, v in insns.items():
        for b in range(k, k + v.length): occ[b] = k
    added = set()
    while True:
        cs = set()
        for x, i in insns.items():
            for o in i.ops:
                if o[0] == 'imm' and i.size == 'l' and code(o[1]): cs.add(o[1])
                if o[0] in ('absl', 'pcdisp') and i.op in ('lea', 'pea', 'jmp', 'jsr', 'move', 'movea') and code(o[1] & 0xffffff):
                    cs.add(o[1] & 0xffffff)
        acc = 0
        for s in sorted(cs - set(insns)):
            if s in insns: continue
            new = {k: v for k, v in closure(dec, {s}).items() if k not in insns}
            if any(v.op in ('illegal', 'linea', 'linef') for v in new.values()): continue
            if any(b in occ for k, v in new.items() for b in range(k, k + v.length)): continue
            for k, v in new.items():
                for b in range(k, k + v.length): occ[b] = k
            insns.update(new); added.update(new); acc += 1
        if not acc: return added


def ram_variants(img):
    """Code the game builds in work RAM at 0x10fc00 from the ROM, with the
    transformations of the game's own copy loops (docs/CPU.md):
      0x0008bc: copies words from 0x0008d0 up to and including 0x4e75 (RTS)
      0x0f6282: copies words from 0x0f6330 rotated left by 2 (ROL.W #2) up to
                and including the first zero result
    and at 0x100000:
      0x000824: copies 0x829 words (DBF from 0x828) from 0x000924 and calls it
      0x0f6204: the same from 0x0f6304 (LEA ($fe,pc))
    recomp_step only runs a variant when work RAM holds exactly its bytes."""
    out = []
    w = bytearray(); a = 0x8d0
    while True:
        x = img[a:a + 2]; w += x; a += 2
        if x == b'\x4e\x75': break
    out.append(('ram8d0', 0x10fc00, bytes(w)))
    w = bytearray(); a = 0xf6330
    while True:
        x = int.from_bytes(img[a:a + 2], 'big'); a += 2
        x = ((x << 2) | (x >> 14)) & 0xffff
        w += x.to_bytes(2, 'big')
        if x == 0: break
    out.append(('ramf6330', 0x10fc00, bytes(w)))
    out.append(('ram924', 0x100000, img[0x924:0x924 + 0x829 * 2]))
    out.append(('ramf6304', 0x100000, img[0xf6304:0xf6304 + 0x829 * 2]))
    return out


def dispatch(addrs, offs_name=None):
    """Entry of a chunk function at any of its instructions: the offsets
    from the first one (sorted, 16 bits) and the label addresses (GCC's
    labels as values), searched by recomp_find; smaller than a switch. The
    caller can give the index k_ (recomp_step's cache, a direct chain); -1:
    looked up. offs_name: the offsets are that file-scope array (recomp_step
    reads them too)."""
    b = addrs[0]
    offs = ([f'  static const uint16_t *const offs_ = {offs_name};'] if offs_name else
            [f'  static const uint16_t offs_[{len(addrs)}] = {{' + ','.join(str(x - b) for x in addrs) + '};'])
    return offs + [
            f'  static const void *const labs_[{len(addrs)}] = {{' + ','.join(f'&&L_{x:06X}' for x in addrs) + '};',
            '  CHK_DECL',
            f'dispatch_: {{ if (k_ < 0) k_ = recomp_find(offs_, {len(addrs)}, pc - 0x{b:x}u);',
            '    if (k_ < 0) { R.pc = pc; return PC_FAULT; }  /* not an instruction start */',
            '    goto *labs_[k_]; }']


FLAG_KILLERS = {'moveq', 'tst', 'clr', 'cmp', 'cmpi', 'cmpa', 'cmpm', 'not', 'ext', 'swap'}


def lazy_flags(ch, insns, codes):
    """MOVEs whose N, Z, V, C the next instruction of the chunk overwrites
    without reading them and with nothing in between that can see them (no
    exception, no flag read; the next instruction is not a branch target, so
    it is only reached from the MOVE or by entering the chunk there). The
    MOVE keeps its result (LZ_SET); the next instruction's poll works the
    flags out (CHKL). Returns {next instruction: (move, mask, sign)}."""
    gotos = set()
    for c in codes.values():
        if not isinstance(c, NotImplementedError):
            for l in c: gotos.update(int(t, 16) for t in re.findall(r'goto L_([0-9A-F]{6})', l))
    def plain_move(i):
        return i.op == 'move' and i.ops[1][0] not in ('sr', 'ccr', 'usp', 'a') and i.ops[0][0] not in ('sr', 'usp')
    def kills(i):
        if plain_move(i): return True
        if i.op in ('and', 'or', 'eor', 'andi', 'ori', 'eori'): return i.ops[1][0] not in ('sr', 'ccr')
        return i.op in FLAG_KILLERS
    out = {}
    cs = set(ch)
    for x in ch:
        i = insns[x]; j = x + i.length
        if not plain_move(i) or j not in cs or j in gotos or not kills(insns[j]): continue
        if isinstance(codes[x], NotImplementedError) or isinstance(codes[j], NotImplementedError): continue
        m, s = M[i.size], S[i.size]
        k = [n for n, l in enumerate(codes[x]) if re.fullmatch(r'f_logic\((t\d+), ' + re.escape(f'{m}, {s}') + r'\);', l)]
        if len(k) != 1: continue
        t = re.fullmatch(r'f_logic\((t\d+), .*', codes[x][k[0]]).group(1)
        codes[x][k[0]] = f'LZ_SET({t}, {m}, {s})'
        out[j] = (x, m, s)
    return out


NO_FALL = ('jump', 'ret', 'ijump', 'call', 'icall')
CHUNK_GAP = 0x100


ISLAND = 8


def islands(insns, hot):
    """Cold instructions (hot(x) false) in a run of at most ISLAND between
    hot ones of the same stretch of code (consecutive, or across the gaps
    chunks_of crosses): they go in the hot chunk with them, so that a hot
    loop that branches around them stays one C function. Returns the set."""
    out = set(); xs = sorted(insns); run = []; seen_hot = False
    for n, x in enumerate(xs):
        if n and not joins(insns, xs[n - 1], x): run = []; seen_hot = False
        if hot(x):
            if seen_hot and len(run) <= ISLAND: out.update(run)
            run = []; seen_hot = True
        else: run.append(x)
    return out


def joins(insns, p, a):
    e = p + insns[p].length
    return e == a or (insns[p].flow in NO_FALL and e < a < e + CHUNK_GAP)


def chunks_of(addrs, insns, maxn=300, key=lambda a: 0):
    """Runs of instructions, at most maxn, cut where key changes. A run goes
    on across untranslated bytes (less than CHUNK_GAP) after an instruction
    that never falls through (BRA, JMP, RTS, BSR, JSR: the generated code
    leaves it with a goto, a return or a chain, never by the next label):
    a loop whose body jumps over code the traces never ran stays in one C
    function (no chunk exit and entry per turn). Same code, same order."""
    out, cur = [], []
    for a in sorted(addrs):
        if cur and (not joins(insns, cur[-1], a) or len(cur) >= maxn or key(a) != key(cur[-1])):
            out.append(cur); cur = []
        cur.append(a)
    if cur: out.append(cur)
    return out


def plan_overlays(chs, insns, profiles, limit, nwin):
    """Overlay groups of the cold chunks chs (lists of instruction
    addresses) and the window of each group: {first address: group}, [window].
    From the host profiles (one set of PCs per interrupt): class 0, the
    chunks run in some profile from its FROM interrupt on (the steady part
    the windows must hold); class 1, run somewhere else in the profiles;
    class 2, never run there. Groups are filled in that order, then by first
    use over the profiles one after the other, then by address, with at most
    limit 68000 instructions and never across classes. Class 0 groups take the
    windows in turn; every other group goes to the window whose groups run
    in the fewest of the same interrupts (then the least used, the emptiest).
    Without profiles: address order and windows in turn, as before."""
    owner = {x: ch[0] for ch in chs for x in ch}
    size = {ch[0]: len(ch) for ch in chs}
    first, steady, frames = {}, set(), []
    t = 0
    for spec in profiles:
        path, _, frm = str(spec).partition(':')
        frm = int(frm) if frm else None
        for line in open(path):
            d = json.loads(line)
            cs = {owner[x] for x in d['pcs'] if x in owner}
            for c in sorted(cs):
                first.setdefault(c, t)
                if frm is not None and d['frame'] >= frm: steady.add(c)
            frames.append(cs); t += 1
    key = lambda c: (0 if c in steady else 1 if c in first else 2, first.get(c, 0), c)
    gs, cur, n = [], [], 0
    for c in sorted(size, key=key):
        if cur and (n + size[c] > limit or key(c)[0] != key(cur[-1])[0]): gs.append(cur); cur, n = [], 0
        cur.append(c); n += size[c]
    if cur: gs.append(cur)
    gof = {c: g for g, cs in enumerate(gs) for c in cs}
    use = [0] * len(gs); co = {}
    for cs in frames:
        gg = sorted({gof[c] for c in cs})
        for i, x in enumerate(gg):
            use[x] += 1
            for y in gg[i + 1:]: co[x, y] = co.get((x, y), 0) + 1
    win = [0] * len(gs); members = [[] for _ in range(nwin)]
    ns = sum(1 for cs in gs if cs[0] in steady)
    for g in range(ns): win[g] = g % nwin; members[g % nwin].append(g)
    for g in sorted(range(ns, len(gs)), key=lambda g: (-use[g], g)):
        w = min(range(nwin), key=lambda w: (sum(co.get((min(g, h), max(g, h)), 0) for h in members[w]),
                                             sum(use[h] for h in members[w]), len(members[w]), w))
        win[g] = w; members[w].append(g)
    return gof, win


def write_overlays(d, preamble, groups, gbody, windows, nwin):
    """One C file per group of cold chunks: the chunks and ovl_NNN_entry(pc),
    first in its image (section .text.ovlentry), which finds the chunk of pc.
    recomp_find is the main program's (RECOMP_FIND_EXTERN)."""
    d.mkdir(parents=True, exist_ok=True)
    for f in d.glob('ovl_*.c'): f.unlink()
    pre = list(preamble)
    pre.insert(pre.index('#include "m68k_rt.h"') + 1, '#define RECOMP_FIND_EXTERN')
    for g, chs in enumerate(groups):
        out = pre + gbody[g]
        out.append('static const struct { uint32_t lo, hi; uint32_t (*fn)(uint32_t, int); } ochunks[] = {')
        for lo, hi, name in chs: out.append(f'  {{0x{lo:x}u, 0x{hi:x}u, {name}}},')
        out.append('};')
        out.append(f'uint32_t ovl_{g:03d}_entry(uint32_t pc) __attribute__((section(".text.ovlentry")));')
        out.append(f'uint32_t ovl_{g:03d}_entry(uint32_t pc) {{')
        out.append('  int lo = 0, hi = (int)(sizeof ochunks / sizeof ochunks[0]) - 1;')
        out.append('  while (lo <= hi) { int mid = (lo + hi) / 2;')
        out.append('    if (pc < ochunks[mid].lo) hi = mid - 1; else if (pc >= ochunks[mid].hi) lo = mid + 1; else return ochunks[mid].fn(pc, -1); }')
        out.append('  R.pc = pc; return PC_FAULT;')
        out.append('}')
        (d / f'ovl_{g:03d}.c').write_text('\n'.join(out) + '\n')
    # for hosts that link every group (tools/recomp/ovl_host.c)
    (d / 'entries.inc').write_text(''.join(f'uint32_t ovl_{g:03d}_entry(uint32_t pc);\n' for g in range(len(groups)))
                                  + 'static uint32_t (*const ovl_entries[])(uint32_t) = {'
                                  + ','.join(f'ovl_{g:03d}_entry' for g in range(len(groups))) + '};\n'
                                  + f'#define RECOMP_OVL_WINDOWS {nwin}\n'
                                  + 'static const unsigned char ovl_window[] = {' + ','.join(map(str, windows)) + '};\n')
    # group, window, first and last chunk, chunks (tools/link_cpu_overlays.py reads the window)
    (d / 'groups.txt').write_text(''.join(f'{g} {windows[g]} {chs[0][0]:x} {chs[-1][1]:x} {len(chs)}\n' for g, chs in enumerate(groups)))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--image', type=Path, default=Path('build/prog/p68k.bin'))
    ap.add_argument('--bios', type=Path, default=Path('build/rom/sp-s2.sp1'))
    ap.add_argument('--trace', type=Path, nargs='*', default=[], action='extend')
    ap.add_argument('--cover', type=Path, nargs='*', default=[], action='extend',
                    help='more traces, for the code to translate only (not for --hot)')
    ap.add_argument('--seeds', default='', help='extra hex PCs, comma separated')
    ap.add_argument('--out', type=Path, default=Path('build/recomp/kof98_recomp.c'))
    ap.add_argument('--static', action='store_true',
                    help='also translate the code reached from long immediates and absolute operands (static_entries)')
    ap.add_argument('--sample', type=int, default=0, help='emit only every Nth chunk (code-size experiments)')
    ap.add_argument('--ovl-dir', type=Path, help='with --hot: write the cold chunks as overlays, one C file per '
                    'group (ovl_NNN.c) in this directory (docs/CPU.md, "Superposiciones")')
    ap.add_argument('--ovl-insns', type=int, default=200, help='68000 instructions per overlay group at most')
    ap.add_argument('--ovl-windows', type=int, default=16, help='overlay windows on the N64 (CPU_OVL_WINDOWS)')
    ap.add_argument('--profile', nargs='*', default=[], metavar='FILE[:FROM]',
                    help='host profiles (tools/recomp/hwchain.c HWCHAIN_PROFILE) for the overlay groups and windows: '
                         'the cold chunks run in a FILE\'s interrupts from FROM on are grouped first and get windows '
                         'of their own; the others are grouped by first use and placed by co-occurrence')
    ap.add_argument('--hot', type=float, default=0.0,
                    help='put a chunk in .text unless no instruction of it ran in this fraction of the traces\' frames '
                         '(e.g. 0.01); the others go to section .text.cold68k (code that can be paged from the cartridge)')
    a = ap.parse_args()
    img = a.image.read_bytes()[:0x100000]
    braw = a.bios.read_bytes()
    bios = bytearray(len(braw)); bios[0::2] = braw[1::2]; bios[1::2] = braw[0::2]   # word-swapped file
    dec = SpaceDecoder(Space(img, bytes(bios)))
    seeds = set()
    freq = {}                                  # PC -> highest fraction of frames it ran in, over the traces
    ram_edges = set()                          # indirect jumps into work RAM seen in the traces (from, to)
    for p in a.trace + a.cover:
        cnt, nf = {}, 0
        for line in open(p) if p in a.trace else ():
            d = json.loads(line)
            if 'pcs' in d:
                nf += 1
                for x in set(d['pcs']): cnt[x] = cnt.get(x, 0) + 1
        for x, c in cnt.items(): freq[x] = max(freq.get(x, 0.0), c / max(nf, 1))
        for line in open(p):
            d = json.loads(line)
            if 'pcs' in d: seeds.update(x for x in d['pcs'] if x < 0x100000 or 0xc00000 <= x < 0xd00000)
            if 'edges' in d: seeds.update(t for _, t, _ in d['edges'] if t < 0x100000 or 0xc00000 <= t < 0xd00000)
            if 'edges' in d: ram_edges.update((f, t) for f, t, _ in d['edges'] if 0x100000 <= t < 0x110000)
    seeds.update(int(x, 16) for x in a.seeds.split(',') if x)
    insns = closure(dec, seeds)
    stat = static_entries(dec, insns) if a.static else set()
    if a.static: print(f'--static: {len(stat)} instructions beyond the traces, {len(insns)} in all')
    g = Gen(insns)
    body = ['/* Generated by tools/recomp68k.py from the user\'s kof98 ROM: never in git. */',
            '#include <stdint.h>', '#include "m68k_rt.h"',
            '/* the 68000 interpreter (m68k_interp.h) runs what was not translated; an',
            ' * exception the code raises and a failed poll end the run as before */',
            '#if defined(RECOMP_IRQCHECK) && !defined(RECOMP_NO_INTERP)',
            '#define RECOMP_INTERP 1',
            'extern int m68k_exc_raised;',
            '#define M68K_EXC(v, p) (m68k_exc_raised = 1, m68k_exception((v), (p)))',
            '#define RECOMP_FATAL m68k_exc_raised = 1;',
            '#else',
            '#define M68K_EXC(v, p) m68k_exception((v), (p))',
            '#define RECOMP_FATAL',
            '#endif',
            '#ifdef RECOMP_STOPCHECK', 'extern uint32_t recomp_stop_pc, recomp_stop_sp; int recomp_stop_hit(void);',
            '#define CHK(pc) if ((pc) == recomp_stop_pc && R.a[7] == recomp_stop_sp && recomp_stop_hit()) return (pc);',
            '#elif defined(RECOMP_IRQCHECK)',
            'int recomp_irq_poll(uint32_t pc);',
            '/* one poll site per chunk (CHK_POLL): the check itself is a branch on the',
            ' * down-counter; a poll that lets the code go on re-arms in the future */',
            '#ifdef RECOMP_PROFILE  /* host profile: every instruction start (tools/recomp/hwchain.c HWCHAIN_PROFILE) */',
            'void recomp_prof(uint32_t pc);', '#define PROF_(pc) recomp_prof(pc);', '#else', '#define PROF_(pc)', '#endif',
            '#define CHK(pc) PROF_(pc) if (R.left <= 0) { npc_ = (pc); goto poll_; } R.ipc = (pc); R.ileft = R.left;',
            '#define CHK_POLL poll_: if (recomp_irq_poll(npc_)) return npc_; if (R.left <= 0) { R.pc = npc_; RECOMP_FATAL return PC_FAULT; } pc = npc_; k_ = -1; goto dispatch_;',
            '#define CHK_DECL uint32_t npc_; lz_m = 0;',
            '/* MOVE whose flags the next instruction overwrites without reading them',
            ' * (lazy_flags): the MOVE keeps its result and size (LZ_SET) and the flags',
            ' * are only worked out if that instruction polls (an interrupt pushes SR).',
            ' * lz_m is cleared on entry to the chunk, so a poll there after entering',
            ' * from outside keeps SR as it is. */',
            'static uint32_t lz_v, lz_m;',
            '#define LZ_SET(t, m, s) lz_v = (t); lz_m = (m);',
            '#define CHKL(pc) PROF_(pc) if (R.left <= 0) { npc_ = (pc); goto pollz_; } R.ipc = (pc); R.ileft = R.left;',
            '#define CHK_POLLZ pollz_: if (lz_m) f_logic(lz_v, lz_m, (lz_m >> 1) + 1u);',
            '#else', '#define CHK(pc)', '#define CHK_POLL', '#define CHK_DECL', '#endif',
            '#ifndef CHKL', '#define LZ_SET(t, m, s) f_logic(t, m, s);', '#define CHKL(pc) CHK(pc)', '#define CHK_POLLZ', '#endif',
            '/* index of off in the sorted offs[0..n-1], -1 if absent; the last',
            ' * answers are remembered (pure lookup; RECOMP_FIND_GLOBAL: one copy for the',
            ' * overlays too, emptied when an overlay replaces another in a window, whose',
            ' * tables then sit at the same addresses) */',
            '#ifdef RECOMP_FIND_EXTERN',
            'int recomp_find(const uint16_t *offs, int n, uint32_t off);',
            '#else',
            '#ifdef RECOMP_FIND_GLOBAL',
            '#define RECOMP_FIND_LINK',
            '#else',
            '#define RECOMP_FIND_LINK static',
            '#endif',
            'static struct { const uint16_t *t; uint32_t off; int k; } recomp_find_seen[1024];',
            '#ifdef RECOMP_FIND_GLOBAL',
            'void recomp_find_flush(void) { for (int i = 0; i < 1024; i++) recomp_find_seen[i].t = 0; }',
            '#endif',
            'RECOMP_FIND_LINK int recomp_find(const uint16_t *offs, int n, uint32_t off) {',
            '  #define seen recomp_find_seen',
            '  unsigned h = ((unsigned)(uintptr_t)offs ^ off * 0x9e5u) & 1023u;',
            '  if (seen[h].t == offs && seen[h].off == off) return seen[h].k;',
            '  int lo = 0, hi = n - 1;',
            '  while (lo <= hi) { int mid = (lo + hi) >> 1; if (offs[mid] == off) { seen[h].t = offs; seen[h].off = off; seen[h].k = mid; return mid; } if (offs[mid] < off) lo = mid + 1; else hi = mid - 1; }',
            '  return -1;',
            '  #undef seen',
            '}',
            '#endif',
            '#ifdef RECOMP_STOPCHECK', '#define CHK_DECL', '#define CHK_POLL', '#endif',
            '/* a chunk ending in a jump to a known instruction of another resident hot',
            ' * chunk calls it directly (a tail call: no dispatch, no lookup); where the',
            ' * compiler cannot promise the tail call, the PC goes back to recomp_step */',
            '#if defined(__GNUC__) && __GNUC__ >= 15 && !defined(RECOMP_NO_CHAIN)',
            '#define CHAIN(f, t, k) __attribute__((musttail)) return f(t, k);',
            '#elif defined(RECOMP_CHAIN_HOST) && !defined(RECOMP_NO_CHAIN)  /* host, with -foptimize-sibling-calls */',
            '#define CHAIN(f, t, k) return f(t, k);',
            '#else',
            '#define CHAIN(f, t, k) return t;',
            '#endif',
            '/* cold chunks (--hot): their own section (code that can be paged from the',
            ' * cartridge); -DRECOMP_COLD_OS: optimised for size in a file built for speed',
            ' * (in ares, attract / BIOS start: -O2 with Os cold chunks 14.3-14.8 / 30 ms,',
            ' * all -O2 13.2-13.8 / 20.8 ms, all -Os 15.9 / 21.5 ms) */',
            '#ifdef RECOMP_COLD_OS',
            '#define COLD68K __attribute__((section(".text.cold68k"), optimize("Os")))',
            '#else',
            '#define COLD68K __attribute__((section(".text.cold68k")))',
            '#endif']
    preamble = list(body)
    body += ['/* a hot chunk\'s RTS or computed JMP: a one-entry cache per site of the',
             ' * target\'s chunk function and entry index (recomp_lookup, pure), then a',
             ' * direct tail call as CHAIN; work RAM and unknown PCs go back to recomp_step */',
             'typedef uint32_t (*recomp_fn_t)(uint32_t, int);',
             'static recomp_fn_t recomp_lookup(uint32_t pc, int *kp);',
             '#if ((defined(__GNUC__) && __GNUC__ >= 15) || defined(RECOMP_CHAIN_HOST)) && !defined(RECOMP_NO_CHAIN) && !defined(RECOMP_STOPCHECK)',
             '#define RET_DYN(e) { uint32_t t_ = (e); static uint32_t dp_; static int dk_; static recomp_fn_t df_; \\',
             '  if (dp_ != t_ + 1) { int k2_; recomp_fn_t f2_ = recomp_lookup(t_, &k2_); if (!f2_) return t_; df_ = f2_; dk_ = k2_; dp_ = t_ + 1; } \\',
             '  CHAIN(df_, t_, dk_) }',
             '#else',
             '#define RET_DYN(e) return (e);',
             '#endif']
    if a.ovl_dir: body.insert(body.index('#include "m68k_rt.h"') + 1, '#define RECOMP_FIND_GLOBAL')
    groups, gbody, gsize = [], {}, 0
    table = []
    unsupported = 0; nhot = 0
    # chunks never mix traced code with code only --static reached (which
    # has never been seen running: its own overlay groups, never loaded
    # with the code the profiles place)
    absorb = islands(insns, lambda x: freq.get(x, 0.0) >= a.hot) if a.hot else set()
    if a.hot: print(f'--hot: {len(absorb)} instructions of short cold runs inside hot code made hot')
    hotf = lambda x: freq.get(x, 0.0) >= a.hot or x in absorb
    hotkey = (lambda x: (hotf(x), x in stat and x not in absorb)) if a.hot else (lambda x: x in stat)
    allch = chunks_of(insns.keys(), insns, key=hotkey)
    is_hot = lambda ch: not a.hot or any(hotf(x) for x in ch)
    if a.ovl_dir:
        gplan, windows = plan_overlays([ch for ch in allch if not is_hot(ch)], insns, a.profile, a.ovl_insns, a.ovl_windows)
        groups = [[] for _ in windows]
    # the resident hot chunks' instructions, for direct chaining: pc -> (chunk, index)
    entry = {}
    for k_, ch in enumerate(allch):
        if a.sample and k_ % a.sample: continue
        if is_hot(ch):
            for j, x in enumerate(ch): entry[x] = (f'c_{ch[0]:06X}', j)
    def chain(l):
        def rep(m):
            t = int(m.group(1), 16)
            if t not in entry: return m.group(0)
            return f'CHAIN({entry[t][0]}, 0x{t:x}u, {entry[t][1]})'
        return re.sub(r'return 0x([0-9a-f]+)u;', rep, l)
    protos = sorted({v[0] for v in entry.values()})
    protos_set = set(protos)
    body.extend(f'static uint32_t {n}(uint32_t pc, int k_);' for n in protos)
    for k_, ch in enumerate(allch):
        if a.sample and k_ % a.sample: continue
        cs = set(ch)
        name = f'c_{ch[0]:06X}'
        table.append((ch[0], ch[-1] + insns[ch[-1]].length, name))
        hot = is_hot(ch)
        nhot += len(ch) if hot else 0
        out_ = body
        if a.ovl_dir and not hot:
            gi = gplan[ch[0]]
            groups[gi].append((ch[0], ch[-1] + insns[ch[-1]].length, name))
            table[-1] = (ch[0], ch[-1] + insns[ch[-1]].length, f'ovl_stub_{gi:03d}')
            out_ = gbody.setdefault(gi, [])
        body_ = body; body = out_
        if name in protos_set:
            body.append(f'static const uint16_t offs_{name}[{len(ch)}] = {{' + ','.join(str(x - ch[0]) for x in ch) + '};')
        body.append(f'static uint32_t {name}(uint32_t pc, int k_){"" if hot or a.ovl_dir else " COLD68K"};')
        body.append(f'static uint32_t {name}(uint32_t pc, int k_) {{')
        body.extend(dispatch(ch, f'offs_{name}' if name in protos_set else None))
        codes = {}
        for x in ch:
            try: codes[x] = g.insn(insns[x], cs)
            except NotImplementedError as e: codes[x] = e
        lazy = lazy_flags(ch, insns, codes)
        for x in ch:
            i = insns[x]
            chk = f'CHKL(0x{x:x}u)' if x in lazy else f'CHK(0x{x:x}u)'
            body.append(f'L_{x:06X}: {chk} {{ /* {i.text()} */')
            code = codes[x]
            if isinstance(code, NotImplementedError):
                unsupported += 1
                body.append(f'  R.pc = 0x{x:x}u; return PC_FAULT; /* not translated: {code} */')
            else:
                if hot and a.hot: code = [l.replace('f_logic(', 'f_logic_i(') for l in code]   # inline in hot code
                if hot: code = [chain(l) for l in code]
                if hot: code = [re.sub(r'^return (pop32\(\)|t\d+) & 0xffffffu;$', r'RET_DYN(\1 & 0xffffffu)', l) for l in code]
                body.extend('  ' + l for l in code)
            body.append('}')
        last = insns[ch[-1]]
        fall = f'return 0x{last.addr + last.length:x}u;'
        body.append(f'  {chain(fall) if hot else fall}\n{"  CHK_POLLZ" + chr(10) if lazy else ""}  CHK_POLL\n}}')
        body = body_
    if a.ovl_dir:
        write_overlays(a.ovl_dir, preamble, groups, gbody, windows, a.ovl_windows)
        body.append('/* cold chunks: overlays (recomp_ovl_call loads group g and calls its entry) */')
        body.append('uint32_t recomp_ovl_call(int g, uint32_t pc);')
        for gi in range(len(groups)):
            body.append(f'static uint32_t ovl_stub_{gi:03d}(uint32_t pc, int k_) {{ (void)k_; return recomp_ovl_call({gi}, pc); }}')
        body.append(f'const int recomp_ovl_count = {len(groups)};')
    # code built in work RAM (checked byte for byte before it runs)
    ramv = []
    for vname, base, code in ram_variants(img):
        # entries: the start, and the targets of the traces' indirect jumps
        # from an instruction of this variant (its state tables)
        # and, derived statically, every even address inside the variant
        # that an instruction of it or of the ROM code carries as a long
        # immediate or absolute address (a continuation the code stores, e.g.
        # move.l #$10045a,(a4) at 0x100454 of ram924, run in a later frame)
        inside = lambda t: base <= t < base + len(code) and not t & 1
        def longs(b):
            return {int.from_bytes(b[o:o + 4], 'big') for o in range(2, len(b) - 3, 2)}
        vseeds = {base}
        for x, i in insns.items():
            src = img if x < 0x100000 else bios if 0xc00000 <= x < 0xc00000 + len(bios) else None
            if src is not None:
                o = x if x < 0x100000 else x - 0xc00000
                vseeds |= {t for t in longs(src[o:o + i.length]) if inside(t)}
        while True:
            vins = closure(Decoder(code, base), vseeds)
            vins = {k: v for k, v in vins.items() if base <= k < base + len(code)}
            more = {t for f, t in ram_edges if f in vins and base <= t < base + len(code)} - vseeds
            for x, i in vins.items(): more |= {t for t in longs(code[x - base:x - base + i.length]) if inside(t)} - vseeds
            if not more: break
            vseeds |= more
        vg = Gen(vins); vg.tmp = g.tmp + 100000
        fname = f'v_{vname}'
        body.append(f'static uint32_t {fname}(uint32_t pc, int k_) {{')
        body.extend(dispatch(sorted(vins)))
        cs = set(vins)
        xs = sorted(vins)
        for n, x in enumerate(xs):
            i = vins[x]
            body.append(f'L_{x:06X}: CHK(0x{x:x}u) {{ /* {i.text()} */')
            try: body.extend('  ' + l for l in vg.insn(i, cs))
            except NotImplementedError as e: body.append(f'  R.pc = 0x{x:x}u; return PC_FAULT; /* not translated: {e} */')
            # entries derived from long immediates can start inside another
            # instruction (an operand): the next label in address order is
            # then not this one's successor, so the fall-through is explicit
            nx = x + i.length
            if n + 1 < len(xs) and xs[n + 1] != nx:
                body.append(f'  goto L_{nx:06X};' if nx in cs else f'  return 0x{nx:x}u;')
            body.append('}')
        last = vins[max(vins)]
        body.append(f'  return 0x{last.addr + last.length:x}u;\n  CHK_POLL\n}}')
        body.append(f'static const uint8_t {fname}_bytes[{len(code)}] = {{' + ','.join(str(b) for b in code) + '};')
        ramv.append((fname, base, len(code)))
    body.append('static const struct { uint32_t lo, n; const uint8_t *bytes; uint32_t (*fn)(uint32_t, int); } ramcode[] = {')
    for fname, base, n in ramv: body.append(f'  {{0x{base:x}u, {n}u, {fname}_bytes, {fname}}},')
    body.append('};')
    body.append('static const struct { uint32_t lo, hi; uint32_t (*fn)(uint32_t, int); const uint16_t *offs; uint32_t n; } chunks[] = {')
    for lo, hi, name in table:
        if name.startswith('c_') and name in protos_set: body.append(f'  {{0x{lo:x}u, 0x{hi:x}u, {name}, offs_{name}, sizeof offs_{name} / 2}},')
        else: body.append(f'  {{0x{lo:x}u, 0x{hi:x}u, {name}, 0, 0}},')
    body.append('};')
    body.append('''/* the chunk function and entry index of a cartridge or BIOS PC, 0 if none
 * (work RAM: recomp_step checks the bytes every time) */
static struct { uint32_t pc; int k; uint32_t (*fn)(uint32_t, int); } seen_[2048];
static recomp_fn_t recomp_lookup(uint32_t pc, int *kp) {
  if (pc >= 0x100000u && pc < 0x110000u) return 0;
  /* the chunk of the last PCs seen, by their low bits (pure lookup) */
  /* with the entry's index in its chunk (-1: the chunk looks it up) */
  unsigned h_ = ((pc >> 1) ^ (pc >> 12)) & 2047u;
  if (seen_[h_].pc == pc + 1) { *kp = seen_[h_].k; return seen_[h_].fn; }
  int lo = 0, hi = (int)(sizeof chunks / sizeof chunks[0]) - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    if (pc < chunks[mid].lo) hi = mid - 1;
    else if (pc >= chunks[mid].hi) lo = mid + 1;
    else {
      int k = -1;
      if (chunks[mid].offs) {
        uint32_t off = pc - chunks[mid].lo; int a = 0, b = (int)chunks[mid].n - 1;
        while (a <= b) { int m = (a + b) >> 1; if (chunks[mid].offs[m] == off) { k = m; break; } if (chunks[mid].offs[m] < off) a = m + 1; else b = m - 1; }
        if (k < 0) return 0;   /* not an instruction start */
      }
      seen_[h_].pc = pc + 1; seen_[h_].fn = chunks[mid].fn; seen_[h_].k = k; *kp = k; return chunks[mid].fn;
    }
  }
  return 0;
}
#ifdef RECOMP_INTERP
static uint32_t recomp_step_c(uint32_t pc);
/* whether pc has recompiled code (m68k_interp hands over there): a chunk that
 * covers it (when the chunk cannot say whether pc starts an instruction,
 * recomp_step finds out and comes back to the interpreter if not), or work
 * RAM holding a known variant (its bytes read without counting accesses) */
int recomp_has(uint32_t pc) {
  if (pc >= 0x100000u && pc < 0x110000u) {
    uint32_t ipc = R.ipc; int r = 0;
    for (unsigned v = 0; v < sizeof ramcode / sizeof ramcode[0] && !r; v++) {
      if (pc < ramcode[v].lo || pc >= ramcode[v].lo + ramcode[v].n) continue;
      uint32_t k = 0;
      while (k < ramcode[v].n && mr8(ramcode[v].lo + k) == ramcode[v].bytes[k]) k++;
      r = k == ramcode[v].n;
    }
    R.ipc = ipc;
    return r;
  }
  int k; return recomp_lookup(pc, &k) != 0;
}
uint32_t m68k_interp(uint32_t pc);
uint32_t recomp_step(uint32_t pc) {
  m68k_exc_raised = 0;
  uint32_t r = recomp_step_c(pc);
  if (r == PC_FAULT && !m68k_exc_raised) r = m68k_interp(R.pc);
  return r;
}
static uint32_t recomp_step_c(uint32_t pc) {
#else
uint32_t recomp_step(uint32_t pc) {
#endif
  if (pc >= 0x100000u && pc < 0x110000u) {
    for (unsigned v = 0; v < sizeof ramcode / sizeof ramcode[0]; v++) {
      if (pc < ramcode[v].lo || pc >= ramcode[v].lo + ramcode[v].n) continue;
      uint32_t k = 0;
      while (k < ramcode[v].n && mr8(ramcode[v].lo + k) == ramcode[v].bytes[k]) k++;
      if (k == ramcode[v].n) return ramcode[v].fn(pc, -1);
    }
    R.pc = pc; return PC_FAULT;   /* RAM code that matches no known variant */
  }
  int k; recomp_fn_t fn = recomp_lookup(pc, &k);
  if (fn) return fn(pc, k);
  R.pc = pc; return PC_FAULT;  /* untranslated PC or not an instruction start: reported, never guessed */
}''')
    body.append('#ifdef RECOMP_INTERP\n#include "m68k_interp.h"\n#endif')
    body.append('#ifndef RECOMP_INTERP  /* else m68k_insn_length decodes any PC (180 KB less on the N64) */')
    body.append(f'const uint32_t recomp_insn_count = {len(insns)};')
    # instruction lengths, for the hardware layer's unmapped reads (MAME
    # returns the word at the CPU's PC, the next instruction's opcode)
    plist = sorted(insns)
    body.append('const uint32_t recomp_insn_pc[] = {' + ','.join(f'0x{x:x}' for x in plist) + '};')
    body.append('const uint8_t recomp_insn_len[] = {' + ','.join(str(insns[x].length) for x in plist) + '};')
    body.append('#endif')
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_text('\n'.join(body) + '\n')
    nb = sum(1 for x in insns if x >= 0xc00000)
    print(f'{a.out}: {len(insns)} instructions ({len(insns) - nb} cartridge, {nb} BIOS), {len(table)} chunks, {unsupported} untranslatable'
          + (f'; {nhot} instructions in hot chunks (--hot {a.hot})' if a.hot else ''))


if __name__ == '__main__':
    main()
