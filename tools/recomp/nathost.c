/* nathost: the native kof98 code on nhw from power-on on the host, with the per-frame dump of tools/framediff.py
 * (docs/CPU.md 10). Owner: lane A.
 *   nathost IMAGE BIOS CAPTURE_DIR DUMP [LAST]
 * IMAGE: build/prog/p68k.bin; BIOS: the user's sp-s2.sp1; CAPTURE_DIR: a power-on capture (init_ram.bin,
 * init_sram.bin, calendar.txt, the e*_ram.bin files that give the number of interrupts); DUMP: the NFD1 file.
 * NATHOST_INPUTS=FILE: the capture's controls; NATHOST_CALENDAR: its power-on date without calendar.txt
 * (tools/check_native.sh sets both from the capture's run.sh, as tools/check_nhw.sh). */
#include <setjmp.h>
#include <stdio.h>
#include "native/p1hw.h"
#include <stdlib.h>
#include <string.h>
#include "neo/neo_hw.h"
#include "native/nhw.h"
#include "m68k_rt.h"
#include "kof_save_watch.h"
int nat_dump_open(const char *path); void nat_dump_frame(int n); void nat_dump_close(void);

m68k_t R;
uint32_t m68k_exception(uint32_t vector, uint32_t return_pc) { (void)vector; R.pc = return_pc; return PC_FAULT; }
void m68k_reset_instruction(void) { fprintf(stderr, "RESET instruction\n"); exit(1); }
void kof98_native_reset(void);
extern void (*nat_irq_hook)(int n);
extern uint64_t nat_exact_runs, nat_exact_insns, nat_calls_interp;

static uint8_t rom[0x600000], bios[0x20000];
static jmp_buf done; static int last, cur = -1;   /* cur: the interrupt the run reached (on_irq) */
static uint64_t first_cyc, origin; static int base = -1, resets, first_resets;
/* NATHOST_INPUTS=FILE (capture_chain.lua KOF_INPUTS format, as hwchain.c read_inputs): the capture's controls, each
 * from power-on cycle (frame - 1) * NEO_FRAME_CYCLES, applied at the first I/O read at or after it */
