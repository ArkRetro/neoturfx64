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
 * is 2 in sp-s2.sp1, so 0x11E): at 0 the game's 16-character name, at 0x10 two time settings (words, minutes and
 * seconds in BCD; 0xFFFF: none) and at 0x14 two counts (bytes; 0xFF: none): all six 0xFF in KOF98 (0xa8e60) and
 * Pulstar (0x200); Neo Turf Masters (0xDF64) has the time 0:30 (TIME) and the count 3 (HOLE(1st)). At 0x16 ten
 * option bytes (high nibble the default, low nibble the number of values, 0 ends the list: KOF98 has 10, Pulstar 8,
 * Neo Turf Masters 10), from 0x20 a 12-character title for each time and count there is, then each option's title
 * and its values' (the BIOS's walk of the table, 0xC1A502-0xC1A53C). The rows, their editing and their text are the
 * BIOS menu's (sp-s2.sp1 0xC1A3A4-0xC1A6A0, "SETTING UP THE SOFT DIP"): a time's minutes 00-29 and seconds 00-59
 * (BCD, each wrapping; seconds 00 skipped while the minutes are 00, 0xC1A45A-0xC1A46E), shown "MMmin SSsec"; the
 * first count 1-99 (0 skipped, 0xC1A486), shown in two digits with a leading space; the second 0-100 (0xC1A4AA),
 * shown WITHOUT, "N times" ("1 time") or INFINITE (0xC1A56E-0xC1A62A); an option's value wraps over its count.
 * Eight rows a page, as the BIOS menu in MAME 0.264 shows (Neo Turf Masters' table has its own row "next page",
 * an option of one value, as row 8). The values go where the BIOS keeps slot 1's soft DIP in the backup RAM: the
 * times at 0xD00220 and 0xD00222, the counts at 0xD00224 and 0xD00225, option k at 0xD00226 + k (the BIOS writes
 * the 16 bytes from 0x10FD84 there when its menu is left, 0xC1A740), the six 0xFF of the times and counts at 0xD00220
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
#define NROW (6 + NOPT + KOF_NPORT_MAX)   /* (at most: two times, two counts, the options, the port's) */
#define PAGE 8                            /* rows a page (the BIOS menu's) */
/* The port's own options, not the cartridge's (Pulstar: docs/CONTROLES.md, "Barra de energía"): rows after the soft DIP,
 * always changeable (they are not on the backup RAM), kept in the FlashRAM's port page (kof_save_port_read / write:
 * "KPRT", a version byte, then the values; any other page, a first power-on, gives the defaults, 0). */
/* their texts come with the game's own code (kof_main.c, built for each game: Pulstar's "ENERGY BAR"), so a game
 * without such rows carries none of them; kof_port_n rows are shown */
extern const char *const kof_port_title[] __attribute__((weak));
extern const char *const kof_port_vals[][2] __attribute__((weak));
uint8_t kof_port_opt[KOF_NPORT_MAX];
int kof_port_n;   /* (set by kof_main.c before the screen: this file is built once for every game) */
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static void text(surface_t *d, int x, int y, const uint8_t *s, int n, uint32_t colour) {
    char b[17]; memcpy(b, s, (size_t)n); b[n] = 0;
    for (int i = 0; i < n; i++) {
        if ((uint8_t)b[i] == 0x13) b[i] = 'v';   /* (the BIOS font's down arrow: the value of Neo Turf Masters' "next page") */
        else if ((uint8_t)b[i] < 0x20 || (uint8_t)b[i] > 0x7e) b[i] = ' ';
    }
    graphics_set_color(colour, 0); graphics_draw_text(d, x, y, b);
}

static uint8_t chosen[6 + NOPT] __attribute__((section(".sbss.chosen"))); static int nchosen;   /* the bytes from 0x220 to start with; 0: no change made */
static bool fresh;                                /* they go on rom:/sram0.bin, not on a RAM the FlashRAM held */

static bool base_ram(uint8_t *sram) {
    int f = dfs_open("sram0.bin"); if (f < 0) return false;
    bool ok = dfs_read(sram, 1, 65536, f) == 65536;
    dfs_close(f); return ok;
}

