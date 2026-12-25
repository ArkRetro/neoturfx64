/* kof-ymrspe-test.z64 (tools/test_ym_ares.py): the FM split by events with
 * the engine on the RSP (src/audio/rsp/rsp_fmeng.S: phases, envelopes,
 * SSG-EG, keystate, active; it writes the 72-byte records) followed by the
 * vector output stage (rsp_fmv.S). The CPU runs ym2610_generate_ev_block and
 * packs its events per block (format in rsp_fmeng.S). us= CPU, rsp= RSP
 * time of both overlays (queue included). Blocks of up to 256 samples,
 * cut early when the event stream nears its 1024-byte DMEM buffer. */
#include <libdragon.h>
#include <stdlib.h>
#include <string.h>
#include "../ym2610.h"
#ifdef YM2610_PROFILE
extern uint32_t ym2610_prof[5];
#endif

DEFINE_RSP_UCODE(rsp_fmv);
DEFINE_RSP_UCODE(rsp_fmeng);
#define FM_UCODE rsp_fmv
#define FM_STATE 2224
#define FM_BLOB 904
#define FM_TABLES ym2610_rspv_tables
static uint32_t fm_id, fme_id;
#define EVBYTES 1024
static uint16_t evbuf[EVBYTES / 2] __attribute__((aligned(16)));
static uint32_t inc_blob[64] __attribute__((aligned(16)));
static uint32_t evn;   /* halfwords used */
static void pack(uint32_t idx, const ym_fmev_t *e);
/* ym2610_generate_ev_block callback: ctx is the run's first index in the block */
static int pack_cb(void *ctx, uint32_t i, const ym_fmev_t *e) {
    pack(*(uint32_t *)ctx + i, e);
    return evn + 141 + 1 > EVBYTES / 2;
}
static void pack(uint32_t idx, const ym_fmev_t *e) {
    uint16_t *p = &evbuf[evn];
    *p++ = (uint16_t)idx;
    *p++ = (uint16_t)((e->prepare ? 1 : 0) | (e->steps ? 2 : 0) | (e->lfo_am_set ? 4 : 0));
    if (e->lfo_am_set) *p++ = e->lfo_am;
    if (e->prepare) {
        for (int s = 0; s < 4; s++) {
            uint32_t c = e->ctl[s];
            *p++ = (uint16_t)((c & 7) << 1 | ((c >> 3) & 7) << 4 | ((c >> 8) & 1) << 7 | ((c >> 9) & 1) << 8);
            *p++ = (uint16_t)((1u << ((c >> 6) & 3)) - 1);
        }
        for (int i = 0; i < 16; i++) {
            const ym_fmev_op_t *o = &e->op[i];
            *p++ = (uint16_t)(o->step >> 16); *p++ = (uint16_t)o->step;
            *p++ = o->total_level; *p++ = o->eg_sustain;
            *p++ = (uint16_t)(o->eg_rate[0] << 8 | o->eg_rate[1]);
            *p++ = (uint16_t)(o->eg_rate[2] << 8 | o->eg_rate[3]);
            *p++ = (uint16_t)(o->am_en << 8 | o->ssg);
            *p++ = o->key;
        }
    } else if (e->steps)
        for (int i = 0; i < 16; i++) { *p++ = (uint16_t)(e->step[i] >> 16); *p++ = (uint16_t)e->step[i]; }
    evn = (uint32_t)(p - evbuf);
}
#define BLOCK 256

/* V-ROM through a 4-way set-associative cache of 64 x 256-byte lines
 * (16 sets, LRU): the 6 ADPCM-A channels and the ADPCM-B stream from
 * different places of the V-ROM, and a direct-mapped cache made them evict
 * each other (up to 11 373 misses per second). */
