/* When to save the backup RAM after a game over (docs/CONTROLES.md): what src/kof_main.c (frame_cb, at each frame's
 * end) and tools/recomp/nathost.c (NATHOST_SAVE, to count the requests against a capture on the host) both call.
 *
 * A player's mode byte of the BIOS (0x10FDB6 P1, 0x10FDB7 P2: 1 playing, 2 continue, 3 game over; the game sets it)
 * entering 3, and leaving it (or going from 1 or 2 straight to 0: a turfmast round played to its end); and once after that, the frame in which the BIOS copies the game's work area to its
 * slot of the backup RAM: the scores of BEST PILOTS reach the backup RAM only then (Pulstar: 0x381fa jmp
 * SYSTEM_RETURN 0xc00444 -> 0xc112d2 -> 0xc12322, the copy loop 0xc1235e-0xc12368, with the BIOS's game counters;
 * chain_best: 0x10FDB6 3 -> 0 at interrupt 24913, the copy at 25132). The slot as 0xc12322 works it out: the byte
 * at 0xd00108 (< 8, 0xc12330), the word at 0xd00126 + 4 * slot rotated right by 4, + 0x320; the length the word at
 * 0x112 of the cartridge (0xc12356). For the native builds (nhw). The backup RAM's write handlers (src/native/nhw.c, src/neo/neo_hw.c) set
 * NEO.sram_slot_w for a write in [slot_lo, slot_hi). Watched from leaving 3 to the copy, or to the next entering 3:
 * the attract's copies (each SYSTEM_RETURN) save nothing. */
#ifndef KOF_SAVE_WATCH_H
#define KOF_SAVE_WATCH_H
#include <stdint.h>
#include "neo/neo_hw.h"
#include "native/nhw.h"

typedef struct { uint8_t mode[2], prev[2]; } kof_save_watch_t;

/* at a frame's end: bit p (0, 1) when player p's byte entered or left 3 (prev[p] -> mode[p]), bit 2 for the slot
 * copy (its range then still in NEO.slot_lo / slot_hi); each set bit is one save request */
static inline unsigned kof_save_watch(kof_save_watch_t *w) {
    unsigned ev = 0;
    for (int p = 0; p < 2; p++) {
        uint8_t m = NEO.ram[0xfdb6 + p];
        w->prev[p] = w->mode[p];
        /* (turfmast: a round played to its end goes 1 -> 0 with no 3, the BIOS's copy of the records after it: also a game over) */
        if ((m == 3) != (w->mode[p] == 3) || (m == 0 && (w->mode[p] == 1 || w->mode[p] == 2))) {
            ev |= 1u << p;
            NEO.slot_lo = NEO.slot_hi = 0; NEO.sram_slot_w = 0;
            uint8_t slot = NEO.sram[0x108];
            if (m != 3 && slot < 8) {
                uint16_t v = (uint16_t)(NEO.sram[0x126 + 4 * slot] << 8 | NEO.sram[0x127 + 4 * slot]);
                NEO.slot_lo = 0x320u + (uint16_t)(v >> 4 | v << 12);
                NEO.slot_hi = NEO.slot_lo + nhw_r16(0x112);   /* (the cartridge's header: NEO.rom is paged) */
            }
        }
        w->mode[p] = m;
    }
    if (NEO.sram_slot_w && !(ev & 3)) ev |= 4;
    return ev;
}
/* after the requests: a slot copy disarms the watch until the next game over */
static inline void kof_save_watch_done(unsigned ev) {
    if (ev & 4) { NEO.slot_lo = NEO.slot_hi = 0; NEO.sram_slot_w = 0; }
}
#endif
