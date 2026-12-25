/* tools/recomp/hwsnd.c: the hwz80.h interface on lane C's snd_cpu (the
 * recompiled sm1 and m1 Z80 code plus the YM2610 model, src/audio/snd_cpu.h)
 * instead of the interpreter of hwz80.c. Same scheduler glue as hwz80.c:
 *   - sched_z80.run: cycles = (delta >> 6) / 3906250000 from the Z80's local
 *     time, one snd_run_slice (it stops early where MAME's synchronize()
 *     aborts: out ($0C), YM mode register 0x27); the cycle reached is the
 *     Z80's local time.
 *   - the YM2610 timers: snd_next_timer_clock (8 MHz input clock, an odd
 *     clock half a cycle later) and snd_fire_timer, as scheduler timers.
 *   - the reply: out ($0C) puts a synchronize timer at its cycle (I/O hook).
 *   - the sound command: snd_latch_write at the 68000's synchronize timer;
 *     the audio ROM switch: snd_set_cart_audio; the soft reset: snd_reset.
 * Build: as snd_cpu.c (-DZ80_GEN, -DZ80_GEN_BIOS, -I src/z80), with
 * src/audio/snd_cpu.c and src/audio/ym2610.c of lane C. */
#include <stdio.h>
#include "hwz80.h"
#include "../../src/neo/neo_sched.h"
#include "snd_cpu.h"
#ifdef N64
#include "../../src/audio/ai_clock.h"
#endif

uint8_t hwz80_reply;
uint32_t hwz80_m1_mask = 0x3ffff;   /* the m1's size - 1, given to snd_cpu at hwz80_init */
uint32_t hwz80_unmodelled;
uint64_t hwz80_trace_lo, hwz80_trace_hi; int hwz80_trace_pcs;
void (*hwz80_io)(int write, uint16_t port, uint8_t v, uint64_t cycle);
void (*hwz80_int)(char kind, uint64_t cycle);

/* the Z80's local time: cycles * 250000000000 as = cycles * (3 * APC + 1) */
static sched_time_t z_time(uint64_t z) {
    sched_time_t t = {3 * z + z / SCHED_APC, z % SCHED_APC};
    return t;
}
static void reply_fire(uint32_t v) { hwz80_reply = (uint8_t)v; }
static void io_cb(int w, uint16_t port, uint8_t v, int64_t cyc) {
    if (hwz80_io) hwz80_io(w, port, v, (uint64_t)cyc);
    if (w && (port & 0xff) == 0x0c) {
#ifdef NSCHED_ORACLE
        { void sched_oracle_reply(sched_time_t, uint8_t); sched_oracle_reply(z_time((uint64_t)cyc), v); }
#endif
        sched_z80_sync(z_time((uint64_t)cyc), reply_fire, v);
    }
}
/* the NMI path's synchronize() timers (snd_cpu.c, audionmi): at the Z80's cycle, or (-1) at the running
 * callback's expiry */
static void sync_cb(void (*fn)(uint32_t), uint32_t arg, int64_t cyc) {
    sched_z80_sync(cyc < 0 ? sched_zero_time() : z_time((uint64_t)cyc), fn, arg);
}
static void int_cb(char kind, int64_t cyc) { if (hwz80_int) hwz80_int(kind, (uint64_t)cyc); }
uint16_t hwsnd_fault_pc; uint64_t hwsnd_fault_cycle;   /* the first untranslated PC */
static void fault_cb(uint16_t pc) {
    if (!hwz80_unmodelled++) { hwsnd_fault_pc = pc; hwsnd_fault_cycle = (uint64_t)snd_cycle(); }
}

/* the aborts (sched_lazy): snd_abort_start changes at each one (lane C
 * da9866e; weak: older snd_cpu has none, and the scheduler stays eager) */
