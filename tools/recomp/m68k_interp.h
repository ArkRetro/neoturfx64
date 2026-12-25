/* 68000 interpreter for the PCs the static recompiler did not translate
 * (docs/CPU.md, "Interprete de respaldo"). Included once, at the end of the
 * generated main file (tools/recomp68k.py), so every build that links the
 * recompiled code has it with no build change.
 *
 * Instruction semantics, flags, "undefined" flag behaviour, data-dependent
 * times and bus-access order follow the MAME 0.264 68000 core (devices/cpu/
 * m68000: m68000.cpp, m68000.lst, m68000gen.py, the microcode the hardware
 * layer's access-timing tables come from, tools/m68k_mame_irq.py), at the
 * granularity of the recompiled code: the same decode (tools/m68k.py), the
 * same instruction times (tools/m68k_cycles.py) and the same accesses in the
 * same order as the C that tools/recomp68k.py emits for the instruction, so a
 * run through the interpreter and one through the recompiled code are the
 * same run (checked by tools/check_chain.sh with reduced recompiled code).
 * MAME's own core is a 4 MB microcode state machine that does not fit the
 * N64 build (docs/CPU.md); this is the instruction-level equivalent.
 *
 * MAME 0.264 m68000: license BSD-3-Clause, copyright-holders Olivier
 * Galibert (see THIRD_PARTY.md).
 *
 * Interface: m68k_interp(pc) runs instructions from pc, at least one, until
 * the next instruction start has recompiled code (returns its PC), an
 * interrupt poll asks for an interrupt or reset (returns the PC as the
 * recompiled code does), or an exception / STOP / unreadable code ends the
 * run as it ends recompiled code (m68k_exception's result, PC_STOP,
 * PC_FAULT with m68k_exc_raised set). */
#ifndef M68K_INTERP_H
#define M68K_INTERP_H

/* program words (no bus access, no time: the hardware layer's code view) */
uint16_t neo_code_word(uint32_t a) __attribute__((weak));
#ifdef RECOMP_PROFILE
void recomp_prof(uint32_t pc);
#endif

uint64_t m68k_interp_insns, m68k_interp_runs;   /* instructions run here, runs */
int m68k_exc_raised;

enum { K_D, K_A, K_IND, K_POST, K_PRE, K_DISP, K_IDX, K_ABSW, K_ABSL, K_PCDISP, K_PCIDX, K_IMM, K_SR, K_CCR, K_USP, K_REGS, K_NONE };
#define KB(k) (1u << (k))
#define C_MEM (KB(K_IND) | KB(K_POST) | KB(K_PRE) | KB(K_DISP) | KB(K_IDX) | KB(K_ABSW) | KB(K_ABSL))
#define C_DATA (C_MEM | KB(K_D) | KB(K_PCDISP) | KB(K_PCIDX) | KB(K_IMM))
#define C_DATANOIMM (C_MEM | KB(K_D) | KB(K_PCDISP) | KB(K_PCIDX))
#define C_DA (C_MEM | KB(K_D))
#define C_MA C_MEM
#define C_ALT (C_MEM | KB(K_D) | KB(K_A))
#define C_CTL (KB(K_IND) | KB(K_DISP) | KB(K_IDX) | KB(K_ABSW) | KB(K_ABSL) | KB(K_PCDISP) | KB(K_PCIDX))
#define C_R2M (KB(K_IND) | KB(K_DISP) | KB(K_IDX) | KB(K_ABSW) | KB(K_ABSL) | KB(K_PRE))
#define C_M2R (KB(K_IND) | KB(K_DISP) | KB(K_IDX) | KB(K_ABSW) | KB(K_ABSL) | KB(K_PCDISP) | KB(K_PCIDX) | KB(K_POST))

typedef struct { uint8_t k, n, xa, xn, xl; int32_t d; uint32_t v; } iop_t;

enum {
    I_ILLEGAL, I_LINEA, I_LINEF, I_MOVEP, I_BTST, I_BCHG, I_BCLR, I_BSET,
    I_ORI, I_ANDI, I_SUBI, I_ADDI, I_EORI, I_CMPI, I_MOVE, I_MOVEA,
    I_DBCC, I_SCC, I_ADDQ, I_SUBQ, I_BRA, I_BSR, I_BCC, I_MOVEQ,
    I_DIVU, I_DIVS, I_MULU, I_MULS, I_SBCD, I_ABCD, I_EXG, I_OR, I_AND,
    I_ADDA, I_SUBA, I_ADDX, I_SUBX, I_ADD, I_SUB, I_CMPA, I_CMPM, I_EOR, I_CMP,
    I_ASL, I_ASR, I_LSL, I_LSR, I_ROXL, I_ROXR, I_ROL, I_ROR,
    I_LEA, I_CHK, I_NEGX, I_CLR, I_NEG, I_NOT, I_NBCD, I_SWAP, I_PEA, I_EXT,
    I_MOVEM, I_TAS, I_TST, I_TRAP, I_LINK, I_UNLK, I_RESET, I_NOP, I_STOP,
    I_RTE, I_RTS, I_TRAPV, I_RTR, I_JSR, I_JMP
};

typedef struct {
    uint32_t addr, len, target;
    uint8_t op, sz, cc, nops, shortb;   /* sz: 0 none, 1 byte, 2 word, 4 long */
    iop_t o[2];
} iins_t;

