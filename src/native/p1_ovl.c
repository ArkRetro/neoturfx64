/* P1's measurement cartridge (Makefile $(GAME)-p1.z64): the native code's overlays as the product's, src/native/nat_nhw.c's
 * loader (novl.bin, read by PI DMA into its windows and decoded there), copied for the build without nat_nhw.c (P1's
 * glue is src/native/p1hw.c); its statistics left out. */
#include "kof_crash.h"
#include <stdint.h>
#include <string.h>
#include <n64sys.h>
#include <dma.h>
#include <dragonfs.h>
#include <debug.h>
#include <malloc.h>
#include <stdlib.h>
#include "nat_ovl_cfg.h"
#ifndef NAT_OVL_LEVEL
#define NAT_OVL_LEVEL 1
#endif
/* (at a multiple of the I-cache's 16 KB: the windows' sets the same in every build of the cartridge, whatever the length
 * of .text and the data, so that the layout of .text holds, tools/icache_layout.py --fixed-from) */
uint8_t nat_ovl_windows[NAT_OVL_WINDOWS * NAT_OVL_WINDOW_BYTES] __attribute__((aligned(16384)));
static uint32_t ovl_cart, ovl_count, *ovl_tab;   /* per group: offset, bytes, window | stored bytes << 8 */
extern uint8_t nat_ovl_win[], nat_ovl_span[];    /* the generated main file's (tools/recomp/native_rt.h) */
extern const int nat_ovl_ngroups;
uint32_t p1_ovl_n, p1_ovl_ticks; static uint32_t ovl_n, ovl_bytes, ovl_ticks, ovl_frame, ovl_fticks;
/* novl.bin's format (Makefile NAT_OVL_LEVEL, tools/asset_blocks.c ovl): its magic and the in-place decoder of its
 * compressed groups (libdragon's, as asset_load's for that level); with level 0 every group is as it is */
#ifndef NAT_OVL_LEVEL
#define NAT_OVL_LEVEL 2
#endif
#if NAT_OVL_LEVEL == 2
#define NAT_OVL_MAGIC "KOVZ"
#define NAT_OVL_DECODE decompress_aplib_full_inplace
#elif NAT_OVL_LEVEL == 1
#define NAT_OVL_MAGIC "KOV1"
#define NAT_OVL_DECODE decompress_lz4_full_inplace
#else
#define NAT_OVL_MAGIC "KOV0"
#endif
#ifdef NAT_OVL_DECODE
extern int NAT_OVL_DECODE(const uint8_t *in, size_t cmp_size, uint8_t *out, size_t size);
#endif
/* rom:/p1pre.bin (tools/p1_preload.py, from the host's runs): the groups and the P ROM's pages each phase needs. In the time
 * a step leaves over they come in before the step that needs them, each only if the slowest one so far would end before
 * the next VI. None puts out another one of the phase's. Nothing here is the game's state */
