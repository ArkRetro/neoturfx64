/* The sound side alone (tools/recomp/hwz80.c: MAME's Z80 core and scheduler, lane C's YM2610) from power-on, given the
 * 68000's side as events: for the replies (out ($0C), the 68000's 0x320000) that a game's own driver gives.
 *   z80replay SM1 M1 VROM END < EVENTS     EVENTS: "cycle W byte" (0x320000), "cycle S 0|1" (the audio ROM: 0x3A000B,
 *                                          0x3A001B), in order, 68000 cycles from power-on; END: the last cycle
 * On stdout each reply the 68000 can see: "REPLY cycle byte" (the 68000's cycle when it changes), "NMI cycle" for each
 * taken. Checked against the captures (tools/turf_replies.py check): the replies MAME's 68000 read. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "neo/neo_sched.h"
#include "hwz80.h"
static uint8_t *rd(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
    fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); rewind(f);
    uint8_t *b = malloc(*n); if (fread(b, 1, *n, f) != *n) exit(2); fclose(f); return b;
}
static uint8_t *vr; static size_t nv;
static uint8_t vrd(uint32_t a) { return a < nv ? vr[a] : 0; }
static void io(int w, uint16_t port, uint8_t v, uint64_t z) { if (w && (port & 0xff) == 0x0c) printf("REPLY %llu %02X\n", (unsigned long long)(3 * z), v); }
static void in(char k, uint64_t z) { if (k == 'N') printf("NMI %llu\n", (unsigned long long)(3 * z)); }
int main(int c, char **v) {
    size_t n; if (c < 5) return 2;
    uint8_t *sm1 = rd(v[1], &n), *m1 = rd(v[2], &n); hwz80_m1_mask = (uint32_t)n - 1; vr = rd(v[3], &nv);
    uint64_t end = strtoull(v[4], 0, 0), at, t = 0; char k; unsigned b;
    sched_init(); hwz80_init(sm1, m1, vrd); hwz80_io = io; hwz80_int = in;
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
