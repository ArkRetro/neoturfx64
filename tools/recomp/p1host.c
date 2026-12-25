/* P1 on the host (docs/P1_SIN_MAQUINA.md): the recompiled code without time (build/p1/pulstar_native.c, tools/
 * native68k.py NATIVE_NOTIME) on src/native/p1hw.c, from an exact run's machine at an IRQ1 handler's entry (nathost
 * NATHOST_P1STATE), with the capture's controls per step: at P1's VBlank j, the ones in force at the j-th later
 * interrupt of the exact run that came in at a wait (IRQTAB, nathost NATHOST_IRQTAB; tools/p1cmp.py pairs the same
 * way). Out: at each VBlank's handler entry "P1R" + step + the interrupt paired + a7 + the work RAM (64 KB), to OUT for
 * tools/p1cmp.py.
 * The controls each read sees (src/native/p1hw.c p1_port_hook): in an interrupt handler, those in force at the paired
 * interrupt; in the logic, those in force at the exact run's same read (the same PC's i-th read in the same step:
 * nathost NATHOST_P1PORTS), which must exist.
 *   p1host IMAGE BIOS STATE IRQTAB PORTS INPUTS OUT STEPS */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "neo/neo_hw.h"
#include "native/p1hw.h"
#include "m68k_rt.h"
void nat_run(uint32_t pc);

static uint8_t rom[0x600000], bios[0x20000];
static p1_state_t st;
static FILE *out; static uint32_t nsteps;
/* the exact run's interrupts from the start on in runs of the same logic step v (0x101008 at their entry; the game
 * resets the counter, so a value comes back: the runs in order): each run's last interrupt (the controls step v + 1
 * reads are those in force there) and its first that came in at a wait (-1: none, step v + 1 began at once, the
 * logic having overrun a frame) */
#define NSEQ 65536
static struct { uint32_t v; int wait_n; int64_t last_cyc; int rd0, rd1, nirq, bios; } seq[NSEQ]; static int nseq, pseq = 1;   /* (run 0: the start's own interrupt) */
static int64_t *irq_cyc; static int *irq_run; static int nirq;
/* the logic's reads of the exact run (mask 0), in order, each run's [rd0, rd1) */
typedef struct { uint32_t pc; int64_t cyc; uint8_t used, reply, has_reply; } rd_t;
static rd_t *rd; static int nrd;
typedef struct { uint64_t at; uint8_t *p; uint8_t bit, val; } inev_t;
static inev_t inev[262144]; static int ninev, pinev;

static size_t load(const char *path, uint8_t *dst, size_t n, int swap) {
    FILE *f = fopen(path, "rb"); if (!f) { perror(path); exit(2); }
    size_t k = fread(dst, 1, n, f); fclose(f);
    if (swap) for (size_t i = 0; i + 1 < k; i += 2) { uint8_t t = dst[i]; dst[i] = dst[i + 1]; dst[i + 1] = t; }
    return k;
}
/* the waits P1 makes (native68k.py NATIVE_NOTIME's: 0x204c's loop, the BIOS's 0xc18714) */
static int at_wait(uint32_t pc) { return (pc >= 0x204c && pc <= 0x2054) || (pc >= 0xc18714 && pc <= 0xc1871a); }
/* the BIOS's own wait, inside the IRQ1 handler that takes a coin (0xc112f8 lets the next one in) and in the start it
 * makes of the game's USER routine: the step counter stays, so each of those interrupts is a run of its own */
