/* nsched.c: the scheduler without slices (docs/ARQ_NATIVA.md, step 2). Owner: lane A.
 * The same interface as neo_sched.c (neo_sched.h), built instead of it (tools/check_native.sh NATIVE_NSCHED=1).
 * What MAME's slices decide that the machine sees is worked out where it is needed, from the line before it,
 * by neo_sched.c's nsched code (ns_pos, the slice rules over the expiries of that line; checked as an oracle against
 * the scheduler in every capture, ARQ_NATIVA 7):
 *   - the 68000's position when IRQ1 and IRQ2 fire (sched_vbl, sched_irq2_raise);
 *   - the base the slices reach with the 68000 at p (sched_advance(p)): the timers at or before it have fired, and
 *     only those (the sound reply the 68000 reads, the DPV reload against a write of the IRQ2 control).
 * Everything else is events in time order: the zero-delay timers (in insertion order at equal times), the YM2610's
 * expiries, DPV, IRQ2; before each, the Z80 is run to its time (one run equals the slices' runs: snd_run_slice ends
 * at the same instruction boundary; an aborting run stops at the abort, recorded for ns_pos, and its timers go in
 * the queue). The 68000's unsynchronized writes (the audio ROM switch) reach the Z80 at the base of the slice they
 * are in, as there. */
#include <stdlib.h>
#include <stdio.h>
#define NSCHED_ORACLE
#define sched_init old_sched_init
#define sched_advance old_sched_advance
#define sched_advance_stale old_sched_advance_stale
#define sched_rtc_changed old_sched_rtc_changed
#define sched_sync old_sched_sync
#define sched_z80_sync old_sched_z80_sync
#define sched_zero_time old_sched_zero_time
#define sched_68k_event old_sched_68k_event
#define sched_base old_sched_base
#define sched_abort old_sched_abort
#define sched_perfect_quantum old_sched_perfect_quantum
#define sched_vbl old_sched_vbl
#define sched_reset old_sched_reset
#define sched_irq2_adjust old_sched_irq2_adjust
#define sched_irq2_raise old_sched_irq2_raise
#define sched_irq2_next old_sched_irq2_next
#define sched_irq2_busy old_sched_irq2_busy
#define sched_irq2_waiting old_sched_irq2_waiting
#include "neo_sched.c"
#undef sched_init
#undef sched_advance
#undef sched_advance_stale
#undef sched_rtc_changed
#undef sched_sync
#undef sched_z80_sync
#undef sched_zero_time
#undef sched_68k_event
#undef sched_base
#undef sched_abort
#undef sched_perfect_quantum
#undef sched_vbl
#undef sched_reset
#undef sched_irq2_adjust
#undef sched_irq2_raise
#undef sched_irq2_next
#undef sched_irq2_busy
#undef sched_irq2_waiting

static void n_extra(st_t lo, st_t hi);
static st_t n_base;                        /* the timers at or before it have fired */
static st_t n_dpv, n_vbl, n_irq2; static int n_irq2_on;
static struct { st_t at; void (*fn)(uint32_t); uint32_t arg; } n_zq[64]; static int n_zn;
static st_t n_zero_now;
static uint64_t n_iq[NIRQ2]; static int n_in;
static struct { uint64_t at; void (*fn)(uint32_t); uint32_t arg; } n_ev[NEV]; static int n_evn;
static uint64_t n_calls;

