/* nhw.h: the Neo Geo hardware for the native KOF98 (docs/PLAN_NATIVO.md, phase N2). Owner: lane B; used by
 * lane A's --native code and lane C. Changes go through lane B (PLAN_NATIVO.md, Coordinación).
 *
 * Contract
 * - The native code calls nhw for every 68000 access it cannot resolve to work RAM (nram.h, lane A) or to the
 *   P ROM / BIOS: one call per access, in program order, with the 68000 address (24 bits) and the access size
 *   (the hottest writes: the inline functions below, in the same order).
 *   No timeslices and no scheduler: the time of an access is nhw_cyc (below), read only where the hardware's
 *   answer depends on it.
 * - Same answers as neo_hw.c (MAME 0.264 neogeo.cpp, machine mv1_fixed, kof98) for the same sequence of accesses;
 *   whatever the per-frame layer cannot answer the way MAME does is counted in nhw_unmodelled() with its address,
 *   never guessed (CLAUDE.md).
 * - Long accesses are two word accesses, high word first, as the recompiler's mr32/mw32 (m68k_rt.h).
 * - Byte accesses use the 68000's byte lanes: an even address is the high byte of the bus word.
 *
 * Address map (what goes through nhw; neo_hw.c holds the decoding):
 *   0x000100-0x000103  kof98's protection (MAME kof98_prot): the words read there depend on the last write of
 *                      0x0090 / 0x00f0 to 0x20aaaa, so these ROM reads go through nhw too
 *   0x200000-0x2fffff  cartridge: reads are the P ROM's switchable bank (nhw_bank); writes to 0x2ffff0-0x2fffff
 *                      select the bank, a word write to 0x20aaaa is the protection's, other writes are ignored
 *   0x300000           P1 / DSW (read); watchdog kick (byte write to the low byte, 0x300001)
 *   0x300080           TEST, JAMMA sense
 *   0x320000           read: high byte the sound reply latch (snd_proto), low byte coin / service bits 0-5 and
 *                      the uPD4990A's TP and DATA OUT in bits 6-7; write (high byte): the sound command
 *                      (snd_proto and lane C's kof_audio_latch)
 *   0x340000           P2
 *   0x380000           SYSTEM (start, select); writes 0x380001-0x38007f: io_control (LEDs, coin counters and
 *                      lockouts, the uPD4990A's DATA IN / CLK / STB at 0x380050)
 *   0x3a0000-0x3a001f  system latch (odd addresses; write only): vectors BIOS/cartridge, fix source (SFIX/cart),
 *                      palette bank, shadow, SRAM lock, screen on/off
 *   0x3c0000-0x3c000f  LSPC: VRAM address, data and modulo, mode (auto-animation speed, timer control), timer
 *                      high/low, IRQ acknowledge, timer stop; reads: VRAM data, modulo, mode/line counter
 *   0x400000-0x401fff  palette RAM, current bank (mirrored to 0x7fffff)
 *   0xd00000-0xd0ffff  backup RAM (writes only while the system latch unlocks it)
 *   anything else      MAME's unmapped read (the word at the bus: neo_hw.c) / ignored write, counted
 *
 * Time (decision in docs/PLAN_NATIVO.md, "ciclos en modo nativo", from lane A's report lane-a 9c612bb):
 * - The native code counts 68000 cycles (a constant per basic block from m68k_cycles.py) in nhw_cyc, cycles
 *   since power-on, and keeps it current before every nhw access and at the checks below. Time-dependent reads
 *   take the time from it: the LSPC's line counter (0x3c0006 bits 15-7, read at 0x0a83bc in 0x0a836c about 22
 *   times a frame, by the RNG 0x0033a8 and at 0x009e96) comes out exact.
 * - Interrupts fall on their cycle: nhw_irq_at is the cycle from which the native code calls nhw_irq_take
 *   (IRQ1 raised at VBlank, as neo_hw: line 248 plus NEOGEO_VBLANK_IRQ_HTIM, one cycle earlier where MAME's
 *   scheduler ended a slice in the cycle before: neo_sched.c sched_vbl; the watchdog's reset); the native code
 *   compares nhw_cyc with it on backward branches and calls (546 of 6889 IRQ1 in chain_live7300 fall in the
 *   middle of the work, 464 in work-RAM code at 0x1008ac) and after changing its interrupt mask.
 * - MAME's scheduler decides three things the 68000 sees: that one-cycle-early raise, when the sound reply the
 *   Z80 side writes becomes visible (the BIOS's boot polls it) and the uPD4990A's slice aborts. nhw.c calls
 *   neo_sched.c (a model of its event order, run on demand up to a cycle, no CPU timeslices) where neo_hw.c does,
 *   with snd_proto as the sound side (as tools/recomp/hwproto.c).
 * - Not modelled, unused by the game per the captures: the LSPC timer (IRQ2: no write to 0x3c0008/a, bit 4 of
 *   0x3c0006 never set), IRQ3 after the boot's acknowledge. Counted in nhw_unmodelled.
 * - Checked by tools/check_nhw.sh: chain_live, chain_live7300 and chain_play from power-on with every hardware
 *   answer nhw's, identical to MAME (reads, writes, RAM at every IRQ1, video frames; framediff EQUAL BY FRAME).
 * - Video writes go to the picture with their line (from nhw_cyc), as neo_hw's frame log.
 */
