/* snd_cpu.c: the sound side (recompiled 242-m1 Z80 + YM2610 model) behind
 * src/audio/snd_cpu.h. The scheduling, the YM timers and the I/O are those
 * of tools/z80bench/z80_bench.c -DBENCH_LOOP (PASS on both trace windows),
 * with the 68000 side (latch, NMI, reply) as MAME's neogeo.cpp does it
 * instead of taken from a capture.
 *
 * Build: -DZ80_GEN="<generated kof98_z80.c>" -I src/z80 '-DZ80_SYS_H="z80_rt.h"'
 * (and Z80_CODE_CONST as for the N64 test, if wanted). Z80_OP_ATTR: leave
 * it plain inline. This file holds MAME's interpreter (z80_run_ram), and
 * with the opcodes forced inline (always_inline) that alone is 610 KB.
 * kof-z80-test with plain inline and the interpreter: 468 KB, 0.141 s/s;
 * forced, without the interpreter: 416 KB, 0.122 s/s (docs/MEMORY.md).
 * From power-on: snd_set_bios(). The BIOS sound ROM sm1 runs through the
 * interpreter (z80b_exec below), not recompiled: it runs only from power-on
 * and after a reset until the driver takes over, and its recompiled code
 * would be 319 KB (docs/MEMORY.md). -DZ80_GEN_BIOS="<generated sm1_z80.c>"
 * (recompz80.py --name z80b) builds it recompiled instead, for comparison. */
#include <stdint.h>
#include <string.h>
#ifdef SND_AREC_CHECK
#include <stdio.h>
#endif
#include "snd_cpu.h"

static const uint8_t *snd_m1, *snd_sm1;
static const uint8_t *snd_rom;	/* mapped at 0x0000-0x7fff: snd_sm1 or snd_m1 */
static uint8_t ram[0x800];
static uint32_t bank[4];
/* the m1's size - 1: MAME's address_mask (neogeo.cpp, the audio banks:
 * (audiocpu region size - 0x10000 - 1) & 0x3ffff, the region being the m1
 * plus its 64 KB reload), 0x3ffff for a 256 KB m1 (242-m1), 0x1ffff for a
 * 128 KB one (089-m1) */
static uint32_t m1_mask = 0x3ffff;
void snd_set_m1_mask(uint32_t mask) { m1_mask = mask; }
static const uint16_t winbase[4] = {0xf000, 0xe000, 0xc000, 0x8000};
static ym2610_t ym;
static int64_t cyc_base;	/* cycle at the start of the current run */
static int run_budget;	/* budget given to the current z80_exec() */
static int64_t off_clk;	/* YM clock = 2 * cycle + off_clk */
static uint64_t ym_gen;	/* samples generated */
static int32_t ring[SND_SAMPLE_RING][3];
static uint64_t ring_rd;	/* samples handed out (ring_rd <= ym_gen) */
static uint32_t dropped;
static uint8_t latch, latch_written, nmi_enabled, nmi_line, reply;
static int64_t reply_cycle;	/* cycle of the last out ($0C) */
static void (*h_io)(int, uint16_t, uint8_t, int64_t);
static void (*h_irq)(char, int64_t);
static void (*h_fault)(uint16_t);

static void snd_on_int(char kind);
#define Z80_ON_INT(kind) snd_on_int(kind)
/* the idle-loop skip measures its lap in absolute cycles, across calls
 * (z80_rt.h): kof98's scheduler runs the Z80 in slices of about 256 cycles,
 * shorter than two laps, so a lap measured within one call never fits */
#define Z80_IDLE_NOW() (cyc_base + run_budget - m_icount)
#define Z80_IDLE_ENTRY() ((void)0)
/* the budget left when the current I/O-writing instruction started (before
 * its fetches): with run_budget, its start cycle (snd_abort_start) */
static int out_icount;
#define Z80_OUT_START() (out_icount = m_icount)
/* code runs from the ROM at 0x0000-0x7fff, and from RAM in the slot
 * switch loop (z80_run_ram) */
