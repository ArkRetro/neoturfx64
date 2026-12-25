/* nat_nhw.c: the native kof98 code (tools/native68k.py, tools/recomp/native_rt.h) on lane B's per-access hardware
 * (src/native/nhw.c) in place of the recompiler's neo_hw.c. Owner: lane A. ROM-independent.
 *
 * Time: the native code and its interpreter count R.left down to R.irq_at (m68k_rt.h) on an absolute base:
 * m68k_cycles() is nhw's cycle since power-on. Before every access to the I/O area (0x300000-0x3fffff) nhw_access_at
 * sets nhw_cyc / nhw_seen to the access's cycle (the instruction start plus the MAME microcode's offset of its k-th
 * data access, as neo_hw.c's acc_time / acc_seen_time). After each access and mask change the next poll moves to
 * nhw_irq_at. A poll (an instruction boundary at or past it) asks nhw_irq_take with the instruction just run: 1 takes
 * IRQ1 (the native runtime runs the handler), 3 is the watchdog's reset (the runtime starts over from the reset
 * vector). Check: tools/recomp/nathost.c with tools/framediff.py against the MAME chain captures. */
#include <stdint.h>
#include <string.h>
#include "neo/neo_hw.h"
#include "native/nhw.h"
#include "neo/upd4990a.h"
#include "../../tools/recomp/m68k_rt.h"
#ifdef NAT_FRAMEDUMP   /* host: the per-frame dump of tools/framediff.py (its writer is per translation unit) */
#include "native/framedump.h"
int nat_dump_open(const char *path) { return framedump_open(path); }
void nat_dump_frame(int n) { framedump_frame(n, NEO.ram); }
void nat_dump_close(void) { framedump_close(); }
void nat_dump_access(int w, uint32_t a, uint32_t d, int sz) { framedump_access(w, a, d, sz); }   /* native_rt.h NAT_NHW */
void (*nat_read_hook)(void);            /* host: before every I/O read, nhw_cyc its cycle (the capture's controls) */
#define READ_HOOK() do { if (nat_read_hook) nat_read_hook(); } while (0)
#else
#define READ_HOOK()
#endif

extern uint32_t (*nat_irq_cb)(uint32_t pc);
extern uint32_t (*nat_reset_cb)(void);
void nat_run(uint32_t pc);
uint32_t m68k_insn_length(uint32_t pc);
void (*nat_irq_hook)(int n);            /* host checks: called after each IRQ1 is taken (RAM as at MAME's entry) */
int nat_irq_n = -1;

uint16_t neo_code_word(uint32_t a) { return nhw_code_word(a); }   /* the fallback interpreter's fetch */
/* data access k (R.ipc bits 24-31, counted up by the accessors) of the instruction being run: its microcode offsets
 * as the generated code knows them (c: tools/native68k.py MicroOffsets.code, offset + 1 | (seen + 1) << 8), or from
 * nhw's tables (the fallback interpreter's accesses, and offsets that depend on the path) */
extern uint32_t nat_acc;
static inline uint32_t acc_take(void) { uint32_t c = nat_acc & 0xffffu; nat_acc >>= 16; return c; }
uint32_t nat_acc_checked, nat_acc_bad;  /* host check: the generated offsets against nhw_access_at's */
static inline void access_time(uint32_t c) {
#ifdef NAT_FRAMEDUMP
    if (c) {
        nhw_access_at(R.ipc & 0xffffffu, (int)(R.ipc >> 24) - 1, m68k_istart());
        uint64_t is = m68k_istart(); nat_acc_checked++;
        if (nhw_cyc != is + (c & 0xffu) - 1 || nhw_seen != is + (c >> 8) - 1) nat_acc_bad++;
    }
#endif
    if (c) { uint64_t is = m68k_istart(); nhw_cyc = is + (c & 0xffu) - 1; nhw_seen = is + (c >> 8) - 1; }
    else nhw_access_at(R.ipc & 0xffffffu, (int)(R.ipc >> 24) - 1, m68k_istart());
}
/* the next poll at nhw_irq_at (0: the next instruction boundary, which after an access or a mask change is the end
 * of the instruction being run); at_poll: from the poll of a boundary that goes on, so a later one (cur + 1: every
 * 68000 instruction takes 4 cycles or more), as neo_hw.c rearm_at */
