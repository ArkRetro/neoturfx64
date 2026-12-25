/* nhw.c: the Neo Geo hardware for the native game (nhw.h; GAME_KOF98: kof98's cartridge protection; docs/PLAN_NATIVO.md, phase N2). Owner: lane B.
 *
 * neo_hw.c's decoding (MAME 0.264 neogeo.cpp, neogeo_v.cpp, neogeo_spr.cpp, machine mv1_fixed, kof98) with the
 * time taken from nhw_cyc (68000 cycles since power-on, kept by the native code) in place of the recompiler's
 * microcode tables and without timeslices: the IRQ1 raise, the auto-animation tick and the frame boundaries are
 * on the power-on grid of 202752-cycle frames as in neo_hw.c. MAME's scheduler is still what decides three
 * things the 68000 sees, so neo_sched.c (a model of its event order, run up to a cycle on demand, not a CPU
 * executor) is called where neo_hw.c calls it: the IRQ1 raise one cycle early (sched_vbl), when the sound
 * reply written by the Z80 side (snd_proto, as tools/recomp/hwproto.c) becomes visible, and the uPD4990A's
 * slice aborts. The state is neo_hw.h's neo_hw_t (NEO), so nram.h's work RAM and lane B's
 * renderer (frame_end, wlog, snapshots) are the same as with neo_hw.c; this file replaces neo_hw.c (and
 * neo_sched.c) in the native build. */
#include <string.h>
#include "nhw.h"
#include "feed_poll.h"
#include "../neo/neo_hw.h"
#include "../neo/neo_sched.h"
#include "../neo/upd4990a.h"
#include "../audio/snd_proto.h"

neo_hw_t NEO;
uint64_t nhw_cyc, nhw_seen, nhw_irq_at;
uint16_t (*nhw_unmapped)(uint32_t a);
uint32_t nhw_poll_ticks;
#ifdef N64
#include <n64sys.h>
#define POLL_T0() uint32_t pt0_ = TICKS_READ(), cb0_ = cb_ticks
#define POLL_T1() (nhw_poll_ticks += TICKS_READ() - pt0_ - (cb_ticks - cb0_))
#else
#define POLL_T0()
#define POLL_T1()
#endif
static uint32_t cb_ticks;               /* the frame callback's ticks (nhw_poll_ticks leaves them out) */

#define VBL_AT 29u                      /* neo_hw.c: line 240 + 58 master ticks, rounded by MAME's scheduler */
#define AA_AT (16u * NEO_LINE_CYCLES)   /* line 256 (NEOGEO_VSSTART) */
#define WATCHDOG_SLICE NHW_WATCHDOG_SLICE
#define RESET_CYCLES 34u                /* m68000 state_reset microcode */
#define FRAME NEO_FRAME_CYCLES

static uint32_t prom_size;
static nhw_inputs_t in;
static unsigned mask = 7;               /* the 68000's interrupt mask as last given (nhw_mask_changed) */

static void unmod(uint32_t x) { if (!NEO.unmodelled) NEO.unmodelled = x; }
/* the display position interrupt (IRQ2, neogeo.cpp 0.264 adjust_display_position_interrupt_timer and the rest;
 * docs/CPU.md "IRQ2"): the counter as written to 0x3c0008/0x3c000a; the timer, its DPV reload and their raises are
 * the scheduler's (neo_sched.c T_IRQ2: where the 68000 stands when it fires); pending2 / pend2_at as IRQ1's */
static uint32_t d_counter;
static uint8_t pending2; static uint64_t pend2_at;
static void irq2_take_raises(void) {   /* the raises the scheduler made so far, in order */
    uint64_t at;
    while (sched_irq2_raise(&at)) if (!pending2) { pending2 = 1; pend2_at = at; }
}
#ifdef NAT_POLLSTAT
#include <stdio.h>
#include <stdlib.h>
uint64_t nhw_i2u_n, nhw_i2u_adv, nhw_i2u_early;
#endif
/* the scheduler to t (the 68000's last bus-access end) when IRQ2 is in use, for the raises up to there. None can be
 * there while none is queued and t + 2 < sched_irq2_next(): the slices the scheduler runs with the 68000 at t end
 * before t + 1 (ns_pos: a slice runs only when the 68000 ends it by t), so they reach no expiry of the IRQ2 timer or
 * of the DPV reload (next: the first cycle at or past one), and nothing else arms that timer (a 68000 write to it
 * advances the scheduler itself); the scheduler's result does not depend on where it is advanced (nsched.c:
 * the base from the 68000's position, ns_pos), so it is then left for the next access that needs it. Host
 * (NAT_POLLSTAT): advanced all the same, and stopped if a raise came */
static void irq2_until(uint64_t t) {
#ifdef NAT_POLLSTAT
    nhw_i2u_n++;
#endif
    if (!sched_irq2_busy()) return;
    if (!sched_irq2_waiting() && t + 2 < sched_irq2_next()) {
#ifdef NAT_POLLSTAT
        nhw_i2u_early++;
        sched_advance(t);
        if (sched_irq2_waiting()) { fprintf(stderr, "irq2_until: a raise before sched_irq2_next\n"); abort(); }
#endif
        return;
    }
#ifdef NAT_POLLSTAT
    nhw_i2u_adv++;
#endif
    sched_advance(t); irq2_take_raises();
}
uint32_t nhw_unmodelled(void) { return NEO.unmodelled; }
uint32_t nhw_bank(void) { return NEO.bank_base; }
bool nhw_bios_vectors(void) { return !(NEO.latch & 2); }
void nhw_set_inputs(const nhw_inputs_t *i) { in = *i; }
const nhw_inputs_t *nhw_inputs(void) { return &in; }   /* (P2's cartridge, src/native/p1_n64.c) */

/* ---- time ---- */
#ifdef NAT_POLLSTAT
int nhw_rearm_why, nhw_poll_cls;
#endif
/* the next interrupt event for the native code: the watchdog, a pending IRQ1 or IRQ3 the mask lets through
 * (at once), else the next IRQ1 raise; with IRQ1 pending under the mask, the next frame end (frame_at), so that
 * code running with the mask up and no hardware access (the BIOS's tests) still hands each frame over at its
 * poll and not all of them at its next access (the poll only runs raise_until and frames_until, which every
 * access runs first anyway: nothing the 68000 sees changes) */
static void rearm(void) {
    uint64_t t = (NEO.vbl_pending && mask < 1) || (NEO.irq3_pending && mask < 3) || (pending2 && mask < 2) ? 0
               : NEO.vbl_pending ? nhw_h.frame_at : NEO.next_vbl;
    /* IRQ2: the first cycle its timer or the DPV reload can fire (a poll there takes the raise) */
#ifdef NAT_POLLSTAT   /* host diagnostic (tools/check_native.sh NATIVE_POLLSTAT=1): why the next poll is where it is */
    nhw_rearm_why = !t ? 0 : NEO.vbl_pending ? 1 : 2;
#endif
    if (t && !pending2 && (NEO.irq2ctrl & 0x50)) { uint64_t t2 = sched_irq2_next(); if (t2 < t) {
        t = t2;
#ifdef NAT_POLLSTAT
        nhw_rearm_why = 3;
#endif
    } }
    nhw_h.irq_t = t;
    nhw_irq_at = t < nhw_h.watchdog_at ? t : nhw_h.watchdog_at;
}
static void raise_until(uint64_t t) {   /* neo_hw.c raise_until on the power-on count */
    while (NEO.next_vbl <= t) {
        /* the 68000's count when MAME's timer raises IRQ1: VBL_AT, or one less when a slice ended in the cycle
         * before (neo_sched.h) */
        uint64_t at = sched_vbl(NEO.next_vbl - VBL_AT);
        if (NEO.vbl_early) at = NEO.next_vbl - (NEO.vbl_early(NEO.next_vbl / FRAME) != 0);
        if (!NEO.vbl_pending) {
            NEO.vbl_pending = 1; NEO.pend_at = at; NEO.pend_early = at + 1 == NEO.next_vbl;
            NEO.pend_frame = NEO.next_vbl / FRAME;
        }
        NEO.next_vbl += FRAME;
    }
}
static void aa_until(uint64_t t) {      /* neosprite auto_animation_timer_callback */
    while (NEO.next_aa <= t) {
        if (NEO.aa_frame == 0) { NEO.aa_frame = NEO.aa_speed; NEO.aa_counter++; }
        else NEO.aa_frame--;
        NEO.next_aa += FRAME;
    }
}
/* abs % FRAME without a 64-bit division: from a frame start at or before the last one asked for (the cycles asked
 * for only go forward, but for the watchdog's reset, which does not move nhw_cyc back either) */
static uint64_t vbase;
static inline uint32_t in_frame(uint64_t abs) {
    if (abs < vbase) vbase = abs - abs % FRAME;
    while (abs - vbase >= FRAME) vbase += FRAME;
    return (uint32_t)(abs - vbase);
}
static int vpos(uint64_t abs) { return (int)((240u + in_frame(abs) / NEO_LINE_CYCLES) % 264u); }

/* ---- frames for the renderer (neo_hw.c snapshot / frames_until / wlog) ---- */
/* what every VRAM or palette write reads, in two data cache lines (in NEO they are far apart): nhw.h nhw_hot_t
 * (NEO.nw is set from H.nw for the frame callback; NEO's VRAM address, modulo and watchdog_at are not used) */
nhw_hot_t nhw_h __attribute__((aligned(16))) = {.frame_at = FRAME, .watchdog_at = ~0ull};
#define H nhw_h
#define frame_at H.frame_at
/* the next frame's start state: the frame's VRAM writes, in order, on the previous one (the renderer applies the
 * same writes to it, and undoes them only to apply them again: kof_main.c), or all of VRAM when the log is off or
 * lost writes; the palette's 64-word blocks written (neo_hw.c snapshot) */
static bool vram_inplace;   /* nhw_frame_vram_inplace */
/* While the frame runs, an entry's line field holds its time instead: (cycle - frame start) / 16, 0-12671
 * (nhw.h NHW_LOG_TIME). log_lines makes them lines, once, for whoever reads the log: the frame's line
 * k = cycles / 768 = (cycles / 16) / 48, and lspc_write_t's line is v = (240 + k) % 264 as -24..-1 for v >= 240,
 * which is k - 24 for k = 0-263. */
