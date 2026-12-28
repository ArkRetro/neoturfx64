/* kof98.z64 (docs/INTEGRATION.md): the first cartridge where the game runs
 * live. The recompiled 68000 program of the user's ROM (lane A: build/recomp_ovl,
 * src/neo/ hardware layer, cold code in cartridge overlays) runs from power-on;
 * every frame the layer hands over (frame_end: the LSPC state at the frame's
 * start and each video write with its line) is drawn by lane B's pipeline
 * (lspc_build_path, rdp_lspc_draw, the RSP colour pass) and shown. The sound
 * side runs live: lane C's snd_cpu (the recompiled sm1 and m1 Z80 code and
 * the YM2610 model) in MAME's scheduler (src/neo/neo_sched.c, lane A's glue
 * tools/recomp/hwsnd.c); the 68000 reads the Z80's reply from it, and its
 * samples go to the AI. The input ports are composed from the N64 pads
 * (neo_hw_port_word), with the temporary mapping
 *   Neo Geo A/B/C/D = N64 B / A / C-left / C-down, START = Start, joystick =
 *   D-pad (docs/CONTROLES.md; port 1: player 1, port 2: player 2); coin = Z
 *   (pending in docs/CONTROLES.md).
 * The validation build (kof98-check.z64, -DKOF_CHECK; its files in
 * build/kof98/romfs-check) checks against a MAME 0.264 capture of the same
 * power-on with no controls (build/cap/chain_live), while it lasts: at every vertical-blank interrupt
 * the 68000 cycle count against MAME's (rom:/irq.bin), and the work RAM's
 * CRC-32 every 60 interrupts; the pictures of the captured frames
 * (rom:/expect.bin) against MAME's CRC; the reply byte the 68000 reads and
 * the input ports against MAME's (rom:/ext.bin, read order,
 * tools/recomp/hwchain.c HWCHAIN_EXT_OUT); every Z80 I/O access (port, value,
 * time) against MAME's power-on log (rom:/z80io.bin, lane C's capture). The
 * game runs on past the capture; the test ends at frame KOF_END_FRAME. The
 * production build (kof98.z64) has none of those files and runs until the
 * 68000 reaches code the port does not run. Every 60 frames a KOF LIVE line
 * gives the times per frame. */
#include <libdragon.h>
#include <malloc.h>
#include <string.h>
#include "m68k_rt.h"
#include "neo/neo_hw.h"
#include "neo/upd4990a.h"
#include "neo_vi.h"
#include "lspc.h"
#include "rdp_lspc.h"
#include "lspc_win.h"
#include "spr_cache.h"
#ifdef KOF_BOOT_BLOCKS
#include "boot_blocks.h"   /* build/native: the BIOS's first picture's sprite blocks, from the ROM (tools/boot_blocks.c) */
#endif
#include "colour.h"
#include "audio/snd_cpu.h"
#include "neo/neo_sched.h"
#include "hwz80.h"
#include "blk_read.h"
#include "kof_save.h"
#include "kof_save_watch.h"
#include "diag/bootstage.h"
#include "kof_options.h"
#include "kof_reset.h"
#if defined KOF_P1_PLAY || defined KOF_P1_SND
#include "audio/p3_sound.h"
#endif
/* kof98-native.z64 (not its check, replay or bench builds): the backup RAM in the FlashRAM (src/kof_save.c) and the
 * soft DIP screen (src/kof_options.c) */
#if defined KOF_NATIVE && !defined KOF_CHECK && (!defined KOF_REPLAY || defined KOF_REPLAY_SAVE) && !defined KOF_BENCH_AUTO && (!defined KOF_P1 || defined KOF_P1_PLAY)
#define KOF_SAVE 1   /* (make KOF_REPLAY_SAVE=1: a replay with it too, to test the save against a capture's nvram) */
#endif
#include "neogeo_logo.h"
#include "kof_debug.h"
/* the P ROM the cartridge pages (Makefile GAME_PROM_SIZE, tools/game.py prom_size: pulstar 0x300000, kof98's 5 MB) */
#ifndef GAME_PROM_SIZE
#define GAME_PROM_SIZE 0x500000
#endif
#ifndef GAME_NAME
#define GAME_NAME "KOF98"
#endif
#ifdef KOF_NATIVE
/* KOF_NATIVE=1 (docs/PLAN_NATIVO.md N1/N2): lane A's native kof98 code on src/native/nhw.c in place of the
 * recompiled 68000 code on neo_hw.c. The native code runs from the reset vector and never returns; every frame
 * nhw ends (at its cycle, from the native code's nhw accesses and interrupt checks) comes to frame_cb through
 * NEO.frame_end, as with neo_hw: pacing, picture (the progressive frameskip), pads, statistics. */
/* Sound: kof98-native, the production side (WAV64 / Opus, src/audio/kof_audio.c); with KOF_SOUND_EXACT (Pulstar's
 * cartridge, docs/AUDIO.md P4) the live sound side on nhw as tools/recomp/nathost.c NATHOST_Z80 runs it: the
 * recompiled m1 and sm1 (snd_cpu.c behind tools/recomp/hwsnd.c) and the YM2610 in the scheduler */
#include "native/nhw.h"
#define neo_hw_lspc_state nhw_frame_state
#define neo_hw_frame_log nhw_frame_log
void kof98_native_reset(void);   /* lane A: the power-on reset, then the program (never returns) */
#endif
extern uint32_t lspc_prof[8], lspc_stat[4];


m68k_t R;
uint32_t recomp_step(uint32_t pc);

#ifndef KOF_CACHE_SLOTS
#define KOF_CACHE_SLOTS 3072              /* sprite block cache at most, 1 KiB each (src/main.c); less if the heap is short */
#endif
#define HEAP_RESERVE (128 * 1024)         /* heap left free after the sprite cache (newlib, audio streams) */
#define MAX_WRITES 8192
#define MAX_PAL_WRITES 2048              /* colour.c's own limit */
/* the AI at the YM2610's output rate (8 MHz / 144 = 55 555 Hz; the AI divider gives the nearest it can): MAME
 * resamples its streams to the host's rate instead (sound.cpp), not done here (docs/INTEGRATION.md, pending) */
#define AUDIO_RATE 55555
#if defined KOF_CHECK && !defined KOF_END_FRAME
#ifdef KOF_NATIVE
#define KOF_END_FRAME 0xffffffffu         /* kof98-native-check: the end of the capture's interrupts (ncheck_irq) */
#else
#define KOF_END_FRAME 7200                /* the test's end: 1200 frames past the capture's last one */
#endif
#endif

static volatile int stopped;
/* why the run ended: the captured outside world is over, or the 68000 reached what the port does not run yet */
static const char *stop_why = "end of the test (KOF_END_FRAME)";   /* (KOF_CHECK) */ static uint32_t stop_at;
static void screen_text(const char *a, const char *b);
#ifdef KOF_P1
#include "kof_crash.h"
__attribute__((weak)) bool p1_pre_idle(uint32_t vi_at);   /* src/native/p1_ovl.c */
#define fail(w, a) kof_crashf("%s %08lx", (w), (unsigned long)(a))   /* (PC and RA: the caller's) */
static __attribute__((unused)) void fail_fn(const char *what, uint32_t a) { fail(what, a); }
#else
static void fail(const char *what, uint32_t a) {
    static char m[48]; snprintf(m, sizeof m, "%s %08lx", what, (unsigned long)a);
    debugf("KOF ERROR: %s\n", m);
    screen_text(GAME_NAME " STOPPED", m);
    for (;;) {}
}
#define fail_fn fail
#endif
#include "diag/stacktest.h"
uint32_t m68k_exception(uint32_t vector, uint32_t return_pc) { (void)vector; R.pc = return_pc; return PC_FAULT; }
void m68k_reset_instruction(void) { fail("RESET instruction", R.pc); }

/* the first MAX bytes of a plain file */
static __attribute__((unused)) void *load_part(const char *name, int *size, int max) {   /* (unused with KOF_NATIVE) */
    int fh = dfs_open(name);
    if (fh < 0) fail(name, 0);
    int n = dfs_size(fh);
    if (max && n > max) n = max;
    void *p = memalign(16, (size_t)n + 16);
    if (!p) fail("memory", (uint32_t)n);
    if (dfs_read(p, 1, n, fh) != n) fail("dfs_read", 0);
    dfs_close(fh);
    data_cache_hit_writeback(p, (unsigned)n);
    if (size) *size = n;
    return p;
}
/* a whole file through asset_load: kof98.z64's are libdragon assets (level 2, aPLib; tools/build_kof98_romfs.py),
 * the check build's capture logs plain files */
static void *load(const char *name, int *size) {
    char path[64]; snprintf(path, sizeof path, "rom:/%s", name);
    int fh = dfs_open(name);
    if (fh < 0) fail(name, 0);
    dfs_close(fh);
    int n;
    void *p = asset_load(path, &n);
    if (!p) fail("memory", 0);
    data_cache_hit_writeback(p, (unsigned)n);
    if (size) *size = n;
    return p;
}
static uint32_t be32(const uint8_t *p) { return (uint32_t)(p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]); }

/* ---- 68000 side (as src/cpu_main.c) ---- */
/* the whole P ROM, the fixed 1 MB included, through neo_hw's 4 KB page cache (rom_resident 0, as cpu_main.c;
 * any count is exact, docs/CPU.md 7) */
#define PAGE_SLOTS 128
/* the native build's page cache takes more pages, up to PAGE_SLOTS_MAX, while the sprite cache keeps at least
 * KOF_MIN_SLOTS slots (the first frame with the attract's 641 blocks fits; combat pins at most about 142): with 176
 * pages and CLOCK every page of an ares playtest was loaded once (src/native/nhw.c rom_far) */
#define PAGE_SLOTS_MAX 176
#ifndef KOF_MIN_SLOTS
#define KOF_MIN_SLOTS 700
#endif
/* the native build's fewest pages: PAGE_SLOTS less the second pen surface's pages (video_frame_x: 320 x 224 x 2 =
 * 143360 bytes, 35 pages), so the sprite cache keeps the slots it had with one surface; pages only change the time
 * (a page not in memory is read again: rom_far) */
#define NAT_PAGE_SLOTS_MIN (PAGE_SLOTS - (LSPC_SCREEN_W * LSPC_SCREEN_H * 2 + 4095) / 4096)
static int page_slots = PAGE_SLOTS;
/* rom:/p.blk: the P ROM in 4 KB pages, each compressed on its own (src/blk_pack.h); a page is decoded straight into
 * its slot: the decoder may write 8 bytes past it, the next slot's first 8 (put back) or the 16 bytes the slots are
 * allocated with beyond the last (a 4 KB copy less a page: about 1 % of a combat window with 48 page loads) */
static blk_pack_t prom_blk;
static uint8_t page_stg[4096 + 32] __attribute__((aligned(16)));
static uint32_t page_loads;
/* the slow-frame figures (KOF SLOW, frame_cb): this frame's P ROM pages, overlay groups and sound commands, and
 * their ticks */
enum { SL_PAGE, SL_OVL, SL_LATCH, SL_Z80, SL_N };
static uint32_t sl_n[SL_N], sl_t[SL_N];
#if defined(KOF_SLOW_DETAIL) && (!defined(KOF_NATIVE) || defined(KOF_CHECK))
#undef KOF_SLOW_DETAIL   /* kof98-native.z64 only */
#endif
#ifdef KOF_SLOW_DETAIL
/* make KOF_SLOW_US=N (diagnostic): a KOF SLOWX line for each frame over N us with all its parts. The interval a frame's
 * line covers (frame_cb to frame_cb) holds the previous frame's video, sound feed and display wait (sv_*, set by
 * video_frame/video_skip) and this frame's native code; the native overlay loads are timed through
 * --wrap=nat_ovl_fetch (Makefile) */
static uint32_t sv_video, sv_audio, sv_wait, sv_built, sl_novl_n, sl_novl_t;
/* loads of a page or group already loaded before (evicted and asked for again): this frame's and the run's */
static uint8_t seen_page[GAME_PROM_SIZE / 4096 / 8], seen_group[4096 / 8];
static uint32_t sl_page_re, sl_novl_re, run_pages, run_page_re, run_novl, run_novl_re;
static uint16_t sl_pages[64]; static uint32_t sv_copy, sv_build, sv_colour, sv_draw, sv_line;
void *__real_nat_ovl_fetch(int g, int w);
void *__wrap_nat_ovl_fetch(int g, int w) {
    uint32_t t0 = TICKS_READ(); void *p = __real_nat_ovl_fetch(g, w); sl_novl_n++; sl_novl_t += TICKS_READ() - t0;
    run_novl++; if (seen_group[g >> 3] >> (g & 7) & 1) { sl_novl_re++; run_novl_re++; } seen_group[g >> 3] |= (uint8_t)(1 << (g & 7));
    return p;
}
#endif
extern uint64_t m68k_interp_insns __attribute__((weak));
#ifdef KOF_PROF
/* PC sampler (diagnostic build, make KOF_PROF=from,to): the interrupted MIPS PC every 100 us while frames
 * [from, to) run, in 32-byte buckets (functions start 32-byte aligned: a bucket is one function's); the top ones as KOF PROF lines (map them with mips64-elf-nm on the ELF) */
#define PROF_N 16384   /* 64 KB: 256 KB took sprite cache slots enough for frame 132 to fail */
static uint32_t prof_pc[PROF_N], prof_n; static volatile bool prof_on;
/* KOF_PROF_LATE_US=N: only the samples of the 68000's part (outside video_frame) past N us into it (what the slow
 * frames do past the usual) */
static volatile bool prof_in_video; static volatile uint32_t prof_cpu_t0;
static void prof_tick(int ovfl) { (void)ovfl;
#ifdef KOF_PROF_LATE_US
    if (prof_in_video || TICKS_READ() - prof_cpu_t0 < TICKS_FROM_US(KOF_PROF_LATE_US)) return;
#endif
    if (prof_on && prof_n < PROF_N) prof_pc[prof_n++] = (uint32_t)C0_EPC(); }
static int prof_cmp(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }
static void prof_dump(void) {
    prof_on = false;
    for (uint32_t i = 0; i < prof_n; i++) prof_pc[i] &= ~31u;
    qsort(prof_pc, prof_n, 4, prof_cmp);
    debugf("KOF PROF samples=%lu\n", (unsigned long)prof_n);
    for (int k = 0; k < 1000; k++) {
        uint32_t best = 0, bn = 0;
        for (uint32_t i = 0; i < prof_n;) { uint32_t j = i; while (j < prof_n && prof_pc[j] == prof_pc[i]) j++; if (j - i > bn && prof_pc[i]) { bn = j - i; best = i; } i = j; }
        if (!bn) break;
        uint32_t pc = prof_pc[best];
        debugf("KOF PROF %08lx %lu\n", (unsigned long)pc, (unsigned long)bn);
        for (uint32_t i = best; i < best + bn; i++) prof_pc[i] = 0;
    }
}
#endif
#ifndef KOF_SLOW_US
#define KOF_SLOW_US 500000u
#endif
#include "native/feed_poll.h"
static void rom_fetch(uint8_t *dst, uint32_t off, uint32_t len) {
    uint32_t t0 = TICKS_READ();
    page_loads++;
    uint8_t next[8]; memcpy(next, dst + 4096, 8);
    if (len != 4096 || (off & 4095) || !blk_read(&prom_blk, off >> 12, dst, page_stg)) fail("p.blk", off);
    memcpy(dst + 4096, next, 8);
    sl_n[SL_PAGE]++; sl_t[SL_PAGE] += TICKS_READ() - t0;
    p1_feed_poll();   /* (a scene load reads many pages in one step: the sound fed meanwhile, src/native/feed_poll.h) */
#ifdef KOF_SLOW_DETAIL
    { uint32_t pg = off >> 12; run_pages++;
      if (sl_n[SL_PAGE] <= 64) sl_pages[sl_n[SL_PAGE] - 1] = (uint16_t)pg;
      if (seen_page[pg >> 3] >> (pg & 7) & 1) { sl_page_re++; run_page_re++; } seen_page[pg >> 3] |= (uint8_t)(1 << (pg & 7)); }
#endif
}
static int ovl_count; static uint32_t ovl_loads;
#ifndef KOF_NATIVE
/* the recompiled code's overlays (rom:/ovl.bin, lane A's build/recomp_ovl); the native build has its own
 * (novl.bin, nat_nhw.c) and neither the windows nor ovl.bin */
#include "ovl_cfg.h"
uint8_t recomp_ovl_windows[RECOMP_OVL_WINDOWS * RECOMP_OVL_WINDOW_BYTES] __attribute__((aligned(16)));
static uint32_t ovl_cart; static const uint8_t *ovl_head;
static int ovl_resident[RECOMP_OVL_WINDOWS];
void recomp_find_flush(void);
extern int decompress_aplib_full_inplace(const uint8_t *in, size_t cmp_size, uint8_t *out, size_t size);
uint32_t recomp_ovl_call(int g, uint32_t pc) {
    const uint8_t *e = ovl_head + 16 + 12 * g;
    uint32_t w = be32(e + 8) & 0xff;          /* the window ovl.bin gives the group (tools/link_cpu_overlays.py) */
    uint8_t *win = recomp_ovl_windows + w * RECOMP_OVL_WINDOW_BYTES;
    if (ovl_resident[w] != g + 1) {
        uint32_t t0 = TICKS_READ();
        /* 'KOVZ' (tools/asset_blocks.c ovl): the group's image compressed with libdragon's level 2 (aPLib), read to
         * the window's end and decoded in place behind the PI DMA, unless stored raw */
        uint32_t off = be32(e), n = be32(e + 4), stored = be32(e + 8) >> 8;
        if (stored == n) {
            data_cache_hit_writeback_invalidate(win, n);
            dma_read(win, ovl_cart + off, n);
        } else {
            uint32_t at = (RECOMP_OVL_WINDOW_BYTES - stored) & ~7u;
            data_cache_hit_writeback_invalidate(win, RECOMP_OVL_WINDOW_BYTES);
            /* the PI address (dfs_rom_addr gives the KSEG1 one, which dma_read_async takes for a non-cartridge
             * address and sends raw), whole 8-byte words (the file pads each group to 16 bytes; at + the rounded
             * length is the window's end) */
            dma_read_async(win + at, (ovl_cart + off) & 0x1FFFFFFFu, (stored + 7) & ~7u);
            int got = decompress_aplib_full_inplace(win + at, stored, win, n);
            dma_wait();
            if (got != (int)n) fail("ovl.bin", (uint32_t)g);
            data_cache_hit_writeback_invalidate(win, RECOMP_OVL_WINDOW_BYTES);
        }
        inst_cache_hit_invalidate(win, n);
        recomp_find_flush();
        ovl_resident[w] = g + 1; ovl_loads++;
        sl_n[SL_OVL]++; sl_t[SL_OVL] += TICKS_READ() - t0;
    }
    return ((uint32_t (*)(uint32_t))(void *)win)(pc);
}
#endif

/* ---- outside world: the pads; the capture's reads, to check against ---- */
/* the capture's logs are read in order, 4 KB at a time from the cartridge (not kept in RDRAM) */
typedef struct { int fh, len, pos; uint8_t buf[4096] __attribute__((aligned(16))); } seq_t;
__attribute__((unused)) static void seq_open(seq_t *q, const char *name) { q->fh = dfs_open(name); if (q->fh < 0) fail(name, 0); q->len = q->pos = 0; }
__attribute__((unused)) static int seq_size(seq_t *q) { return dfs_size(q->fh); }
/* the next N bytes, NULL at the end */
static const uint8_t *seq_next(seq_t *q, int n) {
    if (q->pos + n > q->len) {
        int r = q->len - q->pos;
        memmove(q->buf, q->buf + q->pos, (size_t)r);
        int got = dfs_read(q->buf + r, 1, (int)sizeof q->buf - r, q->fh);
        q->len = r + (got > 0 ? got : 0); q->pos = 0;
        if (q->len < n) return NULL;
    }
    const uint8_t *p = q->buf + q->pos; q->pos += n;
    return p;
}
static seq_t ext_q, irq_q;
static uint16_t ext_w; static uint32_t ext_left;
static neo_inputs_t pads;
#ifdef KOF_BENCH_DRAW
/* make KOF_BENCH_DRAW=A:B:C:D... (tools/pul_bench.sh): whether frame f (KOF FT's numbering) is in a window */
static uint64_t frames_done;   /* (tentative: defined with the frame counter below) */
static bool bench_drawn(uint32_t f) {
    static const uint32_t dw[] = {KOF_BENCH_DRAW};
    for (unsigned k = 0; k + 1 < sizeof dw / sizeof dw[0]; k += 2) if (f >= dw[k] && f <= dw[k + 1]) return true;
    return false;
}
#endif
#if defined KOF_NATIVE && defined KOF_REPLAY
const uint8_t kof_replay_on = 1;   /* (src/native/p1hw.c: no port pause in a replay) */
#endif
#if defined KOF_NATIVE && defined KOF_REPLAY && !defined KOF_CHECK
#include "replay_pads.h"   /* tools/replay_pads.py */
#ifdef REPLAY_PADS_ROM   /* make KOF_REPLAY_ROM=1: the entries in rom:/replay.bin, one PI read each */
static uint32_t replay_rom;
static uint32_t replay_entry(int i) {
    if (!replay_rom && !(replay_rom = dfs_rom_addr("replay.bin"))) fail("no replay.bin", 0);
    return io_read(replay_rom + 4u * (uint32_t)i);
}
#define REPLAY_N REPLAY_PADS_N
#else
#define replay_entry(i) replay_pads[i]
#define REPLAY_N (int)(sizeof replay_pads / sizeof replay_pads[0])
#endif
#endif
static int ext_done;
/* The DIP switches, as the 68000 reads them at 0x300001 (active low; neo_hw.c and nhw.c compose the port from the
 * inputs' dsw, active high). MAME 0.264's DSW: SW:7 (bit 6, 0x40) is Free Play, where the euro BIOS neither compares
 * nor takes credits (0xc1179a, 0xc117e0, 0xc1293c). The game cartridges take make KOF_DSW (Makefile: Free Play, the
 * other switches as the captures', all off); the check build the capture's (dsw.bin, tools/build_native_check_romfs.py;
 * without it MAME's 0xff); a replay its run's (replay_pads.h REPLAY_DSW); a bench the attract its traces and figures
 * are of (0xff). */
#ifndef KOF_DSW
#define KOF_DSW 0xbf
#endif
static uint8_t dsw_port(void) {
#if defined KOF_CHECK
    int fh = dfs_open("dsw.bin");
    if (fh < 0) return 0xff;
    uint8_t v = 0xff; dfs_read(&v, 1, 1, fh); dfs_close(fh);
    return v;
#elif defined KOF_NATIVE && defined KOF_REPLAY
    return REPLAY_DSW;
#elif defined KOF_BENCH_AUTO
    return 0xff;
#else
    return KOF_DSW;
#endif
}
/* NEO.calendar_diff when the capture ended: after it, port_cb has no MAME bits to give and the count means nothing */
static uint32_t cal_diff_capture;
static uint32_t reply_ok, reply_bad, port_ok, port_bad;
static void ext_fill(void) {
    if (ext_left || ext_done) return;
    const uint8_t *e = seq_next(&ext_q, 4);
    if (!e) { ext_done = 1; cal_diff_capture = NEO.calendar_diff; return; }
    ext_w = (uint16_t)(e[0] << 8 | e[1]); ext_left = (uint32_t)(e[2] << 8 | e[3]);
}
/* neo_hw reads 0x320000 as sound_reply() then port(): one logged read. The reply is the live Z80's, with the
 * scheduler run up to the read (MAME applies soundlatch2 through synchronize(); hwchain.c reply_live) */
static uint8_t reply_cb(void) {
    sched_advance(neo_hw_seen());
    uint8_t v = hwz80_reply;
    ext_fill();
    if (!ext_done && (neo_hw_read_mask & 0xff00)) {
        if (v == (uint8_t)(ext_w >> 8)) reply_ok++;
        else if (reply_bad++ < 10) debugf("KOF REPLY model %02x, MAME %02x (frame %llu)\n", v, ext_w >> 8, (unsigned long long)NEO.frame_no);
    }
    return v;
}
/* the ports from the pads; the calendar bits 6-7 of 0x320000 are the uPD4990A's (neo_hw: calendar_r) */
static uint16_t port_cb(uint32_t addr) {
    uint16_t v = neo_hw_port_word(addr, &pads);
    ext_fill();
    if (!ext_done) {
        ext_left--;
        uint16_t m = neo_hw_read_mask & (addr == 0x320000 ? 0x003f : 0xffff);
        if (((v ^ ext_w) & m) == 0) port_ok++;
        else if (port_bad++ < 10) debugf("KOF PORT %06lx %04x, MAME %04x\n", (unsigned long)addr, v, ext_w);
        /* MAME's calendar bits, only for neo_hw's count of reads where the uPD4990A's differ (calendar_diff) */
        if (addr == 0x320000) v = (uint16_t)((v & ~0xc0) | (ext_w & 0xc0));
    }
    return v;
}
#ifndef KOF_PAD_LOG_MAX   /* the KOF PAD lines logged (kof98-native-ovllog.z64: all of them, for a replay on the host) */
#define KOF_PAD_LOG_MAX 400
#endif
/* The N64 pad on the Neo Geo's controls: a decision of the port, one per game (docs/CONTROLES.md), never game
 * logic. PAD_NEO_A..D give the Neo Geo button (0x300000/0x340000 bits 4-7), PAD_COIN the coin (0x320000).
 * KOF98: the user's mapping (SPEC 11). Pulstar (the user's decision): A shoots and charges, held
 * (bit 4: the game's 0x14B8 reads the port of the player in turn into 0x1017DA; 0x101696 charges while it is held);
 * Z held is the port's autofire (kof_pad_autoz, bit p for pad p: src/native/p1hw.c joy_read, at the game's own read
 * only); B is the game's B (bit 5: 0xCE42); C and D, which the game only reads as
 * "any button" in its menus (andi #$f0), on C left and C down as in KOF98; the coin on C right (Free Play needs none).
 * The D-pad is the stick; START is START. L, R and C up stay off the Neo Geo (the DEBUG mode, src/kof_debug.c).
 * Pulstar, the user's decision too: the analog stick also moves the ship, as the 8 directions of the original
 * stick. The dead zone and the diagonals are the port's: libdragon's joypad_get_direction(JOYPAD_2D_STICK), each
 * axis past JOYPAD_RANGE_N64_STICK_MAX / 2 (45 of 90), both for a diagonal; its bits are OR'ed with the D-pad's and
 * nothing else of the stick reaches the 68000. */
#if defined GAME_PULSTAR || defined GAME_TURFMAST   /* (turfmast: docs/CONTROLES.md, the same map without Z) */
#define PAD_ANALOG_STICK 1
#define PAD_NEO_A(b) ((b).a)
#if defined GAME_PULSTAR
#define PAD_AUTOFIRE(b) ((b).z)
#endif
#define PAD_NEO_B(b) ((b).b)
#define PAD_NEO_C(b) ((b).c_left)
#define PAD_NEO_D(b) ((b).c_down)
#define PAD_COIN(b)  ((b).c_right)
#else
#define PAD_NEO_A(b) ((b).b)
#define PAD_NEO_B(b) ((b).a)
#define PAD_NEO_C(b) ((b).c_left)
#define PAD_NEO_D(b) ((b).c_down)
#define PAD_COIN(b)  ((b).z)
#endif
#ifdef PAD_AUTOFIRE
uint8_t kof_pad_autoz;   /* bit p: Z held on pad p (the P1 cartridge's p1_n64.c play_port hands it to p1hw.c) */
#endif
static void read_pads(void) {
#ifdef KOF_RESET_TEST
    { static uint32_t n; if (++n == KOF_RESET_TEST) { debugf("KOF RESET test: the handler at read_pads %lu\n", (unsigned long)n); kof_reset_simulate(); } }
#endif
    KOF_RESET_POLL("frame");   /* (src/kof_reset.c: before the frame's commands) */
    joypad_poll();
    for (int p = 0; p < 2; p++) {
        joypad_buttons_t b = joypad_get_buttons((joypad_port_t)p);
#ifdef PAD_AUTOFIRE
        kof_pad_autoz = (uint8_t)((kof_pad_autoz & ~(1u << p)) | (unsigned)PAD_AUTOFIRE(b) << p);
#endif
        unsigned stick = (unsigned)(b.d_up | b.d_down << 1 | b.d_left << 2 | b.d_right << 3);
#ifdef PAD_ANALOG_STICK
        /* joypad_8way_t: 0 right, then counter-clockwise by 45 degrees; up 1, down 2, left 4, right 8 */
        static const uint8_t way_bits[8] = {8, 8 | 1, 1, 4 | 1, 4, 4 | 2, 2, 8 | 2};
        joypad_8way_t way = joypad_get_direction((joypad_port_t)p, JOYPAD_2D_STICK);
        if (way != JOYPAD_8WAY_NONE) stick |= way_bits[way];
#endif
        pads.joy[p] = (uint8_t)(stick |
                                PAD_NEO_A(b) << 4 | PAD_NEO_B(b) << 5 | PAD_NEO_C(b) << 6 | PAD_NEO_D(b) << 7);
        pads.start = (uint8_t)((pads.start & ~(1u << p)) | (unsigned)b.start << p);
        pads.coin = (uint8_t)((pads.coin & ~(1u << p)) | (unsigned)PAD_COIN(b) << p);
    }
    kof_debug_pad(joypad_get_buttons(JOYPAD_PORT_1));   /* DEBUG mode (src/kof_debug.h): L, R, C-up, not wired */
#if defined KOF_NATIVE && defined KOF_REPLAY && !defined KOF_CHECK
    /* make KOF_REPLAY=ares.log: that playtest's inputs at the frames its KOF PAD lines name, not the pad's */
    { static int ri; static uint32_t cur, rf;   /* rf: the frame of the last entry taken (tools/replay_pads.py) */
      static uint32_t nx; static bool nv;           /* the next entry, read once (KOF_REPLAY_ROM: one PI read) */
      for (;;) {
          if (!nv) { if (ri >= REPLAY_N) break; nx = replay_entry(ri); nv = true; }
          if (rf + (nx & 255u) > NEO.frame_no) break;
          rf += nx & 255u; cur = nx >> 8; ri++; nv = false;
      }
      pads.joy[0] = (uint8_t)cur; pads.joy[1] = (uint8_t)(cur >> 8); pads.start = (uint8_t)(cur >> 16 & 15); pads.coin = (uint8_t)(cur >> 20 & 15);
#ifdef KOF_REPLAY_HASH   /* make KOF_REPLAY_HASH=1: every 600 frames a hash of the 68000's work RAM (two replays must
                         * give the same lines; ~9.5 ms in its frame, so not in the replays that measure the speed) */
      static uint64_t hf;
#ifdef KOF_BENCH_DRAW
      if (bench_drawn((uint32_t)frames_done + 1) || bench_drawn((uint32_t)frames_done + 2)) hf = NEO.frame_no;   /* (not in a measured frame) */
#endif
      if (NEO.frame_no % 600 == 0 && NEO.frame_no != hf) {
          hf = NEO.frame_no; uint32_t h = 2166136261u;
          for (unsigned i = 0; i < sizeof NEO.ram; i++) h = (h ^ NEO.ram[i]) * 16777619u;
          debugf("KOF REPLAY frame=%llu ram=%08lx\n", (unsigned long long)hf, (unsigned long)h);
      }
#endif
    }
#endif
#if defined KOF_NATIVE && !defined KOF_CHECK   /* (kof98-native-check: the capture's controls, ncheck_port) */
    _Static_assert(sizeof(nhw_inputs_t) == sizeof pads, "nhw_inputs_t: neo_inputs_t's layout");
    { nhw_inputs_t in; memcpy(&in, &pads, sizeof in); nhw_set_inputs(&in); }
#endif
    /* each change of the Neo Geo inputs (the first KOF_PAD_LOG_MAX), for playtests: active-high bits as above */
    static uint32_t last, changes;
    uint32_t now = (uint32_t)pads.joy[0] | (uint32_t)pads.joy[1] << 8 | (uint32_t)pads.start << 16 | (uint32_t)pads.coin << 20;
    if (now != last && changes++ < KOF_PAD_LOG_MAX) debugf("KOF PAD frame=%llu p1=%02x p2=%02x start=%x coin=%x\n", (unsigned long long)NEO.frame_no,
                                                (unsigned)pads.joy[0], (unsigned)pads.joy[1], (unsigned)pads.start, (unsigned)pads.coin);
    last = now;
}

#ifdef KOF_SOUND_EXACT
/* ---- sound: snd_cpu in the scheduler (hwsnd.c), its samples to the AI ---- */
/* the Z80's ROMs: m1 (256 KB) and the first 32 KB of sm1 in RDRAM, kept by pointer by snd_cpu */
static const uint8_t *z_m1, *z_sm1;
/* the V-ROM (16 MB, rom:/vrom.bin) stays in the cartridge: the YM2610's ADPCM reads go through a cache of
 * VC_SETS x VC_WAYS lines of 256 bytes read by PI DMA, 4-way set-associative with LRU (src/audio/test/ym_rspe_cost.c's):
 * the 6 ADPCM-A channels and the ADPCM-B stream read from different places of the V-ROM, and the direct-mapped
 * cache of 64 x 512 bytes made them evict each other. The block generator (ym2610_set_read_line) takes a line
 * at a time; vrom_read, a byte. Past the file (kof98: 16 MB, Pulstar: 8 MB) the bytes are 0. */