static void rearm_at(int at_poll) {
    uint64_t t = nhw_irq_at;
    if (at_poll && t <= m68k_cycles()) t = m68k_cycles() + 1;
    m68k_set_irq_at(t);
}
static void rearm(void) { rearm_at(0); }
/* after an I/O access: nhw_irq_at is mostly the poll already armed (a VRAM or palette write moves no event), and
 * m68k_set_irq_at with the same future cycle (closer than its 2^31 clamp) would set the same R.irq_at and R.left */
static inline void rearm_io(void) {
    uint64_t t = nhw_irq_at, now = m68k_cycles();
    if (t == R.cyc_base + R.irq_at && t > now && t - now < 0x7fffffffu) return;
    m68k_set_irq_at(t);
}
void m68k_mask_changed(void) { nhw_mask_changed((R.sys >> 8) & 7); rearm(); }

#define IO(a) (((a) & 0xf00000u) == 0x300000u)
#if defined(N64) && defined(NAT_HWSTATS)
/* the time spent in nhw (KOF NATHW lines, every 300 interrupts, us per frame): the I/O accesses with their cycle
 * and next poll (io), the other non-RAM accesses: P ROM pages, BIOS, palette (bus), the polls (poll); less the frame
 * callback's (kof_main's video, which nhw calls from inside them) */
#include <n64sys.h>
#include <debug.h>
static uint32_t tk_io, tk_bus, tk_poll, tk_cb, n_io, n_bus, n_poll;
extern uint64_t nat_exact_runs, nat_exact_insns, nat_calls_interp;
static uint64_t ex0[4];
static void (*frame_cb)(struct neo_hw *);
static void frame_timed(struct neo_hw *hw) { uint32_t t0 = TICKS_READ(); frame_cb(hw); tk_cb += TICKS_READ() - t0; }
#define T0() uint32_t t0_ = TICKS_READ(), cb0_ = tk_cb
#define T1(b, n) do { b += TICKS_READ() - t0_ - (tk_cb - cb0_); n++; } while (0)
#else
#define T0()
#define T1(b, n)
#endif
#ifdef NAT_FRAMEDUMP
#define DUMP(w, a, d, sz) framedump_access((w), (a), (d), (sz))
#else
#define DUMP(w, a, d, sz)
#endif
uint8_t mr8(uint32_t a) {
    a &= 0xffffff; R.ipc += 0x01000000u; uint32_t c_ = acc_take();
    if ((a & 0xf00000u) == 0x100000u) return NEO.ram[a & 0xffff];
    T0();
    if (IO(a)) { access_time(c_); READ_HOOK(); }
    uint8_t v = nhw_r8(a); DUMP(0, a, v, 1);
    if (IO(a)) { rearm_io(); T1(tk_io, n_io); } else T1(tk_bus, n_bus);
    return v;
}
uint16_t mr16(uint32_t a) {
    a &= 0xfffffe; R.ipc += 0x01000000u; uint32_t c_ = acc_take();
    if ((a & 0xf00000u) == 0x100000u) return (uint16_t)(NEO.ram[a & 0xffff] << 8 | NEO.ram[(a & 0xffff) + 1]);
    T0();
    if (IO(a)) { access_time(c_); READ_HOOK(); }
    uint16_t v = nhw_r16(a); DUMP(0, a, v, 2);
    if (IO(a)) { rearm_io(); T1(tk_io, n_io); } else T1(tk_bus, n_bus);
    return v;
}
/* tools/recomp/nat_hand.h 0xc11d94, the BIOS's wait for the calendar's TP (some 3000 passes a frame at boot): each pass
 * kicks the watchdog with D0's low byte (0x300001, the pass's start plus 8) and reads 0x320001 (the start plus 28),
 * 66 cycles. With h the count at a pass's start (over the check point's span, 80) and v the byte just read there,
 * the passes after it read v again while nothing that makes that byte changes: the cabinet's bits (no checker's port
 * or read check; the host's controls before nat_read_until) and the calendar's (before upd4990a_bits_until), and
 * they are taken out in one step while the count still covers the span at each start and the next poll stays where
 * it is (nhw_irq_at the interrupts' poll, which every kick leaves earlier than the watchdog's). Left as the last of
 * them leaves it: the watchdog at its kick, R's access fields and nhw_cyc / nhw_seen at its read (the dump: each
 * pass's two accesses). Returns the passes taken out (0: none), for the caller's count. */
