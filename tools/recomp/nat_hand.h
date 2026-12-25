/* Native functions written by hand (docs/CPU.md 10, "A mano"): the routine of the user's ROM at that address, read
 * from its 68000 code and written again as compact C (the method of docs/NATIVE_BACKEND.md in Metal Slug X64): the
 * same RAM, registers, flags and cycle count as the generated function (tools/native68k.py), path by path, but with
 * the registers in locals, one check of the addresses for the whole function and no per-instruction glue.
 *
 * tools/native68k.py reads the NAT_HAND_FN and NAT_HAND_FN_NI lines: each such function, when resident, takes the name nf_XXXXXX and
 * the generated one becomes nf_XXXXXX_g. A hand function's own path covers what it was written for (work RAM
 * addresses, A5 at 0x108000, cycles left past the generated entry's span, so no interrupt check point inside);
 * anything else goes to nf_XXXXXX_g, which is exact everywhere. Included by the main file after its prototypes.
 *
 * NAT_HAND_DIFF (host, tools/check_native.sh NAT_HAND_DIFF=1): every call that the hand path takes runs again
 * through the generated function from the same state (R, the GREGS, nat_ret, the work RAM); a difference in any of
 * them stops the replay, and at the end each function's count of equal calls is printed. */
#ifndef NAT_HAND_H
#define NAT_HAND_H

#define NAT_HAND_FN(x) void nf_##x(void)
#define NHW16(a) ((uint32_t)NRAM_BE16(*NAT_P16(a)))
#define NHB8(a) ((uint32_t)*NAT_P8(a))
#define NHW16_W(a, v) (*NAT_P16(a) = NRAM_BE16((uint16_t)(v)))
#define NHL32(a) ((uint32_t)NRAM_BE32(*NAT_P32(a)))
#define NHWORD(r, v) ((r) = ((r) & 0xffff0000u) | ((v) & 0xffffu))
/* an RTS's long at A7 in work RAM (nat_pop32's fast path: not the long at 0x10fffe) */
/* MULU's cycles past its 38 (m68k_rt.h cyc_mulu, 2 per bit set in the source word) without its call */
static inline __attribute__((always_inline)) int32_t nh_mulu_cyc(uint32_t v) {
    v &= 0xffffu; v -= (v >> 1) & 0x5555u; v = (v & 0x3333u) + ((v >> 2) & 0x3333u);
    v = (v + (v >> 4)) & 0x0f0fu; return (int32_t)(2u * ((v + (v >> 8)) & 0x1fu));
}
#define NH_A7OK(a7) (NAT_RAMQ(a7) && ((a7) & 0xfffeu) != 0xfffeu)
#define NHL32_W(a, v) (*NAT_P32(a) = NRAM_BE32((uint32_t)(v)))
#define NHB8_W(a, v) (*NAT_P8(a) = (uint8_t)(v))
/* reads at an address the code computes (tables in the P ROM, mostly): nat_r8 / nat_r16 / nat_r32 as they are, the
 * work RAM inline, any other address the bus helper (native_rt.h nat_r*_bus: the P ROM read at run time), called
 * in the hot path (nat_r*'s own call is a cold one); the check (NAT_HAND_DIFF) takes nat_r* themselves */
#ifndef NAT_HAND_DIFF
#define NH_R8(a, il, ipc, acc) ({ uint32_t a_ = (a); NAT_RAMQ(a_) ? NHB8(a_) : nat_r8_bus(a_, (il), (ipc), (acc)); })
#define NH_R16(a, il, ipc, acc) ({ uint32_t a_ = (a); NAT_RAMQ(a_) ? NHW16(a_) : nat_r16_bus(a_, (il), (ipc), (acc)); })
#define NH_R32(a, il, ipc, acc) ({ uint32_t a_ = (a); (NAT_RAMQ(a_) && (a_ & 0xfffeu) != 0xfffeu) ? NHL32(a_) : \
    nat_r32_bus(a_, (il), (ipc), (acc)); })
#else
#define NH_R8(a, il, ipc, acc) nat_r8(NAT_LP, (a), (il), (ipc), (acc))
#define NH_R16(a, il, ipc, acc) nat_r16(NAT_LP, (a), (il), (ipc), (acc))
#define NH_R32(a, il, ipc, acc) nat_r32(NAT_LP, (a), (il), (ipc), (acc))
#endif
/* the section of the generated function (build/native/hot_layout.ld places it): the hand function there, the
 * generated nf_XXXXXX_g elsewhere */
#define NH_SECT(x) __attribute__((section(x)))
/* the functions with check points and calls (0x5f24 on): their registers in locals, NH_LOAD and NH_SPILL (each
 * function's) between them and R. NH_X(pc): the exact run from pc (nat_exact, as the generated function's CPX_ at a
 * check point whose span the cycles left do not cover, or at any block where a guard of the hand path fails: the
 * interpreter runs the same instructions as the generated code would, to the next check point that has its span),
 * back in the hand code at that check point (labs_, the same check points and spans as the generated function) */
#define NH_X(pc) do { xpc_ = (pc); goto NHX_; } while (0)
#define NH_XRUN(n, K) NHX_: NH_SPILL; nat_cold(); { int k_ = nat_exact(xpc_, cps_, spans_, (n)); if (k_ < 0) NH_OK; \
    NAT_BACK(K); NH_LOAD; goto *labs_[k_]; }
/* a BSR / JSR's call (its return address pushed): as the generated code, the callee, then a return elsewhere */
#define NH_CALL(ret, f, K) do { NH_SPILL; uint32_t sp_ = g_a7; f(); NAT_BACK(K); \
    if (nat_ret != (ret) && g_a7 <= sp_) nat_continue((ret), sp_); NH_LOAD; \
    if (nat_ret != (ret)) { NAT_MISS(ret); nat_cold(); NH_OK; } } while (0)

#ifndef NAT_HAND_DIFF
#define NAT_HAND_AI static inline __attribute__((always_inline))
#define NAT_HAND_RUN(x) do { if (!nat_h_##x()) nf_##x##_g(); } while (0)
#define NAT_HAND_PATH(p) ((void)0)
/* the functions with check points (labs_: their label addresses in a table, so never inline) are nf_XXXXXX
 * themselves, NH_DEF, with no wrapper's call: NH_OK their return, NH_NO(x) the generated function's run where the
 * entry guard fails (no state changed yet); their NAT_HAND_FN_NI line the declaration (with NAT_HAND_DIFF, the
 * wrapper of the comparison and nat_h_XXXXXX the hand function) */
#define NH_DEF(x, sec) NH_SECT(sec) void nf_##x(void)
#define NH_OK return
#define NH_NO(x) do { nf_##x##_g(); return; } while (0)
#define NAT_HAND_FN_NI(x) extern void nf_##x(void)
#else
#define NAT_HAND_AI static
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct nat_hand_st { m68k_t r; uint32_t g[7]; uint8_t ram[sizeof NEO.ram]; };
static struct nat_hand_st nat_hand_s0, nat_hand_s1;
static void nat_hand_get(struct nat_hand_st *s) {
    memcpy(&s->r, &R, sizeof R); memcpy(s->ram, NEO.ram, sizeof NEO.ram);
    s->g[0] = g_d0; s->g[1] = g_d1; s->g[2] = g_a0; s->g[3] = g_a5; s->g[4] = g_a7; s->g[5] = (uint32_t)g_left; s->g[6] = nat_ret;
}
static void nat_hand_put(const struct nat_hand_st *s) {
    memcpy(&R, &s->r, sizeof R); memcpy(NEO.ram, s->ram, sizeof NEO.ram);
    g_d0 = s->g[0]; g_d1 = s->g[1]; g_a0 = s->g[2]; g_a5 = s->g[3]; g_a7 = s->g[4]; g_left = (int32_t)s->g[5]; nat_ret = s->g[6];
}
#define NAT_HAND_MAX 16
static uint32_t nat_hand_pc[NAT_HAND_MAX]; static uint64_t nat_hand_eq[NAT_HAND_MAX], nat_hand_gen[NAT_HAND_MAX], nat_hand_fz[NAT_HAND_MAX];
static int nat_hand_n;
static uint32_t nat_hand_paths[NAT_HAND_MAX], nat_hand_fpaths[NAT_HAND_MAX], nat_hand_seen;   /* NAT_HAND_PATH's paths */
#define NAT_HAND_PATH(p) (nat_hand_seen |= 1u << (p))
/* NAT_HAND_FUZZ=N (environment): also N runs per call from the call's state with the words the function reads
 * changed at random (its nat_hf_ function), each compared the same way, the bus writes of both not made */
static uint32_t nat_hand_rs = 0x2545f491u;
static uint32_t nat_hand_rnd(void) { nat_hand_rs ^= nat_hand_rs << 13; nat_hand_rs ^= nat_hand_rs >> 17; nat_hand_rs ^= nat_hand_rs << 5; return nat_hand_rs; }
/* a random word at a: half the time one of the values next to a limit the code tests (0, 0xff00, 0x8000) */
static void nat_hand_rw(uint32_t a) {
    static const uint16_t lim[] = {0, 1, 0x7fff, 0x8000, 0xfeff, 0xff00, 0xffff};
    uint32_t r = nat_hand_rnd(), v = r & 0x10000u ? lim[(r >> 20) % 7] : r & 0xffffu;
    if (NAT_RAMQ(a)) *NAT_P16(a) = NRAM_BE16((uint16_t)v);
}
static uint64_t nat_hand_ex[NAT_HAND_MAX], nat_hand_fx[NAT_HAND_MAX];
static void nat_hand_report(void) {
    for (int i = 0; i < nat_hand_n; i++)
        fprintf(stderr, "NAT_HAND_DIFF %06X: %llu calls by hand, equal to the generated function (paths %08X); %llu to it; "
                "%llu with an exact run, not compared; %llu random states equal (paths %08X), %llu where the hand path's "
                "guard sent it to its exact run\n", nat_hand_pc[i], (unsigned long long)nat_hand_eq[i], nat_hand_paths[i],
                (unsigned long long)nat_hand_gen[i], (unsigned long long)nat_hand_ex[i], (unsigned long long)nat_hand_fz[i],
                nat_hand_fpaths[i], (unsigned long long)nat_hand_fx[i]);
}
/* s0: the generated function's result, s1: the hand path's */
static void nat_hand_cmp(uint32_t pc, uint64_t call, const char *what) {
    int bad = nat_hand_bus_bad || nat_hand_bus_i != nat_hand_bus_n || nat_hand_bus_n > NAT_HAND_LOGN
        || memcmp(&nat_hand_s0.r, &nat_hand_s1.r, sizeof R) || memcmp(nat_hand_s0.g, nat_hand_s1.g, sizeof nat_hand_s0.g)
        || memcmp(nat_hand_s0.ram, nat_hand_s1.ram, sizeof NEO.ram);
    if (!bad) return;
    static const char *gn[7] = {"d0", "d1", "a0", "a5", "a7", "left", "nat_ret"};
    fprintf(stderr, "NAT_HAND_DIFF %06X: %s %llu differs from the generated function\n", pc, what, (unsigned long long)call);
    if (nat_hand_bus_i != nat_hand_bus_n) fprintf(stderr, "  bus calls: generated %d, hand %d\n", nat_hand_bus_n, nat_hand_bus_i);
    for (int k = 0; k < 7; k++) if (nat_hand_s0.g[k] != nat_hand_s1.g[k])
        fprintf(stderr, "  %s: generated %08X, hand %08X\n", gn[k], nat_hand_s0.g[k], nat_hand_s1.g[k]);
    for (int k = 0; k < 8; k++) {
        if (nat_hand_s0.r.d[k] != nat_hand_s1.r.d[k]) fprintf(stderr, "  R.d[%d]: generated %08X, hand %08X\n", k, nat_hand_s0.r.d[k], nat_hand_s1.r.d[k]);
        if (nat_hand_s0.r.a[k] != nat_hand_s1.r.a[k]) fprintf(stderr, "  R.a[%d]: generated %08X, hand %08X\n", k, nat_hand_s0.r.a[k], nat_hand_s1.r.a[k]);
    }
    fprintf(stderr, "  flags NZVCX: generated %u%u%u%u%u, hand %u%u%u%u%u; R.left %d / %d, ileft %d / %d, ipc %06X / %06X\n",
            nat_hand_s0.r.n, nat_hand_s0.r.z, nat_hand_s0.r.v, nat_hand_s0.r.c, nat_hand_s0.r.x, nat_hand_s1.r.n,
            nat_hand_s1.r.z, nat_hand_s1.r.v, nat_hand_s1.r.c, nat_hand_s1.r.x, nat_hand_s0.r.left, nat_hand_s1.r.left,
            nat_hand_s0.r.ileft, nat_hand_s1.r.ileft, nat_hand_s0.r.ipc, nat_hand_s1.r.ipc);
    if (memcmp(&nat_hand_s0.r, &nat_hand_s1.r, sizeof R)) fprintf(stderr, "  (R differs)\n");
    int nr = 0;
    for (unsigned k = 0; k < sizeof NEO.ram; k++) if (nat_hand_s0.ram[k] != nat_hand_s1.ram[k] && nr++ < 64)
        fprintf(stderr, "  RAM %06X: generated %02X, hand %02X\n", 0x100000u + k, nat_hand_s0.ram[k], nat_hand_s1.ram[k]);
    exit(3);
}
/* one comparison from the state now: the generated function (its writes made, or with fake not), then the hand path
 * from the same state, replaying the generated run's bus calls; the state the generated function leaves stays.
 * 0: the hand path does not take it; -1: the generated run went through an exact run (nat_exact: the interpreter's
 * bus calls are not logged), not compared; 1: compared */
