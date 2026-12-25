/* Neo Geo MVS hardware for the recompiled kof98 code: see neo_hw.h and
 * docs/CPU.md ("Capa de hardware"). */
#include <string.h>
#include "neo_hw.h"
#include "neo_sched.h"
#include "upd4990a.h"
#ifdef N64
#include <n64sys.h>
uint32_t neo_sched_ticks;               /* VR4300 time in sched_vbl (cpu_main prints it) */
#endif
#include "../../tools/recomp/m68k_rt.h"

neo_hw_t NEO;

#define VBL_AT 29u                 /* line 240 + 58 master ticks, rounded by MAME's scheduler */
#define AA_AT (16u * NEO_LINE_CYCLES)   /* line 256 (NEOGEO_VSSTART) */
#define WATCHDOG_SLICE 1622014u    /* floor((3244030 * 41666666666) / 83333333333) */
#define RESET_CYCLES 34u           /* m68000 state_reset microcode */

/* ---- MAME 68000 microcode timing (tools/m68k_irqtable.py) ---- */
extern const uint16_t irqt_decode[][3]; extern const unsigned irqt_ndecode;
extern const uint32_t irqt_first[]; extern const uint16_t irqt_path[][7];
extern const uint16_t irqt_checks[], irqt_access[];
static uint16_t handler_of[0x10000];

/* the bytes of the program image at off beyond the resident part: a page of
 * the cache, fetched on a miss (the same bytes: only the time changes) */
#define ROM_PAGES (0x800000 >> 12)
static int16_t page_slot[ROM_PAGES];      /* slot + 1, 0: not cached */
static int32_t slot_page[1024];
static const uint8_t *rom_far(uint32_t off) {
    uint32_t pg = off >> 12;
    if (!NEO.rom_fetch || pg >= ROM_PAGES || off >= NEO.rom_size) { NEO.unmodelled = 0x10000000u | off; return NEO.rom; }
    int s = page_slot[pg] - 1;
    if (s < 0) {
        s = NEO.page_next; NEO.page_next = (NEO.page_next + 1) % NEO.page_slots;
        if (slot_page[s] >= 0) page_slot[slot_page[s]] = 0;
        NEO.rom_fetch(NEO.page_buf + ((uint32_t)s << 12), pg << 12, 4096); NEO.page_fetches++;
        slot_page[s] = (int32_t)pg; page_slot[pg] = (int16_t)(s + 1);
    }
    return NEO.page_buf + ((uint32_t)s << 12) + (off & 4095);
}
/* the fixed 1 MB too: resident below rom_resident, paged above (every
 * reader takes 2 bytes at an even address: never across a page) */
static const uint8_t *rom_at(uint32_t off) { return off < NEO.rom_resident ? NEO.rom + off : rom_far(off); }
/* the same without a call when the page is cached (0 otherwise: rom_at) */
static inline __attribute__((always_inline)) const uint8_t *rom_hit(uint32_t off) {
    if (off < NEO.rom_resident) return NEO.rom + off;
    int s = page_slot[off >> 12] - 1;     /* off < 8 MB here (fixed 1 MB, banks) */
    return s >= 0 ? NEO.page_buf + ((uint32_t)s << 12) + (off & 4095) : 0;
}
static const uint8_t *code_ptr(uint32_t a) {
    a &= 0xffffff;
    if (a < 0x80) return (NEO.latch & 2) ? rom_at(a) : NEO.bios + a;
    if (a < 0x100000) return rom_at(a);
    if (a >= 0x100000 && a < 0x200000) return NEO.ram + (a & 0xffff);
    if (a >= 0x200000 && a < 0x300000) {
        uint32_t off = NEO.bank_base + (a & 0xfffff);
        return rom_at(off);
    }
    if (a >= 0xc00000 && a < 0xd00000) return NEO.bios + (a & 0x1ffff);
    return 0;
}
static uint16_t opcode_at(uint32_t pc) { const uint8_t *p = code_ptr(pc); return p ? (uint16_t)(p[0] << 8 | p[1]) : 0; }
/* program words for the 68000 interpreter (tools/recomp/m68k_interp.h) */
uint16_t neo_code_word(uint32_t a) { return opcode_at(a); }
int neo_mc_path(uint32_t pc, uint64_t total) {
    unsigned h = handler_of[opcode_at(pc)];
    for (uint32_t i = irqt_first[h]; i < irqt_first[h + 1]; i++) if (irqt_path[i][0] == total) return (int)i;
    return -1;
}
/* offset of data access k of the instruction at pc; -1 if unknown or path-dependent */
int neo_mc_access_offset(uint32_t pc, int k, int *is_write) {
    unsigned h = handler_of[opcode_at(pc)];
    int off = -1;
    for (uint32_t i = irqt_first[h]; i < irqt_first[h + 1]; i++) {
        if (irqt_path[i][6] <= k) continue;
        int o = irqt_access[irqt_path[i][5] + k];
        if (off >= 0 && o != off) return -1;
        off = o;
    }
    if (off < 0) return -1;
    if (is_write) *is_write = (off & 0x8000) != 0;
    return off & 0x7fff;
}
/* last bus-access end at or before offset off (0 = the instruction start):
 * the latest point at which MAME can have run a timer before this access */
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

