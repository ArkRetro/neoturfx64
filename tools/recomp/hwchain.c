/* Chained bench of the recompiled kof98 code on the hardware layer
 * src/neo/neo_hw.c (docs/CPU.md, "Capa de hardware"). From power-on, with
 * nothing from the capture but the outside world: every I/O read the
 * hardware layer works out itself (video RAM, modulo, video control with
 * the line counter and auto-animation counter, palette RAM, protection,
 * unmapped space) must equal MAME's; reads of the outside world (input
 * ports, the Z80 reply latch, the calendar bits) are taken from the log;
 * every write must equal MAME's; at every vertical-blank interrupt the
 * registers, cycle count, RAM, backup RAM, vectors and bank must equal
 * MAME's. Capture: tools/mame/capture_chain.lua with KOF_FIRST=1.
 * With HWCHAIN_VIDEO=DIR (tools/mame/capture_video.lua frames of a run from
 * the same power-on state) every frame the layer hands over (frame_end) that
 * has a frame_NNNNNN.bin there is compared with it: the video RAM, the
 * palette bank the 68000 sees, the fix source and the auto-animation state
 * at the frame's start, and every video write of the frame (scanline, kind,
 * address, data).
 *
 *   hwchain IMAGE BIOS CAPTURE_DIR [LAST] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "m68k_rt.h"
#include "../../src/neo/neo_hw.h"
#include "../../src/neo/neo_sched.h"
#include "hwz80.h"
#include "../../src/neo/upd4990a.h"

m68k_t R;
#include "../../src/native/framedump.h"   /* HWCHAIN_FRAMEDUMP: the per-frame dump of tools/framediff.py */
uint32_t recomp_step(uint32_t pc);
uint8_t neo_bus_mr8(uint32_t a); uint16_t neo_bus_mr16(uint32_t a);
void neo_bus_mw8(uint32_t a, uint8_t v); void neo_bus_mw16(uint32_t a, uint16_t v);

static uint8_t rom[0x600000], bios[0x20000];
typedef struct { char rw; uint32_t a, d; } io_t;
static io_t *io; static long nio, pio;
typedef struct { uint32_t r[19]; uint64_t cyc; long iopos; } in_t;
static in_t *ins; static int nin;
static long reset_iopos = -1, fails, ext_reads, own_reads;
static const char *capdir;
static uint32_t ext_word;                     /* the logged value for an outside-world read */

static void failf(const char *fmt, uint32_t a, uint32_t b, uint32_t c) {
    if (fails++ < 30) { fprintf(stderr, "MISMATCH "); fprintf(stderr, fmt, a, b, c); fprintf(stderr, " (io entry %ld, pc %06X, cyc %llu)\n", pio, M68K_IPC(), (unsigned long long)m68k_cycles()); }
    if (fails > 1000) { fprintf(stderr, "too many mismatches, giving up\n"); exit(1); }
}
static int logged(uint32_t a, int w) { a &= 0xffffff; return (a >= 0x300000 && a < 0x402000) || (w && a >= 0x200000 && a < 0x300000); }
static int outside(uint32_t a) {             /* input ports, Z80 reply, calendar bits */
    a &= 0xffffff;
    return (a >= 0x300000 && a < 0x360000) || (a >= 0x380000 && a < 0x3a0000);
}
/* HWCHAIN_INPUTS=FILE (capture_chain.lua KOF_INPUTS format): the controls of
 * the capture, applied from power-on cycle (frame - 1 + HWCHAIN_INPUT_LAG) *
 * 202752 (a debugger run counts one extra frame_done at start-up); every
 * outside-world read is then also compared with neo_hw_port_word */
static uint32_t ext_mask;
typedef struct { uint64_t at; uint8_t *p; uint8_t bit, val; } inev_t;
static inev_t *inev; static int ninev, pinev; static neo_inputs_t inp;
static long port_ok, port_bad;
static void read_inputs(const char *path, int lag) {
    FILE *f = fopen(path, "r"); if (!f) { perror(path); exit(2); }
    char line[256]; inev = calloc(65536, sizeof *inev);
    while (fgets(line, sizeof line, f)) {
        if (ninev == 65536) { fprintf(stderr, "%s: more than 65536 input changes\n", path); exit(2); }
        int fr = atoi(line), val = line[strlen(line) - 2] == '1';
        static const char *joy[8] = {"Up","Down","Left","Right","A","B","C","D"};
        inev_t e = {(uint64_t)(fr - 1 + lag) * NEO_FRAME_CYCLES, 0, 0, (uint8_t)val};
        if (strstr(line, "Coin 1 ")) { e.p = &inp.coin; e.bit = 0; }
        else if (strstr(line, "Coin 2 ")) { e.p = &inp.coin; e.bit = 1; }
        else if (strstr(line, "1 Player Start")) { e.p = &inp.start; e.bit = 0; }
        else if (strstr(line, "2 Players Start")) { e.p = &inp.start; e.bit = 1; }
        else for (int pl = 0; pl < 2; pl++) for (int b = 0; b < 8; b++) {
            char k[32]; snprintf(k, sizeof k, ":JOY%d P%d %s ", pl + 1, pl + 1, joy[b]);
            if (strstr(line, k)) { e.p = &inp.joy[pl]; e.bit = (uint8_t)b; }
        }
        if (!e.p) { fprintf(stderr, "input not handled: %s", line); exit(2); }
        inev[ninev++] = e;
    }
    fclose(f);
}
static uint16_t port_cb(uint32_t addr) {
    if (inev) {
        uint64_t now = neo_hw_now();
        while (pinev < ninev && inev[pinev].at <= now) {
            inev_t *e = &inev[pinev++];
            *e->p = (uint8_t)((*e->p & ~(1u << e->bit)) | (unsigned)e->val << e->bit);
        }
        uint16_t m = ext_mask & (addr == 0x320000 ? 0x003f : 0xffff);
        if ((neo_hw_port_word(addr, &inp) ^ ext_word) & m) {
            if (port_bad++ < 10) fprintf(stderr, "PORT MISMATCH %06X composed %04X, MAME %04X (mask %04X, cycle %llu)\n", addr, neo_hw_port_word(addr, &inp), ext_word & 0xffff, m, (unsigned long long)now);
        } else port_ok++;
    }
    return (uint16_t)ext_word;
}
static uint8_t reply_cb(void) { return (uint8_t)(ext_word >> 8); }
/* HWCHAIN_Z80=1: the live sound side (tools/recomp/hwz80.c) from power-on,
 * run by the scheduler; the reply the 68000 reads is the model's, checked
 * against MAME's. HWCHAIN_Z80_LOG=FILE (MAME's power-on Z80 I/O capture,
 * lane C's z80io_boot.log: "R|W port data sec atto"): every Z80 I/O access
 * is checked in order, value and time while the log lasts */