static uint32_t vrom_pi, misses;
static uint8_t cache[64][256] __attribute__((aligned(16)));
static int32_t tags[64];
static uint32_t used[64], clock_;
static const uint8_t *vrom_line(uint32_t line) {
    int32_t blk = (int32_t)line;
    uint32_t set = (blk & 15) * 4, victim = set;
    for (uint32_t i = set; i < set + 4; i++) {
        if (tags[i] == blk) { used[i] = ++clock_; return cache[i]; }
        if (used[i] < used[victim]) victim = i;
    }
    data_cache_hit_writeback_invalidate(cache[victim], 256);
    dma_read(cache[victim], vrom_pi + ((uint32_t)blk << 8), 256);
    tags[victim] = blk; used[victim] = ++clock_; misses++;
    return cache[victim];
}
static uint8_t vrom_read(uint32_t a) { return vrom_line(a >> 8)[a & 255]; }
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
    void *estate = UncachedAddr(rspq_overlay_get_state(&rsp_fmeng));
    memset(estate, 0, 1220);   /* rsp_fmeng.S saved state */
    fme_id = rspq_overlay_register(&rsp_fmeng);
    memcpy(inc_blob, ym2610_increment_table(), sizeof inc_blob);
    data_cache_hit_writeback(inc_blob, sizeof inc_blob);
    rspq_write(fme_id, 0, PhysicalAddr(inc_blob));
    data_cache_hit_writeback(tables, sizeof tables);
    rspq_write(fm_id, 0, PhysicalAddr(tables));
    rspq_wait();

    vrom_pi = dfs_rom_addr("ym/vrom.bin");
    for (int i = 0; i < 64; i++) tags[i] = -1;
    int n; uint8_t *sch = load("rom:/ym/schedule.bin", &n);
    static ym2610_t chip;
    ym2610_init(&chip, vrom_read);
    ym2610_set_read_line(&chip, vrom_line);
    const uint32_t RATE = 55555;
    uint32_t last = sch[n - 6] | sch[n - 5] << 8 | sch[n - 4] << 16 | (uint32_t)sch[n - 3] << 24;
    uint32_t total = (last / RATE + 1) * RATE;
    debugf("KOF YM TEST writes=%d samples=%lu (C + RSP FM)\n", n / 6, (unsigned long)total);
    static int32_t side[BLOCK][3];
    int w = 0;
    for (uint32_t sec = 0; sec * RATE < total; sec++) {
        uint32_t ticks = 0, rticks = 0, etick = 0; misses = 0;
#ifdef YM2610_PROFILE
        memset(ym2610_prof, 0, sizeof ym2610_prof);
#endif
        int64_t s1 = 0, s2 = 0, j = 0;
        for (uint32_t s0 = sec * RATE, nb; s0 < (sec + 1) * RATE; s0 += nb) {
            uint32_t lim = (sec + 1) * RATE - s0; if (lim > BLOCK) lim = BLOCK;
            uint32_t t0 = TICKS_READ();
            evn = 0; nb = 0;
            static ym_fmev_t ev;
            /* the chip runs in runs of samples between writes; a prepare
             * event is 3 + 1 + 8 + 128 halfwords: the block ends after the
             * event that leaves no room for one more and the end marker */
            for (;;) {
                uint32_t s = s0 + nb, nxt = ~0u;
                while (w + 6 <= n) {
                    uint32_t at = sch[w] | sch[w + 1] << 8 | sch[w + 2] << 16 | (uint32_t)sch[w + 3] << 24;
                    if (at > s) { nxt = at; break; }
                    ym2610_write(&chip, sch[w + 4], sch[w + 5]); w += 6;
                }
                uint32_t run = lim - nb;
                if (nxt - s < run) run = nxt - s;
                uint32_t m = ym2610_generate_ev_block(&chip, run, side + nb, &ev, pack_cb, &nb);
                nb += m;
                if (nb == lim || evn + 141 + 1 > EVBYTES / 2) break;
            }
            evbuf[evn] = 0xffff;
            data_cache_hit_writeback(evbuf, (evn + 1) * 2);
            data_cache_hit_writeback_invalidate(fmout, nb * sizeof fmout[0]);
            uint32_t t1 = TICKS_READ();
            rspq_write(fme_id, 1, nb, PhysicalAddr(evbuf), PhysicalAddr(recs));
            rspq_wait();
            etick += TICKS_READ() - t1;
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
        debugf("YMSEC %lu us=%lu misses=%lu s1=%lld s2=%lld rsp=%lu eng=%lu\n", (unsigned long)sec,
               (unsigned long)TICKS_TO_US(ticks), (unsigned long)misses, (long long)s1, (long long)s2,
               (unsigned long)TICKS_TO_US(rticks), (unsigned long)TICKS_TO_US(etick));
#ifdef YM2610_PROFILE
        debugf("YMPROF %lu fmcpu=%lu x=%lu adpcma=%lu adpcmb=%lu ssg=%lu\n", (unsigned long)sec,
               (unsigned long)TICKS_TO_US(ym2610_prof[0]), (unsigned long)TICKS_TO_US(ym2610_prof[1]), (unsigned long)TICKS_TO_US(ym2610_prof[2]),
               (unsigned long)TICKS_TO_US(ym2610_prof[3]), (unsigned long)TICKS_TO_US(ym2610_prof[4]));
#endif
    }
    debugf("KOF YM TEST DONE\n");
    for (;;) {}
}