/* ---- time of the access in progress ----
 * Every access is counted (k-th data access of the instruction); its offset
 * in the instruction (microcode tables) is only looked up when the access
 * needs a time (I/O), so RAM and ROM accesses stay cheap. */
/* acc_key: the R.ipc word (PC and access count) acc_off and acc_seen were
 * looked up for; the lookup is pure, so the same word gives the same answer */
static int acc_off, acc_seen; static uint32_t acc_key = 0xffffffffu;
/* the instruction's data accesses so far: R.ipc's top byte (the recompiled
 * code clears it by storing the PC at every instruction start, as
 * m68k_mark_start does) */
static inline __attribute__((always_inline)) void access_begin(void) { R.ipc += 0x01000000u; }
static struct { uint32_t pc; int16_t k, off, seen; } acc_cache[4096];   /* (pc, k) -> offsets: the lookups are pure */
static void acc_compute(void) {
    if (R.ipc == acc_key) return;
    acc_key = R.ipc;
    int k = (int)(R.ipc >> 24) - 1; uint32_t ipc = M68K_IPC();
    unsigned h = (((ipc >> 1) ^ (ipc >> 13)) * 4u + (unsigned)k) & 4095u;
    if (acc_cache[h].pc == ipc + 1 && acc_cache[h].k == k) { acc_off = acc_cache[h].off; acc_seen = acc_cache[h].seen; return; }
    acc_off = neo_mc_access_offset(ipc, k, 0);
    acc_seen = acc_off >= 0 ? seen_offset(ipc, acc_off) : -1;
    acc_cache[h].pc = ipc + 1; acc_cache[h].k = (int16_t)k; acc_cache[h].off = (int16_t)acc_off; acc_cache[h].seen = (int16_t)acc_seen;
}
static uint64_t acc_time(void) {           /* current count */
    acc_compute();
    if (acc_off < 0) { NEO.unmodelled = 0x80000000u | M68K_IPC(); return m68k_istart(); }
    return m68k_istart() + (uint64_t)acc_off;
}
static uint64_t acc_seen_time(void) {
    acc_compute();
    if (acc_seen < 0) { NEO.unmodelled = 0x80000000u | M68K_IPC(); return m68k_istart(); }
    return m68k_istart() + (uint64_t)acc_seen;
}
uint64_t neo_hw_now(void) { return NEO.origin + acc_time(); }
uint64_t neo_hw_seen(void) { return NEO.origin + acc_seen_time(); }
int neo_hw_vpos(uint64_t abs) {       /* screen line at line 240 at power-on (screen.cpp vpos) */
    return (int)((240u + (abs % NEO_FRAME_CYCLES) / NEO_LINE_CYCLES) % 264u);
}

/* ---- timers ---- */
/* Next poll of the recompiled code (R.left reaches 0): the next vertical
 * blank, the watchdog, or at once when an interrupt is pending and not
 * masked. An interrupt pending under the mask needs no poll until the mask
 * changes (set_sr calls m68k_mask_changed). at_poll: called by the poll of
 * an instruction boundary that goes on; a pending, unmasked interrupt is
 * then polled again at the next boundary (cur + 1: every 68000 instruction
 * takes 4 cycles or more). */
static void rearm_at(int at_poll) {
    unsigned lvl = (R.sys >> 8) & 7;
    int now = (NEO.vbl_pending && 1 > lvl) || (NEO.irq3_pending && 3 > lvl);
    /* IRQ1 pending under the mask: a poll at the next frame end, so that code running with the mask up and no
     * hardware access (the BIOS's tests) still hands each frame over at its poll, not all of them at its next
     * access (the poll runs raise_until and frames_until, which every access runs first anyway: nothing the
     * 68000 sees changes) */
    uint64_t fe = (NEO.frame_no + 1) * (uint64_t)NEO_FRAME_CYCLES;
    uint64_t t = now ? 0 : NEO.vbl_pending ? (fe > NEO.origin ? fe - NEO.origin : 0) : NEO.next_vbl;
    t = t < NEO.watchdog_at ? t : NEO.watchdog_at;
    if (at_poll && t <= m68k_cycles()) t = m68k_cycles() + 1;
    m68k_set_irq_at(t);
}
static void rearm(void) { rearm_at(0); }
void m68k_mask_changed(void) { rearm(); }
static void raise_until(uint64_t t) {
    while (NEO.next_vbl <= t) {
        /* the 68000's count when MAME's timer raises IRQ1: VBL_AT, or one
         * less when a slice ended in the cycle before (neo_sched.h) */
#ifdef N64
        uint32_t t0 = TICKS_READ();
#endif
        uint64_t at = sched_vbl(NEO.origin + NEO.next_vbl - VBL_AT) - NEO.origin;
#ifdef N64
        neo_sched_ticks += TICKS_READ() - t0;
#endif
        if (NEO.vbl_early) at = NEO.next_vbl - (NEO.vbl_early((NEO.origin + NEO.next_vbl) / NEO_FRAME_CYCLES) != 0);
        if (!NEO.vbl_pending) {
            NEO.vbl_pending = 1; NEO.pend_at = at; NEO.pend_early = at + 1 == NEO.next_vbl;
            NEO.pend_frame = (NEO.origin + NEO.next_vbl) / NEO_FRAME_CYCLES;
        }
        NEO.next_vbl += NEO_FRAME_CYCLES;
    }
}
static void aa_until(uint64_t t) {          /* neosprite auto_animation_timer_callback */
    while (NEO.next_aa <= t) {
        if (NEO.aa_frame == 0) { NEO.aa_frame = NEO.aa_speed; NEO.aa_counter++; }
        else NEO.aa_frame--;
        NEO.next_aa += NEO_FRAME_CYCLES;
    }
}
static uint64_t next_at(uint64_t phase) {   /* first power-on cycle phase + k*frame after the origin, in the current count */
    uint64_t p = (phase + NEO_FRAME_CYCLES - NEO.origin % NEO_FRAME_CYCLES) % NEO_FRAME_CYCLES;
    return p;
}