/* ---- decode (tools/m68k.py, Decoder) ---- */
typedef struct { uint32_t pos; int bad; } idec_t;
static uint32_t ix_ext(idec_t *s) {
    if (!neo_code_word) { s->bad = 1; return 0; }
    uint32_t v = neo_code_word(s->pos & 0xffffffu); s->pos += 2; return v;
}
static int32_t ix_s8(uint32_t v) { return (int8_t)v; }
static int32_t ix_s16(uint32_t v) { return (int16_t)v; }
#define ILLEGAL_ 1
static int ix_imm(idec_t *s, int sz, uint32_t *v) {
    if (sz == 1) { *v = ix_ext(s) & 0xff; return 0; }
    if (sz == 2) { *v = ix_ext(s); return 0; }
    if (sz == 4) { uint32_t h = ix_ext(s); *v = h << 16 | ix_ext(s); return 0; }
    return ILLEGAL_;
}
static int ix_ea(idec_t *s, int mode, int reg, int sz, iop_t *o) {
    o->n = (uint8_t)reg; o->d = 0; o->v = 0; o->xa = o->xn = o->xl = 0;
    switch (mode) {
    case 0: o->k = K_D; return 0;
    case 1: o->k = K_A; return 0;
    case 2: o->k = K_IND; return 0;
    case 3: o->k = K_POST; return 0;
    case 4: o->k = K_PRE; return 0;
    case 5: o->k = K_DISP; o->d = ix_s16(ix_ext(s)); return 0;
    case 6: { uint32_t e = ix_ext(s); o->k = K_IDX; o->d = ix_s8(e & 0xff); o->xa = (e & 0x8000) != 0; o->xn = e >> 12 & 7; o->xl = (e & 0x800) != 0; return 0; }
    }
    switch (reg) {
    case 0: o->k = K_ABSW; o->v = (uint32_t)ix_s16(ix_ext(s)); return 0;
    case 1: { uint32_t h = ix_ext(s); o->k = K_ABSL; o->v = h << 16 | ix_ext(s); return 0; }
    case 2: { uint32_t b = s->pos; o->k = K_PCDISP; o->v = b + (uint32_t)ix_s16(ix_ext(s)); return 0; }
    case 3: { uint32_t b = s->pos, e = ix_ext(s); o->k = K_PCIDX; o->v = b; o->d = ix_s8(e & 0xff); o->xa = (e & 0x8000) != 0; o->xn = e >> 12 & 7; o->xl = (e & 0x800) != 0; return 0; }
    case 4: if (!sz) return ILLEGAL_; o->k = K_IMM; return ix_imm(s, sz, &o->v);
    }
    return ILLEGAL_;
}
static int ix_need(const iop_t *o, uint32_t cls) { return (cls >> o->k & 1) ? 0 : ILLEGAL_; }
#define EA_(sz_, o_) do { if (ix_ea(s, mode, reg, (sz_), (o_))) return ILLEGAL_; } while (0)
#define NEED_(o_, c_) do { if (ix_need((o_), (c_))) return ILLEGAL_; } while (0)
static void ix_set(iop_t *o, int k, int n, uint32_t v) { o->k = (uint8_t)k; o->n = (uint8_t)n; o->v = v; o->d = 0; o->xa = o->xn = o->xl = 0; }

static int ix_dec4(idec_t *s, iins_t *i, uint32_t w, int mode, int reg, int r9, int sz) {
    static const uint8_t SZ[4] = {1, 2, 4, 0};
    if ((w & 0x1c0) == 0x1c0) {
        if (mode == 0 || mode == 1 || mode == 3 || mode == 4 || (mode == 7 && reg == 4)) return ILLEGAL_;
        i->op = I_LEA; i->sz = 4; EA_(0, &i->o[0]); ix_set(&i->o[1], K_A, r9, 0); i->nops = 2; return 0;
    }
    if ((w & 0x1c0) == 0x180) { i->op = I_CHK; i->sz = 2; EA_(2, &i->o[0]); NEED_(&i->o[0], C_DATA); ix_set(&i->o[1], K_D, r9, 0); i->nops = 2; return 0; }
    if (w & 0x100) return ILLEGAL_;
    int sub = w >> 8 & 0xf;
    if ((sub == 0 || sub == 2 || sub == 4 || sub == 6) && sz != 3) {
        i->op = sub == 0 ? I_NEGX : sub == 2 ? I_CLR : sub == 4 ? I_NEG : I_NOT; i->sz = SZ[sz];
        EA_(SZ[sz], &i->o[0]); NEED_(&i->o[0], C_DA); i->nops = 1; return 0;
    }
    if (sub == 0 && sz == 3) { i->op = I_MOVE; i->sz = 2; ix_set(&i->o[0], K_SR, 0, 0); EA_(2, &i->o[1]); NEED_(&i->o[1], C_DA); i->nops = 2; return 0; }
    if (sub == 2 && sz == 3) return ILLEGAL_;
    if (sub == 4 && sz == 3) { i->op = I_MOVE; i->sz = 2; EA_(2, &i->o[0]); NEED_(&i->o[0], C_DATA); ix_set(&i->o[1], K_CCR, 0, 0); i->nops = 2; return 0; }
    if (sub == 6 && sz == 3) { i->op = I_MOVE; i->sz = 2; EA_(2, &i->o[0]); NEED_(&i->o[0], C_DATA); ix_set(&i->o[1], K_SR, 0, 0); i->nops = 2; return 0; }
    if (sub == 8) {
        if (sz == 0) { i->op = I_NBCD; i->sz = 1; EA_(1, &i->o[0]); NEED_(&i->o[0], C_DA); i->nops = 1; return 0; }
        if (sz == 1) {
            if (mode == 0) { i->op = I_SWAP; i->sz = 2; ix_set(&i->o[0], K_D, reg, 0); i->nops = 1; return 0; }
            i->op = I_PEA; i->sz = 4; EA_(0, &i->o[0]); NEED_(&i->o[0], C_CTL); i->nops = 1; return 0;
        }
        if (mode == 0) { i->op = I_EXT; i->sz = sz == 2 ? 2 : 4; ix_set(&i->o[0], K_D, reg, 0); i->nops = 1; return 0; }
        int size = sz == 2 ? 2 : 4;
        uint32_t mask = ix_ext(s);
        if (mode == 4) { uint32_t r = 0; for (int b = 0; b < 16; b++) if (mask >> b & 1) r |= 1u << (15 - b); mask = r; }
        i->op = I_MOVEM; i->sz = (uint8_t)size; ix_set(&i->o[0], K_REGS, 0, mask); EA_(size, &i->o[1]); NEED_(&i->o[1], C_R2M); i->nops = 2; return 0;
    }
    if (sub == 10) {
        if (w == 0x4afc) return ILLEGAL_;
        if (sz == 3) { i->op = I_TAS; i->sz = 1; EA_(1, &i->o[0]); NEED_(&i->o[0], C_DA); i->nops = 1; return 0; }
        i->op = I_TST; i->sz = SZ[sz]; EA_(SZ[sz], &i->o[0]); NEED_(&i->o[0], C_DA); i->nops = 1; return 0;
    }
    if (sub == 12) {
        if (sz < 2) return ILLEGAL_;
        int size = sz == 2 ? 2 : 4;
        uint32_t mask = ix_ext(s);
        i->op = I_MOVEM; i->sz = (uint8_t)size; EA_(size, &i->o[0]); NEED_(&i->o[0], C_M2R); ix_set(&i->o[1], K_REGS, 0, mask); i->nops = 2; return 0;
    }
    if (sub == 14) {
        if (sz == 1) {
            int lo = w & 0x3f;
            if (lo < 0x10) { i->op = I_TRAP; ix_set(&i->o[0], K_IMM, 0, lo & 15); i->nops = 1; return 0; }
            if (lo < 0x18) { i->op = I_LINK; ix_set(&i->o[0], K_A, reg, 0); ix_set(&i->o[1], K_IMM, 0, (uint32_t)ix_s16(ix_ext(s))); i->nops = 2; return 0; }
            if (lo < 0x20) { i->op = I_UNLK; ix_set(&i->o[0], K_A, reg, 0); i->nops = 1; return 0; }
            if (lo < 0x28) { i->op = I_MOVE; i->sz = 4; ix_set(&i->o[0], K_A, reg, 0); ix_set(&i->o[1], K_USP, 0, 0); i->nops = 2; return 0; }
            if (lo < 0x30) { i->op = I_MOVE; i->sz = 4; ix_set(&i->o[0], K_USP, 0, 0); ix_set(&i->o[1], K_A, reg, 0); i->nops = 2; return 0; }
            switch (lo) {
            case 0x30: i->op = I_RESET; return 0;
            case 0x31: i->op = I_NOP; return 0;
            case 0x32: i->op = I_STOP; ix_set(&i->o[0], K_IMM, 0, ix_ext(s)); i->nops = 1; return 0;
            case 0x33: i->op = I_RTE; return 0;
            case 0x35: i->op = I_RTS; return 0;
            case 0x36: i->op = I_TRAPV; return 0;
            case 0x37: i->op = I_RTR; return 0;
            }
            return ILLEGAL_;
        }
        if (sz == 2 || sz == 3) {
            if (mode == 0 || mode == 1 || mode == 3 || mode == 4 || (mode == 7 && reg == 4)) return ILLEGAL_;
            EA_(0, &i->o[0]); i->nops = 1;
            i->op = sz == 2 ? I_JSR : I_JMP;
            return 0;
        }
    }
    return ILLEGAL_;
}

