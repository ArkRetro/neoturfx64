/* YM2610 ADPCM-A channel, translated from MAME 0.264's ymfm
 * (3rdparty/ymfm/src/ymfm_adpcm.cpp, adpcm_a_channel::clock and ::output;
 * BSD-3-Clause, Copyright (c) 2021 Aaron Giles). Portable C: the N64 player
 * and the host check (tools/check_adpcma.py) build the same file.
 * One sample per ADPCM-A clock: 8 MHz / 432 = 18518.518... Hz on the Neo Geo
 * (ym2610::clock_fm_and_adpcm clocks ADPCM-A every third FM sample). */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define ADPCMA_RATE (8000000.0f / 432.0f)

typedef struct {
    uint32_t address;      /* next V-ROM byte (start register << 8) */
    uint32_t end;          /* (end register + 1) << 8 */
    uint16_t accumulator;  /* 12 bits */
    uint8_t step_index, byte, nibble;
    bool playing;
    int8_t mul; uint8_t shift; bool mute;   /* from the levels (::output) */
} adpcma_t;

/* Key on: start/end registers (256-byte units), instrument level/pan byte
 * (register 08+ch) and total level (register 01). */
void adpcma_keyon(adpcma_t *c, uint16_t start, uint16_t end, uint8_t level_pan, uint8_t total_level);
/* Number of samples a key-on plays before the end-of-sample flag. */
uint32_t adpcma_length(uint16_t start, uint16_t end);
/* Decodes up to n output samples (ymfm ::output, one pan side) from `data`,
 * a window of the V-ROM starting at V-ROM address `base`; returns the
 * number written (fewer at the end of the sample). */
int adpcma_decode(adpcma_t *c, const uint8_t *data, uint32_t base, int16_t *out, int n);
