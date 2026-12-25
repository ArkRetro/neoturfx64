/* snd_cpu.h: the sound side (recompiled 242-m1 Z80 + YM2610 model) as one
 * unit for the 68000 <-> Z80 interleaver (lane A). Implementation:
 * src/audio/snd_cpu.c, built with -DZ80_GEN="<generated kof98_z80.c>"
 * (tools/recompz80.py, ROM-derived, never in git) and src/audio/ym2610.c.
 * Test: tools/z80bench/snd_loop.c (the closed loop of z80_bench.c
 * -DBENCH_LOOP driven only through this interface).
 *
 * Time: Z80 cycles (4 MHz). MAME time = cycles * 250 000 000 000 as; the
 * YM2610 runs on the 8 MHz input clock: clock = 2 * cycle + offset (offset
 * 0 from power-on; snd_test_start sets it for a trace window).
 *
 * What MAME 0.264 does (src/mame/neogeo/neogeo.cpp), and so what this does:
 *  - 68000 write to 0x320000 (audio_command_w): soundlatch write, then
 *    perfect_quantum(50 us). generic_latch_8 applies the write through
 *    scheduler().synchronize(): at the next timeslice boundary. That is the
 *    interleaver's business: it calls snd_run_until(that cycle) and then
 *    snd_latch_write().
 *  - Z80 NMI line = latch written AND NMI enabled (INPUT_MERGER_ALL_HIGH;
 *    out ($08) enables, out ($18) disables; reset disables). The Z80 takes
 *    an NMI on the rising edge of that line.
 *  - in ($00): latch read, which clears "written" (no separate acknowledge);
 *    out ($00): latch value = 0 (clear_w). out ($0C): soundlatch2, the reply
 *    the 68000 reads at 0x320000 (MAME also applies it through
 *    synchronize(): the 68000 sees it at its next timeslice boundary).
 *  - in ($08-$0B): bank select (audio_cpu_bank_select_r): window port & 3
 *    takes bank port >> 8; returns 0. Initial banks 1E, 0E, 06, 02.
 *  - Ports $04-$07: the YM2610 (src/audio/ym2610.h). Its IRQ line is the Z80
 *    INT line. A timer expiring at T is taken before the first Z80
 *    instruction that starts at cycle >= floor((T - offset) / 2).
 *
 * The ROM at 0x0000-0x7fff: from power-on (and after every machine reset,
 * which clears the system latch) the BIOS sound ROM sm1, then the cart's m1
 * once the 68000 sets system latch bit 5 (0x3A001B; 0x3A000B clears it:
 * neogeo.cpp set_use_cart_audio). The BIOS and the driver switch while the
 * Z80 loops on a JP $FFFD it wrote to RAM, then send an NMI. sm1 runs
 * through MAME's interpreter (snd_cpu.c), m1 recompiled. Without
 * snd_set_bios only m1 exists: start with snd_test_start where m1 is
 * mapped.
 */
#ifndef SND_CPU_H
#define SND_CPU_H
#include <stdint.h>
#include "ym2610.h"

/* MAME's reset of the Z80, the YM2610, the latches and the banks.
 * m1: the 242-m1 ROM, 256 KB (kept by pointer). vrom_read: the V-ROM. */
void snd_init(const uint8_t *m1, uint8_t (*vrom_read)(uint32_t addr));
/* an m1 that is not 256 KB: its size - 1 (the bank windows' address mask;
 * default 0x3ffff). Kept across snd_init. */
void snd_set_m1_mask(uint32_t mask);
/* the m1 bytes at offsets >= 0x8000 (the banked windows) from RD instead of the m1 given to snd_init, which then
 * needs only its first 32 KB (NULL: from the m1 given) */
void snd_set_m1_far(uint8_t (*rd)(uint32_t off));

/* power-on with the BIOS sound ROM mapped: sm1, its first 32 KB, kept by
 * pointer. Call after snd_init. */
