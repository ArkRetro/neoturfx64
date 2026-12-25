/* Per-block compression with libdragon's asset compressors (tools/common/assetcomp: level 1 LZ4HC, 2 aPLib by
 * apultra, 3 Shrinkler), for the cartridge data read at random (docs/INTEGRATION.md 3.3): the N64 decodes a block
 * with the decompressor asset_load uses for that level (decompress_*_full_inplace in libdragon.a).
 *
 *   asset_blocks unpack-sprites SPRITES.PAK OUT.RAW   the pack's tiles (src/sprite_pack.h), decoded
 *   asset_blocks study FILE BLOCK LEVEL                sizes per block, compressed one by one
 *   asset_blocks pack FILE BLOCK LEVEL OUT             a block pack (src/blk_pack.h)
 *   asset_blocks ovl OVL.BIN LEVEL OUT                 the overlay file with each group compressed on its own
 *                                                      ('KOVZ' level 2, 'KOV1' level 1, 'KOV0' level 0: every
 *                                                      group raw; per group offset, bytes, window | stored bytes
 *                                                      << 8; stored bytes = bytes: raw), when it can be decoded in place
 *                                                      in its windows (src/kof_main.c recomp_ovl_call, ovl.bin;
 *                                                      src/native/nat_nhw.c nat_ovl_fetch, novl.bin)
 *
 * Built against the libdragon tree's assetcomp.a (Makefile: build/host/asset_blocks). */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>
#include "../src/lz4_block.h"
#include "../src/sprite_pack.h"
#include "../src/blk_pack.h"
void asset_compress_mem_raw(int compression, const uint8_t *inbuf, int size, uint8_t **outbuf, int *cmp_size, int *winsize, int *margin);

static uint8_t *slurp(const char *fn, long *n) {
    FILE *f = fopen(fn, "rb"); if (!f) { perror(fn); exit(1); }
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *p = malloc(*n + 1); if (fread(p, 1, *n, f) != (size_t)*n) { perror(fn); exit(1); }
    fclose(f); return p;
}
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void put32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