extern void (*nat_read_hook)(void);
typedef struct { uint64_t at; uint8_t *p; uint8_t bit, val; } inev_t;
static inev_t inev[262144]; static int ninev, pinev; static nhw_inputs_t inp;   // (a whole game: 78244 changes by the end of stage 6)
static void read_inputs(const char *path) {
    FILE *f = fopen(path, "r"); if (!f) { perror(path); exit(2); }
    char line[256];
    while (fgets(line, sizeof line, f)) {
        if (ninev == (int)(sizeof inev / sizeof inev[0])) { fprintf(stderr, "%s: more than %d input changes\n", path, ninev); exit(2); }
        int fr = atoi(line), val = line[strlen(line) - 2] == '1';
        static const char *joy[8] = {"Up","Down","Left","Right","A","B","C","D"};
        inev_t e = {(uint64_t)(fr - 1) * NEO_FRAME_CYCLES, 0, 0, (uint8_t)val};
        if (strstr(line, "Coin 1 ")) { e.p = &inp.coin; e.bit = 0; }
        else if (strstr(line, "Coin 2 ")) { e.p = &inp.coin; e.bit = 1; }
        else if (strstr(line, "1 Player Start")) { e.p = &inp.start; e.bit = 0; }
        else if (strstr(line, "2 Players Start")) { e.p = &inp.start; e.bit = 1; }
        else if (strstr(line, ":TEST Service Mode ")) { e.p = &inp.test; e.bit = 0; }   /* as lane C's covhost.c */
        else if (strstr(line, "Service 1 ")) { e.p = &inp.service; e.bit = 0; }
        else for (int pl = 0; pl < 2; pl++) for (int b = 0; b < 8; b++) {
            char k[32]; snprintf(k, sizeof k, ":JOY%d P%d %s ", pl + 1, pl + 1, joy[b]);
            if (strstr(line, k)) { e.p = &inp.joy[pl]; e.bit = (uint8_t)b; }
        }
        if (!e.p) { fprintf(stderr, "input not handled: %s", line); exit(2); }
        inev[ninev++] = e;
    }
    fclose(f);
}
extern uint64_t nat_read_until; extern int nat_read_until_ok;
#ifdef NAT_WWATCH
/* NATHOST_WW=LO:HI (hex, work RAM offsets; a build with NATIVE_XCF=-DNAT_WWATCH): the native code's writes there */
void nat_ww(uint32_t a, uint32_t v, int sz, uint32_t pc) {
    static int on = -1; static unsigned lo, hi;
    if (on < 0) { const char *q = getenv("NATHOST_WW"); on = q && sscanf(q, "%x:%x", &lo, &hi) == 2; }
    unsigned o = a & 0xffff;
    /* NATHOST_STEPS=FROM:TO:FILE: the work RAM as each logic step from FROM to TO begins (the write of 0x101008, the step
     * counter, before it), whatever the interrupts did: P1 and the exact run compared step for step (tools/p1cmp.py --steps) */
    static FILE *sf; static int son = -1; static unsigned s0, s1;
    if (son < 0) { const char *q = getenv("NATHOST_STEPS"); char path[512]; son = q && sscanf(q, "%u:%u:%511s", &s0, &s1, path) == 3 && (sf = fopen(path, "wb")); }
    if (son && o == 0x1008 && sz == 2 && v >= s0 && v <= s1) {
        uint32_t h[4] = {0x53315031u, v, 0, 0}; fwrite(h, 4, 4, sf); fwrite(NEO.ram, 1, 0x10000, sf); fflush(sf); }
    if (on && o + (unsigned)sz > lo && o < hi)
        fprintf(stderr, "WW step %u pc %06x %05x=%0*x cyc %llu\n", (unsigned)(NEO.ram[0x1008] << 8 | NEO.ram[0x1009]), pc, o, sz * 2, v, (unsigned long long)nhw_cyc);
}
#endif
void (*framedump_io_hook)(int w, uint32_t a, uint32_t d, int size);
static FILE *p1_ports; static char p1_pend[96];   /* (the read_hook line, ended with its address and value by p1_io) */
static FILE *p1_sndf;   /* NATHOST_P1SND=FILE: each write of the sound latch, "v cmd cycle" (cmd hex): the logic counter 0x101008 then (tools/p1snd.py) */
static void p1_io(int w, uint32_t a, uint32_t d, int size) {
    if (w && p1_sndf && (a & 0xff0001u) == 0x320000u)
        fprintf(p1_sndf, "%u %02x %llu\n", (unsigned)(NEO.ram[0x1008] << 8 | NEO.ram[0x1009]), (unsigned)(size == 2 ? d >> 8 : d) & 0xff, (unsigned long long)nhw_cyc);
    if (w || !p1_pend[0] || (a & 0xf00000u) != 0x300000u) return;
    fprintf(p1_ports, "%s %06x %x %d\n", p1_pend, (unsigned)(a & 0xffffff), (unsigned)d, size); p1_pend[0] = 0;
}   /* NATHOST_P1PORTS=FILE (P1, tools/recomp/p1host.c): each I/O read (0x3xxxxx), "pc cycle w101008 mask address value size": its PC, cycle, the logic step, the interrupt mask, and what it read */
static void read_hook(void) {
    int ch = 0;
    if (p1_ports) snprintf(p1_pend, sizeof p1_pend, "%06x %llu %u %u", (unsigned)(R.ipc & 0xffffff), (unsigned long long)nhw_cyc, (unsigned)(NEO.ram[0x1008] << 8 | NEO.ram[0x1009]), (unsigned)(R.sys >> 8 & 7));
    while (pinev < ninev && inev[pinev].at <= nhw_cyc) {
        inev_t *e = &inev[pinev++];
        *e->p = (uint8_t)((*e->p & ~(1u << e->bit)) | (unsigned)e->val << e->bit); ch = 1;
    }
    if (ch) nhw_set_inputs(&inp);
    nat_read_until = pinev < ninev ? inev[pinev].at : ~0ull;   /* nat_nhw.c nat_tp_skip: no change before it */
}
static size_t loaded;   /* the bytes the last load read */
static void load(const char *path, uint8_t *dst, size_t n, int swap, int must) {
    FILE *f = fopen(path, "rb");
    /* must == 2: up to n bytes (the program image: tools/game_program.py, its maincpu region) */
    if (!f || ((loaded = fread(dst, 1, n, f)) != n && !(must == 2 && loaded > 0 && !(loaded & 0xfffff)))) {
        if (must) { fprintf(stderr, "cannot read %s\n", path); exit(2); } if (f) fclose(f); return; }
    fclose(f);
    if (swap) for (size_t i = 0; i < n; i += 2) { uint8_t t = dst[i]; dst[i] = dst[i + 1]; dst[i + 1] = t; }
}
#ifdef NAT_TRACE
/* NATHOST_TRACE=FILE (tools/nat_trace.sh, built with -DNAT_TRACE): the PCs the interpreter ran and the targets of the
 * indirect JMP / JSR it took, as tools/trace_coverage.py's pcs.jsonl (one "pcs" line with all of them, an "edges"
 * line) for tools/native68k.py --trace: a run equal frame by frame to a MAME capture runs the same code as MAME */
static uint8_t tr_pc[0x1000000 / 16];   /* one bit per even address */
#define TR_E 65536
static struct { uint32_t f, t, n; } tr_e[TR_E]; static int tr_full;
/* NATHOST_TRACE_COUNTS=FILE: also how many times the interpreter ran each PC ("pc count" lines, hex and decimal) */
static uint32_t tr_cnt[0x1000000 / 2];
void nat_trace(uint32_t pc, uint32_t npc, int ind) {
    pc &= 0xffffff; tr_pc[pc >> 4] |= (uint8_t)(1u << (pc >> 1 & 7)); tr_cnt[pc >> 1]++;
    if (!ind) return;
    npc &= 0xffffff;
    uint32_t h = (pc * 2654435761u ^ npc * 40503u) & (TR_E - 1);
    for (int k = 0; k < TR_E; k++, h = (h + 1) & (TR_E - 1)) {
        if (tr_e[h].n && tr_e[h].f == pc && tr_e[h].t == npc) { tr_e[h].n++; return; }
        if (!tr_e[h].n) { tr_e[h].f = pc; tr_e[h].t = npc; tr_e[h].n = 1; return; }
    }
    tr_full = 1;
}
/* nat_trace_call: code with no function that native code called (nat_call_pc: an indirect JSR or JMP the code took
 * natively, so not among the interpreter's edges, or an RTS to a continuation the code pushed, as 0xb47a's
 * "move.l #$b556,d0; movem.l d0,-(a7)"): the runtime runs it as a function, so the traces give it as an entry
 * ("entries" line; tools/native_funcs.py load) */
