/* P1's measurement cartridge (Makefile $(GAME)-p1.z64, docs/P1_SIN_MAQUINA.md): kof_main.c's KOF_NATIVE start
 * (kof98_native_reset, after nhw_init and the picture's set-up) without the 68000's power-on: the machine of an exact
 * run at an IRQ1 handler's entry (rom:/p1state.bin, p1_state_t: tools/recomp/nathost.c NATHOST_P1STATE), then the
 * native code without time (src/native/p1hw.c P1_NHW). Each read of the controls takes the next record of
 * rom:/p1in.bin (tools/recomp/p1host.c P1_INTAB: the host's P1 run from the same state; its PC must match), so the
 * cartridge plays the steps the host check played. After the table's last record's step: "KOF P1 END", then it
 * stops. */
#include <libdragon.h>
#include <stdlib.h>
#include <string.h>
extern uint32_t kof_rsp_kicks;   /* (src/logo_credit.c: the RSP wakeups the watch made) */
#include "neo/neo_hw.h"
#include "native/nhw.h"
#include "native/p1hw.h"
#include "../../tools/recomp/m68k_rt.h"
#include "kof_crash.h"
#include "diag/stacktest.h"
void nat_run(uint32_t pc);
__attribute__((weak)) bool p1_pre_idle(uint32_t vi_at);
__attribute__((weak)) void p1_ovl_init(void);   /* src/native/p1_ovl.c (the overlay build) */

/* the controls' table, read through a buffer of 256 records (the sprite cache has taken the heap by now) */
static uint8_t in_buf[12 * 256]; static int in_fh; static uint32_t in_n, in_i, in_base, in_have;
static const uint8_t *in_rec(void) {
    if (in_i >= in_have) {
        uint32_t k = in_n - in_i; if (k > 256) k = 256;
        if (dfs_read(in_buf, 1, (int)(12 * k), in_fh) != (int)(12 * k)) { kof_crashf("P1: rom:/p1in.bin not read"); }
        in_base = in_i; in_have = in_i + k;
    }
    return in_buf + 12 * (in_i - in_base);
}
static void *load_file(const char *name, uint32_t *size) {
    int fh = dfs_open(name);
    if (fh < 0) { kof_crashf("P1: no rom:/%s", name); }
    uint32_t n = (uint32_t)dfs_size(fh);
    void *b = malloc(n);
    if (!b || dfs_read(b, 1, (int)n, fh) != (int)n) { kof_crashf("P1: rom:/%s not read", name); }
    dfs_close(fh);
    if (size) *size = n;
    return b;
}
static void zp_dump(void);   /* (P1_ZPROF: the profile, also at the end) */
static void on_port(uint32_t pc) {
    if (in_i >= in_n) { zp_dump(); debugf("KOF P1 END steps=%lu sound_commands=%lu rsp_wakes=%lu (the controls' table)\n", (unsigned long)p1_steps, (unsigned long)p1_nsnd, (unsigned long)kof_rsp_kicks); for (;;) ; }
    const uint8_t *b = in_rec();
    uint32_t tpc = (uint32_t)b[0] << 16 | (uint32_t)b[1] << 8 | b[2];
    if (tpc != pc) { kof_crashf("P1: read %lu of the controls at %06lx, the host's at %06lx", (unsigned long)in_i, (unsigned long)pc, (unsigned long)tpc); }
    in_i++;
    p1_reply = b[3]; p1_in.joy[0] = b[4]; p1_in.joy[1] = b[5]; p1_in.dsw = b[6]; p1_in.start = b[7];
    p1_in.coin = b[8]; p1_in.service = b[9]; p1_in.test = b[10];
}
#ifdef P1_HASH
/* make P1_HASH=1: "KOF PH step video ram" at each VBlank, the hash of the VRAM and the palette's bank (tools/recomp/p1boot.c
 * P1_VID's) and the CRC-32 of the work RAM without the BIOS's page and the dead stack's frame, to compare with the host's; then the
 * picture's records for the RSP and their hash (rdp_lspc_hash), to compare one build with another */