bool kof_options_apply(uint8_t *sram) {
    if (!nchosen || (fresh && !base_ram(sram))) return false;
    memcpy(sram + 0x220, chosen, (size_t)nchosen);
    return true;
}

/* a BCD byte plus 1 or 0x99 (minus 1), as the 68000's abcd (sub.b d2,d2 clears X first) */
static uint8_t bcd_add(uint8_t a, uint8_t b) {
    unsigned lo = (a & 15) + (b & 15), hi = (a >> 4) + (b >> 4);
    if (lo > 9) lo += 6;
    hi += lo >> 4; lo &= 15;
    if (hi > 9) hi += 6;
    return (uint8_t)(hi << 4 | lo);
}
/* the BIOS's steps (sp-s2.sp1): v the six bytes of 0x220-0x225, d +1 (A) or -1 (B) */
static void time_step(uint8_t *v, int i, int field, int d) {   /* 0xC1A42C-0xC1A470 */
    uint8_t s = d > 0 ? 1 : 0x99;
    if (!field) { uint8_t m = v[2 * i]; do m = bcd_add(m, s); while (m >= 0x30); v[2 * i] = m; return; }
    uint8_t c = v[2 * i + 1];
    for (;;) { c = bcd_add(c, s); if (!c && !v[2 * i]) continue; if (c >= 0x60) continue; break; }
    v[2 * i + 1] = c;
}
static void count_step(uint8_t *v, int i, int d) {             /* 0xC1A47C-0xC1A4B6 */
    uint8_t c = v[4 + i];
    if (!i) { do c = (uint8_t)(c + d); while (!c || c >= 100); }
    else { do c = (uint8_t)(c + d); while (c >= 101); }
    v[4 + i] = c;
}
static void row_value(char *o, const uint8_t *v, int kind, int i) {   /* 0xC1A56E-0xC1A6A0 */
    if (kind == 0) snprintf(o, 16, "%02xmin %02xsec", v[2 * i], v[2 * i + 1]);
    else if (i == 0) snprintf(o, 16, "%2u", v[4] % 100u);
    else if (!v[5]) snprintf(o, 16, "WITHOUT");
    else if (v[5] == 100) snprintf(o, 16, "INFINITE");
    else snprintf(o, 16, "%2u time%s", v[5], v[5] == 1 ? "" : "s");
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
    /* the times and counts there are: rows before the options (kind 0 a time, 1 a count; index i), their titles first */
    int tkind[4], tidx[4], ntc = 0; const uint8_t *ttitle[4];
    uint8_t tv[6];   /* the bytes of 0x220-0x225 */
    for (int i = 0; i < 2; i++) if (tab[0x10 + 2 * i] != 0xff || tab[0x11 + 2 * i] != 0xff) { tkind[ntc] = 0; tidx[ntc] = i; ttitle[ntc++] = s; s += 12; }
    for (int i = 0; i < 2; i++) if (tab[0x14 + i] != 0xff) { tkind[ntc] = 1; tidx[ntc] = i; ttitle[ntc++] = s; s += 12; }
    for (int i = 0; i < 6; i++) tv[i] = ok ? sram[0x220 + i] : tab[0x10 + i];
    for (int r = 0; r < ntc; r++) {   /* (a RAM out of the BIOS's ranges: the table's value) */
        int i = tidx[r];
        if (tkind[r] == 0 ? tv[2 * i] >= 0x30 || (tv[2 * i] & 15) > 9 || tv[2 * i + 1] >= 0x60 || (tv[2 * i + 1] & 15) > 9
                          : i == 0 ? !tv[4] || tv[4] >= 100 : tv[5] > 100) {
            tv[tkind[r] == 0 ? 2 * i : 4 + i] = tab[tkind[r] == 0 ? 0x10 + 2 * i : 0x14 + i];
            if (tkind[r] == 0) tv[2 * i + 1] = tab[0x11 + 2 * i];
        }
    }
    int field = 0;   /* a time row's field: 0 the minutes, 1 the seconds (the BIOS's bit 0 of 0x10FA01) */
    for (int k = 0; k < NOPT && tab[0x16 + k]; k++) {
        count[k] = tab[0x16 + k] & 15; title[k] = s; vals[k] = s + 12; s += 12 * (1 + count[k]);
        cur[k] = ok ? sram[0x226 + k] : tab[0x16 + k] >> 4;
        if (cur[k] >= count[k]) cur[k] = tab[0x16 + k] >> 4;
        nopt = k + 1;
    }
    debugf("KOF OPTIONS table=%06lx times+counts=%d options=%d ram=%s\n", (unsigned long)t, ntc, nopt, ok ? "flash" : "blank");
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
    int nsoft = ntc + nopt, nrow = nsoft + kof_port_n;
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
        if (sel >= nsoft) {   /* a port option: two values */
            if (p.d_right || p.d_left || p.a || p.b || sx) { kof_port_opt[sel - nsoft] ^= 1; port_changed = true; }
        } else if (sel < ntc && tkind[sel] == 0) {   /* a time: left / right the field, A + 1, B - 1 (as the BIOS) */
            if (p.d_right || p.d_left || sx) field ^= 1;
            else if (can && (p.a || p.b)) { time_step(tv, tidx[sel], field, p.a ? 1 : -1); changed = true; }
        } else if (sel < ntc) {   /* a count: right or A + 1, left or B - 1 */
            if (can && (p.d_right || p.d_left || p.a || p.b || sx)) { count_step(tv, tidx[sel], (p.d_left || p.b || sx < 0) ? -1 : 1); changed = true; }
        } else if (can && (p.d_right || p.d_left || p.a || p.b || sx)) {
            int k = sel - ntc, d = (p.d_left || p.b || sx < 0) ? count[k] - 1 : 1;
            cur[k] = (cur[k] + d) % count[k]; changed = true;
        }
        if (sel >= ntc || tkind[sel] != 0) field = 0;
        surface_t *d = display_get();
        graphics_fill_screen(d, 0);
        text(d, 96, 16, tab, 16, white);   /* (the name's 16 characters, centred on the 320 pixels) */
        int page = sel / PAGE, npage = (nrow + PAGE - 1) / PAGE;
        for (int r = page * PAGE; r < nrow && r < page * PAGE + PAGE; r++) {
            int y = 44 + (r - page * PAGE) * 16; bool soft = r < nsoft;
            uint32_t c = r == sel ? yellow : (can || !soft) ? white : grey;
            graphics_set_color(c, 0);
            if (r == sel) graphics_draw_text(d, 12, y, ">");
            if (r < ntc) {
                char b[16]; row_value(b, tv, tkind[r], tidx[r]);
                text(d, 24, y, ttitle[r], 12, c);
                graphics_set_color(c, 0); graphics_draw_text(d, 176, y, b);
                if (r == sel && tkind[r] == 0) graphics_draw_text(d, 176 + field * 48, y + 9, "--");   /* (the field) */
            } else if (soft) {
                int k = r - ntc;
                text(d, 24, y, title[k], 12, c);
                text(d, 176, y, vals[k] + 12 * cur[k], 12, c);
            } else {
                int k = r - nsoft;
                graphics_draw_text(d, 24, y, kof_port_title[k]);
                graphics_draw_text(d, 176, y, kof_port_vals[k][kof_port_opt[k]]);
            }
        }
        graphics_set_color(grey, 0);
        if (npage > 1) { char b[32]; snprintf(b, sizeof b, "PAGE %d/%d", page % 10 + 1, npage % 10); graphics_draw_text(d, 232, 200, b); }
        graphics_draw_text(d, 24, 216, sel < ntc && tkind[sel] == 0 ? "L/R: MIN/SEC  A/B: +/-  START: PLAY" : "D-PAD: CHANGE   START: PLAY");
        display_show(d);
    }
    if (can && changed) {
        for (int i = 0; i < 6; i++) sram[0x220 + i] = tv[i];
        for (int k = 0; k < nopt; k++) sram[0x226 + k] = (uint8_t)cur[k];
        memcpy(chosen, sram + 0x220, (size_t)(6 + nopt));
        nchosen = 6 + nopt;
        for (unsigned s = 0; s < (fresh ? 4u : 1u); s++) kof_save_write_sector(sram + s * 16384, s);
        char hex[3 * (6 + NOPT) + 1] = "";
        for (int k = 0; k < 6 + nopt; k++) snprintf(hex + 3 * k, 4, " %02x", sram[0x220 + k]);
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