static struct nat_hand_st nat_hand_in;
static int nat_hand_on;
static int nat_hand_one(int (*h)(void), void (*g)(void), int fake, int fuzz) {
    nat_hand_get(&nat_hand_in);
    nat_hand_bus_n = nat_hand_bus_i = nat_hand_bus_bad = 0; nat_hand_seen = 0;
    uint64_t ex = nat_exact_runs;
    int j;
    if (fuzz && (j = setjmp(nat_hand_jb))) {   /* a random state reached an exact run: given up (2: in the hand run) */
        nat_hand_fuzzing = 0; nat_hand_bus_mode = 0; nat_hand_on = 0;
        nat_hand_put(j == 2 ? &nat_hand_s0 : &nat_hand_in); return -j;
    }
    nat_hand_fuzzing = fuzz;
    nat_hand_on = 1; nat_hand_bus_mode = fake ? 3 : 1; g(); nat_hand_bus_mode = 0;
    nat_hand_fuzzing = 0;
    nat_hand_get(&nat_hand_s0);
    if (nat_exact_runs != ex) { nat_hand_on = 0; return -1; }
    nat_hand_put(&nat_hand_in);
    nat_hand_fuzzing = fuzz ? 2 : 0;
    nat_hand_bus_mode = 2; int took = h(); nat_hand_bus_mode = 0; nat_hand_on = 0;
    nat_hand_fuzzing = 0;
    if (took) nat_hand_get(&nat_hand_s1);
    nat_hand_put(&nat_hand_s0);
    if (took && nat_exact_runs != ex) { fprintf(stderr, "NAT_HAND_DIFF: the hand path ran nat_exact, the generated function not\n"); exit(3); }
    return took;
}
static void nat_hand_diff(uint32_t pc, int (*h)(void), void (*g)(void), void (*fz)(void)) {
    static int nfuzz = -1;
    static struct nat_hand_st keep;
    /* called from the function being compared: the generated one in its generated run, the hand one in its hand run
     * (the comparison covers both); NAT_HAND_ONLY=XXXXXX: only that function's calls are compared, the others run as
     * without the check */
    static long only = -2;
    if (only == -2) { const char *e = getenv("NAT_HAND_ONLY"); only = e ? strtol(e, 0, 16) : -1; }
    /* (inside another function's comparison: in its hand run, a hand path that is not taken after some of the
     * replayed calls, as 0xc40e's past the record's first byte, gives them back for the generated function's run) */
    if (nat_hand_on) { uint32_t sv = nat_hand_seen; int i0 = nat_hand_bus_i;
        if (nat_hand_bus_mode != 2 || !h()) { nat_hand_bus_i = i0; g(); } nat_hand_seen = sv; return; }
    if (only >= 0 && pc != (uint32_t)only) { if (!h()) g(); return; }
    static int fakew = 1;   /* NAT_HAND_FUZZW=1: the random states' generated runs make their writes (functions that read
                             * back what they write, as 0x5f24's P ROM bank: the frames are no longer the capture's) */
    if (nfuzz < 0) { const char *e = getenv("NAT_HAND_FUZZ"); nfuzz = e ? atoi(e) : 0; e = getenv("NAT_HAND_FUZZW"); fakew = !(e && atoi(e)); }
    int i = 0;
    while (i < nat_hand_n && nat_hand_pc[i] != pc) i++;
    if (i == nat_hand_n) { if (!nat_hand_n) atexit(nat_hand_report); nat_hand_pc[nat_hand_n++] = pc; }
    if (nfuzz && fz) {
        nat_hand_get(&keep);
        for (int f = 0; f < nfuzz; f++) {
            nat_hand_put(&keep); fz();
            int r = nat_hand_one(h, g, fakew, 1);
            if (r == -2) nat_hand_fx[i]++;
            if (r <= 0) continue;
            nat_hand_cmp(pc, nat_hand_fz[i] + 1, "random state");
            nat_hand_fz[i]++; nat_hand_fpaths[i] |= nat_hand_seen;
        }
        nat_hand_put(&keep);
    }
    int r = nat_hand_one(h, g, 0, 0);
    if (r < 0) { nat_hand_ex[i]++; return; }
    if (!r) { nat_hand_gen[i]++; return; }
    nat_hand_cmp(pc, nat_hand_eq[i] + 1, "call");
    nat_hand_eq[i]++; nat_hand_paths[i] |= nat_hand_seen;
}
#define NAT_HAND_RUN(x) nat_hand_diff(0x##x##u, nat_h_##x, nf_##x##_g, nat_hf_##x)
#define NH_DEF(x, sec) static int nat_h_##x(void)
#define NH_OK return 1
#define NH_NO(x) return 0
#define NAT_HAND_FN_NI(x) NAT_HAND_FN(x) { NAT_HAND_RUN(x); } extern void nf_##x(void)
#endif

#ifdef NAT_HAND_K_005E06   /* (the generator's: the function resident, nf_005E06_g its generated code) */
/* 0x5e06 (called from 0x5f24's object loop): an object's two screen coordinates, 36(a4) and 38(a4), from its
 * position, the camera at 12420(a5) + (d0 & 0xc) and the scale at 12452(a5) + (d0 & 0xc) / 2 (a word >= 0xff00 is
 * no scaling); 4(a4) zero: the same without 108(a4) and 106(a4).
 *   5e06 tst.w 4(a4); beq 5e84
 *   5e0e andi.w #$c,d0; lea 12420(a5),a0; lea 12452(a5),a1; adda.w d0,a0; lsr.w #1,d0; adda.w d0,a1
 *   5e20 move.w 28(a4),d0; sub.w 32(a4),d0; sub.w 16(a0),d0; move.w 8(a1),d1; cmpi.w #$ff00,d1; bcc 5e4e
 *   5e36 mulu.w d1,d0; swap d0; move.w #$ff,d1; sub.b 8(a1),d1; lsr.w #1,d1; add.w d1,d0; lsr.w #4,d1; sub.w d1,d0;
 *        lsr.w #1,d1; sub.w d1,d0
 *   5e4e addi.w #$10,d0; add.w 108(a4),d0; move.w d0,38(a4); move.w 24(a4),d0; sub.w (a0),d0; add.w 106(a4),d0;
 *        move.w (a1),d1; cmpi.w #$ff00,d1; bcc 5e7e
 *   5e6c mulu.w d1,d0; swap d0; move.w #$ff,d1; sub.b (a1),d1; lsr.w #1,d1; add.w d1,d0; lsr.w #2,d1; add.w d1,d0
 *   5e7e move.w d0,36(a4); rts
 *   5e84 the same as 5e0e-5e7e without "add.w 108(a4),d0" and "add.w 106(a4),d0"
 * Cycles as the generated function counts them (tools/m68k_cycles.py, MULU 38 + 2 per bit set, cyc_mulu): 12 for
 * the TST, 12 / 10 for the BEQ, 104 for 5e0e-5e34 (5e84-5eaa), 8 + 104 + MULU or 10 for the BCC and the scaling,
 * 80 for 5e4e-5e6a (56 for 5ec4-5ed8), 8 + 84 + MULU or 10, and 28 for the store and the RTS; the generated entry
 * checks 504 cycles. Flags at the RTS: N and Z of the stored word, V and C clear, X from the last ADD or SUB that
 * sets it (106(a4)'s ADD or (a0)'s SUB, or the scaling's last ADD). */
NAT_HAND_AI int nat_h_005E06(void) {
    uint32_t a4 = R.a[4], a7 = g_a7;
    if (__builtin_expect(g_left <= 504 || g_a5 != NAT_A5 || !NAT_RAMQ(a4) || !NAT_RAMQ(a4 + 108u) || !NH_A7OK(a7), 0))
        return 0;
    NAT_ENTER(NAT_HAND_K_005E06);
    uint32_t d0 = g_d0, d1 = g_d1, a0, a1, w, s, b, x;
    int32_t left = g_left;
    int full = NHW16(a4 + 4u) != 0, m1 = 0;
    left -= full ? 12 + 12 + 104 : 12 + 10 + 104;
    w = d0 & 0xcu;
    a0 = NAT_A5 + 12420u + w;
    a1 = NAT_A5 + 12452u + (w >> 1);
    w = (NHW16(a4 + 28u) - NHW16(a4 + 32u) - NHW16(a0 + 16u)) & 0xffffu;
    NHWORD(d0, w);
    NHWORD(d1, NHW16(a1 + 8u));
    if ((d1 & 0xffffu) >= 0xff00u) left -= 10;
    else {
        m1 = 1;
        left -= 8 + 104 + nh_mulu_cyc(d1);
        d0 = (d1 & 0xffffu) * w; d0 = d0 >> 16 | d0 << 16;
        b = ((0xffu - NHB8(a1 + 8u)) & 0xffu) >> 1;
        w = (d0 + b - (b >> 4) - (b >> 5)) & 0xffffu;
        NHWORD(d0, w); NHWORD(d1, b >> 5);
    }
    w = (d0 + 0x10u) & 0xffffu;
    if (full) { w = (w + NHW16(a4 + 108u)) & 0xffffu; left -= 80; }
    else left -= 56;
    NHW16_W(a4 + 38u, w);
    w = NHW16(a4 + 24u);
    s = NHW16(a0);
    if (full) { w = (w - s) & 0xffffu; s = w + NHW16(a4 + 106u); x = s >> 16; w = s & 0xffffu; }
    else { x = s > w; w = (w - s) & 0xffffu; }
    NHWORD(d0, w);
    NHWORD(d1, NHW16(a1));
    if ((d1 & 0xffffu) >= 0xff00u) left -= 10;
    else {
        left -= 8 + 84 + nh_mulu_cyc(d1);
        d0 = (d1 & 0xffffu) * w; d0 = d0 >> 16 | d0 << 16;
        b = ((0xffu - NHB8(a1)) & 0xffu) >> 1;
        s = ((d0 + b) & 0xffffu) + (b >> 2); x = s >> 16; w = s & 0xffffu;
        NHWORD(d0, w); NHWORD(d1, b >> 2);
    }
    NAT_HAND_PATH(full | m1 << 1 | ((d1 & 0xffffu) < 0xff00u) << 2);   /* 4(a4) set, each scaling */
    left -= 28;
    NHW16_W(a4 + 36u, w);
    nat_ret = NHL32(a7) & 0xffffffu;
    g_a7 = a7 + 4u; g_left = left; g_d0 = d0; g_d1 = d1; g_a0 = a0; R.a[1] = a1;
    R.n = w >> 15; R.z = w == 0; R.v = 0; R.c = 0; R.x = x;
    return 1;
}
#ifdef NAT_HAND_DIFF
static void nat_hf_005E06(void) {
    uint32_t a4 = R.a[4];
    g_d0 = nat_hand_rnd(); g_d1 = nat_hand_rnd();
    nat_hand_rw(a4 + 4u); nat_hand_rw(a4 + 24u); nat_hand_rw(a4 + 28u); nat_hand_rw(a4 + 32u);
    nat_hand_rw(a4 + 106u); nat_hand_rw(a4 + 108u);
    for (uint32_t a = g_a5 + 12420u; a < g_a5 + 12452u + 16u; a += 2) nat_hand_rw(a);
}
#endif
NAT_HAND_FN(005E06) { NAT_HAND_RUN(005E06); }
#endif


#ifdef NAT_HAND_K_006816   /* (the generator's: the function resident, nf_006816_g its generated code) */
/* 0x6816 (the sprite builder's, 0x6118's, per-strip setup): the strip's two VRAM addresses at 25806(a5) and
 * 25808(a5), from d6 and d7 (swapped), with 25794(a5), and by the flags in 25836(a5) (moved to the CCR) 25802(a5) and
 * 25804(a5); a1 the table at 0x68aa indexed by that byte; one word 1 to 2(a3) (the LSPC's VRAM data port where the
 * builder writes, a bus write at its cycle); d5 from 58(a4) or 48(a4) + 25788(a5) and the byte.
 *   6816 move.b 25836(a5),d3; swap d7; move.w d6,d5; lsl.w #6,d5; add.w d7,d5; move.w d5,25806(a5);
 *        move.w d5,25808(a5); move.w 25794(a5),d4; add.w d4,d4; add.w d4,25808(a5); move.w d3,ccr; bcc 6844
 *   6838 move.w 25802(a5),d4; lsl.w #6,d4; add.w d4,25806(a5); move.w d3,ccr
 *   6844 bvc 6850; move.w 25804(a5),d4; add.w d4,d4; add.w d4,25806(a5)
 *   6850 clr.w d4; move.b d3,d4; add.w d4,d4; add.w d4,d4; lea $68aa(pc),a1; adda.w d4,a1; move.w #1,2(a3)
 *   6864 move.w 58(a4),d5; andi.w #$ff00,d5; bne 6876; move.w 48(a4),d5; add.w 25788(a5),d5
 *   6876 move.b d3,d5; rts
 * Cycles as the generated function counts them: 110 for 6816-6834, 10 / 8 + 58 for the BCC and 6838-6842, 10 / 8 + 32
 * for the BVC and 6846-684c, 68 for 6850-686a (the port write at 36 before its end: its il), 10 / 8 + 24 for the BNE
 * and 686e-6872, 20 for 6876 and the RTS; the generated entry checks 336. Flags at the RTS: N and Z of the byte, V and
 * C clear, X from 6872's ADD, or 6856's (where 6864's word is not zero). */
NAT_HAND_AI int nat_h_006816(void) {
    uint32_t a4 = R.a[4], a7 = g_a7;
    if (__builtin_expect(g_left <= 336 || g_a5 != NAT_A5 || !NAT_RAMQ(a4) || !NAT_RAMQ(a4 + 58u) || !NH_A7OK(a7), 0))
        return 0;
    NAT_ENTER(NAT_HAND_K_006816);
    uint32_t d3 = R.d[3], d4 = R.d[4], d5 = R.d[5], d7 = R.d[7], w, b, x;
    int32_t left = g_left - 110;
    d3 = (d3 & ~0xffu) | NHB8(NAT_A5 + 25836u);
    d7 = d7 >> 16 | d7 << 16;
    w = (R.d[6] << 6) + d7;
    NHWORD(d5, w);
    NHW16_W(NAT_A5 + 25806u, w);
    NHW16_W(NAT_A5 + 25808u, w);
    NHWORD(d4, NHW16(NAT_A5 + 25794u) << 1);
    NHW16_W(NAT_A5 + 25808u, NHW16(NAT_A5 + 25808u) + d4);
    if (!(d3 & 1u)) left -= 10;
    else {
        left -= 8 + 58;
        NHWORD(d4, NHW16(NAT_A5 + 25802u) << 6);
        NHW16_W(NAT_A5 + 25806u, NHW16(NAT_A5 + 25806u) + d4);
    }
    if (!(d3 & 2u)) left -= 10;
    else {
        left -= 8 + 32;
        NHWORD(d4, NHW16(NAT_A5 + 25804u) << 1);
        NHW16_W(NAT_A5 + 25806u, NHW16(NAT_A5 + 25806u) + d4);
    }
    left -= 68;
    b = (d3 & 0xffu) << 1;
    x = ((b + b) >> 16) & 1u;
    NHWORD(d4, b + b);
    R.a[1] = 0x68aau + (uint32_t)(int32_t)(int16_t)(d4 & 0xffffu);
    g_left = left;
    nat_w16(NAT_LP, R.a[3] + 2u, 1u, left + 36, 0x685eu, 0x909u);
    left = g_left;
    w = NHW16(a4 + 58u) & 0xff00u;
    NHWORD(d5, w);
    NAT_HAND_PATH((d3 & 3u) | (w == 0) << 2);   /* the CCR's C and V, 58(a4) & 0xff00 zero */
    if (w) left -= 10;
    else {
        left -= 8 + 24;
        w = NHW16(a4 + 48u) + NHW16(NAT_A5 + 25788u);
        x = w >> 16; NHWORD(d5, w);
    }
    left -= 20;
    d5 = (d5 & ~0xffu) | (d3 & 0xffu);
    nat_ret = NHL32(a7) & 0xffffffu;
    g_a7 = a7 + 4u; g_left = left;
    R.d[3] = d3; R.d[4] = d4; R.d[5] = d5; R.d[7] = d7;
    R.n = (d3 >> 7) & 1u; R.z = (d3 & 0xffu) == 0; R.v = 0; R.c = 0; R.x = x;
    return 1;
}
#ifdef NAT_HAND_DIFF
static void nat_hf_006816(void) {
    uint32_t a4 = R.a[4];
    for (int k = 3; k <= 7; k++) R.d[k] = nat_hand_rnd();
    nat_hand_rw(a4 + 48u); nat_hand_rw(a4 + 58u);
    for (uint32_t a = g_a5 + 25786u; a < g_a5 + 25840u; a += 2) nat_hand_rw(a);
}
#endif
NAT_HAND_FN(006816) { NAT_HAND_RUN(006816); }
#endif

