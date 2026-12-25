/* P1 (docs/P1_SIN_MAQUINA.md): the machine around the recompiled code without time (tools/native68k.py
 * NATIVE_NOTIME, tools/recomp/native_rt.h NAT_NOTIME). The bus as src/native/nhw.c read16 / write16 decode it, with
 * no cycle anywhere: no scheduler, no Z80 or YM2610, no beam. The VBlank comes when the game waits for it
 * (nat_p1_wait): p1_vblank stacks IRQ1's frame and hands back its handler, p1_irq2 IRQ2's when the game armed it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include "neo/neo_hw.h"
#include "neo/upd4990a.h"
#include "audio/snd_proto.h"
#include "native/p1hw.h"
#include "../../tools/recomp/m68k_rt.h"
/* P1_NHW (the N64 measurement cartridge, src/native/p1_n64.c): the VRAM, the palette, the P ROM and its pages, the
 * BIOS, the backup RAM and the system latch through src/native/nhw.c (its write log and frame end feed today's
 * drawing, src/kof_main.c frame_cb), at a time that only moves at each VBlank (nhw_cyc: the frame's end); the LSPC
 * mode, the IRQ2 counter and acknowledge, the controls, the sound latch and the calendar here, as on the host, so
 * that nhw never runs its scheduler. NEO is nhw.c's. */
#ifdef P1_NHW
#include "native/nhw.h"
/* the sound fed inside long steps (src/native/p1_n64.c kick_feed): the game kicks the watchdog in its long loops (its
 * VRAM clear at 0x678, 12 192 kicks, ~100 ms), so the kick is where those steps can feed the AI; a COUNT compare,
 * the call every 4 ms at most */
#include "native/feed_poll.h"
#ifdef N64
uint32_t p1_kick_next; void (*p1_kick_poll)(void);
#endif
#define KICK_POLL() p1_feed_poll()
#ifdef N64
#include "kof_crash.h"
#define P1_FAIL(...) kof_crashf("P1: " __VA_ARGS__)
#endif
#else
#define P1_FAIL(...) do { fprintf(stderr, "P1: " __VA_ARGS__); exit(1); } while (0)
#endif

#ifndef P1_NHW
m68k_t R;
neo_hw_t NEO;
#endif
p1_inputs_t p1_in;
uint32_t p1_steps, p1_nsnd, p1_unmapped;
struct p1_snd p1_snd[P1_SND_MAX];
void (*p1_vblank_hook)(uint32_t n);
void (*p1_port_hook)(uint32_t pc);
static uint16_t v_off, v_mod;
uint8_t p1_reply;   /* the sound reply latch (the start's: docs/P1_SIN_MAQUINA.md) */

static void unmod(uint32_t a) { if (!p1_unmapped) p1_unmapped = a | 0x1000000u; }
#ifdef GAME_TURFMAST
/* the word on the bus of an unmapped read (MAME's unmapped_r: the prefetched next opcode). 0x62400 goes through the list
 * of the hole's trees and flags with no test for its empty entries, 0xFFFFFFFF: its three CMPI.B #n,(A1), of two words
 * each, read 0xFFFFFF. Any other one is not known and is told (p1_unmapped) */
uint16_t p1_open_bus(uint32_t a) {
    const uint32_t pc = R.ipc & 0xffffffu;
    if (pc == 0x6241a || pc == 0x62422 || pc == 0x6242a) return (uint16_t)mr16(pc + 4);
    unmod(a); return 0;
}
#else
#define p1_open_bus(a) (unmod(a), 0)
#endif
void m68k_mask_changed(void) { }
#ifndef P1_NHW   /* (the N64: kof_main.c's, with R) */
uint32_t m68k_exception(uint32_t vector, uint32_t return_pc) {
    P1_FAIL("exception %u at %06X\n", (unsigned)vector, (unsigned)return_pc);
}
void m68k_reset_instruction(void) { P1_FAIL("RESET instruction\n"); }
#endif
int recomp_irq_poll(uint32_t pc) { (void)pc; return 0; }   /* (no time: the interpreter never polls, native_rt.h) */
#ifdef P1_NHW
uint16_t neo_code_word(uint32_t a) { return nhw_code_word(a); }   /* the interpreter's fetch */
#else
uint16_t neo_code_word(uint32_t a) {   /* the interpreter's fetch */
    a &= 0xfffffe;
    const uint8_t *p = a < 0x80 ? ((NEO.latch & 2) ? NEO.rom + a : NEO.bios + a) : a < 0x100000 ? NEO.rom + a
                     : (a >> 20) == 1 ? NEO.ram + (a & 0xffff) : (a >> 20) == 2 ? NEO.rom + NEO.bank_base + (a & 0xfffff)
                     : (a >> 20) == 0xc ? NEO.bios + (a & 0x1ffff) : 0;
    if (!p) { unmod(a); return 0; }
    return (uint16_t)(p[0] << 8 | p[1]);
}
#endif

/* P2 (docs/P1_SIN_MAQUINA.md, P2): the uPD4990A (src/neo/upd4990a.c, MAME's) on a clock of VBlanks. p1_now, in
 * 68000 cycles from power-on, moves only at a VBlank (to its frame) and at a pass of a wait for a TP edge that goes on
 * (p1_tp_pass: to the next VBlank, if the mask lets IRQ1 in and it comes first; else to TP's next change). P1 (p1_clock
 * 0): TP and DATA OUT 0, as the measured windows had them */
int p1_clock, p1_timer; uint64_t p1_now, p1_vb_next = P1_FRAME_CYCLES;
static uint16_t p1_tp(void) { return p1_clock ? (uint16_t)(upd4990a_bits(p1_now) & 0xc0) : 0; }
int p1_tp_pass(void) {
    uint64_t u = upd4990a_bits_until();
    if (!(R.sys & 0x0700) && (u <= p1_now || p1_vb_next <= u)) return 1;
    p1_now = u > p1_now ? u : p1_now + P1_FRAME_CYCLES;
    return 0;
}
/* P2: the sound side as the 68000 sees it (src/audio/snd_proto.c, the reply latch, without the Z80) on the same
 * clock; a read of the reply with a change pending moves the clock to it (the Z80 has answered by the 68000's next
 * read). The commands also go to p3_sound_cmd (lane P3's player; weak and empty here) */
/* P2: the watchdog (neo_hw.c: MAME's 3244030 ticks of 24 MHz): a delay loop's passes move the clock (the cartridge's
 * wait for it after the backup RAM's set-up, 0xa94, is the one that outlasts it); past the last kick plus the period,
 * MAME's soft reset: hc259 cleared (BIOS vectors, palette bank 0), the sound side reset, the 68000 from the vectors */
