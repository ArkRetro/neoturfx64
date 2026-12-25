/* MAME 0.264's scheduler (src/emu/schedule.cpp device_scheduler::timeslice,
 * execute_timers, add_quantum / perfect_quantum, emu_timer::adjust's abort
 * of the slice) for the kof98 machine: where it cuts the 68000's time, and
 * so where the 68000 stands when a timer fires (docs/CPU.md, section 5).
 *
 * Times are power-on 68000 cycles plus attoseconds: c * APC + f, with
 * 0 <= f < APC = HZ_TO_ATTOSECONDS(12 MHz), exact (no 128-bit arithmetic).
 *
 * Devices of the execute list, in MAME's order: the 68000 (maincpu), then
 * the Z80 (audiocpu). The 68000 runs ahead of the scheduler (the
 * recompiled code): the scheduler is run lazily behind it, up to a point
 * the 68000 has passed, with the slice aborts the 68000 made on the way
 * (sched_abort: a timer adjusted to the head of the list, a synchronize).
 * The Z80 is run by its slices through the sched_z80 hooks; without them
 * its cut of the slices under a perfect quantum is unknown, and every
 * 68000 slice decided under one is counted in sched_undecided.
 *
 * Timers (the heads of MAME's timer list on this machine):
 *   - neosprite sprite_line_timer: every line start (768 cycles);
 *   - neogeo vblank_interrupt_timer: VBSTART + 58 master ticks, IRQ1;
 *   - neogeo display_position_vblank_timer: VBSTART + 1146 master ticks;
 *   - sound_manager update timer: 50 Hz from power-on;
 *   - the uPD4990A's timers (src/neo/upd4990a.c);
 *   - the zero-delay timers of the 68000's synchronizes (sound latch);
 *   - the Z80 side's (YM2610 timers, its synchronizes): sched_z80.
 * The screen's own timers and the auto-animation timer expire at line
 * starts, with the sprite line timer: no other cut. */
#ifndef NEO_SCHED_H
#define NEO_SCHED_H
#include <stdint.h>

#define SCHED_APC 83333333333ull       /* attoseconds per 68000 cycle */
typedef struct { uint64_t c, f; } sched_time_t;

/* the Z80 side (lane C), all optional */
typedef struct {
    /* run the Z80 to time t (its slice of MAME's loop): returns the Z80's
     * local time after it (MAME: localtime + ran cycles) */
    sched_time_t (*run)(sched_time_t t);
    /* earliest timer of the Z80 side (YM2610) not fired, or c = ~0 */
    sched_time_t (*next_timer)(void);
    /* optional: changes whenever next_timer's value may; the scheduler then
     * calls next_timer only when it has changed (hwsnd.c: the YM2610's t_gen).
     * Only for a next_timer that is a pure function of the chip state t_gen
     * follows: an absolute time, never relative to the current cycle
     * (hwsnd.c's z_next_timer: z_time of the absolute expiry clock; what
     * moves that expiry, and steps t_gen, in ym2610.h) */
    const uint32_t *timer_gen;
    void (*fire_timer)(sched_time_t t);
    /* for sched_lazy: the aborts of the Z80's runs so far (out ($0C), YM
     * mode register), and for the last one the earliest target whose run
     * executes the aborting instruction: z_time(start cycle + 1) */
    uint32_t (*aborts)(void);
    sched_time_t (*abort_first)(void);
    /* optional, with run and without aborts or next_timer: run(t) does nothing and returns t while
     * t.c < idle_until() (nhw.c: the protocol model's next event). The scheduler then takes whole lines in
     * one step up to there, as without a Z80 (line_run) */
    uint64_t (*idle_until)(void);
} sched_z80_t;
extern sched_z80_t sched_z80;
/* sched_lazy = 1 (with run, aborts and abort_first): the Z80 is run only
 * where it meets the rest (docs/CPU.md 8): its YM2610 timers, the
 * 68000's zero-delay timers and unsynchronized writes, a perfect quantum,
 * the end of each call here; between those, once. Exact: an abort found
 * at the end takes the window's slices again with the abort in its slice.
 * sched_lazy_errors: replays not finished within a call (0 when exact);
 * sched_z80_calls: the Z80's runs. */
extern int sched_lazy;
extern uint32_t sched_lazy_errors, sched_lazy_replays;   /* + windows taken again after an abort */
extern uint64_t sched_z80_calls;

/* make the scheduler with SCHED_COUNT (host checks: tools/check_native.sh NATIVE_SCHED_CHECK=1): its calls, per
 * capture (nathost prints them) */
