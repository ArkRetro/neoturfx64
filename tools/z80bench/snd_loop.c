/* snd_loop: the closed loop of z80_bench.c -DBENCH_LOOP, driven only through
 * src/audio/snd_cpu.h. The YM is brought to the window start from the
 * power-on capture (as the bench does), the Z80 starts from MAME's snapshot,
 * and then only the 68000's side goes in: at each NMI of the trace,
 * snd_run_until(its cycle) and snd_latch_write(the value the driver reads
 * from port 00 next in MAME's log). Everything else comes from the model:
 * the YM's IRQs and reads, the latch reads, the reply. Checked against MAME:
 * every I/O access in order (port, value; write times as cycles * 250e9 as
 * plus the window's offset), every interrupt taken (kind and cycle, the
 * trace's EVENTS), the end state and the 64 KB view.
 *
 *   snd_loop M1_ROM TRACE_DIR EVENTS BOOT_IO_LOG VROM OFFSET_CLOCKS [STEP_CYCLES]
 *
 * From power-on (a power-on trace, its EVENTS
 * written by z80_bench --bios with the system latch writes and the reset):
 * snd_init + snd_set_bios, nothing from a capture but the 68000's side:
 * the latch writes at the NMIs, snd_set_cart_audio at the "S" events and
 * snd_reset at the "R" event.
 *
 *   snd_loop --bios SM1 M1_ROM TRACE_DIR EVENTS VROM [STEP_CYCLES]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>
#include "snd_cpu.h"

static void *slurp(const char *path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	if (!f) { perror(path); exit(2); }
	fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
	char *b = malloc(*n + 1); if (fread(b, 1, *n, f) != *n) exit(2); b[*n] = 0; fclose(f);
	return b;
}

static void read_snap(const char *path, snd_z80_state_t *t)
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

static uint8_t *vrom; static size_t vrom_size;
static uint8_t vrd(uint32_t a) { return a < vrom_size ? vrom[a] : 0; }

static char (*iolog)[64]; static size_t nio, io_i, bad_io, ymreads;
static __int128 atto_off; static int atto_set; static int64_t off_clk;
static char evk[4096]; static long long evc[4096]; static int evv[4096]; static size_t nev, nint, badint;
static char ik[4096]; static long long ic[4096]; static size_t nirq;	/* the interrupts alone */

/* SND_LOOP_ABORTS=file: the start cycle of every instruction that aborted
 * the run (snd_abort_start), one per line, checked against MAME's trace by
 * tools/z80bench/abort_start_check.py; with the count of the aborting
 * writes (out ($0C), a write to the YM2610's register 0x27) */
static FILE *aborts; static int64_t abort_seen = -1; static size_t n_abort_io, n_abort; static unsigned ym_addr;
static void note_abort(void)
{
	int64_t s = snd_abort_start();
	if (s != abort_seen) { abort_seen = s; n_abort++; if (aborts) fprintf(aborts, "%lld\n", (long long)s); }
}
static void on_io(int write, uint16_t port, uint8_t v, int64_t cycle)
{
	note_abort();
	if (write && (port & 0xff) == 0x0c) n_abort_io++;
	if (write && (port & 0xfc) == 0x04) {
		if ((port & 3) == 0) ym_addr = v;
		else if ((port & 3) == 2) ym_addr = 0x100 | v;
		else if ((port & 3) == 1 && ym_addr == 0x27) n_abort_io++;
	}
	unsigned p, d; unsigned long long s, a;
	if (io_i >= nio) { if (bad_io++ < 10) fprintf(stderr, "I/O %c %04X beyond MAME's log\n", write ? 'W' : 'R', port); return; }
	const char *l = iolog[io_i++];
	if (write) {
		if (sscanf(l, "W %x %x %llu %llu", &p, &d, &s, &a) != 4 || p != port || d != v) {
			if (bad_io++ < 10) fprintf(stderr, "write %04X=%02X at %lld, MAME: %s\n", port, v, (long long)cycle, l);
			return;
		}
		__int128 t = (__int128)s * 1000000000000000000LL + a;
		__int128 off = t - (__int128)cycle * 250000000000LL;
		if (!atto_set) { atto_off = off; atto_set = 1; }
		else if (off != atto_off && bad_io++ < 10) fprintf(stderr, "write %04X time offset differs\n", port);
	} else {
		if (sscanf(l, "R %x %x", &p, &d) != 2 || p != port || d != v) {
			if (bad_io++ < 10) fprintf(stderr, "read %04X=%02X at %lld, MAME: %s\n", port, v, (long long)cycle, l);
		}
		if ((port & 0xfc) == 0x04) ymreads++;
	}
}
static void on_irq(char kind, int64_t cycle)
{
	if (nint >= nirq || ik[nint] != kind || ic[nint] != cycle) {
		if (badint < 10) fprintf(stderr, "interrupt %zu: %c at %lld, trace %c at %lld\n", nint, kind,
		                          (long long)cycle, nint < nirq ? ik[nint] : '-', nint < nirq ? ic[nint] : -1);
		badint++;
	}
	nint++;
}
static int faulted;
static void on_fault(uint16_t pc) { fprintf(stderr, "PC %04X not translated\n", pc); faulted = 1; }