#ifdef NAT_HAND_K_005F24   /* (the generator's: the function resident, nf_005F24_g its generated code) */
/* 0x5f24 (the sprite builder's object loop, once a frame): the P ROM bank 1 (a write to 0x2ffffe, then 0x200000 read
 * until it answers), then for each of the 11886(a5) objects the next non-zero word of the list at 10348(a5) +
 * 25812(a5) (cleared there) as the object's address in work RAM, its zoom bytes 46(a4) and 47(a4) to 25832(a5) and
 * 25834(a5) (bit 4 of 59(a4) set) or scaled by 0x5e06's screen scale, and 0x60e0 for its sprites; then the list reset
 * and bank 2.
 *   5f24 move.w #1,d0
 *   5f28 move.w d0,$2ffffe; cmp.w $200000,d0; bne 5f28
 *   5f36 tst.w 11886(a5); beq.w 5fb6; lea 10348(a5),a6; adda.l 25812(a5),a6
 *   5f46 move.l a5,d0
 *   5f48 move.w (a6)+,d0; beq 5f48
 *   5f4c clr.w -2(a6); movea.l d0,a4; move.l a6,-(a7); move.b 59(a4),d0; btst #4,d0; beq 5f6c
 *   5f5e move.b 46(a4),25832(a5); move.b 47(a4),25834(a5); bra 5fa8
 *   5f6c bsr 5e06; move.w (a1),25832(a5); move.w 8(a1),25834(a5); moveq #0,d0; move.b 46(a4),d0
 *   5f80 move.w 25832(a5),d1; cmpi.w #$ff00,d1; bcc 5f8e; mulu.w d1,d0; swap d0
 *   5f8e move.b d0,25832(a5); move.b 47(a4),d0; move.w 25834(a5),d1; cmpi.w #$ff00,d1; bcc 5fa4; mulu.w d1,d0; swap d0
 *   5fa4 move.b d0,25834(a5)
 *   5fa8 bsr 60e0; movea.l (a7)+,a6; subq.w #1,11886(a5); bne 5f46
 *   5fb6 move.l #$108700,25816(a5); move.l #$fffe,25812(a5); clr.w 11886(a5); clr.w 25810(a5); move.w #2,d0
 *   5fd2 move.w d0,$2ffffe; cmp.w $200000,d0; bne 5fd2; rts
 * Cycles, check points, spans and flags as the generated function (only the flags it computes: Z of the CMP at 5f2e,
 * of the TSTs and of the list word; N V C of 59(a4) and Z of the BTST; N Z V C of the zoom byte stored at 25834; C of
 * the CMPIs; X and Z of the SUBQ; N Z V C of the last CMP). The list scan takes in one go the words that the cycles
 * left before 5f48's check point (span 146, 18 a zero word) and the end of work RAM allow. */
NH_DEF(005F24, ".text.unlikely.nf_005F24") {
    if (__builtin_expect(g_a5 != NAT_A5, 0)) NH_NO(005F24);
    NAT_ENTER(NAT_HAND_K_005F24);
    static const uint32_t cps_[7] NAT_TAB = {0x5f24u, 0x5f28u, 0x5f46u, 0x5f48u, 0x5f70u, 0x5facu, 0x5fd2u};
    static const uint16_t spans_[7] NAT_TAB = {8, 150, 4, 146, 310, 128, 56};
    static const void *const labs_[7] NAT_TAB = {&&H_5F24, &&H_5F28, &&H_5F46, &&H_5F48, &&H_5F70, &&H_5FAC, &&H_5FD2};
    uint32_t a4, a6, n_, z_, v_, c_, x_, xpc_, w, t;
    int32_t il;
#define NH_LOAD { a4 = R.a[4]; a6 = R.a[6]; n_ = R.n; z_ = R.z; v_ = R.v; c_ = R.c; x_ = R.x; }
#define NH_SPILL { R.a[4] = a4; R.a[6] = a6; R.n = n_; R.z = z_; R.v = v_; R.c = c_; R.x = x_; }
    NH_LOAD
H_5F24:
    if (__builtin_expect(g_left <= 8, 0)) NH_X(0x5f24u);
    g_left -= 8; NHWORD(g_d0, 1u);
H_5F28:
    if (__builtin_expect(g_left <= 150, 0)) NH_X(0x5f28u);
    il = g_left; g_left -= 32;
    nat_w16(NAT_LP, 0x2ffffeu, g_d0 & 0xffffu, il, 0x5f28u, 0x909u);
    t = nat_r16(NAT_LP, 0x200000u, il - 16, 0x5f2eu, 0x909u);
    z_ = ((g_d0 - t) & 0xffffu) == 0;
    if (!z_) { g_left -= 10; goto H_5F28; }
    g_left -= 8 + 12;
    if (!(z_ = NHW16(NAT_A5 + 11886u) == 0)) g_left -= 12 + 26;
    else { g_left -= 10; goto H_5FB6; }
    a6 = NAT_A5 + 10348u + NHL32(NAT_A5 + 25812u);
H_5F46:
    if (__builtin_expect(g_left <= 4, 0)) NH_X(0x5f46u);
    g_left -= 4; g_d0 = NAT_A5;
H_5F48:
    if (__builtin_expect(g_left <= 146, 0)) NH_X(0x5f48u);
    if (__builtin_expect(!NAT_RAMQ(a6) || (a6 & 1u), 0)) NH_X(0x5f48u);
    {
        uint32_t m = (uint32_t)(g_left - 147) / 18u + 1u, room = (0x110000u - a6) >> 1, j = 0;
        const nat_u16h *p = NAT_P16(a6);
        if (m > room) m = room;
        while (j < m && !p[j]) j++;
        if (j == m) { g_left -= (int32_t)(18u * m); a6 += 2u * m; g_d0 &= 0xffff0000u; z_ = 1; NAT_HAND_PATH(3); goto H_5F48; }
        g_left -= (int32_t)(18u * j + 16u); a6 += 2u * j + 2u; NHWORD(g_d0, NRAM_BE16(p[j])); z_ = 0;
    }
    a4 = g_d0;
    if (__builtin_expect(!NAT_RAMQ(a4 + 59u) || !NH_A7OK(g_a7 - 4u), 0)) NH_X(0x5f4cu);
    g_left -= 54;
    NHW16_W(a6 - 2u, 0u);
    g_a7 -= 4u; NHL32_W(g_a7, a6);
    w = NHB8(a4 + 59u); g_d0 = (g_d0 & ~0xffu) | w;
    n_ = w >> 7; v_ = 0; c_ = 0; z_ = !(w & 0x10u);
    if (!z_) {
        NAT_HAND_PATH(0);
        g_left -= 8 + 50;
        NHB8_W(NAT_A5 + 25832u, NHB8(a4 + 46u));
        w = NHB8(a4 + 47u); NHB8_W(NAT_A5 + 25834u, w);
    } else {
        g_left -= 10;
        if (__builtin_expect(!NH_A7OK(g_a7 - 4u), 0)) NH_X(0x5f6cu);
        g_left -= 18; g_a7 -= 4u; NHL32_W(g_a7, 0x5f70u);
        NH_CALL(0x5f70u, nf_005E06, NAT_HAND_K_005F24);
H_5F70:
        if (__builtin_expect(g_left <= 310, 0)) NH_X(0x5f70u);
        {
            uint32_t a1 = R.a[1];
            if (__builtin_expect(g_a5 != NAT_A5 || !NAT_RAMQ(a1) || !NAT_RAMQ(a1 + 8u) || !NAT_RAMQ(a4) || !NAT_RAMQ(a4 + 47u), 0)) NH_X(0x5f70u);
            g_left -= 72;
            NHW16_W(NAT_A5 + 25832u, NHW16(a1)); NHW16_W(NAT_A5 + 25834u, NHW16(a1 + 8u));
        }
        g_d0 = NHB8(a4 + 46u);
        w = NHW16(NAT_A5 + 25832u); NHWORD(g_d1, w);
        if (!(c_ = w < 0xff00u)) g_left -= 10;
        else { NAT_HAND_PATH(1); g_left -= 8 + 42 + nh_mulu_cyc(w); t = w * (g_d0 & 0xffffu); g_d0 = t >> 16 | t << 16; }
        g_left -= 44;
        NHB8_W(NAT_A5 + 25832u, g_d0);
        g_d0 = (g_d0 & ~0xffu) | NHB8(a4 + 47u);
        w = NHW16(NAT_A5 + 25834u); NHWORD(g_d1, w);
        if (!(c_ = w < 0xff00u)) g_left -= 10;
        else { NAT_HAND_PATH(2); g_left -= 8 + 42 + nh_mulu_cyc(w); t = w * (g_d0 & 0xffffu); g_d0 = t >> 16 | t << 16; }
        g_left -= 12;
        w = g_d0 & 0xffu; NHB8_W(NAT_A5 + 25834u, w);
    }
    n_ = w >> 7; z_ = w == 0; v_ = 0; c_ = 0;
    if (__builtin_expect(!NH_A7OK(g_a7 - 4u), 0)) NH_X(0x5fa8u);
    g_left -= 18; g_a7 -= 4u; NHL32_W(g_a7, 0x5facu);
    NH_CALL(0x5facu, nf_0060E0, NAT_HAND_K_005F24);
H_5FAC:
    if (__builtin_expect(g_left <= 128, 0)) NH_X(0x5facu);
    if (__builtin_expect(g_a5 != NAT_A5 || !NH_A7OK(g_a7), 0)) NH_X(0x5facu);
    g_left -= 28;
    a6 = NHL32(g_a7); g_a7 += 4u;
    w = NHW16(NAT_A5 + 11886u); x_ = w == 0; w = (w - 1u) & 0xffffu; z_ = w == 0;
    NHW16_W(NAT_A5 + 11886u, w);
    if (!z_) { g_left -= 10; goto H_5F46; }
    g_left -= 12;
H_5FB6:
    g_left -= 88;
    NHL32_W(NAT_A5 + 25816u, 0x108700u); NHL32_W(NAT_A5 + 25812u, 0xfffeu);
    NHW16_W(NAT_A5 + 11886u, 0u); NHW16_W(NAT_A5 + 25810u, 0u);
    NHWORD(g_d0, 2u);
H_5FD2:
    if (__builtin_expect(g_left <= 56, 0)) NH_X(0x5fd2u);
    il = g_left; g_left -= 32;
    nat_w16(NAT_LP, 0x2ffffeu, g_d0 & 0xffffu, il, 0x5fd2u, 0x909u);
    t = nat_r16(NAT_LP, 0x200000u, il - 16, 0x5fd8u, 0x909u);
    w = g_d0 & 0xffffu; { uint32_t r = (w - t) & 0xffffu;
        n_ = r >> 15; z_ = r == 0; v_ = ((w ^ t) & (w ^ r)) >> 15 & 1u; c_ = t > w; }
    if (!z_) { g_left -= 10; goto H_5FD2; }
    g_left -= 8;
    if (__builtin_expect(!NH_A7OK(g_a7), 0)) NH_X(0x5fe0u);
    g_left -= 16;
    nat_ret = NHL32(g_a7) & 0xffffffu; g_a7 += 4u;
    NH_SPILL
    NH_OK;
    NH_XRUN(7, NAT_HAND_K_005F24)
#undef NH_LOAD
#undef NH_SPILL
}
#ifdef NAT_HAND_DIFF
/* random zoom words in the screen scale table (12452(a5): 0x5e06's, then 5f80's and 5f96's MULU) */
static void nat_hf_005F24(void) { for (uint32_t a = NAT_A5 + 12452u; a < NAT_A5 + 12452u + 18u; a += 2u) nat_hand_rw(a); }
#endif
NAT_HAND_FN_NI(005F24);
#endif

#ifdef NAT_HAND_K_00608A   /* (the generator's: the function resident, nf_00608A_g its generated code) */
/* 0x608a (0x6118's, once per object): the object (its offset from 0x100000 in a3's low word, its depth in d5) goes
 * into the list at 10348(a5), from the slot of d5's bits 3-11 on, in order of the depth word 44 of the objects
 * there: each deeper one moves up a slot; the highest slot used is kept at 25814(a5); then 11886(a5) and 25810(a5)
 * (the counts) up by one and d6.w cleared.
 *   608a move.w a3,d1; lea 10348(a5),a0; move.w d5,d0; andi.w #$ff8,d0; lsr.w #2,d0
 *   6098 moveq #0,d2; move.w 0(a0,d0.w),d2; beq 60c6; movea.l #$100000,a1; adda.l d2,a1; move.w 44(a1),d3
 *   60ac cmp.w d3,d5; bhi 60c2; cmp.w 25814(a5),d0; bhi 60ba; move.w d0,25814(a5)
 *   60ba move.w d1,0(a0,d0.w); move.w d2,d1; move.w d3,d4
 *   60c2 addq.w #2,d0; bra 6098
 *   60c6 cmp.w 25814(a5),d0; bhi 60d0; move.w d0,25814(a5)
 *   60d0 move.w d1,0(a0,d0.w); addq.w #1,11886(a5); addq.w #1,25810(a5); clr.w d6; rts
 * Cycles, check points and flags as the generated function: 34 to 6096 (X of the LSR), 18 + 10 / 8 at 6098, 36 +
 * 10 / 8 (Z and C of the CMP), 12 + 10 / 8 + 12, 22, 14 for 60c2 (its ADDQ's five flags: 6098 is a check point); 12 +
 * 10 / 8 + 12 at 60c6 and 66 for 60d0 and the RTS (X of the second ADDQ, the CLR's N Z V C). */
