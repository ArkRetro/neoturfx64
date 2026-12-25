/* kof-ymev-test.z64 (tools/test_ym_ares.py): the FM split by events
 * (ym2610_generate_ev on the CPU, the engine model ym2610_fmeng_sample in
 * its place on the RSP, here also on the CPU). us= is the CPU side only
 * (register writes + ym2610_generate_ev), eng= the engine model; the
 * checksums are of the final outputs, as in ym_c_cost.c. Based on: cost of src/audio/ym2610.c (the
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

/* V-ROM through a 4-way set-associative cache of 64 x 256-byte lines
 * (16 sets, LRU): the 6 ADPCM-A channels and the ADPCM-B stream from
 * different places of the V-ROM, and a direct-mapped cache made them evict
 * each other (up to 11 373 misses per second). */
static uint32_t vrom_pi, misses;
static uint8_t cache[64][256] __attribute__((aligned(16)));
static int32_t tags[64];
static uint32_t used[64], clock_;
static uint8_t vrom_read(uint32_t a) {
    int32_t blk = (int32_t)(a >> 8);
    uint32_t set = (blk & 15) * 4, victim = set;
    for (uint32_t i = set; i < set + 4; i++) {
        if (tags[i] == blk) { used[i] = ++clock_; return cache[i][a & 255]; }
        if (used[i] < used[victim]) victim = i;
    }
    data_cache_hit_writeback_invalidate(cache[victim], 256);
    dma_read(cache[victim], vrom_pi + ((uint32_t)blk << 8), 256);
    tags[victim] = blk; used[victim] = ++clock_; misses++;
    return cache[victim][a & 255];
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
    static ym_fmeng_t eng;
    ym2610_fmeng_init(&eng);
    const uint32_t RATE = 55555;
    uint32_t last = sch[n - 6] | sch[n - 5] << 8 | sch[n - 4] << 16 | (uint32_t)sch[n - 3] << 24;
    uint32_t total = (last / RATE + 1) * RATE;
    debugf("KOF YM TEST writes=%d samples=%lu (C)\n", n / 6, (unsigned long)total);
    int w = 0;
    for (uint32_t sec = 0; sec * RATE < total; sec++) {
        uint32_t ticks = 0, eticks = 0; misses = 0;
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
            int32_t o[3], fm[2];
            static ym_fmev_t ev;
            int has = ym2610_generate_ev(&chip, o, &ev);
            uint32_t t1 = TICKS_READ();
            ticks += t1 - t0;
            ym2610_fmeng_sample(&eng, has ? &ev : 0, fm);
            o[0] = o[0] + fm[0]; o[0] = o[0] < -32768 ? -32768 : o[0] > 32767 ? 32767 : o[0];
            o[1] = o[1] + fm[1]; o[1] = o[1] < -32768 ? -32768 : o[1] > 32767 ? 32767 : o[1];
            eticks += TICKS_READ() - t1;
            for (int c = 0; c < 3; c++) { j++; s1 += o[c]; s2 += (int64_t)o[c] * j; }
        }
        debugf("YMSEC %lu us=%lu misses=%lu s1=%lld s2=%lld eng=%lu\n", (unsigned long)sec,
               (unsigned long)TICKS_TO_US(ticks), (unsigned long)misses, (long long)s1, (long long)s2,
               (unsigned long)TICKS_TO_US(eticks));
#ifdef YM2610_PROFILE
        debugf("YMPROF %lu fmcpu=%lu x=%lu adpcma=%lu adpcmb=%lu ssg=%lu\n", (unsigned long)sec,
               (unsigned long)TICKS_TO_US(ym2610_prof[0]), (unsigned long)TICKS_TO_US(ym2610_prof[1]), (unsigned long)TICKS_TO_US(ym2610_prof[2]),
               (unsigned long)TICKS_TO_US(ym2610_prof[3]), (unsigned long)TICKS_TO_US(ym2610_prof[4]));
#endif
    }
    debugf("KOF YM TEST DONE\n");
    for (;;) {}
}