static int ix_dec1(idec_t *s, iins_t *i, uint32_t w) {
    static const uint8_t SZ[4] = {1, 2, 4, 0};
    int hi = w >> 12, mode = w >> 3 & 7, reg = w & 7, r9 = w >> 9 & 7, sz = w >> 6 & 3;
    i->nops = 0;
    if (hi == 0) {
        if (w & 0x100) {
            if (mode == 1) {
                int32_t d = ix_s16(ix_ext(s));
                i->op = I_MOVEP; i->sz = (w & 0x40) ? 4 : 2; i->nops = 2;
                if (w & 0x80) { ix_set(&i->o[0], K_D, r9, 0); ix_set(&i->o[1], K_DISP, reg, 0); i->o[1].d = d; }
                else { ix_set(&i->o[0], K_DISP, reg, 0); i->o[0].d = d; ix_set(&i->o[1], K_D, r9, 0); }
                return 0;
            }
            i->op = (uint8_t)(I_BTST + sz); ix_set(&i->o[0], K_D, r9, 0); EA_(1, &i->o[1]); NEED_(&i->o[1], sz == 0 ? C_DATA : C_DA); i->nops = 2;
            return 0;
        }
        int top = w >> 9 & 7;
        if (top == 4) {
            i->op = (uint8_t)(I_BTST + sz);
            uint32_t bit = ix_ext(s) & 0xff;
            ix_set(&i->o[0], K_IMM, 0, bit); EA_(1, &i->o[1]); NEED_(&i->o[1], sz == 0 ? C_DATANOIMM : C_DA); i->nops = 2;
            return 0;
        }
        if (sz == 3) return ILLEGAL_;
        static const int8_t nm[8] = {I_ORI, I_ANDI, I_SUBI, I_ADDI, -1, I_EORI, I_CMPI, -1};
        if (nm[top] < 0) return ILLEGAL_;
        i->op = (uint8_t)nm[top];
        if ((w & 0x3f) == 0x3c && (i->op == I_ORI || i->op == I_ANDI || i->op == I_EORI)) {
            i->nops = 2;
            if (sz == 0) { ix_set(&i->o[0], K_IMM, 0, ix_ext(s) & 0xff); ix_set(&i->o[1], K_CCR, 0, 0); i->sz = 0; return 0; }
            if (sz == 1) { ix_set(&i->o[0], K_IMM, 0, ix_ext(s)); ix_set(&i->o[1], K_SR, 0, 0); i->sz = 0; return 0; }
            return ILLEGAL_;
        }
        i->sz = SZ[sz]; uint32_t v;
        if (ix_imm(s, i->sz, &v)) return ILLEGAL_;
        ix_set(&i->o[0], K_IMM, 0, v); EA_(i->sz, &i->o[1]); NEED_(&i->o[1], C_DA); i->nops = 2;
        return 0;
    }
    if (hi == 1 || hi == 2 || hi == 3) {
        int size = hi == 1 ? 1 : hi == 3 ? 2 : 4;
        EA_(size, &i->o[0]);
        int dmode = w >> 6 & 7;
        if (dmode == 7 && r9 > 1) return ILLEGAL_;
        if (ix_ea(s, dmode, r9, size, &i->o[1])) return ILLEGAL_;
        if (size == 1 && i->o[0].k == K_A) return ILLEGAL_;
        if (dmode != 1) NEED_(&i->o[1], C_DA);
        if (dmode == 1) { if (size == 1) return ILLEGAL_; i->op = I_MOVEA; }
        else i->op = I_MOVE;
        i->sz = (uint8_t)size; i->nops = 2;
        return 0;
    }
    if (hi == 4) return ix_dec4(s, i, w, mode, reg, r9, sz);
    if (hi == 5) {
        if (sz == 3) {
            int c = w >> 8 & 15;
            if (mode == 1) {
                int32_t d = ix_s16(ix_ext(s));
                i->op = I_DBCC; i->cc = (uint8_t)c; ix_set(&i->o[0], K_D, reg, 0); i->nops = 1;
                i->target = (i->addr + 2 + (uint32_t)d) & 0xffffffu;
                return 0;
            }
            i->op = I_SCC; i->cc = (uint8_t)c; i->sz = 1; EA_(1, &i->o[0]); NEED_(&i->o[0], C_DA); i->nops = 1;
            return 0;
        }
        int q = r9 ? r9 : 8;
        i->op = (w & 0x100) ? I_SUBQ : I_ADDQ; i->sz = SZ[sz];
        ix_set(&i->o[0], K_IMM, 0, (uint32_t)q); EA_(SZ[sz], &i->o[1]); NEED_(&i->o[1], sz == 0 ? C_DA : C_ALT); i->nops = 2;
        return 0;
    }
    if (hi == 6) {
        int c = w >> 8 & 15; int32_t d = ix_s8(w & 0xff);
        if (d == 0) d = ix_s16(ix_ext(s));
        else if (d == -1) return ILLEGAL_;
        i->target = (i->addr + 2 + (uint32_t)d) & 0xffffffu;
        if (c == 0) i->op = I_BRA; else if (c == 1) i->op = I_BSR; else { i->op = I_BCC; i->cc = (uint8_t)c; }
        i->shortb = (w & 0xff) != 0;
        return 0;
    }
    if (hi == 7) {
        if (w & 0x100) return ILLEGAL_;
        i->op = I_MOVEQ; i->sz = 4; ix_set(&i->o[0], K_IMM, 0, (uint32_t)ix_s8(w & 0xff)); ix_set(&i->o[1], K_D, r9, 0); i->nops = 2;
        return 0;
    }
    if (hi == 8 || hi == 12) {
        if (sz == 3) {
            i->op = hi == 8 ? ((w >> 8 & 1) ? I_DIVS : I_DIVU) : ((w >> 8 & 1) ? I_MULS : I_MULU);
            i->sz = 2; EA_(2, &i->o[0]); NEED_(&i->o[0], C_DATA); ix_set(&i->o[1], K_D, r9, 0); i->nops = 2;
            return 0;
        }
        if ((w & 0x1f0) == 0x100) {
            i->op = hi == 8 ? I_SBCD : I_ABCD; i->sz = 1; i->nops = 2;
            if (w & 8) { ix_set(&i->o[0], K_PRE, reg, 0); ix_set(&i->o[1], K_PRE, r9, 0); }
            else { ix_set(&i->o[0], K_D, reg, 0); ix_set(&i->o[1], K_D, r9, 0); }
            return 0;
        }
        if (hi == 12 && (w & 0x130) == 0x100) {
            int opm = w >> 3 & 0x1f;
            i->op = I_EXG; i->sz = 4; i->nops = 2;
            if (opm == 0x08) { ix_set(&i->o[0], K_D, r9, 0); ix_set(&i->o[1], K_D, reg, 0); return 0; }
            if (opm == 0x09) { ix_set(&i->o[0], K_A, r9, 0); ix_set(&i->o[1], K_A, reg, 0); return 0; }
            if (opm == 0x11) { ix_set(&i->o[0], K_D, r9, 0); ix_set(&i->o[1], K_A, reg, 0); return 0; }
            return ILLEGAL_;
        }
        i->op = hi == 8 ? I_OR : I_AND; i->sz = SZ[sz]; i->nops = 2;
        if (w & 0x100) { ix_set(&i->o[0], K_D, r9, 0); EA_(i->sz, &i->o[1]); NEED_(&i->o[1], C_MA); }
        else { EA_(i->sz, &i->o[0]); NEED_(&i->o[0], C_DATA); ix_set(&i->o[1], K_D, r9, 0); }
        return 0;
    }
    if (hi == 9 || hi == 13) {
        int add = hi == 13;
        if (sz == 3) {
            i->op = add ? I_ADDA : I_SUBA; i->sz = (w & 0x100) ? 4 : 2; EA_(i->sz, &i->o[0]); ix_set(&i->o[1], K_A, r9, 0); i->nops = 2;
            return 0;
        }
        i->sz = SZ[sz]; i->nops = 2;
        if ((w & 0x130) == 0x100) {
            i->op = add ? I_ADDX : I_SUBX;
            if (w & 8) { ix_set(&i->o[0], K_PRE, reg, 0); ix_set(&i->o[1], K_PRE, r9, 0); }
            else { ix_set(&i->o[0], K_D, reg, 0); ix_set(&i->o[1], K_D, r9, 0); }
            return 0;
        }
        i->op = add ? I_ADD : I_SUB;
        if (w & 0x100) { ix_set(&i->o[0], K_D, r9, 0); EA_(i->sz, &i->o[1]); NEED_(&i->o[1], C_MA); }
        else { if (i->sz == 1 && mode == 1) return ILLEGAL_; EA_(i->sz, &i->o[0]); ix_set(&i->o[1], K_D, r9, 0); }
        return 0;
    }
    if (hi == 11) {
        if (sz == 3) { i->op = I_CMPA; i->sz = (w & 0x100) ? 4 : 2; EA_(i->sz, &i->o[0]); ix_set(&i->o[1], K_A, r9, 0); i->nops = 2; return 0; }
        i->sz = SZ[sz]; i->nops = 2;
        if (w & 0x100) {
            if (mode == 1) { i->op = I_CMPM; ix_set(&i->o[0], K_POST, reg, 0); ix_set(&i->o[1], K_POST, r9, 0); return 0; }
            i->op = I_EOR; ix_set(&i->o[0], K_D, r9, 0); EA_(i->sz, &i->o[1]); NEED_(&i->o[1], C_DA); return 0;
        }
        if (i->sz == 1 && mode == 1) return ILLEGAL_;
        i->op = I_CMP; EA_(i->sz, &i->o[0]); ix_set(&i->o[1], K_D, r9, 0);
        return 0;
    }
    if (hi == 14) {
        static const uint8_t SH[4][2] = {{I_ASR, I_ASL}, {I_LSR, I_LSL}, {I_ROXR, I_ROXL}, {I_ROR, I_ROL}};
        if (sz == 3) {
            if (w & 0x800) return ILLEGAL_;
            i->op = SH[w >> 9 & 3][(w >> 8) & 1]; i->sz = 2; EA_(2, &i->o[0]); NEED_(&i->o[0], C_MA); i->nops = 1;
            return 0;
        }
        i->op = SH[w >> 3 & 3][(w >> 8) & 1]; i->sz = SZ[sz]; i->nops = 2;
        if (w & 0x20) ix_set(&i->o[0], K_D, r9, 0); else ix_set(&i->o[0], K_IMM, 0, (uint32_t)(r9 ? r9 : 8));
        ix_set(&i->o[1], K_D, reg, 0);
        return 0;
    }
    if (hi == 10) { i->op = I_LINEA; return 0; }
    if (hi == 15) { i->op = I_LINEF; return 0; }
    return ILLEGAL_;
}
#undef EA_
#undef NEED_

