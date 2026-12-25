/* Host test bench for the recompiled kof98 68000 code (docs/CPU.md).
 * Hand-written, ROM-independent: the ROM, BIOS and MAME captures are read
 * from files given on the command line.
 *
 *   bench IMAGE BIOS TESTFILE
 *
 * TESTFILE (written by tools/recomp_bench.py from a MAME 0.264 capture):
 *   start  d0..d7 a0..a7 other_sp sr pc     initial registers (hex)
 *   ram    FILE  sram FILE                  initial work RAM / backup RAM
 *   bank   N                                cartridge bank register
 *   vec FILE / evec FILE                     CPU view of 0x000000-0x00007f
 *                                           (BIOS or cartridge vectors) before/after
 *   stop   PC SP N [irq]                    end at the N-th arrival at PC with
 *                                           A7 = SP; "irq" = then take the
 *                                           level-1 autovector like MAME did
 *   io     R|W ADDR DATA                    I/O accesses expected, in order
 *   expect d0..d7 a0..a7 other_sp sr pc
 *   eram   FILE  esram FILE                 expected RAM after the run
 * Reads of I/O and palette RAM return the logged values; writes must match
 * the log. Exit status 0 = registers, RAM and I/O identical to MAME. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "m68k_rt.h"

m68k_t R;
uint32_t recomp_stop_pc = 0xffffffffu, recomp_stop_sp;
static long stop_left = 1;      /* stop at this arrival at (stop_pc, stop_sp) */
static int stopped;
int recomp_stop_hit(void) { if (--stop_left == 0) { stopped = 1; return 1; } return 0; }
uint32_t recomp_step(uint32_t pc);

static uint8_t rom[0x600000], bios[0x20000], ram[0x10000], sram[0x10000];
static uint8_t eram[0x10000], esram[0x10000];
static unsigned bank = 2;
static uint8_t vec[0x80], evec[0x80];
/* kof98 protection, as MAME 0.264 shows it: after the write 0x0090 to
 * 0x20aaaa the CPU reads 0x00c2,0x00fd at 0x000100; after 0x00f0 the ROM */
static int prot;
static const uint8_t prot_hdr[4] = {0x00, 0xc2, 0x00, 0xfd};   /* CPU view of 0x000000-0x00007f */

#define MAXIO 200000
static struct { char rw; uint32_t a, d; } io[MAXIO];
static int nio, pio, fails;

static void fail(const char *what, uint32_t a, uint32_t got, uint32_t want) {
    if (fails++ < 20) fprintf(stderr, "MISMATCH %s addr=%06X got=%X want=%X (log entry %d)\n", what, a, got, want, pio);
    if (fails > 1000) { fprintf(stderr, "too many mismatches, giving up\n"); exit(1); }
}

static int is_io(uint32_t a) { return (a >= 0x300000 && a < 0x400000) || (a >= 0x400000 && a < 0x402000); }

