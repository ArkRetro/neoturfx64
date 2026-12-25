/* tools/p3_loopchk.c: the seam of each looping VADPCM WAV64 (docs/P3_SONIDO.md 6), decoded on the host with
 * libdragon's reference VADPCM decoder (src/audio/wav64_vadpcm.c vadpcm_decode, copied here). Per file:
 *   - the first pass, from the start with a zero state, to the end;
 *   - the loop_state that audioconv64 stored must be the decoder's state at the loop's start in that pass (then a seek
 *     there, as src/audio/p3_sound.c p3_vadpcm_read does it, decodes the loop as the first pass did);
 *   - a second pass from the loop's start, from loop_state, over the whole loop: it must be equal to the first pass;
 *   - the seam: the step from the last sample to the loop's first, against the step into the loop's first sample
 *     in the first pass, and the largest step anywhere in the file.
 * Out per file: "P3 LOOPREF CMD START s0..s7" (the 8 samples at the loop's start that make P3_LOOPCHK prints in ares
 * must equal), then the checks; status 1 if one fails.
 * And the data's length: the reader decodes 32 samples at a time from 0 and from the loop's start.
 * --fix first: where loop_state is not that state (this audioconv64 writes 0 there: the reader's seek to the loop
 * then decodes from a zero history, a few dozen samples away from the first pass), write it there, and check again.
 *   cc -O2 -o build/audio/p3/p3_loopchk tools/p3_loopchk.c && build/audio/p3/p3_loopchk [--fix] PACK/wav64/XX.wav64... */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <limits.h>

typedef struct { int16_t v[8]; } vec_t;
static int ext4(int x) { return x > 7 ? x - 16 : x; }
static int clamp16(int x) { if (x < -0x8000 || 0x7fff < x) return (x >> (sizeof(int) * CHAR_BIT - 1)) ^ 0x7fff; return x; }
/* one channel's frames (9 bytes each, every `stride` bytes) */
static int decode(int npred, int order, const vec_t *cb, vec_t *st, long nframes, int16_t *dest, int dstride, const uint8_t *src, int stride) {
    for (long f = 0; f < nframes; f++) {
        const uint8_t *fin = src + (size_t)stride * f;
        int scaling = fin[0] >> 4, pi = fin[0] & 15;
        if (pi >= npred) return 1;
        const vec_t *pr = cb + order * pi;
        for (int vector = 0; vector < 2; vector++) {
            int32_t acc[8] = {0};
            for (int k = 0; k < order; k++) { int s = st->v[8 - order + k]; for (int i = 0; i < 8; i++) acc[i] += s * pr[k].v[i]; }
            int res[8];
            for (int i = 0; i < 4; i++) { int b = fin[1 + 4 * vector + i]; res[2 * i] = ext4(b >> 4); res[2 * i + 1] = ext4(b & 15); }
            const vec_t *v = &pr[order - 1];
            for (int k = 0; k < 8; k++) { int r = res[k] << scaling; acc[k] += r << 11; for (int i = 0; i < 7 - k; i++) acc[k + 1 + i] += r * v->v[i]; }
            for (int i = 0; i < 8; i++) { int s = clamp16(acc[i] >> 11); dest[(size_t)dstride * (16 * f + 8 * vector + i)] = (int16_t)s; st->v[i] = (int16_t)s; }
        }
    }
    return 0;
}
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static int16_t be16(const uint8_t *p) { return (int16_t)(p[0] << 8 | p[1]); }