#define P1_WATCHDOG 1622014u
static uint64_t kick_at;
extern jmp_buf nat_jb;
extern uint32_t (*nat_reset_cb)(void);
static uint32_t p1_reset(void) {
    set_sr(0x2700);
    R.a[7] = mr32(0);
    return mr32(4) & 0xffffff;
}
void nat_p1_delay(uint32_t cyc) {
    p1_now += cyc;
    if (!p1_clock || p1_now < kick_at + P1_WATCHDOG) return;
    p1_now = kick_at + P1_WATCHDOG; kick_at = p1_now;
    NEO.latch = 0;
#ifdef P1_NHW
    nhw_h.pal_hi = 0;
#endif
    sndp_reset(p1_now);
    p1_in_irq = 0; p1_nresets++;
    nat_reset_cb = p1_reset;
    longjmp(nat_jb, 1);
}
uint32_t p1_nresets;
/* P2: IRQ2, the timer of the display position (the picture's palette bands of stages 3 and 5: 0x1ef6). MAME
 * (nsched.c n_step): the DPV reload, 572 cycles into the frame (line 240), arms it when the control has 0x40 with
 * the period then, 2 (counter + 1); it fires at DPV + period, again every period with 0x80, until the next DPV re-arms
 * it; a firing raises IRQ2 when the control has 0x10. P2 has no time inside a step: the firings of the frame are taken
 * after its step (before the next VBlank's), each at its own time on nhw's clock, so that the handler's palette
 * writes reach the picture at their line: the firing, then IRQ2's exception and the handler's code before its first
 * write (0x5b8: 44 + movem 128 + jsr 20 + cmpi 20 + beq 10 + tst.b 16 + bne 8 + lea 12 + lea 12 + movem (a1) 76 +
 * movem's 8 = 354 cycles; 4 cycles a word after it). The instruction the 68000 was in at the firing (its rest delays
 * the exception) is not known without time: 0 is taken (docs/P1_SIN_MAQUINA.md, P2) */
static uint32_t frame(uint32_t pc, int lvl);
static uint32_t d_counter;
uint32_t p1_irq2_word;   /* (P1_NHW: 4 cycles a palette word in the handler) */
uint32_t p1_irq2_n;      /* IRQ2 handlers run (P2) */
#if defined GAME_TURFMAST
/* turfmast: the course's ground is drawn by IRQ2 (0x63B5E on, 0x6E81A on: docs/TURFMAST_NATIVO.md): from its first line
 * on, every two lines, another column of sprite 1's chain (VRAM 0x8401) and its shape, and the handler loads the counter
 * again by itself (LOAD_RELATIVE, 0x20). So the timer as MAME's neogeo.cpp has it: irq2_at, the next firing, in
 * cycles of this frame; the counter's low word with 0x20 sets it from the write's time; the DPV with 0x40; each firing
 * with 0x80. The write's time: the firing, the instruction's end, the exception (44 cycles, 6 and the wait for the
 * E clock: neo_hw.c neo_hw_take_irq), the handler's own cycles up to the instruction (p1_hcyc, R.ileft: native68k.py
 * TIMED) and the access's place in it (nat_acc). The 68000 is in the step's wait (0xD59C: ADDQ.W, TST.B, BEQ of 20, 16
 * and 10 cycles, each with its interrupt check 4 before its end: tools/m68k_irqtable.py), where the handler before left
 * it. Where the frame's first firing finds it is not known without time: the check at that very cycle is taken (in
 * MAME up to 20 cycles more, of the 768 of a line) */
int32_t p1_hcyc;
#define IRQ2_OFF INT64_MAX
static int64_t irq2_at = IRQ2_OFF, irq2_t0; static int irq2_in;
extern uint32_t nat_acc;
static uint32_t irq2_acc; static int irq2_k = -1; static int64_t irq2_ret;   /* the wait's next instruction, and when */
static void irq2_access(void) { irq2_acc = (nat_acc & 0xff) ? (nat_acc & 0xff) - 1 : 0; nat_acc >>= 16; }
/* (inside a step of more than one VBlank, after its first: the step's own count, p1_long_left; else the step's one time) */
int32_t p1_left; int p1_rearm; static int long_step; static int32_t long_gap, late_cyc; static int64_t late_b;
static int64_t irq2_now(void) { return irq2_in ? irq2_t0 + R.ileft + irq2_acc : long_step ? (int64_t)P1_FRAME_CYCLES - p1_left - long_gap : 90; }
static int64_t irq2_end(uint32_t pc, int64_t t) {   /* the end of the instruction that takes the firing at t */
    static const uint8_t len[3] = {20, 16, 10};
    if (pc != 0xd5a2) return t + 4;
    if (irq2_k < 0) { irq2_k = 1; return t + 4; }
    int64_t e = irq2_ret;
    /* (the wait's whole rounds, 20 + 16 + 10 cycles, whose last end is still before t + 4: at once) */
    if (e - 4 + 46 < t) e += 46 * ((uint32_t)(t - e + 3) / 46);
    do { e += len[irq2_k]; irq2_k = (irq2_k + 1) % 3; } while (e - 4 < t);
    return e;
}
static int64_t irq2_period(void) { return 2 * ((int64_t)d_counter + 1); }
static void counter_w(uint32_t a, uint16_t d) {
    if (((a >> 1) & 7) == 4) d_counter = (d_counter & 0xffff) | (uint32_t)d << 16;
    else if (((a >> 1) & 7) == 5) {
        d_counter = (d_counter & 0xffff0000u) | d;
        if ((NEO.irq2ctrl & 0x20) && d_counter != 0xffffffffu) { irq2_at = irq2_now() + irq2_period(); if (long_step && !irq2_in) p1_rearm = 1; }
    }
}
static uint32_t frame(uint32_t pc, int lvl);
uint32_t p1_irq2_late(uint32_t pc) {   /* the next firing before the next DPV, its handler (0: none left) */
    if (irq2_in) { irq2_ret = irq2_t0 + p1_hcyc; late_cyc += (int32_t)(irq2_ret - late_b); }
    irq2_in = 0;
    while (irq2_at < P1_FRAME_CYCLES + 572) {
        int64_t t = irq2_at;
        irq2_at = (NEO.irq2ctrl & 0x80) && d_counter != 0xffffffffu ? t + irq2_period() : IRQ2_OFF;
        if (!(NEO.irq2ctrl & 0x10)) continue;
        const int64_t b = irq2_end(pc, t); const uint64_t c = p1_vb_next - P1_FRAME_CYCLES + (uint64_t)b;
        late_b = b; irq2_in = 1; irq2_t0 = b + 50 + (int64_t)((15 - c % 10) % 10); p1_hcyc = 0; R.ileft = 0; p1_irq2_n++;
        return frame(pc, 2);
    }
    return 0;
}
/* (a measurement state, taken at a VBlank's hook: its timer; from then on IRQ2 comes as from power-on: p1_timer) */
void p1_irq2_get(uint32_t *count, int32_t *next) { *count = d_counter; *next = irq2_at == IRQ2_OFF ? -1 : (int32_t)irq2_at; }
void p1_irq2_set(uint32_t count, int32_t next, uint64_t now) {
    d_counter = count; irq2_at = next < 0 ? IRQ2_OFF : next; irq2_k = -1; p1_now = now; p1_vb_next = (now / P1_FRAME_CYCLES + 1) * P1_FRAME_CYCLES; p1_timer = 1;
}
/* (at a VBlank: the frame's own cycles, then the DPV's reload, before the IRQ1 handler's writes) */
static void irq2_dpv(void) {
    irq2_k = -1;
    if (irq2_at != IRQ2_OFF) irq2_at -= P1_FRAME_CYCLES;
    if ((NEO.irq2ctrl & 0x40) && d_counter != 0xffffffffu) irq2_at = 572 + irq2_period();
}
#else
static uint8_t dpv_ctrl; static uint64_t dpv_period; static uint32_t irq2_k;
static void counter_w(uint32_t a, uint16_t d) {
    if (((a >> 1) & 7) == 4) d_counter = (d_counter & 0xffff) | (uint32_t)d << 16;
    else if (((a >> 1) & 7) == 5) d_counter = (d_counter & 0xffff0000u) | d;
}
uint32_t p1_irq2_late(uint32_t pc) {   /* the next firing of this frame, its handler (0: none left) */
    if (!(dpv_ctrl & 0x40)) return 0;
    uint64_t t = 572 + (uint64_t)(irq2_k + 1) * dpv_period;
    if ((irq2_k && !(NEO.irq2ctrl & 0x80)) || t >= P1_FRAME_CYCLES + 572) return 0;
    irq2_k++;
#ifndef P1_NHW
    if (irq2_k == 3 && getenv("P1_IRQ2DBG")) fprintf(stderr, "IRQ2 x3 step %u ctrl %02x/%02x period %llu pc %06x\n", p1_steps, dpv_ctrl, NEO.irq2ctrl, (unsigned long long)dpv_period, (unsigned)pc);
#endif
    if (!(NEO.irq2ctrl & 0x10)) return p1_irq2_late(pc);
#ifdef P1_NHW
    nhw_cyc = nhw_h.frame_at - P1_FRAME_CYCLES + t + 354; p1_irq2_word = 1;
#endif
    p1_irq2_n++;   /* (P2's statistics: src/native/p1_n64.c) */
    return frame(pc, 2);
}
static void irq2_dpv(void) { dpv_ctrl = NEO.irq2ctrl; dpv_period = 2 * ((uint64_t)d_counter + 1); irq2_k = 0; }
#endif
__attribute__((weak)) void p3_sound_cmd(uint8_t cmd) { (void)cmd; }
#if defined GAME_TURFMAST
/* the time of the game's own command and reply accesses (0x803F6: the sound queue, once a step), inside the frame: a
 * song's marks come by its command's cycle and are seen by the read's (up to a frame early with both at the VBlank).
 * The count of its functions (tools/turfmast_long.txt; every step runs the ones before it) gives it: R.ileft is what was
 * left to the VBlank at the instruction's start (tools/native68k.py STAMP). Any other access (the BIOS's): p1_now */
