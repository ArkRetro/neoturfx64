/* Runtime of the native mode (tools/native68k.py; docs/PLAN_NATIVO.md, N1). Hand-written, ROM-independent.
 * Included by the generated file after m68k_rt.h and m68k_interp.h.
 *
 * The 68000 code runs as C functions (one per 68000 subroutine, tools/native_funcs.py). Calls are C calls and
 * still push the 68000 return address (the stack is work RAM, compared with MAME); RTS pops it into nat_ret
 * and returns, and every caller checks that it is its own return address: if not (a routine dropped its
 * caller's return address, e.g. 0x03bf5a tst.l (a7)+), the caller returns too, until the one it belongs to.
 *
 * Time: each basic block takes its fixed cycles in one subtraction (the data-dependent parts stay where they
 * happen). Check points (function entry, loop heads, the return point of each call, jump-table targets, the
 * instruction after an SR write) compare the count with the most the code can take up to the next check
 * point (its span): with less left, the next interrupt poll can fall inside, and nat_exact runs the
 * instructions one by one in the interpreter (m68k_interp.h), polling at every instruction start as the
 * recompiled code does, taking the interrupt there with the handler run natively, and comes back to the
 * native code at the next check point with enough cycles left. So every poll happens at the same
 * instruction and cycle as in the cycle-exact recompiled code, and an access to the hardware gets the cycle
 * of its instruction's start (R.ileft) and its place among the instruction's accesses (R.ipc bits 24-31).
 *
 * Work RAM (0x100000-0x1fffff, 64 KB mirrored) is read and written directly (src/native/nram.h); everything
 * else goes through the bus (mr8 ... mw32) with the instruction's timing. */
#ifndef NATIVE_RT_H
#define NATIVE_RT_H
#include <setjmp.h>
#include "../../src/native/nram.h"
/* a function's check point tables (tools/native68k.py): read on the exact runs' path only, and out of the small
 * data (thousands of a few bytes each would overflow the N64 link's gp area) */
#ifdef N64
#define NAT_TAB __attribute__((section(".rodata.nat_tab")))
#else
#define NAT_TAB
#endif
/* NAT_BLK(pc) (tools/native68k.py NATIVE_BLKCNT=1, at each block's start): NAT_BLKCNT (host, tools/check_native.sh
 * NATIVE_BLKCNT=FILE) counts the runs of each block, added at the exit to FILE as "pc count" lines, for
 * tools/native68k.py NATIVE_BLKCOLD (code placement only) */
#ifdef NAT_BLKCNT
#include <stdio.h>
#include <stdlib.h>
#ifndef NAT_OVL_PART
uint32_t nat_blk_cnt[0x800000];
static void __attribute__((destructor)) nat_blk_dump(void) {
    const char *p = getenv("NATHOST_BLK"); FILE *f;
    if (!p || !*p || !(f = fopen(p, "a"))) return;
    for (uint32_t i = 0; i < 0x800000u; i++) if (nat_blk_cnt[i]) fprintf(f, "%06X %u\n", (unsigned)(i * 2), (unsigned)nat_blk_cnt[i]);
    fclose(f);
}
#else
extern uint32_t nat_blk_cnt[0x800000];
#endif
#define NAT_BLK(p) ((void)nat_blk_cnt[(p) >> 1]++)
#else
#define NAT_BLK(p) ((void)0)
#endif
/* NAT_ENTER(k): the k-th function starts (tools/native68k.py, at every function's top). NAT_HOTPROF (host,
 * tools/native_hot.sh): the interrupts (nathost's frames) in which each function ran, for the overlays' hot list */
#ifdef NAT_HOTPROF
/* and the order in which they first ran in each of them (nat_hot_rank: the sum over the interrupts of the function's
 * place among the functions that ran in it; tools/native68k.py lays the resident functions out in that order) */
uint32_t nat_hot_frame, nat_hot_last[NAT_NFUNCS], nat_hot_frames[NAT_NFUNCS], nat_hot_seq, nat_hot_seqf;
uint64_t nat_hot_rank[NAT_NFUNCS];
/* and the interrupts each one ran in, as runs of consecutive ones (start, count): the overlay groups' profile */
struct nat_hot_runs { uint32_t *r, n, cap; } nat_hot_runs[NAT_NFUNCS];
static void nat_hot_run(int k) {
    struct nat_hot_runs *h = &nat_hot_runs[k];
    if (h->n && nat_hot_last[k] == nat_hot_frame) { h->r[2 * h->n - 1]++; return; }
    if (h->n == h->cap) { h->cap = h->cap ? 2 * h->cap : 4; h->r = realloc(h->r, 8 * h->cap); }
    h->r[2 * h->n] = nat_hot_frame; h->r[2 * h->n + 1] = 1; h->n++;
}
/* NATHOST_CYC=F0:F1:FILE (tools/check_native.sh NATIVE_CYC): in the interrupts [F0, F1), per function, its entries
 * (NAT_ENTER, NAT_BACK), the 68000 cycles from each to the next one of any function and the first entry's cycle from
 * the interrupt's first entry (+ 1) (nathost.c cyc_write), to find
 * what runs in a costly frame */
static void nat_cyc_at(int k);
#define NAT_ENTER(k) do { nat_cyc_at(k); if (nat_hot_last[k] != nat_hot_frame + 1) { nat_hot_run(k); \
    if (nat_hot_seqf != nat_hot_frame + 1) { nat_hot_seqf = nat_hot_frame + 1; nat_hot_seq = 0; } \
    nat_hot_last[k] = nat_hot_frame + 1; nat_hot_frames[k]++; nat_hot_rank[k] += nat_hot_seq++; } } while (0)
#else
#define NAT_ENTER(k)
#endif
/* NAT_BACK(k): the k-th function runs again where a call or an exact run returns into it (tools/native68k.py): it ran
 * in that interrupt too, as an overlay group has to be in its window again there (the returns into a group that a
 * callee or the interrupt evicted were most of the bench's loads, docs/CPU.md 10) */
#define NAT_BACK(k) NAT_ENTER(k)
typedef void (*nat_fn_t)(void);
#ifdef NAT_PORT_HOOKS
/* the port's own options at some PCs (tools/native68k.py PORT_HOOKS; src/native/p1hw.c): non-zero, the code goes on at
 * NAT_PORT_HOOK_TO(pc) instead of running the instruction at pc */
int nat_port_hook(uint32_t pc);
#endif
#ifdef NAT_OVL_PART
/* ---- an overlay group (tools/native68k.py --ovl-dir, ovl_NNN.c): what it uses from the main file ---- */
extern uint32_t nat_hw_ticks, nat_ret, nat_acc;
extern int nat_ovl_self;
void nat_fatal(const char *why, uint32_t pc);
#ifdef NAT_NOTIME
void nat_p1_wait(uint32_t pc); extern int p1_clock; int p1_tp_pass(void); void nat_p1_delay(uint32_t cyc); extern int32_t p1_hcyc;   /* (P2: src/native/p1hw.c) */
#endif
void nat_exc(uint32_t vec, uint32_t pc);
int nat_exact(uint32_t pc, const uint32_t *cps, const uint16_t *spans, int n);
void nat_ovl_x(int g, nat_fn_t f);
void nat_ovl_pc(int g, uint32_t pc);
__attribute__((cold)) void nat_ovl_cont(int g, uint32_t ret, uint32_t sp);
#define NAT_SHARED
#ifdef N64
#include <n64sys.h>
#define NAT_HW_T0 uint32_t ht0_ = TICKS_READ();
#define NAT_HW_T1 nat_hw_ticks += TICKS_READ() - ht0_;
#else
#define NAT_HW_T0
#define NAT_HW_T1
#endif
#define NAT_MISS(r)
#else
/* N64: the time in the hardware layer (the bus below and the polls), for the bench's split */
uint32_t nat_hw_ticks;
#ifdef N64
#include <n64sys.h>
#define NAT_HW_T0 uint32_t ht0_ = TICKS_READ();
#define NAT_HW_T1 nat_hw_ticks += TICKS_READ() - ht0_;
#else
#define NAT_HW_T0
#define NAT_HW_T1
#endif

uint32_t nat_ret;                       /* the return address the last RTS / RTE / RTR popped */
jmp_buf nat_jb;                         /* nat_run: reset (1) or the host's stop (2) */
uint32_t (*nat_irq_cb)(uint32_t pc);    /* the host takes the interrupt at pc: returns the vector's PC or ~0 to stop */
uint32_t (*nat_reset_cb)(void);         /* the host resets: returns the reset PC */
uint64_t nat_exact_runs, nat_exact_insns, nat_calls_interp;
uint32_t nat_spin_passes;               /* nat_exact: wait-loop passes run in one subtraction */
#ifndef N64
int32_t g_cyc; uint32_t g_d0, g_d1, g_a0, g_a5, g_a7;   /* tools/native68k.py GREGS (N64: s0-s5) */
#ifndef NAT_NOTIME
int32_t g_left;
#endif
#endif
extern const uint32_t nat_entry_pc[];
extern const nat_fn_t nat_entry_fn[];
extern const int nat_nentries;

/* the function at pc (0: none): a binary search over the entries, behind a direct-mapped cache of the last ones
 * looked up (indirect calls and jumps: the game's handler tables, about 1.4 % of the combat on the N64 without it);
 * the table never changes, so an entry, found or not, stays right */
static nat_fn_t nat_find_(uint32_t pc);
#define NAT_FIND_N 256
static uint32_t nat_find_pc[NAT_FIND_N] = {[0 ... NAT_FIND_N - 1] = ~0u};
static nat_fn_t nat_find_fn[NAT_FIND_N];
static inline nat_fn_t nat_find(uint32_t pc) {
    unsigned h = (pc >> 1) & (NAT_FIND_N - 1);
    if (__builtin_expect(nat_find_pc[h] == pc, 1)) return nat_find_fn[h];
    nat_fn_t f = nat_find_(pc);
    nat_find_pc[h] = pc; nat_find_fn[h] = f;
    return f;
}
static nat_fn_t nat_find_(uint32_t pc) {
    int lo = 0, hi = nat_nentries - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        if (nat_entry_pc[mid] == pc) return nat_entry_fn[mid];
        if (nat_entry_pc[mid] < pc) lo = mid + 1; else hi = mid - 1;
    }
    return 0;
}
static int nat_cp_find(const uint32_t *cps, int n, uint32_t pc) {
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        if (cps[mid] == pc) return mid;
        if (cps[mid] < pc) lo = mid + 1; else hi = mid - 1;
    }
    return -1;
}

#ifdef NAT_PROFILE
#define NAT_MISS(r) fprintf(stderr, "call returned to %06X, not %06X (sp %08X, cyc %llu)\n", nat_ret, (r), g_a7, (unsigned long long)m68k_cycles())
#else
#define NAT_MISS(r)
#endif
int recomp_has(uint32_t pc) { (void)pc; return 0; }
/* with overlays (NAT_OVL_GROUPS) what the groups call is global (NAT_SHARED) */
#ifdef NAT_OVL_GROUPS
#define NAT_SHARED
#else
#define NAT_SHARED static
#endif
#ifdef NAT_NOTIME
/* (tools/native68k.py NATIVE_NOTIME, src/native/p1hw.c) a wait loop's pass that would wait: on to the next VBlank.
 * p1_vblank(pc): the step's end and IRQ1's exception frame (pc stacked), the handler's address (0: none);
 * p1_irq2(pc): then IRQ2's, when the game armed it (0: none) */
