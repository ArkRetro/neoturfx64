/* The AI's sample clock locked to the VI field: src/audio/ai_clock.h, docs/AUDIO.md ("Reloj del AI").
 *
 * The logic runs locked to the VI (59.183296 Hz, src/neo_vi.h) and makes 2816 / 3 samples per field (the YM2610's
 * 8 MHz / 144 is 216 cycles of the 68000's 12 MHz; a frame is 202 752 of them). A field lasts 3104 x 265 = 822 560
 * VI clocks, and the AI clocks each sample out every dacrate VI clocks; so the AI consumes what is made when the
 * mean dacrate is 822 560 x 3 / 2816 = 876 + 864 / 2816. libdragon's audio_init(55555) sets 876 (55 572.8 Hz,
 * 350 ppm fast: the buffer would empty). Here every AI buffer (libdragon's, all of the same length L) plays at 876
 * or 877, the choice made by an integer accumulator in units of 1 / 2816 VI clock: each buffer adds L x 864 (what L
 * samples need beyond 876 each) and takes 877 when that makes the error closer to 0 (|error| <= L / 2 clocks), so
 * the clocks spent never drift from the exact count. The sequence is a function of the buffer count alone
 * (27 buffers of every 88 at 877). The register is written in the AI interrupt, which comes when a queued buffer
 * starts: the same few microseconds after every start, which does not add up. 876 and 877 give the same bitrate
 * (dacrate / 66 = 13). */
#include "ai_clock.h"
#ifdef N64
#include <libdragon.h>

#define AI_LEN_REG     ((volatile uint32_t *)0xA4500004)
#define AI_DACRATE_REG ((volatile uint32_t *)0xA4500010)
#define BASE (AI_CLK_NUM / AI_CLK_DEN)                 /* 876 */
#define FRAC (AI_CLK_NUM - BASE * AI_CLK_DEN)          /* 864 */
_Static_assert(BASE == 876 && FRAC == 864, "ai_clock constants");

static uint32_t L;                         /* samples per AI buffer; 0: not active */
static int32_t err;                        /* clocks needed - clocks given, in 1 / AI_CLK_DEN clock */
static volatile uint32_t starts, slow;

static void ai_clock_isr(void) {
    starts++;
    err += (int32_t)(L * FRAC);
    if (2 * err >= (int32_t)(L * AI_CLK_DEN)) { *AI_DACRATE_REG = BASE + 1 - 1; err -= (int32_t)(L * AI_CLK_DEN); slow++; }
    else *AI_DACRATE_REG = BASE - 1;
}

void ai_clock_init(void) {
#ifdef KOF_NO_AICLOCK
    debugf("AI CLOCK off: KOF_NO_AICLOCK\n"); return;   /* (the console bisection's build) */
#endif
    static bool done;                      /* once: the sound side's init runs again at a reset */
    if (done) return;
    done = true;
    /* only where libdragon chose 876 for this buffer length (NTSC, 55 555 Hz): elsewhere the AI is left as it is */
    int f = audio_get_frequency();
    if (get_tv_type() != TV_NTSC || f != (int)(2u * 48681818u / (2u * BASE + 1u))) {
        debugf("AI CLOCK off: tv %d, frequency %d\n", (int)get_tv_type(), f);
        return;
    }
    L = (uint32_t)audio_get_buffer_length();
    err = 0; starts = slow = 0;
    register_AI_handler(ai_clock_isr);
    debugf("AI CLOCK on: %lu samples per buffer, dacrate %u + %u/%u\n", (unsigned long)L, BASE, FRAC, AI_CLK_DEN);
}

void ai_clock_stat(ai_clock_stat_t *s) {
    disable_interrupts();
    uint32_t n = starts, k = slow, rem = *AI_LEN_REG & 0x3ffffu;
    enable_interrupts();
    s->starts = n; s->slow = k; s->len = L;
    s->played = (uint64_t)n * L - (n ? rem / 4u : 0);
}
#endif
