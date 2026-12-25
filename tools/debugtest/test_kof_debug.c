/* Host test of src/kof_debug.c (docs/TEST_RESULTS.md): the overlay of a
 * capture's work-RAM dumps (tools/mame/capture_chain.lua eNNNN_ram.bin).
 * Checks that the pad combination toggles it, that it leaves the RAM as it
 * was, that drawing only touches the box outlines and the text calls, and
 * prints the lines and boxes of each dump.
 *   cc -O1 -I src -o build/test_kof_debug tools/debugtest/test_kof_debug.c src/kof_debug.c
 *   build/test_kof_debug build/cap/chain_kyo_iori/e3000_ram.bin ...        */
#include "kof_debug.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int ntext;
static void text(void *ctx, int x, int y, const char *s) { (void)ctx; (void)x; (void)y; (void)s; ntext++; }
int main(int argc, char **argv) {
    static uint8_t ram[0x10000], copy[0x10000];
    static uint32_t fb[320 * 240], fb0[320 * 240];
    int fail = 0;
    kof_debug_init();
    if (kof_debug_pad_bits(false, false, false)) { puts("FAIL: on at start"); fail++; }
    if (!kof_debug_pad_bits(true, true, false)) { puts("FAIL: L+R does not switch it on"); fail++; }
    if (!kof_debug_pad_bits(true, true, false)) { puts("FAIL: holding L+R switches it off"); fail++; }
    kof_debug_sound_cmd(0x21); kof_debug_sound_cmd(0x7f);
    for (int a = 1; a < argc; a++) {
        FILE *f = fopen(argv[a], "rb");
        if (!f || fread(ram, 1, sizeof ram, f) != sizeof ram) { printf("cannot read %s\n", argv[a]); return 2; }
        fclose(f);
        memcpy(copy, ram, sizeof ram);
        for (int i = 0; i < 320 * 240; i++) fb[i] = fb0[i] = 0x01020300u + (uint32_t)i;
        kof_debug_stats_t st = {.frame_no = (uint64_t)a, .frame_us = 16683, .cpu_us = 9000, .ram_free = 1 << 20};
        kof_debug_frame(&st, ram);
        ntext = 0;
        kof_debug_draw_rgba32(fb, 320, 240, 320, 8, text, NULL);
        const char *const *l; int nl = kof_debug_lines(&l);
        const kof_debug_box_t *b; int nb = kof_debug_boxes(&b);
        if (memcmp(ram, copy, sizeof ram)) { puts("FAIL: RAM changed"); fail++; }
        if (ntext != nl) { puts("FAIL: text calls"); fail++; }
        /* every changed pixel lies on a box outline */
        long changed = 0, stray = 0;
        for (int y = 0; y < 240; y++) for (int x = 0; x < 320; x++) {
            if (fb[y * 320 + x] == fb0[y * 320 + x]) continue;
            changed++;
            int ok = 0;
            for (int i = 0; i < nb && !ok; i++) {
                int x0 = b[i].x, x1 = b[i].x + b[i].w, y0 = b[i].y + 8, y1 = b[i].y + b[i].h + 8;
                ok = ((x == x0 || x == x1) && y >= y0 && y <= y1) || ((y == y0 || y == y1) && x >= x0 && x <= x1);
            }
            if (!ok) stray++;
        }
        if (stray) { printf("FAIL: %ld pixels off the boxes\n", stray); fail++; }
        printf("%s: %d lines, %d boxes, %ld pixels drawn\n", argv[a], nl, nb, changed);
        for (int i = 0; i < nl; i++) printf("  | %s\n", l[i]);
        for (int i = 0; i < nb; i++) printf("  box %s slot %d type %02x at %d,%d %dx%d\n",
            b[i].player < 2 ? (b[i].player ? "P2" : "P1") : (b[i].player == 3 ? "P2 projectile" : "P1 projectile"),
            b[i].slot, b[i].type, b[i].x, b[i].y, b[i].w, b[i].h);
    }
    kof_debug_pad_bits(false, false, false);
    if (kof_debug_pad_bits(true, true, false)) { puts("FAIL: L+R again does not switch it off"); fail++; }
    for (int i = 0; i < 320 * 240; i++) fb[i] = fb0[i];
    kof_debug_draw_rgba32(fb, 320, 240, 320, 8, text, NULL);
    if (memcmp(fb, fb0, sizeof fb)) { puts("FAIL: draws while off"); fail++; }
    puts(fail ? "FAIL" : "PASS");
    return fail != 0;
}