#define Z80_RAM_FETCH
#ifdef Z80_CODE_CONST	/* the generated file's copy of m1[0..0x7fff] */
#ifdef Z80_GEN_BIOS
#error "Z80_CODE_CONST folds the fetches of m1 only: not with Z80_GEN_BIOS"
#endif
/* a constant address is a fetch of the recompiled m1 code (it runs only
 * with m1 mapped, where z80_code[a] == snd_rom[a]); the interpreter's
 * addresses are not constant and read the ROM mapped now, sm1 or m1 */
static const uint8_t z80_code[0x8000];
#define Z80_FETCH(a) ((a) & 0x8000 ? z80_read(a) : \
	__builtin_constant_p(a) ? z80_code[a] : snd_rom[a])
#else
#define Z80_FETCH(a) ((a) & 0x8000 ? z80_read(a) : snd_rom[a])
#endif
#ifdef SND_READ_MAP	/* host measurement: the fetches that read the ROM at run time count too */
void (*snd_m1_read_hook)(uint32_t off);
static inline uint8_t m1_fetch_map(const uint8_t *rom, uint16_t a)
{
	if (rom == snd_m1 && snd_m1_read_hook) snd_m1_read_hook(a);
	return rom[a];
}
#undef Z80_FETCH
#ifdef Z80_CODE_CONST
#define Z80_FETCH(a) ((a) & 0x8000 ? z80_read(a) : \
	__builtin_constant_p(a) ? z80_code[a] : m1_fetch_map(snd_rom, a))
#else
#define Z80_FETCH(a) ((a) & 0x8000 ? z80_read(a) : m1_fetch_map(snd_rom, a))
#endif
#endif
#include "z80_rt.h"
void z80_exec(void);
#ifdef Z80_GEN_BIOS
void z80b_exec(void);
#else
/* sm1 interpreted: z80_device::execute_run as the generated code runs it
 * (z_slow and Z80_END of tools/recompz80.py), every instruction through
 * MAME's own code (z80_run_ram) */
static void z80b_exec(void)
{
	z80_idle_ok = 0;
	Z80_POLL();
z_slow:
	check_interrupts();
	m_after_ei = false;
	m_after_ldair = false;
	if (m_halt) {
		Z80_HOOK(PC);
		rop();
		PC--;
		if (m_icount <= 0) return;
		Z80_POLL();
		goto z_slow;
	}
	for (;;) {
		z80_run_ram();
		Z80_END();
	}
}
#endif
#define Z80_RUN() (snd_rom == snd_m1 ? z80_exec() : z80b_exec())

static inline int64_t cyc_now(void) { return cyc_base + (run_budget - m_icount); }
static int64_t timer_cycle(void);
static void snd_on_int(char kind) { if (h_irq) h_irq(kind, cyc_now()); }
/* abort_timeslice: the budget shrinks to what has run (cycles_running -=
 * icount; icount = 0); the current instruction completes */
static int64_t abort_start = -1;	/* snd_abort_start */
static void snd_abort(void)
{
	abort_start = cyc_base + (run_budget - out_icount);
	run_budget -= m_icount; m_icount = 0;
}

/* the samples up to index `due`: a run with no access in between, so the
 * host's block generator (snd_set_ym_block) may take it whole, in pieces
 * that do not wrap the ring; it returns how many it generated (at least
 * one). Without one, ym2610_generate sample by sample. The ring keeps the
 * newest SND_SAMPLE_RING: older ones not handed out are dropped first, as
 * the sample-by-sample loop drops them one by one. */
static uint32_t (*ym_block)(ym2610_t *, uint32_t, int32_t (*)[3]);
void snd_set_ym_block(uint32_t (*gen)(ym2610_t *y, uint32_t n, int32_t (*out)[3])) { ym_block = gen; }
#ifdef SND_AREC_CHECK
/* host check of ADPCM on the RSP (ym2610.h ym_arec_t): beside the chip, two more with the same writes, timers and
 * resets, run by ym2610_generate_ev_block: ym_b as it is (its out[0], out[1]: the ADPCM part) and ym_r with the
 * records, cut in batches of pseudo-random length (at most YM_AREC_N, and where its events fill up) and run by
 * ym2610_arec_run. Every sample's ADPCM part and SSG, and the status bytes after every run, must be the same */
