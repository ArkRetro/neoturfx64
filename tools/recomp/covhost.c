/* covhost: the coverage finder of phase N5 (docs/COVERAGE.md). Owner: lane C.
 * The native kof98 code on nhw from power-on on the host, as tools/recomp/nathost.c (lane A), driven by the controls
 * of a tools/cov_run.sh run (its inputs.txt, the KOF_INPUTS format), with a hook on the fallback interpreter's
 * opcode fetch: every instruction the interpreter runs (code with no native function, and the exact runs next to
 * an interrupt) is logged the first time it runs, with the frame it ran in. tools/cov_windows.py turns the PCs that
 * no trace has into the frame windows tools/cov_trace.sh traces in MAME (the reference: this only says where to look).
 *   covhost IMAGE BIOS INIT_DIR LAST_FRAME OUT
 * INIT_DIR: a power-on capture's init_ram.bin / init_sram.bin (fresh nvram, as cov_run.sh); OUT: lines
 * "FRAME PC PC ..." (hex PCs, first run in that frame; FRAME counted as the inputs' frames: cycle / NEO_FRAME_CYCLES + 1).
 * COV_INPUTS=FILE: the controls; COV_CALENDAR="YEAR MONTH DAY DOW HOUR MIN SEC": the power-on date (fixtime);
 * COV_DSW=HEX: MAME's DSW port byte (the board DIP switches, active low; default ff: all off; bf: Free Play). */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "neo/neo_hw.h"
#include "native/nhw.h"
#include "m68k_rt.h"
int nat_dump_open(const char *path); void nat_dump_frame(int n); void nat_dump_close(void);

m68k_t R;
uint32_t m68k_exception(uint32_t vector, uint32_t return_pc) { (void)vector; R.pc = return_pc; return PC_FAULT; }
void m68k_reset_instruction(void) { fprintf(stderr, "RESET instruction\n"); exit(1); }
void kof98_native_reset(void);
extern void (*nat_irq_hook)(int n);
extern void (*nat_read_hook)(void);
extern uint64_t nat_exact_runs, nat_exact_insns, nat_calls_interp;
uint16_t nat_nhw_code_word(uint32_t a);   /* nat_nhw.c's neo_code_word, renamed by tools/cov_host.sh */

static uint8_t rom[0x600000], bios[0x20000];
static jmp_buf done; static uint64_t end_cyc; static long nunmod;
static FILE *out;
/* seen: one bit per word of 0x000000-0x0fffff (P1), 0x100000-0x10ffff (RAM), 0xc00000-0xc1ffff (BIOS) */
static uint8_t seen[(0x200000 + 0x20000) >> 4];
static uint32_t fresh[1 << 16]; static int nfresh; static long cur_frame = -1, nseen;
static void flush_frame(void) {
    if (!nfresh) return;
    fprintf(out, "%ld", cur_frame);
    for (int i = 0; i < nfresh; i++) fprintf(out, " %06X", fresh[i]);
    fputc('\n', out); nfresh = 0;
}
/* the entries of the fallback calls (nat_call_pc of a PC with no native function: nat_calls_interp counted up just
 * before the interpreter's first fetch), each the first time: "C FRAME PC ..." lines */
static uint8_t cseen[sizeof seen]; static uint64_t last_calls; static long ncseen;
static void call_entry(uint32_t a, long k) {
    if (k < 0 || (cseen[k >> 3] & 1 << (k & 7))) return;
    cseen[k >> 3] |= (uint8_t)(1 << (k & 7)); ncseen++;
    fprintf(out, "C %ld %06X\n", (long)(m68k_cycles() / NEO_FRAME_CYCLES) + 1, a);
}
uint16_t neo_code_word(uint32_t a) {
    if (a == (R.ipc & 0xffffffu)) {          /* ix_decode's opcode fetch (nat_exact sets R.ipc = pc first) */
        long k = a < 0x200000 ? (long)(a >> 1) : (a >= 0xc00000 && a < 0xc20000) ? (long)((a - 0xc00000 + 0x200000) >> 1) : -1;
        if (nat_calls_interp != last_calls) { last_calls = nat_calls_interp; call_entry(a, k); }
        if (k >= 0 && !(seen[k >> 3] & 1 << (k & 7))) {
            seen[k >> 3] |= (uint8_t)(1 << (k & 7)); nseen++;
            long f = (long)(m68k_cycles() / NEO_FRAME_CYCLES) + 1;
            if (f != cur_frame) { flush_frame(); cur_frame = f; }
            if (nfresh < (1 << 16)) fresh[nfresh++] = a;
        }
    }
    return nat_nhw_code_word(a);
}

