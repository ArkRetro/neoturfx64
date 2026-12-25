/* Decoding times of libdragon's asset levels on the cartridge's data (docs/INTEGRATION.md 3.3): whole files with
 * asset_load (rom:/lN/), and blocks read at random from block packs (src/blk_pack.c): sprite blocks of 1 KiB (the
 * first 4 MB of the C-ROM tiles) and P ROM pages of 4 KiB, each checked against the raw file. Built from
 * build/asset_bench/romfs (never in git). */
#include <libdragon.h>
#include <malloc.h>
#include <string.h>
#include "blk_read.h"
static const char *const whole[] = {"bios.bin", "fix.bin", "m1.bin", "zoomy.bin"};
static void bench_pack(const char *name, const char *raw) {
    blk_pack_t p;
    if (!blk_open(&p, name)) return;
    uint8_t *ref = asset_load(raw, NULL);
    uint8_t *dst = memalign(16, p.bs + 16), *stg = memalign(16, p.bs + 32);
    uint32_t bad = 0, t = 0, tmax = 0;
    /* in a scattered order (as misses come): b * 2017 mod nb */
    for (uint32_t i = 0; i < p.nb; i++) {
        uint32_t b = (uint32_t)((uint64_t)i * 2017u % p.nb);
        uint32_t t0 = TICKS_READ();
        bool ok = blk_read(&p, b, dst, stg);
        uint32_t d = TICKS_READ() - t0; t += d; if (d > tmax) tmax = d;
        uint32_t n = b + 1 < p.nb ? p.bs : p.size - b * p.bs;
        if (!ok || memcmp(dst, ref + (size_t)b * p.bs, n)) bad++;
    }
    debugf("KOF BENCH pack %s level %lu block %lu: %lu blocks, %lu bad, %lu us in all, %lu ns per block, max %lu us, compressed %lu bytes\n",
           name, (unsigned long)p.level, (unsigned long)p.bs, (unsigned long)p.nb, (unsigned long)bad, (unsigned long)TICKS_TO_US(t),
           (unsigned long)(TICKS_TO_US((uint64_t)t * 1000) / p.nb), (unsigned long)TICKS_TO_US(tmax), (unsigned long)(p.off[p.nb] - p.off[0]));
    free(ref); free(dst); free(stg);
}
int main(void) {
    debug_init_isviewer(); debug_init_usblog();
    dfs_init(DFS_DEFAULT_LOCATION);
    asset_init_compression(2); asset_init_compression(3);
    for (int l = 1; l <= 3; l++) for (int i = 0; i < 4; i++) {
        char fn[64]; snprintf(fn, sizeof fn, "rom:/l%d/%s", l, whole[i]);
        int sz; uint32_t t0 = TICKS_READ();
        void *d = asset_load(fn, &sz);
        uint32_t us = TICKS_TO_US(TICKS_READ() - t0);
        char rn[64]; snprintf(rn, sizeof rn, "rom:/raw/%s", whole[i]);
        void *r = asset_load(rn, NULL);
        debugf("KOF BENCH whole %s: %d bytes in %lu us, %s\n", fn, sz, (unsigned long)us, memcmp(d, r, sz) ? "DIFFERENT" : "equal");
        free(d); free(r);
    }
    for (int l = 1; l <= 3; l++) {
        char n[32]; snprintf(n, sizeof n, "spr%d.blk", l); bench_pack(n, "rom:/spr.raw");
        snprintf(n, sizeof n, "p%d.blk", l); bench_pack(n, "rom:/p.raw");
    }
    debugf("KOF BENCH done\nKOF LIVE done\n");
    for (;;) {}
}
