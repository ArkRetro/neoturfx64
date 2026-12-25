/* MAME 0.264's scheduler for the kof98 machine: see neo_sched.h. */
#include "neo_sched.h"
#include "upd4990a.h"
#include <string.h>
#include <stdlib.h>
#if defined(SCHED_WINRUN_CHECK) && !defined(SCHED_COUNT)
#define SCHED_COUNT
#endif
#ifdef SCHED_COUNT
sched_count_t sched_count;
#define SCOUNT(x) (sched_count.x++)
#else
#define SCOUNT(x) ((void)0)
#endif

#define APC SCHED_APC
#define FRAME 202752u                     /* cycles: 264 lines of 768 */
#define NEVER (~0ull)

sched_z80_t sched_z80;
uint32_t sched_undecided, sched_vbl_undecided;
uint64_t sched_slices;

typedef sched_time_t st_t;
static int lt(st_t x, st_t y) { return x.c < y.c || (x.c == y.c && x.f < y.f); }
/* (the VR4300 divides 64 bits in software-like time: the common case,
 * df < APC, carries with one compare) */
static st_t add(st_t x, uint64_t dc, uint64_t df) {
    x.c += dc;
    if (df < APC) { x.f += df; if (x.f >= APC) { x.f -= APC; x.c++; } return x; }
    x.f += df; x.c += x.f / APC; x.f %= APC; return x;
}
static st_t at_cyc(uint64_t c) { st_t t = {c, 0}; return t; }
/* attotime (seconds, attoseconds) -> cycles + attoseconds: 1 s = 12000000 * APC + 4000000 */
static st_t from_atto(uint64_t s, uint64_t a) { st_t t = {s * 12000000u, 0}; return add(t, 0, s * 4000000u + a); }
#ifdef NSCHED_ORACLE
enum { NE_ZERO, NE_YM, NE_AB, NE_ABZ, NE_PQ, NE_ZAB, NE_T };
static void ne_add(int kind, st_t at, st_t z);
static void ns_check(int k, st_t T, uint64_t got);
#define NREC(k, at, z) ne_add(k, at, z)
#else
#define NREC(k, at, z) ((void)0)
#endif

/* ---- timers ---- */
enum { T_LINE, T_VBL, T_DPV, T_STREAM, T_ZERO, T_IRQ2, T_RTC, NFIX = T_RTC + UPD4990A_TIMERS };
static struct { st_t at, per; int on; } tm[NFIX];
static int hd = -1;                       /* the earliest of tm[]; -1: to be found again */
/* while hd >= 0: the timers on, in the order of (expiry, index), which is the order head_slow's scan picks them in
 * (the earliest; of equal expiries the lowest index); hd = ord[0]. timer_step keeps it when it steps the head,
 * moving that one timer to its new place; every other change of tm[] sets hd = -1 and head_slow builds it again */
static int8_t ord[NFIX]; static int ord_n;
static uint32_t rtc_setno[UPD4990A_TIMERS];
/* zero-delay timers (synchronize): in insertion order, which is MAME's for
 * equal expiries; tm[T_ZERO] mirrors the earliest */
#define NZERO 16
static struct { st_t at; void (*fn)(uint32_t); uint32_t arg; } zq[NZERO];
static int zero_n;
static void zero_head(void) {
    hd = -1;
    tm[T_ZERO].on = zero_n > 0;
    for (int i = 0; i < zero_n; i++) if (i == 0 || lt(zq[i].at, tm[T_ZERO].at)) tm[T_ZERO].at = zq[i].at;
}
/* the expiry of the zero-delay timer whose callback runs (device_scheduler::time() in a callback): what a
 * synchronize() made by that callback expires at (sched_zero_time) */
static st_t zero_now;
sched_time_t sched_zero_time(void) { return zero_now; }
static void zero_add(st_t at, void (*fn)(uint32_t), uint32_t arg) {
    if (zero_n == NZERO) { sched_undecided |= 0x80000000u; return; }
    NREC(NE_ZERO, at, at);
    zq[zero_n].at = at; zq[zero_n].fn = fn; zq[zero_n].arg = arg; zero_n++; zero_head();
}
static void zero_fire(void) {             /* the earliest (first inserted among equals) */
#ifdef SCHED_STATS
    st_stats.zero_fires++;
#endif
    int b = 0;
    for (int i = 1; i < zero_n; i++) if (lt(zq[i].at, zq[b].at)) b = i;
    void (*fn)(uint32_t) = zq[b].fn; uint32_t arg = zq[b].arg;
    zero_now = zq[b].at;
    for (int i = b; i + 1 < zero_n; i++) zq[i] = zq[i + 1];
    zero_n--; zero_head();
    if (fn) fn(arg);
}
/* the 68000's writes the Z80's slice sees without a synchronize (the
 * audio ROM switch): applied before the Z80 runs the slice they are in */
#define NEV 16
static struct { uint64_t at; void (*fn)(uint32_t); uint32_t arg; } evq[NEV];
static int ev_n;

/* the uPD4990A's timers as last set (adjust, enable): the scheduler's copy
 * fires on its own (upd4990a.c fires its copy at the 68000's accesses) */
static void rtc_refresh(void) {
    for (int i = 0; i < UPD4990A_TIMERS; i++) {
        int on; uint64_t es, ea, ps, pa;
        uint32_t n = upd4990a_timer(i, &on, &es, &ea, &ps, &pa);
        if (n == rtc_setno[i]) continue;
        rtc_setno[i] = n; hd = -1;
        tm[T_RTC + i].on = on; tm[T_RTC + i].at = from_atto(es, ea); tm[T_RTC + i].per = from_atto(ps, pa);
    }
}
/* ---- the Z80 run lazily (sched_lazy; docs/CPU.md 8) ---- */
#ifndef SCHED_LAZY_DEFAULT
#define SCHED_LAZY_DEFAULT 1
#endif
int sched_lazy = SCHED_LAZY_DEFAULT; uint32_t sched_lazy_errors, sched_lazy_replays; uint64_t sched_z80_calls;
static int ym_frozen; static st_t ym_saved;       /* the YM2610's next expiry as it was at the window's start */
/* head: the earliest of tm[] (hd) and the YM2610's next expiry, a function of the state alone. The YM2610's is the
 * last value while its timers are unchanged (timer_gen); the common case, hd known and that value current, inline,
 * the rest in head_slow (the same result) */
static st_t yc; static uint32_t yc_gen; static int yc_ok;
static __attribute__((noinline)) int head_slow(st_t *t) {
    int b = hd;
    if (b < 0) {
        /* insertion by (expiry, index): i rises, so an equal expiry goes after the ones already there */
        ord_n = 0;
        for (int i = 0; i < NFIX; i++) {
            if (!tm[i].on) continue;
            int k = ord_n++;
            while (k > 0 && lt(tm[i].at, tm[ord[k - 1]].at)) { ord[k] = ord[k - 1]; k--; }
            ord[k] = (int8_t)i;
        }
        b = hd = ord[0];
    }
    *t = tm[b].at;                        /* the line timer is always on */
    if (sched_z80.next_timer) {
        st_t z;
        if (ym_frozen) z = ym_saved;
        else if (sched_z80.timer_gen) {   /* the last value while the chip's timers are unchanged */
            if (!yc_ok || *sched_z80.timer_gen != yc_gen) { yc = sched_z80.next_timer(); yc_gen = *sched_z80.timer_gen; yc_ok = 1; }
            z = yc;
        } else z = sched_z80.next_timer();
        if (lt(z, *t)) { *t = z; b = NFIX; }
    }
    return b;
}
#ifdef SCHED_ORD_CHECK
/* make the host check with NATIVE_SCHED_CFLAGS=-DSCHED_ORD_CHECK: the head kept by ord against a full scan */
#include <stdio.h>
#include <stdlib.h>
static void ord_check(void) {
    if (hd < 0) return;
    int b = -1;
    for (int i = 0; i < NFIX; i++) if (tm[i].on && (b < 0 || lt(tm[i].at, tm[b].at))) b = i;
    int n = 0; for (int i = 0; i < NFIX; i++) n += tm[i].on != 0;
    if (b != hd || n != ord_n) { fprintf(stderr, "sched ord check: head %d, scan %d, on %d, ord_n %d\n", hd, b, n, ord_n); abort(); }
}
#else
#define ord_check() ((void)0)
#endif
static inline __attribute__((always_inline)) int head(st_t *t) {
    SCOUNT(head); ord_check();
    int b = hd;
    if (__builtin_expect(b < 0 || ym_frozen || !yc_ok || !sched_z80.next_timer || !sched_z80.timer_gen || *sched_z80.timer_gen != yc_gen, 0))
        return head_slow(t);
    *t = tm[b].at;
    if (lt(yc, *t)) { *t = yc; b = NFIX; }
    return b;
}