void sched_init(void) {
    ns_extra = n_extra;
    n_base = at_cyc(0);
    n_vbl = add(at_cyc(28), 0, APC - 29); n_dpv = add(at_cyc(572), 0, APC - 573);
    n_irq2_on = 0; n_zn = 0; n_in = 0; n_evn = 0;
    for (int i = 0; i < UPD4990A_TIMERS; i++) rtc_setno[i] = ~0u;
    rtc_refresh();
    sched_undecided = sched_vbl_undecided = 0; sched_slices = 0;
}
sched_time_t sched_zero_time(void) { return n_zero_now; }
sched_time_t sched_base(void) { return n_base; }
static void n_zero_add(st_t at, void (*fn)(uint32_t), uint32_t arg) {
    ne_add(NE_ZERO, at, at);
    if (n_zn == 64) { sched_undecided |= 0x80000000u; return; }
    n_zq[n_zn].at = at; n_zq[n_zn].fn = fn; n_zq[n_zn].arg = arg; n_zn++; ns_mut++;
}
void sched_z80_sync(sched_time_t t, void (*fn)(uint32_t), uint32_t arg) { n_zero_add(t, fn, arg); }
/* the Z80 to t: stops at an abort (recorded for ns_pos); 1 when it stopped short of t */
#ifdef NS_STAT   /* the Z80's runs by what asks for them: 0 a 68000 write's slice base, 1 a zero-delay timer, 2 the
 * YM2610's timer, 3 VBL, 4 DPV, 5 IRQ2, 6 n_advance's base (a 68000 access), 7 an abort's settle; how many moved the
 * Z80's time and how many stopped at an abort */
static const char *const nzs_name[8] = {"68k write base", "zero timer", "YM timer", "VBL", "DPV", "IRQ2", "advance base", "abort settle"};
static uint64_t nzs_n[8], nzs_moved[8], nzs_ab[8]; static int nzs_why; static st_t nzs_last;
__attribute__((destructor)) static void nzs_dump(void) {
    for (int i = 0; i < 8; i++) fprintf(stderr, "z80 runs %-15s %10llu, moved %10llu, aborts %8llu\n", nzs_name[i],
        (unsigned long long)nzs_n[i], (unsigned long long)nzs_moved[i], (unsigned long long)nzs_ab[i]);
}
#define NZS(w) (nzs_why = (w))
#else
#define NZS(w) ((void)0)
#endif
static int n_z80_to(st_t t) {
    if (!sched_z80.run) return 0;
    uint32_t a0 = sched_z80.aborts ? sched_z80.aborts() : 0;
    st_t z = sched_z80.run(t); sched_z80_calls++;
#ifdef NS_STAT
    nzs_n[nzs_why]++; if (z.c != nzs_last.c || z.f != nzs_last.f) nzs_moved[nzs_why]++; nzs_last = z;
    if (sched_z80.aborts && sched_z80.aborts() != a0) nzs_ab[nzs_why]++;
#endif
    if (sched_z80.aborts && sched_z80.aborts() != a0) { ne_add(NE_ZAB, sched_z80.abort_first(), z); return lt(z, t); }
    return 0;
}
/* the pending timers for ns_pos: fired ones are events (NE_ZERO, NE_YM, NE_T); these are the ones still queued */
static void n_extra(st_t lo, st_t hi) {
    for (int i = 0; i < n_zn; i++) tl_add(n_zq[i].at, lo, hi);
    if (n_irq2_on) {
        if (sched_irq2.ctrl & 0x80) tl_periodic(n_irq2, at_cyc(sched_irq2.period), lo, hi);
        else tl_add(n_irq2, lo, hi);
    }
    if (sched_irq2.ctrl & 0x40) {          /* armed by the DPV reload (n_step case 1) */
        st_t a = add(n_dpv, sched_irq2.period, 0);
        if (sched_irq2.ctrl & 0x80) tl_periodic(a, at_cyc(sched_irq2.period), lo, hi); else tl_add(a, lo, hi);
    }
    if (sched_z80.next_timer) tl_add(sched_z80.next_timer(), lo, hi);
}
/* the base the slices reach with the 68000 at p (ns_pos stopped where it would need the 68000 further) */
static st_t n_base_at(uint64_t p) {
    st_t b; ns_plim = p; ns_pos(at_cyc(p / 768 * 768 + 768), &b); ns_plim = ~0ull;
    return b;
}
/* fire the earliest timer at or before lim (MAME's order at equal expiries: the fixed timers by kind, then the
 * zero-delay ones by insertion, IRQ2, the YM2610 only when strictly earlier); the Z80 is brought to it first.
 * 0: none left */
