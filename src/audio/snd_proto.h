/* snd_proto.c: the sound side as the 68000 sees it (the reply latch), without the Z80 */
#ifndef KOF_SND_PROTO_H
#define KOF_SND_PROTO_H
#include <stdint.h>
#define SNDP_NEVER UINT64_MAX
/* times: 68000 cycles from power-on */
void sndp_init(void);                        /* power-on */
void sndp_reset(uint64_t now);               /* the watchdog's machine reset */
void sndp_audio_rom(uint64_t now, int cart); /* the system latch's audio ROM bit */
void sndp_latch(uint64_t now, uint8_t b);    /* the 68000's sound command, when its synchronize fires */
uint64_t sndp_wait(void);                    /* sndp_next without a song's marks (turfmast): the next answer */
uint64_t sndp_next(void);                    /* the next change of the model, or SNDP_NEVER */
void sndp_advance(uint64_t now);             /* apply the changes up to now */
uint8_t sndp_reply(void);                    /* the reply latch */
int sndp_wrote(void);                        /* the last sndp_advance wrote it (an out ($0C)) */
uint32_t sndp_unmodelled(void);              /* NMIs whose answer the model does not know */
uint32_t sndp_undetermined(void);            /* NMIs taken with the latency not derived (0 used) */
uint32_t sndp_nmis(void);
#endif
