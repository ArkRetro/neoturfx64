#include <libdragon.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kof_reset.h"
#include "kof_options.h"
#include "kof_save.h"

/* The port's options screen (at every power-on, after the NEOGEO logo and before the 68000; the game cartridges, KOF_SAVE in kof_main.c): the
 * cartridge's soft DIP as the BIOS's SETTING UP THE SOFT DIP menu would set them, nothing else. The game is a
 * parameter only through its P ROM: everything shown comes from the table its header points to for the BIOS's
 * region (the euro BIOS reads it at 0xC1162E-0xC11638: the long at 0x116 + 4 * the country byte at 0xC00401, which
 * is 2 in sp-s2.sp1, so 0x11E): at 0 the game's 16-character name, at 0x10 two time settings and at 0x14 two counts
 * (0xFF: none; all six 0xFF in KOF98, 0xa8e60, and in Pulstar, 0x200, so the screen has no editor for them), at
 * 0x16 ten option bytes (high nibble the default, low nibble the number of values, 0 ends the list: KOF98 has 10,
 * Pulstar 8), from 0x20 each option's 12-character title and then its values'. The values go where the BIOS keeps
 * slot 1's soft DIP in the backup RAM, 0xD00226 + option, after the six 0xFF of the times and counts at 0xD00220
 * (as MAME 0.264's nvram after a first boot: KOF98 in lane C's sdip run; Pulstar in tools/mame/run_probe.sh,
 * docs/CONTROLES.md), and the BIOS copies the 16 bytes from 0xD00220 to 0x10FD84 at boot (option k at 0x10FD8A + k,
 * where the game reads it). They are kept in the FlashRAM's copy of the RAM (src/kof_save.c).
 *
 * A FlashRAM without a RAM the BIOS initialised (a first power-on, or a cartridge that does not keep it): the values
 * can be changed too. Left as they are, the RAM starts at zero and the BIOS initialises it, as MAME with no nvram.
 * With a change, the machine starts as one already initialised whose operator set them: rom:/sram0.bin, the backup
 * RAM MAME 0.264 is left with by a boot of this ROM with no nvram (the init_sram.bin of the capture the Makefile
 * names), with the options on it, as in the captures chain_opts_*; it goes to the whole FlashRAM.
 * kof_options_apply gives the 68000's RAM the chosen values whatever the FlashRAM kept. */

#define NOPT 10
/* The port's own options, not the cartridge's (Pulstar: docs/CONTROLES.md, "Barra de energía"): rows after the soft DIP,
 * always changeable (they are not on the backup RAM), kept in the FlashRAM's port page (kof_save_port_read / write:
 * "KPRT", a version byte, then the values; any other page, a first power-on, gives the defaults, 0). */
static const char *const port_title[KOF_NPORT_MAX] = {"ENERGY BAR"};
static const char *const port_vals[KOF_NPORT_MAX][2] = {{"OFF", "ON"}};
uint8_t kof_port_opt[KOF_NPORT_MAX];
int kof_port_n;   /* (set by kof_main.c before the screen: this file is built once for every game) */
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static void text(surface_t *d, int x, int y, const uint8_t *s, int n, uint32_t colour) {
    char b[17]; memcpy(b, s, (size_t)n); b[n] = 0;
    for (int i = 0; i < n; i++) if ((uint8_t)b[i] < 0x20 || (uint8_t)b[i] > 0x7e) b[i] = ' ';
    graphics_set_color(colour, 0); graphics_draw_text(d, x, y, b);
}

static uint8_t chosen[NOPT] __attribute__((section(".sbss.chosen"))); static int nchosen;   /* the values to start with; 0: no change made */
static bool fresh;                                /* they go on rom:/sram0.bin, not on a RAM the FlashRAM held */

static bool base_ram(uint8_t *sram) {
    int f = dfs_open("sram0.bin"); if (f < 0) return false;
    bool ok = dfs_read(sram, 1, 65536, f) == 65536;
    dfs_close(f); return ok;
}

bool kof_options_apply(uint8_t *sram) {
    if (!nchosen || (fresh && !base_ram(sram))) return false;
    memcpy(sram + 0x226, chosen, (size_t)nchosen);
    return true;
}