NH_DEF(00608A, ".text.nf_00608A") {
    if (__builtin_expect(g_a5 != NAT_A5, 0)) NH_NO(00608A);
    NAT_ENTER(NAT_HAND_K_00608A);
    static const uint32_t cps_[2] NAT_TAB = {0x608au, 0x6098u};
    static const uint16_t spans_[2] NAT_TAB = {34, 138};
    static const void *const labs_[2] NAT_TAB = {&&H_608A, &&H_6098};
    uint32_t a1, d2, d3, d4, d5, d6, n_, z_, v_, c_, x_, xpc_, w, t, a;
#define NH_LOAD { a1 = R.a[1]; d2 = R.d[2]; d3 = R.d[3]; d4 = R.d[4]; d5 = R.d[5]; d6 = R.d[6]; n_ = R.n; z_ = R.z; v_ = R.v; c_ = R.c; x_ = R.x; }
#define NH_SPILL { R.a[1] = a1; R.d[2] = d2; R.d[3] = d3; R.d[4] = d4; R.d[6] = d6; R.n = n_; R.z = z_; R.v = v_; R.c = c_; R.x = x_; }
    NH_LOAD
H_608A:
    if (__builtin_expect(g_left <= 34, 0)) NH_X(0x608au);
    g_left -= 34;
    NHWORD(g_d1, R.a[3]); g_a0 = NAT_A5 + 10348u;
    w = d5 & 0xff8u; x_ = (w >> 1) & 1u; NHWORD(g_d0, w >> 2);
H_6098:
    if (__builtin_expect(g_left <= 138, 0)) NH_X(0x6098u);
    a = g_a0 + SX16(g_d0);
    if (__builtin_expect(!NAT_RAMQ(a), 0)) NH_X(0x6098u);
    g_left -= 18;
    d2 = NHW16(a);
    if ((z_ = d2 == 0)) { g_left -= 10; goto H_60C6; }
    a1 = 0x100000u + d2;
    if (__builtin_expect(!NAT_RAMQ(a1 + 44u), 0)) { g_left -= 8; NH_X(0x60a0u); }
    g_left -= 8 + 36;
    NHWORD(d3, NHW16(a1 + 44u));
    w = d5 & 0xffffu; t = d3 & 0xffffu; z_ = w == t; c_ = t > w;
    if (!c_ && !z_) { g_left -= 10; NAT_HAND_PATH(0); }
    else {
        g_left -= 8 + 12;
        w = g_d0 & 0xffffu; t = NHW16(NAT_A5 + 25814u); z_ = w == t; c_ = t > w;
        if (!c_ && !z_) g_left -= 10;
        else { g_left -= 8 + 12; NHW16_W(NAT_A5 + 25814u, w); NAT_HAND_PATH(1); }
        g_left -= 22;
        NHW16_W(a, g_d1); NHWORD(g_d1, d2); NHWORD(d4, d3);
    }
    g_left -= 14;
    w = g_d0 & 0xffffu; t = w + 2u;
    x_ = c_ = t >> 16; t &= 0xffffu; n_ = t >> 15; z_ = t == 0; v_ = (~w & t) >> 15 & 1u;
    NHWORD(g_d0, t);
    goto H_6098;
H_60C6:
    if (__builtin_expect(!NH_A7OK(g_a7), 0)) NH_X(0x60c6u);
    g_left -= 12;
    w = g_d0 & 0xffffu; t = NHW16(NAT_A5 + 25814u); z_ = w == t; c_ = t > w;
    if (!c_ && !z_) g_left -= 10;
    else { g_left -= 8 + 12; NHW16_W(NAT_A5 + 25814u, w); NAT_HAND_PATH(2); }
    g_left -= 66;
    NHW16_W(a, g_d1);
    NHW16_W(NAT_A5 + 11886u, NHW16(NAT_A5 + 11886u) + 1u);
    w = NHW16(NAT_A5 + 25810u); x_ = w == 0xffffu; NHW16_W(NAT_A5 + 25810u, w + 1u);
    d6 &= 0xffff0000u; n_ = 0; z_ = 1; v_ = 0; c_ = 0;
    nat_ret = NHL32(g_a7) & 0xffffffu; g_a7 += 4u;
    NH_SPILL
    NH_OK;
    NH_XRUN(2, NAT_HAND_K_00608A)
#undef NH_LOAD
#undef NH_SPILL
}
#ifdef NAT_HAND_DIFF
/* random depths: the object's (d5) and those of the objects in the list, the highest slot used */
static void nat_hf_00608A(void) {
    R.d[5] = (R.d[5] & 0xffff0000u) | (nat_hand_rnd() & 0xffffu);
    nat_hand_rw(NAT_A5 + 25814u);
    for (uint32_t k = 0; k < 64; k += 2) {
        uint32_t o = NHW16(NAT_A5 + 10348u + k);
        if (o && NAT_RAMQ(0x100000u + o + 44u)) nat_hand_rw(0x100000u + o + 44u);
    }
}
#endif
NAT_HAND_FN_NI(00608A);
#endif

#ifdef NAT_HAND_K_00630E   /* (the generator's: the function resident, nf_00630E_g its generated code) */
/* 0x630e (from 0x60e0, after 0x639a: an object's strips): the d0 + 1 = 25802(a5) strips' shrink and Y words to the
 * VRAM port (a3, 0x3c0002: a long at 0x3c0000, address and data) from the Y of d7's high word, with the vertical
 * zoom 25834(a5) and the horizontal one, the row 15 - (25832(a5) & 15) of the shrink table at 0x6be2 in the P ROM read
 * byte by byte; 25832(a5) = 0xffff: no zoom, 0xfff each. d6 to 12408(a5) or 12418(a5) (59(a4) negative).
 *   630e move.w 25802(a5),d0; move.l #$10000,d4; tst.b 59(a4); bmi 6328
 *   631e move.w 12408(a5),d1; move.w d6,12408(a5); bra 6330
 *   6328 move.w 12418(a5),d1; move.w d6,12418(a5)
 *   6330 lea $6be2(pc),a1; swap d7; add.w d7,d1; addi.w #$8000,d1; swap d1; move.l d1,d3; clr.w d1; move.w d1,d2
 *   6344 cmpi.w #$ffff,25832(a5); beq 6384; move.b 25834(a5),d1; move.b 25832(a5),d2; move.w d2,d3
 *   6356 andi.w #$f,d3; neg.w d3; addi.w #$f,d3; lsl.w #5,d3; adda.w d3,a1; lsr.w #4,d2
 *   6366 move.w d2,d3; sub.b (a1)+,d3; bpl 6370; clr.w d3; bra 6376
 *   6370 move.b d3,-(a7); move.w (a7)+,d3; clr.b d3
 *   6376 or.w d1,d3; move.l d3,-2(a3); add.l d4,d3; dbf d0,6366; rts
 *   6384 move.w #$fff,d3
 *   6388 move.w d3,(a3); nop; dbf d0,6388; rts
 * Cycles, check points and flags as the generated function: 36 to the TST (its N), 10 + 24 or 8 + 34 (N Z V C of the
 * word to 12408(a5), none to 12418(a5)), 56 to the CMPI (X of the ADDI, Z of the CMPI), 10 + 8 or 8 + 86 to the LSR
 * (its X); per strip 12 (X and N of the SUB.B: the byte at a7 - 2 is the MOVE.B's), 10 + 20 or 8 + 14 (the CLR's N
 * Z V C), 28 (the port's long at il - 4, the ADD.L's five flags), 10 / 14 for the DBF; or 12 (the word to the port at
 * il, its N Z V C); 16 for the RTS. */
NH_DEF(00630E, ".text.nf_00630E") {
    if (__builtin_expect(g_a5 != NAT_A5, 0)) NH_NO(00630E);
    NAT_ENTER(NAT_HAND_K_00630E);
    static const uint32_t cps_[3] NAT_TAB = {0x630eu, 0x6366u, 0x6388u};
    static const uint16_t spans_[3] NAT_TAB = {228, 100, 42};
    static const void *const labs_[3] NAT_TAB = {&&H_630E, &&H_6366, &&H_6388};
    uint32_t a1, a3, a4, d2, d3, d4, d6, d7, n_, z_, v_, c_, x_, xpc_, w, t, rts = 0x6390u;
    int32_t il;
#define NH_LOAD { a1 = R.a[1]; a3 = R.a[3]; a4 = R.a[4]; d2 = R.d[2]; d3 = R.d[3]; d4 = R.d[4]; d6 = R.d[6]; d7 = R.d[7]; \
    n_ = R.n; z_ = R.z; v_ = R.v; c_ = R.c; x_ = R.x; }
#define NH_SPILL { R.a[1] = a1; R.d[2] = d2; R.d[3] = d3; R.d[4] = d4; R.d[7] = d7; R.n = n_; R.z = z_; R.v = v_; R.c = c_; R.x = x_; }
    NH_LOAD
H_630E:
    if (__builtin_expect(g_left <= 228, 0)) NH_X(0x630eu);
    if (__builtin_expect(!NAT_RAMQ(a4 + 59u), 0)) NH_X(0x630eu);
    g_left -= 36;
    NHWORD(g_d0, NHW16(NAT_A5 + 25802u)); d4 = 0x10000u;
    if ((n_ = NHB8(a4 + 59u) >> 7)) {
        g_left -= 10 + 24; NAT_HAND_PATH(0);
        NHWORD(g_d1, NHW16(NAT_A5 + 12418u)); NHW16_W(NAT_A5 + 12418u, d6);
    } else {
        g_left -= 8 + 34;
        NHWORD(g_d1, NHW16(NAT_A5 + 12408u)); w = d6 & 0xffffu; NHW16_W(NAT_A5 + 12408u, w);
        n_ = w >> 15; z_ = w == 0; v_ = 0; c_ = 0;
    }
    g_left -= 56;
    a1 = 0x6be2u; d7 = d7 >> 16 | d7 << 16;
    w = (g_d1 + d7) & 0xffffu; x_ = w >> 15; w = (w + 0x8000u) & 0xffffu;
    g_d1 = w << 16 | g_d1 >> 16; d3 = g_d1; g_d1 &= 0xffff0000u; d2 &= 0xffff0000u;
    if ((z_ = NHW16(NAT_A5 + 25832u) == 0xffffu)) { g_left -= 10 + 8; NHWORD(d3, 0xfffu); NAT_HAND_PATH(1); goto H_6388; }
    g_left -= 8 + 86;
    g_d1 |= NHB8(NAT_A5 + 25834u); w = NHB8(NAT_A5 + 25832u); d2 |= w;
    t = (15u - (w & 15u)) << 5; NHWORD(d3, t); a1 += t;
    x_ = (w >> 3) & 1u; NHWORD(d2, w >> 4);
H_6366:
    if (__builtin_expect(g_left <= 100, 0)) NH_X(0x6366u);
    if (__builtin_expect(!NAT_RAMQ(g_a7 - 2u), 0)) NH_X(0x6366u);
    g_left -= 12;
    NHWORD(d3, d2);
    t = NH_R8(a1, g_left + 8, 0x6368u, 0x101u); a1 += 1u;
    w = d3 & 0xffu; x_ = t > w; w = (w - t) & 0xffu; n_ = w >> 7; d3 = (d3 & ~0xffu) | w;
    if (!n_) { g_left -= 10 + 20; NHB8_W(g_a7 - 2u, w); NHWORD(d3, NHW16(g_a7 - 2u) & 0xff00u); }
    else { g_left -= 8 + 14; n_ = 0; z_ = 1; v_ = 0; c_ = 0; d3 &= 0xffff0000u; NAT_HAND_PATH(2); }
    il = g_left; g_left -= 28;
    d3 |= g_d1 & 0xffffu;
    nat_w32(NAT_LP, a3 - 2u, d3, il - 4, 0x6378u, 0x9090505u);
    t = d3 + d4; x_ = c_ = t < d3; v_ = (~(d3 ^ d4) & (d3 ^ t)) >> 31; n_ = t >> 31; z_ = t == 0; d3 = t;
    w = (g_d0 - 1u) & 0xffffu; NHWORD(g_d0, w);
    if (w != 0xffffu) { g_left -= 10; goto H_6366; }
    g_left -= 14;
    rts = 0x6382u;
    goto H_RTS;
H_6388:
    if (__builtin_expect(g_left <= 42, 0)) NH_X(0x6388u);
    il = g_left; g_left -= 12;
    w = d3 & 0xffffu;
    nat_w16(NAT_LP, a3, w, il, 0x6388u, 0x101u);
    n_ = w >> 15; z_ = w == 0; v_ = 0; c_ = 0;
    w = (g_d0 - 1u) & 0xffffu; NHWORD(g_d0, w);
    if (w != 0xffffu) { g_left -= 10; goto H_6388; }
    g_left -= 14;
H_RTS:
    if (__builtin_expect(!NH_A7OK(g_a7), 0)) NH_X(rts);
    g_left -= 16;
    nat_ret = NHL32(g_a7) & 0xffffffu; g_a7 += 4u;
    NH_SPILL
    NH_OK;
    NH_XRUN(3, NAT_HAND_K_00630E)
#undef NH_LOAD
#undef NH_SPILL
}
#ifdef NAT_HAND_DIFF
/* random zoom words (25832(a5): 0xffff no zoom, 25834(a5)), Y (d7) and 59(a4)'s sign; the strip count as it is */
static void nat_hf_00630E(void) {
    nat_hand_rw(NAT_A5 + 25832u); nat_hand_rw(NAT_A5 + 25834u);
    R.d[7] = nat_hand_rnd(); R.d[6] = nat_hand_rnd();
    if (NAT_RAMQ(R.a[4] + 59u)) NHB8_W(R.a[4] + 59u, nat_hand_rnd());
}
#endif
NAT_HAND_FN_NI(00630E);
#endif

#ifdef NAT_HAND_K_0060E0   /* (the generator's: the function resident, nf_0060E0_g its generated code) */
/* 0x60e0 (0x5f24's, per object): bit 0 of 59(a4) set, a3 the VRAM port, a0 the object's sprite list (40(a4)); then
 * 0x6118 for the sprites, and while it leaves bit 0 set 0x639a and 0x630e (the strips), again while bit 5 of
 * 25830(a5) is set; then (6112's BRA) 0x68be's checks of bit 1 of 0x100000 and of 10124(a5): either set goes on at
 * 0x68d0 (its exact run here: no capture reaches it).
 *   60e0 ori.b #1,59(a4); lea $3c0002,a3; movea.l 40(a4),a0
 *   60f0 ori.b #1,59(a4); bsr 6118; btst #0,59(a4); beq 610a; bsr 639a; bsr 630e
 *   610a btst #5,25830(a5); bne 60f0; bra.w 68be
 *   68be btst #1,-32768(a5); bne 68d0; btst #1,10124(a5); bne 68d0; rts
 * Cycles, check points and flags as the generated function: 48 to 60ec, 38 for 60f0 and the BSR (the ORI's N Z V C),
 * 16 + 10 / 8 for each BTST and branch (Z), 18 for each BSR, 10 for the BRA, 16 for the RTS. */
NH_DEF(0060E0, ".text.nf_0060E0") {
    if (__builtin_expect(g_a5 != NAT_A5, 0)) NH_NO(0060E0);
    NAT_ENTER(NAT_HAND_K_0060E0);
    static const uint32_t cps_[7] NAT_TAB = {0x60e0u, 0x60f0u, 0x60fau, 0x6106u, 0x610au, 0x6922u, 0x6a96u};
    static const uint16_t spans_[7] NAT_TAB = {48, 38, 42, 18, 328, 1012, 264};
    static const void *const labs_[7] NAT_TAB = {&&H_60E0, &&H_60F0, &&H_60FA, &&H_6106, &&H_610A, &&H_6922, &&H_6A96};
    uint32_t a4, n_, z_, v_, c_, xpc_, w;
#define NH_LOAD { a4 = R.a[4]; n_ = R.n; z_ = R.z; v_ = R.v; c_ = R.c; }
#define NH_SPILL { R.n = n_; R.z = z_; R.v = v_; R.c = c_; }
    NH_LOAD
H_60E0:
    if (__builtin_expect(g_left <= 48, 0)) NH_X(0x60e0u);
    if (__builtin_expect(!NAT_RAMQ(a4) || !NAT_RAMQ(a4 + 59u), 0)) NH_X(0x60e0u);
    g_left -= 48;
    NHB8_W(a4 + 59u, NHB8(a4 + 59u) | 1u);
    R.a[3] = 0x3c0002u; g_a0 = NHL32(a4 + 40u);
H_60F0:
    if (__builtin_expect(g_left <= 38, 0)) NH_X(0x60f0u);
    if (__builtin_expect(g_a5 != NAT_A5 || !NAT_RAMQ(a4) || !NAT_RAMQ(a4 + 59u) || !NH_A7OK(g_a7 - 4u), 0)) NH_X(0x60f0u);
    g_left -= 38;
    w = NHB8(a4 + 59u) | 1u; NHB8_W(a4 + 59u, w);
    n_ = w >> 7; z_ = 0; v_ = 0; c_ = 0;
    g_a7 -= 4u; NHL32_W(g_a7, 0x60fau);
    NH_CALL(0x60fau, nf_006118, NAT_HAND_K_0060E0);
H_60FA:
    if (__builtin_expect(g_left <= 42, 0)) NH_X(0x60fau);
    if (__builtin_expect(!NAT_RAMQ(a4) || !NAT_RAMQ(a4 + 59u) || !NH_A7OK(g_a7 - 4u), 0)) NH_X(0x60fau);
    g_left -= 16;
    if ((z_ = !(NHB8(a4 + 59u) & 1u))) { g_left -= 10; goto H_610A; }
    g_left -= 8 + 18;
    g_a7 -= 4u; NHL32_W(g_a7, 0x6106u);
    NH_CALL(0x6106u, nf_00639A, NAT_HAND_K_0060E0);
H_6106:
    if (__builtin_expect(g_left <= 18, 0)) NH_X(0x6106u);
    if (__builtin_expect(!NH_A7OK(g_a7 - 4u), 0)) NH_X(0x6106u);
    g_left -= 18;
    g_a7 -= 4u; NHL32_W(g_a7, 0x610au);
    NH_CALL(0x610au, nf_00630E, NAT_HAND_K_0060E0);
H_610A:
    if (__builtin_expect(g_left <= 328, 0)) NH_X(0x610au);
    if (__builtin_expect(g_a5 != NAT_A5 || !NH_A7OK(g_a7), 0)) NH_X(0x610au);
    g_left -= 16;
    if (!(z_ = !(NHB8(NAT_A5 + 25830u) & 0x20u))) { g_left -= 10; goto H_60F0; }
    g_left -= 8 + 10 + 16;
    if (!(z_ = !(NHB8(0x100000u) & 2u))) { g_left -= 10; NH_X(0x68d0u); }
    g_left -= 8 + 16;
    if (!(z_ = !(NHB8(NAT_A5 + 10124u) & 2u))) { g_left -= 10; NH_X(0x68d0u); }
    g_left -= 8 + 16;
    nat_ret = NHL32(g_a7) & 0xffffffu; g_a7 += 4u;
    NH_SPILL
    NH_OK;
H_6922: NH_X(0x6922u);
H_6A96: NH_X(0x6a96u);
    NH_XRUN(7, NAT_HAND_K_0060E0)
#undef NH_LOAD
#undef NH_SPILL
}
#define nat_hf_0060E0 0
NAT_HAND_FN_NI(0060E0);
#endif