#define VC_SETS 32
#define VC_WAYS 4
static uint8_t vc[VC_SETS * VC_WAYS][256] __attribute__((aligned(16)));
static const uint8_t vc_zero[256];
static int32_t vc_tag[VC_SETS * VC_WAYS];
static uint32_t vc_used[VC_SETS * VC_WAYS], vc_clock;
static uint32_t vrom_cart, vrom_lines, vc_misses, vc_ticks, vc_reads;
static const uint8_t *vrom_line(uint32_t line) {
    if (line >= vrom_lines) return vc_zero;
    vc_reads++;
    uint32_t set = (line % VC_SETS) * VC_WAYS, victim = set;
    for (uint32_t i = set; i < set + VC_WAYS; i++) {
        if (vc_tag[i] == (int32_t)line) { vc_used[i] = ++vc_clock; return vc[i]; }
        if (vc_used[i] < vc_used[victim]) victim = i;
    }
    uint32_t t0 = TICKS_READ();
    data_cache_hit_writeback_invalidate(vc[victim], 256);
    dma_read(vc[victim], vrom_cart + (line << 8), 256);
    vc_tag[victim] = (int32_t)line; vc_used[victim] = ++vc_clock; vc_misses++;
    vc_ticks += TICKS_READ() - t0;
    return vc[victim];
}
static uint8_t vrom_read(uint32_t a) { return vrom_line(a >> 8)[a & 255]; }
/* the m1 past its first 32 KB: with m1far.bin on the cartridge (tools/build_game_romfs.py: the whole m1, raw) m1.bin
 * holds only the first 32 KB, the fixed window 0x0000-0x7fff the recompiled code reads; the banked windows' bytes
 * (snd_set_m1_far) come from MF_LINES lines of 256 bytes read by PI DMA, direct-mapped. On the host, Pulstar's
 * captures read no byte of it (docs/AUDIO.md P5); any count of lines is exact. */
#define MF_LINES 16
static uint8_t mf[MF_LINES][256] __attribute__((aligned(16)));
static int32_t mf_tag[MF_LINES];
static uint32_t m1_cart, mf_misses;
static uint8_t m1_far_read(uint32_t off) {
    uint32_t line = off >> 8, i = line % MF_LINES;
    if (mf_tag[i] != (int32_t)line) {
        data_cache_hit_writeback_invalidate(mf[i], 256);
        dma_read(mf[i], m1_cart + (line << 8), 256);
        mf_tag[i] = (int32_t)line; mf_misses++;
    }
    return mf[i][off & 255];
}
/* every Z80 I/O access against MAME's power-on log while it lasts (rom:/z80io.bin, 16 bytes an access: u8 'R' or
 * 'W', u8 value, u16 port, u32 seconds, u64 attoseconds; tools/build_kof98_romfs.py); time = cycle * 250 000 000 000 as */
static seq_t zio_q; static int zio_done; static uint32_t zio_ok, zio_bad;
__attribute__((unused)) static void zio_cb(int w, uint16_t port, uint8_t v, uint64_t cyc) {
    if (zio_done) return;
    const uint8_t *e = seq_next(&zio_q, 16);
    if (!e) { zio_done = 1; return; }
    uint32_t sec = be32(e + 4); uint64_t atto = (uint64_t)be32(e + 8) << 32 | be32(e + 12);
    uint64_t ms = cyc / 4000000u, ma = (cyc % 4000000u) * 250000000000ull;
    if (e[0] == (w ? 'W' : 'R') && e[1] == v && (uint16_t)(e[2] << 8 | e[3]) == port && sec == ms && atto == ma) zio_ok++;
    else if (zio_bad++ < 10) debugf("KOF Z80IO %lu: model %c %04x %02x %llu.%018llu, MAME %c %04x %02x %lu.%018llu\n", (unsigned long)(zio_ok + zio_bad),
                                    w ? 'W' : 'R', port, v, (unsigned long long)ms, (unsigned long long)ma, e[0], e[2] << 8 | e[3], e[1], (unsigned long)sec, (unsigned long long)atto);
}
/* the samples to the AI: MAME's neogeo routes (YM2610 output 0 = SSG with ymfm_ssg_device_base's gain 3.0 for one
 * SSG output, 0.28 to both speakers; outputs 1 and 2 = FM + ADPCM left and right, 0.98), sound.cpp's conversion
 * (sample * 32768 clamped); ym2610_generate's values are put_int(x, 32768) */
/* The pairs go straight into the AI buffer being filled (libdragon's, uncached; held open across calls, as
 * audio_push does) while there is one; when all are full, into ai_buf (oldest first, emptied into the AI before
 * anything goes straight in again); ai_buf full: wait for the AI (never drop). */
#define AI_BUF 2048
static int16_t ai_buf[AI_BUF][2] __attribute__((aligned(16))); static uint32_t ai_n;
static short *ai_dst; static uint32_t ai_left, ai_peak;   /* the AI buffer being filled and the pairs it still takes */
static uint64_t samples_out;
static uint32_t drain_max; static uint64_t drain_max_frame;   /* most samples taken by one audio_feed, and where */
static int ai_open(int wait) {   /* an AI buffer to fill: the open one, or a free one (wait: the next to free) */
    if (!ai_dst && (wait || audio_can_write())) { ai_dst = audio_write_begin(); ai_left = (uint32_t)audio_get_buffer_length(); }
    return ai_dst != NULL;
}
#ifdef KOF_FM_CHECK
/* the pairs in the order ai_put got them, against those the AI buffers get */
#define AI_SHADOW 16384
static int16_t ai_shadow[AI_SHADOW][2]; static uint64_t ai_sh_in, ai_sh_out; static uint32_t ai_sh_bad;
#endif
#ifdef KOF_SND_CRC
/* (make KOF_SND_CRC=1) a hash of every pair the AI gets, printed each 65536 pairs: two builds' sounds compared */
static uint32_t snd_h = 2166136261u; static uint64_t snd_n;
#endif
static void ai_write(const int16_t (*p)[2], uint32_t k) {   /* k <= ai_left pairs into the open buffer */
    memcpy(ai_dst, p, k * 4);
#ifdef KOF_SND_CRC
    for (uint32_t i = 0; i < k; i++) {
        snd_h = (snd_h ^ (uint16_t)p[i][0]) * 16777619u; snd_h = (snd_h ^ (uint16_t)p[i][1]) * 16777619u;
        if (!(++snd_n & 0xffff)) debugf("KOF SNDCRC pairs=%llu h=%08lx\n", (unsigned long long)snd_n, (unsigned long)snd_h);
    }
#endif
#ifdef KOF_FM_CHECK
    for (uint32_t i = 0; i < k; i++, ai_sh_out++)
        if (ai_sh_out >= ai_sh_in || memcmp(ai_dst + 2 * i, ai_shadow[ai_sh_out % AI_SHADOW], 4)) ai_sh_bad++;
#endif
    ai_dst += 2 * k; ai_left -= k;
    if (!ai_left) { audio_write_end(); ai_dst = NULL; }
}
/* ai_buf into the AI: as much as it takes now, or (wait) until ai_buf has room, waiting for the AI */
static void ai_flush(int wait) {
    uint32_t k0 = 0;
    while (k0 < ai_n && ai_open(wait && ai_n - k0 >= AI_BUF)) {
        uint32_t k = ai_n - k0 < ai_left ? ai_n - k0 : ai_left;
        ai_write(ai_buf + k0, k); k0 += k;
    }
    if (k0) { memmove(ai_buf, ai_buf + k0, (ai_n - k0) * 4); ai_n -= k0; }
}
static void ai_put(const int16_t (*p)[2], uint32_t c) {
#ifdef KOF_FM_CHECK
    for (uint32_t i = 0; i < c; i++, ai_sh_in++) memcpy(ai_shadow[ai_sh_in % AI_SHADOW], p[i], 4);
#endif
    while (c) {
        uint32_t k;
        if (!ai_n && ai_open(0)) { k = c < ai_left ? c : ai_left; ai_write(p, k); }
        else {
            if (ai_n == AI_BUF) ai_flush(1);
            k = AI_BUF - ai_n < c ? AI_BUF - ai_n : c;
            memcpy(ai_buf + ai_n, p, k * 4); ai_n += k;
            if (ai_n > ai_peak) ai_peak = ai_n;
        }
        p += k; c -= k;
    }
}
static void fm_drain(void);
/* every sample snd_cpu has generated, out of its ring (SND_SAMPLE_RING) to the AI: once per frame handed over and
 * at each 20 ms stream update of the sound side (z_run_timed), so the ring never holds more than one update's */
static uint32_t fm_poll(void);
static uint32_t af_ticks[3];   /* audio_feed: completing the FM batches, the conversion, the AI */
/* one sample to the AI's pair (the routing above) */
/* (int)((float)x * 0.98f) for x in [-32768, 32767] (an FM + ADPCM output, clamped to 16 bits): the same as
 * sign(x) * ((|x| * MIX_K) >> 32) for every such x with MIX_K in [4209067951, 4209070572] (exhaustive search on
 * the host: IEEE single product, rounded to nearest, then truncated, as the VR4300's mul.s / trunc.w.s), the
 * middle of that range here; multu leaves the high word in hi (no FPU, no 64-bit multiply) */
#define MIX_K 4209069261u
static inline int32_t mix098(int32_t x) {
    uint32_t a = x < 0 ? (uint32_t)-x : (uint32_t)x, q;
#ifdef N64
    __asm__("multu %1, %2\n\tmfhi %0" : "=r"(q) : "r"(a), "r"(MIX_K) : "hi", "lo");
#else
    q = (uint32_t)(((uint64_t)a * MIX_K) >> 32);
#endif
    return x < 0 ? -(int32_t)q : (int32_t)q;
}
static inline void mix_float(const int32_t s[3], int16_t d[2]) {
    /* the same values with less work: with the SSG at 0 its term is +0.0f, and x + 0.0f == x (no product here is
     * -0.0f: 0 * 0.98f is +0.0f); equal L and R inputs give equal outputs */
    float l, r;
    if (s[2]) { float ssg = (float)s[2] * (3.0f * 0.28f); l = (float)s[0] * 0.98f + ssg; r = s[1] == s[0] ? l : (float)s[1] * 0.98f + ssg; }
    else { l = (float)s[0] * 0.98f; r = s[1] == s[0] ? l : (float)s[1] * 0.98f; }
    int li = (int)l, ri = (int)r;
    li = li < -32768 ? -32768 : li > 32767 ? 32767 : li; ri = ri < -32768 ? -32768 : ri > 32767 ? 32767 : ri;
    d[0] = (int16_t)li; d[1] = (int16_t)ri;
}
#ifdef KOF_FM_CHECK
static uint32_t mix_ok, mix_bad;
#endif
static inline void mix_sample(const int32_t s[3], int16_t d[2]) {
    /* with the SSG at 0 and L and R in 16 bits (as fm_complete leaves them): no FPU, no clamp (mix098) */
    if (!s[2] && (uint32_t)(s[0] + 32768) < 65536u && (uint32_t)(s[1] + 32768) < 65536u) {
        int32_t li = mix098(s[0]);
        d[0] = (int16_t)li; d[1] = s[1] == s[0] ? (int16_t)li : (int16_t)mix098(s[1]);
        return;
    }
    mix_float(s, d);
}
#ifdef KOF_FM_RSP
/* the AI pairs are made where the ring slots are finished (fm_complete adds the FM to them, in the ring's order)
 * and go straight into ai_buf: audio_feed only takes the slots (snd_take) and hands ai_buf to the AI */
#endif
static void audio_feed(void) {
#ifdef KOF_P1
    return;   /* (P1's measurement cartridge, src/native/p1_n64.c: no sound side; its cost apart, docs/AUDIO.md) */
#endif
    snd_sync_tick();   /* YM2610 samples (ym_ticks) */
    uint32_t got = 0, ta0 = TICKS_READ();
    uint32_t keep = fm_poll();
    uint32_t ta1 = TICKS_READ(); af_ticks[0] += ta1 - ta0;
    uint32_t first, n = snd_take(keep, &first);
#ifndef KOF_FM_RSP
    int32_t (*ring)[3] = snd_ring();
#endif
#ifdef KOF_FM_RSP
    (void)first;   /* their AI pairs are in ai_buf already (fm_complete) */
#else
    for (uint32_t k = 0; k < n; k++) {
        if (ai_n == AI_BUF) ai_flush(1);   /* full: wait for the AI (never drop) */
        mix_sample(ring[(first + k) % SND_SAMPLE_RING], ai_buf[ai_n]);
        ai_n++;
    }
#endif
    samples_out += n; got += n;
    if (got > drain_max) { drain_max = got; drain_max_frame = NEO.frame_no; }
    static uint32_t drop0; static int drop_lines;
    uint32_t d = snd_samples_dropped();
    if (d != drop0 && drop_lines++ < 10) debugf("KOF SOUND dropped %lu samples by frame %llu\n", (unsigned long)(d - drop0), (unsigned long long)NEO.frame_no);
    drop0 = d;
    uint32_t ta2 = TICKS_READ(); af_ticks[1] += ta2 - ta1;
    ai_flush(0);
    af_ticks[2] += TICKS_READ() - ta2;
}
/* time of the sound side, inside the 68000's time: the Z80's slices (YM2610 samples included) and the YM2610's
 * samples alone (ym2610_generate, linked with --wrap) */
static uint32_t z80_ticks, ym_ticks, ym_calls, ym_pieces, fm_sub_ticks, z_calls; static uint64_t z_cyc0;
static sched_time_t (*z_run_inner)(sched_time_t);
/* MAME's sound manager updates the streams every 20 ms from power-on (snd_cpu.c's ym_sync_tick, at the end of the
 * Z80's slice): 240 000 cycles of the 68000's 12 MHz clock. Once the Z80 has run past such a tick, its samples are
 * in snd_cpu's ring and go out at once (audio_feed): with only the per-frame drain, the ring (4096) overflowed
 * where the 68000 hands no frame over for a while (355 737 samples by frame 527). Reading them changes nothing
 * the emulation sees. */
#define SND_TICK_68K 240000u
static uint64_t drain_next = SND_TICK_68K;
static void audio_feed(void);
static void late_poll_try(void);
static sched_time_t z_run_timed(sched_time_t t) {
    uint32_t t0 = TICKS_READ(); sched_time_t r = z_run_inner(t); uint32_t el = TICKS_READ() - t0; z80_ticks += el; z_calls++;
    sl_n[SL_Z80]++; sl_t[SL_Z80] += el;
    if (r.c >= drain_next) { drain_next = (r.c / SND_TICK_68K + 1) * SND_TICK_68K; audio_feed(); }
    late_poll_try();
    return r;
}
/* ---- the YM2610's FM on the RSP (lane C: src/audio/rsp/rsp_fmeng.S, rsp_fmv.S; src/audio/test/ym_rspe_cost.c) ----
 * With KOF_FM_RSP (the Makefile's default; make KOF_FM_RSP= runs the whole YM2610 on the CPU). Exact: with
 * KOF_FM_CHECK, 1 126 203 samples to frame 1200 of chain_live, across the watchdog reset, 0 different
 * (docs/INTEGRATION.md 2).
 * snd_cpu.c's ym2610_generate (linked with --wrap) becomes ym2610_generate_ev: the CPU part of the sample (ADPCM
 * sums, SSG) goes into snd_cpu's ring slot at once, the FM part as an event into a batch of up to FMB samples. A
 * batch goes to the RSP (the engine, then the output stage) when full, its events near their 1 KB buffer, or when
 * the samples are taken (audio_feed); its slots get the FM output added (clamped to 16 bits, as ym2610_generate)
 * once the RSP is done, before snd_samples hands them out. The engine's state lives on the RSP: a chip reset
 * sends it the engine's Reset command (__wrap_ym2610_reset; lane C 5419db5), which keeps what ymfm's reset keeps. KOF_FM_CHECK: a second chip on the CPU (ym2610_generate, the same
 * writes, reads, timers and resets) checks every sample. */
#ifndef KOF_FM_RSP
void __real_ym2610_generate(ym2610_t *y, int32_t out[3]);
void __wrap_ym2610_generate(ym2610_t *y, int32_t out[3]) { uint32_t t0 = TICKS_READ(); __real_ym2610_generate(y, out); ym_ticks += TICKS_READ() - t0; }
static uint32_t fm_wait_ticks, fm_batches;
__attribute__((unused)) static void fm_drain(void) {}
static uint32_t fm_poll(void) { return 0; }
#else
DEFINE_RSP_UCODE(rsp_fmv);
DEFINE_RSP_UCODE(rsp_fmeng);
DEFINE_RSP_UCODE(rsp_mix);
#define FMV_STATE 2224
#define FMENG_STATE 1220
#define FMB 256
#define EVBYTES 1024
#define FM_BATCHES 8
typedef struct {
    uint16_t ev[EVBYTES / 2] __attribute__((aligned(16)));
    int32_t fm[FMB][2] __attribute__((aligned(16)));
    ym_arec_t ar;                            /* the ADPCM records (ym2610.h), for rsp_mix */
    /* rsp_mix's output, the AI pairs (x pairs if the CPU mixes), its DMA rounded up to 8 bytes: lines of their own */
    int16_t mo[FMB + 4][2] __attribute__((aligned(16)));
    uint32_t idx0;                           /* the ring slot of its first sample (the others follow it) */
    uint32_t ssg;                            /* some sample's SSG output is not 0: the CPU mixes the batch */
#ifdef KOF_FM_CHECK
    int16_t xo[FMB + 4][2] __attribute__((aligned(16)));   /* rsp_mix's x pairs (clamp16(ADPCM + FM)) */
    int32_t want[FMB][3], ceng[FMB][2];
#endif
    uint32_t n, evn; rspq_syncpoint_t sp;
} fm_batch_t;
static fm_batch_t fmb[FM_BATCHES];
static int fm_cur, fm_old, fm_live;          /* batch being filled; oldest in flight; in flight */
static uint16_t fm_recs[FMB][36] __attribute__((aligned(16)));   /* engine -> output stage: one, the RSP runs them in order */
static uint16_t fm_tables[904] __attribute__((aligned(16)));
static uint32_t fm_inc[64] __attribute__((aligned(16)));
static uint32_t fmv_id, fme_id, mix_id, fm_batches, fm_wait_ticks;
static ym_fmev_t fm_ev;
#ifdef KOF_SND_RSP_MEASURE
static uint32_t rspm_fm, rspm_mix, rspm_samples, rspm_switch, rspm_switches;
static uint16_t arec_tab[72] __attribute__((aligned(16)));   /* rsp_mix's tables (its Init command) */
#endif
/* ADPCM on the RSP: the chip (snd_cpu's) records into the batch being filled (fm_attach) */
static ym2610_t *fm_y;
#define AREC_EV_CUT (YM_AREC_EV - 64)   /* events past this: the batch goes (a write adds at most 24 halfwords) */
static void fm_attach(void) {
    fm_batch_t *b = &fmb[fm_cur];
    memset(b->ar.hdr, 0, sizeof b->ar.hdr);
    if (fm_y) { fm_y->arec = &b->ar; fm_y->arec_i = b->n; }
}
#ifdef KOF_FM_CHECK
static ym2610_t fm_shadow; static uint32_t fm_check_ok, fm_check_bad, fm_eng_bad, fm_rsp_bad; static ym_fmeng_t fm_ceng;
#endif
static inline int32_t c16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
static void fm_pack(fm_batch_t *b, uint32_t idx, const ym_fmev_t *e) {   /* ym_rspe_cost.c pack() */
    uint16_t *p = &b->ev[b->evn];
    *p++ = (uint16_t)idx;
    *p++ = (uint16_t)((e->prepare ? 1 : 0) | (e->steps ? 2 : 0) | (e->lfo_am_set ? 4 : 0));
    if (e->lfo_am_set) *p++ = e->lfo_am;
    if (e->prepare) {
        for (int s = 0; s < 4; s++) {
            uint32_t c = e->ctl[s];
            *p++ = (uint16_t)((c & 7) << 1 | ((c >> 3) & 7) << 4 | ((c >> 8) & 1) << 7 | ((c >> 9) & 1) << 8);
            *p++ = (uint16_t)((1u << ((c >> 6) & 3)) - 1);
        }
        for (int i = 0; i < 16; i++) {
            const ym_fmev_op_t *o = &e->op[i];
            *p++ = (uint16_t)(o->step >> 16); *p++ = (uint16_t)o->step;
            *p++ = o->total_level; *p++ = o->eg_sustain;
            *p++ = (uint16_t)(o->eg_rate[0] << 8 | o->eg_rate[1]);
            *p++ = (uint16_t)(o->eg_rate[2] << 8 | o->eg_rate[3]);
            *p++ = (uint16_t)(o->am_en << 8 | o->ssg);
            *p++ = o->key;
        }
    } else if (e->steps)
        for (int i = 0; i < 16; i++) { *p++ = (uint16_t)(e->step[i] >> 16); *p++ = (uint16_t)e->step[i]; }
    b->evn = (uint32_t)(p - b->ev);
}
static int32_t (*fm_ring)[3];                /* snd_cpu's ring (snd_ring) */
/* a batch's SSG slots are read only if some sample's SSG is not 0 (b->ssg): until then the chip may leave a silent
 * SSG's slots unwritten (ssg_unwritten_ok); when the batch's first non-zero SSG comes, its earlier slots get their 0 */
static void fm_ssg_on(fm_batch_t *b) {
    for (uint32_t i = 0; i < b->n; i++) fm_ring[(b->idx0 + i) % SND_SAMPLE_RING][2] = 0;
    b->ssg = 1;
}
static void fm_complete(void) {             /* the oldest batch in flight: its FM output into its slots */
    fm_batch_t *b = &fmb[fm_old];
    uint32_t t0 = TICKS_READ();
    rspq_syncpoint_wait(b->sp);
    fm_wait_ticks += TICKS_READ() - t0;
    if (!b->ssg) ai_put(b->mo, b->n);   /* rsp_mix made the AI pairs */
    else {   /* some SSG output: rsp_mix gave x = clamp16(ADPCM + FM), the CPU mixes (mix_sample) */
        static int16_t d[FMB][2] __attribute__((aligned(16)));
        for (uint32_t i = 0; i < b->n; i++) {
            int32_t s3[3] = { b->mo[i][0], b->mo[i][1], fm_ring[(b->idx0 + i) % SND_SAMPLE_RING][2] };
            mix_sample(s3, d[i]);
        }
        ai_put(d, b->n);
    }
#ifdef KOF_FM_CHECK
    for (uint32_t i = 0; i < b->n; i++) {
        /* the sample: rsp_mix's x and the SSG against the CPU chip's; where a difference comes from: the C engine
         * model (ym2610_fmeng_sample on the same events) against the RSP's FM */
        int32_t x[3] = { b->xo[i][0], b->xo[i][1], b->ssg ? fm_ring[(b->idx0 + i) % SND_SAMPLE_RING][2] : 0 };
        if (b->fm[i][0] != b->ceng[i][0] || b->fm[i][1] != b->ceng[i][1]) { if (!fm_rsp_bad++) debugf("KOF FM first rsp/engine difference at sample %lu: rsp %ld %ld, engine %ld %ld\n", (unsigned long)(fm_check_ok + fm_check_bad), (long)b->fm[i][0], (long)b->fm[i][1], (long)b->ceng[i][0], (long)b->ceng[i][1]); }
        if (x[0] == b->want[i][0] && x[1] == b->want[i][1] && x[2] == b->want[i][2]) fm_check_ok++;
        else if (fm_check_bad++ < 10) debugf("KOF FM sample %lu: rsp %ld %ld %ld (fm %ld %ld), cpu %ld %ld %ld\n", (unsigned long)(fm_check_ok + fm_check_bad),
                                             (long)x[0], (long)x[1], (long)x[2], (long)b->fm[i][0], (long)b->fm[i][1], (long)b->want[i][0], (long)b->want[i][1], (long)b->want[i][2]);
        /* the AI pair as sound.cpp computes it from the CPU chip's sample, against what went out */
        int16_t w[2], g[2]; mix_float(b->want[i], w);
        if (b->ssg) { int32_t s3[3] = { b->mo[i][0], b->mo[i][1], x[2] }; mix_sample(s3, g); } else { g[0] = b->mo[i][0]; g[1] = b->mo[i][1]; }
        if (w[0] == g[0] && w[1] == g[1]) mix_ok++;
        else if (mix_bad++ < 10) debugf("KOF MIX %ld %ld %ld: %d %d, float %d %d\n", (long)b->want[i][0], (long)b->want[i][1], (long)b->want[i][2], g[0], g[1], w[0], w[1]);
    }
#endif
    b->n = b->evn = b->ssg = 0;
    fm_old = (fm_old + 1) % FM_BATCHES; fm_live--;
}
static void fm_submit(void) {
    fm_batch_t *b = &fmb[fm_cur];
    if (!b->n && b->ar.hdr[3] <= AREC_EV_CUT) return;   /* (a batch without samples goes only when its events fill up) */
    uint32_t t0 = TICKS_READ();
#ifdef KOF_SND_RSP_MEASURE
    /* the RSP's time for the sound (make KOF_SND_RSP_MEASURE=1): one batch in 16 runs alone, the RSP idle before
     * it, its FM overlays and rsp_mix each waited for (overlay switches included); not a production build */
    static uint32_t meas_n; int meas = b->n && (meas_n++ & 15) == 0; uint32_t tm = 0;
    if (meas) { rspq_wait(); tm = TICKS_READ(); }
#endif
    if (b->n) {
        b->ev[b->evn] = 0xffff;
        data_cache_hit_writeback(b->ev, (b->evn + 1) * 2);
        data_cache_hit_writeback_invalidate(b->fm, b->n * sizeof b->fm[0]);
        rspq_write(fme_id, 1, b->n, PhysicalAddr(b->ev), PhysicalAddr(fm_recs));
        rspq_write(fmv_id, 1, b->n, PhysicalAddr(fm_recs), PhysicalAddr(b->fm));
    }
#ifdef KOF_SND_RSP_MEASURE
    if (meas) {
        rspq_wait(); uint32_t t = TICKS_READ(); rspm_fm += t - tm; tm = t;
        /* rsp_mix's overlay loaded with its Init (the same tables again, nothing else changes): the mix after it is
         * its work alone */
        rspq_write(mix_id, 2, PhysicalAddr(arec_tab)); rspq_wait(); t = TICKS_READ(); rspm_switch += t - tm; rspm_switches++; tm = t;
    }
#endif
    /* the ADPCM records to the RSP, the pairs back (x pairs when the CPU mixes the SSG in) */
    data_cache_hit_writeback(&b->ar, sizeof b->ar);
    data_cache_hit_writeback_invalidate(b->mo, ((b->n + 1) & ~1u) * sizeof b->mo[0]);
#ifdef KOF_FM_CHECK
    data_cache_hit_writeback_invalidate(b->xo, ((b->n + 1) & ~1u) * sizeof b->xo[0]);
    rspq_write(mix_id, 0, b->n | (b->ssg ? 1u : 0u) << 20 | 2u << 20, PhysicalAddr(&b->ar), PhysicalAddr(b->fm), PhysicalAddr(b->mo), PhysicalAddr(b->xo));
#else
    rspq_write(mix_id, 0, b->n | (b->ssg ? 1u : 0u) << 20, PhysicalAddr(&b->ar), PhysicalAddr(b->fm), PhysicalAddr(b->mo), 0);
#endif
#ifdef KOF_SND_RSP_MEASURE
    if (meas) { rspq_wait(); rspm_mix += TICKS_READ() - tm; rspm_samples += b->n; }
#endif
    b->sp = rspq_syncpoint_new(); rspq_flush();
    fm_live++; fm_batches++;
    fm_cur = (fm_cur + 1) % FM_BATCHES;
    if (fm_live == FM_BATCHES) fm_complete();
    fm_attach();
    fm_sub_ticks += TICKS_READ() - t0;
}
static void fm_drain(void) { fm_submit(); while (fm_live) fm_complete(); }
/* without waiting for the RSP: the batch being filled goes to it, the batches it has finished are completed (in
 * order); returns how many samples are still in batches (the newest, which audio_feed leaves in the ring) */
static uint32_t fm_poll(void) {
    fm_submit();
    while (fm_live && rspq_syncpoint_check(fmb[fm_old].sp)) fm_complete();
    uint32_t k = 0;
    for (int i = 0, j = fm_old; i < fm_live; i++, j = (j + 1) % FM_BATCHES) k += fmb[j].n;
    return k;
}
/* the overlays' saved states cleared and their tables loaded (power-on, and the chip's reset): both overlays are
 * switched out first (an rdpq command), so the RDRAM copies are the ones the RSP loads next */
/* first: both overlays from zero. Later (the chip's reset): rsp_fmeng gets its Reset command (ym2610_fmeng_reset:
 * what the chip's reset clears, its envelope counter and the rest kept, lane C 5419db5); rsp_fmv, which holds the
 * feedback, from zero with its tables again */
static void fm_rsp_init(int first) {
    if (!first) { fm_drain(); rdpq_sync_pipe(); rspq_wait(); }
    memset(UncachedAddr(rspq_overlay_get_state(&rsp_fmv)), 0, FMV_STATE);
    if (first) memset(UncachedAddr(rspq_overlay_get_state(&rsp_fmeng)), 0, FMENG_STATE);
    if (first) {
        fmv_id = rspq_overlay_register(&rsp_fmv); fme_id = rspq_overlay_register(&rsp_fmeng); mix_id = rspq_overlay_register(&rsp_mix);
        memcpy(fm_tables, ym2610_rspv_tables(), sizeof fm_tables); data_cache_hit_writeback(fm_tables, sizeof fm_tables);
        memcpy(fm_inc, ym2610_increment_table(), sizeof fm_inc); data_cache_hit_writeback(fm_inc, sizeof fm_inc);
    }
    if (first) rspq_write(fme_id, 0, PhysicalAddr(fm_inc));
    else rspq_write(fme_id, 2);
    rspq_write(fmv_id, 0, PhysicalAddr(fm_tables));
    if (first) {
#ifndef KOF_SND_RSP_MEASURE
        static uint16_t arec_tab[72] __attribute__((aligned(16)));
#endif
        memcpy(arec_tab, ym2610_arec_tables(), sizeof arec_tab); data_cache_hit_writeback(arec_tab, sizeof arec_tab);
        rspq_write(mix_id, 2, PhysicalAddr(arec_tab));
        rspq_wait();
    }
    rspq_write(mix_id, 1);   /* the ADPCM decoders' start values */
    fm_attach();             /* (after a reset: the records of the batch being filled are the reset chip's) */
    rspq_wait();
}
void __real_ym2610_generate(ym2610_t *y, int32_t out[3]);
void __wrap_ym2610_generate(ym2610_t *y, int32_t out[3]) {
    uint32_t t0 = TICKS_READ();
    if (fmb[fm_cur].n && (int32_t (*)[3])out != fm_ring + fmb[fm_cur].idx0 + fmb[fm_cur].n) fm_submit();   /* a batch's slots follow each other */
    fm_batch_t *b = &fmb[fm_cur];
    int has_ev = ym2610_generate_ev(y, out, &fm_ev);
    if (has_ev) fm_pack(b, b->n, &fm_ev);
#ifdef KOF_FM_CHECK
    fm_shadow.now = y->now; __real_ym2610_generate(&fm_shadow, b->want[b->n]);
    ym2610_fmeng_sample(&fm_ceng, has_ev ? &fm_ev : NULL, b->ceng[b->n]);
#endif
    if (!b->n) b->idx0 = (uint32_t)((int32_t (*)[3])out - fm_ring);
    if (out[2] && !b->ssg) fm_ssg_on(b);
    b->n++; ym_calls++;
    if (b->n == FMB || b->evn + 141 + 1 > EVBYTES / 2 || b->ar.hdr[3] > AREC_EV_CUT) fm_submit();
    ym_ticks += TICKS_READ() - t0;
}
/* a run of n samples with no YM access in between (snd_set_ym_block): ym2610_generate_ev_block (exact against
 * ym2610_generate_ev sample by sample: tools/ym2610/ev_block_host.c) into the current batch, cut where the batch
 * is full or its events near their buffer; with KOF_FM_CHECK the CPU chip and the C engine run the same samples */
