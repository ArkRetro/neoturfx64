#!/usr/bin/env python3
"""Mechanical C port of MAME 0.264's Z80 core (src/devices/cpu/z80/z80.cpp).

Copies, unchanged in meaning, the memory/cycle helpers, the ALU helpers, the
flag tables and every OP(prefix,xx) body, rewriting only the C++ syntax:
member functions become static inline functions over file-scope state
(m_pc, m_af, ... keep MAME's names and register macros), PAIR& parameters
become PAIR*, std::swap becomes a struct swap, logging and the debugger /
refresh / halt callbacks become no-ops, and memory / I/O go through four
hooks the including file defines (z80_read, z80_write, z80_in, z80_out).

Output: src/z80/z80_core.h (code derived from MAME, BSD-3-Clause, no ROM
data). The recompiler (tools/recompz80.py) includes it once.

    python3 tools/z80_core_from_mame.py MAME_SRC/src/devices/cpu/z80/z80.cpp
"""
import re, sys
from pathlib import Path

src = Path(sys.argv[1]).read_text().split('\n')
out = Path(sys.argv[2] if len(sys.argv) > 2 else
           Path(__file__).resolve().parent.parent / 'src/z80/z80_core.h')


def find(pat, start=0):
    for i in range(start, len(src)):
        if re.search(pat, src[i]):
            return i
    raise SystemExit(f'not found: {pat}')


PAIRFN = ['pop', 'push', 'rm16', 'wm16', 'wm16_sp', 'ex_sp', 'add16',
          'adc_hl', 'sbc_hl']


def fix_calls(text):
    # PAIR& arguments at call sites: m_xx / tmp -> &m_xx / &tmp
    def rep(m):
        args = [a.strip() for a in m.group(2).split(',')]
        args = ['&' + a if re.fullmatch(r'm_(?!ea\b)\w+|tmp', a) else a for a in args]
        return f'{m.group(1)}({", ".join(args)})'
    return re.sub(r'\b(%s)\(([^()]*)\)' % '|'.join(PAIRFN), rep, text)


def convert(lines):
    text = '\n'.join(lines)
    text = re.sub(r'^(?:inline\s+)?(\w+)\s+z80_device::(\w+)\(',
                  r'static inline \1 \2(', text, flags=re.M)
    text = text.replace('(void)', '(void)')
    text = re.sub(r'static inline (\w+) (\w+)\(\)', r'static inline \1 \2(void)', text)
    # PAIR& parameters
    pnames = set()
    def prm(m):
        pnames.add(m.group(1)); return f'PAIR *{m.group(1)}'
    text = re.sub(r'PAIR &(\w+)', prm, text)
    for p in pnames:
        text = re.sub(r'\b%s\.' % p, f'{p}->', text)
    text = re.sub(r'^(\s*)r = tmp;', r'\1*r = tmp;', text, flags=re.M)
    text = re.sub(r'using std::swap;\s*', '', text)
    text = re.sub(r'\bswap\((\w+), (\w+)\)', r'Z80_SWAP(\1, \2)', text)
    text = fix_calls(text)
    text = text.replace('PAIR tmp = {{0, 0, 0, 0}};', 'PAIR tmp; tmp.d = 0;')
    text = re.sub(r'\b(u8|u16|s8|u32)\((?=\w)', r'(\1)(', text)
    # memory and I/O
    text = text.replace('m_data.read_byte(translate_memory_address(addr))', 'z80_read(addr)')
    text = text.replace('m_data.write_byte(translate_memory_address((u32)addr), value)', 'z80_write(addr, value)')
    text = text.replace('m_opcodes.read_byte(translate_memory_address(PCD))', 'Z80_FETCH(PC)')
    text = text.replace('m_args.read_byte(translate_memory_address(PCD))', 'Z80_FETCH(PC)')
    text = text.replace('m_io.read_byte(port)', 'z80_in(port)')
    text = text.replace('m_io.write_byte(port, value)', 'z80_out(port, value)')
    for cb in ('m_halt_cb', 'm_refresh_cb', 'm_nomreq_cb'):
        text = re.sub(r'\b%s\(' % cb, 'Z80_NOCB(', text)
    text = text.replace('daisy_call_reti_device();', '')
    return text