/* ---- quanta: the default (1/60 s, never expires) and perfect_quantum's
 * (requested 0: actual = the minimum, the 2nd smallest minimum_quantum:
 * the Z80's 2 x 250000000000 as) ---- */
#define Q_DEFAULT 16666666666666666ull    /* HZ_TO_ATTOSECONDS(60) */
#define Q_PERFECT 500000000000ull
/* the same in cycles + attoseconds */
#define Q_DEFAULT_C 200000u
#define Q_DEFAULT_F 66666u
#define Q_PERFECT_C 6u
#define Q_PERFECT_F 2u
_Static_assert(Q_DEFAULT_C * APC + Q_DEFAULT_F == Q_DEFAULT && Q_PERFECT_C * APC + Q_PERFECT_F == Q_PERFECT && 600 * APC + 200 == 50000000000000ull, "quanta");
static int pq_on; static st_t pq_expire;
static int ts_entry;                      /* at timeslice()'s entry: after execute_timers */

/* ---- the devices ---- */
static st_t base;                         /* m_basetime */
#ifdef SCHED_STATS
sched_stats_t st_stats; static st_t st_cur_target; static int st_in_run;
static int head68(void) {                 /* the earliest timer of the 68000's side */
    int b = -1;
    for (int i = 0; i < NFIX; i++) if (tm[i].on && (b < 0 || lt(tm[i].at, tm[b].at))) b = i;
    return b;
}
#endif
static uint64_t pos;                      /* the 68000's local time (cycles) */
static uint64_t ab_at; static int ab_n; static void (*ab_fn)(uint32_t); static uint32_t ab_arg, ab_zero;   /* the abort the 68000 made ahead of the scheduler */
static uint64_t vbl_pos; static int vbl_fired;
/* the display position interrupt (neogeo.cpp display_position_interrupt_callback / _vblank_callback): its raises
 * (the 68000's position when the timer fired with IRQ2CTRL_ENABLE), oldest first, until nhw takes them */
sched_irq2_t sched_irq2;
#define NIRQ2 8
static uint64_t irq2_q[NIRQ2]; static st_t irq2_t[NIRQ2]; static int irq2_n;
static int replay; static st_t ab_end, ab_first;   /* an abort found by flush(), to be put in its slice */
static int in_flush;                      /* the Z80's synchronize timers wait for their slice */
#define NSYNC 4
static struct { st_t at; void (*fn)(uint32_t); uint32_t arg; } sync_q[NSYNC];
static int sync_n;
static void win_open(void);

void sched_init(void) {
    for (int i = 0; i < NFIX; i++) tm[i].on = 0;
    hd = -1;
    tm[T_LINE].on = 1; tm[T_LINE].at = at_cyc(0); tm[T_LINE].per = at_cyc(768);
    /* VBSTART (line 240, power-on cycle 0) + from_ticks(58, 24 MHz) = 29 cycles less 29 as */
    tm[T_VBL].on = 1; tm[T_VBL].at = add(at_cyc(28), 0, APC - 29); tm[T_VBL].per = at_cyc(FRAME);
    /* + from_ticks(1146, 24 MHz) = 573 cycles less 573 as */
    tm[T_DPV].on = 1; tm[T_DPV].at = add(at_cyc(572), 0, APC - 573); tm[T_DPV].per = at_cyc(FRAME);
    /* STREAMS_UPDATE_ATTOTIME = from_hz(50) = 2e16 as = 240000 cycles + 80000 as */
    tm[T_STREAM].on = 1; tm[T_STREAM].at = add(at_cyc(240000), 0, 80000); tm[T_STREAM].per = add(at_cyc(240000), 0, 80000);
    zero_n = 0; ev_n = 0; zero_head();
    irq2_n = 0;
    for (int i = 0; i < UPD4990A_TIMERS; i++) rtc_setno[i] = ~0u;
    rtc_refresh();
    pq_on = 0; ts_entry = 1; base = at_cyc(0); pos = 0; ab_n = 0;
    sched_undecided = sched_vbl_undecided = 0; sched_slices = 0;
}

/* execute_timers: every timer at or before the base time, in order */
static int flush(void);
/* a timer of the 68000's side fired with no callback of its own (or after it): the next expiry, or off for a one-shot
 * of the uPD4990A (execute_timers, win_run) */
/* (b is the head, hd, wherever this is called with hd >= 0: its place in ord is the first; it moves past the timers
 * now before it by (expiry, index), the others keep their order) */
static inline __attribute__((always_inline)) void timer_step(int b) {
#ifdef SCHED_COUNT
    sched_count.fires[b < 15 ? b : 15]++;
#endif
    st_t p = tm[b].per;
    if (b >= T_RTC && p.c == 0 && p.f == 0) {
        tm[b].on = 0;
        if (hd == b) { for (int i = 0; i + 1 < ord_n; i++) ord[i] = ord[i + 1]; hd = --ord_n ? ord[0] : -1; }
        else hd = -1;
        return;
    }
    tm[b].at = add(tm[b].at, p.c, p.f);
    if (hd != b) { hd = -1; return; }
    st_t a = tm[b].at; int i = 0;
    while (i + 1 < ord_n) {
        int x = ord[i + 1];
        if (!(lt(tm[x].at, a) || (x < b && !lt(a, tm[x].at)))) break;
        ord[i] = (int8_t)x; i++;
    }
    ord[i] = (int8_t)b; hd = ord[0];
}
static int win, win_n;                    /* a window is open; slices whose Z80 run is deferred in it */
static int execute_timers(void) {
    ts_entry = 1;
    for (;;) {
        st_t t; int b = head(&t);
        if (lt(base, t)) return 0;
        /* the Z80 sees these: it is brought up to the base first */
        if ((b == NFIX || b == T_ZERO) && win_n) { if (flush()) return 1; continue; }
        if (b == NFIX) {
#ifdef SCHED_STATS
            st_stats.ym_fires++;
#endif
            NREC(NE_YM, t, t); SCOUNT(fires[15]);
            sched_z80.fire_timer(t); continue; }
        if (b == T_ZERO) { SCOUNT(fires[T_ZERO]); zero_fire(); continue; }
        if (b == T_VBL) { vbl_pos = pos; vbl_fired = 1; if (pq_on && !sched_z80.run) sched_vbl_undecided++; }
        if (b == T_IRQ2) {
            /* display_position_interrupt_callback: IRQ2 pending with ENABLE; AUTOLOAD_REPEAT adjusts the timer to
             * now (its expiry) + (counter + 1) pixel clocks; else it was a one-shot */
            hd = -1; SCOUNT(fires[T_IRQ2]);
            NREC(NE_T, t, t);
            if (sched_irq2.ctrl & 0x10) { if (irq2_n < NIRQ2) { irq2_t[irq2_n] = t; irq2_q[irq2_n++] = pos; } else sched_undecided |= 0x40000000u; }
            if (sched_irq2.ctrl & 0x80) tm[T_IRQ2].at = add(tm[T_IRQ2].at, sched_irq2.period, 0);
            else tm[T_IRQ2].on = 0;
            continue;
        }
        if (b == T_DPV && (sched_irq2.ctrl & 0x40)) {
            /* display_position_vblank_callback with AUTOLOAD_VBLANK: the IRQ2 timer to now + (counter + 1) */
            tm[T_IRQ2].on = 1; tm[T_IRQ2].at = add(tm[T_DPV].at, sched_irq2.period, 0); hd = -1;
        }
        timer_step(b);
    }
}