/* block b compressed at the level: its bytes (raw when that is not smaller), the in-place margin */
static uint8_t *comp(int level, const uint8_t *d, int n, int *len, int *margin, bool *raw) {
    uint8_t *o = NULL; int cs = 0, win = 0, m = 0;
    asset_compress_mem_raw(level, d, n, &o, &cs, &win, &m);
    if ((level >= 2 ? (cs + 3) & ~3 : cs) >= n) {   /* (padded: blk_pack.h) */ free(o); o = malloc(n); memcpy(o, d, n); cs = n; m = 0; *raw = true; } else *raw = false;
    *len = cs; *margin = m; return o;
}

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[1], "unpack-sprites")) {
        long n; uint8_t *p = slurp(argv[2], &n);
        if (be32(p) != KOF_SPR_MAGIC) { fprintf(stderr, "not a sprite pack\n"); return 1; }
        uint32_t nb = be32(p + 12); uint8_t *out = malloc((size_t)nb * KOF_SPR_BLOCK_BYTES);
        for (uint32_t b = 0; b < nb; b++) {
            uint32_t o0 = be32(p + 16 + 4 * b), o1 = be32(p + 20 + 4 * b);
            uint8_t *d = out + (size_t)b * KOF_SPR_BLOCK_BYTES;
            if (o1 - o0 == KOF_SPR_BLOCK_BYTES) memcpy(d, p + o0, KOF_SPR_BLOCK_BYTES);
            else if (!lz4_block_decode(d, KOF_SPR_BLOCK_BYTES, p + o0, o1 - o0)) { fprintf(stderr, "block %u\n", b); return 1; }
        }
        FILE *f = fopen(argv[3], "wb"); fwrite(out, KOF_SPR_BLOCK_BYTES, nb, f); fclose(f);
        printf("%s: %u blocks, %u tiles\n", argv[3], nb, be32(p + 4));
        return 0;
    }
    if ((argc == 5 && !strcmp(argv[1], "study")) || (argc == 6 && !strcmp(argv[1], "pack"))) {
        long n; uint8_t *p = slurp(argv[2], &n);
        int bs = atoi(argv[3]), level = atoi(argv[4]);
        uint32_t nb = (uint32_t)((n + bs - 1) / bs);
        uint8_t *pk = NULL; size_t pn = 0;
        if (argc == 6) { pn = BLK_HEADER + 4 * (nb + 1); pk = calloc(1, pn); }
        long total = 0; int mmax = 0, nraw = 0; clock_t t0 = clock();
        for (uint32_t b = 0; b < nb; b++) {
            int len = (int)(n - (long)b * bs < bs ? n - (long)b * bs : bs), cl, m; bool raw;
            uint8_t *c = comp(level, p + (size_t)b * bs, len, &cl, &m, &raw);
            total += cl; nraw += raw; if (m > mmax) mmax = m;
            if (pk) {
                /* levels 2 and 3: each block from a 4-byte boundary (Shrinkler's decoder reads 32-bit words; aPLib
                 * and Shrinkler stop by themselves, so the padding after a block is not read) */
                if (level >= 2) while (pn & 3) { pk = realloc(pk, pn + 1); pk[pn++] = 0; }
                put32(pk + BLK_HEADER + 4 * b, (uint32_t)pn);
                pk = realloc(pk, pn + cl); memcpy(pk + pn, c, cl); pn += cl;
            }
            free(c);
        }
        printf("%s block %d level %d: %ld -> %ld bytes (%.1f%%), %u blocks, %d stored raw, margin max %d, %.1f s\n",
               argv[2], bs, level, n, total, 100.0 * total / n, nb, nraw, mmax, (double)(clock() - t0) / CLOCKS_PER_SEC);
        if (pk) {
            put32(pk + BLK_HEADER + 4 * nb, (uint32_t)pn);
            put32(pk, BLK_MAGIC); put32(pk + 4, (uint32_t)level); put32(pk + 8, (uint32_t)bs); put32(pk + 12, nb);
            put32(pk + 16, (uint32_t)n); put32(pk + 20, (uint32_t)mmax);
            while (pn & 7) { pk = realloc(pk, pn + 1); pk[pn++] = 0; }
            FILE *f = fopen(argv[5], "wb"); fwrite(pk, 1, pn, f); fclose(f);
        }
        return 0;
    }
    if (argc == 5 && !strcmp(argv[1], "ovl")) {
        long n; uint8_t *p = slurp(argv[2], &n);
        int level = atoi(argv[3]);
        if (memcmp(p, "KOVL", 4)) { fprintf(stderr, "not an overlay file\n"); return 1; }
        uint32_t count = be32(p + 4), W = be32(p + 12);
        size_t hn = 16 + 12 * (size_t)count, on = (hn + 15) & ~(size_t)15;
        uint8_t *o = calloc(1, on);
        memcpy(o, p, 16); memcpy(o, level == 2 ? "KOVZ" : level == 1 ? "KOV1" : "KOV0", 4);
        if (level < 0 || level > 2) { fprintf(stderr, "overlay level %d: 0, 1 or 2\n", level); return 1; }
        long raw = 0, cmp = 0; int nraw = 0;
        for (uint32_t g = 0; g < count; g++) {
            uint32_t off = be32(p + 16 + 12 * g), bytes = be32(p + 20 + 12 * g), win = be32(p + 24 + 12 * g);
            int cl, m; bool r;
            uint8_t *c;
            if (level) c = comp(level, p + off, (int)bytes, &cl, &m, &r);
            else { c = malloc(bytes); memcpy(c, p + off, bytes); cl = (int)bytes; m = 0; r = true; }
            /* in place: the compressed image at the 8-byte boundary at or before the group's room - stored, which
             * must leave the margin (and the 8 bytes the decoder may write past the end) after the decoded image.
             * The room is the windows the group takes from its own on: one for ovl.bin (no group bigger than a
             * window), more for a big function alone in novl.bin (src/native/nat_nhw.c nat_ovl_fetch) */
            uint32_t room = (bytes + W - 1) / W * W;
            if (!r && (long)((room - cl) & ~7u) < (long)bytes + m + 8 - cl) { free(c); c = malloc(bytes); memcpy(c, p + off, bytes); cl = (int)bytes; r = true; }
            nraw += r; raw += bytes; cmp += cl;
            put32(o + 16 + 12 * g, (uint32_t)on); put32(o + 20 + 12 * g, bytes); put32(o + 24 + 12 * g, win | (uint32_t)cl << 8);
            o = realloc(o, on + ((cl + 15) & ~15)); memset(o + on, 0, (cl + 15) & ~15); memcpy(o + on, c, cl); on += (cl + 15) & ~15;
            free(c);
        }
        FILE *f = fopen(argv[4], "wb"); fwrite(o, 1, on, f); fclose(f);
        printf("%s: %u groups, %ld -> %ld bytes, %d stored raw; file %ld -> %zu\n", argv[4], count, raw, cmp, nraw, n, on);
        return 0;
    }
    fprintf(stderr, "usage: asset_blocks unpack-sprites PAK RAW | study FILE BLOCK LEVEL | pack FILE BLOCK LEVEL OUT | ovl OVL LEVEL OUT\n");
    return 1;
}
