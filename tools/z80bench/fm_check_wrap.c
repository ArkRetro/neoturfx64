/* Host check of the FM split by events inside the live sound side, as
 * lane B's KOF_FM_CHECK (src/kof_main.c) does it on the N64: linked with
 *   -Wl,--wrap=ym2610_generate,--wrap=ym2610_reset,--wrap=ym2610_write,
 *   --wrap=ym2610_read,--wrap=ym2610_timer_expired
 * a shadow chip gets the same writes, reads, timer expiries and resets
 * and makes every sample with ym2610_generate_ev + the engine model
 * (ym2610_fmeng_sample, ym2610_fmeng_reset with the chip), which must
 * equal ym2610_generate on the real chip. The power-on window (boot
 * capture, watchdog reset at sample 272 220) is the test of the engine's
 * reset (ym2610_fmeng_reset; with ym2610_fmeng_init the envelope counter
 * went back to 0 and the outputs differed from sample 516 443 on):
 *   gcc -c snd_cpu.c (as snd_loop), ym2610.c, snd_loop.c, this file; link
 *   with the --wrap options above; snd_loop --bios SM1 M1 build/z80/boot
 *   build/z80/boot/events.txt VROM [STEP] -> "fmcheck: ... 0 differ" */
#include <stdio.h>
#include <string.h>
#include "ym2610.h"
static ym2610_t sh; static ym_fmeng_t eng; static ym_fmev_t ev;
static int sh_ready; static unsigned long long n_ok, n_bad, n_samp;
void __real_ym2610_generate(ym2610_t *y, int32_t out[3]);
void __real_ym2610_reset(ym2610_t *y);
void __real_ym2610_write(ym2610_t *y, uint32_t offset, uint8_t data);
uint8_t __real_ym2610_read(ym2610_t *y, uint32_t offset);
void __real_ym2610_timer_expired(ym2610_t *y, uint32_t t);
static void sync(ym2610_t *y) {
    if (!sh_ready) { sh = *y; ym2610_fmeng_init(&eng); sh_ready = 1; }
    sh.now = y->now;
}
static inline int32_t c16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
void __wrap_ym2610_generate(ym2610_t *y, int32_t out[3]) {
    sync(y);
    __real_ym2610_generate(y, out);
    int32_t e[3], fm[2];
    int has = ym2610_generate_ev(&sh, e, &ev);
    ym2610_fmeng_sample(&eng, has ? &ev : NULL, fm);
    e[0] = c16(e[0] + fm[0]); e[1] = c16(e[1] + fm[1]);
    if (!memcmp(e, out, sizeof e)) n_ok++;
    else if (n_bad++ < 8) fprintf(stderr, "fmcheck: sample %llu: ev %d %d %d, chip %d %d %d\n", n_samp, e[0], e[1], e[2], out[0], out[1], out[2]);
    n_samp++;
}
void __wrap_ym2610_reset(ym2610_t *y) {
    sync(y);
    __real_ym2610_reset(y); __real_ym2610_reset(&sh); ym2610_fmeng_reset(&eng);
    fprintf(stderr, "fmcheck: reset at sample %llu\n", n_samp);
}
void __wrap_ym2610_write(ym2610_t *y, uint32_t offset, uint8_t data) { sync(y); __real_ym2610_write(&sh, offset, data); __real_ym2610_write(y, offset, data); }
uint8_t __wrap_ym2610_read(ym2610_t *y, uint32_t offset) { sync(y); __real_ym2610_read(&sh, offset); return __real_ym2610_read(y, offset); }
void __wrap_ym2610_timer_expired(ym2610_t *y, uint32_t t) { sync(y); __real_ym2610_timer_expired(&sh, t); __real_ym2610_timer_expired(y, t); }
__attribute__((destructor)) static void fm_check_report(void) {
    fprintf(stderr, "fmcheck: %llu samples, %llu equal, %llu differ\n", n_samp, n_ok, n_bad);
}
