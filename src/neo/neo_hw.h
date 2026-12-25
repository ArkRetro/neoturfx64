#ifndef KOF_NEO_HW_H
#define KOF_NEO_HW_H
/* Neo Geo MVS hardware seen by the recompiled kof98 68000 code
 * (docs/CPU.md "Capa de hardware"). Portable C, no libdragon: the N64 build
 * and the host benches share it. Every rule is MAME 0.264's
 * (src/mame/neogeo/neogeo.cpp, neogeo_v.cpp, neogeo_spr.cpp,
 * src/devices/bus/neogeo/prot_kof98.cpp, src/devices/cpu/m68000): memory map
 * and mirrors, LSPC video RAM / modulo / read buffer / video control, palette
 * RAM with its bank, the system latch (vectors, palette bank, fix source,
 * backup RAM lock, shadow), the cartridge bank and the kof98 protection,
 * the sound latch, the vertical-blank interrupt with its acknowledge, the
 * watchdog reset, and the timing of all of these in CPU cycles.
 *
 * Time: the recompiled code counts cycles in R.cyc since the last reset;
 * neo_hw keeps the power-on cycle of that origin. Each memory access
 * happens at R.istart + its offset in the instruction (MAME microcode,
 * tables built by tools/m68k_irqtable.py), which places video writes on
 * their scanline and orders timer events against accesses as MAME does.
 *
 * Outside world (callbacks, may be NULL):
 *  - sound_latch(byte): every write to 0x320000 (lane C, kof_audio_latch);
 *  - sound_reply(): byte the Z80 left in its reply latch (0x320000 high
 *    byte); not modelled here;
 *  - port(addr): MAME input ports: 0x300000 P1/DSW word, 0x300080 TEST,
 *    0x320000 AUDIO_COIN low byte (coins, service, calendar bits),
 *    0x340000 P2, 0x380000 SYSTEM. The uPD4990A calendar is not modelled
 *    (its bits come with AUDIO_COIN; pending, docs/CPU.md). */
#include <stdint.h>
#include "../lspc.h"

#define NEO_FRAME_CYCLES 202752u        /* 768 cycles x 264 lines */
#define NEO_LINE_CYCLES 768u

typedef struct neo_hw {
    const uint8_t *rom;                 /* program image, tools/kof98_program.py layout */
    uint32_t rom_size;                  /* P ROM bytes for bank checks (kof98: 0x500000) */
    uint32_t rom_resident;              /* bytes of rom[] in memory from 0 (the fixed 1 MB may be paged too) */
    /* rom[] beyond rom_resident: 4 KB pages fetched on demand into page_buf
     * (page_slots of them, replaced in order); without rom_fetch: unmodelled */
    uint32_t page_fetches;              /* pages fetched so far (measurement) */
    void (*rom_fetch)(uint8_t *dst, uint32_t off, uint32_t len);
    uint8_t *page_buf; int page_slots, page_next;
    const uint8_t *bios;                /* 128 KB system ROM, big-endian bytes */
    /* (ram on a 16-byte line, so vram too: a sprite column's 8 words are one line of the N64's data cache, and
     * the copies from one to the other go 8 bytes at a time) */
    uint8_t ram[0x10000] __attribute__((aligned(16))), sram[0x10000];
    uint16_t vram[0x8800], pal[0x2000]; /* vram 0x8600-0x87ff (LSPC sprite lists) only as the 68000 writes it */
    uint16_t vram_offset, vram_modulo, vram_read;
    uint8_t aa_speed, aa_disabled, aa_counter, aa_frame;
    uint8_t latch;                      /* hc259 outputs: 0 shadow, 1 cart vectors, 5 fix/audio, 6 sram unlock, 7 palette bank */
    uint8_t irq2ctrl;
    uint8_t prot_state;                 /* kof98 0x20aaaa: 0, 1 (0x90), 2 (0xf0) */
    uint32_t bank_base;                 /* 0x200000 window = rom + bank_base */
    /* timing (cycles of the current count unless noted) */
    uint64_t origin;                    /* power-on cycle of R.cyc == 0 */
    uint64_t next_vbl, pend_at;         /* next IRQ1 raise; raise time of the pending one */
    uint8_t vbl_pending;
    uint8_t irq3_pending;               /* set at power-on (machine_start), acknowledged by bit 0 */
    uint64_t watchdog_at;               /* ~0: not armed */
    uint64_t next_aa;                   /* next auto-animation tick (line 256) */
    /* results of the last poll */
    uint8_t want_irq, want_reset;
    /* video for lane B (src/lspc.h, frame_file.h): a frame runs from line 240
     * (power-on cycle k*202752) to the next line 240; at each boundary the
     * frame_end callback gets the video RAM / palette / LSPC state at the
     * frame's start and every video write of the frame with its scanline */
    lspc_write_t *wlog; int nw, wmax, wlost;
    uint16_t snap_vram[0x8800], snap_pal[0x2000];
    /* written since the last snapshot: the snapshot copies only those (the
     * whole copy costs ~8 ms a frame on the N64): VRAM by 8-word lines, a
     * bit each (a sprite's tile list is seldom written whole), the palette
     * by 64-word blocks */
    uint32_t dirty_vram[0x8800 / 8 / 32]; uint8_t dirty_pal[0x2000 / 64];
    uint8_t snap_aa_counter, snap_aa_disabled, snap_fix, snap_latch;
    uint64_t frame_no;                  /* frames since power-on of the current log */
    void (*frame_end)(struct neo_hw *hw);
    /* outside world */
    void (*sound_latch)(uint8_t byte);
    uint8_t (*sound_reply)(void);
    /* the live sound side (neo_sched.h sched_z80): the latch byte when
     * MAME's synchronize applies it, the hc259 audio ROM switch (bit 5,
     * set_use_cart_audio) */
    void (*sound_latch_sync)(uint32_t byte);
    void (*audio_rom)(uint32_t cart);
    void (*sound_reset)(uint32_t unused);   /* the watchdog's soft reset of the sound side */
    uint16_t (*port)(uint32_t addr);
    /* MAME raises IRQ1 29 cycles less 29 attoseconds after VBSTART
     * (NEOGEO_VBLANK_IRQ_HTIM). The scheduler hands the 68000 whole
     * cycles and runs it in no slice shorter than one, so when a slice ends
     * within the last cycle before the raise (a uPD4990A timer, the sound
     * side's), the 68000 waits at raise - 1 and sees the interrupt from
     * there: src/neo/neo_sched.c works out where it stands (pend_at,
     * pend_early). early_seen counts the raises where that moved the
     * interrupt (an interrupt check at that very cycle); vbl_note(frame)
     * is called for each (power-on frame number). docs/CPU.md, section 5. */
    uint8_t pend_early; uint64_t pend_frame; uint32_t early_seen;
    void (*vbl_note)(uint64_t frame);
    /* checker only (tools/vbl_early.py reads the early frames off a
     * capture with it): in place of the model, early iff vbl_early(frame) */
    int (*vbl_early)(uint64_t frame);
    /* the uPD4990A calendar (src/neo/upd4990a.h) is part of the hardware
     * layer: its writes always reach it (its timers cut MAME's slices).
     * calendar_r(power-on cycle) gives port 0x320000 bits 7-6 in place of
     * the outside world's (calendar_diff counts the reads where they
     * differ); NULL: the outside world's bits (lane B hook,
     * docs/INTEGRATION.md) */
    uint8_t (*calendar_r)(uint64_t cyc);
    uint32_t calendar_diff;
    /* unmodelled access: set and reported (address), never guessed */
    uint32_t unmodelled;
    /* the save after a GAME OVER (src/kof_main.c): a backup RAM write at an offset in [slot_lo, slot_hi) sets
     * sram_slot_w. kof_main.c puts there the game's slot as the BIOS works it out at 0xc12322 (the copy of the work
     * area to the backup RAM, loop 0xc1235e-0xc12368); slot_lo == slot_hi: nothing is watched. Nothing of the
     * emulation reads them */
    uint32_t slot_lo, slot_hi; uint8_t sram_slot_w;
} neo_hw_t;