/* ---- video frames for lane B ---- */
/* wlog's test for a frame end before the access, worked out once a frame:
 * (frame_no + 1) * 202752 <= origin + istart + 0x7fff  <=>  istart >= wlog_at
 * (0 when the frame ends within 0x7fff cycles of the origin); wlog_buf is
 * NEO.wlog (neo_hw_frame_log). Kept together: one cache line for the test. */
static struct { uint64_t at; lspc_write_t *buf; } wl;
static void wlog_limit(void) {
    uint64_t end = (NEO.frame_no + 1) * (uint64_t)NEO_FRAME_CYCLES;
    wl.at = end >= NEO.origin + 0x7fff ? end - NEO.origin - 0x7fff : 0;
}
static void snapshot(void) {
    /* the 8-word lines written since the last snapshot (a bit each) */
    for (unsigned w = 0; w < sizeof NEO.dirty_vram / sizeof NEO.dirty_vram[0]; w++) {
        uint32_t m = NEO.dirty_vram[w];
        if (!m) continue;
        NEO.dirty_vram[w] = 0;
        do {
            unsigned l = w * 32 + (unsigned)__builtin_ctz(m); m &= m - 1;
            memcpy(NEO.snap_vram + 8 * l, NEO.vram + 8 * l, 16);
        } while (m);
    }
    for (unsigned b = 0; b < sizeof NEO.dirty_pal; b++)
        if (NEO.dirty_pal[b]) { NEO.dirty_pal[b] = 0; memcpy(NEO.snap_pal + 64 * b, NEO.pal + 64 * b, 128); }
    NEO.snap_aa_counter = NEO.aa_counter; NEO.snap_aa_disabled = NEO.aa_disabled;
    NEO.snap_fix = (NEO.latch >> 5) & 1; NEO.snap_latch = NEO.latch;
}
/* frames that ended before power-on cycle abs: hand them over */
static void frames_until(uint64_t abs) {
    while ((NEO.frame_no + 1) * (uint64_t)NEO_FRAME_CYCLES <= abs) {
        /* the auto-animation timer up to the frame's end before frame_end (the
         * same steps as after it): NEO.aa_counter is then the counter the
         * frame's picture was drawn with (stepped at line 256; lane B's
         * kof_main.c, capture_video.lua's end state) */
        uint64_t b = (NEO.frame_no + 1) * (uint64_t)NEO_FRAME_CYCLES;
        if (b >= NEO.origin) aa_until(b - NEO.origin);
        if (NEO.frame_end) NEO.frame_end(&NEO);
        NEO.frame_no++; NEO.nw = 0; NEO.wlost = 0;
        snapshot();
        wlog_limit();
    }
}
void neo_hw_lspc_state(lspc_state_t *st) {
    st->vram = NEO.snap_vram; st->aa_counter = NEO.snap_aa_counter;
    st->aa_disabled = NEO.snap_aa_disabled; st->fix_source = NEO.snap_fix; st->follows = 0; st->fix_dirty = 0; st->fix_known = 0; st->wcount_ok = 0; st->wsplit = 0;
}
static void wlog(uint8_t kind, uint16_t addr, uint16_t data) {
    /* a frame can only end before this access if it ends before the
     * instruction start + the largest access offset (15 bits) */
    if (m68k_istart() >= wl.at) frames_until(NEO.origin + acc_time());
    if (!wl.buf) return;
    if (NEO.nw >= NEO.wmax) { NEO.wlost++; return; }
    /* frames_until put the frame start at frame_no * 202752 <= now: no 64-bit modulo */
    unsigned v = (240u + (unsigned)(NEO.origin + acc_time() - NEO.frame_no * (uint64_t)NEO_FRAME_CYCLES) / NEO_LINE_CYCLES) % 264u;
    lspc_write_t *w = &NEO.wlog[NEO.nw++];
    w->line = (int16_t)(v >= 240 ? (int)v - 264 : (int)v); w->kind = kind; w->addr = addr; w->data = data;
    w->old = kind == LSPC_W_VRAM ? NEO.vram[addr] : 0;   /* (the callers write VRAM after this) */
}
void neo_hw_frame_log(lspc_write_t *buf, int max) { NEO.wlog = wl.buf = buf; NEO.wmax = max; NEO.nw = 0; NEO.wlost = 0; }