void nat_p1_wait(uint32_t pc);
uint32_t p1_vblank(uint32_t pc);
uint32_t p1_irq2(uint32_t pc);
int p1_again(void);   /* (p1hw.c p1_repeat: more VBlanks at the same wait) */
void p1_irq_end(void);   /* (p1hw.c p1_in_irq: the handlers' reads apart from the logic's) */
extern int p1_clock, p1_timer; int p1_tp_pass(void); void nat_p1_delay(uint32_t cyc); extern int32_t p1_hcyc; uint32_t p1_irq2_late(uint32_t pc);   /* (P2: p1hw.c) */
static void nat_p1_take_r(uint32_t pc);
#endif
NAT_SHARED void nat_fatal(const char *why, uint32_t pc) {
#if defined N64 && defined NAT_NOTIME   /* the P1 cartridge: the reason on the screen (src/kof_crash.c) */
    extern __attribute__((noreturn, format(printf, 1, 2))) void kof_crashf(const char *fmt, ...);
    R.pc = pc; kof_crashf("68K %s at %06lX", why, (unsigned long)pc);
#endif
    fprintf(stderr, "native: %s at %06X (cyc %llu)\n", why, pc, (unsigned long long)m68k_cycles());
    R.pc = pc; longjmp(nat_jb, 3);
}
NAT_SHARED void nat_exc(uint32_t vec, uint32_t pc) { (void)vec; nat_fatal("exception", pc); }
/* The generated code keeps the registers of tools/native68k.py GREGS and the cycle count in g_* (the G context);
 * R holds them while the code below runs instruction by instruction (the R context): nat_exact, nat_call_pc and
 * nat_continue are the G context's ways in (a call to a native function goes straight there), nat_exact_r,
 * nat_call_pc_r and nat_continue_r the R context's own */

static void nat_call_pc(uint32_t pc);
static __attribute__((cold)) void nat_continue(uint32_t ret, uint32_t sp);
static void nat_call_pc_r(uint32_t pc);
static __attribute__((cold)) void nat_continue_r(uint32_t ret, uint32_t sp);
/* NAT_OVL_INTERP (the bench cartridge kof98-native-bench.z64): the overlay build's main file alone, the resident
 * functions native and every cold one's stub an exact run of it (as a call to code with no native function) */
#ifdef NAT_OVL_INTERP
#define NAT_OVL_STUB(g, k, pc) nat_exact((pc), 0, 0, 0)
#define NAT_OVL_FN(f) 0     /* no native function there for the exact runs (nat_find): a jump into it goes on there */
#else
#define NAT_OVL_STUB(g, k, pc) nat_ovl_call((g), (k))
#define NAT_OVL_FN(f) f
#endif
#if defined(NAT_OVL_GROUPS) && !defined(NAT_OVL_INTERP)
/* ---- overlays (tools/native68k.py --ovl-dir): group g runs in window nat_ovl_win[g] (of NAT_OVL_NWIN), brought
 * there by nat_ovl_fetch (src/native/nat_nhw.c: by PI DMA from the cartridge's ovl.bin, linked at that window;
 * NAT_OVL_HOST: the group's entry, linked in). A cold function's stub in the main file calls its group's entry
 * with the function's index (nat_ovl_call). Code in a group calls out of it through nat_ovl_x / nat_ovl_pc /
 * nat_ovl_cont, and its check points' exact runs (nat_exact, the group in nat_ovl_self) bring the group back
 * into its window after every call before going on in it, since that call can load another group there. */
/* a group whose image is bigger than a window (a big function alone) takes nat_ovl_span[g] windows from its own
 * on (N64: both from novl.bin's table at start, src/native/nat_nhw.c; the host: the generator's, one each); loading
 * it puts out every group whose windows it covers */
extern uint8_t nat_ovl_win[NAT_OVL_GROUPS], nat_ovl_span[NAT_OVL_GROUPS];
int16_t nat_ovl_res[NAT_OVL_NWIN] = {[0 ... NAT_OVL_NWIN - 1] = -1};
static void *nat_ovl_ent[NAT_OVL_NWIN];
int nat_ovl_self = -1;
uint32_t nat_ovl_loads;
#ifdef NAT_OVL_HOST
extern void (*const nat_ovl_entry[NAT_OVL_GROUPS])(int);
uint32_t nat_ovl_gloads[NAT_OVL_GROUPS];   /* nathost NATHOST_OVLSTAT: the loads of each group */
/* and how often each group put out each other one (the group there before it in its window): nathost OVLSTAT's pairs */
uint32_t nat_ovl_pair[NAT_OVL_GROUPS][NAT_OVL_GROUPS];
uint32_t *const nat_ovl_pairs = &nat_ovl_pair[0][0];
static void *nat_ovl_fetch(int g, int w) { (void)w; nat_ovl_gloads[g]++; return (void *)nat_ovl_entry[g]; }
#else
void *nat_ovl_fetch(int g, int w);
#endif
static __attribute__((noinline)) void nat_ovl_load(int g) {
    int w = nat_ovl_win[g], e = w + nat_ovl_span[g];
#ifdef NAT_OVL_HOST
    if (nat_ovl_res[w] >= 0) nat_ovl_pair[g][nat_ovl_res[w]]++;
#endif
    for (int x = 0; x < e; x++) { int h = nat_ovl_res[x]; if (h >= 0 && x + nat_ovl_span[h] > w) nat_ovl_res[x] = -1; }
    nat_ovl_ent[w] = nat_ovl_fetch(g, w); nat_ovl_res[w] = (int16_t)g; nat_ovl_loads++;
}
#ifdef NAT_OVL_HOST
/* nathost NATHOST_OVLSEQ: every group the code needed in its window, in order (a group again right after itself not
 * written; nathost writes 0xffff at each interrupt): what tools/ovl_place.py places the groups by */
FILE *nat_ovl_seqf; static int nat_ovl_seql = -1;
static inline void nat_ovl_need(int g) { if (nat_ovl_seqf && g != nat_ovl_seql) { uint16_t v = (uint16_t)g; fwrite(&v, 2, 1, nat_ovl_seqf); nat_ovl_seql = g; } }
void nat_ovl_seq_irq(void) { if (nat_ovl_seqf) { uint16_t v = 0xffff; fwrite(&v, 2, 1, nat_ovl_seqf); } }
#define NAT_OVL_BACK(g) do { if ((g) >= 0) { nat_ovl_need(g); if (nat_ovl_res[nat_ovl_win[g]] != (g)) nat_ovl_load(g); } } while (0)
#else
#define NAT_OVL_BACK(g) do { if ((g) >= 0 && nat_ovl_res[nat_ovl_win[g]] != (g)) nat_ovl_load(g); } while (0)
#endif
static __attribute__((noinline)) void nat_ovl_call(int g, int k) {
    int w = nat_ovl_win[g];
#ifdef NAT_OVL_HOST
    nat_ovl_need(g);
#endif
    if (nat_ovl_res[w] != g) nat_ovl_load(g);
    ((void (*)(int))nat_ovl_ent[w])(k);
}
/* (P1, src/native/p1_ovl.c p1_pre_idle: between two steps, where no group's code is running but what waits in the VBlank,
 * which brings its own back, NAT_OVL_BACK) group g into its window now, unless a group of keep (a bit each) is in the
 * windows it covers; 1: loaded */
int nat_ovl_pre(int g, const uint32_t *keep) {
    int w = nat_ovl_win[g], e = w + nat_ovl_span[g];
    if (nat_ovl_res[w] == g) return 0;
    for (int x = 0; x < e; x++) { int h = nat_ovl_res[x]; if (h >= 0 && x + nat_ovl_span[h] > w && (keep[h >> 5] >> (h & 31) & 1)) return 0; }
    nat_ovl_load(g);
    return 1;
}
void nat_ovl_x(int g, nat_fn_t f) { f(); NAT_OVL_BACK(g); }
void nat_ovl_pc(int g, uint32_t pc) { nat_call_pc(pc); NAT_OVL_BACK(g); }
__attribute__((cold)) void nat_ovl_cont(int g, uint32_t ret, uint32_t sp) { nat_continue(ret, sp); NAT_OVL_BACK(g); }
#define NAT_OVL_TAKE int ovg_ = nat_ovl_self; nat_ovl_self = -1;
#else
#define NAT_OVL_BACK(g) do { } while (0)
#define NAT_OVL_TAKE const int ovg_ = -1;
#endif
#ifdef NAT_PROFILE  /* host: instructions the exact runs took, by PC (the function's first check point) */
static uint64_t nat_prof_n[1 << 20]; static uint32_t nat_prof_fn[1 << 20];
static void nat_prof_count(uint32_t pc, uint32_t fn) { uint32_t k = (pc >= 0xc00000 ? pc - 0xc00000 + 0x80000 : pc) >> 1 & 0xfffff; nat_prof_n[k]++; nat_prof_fn[k] = fn; }
__attribute__((destructor)) static void nat_prof_dump(void) {
    for (int r = 0; r < 25; r++) {
        uint64_t best = 0; int bk = -1;
        for (int k = 0; k < (1 << 20); k++) if (nat_prof_n[k] > best) { best = nat_prof_n[k]; bk = k; }
        if (bk < 0) break;
        uint32_t pc = bk << 1; if (pc >= 0x100000) pc = pc - 0x100000 + 0xc00000;
        fprintf(stderr, "exact %06X (fn cp %06X): %llu\n", pc, nat_prof_fn[bk], (unsigned long long)best);
        nat_prof_n[bk] = 0;
    }
}
#endif
/* Runs from pc instruction by instruction. cps / spans / n: the check points of the calling function (n = 0:
 * none, run until this level returns). Returns the index of the check point to go on at natively, or -1 when
 * this level returned (an RTS / RTE / RTR here, or a call whose return did not come back to it, or a tail
 * jump into native code; nat_ret holds the popped address). */
static int nat_exact_r(uint32_t pc, const uint32_t *cps, const uint16_t *spans, int n);
#ifdef NAT_HAND_DIFF
/* tools/recomp/nat_hand.h's random states: their generated run gives up at an exact run (1: back to the check with
 * nat_hand_jb, the state not compared), and so does their hand run (2: a guard of the hand path that the random state
 * fails, its exact run from there) */
#include <setjmp.h>
static jmp_buf nat_hand_jb;
static int nat_hand_fuzzing;
#endif
NAT_SHARED int nat_exact(uint32_t pc, const uint32_t *cps, const uint16_t *spans, int n) {
#ifdef NAT_HAND_DIFF
    if (nat_hand_fuzzing == 1) longjmp(nat_hand_jb, 1);
    if (nat_hand_fuzzing == 2) longjmp(nat_hand_jb, 2);
#endif
    NAT_G_OUT; int k = nat_exact_r(pc, cps, spans, n); NAT_G_IN; return k;
}
#ifdef NAT_NOINTERP
/* no interpreter in the program (turfmast): code with no native function is an address the analysis of the ROM
 * (tools/code_pointers.py) did not find: the game stops there, its address on the error screen (nat_fatal) */
uint64_t m68k_interp_insns, m68k_interp_runs;   /* (kof_main.c's panel: none) */
static __attribute__((noreturn)) int nat_exact_r(uint32_t pc, const uint32_t *cps, const uint16_t *spans, int n) {
    (void)cps; (void)spans; (void)n; nat_fatal("no native code", pc); __builtin_unreachable();
}
#else
/* the exact runs' decoded instructions, by PC (direct-mapped, the full PC its tag), only for code that never changes:
 * the P ROM's first megabyte past the vectors (0x000000-0x00007f is the BIOS's or the cartridge's by the latch) and
 * the BIOS (0xc00000-0xcfffff); work RAM and the banked P ROM (0x200000-0x2fffff) are decoded every time.
 * ix_decode reads nothing but the code words at pc, so the entry is the instruction ix_decode gives (NAT_DCACHE=0:
 * none) */
#ifndef NAT_DCACHE
#define NAT_DCACHE 8      /* 256 entries of 52 bytes: 13 KB of the sprite cache's memory (host, chain_game_s5 / s7: 68 % /
                           * 67 % of these decodes found, against 92 % / 91 % with 2048 entries, 104 KB) */
