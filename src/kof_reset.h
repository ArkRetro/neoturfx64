#ifndef KOF_RESET_H
#define KOF_RESET_H
#include <stdint.h>
/* The N64's RESET button (src/kof_reset.c, docs/CONTROLES.md "Botón RESET"). The console gives an interrupt (pre-NMI)
 * and resets the CPU about 500 ms later (200 ms on some models, libdragon RESET_TIME_LENGTH); the RSP, the RDP, the
 * PI, the AI and the VI must be idle by then. kof_reset_init registers the handler, which only takes the time; the
 * main loops call KOF_RESET_POLL at a point with no command half-built, which waits for what the RCP was given and
 * stops there until the reset. */
extern volatile uint32_t kof_reset_at;   /* TICKS_READ() | 1 at the button, 0 before */
void kof_reset_init(void);
__attribute__((noreturn)) void kof_reset_park(const char *where);
#define KOF_RESET_POLL(where) do { if (__builtin_expect(kof_reset_at != 0, 0)) kof_reset_park(where); } while (0)
void kof_reset_simulate(void);   /* (tests: the handler's call, as the button's interrupt makes it) */
#endif