static uint8_t tr_ent[0x1000000 / 16];
void nat_trace_call(uint32_t pc) { pc &= 0xffffff; tr_ent[pc >> 4] |= (uint8_t)(1u << (pc >> 1 & 7)); }
static void trace_write(void) {
    const char *path = getenv("NATHOST_TRACE"); if (!path || !*path) return;
    FILE *f = fopen(path, "w"); if (!f) { perror(path); exit(2); }
    if (tr_full) { fprintf(stderr, "nathost: more indirect edges than %d\n", TR_E); exit(2); }
    fputs("{\"frame\": 0, \"pcs\": [", f); int first = 1;
    for (uint32_t a = 0; a < 0x1000000; a += 2)
        if (tr_pc[a >> 4] >> (a >> 1 & 7) & 1) { fprintf(f, first ? "%u" : ", %u", a); first = 0; }
    fputs("]}\n{\"edges\": [", f); first = 1;
    for (int k = 0; k < TR_E; k++)
        if (tr_e[k].n) { fprintf(f, first ? "[%u, %u, %u]" : ", [%u, %u, %u]", tr_e[k].f, tr_e[k].t, tr_e[k].n); first = 0; }
    fputs("]}\n{\"entries\": [", f); first = 1;
    for (uint32_t a = 0; a < 0x1000000; a += 2)
        if (tr_ent[a >> 4] >> (a >> 1 & 7) & 1) { fprintf(f, first ? "%u" : ", %u", a); first = 0; }
    fputs("]}\n", f); fclose(f);
    if ((path = getenv("NATHOST_TRACE_COUNTS")) && *path) {
        if (!(f = fopen(path, "w"))) { perror(path); exit(2); }
        for (uint32_t a = 0; a < 0x1000000; a += 2) if (tr_cnt[a >> 1]) fprintf(f, "%06X %u\n", a, tr_cnt[a >> 1]);
        fclose(f);
    }
}
#endif
#ifdef NAT_BUSSTAT
/* NATHOST_BUSSTAT=FILE (tools/check_native.sh NATIVE_BUSSTAT): the bus helpers' calls per (kind, address, PC): "kind
 * address pc count" lines, hex but the count */
#define BS_N (1 << 20)
static struct { uint32_t k, a, pc; uint64_t n; } bs_t[BS_N]; static int bs_full;
void nat_busstat(uint32_t k, uint32_t a, uint32_t ipc) {
    a &= 0xffffff; ipc &= 0xffffff;
    uint32_t h = (a * 2654435761u ^ ipc * 40503u ^ k * 97u) & (BS_N - 1);
    for (int i = 0; i < BS_N; i++, h = (h + 1) & (BS_N - 1)) {
        if (bs_t[h].n && bs_t[h].k == k && bs_t[h].a == a && bs_t[h].pc == ipc) { bs_t[h].n++; return; }
        if (!bs_t[h].n) { bs_t[h].k = k; bs_t[h].a = a; bs_t[h].pc = ipc; bs_t[h].n = 1; return; }
    }
    bs_full = 1;
}
static void busstat_write(void) {
    const char *path = getenv("NATHOST_BUSSTAT"); if (!path || !*path) return;
    FILE *f = fopen(path, "w"); if (!f) { perror(path); exit(2); }
    if (bs_full) fprintf(f, "# table full\n");
    for (int i = 0; i < BS_N; i++) if (bs_t[i].n) fprintf(f, "%03X %06X %06X %llu\n", bs_t[i].k, bs_t[i].a, bs_t[i].pc, (unsigned long long)bs_t[i].n);
    fclose(f);
}
#endif
#ifdef NAT_HOTPROF
/* tools/native_hot.sh: per function, the interrupts in which it ran (native_rt.h NAT_ENTER), into NATHOST_HOT */
/* and the sum of its places in the order in which the functions first ran in each interrupt */
extern uint32_t nat_hot_frame, nat_hot_frames[]; extern uint64_t nat_hot_rank[]; extern const uint32_t nat_entry_pc[]; extern const int nat_nentries;
static void hot_write(void) {
    FILE *f = fopen(getenv("NATHOST_HOT"), "w"); if (!f) { perror("NATHOST_HOT"); exit(2); }
    fprintf(f, "FRAMES %u\n", nat_hot_frame);
    for (int k = 0; k < nat_nentries; k++) if (nat_hot_frames[k]) fprintf(f, "%06X %u %llu\n", nat_entry_pc[k], nat_hot_frames[k], (unsigned long long)nat_hot_rank[k]);
    fclose(f);
    /* NATHOST_HOT.runs: per function, the interrupts it ran in (start:count ...), for the overlay groups */
    struct nat_hot_runs { uint32_t *r, n, cap; }; extern struct nat_hot_runs nat_hot_runs[];
    char path[512]; snprintf(path, sizeof path, "%s.runs", getenv("NATHOST_HOT"));
    if (!(f = fopen(path, "w"))) { perror(path); exit(2); }
    for (int k = 0; k < nat_nentries; k++) if (nat_hot_runs[k].n) {
        fprintf(f, "%06X", nat_entry_pc[k]);
        for (uint32_t i = 0; i < nat_hot_runs[k].n; i++) fprintf(f, " %u:%u", nat_hot_runs[k].r[2 * i], nat_hot_runs[k].r[2 * i + 1]);
        fputc('\n', f);
    }
    fclose(f);
}
/* NATHOST_CYC=F0:F1:FILE (native_rt.h nat_cyc_at): "frame pc entries cycles first" for each function that ran */
extern uint32_t nat_cyc_f0, nat_cyc_f1, nat_cyc_n; extern uint64_t (*nat_cyc_acc)[3];
static void cyc_open(void) {
    const char *e = getenv("NATHOST_CYC"); unsigned a, b; if (!e || sscanf(e, "%u:%u:", &a, &b) != 2 || b <= a) return;
    nat_cyc_f0 = a; nat_cyc_f1 = b; nat_cyc_n = (uint32_t)nat_nentries; nat_cyc_acc = calloc((size_t)(b - a) * nat_cyc_n, sizeof *nat_cyc_acc);
}
static void cyc_write(void) {
    const char *e = getenv("NATHOST_CYC"); if (!nat_cyc_acc) return; const char *path = strchr(strchr(e, ':') + 1, ':') + 1;
    FILE *f = fopen(path, "w"); if (!f) { perror(path); exit(2); }
    for (uint32_t fr = nat_cyc_f0; fr < nat_cyc_f1; fr++)
        for (int k = 0; k < nat_nentries; k++) { uint64_t *c = nat_cyc_acc[(uint64_t)(fr - nat_cyc_f0) * nat_cyc_n + k];
            if (c[0] || c[1]) fprintf(f, "%u %06X %llu %llu %llu\n", fr, nat_entry_pc[k], (unsigned long long)c[0], (unsigned long long)c[1], (unsigned long long)c[2]); }
    fclose(f);
}
#endif
#ifdef NAT_OVL_HOST
/* the loads per interrupt: the most in one, the interrupts with any (the N64's KOF NATOVL max_per_irq) */
static uint32_t ovl_prev, ovl_max, ovl_irqs;
#endif
/* NATHOST_REGS=FILE (tools/check_native.sh: the capture's IN lines, "IN n=N pc=.. sr=.. d0=.. .. a7=.. usp=.. cyc=..",
 * MAME's registers at the IRQ1 handler's entry): at each interrupt the run's R (exact there: the interrupt is taken in
 * an exact run, the native code's locals written back) against them, SR and USP included (the PC is the vector, the
 * cycles checked by the dump); a stale register would otherwise show only where the handler saves it and nothing
 * overwrites it before the next RAM compare. Any difference fails the run. */
