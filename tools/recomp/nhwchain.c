/* nhwchain.c: the host test of src/native/nhw.c (lane B, docs/PLAN_NATIVO.md N2) on the chained bench
 * tools/recomp/hwchain.c, unchanged. The recompiled kof98 code runs as in hwchain, with neo_hw.c (built with
 * NEO=NEO_REF and its bus as ref_*) giving the 68000's timing: the cycle of every access (the microcode tables)
 * and the instruction where an interrupt is taken. Every hardware access goes to nhw with nhw_cyc set to that
 * access's cycle, and the program gets nhw's answer: the I/O, LSPC (VRAM, modulo, line and auto-animation
 * counters), palette, protection (0x100-0x103, 0x20aaaa), bank, backup RAM, the uPD4990A bits and the sound
 * reply (snd_proto). The writes neo_hw needs for the CPU side (vectors and bank, which code it reads; the IRQ
 * acknowledge and watchdog, when it polls) also reach it. nhw has its own neo_sched, uPD4990A and snd_proto
 * (tools/check_nhw.sh links them into one object with only nhw's names global), so nothing of neo_hw's side
 * reaches nhw's answers. At each interrupt and
 * reset neo_hw decides on, nhw must agree: its raise cycle (pend_at), nhw_cyc >= nhw_irq_at, the level
 * nhw_irq_take gives, and the cycle after the exception. hwchain's own checks (MAME's reads, writes, RAM at
 * every IRQ1) and HWCHAIN_FRAMEDUMP / HWCHAIN_VIDEO then see nhw's values and nhw's frames.
 * Built by tools/check_nhw.sh. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "m68k_rt.h"
#include "../../src/neo/neo_hw.h"
#include "../../src/native/nhw.h"
#include "../../src/audio/snd_proto.h"

extern neo_hw_t NEO_REF, NHW_S;
uint8_t ref_mr8(uint32_t a); uint16_t ref_mr16(uint32_t a); void ref_mw8(uint32_t a, uint8_t v); void ref_mw16(uint32_t a, uint16_t v);
uint32_t ref_mr32(uint32_t a); void ref_mw32(uint32_t a, uint32_t v);
uint32_t ref_take_irq(uint32_t ret); uint32_t ref_reset(void); int ref_irq_poll(uint32_t pc); void ref_mask_changed(void);
void ref_init(const uint8_t *rom, uint32_t size, const uint8_t *bios);

static unsigned long irq_ok, irq_bad, irq_early, reset_ok, reset_bad, nhw_reads, nhw_writes;
static uint32_t unmod_seen;

/* the hardware nhw answers: protection, and everything from 0x300000 that is not ROM or work RAM */
static int to_nhw(uint32_t a) { a &= 0xffffff; return (a >= 0x100 && a < 0x104) || (a >= 0x300000 && a < 0xc00000) || a >= 0xd00000; }
static int nhw_w(uint32_t a) { a &= 0xffffff; return a >= 0x200000 && !(a >= 0xc00000 && a < 0xd00000); }
/* NHWCHAIN_LOG=LO,HI: every nhw access with its cycle in [LO, HI) to stderr */
static uint64_t log_lo = 1, log_hi;
static void acc_log(int w, uint32_t a, uint32_t v) {
    if (log_lo == 1) { log_lo = 0; if (getenv("NHWCHAIN_LOG")) sscanf(getenv("NHWCHAIN_LOG"), "%llu,%llu", (unsigned long long *)&log_lo, (unsigned long long *)&log_hi); }
    if (nhw_cyc >= log_lo && nhw_cyc < log_hi) fprintf(stderr, "NHW %c %06X %04X at %llu pc %06X\n", w ? 'W' : 'R', a & 0xffffff, v, (unsigned long long)nhw_cyc, M68K_IPC());
}
static void check_unmod(void) {
    if (NHW_S.unmodelled && !unmod_seen) { unmod_seen = NHW_S.unmodelled; fprintf(stderr, "NHW UNMODELLED %08X at cyc %llu\n", unmod_seen, (unsigned long long)nhw_cyc); }
}
/* hwchain loads the capture's backup RAM into NEO and sets its port callback (the outside world: the controls
 * of HWCHAIN_INPUTS, each port word checked against MAME's) after the init: nhw takes them before its first
 * access; the reply latch and the calendar bits stay nhw's own */