/* Whole lines with the 68000 alone (no Z80, no perfect quantum, no
 * synchronize, abort or pending write) and no IRQ1 in them, in one step.
 * The line start L is an exact cycle and the slice ending there takes the
 * 68000 to L (d = cycles to L, no carry), or leaves it where it stands if
 * it is at L already. The slices of the other timers inside the line
 * (uPD4990A, DPV, stream: none has a callback here) take it at most to the
 * cycle after their expiry, which is not past L. So after the line timer
 * fires, base = L and the 68000 is at L whatever those timers did. They
 * only need to be moved past L, firing in place as execute_timers would. */
static int line_run(uint64_t p) {
    if (sched_z80.next_timer || pq_on || ab_n || ev_n || zero_n) return 0;
    /* a Z80 whose runs do nothing before idle (their slices end at line starts before it) is no Z80 here */
    uint64_t idle = NEVER;
    if (sched_z80.run) { if (!sched_z80.idle_until || sched_z80.aborts) return 0; idle = sched_z80.idle_until(); }
    int n = 0;
    for (;;) {
        st_t L = tm[T_LINE].at;           /* f == 0 */
        /* (the IRQ2 timer, whose raise takes the 68000's position, and the DPV timer when its callback adjusts the
         * IRQ2 timer, stop the run as the IRQ1 timer does) */
        st_t stop = tm[T_VBL].at;
        if (tm[T_IRQ2].on && lt(tm[T_IRQ2].at, stop)) stop = tm[T_IRQ2].at;
        if ((sched_irq2.ctrl & 0x40) && lt(tm[T_DPV].at, stop)) stop = tm[T_DPV].at;
        if (L.c > p || L.c >= idle || pos > L.c || !lt(base, L) || lt(stop, L)) break;
        uint64_t lim = p < stop.c ? p : stop.c;   /* the last line start allowed */
        if (lim >= idle) lim = idle - 1;
        /* the lines up to lim all at once: whatever other timers expire inside them, each line ends with the
         * 68000 at its start (above); those timers fire in place, moved past the last line start */
        uint64_t k = lim > L.c ? (lim - L.c) / 768 : 0;
        L.c += k * 768;
        for (int i = 0; i < NFIX; i++) {
            if (i == T_LINE || !tm[i].on) continue;
            while (tm[i].on && lt(tm[i].at, L)) {
                st_t q = tm[i].per;
                if (q.c == 0 && q.f == 0) tm[i].on = 0;
                else tm[i].at = add(tm[i].at, q.c, q.f);
            }
        }
        pos = L.c; base = L; tm[T_LINE].at.c = L.c + 768; n += 1 + (int)k;
    }
    if (!n) return 0;
#ifdef SCHED_COUNT
    sched_count.lines += (uint64_t)n;
#endif
    hd = -1; ts_entry = 1; sched_slices += n;
    return 1;
}

/* ---- the parts of a slice (slice, and win_run's slices) ---- */
static st_t win_last;                     /* the last deferred target */
/* the slice's end before the 68000 and the Z80: the next timer h, or the quantum's end if earlier */
static inline __attribute__((always_inline)) st_t slice_target(st_t h) {
    st_t target = pq_on ? add(base, Q_PERFECT_C, Q_PERFECT_F) : add(base, Q_DEFAULT_C, Q_DEFAULT_F);
    if (lt(h, target)) target = h;
    return target;
}
/* the 68000 to the target: 0 when it has not got as far (p: the cycle it has reached), else its position, and the
 * target where it stopped short (an abort, or a target with attoseconds it does not reach) */
static inline __attribute__((always_inline)) int slice_68k(st_t *tp, uint64_t p) {
    st_t target = *tp;
    /* the 68000: cycles = (delta >> divshift) / divisor, divshift 6, divisor 1302083333 */
    if (target.c >= pos) {                /* (the 68000 can stand past the target: no cycle then) */
        /* delta = d * APC + f; (delta >> 6) / 1302083333 = delta / 83333333312
         * = d + ((21 d + f) >= 83333333312) while 21 d + f < 2 * 83333333312 */
        uint64_t d = target.c - pos;
        if (d >= 1) {                     /* delta >= APC */
            uint64_t e = pos + d + (21 * d + target.f >= 83333333312ull);
            int cut = ab_n && ab_at <= e;
            if (!cut && e > p) return 0;
            if (cut) {                    /* abort_timeslice: the 68000 stops where it wrote */
                e = ab_at; ab_n = 0;
                if (ab_zero) zero_add(at_cyc(e), ab_fn, ab_arg);
            }
            pos = e;
            if (lt(at_cyc(pos), target)) target = lt(at_cyc(pos), base) ? base : at_cyc(pos);
        }
    }
    *tp = target;
    return 1;
}
/* the Z80's run in a window: deferred to its end */
#ifdef SCHED_COUNT
static st_t wd_t[1 << 16];
static inline __attribute__((always_inline)) st_t win_defer(st_t target) { if (win_n < (1 << 16)) wd_t[win_n] = target; win_n++; win_last = target; return target; }
#else
static inline __attribute__((always_inline)) st_t win_defer(st_t target) { win_n++; win_last = target; return target; }
#endif
#ifdef NSCHED_ORACLE
static struct { st_t b; uint64_t pos; } ns_sl[16]; static unsigned ns_sln;
#endif
static inline __attribute__((always_inline)) void slice_end(st_t target) {
    base = target; sched_slices++;
#ifdef NSCHED_ORACLE
    ns_sl[ns_sln % 16].b = target; ns_sl[ns_sln % 16].pos = pos; ns_sln++;
#endif
}

/* The slices of a window up to a timer that does something, in one loop (docs/CPU.md 8, "Tramos sin efecto"):
 * with the Z80 deferred (win, no replay), no perfect quantum, no abort of the 68000's and none of its
 * unsynchronized writes waiting, a slice whose timers have no callback here (the line, the stream, the uPD4990A's
 * copies, DPV without AUTOLOAD_VBLANK) is: its target, the 68000's position (slice_68k), the deferred run
 * (win_defer), the base (slice_end) and the timers at the base stepped on (timer_step), as slice and
 * execute_timers do with the same functions, only without their calls and checks. Every slice is still taken,
 * one by one: each one's 68000 position (the carry of 21 d + f) and, if the Z80 aborts in the window, flush's
 * replay of them, are as before. Stops before anything else: the IRQ1 and IRQ2 timers, DPV with
 * AUTOLOAD_VBLANK, the YM2610, a zero-delay timer, a 68000 not as far (slice returns 0 there). max: the slices to
 * take at most. -1: slice returns 0; 0: nothing done; n: n slices taken (the last one's timers through
 * execute_timers when one of them is not quiet; with chk, -2 there instead, execute_timers not called). */
