/* Chained bench for the recompiled kof98 68000 code (docs/CPU.md,
 * "Temporizacion"). Hand-written, ROM-independent.
 *
 *   chain IMAGE BIOS CAPTURE_DIR FIRST LAST
 *
 * Starts from MAME's state at vertical-blank interrupt FIRST of a capture made
 * by tools/mame/capture_chain.lua and runs the recompiled code on its own up
 * to interrupt LAST: the bench decides when each interrupt and the watchdog
 * reset happen, from the models below, and at every interrupt entry compares
 * registers, MAME's totalcycles, work RAM, backup RAM, vector mapping and
 * bank with the capture; the I/O access sequence must match throughout
 * (reads return the logged values, writes must equal the log).
 *
 * Models (MAME 0.264 source, see docs/CPU.md):
 *  - vertical blank (neogeo.cpp): IRQ1 raised at line 240 + 58 master ticks
 *    after power-on (the screen starts at line 240 at time 0); pending until acknowledged by a write with bit 2 to
 *    0x3c000c; it survives a reset.
 *  - sampling (m68000-sdf.cpp microcode, tables from tools/m68k_mame_irq.py):
 *    taken after the first instruction X with start(X) + L(X) >= raise time.
 *  - exception: 44 cycles + VPA wait (vpa_sync, E clock = cycle count / 10)
 *    = 50 + ((5 - B) mod 10) cycles, B = its start.
 *  - watchdog (neogeo.cpp, watchdog.cpp): reset 3244030 master ticks
 *    (1622015 CPU cycles) after the last write to 0x300001; the CPU stops at
 *    the first bus-access end at or after that time and MAME's soft reset
 *    starts the cycle count again from 0 (diexec.cpp interface_pre_reset) at
 *    the CPU's local time, kick + 1622014 (see the reset below); the reset
 *    microcode takes 34 cycles.
 *  - vertical blank in CPU cycles: the timer is at k*frame + 58 ticks =
 *    (k*202752 + 29) cycles - 29 as; the scheduler's cycle count
 *    (divu_64x32 of delta >> 6 by 83333333333 >> 6, schedule.cpp/diexec.cpp)
 *    rounds that up to 29 + k*202752 for any slice longer than 5 cycles. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "m68k_rt.h"

m68k_t R;
uint32_t recomp_step(uint32_t pc);

#define P 202752ull
#define WATCHDOG 1622015ull
#define VBL 29ull

static uint8_t rom[0x600000], bios[0x20000], ram[0x10000], sram[0x10000];
static unsigned bank;
static uint8_t vec[0x80];
static int prot;
static const uint8_t prot_hdr[4] = {0x00, 0xc2, 0x00, 0xfd};

typedef struct { char rw; uint32_t a, d; uint64_t c; } io_t;
static io_t *io; static long nio, pio;
typedef struct { uint32_t r[19]; uint64_t cyc; long iopos; } in_t;    /* d0-d7 a0-a7 usp sr pc */
static in_t *ins; static int nin;
static long reset_iopos = -1;
static long fails;
static const char *capdir;

/* interrupt / watchdog state */
static uint64_t abs_origin;            /* power-on cycle of the current count's 0 */
static uint64_t next_A;                /* next vertical-blank raise, current count */
static int pending; static uint64_t pend_A;
static uint64_t watchdog_at;
static int want_irq, want_reset; static uint64_t reset_stop;

extern const uint16_t irqt_decode[][3]; extern const unsigned irqt_ndecode;
extern const uint32_t irqt_first[]; extern const uint16_t irqt_path[][7];
extern const uint16_t irqt_checks[]; extern const unsigned irqt_nhandlers;
static uint16_t handler_of[0x10000];

