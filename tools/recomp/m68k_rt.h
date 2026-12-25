/* Runtime of the static 68000 -> C recompiler (tools/recomp68k.py).
 * Hand-written, ROM-independent. Flags follow the MC68000 Programmer's
 * Reference Manual; where the manual says "undefined", the behaviour is the
 * one measured on the 68000 and modelled by MAME 0.264 (noted per case).
 * The generated code (build/recomp/kof98_recomp.c, ROM-derived) includes this file. */
#ifndef M68K_RT_H
#define M68K_RT_H
#include <stdint.h>
/* helpers kept out of line: one copy in the generated file instead of one
 * per instruction (code size on the N64, docs/CPU.md) */
#define RT_OUT static __attribute__((noinline, unused))

typedef struct {
    uint32_t d[8], a[8];
    uint32_t other_sp;      /* USP while in supervisor mode, SSP in user mode */
    uint32_t x, n, z, v, c; /* condition codes, 0 or 1 */
    uint32_t sys;           /* SR system byte bits: T (0x8000), S (0x2000), I (0x0700) */
    uint32_t pc;
    uint32_t stopped;       /* STOP executed */
    /* Time. The generated code counts down: left = cycles until irq_at
     * (left -= the instruction's cycles; the hardware layer is polled at an
     * instruction start when left <= 0), one load, one subtract, one store and
     * one branch per instruction on the VR4300. Cycles since the last reset
     * (MAME's totalcycles) = cyc_base + irq_at - left; the runtime moves
     * irq_at with m68k_set_irq_at and cyc_base with m68k_set_cycles. */
    int32_t left;
    int32_t ileft;          /* RECOMP_IRQCHECK: left at the start of the instruction R.ipc */
    uint32_t ipc;           /* (interrupt sampling, timing of its accesses, watchdog);
                             * bits 24-31: data accesses of that instruction so far
                             * (the hardware layer counts them; storing the PC clears them) */
    uint32_t irq_at;        /* cyc_base-relative */
    uint64_t cyc_base;
} m68k_t;

extern m68k_t R;
static inline __attribute__((always_inline)) uint32_t m68k_cur(void) { return R.irq_at - (uint32_t)R.left; }       /* cyc_base-relative */
static inline __attribute__((always_inline)) uint64_t m68k_cycles(void) { return R.cyc_base + m68k_cur(); }
static inline __attribute__((always_inline)) uint64_t m68k_istart(void) { return R.cyc_base + (R.irq_at - (uint32_t)R.ileft); }
/* the instruction about to run starts now */
static inline void m68k_mark_start(uint32_t pc) { R.ipc = pc; R.ileft = R.left; }
#define M68K_IPC() (R.ipc & 0xffffffu)
/* new count since reset (exception, reset): also the start of the next instruction */
static inline void m68k_set_cycles(uint64_t c) {
    uint64_t t = R.cyc_base + R.irq_at;                /* the poll keeps its time */
    R.cyc_base = c; R.irq_at = t <= c ? 0 : t - c >= 0x7fffffffu ? 0x7fffffffu : (uint32_t)(t - c);
    R.left = (int32_t)R.irq_at; R.ileft = R.left;
}
/* next poll at power-on-reset-relative cycle t (clamped to now .. now + 2^31) */
static inline void m68k_set_irq_at(uint64_t t) {
    uint32_t cur = m68k_cur(), ist = R.irq_at - (uint32_t)R.ileft;
    uint64_t now = R.cyc_base + cur;
    uint32_t at = t <= now ? cur : t - now >= 0x7fffffffu ? cur + 0x7fffffffu : cur + (uint32_t)(t - now);
    R.irq_at = at; R.left = (int32_t)(at - cur); R.ileft = (int32_t)(at - ist);
}
/* the interrupt mask changed (set_sr): the runtime re-arms its poll */
void m68k_mask_changed(void);

/* host memory interface (bench or N64 hardware layer); 24-bit addresses */
uint8_t  mr8(uint32_t a);
uint16_t mr16(uint32_t a);
void     mw8(uint32_t a, uint8_t v);
void     mw16(uint32_t a, uint16_t v);
/* 68000 long accesses: two word cycles, high word first. M68K_BUS32 (the
 * N64 builds; the host checks of src/neo/neo_hw.c): the bus layer takes
 * both in one call (neo_hw.c: work RAM and cached ROM without more calls,
 * everything else as the two word accesses) */
