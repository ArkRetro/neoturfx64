/* Overlays of the recompiled code on a host (tools/recomp68k.py --ovl-dir,
 * docs/CPU.md "Superposiciones"): every group is linked in; the windows are
 * only counted, group g in window ovl_window[g] of RECOMP_OVL_WINDOWS as on
 * the N64 (entries.inc), with the same emptying of recomp_find's answers when
 * a window changes group. The loads are counted per interrupt
 * (recomp_ovl_frame, from tools/recomp/hwchain.c); at exit a summary line,
 * also over the interrupts from OVL_STEADY on. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "m68k_rt.h"
#include "entries.inc"
void recomp_find_flush(void);
static int resident[RECOMP_OVL_WINDOWS];
unsigned long recomp_ovl_loads;
static unsigned long frame_loads, steady_loads, steady_frames, steady_max, frames, max_all;
static int steady_from = -1, reported;
static void report(void) {
    if (reported++) return;
    printf("overlays: %d groups in %d windows, %lu loads in %lu interrupts (max %lu in one)", (int)sizeof ovl_window,
           RECOMP_OVL_WINDOWS, recomp_ovl_loads, frames, max_all);
    if (steady_frames) printf("; from interrupt %d: %lu loads in %lu (%.3f per interrupt, max %lu)", steady_from,
                              steady_loads, steady_frames, (double)steady_loads / (double)steady_frames, steady_max);
    printf("\n");
}
void recomp_ovl_frame(int n) {
    if (steady_from < 0) { steady_from = getenv("OVL_STEADY") ? atoi(getenv("OVL_STEADY")) : 0; atexit(report); }
    frames++; if (frame_loads > max_all) max_all = frame_loads;
    if (n >= steady_from) { steady_frames++; steady_loads += frame_loads; if (frame_loads > steady_max) steady_max = frame_loads; }
    frame_loads = 0;
}
uint32_t recomp_ovl_call(int g, uint32_t pc) {
    int w = ovl_window[g];
    if (resident[w] != g + 1) { resident[w] = g + 1; recomp_ovl_loads++; frame_loads++; recomp_find_flush(); }
    return ovl_entries[g](pc);
}