static long reply_ok, reply_bad, zio_ok, zio_bad; static int z80_live;
static uint8_t reply_live(void) {
    sched_advance(neo_hw_seen());
    uint8_t v = hwz80_reply, want = (uint8_t)(ext_word >> 8);
    if (getenv("HWCHAIN_REPLY_LOG")) fprintf(stderr, "REPLYREAD %llu model %02X MAME %02X mask %d\n", (unsigned long long)neo_hw_now(), v, want, (ext_mask & 0xff00) != 0);
    if (ext_mask & 0xff00) {
        if (v != want) { if (reply_bad++ < 10) fprintf(stderr, "REPLY model %02X, MAME %02X (cycle %llu)\n", v, want, (unsigned long long)neo_hw_now()); }
        else reply_ok++;
    }
    return v;
}
static void latch_log(uint32_t b) { if (getenv("HWCHAIN_REPLY_LOG")) fprintf(stderr, "LATCH %llu %02X\n", (unsigned long long)neo_hw_now(), b); hwz80_latch(b); }
static void reset_log(uint32_t x) { if (getenv("HWCHAIN_REPLY_LOG")) fprintf(stderr, "SNDRESET %llu\n", (unsigned long long)neo_hw_now()); hwz80_reset(x); }
static void rom_log(uint32_t x) { if (getenv("HWCHAIN_REPLY_LOG")) fprintf(stderr, "AUDIOROM %llu %u\n", (unsigned long long)neo_hw_now(), x); hwz80_audio_rom(x); }
static FILE *zlog; static long zlog_n;
static void zio_cb(int w, uint16_t port, uint8_t v, uint64_t cyc) {
    if (getenv("HWCHAIN_Z80_IOPRINT") && cyc >= hwz80_trace_lo && cyc < hwz80_trace_hi) fprintf(stderr, "Z80 IO %c %04X %02X at %llu\n", w ? 'W' : 'R', port, v, (unsigned long long)cyc);
    char line[128], rw; unsigned p, d; unsigned long long sec, atto;
    if (!zlog || !fgets(line, sizeof line, zlog)) { if (zlog) { fclose(zlog); zlog = NULL; } return; }
    zlog_n++;
    if (sscanf(line, " %c %x %x %llu %llu", &rw, &p, &d, &sec, &atto) != 5) return;
    unsigned __int128 t = (unsigned __int128)cyc * 250000000000ull;
    unsigned long long ms = (unsigned long long)(t / 1000000000000000000ull), ma = (unsigned long long)(t % 1000000000000000000ull);
    if (rw != (w ? 'W' : 'R') || p != port || d != v || sec != ms || atto != ma) {
        if (zio_bad++ < 10) fprintf(stderr, "Z80 IO %ld: model %c %04X %02X %llu %llu, MAME %s", zlog_n, w ? 'W' : 'R', port, v, ms, ma, line);
    } else zio_ok++;
}
static void zint_cb(char k, uint64_t c) { if (getenv("HWCHAIN_Z80_INTS")) fprintf(stderr, "Z80 INT %c at %llu\n", k, (unsigned long long)c); }
static uint8_t *z_sm1, *z_m1, *z_vrom;
static uint8_t vrom_rd(uint32_t a) { return a < 0x1000000 ? z_vrom[a] : 0; }
static uint8_t *slurp_n(const char *path, size_t n, size_t at, uint8_t *buf) {
    FILE *f = fopen(path, "rb"); if (!f) { perror(path); exit(2); }
    if (fread(buf + at, 1, n, f) != n) { fprintf(stderr, "%s: short\n", path); exit(2); }
    fclose(f); return buf;
}

/* HWCHAIN_EXT_OUT=FILE: the outside world's words in read order, run-length
 * coded (u16 word, u16 run, big-endian), for the N64 CPU benchmark
 * cartridge (src/cpu_main.c) */