static void failf(const char *fmt, uint32_t a, uint32_t b, uint32_t c) {
    if (fails++ < 30) { fprintf(stderr, "MISMATCH "); fprintf(stderr, fmt, a, b, c); fprintf(stderr, " (io entry %ld, cyc %llu)\n", pio, (unsigned long long)m68k_cycles()); }
    if (fails > 1000) { fprintf(stderr, "too many mismatches, giving up\n"); exit(1); }
}
static void fatal(const char *m, uint32_t a) { fprintf(stderr, "UNMODELLED: %s %06X at cyc %llu\n", m, a, (unsigned long long)m68k_cycles()); exit(1); }

/* microcode paths of the opcode at pc */
static uint16_t opcode_at(uint32_t pc);
static int paths_of(uint32_t pc, int *first, int *end) {
    unsigned h = handler_of[opcode_at(pc)];
    *first = (int)irqt_first[h]; *end = (int)irqt_first[h + 1];
    return *end > *first;
}
static int path_for(uint32_t pc, uint64_t total) {
    int f, e; if (!paths_of(pc, &f, &e)) return -1;
    for (int i = f; i < e; i++) if (irqt_path[i][0] == total) return i;
    return -1;
}
static uint64_t write_time(void) {   /* start of the write access of the instruction in progress */
    int f, e; if (!paths_of(R.ipc, &f, &e)) fatal("write timing unknown", R.ipc);
    uint16_t w = irqt_path[f][2];
    for (int i = f; i < e; i++) if (irqt_path[i][2] != w) fatal("write timing depends on path", R.ipc);
    if (w == 0xffff) fatal("no write in microcode", R.ipc);
    return m68k_istart() + w;
}
static void raise_until(uint64_t t) {
    while (next_A <= t) { if (!pending) { pending = 1; pend_A = next_A; } next_A += P; }
}
/* next poll (as src/neo/neo_hw.c rearm_at) */
static void rearm_at(int at_poll) {
    int now = pending && 1 > ((R.sys >> 8) & 7);
    uint64_t t = now ? 0 : pending ? ~0ull : next_A;
    t = t < watchdog_at ? t : watchdog_at;
    if (at_poll && t <= m68k_cycles()) t = m68k_cycles() + 1;
    m68k_set_irq_at(t);
}
static void rearm(void) { rearm_at(0); }
void m68k_mask_changed(void) { rearm(); }

