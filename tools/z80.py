#!/usr/bin/env python3
"""Z80 instruction decoder for the static recompiler (tools/recompz80.py).

Decodes, at an address, the opcode bytes MAME 0.264's z80_device fetches for
one execute_run iteration: the M1 bytes (prefixes and opcode), the operand
bytes, the body to run (the OP(prefix,xx) function of src/z80/z80_core.h)
and the control flow (fall-through, direct targets, indirect).

Validated with --check against MAME's own disassembly of 242-m1 (linear
sweep, build/z80/m1_game.asm): same length for every instruction except the
undefined prefix combinations, which MAME's disassembler prints as one data
byte (the core runs DD/FD xx as illegal_1() + op_xx() and ED xx as a 2-byte
NOP, as decoded here).
"""
import sys

IMM8 = {0x06, 0x0e, 0x16, 0x1e, 0x26, 0x2e, 0x36, 0x3e, 0x10, 0x18, 0x20, 0x28,
        0x30, 0x38, 0xc6, 0xce, 0xd6, 0xde, 0xe6, 0xee, 0xf6, 0xfe, 0xd3, 0xdb}
IMM16 = {0x01, 0x11, 0x21, 0x31, 0x22, 0x2a, 0x32, 0x3a, 0xc2, 0xc3, 0xca, 0xd2,
         0xda, 0xe2, 0xea, 0xf2, 0xfa, 0xc4, 0xcc, 0xcd, 0xd4, 0xdc, 0xe4, 0xec,
         0xf4, 0xfc}
# opcodes whose (HL) operand becomes (IX+d) / (IY+d) after DD / FD
XYMEM = {0x34, 0x35, 0x36, 0x46, 0x4e, 0x56, 0x5e, 0x66, 0x6e, 0x7e, 0x70, 0x71,
         0x72, 0x73, 0x74, 0x75, 0x77, 0x86, 0x8e, 0x96, 0x9e, 0xa6, 0xae, 0xb6, 0xbe}
ED16 = {0x43, 0x4b, 0x53, 0x5b, 0x63, 0x6b, 0x73, 0x7b}
JPCC = {0xc2, 0xca, 0xd2, 0xda, 0xe2, 0xea, 0xf2, 0xfa}
JRCC = {0x20, 0x28, 0x30, 0x38, 0x10}
CALLCC = {0xc4, 0xcc, 0xd4, 0xdc, 0xe4, 0xec, 0xf4, 0xfc}
RETCC = {0xc0, 0xc8, 0xd0, 0xd8, 0xe0, 0xe8, 0xf0, 0xf8}
RST = {0xc7, 0xcf, 0xd7, 0xdf, 0xe7, 0xef, 0xf7, 0xff}
ED_RET = {0x45, 0x4d, 0x55, 0x5d, 0x65, 0x6d, 0x75, 0x7d}
ED_BLOCK = {0xb0, 0xb1, 0xb2, 0xb3, 0xb8, 0xb9, 0xba, 0xbb}


class Insn:
    """addr, size, m1 (number of rop() fetches), body (C statements),
    fall (bool), targets (direct), indirect (bool), pcw (may write PC)."""
    def __init__(self, addr):
        self.addr = addr; self.size = 0; self.m1 = 1; self.body = ''
        self.fall = True; self.targets = []; self.indirect = False; self.pcw = False

    def __repr__(self):
        return f'<{self.addr:04X} size={self.size} {self.body}>'


def flow_plain(ins, op, rd, a):
    """Control flow of an unprefixed opcode at a whose operands start at a."""
    if op == 0xc3:
        ins.fall = False; ins.targets = [rd(a) | rd(a + 1) << 8]
    elif op in JPCC or op == 0xcd or op in CALLCC:
        ins.targets = [rd(a) | rd(a + 1) << 8]
    elif op == 0x18:
        ins.fall = False; ins.targets = [(a + 1 + ((rd(a) ^ 0x80) - 0x80)) & 0xffff]
    elif op in JRCC:
        ins.targets = [(a + 1 + ((rd(a) ^ 0x80) - 0x80)) & 0xffff]
    elif op == 0xc9:
        ins.fall = False; ins.indirect = True
    elif op in RETCC:
        ins.indirect = True
    elif op == 0xe9:
        ins.fall = False; ins.indirect = True
    elif op in RST:
        ins.targets = [op & 0x38]
    else:
        return
    ins.pcw = True