#endif
#if NAT_DCACHE
static iins_t nat_dc[1 << NAT_DCACHE];   /* (the tag is the entry's addr, ix_decode's pc; pc 0 is never cached) */
#endif
static inline int nat_decode(uint32_t pc, iins_t *i) {
#if NAT_DCACHE
    uint32_t a = pc & 0xffffffu;
    if ((a >= 0x80 && a < 0x100000) || (a >= 0xc00000 && a < 0xd00000)) {
        unsigned k = (pc >> 1) & ((1u << NAT_DCACHE) - 1);
        if (nat_dc[k].addr == pc) { *i = nat_dc[k]; return 0; }
        if (ix_decode(pc, i)) return 1;
        nat_dc[k] = *i;
        return 0;
    }
#endif
    return ix_decode(pc, i);
}
#ifdef NAT_POLLSTAT   /* host (tools/check_native.sh NATIVE_POLLSTAT=1): the exact runs' instructions before and after
 * their first poll, and how they end (at a check point, a return, a tail call, a call that did not come back) */
static uint64_t nx_pre, nx_post, nx_end[4], nx_nopoll;
static int nx_polled; static uint32_t nx_start, nx_span;
static uint32_t nx_by[0x800000][3];   /* by the run's starting PC: runs, instructions before the first poll, its span */
__attribute__((destructor)) static void nx_dump(void) {
    fprintf(stderr, "exactstat instructions before the first poll %llu, after %llu; runs without a poll %llu; ends: check point %llu, return %llu, tail call %llu, other %llu\n",
        (unsigned long long)nx_pre, (unsigned long long)nx_post, (unsigned long long)nx_nopoll, (unsigned long long)nx_end[0],
        (unsigned long long)nx_end[1], (unsigned long long)nx_end[2], (unsigned long long)nx_end[3]);
    for (uint32_t a = 0; a < 0x800000; a++) if (nx_by[a][0]) fprintf(stderr, "exactstart %06X %u %u %u\n", a * 2, nx_by[a][0], nx_by[a][1], nx_by[a][2]);
}
#define NX_END(w) (nx_end[w]++, nx_nopoll += !nx_polled)
#else
#define NX_END(w) ((void)0)
#endif
static int nat_exact_r(uint32_t pc, const uint32_t *cps, const uint16_t *spans, int n) {
    NAT_OVL_TAKE    /* called from an overlay group: cps and spans are in it, and so is the code it goes back to */
    nat_exact_runs++; m68k_interp_runs++;     /* (m68k_interp.h's counters too: kof_main.c's panel and KOF lines) */
    uint32_t tpc = ~0u; int32_t tleft = 0; iins_t ti;    /* the last TST run here: its PC, R.left before it */
    /* the check point at pc: ci is the first one at or past pc (cps is sorted), found by nat_cp_find's search after
     * a jump and moved forward after an instruction that falls through (fall: the pc it falls to) */
    int ci = 0; uint32_t fall = ~0u;
#ifdef NAT_POLLSTAT
    nx_polled = 0; nx_start = (pc & 0xffffffu) >> 1; nx_by[nx_start][0]++;
    { int k0 = nat_cp_find(cps, n, pc); nx_by[nx_start][2] = k0 >= 0 ? spans[k0] : 0; }
#endif
    for (int first = 1;; first = 0) {
        if (!first) {
            int k = -1;
            if (n) {
                if (pc == fall) { while (ci < n && cps[ci] < pc) ci++; }
                else { int lo = 0, hi = n; while (lo < hi) { int mid = (lo + hi) >> 1; if (cps[mid] < pc) lo = mid + 1; else hi = mid; } ci = lo; }
                if (ci < n && cps[ci] == pc) k = ci;
            }
            if (k >= 0) { if (R.left > (int32_t)spans[k]) { NX_END(0); return k; } }
            else {
                nat_fn_t f = nat_find(pc);
                if (f) { NX_END(2); NAT_G_IN; f(); NAT_G_OUT; NAT_OVL_BACK(ovg_); return -1; }   /* jumped into a function: tail call */
            }
        }
        fall = ~0u;
#ifdef NAT_NOTIME
        R.left = 0x40000000;   /* no time: never a poll (the code that is not translated runs here as it is) */
#endif
        if (R.left <= 0) {
#ifdef NAT_POLLSTAT
            nx_polled = 1;
#endif
            NAT_HW_T0 int pr_ = recomp_irq_poll(pc); NAT_HW_T1
            if (pr_) {
                if (NEO.want_reset) longjmp(nat_jb, 1);
#ifdef NAT_PROFILE
                if (m68k_cycles() > 818000000ull && m68k_cycles() < 818800000ull) fprintf(stderr, "take irq at %06X sp %08X n %d cyc %llu\n", pc, R.a[7], n, (unsigned long long)m68k_cycles());
#endif
                uint32_t v = nat_irq_cb(pc);
                if (v == ~0u) longjmp(nat_jb, 2);
                nat_call_pc_r(v);       /* the handler; its RTE pops pc again */
                NAT_OVL_BACK(ovg_);
#ifdef NAT_PROFILE
                if (nat_ret != pc) fprintf(stderr, "irq at %06X returned to %06X (n %d, sp %08X)\n", pc, nat_ret, n, R.a[7]);
#endif
                pc = nat_ret;
                continue;
            }
            if (R.left <= 0) nat_fatal("poll did not re-arm", pc);
        }
#ifdef NAT_PORT_HOOKS   /* (the generated code's calls, made here too when the interpreter runs those instructions) */
        { uint32_t to_ = NAT_PORT_HOOK_TO(pc);
          if (__builtin_expect(to_ != ~0u, 0) && nat_port_hook(pc) && to_) { pc = to_; continue; } }
#endif
        R.ipc = pc; R.ileft = R.left;
        iins_t i;
        if (nat_decode(pc, &i)) nat_fatal("no code", pc);
        int32_t left0 = R.left;
        uint32_t npc = ix_exec(&i);
        nat_exact_insns++; m68k_interp_insns++;
#ifdef NAT_POLLSTAT
        if (nx_polled) nx_post++; else { nx_pre++; nx_by[nx_start][1]++; }
#endif
#ifdef NAT_TRACE   /* host (tools/nat_trace.sh): every PC the interpreter runs and the targets of indirect JMP / JSR */
        { extern void nat_trace(uint32_t pc, uint32_t npc, int indirect);
          nat_trace(pc, npc, (i.op == I_JMP || i.op == I_JSR) && i.o[0].k != K_ABSW && i.o[0].k != K_ABSL && i.o[0].k != K_PCDISP); }
#endif
        /* a wait loop of two instructions, TST of a register or of work RAM and a Bcc back to it (0x1008ac in RAM,
         * copied there by the game: no native function), taken again: the next pass reads the same value (only the
         * interrupt handler changes it, and no poll falls before the loop head while R.left stays above 0), so it
         * sets the same flags, branches the same way and takes the same cycles (tleft - R.left) as this one. The
         * passes that end with R.left still above 0 go by in one subtraction, as many as the interpreter would run
         * one by one before the poll that falls in the next pass. */
        if (i.op == I_TST) {
            const iop_t *o = &i.o[0]; uint32_t ea = 0; int ok = 1;
            if (o->k == K_DISP) ea = R.a[o->n] + (uint32_t)o->d;
            else if (o->k == K_IND) ea = R.a[o->n];
            else if (o->k == K_ABSW || o->k == K_ABSL) ea = o->v;
            else ok = o->k == K_D;
            if (ok && o->k != K_D) ok = ((ea & 0xffffffu) >> 16) == 0x10u;
            if (ok) { tpc = pc; tleft = left0; ti = i; } else tpc = ~0u;
        } else if (i.op == I_BCC && npc == i.target && npc == tpc && tpc + ti.len == pc) {
            int32_t c = tleft - R.left;
#ifdef NAT_NOTIME
            (void)c; nat_spin_passes++; nat_p1_take_r(tpc);   /* the pass waits: on to the next VBlank */
#else
            if (c > 0 && R.left > c) { int32_t k = (R.left - 1) / c; R.left -= k * c; nat_spin_passes += (uint32_t)k; }
#endif
            tpc = ~0u;
        } else tpc = ~0u;
#ifdef NAT_PROFILE
        nat_prof_count(pc, cps ? cps[0] : 0);
#endif
        if (m68k_exc_raised || npc == PC_STOP || npc == PC_FAULT) nat_fatal("exception or STOP", pc);
        if (i.op == I_JSR || i.op == I_BSR) {
            uint32_t ret = pc + i.len, sp = R.a[7];
            nat_call_pc_r(npc);
            if (nat_ret != ret && R.a[7] <= sp) nat_continue_r(ret, sp);
            NAT_OVL_BACK(ovg_);
#ifdef NAT_PROFILE
            if (nat_ret != ret) fprintf(stderr, "exact call %06X from %06X returned to %06X (sp %08X)\n", npc, pc, nat_ret, R.a[7]);
#endif
            if (nat_ret != ret) { NX_END(3); return -1; }
            pc = ret; continue;
        }
        if (i.op == I_RTS || i.op == I_RTE || i.op == I_RTR) { NX_END(1); nat_ret = npc; return -1; }
        if (npc == pc + i.len) fall = npc;
        pc = npc;
    }
}
#endif   /* NAT_NOINTERP */
/* a call came back with another address than its return address, which is still on the stack at sp: the
 * routine jumped there with an RTS (PEA / MOVE.L An,-(A7); RTS, maybe over a continuation it pushed too, as
 * 0x0f62a6); that code runs at the same level until it returns for real */
static __attribute__((noinline, cold)) void nat_continue_r(uint32_t ret, uint32_t sp) {
    while (nat_ret != ret && R.a[7] <= sp) {
#ifdef NAT_PROFILE
        if (!nat_find(nat_ret)) fprintf(stderr, "rts-jump to %06X (no function)\n", nat_ret);
#endif
        nat_call_pc_r(nat_ret);
    }
}
static __attribute__((noinline, cold)) void nat_continue(uint32_t ret, uint32_t sp) {
    while (nat_ret != ret && g_a7 <= sp) nat_call_pc(nat_ret);
}
static void nat_call_pc(uint32_t pc) {
    nat_fn_t f = nat_find(pc);
    if (f) { f(); return; }
    NAT_G_OUT; nat_call_pc_r(pc); NAT_G_IN;
}
#ifdef NAT_TRACE
void nat_trace_call(uint32_t pc);
#endif
static void nat_call_pc_r(uint32_t pc) {
    nat_fn_t f = nat_find(pc);
    if (f) { NAT_G_IN; f(); NAT_G_OUT; return; }
    nat_calls_interp++;
#ifdef NAT_TRACE   /* host: a call from native code into code with no function (nathost.c: an entry for the traces) */
    nat_trace_call(pc);
#endif
#ifdef NAT_PROFILE
    uint32_t sp0 = R.a[7];
    nat_exact_r(pc, 0, 0, 0);
    if (m68k_cycles() > 818000000ull && m68k_cycles() < 818800000ull) fprintf(stderr, "interp call %06X sp %08X -> ret %06X sp %08X\n", pc, sp0, nat_ret, R.a[7]);
#else
    nat_exact_r(pc, 0, 0, 0);
#endif
}
#ifdef NAT_NOTIME
/* R live (the interpreter's, or written back by nat_p1_wait): each handler runs as an interrupt taken at pc, its RTE
 * pops pc again. A handler that does not go back to pc has left the wait for good: the BIOS, at a coin (and at any
 * SYSTEM_RETURN it makes inside the IRQ1), sets its own stack (0xc11306 lea $10f300,sp) and starts the game's USER
 * routine; nat_ret has that address. The 68000 goes on there: from the top (nat_run_, as after a reset), since the C
 * frames of the code that waited are of calls whose stack is gone */
