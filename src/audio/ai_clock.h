#ifndef AI_CLOCK_H
#define AI_CLOCK_H
/* The AI's sample clock locked to the VI field (docs/AUDIO.md, "Reloj del AI"). The samples are not touched: each AI
 * buffer plays at a dacrate of 876 or 877 VI clocks per sample, chosen by an integer accumulator so that the
 * average is exactly the VI clocks per field over the samples the logic makes per field (822 560 x 3 / 2816 =
 * 876.3068...): what the logic produces locked to the VI is what the AI consumes, with no drift.
 * ai_clock_init(): after audio_init() of the exact sound side (55 555 Hz, NTSC); tools/recomp/hwsnd.c's hwz80_init
 * calls it (it runs after audio_init, and again at a reset: only the first call counts). */
#include <stdint.h>
void ai_clock_init(void);
/* for the diagnostic: AI buffers started (AI interrupts) since ai_clock_init, how many at 877, the buffer length in
 * samples (0: not active), and the samples whose playback has started minus those still to play in the current
 * buffer (AI_LEN): the samples consumed so far */
typedef struct { uint32_t starts, slow, len; uint64_t played; } ai_clock_stat_t;
void ai_clock_stat(ai_clock_stat_t *s);
/* the exact rate: per sample, AI_CLK_NUM / AI_CLK_DEN VI clocks */
#define AI_CLK_NUM (3104u * 265u * 3u)   /* a field's VI clocks (src/neo_vi.h) x 3 */
#define AI_CLK_DEN 2816u                 /* x 3 the YM2610's samples per Neo Geo frame: 202 752 / 216 = 2816 / 3 */
#endif