uint64_t nat_read_until = ~0ull;   /* host (nathost.c): its controls' next change, at or after this cycle */
int nat_read_until_ok;
uint64_t nat_tp_passes;            /* the passes taken out (the host's report) */
uint32_t nat_tp_skip(int32_t h, uint32_t v) {
#ifdef NAT_FRAMEDUMP
    if (nat_read_hook && !nat_read_until_ok) return 0;
#endif
    if (h <= 80 || NEO.port || nhw_read_check) return 0;
    uint64_t irq = R.cyc_base + R.irq_at;
    if (nhw_irq_at != irq || nhw_h.irq_t != irq) return 0;
    uint64_t st = R.cyc_base + (uint32_t)(R.irq_at - (uint32_t)h);   /* the first pass's start */
    if (irq > st + 8 + NHW_WATCHDOG_SLICE + 1) return 0;
    uint64_t u = upd4990a_bits_until();
#ifdef NAT_FRAMEDUMP
    if (nat_read_hook && nat_read_until < u) u = nat_read_until;
#endif
    if (u <= st + 28) return 0;
    uint64_t k = (u - st - 29) / 66 + 1, kl = (uint32_t)(h - 81) / 66u + 1;   /* reads before u, starts over 80 */
    if (k > kl) k = kl;
#ifdef NAT_FRAMEDUMP
    for (uint64_t j = 0; j < k; j++) { DUMP(1, 0x300001u, v, 1); DUMP(0, 0x320001u, v, 1); }
#else
    (void)v;
#endif
    int32_t hl = h - (int32_t)(66 * (k - 1));
    R.ileft = hl; R.ipc = 0xc11d94u; R.left = hl - 56;
    nhw_watchdog_w(R.cyc_base + (uint32_t)(R.irq_at - (uint32_t)hl) + 8); m68k_set_irq_at(nhw_irq_at);
    R.ileft = hl - 20; R.ipc = 0x01c11d9cu; nat_acc = 0; R.left = hl - 56;
    nhw_cyc = nhw_seen = m68k_istart() + 8;
    nat_tp_passes += k;
    return (uint32_t)k;
}
void mw8(uint32_t a, uint8_t v) {
    a &= 0xffffff; R.ipc += 0x01000000u; uint32_t c_ = acc_take();
    if ((a & 0xf00000u) == 0x100000u) { NEO.ram[a & 0xffff] = v; return; }
    T0();
    if (IO(a)) access_time(c_);
    DUMP(1, a, v, 1); nhw_w8(a, v);
    if (IO(a)) { rearm_io(); T1(tk_io, n_io); } else T1(tk_bus, n_bus);
}
void mw16(uint32_t a, uint16_t v) {
    a &= 0xfffffe; R.ipc += 0x01000000u; uint32_t c_ = acc_take();
    if ((a & 0xf00000u) == 0x100000u) { NEO.ram[a & 0xffff] = (uint8_t)(v >> 8); NEO.ram[(a & 0xffff) + 1] = (uint8_t)v; return; }
    T0();
    if (IO(a)) access_time(c_);
    DUMP(1, a, v, 2); nhw_w16(a, v);
    if (IO(a)) { rearm_io(); T1(tk_io, n_io); } else T1(tk_bus, n_bus);
}
#ifdef M68K_BUS32
uint32_t mr32(uint32_t a) { uint32_t h = mr16(a); return h << 16 | mr16(a + 2); }
void mw32(uint32_t a, uint32_t v) { mw16(a, (uint16_t)(v >> 16)); mw16(a + 2, (uint16_t)v); }
#endif

/* MAME's unmapped_r: the word on the bus, the prefetched next instruction (kof98: clr.b $3a000f) */
static uint16_t unmapped(uint32_t a) {
    (void)a; uint32_t pc = R.ipc & 0xffffffu;
    return nhw_code_word(pc + m68k_insn_length(pc));
}

static int pending;                     /* the level nhw_irq_take gave at the last poll that stops (1, 2 or 3) */
#ifdef NAT_POLLSTAT
/* host diagnostic (tools/check_native.sh NATIVE_POLLSTAT=1): the polls by why the poll was armed there (nhw.c rearm:
 * 0 an interrupt to take at once, 1 the frame end with IRQ1 pending, 2 the next IRQ1 raise, 3 the next IRQ2 timer or
 * DPV reload) and what they did (taken, not taken), on stderr at the end */
