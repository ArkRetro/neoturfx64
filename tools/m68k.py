#!/usr/bin/env python3
"""68000 instruction decoder shared by the disassembler (tools/m68k_map.py) and
the static recompiler (tools/recomp68k.py). Decodes every 68000 opcode
(MC68000 Programmer's Reference Manual encodings) into an Insn with its
operands as tuples, its length and its control flow.

Operand tuples:
  ('d',n) ('a',n) ('ind',n) ('postinc',n) ('predec',n) ('disp',n,d16)
  ('idx',n,d8,xr,xn,xl)       xr 'd'/'a', xl True = .L index
  ('absw',addr) ('absl',addr) ('pcdisp',addr) ('pcidx',base,d8,xr,xn,xl)
  ('imm',value) ('sr',) ('ccr',) ('usp',) ('regs',mask)  (mask bit0=d0..bit15=a7)
"""

CC = ['t', 'f', 'hi', 'ls', 'cc', 'cs', 'ne', 'eq', 'vc', 'vs', 'pl', 'mi', 'ge', 'lt', 'gt', 'le']
SZ = {0: 'b', 1: 'w', 2: 'l'}


class Insn:
    __slots__ = ('addr', 'op', 'size', 'ops', 'length', 'flow', 'targets', 'cc', 'raw')

    def __init__(self, addr):
        self.addr = addr; self.op = None; self.size = None; self.ops = []
        self.length = 2; self.flow = 'seq'; self.targets = []; self.cc = None; self.raw = 0

    def __repr__(self):
        return f'{self.addr:06X}: {self.text()}'

    def text(self):
        m = self.op + ('.' + self.size if self.size else '')
        ops = [fmt(o) for o in self.ops]
        if self.targets and self.op not in ('jmp', 'jsr'):
            ops.append(f'${self.targets[0]:x}')
        return m + (' ' + ','.join(ops) if ops else '')


def fmt(o):
    k = o[0]
    if k == 'd': return f'd{o[1]}'
    if k == 'a': return 'sp' if o[1] == 7 else f'a{o[1]}'
    if k == 'ind': return f'(a{o[1]})'
    if k == 'postinc': return f'(a{o[1]})+'
    if k == 'predec': return f'-(a{o[1]})'
    if k == 'disp': return f'({o[2]},a{o[1]})'
    if k == 'idx': return f'({o[2]},a{o[1]},{o[3]}{o[4]}.{"l" if o[5] else "w"})'
    if k == 'absw': return f'(${o[1] & 0xffffff:x}).w'
    if k == 'absl': return f'(${o[1]:x}).l'
    if k == 'pcdisp': return f'(${o[1]:x},pc)'
    if k == 'pcidx': return f'(${o[1]:x}+{o[2]},pc,{o[3]}{o[4]}.{"l" if o[5] else "w"})'
    if k == 'imm': return f'#${o[1]:x}'
    if k == 'regs':
        return '/'.join(('d' if i < 8 else 'a') + str(i & 7) for i in range(16) if o[1] >> i & 1)
    return k