static void hash_line(uint32_t j) {
    static uint32_t t[256];
    if (!t[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xedb88320u : c >> 1; t[i] = c; }
    const uint16_t *pal = NEO.pal + ((NEO.latch & 0x80) ? 0x1000 : 0);
    uint32_t h = 2166136261u, c = ~0u, lo = R.a[7] & 0xffff;
    for (int i = 0; i < 0x8600; i++) { h = (h ^ (NEO.vram[i] & 0xff)) * 16777619u; h = (h ^ (NEO.vram[i] >> 8)) * 16777619u; }
    for (int i = 0; i < 0x1000; i++) { h = (h ^ (pal[i] & 0xff)) * 16777619u; h = (h ^ (pal[i] >> 8)) * 16777619u; }
    for (uint32_t i = 0; i < 0xf000; i++) c = c >> 8 ^ t[(c ^ NEO.ram[i]) & 0xff];
    for (uint32_t i = lo; i < 0x10000; i++) if (i < lo + 2 || i >= lo + 6) c = c >> 8 ^ t[(c ^ NEO.ram[i]) & 0xff];
    extern uint32_t rdp_lspc_hash(void); extern int rdp_lspc_words(void);
    debugf("KOF PH %lu %08lx %08lx %d %08lx\n", (unsigned long)j, (unsigned long)h, (unsigned long)~c, rdp_lspc_words(), (unsigned long)rdp_lspc_hash());
}
#endif
#ifdef P1_SND
/* make P1_SND=cmd (hex): the measurement cartridge with the sound as the playable one has it (play_vblank); cmd the
 * music on at the state: the capture's last ADPCM-B command (80-BF, after a 03 none) before its cycle */
#include "audio/p3_sound.h"
static uint32_t snd_t, snd_max, snd_n; extern int64_t __mixer_profile_rsp, __wav64_profile_dma;   /* (libdragon's) */
#endif
static void on_vblank(uint32_t j) {
#ifdef P1_SND
    { uint32_t t = TICKS_READ(); p3_sound_frame(); p3_sound_update(); t = TICKS_READ() - t; snd_t += t; snd_n++; if (t > snd_max) snd_max = t; }
    if (in_i >= in_n) debugf("KOF P1 SOUND update_us mean %lu max %lu mixer_rsp_wait mean %lu rom %lu played %lu ai_dry %lu\n", (unsigned long)TICKS_TO_US(snd_t / snd_n), (unsigned long)TICKS_TO_US(snd_max),
                             (unsigned long)TICKS_TO_US((uint32_t)(__mixer_profile_rsp / snd_n)), (unsigned long)TICKS_TO_US((uint32_t)(__wav64_profile_dma / snd_n)),
                             (unsigned long)p3_sound_stats.played, (unsigned long)p3_sound_stats.ai_dry);
#endif
#ifdef P1_HASH
    hash_line(j);
#endif
#ifdef KOF_STACKTEST
    if (in_i >= in_n) debugf("KOF STACK used=%lu of 65536\n", (unsigned long)stacktest_used());
#endif
    if (p1_unmapped) { kof_crashf("P1: access not modelled %07lx at step %lu", (unsigned long)p1_unmapped, (unsigned long)j); }
    if (in_i >= in_n) { zp_dump(); debugf("KOF P1 END steps=%lu sound_commands=%lu rsp_wakes=%lu\n", (unsigned long)j - 1, (unsigned long)p1_nsnd, (unsigned long)kof_rsp_kicks); for (;;) ; }
}
#ifdef P1_ZPROF
/* make P1_ZPROF=from,to: nat_nhw.c NAT_ZPROF's sampling profile (EPC every 50 us, 64-byte buckets of the first
 * 2.5 MB of KSEG0) over the cartridge's frames [from, to), outside the frame callback
 * (with P1_ZPROF_CB=1, inside it: the picture's); "KOF ZPROF addr n" lines, at frame `to` or at the cartridge's
 * end (KOF P1 END), whichever comes first.
 * P1_ZPROF_MIN=N: only the frames with at least N samples where they are counted (outside the callback: the step's
 * native code, N * 50 us; with P1_ZPROF_CB=1, the picture's), each frame's samples held until that part ends (at
 * most ZP_HOLD); "KOF ZPROFKEPT" says how many frames were kept */
#ifndef P1_ZPROF_CB
#define P1_ZPROF_CB 0
#endif
#include <timer.h>
#ifndef P1_ZPROF_SH   /* (make P1_ZPROF_SH=3: 8-byte buckets, two instructions each) */
#define ZP_SH 6
#else
#define ZP_SH P1_ZPROF_SH
#endif
#define ZP_TEXT 0x280000u
static uint16_t zp_text[ZP_TEXT >> ZP_SH];
static uint32_t zp_total, zp_out, zp_frames, zp_counted; static volatile int zp_on, zp_in_cb, zp_done;
static void zp_add(uint32_t e) {
    zp_total++;
    uint16_t *c = e - 0x80000000u < ZP_TEXT ? &zp_text[(e - 0x80000000u) >> ZP_SH] : 0;
    if (c && *c != 0xffff) (*c)++; else zp_out++;
}
#ifdef P1_ZPROF_MIN
#define ZP_HOLD 1024
static uint32_t zp_hold[ZP_HOLD], zp_nhold, zp_kept, zp_seen;
#endif
static void zp_tick(int ovfl) {
    (void)ovfl;
    if (!zp_on || zp_in_cb != P1_ZPROF_CB) return;
    uint32_t e = (uint32_t)C0_EPC();
#ifdef P1_ZPROF_MIN
    if (zp_nhold < ZP_HOLD) zp_hold[zp_nhold] = e;
    zp_nhold++;
#else
    zp_add(e);
#endif
}
/* (the end of the part counted, once a frame: its held samples kept or dropped) */
static void zp_part_end(void) {
#ifdef P1_ZPROF_MIN
    if (!zp_on) return;
    zp_seen++;
    if (zp_nhold >= P1_ZPROF_MIN) { zp_kept++; for (uint32_t i = 0; i < zp_nhold && i < ZP_HOLD; i++) zp_add(zp_hold[i]); }
    zp_nhold = 0;
#endif
}
static void zp_dump(void) {
    if (zp_done) return;
    zp_on = 0; zp_done = 1;
#ifdef P1_ZPROF_MIN
    debugf("KOF ZPROFKEPT min=%u frames %lu of %lu\n", (unsigned)P1_ZPROF_MIN, (unsigned long)zp_kept, (unsigned long)zp_seen);
#endif
    debugf("KOF ZPROFSTART us=50 frames=%lu total=%lu out=%lu bucket=%u\n", (unsigned long)zp_counted,
           (unsigned long)zp_total, (unsigned long)zp_out, 1u << ZP_SH);
    for (uint32_t i = 0; i < (ZP_TEXT >> ZP_SH); i++)
        if (zp_text[i]) debugf("KOF ZPROF %08lx %u\n", (unsigned long)(0x80000000u + (i << ZP_SH)), zp_text[i]);
    debugf("KOF ZPROFEND\n");
}
static void (*zp_cb)(struct neo_hw *);
static void zp_frame(struct neo_hw *hw) {
    static const uint32_t r[2] = {P1_ZPROF};
    if (!P1_ZPROF_CB) zp_part_end();
    zp_in_cb = 1; zp_cb(hw); zp_in_cb = 0;
    if (P1_ZPROF_CB) zp_part_end();
    if (zp_on) zp_counted++;
    if (++zp_frames == r[0]) { timer_init(); new_timer(TICKS_FROM_US(50), TF_CONTINUOUS, zp_tick); zp_on = 1; }
    if (zp_frames == r[1]) zp_dump();
}
#else
static void zp_dump(void) {}
#endif
static void (*fatal0)(const char *, uint32_t);
static void p1_fatal(const char *what, uint32_t a) {   /* (a full video log: what fills it) */
    int nk[8] = {0}; uint32_t lastpc = R.pc;
    for (int i = 0; i < NEO.wmax; i++) nk[NEO.wlog[i].kind & 7]++;
    debugf("KOF P1 log kinds %d %d %d %d %d %d step %lu pc %06lx a0 %08lx\n", nk[0], nk[1], nk[2], nk[3], nk[4], nk[5],
           (unsigned long)p1_steps, (unsigned long)lastpc, (unsigned long)R.a[0]);
    for (int i = 0; i < 8; i++) debugf(" e%d k%d a%04x d%04x\n", i, NEO.wlog[i].kind, NEO.wlog[i].addr, NEO.wlog[i].data);
    fatal0(what, a);
}
#ifdef P1_PLAY
/* P2 (docs/P1_SIN_MAQUINA.md, P2): the game from power-on, the BIOS's boot included, with the pads (kof_main.c
 * read_pads, through nhw's inputs) and the cadence of Metal Slug X64: a logic step starts at the first VI after the
 * previous one ended (its picture shown by then); a step longer than a field leaves the previous picture on screen
 * one field more. No Z80 and no YM: the replies of src/audio/snd_proto.c, the commands to p3_sound_cmd */
#include "neo_vi.h"
#include "audio/p3_sound.h"
extern uint8_t kof_pad_autoz;   /* (kof_main.c read_pads: Z held, the port's autofire in p1hw.c) */
static void play_port(uint32_t pc) {
    (void)pc;
    const nhw_inputs_t *in = nhw_inputs();
    p1_in.joy[0] = in->joy[0]; p1_in.joy[1] = in->joy[1]; p1_in.start = in->start; p1_in.coin = in->coin;
    p1_in.service = in->service; p1_in.test = in->test; p1_in.dsw = in->dsw;
#ifdef GAME_PULSTAR
    p1_in.autoz = kof_pad_autoz;
#endif
}
extern uint32_t p1_irq2_n;
/* the AI fed inside a long step (scene loads: up to 138 ms here, 253 ms on the arcade), from the game's watchdog
 * kicks (src/native/p1hw.c KICK_POLL), at most every 4 ms; p3_sound_update mixes only once 8 ms are due */
extern uint32_t p1_kick_next; extern void (*p1_kick_poll)(void);
static uint32_t kick_snd;   /* (ticks: the mixing done inside steps, since the last line) */
void *tf_feed_ra;   /* (turf_sound.c TF_SNDLOG: who fed last) */
static void kick_feed(void) {
    static bool in;   /* (not from inside itself: a load the mixing would cause) */
    uint32_t t = TICKS_READ(); p1_kick_next = t + TICKS_FROM_MS(4);
    if (in) return;
    in = true; tf_feed_ra = __builtin_return_address(0); p3_sound_update(); in = false; kick_snd += TICKS_READ() - t;
}
uint32_t p1_play_snd, p1_play_wait;   /* (ticks, since power-on: the sound's update and the wait for the VI, kof_main.c frame_cb) */
static uint32_t vi_end, step_t0, p2_snd_ticks, p2_snd_max, p2_snd_wait, p2_step_ticks, p2_step_max, p2_step_max_at, p2_late, p2_nsteps;
#ifdef KOF_CRASH_TEST
/* make pulstar-p1.z64 P1_PLAY=1 KOF_CRASH_TEST=n: the stop n at step 400 (src/kof_crash.c's check) */
static __attribute__((noinline)) uint32_t crash_deep(uint32_t n) { volatile uint32_t b[64]; b[n & 63] = n; if (n == 0x7fffffff) return 0; return crash_deep(n + 1) + b[n & 63]; }
static __attribute__((noinline)) void crash_test(void) {
#ifndef GAME_TURFMAST
    extern void nat_fatal(const char *, uint32_t);
#endif
    switch (KOF_CRASH_TEST) {
    case 1: assertf(0, "test of an assertion %d", 1); break;
    case 2: { volatile uint32_t a = 0x11; *(volatile uint32_t *)a = 1; break; }
    case 3: for (;;) __asm__ volatile(""); break;
    case 4: kof_crashf("P1: test of an error"); break;
#ifdef GAME_TURFMAST
    case 5: nat_run(0x8656); break;   /* (a table: no function there, as an unknown target of a JMP (An)) */
#else
    case 5: nat_fatal("test of the native code", 0x1234); break;
#endif
    case 6: abort(); break;
    case 7: rsp_crashf("test of the RSP"); break;
    case 8: { volatile uint32_t a = 0; ((void (*)(void))a)(); break; }
    case 9: p1_fatal("test of nhw", 0x99); break;
    case 10: crash_deep(0); break;
    }
}
#endif
void kof_p1_pause(uint32_t step);   /* (src/kof_main.c: the port's pause) */
extern uint32_t p1_ovl_n __attribute__((weak)), kof_rsp_kicks;   /* (p1_ovl_n: the overlay build) */
static int heap_used(void) { heap_stats_t h; sys_get_heap_stats(&h); return h.used; }
#ifdef P1_DELAY_US
#define DELAY_AT(j) ((j) >= P1_DELAY_FROM && (j) < P1_DELAY_TO)
#endif
#ifdef TF_LPROF   /* make TF_LPROF=1 (development): where the long steps spend their time. Every 0.5 ms the interrupted
                   * PC and $ra, while a step has run more than 25 ms; at its end "KOF LPROF step pc ra" lines (tools/turf_lprof.py) */
#include "exception.h"
extern void *interrupt_exception_frame;   /* (libdragon's inthandler.S: the interrupted context, a reg_block_t) */
static volatile uint32_t lp_n, lp_t0; static volatile bool lp_in; static uint32_t lp_pc[1024], lp_ra[1024];
static void lp_tick(int ovfl) {
    (void)ovfl;
#if TF_LPROF == 2   /* (make TF_LPROF=2: while the sound has not been fed for 12 ms, wherever that is: src/audio/turf_sound.c tf_feed_t) */
    extern volatile uint32_t tf_feed_t;
    if (TICKS_READ() - tf_feed_t < TICKS_FROM_MS(12) || lp_n >= 1024 || !interrupt_exception_frame) return;
#else
    if (!lp_in || TICKS_READ() - lp_t0 < TICKS_FROM_MS(25) || lp_n >= 1024 || !interrupt_exception_frame) return;
#endif
    const reg_block_t *f = (const reg_block_t *)((const char *)interrupt_exception_frame + 32);   /* (inthandler.S: STACK_GPR) */ lp_pc[lp_n] = f->epc; lp_ra[lp_n] = (uint32_t)f->gpr[31]; lp_n++;
}
static void lp_end(uint32_t j) {
    static bool on;
    if (!on) { on = true; timer_init(); new_timer(TICKS_FROM_US(500), TF_CONTINUOUS, lp_tick); }
    lp_in = false;
    for (uint32_t i = 0; i < lp_n; i++) debugf("KOF LPROF %lu %08lx %08lx\n", (unsigned long)j, (unsigned long)lp_pc[i], (unsigned long)lp_ra[i]);
    lp_n = 0;
}
#define LP_END(j) lp_end(j)
#define LP_BEGIN() do { lp_t0 = TICKS_READ(); lp_in = true; } while (0)
#else
#define LP_END(j) ((void)0)
#define LP_BEGIN() ((void)0)
#endif
static void play_vblank(uint32_t j) {
#ifdef P1_DELAY_US   /* make P1_DELAY="us from to": a longer step, as on a slower machine */
    if (DELAY_AT(j)) { uint32_t d0 = TICKS_READ(); while (TICKS_READ() - d0 < TICKS_FROM_US(P1_DELAY_US)) {} }
#endif
    kof_crash_alive(j);
#if defined GAME_PULSTAR || defined GAME_TURFMAST
    if (p1_pause_begin(nhw_inputs()->start)) {   /* the port's pause (src/native/p1hw.c), before the step's BIOS handler */
        uint32_t tp = TICKS_READ(); kof_p1_pause(j);
        step_t0 += TICKS_READ() - tp; vi_end = neo_vi_count();   /* (not the step's time; the next step from the next VI) */
    }
#endif
#ifdef GAME_PULSTAR
    if (p1_energy_on) p1_energy_step();   /* (the energy bar's log, src/native/p1hw.c) */
#endif
#ifdef P1_HASH
    if (!(j % 50)) hash_line(j);   /* (tools/turf_ph.py) */
#endif
#ifdef KOF_CRASH_TEST
    if (j == 400) crash_test();
#endif
#ifdef TF_HOLD   /* make TF_HOLD=a:b:..: at those steps "KOF HOLD step" and 2 s of the picture as it is (the sound fed), for a screenshot to set against MAME's frame */
    { static const uint32_t hl[] = {TF_HOLD}; for (unsigned i = 0; i < sizeof hl / sizeof hl[0]; i++) if (hl[i] == j) {
        debugf("KOF HOLD %lu\n", (unsigned long)j); uint32_t t0 = TICKS_READ();
        while (TICKS_READ() - t0 < TICKS_FROM_MS(2000)) p3_sound_update();
        step_t0 = TICKS_READ(); vi_end = neo_vi_count(); } }
#endif
#ifdef TF_WATCH   /* make TF_WATCH=1: "KOF WATCH step address value" when one of these bytes changes (p1boot's P1_WATCH, docs/TURF_CAPTURAS.md) */
    {   static const uint16_t wa[] = {0xfdb6, 0xfdb7, 0x2eba, 0x7006, 0x2ea6}; static int16_t wv[5] = {-1, -1, -1, -1, -1};
        for (int i = 0; i < 5; i++) if (NEO.ram[wa[i]] != wv[i]) { wv[i] = NEO.ram[wa[i]]; debugf("KOF WATCH %lu %06x %02x\n", (unsigned long)j, 0x100000u | wa[i], (unsigned)wv[i]); } }
#endif
#ifdef KOF_STACKTEST
    if (!(j & 255)) debugf("KOF STACK used=%lu of 65536 step=%lu\n", (unsigned long)stacktest_used(), (unsigned long)j);
#endif
    if (p1_unmapped) { debugf("KOF ERROR P2: access not modelled %07lx at step %lu\n", (unsigned long)p1_unmapped, (unsigned long)j); p1_unmapped = 0; }
    /* the sound (src/audio/p3_sound.c): one arcade frame more for its slot times, and the AI fed, also while
     * waiting for the VI */
    LP_END(j);
    p3_sound_frame();
    uint32_t ts = TICKS_READ(); p3_sound_update(); uint32_t du = TICKS_READ() - ts;
    /* the step's time (from the VI it started at to here, the sound's update apart) and whether it overran its field */
    uint32_t n = neo_vi_count(), dw = ts - step_t0;
    p1_play_snd += du; p2_snd_ticks += du; if (du > p2_snd_max) p2_snd_max = du;
    p2_step_ticks += dw; if (dw > p2_step_max) { p2_step_max = dw; p2_step_max_at = j; }
    if (n != vi_end) p2_late++;
    p2_nsteps++;
    uint32_t tw = TICKS_READ(), tb = p3_sound_busy;
    if (n == vi_end) while (neo_vi_count() == n) { uint32_t vi; p3_sound_update(); if (p1_pre_idle && neo_vi_next(&vi)) p1_pre_idle(vi); }   /* the step ended within field n: on at the next VI */
    {   /* the mixing done inside the wait is the sound's too: a longer step would have to do it, and a slower console may not fit it */
        uint32_t wt = TICKS_READ() - tw, wb = p3_sound_busy - tb; if (wb > wt) wb = wt;
        p1_play_wait += wt - wb; p1_play_snd += wb; p2_snd_wait += wt;
    }
    vi_end = neo_vi_count();
    step_t0 = TICKS_READ(); LP_BEGIN();
    if (!(j & 1023)) {
        debugf("KOF P2 step=%lu vi=%lu resets=%lu snd=%lu\n", (unsigned long)j, (unsigned long)vi_end, (unsigned long)p1_nresets, (unsigned long)p1_nsnd);
        if (p2_nsteps)
            debugf("KOF P2 TIME steps=%lu step_us mean %lu max %lu at %lu late=%lu | snd_update_us mean %lu max %lu | "
                   "snd_in_wait_us mean %lu | played %lu dropped %lu ignored %lu ai_dry %lu dry_ms %lu depth_min_us %lu resync %lu badpos %lu irq2 %lu heap %d ovl %lu rsp_wakes %lu\n", (unsigned long)p2_nsteps,
                   (unsigned long)TICKS_TO_US(p2_step_ticks / p2_nsteps), (unsigned long)TICKS_TO_US(p2_step_max), (unsigned long)p2_step_max_at,
                   (unsigned long)p2_late, (unsigned long)TICKS_TO_US(p2_snd_ticks / p2_nsteps), (unsigned long)TICKS_TO_US(p2_snd_max),
                   (unsigned long)TICKS_TO_US(p2_snd_wait / p2_nsteps), (unsigned long)p3_sound_stats.played,
                   (unsigned long)p3_sound_stats.dropped, (unsigned long)p3_sound_stats.ignored, (unsigned long)p3_sound_stats.ai_dry,
                   (unsigned long)TICKS_TO_MS(p3_sound_stats.dry_ticks), (unsigned long)TICKS_TO_US(p3_sound_stats.depth_min), (unsigned long)p3_sound_stats.resync, (unsigned long)kof_mixer_badpos, (unsigned long)p1_irq2_n, heap_used(), (unsigned long)(&p1_ovl_n ? p1_ovl_n : 0), (unsigned long)kof_rsp_kicks);
        {   /* the AI's queue (ms: least, mean, most) and the longest time between two feeds, at which step (src/audio/turf_sound.c) */
            extern uint32_t tf_gap_max, tf_gap_at, tf_depth_max; extern uint64_t tf_depth_sum; extern uint32_t tf_depth_n;
            debugf("KOF TF AUDIO depth_ms min %lu mean %lu max %lu | feed_gap_ms max %lu at %lu | in_step_us %lu\n", (unsigned long)TICKS_TO_MS(p3_sound_stats.depth_min),
                   (unsigned long)(tf_depth_n ? TICKS_TO_MS((uint32_t)(tf_depth_sum / tf_depth_n)) : 0), (unsigned long)TICKS_TO_MS(tf_depth_max),
                   (unsigned long)TICKS_TO_MS(tf_gap_max), (unsigned long)tf_gap_at, (unsigned long)TICKS_TO_US(kick_snd / (p2_nsteps ? p2_nsteps : 1)));
            tf_gap_max = tf_depth_max = tf_depth_n = 0; tf_depth_sum = 0; kick_snd = 0;
        }
        p3_sound_stats.depth_min = ~0u;
        p1_irq2_n = 0;
        p2_nsteps = p2_late = 0; p2_step_ticks = p2_step_max = p2_snd_ticks = p2_snd_max = p2_snd_wait = 0;
    }
}
void kof98_native_reset(void) {
    fatal0 = nhw_fatal; nhw_fatal = p1_fatal;
    /* nhw_init has set the machine as at power-on (the backup RAM from the FlashRAM and the DIP screen, the
     * uPD4990A's date, snd_proto): the 68000 from the BIOS's vectors */
    memset(&R, 0, sizeof R);
    R.sys = 0x2700;
    R.a[7] = mr32(0);
    uint32_t pc = mr32(4) & 0xffffff;
    p1_clock = 1;
    if (p1_ovl_init) p1_ovl_init();
#ifdef GAME_TURFMAST
    extern uint16_t p1_open_bus(uint32_t a); nhw_unmapped = p1_open_bus;
#endif
    p1_vblank_hook = play_vblank; p1_port_hook = play_port; p1_kick_poll = kick_feed;
    vi_end = neo_vi_count(); step_t0 = TICKS_READ();
    debugf("KOF P2 power-on pc=%06lx sp=%08lx\n", (unsigned long)pc, (unsigned long)R.a[7]);
    nat_run(pc);
}
#else
void kof98_native_reset(void) {
    fatal0 = nhw_fatal; nhw_fatal = p1_fatal;
    p1_state_t *st = load_file("p1state.bin", NULL);
    if (memcmp(st->magic, "P1STATE1", 8)) { kof_crashf("P1: rom:/p1state.bin is not a P1 state"); }
    in_fh = dfs_open("p1in.bin");
    if (in_fh < 0) { kof_crashf("P1: no rom:/p1in.bin"); }
    in_n = (uint32_t)dfs_size(in_fh) / 12;
    /* (the state is the host's, little-endian: its words, longs and the cycle turned round) */
    for (int i = 0; i < 8; i++) { st->d[i] = __builtin_bswap32(st->d[i]); st->a[i] = __builtin_bswap32(st->a[i]); }
    st->other_sp = __builtin_bswap32(st->other_sp); st->sr = __builtin_bswap32(st->sr); st->cyc = __builtin_bswap64(st->cyc);
    for (int i = 0; i < 0x8800; i++) st->vram[i] = __builtin_bswap16(st->vram[i]);
    for (int i = 0; i < 0x2000; i++) st->pal[i] = __builtin_bswap16(st->pal[i]);
    st->vram_off = __builtin_bswap16(st->vram_off); st->vram_mod = __builtin_bswap16(st->vram_mod);
    st->bank_base = __builtin_bswap32(st->bank_base);
    memset(&R, 0, sizeof R);
    for (int i = 0; i < 8; i++) { R.d[i] = st->d[i]; R.a[i] = st->a[i]; }
    R.other_sp = st->other_sp; R.sys = st->sr & 0xa700; set_ccr(st->sr & 0x1f);
    memcpy(NEO.ram, st->ram, sizeof NEO.ram); memcpy(NEO.sram, st->sram, sizeof NEO.sram);
    memcpy(NEO.vram, st->vram, sizeof NEO.vram); memcpy(NEO.pal, st->pal, sizeof NEO.pal);
    memcpy(NEO.snap_vram, st->vram, sizeof NEO.snap_vram); memcpy(NEO.snap_pal, st->pal, sizeof NEO.snap_pal);
    memset(NEO.dirty_vram, 0xff, sizeof NEO.dirty_vram); memset(NEO.dirty_pal, 1, sizeof NEO.dirty_pal);
    nhw_h.off = st->vram_off; nhw_h.mod = st->vram_mod;
    NEO.aa_speed = st->aa_speed; NEO.aa_disabled = st->aa_disabled; NEO.aa_counter = st->aa_counter; NEO.aa_frame = st->aa_frame;
    NEO.snap_aa_counter = st->aa_counter; NEO.snap_aa_disabled = st->aa_disabled;
    NEO.latch = st->latch; NEO.snap_latch = st->latch; nhw_h.pal_hi = (st->latch & 0x80) ? 0x10 : 0;
    NEO.irq2ctrl = st->irq2ctrl; NEO.bank_base = st->bank_base; p1_reply = st->reply;
    debugf("KOF P1 start: cycle %llu, controls' reads %lu, bank %06lx latch %02x\n", (unsigned long long)st->cyc, (unsigned long)in_n,
           (unsigned long)st->bank_base, st->latch);
#ifdef GAME_TURFMAST
    const uint32_t irq2_count = __builtin_bswap32(st->irq2_count); const int32_t irq2_next = (int32_t)__builtin_bswap32((uint32_t)st->irq2_next); const uint64_t cyc = st->cyc;
#endif
    free(st);
    if (p1_ovl_init) p1_ovl_init();
#ifdef GAME_TURFMAST
    extern uint16_t p1_open_bus(uint32_t a); nhw_unmapped = p1_open_bus;
    p1_irq2_set(irq2_count, irq2_next, cyc);
#endif
    p1_vblank_hook = on_vblank; p1_port_hook = on_port;
#ifdef P1_SND
    p3_sound_cmd(0x07); p3_sound_cmd(P1_SND);   /* (07: the driver's effects and music on, as the capture's start left them) */
#endif
#ifdef P1_ZPROF
    zp_cb = NEO.frame_end; NEO.frame_end = zp_frame;
#endif
    /* the state is at the handler's entry: the handler, then (its RTE) the wait it came in at */
    p1_in_irq = 1;   /* (its reads are the handler's: until it returns, native_rt.h nat_run_) */
    nat_run(mr32(0x64) & 0xffffff);
}
#endif