static ym2610_t ym_b, ym_r;
static ym_arec_t ar; static ym_arec_st_t ar_st; static uint32_t ar_n, ar_cut, ar_rnd = 12345;
static int32_t ar_ref[YM_AREC_N][3], ar_out[YM_AREC_N][3], ar_got[YM_AREC_N][2];
uint64_t snd_arec_ok, snd_arec_bad, snd_arec_status_bad, snd_arec_batches, snd_arec_main_bad, snd_arec_ssg_ok, snd_arec_ssg_bad, snd_arec_unwritten;
static uint8_t (*ar_read)(uint32_t);
static const uint8_t *ar_line(uint32_t l) { static uint8_t b[256]; for (int i = 0; i < 256; i++) b[i] = ar_read((l << 8) + i); return b; }
static uint32_t ar_next(void) { ar_rnd = ar_rnd * 1103515245u + 12345u; return ar_rnd >> 16; }
static void ar_flush(void)
{
	ym2610_arec_run(&ar_st, &ar, ar_n, ar_got);
	for (uint32_t i = 0; i < ar_n; i++) {
		if (ar_got[i][0] == ar_ref[i][0] && ar_got[i][1] == ar_ref[i][1] && ar_out[i][2] == ar_ref[i][2]) snd_arec_ok++;
		else if (snd_arec_bad++ < 10) fprintf(stderr, "arec: sample %llu: %d %d %d, want %d %d %d\n", (unsigned long long)(snd_arec_ok + snd_arec_bad),
		                                    ar_got[i][0], ar_got[i][1], ar_out[i][2], ar_ref[i][0], ar_ref[i][1], ar_ref[i][2]);
	}
	memset(&ar, 0, sizeof ar); ar_n = 0; ym_r.arec_i = 0; snd_arec_batches++;
	ar_cut = 1 + ar_next() % YM_AREC_N;
}
__attribute__((destructor)) static void ar_report(void)
{
	ar_flush();
	fprintf(stderr, "arec: %llu batches, %llu samples equal, %llu differ, status differs %llu times (block chip against the chip: %llu)\n", (unsigned long long)snd_arec_batches,
	        (unsigned long long)snd_arec_ok, (unsigned long long)snd_arec_bad, (unsigned long long)snd_arec_status_bad, (unsigned long long)snd_arec_main_bad);
	fprintf(stderr, "arec: block chip's SSG against the chip's: %llu equal, %llu differ; records chip's unwritten (silent) SSG slots: %llu\n",
	        (unsigned long long)snd_arec_ssg_ok, (unsigned long long)snd_arec_ssg_bad, (unsigned long long)snd_arec_unwritten);
}
static int ar_cb(void *ctx, uint32_t i, const ym_fmev_t *ev) { (void)ctx; (void)i; (void)ev; return 0; }
static void ar_gen(uint32_t n, int32_t (*main)[3])
{
	static ym_fmev_t ev;
	while (n) {
		uint32_t k = n < ar_cut - ar_n ? n : ar_cut - ar_n;
		ym2610_generate_ev_block(&ym_b, k, ar_ref + ar_n, &ev, ar_cb, NULL);
		for (uint32_t i = 0; i < k; i++)   /* (the chip: ym2610_generate, the full sample) */
			if (ar_ref[ar_n + i][2] == main[i][2]) snd_arec_ssg_ok++;
			else if (snd_arec_ssg_bad++ < 10) fprintf(stderr, "arec: block chip's SSG %d, chip's %d\n", ar_ref[ar_n + i][2], main[i][2]);
		main += k;
		if (ar_next() % 4) {
			/* (ssg_unwritten_ok: the slots it leaves keep a value no SSG has, and must be those of a 0) */
			for (uint32_t i = 0; i < k; i++) ar_out[ar_n + i][2] = INT32_MIN;
			ym2610_generate_ev_block(&ym_r, k, ar_out + ar_n, &ev, ar_cb, NULL);
			for (uint32_t i = ym_r.ssg_unwritten; i < k; i++) { ar_out[ar_n + i][2] = 0; snd_arec_unwritten++; }
		} else for (uint32_t i = 0; i < k; i++) ym2610_generate_ev(&ym_r, ar_out[ar_n + i], &ev);   /* (a quarter sample by sample) */
		for (int p = 0; p < 4; p += 2) {
			if (ym2610_read(&ym_b, p) != ym2610_read(&ym_r, p) && snd_arec_status_bad++ < 5)
				fprintf(stderr, "arec: port %d: block chip %02x, records chip %02x (b_status %x %x)\n", p, ym2610_read(&ym_b, p), ym2610_read(&ym_r, p), ym_b.b_status, ym_r.b_status);
			/* (the chip has generated all n already) */
		}
		ar_n += k; n -= k;
		if (ar_n == ar_cut || ar.hdr[3] > YM_AREC_EV - 64) ar_flush();
	}
	for (int p = 0; p < 4; p += 2)
		if (ym2610_read(&ym_b, p) != ym2610_read(&ym, p) && snd_arec_main_bad++ < 5)
			fprintf(stderr, "arec: port %d: block chip %02x, chip %02x\n", p, ym2610_read(&ym_b, p), ym2610_read(&ym, p));
}
#define AR_WRITE(o, v) do { ym_b.now = ym_r.now = ym.now; ym2610_write(&ym_b, o, v); ym2610_write(&ym_r, o, v); \
	if (ar.hdr[3] > YM_AREC_EV - 64) ar_flush(); } while (0)
