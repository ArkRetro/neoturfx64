/* src/kof_crash.c: the stop screen of the P1 cartridge (docs/P1_SIN_MAQUINA.md "Pantalla de parada"). An exception, an
 * assertion (ours or libdragon's), abort, a crash or time-out of the RSP, a KOF ERROR or a hang draws a short text
 * with the kind, the reason, PC, RA, the 68000's PC and step, the call chain and the build's commit. It needs none of
 * what may be broken: no heap (libdragon's inspector opens a display of its own, and this cartridge leaves the heap to
 * the sprite cache), no interrupts, no RSP, no RDP. The RSP and the RDP are stopped and the CPU draws, uncached, on the
 * framebuffer the VI shows. Only before the first display_init is there none: one is opened then. */
#include <libdragon.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "kof_crash.h"
#include "m68k_rt.h"
#ifndef KOF_CRASH_NAME
#define KOF_CRASH_NAME "PULSTAR X64"
#endif
#define REG(a) (*(volatile uint32_t *)(a))

static char what[24], why[200]; static uint32_t c_pc, c_ra, c_sp, c_badv, c_cause; static bool c_regs;
static uint32_t chain[8]; static int nchain, depth;
static volatile uint32_t alive_step, alive_t; static volatile bool alive_on;

static void draw(void) {
    uint32_t org = REG(0xA4400004) & 0xffffff, type = REG(0xA4400000) & 3, w = REG(0xA4400008) & 0xfff;
    if (!org || type < 2 || w < 256 || w > 640) {   /* no display yet */
        if (nchain < 0 || depth > 1) return;
        display_init(RESOLUTION_320x240, DEPTH_32_BPP, 2, GAMMA_NONE, FILTERS_DISABLED);
        org = REG(0xA4400004) & 0xffffff; type = REG(0xA4400000) & 3; w = REG(0xA4400008) & 0xfff;
        if (!org || type < 2) return;
    }
    surface_t s = surface_make((void *)(0xA0000000u | org), type == 3 ? FMT_RGBA32 : FMT_RGBA16, (uint16_t)w, 240, (uint16_t)(w * (type == 3 ? 4 : 2)));
    graphics_set_default_font();
    graphics_fill_screen(&s, graphics_make_color(0, 0, 96, 255));
    graphics_set_color(graphics_make_color(255, 255, 255, 255), graphics_make_color(0, 0, 96, 255));
    char t[40]; int y = 24;
#define LINE(...) do { snprintf(t, sizeof t, __VA_ARGS__); t[35] = 0; graphics_draw_text(&s, 20, y, t); y += 11; } while (0)
    LINE(KOF_CRASH_NAME " STOPPED - %s", KOF_GIT);
    y += 4; LINE("%s", what);
    for (size_t i = 0, n = strlen(why); i < n && i < 35 * 5; i += 35) LINE("%.35s", why + i);
    y += 4;
    LINE("PC %08lX  RA %08lX", (unsigned long)c_pc, (unsigned long)c_ra);
    LINE("SP %08lX", (unsigned long)c_sp);
    if (c_regs) LINE("BADV %08lX  CAUSE %08lX", (unsigned long)c_badv, (unsigned long)c_cause);
    if (R.pc) LINE("68K %06lX", (unsigned long)(R.pc & 0xffffff));   /* (the native code only sets it where it stops) */
    LINE("STEP %lu", (unsigned long)alive_step);
    for (int i = 0; i + 0 < nchain; i += 2) LINE("%s %08lX %08lX", i ? "      " : "CALLS:", (unsigned long)chain[i], i + 1 < nchain ? (unsigned long)chain[i + 1] : 0ul);
    y += 6; LINE("PLEASE TAKE A PHOTO OF THIS SCREEN");
}
static __attribute__((noreturn)) void stop(void) {
    disable_interrupts();
    if (++depth > 1) for (;;) {}   /* (a stop inside the stop, in the call chain's walk: the first screen stays) */
    alive_on = false;
    REG(0xA4040010) = 1u << 1;     /* SP_STATUS: halt */
    REG(0xA410000C) = 1u << 3;     /* DP_STATUS: freeze */
    data_cache_writeback_invalidate_all();
    debugf("KOF ERROR: %s: %s pc %08lx ra %08lx sp %08lx badv %08lx cause %08lx 68k %06lx step %lu\n", what, why, (unsigned long)c_pc, (unsigned long)c_ra,
           (unsigned long)c_sp, (unsigned long)c_badv, (unsigned long)c_cause, (unsigned long)R.pc, (unsigned long)alive_step);
    draw();
    void *bt[12]; int n = backtrace(bt, 12);
    /* (from the interrupted function on, or from the caller of the function that stopped) */
    int from = 1; for (int i = 0; i < n; i++) if ((uint32_t)bt[i] == c_pc) from = i + 1;
    nchain = 0; for (int i = from; i < n && nchain < 8; i++) chain[nchain++] = (uint32_t)bt[i];
    debugf("KOF STOP calls:"); for (int i = 0; i < nchain; i++) debugf(" %08lx", (unsigned long)chain[i]);
    debugf("\n");
    draw();
    for (;;) {}
}
/* the native code's check points in a step of more than one VBlank (tools/recomp/native_rt.h NAT_LCK, tlti $s5,n): not a
 * crash, on in nat_long_tramp */