#if defined(N64) && !defined(M68K_BUS16)
#define M68K_BUS32 1
#endif
#ifdef M68K_BUS32
uint32_t mr32(uint32_t a);
void     mw32(uint32_t a, uint32_t v);
#else
RT_OUT uint32_t mr32(uint32_t a) { uint32_t h = mr16(a); return h << 16 | mr16(a + 2); }
RT_OUT void mw32(uint32_t a, uint32_t v) { mw16(a, v >> 16); mw16(a + 2, (uint16_t)v); }
#endif

/* exceptions the recompiled code cannot continue from on its own */
uint32_t m68k_exception(uint32_t vector, uint32_t return_pc);
void m68k_reset_instruction(void);

RT_OUT uint32_t get_sr(void) {
    return R.sys | R.x << 4 | R.n << 3 | R.z << 2 | R.v << 1 | R.c;
}
RT_OUT void set_ccr(uint32_t v) {
    R.x = v >> 4 & 1; R.n = v >> 3 & 1; R.z = v >> 2 & 1; R.v = v >> 1 & 1; R.c = v & 1;
}
RT_OUT void set_sr(uint32_t v) {
    uint32_t olds = R.sys & 0x2000;
    v &= 0xa71f;
    set_ccr(v);
    uint32_t oldi = R.sys & 0x0700;
    R.sys = v & 0xa700;
    if ((R.sys & 0x0700) != oldi) m68k_mask_changed();
    if ((R.sys & 0x2000) != olds) { uint32_t t = R.a[7]; R.a[7] = R.other_sp; R.other_sp = t; }
}

#define SX8(v)  ((uint32_t)(int32_t)(int8_t)(v))
#define SX16(v) ((uint32_t)(int32_t)(int16_t)(v))

/* size-generic helpers: m = mask (0xff, 0xffff, 0xffffffff), s = sign bit; the carry of ADD/ADDX/SUBX is the bit
 * past the width, bit s << 1 of the 64-bit sum (no __builtin_ctz: a variable s calls libgcc __ctzdi2 on the N64) */
RT_OUT uint32_t f_logic(uint32_t r, uint32_t m, uint32_t s) {
    r &= m; R.n = (r & s) != 0; R.z = r == 0; R.v = 0; R.c = 0; return r;
}
/* the same, inline (hot chunks: recomp68k.py --hot) */
static inline __attribute__((always_inline, unused)) uint32_t f_logic_i(uint32_t r, uint32_t m, uint32_t s) {
    r &= m; R.n = (r & s) != 0; R.z = r == 0; R.v = 0; R.c = 0; return r;
}
RT_OUT uint32_t f_add(uint32_t d, uint32_t src, uint32_t m, uint32_t s) {
    d &= m; src &= m;
    uint64_t full = (uint64_t)d + src;
    uint32_t r = (uint32_t)full & m;
    R.c = R.x = (full & ((uint64_t)s << 1)) != 0;
    R.v = ((src ^ r) & (d ^ r) & s) != 0;
    R.n = (r & s) != 0; R.z = r == 0;
    return r;
}
RT_OUT uint32_t f_sub(uint32_t d, uint32_t src, uint32_t m, uint32_t s) {
    d &= m; src &= m;
    uint32_t r = (d - src) & m;
    R.c = R.x = src > d;
    R.v = ((src ^ d) & (r ^ d) & s) != 0;
    R.n = (r & s) != 0; R.z = r == 0;
    return r;
}
RT_OUT void f_cmp(uint32_t d, uint32_t src, uint32_t m, uint32_t s) {
    d &= m; src &= m;
    uint32_t r = (d - src) & m;
    R.c = src > d;
    R.v = ((src ^ d) & (r ^ d) & s) != 0;
    R.n = (r & s) != 0; R.z = r == 0;
}
RT_OUT uint32_t f_addx(uint32_t d, uint32_t src, uint32_t m, uint32_t s) {
    d &= m; src &= m;
    uint64_t full = (uint64_t)d + src + R.x;
    uint32_t r = (uint32_t)full & m;
    R.c = R.x = (full & ((uint64_t)s << 1)) != 0;
    R.v = ((src ^ r) & (d ^ r) & s) != 0;
    R.n = (r & s) != 0; if (r) R.z = 0;
    return r;
}
RT_OUT uint32_t f_subx(uint32_t d, uint32_t src, uint32_t m, uint32_t s) {
    d &= m; src &= m;
    uint64_t full = (uint64_t)d - src - R.x;
    uint32_t r = (uint32_t)full & m;
    R.c = R.x = (full & ((uint64_t)s << 1)) != 0;
    R.v = ((src ^ d) & (r ^ d) & s) != 0;
    R.n = (r & s) != 0; if (r) R.z = 0;
    return r;
}
RT_OUT uint32_t f_neg(uint32_t d, uint32_t m, uint32_t s) { return f_sub(0, d, m, s); }
RT_OUT uint32_t f_negx(uint32_t d, uint32_t m, uint32_t s) { return f_subx(0, d, m, s); }