# 1. helpers: halt() .. illegal_2()
h0 = find(r'^inline void z80_device::halt\(\)')
h1 = find(r'^OP\(cb,00\)')
helpers = src[h0:h1]
# 2. opcode bodies
o1 = find(r'^OP\(op,ff\)') + 1
ops = src[h1:o1]
# 3. nomreq helpers, take_nmi
n0 = find(r'^void z80_device::nomreq_ir'); n1 = find(r'^}', find(r'^void z80_device::nomreq_addr')) + 1
nomreq = src[n0:n1]
t0 = find(r'^void z80_device::take_nmi'); t1 = find(r'^}', t0) + 1
take_nmi = src[t0:t1]
# 4. EXEC macro
e0 = find(r'^#define EXEC\(prefix,opcode\)'); e1 = find(r'^} while \(0\)', e0) + 1
execm = src[e0:e1]
# 5. flag tables init (body of the tables_initialised block)
i0 = find(r'u8 \*padd = &SZHVC_add'); i1 = find(r'tables_initialised = true;', i0)
init = src[i0:i1]
# The 2 x 2 x 64 KB SZHVC tables: by default each entry is computed on use
# by the same statements MAME's loop runs for it (Z80_SZHVC_TABLES keeps the
# tables). The loop body holds one block per table (padd, padc, psub, psbc).
l0 = next(k for k, l in enumerate(init) if re.search(r'for \(int newval', l))
l1 = next(k for k, l in enumerate(init) if re.search(r'^\s*psbc\+\+;', l))
lp = next(k for k in range(l1, len(init)) if re.search(r'for \(int i = 0; i < 256', init[k]))
def table_block(ptr):
    # the statements from "val = ..." before the first *ptr line to "ptr++;"
    k0 = max(k for k in range(l0, l1 + 1) if re.search(r'val = ', init[k]) and
             k < next(j for j in range(l0, l1 + 1) if '*' + ptr in init[j]))
    k1 = next(k for k in range(k0, l1 + 1) if re.search(r'\b%s\+\+;' % ptr, init[k]))
    out_ = []
    for l in init[k0:k1]:
        l = re.sub(r'\bint val\b', 'val', l).replace('*' + ptr, 'f')
        out_.append('\t' + l.strip())
    return '\n'.join(out_)
szhvc_fn = f'''static inline u8 SZHVC_ADD(u32 i)
{{
\tint oldval = (i >> 8) & 0xff, newval = i & 0xff, val; u8 f;
\tif (i >> 16) {{
{table_block('padc')}
\t}} else {{
{table_block('padd')}
\t}}
\treturn f;
}}
static inline u8 SZHVC_SUB(u32 i)
{{
\tint oldval = (i >> 8) & 0xff, newval = i & 0xff, val; u8 f;
\tif (i >> 16) {{
{table_block('psbc')}
\t}} else {{
{table_block('psub')}
\t}}
\treturn f;
}}'''
init = ['#ifdef Z80_SZHVC_TABLES'] + init[:lp] + ['#endif'] + init[lp:]
# 6. flag macros
f0 = find(r'^#define CF\s'); f1 = find(r'^#define SF\s') + 1
flags = src[f0:f1]
r0 = find(r'^#define PCD\s'); r1 = find(r'^#define WZ_L\s') + 1
regs = src[r0:r1]

names = []
for l in ops:
    m = re.match(r'OP\((\w+),(\w\w)\)', l)
    if m: names.append(f'{m.group(1)}_{m.group(2)}')

protos = [re.match(r'(static inline [^{]*\))', l).group(1) + ';'
          for l in convert(helpers).split('\n') if l.startswith('static inline')]