static uint32_t nat_p1_left; static int32_t nat_p1_cyc;   /* (g_cyc: longjmp puts the registers of nat_run_ back) */
static void nat_p1_handler_r(uint32_t v, uint32_t pc) {
    nat_call_pc_r(v);
    if (nat_ret != pc) { p1_irq_end(); nat_p1_left = nat_ret; nat_p1_cyc = g_cyc; longjmp(nat_jb, 4); }
}
#ifdef P1_CYCPROF   /* (the host: tools/turf_long.sh; every function's cycles in the step, src/native/p1hw.c) */
extern uint32_t p1_cyc, p1_fcyc[], p1_ftop, p1_fst[]; void p1_cyc_step(uint32_t pc);
#define P1_CYC(n, e) do { uint32_t c_ = (uint32_t)(n); const uint32_t f_ = ((e) & 0xfffffu) >> 1 | ((e) >> 23) << 19; p1_cyc += c_; if (!p1_fcyc[f_] && c_) p1_fst[p1_ftop++] = f_; p1_fcyc[f_] += c_; } while (0)
#endif
#ifdef GAME_TURFMAST
extern int p1_inlong; int32_t p1_long_left(int32_t left, uint32_t pc); uint32_t p1_long_irq2(int32_t *left, uint32_t pc); int32_t p1_long_irq2_end(void);   /* (p1hw.c) */
#endif
static void nat_p1_take_r(uint32_t pc) {
#ifdef P1_CYCPROF
    if (!p1_inlong) p1_cyc_step(pc);
#endif
    if (p1_clock || p1_timer) { uint32_t w; while ((w = p1_irq2_late(pc))) nat_p1_handler_r(w, pc); }   /* (P2: p1hw.c) */
    do {
        uint32_t v = p1_vblank(pc);
#ifdef GAME_TURFMAST
        g_cyc = p1_long_left(g_cyc, pc);
#endif
        if (v) nat_p1_handler_r(v, pc);
        v = p1_irq2(pc);
        if (v) nat_p1_handler_r(v, pc);
    } while (p1_again());
    p1_irq_end();
}
void nat_p1_wait(uint32_t pc) { NAT_G_OUT; nat_p1_take_r(pc); NAT_G_IN; }
#ifdef GAME_TURFMAST
/* a VBlank inside a step (tools/native68k.py notime_long: the cycles of the functions of tools/turfmast_long.txt since
 * the step's start): the frame's end and IRQ1's handler at this instruction, as at the wait, then the step goes on; with
 * the interrupts masked (IRQ1's own handler) it stays due for the first check point after. NAT_LCK(q, pc), the check
 * point at pc (q: cycles of its block already taken off): the C function goes on with its own registers, as the
 * 68000's code does after the RTE (what the handler stacks of them is dead: below the stack after it). In the
 * cartridge it is one instruction, a trap when g_cyc <= -q: the exception (src/kof_crash.c) goes to nat_long_tramp, that
 * keeps every register a call does not and comes back behind the trap; the pc it stacks is 0 */
__attribute__((noinline, cold, used)) static void nat_p1_long(uint32_t pc) {
    NAT_G_OUT;
    if (!(R.sys & 0x0700)) {
        int32_t l = g_cyc; uint32_t w;
        while ((w = p1_long_irq2(&l, pc))) { nat_p1_handler_r(w, pc); l = p1_long_irq2_end(); }
        g_cyc = l;
        if (l <= 0) { p1_inlong = 1; nat_p1_take_r(pc); }
    }
    NAT_G_IN;
}
#ifdef N64
uint32_t nat_long_epc;   /* (src/kof_crash.c: where the trapped code goes on) */
__asm__(".section .text.nat_long_tramp,\"ax\",@progbits\n.globl nat_long_tramp\n.type nat_long_tramp,@function\nnat_long_tramp:\n"
    ".set push\n.set noreorder\n.set noat\n"
    "addiu $sp,$sp,-208\n"
    "sd $1,48($sp)\n"
    "sd $2,56($sp)\n"
    "sd $3,64($sp)\n"
    "sd $4,72($sp)\n"
    "sd $5,80($sp)\n"
    "sd $6,88($sp)\n"
    "sd $7,96($sp)\n"
    "sd $8,104($sp)\n"
    "sd $9,112($sp)\n"
    "sd $10,120($sp)\n"
    "sd $11,128($sp)\n"
    "sd $12,136($sp)\n"
    "sd $13,144($sp)\n"
    "sd $14,152($sp)\n"
    "sd $15,160($sp)\n"
    "sd $24,168($sp)\n"
    "sd $25,176($sp)\n"
    "sd $31,184($sp)\n"
    "mflo $8\nmfhi $9\nsd $8,192($sp)\nsd $9,200($sp)\n"
    "lui $8,%hi(nat_long_epc)\nlw $8,%lo(nat_long_epc)($8)\nsw $8,32($sp)\n"
    "jal nat_p1_long\nmove $4,$0\n"
    "ld $8,192($sp)\nld $9,200($sp)\nmtlo $8\nmthi $9\n"
    /* (no interrupt between k0's load and the jump: their handler takes k0) */
    "mfc0 $8,$12\nsw $8,36($sp)\nli $9,-2\nand $8,$8,$9\nmtc0 $8,$12\nnop\nnop\nnop\nnop\n"
    "ld $1,48($sp)\n"
    "ld $2,56($sp)\n"
    "ld $3,64($sp)\n"
    "ld $4,72($sp)\n"
    "ld $5,80($sp)\n"
    "ld $6,88($sp)\n"
    "ld $7,96($sp)\n"
    "ld $8,104($sp)\n"
    "ld $9,112($sp)\n"
    "ld $10,120($sp)\n"
    "ld $11,128($sp)\n"
    "ld $12,136($sp)\n"
    "ld $13,144($sp)\n"
    "ld $14,152($sp)\n"
    "ld $15,160($sp)\n"
    "ld $24,168($sp)\n"
    "ld $25,176($sp)\n"
    "ld $31,184($sp)\n"
    "lw $26,32($sp)\nlw $27,36($sp)\naddiu $sp,$sp,208\njr $26\nmtc0 $27,$12\n"
    ".set pop\n.size nat_long_tramp,.-nat_long_tramp\n.previous\n");
#define NAT_LCK(q, pc) __asm__ volatile("tlti %0,%1" : "+r"(g_cyc) : "i"(1 - (q)) : "memory")
#else
#define NAT_LCK(q, pc) do { if (__builtin_expect(g_cyc <= -(q), 0)) nat_p1_long(pc); } while (0)
#endif
#endif
#endif
/* from the reset vector on: the code that is not inside a function (the BIOS's reset, jumps between
 * functions with no return) runs here, the functions natively */
static void nat_run_(uint32_t pc);
/* s0-s5 and s7 are the caller's again when nat_run returns (the file never saves them: g_*, nat_rb) */
#ifdef NAT_PAD
void nat_pad_test(void); volatile int nat_pad_never;   /* (below: kept by the link through this call) */
#endif
void nat_run(uint32_t pc) {
#ifdef NAT_PAD
    if (nat_pad_never) nat_pad_test();
#endif
#ifdef N64
    uint64_t sv[NAT_G_NSAVE];
    NAT_G_SAVE(sv);
    nat_rb = NEO.ram + 0x8000;
#ifdef NAT_NOTIME
    g_cyc = 0x3fffffff;   /* (no step to measure before the game's first wait: p1hw.c p1_long_left) */
#endif
    nat_run_(pc);
    NAT_G_REST(sv);
#else
#ifdef NAT_NOTIME
    g_cyc = 0x3fffffff;
#endif
    nat_run_(pc);
#endif
}
static __attribute__((noinline)) void nat_run_(uint32_t pc) {
    for (;;) {
        int r = setjmp(nat_jb);
        if (r == 1) { pc = nat_reset_cb(); continue; }
#ifdef NAT_NOTIME
        if (r == 4) { pc = nat_p1_left; g_cyc = nat_p1_cyc; }   /* (nat_p1_handler_r) */
        else
#endif
        if (r) return;
        for (;;) {
#ifdef NAT_PROFILE
            fprintf(stderr, "top %06X sp %08X cyc %llu\n", pc, R.a[7], (unsigned long long)m68k_cycles());
#endif
            nat_call_pc_r(pc);
#ifdef NAT_NOTIME
            p1_irq_end();   /* (P1's start: the state's own handler, run from here, has returned) */
#endif
            pc = nat_ret;
        }
    }
}

#endif /* NAT_OVL_PART */
#if defined(NAT_PAD) && !defined(NAT_OVL_PART)
#define NAT_PADS_(x) #x
#define NAT_PADS(x) NAT_PADS_(x)
/* a measurement's trivial change (Makefile NAT_OPT=-DNAT_PAD=BYTES): that many bytes of code no one calls ahead of
 * the generated functions, every later address in the file moved by them */
__attribute__((used, noinline)) void nat_pad_test(void) { __asm__ volatile(".space " NAT_PADS(NAT_PAD)); }
#endif
/* (both parts) M68K_EXC and an SR write in the G context */
static inline void nat_exc_g(uint32_t vec, uint32_t pc) { NAT_G_OUT; nat_exc(vec, pc); }
static inline void nat_set_sr_g(uint32_t v) { NAT_G_OUT; set_sr(v); NAT_G_IN; }

/* ---- memory: work RAM direct, the rest through the bus at the instruction's time ---- */
#define NAT_RAM(a) (((a) & 0xf00000u) == 0x100000u)
/* the inline fast path takes 0x10xxxx only (three instructions on the VR4300); the mirrors and an address with its
 * top byte set reach the work RAM through the bus (nat_nhw.c, neo_hw.c: the same bytes, no timing). On the N64 the
 * RAM's base stays in s7 for the whole file (nat_rb: declared by tools/native68k.py ahead of every function, set
 * by nat_run, the only way in from outside; the C code elsewhere saves s7 like any callee-saved register) */
#define NAT_RAMQ(a) (((a) >> 16) == 0x10u)
/* NAT_RB points 0x8000 into the RAM, so that 0x108000 plus a 16-bit displacement (the A5 accesses below) is one load
 * or store with that displacement as its offset; the -0x8000 of the other accesses folds into theirs */
#ifdef N64
#define NAT_RB nat_rb
#else
#define NAT_RB (NEO.ram + 0x8000)
#endif
typedef uint16_t nat_u16h __attribute__((aligned(2), may_alias));
typedef uint32_t nat_u32w __attribute__((aligned(4), may_alias));
#define NAT_P8(a)  (NAT_RB - 0x8000 + ((a) & 0xffffu))
#define NAT_P16(a) ((nat_u16h *)(NAT_RB - 0x8000 + ((a) & 0xfffeu)))
#define NAT_P32(a) ((nram_u32h *)(NAT_RB - 0x8000 + ((a) & 0xfffeu)))
/* acc: the microcode offsets of the access (tools/native68k.py MicroOffsets.code; for a long, access k in the low
 * half and k + 1 in the high one), handed to the bus in nat_acc; the glue on nhw (src/native/nat_nhw.c) takes one
 * half per word access, neo_hw.c ignores it */
#ifndef NAT_OVL_PART
uint32_t nat_acc;
#endif
/* the fast path (work RAM, typed big-endian loads and stores: nram.h) inline in every access; the rest out of line.
 * lp / ap: the cycle count and A7 where the caller keeps them (tools/native68k.py localize: the function's locals,
 * written back to R around the bus, which re-arms R.left) */