#ifndef NHW_H
#define NHW_H
#include <stdbool.h>
#include <stdint.h>
#include "lspc.h"

/* ---- accesses (one call per 68000 access) ---- */
uint8_t  nhw_r8(uint32_t a);
uint16_t nhw_r16(uint32_t a);
void     nhw_w8(uint32_t a, uint8_t v);
void     nhw_w16(uint32_t a, uint16_t v);
static inline uint32_t nhw_r32(uint32_t a) { uint32_t h = nhw_r16(a); return h << 16 | nhw_r16(a + 2); }
static inline void     nhw_w32(uint32_t a, uint32_t v) { nhw_w16(a, (uint16_t)(v >> 16)); nhw_w16(a + 2, (uint16_t)v); }

/* The P ROM at byte offset off (0x000080-0x0fffff: off = address; 0x200000-0x2fffff: off = NEO.bank_base +
 * (address & 0xfffff)) without a call, when it is in memory: resident (below NEO.rom_resident) or in a 4 KB page
 * already in NEO.page_buf. NULL otherwise: then nhw_r8 / nhw_r16, which fetch the page (nhw.c rom_far, the only
 * thing it does besides the lookup) or report an offset past the P ROM as unmodelled. A word never crosses a
 * page (even offsets). Not for 0x000000-0x00007f (BIOS or P ROM by the system latch: nhw_bios_vectors) nor
 * 0x000100-0x000103 (kof98's protection reads, NEO.prot_state). nhw_page_slot is nhw.c's: slot + 1, 0 when
 * not cached, only set for pages below the P ROM's size; nhw_rom_ptr's pointer is valid until the next
 * nhw access (a fetch may reuse the slot). */
#include "../neo/neo_hw.h"
#define NHW_ROM_PAGES (0x800000u >> 12)
extern int16_t nhw_page_slot[NHW_ROM_PAGES];
static inline __attribute__((always_inline)) const uint8_t *nhw_rom_ptr(uint32_t off) {
    if (off < NEO.rom_resident) return NEO.rom + off;
    if (off < 0x800000u) { int s = nhw_page_slot[off >> 12] - 1; if (s >= 0) return NEO.page_buf + ((uint32_t)s << 12) + (off & 4095); }
    return 0;
}

/* the P ROM byte offset mapped at 0x200000 (bank select at 0x2ffff0), for native code in the banked area */
uint32_t nhw_bank(void);
/* the system latch's vector bit: true while 0x000000-0x00007f reads the BIOS's vectors */
bool nhw_bios_vectors(void);

/* ---- time (see above) ---- */
extern uint64_t nhw_cyc;      /* 68000 cycles since power-on, kept by the native code: the access's cycle */
/* with nhw_cyc, for every access: the latest cycle at which MAME can have run a timer before it (neo_hw.c
 * neo_hw_seen: the instruction start plus the microcode's offset, tools/m68k_irqtable.py; the same as nhw_cyc
 * where the instruction's tables give the same offset). Used where neo_hw.c uses it: the auto-animation counter
 * (0x3c0006 read, mode write), the IRQ acknowledge and the sound reply (0x320000 high byte). */
extern uint64_t nhw_seen;
/* the cycle from which the native code calls nhw_irq_take (0: at once; ~0: not before nhw_mask_changed): the
 * watchdog's reset, the next IRQ1 raise, or a pending interrupt the mask lets through */