static int quiet(int b) {
    return b == T_LINE || b == T_STREAM || (b >= T_RTC && b < NFIX) || (b == T_DPV && !(sched_irq2.ctrl & 0x40));
}
#if defined(SCHED_STATS) || defined(SCHED_NO_WINRUN)
static int win_run(uint64_t p, int max, int chk) { (void)p; (void)max; (void)chk; return 0; }
#else
static int win_run(uint64_t p, int max, int chk) {
    if (!win || replay || pq_on || ab_n || ev_n) return 0;
    int n = 0; SCOUNT(wr_calls);
    /* Within the run nothing changes the YM2610's next expiry (the Z80 is deferred: it does not run, and the chip's
     * timers are not touched) nor which timers are quiet (sched_irq2.ctrl): head() once, then its result read from
     * ord's head and the expiry kept, as head() would (hd stays valid: timer_step keeps it; if not, head() again) */
    st_t yz = {0, 0}; int ym = 0;
    { st_t t0; head(&t0); }
    if (sched_z80.next_timer) { ym = 1; yz = ym_frozen ? ym_saved : sched_z80.timer_gen ? yc : sched_z80.next_timer(); }
    uint32_t qm = 1u << T_LINE | 1u << T_STREAM | ((1u << UPD4990A_TIMERS) - 1u) << T_RTC | (sched_irq2.ctrl & 0x40 ? 0u : 1u << T_DPV);
#define PK(tp) (hd < 0 ? head(tp) : (*(tp) = tm[hd].at, ym && lt(yz, *(tp)) ? (*(tp) = yz, NFIX) : hd))
    while (n < max) {
        int te = ts_entry;
        ts_entry = 0;                     /* (slice's entry: no perfect quantum to reclaim) */
        st_t h; int b = PK(&h);
        if (!lt(base, h) || !(qm >> b & 1)) { ts_entry = te; if (!n) SCOUNT(wr_none); break; }   /* (slice takes it as it stands) */
        st_t target = slice_target(h);
        if (!slice_68k(&target, p)) { SCOUNT(wr_short); if (!n) return -1; ts_entry = te; return n; }   /* (slice returns 0 at the next call) */
        win_defer(target);
        slice_end(target);
        SCOUNT(winrun);
        n++;
        st_t t; PK(&t);
        if (lt(base, t)) continue;
        ts_entry = 1;                     /* execute_timers */
        for (;;) {
            int b2 = PK(&t);
            if (lt(base, t)) break;
            if (!(qm >> b2 & 1)) { if (chk) return -2; execute_timers(); return n; }
            timer_step(b2);
        }
    }
#undef PK
    return n;
}
#endif

/* one pass of timeslice()'s loop; 0 when the 68000 has not got as far as
 * the slice needs (p: the cycle it has reached, its aborts before p known) */
static int slice_rest(uint64_t p);
#ifdef SCHED_WINRUN_CHECK
static int slice_check(uint64_t p);
#endif
static int slice(uint64_t p) {
    SCOUNT(slice);
    if (line_run(p)) return 1;
#ifdef SCHED_WINRUN_CHECK
    return slice_check(p);
#else
    { int r = win_run(p, 1 << 30, 0); if (r) return r > 0; }
    return slice_rest(p);
#endif
}
static int slice_rest(uint64_t p) {
    SCOUNT(rest);
    /* expired quanta are reclaimed at timeslice()'s entry only, not in its
     * loop: a perfect quantum lasts to the first timer fired after it ends */
    if (ts_entry) { ts_entry = 0; if (pq_on && !lt(base, pq_expire)) pq_on = 0; }
    st_t h; head(&h);
    /* a window opens where the Z80 may stay behind: no perfect quantum
     * (its target moves with the Z80's end), no abort to replay */
    if (sched_lazy && !win && !replay && !pq_on && sched_z80.run && sched_z80.aborts) win_open();
    if (!lt(base, h)) { execute_timers(); return 1; }
    st_t target = slice_target(h);
    if (!slice_68k(&target, p)) return 0;
    /* the 68000's unsynchronized writes up to where it stopped, then the Z80 */
    if (win_n && ev_n && evq[0].at <= pos && flush()) return 1;   /* the Z80 at the base first */
    while (ev_n && evq[0].at <= pos) {
        void (*fn)(uint32_t) = evq[0].fn; uint32_t arg = evq[0].arg;
        for (int i = 0; i + 1 < ev_n; i++) evq[i] = evq[i + 1];
        ev_n--; fn(arg);
    }
    if (sched_z80.run) {
#ifdef SCHED_STATS
        st_t y0; int yon0 = sched_z80.next_timer != 0; if (yon0) y0 = sched_z80.next_timer();
        st_stats.runs++; st_cur_target = target; st_in_run = 1;
#endif
        st_t z;
        if (win) z = win_defer(target);   /* deferred */
        else if (replay && !lt(target, ab_first)) {
            /* the slice whose run executes the aborting instruction: the
             * Z80 stopped after it (z_end) and its synchronize timers go in now */
            replay = 0; ym_frozen = 0; z = ab_end; NREC(NE_ZAB, ab_first, ab_end);
            for (int i = 0; i < sync_n; i++) zero_add(sync_q[i].at, sync_q[i].fn, sync_q[i].arg);
            sync_n = 0;
        } else {
#ifdef NSCHED_ORACLE
            uint32_t a0 = sched_z80.aborts ? sched_z80.aborts() : 0;
#endif
            z = sched_z80.run(target); sched_z80_calls++;
#ifdef NSCHED_ORACLE
            if (sched_z80.aborts && sched_z80.aborts() != a0) NREC(NE_ZAB, sched_z80.abort_first(), z);
#endif
        }
#ifdef SCHED_STATS
        st_in_run = 0;
        if (lt(z, target)) { st_stats.clamps++; if (pq_on) st_stats.clamps_pq++; }
        if (yon0) { st_t y1 = sched_z80.next_timer(); if (y1.c != y0.c || y1.f != y0.f) {
            st_stats.ym_changes++;
            /* a new expiry before the next 68000-side timer: it cuts the 68000's next slice */
            st_t h68 = tm[head68()].at; if (lt(y1, h68)) st_stats.ym_cuts++; } }
        if (pq_on) st_stats.runs_pq++;
#endif
        if (lt(z, target)) target = lt(z, base) ? base : z;
    } else if (pq_on) sched_undecided++;
    slice_end(target);
    st_t h2; head(&h2);
    if (!lt(base, h2)) execute_timers();
    return 1;
}

/* the window: the scheduler's state at its start, to come back to when the
 * Z80, run at its end in one go, aborted inside it */
static struct {
    __typeof__(tm) tm; int hd; __typeof__(ord) ord; int ord_n; __typeof__(zq) zq; int zero_n; __typeof__(evq) evq; int ev_n;
    int pq_on; st_t pq_expire; int ts_entry; st_t base; uint64_t pos;
    uint64_t ab_at; int ab_n; void (*ab_fn)(uint32_t); uint32_t ab_arg, ab_zero;
    uint64_t irq2_q[NIRQ2]; st_t irq2_t[NIRQ2]; int irq2_n; uint64_t vbl_pos; int vbl_fired; uint64_t slices; uint32_t undecided, vbl_undecided;
    st_t ym;
} snap;
#define SNAP(X) X(irq2_q) X(irq2_t) X(irq2_n) X(tm) X(hd) X(ord) X(ord_n) X(zq) X(zero_n) X(evq) X(ev_n) X(pq_on) X(pq_expire) X(ts_entry) X(base) X(pos) \
    X(ab_at) X(ab_n) X(ab_fn) X(ab_arg) X(ab_zero) X(vbl_pos) X(vbl_fired)
#define SAVE(v) memcpy(&snap.v, &v, sizeof v);
#define LOAD(v) memcpy(&v, &snap.v, sizeof v);
static void win_open(void) {
    SNAP(SAVE)
    snap.slices = sched_slices; snap.undecided = sched_undecided; snap.vbl_undecided = sched_vbl_undecided;
    snap.ym = sched_z80.next_timer ? sched_z80.next_timer() : (st_t){~0ull, 0};
    win = 1; win_n = 0;
}
/* close the window: the Z80 to the last deferred target in one run. The
 * same instructions run as in one run per slice (snd_run_slice stops at
 * the first instruction boundary at or past floor(t / period), whatever
 * cycle it starts from, and nothing reaches the Z80 inside a window). If it
 * aborted, back to the window's start: the slices are taken again, the Z80
 * standing at its end, and the abort goes in the first slice whose run
 * executes the instruction (ab_first <= target). 1: rolled back. */
