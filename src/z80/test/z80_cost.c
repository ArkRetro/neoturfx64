/* kof-z80-test.z64 (tools/test_z80_ares.py): the recompiled 242-m1 driver
 * (tools/recompz80.py) on the N64 CPU, replaying a MAME 0.264 trace window
 * (tools/z80_replay_pack.py): start state and 64 KB view from MAME, I/O
 * reads with MAME's values, NMI / IRQ at the cycle where MAME took them,
 * run as a scheduler would: z80_exec() with a budget up to each event.
 * Checks the end state, the whole view and the number of I/O writes against
 * MAME's end snapshot and reports the CPU time per emulated second. */
#include <libdragon.h>
#include <stdlib.h>
#include <string.h>

#ifdef Z80_M1_CACHE
/* Z80_M1_CACHE lines of 256 bytes, 4-way set-associative (LRU), read from
 * the cartridge (z80/m1.bin) for the banked windows; the fixed ROM is the
 * generated constant copy (Z80_CODE_CONST). Instead of all 256 KB in RDRAM. */
#ifndef Z80_CODE_CONST
#error Z80_M1_CACHE needs Z80_CODE_CONST
#endif
#define M1C_SETS (Z80_M1_CACHE / 4)
static uint8_t m1c[Z80_M1_CACHE][256] __attribute__((aligned(16)));
static int32_t m1c_tag[Z80_M1_CACHE];
static uint32_t m1c_used[Z80_M1_CACHE], m1c_clock, m1c_misses, m1_pi;
static uint32_t bank[4];
static const uint16_t winbase[4] = {0xf000, 0xe000, 0xc000, 0x8000};
static uint8_t m1c_read(uint32_t a)
{
	int32_t blk = (int32_t)(a >> 8);
	uint32_t set = (blk % M1C_SETS) * 4, victim = set;
	for (uint32_t i = set; i < set + 4; i++) {
		if (m1c_tag[i] == blk) { m1c_used[i] = ++m1c_clock; return m1c[i][a & 255]; }
		if (m1c_used[i] < m1c_used[victim]) victim = i;
	}
	data_cache_hit_writeback_invalidate(m1c[victim], 256);
	dma_read(m1c[victim], m1_pi + ((uint32_t)blk << 8), 256);
	m1c_tag[victim] = blk; m1c_used[victim] = ++m1c_clock; m1c_misses++;
	return m1c[victim][a & 255];
}
static uint8_t ram[0x800];
#else
static uint8_t m1[0x40000], ram[0x800];
static uint32_t bank[4];
static const uint16_t winbase[4] = {0xf000, 0xe000, 0xc000, 0x8000};
#endif
static const uint8_t *reads; static uint32_t nreads, ri, nwrites, wsum, bad_io;

#ifdef Z80_CODE_CONST	/* the generated file's copy of m1[0..0x7fff] (checked in main) */
static const uint8_t z80_code[0x8000];
#define Z80_FETCH(a) z80_code[(a) & 0x7fff]
#else
#define Z80_FETCH(a) m1[(a) & 0x7fff]	/* code runs only from 0x0000-0x7fff */
#endif
#ifdef Z80_STEP	/* the idle-loop lap measured across slices, as in snd_cpu.c */
static int64_t z_end;	/* the cycle the current z80_exec() runs to */
#define Z80_IDLE_NOW() (z_end - m_icount)
#define Z80_IDLE_ENTRY() ((void)0)
#endif
#include "z80_rt.h"
void z80_exec(void);
extern const int z80_recomp_insns;

static u8 z80_read(u16 a)
{
#ifdef Z80_M1_CACHE
	if (a < 0x8000) return z80_code[a];
	if (a >= 0xf800) return ram[a - 0xf800];
	for (int k = 0; k < 4; k++)
		if (a >= winbase[k])
			return m1c_read(((bank[k] << (11 + k)) & 0x3ffff) + (a - winbase[k]));
	return 0;
#else
	if (a < 0x8000) return m1[a];
	if (a >= 0xf800) return ram[a - 0xf800];
	for (int k = 0; k < 4; k++)
		if (a >= winbase[k])
			return m1[((bank[k] << (11 + k)) & 0x3ffff) + (a - winbase[k])];
	return 0;
#endif
}
static void z80_write(u16 a, u8 v) { if (a >= 0xf800) ram[a - 0xf800] = v; }
static u8 z80_in(u16 port)
{
	if (ri >= nreads) { bad_io++; return 0; }
	const uint8_t *r = reads + 4 * ri++;
	if ((r[0] << 8 | r[1]) != port) bad_io++;
	if ((port & 0x0c) == 0x08 && (port & 0xff) != 0x0c) bank[port & 3] = port >> 8;
	return r[2];
}
static void z80_out(u16 port, u8 v) { nwrites++; wsum = wsum * 31 + (port << 8 | v); }
static void z80_fault(u16 pc) { debugf("Z80 FAULT untranslated PC %04X\n", pc); m_icount = 0; }

static uint8_t *load(const char *path, int *size)
{
	FILE *f = fopen(path, "rb"); assertf(f, "%s", path);
	fseek(f, 0, SEEK_END); *size = ftell(f); fseek(f, 0, SEEK_SET);
	uint8_t *b = malloc(*size); assertf(b, "malloc %d", *size);
	fread(b, 1, *size, f); fclose(f); return b;
}
static uint16_t be16(const uint8_t *p) { return p[0] << 8 | p[1]; }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

