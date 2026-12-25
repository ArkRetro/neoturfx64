/* Host bench of the recompiled Z80 driver against a MAME 0.264 trace
 * (tools/mame/trace_z80.lua, tools/test_z80_recomp.py).
 *
 * Starts from MAME's snapshot (registers, 64 KB view of the Z80), runs the
 * recompiled code (Z80_GEN) and, before every instruction, compares every
 * register, R, I, IM, IFF1/2, HALT and the total cycle count with the trace
 * line MAME wrote at the same point. I/O reads return the values MAME's
 * read tap logged, in order (the port must match); I/O writes must match
 * MAME's write tap in order, port and data, and the emulated time of every
 * write must be the host cycle count times 250 000 000 000 attoseconds
 * (4 MHz) plus one constant. Interrupts are taken at the boundaries where
 * the trace shows MAME entering 0x0038 / 0x0066. At the end, registers and
 * the whole 64 KB view must equal MAME's end snapshot.
 *
 * With EVENTS_OUT, writes the interrupt events in host cycles from the
 * start ("N cycle" / "I cycle"), for the N64 replay (src/z80/test), and on
 * power-on traces the system latch writes and resets where they were
 * applied ("S cycle v" / "R cycle", for snd_loop).
 *
 *   z80_bench M1_ROM TRACE_DIR [EVENTS_OUT]
 *
 * Built with -DBENCH_REPLAY (z80_replay) it runs instead as the N64 does
 * (src/z80/test/z80_cost.c): no per-instruction trace, z80_exec() with a
 * budget up to each interrupt of EVENTS (written by the trace mode), the
 * idle loop skip on; the I/O and the end state are checked the same way.
 *
 *   z80_replay M1_ROM TRACE_DIR EVENTS
 *
 * Built with -DBENCH_REPLAY -DBENCH_LOOP (z80_loop) it closes the loop with
 * the YM2610 model (src/audio/ym2610.c): the YM is brought to the window
 * start from a power-on capture (tools/mame/capture_z80_io.lua: every write
 * at its time), then the Z80 reads the YM's status / data from the model,
 * its YM writes go to the model at their times, and the IRQ line is the
 * model's: a timer expiring at T is taken before the first instruction that
 * starts at or after cycle floor(T) (MAME runs the Z80 up to the timer and
 * fires it between timeslices). Only the 68000 side comes from the capture:
 * the sound latch reads (port 00) and the NMIs. Every I/O access is still
 * compared with MAME's log (YM reads included), the interrupts taken with
 * the trace's (EVENTS), and the end state with MAME's.
 *
 *   z80_loop M1_ROM TRACE_DIR EVENTS BOOT_IO_LOG VROM
 *
 * Power-on traces (run_trace_z80.sh FRAME -1): with --bios SM1 (and the
 * BIOS code built in as Z80_GEN_BIOS, tools/recompz80.py --name z80b) the
 * ROM at 0x0000-0x7fff is the one the start view shows; it changes as the
 * 68000's writes in z80sys.log say (tools/z80_boot_split.py has the same
 * rule): "S v nio .. pc" before the first instruction at pc once nio I/O
 * accesses are done, and a machine reset (RESET; the trace's total cycles
 * go back to 0) maps sm1 and resets the Z80 as z80_device::device_reset.
 * Both run as a new z80_exec() call of the code of the ROM now mapped.
 *
 *   z80_bench [--bios SM1] M1_ROM TRACE_DIR [EVENTS_OUT]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <inttypes.h>

typedef struct {
	uint16_t r[13];	/* pc sp af bc de hl ix iy af2 bc2 de2 hl2 wz */
	uint8_t R, I, im, iff1, iff2, halt;
	uint64_t total;
	char dis[48];
} tline_t;

static tline_t *tr; static size_t ntr, ti;
static uint8_t m1[0x40000], sm1[0x8000], ram[0x800], endmem[0x10000];
static const uint8_t *z80_rom = m1;	/* 0x0000-0x7fff: sm1 or m1 */
static jmp_buf sw_jb;	/* ROM switch or reset: leave z80_exec() */
typedef struct { char k; int v; size_t nio; uint16_t pc; } sysev_t;
static sysev_t sysev[64]; static size_t nsys, sys_i, nswitch, nreset;
static uint32_t bank[4];
static const uint16_t winbase[4] = {0xf000, 0xe000, 0xc000, 0x8000};
static jmp_buf done_jb;
static int64_t cyc_base; static int cyc_set;
static int failed;
static char (*iolog)[64]; static size_t nio, io_i;
static __int128 atto_off; static int atto_set; static size_t nwrites, nreads;

