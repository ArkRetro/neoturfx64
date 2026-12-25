/* P2 (docs/P1_SIN_MAQUINA.md): the timeless logic (src/native/p1hw.c, native code of NATIVE_NOTIME=1) from the
 * 68000's power-on, the controls of a MAME inputs.txt by VBlank (VBlank n: the inputs of MAME frame n), no table of
 * the exact run. For finding what the boot and the attract wait on without time.
 *   p1boot IMAGE BIOS INPUTS STEPS [OUT]   (OUT: per VBlank "P1R" records as p1host's, for tools/p1cmp.py)
 * P1_STATE=FILE P1_IN=FILE: from that state with the N64 cartridge's table of reads (p1host P1_INTAB; INPUTS unused),
 * as src/native/p1_n64.c; P1_VID=FILE: per VBlank (at IRQ1's entry, the step done) "step fnv" of the VRAM below
 * 0x8600 and the palette bank shown, and P1_VDUMP=a,b,..: those VBlanks' video state into FILE.N (vram 0x8800 words,
 * the shown palette bank 0x1000 words, latch, aa counter, aa disabled; little-endian)
 * P1_SAVE=N:FILE:TABLE: a window for the measurement cartridge from the power-on run: the machine at VBlank N into FILE
 * and each read of the controls from it on into TABLE (p1host P1_INTAB's records): P1_STATE and P1_IN of a later run
 * P1_LSPC=ZOOMY (000-lo, zoomy.bin): each VBlank's picture through src/lspc.c's one-pass sprite path, its general one
 * (the same runs and jobs in the same order) and line by line (MAME's order; the same rectangles), those with IRQ2 writes
 * in their lines (turfmast) with them as the log; a difference stops
 * env P1_DSW (hex, MAME's DSW), P1_TRACE=1: a line per VBlank (step, PC of the wait, 0x101008) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "m68k_rt.h"
#include "neo/neo_hw.h"
#include "native/p1hw.h"
#include "lspc.h"
#define nhw_r16(a) mr16(a)   /* (kof_save_watch.h: the cartridge header, on the host through p1hw.c) */
#include "kof_save_watch.h"
#include "neo/upd4990a.h"
#include "audio/snd_proto.h"
void nat_run(uint32_t pc);
static uint8_t __attribute__((aligned(4096))) rom[0x600000], bios[0x20000];
typedef struct { uint64_t at; uint8_t *p, bit, val; } inev_t;
static inev_t inev[200000]; static int ninev, pinev;
static uint32_t nsteps; static FILE *out; static int trace;
static size_t load(const char *path, uint8_t *b, size_t max, int swap) {
    FILE *f = fopen(path, "rb"); if (!f) { perror(path); exit(2); }
    size_t n = fread(b, 1, max, f);
    if (fgetc(f) != EOF) { fprintf(stderr, "%s: longer than %zu bytes\n", path, max); exit(2); }
    fclose(f);
    if (swap) for (size_t i = 0; i + 1 < n; i += 2) { uint8_t t = b[i]; b[i] = b[i + 1]; b[i + 1] = t; }
    return n;
}
static void read_inputs(const char *path) {
    FILE *f = fopen(path, "r"); if (!f) { perror(path); exit(2); }
    char line[256];
    while (fgets(line, sizeof line, f) && ninev < (int)(sizeof inev / sizeof inev[0])) {
        int fr = atoi(line), val = line[strlen(line) - 2] == '1';
        static const char *joy[8] = {"Up","Down","Left","Right","A","B","C","D"};
        inev_t e = {(uint64_t)fr, 0, 0, (uint8_t)val};
        if (strstr(line, "Coin 1 ")) { e.p = &p1_in.coin; e.bit = 0; }
        else if (strstr(line, "Coin 2 ")) { e.p = &p1_in.coin; e.bit = 1; }
        else if (strstr(line, "1 Player Start")) { e.p = &p1_in.start; e.bit = 0; }
        else if (strstr(line, "2 Players Start")) { e.p = &p1_in.start; e.bit = 1; }
        else if (strstr(line, ":TEST Service Mode ")) { e.p = &p1_in.test; e.bit = 0; }
        else if (strstr(line, ":JOY1 P1 Z ")) { e.p = &p1_in.autoz; e.bit = 0; }   /* (the N64 pad's Z: p1hw.c's autofire) */
        else if (strstr(line, ":JOY2 P2 Z ")) { e.p = &p1_in.autoz; e.bit = 1; }
        else if (strstr(line, "Service 1 ")) { e.p = &p1_in.service; e.bit = 0; }
        else for (int pl = 0; pl < 2; pl++) for (int b = 0; b < 8; b++) {
            char k[32]; snprintf(k, sizeof k, ":JOY%d P%d %s ", pl + 1, pl + 1, joy[b]);
            if (strstr(line, k)) { e.p = &p1_in.joy[pl]; e.bit = (uint8_t)b; }
        }
        if (!e.p) continue;
        inev[ninev++] = e;
    }
    fclose(f);
}
static FILE *intab, *vid; static char *vdump; static const char *vdpath;
static void on_port(uint32_t pc) {
    uint8_t b[12];
    if (fread(b, 1, 12, intab) != 12) { fprintf(stderr, "p1boot: the table's end at %06X\n", pc); exit(0); }
    uint32_t tpc = (uint32_t)b[0] << 16 | b[1] << 8 | b[2];
    if (tpc != pc) { fprintf(stderr, "p1boot: read at %06X, the table's at %06X\n", pc, tpc); exit(1); }
    p1_reply = b[3]; p1_in.joy[0] = b[4]; p1_in.joy[1] = b[5]; p1_in.dsw = b[6]; p1_in.start = b[7];
    p1_in.coin = b[8]; p1_in.service = b[9]; p1_in.test = b[10];
}
static uint32_t save_n; static char save_st[512], save_in[512]; static FILE *savef;
static void rec_port(uint32_t pc) {
    if (!savef) return;
    uint8_t b[12] = {(uint8_t)(pc >> 16), (uint8_t)(pc >> 8), (uint8_t)pc, sndp_reply(), p1_in.joy[0], p1_in.joy[1], p1_in.dsw, p1_in.start, p1_in.coin, p1_in.service, p1_in.test, 0};
    fwrite(b, 1, 12, savef);
}
static void video(uint32_t j) {
    const uint16_t *pal = NEO.pal + ((NEO.latch & 0x80) ? 0x1000 : 0);
    if (vid) {
        uint32_t h = 2166136261u;
        for (int i = 0; i < 0x8600; i++) { h = (h ^ (NEO.vram[i] & 0xff)) * 16777619u; h = (h ^ (NEO.vram[i] >> 8)) * 16777619u; }
        for (int i = 0; i < 0x1000; i++) { h = (h ^ (pal[i] & 0xff)) * 16777619u; h = (h ^ (pal[i] >> 8)) * 16777619u; }
        fprintf(vid, "%u %u %08x\n", j, P1_GSTEP(), h);
    }
    if (vdump) {
        char k[16]; snprintf(k, sizeof k, ",%u,", j);
        if (strstr(vdump, k)) {
            char path[512]; snprintf(path, sizeof path, "%s.%u", vdpath, j);
            FILE *f = fopen(path, "wb"); fwrite(NEO.vram, 2, 0x8800, f); fwrite(pal, 2, 0x1000, f);
            uint8_t r[3] = {NEO.latch, NEO.aa_counter, NEO.aa_disabled}; fwrite(r, 1, 3, f); fclose(f);
        }
    }
}
/* P1_IRQ2W=FILE: "VBlank line address data cycle-in-line" of each VRAM write of IRQ2 (turfmast), before that VBlank */
#ifdef GAME_TURFMAST
static FILE *irqf; static uint32_t irqj;
/* (and, for P1_LSPC, the picture's log as nhw.c's nhw_live_vram makes it: the writes of its lines that change their word) */
static lspc_write_t irqw[4096]; static int nirqw;
static void irq2_w(int64_t t, uint32_t a, uint16_t d) {
    int l = (int)(t / 768) - 24;
    if (irqf) fprintf(irqf, "%u %d %x %x %d\n", irqj + 1, l, a, d, (int)(t % 768));
    if (l >= LSPC_FIRST_LINE && a < 0x8800 && NEO.vram[a] != d) {
        if (nirqw == 4096) { fprintf(stderr, "p1boot: more than 4096 writes in a picture\n"); exit(1); }
        irqw[nirqw++] = (lspc_write_t){(int16_t)l, LSPC_W_VRAM, (uint16_t)a, d, NEO.vram[a]};
    }
}
extern void (*p1_irq2_whook)(int64_t, uint32_t, uint16_t);
static void irq2_log(uint32_t j) {
    irqj = j; if (!irqf && getenv("P1_IRQ2W")) { irqf = fopen(getenv("P1_IRQ2W"), "w"); }
    p1_irq2_whook = irq2_w; nirqw = 0;
}
#else
static void irq2_log(uint32_t j) { (void)j; }
static lspc_write_t irqw[1]; static const int nirqw = 0;
#endif
static uint8_t *zoomy; static uint32_t lsh, lsn, lspics, lsruns, lsrects; static bool ls_line;
extern int lspc_no_direct; extern uint32_t lspc_rst_stat[2];
static void lsb(const void *p, size_t n) { const uint8_t *b = p; for (size_t i = 0; i < n; i++) lsh = (lsh ^ b[i]) * 16777619u; }
static bool ls_run(void *ctx, const lspc_run_t *u, int n) {
    (void)ctx;
    for (; n; n--, u++, lsn++) {
        lspc_run_t r = *u; lsb(&r.code, 4); lsb(&r.line0, 2); lsb(&r.line1, 2); lsb(&r.x, 2); lsb(&r.slot, 2); lsb(&r.r0, 6);
    }
    return true;
}
static bool ls_job(void *ctx, const lspc_job_t *j) {
    (void)ctx; if (!j) { lsb("end", 3); return true; }
    lsb(&j->n, 2); lsb(&j->visible, 1); lsb(&j->x, 2); lsb(&j->y, 2); lsb(&j->s0, 2); lsb(&j->s1, 2); lsb(&j->zx, 3);
    for (int i = 0; i < j->ntiles; i++) { lsb(&j->tile[i].bw, 4); lsb(&j->tile[i].tile, 4); }
    lsn++; return true;
}
static lspc_rect_t *ls_rc[2]; static int ls_rn;
static bool ls_rect(void *ctx, const lspc_run_t *u, int n) {
    lspc_rect_t *o = ctx;
    for (; n; n--, u++) { lspc_piece_t p[LSPC_MAX_PIECES]; int np = lspc_run_pieces(u, p);
        for (int i = 0; i < np; i++) { if (ls_rn == 200000) return false; o[ls_rn++] = lspc_piece_rect(u, p + i); } }
    return true;
}
static uint32_t lsraster;
static void ls_undo(void) { for (int i = nirqw - 1; i >= 0; i--) NEO.vram[irqw[i].addr] = irqw[i].old; }
/* a picture with IRQ2's writes in its lines: the sprite path as runs and with jobs, and line by line: the same rectangles
 * and the VRAM as the step left it */