/* ---- input ports (neogeo.cpp INPUT_PORTS_START(neogeo), ngarcade_base_state
 * in0_edge_joy_r / in1_edge_joy_r / startsel_edge_joy_r, neogeo_joy_ac,
 * get_memcard_status) ---- */
uint16_t neo_hw_port_word(uint32_t addr, const neo_inputs_t *in) {
    switch (addr) {
    case 0x300000: return (uint16_t)((uint8_t)~in->joy[0] << 8 | (uint8_t)~in->dsw);   /* edge in0 & empty ctrl1 (0xff), DSW */
    case 0x300080: return (uint16_t)(0xff00 | (in->test ? 0 : 0x80));                  /* JAMMA sense (active high) 0 */
    case 0x340000: return (uint16_t)((uint8_t)~in->joy[1] << 8 | 0xff);
    case 0x380000: {
        /* START port 0xfa | start1 | start2 (active low), | ~0x05; the empty
         * control ports give 0xff and change nothing; memory card absent: 7 */
        unsigned ss = 0xfa | ((in->start & 1) ? 0 : 1) | ((in->start & 2) ? 0 : 4);
        unsigned sel = (ss | ~0x05u) & 0x0f;
        return (uint16_t)(0x8000 | 0x7000 | sel << 8 | 0xff);
    }
    case 0x320000:                                                                 /* 4-slot sense (active high) 0 */
        return (uint16_t)(0x18 | ((in->coin & 1) ? 0 : 1) | ((in->coin & 2) ? 0 : 2) | (in->service ? 0 : 4));
    }
    return 0xffff;
}

/* ---- devices ---- */
static void latch_w(uint32_t a) {             /* hc259 write_a3: bit (a>>1)&7, value (a>>4)&1 */
    unsigned bit = (a >> 1) & 7, val = (a >> 4) & 1;
    NEO.latch = (uint8_t)((NEO.latch & ~(1u << bit)) | (val << bit));
    if (bit == 5 && NEO.audio_rom) sched_68k_event(neo_hw_now(), NEO.audio_rom, val);   /* set_use_cart_audio */
    wlog(LSPC_W_LATCH, (uint16_t)bit, (uint16_t)val);
}
static void bank_w(uint16_t data) {           /* neogeo.cpp write_banksel */
    NEO.bank_base = neo_bank_base_of(data);
}
static uint16_t video_control(void) {         /* neogeo_v.cpp get_video_control */
    aa_until(acc_seen_time());
    unsigned v = (unsigned)neo_hw_vpos(NEO.origin + acc_time()) + 0x100;
    if (v >= 0x200) v -= 264;
    return (uint16_t)(v << 7 | (NEO.aa_counter & 7));
}
static __attribute__((noinline)) void vram_data_w(uint16_t data) {   /* video_register_w, offset 1 */
    wlog(LSPC_W_VRAM, NEO.vram_offset, data);
    NEO.vram[NEO.vram_offset] = data; NEO.dirty_vram[NEO.vram_offset >> 8] |= 1u << ((NEO.vram_offset >> 3) & 31);
    NEO.vram_offset = (uint16_t)((NEO.vram_offset & 0x8000) | ((NEO.vram_offset + NEO.vram_modulo) & 0x7fff));
    NEO.vram_read = NEO.vram[NEO.vram_offset];
}
static void video_w(uint32_t a, uint16_t data, uint16_t mask) {   /* video_register_w */
    if (mask == 0x00ff) return;
    if (mask == 0xff00) data = (uint16_t)((data & 0xff00) | (data >> 8));
    switch ((a >> 1) & 7) {
    case 0: NEO.vram_offset = (data & 0x8000) ? (data & 0x87ff) : data; NEO.vram_read = NEO.vram[NEO.vram_offset]; break;
    case 1: vram_data_w(data); break;
    case 2: NEO.vram_modulo = data; break;
    case 3:
        wlog(LSPC_W_MODE, 0, data);
        aa_until(acc_seen_time());
        NEO.aa_speed = (uint8_t)(data >> 8); NEO.aa_disabled = (data & 8) != 0;
        NEO.irq2ctrl = data & 0xf0;
        if (NEO.irq2ctrl & 0x10) NEO.unmodelled = 0x3c0006;     /* display position interrupt */
        break;
    case 4: case 5: break;                    /* display counter: IRQ2 unused by kof98 */
    case 6:                                   /* acknowledge */
        raise_until(acc_seen_time());
        if (data & 4) NEO.vbl_pending = 0;
        if (data & 1) NEO.irq3_pending = 0;
        rearm();
        break;
    case 7: break;
    }
}
static uint16_t video_r(uint32_t a, uint16_t mask) {
    if (mask == 0x00ff) { NEO.unmodelled = a; return 0; }   /* LSB only: MAME's unmapped_r */
    switch ((a >> 1) & 3) {
    case 0: case 1:
        /* 0x8600-0x87ff hold the per-line sprite lists the LSPC itself writes
         * while drawing (neogeo_spr.cpp parse_sprites); not modelled here */
        if (NEO.vram_offset >= 0x8600) { NEO.unmodelled = a; return 0; }
        return NEO.vram_read;
    case 2: return NEO.vram_modulo;
    default: return video_control();
    }
}