static void bench_hook(uint16_t pc);
static void bench_poll(void);
#define Z80_FETCH(a) ((a) & 0x8000 ? z80_read(a) : z80_rom[a])
#define Z80_RAM_FETCH	/* the slot switch loop runs from RAM */
#define Z80_UNTRANSLATED_FAULT	/* the bench checks the code map: no fallback */
#ifndef BENCH_REPLAY
#define Z80_NO_IDLE_SKIP
#define Z80_FAST_OK(n) 0
#define Z80_HOOK(pc) bench_hook(pc)
#define Z80_POLL() bench_poll()
#endif
#ifdef BENCH_LOOP
#include "../../src/audio/ym2610.h"	/* before z80_core.h's register macros */
static void loop_int(char kind);
#define Z80_ON_INT(kind) loop_int(kind)
#endif
#include "z80_rt.h"
void z80_exec(void);
#ifdef Z80_GEN_BIOS
void z80b_exec(void);
#define RUN() (z80_rom == sm1 ? z80b_exec() : z80_exec())
#else
#define RUN() z80_exec()
#endif

#define BUDGET (1 << 30)
static int run_budget = BUDGET;
static int64_t host_total(void) { return cyc_base + (run_budget - m_icount); }

static u8 z80_read(u16 a)
{
	if (a < 0x8000) return z80_rom[a];
	if (a >= 0xf800) return ram[a - 0xf800];
	for (int k = 0; k < 4; k++)
		if (a >= winbase[k])
			return m1[((bank[k] << (11 + k)) & 0x3ffff) + (a - winbase[k])];
	return 0;
}

static void z80_write(u16 a, u8 v)
{
	if (a >= 0xf800) ram[a - 0xf800] = v;
}

static void fail(const char *what)
{
	fprintf(stderr, "MISMATCH at trace line %zu: %s\n", ti, what);
	if (ti) fprintf(stderr, "  previous: %s\n", tr[ti - 1].dis);
	if (ti < ntr) fprintf(stderr, "  expected: %s\n", tr[ti].dis);
	failed = 1;
	longjmp(done_jb, 1);
}

#ifdef BENCH_LOOP
static ym2610_t ym; static uint64_t ym_gen; static int64_t off_clk; static int off_known;
static size_t bad_ymread, ymreads;
static uint8_t *vrom; static size_t vrom_size;
static uint8_t vrd(uint32_t a) { return a < vrom_size ? vrom[a] : 0; }
/* input clocks (8 MHz) at host cycle c: MAME time = c * 250e9 as + offset */
static uint64_t clk_at(int64_t c) { return (uint64_t)(off_clk + 2 * c); }
static char *ev_k; static long long *ev_c; static size_t ev_n, nint, badint;
static void loop_int(char kind)	/* compare with the trace's interrupts, in order */
{
	if (nint < ev_n && (ev_k[nint] != kind || ev_c[nint] != host_total())) {
		if (badint < 10) fprintf(stderr, "interrupt %zu: %c at %lld, trace %c at %lld\n", nint, kind,
		                          (long long)host_total(), ev_k[nint], ev_c[nint]);
		badint++;
	}
	nint++;
}
static void ym_sync(uint64_t t)	/* update_streams(): the samples due by t */
{
	int32_t o[3];
	for (uint64_t due = ym2610_samples_due(t); ym_gen < due; ym_gen++) ym2610_generate(&ym, o);
	ym.now = t;
}
#endif