static int at_bios_wait(uint32_t pc) { return pc >= 0xc18714 && pc <= 0xc1871a; }
static void read_irqtab(const char *path, uint64_t from) {
    FILE *f = fopen(path, "r"); if (!f) { perror(path); exit(2); }
    int n; unsigned long long cyc; unsigned pc, a7, w;
    while (fscanf(f, "%d %llu %x %x %u", &n, &cyc, &pc, &a7, &w) == 5) {
        if (cyc < from) continue;
        if (!nseq || seq[nseq - 1].v != w || at_bios_wait(pc)) { if (nseq == NSEQ) break; seq[nseq].v = w; seq[nseq].wait_n = -1; seq[nseq].bios = at_bios_wait(pc); nseq++; }
        seq[nseq - 1].last_cyc = (int64_t)cyc; seq[nseq - 1].nirq++;
        if (!(nirq & 0xffff)) { irq_cyc = realloc(irq_cyc, (nirq + 0x10000) * sizeof *irq_cyc); irq_run = realloc(irq_run, (nirq + 0x10000) * sizeof *irq_run); }
        irq_cyc[nirq] = (int64_t)cyc; irq_run[nirq] = nseq - 1; nirq++;
        if (at_wait(pc) && seq[nseq - 1].wait_n < 0) seq[nseq - 1].wait_n = n;
    }
    fclose(f);
}
static void read_ports(const char *path, uint64_t from) {
    FILE *f = fopen(path, "r"); if (!f) { perror(path); exit(2); }
    unsigned pc, w, mask, addr, val, size; unsigned long long cyc; int q = 0, nskip = 0;
    for (int k = 0; k < nseq; k++) seq[k].rd0 = seq[k].rd1 = -1;
    while (fscanf(f, "%x %llu %u %u %x %x %u", &pc, &cyc, &w, &mask, &addr, &val, &size) == 7) {
        if (cyc < from || !nirq || (addr & 0xff0000u) == 0x3c0000u) continue;   /* (the LSPC's reads: no controls) */
        while (q + 1 < nirq && irq_cyc[q + 1] <= (int64_t)cyc) q++;   /* the last interrupt before the read */
        if (irq_cyc[q] > (int64_t)cyc) continue;
        int r = irq_run[q];
        if (seq[r].v != w || (q + 1 < nirq && irq_run[q + 1] != r && seq[irq_run[q + 1]].bios)) r++;   /* (before the step's first interrupt) */
        /* (the step that resets the counter reads some controls before it, with the counter at the step before's + 1: by
         * its place between the two runs' interrupts it is the next run's) */
        if (r >= nseq || (seq[r].v != w && (!r || w != seq[r - 1].v + 1))) { nskip++; continue; }   /* (not in a step's run: P1 stops if it reads there) */
        if (!(nrd & 0xffff)) rd = realloc(rd, (nrd + 0x10000) * sizeof *rd);
        if (seq[r].rd0 < 0) seq[r].rd0 = nrd;
        rd[nrd].pc = pc; rd[nrd].cyc = (int64_t)cyc; rd[nrd].used = 0;
        /* (the reply: the high byte, a byte read at an even address or a word's high half) */
        rd[nrd].has_reply = (addr & 0xfe0000u) == 0x320000u && !(addr & 1); rd[nrd].reply = (uint8_t)(size == 2 ? val >> 8 : val);
        nrd++; seq[r].rd1 = nrd;
    }
    fclose(f);
    if (nskip) fprintf(stderr, "p1host: %d reads of the exact run in no step's run\n", nskip);
}
static void read_inputs(const char *path) {   /* nathost.c's (capture_chain.lua KOF_INPUTS) */
    FILE *f = fopen(path, "r"); if (!f) { perror(path); exit(2); }
    char line[256];
    while (fgets(line, sizeof line, f) && ninev < (int)(sizeof inev / sizeof inev[0])) {
        int fr = atoi(line), val = line[strlen(line) - 2] == '1';
        static const char *joy[8] = {"Up","Down","Left","Right","A","B","C","D"};
        inev_t e = {(uint64_t)(fr - 1) * NEO_FRAME_CYCLES, 0, 0, (uint8_t)val};
        if (strstr(line, "Coin 1 ")) { e.p = &p1_in.coin; e.bit = 0; }
        else if (strstr(line, "Coin 2 ")) { e.p = &p1_in.coin; e.bit = 1; }
        else if (strstr(line, "1 Player Start")) { e.p = &p1_in.start; e.bit = 0; }
        else if (strstr(line, "2 Players Start")) { e.p = &p1_in.start; e.bit = 1; }
        else if (strstr(line, ":TEST Service Mode ")) { e.p = &p1_in.test; e.bit = 0; }
        else if (strstr(line, "Service 1 ")) { e.p = &p1_in.service; e.bit = 0; }
        else for (int pl = 0; pl < 2; pl++) for (int b = 0; b < 8; b++) {
            char k[32]; snprintf(k, sizeof k, ":JOY%d P%d %s ", pl + 1, pl + 1, joy[b]);
            if (strstr(line, k)) { e.p = &p1_in.joy[pl]; e.bit = (uint8_t)b; }
        }
        if (!e.p) { fprintf(stderr, "input not handled: %s", line); exit(2); }
        inev[ninev++] = e;
    }
    fclose(f);
}
static void inputs_to(uint64_t cyc) {
    static uint64_t last;
    if (cyc < last) { memset(&p1_in, 0, sizeof p1_in); pinev = 0; }   /* (an earlier time: again from the start) */
    last = cyc;
    uint8_t dsw = p1_in.dsw;
    while (pinev < ninev && inev[pinev].at <= cyc) {
        inev_t *e = &inev[pinev++];
        *e->p = (uint8_t)((*e->p & ~(1u << e->bit)) | (unsigned)e->val << e->bit);
    }
    p1_in.dsw = dsw;
}
static FILE *intab, *loadf;   /* P1_INTAB=FILE: each read of the controls, "pc + p1_in" (the N64 measurement's, src/native/p1hw.c P1_NHW);
                                P1_LOAD=FILE: per VBlank "step player enemy sprites" (p1hw.h p1_load) */