static uint16_t port(uint32_t addr) { return NEO_REF.port ? NEO_REF.port(addr) : 0xffff; }
static int synced;
/* the access's cycle: neo_hw's for this access (R.ipc's count already includes it) */
/* neo_hw looks the seen offset up only where it uses it (the LSPC's mode register at 0x3c0006 and its mirrors,
 * the acknowledge at 0x3c000c, the reply on 0x320000's high byte): elsewhere the tables need not have one */
static int uses_seen(uint32_t a, int w, int bytes) {
    a &= 0xffffff;
    if (a >= 0x3c0000 && a < 0x3e0000) { unsigned r = (a >> 1) & 7; return w ? (r == 3 || r == 6) : (r & 3) == 3; }
    return !w && a >= 0x320000 && a < 0x340000 && (bytes == 2 || !(a & 1));
}
static void at_access(uint32_t a, int w, int bytes) {
    if (!synced) { synced = 1; memcpy(NHW_S.sram, NEO_REF.sram, sizeof NHW_S.sram); NHW_S.port = port; }
    nhw_cyc = neo_hw_now(); nhw_seen = uses_seen(a, w, bytes) ? neo_hw_seen() : nhw_cyc;
}
static uint16_t unmapped(uint32_t a) {          /* the word on the bus: neo_hw's (the next opcode) */
    R.ipc -= 0x01000000u; return ref_mr16(a & 0xfffffe);
}
uint8_t glue_mr8(uint32_t a) {
    if (!to_nhw(a)) return ref_mr8(a);
    R.ipc += 0x01000000u; at_access(a, 0, 1); nhw_reads++;
    uint8_t v = nhw_r8(a); acc_log(0, a, v); check_unmod(); return v;
}
uint16_t glue_mr16(uint32_t a) {
    if (!to_nhw(a)) return ref_mr16(a);
    R.ipc += 0x01000000u; at_access(a, 0, 2); nhw_reads++;
    uint16_t v = nhw_r16(a); acc_log(0, a, v); check_unmod(); return v;
}
/* writes: neo_hw first (it counts the access), then nhw */
static int ref_too(uint32_t a) { (void)a; return 1; }
void glue_mw8(uint32_t a, uint8_t v) {
    if (!nhw_w(a)) { ref_mw8(a, v); return; }
    if (ref_too(a)) ref_mw8(a, v); else R.ipc += 0x01000000u;
    at_access(a, 1, 1); nhw_writes++; acc_log(1, a, v); nhw_w8(a, v); check_unmod();
}
void glue_mw16(uint32_t a, uint16_t v) {
    if (!nhw_w(a)) { ref_mw16(a, v); return; }
    if (ref_too(a)) ref_mw16(a, v); else R.ipc += 0x01000000u;
    at_access(a, 1, 2); nhw_writes++; acc_log(1, a, v); nhw_w16(a, v); check_unmod();
}
uint32_t glue_mr32(uint32_t a) {
    if (!to_nhw(a) && !to_nhw(a + 2)) return ref_mr32(a);
    uint32_t h = glue_mr16(a); return h << 16 | glue_mr16(a + 2);
}
void glue_mw32(uint32_t a, uint32_t v) {
    if (!nhw_w(a) && !nhw_w(a + 2)) { ref_mw32(a, v); return; }
    glue_mw16(a, (uint16_t)(v >> 16)); glue_mw16(a + 2, (uint16_t)v);
}

static int hooks_moved;
static void move_hooks(void) {        /* hwchain sets its frame and early-raise hooks on NEO after the init */
    if (hooks_moved) return;
    hooks_moved = 1;
    NHW_S.vbl_early = NEO_REF.vbl_early;
}
void glue_init(const uint8_t *rom, uint32_t size, const uint8_t *bios) {
    ref_init(rom, size, bios);
    /* HWCHAIN_CALENDAR (hwchain sets neo_hw's uPD4990A with it): nhw's own, as calendar.bin's bytes */
    uint8_t cal[8]; int y, mo, d, dw, h, mi, se; const char *c = getenv("HWCHAIN_CALENDAR");
    int have = c && sscanf(c, "%d %d %d %d %d %d %d", &y, &mo, &d, &dw, &h, &mi, &se) == 7;
    if (have) { cal[0] = (uint8_t)(y >> 8); cal[1] = (uint8_t)y; cal[2] = (uint8_t)mo; cal[3] = (uint8_t)d; cal[4] = (uint8_t)dw; cal[5] = (uint8_t)h; cal[6] = (uint8_t)mi; cal[7] = (uint8_t)se; }
    nhw_init(rom, size, bios, have ? cal : NULL);
    nhw_unmapped = unmapped;
}
void glue_frame_log(lspc_write_t *buf, int max) {
    nhw_frame_log(buf, max);
    NHW_S.frame_end = NEO_REF.frame_end; NEO_REF.frame_end = 0;
}
static unsigned sr_mask(void) { return (get_sr() >> 8) & 7; }
/* every poll neo_hw makes (an instruction boundary at or past its next event): nhw decides on its own, from the
 * mask, the instruction just run (PC, start cycle) and the boundary, when nhw_cyc >= nhw_irq_at; its answer
 * (1 IRQ1, 3 reset, 0 nothing) must be neo_hw's at every one, and no poll of nhw's may be missing (nhw_irq_at
 * past a boundary where neo_hw takes) */