#define AR_TIMER(t) do { uint32_t t_ = (t); ym_b.now = ym_r.now = ym.now; ym2610_timer_expired(&ym_b, t_); ym2610_timer_expired(&ym_r, t_); } while (0)
#define AR_RESET() do { ym_b.now = ym_r.now = ym.now; ym2610_reset(&ym_b); ar_flush(); ym2610_reset(&ym_r); \
	memset(&ar, 0, sizeof ar); ym2610_arec_st_reset(&ar_st); } while (0)
#define AR_INIT(rd) do { ar_read = rd; ym2610_init(&ym_b, rd); ym2610_init(&ym_r, rd); ym2610_set_read_line(&ym_r, ar_line); \
	ym_r.arec = &ar; ym_r.ssg_unwritten_ok = 1; memset(&ar, 0, sizeof ar); ar_n = 0; ym2610_arec_st_reset(&ar_st); ar_cut = 1 + ar_next() % YM_AREC_N; } while (0)
#else
#define ar_gen(n, main) do { } while (0)
#define AR_WRITE(o, v) do { } while (0)
#define AR_TIMER(t) do { } while (0)
#define AR_RESET() do { } while (0)
#define AR_INIT(rd) do { } while (0)
#endif
static uint32_t ring_peak;	/* the most slots in use (generated, not taken) */
uint32_t snd_ring_peak(void) { return ring_peak; }
static void ym_gen_to(uint64_t due)
{
	while (ym_gen < due) {
		uint32_t at = (uint32_t)(ym_gen % SND_SAMPLE_RING), n = SND_SAMPLE_RING - at;
		if (due - ym_gen < n) n = (uint32_t)(due - ym_gen);
		if (ym_gen + n - ring_rd > ring_peak) ring_peak = (uint32_t)(ym_gen + n - ring_rd);
		if (ym_gen + n - ring_rd > SND_SAMPLE_RING) {
			uint64_t d = ym_gen + n - ring_rd - SND_SAMPLE_RING;
			ring_rd += d; dropped += (uint32_t)d;
		}
		if (ym_block) ym_gen += ym_block(&ym, n, &ring[at]);
		else {
			for (uint32_t i = 0; i < n; i++) ym2610_generate(&ym, ring[at + i]);
			ym_gen += n;
			ar_gen(n, &ring[at]);
		}
	}
}
/* update_streams() before a YM access: the samples due by input clock t */
static void ym_sync(uint64_t t)
{
	ym_gen_to(ym2610_samples_due(t));
	ym.now = t;
}
static uint64_t clk_at(int64_t c) { return (uint64_t)(off_clk + 2 * c); }
/* MAME brings the YM2610 stream up to date only at a YM access
 * (update_streams) and at the sound manager's periodic update
 * (STREAMS_UPDATE_FREQUENCY 50: every 20 ms from time 0, 160 000 input
 * clocks); a machine reset does not. The samples handed out and those
 * generated before a reset stop at the last such tick, as MAME's do. */