static FILE *ext_out; static uint16_t ext_w, ext_n;
static void ext_flush(void) { if (ext_n) { uint8_t b[4] = {ext_w >> 8, ext_w & 0xff, ext_n >> 8, ext_n & 0xff}; fwrite(b, 1, 4, ext_out); ext_n = 0; } }
static void ext_put(uint16_t w) { if (ext_n && (w != ext_w || ext_n == 0xffff)) ext_flush(); ext_w = w; ext_n++; }
static uint32_t read_logged(uint32_t a, int bytes) {
    a &= 0xffffff;
    if (pio >= nio || io[pio].rw != 'R' || io[pio].a != a) {
        failf("io-read addr=%06X log=%06X%c", a, pio < nio ? io[pio].a : 0, pio < nio ? io[pio].rw : '-');
        return bytes == 1 ? neo_bus_mr8(a) : neo_bus_mr16(a);
    }
    uint32_t d = io[pio++].d;
    if (outside(a)) {
        ext_reads++;
        /* the word as the port handlers would give it */
        ext_word = bytes == 2 ? d : (a & 1) ? d : d << 8;
        ext_mask = bytes == 2 ? 0xffff : (a & 1) ? 0x00ff : 0xff00;
        if (ext_out) ext_put((uint16_t)ext_word);
        uint32_t v = bytes == 1 ? neo_bus_mr8(a) : neo_bus_mr16(a);
        return v;
    }
    own_reads++;
    uint32_t v = bytes == 1 ? neo_bus_mr8(a) : neo_bus_mr16(a);
    if (v != (bytes == 1 ? (d & 0xff) : (d & 0xffff))) failf("read addr=%06X hw=%X mame=%X", a, v, d);
    return v;
}
uint8_t mr8(uint32_t a) { if (!logged(a, 0)) return neo_bus_mr8(a); uint8_t v = (uint8_t)read_logged(a, 1); framedump_access(0, a, v, 1); return v; }
uint16_t mr16(uint32_t a) { if (!logged(a, 0)) return neo_bus_mr16(a); uint16_t v = (uint16_t)read_logged(a, 2); framedump_access(0, a, v, 2); return v; }
static void check_write(uint32_t a, uint32_t d, int bytes) {
    a &= 0xffffff; uint32_t m = bytes == 1 ? 0xff : 0xffff;
    if (pio >= nio || io[pio].rw != 'W' || io[pio].a != a || (io[pio].d & m) != (d & m)) {
        failf("io-write addr=%06X data=%X log=%X", a, d, pio < nio ? io[pio].d : 0xdead);
        if (pio < nio && io[pio].a == a) pio++;
        return;
    }
    pio++;
}
void mw8(uint32_t a, uint8_t v) { if (logged(a, 1)) { check_write(a, v, 1); framedump_access(1, a, v, 1); } neo_bus_mw8(a, v); }
void mw16(uint32_t a, uint16_t v) { if (logged(a, 1)) { check_write(a, v, 2); framedump_access(1, a, v, 2); } neo_bus_mw16(a, v); }
#ifdef M68K_BUS32
/* long accesses: the hardware layer's (neo_hw.c mr32 / mw32), the logged
 * ones as two word accesses through the checks above */
uint32_t neo_bus_mr32(uint32_t a); void neo_bus_mw32(uint32_t a, uint32_t v);
uint32_t mr32(uint32_t a) { if (logged(a, 0) || logged(a + 2, 0)) { uint32_t h = mr16(a); return h << 16 | mr16(a + 2); } return neo_bus_mr32(a); }
void mw32(uint32_t a, uint32_t v) { if (logged(a, 1) || logged(a + 2, 1)) { mw16(a, (uint16_t)(v >> 16)); mw16(a + 2, (uint16_t)v); return; } neo_bus_mw32(a, v); }
#endif

uint32_t m68k_exception(uint32_t vector, uint32_t return_pc) { (void)vector; R.pc = return_pc; return PC_FAULT; }
void m68k_reset_instruction(void) { fprintf(stderr, "RESET instruction\n"); }