#ifdef KOF_FM_CHECK
static uint32_t fm_ceng_n;                  /* the batch's next sample for the C engine */
#endif
static int fm_cb(void *ctx, uint32_t i, const ym_fmev_t *e) {
    (void)ctx;
    fm_batch_t *b = &fmb[fm_cur];
    fm_pack(b, b->n + i, e);
#ifdef KOF_FM_CHECK
    while (fm_ceng_n < b->n + i) { ym2610_fmeng_sample(&fm_ceng, NULL, b->ceng[fm_ceng_n]); fm_ceng_n++; }
    ym2610_fmeng_sample(&fm_ceng, e, b->ceng[fm_ceng_n]); fm_ceng_n++;
#endif
    return b->evn + 141 + 1 > EVBYTES / 2;
}
static uint32_t ym_block_gen(ym2610_t *y, uint32_t n, int32_t (*out)[3]) {
    uint32_t t0 = TICKS_READ();
    /* a batch's slots follow each other (rsp_mix reads them in one run): after the ring's end, a new batch */
    if (fmb[fm_cur].n && out != fm_ring + fmb[fm_cur].idx0 + fmb[fm_cur].n) fm_submit();
    fm_batch_t *b = &fmb[fm_cur];
    uint32_t k = FMB - b->n < n ? FMB - b->n : n;
#ifdef KOF_FM_CHECK
    fm_ceng_n = b->n;
#endif
    if (!b->n) b->idx0 = (uint32_t)(out - fm_ring);   /* snd_cpu's runs follow each other in the ring */
    uint32_t m = ym2610_generate_ev_block(y, k, out, &fm_ev, fm_cb, NULL), u = y->ssg_unwritten;   /* [u, m): 0, unwritten */
    if (!b->ssg) for (uint32_t i = 0; i < u; i++) if (out[i][2]) { fm_ssg_on(b); break; }   /* (just written: in the cache) */
    if (b->ssg) for (uint32_t i = u; i < m; i++) out[i][2] = 0;
#ifdef KOF_FM_CHECK
    for (uint32_t i = 0; i < m; i++) { fm_shadow.now = y->now; __real_ym2610_generate(&fm_shadow, b->want[b->n + i]); }
#endif
#ifdef KOF_FM_CHECK
    while (fm_ceng_n < b->n + m) { ym2610_fmeng_sample(&fm_ceng, NULL, b->ceng[fm_ceng_n]); fm_ceng_n++; }
#endif
    b->n += m; ym_calls += m; ym_pieces++;
    if (b->n == FMB || b->evn + 141 + 1 > EVBYTES / 2 || b->ar.hdr[3] > AREC_EV_CUT) fm_submit();
    ym_ticks += TICKS_READ() - t0;
    return m;
}
void __real_ym2610_reset(ym2610_t *y);
void __wrap_ym2610_reset(ym2610_t *y) {
    __real_ym2610_reset(y);
    fm_rsp_init(0);
#ifdef KOF_FM_CHECK
    __real_ym2610_reset(&fm_shadow);
    ym2610_fmeng_reset(&fm_ceng);
#endif
}
void __real_ym2610_write(ym2610_t *y, uint32_t offset, uint8_t data);
void __wrap_ym2610_write(ym2610_t *y, uint32_t offset, uint8_t data) {
#ifdef KOF_FM_CHECK
    fm_shadow.now = y->now; __real_ym2610_write(&fm_shadow, offset, data);
#endif
    __real_ym2610_write(y, offset, data);
    if (y->arec && y->arec->hdr[3] > AREC_EV_CUT) fm_submit();   /* the records' events near full */
}
#ifdef KOF_FM_CHECK
uint8_t __real_ym2610_read(ym2610_t *y, uint32_t offset);
uint8_t __wrap_ym2610_read(ym2610_t *y, uint32_t offset) { fm_shadow.now = y->now; __real_ym2610_read(&fm_shadow, offset); return __real_ym2610_read(y, offset); }
void __real_ym2610_timer_expired(ym2610_t *y, uint32_t t);
void __wrap_ym2610_timer_expired(ym2610_t *y, uint32_t t) { fm_shadow.now = y->now; __real_ym2610_timer_expired(&fm_shadow, t); __real_ym2610_timer_expired(y, t); }
#endif
#endif
#else
/* ---- sound without the Z80 or the YM2610 (KOF_SOUND_EXACT unset: production; docs/AUDIO.md 9-10) ----
 * The 68000's sound commands go to kof_audio (src/audio/kof_audio.c: the driver's command split and channel rules,
 * MAME renders as WAV64 and the V-ROM's ADPCM-A data decoded as ymfm does); the reply latch the 68000 reads comes
 * from the protocol model (src/audio/snd_proto.c through tools/recomp/hwproto.c), as scheduler events. The
 * mixer's output goes to the AI once per frame. */
#include "audio/kof_audio.h"
#define AUDIO_RATE_PROD KOF_AUDIO_RATE
static uint32_t af_ticks, snd_frames, af_samples, af_rsp, af_mdec, af_mfin, af_munder, af_mstart, af_mswait, af_aidry; static int af_peak;
#ifdef KOF_AUDIO_TRACE
extern uint32_t kof_audio_trace_frame;   /* (make KOF_AUDIO_TRACE=1: src/audio/kof_audio.c's KOF ATRACE lines) */
#endif
static void audio_feed(void) {
#ifdef KOF_AUDIO_TRACE
    kof_audio_trace_frame = (uint32_t)NEO.frame_no;
#endif
    kof_audio_frame();
    kof_audio_stats_t st = kof_audio_stats();
    af_ticks += st.ticks; af_samples += st.samples; af_rsp += st.rsp_ticks; if (st.peak > af_peak) af_peak = st.peak;
    af_mdec += st.music_decode_ticks; af_mfin += st.music_finish_ticks; af_munder += st.music_underruns; af_mstart += st.music_starts;
    af_mswait += st.music_start_waits; af_aidry += st.ai_dry;
    snd_frames++;
}
/* the latch byte at the 68000's synchronize: the model (reply) and the player */
static void snd_latch_sync(uint32_t b) {
    hwz80_latch(b);
    uint32_t t0 = TICKS_READ(); kof_audio_latch((uint8_t)b); sl_n[SL_LATCH]++; sl_t[SL_LATCH] += TICKS_READ() - t0;
}
/* the watchdog's machine reset: the YM2610 is reset (silence) and the game driver, once mapped again, starts with
 * music and effects disabled (0FFE..: FD11 = FD12 = FF), as after its own 03 */
static void snd_reset_cb(uint32_t x) { hwz80_reset(x); kof_audio_latch(0x03); }
#endif
static uint32_t nlatch, frame_latches;
static void latch_cb(uint8_t byte) {
    nlatch++; frame_latches++;
    kof_debug_sound_cmd(byte);
    debugf("KOF LATCH frame=%llu byte=%02x\n", (unsigned long long)NEO.frame_no, byte);
}
#if defined KOF_NATIVE && defined KOF_CHECK
/* ---- kof98-native-check.z64 (KOF_NATIVE with KOF_CHECK): the native build against a MAME 0.264 capture ----
 * Its files (tools/build_native_check_romfs.py, from the capture's debug.log, e*_ram.bin, inputs.txt and pictures):
 *   irq.bin     per interrupt: MAME's cycle count since the last reset at the handler's entry (u64) and the CRC-32 of
 *               the work RAM there (u32); checked at every interrupt (nat_irq_hook: nhw_cyc - NEO.origin, NEO.ram)
 *   io.bin      the outside world's reads (ports, the sound reply, the calendar bits) in MAME's I/O log order up to
 *               the last interrupt: u32 byte address, u16 data as logged (a byte or a word), u16 run of equal reads;
 *               each read nhw answers (nhw_read_check) against it, by address, byte lanes and value
 *   inputs.bin  the capture's controls: u64 power-on cycle (frame - 1) * 202752, u8 field (0/1: P1/P2 stick and
 *               buttons, 2: start, 3: coin), u8 bit, u8 value, u8 0; applied at the first port read at or after the
 *               cycle (tools/recomp/nathost.c read_hook, tools/recomp/hwchain.c); last entry at cycle ~0 (never)
 *   latch.bin   each sound command up to the last interrupt: u32 the interrupt it follows (-1: before the first),
 *               u32 the byte; checked at the write (native_latch) with nat_irq_n
 *   expect.bin, calendar.bin   as kof98-check's (the pictures; the capture's power-on date) */
extern int nat_irq_n;
extern void (*nat_irq_hook)(int n);
static seq_t io_q, lat_q;
static uint32_t io_a, io_left, io_ok, io_bad, io_reply_bad, io_cal_bad, io_port_bad, io_addr_bad, io_past; static uint16_t io_d; static int io_done;
static uint32_t lat_ok, lat_bad, lat_past;
static const uint8_t *inev; static int ninev, pinev; static nhw_inputs_t cin;
static void ncheck_read(uint32_t a, uint16_t m, uint16_t v) {
    if (!io_left && !io_done) {
        const uint8_t *e = seq_next(&io_q, 8);
        if (!e) io_done = 1;
        else { io_a = be32(e); io_d = (uint16_t)(e[4] << 8 | e[5]); io_left = (uint32_t)(e[6] << 8 | e[7]); }
    }
    if (io_done) { io_past++; return; }
    io_left--;
    uint32_t wa = m == 0x00ff ? a | 1 : a;
    uint16_t got = m == 0xff00 ? (uint16_t)(v >> 8) : m == 0x00ff ? (uint16_t)(v & 0xff) : v;
    if (io_a == wa && io_d == got) { io_ok++; return; }
    io_bad++;
    if (io_a != wa) io_addr_bad++;
    else {
        uint16_t x = (uint16_t)(io_d ^ got), dw = m == 0xff00 ? (uint16_t)(x << 8) : x;
        if (a == 0x320000) { io_reply_bad += (dw & 0xff00) != 0; io_cal_bad += (dw & 0xc0) != 0; io_port_bad += (dw & 0x3f) != 0; }
        else io_port_bad++;
    }
    if (io_bad <= 10) debugf("KOF IO read %lu: nhw %06lx %04x (lanes %04x), MAME %06lx %04x (irq %d, frame %llu)\n", (unsigned long)(io_ok + io_bad),
                             (unsigned long)wa, got, m, (unsigned long)io_a, io_d, nat_irq_n, (unsigned long long)NEO.frame_no);
}
/* the capture's controls up to the read's cycle, then the ports nhw composes from them */
static uint16_t ncheck_port(uint32_t addr) {
    int ch = 0;
    while (pinev < ninev) {
        const uint8_t *e = inev + 12 * pinev;
        uint64_t at = (uint64_t)be32(e) << 32 | be32(e + 4);
        if (at > nhw_cyc) break;
        uint8_t *f = e[8] < 2 ? &cin.joy[e[8]] : e[8] == 2 ? &cin.start : &cin.coin;
        *f = (uint8_t)((*f & ~(1u << e[9])) | (unsigned)e[10] << e[9]);
        pinev++; ch = 1;
    }
    if (ch) nhw_set_inputs(&cin);
    return nhw_port_word(addr);
}
static void ncheck_latch(uint8_t byte) {
    const uint8_t *e = seq_next(&lat_q, 8);
    if (!e) { lat_past++; return; }
    int32_t irq = (int32_t)be32(e);
    if (irq == nat_irq_n && e[7] == byte) lat_ok++;
    else if (lat_bad++ < 10) debugf("KOF LATCH CHECK %lu: %02x after irq %d, MAME %02x after irq %ld\n", (unsigned long)(lat_ok + lat_bad), byte, nat_irq_n, e[7], (long)irq);
}
#endif
#ifdef KOF_NATIVE
/* nhw: the sound command at its write (lane C's WAV64 side), the watchdog's reset as snd_reset_cb */
static void native_latch(uint8_t byte) {
#ifdef KOF_CHECK
    ncheck_latch(byte);
#endif
#ifndef KOF_SOUND_EXACT
    uint32_t t0 = TICKS_READ(); kof_audio_latch(byte); sl_n[SL_LATCH]++; sl_t[SL_LATCH] += TICKS_READ() - t0;
#endif
    latch_cb(byte);
}
#ifdef KOF_SOUND_EXACT
/* the live side: the latch byte goes to the Z80 at the 68000's synchronize (NEO.sound_latch_sync, nhw.c latch_sync);
 * the reply with the scheduler run up to the read (nathost.c z_reply); the watchdog's reset through hwz80_reset */
static uint8_t native_reply(void) { sched_advance(nhw_seen); return hwz80_reply; }
#ifdef KOF_LATCH_LOG
/* make KOF_LATCH_LOG=F0:F1 (tools/pul_validate.sh PUL_LONG): each sound command the Z80 gets in frames F0..F1, with
 * the 68000's cycle (since power-on) of its write, for tools/pul_latchcmp.py against MAME's IOW 0x320000 lines */
static const uint64_t latch_log_win[2] = {KOF_LATCH_LOG};
static void latch_logged(uint32_t b) {
    if (NEO.frame_no >= latch_log_win[0] && NEO.frame_no <= latch_log_win[1])
        debugf("KOF LATCHC f=%llu c=%llu v=%02x\n", (unsigned long long)NEO.frame_no, (unsigned long long)nhw_cyc, (unsigned)(b & 0xffu));
    hwz80_latch(b);
}
#define LATCH_SYNC latch_logged
#else
#define LATCH_SYNC hwz80_latch
#endif
#else
static void native_sound_reset(uint32_t x) { (void)x; kof_audio_latch(0x03); }
#endif
static bool dfs_open_ok(const char *name) { int fh = dfs_open(name); if (fh < 0) return false; dfs_close(fh); return true; }
#endif

/* ---- video (src/main.c's pipeline on the frames neo_hw hands over) ---- */
static const uint8_t *zoomy; static uint8_t *fix; static int fix_bank = -1; static uint8_t lut[4][32], blank[2][512];
/* only the fix bank the frame draws from (rom:/fix.bin: 4096 tiles of 32 bytes a bank) is in RDRAM; on a change of
 * fix source (the BIOS's and the cartridge's) the other one is read in, once the RDP is done with the old one */
#define FIX_BANK_BYTES (4096 * 32)
/* rom:/fix.blk: the two banks, each compressed on its own (src/blk_pack.h), decoded in place in fix */
static blk_pack_t fix_blk;
#ifdef GAME_TURFMAST
/* turfmast: both banks decoded once at power-on and kept (256 KB): a switch of fix source in play (the BIOS's and the
 * cartridge's, step 61 of the boot) is then a pointer, not a 20 ms decode with no sound fed (docs/TURF_SONIDO.md) */
static uint8_t *fix_res[2];
#endif
static void fix_read(int b) {
#ifdef GAME_TURFMAST
    if (fix_res[b]) { fix = fix_res[b]; fix_bank = b; return; }
#endif
    if (!blk_read_inplace(&fix_blk, (uint32_t)b, fix)) fail("fix.blk", (uint32_t)b);
    data_cache_hit_writeback(fix, FIX_BANK_BYTES);
    fix_bank = b;
}
/* two, by the pen surface's parity (par): picture N writes ftlut[par] while picture N-1's RDP may still read
 * ftlut[par ^ 1]; picture N-2, which read ftlut[par], has its draw's fence waited for first (inflight_wait_old) */
static uint16_t ftlut[2][4096] __attribute__((aligned(16)));
static LSPC_HOT_DATA(1) int16_t remap[256]; static LSPC_HOT_DATA(1) uint8_t used_pal[256]; static LSPC_HOT_DATA(1) int kpal;
static lspc_write_t wlog_buf[MAX_WRITES], palwrites[MAX_PAL_WRITES];
static uint16_t palram[0x1000];
/* the value each logged VRAM write replaces in neo_hw's frame-start VRAM, to put it back for a rebuild */
static uint32_t pens[0x1000];
/* two pen surfaces, a picture's the one of par (toggled after each built picture): the RDP writes one only through
 * the RSP queue, where its rectangles come after the colour pass of the picture before it on that surface. With
 * one, the beam guard's bands (live_band) early in a frame waited for the previous picture's late colour pass, so
 * for a display buffer, so for the next vertical blank (4.3 ms a frame in the heavy frames of play_s1's 6196-6249);
 * with two they draw into the other surface, and wait only if the late pass is still that surface's */
static surface_t pen_surfaces[2];
static int par;
/* still (KOF_CHECK, native): 1 the picture of a frame that wrote nothing to the video, 2 one video_frame would not
 * have built (its unchanged picture: video_frame's still_ok), whose CRC must be the last 1's */
typedef struct { bool live, sync; rspq_syncpoint_t sp; surface_t *disp; uint64_t frame; uint8_t still; } shown_t;
static shown_t prev;
/* the display buffer of a banded picture (a full log or live VRAM bands), taken at its first band if one is free;
 * else its rows' colour waits (colour_rows_defer) for the first buffer free (band_need_out, late_poll) */
static surface_t *band_disp;
static void border_clear(uint32_t *out);
/* a banded picture's deferred rows, once a display buffer is free: sent to it, the picture then shown as usual */
static void late_band_out(surface_t *d, uint64_t frame, uint8_t still) {
    border_clear(d->buffer);
    colour_rows_flush((uint32_t *)d->buffer + 8 * 320);
    rspq_syncpoint_t sp = rspq_syncpoint_new(); rspq_flush();
    prev = (shown_t){true, true, sp, d, frame, still};
}
/* a display buffer now for the banded picture (waited for: no room left to defer its rows, or a CPU pass) */
static uint32_t *band_need_out(void) {
    band_disp = display_get();
    if (colour_rows_pending()) colour_rows_flush((uint32_t *)band_disp->buffer + 8 * 320);
    return band_disp->buffer;
}
static void bc_rows(const uint32_t *pens, int n, const void *pb, uint32_t **out, int y0, int y1) {
    if (!*out && colour_rows_defer(pens, n, pb, y0, y1)) return;
    if (!*out) *out = band_need_out();
    colour_rows(pens, n, pb, *out + 8 * 320, y0, y1);
}
static uint32_t crc_tab[256];
static uint32_t crc32(const uint8_t *p, int n) {
    uint32_t c = ~0u;
    for (int i = 0; i < n; i++) c = crc_tab[(c ^ p[i]) & 255] ^ (c >> 8);
    return ~c;
}
/* the captured pictures to check: neo_hw frame number, MAME's CRC-32 of the RGB888 rows */
static const uint8_t *expect; static int nexpect, iexpect, frames_checked, frames_equal;
static uint32_t frames_lost, frames_unhandled, frames_cpu_colour, frames_retried, fix_switches;
static uint8_t row_rgb[LSPC_SCREEN_W * 3];
static uint32_t picture_crc(const surface_t *disp) {
    const uint32_t *out = disp->buffer;
    uint32_t c = ~0u;
    for (int y = 0; y < LSPC_SCREEN_H; y++) {
        const uint32_t *s = out + (y + 8) * 320;
        for (int x = 0; x < LSPC_SCREEN_W; x++) { row_rgb[3 * x] = (uint8_t)(s[x] >> 24); row_rgb[3 * x + 1] = (uint8_t)(s[x] >> 16); row_rgb[3 * x + 2] = (uint8_t)(s[x] >> 8); }
        for (int i = 0; i < (int)sizeof row_rgb; i++) c = crc_tab[(c ^ row_rgb[i]) & 255] ^ (c >> 8);
    }
    return ~c;
}
static __attribute__((unused)) uint32_t still_crc, still_checks, still_bad;   /* (shown_t.still) */
static void check_picture(const shown_t *f) {
    uint32_t c = 0; bool have = false;
#ifdef KOF_PIC_CRC_ALL   /* make KOF_PIC_CRC_ALL=1 (diagnostic): every picture's CRC, to compare two builds picture by picture */
    c = picture_crc(f->disp); have = true;
    debugf("KOF PICCRC frame=%llu crc=%08lx\n", (unsigned long long)f->frame, (unsigned long)c);
#endif
#ifdef KOF_CHECK
    if (f->still) {
        c = picture_crc(f->disp); have = true;
        if (f->still == 1) still_crc = c;
        else { still_checks++; if (c != still_crc && still_bad++ < 5) debugf("KOF STILL frame=%llu crc=%08lx last_still=%08lx\n", (unsigned long long)f->frame, (unsigned long)c, (unsigned long)still_crc); }
    }
#endif
    while (iexpect < nexpect && be32(expect + 8 * iexpect) < f->frame) iexpect++;
    if (iexpect >= nexpect || be32(expect + 8 * iexpect) != f->frame) return;
    if (!have) c = picture_crc(f->disp);
    uint32_t want = be32(expect + 8 * iexpect + 4);
    frames_checked++; frames_equal += c == want;
    debugf("KOF PICTURE frame=%llu crc=%08lx expect=%08lx match=%d\n", (unsigned long long)f->frame, (unsigned long)c, (unsigned long)want, c == want);
#ifdef KOF_CHECK
    /* the first four pictures that differ, row by row (RGB888 in hex, as MAME's rows: tools/picrows.py compares them) */
    static int dumped;
    if (c != want && dumped++ < 4) {
        static char hex[LSPC_SCREEN_W * 6 + 1];
        const uint32_t *out = f->disp->buffer;
        for (int y = 0; y < LSPC_SCREEN_H; y++) {
            const uint32_t *s = out + (y + 8) * 320;
            for (int x = 0; x < LSPC_SCREEN_W; x++) snprintf(hex + 6 * x, 7, "%06lx", (unsigned long)(s[x] >> 8));
            debugf("KOF PICROW frame=%llu y=%d %s\n", (unsigned long long)f->frame, y, hex);
        }
    }
#endif
}

/* per-frame times (us) */
#ifdef KOF_FRAME_LOG
static uint32_t fl_z80;   /* the last interval's Z80 time (sl_t is cleared before the line) */
#endif
#define NSTAT 2048
enum { S_CPU, S_VIDEO, S_WAIT, S_RSP, S_AUDIO, S_FRAME, S_NHW, S_N };
static uint32_t stat_v[S_N][NSTAT]; static int stat_n[S_N];
/* the bench mode's figures (bench_frame): every value since it started, in 100 us bins up to 102.3 ms (the last
 * bin: more), and the maximum */
#define BENCH_BINS 1024
static uint16_t bench_hist[S_N][BENCH_BINS]; static uint32_t bench_max[S_N], bench_cnt[S_N]; static bool bench_on;
/* the speed panel (DEBUG mode, L+R; perf_frame): per figure the sum, count and worst of the last 30 frames (w) and
 * since the panel went on (a); only while it is on */
/* TRABAJO (P_WORK): a frame's work without the waits for the VI, as tools/p1_work.py pairs the KOF FT figures: the
 * native code's time of the interval (S_CPU, the interval less video_frame) plus the video and sound added since the
 * last S_CPU (video_frame runs before S_CPU in the same callback; a skipped picture adds no video). VIDEO keeps the
 * wait for the previous picture's RDP before the TLUT is written again (video_frame's colour part), SONIDO the
 * mixer's wait for the RSP (rspq_highpri_sync). */
enum { P_WORK = S_N, P_N };
typedef struct { uint64_t sum; uint32_t n, max; } pan_acc_t;
static pan_acc_t pan_w[P_N], pan_a[P_N]; static bool pan_on;
static uint32_t pan_over_w, pan_over_a, pan_worst_f, pan_vid, pan_aud; static bool pan_worst_new;   /* (the frame number: pan_frame) */
static void pan_add(int s, uint32_t us) {
    pan_w[s].sum += us; pan_w[s].n++; if (us > pan_w[s].max) pan_w[s].max = us;
    pan_a[s].sum += us; pan_a[s].n++; if (us > pan_a[s].max) { pan_a[s].max = us; if (s == P_WORK) pan_worst_new = true; }
}
static void stat_add(int s, uint32_t us) {
    stat_v[s][stat_n[s]++ % NSTAT] = us;   /* ring of the last NSTAT */
    if (pan_on) {
        pan_add(s, us);
        if (s == S_VIDEO) pan_vid += us;
        else if (s == S_AUDIO) pan_aud += us;
        else if (s == S_CPU) {
            uint32_t w = us + pan_vid + pan_aud; pan_vid = pan_aud = 0;
            pan_add(P_WORK, w);
            if (w > 16896) { pan_over_w++; pan_over_a++; }
        }
    }
    if (bench_on) {
        uint32_t b = us / 100; if (b >= BENCH_BINS) b = BENCH_BINS - 1;
        if (bench_hist[s][b] < 0xffff) bench_hist[s][b]++;
        if (us > bench_max[s]) bench_max[s] = us;
        bench_cnt[s]++;
    }
}
static uint32_t video_ticks, cpu_ticks_frame, frame_t0;
static uint32_t step_t0, step_v0;   /* the running recomp_step's start, or its last frame callback's end */
/* the video CPU time by part, summed over the frames since the last KOF VIDEO line */
enum { V_COPY, V_BUILD, V_COLOUR, V_DECODE, V_DRAW, V_SUBMIT, V_N };
static uint32_t v_lprof[8], v_lstat_max[3], v_line_path, run_lstat_max[3], run_line_path;
static uint32_t tl_wait_ticks, warm_cold, warm_warm, warm_n;
static uint32_t vpart[V_N], v_frames, v_misses, v_hits, v_recs, v_recs_max, v_writes, v_pinned_max;
#if defined(KOF_CHECK) && defined(KOF_NATIVE)
/* the most sprite cache slots one frame's build pinned (its distinct 8-tile blocks, spr_cache_pinned) and the most
 * RDP records (rdp_lspc_words, MAX_RECS in rdp_lspc.c), over the whole run: what the cache size must cover */
static int c_blocks_max, c_recs_max; static uint64_t c_blocks_frame, c_recs_frame;
#endif
static const char *const vpart_name[V_N] = {"copy", "build", "colour", "decode", "draw", "submit"};

/* DEBUG mode's figures (src/kof_debug.h): SPR is the frame's vertical sprite runs (lspc), TILES its rectangle
 * records (rdp_lspc) */
static kof_debug_stats_t dbg; static uint32_t dbg_runs;

/* The colour pass writes the frame's display buffer. With two buffers, right after display_show(N-1) the only
 * one not queued is the one on screen, free at the next vertical blank: display_get waited for it (~8 ms per
 * frame). Now the frame takes a buffer with display_try_get; without one its colour pass is submitted later,
 * at the first poll after that blank (late_poll: from z_run_timed with the exact sound side, the main loop and
 * skipped frames, while the 68000 runs the next frame), or at the latest at the start of the next video_frame, before anything of the next frame
 * touches the pen surface, the TLUT or the colour tables. The same commands, in the same order for the RDP and
 * the RSP's colour pass: the picture does not change, only when it is shown. */
static struct { bool on, measure; const void *pens; uint64_t frame; uint8_t still; } late;   /* pens NULL: a banded picture's deferred rows */
static const surface_t *late_surf;   /* the pen surface the late pass reads (its picture's) */
static const uint16_t *pf_vram; static uint32_t pf_gen;   /* the last built frame's VRAM, for the idle prefetch */
static uint32_t late_ticks;   /* video CPU time of late submissions outside video_frame, for the next frame's figure */
static uint8_t pic_still;     /* shown_t.still of the last picture built (its pass may be late) */
/* the 8 black rows above and below the picture: nothing but the DEBUG overlay writes them, so each display buffer
 * has them cleared once (and again after a frame with the overlay on) */
static void border_clear(uint32_t *out) {
    static uint32_t *clean[4]; static int nclean;
    if (kof_debug_on()) nclean = 0;
    else for (int i = 0; i < nclean; i++) if (clean[i] == out) return;
    memset(out, 0, 320 * 8 * 4); memset(out + (8 + LSPC_SCREEN_H) * 320, 0, 320 * 8 * 4);
    if (!kof_debug_on() && nclean < 4) clean[nclean++] = out;
}
#ifdef KOF_HWSTRESS
/* make KOF_HWSTRESS=1|2 (docs/P1_SIN_MAQUINA.md "Mezclador y RDP ocupado"): each finished picture's hash by its Neo Geo
 * frame ("KOF FB"). With 2, highpri lists one after another while the picture's RSP and RDP work runs (as the
 * mixer's, but all the time), and rsp_rects.S stops three times at each send (RECTS_STRESS): the hashes must not change */
static uint32_t storm_n, storm_busy, fb_n;
static void hw_storm(rspq_syncpoint_t sp) {
#if KOF_HWSTRESS == 2
    while (!rspq_syncpoint_check(sp)) {
        if (*(volatile uint32_t *)0xA410000C & 0x40) storm_busy++;   /* DP_STATUS: the pipe is busy */
        rspq_highpri_begin(); rspq_noop(); rspq_highpri_end(); rspq_highpri_sync(); storm_n++;
    }
#else
    (void)sp;
#endif
}
static void hw_fb(const shown_t *p) {
    const uint32_t *b = UncachedAddr(p->disp->buffer); uint32_t h = 2166136261u;
    for (int i = 0; i < 320 * 240; i++) h = (h ^ b[i]) * 16777619u;
    debugf("KOF FB %llu %08lx\n", (unsigned long long)p->frame, (unsigned long)h);
    if (!(++fb_n & 255)) debugf("KOF STORM pictures=%lu highpri=%lu rdp_busy=%lu\n", (unsigned long)fb_n, (unsigned long)storm_n, (unsigned long)storm_busy);
}
#else
#define hw_storm(sp) ((void)0)
#endif
static uint32_t colour_out(surface_t *disp, const void *pens, bool measure, uint64_t frame) {
    uint32_t *out = disp->buffer;
    border_clear(out);
    uint32_t t_sub = TICKS_READ(), t_meas = 0;
    rdpq_fence();
    colour_submit(pens, out + 8 * 320);
    rspq_syncpoint_t sp = rspq_syncpoint_new();
    rspq_flush();
    hw_storm(sp);
    /* one frame in 8: waited for at once, its RSP + RDP time measured (the others overlap the next frame) */
    if (measure) { rspq_syncpoint_wait(sp); t_meas = TICKS_READ() - t_sub; stat_add(S_RSP, TICKS_TO_US(t_meas)); }
    prev = (shown_t){true, true, sp, disp, frame, pic_still};
    return t_meas;
}
/* wait: display_get (nothing of the next frame can go on without the pass; *waited gets the wait); otherwise
 * display_try_get. Returns the RSP + RDP time measured (one frame in 8), not the CPU's. */
static uint32_t late_poll(bool wait, uint32_t *waited) {
    if (!late.on) return 0;
    uint32_t t0 = TICKS_READ();
    surface_t *d = display_try_get();
    if (!d && wait) {
        /* the time until a buffer is free (the next VI) decodes sprite blocks SCB1 holds and the cache lacks;
         * each decode starts only if the slowest one seen ends before that VI (src/spr_cache.c) */
        uint32_t vi;
#ifndef KOF_NO_PREFETCH   /* (make ... KOF_NO_PREFETCH=1: without it, to measure its effect on the 68000's time) */
#ifdef KOF_P1
        if (p1_pre_idle && neo_vi_next(&vi)) while (p1_pre_idle(vi)) ;
#endif
        if (pf_vram && neo_vi_next(&vi)) spr_cache_prefetch(pf_vram, spr_cache_tiles() - 1, pf_gen, vi);
#else
        (void)vi;
#endif
        d = display_get();
    }
    if (waited) *waited = TICKS_READ() - t0;
    uint32_t t_meas = 0;
    if (d) { late.on = false; if (late.pens) t_meas = colour_out(d, late.pens, late.measure, late.frame); else late_band_out(d, late.frame, late.still); }
    if (!wait) { uint32_t el = TICKS_READ() - t0; video_ticks += el; late_ticks += el - t_meas; }   /* not the 68000's time */
    return t_meas;
}
#ifdef KOF_SOUND_EXACT
static void late_poll_try(void) { late_poll(false, NULL); }   /* from z_run_timed */
#endif

/* ---- simulation and picture apart, progressive (as Metal Slug X64, docs/RENDIMIENTO.md there: steps, multi) ----
 * The logic (68000, hardware and sound) runs every emulated frame; only pictures are skipped. One Neo Geo frame
 * is 384 x 264 pixels at 6 MHz (neogeo.cpp): 16 896 us, counted in COUNT ticks (TICKS_PER_SECOND, half the CPU
 * clock). The debt is the time the frames took beyond that; while there is debt the picture is skipped, at most
 * KOF_MAX_SKIP in a row (1: 30 pictures per second at least, the user's choice after the m1 replay measure; 3 gave
 * 15), and the debt is kept up to what such a run can pay (KOF_MAX_SKIP + 1 frames): beyond it the logic is
 * slower than the Neo Geo whatever is skipped, and a longer debt would only run the logic fast later. Pictures go
 * out on the VI at 59.183296 Hz (neo_vi.h). Nothing of a picture depends on a skipped one: lspc builds from
 * neo_hw's frame-start VRAM and palette, which neo_hw itself brings up to date from the blocks written (neo_hw.c,
 * dirty_vram/dirty_pal). kof98-check.z64 (KOF_CHECK, its pictures compared with MAME's) and make KOF_FULL_RATE=1
 * build every picture. */
/* No picture is skipped any more (the user's rule: no frameskip; every frame that takes longer than the Neo Geo's
 * is counted in pace_over, never hidden) */
