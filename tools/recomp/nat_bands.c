/* nat_bands.c (nathost built with -DNAT_BANDS; tools/check_native.sh NATIVE_BANDS=1): measures the bands the
 * native renderer's beam guard would ask for (docs/ARQ_NATIVA.md 3.2, step 0). Owner: lane A.
 * Each frame's write log (nhw_frame_log, its lines from log_lines) is replayed in order over the frame's start VRAM
 * (NEO.snap_vram). MAME draws line L at the start of L+1 (neogeo_spr.cpp sprite_line_timer_callback), so a write
 * during line L has lines 16..L-1 already drawn. A VRAM write there that changes the word and that a drawn line may
 * read asks for a band at L: the rows before it built first from the state then. "May read" is an upper bound:
 *   - SCB1 word of sprite s (0x0000-0x6fff): s's vertical span (below) meets lines 16..L-1;
 *   - SCB2 / SCB4 (zoom, x) of s: s or a sprite chained to it (SCB3 bit 6) meets them;
 *   - SCB3 of s: the same, with the span before or after the write;
 *   - fix map 0x7000-0x74ff: its row r (address & 31) covers lines 8r..8r+7, any of them below L;
 *   - the rest of 0x7500-0x87ff: none (no layer reads it while drawing; 0x8600-0x87ff are the LSPC's own lists).
 * Vertical span of a sprite (neogeo_spr.cpp draw_sprites): y = 0x200 - (SCB3 >> 7), size = SCB3 & 0x3f, a chained
 * sprite takes the y and size of the one before; size 0 draws nothing; size >= 0x20 every line; else the lines
 * y..y + 16 size - 1 (mod 0x200), the unshrunk height, which holds the shrunk one. Palette writes, mode and latch
 * entries in the visible lines are counted apart (the colour pass and the existing sprite path take them by line).
 * Output on stdout at the end: frames, frames with a band, bands (distinct lines), the most in a frame, a histogram,
 * and the writes in the visible lines (changed / unchanged / changed and needing a band). */
#include <stdio.h>
#include <string.h>
#include "neo/neo_hw.h"
#include "native/nhw.h"

#define WMAX 65535
static lspc_write_t wbuf[WMAX];
static uint16_t v[0x8800];
static uint64_t frames, band_frames, bands, pal_lines, other_lines, vis_same, vis_chg, vis_band, lost_frames;
static unsigned band_max, band_max_frame, hist[8];   /* bands per frame: 0, 1, 2, 3-4, 5-8, 9-16, 17-32, more */

static void span_of(unsigned s, int *y, int *h) {
    unsigned k = s;
    while (k > 0 && (v[0x8200 + k] & 0x40)) k--;   /* the chain's head: its y and size */
    unsigned c = v[0x8200 + k], size = c & 0x3f;
    *y = (int)(0x200 - (c >> 7)) & 0x1ff;
    *h = size == 0 ? 0 : size >= 0x20 ? 0x200 : (int)size * 16;
}
static int meets(unsigned s, int L) {           /* sprite s may be drawn on a line in 16..L-1 */
    int y, h; span_of(s, &y, &h);
    if (h == 0) return 0;
    if (h >= 0x200) return 1;
    int o = (16 - y) & 0x1ff, n = L - 16;
    return o < h || o + n > 0x200;
}
static int chain_meets(unsigned s, int L) {     /* s or the sprites chained after it */
    if (meets(s, L)) return 1;
    for (unsigned k = s + 1; k < 0x200 && (v[0x8200 + k] & 0x40); k++) if (meets(k, L)) return 1;
    return 0;
}
static int needs_band(unsigned a, uint16_t d, int L) {
    if (a < 0x7000) return meets(a >> 6, L);
    if (a < 0x7500) return (int)((a & 31) * 8) < L;
    if (a >= 0x8000 && a < 0x8200) return chain_meets(a - 0x8000, L);
    if (a >= 0x8400 && a < 0x8600) return chain_meets(a - 0x8400, L);
    if (a >= 0x8200 && a < 0x8400) {
        unsigned s = a - 0x8200;
        if (chain_meets(s, L)) return 1;
        uint16_t o = v[a]; v[a] = d; int r = chain_meets(s, L); v[a] = o; return r;
    }
    return 0;
}
static void frame_cb(struct neo_hw *hw) {
    (void)hw;
    frames++;
    if (NEO.wlost) { lost_frames++; return; }
    memcpy(v, NEO.snap_vram, sizeof v);
    unsigned nb = 0; int lastb = -1000, lastp = -1000, lasto = -1000;
    for (int i = 0; i < NEO.nw; i++) {
        const lspc_write_t *w = &wbuf[i];
        int L = w->line;
        int vis = L > LSPC_FIRST_LINE && L < 240;
        if (w->kind == LSPC_W_VRAM) {
            unsigned a = w->addr;
            if (a >= 0x8800) continue;
            if (vis) {
                if (v[a] == w->data) vis_same++;
                else {
                    vis_chg++;
                    if (needs_band(a, w->data, L)) { vis_band++; if (L != lastb) { nb++; lastb = L; } }
                }
            }
            v[a] = w->data;
        } else if (vis && w->kind == LSPC_W_PALETTE) { if (L != lastp) { pal_lines++; lastp = L; } }
        else if (vis) { if (L != lasto) { other_lines++; lasto = L; } }
    }
    if (nb) band_frames++;
    bands += nb;
    if (nb > band_max) { band_max = nb; band_max_frame = (unsigned)NEO.frame_no; }
    hist[nb == 0 ? 0 : nb == 1 ? 1 : nb == 2 ? 2 : nb <= 4 ? 3 : nb <= 8 ? 4 : nb <= 16 ? 5 : nb <= 32 ? 6 : 7]++;
}
void nat_bands_setup(void) { nhw_frame_log(wbuf, WMAX); NEO.frame_end = frame_cb; }
void nat_bands_report(const char *cap) {
    printf("%s: bands: %llu frames (%llu with the log lost), %llu with a band, %llu bands (most %u, frame %u); "
           "per frame 0:%u 1:%u 2:%u 3-4:%u 5-8:%u 9-16:%u 17-32:%u more:%u; visible VRAM writes: %llu unchanged, %llu changed, "
           "%llu of them needing a band; lines with palette writes %llu, with mode or latch entries %llu\n",
           cap, (unsigned long long)frames, (unsigned long long)lost_frames, (unsigned long long)band_frames,
           (unsigned long long)bands, band_max, band_max_frame, hist[0], hist[1], hist[2], hist[3], hist[4], hist[5], hist[6],
           hist[7], (unsigned long long)vis_same, (unsigned long long)vis_chg, (unsigned long long)vis_band,
           (unsigned long long)pal_lines, (unsigned long long)other_lines);
}
