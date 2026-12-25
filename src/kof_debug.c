/* DEBUG overlay (src/kof_debug.h, docs/SPEC.md section 14). The game
 * variables and their meaning are those of docs/SYMBOLS.md ("Variables de
 * partida y de luchador"); nothing here feeds back into the emulation. */
#include "kof_debug.h"
#include "diag/diag.h"
#include <stdio.h>
#include <string.h>

enum { NLINES = 9, NBOX = 64, NSND = 8, NFPS = 32 };
static bool on, boxes_on = true, prev_lr, prev_lc;
static char line_buf[NLINES][48];
static const char *line_ptr[NLINES];
static int nlines;
static kof_debug_box_t box[NBOX];
static int nbox;
static uint8_t snd[NSND];
static unsigned nsnd;
static uint32_t fps_us[NFPS];
enum { NPERF = 9 };
static char perf_buf[NPERF][64];
static int nperf;
static unsigned nfps;

void kof_debug_init(void) {
    on = false; boxes_on = true; prev_lr = prev_lc = false;
    nlines = nbox = 0; nsnd = nfps = 0;
    for (int i = 0; i < NLINES; i++) line_ptr[i] = line_buf[i];
}

bool kof_debug_pad_bits(bool l, bool r, bool c_up) {
    bool lr = l && r, lc = l && c_up && !r;
    if (lr && !prev_lr) on = !on;
    if (lc && !prev_lc) boxes_on = !boxes_on;
    prev_lr = lr; prev_lc = lc;
    return on;
}
bool kof_debug_on(void) { return on; }
#ifndef KOF_PANEL_GIT
#define KOF_PANEL_GIT "?"
#endif
const char *kof_debug_git(void) { return KOF_PANEL_GIT; }
void kof_debug_perf(const char *const *lines, int n) {
    nperf = n < NPERF ? n : NPERF;
    for (int i = 0; i < nperf; i++) snprintf(perf_buf[i], sizeof perf_buf[i], "%s", lines[i]);
}

void kof_debug_sound_cmd(uint8_t cmd) { snd[nsnd++ % NSND] = cmd; }

/* the 68000's work RAM, big endian, address 0x100000-0x10ffff */
static const uint8_t *R;
static unsigned u8(uint32_t a) { return R[a & 0xffff]; }
static unsigned u16(uint32_t a) { return (unsigned)R[a & 0xffff] << 8 | R[(a + 1) & 0xffff]; }
static int s16(uint32_t a) { return (int16_t)u16(a); }
static uint32_t u32(uint32_t a) { return (uint32_t)u16(a) << 16 | u16(a + 2); }

/* the collision boxes of object o (docs/SYMBOLS.md): 4 of 5 bytes at +0x90
 * (type, x offset, y offset, half width, half height; box i when bit i of
 * +0x7c is set and its type is not 0), the push box at +0xa4, in the world
 * coordinates of the overlap test 0x004366: x = +0x18 + x offset (negated
 * when bit 0 of +0x31 is set), y = +0x1c - +0x20 + y offset. */
static void obj_boxes(uint32_t o, int player, int camx, int camy, bool fighter) {
    int x = s16(o + 0x18), y = s16(o + 0x1c) - s16(o + 0x20);
    bool flip = u8(o + 0x31) & 1;
    unsigned act = u8(o + 0x7c);
    for (int i = 0; i < 5 && nbox < NBOX; i++) {
        uint32_t b = i < 4 ? o + 0x90 + 5 * i : o + 0xa4;
        if (i < 4 && (!((act >> i) & 1) || !u8(b))) continue;
        if (i == 4 && !fighter) continue;
        int dx = (int8_t)u8(b + 1), dy = (int8_t)u8(b + 2), hw = u8(b + 3), hh = u8(b + 4);
        if (i == 4 && !hw && !hh) continue;
        if (flip) dx = -dx;
        box[nbox++] = (kof_debug_box_t){(int16_t)(x + dx - hw - camx), (int16_t)(y + dy - hh - camy),
                                        (int16_t)(2 * hw), (int16_t)(2 * hh), (uint8_t)player, (uint8_t)i, (uint8_t)u8(b)};
    }
}