static int n_step(st_t lim) {
    for (;;) {
        st_t t = {~0ull, 0}; int k = -1, zi = -1;
        if (!lt(lim, n_vbl)) { t = n_vbl; k = 0; }
        if (!lt(lim, n_dpv) && (k < 0 || lt(n_dpv, t))) { t = n_dpv; k = 1; }
        for (int i = 0; i < n_zn; i++)
            if (!lt(lim, n_zq[i].at) && (k < 0 || lt(n_zq[i].at, t))) { t = n_zq[i].at; k = 2; zi = i; }
        if (n_irq2_on && !lt(lim, n_irq2) && (k < 0 || lt(n_irq2, t))) { t = n_irq2; k = 3; }
        if (sched_z80.next_timer) { st_t y = sched_z80.next_timer(); if (!lt(lim, y) && (k < 0 || lt(y, t))) { t = y; k = 4; } }
        if (k < 0) return 0;
        /* the 68000's unsynchronized writes reach the Z80 at the base of their slice */
        while (n_evn && k >= 0) {
            st_t bp = n_base_at(n_ev[0].at - 1);
            if (lt(t, bp)) break;
            NZS(0); if (n_z80_to(bp)) goto again;
            void (*fn)(uint32_t) = n_ev[0].fn; uint32_t arg = n_ev[0].arg;
            for (int i = 0; i + 1 < n_evn; i++) n_ev[i] = n_ev[i + 1];
            n_evn--; ns_mut++; fn(arg);
        }
        NZS(k == 2 ? 1 : k == 4 ? 2 : k == 0 ? 3 : k == 1 ? 4 : 5);
        if (k == 2 || k == 4) { if (n_z80_to(t)) continue; }   /* an abort: its timers may come first */
        else if (n_z80_to(t)) continue;
        switch (k) {
        case 0: n_vbl = add(n_vbl, FRAME, 0); break;
        case 1:
            if (sched_irq2.ctrl & 0x40) { n_irq2_on = 1; n_irq2 = add(n_dpv, sched_irq2.period, 0); }
            n_dpv = add(n_dpv, FRAME, 0); break;
        case 2: {
            void (*fn)(uint32_t) = n_zq[zi].fn; uint32_t arg = n_zq[zi].arg;
            n_zero_now = n_zq[zi].at;
            for (int i = zi; i + 1 < n_zn; i++) n_zq[i] = n_zq[i + 1];
            n_zn--;
            if (fn) fn(arg);
            break; }
        case 3:
            ne_add(NE_T, t, t);
            if (sched_irq2.ctrl & 0x10) { if (n_in < NIRQ2) n_iq[n_in++] = ns_pos(t, 0); else sched_undecided |= 0x40000000u; }
            if (sched_irq2.ctrl & 0x80) n_irq2 = add(n_irq2, sched_irq2.period, 0); else n_irq2_on = 0;
            break;
        case 4: ne_add(NE_YM, t, t); sched_z80.fire_timer(t); break;
        }
        if (lt(n_base, t)) n_base = t;
        ns_mut++;
        return 1;
    again:;
    }
}
/* everything up to the base of the 68000 at p, to a fixed point (the Z80's aborts and timers move the base) */
/* n_base_at(p) is a function of p and of what ns_pos reads; within the loop that changes only where ns_mut counts it,
 * or in the Z80's next timer: with neither changed the base is the one just worked out (and a pass's b2 is the next
 * pass's b) */