static u8 z80_in(u16 port)
{
	unsigned p, d;
	if (io_i >= nio || sscanf(iolog[io_i], "R %x %x", &p, &d) != 2) fail("I/O read not in MAME's log");
	if (p != port) { fprintf(stderr, "in port %04X vs MAME %04X\n", port, p); fail("I/O read port"); }
	io_i++; nreads++;
#ifdef BENCH_LOOP
	if ((port & 0xfc) == 0x04) {	/* the YM: from the model */
		ym_sync(clk_at(host_total()));
		uint8_t v = ym2610_read(&ym, port & 3);
		ymreads++;
		if (v != d) { if (bad_ymread < 10) fprintf(stderr, "YM read %04X = %02X, MAME %02X\n", port, v, d); bad_ymread++; }
		return v;
	}
	if ((port & 0x0c) == 0x08 && (port & 0xff) != 0x0c) {
		bank[port & 3] = port >> 8;
		return 0;	/* audio_cpu_bank_select_r returns 0 */
	}
	/* port 00: the 68000's sound latch, from the capture */
#endif
	if ((port & 0x0c) == 0x08 && (port & 0xff) != 0x0c)
		bank[port & 3] = port >> 8;	/* audio_cpu_bank_select_r */
	return d;
}

static void z80_out(u16 port, u8 v)
{
	unsigned p, d; unsigned long long s, a;
	if (io_i >= nio || sscanf(iolog[io_i], "W %x %x %llu %llu", &p, &d, &s, &a) != 4) fail("I/O write not in MAME's log");
	if (p != port || d != v) { fprintf(stderr, "out %04X=%02X vs MAME %04X=%02X\n", port, v, p, d); fail("I/O write"); }
	__int128 t = (__int128)s * 1000000000000000000LL + a;
	__int128 off = t - (__int128)host_total() * 250000000000LL;
	if (!atto_set) { atto_off = off; atto_set = 1; }
	else if (off != atto_off) { fprintf(stderr, "write %zu time offset %lld vs %lld as\n", nwrites, (long long)off, (long long)atto_off); fail("I/O write time"); }
	io_i++; nwrites++;
#ifdef BENCH_LOOP
	if ((port & 0xfc) == 0x04) {
		ym_sync(clk_at(host_total()));
		ym2610_write(&ym, port & 3, v);
		m_irq_state = ym.irq;	/* a write can only clear it */
	}
#endif
}

static void z80_fault(u16 pc)
{
	fprintf(stderr, "PC %04X not translated\n", pc);
	fail("untranslated PC");
}

static FILE *evf;	/* optional: interrupt events for the N64 replay */
static void bench_poll(void)
{
	if (ti >= ntr) return;
	if (tr[ti].r[0] == 0x0066 && PC != 0x0066) {
		m_nmi_pending = 1;
		if (evf) fprintf(evf, "N %" PRId64 "\n", (int64_t)(BUDGET - m_icount));
	}
	m_irq_state = (tr[ti].r[0] == 0x0038 && PC != 0x0038);
	if (m_irq_state && m_iff1 && !m_after_ei && evf)
		fprintf(evf, "I %" PRId64 "\n", (int64_t)(BUDGET - m_icount));
}

static int cmp_state(const tline_t *t, int with_cycles)
{
	uint16_t h[13] = {PC, SP, AF, BC, DE, HL, IX, IY, m_af2.w.l, m_bc2.w.l, m_de2.w.l, m_hl2.w.l, WZ};
	static const char *nm[13] = {"PC","SP","AF","BC","DE","HL","IX","IY","AF2","BC2","DE2","HL2","WZ"};
	int bad = 0;
	for (int i = 0; i < 13; i++)
		if (h[i] != t->r[i]) { fprintf(stderr, "  %s host %04X MAME %04X\n", nm[i], h[i], t->r[i]); bad = 1; }
	uint8_t R = (m_r & 0x7f) | (m_r2 & 0x80);
	if (R != t->R) { fprintf(stderr, "  R host %02X MAME %02X\n", R, t->R); bad = 1; }
	if (m_i != t->I || m_im != t->im || m_iff1 != t->iff1 || m_iff2 != t->iff2 || m_halt != t->halt) {
		fprintf(stderr, "  I/IM/IFF1/IFF2/HALT host %X %X %X %X %X MAME %X %X %X %X %X\n",
		        m_i, m_im, m_iff1, m_iff2, m_halt, t->I, t->im, t->iff1, t->iff2, t->halt);
		bad = 1;
	}
	if (with_cycles && (uint64_t)host_total() != t->total) {
		fprintf(stderr, "  cycles host %" PRId64 " MAME %" PRIu64 "\n", host_total(), t->total); bad = 1;
	}
	return bad;
}