static int ix_decode(uint32_t addr, iins_t *i) {
    idec_t s = {addr + 2, 0};
    if (!neo_code_word) return 1;
    uint32_t w = neo_code_word(addr & 0xffffffu);
    i->addr = addr; i->op = I_ILLEGAL; i->sz = 0; i->cc = 0; i->nops = 0; i->shortb = 0; i->target = 0;
    if (ix_dec1(&s, i, w)) { i->op = I_ILLEGAL; i->nops = 0; i->sz = 0; s.pos = addr + 2; }
    if (s.bad) return 1;
    i->len = s.pos - addr;
    return 0;
}

/* ---- timing (tools/m68k_cycles.py: fixed part; run-time parts in ix_exec) ---- */
static const uint8_t IX_EA[K_NONE][2] = {
    [K_D] = {0, 0}, [K_A] = {0, 0}, [K_IND] = {4, 8}, [K_POST] = {4, 8}, [K_PRE] = {6, 10},
    [K_DISP] = {8, 12}, [K_IDX] = {10, 14}, [K_ABSW] = {8, 12}, [K_ABSL] = {12, 16},
    [K_PCDISP] = {8, 12}, [K_PCIDX] = {10, 14}, [K_IMM] = {4, 8}};
static const uint8_t IX_MOVE_DST[K_NONE][2] = {
    [K_D] = {0, 0}, [K_A] = {0, 0}, [K_IND] = {4, 8}, [K_POST] = {4, 8}, [K_PRE] = {4, 8},
    [K_DISP] = {8, 12}, [K_IDX] = {10, 14}, [K_ABSW] = {8, 12}, [K_ABSL] = {12, 16}};
#define IX_CTL(i_, ind, disp, idx, absw, absl, pcd, pci) \
    ((i_) == K_IND ? ind : (i_) == K_DISP ? disp : (i_) == K_IDX ? idx : (i_) == K_ABSW ? absw : (i_) == K_ABSL ? absl : (i_) == K_PCDISP ? pcd : pci)