/* BCD (MAME 0.264 / 68000 silicon: V from the decimal correction, N = bit 7,
 * Z cleared only when the result is non-zero) */
RT_OUT uint32_t f_abcd(uint32_t d, uint32_t s) {
    uint32_t uncorrected = (s & 0xff) + (d & 0xff) + R.x;
    uint32_t r = (s & 0x0f) + (d & 0x0f) + R.x;
    if (r > 9) r += 6;
    r += (s & 0xf0) + (d & 0xf0);
    R.c = R.x = r > 0x99;
    if (R.c) r -= 0xa0;
    R.v = (~uncorrected & r & 0x80) != 0;
    r &= 0xff; R.n = r >> 7; if (r) R.z = 0;
    return r;
}
RT_OUT uint32_t f_sbcd(uint32_t d, uint32_t s) {
    uint32_t uncorrected = (d & 0xff) - (s & 0xff) - R.x;
    uint32_t r = (d & 0x0f) - (s & 0x0f) - R.x;
    if (r > 9) r -= 6;
    r += (d & 0xf0) - (s & 0xf0);
    R.c = R.x = r > 0x99;
    if (R.c) r += 0xa0;
    R.v = (uncorrected & ~r & 0x80) != 0;
    r &= 0xff; R.n = r >> 7; if (r) R.z = 0;
    return r;
}

static inline int cond(int cc) {
    switch (cc) {
    case 0: return 1;               case 1: return 0;
    case 2: return !R.c && !R.z;    case 3: return R.c || R.z;
    case 4: return !R.c;            case 5: return R.c;
    case 6: return !R.z;            case 7: return R.z;
    case 8: return !R.v;            case 9: return R.v;
    case 10: return !R.n;           case 11: return R.n;
    case 12: return R.n == R.v;     case 13: return R.n != R.v;
    case 14: return !R.z && R.n == R.v;
    default: return R.z || R.n != R.v;
    }
}

/* shifts and rotates: cnt already reduced (register count mod 64) */
RT_OUT uint32_t f_asl(uint32_t d, uint32_t cnt, uint32_t m, uint32_t s) {
    d &= m;
    if (!cnt) { R.c = 0; R.v = 0; R.n = (d & s) != 0; R.z = d == 0; return d; }
    uint32_t r = d, v = 0;
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t c = (r & s) != 0;
        r = (r << 1) & m;
        if (((r & s) != 0) != c) v = 1;
        R.c = R.x = c;
    }
    R.v = v; R.n = (r & s) != 0; R.z = r == 0;
    return r;
}
RT_OUT uint32_t f_asr(uint32_t d, uint32_t cnt, uint32_t m, uint32_t s) {
    d &= m;
    if (!cnt) { R.c = 0; R.v = 0; R.n = (d & s) != 0; R.z = d == 0; return d; }
    uint32_t r = d, sign = d & s;
    for (uint32_t i = 0; i < cnt; i++) { R.c = R.x = r & 1; r = (r >> 1) | sign; }
    R.v = 0; R.n = (r & s) != 0; R.z = r == 0;
    return r;
}
RT_OUT uint32_t f_lsl(uint32_t d, uint32_t cnt, uint32_t m, uint32_t s) {
    d &= m;
    if (!cnt) { R.c = 0; R.v = 0; R.n = (d & s) != 0; R.z = d == 0; return d; }
    uint32_t r = d;
    for (uint32_t i = 0; i < cnt; i++) { R.c = R.x = (r & s) != 0; r = (r << 1) & m; }
    R.v = 0; R.n = (r & s) != 0; R.z = r == 0;
    return r;
}
RT_OUT uint32_t f_lsr(uint32_t d, uint32_t cnt, uint32_t m, uint32_t s) {
    d &= m;
    if (!cnt) { R.c = 0; R.v = 0; R.n = (d & s) != 0; R.z = d == 0; return d; }
    uint32_t r = d;
    for (uint32_t i = 0; i < cnt; i++) { R.c = R.x = r & 1; r >>= 1; }
    R.v = 0; R.n = (r & s) != 0; R.z = r == 0;
    return r;
}
RT_OUT uint32_t f_rol(uint32_t d, uint32_t cnt, uint32_t m, uint32_t s) {
    d &= m; uint32_t r = d;
    R.c = 0;
    for (uint32_t i = 0; i < cnt; i++) { uint32_t c = (r & s) != 0; r = ((r << 1) | c) & m; R.c = c; }
    R.v = 0; R.n = (r & s) != 0; R.z = r == 0;
    return r;
}
RT_OUT uint32_t f_ror(uint32_t d, uint32_t cnt, uint32_t m, uint32_t s) {
    d &= m; uint32_t r = d;
    R.c = 0;
    for (uint32_t i = 0; i < cnt; i++) { uint32_t c = r & 1; r = (r >> 1) | (c ? s : 0); R.c = c; }
    R.v = 0; R.n = (r & s) != 0; R.z = r == 0;
    return r;
}
RT_OUT uint32_t f_roxl(uint32_t d, uint32_t cnt, uint32_t m, uint32_t s) {
    d &= m; uint32_t r = d;
    for (uint32_t i = 0; i < cnt; i++) { uint32_t c = (r & s) != 0; r = ((r << 1) | R.x) & m; R.x = c; }
    R.c = R.x; R.v = 0; R.n = (r & s) != 0; R.z = r == 0;
    return r;
}
RT_OUT uint32_t f_roxr(uint32_t d, uint32_t cnt, uint32_t m, uint32_t s) {
    d &= m; uint32_t r = d;
    for (uint32_t i = 0; i < cnt; i++) { uint32_t c = r & 1; r = (r >> 1) | (R.x ? s : 0); R.x = c; }
    R.c = R.x; R.v = 0; R.n = (r & s) != 0; R.z = r == 0;
    return r;
}