int main(void)
{
	debug_init_isviewer(); debug_init_usblog();
	dfs_init(DFS_DEFAULT_LOCATION);
	int n; uint8_t *rom = load("rom:/z80/m1.bin", &n);
#ifdef Z80_M1_CACHE
	uint8_t *m1 = rom;	/* only for the checks below, then freed */
	m1_pi = dfs_rom_addr("z80/m1.bin");
	for (int i = 0; i < Z80_M1_CACHE; i++) m1c_tag[i] = -1;
#else
	memcpy(m1, rom, sizeof m1); free(rom);
#endif
	uint8_t *rp = load("rom:/z80/replay.bin", &n);
	const uint8_t *st = rp + 4, *en = st + 32, *p = en + 32;
	nreads = be32(p); uint32_t nev = be32(p + 4), nw_ref = be32(p + 8); p += 12;
	const uint8_t *mem = p, *mend = p + 0x10000; p += 0x20000;
	reads = p; p += 4 * nreads;
	const uint8_t *ev = p;
	memcpy(ram, mem + 0xf800, sizeof ram);
	for (int k = 0; k < 4; k++) {
		unsigned sz = 0x800u << k, b;
		for (b = 0; b < 256; b++) if (!memcmp(&m1[(b << (11 + k)) & 0x3ffff], mem + winbase[k], sz)) break;
		bank[k] = b;
	}
#ifdef Z80_CODE_CONST
	assertf(!memcmp(z80_code, m1, sizeof z80_code), "generated code ROM differs from m1.bin");
#endif
#ifdef Z80_M1_CACHE
	free(rom);
#endif
	z80_init();
	PCD = be16(st); SPD = be16(st + 2); AFD = be16(st + 4); BCD = be16(st + 6); DED = be16(st + 8);
	HLD = be16(st + 10); IXD = be16(st + 12); IYD = be16(st + 14); m_af2.d = be16(st + 16);
	m_bc2.d = be16(st + 18); m_de2.d = be16(st + 20); m_hl2.d = be16(st + 22); m_wz.d = be16(st + 24);
	m_r = st[26]; m_r2 = st[26] & 0x80; m_i = st[27]; m_im = st[28]; m_iff1 = st[29]; m_iff2 = st[30]; m_halt = st[31];
	m_qtemp = 0; m_after_ei = false; m_after_ldair = false;
	debugf("KOF Z80 TEST reads=%lu events=%lu writes=%lu insns=%d\n", (unsigned long)nreads,
	       (unsigned long)nev, (unsigned long)nw_ref, z80_recomp_insns);

	int64_t total = 0; uint32_t bad_ev = 0, ticks = 0;
	for (uint32_t e = 0; e < nev; e++) {
		uint32_t at = be32(ev + 8 * e), kind = be32(ev + 8 * e + 4);
		uint32_t t0 = TICKS_READ();
#ifdef Z80_STEP	/* runs of at most Z80_STEP cycles, as kof98's scheduler slices them */
		while (total < at) {
			int64_t tg = at - total > Z80_STEP ? total + Z80_STEP : at;
			z_end = tg; m_icount = tg - total; z80_exec(); total = tg - m_icount;
		}
#else
		if (at > total) { m_icount = at - total; z80_exec(); total = at - m_icount; }
#endif
		if (total != at) bad_ev++;
		if (kind == 3) { ticks += TICKS_READ() - t0; break; }
		if (kind == 1) m_nmi_pending = 1; else m_irq_state = 1;
#ifdef Z80_STEP
		z_end = total + 1;
#endif
		m_icount = 1; z80_exec(); total = total + 1 - m_icount;
		m_irq_state = 0;
		ticks += TICKS_READ() - t0;
	}
#ifdef Z80_M1_CACHE
	uint32_t run_misses = m1c_misses;	/* before the end-state check reads every window */
#endif
	int bad = 0;
	uint16_t h[13] = {PC, SP, AF, BC, DE, HL, IX, IY, m_af2.w.l, m_bc2.w.l, m_de2.w.l, m_hl2.w.l, WZ};
	for (int i = 0; i < 13; i++) bad += h[i] != be16(en + 2 * i);
	bad += ((m_r & 0x7f) | (m_r2 & 0x80)) != en[26];
	bad += m_i != en[27] || m_im != en[28] || m_iff1 != en[29] || m_iff2 != en[30] || m_halt != en[31];
	for (uint32_t a = 0; a < 0x10000; a++) if (z80_read(a) != mend[a]) { bad++; break; }
	uint64_t us = TICKS_TO_US((uint64_t)ticks);
#ifdef Z80_M1_CACHE
	debugf("Z80M1CACHE lines=%d misses=%lu\n", Z80_M1_CACHE, (unsigned long)run_misses);
#endif
	double secs = total / 4e6;
	debugf("Z80RESULT cycles=%lld emulated_us=%llu cpu_us=%llu cpu_us_per_s=%llu writes=%lu/%lu wsum=%08lx bad_io=%lu bad_events=%lu bad_state=%d idle_skipped=%lu\n",
	       (long long)total, (unsigned long long)(secs * 1e6), (unsigned long long)us,
	       (unsigned long long)(us / secs), (unsigned long)nwrites, (unsigned long)nw_ref, (unsigned long)wsum,
	       (unsigned long)bad_io, (unsigned long)bad_ev, bad, (unsigned long)z80_idle_skipped);
	debugf((bad || bad_io || bad_ev || nwrites != nw_ref) ? "KOF Z80 TEST FAIL\n" : "KOF Z80 TEST PASS\n");
	debugf("KOF Z80 TEST DONE\n");
	while (1) {}
}
#include Z80_GEN
