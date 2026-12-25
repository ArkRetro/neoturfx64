/* ym_io_check: the YM2610 model (src/audio/ym2610.c) against every Z80
 * access of a MAME 0.264 power-on capture (tools/mame/capture_z80_io.lua):
 * writes applied at their times, timers expiring in between, the samples
 * MAME's stream has generated before each access, and every status read
 * (ports 4 and 6: timer flags, EOS flags) compared with MAME's value.
 *
 * A timer expiry is taken before an access when it is at least 46 input
 * clocks (23 Z80 cycles, longer than any instruction) earlier: MAME runs the
 * Z80 up to the first instruction boundary at or after the expiry, so the
 * whole instruction holding the access ran before or after it. Expiries
 * closer than that are counted as undecided here (the Z80 bench decides
 * them with the instruction boundaries).
 *
 *   ym_io_check VROM z80io_boot.log */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>
#include "../../src/audio/ym2610.h"

static uint8_t *vrom; static long vrom_size;
static uint8_t rd(uint32_t a) { return a < (uint32_t)vrom_size ? vrom[a] : 0; }

int main(int argc, char **argv)
{
	if (argc < 3) { fprintf(stderr, "usage: ym_io_check VROM LOG\n"); return 2; }
	FILE *f = fopen(argv[1], "rb"); if (!f) return 2;
	fseek(f, 0, SEEK_END); vrom_size = ftell(f); fseek(f, 0, SEEK_SET);
	vrom = malloc(vrom_size); if (fread(vrom, 1, vrom_size, f) != (size_t)vrom_size) return 2; fclose(f);
	FILE *lg = fopen(argv[2], "r"); if (!lg) return 2;
	static ym2610_t y; ym2610_init(&y, rd);
	uint64_t gen = 0; int32_t out[3];
	char rw; unsigned port, data; uint64_t sec, atto;
	long n = 0, reads = 0, bad = 0, undecided = 0, irqs = 0, ta = 0;
	while (fscanf(lg, " %c %x %x %" SCNu64 " %" SCNu64, &rw, &port, &data, &sec, &atto) == 5) {
		n++;
		if (atto % 125000000000ull) { fprintf(stderr, "line %ld: time not on the 8 MHz grid\n", n); return 1; }
		uint64_t t = sec * 8000000 + atto / 125000000000ull;
		/* timers that expired before this access */
		for (;;) {
			uint64_t e = ym2610_next_timer(&y);
			if (e == YM_NEVER || e > t) break;
			if (e + 46 > t) { undecided++; break; }
			int tn = (e == y.t_expire[0]) ? 0 : 1;
			uint8_t was = y.irq;
			y.now = e; ym2610_timer_expired(&y, tn);
			irqs += !was && y.irq; ta += tn == 0;
		}
		unsigned p = port & 0xff;
		if (p < 4 || p > 7) continue;
		/* update_streams(): the samples due by this access */
		for (uint64_t due = ym2610_samples_due(t); gen < due; gen++) ym2610_generate(&y, out);
		y.now = t;
		if (rw == 'W') ym2610_write(&y, p & 3, (uint8_t)data);
		else if ((p & 3) == 0 || (p & 3) == 2) {
			uint8_t v = ym2610_read(&y, p & 3);
			reads++;
			if (v != data) {
				if (bad < 10) fprintf(stderr, "line %ld: read port %u = %02X, MAME %02X (t %" PRIu64 ")\n", n, p, v, data, t);
				bad++;
			}
		}
	}
	printf("%ld accesses, %ld status reads, %ld differ; timer A expiries %ld, IRQ rises %ld, undecided %ld; samples %" PRIu64 "\n",
	       n, reads, bad, ta, irqs, undecided, gen);
	printf(bad ? "FAIL\n" : "PASS\n");
	return bad != 0;
}