int main(int argc, char **argv) {
    int bad = 0, fix = argc > 1 && !strcmp(argv[1], "--fix"), refixed = 0;
    for (int a = 1 + fix; a < argc; a++) {
        FILE *f = fopen(argv[a], "rb"); if (!f) { perror(argv[a]); return 2; }
        fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
        uint8_t *d = malloc(sz); if (fread(d, 1, sz, f) != (size_t)sz) return 2; fclose(f);
        const char *nm = strrchr(argv[a], '/'); nm = nm ? nm + 1 : argv[a];
        if (memcmp(d, "WV64", 4) || d[5] != 1) { printf("%s: not a VADPCM WAV64\n", nm); continue; }
        int ch = d[6]; long len = be32(d + 12), loop_len = be32(d + 16), start = be32(d + 20);
        const uint8_t *e = d + 24;   /* wav64_header_vadpcm_t, then the codebook */
        int npred = (int8_t)e[0], order = (int8_t)e[1];
        vec_t ls[2], cb[16 * 8 * 2];
        for (int c = 0; c < 2; c++) for (int i = 0; i < 8; i++) ls[c].v[i] = be16(e + 8 + 16 * c + 2 * i);
        for (int i = 0; i < npred * order * ch; i++) for (int j = 0; j < 8; j++) cb[i].v[j] = be16(e + 72 + 16 * i + 2 * j);
        if (!loop_len || loop_len == len) { printf("%s: no partial loop (len %ld loop %ld)\n", nm, len, loop_len); free(d); continue; }
        long ls0 = len - loop_len, nfr = (len + 15) / 16;
        if (ls0 % 16 || start + 9L * ch * nfr > sz) { printf("%s: loop start %ld or data size wrong\n", nm, ls0); bad = 1; free(d); continue; }
        /* the reader decodes 32 samples at a time from where it starts (0, or the loop's start after a seek): the
         * data must hold the frames to the end rounded up so from both (audioconv64 pads only from 0) */
        long need = (len + 31) / 32 * 2, needl = (ls0 + (len - ls0 + 31) / 32 * 32) / 16, have = (sz - start) / (9L * ch);
        if (needl > need) need = needl;
        int pad_ok = have >= need;
        int16_t *p1 = calloc((size_t)nfr * 16 * ch, 2), *p2 = calloc((size_t)nfr * 16 * ch, 2);
        int ok = 1, sok = 1; long diff2 = 0; vec_t at_all[2];
        for (int c = 0; c < ch; c++) {
            /* (stereo: the frames interleaved per channel, 9 bytes each, as the reader's DMA reads them) */
            vec_t st = {{0}}, at = {{0}};
            long f0 = ls0 / 16;
            if (decode(npred, order, cb + c * npred * order, &st, f0, p1 + c, ch, d + start + 9 * c, 9 * ch)) ok = 0;
            at = st; at_all[c] = at;
            if (decode(npred, order, cb + c * npred * order, &st, nfr - f0, p1 + c + (size_t)ch * 16 * f0, ch, d + start + 9 * c + 9L * ch * f0, 9 * ch)) ok = 0;
            if (memcmp(&at, &ls[c], sizeof at)) sok = 0;
            if (getenv("P3_LOOPDBG")) {
                printf("  ch%d loop_state", c); for (int i = 0; i < 8; i++) printf(" %d", ls[c].v[i]);
                printf("\n  ch%d at start  ", c); for (int i = 0; i < 8; i++) printf(" %d", at.v[i]);
                printf("\n  ch%d at end    ", c); for (int i = 0; i < 8; i++) printf(" %d", st.v[i]);
                printf("\n  ch%d end smpl  ", c); for (int i = 0; i < 8; i++) printf(" %d", p1[(len - 8 + i) * ch + c]);
                printf("\n");
            }
            vec_t s2 = ls[c];
            decode(npred, order, cb + c * npred * order, &s2, nfr - f0, p2 + c + (size_t)ch * 16 * f0, ch, d + start + 9 * c + 9L * ch * f0, 9 * ch);
            for (long i = ls0; i < len; i++) if (p1[i * ch + c] != p2[i * ch + c]) diff2++;
        }
        int seam = abs(p1[(len - 1) * ch] - p1[ls0 * ch]), into = abs(p1[(ls0 - 1) * ch] - p1[ls0 * ch]), mx = 0;
        for (long i = 1; i < len; i++) { int s = abs(p1[i * ch] - p1[(i - 1) * ch]); if (s > mx) mx = s; }
        printf("P3 LOOPREF %.2s %lx:", nm, ls0);
        for (int i = 0; i < 8; i++) printf(" %d", p1[(ls0 + i) * ch]);
        printf("\n%s: len %ld loop %ld from %ld (%s 32): decode %s, loop_state %s, second pass %s (%ld samples differ); "
               "seam step %d (into the loop's start in the first pass %d, largest step %d)\n", nm, len, loop_len, ls0,
               ls0 % 32 ? "not a multiple of" : "a multiple of", ok ? "ok" : "BAD", sok ? "= the state there" : "DIFFERENT",
               diff2 ? "DIFFERENT" : "equal", diff2, seam, into, mx);
        if (fix && ok && (!sok || !pad_ok) && !refixed) {
            /* --fix: loop_state := the first pass's state at the loop's start (audioconv64 leaves it 0), in place;
             * then the file again */
            uint8_t *q = d + 24 + 8;
            for (int c = 0; c < ch; c++) for (int i = 0; i < 8; i++) { q[16 * c + 2 * i] = (uint8_t)((uint16_t)at_all[c].v[i] >> 8); q[16 * c + 2 * i + 1] = (uint8_t)at_all[c].v[i]; }
            /* and the frames the reader reads past the data from the loop's start: zero bytes (scale 0, predictor 0,
             * residuals 0), decoded past the end and taken back (samplebuffer_undo), never heard */
            FILE *o = fopen(argv[a], "wb"); if (!o || fwrite(d, 1, sz, o) != (size_t)sz) { perror(argv[a]); return 2; }
            for (long i = have; i < need; i++) for (int j = 0; j < 9 * ch; j++) fputc(0, o);
            fclose(o);
            printf("%s: loop_state written, %ld frames of padding\n", nm, need > have ? need - have : 0);
            free(p1); free(p2); free(d); refixed = 1; a--; continue;
        }
        refixed = 0;
        printf("%s: data %ld frames, the reader needs %ld: %s\n", nm, have, need, pad_ok ? "ok" : "SHORT (invalid read past end)");
        if (!ok || !sok || diff2 || !pad_ok || ls0 % 32) bad = 1;   /* (32: src/audio/p3_sound.c p3_vadpcm_read) */
        free(p1); free(p2); free(d);
    }
    return bad;
}