extern uint32_t nat_acc;
static uint64_t snd_now(void) {
    const uint32_t pc = M68K_IPC() & 0xffffff;
    if ((pc != 0x80412u && pc != 0x80434u && pc != 0x80408u) || R.ileft > (int32_t)P1_FRAME_CYCLES) return p1_now;
    const uint64_t t = p1_vb_next - (int64_t)(R.ileft + long_gap) + (nat_acc & 0xffu) - 1;
#ifndef P1_NHW
    static FILE *f; static int o; if (!o++ && getenv("P1_SNDT")) f = fopen(getenv("P1_SNDT"), "w");
    if (f) fprintf(f, "%u %x %u\n", p1_steps, (unsigned)pc, (unsigned)(t % P1_FRAME_CYCLES));
#endif
    return t > p1_now ? t : p1_now;
}
#else
#define snd_now() p1_now
#endif
int p1_reply_rec = -1;
static uint8_t reply_r(void) {
    if (!p1_clock) return p1_reply;
#if defined GAME_TURFMAST
    if (p1_reply_rec >= 0 && M68K_IPC() == 0x80412u) return (uint8_t)p1_reply_rec;
#endif
    uint64_t t = sndp_wait();
    if (t != SNDP_NEVER && t > p1_now) p1_now = t;
    sndp_advance(snd_now());
    return sndp_reply();
}
static void snd_w(uint8_t cmd) {
    if (p1_nsnd < P1_SND_MAX) { p1_snd[p1_nsnd].step = P1_GSTEP(); p1_snd[p1_nsnd].cmd = cmd; p1_nsnd++; }
    if (p1_clock) sndp_latch(snd_now(), cmd);
    p3_sound_cmd(cmd);
}
static void cal_w(uint32_t a, uint16_t d, uint16_t m) {
    if (p1_clock && (m & 0x00ff) && ((a >> 1) & 0x78) == 0x28) upd4990a_write(p1_now, (uint8_t)d);
}
static void syslatch_w(uint32_t a) {   /* hc259 write_a3 bit 5: set_use_cart_audio */
    if (p1_clock && ((a | 1) >> 1 & 7) == 5) sndp_audio_rom(p1_now, ((a | 1) >> 4) & 1);
}
/* ---- the port's own options, not the arcade's (docs/CONTROLES.md, "Barra de energía" and "Disparo automático") ----
 * Pulstar only: the PCs below are 089-p1's. The other games (the #else at its end): the pad as it is, no bar, no pause.
 *
 * Autofire (Z held, p1_in.autoz): at the game's own read of the controls, 0x14C2 (0x300000, player 1) and 0x14E8
 * (0x340000, player 2) in the routine 0x14B8, once a step, the pad's A bit (bit 4) goes pressed, released, pressed...
 * one step each, starting pressed: the shortest press the game sees as one (0xD24A fires on the edge 0x1016A9 bit 4,
 * which needs a step released between two presses) and never long enough to charge (0xCFB4: the charge 0x101696 grows
 * only on a step with A held both then and at the step before, and its shot needs 0x30 of it at the release, 0xD016).
 * A held wins (the bit is A's). The other reads (the BIOS's, 0xC18526..., its menus and START) see A alone: Z does
 * nothing there. */
