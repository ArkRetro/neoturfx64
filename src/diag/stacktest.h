/* make pulstar-p1.z64 KOF_STACKTEST=1 (docs/P1_SIN_MAQUINA.md "Pila y RAM sin iniciar"): at power-on, the RDRAM that nothing
 * has set (the heap from its break at main, the constructors' few KB below it, and libdragon's 64 KB of stack below the running frame) is filled with a
 * pseudo-random pattern, so that code that counts on a zero there shows; and the deepest word of the stack that changes
 * is the stack used. The console's IPL3 clears the RDRAM: this is stricter. */
#ifndef STACKTEST_H
#define STACKTEST_H
#ifdef KOF_STACKTEST
#include <libdragon.h>
#define STACKTEST_TOP (0x80000000u + (uint32_t)get_memory_size())
#define STACKTEST_LO (STACKTEST_TOP - 0x10000u)
static inline uint32_t stacktest_word(uint32_t a) { a = a * 2654435761u ^ 0x5bd1e995u; return a ^ a >> 15; }
static inline __attribute__((always_inline)) void stacktest_paint(void) {
    extern void *sbrk(int); uint32_t sp; __asm__ volatile("move %0, $sp" : "=r"(sp));
    for (uint32_t a = ((uint32_t)sbrk(0) + 7) & ~7u; a < sp - 256; a += 4) *(volatile uint32_t *)a = stacktest_word(a);
}
static inline uint32_t stacktest_used(void) {
    uint32_t a = STACKTEST_LO; while (*(volatile uint32_t *)a == stacktest_word(a)) a += 4;
    return STACKTEST_TOP - a;
}
#else
#define stacktest_paint() ((void)0)
#endif
#endif