static FILE *regs_f; static uint64_t regs_checked, regs_bad; static int regs_first = -1; static char regs_msg[160];
static uint32_t regs_field(const char *ln, const char *k, int *ok) {
    char key[8]; snprintf(key, sizeof key, " %s=", k);
    const char *s = strstr(ln, key);
    if (!s) { *ok = 0; return 0; }
    return (uint32_t)strtoul(s + strlen(key), NULL, 16);
}
static void regs_check(int n) {
    char ln[512]; int k = -1;
    while (fgets(ln, sizeof ln, regs_f)) if (sscanf(ln, "IN n=%d", &k) == 1 && k >= n) break;
    if (k != n) { regs_bad++; if (regs_first < 0) { regs_first = n; snprintf(regs_msg, sizeof regs_msg, "no IN line"); } return; }
    static const char *const nm[18] = {"d0","d1","d2","d3","d4","d5","d6","d7","a0","a1","a2","a3","a4","a5","a6","a7","sr","usp"};
    uint32_t run[18];
    for (int i = 0; i < 8; i++) { run[i] = R.d[i]; run[8 + i] = R.a[i]; }
    run[16] = get_sr(); run[17] = R.other_sp;   /* (in the handler, S set: other_sp is the USP) */
    int bad = 0;
    for (int i = 0; i < 18; i++) {
        int ok = 1; uint32_t m = regs_field(ln, nm[i], &ok);
        if (!ok || m == run[i]) continue;
        if (!bad && regs_first < 0) { regs_first = n; snprintf(regs_msg, sizeof regs_msg, "%s MAME %08X, run %08X", nm[i], m, run[i]); }
        bad = 1;
    }
    regs_checked++; regs_bad += bad;
}
static unsigned save_requests;
static void on_irq(int n) {
    /* NATHOST_IRQTAB=FILE (P1, docs/P1_SIN_MAQUINA.md): one line per interrupt, "n cycle stacked_pc a7 w101008": where
     * the IRQ1 came in (the PC its frame holds) and the logic counter, for tools/p1cmp.py's pairing of P1's steps.
     * NATHOST_P1STATE=K:FILE: the machine at interrupt K's handler entry (p1_state_t, src/native/p1hw.h), P1's start */
    { static FILE *tf; static int on = -1;
      if (on < 0) { const char *q = getenv("NATHOST_IRQTAB"); on = q && *q && (tf = fopen(q, "w")); }
      if (on) { const uint8_t *m = NEO.ram + (R.a[7] & 0xffff);
          fprintf(tf, "%d %llu %06x %08x %u\n", n, (unsigned long long)nhw_cyc, (unsigned)(m[2] << 24 | m[3] << 16 | m[4] << 8 | m[5]) & 0xffffff,
                  R.a[7], (unsigned)(NEO.ram[0x1008] << 8 | NEO.ram[0x1009])); } }
    { const char *q = getenv("NATHOST_P1STATE");
      /* (K "w": the first interrupt that came in at the main loop's wait, 0x204c-0x2054; "fF": the first such one in
       * MAME's frame F or later, from power-on, F's interrupt at cycle (F - 1) * 202752 and after) */
      static int done;
      const uint8_t *m = NEO.ram + (R.a[7] & 0xffff); unsigned spc = (unsigned)(m[2] << 24 | m[3] << 16 | m[4] << 8 | m[5]) & 0xffffff;
      if (q && *q && !done && (*q == 'w' || *q == 'f' ? spc >= 0x204c && spc <= 0x2054 && (*q == 'w' || (nhw_cyc - NEO.origin) / NEO_FRAME_CYCLES + 1 >= strtoull(q + 1, NULL, 10)) : atoi(q) == n)) { done = 1; fprintf(stderr, "nathost: P1 state at interrupt %d\n", n); void p1_state_save(const char *path, uint64_t cyc); p1_state_save(strchr(q, ':') + 1, nhw_cyc); } }
    /* NATHOST_P1SEGS=DIR (P1's check by segments between slowdowns): the state (as NATHOST_P1STATE) at each interrupt
     * at the main loop's wait whose previous interrupt was not at it (the first step after a slowdown), and at the
     * first one, as DIR/N.st, N the interrupt */
    { static int prev_wait = 0, on = -1; static const char *dir;
      if (on < 0) { dir = getenv("NATHOST_P1SEGS"); on = dir && *dir; }
      const uint8_t *m = NEO.ram + (R.a[7] & 0xffff); unsigned spc = (unsigned)(m[2] << 24 | m[3] << 16 | m[4] << 8 | m[5]) & 0xffffff;
      int w = spc >= 0x204c && spc <= 0x2054;
      if (on && w && !prev_wait) { char path[600]; void p1_state_save(const char *path, uint64_t cyc);
          snprintf(path, sizeof path, "%s/%d.st", dir, n); p1_state_save(path, nhw_cyc); }
      prev_wait = w; }
    /* NATHOST_LOAD=FILE (P1's load check, p1hw.h p1_load): per interrupt "n frame w101008 player enemy sprites" */
    { static FILE *lf; static int on = -1;
      if (on < 0) { const char *q = getenv("NATHOST_LOAD"); on = q && *q && (lf = fopen(q, "w")); }
      if (on) { int pl, en, sp; p1_load(NEO.ram, NEO.vram, &pl, &en, &sp);
          fprintf(lf, "%d %llu %u %d %d %d\n", n, (unsigned long long)((nhw_cyc - NEO.origin) / NEO_FRAME_CYCLES + 1),
                  (unsigned)(NEO.ram[0x1008] << 8 | NEO.ram[0x1009]), pl, en, sp); } }
#ifdef NAT_OVL_HOST
    { extern uint32_t nat_ovl_loads; uint32_t d = nat_ovl_loads - ovl_prev; ovl_prev = nat_ovl_loads;
      if (d > ovl_max) ovl_max = d; if (d) ovl_irqs++;
      extern FILE *nat_ovl_seqf; extern void nat_ovl_seq_irq(void);
      static int seq_open; if (!seq_open) { seq_open = 1; const char *q = getenv("NATHOST_OVLSEQ"); if (q && *q) nat_ovl_seqf = fopen(q, "wb"); }
      nat_ovl_seq_irq(); }
#endif
#ifdef NAT_HOTPROF
    nat_hot_frame = (uint32_t)n;
#endif
    /* NATHOST_FIRST_CYC=C and NATHOST_FIRST_RESETS=R (a window capture, KOF_FIRST > 1; tools/check_native.sh
     * takes them from its debug.log: the first IN line's cyc, and the RESET lines before it): the capture's
     * interrupt 0 is the run's first one after R watchdog resets whose count since the last reset (MAME's
     * totalcycles, nhw_cyc - NEO.origin) is C; the ones before it are not dumped, and a run that passes C without
     * an interrupt there stops */
    if (NEO.origin != origin) { origin = NEO.origin; resets++; }
    if (first_cyc) {
        if (base < 0) {
            uint64_t c = nhw_cyc - NEO.origin;
            if (resets < first_resets || c < first_cyc) {
                cur = n;
                if (nhw_unmodelled()) { fprintf(stderr, "unmodelled: nhw %08X at interrupt %d\n", nhw_unmodelled(), n); longjmp(done, 2); }
                return;
            }
            if (resets > first_resets || c > first_cyc) {
                fprintf(stderr, "no interrupt at the capture's first cycle %llu after %d resets: interrupt %d at %llu after %d\n",
                        (unsigned long long)first_cyc, first_resets, n, (unsigned long long)c, resets);
                longjmp(done, 2);
            }
            base = n;
        }
        n -= base;
    }
    cur = n;
    /* NATHOST_SAVE=1: the save requests src/kof_main.c would make (src/kof_save_watch.h), at the interrupt (the
     * port asks at the frame's end, line 240, after it): one line each, and their count at the end */
    { static int on = -1; if (on < 0) on = getenv("NATHOST_SAVE") && *getenv("NATHOST_SAVE");
      if (on) { static kof_save_watch_t w; unsigned ev = kof_save_watch(&w);
          for (int p = 0; p < 2; p++) if (ev >> p & 1) { save_requests++; printf("save: interrupt %d, 0x10fdb%x %u -> %u\n", n, 6 + p, w.prev[p], w.mode[p]); }
          if (ev & 4) { save_requests++; printf("save: interrupt %d, slot copy 0xd%05x-0xd%05x\n", n, NEO.slot_lo, NEO.slot_hi - 1); }
          kof_save_watch_done(ev); } }
    if (regs_f && n < last) regs_check(n);   /* (the last interrupt's state: the run stops there) */
    nat_dump_frame(n);
    if (nhw_unmodelled()) {
        fprintf(stderr, "unmodelled: nhw %08X at interrupt %d\n", nhw_unmodelled(), n);
        longjmp(done, 2);
    }
    if (n >= last) {
        /* NATHOST_VRAM=FILE: the LSPC's VRAM at the last interrupt (tools/boot_blocks.c: from power-on, the first) */
        const char *vp = getenv("NATHOST_VRAM");
        if (vp && *vp) { FILE *f = fopen(vp, "wb"); if (!f || fwrite(NEO.vram, 2, 0x8800, f) != 0x8800) { perror(vp); exit(2); } fclose(f); }
        longjmp(done, 1);
    }
}
#ifdef NATHOST_Z80
/* -DNATHOST_Z80 (tools/check_native.sh NATIVE_Z80=1): the live sound side instead of nhw's protocol model, as
 * hwchain's HWCHAIN_Z80: MAME's Z80 core on the BIOS's sm1 and the game's m1, the YM2610 model with its timers in
 * the scheduler (tools/recomp/hwz80.c). NATHOST_SM1, NATHOST_M1 and NATHOST_VROM (the V ROMs, one file or several
 * joined by ':', in order) name the ROMs. */