typedef struct { uint64_t frames, slice, head, winrun, chk, chk_bad;
                 uint64_t wr_calls, wr_none, wr_short, lines, rest, fires[16];
                 uint64_t win_flush, win_abort, win_sl, ab_sl, ab_idx, ab_hist[10]; } sched_count_t;   /* fires: by timer (16: YM2610) */
extern sched_count_t sched_count;
void sched_init(void);
/* run the slices whose end the 68000 has reached by power-on cycle p
 * (all its aborts before p given) */
void sched_advance(uint64_t p);
/* the 68000 aborted the slice at power-on cycle a: a device timer it
 * adjusted became the head (sched_advance(a) is done here first) */
void sched_abort(uint64_t a);
/* the 68000's synchronize() at power-on cycle a: a zero-delay timer that
 * aborts the slice and, when it fires, calls fn(arg) */
void sched_sync(uint64_t a, void (*fn)(uint32_t), uint32_t arg);
/* the Z80's synchronize() at its local time t (from sched_z80.run; the
 * Z80's own abort is the hook's business) */
void sched_z80_sync(sched_time_t t, void (*fn)(uint32_t), uint32_t arg);
/* the expiry of the zero-delay timer whose callback is running (a synchronize() made there expires then) */
sched_time_t sched_zero_time(void);
/* a 68000 write at power-on cycle a that the Z80 sees without a
 * synchronize (the audio ROM switch): fn(arg) before the Z80 runs the
 * slice the write is in */
void sched_68k_event(uint64_t a, void (*fn)(uint32_t), uint32_t arg);
sched_time_t sched_base(void);
/* perfect_quantum(attotime::from_usec(50)) at power-on cycle a */
void sched_perfect_quantum(uint64_t a);
/* the IRQ1 raise of the frame whose VBSTART line starts at power-on cycle
 * L (202752 k): runs the scheduler to it and returns the 68000's count
 * when it fires (L + 29, or L + 28 when a slice ended in the cycle before) */
uint64_t sched_vbl(uint64_t L);
/* the calendar's write (neo_hw.c): sched_rtc_changed is 1 while the
 * uPD4990A has a timer change rtc_refresh has not taken;
 * sched_advance_stale is sched_advance without taking it */
int sched_rtc_changed(void);
void sched_advance_stale(uint64_t p);

/* the display position interrupt (IRQ2, neogeo.cpp 0.264; docs/CPU.md "IRQ2"): nhw keeps ctrl (the 0x3c0006
 * bits 4-7) and period ((counter + 1) pixel clocks = 2 (counter + 1) 68000 cycles) up to date here before it
 * changes them, with the scheduler advanced to the write. sched_irq2_adjust: the 68000's adjust of the timer at
 * cycle a to expiry `at` (LOAD_RELATIVE); sched_irq2_raise: the next raise (the 68000's cycle when the timer fired
 * with ENABLE), 0 if none; sched_irq2_next: the first cycle at which the timer or the DPV reload can fire;
 * sched_irq2_busy: the timer is armed, a raise is waiting or the DPV reload is on */
typedef struct { uint8_t ctrl; uint64_t period; } sched_irq2_t;
extern sched_irq2_t sched_irq2;
void sched_irq2_adjust(uint64_t a, uint64_t at);
int sched_irq2_raise(uint64_t *at);
uint64_t sched_irq2_next(void);
int sched_irq2_busy(void);
/* sched_irq2_waiting: raises queued and not taken yet (sched_irq2_raise); nhw.c irq2_until advances the scheduler
 * only when one can be there by then (neo_sched.c: always) */
int sched_irq2_waiting(void);

/* the watchdog reset at power-on cycle a: the 68000 stands there */
void sched_reset(uint64_t a);

extern uint32_t sched_undecided;      /* 68000 slices cut under a perfect quantum without the Z80 model */
extern uint32_t sched_vbl_undecided;  /* IRQ1 raises among them */
extern uint64_t sched_slices;         /* slices run (statistics) */
#ifdef SCHED_STATS
/* -DSCHED_STATS (host only): how the Z80's slice ends feed back (CPU.md 8) */
typedef struct { uint64_t runs, runs_pq, clamps, clamps_pq, syncs, sync_straddle, syncs_nopq, sync_straddle_nopq, ym_changes, ym_cuts, ym_fires, zero_fires, advances; } sched_stats_t;
extern sched_stats_t st_stats;
#endif
#endif