#if defined P1_NHW && defined N64   /* (the cartridge's log: what the tests read) */
#include <debug.h>
#define P1_LOG(...) debugf(__VA_ARGS__)
#else   /* the host programs: on stderr with P1_PORTLOG set */
#include <stdio.h>
#include <stdlib.h>
#define P1_LOG(...) do { static int on_ = -1; if (on_ < 0) on_ = getenv("P1_PORTLOG") != NULL; if (on_) fprintf(stderr, __VA_ARGS__); } while (0)
#endif
#if defined GAME_PULSTAR
uint8_t p1_autoz_phase[2];   /* the next game read's A bit while Z is held; 0 when Z was not held at the last one */
static uint32_t autoz_reads[2], autoz_presses[2];   /* (the log's: a hold's game reads and the presses they saw) */
static uint8_t joy_read(int p, uint32_t pc) {
    uint8_t j = p1_in.joy[p];
    if (pc != (p ? 0x14e8u : 0x14c2u)) return j;
    if (!(p1_in.autoz >> p & 1) || (j & 0x10)) {
        if (p1_autoz_phase[p]) P1_LOG("KOF AUTOFIRE pad %d: %lu reads, %lu with A pressed, ended at step %u%s\n", p + 1, (unsigned long)autoz_reads[p],
                                      (unsigned long)autoz_presses[p], P1_GSTEP(), (j & 0x10) ? " (A held)" : "");
        p1_autoz_phase[p] = 0; autoz_reads[p] = autoz_presses[p] = 0; return j;
    }
    autoz_reads[p]++;
    uint8_t a = p1_autoz_phase[p] ? (uint8_t)(p1_autoz_phase[p] & 1) : 1;   /* (Z just held: pressed first) */
    p1_autoz_phase[p] = (uint8_t)(2 | (a ^ 1)); autoz_presses[p] += a;
    return (uint8_t)(j | a << 4);
}
/* Energy bar (p1_energy_on, off by default: then nat_port_hook always returns 0 and the game is the arcade's). The
 * ship's alive state 0xCAF4 kills it at 0xCCA4 on a hit (0xCB6E: bit 0 of its byte +3, set by what touched it,
 * 0x46E0...) or on the terrain (0xCB78: 0x53D4); it checks neither while 0x1016AD, the invulnerability with the blink
 * (0xCB36-0xCB5A: +35 the step's parity, the count down by one a step), is not 0, which the respawn sets to 0xE0
 * (0xCAD0). A hit that would kill takes 15 of 100 instead, while more than 15 is left: 0x1016AD = 178 (3 s at the
 * 59.185 steps a second of the game; the game's own blink and count do the rest) and the alive state goes on at 0xCB7C,
 * as on a step with no hit; with 15 or less the energy goes to 0 and the game's own death runs. Full (100) at the next
 * ship (0xCA26, state 0) after a death that took the energy or after a game start or continue (0x974, the start's
 * lives and stage, called by each start: 0x914, 0x948, 0x3B8E2...). Not in the demo (0x101AB0 not 0). */
uint8_t p1_energy_on, p1_energy = 100, p1_energy_refill = 1;
uint32_t p1_energy_absorbed, p1_energy_deaths;   /* (counts for the tests) */
static unsigned inv_step, inv_on;   /* (the log's: the step of the last hit taken, its invulnerability not over yet) */
/* at each step's VBlank (the playable cartridge, p1_n64.c play_vblank): the log's end of an invulnerability */
void p1_energy_step(void) {
    if (!inv_on || NEO.ram[0x16ad]) return;
    unsigned step = P1_GSTEP();
    P1_LOG("KOF ENERGY invulnerable until step %u: %u steps after the hit\n", step, (step - inv_step) & 0xffffu);
    inv_on = 0;
}
/* The port's pause (docs/CONTROLES.md, "Pausa con START"; an added function, not the arcade's): at a step's VBlank,
 * before the BIOS's handler reads the ports, a START press that begins on the pad of the player in turn (0x101736)
 * while playing pauses the whole machine there: no 68000 step runs until the next press of that START (p1_n64.c
 * play_vblank and kof_main.c kof_p1_pause; tools/recomp/p1boot.c on the host). Playing, from the game's state: that
 * player's BIOS status 0x10FDB6 + player = 1 (2 continue, 3 game over, 0 title and attract), and the guards of the
 * game's own pause in its stage loop (0x2A46-0x2A7E) clear: 0x101AB3 (the stage clear, set at 0xD7AE / 0x2E1C6),
 * 0x101A11 (set at 0x2B14 / 0x1030E: the break of 0x2AC2), 0x101AB0 (the game's autopilot: the attract demo 0x81E,
 * the how-to-play demo 0x3B5A4 and 0x3E4AA; the stage select and the openings run under it) and 0x101A12 (the
 * ship's death, set at 0xCCAA, cleared by the next ship at 0x36404). Not its two others: the loop's own task running
 * (0x101054, which the first life of stage 1 runs without) and 0x1016AD = 0 (0x2A82: the respawn's blink). Both
 * presses are kept from the BIOS (0x380000 below) until released: the game sees
 * neither, so the steps after the pause are those that would have run without it. */
uint8_t p1_pause_mask;              /* START bits kept from the BIOS: a pause's press, until released */
static uint8_t pz_prev;             /* START at the last step boundary */
uint32_t p1_pauses;                 /* (the log's) */
static int pz_edge(uint8_t start, uint8_t *bit) {
    uint8_t b = (uint8_t)(NEO.ram[0x1736] ? 2 : 1);
    int e = (start & b) && !(pz_prev & b);
    pz_prev = start; p1_pause_mask &= start; *bit = b;
    return e;
}
int p1_pause_begin(uint8_t start) {
    uint8_t b; int p = NEO.ram[0x1736] ? 1 : 0;
    if (!pz_edge(start, &b) || NEO.ram[0xfdb6 + p] != 1 || NEO.ram[0x1ab0] || NEO.ram[0x1ab3] || NEO.ram[0x1a11] || NEO.ram[0x1a12]) return 0;
    p1_pause_mask |= b; p1_pauses++;
    P1_LOG("KOF PAUSE on at VBlank %u step %u (player %d, 0x1016AD %u)\n", (unsigned)p1_steps, P1_GSTEP(), p + 1, NEO.ram[0x16ad]);
    return 1;
}
int p1_pause_end(uint8_t start) {
    uint8_t b;
    if (!pz_edge(start, &b)) return 0;
    p1_pause_mask |= b;
    P1_LOG("KOF PAUSE off at VBlank %u\n", (unsigned)p1_steps);
    return 1;
}
int nat_port_hook(uint32_t pc) {
    if (!p1_energy_on) return 0;
    if (pc == 0x974u) { p1_energy_refill = 1; return 0; }
    if (pc == 0xca26u) {
        if (p1_energy_refill) { p1_energy = 100; p1_energy_refill = 0; P1_LOG("KOF ENERGY full: a new ship (player %u)\n", NEO.ram[0x1736] + 1u); }
        return 0;
    }
    /* 0xcca4 */
    if (NEO.ram[0x1ab0]) return 0;
    unsigned step = P1_GSTEP();
    if (p1_energy > 15) {
        p1_energy = (uint8_t)(p1_energy - 15); NEO.ram[0x16ad] = 178; p1_energy_absorbed++; inv_step = step; inv_on = 1;
        P1_LOG("KOF ENERGY hit at step %u: %u left, 178 steps invulnerable (player %u)\n", step, p1_energy, NEO.ram[0x1736] + 1u);
        return 1;
    }
    p1_energy = 0; p1_energy_refill = 1; p1_energy_deaths++;
    P1_LOG("KOF ENERGY hit at step %u: empty, the game's death (player %u)\n", step, NEO.ram[0x1736] + 1u);
    return 0;
}
#else
uint8_t p1_energy_on, p1_energy, p1_energy_refill, p1_pause_mask;
uint32_t p1_energy_absorbed, p1_energy_deaths, p1_pauses;
static uint8_t joy_read(int p, uint32_t pc) { (void)pc; return p1_in.joy[p]; }
void p1_energy_step(void) { }
#if defined GAME_TURFMAST
/* The port's pause (docs/CONTROLES.md, "Pausa con START (port)": an added function, not the arcade's), at a step's
 * VBlank before the BIOS's handler reads the ports: a START press that begins on a player's pad while that player
 * plays a hole freezes the machine (p1_n64.c play_vblank, kof_main.c kof_p1_pause) until the next press of the same
 * START. A hole: bit 4 of 0x10EBBE (0x15 set at 0x582F0 / 0x5847A when a hole starts, 0x05 at its result and in every
 * other scene) and, since it rose, a rise of 0x102EA6 (0xFF from the first aim; it is 0 in the hole's presentation).
 * The player: BIOS status 0x10FDB6 + player = 1. So the START of a player who joins (status 0) reaches the BIOS.
 * Both presses are kept from the BIOS (0x380000) until released. */
