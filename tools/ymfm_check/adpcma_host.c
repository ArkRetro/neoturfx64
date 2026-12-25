/* Host build of src/audio/adpcma.c with the I/O of adpcma_ref.cpp. */
#include "../../src/audio/adpcma.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb"); fseek(f, 0, SEEK_END); long size = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *rom = malloc(size); if (fread(rom, 1, size, f) != (size_t)size) return 1; fclose(f);
    unsigned s, e, lp; static int16_t out[1 << 21];
    while (scanf("%x %x %x", &s, &e, &lp) == 3) {
        adpcma_t c; adpcma_keyon(&c, s, e, lp, 0x3f);
        uint32_t n = 0; int k;
        while ((k = adpcma_decode(&c, rom, 0, out + n, 4096)) > 0) n += k;
        if (n != adpcma_length(s, e)) { fprintf(stderr, "length %x %x: %u vs %u\n", s, e, n, adpcma_length(s, e)); return 2; }
        fwrite(&n, 4, 1, stdout); fwrite(out, 2, n, stdout);
    }
    return 0;
}