static bool lines_done;
static void log_lines(void) {
#ifdef NHW_LIVE
    return;   /* (the entries hold lines already: NHW_LOG_STAMP) */
#endif
    if (lines_done) return;
    lines_done = true;
    /* the times only grow along the log (the 68000's accesses in order): the line steps on at each 48 without a
     * division; a time before the current line's start (none expected) gets the division */
    int l = -24; unsigned lo = 0, hi = 48;
    for (lspc_write_t *w = H.wlog, *e = w + H.nw; w < e; w++) {
        unsigned t = (uint16_t)w->line;
        if (t < lo) { w->line = (int16_t)((int)(t / 48u) - 24); continue; }
        while (t >= hi) { l++; lo = hi; hi += 48; }
        w->line = (int16_t)l;
    }
}
static void snapshot(void) {
#ifdef NHW_LIVE
    if (1) ;   /* live VRAM: the renderer reads NEO.vram itself */
#else
    if (vram_inplace) ;
#endif   /* no VRAM snapshot: nhw_frame_state gives the frame's start from NEO.vram itself */
    else if (!H.wmax || NEO.wlost) memcpy(NEO.snap_vram, NEO.vram, sizeof NEO.snap_vram);
    else
        for (const lspc_write_t *w = H.wlog, *e = w + H.nw; w < e; w++)
            if (w->kind == LSPC_W_VRAM && w->addr < 0x8800) NEO.snap_vram[w->addr] = w->data;
    for (unsigned b = 0; b < sizeof NEO.dirty_pal; b++)
        if (NEO.dirty_pal[b]) { NEO.dirty_pal[b] = 0; memcpy(NEO.snap_pal + 64 * b, NEO.pal + 64 * b, 128); }
    NEO.snap_aa_counter = NEO.aa_counter; NEO.snap_aa_disabled = NEO.aa_disabled;
    NEO.snap_fix = (NEO.latch >> 5) & 1; NEO.snap_latch = NEO.latch;
}
#ifdef NHW_WSTAT
#include <debug.h>
/* make NHW_WSTAT=1 (diagnostic): the write log's makeup, every 60 frames (KOF WSTAT): VRAM writes before the first
 * visible line (not to the fix map / to it), on the visible lines; by area (SCB1, fix map, 0x7500-0x7fff, SCB2, SCB3,
 * SCB4, the rest); runs (a write whose 16-byte line of NEO.vram differs from the previous VRAM write's); the
 * address steps (+1, +0x200 within an area, other); palette and other entries. Only what the log holds: in place,
 * the writes before the first visible line outside the fix map have no entry (nhw.h pre_lim) */
static uint32_t ws[16], ws_frames;
static void wstat(void) {
    unsigned prev = ~0u;
    for (const lspc_write_t *w = H.wlog, *e = w + H.nw; w < e; w++) {
        if (w->kind != LSPC_W_VRAM) { ws[w->kind == LSPC_W_PALETTE ? 13 : 14]++; continue; }
        int l = (int)((uint16_t)w->line / 48u) - 24; unsigned a = w->addr;
        if (l >= LSPC_FIRST_LINE) ws[2]++; else if (NHW_UNDO_BEFORE_FIRST_LINE(a)) ws[1]++; else ws[0]++;
        ws[a < 0x7000 ? 3 : a < 0x7500 ? 4 : a < 0x8000 ? 5 : a < 0x8200 ? 6 : a < 0x8400 ? 7 : a < 0x8600 ? 8 : 9]++;
        if ((a >> 3) != (prev >> 3)) ws[10]++;
        if (a == prev + 1) ws[11]++; else if (a == prev + 0x200) ws[12]++; else ws[15]++;
        prev = a;
    }
    if (++ws_frames == 60) {
        debugf("KOF WSTAT frame=%llu pre=%lu pre_fix=%lu vis=%lu scb1=%lu fix=%lu mid=%lu scb2=%lu scb3=%lu scb4=%lu rest=%lu "
               "runs=%lu step1=%lu step200=%lu step_other=%lu pal=%lu other=%lu\n", (unsigned long long)NEO.frame_no,
               (unsigned long)ws[0], (unsigned long)ws[1], (unsigned long)ws[2], (unsigned long)ws[3], (unsigned long)ws[4],
               (unsigned long)ws[5], (unsigned long)ws[6], (unsigned long)ws[7], (unsigned long)ws[8], (unsigned long)ws[9],
               (unsigned long)ws[10], (unsigned long)ws[11], (unsigned long)ws[12], (unsigned long)ws[15], (unsigned long)ws[13],
               (unsigned long)ws[14]);
        memset(ws, 0, sizeof ws); ws_frames = 0;
    }
}
#endif
static __attribute__((noinline)) void frames_end(uint64_t abs) {
    while (frame_at <= abs) {
        aa_until(frame_at);
        NEO.nw = H.nw;
#ifdef NHW_WSTAT
        if (vram_inplace && H.wmax && !NEO.wlost) wstat();
#endif
        if (!vram_inplace) log_lines();   /* (in place: nhw_frame_state, only for the pictures built) */
#ifdef N64
        uint32_t c0 = TICKS_READ();
        if (NEO.frame_end) NEO.frame_end(&NEO);
        cb_ticks += TICKS_READ() - c0;
#else
        if (NEO.frame_end) NEO.frame_end(&NEO);
#endif
        snapshot();
        NEO.frame_no++; NEO.nw = H.nw = 0; H.pre_w = 0; H.has_v = 0; NEO.wlost = 0; lines_done = false;
#ifdef NHW_LIVE
        { extern void nhw_live_frame(void); nhw_live_frame(); }
#endif
        frame_at += FRAME;
    }
}
static inline void frames_until(uint64_t abs) { if (frame_at <= abs) frames_end(abs); }
void nhw_frame_vram_inplace(bool on) { vram_inplace = on; H.pre_lim = on ? 15 : 0; }
#ifdef NHW_FS_PROF
uint32_t nhw_fs_ticks[2];   /* make KOF_SLOW_US=N: nhw_frame_state's log_lines and undo, the last built picture's */
#endif
int nhw_other_lo, nhw_other_hi;
#if !defined(N64) && !defined(NHW_LSPC)
lspc_vw_t lspc_wpool[LSPC_WPOOL];   /* (the host checks link no lspc.c; NHW_LSPC: nathost NAT_PICS links it) */
#endif
#ifdef NHW_LIVE
void nhw_frame_state(lspc_state_t *st) {   /* the VRAM as it is now, the logged SCB3 writes undone (lspc applies them) */
    if (H.has_v)   /* (a palette rewrite fills the log with entries this loop has nothing to do with) */
        for (int i = (int)H.nw - 1; i >= 0; i--) if (H.wlog[i].kind == LSPC_W_VRAM) NEO.vram[H.wlog[i].addr] = H.wlog[i].old;
    st->vram = NEO.vram; nhw_other_lo = 0; nhw_other_hi = H.nw - 1; st->wcount_ok = 0; st->wsplit = 0;
    st->aa_counter = NEO.snap_aa_counter;
    st->aa_disabled = NEO.snap_aa_disabled; st->fix_source = NEO.snap_fix; st->follows = 0;
    st->fix_dirty = H.fix_rows; st->fix_known = 1; H.fix_rows = 0;
}
/* the beam guard (nhw.h nhw_live_vram). MAME draws line l at the start of l + 1 and parses its sprite list at the
 * start of l (neogeo_spr.cpp), so a write during line L finds lines 16..L-1 (rows 0..L-17) drawn and row L-16's
 * list parsed. The renderer has built rows 0..nhw_live_rows-1; if the word is read by a line in
 * nhw_live_rows+16..L-1, rows nhw_live_rows..L-17 are built first (nhw_band), from the VRAM before the write.
 * "Read by" (docs/ARQ_NATIVA.md step 0, tools/recomp/nat_bands.c), with the sprite's unshrunk height:
 *   - SCB1 of sprite s (0x0000-0x6fff, s = a >> 6): s's vertical span meets those lines;
 *   - SCB2 / SCB4 (0x8000-0x81ff, 0x8400-0x85ff): s or a sprite chained after it (SCB3 bit 6) meets them;
 *   - SCB3 (0x8200-0x83ff): the same, with the spans before or after the write;
 *   - fix map 0x7000-0x74ff: its row r (address & 31) covers lines 8r..8r+7;
 *   - the rest: no line (0x8600-0x87ff are the LSPC's own lists);
 *   - any word of sprite 0: every line (it fills each line's list up: lspc.c extra_items).
 * Span of s: the chain's head k (s back while SCB3 bit 6); y = 0x200 - (SCB3[k] >> 7), size = SCB3[k] & 0x3f;
 * size 0 none, >= 0x20 every line, else y..y + 16 size - 1 (mod 0x200).
 * An SCB3 write in a visible line is logged too (with the word before it): the rows from L-16 on are built with it
 * undone and taken again from the log at its line, as lspc does (list of L-16 without it, its drawing with it). */
int nhw_live_rows;
void (*nhw_band)(int rows);
extern void (*nhw_fatal)(const char *what, uint32_t a);
/* the SCB3 words written in the lines the rows not built yet were parsed in (logged, line >= nhw_live_rows + 16):
 * those lines saw other values, so a sprite whose chain walk meets one of them may be on them whatever the
 * VRAM says now (live_meets is then 1) */
static uint32_t live_d3[16];
#define LIVE_D3(k) (live_d3[(k) >> 5] >> ((k) & 31) & 1)
/* the SCB3 entries of lines before l are in the VRAM for every row whose line is l or later (its list parsed after
 * them): out of the log, the palette, latch and mode entries staying (the colour pass) */
static void live_compact(int l) {
    int k = 0;
    for (int i = 0; i < (int)H.nw; i++) if (H.wlog[i].kind != LSPC_W_VRAM || H.wlog[i].line >= l) H.wlog[k++] = H.wlog[i];
    H.nw = (uint16_t)k;
}
/* bands built by the guard in this frame; from LIVE_BANDS_LOG on, every VRAM write of a visible line that changes
 * its word is logged (line, word before it) instead of building the rows it is read by: the rows not built yet are
 * then built once, from the VRAM with the log undone, lspc taking the writes again at their lines (the log path of
 * the writes during the picture; kof_main.c live_pieces builds such a log in one pass). Each guard band costs a
 * build of its own: frames whose writes run down the picture (Pulstar 3042, 3292-3294) made 20 or more.
 * Turfmast: 0, everything logged from the start of the picture and one build: in its logic without time the only writes of
 * visible lines are IRQ2's, a chain's place and height down the picture (src/lspc.c rst_scan takes such a log in
 * one pass) */