static uint8_t pz_prev, tz_hole, tz_ea6, tz_bit;
/* the game's pause (0xD8EA) sends the effect 0x102E as it begins and as it ends: the port's too
 * (src/audio/turf_sound.c, linked in the cartridge with sound only: weak) */
extern void tf_sound_effect(uint16_t word) __attribute__((weak));
static void tz_sound(void) { if (tf_sound_effect) tf_sound_effect(0x102E); }
static void tz_track(void) {   /* the latch, once per step (the steps the pause does not run do not count) */
    if (!(NEO.ram[0xebbe] & 0x10)) tz_hole = 0;
    else if (NEO.ram[0x2ea6] && !tz_ea6) tz_hole = 1;
    tz_ea6 = NEO.ram[0x2ea6];
}
extern const uint8_t kof_replay_on __attribute__((weak));   /* (src/kof_main.c, make KOF_REPLAY: no port pause, the
                                                                 * capture's START presses are the arcade's, e.g. round_18's) */
int p1_pause_begin(uint8_t start) {
    tz_track();
    uint8_t e = start & (uint8_t)~pz_prev & 3; pz_prev = start; p1_pause_mask &= start;
    if (!e || !tz_hole || &kof_replay_on) return 0;
    for (int p = 0; p < 2; p++)
        if ((e >> p & 1) && NEO.ram[0xfdb6 + p] == 1) {
            tz_bit = (uint8_t)(1 << p); p1_pause_mask |= tz_bit; p1_pauses++; tz_sound();
            P1_LOG("KOF PAUSE on at VBlank %u (player %d, stroke %u)\n", (unsigned)p1_steps, p + 1, NEO.ram[0x7006]);
            return 1;
        }
    return 0;
}
int p1_pause_end(uint8_t start) {
    uint8_t e = start & (uint8_t)~pz_prev & tz_bit; pz_prev = start; p1_pause_mask &= start;
    if (!e) return 0;
    p1_pause_mask |= tz_bit; tz_sound();
    P1_LOG("KOF PAUSE off at VBlank %u\n", (unsigned)p1_steps);
    return 1;
}
#else
int p1_pause_begin(uint8_t start) { (void)start; return 0; }
int p1_pause_end(uint8_t start) { (void)start; return 1; }
#endif
int nat_port_hook(uint32_t pc) { (void)pc; return 0; }
#endif

/* the cabinet's ports (nhw.c nhw_port_word) */
static uint16_t port_word(uint32_t addr) {
    uint32_t pc = M68K_IPC();
    if (p1_port_hook) p1_port_hook(pc);
    switch (addr) {
    case 0x300000: return (uint16_t)((uint8_t)~joy_read(0, pc) << 8 | (uint8_t)~p1_in.dsw);
    case 0x300080: return (uint16_t)(0xff00 | (p1_in.test ? 0 : 0x80));
    case 0x340000: return (uint16_t)((uint8_t)~joy_read(1, pc) << 8 | 0xff);
    case 0x380000: {
        /* START and SELECT, low active: bit 0 P1 START, 1 P1 SELECT, 2 P2 START, 3 P2 SELECT (the MVS: SELECT never
         * pressed); a pause's press of START is not seen (p1_pause_mask) */
        unsigned st = p1_in.start & (uint8_t)~p1_pause_mask;
        unsigned sel = 0xf & ~((st & 1) | (st & 2) << 1);
        return (uint16_t)(0x8000 | 0x7000 | sel << 8 | 0xff);
    }
    case 0x320000:
        return (uint16_t)(0x18 | ((p1_in.coin & 1) ? 0 : 1) | ((p1_in.coin & 2) ? 0 : 2) | (p1_in.service ? 0 : 4));
    }
    return 0xffff;
}
#ifdef P1_NHW
static uint16_t ports_r16(uint32_t a) {   /* 0x300000-0x35ffff and 0x380000-0x39ffff (as the host's read16) */
    if (a < 0x320000) return port_word((a & 0x80) ? 0x300080 : 0x300000);
    if (a < 0x340000) return (uint16_t)(reply_r() << 8 | (port_word(0x320000) & 0x3f) | p1_tp());
    if (a < 0x360000) return port_word(0x340000);
    return port_word(0x380000);
}
#define P1_PORTS(a) ((a) >= 0x300000 && (a) < 0x3a0000 && ((a) < 0x360000 || (a) >= 0x380000))
#define P1_LSPC(a) (((a) & 0xfe0000u) == 0x3c0000u)
uint8_t mr8(uint32_t a) {
    a &= 0xffffff;
    if ((a >> 20) == 1) return NEO.ram[a & 0xffff];
    if (P1_PORTS(a)) { uint16_t w = (a & 1) && a >= 0x320000 && a < 0x340000 ? (uint16_t)((port_word(0x320000) & 0x3f) | p1_tp()) : ports_r16(a & ~1u); return (a & 1) ? (uint8_t)w : (uint8_t)(w >> 8); }
    if (P1_LSPC(a) && (a & 1)) { unmod(a); return 0; }
    return nhw_r8(a);
}
uint16_t mr16(uint32_t a) {
    a &= 0xfffffe;
    if ((a >> 20) == 1) return (uint16_t)(NEO.ram[a & 0xffff] << 8 | NEO.ram[(a & 0xffff) + 1]);
    if (P1_PORTS(a)) return ports_r16(a);
    return nhw_r16(a);
}
uint32_t mr32(uint32_t a) { uint32_t h = mr16(a); return h << 16 | mr16(a + 2); }
/* writes that stay here: the sound command (listed), the calendar (its bits are not read), the LSPC mode (no log
 * entry: kof_main.c's picture takes the frame-end mode, NEO.snap_aa_*) and the IRQ2 counter and acknowledge (no
 * scheduler); 1: done */