#define SND_TICK_CLOCKS 160000u
static uint64_t tick_next;	/* the tick after the last one taken (0: not known) */
/* the samples due by the last tick at or before the current cycle (the
 * generation does not read ym.now, which only the timers use, so it stays) */
static void ym_sync_tick(void)
{
	uint64_t t = clk_at(cyc_base);
	if (t < tick_next) return;
	t -= t % SND_TICK_CLOCKS;
	tick_next = t + SND_TICK_CLOCKS;
	ym_gen_to(ym2610_samples_due(t));
}

/* The NMI (neogeo.cpp): audionmi is an INPUT_MERGER_ALL_HIGH of in0 = the soundlatch's data pending
 * (generic_latch_base_device::set_latch_written, only on a change) and in1 = the enable (out ($08) / ($18),
 * every write). input_merger_device::in_w goes through synchronize(): update_state runs at a zero-delay timer
 * at the writer's time (the Z80's local time for its port accesses, the callback's expiry for the latch's
 * sync_callback), in expiry order, so a read at a later Z80 time can land after the write of the next command
 * and leave in0 = 0 with the latch written (no NMI edge again). The merger's output goes to
 * set_input_line(INPUT_LINE_NMI), again through a zero-delay timer (device_input::set_state_synced), and the
 * Z80 takes the rising edge (z80_device::execute_set_input). A synchronize() made by the Z80 is the head of
 * the timer list and aborts its timeslice. h_sync(fn, arg, cycle) puts such a timer at the Z80's cycle, or
 * with cycle -1 at the running callback's expiry; without it (benches) all of it is immediate. */
static void (*h_sync)(void (*fn)(uint32_t), uint32_t arg, int64_t cycle);
static uint8_t mg_state = 3;	/* the merger's in0 (bit 0) and in1 (bit 1); m_initval all high */
static void nmi_input(uint32_t state)
{
	if (!nmi_line && state) m_nmi_pending = 1;
	nmi_line = (uint8_t)state;
}
static void mg_update(uint32_t param)
{
	uint32_t b = param >> 1, v = param & 1;
	if (((mg_state >> b) & 1) == v) return;
	mg_state ^= (uint8_t)(1 << b);
	uint32_t out = mg_state == 3;
	if (h_sync) h_sync(nmi_input, out, -1); else nmi_input(out);
}
static void mg_in(uint32_t b, uint32_t v, int64_t cycle)
{
	if (h_sync) h_sync(mg_update, b << 1 | v, cycle); else mg_update(b << 1 | v);
}

#ifdef SND_READ_MAP
/* host measurement (tools/recomp/nathost.c NATHOST_M1_MAP): the m1 offsets the sound CPU reads (operands, data,
 * code run by the core), as 256-byte lines; the hook is declared above Z80_FETCH */
#define M1_READ(off) do { if (snd_m1_read_hook) snd_m1_read_hook(off); } while (0)
#else
#define M1_READ(off) do { } while (0)
#endif
/* the m1 past its first 32 KB (only the banked windows reach it), when the caller keeps just those 32 KB in memory:
 * snd_set_m1_far (src/kof_main.c, a cache of the cartridge's lines read by PI) */
static uint8_t (*m1_far)(uint32_t off);
static uint32_t m1_near = ~0u;   /* offsets from here: m1_far (one compare in the read; the call out of line) */
void snd_set_m1_far(uint8_t (*rd)(uint32_t off)) { m1_far = rd; m1_near = rd ? 0x8000 : ~0u; }
static __attribute__((noinline, cold)) u8 m1_far_rd(uint32_t off) { return m1_far(off); }
static u8 z80_read(u16 a)
{
	if (a < 0x8000) { if (snd_rom == snd_m1) M1_READ(a); return snd_rom[a]; }
	if (a >= 0xf800) return ram[a - 0xf800];
	for (int k = 0; k < 4; k++)
		if (a >= winbase[k]) {
			uint32_t off = ((bank[k] << (11 + k)) & m1_mask) + (a - winbase[k]);
			M1_READ(off);
			return __builtin_expect(off >= m1_near, 0) ? m1_far_rd(off) : snd_m1[off];
		}
	return 0;
}
static void z80_write(u16 a, u8 v) { if (a >= 0xf800) ram[a - 0xf800] = v; }