#ifdef GAME_TURFMAST
#define LIVE_BANDS_LOG 0
#else
#define LIVE_BANDS_LOG 2
#endif
static int live_nb; static bool live_logall;
void nhw_live_frame(void) { memset(live_d3, 0, sizeof live_d3); live_nb = 0; live_logall = !LIVE_BANDS_LOG && H.wmax; }
static int live_meets(unsigned s, int l0, int l1) {    /* sprite s may be drawn on a line in l0..l1-1 */
    const uint16_t *v = NEO.vram;
    unsigned k = s;
    if (LIVE_D3(k)) return 1;
    while (k > 0 && (v[0x8200 + k] & 0x40)) { k--; if (LIVE_D3(k)) return 1; }
    unsigned c = v[0x8200 + k], size = c & 0x3f;
    if (size == 0) return 0;
    if (size >= 0x20) return 1;
    int y = (int)(0x200 - (c >> 7)) & 0x1ff, h = (int)size * 16;
    int o = (l0 - y) & 0x1ff, n = l1 - l0;
    return o < h || o + n > 0x200;
}
static int live_chain(unsigned s, int l0, int l1) {
    if (live_meets(s, l0, l1)) return 1;
    for (unsigned k = s + 1; k < 0x200 && ((NEO.vram[0x8200 + k] & 0x40) || LIVE_D3(k)); k++) if (live_meets(k, l0, l1)) return 1;
    return 0;
}
static int live_reads(unsigned a, uint16_t d, int l0, int l1) {
    /* sprite 0: the trailing entries of every line's list (MAME's list is filled up with it; lspc.c extra_items),
     * drawn whatever its size */
    if ((a < 0x7000 && a < 0x40) || (a >= 0x8000 && a < 0x8600 && !(a & 0x1ff))) return 1;
    if (a < 0x7000) return live_meets(a >> 6, l0, l1);
    if (a < 0x7500) { int f = (int)(a & 31) * 8; return f + 8 > l0 && f < l1; }
    if ((a >= 0x8000 && a < 0x8200) || (a >= 0x8400 && a < 0x8600)) return live_chain(a & 0x1ff, l0, l1);
    if (a >= 0x8200 && a < 0x8400) {
        unsigned s = a - 0x8200;
        if (live_chain(s, l0, l1)) return 1;
        uint16_t o = NEO.vram[a]; NEO.vram[a] = d; int r = live_chain(s, l0, l1); NEO.vram[a] = o; return r;
    }
    return 0;
}
#pragma push_macro("frame_at")
#undef frame_at   /* (nhw.h nhw_vram_plain_n and NHW_VRAM_RUN read h->frame_at) */
/* nhw.h nhw_vram_plain_n's k writes: the words that change stored, 4 at a time where the source and the VRAM have
 * the same place in 8 bytes (both words of memory on N64; on the host the RAM is big-endian, one word at a time) */
typedef uint64_t nhw_u64a __attribute__((may_alias));
typedef uint32_t nhw_u32a __attribute__((may_alias));
typedef uint16_t nhw_u16a __attribute__((may_alias));
static inline __attribute__((always_inline)) uint64_t nhw_ld64(const void *p) { uint64_t a; __builtin_memcpy(&a, p, 8); return a; }
/* (big-endian) the words lo..hi-1 of an 8-byte block (word 0 its high 16 bits), hi past 4 as 4. The blocks of a
 * run: NEO.vram's from its start on (nhw_vram_blk: none before it; the runs end by 0x8000), the source's in NEO
 * (the work RAM is in it, between other members: a block past its ends reads them, its words there masked out) */
#define nhw_vram_blk(d, h) ((d) - (h) >= nhw_h.vram)
static inline __attribute__((always_inline)) uint64_t nhw_wmask(unsigned lo, unsigned hi) {
    uint64_t m = ~0ull >> (16u * lo);
    return hi >= 4u ? m : m & ~(~0ull >> (16u * hi));
}
static inline void plain_end(unsigned o, unsigned k, unsigned diff) {
    nhw_h.off = (uint16_t)((o & 0x8000u) | ((o + k) & 0x7fffu));
    if (diff) nhw_h.pre_w = 1;
}
static inline __attribute__((always_inline)) void plain_copy(const uint16_t *src, unsigned k) {
    unsigned o = nhw_h.off, diff = 0, i = 0;
    uint16_t *d = nhw_h.vram + o;
    const nhw_u16a *s = (const nhw_u16a *)src;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    /* the source and the VRAM with the same place in 8 bytes: the 8-byte blocks they are in, the first and the last
     * with their words outside the run masked out (nhw_wmask; an outside word is stored with its own value) */
    unsigned h = (unsigned)((uintptr_t)d >> 1 & 3u);
    if (!(((uintptr_t)d ^ (uintptr_t)s) & 7u) && nhw_vram_blk(d, h)) {
        unsigned t = h + k;
        nhw_u64a *D = (nhw_u64a *)(d - h); const nhw_u64a *S = (const nhw_u64a *)(s - h);
        for (unsigned b = 0, lo = h; 4u * b < t; b++, lo = 0) {
            uint64_t x = (S[b] ^ D[b]) & nhw_wmask(lo, t - 4u * b);
            if (x) { D[b] ^= x; diff = 1; }
        }
        plain_end(o, k, diff);
        return;
    }
    /* the VRAM 8-byte aligned, the source as it comes (nhw_ld64's unaligned load, ldl/ldr) */
    for (; i < k && ((uintptr_t)(d + i) & 7u); i++) if (d[i] != s[i]) { d[i] = s[i]; diff = 1; }
    for (; i + 4u <= k; i += 4u) {
        uint64_t a = nhw_ld64(s + i);
        if (a != *(nhw_u64a *)(d + i)) { *(nhw_u64a *)(d + i) = a; diff = 1; }
    }
    for (; i < k; i++) if (d[i] != s[i]) { d[i] = s[i]; diff = 1; }
#else
    for (; i < k; i++) { uint16_t v = __builtin_bswap16(s[i]); if (d[i] != v) { d[i] = v; diff = 1; } }
#endif
    plain_end(o, k, diff);
}
int nhw_vram_rows(const uint16_t *src, uint32_t sstep, unsigned n, unsigned rows, unsigned o, unsigned ostep, uint64_t cyc) {
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    uint16_t *d = nhw_h.vram + o; const uint8_t *s = (const uint8_t *)src;
    if (nhw_h.mod != 1u || !rows || !n || (n & 1u) || ostep > 0x100u || (ostep & 3u) || o + ostep * (rows - 1u) + n > 0x7000u ||
        (((uintptr_t)d | (uintptr_t)s | sstep) & 7u) || cyc >= nhw_h.frame_at ||
        (uint32_t)(cyc - nhw_h.frame_at) + 202752u >= 30720u) return 0;
    uint64_t any = 0;
    if (n == 8u)
        for (unsigned r = rows; r; r--, d += ostep, s += sstep) {
            nhw_u64a *D = (nhw_u64a *)d; const nhw_u64a *S = (const nhw_u64a *)s;
            uint64_t a = S[0], b = S[1], x = a ^ D[0], y = b ^ D[1];
            if (x) D[0] = a;
            if (y) D[1] = b;
            any |= x | y;
        }
    else
        for (unsigned r = rows; r; r--, d += ostep, s += sstep) {
            unsigned k = 0;
            for (; k + 4u <= n; k += 4u) {
                uint64_t a = *(const nhw_u64a *)(s + 2u * k), x = a ^ *(nhw_u64a *)(d + k);
                if (x) *(nhw_u64a *)(d + k) = a;
                any |= x;
            }
            if (k < n) {
                uint32_t a = *(const nhw_u32a *)(s + 2u * k), x = a ^ *(nhw_u32a *)(d + k);
                if (x) *(nhw_u32a *)(d + k) = a;
                any |= x;
            }
        }
    if (any) nhw_h.pre_w = 1;
    nhw_h.off = (uint16_t)(o + ostep * (rows - 1u) + n);
    return 1;
#else
    (void)src; (void)sstep; (void)n; (void)rows; (void)o; (void)ostep; (void)cyc; return 0;
#endif
}
static inline __attribute__((always_inline)) void plain_fill(uint16_t v, unsigned k) {
    unsigned o = nhw_h.off, diff = 0, i = 0;
    uint16_t *d = nhw_h.vram + o;
    uint64_t v4 = v * 0x0001000100010001ull;
    for (; i < k && ((uintptr_t)(d + i) & 7u); i++) if (d[i] != v) { d[i] = v; diff = 1; }
    for (; i + 4u <= k; i += 4u) if (*(nhw_u64a *)(d + i) != v4) { *(nhw_u64a *)(d + i) = v4; diff = 1; }
    for (; i < k; i++) if (d[i] != v) { d[i] = v; diff = 1; }
    plain_end(o, k, diff);
}
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define RAM16(x) (x)
#else
#define RAM16(x) __builtin_bswap16(x)
#endif
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
/* the rest of a run with the modulo 1 that does not wrap (contig): 4 words at a time where the source and the VRAM
 * have the same place in 8 bytes, a block equal to the VRAM's skipped (NHW_VRAM_RUN does nothing for a word that does
 * not change but move the address on), the others through NHW_VRAM_RUN at their own cycles, in order (a block is
 * read before the words before it are done: they are other words, and nhw_live_vram changes no VRAM word) */
static inline int contig(unsigned n) { return nhw_h.mod == 1u && (nhw_h.off & 0x7fffu) + n <= 0x8000u; }
#define SLOW(a, b, GET) do { unsigned a_ = (a); nhw_h.off = (uint16_t)(o + a_); \
    NHW_VRAM_RUN((b) - a_, cyc + (uint64_t)step * a_, step, j, GET); } while (0)
static void skip_copy(const nhw_u16a *s, unsigned n, uint64_t cyc, unsigned step) {
    unsigned o = nhw_h.off, i0 = 0, i = (unsigned)((0u - (uintptr_t)(nhw_h.vram + o)) >> 1 & 3u);
    if ((((uintptr_t)(nhw_h.vram + o) ^ (uintptr_t)s) & 7u)) i = n;
    for (; i + 4u <= n; i += 4u)
        if (*(const nhw_u64a *)(s + i) == *(const nhw_u64a *)(nhw_h.vram + o + i)) {
            if (i0 < i) SLOW(i0, i, s[a_ + j]);
            i0 = i + 4u;
        }
    if (i0 < n) SLOW(i0, n, s[a_ + j]);
    nhw_h.off = (uint16_t)((o & 0x8000u) | ((o + n) & 0x7fffu));
}
static void skip_fill(uint16_t v, unsigned n, uint64_t cyc, unsigned step) {
    unsigned o = nhw_h.off, i0 = 0, i = (unsigned)((0u - (uintptr_t)(nhw_h.vram + o)) >> 1 & 3u);
    uint64_t v4 = v * 0x0001000100010001ull;
    for (; i + 4u <= n; i += 4u)
        if (*(const nhw_u64a *)(nhw_h.vram + o + i) == v4) {
            if (i0 < i) SLOW(i0, i, v);
            i0 = i + 4u;
        }
    if (i0 < n) SLOW(i0, n, v);
    nhw_h.off = (uint16_t)((o & 0x8000u) | ((o + n) & 0x7fffu));
}
/* A sprite's SCB1 words (0x0040-0x6fff, 64 to a sprite) written in visible lines: nhw_live_vram does nothing for
 * them (no log, no band) when not live_logall and the sprite meets no line in l0..L-1 (live_reads: live_meets, the
 * band's condition), and that holds for every word of a stretch if it holds for its last one: l0 stays (no band
 * built), the lines only grow with L, live_meets grows with them, and the stretch writes no SCB3 word. Such a
 * stretch is then only its changed words stored (pre_w, and nhw_cyc as the last nhw_live_vram call sets it): one
 * check for the stretch instead of a call for each changed word. */
