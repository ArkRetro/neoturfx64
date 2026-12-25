/* Host check of the RSP FM split (src/audio/rsp/rsp_fm.S): a C model of
 * the overlay, instruction for instruction, fed by ym2610_generate_split(),
 * must give the same int32 triples as ym2610_generate() on the same writes.
 * Writes the split output like ym2610_host (for the ares comparison too).
 *   fm_split_host VROM SCHEDULE TOTAL_SAMPLES > out.bin */
#include "../../src/audio/ym2610.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t *vrom; static long vrom_size;
static uint8_t rd(uint32_t a) { return a < (uint32_t)vrom_size ? vrom[a] : 0; }
static uint8_t *load(const char *p, long *n) {
    FILE *f = fopen(p, "rb"); if (!f) exit(2);
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(*n); if (fread(b, 1, *n, f) != (size_t)*n) exit(3); fclose(f); return b;
}
/* the overlay, in C */
static const uint16_t *T; static int16_t fb0[4], fb1[4], fbin[4];
static int32_t vol(uint16_t ph, uint16_t env4, int32_t opmod) {
    if (ph & 0x8000) return 0;
    uint32_t p = (ph + opmod) & 0x3ff, i = p & 0xff;
    if (p & 0x100) i ^= 0xff;
    uint32_t att = T[i] + env4;
    int32_t v = T[256 + (att & 0xff)] >> (att >> 8);
    return (p & 0x200) ? -v : v;
}
static int32_t c16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
static void rsp_sample(const uint16_t *rec, int32_t lr[2]) {
    for (int j = 0; j < 4; j++) { fb0[j] = fb1[j]; fb1[j] = fbin[j]; }
    lr[0] = lr[1] = 0;
    for (int j = 0; j < 4; j++) {
        uint16_t ctl = rec[j];
#define PH(k) rec[4 + 8 * (k) + j]
#define EV(k) rec[8 + 8 * (k) + j]
        if (!(ctl & 1)) continue;
        int fb = (ctl >> 4) & 7; int32_t opmod = fb ? ((int32_t)fb0[j] + fb1[j]) >> (10 - fb) : 0;
        int32_t op1 = vol(PH(0), EV(0), opmod); fbin[j] = (int16_t)op1;
        if (!(ctl & 0x180)) continue;
        uint16_t alg = T[512 + ((ctl >> 1) & 7)]; int16_t out[8] = {0};
        out[1] = (int16_t)op1;
        out[2] = (int16_t)vol(PH(1), EV(1), out[alg & 1] >> 1);
        out[5] = (int16_t)(out[1] + out[2]);
        out[3] = (int16_t)vol(PH(2), EV(2), out[(alg >> 1) & 7] >> 1);
        out[6] = (int16_t)(out[1] + out[3]); out[7] = (int16_t)(out[2] + out[3]);
        int32_t r = vol(PH(3), EV(3), out[(alg >> 4) & 7] >> 1) >> 1;
        if (alg & 0x80) r = c16(r + (out[1] >> 1));
        if (alg & 0x100) r = c16(r + (out[2] >> 1));
        if (alg & 0x200) r = c16(r + (out[3] >> 1));
        if (ctl & 0x80) lr[0] += r;
        if (ctl & 0x100) lr[1] += r;
    }
}
/* the vector overlay (rsp_fmv.S), lane by lane: masks, vmudm, saturating adds */
static int16_t vfb0[4], vfb1[4], vfbin[4];
static int16_t sat(int32_t v) { return (int16_t)c16(v); }
static int16_t mudm(int16_t a, uint16_t b) { return sat(((int32_t)a * b) >> 16); }
static void rsp_sample_vec(const uint16_t *rec, int32_t lr[2]) {
    lr[0] = lr[1] = 0;
    for (int j = 0; j < 4; j++) {
        uint16_t ctl = rec[j], act = (ctl & 1) ? 0xffff : 0;
        const uint16_t *m = &T[520 + 9 * ((ctl >> 1) & 7)];
        uint16_t pl = ((ctl >> 7) & 1 & act) ? 0xffff : 0, pr = ((ctl >> 8) & 1 & act) ? 0xffff : 0;
        int fb = (ctl >> 4) & 7; uint16_t fbmul = fb ? 1u << (6 + fb) : 0;
        vfb0[j] = vfb1[j]; vfb1[j] = vfbin[j];
        #define VOL(k, mod) ({ uint16_t ph = rec[4 + 8 * (k) + j], ev = rec[8 + 8 * (k) + j]; \
            int16_t p = (int16_t)(sat((int16_t)(ph & 0x3ff) + (mod)) & 0x3ff); \
            uint32_t i = (p & 0xff) ^ ((p & 0x100) ? 0xff : 0); uint16_t att = (uint16_t)sat(T[i] + (int16_t)ev); \
            int16_t v = (int16_t)(T[256 + (att & 0xff)] >> (att >> 8)); \
            if (p & 0x200) v = sat(-v); if (ph & 0x8000) v = 0; v; })
        int16_t o1 = VOL(0, mudm(sat(vfb0[j] + vfb1[j]), fbmul));
        if (act) vfbin[j] = o1;
        int16_t o2 = VOL(1, mudm((int16_t)(o1 & m[0]), 0x8000));
        int16_t o3 = VOL(2, mudm(sat((int16_t)(o1 & m[1]) + (int16_t)(o2 & m[2])), 0x8000));
        int16_t o4 = VOL(3, mudm(sat(sat((int16_t)(o1 & m[3]) + (int16_t)(o2 & m[4])) + (int16_t)(o3 & m[5])), 0x8000));
        int16_t r = mudm(o4, 0x8000);
        r = sat(r + (int16_t)(mudm(o1, 0x8000) & m[6]));
        r = sat(r + (int16_t)(mudm(o2, 0x8000) & m[7]));
        r = sat(r + (int16_t)(mudm(o3, 0x8000) & m[8]));
        lr[0] += (int16_t)(r & pl); lr[1] += (int16_t)(r & pr);
    }
}
int main(int argc, char **argv) {
    long n; vrom = load(argv[1], &vrom_size); uint8_t *sch = load(argv[2], &n);
    uint32_t total = strtoul(argv[3], 0, 0);
    static ym2610_t a, b, c; ym2610_init(&a, rd); ym2610_init(&b, rd); ym2610_init(&c, rd); T = ym2610_rsp_tables();
    static ym_fmeng_t eng; ym2610_fmeng_init(&eng);
    static ym_fmev_t ev;
    long w = 0, diff = 0, vdiff = 0, ediff = 0, nev = 0;
    for (uint32_t s = 0; s < total; s++) {
        while (w + 6 <= n) {
            uint32_t at = sch[w] | sch[w + 1] << 8 | sch[w + 2] << 16 | (uint32_t)sch[w + 3] << 24;
            if (at > s) break;
            ym2610_write(&a, sch[w + 4], sch[w + 5]); ym2610_write(&b, sch[w + 4], sch[w + 5]);
            ym2610_write(&c, sch[w + 4], sch[w + 5]); w += 6;
        }
        int32_t ref[3], o[3], lr[2]; uint16_t rec[36];
        ym2610_generate(&a, ref);
        ym2610_generate_split(&b, o, rec);
        rsp_sample(rec, lr);
        { int32_t lv[2]; rsp_sample_vec(rec, lv); if (lv[0] != lr[0] || lv[1] != lr[1]) { if (vdiff++ < 5) fprintf(stderr, "vec sample %u: %d %d vs %d %d\n", s, lv[0], lv[1], lr[0], lr[1]); } }
        o[0] = c16(o[0] + lr[0]); o[1] = c16(o[1] + lr[1]);
        if (memcmp(o, ref, sizeof o)) { if (diff++ < 5) fprintf(stderr, "sample %u: %d %d %d vs %d %d %d\n", s, o[0], o[1], o[2], ref[0], ref[1], ref[2]); }
        {   /* FM split by events: CPU side + engine model */
            int32_t e[3], fm[2];
            int has = ym2610_generate_ev(&c, e, &ev); nev += has;
            ym2610_fmeng_sample(&eng, has ? &ev : 0, fm);
            e[0] = c16(e[0] + fm[0]); e[1] = c16(e[1] + fm[1]);
            if (memcmp(e, ref, sizeof e)) { if (ediff++ < 5) fprintf(stderr, "event sample %u: %d %d %d vs %d %d %d\n", s, e[0], e[1], e[2], ref[0], ref[1], ref[2]); }
        }
        fwrite(o, 4, 3, stdout);
    }
    fprintf(stderr, "%u samples, %ld differ; vector model: %ld differ; event split: %ld differ (%ld samples with events)\n", total, diff, vdiff, ediff, nev);
    return diff != 0 || vdiff != 0 || ediff != 0;
}
