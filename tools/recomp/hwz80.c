/* The live sound side for tools/recomp/hwchain.c (HWCHAIN_Z80): the Z80 and
 * the YM2610 from power-on, run by the scheduler (src/neo/neo_sched.c,
 * sched_z80) as MAME 0.264 runs them.
 *
 * The Z80 is MAME's core (src/z80/z80_core.h, lane C's mechanical port of
 * z80.cpp) run by a translation of z80_device::execute_run: an
 * interpreter, so that the BIOS sound ROM (sm1), which runs from power-on
 * until the 68000 switches to the cartridge's (hc259 bit 5,
 * set_use_cart_audio), runs too; src/audio/snd_cpu.c (the recompiled m1)
 * is the N64's. The YM2610 is lane C's model (src/audio/ym2610.c). The
 * glue is neogeo.cpp's audio_map / audio_io_map as snd_cpu.c has it, with
 * MAME's synchronize()s through the scheduler:
 *   - 68000 sound command: the latch is written when its zero-delay timer
 *     fires (NEO.sound_latch_sync);
 *   - out ($0C) (soundlatch2): the reply the 68000 reads is written when
 *     the Z80's zero-delay timer fires; the Z80 stops after that
 *     instruction (abort_timeslice);
 *   - YM2610 mode register (0x27) write: ym_generic_device's
 *     ymfm_sync_mode_write, a synchronize: the Z80 stops after the
 *     instruction (the model applies the write at once: the Z80 runs
 *     nothing in between);
 *   - YM2610 timers: scheduler timers (sched_z80.next_timer / fire_timer).
 * Not modelled (counted in hwz80_unmodelled): ymfm_sync_check_interrupts
 * from a CPU (a synchronize when a status change comes from a Z80 access).
 */
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "../../src/neo/neo_sched.h"
#include "../../src/audio/ym2610.h"
#include "hwz80.h"

static const uint8_t *z_sm1, *z_m1;
/* neogeo.cpp audio_cpu_banking_init: bank address & (the audiocpu region less its 64 KB - 1) & 0x3ffff, the m1's
 * size - 1 (kof98's 256 KB m1: 0x3ffff; pulstar's 128 KB 089-m1: 0x1ffff) */
uint32_t hwz80_m1_mask = 0x3ffff;
static uint8_t z_ram[0x800];
const uint8_t *hwz80_ram(void) { return z_ram; }   /* F800-FFFF, for tools/recomp/z80ymlog.c */
static uint32_t z_bank[4];
static const uint16_t winbase[4] = {0xf000, 0xe000, 0xc000, 0x8000};
static int z_cart;                        /* audio_main: 0 sm1, 1 m1 */
static ym2610_t ym;
static uint64_t ym_gen;
static uint64_t z_cyc;                    /* cycles of the local time at the start of the run */
static int z_budget;
static uint8_t latch, latch_written, nmi_enabled, nmi_line, reply_z80;
uint8_t hwz80_reply;                      /* soundlatch2 as the 68000 sees it */
uint32_t hwz80_unmodelled;
uint64_t hwz80_trace_lo, hwz80_trace_hi; int hwz80_trace_pcs;
void (*hwz80_io)(int write, uint16_t port, uint8_t v, uint64_t cycle);
void (*hwz80_int)(char kind, uint64_t cycle);
static void z_on_int(char kind);
#define Z80_ON_INT(kind) z_on_int(kind)
#include "../../src/z80/z80_rt.h"

static uint64_t cyc_now(void) { return z_cyc + (uint64_t)(z_budget - m_icount); }
static void z_on_int(char kind) { if (hwz80_int) hwz80_int(kind, cyc_now()); }
/* the Z80's local time: cycles * 250000000000 as = cycles * (3 * APC + 1) */
static sched_time_t z_time(uint64_t z) {
    sched_time_t t = {3 * z + z / SCHED_APC, z % SCHED_APC};
    return t;
}
static void ym_sync(uint64_t clk) {
    int32_t o[3];
    for (uint64_t due = ym2610_samples_due(clk); ym_gen < due; ym_gen++) ym2610_generate(&ym, o);
    ym.now = clk;
}
/* the NMI through audionmi's and the NMI input's synchronize() timers, as src/audio/snd_cpu.c (mg_update) */
static uint8_t mg_state = 3;
static void nmi_input(uint32_t state) {
    if (!nmi_line && state) m_nmi_pending = 1;
    nmi_line = (uint8_t)state;
}
static void mg_update(uint32_t param) {
    uint32_t b = param >> 1, v = param & 1;
    if (((mg_state >> b) & 1) == v) return;
    mg_state ^= (uint8_t)(1 << b);
    sched_z80_sync(sched_zero_time(), nmi_input, mg_state == 3);
}
static u8 z80_read(u16 a) {
    if (a < 0x8000) return (z_cart ? z_m1 : z_sm1)[a];
    if (a >= 0xf800) return z_ram[a - 0xf800];
    for (int k = 0; k < 4; k++)
        if (a >= winbase[k]) return z_m1[((z_bank[k] << (11 + k)) & hwz80_m1_mask) + (a - winbase[k])];
    return 0;
}
static void z80_write(u16 a, u8 v) { if (a >= 0xf800) z_ram[a - 0xf800] = v; }
static void reply_fire(uint32_t v) { hwz80_reply = (uint8_t)v; }
/* abort_timeslice: the budget shrinks to what has run (cycles_running -=
 * icount; icount = 0); the instruction completes */
