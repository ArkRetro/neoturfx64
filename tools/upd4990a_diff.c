/* tools/upd4990a_diff.c: src/neo/upd4990a.c against an older version of itself (tools/upd4990a_diff.sh builds the
 * old one with its symbols renamed old_*), over random writes (bits and whole serial commands) and reads at random
 * cycles, many of them at a timer's expiry cycle and next to it. After every call: the bits read, the four timers
 * (upd4990a_timer), upd4990a_adjusts, the order numbers and the time (upd4990a_dbg) must be the same.
 *   upd4990a_diff SEED STEPS */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "neo/upd4990a.h"
void old_upd4990a_init(int, int, int, int, int, int, int);
void old_upd4990a_write(uint64_t, uint8_t);
uint8_t old_upd4990a_bits(uint64_t);
uint32_t old_upd4990a_timer(int, int *, uint64_t *, uint64_t *, uint64_t *, uint64_t *);
extern uint32_t old_upd4990a_adjusts;
uint64_t upd4990a_dbg(int), old_upd4990a_dbg(int);   /* appended by the script: seq of each timer, seq, now */

static uint64_t rs;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static uint64_t cyc, ops, reads, cmds;
static void fail(const char *what) {
    printf("DIFFER: %s at op %llu, cycle %llu\n", what, (unsigned long long)ops, (unsigned long long)cyc); exit(1);
}
static void same_timers(void) {
    for (int i = 0; i < UPD4990A_TIMERS; i++) {
        int e1, e2; uint64_t a1[4], a2[4];
        uint32_t n1 = upd4990a_timer(i, &e1, &a1[0], &a1[1], &a1[2], &a1[3]);
        uint32_t n2 = old_upd4990a_timer(i, &e2, &a2[0], &a2[1], &a2[2], &a2[3]);
        if (n1 != n2 || e1 != e2 || a1[0] != a2[0] || a1[1] != a2[1] || a1[2] != a2[2] || a1[3] != a2[3]) fail("timer");
    }
    if (upd4990a_adjusts != old_upd4990a_adjusts) fail("adjusts");
    for (int i = 0; i < UPD4990A_TIMERS + 3; i++) if (upd4990a_dbg(i) != old_upd4990a_dbg(i)) fail("seq or now");
}
static void wr(uint8_t d) { upd4990a_write(cyc, d); old_upd4990a_write(cyc, d); same_timers(); ops++; }
static void rd(void) { if (upd4990a_bits(cyc) != old_upd4990a_bits(cyc)) fail("bits"); same_timers(); ops++; reads++; }
/* the earliest enabled expiry as a 68000 cycle (upd4990a.c's at_floor_cyc) */
static uint64_t next_fl(void) {
    uint64_t best = ~0ull;
    for (int i = 0; i < UPD4990A_TIMERS; i++) {
        int e; uint64_t s, a, ps, pa;
        upd4990a_timer(i, &e, &s, &a, &ps, &pa);
        if (!e) continue;
        uint64_t f = s * 12000000u + (s * 4000000u + a) / (1000000000000000000ULL / 12000000u);
        if (f < best) best = f;
    }
    return best;
}
int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "upd4990a_diff SEED STEPS\n"); return 2; }
    rs = strtoull(argv[1], 0, 0) * 0x9E3779B97F4A7C15ull + 1; uint64_t steps = strtoull(argv[2], 0, 0);
    int y = 1990 + (int)(rnd() % 40), mo = 1 + (int)(rnd() % 12), d = 1 + (int)(rnd() % 28), dw = 1 + (int)(rnd() % 7);
    int h = (int)(rnd() % 24), mi = (int)(rnd() % 60), se = (int)(rnd() % 60);
    upd4990a_init(y, mo, d, dw, h, mi, se); old_upd4990a_init(y, mo, d, dw, h, mi, se); same_timers();
    cyc = rnd() % 1000;
    while (ops < steps) {
        uint64_t r = rnd() % 1000;
        /* the gap to the next call: mostly short, some up to a frame or a second, a few up to 30 s */
        uint64_t g = rnd();
        if (r < 600) cyc += g % 3000;
        else if (r < 850) cyc += g % 200000;
        else if (r < 950) cyc += g % 12000000;
        else if (r < 951) cyc += g % 360000000;
        else { uint64_t f = next_fl(); if (f != ~0ull && f > 0) { uint64_t t = f - 1 + g % 3; if (t > cyc) cyc = t; } }
        uint64_t a = rnd() % 100;
        if (a < 70) rd();
        else if (a < 90) wr((uint8_t)(rnd() & 7));
        else {
            /* a whole serial command (4 bits, LSB first, on CLK's rising edges, then STB): mostly a TP mode */
            static const uint8_t cmd[] = { 0, 1, 2, 3, 4, 5, 6, 7, 7, 7, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15 };
            uint8_t c = cmd[rnd() % sizeof cmd];
            for (int b = 0; b < 4; b++) { uint8_t di = (c >> b) & 1; wr(di); cyc += 1 + rnd() % 40; wr(di | 2); cyc += 1 + rnd() % 40; }
            wr(0); cyc += 1 + rnd() % 40; wr(4); cyc += 1 + rnd() % 40; wr(0);
            cmds++;
        }
    }
    printf("EQUAL: seed %s, %llu calls (%llu reads, %llu commands), last cycle %llu\n", argv[1], (unsigned long long)ops,
           (unsigned long long)reads, (unsigned long long)cmds, (unsigned long long)cyc);
    return 0;
}