/* the byte lanes of the read in progress, for the outside world's callbacks (lane B hook: kof_main.c checks
 * the reply and the ports against the capture on the lanes read; docs/INTEGRATION.md) */
uint16_t neo_hw_read_mask;
static uint16_t read16(uint32_t a, uint16_t mask) {
    neo_hw_read_mask = mask;
    a &= 0xfffffe;
    if (a < 0x80) { const uint8_t *p = code_ptr(a); return (uint16_t)(p[0] << 8 | p[1]); }
    if (a >= 0x100 && a < 0x104) {            /* kof98 protection_r */
        if (NEO.prot_state == 1) return a == 0x100 ? 0x00c2 : 0x00fd;
        if (NEO.prot_state == 2) return a == 0x100 ? 0x4e45 : 0x4f2d;
    }
    const uint8_t *p = (a < 0x300000 || (a >= 0xc00000 && a < 0xd00000)) ? code_ptr(a) : 0;
    if (p) return (uint16_t)(p[0] << 8 | p[1]);
    if (a >= 0xd00000 && a < 0xe00000) return (uint16_t)(NEO.sram[a & 0xffff] << 8 | NEO.sram[(a & 0xffff) + 1]);
    if (a >= 0x400000 && a < 0x800000) return NEO.pal[((NEO.latch & 0x80) ? 0x1000 : 0) + ((a & 0x1fff) >> 1)];
    if (a >= 0x3c0000 && a < 0x3e0000) return video_r(a, mask);
    if (a >= 0x300000 && a < 0x320000) {
        if ((a & 0x80) == 0x80) return NEO.port ? NEO.port(0x300080) : 0xffff;
        return NEO.port ? NEO.port(0x300000) : 0xffff;
    }
    if (a >= 0x320000 && a < 0x340000) {
        /* soundlatch2 is on the high byte (umask 0xff00): a read of the
         * low byte alone (the BIOS polls the calendar's TP bit there) needs
         * no reply, and so no scheduler run: slice() takes the same steps
         * whenever it is called up to a cycle */
        uint16_t hi = (mask & 0xff00) && NEO.sound_reply ? NEO.sound_reply() : 0;
        uint16_t lo = NEO.port ? NEO.port(0x320000) & 0xff : 0xff;
        if (NEO.calendar_r) {                /* uPD4990A TP and DATA OUT (lane B hook) */
            uint8_t b = NEO.calendar_r(neo_hw_now());
            if ((mask & 0x00ff) && ((lo ^ b) & 0xc0)) NEO.calendar_diff++;
            lo = (uint16_t)((lo & 0x3f) | b);
        }
        return (uint16_t)(hi << 8 | lo);
    }
    if (a >= 0x340000 && a < 0x360000) return NEO.port ? NEO.port(0x340000) : 0xffff;
    if (a >= 0x380000 && a < 0x3a0000) return NEO.port ? NEO.port(0x380000) : 0xffff;
    /* unmapped (0x360000-0x37ffff, 0x3a0000-0x3bffff, 0x3e0000-0x3fffff,
     * 0x800000 memory card absent, 0xe00000-): MAME's unmapped_r, the word at
     * the CPU's PC, which for kof98's only such read (clr.b $3a000f: read
     * after both extension words) is the next instruction's opcode */
    {
        /* the length of the instruction at the PC: the interpreter's decoder
         * (tools/recomp/m68k_interp.h, any PC), else the generated table of
         * the translated instructions (built with RECOMP_NO_INTERP) */
        extern uint32_t m68k_insn_length(uint32_t pc) __attribute__((weak));
        extern const uint32_t recomp_insn_pc[] __attribute__((weak)), recomp_insn_count __attribute__((weak));
        extern const uint8_t recomp_insn_len[] __attribute__((weak));
        if (m68k_insn_length) { uint32_t n = m68k_insn_length(M68K_IPC()); if (n) return opcode_at(M68K_IPC() + n); }
        else if (recomp_insn_pc) {
            int lo = 0, hi = (int)recomp_insn_count - 1;
            while (lo <= hi) {
                int mid = (lo + hi) / 2;
                if (recomp_insn_pc[mid] == M68K_IPC()) return opcode_at(M68K_IPC() + recomp_insn_len[mid]);
                if (recomp_insn_pc[mid] < M68K_IPC()) lo = mid + 1; else hi = mid - 1;
            }
        }
        NEO.unmodelled = a;
        return 0;
    }
}
static void write16(uint32_t a, uint16_t d, uint16_t mask) {
    a &= 0xfffffe;
    if (a >= 0x100000 && a < 0x200000) {
        uint8_t *p = NEO.ram + (a & 0xffff);
        if (mask & 0xff00) p[0] = (uint8_t)(d >> 8);
        if (mask & 0x00ff) p[1] = (uint8_t)d;
        return;
    }
    if (a >= 0xd00000 && a < 0xe00000) {     /* save_ram_w: only while unlocked */
        if (!(NEO.latch & 0x40)) return;
        uint8_t *p = NEO.sram + (a & 0xffff);
        if ((a & 0xffff) - NEO.slot_lo < NEO.slot_hi - NEO.slot_lo) NEO.sram_slot_w = 1;   /* (the save, src/kof_main.c) */
        if (mask & 0xff00) p[0] = (uint8_t)(d >> 8);
        if (mask & 0x00ff) p[1] = (uint8_t)d;
        return;
    }
    if (a >= 0x400000 && a < 0x800000) {     /* paletteram_w (word handler: the bus word) */
        uint16_t i = (uint16_t)((a & 0x1fff) >> 1);
        wlog(LSPC_W_PALETTE, i, d);
        NEO.pal[((NEO.latch & 0x80) ? 0x1000 : 0) + i] = d; NEO.dirty_pal[(((NEO.latch & 0x80) ? 0x1000 : 0) + i) >> 6] = 1;
        return;
    }
    if (a >= 0x3c0000 && a < 0x3e0000) { video_w(a, d, mask); return; }
    if (a >= 0x3a0000 && a < 0x3c0000) { if (mask & 0x00ff) latch_w(a | 1); return; }
    if (a >= 0x300000 && a < 0x320000) {     /* watchdog reset_w on the low byte */
        if (mask & 0x00ff) { NEO.watchdog_at = acc_time() + WATCHDOG_SLICE + 1; rearm(); }
        return;
    }
    if (a >= 0x320000 && a < 0x340000) {     /* audio_command_w on the high byte */
        if (mask & 0xff00) {
            /* generic_latch_8_device::write: synchronize (a zero-delay timer
             * at the head: the slice ends at the write), then
             * perfect_quantum(attotime::from_usec(50)) */
            uint64_t now = neo_hw_now();
            sched_sync(now, NEO.sound_latch_sync, (uint8_t)(d >> 8));
            sched_perfect_quantum(now);
            if (NEO.sound_latch) NEO.sound_latch((uint8_t)(d >> 8));
        }
        return;
    }
    if (a >= 0x380000 && a < 0x3a0000) {     /* io_control_w: LEDs, calendar, cards (outputs) */
        /* offset 0x28 (0x380050-0x38005f, low byte): the uPD4990A
         * (src/neo/upd4990a.c); a command that adjusts one of its timers
         * puts it at the head of the list: the slice ends at the write */
        if ((mask & 0x00ff) && ((a >> 1) & 0x78) == 0x28) {
            /* MAME's order: the slices up to the write with the timers as
             * they were, then the write. A write that changes no timer
             * (most: the serial clock and data) leaves the scheduler alone,
             * since slice() takes the same steps whenever it is called up to
             * a cycle (the 68000's next call brings it there); a change an
             * earlier write left for rtc_refresh is taken first, as
             * sched_advance did */
            uint64_t now = neo_hw_now(); uint32_t n = upd4990a_adjusts;
            if (sched_rtc_changed()) sched_advance(now);
            upd4990a_write(now, (uint8_t)d);
            if (sched_rtc_changed()) {
                sched_advance_stale(now);
                if (upd4990a_adjusts != n) sched_abort(now);
            }
        }
        return;
    }
    if (a == 0x20aaaa) {                     /* kof98 protection_w */
        if (d == 0x0090) NEO.prot_state = 1; else if (d == 0x00f0) NEO.prot_state = 2;
        return;
    }
    if (a >= 0x2ffff0 && a < 0x300000) { bank_w(d); return; }
    if (a >= 0x200000 && a < 0x300000) return;   /* other cartridge-space writes: ROM */
    NEO.unmodelled = a;
}