extern uint64_t nhw_irq_at;
/* at an instruction boundary with nhw_cyc >= nhw_irq_at (nhw_cyc: the boundary, the end of the instruction just
 * run): mask = the SR's interrupt mask (bits 10-8), ipc = that instruction's PC, istart = its start cycle. MAME
 * takes IRQ1 after the instruction whose microcode reached its interrupt check at or after the raise (the
 * check's offset in the path given by ipc's opcode and nhw_cyc - istart: irqpoints.c, as neo_hw.c vbl_take):
 *   3: the watchdog's reset: nhw_cyc is now the reset's end (the count restarts where the timer fired, plus
 *      the 34 cycles of the reset); the native code sets SR 0x2700 and loads SSP / PC from 0 / 4 (BIOS vectors)
 *   1: take IRQ1 now: nhw_cyc includes the exception's 44 cycles and the VPA wait for the E clock; the native
 *      code pushes PC and SR, sets SR (S, mask 1) and runs the vector 0x64 handler
 *   0: not at this boundary: masked (the native code calls nhw_mask_changed when its mask changes) or not yet
 *      (nhw_irq_at is then 0: the next boundary asks again)
 * Frames that ended before nhw_cyc are handed to NEO.frame_end on the way. */
int nhw_irq_take(unsigned mask, uint32_t ipc, uint64_t istart);
/* for code that does not keep the access cycle itself (lane A's fallback interpreter): sets nhw_cyc and nhw_seen
 * for data access k (0 = the first) of the instruction at ipc that started at istart, from the microcode tables
 * (neo_hw.c neo_mc_access_offset / seen_offset); an offset the tables do not give (unknown or path-dependent)
 * leaves the instruction start and is counted in nhw_unmodelled as 0x10000000 | ipc */
void nhw_access_at(uint32_t ipc, int k, uint64_t istart);
/* the program word at pc as the 68000 fetches it (P ROM, BIOS and its vectors at 0-0x7f while the system latch
 * selects them, work RAM 0x100000-0x1fffff, the P ROM bank at 0x200000) */
uint16_t nhw_code_word(uint32_t pc);
void nhw_mask_changed(unsigned mask);   /* move to SR, andi / ori / eori to SR, RTE, STOP */

/* ---- the frame driver (src/kof_main.c with KOF_NATIVE) ---- */
/* the cabinet's controls for the next frame's reads, 1 = pressed (neo_hw.h neo_inputs_t's layout) */
typedef struct { uint8_t joy[2], start, coin, service, test, dsw; } nhw_inputs_t;
/* power-on: P ROM (tools/kof98_program.py layout: all resident, or prom NULL and its 4 KB pages through
 * NEO.rom_fetch set after the call) and BIOS; calendar: the power-on date as
 * build_kof98_romfs.py's calendar.bin (year high, year low, month, day, day of week, hour, minute, second), or
 * NULL for neo_hw.c's default. The state is neo_hw.h's NEO (the work RAM nram.h reads, the renderer's frame
 * hooks: NEO.frame_end, NEO.sound_latch for lane C's kof_audio_latch at the write, NEO.sound_reset at the watchdog's reset,
 * NEO.port for a checker's ports). */
void nhw_init(const uint8_t *prom, uint32_t prom_size, const uint8_t *bios, const uint8_t calendar[8]);
void nhw_set_inputs(const nhw_inputs_t *in);
const nhw_inputs_t *nhw_inputs(void);
/* the frame's video writes (neo_hw.c neo_hw_frame_log) and the state at its start (neo_hw_lspc_state) */
void nhw_frame_log(lspc_write_t *buf, int max);
/* the renderer's hook for a full log (nhw.c split_log): draw the frame's rows before line `line` from its start
 * state (nhw_frame_state) and the log's first nw entries; nhw then keeps what the rest of the frame needs. NULL: the
 * writes past the log are lost (NEO.wlost). nhw_fatal: a line's own writes do not fit in the log */
extern void (*nhw_frame_split)(int line, int nw);
extern void (*nhw_fatal)(const char *what, uint32_t a);
void nhw_frame_state(lspc_state_t *st);
/* the first and last entry of the frame's log that is not a VRAM write, as nhw_frame_state left them (no such entry:
 * lo > hi; 0 and nw - 1 when it did not look) */