static int ix_ea_t(const iop_t *o, int sz) { return IX_EA[o->k][sz == 4]; }
static int ix_is_move_dst(int k) { return k <= K_ABSL; }

static int ix_cycles(const iins_t *i) {
    int L = i->sz == 4, k0 = i->nops ? i->o[0].k : K_NONE, k1 = i->nops > 1 ? i->o[1].k : K_NONE;
    const iop_t *o0 = &i->o[0], *o1 = &i->o[1];
    switch (i->op) {
    case I_MOVE: case I_MOVEA:
        if (ix_is_move_dst(k1) && k0 != K_SR && k0 != K_USP) return 4 + ix_ea_t(o0, i->sz) + IX_MOVE_DST[k1][L];
        if (i->op == I_MOVE && (k1 == K_SR || k1 == K_CCR)) return 12 + ix_ea_t(o0, 2);
        if (i->op == I_MOVE && k0 == K_SR) return k1 == K_D ? 6 : 8 + ix_ea_t(o1, 2);
        return 4;   /* USP */
    case I_MOVEQ: return 4;
    case I_LEA: return IX_CTL(k0, 4, 8, 12, 8, 12, 8, 12);
    case I_PEA: return IX_CTL(k0, 12, 16, 20, 16, 20, 16, 20);
    case I_CLR: case I_NEG: case I_NEGX: case I_NOT:
        if (k0 == K_D) return L ? 6 : 4;
        return (L ? 12 : 8) + ix_ea_t(o0, i->sz);
    case I_NBCD: return k0 == K_D ? 6 : 8 + ix_ea_t(o0, 1);
    case I_TST: return 4 + ix_ea_t(o0, i->sz);
    case I_TAS: return k0 == K_D ? 4 : 14 + ix_ea_t(o0, 1);
    case I_SCC: return k0 == K_D ? 4 : 8 + ix_ea_t(o0, 1);
    case I_ADD: case I_SUB: case I_AND: case I_OR: case I_CMP: case I_EOR:
        if (k1 == K_D && i->op != I_EOR) {
            if (!L) return 4 + ix_ea_t(o0, i->sz);
            if (i->op == I_CMP) return 6 + ix_ea_t(o0, i->sz);
            return 6 + ix_ea_t(o0, i->sz) + ((k0 == K_D || k0 == K_A || k0 == K_IMM) ? 2 : 0);
        }
        if (k1 == K_D) return L ? 8 : 4;
        return (L ? 12 : 8) + ix_ea_t(o1, i->sz);
    case I_ADDA: case I_SUBA:
        if (!L) return 8 + ix_ea_t(o0, 2);
        return 6 + ix_ea_t(o0, 4) + ((k0 == K_D || k0 == K_A || k0 == K_IMM) ? 2 : 0);
    case I_CMPA: return 6 + ix_ea_t(o0, i->sz);
    case I_ADDI: case I_SUBI: case I_ANDI: case I_ORI: case I_EORI: case I_CMPI:
        if (k1 == K_SR || k1 == K_CCR) return 20;
        if (k1 == K_D) { if (i->op == I_CMPI) return L ? 14 : 8; return L ? 16 : 8; }
        if (i->op == I_CMPI) return (L ? 12 : 8) + ix_ea_t(o1, i->sz);
        return (L ? 20 : 12) + ix_ea_t(o1, i->sz);
    case I_ADDQ: case I_SUBQ:
        if (k1 == K_A) return 8;
        if (k1 == K_D) return L ? 8 : 4;
        return (L ? 12 : 8) + ix_ea_t(o1, i->sz);
    case I_ADDX: case I_SUBX: if (k0 == K_D) return L ? 8 : 4; return L ? 30 : 18;
    case I_ABCD: case I_SBCD: return k0 == K_D ? 6 : 18;
    case I_CMPM: return L ? 20 : 12;
    case I_MULU: case I_MULS: return 38 + ix_ea_t(o0, 2);
    case I_DIVU: case I_DIVS: return ix_ea_t(o0, 2);
    case I_EXT: case I_SWAP: return 4;
    case I_EXG: return 6;
    case I_LINK: return 16;
    case I_UNLK: return 12;
    case I_MOVEM: {
        int r2m = k0 == K_REGS, n = __builtin_popcount(r2m ? o0->v : o1->v), per = L ? 8 : 4;
        int ek = r2m ? k1 : k0;
        if (r2m) return (ek == K_PRE ? 8 : IX_CTL(ek, 8, 12, 14, 12, 16, 0, 0)) + per * n;
        return (ek == K_POST ? 12 : IX_CTL(ek, 12, 16, 18, 16, 20, 16, 18)) + per * n;
    }
    case I_MOVEP: return L ? 24 : 16;
    case I_BTST: case I_BCHG: case I_BCLR: case I_BSET: {
        int imm = k0 == K_IMM;
        if (k1 == K_D) {
            if (i->op == I_BTST) return imm ? 10 : 6;
            return (i->op == I_BCLR ? 10 : 8) + (imm ? 4 : 0) - 2;
        }
        if (i->op == I_BTST) return (imm ? 8 : 4) + ix_ea_t(o1, 1);
        return (imm ? 12 : 8) + ix_ea_t(o1, 1);
    }
    case I_ASL: case I_ASR: case I_LSL: case I_LSR: case I_ROXL: case I_ROXR: case I_ROL: case I_ROR:
        if (i->nops == 1) return 8 + ix_ea_t(o0, 2);
        if (k0 == K_IMM) return (L ? 8 : 6) + 2 * (int)o0->v;
        return L ? 8 : 6;
    case I_BRA: return 10;
    case I_BSR: return 18;
    case I_BCC: case I_DBCC: return 0;
    case I_JMP: return IX_CTL(k0, 8, 10, 14, 10, 12, 10, 14);
    case I_JSR: return IX_CTL(k0, 16, 18, 22, 18, 20, 18, 22);
    case I_RTS: return 16;
    case I_RTE: case I_RTR: return 20;
    case I_NOP: case I_STOP: case I_TRAPV: return 4;
    case I_RESET: return 132;
    case I_TRAP: return 34;
    case I_CHK: return 10 + ix_ea_t(o0, 2);
    default: return 34;   /* illegal, line A, line F: exception processing */
    }
}

