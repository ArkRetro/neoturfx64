/* The stop screen (src/kof_crash.c): any stop of the P1 cartridge shows what it was, for a photograph. */
#ifndef KOF_CRASH_H
#define KOF_CRASH_H
#include <stdint.h>
/* at power-on, before anything else: the exceptions come here (the assertions, abort and the RSP's crash by the link's
 * --wrap, Makefile P1_CRASH_WRAP) */
void kof_crash_init(void);
/* stops the program with the text on the screen */
__attribute__((noreturn, format(printf, 1, 2))) void kof_crashf(const char *fmt, ...);
/* the hang watch, from the VI interrupt: kof_crash_alive(step) at each logic step; KOF_CRASH_HANG_S seconds without one
 * and with the interrupts on is a hang. It counts from the first step on */
#define KOF_CRASH_HANG_S 10
void kof_crash_alive(uint32_t step);
#endif