/* 68000 bus: a byte write puts the byte on both halves of the data bus */
/* work RAM and the fixed ROM first (the protection sits at 0x100-0x103, the
 * switchable vectors below 0x80) */
/* The work RAM and a cached P ROM page are read and written without a
 * call or a stack frame; everything else goes to the *_far functions. */
static __attribute__((noinline)) uint8_t mr8_far(uint32_t a) {
    if (a >= 0x104 && a < 0x100000) return *rom_at(a);
    uint16_t m = (a & 1) ? 0x00ff : 0xff00;
    uint16_t w = read16(a, m);
    return (a & 1) ? (uint8_t)w : (uint8_t)(w >> 8);
}
static __attribute__((noinline)) uint16_t mr16_far(uint32_t a) {
    if (a >= 0x104 && a < 0x100000) { const uint8_t *p = rom_at(a); return (uint16_t)(p[0] << 8 | p[1]); }
    return read16(a, 0xffff);
}
static __attribute__((noinline)) void mw8_far(uint32_t a, uint8_t v) { write16(a, (uint16_t)(v << 8 | v), (a & 1) ? 0x00ff : 0xff00); }
static __attribute__((noinline)) void mw16_far(uint32_t a, uint16_t v) { write16(a, v, 0xffff); }
uint8_t mr8(uint32_t a) {
    access_begin();
    a &= 0xffffff;
    if ((a & 0xf00000) == 0x100000) return NEO.ram[a & 0xffff];
    if (a >= 0x104 && a < 0x100000) { const uint8_t *p = rom_hit(a); if (p) return *p; }
    /* the switchable 1 MB (read16: code_ptr, the same bytes) */
    if ((a & 0xf00000) == 0x200000) { const uint8_t *p = rom_hit(NEO.bank_base + (a & 0xfffff)); if (p) return *p; }
    return mr8_far(a);
}
uint16_t mr16(uint32_t a) {
    access_begin();
    a &= 0xfffffe;
    if ((a & 0xf00000) == 0x100000) { const uint8_t *p = NEO.ram + (a & 0xffff); return (uint16_t)(p[0] << 8 | p[1]); }
    if (a >= 0x104 && a < 0x100000) { const uint8_t *p = rom_hit(a); if (p) return (uint16_t)(p[0] << 8 | p[1]); }
    if ((a & 0xf00000) == 0x200000) { const uint8_t *p = rom_hit(NEO.bank_base + (a & 0xfffff)); if (p) return (uint16_t)(p[0] << 8 | p[1]); }
    return mr16_far(a);
}
void mw8(uint32_t a, uint8_t v) {
    access_begin();
    a &= 0xffffff;
    if ((a & 0xf00000) == 0x100000) { NEO.ram[a & 0xffff] = v; return; }
    mw8_far(a, v);
}
void mw16(uint32_t a, uint16_t v) {
    access_begin();
    a &= 0xfffffe;
    if ((a & 0xf00000) == 0x100000) { uint8_t *p = NEO.ram + (a & 0xffff); p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; return; }
    /* a word to the VRAM data register (0x3c0002 and its mirrors up to
     * 0x3dffff): write16 -> video_w offset 1 without the range tests */
    if ((a & 0xfe000e) == 0x3c0002) { vram_data_w(v); return; }
    mw16_far(a, v);
}
#ifdef M68K_BUS32
/* 68000 long accesses (m68k_rt.h): the two word accesses, high word first.
 * Both words in work RAM or in the same cached ROM: read or written here
 * (no side effects, no time looked up; the instruction's access count goes
 * up by two as with two calls); anything else: mr16 / mw16 twice. */