#define NAT_AI static inline __attribute__((always_inline))
#ifdef NAT_OVL_PART
void nat_at(int32_t il, uint32_t ipc);
__attribute__((cold)) uint32_t nat_r8_bus(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc);
__attribute__((cold)) uint32_t nat_r16_bus(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc);
__attribute__((cold)) uint32_t nat_r32_bus(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc);
__attribute__((cold)) void nat_w8_bus(uint32_t a, uint32_t v, int32_t il, uint32_t acc, uint32_t ipc);
__attribute__((cold)) void nat_w16_bus(uint32_t a, uint32_t v, int32_t il, uint32_t acc, uint32_t ipc);
__attribute__((cold)) void nat_w32_bus(uint32_t a, uint32_t v, int32_t il, uint32_t acc, uint32_t ipc);
#else
NAT_SHARED __attribute__((noinline)) void nat_at(int32_t il, uint32_t ipc) { R.ileft = il; R.ipc = ipc; }
#ifdef NAT_NHW
#include "native/nhw.h"
/* reads that touch neither the hardware's state nor its time, without the glue (nat_nhw.c mr*, which would only
 * count them and hand them to nhw_r16 / nhw.c read16, whose answers these are): the BIOS (read16: 0xc00000-0xcfffff,
 * NEO.bios every 128 KB), the backup RAM (0xd00000-0xdfffff, NEO.sram) and the P ROM's words (nhw_r16's own path:
 * 0x104-0xfffff and the bank at 0x200000-0x2fffff; a byte there is its word's half, as read16 gives it). The
 * per-frame dump records none of them (framedump_hw); x: the address's 24 bits, even */
static inline __attribute__((always_inline)) int nat_rq16(uint32_t x, uint32_t *v) {
    const uint8_t *p;
    if (x - 0xc00000u < 0x100000u) p = NEO.bios + (x & 0x1fffeu);
    else if (x - 0xd00000u < 0x100000u) p = NEO.sram + (x & 0xfffeu);
#if defined(NHW_ROM_PAGES) && !defined(NAT_NOROMPTR)   /* lane B's nhw_rom_ptr (nhw.h, lane-b d97f208): the page in memory without a call */
    else if (x - 0x104u < 0x100000u - 0x104u || x - 0x200000u < 0x100000u) {
        p = nhw_rom_ptr(x < 0x100000u ? x : NEO.bank_base + (x & 0xfffffu));
        if (!p) { *v = nhw_r16(x); return 1; }   /* not in memory: nhw_r16 fetches the page */
    }
#else
    else if (x - 0x104u < 0x100000u - 0x104u || x - 0x200000u < 0x100000u) { *v = nhw_r16(x); return 1; }
#endif
    else return 0;
    *v = (uint32_t)p[0] << 8 | p[1];
    return 1;
}
/* NAT_BUSSTAT (host, tools/check_native.sh NATIVE_BUSSTAT=FILE): each bus helper's call counted by kind (0x1nn read,
 * 0x2nn write, nn the bits), address and instruction (nathost.c nat_busstat) */
#ifdef NAT_BUSSTAT
void nat_busstat(uint32_t k, uint32_t a, uint32_t ipc);
#define NAT_BS(k, a, ipc) nat_busstat((k), (a), (ipc))
#else
#define NAT_BS(k, a, ipc) ((void)0)
#endif
/* the glue's reads (nat_r*_bus below without the reads above): functions of their own, so that the reads above take
 * no stack frame (GCC set up the glue call's frame ahead of them) */
static __attribute__((noinline)) uint32_t nat_r8_glue(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
    R.ileft = il; R.ipc = ipc; nat_acc = acc; R.left = g_left; NAT_HW_T0 uint32_t v = mr8(a); NAT_HW_T1 g_left = R.left; return v;
}
static __attribute__((noinline)) uint32_t nat_r16_glue(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
    R.ileft = il; R.ipc = ipc; nat_acc = acc; R.left = g_left; NAT_HW_T0 uint32_t v = mr16(a); NAT_HW_T1 g_left = R.left; return v;
}
static __attribute__((noinline)) uint32_t nat_r32_glue(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
    R.ileft = il; R.ipc = ipc; nat_acc = acc; R.left = g_left; NAT_HW_T0 uint32_t v = mr32(a); NAT_HW_T1 g_left = R.left; return v;
}
NAT_SHARED __attribute__((noinline)) uint32_t nat_r8_bus(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) { NAT_BS(0x108, a, ipc);
    uint32_t x = a & 0xffffffu, w;
    if (nat_rq16(x & ~1u, &w)) return (x & 1) ? (w & 0xffu) : w >> 8;
    return nat_r8_glue(a, il, ipc, acc);
}
NAT_SHARED __attribute__((noinline)) uint32_t nat_r16_bus(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) { NAT_BS(0x110, a, ipc);
    uint32_t w;
    if (nat_rq16(a & 0xfffffeu, &w)) return w;
    return nat_r16_glue(a, il, ipc, acc);
}
NAT_SHARED __attribute__((noinline)) uint32_t nat_r32_bus(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) { NAT_BS(0x120, a, ipc);
    uint32_t h, l;   /* mr32: the word at a, then the one at a + 2 */
    if (nat_rq16(a & 0xfffffeu, &h) && nat_rq16((a + 2) & 0xfffffeu, &l)) return h << 16 | l;
    return nat_r32_glue(a, il, ipc, acc);
}
#else
#ifdef NAT_NOTIME
#ifdef P1_NHW
#include "native/nhw.h"
/* (P1's cartridge: the hand functions' VRAM paths, nat_hand_pulstar.h NH_VW / nh_vbatch, at the step's one time) */
#define NAT_DUMP(w, a, d, sz)
static inline __attribute__((always_inline)) uint64_t nat_acyc(uint32_t c) { (void)c; return nhw_cyc; }
#endif
/* (P1, src/native/p1hw.c) nat_rq16 for the hand-written functions (nat_hand.h): the BIOS, the backup RAM and the P ROM
 * (all of it in NEO.rom: p1hw.c keeps it resident), else 0 */
#ifdef P1_COUNT   /* (host diagnostic: tools/recomp/p1host.c P1_COUNT, the bus writes by kind and region) */
void p1_bs(uint32_t k, uint32_t a, uint32_t ipc);
#define NAT_BS(k, a, ipc) p1_bs((k), (a), (ipc))
#else
#define NAT_BS(k, a, ipc) ((void)0)
#endif
static inline __attribute__((always_inline)) int nat_rq16(uint32_t x, uint32_t *v) {
    const uint8_t *p;
    if (x - 0xc00000u < 0x100000u) p = NEO.bios + (x & 0x1fffeu);
    else if (x - 0xd00000u < 0x100000u) p = NEO.sram + (x & 0xfffeu);
#ifdef P1_NHW   /* (the N64: the P ROM in nhw.c's pages, nhw_rom_ptr; a page not in memory: nhw_r16 fetches it, as NAT_NHW's) */
    else if (x - 0x104u < 0x100000u - 0x104u || x - 0x200000u < 0x100000u) {
        p = nhw_rom_ptr(x < 0x100000u ? x : NEO.bank_base + (x & 0xfffffu));
        if (!p) { *v = nhw_r16(x); return 1; }
    }
#else
    else if (x - 0x104u < 0x100000u - 0x104u) p = NEO.rom + x;
    else if (x - 0x200000u < 0x100000u) p = NEO.rom + NEO.bank_base + (x & 0xfffffu);
#endif
    else return 0;
    *v = (uint32_t)p[0] << 8 | p[1];
    return 1;
}
#endif
#ifdef P1_NHW   /* (the N64: the BIOS, the backup RAM and the P ROM's pages in memory without the glue, as NAT_NHW's) */
/* the P ROM's n bytes at x (24 bits, even) where they are in one page in memory (P1: none resident, nhw_page_slot 0
 * for a page not in memory), else 0: one look-up for a long */
static inline __attribute__((always_inline)) const uint8_t *nat_romp(uint32_t x, uint32_t n) {
    if (x - 0x104u >= 0x100000u - 0x104u) { if (x - 0x200000u >= 0x100000u) return 0; x = NEO.bank_base + (x - 0x200000u); }
    if (__builtin_expect(x >= 0x800000u || (x & 4095u) > 4096u - n, 0)) return 0;
    const int s = nhw_page_slot[x >> 12];
    return __builtin_expect(s > 0, 1) ? NEO.page_buf + ((uint32_t)s << 12) + (x & 4095u) - 4096 : 0;
}
typedef struct { uint32_t v; } __attribute__((packed, may_alias)) nat_u32p;
static __attribute__((noinline, cold)) uint32_t nat_r8_far(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
    { uint32_t x = a & 0xffffffu, w; if (nat_rq16(x & ~1u, &w)) return (x & 1) ? (w & 0xffu) : w >> 8; }
    R.ileft = il; R.ipc = ipc; nat_acc = acc; return mr8(a);
}
static __attribute__((noinline, cold)) uint32_t nat_r16_far(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
    { uint32_t w; if (nat_rq16(a & 0xfffffeu, &w)) return w; }
    R.ileft = il; R.ipc = ipc; nat_acc = acc; return mr16(a);
}
NAT_SHARED __attribute__((noinline)) uint32_t nat_r8_bus(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
    { const uint8_t *p = nat_romp(a & 0xfffffeu, 2u); if (__builtin_expect(p != 0, 1)) return p[a & 1u]; }
    return nat_r8_far(a, il, ipc, acc);
}
NAT_SHARED __attribute__((noinline)) uint32_t nat_r16_bus(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
    { const uint8_t *p = nat_romp(a & 0xfffffeu, 2u); if (__builtin_expect(p != 0, 1)) return *(const uint16_t *)p; }
    return nat_r16_far(a, il, ipc, acc);
}
static __attribute__((noinline, cold)) uint32_t nat_r32_far(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
    { uint32_t h, l; if (nat_rq16(a & 0xfffffeu, &h) && nat_rq16((a + 2) & 0xfffffeu, &l)) return h << 16 | l; }
    R.ileft = il; R.ipc = ipc; nat_acc = acc; return mr32(a);
}
NAT_SHARED __attribute__((noinline)) uint32_t nat_r32_bus(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
    { const uint8_t *p = nat_romp(a & 0xfffffeu, 4u); if (__builtin_expect(p != 0, 1)) return ((const nat_u32p *)p)->v; }
    return nat_r32_far(a, il, ipc, acc);
}
#else
NAT_SHARED __attribute__((noinline)) uint32_t nat_r8_bus(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) { R.ileft = il; R.ipc = ipc; nat_acc = acc; R.left = g_left; NAT_HW_T0 uint32_t v = mr8(a); NAT_HW_T1 g_left = R.left; return v; }
NAT_SHARED __attribute__((noinline)) uint32_t nat_r16_bus(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) { R.ileft = il; R.ipc = ipc; nat_acc = acc; R.left = g_left; NAT_HW_T0 uint32_t v = mr16(a); NAT_HW_T1 g_left = R.left; return v; }
NAT_SHARED __attribute__((noinline)) uint32_t nat_r32_bus(uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) { R.ileft = il; R.ipc = ipc; nat_acc = acc; R.left = g_left; NAT_HW_T0 uint32_t v = mr32(a); NAT_HW_T1 g_left = R.left; return v; }
#endif
#endif
#ifdef NAT_NHW
/* kof98-native (src/native/nat_nhw.c on nhw): the hot writes go straight to nhw.h's inline functions (lane B: the
 * same answers as nhw_w16 / nhw_w8) at the access's cycle, the instruction start (R.ileft) plus the microcode
 * offset the generated code knows (c: offset + 1 in the low byte; 0: unknown, the glue works it out). None of them
 * moves the next poll but the watchdog's kick, after which the poll is re-armed as the glue does. */
#include "native/nhw.h"
#ifdef NAT_FRAMEDUMP
void nat_dump_access(int w, uint32_t a, uint32_t d, int sz);   /* nat_nhw.c: the host's per-frame dump */
#define NAT_DUMP(w, a, d, sz) nat_dump_access((w), (a), (d), (sz))
#else
#define NAT_DUMP(w, a, d, sz)
#endif
static inline __attribute__((always_inline)) uint64_t nat_acyc(uint32_t c) { return R.cyc_base + (uint32_t)(R.irq_at - (uint32_t)R.ileft) + (c & 0xffu) - 1; }
static inline __attribute__((always_inline)) int nat_w16_hot(uint32_t a, uint32_t v, uint32_t c) {
    uint32_t m = a & 0xfe000eu;
    if (m == 0x3c0002u && c) { NAT_DUMP(1, a & 0xfffffeu, v, 2); nhw_vram_data_w((uint16_t)v, nat_acyc(c)); return 1; }
    if (m == 0x3c0000u) { NAT_DUMP(1, a & 0xfffffeu, v, 2); nhw_vram_addr_w((uint16_t)v); return 1; }
    if (m == 0x3c0004u) { NAT_DUMP(1, a & 0xfffffeu, v, 2); nhw_vram_mod_w((uint16_t)v); return 1; }
    if ((a & 0xc00000u) == 0x400000u && c) { NAT_DUMP(1, a & 0xfffffeu, v, 2); nhw_pal_w(a & 0xfffffeu, (uint16_t)v, nat_acyc(c)); return 1; }
    return 0;
}
/* the glue's writes: functions of their own, so that the hot writes above take no stack frame (GCC set up the glue
 * call's frame ahead of them) */