static void z_abort(void) { z_budget -= m_icount; m_icount = 0; }
static u8 z80_in(u16 port) {
    uint8_t lo = port & 0xff, v = 0;
    if (lo == 0x00) { v = latch; if (latch_written) { latch_written = 0; sched_z80_sync(z_time(cyc_now()), mg_update, 0); z_abort(); } }
    else if ((lo & 0xfc) == 0x04) { ym_sync(2 * cyc_now()); v = ym2610_read(&ym, port & 3); }
    else if ((lo & 0x0c) == 0x08) { z_bank[lo & 3] = port >> 8; v = 0; }
    if (hwz80_io) hwz80_io(0, port, v, cyc_now());
    return v;
}
static void z80_out(u16 port, u8 v) {
    uint8_t lo = port & 0xff;
    if (hwz80_io) hwz80_io(1, port, v, cyc_now());
    if (lo == 0x00) latch = 0;
    else if ((lo & 0xfc) == 0x04) {
        int mode = (port & 3) == 1 && ym.address == 0x27;
        ym_sync(2 * cyc_now());
        ym2610_write(&ym, port & 3, v);
        m_irq_state = ym.irq;
        if (mode) z_abort();
    } else if ((lo & 0xef) == 0x08) { nmi_enabled = !(lo & 0x10); sched_z80_sync(z_time(cyc_now()), mg_update, 2 | nmi_enabled); z_abort(); }
    else if (lo == 0x0c) {
        reply_z80 = v;
        sched_z80_sync(z_time(cyc_now()), reply_fire, v);
        z_abort();
    }
}
static void z80_fault(u16 pc) { (void)pc; }

/* z80_device::execute_run */
static void z_execute_run(void) {
    do {
        check_interrupts();
        m_after_ei = false; m_after_ldair = false;
        m_prvpc.d = PCD;
        if (hwz80_trace_pcs && cyc_now() >= hwz80_trace_lo && cyc_now() < hwz80_trace_hi)
            fprintf(stderr, "Z80 PC %04X cyc %llu A %02X HL %04X BC %04X\n", PC, (unsigned long long)cyc_now(), A, HL, BC);
        u8 opcode = rop();
        if (m_halt) { PC--; opcode = 0; }
        EXEC(op, opcode);
    } while (m_icount > 0);
}

/* sched_z80.run: cycles = (delta >> 6) / 3906250000 (attoseconds per cycle
 * 250000000000 = 3906250000 << 6), none for less than one cycle: then t
 * itself (timeslice() moves the target only for a CPU that ran) */
static sched_time_t z_run(sched_time_t t) {
    sched_time_t l = z_time(z_cyc);
    if (t.c > l.c || (t.c == l.c && t.f > l.f)) {
        uint64_t delta = (t.c - l.c) * SCHED_APC + t.f - l.f;
        if (delta >= 250000000000ull) {
            z_budget = m_icount = (int)((delta >> 6) / 3906250000u);
            z_execute_run();
            z_cyc += (uint64_t)(z_budget - m_icount);   /* ran: the overshoot counts */
            z_budget = m_icount = 0;
            return z_time(z_cyc);
        }
    }
    return t;
}
/* the YM2610's timers, on its 8 MHz input clock (125000000000 as) */
static sched_time_t z_next_timer(void) {
    uint64_t T = ym2610_next_timer(&ym);
    sched_time_t t = {~0ull, 0};
    if (T == YM_NEVER) return t;
    t = z_time(T / 2);
    if (T & 1) { t.f += 125000000000ull; t.c += t.f / SCHED_APC; t.f %= SCHED_APC; }
    return t;
}
static void z_fire_timer(sched_time_t t) {
    (void)t;
    uint64_t T = ym2610_next_timer(&ym);
    ym.now = T; ym2610_timer_expired(&ym, T == ym.t_expire[0] ? 0 : 1);
    m_irq_state = ym.irq;
}