/* memory map (as tools/recomp/bench.c) */
static int is_io(uint32_t a) { return (a >= 0x300000 && a < 0x400000) || (a >= 0x400000 && a < 0x402000); }
static uint32_t io_read(uint32_t a, int bytes) {
    if (pio >= nio || io[pio].rw != 'R' || io[pio].a != a) {
        failf("io-read addr=%06X log=%06X%c", a, pio < nio ? io[pio].a : 0, pio < nio ? io[pio].rw : '-');
        return 0;
    }
    uint32_t d = io[pio++].d;
    return bytes == 1 ? (d & 0xff) : (d & 0xffff);
}
static void io_write(uint32_t a, uint32_t d, int bytes) {
    uint32_t m = bytes == 1 ? 0xff : 0xffff;
    if (pio >= nio || io[pio].rw != 'W' || io[pio].a != a || (io[pio].d & m) != (d & m)) {
        failf("io-write addr=%06X data=%X log=%X", a, d, pio < nio ? io[pio].d : 0xdead);
        if (pio < nio && io[pio].a == a) pio++;
        return;
    }
    if (getenv("CHAIN_WTIME")) {
        int f, e; if (paths_of(R.ipc, &f, &e) && irqt_path[f][2] != 0xffff) {
            uint64_t t = m68k_istart() + irqt_path[f][2];
            if (t != io[pio].c) fprintf(stderr, "write time %06X pc=%06X got=%llu mame=%llu\n", a, R.ipc, (unsigned long long)t, (unsigned long long)io[pio].c);
        }
    }
    pio++;
    if (a >= 0x2ffff0 && a < 0x300000) bank = d;
    if (a == 0x20aaaa && (d & m) == 0x90) prot = 1;
    if (a == 0x20aaaa && (d & m) == 0xf0) prot = 0;
    if (a == 0x3a0003) memcpy(vec, bios, sizeof vec);   /* REG_SWPBIOS */
    if (a == 0x3a0013) memcpy(vec, rom, sizeof vec);    /* REG_SWPROM */
    if (a >= 0x300000 && a < 0x320000 && (bytes == 2 || (a & 1))) {     /* watchdog kick */
        watchdog_at = write_time() + WATCHDOG; rearm();
    }
    if (a >= 0x3c0000 && a < 0x3e0000) {
        if ((a & 0xe) == 0xc) {                          /* interrupt acknowledge */
            raise_until(write_time());
            if (d & 4) pending = 0;
            if (d & 3) { /* IRQ3 / display position: never raised in this model */ }
            rearm();
        }
        if ((a & 0xe) == 0x6 && (d & 0x10)) fatal("display position interrupt enabled", d);
    }
}
static uint8_t *mem(uint32_t a, int write) {
    a &= 0xffffff;
    if (a < 0x80) return write ? NULL : &vec[a];
    if (prot && a >= 0x100 && a < 0x104) return write ? NULL : (uint8_t *)&prot_hdr[a - 0x100];
    if (a < 0x100000) return write ? NULL : &rom[a];
    if (a >= 0x100000 && a < 0x200000) return &ram[a & 0xffff];
    if (a >= 0x200000 && a < 0x300000) return write ? NULL : &rom[0x100000 * (1 + bank) + (a & 0xfffff)];
    if (a >= 0xc00000 && a < 0xd00000) return write ? NULL : &bios[a & 0x1ffff];
    if (a >= 0xd00000 && a < 0xe00000) return &sram[a & 0xffff];
    return NULL;
}
static uint16_t opcode_at(uint32_t pc) { uint8_t *p = mem(pc, 0); return p ? (uint16_t)(p[0] << 8 | p[1]) : 0; }
uint8_t mr8(uint32_t a) {
    a &= 0xffffff;
    if (is_io(a)) return (uint8_t)io_read(a, 1);
    uint8_t *p = mem(a, 0);
    if (!p) { failf("read-unmapped %06X%X%X", a, 0, 0); return 0; }
    return *p;
}
uint16_t mr16(uint32_t a) {
    a &= 0xffffff;
    if (is_io(a)) return (uint16_t)io_read(a, 2);
    uint8_t *p = mem(a, 0);
    if (!p) { failf("read-unmapped %06X%X%X", a, 0, 0); return 0; }
    return (uint16_t)(p[0] << 8 | p[1]);
}
void mw8(uint32_t a, uint8_t v) {
    a &= 0xffffff;
    if (is_io(a) || (a >= 0x200000 && a < 0x300000)) { io_write(a, v, 1); return; }
    uint8_t *p = mem(a, 1);
    if (!p) { failf("write-unmapped %06X=%X%X", a, v, 0); return; }
    *p = v;
}
void mw16(uint32_t a, uint16_t v) {
    a &= 0xffffff;
    if (is_io(a) || (a >= 0x200000 && a < 0x300000)) { io_write(a, v, 2); return; }
    uint8_t *p = mem(a, 1);
    if (!p) { failf("write-unmapped %06X=%X%X", a, v, 0); return; }
    p[0] = v >> 8; p[1] = (uint8_t)v;
}