#include <stdio.h>
extern int nhw_rearm_why, nhw_poll_cls;
static uint64_t ps_n[4][2], ps_early, ps_c[4][4];
__attribute__((destructor)) static void ps_dump(void) {
    static const char *w[4] = {"at once", "frame end", "IRQ1 raise", "IRQ2 timer/DPV"};
    for (int k = 0; k < 4; k++) fprintf(stderr, "pollstat %-15s taken %llu not %llu\n", w[k], (unsigned long long)ps_n[k][1], (unsigned long long)ps_n[k][0]);
    fprintf(stderr, "pollstat before nhw_irq_at %llu\n", (unsigned long long)ps_early);
    { extern uint64_t nhw_i2u_n, nhw_i2u_adv, nhw_i2u_early;
      fprintf(stderr, "pollstat irq2_until %llu calls, %llu advances, %llu of them 3+ cycles before the next IRQ2 or DPV expiry\n",
          (unsigned long long)nhw_i2u_n, (unsigned long long)nhw_i2u_adv, (unsigned long long)nhw_i2u_early); }
    for (int k = 0; k < 4; k++) fprintf(stderr, "pollstat %-15s not taken: masked %llu, raised after the check %llu, nothing raised %llu\n", w[k],
        (unsigned long long)ps_c[k][1], (unsigned long long)ps_c[k][2], (unsigned long long)ps_c[k][3]);
}
#endif
int recomp_irq_poll(uint32_t pc) {
    T0();
    nhw_cyc = nhw_seen = m68k_cycles();
#ifdef NAT_POLLSTAT
    int why_ = nhw_rearm_why;
    if (nhw_cyc < nhw_irq_at) ps_early++;
#endif
    if (nhw_cyc >= nhw_irq_at) {
        int r = nhw_irq_take((R.sys >> 8) & 7, R.ipc & 0xffffffu, m68k_istart());
#ifdef NAT_POLLSTAT
        ps_n[why_ & 3][r == 1 || r == 2]++; if (r == 0) ps_c[why_ & 3][nhw_poll_cls & 3]++;
#endif
        if (r == 1 || r == 2) { pending = r; T1(tk_poll, n_poll); return 1; }
        if (r == 3) { pending = 3; NEO.want_reset = 1; T1(tk_poll, n_poll); return 1; }
    }
    m68k_mark_start(pc); rearm_at(1);
    T1(tk_poll, n_poll);
    return 0;
}
#if defined(N64) && defined(NAT_OVL)
/* the native code's overlays (tools/native68k.py --ovl-dir, native_rt.h nat_ovl_*): group g of the cartridge's novl.bin
 * (tools/link_cpu_overlays.py, linked at its window; 'KOVZ', tools/asset_blocks.c ovl: each group compressed on its
 * own with libdragon's level 2) read by PI DMA into its windows and decoded there, as kof_main.c recomp_ovl_call.
 * KOF NATOVL lines every 300 interrupts: the loads, their bytes (decoded) and time, the most loads and the most
 * time in one interrupt. */
#include <n64sys.h>
#include <dma.h>
#include <dragonfs.h>
#include <debug.h>
#include <malloc.h>
#include <stdlib.h>
#include "nat_ovl_cfg.h"
uint8_t nat_ovl_windows[NAT_OVL_WINDOWS * NAT_OVL_WINDOW_BYTES] __attribute__((aligned(16)));
#ifdef NAT_ZPROF   /* (here: the overlay build, N64 only) */
/* sampling profile of kof98-native.z64 (diagnostic build, make NAT_ZPROF=from,to): a COUNT timer interrupt every
 * 50 us records where the VR4300 was (EPC) in 32-byte buckets of KSEG0's first 2.5 MB (the text) and of the overlay
 * windows (176 KB of counters: a bigger table leaves the sprite cache too little memory), while NEO frames
 * [from, to) run, outside the frame callback (kof_main's video); printed at frame `to` as "KOF ZPROF addr n" */