static uint32_t io_read(uint32_t a, int bytes) {
    if (pio >= nio || io[pio].rw != 'R' || io[pio].a != a) {
        fail("io-read", a, pio < nio ? io[pio].a : 0, pio < nio ? (uint32_t)io[pio].rw : 0);
        return 0;
    }
    uint32_t d = io[pio++].d;
    return bytes == 1 ? (d & 0xff) : (d & 0xffff);
}
static void io_write(uint32_t a, uint32_t d, int bytes) {
    uint32_t m = bytes == 1 ? 0xff : 0xffff;
    if (pio >= nio || io[pio].rw != 'W' || io[pio].a != a || (io[pio].d & m) != (d & m)) {
        fail("io-write", a, d, pio < nio ? io[pio].d : 0xdead);
        if (pio < nio && io[pio].a == a) pio++;
        return;
    }
    pio++;
    if (a >= 0x2ffff0 && a < 0x300000) bank = d;
    if (a == 0x20aaaa && (d & m) == 0x90) prot = 1;
    if (a == 0x20aaaa && (d & m) == 0xf0) prot = 0;
    if (a == 0x3a0003) memcpy(vec, bios, sizeof vec);   /* REG_SWPBIOS */
    if (a == 0x3a0013) memcpy(vec, rom, sizeof vec);    /* REG_SWPROM */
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

uint8_t mr8(uint32_t a) {
    a &= 0xffffff;
    if (is_io(a)) return (uint8_t)io_read(a, 1);
    uint8_t *p = mem(a, 0);
    if (!p) { fail("read-unmapped", a, 0, 0); return 0; }
    return *p;
}
uint16_t mr16(uint32_t a) {
    a &= 0xffffff;
    if (is_io(a)) return (uint16_t)io_read(a, 2);
    uint8_t *p = mem(a, 0);
    if (!p) { fail("read-unmapped", a, 0, 0); return 0; }
    return (uint16_t)(p[0] << 8 | p[1]);
}
void mw8(uint32_t a, uint8_t v) {
    a &= 0xffffff;
    if (is_io(a) || (a >= 0x200000 && a < 0x300000)) { io_write(a, v, 1); return; }
    uint8_t *p = mem(a, 1);
    if (!p) { fail("write-unmapped", a, v, 0); return; }
    *p = v;
}
void mw16(uint32_t a, uint16_t v) {
    a &= 0xffffff;
    if (is_io(a) || (a >= 0x200000 && a < 0x300000)) { io_write(a, v, 2); return; }
    uint8_t *p = mem(a, 1);
    if (!p) { fail("write-unmapped", a, v, 0); return; }
    p[0] = v >> 8; p[1] = (uint8_t)v;
}

/* exception processing (68000 group 1/2): SR copy, S on, T off, stack PC
 * then SR, fetch the vector */
static uint32_t take_exception(uint32_t vec, uint32_t ret, int level) {
    uint32_t old = get_sr();
    uint32_t nsr = (old & 0x0700) | 0x2000;
    if (level >= 0) nsr = (uint32_t)level << 8 | 0x2000;
    set_sr((old & 0x1f) | nsr);
    push32(ret); push16(old);
    return mr32(vec * 4) & 0xffffff;
}
uint32_t m68k_exception(uint32_t vector, uint32_t return_pc) {
    if (vector == 4 || vector == 10 || vector == 11) { R.pc = return_pc; return PC_FAULT; }
    return take_exception(vector, return_pc, -1);
}
void m68k_reset_instruction(void) { fprintf(stderr, "RESET instruction\n"); }

static void load(const char *path, uint8_t *dst, size_t n, int swap) {
    FILE *f = fopen(path, "rb");
    if (!f || fread(dst, 1, n, f) != n) { fprintf(stderr, "cannot read %s\n", path); exit(2); }
    fclose(f);
    if (swap) for (size_t i = 0; i < n; i += 2) { uint8_t t = dst[i]; dst[i] = dst[i + 1]; dst[i + 1] = t; }
}

typedef struct { uint32_t d[8], a[8], osp, sr, pc; } regs_t;
static int rd_regs(char *s, regs_t *r) {
    return sscanf(s, "%x %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x %x",
                  &r->d[0], &r->d[1], &r->d[2], &r->d[3], &r->d[4], &r->d[5], &r->d[6], &r->d[7],
                  &r->a[0], &r->a[1], &r->a[2], &r->a[3], &r->a[4], &r->a[5], &r->a[6], &r->a[7],
                  &r->osp, &r->sr, &r->pc) == 19;
}

int main(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "usage: bench IMAGE BIOS TESTFILE\n"); return 2; }
    load(argv[1], rom, sizeof rom, 0);
    load(argv[2], bios, sizeof bios, 1);       /* sp-s2.sp1 is word-swapped */
    FILE *t = fopen(argv[3], "r");
    if (!t) return 2;
    char line[512], a1[256], a2[256];
    regs_t st = {0}, ex = {0};
    int irq = 0;
    while (fgets(line, sizeof line, t)) {
        if (!strncmp(line, "start ", 6)) rd_regs(line + 6, &st);
        else if (!strncmp(line, "expect ", 7)) rd_regs(line + 7, &ex);
        else if (sscanf(line, "ram %255s sram %255s", a1, a2) == 2) { load(a1, ram, sizeof ram, 0); load(a2, sram, sizeof sram, 0); }
        else if (sscanf(line, "eram %255s esram %255s", a1, a2) == 2) { load(a1, eram, sizeof eram, 0); load(a2, esram, sizeof esram, 0); }
        else if (sscanf(line, "vec %255s", a1) == 1) load(a1, vec, sizeof vec, 0);
        else if (sscanf(line, "evec %255s", a1) == 1) load(a1, evec, sizeof evec, 0);
        else if (!strncmp(line, "bank ", 5)) bank = (unsigned)strtoul(line + 5, NULL, 16);
        else if (!strncmp(line, "stop ", 5)) {
            sscanf(line + 5, "%x %x %ld", &recomp_stop_pc, &recomp_stop_sp, &stop_left);
            irq = strstr(line, "irq") != NULL;
        } else if (!strncmp(line, "io ", 3) && nio < MAXIO) {
            char rw; uint32_t a, d;
            if (sscanf(line + 3, "%c %x %x", &rw, &a, &d) == 3) { io[nio].rw = rw; io[nio].a = a; io[nio].d = d; nio++; }
        }
    }
    fclose(t);
    memcpy(R.d, st.d, sizeof R.d); memcpy(R.a, st.a, sizeof R.a);
    R.other_sp = st.osp; R.sys = st.sr & 0xa700; set_ccr(st.sr);
    uint32_t pc = st.pc;
    long steps = 0;
    for (;;) {
        uint32_t npc = recomp_step(pc);
        if (stopped) { pc = npc; break; }
        if (npc == PC_FAULT || npc == PC_STOP) {
            fprintf(stderr, "stopped: %s at %06X\n", npc == PC_FAULT ? "untranslated/unsupported PC" : "STOP", R.pc);
            return 1;
        }
        pc = npc;
        if (++steps > 50000000) { fprintf(stderr, "no stop point after %ld dispatches\n", steps); return 1; }
    }
    if (irq) pc = take_exception(25, pc, 1);
    R.pc = pc;
    regs_t got;
    memcpy(got.d, R.d, sizeof got.d); memcpy(got.a, R.a, sizeof got.a);
    got.osp = R.other_sp; got.sr = get_sr(); got.pc = pc;
    static const char *nm[] = {"d0","d1","d2","d3","d4","d5","d6","d7","a0","a1","a2","a3","a4","a5","a6","a7","usp","sr","pc"};
    uint32_t *g = (uint32_t *)&got, *e = (uint32_t *)&ex;
    for (int i = 0; i < 19; i++) if (g[i] != e[i]) { fails++; fprintf(stderr, "MISMATCH reg %s got=%X want=%X\n", nm[i], g[i], e[i]); }
    int rd = 0, sd = 0;
    for (int i = 0; i < 0x10000; i++) {
        if (ram[i] != eram[i]) { if (rd++ < 10) fprintf(stderr, "MISMATCH ram %06X got=%02X want=%02X\n", 0x100000 + i, ram[i], eram[i]); }
        if (sram[i] != esram[i]) { if (sd++ < 10) fprintf(stderr, "MISMATCH sram %06X got=%02X want=%02X\n", 0xd00000 + i, sram[i], esram[i]); }
    }
    if (memcmp(vec, evec, sizeof vec)) { fails++; fprintf(stderr, "MISMATCH vector table mapping\n"); }
    if (pio != nio) { fails++; fprintf(stderr, "MISMATCH io: %d of %d logged accesses consumed\n", pio, nio); }
    fails += rd + sd;
    printf("%s: dispatches=%ld io=%d/%d ram_diff=%d sram_diff=%d %s\n", argv[3], steps, pio, nio, rd, sd, fails ? "FAIL" : "IDENTICAL");
    return fails ? 1 : 0;
}