void snd_set_bios(const uint8_t *sm1);

/* the 68000's write to system latch bit 5 (1: the cart's m1, 0: sm1), at the
 * current cycle (run the Z80 there first, as for snd_latch_write) */
void snd_set_cart_audio(int on);

/* a machine reset (the watchdog) at the current cycle: the Z80
 * (z80_device::device_reset), the YM2610 (ym2610::reset), the latch's
 * "written" flag and the NMI enable, and sm1 mapped again. The banks, the
 * RAM and the latch values stay, as in MAME. The cycle count goes on (MAME's
 * Z80 total cycles restart; its time does not). MAME does not update the YM
 * stream before the reset: the samples after its last update (the last YM
 * access or the last 20 ms tick of the sound manager) come out of the
 * reset chip, here too. */
void snd_reset(void);

/* run the Z80 (and the YM2610 timers, whose expiries drive the Z80 INT
 * line) until the first instruction boundary at or after `cycle`; returns
 * the cycle reached (an instruction is never split). Self-contained: it
 * splits its runs at the timer expiries (rounded to the Z80 cycle as above)
 * and goes on after the aborts below (the closed loop of snd_loop.c). */
int64_t snd_run_until(int64_t cycle);

/* --- for an interleaver that runs MAME's scheduler itself (lane A) ------
 * snd_run_slice: one Z80 timeslice, z80_device::execute_run with a budget
 * of `cycle` - snd_cycle() cycles (none if <= 0). No split at the YM timers
 * (the scheduler's targets do not pass them; it fires them itself). The
 * run stops early, after the instruction, where MAME's synchronize() aborts
 * the timeslice: out ($0C) (soundlatch2) and a write to the YM2610 mode
 * register 0x27. Returns the cycle reached (the target, its overshoot, or
 * the abort point): the scheduler takes that as the slice's end.
 * snd_next_timer_clock: the next YM2610 timer expiry, exact, on the 8 MHz
 * input clock (clock = 2 * cycle + offset: an odd clock is half a cycle,
 * 125e9 as, later), SND_NEVER if none runs. snd_fire_timer: that expiry,
 * when the scheduler reaches it (status, IRQ line = Z80 INT).
 * The reply's time: snd_reply_cycle (the cycle of the last out ($0C)), also
 * given to the I/O hook. */
#define SND_NEVER UINT64_MAX
int64_t snd_run_slice(int64_t cycle);
uint64_t snd_next_timer_clock(void);
/* changes whenever snd_next_timer_clock's value may (the chip's t_gen) */
const uint32_t *snd_timer_gen(void);
void snd_fire_timer(void);
int64_t snd_reply_cycle(void);
/* the start cycle s of the instruction behind the last abort (out ($0C),
 * or the write to the YM2610's register 0x27): the cycle before its first
 * fetch, as the cycle snd_cycle() counts (-1 before any). That instruction
 * ran because s was below the budget: a slice whose end is after s
 * contains it. The I/O cycle (snd_reply_cycle, the I/O hook) is later by an
 * amount that depends on the opcode (7 cycles for out (n),a). */
int64_t snd_abort_start(void);

/* the current cycle (where the last snd_run_until stopped) */
int64_t snd_cycle(void);

/* the cycle at which snd_run_until takes the next YM2610 timer expiry (an
 * IRQ the 68000 does not cause), or INT64_MAX when no timer runs */
int64_t snd_next_event(void);

/* the 68000's sound command, applied at the current cycle */
void snd_latch_write(uint8_t v);
/* the zero-delay timers of the NMI path (snd_cpu.c, audionmi): fn(arg) at the Z80 cycle, or with cycle -1 at the
 * running timer callback's expiry (tools/recomp/hwsnd.c: sched_z80_sync); unset, it is all immediate */
void snd_set_sync(void (*sync)(void (*fn)(uint32_t), uint32_t arg, int64_t cycle));