static void bench_hook(uint16_t pc)
{
	(void)pc;
	if (ti == ntr) {
		if (evf) fprintf(evf, "E %" PRId64 "\n", (int64_t)(BUDGET - m_icount));
		longjmp(done_jb, 1);
	}
	if (!cyc_set) { cyc_base = (int64_t)tr[0].total - (BUDGET - m_icount); cyc_set = 1; }
	static size_t reset_ti;
	if (ti && tr[ti].total < tr[ti - 1].total && reset_ti != ti) {	/* the machine was reset before this instruction */
		if (sys_i >= nsys || sysev[sys_i].k != 'R' || sysev[sys_i].nio != io_i) fail("reset not in z80sys.log here");
		sys_i++; reset_ti = ti;
		if (evf) fprintf(evf, "R %" PRId64 "\n", (int64_t)(BUDGET - m_icount));
		longjmp(sw_jb, 'R');
	}
	while (sys_i < nsys && sysev[sys_i].k == 'S' && io_i >= sysev[sys_i].nio && PC == sysev[sys_i].pc) {
		if (evf) fprintf(evf, "S %" PRId64 " %d\n", (int64_t)(BUDGET - m_icount), sysev[sys_i].v);
		const uint8_t *r = sysev[sys_i++].v ? m1 : sm1;
		if (r != z80_rom) { z80_rom = r; nswitch++; longjmp(sw_jb, 'S'); }
	}
	if (cmp_state(&tr[ti], 1)) fail("state before instruction");
	ti++;
}

static void *slurp(const char *path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	if (!f) { perror(path); exit(2); }
	fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
	char *b = malloc(*n + 1); if (fread(b, 1, *n, f) != *n) exit(2); b[*n] = 0; fclose(f);
	return b;
}

static void read_snap(const char *path, tline_t *t)
{
	static const char *nm[13] = {"PC","SP","AF","BC","DE","HL","IX","IY","AF2","BC2","DE2","HL2","WZ"};
	FILE *f = fopen(path, "r"); char k[16]; unsigned v;
	if (!f) { perror(path); exit(2); }
	memset(t, 0, sizeof *t);
	while (fscanf(f, "%15s %x", k, &v) == 2) {
		for (int i = 0; i < 13; i++) if (!strcmp(k, nm[i])) t->r[i] = v;
		if (!strcmp(k, "R")) t->R = v;
		if (!strcmp(k, "I")) t->I = v;
		if (!strcmp(k, "IM")) t->im = v;
		if (!strcmp(k, "IFF1")) t->iff1 = v;
		if (!strcmp(k, "IFF2")) t->iff2 = v;
		if (!strcmp(k, "HALT")) t->halt = v;
	}
	fclose(f);
}