/* a big-endian long at any even address (the N64: lwl / lwr, swl / swr) */
static inline __attribute__((always_inline)) uint32_t be32_rd(const uint8_t *p) {
    uint32_t v; memcpy(&v, p, 4);
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    v = __builtin_bswap32(v);
#endif
    return v;
}
static inline __attribute__((always_inline)) void be32_wr(uint8_t *p, uint32_t v) {
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    v = __builtin_bswap32(v);
#endif
    memcpy(p, &v, 4);
}
uint32_t mr32(uint32_t a) {
    uint32_t m = a & 0xfffffe;
    if ((m & 0xf00000) == 0x100000 && (m & 0xffff) != 0xfffe) {
        R.ipc += 0x02000000u; return be32_rd(NEO.ram + (m & 0xffff));
    }
    const uint8_t *p = 0, *q = 0;
    if (m >= 0x104 && m < 0xffffe) { p = rom_hit(m); q = rom_hit(m + 2); }
    else if ((m & 0xf00000) == 0x200000 && (m & 0xfffff) != 0xffffe) {
        p = rom_hit(NEO.bank_base + (m & 0xfffff)); q = rom_hit(NEO.bank_base + (m & 0xfffff) + 2);
    }
    if (p && q) { R.ipc += 0x02000000u; return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)q[0] << 8 | q[1]; }
    uint32_t h = mr16(a); return h << 16 | mr16(a + 2);
}
void mw32(uint32_t a, uint32_t v) {
    uint32_t m = a & 0xfffffe;
    if ((m & 0xf00000) == 0x100000 && (m & 0xffff) != 0xfffe) {
        R.ipc += 0x02000000u; be32_wr(NEO.ram + (m & 0xffff), v); return;
    }
    mw16(a, (uint16_t)(v >> 16)); mw16(a + 2, (uint16_t)v);
}
#endif