/* ---- execution (the C tools/recomp68k.py Gen.insn emits, in its order) ---- */
static const uint32_t IX_M[5] = {0, 0xffu, 0xffffu, 0, 0xffffffffu};
static const uint32_t IX_S[5] = {0, 0x80u, 0x8000u, 0, 0x80000000u};
static uint32_t ix_rd(uint32_t a, int sz) { return sz == 1 ? mr8(a) : sz == 2 ? mr16(a) : mr32(a); }
static void ix_wr(uint32_t a, uint32_t v, int sz) { if (sz == 1) mw8(a, (uint8_t)v); else if (sz == 2) mw16(a, (uint16_t)v); else mw32(a, v); }
/* address of a memory operand, with (An)+ / -(An) side effects (Gen.ea) */
static uint32_t ix_addr(const iop_t *o, int sz) {
    uint32_t step = (o->n == 7 && sz == 1) ? 2 : (uint32_t)sz;
    switch (o->k) {
    case K_IND: return R.a[o->n];
    case K_POST: { uint32_t v = R.a[o->n]; R.a[o->n] += step; return v; }
    case K_PRE: R.a[o->n] -= step; return R.a[o->n];
    case K_DISP: return R.a[o->n] + (uint32_t)o->d;
    case K_IDX: case K_PCIDX: {
        uint32_t x = o->xa ? R.a[o->xn] : R.d[o->xn];
        if (!o->xl) x = SX16(x);
        return (o->k == K_IDX ? R.a[o->n] : o->v) + (uint32_t)o->d + x;
    }
    default: return o->v;   /* absolute, (d16,PC) */
    }
}
/* value of a source operand (Gen.src) */
static uint32_t ix_src(const iop_t *o, int sz) {
    if (o->k == K_D) return R.d[o->n] & IX_M[sz];
    if (o->k == K_A) return R.a[o->n] & IX_M[sz];
    if (o->k == K_IMM) return o->v;
    /* (d16,PC) / (d8,PC,Xn): a program-space read (MAME 0.264 m_opcodes, m68000-sdf.cpp), no data access: the data
     * accesses after it keep their numbers (R.ipc bits 24-31, counted up by the bus) */
    if (o->k == K_PCDISP || o->k == K_PCIDX) { uint32_t ipc = R.ipc, v = ix_rd(ix_addr(o, sz), sz); R.ipc = ipc; return v; }
    return ix_rd(ix_addr(o, sz), sz);
}
/* destination (Gen.dst): prepared once, then read and / or written */
typedef struct { const iop_t *o; uint32_t a; int sz; } ixdst_t;
static ixdst_t ix_dst(const iop_t *o, int sz) {
    ixdst_t d = {o, 0, sz};
    if (o->k != K_D && o->k != K_A) d.a = ix_addr(o, sz);
    return d;
}
static uint32_t ix_dget(const ixdst_t *d) {
    if (d->o->k == K_D) return d->sz == 4 ? R.d[d->o->n] : R.d[d->o->n] & IX_M[d->sz];
    if (d->o->k == K_A) return R.a[d->o->n];
    return ix_rd(d->a, d->sz);
}
static void ix_dput(const ixdst_t *d, uint32_t v) {
    if (d->o->k == K_D) { uint32_t m = IX_M[d->sz]; R.d[d->o->n] = d->sz == 4 ? v : (R.d[d->o->n] & ~m) | (v & m); return; }
    if (d->o->k == K_A) { R.a[d->o->n] = v; return; }
    ix_wr(d->a, v, d->sz);
}
static uint32_t ix_exc(uint32_t vec, uint32_t ret) { m68k_exc_raised = 1; return m68k_exception(vec, ret); }

/* runs instruction i (R.left already holds this instruction start); returns
 * the next PC, or an end (PC_STOP, an exception's result with m68k_exc_raised) */