/* boundary after instruction R.ipc (started m68k_istart(), ended m68k_cycles()) */
int recomp_irq_poll(uint32_t pc) {
    uint64_t total = m68k_cycles() - m68k_istart();
    if (m68k_cycles() >= watchdog_at) {
        int p = path_for(R.ipc, total);
        if (p < 0) fatal("watchdog: no microcode path", R.ipc);
        uint64_t stop = 0;
        for (int k = 0; k < irqt_path[p][4]; k++) {
            uint64_t t = m68k_istart() + irqt_checks[irqt_path[p][3] + k];
            if (t >= watchdog_at) { stop = t; break; }
        }
        if (!stop) {          /* first bus access of the next instruction */
            int f, e; if (!paths_of(pc, &f, &e)) fatal("watchdog: next instruction unknown", pc);
            uint16_t c0 = irqt_checks[irqt_path[f][3]];
            for (int i = f; i < e; i++) if (irqt_checks[irqt_path[i][3]] != c0) fatal("watchdog: path-dependent", pc);
            stop = m68k_cycles() + c0;
        }
        want_reset = 1; reset_stop = stop;
        return 1;
    }
    raise_until(m68k_cycles());
    if (pending && 1 > ((R.sys >> 8) & 7)) {
        int take = pend_A <= m68k_istart();
        if (!take) {
            int p = path_for(R.ipc, total);
            if (p < 0 || irqt_path[p][1] == 0xffff) fatal("interrupt sampling point unknown", R.ipc);
            take = m68k_istart() + irqt_path[p][1] >= pend_A;
        }
        if (take) { want_irq = 1; return 1; }
    }
    m68k_mark_start(pc);
    rearm_at(1);
    return 0;
}

uint32_t m68k_exception(uint32_t vector, uint32_t return_pc) {
    (void)vector; R.pc = return_pc; return PC_FAULT;
}
void m68k_reset_instruction(void) { fprintf(stderr, "RESET instruction\n"); }

static void load(const char *path, uint8_t *dst, size_t n, int swap) {
    FILE *f = fopen(path, "rb");
    if (!f || fread(dst, 1, n, f) != n) { fprintf(stderr, "cannot read %s\n", path); exit(2); }
    fclose(f);
    if (swap) for (size_t i = 0; i < n; i += 2) { uint8_t t = dst[i]; dst[i] = dst[i + 1]; dst[i + 1] = t; }
}
static uint32_t field(const char *s, const char *k) {
    const char *p = strstr(s, k); return p ? (uint32_t)strtoul(p + strlen(k), NULL, 16) : 0;
}
static void read_log(void) {
    char path[512]; snprintf(path, sizeof path, "%s/debug.log", capdir);
    FILE *f = fopen(path, "r"); if (!f) { perror(path); exit(2); }
    static char line[1024]; long cap = 1 << 20; int icap = 4096;
    io = malloc(sizeof *io * cap); ins = malloc(sizeof *ins * icap);
    static const char *k[19] = {" d0="," d1="," d2="," d3="," d4="," d5="," d6="," d7="," a0="," a1="," a2="," a3="," a4="," a5="," a6="," a7="," usp="," sr="," pc="};
    while (fgets(line, sizeof line, f)) {
        if ((line[0] == 'I' && line[1] == 'O') && (line[2] == 'R' || line[2] == 'W')) {
            if (nio == cap) { cap *= 2; io = realloc(io, sizeof *io * cap); }
            io[nio].rw = line[2]; io[nio].a = field(line, " a="); io[nio].d = field(line, " d=");
            const char *c = strstr(line, " c="); io[nio].c = c ? strtoull(c + 3, NULL, 10) : 0; nio++;
        } else if (!strncmp(line, "IN ", 3)) {
            if (nin == icap) { icap *= 2; ins = realloc(ins, sizeof *ins * icap); }
            in_t *e = &ins[nin++];
            for (int i = 0; i < 19; i++) e->r[i] = field(line, k[i]);
            e->cyc = strtoull(strstr(line, " cyc=") + 5, NULL, 10); e->iopos = nio;
        } else if (!strncmp(line, "RESET", 5) && nin) reset_iopos = nio;
    }
    fclose(f);
}
static void cmpfile(const char *what, int n, const uint8_t *got, size_t len, uint32_t base) {
    static uint8_t want[0x10000]; char path[512];
    snprintf(path, sizeof path, "%s/e%04d_%s.bin", capdir, n, what); load(path, want, len, 0);
    int d = 0;
    for (size_t i = 0; i < len; i++) if (got[i] != want[i] && d++ < 8)
        fprintf(stderr, "MISMATCH irq %d %s %06X got=%02X want=%02X\n", n, what, base + (unsigned)i, got[i], want[i]);
    if (d) fails += d;
}
static void check_state(int n) {
    const in_t *e = &ins[n];
    uint32_t got[19];
    memcpy(got, R.d, 32); memcpy(got + 8, R.a, 32); got[16] = R.other_sp; got[17] = get_sr(); got[18] = R.pc;
    static const char *nm[19] = {"d0","d1","d2","d3","d4","d5","d6","d7","a0","a1","a2","a3","a4","a5","a6","a7","usp","sr","pc"};
    for (int i = 0; i < 19; i++) if (got[i] != e->r[i]) { fails++; fprintf(stderr, "MISMATCH irq %d reg %s got=%X want=%X\n", n, nm[i], got[i], e->r[i]); }
    if (m68k_cycles() != e->cyc) { fails++; fprintf(stderr, "MISMATCH irq %d cycles got=%llu want=%llu\n", n, (unsigned long long)m68k_cycles(), (unsigned long long)e->cyc); }
    if (pio != e->iopos) { fails++; fprintf(stderr, "MISMATCH irq %d io position got=%ld want=%ld\n", n, pio, e->iopos); }
    cmpfile("ram", n, ram, sizeof ram, 0x100000);
    cmpfile("sram", n, sram, sizeof sram, 0xd00000);
    cmpfile("vec", n, vec, sizeof vec, 0);
    uint8_t win[0x400], want[0x400]; char path[512];
    for (int i = 0; i < 0x400; i++) win[i] = rom[0x100000 * (1 + bank) + i];
    snprintf(path, sizeof path, "%s/e%04d_bank.bin", capdir, n); load(path, want, sizeof want, 0);
    if (memcmp(win, want, sizeof win)) { fails++; fprintf(stderr, "MISMATCH irq %d bank %u\n", n, bank); }
}

