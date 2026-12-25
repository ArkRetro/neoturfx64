#ifndef KOF_DEBUG_H
#define KOF_DEBUG_H
/* DEBUG mode (docs/SPEC.md section 14, docs/CONTROLES.md): an overlay
 * drawn by the CPU on the final framebuffer, after the frame has been checked
 * against MAME and before it is shown, so that the emulated frames (and
 * everything compared with MAME) stay as they are. It only reads: the 68000
 * work RAM (game variables of docs/SYMBOLS.md) and the counters its caller
 * hands over; it writes nothing the emulation reads.
 *
 * Toggled on pad 1 by buttons that are not wired to the Neo Geo
 * (src/kof_main.c read_pads uses the D-pad, A, B, C-left, C-down, START and
 * Z only): L+R shows or hides the overlay, L+C-up shows or hides the
 * collision boxes. The combination never reaches the 68000's input ports.
 *
 * Use (lane B, src/kof_main.c):
 *   kof_debug_init();                         once
 *   kof_debug_pad(joypad_get_buttons(JOYPAD_PORT_1));   every poll (read_pads)
 *   kof_debug_sound_cmd(byte);                every write of the 68000 to the
 *                                             sound latch (NEO.sound_latch)
 *   kof_debug_frame(&st, NEO.ram);            once per emulated frame, then,
 *   kof_debug_draw(disp);                     on the frame's display surface
 *                                             once the colour pass is done
 *                                             (after rspq_syncpoint_wait) and
 *                                             after check_picture, before
 *                                             display_show.
 */
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint64_t frame_no;          /* emulated frame (neo_hw frame_no) */
    uint32_t frame_us;          /* host time of the last frame (frame_cb) */
    uint32_t cpu_us;            /* 68000 (+ scheduler, Z80) time of the frame */
    uint32_t video_us;          /* CPU side of the video (build, colour submit) */
    uint32_t rsp_rdp_us;        /* RSP + RDP, last measured frame (0: none) */
    uint32_t audio_us;
    uint32_t ram_free;          /* bytes of heap free (sys_get_heap_stats) */
    uint32_t spr_misses, spr_hits;  /* spr_cache_stats of the frame */
    uint32_t sprites, tiles;    /* sprites and tiles drawn in the frame */
    uint32_t palette_writes;    /* palette writes in the frame's log */
} kof_debug_stats_t;

/* one collision box on screen (kof_debug_boxes, host tests) */
typedef struct { int16_t x, y, w, h; uint8_t player, slot, type; } kof_debug_box_t;

void kof_debug_init(void);
/* the build's commit (git rev-parse --short=7 HEAD, "-dirty" with changes in src, tools or the Makefile) */
const char *kof_debug_git(void);
/* pad 1 buttons, every poll; returns whether the overlay is on */
bool kof_debug_pad_bits(bool l, bool r, bool c_up);
#ifdef N64
#include <libdragon.h>
static inline bool kof_debug_pad(joypad_buttons_t b) { return kof_debug_pad_bits(b.l, b.r, b.c_up); }
void kof_debug_draw(surface_t *fb);
#endif
bool kof_debug_on(void);
/* the times block (kof_main.c, every 30 frames): up to 6 lines of up to 39 characters (longer ones run off the screen), drawn at the bottom of the
 * screen on black while the overlay is on */
void kof_debug_perf(const char *const *lines, int n);
void kof_debug_sound_cmd(uint8_t cmd);
/* ram: the 68000 work RAM, 0x100000-0x10ffff, in the 68000's byte order */
void kof_debug_frame(const kof_debug_stats_t *st, const uint8_t *ram);
/* the frame's text lines and boxes (what kof_debug_draw draws) */
int kof_debug_lines(const char *const **lines);
int kof_debug_boxes(const kof_debug_box_t **boxes);
/* draws on a 32-bit framebuffer of w x h pixels (stride in pixels); the
 * emulated picture's line 0 is at row y0 (kof_main.c: 8). text(x, y, s) draws
 * one line of 8x8 text (libdragon's font on the N64). */
void kof_debug_draw_rgba32(uint32_t *fb, int w, int h, int stride, int y0,
                           void (*text)(void *ctx, int x, int y, const char *s), void *ctx);
#endif
