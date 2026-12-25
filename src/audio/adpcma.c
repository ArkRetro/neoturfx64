#include "adpcma.h"

static const uint16_t steps[49] = {
     16,  17,   19,   21,   23,   25,   28,
     31,  34,   37,   41,   45,   50,   55,
     60,  66,   73,   80,   88,   97,  107,
    118, 130,  143,  157,  173,  190,  209,
    230, 253,  279,  307,  337,  371,  408,
    449, 494,  544,  598,  658,  724,  796,
    876, 963, 1060, 1166, 1282, 1411, 1552
};
static const int8_t step_inc[8] = {-1, -1, -1, -1, 2, 5, 7, 9};

/* The same arithmetic, tabulated once: delta[step][nibble] =
 * +-(2 * (nibble & 7) + 1) * steps[step] / 8 and the next step index. */
static int16_t delta_tab[49][16];
static uint8_t next_tab[49][16];
static bool tabs_ready;
static void make_tabs(void) {
    for (int i = 0; i < 49; i++)
        for (int d = 0; d < 16; d++) {
            int32_t delta = (2 * (d & 7) + 1) * steps[i] / 8;
            delta_tab[i][d] = (int16_t)((d & 8) ? -delta : delta);
            int s = i + step_inc[d & 7];
            next_tab[i][d] = (uint8_t)(s < 0 ? 0 : s > 48 ? 48 : s);
        }
    tabs_ready = true;
}

void adpcma_keyon(adpcma_t *c, uint16_t start, uint16_t end, uint8_t level_pan, uint8_t total_level) {
    c->address = (uint32_t)start << 8;
    c->end = ((uint32_t)end + 1) << 8;
    if (!tabs_ready) make_tabs();
    c->nibble = c->byte = 0; c->accumulator = 0; c->step_index = 0; c->playing = true;
    int vol = ((level_pan & 0x1f) ^ 0x1f) + ((total_level & 0x3f) ^ 0x3f);
    c->mute = vol >= 63;
    c->mul = (int8_t)(15 - (vol & 7));
    c->shift = (uint8_t)(4 + 1 + (vol >> 3));
}

uint32_t adpcma_length(uint16_t start, uint16_t end) {
    /* ::clock stops when ((address ^ end) & 0xfffff) == 0 before a fetch */
    uint32_t bytes = ((((uint32_t)end + 1) << 8) - ((uint32_t)start << 8)) & 0xfffff;
    return bytes * 2;
}

int adpcma_decode(adpcma_t *c, const uint8_t *data, uint32_t base, int16_t *out, int n) {
    int i = 0;
    for (; i < n; i++) {
        if (!c->playing) break;
        uint8_t d;
        if (c->nibble == 0) {
            if (((c->address ^ c->end) & 0xfffff) == 0) { c->playing = false; c->accumulator = 0; break; }
            c->byte = data[c->address++ - base];
            d = c->byte >> 4; c->nibble = 1;
        } else {
            d = c->byte & 0xf; c->nibble = 0;
        }
        c->accumulator = (uint16_t)((c->accumulator + delta_tab[c->step_index][d]) & 0xfff);
        c->step_index = next_tab[c->step_index][d];
        out[i] = c->mute ? 0 : (int16_t)((((int16_t)(c->accumulator << 4)) * c->mul >> c->shift) & ~3);
    }
    return i;
}