static void load(const char *path, uint8_t *dst, size_t n, int swap) {
    FILE *f = fopen(path, "rb");
    if (!f || fread(dst, 1, n, f) != n) { fprintf(stderr, "cannot read %s\n", path); exit(2); }
    fclose(f);
    if (swap) for (size_t i = 0; i < n; i += 2) { uint8_t t = dst[i]; dst[i] = dst[i + 1]; dst[i + 1] = t; }
}
static uint32_t field(const char *s, const char *k) { const char *p = strstr(s, k); return p ? (uint32_t)strtoul(p + strlen(k), NULL, 16) : 0; }
static void read_log(void) {
    char path[512]; snprintf(path, sizeof path, "%s/debug.log", capdir);
    FILE *f = fopen(path, "r"); if (!f) { perror(path); exit(2); }
    static char line[1024]; long cap = 1 << 20; int icap = 4096;
    io = malloc(sizeof *io * cap); ins = malloc(sizeof *ins * icap);
    static const char *k[19] = {" d0="," d1="," d2="," d3="," d4="," d5="," d6="," d7="," a0="," a1="," a2="," a3="," a4="," a5="," a6="," a7="," usp="," sr="," pc="};
    while (fgets(line, sizeof line, f)) {
        if (line[0] == 'I' && line[1] == 'O' && (line[2] == 'R' || line[2] == 'W')) {
            if (nio == cap) { cap *= 2; io = realloc(io, sizeof *io * cap); }
            io[nio].rw = line[2]; io[nio].a = field(line, " a="); io[nio].d = field(line, " d="); nio++;
        } else if (!strncmp(line, "IN ", 3)) {
            if (nin == icap) { icap *= 2; ins = realloc(ins, sizeof *ins * icap); }
            in_t *e = &ins[nin++];
            for (int i = 0; i < 19; i++) e->r[i] = field(line, k[i]);
            e->cyc = strtoull(strstr(line, " cyc=") + 5, NULL, 10); e->iopos = nio;
        } else if (!strncmp(line, "RESET", 5)) reset_iopos = nio;
    }
    fclose(f);
}
static void cmpfile(const char *what, int n, const uint8_t *got, size_t len, uint32_t base) {
    static uint8_t want[0x10000]; char path[512];
    snprintf(path, sizeof path, "%s/e%04d_%s.bin", capdir, n, what); load(path, want, len, 0);
    int d = 0;
    for (size_t i = 0; i < len; i++) if (got[i] != want[i] && d++ < 8)
        fprintf(stderr, "MISMATCH irq %d %s %06X got=%02X want=%02X\n", n, what, base + (unsigned)i, got[i], want[i]);
    fails += d;
}
/* tools/tick_diff.py: HWCHAIN_VARS=OUT,ADDR:LEN[,ADDR:LEN...] writes at every
 * interrupt entry the record "irq (int32), interrupted pc (uint32), the work
 * RAM bytes of the spans" (little endian); HWCHAIN_POKE=IRQ,ADDR,VALUE writes
 * VALUE to the work RAM byte ADDR right after interrupt IRQ's entry (an
 * injected divergence: the RAM check stops from then on, the other checks
 * carry on). */
static FILE *vars_out; static int nvspan, poke_n = -1, poke_v; static uint32_t vspan[64][2], poke_a;
static void vars_init(void) {
    char *s = getenv("HWCHAIN_VARS"), *c;
    if (s && (c = strchr(s, ','))) {
        static char path[512]; snprintf(path, sizeof path, "%.*s", (int)(c - s), s);
        if (!(vars_out = fopen(path, "wb"))) { perror(path); exit(2); }
        for (char *p = c + 1; *p && nvspan < 64; nvspan++) {
            vspan[nvspan][0] = strtoul(p, &p, 16) & 0xffff; if (*p == ':') p++;
            vspan[nvspan][1] = strtoul(p, &p, 16); if (*p == ',') p++;
        }
    }
    if ((s = getenv("HWCHAIN_POKE"))) sscanf(s, "%d,%x,%x", &poke_n, &poke_a, &poke_v);
}
static void vars_irq(int n, uint32_t ipc) {
    if (vars_out) {
        int32_t k = n; uint32_t pc = ipc;
        fwrite(&k, 4, 1, vars_out); fwrite(&pc, 4, 1, vars_out);
        for (int i = 0; i < nvspan; i++) fwrite(NEO.ram + vspan[i][0], 1, vspan[i][1], vars_out);
    }
    if (n == poke_n) NEO.ram[poke_a & 0xffff] = (uint8_t)poke_v;
}
static void check_state(int n) {
    const in_t *e = &ins[n];
    uint32_t got[19];
    memcpy(got, R.d, 32); memcpy(got + 8, R.a, 32); got[16] = R.other_sp; got[17] = get_sr(); got[18] = R.pc;
    static const char *nm[19] = {"d0","d1","d2","d3","d4","d5","d6","d7","a0","a1","a2","a3","a4","a5","a6","a7","usp","sr","pc"};
    for (int i = 0; i < 19; i++) if (got[i] != e->r[i]) { fails++; fprintf(stderr, "MISMATCH irq %d reg %s got=%X want=%X\n", n, nm[i], got[i], e->r[i]); }
    if (m68k_cycles() != e->cyc) { fails++; fprintf(stderr, "MISMATCH irq %d cycles got=%llu want=%llu\n", n, (unsigned long long)m68k_cycles(), (unsigned long long)e->cyc); }
    if (pio != e->iopos) { fails++; fprintf(stderr, "MISMATCH irq %d io position got=%ld want=%ld\n", n, pio, e->iopos); }
    if (poke_n < 0 || n <= poke_n) cmpfile("ram", n, NEO.ram, sizeof NEO.ram, 0x100000);
    cmpfile("sram", n, NEO.sram, sizeof NEO.sram, 0xd00000);
    uint8_t v[0x80]; for (int i = 0; i < 0x80; i++) v[i] = (NEO.latch & 2) ? rom[i] : bios[i];
    cmpfile("vec", n, v, sizeof v, 0);
    uint8_t win[0x400]; memcpy(win, rom + NEO.bank_base, sizeof win);
    cmpfile("bank", n, win, sizeof win, 0x200000);
}

/* ---- frame handover check (lane B's capture_video.lua format, version 2) ---- */
static const char *viddir; static lspc_write_t wbuf[1 << 16];
static long vframes, vwrites, vfails;
/* frames.txt (tools/mame/capture_chain_video.lua): frame_done number and
 * machine time; a debugger run has extra frame_done calls (the start-up
 * break), so the files are matched by time: fmap[k] = the frame_done at
 * power-on cycle k*202752 (line 240), 0 if none */