extern int nhw_other_lo, nhw_other_hi;
/* on: the frame callback builds its picture on NEO.vram itself. nhw keeps no VRAM snapshot at the frame ends (a
 * pass over every write of every frame, pictures skipped or not); nhw_frame_state instead undoes the frame's log
 * on NEO.vram (lspc_write_t.old, newest first) and gives NEO.vram as the frame's start, and the caller must apply
 * the whole log to it again, in order, before the 68000 runs on (lspc_build_path does: kof_main.c video_frame),
 * which leaves NEO.vram as it was. Only the writes the picture needs undone are: those of the visible lines
 * (line >= LSPC_FIRST_LINE, the log's tail) and those to the fix map (NHW_UNDO_BEFORE_FIRST_LINE: lspc_build_path
 * compares them with VRAM for its fix cache). The others, before the first line, lspc_build_path applies before
 * it reads VRAM, so NEO.vram as given is the frame's start except at words whose last write before the first line
 * is already in. A frame with lost writes (or no log) gets a copy in NEO.snap_vram instead, NEO.vram untouched.
 * Off (the default): NEO.snap_vram is the frame's start, kept at every frame end. */
void nhw_frame_vram_inplace(bool on);
#define NHW_UNDO_BEFORE_FIRST_LINE(addr) ((unsigned)(addr) - 0x7000u < 0x500u)
/* the ports composed from the inputs (nhw_set_inputs), what nhw answers without NEO.port: for a checker's NEO.port
 * that sets the inputs at the read's cycle (kof_main.c, KOF_NATIVE with KOF_CHECK: the capture's controls) */
uint16_t nhw_port_word(uint32_t addr);
/* every read of the outside world (0x300000-0x35ffff, 0x380000-0x39ffff: ports, the sound reply, the calendar bits)
 * as the 68000 gets it: a = the word's (even) address, m = the byte lanes read (0xff00 even byte, 0x00ff odd byte,
 * 0xffff word), v = the word; NULL in production (a checker compares them with MAME's I/O log) */
extern void (*nhw_read_check)(uint32_t a, uint16_t m, uint16_t v);
/* an unmapped read: MAME's unmapped_r gives the word on the bus, which for kof98's only one (clr.b $3a000f)
 * is the next instruction's opcode; the native code knows it (NULL: counted in nhw_unmodelled) */
extern uint16_t (*nhw_unmapped)(uint32_t a);

/* ---- the hot accesses, inline (lane A's generated code, with the access's exact cycle: istart + K) ----
 * The same answers as nhw_w16 / nhw_w8 for the same access (they are what nhw_w16 / nhw_w8 run), without a call
 * or the address decoding: the generated code picks the function from the constant address. Word writes only;
 * any other access goes through nhw_r* / nhw_w*.
 *   nhw_vram_addr_w   word write, (a & 0xfe000e) == 0x3c0000: the VRAM address (no time involved)
 *   nhw_vram_data_w   word write, (a & 0xfe000e) == 0x3c0002: the VRAM data: the frame's write log with its
 *                     line, the write, the address plus the modulo
 *   nhw_vram_mod_w    word write, (a & 0xfe000e) == 0x3c0004: the modulo (no time involved)
 *   nhw_pal_w         word write, (a & 0xc00000) == 0x400000: palette RAM, current bank, with its log entry
 *   nhw_watchdog_w    byte write, (a & 0xfe0001) == 0x300001: the watchdog's kick; nhw_irq_at changes
 * The time-dependent ones take the cycle as an argument instead of nhw_cyc and take the slow path (a call that
 * sets nhw_cyc = cyc and does what nhw_w16 does) only at a boundary: a new frame, the log full or off. Nothing else they do depends on time (no interrupt is raised or taken by them). */
