/* Pulstar's native functions written by hand (the method of nat_hand.h, which tools/native68k.py includes first;
 * this file after it, for GAME=pulstar only: native68k.py game_hand_h). NAT_HAND_DIFF and NAT_HAND_FUZZ as there.
 *
 * The VRAM copies 0x9e02e, 0x9e952, 0x9f61c, 0x9f782 and 0x9f7b2 (the five entries of the jump table at 0x9e00e,
 * reached by 0x9e000's JMP (a0)): straight-line code, 1076 and 1603 instructions in the first two, of these forms
 * only, with A6 the LSPC's data port and A4 its address port:
 *   49f9 lea abs.l,a4 (12)        4bf9 lea abs.l,a5 (12)        4bed lea d16(a5),a5 (8)
 *   7e.. moveq #k,d7 (4)          323c move.w #imm,d1 (8)       d247 add.w d7,d1 (4)
 *   3881 move.w d1,(a4) (8)       38bc move.w #imm,(a4) (12)    3c9d move.w (a5)+,(a6) (12)
 *   3c87 move.w d7,(a6) (8)       4e75 rts (16)
 * The generated functions are one block each: the whole function's cycles checked at the entry (no check point
 * inside), every instruction's il the count left past that block plus the cycles from it to the end. Their
 * C is one block of a few KB per hundred instructions, an instruction-cache fill nearly every instruction on the
 * N64 (docs/PERFORMANCE.md, "Pulstar: reparto del 68000"). Here each function's instructions are read once from the
 * P ROM (the fixed bank: 0x9e000 is below 0x100000) into a list of steps, runs of the same copy in one step, and
 * run by one loop: the same bus accesses with the same il, ipc and acc, the same registers (A4, A5, D1, D7, the
 * GREGS), flags (the last instruction that sets them: the copies' and the stores' N Z and V C clear, the ADD's X)
 * and count. An opcode not in the list above leaves the function to its generated code for good. */
#ifndef NAT_HAND_PULSTAR_H
#define NAT_HAND_PULSTAR_H

#if defined(NAT_HAND_K_09E02E) || defined(NAT_HAND_K_09E952) || defined(NAT_HAND_K_09F61C) || \
    defined(NAT_HAND_K_09F782) || defined(NAT_HAND_K_09F7B2)
enum { NHV_LEA4, NHV_LEA5, NHV_LEAD5, NHV_MOVEQ7, NHV_IMMD1, NHV_ADD, NHV_WD1, NHV_WIMM, NHV_COPY, NHV_FILL, NHV_RTS,
       /* the steps joined after the read (nh_vjoin): WD1 ADD COPY, and LEAD5 WD1 ADD COPY (the copies' rows: the
        * address set, the next row's address, the row's words), one step each */
       NHV_WAC, NHV_LWAC,
       /* (nh_vrows) a run of WAC and LWAC steps, the n steps after it: arg and pc the least and the greatest offset
        * from A5 at its start that its copies read (each row's words, LEAD5's moves back counted) */
       NHV_ROWS };
/* a step: its first instruction's pc, the cycles from it to the function's end (its il past the count left after
 * the entry), the kind, the run's length (COPY, FILL) and the operand */
typedef struct { uint32_t pc, arg; uint16_t rem; uint8_t k, n; } nh_vop_t;
/* n 0: not read yet; -1: not by hand. pc and span16: the entry as the generated function's one check point (its
 * cps_ and spans_, for nat_exact) */
typedef struct { int16_t n; int32_t span; nh_vop_t *op; int cap; uint32_t pc; uint16_t span16; } nh_vfn_t;

static uint32_t nh_vword(uint32_t a, int *bad) {
    uint32_t w;
    if (!nat_rq16(a, &w)) { *bad = 1; return 0; }
    return w;
}
/* nh_vjoin's rows (WAC, LWAC) in runs of 1 to 255 steps, an NHV_ROWS step before each (in the room the join left:
 * not done if there is none): nh_vrun checks the run's ports and the RAM its copies read once, not at each row. A
 * run's rows are equal: as many words each, and from its second row on A5 moved as far before them */
static void nh_vrows(nh_vfn_t *f) {
    int m = f->n, nr = 0;
    uint16_t at[64];   /* the runs' first steps */
#define NH_ROWK(i) (f->op[i].k == NHV_WAC || f->op[i].k == NHV_LWAC)
#define NH_ROWEQ(i, j) (f->op[i].k == f->op[j].k && f->op[i].arg == f->op[j].arg)
    for (int i = 0; i < m; ) {
        if (!NH_ROWK(i)) { i++; continue; }
        int j = i + 1;
        while (j < m && j - i < 255 && NH_ROWK(j) && f->op[j].n == f->op[i].n && (j == i + 1 || NH_ROWEQ(j, i + 1))) j++;
        if (nr == 64) return;
        at[nr++] = (uint16_t)i; i = j;
    }
    if (!nr || m + nr > f->cap) return;
    /* from the end: each run after its NHV_ROWS step */
    int w = m + nr; const int nf = w;
    for (int i = m; i > 0; ) {
        if (!NH_ROWK(i - 1)) { f->op[--w] = f->op[--i]; continue; }
        int a = at[--nr];
        int32_t off = 0, lo = 0x7fffffff, hi = -0x7fffffff - 1;
        for (int k = a; k < i; k++) {
            const nh_vop_t *r = &f->op[k];
            if (r->k == NHV_LWAC) off += (int32_t)r->arg;
            int32_t last = off + 2 * ((int32_t)r->n - 1);
            if (off < lo) lo = off;
            if (last > hi) hi = last;
            off += 2 * (int32_t)r->n;
        }
        nh_vop_t hd = {(uint32_t)hi, (uint32_t)lo, 0, NHV_ROWS, (uint8_t)(i - a)};
        for (int k = i - 1; k >= a; k--) f->op[--w] = f->op[k];
        f->op[--w] = hd;
        i = a;
    }
    f->n = (int16_t)nf;
#undef NH_ROWK
#undef NH_ROWEQ
}
/* the function at pc read from the P ROM: 0 if an instruction is not one of the forms above (or the list is full) */
static __attribute__((cold, noinline)) int nh_vread(nh_vfn_t *f, uint32_t pc) {
    int n = 0, bad = 0; uint32_t pc0 = pc;
    uint32_t cyc[1024]; int nc = 0;   /* each step's cycles (a run's: per instruction) */
    for (;;) {
        uint32_t w = nh_vword(pc, &bad), arg = 0, len = 2, c, k;
        if (bad) return 0;
        if (w == 0x49f9u || w == 0x4bf9u) { k = w == 0x49f9u ? NHV_LEA4 : NHV_LEA5; arg = nh_vword(pc + 2, &bad) << 16 | nh_vword(pc + 4, &bad); len = 6; c = 12; }
        else if (w == 0x4bedu) { k = NHV_LEAD5; arg = (uint32_t)(int32_t)(int16_t)nh_vword(pc + 2, &bad); len = 4; c = 8; }
        else if ((w & 0xff00u) == 0x7e00u) { k = NHV_MOVEQ7; arg = (uint32_t)(int32_t)(int8_t)(w & 0xffu); c = 4; }
        else if (w == 0x323cu) { k = NHV_IMMD1; arg = nh_vword(pc + 2, &bad); len = 4; c = 8; }
        else if (w == 0xd247u) { k = NHV_ADD; c = 4; }
        else if (w == 0x3881u) { k = NHV_WD1; c = 8; }
        else if (w == 0x38bcu) { k = NHV_WIMM; arg = nh_vword(pc + 2, &bad); len = 4; c = 12; }
        else if (w == 0x3c9du) { k = NHV_COPY; c = 12; }
        else if (w == 0x3c87u) { k = NHV_FILL; c = 8; }
        else if (w == 0x4e75u) { k = NHV_RTS; c = 16; }
        else return 0;
        if (bad) return 0;
        if ((k == NHV_COPY || k == NHV_FILL) && n && f->op[n - 1].k == k && f->op[n - 1].n < 255 &&
            f->op[n - 1].pc + 2u * f->op[n - 1].n == pc)
            f->op[n - 1].n++;
        else {
            if (n == f->cap || nc == 1024) return 0;
            f->op[n] = (nh_vop_t){pc, arg, 0, (uint8_t)k, 1}; cyc[nc++] = c; n++;
        }
        pc += len;
        if (k == NHV_RTS) break;
    }
    int32_t t = 0;   /* the cycles to the end, from the last step back */
    for (int i = n - 1; i >= 0; i--) {
        t += (int32_t)cyc[i] * f->op[i].n;
        if (t > 0xffff) return 0;
        f->op[i].rem = (uint16_t)t;
    }
    f->span = t; f->span16 = (uint16_t)t; f->pc = pc0;
    /* nh_vjoin: the rows of the copies, WD1 ADD COPY and LEAD5 WD1 ADD COPY, one step each, its pc, rem and arg the
     * first instruction's (LEAD5's arg) and n the copy's; the steps' fixed lengths and cycles give the others' (WD1
     * len 2 and 8 cycles, ADD 2 and 4, LEAD5 4 and 8). The flags WD1 and ADD set are all the copy's but ADD's X
     * (the copy sets N Z V C): no flag but X is worked out before the copy */
    int m = 0;
    for (int i = 0; i < n; ) {
        nh_vop_t *a = &f->op[i];
        if (a->k == NHV_LEAD5 && i + 3 < n && a[1].k == NHV_WD1 && a[2].k == NHV_ADD && a[3].k == NHV_COPY) {
            f->op[m++] = (nh_vop_t){a->pc, a->arg, a->rem, NHV_LWAC, a[3].n}; i += 4;
        } else if (a->k == NHV_WD1 && i + 2 < n && a[1].k == NHV_ADD && a[2].k == NHV_COPY) {
            f->op[m++] = (nh_vop_t){a->pc, 0, a->rem, NHV_WAC, a[2].n}; i += 3;
        } else f->op[m++] = f->op[i++];
    }
    f->n = (int16_t)m;
    nh_vrows(f);
    return 1;
}
/* the LSPC's ports (nhw, not the check: NAT_HAND_DIFF takes the bus calls themselves): what nat_w16 does for a word
 * at exactly 0x3c0000 or 0x3c0002 with the access's microcode offset known (native_rt.h nat_w16_bus's first lines:
 * nhw.h nhw_vram_addr_w / nhw_vram_data_w at the access's cycle), inline instead of its call; any other address
 * through nat_w16 */
#if (defined(NAT_NHW) || defined(P1_NHW)) && !defined(NAT_HAND_DIFF)   /* (P1_NHW: P1's cartridge, at nhw_cyc) */
#define NH_VW(a, v, il, ipc, acc) do { uint32_t a_ = (a), v_ = (v); \
    if (a_ == 0x3c0002u) { R.ileft = (il); NAT_DUMP(1, a_, v_, 2); nhw_vram_data_w((uint16_t)v_, nat_acyc((acc) & 0xffffu)); } \
    else if (a_ == 0x3c0000u) { NAT_DUMP(1, a_, v_, 2); nhw_vram_addr_w((uint16_t)v_); } \
    else nat_w16(NAT_LP, a_, v_, (il), (ipc), (acc)); } while (0)
/* a run of the copy (acc 0x505, 12 cycles each, from the work RAM) or of the fill (acc 0x101, 8 cycles each) to the
 * data port, its first write's il given: when no write of it would take nhw_vram_data_w's slow path, the n writes
 * at once (nhw.h NHW_VRAM_RUN), with the same accesses dumped and R.ileft left as the last write leaves it; else 0 */
static inline __attribute__((always_inline)) uint32_t nh_vdump(uint32_t v) { NAT_DUMP(1, 0x3c0002u, v, 2); return v; }
#define NH_VBATCH 1
#if defined(P1_NHW) && defined(NHW_LIVE) && !defined(NAT_FRAMEDUMP)
#define NH_VROWS 1
#endif
/* a write of v to the address port (A4 0x3c0000 known) */
#define NH_VADDR(v, il, ipc) do { uint32_t v_ = (v); NAT_DUMP(1, 0x3c0000u, v_, 2); nhw_vram_addr_w((uint16_t)v_); } while (0)
#define nh_vbatch(copy, a5, v, n, il, c, step) nh_vbatch_x(copy, a5, v, n, il, c, step, 1)
/* (ramq 0: the caller knows the words are in the RAM, nh_vrun's NHV_ROWS) */
static inline __attribute__((always_inline)) int nh_vbatch_x(int copy, uint32_t a5, uint32_t v, unsigned n, int32_t il, unsigned c, unsigned step, int ramq) {
    if (copy && ramq && (!NAT_RAMQ(a5) || !NAT_RAMQ(a5 + 2u * (n - 1)))) return 0;
    R.ileft = il;
    uint64_t cyc = nat_acyc(c);
    if (!nhw_vram_run_ok(n, cyc, step)) return 0;
#if defined(NAT_FRAMEDUMP) || !defined(NHW_LIVE)
    if (copy) NHW_VRAM_RUN(n, cyc, step, j, nh_vdump(NHW16(a5 + 2u * j)));
    else NHW_VRAM_RUN(n, cyc, step, j, nh_vdump(v));
#else
    /* (nhw.c: the run out of line, its first words without the per-word checks; nhw.h nhw_vram_plain_n) */
    if (copy) nhw_vram_run_copy((const uint16_t *)NAT_P16(a5), n, cyc, step);
    else nhw_vram_run_fill((uint16_t)v, n, cyc, step);
#endif
    R.ileft = il - (int32_t)(step * (n - 1));
    return 1;
}
#else
#define NH_VW(a, v, il, ipc, acc) nat_w16(NAT_LP, (a), (v), (il), (ipc), (acc))
#define NH_VADDR(v, il, ipc) nat_w16(NAT_LP, 0x3c0000u, (v), (il), (ipc), 0x101u)
#define NH_VBATCH 0
#define nh_vbatch(copy, a5, v, n, il, c, step) 0
#define nh_vbatch_x(copy, a5, v, n, il, c, step, ramq) 0
#endif
/* the function by its steps. Where the generated function would not run its own code, what it does instead: where
 * the entry's check does not have its cycles, the exact run from the entry to its next check point with them (its
 * CPX_), and with the steps not read, the exact run of the whole call; so the generated function is never called
 * (and not linked: 0x9e02e's and 0x9e952's are 260 KB of code). With NAT_HAND_DIFF, 0 there instead: the generated
 * function runs, as the comparison needs it. */
