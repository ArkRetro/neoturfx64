/* Host check of the integer form of the 0.98 mix (src/kof_main.c mix098, src/audio/rsp/rsp_mix.S): for every x in
 * [-32768, 32767], (int)((float)x * 0.98f) (IEEE single product rounded to nearest, then truncated, as the
 * VR4300's mul.s / trunc.w.s and the x86-64 SSE unit) against
 *   - sign(x) * ((|x| * 4209069261) >> 32)            (mix098 on the CPU: multu / mfhi)
 *   - sign(x) * ((15 |x| + ((|x| * 0xAE15) >> 16)) >> 4)  (rsp_mix: vmudl, vmadn, the accumulator >> 4)
 * and the range of 32-bit constants K for which the first form holds.
 *   cc -O2 -o mix098_check tools/ym2610/mix098_check.c && ./mix098_check */
#include <stdint.h>
#include <stdio.h>

static int32_t want(int32_t x) { volatile float f = (float)x * 0.98f; return (int32_t)f; }

int main(void) {
    long bad_cpu = 0, bad_rsp = 0;
    for (int32_t x = -32768; x <= 32767; x++) {
        uint32_t a = x < 0 ? (uint32_t)-x : (uint32_t)x;
        int32_t q = (int32_t)(((uint64_t)a * 4209069261u) >> 32);
        int32_t r = (int32_t)((15 * a + ((a * 0xAE15u) >> 16)) >> 4);
        if ((x < 0 ? -q : q) != want(x)) bad_cpu++;
        if ((x < 0 ? -r : r) != want(x)) bad_rsp++;
    }
    long lo = -1, hi = -1;
    for (uint64_t K = 4209000000u; K <= 4209140000u; K++) {
        int ok = 1;
        for (int32_t x = -32768; x <= 32767 && ok; x++) {
            uint32_t a = x < 0 ? (uint32_t)-x : (uint32_t)x;
            int32_t q = (int32_t)(((uint64_t)a * K) >> 32);
            if ((x < 0 ? -q : q) != want(x)) ok = 0;
        }
        if (ok) { if (lo < 0) lo = (long)K; hi = (long)K; }
    }
    printf("65536 values: cpu form %ld different, rsp form %ld different; K valid in [%ld, %ld]\n", bad_cpu, bad_rsp, lo, hi);
    return bad_cpu || bad_rsp;
}