class Decoder:
    """mem: bytes-like image; base: CPU address of mem[0]. read16(addr) may be
    overridden to read banked space."""

    def __init__(self, mem, base=0):
        self.mem = mem; self.base = base

    def r16(self, a):
        i = a - self.base
        if i < 0 or i + 2 > len(self.mem):
            raise ValueError(f'read outside image at {a:06X}')
        return self.mem[i] << 8 | self.mem[i + 1]

    def decode(self, addr):
        ins = Insn(addr)
        self.pos = addr + 2
        w = self.r16(addr); ins.raw = w
        try:
            self._dec(ins, w)
        except Illegal:
            ins.op = 'illegal'; ins.flow = 'illegal'; ins.ops = []; ins.size = None; self.pos = addr + 2
        ins.length = self.pos - addr
        return ins

    def ext(self):
        v = self.r16(self.pos); self.pos += 2; return v

    def imm(self, size):
        if size == 'b': return self.ext() & 0xff
        if size == 'w': return self.ext()
        hi = self.ext(); return hi << 16 | self.ext()

    def ea(self, mode, reg, size):
        if mode == 0: return ('d', reg)
        if mode == 1: return ('a', reg)
        if mode == 2: return ('ind', reg)
        if mode == 3: return ('postinc', reg)
        if mode == 4: return ('predec', reg)
        if mode == 5: return ('disp', reg, s16(self.ext()))
        if mode == 6:
            e = self.ext(); return ('idx', reg, s8(e & 0xff), 'a' if e & 0x8000 else 'd', e >> 12 & 7, bool(e & 0x800))
        if reg == 0: return ('absw', s16(self.ext()) & 0xffffffff)
        if reg == 1: hi = self.ext(); return ('absl', hi << 16 | self.ext())
        if reg == 2: b = self.pos; return ('pcdisp', (b + s16(self.ext())) & 0xffffffff)
        if reg == 3:
            b = self.pos; e = self.ext()
            return ('pcidx', b, s8(e & 0xff), 'a' if e & 0x8000 else 'd', e >> 12 & 7, bool(e & 0x800))
        if reg == 4:
            if size is None: raise Illegal()
            return ('imm', self.imm(size))
        raise Illegal()

    def _dec(self, ins, w):
        hi = w >> 12; mode = w >> 3 & 7; reg = w & 7; r9 = w >> 9 & 7; sz = w >> 6 & 3
        E = lambda size: self.ea(mode, reg, size)
        if hi == 0:
            if w & 0x100:
                if mode == 1:
                    size = 'l' if w & 0x40 else 'w'
                    d = s16(self.ext())
                    ins.op = 'movep'; ins.size = size
                    ins.ops = [('d', r9), ('disp', reg, d)] if w & 0x80 else [('disp', reg, d), ('d', r9)]
                    return
                ins.op = ['btst', 'bchg', 'bclr', 'bset'][sz]
                ins.ops = [('d', r9), need(E('b'), 'data' if sz == 0 else 'da')]
                return
            top = w >> 9 & 7
            if top == 4:
                ins.op = ['btst', 'bchg', 'bclr', 'bset'][sz]
                bit = self.ext() & 0xff
                ins.ops = [('imm', bit), need(E('b'), 'datanoimm' if sz == 0 else 'da')]
                return
            if sz == 3: raise Illegal()
            name = {0: 'ori', 1: 'andi', 2: 'subi', 3: 'addi', 5: 'eori', 6: 'cmpi'}.get(top)
            if name is None: raise Illegal()
            if w & 0x3f == 0x3c and name in ('ori', 'andi', 'eori'):
                if sz == 0: ins.op = name; ins.ops = [('imm', self.ext() & 0xff), ('ccr',)]; return
                if sz == 1: ins.op = name; ins.ops = [('imm', self.ext()), ('sr',)]; ins.flow = 'sr'; return
                raise Illegal()
            size = SZ[sz]; ins.op = name; ins.size = size
            ins.ops = [('imm', self.imm(size)), need(E(size), 'da')]
            return
        if hi in (1, 2, 3):
            size = {1: 'b', 3: 'w', 2: 'l'}[hi]
            src = E(size)
            dmode = w >> 6 & 7
            if dmode == 7 and r9 > 1: raise Illegal()
            dst = self.ea(dmode, r9, size)
            if size == 'b' and src[0] == 'a': raise Illegal()
            if dmode != 1: need(dst, 'da')
            if dmode == 1:
                if size == 'b': raise Illegal()
                ins.op = 'movea'
            else:
                ins.op = 'move'
            ins.size = size; ins.ops = [src, dst]
            return
        if hi == 4: return self._dec4(ins, w, mode, reg, r9, sz, E)
        if hi == 5:
            if sz == 3:
                c = w >> 8 & 15
                if mode == 1:
                    d = s16(self.ext())
                    ins.op = 'db' + CC[c]; ins.cc = c; ins.ops = [('d', reg)]
                    ins.targets = [(ins.addr + 2 + d) & 0xffffff]; ins.flow = 'dbcc'
                    return
                ins.op = 's' + CC[c]; ins.cc = c; ins.size = 'b'; ins.ops = [need(E('b'), 'da')]
                return
            q = r9 or 8
            ins.op = 'subq' if w & 0x100 else 'addq'; ins.size = SZ[sz]
            ins.ops = [('imm', q), need(E(SZ[sz]), 'da' if sz == 0 else 'alt')]
            return
        if hi == 6:
            c = w >> 8 & 15; d = s8(w & 0xff)
            if d == 0: d = s16(self.ext())
            elif d == -1: raise Illegal()  # 0xff: 32-bit displacement, 68020+
            t = (ins.addr + 2 + d) & 0xffffff
            ins.targets = [t]
            if c == 0: ins.op = 'bra'; ins.flow = 'jump'
            elif c == 1: ins.op = 'bsr'; ins.flow = 'call'
            else: ins.op = 'b' + CC[c]; ins.cc = c; ins.flow = 'cond'
            ins.size = 'w' if (w & 0xff) == 0 else 's'
            return
        if hi == 7:
            if w & 0x100: raise Illegal()
            ins.op = 'moveq'; ins.size = 'l'; ins.ops = [('imm', s8(w & 0xff) & 0xffffffff), ('d', r9)]
            return
        if hi in (8, 12):
            if sz == 3:
                ins.op = {(8, 0): 'divu', (8, 1): 'divs', (12, 0): 'mulu', (12, 1): 'muls'}[(hi, w >> 8 & 1)]
                ins.size = 'w'; ins.ops = [need(E('w'), 'data'), ('d', r9)]
                return
            if w & 0x1f0 == 0x100:
                ins.op = 'sbcd' if hi == 8 else 'abcd'; ins.size = 'b'
                ins.ops = [('predec', reg), ('predec', r9)] if w & 8 else [('d', reg), ('d', r9)]
                return
            if hi == 12 and w & 0x130 == 0x100:
                opm = w >> 3 & 0x1f
                if opm == 0x08: ins.op = 'exg'; ins.ops = [('d', r9), ('d', reg)]; ins.size = 'l'; return
                if opm == 0x09: ins.op = 'exg'; ins.ops = [('a', r9), ('a', reg)]; ins.size = 'l'; return
                if opm == 0x11: ins.op = 'exg'; ins.ops = [('d', r9), ('a', reg)]; ins.size = 'l'; return
                raise Illegal()
            size = SZ[sz]; ins.op = 'or' if hi == 8 else 'and'; ins.size = size
            if w & 0x100:
                ins.ops = [('d', r9), need(E(size), 'ma')]
            else:
                ins.ops = [need(E(size), 'data'), ('d', r9)]
            return
        if hi in (9, 13):
            base = 'sub' if hi == 9 else 'add'
            if sz == 3:
                size = 'l' if w & 0x100 else 'w'
                ins.op = base + 'a'; ins.size = size; ins.ops = [E(size), ('a', r9)]
                return
            size = SZ[sz]
            if w & 0x130 == 0x100:
                ins.op = base + 'x'; ins.size = size
                ins.ops = [('predec', reg), ('predec', r9)] if w & 8 else [('d', reg), ('d', r9)]
                return
            ins.op = base; ins.size = size
            if w & 0x100:
                ins.ops = [('d', r9), need(E(size), 'ma')]
            else:
                if size == 'b' and mode == 1: raise Illegal()
                ins.ops = [E(size), ('d', r9)]
            return
        if hi == 11:
            if sz == 3:
                size = 'l' if w & 0x100 else 'w'
                ins.op = 'cmpa'; ins.size = size; ins.ops = [E(size), ('a', r9)]
                return
            size = SZ[sz]
            if w & 0x100:
                if mode == 1:
                    ins.op = 'cmpm'; ins.size = size; ins.ops = [('postinc', reg), ('postinc', r9)]
                    return
                ins.op = 'eor'; ins.size = size; ins.ops = [('d', r9), need(E(size), 'da')]
                return
            if size == 'b' and mode == 1: raise Illegal()
            ins.op = 'cmp'; ins.size = size; ins.ops = [E(size), ('d', r9)]
            return
        if hi == 14:
            if sz == 3:
                if w & 0x800: raise Illegal()
                t = w >> 9 & 3
                ins.op = ['as', 'ls', 'rox', 'ro'][t] + ('l' if w & 0x100 else 'r')
                ins.size = 'w'; ins.ops = [need(E('w'), 'ma')]
                return
            t = w >> 3 & 3
            ins.op = ['as', 'ls', 'rox', 'ro'][t] + ('l' if w & 0x100 else 'r')
            ins.size = SZ[sz]
            ins.ops = [('d', r9) if w & 0x20 else ('imm', r9 or 8), ('d', reg)]
            return
        if hi == 10: ins.op = 'linea'; ins.flow = 'trap'; return
        if hi == 15: ins.op = 'linef'; ins.flow = 'trap'; return
        raise Illegal()

    def _dec4(self, ins, w, mode, reg, r9, sz, E):
        if w & 0x1c0 == 0x1c0:
            if mode in (0, 1, 3, 4) or (mode == 7 and reg == 4): raise Illegal()
            ins.op = 'lea'; ins.size = 'l'; ins.ops = [E(None), ('a', r9)]; return
        if w & 0x1c0 == 0x180:
            ins.op = 'chk'; ins.size = 'w'; ins.ops = [need(E('w'), 'data'), ('d', r9)]; ins.flow = 'chk'; return
        if w & 0x100: raise Illegal()
        sub = w >> 8 & 0xf
        if sub in (0, 2, 4, 6) and sz != 3:
            ins.op = {0: 'negx', 2: 'clr', 4: 'neg', 6: 'not'}[sub]; ins.size = SZ[sz]; ins.ops = [need(E(SZ[sz]), 'da')]; return
        if sub == 0 and sz == 3: ins.op = 'move'; ins.size = 'w'; ins.ops = [('sr',), need(E('w'), 'da')]; return
        if sub == 2 and sz == 3: raise Illegal()  # move from ccr is 68010+
        if sub == 4 and sz == 3: ins.op = 'move'; ins.size = 'w'; ins.ops = [need(E('w'), 'data'), ('ccr',)]; return
        if sub == 6 and sz == 3: ins.op = 'move'; ins.size = 'w'; ins.ops = [need(E('w'), 'data'), ('sr',)]; ins.flow = 'sr'; return
        if sub == 8:
            if sz == 0: ins.op = 'nbcd'; ins.size = 'b'; ins.ops = [need(E('b'), 'da')]; return
            if sz == 1:
                if mode == 0: ins.op = 'swap'; ins.size = 'w'; ins.ops = [('d', reg)]; return
                ins.op = 'pea'; ins.size = 'l'; ins.ops = [need(E(None), 'ctl')]; return
            if mode == 0: ins.op = 'ext'; ins.size = 'w' if sz == 2 else 'l'; ins.ops = [('d', reg)]; return
            size = 'w' if sz == 2 else 'l'
            mask = self.ext()
            if mode == 4:  # predecrement: mask bit0 = a7 ... bit15 = d0
                mask = int(f'{mask:016b}'[::-1], 2)
            ins.op = 'movem'; ins.size = size; ins.ops = [('regs', mask), need(E(size), 'r2m')]; return
        if sub == 10:
            if w == 0x4afc: raise Illegal()
            if sz == 3: ins.op = 'tas'; ins.size = 'b'; ins.ops = [need(E('b'), 'da')]; return
            ins.op = 'tst'; ins.size = SZ[sz]; ins.ops = [need(E(SZ[sz]), 'da')]; return
        if sub == 12:
            if sz < 2: raise Illegal()
            size = 'w' if sz == 2 else 'l'
            mask = self.ext()
            ins.op = 'movem'; ins.size = size; ins.ops = [need(E(size), 'm2r'), ('regs', mask)]; return
        if sub == 14:
            if sz == 1:
                lo = w & 0x3f
                if lo < 0x10: ins.op = 'trap'; ins.ops = [('imm', lo & 15)]; ins.flow = 'trap'; return
                if lo < 0x18: ins.op = 'link'; ins.ops = [('a', reg), ('imm', s16(self.ext()))]; return
                if lo < 0x20: ins.op = 'unlk'; ins.ops = [('a', reg)]; return
                if lo < 0x28: ins.op = 'move'; ins.size = 'l'; ins.ops = [('a', reg), ('usp',)]; return
                if lo < 0x30: ins.op = 'move'; ins.size = 'l'; ins.ops = [('usp',), ('a', reg)]; return
                op = {0x30: 'reset', 0x31: 'nop', 0x32: 'stop', 0x33: 'rte', 0x35: 'rts', 0x36: 'trapv', 0x37: 'rtr'}.get(lo)
                if op is None: raise Illegal()
                ins.op = op
                if op == 'stop': ins.ops = [('imm', self.ext())]; ins.flow = 'stop'
                elif op in ('rte', 'rts', 'rtr'): ins.flow = 'ret'
                elif op == 'trapv': ins.flow = 'chk'
                return
            if sz in (2, 3):
                if mode in (0, 1, 3, 4) or (mode == 7 and reg == 4): raise Illegal()
                o = E(None)
                ins.op = 'jsr' if sz == 2 else 'jmp'; ins.ops = [o]
                if o[0] in ('absw', 'absl', 'pcdisp'):
                    ins.targets = [o[1] & 0xffffff]; ins.flow = 'call' if sz == 2 else 'jump'
                else:
                    ins.flow = 'icall' if sz == 2 else 'ijump'
                return
        raise Illegal()


class Illegal(Exception):
    pass


_MEM = {'ind', 'postinc', 'predec', 'disp', 'idx', 'absw', 'absl'}
CLASSES = {
    'all': _MEM | {'d', 'a', 'pcdisp', 'pcidx', 'imm'},
    'data': _MEM | {'d', 'pcdisp', 'pcidx', 'imm'},
    'datanoimm': _MEM | {'d', 'pcdisp', 'pcidx'},
    'da': _MEM | {'d'},
    'ma': set(_MEM),
    'alt': _MEM | {'d', 'a'},
    'ctl': {'ind', 'disp', 'idx', 'absw', 'absl', 'pcdisp', 'pcidx'},
    'ctla': {'ind', 'disp', 'idx', 'absw', 'absl'},
    'r2m': {'ind', 'disp', 'idx', 'absw', 'absl', 'predec'},
    'm2r': {'ind', 'disp', 'idx', 'absw', 'absl', 'pcdisp', 'pcidx', 'postinc'},
}


def need(o, cls):
    if o[0] not in CLASSES[cls]:
        raise Illegal()
    return o


def s8(v): return v - 0x100 if v & 0x80 else v
def s16(v): return v - 0x10000 if v & 0x8000 else v
