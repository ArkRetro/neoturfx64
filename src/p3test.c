/* P3 test cartridge (docs/P3_SONIDO.md 4): src/audio/p3_sound.c driven by the 68000's latch writes of a MAME 0.264
 * run (rom:/p3test/seq.bin from tools/p3_seq.py: frame and byte of every write), one arcade frame at a time at its
 * 59.1856 Hz. Every 600 frames a line "P3 TEST" with the CPU time of p3_sound_update (the mixer and its VADPCM
 * decode, mixer_poll waits for the RSP) per frame, mean and worst, the frames whose update found all the AI's buffers
 * free (the AI had nothing queued: a gap in the sound), and the commands played, dropped and ignored. */
#include <libdragon.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include "audio/p3_sound.h"

typedef struct __attribute__((packed)) { uint32_t frame; uint8_t cmd, pad[3]; } seq_t;

int main(void) {
    debug_init_isviewer(); debug_init_usblog();
    dfs_init(DFS_DEFAULT_LOCATION);
    display_init(RESOLUTION_320x240, DEPTH_16_BPP, 2, GAMMA_NONE, FILTERS_RESAMPLE);
    console_init(); console_set_render_mode(RENDER_MANUAL);
    if (!p3_sound_init()) { printf("no P3 sound files\n"); console_render(); for (;;) {} }
    FILE *f = fopen("rom:/p3test/seq.bin", "rb");
    fseek(f, 0, SEEK_END); long n = ftell(f) / sizeof(seq_t); fseek(f, 0, SEEK_SET);
    seq_t *seq = malloc(n * sizeof(seq_t)); fread(seq, sizeof(seq_t), n, f); fclose(f);
    uint32_t last = n ? seq[n - 1].frame + 600 : 600;
    debugf("P3 TEST %ld writes, to frame %lu\n", n, (unsigned long)last);
    const double tpf = TICKS_PER_SECOND / 59.185606;
    uint32_t t0 = TICKS_READ();
    long k = 0; uint64_t sum = 0, wsum = 0; uint32_t worst = 0, starved = 0, worst_at = 0, wworst = 0;
    struct mallinfo m0 = mallinfo();
    for (uint32_t fr = seq ? seq[0].frame : 0; fr <= last; fr++) {
        while ((int32_t)(TICKS_READ() - (t0 + (uint32_t)((fr - seq[0].frame) * tpf))) < 0) {}
        while (k < n && seq[k].frame == fr) p3_sound_cmd(seq[k++].cmd);
        uint32_t a = TICKS_READ();
        p3_sound_frame();
        uint32_t before = p3_sound_stats.buffers;
        p3_sound_update();
        uint32_t d = TICKS_READ() - a;
        if (p3_sound_stats.buffers - before >= 4) starved++;
        sum += d; if (d > worst) { worst = d; worst_at = fr; }
        wsum += d; if (d > wworst) wworst = d;
        if (fr % 600 == 0) {
            struct mallinfo mi = mallinfo();
            debugf("P3 TEST frame %lu update us mean %lu max %lu (600 frames) | all %lu max %lu at %lu | starved %lu | "
                   "played %lu dropped %lu ignored %lu | heap %d\n", (unsigned long)fr,
                   (unsigned long)TICKS_TO_US(wsum / 600), (unsigned long)TICKS_TO_US(wworst),
                   (unsigned long)TICKS_TO_US(sum / (fr - seq[0].frame + 1)), (unsigned long)TICKS_TO_US(worst),
                   (unsigned long)worst_at, (unsigned long)starved, (unsigned long)p3_sound_stats.played,
                   (unsigned long)p3_sound_stats.dropped, (unsigned long)p3_sound_stats.ignored, mi.uordblks - m0.uordblks);
            wsum = 0; wworst = 0;
        }
    }
    debugf("P3 TEST done\n");
    for (;;) p3_sound_update();
}