static int own_w(uint32_t a, uint16_t d, int hi) {
    if (a >= 0x300000 && a < 0x320000) { kick_at = p1_now; KICK_POLL(); return 1; }   /* the watchdog */
    if (a >= 0x320000 && a < 0x340000) {
        if (hi) snd_w((uint8_t)(d >> 8));
        return 1;
    }
    if (a >= 0x380000 && a < 0x3a0000) { cal_w(a, d, hi ? 0xffff : 0x00ff); return 1; }
    if (P1_LSPC(a) && ((a >> 1) & 7) >= 3) {
        if (((a >> 1) & 7) == 3 && hi) { NEO.aa_speed = (uint8_t)(d >> 8); NEO.aa_disabled = (d & 8) != 0; NEO.irq2ctrl = d & 0xf0; }
        counter_w(a, d);
        return 1;
    }
    return 0;
}
void mw8(uint32_t a, uint8_t v) {
    a &= 0xffffff;
    if ((a >> 20) == 1) { NEO.ram[a & 0xffff] = v; return; }
    if (P1_LSPC(a) && !(a & 1)) { if (!own_w(a & ~1u, (uint16_t)(v << 8 | v), 1)) nhw_w16(a & ~1u, (uint16_t)(v << 8 | v)); return; }   /* (an even byte: both lanes, as the host's) */
    if (P1_LSPC(a)) return;
    if (own_w(a & ~1u, (uint16_t)(v << 8 | v), !(a & 1))) return;
    if (a >= 0x3a0000 && a < 0x3c0000) syslatch_w(a);
    nhw_w8(a, v);
}
void mw16(uint32_t a, uint16_t v) {
    a &= 0xfffffe;
    if ((a >> 20) == 1) { NEO.ram[a & 0xffff] = (uint8_t)(v >> 8); NEO.ram[(a & 0xffff) + 1] = (uint8_t)v; return; }
    /* the VRAM ports and the palette: nhw.h's writers, as src/native/native_rt.h nat_w16_hot has them in the product */
    uint32_t m = a & 0xfe000eu;
#if defined GAME_TURFMAST
    irq2_access();
    if (irq2_in) {   /* (IRQ2's: each at its line; one after the VBlank's start, as after the last line, not into the next frame) */
        nhw_cyc = nhw_h.frame_at - P1_FRAME_CYCLES + (uint64_t)irq2_now();
        if (nhw_cyc >= nhw_h.frame_at) nhw_cyc = nhw_h.frame_at - 1;
    }
#endif
    if (m == 0x3c0002u) { nhw_vram_data_w(v, nhw_cyc); return; }
    if (m == 0x3c0000u) { nhw_vram_addr_w(v); return; }
    if (m == 0x3c0004u) { nhw_vram_mod_w(v); return; }
    if ((a & 0xc00000u) == 0x400000u) { nhw_pal_w(a, v, nhw_cyc); nhw_cyc += 4 * p1_irq2_word; return; }
    if (own_w(a, v, 1)) return;
    if (a >= 0x3a0000 && a < 0x3c0000) syslatch_w(a);
    nhw_w16(a, v);
}
void mw32(uint32_t a, uint32_t v) { mw16(a, (uint16_t)(v >> 16)); mw16(a + 2, (uint16_t)v); }
#else
void (*p1_irq2_whook)(int64_t t, uint32_t addr, uint16_t d);   /* (the host's checks: IRQ2's VRAM writes, their cycle in the frame) */
/* neogeo_v.cpp get_video_control: the line is a time; P1 gives the VBlank's (line 240, 0x1f0 with v_counter's 0x100):
 * the game tests only bit 3, which the formula keeps 0 at any line (docs/P1_SIN_MAQUINA.md) */
static uint16_t video_control(void) { return (uint16_t)(0x1f0u << 7 | (NEO.aa_counter & 7)); }
static uint16_t read16(uint32_t a, uint16_t m) {
    a &= 0xfffffe;
    const uint8_t *p = 0;
    if (a < 0x80) p = (NEO.latch & 2) ? NEO.rom + a : NEO.bios + a;
    else if (a < 0x100000) p = NEO.rom + a;
    else if (a < 0x200000) p = NEO.ram + (a & 0xffff);
    else if (a < 0x300000) p = NEO.rom + NEO.bank_base + (a & 0xfffff);
    else if (a >= 0xc00000 && a < 0xd00000) p = NEO.bios + (a & 0x1ffff);
    if (p) return (uint16_t)(p[0] << 8 | p[1]);
    if (a >= 0xd00000 && a < 0xe00000) return (uint16_t)(NEO.sram[a & 0xffff] << 8 | NEO.sram[(a & 0xffff) + 1]);
    if (a >= 0x400000 && a < 0x800000) return NEO.pal[((NEO.latch & 0x80) ? 0x1000 : 0) + ((a & 0x1fff) >> 1)];
    if (a >= 0x3c0000 && a < 0x3e0000) {
        if (m == 0x00ff) { unmod(a); return 0; }
        switch ((a >> 1) & 3) {
        case 0: case 1: if (v_off >= 0x8600) { unmod(a); return 0; } return NEO.vram[v_off];
        case 2: return v_mod;
        default: return video_control();
        }
    }
    if (a >= 0x300000 && a < 0x3a0000 && (a < 0x360000 || a >= 0x380000)) {
        if (a < 0x320000) return port_word((a & 0x80) ? 0x300080 : 0x300000);
        /* the reply latch (the game does not read it in play: docs/P1_SIN_MAQUINA.md) and the uPD4990A's TP and
         * DATA OUT bits, which are times: 0 (they go only to the backup RAM, 0xd00021-0xd00022) */
        if (a < 0x340000) return (uint16_t)(((m & 0xff00) ? reply_r() : p1_reply) << 8 | (port_word(0x320000) & 0x3f) | ((m & 0x00ff) ? p1_tp() : 0));
        if (a < 0x360000) return port_word(0x340000);
        return port_word(0x380000);
    }
    return p1_open_bus(a);
}
#ifdef P1_CYCPROF   /* P1_IOLOG=FROM:TO (VBlanks): "IOW a d cycle" of the writes past the RAM, as a capture's debug.log has them */
static void io_log(uint32_t a, uint16_t d) {
    static uint32_t lo, hi; static int once; if (!once++ && getenv("P1_IOLOG")) sscanf(getenv("P1_IOLOG"), "%u:%u", &lo, &hi);
    if (p1_steps < lo || p1_steps >= hi) return;
    const int64_t t = irq2_in ? irq2_now() : (int64_t)P1_FRAME_CYCLES - R.ileft - long_gap + irq2_acc;
    fprintf(stderr, "IOW %u %06x %x %lld\n", p1_steps, (unsigned)a, d, (long long)(p1_vb_next - P1_FRAME_CYCLES) + t);
}
#endif
static void write16(uint32_t a, uint16_t d, uint16_t m) {
    a &= 0xfffffe;
#ifdef P1_CYCPROF
    if ((a >> 20) == 3) io_log(a, d);
#endif
    if (a >= 0x100000 && a < 0x200000) {
        uint8_t *p = NEO.ram + (a & 0xffff);
        if (m & 0xff00) p[0] = (uint8_t)(d >> 8);
        if (m & 0x00ff) p[1] = (uint8_t)d;
        return;
    }
    if (a >= 0xd00000 && a < 0xe00000) {
        if (!(NEO.latch & 0x40)) return;
        uint8_t *p = NEO.sram + (a & 0xffff);
        if ((a & 0xffff) - NEO.slot_lo < NEO.slot_hi - NEO.slot_lo) NEO.sram_slot_w = 1;   /* (the save, src/kof_save_watch.h: as nhw.c's) */
        if (m & 0xff00) p[0] = (uint8_t)(d >> 8);
        if (m & 0x00ff) p[1] = (uint8_t)d;
        return;
    }
    if (a >= 0x400000 && a < 0x800000) {
        unsigned b = ((NEO.latch & 0x80) ? 0x1000u : 0u) + ((a & 0x1fff) >> 1);
        NEO.pal[b] = d; NEO.dirty_pal[b >> 6] = 1;
        return;
    }
    if (a >= 0x3c0000 && a < 0x3e0000) {
        if (m == 0x00ff) return;
        if (m == 0xff00) d = (uint16_t)((d & 0xff00) | (d >> 8));
        switch ((a >> 1) & 7) {
        case 0: v_off = (d & 0x8000) ? (uint16_t)(d & 0x87ff) : d; break;
        case 1:
#if defined GAME_TURFMAST
            if (irq2_in && p1_irq2_whook) p1_irq2_whook(irq2_now(), v_off, d);
#endif
            NEO.vram[v_off] = d; NEO.dirty_vram[(v_off >> 3) >> 5] |= 1u << ((v_off >> 3) & 31);
            v_off = (uint16_t)((v_off & 0x8000) | ((v_off + v_mod) & 0x7fff));
            break;
        case 2: v_mod = d; break;
        case 3: NEO.aa_speed = (uint8_t)(d >> 8); NEO.aa_disabled = (d & 8) != 0; NEO.irq2ctrl = d & 0xf0; break;
        default: counter_w(a, d); break;   /* the IRQ2 counter (P2's timer below) and the acknowledge */
        }
        return;
    }
    if (a >= 0x3a0000 && a < 0x3c0000) {   /* hc259 write_a3: bit (a>>1)&7, value (a>>4)&1 */
        if (m & 0x00ff) { unsigned bit = ((a | 1) >> 1) & 7, val = ((a | 1) >> 4) & 1;
            NEO.latch = (uint8_t)((NEO.latch & ~(1u << bit)) | (val << bit)); syslatch_w(a); }
        return;
    }
    if (a >= 0x300000 && a < 0x320000) { kick_at = p1_now; return; }   /* the watchdog */
    if (a >= 0x320000 && a < 0x340000) {         /* the sound command */
        if (m & 0xff00) snd_w((uint8_t)(d >> 8));
        return;
    }
    if (a >= 0x380000 && a < 0x3a0000) {   /* io_control: the uPD4990A at offset 0x28 (P2; P1: its bits are not read) */
        cal_w(a, d, m);
        return;
    }
    if (a >= 0x2ffff0 && a < 0x300000) { NEO.bank_base = neo_bank_base_of(d); return; }
    if (a >= 0x200000 && a < 0x300000) return;
    unmod(0x800000u | a);
}
uint8_t mr8(uint32_t a) { a &= 0xffffff; uint16_t w = read16(a, (a & 1) ? 0x00ff : 0xff00); return (a & 1) ? (uint8_t)w : (uint8_t)(w >> 8); }
uint16_t mr16(uint32_t a) { return read16(a, 0xffff); }
uint32_t mr32(uint32_t a) { uint32_t h = mr16(a); return h << 16 | mr16(a + 2); }
void mw8(uint32_t a, uint8_t v) { a &= 0xffffff; write16(a, (uint16_t)(v << 8 | v), (a & 1) ? 0x00ff : 0xff00); }
void mw16(uint32_t a, uint16_t v) {
#ifdef GAME_TURFMAST
    irq2_access();
#endif
    write16(a, v, 0xffff);
}
void mw32(uint32_t a, uint32_t v) { mw16(a, (uint16_t)(v >> 16)); mw16(a + 2, (uint16_t)v); }