static int seg_quiet(unsigned s, int L) {
    if (live_logall) return 0;
    int l0 = nhw_live_rows + LSPC_FIRST_LINE;
    return L <= l0 || !nhw_band || !live_meets(s, l0, L);
}
#define SEGS(BODY, SKIP) do { \
    unsigned o = nhw_h.off, i = 0; \
    uint32_t u0 = (uint32_t)(cyc - nhw_h.frame_at) + 202752u; \
    while (i < n) { \
        unsigned a = o + i, e = (a | 63u) + 1u - o; \
        if (e > n) e = n; \
        if (u0 < 202752u && a >= 0x40u && o + e <= 0x7000u && u0 + step * i >= 30720u \
            && seg_quiet(a >> 6, NHW_DIV48((u0 + step * (e - 1u)) >> 4) - 24)) { \
            uint16_t *d = nhw_h.vram + a; int last = BODY; \
            if (last >= 0) { nhw_h.pre_w = 1; nhw_cyc = cyc + (uint64_t)step * (i + (unsigned)last); } \
        } else { nhw_h.off = (uint16_t)a; SKIP; } \
        i = e; \
    } \
    nhw_h.off = (uint16_t)(o + n); } while (0)
/* (o + n <= 0x7000: no bit 15, no wrap) */
/* a quiet stretch's m words stored where they change: the last changed word's index, -1 for none. 4 words at a time
 * once the VRAM is 8-byte aligned (the source loaded as it comes): a block that differs stored whole (its equal words
 * get their own value) and its last changed word the last 16 bits of the difference that are not 0 */
static inline __attribute__((always_inline)) int seg_last4(uint64_t x, unsigned j) {
    return (int)j + ((x & 0xffffu) ? 3 : (x & 0xffff0000u) ? 2 : (x & 0xffff00000000ull) ? 1 : 0);
}
static inline __attribute__((always_inline)) int seg_cp(uint16_t *d, const nhw_u16a *s, unsigned m) {
    int last = -1; unsigned j = 0;
    unsigned h = (unsigned)((uintptr_t)d >> 1 & 3u);
    if (!(((uintptr_t)d ^ (uintptr_t)s) & 7u) && nhw_vram_blk(d, h)) {   /* (as plain_copy's: the blocks, outside words masked) */
        unsigned t = h + m;
        nhw_u64a *D = (nhw_u64a *)(d - h); const nhw_u64a *S = (const nhw_u64a *)(s - h);
        for (unsigned b = 0, lo = h; 4u * b < t; b++, lo = 0) {
            uint64_t x = (S[b] ^ D[b]) & nhw_wmask(lo, t - 4u * b);
            if (x) { D[b] ^= x; last = seg_last4(x, 4u * b) - (int)h; }
        }
        return last;
    }
    for (; j < m && ((uintptr_t)(d + j) & 7u); j++) if (d[j] != s[j]) { d[j] = s[j]; last = (int)j; }
    for (; j + 4u <= m; j += 4u) {
        uint64_t a = nhw_ld64(s + j), x = a ^ *(nhw_u64a *)(d + j);
        if (x) { *(nhw_u64a *)(d + j) = a; last = seg_last4(x, j); }
    }
    for (; j < m; j++) if (d[j] != s[j]) { d[j] = s[j]; last = (int)j; }
    return last;
}
static inline __attribute__((always_inline)) int seg_fl(uint16_t *d, uint16_t v, unsigned m) {
    int last = -1; unsigned j = 0; uint64_t v4 = v * 0x0001000100010001ull;
    for (; j < m && ((uintptr_t)(d + j) & 7u); j++) if (d[j] != v) { d[j] = v; last = (int)j; }
    for (; j + 4u <= m; j += 4u) {
        uint64_t x = v4 ^ *(nhw_u64a *)(d + j);
        if (x) { *(nhw_u64a *)(d + j) = v4; last = seg_last4(x, j); }
    }
    for (; j < m; j++) if (d[j] != v) { d[j] = v; last = (int)j; }
    return last;
}
static void seg_copy(const nhw_u16a *s, unsigned n, uint64_t cyc, unsigned step) {
    SEGS(seg_cp(d, s + i, e - i), skip_copy(s + i, e - i, cyc + (uint64_t)step * i, step));
}
static void seg_fill(uint16_t v, unsigned n, uint64_t cyc, unsigned step) {
    SEGS(seg_fl(d, v, e - i), skip_fill(v, e - i, cyc + (uint64_t)step * i, step));
}
#undef SEGS
#define in_scb1(n) (nhw_h.off + (n) <= 0x7000u)
#undef SLOW
#else
#define contig(n) 0
#define skip_copy(s, n, cyc, step) ((void)0)
#define skip_fill(v, n, cyc, step) ((void)0)
#define in_scb1(n) 0
#define seg_copy(s, n, cyc, step) ((void)0)
#define seg_fill(v, n, cyc, step) ((void)0)
#endif
void nhw_vram_run_copy_x(const uint16_t *src, unsigned n, uint64_t cyc, unsigned step) {
    unsigned k = nhw_vram_plain_n(n, cyc, step);
    if (k) { plain_copy(src, k); if (k == n) return; src += k; n -= k; cyc += (uint64_t)step * k; }
    const nhw_u16a *s = (const nhw_u16a *)src;
    if (contig(n)) { if (in_scb1(n)) seg_copy(s, n, cyc, step); else skip_copy(s, n, cyc, step); return; }
    NHW_VRAM_RUN(n, cyc, step, j, RAM16(s[j]));
}
void nhw_vram_run_fill(uint16_t v, unsigned n, uint64_t cyc, unsigned step) {
    unsigned k = nhw_vram_plain_n(n, cyc, step);
    if (k) { plain_fill(v, k); if (k == n) return; n -= k; cyc += (uint64_t)step * k; }
    if (contig(n)) { if (in_scb1(n)) seg_fill(v, n, cyc, step); else skip_fill(v, n, cyc, step); return; }
    NHW_VRAM_RUN(n, cyc, step, j, v);
}
#pragma pop_macro("frame_at")
static bool split_log(void);
__attribute__((noinline)) void nhw_live_vram(unsigned o, uint16_t v, uint64_t cyc) {
    nhw_cyc = cyc;   /* (split_log's time; the slow paths set it the same way) */
    int L = NHW_DIV48(NHW_LOG_TIME(cyc, frame_at)) - 24;   /* 16..239 */
    int l0 = nhw_live_rows + LSPC_FIRST_LINE;
    if (live_logall) {
        if (H.nw >= H.wmax) {   /* the log full: the rows MAME has drawn by now built, their entries out */
            if (L > l0 && nhw_band) nhw_band(L - LSPC_FIRST_LINE);
            live_compact(L);
            if (H.nw >= H.wmax && !split_log()) { NEO.wlost++; return; }
        }
        lspc_write_t *w = &H.wlog[H.nw++];
        w->line = (int16_t)L; w->kind = LSPC_W_VRAM; w->addr = (uint16_t)o; w->data = v; w->old = NEO.vram[o]; H.has_v = 1;
        return;
    }
    bool scb3 = o - 0x8200u < 0x200u && H.wmax;
    if (scb3 && H.nw >= H.wmax) live_compact(l0);   /* the log full: first the entries the rows not built have in the VRAM */
    /* still full: the rows MAME has drawn by now built (exact whatever the word), so that their entries go too */
    if (L > l0 && nhw_band && ((scb3 && H.nw >= H.wmax) || live_reads(o, v, l0, L))) {
        nhw_band(L - LSPC_FIRST_LINE);
        live_compact(L);
        memset(live_d3, 0, sizeof live_d3);
        if (++live_nb >= LIVE_BANDS_LOG && H.wmax) live_logall = true;
        for (int i = (int)H.nw - 1; i >= 0 && H.wlog[i].line >= L; i--)
            if (H.wlog[i].kind == LSPC_W_VRAM) live_d3[(H.wlog[i].addr & 0x1ff) >> 5] |= 1u << (H.wlog[i].addr & 31);
    }
    if (o - 0x8200u < 0x200u && H.wmax) {
        live_d3[(o & 0x1ff) >> 5] |= 1u << (o & 31);
        if (H.nw >= H.wmax && !split_log()) { NEO.wlost++; return; }
        lspc_write_t *w = &H.wlog[H.nw++];
        w->line = (int16_t)L; w->kind = LSPC_W_VRAM; w->addr = (uint16_t)o; w->data = v; w->old = NEO.vram[o]; H.has_v = 1;
    }
}
#else
void nhw_frame_state(lspc_state_t *st) {
#ifdef NHW_FS_PROF
    uint32_t f0 = TICKS_READ(), f1 = f0;
#endif
    st->vram = NEO.snap_vram;
    nhw_other_lo = 0; nhw_other_hi = H.nw - 1; st->wcount_ok = 0; st->wsplit = 0;
    if (vram_inplace && H.wmax && !NEO.wlost && !lines_done) {
        /* the frame's start as the picture needs it, its log undone on NEO.vram newest first (lspc_write_t.old), in
         * the same pass as log_lines' (each time made its line, t / 48 - 24 as (t * 10923) >> 19, exact for the
         * frame's times 0-12671) and the first and last entry that is not a VRAM write (nhw_other_lo/hi) */
        /* and, for lspc_build_path's sprite path, the counts of the visible lines' writes (lspc_state_t.wcount), given
         * only when the lines never go back along the log (then the visible ones are its tail, as lspc takes them) */
        int lo = H.nw, hi = -1, prev = 0x7fff;
        bool tail = true, ordered = true;   /* tail: the log's tail of visible lines (as the two loops below take it) */
        unsigned c0 = 0, c1 = 0, c2 = 0, c3 = 0, stop = 0;
        /* the same writes sorted out for lspc (lspc_state_t.wsplit): newest first, so the fix map's and SCB1's
         * lists are filled from the end of their half down (log order), SCB2/SCB4's and the others' up (turned
         * round below); a half they do not fit in leaves lspc to sort them out itself */
        lspc_vw_t *const pa = lspc_wpool, *const pb = lspc_wpool + LSPC_WPOOL / 2;
        lspc_write_t *w = H.wlog + H.nw - 1;
        for (; w >= H.wlog; w--) {
            int l = (int)(((uint32_t)(uint16_t)w->line * 10923u) >> 19) - 24;
            w->line = (int16_t)l;
            if (l > prev) ordered = false;
            prev = l;
            if (l < LSPC_FIRST_LINE) tail = false;
            if (w->kind != LSPC_W_VRAM) {
                int i = (int)(w - H.wlog); lo = i; if (hi < 0) hi = i;
                if (tail && w->kind == LSPC_W_MODE) stop |= 1;
                continue;
            }
            unsigned a = w->addr;
            if (tail) {
                if (a < 0x8800) NEO.vram[a] = w->old;
                const lspc_vw_t e = { (int16_t)l, (uint16_t)a, w->data };
                if (a < 0x7000) { if (c2 + c3 < LSPC_WPOOL / 2) pb[LSPC_WPOOL / 2 - 1 - c2] = e; c2++; }
                else if (a < 0x7500) { if (c0 + c1 < LSPC_WPOOL / 2) pa[LSPC_WPOOL / 2 - 1 - c1] = e; c1++; }
                else if ((a >= 0x8000 && a < 0x8200) || (a >= 0x8400 && a < 0x8600)) { if (c0 + c1 < LSPC_WPOOL / 2) pa[c0] = e; c0++; }
                else { if (c2 + c3 < LSPC_WPOOL / 2) pb[c3] = e; c3++; if (a >= 0x8200 && a < 0x8400) stop |= 2; }
            }
            else if (NHW_UNDO_BEFORE_FIRST_LINE(a)) NEO.vram[a] = w->old;
        }
        lines_done = true;
        nhw_other_lo = lo; nhw_other_hi = hi;
        st->wcount_ok = ordered; st->wcount_stop = (uint8_t)stop;
        if (ordered && c0 + c1 <= LSPC_WPOOL / 2 && c2 + c3 <= LSPC_WPOOL / 2) {
            for (unsigned i = 0; i < c0 / 2; i++) { lspc_vw_t t = pa[i]; pa[i] = pa[c0 - 1 - i]; pa[c0 - 1 - i] = t; }
            for (unsigned i = 0; i < c3 / 2; i++) { lspc_vw_t t = pb[i]; pb[i] = pb[c3 - 1 - i]; pb[c3 - 1 - i] = t; }
            st->wsplit = 1;
        }
        st->wcount[0] = (uint16_t)c0; st->wcount[1] = (uint16_t)c1; st->wcount[2] = (uint16_t)c2; st->wcount[3] = (uint16_t)c3;
        st->vram = NEO.vram;
    } else {
        log_lines();
#ifdef NHW_FS_PROF
        f1 = TICKS_READ();
#endif
        if (vram_inplace) {
            if (!H.wmax || NEO.wlost) memcpy(NEO.snap_vram, NEO.vram, sizeof NEO.snap_vram);   /* (no start state to undo to) */
            else {   /* the frame's start as the picture needs it: its log undone on NEO.vram, newest first (lspc_write_t.old) */
                const lspc_write_t *w = H.wlog + H.nw - 1;
                for (; w >= H.wlog && w->line >= LSPC_FIRST_LINE; w--)
                    if (w->kind == LSPC_W_VRAM && w->addr < 0x8800) NEO.vram[w->addr] = w->old;
                for (; w >= H.wlog; w--)
                    if (w->kind == LSPC_W_VRAM && NHW_UNDO_BEFORE_FIRST_LINE(w->addr)) NEO.vram[w->addr] = w->old;
                st->vram = NEO.vram;
            }
        }
    }
#ifdef NHW_FS_PROF
    nhw_fs_ticks[0] = f1 - f0; nhw_fs_ticks[1] = TICKS_READ() - f1;
#endif
    st->aa_counter = NEO.snap_aa_counter;
    st->aa_disabled = NEO.snap_aa_disabled; st->fix_source = NEO.snap_fix; st->follows = 0;
    /* the fix map rows changed since the last picture (nhw.h nhw_hot_t.fix_rows); the caller gives back the ones its
     * build left changed after drawing them (lspc_build_path's st->fix_dirty) */
    st->fix_dirty = H.fix_rows; st->fix_known = 1; H.fix_rows = 0;
}
#endif
/* A full log in the frame (nhw.h nhw_frame_split): the renderer draws the rows before the line of the write that
 * found it full, from the frame's start and the log, as MAME's partial update has drawn them by then; the log then
 * keeps only what the rest of the picture needs from it: the latch and mode entries (the bands and the colour pass
 * take them by line), and the VRAM and palette writes of that line itself. The rows from it on are built from the
 * VRAM at its start (the line's writes undone, and logged again), and coloured from the palette the renderer's pass
 * of the rows before left. Their times go back from lines to the start of the line (log_lines gives the same line
 * again). Without the hook, the writes past the log are lost
 * (NEO.wlost: the picture from the frame's end VRAM). */