int main(int argc, char **argv)
{
	char p[1024]; size_t n;
	uint8_t *sm1 = NULL;
	if (argc > 2 && !strcmp(argv[1], "--bios")) {
		sm1 = slurp(argv[2], &n); if (n < 0x8000) return 2;
		/* M1 DIR EVENTS VROM [STEP] -> the window form's M1 DIR EVENTS - VROM 0 [STEP] */
		static char *av[16]; int ac = 0;
		av[ac++] = argv[0];
		for (int i = 3; i < argc && ac < 12; i++) {
			if (ac == 4) av[ac++] = "-";
			if (ac == 6) av[ac++] = "0";
			av[ac++] = argv[i];
		}
		if (ac == 6) av[ac++] = "0";
		argv = av; argc = ac;
	}
	if (argc < 7) { fprintf(stderr, "usage: snd_loop M1_ROM TRACE_DIR EVENTS BOOT_IO_LOG VROM OFFSET_CLOCKS\n"); return 2; }
	uint8_t *m1 = slurp(argv[1], &n); if (n != 0x40000) return 2;
	const char *d = argv[2];
	vrom = slurp(argv[5], &vrom_size);
	off_clk = atoll(argv[6]);

	snprintf(p, sizeof p, "%s/z80io.log", d);
	char *io = slurp(p, &n), *s, *e; size_t lines = 0;
	for (char *q = io; *q; q++) lines += *q == '\n';
	iolog = malloc((lines + 1) * sizeof *iolog);
	for (s = io; (e = strchr(s, '\n')); s = e + 1) { *e = 0; snprintf(iolog[nio++], 64, "%s", s); }

	FILE *ef = fopen(argv[3], "r"); char kind; long long at;
	if (!ef) { perror(argv[3]); return 2; }
	char eln[128];
	while (nev < 4096 && fgets(eln, sizeof eln, ef)) {
		int v = 0;
		if (sscanf(eln, " %c %lld %d", &kind, &at, &v) < 2) continue;
		evk[nev] = kind; evc[nev] = at; evv[nev++] = v;
		if (kind == 'N' || kind == 'I') { ik[nirq] = kind; ic[nirq++] = at; }
	}
	fclose(ef);

	snd_start_t st; memset(&st, 0, sizeof st);
	snprintf(p, sizeof p, "%s/z80snap.txt", d); read_snap(p, &st.z80);
	snd_z80_state_t en;
	snprintf(p, sizeof p, "%s/z80snap_end.txt", d); read_snap(p, &en);
	snprintf(p, sizeof p, "%s/z80mem.bin", d); uint8_t *mem = slurp(p, &n);
	snprintf(p, sizeof p, "%s/z80mem_end.bin", d); uint8_t *mend = slurp(p, &n);
	memcpy(st.ram, mem + 0xf800, sizeof st.ram);
	static const uint16_t winbase[4] = {0xf000, 0xe000, 0xc000, 0x8000};
	for (int k = 0; k < 4; k++) {
		unsigned sz = 0x800u << k, b;
		for (b = 0; b < 256; b++)
			if (!memcmp(&m1[(b << (11 + k)) & 0x3ffff], mem + winbase[k], sz)) break;
		if (b == 256) { fprintf(stderr, "window %04X matches no bank\n", winbase[k]); return 2; }
		st.bank[k] = b;
	}

	snd_init(m1, vrd);
#ifdef SND_LOOP_BLOCK	/* tools/z80bench/ym_block_check.c */
	{ void ym_block_check_init(void); ym_block_check_init(); }
#endif
	snd_set_hooks(on_io, on_irq, on_fault);
	if (sm1) {
		snd_set_bios(sm1);
		snd_z80_state_t z; snd_z80_state(&z);
		if (memcmp(z.r, st.z80.r, sizeof z.r) || z.R != st.z80.R || z.im != st.z80.im || z.iff1 != st.z80.iff1) {
			fprintf(stderr, "snd_init's state is not MAME's power-on snapshot\n"); return 1;
		}
		for (unsigned a = 0; a < 0x10000; a++)
			if (snd_peek(a) != mem[a]) { fprintf(stderr, "power-on view differs at %04X\n", a); return 1; }
		goto run;
	}
	/* the YM (and the latch / NMI enable, from the Z80's side of the same
	 * capture) from power-on to the window start */
	ym2610_t *ym = snd_ym();
	{
		unsigned fp = 0, fd = 0; unsigned long long fs = 0, fa = 0; size_t before = 0;
		for (size_t i = 0; i < nio; i++)
			if (sscanf(iolog[i], "W %x %x %llu %llu", &fp, &fd, &fs, &fa) == 4) { before = i; break; }
		size_t bn; char *bt = slurp(argv[4], &bn);
		size_t nb = 0, cap = 1 << 17; char (*bk)[64] = malloc(cap * 64);
		for (s = bt; (e = strchr(s, '\n')); s = e + 1) {
			*e = 0; if (nb == cap) bk = realloc(bk, (cap *= 2) * 64); snprintf(bk[nb++], 64, "%s", s);
		}
		char rw; unsigned port, data; unsigned long long sec, atto;
		size_t s0 = (size_t)-1, undecided = 0;
		for (size_t k = 0; k < nb; k++)
			if (sscanf(bk[k], " %c %x %x %llu %llu", &rw, &port, &data, &sec, &atto) == 5 && rw == 'W' &&
			    port == fp && data == fd && sec == fs && atto == fa) { s0 = k - before; break; }
		if (s0 == (size_t)-1) { fprintf(stderr, "window not found in the boot capture\n"); return 2; }
		for (size_t k = 0; k < s0; k++) {
			sscanf(bk[k], " %c %x %x %llu %llu", &rw, &port, &data, &sec, &atto);
			uint64_t t = sec * 8000000ull + atto / 125000000000ull;
			uint8_t lo = port & 0xff;
			if (rw == 'R' && lo == 0x00) { st.latch = data; st.latch_written = 0; }
			if (rw == 'W' && lo == 0x00) st.latch = 0;
			if (rw == 'W' && (lo & 0xef) == 0x08) st.nmi_enabled = !(lo & 0x10);
			for (;;) {	/* as z80_bench.c */
				uint64_t ex = ym2610_next_timer(ym);
				if (ex == YM_NEVER || ex > t) break;
				if (ex + 46 > t && (port & 0xfc) == 0x04 &&
				    (rw == 'R' ? ((port & 3) == 0) : ((port & 3) == 1 && ym->address >= 0x24 && ym->address <= 0x27))) {
					if (rw == 'W') { undecided++; break; }
				}
				ym->now = ex; ym2610_timer_expired(ym, ex == ym->t_expire[0] ? 0 : 1);
			}
			if ((port & 0xfc) != 0x04) continue;
			snd_ym_sync(t);
			if (rw == 'W') ym2610_write(ym, port & 3, (uint8_t)data);
		}
		printf("YM brought to the window start: %zu boot accesses, %zu undecided timer orders; NMI %s, latch %02X\n",
		       s0, undecided, st.nmi_enabled ? "enabled" : "disabled", st.latch);
		if (undecided) return 1;
	}
	st.cycle = 0; st.ym_clock_offset = off_clk;
	snd_test_start(&st);
run:;

	/* the 68000's side: a latch write at each NMI of the trace */
	/* in slices of STEP cycles (as an interleaver would call it), taking
	 * the samples after each one */
	int64_t step = argc > 7 ? atoll(argv[7]) : 0;
	static int32_t buf[SND_SAMPLE_RING][3]; uint64_t ns = 0; uint32_t got;
	/* SND_LOOP_DUMP=file: every sample handed out (int32 FM L, FM R, SSG) */
	FILE *dump = getenv("SND_LOOP_DUMP") ? fopen(getenv("SND_LOOP_DUMP"), "wb") : NULL;
	aborts = getenv("SND_LOOP_ABORTS") ? fopen(getenv("SND_LOOP_ABORTS"), "w") : NULL;
	abort_seen = snd_abort_start();
#define DRAIN() note_abort(); while ((got = snd_samples(buf, SND_SAMPLE_RING))) { ns += got; if (dump) fwrite(buf, sizeof buf[0], got, dump); }
	size_t nn = 0, latch_bad = 0;
	for (size_t i = 0; i < nev; i++) {
		if (evk[i] == 'I') continue;
		if (step)
			while (snd_cycle() + step < evc[i]) {
				snd_run_until(snd_cycle() + step);
				DRAIN();
			}
		int64_t r = snd_run_until(evc[i]);
		if (r != evc[i]) { fprintf(stderr, "event %c at %lld reached at %lld\n", evk[i], evc[i], (long long)r); latch_bad++; break; }
		if (evk[i] == 'E') break;
		if (evk[i] == 'S') { snd_set_cart_audio(evv[i]); continue; }
		if (evk[i] == 'R') { snd_reset(); continue; }
		size_t k = io_i; unsigned pp, dd;
		while (k < nio && !(sscanf(iolog[k], "R %x %x", &pp, &dd) == 2 && (pp & 0xff) == 0)) k++;
		if (k == nio) { fprintf(stderr, "NMI %zu: no latch read after it\n", nn); latch_bad++; break; }
		snd_latch_write((uint8_t)dd); nn++;
	}
	snd_z80_state_t z; snd_z80_state(&z);
	int bad_state = memcmp(z.r, en.r, sizeof z.r) || z.R != en.R || z.I != en.I || z.im != en.im ||
	                z.iff1 != en.iff1 || z.iff2 != en.iff2 || z.halt != en.halt;
	int bad_mem = 0;
	for (unsigned a = 0; a < 0x10000; a++) if (snd_peek(a) != mend[a]) { bad_mem = 1; break; }
	DRAIN();
	if (dump) fclose(dump);
	if (aborts) fclose(aborts);
	printf("aborts %zu, aborting writes %zu\n", n_abort, n_abort_io);
	printf("latch writes %zu; interrupts taken %zu (trace %zu), differing %zu; YM reads %zu; I/O %zu of %zu, differing %zu; reply %02X; samples %llu (dropped %u); idle skipped %u; untranslated run by the core %u\n",
	       nn, nint, nirq, badint, ymreads, io_i, nio, bad_io, snd_reply(), (unsigned long long)ns,
	       snd_samples_dropped(), snd_idle_skipped(), snd_untranslated());
	int fail = n_abort != n_abort_io || latch_bad || badint || nint != nirq || bad_io || io_i != nio || bad_state || bad_mem ||
	           atto_off != (__int128)off_clk * 125000000000LL;
	if (bad_state) fprintf(stderr, "end state differs\n");
	if (bad_mem) fprintf(stderr, "end 64 KB view differs\n");
	puts(fail ? "FAIL" : "end state, 64 KB view, I/O and interrupts identical to MAME\nPASS");
	return fail;
}
