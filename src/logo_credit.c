#include <libdragon.h>

/* The port's credit on the native boot logo (src/neogeo_logo.c), not in any screen of the game: "Port by ArkRetro",
 * small and centred at the bottom of every logo frame, in mid grey (readable on the black and on the white of the
 * logo). Each glyph of libdragon's built-in 8x8 font is drawn into an 8x8 surface on the stack, and its lit runs go
 * to the RDP as fill rectangles: no texture, no heap and no static data. Its own file, called where kof_neogeo_logo
 * called rdpq_detach_show and free_mesh, so that neogeo_logo.o keeps its sections and their sizes in the I-cache
 * layout (build/native/hot_layout.ld). */
void free_mesh(void);

/* The RSP's lost wakeup, woken at the next vertical blank. rspq_flush writes SP_STATUS twice, about ten CPU cycles
 * apart (SIG_MORE set, the halt cleared: libdragon rspq_flush_internal). If the RSP read SP_STATUS in its idle check
 * (rsp_queue.inc _start, in IMEM 0x000-0x014: mfc0 SP_STATUS, andi SIG_MORE, bnez, break) before both writes and
 * halts after them, it sleeps at that break with SIG_MORE set and the commands unrun until some later flush. libdragon's
 * waits flush once before they wait (rspq_syncpoint_wait, rspq_wait): a wakeup lost earlier is woken there, one lost
 * in that very flush is not; display_get does not flush at all, and the buffer it waits for is freed only by those
 * commands (rdpq_detach_show's SYNC_FULL calls display_show). In ares the logo's display_get timed out so (a12c344 with
 * P1_HASH: SP_STATUS 0x7003, halted, broke, SIG_MORE; RSP PC 0x018). At each vertical blank, the state that only a lost
 * wakeup leaves (halted and broke just after the idle break, SIG_MORE set, no DMA) gets the flush's own write; nothing
 * else is touched. SIG_MORE is SP_STATUS_SIG7 (libdragon rspq_constants.h). kof_rsp_kicks: the times, since power-on */
uint32_t kof_rsp_kicks;
static void rsp_watch_vi(void) {
    uint32_t st = *SP_STATUS;
    if ((st & (SP_STATUS_HALTED | SP_STATUS_BROKE | SP_STATUS_SIG7 | SP_STATUS_DMA_BUSY | SP_STATUS_IO_BUSY)) == (SP_STATUS_HALTED | SP_STATUS_BROKE | SP_STATUS_SIG7)
        && (*SP_PC & 0xfff) == 0x018 && SP_IMEM[5] == 0x0000000Du) {
        kof_rsp_kicks++;
        *SP_STATUS = SP_WSTATUS_SET_SIG7 | SP_WSTATUS_CLEAR_HALT | SP_WSTATUS_CLEAR_BROKE;
    }
}
/* from the logo's first frame on (and kof_main after it, if the logo is skipped); once */
void kof_rsp_watch_init(void) {
#ifndef KOF_NO_KICK   /* (make KOF_NO_KICK=1, test: without it) */
    static bool on;
    if (!on) { on = true; register_VI_handler(rsp_watch_vi); }
#endif
}
void kof_logo_detach_show(void) {
    kof_rsp_watch_init();
    static const char text[] = "Port by ArkRetro";
    const int n = sizeof text - 1, x0 = (320 - n * 8) / 2, y0 = 240 - 20;
    /* (graphics_draw_character writes pixels of the display's depth, whatever the surface's format) */
    const bool d16 = display_get_bitdepth() == 2;
    uint32_t px[8 * 8] __attribute__((aligned(8)));
    surface_t g = surface_make_linear(px, d16 ? FMT_RGBA16 : FMT_RGBA32, 8, 8);
    #define LIT(i) (d16 ? ((uint16_t *)px)[i] != 0 : px[i] != 0)
    graphics_set_color(graphics_make_color(0xff, 0xff, 0xff, 0xff), graphics_make_color(0, 0, 0, 0));
    rdpq_set_mode_standard();
    rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
    rdpq_set_prim_color(RGBA32(0xb0, 0xb0, 0xb0, 0xff));
    for (int c = 0; c < n; c++) {
        if (text[c] == ' ') continue;
        for (int i = 0; i < 64; i++) px[i] = 0;
        graphics_draw_character(&g, 0, 0, text[c]);
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8;) {
                if (!LIT(y * 8 + x)) { x++; continue; }
                int e = x; while (e < 8 && LIT(y * 8 + e)) e++;
                rdpq_fill_rectangle(x0 + c * 8 + x, y0 + y, x0 + c * 8 + e, y0 + y + 1);
                x = e;
            }
    }
    rdpq_detach_show();
}
void kof_logo_free_mesh(void) { free_mesh(); }
