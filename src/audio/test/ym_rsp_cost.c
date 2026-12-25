/* kof-ymrsp-test.z64 (tools/test_ym_ares.py): src/audio/ym2610.c with the
 * FM output stage on the RSP (src/audio/rsp/rsp_fm.S). Same input and same
 * YMSEC lines as ym_c_cost.c (checksums of the int32 triples, compared with
 * the host replay); us= is the CPU part (ym2610_generate_split, the final
 * sum and clamp), rsp= the time the CPU waits for the overlay to run each
 * block (the CPU does nothing else meanwhile, so it is the RSP time plus
 * the queue overhead). Blocks of 256 samples. */
#include <libdragon.h>
#include <stdlib.h>
#include <string.h>
#include "../ym2610.h"
#ifdef YM2610_PROFILE
extern uint32_t ym2610_prof[5];
#endif

#ifdef FM_VEC	/* kof-ymrspv-test.z64: the vector overlay */
DEFINE_RSP_UCODE(rsp_fmv);
#define FM_UCODE rsp_fmv
#define FM_STATE 2224
#define FM_BLOB 904
#define FM_TABLES ym2610_rspv_tables
#else
DEFINE_RSP_UCODE(rsp_fm);
#define FM_UCODE rsp_fm
#define FM_STATE (1040 + 48)
#define FM_BLOB 520
#define FM_TABLES ym2610_rsp_tables
#endif
static uint32_t fm_id;
#define BLOCK 256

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
static inline int32_t c16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
static uint16_t recs[BLOCK][36] __attribute__((aligned(16)));
static int32_t fmout[BLOCK][2] __attribute__((aligned(16)));
static uint16_t tables[904] __attribute__((aligned(16)));

int main(void) {
    debug_init_isviewer(); debug_init_usblog();
    dfs_init(DFS_DEFAULT_LOCATION);
    rspq_init();
    void *state = UncachedAddr(rspq_overlay_get_state(&FM_UCODE));
    memset(state, 0, FM_STATE);
    fm_id = rspq_overlay_register(&FM_UCODE);
    memcpy(tables, FM_TABLES(), FM_BLOB * 2);
    data_cache_hit_writeback(tables, sizeof tables);
    rspq_write(fm_id, 0, PhysicalAddr(tables));
    rspq_wait();

    vrom_pi = dfs_rom_addr("ym/vrom.bin");
    for (int i = 0; i < 64; i++) tags[i] = -1;
    int n; uint8_t *sch = load("rom:/ym/schedule.bin", &n);
    static ym2610_t chip;
    ym2610_init(&chip, vrom_read);
    const uint32_t RATE = 55555;
    uint32_t last = sch[n - 6] | sch[n - 5] << 8 | sch[n - 4] << 16 | (uint32_t)sch[n - 3] << 24;
    uint32_t total = (last / RATE + 1) * RATE;
    debugf("KOF YM TEST writes=%d samples=%lu (C + RSP FM)\n", n / 6, (unsigned long)total);
    static int32_t side[BLOCK][3];
    int w = 0;
    for (uint32_t sec = 0; sec * RATE < total; sec++) {
        uint32_t ticks = 0, rticks = 0; misses = 0;
#ifdef YM2610_PROFILE
        memset(ym2610_prof, 0, sizeof ym2610_prof);
#endif
        int64_t s1 = 0, s2 = 0, j = 0;
        for (uint32_t s0 = sec * RATE; s0 < (sec + 1) * RATE; s0 += BLOCK) {
            uint32_t nb = (sec + 1) * RATE - s0; if (nb > BLOCK) nb = BLOCK;
            uint32_t t0 = TICKS_READ();
            for (uint32_t i = 0; i < nb; i++) {
                uint32_t s = s0 + i;
                while (w + 6 <= n) {
                    uint32_t at = sch[w] | sch[w + 1] << 8 | sch[w + 2] << 16 | (uint32_t)sch[w + 3] << 24;
                    if (at > s) break;
                    ym2610_write(&chip, sch[w + 4], sch[w + 5]); w += 6;
                }
                ym2610_generate_split(&chip, side[i], recs[i]);
            }
            data_cache_hit_writeback(recs, nb * sizeof recs[0]);
            data_cache_hit_writeback_invalidate(fmout, nb * sizeof fmout[0]);
            uint32_t t1 = TICKS_READ();
            rspq_write(fm_id, 1, nb, PhysicalAddr(recs), PhysicalAddr(fmout));
            rspq_wait();
            uint32_t t2 = TICKS_READ();
            for (uint32_t i = 0; i < nb; i++) {
                side[i][0] = c16(side[i][0] + fmout[i][0]);
                side[i][1] = c16(side[i][1] + fmout[i][1]);
            }
            ticks += (t1 - t0) + (TICKS_READ() - t2); rticks += t2 - t1;
            for (uint32_t i = 0; i < nb; i++)
                for (int c = 0; c < 3; c++) { j++; s1 += side[i][c]; s2 += (int64_t)side[i][c] * j; }
        }
        debugf("YMSEC %lu us=%lu misses=%lu s1=%lld s2=%lld rsp=%lu\n", (unsigned long)sec,
               (unsigned long)TICKS_TO_US(ticks), (unsigned long)misses, (long long)s1, (long long)s2,
               (unsigned long)TICKS_TO_US(rticks));
#ifdef YM2610_PROFILE
        debugf("YMPROF %lu fmclk=%lu rec=%lu adpcma=%lu adpcmb=%lu ssg=%lu\n", (unsigned long)sec,
               (unsigned long)TICKS_TO_US(ym2610_prof[0]), (unsigned long)TICKS_TO_US(ym2610_prof[1]), (unsigned long)TICKS_TO_US(ym2610_prof[2]),
               (unsigned long)TICKS_TO_US(ym2610_prof[3]), (unsigned long)TICKS_TO_US(ym2610_prof[4]));
#endif
    }
    debugf("KOF YM TEST DONE\n");
    for (;;) {}
}