extern int64_t snd_abort_start(void) __attribute__((weak));
static sched_time_t z_run1(sched_time_t t);
static uint32_t z_aborts;
static uint32_t z_abort_count(void) { return z_aborts; }
static sched_time_t z_abort_first(void) { return z_time((uint64_t)snd_abort_start() + 1); }
static sched_time_t z_run(sched_time_t t) {
    int64_t s0 = snd_abort_start ? snd_abort_start() : 0;
    sched_time_t r = z_run1(t);
    if (snd_abort_start && snd_abort_start() != s0) z_aborts++;
    return r;
}
static sched_time_t z_run1(sched_time_t t) {
    uint64_t z = (uint64_t)snd_cycle();
    sched_time_t l = z_time(z);
    if (t.c > l.c || (t.c == l.c && t.f > l.f)) {
        uint64_t delta = (t.c - l.c) * SCHED_APC + t.f - l.f;
        if (delta >= 250000000000ull)
            return z_time((uint64_t)snd_run_slice((int64_t)(z + (delta >> 6) / 3906250000u)));
    }
    return t;
}
/* the scheduler asks at every slice (head(): some 3100 calls a frame) and the
 * expiry only changes at a timer write or fire: the conversion (64-bit
 * divisions) is kept for the last clock T, a function of T alone */
static sched_time_t z_next_timer(void) {
    static uint64_t last_T = SND_NEVER; static sched_time_t last_t = {~0ull, 0};
    uint64_t T = snd_next_timer_clock();
    if (T == last_T) return last_t;
    sched_time_t t = {~0ull, 0};
    if (T != SND_NEVER) {
        t = z_time(T / 2);
        if (T & 1) { t.f += 125000000000ull; t.c += t.f / SCHED_APC; t.f %= SCHED_APC; }
    }
    last_T = T; last_t = t;
    return t;
}
static void z_fire_timer(sched_time_t t) { (void)t; snd_fire_timer(); }

void hwz80_init(const uint8_t *sm1, const uint8_t *m1, uint8_t (*vrom_read)(uint32_t)) {
#ifdef N64
    ai_clock_init();   /* the AI's sample clock locked to the VI (src/audio/ai_clock.h; audio_init has run) */
#endif
    snd_set_m1_mask(hwz80_m1_mask);
    snd_init(m1, vrom_read);
    snd_set_bios(sm1);
    snd_set_hooks(io_cb, int_cb, fault_cb); snd_set_sync(sync_cb);
    hwz80_reply = 0;
    sched_z80.run = z_run; sched_z80.next_timer = z_next_timer; sched_z80.fire_timer = z_fire_timer;
    sched_z80.timer_gen = snd_timer_gen();
    if (snd_abort_start) { sched_z80.aborts = z_abort_count; sched_z80.abort_first = z_abort_first; }
}
void hwz80_latch(uint32_t byte) { snd_latch_write((uint8_t)byte); }
void hwz80_audio_rom(uint32_t cart) { snd_set_cart_audio((int)cart); }
void hwz80_reset(uint32_t x) { (void)x; snd_reset(); }
uint64_t hwz80_cycle(void) { return (uint64_t)snd_cycle(); }
/* lane-c abdba23 on: untranslated ROM code runs through MAME's core and is
 * only counted (a coverage figure, not an error) */
extern uint32_t snd_untranslated(void) __attribute__((weak));
__attribute__((destructor)) static void fault_report(void) {
    if (hwz80_unmodelled) fprintf(stderr, "hwsnd: %u calls on untranslated Z80 code, the first at PC %04X, cycle %llu\n",
                                  hwz80_unmodelled, hwsnd_fault_pc, (unsigned long long)hwsnd_fault_cycle);
    if (snd_untranslated) fprintf(stderr, "hwsnd: %u Z80 instructions outside the recompiled code (run by MAME's core)\n", snd_untranslated());
    fprintf(stderr, "hwsnd: idle loop skip: %u laps, %llu of %llu Z80 cycles\n", snd_idle_skipped(),
            (unsigned long long)snd_idle_cycles(), (unsigned long long)snd_cycle());
}