#include <n64sys.h>
#include <debug.h>
#include <timer.h>
/* NAT_ZPROF_SHIFT=6 (make NAT_ZPROF_SHIFT=6): 64-byte buckets, half the counters, for a build whose sprite cache
 * runs short with 32 */
#ifndef NAT_ZPROF_SHIFT
#define NAT_ZPROF_SHIFT 5
#endif
#define ZP_SH NAT_ZPROF_SHIFT
#define ZP_TEXT 0x280000u
#define ZP_WIN (NAT_OVL_WINDOWS * NAT_OVL_WINDOW_BYTES)
static uint16_t zp_text[ZP_TEXT >> ZP_SH], zp_win[ZP_WIN >> ZP_SH];
static uint32_t zp_total, zp_out, zp_frames; static volatile int zp_on, zp_in_cb;
static void zp_tick(int ovfl) {
    (void)ovfl;
    if (!zp_on || zp_in_cb) return;
    uint32_t e = (uint32_t)C0_EPC(), w = e - (uint32_t)(uintptr_t)nat_ovl_windows;
    zp_total++;
    uint16_t *c = e - 0x80000000u < ZP_TEXT ? &zp_text[(e - 0x80000000u) >> ZP_SH] : w < ZP_WIN ? &zp_win[w >> ZP_SH] : 0;
    if (c && *c != 0xffff) (*c)++; else zp_out++;
}
static void (*zp_cb)(struct neo_hw *);
static void zp_frame(struct neo_hw *hw) {
    static const uint32_t r[2] = {NAT_ZPROF};
    zp_in_cb = 1; zp_cb(hw); zp_in_cb = 0;
    if (++zp_frames == r[0]) { timer_init(); new_timer(TICKS_FROM_US(50), TF_CONTINUOUS, zp_tick); zp_on = 1; }
    if (zp_frames == r[1]) {
        zp_on = 0;
        debugf("KOF ZPROFSTART us=50 frames=%lu total=%lu out=%lu bucket=%u\n", (unsigned long)(r[1] - r[0]),
               (unsigned long)zp_total, (unsigned long)zp_out, 1u << ZP_SH);
        for (uint32_t i = 0; i < (ZP_TEXT >> ZP_SH); i++)
            if (zp_text[i]) debugf("KOF ZPROF %08lx %u\n", (unsigned long)(0x80000000u + (i << ZP_SH)), zp_text[i]);
        for (uint32_t i = 0; i < (ZP_WIN >> ZP_SH); i++)
            if (zp_win[i]) debugf("KOF ZPROF %08lx %u\n", (unsigned long)((uintptr_t)nat_ovl_windows + (i << ZP_SH)), zp_win[i]);
        debugf("KOF ZPROFEND\n");
    }
}
#endif
static uint32_t ovl_cart, ovl_count, *ovl_tab;   /* per group: offset, bytes, window | stored bytes << 8 */
extern uint8_t nat_ovl_win[], nat_ovl_span[];    /* the generated main file's (tools/recomp/native_rt.h) */
extern const int nat_ovl_ngroups;
static uint32_t ovl_n, ovl_bytes, ovl_ticks, ovl_frame, ovl_frame_max, ovl_fticks, ovl_fticks_max;
/* novl.bin's format (Makefile NAT_OVL_LEVEL, tools/asset_blocks.c ovl): its magic and the in-place decoder of its
 * compressed groups (libdragon's, as asset_load's for that level); with level 0 every group is as it is */