#ifdef NAT_HAND_K_006118   /* (the generator's: the function resident, nf_006118_g its generated code) */
/* 0x6118 (0x60e0's, per object): the next sprite of the object's list (a0: its long to 25826(a5), its word to d6 and
 * 25830(a5), the flip bits to 25838(a5)), its frame (60(a4)'s table at (d6 & 0x3ff) * 4: the frame's bytes to 25788,
 * 25791, 25793 and 25803(a5), its height in tiles to 25794 / 25796 / 25804(a5) and in pixels to 25798 / 25800(a5),
 * shrunk by the vertical zoom 25834(a5): 25796 and 25797(a5) from the MULU and the DIVU); the screen's Y (59(a4) clear:
 * 11888(a5) and the words at 12402-12408(a5), else 12144(a5) and 12412-12418(a5)) and X: off screen or no frame
 * (tst.w (a6) zero), on to 0x6392; else the sprite's SCB3 long (Y, height) to the VRAM port (-2(a3)) and its SCB2 word
 * (zoom) with 0x40 for the d0 + 1 strips after it to the table at a2 + 2 * d6.
 *   6118 clr.b 25838(a5); move.l (a0)+,25826(a5); clr.b 25837(a5); move.w (a0)+,d6; move.w d6,25830(a5); move.w d6,d0
 *   612c bpl 6134; move.b #1,25838(a5)
 *   6134 add.w d0,d0; bpl 613e; ori.b #2,25838(a5)
 *   613e andi.w #$3ff,d6; movea.l 60(a4),a6; add.w d6,d6; add.w d6,d6; movea.l 0(a6,d6.w),a6; move.b (a6)+,25788(a5)
 *   6152 move.b (a6)+,25791(a5); tst.w (a6); beq.w 6392; move.b (a6),25793(a5); move.b (a6)+,25803(a5)
 *   6164 subq.w #1,25802(a5); clr.w d0; move.w d0,25796(a5); move.b (a6)+,d0; move.w d0,25794(a5); move.b d0,25796(a5)
 *   6178 move.w d0,25804(a5); subq.w #1,25804(a5); move.w d0,d1; add.w d1,d1; move.w d1,25798(a5); lsl.w #3,d1
 *   618a move.w d1,25800(a5); move.w #$ff,d2; sub.b 25834(a5),d2; beq 61c6; mulu.w d0,d2; lsr.w #4,d2; sub.w d2,d1
 *   619e move.w d1,d2; andi.w #$f,d2; move.w #$10,d0; sub.w d2,d0; move.b 25834(a5),d2; lsr.w #4,d2; beq 61b4
 *   61b2 divu.w d2,d0
 *   61b4 addi.w #$f,d1; andi.w #$1f0,d1; lsr.w #4,d1; move.b d1,25796(a5); move.b d0,25797(a5)
 *   61c6 tst.b 59(a4); bmi 61e2
 *   61cc lea 11888(a5),a2; move.w 12404(a5),d0; move.w d0,d6; swap d6; move.w 12408(a5),d6; move.w 12402(a5),d7
 *   61e0 bra 61f6
 *   61e2 lea 12144(a5),a2; move.w 12414(a5),d0; move.w d0,d6; swap d6; move.w 12418(a5),d6; move.w 12412(a5),d7
 *   61f6 move.w d7,d1; swap d7; move.w d1,d7; lsr.w #6,d7; sub.w d6,d0; sub.w 25792(a5),d0; bmi.w 6392
 *   6208 move.w 25800(a5),d0; neg.w d0; add.w 38(a4),d0; cmpi.w #$ff40,d0; ble.w 6392; cmpi.w #$160,d0; bgt.w 6392
 *   6222 move.b 49(a4),d2; move.b 25838(a5),d1; eor.b d1,d2; move.b d2,25836(a5); move.w 25792(a5),d1; lsl.w #4,d1
 *   6236 neg.w d1; move.w d1,25782(a5); andi.w #1,d2; beq 6248; sub.w 25826(a5),d1; bra 624c
 *   6248 move.w 25826(a5),d1
 *   624c moveq #0,d4; move.w d1,d5; bpl 6256; neg.w d1; moveq #1,d4
 *   6256 move.w #$ff,d0; sub.b 25832(a5),d0; beq 627a; move.b d1,-(a7); move.w (a7)+,d1; clr.b d1
 *   6266 cmpi.w #$f0,d0; bls 6270; move.w #$f0,d0
 *   6270 mulu.w d1,d0; swap d0; tst.w d4; beq 627a; neg.w d0
 *   627a add.w 36(a4),d5; sub.w d0,d5; cmp.w 25782(a5),d5; ble.w 6392; cmpi.w #$140,d5; bgt.w 6392
 *   6290 lsl.w #7,d5; swap d5; move.w d7,d5; add.w d6,d5; addi.w #$8400,d5; swap d5; move.l d5,-2(a3)
 *   62a2 btst #1,25836(a5); beq 62b4; move.w 25800(a5),d1; add.w 25828(a5),d1; bra 62ba
 *   62b4 move.w 25828(a5),d1; neg.w d1
 *   62ba moveq #0,d4; move.w d1,d5; bpl 62c4; neg.w d1; moveq #1,d4
 *   62c4 move.b d1,-(a7); move.w (a7)+,d1; clr.b d1; move.l #$ff,d0; sub.b 25834(a5),d0; addq.b #1,d0; beq 62e2
 *   62d8 mulu.w d1,d0; swap d0; tst.w d4; beq 62e2; neg.w d0
 *   62e2 move.w d5,d1; sub.w 38(a4),d1; sub.w d0,d1; subq.w #1,d1; lsl.w #7,d1; move.b 25796(a5),d2; move.w d6,d5
 *   62f4 add.w d5,d5; adda.w d5,a2; or.b d2,d1; move.w d1,(a2)+; move.w 25792(a5),d0; subq.w #2,d0; bmi 630c
 *   6304 move.w #$40,(a2)+; dbf d0,6304
 *   630c rts
 * Cycles, check points, flags (only those the generated function computes) and the reads' il, ipc and acc as the
 * generated function (the MOVE.W #$40's N Z V C too); the frame's bytes and the list's words are read at run time (NH_R*). The hand path takes the
 * calls with a4 + 0..63 in work RAM and a7 - 2..a7 + 3 (the MOVE.B's byte and the RTS) too. */
NH_DEF(006118, ".text.nf_006118") {
    uint32_t a4 = R.a[4];
    if (__builtin_expect(g_a5 != NAT_A5 || !NAT_RAMQ(a4) || !NAT_RAMQ(a4 + 63u) || !NAT_RAMQ(g_a7 - 2u) || !NH_A7OK(g_a7), 0))
        NH_NO(006118);
    NAT_ENTER(NAT_HAND_K_006118);
    static const uint32_t cps_[2] NAT_TAB = {0x6118u, 0x6304u};
    static const uint16_t spans_[2] NAT_TAB = {1758, 42};
    static const void *const labs_[2] NAT_TAB = {&&H_6118, &&H_6304};
    uint32_t a2, a6, d2, d4, d5, d6, d7, n_, z_, v_, c_, x_, xpc_, w, t, b, d, r;
#define NH_LOAD { a2 = R.a[2]; a4 = R.a[4]; a6 = R.a[6]; d2 = R.d[2]; d4 = R.d[4]; d5 = R.d[5]; d6 = R.d[6]; d7 = R.d[7]; \
    n_ = R.n; z_ = R.z; v_ = R.v; c_ = R.c; x_ = R.x; }
#define NH_SPILL { R.a[2] = a2; R.a[6] = a6; R.d[2] = d2; R.d[4] = d4; R.d[5] = d5; R.d[6] = d6; R.d[7] = d7; \
    R.n = n_; R.z = z_; R.v = v_; R.c = c_; R.x = x_; }
#define NH_TAIL { g_left -= 10; NH_SPILL nf_006392(); NH_OK; }
    NH_LOAD
H_6118:
    if (__builtin_expect(g_left <= 1758, 0)) NH_X(0x6118u);
    g_left -= 80;
    NHB8_W(NAT_A5 + 25838u, 0u);
    t = NH_R32(g_a0, g_left + 64, 0x611cu, 0x5050101u); g_a0 += 4u; NHL32_W(NAT_A5 + 25826u, t);
    NHB8_W(NAT_A5 + 25837u, 0u);
    w = NH_R16(g_a0, g_left + 24, 0x6124u, 0x101u); g_a0 += 2u; NHWORD(d6, w);
    NHW16_W(NAT_A5 + 25830u, w); NHWORD(g_d0, w); n_ = w >> 15;
    if (!n_) g_left -= 10; else { g_left -= 8 + 16; NHB8_W(NAT_A5 + 25838u, 1u); NAT_HAND_PATH(0); }
    g_left -= 4; w = (g_d0 << 1) & 0xffffu; NHWORD(g_d0, w); n_ = w >> 15;
    if (!n_) g_left -= 10; else { g_left -= 8 + 20; NHB8_W(NAT_A5 + 25838u, NHB8(NAT_A5 + 25838u) | 2u); NAT_HAND_PATH(1); }
    g_left -= 90;
    a6 = NHL32(a4 + 60u);
    w = (d6 & 0x3ffu) << 1; t = w << 1; x_ = t >> 16; w = t & 0xffffu; NHWORD(d6, w);
    a6 = NH_R32(a6 + SX16(w), g_left + 58, 0x614au, 0xb0b0707u);
    NHB8_W(NAT_A5 + 25788u, NH_R8(a6, g_left + 40, 0x614eu, 0x101u)); a6 += 1u;
    NHB8_W(NAT_A5 + 25791u, NH_R8(a6, g_left + 24, 0x6152u, 0x101u)); a6 += 1u;
    if ((z_ = NH_R16(a6, g_left + 8, 0x6156u, 0x101u) == 0)) { NAT_HAND_PATH(2); NH_TAIL }
    g_left -= 12 + 188;
    NHB8_W(NAT_A5 + 25793u, NH_R8(a6, g_left + 188, 0x615cu, 0x101u));
    NHB8_W(NAT_A5 + 25803u, NH_R8(a6, g_left + 172, 0x6160u, 0x101u)); a6 += 1u;
    NHW16_W(NAT_A5 + 25802u, NHW16(NAT_A5 + 25802u) - 1u);
    NHW16_W(NAT_A5 + 25796u, 0u);
    t = NH_R8(a6, g_left + 124, 0x616eu, 0x101u); a6 += 1u; g_d0 = (g_d0 & 0xffff0000u) | t;
    NHW16_W(NAT_A5 + 25794u, t); NHB8_W(NAT_A5 + 25796u, t); NHW16_W(NAT_A5 + 25804u, t - 1u);
    w = t << 1; NHW16_W(NAT_A5 + 25798u, w); w = (w << 3) & 0xffffu; NHWORD(g_d1, w); NHW16_W(NAT_A5 + 25800u, w);
    b = NHB8(NAT_A5 + 25834u); r = (0xffu - b) & 0xffu; x_ = 0; z_ = r == 0; NHWORD(d2, r);
    if (z_) { g_left -= 10; goto H_61C6; }
    NAT_HAND_PATH(3);
    g_left -= 8 + 106 + nh_mulu_cyc(g_d0);
    d2 = (g_d0 & 0xffffu) * r;
    w = (g_d1 - ((d2 & 0xffffu) >> 4)) & 0xffffu; NHWORD(g_d1, w);
    NHWORD(d2, w & 0xfu); NHWORD(g_d0, (0x10u - (w & 0xfu)) & 0xffffu);
    w = b; x_ = c_ = (w >> 3) & 1u; w >>= 4; n_ = 0; z_ = w == 0; v_ = 0; NHWORD(d2, w);
    if (z_) g_left -= 10;
    else {
        g_left -= 8;
        g_left -= cyc_divu(g_d0, w);
        { uint32_t q = g_d0 / w, rm = g_d0 % w;
          if (q > 0xffffu) { v_ = 1; n_ = 1; c_ = 0; }
          else { g_d0 = rm << 16 | q; n_ = (q >> 15) & 1u; z_ = q == 0; v_ = 0; c_ = 0; } }
        NAT_HAND_PATH(4);
    }
    g_left -= 54;
    w = ((g_d1 + 0xfu) & 0x1f0u); x_ = (w >> 3) & 1u; w >>= 4; NHWORD(g_d1, w);
    NHB8_W(NAT_A5 + 25796u, w); NHB8_W(NAT_A5 + 25797u, g_d0);