#include "hwz80.h"
#include "neo/neo_sched.h"
static uint8_t z_sm1[0x20000], z_m1[0x40000], *z_vrom; static uint32_t z_vsize;
static uint8_t z_vread(uint32_t a) { return a < z_vsize ? z_vrom[a] : 0; }
static uint8_t z_reply(void) {
    sched_advance(nhw_seen);
#ifdef NSCHED_ORACLE
    { void sched_oracle_reply_check(uint64_t, uint8_t); sched_oracle_reply_check(nhw_seen, hwz80_reply); }
#endif
    return hwz80_reply; }
/* NATHOST_SND_DUMP=FILE (with tools/check_native.sh NATIVE_Z80_RECOMP: snd_cpu.c's YM2610 samples): every sample the
 * sound side generates, as tools/ym2610/wav_check.py reads them (int32 FM L, FM R, SSG), taken after each Z80 run as
 * src/kof_main.c takes them for the AI (reading them changes nothing the emulation sees) */
extern uint32_t snd_samples(int32_t (*out)[3], uint32_t max) __attribute__((weak));
extern uint32_t snd_samples_dropped(void) __attribute__((weak));
static FILE *z_dump; static uint64_t z_dumped;
static sched_time_t (*z_run_inner)(sched_time_t);
static void z_drain(void) { int32_t b[1024][3]; uint32_t n; while ((n = snd_samples(b, 1024))) { fwrite(b, 12, n, z_dump); z_dumped += n; } }
static sched_time_t z_run_dump(sched_time_t t) { sched_time_t r = z_run_inner(t); z_drain(); return r; }
/* NATHOST_YM_LOG=FILE: every YM2610 data write as "cycle A|B reg value" (Z80 cycles; tools/mame/probe_ym.lua's
 * register and value columns) */