#ifndef NAT_OVL_LEVEL
#define NAT_OVL_LEVEL 2
#endif
#if NAT_OVL_LEVEL == 2
#define NAT_OVL_MAGIC "KOVZ"
#define NAT_OVL_DECODE decompress_aplib_full_inplace
#elif NAT_OVL_LEVEL == 1
#define NAT_OVL_MAGIC "KOV1"
#define NAT_OVL_DECODE decompress_lz4_full_inplace
#else
#define NAT_OVL_MAGIC "KOV0"
#endif
#ifdef NAT_OVL_DECODE
extern int NAT_OVL_DECODE(const uint8_t *in, size_t cmp_size, uint8_t *out, size_t size);
#endif
static void ovl_init(void) {
    uint32_t h[4] __attribute__((aligned(16)));
    ovl_cart = dfs_rom_addr("novl.bin");
    if (!ovl_cart) { debugf("KOF NATOVL no novl.bin\n"); abort(); }
    data_cache_hit_writeback_invalidate(h, sizeof h);
    dma_read(h, ovl_cart, sizeof h);
    ovl_count = h[1];
    if (memcmp(h, NAT_OVL_MAGIC, 4) || h[2] != NAT_OVL_WINDOWS || h[3] != NAT_OVL_WINDOW_BYTES) { debugf("KOF NATOVL bad novl.bin\n"); abort(); }
    ovl_tab = memalign(16, (12 * ovl_count + 15) & ~15u);
    data_cache_hit_writeback_invalidate(ovl_tab, 12 * ovl_count);
    dma_read(ovl_tab, ovl_cart + 16, 12 * ovl_count);
    if ((int)ovl_count != nat_ovl_ngroups) { debugf("KOF NATOVL novl.bin has %lu groups\n", (unsigned long)ovl_count); abort(); }
    /* the window each group was linked at, and the windows it takes (tools/link_cpu_overlays.py --window-bytes) */
    for (uint32_t g = 0; g < ovl_count; g++) {
        nat_ovl_win[g] = (uint8_t)(ovl_tab[3 * g + 2] & 0xff);
        nat_ovl_span[g] = (uint8_t)((ovl_tab[3 * g + 1] + NAT_OVL_WINDOW_BYTES - 1) / NAT_OVL_WINDOW_BYTES);
    }
    debugf("KOF NATOVL groups=%lu windows=%d x %d\n", (unsigned long)ovl_count, NAT_OVL_WINDOWS, NAT_OVL_WINDOW_BYTES);
}
void *nat_ovl_fetch(int g, int w) {
    uint32_t t0 = TICKS_READ();
    uint32_t off = ovl_tab[3 * g], n = ovl_tab[3 * g + 1], stored = ovl_tab[3 * g + 2] >> 8;
    uint8_t *win = nat_ovl_windows + (uint32_t)w * NAT_OVL_WINDOW_BYTES;
    if ((int)(ovl_tab[3 * g + 2] & 0xff) != w) { debugf("KOF NATOVL group %d: window %lu, not %d\n", g, (unsigned long)(ovl_tab[3 * g + 2] & 0xff), w); abort(); }
    if (stored == n) {
        data_cache_hit_writeback_invalidate(win, n);
        dma_read(win, ovl_cart + off, n);
    } else {
#ifndef NAT_OVL_DECODE
        debugf("KOF NATOVL group %d: stored in %lu bytes\n", g, (unsigned long)stored); abort();
#else
        /* read to the end of the windows the group takes (room) and decoded in place behind the PI DMA; the PI
         * address as in recomp_ovl_call, whole 8-byte words (the file pads each group to 16 bytes) */
        uint32_t room = (n + NAT_OVL_WINDOW_BYTES - 1) / NAT_OVL_WINDOW_BYTES * NAT_OVL_WINDOW_BYTES;
        uint32_t at = (room - stored) & ~7u;
        data_cache_hit_writeback_invalidate(win, room);
        dma_read_async(win + at, (ovl_cart + off) & 0x1FFFFFFFu, (stored + 7) & ~7u);
        int got = NAT_OVL_DECODE(win + at, stored, win, n);
        dma_wait();
        if (got != (int)n) { debugf("KOF NATOVL group %d: decoded %d bytes, not %lu\n", g, got, (unsigned long)n); abort(); }
        data_cache_hit_writeback_invalidate(win, room);
#endif
    }
    inst_cache_hit_invalidate(win, n);
    uint32_t t = TICKS_READ() - t0;
    ovl_n++; ovl_frame++; ovl_bytes += n; ovl_ticks += t; ovl_fticks += t;
    return win;
}
static void ovl_stats(void) {
    if (ovl_frame > ovl_frame_max) ovl_frame_max = ovl_frame;
    if (ovl_fticks > ovl_fticks_max) ovl_fticks_max = ovl_fticks;
    ovl_frame = ovl_fticks = 0;
    if (nat_irq_n % 300 == 299) {
        debugf("KOF NATOVL irqs=%d loads=%lu kb=%lu us=%lu max_per_irq=%lu max_us_per_irq=%lu\n", nat_irq_n + 1, (unsigned long)ovl_n,
               (unsigned long)(ovl_bytes >> 10), (unsigned long)TICKS_TO_US(ovl_ticks), (unsigned long)ovl_frame_max,
               (unsigned long)TICKS_TO_US(ovl_fticks_max));
        ovl_n = ovl_bytes = ovl_ticks = ovl_frame_max = ovl_fticks_max = 0;
    }
}
#endif
/* IRQ1 or IRQ2 (pending: the level) at pc: the exception (nhw_cyc already has its 44 cycles and the VPA wait), then
 * the autovector's handler (level n: vector 24 + n, 0x64 / 0x68). nat_irq_n counts IRQ1 only, as the captures'
 * interrupts (their breakpoint is the IRQ1 handler's entry) */