H_61C6:
    g_left -= 12;
    if ((n_ = NHB8(a4 + 59u) >> 7)) {
        g_left -= 10 + 52; NAT_HAND_PATH(5);
        a2 = NAT_A5 + 12144u; w = NHW16(NAT_A5 + 12414u); NHWORD(g_d0, w);
        d6 = w << 16 | NHW16(NAT_A5 + 12418u); NHWORD(d7, NHW16(NAT_A5 + 12412u));
    } else {
        g_left -= 8 + 62;
        a2 = NAT_A5 + 11888u; w = NHW16(NAT_A5 + 12404u); NHWORD(g_d0, w);
        d6 = w << 16 | NHW16(NAT_A5 + 12408u); w = NHW16(NAT_A5 + 12402u); NHWORD(d7, w);
        n_ = w >> 15; z_ = w == 0; v_ = 0; c_ = 0;
    }
    g_left -= 46;
    w = d7 & 0xffffu; NHWORD(g_d1, w); d7 = w << 16 | w >> 6;
    d = (g_d0 - d6) & 0xffffu; t = NHW16(NAT_A5 + 25792u); r = (d - t) & 0xffffu; x_ = t > d; n_ = r >> 15; NHWORD(g_d0, r);
    if (n_) { NAT_HAND_PATH(6); NH_TAIL }
    g_left -= 12 + 36;
    d = (0u - NHW16(NAT_A5 + 25800u)) & 0xffffu; t = d + NHW16(a4 + 38u); x_ = (t >> 16) & 1u; d = t & 0xffffu; NHWORD(g_d0, d);
    r = (d - 0xff40u) & 0xffffu; n_ = r >> 15; z_ = r == 0; v_ = ((d ^ 0xff40u) & (d ^ r)) >> 15 & 1u;
    if (z_ || n_ != v_) { NAT_HAND_PATH(6); NH_TAIL }
    g_left -= 12 + 8;
    r = (d - 0x160u) & 0xffffu; n_ = r >> 15; z_ = r == 0; v_ = ((d ^ 0x160u) & (d ^ r)) >> 15 & 1u;
    if (!z_ && n_ == v_) { NAT_HAND_PATH(6); NH_TAIL }
    g_left -= 12 + 90;
    b = NHB8(a4 + 49u) ^ NHB8(NAT_A5 + 25838u); g_d1 = (g_d1 & ~0xffu) | NHB8(NAT_A5 + 25838u);
    NHB8_W(NAT_A5 + 25836u, b);
    w = (0u - (NHW16(NAT_A5 + 25792u) << 4)) & 0xffffu; NHWORD(g_d1, w); NHW16_W(NAT_A5 + 25782u, w);
    NHWORD(d2, b & 1u);
    if ((z_ = !(b & 1u))) { g_left -= 10 + 12; NHWORD(g_d1, NHW16(NAT_A5 + 25826u)); }
    else {
        g_left -= 8 + 22; NAT_HAND_PATH(7);
        d = w; t = NHW16(NAT_A5 + 25826u); r = (d - t) & 0xffffu;
        x_ = c_ = t > d; n_ = r >> 15; z_ = r == 0; v_ = ((d ^ t) & (d ^ r)) >> 15 & 1u; NHWORD(g_d1, r);
    }
    g_left -= 8;
    d4 = 0; w = g_d1 & 0xffffu; NHWORD(d5, w);
    if (!(n_ = w >> 15)) g_left -= 10; else { g_left -= 8 + 8; NHWORD(g_d1, 0u - w); d4 = 1; }
    g_left -= 20;
    r = (0xffu - NHB8(NAT_A5 + 25832u)) & 0xffu; NHWORD(g_d0, r);
    if (!(z_ = r == 0)) {
        g_left -= 8 + 28; NAT_HAND_PATH(8);
        NHB8_W(g_a7 - 2u, g_d1); NHWORD(g_d1, NHW16(g_a7 - 2u) & 0xff00u);
        z_ = r == 0xf0u; c_ = 0xf0u > r;
        if (c_ || z_) g_left -= 10; else { g_left -= 8 + 8; NHWORD(g_d0, 0xf0u); }
        g_left -= 46 + nh_mulu_cyc(g_d1);
        t = (g_d1 & 0xffffu) * (g_d0 & 0xffffu); g_d0 = t >> 16 | t << 16;
        if ((z_ = (d4 & 0xffffu) == 0)) g_left -= 10; else { g_left -= 8 + 4; NHWORD(g_d0, 0u - g_d0); }
    } else g_left -= 10;
    g_left -= 28;
    d = (d5 + NHW16(a4 + 36u)) & 0xffffu; t = g_d0 & 0xffffu; x_ = t > d; d = (d - t) & 0xffffu; NHWORD(d5, d);
    t = NHW16(NAT_A5 + 25782u); r = (d - t) & 0xffffu; n_ = r >> 15; z_ = r == 0; v_ = ((d ^ t) & (d ^ r)) >> 15 & 1u;
    if (z_ || n_ != v_) { NAT_HAND_PATH(9); NH_TAIL }
    g_left -= 12 + 8;
    r = (d - 0x140u) & 0xffffu; n_ = r >> 15; z_ = r == 0; v_ = ((d ^ 0x140u) & (d ^ r)) >> 15 & 1u;
    if (!z_ && n_ == v_) { NAT_HAND_PATH(9); NH_TAIL }
    g_left -= 12 + 76;
    w = ((d7 + d6 + 0x8400u) & 0xffffu) << 16 | ((d << 7) & 0xffffu); d5 = w;
    nat_w32(NAT_LP, R.a[3] - 2u, w, g_left + 32, 0x629eu, 0x9090505u);
    if ((z_ = !(NHB8(NAT_A5 + 25836u) & 2u))) { g_left -= 10 + 16; NHWORD(g_d1, 0u - NHW16(NAT_A5 + 25828u)); }
    else {
        g_left -= 8 + 34; NAT_HAND_PATH(10);
        d = NHW16(NAT_A5 + 25800u); t = NHW16(NAT_A5 + 25828u); r = d + t;
        x_ = c_ = r >> 16; r &= 0xffffu; n_ = r >> 15; z_ = r == 0; v_ = (~(d ^ t) & (d ^ r)) >> 15 & 1u; NHWORD(g_d1, r);
    }
    g_left -= 8;
    d4 = 0; w = g_d1 & 0xffffu; NHWORD(d5, w);
    if (!(n_ = w >> 15)) g_left -= 10; else { g_left -= 8 + 8; NHWORD(g_d1, 0u - w); d4 = 1; }
    g_left -= 48;
    NHB8_W(g_a7 - 2u, g_d1); NHWORD(g_d1, NHW16(g_a7 - 2u) & 0xff00u);
    r = (0xffu - NHB8(NAT_A5 + 25834u) + 1u) & 0xffu; g_d0 = r;
    if (!(z_ = r == 0)) {
        g_left -= 8 + 46 + nh_mulu_cyc(g_d1); NAT_HAND_PATH(11);
        t = (g_d1 & 0xffffu) * r; g_d0 = t >> 16 | t << 16;
        if ((z_ = (d4 & 0xffffu) == 0)) g_left -= 10; else { g_left -= 8 + 4; NHWORD(g_d0, 0u - g_d0); }
    } else g_left -= 10;
    t = a2 + SX16((d6 << 1) & 0xffffu);
    if (__builtin_expect(!NAT_RAMQ(t), 0)) NH_X(0x62e2u);
    g_left -= 100;
    w = ((((d5 - NHW16(a4 + 38u) - g_d0 - 1u) & 0xffffu) << 7) & 0xffffu) | NHB8(NAT_A5 + 25796u);
    d2 = (d2 & ~0xffu) | NHB8(NAT_A5 + 25796u); NHWORD(g_d1, w); NHWORD(d5, d6 << 1);
    a2 = t; NHW16_W(a2, w); a2 += 2u;
    d = NHW16(NAT_A5 + 25792u); r = (d - 2u) & 0xffffu;
    x_ = c_ = 2u > d; n_ = r >> 15; z_ = r == 0; v_ = ((d ^ 2u) & (d ^ r)) >> 15 & 1u; NHWORD(g_d0, r);
    if (n_) { g_left -= 10; goto H_630C; }
    g_left -= 8;
H_6304:
    if (__builtin_expect(g_left <= 42, 0)) NH_X(0x6304u);
    if (__builtin_expect(!NAT_RAMQ(a2), 0)) NH_X(0x6304u);
    g_left -= 12;
    NHW16_W(a2, 0x40u); a2 += 2u; n_ = 0; z_ = 0; v_ = 0; c_ = 0;
    w = (g_d0 - 1u) & 0xffffu; NHWORD(g_d0, w);
    if (w != 0xffffu) { g_left -= 10; goto H_6304; }
    g_left -= 14;
H_630C:
    if (__builtin_expect(!NH_A7OK(g_a7), 0)) NH_X(0x630cu);
    g_left -= 16;
    nat_ret = NHL32(g_a7) & 0xffffffu; g_a7 += 4u;
    NH_SPILL
    NH_OK;
    NH_XRUN(2, NAT_HAND_K_006118)
#undef NH_LOAD
#undef NH_SPILL
#undef NH_TAIL
}
#ifdef NAT_HAND_DIFF
/* random zooms (25832 and 25834(a5)), screen positions (36 and 38(a4)), camera words and flip bits */
static void nat_hf_006118(void) {
    nat_hand_rw(NAT_A5 + 25832u); nat_hand_rw(NAT_A5 + 25834u);
    if (NAT_RAMQ(R.a[4]) && NAT_RAMQ(R.a[4] + 63u)) { nat_hand_rw(R.a[4] + 36u); nat_hand_rw(R.a[4] + 38u); NHB8_W(R.a[4] + 49u, nat_hand_rnd()); NHB8_W(R.a[4] + 59u, nat_hand_rnd()); }
    for (uint32_t a = 12402u; a <= 12418u; a += 2u) nat_hand_rw(NAT_A5 + a);
    nat_hand_rw(NAT_A5 + 25792u); nat_hand_rw(NAT_A5 + 25800u); nat_hand_rw(NAT_A5 + 25828u);
}
#endif
NAT_HAND_FN_NI(006118);
#endif

#ifdef NAT_HAND_K_00639A   /* (the generator's: the function resident, nf_00639A_g its generated code) */
/* 0x639a (0x60e0's, per object, after 0x6118: the object's sprite strips to VRAM through the port at a3, 0x3c0002):
 * one of the routines in the table at 0x63a8 (P ROM, read at run time) by 25790(a5). By hand the two the fights take
 * most, 0x644a and 0x67ae, and the end both share, 0x687a; any other entry runs the generated function from the start
 * (nothing changed yet: the table read is the P ROM's, no time).
 *   639a move.w 25790(a5),d0; add.w d0,d0; add.w d0,d0; movea.l $63a8(pc,d0.w),a1; jmp (a1)
 *   644a bsr 6816; move.l (a6)+,25784(a5); move.w 25802(a5),d0; add.w d0,d6; addq.w #1,d6; move.l d6,d2; swap d2
 *   645e cmp.w d2,d6; bgt 6392; move.w 25784(a5),d2; lsl.b #4,d2; or.b d2,d5
 *   646c move.w 25806(a5),d2; move.w 2(a1),d4; add.w d4,25806(a5); move.b (a6)+,d4; move.w 25804(a5),d1
 *   647e add.b d4,d4; bcc 64a6; move.w d2,-2(a3); add.w (a1),d2; move.w 25786(a5),(a3); addq.w #1,25786(a5)
 *   6490 bcs 649a; move.w d5,(a3); dbf d1,647e; bra 64b8
 *   649a move.w d5,(a3); addi.w #$10,d5; dbf d1,647e; bra 64b8
 *   64a6 move.w d2,-2(a3); add.w (a1),d2; move.w #0,(a3); move.w #0,(a3); dbf d1,647e
 *   64b8 dbf d0,646c; bra 687a
 *   67ae bsr 6816; move.w 25792(a5),d0; add.w d0,d6; move.l d6,d2; swap d2; cmp.w d2,d6; bgt 6392
 *   67c2 move.l a2,-(a7); lea 2(a6,d0.w),a2; swap d3; move.w (a6)+,d3; or.b d3,d5; subq.w #1,d0
 *   67d0 move.w 25806(a5),d2; move.w 2(a1),d4; add.w d4,25806(a5); move.b (a6)+,d4; move.w 25804(a5),d1
 *   67e2 add.b d4,d4; bcc 67f8; move.w d2,-2(a3); move.b (a2)+,d3; move.w d3,(a3); add.w (a1),d2; move.w d5,(a3)
 *   67f2 dbf d1,67e2; bra 680a
 *   67f8 move.w d2,-2(a3); add.w (a1),d2; move.w #0,(a3); move.w #0,(a3); dbf d1,67e2
 *   680a dbf d0,67d0; swap d3; movea.l (a7)+,a2; bra 687a
 *   687a cmpi.b #$ff,25834(a5); beq 68a8; move.w 25802(a5),d0
 *   6886 move.w 25808(a5),-2(a3); addi.w #$40,25808(a5); moveq #0,d2; move.b 25797(a5),d2
 *   6898 move.w #0,(a3); move.w #0,(a3); dbf d2,6898; dbf d0,6886
 *   68a8 rts
 * Cycles, check points (the generated function's own at 644a, 644e, 646c, 647e, 67ae, 67b2, 67d0, 67e2, 6886 and
 * 6898: an exact run from any of them stops at the next one the paths reach; the entry's, 639a, as NH_NO), flags (only those the generated function computes)
 * and every bus access's il, ipc and acc as the generated function; the port writes and the reads through a1, a2 and
 * a6 go through nat_w16 / NH_R*, as there. Guards: A5 at 0x108000 at the entry and after the BSR, A7's longs in work
 * RAM (the BSR's, 67c2's and the RTS's). */
NH_DEF(00639A, ".text.unlikely.nf_00639A") {
    if (__builtin_expect(g_a5 != NAT_A5 || g_left <= 46, 0)) NH_NO(00639A);
    uint32_t w0 = NHW16(NAT_A5 + 25790u), w1 = (w0 + w0) & 0xffffu, w2 = (w1 + w1) & 0xffffu;
    /* the table's long, read where the P ROM is (nat_rq16, the read nat_r32_bus makes there) before anything else: an
     * entry not done by hand goes to the generated function with no bus access made (a nested comparison of the
     * caller compares the accesses in order); then the generated function's access, with its il and ipc */
    uint32_t ta_ = (0x63a8u + SX16(w2)) & 0xffffffu, th_, tl_;
    if (!nat_rq16(ta_, &th_) || !nat_rq16(ta_ + 2u, &tl_)) NH_NO(00639A);
    uint32_t tgt = th_ << 16 | tl_;
    if ((tgt & 0xffffffu) != 0x644au && (tgt & 0xffffffu) != 0x67aeu) NH_NO(00639A);
    g_left -= 46;
#ifdef NAT_HAND_DIFF
    tgt = NH_R32(ta_, g_left + 26, 0x63a2u, 0x0u);
#endif
    NAT_ENTER(NAT_HAND_K_00639A);
    static const uint32_t cps_[10] NAT_TAB = {0x644au, 0x644eu, 0x646cu, 0x647eu, 0x67aeu, 0x67b2u, 0x67d0u, 0x67e2u, 0x6886u, 0x6898u};
    static const uint16_t spans_[10] NAT_TAB = {18, 98, 60, 180, 18, 84, 60, 162, 56, 68};
    static const void *const labs_[10] NAT_TAB = {&&H_644A, &&H_644E, &&H_646C, &&H_647E, &&H_67AE, &&H_67B2, &&H_67D0, &&H_67E2, &&H_6886, &&H_6898};
    uint32_t a1, a2, a3, a6, d2, d3, d4, d5, d6, n_, z_, v_, c_, x_, xpc_, w, t;
#define NH_LOAD { a1 = R.a[1]; a2 = R.a[2]; a3 = R.a[3]; a6 = R.a[6]; d2 = R.d[2]; d3 = R.d[3]; d4 = R.d[4]; d5 = R.d[5]; d6 = R.d[6]; \
    n_ = R.n; z_ = R.z; v_ = R.v; c_ = R.c; x_ = R.x; }