void kof_options_screen(void (*fetch)(uint8_t *dst, uint32_t off, uint32_t len), const uint8_t *bios) {
    uint8_t *sram = malloc(65536), *rom = malloc(3 * 4096);
    if (!sram || !rom) { free(sram); free(rom); return; }
    bool ok = kof_save_read(sram, bios);
    fetch(rom, 0, 4096);
    uint32_t t = be32(rom + 0x116 + 4 * bios[0x401]), base = t & ~4095u;   /* (0xC11632) */
    for (int i = 0; i < 3; i++) fetch(rom + i * 4096, base + i * 4096, 4096);
    const uint8_t *tab = rom + (t - base);
    const uint8_t *title[NOPT], *vals[NOPT]; int count[NOPT], cur[NOPT], nopt = 0;
    const uint8_t *s = tab + 0x20;
    for (int k = 0; k < NOPT && tab[0x16 + k]; k++) {
        count[k] = tab[0x16 + k] & 15; title[k] = s; vals[k] = s + 12; s += 12 * (1 + count[k]);
        cur[k] = ok ? sram[0x226 + k] : tab[0x16 + k] >> 4;
        if (cur[k] >= count[k]) cur[k] = tab[0x16 + k] >> 4;
        nopt = k + 1;
    }
    debugf("KOF OPTIONS table=%06lx options=%d ram=%s\n", (unsigned long)t, nopt, ok ? "flash" : "blank");
    fresh = !ok; bool can = ok || base_ram(sram);
    int sel = 0; bool changed = false, armed = false, port_changed = false;
    uint8_t page[128] __attribute__((aligned(8)));
    if (kof_port_n) {
        kof_save_port_read(page);
        bool valid = !memcmp(page, "KPRT", 4) && page[4] == 1;
        for (int k = 0; k < kof_port_n; k++) kof_port_opt[k] = valid && page[5 + k] < 2 ? page[5 + k] : 0;
        debugf("KOF OPTIONS port page %s:", valid ? "kept" : "blank");
        for (int k = 0; k < kof_port_n; k++) debugf(" %u", kof_port_opt[k]);
        debugf("\n");
    }
    int nrow = nopt + kof_port_n;
    uint32_t white = graphics_make_color(0xff, 0xff, 0xff, 0xff), yellow = graphics_make_color(0xff, 0xe0, 0x40, 0xff),
             grey = graphics_make_color(0x80, 0x80, 0x80, 0xff);
    for (;;) {
        KOF_RESET_POLL("options");   /* (src/kof_reset.c) */
        joypad_poll();
        joypad_buttons_t held = joypad_get_buttons_held(JOYPAD_PORT_1), p = joypad_get_buttons_pressed(JOYPAD_PORT_1);
        if (!held.start) armed = true;
        if (armed && p.start) break;
        /* the analog stick as the D-pad (libdragon's own threshold) */
        int sx = joypad_get_axis_pressed(JOYPAD_PORT_1, JOYPAD_AXIS_STICK_X), sy = joypad_get_axis_pressed(JOYPAD_PORT_1, JOYPAD_AXIS_STICK_Y);
        if (p.d_up || p.c_up || sy > 0) sel = (sel + nrow - 1) % nrow;
        if (p.d_down || p.c_down || sy < 0) sel = (sel + 1) % nrow;
        if (sel >= nopt) {   /* a port option: two values */
            if (p.d_right || p.d_left || p.a || p.b || sx) { kof_port_opt[sel - nopt] ^= 1; port_changed = true; }
        } else if (can && (p.d_right || p.d_left || p.a || p.b || sx)) {
            int d = (p.d_left || p.b || sx < 0) ? count[sel] - 1 : 1;
            cur[sel] = (cur[sel] + d) % count[sel]; changed = true;
        }
        surface_t *d = display_get();
        graphics_fill_screen(d, 0);
        text(d, 96, 16, tab, 16, white);   /* (the name's 16 characters, centred on the 320 pixels) */
        for (int k = 0; k < nopt; k++) {
            uint32_t c = k == sel ? yellow : can ? white : grey;
            if (k == sel) graphics_set_color(c, 0), graphics_draw_text(d, 12, 44 + k * 16, ">");
            text(d, 24, 44 + k * 16, title[k], 12, c);
            text(d, 176, 44 + k * 16, vals[k] + 12 * cur[k], 12, c);
        }
        for (int k = 0; k < kof_port_n; k++) {
            int r = nopt + k; uint32_t c = r == sel ? yellow : white;
            graphics_set_color(c, 0);
            if (r == sel) graphics_draw_text(d, 12, 44 + r * 16, ">");
            graphics_draw_text(d, 24, 44 + r * 16, port_title[k]);
            graphics_draw_text(d, 176, 44 + r * 16, port_vals[k][kof_port_opt[k]]);
        }
        graphics_set_color(grey, 0); graphics_draw_text(d, 24, 216, "D-PAD: CHANGE   START: PLAY");
        display_show(d);
    }
    if (can && changed) {
        for (int k = 0; k < nopt; k++) sram[0x226 + k] = (uint8_t)cur[k];
        for (int k = 0; k < nopt; k++) chosen[k] = (uint8_t)cur[k];
        nchosen = nopt;
        for (unsigned s = 0; s < (fresh ? 4u : 1u); s++) kof_save_write_sector(sram + s * 16384, s);
        char hex[3 * NOPT + 1] = "";
        for (int k = 0; k < nopt; k++) snprintf(hex + 3 * k, 4, " %02x", sram[0x226 + k]);
        debugf("KOF OPTIONS saved%s\n", hex);
    }
    if (port_changed) {
        memset(page, 0xff, sizeof page); memcpy(page, "KPRT", 4); page[4] = 1;
        for (int k = 0; k < kof_port_n; k++) page[5 + k] = kof_port_opt[k];
        kof_save_port_write(page);
        debugf("KOF OPTIONS port saved:");
        for (int k = 0; k < kof_port_n; k++) debugf(" %u", kof_port_opt[k]);
        debugf("\n");
    }
    free(sram); free(rom);
}