static FILE *z_ymlog, *z_iolog; static uint8_t z_yma[2];
static void z_io_log(int w, uint16_t port, uint8_t v, uint64_t cyc) {
    /* NATHOST_IO_LOG=FILE: every Z80 I/O access as tools/mame/probe_z80io.lua writes it (time = cycle * 250e9 as) */
    if (z_iolog) fprintf(z_iolog, "%c %04X %02X %llu %llu\n", w ? 'W' : 'R', port, v, (unsigned long long)(cyc / 4000000u),
                         (unsigned long long)(cyc % 4000000u) * 250000000000ull);
    if (!z_ymlog) return;
    uint8_t o = port & 0xff;
    if (!w || (o & 0xfc) != 4) return;
    if (!(o & 1)) z_yma[(o >> 1) & 1] = v;
    else fprintf(z_ymlog, "%llu %c %02x %02x\n", (unsigned long long)cyc, o & 2 ? 'B' : 'A', z_yma[(o >> 1) & 1], v);
}
/* NATHOST_M1_MAP=FILE (snd_cpu.c built with -DSND_READ_MAP: NATIVE_SND_CFLAGS=-DSND_READ_MAP): the m1's 256-byte
 * lines the sound CPU reads, one "cycle line" each time the line read changes */
extern void (*snd_m1_read_hook)(uint32_t off) __attribute__((weak));
extern int64_t snd_cycle(void) __attribute__((weak));
static FILE *z_m1map; static uint32_t z_m1last = ~0u;
static void z_m1_read(uint32_t off) {
    if (off >> 8 == z_m1last) return;
    z_m1last = off >> 8; fprintf(z_m1map, "%lld %u\n", (long long)snd_cycle(), z_m1last);
}
__attribute__((destructor)) static void z_dump_end(void) {
    if (!z_dump) return;
    z_drain(); fclose(z_dump);
    fprintf(stderr, "NATHOST_SND_DUMP: %llu samples, %u dropped\n", (unsigned long long)z_dumped, snd_samples_dropped());
}
static void z80_setup(void) {
    const char *s = getenv("NATHOST_SM1"), *m = getenv("NATHOST_M1"), *v = getenv("NATHOST_VROM");
    if (!s || !m || !v) { fprintf(stderr, "NATHOST_Z80: NATHOST_SM1, NATHOST_M1 and NATHOST_VROM\n"); exit(2); }
    load(s, z_sm1, sizeof z_sm1, 0, 0);
    load(m, z_m1, sizeof z_m1, 0, 0); if (!loaded || (loaded & (loaded - 1))) { fprintf(stderr, "%s: bad m1\n", m); exit(2); }
    hwz80_m1_mask = (uint32_t)loaded - 1;
    char buf[1024]; snprintf(buf, sizeof buf, "%s", v);
    for (char *f = strtok(buf, ":"); f; f = strtok(NULL, ":")) {
        FILE *fp = fopen(f, "rb"); if (!fp) { perror(f); exit(2); }
        fseek(fp, 0, SEEK_END); long n = ftell(fp); fseek(fp, 0, SEEK_SET);
        z_vrom = realloc(z_vrom, z_vsize + (size_t)n);
        if (fread(z_vrom + z_vsize, 1, (size_t)n, fp) != (size_t)n) { perror(f); exit(2); }
        fclose(fp); z_vsize += (uint32_t)n;
    }
    hwz80_init(z_sm1, z_m1, z_vread);
    /* NATHOST_Z80_TRACE=LO,HI: every Z80 instruction run in Z80 cycles [LO, HI) on stderr (hwz80.c's PC lines) */
    const char *zt = getenv("NATHOST_Z80_TRACE");
    if (zt && sscanf(zt, "%llu,%llu", (unsigned long long *)&hwz80_trace_lo, (unsigned long long *)&hwz80_trace_hi) == 2) hwz80_trace_pcs = 1;
    sched_z80.idle_until = 0;
    const char *sd = getenv("NATHOST_SND_DUMP");
    if (sd && *sd) {
        if (!snd_samples) { fprintf(stderr, "NATHOST_SND_DUMP: needs snd_cpu (NATIVE_Z80_RECOMP)\n"); exit(2); }
        if (!(z_dump = fopen(sd, "wb"))) { perror(sd); exit(2); }
        z_run_inner = sched_z80.run; sched_z80.run = z_run_dump;
    }
    const char *yl = getenv("NATHOST_YM_LOG");
    if (yl && *yl) { if (!(z_ymlog = fopen(yl, "w"))) { perror(yl); exit(2); } hwz80_io = z_io_log; }
    const char *mm = getenv("NATHOST_M1_MAP");
    if (mm && *mm) {
        if (!&snd_m1_read_hook) { fprintf(stderr, "NATHOST_M1_MAP: needs snd_cpu.c with -DSND_READ_MAP\n"); exit(2); }
        if (!(z_m1map = fopen(mm, "w"))) { perror(mm); exit(2); }
        snd_m1_read_hook = z_m1_read;
    }
    const char *il = getenv("NATHOST_IO_LOG");
    if (il && *il) { if (!(z_iolog = fopen(il, "w"))) { perror(il); exit(2); } hwz80_io = z_io_log; }
    NEO.sound_reply = z_reply; NEO.sound_latch_sync = hwz80_latch; NEO.audio_rom = hwz80_audio_rom; NEO.sound_reset = hwz80_reset;
}
#endif
int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "usage: nathost IMAGE BIOS CAPTURE_DIR DUMP [LAST]\n"); return 2; }
#ifdef NAT_HOTPROF
    cyc_open();