typedef struct nhw_hot {
    lspc_write_t *wlog; uint16_t nw, wmax;   /* the frame's write log (nhw_frame_log; wmax 0 without one, at most 65535) */
    /* 1: a VRAM write of the frame got no log entry (pre_lim below); with nw, whether the frame wrote anything to
     * the video (kof_main.c's unchanged pictures). In what int nw, wmax left free */
    uint8_t pre_w, has_v, pad_[2];   /* has_v (NHW_LIVE): the log may hold VRAM entries (set at each, cleared with the log) */
    uint16_t off, mod;          /* the VRAM address and modulo (the read latch is vram[off]: nhw.c video_r) */
    uint8_t pal_hi;             /* 0 or 0x10: the palette bank the system latch selects (pal_hi << 8: 0 or 0x1000) */
    /* in place (nhw_frame_vram_inplace): 15, else 0. A VRAM write whose log time / 128 is below it, outside the fix
     * map, gets no log entry: it is before the first visible line (time 1920 = 40 lines of 48 = line 16), and in
     * place nothing reads those entries (nhw_frame_state does not undo them, the build would write NEO.vram's own
     * value again; NHW_UNDO_BEFORE_FIRST_LINE's fix map ones are kept for lspc's fix cache) */
    uint8_t pre_lim;
    /* the fix map's rows a write changed since the last picture (nhw_frame_state takes them for lspc_state_t.fix_dirty):
     * bit k for rows 2k and 2k+1 of 0x7000-0x74ff (row = address & 31); in what was padding */
    uint16_t fix_rows;
    uint16_t *vram, *pal; uint8_t *dirty_pal;   /* NEO.vram, NEO.pal, NEO.dirty_pal */
    uint64_t frame_at;          /* the next frame end */
    uint64_t irq_t;             /* nhw_irq_at but for the watchdog: nhw_irq_at = min(irq_t, watchdog_at) */
    uint64_t watchdog_at;       /* the watchdog's reset (~0: not armed) */
} nhw_hot_t;
#ifdef N64
_Static_assert(sizeof(nhw_hot_t) == 56, "nhw_hot_t: fix_rows took the padding after pal_bank, pre_lim half of pal_bank, pre_w what nw/wmax gave up");
#endif
extern nhw_hot_t nhw_h;
/* a log entry's time while its frame runs (frame_at - FRAME <= cyc < frame_at): (cyc - frame start) / 16 in the
 * line field, made a line when the log is read (nhw.c log_lines; NEO_FRAME_CYCLES = 202752 = 264 lines of 768) */
#define NHW_LOG_TIME(cyc, frame_at) ((int16_t)(((uint32_t)((cyc) - (frame_at)) + 202752u) >> 4))
/* what a log entry's line field gets: the time, or with live VRAM (NHW_LIVE) the line itself (-24..239), which the
 * renderer reads during the frame (nhw_band) */
/* t / 48 for a 16-bit t without a division (the N64 build is -Os: GCC keeps DIVU there): (t * 43691) >> 21, exact
 * for every t below 65536 (43691 * 48 = 2^21 + 16, and 65535 * 16 < 2^21) */
#define NHW_DIV48(t) ((int)(((uint32_t)(uint16_t)(t) * 43691u) >> 21))
#ifdef NHW_LIVE
#define NHW_LOG_STAMP(cyc, frame_at) ((int16_t)(NHW_DIV48(NHW_LOG_TIME(cyc, frame_at)) - 24))
#else
#define NHW_LOG_STAMP(cyc, frame_at) NHW_LOG_TIME(cyc, frame_at)
#endif
/* the slow paths: nhw_cyc = cyc, then what nhw_w16 does for the same write (frames ended on the way, the line
 * worked out, the log entry or a lost write) without its address decoding */
void nhw_vram_data_slow(uint16_t v, uint64_t cyc);
void nhw_pal_slow(uint32_t a, uint16_t v, uint64_t cyc);
/* (always_inline: in the generated code built with -Os, plain inline left nhw_vram_data_w a function of its own) */
#define NHW_WATCHDOG_SLICE 1622014u   /* neo_hw.c: floor((3244030 * 41666666666) / 83333333333) */

static inline __attribute__((always_inline)) void nhw_vram_addr_w(uint16_t v) { nhw_h.off = (v & 0x8000) ? (uint16_t)(v & 0x87ff) : v; }
static inline __attribute__((always_inline)) void nhw_vram_mod_w(uint16_t v) { nhw_h.mod = v; }
#ifdef NHW_LIVE
/* Live VRAM with the beam guard (docs/ARQ_NATIVA.md 3.2, step 4): no VRAM log and no undo. A write is applied at
 * once; one in a visible line (time >= 1920, line 16) that changes the word goes first to nhw_live_vram (nhw.c),
 * which has the renderer build the rows MAME has drawn by then when the word is read by one of them (nhw_band),
 * and logs the SCB3 writes the rows not built yet still need. The log keeps the palette, latch and mode entries. */