static void lspc_raster(uint32_t j) {
    lspc_state_t st = {0}; st.vram = NEO.vram; st.aa_counter = NEO.aa_counter; st.aa_disabled = NEO.aa_disabled;
    static uint16_t end[0x8800]; memcpy(end, NEO.vram, sizeof end);
    static lspc_rect_t *rc[3]; int rn[3];
    if (!rc[0]) for (int k = 0; k < 3; k++) rc[k] = calloc(200000, sizeof(lspc_rect_t));
    for (int k = 0; k < 3; k++) {
        ls_undo(); lspc_state_t s = st; lspc_pre_reset(); ls_rn = 0;
        if (k == 0) rn[0] = lspc_build(&s, irqw, nirqw, zoomy, 0xfffff, NULL, rc[0], 200000);
        else { lspc_build_path(&s, irqw, nirqw, zoomy, 0xfffff, NULL, ls_rect, NULL, rc[k], k == 1 ? -1 : 0); rn[k] = ls_rn; }
        if (memcmp(end, NEO.vram, sizeof end)) { fprintf(stderr, "p1boot: picture %u: the VRAM after the build %d is not the step's\n", j, k); exit(1); }
        if (k && (rn[k] != rn[0] || memcmp(rc[k], rc[0], (size_t)rn[0] * sizeof(lspc_rect_t)))) { fprintf(stderr, "p1boot: picture %u (%d raster writes): rectangles %d with jobs, %d by the way %d, or they differ\n", j, nirqw, rn[0], rn[k], k); exit(1); }
    }
    lspics++; lsraster++; lsrects += (uint32_t)rn[0];
}
static void lspc_steps(uint32_t j) {
    if (nirqw) { lspc_raster(j); return; }
    lspc_state_t st = {0}; st.vram = NEO.vram; st.aa_counter = NEO.aa_counter; st.aa_disabled = NEO.aa_disabled;
    uint32_t h[2], n[2];
    for (int k = 0; k < 2; k++) {
        lspc_no_direct = k; lsh = 2166136261u; lsn = 0; lspc_pre_reset();
        lspc_state_t s = st; int r = lspc_build_path(&s, NULL, 0, zoomy, 0xfffff, NULL, ls_run, ls_job, NULL, -1);
        lsb(&r, 4); h[k] = lsh; n[k] = lsn;
    }
    lspc_no_direct = 0;
    if (h[0] != h[1] || n[0] != n[1]) { fprintf(stderr, "p1boot: picture %u: %u runs and jobs in one pass (%08x), %u by the general path (%08x)\n", j, n[0], h[0], n[1], h[1]); exit(1); }
    int rn[2];
    if (!ls_rc[0]) for (int k = 0; k < 2; k++) ls_rc[k] = calloc(200000, sizeof(lspc_rect_t));
    { lspc_state_t s = st; lspc_pre_reset(); rn[0] = lspc_build(&s, NULL, 0, zoomy, 0xfffff, NULL, ls_rc[0], 200000); }
    { lspc_state_t s = st; ls_rn = 0; lspc_pre_reset(); lspc_build_path(&s, NULL, 0, zoomy, 0xfffff, NULL, ls_rect, NULL, ls_rc[1], 0); rn[1] = ls_rn; }
    if (rn[0] != rn[1] || memcmp(ls_rc[0], ls_rc[1], (size_t)rn[0] * sizeof(lspc_rect_t))) { fprintf(stderr, "p1boot: picture %u: rectangles %d, line by line %d, or they differ\n", j, rn[0], rn[1]); exit(1); }
    lspics++; lsruns += n[0]; lsrects += (uint32_t)rn[0];
}
static void ls_end(void) { fprintf(stderr, "p1boot: %u pictures equal by the three ways (%u with raster writes: %u in one pass, %u by the general path): %u runs and jobs, %u rectangles\n", lspics, lsraster, lspc_rst_stat[0], lspc_rst_stat[1], lsruns, lsrects); }
#ifdef NAT_OVL_HOST   /* tools/p1_ovlseq.sh: P1_OVLSEQ, the overlay groups in the order the code needs them, 0xffff at each VBlank (native_rt.h) */
extern FILE *nat_ovl_seqf; void nat_ovl_seq_irq(void);
/* P1_USE: per VBlank the phase (0x101ADC, big-endian word) as "S phase", and each 4 KB page of the P ROM at its first read since
 * the phase changed ("P page"; the pages without access until then): tools/p1_preload.py */
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>
static FILE *usef;
static void on_rom(int sig, siginfo_t *si, void *u) {
    (void)u; uint8_t *a = si->si_addr;
    if (a < rom || a >= rom + sizeof rom) { signal(sig, SIG_DFL); return; }
    uint32_t pg = (uint32_t)(a - rom) >> 12; mprotect(rom + (pg << 12), 4096, PROT_READ); fprintf(usef, "P %u\n", (unsigned)pg);
}
static void use_step(void) {
    static int ph = -1; int p = NEO.ram[0x1adc] << 8 | NEO.ram[0x1add];
    if (p != ph) { if (ph < 0) { struct sigaction sa = {.sa_sigaction = on_rom, .sa_flags = SA_SIGINFO}; sigaction(SIGSEGV, &sa, NULL); }
        ph = p; mprotect(rom, sizeof rom, PROT_NONE); }
    fprintf(usef, "S %d\n", p);
}
#endif
/* P1_ENLOG=1: a line per VBlank where the energy bar (p1hw.c, P1_ENERGY=1 turns it on), the ship's invulnerability
 * 0x1016AD, its state (the ship's +2, 0x101A0C its address), the lives 0x10132A/B or the shots fired (0xD24A's edge:
 * 0x10169D set) change, with the logic step 0x101008; at the end the shots and the charge's top (P1_ENFROM: from that
 * VBlank on) */