#define NH_SPILL { R.a[1] = a1; R.a[2] = a2; R.a[6] = a6; R.d[2] = d2; R.d[3] = d3; R.d[4] = d4; R.d[5] = d5; R.d[6] = d6; \
    R.n = n_; R.z = z_; R.v = v_; R.c = c_; R.x = x_; }
#define NH_TAIL { g_left -= 10; NH_SPILL nf_006392(); NH_OK; }
    NH_LOAD
    NHWORD(g_d0, w2); (void)nfl_add(w1, w1, 0xffffu, 0x8000u, 31);
    a1 = tgt;
    if ((tgt & 0xffffffu) == 0x67aeu) goto H_67AE;
    goto H_644A;
H_644A:
    if (__builtin_expect(g_left <= 18, 0)) NH_X(0x644au);
    if (__builtin_expect(!NH_A7OK(g_a7 - 4u), 0)) NH_X(0x644au);
    g_left -= 18;
    g_a7 -= 4u; NHL32_W(g_a7, 0x644eu);
    NH_CALL(0x644eu, nf_006816, NAT_HAND_K_00639A);
H_644E:
    if (__builtin_expect(g_left <= 98, 0)) NH_X(0x644eu);
    if (__builtin_expect(g_a5 != NAT_A5, 0)) NH_X(0x644eu);
    g_left -= 56;
    t = NH_R32(a6, g_left + 56, 0x644eu, 0x5050101u); a6 += 4u; NHL32_W(NAT_A5 + 25784u, t);
    NHWORD(g_d0, NHW16(NAT_A5 + 25802u));
    w = (d6 + g_d0) & 0xffffu; NHWORD(d6, nfl_add(w, 1u, 0xffffu, 0x8000u, 16));
    d2 = d6 >> 16 | d6 << 16;
    nfl_cmp(d6 & 0xffffu, d2 & 0xffffu, 0xffffu, 0x8000u, 14);
    if (!z_ && n_ == v_) { NAT_HAND_PATH(0); NH_TAIL }
    g_left -= 12 + 30;
    NHWORD(d2, NHW16(NAT_A5 + 25784u));
    w = nfl_lsl(d2 & 0xffu, 4u, 0xffu, 0x80u, 16); d2 = (d2 & ~0xffu) | w;
    d5 |= w;
H_646C:
    if (__builtin_expect(g_left <= 60, 0)) NH_X(0x646cu);
    g_left -= 60;
    NHWORD(d2, NHW16(NAT_A5 + 25806u));
    NHWORD(d4, NH_R16(a1 + 2u, g_left + 48, 0x6470u, 0x505u));
    NHW16_W(NAT_A5 + 25806u, NHW16(NAT_A5 + 25806u) + d4);
    d4 = (d4 & ~0xffu) | NH_R8(a6, g_left + 20, 0x6478u, 0x101u); a6 += 1u;
    NHWORD(g_d1, NHW16(NAT_A5 + 25804u));
H_647E:
    if (__builtin_expect(g_left <= 180, 0)) NH_X(0x647eu);
    g_left -= 4;
    w = nfl_add(d4 & 0xffu, d4 & 0xffu, 0xffu, 0x80u, 1); d4 = (d4 & ~0xffu) | w;
    if (!c_) { g_left -= 10; goto H_64A6; }
    g_left -= 8 + 52;
    nat_w16(NAT_LP, a3 - 2u, d2 & 0xffffu, g_left + 52, 0x6482u, 0x505u);
    NHWORD(d2, d2 + NH_R16(a1, g_left + 40, 0x6486u, 0x101u));
    nat_w16(NAT_LP, a3, NHW16(NAT_A5 + 25786u), g_left + 32, 0x6488u | 1u << 24, 0x909u);
    NHW16_W(NAT_A5 + 25786u, nfl_add(NHW16(NAT_A5 + 25786u), 1u, 0xffffu, 0x8000u, 17));
    if (c_) {
        g_left -= 10 + 16; NAT_HAND_PATH(1);
        nat_w16(NAT_LP, a3, d5 & 0xffffu, g_left + 16, 0x649au, 0x101u);
        NHWORD(d5, nfl_add(d5 & 0xffffu, 0x10u, 0xffffu, 0x8000u, 31));
    } else {
        g_left -= 8 + 8;
        nat_w16(NAT_LP, a3, nfl_logic(d5 & 0xffffu, 0xffffu, 0x8000u, 15), g_left + 8, 0x6492u, 0x101u);
    }
    w = (g_d1 - 1u) & 0xffffu; NHWORD(g_d1, w);
    if (w != 0xffffu) { g_left -= 10; goto H_647E; }
    g_left -= 14 + 10;
    goto H_64B8;
H_64A6:
    g_left -= 44; NAT_HAND_PATH(2);
    nat_w16(NAT_LP, a3 - 2u, d2 & 0xffffu, g_left + 44, 0x64a6u, 0x505u);
    NHWORD(d2, nfl_add(d2 & 0xffffu, NH_R16(a1, g_left + 32, 0x64aau, 0x101u), 0xffffu, 0x8000u, 16));
    nat_w16(NAT_LP, a3, 0u, g_left + 24, 0x64acu, 0x505u);
    n_ = 0; z_ = 1; v_ = 0; c_ = 0;
    nat_w16(NAT_LP, a3, 0u, g_left + 12, 0x64b0u, 0x505u);
    w = (g_d1 - 1u) & 0xffffu; NHWORD(g_d1, w);
    if (w != 0xffffu) { g_left -= 10; goto H_647E; }
    g_left -= 14;
H_64B8:
    w = (g_d0 - 1u) & 0xffffu; NHWORD(g_d0, w);
    if (w != 0xffffu) { g_left -= 10; goto H_646C; }
    g_left -= 14 + 10;
    goto H_687A;
H_67AE:
    if (__builtin_expect(g_left <= 18, 0)) NH_X(0x67aeu);
    if (__builtin_expect(!NH_A7OK(g_a7 - 4u), 0)) NH_X(0x67aeu);
    g_left -= 18; NAT_HAND_PATH(3);
    g_a7 -= 4u; NHL32_W(g_a7, 0x67b2u);
    NH_CALL(0x67b2u, nf_006816, NAT_HAND_K_00639A);
H_67B2:
    if (__builtin_expect(g_left <= 84, 0)) NH_X(0x67b2u);
    if (__builtin_expect(g_a5 != NAT_A5 || !NH_A7OK(g_a7 - 4u), 0)) NH_X(0x67b2u);
    g_left -= 28;
    NHWORD(g_d0, NHW16(NAT_A5 + 25792u));
    NHWORD(d6, nfl_add(d6 & 0xffffu, g_d0 & 0xffffu, 0xffffu, 0x8000u, 16));
    d2 = d6 >> 16 | d6 << 16;
    nfl_cmp(d6 & 0xffffu, d2 & 0xffffu, 0xffffu, 0x8000u, 14);
    if (!z_ && n_ == v_) { NAT_HAND_PATH(4); NH_TAIL }
    g_left -= 12 + 44;
    g_a7 -= 4u; NHL32_W(g_a7, a2);
    a2 = a6 + 2u + SX16(g_d0);
    d3 = d3 >> 16 | d3 << 16;
    NHWORD(d3, NH_R16(a6, g_left + 16, 0x67cau, 0x101u)); a6 += 2u;
    d5 |= d3 & 0xffu;
    NHWORD(g_d0, nfl_sub(g_d0 & 0xffffu, 1u, 0xffffu, 0x8000u, 16));
H_67D0:
    if (__builtin_expect(g_left <= 60, 0)) NH_X(0x67d0u);
    g_left -= 60;
    NHWORD(d2, NHW16(NAT_A5 + 25806u));
    NHWORD(d4, NH_R16(a1 + 2u, g_left + 48, 0x67d4u, 0x505u));
    NHW16_W(NAT_A5 + 25806u, NHW16(NAT_A5 + 25806u) + d4);
    d4 = (d4 & ~0xffu) | NH_R8(a6, g_left + 20, 0x67dcu, 0x101u); a6 += 1u;
    NHWORD(g_d1, NHW16(NAT_A5 + 25804u));
H_67E2:
    if (__builtin_expect(g_left <= 162, 0)) NH_X(0x67e2u);
    g_left -= 4;
    w = nfl_add(d4 & 0xffu, d4 & 0xffu, 0xffu, 0x80u, 1); d4 = (d4 & ~0xffu) | w;
    t = c_;
    if (!c_) {
        g_left -= 10 + 44; NAT_HAND_PATH(5);
        nat_w16(NAT_LP, a3 - 2u, d2 & 0xffffu, g_left + 44, 0x67f8u, 0x505u);
        NHWORD(d2, nfl_add(d2 & 0xffffu, NH_R16(a1, g_left + 32, 0x67fcu, 0x101u), 0xffffu, 0x8000u, 16));
        nat_w16(NAT_LP, a3, 0u, g_left + 24, 0x67feu, 0x505u);
        nat_w16(NAT_LP, a3, 0u, g_left + 12, 0x6802u, 0x505u);
    } else {
        g_left -= 8 + 44;
        nat_w16(NAT_LP, a3 - 2u, d2 & 0xffffu, g_left + 44, 0x67e6u, 0x505u);
        d3 = (d3 & ~0xffu) | NH_R8(a2, g_left + 32, 0x67eau, 0x101u); a2 += 1u;
        nat_w16(NAT_LP, a3, d3 & 0xffffu, g_left + 24, 0x67ecu, 0x101u);
        NHWORD(d2, nfl_add(d2 & 0xffffu, NH_R16(a1, g_left + 16, 0x67eeu, 0x101u), 0xffffu, 0x8000u, 16));
        nat_w16(NAT_LP, a3, nfl_logic(d5 & 0xffffu, 0xffffu, 0x8000u, 15), g_left + 8, 0x67f0u, 0x101u);
    }
    w = (g_d1 - 1u) & 0xffffu; NHWORD(g_d1, w);
    if (w != 0xffffu) { g_left -= 10; goto H_67E2; }
    g_left -= t ? 14 + 10 : 14;   /* (67f2's end goes on through 67f6's BRA, 6806's falls through to 680a) */
    w = (g_d0 - 1u) & 0xffffu; NHWORD(g_d0, w);
    if (w != 0xffffu) { g_left -= 10; goto H_67D0; }
    g_left -= 14 + 26;
    d3 = nfl_logic(d3 >> 16 | d3 << 16, 0xffffffffu, 0x80000000u, 15);
    a2 = NHL32(g_a7); g_a7 += 4u;
    goto H_687A;
H_687A:
    g_left -= 16;
    nfl_cmp(NHB8(NAT_A5 + 25834u), 0xffu, 0xffu, 0x80u, 15);
    if (z_) { g_left -= 10; goto H_68A8; }
    g_left -= 8 + 12;
    NHWORD(g_d0, NHW16(NAT_A5 + 25802u));
H_6886:
    if (__builtin_expect(g_left <= 56, 0)) NH_X(0x6886u);
    g_left -= 56; NAT_HAND_PATH(6);
    nat_w16(NAT_LP, a3 - 2u, NHW16(NAT_A5 + 25808u), g_left + 56, 0x6886u | 1u << 24, 0xd0du);
    NHW16_W(NAT_A5 + 25808u, nfl_add(NHW16(NAT_A5 + 25808u), 0x40u, 0xffffu, 0x8000u, 16));
    d2 = NHB8(NAT_A5 + 25797u);
H_6898:
    if (__builtin_expect(g_left <= 68, 0)) NH_X(0x6898u);
    g_left -= 24;
    nat_w16(NAT_LP, a3, 0u, g_left + 24, 0x6898u, 0x505u);
    n_ = 0; z_ = 1; v_ = 0; c_ = 0;
    nat_w16(NAT_LP, a3, 0u, g_left + 12, 0x689cu, 0x505u);
    w = (d2 - 1u) & 0xffffu; NHWORD(d2, w);
    if (w != 0xffffu) { g_left -= 10; goto H_6898; }
    g_left -= 14;
    w = (g_d0 - 1u) & 0xffffu; NHWORD(g_d0, w);
    if (w != 0xffffu) { g_left -= 10; goto H_6886; }
    g_left -= 14;
H_68A8:
    if (__builtin_expect(!NH_A7OK(g_a7), 0)) NH_X(0x68a8u);
    g_left -= 16;
    nat_ret = NHL32(g_a7) & 0xffffffu; g_a7 += 4u;
    NH_SPILL
    NH_OK;
    NH_XRUN(10, NAT_HAND_K_00639A)
#undef NH_LOAD
#undef NH_SPILL
#undef NH_TAIL
}
#ifdef NAT_HAND_DIFF
/* random values the paths test: the byte 25834(a5) (0xff: no end rows), 25790(a5)'s routine (the table's others: the
 * generated function), d6 (the BGT), d5's low byte and the strip data at a6 (below; 25786, 25806 and 25808(a5) are
 * written before they are read: 644a's long from (a6)+ and 0x6816) */
static void nat_hf_00639A(void) {
    if (nat_hand_rnd() & 1) NHB8_W(NAT_A5 + 25834u, nat_hand_rnd() & 1 ? 0xffu : nat_hand_rnd());
    if (!(nat_hand_rnd() & 3)) NHW16_W(NAT_A5 + 25790u, nat_hand_rnd() % 10u);
    R.d[6] = nat_hand_rnd(); R.d[5] = (R.d[5] & ~0xffu) | (nat_hand_rnd() & 0xffu);
    if (nat_hand_rnd() & 1) {   /* half the runs: the strip data a6 reads from work RAM at random (0x100000-0x107fff, below
                                 * a5's variables), its first long's low word, 25786(a5)'s count, near 0xffff (the BCS) */
        uint32_t a = 0x100000u + (nat_hand_rnd() & 0x7c00u);
        for (uint32_t i = 0; i < 0x400u; i += 2u) *NAT_P16(a + i) = NRAM_BE16((uint16_t)nat_hand_rnd());
        if (nat_hand_rnd() & 1) *NAT_P16(a + 2u) = NRAM_BE16((uint16_t)(0xfff0u | (nat_hand_rnd() & 0xfu)));
        R.a[6] = a;
    }
}
#endif
NAT_HAND_FN_NI(00639A);
#endif

#ifdef NAT_HAND_K_00AD6C   /* (the generator's: the function resident, nf_00AD6C_g its generated code) */
/* 0xad6c (each frame): the strip records at 14528(a5) to the LSPC, 14518(a5) times two strips: a VRAM address word to
 * 0x3c0000, a count n and n data words to 0x3c0002 through a jump into 32 unrolled moves (Duff's device), then the
 * second strip's address to 0x3c0000 and its words the same way.
 *   ad6c move.l #$10b8c0,14520(a5); tst.b 14518(a5); bne ad7c; rts
 *   ad7c lea 14528(a5),a0; move.w #1,$3c0004
 *   ad88 lea $3c0000,a1; move.w (a0)+,(a1)+; move.w #$20,d0; sub.w (a0)+,d0; add.w d0,d0; jmp $ad9c(pc,d0.w)
 *   ad9c 32 x move.w (a0)+,(a1)
 *   addc moveq #$20,d0; move.w (a0)+,-2(a1); sub.w (a0)+,d0; add.w d0,d0; jmp $adea(pc,d0.w)
 *   adea 32 x move.w (a0)+,(a1)
 *   ae2a subq.b #1,14518(a5); bne ad88; rts
 * Cycles, check points (the generated function's 42: each jump target it has is one, the others go to nat_call_pc as
 * there), flags (the TST's, the MOVE #1's, the ADDs' and the SUBQ's: those the generated function computes) and the
 * bus accesses' il, ipc and acc as the generated function; the reads through a0 by NH_R16, the ports by nat_w16. The
 * moves' spans: per move, the check point's span or 0. Guard: A5 at 0x108000. */