static uint32_t *fmap; static uint64_t nfmap;
static void read_frames(void) {
    char path[512]; snprintf(path, sizeof path, "%s/frames.txt", viddir);
    FILE *f = fopen(path, "r"); if (!f) { perror(path); exit(2); }
    nfmap = 1 << 16; fmap = calloc(nfmap, sizeof *fmap);
    unsigned n; unsigned long long sec, atto;
    while (fscanf(f, "%u %llu %llu", &n, &sec, &atto) == 3) {
        /* 12 MHz: one cycle is 83333333333.33 attoseconds; a frame 202752 cycles */
        unsigned __int128 t = (unsigned __int128)sec * 1000000000000000000ull + atto;
        unsigned __int128 c12 = t * 12;               /* cycles * 1e12 */
        unsigned __int128 fr = (unsigned __int128)202752 * 1000000000000ull;
        uint64_t k = (uint64_t)((c12 + fr / 2) / fr);
        unsigned __int128 at = (unsigned __int128)k * fr, d = c12 > at ? c12 - at : at - c12;
        if (d < 1000000000000ull && k < nfmap) fmap[k] = n;   /* within one cycle of line 240 */
    }
    fclose(f);
    fmap[0] = 0;
}
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
#define VSTATE (0x8800 * 2 + 0x1000 * 2 + 0x4000 * 4 + 5)
static void vfail(uint64_t f, const char *what, long i, unsigned a, unsigned b) {
    if (vfails++ < 60) fprintf(stderr, "VIDEO MISMATCH frame %llu %s [%ld]: %X, MAME %X\n", (unsigned long long)f, what, i, a, b);
}
static void frame_cb(neo_hw_t *hw) {
    /* the file of the frame_done at this frame's end (line 240 of power-on
     * cycle (frame_no+1)*202752), when the frame_done before it was at the
     * frame's start */
    uint64_t k = hw->frame_no + 1;
    if (k >= nfmap || !fmap[k] || fmap[k - 1] != fmap[k] - 1) return;
    uint64_t f = fmap[k];
    char path[512]; snprintf(path, sizeof path, "%s/frame_%06llu.bin", viddir, (unsigned long long)f);
    FILE *fp = fopen(path, "rb"); if (!fp) return;
    static uint8_t buf[1 << 22]; size_t n = fread(buf, 1, sizeof buf, fp); fclose(fp);
    if (n < 8 + 2 * VSTATE + 4 || memcmp(buf, "KOFV", 4) || be16(buf + 6) != 2) { vfail(f, "file", 0, 0, 0); return; }
    const uint8_t *b = buf + 8, *vr = b, *pl = b + 0x8800 * 2, *ls = b + 0x8800 * 2 + 0x1000 * 2 + 0x4000 * 4;
    long bad = 0, v0 = vfails;
    /* 0x8600-0x87ff: the per-line sprite lists the LSPC writes itself
     * (parse_sprites), not part of the 68000's state; lane B works them out */
    for (long i = 0; i < 0x8600; i++) if (hw->snap_vram[i] != be16(vr + 2 * i) && bad++ < 3) vfail(f, "start vram", i, hw->snap_vram[i], be16(vr + 2 * i));
    unsigned bank = (hw->snap_latch & 0x80) ? 0x1000 : 0;
    for (long i = 0; i < 0x1000; i++) if (hw->snap_pal[bank + i] != be16(pl + 2 * i) && bad++ < 6) vfail(f, "start palette", i, hw->snap_pal[bank + i], be16(pl + 2 * i));
    if (hw->snap_fix != ls[0]) vfail(f, "start fix source", 0, hw->snap_fix, ls[0]);
    if (hw->snap_aa_counter != ls[1]) vfail(f, "start auto-animation counter", 0, hw->snap_aa_counter, ls[1]);
    if (hw->snap_aa_disabled != ls[4]) vfail(f, "start auto-animation disabled", 0, hw->snap_aa_disabled, ls[4]);
    const uint8_t *w = b + 2 * VSTATE; long nw = (long)be16(w) << 16 | be16(w + 2); w += 4;
    if (hw->wlost || hw->nw != nw) vfail(f, "write count", 0, (unsigned)hw->nw, (unsigned)nw);
    for (long i = 0; i < nw && i < hw->nw; i++, w += 11) {
        const lspc_write_t *o = &hw->wlog[i];
        int16_t line = (int16_t)be16(w); unsigned kind = w[4], addr = be16(w + 5), data = be16(w + 7), mask = be16(w + 9);
        if (o->line != line) { vfail(f, "write line", i, (unsigned)(o->line & 0xffff), (unsigned)(line & 0xffff)); break; }
        if (o->kind != kind || o->addr != addr || ((o->data ^ data) & (kind == LSPC_W_LATCH ? 1 : mask))) {
            vfail(f, "write kind/addr/data", i, (unsigned)(o->kind << 24 | o->addr << 16 | o->data), kind << 24 | addr << 16 | data); break;
        }
    }
    if (vfails == v0) { vframes++; vwrites += nw; }
}

/* HWCHAIN_PROFILE=FILE, with the code built -DRECOMP_PROFILE: the PCs of
 * the instructions run between two interrupts, one JSON line per interrupt in
 * the format of the MAME traces (tools/run_trace.sh pcs.jsonl), for
 * tools/recomp68k.py --trace (hot code, overlay groups and windows) */