static void latch_fire(uint32_t v) {
    if (hwz80_trace_lo && z_cyc >= hwz80_trace_lo && z_cyc < hwz80_trace_hi) fprintf(stderr, "Z80 LATCH %02X at %llu (base %llu)\n", v, (unsigned long long)z_cyc, (unsigned long long)sched_base().c);
    latch = (uint8_t)v; if (!latch_written) { latch_written = 1; sched_z80_sync(sched_zero_time(), mg_update, 1); } }
static void audio_rom(uint32_t cart) { z_cart = (int)cart; }
/* the soft reset (watchdog): z80_device::device_reset, the latches'
 * device_reset, neogeo machine_reset (NMI disabled), the hc259's reset
 * (audio ROM: the BIOS's), the YM2610's reset */
static void z_reset(uint32_t unused) {
    (void)unused;
    leave_halt();
    PC = 0x0000; m_i = 0; m_r = 0; m_r2 = 0; m_nmi_pending = false;
    m_after_ei = false; m_after_ldair = false; m_iff1 = 0; m_iff2 = 0; WZ = PCD;
    if (latch_written) { latch_written = 0; mg_state &= ~1; }
    nmi_enabled = 0; mg_state &= ~2; nmi_input(0);
    z_cart = 0;
    /* ym2610_device reset: ymfm ym2610::reset() (fm, ssg, adpcm-a, adpcm-b
     * engines, eos, flag mask). ym2610_init is the constructor plus that
     * reset: what reset() leaves alone is kept (the LFO and envelope
     * counters, total clocks, the SSG resampler, the address latch, the
     * last outputs; the channel caches are rebuilt: the mode write marks
     * them all modified) */
    ym2610_t o = ym;
    ym2610_init(&ym, o.read);
    ym.lfo_counter = o.lfo_counter; ym.lfo_am = o.lfo_am; ym.env_counter = o.env_counter;
    ym.total_clocks = o.total_clocks;
    memcpy(ym.ssg_last, o.ssg_last, sizeof ym.ssg_last);
    ym.ssg_sampindex = o.ssg_sampindex; ym.ssg_pending = o.ssg_pending;
    ym.address = o.address; ym.now = o.now; memcpy(ym.last_fm, o.last_fm, sizeof ym.last_fm);
    m_irq_state = ym.irq;
}

void hwz80_init(const uint8_t *sm1, const uint8_t *m1, uint8_t (*vrom_read)(uint32_t)) {
    z_sm1 = sm1; z_m1 = m1;
    memset(z_ram, 0, sizeof z_ram);
    z_bank[0] = 0x1e; z_bank[1] = 0x0e; z_bank[2] = 0x06; z_bank[3] = 0x02;
    z_cart = 0;
    ym2610_init(&ym, vrom_read); ym_gen = 0;
    z_cyc = 0; z_budget = 0;
    latch = latch_written = nmi_enabled = nmi_line = reply_z80 = 0; hwz80_reply = 0; mg_state = 0;   /* m_initval all high; machine_reset: in_w<1>(0); generic_latch init_callback (synchronize at device_start): in_w<0>(0) */
    z80_init();
    /* z80_device::device_start, then device_reset (as snd_init) */
    m_prvpc.d = 0; PCD = 0; SPD = 0; AFD = 0; BCD = 0; DED = 0; HLD = 0; IXD = 0; IYD = 0; WZ = 0;
    m_af2.d = 0; m_bc2.d = 0; m_de2.d = 0; m_hl2.d = 0;
    m_r = 0; m_r2 = 0; m_iff1 = 0; m_iff2 = 0; m_halt = 0; m_im = 0; m_i = 0;
    m_nmi_state = 0; m_nmi_pending = 0; m_irq_state = 0; m_after_ei = 0; m_after_ldair = 0; m_ea = 0;
    IX = IY = 0xffff; set_f(ZF);
    PC = 0x0000; WZ = PCD; m_qtemp = 0; m_icount = 0;
    sched_z80.run = z_run; sched_z80.next_timer = z_next_timer; sched_z80.fire_timer = z_fire_timer;
}
void hwz80_latch(uint32_t byte) { latch_fire(byte); }
void hwz80_audio_rom(uint32_t cart) { audio_rom(cart); }
void hwz80_reset(uint32_t x) { z_reset(x); }
uint64_t hwz80_cycle(void) { return z_cyc; }