typedef struct { uint64_t at; uint8_t *p; uint8_t bit, val; } inev_t;
static inev_t *inev; static long ninev, pinev, cap; static nhw_inputs_t inp;
static void read_inputs(const char *path) {
    FILE *f = fopen(path, "r"); if (!f) { perror(path); exit(2); }
    char line[256];
    while (fgets(line, sizeof line, f)) {
        if (!line[0] || line[0] == '\n') continue;
        int fr = atoi(line), val = line[strlen(line) - 2] == '1';
        static const char *joy[8] = {"Up","Down","Left","Right","A","B","C","D"};
        inev_t e = {(uint64_t)(fr - 1) * NEO_FRAME_CYCLES, 0, 0, (uint8_t)val};
        if (strstr(line, "Coin 1 ")) { e.p = &inp.coin; e.bit = 0; }
        else if (strstr(line, "Coin 2 ")) { e.p = &inp.coin; e.bit = 1; }
        else if (strstr(line, "1 Player Start")) { e.p = &inp.start; e.bit = 0; }
        else if (strstr(line, "2 Players Start")) { e.p = &inp.start; e.bit = 1; }
        else if (strstr(line, ":TEST Service Mode ")) { e.p = &inp.test; e.bit = 0; }
        else if (strstr(line, "Service 1 ")) { e.p = &inp.service; e.bit = 0; }
        else for (int pl = 0; pl < 2; pl++) for (int b = 0; b < 8; b++) {
            char k[32]; snprintf(k, sizeof k, ":JOY%d P%d %s ", pl + 1, pl + 1, joy[b]);
            if (strstr(line, k)) { e.p = &inp.joy[pl]; e.bit = (uint8_t)b; }
        }
        if (!e.p) { fprintf(stderr, "input not handled: %s", line); exit(2); }
        if (ninev == cap) { cap = cap ? cap * 2 : 4096; inev = realloc(inev, (size_t)cap * sizeof *inev); }
        inev[ninev++] = e;
    }
    fclose(f);
}
static void read_hook(void) {
    int ch = 0;
    while (pinev < ninev && inev[pinev].at <= nhw_cyc) {
        inev_t *e = &inev[pinev++];
        *e->p = (uint8_t)((*e->p & ~(1u << e->bit)) | (unsigned)e->val << e->bit); ch = 1;
    }
    if (ch) nhw_set_inputs(&inp);
}
static void load(const char *path, uint8_t *dst, size_t n, int swap, int must) {
    FILE *f = fopen(path, "rb");
    if (!f || fread(dst, 1, n, f) != n) { if (must) { fprintf(stderr, "cannot read %s\n", path); exit(2); } if (f) fclose(f); return; }
    fclose(f);
    if (swap) for (size_t i = 0; i < n; i += 2) { uint8_t t = dst[i]; dst[i] = dst[i + 1]; dst[i + 1] = t; }
}
static uint32_t ramsum(void) {   /* tools/mame/cov_sum.lua's sum of 0x100100-0x10dfff */
    uint64_t s = 0;
    for (int a = 0x100; a < 0xe000; a += 2) s = (s * 31 + (NEO.ram[a] << 8 | NEO.ram[a + 1])) % 4294967291u;
    return (uint32_t)s;
}
static const char *sums;   /* COV_SUMS: frames (comma list) to print the sum at, at their interrupts */
static uint16_t w16(uint32_t a) { return (uint16_t)(NEO.ram[a & 0xffff] << 8 | NEO.ram[(a + 1) & 0xffff]); }
static long sigf = -1, sigl = -1;   /* COV_IRQSIG=FIRST,LAST: tools/mame/cov_sum.lua KOF_SUM_IRQ's line at every IRQ1 */
static void on_irq(int n) {
    (void)n;
    long fr = (long)(m68k_cycles() / NEO_FRAME_CYCLES) + 1;
    if (fr >= sigf && fr <= sigl)
        printf("IRQ %llu %04x %04x %04x %04x %04x %04x %02x %04x %04x %04x %04x %04x %04x\n", (unsigned long long)m68k_cycles(),
               w16(0x108118), w16(0x108318), w16(0x108172), w16(0x108372), w16(0x108238), w16(0x108438), NEO.ram[0xa83a],
               w16(0x100d18), w16(0x100f18), w16(0x100d2a), w16(0x100f2a), w16(0x10da46), w16(0x10da5e));
    if (sums) {
        long f = (long)(m68k_cycles() / NEO_FRAME_CYCLES) + 1;
        for (const char *q = sums; *q; ) {
            long w = strtol(q, (char **)&q, 10); if (*q == ',') q++;
            if (w == f) { 
                printf("KOF SUM %ld %08x\n", f, ramsum());
                if (getenv("COV_DUMP")) {   /* also the RAM itself, DIR/host_FRAME.bin */
                    char p[512]; snprintf(p, sizeof p, "%s/host_%ld.bin", getenv("COV_DUMP"), f);
                    FILE *df = fopen(p, "wb"); if (df) { fwrite(NEO.ram, 1, 0x10000, df); fclose(df); }
                }
                break;
            }
        }
    }
    /* what nhw does not model (an interrupt inside an instruction with a timing path no capture has, ...): logged and
     * gone on with, the run may then drift from MAME's (COV_SUMS against tools/mame/cov_sum.lua says whether it did) */
    if (nhw_unmodelled()) {
        fprintf(out, "UNMODELLED %ld %08X\n", (long)(m68k_cycles() / NEO_FRAME_CYCLES) + 1, nhw_unmodelled()); nunmod++;
        NEO.unmodelled = 0;
    }
    if (m68k_cycles() >= end_cyc) longjmp(done, 1);
}
int main(int argc, char **argv) {
    if (argc < 6) { fprintf(stderr, "usage: covhost IMAGE BIOS INIT_DIR LAST_FRAME OUT\n"); return 2; }
    load(argv[1], rom, sizeof rom, 0, 1);
    load(argv[2], bios, sizeof bios, 1, 1);
    char p[512];
    end_cyc = (uint64_t)atol(argv[4]) * NEO_FRAME_CYCLES;
    uint8_t cal[8]; int y, mo, d, dw, h, mi, se, have = 0;
    if (getenv("COV_CALENDAR") && *getenv("COV_CALENDAR"))
        have = sscanf(getenv("COV_CALENDAR"), "%d %d %d %d %d %d %d", &y, &mo, &d, &dw, &h, &mi, &se) == 7;
    if (have) { cal[0] = (uint8_t)(y >> 8); cal[1] = (uint8_t)y; cal[2] = (uint8_t)mo; cal[3] = (uint8_t)d; cal[4] = (uint8_t)dw; cal[5] = (uint8_t)h; cal[6] = (uint8_t)mi; cal[7] = (uint8_t)se; }
    nhw_init(rom, 0x500000, bios, have ? cal : NULL);
    snprintf(p, sizeof p, "%s/init_ram.bin", argv[3]); load(p, NEO.ram, sizeof NEO.ram, 0, 0);
    snprintf(p, sizeof p, "%s/init_sram.bin", argv[3]); load(p, NEO.sram, sizeof NEO.sram, 0, 0);
    if (!(out = fopen(argv[5], "w"))) { perror(argv[5]); return 1; }
    nat_irq_hook = on_irq; sums = getenv("COV_SUMS");
    if (getenv("COV_IRQSIG")) sscanf(getenv("COV_IRQSIG"), "%ld,%ld", &sigf, &sigl);
    if (getenv("COV_DSW") && *getenv("COV_DSW")) inp.dsw = (uint8_t)~strtoul(getenv("COV_DSW"), NULL, 16);
    nhw_set_inputs(&inp);
    if (getenv("COV_INPUTS") && *getenv("COV_INPUTS")) { read_inputs(getenv("COV_INPUTS")); nat_read_hook = read_hook; }
    int r = setjmp(done);
    if (!r) kof98_native_reset();
    flush_frame();
    uint32_t sum = ramsum();   /* at the interrupt that ended the run (COV_SUMS, cov_sum.lua) */
    fprintf(out, "END %llu ramsum=%08x\n", (unsigned long long)(m68k_cycles() / NEO_FRAME_CYCLES + 1), sum);
    fclose(out);
    printf("covhost: %s at frame %llu; %ld unmodelled; %ld interpreted PCs, %ld fallback entries; %llu calls into untranslated code, %llu exact instructions\n",
           r == 1 ? "ran" : "STOPPED", (unsigned long long)(m68k_cycles() / NEO_FRAME_CYCLES + 1), nunmod, nseen, ncseen,
           (unsigned long long)nat_calls_interp, (unsigned long long)nat_exact_insns);
    return r == 1 ? 0 : 1;
}