static void in_rec(uint32_t pc) {
    if (!intab) return;
    uint8_t b[12] = {(uint8_t)(pc >> 16), (uint8_t)(pc >> 8), (uint8_t)pc, 0, p1_in.joy[0], p1_in.joy[1], p1_in.dsw, p1_in.start, p1_in.coin, p1_in.service, p1_in.test, 0};
    fwrite(b, 1, 12, intab);
}
static uint32_t irq_now;   /* the run whose last interrupt P1's handler stands for */
/* P1_SND=FILE: the sound commands, "v cmd" (hex), v the logic counter (0x101008) at the write (as nathost
 * NATHOST_P1SND writes the exact run's; tools/p1snd.py compares them), taken at each VBlank */
static FILE *sndf; static uint32_t snd_tot;
static void snd_drain(void) {
    if (!sndf) return;
    for (uint32_t i = 0; i < p1_nsnd && i < P1_SND_MAX; i++) fprintf(sndf, "%u %02x\n", p1_snd[i].step, p1_snd[i].cmd);
    if (p1_nsnd > P1_SND_MAX) fprintf(sndf, "overflow %u\n", p1_nsnd);
    snd_tot += p1_nsnd; p1_nsnd = 0;
}
/* a read of the controls: the exact run's same read (the same PC), its time's controls and the reply it got. In a
 * VBlank's handlers: the first one at that PC from the paired interrupt on; in the logic: the next unused one at that
 * PC in the step's run */
