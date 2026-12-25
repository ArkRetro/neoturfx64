#!/usr/bin/env python3
"""Z80 cycles from the NMI to each out ($0C) of Pulstar's sound driver
(089-m1), for src/audio/snd_proto.c (GAME_PULSTAR).

The paths from the NMI handler (0066) to the replies are straight code: no
YM busy waits (rst $08 is a ret, rst $10 pushes and pops three pairs), so
their length is a fixed number of Z80 cycles, counted here from the ROM with
the Z80's T-states. The convention is snd_proto.c's for kof98 (242-m1):
11 cycles to take the NMI, and the out ($0C),a write 7 cycles into the
instruction (M1 4 + operand 3). Checked on 242-m1, where the same count gives
the measured m1_echo 230, m1_echo_param 218, m1_reset 178 and m1_slot[0] 227
(--check).

  pulstar_proto_cycles.py [--rom pulstar.zip] [--check kof98.zip]
"""
import argparse, zipfile

NMI = 11      # taking the NMI (push PC, jump to 0066)
OUT_AT = 7    # the I/O write of out (n),a, cycles into the instruction


class Cpu:
    """Only the instructions on these paths; anything else stops the count."""
    def __init__(self, rom, a_in):
        self.rom = rom; self.a_in = a_in
        self.r = dict(a=0, b=0, c=0, d=0, e=0, h=0, l=0); self.z = False
        self.sp = 0xfff0; self.mem = {}; self.t = NMI; self.outs = []; self.limit = 0; self.trace = None

    def rd(self, a): return self.rom[a] if a < 0xf800 else self.mem.get(a, 0)   # F800-FFFF: RAM (cleared at 0000)
    def w16(self, a): return self.rd(a) | self.rd(a + 1) << 8
    def push(self, v): self.sp -= 2; self.mem[self.sp] = v & 0xff; self.mem[self.sp + 1] = v >> 8
    def pop(self): v = self.mem.get(self.sp, 0) | self.mem.get(self.sp + 1, 0) << 8; self.sp += 2; return v

    def run(self, pc, stop):
        R = self.r
        regs = 'bcdehl-a'
        while pc not in stop:
            if self.trace is not None: self.trace.append(pc)
            op = self.rd(pc); n = self.rd(pc + 1); nn = self.w16(pc + 1)
            if op in (0xf5, 0xc5, 0xd5, 0xe5):
                hi, lo = {0xf5: 'a-', 0xc5: 'bc', 0xd5: 'de', 0xe5: 'hl'}[op]
                self.push(R[hi] << 8 | (R[lo] if lo != '-' else 0)); t, pc = 11, pc + 1
            elif op in (0xf1, 0xc1, 0xd1, 0xe1): self.pop(); t, pc = 10, pc + 1
            elif op == 0xdb: R['a'] = self.a_in; t, pc = 11, pc + 2
            elif op == 0xd3:
                if n == 0x0c:
                    self.outs.append((pc, R['a'], self.t + OUT_AT))
                    if len(self.outs) == self.limit: return pc
                t, pc = 11, pc + 2
            elif op in (0x06, 0x0e, 0x16, 0x1e, 0x26, 0x2e, 0x3e): R[regs[(op >> 3) & 7]] = n; t, pc = 7, pc + 2
            elif 0x40 <= op <= 0x7f and op != 0x76 and (op & 7) != 6 and ((op >> 3) & 7) != 6:
                R[regs[(op >> 3) & 7]] = R[regs[op & 7]]; t, pc = 4, pc + 1
            elif op == 0x70 or op == 0x77: t, pc = 7, pc + 1
            elif op == 0x36: t, pc = 10, pc + 2
            elif op == 0x34: t, pc = 11, pc + 1
            elif op == 0xfe: self.z = R['a'] == n; t, pc = 7, pc + 2
            elif op == 0xe6: R['a'] &= n; self.z = R['a'] == 0; t, pc = 7, pc + 2
            elif op == 0xf6: R['a'] |= n; self.z = R['a'] == 0; t, pc = 7, pc + 2
            elif op == 0xb7: self.z = R['a'] == 0; t, pc = 4, pc + 1
            elif op == 0xaf: R['a'] = 0; self.z = True; t, pc = 4, pc + 1
            elif op == 0x3c: R['a'] = (R['a'] + 1) & 0xff; self.z = R['a'] == 0; t, pc = 4, pc + 1
            elif op == 0x3a: R['a'] = self.rd(nn); t, pc = 13, pc + 3
            elif op == 0x32: t, pc = 13, pc + 3
            elif op == 0x22: t, pc = 16, pc + 3
            elif op in (0x01, 0x11, 0x21, 0x31):
                if op == 0x11: R['d'], R['e'] = nn >> 8, nn & 0xff
                if op == 0x21: R['h'], R['l'] = nn >> 8, nn & 0xff
                if op == 0x01: R['b'], R['c'] = nn >> 8, nn & 0xff
                if op == 0x31: self.sp = nn
                t, pc = 10, pc + 3
            elif op == 0x19:
                v = ((R['h'] << 8 | R['l']) + (R['d'] << 8 | R['e'])) & 0xffff; R['h'], R['l'] = v >> 8, v & 0xff; t, pc = 11, pc + 1
            elif op == 0xeb: R['d'], R['e'], R['h'], R['l'] = R['h'], R['l'], R['d'], R['e']; t, pc = 4, pc + 1
            elif op in (0xf3, 0xfb, 0x00): t, pc = 4, pc + 1
            elif op == 0x10:
                R['b'] = (R['b'] - 1) & 0xff
                if R['b']: t, pc = 13, (pc + 2 + (n - 256 if n > 127 else n)) & 0xffff
                else: t, pc = 8, pc + 2
            elif op in (0x20, 0x28):
                take = self.z == (op == 0x28)
                t, pc = (12, (pc + 2 + (n - 256 if n > 127 else n)) & 0xffff) if take else (7, pc + 2)
            elif op in (0xca, 0xc2):
                take = self.z == (op == 0xca); t, pc = 10, (nn if take else pc + 3)
            elif op == 0xc3: t, pc = 10, nn
            elif op == 0xcd: self.push(pc + 3); t, pc = 17, nn
            elif op == 0xc9: t, pc = 10, self.pop()
            elif op in (0xc7, 0xcf, 0xd7, 0xdf, 0xe7, 0xef, 0xf7, 0xff): self.push(pc + 1); t, pc = 11, op & 0x38
            elif op == 0xed and n == 0x45: t, pc = 14, self.pop()
            else:
                raise SystemExit(f'{pc:04X}: opcode {op:02X} not counted')
            self.t += t
        return pc


