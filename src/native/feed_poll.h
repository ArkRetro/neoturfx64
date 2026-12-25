/* src/native/feed_poll.h: the sound fed from inside a long step (docs/TURF_SONIDO.md, paso 4). p1_kick_poll is set by
 * the playable P1 cartridge with sound (src/native/p1_n64.c kick_feed: p3_sound_update, which mixes only once 8 ms are
 * due); the other builds leave it NULL (weak: not even linked). A COUNT compare, a call every 4 ms at most */
#ifndef FEED_POLL_H
#define FEED_POLL_H
#include <stdint.h>
#ifdef N64
#include <n64sys.h>
extern uint32_t p1_kick_next __attribute__((weak)); extern void (*p1_kick_poll)(void) __attribute__((weak));
static inline __attribute__((always_inline)) void p1_feed_poll(void) {
    if (&p1_kick_poll && p1_kick_poll && (int32_t)(TICKS_READ() - p1_kick_next) >= 0) p1_kick_poll();
}
#else
static inline void p1_feed_poll(void) {}
#endif
#endif