void nhw_live_vram(unsigned o, uint16_t v, uint64_t cyc);
extern int nhw_live_rows;                 /* the rows the renderer has built in this frame (nhw_band sets it) */
extern void (*nhw_band)(int rows);        /* build rows nhw_live_rows..rows-1 from the VRAM as it is now */
static inline __attribute__((always_inline)) void nhw_vram_data_w(uint16_t v, uint64_t cyc) {
    nhw_hot_t *h = &nhw_h;
    if (__builtin_expect(cyc >= h->frame_at, 0)) { nhw_vram_data_slow(v, cyc); return; }
    unsigned o = h->off; uint16_t old = h->vram[o];
    if (v != old) {
        if ((uint16_t)NHW_LOG_TIME(cyc, h->frame_at) >= 1920u) nhw_live_vram(o, v, cyc);
        if (__builtin_expect(o - 0x7000u < 0x500u, 0)) h->fix_rows |= (uint16_t)(1u << ((o >> 1) & 15));
        h->vram[o] = v; h->pre_w = 1;   /* (pre_w: the frame changed the VRAM; kof_main.c's unchanged pictures) */
    }
    h->off = (uint16_t)((o & 0x8000) | ((o + h->mod) & 0x7fff));
}
/* a run of n data port writes, step cycles apart (nh_vbatch): when all are before the frame's end (no slow path),
 * nhw_vram_data_w's n calls with the hot fields in locals; the state written back before nhw_live_vram */
static inline __attribute__((always_inline)) int nhw_vram_run_ok(unsigned n, uint64_t cyc, unsigned step) {
    return cyc + (uint64_t)step * (n - 1) < nhw_h.frame_at;
}
/* the leading k writes of such a run (all before the frame's end) that take none of NHW_VRAM_RUN's branches but the
 * store of a changed word: the modulo 1, the words before the VRAM address wraps (bit 15 kept, the low 15 bits
 * 0x7fff -> 0), none in the fix's 0x7000-0x74ff, each at a time (NHW_LOG_TIME) before 1920, where a changed word
 * only goes to the VRAM (u = time << 4 + the low bits: u0 + step j < 30720). nhw_vram_run_copy/fill (nhw.c) do
 * them as the run's k first writes leave the VRAM, the address and pre_w, then the rest with NHW_VRAM_RUN. */
static inline __attribute__((always_inline)) unsigned nhw_vram_plain_n(unsigned n, uint64_t cyc, unsigned step) {
    const nhw_hot_t *h = &nhw_h;
    unsigned o = h->off, lo = o & 0x7fffu;
    uint32_t u0 = (uint32_t)(cyc - h->frame_at) + 202752u;
    if (h->mod != 1u || u0 >= 30720u) return 0;
    /* ceil((30720 - u0) / step), at most n: n where its last write is still before 30720 (no DIVU) */
    unsigned k = u0 + step * (n - 1u) < 30720u ? n : (30720u - u0 + step - 1u) / step;
    if (k > n) k = n;
    if (k > 0x8000u - lo) k = 0x8000u - lo;
    if (o < 0x7500u && o + k > 0x7000u) k = o >= 0x7000u ? 0 : 0x7000u - o;
    return k;
}
#define NHW_VRAM_RUN(n, cyc, step, j, GET) do { \
    nhw_hot_t *h_ = &nhw_h; \
    unsigned o_ = h_->off, m_ = h_->mod, fr_ = h_->fix_rows, pw_ = 0, n_ = (n), st_ = (step); \
    uint16_t *vr_ = h_->vram;   /* (in a local: the VRAM stores could alias h_) */ \
    const uint64_t c0_ = (cyc); \
    uint32_t u_ = (uint32_t)(c0_ - h_->frame_at) + 202752u;   /* NHW_LOG_TIME's, before its >> 4 */ \
    for (unsigned j = 0; j < n_; j++, u_ += st_) { \
        uint16_t d_ = (uint16_t)(GET), old_ = vr_[o_]; \
        if (d_ != old_) { \
            if ((uint16_t)(u_ >> 4) >= 1920u) { \
                h_->off = (uint16_t)o_; h_->fix_rows = (uint16_t)fr_; if (pw_) h_->pre_w = 1; \
                nhw_live_vram(o_, d_, c0_ + (uint64_t)st_ * j); fr_ = h_->fix_rows; vr_ = h_->vram; } \
            if (__builtin_expect(o_ - 0x7000u < 0x500u, 0)) fr_ |= 1u << ((o_ >> 1) & 15); \
            vr_[o_] = d_; pw_ = 1; \
        } \
        o_ = (o_ & 0x8000) | ((o_ + m_) & 0x7fff); \
    } \
    h_->off = (uint16_t)o_; h_->fix_rows = (uint16_t)fr_; if (pw_) h_->pre_w = 1; } while (0)