#define PACE_SKIP 0
#ifndef KOF_MAX_SKIP
#define KOF_MAX_SKIP 1
#endif
static uint32_t pace_last, pace_frame_ticks, pace_debt, pace_run; static bool pace_started;
uint32_t pace_over;   /* frames longer than 16 896 us since power-on (the diagnostic reads it) */
/* since the last stats line: emulated frames, skipped pictures, pictures by the frames skipped before them, ticks */
/* (KOF_MAX_SKIP + 1 counts: the I/D-cache layout places these arrays with their size, and the DEBUG panel's SKIPS
 * line prints that many) */
static uint32_t win_steps, win_multi, win_dist[KOF_MAX_SKIP + 1], win_t0;
/* the same for the DEBUG overlay's times (every 30 frames) and for the bench mode (since it started) */
static uint32_t ov_steps, ov_dist[KOF_MAX_SKIP + 1], ov_t0, bn_steps, bn_dist[KOF_MAX_SKIP + 1], bn_t0;
#ifdef KOF_BENCH_WIN
static void bench_win_frame(uint32_t f, uint32_t us);   /* (below perf_frame) */
#endif
static bool pace(uint32_t now) {
    if (!pace_started) {
        pace_started = true; pace_frame_ticks = (uint32_t)((uint64_t)TICKS_PER_SECOND * 384 * 264 / 6000000);
        pace_last = win_t0 = ov_t0 = now;
    }
    if ((uint32_t)(now - pace_last) > pace_frame_ticks) pace_over++;
    int64_t d = (int64_t)pace_debt + (int64_t)(uint32_t)(now - pace_last) - pace_frame_ticks;
    pace_last = now;
    if (d < 0) d = 0;
    if (d > (int64_t)(KOF_MAX_SKIP + 1) * pace_frame_ticks) d = (int64_t)(KOF_MAX_SKIP + 1) * pace_frame_ticks;
    pace_debt = (uint32_t)d;
#if defined(KOF_CHECK) && defined(KOF_CHECK_SKIP)
    /* the check of skipped pictures (make KOF_CHECK_SKIP=3): the combat's pattern, whatever the time, KOF_CHECK_SKIP
     * pictures skipped and the next one built and compared with MAME's (the fix rows and the log of the skipped
     * frames carried over to it, as in kof98-native.z64) */
    bool skip = pace_run < KOF_CHECK_SKIP;
#else
    bool skip = PACE_SKIP && pace_debt > 0 && pace_run < KOF_MAX_SKIP;
#endif
#ifdef KOF_BENCH_DRAW
    /* make KOF_BENCH_DRAW=A:B:C:D... (measurement only, with KOF_REPLAY; tools/pul_bench.sh): the pictures of the
     * frames outside A-B, C-D... are skipped (video_skip), so ares reaches a replay's windows sooner; the logic,
     * the sound and the pads run as in every build. The windows are the KOF FT frame numbers (frames_done + 1 is
     * the frame being finished); the skipped frames do not count in the skip distribution. */
    if (!bench_drawn((uint32_t)frames_done + 1)) { win_steps++; ov_steps++; bn_steps++; return true; }
#endif
    if (skip) pace_run++; else { win_dist[pace_run]++; ov_dist[pace_run]++; bn_dist[pace_run]++; pace_run = 0; }
    win_steps++; win_multi += skip; ov_steps++; bn_steps++;
    return skip;
}
/* a frame whose picture is skipped: pads and sound as always; the previous picture, if its pass was submitted,
 * is shown now */
static void video_skip(uint32_t t0) {
    /* a pass still waiting for a display buffer goes now if one is free; the previous picture is shown if the
     * RSP is done with it (otherwise the next frame shows it): no waiting in a skipped frame */
    uint32_t v0 = video_ticks;
    late_poll(false, NULL);
    uint32_t lp = video_ticks - v0;
    if (prev.live && (!prev.sync || rspq_syncpoint_check(prev.sp))) {
        prev.sync = false;
        check_picture(&prev); kof_debug_draw(prev.disp); display_show(prev.disp); prev.live = false;
    }
    uint32_t t_a = TICKS_READ();
    audio_feed();
    uint32_t t1 = TICKS_READ();
    stat_add(S_AUDIO, TICKS_TO_US(t1 - t_a));
#ifdef KOF_SLOW_DETAIL
    sv_video = TICKS_TO_US(t_a - t0 - lp); sv_audio = TICKS_TO_US(t1 - t_a); sv_wait = 0; sv_built = 0;
#endif
    video_ticks += (t1 - t0) - lp;   /* late_poll counted its own */
}

#if defined(KOF_CHECK) && defined(KOF_NATIVE)
static int snap_bad;   /* frames whose NEO.vram after the build is not the frame's end (video_frame) */
#endif
#ifdef KOF_NATIVE
/* unchanged pictures. A frame whose picture is built from the same frame-start state (VRAM, palette, system latch,
 * mode register) with no write in it and the same auto-animation phase as the last picture built gives that
 * picture again (lspc_build_path and the colour pass read nothing else): it is not built, as a skipped one is not,
 * and the screen keeps the last one. still_ok: the last picture built is of a frame that wrote nothing to the video
 * (no log entry, nhw_h.pre_w the unlogged ones, none lost), nor did any frame since; still_aa: its auto-animation
 * phase (lspc.c: aa_counter & 7 and & 3; 8 with it disabled). Not with the DEBUG overlay (its figures change). */
static bool still_ok; static uint8_t still_aa; static uint32_t v_still;
#endif
/* A latch change in the frame (bits 0 shadow, 5 fix layer source, 7 palette bank; nhw.c / neo_hw.c log them with
 * their line): MAME draws each line at the start of the next one (neogeo_spr.cpp sprite_line_timer_callback,
 * screen().update_partial(scanline - 1)) with the pens and the fix source of that moment (neogeo_v.cpp set_pens,
 * neogeo_spr.cpp neogeo_set_fixed_layer_source), so a change logged at line L is seen from line L on, the rule of
 * the palette writes (the CPU colour pass: line <= y + LSPC_FIRST_LINE). The picture is built in bands of rows
 * with one fix source each (band_build), each drawn with the RDP's scissor over the same pen surface, and coloured
 * by the CPU pass line by line with the bank and shadow of each line (band_colour). Frames with no such change keep
 * the one-build path. */
/* the colour passes' palette (both banks): the frame's start palette (snap_pal) with the logged writes the passes
 * have taken. Copied a palette of 16 words at a time, at its first write (band_own), not all 16 KB at each picture's
 * first pass (0.4 ms a picture in ares: the copy's line fills and write-backs); the others are read from snap_pal,
 * which nothing changes between a picture's passes (nhw.c split_log writes it only before row 0, before a pass) */
static uint16_t band_pal[0x2000]; static uint8_t band_own[0x2000 / 16]; static const uint16_t *band_src = NEO.snap_pal;
static inline const uint16_t *band_pal16(unsigned p) { return (band_own[p] ? band_pal : band_src) + p * 16; }
static inline void band_pal_w(unsigned i, uint16_t v) {
    unsigned p = i >> 4;
    if (!band_own[p]) { memcpy(band_pal + p * 16, band_src + p * 16, 32); band_own[p] = 1; }
    band_pal[i] = v;
}
static int band_rows(const neo_hw_t *hw, int nw, int row0, int row1, int *y0, uint8_t *src) {
    unsigned latch = hw->snap_latch; int nb = 0, wi = 0;
    for (int y = 0; y < row1; y++) {
        for (; wi < nw && hw->wlog[wi].line <= y + LSPC_FIRST_LINE; wi++) {
            const lspc_write_t *w = &hw->wlog[wi];
            if (w->kind == LSPC_W_LATCH && w->addr == 5) latch = (latch & ~0x20u) | ((w->data & 1) ? 0x20u : 0);
        }
        uint8_t f = (latch >> 5) & 1;
        if (y >= row0 && (!nb || src[nb - 1] != f)) { y0[nb] = y; src[nb++] = f; }
    }
    y0[nb] = row1;
    return nb;
}
static void band_pens(int k, int bank, int shadow) {
    for (int j = 0; j < k; j++) {
        const uint16_t *q = band_pal16((unsigned)(bank >> 4) + used_pal[j]);
        for (int c = 0; c < 16; c++) pens[j * 16 + c] = colour_rgba(q[c], shadow);
    }
}
/* the CPU colour pass of a banded picture: the palette words of both banks from the frame's start (neo_hw's
 * snap_pal), each logged entry taken at its line in the log's order (a palette write goes to the bank of its
 * moment, as MAME's paletteram_w), the pens again at each bank or shadow change */
static bool band_colour_x(const neo_hw_t *hw, int nw, int k, const uint16_t *pen_buf, uint32_t *out, int row0, int row1, bool cpu) {
    /* rows row0..row1-1; from row 0 the palette words of the frame's start. From a later row (band_split coloured the
     * rows before it), band_pal is as that pass left it: the log no longer has the palette writes it took (nhw.c
     * split_log), and its latch entries, all kept, take the bank and shadow again to those of that row.
     * On the RSP (true) when the palettes' pens fit its table (pen p, the TLUT's p << 2 | 1, is id p): the rows in
     * runs with the same pens, each run with its table (colour.c colour_rows), after the RDP has drawn them
     * (rdpq_fence). Otherwise on the CPU, once the RDP is done */
    /* more ids than one table: colour_rows' passes (ColourCmd_Range), checked against the CPU pass with
     * KOF_COLOUR_VERIFY=1 KOF_COLOUR_PASS_IDS=128 on chain_play_s1 (3400 banded pictures of 2 to 4 passes, every
     * row equal; 20269 picture CRCs equal to MAME's). KOF_COLOUR_PASSES=0: the CPU pass */
#ifndef KOF_COLOUR_PASSES
#define KOF_COLOUR_PASSES 1
#endif
    bool rsp = !cpu && (KOF_COLOUR_PASSES || k * 16 <= COLOUR_MAX_IDS);   /* (cpu: KOF_COLOUR_VERIFY's reference) */
    if (rsp) colour_rows_fence();
    else { if (!out) out = band_need_out(); rspq_wait(); data_cache_hit_invalidate((void *)pen_buf, LSPC_SCREEN_W * LSPC_SCREEN_H * 2); }
    if (!row0) { memset(band_own, 0, sizeof band_own); band_src = hw->snap_pal; }
    unsigned latch = hw->snap_latch;
    int bank = (latch & 0x80) ? 0x1000 : 0, shadow = latch & 1;
    band_pens(k, bank, shadow);
    int wi = 0, s0 = row0;
    for (int y = row0; y < row1; y++) {
        if (rsp && y > s0) {   /* (a run ends before a row whose entries can change the pens) */
            bool ch = false;
            for (int j = wi; j < nw && hw->wlog[j].line <= y + LSPC_FIRST_LINE && !ch; j++) {
                const lspc_write_t *w = &hw->wlog[j];
                ch = (w->kind == LSPC_W_PALETTE && remap[(w->addr & 0xfff) >> 4] >= 0) || (w->kind == LSPC_W_LATCH && (w->addr == 0 || w->addr == 7));
            }
            if (ch) { bc_rows(pens, k * 16, pen_buf, &out, s0, y); s0 = y; }
        }
        for (; wi < nw && hw->wlog[wi].line <= y + LSPC_FIRST_LINE; wi++) {
            const lspc_write_t *w = &hw->wlog[wi];
            if (w->kind == LSPC_W_PALETTE) {
                unsigned a = w->addr & 0xfff; band_pal_w(bank + a, w->data);
                if (remap[a >> 4] >= 0) pens[remap[a >> 4] * 16 + (a & 15)] = colour_rgba(w->data, shadow);
            } else if (w->kind == LSPC_W_LATCH && (w->addr == 0 || w->addr == 7)) {
                unsigned bit = 1u << w->addr, nl = (latch & ~bit) | ((w->data & 1) ? bit : 0);
                if (nl != latch) { latch = nl; bank = (latch & 0x80) ? 0x1000 : 0; shadow = latch & 1; band_pens(k, bank, shadow); }
            }
        }
        if (rsp) continue;
        const uint64_t *src = (const uint64_t *)pen_buf + y * (LSPC_SCREEN_W / 4);
        uint64_t *dst = (uint64_t *)(out + (y + 8) * 320);
        const uint8_t *pb = (const uint8_t *)pens;
        for (int x = 0; x < LSPC_SCREEN_W / 4; x++) {   /* (pen p << 2 | 1: its byte offset in pens is the word & ~3) */
            uint64_t p = src[x];
            uint32_t a = (uint32_t)(p >> 48) & 0xfffc, b = (uint32_t)(p >> 32) & 0xfffc, c = (uint32_t)(p >> 16) & 0xfffc, d = (uint32_t)p & 0xfffc;
            dst[2 * x] = (uint64_t)*(const uint32_t *)(pb + a) << 32 | *(const uint32_t *)(pb + b);
            dst[2 * x + 1] = (uint64_t)*(const uint32_t *)(pb + c) << 32 | *(const uint32_t *)(pb + d);
        }
    }
    if (rsp && row1 > s0) bc_rows(pens, k * 16, pen_buf, &out, s0, row1);
    return rsp;
}
#ifdef KOF_COLOUR_VERIFY
/* make KOF_COLOUR_VERIFY=1 (check): the banded pictures with more ids than one RSP table (passes, colour.c
 * colour_rows) coloured on the CPU too, into a buffer of its own, and compared row by row (KOF CVERIFY) */
static uint32_t cv_n, cv_bad;
static uint64_t cv_row(const uint32_t *p) {   /* two independent 32-bit hashes of one row (FNV-1a, multiply-xorshift) */
    uint32_t a = 2166136261u, b = 0x9e3779b9u;
    for (int x = 0; x < LSPC_SCREEN_W; x++) { a = (a ^ p[x]) * 16777619u; b = (b ^ p[x]) * 0x85ebca6bu; b ^= b >> 13; }
    return (uint64_t)a << 32 | b;
}
#endif
static bool band_colour(const neo_hw_t *hw, int nw, int k, const uint16_t *pen_buf, uint32_t *out, int row0, int row1) {
#ifdef KOF_COLOUR_VERIFY
    if (k * 16 > COLOUR_PASS_IDS) {
        if (!out) out = band_need_out();
        /* CPU reference into out, rows hashed; out cleared to a pattern; then the RSP passes into out (no picture-sized
         * buffer of its own: 300 KB took the sprite cache's minimum) */
        static uint16_t pal_save[sizeof band_pal / 2]; static uint8_t own_save[sizeof band_own];
        static uint64_t h[LSPC_SCREEN_H + 16];
        memcpy(pal_save, band_pal, sizeof band_pal); memcpy(own_save, band_own, sizeof band_own);
        band_colour_x(hw, nw, k, pen_buf, out, row0, row1, true);
        memcpy(band_pal, pal_save, sizeof band_pal); memcpy(band_own, own_save, sizeof band_own);
        for (int y = row0; y < row1; y++) { h[y] = cv_row(out + (y + 8) * 320); memset(out + (y + 8) * 320, 0xa5, LSPC_SCREEN_W * 4); }
        data_cache_hit_writeback_invalidate(out + (row0 + 8) * 320, (size_t)(row1 - row0) * 320 * 4);
        bool r = band_colour_x(hw, nw, k, pen_buf, out, row0, row1, false);
        rspq_wait();
        data_cache_hit_invalidate(out + (row0 + 8) * 320, (size_t)(row1 - row0) * 320 * 4);
        int bad = 0;
        for (int y = row0; y < row1; y++) if (cv_row(out + (y + 8) * 320) != h[y]) bad++;
        cv_n++; if (bad) cv_bad++;
        if (bad || cv_n <= 3 || cv_n % 200 == 0)
            debugf("KOF CVERIFY frame=%llu k=%d rows=%d-%d bad_rows=%d checked=%lu bad=%lu\n", (unsigned long long)hw->frame_no, k, row0, row1, bad, (unsigned long)cv_n, (unsigned long)cv_bad);
        return r;
    }
#endif
    return band_colour_x(hw, nw, k, pen_buf, out, row0, row1, false);
}

#ifdef KOF_WAITSTAT
/* measurement (make KOF_WAITSTAT=1): each rspq_wait, rspq_syncpoint_wait and memset by its caller's address,
 * the ticks and calls (and bytes for memset), from frame 2400 to 6000; resolved with the ELF's symbols */
typedef struct { uint32_t ra, kind, n; uint64_t t, bytes; } wst_t;
static wst_t wst[256]; static bool wst_on;
/* this frame's waits (all frames, KOF WSTF line with KOF_SLOW_US): ticks by kind (1 rspq_wait, 2 syncpoint, 5 next
 * buffer) and the caller of the longest one */
static uint32_t wsf_t[6], wsf_max, wsf_ra;
static void wsf_add(uint32_t kind, uint32_t ra, uint32_t dt) { wsf_t[kind] += dt; if (dt > wsf_max) { wsf_max = dt; wsf_ra = ra; } }
static wst_t *wst_at(uint32_t ra, uint32_t kind) {
    unsigned h = ((ra >> 2) * 2654435761u >> 24) & 255;
    for (unsigned i = 0; i < 256; i++, h = (h + 1) & 255) {
        if (wst[h].ra == ra && wst[h].kind == kind) return &wst[h];
        if (!wst[h].ra) { wst[h].ra = ra; wst[h].kind = kind; return &wst[h]; }
    }
    return NULL;
}
void __real_rspq_wait(void); void __real_rspq_syncpoint_wait(rspq_syncpoint_t); void *__real_memset(void *, int, size_t);
void __wrap_rspq_wait(void) {
    uint32_t ra = (uint32_t)(uintptr_t)__builtin_return_address(0), t0 = TICKS_READ();
    __real_rspq_wait(); wsf_add(1, ra, TICKS_READ() - t0);
    if (wst_on) { wst_t *w = wst_at(ra, 1); if (w) { w->n++; w->t += TICKS_READ() - t0; } }
}
void __wrap_rspq_syncpoint_wait(rspq_syncpoint_t sp) {
    uint32_t ra = (uint32_t)(uintptr_t)__builtin_return_address(0), t0 = TICKS_READ();
    __real_rspq_syncpoint_wait(sp); wsf_add(2, ra, TICKS_READ() - t0);
    if (wst_on) { wst_t *w = wst_at(ra, 2); if (w) { w->n++; w->t += TICKS_READ() - t0; } }
}
void __real_rspq_next_buffer(void);
void __wrap_rspq_next_buffer(void) {
    uint32_t ra = (uint32_t)(uintptr_t)__builtin_return_address(0), t0 = TICKS_READ();
    __real_rspq_next_buffer(); wsf_add(5, ra, TICKS_READ() - t0);
    if (wst_on) { wst_t *w = wst_at(ra, 5); if (w) { w->n++; w->t += TICKS_READ() - t0; } }
}
void *__wrap_memset(void *p, int c, size_t n) {
    uint32_t ra = (uint32_t)(uintptr_t)__builtin_return_address(0), t0 = TICKS_READ();
    void *r = __real_memset(p, c, n);
    if (wst_on) { wst_t *w = wst_at(ra, 3); if (w) { w->n++; w->t += TICKS_READ() - t0; w->bytes += n; } }
    return r;
}
static void wst_frame(uint64_t f) {
    if (f == 6000) { wst_on = true; }
    if (f == 9000 && wst_on) {
        wst_on = false;
        for (int i = 0; i < 256; i++) if (wst[i].ra)
            debugf("KOF WST kind=%lu ra=%08lx n=%lu ticks=%llu bytes=%llu\n", (unsigned long)wst[i].kind, (unsigned long)wst[i].ra,
                   (unsigned long)wst[i].n, (unsigned long long)wst[i].t, (unsigned long long)wst[i].bytes);
    }
}
#endif
static uint32_t frames_banded, frame_splits, live_bands, band_halves;
#ifdef KOF_FRAME_LOG
static uint32_t fl_bwait, fl_band, fl_nband, fl_bp[8], fl_nbb, fl_rows, fl_miss, fl_dec, fl_fx, fl_beg, fl_drw, fl_pre, fl_lp, fl_bbx; static bool fl_in;   /* live_band's waits for a buffer, its builds, its count (KOF FT) */
#endif
/* rows of this frame's picture already drawn (band_split: a full log; 0: none, the frame's bands not begun) */
static int split_row;
static int band_row0;   /* video_frame: the first row of its bands (rows before it drawn and coloured by band_split) */
/* the bands' builds and draws of rows row0..row1-1 (the TLUT as the CPU colour pass takes it: pen p as p << 1 | 1, set
 * with the palettes' numbering at the frame's first band): each band from the start state (the log undone again, as
 * the retry does) with its fix source, the RDP done with it before the next (one record buffer, one fix bank in
 * RDRAM) */
#if defined KOF_P1 && defined GAME_PULSTAR
static int energy_bar_runs(const lspc_state_t *st, bool (*sink)(void *, const lspc_run_t *, int));   /* (below) */
#endif
/* a live band's sinks (NHW_LIVE: lspc_win_run, lspc_win_job): src/lspc_win.c */
/* the RDP's draws in flight: a draw's blocks may be evicted from the sprite cache two builds later (spr_cache_frame
 * at each rdp_lspc_begin), so before a build the RDP is done with the draw before the last one (its syncpoint after
 * an rdpq_fence); the record buffer itself is waited for by rdp_lspc_begin (the RSP has read it). The CPU waits for
 * nothing else queued (the colour passes) */
static rspq_syncpoint_t inf_sp[2]; static bool inf_live[2];
static void inflight_wait_old(void) { if (inf_live[0]) { rspq_syncpoint_wait(inf_sp[0]); inf_live[0] = false; } }
static void inflight_push(void) {
    rdpq_fence(); rspq_syncpoint_t sp = rspq_syncpoint_new(); rspq_flush();
    hw_storm(sp);
    inf_sp[0] = inf_sp[1]; inf_live[0] = inf_live[1]; inf_sp[1] = sp; inf_live[1] = true;
}
#ifdef KOF_LIVE_STAT
static uint32_t ls_bb, ls_lb, ls_lp, ls_bbt, ls_lpt, ls_vw;
#endif
static int band_build_x(neo_hw_t *hw, lspc_state_t *st, const lspc_state_t *st0, int nw, int row0, int row1, uint16_t *tl, surface_t *pen_surface);
static int band_build(neo_hw_t *hw, lspc_state_t *st, const lspc_state_t *st0, int nw, int row0, int row1, uint16_t *tl, surface_t *pen_surface) {
#ifdef KOF_LIVE_STAT
    uint32_t t = TICKS_READ(); int r = band_build_x(hw, st, st0, nw, row0, row1, tl, pen_surface); ls_bbt += TICKS_READ() - t; ls_bb++; return r;
#elif defined(KOF_FRAME_LOG)
    uint32_t t = TICKS_READ(); int r = band_build_x(hw, st, st0, nw, row0, row1, tl, pen_surface); if (fl_in) fl_bbx += TICKS_READ() - t; return r;
#else
    return band_build_x(hw, st, st0, nw, row0, row1, tl, pen_surface);
#endif
}
static int band_build_x(neo_hw_t *hw, lspc_state_t *st, const lspc_state_t *st0, int nw, int row0, int row1, uint16_t *tl, surface_t *pen_surface) {
    int y0[LSPC_SCREEN_H + 1] __attribute__((uninitialized)); uint8_t src[LSPC_SCREEN_H] __attribute__((uninitialized));
    int nb = band_rows(hw, nw, row0, row1, y0, src);
    /* the banded frames' TLUT: the same words every time (band_colour: pen p is id p), in a buffer of their own written
     * once, so the first band waits for nothing the previous frame queued (its colour pass reads the pen surface
     * before any later RDP command is sent: one queue) */
    static uint16_t btlut[4096] __attribute__((aligned(16))); static bool btlut_ready;
    if (!btlut_ready) {
        for (int p = 0; p < 4096; p++) btlut[p] = (p & 15) ? (uint16_t)(p << 2 | 1) : 0;
        data_cache_hit_writeback(btlut, sizeof btlut); btlut_ready = true;
    }
    tl = btlut;
    if (!split_row) {
        for (int i = 0; i < 256; i++) remap[i] = -1;
        remap[255] = 0; used_pal[0] = 255; kpal = 1;
    }
    int n = 0; bool halved = false; (void)halved;
    for (int b = 0; b < nb; b++) {
        n = -1;
        for (int attempt = 0; attempt < 3 && n < 0; attempt++) {
            if (b || attempt || halved) {
                if (attempt) { frames_retried++; if (!spr_cache_flush()) fail("sprite block", (uint32_t)hw->frame_no); rspq_wait(); spr_cache_frame();
#ifdef NHW_LIVE
                    spr_cache_frame();   /* (the RDP is done with every earlier band and frame: their slots free too) */
#endif
                }
                for (int i = nw - 1; i >= 0; i--) if (hw->wlog[i].kind == LSPC_W_VRAM) st->vram[hw->wlog[i].addr] = hw->wlog[i].old;
                *st = *st0;
            }
            st->fix_source = src[b]; st->follows = 0; st->fix_known = 0;
#ifdef KOF_FRAME_LOG
            uint32_t fx0 = TICKS_READ();
#endif
            if (fix_bank != (src[b] ? 0 : 1)) { rspq_wait(); fix_read(src[b] ? 0 : 1); fix_switches++; }
#ifdef KOF_FRAME_LOG
            uint32_t fx1 = TICKS_READ();
#endif
            spr_cache_stats = (spr_cache_stats_t){0};
            inflight_wait_old(); rdp_lspc_begin(fix, tl, remap, used_pal, &kpal);
#ifdef KOF_FRAME_LOG
            if (fl_in) { fl_fx += fx1 - fx0; fl_beg += TICKS_READ() - fx1; }
#endif
#ifdef NHW_LIVE
            lspc_win_r0 = y0[b]; lspc_win_r1 = y0[b + 1];
#ifdef KOF_FRAME_LOG
            fl_nbb += fl_in; if (fl_in) fl_rows += (uint32_t)(y0[b + 1] - y0[b]);
#endif
            lspc_win[0] = lspc_win_r0 + LSPC_FIRST_LINE; lspc_win[1] = lspc_win_r1 + LSPC_FIRST_LINE;
            n = lspc_build_path(st, hw->wlog, nw, zoomy, spr_cache_tiles() - 1, blank[src[b] ? 0 : 1], lspc_win_run, rdp_lspc_jobs ? lspc_win_job : NULL, NULL, -1);
#if defined KOF_P1 && defined GAME_PULSTAR
            if (n >= 0) { int k = energy_bar_runs(st, lspc_win_run); n = k < 0 ? -1 : n + k; }   /* (the band's rows of it) */
#endif
            lspc_win[0] = -0x8000; lspc_win[1] = 0x7fff;
#else
            n = lspc_build_path(st, hw->wlog, nw, zoomy, spr_cache_tiles() - 1, blank[src[b] ? 0 : 1], rdp_lspc_run, rdp_lspc_jobs, NULL, -1);
#endif
        }
#ifdef NHW_LIVE
        /* the band's blocks more than the cache holds: its rows in two windows, each built again from the start state
         * (lspc_win_run/lspc_win_job keep only a window's records, so the picture is the same) */
        if (n < 0 && y0[b + 1] - y0[b] > 1 && nb < LSPC_SCREEN_H) {
            for (int k = nb; k > b; k--) { y0[k + 1] = y0[k]; src[k] = src[k - 1]; }
            y0[b + 1] = (y0[b] + y0[b + 2]) / 2; nb++; b--; band_halves++; halved = true; continue;
        }
#endif
        if (n < 0) break;
        if (!spr_cache_flush()) fail("sprite block", (uint32_t)hw->frame_no);
#ifdef KOF_FRAME_LOG
        if (fl_in) { fl_miss += spr_cache_stats.misses; fl_dec += spr_cache_stats.decode_us; }
#endif
#ifdef KOF_FRAME_LOG
        uint32_t dr0 = TICKS_READ();
#endif
        rdp_lspc_draw_rows(pen_surface, (uint16_t)((remap[255] * 16 + 15) << 2 | 1), y0[b], y0[b + 1]);
        inflight_push();
#ifdef KOF_FRAME_LOG
        if (fl_in) fl_drw += TICKS_READ() - dr0;
#endif
    }
    split_row = row1;
    return n;
}
static uint16_t *band_tl; static surface_t *band_pens_surface;
/* nhw.c split_log: the frame's log is full at a write of line `line`; its rows before that line are drawn now
 * (MAME has drawn them by then: update_partial at each line's start), from the frame's start and the log */
static __attribute__((unused)) void band_split(int line, int nw) {
    neo_hw_t *hw = &NEO;
    int row1 = line - LSPC_FIRST_LINE;
    if (row1 > LSPC_SCREEN_H) row1 = LSPC_SCREEN_H;
    if (row1 <= split_row) return;   /* no new row: the log as it is (nhw keeps the line's writes) */
    if (frame_splits++ < 40) debugf("KOF SPLIT frame=%llu line=%d writes=%d rows=%d-%d\n", (unsigned long long)hw->frame_no, line, nw, split_row, row1);
    uint32_t lw = 0; late_poll(true, &lw);
    hw->nw = nw;
    lspc_state_t st; neo_hw_lspc_state(&st);
    st.aa_counter = hw->aa_counter;
    const lspc_state_t st0 = st;
    int r0 = split_row;
    if (band_build(hw, &st, &st0, nw, r0, row1, band_tl, band_pens_surface) < 0) fail("sprite cache or RDP command buffer full", (uint32_t)hw->frame_no);
    /* the rows' colour now, with the log's palette writes up to the line (nhw then drops them): the previous frame
     * shown first (as video_frame does), then a display buffer for this one */
    if (!band_disp) {
        if (prev.live && prev.sync) rspq_syncpoint_wait(prev.sp);
        if (prev.live) { check_picture(&prev); kof_debug_draw(prev.disp); display_show(prev.disp); prev.live = false; }
        band_disp = display_try_get();
        if (band_disp && colour_rows_pending()) colour_rows_flush((uint32_t *)band_disp->buffer + 8 * 320);
    }
    data_cache_hit_invalidate(band_pens_surface->buffer, LSPC_SCREEN_W * LSPC_SCREEN_H * 2);
    band_colour(hw, nw, kpal, band_pens_surface->buffer, band_disp ? band_disp->buffer : NULL, r0, row1);
}
#ifdef NHW_LIVE
/* live VRAM (src/native/nhw.c NHW_LIVE, docs/ARQ_NATIVA.md 3.2): the beam guard asks for rows split_row..rows-1
 * before a write that rows MAME has drawn by then read; they are built now from the VRAM as it is (nhw_frame_state:
 * the logged SCB3 writes undone, lspc takes them again from the log), with the auto-animation counter of the
 * frame's end (nhw.c aa_until(frame_at) worked out ahead). Coloured at the frame's end with the rest
 * (video_frame: band_colour from row 0) */
/* the one-pass bands (docs/ARQ_NATIVA.md 8.7): rows r0..r1-1 with no VRAM entry in lspc's log but at the row of a
 * logged SCB3 write's line L (its parse with the words before L, its draw with L's writes): the pieces between are
 * one pass each from the VRAM as it is at their lines. st's VRAM is NEO.vram with the log's VRAM entries undone
 * (nhw_frame_state); they are applied again on the way, all of them at the end */