static int enlog; static uint32_t enfrom, shots, shot0, shot1, charge_max;
static void energy_end(void) { fprintf(stderr, "EN end: %u VBlanks with a shot fired (0x10169D), the first %u, the last %u; charge 0x101696 at most %u\n", shots, shot0, shot1, charge_max); }
static void energy_log(uint32_t j) {
    static uint8_t last[8]; static int first = 1;
    uint32_t sh = (uint32_t)NEO.ram[0x1a0c] << 24 | NEO.ram[0x1a0d] << 16 | NEO.ram[0x1a0e] << 8 | NEO.ram[0x1a0f];
    uint8_t st = (sh >> 16 & 0xff) == 0x10 ? NEO.ram[(sh + 2) & 0xffff] : 0xff;
    if (j < enfrom) goto log;
    if (NEO.ram[0x169d]) { shots++; if (!shot0) shot0 = j; shot1 = j; }
    if (NEO.ram[0x1696] > charge_max) charge_max = NEO.ram[0x1696];
log:;
    uint8_t now[8] = {p1_energy, NEO.ram[0x16ad] ? 1 : 0, st, NEO.ram[0x132a], NEO.ram[0x132b], NEO.ram[0x1736], NEO.ram[0x1ab0] ? 1 : 0, 0};
    if (first || memcmp(now, last, sizeof now))
        fprintf(stderr, "EN vb %u step %u energy %u inv %u(%u) state %02x lives %u/%u turn %u demo %u absorbed %u deaths %u shots %u\n", j,
                P1_GSTEP(), p1_energy, now[1], NEO.ram[0x16ad], st, now[3], now[4], now[5], now[6],
                p1_energy_absorbed, p1_energy_deaths, shots);
    memcpy(last, now, sizeof now); first = 0;
}
/* P1_REPLY=FILE (tools/turf_cmp.py --replies: "VBlank reply count" lines, decimal and hex): what counts time and not steps, as
 * the capture had it at that step: the reply the game reads (0x80412) and its count of VBlanks 0x102E55, before the IRQ1
 * handler's own +1 (100 or more: left as the code counts it, tools/turf_vb.py). The checks only */