static int flush(void) {
    if (!win) return 0;
    int n = win_n;
    win = 0; win_n = 0;
    if (!n) return 0;
    uint32_t a0 = sched_z80.aborts();
    in_flush = 1; st_t z = sched_z80.run(win_last); in_flush = 0; sched_z80_calls++;
    SCOUNT(win_flush);
#ifdef SCHED_COUNT
    sched_count.win_sl += n;
#endif
    if (sched_z80.aborts() == a0) { sync_n = 0; return 0; }
#ifdef SCHED_COUNT
    { st_t af = sched_z80.abort_first(); int i = 0; while (i < n && i < (1 << 16) && lt(wd_t[i], af)) i++;
      SCOUNT(win_abort); sched_count.ab_sl += n; sched_count.ab_idx += i; sched_count.ab_hist[(uint64_t)i * 10 / n > 9 ? 9 : (uint64_t)i * 10 / n]++; }
#endif
    SNAP(LOAD)
    sched_slices = snap.slices; sched_undecided = snap.undecided; sched_vbl_undecided = snap.vbl_undecided;
    ym_frozen = 1; ym_saved = snap.ym; hd = -1;
    replay = 1; ab_end = z; ab_first = sched_z80.abort_first(); sched_lazy_replays++;
    return 1;
}
#ifdef SCHED_COUNT
#include <stdio.h>
__attribute__((destructor)) static void sched_count_print(void) {
    const sched_count_t *c = &sched_count;
    fprintf(stderr, "sched count: %llu frames; slice calls %llu, slices %llu (in win_run %llu), head %llu; win_run checked %llu, %llu different\n",
            (unsigned long long)c->frames, (unsigned long long)c->slice, (unsigned long long)sched_slices, (unsigned long long)c->winrun,
            (unsigned long long)c->head, (unsigned long long)c->chk, (unsigned long long)c->chk_bad);
    fprintf(stderr, "sched count: win_run calls %llu (none %llu, 68000 short %llu), line_run lines %llu, slice_rest %llu; fires",
            (unsigned long long)c->wr_calls, (unsigned long long)c->wr_none, (unsigned long long)c->wr_short, (unsigned long long)c->lines,
            (unsigned long long)c->rest);
    for (int i = 0; i < 16; i++) fprintf(stderr, " %d:%llu", i, (unsigned long long)c->fires[i]);
    fprintf(stderr, "\nsched count: windows flushed %llu (%llu slices), aborted %llu (%llu slices, abort slice index sum %llu); hist",
            (unsigned long long)c->win_flush, (unsigned long long)c->win_sl, (unsigned long long)c->win_abort, (unsigned long long)c->ab_sl, (unsigned long long)c->ab_idx);
    for (int i = 0; i < 10; i++) fprintf(stderr, " %llu", (unsigned long long)c->ab_hist[i]);
    fprintf(stderr, "\n");
}
#endif
#ifdef SCHED_WINRUN_CHECK
/* make NATIVE_SCHED_CHECK=1 (tools/check_native.sh): each slice win_run can take, taken by it and by slice_rest from
 * the same state; the scheduler's whole state after them (all of SNAP's, the window's and the replay's) must be
 * the same, and so the result. slice_rest's goes on. A slice whose timers win_run leaves to execute_timers is not
 * compared (its execute_timers would run the Z80 twice). */
#define CHK_MORE(X) X(win) X(win_n) X(win_last) X(sched_slices) X(sched_undecided) X(sched_vbl_undecided) X(replay) \
    X(ym_frozen) X(ym_saved) X(sync_n) X(sync_q) X(ab_end) X(ab_first)
#define CHK_F(v) __typeof__(v) v;
typedef struct { SNAP(CHK_F) CHK_MORE(CHK_F) } chk_t;
#define CHK_S(v) memcpy(&c->v, &v, sizeof v);
#define CHK_L(v) memcpy(&v, &c->v, sizeof v);
static void chk_save(chk_t *c) { memset(c, 0, sizeof *c); SNAP(CHK_S) CHK_MORE(CHK_S) }
static void chk_load(const chk_t *c) { SNAP(CHK_L) CHK_MORE(CHK_L) }
#include <stdio.h>
static int slice_check(uint64_t p) {
    if (!win || replay || pq_on || ab_n || ev_n) return slice_rest(p);
    static chk_t s0, a, b;
    chk_save(&s0);
    int r = win_run(p, 1, 1);
    if (r == 0 || r == -2) { chk_load(&s0); return slice_rest(p); }
    chk_save(&a); chk_load(&s0);
    int r2 = slice_rest(p);
    chk_save(&b);
    sched_count.chk++;
    if ((r > 0) != r2 || memcmp(&a, &b, sizeof a)) {
        if (!sched_count.chk_bad++)
            fprintf(stderr, "sched win_run check: slice %llu differs (win_run %d, slice %d; base %llu.%llu)\n",
                    (unsigned long long)sched_slices, r, r2, (unsigned long long)base.c, (unsigned long long)base.f);
    }
    return r2;
}
#endif
/* the slices up to p, the Z80 brought along at the end */
static void run_to(uint64_t p) {
    do { while (slice(p)) ; } while (flush());
    if (replay) { sched_lazy_errors++; replay = 0; ym_frozen = 0; }
}

/* each pass either needs the 68000 further than p or moves the base time
 * on (a slice in which the 68000 has no cycle is followed by one in which
 * it has): the loop ends */
void sched_advance(uint64_t p) {
#ifdef SCHED_STATS
    st_stats.advances++;
#endif
    rtc_refresh(); run_to(p); }
/* the uPD4990A changed a timer (adjust or enable) the scheduler's copy does
 * not have yet */
