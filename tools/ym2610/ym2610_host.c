/* Host driver of src/audio/ym2610.c, same interface as ym2610_ref.cpp:
 *   ym2610_host VROM SCHEDULE TOTAL_SAMPLES > out.bin
 * (int32 FM L, FM R, SSG per sample). With a 4th argument "time", prints the
 * CPU time instead of writing samples. */
#include "../../src/audio/ym2610.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static uint8_t *vrom; static long vrom_size;
static uint8_t rd(uint32_t a) { return a < (uint32_t)vrom_size ? vrom[a] : 0; }
static uint8_t *load(const char *p, long *n) {
    FILE *f = fopen(p, "rb"); if (!f) exit(2);
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(*n); if (fread(b, 1, *n, f) != (size_t)*n) exit(3); fclose(f); return b;
}
int main(int argc, char **argv) {
    long n; vrom = load(argv[1], &vrom_size); uint8_t *sch = load(argv[2], &n);
    uint32_t total = strtoul(argv[3], 0, 0); int timing = argc > 4;
    static ym2610_t y; ym2610_init(&y, rd);
    static int32_t buf[3 * 65536]; int k = 0; long w = 0;
    clock_t t0 = clock();
    for (uint32_t s = 0; s < total; s++) {
        while (w + 6 <= n) {
            uint32_t at = sch[w] | sch[w + 1] << 8 | sch[w + 2] << 16 | (uint32_t)sch[w + 3] << 24;
            if (at > s) break;
            ym2610_write(&y, sch[w + 4], sch[w + 5]); w += 6;
        }
        ym2610_generate(&y, buf + 3 * k);
        if (++k == 65536) { if (!timing) fwrite(buf, 4, 3 * k, stdout); k = 0; }
    }
    if (!timing) fwrite(buf, 4, 3 * k, stdout);
    else fprintf(stderr, "cpu %.3f s for %u samples\n", (double)(clock() - t0) / CLOCKS_PER_SEC, total);
    return 0;
}