void kof_debug_frame(const kof_debug_stats_t *st, const uint8_t *ram) {
    diag_frame(st->frame_no, st->frame_us, st->cpu_us, st->video_us, st->audio_us);   /* KOF_DIAG only */
    fps_us[nfps++ % NFPS] = st->frame_us;
    if (!on) return;
#ifdef GAME_PULSTAR
    /* (Pulstar: only the speed panel, kof_debug_perf; the lines and boxes below read KOF98's variables) */
    (void)ram; nlines = 0; nbox = 0; return;
#endif
    R = ram;
    unsigned n = nfps < NFPS ? nfps : NFPS; uint64_t sum = 0;
    for (unsigned i = 0; i < n; i++) sum += fps_us[i];
    unsigned fps10 = sum ? (unsigned)(10000000ull * n / sum) : 0;
    int k = 0;
    snprintf(line_buf[k++], 48, "F%-7lu FPS %2u.%u %5luus", (unsigned long)st->frame_no, fps10 / 10, fps10 % 10, (unsigned long)st->frame_us);
    snprintf(line_buf[k++], 48, "68K %5lu VID %5lu RSP %5lu", (unsigned long)st->cpu_us, (unsigned long)st->video_us, (unsigned long)st->rsp_rdp_us);
    snprintf(line_buf[k++], 48, "AUD %5lu RAM %5luK", (unsigned long)st->audio_us, (unsigned long)(st->ram_free >> 10));
    snprintf(line_buf[k++], 48, "MISS %4lu HIT %5lu PAL %4lu", (unsigned long)st->spr_misses, (unsigned long)st->spr_hits, (unsigned long)st->palette_writes);
    snprintf(line_buf[k++], 48, "SPR %4lu TILES %5lu T %02X", (unsigned long)st->sprites, (unsigned long)st->tiles, u8(0x10a83a));
    for (int p = 0; p < 2; p++) {
        uint32_t o = 0x108100 + 0x200 * p;
        snprintf(line_buf[k++], 48, "P%d %02X %06lX A%03X HP%3d PW%3u/%u HS%02X", p + 1, u16(o + 0x70) & 0xff,
                 (unsigned long)(u32(o) & 0xffffff), u16(o + 0x72) & 0xfff, s16(o + 0x138), u8(o + 0xe8), u8(o + 0x1e3), u8(o + 0x124));
    }
    {
        int m = nsnd < NSND ? (int)nsnd : NSND, w = snprintf(line_buf[k], 48, "SND");
        for (int i = m; i > 0 && w < 44; i--) w += snprintf(line_buf[k] + w, (size_t)(48 - w), " %02X", snd[(nsnd - i) % NSND]);
        k++;
    }
    nlines = k;
    nbox = 0;
    if (!boxes_on) return;
    /* camera: P1's world position less its screen position (+0x24, +0x26) */
    int camx = s16(0x108118) - s16(0x108124);
    int camy = s16(0x10811c) - s16(0x108120) - s16(0x108126);
    for (int p = 0; p < 2; p++) obj_boxes(0x108100 + 0x200 * p, p, camx, camy, true);
    /* projectiles: objects of the list of 0x0033d0 that a fighter spawned (+0x84) */
    for (uint32_t o = 0x100300; o < 0x108000; o += 0x200) {
        uint32_t par = u32(o + 0x84);
        if ((par == 0x108100 || par == 0x108300) && u32(o)) obj_boxes(o, 2 + (par == 0x108300), camx, camy, false);
    }
}

int kof_debug_lines(const char *const **lines) { *lines = line_ptr; return on ? nlines : 0; }
int kof_debug_boxes(const kof_debug_box_t **boxes) { *boxes = box; return on ? nbox : 0; }

static void hline(uint32_t *fb, int w, int h, int stride, int x0, int x1, int y, uint32_t c) {
    if (y < 0 || y >= h) return;
    if (x0 < 0) x0 = 0;
    if (x1 >= w) x1 = w - 1;
    for (int x = x0; x <= x1; x++) fb[y * stride + x] = c;
}
static void vline(uint32_t *fb, int w, int h, int stride, int x, int y0, int y1, uint32_t c) {
    if (x < 0 || x >= w) return;
    if (y0 < 0) y0 = 0;
    if (y1 >= h) y1 = h - 1;
    for (int y = y0; y <= y1; y++) fb[y * stride + x] = c;
}

void kof_debug_draw_rgba32(uint32_t *fb, int w, int h, int stride, int y0,
                           void (*text)(void *ctx, int x, int y, const char *s), void *ctx) {
    if (!on) return;
    /* RGBA8888: slot 0 red, slots 1-3 blue, push box green, projectiles yellow */
    static const uint32_t col[3] = {0xff0000ffu, 0x4080ffffu, 0x00ff00ffu};
    for (int i = 0; i < nbox; i++) {
        const kof_debug_box_t *b = &box[i];
        uint32_t c = b->player >= 2 ? 0xffff00ffu : col[b->slot == 0 ? 0 : b->slot == 4 ? 2 : 1];
        int x0 = b->x, x1 = b->x + b->w, ya = b->y + y0, yb = b->y + b->h + y0;
        hline(fb, w, h, stride, x0, x1, ya, c); hline(fb, w, h, stride, x0, x1, yb, c);
        vline(fb, w, h, stride, x0, ya, yb, c); vline(fb, w, h, stride, x1, ya, yb, c);
    }
    for (int i = 0; i < nlines; i++) text(ctx, 8, y0 + 4 + 9 * i, line_buf[i]);
    /* the times: at the bottom, white on black (to read in a photo of the screen) */
    if (nperf) {
        int top = h - 8 - 10 * nperf - 4, wide = 0;
        for (int i = 0; i < nperf; i++) { int l = (int)strlen(perf_buf[i]); if (l > wide) wide = l; }
        int x1 = 8 + 8 * wide + 4 < w - 4 ? 8 + 8 * wide + 4 : w - 4;   /* (only as wide as the text: fewer framebuffer writes) */
        for (int y = top; y < h - 8 && y < h; y++) if (y >= 0) for (int x = 4; x < x1; x++) fb[y * stride + x] = 0x000000ffu;
        for (int i = 0; i < nperf; i++) text(ctx, 8, top + 3 + 10 * i, perf_buf[i]);
    }
}

#ifdef N64
static void n64_text(void *ctx, int x, int y, const char *s) { graphics_draw_text((surface_t *)ctx, x, y, s); }
void kof_debug_draw(surface_t *fb) {
    diag_show(fb);   /* KOF_DIAG only: counts the picture shown, draws its panel */
    if (!on) return;
    graphics_set_color(0xffffffffu, 0);
    kof_debug_draw_rgba32((uint32_t *)fb->buffer, fb->width, fb->height, fb->stride / 4, 8, n64_text, fb);
}
#endif