extern neo_hw_t NEO;
/* The cabinet's controls, 1 = pressed / switched on. joy[p]: bit 0 up,
 * 1 down, 2 left, 3 right, 4 A, 5 B, 6 C, 7 D; start: bit 0 P1, bit 1 P2;
 * coin: bit 0 coin 1, bit 1 coin 2; dsw: the 8 DIP switches. */
typedef struct { uint8_t joy[2], start, coin, service, test, dsw; } neo_inputs_t;
/* The word MAME 0.264 reads at a port for kof98 (neogeo.cpp INPUT_PORTS
 * "neogeo", machine mv1_fixed: joystick edge connector "joy", empty control
 * ports, no memory card): 0x300000 P1/DSW, 0x300080 TEST, 0x340000 P2,
 * 0x380000 SYSTEM, 0x320000 AUDIO_COIN bits 0-5 (bits 6-7 are the uPD4990A
 * and the high byte the Z80 reply: not in the result). What the port
 * callback can return for the controls. */
uint16_t neo_hw_port_word(uint32_t addr, const neo_inputs_t *in);
/* the 0x200000 window's offset in the P ROM after a write of data to the bank register (neogeo.cpp write_banksel):
 * the bank_w of neo_hw.c and native/nhw.c, and what a hand function (tools/recomp/nat_hand_pulstar.h 0xc39c) checks a
 * write against before it makes it */
static inline uint32_t neo_bank_base_of(uint32_t data) {
    unsigned bank = data & 7;
    if ((bank + 1) * 0x100000u >= NEO.rom_size) bank = 0;
    return (bank + 1) * 0x100000u;
}
/* power-on state (MAME machine_start + reset): BIOS vectors, IRQ3 not used */
void neo_hw_init(const uint8_t *rom, uint32_t rom_size, const uint8_t *bios);
/* cycle (power-on count) and scanline of an access at offset off of the instruction in progress */
uint64_t neo_hw_now(void);
/* the access's latest point at which MAME can have run a timer before it (power-on count) */
uint64_t neo_hw_seen(void);
/* the byte lanes (0xff00, 0x00ff, 0xffff) of the read in progress (lane B hook, docs/INTEGRATION.md) */
extern uint16_t neo_hw_read_mask;
int neo_hw_vpos(uint64_t abs_cycle);
/* called by the recompiled code's CHK when R.cyc >= recomp_irq_at */
int recomp_irq_poll(uint32_t pc);
/* the dispatcher's part: take the level-1 interrupt (returns the handler PC,
 * cycles counted) / do the watchdog reset (returns the reset PC) */
uint32_t neo_hw_take_irq(uint32_t return_pc);
uint32_t neo_hw_reset(void);
/* buffer for the frame's video writes (kept across frames) */
void neo_hw_frame_log(lspc_write_t *buf, int max);
/* lane B's view of the frame that frame_end hands over */
void neo_hw_lspc_state(lspc_state_t *st);
/* microcode timing (tools/m68k_irqtable.py output) */
int neo_mc_path(uint32_t pc, uint64_t total);
int neo_mc_access_offset(uint32_t pc, int k, int *is_write);
#endif