#endif
/* the frame as the 68000 stacks it for an autovectored interrupt of level lvl at pc; the handler's address */
static uint32_t frame(uint32_t pc, int lvl) {
    uint32_t old = get_sr();
    set_sr((old & 0x1f) | 0x2000 | (uint32_t)lvl << 8);
    push32(pc); push16((uint16_t)old);
    return mr32((24u + (uint32_t)lvl) * 4) & 0xffffff;
}
uint32_t p1_repeat, p1_in_irq; static int again;
#ifdef P1_CYCPROF
/* the host's count of every step (tools/turf_long.sh): P1_CYCOUT=FILE, "VBlank cycles pc" and, from P1_CYCMIN cycles on,
 * " entry:cycles" of its functions */
uint32_t p1_cyc, p1_fcyc[1 << 20], p1_ftop, p1_fst[1 << 20]; extern uint32_t p1_nlong;
void p1_cyc_step(uint32_t pc) {
    static FILE *f; static uint32_t lim; if (!f) { f = fopen(getenv("P1_CYCOUT"), "w"); lim = getenv("P1_CYCMIN") ? (uint32_t)atoi(getenv("P1_CYCMIN")) : ~0u; }
    fprintf(f, "%u %u %x", p1_steps, p1_cyc, (unsigned)pc);
    static uint32_t nl; const int in = p1_nlong != nl; nl = p1_nlong;   /* (a step of more than one VBlank: its functions) */
    if (in || p1_cyc >= lim) for (uint32_t k = 0; k < p1_ftop; k++) { const uint32_t i = p1_fst[k]; fprintf(f, " %x:%u", (i & 0x7ffff) << 1 | (i >> 19) * 0xc00000, p1_fcyc[i]); }
    fputc('\n', f); while (p1_ftop) p1_fcyc[p1_fst[--p1_ftop]] = 0; p1_cyc = 0;
}
#endif
void p1_irq_end(void) { p1_in_irq = 0; }
int p1_again(void) { if (!p1_repeat) return 0; p1_repeat--; again = 1; return 1; }
uint32_t p1_vblank(uint32_t pc) {
    if (!again) {
        p1_steps++;
        if (p1_vb_next > p1_now) p1_now = p1_vb_next;
        p1_vb_next = (p1_now / P1_FRAME_CYCLES + 1) * P1_FRAME_CYCLES;
        irq2_dpv();   /* (the DPV comes before the IRQ1 handler's writes: the control and period of the step before) */
    }
#ifdef P1_NHW
    /* the frame's end (nhw.c frames_end: kof_main.c frame_cb draws it), then the time of the IRQ1, 90 cycles past it
     * (chain_play_s1's); every access of the step is at that time: before the first line */
    if (!again) { p1_irq2_word = 0; nhw_cyc = nhw_h.frame_at + 90; (void)nhw_r16(0x300000); }
#endif
    /* neosprite auto_animation_timer_callback, once per frame */
    if (NEO.aa_frame == 0) { NEO.aa_frame = NEO.aa_speed; NEO.aa_counter++; } else NEO.aa_frame--;
    if ((R.sys & 0x0700) >= 0x0100) P1_FAIL("wait at %06X with the interrupt mask %u\n", (unsigned)pc, (unsigned)((R.sys >> 8) & 7));
    uint32_t v = frame(pc, 1);
    p1_in_irq = 1;
    if (p1_vblank_hook && !again) p1_vblank_hook(p1_steps);
    again = 0;
    return v;
}
#ifdef GAME_TURFMAST
/* A step that takes more than one VBlank (docs/TURFMAST_NATIVO.md, "Los pasos largos"): the cycles left to the next one
 * when IRQ1's handler starts, at the game's wait 0xD59C (a step starts) or inside a step (native_rt.h nat_p1_long; left <=
 * 0: the cycles past the VBlank at which the instruction ended). The exception: 44 cycles, 6 and the wait for the E
 * clock, as p1_irq2_late's. The BIOS's wait 0xC18714 (its SYSTEM_RETURN, at a coin or a game's end) starts a step too, once
 * the game has come to its own; any other wait: no count */