NH_DEF(00AD6C, ".text.nf_00AD6C") {
    if (__builtin_expect(g_a5 != NAT_A5, 0)) NH_NO(00AD6C);
    NAT_ENTER(NAT_HAND_K_00AD6C);
    static const uint32_t cps_[42] NAT_TAB = {0xad6cu, 0xad88u, 0xad9cu, 0xada4u, 0xadb0u, 0xadb2u, 0xadb4u, 0xadb6u, 0xadb8u, 0xadbcu, 0xadbeu, 0xadc0u, 0xadc2u, 0xadc4u, 0xadc8u, 0xadcau, 0xadccu, 0xadceu, 0xadd0u, 0xadd2u, 0xadd6u, 0xadd8u, 0xadeau, 0xadf2u, 0xadfeu, 0xae00u, 0xae02u, 0xae04u, 0xae06u, 0xae0au, 0xae0cu, 0xae0eu, 0xae10u, 0xae12u, 0xae16u, 0xae18u, 0xae1au, 0xae1cu, 0xae1eu, 0xae20u, 0xae24u, 0xae26u};
    static const uint16_t spans_[42] NAT_TAB = {74, 58, 48, 72, 12, 12, 12, 12, 24, 12, 12, 12, 12, 24, 12, 12, 12, 12, 12, 24, 12, 70, 48, 72, 12, 12, 12, 12, 24, 12, 12, 12, 12, 24, 12, 12, 12, 12, 12, 24, 12, 68};
    static const void *const labs_[42] NAT_TAB = {&&H_AD6C, &&H_AD88, &&H_AD9C, &&H_ADA4, &&H_ADB0, &&H_ADB2, &&H_ADB4, &&H_ADB6, &&H_ADB8, &&H_ADBC, &&H_ADBE, &&H_ADC0, &&H_ADC2, &&H_ADC4, &&H_ADC8, &&H_ADCA, &&H_ADCC, &&H_ADCE, &&H_ADD0, &&H_ADD2, &&H_ADD6, &&H_ADD8, &&H_ADEA, &&H_ADF2, &&H_ADFE, &&H_AE00, &&H_AE02, &&H_AE04, &&H_AE06, &&H_AE0A, &&H_AE0C, &&H_AE0E, &&H_AE10, &&H_AE12, &&H_AE16, &&H_AE18, &&H_AE1A, &&H_AE1C, &&H_AE1E, &&H_AE20, &&H_AE24, &&H_AE26};
    static const uint8_t m1_[32] NAT_TAB = {48, 0, 0, 0, 72, 0, 0, 0, 0, 0, 12, 12, 12, 12, 24, 0, 12, 12, 12, 12, 24, 0, 12, 12, 12, 12, 12, 24, 0, 12, 70, 0};
    static const uint8_t m2_[32] NAT_TAB = {48, 0, 0, 0, 72, 0, 0, 0, 0, 0, 12, 12, 12, 12, 24, 0, 12, 12, 12, 12, 24, 0, 12, 12, 12, 12, 12, 24, 0, 12, 68, 0};
    /* (each check point takes its span from the count as the generated function does, 0xae26 the 40 to the BNE) */
    uint32_t a1, n_, z_, v_, c_, x_, xpc_, w, t, j, pc, rts;
    int32_t il = 0;
#define NH_LOAD { a1 = R.a[1]; n_ = R.n; z_ = R.z; v_ = R.v; c_ = R.c; x_ = R.x; }
#define NH_SPILL { R.a[1] = a1; R.n = n_; R.z = z_; R.v = v_; R.c = c_; R.x = x_; }
    NH_LOAD
H_AD6C:
    if (__builtin_expect(g_left <= 74, 0)) NH_X(0xad6cu);
    NHL32_W(NAT_A5 + 14520u, 0x10b8c0u);
    w = NHB8(NAT_A5 + 14518u); n_ = w >> 7; z_ = w == 0; v_ = 0; c_ = 0;
    if (z_) { g_left -= 36 + 8; rts = 0xad7au; NAT_HAND_PATH(0); goto H_RTS; }
    g_left -= 36 + 10 + 28;
    g_a0 = NAT_A5 + 14528u;
    n_ = 0; z_ = 0; v_ = 0; c_ = 0;
    nat_w16(NAT_LP, 0x3c0004u, 1u, g_left + 20, 0xad80u, 0xd0du);
H_AD88:
    if (__builtin_expect(g_left <= 58, 0)) NH_X(0xad88u);
    NAT_HAND_PATH(2);
    a1 = 0x3c0000u;
    il = g_left - 12; g_left -= 58;
    t = NH_R16(g_a0, il, 0xad8eu, 0x101u); g_a0 += 2u;
    nat_w16(NAT_LP, a1, t, il, 0xad8eu | 1u << 24, 0x505u); a1 += 2u;
    t = NH_R16(g_a0, g_left + 26, 0xad94u, 0x101u); g_a0 += 2u;
    w = (0x20u - t) & 0xffffu; NHWORD(g_d0, nfl_add(w, w, 0xffffu, 0x8000u, 31));
    pc = (0xad9cu + SX16(g_d0)) & 0xffffffu;
    if (__builtin_expect(pc - 0xad9cu >= 64u || !m1_[(pc - 0xad9cu) >> 1] || (pc & 1u), 0)) goto H_CALL;
    j = (pc - 0xad9cu) >> 1;
M1:
    for (;;) {
        pc = 0xad9cu + 2u * j;
        if (m1_[j]) { if (__builtin_expect(g_left <= m1_[j], 0)) NH_X(pc); il = g_left; g_left -= m1_[j]; }
        t = NH_R16(g_a0, il, pc, 0x101u); g_a0 += 2u;
        nat_w16(NAT_LP, a1, t, il, pc | 1u << 24, 0x505u);
        il -= 12;
        if (++j == 32u) break;
    }
    g_d0 = 0x20u; il -= 4;   /* (0xadd8's span, 70, took 0xaddc-0xade6's cycles) */
    t = NH_R16(g_a0, il, 0xaddeu, 0x101u); g_a0 += 2u;
    nat_w16(NAT_LP, a1 - 2u, t, il, 0xaddeu | 1u << 24, 0x909u);
    t = NH_R16(g_a0, il - 16, 0xade2u, 0x101u); g_a0 += 2u;
    w = (0x20u - t) & 0xffffu; NHWORD(g_d0, nfl_add(w, w, 0xffffu, 0x8000u, 31));
    pc = (0xadeau + SX16(g_d0)) & 0xffffffu;
    if (__builtin_expect(pc - 0xadeau >= 64u || !m2_[(pc - 0xadeau) >> 1] || (pc & 1u), 0)) goto H_CALL;
    j = (pc - 0xadeau) >> 1;
M2:
    for (;;) {
        pc = 0xadeau + 2u * j;
        if (m2_[j]) { if (__builtin_expect(g_left <= m2_[j], 0)) NH_X(pc); il = g_left; g_left -= (j == 30u ? 40u : m2_[j]); }
        t = NH_R16(g_a0, il, pc, 0x101u); g_a0 += 2u;
        nat_w16(NAT_LP, a1, t, il, pc | 1u << 24, 0x505u);
        il -= 12;
        if (++j == 32u) break;
    }
    w = NHB8(NAT_A5 + 14518u); NHB8_W(NAT_A5 + 14518u, nfl_sub(w, 1u, 0xffu, 0x80u, 31));
    if (!z_) { g_left -= 10; goto H_AD88; }
    g_left -= 12; rts = 0xae32u;
H_RTS:
    if (__builtin_expect(!NH_A7OK(g_a7), 0)) NH_X(rts);
    g_left -= 16;
    nat_ret = NHL32(g_a7) & 0xffffffu; g_a7 += 4u;
    NH_SPILL
    NH_OK;
H_CALL:
    NAT_HAND_PATH(1); NH_SPILL nat_call_pc(pc); NH_OK;
    H_AD9C: j = 0; goto M1; H_ADA4: j = 4; goto M1; H_ADB0: j = 10; goto M1; H_ADB2: j = 11; goto M1; H_ADB4: j = 12; goto M1; H_ADB6: j = 13; goto M1; H_ADB8: j = 14; goto M1; H_ADBC: j = 16; goto M1; H_ADBE: j = 17; goto M1; H_ADC0: j = 18; goto M1; H_ADC2: j = 19; goto M1; H_ADC4: j = 20; goto M1; H_ADC8: j = 22; goto M1; H_ADCA: j = 23; goto M1; H_ADCC: j = 24; goto M1; H_ADCE: j = 25; goto M1; H_ADD0: j = 26; goto M1; H_ADD2: j = 27; goto M1; H_ADD6: j = 29; goto M1; H_ADD8: j = 30; goto M1;
    H_ADEA: j = 0; goto M2; H_ADF2: j = 4; goto M2; H_ADFE: j = 10; goto M2; H_AE00: j = 11; goto M2; H_AE02: j = 12; goto M2; H_AE04: j = 13; goto M2; H_AE06: j = 14; goto M2; H_AE0A: j = 16; goto M2; H_AE0C: j = 17; goto M2; H_AE0E: j = 18; goto M2; H_AE10: j = 19; goto M2; H_AE12: j = 20; goto M2; H_AE16: j = 22; goto M2; H_AE18: j = 23; goto M2; H_AE1A: j = 24; goto M2; H_AE1C: j = 25; goto M2; H_AE1E: j = 26; goto M2; H_AE20: j = 27; goto M2; H_AE24: j = 29; goto M2; H_AE26: j = 30; goto M2;
    NH_XRUN(42, NAT_HAND_K_00AD6C)
#undef NH_LOAD
#undef NH_SPILL
}
#ifdef NAT_HAND_DIFF
/* random states: 14518(a5)'s passes (0-3), the strips' VRAM addresses, counts and data; the counts those whose jump
 * targets are check points (the same in both blocks but the last: 0xae26's 2 words, 0xadd8's 2 too), as the others go
 * to nat_call_pc in both functions, whose instructions the random state's run would make for real */
static void nat_hf_00AD6C(void) {
    static const uint8_t m1_[32] = {48, 0, 0, 0, 72, 0, 0, 0, 0, 0, 12, 12, 12, 12, 24, 0, 12, 12, 12, 12, 24, 0, 12, 12, 12, 12, 12, 24, 0, 12, 70, 0};
    uint32_t a = NAT_A5 + 14528u, k = nat_hand_rnd() % 4u;
    NHB8_W(NAT_A5 + 14518u, k);
    for (uint32_t i = 0; i < 2u * k; i++) {   /* two strips a pass */
        nat_hand_rw(a); a += 2u;
        uint32_t j = nat_hand_rnd() % 32u, n;
        while (!m1_[j]) j = (j + 1u) & 31u;
        n = 32u - j;
        NHW16_W(a, n); a += 2u;
        for (uint32_t q = 0; q < n; q++) { nat_hand_rw(a); a += 2u; }
    }
}
#endif
NAT_HAND_FN_NI(00AD6C);
#endif




#ifdef NAT_HAND_K_C11D94   /* (the generator's: the function resident, nf_C11D94_g its generated code) */
/* 0xc11d94 (the BIOS at boot, frames 131-276 and 381-497 of the capture: its wait for a rising edge of the calendar's
 * TP, bit 6 of 0x320001, with the watchdog kicked at each pass):
 *   c11d94 move.b d0,$300001; move.b d0,d2; move.b $320001,d0; move.b d0,d1; eor.b d1,d2; and.b d1,d2
 *   c11da8 andi.b #$40,d2; beq c11d94; rts
 * Cycles, check point (0xc11d94, span 80) and flags as the generated function: 56 to the ANDI (the write at the
 * pass's start plus 8, the read at il 36 past it), 10 for the BEQ back, 8 + 16 out; N V C clear and Z of d2's byte,
 * X as it was. A pass that goes on read the same byte as the one before it: the passes after it that read it again
 * come off in one step (nat_nhw.c nat_tp_skip, on nhw: the same accesses' effects as their last one leaves them);
 * NAT_HAND_DIFF compares the passes one by one. */
uint32_t nat_tp_skip(int32_t h, uint32_t v);
NH_DEF(C11D94, ".text.unlikely.nf_C11D94") {
    NAT_ENTER(NAT_HAND_K_C11D94);
    static const uint32_t cps_[1] NAT_TAB = {0xc11d94u};
    static const uint16_t spans_[1] NAT_TAB = {80};
    static const void *const labs_[1] NAT_TAB = {&&H_C11D94};
    uint32_t d2, n_, z_, v_, c_, x_, xpc_, t, r;
    int32_t il;
#define NH_LOAD { d2 = R.d[2]; n_ = R.n; z_ = R.z; v_ = R.v; c_ = R.c; x_ = R.x; }
#define NH_SPILL { R.d[2] = d2; R.n = n_; R.z = z_; R.v = v_; R.c = c_; }
    NH_LOAD
    (void)x_;
H_C11D94:
    if (__builtin_expect(g_left <= 80, 0)) NH_X(0xc11d94u);
    il = g_left; g_left -= 56;
    nat_w8(NAT_LP, 0x300001u, g_d0 & 0xffu, il, 0xc11d94u, 0x909u);
    d2 = (d2 & ~0xffu) | (g_d0 & 0xffu);
    t = nat_r8(NAT_LP, 0x320001u, g_left + 36, 0xc11d9cu, 0x909u);
    g_d0 = (g_d0 & ~0xffu) | t; g_d1 = (g_d1 & ~0xffu) | t;
    r = (d2 ^ t) & t & 0x40u; d2 = (d2 & ~0xffu) | r;
    n_ = 0; v_ = 0; c_ = 0; z_ = r == 0;
    if (z_) {
        g_left -= 10;
#if defined(NAT_NHW) && !defined(NAT_HAND_DIFF)
        g_left -= (int32_t)(66u * nat_tp_skip(g_left, t));
#endif
#ifdef NAT_NOTIME
        if (p1_clock && p1_tp_pass()) { NH_SPILL nat_p1_wait(0xc11d94u); NH_LOAD }   /* (P2: src/native/p1hw.c) */
#endif
        goto H_C11D94;
    }
    g_left -= 8 + 16;
    nat_ret = nat_pop32(NAT_LP, NAT_AP, g_left + 16, 0xc11daeu, 0x5050101u) & 0xffffffu;
    NH_SPILL
    NH_OK;
    NH_XRUN(1, NAT_HAND_K_C11D94)
#undef NH_LOAD
#undef NH_SPILL
}
#ifdef NAT_HAND_DIFF
/* no random states: the function reads no work RAM, and its runs read the calendar and the controls for real (a
 * random state's run would move them on) */
#define nat_hf_C11D94 ((void (*)(void))0)
#endif
NAT_HAND_FN_NI(C11D94);
#endif

#endif