static __attribute__((noinline)) void nat_w8_glue(uint32_t a, uint32_t v, uint32_t acc) { nat_acc = acc; mw8(a, (uint8_t)v); }
static __attribute__((noinline)) void nat_w16_glue(uint32_t a, uint32_t v, uint32_t ipc, uint32_t acc) { R.ipc = ipc; nat_acc = acc; mw16(a, (uint16_t)v); }
static inline __attribute__((always_inline)) void nat_w8_bus_r(uint32_t a, uint32_t v, int32_t il, uint32_t ipc, uint32_t acc) {
    R.ileft = il; R.ipc = ipc;
    if ((a & 0xfe0001u) == 0x300001u && (acc & 0xffffu)) {
        NAT_DUMP(1, a & 0xffffffu, v & 0xffu, 1); nhw_watchdog_w(nat_acyc(acc)); m68k_set_irq_at(nhw_irq_at); return;
    }
    nat_w8_glue(a, v, acc);
}
static inline __attribute__((always_inline)) void nat_w16_bus_r(uint32_t a, uint32_t v, int32_t il, uint32_t ipc, uint32_t acc) {
    R.ileft = il;
    if (nat_w16_hot(a, v, acc & 0xffffu)) return;
    nat_w16_glue(a, v, ipc, acc);
}
/* a long: the high word, then the low one at a + 2 (access k + 1), as the glue's mw32 */
static inline __attribute__((always_inline)) void nat_w32_bus_r(uint32_t a, uint32_t v, int32_t il, uint32_t ipc, uint32_t acc) {
    R.ileft = il;
    if (!nat_w16_hot(a, v >> 16, acc & 0xffffu)) nat_w16_glue(a, v >> 16, ipc, acc & 0xffffu);
    if (!nat_w16_hot(a + 2, v & 0xffffu, acc >> 16)) nat_w16_glue(a + 2, v & 0xffffu, ipc + 0x01000000u, acc >> 16);
}
#else
static inline __attribute__((always_inline)) void nat_w8_bus_r(uint32_t a, uint32_t v, int32_t il, uint32_t ipc, uint32_t acc) { R.ileft = il; R.ipc = ipc; nat_acc = acc; NAT_HW_T0 mw8(a, (uint8_t)v); NAT_HW_T1 }
#if defined GAME_TURFMAST && defined NAT_NOTIME   /* (IRQ2's timer armed inside a step of more than one VBlank: p1hw.c p1_long_rearm) */
extern int32_t p1_left, p1_long_rearm(int32_t); extern int p1_rearm;
#define NAT_LONG0 p1_left = g_cyc;
#define NAT_LONG1 if (__builtin_expect(p1_rearm, 0)) g_cyc = p1_long_rearm(g_cyc);
#else
#define NAT_LONG0
#define NAT_LONG1
#endif
static inline __attribute__((always_inline)) void nat_w16_bus_r(uint32_t a, uint32_t v, int32_t il, uint32_t ipc, uint32_t acc) { R.ileft = il; R.ipc = ipc; nat_acc = acc; NAT_LONG0 NAT_HW_T0 mw16(a, (uint16_t)v); NAT_HW_T1 NAT_LONG1 }
static inline __attribute__((always_inline)) void nat_w32_bus_r(uint32_t a, uint32_t v, int32_t il, uint32_t ipc, uint32_t acc) { R.ileft = il; R.ipc = ipc; nat_acc = acc; NAT_LONG0 NAT_HW_T0 mw32(a, v); NAT_HW_T1 NAT_LONG1 }
#endif
/* the bus re-arms the next poll in R.left (the watchdog, nat_w8_bus_r): the count goes there and back around the
 * writes, and around the reads that reach the glue (the BIOS, backup RAM and P ROM reads above touch no time) */
/* (the writes' acc ahead of ipc: four arguments in registers for what the hot writes below use, the fifth, ipc, on
 * the stack for the glue alone) */
NAT_SHARED __attribute__((noinline)) void nat_w8_bus(uint32_t a, uint32_t v, int32_t il, uint32_t acc, uint32_t ipc) { NAT_BS(0x208, a, ipc); R.left = g_left; nat_w8_bus_r(a, v, il, ipc, acc); g_left = R.left; }
/* the LSPC's ports at their own addresses with the access's microcode offset known (acc's low half not 0; lane B's
 * P2): nat_w16_hot's answer without the stack frame and the count's round trip, as they write nothing that moves a
 * poll and leave the count as it is (nhw_vram_data_w's slow path ends frames: its callback reads no count); a mirror
 * of the ports, or an offset not known, goes on as before */
NAT_SHARED __attribute__((noinline)) void nat_w16_bus(uint32_t a, uint32_t v, int32_t il, uint32_t acc, uint32_t ipc) { NAT_BS(0x210, a, ipc);
#ifdef NAT_NHW
    uint32_t c = acc & 0xffffu;
    if (a == 0x3c0002u && c) { R.ileft = il; NAT_DUMP(1, a, v, 2); nhw_vram_data_w((uint16_t)v, nat_acyc(c)); return; }
    if (a == 0x3c0000u) { NAT_DUMP(1, a, v, 2); nhw_vram_addr_w((uint16_t)v); return; }
    if (a == 0x3c0004u) { NAT_DUMP(1, a, v, 2); nhw_vram_mod_w((uint16_t)v); return; }
    /* a word to the bank register (0x2ffff0-0x2fffff, 0xc3ac's MOVE.W: once per 0xc39c call): what the glue's mw16
     * does there, in its order (R.ileft, R.left, R.ipc with its access count, nat_acc's offset taken, the dump,
     * nhw.c write16's bank_w), without the glue's port decode; no port, no I/O timing, nothing else on that path */
    if ((a & 0xfffff0u) == 0x2ffff0u) {
        R.ileft = il; R.left = g_left; R.ipc = ipc + 0x01000000u; nat_acc = acc >> 16;
        NAT_DUMP(1, a & 0xfffffeu, v, 2); NEO.bank_base = neo_bank_base_of((uint16_t)v); return;
    }
#elif defined(P1_NHW)
    /* (P1's measurement cartridge: the same paths at the step's one time, nhw_cyc) */
    if (a == 0x3c0002u) { nhw_vram_data_w((uint16_t)v, nhw_cyc); return; }
    if (a == 0x3c0000u) { nhw_vram_addr_w((uint16_t)v); return; }
    if (a == 0x3c0004u) { nhw_vram_mod_w((uint16_t)v); return; }
    if ((a & 0xfffff0u) == 0x2ffff0u) { NEO.bank_base = neo_bank_base_of((uint16_t)v); return; }
#endif
    R.left = g_left; nat_w16_bus_r(a, v, il, ipc, acc); g_left = R.left;
}
/* a long to 0x3c0000: the VRAM address, then the data word at 0x3c0002 with the long's second offset */
NAT_SHARED __attribute__((noinline)) void nat_w32_bus(uint32_t a, uint32_t v, int32_t il, uint32_t acc, uint32_t ipc) { NAT_BS(0x220, a, ipc);
#ifdef NAT_NHW
    if (a == 0x3c0000u && (acc >> 16)) {
        R.ileft = il; NAT_DUMP(1, a, v >> 16, 2); nhw_vram_addr_w((uint16_t)(v >> 16));
        NAT_DUMP(1, a + 2u, v & 0xffffu, 2); nhw_vram_data_w((uint16_t)v, nat_acyc(acc >> 16)); return;
    }
    /* a long to the palette RAM with both words' microcode offsets known (0x57f0's MOVEM, a palette's 8 longs):
     * nat_w32_bus_r's two nat_w16_hot answers without their port compares (no port is at a palette address) */
    if ((a & 0xc00000u) == 0x400000u && ((a + 2u) & 0xc00000u) == 0x400000u && (acc & 0xffffu) && (acc >> 16)) {
        R.left = g_left; R.ileft = il;
        NAT_DUMP(1, a & 0xfffffeu, v >> 16, 2); nhw_pal_w(a & 0xfffffeu, (uint16_t)(v >> 16), nat_acyc(acc & 0xffffu));
        NAT_DUMP(1, (a + 2u) & 0xfffffeu, v & 0xffffu, 2); nhw_pal_w((a + 2u) & 0xfffffeu, (uint16_t)v, nat_acyc(acc >> 16));
        g_left = R.left; return;
    }
#elif defined(P1_NHW)
    if (a == 0x3c0000u) { nhw_vram_addr_w((uint16_t)(v >> 16)); nhw_vram_data_w((uint16_t)v, nhw_cyc); return; }
    if ((a & 0xc00000u) == 0x400000u && ((a + 2u) & 0xc00000u) == 0x400000u) {
        nhw_pal_w(a & 0xfffffeu, (uint16_t)(v >> 16), nhw_cyc); nhw_pal_w((a + 2u) & 0xfffffeu, (uint16_t)v, nhw_cyc); return;
    }
#endif
    R.left = g_left; nat_w32_bus_r(a, v, il, ipc, acc); g_left = R.left;
}
#endif /* NAT_OVL_PART */
/* the slow paths call the bus helpers as cold functions (nat_r16_bus_c ...: aliases in the main file, the cold
 * declarations above in a group): GCC moves the blocks that call them out of the hot code (Makefile NAT_OPT,
 * -freorder-blocks-and-partition), the helpers themselves stay as they are */
#ifdef NAT_OVL_PART
#define NAT_COLD_ALIAS(f) extern __typeof__(f) f##_c __attribute__((cold, alias(#f)));
#define nat_r8_bus_c nat_r8_bus
#define nat_r16_bus_c nat_r16_bus
#define nat_r32_bus_c nat_r32_bus
#define nat_w8_bus_c nat_w8_bus
#define nat_w16_bus_c nat_w16_bus
#define nat_w32_bus_c nat_w32_bus
#else
#define NAT_COLD_ALIAS(f) NAT_SHARED __typeof__(f) f##_c __attribute__((cold, alias(#f)));
NAT_COLD_ALIAS(nat_r8_bus) NAT_COLD_ALIAS(nat_r16_bus) NAT_COLD_ALIAS(nat_r32_bus)
NAT_COLD_ALIAS(nat_w8_bus) NAT_COLD_ALIAS(nat_w16_bus) NAT_COLD_ALIAS(nat_w32_bus)
#endif
/* an empty cold function: a path that calls it (a check point's exact run, a call that came back elsewhere) is out
 * of the hot code too */
static __attribute__((noipa, cold)) void nat_cold(void) { }
/* (the bus helpers hand g_left to R.left and back themselves, only where the glue can re-arm the poll) */
#define NAT_BUS(lp, call) ((void)(lp), (call))
#define NAT_BUSV(lp, call) do { (void)(lp); call; } while (0)
#ifdef NAT_HAND_DIFF
/* tools/recomp/nat_hand.h's check, record and replay: the generated function runs first (mode 1; 3 on a random state,
 * its writes not made) and its bus calls are logged in order with what they return and leave (g_left, R.left,
 * R.ileft, R.ipc, nat_acc); the hand path (mode 2) then makes none: each of its calls has to be the logged one (kind,
 * address, value, il, ipc, acc, g_left) and takes its result from the log */