int sched_rtc_changed(void) {
    for (int i = 0; i < UPD4990A_TIMERS; i++) {
        int on; uint64_t es, ea, ps, pa;
        if (upd4990a_timer(i, &on, &es, &ea, &ps, &pa) != rtc_setno[i]) return 1;
    }
    return 0;
}
/* sched_advance with the timers as they stand (no rtc_refresh) */
void sched_advance_stale(uint64_t p) {
#ifdef SCHED_STATS
    st_stats.advances++;
#endif
    run_to(p);
}
void sched_sync(uint64_t a, void (*fn)(uint32_t), uint32_t arg) {
    sched_advance(a);
    NREC(NE_ABZ, at_cyc(a), at_cyc(a));
    ab_at = a; ab_n = 1; ab_zero = 1; ab_fn = fn; ab_arg = arg;
    do { while (ab_n && slice(a)) ; } while (flush());
    if (replay) { sched_lazy_errors++; replay = 0; ym_frozen = 0; }
    rtc_refresh();
}
void sched_z80_sync(sched_time_t t, void (*fn)(uint32_t), uint32_t arg) {
#ifdef SCHED_STATS
    st_stats.syncs++;
    if (st_in_run && !lt(t, st_cur_target)) { st_stats.sync_straddle++; if (!pq_on) st_stats.sync_straddle_nopq++; }
    if (!pq_on) st_stats.syncs_nopq++;   /* a head past the slice's end */
#endif
    if (in_flush) {                       /* its slice is not known yet: flush() */
        if (sync_n == NSYNC) { sched_lazy_errors++; return; }
        sync_q[sync_n].at = t; sync_q[sync_n].fn = fn; sync_q[sync_n].arg = arg; sync_n++; return;
    }
    zero_add(t, fn, arg);
}
void sched_68k_event(uint64_t a, void (*fn)(uint32_t), uint32_t arg) {
    if (ev_n == NEV) { sched_undecided |= 0x80000000u; return; }
    evq[ev_n].at = a; evq[ev_n].fn = fn; evq[ev_n].arg = arg; ev_n++;
}
st_t sched_base(void) { return base; }
void sched_abort(uint64_t a) {
    sched_advance(a);
    NREC(NE_AB, at_cyc(a), at_cyc(a));
    ab_at = a; ab_n = 1; ab_zero = 0;
    do { while (ab_n && slice(a)) ; } while (flush());
    if (replay) { sched_lazy_errors++; replay = 0; ym_frozen = 0; }
    rtc_refresh();
}
void sched_perfect_quantum(uint64_t a) {
    st_t e = add(at_cyc(a), 600, 200);   /* curtime + from_usec(50) = 5e13 as = 600 cycles + 200 as */
    NREC(NE_PQ, at_cyc(a), e);
    /* add_quantum: one expired at curtime is reclaimed, an exact match takes the later expiry */
    if (pq_on && lt(at_cyc(a), pq_expire)) { if (lt(pq_expire, e)) pq_expire = e; }
    else { pq_on = 1; pq_expire = e; }
}
#ifdef SCHED_STATS
static uint64_t st_frames;
#include <stdio.h>
__attribute__((destructor)) static void st_print(void) {
    fprintf(stderr, "sched stats: %llu frames, %llu slices; Z80 runs %llu (%llu under a perfect quantum), ended before the target %llu (%llu under a perfect quantum); "
            "reply syncs %llu (%llu past the slice's end; outside a perfect quantum %llu, %llu past the end); YM head changes %llu (%llu before the 68000's next timer); YM timer expiries %llu, zero-delay timers %llu, sched_advance calls %llu\n",
            (unsigned long long)st_frames, (unsigned long long)sched_slices, (unsigned long long)st_stats.runs, (unsigned long long)st_stats.runs_pq,
            (unsigned long long)st_stats.clamps, (unsigned long long)st_stats.clamps_pq, (unsigned long long)st_stats.syncs,
            (unsigned long long)st_stats.sync_straddle, (unsigned long long)st_stats.syncs_nopq, (unsigned long long)st_stats.sync_straddle_nopq, (unsigned long long)st_stats.ym_changes, (unsigned long long)st_stats.ym_cuts, (unsigned long long)st_stats.ym_fires, (unsigned long long)st_stats.zero_fires, (unsigned long long)st_stats.advances);
}
#endif
uint64_t sched_vbl(uint64_t L) {
    SCOUNT(frames);
#ifdef SCHED_STATS
    st_frames++;
#endif
    rtc_refresh();
    vbl_fired = 0;
    uint64_t r;
    do {
        r = 0;
        while (!vbl_fired) if (!slice(L + 29)) { r = L + 29; break; }   /* not reached: the 68000 is past it */
    } while (flush());
    if (replay) { sched_lazy_errors++; replay = 0; ym_frozen = 0; }
#ifdef NSCHED_ORACLE
    if (!r) ns_check(0, add(at_cyc(L + 28), 0, APC - 29), vbl_pos);
#endif
    return r ? r : vbl_pos;
}
void sched_reset(uint64_t a) { sched_advance(a); if (pos < a) pos = a; }

/* emu_timer::adjust of the IRQ2 timer by the 68000 at power-on cycle a (set_display_counter_lsb with
 * IRQ2CTRL_LOAD_RELATIVE): expiry `at`; inserted after the timers of the same expiry (timer_list_insert), and when it
 * is the head of the list the slice is aborted where the 68000 wrote (abort_timeslice) */
void sched_irq2_adjust(uint64_t a, uint64_t at) {
    sched_advance(a);
    tm[T_IRQ2].on = 0; hd = -1;
    st_t h; head(&h);
    tm[T_IRQ2].on = 1; tm[T_IRQ2].at = at_cyc(at); hd = -1;
    if (lt(tm[T_IRQ2].at, h)) {
        NREC(NE_AB, at_cyc(a), at_cyc(a));
        ab_at = a; ab_n = 1; ab_zero = 0;
        do { while (ab_n && slice(a)) ; } while (flush());
        if (replay) { sched_lazy_errors++; replay = 0; ym_frozen = 0; }
    }
    rtc_refresh();
}
int sched_irq2_raise(uint64_t *at) {
    if (!irq2_n) return 0;
    *at = irq2_q[0];
#ifdef NSCHED_ORACLE
    ns_check(1, irq2_t[0], irq2_q[0]);
#endif
    for (int i = 0; i + 1 < irq2_n; i++) { irq2_q[i] = irq2_q[i + 1]; irq2_t[i] = irq2_t[i + 1]; }
    irq2_n--;
    return 1;
}
uint64_t sched_irq2_next(void) {
    uint64_t t = ~0ull;
    if (tm[T_IRQ2].on) t = tm[T_IRQ2].at.c + (tm[T_IRQ2].at.f != 0);
    if (sched_irq2.ctrl & 0x40) { uint64_t d = tm[T_DPV].at.c + (tm[T_DPV].at.f != 0); if (d < t) t = d; }
    return t;
}
int sched_irq2_busy(void) { return tm[T_IRQ2].on || irq2_n || (sched_irq2.ctrl & 0x40); }
/* (nsched.c's is the one that counts: this scheduler's result depends on where it is advanced) */
int sched_irq2_waiting(void) { return 1; }

#ifdef NSCHED_ORACLE
/* ---- nsched oracle (docs/ARQ_NATIVA.md, step 1) ----
 * The 68000's position where the IRQ1 and IRQ2 timers fire, worked out again from the line before them alone, with
 * no slice loop over the frame, and compared with the scheduler's. Inputs: the timers that are a function of time
 * (lines, IRQ1, DPV, stream, the uPD4990A's), and what the rest of the machine sets (the 68000's aborts and perfect
 * quanta at its cycles, the zero-delay timers at their expiries, the YM2610's expiries, the Z80's aborting runs);
 * none of them is a slice. The slice rules are slice_target / slice_68k / execute_timers' own. Line start L0 <= T:
 * the line timer leaves base = pos = L0 (it is an exact cycle and nothing before it reaches past it).
 * nsched_stats on stderr at the end: queries and differences, per kind. */
#include <stdio.h>
/* pm: the largest key (a perfect quantum's z, the others' at) of this event and every one recorded before it; a
 * query from lo needs only the events whose key is past lo, so it starts at the first with pm past lo (pm only
 * grows: a binary search), the same events in the same order as a scan of the whole ring */
typedef struct { st_t at; st_t z; st_t pm; int kind; } ne_t;
#ifndef NNE
#define NNE 8192
#endif
static ne_t ne[NNE]; static unsigned ne_head;   /* a ring of the latest events (queries look one line back) */
/* (nsched.c n_advance) up by one at every change of what ns_pos reads that can happen within an advance: an event
 * recorded here, a zero-delay timer queued, a timer fired, a 68000 event handed over; the Z80's next timer is compared
 * on its own */
static unsigned ns_mut;
/* a 32-bit print of what ne_add compares (kind, at, z) for each of the latest 64 events, by its index mod 64: the
 * search for the same event again reads these and compares an event only where its print is the one sought (an event
 * with another print cannot be the same), so it finds the same one, the nearest, as comparing them all (NS_STAT: both,
 * and stops if they differ). Only what the search costs changes: the ring's 64 events are 2.5 KB of D-cache lines, the
 * prints 256 bytes (ares-cprof of chain_play_s1's phase 1 at 3a31f33: ne_add 205 us a frame, 16 calls) */