static __attribute__((noinline)) int nh_vrun(nh_vfn_t *f, uint32_t pc0) {
    if (__builtin_expect(f->n <= 0, 0)) {
        if (!f->n && !nh_vread(f, pc0)) f->n = -1;
        if (f->n < 0) {
#ifdef NAT_HAND_DIFF
            return 0;
#else
            nat_cold(); nat_exact(pc0, 0, 0, 0); return 1;
#endif
        }
    }
    while (__builtin_expect(g_left <= f->span, 0)) {
#ifdef NAT_HAND_DIFF
        return 0;
#else
        nat_cold(); if (nat_exact(f->pc, &f->pc, &f->span16, 1) < 0) return 1;
#endif
    }
    g_left -= f->span;
    uint32_t a4 = R.a[4], a6 = R.a[6], d7 = R.d[7], d1 = g_d1, a5 = g_a5, t;
    uint32_t n_ = R.n, z_ = R.z, v_ = R.v, c_ = R.c, x_ = R.x;
    const nh_vop_t *o = f->op, *e = f->op + f->n;
    for (; o < e; o++) {
        uint32_t pc = o->pc; int32_t rem = o->rem;
        switch (o->k) {
        case NHV_LEA4: a4 = o->arg; break;
        case NHV_LEA5: a5 = o->arg; break;
        case NHV_LEAD5: a5 += o->arg; break;
        case NHV_MOVEQ7: d7 = o->arg; n_ = d7 >> 31; z_ = d7 == 0; v_ = 0; c_ = 0; break;
        case NHV_IMMD1: NHWORD(d1, o->arg); n_ = o->arg >> 15; z_ = o->arg == 0; v_ = 0; c_ = 0; break;
        case NHV_ADD: {
            uint32_t s = d7 & 0xffffu, d = d1 & 0xffffu, r = s + d;
            c_ = x_ = r >> 16; r &= 0xffffu;
            v_ = ((s ^ r) & (d ^ r) & 0x8000u) != 0; n_ = r >> 15; z_ = r == 0;
            NHWORD(d1, r); break;
        }
        case NHV_WD1:
            t = d1 & 0xffffu; n_ = t >> 15; z_ = t == 0; v_ = 0; c_ = 0;
            NH_VW(a4, t, g_left + rem, pc, 0x101u); break;
        case NHV_WIMM:
            t = o->arg; n_ = t >> 15; z_ = t == 0; v_ = 0; c_ = 0;
            NH_VW(a4, t, g_left + rem, pc, 0x505u); break;
        case NHV_LWAC:   /* lea d16(a5),a5; move.w d1,(a4); add.w d7,d1; move.w (a5)+,(a6) x n */
            a5 += o->arg; rem -= 8; pc += 4u;
            /* fall through */
        case NHV_WAC:    /* move.w d1,(a4); add.w d7,d1; move.w (a5)+,(a6) x n */
            NH_VW(a4, d1 & 0xffffu, g_left + rem, pc, 0x101u);
            { uint32_t r = (d7 & 0xffffu) + (d1 & 0xffffu); x_ = r >> 16; NHWORD(d1, r); }
            rem -= 12; pc += 4u;
            /* fall through */
        case NHV_COPY:
            if (a6 == 0x3c0002u && nh_vbatch(1, a5, 0, o->n, g_left + rem, 0x505u, 12)) {
                a5 += 2u * o->n; t = NHW16(a5 - 2u);
            } else {
                for (unsigned j = 0; j < o->n; j++, pc += 2u, rem -= 12) {
                    int32_t il = g_left + rem;
                    t = NH_R16(a5, il, pc, 0x101u); a5 += 2u;
                    NH_VW(a6, t, il, pc | 1u << 24, 0x505u);
                }
            }
            n_ = t >> 15; z_ = t == 0; v_ = 0; c_ = 0; break;
        case NHV_FILL: {
            t = d7 & 0xffffu;
            if (a6 == 0x3c0002u && nh_vbatch(0, 0, t, o->n, g_left + rem, 0x101u, 8)) { n_ = t >> 15; z_ = t == 0; v_ = 0; c_ = 0; break; }
            for (unsigned j = 0; j < o->n; j++, pc += 2u, rem -= 8)
                NH_VW(a6, t, g_left + rem, pc, 0x101u);
            n_ = t >> 15; z_ = t == 0; v_ = 0; c_ = 0; break;
        }
        case NHV_ROWS:
            /* the run's rows as WAC and LWAC do them, with A4 and A6 the ports and every word it reads in the RAM
             * checked here (else the steps after this one, one at a time); the flags its last row leaves */
            if (a4 == 0x3c0000u && a6 == 0x3c0002u && NAT_RAMQ(a5 + o->arg) && NAT_RAMQ(a5 + o->pc)) {
                const nh_vop_t *r = o + 1, *re = r + o->n;
#ifdef NH_VROWS
                /* (equal rows, all before the picture: nhw.c's copy of the block, no time to work out per row) */
                {
                    unsigned rn = r->n, st = 2u * rn + (o->n > 1 && r[1].k == NHV_LWAC ? r[1].arg : 0u);
                    uint32_t s0 = a5 + (r->k == NHV_LWAC ? r->arg : 0u);
                    if (nhw_vram_rows((const uint16_t *)NAT_P16(s0), st, rn, o->n, d1 & 0xffffu, d7 & 0xffffu,
                                      nat_acyc(0x505u))) {
                        a5 = s0 + st * (o->n - 1u) + 2u * rn;
                        NHWORD(d1, d1 + d7 * o->n); x_ = 0;
                        r = re;
                    }
                }
#endif
                for (; r < re; r++) {
                    uint32_t rp = r->pc; int32_t rr = r->rem; unsigned rn = r->n;
                    if (r->k == NHV_LWAC) { a5 += r->arg; rr -= 8; rp += 4u; }
                    NH_VADDR(d1 & 0xffffu, g_left + rr, rp);
                    { uint32_t q = (d7 & 0xffffu) + (d1 & 0xffffu); x_ = q >> 16; NHWORD(d1, q); }
                    rr -= 12; rp += 4u;
                    if (nh_vbatch_x(1, a5, 0, rn, g_left + rr, 0x505u, 12, 0)) a5 += 2u * rn;
                    else for (unsigned j = 0; j < rn; j++, rp += 2u, rr -= 12) {
                        int32_t il = g_left + rr;
                        t = NH_R16(a5, il, rp, 0x101u); a5 += 2u;
                        NH_VW(a6, t, il, rp | 1u << 24, 0x505u);
                    }
                }
                t = NHW16(a5 - 2u); n_ = t >> 15; z_ = t == 0; v_ = 0; c_ = 0;
                o = re - 1;
            }
            break;
        case NHV_RTS:
            nat_ret = nat_pop32(NAT_LP, NAT_AP, g_left + rem, pc, 0x5050101u) & 0xffffffu; break;
        }
    }
    R.a[4] = a4; R.d[7] = d7; g_d1 = d1; g_a5 = a5;
    R.n = n_; R.z = z_; R.v = v_; R.c = c_; R.x = x_;
    return 1;
}
#ifdef NAT_HAND_DIFF
/* random states: D1 and D7 (the VRAM addresses the stores write, the ADD's flags, the fill's word) */
static void nh_vfuzz(void) { g_d1 = nat_hand_rnd(); R.d[7] = nat_hand_rnd(); }
#endif
/* one entry: its steps (cap: its instructions' count at most) and the hand function */
#define NH_VFN(x, cap) \
    static nh_vop_t nh_vop_##x[cap]; static nh_vfn_t nh_vf_##x = {0, 0, nh_vop_##x, cap}; \
    NAT_HAND_AI int nat_h_##x(void) { \
        if (!nh_vrun(&nh_vf_##x, 0x##x##u)) return 0; \
        NAT_ENTER(NAT_HAND_K_##x); return 1; }
#ifdef NAT_HAND_DIFF
#define NH_VFZ(x) static void nat_hf_##x(void) { nh_vfuzz(); }
#else
#define NH_VFZ(x)
#endif
#endif

#ifdef NAT_HAND_K_09E02E
NH_VFN(09E02E, 512) NH_VFZ(09E02E)
#ifdef NAT_HAND_DIFF
NAT_HAND_FN(09E02E) { NAT_HAND_RUN(09E02E); }
#else
NAT_HAND_FN(09E02E) { (void)nat_h_09E02E(); }
#endif
#endif
#ifdef NAT_HAND_K_09E952
NH_VFN(09E952, 768) NH_VFZ(09E952)
#ifdef NAT_HAND_DIFF
NAT_HAND_FN(09E952) { NAT_HAND_RUN(09E952); }
#else
NAT_HAND_FN(09E952) { (void)nat_h_09E952(); }
#endif
#endif
#ifdef NAT_HAND_K_09F61C
NH_VFN(09F61C, 8) NH_VFZ(09F61C)
#ifdef NAT_HAND_DIFF
NAT_HAND_FN(09F61C) { NAT_HAND_RUN(09F61C); }
#else
NAT_HAND_FN(09F61C) { (void)nat_h_09F61C(); }
#endif
#endif
#ifdef NAT_HAND_K_09F782
NH_VFN(09F782, 8) NH_VFZ(09F782)
#ifdef NAT_HAND_DIFF
NAT_HAND_FN(09F782) { NAT_HAND_RUN(09F782); }
#else
NAT_HAND_FN(09F782) { (void)nat_h_09F782(); }
#endif
#endif
#ifdef NAT_HAND_K_09F7B2
NH_VFN(09F7B2, 8) NH_VFZ(09F7B2)
#ifdef NAT_HAND_DIFF
NAT_HAND_FN(09F7B2) { NAT_HAND_RUN(09F7B2); }
#else
NAT_HAND_FN(09F7B2) { (void)nat_h_09F7B2(); }
#endif
#endif

#if defined(NAT_HAND_K_00C560) || defined(NAT_HAND_K_00C40E) || defined(NAT_HAND_K_005A0C) || defined(NAT_HAND_K_014356)
/* n bytes from a in the P ROM's fixed part past 0x104 or its bank at 0x200000 (what nat_r8_bus / nat_r32_bus read
 * through nat_rq16, with no time and no hardware) or in the work RAM */
#define NH_QOK(a, n) (((a) - 0x104u < 0x100000u - 0x104u && (a) + (n) <= 0x100000u) || \
                      ((a) - 0x200000u < 0x100000u && (a) + (n) <= 0x300000u))
#define NH_RAMN(a, n) (NAT_RAMQ(a) && NAT_RAMQ((a) + (n) - 1u))
/* the bytes [a, a + n) where the code reads them, as one pointer, or 0: in the work RAM (NAT_P8: the RAM's bytes in
 * the 68000's order, read live, so a write between two reads is seen as by the generated code), or in the P ROM
 * (NH_QOK) resident or in one 4 KB page in memory (nhw_rom_ptr's: valid until the next nhw access, and the hand
 * functions below make none). With NAT_HAND_DIFF always 0: the reads as the generated code's bus calls. */
static inline __attribute__((always_inline)) const uint8_t *nh_span(uint32_t a, uint32_t n) {
#if !defined(NAT_HAND_DIFF) && defined(NHW_ROM_PAGES) && !defined(NAT_NOROMPTR)
    if (NH_RAMN(a, n)) return NAT_P8(a);
    if (!NH_QOK(a, n)) return 0;
    uint32_t off = a < 0x100000u ? a : NEO.bank_base + (a & 0xfffffu);
    if (off + n > NEO.rom_resident && (off >> 12) != ((off + n - 1u) >> 12)) return 0;
    return nhw_rom_ptr(off);
#else
    (void)a; (void)n; return 0;
#endif
}
#define NH_PB32(p) ((uint32_t)(p)[0] << 24 | (uint32_t)(p)[1] << 16 | (uint32_t)(p)[2] << 8 | (p)[3])
/* 0xc560's column (c568-c58a): n tiles from the list at a1 (q: its bytes, nh_span's, or 0: each tile's two reads as
 * the generated code's, nat_r8 and nat_r32 at their il) to the buffer at a3; g_left down by 116 a tile and 10 for each
 * DBF taken; d6 and the last first byte (b) as they end */
static inline __attribute__((always_inline)) void nh_col(const uint8_t *q, uint32_t a1, uint32_t n, uint32_t a3,
                                                        uint32_t d4, uint32_t d5, uint32_t *d6p, uint32_t *bp) {
    uint32_t d6 = *d6p, b = 0, l, w;
    for (uint32_t k = 0; k < n; k++, a1 += 4u) {
        g_left -= 116;
        if (q) { b = q[0]; l = NH_PB32(q); q += 4; }
        else { b = NH_R8(a1, g_left + 108, 0xc56cu, 0x101u); l = NH_R32(a1, g_left + 100, 0xc56eu, 0x5050101u); }
        w = (l & 0xffffffu) + d4;
        NHW16_W(a3, w);
        d6 = w >> 16 | w << 16;
        w = ((d6 << 4) & 0xf0u) | (b >> 4) | d5;
        NHWORD(d6, w);
        NHW16_W(a3 + 2u, w); a3 += 4u;
        if (k + 1u < n) g_left -= 10;
    }
    *d6p = d6; *bp = b;
}
#endif

#if defined(NAT_NOTIME) && !defined(NAT_HAND_DIFF) && !defined(NAT_BUSSTAT) && defined(NAT_HAND_K_00C40E) && defined(NAT_HAND_K_00C39C)
/* ---- the sprites of the object list without the machine's time (NAT_NOTIME, P1: a step from VBlank to VBlank) ----
 * 0xc2dc, 0xc392, 0xc39c, 0xc40e and 0xc560 (their code below, at each function) as one pass over an object: the same
 * reads of the P ROM and the work RAM, the same words in the SCB buffers, the object and the counters, the long
 * words the calls and pushes leave under the stack, and the registers and X as they end (an object's handler gets
 * them). No cycles, no check points, no bus access but the bank register's write where the bank changes. The
 * tables 0xc4c6 (bank), 0xb0002 (frame list) and 0xc4e8 (tile base) are in the P ROM's fixed first MB: each sprite
 * set's three entries kept after their first read. Where an address is not where these functions work (nhp_*
 * giving 0, nothing changed), the functions below as they are. */
#define NH_PIPE 1
/* n bytes of the P ROM at a as one pointer (valid until the next access), or 0 */
static inline __attribute__((always_inline)) const uint8_t *nhp_rom(uint32_t a, uint32_t n) {
    uint32_t off;
    if (a - 0x104u < 0x100000u - 0x104u - n) off = a;
    else if (a - 0x200000u <= 0x100000u - n) off = NEO.bank_base + (a - 0x200000u);
    else return 0;
#ifdef P1_NHW
    if (off + n <= NEO.rom_resident) return NEO.rom + off;
    if (__builtin_expect((off & 4095u) + n > 4096u, 0)) return 0;
    const uint8_t *p = nhw_rom_ptr(off);
    if (__builtin_expect(!p, 0)) { uint32_t w; if (!nat_rq16(a & ~1u, &w)) return 0; p = nhw_rom_ptr(off); }   /* (its page brought in) */
    return p;
#else
    return off + n <= NEO.rom_size ? NEO.rom + off : 0;
#endif
}
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
typedef struct { uint32_t v; } __attribute__((packed, may_alias)) nhp_u32p;
typedef uint32_t __attribute__((may_alias)) nhp_u32a;
#define NHP_L(p) (((const nhp_u32p *)(p))->v)
#define NHP_ST(a, v) (*(nhp_u32a *)NAT_P8(a) = (v))   /* (a: a multiple of 4) */
#else
#define NHP_L(p) NH_PB32(p)
#define NHP_ST(a, v) NHL32_W(a, v)
#endif
/* 0xc40e: object a0, record a1 (p: its bytes, the P ROM's or 0), the stack at sp at its entry (its RTS's long there);
 * d4's high word and the rest of the registers as they end; the caller pops */
static __attribute__((noinline)) int nhp_c40e(uint32_t a0, uint32_t a1, const uint8_t *p, uint32_t sp, uint32_t tb) {
    const uint32_t hd = NHP_L(p), m = hd >> 24, n = (hd >> 16) & 7u;
    const uint32_t cnt = (NHW16(0x10134au) + m) & 0xffffu;
    const uint32_t a3 = NHL32(0x10133cu), a5 = NHL32(0x101340u), a6 = NHL32(0x101344u);
    const uint32_t lo = sp - 20u;
    if (__builtin_expect(NHW16(0x10134eu) < cnt || !m || !n || n > 4u || (a3 & 3u) || ((a5 | a6) & 1u) ||
        !NAT_RAMQ(a3) || !NAT_RAMQ(a5) || !NAT_RAMQ(a6) || !NAT_RAMQ(lo) ||
        a3 + 16u * m > lo || a5 + 2u * m > lo || a6 + 2u * m > lo, 0)) return 0;
    const uint32_t len = 8u + 4u * n * m;
    if (NAT_RAMQ(a1)) { if (__builtin_expect(!NAT_RAMQ(a1 + len), 0)) return 0; }
    else if (__builtin_expect((a1 & 4095u) + len > 4096u, 0) && !(p = nhp_rom(a1, len))) return 0;
    const uint32_t f3 = NHB8(a0 + 3u), b30 = NHB8(a0 + 30u);
    uint32_t d2 = NHW16(a0 + 4u) + NHW16(0x108698u) + (uint32_t)(int32_t)(int8_t)(hd >> 8);
    uint32_t d3 = NHW16(a0 + 8u) + NHW16(0x10869au) + (uint32_t)(int32_t)(int8_t)hd;
    if (f3 & 0x40u) d2 -= NHW16(0x10137au);
    d2 = (((0u - d2) << 7) & 0xffffu) | n;
    d3 = (d3 << 7) & 0xffffu;
    const uint32_t d5 = ((b30 && !(f3 & 2u) ? ((b30 - 1u) & 0xffu) + 0xf0u : NHB8(a0 + 34u) + NHW16(0x101350u)) << 8) & 0xff00u;
    NHW16_W(0x10134au, cnt);
    uint32_t l = 0, w = 0, s3 = a3, j = 0;
    p += 8;
    for (;;) {
        uint32_t t = s3; const uint8_t *e = p + 4u * n;
        do {
            l = NHP_L(p); p += 4;
            w = (l & 0xffffffu) + tb;
            w = w << 16 | ((w >> 12) & 0xf0u) | l >> 28 | d5;
            NHP_ST(t, w); t += 4u;
        } while (p != e);
        NHW16_W(a5 + 2u * j, d2); NHW16_W(a6 + 2u * j, d3);
        d2 |= 0x40u;
        if (++j == m) break;
        s3 += 16u;
    }
    const uint32_t d1 = (g_d1 & 0xffff0000u) | (n - 1u);
    NHL32_W(sp - 4u, 0xc544u); NHL32_W(sp - 8u, d1); NHL32_W(sp - 12u, s3);
    const uint32_t e6 = a6 + 2u * m;
    NHL32_W(0x10133cu, s3 + 16u); NHL32_W(0x101340u, a5 + 2u * m); NHL32_W(0x101344u, e6);
    g_a5 = a5 + 2u * m; g_d0 = 0xffffu; g_d1 = d1;
    R.a[1] = a1 + len; R.a[3] = s3 + 16u; R.a[6] = e6;
    NHWORD(R.d[2], d2); NHWORD(R.d[3], d3); R.d[4] = tb; R.d[5] = d5; R.d[6] = w; R.d[7] = l >> 28;
    R.n = 0; R.z = 0; R.v = 0; R.c = 0; R.x = (l >> 27) & 1u;
    return 1;
}
/* a sprite set (the object's byte 31): the word at 0xc4c6 + 2 k, the longs at 0xb0002 + 4 k and 0xc4e8 + 4 k */
typedef struct { uint32_t list, tb; uint16_t bank, got; uint32_t base; } nhp_set_t;
#define NHP_SETS 16   /* (0xc4c6 to 0xc4e8: 17 words; a set past the kept ones: the functions below) */
static nhp_set_t nhp_set[NHP_SETS] __attribute__((aligned(16)));
static __attribute__((cold, noinline)) int nhp_setread(uint32_t k) {
    nhp_set_t *s = &nhp_set[k]; const uint8_t *p;
    if (!(p = nhp_rom(0xc4c6u + 2u * k, 2u))) return 0;
    s->bank = (uint16_t)(p[0] << 8 | p[1]); s->base = neo_bank_base_of(s->bank);
    if (!(p = nhp_rom(0xb0002u + 4u * k, 4u))) return 0;
    s->list = NH_PB32(p);
    if (!(p = nhp_rom(0xc4e8u + 4u * k, 4u))) return 0;
    s->tb = NH_PB32(p); s->got = 1;
    return 1;
}
/* 0xc39c: object a0 (even, 64 bytes in the work RAM), the stack at sp at its entry */
static __attribute__((noinline)) int nhp_c39c(uint32_t a0, uint32_t sp) {
    const uint32_t b31 = NHB8(a0 + 31u), w32 = NHW16(a0 + 32u), f3 = NHB8(a0 + 3u);
    if (__builtin_expect(b31 >= NHP_SETS, 0)) return 0;
    const nhp_set_t *s = &nhp_set[b31];
    if (__builtin_expect(!s->got, 0) && !nhp_setread(b31)) return 0;
    if (__builtin_expect(s->base != NEO.bank_base, 0)) nat_w16(NAT_LP, 0x2ffff0u, s->bank, g_left, 0xc3acu, 0x909u);
    const uint8_t *p = nhp_rom(s->list + (uint32_t)(int32_t)(int16_t)(w32 << 2), 4u);
    if (__builtin_expect(!p, 0)) return 0;
    const uint32_t a1 = NHP_L(p);
    if (__builtin_expect(!(p = nhp_rom(a1, 8u)) || (a1 & 1u) || p[1] >= 5u, 0)) return 0;
    const uint32_t x = NHP_L(p + 4);
    if (!nhp_c40e(a0, a1, p, sp, s->tb)) return 0;
    if (!(f3 & 0x10u)) {
        NHL32_W(a0 + 48u, (uint32_t)(int32_t)(int8_t)(x >> 24) << 16 | ((uint32_t)(int32_t)(int8_t)(x >> 16) & 0xffffu));
        NHL32_W(a0 + 52u, (uint32_t)(int32_t)(int8_t)(x >> 8) << 16 | ((uint32_t)(int32_t)(int8_t)x & 0xffffu));
    }
    return 1;
}
#endif

#ifdef NAT_HAND_K_00C560   /* (the generator's: the function resident, nf_00C560_g its generated code) */
/* 0xc560 (0xc40e's, once per column of a sprite: bsr from 0xc540 in its dbf loop): the column's d1 + 1 tiles, a long
 * each from a1 (the sprite's tile list in the P ROM), to two words each at a3 (the SCB1 buffer): the tile number's
 * low word (the long's 24 bits plus d4) and the attribute word (its high byte << 4 & 0xf0, the list's first byte's
 * high nibble, d5); then a3 + 16 past the column, d2 to (a5)+ and d3 to (a6)+ (the column's SCB3 and SCB4 words).
 *   c560 movem.l d1,-(a7); movem.l a3,-(a7)
 *   c568 moveq #0,d7; moveq #0,d6; move.b (a1),d7; move.l (a1)+,d6; andi.l #$ffffff,d6; add.l d4,d6;
 *        move.w d6,(a3)+; swap d6; lsl.w #4,d6; andi.w #$f0,d6; lsr.w #4,d7; or.w d7,d6; or.w d5,d6;
 *        move.w d6,(a3)+; dbf d1,c568
 *   c58e movem.l (a7)+,a3; movem.l (a7)+,d1; lea 16(a3),a3; move.w d2,(a5)+; move.w d3,(a6)+; rts
 * Cycles and check points as the generated function: 32 for the two pushes (the entry's check, span 32), per tile
 * 116 and 10 / 14 for the DBF (the check point 0xc568, span 210, at every tile), 80 for the pops to the RTS. The
 * hand path takes the call only when no check point would stop it: the last tile's, g_left - 32 - 126 (n - 1) >
 * 210; and with the tile list in the P ROM (NH_QOK: no time) or in the work RAM, the buffer, a5, a6 and the stack in
 * the work RAM, even, and the writes not on the stack's 12 bytes (the pops read back what was pushed).
 * Registers: d1 popped (unchanged), d7 the last first byte >> 4, d6 the last attribute word over the swapped long,
 * a1 past the list, a3 + 16, a5 + 2, a6 + 2. Flags: the store of d3 (N Z, V C clear) and the LSR's X (bit 3 of the
 * last first byte). */
NAT_HAND_AI int nat_h_00C560(void) {
    uint32_t a1 = R.a[1], a3 = R.a[3], a5 = g_a5, a6 = R.a[6], a7 = g_a7, n = (g_d1 & 0xffffu) + 1u;
    if (__builtin_expect(n > 256u || g_left <= (int32_t)(242u + 126u * (n - 1u)), 0)) return 0;
    uint32_t b3 = a3 + 4u * n;
    if (__builtin_expect(((a1 | a3 | a5 | a6 | a7) & 1u) || !(NH_QOK(a1, 4u * n) || NH_RAMN(a1, 4u * n)) ||
        !NH_RAMN(a3, 4u * n) || !NAT_RAMQ(a5) || !NAT_RAMQ(a6) || !NAT_RAMQ(a7 - 8u) || !NH_A7OK(a7) ||
        (a3 < a7 + 4u && b3 > a7 - 8u) || a5 - (a7 - 8u) < 12u || a6 - (a7 - 8u) < 12u, 0)) return 0;
    NAT_ENTER(NAT_HAND_K_00C560);
    const uint8_t *q = nh_span(a1, 4u * n);
    NAT_HAND_PATH(NAT_RAMQ(a1));
    uint32_t d6 = R.d[6], b, w;
    g_left -= 32;
    NHL32_W(a7 - 4u, g_d1); NHL32_W(a7 - 8u, a3);
    nh_col(q, a1, n, a3, R.d[4], R.d[5] & 0xffffu, &d6, &b);
    g_left -= 14 + 80;
    a3 = NHL32(a7 - 8u) + 16u;
    g_d1 = NHL32(a7 - 4u);
    w = R.d[2] & 0xffffu; NHW16_W(a5, w);
    w = R.d[3] & 0xffffu; NHW16_W(a6, w);
    nat_ret = NHL32(a7) & 0xffffffu;
    g_a7 = a7 + 4u; g_a5 = a5 + 2u;
    R.a[1] = a1 + 4u * n; R.a[3] = a3; R.a[6] = a6 + 2u; R.d[6] = d6; R.d[7] = b >> 4;
    R.n = w >> 15; R.z = w == 0; R.v = 0; R.c = 0; R.x = (b >> 3) & 1u;
    return 1;
}
#ifdef NAT_HAND_DIFF
/* random d4 (the tile base: the carry into the high word), d5, d2, d3 and the tile count's low nibble */
static void nat_hf_00C560(void) {
    R.d[4] = nat_hand_rnd(); R.d[5] = nat_hand_rnd(); R.d[2] = nat_hand_rnd(); R.d[3] = nat_hand_rnd();
    g_d1 = (g_d1 & 0xfffffff0u) | (nat_hand_rnd() & 15u);
}
#endif
NAT_HAND_FN(00C560) { NAT_HAND_RUN(00C560); }
#endif

#ifdef NAT_HAND_K_00C40E   /* (the generator's: the function resident, nf_00C40E_g its generated code) */
/* 0xc40e (0xc39c's, falling into it, and 0xc5a0's: one sprite of an object, a1 its record: columns, tiles per
 * column, X and Y offsets, then the tile list): the sprite's place in the SCB buffers and its words.
 *   c40e moveq #0,d0; move.b (a1),d0; move.w $10134a,d1; add.w d0,d1; move.w $10134e,d2; cmp.w d1,d2; bcc c432
 *   c428 movea.l $101a26,a6; addq.b #1,(a6); rts                          (the buffers full: 0xc428's own function)
 *   c432 move.w d1,$10134a; move.b 1(a1),d1; andi.w #7,d1; move.w 4(a0),d2; move.w 8(a0),d3; add.w $108698,d2;
 *        add.w $10869a,d3; move.b 2(a1),d7; ext.w d7; add.w d7,d2; move.b 3(a1),d7; ext.w d7; add.w d7,d3;
 *        btst #6,3(a0); beq c474; sub.w $10137a,d2
 *   c474 neg.w d2; lsl.w #7,d2; lsl.w #7,d3; or.w d1,d2; moveq #0,d7; move.b 31(a0),d7; add.w d7,d7; add.w d7,d7;
 *        move.l $c4e8(pc,d7.w),d4; moveq #0,d5; tst.b 30(a0); beq c4ac; btst #1,3(a0); bne c4ac;
 *        move.b 30(a0),d5; subq.b #1,d5; addi.w #$f0,d5; bra c4b6
 *   c4ac move.b 34(a0),d5; add.w $101350,d5
 *   c4b6 lsl.w #8,d5; andi.w #$ff00,d5; lea 8(a1),a1; subq.w #1,d1; bra c52c
 *   c52c movea.l $10133c,a3; movea.l $101340,a5; movea.l $101344,a6; subq.w #1,d0
 *   c540 bsr c560; ori.w #$40,d2; dbf d0,c540
 *   c54c move.l a3,$10133c; move.l a5,$101340; move.l a6,$101344; rts
 * With 0xc560 (nat_h_00C560's) for each of the d0 + 1 columns, in one go. Cycles and check points as the generated
 * functions: 56 to the BCC, then 10; 148 to the BEQ, 10 or 12 + 16; 106 to the BEQ at c490, 10 or 12 + 16 and 10
 * or 12 + 34; 28 at c4ac; 52 and 64 to c540; per column 18 for the BSR (check point c540, span 18), 0xc560's 126 n +
 * 116 (its checks), 8 for the ORI (check point c544, span 98) and 10 / 14 for the DBF; 76 to the RTS. The hand path
 * takes the call when its entry has the span (538) and the last column passes all its checks (c544's binds:
 * 126 n + 232 left at the column's BSR); the buffers full (c428), no column or no tile (65536 of them), the record and
 * the tile list neither in the P ROM (NH_QOK) nor in the work RAM, the object, buffers or stack not in the
 * work RAM, or a write on the stack's 16 bytes: the generated function (the word at $10134a, the only write before
 * the column count is read, put back). Flags: the long to $101344 (N Z, V C clear) and 0xc560's X. */
NAT_HAND_AI int nat_h_00C40E(void) {
    uint32_t a0 = g_a0, a1 = R.a[1], a7 = g_a7;
    if (__builtin_expect(g_left <= 538 || ((a1 | a7) & 1u) || !NH_RAMN(a0, 35u) || !NAT_RAMQ(a7 - 12u) ||
        !NH_A7OK(a7) || !(NH_QOK(a1, 8u) || NH_RAMN(a1, 8u)), 0)) return 0;
    /* the record's 4 bytes: through hp (nh_span's, read live after the word to $10134a as the generated code does)
     * or as its bus calls */
    const uint8_t *hp = nh_span(a1, 4u);
#ifndef NAT_HAND_DIFF
    if (__builtin_expect(!hp, 0)) return 0;
#define NH_HB(k, il, ipc) ((uint32_t)hp[k])
#else
#define NH_HB(k, il, ipc) NH_R8(a1 + (k), (il), (ipc), 0x505u)
#endif
    int32_t g0 = g_left;
    uint32_t b0, b1, d1, d2, d3, d4, d5, t, a3, a5, a6, n, m;
    g_left -= 56;
    b0 = NH_HB(0, g_left + 52, 0xc410u);
    d1 = (NHW16(0x10134au) + b0) & 0xffffu;
    if (NHW16(0x10134eu) < d1) { g_left = g0; return 0; }   /* c428 */
    g_left -= 10 + 148;
    uint32_t old = NHW16(0x10134au);
    NHW16_W(0x10134au, d1);
    b1 = NH_HB(1, g_left + 132, 0xc438u);
    n = b1 & 7u;
    d2 = (NHW16(a0 + 4u) + NHW16(0x108698u)) & 0xffffu;
    d3 = (NHW16(a0 + 8u) + NHW16(0x10869au)) & 0xffffu;
    t = NH_HB(2, g_left + 56, 0xc454u); d2 = (d2 + (uint32_t)(int32_t)(int8_t)t) & 0xffffu;
    t = NH_HB(3, g_left + 36, 0xc45cu); d3 = (d3 + (uint32_t)(int32_t)(int8_t)t) & 0xffffu;
#undef NH_HB
    uint32_t f3 = NHB8(a0 + 3u);
    if (f3 & 0x40u) { g_left -= 12 + 16; d2 = (d2 - NHW16(0x10137au)) & 0xffffu; }
    else g_left -= 10;
    g_left -= 106;
    d2 = ((((0u - d2) & 0xffffu) << 7) & 0xffffu) | n;
    d3 = (d3 << 7) & 0xffffu;
    t = 0xc4e8u + 4u * NHB8(a0 + 31u);
    const uint8_t *tp = nh_span(t, 4u);
    d4 = tp ? NH_PB32(tp) : NH_R32(t, g_left + 34, 0xc486u, 0x0u);
    t = NHB8(a0 + 30u);
    if (t && !(f3 & 2u)) { g_left -= 12 + 16 + 12 + 34; d5 = ((t - 1u) & 0xffu) + 0xf0u; }
    else {
        g_left -= t ? 12 + 16 + 10 + 28 : 10 + 28;
        d5 = (NHB8(a0 + 34u) + NHW16(0x101350u)) & 0xffffu;
    }
    d5 = (d5 << 8) & 0xff00u;
    g_left -= 52 + 64;
    a3 = NHL32(0x10133cu); a5 = NHL32(0x101340u); a6 = NHL32(0x101344u);
    m = b0;
    /* the columns: m of n tiles, each column's list 4 n bytes on from a1 + 8; the buffers a3 + 16 per column (4 n
     * bytes written), a5 and a6 + 2 */
    uint32_t l0 = a1 + 8u, nl = 4u * n * m, k3 = a3 + 16u * (m - 1u) + 4u * n, s0 = a7 - 12u, s1 = a7 + 4u;
    if (__builtin_expect(!m || !n ||
        g_left - (int32_t)((m - 1u) * (126u * n + 152u)) <= (int32_t)(126u * n + 232u) ||
        ((a3 | a5 | a6) & 1u) || !(NH_QOK(l0, nl) || NH_RAMN(l0, nl)) ||
        !NH_RAMN(a3, k3 - a3) || !NH_RAMN(a5, 2u * m) || !NH_RAMN(a6, 2u * m) ||
        (a3 < s1 && k3 > s0) || (a5 < s1 && a5 + 2u * m > s0) || (a6 < s1 && a6 + 2u * m > s0), 0)) {
        NHW16_W(0x10134au, old); g_left = g0; return 0;
    }
    NAT_ENTER(NAT_HAND_K_00C40E);
    NAT_HAND_PATH(NAT_RAMQ(a1));
    uint32_t d6 = R.d[6], b = 0, d1w = (g_d1 & 0xffff0000u) | (n - 1u), d5w = d5;
    for (uint32_t j = 0; j < m; j++, l0 += 4u * n) {
        g_left -= 18 + 32;
        NHL32_W(a7 - 4u, 0xc544u); NHL32_W(a7 - 8u, d1w); NHL32_W(a7 - 12u, a3);
        nh_col(nh_span(l0, 4u * n), l0, n, a3, d4, d5w, &d6, &b);
        g_left -= 14 + 80 + 8;
        a3 = NHL32(a7 - 12u) + 16u;
        NHW16_W(a5, d2); a5 += 2u;
        NHW16_W(a6, d3); a6 += 2u;
        d2 |= 0x40u;
        g_left -= j + 1u < m ? 10 : 14;
    }
    g_left -= 76;
    NHL32_W(0x10133cu, a3); NHL32_W(0x101340u, a5); NHL32_W(0x101344u, a6);
    nat_ret = NHL32(a7) & 0xffffffu;
    g_a7 = a7 + 4u; g_a5 = a5;
    g_d0 = 0xffffu; g_d1 = NHL32(a7 - 8u);
    R.a[1] = l0; R.a[3] = a3; R.a[6] = a6;
    R.d[2] = (R.d[2] & 0xffff0000u) | d2; R.d[3] = (R.d[3] & 0xffff0000u) | d3; R.d[4] = d4; R.d[5] = d5;
    R.d[6] = d6; R.d[7] = b >> 4;
    R.n = a6 >> 31; R.z = a6 == 0; R.v = 0; R.c = 0; R.x = (b >> 3) & 1u;
    return 1;
}
#ifdef NAT_HAND_DIFF
/* random object fields (its flags at 3, X 4, Y 8, 30, the table index 31, 34) and the camera and base words */
static void nat_hf_00C40E(void) {
    uint32_t a0 = g_a0;
    if (NAT_RAMQ(a0) && NAT_RAMQ(a0 + 35u)) {
        nat_hand_rw(a0 + 2u); nat_hand_rw(a0 + 4u); nat_hand_rw(a0 + 8u); nat_hand_rw(a0 + 30u); nat_hand_rw(a0 + 34u);
    }
    nat_hand_rw(0x108698u); nat_hand_rw(0x10869au); nat_hand_rw(0x10137au); nat_hand_rw(0x101350u);
    R.d[2] = nat_hand_rnd(); R.d[3] = nat_hand_rnd(); g_d1 = nat_hand_rnd(); R.d[6] = nat_hand_rnd();
}
#endif
#ifdef NH_PIPE
NAT_HAND_FN(00C40E) {
    const uint32_t a0 = g_a0, a1 = R.a[1], a7 = g_a7, k = NHB8(a0 + 31u);
    if (NAT_RAMQ(a0) && !(a0 & 1u) && !((a1 | a7) & 1u) && NH_A7OK(a7) && k < NHP_SETS && (nhp_set[k].got || nhp_setread(k))) {
        const uint8_t *p = NH_RAMN(a1, 8u) ? NAT_P8(a1) : nhp_rom(a1, 8u);
        if (p && nhp_c40e(a0, a1, p, a7, nhp_set[k].tb)) { nat_ret = NHL32(a7) & 0xffffffu; g_a7 = a7 + 4u; return; }
    }
    NAT_HAND_RUN(00C40E);
}
#else
NAT_HAND_FN(00C40E) { NAT_HAND_RUN(00C40E); }
#endif
#endif

#ifdef NAT_HAND_K_00C39C   /* (the generator's: the function resident, nf_00C39C_g its generated code) */
/* 0xc39c (0xc392's: an object's sprite, a0 the object): its sprite set's P ROM bank, its frame's record, the record's
 * four box bytes to 48-54(a0) unless byte 3's bit 4 is set, then 0xc40e (a record of fewer than 5 columns) or 0xc5a0.
 *   c39c moveq #0,d7; move.b 31(a0),d7; add.w d7,d7; lea $c4c6(pc),a1; move.w 0(a1,d7.w),d4; move.w d4,$2ffff0
 *   c3b2 moveq #0,d0; move.b 31(a0),d0; add.w d0,d0; add.w d0,d0; lea $b0002,a1; movea.l 0(a1,d0.w),a1
 *   c3c6 move.w 32(a0),d0; add.w d0,d0; add.w d0,d0; movea.l 0(a1,d0.w),a1; btst #4,3(a0); bne c404
 *   c3dc move.b 4(a1),d7; ext.w d7; move.w d7,48(a0) (and 5, 6, 7 to 50, 52, 54)
 *   c404 cmpi.b #5,1(a1); bcc c5a0                                        (else into c40e)
 * Cycles as the generated function: 166 to the BNE, 10, or 12 + 112; 16 for the CMPI, 12 for the BCC not taken. Its
 * check points (c39c 128, c3cc 78, c3e6 84, c404 138) all pass where the entry has 428. The hand path takes the
 * records of fewer than 5 columns (0xc40e) and those of 5 or more (the BCC taken, 10: nh_c5a0, with its own check
 * points; 3-4 % of the calls in play_s1, s5 and s7, 94 % of those the generated function took before) where the write to the bank
 * register leaves the bank as it is (neo_bank_base_of: all but 902 of 0.53M / 3.2M / 4.9M calls there) and the
 * pointer and the record are in the P ROM (NH_QOK). The reads (the P ROM's and the work RAM's, none of them written
 * here) are then the same before the write as after it: they come first, and the write (nat_w16 at its il) and the
 * box only where the path is taken; else the generated function, no state changed. With NAT_HAND_DIFF the generated
 * code's order (the write between the reads, as its replayed bus calls; nat_hand_diff gives them back where the
 * path is not taken). Registers and flags as the generated function at its call of 0xc40e: a1, d4.w, d7, d0, Z and C of the
 * CMPI, X of the ADD at c3cc. */
/* 0xc5a0 (0xc39c's records of 5 columns or more: from its BCC at c40a, taken): the record in pieces of up to 4
 * columns, each one a copy of the record's header at 0x10182a (its column count at 0x10182b the piece's, its tile
 * rows at 0x101832 copied from the piece's columns) drawn by 0xc40e, the X byte at 0x10182c then 16 per column on:
 *   c5a0 move.l (a1),$10182a; move.l 4(a1),$10182e; move.l 8(a1),$101832; moveq #0,d6; move.b 1(a1),d7
 *   c5be tst.b d7; beq c63a; move.b d7,d5; cmpi.b #4,d7; bcs c5d2; move.b #4,d5
 *   c5d2 sub.b d5,d7; move.b d5,$10182b; lea 8(a1),a2; lea $101832,a3; adda.l d6,a2; moveq #0,d3; move.b 1(a1),d3;
 *        add.w d3,d3; add.w d3,d3; moveq #0,d0; move.b (a1),d0; subq.w #1,d0
 *   c5f8 moveq #0,d1; move.b d5,d1; subq.w #1,d1; movem.l a2,-(a7)
 *   c602 move.l (a2)+,(a3)+; dbf d1,c602
 *   c608 movem.l (a7)+,a2; adda.l d3,a2; dbf d0,c5f8
 *   c612 movem.l d5-d7/a1,-(a7); lea $10182a,a1; bsr c40e
 *   c620 movem.l (a7)+,d5-d7/a1; moveq #0,d0; move.b d5,d0; add.l d0,d0; add.l d0,d0; add.l d0,d6; add.l d0,d0;
 *        add.l d0,d0; add.b d0,$10182c; bra c5be
 *   c63a rts
 * Cycles, check points (c5be 140, c5f8 28, c602 146, c620 122: the generated function's, at every pass), the flags
 * its live sets keep (the same flag helpers and L) and the reads (nat_r*_rom at the generated il, as its bus calls
 * with NAT_HAND_DIFF) as the generated function; 0xc40e as its call (NH_CALL). The stack (the 20 bytes the pushes
 * use) in the work RAM at each check point, else the exact run from it (back here at the next one). Entered with
 * c404's span covering c5a0 to c5be (the caller's entry bound). */
/* (nh_c5a0's P ROM reads: the record, in the P ROM (0xc39c's NH_QOK), and its tile rows past it, by the shared bus
 * helper, the general access, as the generated code's nat_r*_rom where the page is not inline: the same bytes; with
 * NAT_HAND_DIFF nat_r*, as the generated code's bus calls there) */
#ifdef NAT_HAND_DIFF
#define NH_RB32(a, il, ipc, acc) nat_r32(NAT_LP, (a), (il), (ipc), (acc))
#define NH_RB8(a, il, ipc, acc) nat_r8(NAT_LP, (a), (il), (ipc), (acc))
#else
#define NH_RB32(a, il, ipc, acc) nat_r32_bus((a), (il), (ipc), (acc))
#define NH_RB8(a, il, ipc, acc) nat_r8_bus((a), (il), (ipc), (acc))
#endif
static __attribute__((noinline)) void nh_c5a0(void) {
    static const uint32_t cps_[4] NAT_TAB = {0xc5beu, 0xc5f8u, 0xc602u, 0xc620u};
    static const uint16_t spans_[4] NAT_TAB = {140, 28, 146, 122};
    static const void *const labs_[4] NAT_TAB = {&&H_C5BE, &&X_C5F8, &&X_C602, &&H_C620};
    uint32_t a1_, a2_, a3_, d3_, d5_, d6_, d7_, n_, z_, v_, c_, x_, xpc_, t, a7c = 1u;
#define NH_LOAD { a1_ = R.a[1]; a2_ = R.a[2]; a3_ = R.a[3]; d3_ = R.d[3]; d5_ = R.d[5]; d6_ = R.d[6]; d7_ = R.d[7]; \
    n_ = R.n; z_ = R.z; v_ = R.v; c_ = R.c; x_ = R.x; }
#define NH_SPILL { R.a[1] = a1_; R.a[2] = a2_; R.a[3] = a3_; R.d[3] = d3_; R.d[5] = d5_; R.d[6] = d6_; R.d[7] = d7_; \
    R.n = n_; R.z = z_; R.v = v_; R.c = c_; R.x = x_; }
/* (the stack at c5be, A: the 20 bytes below it and the long at it in the work RAM; checked there, then the same A
 * through the piece, the pushes and pops balanced: a7c, checked again only where a7 is not what it was) */
#define NH_STKA(A) (!((A) & 1u) && NAT_RAMQ((A) - 20u) && NH_A7OK(A))
#undef NH_OK
#define NH_OK return
    NH_LOAD
    g_left -= 112;
    NHL32_W(0x10182au, NH_RB32(a1_, g_left + 112, 0xc5a0u, 0x9090505u));
    NHL32_W(0x10182eu, NH_RB32(a1_ + 4u, g_left + 80, 0xc5a8u, 0x9090505u));
    NHL32_W(0x101832u, NH_RB32(a1_ + 8u, g_left + 48, 0xc5b0u, 0x9090505u));
    d6_ = 0;
    d7_ = (d7_ & ~0xffu) | NH_RB8(a1_ + 1u, g_left + 12, 0xc5bau, 0x505u);
H_C5BE:
    if (__builtin_expect(g_left <= 140 || !NH_STKA(g_a7), 0)) NH_X(0xc5beu);
    a7c = g_a7;
    g_left -= 4;
    nfl_logic(d7_ & 0xffu, 0xffu, 0x80u, 15);
    if (z_) { NAT_HAND_PATH(2); g_left -= 10 + 16; nat_ret = NHL32(g_a7) & 0xffffffu; g_a7 += 4u; NH_SPILL NH_OK; }
    g_left -= 12 + 12;
    d5_ = (d5_ & ~0xffu) | (d7_ & 0xffu);
    nfl_cmp(d7_ & 0xffu, 4u, 0xffu, 0x80u, 1);
    if (c_) g_left -= 10;
    else { NAT_HAND_PATH(3); g_left -= 12 + 8; d5_ = (d5_ & ~0xffu) | 4u; }
    g_left -= 92;
    d7_ = (d7_ & ~0xffu) | ((d7_ - d5_) & 0xffu);
    NHB8_W(0x10182bu, d5_);
    a3_ = 0x101832u; a2_ = a1_ + 8u + d6_;
    d3_ = 4u * NH_RB8(a1_ + 1u, g_left + 40, 0xc5e8u, 0x505u);
    g_d0 = NH_RB8(a1_, g_left + 16, 0xc5f2u, 0x505u);
    NHWORD(g_d0, nfl_sub(g_d0, 1u, 0xffffu, 0x8000u, 16));
    if (0) { X_C5F8: if (__builtin_expect(!NH_STKA(g_a7), 0)) NH_X(0xc5f8u); a7c = g_a7; }
H_C5F8:
    if (__builtin_expect(g_left <= 28, 0)) NH_X(0xc5f8u);
    g_left -= 28;
    g_d1 = d5_ & 0xffu;
    NHWORD(g_d1, nfl_sub(g_d1, 1u, 0xffffu, 0x8000u, 16));
    NHL32_W(g_a7 - 4u, a2_); g_a7 -= 4u;
    if (0) { X_C602: if (__builtin_expect(!NH_STKA(g_a7 + 4u) || a3_ - 0x101832u >= 0x1000u || (a3_ & 3u) != 2u, 0))
        NH_X(0xc602u); a7c = g_a7 + 4u; }
H_C602:
    if (__builtin_expect(g_left <= 146, 0)) NH_X(0xc602u);
    g_left -= 20;
    t = NH_RB32(a2_, g_left + 20, 0xc602u, 0x5050101u); a2_ += 4u;
    nfl_logic(t, 0xffffffffu, 0x80000000u, 15);
    NHL32_W(a3_, t);   /* (a3 from 0x101832, at most 255 rows of 4 longs: in the work RAM) */
    a3_ += 4u;
    t = (g_d1 - 1u) & 0xffffu; NHWORD(g_d1, t);
    if (t != 0xffffu) { g_left -= 10; goto H_C602; }
    g_left -= 14 + 28;
    a2_ = NHL32(g_a7) + d3_; g_a7 += 4u;
    t = (g_d0 - 1u) & 0xffffu; NHWORD(g_d0, t);
    if (t != 0xffffu) { g_left -= 10; goto H_C5F8; }
    g_left -= 14 + 70;
    NHL32_W(g_a7 - 4u, a1_); NHL32_W(g_a7 - 8u, d7_); NHL32_W(g_a7 - 12u, d6_); NHL32_W(g_a7 - 16u, d5_);
    g_a7 -= 16u;
    a1_ = 0x10182au;
    NHL32_W(g_a7 - 4u, 0xc620u); g_a7 -= 4u;
    NH_CALL(0xc620u, nf_00C40E, NAT_HAND_K_00C39C);
H_C620:
    if (__builtin_expect(g_left <= 122 || g_a7 + 16u != a7c, 0)) {
        if (g_left <= 122 || !NH_STKA(g_a7 + 16u)) NH_X(0xc620u);
        a7c = g_a7 + 16u;
    }
    g_left -= 122;
    d5_ = NHL32(g_a7); d6_ = NHL32(g_a7 + 4u); d7_ = NHL32(g_a7 + 8u); a1_ = NHL32(g_a7 + 12u); g_a7 += 16u;
    g_d0 = 16u * (d5_ & 0xffu);
    d6_ += 4u * (d5_ & 0xffu);
    NHB8_W(0x10182cu, nfl_add(NHB8(0x10182cu), g_d0 & 0xffu, 0xffu, 0x80u, 31));
    goto H_C5BE;
    NH_XRUN(4, NAT_HAND_K_00C39C)
#undef NH_OK
#ifdef NAT_HAND_DIFF
#define NH_OK return 1
#else
#define NH_OK return
#endif
#undef NH_STKA
#undef NH_LOAD
#undef NH_SPILL
}
#if defined(NH_G3_COUNT) && !defined(NAT_HAND_DIFF) && !defined(N64)
/* (host, NATIVE_XCF=-DNH_G3_COUNT: why the hand path leaves a call to the generated function) */
#include <stdio.h>
static uint64_t nh_c39cn[7];
static void nh_c39c_report(void) {
    fprintf(stderr, "NH_C39C_COUNT: %llu calls; to the generated function: cycles %llu, object %llu, bank %llu, set %llu, "
        "record %llu, 5 columns or more %llu\n", (unsigned long long)nh_c39cn[0], (unsigned long long)nh_c39cn[1],
        (unsigned long long)nh_c39cn[2], (unsigned long long)nh_c39cn[3], (unsigned long long)nh_c39cn[4],
        (unsigned long long)nh_c39cn[5], (unsigned long long)nh_c39cn[6]);
}
#define NH_C39C_C(i) do { if (!nh_c39cn[0]++ && !(i)) atexit(nh_c39c_report); if (i) nh_c39cn[i]++; } while (0)
#else
#define NH_C39C_C(i) ((void)0)
#endif
NAT_HAND_AI int nat_h_00C39C(void) {
    uint32_t a0 = g_a0;
    NH_C39C_C(0);
    if (__builtin_expect(g_left <= 428, 0)) { NH_C39C_C(1); return 0; }
    if (__builtin_expect((a0 & 1u) || !NH_RAMN(a0, 56u), 0)) { NH_C39C_C(2); return 0; }
    int32_t g0 = g_left;
    const uint32_t b31 = NHB8(a0 + 31u), w32 = NHW16(a0 + 32u), d0 = (4u * w32) & 0xffffu, f3 = NHB8(a0 + 3u);
    uint32_t d4w, t, a1, b1, bx[4] = {0, 0, 0, 0};
    g_left = g0 - 166;
    d4w = nat_r16_rom(NAT_LP, 0xc4c6u + 2u * b31, g_left + 138, 0xc3a8u, 0x707u);
#ifdef NAT_HAND_DIFF
    nat_w16(NAT_LP, 0x2ffff0u, d4w, g_left + 124, 0xc3acu, 0x909u);
#endif
#define NH_C39C_NO { g_left = g0; return 0; }
#ifndef NAT_HAND_DIFF
    if (__builtin_expect(neo_bank_base_of(d4w) != NEO.bank_base, 0)) { NH_C39C_C(3); NH_C39C_NO }
#endif
    t = nat_r32_rom(NAT_LP, 0xb0002u + 4u * b31, g_left + 72, 0xc3c2u, 0xb0b0707u) + SX16(d0);
    if (__builtin_expect(!NH_QOK(t, 4u), 0)) { NH_C39C_C(4); NH_C39C_NO }
    a1 = nat_r32_rom(NAT_LP, t, g_left + 34, 0xc3ceu, 0xb0b0707u);
    if (__builtin_expect(!NH_QOK(a1, 8u), 0)) { NH_C39C_C(5); NH_C39C_NO }
    if (!(f3 & 0x10u)) {
        g_left -= 12 + 112;
        for (uint32_t k = 0; k < 4u; k++)
            bx[k] = nat_r8_rom(NAT_LP, a1 + 4u + k, g_left + 112 - 28 * (int32_t)k, 0xc3dcu + 10u * k, 0x505u);
    } else g_left -= 10;
    g_left -= 16;
    b1 = nat_r8_rom(NAT_LP, a1 + 1u, g_left + 16, 0xc404u, 0x909u);
#undef NH_C39C_NO
    NAT_ENTER(NAT_HAND_K_00C39C);
    NAT_HAND_PATH(f3 & 0x10u ? 1 : 0);
#ifndef NAT_HAND_DIFF
    { const int32_t gl = g_left, gw = g0 - 166; g_left = gw; nat_w16(NAT_LP, 0x2ffff0u, d4w, gw + 124, 0xc3acu, 0x909u);
      g_left = gl + (g_left - gw); }
#endif
    uint32_t d7 = 2u * b31;
    if (!(f3 & 0x10u)) {
        for (uint32_t k = 0; k < 4u; k++) NHW16_W(a0 + 48u + 2u * k, SX8(bx[k]));
        d7 = SX8(bx[3]) & 0xffffu;
    }
    R.a[1] = a1; R.d[4] = (R.d[4] & 0xffff0000u) | d4w; R.d[7] = d7; g_d0 = d0;
    R.z = 0; R.x = (w32 >> 14) & 1u;
    if (b1 >= 5u) { NH_C39C_C(6); g_left -= 10; R.c = 0; nh_c5a0(); return 1; }
    g_left -= 12; R.c = 1;
    nf_00C40E();
    return 1;
}
#ifdef NAT_HAND_DIFF
/* random flags (byte 3: bit 4); not the set (31) or frame (32) words: a random one takes the generated run's reads
 * through any pointer, to addresses the bus does not model */