/* the reply: the value of the last out ($0C) (MAME writes soundlatch2
 * through synchronize(): the 68000 sees it from snd_reply_cycle on) */
uint8_t snd_reply(void);

/* audio: the YM2610 samples (55 555 Hz, ym2610_generate's int32 out[3])
 * MAME has generated by the current cycle (up to its last stream update: the
 * last YM access or 20 ms tick), at most `max` of them (the rest stay for
 * the next call). Up to SND_SAMPLE_RING are kept; older ones are dropped
 * and counted (snd_samples_dropped). */
#define SND_SAMPLE_RING 4096
/* the most slots the ring has held so far (generated and not taken), at most SND_SAMPLE_RING */
uint32_t snd_ring_peak(void);
uint32_t snd_samples(int32_t (*out)[3], uint32_t max);
uint32_t snd_samples_dropped(void);
/* snd_samples in two steps, for a host that finishes the newest samples
 * later (the FM on the RSP): snd_sync_tick generates up to the last 20 ms
 * tick (as snd_samples does first), snd_samples_keep hands out up to max
 * but leaves the newest `keep` in the ring */
void snd_sync_tick(void);
uint32_t snd_samples_keep(int32_t (*out)[3], uint32_t max, uint32_t keep);
/* the ring itself (SND_SAMPLE_RING samples), and snd_samples_keep without
 * the copy: the samples handed out are ring[(first + k) % SND_SAMPLE_RING],
 * k < the count returned (valid until the next generation) */
int32_t (*snd_ring(void))[3];
uint32_t snd_take(uint32_t keep, uint32_t *first);
/* optional: the samples of a run with no YM access in between go to gen
 * (n >= 1 samples into out[0..n-1], which never wraps the ring; it returns
 * how many it generated, 1..n, and is called again for the rest), e.g.
 * ym2610_generate_ev_block with the FM on the RSP. Without it,
 * ym2610_generate sample by sample. */
void snd_set_ym_block(uint32_t (*gen)(ym2610_t *y, uint32_t n, int32_t (*out)[3]));

/* --- tests and trace windows ------------------------------------------ */
typedef struct {
	uint16_t r[13];	/* pc sp af bc de hl ix iy af2 bc2 de2 hl2 wz */
	uint8_t R, I, im, iff1, iff2, halt;
} snd_z80_state_t;
typedef struct {
	snd_z80_state_t z80;
	uint8_t ram[0x800];	/* 0xf800-0xffff */
	uint8_t bank[4];	/* windows f000, e000, c000, 8000 */
	int64_t cycle;	/* Z80 cycle at the start */
	int64_t ym_clock_offset;	/* YM clock = 2 * cycle + offset */
	uint8_t nmi_enabled, latch, latch_written;
} snd_start_t;
/* start inside a window: after snd_init and after bringing the YM to the
 * start (snd_ym()), set the Z80, RAM, banks and latches */
void snd_test_start(const snd_start_t *s);
ym2610_t *snd_ym(void);
void snd_ym_sync(uint64_t clock);	/* update_streams() up to an input clock (pre-sim) */
void snd_z80_state(snd_z80_state_t *out);
uint8_t snd_peek(uint16_t addr);	/* the Z80's view of memory */
/* optional observers (NULL: none): every I/O access with its value and
 * cycle, every interrupt taken ('N' / 'I'), an untranslated PC (only when
 * built with Z80_UNTRANSLATED_FAULT; otherwise see snd_untranslated) */
void snd_set_hooks(void (*io)(int write, uint16_t port, uint8_t v, int64_t cycle),
                   void (*irq)(char kind, int64_t cycle), void (*fault)(uint16_t pc));
uint32_t snd_idle_skipped(void);
uint64_t snd_idle_cycles(void);	/* Z80 cycles the idle loop skip stood for */
/* instructions of the ROM the recompiler did not translate (no trace
 * reached them), run through MAME's own EXEC(op, rop()) instead */
uint32_t snd_untranslated(void);

#endif
