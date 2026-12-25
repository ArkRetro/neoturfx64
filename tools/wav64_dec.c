/* tools/wav64_dec.c FILE.wav64 OUT.raw: a WAV64 file (libdragon's audioconv64: raw 16-bit or VADPCM) decoded on the
 * host, as s16le interleaved, from its first sample to its end (the loop not followed). The VADPCM decoder is
 * libdragon's own (tools/audioconv64/vadpcm/decode.c, compiled in: THIRD_PARTY.md), the reference of its RSP one.
 * tools/turf_pack.py checks every packed item with it. Prints "channels freq samples format". */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vadpcm.h"
#include "decode.c"
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
int main(int argc, char **argv) {
    if (argc != 3) { fprintf(stderr, "usage: wav64_dec FILE.wav64 OUT.raw\n"); return 2; }
    FILE *f = fopen(argv[1], "rb"); if (!f) { perror(argv[1]); return 1; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)n); if (fread(b, 1, (size_t)n, f) != (size_t)n) return 1; fclose(f);
    if (memcmp(b, "WV64", 4)) { fprintf(stderr, "not a wav64\n"); return 1; }
    int format = b[5], ch = b[6], nbits = b[7]; uint32_t freq = be32(b + 8), len = be32(b + 12), off = be32(b + 20);
    int16_t *out = calloc((size_t)len * ch + 32 * ch, 2);
    if (format == 0) {
        for (uint32_t i = 0; i < len * ch; i++)
            out[i] = nbits == 8 ? (int16_t)((int8_t)b[off + i] << 8) : (int16_t)(b[off + 2 * i] << 8 | b[off + 2 * i + 1]);
    } else if (format == 1) {
        int npred = (int8_t)b[24], order = (int8_t)b[25];
        const uint8_t *cb = b + 24 + 8 + 4 * 16;
        size_t nfr = (len + 15) / 16;
        int16_t *pcm = malloc(nfr * 16 * 2); uint8_t *src = malloc(nfr * 9);
        for (int c = 0; c < ch; c++) {
            struct vadpcm_vector book[64], state; memset(&state, 0, sizeof state);
            for (int i = 0; i < npred * order; i++)
                for (int j = 0; j < 8; j++) { const uint8_t *p = cb + ((c * npred * order + i) * 8 + j) * 2; book[i].v[j] = (int16_t)(p[0] << 8 | p[1]); }
            for (size_t i = 0; i < nfr; i++) memcpy(src + i * 9, b + off + (i * ch + c) * 9, 9);
            if (vadpcm_decode(npred, order, book, &state, nfr, pcm, src)) { fprintf(stderr, "bad data\n"); return 1; }
            for (uint32_t i = 0; i < len; i++) out[i * ch + c] = pcm[i];
        }
    } else { fprintf(stderr, "format %d not decoded\n", format); return 1; }
    FILE *o = fopen(argv[2], "wb");
    for (uint32_t i = 0; i < len * ch; i++) { uint8_t v[2] = {(uint8_t)out[i], (uint8_t)(out[i] >> 8)}; fwrite(v, 1, 2, o); }
    fclose(o);
    printf("%d %u %u %d\n", ch, freq, len, format);
    return 0;
}