static void nat_hf_00C39C(void) {
    uint32_t a0 = g_a0;
    if (!(a0 & 1u) && NH_RAMN(a0, 56u)) nat_hand_rw(a0 + 2u);
}
#endif
#ifdef NH_PIPE
NAT_HAND_FN(00C39C) {
    const uint32_t a0 = g_a0, a7 = g_a7;
    if (NAT_RAMQ(a0) && NAT_RAMQ(a0 + 55u) && !((a0 | a7) & 1u) && NH_A7OK(a7) && nhp_c39c(a0, a7)) {
        nat_ret = NHL32(a7) & 0xffffffu; g_a7 = a7 + 4u; return;
    }
    NAT_HAND_RUN(00C39C);
}
#else
NAT_HAND_FN(00C39C) { NAT_HAND_RUN(00C39C); }
#endif
#endif

#ifdef NAT_HAND_K_00C392   /* (the generator's: the function resident, nf_00C392_g its generated code) */
/* 0xc392: tst.b 35(a0); beq c39c; rts. Cycles (12, then 10, or 12 + 16), check point (c392, span 40) and flags (N Z
 * V C of the TST) as the generated function; the RTS's long in the work RAM (NH_A7OK), else the generated one. */
NAT_HAND_AI int nat_h_00C392(void) {
    uint32_t a0 = g_a0, a7 = g_a7;
    if (__builtin_expect(g_left <= 40 || !NAT_RAMQ(a0 + 35u), 0)) return 0;
    const uint32_t b = NHB8(a0 + 35u);
    if (__builtin_expect(b && !NH_A7OK(a7), 0)) return 0;
    NAT_ENTER(NAT_HAND_K_00C392);
    g_left -= 12;
    R.n = b >> 7; R.z = b == 0; R.v = 0; R.c = 0;
    if (!b) { NAT_HAND_PATH(0); g_left -= 10; nf_00C39C(); return 1; }
    NAT_HAND_PATH(1);
    g_left -= 12 + 16;
    nat_ret = NHL32(a7) & 0xffffffu; g_a7 = a7 + 4u;
    return 1;
}
#ifdef NAT_HAND_DIFF
static void nat_hf_00C392(void) { uint32_t a0 = g_a0; if (!(a0 & 1u) && NH_RAMN(a0, 36u)) nat_hand_rw(a0 + 34u); }
#endif
NAT_HAND_FN(00C392) { NAT_HAND_RUN(00C392); }
#endif