static uint32_t ix_exec(const iins_t *i) {
    const iop_t *o0 = &i->o[0], *o1 = &i->o[1];
    int sz = i->sz; uint32_t m = IX_M[sz < 5 ? sz : 0], s = IX_S[sz < 5 ? sz : 0], nxt = i->addr + i->len;
    int base = ix_cycles(i);
    if (base) R.left -= base;
    switch (i->op) {
    case I_MOVE: case I_MOVEA:
        if (o1->k == K_CCR) { uint32_t v = ix_src(o0, 2); set_ccr(v & 0x1f); break; }
        if (o1->k == K_SR) { uint32_t v = ix_src(o0, 2); set_sr(v); break; }
        if (o0->k == K_SR) { ixdst_t d = ix_dst(o1, 2); if (o1->k != K_D) (void)ix_dget(&d); ix_dput(&d, get_sr()); break; }
        if (o1->k == K_USP) { R.other_sp = R.a[o0->n]; break; }
        if (o0->k == K_USP) { R.a[o1->n] = R.other_sp; break; }
        {
            uint32_t v = ix_src(o0, sz);
            if (i->op == I_MOVEA) { R.a[o1->n] = sz == 2 ? SX16(v) : v; break; }
            ixdst_t d = ix_dst(o1, sz);
            f_logic(v, m, s);
            if (o1->k == K_PRE && sz == 4) { mw16(d.a + 2, (uint16_t)v); mw16(d.a, (uint16_t)(v >> 16)); }   /* low word first */
            else ix_dput(&d, v);
        }
        break;
    case I_MOVEQ: R.d[o1->n] = f_logic(o0->v, 0xffffffffu, 0x80000000u); break;
    case I_LEA: R.a[o1->n] = ix_addr(o0, 4); break;
    case I_PEA: { uint32_t t = ix_addr(o0, 4); push32(t); break; }
    case I_CLR: { ixdst_t d = ix_dst(o0, sz); if (o0->k != K_D) (void)ix_dget(&d); R.n = 0; R.z = 1; R.v = 0; R.c = 0; ix_dput(&d, 0); break; }
    case I_TST: { uint32_t v = ix_src(o0, sz); f_logic(v, m, s); break; }
    case I_ADD: case I_SUB: case I_AND: case I_OR: case I_EOR:
    case I_ADDI: case I_SUBI: case I_ANDI: case I_ORI: case I_EORI: case I_ADDQ: case I_SUBQ:
        if (o1->k == K_SR || o1->k == K_CCR) {
            uint32_t r = i->op == I_ANDI ? (get_sr() & o0->v) : i->op == I_ORI ? (get_sr() | o0->v) : (get_sr() ^ o0->v);
            if (o1->k == K_SR) set_sr(r); else set_ccr(r & 0x1f);
            break;
        }
        if ((i->op == I_ADDQ || i->op == I_SUBQ) && o1->k == K_A) { if (i->op == I_ADDQ) R.a[o1->n] += o0->v; else R.a[o1->n] -= o0->v; break; }
        {
            uint32_t t = ix_src(o0, sz);
            ixdst_t d = ix_dst(o1, sz);
            uint32_t dv = ix_dget(&d), r;
            switch (i->op) {
            case I_ADD: case I_ADDI: case I_ADDQ: r = f_add(dv, t, m, s); break;
            case I_SUB: case I_SUBI: case I_SUBQ: r = f_sub(dv, t, m, s); break;
            case I_AND: case I_ANDI: r = f_logic(dv & t, m, s); break;
            case I_OR: case I_ORI: r = f_logic(dv | t, m, s); break;
            default: r = f_logic(dv ^ t, m, s); break;
            }
            ix_dput(&d, r);
        }
        break;
    case I_CMP: case I_CMPI: { uint32_t t = ix_src(o0, sz); uint32_t d = ix_src(o1, sz); f_cmp(d, t, m, s); break; }
    case I_CMPA: { uint32_t v = ix_src(o0, sz); if (sz == 2) v = SX16(v); f_cmp(R.a[o1->n], v, 0xffffffffu, 0x80000000u); break; }
    case I_CMPM: { uint32_t t = ix_src(o0, sz); uint32_t b = ix_src(o1, sz); f_cmp(b, t, m, s); break; }
    case I_ADDA: case I_SUBA: { uint32_t v = ix_src(o0, sz); if (sz == 2) v = SX16(v); if (i->op == I_ADDA) R.a[o1->n] += v; else R.a[o1->n] -= v; break; }
    case I_ADDX: case I_SUBX: case I_ABCD: case I_SBCD: {
        uint32_t t = ix_src(o0, sz);
        ixdst_t d = ix_dst(o1, sz); uint32_t dv = ix_dget(&d);
        uint32_t r = i->op == I_ADDX ? f_addx(dv, t, m, s) : i->op == I_SUBX ? f_subx(dv, t, m, s) : i->op == I_ABCD ? f_abcd(dv, t) : f_sbcd(dv, t);
        ix_dput(&d, r);
        break;
    }
    case I_NEG: case I_NEGX: case I_NOT: case I_NBCD: {
        ixdst_t d = ix_dst(o0, sz); uint32_t dv = ix_dget(&d);
        uint32_t r = i->op == I_NOT ? f_logic(~dv, m, s) : i->op == I_NBCD ? f_sbcd(0, dv) : i->op == I_NEG ? f_neg(dv, m, s) : f_negx(dv, m, s);
        ix_dput(&d, r);
        break;
    }
    case I_EXT: {
        uint32_t n = o0->n;
        if (sz == 2) R.d[n] = (R.d[n] & 0xffff0000u) | f_logic(SX8(R.d[n]), 0xffffu, 0x8000u);
        else R.d[n] = f_logic(SX16(R.d[n]), 0xffffffffu, 0x80000000u);
        break;
    }
    case I_SWAP: { uint32_t n = o0->n; R.d[n] = f_logic(R.d[n] >> 16 | R.d[n] << 16, 0xffffffffu, 0x80000000u); break; }
    case I_EXG: {
        uint32_t *ra = o0->k == K_D ? &R.d[o0->n] : &R.a[o0->n], *rb = o1->k == K_D ? &R.d[o1->n] : &R.a[o1->n];
        uint32_t t = *ra; *ra = *rb; *rb = t;
        break;
    }
    case I_MULU: case I_MULS: {
        uint32_t v = ix_src(o0, 2), n = o1->n;
        R.left -= (int32_t)(i->op == I_MULU ? cyc_mulu(v) : cyc_muls(v));
        if (i->op == I_MULU) R.d[n] = f_logic(v * (R.d[n] & 0xffffu), 0xffffffffu, 0x80000000u);
        else R.d[n] = f_logic((uint32_t)((int32_t)(int16_t)v * (int32_t)(int16_t)R.d[n]), 0xffffffffu, 0x80000000u);
        break;
    }
    case I_DIVU: case I_DIVS: {
        uint32_t t = ix_src(o0, 2), n = o1->n;
        if (!t) return ix_exc(5, nxt);
        R.left -= (int32_t)(i->op == I_DIVU ? cyc_divu(R.d[n], t) : cyc_divs(R.d[n], t));
        if (i->op == I_DIVU) {
            uint32_t q = R.d[n] / t, r = R.d[n] % t;
            if (q > 0xffff) { R.v = 1; R.n = 1; R.c = 0; }   /* overflow: MAME 0.264 sets N, V */
            else { R.d[n] = r << 16 | q; R.n = (q >> 15) & 1; R.z = q == 0; R.v = 0; R.c = 0; }
        } else {
            int32_t dv = (int32_t)R.d[n], sv = (int16_t)t;
            if (dv == INT32_MIN && sv == -1) { R.v = 1; R.n = 1; R.c = 0; }
            else {
                int32_t q = dv / sv, r = dv % sv;
                if (q < -32768 || q > 32767) { R.v = 1; R.n = 1; R.c = 0; }
                else { R.d[n] = ((uint32_t)r & 0xffffu) << 16 | ((uint32_t)q & 0xffffu); R.n = q < 0; R.z = q == 0; R.v = 0; R.c = 0; }
            }
        }
        break;
    }
    case I_BTST: case I_BCHG: case I_BCLR: case I_BSET: {
        uint32_t bit = o0->k == K_IMM ? o0->v : R.d[o0->n];
        if (o1->k == K_D) {
            uint32_t n = o1->n, b = 1u << (bit & 31);
            if (i->op != I_BTST && (bit & 31) >= 16) R.left -= 2;
            R.z = (R.d[n] & b) == 0;
            if (i->op == I_BCHG) R.d[n] ^= b;
            if (i->op == I_BCLR) R.d[n] &= ~b;
            if (i->op == I_BSET) R.d[n] |= b;
        } else {
            uint32_t b = 1u << (bit & 7);
            if (i->op == I_BTST) { uint32_t v = ix_src(o1, 1); R.z = (v & b) == 0; }
            else {
                ixdst_t d = ix_dst(o1, 1); uint32_t dv = ix_dget(&d);
                R.z = (dv & b) == 0;
                ix_dput(&d, i->op == I_BCHG ? dv ^ b : i->op == I_BCLR ? dv & ~b : dv | b);
            }
        }
        break;
    }
    case I_SCC: {
        ixdst_t d = ix_dst(o0, 1);
        if (o0->k != K_D) (void)ix_dget(&d);
        else if (cond(i->cc)) R.left -= 2;
        ix_dput(&d, cond(i->cc) ? 0xffu : 0u);
        break;
    }
    case I_DBCC:
        if (!cond(i->cc)) {
            uint32_t n = o0->n, w_ = (R.d[n] - 1) & 0xffffu; R.d[n] = (R.d[n] & 0xffff0000u) | w_;
            if (w_ != 0xffffu) { R.left -= 10; return i->target; }
            R.left -= 14;
        } else R.left -= 12;
        break;
    case I_BRA: return i->target;
    case I_BSR: push32(nxt); return i->target;
    case I_BCC:
        if (cond(i->cc)) { R.left -= 10; return i->target; }
        R.left -= i->shortb ? 8 : 12;
        break;
    case I_JMP: case I_JSR: {
        uint32_t t = ix_addr(o0, 4);
        if (i->op == I_JSR) push32(nxt);
        return t & 0xffffffu;
    }
    case I_RTS: return pop32() & 0xffffffu;
    case I_RTE: { uint32_t sr_ = pop16(); uint32_t pc_ = pop32(); set_sr(sr_); return pc_ & 0xffffffu; }
    case I_RTR: { uint32_t ccr_ = pop16(); uint32_t pc_ = pop32(); set_ccr(ccr_ & 0x1f); return pc_ & 0xffffffu; }
    case I_LINK: { uint32_t n = o0->n; push32(R.a[n]); R.a[n] = R.a[7]; R.a[7] += o1->v; break; }
    case I_UNLK: { uint32_t n = o0->n; R.a[7] = R.a[n]; R.a[n] = pop32(); break; }
    case I_MOVEM: {
        uint32_t nb = (uint32_t)sz;
        if (o0->k == K_REGS) {
            uint32_t mask = o0->v;
            if (o1->k == K_PRE) {
                uint32_t a = R.a[o1->n];
                for (int r = 15; r >= 0; r--) {
                    if (!(mask >> r & 1)) continue;
                    uint32_t v = r < 8 ? R.d[r] : R.a[r & 7];
                    if (sz == 4) { a -= 4; mw16(a + 2, (uint16_t)v); mw16(a, (uint16_t)(v >> 16)); }   /* low word first */
                    else { a -= 2; mw16(a, (uint16_t)v); }
                }
                R.a[o1->n] = a;
            } else {
                uint32_t a = ix_addr(o1, sz);
                for (int r = 0; r < 16; r++) {
                    if (!(mask >> r & 1)) continue;
                    ix_wr(a, r < 8 ? R.d[r] : R.a[r & 7], sz); a += nb;
                }
            }
        } else {
            uint32_t mask = o1->v, a = o0->k == K_POST ? R.a[o0->n] : ix_addr(o0, sz), ipc = R.ipc;
            for (int r = 0; r < 16; r++) {
                if (!(mask >> r & 1)) continue;
                uint32_t v = sz == 2 ? SX16(mr16(a)) : mr32(a);
                if (r < 8) R.d[r] = v; else R.a[r & 7] = v;
                a += nb;
            }
            /* the 68000 reads one more word after the last one (MAME 0.264 m68000-sdf.cpp movem_*_list: ldmr2 / ldmr5
             * read the next word before the end test), an access of the bus like the others */
            (void)mr16(a);
            if (o0->k == K_PCDISP || o0->k == K_PCIDX) R.ipc = ipc;   /* program-space reads (ix_src) */
            if (o0->k == K_POST) R.a[o0->n] = a;
        }
        break;
    }
    case I_MOVEP:
        if (o0->k == K_D) {
            uint32_t dn = o0->n, a = R.a[o1->n] + (uint32_t)o1->d;
            if (sz == 4) { mw8(a, (uint8_t)(R.d[dn] >> 24)); mw8(a + 2, (uint8_t)(R.d[dn] >> 16)); mw8(a + 4, (uint8_t)(R.d[dn] >> 8)); mw8(a + 6, (uint8_t)R.d[dn]); }
            else { mw8(a, (uint8_t)(R.d[dn] >> 8)); mw8(a + 2, (uint8_t)R.d[dn]); }
        } else {
            uint32_t dn = o1->n, a = R.a[o0->n] + (uint32_t)o0->d;
            if (sz == 4) { uint32_t b0 = mr8(a), b1 = mr8(a + 2), b2 = mr8(a + 4), b3 = mr8(a + 6); R.d[dn] = b0 << 24 | b1 << 16 | b2 << 8 | b3; }
            else { uint32_t b0 = mr8(a), b1 = mr8(a + 2); R.d[dn] = (R.d[dn] & 0xffff0000u) | b0 << 8 | b1; }
        }
        break;
    case I_TAS: { ixdst_t d = ix_dst(o0, 1); uint32_t dv = ix_dget(&d); f_logic(dv, 0xffu, 0x80u); ix_dput(&d, dv | 0x80u); break; }
    case I_CHK: { uint32_t v = ix_src(o0, 2), n = o1->n; if ((int16_t)R.d[n] < 0 || (int16_t)R.d[n] > (int16_t)v) return ix_exc(6, nxt); break; }
    case I_ASL: case I_ASR: case I_LSL: case I_LSR: case I_ROXL: case I_ROXR: case I_ROL: case I_ROR: {
        uint32_t (*f)(uint32_t, uint32_t, uint32_t, uint32_t) =
            i->op == I_ASL ? f_asl : i->op == I_ASR ? f_asr : i->op == I_LSL ? f_lsl : i->op == I_LSR ? f_lsr :
            i->op == I_ROXL ? f_roxl : i->op == I_ROXR ? f_roxr : i->op == I_ROL ? f_rol : f_ror;
        if (i->nops == 1) { ixdst_t d = ix_dst(o0, 2); uint32_t dv = ix_dget(&d); ix_dput(&d, f(dv, 1, 0xffffu, 0x8000u)); break; }
        uint32_t cnt = o0->k == K_IMM ? o0->v : (R.d[o0->n] & 63);
        if (o0->k != K_IMM) R.left -= (int32_t)(2 * cnt);
        ixdst_t d = ix_dst(o1, sz);
        ix_dput(&d, f(ix_dget(&d), cnt, m, s));
        break;
    }
    case I_TRAP: return ix_exc(32 + o0->v, nxt);
    case I_TRAPV: if (R.v) return ix_exc(7, nxt); break;
    case I_STOP: set_sr(o0->v); R.stopped = 1; R.pc = nxt; return PC_STOP;
    case I_RESET: m68k_reset_instruction(); break;
    case I_NOP: break;
    case I_LINEA: return ix_exc(10, i->addr);
    case I_LINEF: return ix_exc(11, i->addr);
    default: return ix_exc(4, i->addr);
    }
    return nxt;
}