/* audio_io_map (neogeo.cpp) */
static u8 z80_in(u16 port)
{
	uint8_t lo = port & 0xff, v = 0;
	if (lo == 0x00) {	/* soundlatch read: clears "written" */
		v = latch;
		if (latch_written) { latch_written = 0; mg_in(0, 0, cyc_now()); if (h_sync) snd_abort(); }
	} else if ((lo & 0xfc) == 0x04) {	/* YM2610 */
		ym_sync(clk_at(cyc_now()));
		v = ym2610_read(&ym, port & 3);
	} else if ((lo & 0x0c) == 0x08) {	/* 0x08-0x0b, mirror 0x00f0: bank select */
		bank[lo & 3] = port >> 8;
		v = 0;
	}
	if (h_io) h_io(0, port, v, cyc_now());
	return v;
}
static void z80_out(u16 port, u8 v)
{
	uint8_t lo = port & 0xff;
	if (h_io) h_io(1, port, v, cyc_now());
	if (lo == 0x00) latch = 0;	/* soundlatch clear_w */
	else if ((lo & 0xfc) == 0x04) {
		int mode = (port & 3) == 1 && ym.address == 0x27;
		ym_sync(clk_at(cyc_now()));
		ym2610_write(&ym, port & 3, v);
		AR_WRITE(port & 3, v);
		m_irq_state = ym.irq;
		/* the mode register (timers) goes through synchronize()
		 * (ymfm_sync_mode_write), whose zero-delay timer aborts the
		 * timeslice: the instruction ends, the run stops there */
		if (mode) snd_abort();
	} else if ((lo & 0xef) == 0x08) {	/* 0x08 enables the NMI, 0x18 disables it */
		nmi_enabled = !(lo & 0x10); mg_in(1, nmi_enabled, cyc_now()); if (h_sync) snd_abort();
	} else if (lo == 0x0c) {	/* soundlatch2: also through synchronize() */
		reply = v; reply_cycle = cyc_now();
		snd_abort();
	}
}
static void z80_fault(u16 pc) { if (h_fault) h_fault(pc); m_icount = 0; }

void snd_init(const uint8_t *m1, uint8_t (*vrom_read)(uint32_t))
{
	snd_m1 = m1; snd_sm1 = NULL; snd_rom = m1;
	memset(ram, 0, sizeof ram);
	bank[0] = 0x1e; bank[1] = 0x0e; bank[2] = 0x06; bank[3] = 0x02;
	ym2610_init(&ym, vrom_read);
	AR_INIT(vrom_read);
	cyc_base = 0; run_budget = 0; tick_next = 0; off_clk = 0; z80_idle_ok = 0; ym_gen = ring_rd = 0; dropped = 0;
	mg_state = 0;	/* m_initval all high; machine_reset: in_w<1>(0); generic_latch init_callback (synchronize at device_start): in_w<0>(0) */
	latch = latch_written = nmi_enabled = nmi_line = reply = 0; reply_cycle = -1; abort_start = -1;
	z80_init();
	/* z80_device::device_start, then device_reset */
	m_prvpc.d = 0; PCD = 0; SPD = 0; AFD = 0; BCD = 0; DED = 0; HLD = 0; IXD = 0; IYD = 0; WZ = 0;
	m_af2.d = 0; m_bc2.d = 0; m_de2.d = 0; m_hl2.d = 0;
	m_r = 0; m_r2 = 0; m_iff1 = 0; m_iff2 = 0; m_halt = 0; m_im = 0; m_i = 0;
	m_nmi_state = 0; m_nmi_pending = 0; m_irq_state = 0; m_after_ei = 0; m_after_ldair = 0; m_ea = 0;
	IX = IY = 0xffff; set_f(ZF);
	PC = 0x0000; m_i = 0; m_r = 0; m_r2 = 0; m_nmi_pending = false;
	m_after_ei = false; m_after_ldair = false; m_iff1 = 0; m_iff2 = 0; WZ = PCD;
	m_qtemp = 0; m_icount = 0;
}