#ifdef NAT_HAND_K_00C2DC   /* (the generator's: the function resident, nf_00C2DC_g its generated code) */
/* 0xc2dc (an object's sprites, a0 the object: 0xc392's, or 0xc322's copy of the list at 0x107514 where byte 3's bit 2
 * is set; the camera words cleared; byte 30 cleared and byte 3's bit 1 toggled where byte 30 is not 0, else bit 1
 * cleared):
 *   c2dc btst #2,3(a0); bne c31c; bsr c392
 *   c2ea clr.w $108698; clr.w $10869a; tst.b 30(a0); beq c314
 *   c2fe clr.b 30(a0); bclr #1,3(a0); bne c31a; bset #1,3(a0); rts
 *   c314 bclr #1,3(a0)
 *   c31a rts
 *   c31c bsr c322; bra c2ea
 * Cycles, check points (c2dc 46, c2ea 148, c320 10) and flags as the generated function (Z of the BTST at the calls;
 * at the end N V C clear, Z of the last BCLR / BSET); the callees as theirs (NH_CALL). The object (its bytes 3 and
 * 30) and the stack in the work RAM, else the generated function at the entry, the exact run at c2ea. */
NH_DEF(00C2DC, ".text.nf_00C2DC") {
    if (__builtin_expect(g_left <= 46 || !NAT_RAMQ(g_a0 + 3u) || !NH_A7OK(g_a7 - 4u) || (g_a7 & 1u), 0)) NH_NO(00C2DC);
    NAT_ENTER(NAT_HAND_K_00C2DC);
    static const uint32_t cps_[3] NAT_TAB = {0xc2dcu, 0xc2eau, 0xc320u};
    static const uint16_t spans_[3] NAT_TAB = {46, 148, 10};
    static const void *const labs_[3] NAT_TAB = {&&H_C2DC, &&H_C2EA, &&H_C320};
    uint32_t a0, f, n_, z_, v_, c_, x_, xpc_;
#define NH_LOAD { n_ = R.n; z_ = R.z; v_ = R.v; c_ = R.c; x_ = R.x; }
#define NH_SPILL { R.n = n_; R.z = z_; R.v = v_; R.c = c_; R.x = x_; }
    NH_LOAD
H_C2DC:
    g_left -= 16;
    z_ = !(NHB8(g_a0 + 3u) & 4u);
    if (!z_) {
        NAT_HAND_PATH(0);
        g_left -= 10 + 18;
        NHL32_W(g_a7 - 4u, 0xc320u); g_a7 -= 4u;
        NH_CALL(0xc320u, nf_00C322, NAT_HAND_K_00C2DC);
H_C320:
        if (__builtin_expect(g_left <= 10, 0)) NH_X(0xc320u);
        g_left -= 10;
    } else {
        g_left -= 12 + 18;
        NHL32_W(g_a7 - 4u, 0xc2eau); g_a7 -= 4u;
        NH_CALL(0xc2eau, nf_00C392, NAT_HAND_K_00C2DC);
    }
H_C2EA:
    a0 = g_a0;
    if (__builtin_expect(g_left <= 148 || !NAT_RAMQ(a0 + 3u) || !NAT_RAMQ(a0 + 30u) || !NH_A7OK(g_a7), 0)) NH_X(0xc2eau);
    g_left -= 52;
    NHW16_W(0x108698u, 0); NHW16_W(0x10869au, 0);
    n_ = 0; v_ = 0; c_ = 0;
    if (!NHB8(a0 + 30u)) {
        NAT_HAND_PATH(1);
        g_left -= 10 + 20;
        f = NHB8(a0 + 3u); z_ = !(f & 2u); NHB8_W(a0 + 3u, f & ~2u);
    } else {
        g_left -= 12 + 36;
        NHB8_W(a0 + 30u, 0);
        f = NHB8(a0 + 3u); z_ = !(f & 2u); NHB8_W(a0 + 3u, f & ~2u);
        if (!z_) { NAT_HAND_PATH(2); g_left -= 10; }
        else { NAT_HAND_PATH(3); g_left -= 12 + 20; f = NHB8(a0 + 3u); z_ = !(f & 2u); NHB8_W(a0 + 3u, f | 2u); }
    }
    g_left -= 16;
    nat_ret = NHL32(g_a7) & 0xffffffu; g_a7 += 4u;
    NH_SPILL
    NH_OK;
    NH_XRUN(3, NAT_HAND_K_00C2DC)
#undef NH_LOAD
#undef NH_SPILL
}
#ifdef NAT_HAND_DIFF
/* random flags (byte 3: bits 1, 2 and 4) and bytes 30 / 35 (byte 30 alone: 31 is 0xc39c's set) */
static void nat_hf_00C2DC(void) {
    uint32_t a0 = g_a0;
    if (!(a0 & 1u) && NH_RAMN(a0, 36u)) {
        nat_hand_rw(a0 + 2u); nat_hand_rw(a0 + 34u);
        NHB8_W(a0 + 30u, nat_hand_rnd() & 1u ? 0u : nat_hand_rnd() & 0xffu);
    }
}
#endif
NAT_HAND_FN_NI(00C2DC);
#endif

#ifdef NAT_HAND_K_005A0C   /* (the generator's: the function resident, nf_005A0C_g its generated code) */
/* 0x5a0c (the palette fade, once per palette that fades: a0 its record, d7 the palette): when the record's step count
 * is due (byte 1 == byte 2), its 16 colours one step from the work RAM's palette at 0x10b200 + 32 d7 toward the target
 * at long 4(a0), through the step table at 0xa6000 + byte 3 and the colour words at 0x5da4 / 0x5de4 / 0x5e24, to the
 * buffer at 0x109000 + 32 (byte 0 - 1), and the byte at 0x10150e + byte 0 - 1 set.
 *   5a0c move.b 1(a0),d0; cmp.b 2(a0),d0; beq 5a1e; addq.b #1,2(a0); rts     (not due: the generated function)
 *   5a1e clr.b 2(a0); moveq #0,d0; move.w d7,d0; lsl.w #5,d0; addi.l #$10b200,d0; movea.l d0,a1; movea.l 4(a0),a2;
 *        moveq #0,d0; move.b (a0),d0; subq.b #1,d0; lsl.w #5,d0; addi.l #$109000,d0; movea.l d0,a3;
 *        lea $a6000,a5; moveq #0,d0; move.b 3(a0),d0; adda.l d0,a5; move.w #15,d6
 *   5a58 moveq #0,d2; move.w d2,d3; move.w d2,d4; clr.b $10100f
 *        (red, green, blue: the source's component s from (a1) (the word's 4 bits << 1, its low bit from bit 14, 13,
 *        12), the target's d from (a2), s to $10100e, d0.w = word $10100e << 2 (s << 10), + d << 5; the step table's
 *        byte at a5 + d0.w to d2.b, d3.b, d4.b)
 *        lea $5da4,a4; move.w (a4,d2.w),d2; lea 64(a4),a4; or.w (a4,d3.w),d2; lea 64(a4),a4; or.w (a4,d4.w),d2;
 *        move.w d2,(a3); moveq #0,d0; move.b (a0),d0; subq.b #1,d0; addi.l #$10150e,d0; movea.l d0,a4;
 *        move.b #$ff,(a4); addq.l #2,a1; addq.l #2,a2; addq.l #2,a3; dbf d6,5a58
 *   5b50 addq.b #1,3(a0); tst.b (a6); beq 5b6c; cmpi.b #$10,3(a0); bne 5b94; clr.b (a6); clr.b (a0); rts
 *   5b6c cmpi.b #$20,3(a0); bne 5b94; clr.b (a6); clr.b (a0); suba.l #32,a2; suba.l #32,a3; move.l (a2)+,(a3)+ x 8
 *   5b94 rts
 * Cycles and check points as the generated function: 24 to the BEQ, 10 + 176 to 5a58; per colour 788 and 10 / 14 for
 * the DBF (the check point 5a58, span 1084, at every colour); 24 to the BEQ, then 12 + 16 + 10 / 12 + 44 or 10 + 16 +
 * 10 / 12 + 204, and 16 at 5b94. The hand path takes the due call when no check point would stop it (the 16th
 * colour's: g_left - 210 - 15 * 798 > 1084) with the record, a1's 32 bytes, a6 and the stack in the work RAM and the
 * target in the P ROM (NH_QOK) or the work RAM, even: the reads of the P ROM take no time, so the count is the
 * generated function's. Every access in the generated code's order (the record's bytes read again where it reads
 * them); the P ROM's bytes through nh_span's pointers or as the generated code's reads (nat_r8_rom / nat_r16_rom at
 * their il, the step table's always so), the pointers taken again after a read that went to the bus. Registers as the
 * generated function leaves them; flags: the CMPI's (or the CLR's, or the last long's), X the ADDQ's at 5b50. */