int main(int argc, char **argv) {
    if (argc < 6) { fprintf(stderr, "usage: chain IMAGE BIOS CAPTURE_DIR FIRST LAST\n"); return 2; }
    load(argv[1], rom, sizeof rom, 0);
    load(argv[2], bios, sizeof bios, 1);
    capdir = argv[3];
    int first = atoi(argv[4]), last = atoi(argv[5]);
    for (unsigned i = 0; i < irqt_ndecode; i++) {          /* MAME init_decode_table */
        uint16_t v = irqt_decode[i][0], m = irqt_decode[i][1], s = irqt_decode[i][2], c = 0;
        do { if (!handler_of[v | c]) handler_of[v | c] = s; c = ((c | m) + 1) & ~m; } while (c);
    }
    read_log();
    if (last >= nin) last = nin - 1;
    if (first < 0 || first >= last) { fprintf(stderr, "bad range (%d interrupts captured)\n", nin); return 2; }
    /* initial state: MAME's at interrupt FIRST (handler entry) */
    char path[512];
    snprintf(path, sizeof path, "%s/e%04d_ram.bin", capdir, first); load(path, ram, sizeof ram, 0);
    snprintf(path, sizeof path, "%s/e%04d_sram.bin", capdir, first); load(path, sram, sizeof sram, 0);
    snprintf(path, sizeof path, "%s/e%04d_vec.bin", capdir, first); load(path, vec, sizeof vec, 0);
    { uint8_t win[0x400]; snprintf(path, sizeof path, "%s/e%04d_bank.bin", capdir, first); load(path, win, sizeof win, 0);
      int hits = 0; for (unsigned b = 0; b < 5; b++) if (!memcmp(win, rom + 0x100000 * (1 + b), sizeof win)) { bank = b; hits++; }
      if (hits != 1) { fprintf(stderr, "bank not identified\n"); return 2; } }
    const in_t *s = &ins[first];
    memcpy(R.d, s->r, 32); memcpy(R.a, s->r + 8, 32); R.other_sp = s->r[16];
    R.sys = s->r[17] & 0xa700; set_ccr(s->r[17]);
    m68k_set_cycles(s->cyc); pio = s->iopos;
    abs_origin = 0;
    if (reset_iopos >= 0 && reset_iopos <= s->iopos) { fprintf(stderr, "start after the reset needs the count origin: start before it\n"); return 2; }
    pending = 1; pend_A = 0;                      /* the interrupt being entered */
    next_A = VBL; while (next_A <= m68k_cycles()) next_A += P;
    watchdog_at = ~0ull;    /* the next kick sets it; none is due in the first frame */
    rearm();
    uint32_t pc = s->r[18];
    m68k_mark_start(pc);
    int n = first, resets = 0;
    unsigned long long disp = 0;
    while (n < last) {
        uint32_t npc = recomp_step(pc); disp++;
        if (want_irq) {
            want_irq = 0;
            uint64_t B = m68k_cycles();
            pc = 0; { uint32_t old = get_sr();
                set_sr((old & 0x1f) | 0x2000 | 0x0100);
                push32(npc); push16((uint16_t)old);
                pc = mr32(25 * 4) & 0xffffff; }
            m68k_set_cycles(B + 50 + (15 - B % 10) % 10);
            R.pc = pc; n++;
            check_state(n);
            if (fails) { fprintf(stderr, "stopped at interrupt %d\n", n); break; }
            m68k_mark_start(pc); rearm();
            continue;
        }
        if (want_reset) {
            want_reset = 0; resets++;
            if (pio != reset_iopos) { fails++; fprintf(stderr, "MISMATCH reset at io position %ld, MAME %ld\n", pio, reset_iopos); break; }
            uint64_t R0 = watchdog_at;
            /* The count restarts where the CPU's local time stood when the
             * watchdog timer fired: MAME's slice ends at
             * floor((kick + 3244030 * 41666666666 as) / 83333333333 as) cycles
             * = kick + 1622014 (the truncated attoseconds per master tick make
             * the period 1622015 cycles minus 1622015 as), i.e. WATCHDOG - 1.
             * PENDING (docs/CPU.md): this floor holds while the slice that
             * reaches the timer began less than ~77000 cycles earlier
             * (divu_64x32 with the divisor 83333333333 >> 6 rounds the other
             * way for longer slices); slice lengths depend on every timer of the
             * machine (Z80, YM2610), which this bench does not model. CHAIN_DELTA
             * (default 1) is kept to test the alternative (0 fails, as MAME's
             * capture shows). */
            long delta = getenv("CHAIN_DELTA") ? atol(getenv("CHAIN_DELTA")) : 1;
            abs_origin += R0 - delta;
            fprintf(stderr, "watchdog reset: last kick +%llu, CPU stops at %llu (power-on cycle %llu)\n",
                    (unsigned long long)WATCHDOG, (unsigned long long)reset_stop, (unsigned long long)abs_origin);
            memcpy(vec, bios, sizeof vec);
            set_sr(0x2700); R.a[7] = mr32(0); pc = mr32(4) & 0xffffff;
            /* watchdog restarted by the reset at the timer's time R0 */
            watchdog_at = WATCHDOG + delta;
            m68k_set_cycles(34);
            next_A = (VBL + P - abs_origin % P) % P; while (next_A <= m68k_cycles()) next_A += P;
            m68k_mark_start(pc); rearm();
            continue;
        }
        if (npc == PC_FAULT || npc == PC_STOP) {
            fprintf(stderr, "stopped: %s at %06X (cyc %llu)\n", npc == PC_FAULT ? "untranslated/unsupported PC" : "STOP", R.pc, (unsigned long long)m68k_cycles());
            fails++; break;
        }
        pc = npc;
    }
    printf("%s: interrupts %d..%d, %d resets, %llu dispatches, io %ld: %s\n", capdir, first, n, resets, disp, pio,
           fails ? "FAIL" : "IDENTICAL (registers, cycles, RAM, backup RAM, vectors, bank, I/O)");
    return fails ? 1 : 0;
}
