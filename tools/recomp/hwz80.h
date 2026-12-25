/* tools/recomp/hwz80.c: the live Z80 + YM2610 for hwchain */
#include <stdint.h>
void hwz80_init(const uint8_t *sm1, const uint8_t *m1, uint8_t (*vrom_read)(uint32_t));
void hwz80_latch(uint32_t byte);          /* NEO.sound_latch_sync */
void hwz80_audio_rom(uint32_t cart);      /* NEO.audio_rom */
void hwz80_reset(uint32_t unused);        /* the watchdog's soft reset */
uint64_t hwz80_cycle(void);
const uint8_t *hwz80_ram(void);            /* the Z80's RAM, F800-FFFF */
extern uint8_t hwz80_reply;               /* soundlatch2 as the 68000 sees it */
extern uint32_t hwz80_unmodelled;
extern uint32_t hwz80_m1_mask;            /* the m1's size - 1 (default 0x3ffff, a 256 KB m1) */
extern void (*hwz80_io)(int write, uint16_t port, uint8_t v, uint64_t cycle);
extern void (*hwz80_int)(char kind, uint64_t cycle);
extern uint64_t hwz80_trace_lo, hwz80_trace_hi;   /* debug window (Z80 cycles) */
extern int hwz80_trace_pcs;                       /* debug: print the PCs run in it */