#endif
    load(argv[1], rom, sizeof rom, 0, 2);
    /* the P ROM size nhw's bank register checks: the image's (kof98's 6 MB image: the 5 MB the port pages) */
    uint32_t psize = loaded == 0x600000 ? 0x500000u : (uint32_t)loaded;
    load(argv[2], bios, sizeof bios, 1, 1);
    const char *cap = argv[3]; char p[512];
    last = 0;
    for (;; last++) { snprintf(p, sizeof p, "%s/e%04d_ram.bin", cap, last + 1); FILE *f = fopen(p, "rb"); if (!f) break; fclose(f); }
    if (argc > 5 && atoi(argv[5]) < last) last = atoi(argv[5]);
    /* NATHOST_LAST=N: run to interrupt N even past the capture's end (tools/native_hot.sh's long attract: a profile
     * only, nothing to compare there) */
    if (getenv("NATHOST_LAST") && *getenv("NATHOST_LAST")) last = atoi(getenv("NATHOST_LAST"));
    uint8_t cal[8]; int y, mo, d, dw, h, mi, se, have = 0;
    snprintf(p, sizeof p, "%s/calendar.txt", cap);
    FILE *cf = fopen(p, "r");
    if (cf) { have = fscanf(cf, "%d %d %d %d %d %d %d", &y, &mo, &d, &dw, &h, &mi, &se) == 7; fclose(cf); }
    /* NATHOST_CALENDAR="YEAR MONTH DAY DOW HOUR MIN SEC": the power-on date when the capture has no calendar.txt
     * (tools/check_nhw.sh calendar: its run.sh's KOF_EPOCH) */
    if (!have && getenv("NATHOST_CALENDAR") && *getenv("NATHOST_CALENDAR"))
        have = sscanf(getenv("NATHOST_CALENDAR"), "%d %d %d %d %d %d %d", &y, &mo, &d, &dw, &h, &mi, &se) == 7;
    if (have) { cal[0] = (uint8_t)(y >> 8); cal[1] = (uint8_t)y; cal[2] = (uint8_t)mo; cal[3] = (uint8_t)d; cal[4] = (uint8_t)dw; cal[5] = (uint8_t)h; cal[6] = (uint8_t)mi; cal[7] = (uint8_t)se; }
    nhw_init(rom, psize, bios, have ? cal : NULL);
    snprintf(p, sizeof p, "%s/init_ram.bin", cap); load(p, NEO.ram, sizeof NEO.ram, 0, 0);
    /* a window capture (NATHOST_FIRST_CYC set) runs from power-on too, so its init_sram.bin (tools/mame/capture_chain.lua:
     * the backup RAM at the window's IRQ 0, not at power-on) is not loaded: MAME powered on with a fresh one */
    if (!(getenv("NATHOST_FIRST_CYC") && *getenv("NATHOST_FIRST_CYC"))) {
        snprintf(p, sizeof p, "%s/init_sram.bin", cap); load(p, NEO.sram, sizeof NEO.sram, 0, 0); }
    /* ... unless its run.sh powered MAME on with one (KOF_SAVERAM=$PWD/saveram0, MAME's nvram file: words byte-swapped
     * against NEO.sram; chain_easy_s2's soft DIPs): that one */
    else { snprintf(p, sizeof p, "%s/saveram0", cap); load(p, NEO.sram, sizeof NEO.sram, 1, 0); }
    if (getenv("NATHOST_FIRST_CYC") && *getenv("NATHOST_FIRST_CYC")) first_cyc = strtoull(getenv("NATHOST_FIRST_CYC"), NULL, 10);
    if (getenv("NATHOST_FIRST_RESETS") && *getenv("NATHOST_FIRST_RESETS")) first_resets = atoi(getenv("NATHOST_FIRST_RESETS"));
    if (!nat_dump_open(argv[4])) { perror(argv[4]); return 1; }
    nat_irq_hook = on_irq;
    /* NATHOST_DSW=HEX: MAME's DSW port byte (the board's DIP switches, active low; default ff, all off; bf: Free Play,
     * as lane C's covhost COV_DSW) */
    if (getenv("NATHOST_DSW") && *getenv("NATHOST_DSW")) { inp.dsw = (uint8_t)~strtoul(getenv("NATHOST_DSW"), NULL, 16); nhw_set_inputs(&inp); }
    if (getenv("NATHOST_INPUTS") && *getenv("NATHOST_INPUTS")) { read_inputs(getenv("NATHOST_INPUTS")); nat_read_hook = read_hook;
        if (getenv("NATHOST_P1PORTS") && *getenv("NATHOST_P1PORTS")) { p1_ports = fopen(getenv("NATHOST_P1PORTS"), "w"); framedump_io_hook = p1_io;
            if (getenv("NATHOST_P1SND") && *getenv("NATHOST_P1SND")) p1_sndf = fopen(getenv("NATHOST_P1SND"), "w"); }
        nat_read_until = ninev ? inev[0].at : ~0ull; nat_read_until_ok = !(getenv("NAT_NO_TP_SKIP") && *getenv("NAT_NO_TP_SKIP")); }