static int nat_hand_bus_mode, nat_hand_bus_n, nat_hand_bus_i, nat_hand_bus_bad;
#define NAT_HAND_LOGN 65536
static struct nat_hand_ev { uint32_t k, a, v, ipc, acc, rv, nacc, ripc; int32_t il, left, nleft, rleft, rileft; } nat_hand_bus_log[NAT_HAND_LOGN];
static uint32_t nat_hand_bus(uint32_t k, uint32_t a, uint32_t v, int32_t il, uint32_t ipc, uint32_t acc) {
    if (nat_hand_bus_mode == 2) {
        int i = nat_hand_bus_i++;
        const struct nat_hand_ev *e = &nat_hand_bus_log[i < NAT_HAND_LOGN ? i : 0];
        if (i >= nat_hand_bus_n || i >= NAT_HAND_LOGN || e->k != k || e->a != a || e->v != v || e->il != il || e->ipc != ipc
            || e->acc != acc || e->left != g_left) {
            if (!nat_hand_bus_bad) {
                nat_hand_bus_bad = 1;
                fprintf(stderr, "  bus call %d of the hand path: %c%u %06X v=%X il=%d ipc=%08X acc=%X left=%d\n", i,
                        k & 0x100 ? 'w' : 'r', k & 0xff, a, v, il, ipc, acc, g_left);
                if (i < nat_hand_bus_n && i < NAT_HAND_LOGN)
                    fprintf(stderr, "  the generated function's: %c%u %06X v=%X il=%d ipc=%08X acc=%X left=%d\n", e->k & 0x100 ? 'w' : 'r',
                            e->k & 0xff, e->a, e->v, e->il, e->ipc, e->acc, e->left);
                else fprintf(stderr, "  the generated function made %d\n", nat_hand_bus_n);
            }
            return 0;
        }
        g_left = e->nleft; R.left = e->rleft; R.ileft = e->rileft; R.ipc = e->ripc; nat_acc = e->nacc;
        return e->rv;
    }
    int32_t left = g_left;
    uint32_t rv = 0;
    if (!(k & 0x100)) rv = k == 8 ? nat_r8_bus(a, il, ipc, acc) : k == 16 ? nat_r16_bus(a, il, ipc, acc) : nat_r32_bus(a, il, ipc, acc);
    else if (nat_hand_bus_mode != 3) {
        if (k == 0x108) nat_w8_bus(a, v, il, acc, ipc); else if (k == 0x110) nat_w16_bus(a, v, il, acc, ipc); else nat_w32_bus(a, v, il, acc, ipc);
    }
    if (nat_hand_bus_mode && nat_hand_bus_n < NAT_HAND_LOGN) {
        struct nat_hand_ev *e = &nat_hand_bus_log[nat_hand_bus_n];
        e->k = k; e->a = a; e->v = v; e->il = il; e->ipc = ipc; e->acc = acc; e->left = left; e->rv = rv;
        e->nleft = g_left; e->rleft = R.left; e->rileft = R.ileft; e->ripc = R.ipc; e->nacc = nat_acc;
    }
    if (nat_hand_bus_mode) nat_hand_bus_n++;
    return rv;
}
#undef nat_r8_bus_c
#undef nat_r16_bus_c
#undef nat_r32_bus_c
#undef nat_w8_bus_c
#undef nat_w16_bus_c
#undef nat_w32_bus_c
#define nat_r8_bus_c(a, il, ipc, acc) nat_hand_bus(8, a, 0, il, ipc, acc)
#define nat_r16_bus_c(a, il, ipc, acc) nat_hand_bus(16, a, 0, il, ipc, acc)
#define nat_r32_bus_c(a, il, ipc, acc) nat_hand_bus(32, a, 0, il, ipc, acc)
#define nat_w8_bus_c(a, v, il, acc, ipc) ((void)nat_hand_bus(0x108, a, v, il, ipc, acc))
#define nat_w16_bus_c(a, v, il, acc, ipc) ((void)nat_hand_bus(0x110, a, v, il, ipc, acc))
#define nat_w32_bus_c(a, v, il, acc, ipc) ((void)nat_hand_bus(0x120, a, v, il, ipc, acc))
#endif
/* the generated code's arguments for lp and ap: the count and A7 are g_left and g_a7 (tools/native68k.py GREGS) */
#define NAT_LP ((int32_t *)0)
#define NAT_AP ((uint32_t *)0)
NAT_AI uint32_t nat_r8(int32_t *lp, uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
    if (__builtin_expect(NAT_RAMQ(a), 1)) return *NAT_P8(a);
    return NAT_BUS(lp, nat_r8_bus_c(a, il, ipc, acc));
}
NAT_AI uint32_t nat_r16(int32_t *lp, uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
    if (__builtin_expect(NAT_RAMQ(a), 1)) return NRAM_BE16(*NAT_P16(a));
    return NAT_BUS(lp, nat_r16_bus_c(a, il, ipc, acc));
}
NAT_AI uint32_t nat_r32(int32_t *lp, uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
    if (__builtin_expect(NAT_RAMQ(a) && (a & 0xfffeu) != 0xfffeu, 1)) return NRAM_BE32(*NAT_P32(a));
    return NAT_BUS(lp, nat_r32_bus_c(a, il, ipc, acc));
}
/* NAT_WWATCH (a debugging build): each work RAM write to nat_ww(address, value, size, PC) first */
#ifdef NAT_WWATCH
void nat_ww(uint32_t a, uint32_t v, int sz, uint32_t pc);
#define NAT_WW(a, v, sz, ipc) nat_ww((a), (v), (sz), (ipc) & 0xffffffu)
#else
#define NAT_WW(a, v, sz, ipc) ((void)0)
#endif
NAT_AI void nat_w8(int32_t *lp, uint32_t a, uint32_t v, int32_t il, uint32_t ipc, uint32_t acc) {
    if (__builtin_expect(NAT_RAMQ(a), 1)) { NAT_WW(a, v, 1, ipc); *NAT_P8(a) = (uint8_t)v; return; }
    NAT_BUSV(lp, nat_w8_bus_c(a, v, il, acc, ipc));
}
NAT_AI void nat_w16(int32_t *lp, uint32_t a, uint32_t v, int32_t il, uint32_t ipc, uint32_t acc) {
    if (__builtin_expect(NAT_RAMQ(a), 1)) { NAT_WW(a, v, 2, ipc); *NAT_P16(a) = NRAM_BE16((uint16_t)v); return; }
    NAT_BUSV(lp, nat_w16_bus_c(a, v, il, acc, ipc));
}
NAT_AI void nat_w32(int32_t *lp, uint32_t a, uint32_t v, int32_t il, uint32_t ipc, uint32_t acc) {
    if (__builtin_expect(NAT_RAMQ(a) && (a & 0xfffeu) != 0xfffeu, 1)) { NAT_WW(a, v, 4, ipc); *NAT_P32(a) = NRAM_BE32(v); return; }
    NAT_BUSV(lp, nat_w32_bus_c(a, v, il, acc, ipc));
}
/* a read at an instruction whose reads go to the P ROM (tools/native68k.py ROM_SITES: the sites a capture's bus
 * statistics show there, tools/rom_sites.sh): nat_rq16's P ROM part (0x000104-0x0fffff and the bank at
 * 0x200000-0x2fffff, the page in memory: nhw_rom_ptr) inline, the same bytes nat_r*_bus returns there without a
 * call; any other address, or a page not in memory, the general access. Which sites take it only changes the time.
 * With NAT_HAND_DIFF (the generated code's bus calls, which the hand paths replay) and NAT_BUSSTAT (tools/rom_sites.sh
 * counts every read) the general access */
#if (defined(NAT_NHW) || defined(P1_NHW)) && !defined(NAT_HAND_DIFF) && !defined(NAT_BUSSTAT) && !defined(NAT_NOROMPTR)
#include "native/nhw.h"
NAT_AI const uint8_t *nat_romq(uint32_t x) {   /* x: 24 bits, even */
    if (x - 0x104u < 0x100000u - 0x104u) return nhw_rom_ptr(x);
    if (x - 0x200000u < 0x100000u) return nhw_rom_ptr(NEO.bank_base + (x & 0xfffffu));
    return 0;
}
NAT_AI uint32_t nat_r8_rom(int32_t *lp, uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
    const uint8_t *p = nat_romq(a & 0xfffffeu);
    if (__builtin_expect(p != 0, 1)) return p[a & 1u];
    return nat_r8(lp, a, il, ipc, acc);
}
NAT_AI uint32_t nat_r16_rom(int32_t *lp, uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
    const uint8_t *p = nat_romq(a & 0xfffffeu);
    if (__builtin_expect(p != 0, 1)) return (uint32_t)p[0] << 8 | p[1];
    return nat_r16(lp, a, il, ipc, acc);
}
NAT_AI uint32_t nat_r32_rom(int32_t *lp, uint32_t a, int32_t il, uint32_t ipc, uint32_t acc) {
#if defined(P1_NHW) && !defined(NAT_OVL_PART)
    { const uint8_t *r = nat_romp(a & 0xfffffeu, 4u); if (__builtin_expect(r != 0, 1)) return ((const nat_u32p *)r)->v; }
    return nat_r32(lp, a, il, ipc, acc);
#endif
    const uint8_t *p = nat_romq(a & 0xfffffeu), *q = p ? nat_romq((a + 2u) & 0xfffffeu) : 0;
    if (__builtin_expect(q != 0, 1)) return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)q[0] << 8 | q[1];
    return nat_r32(lp, a, il, ipc, acc);
}
#else
#define nat_r8_rom nat_r8
#define nat_r16_rom nat_r16
#define nat_r32_rom nat_r32
#endif
/* an access at A5 + d (tools/native68k.py A5_FAST: d a constant, -0x8000..0x7fff): with A5 at 0x108000, where kof98
 * keeps it, the address is 0x108000 + d, in work RAM: one load or store off NAT_RB, the same bytes as nat_r16 ... would
 * take (the same masks; a long at 0x10fffe goes on to the bus there too); any other A5 is the general access */
