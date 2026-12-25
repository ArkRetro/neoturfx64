/* Host check of kof98's block generation (src/kof_main.c ym_block_gen, with
 * snd_set_ym_block and the V-ROM by lines): snd_loop built with
 * -DSND_LOOP_BLOCK and this file (linked with -Wl,--wrap=ym2610_reset)
 * generates every run of samples between two YM accesses with
 * ym2610_generate_ev_block, pieces of at most 256 cut where the events near
 * their 1 KB buffer (as kof98's batches), the FM from the engine model
 * (ym2610_fmeng_sample, reset with the chip) added and clamped. Its
 * SND_LOOP_DUMP must equal the plain snd_loop's (ym2610_generate sample by
 * sample), byte for byte. */
#include <stdio.h>
#include <string.h>
#include "ym2610.h"
#include "snd_cpu.h"
static ym_fmeng_t eng; static ym_fmev_t ev;
static int32_t fm[256][2]; static uint32_t eng_n, evn, fill;
static unsigned long long pieces, samples, lines;
static inline int32_t c16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
/* the halfwords kof98's fm_pack writes for an event */
static uint32_t ev_size(const ym_fmev_t *e) { return 2 + (e->lfo_am_set ? 1 : 0) + (e->prepare ? 8 + 16 * 8 : e->steps ? 32 : 0); }
static int cb(void *ctx, uint32_t i, const ym_fmev_t *e) {
    (void)ctx;
    while (eng_n < i) { ym2610_fmeng_sample(&eng, NULL, fm[eng_n]); eng_n++; }
    ym2610_fmeng_sample(&eng, e, fm[eng_n]); eng_n++;
    evn += ev_size(e);
    return evn + 141 + 1 > 512;
}
static uint32_t gen(ym2610_t *y, uint32_t n, int32_t (*out)[3]) {
    uint32_t k = 256 - fill < n ? 256 - fill : n;
    eng_n = 0;
    uint32_t m = ym2610_generate_ev_block(y, k, out, &ev, cb, NULL);
    while (eng_n < m) { ym2610_fmeng_sample(&eng, NULL, fm[eng_n]); eng_n++; }
    for (uint32_t i = 0; i < m; i++) { out[i][0] = c16(out[i][0] + fm[i][0]); out[i][1] = c16(out[i][1] + fm[i][1]); }
    fill += m;
    if (fill == 256 || evn + 141 + 1 > 512) fill = evn = 0;
    pieces++; samples += m;
    return m;
}
static const uint8_t *(*line_src)(uint32_t);
static uint8_t (*byte_src)(uint32_t);
static const uint8_t *line(uint32_t l) {
    static uint8_t buf[256];
    lines++;
    for (int i = 0; i < 256; i++) buf[i] = byte_src((l << 8) + (uint32_t)i);
    return buf;
}
void ym_block_check_init(void) {
    ym2610_t *y = snd_ym();
    byte_src = y->read; (void)line_src;
    ym2610_set_read_line(y, line);
    ym2610_fmeng_init(&eng);
    snd_set_ym_block(gen);
}
void __real_ym2610_reset(ym2610_t *y);
void __wrap_ym2610_reset(ym2610_t *y) { __real_ym2610_reset(y); ym2610_fmeng_reset(&eng); }
__attribute__((destructor)) static void report(void) {
    fprintf(stderr, "ym_block_check: %llu samples in %llu pieces, %llu V-ROM lines read\n", samples, pieces, lines);
}