int main(int argc, char **argv)
{
	char p[1024]; size_t n;
	int have_bios = argc > 2 && !strcmp(argv[1], "--bios");
	if (have_bios) {
		uint8_t *b = slurp(argv[2], &n); if (n < sizeof sm1) return 2; memcpy(sm1, b, sizeof sm1);
		argv += 2; argc -= 2;
	}
	if (argc < 3) { fprintf(stderr, "usage: z80_bench [--bios SM1] M1_ROM TRACE_DIR\n"); return 2; }
	uint8_t *rom = slurp(argv[1], &n); if (n != sizeof m1) return 2; memcpy(m1, rom, n);
	const char *d = argv[2];
	snprintf(p, sizeof p, "%s/z80sys.log", d);
	FILE *sf = have_bios ? fopen(p, "r") : NULL;
	if (sf) {
		char ln[128], k[8]; unsigned long long a1, a2, a3; unsigned pc; int v;
		while (fgets(ln, sizeof ln, sf) && nsys < 64) {
			if (sscanf(ln, "S %d %llu %llu %llu %x", &v, &a1, &a2, &a3, &pc) == 5)
				sysev[nsys++] = (sysev_t){'S', v, (size_t)a1, (uint16_t)pc};
			else if (sscanf(ln, "%7s %llu", k, &a1) == 2 && !strcmp(k, "RESET"))
				sysev[nsys++] = (sysev_t){'R', 0, (size_t)a1, 0};
		}
		fclose(sf);
	}

	/* trace: register line + disassembly line per instruction */
	snprintf(p, sizeof p, "%s/z80trace.log", d);
	char *txt = slurp(p, &n), *s = txt, *e;
	size_t cap = 1 << 20; tr = malloc(cap * sizeof *tr);
	while ((e = strchr(s, '\n'))) {
		*e = 0;
		unsigned v[19]; unsigned long long tot;
		if (sscanf(s, "%x %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x %llu",
		           &v[0],&v[1],&v[2],&v[3],&v[4],&v[5],&v[6],&v[7],&v[8],&v[9],&v[10],&v[11],&v[12],
		           &v[13],&v[14],&v[15],&v[16],&v[17],&v[18],&tot) == 20) {
			if (ntr == cap) tr = realloc(tr, (cap *= 2) * sizeof *tr);
			tline_t *t = &tr[ntr++];
			for (int i = 0; i < 13; i++) t->r[i] = v[i];
			t->R = v[13]; t->I = v[14]; t->im = v[15]; t->iff1 = v[16]; t->iff2 = v[17]; t->halt = v[18];
			t->total = tot;
		} else if (ntr && s[4] == ':') {
			snprintf(tr[ntr - 1].dis, sizeof tr[0].dis, "%s", s);
		}
		s = e + 1;
	}
	snprintf(p, sizeof p, "%s/z80io.log", d);
	char *io = slurp(p, &n); size_t lines = 0;
	for (char *q = io; *q; q++) lines += *q == '\n';
	iolog = malloc((lines + 1) * sizeof *iolog);
	for (s = io; (e = strchr(s, '\n')); s = e + 1) { *e = 0; snprintf(iolog[nio++], 64, "%s", s); }

	/* start state */
	tline_t st, en;
	snprintf(p, sizeof p, "%s/z80snap.txt", d); read_snap(p, &st);
	snprintf(p, sizeof p, "%s/z80snap_end.txt", d); read_snap(p, &en);
	snprintf(p, sizeof p, "%s/z80mem.bin", d);
	uint8_t *mem = slurp(p, &n);
	snprintf(p, sizeof p, "%s/z80mem_end.bin", d);
	uint8_t *mend = slurp(p, &n); memcpy(endmem, mend, sizeof endmem);
	memcpy(ram, mem + 0xf800, sizeof ram);
	if (have_bios && !memcmp(mem, sm1, sizeof sm1)) z80_rom = sm1;	/* power-on: the BIOS ROM */
	else if (memcmp(mem, m1, 0x8000)) { fprintf(stderr, "start view 0000-7FFF is neither ROM\n"); return 2; }
	for (int k = 0; k < 4; k++) {
		unsigned sz = 0x800u << k, b;
		for (b = 0; b < 256; b++)
			if (!memcmp(&m1[(b << (11 + k)) & 0x3ffff], mem + winbase[k], sz)) break;
		if (b == 256) { fprintf(stderr, "window %04X matches no bank\n", winbase[k]); return 2; }
		bank[k] = b;
	}
	for (unsigned a = 0; a < 0xf800; a++)
		if (z80_read(a) != mem[a]) { fprintf(stderr, "start view differs at %04X\n", a); return 2; }

	z80_init();
	PCD = st.r[0]; SPD = st.r[1]; AFD = st.r[2]; BCD = st.r[3]; DED = st.r[4]; HLD = st.r[5];
	IXD = st.r[6]; IYD = st.r[7]; m_af2.d = st.r[8]; m_bc2.d = st.r[9]; m_de2.d = st.r[10];
	m_hl2.d = st.r[11]; m_wz.d = st.r[12];
	m_r = st.R; m_r2 = st.R & 0x80; m_i = st.I; m_im = st.im; m_iff1 = st.iff1; m_iff2 = st.iff2;
	m_halt = st.halt;
	/* not visible in MAME's state: Q of the previous instruction (only
	 * read by SCF/CCF) and the EI / LD A,I shadows; checked by the trace */
	m_qtemp = 0; m_after_ei = false; m_after_ldair = false;
	m_icount = BUDGET;
#ifndef BENCH_REPLAY
	if (argc > 3) evf = fopen(argv[3], "w");

	if (!setjmp(done_jb)) {
		for (;;) {
			int why = setjmp(sw_jb);
			if (why == 'R') {	/* z80_device::device_reset, sm1 mapped (system latch cleared) */
				leave_halt();
				PC = 0; m_i = 0; m_r = 0; m_r2 = 0; m_nmi_pending = 0;
				m_after_ei = false; m_after_ldair = false; m_iff1 = 0; m_iff2 = 0; WZ = PCD;
				z80_rom = sm1; nreset++;
				cyc_base = -(int64_t)(BUDGET - m_icount);	/* MAME's total cycles restart */
				atto_set = 0;	/* and so does the write time offset */
			}
			RUN();
			break;
		}
		fprintf(stderr, "budget spent before the end of the trace\n");
		failed = 1;
	}
	if (have_bios) {
		printf("system latch events %zu (used %zu): ROM switches %zu, resets %zu\n", nsys, sys_i, nswitch, nreset);
		if (sys_i != nsys) failed = 1;
	}
#elif defined(BENCH_LOOP)
	if (argc < 7) { fprintf(stderr, "usage: z80_loop M1_ROM TRACE_DIR EVENTS BOOT_IO_LOG VROM OFFSET_AS\n"); return 2; }
	ti = ntr; cyc_base = 0;
	vrom = slurp(argv[5], &vrom_size);
	off_clk = atoll(argv[6]);	/* the replay bench's write time offset, in 8 MHz clocks */
	/* interrupt events of the trace: the NMIs drive the loop, all are compared */
	FILE *ef = fopen(argv[3], "r"); char kind; long long at;
	if (!ef) { perror(argv[3]); return 2; }
	static char evk[4096]; static long long evc[4096]; size_t nev = 0;
	while (nev < 4096 && fscanf(ef, " %c %lld", &kind, &at) == 2) { evk[nev] = kind; evc[nev++] = at; }
	ev_k = evk; ev_c = evc; ev_n = nev - 1;	/* without the end marker */
	/* the YM from power-on to the window start (boot capture) */
	ym2610_init(&ym, vrd);
	{
		FILE *bl = fopen(argv[4], "r"); if (!bl) { perror(argv[4]); return 2; }
		unsigned fp = 0, fd = 0; unsigned long long fs = 0, fa = 0; size_t before = 0;
		for (size_t i = 0; i < nio; i++)
			if (sscanf(iolog[i], "W %x %x %llu %llu", &fp, &fd, &fs, &fa) == 4) { before = i; break; }
		char rw; unsigned port, data; unsigned long long sec, atto;
		size_t k = 0, undecided = 0;
		static char (*bk)[64]; size_t cap = 1 << 17, nb = 0; bk = malloc(cap * 64);
		char line[128];
		while (fgets(line, sizeof line, bl)) { if (nb == cap) bk = realloc(bk, (cap *= 2) * 64); snprintf(bk[nb++], 64, "%s", line); }
		fclose(bl);
		size_t s0 = (size_t)-1;
		for (k = 0; k < nb; k++)
			if (sscanf(bk[k], " %c %x %x %llu %llu", &rw, &port, &data, &sec, &atto) == 5 && rw == 'W' &&
			    port == fp && data == fd && sec == fs && atto == fa) { s0 = k - before; break; }
		if (s0 == (size_t)-1) { fprintf(stderr, "window not found in the boot capture\n"); return 2; }
		for (k = 0; k < s0; k++) {
			sscanf(bk[k], " %c %x %x %llu %llu", &rw, &port, &data, &sec, &atto);
			uint64_t t = sec * 8000000ull + atto / 125000000000ull;
			for (;;) {	/* as tools/ym2610/ym_io_check.c */
				uint64_t e = ym2610_next_timer(&ym);
				if (e == YM_NEVER || e > t) break;
				/* closer than one instruction: the order only matters for a
				 * read of the status or a write to the timer registers 24-27
				 * (reads change nothing; other writes do not touch the timers) */
				if (e + 46 > t && (port & 0xfc) == 0x04 &&
				    (rw == 'R' ? ((port & 3) == 0) : ((port & 3) == 1 && ym.address >= 0x24 && ym.address <= 0x27))) {
					if (rw == 'W') { undecided++; break; }
				}
				ym.now = e; ym2610_timer_expired(&ym, e == ym.t_expire[0] ? 0 : 1);
			}
			if ((port & 0xfc) != 0x04) continue;
			ym_sync(t);
			if (rw == 'W') ym2610_write(&ym, port & 3, (uint8_t)data);
		}
		printf("YM brought to the window start: %zu boot accesses, %zu undecided timer orders\n", s0, undecided);
		if (undecided) failed = 1;
	}
	m_irq_state = ym.irq;
	size_t ei = 0;
	if (!setjmp(done_jb)) {
		for (;;) {
			while (ei < nev && evk[ei] == 'I') ei++;	/* IRQs come from the YM */
			long long nn = ei < nev ? evc[ei] : -1;
			uint64_t T = ym2610_next_timer(&ym);
			/* first cycle at or after the expiry: floor((T - offset) / 2 clocks) */
			int64_t dT = (int64_t)T - off_clk;
			long long Fc = dT >= 0 ? dT / 2 : -((-dT + 1) / 2);
			int timer = T != YM_NEVER && Fc <= nn;
			long long target = timer ? Fc : nn;
			if (target > cyc_base) {
				run_budget = m_icount = (int)(target - cyc_base);
				z80_exec();
				cyc_base = target - m_icount; run_budget = m_icount = 0;
			}
			if (timer) {
				ym.now = T; ym2610_timer_expired(&ym, T == ym.t_expire[0] ? 0 : 1);
				m_irq_state = ym.irq;
				continue;
			}
			if (cyc_base != nn) { fprintf(stderr, "event %c at %lld reached at %lld\n", evk[ei], nn, (long long)cyc_base); fail("event cycle"); }
			if (evk[ei] == 'E') break;
			m_nmi_pending = 1; ei++;
			run_budget = m_icount = 1; z80_exec();
			cyc_base = cyc_base + 1 - m_icount; run_budget = m_icount = 0;
		}
	}
	printf("interrupts taken %zu (trace %zu), differing %zu; YM reads %zu, differing %zu\n",
	       nint, nev - 1, badint, ymreads, bad_ymread);
	if (nint != nev - 1 || badint || bad_ymread || atto_off != (__int128)off_clk * 125000000000LL) failed = 1;
#else
	FILE *ef = fopen(argv[3], "r"); char kind; long long at;
	if (!ef) { perror(argv[3]); return 2; }
	ti = ntr;	/* no per-instruction comparison */
	cyc_base = 0;
	if (!setjmp(done_jb)) {
		while (fscanf(ef, " %c %lld", &kind, &at) == 2) {
			if (at > cyc_base) {
				run_budget = m_icount = (int)(at - cyc_base);
				z80_exec();
				cyc_base = at - m_icount; run_budget = m_icount = 0;
			}
			if (cyc_base != at) { fprintf(stderr, "event %c at %lld reached at %lld\n", kind, at, (long long)cyc_base); fail("event cycle"); }
			if (kind == 'E') break;
			if (kind == 'N') m_nmi_pending = 1; else m_irq_state = 1;
			run_budget = m_icount = 1; z80_exec();
			cyc_base = cyc_base + 1 - m_icount; run_budget = m_icount = 0;
			m_irq_state = 0;
		}
	}
	fclose(ef);
	printf("idle loop iterations skipped: %u; write time offset %lld clocks (8 MHz)%s\n", (unsigned)z80_idle_skipped,
	       (long long)(atto_off / 125000000000LL), atto_off % 125000000000LL ? " NOT ON THE GRID" : "");
#endif
	printf("trace lines %zu, compared %zu, I/O reads %zu, writes %zu (log %zu entries, used %zu)\n",
	       ntr, ti, nreads, nwrites, nio, io_i);
	if (!failed) {
		int bad = cmp_state(&en, 0);
		for (unsigned a = 0; a < 0x10000; a++)
			if (z80_read(a) != endmem[a]) { fprintf(stderr, "  end view differs at %04X\n", a); bad = 1; break; }
		if (io_i != nio) { fprintf(stderr, "  %zu I/O log entries not consumed\n", nio - io_i); bad = 1; }
		if (bad) failed = 1;
		else printf("end state, 64 KB view and I/O log identical to MAME\n");
	}
	if (evf) fclose(evf);
	printf(failed ? "FAIL\n" : "PASS\n");
	return failed;
}

#include Z80_GEN
#ifdef Z80_GEN_BIOS
#include Z80_GEN_BIOS
#endif