#include "neo/neo_hw.h"
#include "nhw.h"
int nat_ovl_pre(int g, const uint32_t *keep); int nhw_page_pre(uint32_t pg, const uint32_t *keep);
static uint16_t *pre_tab; static const uint16_t *pre_p; static uint32_t pre_ng, pre_np, pre_max[2];
static uint32_t *pre_keep_g, pre_keep_p[(NHW_ROM_PAGES + 31) / 32];
uint32_t p1_pre_n[2];   /* (groups, pages brought in so) */
static void pre_init(void) {
    int fh = dfs_open("p1pre.bin"); if (fh < 0) { kof_crashf("P1: no rom:/p1pre.bin"); }
    int n = dfs_size(fh); pre_tab = malloc((size_t)n); dfs_read(pre_tab, 1, n, fh); dfs_close(fh);
    if (pre_tab[1] != nat_ovl_ngroups) { kof_crashf("P1: p1pre.bin is for %u groups, not %d", (unsigned)pre_tab[1], nat_ovl_ngroups); }
    pre_keep_g = malloc((size_t)(nat_ovl_ngroups + 31) / 32 * 4);
}
static void pre_phase(uint32_t ph) {
    memset(pre_keep_g, 0, (size_t)(nat_ovl_ngroups + 31) / 32 * 4); memset(pre_keep_p, 0, sizeof pre_keep_p); pre_ng = pre_np = 0;
    if (ph >= pre_tab[0]) return;   /* (a word the game has not set yet) */
    const uint16_t *c = pre_tab + 2; pre_p = c + 2 * pre_tab[0];
    for (uint32_t i = 0; i < ph; i++) pre_p += c[2 * i] + c[2 * i + 1];
    pre_ng = c[2 * ph]; pre_np = c[2 * ph + 1];
    for (uint32_t i = 0; i < pre_ng; i++) pre_keep_g[pre_p[i] >> 5] |= 1u << (pre_p[i] & 31);
    for (uint32_t i = 0; i < pre_np; i++) pre_keep_p[pre_p[pre_ng + i] >> 5] |= 1u << (pre_p[pre_ng + i] & 31);
}
/* one load at most; false: none left, or no time for it before vi_at (TICKS_READ) */
bool p1_pre_idle(uint32_t vi_at) {
    static uint32_t phase = ~0u, ig, ip;
    if (!pre_tab) return false;
    uint32_t ph = (uint32_t)NEO.ram[0x1adc] << 8 | NEO.ram[0x1add];
    if (ph != phase) { phase = ph; ig = ip = 0; pre_phase(ph); }
    for (;;) {
        int k = ip < pre_np ? 1 : ig < pre_ng ? 0 : -1;   /* the pages first: a phase's all fit */
        if (k < 0) return false;
        uint32_t t0 = TICKS_READ(); if ((int32_t)(vi_at - t0) <= (int32_t)pre_max[k]) return false;
        int got = k ? nhw_page_pre(pre_p[pre_ng + ip++], pre_keep_p) : nat_ovl_pre(pre_p[ig++], pre_keep_g);
        uint32_t t = TICKS_READ() - t0; if (got) { p1_pre_n[k]++; if (t > pre_max[k]) pre_max[k] = t; return true; }
    }
}
void p1_ovl_init(void) {
    pre_init();
    uint32_t h[4] __attribute__((aligned(16)));
    ovl_cart = dfs_rom_addr("novl.bin");
    if (!ovl_cart) { kof_crashf("NATOVL no novl.bin"); }
    data_cache_hit_writeback_invalidate(h, sizeof h);
    dma_read(h, ovl_cart, sizeof h);
    ovl_count = h[1];
    if (memcmp(h, NAT_OVL_MAGIC, 4) || h[2] != NAT_OVL_WINDOWS || h[3] != NAT_OVL_WINDOW_BYTES) { kof_crashf("NATOVL bad novl.bin"); }
    ovl_tab = memalign(16, (12 * ovl_count + 15) & ~15u);
    data_cache_hit_writeback_invalidate(ovl_tab, 12 * ovl_count);
    dma_read(ovl_tab, ovl_cart + 16, 12 * ovl_count);
    if ((int)ovl_count != nat_ovl_ngroups) { kof_crashf("NATOVL novl.bin has %lu groups", (unsigned long)ovl_count); }
    /* the window each group was linked at, and the windows it takes (tools/link_cpu_overlays.py --window-bytes) */
    for (uint32_t g = 0; g < ovl_count; g++) {
        nat_ovl_win[g] = (uint8_t)(ovl_tab[3 * g + 2] & 0xff);
        nat_ovl_span[g] = (uint8_t)((ovl_tab[3 * g + 1] + NAT_OVL_WINDOW_BYTES - 1) / NAT_OVL_WINDOW_BYTES);
    }
    debugf("KOF NATOVL groups=%lu windows=%d x %d\n", (unsigned long)ovl_count, NAT_OVL_WINDOWS, NAT_OVL_WINDOW_BYTES);
}
void *nat_ovl_fetch(int g, int w) {
    uint32_t t0 = TICKS_READ();
    uint32_t off = ovl_tab[3 * g], n = ovl_tab[3 * g + 1], stored = ovl_tab[3 * g + 2] >> 8;
    uint8_t *win = nat_ovl_windows + (uint32_t)w * NAT_OVL_WINDOW_BYTES;
    if ((int)(ovl_tab[3 * g + 2] & 0xff) != w) { kof_crashf("NATOVL group %d: window %lu, not %d", g, (unsigned long)(ovl_tab[3 * g + 2] & 0xff), w); }
    if (stored == n) {
        data_cache_hit_writeback_invalidate(win, n);
        dma_read(win, ovl_cart + off, n);
    } else {
#ifndef NAT_OVL_DECODE
        kof_crashf("NATOVL group %d: stored in %lu bytes", g, (unsigned long)stored);
#else
        /* read to the end of the windows the group takes (room) and decoded in place behind the PI DMA; the PI
         * address as in recomp_ovl_call, whole 8-byte words (the file pads each group to 16 bytes) */
        uint32_t room = (n + NAT_OVL_WINDOW_BYTES - 1) / NAT_OVL_WINDOW_BYTES * NAT_OVL_WINDOW_BYTES;
        uint32_t at = (room - stored) & ~7u;
        data_cache_hit_writeback_invalidate(win, room);
        dma_read_async(win + at, (ovl_cart + off) & 0x1FFFFFFFu, (stored + 7) & ~7u);
        int got = NAT_OVL_DECODE(win + at, stored, win, n);
        dma_wait();
        if (got != (int)n) { kof_crashf("NATOVL group %d: decoded %d bytes, not %lu", g, got, (unsigned long)n); }
        data_cache_hit_writeback_invalidate(win, room);
#endif
    }
    inst_cache_hit_invalidate(win, n);
    uint32_t t = TICKS_READ() - t0;
    ovl_n++; ovl_frame++; ovl_bytes += n; ovl_ticks += t; ovl_fticks += t; p1_ovl_n++; p1_ovl_ticks += t;
    return win;
}