void (*nhw_frame_split)(int line, int nw);
void (*nhw_fatal)(const char *what, uint32_t a);
static bool split_log(void) {
    p1_feed_poll();   /* (src/native/feed_poll.h: the log full in a long step, a boot's palette load: the sound fed) */
#ifdef NHW_LIVE
    /* live VRAM: the renderer builds and colours the rows MAME has drawn by now (nhw_frame_split), then their
     * VRAM and palette entries go (the latch and mode entries stay: the bank, shadow and auto-animation by line) */
    {
        if (!nhw_frame_split) return false;
        int L = NHW_DIV48(NHW_LOG_TIME(nhw_cyc, frame_at)) - 24;
        if (L <= LSPC_FIRST_LINE) {
            /* no row drawn yet: the palette entries, all seen from row 0 on, go into the frame's start palette
             * (snap_pal, every colour pass's start), each in the bank of its moment (the latch entries before it) */
            unsigned latch = NEO.snap_latch; int k = 0;
            for (int i = 0; i < H.nw; i++) {
                const lspc_write_t e = H.wlog[i];
                if (e.kind == LSPC_W_LATCH) latch = (latch & ~(1u << e.addr)) | ((e.data & 1u) << e.addr);
                if (e.kind == LSPC_W_PALETTE) { NEO.snap_pal[((latch & 0x80) ? 0x1000 : 0) + (e.addr & 0xfff)] = e.data; continue; }
                H.wlog[k++] = e;
            }
            if (k >= H.wmax) { if (nhw_fatal) nhw_fatal("video write log full before the first line", (uint32_t)L); return false; }
            H.nw = (uint16_t)k;
            return true;
        }
        nhw_frame_split(L, H.nw);
        int k = 0;
        for (int i = 0; i < H.nw; i++) {
            const lspc_write_t e = H.wlog[i];
            if ((e.kind == LSPC_W_VRAM || e.kind == LSPC_W_PALETTE) && e.line < L) continue;
            H.wlog[k++] = e;
        }
        if (k >= H.wmax) { if (nhw_fatal) nhw_fatal("video write log full within one line", (uint32_t)L); return false; }
        H.nw = (uint16_t)k;
        return true;
    }
#endif
    if (!nhw_frame_split) return false;
    int L = NHW_DIV48(NHW_LOG_TIME(nhw_cyc, frame_at)) - 24;
    aa_until(nhw_cyc);
    NEO.nw = H.nw;
    nhw_frame_split(L, H.nw);
    if (!lines_done) log_lines();
    int k = 0;
    for (int i = 0; i < H.nw; i++) {
        lspc_write_t e = H.wlog[i];
        if ((e.kind == LSPC_W_VRAM || e.kind == LSPC_W_PALETTE) && e.line < L) continue;
        e.line = (int16_t)((e.line + 24) * 48);
        H.wlog[k++] = e;
    }
    if (!vram_inplace) {
        memcpy(NEO.snap_vram, NEO.vram, sizeof NEO.snap_vram);
        for (int i = k - 1; i >= 0; i--) if (H.wlog[i].kind == LSPC_W_VRAM && H.wlog[i].addr < 0x8800) NEO.snap_vram[H.wlog[i].addr] = H.wlog[i].old;
    }
    if (k >= H.wmax) { if (nhw_fatal) nhw_fatal("video write log full within one line", (uint32_t)L); return false; }
    H.nw = (uint16_t)k; lines_done = false;
    return true;
}
void nhw_frame_log(lspc_write_t *buf, int max) { NEO.wlog = H.wlog = buf; NEO.wmax = max; H.wmax = buf ? (uint16_t)max : 0; NEO.nw = H.nw = 0; H.pre_w = 0; H.has_v = 0; NEO.wlost = 0; lines_done = false; }
static inline void wlog(uint8_t kind, uint16_t addr, uint16_t data) {
    frames_until(nhw_cyc);
#ifdef NHW_LIVE
    if (kind == LSPC_W_VRAM) {   /* (nhw.h nhw_vram_data_w's work; the caller writes VRAM after this) */
        if (NEO.vram[addr] == data) return;
        H.pre_w = 1;
        if (addr - 0x7000u < 0x500u) H.fix_rows |= (uint16_t)(1u << ((addr >> 1) & 15));
        if ((uint16_t)NHW_LOG_TIME(nhw_cyc, frame_at) >= 1920u) nhw_live_vram(addr, data, nhw_cyc);
        return;
    }
#endif
    if (kind == LSPC_W_VRAM && addr - 0x7000u < 0x500u && NEO.vram[addr] != data) H.fix_rows |= (uint16_t)(1u << ((addr >> 1) & 15));
    if (kind == LSPC_W_VRAM && ((unsigned)(uint16_t)NHW_LOG_TIME(nhw_cyc, frame_at) >> 7) < H.pre_lim && addr - 0x7000u >= 0x500u)
        { H.pre_w = 1; return; }   /* before the first line, in place: unlogged (nhw.h pre_lim) */
    if (!H.wmax) return;
    if (H.nw >= H.wmax && !split_log()) { NEO.wlost++; return; }
    lspc_write_t *w = &H.wlog[H.nw++];
    w->line = NHW_LOG_STAMP(nhw_cyc, frame_at); w->kind = kind; w->addr = addr; w->data = data;
    if (kind == LSPC_W_VRAM) H.has_v = 1;
    w->old = kind == LSPC_W_VRAM ? NEO.vram[addr] : 0;   /* (the callers write VRAM after this) */
}

/* ---- the cabinet's ports (neo_hw.c neo_hw_port_word) ---- */
void (*nhw_read_check)(uint32_t a, uint16_t m, uint16_t v);
uint16_t nhw_port_word(uint32_t addr) {
    switch (addr) {
    case 0x300000: return (uint16_t)((uint8_t)~in.joy[0] << 8 | (uint8_t)~in.dsw);
    case 0x300080: return (uint16_t)(0xff00 | (in.test ? 0 : 0x80));
    case 0x340000: return (uint16_t)((uint8_t)~in.joy[1] << 8 | 0xff);
    case 0x380000: {
        unsigned ss = 0xfa | ((in.start & 1) ? 0 : 1) | ((in.start & 2) ? 0 : 4);
        unsigned sel = (ss | ~0x05u) & 0x0f;
        return (uint16_t)(0x8000 | 0x7000 | sel << 8 | 0xff);
    }
    case 0x320000:
        return (uint16_t)(0x18 | ((in.coin & 1) ? 0 : 1) | ((in.coin & 2) ? 0 : 2) | (in.service ? 0 : 4));
    }
    return 0xffff;
}
static uint16_t port_word(uint32_t addr) {
    if (NEO.port) return NEO.port(addr);    /* the checker's outside world (kof_main.c KOF_CHECK, the host test) */
    return nhw_port_word(addr);
}

