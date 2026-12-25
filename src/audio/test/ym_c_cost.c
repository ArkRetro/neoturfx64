/* kof-ymc-test.z64 (tools/test_ym_ares.py): cost of src/audio/ym2610.c (the
 * C translation of ymfm's YM2610) on the N64 CPU at its native output rate,
 * driven by a kof98 song's register log (rom:/ym/schedule.bin) and reading
 * the V-ROM (rom:/ym/vrom.bin) through a 64 x 256-byte DMA cache. Same
 * output lines as ym_cost.cpp: per second of output, CPU time of
 * ym2610_generate() and two checksums of the int32 outputs. */
#include <libdragon.h>
#include <stdlib.h>
#include <string.h>
#include "../ym2610.h"
#ifdef YM2610_PROFILE
extern uint32_t ym2610_prof[5];
#endif

static uint32_t vrom_pi, misses;
static uint8_t cache[64][256] __attribute__((aligned(16)));
static int32_t tags[64];
static uint8_t vrom_read(uint32_t a) {
    uint32_t blk = a >> 8, line = blk & 63;
    if (tags[line] != (int32_t)blk) {
        data_cache_hit_writeback_invalidate(cache[line], 256);
        dma_read(cache[line], vrom_pi + (blk << 8), 256);
        tags[line] = (int32_t)blk; misses++;
    }
    return cache[line][a & 255];
}
static uint8_t *load(const char *path, int *size) {
    FILE *f = fopen(path, "rb"); assertf(f, "%s", path);
    fseek(f, 0, SEEK_END); *size = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(*size); assertf(b, "malloc %d", *size);
    fread(b, 1, *size, f); fclose(f); return b;
}
int main(void) {
    debug_init_isviewer(); debug_init_usblog();
    dfs_init(DFS_DEFAULT_LOCATION);
    vrom_pi = dfs_rom_addr("ym/vrom.bin");
    for (int i = 0; i < 64; i++) tags[i] = -1;
    int n; uint8_t *sch = load("rom:/ym/schedule.bin", &n);
    static ym2610_t chip;
    ym2610_init(&chip, vrom_read);
    const uint32_t RATE = 55555;
    uint32_t last = sch[n - 6] | sch[n - 5] << 8 | sch[n - 4] << 16 | (uint32_t)sch[n - 3] << 24;
    uint32_t total = (last / RATE + 1) * RATE;
    debugf("KOF YM TEST writes=%d samples=%lu (C)\n", n / 6, (unsigned long)total);
    int w = 0;
    for (uint32_t sec = 0; sec * RATE < total; sec++) {
        uint32_t ticks = 0; misses = 0;
#ifdef YM2610_PROFILE
        memset(ym2610_prof, 0, sizeof ym2610_prof);
#endif
        int64_t s1 = 0, s2 = 0, j = 0;
        for (uint32_t s = sec * RATE; s < (sec + 1) * RATE; s++) {
            uint32_t t0 = TICKS_READ();
            while (w + 6 <= n) {
                uint32_t at = sch[w] | sch[w + 1] << 8 | sch[w + 2] << 16 | (uint32_t)sch[w + 3] << 24;
                if (at > s) break;
                ym2610_write(&chip, sch[w + 4], sch[w + 5]); w += 6;
            }
            int32_t o[3];
            ym2610_generate(&chip, o);
            ticks += TICKS_READ() - t0;
            for (int c = 0; c < 3; c++) { j++; s1 += o[c]; s2 += (int64_t)o[c] * j; }
        }
        debugf("YMSEC %lu us=%lu misses=%lu s1=%lld s2=%lld\n", (unsigned long)sec,
               (unsigned long)TICKS_TO_US(ticks), (unsigned long)misses, (long long)s1, (long long)s2);
#ifdef YM2610_PROFILE
        debugf("YMPROF %lu fmclk=%lu fmout=%lu adpcma=%lu adpcmb=%lu ssg=%lu\n", (unsigned long)sec,
               (unsigned long)TICKS_TO_US(ym2610_prof[0]), (unsigned long)TICKS_TO_US(ym2610_prof[1]), (unsigned long)TICKS_TO_US(ym2610_prof[2]),
               (unsigned long)TICKS_TO_US(ym2610_prof[3]), (unsigned long)TICKS_TO_US(ym2610_prof[4]));
#endif
    }
    debugf("KOF YM TEST DONE\n");
    for (;;) {}
}