static uint32_t take_irq(uint32_t pc) {
    int lvl = pending;
    pending = 0;
    uint64_t t = nhw_cyc;
    uint32_t old = get_sr();
    set_sr((old & 0x1f) | 0x2000 | (uint32_t)lvl << 8);
    push32(pc); push16((uint16_t)old);
    uint32_t v = mr32((24 + lvl) * 4) & 0xffffff;
    m68k_set_cycles(t); m68k_mark_start(v); rearm();
    if (lvl != 1) return v;
    nat_irq_n++;
    if (nat_irq_hook) nat_irq_hook(nat_irq_n);
#if defined(N64) && defined(NAT_OVL)
    ovl_stats();
#endif
#if defined(N64) && defined(NAT_HWSTATS)
    if (nat_irq_n % 300 == 299) {
        debugf("KOF NATHW irqs=%d us_per_frame: io=%lu bus=%lu poll=%lu (all %lu) per_frame: io=%lu bus=%lu poll=%lu\n", nat_irq_n + 1,
               (unsigned long)TICKS_TO_US(tk_io / 300), (unsigned long)TICKS_TO_US(tk_bus / 300), (unsigned long)TICKS_TO_US(tk_poll / 300),
               (unsigned long)TICKS_TO_US((tk_io + tk_bus + tk_poll) / 300), (unsigned long)(n_io / 300), (unsigned long)(n_bus / 300), (unsigned long)(n_poll / 300));
        debugf("KOF NATEX irqs=%d per_frame: exact_runs=%lu exact_insns=%lu interp_calls=%lu page_fetches=%lu\n", nat_irq_n + 1,
               (unsigned long)((nat_exact_runs - ex0[0]) / 300), (unsigned long)((nat_exact_insns - ex0[1]) / 300),
               (unsigned long)((nat_calls_interp - ex0[2]) / 300), (unsigned long)((NEO.page_fetches - ex0[3]) / 300));
        ex0[0] = nat_exact_runs; ex0[1] = nat_exact_insns; ex0[2] = nat_calls_interp; ex0[3] = NEO.page_fetches;
        tk_io = tk_bus = tk_poll = 0; n_io = n_bus = n_poll = 0;
    }
#endif
    return v;
}
/* the watchdog's reset: SR 0x2700, SSP and PC from the BIOS's vectors (nhw reset the system latch) */
static uint32_t reset(void) {
    pending = 0; NEO.want_reset = 0;
    uint64_t t = nhw_cyc;
    set_sr(0x2700);
    R.a[7] = mr32(0); uint32_t pc = mr32(4) & 0xffffff;
    m68k_set_cycles(t); m68k_mark_start(pc); rearm();
    return pc;
}
/* the power-on reset, then the program; never returns (nhw_init already ran) */
void kof98_native_reset(void) {
    nhw_unmapped = unmapped;
    memset(&R, 0, sizeof R);
    R.sys = 0x2700;
    R.a[7] = mr32(0); uint32_t pc = mr32(4) & 0xffffff;
    m68k_set_cycles(nhw_cyc); m68k_mark_start(pc); rearm();
    nat_irq_cb = take_irq; nat_reset_cb = reset;
#if defined(N64) && defined(NAT_OVL)
    ovl_init();
#endif
#if defined(N64) && defined(NAT_HWSTATS)
    if (NEO.frame_end) { frame_cb = NEO.frame_end; NEO.frame_end = frame_timed; }
#endif
#if defined(N64) && defined(NAT_OVL) && defined(NAT_ZPROF)
    if (NEO.frame_end) { zp_cb = NEO.frame_end; NEO.frame_end = zp_frame; }
#endif
    nat_run(pc);
}