/* ---- interrupts and reset ---- */
/* MAME takes the pending IRQ1 (raised at count pend) at this instruction */
static int vbl_take(uint64_t pend, uint64_t total) {
    if (pend <= m68k_istart()) return 1;
    int p = neo_mc_path(M68K_IPC(), total);
    if (p < 0 || irqt_path[p][1] == 0xffff) { NEO.unmodelled = 0x40000000u | M68K_IPC(); return 1; }
    return m68k_istart() + irqt_path[p][1] >= pend;
}
int recomp_irq_poll(uint32_t pc) {
    uint64_t total = m68k_cycles() - m68k_istart();
    if (m68k_cycles() >= NEO.watchdog_at) { NEO.want_reset = 1; return 1; }
    raise_until(m68k_cycles());
    frames_until(NEO.origin + m68k_cycles());
    if (NEO.irq3_pending && 3 > ((R.sys >> 8) & 7)) NEO.unmodelled = 0x20000000u | M68K_IPC();   /* IRQ3 taken: not modelled */
    if (NEO.vbl_pending && 1 > ((R.sys >> 8) & 7)) {
        int take = vbl_take(NEO.pend_at, total);
        /* the early raise mattered: an interrupt check at its very cycle */
        if (take && NEO.pend_early && !vbl_take(NEO.pend_at + 1, total)) {
            NEO.early_seen++; NEO.pend_early = 0;
            if (NEO.vbl_note) NEO.vbl_note(NEO.pend_frame);
        }
        if (take) { NEO.want_irq = 1; return 1; }
    }
    m68k_mark_start(pc);
    rearm_at(1);
    return 0;
}
uint32_t neo_hw_take_irq(uint32_t ret) {
    NEO.want_irq = 0;
    uint64_t b = m68k_cycles();
    uint32_t old = get_sr();
    set_sr((old & 0x1f) | 0x2100);
    push32(ret); push16((uint16_t)old);
    uint32_t pc = mr32(25 * 4) & 0xffffff;
    m68k_set_cycles(b + 50 + (15 - b % 10) % 10);          /* 44 + VPA wait (E clock) */
    m68k_mark_start(pc); rearm();
    return pc;
}
uint32_t neo_hw_reset(void) {
    NEO.want_reset = 0;
    /* MAME's soft reset: the count restarts at the CPU's local time when the
     * watchdog timer fired (watchdog_at - 1 = kick + 1622014; docs/CPU.md,
     * pending condition on the scheduler slice) */
    uint64_t fired = NEO.watchdog_at - 1;
    /* the watchdog restarts with the reset (never reached: the BIOS kicks it
     * 62 cycles later) */
    uint64_t wd_left = 2;
    frames_until(NEO.origin + fired);
    aa_until(fired);                               /* timers that ran before the reset */
    raise_until(fired);
    sched_reset(NEO.origin + fired);
    if (NEO.sound_reset) { sched_time_t t = {NEO.origin + fired, 0}; sched_z80_sync(t, NEO.sound_reset, 0); }
    NEO.origin += fired;
    wlog_limit();
    NEO.latch = 0;                                 /* hc259 reset: BIOS vectors, palette bank 0, SRAM locked */
    m68k_set_cycles(RESET_CYCLES);
    set_sr(0x2700);
    R.a[7] = mr32(0); uint32_t pc = mr32(4) & 0xffffff;
    NEO.watchdog_at = WATCHDOG_SLICE + wd_left;
    NEO.next_vbl = next_at(VBL_AT); while (NEO.next_vbl <= m68k_cycles()) NEO.next_vbl += NEO_FRAME_CYCLES;
    NEO.next_aa = next_at(AA_AT);
    m68k_mark_start(pc); rearm();
    return pc;
}
void neo_hw_init(const uint8_t *rom, uint32_t rom_size, const uint8_t *bios) {
    memset(&NEO, 0, sizeof NEO);
    NEO.rom = rom; NEO.rom_size = rom_size; NEO.rom_resident = rom_size; NEO.bios = bios;
    memset(page_slot, 0, sizeof page_slot); memset(slot_page, 0xff, sizeof slot_page);
    NEO.bank_base = 0x100000;
    NEO.watchdog_at = ~0ull;
    NEO.irq3_pending = 1;
    NEO.next_vbl = VBL_AT; NEO.next_aa = AA_AT;
    memset(NEO.dirty_vram, 0xff, sizeof NEO.dirty_vram); wl.buf = 0; wlog_limit(); memset(NEO.dirty_pal, 1, sizeof NEO.dirty_pal);
    for (unsigned i = 0; i < irqt_ndecode; i++) {          /* MAME init_decode_table */
        uint16_t v = irqt_decode[i][0], m = irqt_decode[i][1], s = irqt_decode[i][2], c = 0;
        do { if (!handler_of[v | c]) handler_of[v | c] = s; c = (uint16_t)(((c | m) + 1) & ~m); } while (c);
    }
    snapshot();
    /* the uPD4990A from power-on (machine_start); its date only reaches
     * port 0x320000 bit 7: the caller sets the capture's with
     * upd4990a_init before running (kof_main.c) or takes the bit from the
     * outside world */
    upd4990a_init(2000, 1, 1, 7, 0, 0, 0);
    sched_init();
    rearm();
}