def plain_len(op):
    return 3 if op in IMM16 else 2 if op in IMM8 else 1


def decode(rd, addr):
    """rd(a) -> byte. Returns an Insn."""
    ins = Insn(addr)
    op = rd(addr)
    if op == 0xcb:
        o2 = rd(addr + 1)
        ins.size = 2; ins.m1 = 2; ins.body = f'cb_{o2:02x}();'
    elif op == 0xed:
        o2 = rd(addr + 1)
        ins.size = 4 if o2 in ED16 else 2; ins.m1 = 2; ins.body = f'ed_{o2:02x}();'
        if o2 in ED_RET:
            ins.fall = False; ins.indirect = True; ins.pcw = True
        elif o2 in ED_BLOCK:
            ins.pcw = True; ins.targets = [addr]
    elif op in (0xdd, 0xfd):
        p = 'dd' if op == 0xdd else 'fd'
        o2 = rd(addr + 1)
        ins.m1 = 2
        if o2 == 0xcb:
            # OP(dd,cb): eax(); u8 a = arg(); nomreq_addr(PCD-1, 2); EXEC(xycb, a);
            o4 = rd(addr + 3)
            ea = 'eax' if p == 'dd' else 'eay'
            ins.size = 4
            ins.body = f'{ea}(); arg(); nomreq_addr(PCD-1, 2); xycb_{o4:02x}();'
        elif o2 in (0xdd, 0xfd, 0xed, 0xcb):
            # illegal_1(); op_xx(); with another prefix: a nested instruction
            sub = decode(rd, addr + 1)
            ins.size = 1 + sub.size; ins.m1 = 1 + sub.m1
            ins.body = f'illegal_1(); {sub.body}'
            ins.fall, ins.targets, ins.indirect, ins.pcw = sub.fall, sub.targets, sub.indirect, sub.pcw
        else:
            ins.size = 1 + plain_len(o2) + (1 if o2 in XYMEM else 0)
            ins.body = f'{p}_{o2:02x}();'
            if o2 == 0xe9:
                ins.fall = False; ins.indirect = True; ins.pcw = True
            else:
                # DD-prefixed forms of the other opcodes keep the unprefixed flow
                flow_plain(ins, o2, rd, addr + 2)
    else:
        ins.size = plain_len(op)
        ins.body = f'op_{op:02x}();'
        flow_plain(ins, op, rd, addr + 1)
    return ins


def check(m1, asm):
    rd = lambda a: m1[a & 0xffff]
    n = bad = ill = 0
    lines = [l for l in open(asm) if len(l) > 6 and l[4] == ':']
    for i, l in enumerate(lines[:-1]):
        a = int(l[:4], 16)
        if a >= 0x8000:
            break
        nxt = int(lines[i + 1][:4], 16)
        ins = decode(rd, a)
        n += 1
        if 'db   $' in l:
            # MAME's disassembler shows a prefix that starts no valid
            # instruction as one data byte; the CPU core runs it with the
            # following opcode (illegal_1 + op_xx) or as a 2-byte NOP (ED).
            ill += 1
            continue
        if a + ins.size != nxt:
            bad += 1
            if bad < 20:
                print(f'{a:04X}: size {ins.size} vs MAME {nxt - a}: {l.rstrip()}')
    print(f'{n} instructions, {bad} length mismatches '
          f'({ill} undefined prefix combinations shown by MAME as db, not compared)')
    return bad == 0


if __name__ == '__main__':
    if sys.argv[1] == '--check':
        m1 = open(sys.argv[2], 'rb').read()
        sys.exit(0 if check(m1, sys.argv[3]) else 1)