static lspc_write_t live_wf[MAX_WRITES];
#define PIECES_MAX_LINES 3
static int live_pieces(neo_hw_t *hw, lspc_state_t *st, int nw, int r0, int r1, uint16_t *tl, surface_t *pen_surface) {
#ifdef KOF_NO_PIECES
    { const lspc_state_t s0 = *st; return band_build(hw, st, &s0, nw, r0, r1, tl, pen_surface); }
#endif
#ifdef KOF_LIVE_STAT
    ls_lp++; { for (int j = 0; j < nw; j++) ls_vw += hw->wlog[j].kind == LSPC_W_VRAM; }
#endif
    /* the log without its palette entries (none of the builds reads them: lspc the VRAM and mode ones, band_rows the
     * latch ones), on one pass, in the upper half of live_wf when it fits there (the pieces' logs then go in the
     * lower half): a palette rewrite's thousands of entries are not gone over again for each piece. On the same
     * pass, the lines from row r0 with VRAM entries */
    lspc_write_t *const wl0 = hw->wlog; const int nw0 = nw;
    lspc_write_t *wl = wl0;
    int nl = 0;
    { lspc_write_t *c = live_wf + MAX_WRITES / 2; int m = 0, j = 0, last = -1;
      for (; j < nw && m < MAX_WRITES / 2; j++) {
          const lspc_write_t *e = &wl0[j];
          if (e->kind == LSPC_W_PALETTE) continue;
          if (e->kind == LSPC_W_VRAM && e->line - LSPC_FIRST_LINE >= r0 && e->line != last) { last = e->line; nl++; }
          c[m++] = *e;
      }
      for (; j < nw && wl0[j].kind == LSPC_W_PALETTE; j++) {}
      if (j == nw) { wl = c; nw = m; }   /* (else the whole log, as it is, and its lines counted on it) */
      else for (j = 0, nl = 0, last = -1; j < nw && nl <= PIECES_MAX_LINES; j++)
          if (wl0[j].kind == LSPC_W_VRAM && wl0[j].line - LSPC_FIRST_LINE >= r0 && wl0[j].line != last) { last = wl0[j].line; nl++; } }
    /* many lines with VRAM entries (nhw.c live_logall): one build with the whole log (lspc takes each write at its
     * line) instead of two pieces a line */
    if (nl > PIECES_MAX_LINES) {
        const lspc_state_t s0 = *st;
        hw->wlog = wl; int n = band_build(hw, st, &s0, nw, r0, r1, tl, pen_surface); hw->wlog = wl0;
        return n;
    }
    int k = 0;
    int cur = r0, ai = 0, n = 0;   /* ai: the VRAM entries before it applied */
    for (;;) {
        int i = ai;
        while (i < nw && (wl[i].kind != LSPC_W_VRAM || wl[i].line - LSPC_FIRST_LINE < cur)) i++;
        int L = i < nw ? wl[i].line : LSPC_FIRST_LINE + r1 + 1, R = L - LSPC_FIRST_LINE;
        if (R > r1) R = r1;
        for (; ai < nw && wl[ai].line < L; ai++) if (wl[ai].kind == LSPC_W_VRAM) st->vram[wl[ai].addr] = wl[ai].data;
        k = 0;
        for (int j = 0; j < nw; j++) if (wl[j].kind != LSPC_W_VRAM && wl[j].kind != LSPC_W_PALETTE) live_wf[k++] = wl[j];   /* (no palette entry: lspc and band_rows read none) */
        if (R > cur) {
            const lspc_state_t s0 = *st;
            hw->wlog = live_wf; n = band_build(hw, st, &s0, k, cur, R, tl, pen_surface); hw->wlog = wl0;
            if (n < 0) {   /* (sprite cache: the band as the step before took it, from the log, as a last resort) */
                debugf("KOF PIECE fallback frame=%llu rows=%d-%d\n", (unsigned long long)hw->frame_no, cur, r1);
                for (int j = ai - 1; j >= 0; j--) if (wl[j].kind == LSPC_W_VRAM) st->vram[wl[j].addr] = wl[j].old;
                const lspc_state_t s1 = *st;
                return band_build(hw, st, &s1, nw0, cur, r1, tl, pen_surface);
            }
        }
        if (R >= r1) break;
        int k2 = 0;
        for (int j = 0; j < nw; j++) if (wl[j].kind == LSPC_W_VRAM ? wl[j].line == L : wl[j].kind != LSPC_W_PALETTE) live_wf[k2++] = wl[j];
        { const lspc_state_t s0 = *st;
          hw->wlog = live_wf; n = band_build(hw, st, &s0, k2, R, R + 1, tl, pen_surface); hw->wlog = wl0;
          if (n < 0) { debugf("KOF PIECE fail frame=%llu mixed row=%d line=%d log=%d of %d words=%d\n", (unsigned long long)hw->frame_no, R, L, k2, nw, rdp_lspc_words()); return n; } }
        for (; ai < nw && wl[ai].line <= L; ai++) if (wl[ai].kind == LSPC_W_VRAM) st->vram[wl[ai].addr] = wl[ai].data;
        cur = R + 1;
    }
    for (; ai < nw; ai++) if (wl[ai].kind == LSPC_W_VRAM) st->vram[wl[ai].addr] = wl[ai].data;
    return n;
}
static void live_band(int rows) {
    neo_hw_t *hw = &NEO;
    if (rows > LSPC_SCREEN_H) rows = LSPC_SCREEN_H;
    if (rows <= split_row) return;
    if (!split_row) lspc_pre_reset();   /* (the frame's first band) */
    /* the late pass first only if it reads this surface (a band colours nothing: its deferred rows, if the late pass
     * is a banded picture's, read the other surface; live_split waits before it colours) */
    uint32_t lw = 0; late_poll(late_surf == band_pens_surface, &lw);
#ifdef KOF_FRAME_LOG
    uint32_t fl_t0 = TICKS_READ(); fl_bwait += lw; uint32_t fl_p0[8]; memcpy(fl_p0, lspc_prof, sizeof fl_p0); fl_in = true;
#endif
    int nw = nhw_h.nw; hw->nw = nw;
    lspc_state_t st; neo_hw_lspc_state(&st);
    st.aa_counter = hw->aa_counter;
    { uint8_t fr = hw->aa_frame;
      for (uint64_t t = hw->next_aa; t <= nhw_h.frame_at; t += NEO_FRAME_CYCLES) { if (fr == 0) { fr = hw->aa_speed; st.aa_counter++; } else fr--; } }
    const lspc_state_t st0 = st;
    int r0 = split_row;
    (void)st0;
#ifdef KOF_FRAME_LOG
    uint32_t lp0 = TICKS_READ(); fl_pre += lp0 - fl_t0;
#endif
    int lpn = live_pieces(hw, &st, nw, split_row, rows, band_tl, band_pens_surface);
#ifdef KOF_FRAME_LOG
    fl_lp += TICKS_READ() - lp0;
#endif
    if (lpn < 0) {
        debugf("KOF LIVE band failed frame=%llu rows=%d-%d log=%d recs=%d\n", (unsigned long long)hw->frame_no, r0, rows, nw, rdp_lspc_words());
        fail("sprite cache or RDP command buffer full", (uint32_t)hw->frame_no);
    }
    live_bands++;
#ifdef KOF_FRAME_LOG
    fl_band += TICKS_READ() - fl_t0; fl_nband++;
    for (int i = 0; i < 8; i++) fl_bp[i] += lspc_prof[i] - fl_p0[i];
    fl_in = false;
#endif
#ifdef KOF_LIVE_STAT
    ls_lb++;
#endif
    nhw_live_rows = split_row;   /* (the guard's rows built, as nat_pics.c live_rows sets them) */
}
/* nhw.c split_log (live): the log full at a write of line `line`; the rows before it built (live_band) and coloured
 * now, as band_split does (nhw then drops their VRAM and palette entries); video_frame colours from live_col_row */
static int live_col_row;
static void live_split(int line, int nw) {
    neo_hw_t *hw = &NEO;
    int row1 = line - LSPC_FIRST_LINE;
    if (row1 > LSPC_SCREEN_H) row1 = LSPC_SCREEN_H;
    if (row1 <= live_col_row) return;
    if (frame_splits++ < 40) debugf("KOF SPLIT frame=%llu line=%d writes=%d rows=%d-%d\n", (unsigned long long)hw->frame_no, line, nw, live_col_row, row1);
    live_band(row1);
    { uint32_t lw = 0; late_poll(true, &lw);   /* (the previous picture's pass before this one takes a display buffer) */
#ifdef KOF_FRAME_LOG
      fl_bwait += lw;
#endif
    }
    if (!band_disp) {
        if (prev.live && prev.sync) rspq_syncpoint_wait(prev.sp);
        if (prev.live) { check_picture(&prev); kof_debug_draw(prev.disp); display_show(prev.disp); prev.live = false; }
        band_disp = display_try_get();
        if (band_disp && colour_rows_pending()) colour_rows_flush((uint32_t *)band_disp->buffer + 8 * 320);
    }
    data_cache_hit_invalidate(band_pens_surface->buffer, LSPC_SCREEN_W * LSPC_SCREEN_H * 2);
    band_colour(hw, nw, kpal, band_pens_surface->buffer, band_disp ? band_disp->buffer : NULL, live_col_row, row1);
    live_col_row = row1;
}
#endif
#if defined KOF_P1 && defined GAME_PULSTAR
/* The port's energy bar (docs/CONTROLES.md, "Barra de energía"; its value src/native/p1hw.c p1_energy): drawn over the
 * game's picture as fix layer cells of the cartridge's S ROM, given to the RDP after the game's own (lspc_build_path's
 * runs: the fix layer, over every sprite, as the game's HUD), never written to the game's VRAM. Its look is the game's
 * shot gauge: the frame cells 0x1611 / 0x1613 (row 28's corners) and 0x1612 / 0x1614 (row 29's sides) and the gauge's
 * own 8 cells, the entry of 0x101696's table at 0xCEBC (0x10E60 + 16 * level, level 0-63, filled from the left, palette
 * 1) for the level energy * 63 / 100. Fix map columns 1-10, rows 28-29: the bottom left, left of the game's gauge frame
 * (columns 11-28) and empty in every frame of play (docs/CONTROLES.md). Shown only while the player in turn (0x101736)
 * is playing (the BIOS's 0x10FDB6 / 0x10FDB7 = 1), the cartridge's fix layer is the one shown and the game shows its
 * own gauge frame (fix map column 11, row 28 = 0x1611): never on the continue screen, the stage transitions or the
 * demo. */
static uint16_t energy_cells[64][8];   /* (the table, read from the P ROM at power-on) */
static bool energy_cells_ok;
static void energy_bar_init(void) {
    uint8_t *pg = malloc(2 * 4096 + 16);   /* (rom_fetch: whole 4 KB pages; the table is 0x10E60-0x1125F) */
    if (!pg) return;
    rom_fetch(pg, 0x10000, 4096); rom_fetch(pg + 4096, 0x11000, 4096);
    const uint8_t *b = pg + 0xe60;
    for (int k = 0; k < 64; k++) for (int i = 0; i < 8; i++) energy_cells[k][i] = (uint16_t)(b[16 * k + 2 * i] << 8 | b[16 * k + 2 * i + 1]);
    free(pg); energy_cells_ok = true;
}
static int energy_bar_runs(const lspc_state_t *st, bool (*sink)(void *, const lspc_run_t *, int)) {
    extern uint8_t p1_energy_on, p1_energy;
    if (!p1_energy_on || !energy_cells_ok || !st->fix_source) return 0;
    if (NEO.ram[0xfdb6 + (NEO.ram[0x1736] ? 1 : 0)] != 1 || NEO.vram[0x7000 + 11 * 32 + 28] != 0x1611) return 0;
    lspc_run_t r[12]; int n = 0;
    const uint16_t *g = energy_cells[p1_energy * 63 / 100];
    #define CELL(c, row, w) (r[n++] = (lspc_run_t){(w) & 0x0fffu, (int16_t)((row) * 8), (int16_t)((row) * 8 + 7), (int16_t)((c) * 8), 0, 0, 1, 0, (uint8_t)((w) >> 12), 0, 1})
    CELL(1, 28, 0x1611); for (int i = 0; i < 8; i++) CELL(2 + i, 28, g[i]); CELL(10, 28, 0x1613);
    CELL(1, 29, 0x1612); CELL(10, 29, 0x1614);
    #undef CELL
    return sink(NULL, r, n) ? n : -1;
}
#endif
#if defined KOF_P1 && (defined GAME_PULSTAR || defined GAME_TURFMAST)   /* (the port's pause below) */
#if defined KOF_SAVE && defined KOF_P1 && defined GAME_PULSTAR
/* the port's own rows of the soft DIP screen (src/kof_options.c; docs/CONTROLES.md, "Barra de energía") */
const char *const kof_port_title[KOF_NPORT_MAX] = {"ENERGY BAR"};
const char *const kof_port_vals[KOF_NPORT_MAX][2] = {{"OFF", "ON"}};
#endif
#ifdef KOF_P1_PLAY
/* The port's pause (docs/CONTROLES.md, "Pausa con START"; src/native/p1hw.c p1_pause_begin decides it at a step's
 * VBlank, p1_n64.c play_vblank calls this): no 68000 step until START's next press on the pad of the player in turn.
 * The VI, the pads (read_pads: also the RESET poll), the sound's mixing (p3_sound_update, the arcade frame of its
 * slot times not stepped: p3_sound_frame is play_vblank's) and the stop screen's watchdog go on. The game's picture
 * stays: the last one built is shown (its colour pass waited for), and the game's own "PAUSED" goes over it as the
 * game's pause task draws it (089-p1 0x36048-0x36086: each frame the string at 0x3610A, "PAUSED", through 0x1610 at
 * fix map 0x722E, row 14 columns 17-22, words 0x2400 | char: palette 2, the cartridge's tiles 0x450 0x441 0x455
 * 0x453 0x445 0x444; then, while its counter (0,a6) is below 12, the string at 0x36112, six spaces, tile 0x420; the
 * counter + 1 & 63, from 0), here over the picture shown (below), never into the game's VRAM or RAM: a tile's
 * pen 0 leaves the picture's pixel. The game's pause task sends no sound command (0x35FEC-0x36106 has no
 * call of 0x1218): the music and effects play on, here too. */
#if defined GAME_TURFMAST
/* turfmast: the game's own pause (0xD8EA, the home mode's SELECT: 200-p1) blinks "PAUSE" at fix map 0x7245, row 5
 * columns 18-22: the bytes at 0xD9F4 (E9 DA EE EC DE) with 0xB500, palette 11, tiles 0x5xx; at 0xDA00 the bytes at
 * 0xD9FA (five F6) put tile 0x5F6 back; its counter 0x102EA5 from 0: on when its low 5 bits are 0, off at 0x18 */
#define PZ_FROW 5
#define PZ_FCOL 18
#define PZ_N 5
#define PZ_PAL 11
#define PZ_TILE 0x500u
#define PZ_ON(c) (((c) & 31) < 24)
static const char pz_text[] = "\xe9\xda\xee\xec\xde", pz_blank[] = "\xf6\xf6\xf6\xf6\xf6";
#else
/* Pulstar: see above */
#define PZ_FROW 14
#define PZ_FCOL 17
#define PZ_N 6
#define PZ_PAL 2
#define PZ_TILE 0x400u
#define PZ_ON(c) ((c) >= 12)
static const char pz_text[] = "PAUSED", pz_blank[] = "      ";
#endif
#define PZ_ROW(fb, y) ((fb) + (8 + PZ_FROW * 8 - LSPC_FIRST_LINE + (y)) * 320 + PZ_FCOL * 8)   /* the text's fix row and column */
/* PZ_W: the pixels from the text's column the pause puts back or draws, the cells' and the picture's own after them */
#define PZ_W 64
static uint32_t pz_under[PZ_W * 8], pz_col[16], pz_cells[PZ_W * 8] __attribute__((aligned(16)));
/* the cells of txt over the picture's pixels (a tile's pen 0 leaves the picture's) into o (stride 320 or PZ_W) */
static void pause_cells(uint32_t *o, int stride, const char *txt) {
    for (int y = 0; y < 8; y++)
        for (int k = 0; k < PZ_N; k++) {
            const uint8_t *t = fix + (PZ_TILE | (uint8_t)txt[k]) * 32u + y * 4;
            for (int x = 0; x < 8; x++) {
                unsigned pen = (t[x / 2] >> ((x & 1) ? 0 : 4)) & 15;
                o[y * stride + k * 8 + x] = pen ? pz_col[pen] : pz_under[y * PZ_W + k * 8 + x];
            }
        }
    for (int y = 0; y < 8; y++) memcpy(o + y * stride + PZ_N * 8, pz_under + y * PZ_W + PZ_N * 8, (PZ_W - PZ_N * 8) * 4);
}
/* by the RDP, as the game's pictures are drawn: src (w x h, RGBA32) at x, y of display buffer b, then shown */
static void pause_blit(surface_t *b, void *src, int w, int h, int x, int y) {
    surface_t s = surface_make(src, FMT_RGBA32, (uint16_t)w, (uint16_t)h, (uint16_t)(w * 4));
    rdpq_attach(b, NULL);
    rdpq_set_mode_standard();
    rdpq_mode_combiner(RDPQ_COMBINER_TEX);
    rdpq_mode_filter(FILTER_POINT);
    rdpq_mode_dithering(DITHER_NONE_NONE);
    rdpq_tex_blit(&s, (float)x, (float)y, NULL);
    rdpq_detach_wait();
    display_show(b);
}
int p1_pause_end(uint8_t start);   /* (src/native/p1hw.c) */
/* The picture on the screen goes into the other display buffer too (by the RDP), and each frame of the pause the
 * cells go into the buffer not shown (the RDP's blit of the 48 x 8 pixels, the CPU composing them), which is then
 * shown (display_get / display_show, as a picture of the game). Without a free buffer (none in the tests), the CPU
 * writes them into the one shown. */