extern uint32_t nat_long_epc __attribute__((weak)); extern void nat_long_tramp(void) __attribute__((weak));
static void on_exception(exception_t *ex) {
    if (nat_long_tramp && ex->code == EXCEPTION_CODE_TRAP && !(ex->regs->cr & 0x80000000u) && *(uint32_t *)ex->regs->epc >> 16 == 0x06aa) {
        nat_long_epc = ex->regs->epc + 4; ex->regs->epc = (uint32_t)nat_long_tramp; return;
    }
    if (depth) for (;;) {}
    snprintf(what, sizeof what, "EXCEPTION %d", (int)ex->code); snprintf(why, sizeof why, "%s", ex->info ? ex->info : "");
    c_pc = ex->regs->epc + ((ex->regs->cr & 0x80000000u) ? 4 : 0); c_ra = (uint32_t)ex->regs->ra; c_sp = (uint32_t)ex->regs->sp;
    c_badv = C0_BADVADDR(); c_cause = ex->regs->cr; c_regs = true;
    stop();
}
#define HERE(k) do { disable_interrupts(); if (depth) for (;;) {} snprintf(what, sizeof what, "%s", k); \
        c_pc = c_ra = (uint32_t)__builtin_return_address(0); __asm__ volatile("move %0, $sp" : "=r"(c_sp)); } while (0)
void kof_crashf(const char *fmt, ...) {
    HERE("ERROR"); va_list a; va_start(a, fmt); vsnprintf(why, sizeof why, fmt, a); va_end(a); stop();
}
/* the link's --wrap: libdragon's own ends (its inspector and crash screens open a display on the heap) */
__attribute__((noreturn)) void __wrap_debug_assert_func_f(const char *file, int line, const char *func, const char *expr, const char *msg, ...);
void __wrap_debug_assert_func_f(const char *file, int line, const char *func, const char *expr, const char *msg, ...) {
    HERE("ASSERT"); const char *b = file ? strrchr(file, '/') : NULL;
    int k = snprintf(why, sizeof why, "%s:%d %s ", b ? b + 1 : file ? file : "", line, func ? func : "");
    if (k > 0 && k < (int)sizeof why) {
        if (msg) { va_list a; va_start(a, msg); vsnprintf(why + k, sizeof why - (size_t)k, msg, a); va_end(a); }
        else snprintf(why + k, sizeof why - (size_t)k, "%s", expr ? expr : "");
    }
    stop();
}
static void on_assert(const char *file, int line, const char *func, const char *expr) { __wrap_debug_assert_func_f(file, line, func, expr, NULL); }
__attribute__((noreturn)) void __wrap_abort(void);
void __wrap_abort(void) { HERE("ABORT"); stop(); }
__attribute__((noreturn)) void __wrap___rsp_crash(const char *file, int line, const char *func, const char *msg, ...);
void __wrap___rsp_crash(const char *file, int line, const char *func, const char *msg, ...) {
    uint32_t sp = REG(0xA4040010), dp = REG(0xA410000C), pc;
    HERE("RSP"); REG(0xA4040010) = 1u << 1; pc = REG(0xA4080000) & 0xfff;
    const char *b = file ? strrchr(file, '/') : NULL;
    int k = snprintf(why, sizeof why, "SP %lx DP %lx RSPPC %03lx %s:%d %s ", (unsigned long)sp, (unsigned long)dp, (unsigned long)pc, b ? b + 1 : "", line, func ? func : "");
    if (msg && k > 0 && k < (int)sizeof why) { va_list a; va_start(a, msg); vsnprintf(why + k, sizeof why - (size_t)k, msg, a); va_end(a); }
    stop();
}
/* the hang watch. In the interrupt's handler EPC is still the interrupted instruction (no nesting in libdragon) */
static void on_vi(void) {
    if (!alive_on || TICKS_READ() - alive_t < (uint32_t)KOF_CRASH_HANG_S * TICKS_PER_SECOND) return;
    if (depth) for (;;) {}
    snprintf(what, sizeof what, "HANG"); snprintf(why, sizeof why, "no step in %d s", KOF_CRASH_HANG_S);
    c_pc = C0_EPC(); c_ra = 0; __asm__ volatile("move %0, $sp" : "=r"(c_sp));
    stop();
}
void kof_crash_alive(uint32_t step) { alive_step = step; alive_t = TICKS_READ(); alive_on = true; }
void kof_crash_init(void) {
    extern void (*__assert_func_ptr)(const char *, int, const char *, const char *);
    register_exception_handler(on_exception); __assert_func_ptr = on_assert;
    register_VI_handler(on_vi);
}
