/* src/kof_reset.c: the N64's RESET button (src/kof_reset.h; docs/CONTROLES.md "Botón RESET").
 *
 * libdragon (interrupt.h register_RESET_handler, RESET_TIME_LENGTH): the button gives a pre-NMI interrupt and the CPU
 * is reset about 500 ms later (200 ms on some consoles); the RCP must be idle by then, or it may hang the console
 * until a power cycle. libdragon itself stops queueing AI buffers in that time (audio.c audio_callback) and fades the
 * mixer out; nothing stops the RSP queue, the RDP, the PI or the VI.
 *
 * The handler (under interrupt) only takes the time. The main thread stops at its next KOF_RESET_POLL: read_pads
 * (every frame of both games, before the frame's commands are built), the NEOGEO logo's and the options screen's
 * loops. There, as libdragon's die() but after letting the work given finish: what the RSP queue holds is run (a
 * syncpoint, 60 ms at most), the RDP drains its buffer (40 ms at most), the PI's transfer ends; then, interrupts off,
 * the RSP is halted, the RDP flushed, the AI's DMA disabled and the VI blanked, and the CPU waits for the reset. The
 * stop screen (src/kof_crash.c) already stops all of them with interrupts off. A FlashRAM job is not cut: a save is
 * a FlashRAM command per frame end (src/kof_save.c), each complete when it returns, and the chip finishes an erase or
 * a program it was given by itself; what a reset leaves half written is found and redone at the next power-on (the
 * journal, kof_save.c). */
#include <libdragon.h>
#include "kof_reset.h"
#define REG(a) (*(volatile uint32_t *)(a))

volatile uint32_t kof_reset_at;
static void on_reset(void) { if (!kof_reset_at) kof_reset_at = TICKS_READ() | 1; }
void kof_reset_init(void) { register_RESET_handler(on_reset); }
void kof_reset_simulate(void) { disable_interrupts(); on_reset(); enable_interrupts(); }

void kof_reset_park(const char *where) {
    uint32_t t0 = TICKS_READ();
    /* what the RSP was given (rspq's queue: the frame's lists, the colour pass, the mixer) */
    rspq_syncpoint_t sp = rspq_syncpoint_new();
    rspq_flush();
    while (!rspq_syncpoint_check(sp) && TICKS_READ() - t0 < TICKS_FROM_MS(60)) {}
    bool rsp_done = rspq_syncpoint_check(sp);
    uint32_t t1 = TICKS_READ();
    while ((*DP_STATUS & (DP_STATUS_BUSY | DP_STATUS_PIPE_BUSY | DP_STATUS_DMA_BUSY)) && TICKS_READ() - t1 < TICKS_FROM_MS(40)) {}
    uint32_t dp = *DP_STATUS;
    dma_wait();   /* (the PI: a cartridge transfer in flight) */
    disable_interrupts();
    REG(0xA4040010) = SP_WSTATUS_SET_HALT;
    *DP_STATUS = DP_WSTATUS_SET_FLUSH | DP_WSTATUS_SET_FREEZE;
    *DP_STATUS = DP_WSTATUS_RESET_FLUSH | DP_WSTATUS_RESET_FREEZE;
    REG(0xA4500008) = 0;                           /* AI_CONTROL: DMA off */
    REG(0xA4400000) = REG(0xA4400000) & ~3u;       /* VI_CTRL: type blank (no DMA) */
    debugf("KOF RESET parked at %s: %lu us after the button, RSP %s, DP %08lx, SP %08lx\n", where,
           (unsigned long)TICKS_TO_US(TICKS_READ() - kof_reset_at), rsp_done ? "idle" : "timed out", (unsigned long)dp,
           (unsigned long)REG(0xA4040010));
    for (;;) {}
}