static FILE *prof_out;
static uint8_t prof_seen[0x1000000 >> 1];
static uint32_t prof_list[1 << 18]; static int prof_n;
void recomp_prof(uint32_t pc) {
    pc &= 0xffffff;
    if (!prof_seen[pc >> 1] && prof_n < (int)(sizeof prof_list / sizeof prof_list[0])) { prof_seen[pc >> 1] = 1; prof_list[prof_n++] = pc; }
}
static void prof_frame(int n) {
    if (!prof_out) return;
    fprintf(prof_out, "{\"frame\": %d, \"pcs\": [", n);
    for (int i = 0; i < prof_n; i++) { fprintf(prof_out, i ? ",%u" : "%u", prof_list[i]); prof_seen[prof_list[i] >> 1] = 0; }
    fprintf(prof_out, "]}\n"); prof_n = 0;
}
/* The raises where the one-cycle-early IRQ1 of src/neo/neo_sched.c moved
 * the interrupt (neo_hw.h vbl_note), printed with HWCHAIN_EARLY_PRINT=1;
 * when CAPTURE/vbl_early.txt exists (tools/vbl_early.py: the frames read
 * off the capture), the two lists must be equal */
static uint64_t seen[256]; static int nseen, early_print;
static uint64_t early[256]; static int nearly;
static int vbl_early_cb(uint64_t frame) {
    if (early_print) fprintf(stderr, "VBL frame %llu raised at cyc %llu\n", (unsigned long long)frame, (unsigned long long)m68k_cycles());
    for (int i = 0; i < nearly; i++) if (early[i] == frame) return 1;
    return 0;
}
static void vbl_note_cb(uint64_t frame) {
    if (early_print && !NEO.vbl_early) fprintf(stderr, "VBL frame %llu early (scheduler model)\n", (unsigned long long)frame);
    if (nseen < 256) seen[nseen++] = frame;
}
/* overlays on the host (tools/recomp/ovl_host.c): told of every interrupt */
__attribute__((weak)) void recomp_ovl_frame(int n) { (void)n; }