static int64_t timer_cycle(void)
{
	uint64_t T = ym2610_next_timer(&ym);
	if (T == YM_NEVER) return INT64_MAX;
	/* first cycle at or after the expiry: floor((T - offset) / 2) */
	int64_t dT = (int64_t)T - off_clk;
	return dT >= 0 ? dT / 2 : -((-dT + 1) / 2);
}

int64_t snd_run_until(int64_t cycle)
{
	for (;;) {
		int64_t Fc = timer_cycle();
		int timer = Fc <= cycle;
		int64_t target = timer ? Fc : cycle;
		if (target > cyc_base) {
			run_budget = m_icount = (int)(target - cyc_base);
			Z80_RUN();
			cyc_base += run_budget - m_icount; run_budget = m_icount = 0;
			continue;	/* the Z80 may have started, stopped or restarted a timer */
		}
		if (!timer) return cyc_base;
		/* due: its expiry is at or before this instruction boundary */
		uint64_t T = ym2610_next_timer(&ym);
		ym.now = T; ym2610_timer_expired(&ym, T == ym.t_expire[0] ? 0 : 1);
		AR_TIMER(T == ym_b.t_expire[0] ? 0 : 1);
		m_irq_state = ym.irq;
	}
}

int64_t snd_run_slice(int64_t cycle)
{
	if (cycle > cyc_base) {
		run_budget = m_icount = (int)(cycle - cyc_base);
		Z80_RUN();
		cyc_base += run_budget - m_icount; run_budget = m_icount = 0;
	}
	ym_sync_tick();	/* the sound manager's update every 20 ms */
	return cyc_base;
}
const uint32_t *snd_timer_gen(void) { return &ym.t_gen; }
uint64_t snd_next_timer_clock(void)
{
	uint64_t T = ym2610_next_timer(&ym);
	return T == YM_NEVER ? SND_NEVER : T;
}
void snd_fire_timer(void)
{
	uint64_t T = ym2610_next_timer(&ym);
	if (T == YM_NEVER) return;
	ym.now = T; ym2610_timer_expired(&ym, T == ym.t_expire[0] ? 0 : 1);
	AR_TIMER(T == ym_b.t_expire[0] ? 0 : 1);
	m_irq_state = ym.irq;
}

int64_t snd_cycle(void) { return cyc_base; }

void snd_set_bios(const uint8_t *sm1) { snd_sm1 = sm1; snd_rom = sm1; }
void snd_set_cart_audio(int on) { snd_rom = on || !snd_sm1 ? snd_m1 : snd_sm1; z80_idle_ok = 0; }
void snd_reset(void)
{
	/* the system latch is cleared: the BIOS ROM again */
	snd_set_cart_audio(0);
	/* z80_device::device_reset */
	leave_halt(); z80_idle_ok = 0;
	PC = 0x0000; m_i = 0; m_r = 0; m_r2 = 0; m_nmi_pending = false;
	m_after_ei = false; m_after_ldair = false; m_iff1 = 0; m_iff2 = 0; WZ = PCD;
	/* ymfm_device_base::device_reset: no stream update first, the samples
	 * since MAME's last update (an access or a 20 ms tick) come from the
	 * reset chip */
	ym_sync_tick();
	ym.now = clk_at(cyc_base);
	ym2610_reset(&ym);
	AR_RESET();
	m_irq_state = ym.irq;
	/* generic_latch_base_device::device_reset; machine_reset: NMI disabled */
	/* (the timers of these synchronize() calls fire at the reset, before anything else runs: applied here) */
	if (latch_written) { latch_written = 0; mg_state &= ~1; }
	nmi_enabled = 0; mg_state &= ~2;
	nmi_input(0);
}
int64_t snd_next_event(void) { return timer_cycle(); }
void snd_latch_write(uint8_t v)
{	/* generic_latch_8_device::sync_callback */
	latch = v;
	if (!latch_written) { latch_written = 1; mg_in(0, 1, -1); }
}
void snd_set_sync(void (*sync)(void (*fn)(uint32_t), uint32_t arg, int64_t cycle)) { h_sync = sync; }
uint8_t snd_reply(void) { return reply; }
int64_t snd_reply_cycle(void) { return reply_cycle; }
int64_t snd_abort_start(void) { return abort_start; }