/* ---- the sound side as the 68000 sees it: snd_proto in the scheduler (tools/recomp/hwproto.c) ---- */
static uint8_t reply;
static void reply_fire(uint32_t v) { reply = (uint8_t)v; }
static sched_time_t z_run(sched_time_t t) {
    for (;;) {
        uint64_t T = sndp_next();
        if (T == SNDP_NEVER || T > t.c) return t;
        uint8_t r0 = sndp_reply();
        sndp_advance(T);
        if (sndp_reply() != r0 || sndp_wrote()) {
            sched_time_t w = {T, 0};
            sched_z80_sync(w, reply_fire, sndp_reply());
            return w;
        }
    }
}
/* NEO.sound_latch_sync / NEO.audio_rom set (tools/recomp/nathost.c NATHOST_Z80: the live Z80 of tools/recomp/hwz80.c,
 * with sched_z80's hooks its own): the sound side is theirs, not snd_proto's */
static void latch_sync(uint32_t b) { if (NEO.sound_latch_sync) NEO.sound_latch_sync(b); else sndp_latch(nhw_cyc, (uint8_t)b); }
static void audio_rom(uint32_t cart) { if (NEO.audio_rom) NEO.audio_rom(cart); else sndp_audio_rom(nhw_cyc, (int)cart); }
static void sound_reset(uint32_t x) { sndp_reset(nhw_cyc); if (NEO.sound_reset) NEO.sound_reset(x); }

/* ---- devices ---- */
static void latch_w(uint32_t a) {       /* hc259 write_a3: bit (a>>1)&7, value (a>>4)&1 */
    unsigned bit = (a >> 1) & 7, val = (a >> 4) & 1;
    NEO.latch = (uint8_t)((NEO.latch & ~(1u << bit)) | (val << bit));
    H.pal_hi = (NEO.latch & 0x80) ? 0x10 : 0;
    if (bit == 5) sched_68k_event(nhw_cyc, audio_rom, val);   /* set_use_cart_audio */
    wlog(LSPC_W_LATCH, (uint16_t)bit, (uint16_t)val);
}
static void bank_w(uint16_t data) {     /* neogeo.cpp write_banksel */
    NEO.bank_base = neo_bank_base_of(data);
}
static uint16_t video_control(void) {   /* neogeo_v.cpp get_video_control */
    aa_until(nhw_seen);
    /* MAME's screen_device::vpos() (screen.cpp 1507) rounds to the nearest pixel: delta += m_pixeltime / 2, with
     * m_pixeltime = HZ_TO_ATTOSECONDS(6 MHz) = 166666666666 as, so half a pixel is 83333333333 as, one 68000 cycle
     * (HZ_TO_ATTOSECONDS(12 MHz)); its time is the CPU's local time at the read handler (nhw_cyc), so the line is
     * that of nhw_cyc + 1 (docs/CPU.md 10, "Línea del raster") */
    unsigned v = (unsigned)vpos(nhw_cyc + 1) + 0x100;
    if (v >= 0x200) v -= 264;
    return (uint16_t)(v << 7 | (NEO.aa_counter & 7));
}
static void video_w(uint32_t a, uint16_t data, uint16_t m) {
    if (m == 0x00ff) return;
    if (m == 0xff00) data = (uint16_t)((data & 0xff00) | (data >> 8));
    switch ((a >> 1) & 7) {
    case 0: nhw_vram_addr_w(data); break;
    case 1:      /* nhw_vram_data_w's slow path: the log entry with its line, frames ended on the way */
        wlog(LSPC_W_VRAM, H.off, data);
        NEO.vram[H.off] = data;
        H.off = (uint16_t)((H.off & 0x8000) | ((H.off + H.mod) & 0x7fff));
        break;
    case 2: nhw_vram_mod_w(data); break;
    case 3:
        wlog(LSPC_W_MODE, 0, data);
        aa_until(nhw_seen);
        NEO.aa_speed = (uint8_t)(data >> 8); NEO.aa_disabled = (data & 8) != 0;
        /* set_display_position_interrupt_control: the timer callbacks before the write see the old bits */
        if (NEO.irq2ctrl != (data & 0xf0)) { sched_advance(nhw_seen); irq2_take_raises(); }
        NEO.irq2ctrl = data & 0xf0; sched_irq2.ctrl = NEO.irq2ctrl;
        rearm();
        break;
    case 4: case 5:                                          /* set_display_counter_msb / _lsb */
        irq2_until(nhw_seen);
        d_counter = (a >> 1 & 7) == 4 ? (d_counter & 0xffff) | (uint32_t)data << 16 : (d_counter & 0xffff0000u) | data;
        sched_irq2.period = 2 * ((uint64_t)d_counter + 1);   /* (counter + 1) ticks of NEOGEO_PIXEL_CLOCK = 2 cycles */
        if ((a >> 1 & 7) == 5 && (NEO.irq2ctrl & 0x20)) sched_irq2_adjust(nhw_cyc, nhw_cyc + sched_irq2.period);
        rearm();
        break;
    case 6:                                                  /* acknowledge */
        raise_until(nhw_seen);
        irq2_until(nhw_seen);
        if (data & 4) NEO.vbl_pending = 0;
        if (data & 2) pending2 = 0;
        if (data & 1) NEO.irq3_pending = 0;
        rearm();
        break;
    case 7: break;
    }
}
static uint16_t video_r(uint32_t a, uint16_t m) {
    if (m == 0x00ff) { unmod(a); return 0; }
    switch ((a >> 1) & 3) {
    case 0: case 1:
        if (H.off >= 0x8600) { unmod(a); return 0; }   /* the LSPC's own sprite lists */
        /* the read latch (neogeo_v.cpp m_vram_read_buffer): loaded from the address on each address write and after
         * each data write (the new address); VRAM only changes by data writes, which load it again, so it is
         * always the word at the address */
        return NEO.vram[H.off];
    case 2: return H.mod;
    default: return video_control();
    }
}
/* the P ROM: resident below NEO.rom_resident, else 4 KB pages through NEO.rom_fetch into NEO.page_buf (page_slots
 * of them), or into one page of its own without page_buf. Every reader takes 2 bytes at an even offset: never across
 * a page. The slot a new page takes: CLOCK (second chance), the hand NEO.page_next, slot_ref set by every read of a
 * cached page (rom_ptr). In ares playtests the 68000 code's reads went through shadow caches of each policy
 * (NHW_PAGE_SIM): with 128 pages FIFO (neo_hw.c's) made 585 loads, CLOCK 528; with 160, 233 and 201; with 176, 213
 * and 189, every page once (docs/PERFORMANCE.md). */
#define ROM_PAGES NHW_ROM_PAGES
int16_t nhw_page_slot[NHW_ROM_PAGES];   /* slot + 1, 0: not cached (nhw.h nhw_rom_ptr reads it) */
#define page_slot nhw_page_slot
static int16_t slot_page[1024]; static uint8_t slot_ref[1024];
static uint8_t page[4096]; static uint32_t page_at = ~0u;
static __attribute__((noinline)) const uint8_t *rom_far(uint32_t off) {
    if (off + 2 > prom_size) { unmod(0x10000000u | off); return page; }
    if (off < NEO.rom_resident) return NEO.rom + off;
    if (!NEO.rom_fetch) { unmod(0x10000000u | off); return page; }
    if (!NEO.page_buf || off >= 0x800000u) {
        if ((off & ~4095u) != page_at) { page_at = off & ~4095u; NEO.rom_fetch(page, page_at, 4096); NEO.page_fetches++; }
        return page + (off & 4095);
    }
    uint32_t pg = off >> 12;
    int s = page_slot[pg] - 1;
    if (s < 0) {
        int h = NEO.page_next;
        while (slot_page[h] >= 0 && slot_ref[h]) { slot_ref[h] = 0; h = h + 1 == NEO.page_slots ? 0 : h + 1; }
        s = h; NEO.page_next = h + 1 == NEO.page_slots ? 0 : h + 1;
        if (slot_page[s] >= 0) page_slot[slot_page[s]] = 0;
        NEO.rom_fetch(NEO.page_buf + ((uint32_t)s << 12), pg << 12, 4096); NEO.page_fetches++;
        slot_page[s] = (int16_t)pg; slot_ref[s] = 0; page_slot[pg] = (int16_t)(s + 1);
    } else slot_ref[s] = 1;
    return NEO.page_buf + ((uint32_t)s << 12) + (off & 4095);
}
/* (P1, src/native/p1_ovl.c p1_pre_idle) page pg brought in now, into the next slot from the hand whose page is not one of
 * keep (a bit each); 1: loaded, 0: already there or no such slot */
int nhw_page_pre(uint32_t pg, const uint32_t *keep) {
    if (!NEO.page_buf || !NEO.rom_fetch || pg >= ROM_PAGES || pg << 12 >= prom_size || pg << 12 < NEO.rom_resident || page_slot[pg]) return 0;
    int s = NEO.page_next, n = NEO.page_slots;
    while (n && slot_page[s] >= 0 && (keep[slot_page[s] >> 5] >> (slot_page[s] & 31) & 1)) { s = s + 1 == NEO.page_slots ? 0 : s + 1; n--; }
    if (!n) return 0;
    if (slot_page[s] >= 0) page_slot[slot_page[s]] = 0;
    NEO.rom_fetch(NEO.page_buf + ((uint32_t)s << 12), pg << 12, 4096); NEO.page_fetches++;
    slot_page[s] = (int16_t)pg; slot_ref[s] = 1; page_slot[pg] = (int16_t)(s + 1);
    NEO.page_next = s + 1 == NEO.page_slots ? 0 : s + 1;
    return 1;
}
#ifdef NHW_PAGE_SIM
/* diagnostic (make NHW_PAGE_SIM=1): every P ROM page the native code reads, through shadow page caches of several
 * sizes with three replacements (FIFO as rom_far, LRU, CLOCK), only their tags: the loads each would make
 * (KOF PAGESIM lines, nhw_page_sim_line). The access stream is the real one: a read of the page read last changes
 * no policy's state (FIFO ignores hits, LRU's order and CLOCK's bit are already set). */