static FILE *repf; static long rep_at = -1; static unsigned rep_v, rep_c;
static void reply_rec(uint32_t j) {
    static int once; if (!once++ && getenv("P1_REPLY")) { repf = fopen(getenv("P1_REPLY"), "r"); if (!repf) { perror("P1_REPLY"); exit(2); } }
    if (!repf) return;
    for (;;) {
        if (rep_at >= 0 && rep_at <= (long)j) { p1_reply_rec = (int)rep_v; if (rep_c < 256) NEO.ram[0x2e55] = (uint8_t)rep_c; rep_at = -1; }
        if (rep_at >= 0 || fscanf(repf, "%ld %x %x", &rep_at, &rep_v, &rep_c) != 3) return;
    }
}
static void on_vblank(uint32_t j) {
    reply_rec(j);
    if (enlog) energy_log(j);
#ifdef NAT_OVL_HOST
    static int once; if (!once++ && getenv("P1_OVLSEQ")) { nat_ovl_seqf = fopen(getenv("P1_OVLSEQ"), "wb"); if (!nat_ovl_seqf) { perror("P1_OVLSEQ"); exit(2); } }
    nat_ovl_seq_irq();
    static int uonce; if (!uonce++ && getenv("P1_USE")) { usef = fopen(getenv("P1_USE"), "w"); if (!usef) { perror("P1_USE"); exit(2); } }
    if (usef) use_step();
#endif
    video(j);
    /* P1_SNDLOG=FILE: "VBlank command" (hexadecimal) of each sound command, as the cartridge's "KOF SNDCMD" */
    static FILE *sl; static uint32_t sn; if (!sl && getenv("P1_SNDLOG")) { sl = fopen(getenv("P1_SNDLOG"), "w"); if (!sl) { perror("P1_SNDLOG"); exit(2); } }
    if (sl) for (; sn < p1_nsnd && sn < P1_SND_MAX; sn++) fprintf(sl, "%u %02x\n", j, p1_snd[sn].cmd);
    if (zoomy) lspc_steps(j);
    irq2_log(j);
    if (p1_unmapped) { fprintf(stderr, "p1boot: access not modelled %07X at VBlank %u\n", p1_unmapped, j); exit(1); }
    /* P1_PAUSE=1: the port's pause (p1hw.c p1_pause_begin, as p1_n64.c play_vblank): the inputs' VBlanks are the
     * console's, so those of a pause go by without a step, and the later events come that many steps later */
    static uint32_t pz_off; static int pz_on = -1; if (pz_on < 0) pz_on = getenv("P1_PAUSE") && *getenv("P1_PAUSE") == '1';
    /* P1_SAVEWATCH=1: the cartridge's save requests (src/kof_save_watch.h, kof_main.c frame_cb) by VBlank, with a hash of the backup RAM */
    static int sw = -1; static kof_save_watch_t sww; if (sw < 0) sw = getenv("P1_SAVEWATCH") != NULL;
    if (sw) { unsigned e = kof_save_watch(&sww);
        if (e) { uint32_t h = 2166136261u; for (unsigned i = 0; i < 65536; i++) h = (h ^ NEO.sram[i]) * 16777619u;
            fprintf(stderr, "SAVE %u ev %u modes %u %u slot %04x-%04x sram %08x\n", j, e, sww.mode[0], sww.mode[1], (unsigned)NEO.slot_lo, (unsigned)NEO.slot_hi, h); }
        kof_save_watch_done(e); }
    /* P1_FORK=N (a search from a state, legitimate inputs only, no RAM written): at VBlank N a server on stdin. Lines:
     *   T FILE MIN MAX ADDR VAL: a trial, in a child: FILE's events (MAME input lines, VBlanks from here on) in place of
     *     those left; it runs until the byte ADDR (0x10xxxx), once it has been something else, is VAL again at least MIN VBlanks on, or MAX VBlanks, and prints
     *     "R vblank" and the P1_FORKOUT bytes (a,b,..: 0x10xxxx; +w: the word), then ends
     *   F FILE N: a child with FILE's events goes on to VBlank N and serves there (this one waits for it to end)
     *   Q: this server ends (its parent then prints "B" and serves again; send nothing more before that B) */
    static long fk_at = -2, fk_min, fk_max; static uint32_t fk_addr, fk_t0; static int fk_val, nfo = -1; static uint32_t fo[32]; static int fow[32];
    if (fk_at == -2) { fk_at = getenv("P1_FORK") ? atol(getenv("P1_FORK")) : -1; fk_max = -1;
        const char *w = getenv("P1_FORKOUT"); nfo = 0;
        for (char *e; w && *w && nfo < 32; w = *e ? e + 1 : e) { fo[nfo] = (uint32_t)strtoul(w, &e, 16) & 0xffff; fow[nfo] = *e == 'w'; if (*e == 'w') e++; nfo++; } }
    static int fk_seen; if (fk_max >= 0 && NEO.ram[fk_addr] != fk_val) fk_seen = 1;
    if (fk_max >= 0 && ((fk_seen && j - fk_t0 >= (uint32_t)fk_min && NEO.ram[fk_addr] == fk_val) || j - fk_t0 >= (uint32_t)fk_max)) {
        printf("R %u", j); for (int i = 0; i < nfo; i++) printf(" %x", fow[i] ? NEO.ram[fo[i]] << 8 | NEO.ram[fo[i] + 1] : NEO.ram[fo[i]]);
        printf("\n"); fflush(stdout); _exit(0);
    }
    while ((long)j == fk_at) {
        char line[600], f[512]; long a1, a2; unsigned ad; int v;
        if (!fgets(line, sizeof line, stdin) || line[0] == 'Q') _exit(0);
        int tr = sscanf(line, "T %511s %ld %ld %x %x", f, &a1, &a2, &ad, &v) == 5, fw = !tr && sscanf(line, "F %511s %ld", f, &a1) == 2;
        if (!tr && !fw) { fprintf(stderr, "p1boot: P1_FORK: %s", line); _exit(2); }
        fflush(stdout); fflush(stderr);
        pid_t c = fork();
        if (c == 0) {
            ninev = pinev; read_inputs(f);
            if (tr) { fk_min = a1; fk_max = a2; fk_addr = ad & 0xffff; fk_val = v; fk_t0 = j; fk_at = -1; }
            else { fk_at = a1; printf("S %u\n", (unsigned)a1); fflush(stdout); }
            break;
        }
        int st; waitpid(c, &st, 0);
        if (!WIFEXITED(st) || WEXITSTATUS(st)) { printf("X %d\n", st); fflush(stdout); }
        if (fw) { printf("B\n"); fflush(stdout); }   /* (the child server has ended: this one reads stdin again) */
    }
    while (pinev < ninev && inev[pinev].at <= j + pz_off) { inev_t *e = &inev[pinev++]; *e->p = (uint8_t)((*e->p & ~(1u << e->bit)) | (unsigned)e->val << e->bit); }
    if (pz_on && p1_pause_begin(p1_in.start)) {
        uint32_t f = j + pz_off;
        do {
            if (pinev >= ninev) { fprintf(stderr, "p1boot: paused at VBlank %u with no input left\n", j); exit(0); }
            f++;
            while (pinev < ninev && inev[pinev].at <= f) { inev_t *e = &inev[pinev++]; *e->p = (uint8_t)((*e->p & ~(1u << e->bit)) | (unsigned)e->val << e->bit); }
        } while (!p1_pause_end(p1_in.start));
        pz_off = f - j;
    }
    /* P1_PAUSE_AT=V (a window's table of reads, P1_IN, has no START): the player in turn's START pressed and released
     * at VBlank V, for the pause's condition there (the log) and its two presses kept from the steps */
    static long pz_at = -2; if (pz_at == -2) pz_at = getenv("P1_PAUSE_AT") ? atol(getenv("P1_PAUSE_AT")) : -1;
    if ((long)j == pz_at) {
        uint8_t b = (uint8_t)(NEO.ram[0x1736] ? 2 : 1);
        int on = p1_pause_begin(b); fprintf(stderr, "p1boot: P1_PAUSE_AT %u: pause %s\n", j, on ? "on" : "refused");
        if (on) { p1_pause_end(0); if (!p1_pause_end(b)) exit(3); p1_pause_end(0); }
    }
    if (save_n && j == save_n) { p1_state_save(save_st, p1_now); savef = fopen(save_in, "wb"); if (!savef) { perror(save_in); exit(2); } }
    const uint8_t *m = NEO.ram + (R.a[7] & 0xffff);
    if (trace) fprintf(stderr, "VB %u pc %06x step %u\n", j, (unsigned)(m[2] << 24 | m[3] << 16 | m[4] << 8 | m[5]) & 0xffffff, P1_GSTEP());
    /* P1_WATCH=a,b,..: "VBlank address value" when one of those work-RAM bytes (0x10xxxx) changes, as MAME's watch.txt */
    static int nw = -1; static uint32_t wa[32]; static int wv[32]; static FILE *wf;
    if (nw < 0) { nw = 0; const char *w = getenv("P1_WATCH"); wf = getenv("P1_WATCHF") ? fopen(getenv("P1_WATCHF"), "w") : stderr;
        for (char *e; w && *w && nw < 32; w = *e ? e + 1 : e) { wa[nw] = (uint32_t)strtoul(w, &e, 16) & 0xffff; wv[nw++] = -1; } }
    for (int i = 0; i < nw; i++) if (NEO.ram[wa[i]] != wv[i]) { wv[i] = NEO.ram[wa[i]]; fprintf(wf, "%u %06x %02x\n", j, 0x100000 | wa[i], wv[i]); }
    if (out) { uint32_t h[4] = {0x52315031u, j, 0xffffffffu, R.a[7]}; fwrite(h, 4, 4, out); fwrite(NEO.ram, 1, 0x10000, out); }
    /* P1_OUTV=FILE: A7, the work RAM, the VRAM and the palette bank shown at each VBlank from P1_OUTVFROM on (tools/turf_vb.py) */
    static FILE *ov; static uint32_t ovf; static int ovo; if (!ovo++ && getenv("P1_OUTV")) { ov = fopen(getenv("P1_OUTV"), "wb"); ovf = getenv("P1_OUTVFROM") ? (uint32_t)atoi(getenv("P1_OUTVFROM")) : 0; if (!ov) { perror("P1_OUTV"); exit(2); } }
    if (ov && j >= ovf) { fwrite(&j, 4, 1, ov); fwrite(&R.a[7], 4, 1, ov); fwrite(NEO.ram, 1, 0x10000, ov); fwrite(NEO.vram, 2, 0x8800, ov); fwrite(NEO.pal + ((NEO.latch & 0x80) ? 0x1000 : 0), 2, 0x1000, ov); }
    if (j > nsteps) { fprintf(stderr, "p1boot: %u VBlanks, step %u, %u sound commands\n", j - 1, P1_GSTEP(), p1_nsnd); exit(0); }
}
int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "usage: p1boot IMAGE BIOS INPUTS STEPS [OUT]\n"); return 2; }
    size_t psize = load(argv[1], rom, sizeof rom, 0);
    load(argv[2], bios, sizeof bios, 1);
    NEO.rom = rom; NEO.rom_size = (uint32_t)psize; NEO.rom_resident = (uint32_t)psize; NEO.bios = bios;
    read_inputs(argv[3]); nsteps = (uint32_t)atoi(argv[4]);
    if (argc > 5) out = fopen(argv[5], "wb");
    if (getenv("P1_VID")) { vid = fopen(getenv("P1_VID"), "w"); vdpath = getenv("P1_VID"); }
    if (getenv("P1_VDUMP")) { vdump = malloc(strlen(getenv("P1_VDUMP")) + 3); sprintf(vdump, ",%s,", getenv("P1_VDUMP")); }
    if (getenv("P1_LSPC")) {
        FILE *f = fopen(getenv("P1_LSPC"), "rb"); zoomy = calloc(1, 0x10000);
        if (!f || fread(zoomy, 1, 0x10000, f) != 0x10000) { perror("P1_LSPC"); return 2; }
        fclose(f); lspc_init(zoomy); atexit(ls_end);
    }
    p1_energy_on = getenv("P1_ENERGY") && *getenv("P1_ENERGY") == '1';
    if (getenv("P1_STATE")) {   /* the measurement cartridge's start (p1_n64.c), on the host */
        static p1_state_t st;
        if (!p1_state_load(getenv("P1_STATE"), &st)) { fprintf(stderr, "not a P1 state\n"); return 2; }
        intab = fopen(getenv("P1_IN"), "rb"); if (!intab) { perror("P1_IN"); return 2; }
        p1_vblank_hook = on_vblank; p1_port_hook = on_port;
        p1_in_irq = 1;
        nat_run(mr32(0x64) & 0xffffff);
        return 1;
    }
    trace = getenv("P1_TRACE") != NULL;
    enlog = getenv("P1_ENLOG") != NULL; if (enlog) atexit(energy_end);
    if (getenv("P1_ENFROM")) enfrom = (uint32_t)atoi(getenv("P1_ENFROM"));   /* (the shots and the charge counted from that VBlank on) */
    if (getenv("P1_ALARM")) alarm((unsigned)atoi(getenv("P1_ALARM")));   /* (under gdb: where a hang is) */
    if (getenv("P1_DSW") && *getenv("P1_DSW")) p1_in.dsw = (uint8_t)~strtoul(getenv("P1_DSW"), NULL, 16);
    if (getenv("P1_SAVE")) { if (sscanf(getenv("P1_SAVE"), "%u:%511[^:]:%511s", &save_n, save_st, save_in) != 3) return 2; p1_port_hook = rec_port; }
    p1_vblank_hook = on_vblank; p1_clock = 1; sndp_init(); upd4990a_init(2000, 1, 1, 7, 0, 0, 0);
    /* power-on: the BIOS's vectors (the system latch 0: the BIOS at 0), bank 0, SR 0x2700 */
    memset(&R, 0, sizeof R); NEO.latch = 0; NEO.bank_base = 0x100000;
    R.sys = 0x2700; R.a[7] = mr32(0);
    nat_run(mr32(4) & 0xffffff);
    return 1;
}