/* length in bytes of the instruction at pc (0: no code there); the hardware
 * layer's unmapped reads (the word after the instruction) */
uint32_t m68k_insn_length(uint32_t pc) { iins_t i; return ix_decode(pc, &i) ? 0 : i.len; }

int recomp_has(uint32_t pc);
/* runs from pc until recompiled code can take over (see the top of the file) */
uint32_t m68k_interp(uint32_t pc) {
    m68k_interp_runs++;
    for (int first = 1;; first = 0) {
        if (!first && recomp_has(pc)) return pc;
#ifdef RECOMP_PROFILE
        recomp_prof(pc);
#endif
        /* the instruction start of the recompiled code (CHK) */
        if (R.left <= 0) {
            if (recomp_irq_poll(pc)) return pc;
            if (R.left <= 0) { R.pc = pc; m68k_exc_raised = 1; return PC_FAULT; }
        }
        R.ipc = pc; R.ileft = R.left;
        iins_t i;
        if (ix_decode(pc, &i)) { R.pc = pc; m68k_exc_raised = 1; return PC_FAULT; }   /* no code there */
        uint32_t npc = ix_exec(&i);
        m68k_interp_insns++;
        if (m68k_exc_raised || npc == PC_STOP || npc == PC_FAULT) return npc;
        pc = npc;
    }
}
#endif