void kof_p1_pause(uint32_t step) {
    if (prev.live) { if (prev.sync) rspq_syncpoint_wait(prev.sp); kof_debug_draw(prev.disp); display_show(prev.disp); prev.live = false; }
    for (int k = 0; k < 2; k++) { uint32_t n = neo_vi_count(); while (neo_vi_count() == n) p3_sound_update(); }   /* (on the screen by now) */
    rspq_wait();
    uint32_t org = *(volatile uint32_t *)0xA4400004 & 0xffffff, w = *(volatile uint32_t *)0xA4400008;
    uint32_t *shown = (w == 320 && org) ? (uint32_t *)(0xA0000000u | org) : NULL;
    bool cells = shown && fix && fix_bank == 0;   /* (the cartridge's fix bank: the one play shows) */
    surface_t *d = cells ? display_try_get() : NULL;
    if (cells) {
        for (int y = 0; y < 8; y++) memcpy(pz_under + y * PZ_W, PZ_ROW(shown, y), PZ_W * 4);
        unsigned bank = (NEO.snap_latch & 0x80) ? 0x1000 : 0;
        for (int c = 0; c < 16; c++) pz_col[c] = colour_rgba(NEO.snap_pal[bank + PZ_PAL * 16 + c], NEO.snap_latch & 1);
        if (d) pause_blit(d, shown, 320, 240, 0, 0);
    }
    debugf("KOF PAUSE shown (cells %d, buffers %d)\n", cells, d != NULL);
    for (unsigned c = 0;; c = (c + 1) & 63) {
        if (cells) {
            const char *txt = PZ_ON(c) ? pz_text : pz_blank;
            surface_t *b = d ? display_try_get() : NULL;   /* (none free yet: this frame's cells are drawn at the next) */
            if (b) { pause_cells(pz_cells, PZ_W, txt); data_cache_hit_writeback(pz_cells, sizeof pz_cells); pause_blit(b, pz_cells, PZ_W, 8, PZ_FCOL * 8, 8 + PZ_FROW * 8 - LSPC_FIRST_LINE); }
            else if (!d) pause_cells(PZ_ROW(shown, 0), 320, txt);
        }
        kof_crash_alive(step);
        uint32_t n = neo_vi_count(); while (neo_vi_count() == n) p3_sound_update();
        read_pads();
        if (p1_pause_end(pads.start)) break;
    }
    if (cells) {   /* (the picture without the cells until the next one) */
        surface_t *b = d ? display_try_get() : NULL;
        if (b) { memcpy(pz_cells, pz_under, sizeof pz_cells); data_cache_hit_writeback(pz_cells, sizeof pz_cells); pause_blit(b, pz_cells, PZ_W, 8, PZ_FCOL * 8, 8 + PZ_FROW * 8 - LSPC_FIRST_LINE); }
        else if (!d) for (int y = 0; y < 8; y++) memcpy(PZ_ROW(shown, y), pz_under + y * PZ_W, PZ_W * 4);
    }
}
#endif
#endif
static void video_frame_x(neo_hw_t *hw, bool skip);
static void video_frame(neo_hw_t *hw, bool skip) {
#ifdef KOF_PROF
    prof_in_video = true; video_frame_x(hw, skip); prof_cpu_t0 = TICKS_READ(); prof_in_video = false;
#else
    video_frame_x(hw, skip);
#endif
#ifdef KOF_LIVE_STAT
    if (ls_bb > 6) debugf("KOF LSTAT frame=%llu live_band=%lu pieces=%lu band_build=%lu bb_us=%lu vram_entries=%lu\n", (unsigned long long)hw->frame_no,
        (unsigned long)ls_lb, (unsigned long)ls_lp, (unsigned long)ls_bb, (unsigned long)TICKS_TO_US(ls_bbt), (unsigned long)ls_vw);
    ls_bb = ls_lb = ls_lp = ls_bbt = ls_vw = 0;
    if (hw->frame_no % 600 == 0) { extern uint32_t lspc_simple[4];
        debugf("KOF SIMPLE frame=%llu runs_simple=%lu runs_other=%lu spr_simple=%lu spr_other=%lu\n", (unsigned long long)hw->frame_no,
            (unsigned long)lspc_simple[0], (unsigned long)lspc_simple[1], (unsigned long)lspc_simple[2], (unsigned long)lspc_simple[3]);
        memset(lspc_simple, 0, sizeof lspc_simple); }
#endif
#ifdef KOF_REUSE_STAT
    { extern uint32_t lspc_rs[6], rdp_rs[10]; extern void lspc_rs_frame(void), rdp_rs_frame(void);
      /* (src/lspc.c: the tile-list reuse counters of this frame's builds; src/rdp_lspc.c: its records') */
      if (lspc_rs[0]) debugf("KOF RS %llu builds=%lu calls=%lu hit=%lu lines=%lu hitlines=%lu over=%lu"
          " jobs=%lu tiles=%lu rsame=%lu rnopal=%lu rnoaddr=%lu rneither=%lu rsametiles=%lu blkchg=%lu palchg=%lu recbytes=%lu\n", (unsigned long long)hw->frame_no,
          (unsigned long)lspc_rs[0], (unsigned long)lspc_rs[1], (unsigned long)lspc_rs[2], (unsigned long)lspc_rs[3], (unsigned long)lspc_rs[4], (unsigned long)lspc_rs[5],
          (unsigned long)rdp_rs[0], (unsigned long)rdp_rs[1], (unsigned long)rdp_rs[2], (unsigned long)rdp_rs[3], (unsigned long)rdp_rs[4], (unsigned long)rdp_rs[5],
          (unsigned long)rdp_rs[6], (unsigned long)rdp_rs[7], (unsigned long)rdp_rs[8], (unsigned long)rdp_rs[9]);
      memset(lspc_rs, 0, sizeof lspc_rs); memset(rdp_rs, 0, sizeof rdp_rs); lspc_rs_frame(); rdp_rs_frame(); }
#endif
#ifdef KOF_PRE_CHECK
    /* (src/lspc.c LSPC_PRE_CHECK: the builds that took the kept SCB3 parse and those that took the counts too, all
     * checked against them worked out again) */
    if (hw->frame_no % 600 == 0) { extern uint32_t lspc_pre_hits, lspc_pre_checked;
        debugf("KOF PRE %llu parse=%lu counts=%lu\n", (unsigned long long)hw->frame_no, (unsigned long)lspc_pre_checked, (unsigned long)lspc_pre_hits); }
#endif
}
static void video_frame_x(neo_hw_t *hw, bool skip) {
    uint32_t t0 = TICKS_READ();
    if (!split_row) lspc_pre_reset();   /* (a frame with no band: its one build) */
#ifdef KOF_NATIVE
    bool quiet = hw->wmax && !hw->nw && !nhw_h.pre_w && !hw->wlost;
    uint8_t aa = hw->snap_aa_disabled ? 8 : (uint8_t)(hw->aa_counter & 7);   /* (no mode write: the frame-start one) */
    bool still = quiet && still_ok && aa == still_aa && !kof_debug_on();
    if (!quiet) still_ok = false;
#ifndef KOF_CHECK
    if (still && !skip) { v_still++; read_pads(); video_skip(t0); return; }
#endif
#endif
    if (skip && !split_row) { read_pads(); video_skip(t0); return; }   /* (a frame with rows drawn: built) */
    uint32_t lw = 0, lm = late_poll(true, &lw);   /* the previous frame's pass, if no poll found a buffer */
    uint32_t lt = late_ticks; late_ticks = 0;     /* late submissions since the previous frame: video time */
#ifdef KOF_NATIVE
    pic_still = still ? 2 : quiet;   /* (after the previous picture's late pass) */
#endif
    read_pads();
    /* the frame's state: VRAM and the visible palette bank at its start; the auto-animation counter of its
     * picture (stepped at line 256, neo_hw.c frames_until). lspc_build applies the frame's writes to neo_hw's
     * frame-start VRAM itself (no 68 KB copy: after frame_end, neo_hw's snapshot copies again every block a
     * write marked, and every write lspc applies is one of them; docs/MEMORY.md). The native build's is NEO.vram
     * itself with the frame's log undone (nhw_frame_vram_inplace): the build applies the log again, which leaves
     * it as the 68000 left it, and no snapshot pass runs in the frames whose picture is skipped. */
    unsigned bank = (hw->snap_latch & 0x80) ? 0x1000 : 0;
    const uint16_t *pal0 = hw->snap_pal + bank;     /* read only: the CPU colour pass below works on a copy */
#if defined(KOF_CHECK) && defined(KOF_NATIVE)
    if (!hw->wlost) memcpy(hw->snap_vram, hw->vram, sizeof hw->snap_vram);   /* (unused in place: the check's copy) */
#endif
#ifdef KOF_SLOW_DETAIL
    uint32_t t_fs = TICKS_READ();
#endif
    lspc_state_t st; neo_hw_lspc_state(&st);
#ifdef KOF_SLOW_DETAIL
    t_fs = TICKS_READ() - t_fs;
#endif
    st.aa_counter = hw->aa_counter;
    const lspc_state_t st0 = st;   /* the start for a second build: st.vram with the log undone again */
    int shadow = hw->snap_latch & 1;
    int nw = hw->nw, npal = 0; bool unhandled = false; unsigned latch = hw->snap_latch;
    if (hw->wlost) frames_lost++;
#ifdef KOF_NATIVE   /* (the palette and latch entries lie in nhw_other_lo..hi) */
    for (int i = nhw_other_lo, e = nhw_other_hi + 1; i < e; i++) {
#else
    for (int i = 0; i < nw; i++) {
#endif
        const lspc_write_t *w = &hw->wlog[i];
        if (w->kind == LSPC_W_PALETTE) { if (npal < MAX_PAL_WRITES) palwrites[npal++] = *w; }   /* more: colour.c takes the CPU pass */
        /* palette bank, shadow or fix source changed in the frame: as in the captured set, not handled */
        else if (w->kind == LSPC_W_LATCH && (w->addr == 0 || w->addr == 5 || w->addr == 7)) {
            unsigned bit = 1u << w->addr, v = (w->data & 1) ? bit : 0;
            if ((latch & bit) != v) unhandled = true;
            latch = (latch & ~bit) | v;
        }
    }
#ifdef KOF_CHECK
    /* the log's old values against the frame-start VRAM: the first write to each word must have its snapshot
     * value (the retry undoes the log backwards with them) */
    { static uint32_t seen[0x8800 / 32], bad;
      memset(seen, 0, sizeof seen);
      for (int i = 0; i < nw; i++) {
          const lspc_write_t *w = &hw->wlog[i];
          if (w->kind != LSPC_W_VRAM || w->addr >= 0x8800 || (seen[w->addr >> 5] >> (w->addr & 31) & 1)) continue;
#ifdef KOF_NATIVE   /* (in place: the writes nhw_frame_state undid, a tail of each word's) */
          if (!hw->wlost && w->line < LSPC_FIRST_LINE && !NHW_UNDO_BEFORE_FIRST_LINE(w->addr)) continue;
#endif
          seen[w->addr >> 5] |= 1u << (w->addr & 31);
          if (w->old != st.vram[w->addr] && bad++ < 5)
              debugf("KOF UNDO frame=%llu write %d addr=%04x old=%04x snapshot=%04x\n", (unsigned long long)hw->frame_no, i, w->addr, w->old, st.vram[w->addr]);
      } }
#endif
    /* a latch change in the frame: the picture in bands (band_build, band_colour) */
    bool banded = unhandled || split_row;
#ifdef KOF_CHECK   /* its latch entries: bit, value, line */
    if (banded && frames_banded < 40)
        for (int i = 0; i < nw; i++) if (hw->wlog[i].kind == LSPC_W_LATCH)
            debugf("KOF BANDS   latch bit=%u value=%u line=%d\n", hw->wlog[i].addr, hw->wlog[i].data & 1, hw->wlog[i].line);
#endif
    if (hw->wlost && frames_lost <= 40) debugf("KOF LOST frame=%llu writes=%d lost=%d last_line=%d\n", (unsigned long long)hw->frame_no, nw, hw->wlost, nw ? hw->wlog[nw - 1].line : -1);
    uint16_t *tl = ftlut[par]; surface_t *pen_surface = &pen_surfaces[par];
    int n = -1;
    uint32_t t_b0 = TICKS_READ();
    /* lspc's fix layer cache (lspc_state_t.follows): this frame's start state is the last built frame's with all
     * of its writes applied when it is the next frame and none of its writes were lost to lspc; and none of this
     * frame's either: with writes lost the log lacks some fix map writes and the VRAM is the frame's end
     * (nhw_frame_state), so lspc's "no fix write changed the map" (fix_emit_rows: every row from the cache without
     * comparing it) would hold for a map that changed. Its rows are compared by fix_dirty instead (nhw.c wlog marks
     * the row of a lost write too). Found with the BIOS eyecatch of Pulstar (chain_boot, frames 527-531 lose
     * writes; the stripes over the NEO-GEO letters stayed in the cache until frame 748) */
    static uint64_t built_frame = ~0ull; static bool built_lost = true;
#ifdef NHW_LIVE
    st.follows = 0;   /* (the fix map's writes are not in the log: fix_dirty says which rows changed) */
#else
    st.follows = !built_lost && !hw->wlost && hw->frame_no == built_frame + 1;
#endif
    if (banded) {
        if (frames_banded++ < 40) debugf("KOF BANDS frame=%llu rows_drawn_before=%d\n", (unsigned long long)hw->frame_no, split_row);
#ifdef NHW_LIVE
        band_row0 = live_col_row;   /* (live_band's rows are not coloured yet, but for live_split's) */
        live_col_row = 0;
        n = live_pieces(hw, &st, nw, split_row, LSPC_SCREEN_H, tl, pen_surface);
        nhw_live_rows = 0;
#else
        band_row0 = split_row;
        n = band_build(hw, &st, &st0, nw, split_row, LSPC_SCREEN_H, tl, pen_surface);
#endif
        split_row = 0;
    }
    else for (int attempt = 0; attempt < 2 && n < 0; attempt++) {
        if (attempt) {
            /* every slot pinned by this frame or the previous one: once the RDP and the RSP are done with the
             * previous frame its slots are free; the blocks this attempt gave a slot are decoded (spr_cache_flush
             * keeps its list consistent) and the frame is built again from its start state */
            frames_retried++;
            if (!spr_cache_flush()) fail("sprite block", (uint32_t)hw->frame_no);
            rspq_wait();
            spr_cache_frame();
            for (int i = hw->nw - 1; i >= 0; i--) if (hw->wlog[i].kind == LSPC_W_VRAM) st.vram[hw->wlog[i].addr] = hw->wlog[i].old;
            st = st0; st.follows = 0;
        }
        for (int i = 0; i < 256; i++) remap[i] = -1;
        remap[255] = 0; used_pal[0] = 255; kpal = 1;
        spr_cache_stats = (spr_cache_stats_t){0};
        if (fix_bank != (st.fix_source ? 0 : 1)) { rspq_wait(); fix_read(st.fix_source ? 0 : 1); fix_switches++; }
        inflight_wait_old(); rdp_lspc_begin(fix, tl, remap, used_pal, &kpal);
        n = lspc_build_path(&st, hw->wlog, nw, zoomy, spr_cache_tiles() - 1, blank[st.fix_source ? 0 : 1], rdp_lspc_run, rdp_lspc_jobs, NULL, -1);
#if defined KOF_P1 && defined GAME_PULSTAR
        if (n >= 0) { int k = energy_bar_runs(&st, rdp_lspc_run); n = k < 0 ? -1 : n + k; }   /* (the port's energy bar, over the picture) */
#endif
    }
#ifdef NHW_LIVE
    if (n < 0 && !banded) {   /* (more blocks than the cache holds: the picture in bands, band_build halving them) */
        for (int i = hw->nw - 1; i >= 0; i--) if (hw->wlog[i].kind == LSPC_W_VRAM) st.vram[hw->wlog[i].addr] = hw->wlog[i].old;
        st = st0; st.follows = 0;
        banded = true; band_row0 = 0; live_col_row = 0; split_row = 0; frames_banded++;
        n = live_pieces(hw, &st, nw, 0, LSPC_SCREEN_H, tl, pen_surface);
        nhw_live_rows = 0; split_row = 0;
    }
#endif
    if (n < 0) {
        debugf("KOF BUILD FAIL frame=%llu rdp_words=%d cache_hits=%lu cache_misses=%lu writes=%d\n", (unsigned long long)hw->frame_no,
               rdp_lspc_words(), (unsigned long)spr_cache_stats.hits, (unsigned long)spr_cache_stats.misses, nw);
        fail("sprite cache or RDP command buffer full", (uint32_t)hw->frame_no);
    }
    built_frame = hw->frame_no; built_lost = hw->wlost != 0 || banded;
#ifdef KOF_NATIVE
    still_ok = quiet; still_aa = aa;
    nhw_h.fix_rows |= banded ? 0xffffu : st.fix_dirty;   /* the fix map rows this picture left changed, for the next one (lspc.h fix_dirty) */
#endif
#if defined(KOF_CHECK) && defined(KOF_NATIVE)
    /* the build applied the whole log again (lspc.c: every line is before END_LINE): NEO.vram as the 68000 left it */
    if (!hw->wlost && memcmp(hw->snap_vram, hw->vram, sizeof hw->snap_vram)) { if (snap_bad++ < 5) debugf("KOF SNAP frame=%llu VRAM after the build differs from the frame's end\n", (unsigned long long)hw->frame_no); }
#endif
    pf_vram = st.vram; pf_gen = (uint32_t)hw->frame_no;
    uint32_t t_b1 = TICKS_READ();
    /* one frame in 60: the same build again at once, from the same start state (the retry path's steps), to
     * time it with the caches warm (the 68000 ran just before the first one); the records and pins come out the
     * same, so the picture does not change */
#ifdef KOF_MEASURE_WARM   /* make kof98.z64 N64_CFLAGS+=-DKOF_MEASURE_WARM (docs/INTEGRATION.md 3.2) */
    if (!banded && hw->frame_no % 60 == 30) {
        uint32_t lp[8]; memcpy(lp, lspc_prof, sizeof lp);
        if (!spr_cache_flush()) fail("sprite block", (uint32_t)hw->frame_no);
        for (int i = hw->nw - 1; i >= 0; i--) if (hw->wlog[i].kind == LSPC_W_VRAM) st.vram[hw->wlog[i].addr] = hw->wlog[i].old;
        st = st0; st.follows = 0;
        for (int i = 0; i < 256; i++) remap[i] = -1;
        remap[255] = 0; used_pal[0] = 255; kpal = 1;
        uint32_t tw0 = TICKS_READ();
        inflight_wait_old(); rdp_lspc_begin(fix, tl, remap, used_pal, &kpal);
        n = lspc_build_path(&st, hw->wlog, nw, zoomy, spr_cache_tiles() - 1, blank[st.fix_source ? 0 : 1], rdp_lspc_run, rdp_lspc_jobs, NULL, -1);
        uint32_t tw1 = TICKS_READ();
        if (n < 0) fail("rebuild", (uint32_t)hw->frame_no);
        memcpy(lspc_prof, lp, sizeof lp);
        warm_cold += t_b1 - t_b0; warm_warm += tw1 - tw0; warm_n++;
        t_b1 = TICKS_READ() - (tw1 - tw0) - (tw0 - t_b1);   /* the video time without the extra build */
    }
#endif
    /* The TLUT and the colour tables are written while picture N-1's RDP and colour pass may still run:
     * - the TLUT: two (ftlut), this picture's is the one picture N-2 read; its draw's fence first (inflight_wait_old,
     *   at once when the builds above waited for it already);
     * - the colour tables: two sets (colour.c colour_table_sets), and colour_prepare writes the set picture N-2's
     *   colour pass read, which picture N-1's video_frame waited for (prev.sp) before it showed picture N-2.
     * Then picture N-1's syncpoint (below), before the sound's frame */
    inflight_wait_old();
    /* the sound's frame here, where the RSP is idle (frame N-1's work done, frame N's not queued yet): the mixer's
     * RSP work (libdragon mixer.c: rspq_highpri_begin, then rspq_highpri_sync) runs at once. After this frame's
     * submit it waited for the RDP: the highpri queue only goes in between commands, and rsp_rects is one command
     * that feeds the RDP all the rectangles, then the colour pass's rdpq_fence spins (RSPQCmd_RdpWaitIdle) until
     * the RDP is done; in the attract's full-screen pictures (28 ms of RDP) the mixer waited about 28 ms at
     * almost every built picture. Only when the mixing happens changes, not the samples nor the picture */
    int k = kpal;
    uint16_t bgw;
    bool on_rsp = false;
    if (banded) bgw = (uint16_t)((remap[255] * 16 + 15) << 2 | 1);   /* (drawn: band_build) */
    else on_rsp = colour_prepare(pal0, remap, used_pal, k, shadow, palwrites, npal, tl, &bgw);
    /* picture N-1's RDP and colour pass done (what is left of them after colour_prepare), so the RSP is idle for
     * the sound below */
    if (prev.live && prev.sync) { uint32_t t = TICKS_READ(); rspq_syncpoint_wait(prev.sp); prev.sync = false; tl_wait_ticks += TICKS_READ() - t; }
#ifdef KOF_HWSTRESS
    if (prev.live) hw_fb(&prev);
#endif
    uint32_t t_au = TICKS_READ(); audio_feed(); t_au = TICKS_READ() - t_au;
#ifdef KOF_COLOUR_STAT   /* (make KOF_COLOUR_STAT=1) each picture sent to the CPU colour pass, and why (colour.h) */
    if (!on_rsp && colour_stat.fails <= 2000)
        debugf("KOF COLOUR CPU frame=%llu banded=%d bands=%d ids=%d palettes=%d writes=%d\n", (unsigned long long)hw->frame_no, (int)banded,
               colour_stat.bands, colour_stat.ids, banded ? k : colour_stat.palettes, colour_stat.writes);
#endif
    uint32_t t_c1, t_d1;
    if (banded) t_c1 = t_d1 = TICKS_READ();
    else {
    data_cache_hit_writeback(tl, (unsigned)((k * 32 + 15) & ~15));
    t_c1 = TICKS_READ();
    if (!spr_cache_flush()) fail("sprite block", (uint32_t)hw->frame_no);
    t_d1 = TICKS_READ();
    rdp_lspc_draw(pen_surface, bgw);
    inflight_push();
    }
    v_misses += spr_cache_stats.misses; v_hits += spr_cache_stats.hits; v_writes += (uint32_t)nw;
    { uint32_t r = (uint32_t)rdp_lspc_words(); v_recs += r; if (r > v_recs_max) v_recs_max = r; }
    /* the sprite cache slots this frame holds (its distinct 8-tile blocks): a frame fails when it needs more than
     * there are (the retry above frees the previous frame's), so pinned_max against cache_slots is the margin */
    { uint32_t b = (uint32_t)spr_cache_pinned(); if (b > v_pinned_max) v_pinned_max = b; }
#if defined(KOF_CHECK) && defined(KOF_NATIVE)
    { int b = spr_cache_pinned(), r = rdp_lspc_words();
      if (b > c_blocks_max) { c_blocks_max = b; c_blocks_frame = hw->frame_no; }
      if (r > c_recs_max) { c_recs_max = r; c_recs_frame = hw->frame_no; } }
#endif
    /* frame N-1 (its RDP and RSP work overlapped this frame's build): waited for, shown and checked; then a
     * display buffer for this frame (two buffers: the one N-1 replaces is free at the next vertical blank) */
    uint32_t t_w = TICKS_READ();
    if (prev.live && prev.sync) rspq_syncpoint_wait(prev.sp);
    /* checked against MAME first, then the DEBUG overlay (if on) drawn over it, then shown */
    if (prev.live) { check_picture(&prev); kof_debug_draw(prev.disp); display_show(prev.disp); prev.live = false; }
    surface_t *disp = band_disp ? band_disp : (on_rsp || banded) ? display_try_get() : display_get();
    if (disp && !band_disp && colour_rows_pending()) colour_rows_flush((uint32_t *)disp->buffer + 8 * 320);
    band_disp = NULL;
    uint32_t t_w1 = TICKS_READ();
    /* one built picture in 8 (frame_no & 7 never hit when the frameskip builds every 4th frame), only for the DEBUG
     * overlay or make KOF_RSP_MEASURE=1 (rsp_rdp in the KOF LIVE lines): the CPU waits for that picture's RSP and
     * RDP, about 2 % of a combat frame in ares (docs/PERFORMANCE.md, "MAX_SKIP=1"), otherwise rsp_rdp=0/0 */
#ifdef KOF_RSP_MEASURE
    static uint32_t pictures; bool measure = (pictures++ & 7) == 0;
#elif defined GAME_PULSTAR   /* (its panel shows no RSP+RDP figure: the panel does not wait for the RSP) */
    static uint32_t pictures; bool measure = false; (void)pictures;
#else
    static uint32_t pictures; bool measure = (pictures++ & 7) == 0 && kof_debug_on();
#endif
    uint32_t t_meas = 0;
    if (on_rsp) {
        if (disp) t_meas = colour_out(disp, pen_surface->buffer, measure, hw->frame_no);
        else { late = (typeof(late)){true, measure, pen_surface->buffer, hw->frame_no, 0}; late_surf = pen_surface; }
    } else {
        /* src/main.c's CPU colour pass (a frame with more palettes than the RSP tables hold) */
        uint32_t *out = disp ? disp->buffer : NULL;
        bool col_rsp = false;
        if (banded) {
            band_disp = disp;   /* (band_need_out may take one) */
            col_rsp = band_colour(hw, nw, k, pen_surface->buffer, out, band_row0, LSPC_SCREEN_H); frames_cpu_colour += !col_rsp;
            disp = band_disp; band_disp = NULL;
            if (disp) border_clear(disp->buffer);
        }
        else {
        border_clear(out);
        frames_cpu_colour++;
        rspq_wait();
        data_cache_hit_invalidate(pen_surface->buffer, LSPC_SCREEN_W * LSPC_SCREEN_H * 2);
        memcpy(palram, pal0, sizeof palram);
        for (int j = 0; j < k; j++) for (int c = 0; c < 16; c++) pens[j * 16 + c] = colour_rgba(palram[used_pal[j] * 16 + c], shadow);
        int wi = 0;
        for (int y = 0; y < LSPC_SCREEN_H; y++) {
            for (; wi < nw && hw->wlog[wi].line <= y + LSPC_FIRST_LINE; wi++)
                if (hw->wlog[wi].kind == LSPC_W_PALETTE) {
                    unsigned a = hw->wlog[wi].addr & 0xfff; palram[a] = hw->wlog[wi].data;
                    if (remap[a >> 4] >= 0) pens[remap[a >> 4] * 16 + (a & 15)] = colour_rgba(hw->wlog[wi].data, shadow);
                }
            const uint64_t *src = (const uint64_t *)pen_surface->buffer + y * (LSPC_SCREEN_W / 4);
            uint64_t *dst = (uint64_t *)(out + (y + 8) * 320);
            const uint8_t *pb = (const uint8_t *)pens;
            for (int x = 0; x < LSPC_SCREEN_W / 4; x++) {
                uint64_t p = src[x];
                uint32_t a = (uint32_t)(p >> 47) & 0x3ffc, b = (uint32_t)(p >> 31) & 0x3ffc, c = (uint32_t)(p >> 15) & 0x3ffc, d = (uint32_t)(p << 1) & 0x3ffc;
                dst[2 * x] = (uint64_t)*(const uint32_t *)(pb + a) << 32 | *(const uint32_t *)(pb + b);
                dst[2 * x + 1] = (uint64_t)*(const uint32_t *)(pb + c) << 32 | *(const uint32_t *)(pb + d);
            }
        }
        }
        if (!disp) { late = (typeof(late)){true, measure, NULL, hw->frame_no, pic_still}; late_surf = pen_surface; }   /* its rows deferred: late_poll */
        else if (col_rsp) { rspq_syncpoint_t sp = rspq_syncpoint_new(); rspq_flush(); prev = (shown_t){true, true, sp, disp, hw->frame_no, pic_still}; }
        else prev = (shown_t){true, false, 0, disp, hw->frame_no, pic_still};
    }
    par ^= 1;
#ifdef NHW_LIVE
    band_pens_surface = &pen_surfaces[par];   /* the next picture's bands */
#endif
#ifdef KOF_SLOW_DETAIL
    /* a picture whose copy and build pass 10 ms: its log and where the time went (nhw_frame_state's log_lines and
     * undo, the rest of the copy, lspc_build_path's parts) */
    if (TICKS_TO_US(t_b1 - t0) >= 10000) {
        extern uint32_t nhw_fs_ticks[2];
        int nv = 0, pre = 0, vis = 0, fixw = 0;
        for (int i = 0; i < nw; i++) if (hw->wlog[i].kind == LSPC_W_VRAM) {
            nv++; if (hw->wlog[i].line < LSPC_FIRST_LINE) pre++; else vis++;
            if (NHW_UNDO_BEFORE_FIRST_LINE(hw->wlog[i].addr)) fixw++; }
        debugf("KOF SLOWV neo_frame=%llu writes=%d vram=%d before_first_line=%d visible=%d fix_map=%d pal=%d lost=%d copy=%lu frame_state=%lu log_lines=%lu undo=%lu build=%lu prep=%lu scb3=%lu items=%lu sprites=%lu fix=%lu other=%lu\n",
               (unsigned long long)hw->frame_no, nw, nv, pre, vis, fixw, npal, (int)hw->wlost, (unsigned long)TICKS_TO_US(t_b0 - t0 - lw - lm),
               (unsigned long)TICKS_TO_US(t_fs), (unsigned long)TICKS_TO_US(nhw_fs_ticks[0]), (unsigned long)TICKS_TO_US(nhw_fs_ticks[1]),
               (unsigned long)TICKS_TO_US(t_b1 - t_b0), (unsigned long)TICKS_TO_US(lspc_prof[1]), (unsigned long)TICKS_TO_US(lspc_prof[2]),
               (unsigned long)TICKS_TO_US(lspc_prof[4]), (unsigned long)TICKS_TO_US(lspc_prof[5]), (unsigned long)TICKS_TO_US(lspc_prof[3]),
               (unsigned long)TICKS_TO_US(lspc_prof[0]));
    }
#endif
#ifdef KOF_FRAME_LOG
    debugf("KOF VP %llu %lu %lu %lu %lu\n", (unsigned long long)hw->frame_no, (unsigned long)TICKS_TO_US(lspc_prof[2]),
           (unsigned long)TICKS_TO_US(lspc_prof[4]), (unsigned long)TICKS_TO_US(lspc_prof[5]), (unsigned long)TICKS_TO_US(lspc_prof[3]));
#endif
    for (int i = 0; i < 8; i++) v_lprof[i] += lspc_prof[i];
    memset(lspc_prof, 0, sizeof lspc_prof);
    for (int i = 0; i < 3; i++) if (lspc_stat[i] > v_lstat_max[i]) v_lstat_max[i] = lspc_stat[i];
    v_line_path += lspc_stat[3];
#ifdef KOF_SLOW_DETAIL
    sv_line = lspc_stat[3];
#endif
    dbg_runs = lspc_stat[2];
    memset(lspc_stat, 0, sizeof lspc_stat);
    uint32_t t1 = TICKS_READ();
    uint32_t v_us = TICKS_TO_US((t1 - t0) - t_au - (t_w1 - t_w) - t_meas - lw - lm + lt);
    stat_add(S_VIDEO, v_us);
    vpart[V_COPY] += (t_b0 - t0) - lw - lm; vpart[V_BUILD] += t_b1 - t_b0; vpart[V_COLOUR] += (t_c1 - t_b1) - t_au; vpart[V_DECODE] += t_d1 - t_c1;
    vpart[V_DRAW] += t_w - t_d1; vpart[V_SUBMIT] += (t1 - t_w1) - t_meas + lt; v_frames++;
    stat_add(S_WAIT, TICKS_TO_US((t_w1 - t_w) + lw));
#ifndef KOF_P1_PLAY   /* (P1's playable cartridge: play_vblank's, frame_cb) */
    stat_add(S_AUDIO, TICKS_TO_US(t_au));
#endif
#ifdef KOF_SLOW_DETAIL
    sv_video = v_us; sv_audio = TICKS_TO_US(t_au); sv_wait = TICKS_TO_US((t_w1 - t_w) + lw); sv_built = 1;
    sv_copy = TICKS_TO_US((t_b0 - t0) - lw - lm); sv_build = TICKS_TO_US(t_b1 - t_b0); sv_colour = TICKS_TO_US((t_c1 - t_b1) - t_au); sv_draw = TICKS_TO_US(t_w - t_d1);
#endif
    video_ticks += t1 - t0;
#ifdef KOF_DIAG
    dbg.video_us = v_us; dbg.audio_us = TICKS_TO_US(t_au);
#endif
    if (kof_debug_on()) {
        dbg.video_us = v_us; dbg.audio_us = TICKS_TO_US(t_au);
        if (t_meas | lm) dbg.rsp_rdp_us = TICKS_TO_US(t_meas | lm);
        dbg.spr_misses = spr_cache_stats.misses; dbg.spr_hits = spr_cache_stats.hits;
        dbg.sprites = dbg_runs; dbg.tiles = (uint32_t)rdp_lspc_words();
        uint32_t pw = 0; for (int i = 0; i < nw; i++) pw += hw->wlog[i].kind == LSPC_W_PALETTE;
        dbg.palette_writes = pw;
    }
}

/* ---- frames handed over by neo_hw (line 240): picture, sound, times ---- */
static uint64_t frames_done;
static void stats_line(const char *tag, int last);
static bool log_on;   /* a log is there to read (main): without one, a console alone, no LIVE line is put together (1.5-2.5 ms) */
static void perf_frame(uint32_t now);
static void frame_cb(neo_hw_t *hw) {
    uint32_t now = TICKS_READ();
#ifdef KOF_SAVE
    /* a game over (src/kof_save_watch.h, docs/CONTROLES.md) */
    { static kof_save_watch_t w; unsigned ev = kof_save_watch(&w);
      for (int p = 0; p < 2; p++)
          if (ev >> p & 1) { debugf("KOF SAVE game over: 0x10fdb%x %u -> %u\n", 6 + p, w.prev[p], w.mode[p]); kof_save_request(NEO.sram); }
      if (ev & 4) {
          debugf("KOF SAVE slot copy: 0xd%05lx-0xd%05lx\n", (unsigned long)NEO.slot_lo, (unsigned long)NEO.slot_hi - 1);
          kof_save_request(NEO.sram);
      }
      kof_save_watch_done(ev); }
    kof_save_frame(NEO.sram);   /* (the frame's end: the 68000 is between frames) */
#endif
#ifdef KOF_NATIVE
    /* the native code's time: since the last frame, less the video's (this callback runs inside it) */
    static uint32_t v_last;
    late_poll(false, NULL);
#ifdef KOF_BOOT_BLOCKS
    { static uint64_t org; if (NEO.origin != org) { org = NEO.origin; spr_cache_hold_arm(); } }   /* the watchdog's reset */
#endif
    cpu_ticks_frame = (now - frame_t0) - (video_ticks - v_last);
    v_last = video_ticks;   /* (before this frame's video_frame: the interval from frame_t0 = now holds it) */
#ifdef KOF_P1_PLAY
    {   /* the step's end, src/native/p1_n64.c play_vblank, is in the interval too: its sound apart, its wait for the VI out */
        extern uint32_t p1_play_snd, p1_play_wait; static uint32_t s_last, w_last;
        const uint32_t ds = p1_play_snd - s_last, dw = p1_play_wait - w_last;
        s_last += ds; w_last += dw; cpu_ticks_frame -= ds + dw;
        stat_add(S_AUDIO, TICKS_TO_US(ds));
    }
#endif
#else
    /* this callback runs inside recomp_step: the step's part up to here belongs to this frame (a step that hands
     * over several frames, with skipped pictures, gives each its own part, not all of it to the frame after it) */
    cpu_ticks_frame += (now - step_t0) - (video_ticks - step_v0);
#endif
#ifdef KOF_SLOW_DETAIL
    /* the previous frame's video parts (in this interval) and its build's sprite blocks */
    const uint32_t pv_copy = sv_copy, pv_build = sv_build, pv_colour = sv_colour, pv_draw = sv_draw, pv_line = sv_line;
    const uint32_t pv_video = sv_video, pv_audio = sv_audio, pv_wait = sv_wait, pv_built = sv_built,
                   pv_misses = spr_cache_stats.misses, pv_decode = spr_cache_stats.decode_us;
    if (pv_built) spr_cache_stats.misses = spr_cache_stats.decode_us = 0;
#endif
    BOOTSTAGE(0x20);
    video_frame(hw, pace(now));
    BOOTSTAGE(0x21);
#ifdef KOF_BOOTSTAGE
    bootstage_frame((uint32_t)hw->frame_no); if (hw->frame_no == 1) BOOTSTAGE(0x11);
#endif
    /* DEBUG mode: this frame's figures and game state, drawn over its picture when the next frame shows it */
    dbg.frame_no = hw->frame_no; dbg.frame_us = TICKS_TO_US(now - frame_t0); dbg.cpu_us = TICKS_TO_US(cpu_ticks_frame);
    if (kof_debug_on()) { heap_stats_t h; sys_get_heap_stats(&h); dbg.ram_free = (uint32_t)(h.total - h.used); }
    kof_debug_frame(&dbg, NEO.ram);
    stat_add(S_CPU, TICKS_TO_US(cpu_ticks_frame));
    stat_add(S_FRAME, TICKS_TO_US(now - frame_t0));
    /* a frame over KOF_SLOW_US: what its CPU part did (pages, overlays, sound commands) and the video's last
     * figures (the previous frame's picture) */
    if (TICKS_TO_US(now - frame_t0) >= KOF_SLOW_US)
        debugf("KOF SLOW frame=%llu neo_frame=%lu us=%lu cpu=%lu pages=%lu/%luus ovl=%lu/%luus latches=%lu/%luus z80=%lu/%luus interp=%llu video_prev=%lu spr_misses=%lu\n",
               (unsigned long long)frames_done + 1, (unsigned long)hw->frame_no, (unsigned long)TICKS_TO_US(now - frame_t0),
               (unsigned long)TICKS_TO_US(cpu_ticks_frame), (unsigned long)sl_n[SL_PAGE], (unsigned long)TICKS_TO_US(sl_t[SL_PAGE]),
               (unsigned long)sl_n[SL_OVL], (unsigned long)TICKS_TO_US(sl_t[SL_OVL]), (unsigned long)sl_n[SL_LATCH],
               (unsigned long)TICKS_TO_US(sl_t[SL_LATCH]), (unsigned long)sl_n[SL_Z80], (unsigned long)TICKS_TO_US(sl_t[SL_Z80]),
               (unsigned long long)(&m68k_interp_insns ? m68k_interp_insns : 0), (unsigned long)dbg.video_us, (unsigned long)spr_cache_stats.misses);
#ifdef KOF_SLOW_DETAIL
    { static uint64_t interp0;
      uint64_t in = &m68k_interp_insns ? m68k_interp_insns : 0;
      if (TICKS_TO_US(now - frame_t0) >= KOF_SLOW_US)
          debugf("KOF SLOWX frame=%llu us=%lu cpu=%lu nhw=%lu natovl=%lu/%luus natovl_re=%lu pages=%lu/%luus pages_re=%lu run_natovl=%lu/%lu run_pages=%lu/%lu latches=%lu/%luus interp=%lu prev: built=%lu video=%lu copy=%lu build=%lu colour=%lu draw=%lu line_path=%lu misses=%lu decode=%lu audio=%lu wait=%lu\n",
                 (unsigned long long)frames_done + 1, (unsigned long)TICKS_TO_US(now - frame_t0), (unsigned long)TICKS_TO_US(cpu_ticks_frame),
                 (unsigned long)TICKS_TO_US(nhw_poll_ticks), (unsigned long)sl_novl_n, (unsigned long)TICKS_TO_US(sl_novl_t), (unsigned long)sl_novl_re,
                 (unsigned long)sl_n[SL_PAGE], (unsigned long)TICKS_TO_US(sl_t[SL_PAGE]), (unsigned long)sl_page_re,
                 (unsigned long)run_novl_re, (unsigned long)run_novl, (unsigned long)run_page_re, (unsigned long)run_pages, (unsigned long)sl_n[SL_LATCH], (unsigned long)TICKS_TO_US(sl_t[SL_LATCH]),
                 (unsigned long)(in - interp0), (unsigned long)pv_built, (unsigned long)pv_video, (unsigned long)pv_copy, (unsigned long)pv_build,
                 (unsigned long)pv_colour, (unsigned long)pv_draw, (unsigned long)pv_line, (unsigned long)pv_misses, (unsigned long)pv_decode,
                 (unsigned long)pv_audio, (unsigned long)pv_wait);
      if (TICKS_TO_US(now - frame_t0) >= KOF_SLOW_US && sl_n[SL_PAGE] >= 8) {
          char b[400]; int o = 0;
          for (uint32_t i = 0; i < sl_n[SL_PAGE] && i < 64; i++) o += snprintf(b + o, sizeof b - (size_t)o, " %x", sl_pages[i]);
          debugf("KOF SLOWP frame=%llu pages:%s\n", (unsigned long long)frames_done + 1, b);
      }
      interp0 = in; sl_novl_n = sl_novl_t = sl_novl_re = sl_page_re = 0; }
#endif
#ifdef KOF_FRAME_LOG
    fl_z80 = TICKS_TO_US(sl_t[SL_Z80]);
#endif
    memset(sl_n, 0, sizeof sl_n); memset(sl_t, 0, sizeof sl_t);
#ifdef KOF_PROF
    { static bool started, done; static const uint32_t pr[2] = {KOF_PROF};
      if (!started && frames_done + 1 >= pr[0]) { started = true; timer_init(); new_timer(TICKS_FROM_US(100), TF_CONTINUOUS, prof_tick); prof_on = true; }
      if (!done && frames_done + 1 >= pr[1]) { done = true; prof_dump(); } }
#endif
    frame_t0 = now; cpu_ticks_frame = 0;
    frames_done++;
#ifdef KOF_WAITSTAT
    wst_frame(frames_done);
#ifdef KOF_SLOW_DETAIL
    debugf("KOF WSTF frame=%llu wait=%lu sync=%lu next=%lu max=%lu ra=%08lx\n", (unsigned long long)frames_done, (unsigned long)TICKS_TO_US(wsf_t[1]),
           (unsigned long)TICKS_TO_US(wsf_t[2]), (unsigned long)TICKS_TO_US(wsf_t[5]), (unsigned long)TICKS_TO_US(wsf_max), (unsigned long)wsf_ra);
    memset(wsf_t, 0, sizeof wsf_t); wsf_max = 0;
#endif
#endif
#ifdef KOF_NATIVE
    stat_add(S_NHW, TICKS_TO_US(nhw_poll_ticks)); nhw_poll_ticks = 0;
#endif
#ifdef KOF_FRAME_LOG
#define FL_LAST(s) (stat_n[s] ? (unsigned long)stat_v[s][(stat_n[s] - 1) % NSTAT] : 0ul)
    /* make KOF_FRAME_LOG=1 (measurement, kof_main only: the I-cache layout still links): one line a frame, the
     * interval since the last (frame, cpu = its native code, z80 and nhw parts of it) and the video, wait and
     * sound feed of the picture built in this call (the next interval holds them) */
    debugf("KOF FT %llu %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu\n", (unsigned long long)frames_done, FL_LAST(S_FRAME), FL_LAST(S_CPU),
           (unsigned long)fl_z80, FL_LAST(S_NHW), FL_LAST(S_VIDEO), FL_LAST(S_WAIT), FL_LAST(S_AUDIO),
           (unsigned long)TICKS_TO_US(fl_bwait), (unsigned long)TICKS_TO_US(fl_band), (unsigned long)fl_nband);
    if (fl_nband) debugf("KOF BP %llu %lu %lu %lu %lu %lu %lu %lu %lu\n", (unsigned long long)frames_done, (unsigned long)fl_nbb,
           (unsigned long)TICKS_TO_US(fl_bp[1]), (unsigned long)TICKS_TO_US(fl_bp[2]), (unsigned long)TICKS_TO_US(fl_bp[4]),
           (unsigned long)TICKS_TO_US(fl_bp[5]), (unsigned long)TICKS_TO_US(fl_bp[3]), (unsigned long)TICKS_TO_US(fl_bp[0]), (unsigned long)fl_rows);
    if (fl_nband) debugf("KOF BM %llu %lu %lu fix=%lu begin=%lu draw=%lu pre=%lu pieces=%lu bbx=%lu\n", (unsigned long long)frames_done, (unsigned long)fl_miss, (unsigned long)fl_dec,
           (unsigned long)TICKS_TO_US(fl_fx), (unsigned long)TICKS_TO_US(fl_beg), (unsigned long)TICKS_TO_US(fl_drw), (unsigned long)TICKS_TO_US(fl_pre), (unsigned long)TICKS_TO_US(fl_lp), (unsigned long)TICKS_TO_US(fl_bbx));
    fl_miss = fl_dec = fl_fx = fl_beg = fl_drw = fl_pre = fl_lp = fl_bbx = 0;
    fl_bwait = fl_band = fl_nband = fl_nbb = fl_rows = 0; memset(fl_bp, 0, sizeof fl_bp);
#endif
#ifdef KOF_BENCH_WIN
    bench_win_frame((uint32_t)frames_done, (uint32_t)stat_v[S_FRAME][(stat_n[S_FRAME] - 1) % NSTAT]);
#endif
    perf_frame(now);
#ifndef KOF_NATIVE
    step_t0 = TICKS_READ(); step_v0 = video_ticks;   /* the rest of the step: the next frame's */
#else
    if (log_on && frames_done % 60 == 0) stats_line("LIVE", 60);
#ifdef NHW_PAGE_SIM
    if (frames_done % 600 == 0) {   /* the P ROM loads of shadow caches of 128..256 pages (nhw.c page_sim) */
        extern uint32_t nhw_ps_loads[3][7];
        static const char *const nm[3] = {"fifo", "lru", "clock"};
        for (int k = 0; k < 3; k++)
            debugf("KOF PAGESIM frames=%llu %s 128:%lu 144:%lu 160:%lu 176:%lu 192:%lu 224:%lu 256:%lu real=%lu\n", (unsigned long long)frames_done, nm[k],
                   (unsigned long)nhw_ps_loads[k][0], (unsigned long)nhw_ps_loads[k][1], (unsigned long)nhw_ps_loads[k][2], (unsigned long)nhw_ps_loads[k][3],
                   (unsigned long)nhw_ps_loads[k][4], (unsigned long)nhw_ps_loads[k][5], (unsigned long)nhw_ps_loads[k][6], (unsigned long)NEO.page_fetches);
    }
#endif
    if (nhw_unmodelled()) { stop_why = "unmodelled"; stop_at = nhw_unmodelled(); fail(stop_why, stop_at); }
#endif
}

static int cmp_u32(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return (x > y) - (x < y); }
/* median and maximum of the last `last` values (at most NSTAT) */
static unsigned stat_min;   /* the last stat_get's minimum (stats_line: the frame's) */
static void stat_get(int s, int last, unsigned *med, unsigned *max) {
    static uint32_t tmp[NSTAT];
    int n = last < stat_n[s] ? last : stat_n[s]; if (n > NSTAT) n = NSTAT;
    *med = *max = 0;
    if (n <= 0) return;
    for (int i = 0; i < n; i++) tmp[i] = stat_v[s][(stat_n[s] - n + i) % NSTAT];
    qsort(tmp, (size_t)n, sizeof tmp[0], cmp_u32);
    *med = tmp[n / 2]; *max = tmp[n - 1]; stat_min = tmp[0];
}
/* ---- the DEBUG overlay's times and the bench mode (docs/HARDWARE_VALIDATION.md: figures from real hardware) ----
 * Overlay (L+R): every 30 frames, the median/maximum in ms of the last 30 frames' 68000 (or native code) time, nhw's
 * polls (native build), the video's CPU side, RSP+RDP (measured one frame in 8), audio and the whole frame; the
 * pictures after 0/1/2/3 skipped frames, and the emulated speed in % of the Neo Geo's 59.185606 Hz.
 * Bench: L+R held while the first 60 frames run arms it (or KOF_BENCH_AUTO=1, at frame 60, as if released then; KOF_BENCH_AUTO=N > 1: at frame N); from then on, KOF_BENCH_FRAMES
 * frames of the attract with no Neo Geo input (any input cancels it) end in a summary screen that stays: medians
 * and maxima of the same times over all those frames, skips and speed. The medians come from 100 us bins and give
 * the bin's lower end (the median lies in [x, x + 0.1) ms); a median past the last bin shows as >102.3. */
#ifndef KOF_BENCH_FRAMES
#define KOF_BENCH_FRAMES 3600
#endif
#ifndef KOF_BENCH_AUTO
#define KOF_BENCH_AUTO 0
#endif
static bool bench_armed, bench_released; static uint32_t bench_frames;
/* us as ms with one decimal (truncated); BENCH_OVER: a median in the histogram's last bin (>= 102.3 ms) */
#define BENCH_OVER 0xffffffffu
static void ms(char *o, size_t n, unsigned us) {
    if (us == BENCH_OVER) { snprintf(o, n, ">%u.%u", (BENCH_BINS - 1) / 10, (BENCH_BINS - 1) % 10); return; }
    if (us > 9999999) us = 9999999;
    snprintf(o, n, "%u.%u", us / 1000, us % 1000 / 100);
}
static void bench_get(int s, unsigned *med, unsigned *max) {
    *med = *max = 0;
    if (!bench_cnt[s]) return;
    uint32_t half = (bench_cnt[s] + 1) / 2, acc = 0;
    for (int b = 0; b < BENCH_BINS; b++) { acc += bench_hist[s][b]; if (acc >= half) { *med = b == BENCH_BINS - 1 ? BENCH_OVER : (unsigned)b * 100; break; } }
    *max = bench_max[s];
}
/* the lines (n: 6), from get (the last 30 frames' or the bench's), the skip distribution and the speed */
static int perf_lines(char l[6][64], void (*get)(int, unsigned *, unsigned *), const uint32_t *dist, uint32_t steps, uint32_t ticks, const char *title) {
    char a[8][2][12];
    static const int ord[6] = {S_CPU, S_NHW, S_VIDEO, S_RSP, S_AUDIO, S_FRAME};
    for (int i = 0; i < 6; i++) { unsigned med, max; get(ord[i], &med, &max); ms(a[i][0], 12, med); ms(a[i][1], 12, max); }
    uint32_t pm = ticks ? (uint32_t)((uint64_t)steps * 384 * 264 * TICKS_PER_SECOND * 1000 / ((uint64_t)6000000 * ticks)) : 0;
    snprintf(l[0], 64, "%s ms med/max", title);
#ifdef KOF_NATIVE
    snprintf(l[1], 64, "NAT %s/%s NHW %s/%s", a[0][0], a[0][1], a[1][0], a[1][1]);
#else
    snprintf(l[1], 64, "68K %s/%s", a[0][0], a[0][1]);
#endif
    snprintf(l[2], 64, "VID %s/%s RSP+RDP %s/%s", a[2][0], a[2][1], a[3][0], a[3][1]);
    snprintf(l[3], 64, "AUD %s/%s FRAME %s/%s", a[4][0], a[4][1], a[5][0], a[5][1]);
    int o4 = snprintf(l[4], 64, "SKIPS");
    for (int i = 0; i <= KOF_MAX_SKIP; i++) o4 += snprintf(l[4] + o4, 64 - (size_t)o4, "%s%lu", i ? "/" : " ", (unsigned long)dist[i]);
    snprintf(l[5], 64, "SPEED %lu.%lu%% (%lu frames)", (unsigned long)(pm / 10), (unsigned long)(pm % 10), (unsigned long)steps);
    return 6;
}
static void get30(int s, unsigned *med, unsigned *max) { stat_get(s, s == S_RSP ? 4 : 30, med, max); }
static void screen_lines(const char *const *l, int n);
#ifdef KOF_BENCH_WIN
/* make KOF_BENCH_WIN=A:B:C:D... (the bench cartridge for the console, tools/pul_bench_hw.sh; with KOF_REPLAY): the
 * interval of every frame (the KOF FT figure, frames_done's numbering: MAME's frame) in the windows A-B, C-D... and
 * in all frames from 3900 on (100 us bins). After the last window's end: per window the mean, p50, p95, p99 (nearest
 * rank) and worst in ms, the frames over the Neo Geo's 16 896 us, and the worst frames' numbers, as KOF BENCHWIN
 * lines and on the screen, which then stays. Nothing else of the build changes. */
static const uint32_t bw_lim[] = {KOF_BENCH_WIN};
#define BW_N (sizeof bw_lim / sizeof bw_lim[0] / 2)
static uint32_t *bw_t, bw_off[BW_N + 1];
static uint32_t ba_hist[BENCH_BINS], ba_n, ba_over, ba_max, ba_maxf; static uint64_t ba_sum;
static int cmp_u32(const void *a, const void *b);
static void bw_ms(char *o, size_t n, uint32_t us) { if (us > 999999) us = 999999; snprintf(o, n, "%2lu.%lu", (unsigned long)(us / 1000), (unsigned long)(us % 1000 / 100)); }
static void bench_win_frame(uint32_t f, uint32_t us) {
    static bool done;
    if (done) return;
    if (!bw_t) {
        for (unsigned k = 0; k < BW_N; k++) bw_off[k + 1] = bw_off[k] + bw_lim[2 * k + 1] - bw_lim[2 * k] + 1;
        bw_t = malloc(bw_off[BW_N] * sizeof *bw_t); assert(bw_t); memset(bw_t, 0, bw_off[BW_N] * sizeof *bw_t);
    }
    if (f >= 3900) { ba_hist[us / 100 < BENCH_BINS ? us / 100 : BENCH_BINS - 1]++; ba_n++; ba_sum += us; ba_over += us > 16896;
                     if (us > ba_max) { ba_max = us; ba_maxf = f; } }
    for (unsigned k = 0; k < BW_N; k++) if (f >= bw_lim[2 * k] && f <= bw_lim[2 * k + 1]) bw_t[bw_off[k] + f - bw_lim[2 * k]] = us ? us : 1;
    if (f != bw_lim[2 * BW_N - 1]) return;
    done = true;
    static char ln[BW_N + 8][96]; const char *lp[BW_N + 8]; int n = 0;
    snprintf(ln[n++], 96, "BENCH %s frame ms", KOF_GIT_ID);
    snprintf(ln[n++], 96, "from   mean  p50  p95  p99  max over");
    char wf[BW_N][16];
    for (unsigned k = 0; k < BW_N; k++) {
        uint32_t c = 0, *v = bw_t + bw_off[k], m = bw_off[k + 1] - bw_off[k], over = 0, wi = 0; uint64_t sum = 0;
        static uint32_t tmp[4096];
        for (uint32_t i = 0; i < m && c < 4096; i++) if (v[i]) { tmp[c++] = v[i]; sum += v[i]; over += v[i] > 16896; if (v[i] > v[wi]) wi = i; }
        if (!c) { snprintf(ln[n++], 96, "%6lu no frames", (unsigned long)bw_lim[2 * k]); continue; }
        uint32_t wmax = v[wi];
        qsort(tmp, c, sizeof tmp[0], cmp_u32);
        #define BW_P(p) tmp[((p) * c + 99) / 100 - 1]
        char a[5][16]; bw_ms(a[0], 16, (uint32_t)(sum / c)); bw_ms(a[1], 16, BW_P(50)); bw_ms(a[2], 16, BW_P(95)); bw_ms(a[3], 16, BW_P(99)); bw_ms(a[4], 16, wmax);
        #undef BW_P
        snprintf(ln[n++], 96, "%6lu %s %s %s %s %s %3lu", (unsigned long)bw_lim[2 * k], a[0], a[1], a[2], a[3], a[4], (unsigned long)over);
        snprintf(wf[k], 16, "%lu", (unsigned long)(bw_lim[2 * k] + wi));
        debugf("KOF BENCHWIN %lu-%lu frames=%lu mean=%lu p50=%lu p95=%lu p99=%lu max=%lu at=%s over=%lu\n", (unsigned long)bw_lim[2 * k],
               (unsigned long)bw_lim[2 * k + 1], (unsigned long)c, (unsigned long)(sum / c), (unsigned long)tmp[(50 * c + 99) / 100 - 1],
               (unsigned long)tmp[(95 * c + 99) / 100 - 1], (unsigned long)tmp[(99 * c + 99) / 100 - 1], (unsigned long)wmax, wf[k], (unsigned long)over);
    }
    { uint32_t q[3] = {0}, acc = 0; const uint32_t pp[3] = {50, 95, 99};   /* all frames from 3900: 100 us bins (lower end) */
      for (int j = 0; j < 3; j++) { acc = 0; for (int b = 0; b < BENCH_BINS; b++) { acc += ba_hist[b]; if ((uint64_t)acc * 100 >= (uint64_t)pp[j] * ba_n) { q[j] = (uint32_t)b * 100; break; } } }
      char a[5][16]; bw_ms(a[0], 16, ba_n ? (uint32_t)(ba_sum / ba_n) : 0); bw_ms(a[1], 16, q[0]); bw_ms(a[2], 16, q[1]); bw_ms(a[3], 16, q[2]); bw_ms(a[4], 16, ba_max);
      snprintf(ln[n++], 96, "  all %s %s %s %s %s", a[0], a[1], a[2], a[3], a[4]);
      snprintf(ln[n++], 96, "all: %lu frames, %lu over, worst %lu", (unsigned long)ba_n, (unsigned long)ba_over, (unsigned long)ba_maxf);
      debugf("KOF BENCHWIN all from=3900 frames=%lu mean=%lu p50>=%lu p95>=%lu p99>=%lu max=%lu at=%lu over=%lu\n", (unsigned long)ba_n,
             (unsigned long)(ba_n ? ba_sum / ba_n : 0), (unsigned long)q[0], (unsigned long)q[1], (unsigned long)q[2], (unsigned long)ba_max,
             (unsigned long)ba_maxf, (unsigned long)ba_over); }
    { int o = snprintf(ln[n], 96, "worst:"); for (unsigned k = 0; k < BW_N; k++) {
          if (o + (int)strlen(wf[k]) + 1 >= 40) { n++; o = snprintf(ln[n], 96, "      "); }
          o += snprintf(ln[n] + o, 96 - (size_t)o, " %s", wf[k]); }
      n++; }
    for (int i = 0; i < n; i++) { lp[i] = ln[i]; debugf("KOF BENCHSCR %s\n", ln[i]); }
    late_poll(true, NULL);
    if (prev.live) { if (prev.sync) rspq_syncpoint_wait(prev.sp); display_show(prev.disp); prev.live = false; }
    rspq_wait();
    surface_t *d = display_get(); graphics_fill_screen(d, 0); graphics_set_color(0xffffffffu, 0);
    for (int i = 0; i < n; i++) graphics_draw_text(d, 8, 8 + 10 * i, lp[i]);
    display_show(d);
    for (;;) {}
}
#endif
#ifdef GAME_PULSTAR
/* Pulstar's speed panel (DEBUG mode, L+R on pad 1; docs/P1_SIN_MAQUINA.md P6), to read in a photo of the screen:
 * the commit and the phase (the word counter 0x101ADC, 1-9, the one 0x388EE adds 1 to; player 1's), then per figure
 * the mean and worst of the last 30 frames and the worst since the panel went on (*), in ms: CPU (the 68000's native
 * code), VIDEO (the CPU side of the picture), SONIDO (audio_feed), TRABAJO (their sum, P_WORK: no wait for the VI);
 * the frames whose TRABAJO passes the Neo Geo's 16.896 ms, and since it went on the frames behind the Neo Geo's
 * 59.185606 Hz (the Neo Geo frames its time holds less the frames done) and the frame of the worst TRABAJO. The
 * counting starts PAN_SETTLE frames after the panel is first drawn ("MIDIENDO" until then), and from zero each time
 * it is turned on. Built every 30 frames; off, only the flag test in stat_add. */
#define PAN_SETTLE 8
static void pan_ms(char *o, size_t n, uint64_t us) { if (us > 99999) us = 99999; snprintf(o, n, "%2lu.%02lu", (unsigned long)(us / 1000), (unsigned long)(us % 1000 / 10)); }
static void pan_frame(uint32_t now) {
    static uint32_t a_t0, a_f0, settle; static bool was_on;
    static char l[9][64]; const char *lp[9]; int n = 0;
    bool on = kof_debug_on();
    unsigned fase = (unsigned)NEO.ram[0x1adc] << 8 | NEO.ram[0x1add];
    if (!on) { was_on = pan_on = false; return; }
    if (!was_on) {   /* just turned on: "MIDIENDO" drawn at once; nothing counted until PAN_SETTLE frames later */
        was_on = true; pan_on = false; settle = PAN_SETTLE;
        snprintf(l[0], 64, "PULSTAR %s FASE %u", kof_debug_git(), fase); snprintf(l[1], 64, "MIDIENDO...");
        lp[0] = l[0]; lp[1] = l[1]; kof_debug_perf(lp, 2);
        return;
    }
    if (settle && !--settle) {   /* (from zero) */
        memset(pan_w, 0, sizeof pan_w); memset(pan_a, 0, sizeof pan_a); pan_over_w = pan_over_a = 0; pan_worst_f = 0; pan_worst_new = false;
#ifdef KOF_P1_PLAY
        p3_sound_line(NULL, 0, true);
#endif
        pan_vid = pan_aud = 0; a_t0 = now; a_f0 = (uint32_t)frames_done; pan_on = true;
        return;
    }
    if (!pan_on) return;
    if (pan_worst_new) { pan_worst_f = (uint32_t)frames_done; pan_worst_new = false; }
    if (frames_done % 30) return;
    static const int fig[4] = {S_CPU, S_VIDEO, S_AUDIO, P_WORK};
    static const char *const name[4] = {"CPU    ", "VIDEO  ", "SONIDO ", "TRABAJO"};
    snprintf(l[n++], 64, "PULSTAR %s FASE %u", kof_debug_git(), fase);
    snprintf(l[n++], 64, "MS      MEDIA  PEOR PEOR*");
    for (int i = 0; i < 4; i++) {
        const pan_acc_t *w = &pan_w[fig[i]], *a = &pan_a[fig[i]];
        char m[8], x[8], y[8];
        pan_ms(m, sizeof m, w->n ? w->sum / w->n : 0); pan_ms(x, sizeof x, w->max); pan_ms(y, sizeof y, a->max);
        snprintf(l[n++], 64, "%s %s %s %s", name[i], m, x, y);
    }
    uint32_t done = (uint32_t)frames_done - a_f0;
    uint32_t expect = (uint32_t)((uint64_t)(now - a_t0) * 6000000u / ((uint64_t)384 * 264 * TICKS_PER_SECOND));
    snprintf(l[n++], 64, ">16.9MS %lu/%lu  *%lu/%lu", (unsigned long)pan_over_w, (unsigned long)pan_w[P_WORK].n, (unsigned long)pan_over_a, (unsigned long)pan_a[P_WORK].n);
    snprintf(l[n++], 64, "PERDIDOS* %lu  PEOR* F%lu", (unsigned long)(expect > done ? expect - done : 0), (unsigned long)pan_worst_f);
#ifdef KOF_P1_PLAY
    p3_sound_line(l[n++], 64, false);   /* (src/audio/p3_sound.c) */
#endif
    for (int i = 0; i < n; i++) lp[i] = l[i];
    kof_debug_perf(lp, n);
    memset(pan_w, 0, sizeof pan_w); pan_over_w = 0;
}
#endif
static void perf_frame(uint32_t now) {
    /* the bench: armed by L+R held in the first 60 frames, then counted while nothing is pressed */
    joypad_buttons_t jb = joypad_get_buttons(JOYPAD_PORT_1);
#if KOF_BENCH_AUTO
    if (frames_done == (KOF_BENCH_AUTO > 1 ? KOF_BENCH_AUTO : 60)) { bench_armed = true; debugf("KOF BENCH armed at frame %llu (KOF_BENCH_AUTO)\n", (unsigned long long)frames_done); }
#endif
    if (!bench_armed && frames_done <= 60 && jb.l && jb.r) { bench_armed = true; debugf("KOF BENCH armed at frame %llu\n", (unsigned long long)frames_done); }
    if (bench_armed && !bench_released && !(jb.l || jb.r)) {
        bench_released = true; bench_on = true; bench_frames = 0; debugf("KOF BENCH started at frame %llu\n", (unsigned long long)frames_done); bn_steps = 0; memset(bn_dist, 0, sizeof bn_dist); bn_t0 = now;
    }
    if (bench_on) {
        bool input = pads.joy[0] | pads.joy[1] | pads.start | pads.coin | jb.l | jb.r | jb.c_up;
        if (input) { bench_on = bench_armed = false; debugf("KOF BENCH cancelled by input at frame %llu\n", (unsigned long long)frames_done); }
        else if (++bench_frames >= KOF_BENCH_FRAMES) {
            static char l[6][64]; const char *lp[8];
            int n = perf_lines(l, bench_get, bn_dist, bn_steps, now - bn_t0, "BENCH");
            for (int i = 0; i < n; i++) { lp[i] = l[i]; debugf("KOF BENCHSUM %s\n", l[i]); }
            lp[n++] = "(attract, no input)"; lp[n++] = "med: 0.1 ms steps";
            screen_lines(lp, n);
            for (;;) {}
        }
    }
#ifdef GAME_PULSTAR
    pan_frame(now);
    if (frames_done % 30 == 0) { ov_steps = 0; memset(ov_dist, 0, sizeof ov_dist); ov_t0 = now; }
    return;
#endif
    if (frames_done % 30 || !kof_debug_on()) { if (frames_done % 30 == 0) { ov_steps = 0; memset(ov_dist, 0, sizeof ov_dist); ov_t0 = now; } return; }
    static char l[6][64]; const char *lp[6];
    int n = perf_lines(l, get30, ov_dist, ov_steps, now - ov_t0, "LAST 30");
    for (int i = 0; i < n; i++) lp[i] = l[i];
    kof_debug_perf(lp, n);
    ov_steps = 0; memset(ov_dist, 0, sizeof ov_dist); ov_t0 = now;
}
static const char *const stat_name[S_N] = {"cpu68k", "video_cpu", "wait", "rsp_rdp", "audio", "frame", "nhw"};
/* us per frame over the last `last` frames, median/max (rsp_rdp: measured on one frame in 8) */
static void stats_line(const char *tag, int last) {
    char b[256]; int o = 0;
    for (int s = 0; s < S_N; s++) {
        unsigned med, max;
        stat_get(s, s == S_RSP ? (last + 7) / 8 : last, &med, &max);
        o += snprintf(b + o, sizeof b - (size_t)o, " %s=%u/%u", stat_name[s], med, max);
        if (s == S_FRAME) o += snprintf(b + o, sizeof b - (size_t)o, " frame_min=%u", stat_min);
    }
    static uint32_t ovl0, page0;
    /* lane A's 68000 interpreter (tools/recomp/m68k_interp.h): instructions and entries since power-on */
    extern uint64_t m68k_interp_runs __attribute__((weak));
    /* steps: emulated frames / most per picture; multi: skipped pictures; skips: pictures after 0/1/2/3 skipped
     * frames; speed: emulated frames per second, and per mille of the Neo Geo's 59.185606 */
    char dist[48]; int od = 0; uint32_t most = 0;
    for (int i = 0; i <= KOF_MAX_SKIP; i++) {
        od += snprintf(dist + od, sizeof dist - (size_t)od, "%s%lu", i ? "/" : "", (unsigned long)win_dist[i]);
        if (win_dist[i]) most = (uint32_t)i + 1;
    }
    uint32_t tnow = TICKS_READ(), el = tnow - win_t0;
    uint32_t fps100 = el ? (uint32_t)((uint64_t)win_steps * TICKS_PER_SECOND * 100 / el) : 0;
    uint32_t pm = el ? (uint32_t)((uint64_t)win_steps * 384 * 264 * TICKS_PER_SECOND * 1000 / ((uint64_t)6000000 * el)) : 0;
    debugf("KOF %s frames=%llu last=%d%s steps=%lu/%lu multi=%lu skips=%s speed=%lu.%02lu/%lu ovl_loads=%lu page_loads=%lu interp_insns=%llu interp_runs=%llu\n", tag, (unsigned long long)frames_done, last, b,
           (unsigned long)win_steps, (unsigned long)most, (unsigned long)win_multi, dist, (unsigned long)(fps100 / 100), (unsigned long)(fps100 % 100), (unsigned long)pm,
           (unsigned long)(ovl_loads - ovl0), (unsigned long)(page_loads - page0),
           (unsigned long long)(&m68k_interp_insns ? m68k_interp_insns : 0), (unsigned long long)(&m68k_interp_runs ? m68k_interp_runs : 0));
    ovl0 = ovl_loads; page0 = page_loads; win_steps = win_multi = 0; memset(win_dist, 0, sizeof win_dist); win_t0 = tnow;
#ifndef KOF_SOUND_EXACT
    if (snd_frames) {
        /* per frame handed over, and per 1/59.185 s of audio out (the AI takes real time; ares runs slower) */
        uint64_t per_audio_frame = af_samples ? (uint64_t)TICKS_TO_US(af_ticks) * AUDIO_RATE_PROD * 10000 / (af_samples * 591856ull) : 0;
        /* of which waiting for the RSP mixer (libdragon mixer.c: highpri begin .. highpri_sync) */
        uint64_t rsp_per_audio_frame = af_samples ? (uint64_t)TICKS_TO_US(af_rsp) * AUDIO_RATE_PROD * 10000 / (af_samples * 591856ull) : 0;
        af_rsp = 0;
        /* the music's Opus frames (kof_audio.c, decoded ahead): queueing them (CPU) and finishing them (the wait for
         * the RSP and the de-emphasis), the frames the mixer had to wait for, and the songs started (music_starts: a
         * song's first frame, decoded at its first read, no gap), the frames a new song's reads waited for before its
         * ring first caught up (music_start_waits, not in music_underruns), and the feeds that found the AI idle
         * (ai_dry: a gap in the sound) */
        debugf("KOF SOUND frames=%llu us_per_frame: audio=%lu adpcma_decode=%lu music_decode=%lu music_finish=%lu music_underruns=%lu music_starts=%lu music_start_waits=%lu ai_dry=%lu us_per_audio_frame=%lu rsp_wait=%lu samples=%lu peak=%d\n", (unsigned long long)frames_done,
               (unsigned long)(TICKS_TO_US(af_ticks) / snd_frames), (unsigned long)(TICKS_TO_US(kof_audio_decode_ticks) / snd_frames),
               (unsigned long)(TICKS_TO_US(af_mdec) / snd_frames), (unsigned long)(TICKS_TO_US(af_mfin) / snd_frames), (unsigned long)af_munder, (unsigned long)af_mstart,
               (unsigned long)af_mswait, (unsigned long)af_aidry,
               (unsigned long)per_audio_frame, (unsigned long)rsp_per_audio_frame, (unsigned long)af_samples, af_peak);
        af_ticks = 0; kof_audio_decode_ticks = 0; snd_frames = 0; af_samples = 0; af_peak = 0; af_mdec = af_mfin = af_munder = af_mstart = af_mswait = af_aidry = 0;
    }
#else
    static uint64_t f0;
    if (frames_done > f0) {
        static uint32_t vm0, vr0; uint32_t nf = (uint32_t)(frames_done - f0);
        debugf("KOF SOUND frames=%llu us_per_frame: z80+ym=%lu ym=%lu fm_wait=%lu fm_batches=%lu fm_submit=%lu vrom=%lu per_frame: samples=%lu vrom_misses=%lu vrom_reads=%lu z80_runs=%lu z80_cycles=%lu ym_pieces=%lu\n", (unsigned long long)frames_done,
               (unsigned long)(TICKS_TO_US(z80_ticks) / nf), (unsigned long)(TICKS_TO_US(ym_ticks) / nf),
               (unsigned long)(TICKS_TO_US(fm_wait_ticks) / nf), (unsigned long)(fm_batches / nf), (unsigned long)(TICKS_TO_US(fm_sub_ticks) / nf),
               (unsigned long)(TICKS_TO_US(vc_ticks) / nf), (unsigned long)(ym_calls / nf), (unsigned long)((vc_misses - vm0) / nf), (unsigned long)((vc_reads - vr0) / nf), (unsigned long)(z_calls / nf), (unsigned long)((hwz80_cycle() - z_cyc0) / nf), (unsigned long)(ym_pieces / nf));
        {   /* ym2610.c built with -DYM2610_PROFILE: its parts (FM events, ADPCM-A, ADPCM-B, SSG) */
            extern uint32_t ym2610_prof[] __attribute__((weak));
            uint32_t *volatile yp = ym2610_prof;
            if (yp) {
                debugf("KOF SOUND ym_parts us_per_frame: fm=%lu adpcma=%lu adpcmb=%lu ssg=%lu\n", (unsigned long)(TICKS_TO_US(ym2610_prof[0]) / nf),
                       (unsigned long)(TICKS_TO_US(ym2610_prof[2]) / nf), (unsigned long)(TICKS_TO_US(ym2610_prof[3]) / nf), (unsigned long)(TICKS_TO_US(ym2610_prof[4]) / nf));
                memset(ym2610_prof, 0, sizeof ym2610_prof[0] * 5);
            }
        }
        {   /* Z80 cycles run for real = all - those the idle loop skip stood for */
            static uint64_t ic0; static uint32_t il0; uint64_t ic = snd_idle_cycles(); uint32_t il = snd_idle_skipped();
            debugf("KOF SOUND z80 per_frame: idle_cycles=%lu idle_laps=%lu untranslated=%lu\n", (unsigned long)((ic - ic0) / nf),
                   (unsigned long)((il - il0) / nf), (unsigned long)snd_untranslated());
            ic0 = ic; il0 = il;
        }
        debugf("KOF SOUND feed us_per_frame: fm_poll=%lu convert=%lu ai=%lu\n", (unsigned long)(TICKS_TO_US(af_ticks[0]) / nf),
               (unsigned long)(TICKS_TO_US(af_ticks[1]) / nf), (unsigned long)(TICKS_TO_US(af_ticks[2]) / nf));
        af_ticks[0] = af_ticks[1] = af_ticks[2] = 0;
        debugf("KOF SOUND ring peak=%lu of %u, dropped=%lu, ai_buf peak=%lu of %u, m1 far lines read=%lu\n", (unsigned long)snd_ring_peak(),
               SND_SAMPLE_RING, (unsigned long)snd_samples_dropped(), (unsigned long)ai_peak, AI_BUF, (unsigned long)mf_misses);
#ifdef KOF_SND_RSP_MEASURE
        if (rspm_samples)   /* per frame: per sample times the samples of a frame (55555 / 59.185) */
            debugf("KOF SOUND rsp us_per_frame: fm=%lu mix=%lu (%lu samples measured)\n", (unsigned long)((uint64_t)TICKS_TO_US(rspm_fm) * 9387 / 10 / rspm_samples),
                   (unsigned long)((uint64_t)TICKS_TO_US(rspm_mix) * 9387 / 10 / rspm_samples), (unsigned long)rspm_samples);
        if (rspm_switches)   /* the overlay switch to rsp_mix (its Init after the FM), per batch */
            debugf("KOF SOUND rsp mix overlay load us_per_batch: %lu (%lu measured)\n", (unsigned long)(TICKS_TO_US(rspm_switch) / rspm_switches), (unsigned long)rspm_switches);
#endif
#ifdef KOF_FM_CHECK
        debugf("KOF SOUND check (so far): fm equal=%lu differ=%lu, mix equal=%lu differ=%lu, ai in=%llu out=%llu differ=%lu\n", (unsigned long)fm_check_ok,
               (unsigned long)fm_check_bad, (unsigned long)mix_ok, (unsigned long)mix_bad, (unsigned long long)ai_sh_in, (unsigned long long)ai_sh_out, (unsigned long)ai_sh_bad);
#endif
        vm0 = vc_misses; vr0 = vc_reads; vc_ticks = ym_calls = ym_pieces = fm_sub_ticks = z_calls = 0; z_cyc0 = hwz80_cycle();
        z80_ticks = ym_ticks = fm_wait_ticks = fm_batches = 0; f0 = frames_done;
    }
#endif
    if (v_frames) {
        o = 0;
        for (int i = 0; i < V_N; i++) o += snprintf(b + o, sizeof b - (size_t)o, " %s=%lu", vpart_name[i], (unsigned long)(TICKS_TO_US(vpart[i]) / v_frames));
        debugf("KOF VIDEO frames=%llu us_per_frame:%s rects_wait_us=%lu tl_wait_us=%lu misses=%lu hits=%lu recs=%lu recs_max=%lu pinned_max=%lu writes=%lu prefetched=%lu/%luus\n",
               (unsigned long long)frames_done, b, (unsigned long)(rdp_lspc_rects_wait_us() / v_frames), (unsigned long)(TICKS_TO_US(tl_wait_ticks) / v_frames), (unsigned long)(v_misses / v_frames),
               (unsigned long)(v_hits / v_frames), (unsigned long)(v_recs / v_frames), (unsigned long)v_recs_max, (unsigned long)v_pinned_max, (unsigned long)(v_writes / v_frames),
               (unsigned long)spr_cache_prefetch_stats.blocks, (unsigned long)TICKS_TO_US(spr_cache_prefetch_stats.ticks));
        spr_cache_prefetch_stats = (spr_cache_prefetch_stats_t){0};
#ifdef KOF_NATIVE
        debugf("KOF VIDEO still pictures not built: %lu\n", (unsigned long)v_still); v_still = 0;
#ifdef KOF_COLOUR_STAT
        debugf("KOF VIDEO colour_cpu fails=%lu by_bands=%lu by_ids=%lu bands_max=%d ids_max=%d\n", (unsigned long)colour_stat.fails,
               (unsigned long)colour_stat.by_bands, (unsigned long)colour_stat.by_ids, colour_stat.bands_max, colour_stat.ids_max);
#endif
#endif
        { extern uint32_t lspc_fix_stat[3];
          debugf("KOF VIDEO fix pictures: no_map_writes=%lu map_writes=%lu rows_from_cache=%lu\n", (unsigned long)lspc_fix_stat[0], (unsigned long)lspc_fix_stat[1], (unsigned long)lspc_fix_stat[2]);
          memset(lspc_fix_stat, 0, sizeof lspc_fix_stat); }
        debugf("KOF VIDEO lspc_us prep=%lu scb3=%lu items=%lu sprites=%lu fix=%lu other=%lu item_bound_max=%lu/%lu runs_max=%lu line_path=%lu\n",
               (unsigned long)(TICKS_TO_US(v_lprof[1]) / v_frames), (unsigned long)(TICKS_TO_US(v_lprof[2]) / v_frames),
               (unsigned long)(TICKS_TO_US(v_lprof[4]) / v_frames), (unsigned long)(TICKS_TO_US(v_lprof[5]) / v_frames),
               (unsigned long)(TICKS_TO_US(v_lprof[3]) / v_frames), (unsigned long)(TICKS_TO_US(v_lprof[0]) / v_frames),
               (unsigned long)v_lstat_max[0], (unsigned long)v_lstat_max[1], (unsigned long)v_lstat_max[2], (unsigned long)v_line_path);
        for (int i = 0; i < 3; i++) if (v_lstat_max[i] > run_lstat_max[i]) run_lstat_max[i] = v_lstat_max[i];
        run_line_path += v_line_path;
        memset(v_lprof, 0, sizeof v_lprof); memset(v_lstat_max, 0, sizeof v_lstat_max); v_line_path = 0;
        if (warm_n) debugf("KOF VIDEO build_same_frame cold_us=%lu warm_us=%lu frames=%lu\n", (unsigned long)(TICKS_TO_US(warm_cold) / warm_n),
                           (unsigned long)(TICKS_TO_US(warm_warm) / warm_n), (unsigned long)warm_n);
        warm_cold = warm_warm = warm_n = 0;
        tl_wait_ticks = 0;
        memset(vpart, 0, sizeof vpart); v_frames = v_misses = v_hits = v_recs = v_recs_max = v_writes = v_pinned_max = 0;
    }
}

static void screen_text(const char *a, const char *b) {
    /* the frame still held by the pipeline (shown only when the next one starts) goes out first: with both
     * display buffers taken, display_get timed out into libdragon's RSP crash screen, whose display_init found no
     * heap left (the "__safe_buffer" assertion at the end of a run) */
    late_poll(true, NULL);
    if (prev.live) { if (prev.sync) rspq_syncpoint_wait(prev.sp); display_show(prev.disp); prev.live = false; }
    rspq_wait();
    surface_t *d = display_get();
    graphics_fill_screen(d, 0);
    graphics_draw_text(d, 16, 100, a);
    if (b) graphics_draw_text(d, 16, 116, b);
    display_show(d);
}

static void screen_lines(const char *const *l, int n) {
    late_poll(true, NULL);
    if (prev.live) { if (prev.sync) rspq_syncpoint_wait(prev.sp); display_show(prev.disp); prev.live = false; }
    rspq_wait();
    surface_t *d = display_get();
    graphics_fill_screen(d, 0);
    graphics_set_color(0xffffffffu, 0);
    for (int i = 0; i < n; i++) graphics_draw_text(d, 16, 60 + 14 * i, l[i]);
    display_show(d);
}

#if defined KOF_NATIVE && defined KOF_CHECK
/* kof98-native-check: at every interrupt (nat_irq_hook, after the native runtime took IRQ1: the stack as at MAME's
 * handler entry), the cycle count since the last reset and the work RAM against irq.bin; the end of the run (the
 * capture's last interrupt, KOF_END_FRAME, or an access nhw cannot answer as MAME) with the summary */
static int nirq_cap, nc_irqs, nc_cyc_bad, nc_ram_bad;
/* with vid.bin (a capture with tools/mame/capture_chain_vidirq.lua): at every interrupt also the LSPC video RAM, the
 * palette bank the 68000 sees and the system latch against MAME's when it took the interrupt */
static seq_t vid_q; static int nvid_cap, nc_vid, nc_vram_bad, nc_pal_bad, nc_latch_bad, nc_vid_first_bad = -1;
static void ncheck_end(const char *why, uint32_t at) {
    late_poll(true, NULL);
    if (prev.live && prev.sync) { rspq_syncpoint_wait(prev.sp); prev.sync = false; }
    if (prev.live) check_picture(&prev);   /* the last frame handed over */
    /* what the capture holds up to its last interrupt and the run did not reach (0 when it ends there) */
    uint32_t io_unread = io_left, lat_unread = 0;
    if (!io_done) while (seq_next(&io_q, 8)) io_unread++;   /* (runs, past the current one) */
    while (seq_next(&lat_q, 8)) lat_unread++;
    debugf("KOF LIVE end: %s %08lx at frame %llu (irq %d)\n", why, (unsigned long)at, (unsigned long long)NEO.frame_no, nat_irq_n);
    debugf("KOF LIVE checks irqs=%d cycles_bad=%d ram_checks=%d ram_bad=%d pictures=%d equal=%d latches=%lu lost=%lu unhandled=%lu cpu_colour=%lu retried=%lu ovl_loads=%lu page_loads=%lu\n",
           nc_irqs, nc_cyc_bad, nc_irqs, nc_ram_bad, frames_checked, frames_equal, (unsigned long)nlatch,
           (unsigned long)frames_lost, (unsigned long)frames_unhandled, (unsigned long)frames_cpu_colour, (unsigned long)frames_retried, (unsigned long)ovl_loads, (unsigned long)page_loads);
    debugf("KOF LIVE cache blocks_max=%d at frame %llu recs_max=%d at frame %llu\n", c_blocks_max, (unsigned long long)c_blocks_frame,
           c_recs_max, (unsigned long long)c_recs_frame);
    debugf("KOF LIVE native io_reads=%lu io_bad=%lu reply_bad=%lu calendar_bad=%lu port_bad=%lu addr_bad=%lu io_unread_runs=%lu io_past=%lu latch_ok=%lu latch_bad=%lu latch_unread=%lu latch_past=%lu inputs=%d/%d unmodelled=%08lx capture_irqs=%d\n",
           (unsigned long)(io_ok + io_bad), (unsigned long)io_bad, (unsigned long)io_reply_bad, (unsigned long)io_cal_bad, (unsigned long)io_port_bad,
           (unsigned long)io_addr_bad, (unsigned long)io_unread, (unsigned long)io_past, (unsigned long)lat_ok, (unsigned long)lat_bad, (unsigned long)lat_unread,
           (unsigned long)lat_past, pinev, ninev - 1, (unsigned long)nhw_unmodelled(), nirq_cap);
    debugf("KOF LIVE video video_checks=%d vram_bad=%d palette_bad=%d latch_bad=%d first_bad_irq=%d capture_states=%d snap_bad=%d still_checks=%lu still_bad=%lu\n",
           nc_vid, nc_vram_bad, nc_pal_bad, nc_latch_bad, nc_vid_first_bad, nvid_cap, snap_bad, (unsigned long)still_checks, (unsigned long)still_bad);
    { extern uint32_t lspc_wsplit_checked; debugf("KOF LIVE lspc wsplit_checked=%lu\n", (unsigned long)lspc_wsplit_checked); }
    stats_line("LAST", NSTAT);
    debugf("KOF LIVE done\n");
    static char l1[48], l2[48];
    snprintf(l1, sizeof l1, "STOP: %s %06lx", why, (unsigned long)at);
    snprintf(l2, sizeof l2, "frame %llu  pictures %d/%d", (unsigned long long)NEO.frame_no, frames_equal, frames_checked);
    screen_text(l1, l2);
    for (;;) {}
}
static void ncheck_irq(int n) {
    if (n < nirq_cap) {
        const uint8_t *e = seq_next(&irq_q, 12);
        uint64_t want = (uint64_t)be32(e) << 32 | be32(e + 4), got = nhw_cyc - NEO.origin;
        if (got != want && nc_cyc_bad++ < 10) debugf("KOF IRQ %d cycles %llu, MAME %llu\n", n, (unsigned long long)got, (unsigned long long)want);
        if (crc32(NEO.ram, sizeof NEO.ram) != be32(e + 8) && nc_ram_bad++ < 10) debugf("KOF IRQ %d RAM differs from MAME\n", n);
        nc_irqs++;
    }
    if (n < nvid_cap) {
        const uint8_t *v = seq_next(&vid_q, 12);
        /* (N64: the words are big-endian in memory, as in vid.bin's CRCs.) Without the words MAME's LSPC writes itself
         * at the start of every line, the sprite lists 0x8600-0x8660 and 0x8680-0x86e0 (neogeo_spr.cpp parse_sprites:
         * 96 entries and an extra 0), which nhw does not keep (a 68000 read there stops the run as unmodelled):
         * zero in both CRCs (tools/build_native_check_romfs.py) */
        static uint16_t vcopy[0x8800];
        memcpy(vcopy, NEO.vram, sizeof vcopy);
        memset(vcopy + 0x8600, 0, 97 * 2); memset(vcopy + 0x8680, 0, 97 * 2);
        uint32_t cv = crc32((const uint8_t *)vcopy, sizeof vcopy);
        uint32_t cp = crc32((const uint8_t *)(NEO.pal + ((NEO.latch & 0x80) ? 0x1000 : 0)), 0x1000 * 2);
        int bv = cv != be32(v), bp = cp != be32(v + 4), bl = NEO.latch != v[8];
        nc_vram_bad += bv; nc_pal_bad += bp; nc_latch_bad += bl;
        if ((bv || bp || bl) && nc_vid_first_bad < 0) {
            nc_vid_first_bad = n;
            /* the whole state at the first difference, for tools/vid_diff.py against vidirq.bin: VRAM and the visible
             * palette bank as hex words, 64 a line */
            const uint16_t *pv = NEO.pal + ((NEO.latch & 0x80) ? 0x1000 : 0);
            for (int i = 0; i < 0x8800 + 0x1000; i += 64) {
                char line[64 * 4 + 1];
                for (int k = 0; k < 64; k++) snprintf(line + 4 * k, 5, "%04x", i < 0x8800 ? NEO.vram[i + k] : pv[i - 0x8800 + k]);
                debugf("KOF VIDDUMP %d %s %04x %s\n", n, i < 0x8800 ? "vram" : "pal", i < 0x8800 ? i : i - 0x8800, line);
            }
        }
        if ((bv || bp || bl) && nc_vram_bad + nc_pal_bad + nc_latch_bad <= 10)
            debugf("KOF IRQ %d video differs from MAME:%s%s latch %02x, MAME %02x\n", n, bv ? " vram" : "", bp ? " palette" : "", NEO.latch, v[8]);
        nc_vid++;
    }
    if (nhw_unmodelled()) ncheck_end("unmodelled", nhw_unmodelled());
    if (n + 1 >= nirq_cap) ncheck_end("end of the capture's interrupts", (uint32_t)n);
    if (frames_done >= KOF_END_FRAME) ncheck_end("end of the test (KOF_END_FRAME)", (uint32_t)frames_done);
}
#endif

/* heap used per start-up step (KOF MEM lines; docs/MEMORY.md, video section) */
static int mem_last;
static void mem_step(const char *what) {
    heap_stats_t h; sys_get_heap_stats(&h);
    debugf("KOF MEM %s %d (used %d)\n", what, h.used - mem_last, h.used);
    mem_last = h.used;
}
int main(void) {
#ifdef KOF_P1
    kof_crash_init();   /* (src/kof_crash.c: every stop with its text on the screen) */
    kof_reset_init();   /* (src/kof_reset.c: the RESET button) */
#endif
    stacktest_paint();
#ifdef KOF_BOOTSTAGE
    bootstage_init();   /* (src/diag/bootstage.c: the stage on the screen from the first field) */
#endif
    BOOTSTAGE(0x01);
    log_on = debug_init_emulog();
    log_on |= debug_init_isviewer();
    BOOTSTAGE(0x02);
#if defined KOF_CRASH_TEST && KOF_CRASH_TEST == 11   /* (src/native/p1_n64.c crash_test: before the first display) */
    fail("test before the display", 11);
#endif
    if (dfs_init(DFS_DEFAULT_LOCATION) != DFS_ESUCCESS) fail("DragonFS", 0);
    asset_init_compression(2);
    BOOTSTAGE(0x03);
    for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1; crc_tab[i] = c; }
    heap_stats_t hs0; sys_get_heap_stats(&hs0); mem_last = hs0.used;
    display_init(RESOLUTION_320x240, DEPTH_32_BPP, 2, GAMMA_NONE, FILTERS_DISABLED);
    mem_step("display");
    neo_vi_init();
    BOOTSTAGE(0x04);
    mem_step("neo_vi");
    rdpq_init();
    BOOTSTAGE(0x05);
    mem_step("rdpq");
    joypad_init(); kof_debug_init();
    BOOTSTAGE(0x06);
#ifdef KOF_DEBUG_ON   /* make kof98.z64 KOF_DEBUG_ON=1 (after removing build/kof98/kof_main.o): the overlay and the boxes on from the start, for ares */
    kof_debug_pad_bits(true, true, false);    /* L+R: the overlay */
    kof_debug_pad_bits(false, false, false);
    kof_debug_pad_bits(true, false, true);    /* L+C-up: the collision boxes */
#endif
    /* the 3D NEOGEO logo with the eyecatch jingle (src/neogeo_logo.c, docs/LOGO_NEOGEO.md) before the emulated
     * machine powers on: nothing of the emulation runs or changes before it ends */
    kof_neogeo_logo();
    kof_rsp_watch_init();   /* (the logo started it, unless it was skipped) */
    mem_step("joypad");
#if defined KOF_P1_PLAY || defined KOF_P1_SND
    /* P2's playable cartridge: the sound by commands (src/audio/p3_sound.c: audio_init at the pack's rate and its
     * mixer, after the logo's own, closed by kof_neogeo_logo); no Z80, no YM2610 */
    if (!p3_sound_init()) debugf("KOF SOUND no rom:/p3/index.bin: silent\n");
#elif defined KOF_SOUND_EXACT
    audio_init(AUDIO_RATE, 4);
#else
    audio_init(AUDIO_RATE_PROD, 4);
    mixer_init(KOF_AUDIO_MIXER_CHANNELS);
    BOOTSTAGE(0x07);
    if (!kof_audio_init()) debugf("KOF SOUND no rom:/audio/index.bin: silent\n");
#endif
    mem_step("audio_init");

    /* video */
    zoomy = load("zoomy.bin", NULL);   /* lspc reads zoomy[zoom_y << 8 | line], both <= 0xff: the first 64 KB, all the file holds */
    lspc_init(zoomy);
    BOOTSTAGE(0x08);
#ifdef KOF_CHECK
    { extern bool lspc_check_wsplit; lspc_check_wsplit = true; }
#endif
    mem_step("zoomy+lspc");
    if (!blk_open(&fix_blk, "fix.blk") || fix_blk.bs != FIX_BANK_BYTES) fail("fix.blk", 0);
    fix = memalign(16, blk_inplace_bytes(&fix_blk));
    if (!fix) fail("memory", FIX_BANK_BYTES);
    mem_step("fix");
    { const uint8_t *l = load("palette_lut.bin", NULL); memcpy(lut, l, sizeof lut); free((void *)l); }
    mem_step("lut");
    for (int s = 0; s < 2; s++) {
#ifdef GAME_TURFMAST
        if (s) { fix = memalign(16, blk_inplace_bytes(&fix_blk)); if (!fix) fail("memory", FIX_BANK_BYTES); }
#endif
        fix_read(s);
#ifdef GAME_TURFMAST
        fix_res[s] = fix;
#endif
        for (int c = 0; c < 4096; c++) {
            int z = 1; for (int i = 0; i < 32; i++) if (fix[c * 32 + i]) { z = 0; break; }
            if (z) blank[s][c >> 3] |= (uint8_t)(1 << (c & 7));
        }
    }
    rdp_lspc_init(zoomy);
    BOOTSTAGE(0x09);
    mem_step("rdp_lspc");
    colour_table_sets = 2;   /* (video_frame fills this picture's tables before it waits for the last one's colour pass: one set gave that
                              * pass this picture's colours, seen when the RDP was late and the colours changed) */
    colour_init((const uint8_t (*)[32])lut);
    BOOTSTAGE(0x0A);
    mem_step("colour");
    for (int i = 0; i < 2; i++) {
        pen_surfaces[i] = surface_make(memalign(64, LSPC_SCREEN_W * LSPC_SCREEN_H * 2), FMT_RGBA16, LSPC_SCREEN_W, LSPC_SCREEN_H, LSPC_SCREEN_W * 2);
        data_cache_hit_writeback_invalidate(pen_surfaces[i].buffer, LSPC_SCREEN_W * LSPC_SCREEN_H * 2);
    }
    mem_step("pens");

    /* 68000 */
    if (!blk_open(&prom_blk, "p.blk") || prom_blk.bs != 4096 || prom_blk.size != GAME_PROM_SIZE) fail("p.blk", 0);
#ifndef KOF_NATIVE
    uint8_t *pages = memalign(16, PAGE_SLOTS * 4096 + 16);   /* (+16: rom_fetch's decoder) */
    if (!pages) fail("memory", PAGE_SLOTS * 4096);
    const uint8_t *prom = pages;                    /* (rom[] is never read below rom_resident = 0) */
    mem_step("pages");
#else
    uint8_t *pages = NULL;   /* sized with the sprite cache, below */
    const uint8_t *prom = NULL;   /* (the native build never reaches neo_hw_init) */
#endif
    const uint8_t *bios = load("bios.bin", NULL);
    mem_step("bios");
#ifdef KOF_SAVE
    /* the soft DIP screen at every power-on, after the NEOGEO logo and before the 68000 and the heap's big users
     * (user's request, as Metal Slug X64's options menu before the game; START leaves it) */
#if defined KOF_P1 && defined GAME_PULSTAR
    kof_port_n = 1;   /* the energy bar's row (only where p1hw.c's code runs) */
#endif
    kof_options_screen(rom_fetch, bios);
#if defined KOF_P1 && defined GAME_PULSTAR
    { extern uint8_t p1_energy_on; p1_energy_on = kof_port_opt[KOF_PORT_ENERGY];   /* (src/native/p1hw.c) */
      if (p1_energy_on) energy_bar_init();
      debugf("KOF ENERGY bar %s\n", p1_energy_on ? "on" : "off"); }
#endif
#elif defined KOF_P1 && defined GAME_PULSTAR && defined KOF_ENERGY_ON
    { extern uint8_t p1_energy_on; p1_energy_on = KOF_ENERGY_ON; energy_bar_init();   /* (the measurement cartridge) */
      debugf("KOF ENERGY bar %s (KOF_ENERGY_ON)\n", p1_energy_on ? "on" : "off"); }
#endif
#ifndef KOF_NATIVE
    ovl_head = load_part("ovl.bin", NULL, 16 + 12 * 1024);
    ovl_cart = dfs_rom_addr("ovl.bin");
    ovl_count = (int)be32(ovl_head + 4);
    if (memcmp(ovl_head, "KOVZ", 4) || !ovl_cart || be32(ovl_head + 8) != RECOMP_OVL_WINDOWS || be32(ovl_head + 12) != RECOMP_OVL_WINDOW_BYTES)
        fail("ovl.bin", 0);
    mem_step("ovl_head");
#endif
#ifdef KOF_SOUND_EXACT
    /* sound */
    { int m1n = 0; z_m1 = load("m1.bin", &m1n); hwz80_m1_mask = (uint32_t)m1n - 1; }   /* (its size: a power of two) */
    int m1fh = dfs_open("m1far.bin");
    if (m1fh >= 0) {   /* the whole m1 raw: m1.bin is its first 32 KB */
        uint32_t n = (uint32_t)dfs_size(m1fh); dfs_close(m1fh);
        m1_cart = dfs_rom_addr("m1far.bin");
        if (!m1_cart || (n & (n - 1)) || n < 0x8000) fail("m1far.bin", n);
        hwz80_m1_mask = n - 1;
        for (int i = 0; i < MF_LINES; i++) mf_tag[i] = -1;
    }
    z_sm1 = load("sm1.bin", NULL);   /* its first 32 KB, all the file holds */
#if !defined KOF_P1_PLAY && !defined KOF_P1_SND   /* (P2: no YM2610, so no V-ROM; vrom_line gives zeros) */
    vrom_cart = dfs_rom_addr("vrom.bin");
    if (!vrom_cart) fail("vrom.bin", 0);
    { int fh = dfs_open("vrom.bin"); vrom_lines = (uint32_t)dfs_size(fh) >> 8; dfs_close(fh); }
#endif
    for (int i = 0; i < VC_SETS * VC_WAYS; i++) vc_tag[i] = -1;
    mem_step("sound_roms");
#endif
#ifdef KOF_CHECK
#if defined KOF_SOUND_EXACT && !defined KOF_NATIVE
    seq_open(&zio_q, "z80io.bin");
#elif defined KOF_SOUND_EXACT
    zio_done = 1;   /* (the native check: the replies through io.bin, the RAM at every interrupt) */
#endif
#ifdef KOF_NATIVE
    seq_open(&io_q, "io.bin"); seq_open(&lat_q, "latch.bin"); ext_done = 1;
    inev = load("inputs.bin", &ninev); ninev /= 12;
    if (dfs_open_ok("vid.bin")) { seq_open(&vid_q, "vid.bin"); nvid_cap = seq_size(&vid_q) / 12; }
#else
    seq_open(&ext_q, "ext.bin");
#endif
    seq_open(&irq_q, "irq.bin"); int nirq = seq_size(&irq_q) / 12;
    expect = load("expect.bin", &nexpect); nexpect /= 8;
    mem_step("capture_logs");
#else
    /* production: nothing to check against */
    int nirq = 0; ext_done = 1;
#ifdef KOF_SOUND_EXACT
    zio_done = 1;
#endif
#endif

    /* the sprite block cache takes what the heap has left (each slot: 1 KiB block + 12 bytes of tables; the
     * pack's block tables first) */
    heap_stats_t hs; sys_get_heap_stats(&hs);
#ifdef KOF_NATIVE
    {   /* the P ROM pages first: PAGE_SLOTS, and more while KOF_MIN_SLOTS sprite slots still fit after them */
        int room = hs.total - hs.used - HEAP_RESERVE - 6 * 65536 - 4096 - 16;
        page_slots = NAT_PAGE_SLOTS_MIN;
        while (page_slots < PAGE_SLOTS_MAX && (room - (page_slots + 1) * 4096) / (1024 + 16 + 12) >= KOF_MIN_SLOTS) page_slots++;
        pages = memalign(16, (size_t)page_slots * 4096 + 16);   /* (+16: rom_fetch's decoder) */
        if (!pages) fail("memory", (uint32_t)page_slots * 4096);
        mem_step("pages");
        sys_get_heap_stats(&hs);
    }
#endif
    int slots = (hs.total - hs.used - HEAP_RESERVE - 6 * 65536 - 4096) / (1024 + 16 + 12);   /* slots with spr_cache.c's SLOT_PAD */
    if (slots > KOF_CACHE_SLOTS) slots = KOF_CACHE_SLOTS;
    if (slots < 256) fail("memory for the sprite cache", (uint32_t)slots);
    if (!spr_cache_init("sprites.blk", slots)) fail("sprites.blk", 0);
    BOOTSTAGE(0x0B);
    mem_step("sprite_cache");
    heap_stats_t hs1; sys_get_heap_stats(&hs1);
    debugf("KOF LIVE memory=%d heap_total=%d heap_used_at_start=%d before_cache=%d after_cache=%d static=%lu overlays=%d irqs=%d pictures=%d cache_slots=%d page_slots=%d\n",
           get_memory_size(), hs.total, hs0.used, hs.used, hs1.used, (unsigned long)((uint32_t)__bss_end - 0x80000400u),
           ovl_count, nirq, nexpect, slots, page_slots);

#ifdef KOF_NATIVE
    {
        const uint8_t *cd = NULL;
        if (dfs_open_ok("calendar.bin")) cd = load("calendar.bin", NULL);
        nhw_init(NULL, GAME_PROM_SIZE, bios, cd);
#ifdef KOF_SAVE
        BOOTSTAGE(0x0C);
        { int got = kof_save_read(NEO.sram, bios); uint32_t h = 2166136261u;   /* (the hash: to compare with an nvram) */
          for (unsigned i = 0; i < 65536; i++) h = (h ^ ((const uint8_t *)NEO.sram)[i]) * 16777619u;
          debugf("KOF SAVE backup RAM %s, fnv1a %08lx\n", got ? "from the FlashRAM" : "blank", (unsigned long)h); }
        kof_save_start(NEO.sram);
        if (kof_options_apply(NEO.sram)) debugf("KOF OPTIONS on the RAM\n");
        BOOTSTAGE(0x0D);
#endif
#if defined(KOF_CHECK) || defined(KOF_REPLAY)   /* (a replay: its game's backup RAM, e.g. the maximum-load run's) */
        if (dfs_open_ok("init_sram.bin")) {   /* the capture's backup RAM at power-on (MAME's nvram) */
            const uint8_t *sr = load("init_sram.bin", NULL); memcpy(NEO.sram, sr, sizeof NEO.sram); free((void *)sr);
            debugf("KOF CHECK init_sram.bin\n");
        }
#endif
        pads.dsw = (uint8_t)~dsw_port();   /* (in nhw before the 68000's first read, as the joypads' are from frame 0) */
#ifdef KOF_CHECK
        cin.dsw = pads.dsw; nhw_set_inputs(&cin);
#else
        { nhw_inputs_t in0; memcpy(&in0, &pads, sizeof in0); nhw_set_inputs(&in0); }
#endif
        debugf("KOF DSW %02x\n", (unsigned)dsw_port());
        NEO.rom_fetch = rom_fetch; NEO.page_buf = pages; NEO.page_slots = page_slots;   /* nhw.c rom_far */
#ifdef KOF_SOUND_EXACT
        NEO.sound_latch = native_latch;
#ifdef KOF_FM_RSP
        fm_rsp_init(1);
#endif
        hwz80_init(z_sm1, z_m1, vrom_read);   /* (after nhw_init, whose sched_init set the protocol model's runner) */
        if (m1_cart) snd_set_m1_far(m1_far_read);
        ym2610_set_read_line(snd_ym(), vrom_line);
#ifdef KOF_FM_RSP
        snd_set_ym_block(ym_block_gen); fm_ring = snd_ring();
        fm_y = snd_ym(); fm_y->ssg_unwritten_ok = 1; fm_attach();   /* ADPCM on the RSP: the chip records into the batches */
#endif
#ifdef KOF_FM_CHECK
        ym2610_init(&fm_shadow, vrom_read);
        ym2610_fmeng_init(&fm_ceng);
#endif
        sched_z80.idle_until = 0;
        z_run_inner = sched_z80.run; sched_z80.run = z_run_timed;
        NEO.sound_reply = native_reply; NEO.sound_latch_sync = LATCH_SYNC; NEO.audio_rom = hwz80_audio_rom; NEO.sound_reset = hwz80_reset;
#else
        NEO.sound_latch = native_latch; NEO.sound_reset = native_sound_reset;
#endif
        NEO.frame_end = frame_cb;
        neo_hw_frame_log(wlog_buf, MAX_WRITES);
        band_tl = ftlut[0]; band_pens_surface = &pen_surfaces[par];
#ifdef NHW_LIVE
        nhw_band = live_band; nhw_frame_split = live_split; nhw_fatal = fail_fn;   /* the beam guard's bands (live_band) */
#else
        nhw_frame_vram_inplace(true);   /* the picture built on NEO.vram itself (video_frame) */
        nhw_frame_split = band_split; nhw_fatal = fail_fn;   /* a full log: its rows drawn so far (band_split) */
#endif
#ifdef KOF_CHECK
        NEO.port = ncheck_port; nhw_read_check = ncheck_read; nat_irq_hook = ncheck_irq; nirq_cap = nirq;
#endif
        if (cd) debugf("KOF NATIVE calendar=%d-%02d-%02d dow=%d %02d:%02d:%02d\n", cd[0] << 8 | cd[1], cd[2], cd[3], cd[4], cd[5], cd[6], cd[7]);
#ifdef KOF_BOOT_BLOCKS
        {   /* the BIOS's first picture's blocks, decoded now and held over the reset (src/spr_cache.c spr_cache_hold) */
            uint32_t t0 = TICKS_READ();
            if (!spr_cache_hold(boot_blocks, BOOT_NBLOCKS)) fail("sprite block", 0);
            debugf("KOF BOOT sprite_blocks=%d us=%lu\n", BOOT_NBLOCKS, (unsigned long)TICKS_TO_US(TICKS_READ() - t0));
        }
#endif
        frame_t0 = TICKS_READ();
        kof98_native_reset();
        fail("native code returned", 0);
    }
#endif
    neo_hw_init(prom, 0x500000, bios);
    pads.dsw = (uint8_t)~dsw_port();
    debugf("KOF DSW %02x\n", (unsigned)dsw_port());
    NEO.rom_resident = 0;
    NEO.rom_fetch = rom_fetch; NEO.page_buf = pages; NEO.page_slots = PAGE_SLOTS;
    NEO.port = port_cb; NEO.sound_reply = reply_cb; NEO.sound_latch = latch_cb;
    /* the live sound side in the scheduler (neo_hw_init ran sched_init) */
#ifndef KOF_SOUND_EXACT
    hwz80_init(NULL, NULL, NULL);   /* the protocol model (hwproto.c) */
    NEO.sound_latch_sync = snd_latch_sync; NEO.audio_rom = hwz80_audio_rom; NEO.sound_reset = snd_reset_cb;
#else
#ifdef KOF_FM_RSP
    fm_rsp_init(1);
#endif
    hwz80_init(z_sm1, z_m1, vrom_read);
    if (m1_cart) snd_set_m1_far(m1_far_read);
    ym2610_set_read_line(snd_ym(), vrom_line);
#ifdef KOF_FM_RSP
    snd_set_ym_block(ym_block_gen); fm_ring = snd_ring();
    fm_y = snd_ym(); fm_y->ssg_unwritten_ok = 1; fm_attach();   /* ADPCM on the RSP: the chip records into the batches */
#endif
#ifdef KOF_FM_CHECK
    ym2610_init(&fm_shadow, vrom_read);
    ym2610_fmeng_init(&fm_ceng);
#endif
#ifdef KOF_CHECK
    hwz80_io = zio_cb;
#endif
    z_run_inner = sched_z80.run; sched_z80.run = z_run_timed;
    NEO.sound_latch_sync = hwz80_latch; NEO.audio_rom = hwz80_audio_rom; NEO.sound_reset = hwz80_reset;
#endif
    NEO.frame_end = frame_cb;   /* the one-cycle-early IRQ1 raises: src/neo/neo_sched.c */
    /* the uPD4990A from the power-on date of rom:/calendar.bin (the capture's, tools/build_kof98_romfs.py
     * --calendar); without it, the outside world's bits */
    int cal_fh = dfs_open("calendar.bin");
    if (cal_fh >= 0) {
        dfs_close(cal_fh);
        const uint8_t *cd = load("calendar.bin", NULL);
        upd4990a_init(cd[0] << 8 | cd[1], cd[2], cd[3], cd[4], cd[5], cd[6], cd[7]);
        NEO.calendar_r = upd4990a_bits;   /* (its writes: neo_hw.c) */
        debugf("KOF LIVE calendar=%d-%02d-%02d dow=%d %02d:%02d:%02d\n", cd[0] << 8 | cd[1], cd[2], cd[3], cd[4], cd[5], cd[6], cd[7]);
    }
    neo_hw_frame_log(wlog_buf, MAX_WRITES);
    memset(&R, 0, sizeof R);
    set_sr(0x2700);
    R.a[7] = mr32(0);
    uint32_t pc = mr32(4) & 0xffffff;
    m68k_set_cycles(34); m68k_mark_start(pc);
    BOOTSTAGE(0x10);
    int n = -1, bad_cyc = 0, bad_ram = 0, ram_checks = 0;
    frame_t0 = TICKS_READ();
    while (!stopped) {
        step_t0 = TICKS_READ(); step_v0 = video_ticks;
        uint32_t npc = recomp_step(pc);
        cpu_ticks_frame += (TICKS_READ() - step_t0) - (video_ticks - step_v0);
        late_poll(false, NULL);
        if (NEO.unmodelled) { stop_why = "unmodelled"; stop_at = NEO.unmodelled; break; }
        if (NEO.want_irq) {
            pc = neo_hw_take_irq(npc); n++;
            if (n < nirq) {
                const uint8_t *e = seq_next(&irq_q, 12);   /* interrupt n's entry: they come in order */
                uint64_t want = (uint64_t)be32(e) << 32 | be32(e + 4);
                if (m68k_cycles() != want) { if (bad_cyc++ < 10) debugf("KOF IRQ %d cycles %llu, MAME %llu\n", n, (unsigned long long)m68k_cycles(), (unsigned long long)want); }
                if (n % 60 == 0) {
                    ram_checks++;
                    if (crc32(NEO.ram, sizeof NEO.ram) != be32(e + 8) && bad_ram++ < 10) debugf("KOF IRQ %d RAM differs from MAME\n", n);
                }
            }
            if (frames_done && frames_done % 60 == 0) {
                static uint64_t last; if (last != frames_done) { last = frames_done; stats_line("LIVE", 60); }
            }
#ifdef KOF_END_FRAME
            if (frames_done >= KOF_END_FRAME) break;
#endif
            continue;
        }
        if (NEO.want_reset) { pc = neo_hw_reset(); continue; }
        if (npc == PC_FAULT || npc == PC_STOP) { stop_why = npc == PC_FAULT ? "untranslated PC" : "STOP"; stop_at = R.pc; break; }
        pc = npc;
    }
    late_poll(true, NULL);
    if (prev.live && prev.sync) { rspq_syncpoint_wait(prev.sp); prev.sync = false; }
    if (prev.live) check_picture(&prev);   /* the last frame handed over */
    debugf("KOF LIVE end: %s %08lx at frame %llu (irq %d)\n", stop_why, (unsigned long)stop_at, (unsigned long long)NEO.frame_no, n);
#ifdef NHW_LIVE
    debugf("KOF LIVE bands=%lu (beam guard) halves=%lu\n", (unsigned long)live_bands, (unsigned long)band_halves);
#endif
    debugf("KOF LIVE checks irqs=%d cycles_bad=%d ram_checks=%d ram_bad=%d pictures=%d equal=%d latches=%lu lost=%lu unhandled=%lu cpu_colour=%lu retried=%lu ovl_loads=%lu page_loads=%lu\n",
           n + 1 < nirq ? n + 1 : nirq, bad_cyc, ram_checks, bad_ram, frames_checked, frames_equal, (unsigned long)nlatch,
           (unsigned long)frames_lost, (unsigned long)frames_unhandled, (unsigned long)frames_cpu_colour, (unsigned long)frames_retried, (unsigned long)ovl_loads, (unsigned long)page_loads);
    debugf("KOF LIVE calendar_diff=%lu (port 0x320000 reads whose uPD4990A bits differ from MAME's, while the capture lasts)\n",
           (unsigned long)(ext_done ? cal_diff_capture : NEO.calendar_diff));
#ifndef KOF_SOUND_EXACT
    {
        extern uint32_t sndp_unmodelled(void), sndp_undetermined(void), sndp_nmis(void);
        debugf("KOF LIVE sound replies=%lu reply_bad=%lu ports=%lu port_bad=%lu model_nmis=%lu unmodelled=%lu undetermined_latency=%lu sched_undecided=%lu\n",
               (unsigned long)reply_ok, (unsigned long)reply_bad, (unsigned long)port_ok, (unsigned long)port_bad, (unsigned long)sndp_nmis(),
               (unsigned long)sndp_unmodelled(), (unsigned long)sndp_undetermined(), (unsigned long)sched_undecided);
    }
#else
    debugf("KOF LIVE sound replies=%lu reply_bad=%lu ports=%lu port_bad=%lu z80io=%lu z80io_bad=%lu z80_cycle=%llu unmodelled=%lu samples=%llu drain_max=%lu at frame %llu dropped=%lu vrom_misses=%lu sched_undecided=%lu\n",
           (unsigned long)reply_ok, (unsigned long)reply_bad, (unsigned long)port_ok, (unsigned long)port_bad, (unsigned long)zio_ok, (unsigned long)zio_bad,
           (unsigned long long)hwz80_cycle(), (unsigned long)hwz80_unmodelled, (unsigned long long)samples_out, (unsigned long)drain_max, (unsigned long long)drain_max_frame, (unsigned long)snd_samples_dropped(),
           (unsigned long)vc_misses, (unsigned long)sched_undecided);
#endif
#ifdef KOF_FM_CHECK
    debugf("KOF LIVE fm_check equal=%lu differ=%lu c_engine_vs_cpu_differ=%lu rsp_vs_c_engine_differ=%lu\n", (unsigned long)fm_check_ok, (unsigned long)fm_check_bad, (unsigned long)fm_eng_bad, (unsigned long)fm_rsp_bad);
    debugf("KOF LIVE mix_check equal=%lu differ=%lu\n", (unsigned long)mix_ok, (unsigned long)mix_bad);
#endif
    {   /* lane A's 68000 interpreter (tools/recomp/m68k_interp.h), for the PCs without recompiled code */
        extern uint64_t m68k_interp_runs __attribute__((weak));
        if (&m68k_interp_insns) debugf("KOF LIVE interpreter insns=%llu runs=%llu\n", (unsigned long long)m68k_interp_insns, (unsigned long long)m68k_interp_runs);
    }
    stats_line("LAST", NSTAT);
    debugf("KOF LIVE done\n");
    static char l2[48];
    snprintf(l2, sizeof l2, "frame %llu  pictures %d/%d", (unsigned long long)NEO.frame_no, frames_equal, frames_checked);
    static char l1[48]; snprintf(l1, sizeof l1, "STOP: %s %06lx", stop_why, (unsigned long)stop_at);
    screen_text(l1, l2);
    for (;;) {}
}