static unsigned long poll_ok, poll_bad, polls_mid;
static int nhw_lvl;
int recomp_irq_poll(uint32_t pc) {
    move_hooks();
    uint32_t ipc = M68K_IPC(); uint64_t is = NEO_REF.origin + m68k_istart(), now = NEO_REF.origin + m68k_cycles();
    unsigned m = sr_mask();
    int r = ref_irq_poll(pc);
    int want = NEO_REF.want_reset ? 3 : NEO_REF.want_irq ? 1 : 0;
    nhw_cyc = nhw_seen = now;
    /* nhw reads the instruction's opcode; the work RAM the program runs from here is neo_hw's (the native build
     * has one: NEO.ram) */
    if ((ipc & 0xf00000) == 0x100000) memcpy(NHW_S.ram + (ipc & 0xfffe), NEO_REF.ram + (ipc & 0xfffe), 2);
    nhw_lvl = now >= nhw_irq_at ? nhw_irq_take(m, ipc, is) : 0;
    if (nhw_lvl == want) { poll_ok++; if (want == 1 && NHW_S.pend_at > is) polls_mid++; }
    else if (poll_bad++ < 10) fprintf(stderr, "NHW POLL at %llu (pc %06X start %llu): nhw %d, neo_hw %d (irq_at %llu)\n",
                                      (unsigned long long)now, ipc, (unsigned long long)is, nhw_lvl, want, (unsigned long long)nhw_irq_at);
    if (!want) nhw_cyc = now;
    return r;
}
void m68k_mask_changed(void) { ref_mask_changed(); nhw_mask_changed(sr_mask()); }
uint32_t glue_take_irq(uint32_t ret) {
    uint64_t pend = NEO_REF.origin + NEO_REF.pend_at;
    uint32_t pc = ref_take_irq(ret);
    int ok = nhw_lvl == 1 && NHW_S.pend_at == pend && nhw_cyc == NEO_REF.origin + m68k_cycles();
    if (NEO_REF.pend_early) irq_early++;
    if (ok) irq_ok++;
    else if (irq_bad++ < 10)
        fprintf(stderr, "NHW IRQ1 level %d, raise %llu vs neo_hw %llu, after %llu vs %llu\n", nhw_lvl, (unsigned long long)NHW_S.pend_at,
                (unsigned long long)pend, (unsigned long long)nhw_cyc, (unsigned long long)(NEO_REF.origin + m68k_cycles()));
    nhw_cyc = NEO_REF.origin + m68k_cycles(); nhw_lvl = 0;
    return pc;
}
uint32_t glue_reset(void) {
    uint32_t pc = ref_reset();
    if (nhw_lvl == 3 && nhw_cyc == NEO_REF.origin + m68k_cycles()) reset_ok++;
    else if (reset_bad++ < 10) fprintf(stderr, "NHW RESET level %d, after %llu vs %llu\n", nhw_lvl, (unsigned long long)nhw_cyc, (unsigned long long)(NEO_REF.origin + m68k_cycles()));
    nhw_cyc = NEO_REF.origin + m68k_cycles(); nhw_lvl = 0;
    return pc;
}
__attribute__((destructor)) static void report(void) {
    printf("nhw: polls %lu agree, %lu not (IRQ1 raised after the start of the instruction it follows: %lu); %lu reads, %lu writes; IRQ1 %lu agree, %lu not (%lu raised one cycle early by neo_hw's model); resets %lu agree, %lu not; "
           "unmodelled %08X; sound model %u NMIs, %u unmodelled\n",
           poll_ok, poll_bad, polls_mid, nhw_reads, nhw_writes, irq_ok, irq_bad, irq_early, reset_ok, reset_bad, NHW_S.unmodelled, sndp_nmis(), sndp_unmodelled());
}