hdr = f'''/* Generated by tools/z80_core_from_mame.py from MAME 0.264
 * src/devices/cpu/z80/z80.cpp (license BSD-3-Clause, copyright Juergen
 * Buchmueller). Mechanical C port: same helpers, tables and opcode bodies.
 * Do not edit by hand; regenerate instead.
 *
 * The including file defines, before including this header:
 *   static u8   z80_read(u16 a);          memory read  (program space)
 *   static void z80_write(u16 a, u8 v);   memory write
 *   static u8   z80_in(u16 port);         I/O read
 *   static void z80_out(u16 port, u8 v);  I/O write
 */
#ifndef Z80_CORE_H
#define Z80_CORE_H
#include <stdint.h>
#include <stdbool.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32;

typedef union {{
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
	struct {{ u8 l,h,h2,h3; }} b;
	struct {{ u16 l,h; }} w;
#else
	struct {{ u8 h3,h2,h,l; }} b;
	struct {{ u16 h,l; }} w;
#endif
	u32 d;
}} PAIR;

{chr(10).join(flags)}

/* CPU state (MAME z80_device members, same names) */
static PAIR m_prvpc, m_pc, m_sp, m_af, m_bc, m_de, m_hl, m_ix, m_iy, m_wz;
static PAIR m_af2, m_bc2, m_de2, m_hl2;
static u8 m_r, m_r2, m_iff1, m_iff2, m_halt, m_im, m_i;
static u8 m_nmi_state, m_nmi_pending, m_irq_state;
static bool m_after_ei, m_after_ldair;
static u8 m_q, m_qtemp;
static u32 m_ea;
#ifdef Z80_ICOUNT_REG	/* the cycle budget in a callee-saved register (e.g. "$23") */
register int m_icount asm(Z80_ICOUNT_REG);
#else
static int m_icount;
#endif
#define m_m1_cycles 4
#define m_memrq_cycles 3
#define m_iorq_cycles 4

{chr(10).join(regs)}

static u8 SZ[256], SZ_BIT[256], SZP[256], SZHV_inc[256], SZHV_dec[256];
#ifdef Z80_SZHVC_TABLES
static u8 SZHVC_add[2*256*256], SZHVC_sub[2*256*256];
#define SZHVC_ADD(i) SZHVC_add[i]
#define SZHVC_SUB(i) SZHVC_sub[i]
#else
/* entry i = carry << 16 | oldval << 8 | newval, computed by MAME's own
 * table-building statements for that entry (no 256 KB of tables) */
{szhvc_fn}
#endif

#define T(icount) (m_icount -= (icount))
/* opcode and argument fetches: the including file may read them straight
 * from the fixed ROM (the recompiled code only runs from 0x0000-0x7fff) */
#ifndef Z80_FETCH
#define Z80_FETCH(a) z80_read(a)
#endif
#define Z80_NOCB(...) ((void)0)
#define LOGINT(...) ((void)0)
#define LOGUNDOC(...) ((void)0)
#define Z80_SWAP(a, b) do {{ __typeof__(a) t_ = a; a = b; b = t_; }} while (0)
/* Z80_OP_ATTR: inline (default) or e.g. __attribute__((noinline)) to keep
 * one shared copy of each opcode body (smaller code for the N64 I-cache) */
#ifndef Z80_OP_ATTR
#define Z80_OP_ATTR inline
#endif
#define OP(prefix,opcode) static Z80_OP_ATTR void prefix##_##opcode(void)

static u8 z80_read(u16 a);
static void z80_write(u16 a, u8 v);
static u8 z80_in(u16 port);
static void z80_out(u16 port, u8 v);
static void nomreq_ir(s8 cycles);
static void nomreq_addr(u16 addr, s8 cycles);
{chr(10).join(f'static Z80_OP_ATTR void {n}(void);' for n in names)}
{chr(10).join(protos)}

{chr(10).join(execm)}

static void z80_init_tables(void)
{{
{chr(10).join(init)}
}}

{re.sub(r'SZHVC_(add|sub)\[([^\]]*)\]', lambda m: f'SZHVC_{m.group(1).upper()}({m.group(2)})', convert(helpers))}

{convert(nomreq)}

{convert(take_nmi)}

{convert(ops)}

#endif
'''
hdr = hdr.replace('void z80_device::nomreq', 'static void nomreq')
out.parent.mkdir(parents=True, exist_ok=True)
out.write_text(hdr)
print(f'{out}: {len(names)} opcode bodies')