#define NAT_A5 0x108000u
_Static_assert(__builtin_offsetof(struct neo_hw, ram) % 4 == 0 && _Alignof(struct neo_hw) >= 4, "NEO.ram: the A5 longs are word loads");
#define NAT_A5OFF(d, m) ((((d) + 0x8000) & (m)) - 0x8000)
NAT_AI uint32_t nat_r8_a5(int32_t *lp, uint32_t a5, int32_t d, int32_t il, uint32_t ipc, uint32_t acc) {
    if (__builtin_expect(a5 == NAT_A5, 1)) return *(NAT_RB + NAT_A5OFF(d, 0xffff));
    return nat_r8(lp, a5 + (uint32_t)d, il, ipc, acc);
}
NAT_AI uint32_t nat_r16_a5(int32_t *lp, uint32_t a5, int32_t d, int32_t il, uint32_t ipc, uint32_t acc) {
    if (__builtin_expect(a5 == NAT_A5, 1)) return NRAM_BE16(*(nat_u16h *)(NAT_RB + NAT_A5OFF(d, 0xfffe)));
    return nat_r16(lp, a5 + (uint32_t)d, il, ipc, acc);
}
NAT_AI uint32_t nat_r32_a5(int32_t *lp, uint32_t a5, int32_t d, int32_t il, uint32_t ipc, uint32_t acc) {
    if (__builtin_expect(a5 == NAT_A5, 1) && NAT_A5OFF(d, 0xfffe) != 0x7ffe) {
        if (!(d & 3)) return NRAM_BE32(*(nat_u32w *)(NAT_RB + NAT_A5OFF(d, 0xfffe)));
        return NRAM_BE32(*(nram_u32h *)(NAT_RB + NAT_A5OFF(d, 0xfffe)));
    }
    return nat_r32(lp, a5 + (uint32_t)d, il, ipc, acc);
}
NAT_AI void nat_w8_a5(int32_t *lp, uint32_t a5, int32_t d, uint32_t v, int32_t il, uint32_t ipc, uint32_t acc) {
    if (__builtin_expect(a5 == NAT_A5, 1)) { *(NAT_RB + NAT_A5OFF(d, 0xffff)) = (uint8_t)v; return; }
    nat_w8(lp, a5 + (uint32_t)d, v, il, ipc, acc);
}
NAT_AI void nat_w16_a5(int32_t *lp, uint32_t a5, int32_t d, uint32_t v, int32_t il, uint32_t ipc, uint32_t acc) {
    if (__builtin_expect(a5 == NAT_A5, 1)) { *(nat_u16h *)(NAT_RB + NAT_A5OFF(d, 0xfffe)) = NRAM_BE16((uint16_t)v); return; }
    nat_w16(lp, a5 + (uint32_t)d, v, il, ipc, acc);
}
NAT_AI void nat_w32_a5(int32_t *lp, uint32_t a5, int32_t d, uint32_t v, int32_t il, uint32_t ipc, uint32_t acc) {
    if (__builtin_expect(a5 == NAT_A5, 1) && NAT_A5OFF(d, 0xfffe) != 0x7ffe) {
        if (!(d & 3)) *(nat_u32w *)(NAT_RB + NAT_A5OFF(d, 0xfffe)) = NRAM_BE32(v);
        else *(nram_u32h *)(NAT_RB + NAT_A5OFF(d, 0xfffe)) = NRAM_BE32(v);
        return;
    }
    nat_w32(lp, a5 + (uint32_t)d, v, il, ipc, acc);
}
NAT_AI void nat_push16(int32_t *lp, uint32_t *ap, uint32_t v, int32_t il, uint32_t ipc, uint32_t acc) { (void)ap; g_a7 -= 2; nat_w16(lp, g_a7, v, il, ipc, acc); }
NAT_AI void nat_push32(int32_t *lp, uint32_t *ap, uint32_t v, int32_t il, uint32_t ipc, uint32_t acc) { (void)ap; g_a7 -= 4; nat_w32(lp, g_a7, v, il, ipc, acc); }
NAT_AI uint32_t nat_pop16(int32_t *lp, uint32_t *ap, int32_t il, uint32_t ipc, uint32_t acc) { (void)ap; uint32_t v = nat_r16(lp, g_a7, il, ipc, acc); g_a7 += 2; return v; }
NAT_AI uint32_t nat_pop32(int32_t *lp, uint32_t *ap, int32_t il, uint32_t ipc, uint32_t acc) { (void)ap; uint32_t v = nat_r32(lp, g_a7, il, ipc, acc); g_a7 += 4; return v; }
/* the flag helpers with only the flags read afterwards (tools/native68k.py: L, the live set X 16, N 8, Z 4, V 2,
 * C 1; a constant, so each folds to the flags it writes), on the function's flag locals n_ z_ v_ c_ x_ */
#define nfl_logic(r0, m, s, L) ({ uint32_t fr_ = (r0) & (m); \
    if ((L) & 8) n_ = (fr_ & (s)) != 0; if ((L) & 4) z_ = fr_ == 0; if ((L) & 2) v_ = 0; if ((L) & 1) c_ = 0; fr_; })
#define nfl_add(d0, s0, m, s, L) ({ uint32_t fd_ = (d0) & (m), fs_ = (s0) & (m), fr_ = (fd_ + fs_) & (m); \
    if ((L) & 17) { uint32_t fc_ = (m) == 0xffffffffu ? fr_ < fd_ : ((fd_ + fs_) >> (__builtin_ctz(s) + 1)) & 1; \
                    if ((L) & 1) c_ = fc_; if ((L) & 16) x_ = fc_; } \
    if ((L) & 2) v_ = ((fs_ ^ fr_) & (fd_ ^ fr_) & (s)) != 0; if ((L) & 8) n_ = (fr_ & (s)) != 0; if ((L) & 4) z_ = fr_ == 0; fr_; })
#define nfl_sub(d0, s0, m, s, L) ({ uint32_t fd_ = (d0) & (m), fs_ = (s0) & (m), fr_ = (fd_ - fs_) & (m); \
    if ((L) & 1) c_ = fs_ > fd_; if ((L) & 16) x_ = fs_ > fd_; \
    if ((L) & 2) v_ = ((fs_ ^ fd_) & (fr_ ^ fd_) & (s)) != 0; if ((L) & 8) n_ = (fr_ & (s)) != 0; if ((L) & 4) z_ = fr_ == 0; fr_; })
#define nfl_cmp(d0, s0, m, s, L) ((void)nfl_sub(d0, s0, m, (s), (L) & 15))
#define nfl_neg(d0, m, s, L) nfl_sub(0u, d0, m, s, L)
/* LSL, LSR, ASR (m68k_rt.h f_lsl, f_lsr, f_asr) on the flag locals, for a count the code knows (tools/native68k.py:
 * an immediate, 1-8): the last bit out is bit w - cnt of the operand (LSL), bit cnt - 1 (LSR, ASR, the sign past the
 * width); the result 0 past 31 */
#define NFL_W(s) (__builtin_ctz(s) + 1)
#define nfl_sh_(r0, cb, L) ({ uint32_t sr_ = (r0); \
    if ((L) & 17) { uint32_t sc_ = (cb); if ((L) & 1) c_ = sc_; if ((L) & 16) x_ = sc_; } \
    if ((L) & 2) v_ = 0; sr_; })
#define nfl_lsl(d0, n0, m, s, L) ({ uint32_t fd_ = (d0) & (m), fn_ = (n0); \
    uint32_t fr_ = nfl_sh_(fn_ >= 32 ? 0u : (fd_ << fn_) & (m), fn_ <= (uint32_t)NFL_W(s) ? (fd_ >> (NFL_W(s) - fn_)) & 1u : 0u, L); \
    if ((L) & 8) n_ = (fr_ & (s)) != 0; if ((L) & 4) z_ = fr_ == 0; fr_; })
#define nfl_lsr(d0, n0, m, s, L) ({ uint32_t fd_ = (d0) & (m), fn_ = (n0); \
    uint32_t fr_ = nfl_sh_(fn_ >= 32 ? 0u : fd_ >> fn_, fn_ <= (uint32_t)NFL_W(s) ? (fd_ >> (fn_ - 1)) & 1u : 0u, L); \
    if ((L) & 8) n_ = (fr_ & (s)) != 0; if ((L) & 4) z_ = fr_ == 0; fr_; })
#define nfl_asr(d0, n0, m, s, L) ({ uint32_t fd_ = (d0) & (m), fn_ = (n0); \
    int32_t fs_ = (int32_t)(fd_ << (32 - NFL_W(s))) >> (32 - NFL_W(s)); \
    uint32_t fr_ = nfl_sh_((uint32_t)(fs_ >> (fn_ > 31 ? 31 : fn_)) & (m), (uint32_t)(fs_ >> (fn_ - 1 > 31 ? 31 : fn_ - 1)) & 1u, L); \
    if ((L) & 8) n_ = (fr_ & (s)) != 0; if ((L) & 4) z_ = fr_ == 0; fr_; })
NAT_AI int ncond(uint32_t n, uint32_t z, uint32_t v, uint32_t c, int cc) {
    switch (cc) {
    case 0: return 1;               case 1: return 0;
    case 2: return !c && !z;        case 3: return c || z;
    case 4: return !c;              case 5: return c;
    case 6: return !z;              case 7: return z;
    case 8: return !v;              case 9: return v;
    case 10: return !n;             case 11: return n;
    case 12: return n == v;         case 13: return n != v;
    case 14: return !z && n == v;
    default: return z || n != v;
    }
}
/* a wait loop's branch on its own test of the value w (tools/native68k.py NGen.idle_skip): TST sets N and Z from
 * w, V and C to 0; BTST only Z, and only EQ / NE loops (Z alone) are skipped */
NAT_AI int nat_idle_tst(uint32_t w, uint32_t s, int cc) { return ncond((w & s) != 0, w == 0, 0, 0, cc); }
NAT_AI int nat_idle_z(int z, int cc) { return cc == 7 ? z : !z; }
/* the flag helpers without the flags (tools/native68k.py: no instruction reads them before they are set again) */
static inline uint32_t nf_logic(uint32_t r, uint32_t m, uint32_t s) { (void)s; return r & m; }
static inline uint32_t nf_add(uint32_t d, uint32_t t, uint32_t m, uint32_t s) { (void)s; return (d + t) & m; }
static inline uint32_t nf_sub(uint32_t d, uint32_t t, uint32_t m, uint32_t s) { (void)s; return (d - t) & m; }
static inline void nf_cmp(uint32_t d, uint32_t t, uint32_t m, uint32_t s) { (void)d; (void)t; (void)m; (void)s; }
static inline uint32_t nf_neg(uint32_t d, uint32_t m, uint32_t s) { (void)s; return (0u - d) & m; }
static inline uint32_t nf_lsl(uint32_t d, uint32_t c, uint32_t m, uint32_t s) { (void)s; return c >= 32 ? 0 : ((d & m) << c) & m; }
static inline uint32_t nf_lsr(uint32_t d, uint32_t c, uint32_t m, uint32_t s) { (void)s; return c >= 32 ? 0 : (d & m) >> c; }
static inline uint32_t nf_asr(uint32_t d, uint32_t c, uint32_t m, uint32_t s) {
    d &= m; uint32_t x = (d & s) ? (d | ~m) : d;
    return (c >= 32 ? ((d & s) ? 0xffffffffu : 0u) : (uint32_t)((int32_t)x >> c)) & m;
}
static inline uint32_t nf_rol(uint32_t d, uint32_t c, uint32_t m, uint32_t s) {
    unsigned w = m == 0xffu ? 8 : m == 0xffffu ? 16 : 32; (void)s; d &= m; c %= w;
    return c ? ((d << c) | (d >> (w - c))) & m : d;
}
static inline uint32_t nf_ror(uint32_t d, uint32_t c, uint32_t m, uint32_t s) {
    unsigned w = m == 0xffu ? 8 : m == 0xffffu ? 16 : 32; (void)s; d &= m; c %= w;
    return c ? ((d >> c) | (d << (w - c))) & m : d;
}
#endif
#ifdef NAT_HOTPROF
#ifndef NAT_OVL_PART
uint32_t nat_cyc_f0, nat_cyc_f1, nat_cyc_n; int nat_cyc_cur = -1; uint64_t nat_cyc_last, nat_cyc_fr0, (*nat_cyc_acc)[3]; uint32_t nat_cyc_frame = ~0u;
#else
extern uint32_t nat_cyc_f0, nat_cyc_f1, nat_cyc_n; extern int nat_cyc_cur; extern uint64_t nat_cyc_last, nat_cyc_fr0, (*nat_cyc_acc)[3]; extern uint32_t nat_cyc_frame;
#endif
static void nat_cyc_at(int k) {
    if (!nat_cyc_acc || nat_hot_frame < nat_cyc_f0 || nat_hot_frame >= nat_cyc_f1) { nat_cyc_cur = -1; return; }
    uint64_t now = R.cyc_base + (uint32_t)(R.irq_at - (uint32_t)g_left), base = (uint64_t)(nat_hot_frame - nat_cyc_f0) * nat_cyc_n;
    if (nat_cyc_cur >= 0 && now > nat_cyc_last) nat_cyc_acc[base + (uint32_t)nat_cyc_cur][1] += now - nat_cyc_last;
    if (nat_cyc_frame != nat_hot_frame) { nat_cyc_frame = nat_hot_frame; nat_cyc_fr0 = now; }
    if (!nat_cyc_acc[base + (uint32_t)k][0]) nat_cyc_acc[base + (uint32_t)k][2] = now - nat_cyc_fr0 + 1;
    nat_cyc_acc[base + (uint32_t)k][0]++; nat_cyc_cur = k; nat_cyc_last = now;
}
#endif
