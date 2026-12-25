/* P1 (docs/P1_SIN_MAQUINA.md): the machine around the recompiled code without time (tools/native68k.py
 * NATIVE_NOTIME): src/native/p1hw.c. Its start: the exact port's machine at an IRQ1 handler's entry (p1_state_t,
 * written by the host check tools/recomp/nathost.c NATHOST_P1STATE through src/native/p1state.c). */
#ifndef P1HW_H
#define P1HW_H
#include <stdint.h>
typedef struct {
    char magic[8];                      /* "P1STATE1" */
    uint32_t d[8], a[8], other_sp, sr;  /* at the handler's entry: the exception frame is on the stack */
    uint64_t cyc;                       /* its power-on cycle (the exact run's) */
    uint8_t ram[0x10000], sram[0x10000];
    uint16_t vram[0x8800], pal[0x2000];
    uint16_t vram_off, vram_mod;
    uint8_t aa_speed, aa_disabled, aa_counter, aa_frame, latch, irq2ctrl, reply, pad;
    uint32_t bank_base;
#if defined GAME_TURFMAST
    uint32_t irq2_count; int32_t irq2_next;   /* IRQ2's timer (p1hw.c d_counter, irq2_at; -1: off) */
#endif
} p1_state_t;
#if defined GAME_TURFMAST
void p1_irq2_get(uint32_t *count, int32_t *next); void p1_irq2_set(uint32_t count, int32_t next, uint64_t now);
#endif
/* the game's count of logic steps, for the logs and the comparisons: pulstar's 0x101008 (a word); turfmast's 0x107002
 * (a byte, 0xD5EC: the step's start) */
#if defined GAME_TURFMAST
#define P1_GSTEP() ((unsigned)NEO.ram[0x7002])
#else
#define P1_GSTEP() ((unsigned)(NEO.ram[0x1008] << 8 | NEO.ram[0x1009]))
#endif
void p1_state_save(const char *path, uint64_t cyc);
/* p1hw.c */
int p1_state_load(const char *path, p1_state_t *st);   /* NEO and R from it; 0: not read */
typedef struct { uint8_t joy[2], dsw, start, coin, service, test, autoz; } p1_inputs_t;   /* autoz: bit p, Z held on pad p (p1hw.c) */
/* the port's own options (p1hw.c; docs/CONTROLES.md): the energy bar on, its value 0-100, its counts */
extern uint8_t p1_energy_on, p1_energy, p1_energy_refill;
extern uint32_t p1_energy_absorbed, p1_energy_deaths;
void p1_energy_step(void);   /* at each step's VBlank: the log's end of an invulnerability */
/* the port's pause (p1hw.c; docs/CONTROLES.md "Pausa con START"), at each step's VBlank before the BIOS's handler:
 * p1_pause_begin(START bits) 1 = pause now; then no step until p1_pause_end(START bits) returns 1 */
int p1_pause_begin(uint8_t start);
int p1_pause_end(uint8_t start);
extern uint8_t p1_pause_mask;
extern int p1_reply_rec;   /* the host's checks: a capture's reply at the game's own read (p1hw.c) */
extern p1_inputs_t p1_in;
extern uint32_t p1_steps;               /* VBlanks so far */
extern void (*p1_vblank_hook)(uint32_t n);
extern void (*p1_port_hook)(uint32_t pc);   /* before each read of the cabinet's ports (p1_in, p1_reply), pc the instruction's */   /* at each VBlank's IRQ1 handler entry (frame on the stack), n from 1 */
/* the sound commands (0x320000 writes), each with the logic counter (0x101008) then (P3 plays them) */
#define P1_SND_MAX 4096
extern struct p1_snd { uint32_t step; uint8_t cmd; } p1_snd[P1_SND_MAX];
extern uint32_t p1_nsnd;
extern uint32_t p1_unmapped;
extern uint32_t p1_in_irq;              /* 1 from a VBlank to its handlers' end */
#define P1_FRAME_CYCLES 202752u
extern int p1_clock;                    /* P2: the uPD4990A on a clock of VBlanks (p1hw.c p1_tp) */
extern uint64_t p1_now;
extern uint32_t p1_nresets;              /* P2: watchdog resets so far */
int p1_tp_pass(void);
void p3_sound_cmd(uint8_t cmd);           /* P2: each sound command, for lane P3 (weak and empty in p1hw.c) */
                   /* a pass of a wait for a TP edge that goes on: 1, take the VBlank first */
extern uint8_t p1_reply;                /* the sound reply latch the next read of 0x320000 sees */
extern uint32_t p1_repeat;              /* (host test) more VBlanks at this wait: set by p1_vblank_hook */            /* the first access p1hw.c does not model (0: none) */
/* the load of a frame or step (P1's measurement windows against MAME's): the objects in use (word 0 of a 64-byte slot
 * not 0; tools/mame/pul_objcount.lua's pools) of the player side 0x104554-0x105b13 and the enemy side
 * 0x105b14-0x107513, and the sprites with a height (SCB3 bits 0-5, a sticky one, bit 6, its chain's), 1-381 */
static inline void p1_load(const uint8_t *ram, const uint16_t *vram, int *pl, int *en, int *spr) {
    int p = 0, e = 0, s = 0, h = 0;
    for (unsigned o = 0x4554; o < 0x5b14; o += 64) p += (ram[o] | ram[o + 1]) != 0;
    for (unsigned o = 0x5b14; o < 0x7514; o += 64) e += (ram[o] | ram[o + 1]) != 0;
    for (unsigned i = 1; i <= 381; i++) { uint16_t v = vram[0x8200 + i]; if (!(v & 0x40)) h = v & 0x3f; s += h != 0; }
    *pl = p; *en = e; *spr = s;
}
#endif