#if (defined(NAT_NHW) || defined(P1_NHW)) && !defined(NAT_HAND_DIFF) && !defined(NAT_BUSSTAT) && !defined(NAT_NOROMPTR)
#define NH_PAL_ROMQ 1
#endif
NAT_HAND_AI int nat_h_005A0C(void) {
    uint32_t a0 = g_a0, a6 = R.a[6], a7 = g_a7;
    if (__builtin_expect(g_left <= 13264 || (a0 & 1u) || !NH_RAMN(a0, 8u) || !NAT_RAMQ(a6) || !NH_A7OK(a7), 0)) return 0;
    if (NHB8(a0 + 1u) != NHB8(a0 + 2u)) return 0;
    uint32_t a1 = 0x10b200u + ((R.d[7] << 5) & 0xffffu), a2 = NHL32(a0 + 4u);
    if (__builtin_expect(!NH_RAMN(a1, 32u) || (a2 & 1u) || !(NH_QOK(a2, 32u) || NH_RAMN(a2, 32u)), 0)) return 0;
    NAT_ENTER(NAT_HAND_K_005A0C);
    uint32_t n_, z_, v_, c_, x_;
    g_left -= 24 + 10 + 176;
    NHB8_W(a0 + 2u, 0);
    uint32_t a3 = 0x109000u + (((NHB8(a0) - 1u) & 0xffu) << 5);
    const uint32_t a5 = 0xa6000u + NHB8(a0 + 3u);
    const uint8_t *p2 = nh_span(a2, 32u), *pt = nh_span(0x5da4u, 384u);
    uint32_t a4 = 0, hb = 0, t = 0, b2 = 0, b3 = 0, b4 = 0, w2 = 0, s, d, i;
    const uint32_t a2s = a2;
    /* the P ROM's reads where nh_span gave no pointer: inline from the page in memory (nat_romq), or the generated
     * code's read at its il (a page fetched: the pointers taken again); without nat_romq always the generated code's
     * read, no pointers */
#ifdef NH_PAL_ROMQ
#define NH_RE do { if (p2) p2 = nh_span(a2, a2s + 32u - a2); if (pt) pt = nh_span(0x5da4u, 384u); } while (0)
#define NH_RB(r, a, il, ipc) do { const uint32_t ra_ = (a); const uint8_t *rp_ = nat_romq(ra_ & 0xfffffeu); \
        if (__builtin_expect(rp_ != 0, 1)) r = rp_[ra_ & 1u]; \
        else { r = nat_r8(NAT_LP, ra_, g_left + (il), (ipc), acc_); NH_RE; } } while (0)
#define NH_RW(r, a, il, ipc) do { const uint32_t ra_ = (a); const uint8_t *rp_ = nat_romq(ra_ & 0xfffffeu); \
        if (__builtin_expect(rp_ != 0, 1)) r = (uint32_t)rp_[0] << 8 | rp_[1]; \
        else { r = nat_r16(NAT_LP, ra_, g_left + (il), (ipc), acc_); NH_RE; } } while (0)
#else
    p2 = pt = 0;
#define NH_RB(r, a, il, ipc) (r = nat_r8_rom(NAT_LP, (a), g_left + (il), (ipc), acc_))
#define NH_RW(r, a, il, ipc) (r = nat_r16_rom(NAT_LP, (a), g_left + (il), (ipc), acc_))
#endif
    /* the target's byte and word at a2 (ilb: the byte's il past the colour's 788), the step table's byte at a5 + i */
#define NH_PT(ilb, ipcb) do { if (__builtin_expect(p2 != 0, 1)) { hb = p2[0]; t = (uint32_t)p2[0] << 8 | p2[1]; } else { const uint32_t acc_ = 0x101u; \
        NH_RB(hb, a2, (ilb), (ipcb)); NH_RW(t, a2, (ilb) - 8, (ipcb) + 2u); } } while (0)
#define NH_ST(r, il, ipc) do { const uint32_t acc_ = 0x707u; NH_RB(r, a5 + (uint32_t)(int32_t)(int16_t)i, (il), (ipc)); } while (0)
#define NH_TW(r, off, b, il, ipc) do { if (__builtin_expect(pt != 0, 1)) r = (uint32_t)pt[(off) + ((b) & 0xfeu)] << 8 | pt[(off) + ((b) & 0xfeu) + 1u]; \
        else { const uint32_t acc_ = 0x707u; NH_RW(r, 0x5da4u + (off) + (b), (il), (ipc)); } } while (0)
    for (uint32_t k = 0; k < 16u; k++) {
        g_left -= 788;
        NHB8_W(0x10100fu, 0);
        const uint32_t w = NHW16(a1);
        /* red */
        s = ((w >> 7) & 0x1eu) | ((w >> 14) & 1u);
        NH_PT(682, 0x5a76u);
        d = ((t >> 7) & 0x1eu) | ((hb >> 6) & 1u);
        NHB8_W(0x10100eu, s);
        i = ((NHW16(0x10100eu) << 2) + (d << 5)) & 0xffffu;
        NH_ST(b2, 548, 0x5a9cu);
        /* green */
        s = ((w >> 3) & 0x1eu) | ((w >> 13) & 1u);
        NH_PT(470, 0x5ab2u);
        d = ((t >> 3) & 0x1eu) | ((hb >> 5) & 1u);
        NHB8_W(0x10100eu, s);
        i = ((NHW16(0x10100eu) << 2) + (d << 5)) & 0xffffu;
        NH_ST(b3, 346, 0x5ad8u);
        /* blue */
        s = ((w << 1) & 0x1eu) | ((w >> 12) & 1u);
        NH_PT(278, 0x5aeeu);
        d = ((t << 1) & 0x1eu) | ((hb >> 4) & 1u);
        NHB8_W(0x10100eu, s);
        i = ((NHW16(0x10100eu) << 2) + (d << 5)) & 0xffffu;
        NH_ST(b4, 164, 0x5b14u);
        { uint32_t u_, v_w; NH_TW(w2, 0u, b2, 142, 0x5b1cu); NH_TW(u_, 64u, b3, 120, 0x5b24u);
          NH_TW(v_w, 128u, b4, 98, 0x5b2cu); w2 |= u_ | v_w; }
        NHW16_W(a3, w2);
        a4 = 0x10150eu + ((NHB8(a0) - 1u) & 0xffu);
        NHB8_W(a4, 0xffu);
        a1 += 2u; a2 += 2u; a3 += 2u;
        if (p2) p2 += 2;
        g_left -= k < 15u ? 10 : 14;
    }
#undef NH_PT
#undef NH_ST
#undef NH_TW
#undef NH_RB
#undef NH_RW
#ifdef NH_RE
#undef NH_RE
#endif
    g_d0 = a4;
    g_d1 = (g_d1 & 0xffff0000u) | (d << 5);
    g_a5 = a5;
    R.d[2] = w2; R.d[3] = (R.d[3] & 0xffff0000u) | b3; R.d[4] = (R.d[4] & 0xffff0000u) | b4;
    R.d[5] = (R.d[5] & 0xffff0000u) | ((hb >> 4) & 1u); R.d[6] |= 0xffffu;
    g_left -= 24;
    s = NHB8(a0 + 3u); (void)nfl_add(s, 1u, 0xffu, 0x80u, 16); NHB8_W(a0 + 3u, (s + 1u) & 0xffu);
    if (NHB8(a6)) {
        g_left -= 12 + 16;
        nfl_cmp(NHB8(a0 + 3u), 0x10u, 0xffu, 0x80u, 15);
        if (!z_) { NAT_HAND_PATH(1); g_left -= 10; goto out; }
        NAT_HAND_PATH(0);
        g_left -= 12 + 44;
        NHB8_W(a6, 0); NHB8_W(a0, 0);
        n_ = 0; z_ = 1; v_ = 0; c_ = 0;
        goto ret;
    }
    g_left -= 10 + 16;
    nfl_cmp(NHB8(a0 + 3u), 0x20u, 0xffu, 0x80u, 15);
    if (!z_) { NAT_HAND_PATH(2); g_left -= 10; goto out; }
    NAT_HAND_PATH(3);
    g_left -= 12 + 204;
    NHB8_W(a6, 0); NHB8_W(a0, 0);
    a2 -= 32u; a3 -= 32u;
    for (uint32_t j = 0; j < 8u; j++, a2 += 4u, a3 += 4u) {
        t = nat_r32_rom(NAT_LP, a2, g_left + 160 - 20 * (int32_t)j, 0x5b84u + 2u * j, 0x5050101u);
        NHL32_W(a3, t);
    }
    n_ = t >> 31; z_ = t == 0; v_ = 0; c_ = 0;
out:
    g_left -= 16;
ret:
    nat_ret = NHL32(a7) & 0xffffffu;
    g_a7 = a7 + 4u;
    R.a[1] = a1; R.a[2] = a2; R.a[3] = a3; R.a[4] = a4;
    R.n = n_; R.z = z_; R.v = v_; R.c = c_; R.x = x_;
    return 1;
}
#ifdef NAT_HAND_DIFF
/* random source colours, step (byte 3: near the ends 0x10 and 0x20 too), the flag at (a6) and d1 to d6 */
static void nat_hf_005A0C(void) {
    uint32_t a0 = g_a0, a1 = 0x10b200u + ((R.d[7] << 5) & 0xffffu), r = nat_hand_rnd();
    if (NAT_RAMQ(a1) && NAT_RAMQ(a1 + 31u)) for (uint32_t k = 0; k < 32u; k += 2u) nat_hand_rw(a1 + k);
    if (NAT_RAMQ(a0) && NAT_RAMQ(a0 + 3u)) {
        static const uint8_t st[6] = {0x0f, 0x1f, 0xff, 0x10, 0x00, 0x7f};
        NHB8_W(a0 + 3u, r & 0x100u ? st[(r >> 9) % 6u] : r & 0xffu);
    }
    if (NAT_RAMQ(R.a[6])) NHB8_W(R.a[6], r & 0x10000u ? 0 : r >> 24);
    g_d1 = nat_hand_rnd(); R.d[2] = nat_hand_rnd(); R.d[3] = nat_hand_rnd(); R.d[4] = nat_hand_rnd();
    R.d[5] = nat_hand_rnd(); R.d[6] = nat_hand_rnd();
}
#endif
NAT_HAND_FN(005A0C) { NAT_HAND_RUN(005A0C); }
#endif

#ifdef NAT_HAND_K_014356   /* (the generator's: the function resident, nf_014356_g its generated code) */
/* 0x14356 (an object's routine, a0 its record: the jump table on byte 2), its running state (byte 2 = 4) with the
 * three calls it makes in one go:
 *   14356 moveq #0,d0; move.b 2(a0),d0; jmp 1435e+2(pc,d0.w); (4:) bra.w 143d6   (0, the start, or another value:
 *        the generated function)
 *   143d6 jsr $bc88; jsr $bc76; jsr $4932; addi.w #-32,20(a0); bmi 136cc (the end: the generated function);
 *        clr.b 35(a0); cmpi.w #$400,20(a0); bcc 14414; move.b $101009,d0; add.b $101349,d0; andi.b #1,d0;
 *        move.b d0,35(a0)
 *   14414 move.w 60(a0),d0; add.w d0,58(a0); moveq #0,d0; move.b 57(a0),d0; lsl.w #4,d0; move.b 58(a0),d1;
 *        andi.w #$f,d1; add.w d1,d0; addi.w #$4f2,d0; move.w d0,32(a0); rts
 *   bc88  move.b 22(a0),d0; cmp.b 25(a0),d0; bne bca2; move.b 20(a0),d1; cmp.b 24(a0),d1; bne bca2; rts
 *   bca2  move.b d0,25(a0); move.b d1,24(a0) (d1: the caller's when 22 and 25 differ); moveq #0,d0; move.b 22(a0),d0;
 *         move.w d0,d1; addi.w #$40,d1; andi.w #$ff,d1; add.w d0,d0; add.w d1,d1; lea $191c,a1;
 *         move.w (a1,d0.w),d0; move.w (a1,d1.w),d1; ext.l d0; ext.l d1; asl.l #7,d0; asl.l #7,d1; moveq #0,d2;
 *         moveq #0,d3; move.b 20(a0),d7; (bcdc:) tst.b d7; beq bcea; subq.b #1,d7; add.l d0,d2; add.l d1,d3;
 *         bra bcdc; (bcea:) move.l d2,12(a0); move.l d3,16(a0); rts
 *   bc76  move.l 12(a0),d0; move.l 16(a0),d1; add.l d0,4(a0); add.l d1,8(a0); rts
 *   4932  move.w $101412,d0; move.w $101414,d1; add.w d0,4(a0); add.w d1,8(a0); rts
 * Cycles and check points as the generated functions: 30 and 10 to 143d6 (check points 14356, span 30, and 14364,
 * 30), 20 for each JSR (143dc and 143e2, span 20), bc88's 24 + 12 + 24 + 12 + 16 (its entry's span 250), or 24 + 10
 * (or 12 + 24 + 10) + 180, 46 per step of its loop (the check point bcdc, span 62), 4 + 10 + 48; bc76's 96 (span
 * 96), 4932's 80 (span 80); 20 + 12 (143e8, span 246), 32, 10 or 12 + 52, 118. The hand path takes the running state
 * when no check point would stop it (143e8's binds: g_left > the cycles to it + 246), the record (64 bytes) and the
 * stack's 8 bytes in the work RAM, apart, and the ADDI not negative (word 20, which none of the calls writes): the
 * BMI's end is the generated function's. Every access in the generated code's order, the return addresses written
 * at a7 - 4; the two words of the table at 0x191c read as the generated code (nat_r16_rom at their il). Registers as
 * the generated functions leave them (bc88's d2 d3 d7 a1 only on its long path); flags: the word to 32(a0) (N Z, V
 * C clear), X the ADDI's at 1442e. */
NAT_HAND_AI int nat_h_014356(void) {
    const uint32_t a0 = g_a0, a7 = g_a7;
    if (__builtin_expect((a0 & 1u) || !NH_RAMN(a0, 64u) || !NH_A7OK(a7) || !NH_A7OK(a7 - 4u) ||
                         (a0 < a7 + 4u && a0 + 64u > a7 - 4u) || NHB8(a0 + 2u) != 4u ||
                         (((NHW16(a0 + 20u) + 0xffe0u) & 0x8000u)), 0)) return 0;
    /* bc88's path and cycles first (nothing written yet): the long one when 22 / 25 or 20 / 24 differ */
    const uint32_t b22 = NHB8(a0 + 22u), b20 = NHB8(a0 + 20u);
    int lng, cmp2 = 0; int32_t c88;
    if (b22 != NHB8(a0 + 25u)) { lng = 1; c88 = 24 + 10 + 180 + 46 * (int32_t)b20 + 4 + 10 + 48; }
    else if (b20 != NHB8(a0 + 24u)) { lng = 1; cmp2 = 1; c88 = 24 + 12 + 24 + 10 + 180 + 46 * (int32_t)b20 + 4 + 10 + 48; }
    else { lng = 0; c88 = 24 + 12 + 24 + 12 + 16; }
    if (__builtin_expect(g_left <= 60 + c88 + 216 + 246, 0)) return 0;
    NAT_ENTER(NAT_HAND_K_014356);
    uint32_t d0, d1 = g_d1, t, u;
    g_left -= 30 + 10 + 20;
    NHL32_W(a7 - 4u, 0x143dcu);
    if (lng) {
        g_left -= c88 - 4 - 10 - 48 - 46 * (int32_t)b20;   /* to the loop */
        NHB8_W(a0 + 25u, b22);
        /* d1: 20(a0) when 22 and 25 were equal (the second compare made), else the caller's */
        if (cmp2) d1 = (d1 & 0xffffff00u) | b20;
        NHB8_W(a0 + 24u, d1);
        d0 = NHB8(a0 + 22u);
        uint32_t i1 = ((d0 + 0x40u) & 0xffu) * 2u;
        d1 = (d1 & 0xffff0000u) | i1;
        t = nat_r16_rom(NAT_LP, 0x191cu + 2u * d0, g_left + 100, 0xbcc4u, 0x707u);
        u = nat_r16_rom(NAT_LP, 0x191cu + i1, g_left + 86, 0xbcc8u, 0x707u);
        d0 = (uint32_t)(int32_t)(int16_t)t << 7; d1 = (uint32_t)(int32_t)(int16_t)u << 7;
        const uint32_t n = NHB8(a0 + 20u);
        R.d[7] = R.d[7] & 0xffffff00u; R.a[1] = 0x191cu;
        R.d[2] = d0 * n; R.d[3] = d1 * n;
        g_left -= 46 * (int32_t)n + 4 + 10 + 48;
        NHL32_W(a0 + 12u, R.d[2]); NHL32_W(a0 + 16u, R.d[3]);
    } else g_left -= c88;
    g_left -= 20 + 96;
    NHL32_W(a7 - 4u, 0x143e2u);
    d0 = NHL32(a0 + 12u); d1 = NHL32(a0 + 16u);
    NHL32_W(a0 + 4u, NHL32(a0 + 4u) + d0); NHL32_W(a0 + 8u, NHL32(a0 + 8u) + d1);
    g_left -= 20 + 80;
    NHL32_W(a7 - 4u, 0x143e8u);
    d0 = (d0 & 0xffff0000u) | NHW16(0x101412u); d1 = (d1 & 0xffff0000u) | NHW16(0x101414u);
    NHW16_W(a0 + 4u, NHW16(a0 + 4u) + d0); NHW16_W(a0 + 8u, NHW16(a0 + 8u) + d1);
    g_left -= 20 + 12 + 32;
    t = (NHW16(a0 + 20u) + 0xffe0u) & 0xffffu; NHW16_W(a0 + 20u, t);
    NHB8_W(a0 + 35u, 0);
    if (NHW16(a0 + 20u) >= 0x400u) g_left -= 10;
    else {
        g_left -= 12 + 52;
        d0 = (d0 & 0xffffff00u) | ((NHB8(0x101009u) + NHB8(0x101349u)) & 1u);
        NHB8_W(a0 + 35u, d0);
    }
    g_left -= 118;
    t = NHW16(a0 + 60u);
    NHW16_W(a0 + 58u, NHW16(a0 + 58u) + t);
    d1 = (d1 & 0xffff0000u) | (NHB8(a0 + 58u) & 0xfu);
    t = ((NHB8(a0 + 57u) << 4) & 0xffffu) + (d1 & 0xffffu);
    d0 = (t + 0x4f2u) & 0xffffu;
    NHW16_W(a0 + 32u, d0);
    nat_ret = NHL32(a7) & 0xffffffu;
    g_a7 = a7 + 4u; g_d0 = d0; g_d1 = d1;
    R.n = d0 >> 15; R.z = d0 == 0; R.v = 0; R.c = 0; R.x = (((t & 0xffffu) + 0x4f2u) >> 16) & 1u;
    NAT_HAND_PATH(lng);
    return 1;
}
#ifdef NAT_HAND_DIFF
/* random angle and speed bytes (22, 20 against 25, 24), positions, velocities, the fields 57 58 60, d1 */
static void nat_hf_014356(void) {
    uint32_t a0 = g_a0, r = nat_hand_rnd();
    if (NAT_RAMQ(a0) && NAT_RAMQ(a0 + 63u)) {
        if (r & 1u) nat_hand_rw(a0 + 24u);
        if (r & 2u) NHB8_W(a0 + 22u, r >> 8);
        if (r & 4u) NHB8_W(a0 + 20u, (r >> 16) & 0x7fu);   /* (the word at 20 kept >= 32 in most: its high byte) */
        nat_hand_rw(a0 + 4u); nat_hand_rw(a0 + 8u); nat_hand_rw(a0 + 58u); nat_hand_rw(a0 + 60u); nat_hand_rw(a0 + 56u);
    }
    g_d1 = nat_hand_rnd(); R.d[7] = nat_hand_rnd();
}
#endif
NAT_HAND_FN(014356) { NAT_HAND_RUN(014356); }
#endif