#define PS_NC 7
static const uint16_t ps_cap[PS_NC] = {128, 144, 160, 176, 192, 224, 256};
static uint32_t ps_stamp[0x500], ps_clk, ps_last = ~0u;
static uint8_t ps_res[3][PS_NC][0x500 / 8], ps_ref[PS_NC][0x500 / 8];
static uint16_t ps_ring[2][PS_NC][256], ps_hand[2][PS_NC], ps_n[3][PS_NC];
uint32_t nhw_ps_loads[3][PS_NC];
#define PS_GET(b, p) ((b)[(p) >> 3] >> ((p) & 7) & 1)
#define PS_SET(b, p) ((b)[(p) >> 3] |= (uint8_t)(1u << ((p) & 7)))
#define PS_CLR(b, p) ((b)[(p) >> 3] &= (uint8_t)~(1u << ((p) & 7)))
static void page_sim(uint32_t pg) {
    if (pg == ps_last || pg >= 0x500) return;
    ps_last = pg;
    for (int c = 0; c < PS_NC; c++) {
        uint32_t cap = ps_cap[c];
        /* FIFO */
        if (!PS_GET(ps_res[0][c], pg)) {
            nhw_ps_loads[0][c]++;
            if (ps_n[0][c] < cap) ps_n[0][c]++; else PS_CLR(ps_res[0][c], ps_ring[0][c][ps_hand[0][c]]);
            ps_ring[0][c][ps_hand[0][c]] = (uint16_t)pg; ps_hand[0][c] = (uint16_t)((ps_hand[0][c] + 1) % cap); PS_SET(ps_res[0][c], pg);
        }
        /* LRU */
        if (!PS_GET(ps_res[1][c], pg)) {
            nhw_ps_loads[1][c]++;
            if (ps_n[1][c] < cap) ps_n[1][c]++;
            else { uint32_t v = 0, best = ~0u; for (uint32_t q = 0; q < 0x500; q++) if (PS_GET(ps_res[1][c], q) && ps_stamp[q] < best) { best = ps_stamp[q]; v = q; } PS_CLR(ps_res[1][c], v); }
            PS_SET(ps_res[1][c], pg);
        }
        /* CLOCK (second chance) */
        if (PS_GET(ps_res[2][c], pg)) PS_SET(ps_ref[c], pg);
        else {
            nhw_ps_loads[2][c]++;
            uint32_t h = ps_hand[1][c];
            if (ps_n[2][c] < cap) { h = ps_n[2][c]++; }
            else {
                for (;;) { uint32_t q = ps_ring[1][c][h]; if (!PS_GET(ps_ref[c], q)) break; PS_CLR(ps_ref[c], q); h = (h + 1) % cap; }
                PS_CLR(ps_res[2][c], ps_ring[1][c][h]);
            }
            ps_ring[1][c][h] = (uint16_t)pg; PS_SET(ps_res[2][c], pg); PS_CLR(ps_ref[c], pg);
            ps_hand[1][c] = (uint16_t)((h + 1) % cap);
        }
    }
    ps_stamp[pg] = ++ps_clk;
}
#endif
/* a cached page without a call (as nhw.h nhw_rom_ptr, its CLOCK bit set), else rom_far */
static inline __attribute__((always_inline)) const uint8_t *rom_ptr(uint32_t off) {
#ifdef NHW_PAGE_SIM
    page_sim(off >> 12);
#endif
    if (off < NEO.rom_resident) return NEO.rom + off;
    if (off < 0x800000u) {
        int s = nhw_page_slot[off >> 12] - 1;
        if (s >= 0) { slot_ref[s] = 1; return NEO.page_buf + ((uint32_t)s << 12) + (off & 4095); }
    }
    return rom_far(off);
}
static uint16_t read16(uint32_t a, uint16_t m) {
    a &= 0xfffffe;
    const uint8_t *p = 0;
#ifdef GAME_KOF98
    if (a >= 0x100 && a < 0x104) {           /* kof98 protection_r */
        if (NEO.prot_state == 1) return a == 0x100 ? 0x00c2 : 0x00fd;
        if (NEO.prot_state == 2) return a == 0x100 ? 0x4e45 : 0x4f2d;
    }
#endif
    if (a < 0x80) p = (NEO.latch & 2) ? rom_ptr(a) : NEO.bios + a;
    else if (a < 0x100000) p = rom_ptr(a);
    else if (a < 0x200000) p = NEO.ram + (a & 0xffff);
    else if (a < 0x300000) p = rom_ptr(NEO.bank_base + (a & 0xfffff));
    else if (a >= 0xc00000 && a < 0xd00000) p = NEO.bios + (a & 0x1ffff);
    if (p) return (uint16_t)(p[0] << 8 | p[1]);
    if (a >= 0xd00000 && a < 0xe00000) return (uint16_t)(NEO.sram[a & 0xffff] << 8 | NEO.sram[(a & 0xffff) + 1]);
    if (a >= 0x400000 && a < 0x800000) return NEO.pal[((NEO.latch & 0x80) ? 0x1000 : 0) + ((a & 0x1fff) >> 1)];
    if (a >= 0x3c0000 && a < 0x3e0000) return video_r(a, m);
    /* the outside world: the cabinet's ports, the sound reply and the calendar bits (each read, as the 68000 gets
     * it, to nhw_read_check: a checker's comparison with MAME's I/O log) */
    if (a >= 0x300000 && a < 0x3a0000 && (a < 0x360000 || a >= 0x380000)) {
        uint16_t v;
        frames_until(nhw_cyc);   /* the controls the frame's end set (kof_main.c frame_cb), up to the access */
        if (a < 0x320000) v = port_word((a & 0x80) ? 0x300080 : 0x300000);
        else if (a < 0x340000) {
            /* soundlatch2 on the high byte: the protocol model's reply latch with its changes up to the access */
            uint16_t hi = 0;
            if (m & 0xff00) {
                if (NEO.sound_reply) hi = NEO.sound_reply();
                else { sched_advance(nhw_seen); hi = reply; }
            }
            uint16_t lo = port_word(0x320000) & 0x3f;
            lo |= upd4990a_bits(nhw_cyc) & 0xc0;               /* the uPD4990A's TP and DATA OUT */
            v = (uint16_t)(hi << 8 | lo);
        } else if (a < 0x360000) v = port_word(0x340000);
        else v = port_word(0x380000);
        if (nhw_read_check) nhw_read_check(a, m, v);
        return v;
    }
    /* unmapped: MAME's unmapped_r, the word on the bus (the next opcode: neo_hw.c), from the native code */
    if (nhw_unmapped) return nhw_unmapped(a);
    unmod(a);
    return 0;
}
static void write16(uint32_t a, uint16_t d, uint16_t m) {
    a &= 0xfffffe;
    if (a >= 0x100000 && a < 0x200000) {
        uint8_t *p = NEO.ram + (a & 0xffff);
        if (m & 0xff00) p[0] = (uint8_t)(d >> 8);
        if (m & 0x00ff) p[1] = (uint8_t)d;
        return;
    }
    if (a >= 0xd00000 && a < 0xe00000) {     /* save_ram_w: only while unlocked */
        if (!(NEO.latch & 0x40)) return;
        uint8_t *p = NEO.sram + (a & 0xffff);
        if ((a & 0xffff) - NEO.slot_lo < NEO.slot_hi - NEO.slot_lo) NEO.sram_slot_w = 1;   /* (the save, src/kof_main.c) */
        if (m & 0xff00) p[0] = (uint8_t)(d >> 8);
        if (m & 0x00ff) p[1] = (uint8_t)d;
        return;
    }
    if (a >= 0x400000 && a < 0x800000) {     /* paletteram_w */
        uint16_t i = (uint16_t)((a & 0x1fff) >> 1);
        unsigned b = (H.pal_hi << 8) + i;
        wlog(LSPC_W_PALETTE, i, d);     /* (nhw_pal_w's slow path) */
        NEO.pal[b] = d; NEO.dirty_pal[b >> 6] = 1;
        return;
    }
    if (a >= 0x3c0000 && a < 0x3e0000) { video_w(a, d, m); return; }
    if (a >= 0x3a0000 && a < 0x3c0000) { if (m & 0x00ff) latch_w(a | 1); return; }
    if (a >= 0x300000 && a < 0x320000) {     /* watchdog reset_w on the low byte */
        if (m & 0x00ff) nhw_watchdog_w(nhw_cyc);
        return;
    }
    if (a >= 0x320000 && a < 0x340000) {     /* audio_command_w on the high byte */
        if (m & 0xff00) {
            /* generic_latch_8_device::write: synchronize (the slice ends at the write), then
             * perfect_quantum(attotime::from_usec(50)) */
            sched_sync(nhw_cyc, latch_sync, (uint8_t)(d >> 8));
            sched_perfect_quantum(nhw_cyc);
            if (NEO.sound_latch) NEO.sound_latch((uint8_t)(d >> 8));   /* kof_audio_latch (kof_main.c) */
        }
        return;
    }
    if (a >= 0x380000 && a < 0x3a0000) {     /* io_control_w: the uPD4990A at offset 0x28 */
        if ((m & 0x00ff) && ((a >> 1) & 0x78) == 0x28) {
            /* neo_hw.c: MAME's slices up to the write with the timers as they were, then the write; a command
             * that adjusts a timer aborts the slice */
            uint32_t n = upd4990a_adjusts;
            if (sched_rtc_changed()) sched_advance(nhw_cyc);
            upd4990a_write(nhw_cyc, (uint8_t)d);
            if (sched_rtc_changed()) {
                sched_advance_stale(nhw_cyc);
                if (upd4990a_adjusts != n) sched_abort(nhw_cyc);
            }
        }
        return;
    }
#ifdef GAME_KOF98
    if (a == 0x20aaaa) {                     /* kof98 protection_w */
        if (d == 0x0090) NEO.prot_state = 1; else if (d == 0x00f0) NEO.prot_state = 2;
        return;
    }
#endif
    if (a >= 0x2ffff0 && a < 0x300000) { bank_w(d); return; }
    if (a >= 0x200000 && a < 0x300000) return;
    unmod(0x80000000u | a);
}

/* ---- accesses: a byte write puts the byte on both halves of the data bus ---- */
uint8_t nhw_r8(uint32_t a) {
    a &= 0xffffff;
    uint16_t w = read16(a, (a & 1) ? 0x00ff : 0xff00);
    return (a & 1) ? (uint8_t)w : (uint8_t)(w >> 8);
}
/* the word accesses the game makes most, without the general decoding (the same code paths as read16 / write16):
 * the P ROM's cached pages, VRAM and the palette */
uint16_t nhw_r16(uint32_t a) {
    a &= 0xfffffe;
    if (a >= 0x104 && a < 0x100000) { const uint8_t *p = rom_ptr(a); return (uint16_t)(p[0] << 8 | p[1]); }
    if (a >= 0x200000 && a < 0x300000) { const uint8_t *p = rom_ptr(NEO.bank_base + (a & 0xfffff)); return (uint16_t)(p[0] << 8 | p[1]); }
    if ((a & 0xfe0000u) == 0x3c0000u && !(a & 8) && (a & 6) != 6 && H.off < 0x8600)   /* video_r 0, 1, 2 */
        return (a & 4) ? H.mod : NEO.vram[H.off];
    return read16(a, 0xffff);
}
void nhw_w8(uint32_t a, uint8_t v) {
    a &= 0xffffff;
    if ((a & 0xfe0001u) == 0x300001u) { nhw_watchdog_w(nhw_cyc); return; }   /* write16's */
    write16(a, (uint16_t)(v << 8 | v), (a & 1) ? 0x00ff : 0xff00);
}
void nhw_w16(uint32_t a, uint16_t v) {
    a &= 0xfffffe;
    if ((a & 0xfe0000u) == 0x3c0000u) {      /* video_w 0, 1, 2 */
        switch ((a >> 1) & 7) {
        case 0: nhw_vram_addr_w(v); return;
        case 1: nhw_vram_data_w(v, nhw_cyc); return;
        case 2: nhw_vram_mod_w(v); return;
        }
    } else if ((a & 0xc00000u) == 0x400000u) { nhw_pal_w(a, v, nhw_cyc); return; }   /* paletteram_w */
    write16(a, v, 0xffff);
}
/* nhw.h's slow paths: video_w's case 1 and write16's paletteram_w for a word, which log with the line and end
 * frames on the way */