def paths(rom, which, limit=0):
    out = {}
    for b in which:
        c = Cpu(rom, b); c.limit = limit; c.push(0x1234)   # the interrupted PC, popped by retn
        c.run(0x0066, {0x1234, 0x0000, 0xfffd})
        out[b] = c.outs
    return out


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--rom', default='/home/user/roms/pulstar.zip')
    p.add_argument('--check', default='/home/user/roms/kof98.zip')
    a = p.parse_args()
    if a.check:
        k = zipfile.ZipFile(a.check).read('242-m1.m1')
        # 242-m1: FDBA (a parameter awaited) is RAM, 0 here: the echo, 03 and 01 paths
        got = paths(k, [0x22, 0x03, 0x01], 1)   # the first reply (the rest of 01 waits on the YM)
        exp = {0x22: 230, 0x03: 178, 0x01: 227}
        for b, e in exp.items():
            assert got[b][0][2] == e, (hex(b), got[b], e)
        print('242-m1 check: echo 230, reset 178, slot 227 as measured (snd_proto.c)')
    rom = zipfile.ZipFile(a.rom).read('089-m1.m1')
    assert rom[0x3e:0x5e] == b'Ver 2.0 by Mr.Pac h Ber.02/02/14'
    for b, outs in paths(rom, [0x8a, 0x03, 0x01]).items():
        print(f'089-m1 NMI {b:02X}: ' + ', '.join(f'out ($0C),{v:02X} at {pc:04X}: {t}' for pc, v, t in outs))


if __name__ == '__main__':
    main()