/* NHW_VRAM_RUN of n words (nhw_vram_run_ok's run) of the 68000's RAM at src (its byte order), or n times v */
void nhw_vram_run_copy_x(const uint16_t *src, unsigned n, uint64_t cyc, unsigned step);
/* rows times: the address port set to o (then o + ostep...), n words from src (then src + sstep bytes...) to the data
 * port, all at cyc: 1 done (the modulo 1, before the first visible line, in the sprites' tile lists, 8-byte blocks);
 * 0 nothing done */
int nhw_vram_rows(const uint16_t *src, uint32_t sstep, unsigned n, unsigned rows, unsigned o, unsigned ostep, uint64_t cyc);
/* the leading words of such a copy that are the VRAM's own already (with the modulo 1, the words before the low 15
 * bits of the address wrap): NHW_VRAM_RUN only moves the address on for each, at any time before the frame's end
 * (no nhw_live_vram, no fix_rows mark, no pre_w; nhw_vram_plain_n's and nhw.c's paths the same). 4 at a time where
 * the source and the VRAM have the same place in 8 bytes, the first one that differs found word by word. */
typedef uint64_t nhw_same_u64 __attribute__((may_alias));
static inline __attribute__((always_inline)) unsigned nhw_vram_same_n(const uint16_t *src, unsigned n) {
    const nhw_hot_t *h = &nhw_h;
    unsigned o = h->off, i = 0;
    if (h->mod != 1u || (o & 0x7fffu) + n > 0x8000u) return 0;
    const uint16_t *d = h->vram + o;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    if (!(((uintptr_t)d ^ (uintptr_t)src) & 7u)) {
        for (; i < n && ((uintptr_t)(d + i) & 7u); i++) if (d[i] != src[i]) return i;
        for (; i + 4u <= n; i += 4u) if (*(const nhw_same_u64 *)(d + i) != *(const nhw_same_u64 *)(src + i)) break;
    }
    for (; i < n; i++) if (d[i] != src[i]) return i;
#else
    for (; i < n; i++) if (d[i] != __builtin_bswap16(src[i])) return i;
#endif
    return i;
}
/* the run: its leading words that do not change the address moved past, the rest nhw.c's nhw_vram_run_copy_x */
static inline __attribute__((always_inline)) void nhw_vram_run_copy(const uint16_t *src, unsigned n, uint64_t cyc, unsigned step) {
    unsigned k = nhw_vram_same_n(src, n);
    if (k) {
        nhw_h.off = (uint16_t)((nhw_h.off & 0x8000u) | ((nhw_h.off + k) & 0x7fffu));
        if (k == n) return;
        src += k; n -= k; cyc += (uint64_t)step * k;
    }
    nhw_vram_run_copy_x(src, n, cyc, step);
}
void nhw_vram_run_fill(uint16_t v, unsigned n, uint64_t cyc, unsigned step);
#else
static inline __attribute__((always_inline)) void nhw_vram_data_w(uint16_t v, uint64_t cyc) {
    nhw_hot_t *h = &nhw_h;
    if (__builtin_expect(cyc >= h->frame_at || h->nw >= h->wmax, 0)) { nhw_vram_data_slow(v, cyc); return; }
    unsigned o = h->off;
    unsigned t = (uint16_t)NHW_LOG_TIME(cyc, h->frame_at);
    if ((t >> 7) >= h->pre_lim || o - 0x7000u < 0x500u) {
        lspc_write_t *w = &h->wlog[h->nw++];
        uint16_t old = h->vram[o];
        w->line = (int16_t)t; w->kind = LSPC_W_VRAM; w->addr = (uint16_t)o; w->data = v; w->old = old;
        if (__builtin_expect(o - 0x7000u < 0x500u, 0) && v != old) h->fix_rows |= (uint16_t)(1u << ((o >> 1) & 15));
    } else h->pre_w = 1;   /* before the first line, unlogged (pre_lim) */
    h->vram[o] = v;
    h->off = (uint16_t)((o & 0x8000) | ((o + h->mod) & 0x7fff));
}
/* A run of n VRAM data writes at cycles cyc, cyc + step, ..., cyc + (n - 1) step (one copy or fill instruction
 * repeated): nhw_vram_run_ok says whether none of n calls of nhw_vram_data_w would take its slow path (the last
 * cycle before the frame's end, room in the log for all n: each write adds at most one entry, so nw < wmax before
 * each); then NHW_VRAM_RUN does the n writes as nhw_vram_data_w does, word j the value of GET (an expression in j),
 * with the hot fields in locals (the VRAM and log stores could alias them). Otherwise the caller makes the calls. */