static st_t n_ztimer(void) { return sched_z80.next_timer ? sched_z80.next_timer() : (st_t){~0ull, 0}; }
static void n_advance(uint64_t p) {
    n_calls++;
    st_t b = n_base_at(p);
    for (int guard = 0; guard < 1000; guard++) {
        unsigned m0 = ns_mut; st_t y0 = n_ztimer();
        while (n_step(b)) ;
        NZS(6); n_z80_to(b);
        while (n_step(b)) ;
        st_t y1 = n_ztimer(), b2;
        if (ns_mut == m0 && y1.c == y0.c && y1.f == y0.f) {
            b2 = b;
#ifdef NS_STAT
            { extern uint64_t nss_skip; nss_skip++; st_t b3 = n_base_at(p); if (b3.c != b.c || b3.f != b.f) { fprintf(stderr, "n_advance: base changed with nothing counted\n"); abort(); } }
#endif
        } else b2 = n_base_at(p);
        if (b2.c == b.c && b2.f == b.f) { if (lt(n_base, b)) n_base = b; return; }
        b = b2;
    }
    sched_lazy_errors++;
}
void sched_advance(uint64_t p) { n_advance(p); }
void sched_advance_stale(uint64_t p) { n_advance(p); }
int sched_rtc_changed(void) {
    for (int i = 0; i < UPD4990A_TIMERS; i++) {
        int on; uint64_t es, ea, ps, pa;
        if (upd4990a_timer(i, &on, &es, &ea, &ps, &pa) != rtc_setno[i]) return 1;
    }
    return 0;
}
static void n_settle(uint64_t a) {        /* after an abort at a: the slice ends there, its timers fire */
    st_t lim = at_cyc(a);
    while (n_step(lim)) ;
    NZS(7); n_z80_to(lim);
    while (n_step(lim)) ;
    if (lt(n_base, lim)) n_base = lim;
    rtc_refresh();
}
void sched_sync(uint64_t a, void (*fn)(uint32_t), uint32_t arg) {
    n_advance(a);
    ne_add(NE_ABZ, at_cyc(a), at_cyc(a));
    n_zero_add(at_cyc(a), fn, arg);
    n_settle(a);
}
void sched_abort(uint64_t a) { n_advance(a); ne_add(NE_AB, at_cyc(a), at_cyc(a)); n_settle(a); }
void sched_68k_event(uint64_t a, void (*fn)(uint32_t), uint32_t arg) {
    if (n_evn == NEV) { sched_undecided |= 0x80000000u; return; }
    n_ev[n_evn].at = a; n_ev[n_evn].fn = fn; n_ev[n_evn].arg = arg; n_evn++;
}
void sched_perfect_quantum(uint64_t a) { ne_add(NE_PQ, at_cyc(a), add(at_cyc(a), 600, 200)); }
uint64_t sched_vbl(uint64_t L) {
    SCOUNT(frames);
    rtc_refresh();
    uint64_t p = L + 29;
    n_advance(p);
    st_t T = add(at_cyc(L + 28), 0, APC - 29);
    if (lt(n_base, T)) return p;           /* the slices do not reach it with the 68000 there */
    return ns_pos(T, 0);
}
void sched_reset(uint64_t a) { n_advance(a); }
void sched_irq2_adjust(uint64_t a, uint64_t at) {
    n_advance(a);
    sched_undecided |= 0x20000000u;       /* LOAD_RELATIVE: not in Pulstar's captures; its abort is not modelled */
    n_irq2_on = 1; n_irq2 = at_cyc(at);
}
int sched_irq2_raise(uint64_t *at) {
    if (!n_in) return 0;
    *at = n_iq[0];
    for (int i = 0; i + 1 < n_in; i++) n_iq[i] = n_iq[i + 1];
    n_in--;
    return 1;
}
uint64_t sched_irq2_next(void) {
    uint64_t t = ~0ull;
    if (n_irq2_on) t = n_irq2.c + (n_irq2.f != 0);
    if (sched_irq2.ctrl & 0x40) { uint64_t d = n_dpv.c + (n_dpv.f != 0); if (d < t) t = d; }
    return t;
}
int sched_irq2_busy(void) { return n_irq2_on || n_in || (sched_irq2.ctrl & 0x40); }
int sched_irq2_waiting(void) { return n_in; }
__attribute__((destructor)) static void n_print(void) {
    fprintf(stderr, "nsched: %llu advances, %llu Z80 runs, undecided %08x, errors %u\n", (unsigned long long)n_calls,
            (unsigned long long)sched_z80_calls, (unsigned)sched_undecided, (unsigned)sched_lazy_errors);
}
