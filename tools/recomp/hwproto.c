/* tools/recomp/hwproto.c: the hwz80.h interface on the protocol model of
 * src/audio/snd_proto.c (no Z80, no YM2610): the reply latch the 68000
 * reads. The model's changes are scheduler timers (sched_z80.next_timer /
 * fire_timer), as the Z80's out ($0C) synchronize is in MAME; the Z80 is
 * "run" to any time asked. Build as hwsnd.o (tools/check_chain.sh). */
#include <stdio.h>
#include "hwz80.h"
#include "../../src/neo/neo_hw.h"
#include "../../src/neo/neo_sched.h"
#include "../../src/audio/snd_proto.h"

uint8_t hwz80_reply;
uint32_t hwz80_unmodelled;
uint64_t hwz80_trace_lo, hwz80_trace_hi; int hwz80_trace_pcs;
void (*hwz80_io)(int write, uint16_t port, uint8_t v, uint64_t cycle);
void (*hwz80_int)(char kind, uint64_t cycle);

/* the Z80's slice to t: a reply written on the way is its out ($0C), which
 * puts a synchronize timer at its time and ends the run there (as
 * hwsnd.c's io_cb and snd_cpu's abort); the scheduler then makes it
 * visible to the 68000 where MAME would */
static void reply_fire(uint32_t v) { hwz80_reply = (uint8_t)v; }
static sched_time_t z_run(sched_time_t t)
{
    for (;;) {
        uint64_t T = sndp_next();
        if (T == SNDP_NEVER || T > t.c) return t;
        uint8_t r0 = sndp_reply();
        sndp_advance(T);
        if (sndp_reply() != r0 || sndp_wrote()) {
            sched_time_t w = {T, 0};
            sched_z80_sync(w, reply_fire, sndp_reply());
            return w;
        }
    }
}
void hwz80_init(const uint8_t *sm1, const uint8_t *m1, uint8_t (*vrom_read)(uint32_t))
{
    (void)sm1; (void)m1; (void)vrom_read;
    sndp_init(); hwz80_reply = 0;
    sched_z80.run = z_run;
}
void hwz80_latch(uint32_t byte) { sndp_latch(neo_hw_now(), (uint8_t)byte); }
void hwz80_audio_rom(uint32_t cart) { sndp_audio_rom(neo_hw_now(), (int)cart); }
void hwz80_reset(uint32_t x) { (void)x; sndp_reset(neo_hw_now()); }
uint64_t hwz80_cycle(void) { return neo_hw_now() / 3; }
__attribute__((destructor)) static void report(void)
{
    fprintf(stderr, "hwproto: %u NMIs, %u with an answer the model does not know, %u taken with an underived latency\n",
            sndp_nmis(), sndp_unmodelled(), sndp_undetermined());
}