#ifdef NAT_HAND_K_0045DA   /* (the generator's: the function resident, nf_0045DA_g its generated code) */
/* 0x45da (the collision test: each object of the list at a1, d6.w + 1 of 64 bytes, against each of the list at a2,
 * d7.w + 1): the pairs in use (word 0 not 0; byte 3's bits 7 and 0 clear at a1, bit 7 at a3) whose boxes overlap
 * (|4 + 48 (a1) - 4 - 48 (a3)| < 52 + 52, the same for 8 + 50 against 54) get byte 3's bit 0 set, the words 26 as
 * 26 - 28 of the other (0 where byte 26 is negative), and, where byte 3's bit 3 is set, the other's position
 * (4 + 48, 8 + 50) at 36 / 38.
 *   45da tst.w (a1); beq 46c8; move.b 3(a1),d0; andi.b #$81,d0; bne 46c8; move.w d7,d5; movea.l a2,a3
 *   45f0 tst.w (a3); beq 46c0; move.b 3(a3),d0; andi.b #$80,d0; bne 46c0
 *        move.w 4(a1),d0; add.w 48(a1),d0; sub.w 4(a3),d0; sub.w 48(a3),d0; bpl 4618; neg.w d0
 *   4618 sub.w 52(a1),d0; sub.w 52(a3),d0; bpl 46c0 (the same for 8, 50, 54 at 4624-4642)
 *   4646 bset #0,3(a1); bset #0,3(a3); move.w 26(a1),d0; sub.w 28(a3),d0; move.w d0,d1; move.w 26(a3),d0;
 *        sub.w 28(a1),d0; tst.b 26(a1); bpl 466c; moveq #0,d1; (466c:) tst.b 26(a3); bpl 4674; moveq #0,d0
 *   4674 move.w d1,26(a1); move.w d0,26(a3); btst #3,3(a1); beq 469e; move.w 4(a3),d0; move.w 8(a3),d1;
 *        add.w 48(a3),d0; add.w 50(a3),d1; move.w d0,36(a1); move.w d1,38(a1)
 *   469e btst #3,3(a3); beq 46c0; (the same from a1 to a3)
 *   46c0 lea 64(a3),a3; dbf d5,45f0; (46c8:) lea 64(a1),a1; dbf d6,45da; rts
 * Cycles, check points (45da 88, 45f0 140, 4620 100, 4642 92, 4660 84, 467c 100, 469e 160: the generated function's
 * with native68k.py NATIVE_MAXSPAN=160; at each one in the pair's test both objects checked again) and flags as the
 * generated function (its live sets: the TSTs
 * and ANDIs N Z V C, the SUBs at 460e / 4630 N, at 461c / 463e all five, at 4660 X, the TST.Bs N, the moves to 26(a3)
 * and 38(a1) N V C, to 38(a3) N Z V C, the ADDs at 4692 / 46b4 X, the BTSTs Z). Each object in the work RAM (even,
 * its 64 bytes), else the exact run from that check point; every access in the generated code's order. */
NH_DEF(0045DA, ".text.nf_0045DA") {
    NAT_ENTER(NAT_HAND_K_0045DA);
    static const uint32_t cps_[7] NAT_TAB = {0x45dau, 0x45f0u, 0x4620u, 0x4642u, 0x4660u, 0x467cu, 0x469eu};
    static const uint16_t spans_[7] NAT_TAB = {88, 140, 100, 92, 84, 100, 160};
    static const void *const labs_[7] NAT_TAB = {&&H_45DA, &&H_45F0, &&H_4620, &&H_4642, &&H_4660, &&H_467C, &&H_469E};
    uint32_t a1, a2, a3, d0, d1, d5, d6, d7, n_, z_, v_, c_, x_, xpc_, w, t;
#define NH_LOAD { a1 = R.a[1]; a2 = R.a[2]; a3 = R.a[3]; d0 = g_d0; d1 = g_d1; d5 = R.d[5]; d6 = R.d[6]; d7 = R.d[7]; \
                  n_ = R.n; z_ = R.z; v_ = R.v; c_ = R.c; x_ = R.x; }
#define NH_SPILL { R.a[1] = a1; R.a[3] = a3; g_d0 = d0; g_d1 = d1; R.d[5] = d5; R.d[6] = d6; \
                   R.n = n_; R.z = z_; R.v = v_; R.c = c_; R.x = x_; }
#define NH_OBJ(a) (!((a) & 1u) && NAT_RAMQ(a) && NAT_RAMQ((a) + 63u))
/* a check point inside the pair's test: an exact run can come back to any of them (labs_), so both objects again */
#define NH_CP(pc, sp) do { if (__builtin_expect(g_left <= (sp) || !NH_OBJ(a1) || !NH_OBJ(a3), 0)) NH_X(pc); } while (0)
/* one inside a block (native68k.py NATIVE_MAXSPAN): g_left is the block's cycles still to come (d) short of the time
 * there, given back for its exact run and taken again at its label */
#define NH_CPIN(pc, sp, d, lab) do { if (__builtin_expect(g_left <= (sp) - (d), 0)) { g_left += (d); NH_X(pc); } \
    if (0) { lab: if (__builtin_expect(!NH_OBJ(a1) || !NH_OBJ(a3), 0)) NH_X(pc); g_left -= (d); } } while (0)
    NH_LOAD
H_45DA:
    if (__builtin_expect(g_left <= 88 || !NH_OBJ(a1), 0)) NH_X(0x45dau);
    g_left -= 8;
    nfl_logic(NHW16(a1), 0xffffu, 0x8000u, 15);
    if (z_) { g_left -= 10; goto H_46C8; }
    g_left -= 12 + 20;
    w = NHB8(a1 + 3u) & 0x81u; d0 = (d0 & 0xffffff00u) | w; nfl_logic(w, 0xffu, 0x80u, 15);
    if (!z_) { g_left -= 10; goto H_46C8; }
    g_left -= 12 + 8;
    NHWORD(d5, d7); a3 = a2;
H_45F0:
    NH_CP(0x45f0u, 140);
    g_left -= 8;
    nfl_logic(NHW16(a3), 0xffffu, 0x8000u, 15);
    if (z_) { g_left -= 10; goto H_46C0; }
    g_left -= 12 + 20;
    w = NHB8(a3 + 3u) & 0x80u; d0 = (d0 & 0xffffff00u) | w; nfl_logic(w, 0xffu, 0x80u, 15);
    if (!z_) { g_left -= 10; goto H_46C0; }
    g_left -= 12 + 48;
    t = NHW16(a1 + 4u) + NHW16(a1 + 48u) - NHW16(a3 + 4u);
    w = nfl_sub(t, NHW16(a3 + 48u), 0xffffu, 0x8000u, 8);
    if (!n_) g_left -= 10; else { g_left -= 12 + 4; w = (0u - w) & 0xffffu; NAT_HAND_PATH(0); }
    g_left -= 24;
    w = nfl_sub(w - NHW16(a1 + 52u), NHW16(a3 + 52u), 0xffffu, 0x8000u, 31); NHWORD(d0, w);
H_4620:
    NH_CP(0x4620u, 100);
    if (!n_) { g_left -= 10; goto H_46C0; }
    g_left -= 12 + 48;
    t = NHW16(a1 + 8u) + NHW16(a1 + 50u) - NHW16(a3 + 8u);
    w = nfl_sub(t, NHW16(a3 + 50u), 0xffffu, 0x8000u, 8);
    if (!n_) g_left -= 10; else { g_left -= 12 + 4; w = (0u - w) & 0xffffu; NAT_HAND_PATH(1); }
    g_left -= 24;
    w = nfl_sub(w - NHW16(a1 + 54u), NHW16(a3 + 54u), 0xffffu, 0x8000u, 31); NHWORD(d0, w);
H_4642:
    NH_CP(0x4642u, 92);
    if (!n_) { g_left -= 10; goto H_46C0; }
    g_left -= 12 + 104;
    NHB8_W(a1 + 3u, NHB8(a1 + 3u) | 1u);
    NHB8_W(a3 + 3u, NHB8(a3 + 3u) | 1u);
    NHWORD(d1, NHW16(a1 + 26u) - NHW16(a3 + 28u));
    NHWORD(d0, NHW16(a3 + 26u));   /* (move.w 26(a3),d0; its flags: none live at 4660's SUB) */
    NH_CPIN(0x4660u, 84, 24, H_4660);
    w = nfl_sub(d0 & 0xffffu, NHW16(a1 + 28u), 0xffffu, 0x8000u, 16); NHWORD(d0, w);
    n_ = NHB8(a1 + 26u) >> 7;
    if (!n_) g_left -= 10; else { g_left -= 8 + 4; d1 = 0; NAT_HAND_PATH(2); }
    g_left -= 12;
    n_ = NHB8(a3 + 26u) >> 7;
    if (!n_) g_left -= 10; else { g_left -= 8 + 4; d0 = 0; NAT_HAND_PATH(3); }
    g_left -= 40;
    NHW16_W(a1 + 26u, d1);
    w = nfl_logic(d0, 0xffffu, 0x8000u, 11); NHW16_W(a3 + 26u, w);
    NH_CPIN(0x467cu, 100, 16, H_467C);
    z_ = !(NHB8(a1 + 3u) & 8u);
    if (z_) g_left -= 10;
    else {
        g_left -= 12 + 72;
        w = NHW16(a3 + 4u); t = NHW16(a3 + 8u);
        w = (w + NHW16(a3 + 48u)) & 0xffffu; t = nfl_add(t, NHW16(a3 + 50u), 0xffffu, 0x8000u, 16);
        NHWORD(d0, w); NHWORD(d1, t);
        NHW16_W(a1 + 36u, w); nfl_logic(t, 0xffffu, 0x8000u, 11); NHW16_W(a1 + 38u, t);
        NAT_HAND_PATH(4);
    }
H_469E:
    NH_CP(0x469eu, 160);
    g_left -= 16;
    z_ = !(NHB8(a3 + 3u) & 8u);
    if (z_) { g_left -= 10; goto H_46C0; }
    g_left -= 12 + 72;
    w = NHW16(a1 + 4u); t = NHW16(a1 + 8u);
    w = (w + NHW16(a1 + 48u)) & 0xffffu; t = nfl_add(t, NHW16(a1 + 50u), 0xffffu, 0x8000u, 16);
    NHWORD(d0, w); NHWORD(d1, t);
    NHW16_W(a3 + 36u, w); nfl_logic(t, 0xffffu, 0x8000u, 15); NHW16_W(a3 + 38u, t);
    NAT_HAND_PATH(5);
H_46C0:
    g_left -= 8; a3 += 64u;
    w = (d5 - 1u) & 0xffffu; NHWORD(d5, w);
    if (w != 0xffffu) { g_left -= 10; goto H_45F0; }
    g_left -= 14;
H_46C8:
    g_left -= 8; a1 += 64u;
    w = (d6 - 1u) & 0xffffu; NHWORD(d6, w);
    if (w != 0xffffu) { g_left -= 10; goto H_45DA; }
    g_left -= 14;
    if (__builtin_expect(!NH_A7OK(g_a7), 0)) NH_X(0x46d0u);
    g_left -= 16;
    nat_ret = NHL32(g_a7) & 0xffffffu; g_a7 += 4u;
    NH_SPILL
    NH_OK;
    NH_XRUN(7, NAT_HAND_K_0045DA)
#undef NH_CP
#undef NH_CPIN
#undef NH_OBJ
#undef NH_LOAD
#undef NH_SPILL
}
#ifdef NAT_HAND_DIFF
/* random words in the objects of both lists (the flags word 2-3, the positions, sizes and the words 26 / 28) */
static void nat_hf_0045DA(void) {
    static const uint8_t off[] = {0, 2, 4, 8, 26, 28, 48, 50, 52, 54};
    const uint32_t b[2] = {R.a[1], R.a[2]}, n[2] = {(R.d[6] & 0xffffu) + 1u, (R.d[7] & 0xffffu) + 1u};
    for (int l = 0; l < 2; l++)
        for (uint32_t k = 0; k < n[l] && k < 64u; k++)
            for (unsigned i = 0; i < sizeof off; i++) {
                const uint32_t a = b[l] + 64u * k + off[i];
                if (!(a & 1u) && NAT_RAMQ(a) && NAT_RAMQ(a + 1u) && (nat_hand_rnd() & 3u)) nat_hand_rw(a);
            }
}
#endif
NAT_HAND_FN_NI(0045DA);
#endif

#if defined(NAT_HAND_K_0114E6) || defined(NAT_HAND_K_011584)
#ifdef NAT_HAND_DIFF
/* NH_GRUN(x): NAT_HAND_RUN with nh_ok_x, the hand's guard, evaluated on the call's state: a call it takes where the
 * generated function's run made an exact run (nat_hand.h: not compared) stops the run, as the margin's proof says
 * none can; the calls that only the cycles left send to the generated function are counted (nh_gm) */