static uint32_t page_last, page_steady, page_max; static int page_from;
static void rom_fetch_host(uint8_t *dst, uint32_t off, uint32_t len) { memcpy(dst, rom + off, len); }
static void page_report(void) {
    if (NEO.rom_fetch) printf("%s: P ROM above %u bytes in %d pages of 4 KB: %u fetches, from interrupt %d %u (max %u in one)\n",
                              capdir, NEO.rom_resident, NEO.page_slots, NEO.page_fetches, page_from, page_steady, page_max);
}
#ifdef NATIVE
extern uint32_t (*nat_irq_cb)(uint32_t pc);
extern uint32_t (*nat_reset_cb)(void);
void nat_run(uint32_t pc);
static int *nat_n, nat_last, *nat_resets;
static uint32_t hw_nat_irq(uint32_t npc) {
    if (NEO.unmodelled) { fprintf(stderr, "UNMODELLED %08X at cyc %llu\n", NEO.unmodelled, (unsigned long long)m68k_cycles()); fails++; return ~0u; }
    int n = ++*nat_n;
    uint32_t pc = neo_hw_take_irq(npc); R.pc = pc;
    check_state(n); vars_irq(n, npc); framedump_frame(n, NEO.ram);
    prof_frame(n); recomp_ovl_frame(n);
    if (fails) { fprintf(stderr, "stopped at interrupt %d\n", n); return ~0u; }
    if (n >= nat_last) return ~0u;
    return pc;
}
static uint32_t hw_nat_reset(void) {
    ++*nat_resets;
    if (pio != reset_iopos) { fails++; fprintf(stderr, "MISMATCH reset at io position %ld, MAME %ld\n", pio, reset_iopos); }
    return neo_hw_reset();
}
#endif
int main(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "usage: hwchain IMAGE BIOS CAPTURE_DIR [LAST]\n"); return 2; }
    load(argv[1], rom, sizeof rom, 0);
    load(argv[2], bios, sizeof bios, 1);
    capdir = argv[3];
    read_log();
    int last = argc > 4 ? atoi(argv[4]) : nin - 1;
    if (last >= nin) last = nin - 1;
    neo_hw_init(rom, 0x500000, bios);       /* kof98 P ROMs: 1 MB + 4 MB */
    NEO.port = port_cb; NEO.sound_reply = reply_cb;
    /* HWCHAIN_ROM_RESIDENT=BYTES HWCHAIN_PAGE_SLOTS=N: the P ROM above BYTES
     * (the fixed 1 MB included) through the page cache, as on the N64 */
    if (getenv("HWCHAIN_ROM_RESIDENT")) {
        NEO.rom_resident = (uint32_t)strtoul(getenv("HWCHAIN_ROM_RESIDENT"), 0, 0);
        NEO.page_slots = getenv("HWCHAIN_PAGE_SLOTS") ? atoi(getenv("HWCHAIN_PAGE_SLOTS")) : 32;
        NEO.page_buf = malloc((size_t)NEO.page_slots * 4096); NEO.rom_fetch = rom_fetch_host;
        page_from = getenv("HWCHAIN_PAGE_FROM") ? atoi(getenv("HWCHAIN_PAGE_FROM")) : 0;
    }
    if (getenv("HWCHAIN_Z80")) {
        z80_live = 1;
        z_sm1 = slurp_n("build/rom/sm1.sm1", 0x20000, 0, malloc(0x20000));
        z_m1 = slurp_n("build/rom/242-m1.m1", 0x40000, 0, malloc(0x40000));
        z_vrom = malloc(0x1000000);
        for (int i = 0; i < 4; i++) { char vp[64]; snprintf(vp, sizeof vp, "build/rom/242-v%d.v%d", i + 1, i + 1); slurp_n(vp, 0x400000, 0x400000 * i, z_vrom); }
        hwz80_init(z_sm1, z_m1, vrom_rd);
        /* HWCHAIN_LAZY=1: the Z80 run only where it meets the rest (sched_lazy, CPU.md 8) */
        if (getenv("HWCHAIN_LAZY")) sched_lazy = atoi(getenv("HWCHAIN_LAZY"));
        NEO.sound_reply = reply_live; NEO.sound_latch_sync = latch_log; NEO.audio_rom = rom_log; NEO.sound_reset = reset_log;
        hwz80_int = zint_cb;
        if (getenv("HWCHAIN_Z80_WINDOW")) sscanf(getenv("HWCHAIN_Z80_WINDOW"), "%llu,%llu", (unsigned long long *)&hwz80_trace_lo, (unsigned long long *)&hwz80_trace_hi);
        if (getenv("HWCHAIN_Z80_LOG") && *getenv("HWCHAIN_Z80_LOG")) zlog = fopen(getenv("HWCHAIN_Z80_LOG"), "r");
        hwz80_io = zio_cb;
    }
    early_print = getenv("HWCHAIN_EARLY_PRINT") != NULL;
    NEO.vbl_note = vbl_note_cb;
    if (getenv("HWCHAIN_EARLY")) {   /* tools/vbl_early.py: the given frames in place of the model */
        for (char *p = getenv("HWCHAIN_EARLY"); *p && nearly < 256; ) { early[nearly++] = strtoull(p, &p, 10); if (*p == ',') p++; }
        NEO.vbl_early = vbl_early_cb;
    }
    /* HWCHAIN_CALENDAR="YEAR MONTH DAY DOW HOUR MIN SEC" (DOW 1 = Sunday; the
     * capture's power-on date, docs/INTEGRATION.md 1.4): the uPD4990A model
     * (src/neo/upd4990a.c) gives port 0x320000 bits 7-6; every low-byte read
     * where they differ from MAME's is counted (NEO.calendar_diff) */
    if (getenv("HWCHAIN_CALENDAR") && *getenv("HWCHAIN_CALENDAR")) {
        int y, mo, d, dw, h, mi, se;
        if (sscanf(getenv("HWCHAIN_CALENDAR"), "%d %d %d %d %d %d %d", &y, &mo, &d, &dw, &h, &mi, &se) != 7) { fprintf(stderr, "HWCHAIN_CALENDAR: 7 numbers\n"); return 2; }
        upd4990a_init(y, mo, d, dw, h, mi, se);
        NEO.calendar_r = upd4990a_bits;
    }
    vars_init();
    if (getenv("HWCHAIN_PROFILE")) prof_out = fopen(getenv("HWCHAIN_PROFILE"), "w");
    if (getenv("HWCHAIN_FRAMEDUMP") && !framedump_open(getenv("HWCHAIN_FRAMEDUMP"))) { perror("HWCHAIN_FRAMEDUMP"); return 1; }
    if (getenv("HWCHAIN_EXT_OUT")) ext_out = fopen(getenv("HWCHAIN_EXT_OUT"), "wb");
    if (getenv("HWCHAIN_INPUTS")) read_inputs(getenv("HWCHAIN_INPUTS"), getenv("HWCHAIN_INPUT_LAG") ? atoi(getenv("HWCHAIN_INPUT_LAG")) : 0);
    if ((viddir = getenv("HWCHAIN_VIDEO"))) { read_frames(); NEO.frame_end = frame_cb; neo_hw_frame_log(wbuf, 1 << 16); }
    char path[512];
    snprintf(path, sizeof path, "%s/init_ram.bin", capdir); load(path, NEO.ram, sizeof NEO.ram, 0);
    snprintf(path, sizeof path, "%s/init_sram.bin", capdir); load(path, NEO.sram, sizeof NEO.sram, 0);
    /* power-on: 68000 reset microcode, then the BIOS reset vector */
    memset(&R, 0, sizeof R);
    set_sr(0x2700); R.a[7] = neo_bus_mr16(0) << 16 | neo_bus_mr16(2);
    uint32_t pc = (neo_bus_mr16(4) << 16 | neo_bus_mr16(6)) & 0xffffff;
    m68k_set_cycles(34); m68k_mark_start(pc);
    int n = -1, resets = 0; unsigned long long disp = 0;