static inline __attribute__((always_inline)) int nhw_vram_run_ok(unsigned n, uint64_t cyc, unsigned step) {
    return cyc + (uint64_t)step * (n - 1) < nhw_h.frame_at && nhw_h.nw + n <= nhw_h.wmax;
}
#define NHW_VRAM_RUN(n, cyc, step, j, GET) do { \
    nhw_hot_t *h_ = &nhw_h; \
    unsigned o_ = h_->off, m_ = h_->mod, nw_ = h_->nw, lim_ = h_->pre_lim, fr_ = h_->fix_rows, pw_ = 0, n_ = (n), st_ = (step); \
    uint16_t *vr_ = h_->vram; lspc_write_t *wl_ = h_->wlog; \
    uint32_t u_ = (uint32_t)((cyc) - h_->frame_at) + 202752u;   /* NHW_LOG_TIME's, before its >> 4 */ \
    for (unsigned j = 0; j < n_; j++, u_ += st_) { \
        uint16_t d_ = (uint16_t)(GET), t_ = (uint16_t)(u_ >> 4); \
        if ((unsigned)(t_ >> 7) >= lim_ || o_ - 0x7000u < 0x500u) { \
            lspc_write_t *e_ = &wl_[nw_++]; uint16_t old_ = vr_[o_]; \
            e_->line = (int16_t)t_; e_->kind = LSPC_W_VRAM; e_->addr = (uint16_t)o_; e_->data = d_; e_->old = old_; \
            if (__builtin_expect(o_ - 0x7000u < 0x500u, 0) && d_ != old_) fr_ |= 1u << ((o_ >> 1) & 15); \
        } else pw_ = 1; \
        vr_[o_] = d_; \
        o_ = (o_ & 0x8000) | ((o_ + m_) & 0x7fff); \
    } \
    h_->off = (uint16_t)o_; h_->nw = (uint16_t)nw_; h_->fix_rows = (uint16_t)fr_; if (pw_) h_->pre_w = 1; } while (0)
#endif
static inline __attribute__((always_inline)) void nhw_pal_w(uint32_t a, uint16_t v, uint64_t cyc) {
    nhw_hot_t *h = &nhw_h;
    if (__builtin_expect(cyc >= h->frame_at || h->nw >= h->wmax, 0)) { nhw_pal_slow(a, v, cyc); return; }
    uint16_t i = (uint16_t)((a & 0x1fff) >> 1);
    unsigned b = (h->pal_hi << 8) + i;
    lspc_write_t *w = &h->wlog[h->nw++];
    w->line = NHW_LOG_STAMP(cyc, h->frame_at); w->kind = LSPC_W_PALETTE; w->addr = i; w->data = v; w->old = 0;
    h->pal[b] = v; h->dirty_pal[b >> 6] = 1;
}
static inline __attribute__((always_inline)) void nhw_watchdog_w(uint64_t cyc) {
    uint64_t t = cyc + NHW_WATCHDOG_SLICE + 1;
    nhw_h.watchdog_at = t;
    nhw_irq_at = nhw_h.irq_t < t ? nhw_h.irq_t : t;
}

/* ---- measurement (N64: the DEBUG overlay's NHW) ---- */
/* COUNT ticks spent in nhw_irq_take (the interrupt polls: IRQ1 raise, frame ends and their snapshot, the sound
 * side's scheduler), less the frame callback's; the caller reads and clears it. 0 on the host. */
extern uint32_t nhw_poll_ticks;

/* ---- checks ---- */
/* the first access the per-frame layer could not answer as MAME (0: none); bit 31 set for a write, 0x40000000 an IRQ1
 * boundary the tables do not give, 0x20000000 IRQ3 taken, 0x10000000 an access offset (nhw_access_at) */
uint32_t nhw_unmodelled(void);

#endif