#ifdef NATHOST_Z80
    z80_setup();
#endif
#ifdef NAT_BANDS
    void nat_bands_setup(void); nat_bands_setup();   /* tools/recomp/nat_bands.c: the beam guard's bands */
#endif
#ifdef NAT_PICS
    void nat_pics_setup(const char *); if (getenv("NATHOST_PICS") && *getenv("NATHOST_PICS")) nat_pics_setup(getenv("NATHOST_PICS"));   /* tools/recomp/nat_pics.c */
#endif
    if (getenv("NATHOST_REGS") && *getenv("NATHOST_REGS") && !(regs_f = fopen(getenv("NATHOST_REGS"), "r"))) { perror(getenv("NATHOST_REGS")); return 1; }
    int r = setjmp(done);
    if (!r) kof98_native_reset();
    nat_dump_close();
#ifdef NAT_BANDS
    { void nat_bands_report(const char *cap); nat_bands_report(cap); }
#endif
#ifdef NAT_PICS
    int nat_pics_bad = 0; if (getenv("NATHOST_PICS") && *getenv("NATHOST_PICS")) { int nat_pics_report(const char *); nat_pics_bad = nat_pics_report(cap); }
#endif
#ifdef NAT_HOTPROF
    hot_write(); cyc_write();
#endif
#ifdef NAT_TRACE
    trace_write();
#endif
#ifdef NAT_BUSSTAT
    busstat_write();
#endif
    extern uint32_t nat_spin_passes;
    printf("%s: native on nhw, %s at interrupt %d of %d; %llu exact runs, %llu instructions in them (and %u wait-loop passes in one step), %llu calls into untranslated code\n",
           cap, r == 1 ? "ran" : "STOPPED", r == 1 ? last : cur, last, (unsigned long long)nat_exact_runs, (unsigned long long)nat_exact_insns,
           nat_spin_passes, (unsigned long long)nat_calls_interp);
    { extern uint64_t nat_tp_passes; if (nat_tp_passes) printf("%s: %llu passes of 0xc11d94's TP wait in one step\n", cap, (unsigned long long)nat_tp_passes); }
#ifdef NAT_OVL_HOST
    extern uint32_t nat_ovl_loads, nat_ovl_gloads[]; extern uint8_t nat_ovl_win[];
    printf("%s: %u overlay group loads, at most %u in one interrupt, %u interrupts with loads\n", cap, nat_ovl_loads, ovl_max, ovl_irqs);
    if (getenv("NATHOST_OVLSTAT") && *getenv("NATHOST_OVLSTAT")) {   /* per group: its window and loads */
        FILE *f = fopen(getenv("NATHOST_OVLSTAT"), "w");
        extern const int nat_ovl_ngroups;
        for (int g = 0; g < nat_ovl_ngroups; g++) fprintf(f, "%d %d %u\n", g, nat_ovl_win[g], nat_ovl_gloads[g]);
        /* then "p G H N": group G's loads that put out group H, N of them (native_rt.h nat_ovl_pair) */
        extern uint32_t *const nat_ovl_pairs; const uint32_t *P = nat_ovl_pairs;
        for (int g = 0; g < nat_ovl_ngroups; g++)
            for (int h = 0; h < nat_ovl_ngroups; h++) if (P[g * nat_ovl_ngroups + h]) fprintf(f, "p %d %d %u\n", g, h, P[g * nat_ovl_ngroups + h]);
        fclose(f);
    }
#endif
#ifdef NATHOST_Z80
    printf("%s: live Z80 to cycle %llu, %u unmodelled\n", cap, (unsigned long long)hwz80_cycle(), hwz80_unmodelled);
#endif
    if (getenv("NATHOST_SAVE") && *getenv("NATHOST_SAVE")) printf("%s: %u save requests\n", cap, save_requests);
    extern uint32_t nat_acc_checked, nat_acc_bad;
    printf("%s: %u I/O accesses with the generated microcode offsets, %u different from nhw_access_at's\n", cap, nat_acc_checked, nat_acc_bad);
    if (regs_f) printf("%s: registers at %llu interrupts against MAME's IN lines, regs_bad %llu\n", cap, (unsigned long long)regs_checked,
                       (unsigned long long)regs_bad);
    if (regs_f && regs_first >= 0) printf("%s: interrupt %d: %s\n", cap, regs_first, regs_msg);
#ifdef NAT_PICS
    if (nat_pics_bad) return 1;
#endif
    return r == 1 && !nat_acc_bad && !regs_bad ? 0 : 1;
}
