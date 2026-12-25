/* src/diag/bootstage.h: the boot stage on the screen (bootstage.c; make KOF_BOOTSTAGE=1, KOF_HALT_AT=stage) */
#ifndef BOOTSTAGE_H
#define BOOTSTAGE_H
#include <stdint.h>
void bootstage_init(void);
void bootstage_set(uint32_t stage);
void bootstage_frame(uint32_t frame);
uint32_t bootstage_colour(uint32_t stage);
void bootstage_halt(uint32_t stage) __attribute__((noreturn));
#if defined(KOF_BOOTSTAGE) && defined(KOF_HALT_AT)
#define BOOTSTAGE(n) do { bootstage_set(n); if ((n) == (KOF_HALT_AT)) bootstage_halt(n); } while (0)
#elif defined(KOF_BOOTSTAGE)
#define BOOTSTAGE(n) bootstage_set(n)
#else
#define BOOTSTAGE(n) ((void)0)
#endif
#endif