uint32_t snd_samples(int32_t (*out)[3], uint32_t max)
{
	ym_sync_tick();
	uint32_t n = 0;
	for (; n < max && ring_rd < ym_gen; n++, ring_rd++)
		memcpy(out[n], ring[ring_rd % SND_SAMPLE_RING], sizeof out[n]);
	return n;
}
uint32_t snd_samples_dropped(void) { return dropped; }
void snd_sync_tick(void) { ym_sync_tick(); }
int32_t (*snd_ring(void))[3] { return ring; }
uint32_t snd_take(uint32_t keep, uint32_t *first)
{
	uint32_t n = ring_rd + keep < ym_gen ? (uint32_t)(ym_gen - keep - ring_rd) : 0;
	*first = (uint32_t)(ring_rd % SND_SAMPLE_RING);
	ring_rd += n;
	return n;
}
uint32_t snd_samples_keep(int32_t (*out)[3], uint32_t max, uint32_t keep)
{
	uint32_t n = 0;
	for (; n < max && ring_rd + keep < ym_gen; n++, ring_rd++)
		memcpy(out[n], ring[ring_rd % SND_SAMPLE_RING], sizeof out[n]);
	return n;
}

void snd_test_start(const snd_start_t *s)
{
	const snd_z80_state_t *z = &s->z80;
	PCD = z->r[0]; SPD = z->r[1]; AFD = z->r[2]; BCD = z->r[3]; DED = z->r[4]; HLD = z->r[5];
	IXD = z->r[6]; IYD = z->r[7]; m_af2.d = z->r[8]; m_bc2.d = z->r[9]; m_de2.d = z->r[10];
	m_hl2.d = z->r[11]; m_wz.d = z->r[12];
	m_r = z->R; m_r2 = z->R & 0x80; m_i = z->I; m_im = z->im; m_iff1 = z->iff1; m_iff2 = z->iff2;
	m_halt = z->halt;
	/* not in MAME's state: Q of the previous instruction and the EI /
	 * LD A,I shadows (the trace bench checks them) */
	m_qtemp = 0; m_after_ei = false; m_after_ldair = false;
	memcpy(ram, s->ram, sizeof ram);
	for (int k = 0; k < 4; k++) bank[k] = s->bank[k];
	cyc_base = s->cycle; run_budget = m_icount = 0;
	tick_next = 0; off_clk = s->ym_clock_offset; z80_idle_ok = 0; abort_start = -1;
	ring_rd = ym_gen; dropped = 0;	/* the samples before the start are not handed out */
	latch = s->latch; latch_written = s->latch_written; nmi_enabled = s->nmi_enabled;
	mg_state = (uint8_t)(latch_written | nmi_enabled << 1);
	nmi_line = latch_written && nmi_enabled; m_nmi_pending = 0;
	m_irq_state = ym.irq;
}

ym2610_t *snd_ym(void) { return &ym; }
void snd_ym_sync(uint64_t clock) { ym_sync(clock); }
void snd_z80_state(snd_z80_state_t *o)
{
	uint16_t h[13] = {PC, SP, AF, BC, DE, HL, IX, IY, m_af2.w.l, m_bc2.w.l, m_de2.w.l, m_hl2.w.l, WZ};
	memcpy(o->r, h, sizeof h);
	o->R = (m_r & 0x7f) | (m_r2 & 0x80); o->I = m_i; o->im = m_im;
	o->iff1 = m_iff1; o->iff2 = m_iff2; o->halt = m_halt;
}
uint8_t snd_peek(uint16_t a) { return z80_read(a); }
void snd_set_hooks(void (*io)(int, uint16_t, uint8_t, int64_t), void (*irq)(char, int64_t), void (*fault)(uint16_t))
{ h_io = io; h_irq = irq; h_fault = fault; }
uint32_t snd_idle_skipped(void) { return z80_idle_skipped; }
uint64_t snd_idle_cycles(void) { return z80_idle_cycles; }
uint32_t snd_untranslated(void) { return z80_untranslated; }

#include Z80_GEN
#ifdef Z80_GEN_BIOS
#include Z80_GEN_BIOS
#endif