__attribute__((noinline)) void nhw_vram_data_slow(uint16_t v, uint64_t cyc) {
    nhw_cyc = cyc;
    wlog(LSPC_W_VRAM, H.off, v);
    NEO.vram[H.off] = v;
    H.off = (uint16_t)((H.off & 0x8000) | ((H.off + H.mod) & 0x7fff));
}
__attribute__((noinline)) void nhw_pal_slow(uint32_t a, uint16_t v, uint64_t cyc) {
    nhw_cyc = cyc;
    uint16_t i = (uint16_t)((a & 0x1fff) >> 1);
    unsigned b = (H.pal_hi << 8) + i;
    wlog(LSPC_W_PALETTE, i, v);
    NEO.pal[b] = v; NEO.dirty_pal[b >> 6] = 1;
}

/* ---- interrupts and reset ---- */
/* MAME 0.264's 68000 (m68000 microcode, tools/m68k_irqtable.py: irqpoints.c): an instruction checks for
 * interrupts at a fixed offset of its microcode path, so IRQ1 raised at pend is taken at the boundary after the
 * instruction that started at istart when pend <= istart or istart + that offset >= pend (neo_hw.c vbl_take) */
extern const uint16_t irqt_decode[][3]; extern const unsigned irqt_ndecode;
extern const uint32_t irqt_first[]; extern const uint16_t irqt_path[][7];
extern const uint16_t irqt_checks[], irqt_access[];
static uint16_t handler_of[0x10000];
static uint16_t opcode_at(uint32_t pc) {
    pc &= 0xfffffe;
    const uint8_t *p;
    if (pc < 0x80) p = (NEO.latch & 2) ? rom_ptr(pc) : NEO.bios + pc;
    else if (pc < 0x100000) p = rom_ptr(pc);
    else if (pc < 0x200000) p = NEO.ram + (pc & 0xffff);
    else if (pc < 0x300000) p = rom_ptr(NEO.bank_base + (pc & 0xfffff));
    else if (pc >= 0xc00000 && pc < 0xd00000) p = NEO.bios + (pc & 0x1ffff);
    else return 0;
    return (uint16_t)(p[0] << 8 | p[1]);
}
uint16_t nhw_code_word(uint32_t pc) { return opcode_at(pc); }
/* neo_hw.c neo_mc_access_offset: the offset of data access k of the instruction at pc, -1 if unknown or
 * path-dependent */
static int access_offset(uint32_t pc, int k) {
    unsigned h = handler_of[opcode_at(pc)];
    int off = -1;
    for (uint32_t i = irqt_first[h]; i < irqt_first[h + 1]; i++) {
        if (irqt_path[i][6] <= k) continue;
        int o = irqt_access[irqt_path[i][5] + k];
        if (off >= 0 && o != off) return -1;
        off = o;
    }
    return off < 0 ? -1 : off & 0x7fff;
}
/* neo_hw.c seen_offset: the last bus-access end at or before offset off (0 = the instruction start), the latest
 * point at which MAME can have run a timer before this access */
static int seen_offset(uint32_t pc, int off) {
    unsigned h = handler_of[opcode_at(pc)];
    int best = -1;
    for (uint32_t i = irqt_first[h]; i < irqt_first[h + 1]; i++) {
        if (irqt_path[i][6] == 0) continue;
        int s = 0;
        for (int c = 0; c < irqt_path[i][4]; c++) { int e = irqt_checks[irqt_path[i][3] + c]; if (e <= off) s = e; }
        if (best >= 0 && s != best) return -1;
        best = s;
    }
    return best;
}
/* (pc, k) -> offsets, as neo_hw.c acc_cache: the lookups are pure (the opcode at pc is fixed while the code is) */
static struct { uint32_t pc; int16_t k, off, seen; } acc_cache[4096];
void nhw_access_at(uint32_t ipc, int k, uint64_t istart) {
    ipc &= 0xffffff;
    unsigned h = (((ipc >> 1) ^ (ipc >> 13)) * 4u + (unsigned)k) & 4095u;
    int off, seen;
    if (acc_cache[h].pc == ipc + 1 && acc_cache[h].k == k) { off = acc_cache[h].off; seen = acc_cache[h].seen; }
    else {
        off = access_offset(ipc, k);
        seen = off >= 0 ? seen_offset(ipc, off) : -1;
        acc_cache[h].pc = ipc + 1; acc_cache[h].k = (int16_t)k; acc_cache[h].off = (int16_t)off; acc_cache[h].seen = (int16_t)seen;
    }
    /* neo_hw.c acc_time / acc_seen_time: unknown, the instruction start and counted */
    if (off < 0) unmod(0x10000000u | ipc);
    if (seen < 0) unmod(0x10000000u | ipc);
    nhw_cyc = istart + (off < 0 ? 0 : (uint64_t)off);
    nhw_seen = istart + (seen < 0 ? 0 : (uint64_t)seen);
}
static int vbl_take(uint64_t pend, uint32_t ipc, uint64_t istart) {
    if (pend <= istart) return 1;
    unsigned h = handler_of[opcode_at(ipc)], total = (unsigned)(nhw_cyc - istart);
    int p = -1;
    for (uint32_t i = irqt_first[h]; i < irqt_first[h + 1]; i++) if (irqt_path[i][0] == total) { p = (int)i; break; }
    if (p < 0 || irqt_path[p][1] == 0xffff) { unmod(0x40000000u | ipc); return 1; }
    return istart + irqt_path[p][1] >= pend;
}
void nhw_mask_changed(unsigned m) { mask = m & 7; rearm(); }
static int irq_take(unsigned m, uint32_t ipc, uint64_t istart);
int nhw_irq_take(unsigned m, uint32_t ipc, uint64_t istart) {
    POLL_T0();
    int r = irq_take(m, ipc, istart);
    POLL_T1();
    return r;
}
static int irq_take(unsigned m, uint32_t ipc, uint64_t istart) {
    mask = m & 7;
    if (nhw_cyc >= H.watchdog_at) {
        /* MAME's soft reset (neo_hw.c neo_hw_reset): the count restarts at the cycle the watchdog timer fired */
        uint64_t fired = H.watchdog_at - 1;
        frames_until(fired); aa_until(fired); raise_until(fired);
        sched_reset(fired);
        sched_time_t st = {fired, 0}; sched_z80_sync(st, sound_reset, 0);
        NEO.origin = fired;
        NEO.latch = 0; H.pal_hi = 0;       /* hc259 reset: BIOS vectors, palette bank 0, SRAM locked */
        nhw_cyc = fired + RESET_CYCLES;
        H.watchdog_at = fired + WATCHDOG_SLICE + 2;
        while (NEO.next_vbl <= nhw_cyc) NEO.next_vbl += FRAME;   /* neo_hw.c: a raise within the reset is lost */
        mask = 7; rearm();
        return 3;
    }
    raise_until(nhw_cyc);
    frames_until(nhw_cyc);
    irq2_until(nhw_cyc);
    if (NEO.irq3_pending && mask < 3) unmod(0x20000000u);   /* IRQ3 taken: not modelled */
    /* the level the microcode copied at its interrupt check: the highest one raised by then (IRQ2 over IRQ1) */
    int lvl = pending2 && mask < 2 && vbl_take(pend2_at, ipc & 0xffffff, istart) ? 2
            : NEO.vbl_pending && mask < 1 && vbl_take(NEO.pend_at, ipc & 0xffffff, istart) ? 1 : 0;
#ifdef NAT_POLLSTAT   /* why nothing is taken: 1 masked, 2 raised after the instruction's interrupt check, 3 nothing raised */
    nhw_poll_cls = lvl ? 0 : (pending2 && mask >= 2) || (NEO.vbl_pending && mask >= 1) ? 1
                 : pending2 || NEO.vbl_pending ? 2 : 3;
#endif
    if (lvl) {
        /* the autovector: 44 cycles and the VPA wait for the E clock (neo_hw.c neo_hw_take_irq), on the count
         * since the last reset */
        uint64_t b = nhw_cyc - NEO.origin;
        nhw_cyc = NEO.origin + b + 50 + (15 - b % 10) % 10;
        mask = (unsigned)lvl; rearm();
        return lvl;
    }
    rearm();
    return 0;
}

void nhw_init(const uint8_t *prom, uint32_t psize, const uint8_t *bios, const uint8_t calendar[8]) {
    memset(&NEO, 0, sizeof NEO);
    NEO.rom = prom; NEO.rom_size = psize; NEO.rom_resident = prom ? psize : 0; NEO.bios = bios; prom_size = psize;
    page_at = ~0u; vbase = 0;
    frame_at = FRAME; lines_done = false; H.wlog = 0; H.nw = H.wmax = 0; H.pre_w = 0; H.has_v = 0; H.off = H.mod = 0; H.pal_hi = 0; H.pre_lim = vram_inplace ? 15 : 0;
    H.vram = NEO.vram; H.pal = NEO.pal; H.dirty_pal = NEO.dirty_pal;
    memset(page_slot, 0, sizeof page_slot); memset(slot_page, 0xff, sizeof slot_page); memset(slot_ref, 0, sizeof slot_ref); NEO.page_next = 0;
    NEO.bank_base = 0x100000;
    H.watchdog_at = ~0ull;
    NEO.irq3_pending = 1;
    NEO.next_vbl = VBL_AT; NEO.next_aa = AA_AT;
    memset(NEO.dirty_pal, 1, sizeof NEO.dirty_pal);
    snapshot();   /* (no log yet: all of VRAM) */
    memset(&in, 0, sizeof in);
    if (!handler_of[0] && !handler_of[0xffff])
        for (unsigned i = 0; i < irqt_ndecode; i++) {          /* MAME init_decode_table */
            uint16_t v = irqt_decode[i][0], mk = irqt_decode[i][1], hs = irqt_decode[i][2], c = 0;
            do { if (!handler_of[v | c]) handler_of[v | c] = hs; c = (uint16_t)(((c | mk) + 1) & ~mk); } while (c);
        }
    if (calendar) upd4990a_init(calendar[0] << 8 | calendar[1], calendar[2], calendar[3], calendar[4], calendar[5], calendar[6], calendar[7]);
    else upd4990a_init(2000, 1, 1, 7, 0, 0, 0);
    sndp_init(); reply = 0;
    sched_init(); sched_z80.run = z_run; sched_z80.idle_until = sndp_next;
    d_counter = 0; pending2 = 0; pend2_at = 0; sched_irq2.ctrl = 0; sched_irq2.period = 2;
    nhw_cyc = nhw_seen = RESET_CYCLES;                  /* the power-on reset */
    mask = 7; rearm();
}
