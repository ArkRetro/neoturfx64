#ifndef DIAG_H
#define DIAG_H
/* Diagnostic build (make pulstar-diag, KOF_DIAG=1; docs/DIAG_N64.md): per-frame times of the CPU, the RSP and the
 * RDP on the real console, an on-screen panel and a CSV log (EverDrive SD card, else the USB / ISViewer log).
 * It only measures: nothing here feeds the emulation. Without KOF_DIAG every call is an empty inline.
 *
 * Hooks (src/kof_debug.c, which src/kof_main.c already calls at those points):
 *   diag_frame(...)  once per emulated frame, with the frame's CPU figures (kof_debug_frame);
 *   diag_show(fb)    on each picture right before display_show (kof_debug_draw): counts it and draws the panel. */
#include <stdint.h>
#include <stdbool.h>

#ifdef KOF_DIAG
void diag_frame(uint64_t frame_no, uint32_t frame_us, uint32_t cpu_us, uint32_t video_us, uint32_t audio_us);
#ifdef N64
#include <libdragon.h>
void diag_show(surface_t *fb);
#endif
#else
static inline void diag_frame(uint64_t frame_no, uint32_t frame_us, uint32_t cpu_us, uint32_t video_us, uint32_t audio_us)
{ (void)frame_no; (void)frame_us; (void)cpu_us; (void)video_us; (void)audio_us; }
#define diag_show(fb) ((void)(fb))
#endif

#endif