static uint64_t nh_gm[2][2];
static void nh_gm_report(void) {
    fprintf(stderr, "NH_GRUN 0114E6: %llu calls, %llu to the generated function by the cycles left alone; 011584: %llu, %llu\n",
        (unsigned long long)nh_gm[0][0], (unsigned long long)nh_gm[0][1], (unsigned long long)nh_gm[1][0], (unsigned long long)nh_gm[1][1]);
}
static uint64_t nh_ex_of(uint32_t pc) {
    for (int i = 0; i < nat_hand_n; i++) if (nat_hand_pc[i] == pc) return nat_hand_ex[i];
    return 0;
}
#define NH_GRUN(x, j) do { const int on_ = nat_hand_on, ok_ = nh_ok_##x(g_left), okm_ = nh_ok_##x(0x7fffffff); \
    const uint64_t ex_ = nh_ex_of(0x##x##u); \
    if (!on_) { if (!nh_gm[0][0] && !nh_gm[1][0]) atexit(nh_gm_report); nh_gm[j][0]++; nh_gm[j][1] += okm_ && !ok_; } \
    NAT_HAND_RUN(x); \
    if (!on_ && ok_ && nh_ex_of(0x##x##u) != ex_) { \
        fprintf(stderr, "NH_GRUN %06X: an exact run in the generated function where the hand's guard takes the call\n", 0x##x##u); exit(3); } \
    } while (0)
#else
#define NH_GRUN(x, j) NAT_HAND_RUN(x)
#endif
#endif

#ifdef NAT_HAND_K_0114E6   /* (the generator's: the function resident, nf_0114E6_g its generated code) */
/* 0x114e6 (an object's handler, a0 the object: its state 2(a0) through a table of BRAs; state 4 by 0x114f4: the
 * collision tests, then the rest from 0x11584, its RTS's return address):
 *   114e6 moveq #0,d0; move.b 2(a0),d0; jmp 114f0(pc,d0.w)      114f4 bra 11556
 *   11556 cmpi.b #2,57(a0); bne 1156a; btst #0,3(a0); bne 1161c
 *   1156a move.l #$11584,-(a7); tst.b 57(a0); beq 1157e; jmp 46d2      1157e jmp 4752
 *   4752 bsr 46d2; bne 478a; (a1 105a94, 1054d4, 105514: movea.l #a,a1; bsr 4796; bne 4790); ori #4,sr; rts
 *   478a bset #0,3(a0)     4790 andi #$fffb,sr; rts
 *   46d2 bsr 46ec; beq 474c; movea.l $101a0c,a6; bset #0,3(a6); andi #$fffb,sr; rts      474c ori #4,sr; rts
 *   46ec tst.b $101a12; beq 46fc; ori #4,sr; rts
 *   46fc movea.l $101a0c,a1; move.w 4(a0),d0; add.w 48(a0),d0; sub.w 4(a1),d0; sub.w 48(a1),d0; bpl 4718; neg.w d0
 *   4718 sub.w 52(a0),d0; sub.w 52(a1),d0; bpl 474c; (the same for 8, 50, 54 at 4724-4742); andi #$fffb,sr; rts
 *   4796 tst.w (a1); beq 480e; (the box test of 46fc against a1, bpl 480e); bset #0,3(a0); bset #0,3(a1)
 *   47ee move.w 26(a0),d0; sub.w 28(a1),d0; move.w d0,d1; move.w 26(a1),d0; sub.w 28(a0),d0; move.w d1,26(a0)
 *   4804 move.w d0,26(a1); andi #$fffb,sr; rts       480e ori #4,sr; rts
 * The hand path: the cycles left past every check point's span of the eight generated functions on the longest
 * path (1907: 4788's 16 at 1891 cycles in), so no exact run there; the four tests (the player by 0x46ec, the three
 * objects by 0x4796) one loop and its box test one, cycles summed as the generated blocks count them. RAM, the
 * stack's three longs (the return addresses: 0x11584, then 0x4756 or 0x46d6, then 0x46d6 or 0x4764 / 0x4772 /
 * 0x4780), registers and flags (their last setters: the SUBs at 471c / 473e / 47b8 / 47da, X also 47fc's, the TSTs,
 * the MOVE to 26(a1)) as the generated functions at the end, the RTS of 0x11584 (nat_ret); R as the last ORI / ANDI
 * to SR leaves it (nat_set_sr_g: NAT_G_OUT, nat_at's il and PC). The object (64 bytes), the player (56) where 0x46ec
 * tests it, the stack and the long 0x101a0c / byte 0x101a12 apart in the work RAM; 0x1161c (state 4 with 57(a0)
 * 2 and its bit 0 set) and the rest the generated function. */
#define NH_W(p, o) ((uint32_t)NRAM_BE16(*(const nat_u16h *)((p) + (o))))
static inline __attribute__((always_inline)) int nh_ok_0114E6(int32_t left) {
    const uint32_t a0 = g_a0, a7 = g_a7;
    /* the object and the player below 0x108000 - 64 past 0x101a14, the stack's longs above 0x108000 (none of them
     * meets another or 0x101a0c-0x101a13, the three objects' 0x1054d4-0x105acc included) */
    if (left <= 1907 || (a0 & 1u) || a0 - 0x101a14u > 0x108000u - 64u - 0x101a14u || (a7 & 1u) ||
        a7 - 0x10800cu >= 0x10fffeu - 0x10800cu || NHB8(a0 + 2u) != 4u) return 0;
    const uint32_t b57 = NHB8(a0 + 57u), pl = NHL32(0x101a0cu);
    return !((b57 == 2u && (NHB8(a0 + 3u) & 1u)) ||
             (!NHB8(0x101a12u) && ((pl & 1u) || pl - 0x101a14u > 0x108000u - 56u - 0x101a14u)));
}
NAT_HAND_AI int nat_h_0114E6(void) {
    if (__builtin_expect(!nh_ok_0114E6(g_left), 0)) return 0;
    const uint32_t a0 = g_a0, a7 = g_a7;
    const uint32_t b57 = NHB8(a0 + 57u), f12 = NHB8(0x101a12u), pl = NHL32(0x101a0cu);
    NAT_ENTER(NAT_HAND_K_0114E6);
    uint8_t *const p0 = NAT_P8(a0);
    uint32_t d0 = 4u, a1 = R.a[1], a6 = R.a[6], n_ = 0, z_, v_ = 0, c_ = 0, x_ = R.x, w, b = pl, srpc;
    int32_t cy = 30 + 10 + 16 + (b57 == 2u ? 12 + 16 + 12 : 10) + 32;
    int hit;
    NHL32_W(a7 - 4u, 0x11584u);
    if (b57) { cy += 12 + 12 + 18; NHL32_W(a7 - 8u, 0x46d6u); }
    else { cy += 10 + 12 + 18 + 18; NHL32_W(a7 - 8u, 0x4756u); NHL32_W(a7 - 12u, 0x46d6u); }
    for (uint32_t i = 0;; i++) {
        /* 46ec (i 0) or 4796 (i 1-3): the test's start */
        hit = 0;
        if (!i) {
            cy += 16;
            if (f12) { n_ = f12 >> 7; v_ = 0; c_ = 0; cy += 12; goto miss; }
            cy += 10 + 20; a1 = b = pl;
        } else {
            static const uint32_t fx[3] = {0x105a94u, 0x1054d4u, 0x105514u};
            a1 = b = fx[i - 1]; cy += 12;
            if (!NHW16(b)) { n_ = 0; v_ = 0; c_ = 0; cy += 10; goto miss; }
            cy += 12;
        }
        {
            const uint8_t *const pb = NAT_P8(b);
            for (uint32_t k = 0;; k++) {
                w = nfl_sub((NH_W(p0, 4u + 4u * k) + NH_W(p0, 48u + 2u * k) - NH_W(pb, 4u + 4u * k)) & 0xffffu,
                            NH_W(pb, 48u + 2u * k), 0xffffu, 0x8000u, 8);
                if (n_) { cy += 16; w = (0u - w) & 0xffffu; } else cy += 10;
                d0 = nfl_sub((w - NH_W(p0, 52u + 2u * k)) & 0xffffu, NH_W(pb, 52u + 2u * k), 0xffffu, 0x8000u, 31);
                cy += 48 + 24;
                if (!n_) { cy += 10; goto miss; }
                cy += 12;
                if (k) break;
            }
        }
        hit = 1;
        if (__builtin_expect(i != 0, 0)) {
            /* 47e2 */
            NAT_HAND_PATH(1);
            cy += 136 - 20;
            p0[3] |= 1u; NHB8_W(b + 3u, NHB8(b + 3u) | 1u);
            w = (NHW16(a0 + 26u) - NHW16(b + 28u)) & 0xffffu; NHWORD(g_d1, w);
            d0 = nfl_sub(NHW16(b + 26u), NHW16(a0 + 28u), 0xffffu, 0x8000u, 16);
            NHW16_W(a0 + 26u, w); nfl_logic(d0, 0xffffu, 0x8000u, 15); NHW16_W(b + 26u, d0);
        }
    miss:
        cy += 20 + 16;          /* the ORI / ANDI to SR, the RTS */
        if (!i) {
            /* 46d6 */
            if (!hit) cy += 10 + 20 + 16;
            else { NAT_HAND_PATH(2); cy += 12 + 60 + 16; a6 = pl; NHB8_W(pl + 3u, NHB8(pl + 3u) | 1u); }
            if (b57) { srpc = hit ? 0x46e6u : 0x474cu; break; }
            /* 4756 */
            if (hit) { NAT_HAND_PATH(3); cy += 10 + 20 + 20 + 16; p0[3] |= 1u; srpc = 0x4790u; break; }
        } else {
            /* 4764 / 4772 / 4780 */
            if (hit) { cy += 10 + 20 + 16; srpc = 0x4790u; break; }
            if (i == 3u) { cy += 12 + 20 + 16; srpc = 0x4784u; break; }
        }
        cy += 12 + 30; NHL32_W(a7 - 8u, 0x4764u + 14u * i);
    }
    z_ = !hit;
    g_left -= cy;
    R.ileft = g_left + 16 + 20; R.ipc = srpc;
    R.d[0] = d0; R.d[1] = g_d1; R.a[0] = a0; R.a[5] = g_a5; R.a[7] = a7 - 4u; R.left = g_left + 16;
    g_d0 = d0; R.a[1] = a1; R.a[6] = a6; R.n = n_; R.z = z_; R.v = v_; R.c = c_; R.x = x_;
    nat_ret = 0x11584u;
    return 1;
}
#undef NH_W
#ifdef NAT_HAND_DIFF
/* random words of the object, the player and the three objects of 0x4752 (flags 2-3, positions, sizes, 26 / 28),
 * its byte 57 and the byte 0x101a12 */
static void nat_hf_0114E6(void) {
    static const uint8_t off[] = {0, 2, 4, 8, 26, 28, 48, 50, 52, 54};
    const uint32_t a0 = g_a0, b[5] = {a0, NHL32(0x101a0cu), 0x105a94u, 0x1054d4u, 0x105514u};
    if ((a0 & 1u) || !NH_RAMN(a0, 64u)) return;
    for (int l = 0; l < 5; l++)
        for (unsigned i = 0; i < sizeof off; i++) {
            const uint32_t a = b[l] + off[i];
            if (!(a & 1u) && NAT_RAMQ(a) && NAT_RAMQ(a + 1u) && (nat_hand_rnd() & 3u)) {
                if (l == 0 && i == 1) NHB8_W(a + 1u, nat_hand_rnd());   /* (byte 3: byte 2 is the state, its table's index) */
                else nat_hand_rw(a);
            }
        }
    { const uint32_t r = nat_hand_rnd(); NHB8_W(a0 + 57u, r & 4u ? (r >> 8) & 3u : r >> 16); }
    if (nat_hand_rnd() & 1u) NHB8_W(0x101a12u, nat_hand_rnd() & 1u ? 0u : nat_hand_rnd());
}
#endif
NAT_HAND_FN(0114E6) { NH_GRUN(0114E6, 0); }
#endif

#ifdef NAT_HAND_K_011584   /* (the generator's: the function resident, nf_011584_g its generated code) */
/* 0x11584 (0x114e6's object, state 4, after its collision tests: their result in Z; a0 the object): its move, the
 * scroll's, the background test of 0x53b2, the screen's limits and its animation (0x11640):
 *   11584 bne 1161c; jsr bc76; btst #0,62(a0); beq 1159e; jsr 4932
 *   1159e btst #0,$101009; bne 115b4; jsr 53b2; bne 1161c
 *   115b4 cmpi.w #$148,8(a0); bcc 136cc; cmpi.w #$e8,4(a0); bcc 136cc; bra 11640
 *   bc76 move.l 12(a0),d0; move.l 16(a0),d1; add.l d0,4(a0); add.l d1,8(a0); rts
 *   4932 move.w $101412,d0; move.w $101414,d1; add.w d0,4(a0); add.w d1,8(a0); rts
 *   11640 moveq #0,d0; move.b 56(a0),d0; lsl.w #4,d0; addi.l #$1168a,d0; movea.l d0,a1; addq.b #1,58(a0)
 *   11654 move.b 2(a1),d1; and.b d1,58(a0); seq d0; sub.b d0,59(a0); move.b 3(a1),d1; and.b d1,59(a0)
 *   1166a moveq #0,d7; move.b 59(a0),d7; add.w 4(a1),d7; add.w 60(a0),d7; move.w d7,32(a0)
 *   1167c move.b 0(a1),31(a0); move.b 1(a1),34(a0); rts
 * The hand path: Z set at the entry and the cycles left past every check point's span on the longest path (1600, at
 * least the 1566 of 0x136cc's 0xbbbe after 0x1161c past 0x53b2: 0x53b2, 0x540a twice, 0x53fe and 0x5468 have no
 * loop, 792 cycles at most in all of their blocks, 1038 with their largest span), so no exact run there or in the
 * calls; 0x53b2 called as the generated code calls it, 0x1161c and 0x136cc as its tail calls; cycles summed as the
 * generated blocks count them, the reads of the table at 0x1168a as theirs (nat_r*_rom at their il). RAM, registers
 * and flags as the generated functions (BC76's ADD.L and 4932's ADD.W all five, the BTSTs Z, the CMPIs N Z V C, at
 * the end the last MOVE.B's N Z V C, 11674's X). The object below 0x108000 - 64 past 0x101a14 (none of 0x101009,
 * 0x101412-0x101415), the stack above 0x108000, else the generated function. */
static inline __attribute__((always_inline)) int nh_ok_011584(int32_t left) {
    const uint32_t a0 = g_a0, a7 = g_a7;
    return left > 1600 && R.z && !(a0 & 1u) && a0 - 0x101a14u <= 0x108000u - 64u - 0x101a14u && !(a7 & 1u) &&
           a7 - 0x108004u < 0x10fffeu - 0x108004u;
}
NAT_HAND_AI int nat_h_011584(void) {
    if (__builtin_expect(!nh_ok_011584(g_left), 0)) return 0;
    NAT_ENTER(NAT_HAND_K_011584);
    const uint32_t a0 = g_a0, a7 = g_a7;
    uint8_t *const p0 = NAT_P8(a0);
    uint32_t n_ = R.n, z_, v_ = R.v, c_ = R.c, x_ = R.x, t, d0, d1, a1, d7;
#define NH_SPILL { g_d0 = d0; g_d1 = d1; R.n = n_; R.z = z_; R.v = v_; R.c = c_; R.x = x_; }
    int32_t cy = 12 + 20 + 96 + 16;
    NHL32_W(a7 - 4u, 0x1158eu);
    d0 = NHL32(a0 + 12u); d1 = NHL32(a0 + 16u);
    NHL32_W(a0 + 4u, NHL32(a0 + 4u) + d0);
    NHL32_W(a0 + 8u, nfl_add(NHL32(a0 + 8u), d1, 0xffffffffu, 0x80000000u, 31));
    z_ = !(p0[62] & 1u);
    if (!z_) {
        cy += 12 + 20 + 80;
        NHL32_W(a7 - 4u, 0x1159eu);
        NHWORD(d0, NHW16(0x101412u)); NHWORD(d1, NHW16(0x101414u));
        NHW16_W(a0 + 4u, NHW16(a0 + 4u) + d0);
        NHW16_W(a0 + 8u, nfl_add(NHW16(a0 + 8u), d1, 0xffffu, 0x8000u, 31));
    } else cy += 10;
    cy += 20;
    z_ = !(NHB8(0x101009u) & 1u);
    if (z_) {
        /* 115aa jsr 53b2 */
        NAT_HAND_PATH(0);
        g_left -= cy + 12 + 20; cy = 0;
        NHL32_W(a7 - 4u, 0x115b0u); g_a7 = a7 - 4u;
        NH_SPILL
        { const uint32_t sp_ = g_a7; nf_0053B2(); NAT_BACK(NAT_HAND_K_011584);
          if (nat_ret != 0x115b0u && g_a7 <= sp_) nat_continue(0x115b0u, sp_);
          if (__builtin_expect(nat_ret != 0x115b0u, 0)) { nat_cold(); return 1; } }
        if (__builtin_expect(g_a7 != a7, 0)) { nat_cold(); (void)nat_exact(0x115b0u, 0, 0, 0); return 1; }
        d0 = g_d0; d1 = g_d1; n_ = R.n; z_ = R.z; v_ = R.v; c_ = R.c; x_ = R.x;
        if (!z_) { NAT_HAND_PATH(1); g_left -= 10; nf_01161C(); return 1; }
        cy += 12;
    } else cy += 10;
    cy += 16;
    nfl_cmp(NHW16(a0 + 8u), 0x148u, 0xffffu, 0x8000u, 15);
    if (!c_) { NAT_HAND_PATH(2); g_left -= cy + 10; NH_SPILL nf_0136CC(); return 1; }
    cy += 12 + 16;
    nfl_cmp(NHW16(a0 + 4u), 0xe8u, 0xffffu, 0x8000u, 15);
    if (!c_) { NAT_HAND_PATH(2); g_left -= cy + 10; NH_SPILL nf_0136CC(); return 1; }
    g_left -= cy + 12 + 10 + 250;
    /* 11640 */
    a1 = 0x1168au + 16u * p0[56];
    p0[58] = (uint8_t)(p0[58] + 1u);
    t = nat_r8_rom(NAT_LP, a1 + 2u, g_left + 184, 0x11654u, 0x505u); d1 = (d1 & ~0xffu) | t;
    t &= p0[58]; p0[58] = (uint8_t)t;
    d0 = a1 & ~0xffu;
    if (!t) { g_left -= 2; d0 |= 0xffu; }
    p0[59] = (uint8_t)(p0[59] - (d0 & 0xffu));
    t = nat_r8_rom(NAT_LP, a1 + 3u, g_left + 136, 0x11662u, 0x505u); d1 = (d1 & ~0xffu) | t;
    p0[59] &= (uint8_t)t;
    d7 = (p0[59] + nat_r16_rom(NAT_LP, a1 + 4u, g_left + 92, 0x11670u, 0x505u)) & 0xffffu;
    d7 = nfl_add(d7, NHW16(a0 + 60u), 0xffffu, 0x8000u, 16);
    NHW16_W(a0 + 32u, d7);
    p0[31] = (uint8_t)nat_r8_rom(NAT_LP, a1, g_left + 56, 0x1167cu, 0x505u);
    t = nat_r8_rom(NAT_LP, a1 + 1u, g_left + 36, 0x11682u, 0x505u); nfl_logic(t, 0xffu, 0x80u, 15); p0[34] = (uint8_t)t;
    nat_ret = NHL32(a7) & 0xffffffu; g_a7 = a7 + 4u;
    R.a[1] = a1; R.d[7] = d7;
    NH_SPILL
#undef NH_SPILL
    return 1;
}
#ifdef NAT_HAND_DIFF
/* random words of the object (its positions and speeds, 56-62) and of the scroll (0x101412 / 0x101414), the bits
 * 0x101009 and 62(a0) */
static void nat_hf_011584(void) {
    const uint32_t a0 = g_a0;
    if ((a0 & 1u) || !NH_RAMN(a0, 64u)) return;
    for (uint32_t o = 4u; o < 20u; o += 2u) if (nat_hand_rnd() & 1u) nat_hand_rw(a0 + o);
    for (uint32_t o = 56u; o < 64u; o += 2u) if (nat_hand_rnd() & 1u) nat_hand_rw(a0 + o);
    if (nat_hand_rnd() & 1u) nat_hand_rw(0x101412u);
    if (nat_hand_rnd() & 1u) nat_hand_rw(0x101414u);
    if (nat_hand_rnd() & 1u) NHB8_W(0x101009u, NHB8(0x101009u) ^ 1u);
}
#endif
NAT_HAND_FN(011584) { NH_GRUN(011584, 1); }
#endif


#ifdef NAT_HAND_K_00C1EC   /* (the generator's: the function resident, nf_00C1EC_g its generated code) */
/* 0xc1ec (0xc174's call, a0 an object of its list): the jump through the table at 0xc1fc by the low nibble of the
 * object's first byte; at 0xc63c (the table's entry 0), the jump through the table at 0xc650 by the low byte of its
 * first word (the object's handler):
 *   c1ec move.b (a0),d0; andi.w #$f,d0; add.w d0,d0; add.w d0,d0; movea.l ($c1fc,pc,d0.w),a6; jmp (a6)
 *   c63c move.w (a0),d0; andi.w #$ff,d0; add.w d0,d0; add.w d0,d0; lea ($c650,pc),a1; movea.l (0,a1,d0.w),a1; jmp (a1)
 * 50 and 58 cycles, one check point each (its entry); d0's word the index times 4 (its high word kept), the flags
 * the last ADD's (as the generated code: all five), a6 (and a1) the long read; then the function at it (nat_find, as
 * the generated jump's nat_call_pc: its switch's cases are the same functions). The longs are in the P ROM's fixed
 * first MB: each index's kept after its first read (with NAT_HAND_DIFF read at each call, at the generated il). The
 * object not in the work RAM (or odd, at 0xc63c), an index past the kept ones, a long that is not a function's entry (or an overlay's, nat_find
 * 0) or cycles left that do not cover both check points: the generated function, before any change.
 * Checked: NAT_HAND_DIFF + FUZZ (NAT_HAND_ONLY=00C1EC) on s3, s5, s7: 1764127, 3003660, 4962221 calls equal, 0 to the
 * generated function; the indices whose long has no function (0-7, 34-38, 40-47, 67-79 of 0xc650: nat_entry_pc) go
 * to the generated function, as the original's nat_call_pc. The calls with an exact run inside (a handler's; not
 * compared, NH_GRUN does not apply, as 0xc174's) run by hand in the game: NH_G3_COUNT s3 1774806 by hand, 10679 with
 * an exact run; s5 3023186, 19526; s7 4992558, 30337; the 22 captures against MAME EQUAL BY FRAME. */
typedef struct { uint32_t t; nat_fn_t f; } nh_jt_t;
/* the kept entries of 0xc650's table: a capacity, not the table's length (an index past it, the generated function) */
#define NH_C63C_N 80
static void nh_jt_no(void) {}
static __attribute__((noinline)) void nh_jt_read(nh_jt_t *e, uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
    uint32_t t = nat_r32_rom(NAT_LP, a, il, ipc, acc), p = t & 0xffffffu;
    nat_fn_t f = (p & 1u) ? 0 : nat_find(p);
    e->t = t; e->f = f ? f : nh_jt_no;
}
#ifdef NAT_HAND_DIFF
#define NH_JT(tab, i, a, il, ipc, acc) ({ static nh_jt_t e_; nh_jt_read(&e_, (a), (il), (ipc), (acc)); &e_; })
#else
/* (one block, from a 16-byte line on and a multiple of 16 bytes: no line shared with other data) */
static struct { nh_jt_t c1ec[16], c63c[NH_C63C_N]; } nh_jt_c __attribute__((aligned(16)));
_Static_assert(sizeof nh_jt_c % 16 == 0, "nh_jt_c: whole lines");
#define nh_c1ec_jt nh_jt_c.c1ec
#define nh_c63c_jt nh_jt_c.c63c
#define NH_JT(tab, i, a, il, ipc, acc) ({ nh_jt_t *e_ = &(tab)[i]; \
    if (__builtin_expect(!e_->f, 0)) nh_jt_read(e_, (a), (il), (ipc), (acc)); e_; })
#endif
NAT_HAND_AI int nat_h_00C1EC(void) {
    const uint32_t a0 = g_a0; const int32_t g0 = g_left;
    if (__builtin_expect(g0 <= 50 || !NAT_RAMQ(a0), 0)) return 0;
    const uint32_t i1 = NHB8(a0) & 15u;
    g_left = g0 - 50;   /* (the reads' g_left as the generated code's; given back where the hand path is not taken) */
    const nh_jt_t *e1 = NH_JT(nh_c1ec_jt, i1, 0xc1fcu + 4u * i1, g0 - 24, 0xc1f6u, 0x0u);
    if (__builtin_expect(e1->f == nh_jt_no, 0)) { g_left = g0; return 0; }
    uint32_t d; nat_fn_t f;
    if ((e1->t & 0xffffffu) != 0xc63cu) { NAT_HAND_PATH(0); d = 4u * i1; f = e1->f; }
    else {
        const uint32_t i2 = NHW16(a0) & 0xffu;
        if (__builtin_expect(g0 <= 108 || (a0 & 1u) || i2 >= NH_C63C_N, 0)) { g_left = g0; return 0; }
        g_left = g0 - 108;
        const nh_jt_t *e2 = NH_JT(nh_c63c_jt, i2, 0xc650u + 4u * i2, g0 - 82, 0xc64au, 0xb0b0707u);
        if (__builtin_expect(e2->f == nh_jt_no, 0)) { g_left = g0; return 0; }
        NAT_HAND_PATH(1);
        R.a[1] = e2->t; d = 4u * i2; f = e2->f;
    }
    R.a[6] = e1->t;
    NHWORD(g_d0, d);
    R.n = 0; R.z = d == 0; R.v = 0; R.c = 0; R.x = 0;
    f();
    return 1;
}
#ifdef NAT_HAND_DIFF
/* random dead state: the flags (the ADDs set all five), d0's high word, a6 (written before the jump; a1 only at
 * 0xc63c, so not: the other handlers read it as it is) */
static void nat_hf_00C1EC(void) {
    uint32_t r = nat_hand_rnd();
    R.n = r & 1u; R.z = (r >> 1) & 1u; R.v = (r >> 2) & 1u; R.c = (r >> 3) & 1u; R.x = (r >> 4) & 1u;
    g_d0 = (g_d0 & 0xffffu) | (nat_hand_rnd() << 16); R.a[6] = nat_hand_rnd();
}
#endif
#if defined(NH_G3_COUNT) && !defined(NAT_HAND_DIFF) && !defined(N64)
static uint64_t nh_g3e[2];
NAT_HAND_FN(00C1EC) { uint64_t ex0 = nat_exact_runs; if (!nat_h_00C1EC()) { nf_00C1EC_g(); return; }
    nh_g3e[0]++; nh_g3e[1] += nat_exact_runs != ex0; }
#else
NAT_HAND_FN(00C1EC) { NAT_HAND_RUN(00C1EC); }
#endif
#endif

#ifdef NAT_HAND_K_00C174   /* (the generator's: the function resident, nf_00C174_g its generated code) */
/* 0xc174 (the object list's pass: from (0x101338), (0x10134c) objects of 64 bytes, counted in 0x101348; the ones
 * whose first word is not 0 counted in 0x101a16 and drawn (0xc2dc), those whose first byte is not 0xff run first
 * (0xc1ec, their handler) and drawn if their first word is still not 0; 0x101a14 counts them all; then the words
 * from (0x101340) cleared, (0x10134e) - (0x10134a) of them):
 *   c174 clr.w $101348; clr.w $10134a; movea.l $101338,a0
 *   c186 tst.w (a0); beq c1ac; cmpi.b #$ff,(a0); beq c1a2; bsr c1ec
 *   c19a tst.w (a0); beq c1a6
 *   c1a2 bsr c2dc
 *   c1a6 addq.w #1,$101a16
 *   c1ac addq.w #1,$101a14; lea 64(a0),a0; addq.w #1,$101348; move.w $10134c,d0
 *   c1c2 cmp.w $101348,d0; bne c186
 *   c1ca movea.l $101340,a1; move.w $10134e,d0; move.w $10134a,d1; moveq #0,d7
 *   c1de cmp.w d0,d1; bcc c1ea; addq.w #1,d1; move.w d7,(a1)+; bra c1de
 *   c1ea rts
 * Cycles, check points (c174 60, c186 82, c19a 42, c1a6 84, c1c2 80 from inside at c1c2 + 16, c1de 38) and the flags
 * the generated function keeps (its live sets: the flag helpers with the same L); the callees as theirs (NH_CALL).
 * The clearing loop's passes in one where the cycles left cover all its check points (38 a pass, 38 the last) and
 * its words are in the work RAM. The object (a0, even) and the stack in the work RAM at each check point, else the
 * exact run from it.
 * Checked: NAT_HAND_DIFF + FUZZ on s3, s5, s7 (every call that the generated run made without an exact run, by its
 * own check points or a handler's: 400919, 598416, 823208 equal, 0 to the generated function). NH_GRUN does not
 * apply: its count of exact runs takes the handlers' in too, and the guards are the generated check points
 * themselves, not a bound at the entry. The calls with an exact run inside (10-13 %), which DIFF does not compare,
 * run by hand in the game: their proof is the 22 captures against MAME, where NH_G3_COUNT (host) counted them: s3
 * 446360 calls, 45440 with an exact run, 10443 through NH_X; s5 678396, 79979, 18020; s7 941226, 118017, 24906;
 * all EQUAL BY FRAME. */
#if defined(NH_G3_COUNT) && !defined(NAT_HAND_DIFF) && !defined(N64)
/* (host, NATIVE_XCF=-DNH_G3_COUNT: the hand paths' calls in a capture's run, those with an exact run inside, the
 * hand's own or a callee's, and those of 0xc174 that left its hand code for nat_exact, NH_X) */
#include <stdio.h>
static uint64_t nh_g3n[1][3];
static void nh_g3_report(void) {
    fprintf(stderr, "NH_G3_COUNT 00C174: %llu calls, %llu with an exact run, %llu through NH_X; 00C1EC: %llu by hand, %llu with an exact run\n",
        (unsigned long long)nh_g3n[0][0], (unsigned long long)nh_g3n[0][1], (unsigned long long)nh_g3n[0][2],
        (unsigned long long)nh_g3e[0], (unsigned long long)nh_g3e[1]);
}
static void nh_g3_end(uint64_t *ex0) { if (nat_exact_runs != *ex0) nh_g3n[0][1]++; }
#define NH_G3_C174 static int r_; if (!r_) { r_ = 1; atexit(nh_g3_report); } nh_g3n[0][0]++; \
    uint64_t ex0_ __attribute__((cleanup(nh_g3_end))) = nat_exact_runs;
#undef NH_X
#define NH_X(pc) do { nh_g3n[0][2]++; xpc_ = (pc); goto NHX_; } while (0)
#else
#define NH_G3_C174
#endif
#ifdef NH_PIPE
static void nh_c174(void);
/* one object's drawing in 0xc174's loop (0xc2dc's call of 0xc392 and what it runs: nhp_c39c with nhp_c40e, the same
 * reads, writes and registers), as one straight piece: the object's fields through its own pointer (o: its 64 bytes,
 * a multiple of 4), the page of the P ROM looked up once per address, the bank register's write where the bank
 * changes (what it does without time: src/native/p1hw.c's NEO.bank_base) and one test for the three buffers.
 * 0 before anything is changed (but the bank): nhp_c39c and, after it, the functions as they are */
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define NHO_W(k) ((uint32_t)*(const uint16_t __attribute__((may_alias)) *)(o + (k)))
#define NHO_L_W(k, v) (*(nhp_u32a *)(o + (k)) = (v))
#define NHG_L(a) (*(const nhp_u32a *)NAT_P8(a))         /* (a: a multiple of 4) */
#define NHG_L_W(a, v) (*(nhp_u32a *)NAT_P8(a) = (v))
#define NHB_W_W(p, v) (*(uint16_t __attribute__((may_alias)) *)(p) = (uint16_t)(v))
#define NHB_L_W(p, v) (*(nhp_u32a *)(p) = (v))
#else
#define NHO_W(k) NHW16(a0 + (k))
#define NHO_L_W(k, v) NHL32_W(a0 + (k), v)
#define NHG_L(a) NHL32(a)
#define NHG_L_W(a, v) NHL32_W(a, v)
#define NHB_W_W(p, v) NHW16_W((uint32_t)((p) - NAT_P8(0u)), v)
#define NHB_L_W(p, v) NHL32_W((uint32_t)((p) - NAT_P8(0u)), v)
#endif
/* the P ROM's bytes at a in the page they are in, if it is in memory (*left: the bytes from there to the page's end) */
static inline __attribute__((always_inline)) const uint8_t *nhp_page(uint32_t a, uint32_t *left) {
    uint32_t off = a;
    if (a - 0x104u >= 0x100000u - 0x104u) { if (__builtin_expect(a - 0x200000u >= 0x100000u, 0)) return 0; off = NEO.bank_base + (a - 0x200000u); }
#ifdef P1_NHW
    const int s = nhw_page_slot[off >> 12];   /* (an offset below the 8 MB of its table: 3 banks at most) */
    *left = 4096u - (off & 4095u);
    if (__builtin_expect(s <= 0, 0)) return 0;
    return NEO.page_buf + ((uint32_t)(s - 1) << 12) + (off & 4095u);
#else
    *left = 4096u - (off & 4095u);
    return off + *left <= NEO.rom_size ? NEO.rom + off : 0;
#endif
}
static inline __attribute__((always_inline)) int nhp_draw(uint32_t a0, uint8_t *o, uint32_t f3, uint32_t sp) {
    const uint32_t b31 = o[31];
    const nhp_set_t *s = &nhp_set[b31]; const uint8_t *p; uint32_t left;
    if (__builtin_expect(b31 >= NHP_SETS || !s->got, 0)) return 0;
    if (s->base != NEO.bank_base) NEO.bank_base = s->base;
    if (__builtin_expect(!(p = nhp_page(s->list + (uint32_t)(int32_t)(int16_t)(NHO_W(32) << 2), &left)) || left < 4u, 0)) return 0;
    const uint32_t a1 = NHP_L(p);
    if (__builtin_expect((a1 & 1u) || !(p = nhp_page(a1, &left)) || left < 8u, 0)) return 0;
    const uint32_t hd = NHP_L(p), x = NHP_L(p + 4), m = hd >> 24, n4 = (hd >> 14) & 0x3fcu, len = 8u + (n4 & 0x1cu) * m;
    const uint32_t cnt = NHW16(0x10134au) + m;   /* (n4: the record's byte 1 times 4: 1 to 4, else not here) */
    const uint32_t a3 = NHG_L(0x10133cu), a5 = NHG_L(0x101340u), a6 = NHG_L(0x101344u), lo = sp - 20u - 16u * 255u;
    if (__builtin_expect(!m || n4 - 4u > 12u || left < len || NHW16(0x10134eu) < cnt ||
        (((a3 ^ 0x100000u) & 0xffff0003u) | (((a5 ^ 0x100000u) | (a6 ^ 0x100000u)) & 0xffff0001u) |
         (((lo - a3) | (lo - a5) | (lo - a6)) & 0x80000000u)), 0)) return 0;
    uint32_t d2 = NHO_W(4) + NHW16(0x108698u) + (uint32_t)(int32_t)(int8_t)(hd >> 8);
    uint32_t d3 = NHO_W(8) + NHW16(0x10869au) + (uint32_t)(int32_t)(int8_t)hd;
    uint32_t d5 = o[30];
    if (f3 & 0x40u) d2 -= NHW16(0x10137au);
    if (d5 && !(f3 & 2u)) d5 += 0xefu; else d5 = o[34] + NHW16(0x101350u);
    NHW16_W(0x10134au, cnt);
    const uint32_t n = n4 >> 2, tb = s->tb;
    d2 = (((0u - d2) << 7) & 0xffffu) | n; d3 = (d3 << 7) & 0xffffu; d5 = (d5 << 8) & 0xff00u;
    uint8_t *q3 = NAT_P8(a3), *q5 = NAT_P8(a5), *q6 = NAT_P8(a6), *const e6 = q6 + 2u * m;
    uint32_t l, w;
    p += 8;
    for (;;) {
        const uint8_t *const e = p + n4;
        do {
            l = NHP_L(p); p += 4;
            w = (l & 0xffffffu) + tb;
            w = w << 16 | ((w >> 12) & 0xf0u) | l >> 28 | d5;
            NHB_L_W(q3, w); q3 += 4;
        } while (p != e);
        q3 += 16u - n4;
        NHB_W_W(q5, d2); NHB_W_W(q6, d3);
        q5 += 2; q6 += 2;
        d2 |= 0x40u;
        if (q6 == e6) break;
    }
    const uint32_t e3 = a3 + 16u * m, e5 = a5 + 2u * m, d1 = (g_d1 & 0xffff0000u) | (n - 1u);
    NHG_L_W(0x10133cu, e3); NHG_L_W(0x101340u, e5); NHG_L_W(0x101344u, a6 + 2u * m);
    if (!(f3 & 0x10u)) {
        NHO_L_W(48, (uint32_t)(int32_t)(int8_t)(x >> 24) << 16 | ((uint32_t)(int32_t)(int8_t)(x >> 16) & 0xffffu));
        NHO_L_W(52, (uint32_t)(int32_t)(int8_t)(x >> 8) << 16 | ((uint32_t)(int32_t)(int8_t)x & 0xffffu));
    }
    NHG_L_W(sp - 4u, 0xc544u); NHG_L_W(sp - 8u, d1); NHG_L_W(sp - 12u, e3 - 16u);
    g_a5 = e5; g_d0 = 0xffffu; g_d1 = d1;
    m68k_t *const r = &R;
    r->a[1] = a1 + len; r->a[3] = e3; r->a[6] = a6 + 2u * m;
    NHWORD(r->d[2], d2); NHWORD(r->d[3], d3); r->d[4] = tb; r->d[5] = d5; r->d[6] = w; r->d[7] = l >> 28;
    r->n = 0; r->z = 0; r->v = 0; r->c = 0; r->x = (l >> 27) & 1u;
    return 1;
}
/* 0xc174 without the time, the drawing (0xc2dc) in its loop: nhp_c39c, or 0xc39c's function where that gives 0 */
NH_SECT(".text.nf_00C174") void nf_00C174(void) {
    const uint32_t sp = g_a7;
    uint32_t a0 = NHL32(0x101338u), f, w;
    if (__builtin_expect((sp & 3u) || !NAT_RAMQ(sp - 64u) || !NH_A7OK(sp) || (a0 & 3u), 0)) { nh_c174(); return; }
    NHW16_W(0x101348u, 0); NHW16_W(0x10134au, 0);
    for (;;) {
        if (__builtin_expect(a0 - 0x100000u > 0xffc0u, 0)) nat_fatal("0xc174: an object out of the work RAM", a0);
        uint8_t *o = NAT_P8(a0);
        g_a0 = a0;
        w = NHO_W(0);
        if (!w) goto next;
        if ((w >> 8) != 0xffu) {
            NHL32_W(sp - 4u, 0xc19au); g_a7 = sp - 4u;
            nf_00C1EC();
            if (__builtin_expect(nat_ret != 0xc19au, 0)) {
                if (g_a7 <= sp - 4u) nat_continue(0xc19au, sp - 4u);
                if (nat_ret != 0xc19au) { NAT_MISS(0xc19au); nat_cold(); return; }
            }
            if (__builtin_expect(a0 != g_a0, 0)) { a0 = g_a0; if ((a0 & 3u) || a0 - 0x100000u > 0xffc0u) nat_fatal("0xc174: an object out of the work RAM", a0); o = NAT_P8(a0); }
            if (!NHO_W(0)) goto ran;
        }
        NHL32_W(sp - 4u, 0xc1a6u);
        f = o[3];
        if (f & 4u) { NHL32_W(sp - 8u, 0xc320u); g_a7 = sp - 8u; nf_00C322(); }
        else {
            NHL32_W(sp - 8u, 0xc2eau);
            if (!o[35] && !nhp_draw(a0, o, f, sp - 8u) && !nhp_c39c(a0, sp - 8u)) { g_a7 = sp - 8u; NAT_HAND_RUN(00C39C); }
        }
        NHG_L_W(0x108698u, 0);
        f = o[3];   /* (g_a0's: 0xc322 leaves it) */
        if (o[30]) { o[30] = 0; o[3] = (uint8_t)(f ^ 2u); }
        else o[3] = (uint8_t)(f & ~2u);
    ran:
        NHW16_W(0x101a16u, NHW16(0x101a16u) + 1u);
    next:
        NHW16_W(0x101a14u, NHW16(0x101a14u) + 1u);
        a0 += 64u;
        w = NHW16(0x101348u) + 1u; NHW16_W(0x101348u, w);
        const uint32_t e = NHW16(0x10134cu);
        NHWORD(g_d0, e);
        if ((w & 0xffffu) == e) break;
    }
    g_a0 = a0;
    uint32_t a1 = NHL32(0x101340u), d0 = NHW16(0x10134eu), d1 = NHW16(0x10134au);
    R.x = (w >> 16) & 1u;
    if (d1 < d0) {
        if (__builtin_expect((a1 & 1u) || !NH_RAMN(a1, 2u * (d0 - d1)), 0)) nat_fatal("0xc1de: the words out of the work RAM", a1);
        R.x = 0;
        for (; d1 < d0; d1++, a1 += 2u) NHW16_W(a1, 0);
    }
    NHWORD(g_d0, d0); NHWORD(g_d1, d1); R.a[1] = a1; R.d[7] = 0;
    w = d1 - d0; R.n = (w >> 15) & 1u; R.z = !(w & 0xffffu); R.v = ((d1 ^ d0) & (d1 ^ w) & 0x8000u) != 0; R.c = 0;
    nat_ret = NHL32(sp) & 0xffffffu; g_a7 = sp + 4u;
}
static __attribute__((cold)) void nh_c174(void) {
    if (__builtin_expect(g_left <= 60, 0)) NH_NO(00C174);
#else
NH_DEF(00C174, ".text.nf_00C174") {
    if (__builtin_expect(g_left <= 60, 0)) NH_NO(00C174);
#endif
    NAT_ENTER(NAT_HAND_K_00C174);
    NH_G3_C174
    static const uint32_t cps_[6] NAT_TAB = {0xc174u, 0xc186u, 0xc19au, 0xc1a6u, 0xc1c2u, 0xc1deu};
    static const uint16_t spans_[6] NAT_TAB = {60, 82, 42, 84, 80, 38};
    static const void *const labs_[6] NAT_TAB = {&&H_C174, &&H_C186, &&H_C19A, &&H_C1A6, &&H_C1C2, &&H_C1DE};
    uint32_t a1_, d7_, n_, z_, v_, c_, x_, xpc_, w, d0w, d1w;
#define NH_LOAD { a1_ = R.a[1]; d7_ = R.d[7]; n_ = R.n; z_ = R.z; v_ = R.v; c_ = R.c; x_ = R.x; }
#define NH_SPILL { R.a[1] = a1_; R.d[7] = d7_; R.n = n_; R.z = z_; R.v = v_; R.c = c_; R.x = x_; }
#define NH_OBJOK (!(g_a0 & 1u) && NAT_RAMQ(g_a0) && !(g_a7 & 1u) && NH_A7OK(g_a7 - 4u))
    NH_LOAD
H_C174:
    if (__builtin_expect(g_left <= 60, 0)) NH_X(0xc174u);
    g_left -= 60;
    NHW16_W(0x101348u, 0); NHW16_W(0x10134au, 0);
    g_a0 = NHL32(0x101338u);
H_C186:
    if (__builtin_expect(g_left <= 82 || !NH_OBJOK, 0)) NH_X(0xc186u);
    g_left -= 8;
    nfl_logic(NHW16(g_a0), 0xffffu, 0x8000u, 4);
    if (z_) { NAT_HAND_PATH(0); g_left -= 10; goto H_C1AC; }
    g_left -= 12 + 16;
    nfl_cmp(NHB8(g_a0), 0xffu, 0xffu, 0x80u, 15);
    if (z_) { NAT_HAND_PATH(1); g_left -= 10; goto H_C1A2; }
    g_left -= 12 + 18;
    NHL32_W(g_a7 - 4u, 0xc19au); g_a7 -= 4u;
    NH_CALL(0xc19au, nf_00C1EC, NAT_HAND_K_00C174);
H_C19A:
    if (__builtin_expect(g_left <= 42 || !NH_OBJOK, 0)) NH_X(0xc19au);
    g_left -= 12;
    nfl_logic(NHW16(g_a0), 0xffffu, 0x8000u, 15);
    if (z_) { NAT_HAND_PATH(2); g_left -= 10; goto H_C1A6; }
    g_left -= 12;
H_C1A2:
    g_left -= 18;
    NHL32_W(g_a7 - 4u, 0xc1a6u); g_a7 -= 4u;
    NH_CALL(0xc1a6u, nf_00C2DC, NAT_HAND_K_00C174);
H_C1A6:
    if (__builtin_expect(g_left <= 84, 0)) NH_X(0xc1a6u);
    g_left -= 20;
    NHW16_W(0x101a16u, NHW16(0x101a16u) + 1u);
H_C1AC:
    g_left -= 80;
    NHW16_W(0x101a14u, NHW16(0x101a14u) + 1u);
    g_a0 += 64u;
    w = NHW16(0x101348u); NHW16_W(0x101348u, nfl_add(w, 1u, 0xffffu, 0x8000u, 16));
    NHWORD(g_d0, NHW16(0x10134cu));
    if (__builtin_expect(g_left <= 64, 0)) { g_left += 16; NH_X(0xc1c2u); }
    if (0) { H_C1C2: g_left -= 16; }
    nfl_cmp(g_d0 & 0xffffu, NHW16(0x101348u), 0xffffu, 0x8000u, 4);
    if (!z_) { g_left -= 10; goto H_C186; }
    g_left -= 8 + 56;
    a1_ = NHL32(0x101340u);
    NHWORD(g_d0, NHW16(0x10134eu));
    NHWORD(g_d1, NHW16(0x10134au));
    d7_ = 0;
H_C1DE:
    d0w = g_d0 & 0xffffu; d1w = g_d1 & 0xffffu;
    if (__builtin_expect(g_left <= 38 || (g_a7 & 1u) || !NH_A7OK(g_a7) || (d1w < d0w && ((a1_ & 1u) || !NAT_RAMQ(a1_))), 0))
        NH_X(0xc1deu);
    if (d1w < d0w) {
        const uint32_t n = d0w - d1w;
        if (g_left > 38 * (int32_t)(n + 1u) && NH_RAMN(a1_, 2u * n)) {
            NAT_HAND_PATH(3);
            for (uint32_t k = 0; k < n; k++) NHW16_W(a1_ + 2u * k, d7_);
            g_left -= 38 * (int32_t)n; a1_ += 2u * n; NHWORD(g_d1, d0w);
            nfl_add(d0w - 1u, 1u, 0xffffu, 0x8000u, 16);
            nfl_logic(d7_, 0xffffu, 0x8000u, 15);
            d1w = d0w;
        } else {
            g_left -= 4 + 12 + 22;
            nfl_cmp(d1w, d0w, 0xffffu, 0x8000u, 15);
            NHWORD(g_d1, nfl_add(d1w, 1u, 0xffffu, 0x8000u, 16));
            NHW16_W(a1_, nfl_logic(d7_, 0xffffu, 0x8000u, 15)); a1_ += 2u;
            goto H_C1DE;
        }
    }
    g_left -= 4 + 10 + 16;
    nfl_cmp(d1w, d0w, 0xffffu, 0x8000u, 15);
    nat_ret = NHL32(g_a7) & 0xffffffu; g_a7 += 4u;
    NH_SPILL
    NH_OK;
    NH_XRUN(6, NAT_HAND_K_00C174)
#if defined(NH_G3_COUNT) && !defined(NAT_HAND_DIFF) && !defined(N64)
#undef NH_X
#define NH_X(pc) do { xpc_ = (pc); goto NHX_; } while (0)
#endif
#undef NH_OBJOK
#undef NH_LOAD
#undef NH_SPILL
}
#ifdef NAT_HAND_DIFF
/* random counters (0x101a14, 0x101a16), the clearing loop's end (0x10134e: 0-127) and the flags at the entry (N V
 * C kept to the first CMPI, X to the first ADDQ; not d7 and a1, which the handlers get as they are) */
static void nat_hf_00C174(void) {
    uint32_t r = nat_hand_rnd();
    nat_hand_rw(0x101a14u); nat_hand_rw(0x101a16u);
    NHW16_W(0x10134eu, (nat_hand_rnd() >> 3) & 0x7fu);
    R.n = r & 1u; R.z = (r >> 1) & 1u; R.v = (r >> 2) & 1u; R.c = (r >> 3) & 1u; R.x = (r >> 4) & 1u;
}
#endif
NAT_HAND_FN_NI(00C174);
#endif

#endif