static uint32_t ne_fp[64];
static inline uint32_t ne_print(int kind, st_t at, st_t z) {
    uint64_t h = (uint64_t)(uint32_t)kind * 0x9e3779b97f4a7c15ull;
    h ^= at.c; h *= 0xff51afd7ed558ccdull; h ^= at.f; h *= 0xc4ceb9fe1a85ec53ull;
    h ^= z.c; h *= 0xff51afd7ed558ccdull; h ^= z.f; h *= 0xc4ceb9fe1a85ec53ull;
    return (uint32_t)(h >> 32) ^ (uint32_t)h;
}
static void ne_add(int kind, st_t at, st_t z) {
    uint32_t fp = ne_print(kind, at, z); unsigned found = 0;
    for (unsigned i = 1; i <= 64 && i <= ne_head; i++) {   /* the same event again (a replayed window) */
        if (ne_fp[(ne_head - i) & 63] != fp) continue;
        ne_t *e = &ne[(ne_head - i) % NNE];
        if (e->kind == kind && e->at.c == at.c && e->at.f == at.f && e->z.c == z.c && e->z.f == z.f) { found = i; break; }
    }
#ifdef NS_STAT
    {   unsigned old = 0;
        for (unsigned i = 1; i <= 64 && i <= ne_head; i++) {
            ne_t *e = &ne[(ne_head - i) % NNE];
            if (e->kind == kind && e->at.c == at.c && e->at.f == at.f && e->z.c == z.c && e->z.f == z.f) { old = i; break; }
        }
        if (old != found) { fprintf(stderr, "ne_add: the prints found %u, the full search %u\n", found, old); abort(); }
    }
#endif
    if (found) return;
    ne_fp[ne_head & 63] = fp;
    st_t key = kind == NE_PQ ? z : at;
    if (ne_head && lt(key, ne[(ne_head - 1) % NNE].pm)) key = ne[(ne_head - 1) % NNE].pm;
    ne_t *e = &ne[ne_head++ % NNE]; e->at = at; e->z = z; e->kind = kind; e->pm = key; ns_mut++;
}
static uint64_t ns_q[2], ns_bad[2], ns_naive_bad[2], ns_overflow; static int ns_first = 1;
static st_t sub(st_t x, st_t p) {                 /* x - p (x >= p) */
    if (x.f >= p.f) { x.f -= p.f; x.c -= p.c; } else { x.f = x.f + APC - p.f; x.c -= p.c + 1; }
    return x;
}
/* the timers' expiries in (lo, hi) */
#define NT 512
static st_t tl[NT]; static int tn;
static void tl_add(st_t t, st_t lo, st_t hi) { if (lt(lo, t) && lt(t, hi) && tn < NT) tl[tn++] = t; }
static void tl_periodic(st_t first, st_t per, st_t lo, st_t hi) {
    /* the k-th expiry first + k per for the ones in (lo, hi); per in cycles + as */
    if (lt(hi, first)) return;
    uint64_t k = per.c ? (lo.c > first.c ? (lo.c - first.c) / (per.c + 1) : 0) : 0;
    st_t t = first;
    if (k) { uint64_t f = per.f * k; t.c += per.c * k + f / APC; t.f += f % APC; if (t.f >= APC) { t.f -= APC; t.c++; } }
    for (; lt(t, hi); t = add(t, per.c, per.f)) tl_add(t, lo, hi);
}
static int ns_dbg;
static uint64_t ns_plim = ~0ull; static int ns_short;
static void (*ns_extra)(st_t lo, st_t hi);   /* nsched.c: its timers not fired yet (they are not events yet) */
#ifdef NS_STAT   /* host (NATIVE_SCHED_CFLAGS=-DNS_STAT): ns_pos's calls, slice-loop passes, timers and events */
static uint64_t nss_calls, nss_iter, nss_tn, nss_nev, nss_pqit; uint64_t nss_skip;
__attribute__((destructor)) static void nss_dump(void) {
    fprintf(stderr, "ns_pos: %llu skipped by n_advance; ", (unsigned long long)nss_skip);
    fprintf(stderr, "ns_pos: %llu calls, %llu slice passes (%llu in a perfect quantum), timers %llu, events %llu\n",
        (unsigned long long)nss_calls, (unsigned long long)nss_iter, (unsigned long long)nss_pqit, (unsigned long long)nss_tn, (unsigned long long)nss_nev);
}
#define NSS(x) (x)
#else
#define NSS(x) ((void)0)
#endif
static uint64_t ns_pos(st_t T, st_t *base_out) {
    ns_short = 0; NSS(nss_calls++);
    uint64_t L0 = (T.f || !T.c ? T.c : T.c - 1) / 768 * 768;   /* (T at a line start: the line before it) */
    st_t lo = at_cyc(L0), hi = T;
    tn = 0;
    tl_periodic(add(at_cyc(28), 0, APC - 29), at_cyc(FRAME), lo, hi);
    tl_periodic(add(at_cyc(572), 0, APC - 573), at_cyc(FRAME), lo, hi);
    tl_periodic(add(at_cyc(240000), 0, 80000), add(at_cyc(240000), 0, 80000), lo, hi);
    for (int i = 0; i < UPD4990A_TIMERS; i++) {
        int on; uint64_t es, ea, ps, pa;
        upd4990a_timer(i, &on, &es, &ea, &ps, &pa);
        if (!on) continue;
        st_t e = from_atto(es, ea), p = from_atto(ps, pa);
        if (p.c == 0 && p.f == 0) { tl_add(e, lo, hi); continue; }
        /* (upd4990a.c's copy moves on at the 68000's accesses: e can be behind lo as well as past hi) */
        if (!lt(lo, e)) { uint64_t k = (lo.c - e.c) / (p.c + 1); if (k) { uint64_t f = p.f * k; e.c += p.c * k + f / APC; e.f += f % APC; if (e.f >= APC) { e.f -= APC; e.c++; } }
                          while (!lt(lo, e)) e = add(e, p.c, p.f); }
        st_t e0 = e;
        for (; lt(e, hi); e = add(e, p.c, p.f)) tl_add(e, lo, hi);
        for (e = e0; lt(lo, e); ) { tl_add(e, lo, hi); if (lt(e, p)) break; e = sub(e, p); }
    }
    /* the IRQ2 timer (another query's T): its expiries come from sched_irq2's state, taken as events below */
    /* the recorded events in the window (and the perfect quanta started before it) */
    st_t pq_exp = {0, 0}; int pq = 0;
    struct { st_t at, z; int kind, done; } ev[256] __attribute__((uninitialized)); int nev = 0;   /* (n64.mk: pattern init otherwise, 10 KB per query) */
    unsigned i0 = ne_head > NNE ? ne_head - NNE : 0;
    { unsigned a = i0, z = ne_head;   /* the first with pm past lo */
      while (a < z) { unsigned m = a + (z - a) / 2; if (lt(lo, ne[m % NNE].pm)) z = m; else a = m + 1; }
      i0 = a; }
    for (unsigned i = i0; i < ne_head; i++) {
        ne_t *e = &ne[i % NNE];
        if (e->kind == NE_PQ && !lt(lo, e->at)) { if (lt(lo, e->z)) { if (!pq || lt(pq_exp, e->z)) pq_exp = e->z; pq = 1; } continue; }
        if (!lt(lo, e->at) || lt(hi, e->at)) continue;
        if (nev < 256) { ev[nev].at = e->at; ev[nev].z = e->z; ev[nev].kind = e->kind; ev[nev].done = 0; nev++; }
        else ns_overflow++;
    }
    /* the timers' list: tl[] plus the zero-delay and YM expiries */
    for (int i = 0; i < nev; i++) if (ev[i].kind == NE_ZERO || ev[i].kind == NE_YM || ev[i].kind == NE_T) tl_add(ev[i].at, lo, hi);
    if (ns_extra) ns_extra(lo, hi);
    if (ns_dbg) {
        for (int i = 0; i < tn; i++) fprintf(stderr, "  timer %llu.%llu\n", (unsigned long long)tl[i].c, (unsigned long long)tl[i].f);
        for (int i = 0; i < nev; i++) fprintf(stderr, "  event %d %llu.%llu z %llu.%llu\n", ev[i].kind, (unsigned long long)ev[i].at.c, (unsigned long long)ev[i].at.f, (unsigned long long)ev[i].z.c, (unsigned long long)ev[i].z.f);
        fprintf(stderr, "  pq %d exp %llu.%llu; scheduler tm:", pq, (unsigned long long)pq_exp.c, (unsigned long long)pq_exp.f);
        for (int i = 0; i < NFIX; i++) if (tm[i].on) fprintf(stderr, " [%d %llu.%llu]", i, (unsigned long long)tm[i].at.c, (unsigned long long)tm[i].at.f);
        fprintf(stderr, "\n  scheduler's last slices:");
        for (unsigned i = ns_sln > 16 ? ns_sln - 16 : 0; i < ns_sln; i++)
            fprintf(stderr, " %llu.%llu/%llu", (unsigned long long)ns_sl[i % 16].b.c, (unsigned long long)ns_sl[i % 16].b.f, (unsigned long long)ns_sl[i % 16].pos);
        fprintf(stderr, "\n");
    }
    /* the slices from L0 */
    uint64_t p0 = L0; st_t b = lo; int tse = 1;
    NSS((nss_tn += tn, nss_nev += nev));
    for (int guard = 0; guard < 100000; guard++) {
        if (tse) { tse = 0; if (pq && !lt(b, pq_exp)) pq = 0; }
        NSS((nss_iter++, nss_pqit += pq));
        st_t h = T;                                  /* head: the earliest expiry above the base */
        for (int i = 0; i < tn; i++) if (lt(b, tl[i]) && lt(tl[i], h)) h = tl[i];
        st_t target = pq ? add(b, Q_PERFECT_C, Q_PERFECT_F) : add(b, Q_DEFAULT_C, Q_DEFAULT_F);
        if (lt(h, target)) target = h;
        if (target.c >= p0) {
            uint64_t d = target.c - p0;
            if (d >= 1) {
                uint64_t e = p0 + d + (21 * d + target.f >= 83333333312ull);
                int cut = 0;
                for (int i = 0; i < nev; i++) if ((ev[i].kind == NE_AB || ev[i].kind == NE_ABZ) && !ev[i].done && ev[i].at.c <= e && ev[i].at.c >= p0) cut = 1;
                if (!cut && e > ns_plim) { ns_short = 1; if (base_out) *base_out = b; return p0; }   /* the 68000 not as far */
                for (int i = 0; i < nev; i++)       /* an abort of the 68000's at or before e: it stops there */
                    if ((ev[i].kind == NE_AB || ev[i].kind == NE_ABZ) && !ev[i].done && ev[i].at.c <= e && ev[i].at.c >= p0) {
                        e = ev[i].at.c; ev[i].done = 1;
                        if (ev[i].kind == NE_ABZ) tl_add(at_cyc(e), lo, hi);   /* its zero-delay timer */
                        break;
                    }
                p0 = e;
                if (lt(at_cyc(p0), target)) target = lt(at_cyc(p0), b) ? b : at_cyc(p0);
            }
        }
        /* the Z80's run in this slice: an aborting one (first <= target) ends at z */
        for (int i = 0; i < nev; i++)
            if (ev[i].kind == NE_ZAB && !ev[i].done && !lt(target, ev[i].at)) {
                ev[i].done = 1; if (lt(ev[i].z, target)) target = lt(ev[i].z, b) ? b : ev[i].z;
            }
        b = target;
        /* perfect quanta started by an abort at or before here */
        for (int i = 0; i < nev; i++)
            if (ev[i].kind == NE_PQ && !ev[i].done && ev[i].at.c <= p0 && !lt(b, at_cyc(ev[i].at.c))) {
                ev[i].done = 1;
                if (pq && lt(at_cyc(ev[i].at.c), pq_exp)) { if (lt(pq_exp, ev[i].z)) pq_exp = ev[i].z; } else { pq = 1; pq_exp = ev[i].z; }
            }
        int fired = 0;
        for (int i = 0; i < tn; i++) if (!lt(b, tl[i]) && lt(lo, tl[i])) { fired = 1; tl[i] = lo; }   /* fired: out of the list */
        if (!lt(b, T)) { if (base_out) *base_out = b; return p0; }
        if (fired) tse = 1;
    }
    return ~0ull;
}
static void ns_check(int k, st_t T, uint64_t got) {
    if (ns_first) { ns_first = 0; }
    ns_q[k]++;
    uint64_t naive = T.c + (T.f != 0);
    if (got != naive) ns_naive_bad[k]++;
    uint64_t want = ns_pos(T, 0);
    if (want != got) {
        if (ns_bad[k]++ < 3) { ns_dbg = 1; ns_pos(T, 0); ns_dbg = 0; }
        if (ns_bad[k] <= 10)
            fprintf(stderr, "nsched %s: T %llu.%llu: scheduler %llu, nsched %llu (naive %llu)\n", k ? "IRQ2" : "IRQ1",
                    (unsigned long long)T.c, (unsigned long long)T.f, (unsigned long long)got, (unsigned long long)want,
                    (unsigned long long)naive);
    }
}
/* the sound reply the 68000 reads after sched_advance(p): the latest reply synchronize at or before the base the
 * slices reach with the 68000 at p (their zero-delay timers have fired) */