int p1_inlong; uint32_t p1_nlong;
/* IRQ2 inside such a step (a course's load ends with the timer armed): its firings come before the VBlank in the count,
 * each handler's cycles off it; long_gap: from the next of them to the VBlank. Those of the step's first frame, taken
 * at its end (p1_irq2_late), only their cycles */
/* long_arm: a step that starts with IRQ2 running (the raster scenes) has its handlers taken at the wait after it, as every
 * such step; but one so long that with their cycles (the frame before's, the same firings) it can pass the VBlank takes
 * them inside from that count on */
static int long_arm; static int32_t long_was; static int64_t late_end;   /* (late_end: of the handler before, in this frame) */
static int32_t long_next(int32_t left) {
    long_gap = long_step && irq2_at < P1_FRAME_CYCLES ? (int32_t)(P1_FRAME_CYCLES - irq2_at) : 0;
    if (long_gap > left && left > 0) long_gap = left;
    return left - long_gap;
}
int32_t p1_long_rearm(int32_t left) { p1_rearm = 0; return long_next(left + long_gap); }
uint32_t p1_long_irq2(int32_t *left, uint32_t pc) {   /* the firing due, its handler; 0: none (*left: the count, <= 0 the VBlank) */
    if (long_arm) { long_arm = 0; long_step = 1; *left = long_next(*left + long_gap); }
    while (*left <= 0 && long_gap > 0) {
        /* (the firing's own time, not the check point's; the handler's cycles then come off the step's count) */
        const int64_t t = irq2_at, b = t + 4 > late_end ? t + 4 : late_end; const uint64_t c = p1_vb_next - P1_FRAME_CYCLES + (uint64_t)b;
        irq2_at = (NEO.irq2ctrl & 0x80) && d_counter != 0xffffffffu ? t + irq2_period() : IRQ2_OFF;
        if (!(NEO.irq2ctrl & 0x10)) { *left = long_next(*left + long_gap); continue; }
        late_b = b; long_was = *left + long_gap; irq2_in = 1; irq2_t0 = b + 50 + (int64_t)((15 - c % 10) % 10); p1_hcyc = 0; R.ileft = 0; p1_irq2_n++;
        return frame(pc, 2);
    }
    return 0;
}
int32_t p1_long_irq2_end(void) { irq2_in = 0; late_end = irq2_t0 + p1_hcyc; return long_next(long_was - (int32_t)(irq2_t0 + p1_hcyc - late_b)); }
int32_t p1_long_left(int32_t left, uint32_t pc) {
    const int in = p1_inlong; p1_inlong = 0; if (in) left -= late_cyc;
    const int32_t raster = in ? 0 : late_cyc;
    late_cyc = 0; late_end = 0; long_step = in; long_gap = 0; long_arm = 0;
    static int game; game |= pc == 0xd5a2;
    if (!in && !(game && (pc == 0xd5a2 || pc == 0xc18714))) return 0x3fffffff;
    const int32_t b = in ? -left : 4;
    p1_nlong += (uint32_t)in;
#ifndef N64
    if (getenv("P1_LONGLOG")) fprintf(stderr, "LONG %u in %d left %d pc %06x irq2 %u ctrl %02x\n", p1_steps, in, left, (unsigned)pc, p1_irq2_n, NEO.irq2ctrl);
#endif
    left = (int32_t)P1_FRAME_CYCLES - b - 50 - (int32_t)((15 - (p1_vb_next - P1_FRAME_CYCLES + (uint64_t)b) % 10) % 10);
    if (raster) { long_arm = 1; long_gap = raster; return left - raster; }
    return long_next(left);
}
#endif
uint32_t p1_irq2(uint32_t pc) {
    if (p1_clock || p1_timer || !(NEO.irq2ctrl & 0x10)) return 0;   /* (P2: p1_irq2_late) */
    return frame(pc, 2);
}
#ifndef P1_NHW
int p1_state_load(const char *path, p1_state_t *st) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    int ok = fread(st, sizeof *st, 1, f) == 1 && !memcmp(st->magic, "P1STATE1", 8);
    fclose(f);
    if (!ok) return 0;
    memset(&R, 0, sizeof R);
    for (int i = 0; i < 8; i++) { R.d[i] = st->d[i]; R.a[i] = st->a[i]; }
    R.other_sp = st->other_sp; R.sys = st->sr & 0xa700; set_ccr(st->sr & 0x1f);
    memcpy(NEO.ram, st->ram, sizeof NEO.ram); memcpy(NEO.sram, st->sram, sizeof NEO.sram);
    memcpy(NEO.vram, st->vram, sizeof NEO.vram); memcpy(NEO.pal, st->pal, sizeof NEO.pal);
    v_off = st->vram_off; v_mod = st->vram_mod;
    NEO.aa_speed = st->aa_speed; NEO.aa_disabled = st->aa_disabled; NEO.aa_counter = st->aa_counter; NEO.aa_frame = st->aa_frame;
    NEO.latch = st->latch; NEO.irq2ctrl = st->irq2ctrl; NEO.bank_base = st->bank_base; p1_reply = st->reply;
#if defined GAME_TURFMAST
    p1_irq2_set(st->irq2_count, st->irq2_next, st->cyc);
#endif
    return 1;
}
/* the machine at an IRQ1 handler's entry (p1_vblank_hook), as src/native/p1state.c writes the exact run's */
void p1_state_save(const char *path, uint64_t cyc) {
    static p1_state_t st;
    memset(&st, 0, sizeof st); memcpy(st.magic, "P1STATE1", 8);
    for (int i = 0; i < 8; i++) { st.d[i] = R.d[i]; st.a[i] = R.a[i]; }
    st.other_sp = R.other_sp; st.sr = get_sr(); st.cyc = cyc;
    memcpy(st.ram, NEO.ram, sizeof st.ram); memcpy(st.sram, NEO.sram, sizeof st.sram);
    memcpy(st.vram, NEO.vram, sizeof st.vram); memcpy(st.pal, NEO.pal, sizeof st.pal);
    st.vram_off = v_off; st.vram_mod = v_mod;
    st.aa_speed = NEO.aa_speed; st.aa_disabled = NEO.aa_disabled; st.aa_counter = NEO.aa_counter; st.aa_frame = NEO.aa_frame;
    st.latch = NEO.latch; st.irq2ctrl = NEO.irq2ctrl; st.bank_base = NEO.bank_base; st.reply = p1_clock ? sndp_reply() : p1_reply;
#if defined GAME_TURFMAST
    p1_irq2_get(&st.irq2_count, &st.irq2_next);
#endif
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(&st, sizeof st, 1, f) != 1) { perror(path); exit(2); }
    fclose(f);
}
#endif
