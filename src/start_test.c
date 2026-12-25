/* The start sequence alone (a test cartridge, never delivered: `make $(GAME)-start.z64`): the 3D NEOGEO logo with
 * "Port by ArkRetro" (src/neogeo_logo.c, src/logo_credit.c), then the soft DIP screen (src/kof_options.c) on the
 * FlashRAM's backup RAM (src/kof_save.c), and then, where the game cartridge would start the 68000, a screen with
 * the bytes 0xD00220-0xD0022F the game would find (kof_options_apply on the RAM the FlashRAM holds or rom:/sram0.bin).
 * Its romfs (tools/build_start_romfs.py): the logo's two files, bios.bin (sp-s2.sp1 in the 68000's byte order),
 * prom.bin (the P ROM's first 64 KB: the header and the soft DIP table) and sram0.bin. No 68000, no Z80. */
#include <libdragon.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "neogeo_logo.h"
#include "kof_options.h"
#include "kof_save.h"
#include "kof_reset.h"

static uint8_t *prom, *bios;
static uint8_t *file(const char *name, size_t n) {
    uint8_t *b = malloc(n); int f = dfs_open(name);
    if (!b || f < 0 || dfs_read(b, 1, (int)n, f) != (int)n) { debugf("KOF START no rom:/%s\n", name); abort(); }
    dfs_close(f); return b;
}
static void fetch(uint8_t *dst, uint32_t off, uint32_t len) {
    for (uint32_t i = 0; i < len; i++) dst[i] = off + i < 0x10000 ? prom[off + i] : 0xff;
}

int main(void) {
    debug_init_isviewer(); debug_init_usblog();
    dfs_init(DFS_DEFAULT_LOCATION);
    display_init(RESOLUTION_320x240, DEPTH_32_BPP, 2, GAMMA_NONE, FILTERS_DISABLED);
    rdpq_init();
    joypad_init();
    kof_reset_init();
    kof_neogeo_logo();
    kof_rsp_watch_init();
    prom = file("prom.bin", 0x10000); bios = file("bios.bin", 0x20000);
    kof_options_screen(fetch, bios);
    uint8_t *sram = malloc(65536);
    bool kept = kof_save_read(sram, bios), applied = kof_options_apply(sram);
    char hex[3 * 16 + 1];
    for (int i = 0; i < 16; i++) snprintf(hex + 3 * i, 4, " %02x", sram[0x220 + i]);
    debugf("KOF START game would start: ram=%s applied=%d d00220:%s\n", kept ? "flash" : "blank", applied, hex);
    for (;;) {
        KOF_RESET_POLL("start");
        surface_t *d = display_get();
        graphics_fill_screen(d, 0); graphics_set_color(0xffffffff, 0);
        graphics_draw_text(d, 24, 60, "THE GAME WOULD START HERE");
        graphics_draw_text(d, 24, 90, kept || applied ? "BACKUP RAM 0xD00220:" : "BACKUP RAM: BLANK (BIOS DEFAULTS)");
        if (kept || applied) { char a[25]; memcpy(a, hex + 1, 23); a[23] = 0; graphics_draw_text(d, 24, 110, a); graphics_draw_text(d, 24, 122, hex + 25); }
        display_show(d);
    }
}