static int rd_from;   /* (the reads from the paired interrupt on: the index the handlers' search starts at) */
static void take(int i, uint32_t pc) {
    rd[i].used = 1; inputs_to((uint64_t)rd[i].cyc);
    if (rd[i].has_reply) p1_reply = rd[i].reply;
    in_rec(pc);
}
static void on_port(uint32_t pc) {
    if (p1_in_irq) {
        for (int i = rd_from; i < nrd && rd[i].cyc < seq[irq_now].last_cyc + NEO_FRAME_CYCLES; i++)
            if (!rd[i].used && rd[i].pc == pc && rd[i].cyc >= seq[irq_now].last_cyc) { take(i, pc); return; }
        fprintf(stderr, "P1: a handler's read at %06X after step %u that the exact run did not make\n", pc, seq[irq_now].v);
        exit(1);
    }
    int r = pseq;   /* the step running: the run after the last VBlank's */
    if (r < nseq && seq[r].rd0 >= 0)
        for (int i = seq[r].rd0; i < seq[r].rd1; i++) if (!rd[i].used && rd[i].pc == pc) { take(i, pc); return; }
    /* (the USER routine's start takes the exact run over interrupts with the counter still at 0, P1 none: the next run's) */
    if (r + 1 < nseq && seq[r].v == 0 && seq[r].wait_n < 0 && seq[r + 1].rd0 >= 0)
        for (int i = seq[r + 1].rd0; i < seq[r + 1].rd1; i++) if (!rd[i].used && rd[i].pc == pc) { take(i, pc); return; }
    fprintf(stderr, "P1: a read of the controls at %06X in step %u that the exact run did not make\n", pc, r < nseq ? seq[r].v : 0);
    exit(1);
}
#ifdef P1_COUNT
/* the bus writes by kind (8, 16, 32) and region (address >> 16), and by instruction: printed at the end */
static unsigned long long bs_n[3][256]; static unsigned long long bs_pc[0x100000];
void p1_bs(uint32_t k, uint32_t a, uint32_t ipc) {
    int i = (k & 0xff) == 8 ? 0 : (k & 0xff) == 16 ? 1 : 2; bs_n[i][(a >> 16) & 0xff]++; bs_pc[(ipc & 0xffffff) >> 1 & 0xfffff]++;
}
static void bs_print(unsigned steps) {
    for (int i = 0; i < 3; i++) for (int r = 0; r < 256; r++)
        if (bs_n[i][r]) fprintf(stderr, "P1COUNT w%d %02x0000 %.1f per step\n", 8 << i, r, (double)bs_n[i][r] / steps);
    for (int k = 0; k < 15; k++) { unsigned long long m = 0; int b = 0;
        for (int j = 0; j < 0x100000; j++) if (bs_pc[j] > m) { m = bs_pc[j]; b = j; }
        if (!m) break; fprintf(stderr, "P1COUNT pc %06x %.1f per step\n", b << 1, (double)m / steps); bs_pc[b] = 0; }
}
#endif
static void on_vblank(uint32_t j) {
    if (p1_unmapped) { fprintf(stderr, "P1: access not modelled %07X at step %u\n", p1_unmapped, j); exit(1); }
    uint32_t v = (uint32_t)(NEO.ram[0x1008] << 8 | NEO.ram[0x1009]);
    snd_drain();
    /* the run of step v: the next ones of the exact run's (P1's steps are the same sequence) */
    int k = pseq; while (k < nseq && k < pseq + 2 && seq[k].v != v) k++;
    if (j > nsteps || k >= nseq || seq[k].v != v) {
#ifdef P1_COUNT
        bs_print(j - 1);
#endif
        fflush(out); fprintf(stderr, "p1host: %u VBlanks, logic step %u%s; %u sound commands\n", j - 1, v,
                            j > nsteps ? "" : k >= nseq ? " (the capture's end)" : " (not the exact run's next step: stopped)", snd_tot + p1_nsnd); if (sndf) fclose(sndf); exit(0);
    }
    pseq = k + 1; irq_now = (uint32_t)k;
    while (rd_from < nrd && rd[rd_from].cyc < seq[k].last_cyc) rd_from++;
    if (loadf) { int pl, en, sp; p1_load(NEO.ram, NEO.vram, &pl, &en, &sp); fprintf(loadf, "%u %u %d %d %d\n", j, v, pl, en, sp); }
    /* P1_IRQS=1 (a test of what else differs): as many VBlanks at this wait as the exact run had interrupts in step v */
    if (getenv("P1_IRQS")) p1_repeat = (uint32_t)(seq[k].nirq - 1);
    uint32_t hdr[4] = {0x52315031u, v, (uint32_t)seq[k].wait_n, R.a[7]};
    fwrite(hdr, 4, 4, out); fwrite(NEO.ram, 1, 0x10000, out);
}
#ifdef NAT_WWATCH
/* P1_WW=LO:HI (hex, work RAM offsets): the native code's writes there, with the step */
void nat_ww(uint32_t a, uint32_t v, int sz, uint32_t pc) {
    static int on = -1; static unsigned lo, hi;
    if (on < 0) { const char *q = getenv("P1_WW"); on = q && sscanf(q, "%x:%x", &lo, &hi) == 2; }
    unsigned o = a & 0xffff;
    /* P1_STEPS=FROM:TO:FILE: the work RAM as each logic step from FROM to TO begins (the write of 0x101008, the step
     * counter, before it), whatever the interrupts did: P1 and the exact run compared step for step (tools/p1cmp.py --steps) */
    static FILE *sf; static int son = -1; static unsigned s0, s1;
    if (son < 0) { const char *q = getenv("P1_STEPS"); char path[512]; son = q && sscanf(q, "%u:%u:%511s", &s0, &s1, path) == 3 && (sf = fopen(path, "wb")); }
    if (son && o == 0x1008 && sz == 2 && v >= s0 && v <= s1) {
        uint32_t h[4] = {0x53315031u, v, 0, 0}; fwrite(h, 4, 4, sf); fwrite(NEO.ram, 1, 0x10000, sf); fflush(sf); }
    if (on && o + (unsigned)sz > lo && o < hi)
        fprintf(stderr, "WW step %u pc %06x %05x=%0*x\n", (unsigned)(NEO.ram[0x1008] << 8 | NEO.ram[0x1009]), pc, o, sz * 2, v);
}
#endif
int main(int argc, char **argv) {
    if (argc < 9) { fprintf(stderr, "usage: p1host IMAGE BIOS STATE IRQTAB PORTS INPUTS OUT STEPS\n"); return 2; }
    size_t psize = load(argv[1], rom, sizeof rom, 0);
    load(argv[2], bios, sizeof bios, 1);
    NEO.rom = rom; NEO.rom_size = (uint32_t)psize; NEO.rom_resident = (uint32_t)psize; NEO.bios = bios;
    if (!p1_state_load(argv[3], &st)) { fprintf(stderr, "%s: not a P1 state\n", argv[3]); return 2; }
    read_irqtab(argv[4], st.cyc);   /* (from the start's own interrupt on)*/
    read_ports(argv[5], st.cyc);
    if (*argv[6]) read_inputs(argv[6]);
    inputs_to(st.cyc);
    if (getenv("P1_DSW") && *getenv("P1_DSW")) p1_in.dsw = (uint8_t)~strtoul(getenv("P1_DSW"), NULL, 16);
    out = fopen(argv[7], "wb"); if (!out) { perror(argv[7]); return 2; }
    nsteps = (uint32_t)atoi(argv[8]);
    p1_vblank_hook = on_vblank; p1_port_hook = on_port;
    if (getenv("P1_INTAB") && *getenv("P1_INTAB")) intab = fopen(getenv("P1_INTAB"), "wb");
    if (getenv("P1_SND") && *getenv("P1_SND")) sndf = fopen(getenv("P1_SND"), "w");
    if (getenv("P1_LOAD") && *getenv("P1_LOAD")) loadf = fopen(getenv("P1_LOAD"), "w");
    /* the state is at the handler's entry: the handler, then (its RTE) the wait it came in at, on from there */
    p1_in_irq = 1;   /* (its reads are the handler's: until it returns, native_rt.h nat_run_) */
    nat_run(mr32(0x64) & 0xffffff);
    return 1;
}
