/* src/diag/bootstage.c: the boot stage on the screen, for consoles where the cartridge hangs (make KOF_BOOTSTAGE=1;
 * docs/DIAG_N64.md "Etapas de arranque"). The VI interrupt, at each field, paints the framebuffer the VI shows
 * (VI_ORIGIN, its depth from VI_CTRL, its width from VI_WIDTH), with uncached writes:
 *   - before the 68000 starts (stage < 0x10): the whole screen in the stage's colour (bootstage_colour);
 *   - from then on: a band of 12 lines at the top in the stage's colour;
 *   - always, at the top left, seven hex digits white on black: the stage (2), the low 16 bits of the emulated Neo
 *     Geo frame (4) and the TV type (libdragon's get_tv_type: 0 PAL, 1 NTSC, 2 MPAL).
 * bootstage_halt (make KOF_HALT_AT=stage, the incremental battery): the program stops there for good; the screen
 * then blinks every half second between the stage's colour and black (a stop on purpose, not a hang). Nothing else
 * needs to run for any of this: a hang with interrupts on leaves the stage, the colour and the frame fixed. */
#include "bootstage.h"
#include <libdragon.h>

static volatile uint32_t bs_stage, bs_frame, bs_halt, bs_fields;
static const uint16_t font[16] = {   /* 3x5, row-major, bit 14 = top left */
    0x7B6F, 0x2C97, 0x73E7, 0x72CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF, 0x7BED, 0x6BAE, 0x7927, 0x6B6E, 0x79E7, 0x79E4};
/* the stage's colour, 0xRRGGBB (docs/DIAG_N64.md has the table) */
uint32_t bootstage_colour(uint32_t s) {
    switch (s) {
    case 0x01: return 0xff0000;   /* red */
    case 0x02: return 0xff8000;   /* orange */
    case 0x03: return 0xffff00;   /* yellow */
    case 0x04: return 0x00ff00;   /* green */
    case 0x05: return 0x00ffff;   /* cyan */
    case 0x06: return 0x0000ff;   /* blue */
    case 0x07: return 0x8000ff;   /* purple */
    case 0x08: return 0xff00ff;   /* magenta */
    case 0x09: return 0xff80c0;   /* pink */
    case 0x0A: return 0x804000;   /* brown */
    case 0x0B: return 0x808080;   /* grey */
    case 0x0C: return 0x808000;   /* olive */
    case 0x0D: return 0x008080;   /* teal */
    case 0x10: return 0x000080;   /* navy */
    case 0x11: return 0xffffff;   /* white */
    case 0x20: return 0x800000;   /* dark red */
    case 0x21: return 0x008000;   /* dark green */
    default: return (s & 0xf0) == 0x40 ? 0xffc000 : 0x404040;   /* the diagnostic's 4N: amber; any other: dark grey */
    }
}
static inline void put(uint32_t org, uint32_t w, uint32_t type, uint32_t x, uint32_t y, uint32_t rgb) {
    if (type == 3) *(volatile uint32_t *)(0xA0000000u | (org + (y * w + x) * 4)) = rgb << 8 | 0xff;
    else *(volatile uint16_t *)(0xA0000000u | (org + (y * w + x) * 2)) =
        (uint16_t)((rgb >> 19 & 31) << 11 | (rgb >> 11 & 31) << 6 | (rgb >> 3 & 31) << 1 | 1);
}
#define S 4
static void draw(void) {
    uint32_t org = *(volatile uint32_t *)0xA4400004 & 0xffffff, ctrl = *(volatile uint32_t *)0xA4400000;
    uint32_t w = *(volatile uint32_t *)0xA4400008 & 0xfff, type = ctrl & 3;
    if (!org || w < 64 || w > 640 || type < 2) return;
    uint32_t h = w <= 320 ? 240 : 480, st = bs_stage, c = bootstage_colour(st);
    if (bs_halt) { st = bs_halt; c = (bs_fields / 30) & 1 ? 0 : bootstage_colour(st); }
    uint32_t rows = bs_halt || st < 0x10 ? h : 12;
    if (type == 3) {
        uint32_t v = c << 8 | 0xff; volatile uint32_t *p = (volatile uint32_t *)(0xA0000000u | org);
        for (uint32_t i = 0, n = rows * w; i < n; i++) p[i] = v;
    } else {
        uint16_t v = (uint16_t)((c >> 19 & 31) << 11 | (c >> 11 & 31) << 6 | (c >> 3 & 31) << 1 | 1);
        volatile uint16_t *p = (volatile uint16_t *)(0xA0000000u | org);
        for (uint32_t i = 0, n = rows * w; i < n; i++) p[i] = v;
    }
    uint32_t f = bs_frame, tv = (uint32_t)get_tv_type() & 15;
    uint32_t dig[7] = {st >> 4 & 15, st & 15, f >> 12 & 15, f >> 8 & 15, f >> 4 & 15, f & 15, tv};
    for (int d = 0; d < 7; d++) {
        uint16_t g = font[dig[d]];
        for (int y = -1; y < 6; y++) for (int x = -1; x < 4; x++) {
            int on = y >= 0 && y < 5 && x >= 0 && x < 3 && (g >> (14 - (y * 3 + x)) & 1);
            for (int sy = 0; sy < S; sy++) for (int sx = 0; sx < S; sx++)
                put(org, w, type, 8 + (uint32_t)(d * 4 * S + x * S + sx + S) + (d == 6 ? 2 * S : 0),
                    16 + (uint32_t)(y * S + sy + S), on ? 0xffffff : 0);
        }
    }
}
static void vi_cb(void) { bs_fields++; draw(); }
void bootstage_init(void) { register_VI_handler(vi_cb); }
void bootstage_set(uint32_t s) { bs_stage = s; }
void bootstage_frame(uint32_t f) { bs_frame = f; }
void bootstage_halt(uint32_t s) {
    bs_stage = s;
    if (!(*(volatile uint32_t *)0xA4400004 & 0xffffff) || (*(volatile uint32_t *)0xA4400000 & 3) < 2) {   /* no display yet (the first stages): libdragon's, one buffer
                                                             * shown, for the VI to have an origin */
        display_init(RESOLUTION_320x240, DEPTH_32_BPP, 2, GAMMA_NONE, FILTERS_DISABLED);
        display_show(display_get());
    }
#ifdef KOF_HALT_RDP
    {   /* the RSP and the RDP (after rdpq_init): one fill of the next buffer through them, waited for */
        surface_t *d = display_get();
        rdpq_attach(d, NULL); rdpq_set_mode_fill(RGBA32(0, 255, 255, 255)); rdpq_fill_rectangle(0, 0, d->width, d->height);
        rdpq_detach_show(); rspq_wait();
    }
#endif
    bs_halt = s;
    for (;;) {}
}
