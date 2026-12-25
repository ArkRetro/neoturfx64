/* Host check of ym2610_generate_ev_block against ym2610_generate_ev sample
 * by sample (itself checked against ymfm, fm_split_host.c): same writes,
 * blocks of pseudo-random length cut at the writes, and the callback ending
 * some blocks early. Each sample's ADPCM/SSG triple, its FM event (valid
 * fields) and the chip state at the end must be identical. Also times both on the host.
 * The block chip reads ADPCM-A through ym2610_set_read_line (NO_READ_LINE=1:
 * byte by byte).
 *   ev_block_host VROM SCHEDULE TOTAL_SAMPLES */
#include "../../src/audio/ym2610.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static uint8_t *vrom; static long vrom_size;
static uint8_t rd(uint32_t a) { return a < (uint32_t)vrom_size ? vrom[a] : 0; }
/* the line reader of the block chip (ym2610_set_read_line), from rd() */
static const uint8_t *rd_line(uint32_t l) {
    static uint8_t buf[256];
    for (int i = 0; i < 256; i++) buf[i] = rd((l << 8) + i);
    return buf;
}
static uint8_t *load(const char *p, long *n) {
    FILE *f = fopen(p, "rb"); if (!f) exit(2);
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(*n); if (fread(b, 1, *n, f) != (size_t)*n) exit(3); fclose(f); return b;
}
static uint32_t rnd = 12345, stop_at, *evh; static long ediff;
static uint32_t next(void) { rnd = rnd * 1103515245u + 12345u; return rnd >> 16; }
/* hash of the valid fields of an event (0: none) */
static uint32_t h32(uint32_t h, uint32_t v) { return (h ^ v) * 16777619u; }
static uint32_t ev_hash(const ym_fmev_t *e) {
    uint32_t h = h32(2166136261u, e->prepare | e->steps << 1 | e->lfo_am_set << 2);
    if (e->lfo_am_set) h = h32(h, e->lfo_am);
    if (e->prepare) {
        for (int k = 0; k < 4; k++) h = h32(h, e->ctl[k]);
        for (int k = 0; k < 16; k++) {
            const ym_fmev_op_t *o = &e->op[k];
            h = h32(h, o->step); h = h32(h, o->total_level); h = h32(h, o->eg_sustain);
            for (int r = 0; r < 4; r++) h = h32(h, o->eg_rate[r]);
            h = h32(h, o->am_en); h = h32(h, o->ssg); h = h32(h, o->key);
        }
    } else if (e->steps) for (int k = 0; k < 16; k++) h = h32(h, e->step[k]);
    return h | 1;
}
static int cb(void *ctx, uint32_t i, const ym_fmev_t *ev) {
    uint32_t s = *(uint32_t *)ctx + i;
    if (evh[s] != ev_hash(ev)) { if (ediff++ < 5) fprintf(stderr, "event at sample %u differs\n", s); }
    evh[s] = 0;   /* seen */
    return i + 1 == stop_at;
}
int main(int argc, char **argv) {
    long n; vrom = load(argv[1], &vrom_size); uint8_t *sch = load(argv[2], &n);
    uint32_t total = strtoul(argv[3], 0, 0);
    static ym2610_t a, b; ym2610_init(&a, rd); ym2610_init(&b, rd);
    if (getenv("NO_READ_LINE") == NULL) ym2610_set_read_line(&b, rd_line);
    static ym_fmev_t eva, evb;
    int32_t (*oa)[3] = malloc(sizeof *oa * (size_t)total), (*ob)[3] = malloc(sizeof *ob * (size_t)total);
    evh = calloc(total, sizeof *evh);
    long w = 0, diff = 0, rdiff = 0, blocks = 0, early = 0;
    /* reference: sample by sample */
    clock_t t0 = clock();
    for (uint32_t s = 0; s < total; s++) {
        while (w + 6 <= n) {
            uint32_t at = sch[w] | sch[w + 1] << 8 | sch[w + 2] << 16 | (uint32_t)sch[w + 3] << 24;
            if (at > s) break;
            ym2610_write(&a, sch[w + 4], sch[w + 5]); w += 6;
        }
        if (ym2610_generate_ev(&a, oa[s], &eva)) evh[s] = ev_hash(&eva);
    }
    clock_t t1 = clock();
    /* blocks */
    w = 0; double tb = 0;
    for (uint32_t s = 0; s < total; ) {
        while (w + 6 <= n) {
            uint32_t at = sch[w] | sch[w + 1] << 8 | sch[w + 2] << 16 | (uint32_t)sch[w + 3] << 24;
            if (at > s) break;
            ym2610_write(&b, sch[w + 4], sch[w + 5]); w += 6;
        }
        uint32_t lim = total - s;
        if (w + 6 <= n) {
            uint32_t at = sch[w] | sch[w + 1] << 8 | sch[w + 2] << 16 | (uint32_t)sch[w + 3] << 24;
            if (at - s < lim) lim = at - s;
        }
        uint32_t len = 1 + next() % 400; if (len > lim) len = lim;
        stop_at = (next() % 8 == 0) ? 1 + next() % len : 0;
        uint32_t ctx[1] = { s };
        clock_t c0 = clock();
        uint32_t m = ym2610_generate_ev_block(&b, len, ob + s, &evb, cb, ctx);
        tb += clock() - c0;
        if (m != len) early++;
        if (stop_at && m != stop_at && m != len) { fprintf(stderr, "block stopped at %u, asked %u\n", m, stop_at); return 1; }
        blocks++;
        s += m;
    }
    for (uint32_t s = 0; s < total; s++) if (evh[s]) { if (ediff++ < 5) fprintf(stderr, "event at sample %u missing\n", s); }
    for (uint32_t s = 0; s < total; s++)
        if (memcmp(oa[s], ob[s], sizeof oa[s])) { if (diff++ < 5) fprintf(stderr, "sample %u: %d %d %d vs %d %d %d\n", s, ob[s][0], ob[s][1], ob[s][2], oa[s][0], oa[s][1], oa[s][2]); }
    for (int p = 0; p < 4; p++) if (ym2610_read(&a, p) != ym2610_read(&b, p)) rdiff++;
    if (memcmp(&a.a, &b.a, sizeof a.a) || a.eos != b.eos || a.b_status != b.b_status || a.b_acc != b.b_acc ||
        memcmp(a.tone_count, b.tone_count, sizeof a.tone_count) || a.env_state != b.env_state || a.noise_state != b.noise_state ||
        a.ssg_pending != b.ssg_pending || a.env_counter != b.env_counter || a.lfo_counter != b.lfo_counter) rdiff++;
    printf("%u samples, %ld blocks (%ld ended early): %ld differ, events %ld differ, end state %s; host time per sample %.0f ns, blocks %.0f ns\n",
           total, blocks, early, diff, ediff, rdiff ? "DIFFERS" : "identical",
           1e9 * (t1 - t0) / CLOCKS_PER_SEC / total, 1e9 * tb / CLOCKS_PER_SEC / total);
    return diff != 0 || rdiff != 0 || ediff != 0;
}
