/* The sound side alone (tools/recomp/hwz80.c: MAME 0.264's Z80 core and scheduler, the YM2610 of src/audio/ym2610.c)
 * given the 68000's latch writes, printing what the driver writes to the YM2610: for tools/turf_sound_catalog.py.
 *   z80ymlog SM1 M1 VROM END < EVENTS     EVENTS as tools/recomp/z80replay.c (lane-t1): "cycle W byte", "cycle S 0|1"
 * stdout: "Y cycle part reg value" for each data write (part 0: ports 4/5, part 1: ports 6/7), "R cycle byte" for each
 * reply (out ($0C)); cycles are the 68000's (12 MHz) from power-on. With a fifth argument, at each timer A tick (the
 * driver's write of 0x27) "T cycle F800 F801" (main loop passes, ticks pending) and, for each of the 22 sequencer slots (14 of music at FBFC, 8 of effects at FDF2,
 * 0x23 bytes each) whose read pointer moved back since the last tick, "J slot bank:from bank:to acc" (a jump back: a loop) and the music tempo accumulator FDE7:FDE6. */
#include <stdio.h>
#include <stdlib.h>
#include "neo/neo_sched.h"
#include "hwz80.h"
static uint8_t *rd(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
    fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); rewind(f);
    uint8_t *b = malloc(*n); if (fread(b, 1, *n, f) != *n) exit(2); fclose(f); return b;
}
static uint8_t *vr; static size_t nv; static uint8_t reg[2]; static int slots; static uint32_t sp[22];
static void tick(uint64_t z) {
    const uint8_t *r = hwz80_ram(); printf("T %llu %02X %02X\n", (unsigned long long)(3 * z), r[0], r[1]);
    for (int i = 0; i < 22; i++) {
        const uint8_t *s = r + (i < 14 ? 0xfbfc + i * 0x23 : 0xfdf2 + (i - 14) * 0x23) - 0xf800;
        uint32_t p = (uint32_t)s[4] << 16 | s[0x15] << 8 | s[0x14];
        if (p < sp[i] && (s[9] & 8) == 0) printf("J %d %06X %06X %02X%02X\n", i, sp[i], p, r[0xfde7 - 0xf800], r[0xfde6 - 0xf800]);
        sp[i] = p;
    }
}
static uint8_t vrd(uint32_t a) { return a < nv ? vr[a] : 0; }
static void io(int w, uint16_t port, uint8_t v, uint64_t z) {
    if (!w) return;
    unsigned p = port & 0xff;
    if (p == 0x0c) printf("R %llu %02X\n", (unsigned long long)(3 * z), v);
    else if (p >= 4 && p <= 7) {
        int part = (p - 4) >> 1;
        if (!(p & 1)) reg[part] = v;
        else {
            printf("Y %llu %d %02X %02X\n", (unsigned long long)(3 * z), part, reg[part], v);
            if (slots && part == 0 && reg[0] == 0x27) tick(z);
        }
    }
}
int main(int c, char **v) {
    size_t n; if (c < 5) return 2; slots = c > 5;
    uint8_t *sm1 = rd(v[1], &n), *m1 = rd(v[2], &n); hwz80_m1_mask = (uint32_t)n - 1; vr = rd(v[3], &nv);
    uint64_t end = strtoull(v[4], 0, 0), at, t = 0; char k; unsigned b;
    sched_init(); hwz80_init(sm1, m1, vrd); hwz80_io = io;
    while (scanf("%llu %c %x", (unsigned long long *)&at, &k, &b) == 3) {
        for (; t + 100000 < at; t += 100000) sched_advance(t);
        if (k == 'S') sched_68k_event(at, hwz80_audio_rom, b);
        else { sched_sync(at, hwz80_latch, b); sched_perfect_quantum(at); }
        t = at;
    }
    for (; t < end; t += 100000) sched_advance(t);
    if (hwz80_unmodelled) printf("UNMODELLED %u\n", hwz80_unmodelled);
    return 0;
}