#ifdef NATIVE
    /* the native code (tools/native68k.py, native_rt.h): it takes the interrupts itself and calls back here */
    nat_n = &n; nat_last = last; nat_resets = &resets;
    nat_irq_cb = hw_nat_irq; nat_reset_cb = hw_nat_reset;
    if (n < last) nat_run(pc);
    {
        extern uint64_t nat_exact_runs, nat_exact_insns, nat_calls_interp;
        printf("%s: native: %llu exact runs, %llu instructions in them, %llu calls into untranslated code\n", capdir,
               (unsigned long long)nat_exact_runs, (unsigned long long)nat_exact_insns, (unsigned long long)nat_calls_interp);
    }
    while (0) {
#else
    while (n < last) {
#endif
        uint32_t npc = recomp_step(pc); disp++;
        if (NEO.unmodelled) { fprintf(stderr, "UNMODELLED %08X at cyc %llu\n", NEO.unmodelled, (unsigned long long)m68k_cycles()); fails++; break; }
        if (NEO.want_irq) {
            pc = neo_hw_take_irq(npc); R.pc = pc; n++;
            check_state(n); vars_irq(n, npc); framedump_frame(n, NEO.ram);
            prof_frame(n); recomp_ovl_frame(n);
            if (NEO.rom_fetch) {
                uint32_t d = NEO.page_fetches - page_last; page_last = NEO.page_fetches;
                if (n >= page_from) { page_steady += d; if (d > page_max) page_max = d; }
            }
            if (fails) { fprintf(stderr, "stopped at interrupt %d\n", n); break; }
            continue;
        }
        if (NEO.want_reset) {
            resets++;
            if (pio != reset_iopos) { fails++; fprintf(stderr, "MISMATCH reset at io position %ld, MAME %ld\n", pio, reset_iopos); break; }
            pc = neo_hw_reset();
            continue;
        }
        if (npc == PC_FAULT || npc == PC_STOP) {
            fprintf(stderr, "stopped: %s at %06X (cyc %llu)\n", npc == PC_FAULT ? "untranslated/unsupported PC" : "STOP", R.pc, (unsigned long long)m68k_cycles());
            fails++; break;
        }
        pc = npc;
    }
    framedump_close();
    if (ext_out) { ext_flush(); fclose(ext_out); }
    if (vars_out) fclose(vars_out);
    if (prof_out) fclose(prof_out);
    if (inev) { printf("%s: %ld outside-world reads equal to the ports composed from the controls (neo_hw_port_word), %ld not\n", capdir, port_ok, port_bad); if (port_bad) fails++; }
    {
        char ep[512]; snprintf(ep, sizeof ep, "%s/vbl_early.txt", capdir);
        FILE *f = NEO.vbl_early ? NULL : fopen(ep, "r"); unsigned long long v; int ne = 0, same = 1;
        if (f) {
            while (fscanf(f, "%llu", &v) == 1) { same &= ne < nseen && seen[ne] == v; ne++; }
            fclose(f);
            same &= ne == nseen;
        }
        printf("%s: IRQ1 raised one cycle early by the scheduler model at %d frames where it moved the interrupt (", capdir, nseen);
        for (int i = 0; i < nseen; i++) printf(i ? " %llu" : "%llu", (unsigned long long)seen[i]);
        printf(")%s; %u 68000 slices under a perfect quantum (Z80 cut not modelled), %u IRQ1 raises among them; %llu slices in all\n",
               f ? (same ? ", equal to vbl_early.txt" : ", NOT equal to vbl_early.txt") : "", sched_undecided, sched_vbl_undecided, (unsigned long long)sched_slices);
        if (sched_vbl_undecided) fails++;
        if (f && !same) fails++;
    }
    if (z80_live) {
        printf("%s: Z80 runs %llu (%s), windows taken again after an abort %u, left unfinished %u\n", capdir, (unsigned long long)sched_z80_calls,
               sched_lazy && sched_z80.aborts ? "lazy" : "every slice", sched_lazy_replays, sched_lazy_errors);
        if (sched_lazy_errors) fails++;
        printf("%s: live Z80: replies read by the 68000 %ld equal to MAME's, %ld not; Z80 I/O against the power-on log %ld equal, %ld not (log lines used %ld); Z80 at cycle %llu; unmodelled %X\n",
               capdir, reply_ok, reply_bad, zio_ok, zio_bad, zlog_n, (unsigned long long)hwz80_cycle(), hwz80_unmodelled);
        if (reply_bad || zio_bad || hwz80_unmodelled) fails++;
    }
    page_report();
    {   /* the 68000 interpreter (tools/recomp/m68k_interp.h): what it ran */
        extern uint64_t m68k_interp_insns __attribute__((weak)), m68k_interp_runs __attribute__((weak));
        if (&m68k_interp_insns) printf("%s: 68000 interpreter: %llu instructions in %llu runs\n", capdir, (unsigned long long)m68k_interp_insns, (unsigned long long)m68k_interp_runs);
    }
    if (NEO.calendar_r) { printf("%s: uPD4990A bits of port 0x320000 different from MAME's in %lu low-byte reads\n", capdir, (unsigned long)NEO.calendar_diff); if (NEO.calendar_diff) fails++; }
    if (viddir) { printf("%s: %ld frames handed over equal to MAME's (start state and %ld video writes), %ld mismatches\n", viddir, vframes, vwrites, vfails); if (vfails) fails++; }
    printf("%s: from power-on to interrupt %d, %d resets, %llu dispatches, io %ld (%ld reads worked out by the hardware layer, %ld from the outside world): %s\n",
           capdir, n, resets, disp, pio, own_reads, ext_reads, fails ? "FAIL" : "IDENTICAL");
    return fails ? 1 : 0;
}