#define NREP 64
static struct { st_t at; uint8_t v; } rep[NREP]; static unsigned rep_n; static uint8_t rep_old;
static uint64_t ns_rq, ns_rbad;
void sched_oracle_reply(sched_time_t t, uint8_t v) {
    for (unsigned i = rep_n > NREP ? rep_n - NREP : 0; i < rep_n; i++)
        if (rep[i % NREP].at.c == t.c && rep[i % NREP].at.f == t.f && rep[i % NREP].v == v) return;   /* replayed */
    if (rep_n >= NREP) rep_old = rep[rep_n % NREP].v;
    rep[rep_n % NREP].at = t; rep[rep_n % NREP].v = v; rep_n++;
}
void sched_oracle_reply_check(uint64_t p, uint8_t got) {
    st_t b; ns_plim = p; ns_pos(at_cyc(p / 768 * 768 + 768), &b); ns_plim = ~0ull;
    uint8_t want = rep_old; st_t best = {0, 0}; int any = 0;
    for (unsigned i = rep_n > NREP ? rep_n - NREP : 0; i < rep_n; i++)
        if (!lt(b, rep[i % NREP].at) && (!any || !lt(rep[i % NREP].at, best))) { best = rep[i % NREP].at; want = rep[i % NREP].v; any = 1; }
    ns_rq++;
    if (want != got && ns_rbad++ < 10)
        fprintf(stderr, "nsched reply: 68000 at %llu (base %llu.%llu): scheduler %02x, nsched %02x\n", (unsigned long long)p,
                (unsigned long long)b.c, (unsigned long long)b.f, got, want);
}
__attribute__((destructor)) static void ns_print(void) {
    fprintf(stderr, "nsched oracle: replies %llu read, %llu different\n", (unsigned long long)ns_rq, (unsigned long long)ns_rbad);
    fprintf(stderr, "nsched oracle: IRQ1 %llu queries, %llu different (%llu not at the naive cycle); IRQ2 %llu, %llu different (%llu not naive); events %u, overflows %llu\n",
            (unsigned long long)ns_q[0], (unsigned long long)ns_bad[0], (unsigned long long)ns_naive_bad[0],
            (unsigned long long)ns_q[1], (unsigned long long)ns_bad[1], (unsigned long long)ns_naive_bad[1], ne_head, (unsigned long long)ns_overflow);
}
#endif