/* data-dependent instruction times (clock periods beyond the fixed part in
 * tools/m68k_cycles.py). MULU/MULS: MC68000 User's Manual (2 per bit of the
 * source / per 01-10 pair of the source with a 0 appended). DIVU/DIVS: the
 * 68000's division microcode as analysed by J. Cwik ("68000 division
 * timing"); checked against MAME 0.264 through the bench's cycle counts. */
/* the ones of 16 bits, without libgcc's table (the VR4300 has no such instruction) */
static inline uint32_t rt_pop16(uint32_t x) { x -= x >> 1 & 0x5555u; x = (x & 0x3333u) + (x >> 2 & 0x3333u); x = (x + (x >> 4)) & 0x0f0fu; return (x + (x >> 8)) & 31u; }
RT_OUT uint32_t cyc_mulu(uint32_t src) { return 2u * rt_pop16(src & 0xffffu); }
RT_OUT uint32_t cyc_muls(uint32_t src) {
    uint32_t x = (src & 0xffffu) << 1;
    return 2u * rt_pop16((x ^ (x >> 1)) & 0xffffu);
}
RT_OUT uint32_t cyc_divu(uint32_t dividend, uint32_t divisor) {
    divisor &= 0xffffu;
    if ((dividend >> 16) >= divisor) return 10;
    uint32_t mcycles = 38, hdivisor = divisor << 16;
    for (int i = 0; i < 15; i++) {
        uint32_t temp = dividend;
        dividend <<= 1;
        if ((int32_t)temp < 0) dividend -= hdivisor;
        else {
            mcycles += 2;
            if (dividend >= hdivisor) { dividend -= hdivisor; mcycles--; }
        }
    }
    return mcycles * 2;
}
RT_OUT uint32_t cyc_divs(uint32_t dividend_u, uint32_t divisor_u) {
    int32_t dividend = (int32_t)dividend_u; int16_t divisor = (int16_t)divisor_u;
    uint32_t mcycles = 6;
    if (dividend < 0) mcycles++;
    uint32_t adend = dividend < 0 ? 0u - (uint32_t)dividend : (uint32_t)dividend;
    uint32_t asor = divisor < 0 ? (uint32_t)(-(int32_t)divisor) : (uint32_t)divisor;
    if ((adend >> 16) >= asor) return (mcycles + 2) * 2;
    mcycles += 55;
    if (divisor >= 0) { if (dividend >= 0) mcycles--; else mcycles++; }
    uint32_t aquot = adend / asor;
    for (int i = 0; i < 15; i++) { if ((int16_t)aquot >= 0) mcycles++; aquot <<= 1; }
    return mcycles * 2;
}

/* stack */
RT_OUT void push16(uint32_t v) { R.a[7] -= 2; mw16(R.a[7], (uint16_t)v); }
RT_OUT void push32(uint32_t v) { R.a[7] -= 4; mw32(R.a[7], v); }
RT_OUT uint32_t pop16(void) { uint32_t v = mr16(R.a[7]); R.a[7] += 2; return v; }
RT_OUT uint32_t pop32(void) { uint32_t v = mr32(R.a[7]); R.a[7] += 4; return v; }

#define PC_STOP 0xffffffffu      /* STOP: wait for an interrupt */
#define PC_FAULT 0xfffffffeu     /* exception the recompiled code does not model */
#endif
