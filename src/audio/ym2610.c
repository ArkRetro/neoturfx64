/* YM2610 in C: translation of MAME 0.264's ymfm (ymfm_fm.ipp, ymfm_opn.cpp,
 * ymfm_ssg.cpp, ymfm_adpcm.cpp; BSD-3-Clause, Aaron Giles) for the YM2610
 * as MAME configures it. See ym2610.h. Function names follow ymfm's. */
#include "ym2610.h"
#include <string.h>

#define BF(v, s, n) (((uint32_t)(v) >> (s)) & ((1u << (n)) - 1))
/* the N64's Create Dirty Exclusive (CACHE 0x0D) on the 16-byte data cache lines wholly inside [p, p + bytes): a
 * line the caller writes whole before anything reads it, and none of whose bytes it has written before, is taken
 * without the fill of a store miss. Elsewhere nothing. */
#ifdef N64
static inline void ym_dcache_create(void *p, uint32_t bytes) {
    uintptr_t a = ((uintptr_t)p + 15) & ~(uintptr_t)15, e = ((uintptr_t)p + bytes) & ~(uintptr_t)15;
    for (; a < e; a += 16) {
        __asm__ volatile("cache 0x0d, 0(%0)" : : "r"(a) : "memory");
#ifdef KOF_DIRTY_POISON   /* (check build) garbage in the line: a read before its stores would show in the sound */
        for (int k = 0; k < 4; k++) ((volatile uint32_t *)a)[k] = 0x5A3C1E7Fu ^ (uint32_t)a ^ (uint32_t)k;
#endif
    }
}
#else
static inline void ym_dcache_create(void *p, uint32_t bytes) { (void)p; (void)bytes; }
#endif
#define R(o) (y->regs[o])

enum { EG_DEPRESS, EG_ATTACK, EG_DECAY, EG_SUSTAIN, EG_RELEASE };
#define EG_QUIET 0x380
#define PHASE_STEP_DYNAMIC 1
#define FM_MASK 0x36   /* ym2610 channel_mask: channels 1, 2, 4, 5 */

/* ---- tables (ymfm_fm.ipp) ---- */
static const uint16_t s_sin_table[256] = {
    0x859,0x6c3,0x607,0x58b,0x52e,0x4e4,0x4a6,0x471,0x443,0x41a,0x3f5,0x3d3,0x3b5,0x398,0x37e,0x365,
    0x34e,0x339,0x324,0x311,0x2ff,0x2ed,0x2dc,0x2cd,0x2bd,0x2af,0x2a0,0x293,0x286,0x279,0x26d,0x261,
    0x256,0x24b,0x240,0x236,0x22c,0x222,0x218,0x20f,0x206,0x1fd,0x1f5,0x1ec,0x1e4,0x1dc,0x1d4,0x1cd,
    0x1c5,0x1be,0x1b7,0x1b0,0x1a9,0x1a2,0x19b,0x195,0x18f,0x188,0x182,0x17c,0x177,0x171,0x16b,0x166,
    0x160,0x15b,0x155,0x150,0x14b,0x146,0x141,0x13c,0x137,0x133,0x12e,0x129,0x125,0x121,0x11c,0x118,
    0x114,0x10f,0x10b,0x107,0x103,0x0ff,0x0fb,0x0f8,0x0f4,0x0f0,0x0ec,0x0e9,0x0e5,0x0e2,0x0de,0x0db,
    0x0d7,0x0d4,0x0d1,0x0cd,0x0ca,0x0c7,0x0c4,0x0c1,0x0be,0x0bb,0x0b8,0x0b5,0x0b2,0x0af,0x0ac,0x0a9,
    0x0a7,0x0a4,0x0a1,0x09f,0x09c,0x099,0x097,0x094,0x092,0x08f,0x08d,0x08a,0x088,0x086,0x083,0x081,
    0x07f,0x07d,0x07a,0x078,0x076,0x074,0x072,0x070,0x06e,0x06c,0x06a,0x068,0x066,0x064,0x062,0x060,
    0x05e,0x05c,0x05b,0x059,0x057,0x055,0x053,0x052,0x050,0x04e,0x04d,0x04b,0x04a,0x048,0x046,0x045,
    0x043,0x042,0x040,0x03f,0x03e,0x03c,0x03b,0x039,0x038,0x037,0x035,0x034,0x033,0x031,0x030,0x02f,
    0x02e,0x02d,0x02b,0x02a,0x029,0x028,0x027,0x026,0x025,0x024,0x023,0x022,0x021,0x020,0x01f,0x01e,
    0x01d,0x01c,0x01b,0x01a,0x019,0x018,0x017,0x017,0x016,0x015,0x014,0x014,0x013,0x012,0x011,0x011,
    0x010,0x00f,0x00f,0x00e,0x00d,0x00d,0x00c,0x00c,0x00b,0x00a,0x00a,0x009,0x009,0x008,0x008,0x007,
    0x007,0x007,0x006,0x006,0x005,0x005,0x005,0x004,0x004,0x004,0x003,0x003,0x003,0x002,0x002,0x002,
    0x002,0x001,0x001,0x001,0x001,0x001,0x001,0x001,0x000,0x000,0x000,0x000,0x000,0x000,0x000,0x000
};
#define X(a) (((a) | 0x400) << 2)
static const uint16_t s_power_table[256] = {
    X(0x3fa),X(0x3f5),X(0x3ef),X(0x3ea),X(0x3e4),X(0x3df),X(0x3da),X(0x3d4),X(0x3cf),X(0x3c9),X(0x3c4),X(0x3bf),X(0x3b9),X(0x3b4),X(0x3ae),X(0x3a9),
    X(0x3a4),X(0x39f),X(0x399),X(0x394),X(0x38f),X(0x38a),X(0x384),X(0x37f),X(0x37a),X(0x375),X(0x370),X(0x36a),X(0x365),X(0x360),X(0x35b),X(0x356),
    X(0x351),X(0x34c),X(0x347),X(0x342),X(0x33d),X(0x338),X(0x333),X(0x32e),X(0x329),X(0x324),X(0x31f),X(0x31a),X(0x315),X(0x310),X(0x30b),X(0x306),
    X(0x302),X(0x2fd),X(0x2f8),X(0x2f3),X(0x2ee),X(0x2e9),X(0x2e5),X(0x2e0),X(0x2db),X(0x2d6),X(0x2d2),X(0x2cd),X(0x2c8),X(0x2c4),X(0x2bf),X(0x2ba),
    X(0x2b5),X(0x2b1),X(0x2ac),X(0x2a8),X(0x2a3),X(0x29e),X(0x29a),X(0x295),X(0x291),X(0x28c),X(0x288),X(0x283),X(0x27f),X(0x27a),X(0x276),X(0x271),
    X(0x26d),X(0x268),X(0x264),X(0x25f),X(0x25b),X(0x257),X(0x252),X(0x24e),X(0x249),X(0x245),X(0x241),X(0x23c),X(0x238),X(0x234),X(0x230),X(0x22b),
    X(0x227),X(0x223),X(0x21e),X(0x21a),X(0x216),X(0x212),X(0x20e),X(0x209),X(0x205),X(0x201),X(0x1fd),X(0x1f9),X(0x1f5),X(0x1f0),X(0x1ec),X(0x1e8),
    X(0x1e4),X(0x1e0),X(0x1dc),X(0x1d8),X(0x1d4),X(0x1d0),X(0x1cc),X(0x1c8),X(0x1c4),X(0x1c0),X(0x1bc),X(0x1b8),X(0x1b4),X(0x1b0),X(0x1ac),X(0x1a8),
    X(0x1a4),X(0x1a0),X(0x19c),X(0x199),X(0x195),X(0x191),X(0x18d),X(0x189),X(0x185),X(0x181),X(0x17e),X(0x17a),X(0x176),X(0x172),X(0x16f),X(0x16b),
    X(0x167),X(0x163),X(0x160),X(0x15c),X(0x158),X(0x154),X(0x151),X(0x14d),X(0x149),X(0x146),X(0x142),X(0x13e),X(0x13b),X(0x137),X(0x134),X(0x130),
    X(0x12c),X(0x129),X(0x125),X(0x122),X(0x11e),X(0x11b),X(0x117),X(0x114),X(0x110),X(0x10c),X(0x109),X(0x106),X(0x102),X(0x0ff),X(0x0fb),X(0x0f8),
    X(0x0f4),X(0x0f1),X(0x0ed),X(0x0ea),X(0x0e7),X(0x0e3),X(0x0e0),X(0x0dc),X(0x0d9),X(0x0d6),X(0x0d2),X(0x0cf),X(0x0cc),X(0x0c8),X(0x0c5),X(0x0c2),
    X(0x0be),X(0x0bb),X(0x0b8),X(0x0b5),X(0x0b1),X(0x0ae),X(0x0ab),X(0x0a8),X(0x0a4),X(0x0a1),X(0x09e),X(0x09b),X(0x098),X(0x094),X(0x091),X(0x08e),
    X(0x08b),X(0x088),X(0x085),X(0x082),X(0x07e),X(0x07b),X(0x078),X(0x075),X(0x072),X(0x06f),X(0x06c),X(0x069),X(0x066),X(0x063),X(0x060),X(0x05d),
    X(0x05a),X(0x057),X(0x054),X(0x051),X(0x04e),X(0x04b),X(0x048),X(0x045),X(0x042),X(0x03f),X(0x03c),X(0x039),X(0x036),X(0x033),X(0x030),X(0x02d),
    X(0x02a),X(0x028),X(0x025),X(0x022),X(0x01f),X(0x01c),X(0x019),X(0x016),X(0x014),X(0x011),X(0x00e),X(0x00b),X(0x008),X(0x006),X(0x003),X(0x000)
};
#undef X
static const uint32_t s_increment_table[64] = {
    0x00000000, 0x00000000, 0x10101010, 0x10101010, 0x10101010, 0x10101010, 0x11101110, 0x11101110,
    0x10101010, 0x10111010, 0x11101110, 0x11111110, 0x10101010, 0x10111010, 0x11101110, 0x11111110,
    0x10101010, 0x10111010, 0x11101110, 0x11111110, 0x10101010, 0x10111010, 0x11101110, 0x11111110,
    0x10101010, 0x10111010, 0x11101110, 0x11111110, 0x10101010, 0x10111010, 0x11101110, 0x11111110,
    0x10101010, 0x10111010, 0x11101110, 0x11111110, 0x10101010, 0x10111010, 0x11101110, 0x11111110,
    0x10101010, 0x10111010, 0x11101110, 0x11111110, 0x10101010, 0x10111010, 0x11101110, 0x11111110,
    0x11111111, 0x21112111, 0x21212121, 0x22212221, 0x22222222, 0x42224222, 0x42424242, 0x44424442,
    0x44444444, 0x84448444, 0x84848484, 0x88848884, 0x88888888, 0x88888888, 0x88888888, 0x88888888
};
static const uint8_t s_detune_adjustment[32][4] = {
    {0,0,1,2},{0,0,1,2},{0,0,1,2},{0,0,1,2},{0,1,2,2},{0,1,2,3},{0,1,2,3},{0,1,2,3},
    {0,1,2,4},{0,1,3,4},{0,1,3,4},{0,1,3,5},{0,2,4,5},{0,2,4,6},{0,2,4,6},{0,2,5,7},
    {0,2,5,8},{0,3,6,8},{0,3,6,9},{0,3,7,10},{0,4,8,11},{0,4,8,12},{0,4,9,13},{0,5,10,14},
    {0,5,11,16},{0,6,12,17},{0,6,13,19},{0,7,14,20},{0,8,16,22},{0,8,16,22},{0,8,16,22},{0,8,16,22}
};
static const uint8_t s_lfo_pm_shifts[8][8] = {
    {0x77,0x77,0x77,0x77,0x77,0x77,0x77,0x77}, {0x77,0x77,0x77,0x77,0x72,0x72,0x72,0x72},
    {0x77,0x77,0x77,0x72,0x72,0x72,0x17,0x17}, {0x77,0x77,0x72,0x72,0x17,0x17,0x12,0x12},
    {0x77,0x77,0x72,0x17,0x17,0x17,0x12,0x07}, {0x77,0x77,0x17,0x12,0x07,0x07,0x02,0x01},
    {0x77,0x77,0x17,0x12,0x07,0x07,0x02,0x01}, {0x77,0x77,0x17,0x12,0x07,0x07,0x02,0x01}
};
#define ALG(op2in, op3in, op4in, op1out, op2out, op3out) \
    ((op2in) | ((op3in) << 1) | ((op4in) << 4) | ((op1out) << 7) | ((op2out) << 8) | ((op3out) << 9))
static const uint16_t s_algorithm_ops[8] = {
    ALG(1,2,3, 0,0,0), ALG(0,5,3, 0,0,0), ALG(0,2,6, 0,0,0), ALG(1,0,7, 0,0,0),
    ALG(1,0,3, 0,1,0), ALG(1,1,1, 0,1,1), ALG(1,0,0, 0,1,1), ALG(0,0,0, 1,1,1)
};
static uint16_t s_waveform[0x400];
static int tables_ready;

static inline int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline uint32_t abs_sin_attenuation(uint32_t input) {
    if (BF(input, 8, 1)) input = ~input;
    return s_sin_table[input & 0xff];
}
static inline uint32_t attenuation_to_volume(uint32_t input) { return s_power_table[input & 0xff] >> (input >> 8); }
static inline uint32_t attenuation_increment(uint32_t rate, uint32_t index) { return BF(s_increment_table[rate], 4 * index, 4); }
static inline int32_t detune_adjustment(uint32_t detune, uint32_t keycode) {
    int32_t r = s_detune_adjustment[keycode][detune & 3];
    return BF(detune, 2, 1) ? -r : r;
}
static inline int32_t opn_lfo_pm_phase_adjustment(uint32_t fnum_bits, uint32_t pm_sens, int32_t lfo_raw_pm) {
    int32_t abs_pm = lfo_raw_pm < 0 ? -lfo_raw_pm : lfo_raw_pm;
    uint32_t shifts = s_lfo_pm_shifts[pm_sens][BF(abs_pm, 0, 3)];
    int32_t adjust = (int32_t)((fnum_bits >> BF(shifts, 0, 4)) + (fnum_bits >> BF(shifts, 4, 4)));
    if (pm_sens > 5) adjust <<= pm_sens - 5;
    adjust >>= 2;
    return lfo_raw_pm < 0 ? -adjust : adjust;
}
static inline uint32_t effective_rate(uint32_t rawrate, uint32_t ksr) {
    return rawrate == 0 ? 0 : (rawrate + ksr < 63 ? rawrate + ksr : 63);
}

/* ---- OPNA registers (ymfm_opn.cpp/.h) ---- */
static inline uint32_t ch_block_freq(ym2610_t *y, uint32_t c) { return (BF(R(0xa4 + c), 0, 6) << 8) | R(0xa0 + c); }

static int32_t clock_noise_and_lfo(ym2610_t *y) {
    if (!BF(R(0x22), 3, 1)) { y->lfo_counter = 0; y->lfo_am = 0x3f; return 0; }
    static const uint8_t lfo_max_count[8] = { 109, 78, 72, 68, 63, 45, 9, 6 };
    uint32_t subcount = (uint8_t)(y->lfo_counter++);
    if (subcount >= lfo_max_count[BF(R(0x22), 0, 3)]) y->lfo_counter += 0x101 - subcount;
    y->lfo_am = BF(y->lfo_counter, 8, 6);
    if (BF(y->lfo_counter, 8 + 6, 1) == 0) y->lfo_am ^= 0x3f;
    int32_t pm = BF(y->lfo_counter, 10, 3);
    if (BF(y->lfo_counter, 10 + 3, 1)) pm ^= 7;
    return BF(y->lfo_counter, 10 + 4, 1) ? -pm : pm;
}
static inline uint32_t lfo_am_offset(ym2610_t *y, uint32_t c) {
    uint32_t am_shift = (1u << (BF(R(0xb4 + c), 4, 2) ^ 3)) - 1;
    return ((uint32_t)y->lfo_am << 1) >> am_shift;
}
static uint32_t compute_phase_step(ym2610_t *y, uint32_t c, const ym_op_t *o, int32_t lfo_raw_pm) {
    uint32_t fnum = BF(o->block_freq, 0, 11) << 1;
    uint32_t pm_sens = BF(R(0xb4 + c), 0, 3);
    if (pm_sens != 0) {
        fnum += opn_lfo_pm_phase_adjustment(BF(o->block_freq, 4, 7), pm_sens, lfo_raw_pm);
        fnum &= 0xfff;
    }
    uint32_t block = BF(o->block_freq, 11, 3);
    uint32_t step = (fnum << block) >> 2;
    step += o->detune;
    step &= 0x1ffff;
    return (step * o->multiple) >> 1;
}
static void cache_operator_data(ym2610_t *y, uint32_t c, ym_op_t *o) {
    uint32_t op = o->opoffs;
    uint32_t block_freq = o->block_freq = ch_block_freq(y, c);
    if (BF(R(0x27), 6, 2) != 0 && c == 2) {
        if (op == 2) block_freq = o->block_freq = (BF(R(0xad), 0, 6) << 8) | R(0xa9);
        else if (op == 10) block_freq = o->block_freq = (BF(R(0xae), 0, 6) << 8) | R(0xaa);
        else if (op == 6) block_freq = o->block_freq = (BF(R(0xac), 0, 6) << 8) | R(0xa8);
    }
    uint32_t keycode = BF(block_freq, 10, 4) << 1;
    keycode |= BF(0xfe80, BF(block_freq, 7, 4), 1);
    o->detune = detune_adjustment(BF(R(0x30 + op), 4, 3), keycode);
    o->multiple = BF(R(0x30 + op), 0, 4) * 2;
    if (o->multiple == 0) o->multiple = 1;
    if (BF(R(0x22), 3, 1) == 0 || BF(R(0xb4 + c), 0, 3) == 0) o->phase_step = compute_phase_step(y, c, o, 0);
    else o->phase_step = PHASE_STEP_DYNAMIC;
    o->total_level = BF(R(0x40 + op), 0, 7) << 3;
    o->eg_sustain = BF(R(0x80 + op), 4, 4);
    o->eg_sustain |= (o->eg_sustain + 1) & 0x10;
    o->eg_sustain <<= 5;
    uint32_t ksrval = keycode >> (BF(R(0x50 + op), 6, 2) ^ 3);
    o->eg_rate[EG_ATTACK] = effective_rate(BF(R(0x50 + op), 0, 5) * 2, ksrval);
    o->eg_rate[EG_DECAY] = effective_rate(BF(R(0x60 + op), 0, 5) * 2, ksrval);
    o->eg_rate[EG_SUSTAIN] = effective_rate(BF(R(0x70 + op), 0, 5) * 2, ksrval);
    o->eg_rate[EG_RELEASE] = effective_rate(BF(R(0x80 + op), 0, 4) * 4 + 2, ksrval);
}

/* ---- FM operator (ymfm_fm.ipp) ---- */
static void start_attack(ym2610_t *y, ym_op_t *o, int is_restart) {
    if (o->env_state == EG_ATTACK) return;
    o->env_state = EG_ATTACK;
    if (!is_restart) o->ssg_inv = BF(R(0x90 + o->opoffs), 3, 1) & BF(R(0x90 + o->opoffs), 2, 1);
    if (!is_restart) o->phase = 0;
    if (o->eg_rate[EG_ATTACK] >= 62) o->env_att = 0;
}
static void start_release(ym_op_t *o) {
    if (o->env_state >= EG_RELEASE) return;
    o->env_state = EG_RELEASE;
    if (o->ssg_inv) { o->env_att = (0x200 - o->env_att) & 0x3ff; o->ssg_inv = 0; }
}
static void clock_keystate(ym2610_t *y, ym_op_t *o, uint32_t keystate) {
    if ((keystate ^ o->key_state) != 0) {
        o->key_state = keystate;
        if (keystate != 0) start_attack(y, o, 0);
        else start_release(o);
    }
}
static int op_prepare(ym2610_t *y, uint32_t c, ym_op_t *o) {
    cache_operator_data(y, c, o);
    clock_keystate(y, o, o->keyon_live != 0);
    o->keyon_live &= ~(1 << 2);
    return o->env_state != EG_RELEASE || o->env_att < EG_QUIET;
}
static void clock_ssg_eg_state(ym2610_t *y, ym_op_t *o) {
    if (!BF(o->env_att, 9, 1)) return;
    uint32_t mode = BF(R(0x90 + o->opoffs), 0, 3);
    if (BF(mode, 0, 1)) {
        o->ssg_inv = BF(mode, 2, 1) ^ BF(mode, 1, 1);
        if (o->env_state != EG_ATTACK) o->env_att = o->ssg_inv ? 0x200 : 0x3ff;
    } else {
        o->ssg_inv ^= BF(mode, 1, 1);
        if (o->env_state == EG_DECAY || o->env_state == EG_SUSTAIN) start_attack(y, o, 1);
        if (BF(mode, 1, 1) == 0) o->phase = 0;
    }
    if (o->env_state == EG_RELEASE) o->env_att = 0x3ff;
}
static void clock_envelope(ym2610_t *y, ym_op_t *o, uint32_t env_counter) {
    if (o->env_state == EG_ATTACK && o->env_att == 0) o->env_state = EG_DECAY;
    if (o->env_state == EG_DECAY && o->env_att >= o->eg_sustain) o->env_state = EG_SUSTAIN;
    uint32_t rate = o->eg_rate[o->env_state];
    uint32_t rate_shift = rate >> 2;
    env_counter <<= rate_shift;
    if (BF(env_counter, 0, 11) != 0) return;
    uint32_t relevant = BF(env_counter, rate_shift <= 11 ? 11 : rate_shift, 3);
    uint32_t inc = attenuation_increment(rate, relevant);
    if (o->env_state == EG_ATTACK) {
        if (rate < 62) o->env_att += (~(uint32_t)o->env_att * inc) >> 4;
    } else {
        if (!BF(R(0x90 + o->opoffs), 3, 1)) o->env_att += inc;
        else if (o->env_att < 0x200) o->env_att += 4 * inc;
        if (o->env_att >= 0x400) o->env_att = 0x3ff;
    }
}
/* An operator in release at full attenuation, without SSG-EG, stays there:
 * clock_envelope only re-clamps env_att to 0x3ff and the output is 0. Its
 * phase is read nowhere until start_attack() from release sets it to 0
 * (key on; the SSG-EG restart needs SSG-EG on and decay/sustain), so
 * op_clock() can skip it. */
static inline int op_parked(ym2610_t *y, const ym_op_t *o) {
    return o->env_state == EG_RELEASE && o->env_att == 0x3ff && !o->ssg_inv && !BF(R(0x90 + o->opoffs), 3, 1);
}
static inline void op_clock(ym2610_t *y, uint32_t c, ym_op_t *o, uint32_t env_counter, int32_t lfo_raw_pm) {
    if (op_parked(y, o)) return;
    if (BF(R(0x90 + o->opoffs), 3, 1)) clock_ssg_eg_state(y, o);
    else o->ssg_inv = 0;
    if (BF(env_counter, 0, 2) == 0) clock_envelope(y, o, env_counter >> 2);
    uint32_t step = o->phase_step;
    if (step == PHASE_STEP_DYNAMIC) step = compute_phase_step(y, c, o, lfo_raw_pm);
    o->phase += step;
}
static inline int32_t compute_volume(ym2610_t *y, const ym_op_t *o, uint32_t phase, uint32_t am_offset) {
    if (o->env_att > EG_QUIET) return 0;
    uint32_t sin_att = s_waveform[phase & 0x3ff];
    uint32_t env = o->env_att;
    if (o->ssg_inv) env = (0x200 - env) & 0x3ff;
    if (BF(R(0x60 + o->opoffs), 7, 1)) env += am_offset;
    env += o->total_level;
    if (env > 0x3ff) env = 0x3ff;
    int32_t result = (int32_t)attenuation_to_volume((sin_att & 0x7fff) + (env << 2));
    return BF(sin_att, 15, 1) ? -result : result;
}

/* ---- FM channel / engine ---- */
static void output_4op(ym2610_t *y, ym_ch_t *ch, int32_t out[2]) {
    uint32_t c = ch->choffs;
    uint32_t am_offset = lfo_am_offset(y, c);
    int32_t opmod = 0;
    uint32_t feedback = BF(R(0xb0 + c), 3, 3);
    if (feedback != 0) opmod = (ch->fb[0] + ch->fb[1]) >> (10 - feedback);
    int32_t op1value = compute_volume(y, ch->op[0], (ch->op[0]->phase >> 10) + opmod, am_offset);
    ch->fb_in = (int16_t)op1value;
    if (BF(R(0xb4 + c), 6, 2) == 0) return;
    uint32_t alg = s_algorithm_ops[BF(R(0xb0 + c), 0, 3)];
    int16_t opout[8];
    opout[0] = 0;
    opout[1] = (int16_t)op1value;
    opmod = opout[BF(alg, 0, 1)] >> 1;
    opout[2] = (int16_t)compute_volume(y, ch->op[1], (ch->op[1]->phase >> 10) + opmod, am_offset);
    opout[5] = opout[1] + opout[2];
    opmod = opout[BF(alg, 1, 3)] >> 1;
    opout[3] = (int16_t)compute_volume(y, ch->op[2], (ch->op[2]->phase >> 10) + opmod, am_offset);
    opout[6] = opout[1] + opout[3];
    opout[7] = opout[2] + opout[3];
    opmod = opout[BF(alg, 4, 3)] >> 1;
    int32_t result = compute_volume(y, ch->op[3], (ch->op[3]->phase >> 10) + opmod, am_offset);
    result >>= 1;
    if (BF(alg, 7, 1)) result = clampi(result + (opout[1] >> 1), -32768, 32767);
    if (BF(alg, 8, 1)) result = clampi(result + (opout[2] >> 1), -32768, 32767);
    if (BF(alg, 9, 1)) result = clampi(result + (opout[3] >> 1), -32768, 32767);
    if (BF(R(0xb4 + c), 7, 1)) out[0] += result;
    if (BF(R(0xb4 + c), 6, 1)) out[1] += result;
}
static uint32_t fm_clock(ym2610_t *y) {
    y->total_clocks++;
    if (y->modified != 0 || y->prepare_count++ >= 4096) {
        y->active = 0;
        for (uint32_t n = 0; n < 6; n++)
            if (BF(FM_MASK, n, 1)) {
                ym_ch_t *ch = &y->ch[n]; int any = 0;
                for (int k = 0; k < 4; k++) any |= op_prepare(y, ch->choffs, ch->op[k]);
                if (any) y->active |= 1u << n;
            }
        y->modified = y->prepare_count = 0;
    }
    if (BF(++y->env_counter, 0, 2) == 3) y->env_counter += 4 - 3;
    int32_t lfo_raw_pm = clock_noise_and_lfo(y);
    for (uint32_t n = 0; n < 6; n++)
        if (BF(FM_MASK, n, 1)) {
            ym_ch_t *ch = &y->ch[n];
            ch->fb[0] = ch->fb[1];
            ch->fb[1] = ch->fb_in;
            for (int k = 0; k < 4; k++) op_clock(y, ch->choffs, ch->op[k], y->env_counter, lfo_raw_pm);
        }
    return y->env_counter;
}
/* ---- timers, status, IRQ (fm_engine_base, ymfm_fm.ipp; ym_generic_device,
 * ymfm_mame.h: timers set with attotime::from_ticks(clocks, clock()), so in
 * input clocks; the IRQ check runs at once outside CPU execution) ---- */
enum { ST_TIMERA = 0x01, ST_TIMERB = 0x02, ST_BUSY = 0x80 };
static void check_interrupts(ym2610_t *y) {
    /* STATUS_IRQ is 0 on OPN; irq_mask = TIMERA | TIMERB; status_mask 0 */
    y->irq = (y->status & (ST_TIMERA | ST_TIMERB)) != 0;
}
static void set_reset_status(ym2610_t *y, uint8_t set, uint8_t reset) {
    y->status = (uint8_t)((y->status | set) & ~(reset | ST_BUSY));
    check_interrupts(y);
}
static void update_timer(ym2610_t *y, uint32_t tnum, uint32_t enable, int32_t delta_clocks) {
    if (enable && !y->t_running[tnum]) {
        uint32_t period = tnum == 0 ? 1024 - ((R(0x24) << 2) | BF(R(0x25), 0, 2)) : 16 * (256 - R(0x26));
        period += (uint32_t)delta_clocks;
        y->t_expire[tnum] = y->now + (uint64_t)(int32_t)(period * 24 * 6);   /* OPERATORS * prescale */
        y->t_running[tnum] = 1; y->t_gen++;
    } else if (!enable) {
        y->t_expire[tnum] = YM_NEVER;
        y->t_running[tnum] = 0; y->t_gen++;
    }
}
void ym2610_timer_expired(ym2610_t *y, uint32_t tnum) {
    if (tnum == 0 && BF(R(0x27), 2, 1)) set_reset_status(y, ST_TIMERA, 0);
    else if (tnum == 1 && BF(R(0x27), 3, 1)) set_reset_status(y, ST_TIMERB, 0);
    if (tnum == 0 && BF(R(0x27), 6, 2) == 2) {   /* CSM: channel 2 (CSM_TRIGGER_MASK) */
        for (int k = 0; k < 4; k++) {
            ym_op_t *o = y->ch[2].op[k];
            o->keyon_live = (uint8_t)((o->keyon_live & ~(1 << 2)) | ((k == 0) << 2));
        }
        y->modified |= 1 << 2;
    }
    y->t_running[tnum] = 0;
    update_timer(y, tnum, 1, 0);
}
static void engine_mode_write(ym2610_t *y, uint8_t data) {
    y->modified = 0x3f;
    R(0x27) = data;
    /* irq_reset() is OPL only */
    uint8_t reset_mask = 0;
    if (BF(data, 5, 1)) reset_mask |= ST_TIMERB;
    if (BF(data, 4, 1)) reset_mask |= ST_TIMERA;
    set_reset_status(y, 0, reset_mask);
    update_timer(y, 1, BF(data, 1, 1), -(int32_t)(y->total_clocks & 15));
    update_timer(y, 0, BF(data, 0, 1), 0);
}
uint64_t ym2610_samples_due(uint64_t t) {
    /* stream_buffer::time_to_buffer_index(end, round_up = true): within each
     * second, sample k starts at k * m_sample_attos, which stream_buffer
     * rounds up: (ATTOSECONDS_PER_SECOND + rate - 1) / rate */
    const uint64_t rate = 8000000 / YM2610_RATE_DIV;          /* u32 division: 55555 */
    const uint64_t P = (1000000000000000000ull + rate - 1) / rate;   /* attoseconds per sample */
    uint64_t sec = t / 8000000, atto = (t % 8000000) * 125000000000ull;
    uint64_t k = (atto + P - 1) / P;
    if (k >= rate) { sec++; k -= rate; }
    return sec * rate + k;
}
uint8_t ym2610_read(ym2610_t *y, uint32_t offset) {
    switch (offset & 3) {
    case 0: return y->status & (ST_TIMERA | ST_TIMERB);       /* no busy on the YM2610 in ymfm */
    case 1:
        if (y->address < 0x0e) return y->ssg_regs[y->address & 0x0f];
        if (y->address < 0x10) return 0xff;
        return y->address == 0xff ? 1 : 0;
    case 2: return y->eos & y->flag_mask;
    default: return 0;   /* ADPCM-B data read: not used by the driver */
    }
}
static inline void update_eos(ym2610_t *y, uint32_t a_eos) {
    y->eos |= (uint8_t)a_eos;
    uint8_t live = (y->b_status & 1) ? 0x40 : 0x00;   /* STATUS_EOS */
    if ((live ^ y->eos) & 0x40) y->eos = (uint8_t)((y->eos & ~0xc0) | live | (live << 1));
}

static void fm_write(ym2610_t *y, uint32_t index, uint8_t data) {
    if (index == 0x27) {   /* REG_MODE: ymfm_sync_mode_write -> engine_mode_write */
        engine_mode_write(y, data);
        return;
    }
    y->modified = 0x3f;
    if ((index & 0xf0) == 0xa0) {
        if (BF(index, 0, 2) == 3) return;
        uint32_t latch = 0xb8 | BF(index, 3, 1) | (index & 0x100);
        if (BF(index, 2, 1)) R(latch) = data | 0x80;
        else if (BF(R(latch), 7, 1)) { R(index) = data; R(index | 4) = R(latch) & 0x3f; R(latch) = 0; }
        return;
    } else if ((index & 0xf8) == 0xb8) return;
    R(index) = data;
    if (index == 0x28) {
        uint32_t channel = BF(data, 0, 2);
        if (channel == 3) return;
        channel += BF(data, 2, 1) * 3;
        uint32_t opmask = BF(data, 4, 4);
        for (int k = 0; k < 4; k++) {
            ym_op_t *o = y->ch[channel].op[k];
            o->keyon_live = (o->keyon_live & ~1) | BF(opmask, k, 1);
        }
    }
}

/* ---- SSG (ymfm_ssg.cpp) with the closed-form skip ---- */
static inline uint32_t ssg_tone_period(ym2610_t *y, int c) { return y->ssg_regs[2 * c] | (BF(y->ssg_regs[2 * c + 1], 0, 4) << 8); }
static inline int ssg_silent(ym2610_t *y) {
    for (int c = 0; c < 3; c++) if (y->ssg_regs[8 + c] & 0x1f) return 0;   /* amplitude or envelope enable */
    return 1;
}
static const int16_t s_amplitudes[32] = {
    0, 32, 78, 141, 178, 222, 262, 306, 369, 441, 509, 585, 701, 836, 965, 1112,
    1334, 1595, 1853, 2146, 2576, 3081, 3576, 4135, 5000, 6006, 7023, 8155, 9963, 11976, 14132, 16382
};
static inline int ssg_env_hold_cond(ym2610_t *y) {
    uint8_t r = y->ssg_regs[0x0d];
    return BF(r, 0, 1) | (BF(r, 3, 1) ^ 1);
}
static void ssg_output(ym2610_t *y, int32_t out[3]) {
    uint8_t r = y->ssg_regs[0x0d];
    uint32_t env_vol;
    if (ssg_env_hold_cond(y) && y->env_state >= 32) {
        y->env_state = 32;
        env_vol = ((BF(r, 2, 1) ^ BF(r, 1, 1)) & BF(r, 3, 1)) ? 31 : 0;
    } else {
        uint32_t attack = BF(r, 2, 1);
        if (BF(r, 1, 1)) attack ^= BF(y->env_state, 5, 1);
        env_vol = (y->env_state & 31) ^ (attack ? 0 : 31);
    }
    for (int c = 0; c < 3; c++) {
        uint32_t noise_on = BF(y->ssg_regs[7], 3 + c, 1) | y->noise_state;
        uint32_t tone_on = BF(y->ssg_regs[7], c, 1) | y->tone_state[c];
        uint32_t vol;
        if ((noise_on & tone_on) == 0) vol = 0;   /* noise_state: ymfm ORs the whole state, as here */
        else if (BF(y->ssg_regs[8 + c], 4, 1)) vol = env_vol;
        else { vol = BF(y->ssg_regs[8 + c], 0, 4) * 2; if (vol != 0) vol |= 1; }
        out[c] = s_amplitudes[vol];
    }
}
/* n clocks of a counter that resets after reaching period q (>= 1); returns the number of resets */
static inline uint32_t advance_counter(uint32_t *count, uint32_t q, uint32_t n) {
    uint32_t t1 = (*count + 1 >= q) ? 1 : q - *count;
    if (n < t1) { *count += n; return 0; }
    n -= t1;
    *count = n % q;
    return 1 + n / q;
}
/* n clocks of one counter in closed form, as ssg_clock_m() n times (and, for
 * the envelope, the clamp ssg_output() applies after each clock) */
/* k steps of the noise LFSR at once. A step (ssg_clock_m) is linear over
 * GF(2) on the 17-bit state, so k steps are the step matrix to the power k:
 * noise_jump[j] holds the columns of its 2^j-th power. The register is
 * maximal: from 1 (its reset value) it returns to 1 after 131071 steps and
 * meets every nonzero state on the way (checked by iteration), so k counts
 * modulo 131071. */
#define NOISE_PERIOD 131071u
static uint32_t noise_jump[17][17];
static inline uint32_t noise_step(uint32_t s) { return (s ^ ((BF(s, 0, 1) ^ BF(s, 3, 1)) << 17)) >> 1; }
static uint32_t noise_apply(const uint32_t *m, uint32_t s) {
    uint32_t r = 0;
    for (int i = 0; s; i++, s >>= 1) if (s & 1) r ^= m[i];
    return r;
}
static void noise_jump_init(void) {
    if (noise_jump[0][0]) return;
    for (int i = 0; i < 17; i++) noise_jump[0][i] = noise_step(1u << i);
    for (int j = 1; j < 17; j++)
        for (int i = 0; i < 17; i++) noise_jump[j][i] = noise_apply(noise_jump[j - 1], noise_jump[j - 1][i]);
}
static void ssg_adv_noise(ym2610_t *y, uint32_t n) {
    /* steps when count >= 2*period and count != 1 */
    uint32_t np = BF(y->ssg_regs[6], 0, 5), q = 2 * np < 2 ? 2 : 2 * np;
    uint32_t k = advance_counter(&y->noise_count, q, n) % NOISE_PERIOD;
    for (int j = 0; k; j++, k >>= 1) if (k & 1) y->noise_state = noise_apply(noise_jump[j], y->noise_state);
}
static void ssg_adv_env(ym2610_t *y, uint32_t n) {
    uint32_t p = y->ssg_regs[0x0b] | (y->ssg_regs[0x0c] << 8);
    uint32_t k = advance_counter(&y->env_count, p ? p : 1, n);
    if (ssg_env_hold_cond(y)) {
        if (y->env_state >= 32) { if (k) y->env_state = 32; }   /* clamped after every clock */
        else y->env_state = (y->env_state + k >= 32) ? 32 : y->env_state + k;
        /* already >= 32 with k == 0: the clamp still runs at each output */
        if (y->env_state > 32) y->env_state = 32;
    } else y->env_state += k;
}
/* apply the pending silent clocks exactly: the counters as ssg_clock_m() n
 * times, and the envelope clamp ssg_output() applies after each clock */
static void ssg_catch_up(ym2610_t *y) {
    uint32_t n = y->ssg_pending;
    if (!n) return;
    y->ssg_pending = 0;
    for (int c = 0; c < 3; c++) {
        uint32_t p = ssg_tone_period(y, c);
        uint32_t k = advance_counter(&y->tone_count[c], p ? p : 1, n);
        y->tone_state[c] ^= k & 1;
    }
    ssg_adv_noise(y, n);
    ssg_adv_env(y, n);
    y->ssg_last[0] = y->ssg_last[1] = y->ssg_last[2] = 0;
}
/* the lazy counters, before a register write changes what they depend on */
static void ssg_flush_lazy(ym2610_t *y) {
    if (y->ssg_lazy_noise) { ssg_adv_noise(y, y->ssg_lazy_noise); y->ssg_lazy_noise = 0; }
    if (y->ssg_lazy_env) { ssg_adv_env(y, y->ssg_lazy_env); y->ssg_lazy_env = 0; }
}
/* which of noise (1) and envelope (2) cannot change the output until the
 * next register write: the noise when every channel's mixer bit has it off
 * (noise_on = 1), the envelope when no channel takes its volume from it or
 * when it is held at 32 (ssg_output: env_state stays 32, the volume fixed) */
static inline uint32_t ssg_lazy_mask(ym2610_t *y) {
    uint32_t m = (y->ssg_regs[7] & 0x38) == 0x38;
    if (!((y->ssg_regs[8] | y->ssg_regs[9] | y->ssg_regs[10]) & 0x10) ||
        (ssg_env_hold_cond(y) && y->env_state >= 32)) m |= 2;
    return m;
}
static void ssg_clock_m(ym2610_t *y, uint32_t lazy) {
    for (int c = 0; c < 3; c++) {
        y->tone_count[c]++;
        if (y->tone_count[c] >= ssg_tone_period(y, c)) { y->tone_state[c] ^= 1; y->tone_count[c] = 0; }
    }
    if (!(lazy & 1)) {
        y->noise_count++;
        if ((y->noise_count >> 1) >= BF(y->ssg_regs[6], 0, 5) && y->noise_count != 1) {
            y->noise_state ^= (BF(y->noise_state, 0, 1) ^ BF(y->noise_state, 3, 1)) << 17;
            y->noise_state >>= 1;
            y->noise_count = 0;
        }
    }
    if (!(lazy & 2)) {
        y->env_count++;
        if (y->env_count >= (uint32_t)(y->ssg_regs[0x0b] | (y->ssg_regs[0x0c] << 8))) { y->env_state++; y->env_count = 0; }
    }
}
/* clocks that reset no counter from here (ssg_clock: a tone counter resets
 * when its new value reaches the period, the noise one at 2 * period and
 * not at 1 (period 0: every other clock), the envelope one at its period) */
static inline uint32_t ssg_free_one(uint32_t count, uint32_t q) { return count + 1 >= q ? 0 : q - count - 1; }
static inline uint32_t ssg_free_clocks(ym2610_t *y, uint32_t lazy) {
    uint32_t np = BF(y->ssg_regs[6], 0, 5), f = ~0u;
    if (!(lazy & 1)) f = np ? ssg_free_one(y->noise_count, 2 * np) : 0;
    for (int c = 0; c < 3; c++) { uint32_t g = ssg_free_one(y->tone_count[c], ssg_tone_period(y, c)); if (g < f) f = g; }
    if (!(lazy & 2)) { uint32_t g = ssg_free_one(y->env_count, y->ssg_regs[0x0b] | (y->ssg_regs[0x0c] << 8)); if (g < f) f = g; }
    return f;
}
static int32_t ssg_resample_2_9(ym2610_t *y) {
    int32_t s0 = 0, s1 = 0, s2 = 0;
    if (BF(y->ssg_sampindex, 0, 1)) { s0 += y->ssg_last[0]; s1 += y->ssg_last[1]; s2 += y->ssg_last[2]; }
    uint32_t clocks = BF(y->ssg_sampindex, 0, 1) ? 4 : 5;
    if (ssg_silent(y)) {
        /* every clock would output 0 on the three channels */
        y->ssg_pending += clocks;
        y->ssg_last[0] = y->ssg_last[1] = y->ssg_last[2] = 0;
    } else {
        ssg_catch_up(y);
        /* a lazy counter takes this sample's clocks later, in closed form */
        uint32_t lazy = ssg_lazy_mask(y);
        if (lazy & 1) y->ssg_lazy_noise += clocks;
        if (lazy & 2) y->ssg_lazy_env += clocks;
        /* the clocks between counter resets leave the tone, noise and
         * envelope states as they are, so they output the same values
         * (computed once; ssg_output's envelope clamp is idempotent): such a
         * run of L clocks adds its output times its weights (2 per clock,
         * 1 for the fifth); a resetting clock goes through ssg_clock_m */
        for (uint32_t k = 0; k < clocks; ) {
            uint32_t L = ssg_free_clocks(y, lazy), left = clocks - k;
            if (L > left) L = left;
            if (L) {
                for (int c = 0; c < 3; c++) y->tone_count[c] += L;
                if (!(lazy & 1)) y->noise_count += L;
                if (!(lazy & 2)) y->env_count += L;
                ssg_output(y, y->ssg_last);
                int32_t w = 2 * (int32_t)L - (k + L > 4);
                s0 += y->ssg_last[0] * w; s1 += y->ssg_last[1] * w; s2 += y->ssg_last[2] * w;
                k += L;
                if (k == clocks) break;
            }
            ssg_clock_m(y, lazy);
            ssg_output(y, y->ssg_last);
            int32_t scale = k < 4 ? 2 : 1;
            s0 += y->ssg_last[0] * scale; s1 += y->ssg_last[1] * scale; s2 += y->ssg_last[2] * scale;
            k++;
        }
    }
    y->ssg_sampindex++;
    return (s0 + s1 + s2) * 2 / (3 * 9);
}
static void ssg_write(ym2610_t *y, uint32_t reg, uint8_t data) {
    ssg_catch_up(y);
    ssg_flush_lazy(y);
    y->ssg_regs[reg] = data;
    if (reg == 0x0d) y->env_state = 0;
}

/* ---- ADPCM-A (ymfm_adpcm.cpp), address shift 8 ---- */
static const uint16_t s_steps_a[49] = {
    16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
    118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552
};
static const int8_t s_step_inc_a[8] = { -1, -1, -1, -1, 2, 5, 7, 9 };
static int16_t a_delta[49][16];
static uint8_t a_next[49][16];
static uint32_t a_tab[49 * 16];   /* the block path's a_delta / a_next */
/* ---- ADPCM on the RSP: the records (ym_arec_t, ym2610.h) ---- */
static void arec_b(ym2610_t *y, uint32_t reset);
static void arec_avol(ym2610_t *y, int c) {   /* event: channel c's output parameters, as adpcma_value takes them */
    ym_arec_t *r = y->arec; uint16_t *e = &r->ev[r->hdr[3]];
    uint8_t lp = y->a_regs[c + 0x08];
    int vol = (int)(BF(lp, 0, 5) ^ 0x1f) + (int)(BF(y->a_regs[0x01], 0, 6) ^ 0x3f);
    e[0] = (uint16_t)y->arec_i; e[1] = (uint16_t)(0x200 | c);
    e[2] = (uint16_t)(vol >= 63 ? 0 : 15 - (vol & 7));
    e[3] = (uint16_t)((4 + 1 + (vol >> 3)) | BF(lp, 7, 1) << 8 | BF(lp, 6, 1) << 9);
    r->hdr[3] += 4;
}
/* the batch's first record: the snapshot of the output parameters (the decoders stay on the RSP) */
static inline void arec_begin(ym2610_t *y) {
    if (y->arec->hdr[4]) return;
    y->arec->hdr[4] = 1;
    for (int c = 0; c < 6; c++) arec_avol(y, c);
    arec_b(y, 0);
}
static void adpcma_write(ym2610_t *y, uint32_t reg, uint8_t data) {
    y->a_regs[reg] = data;
    uint32_t keyon = 0;
    if (reg == 0x00)
        for (int c = 0; c < 6; c++)
            if (BF(data, c, 1)) {
                ym_adpcma_ch_t *a = &y->a[c];
                a->playing = BF(~(uint32_t)data, 7, 1);
                if (a->playing) {
                    a->addr = (uint32_t)(y->a_regs[c + 0x10] | (y->a_regs[c + 0x18] << 8)) << 8;
                    a->nibble = a->byte = 0; a->acc = 0; a->step = 0;
                    keyon |= 1u << c;
                }
            }
    if (y->arec) {
        arec_begin(y);
        if (keyon) {
            ym_arec_t *r = y->arec; uint16_t *e = &r->ev[r->hdr[3]];
            e[0] = (uint16_t)y->arec_i; e[1] = (uint16_t)(0x100 | keyon); r->hdr[3] += 2;
        }
        if (reg == 0x01) for (int c = 0; c < 6; c++) arec_avol(y, c);
        else if (reg >= 0x08 && reg < 0x0e) arec_avol(y, (int)reg - 0x08);
    }
}
/* one ADPCM-A clock of every channel without the decoding (adpcma_clock_ch's addresses, nibble, playing and EOS):
 * the clock's record word; *eos gets the EOS bits */
static uint32_t arec_aclk_word(ym2610_t *y, uint32_t *eos) {
    uint32_t w = 0;
    for (int c = 0; c < 6; c++) {
        ym_adpcma_ch_t *a = &y->a[c];
        if (!a->playing) { w |= 1u << (24 + c); continue; }
        uint32_t d;
        if (a->nibble == 0) {
            uint32_t end = (uint32_t)((y->a_regs[c + 0x20] | (y->a_regs[c + 0x28] << 8)) + 1) << 8;
            if (((a->addr ^ end) & 0xfffff) == 0) { a->playing = 0; w |= 1u << (24 + c); *eos |= 1u << c; continue; }
            a->byte = y->read(a->addr++);
            d = a->byte >> 4; a->nibble = 1;
        } else { d = a->byte & 0xf; a->nibble = 0; }
        w |= d << (4 * c);
    }
    return w;
}
static inline void arec_put_aclk(ym2610_t *y, uint32_t idx, uint32_t w) {
    ym_arec_t *r = y->arec;
    if (r->hdr[0] == 0) r->hdr[1] = (uint16_t)idx;
    r->aclk[r->hdr[0]++] = w;
}
/* one channel's clock; returns its EOS bit */
static inline uint32_t adpcma_clock_ch(ym2610_t *y, int c) {
    ym_adpcma_ch_t *a = &y->a[c];
    if (!a->playing) { a->acc = 0; return 0; }
    uint32_t data;
    if (a->nibble == 0) {
        uint32_t end = (uint32_t)((y->a_regs[c + 0x20] | (y->a_regs[c + 0x28] << 8)) + 1) << 8;
        if (((a->addr ^ end) & 0xfffff) == 0) { a->playing = 0; a->acc = 0; return 1u << c; }
        a->byte = y->read(a->addr++);
        data = a->byte >> 4; a->nibble = 1;
    } else { data = a->byte & 0xf; a->nibble = 0; }
    a->acc = (a->acc + a_delta[a->step][data]) & 0xfff;
    a->step = a_next[a->step][data];
    return 0;
}
static uint32_t adpcma_clock(ym2610_t *y) {
    uint32_t result = 0;
    for (int c = 0; c < 6; c++) result |= adpcma_clock_ch(y, c);
    return result;
}
/* the output of channel c for accumulator acc (0 when silent) */
static inline int32_t adpcma_value(ym2610_t *y, int c, uint32_t acc) {
    if (acc == 0) return 0;   /* value 0 (a stopped channel has acc 0) */
    uint8_t lp = y->a_regs[c + 0x08];
    int vol = (int)(BF(lp, 0, 5) ^ 0x1f) + (int)(BF(y->a_regs[0x01], 0, 6) ^ 0x3f);
    if (vol >= 63) return 0;
    int8_t mul = 15 - (vol & 7);
    uint8_t shift = 4 + 1 + (vol >> 3);
    return (int16_t)(((int16_t)(acc << 4) * mul) >> shift) & ~3;
}
static void adpcma_output(ym2610_t *y, int32_t out[2]) {
    for (int c = 0; c < 6; c++) {
        if (y->a[c].acc == 0) continue;
        int32_t value = adpcma_value(y, c, y->a[c].acc);
        uint8_t lp = y->a_regs[c + 0x08];
        if (BF(lp, 7, 1)) out[0] += value;
        if (BF(lp, 6, 1)) out[1] += value;
    }
}

/* ---- ADPCM-B (ymfm_adpcm.cpp), address shift 8 ---- */
enum { B_EOS = 1, B_BRDY = 2, B_PLAYING = 4 };
#define B_EXEC(y) BF((y)->b_regs[0], 7, 1)
#define B_REC(y) BF((y)->b_regs[0], 6, 1)
#define B_EXT(y) BF((y)->b_regs[0], 5, 1)
#define B_REP(y) BF((y)->b_regs[0], 4, 1)
static inline uint32_t b_end(ym2610_t *y) { return y->b_regs[4] | (y->b_regs[5] << 8); }
static inline uint32_t b_limit(ym2610_t *y) { return y->b_regs[0x0c] | (y->b_regs[0x0d] << 8); }
static inline int b_at_end(ym2610_t *y) { return y->b_addr == ((b_end(y) + 1) << 8) - 1; }
static inline int b_at_limit(ym2610_t *y) { return y->b_addr == ((b_limit(y) + 1) << 8) - 1; }
static void b_reset(ym2610_t *y) {
    y->b_status = B_BRDY; y->b_nibble = y->b_byte = y->b_dummy = y->b_pos = y->b_addr = 0;
    y->b_acc = y->b_prev = 0; y->b_step = 127;
}
static void b_load_start(ym2610_t *y) {
    y->b_status = (y->b_status & ~B_EOS) | B_PLAYING;
    y->b_addr = B_EXT(y) ? ((uint32_t)(y->b_regs[2] | (y->b_regs[3] << 8)) << 8) : 0;
    y->b_nibble = y->b_byte = 0; y->b_pos = 0; y->b_acc = y->b_prev = 0; y->b_step = 127;
}
static void adpcmb_write(ym2610_t *y, uint32_t reg, uint8_t value) {
    y->b_regs[reg] = value;
    uint32_t dec_reset = 0;   /* (ADPCM on the RSP) */
    if (reg == 0x00) {
        if (B_EXEC(y)) { b_load_start(y); dec_reset = 1; }
        else y->b_status &= ~B_EOS;
        if (BF(y->b_regs[0], 0, 1)) { b_reset(y); dec_reset = 1; }
        if (B_EXT(y)) y->b_dummy = 2;
    } else if (reg == 0x08) {
        if (B_EXEC(y) && !B_REC(y) && !B_EXT(y)) y->b_status &= ~B_BRDY;
        else if (!B_EXEC(y) && B_REC(y) && B_EXT(y)) {
            /* recording to external memory: the cartridge V-ROM cannot be
             * written; ymfm's ymfm_external_write is a no-op for MAME's ROM */
            if (y->b_dummy != 0) { b_load_start(y); y->b_dummy = 0; dec_reset = 1; }
            if (b_at_end(y)) y->b_status = B_EOS | B_BRDY;
            else { y->b_addr++; y->b_status = B_BRDY; }
        }
    }
    if (y->arec) { arec_begin(y); arec_b(y, dec_reset); }
}
static inline uint32_t b_playing(ym2610_t *y) { return B_EXEC(y) && !B_REC(y) && (y->b_status & B_PLAYING); }
static void arec_b(ym2610_t *y, uint32_t reset) {   /* event: ADPCM-B's state for the RSP */
    ym_arec_t *r = y->arec; uint16_t *e = &r->ev[r->hdr[3]];
    e[0] = (uint16_t)y->arec_i; e[1] = (uint16_t)(0x300 | reset);
    e[2] = (uint16_t)y->b_pos; e[3] = (uint16_t)(y->b_regs[9] | (y->b_regs[0x0a] << 8));
    e[4] = (uint16_t)(y->b_regs[0x0b] << 7);
    e[5] = (uint16_t)(b_playing(y) | BF(y->b_regs[1], 7, 1) << 1 | BF(y->b_regs[1], 6, 1) << 2);
    r->hdr[3] += 6;
}
/* ADPCM-B's clock without the decoding, for a clock whose position passed 0x10000 (b_pos already the new one):
 * adpcmb_clock_x's addresses, nibble and status; returns the record code (ym2610.h) */
static uint32_t arec_bclk(ym2610_t *y, const uint8_t **line, uint32_t *lno) {
    if (y->b_nibble == 0 && B_EXT(y)) {
        if (line && y->read_line) {
            if (!*line || (y->b_addr >> 8) != *lno) { *lno = y->b_addr >> 8; *line = y->read_line(*lno); }
            y->b_byte = (*line)[y->b_addr & 0xff];
        } else y->b_byte = y->read(y->b_addr);
    }
    uint32_t code = (uint8_t)(y->b_byte << (4 * y->b_nibble)) >> 4;
    y->b_nibble ^= 1;
    if (y->b_nibble == 0) {
        if (B_EXT(y)) {
            if (b_at_end(y)) {
                if (B_REP(y)) { b_load_start(y); code |= 0x10; }
                else { y->b_acc = y->b_prev = 0; y->b_status = (y->b_status & ~B_PLAYING) | B_EOS; return 0x20; }
            } else if (b_at_limit(y)) y->b_addr = 0;
            else { y->b_addr++; y->b_addr &= 0xffffff; }
        } else { y->b_byte = y->b_regs[8]; y->b_status |= B_BRDY; }
    }
    return code;
}
/* one sample's ADPCM-B clock without the decoding (adpcmb_clock): its code, if any, into the record */
static inline void arec_bsample(ym2610_t *y, const uint8_t **line, uint32_t *lno) {
    if (!b_playing(y)) { y->b_status &= ~B_PLAYING; return; }
    uint32_t position = y->b_pos + (y->b_regs[9] | (y->b_regs[0x0a] << 8));
    y->b_pos = (uint16_t)position;
    if (position < 0x10000) return;
    ym_arec_t *r = y->arec;
    r->bcode[r->hdr[2]++] = (uint8_t)arec_bclk(y, line, lno);
}
/* line: NULL, the bytes through read(); else the block path's line of
 * read_line (*line, *lno: the line held, valid until another read) */
static inline void adpcmb_clock_x(ym2610_t *y, const uint8_t **line, uint32_t *lno) {
    if (!B_EXEC(y) || B_REC(y) || (y->b_status & B_PLAYING) == 0) { y->b_status &= ~B_PLAYING; return; }
    uint32_t position = y->b_pos + (y->b_regs[9] | (y->b_regs[0x0a] << 8));
    y->b_pos = (uint16_t)position;
    if (position < 0x10000) return;
    if (y->b_nibble == 0 && B_EXT(y)) {
        if (line) {
            if (!*line || (y->b_addr >> 8) != *lno) { *lno = y->b_addr >> 8; *line = y->read_line(*lno); }
            y->b_byte = (*line)[y->b_addr & 0xff];
        } else y->b_byte = y->read(y->b_addr);
    }
    uint8_t data = (uint8_t)(y->b_byte << (4 * y->b_nibble)) >> 4;
    y->b_nibble ^= 1;
    if (y->b_nibble == 0) {
        if (B_EXT(y)) {
            if (b_at_end(y)) {
                if (B_REP(y)) b_load_start(y);
                else { y->b_acc = y->b_prev = 0; y->b_status = (y->b_status & ~B_PLAYING) | B_EOS; return; }
            } else if (b_at_limit(y)) y->b_addr = 0;
            else { y->b_addr++; y->b_addr &= 0xffffff; }
        } else { y->b_byte = y->b_regs[8]; y->b_status |= B_BRDY; }
    }
    y->b_prev = y->b_acc;
    int32_t delta = (2 * (int32_t)BF(data, 0, 3) + 1) * y->b_step / 8;
    if (BF(data, 3, 1)) delta = -delta;
    y->b_acc = clampi(y->b_acc + delta, -32768, 32767);
    static const uint8_t s_step_scale[8] = { 57, 57, 57, 57, 77, 102, 128, 153 };
    y->b_step = clampi((y->b_step * s_step_scale[BF(data, 0, 3)]) / 64, 127, 24576);
}
static void adpcmb_clock(ym2610_t *y) { adpcmb_clock_x(y, NULL, NULL); }
static void adpcmb_output(ym2610_t *y, int32_t out[2]) {
    if (y->b_prev == 0 && y->b_acc == 0) return;   /* the sum below is 0 */
    int32_t result = (y->b_prev * (int32_t)((y->b_pos ^ 0xffff) + 1) + y->b_acc * (int32_t)y->b_pos) >> 16;
    result = (result * (int32_t)y->b_regs[0x0b]) >> (8 + 1);
    if (BF(y->b_regs[1], 7, 1)) out[0] += result;
    if (BF(y->b_regs[1], 6, 1)) out[1] += result;
}

/* ---- ADPCM on the RSP: the decoders in C (rsp_mix.S does the same) ---- */
static const uint8_t s_step_scale_b8[8] = { 57, 57, 57, 57, 77, 102, 128, 153 };
const uint16_t *ym2610_arec_tables(void) {
    static uint16_t t[72];
    for (int i = 0; i < 49; i++) t[i] = s_steps_a[i];
    for (int i = 0; i < 8; i++) { t[50 + i] = (uint16_t)(int16_t)s_step_inc_a[i]; t[58 + i] = s_step_scale_b8[i]; }
    return t;
}
void ym2610_arec_st_reset(ym_arec_st_t *st) {   /* ym2610_init: the channels 0, b_reset: step 127 */
    for (int c = 0; c < 6; c++) st->acc[c] = st->step[c] = 0;
    st->prev = st->bacc = 0; st->bstep = 127; st->pos = 0;
}
static const uint16_t *arec_apply(ym_arec_st_t *st, const uint16_t *e) {
    switch (e[1] >> 8) {
    case 1:
        for (int c = 0; c < 6; c++) if (BF(e[1], c, 1)) st->acc[c] = st->step[c] = 0;
        return e + 2;
    case 2: {
        int c = e[1] & 7;
        st->mul[c] = e[2]; st->shf[c] = e[3] & 0xff; st->pl[c] = BF(e[3], 8, 1); st->pr[c] = BF(e[3], 9, 1);
        return e + 4;
    }
    default:
        if (e[1] & 1) { st->prev = st->bacc = 0; st->bstep = 127; }
        st->pos = e[2]; st->rate = e[3]; st->vol7 = e[4];
        st->playing = BF(e[5], 0, 1); st->bpl = BF(e[5], 1, 1); st->bpr = BF(e[5], 2, 1);
        return e + 6;
    }
}
void ym2610_arec_run(ym_arec_st_t *st, const ym_arec_t *r, uint32_t n, int32_t (*out)[2]) {
    const uint16_t *e = r->ev, *ee = r->ev + r->hdr[3];
    uint32_t k = 0, nclk = r->hdr[0], next = r->hdr[1], b = 0;
    for (uint32_t i = 0; i < n; i++) {
        while (e < ee && e[0] == i) e = arec_apply(st, e);
        if (k < nclk && i == next) {   /* an ADPCM-A clock */
            uint32_t w = r->aclk[k++];
            next += 3;
            for (int c = 0; c < 6; c++) {
                if (BF(w, 24 + c, 1)) { st->acc[c] = 0; continue; }
                uint32_t d = BF(w, 4 * c, 4);
                int32_t delta = (2 * (int32_t)(d & 7) + 1) * s_steps_a[st->step[c]] >> 3;
                if (d & 8) delta = -delta;
                st->acc[c] = (st->acc[c] + delta) & 0xfff;
                st->step[c] = clampi(st->step[c] + s_step_inc_a[d & 7], 0, 48);
            }
        }
        if (st->playing) {   /* ADPCM-B */
            uint32_t position = st->pos + st->rate;
            st->pos = position & 0xffff;
            if (position >= 0x10000) {
                uint32_t code = r->bcode[b++];
                if (code & 0x20) { st->prev = st->bacc = 0; st->playing = 0; }
                else {
                    if (code & 0x10) { st->pos = 0; st->prev = st->bacc = 0; st->bstep = 127; }
                    uint32_t d = code & 0xf;
                    st->prev = st->bacc;
                    int32_t delta = ((2 * (int32_t)(d & 7) + 1) * st->bstep) >> 3;
                    if (d & 8) delta = -delta;
                    st->bacc = clampi(st->bacc + delta, -32768, 32767);
                    st->bstep = clampi((st->bstep * s_step_scale_b8[d & 7]) >> 6, 127, 24576);
                }
            }
        }
        int32_t l = 0, rr = 0;
        for (int c = 0; c < 6; c++) {
            if (!st->mul[c]) continue;
            int32_t v = (int16_t)(((int16_t)(st->acc[c] << 4) * st->mul[c]) >> st->shf[c]) & ~3;
            if (st->pl[c]) l += v;
            if (st->pr[c]) rr += v;
        }
        int32_t res = (st->prev * (int32_t)(0x10000 - st->pos) + st->bacc * (int32_t)st->pos) >> 16;
        res = (res * (int32_t)(st->vol7 >> 7)) >> 9;
        if (st->bpl) l += res;
        if (st->bpr) rr += res;
        out[i][0] = l; out[i][1] = rr;
    }
    while (e < ee) e = arec_apply(st, e);   /* (after the batch's last sample) */
}

/* ---- chip (ymfm_opn.cpp ym2610) ---- */
void ym2610_init(ym2610_t *y, ym2610_read_fn read) {
    noise_jump_init();
    if (!tables_ready) {
        for (uint32_t i = 0; i < 0x400; i++) s_waveform[i] = (uint16_t)(abs_sin_attenuation(i) | (BF(i, 9, 1) << 15));
        for (int i = 0; i < 49; i++)
            for (int d = 0; d < 16; d++) {
                int32_t delta = (2 * (d & 7) + 1) * s_steps_a[i] / 8;
                a_delta[i][d] = (int16_t)((d & 8) ? -delta : delta);
                int s = i + s_step_inc_a[d & 7];
                a_next[i][d] = (uint8_t)(s < 0 ? 0 : s > 48 ? 48 : s);
                a_tab[16 * i + d] = (uint32_t)(uint16_t)a_delta[i][d] | (uint32_t)(16 * a_next[i][d]) << 16;
            }
        tables_ready = 1;
    }
    uint32_t gen = y->t_gen;
    memset(y, 0, sizeof *y);
    y->read = read;
    y->t_expire[0] = y->t_expire[1] = YM_NEVER; y->t_gen = gen + 1;
    y->flag_mask = 0xbf;   /* EOS_FLAGS_MASK */
    /* fm_engine_base constructor */
    y->active = 0x3f; y->modified = 0x3f;
    static const uint8_t map[6][4] = { {0,6,3,9}, {1,7,4,10}, {2,8,5,11}, {12,18,15,21}, {13,19,16,22}, {14,20,17,23} };
    for (int n = 0; n < 24; n++) y->op[n].opoffs = (uint16_t)((n % 12) + ((n % 12) / 3) + 0x100 * (n / 12));
    for (int c = 0; c < 6; c++) {
        y->ch[c].choffs = (uint16_t)((c % 3) + 0x100 * (c / 3));
        for (int k = 0; k < 4; k++) y->ch[c].op[k] = &y->op[map[c][k]];
    }
    /* reset(): fm (regs, mode 0, channels, operators), ssg, adpcm-a, adpcm-b */
    R(0xb4) = R(0xb5) = R(0xb6) = 0xc0;
    R(0x1b4) = R(0x1b5) = R(0x1b6) = 0xc0;
    fm_write(y, 0x27, 0);
    for (int n = 0; n < 24; n++) { y->op[n].env_att = 0x3ff; y->op[n].env_state = EG_RELEASE; }
    y->noise_state = 1;
    for (int c = 0; c < 6; c++) y->a_regs[0x08 + c] = 0xdf;
    y->b_regs[0x0c] = y->b_regs[0x0d] = 0xff;
    b_reset(y);
}
void ym2610_set_read_line(ym2610_t *y, const uint8_t *(*read_line)(uint32_t line)) { y->read_line = read_line; }
/* ym2610::reset() alone (a machine reset: ymfm_device_base::device_reset),
 * without the constructor: ymfm's reset() functions clear the registers, the
 * channel and operator state, the SSG and ADPCM engines, the status (timers
 * stopped through the mode write) and the EOS flags, but not the LFO, the
 * envelope / total clock counters, the active and prepare state, the
 * address latch, the last FM output or MAME's SSG resampler. */
void ym2610_reset(ym2610_t *y) {
    ym2610_t k = *y;
    ym2610_init(y, k.read);
    y->read_line = k.read_line;   /* the host's V-ROM access, not chip state */
    y->arec = k.arec; y->arec_i = k.arec_i;   /* (the caller's records) */
    y->ssg_unwritten_ok = k.ssg_unwritten_ok;
    y->lfo_counter = k.lfo_counter; y->lfo_am = k.lfo_am;
    y->env_counter = k.env_counter; y->total_clocks = k.total_clocks;
    y->active = k.active; y->prepare_count = k.prepare_count; y->prepare_count_pm = k.prepare_count_pm;
    memcpy(y->ssg_last, k.ssg_last, sizeof y->ssg_last);
    y->ssg_sampindex = k.ssg_sampindex; y->ssg_pending = k.ssg_pending;
    y->now = k.now; y->address = k.address;
    memcpy(y->last_fm, k.last_fm, sizeof y->last_fm);
}
void ym2610_write(ym2610_t *y, uint32_t offset, uint8_t data) {
    switch (offset & 3) {
    case 0: y->address = data; break;
    case 2: y->address = 0x100 | data; break;
    case 1:
        if (BF(y->address, 8, 1)) break;
        if (y->address < 0x0e) ssg_write(y, y->address & 0x0f, data);
        else if (y->address < 0x10) {}
        else if (y->address < 0x1c) {
            if (y->address == 0x10) data = (data | 0x20) & ~0x40;
            adpcmb_write(y, y->address & 0x0f, data);
        } else if (y->address == 0x1c) {   /* EOS flag reset */
            y->flag_mask = (uint8_t)(~data & 0xbf);
            y->eos &= (uint8_t)~(data & 0xbf);
        }
        else fm_write(y, y->address, data);
        break;
    case 3:
        if (!BF(y->address, 8, 1)) break;
        if (y->address < 0x130) adpcma_write(y, y->address & 0x3f, data);
        else fm_write(y, y->address, data);
        break;
    }
}
#ifdef YM2610_PROFILE   /* CPU time per part, for the cost measurement only */
#include <libdragon.h>
uint32_t ym2610_prof[5];
#define PT(i) do { uint32_t t_ = TICKS_READ(); ym2610_prof[i] += t_ - t0_; t0_ = t_; } while (0)
#define P0 uint32_t t0_ = TICKS_READ()
#else
#define PT(i) do {} while (0)
#define P0 do {} while (0)
#endif
void ym2610_generate(ym2610_t *y, int32_t out[3]) {
    P0;
    /* clock_fm_and_adpcm */
    uint32_t env_counter = fm_clock(y);
    PT(0);
    uint32_t a_eos = BF(env_counter, 0, 2) == 0 ? adpcma_clock(y) : 0;
    PT(2);
    adpcmb_clock(y);
    update_eos(y, a_eos);
    PT(3);
    int32_t o[2] = { 0, 0 };
    uint32_t mask = FM_MASK & y->active;
    for (uint32_t n = 0; n < 6; n++)
        if (BF(mask, n, 1)) output_4op(y, &y->ch[n], o);
    PT(1);
    adpcma_output(y, o);
    PT(2);
    adpcmb_output(y, o);
    PT(3);
    y->last_fm[0] = clampi(o[0], -32768, 32767);
    y->last_fm[1] = clampi(o[1], -32768, 32767);
    out[0] = y->last_fm[0];
    out[1] = y->last_fm[1];
    out[2] = ssg_resample_2_9(y);
    PT(4);
}

/* ---- FM output stage on the RSP (src/audio/rsp/rsp_fm.S, prototype) ----
 * ym2610_generate_split() does everything ym2610_generate() does except
 * output_4op(): it fills the per-sample record the RSP overlay reads (see
 * rsp_fm.S for the layout; compute_volume's envelope part is done here) and
 * returns in out[0..1] the ADPCM-A + ADPCM-B sums (int32, not clamped) and
 * in out[2] the SSG. The final FM output is clamp(rsp + out[0..1]); the
 * operator-1 feedback history is kept by the RSP. */
static void fill_record(ym2610_t *y, uint32_t slot, ym_ch_t *ch, int active, uint16_t *rec) {
    uint32_t c = ch->choffs;
    uint32_t b4 = R(0xb4 + c);
    rec[slot] = (uint16_t)((active ? 1 : 0) | (BF(R(0xb0 + c), 0, 3) << 1) | (BF(R(0xb0 + c), 3, 3) << 4) |
                           (BF(b4, 7, 1) << 7) | (BF(b4, 6, 1) << 8));
    /* an inactive channel is not read by the RSP (no output, no feedback);
     * an operator above EG_QUIET only needs the silence bit */
    if (!active) return;
    uint32_t am_offset = lfo_am_offset(y, c);
    for (int k = 0; k < 4; k++) {
        const ym_op_t *o = ch->op[k];
        if (o->env_att > EG_QUIET) { rec[4 + 8 * k + slot] = 0x8000; continue; }
        uint32_t env = o->env_att;
        if (o->ssg_inv) env = (0x200 - env) & 0x3ff;
        if (BF(R(0x60 + o->opoffs), 7, 1)) env += am_offset;
        env += o->total_level;
        if (env > 0x3ff) env = 0x3ff;
        rec[4 + 8 * k + slot] = (uint16_t)((o->phase >> 10) & 0x3ff);
        rec[8 + 8 * k + slot] = (uint16_t)(env << 2);
    }
}
void ym2610_generate_split(ym2610_t *y, int32_t out[3], uint16_t rec[36]) {
    P0;
    uint32_t env_counter = fm_clock(y);
    PT(0);
    uint32_t a_eos = BF(env_counter, 0, 2) == 0 ? adpcma_clock(y) : 0;
    PT(2);
    adpcmb_clock(y);
    update_eos(y, a_eos);
    PT(3);
    int32_t o[2] = { 0, 0 };
    uint32_t mask = FM_MASK & y->active;
    for (uint32_t n = 0, slot = 0; n < 6; n++)
        if (BF(FM_MASK, n, 1)) fill_record(y, slot++, &y->ch[n], BF(mask, n, 1), rec);
    PT(1);
    adpcma_output(y, o);
    PT(2);
    adpcmb_output(y, o);
    PT(3);
    out[0] = o[0];
    out[1] = o[1];
    out[2] = ssg_resample_2_9(y);
    PT(4);
}
/* ---- FM split by events (CPU side; engine in ym2610_fmeng.c) ----
 * fm_clock() without the operator state: the prepare pass (cache_operator_data
 * and the key-on latch) becomes an event carrying every operator's cached
 * data and key bit (the engine runs clock_keystate and recomputes `active`);
 * the LFO runs here and sends lfo_am when it changes and the dynamic (PM)
 * phase steps when lfo_raw_pm changes. Registers that output_4op and
 * op_clock read live (b0, b4, 60, 90) only change through writes, and every
 * write sets `modified`, so they travel with the prepare event. */
static void ev_fill_op(ym2610_t *y, ym_fmev_op_t *e, const ym_op_t *o, uint32_t step) {
    e->step = step;
    e->total_level = (uint16_t)o->total_level;
    e->eg_sustain = (uint16_t)o->eg_sustain;
    for (int r = 0; r < 4; r++) e->eg_rate[r] = o->eg_rate[EG_ATTACK + r];
    e->am_en = (uint8_t)BF(R(0x60 + o->opoffs), 7, 1);
    e->ssg = (uint8_t)BF(R(0x90 + o->opoffs), 0, 4);
    e->key = o->keyon_live != 0;
}
/* the FM part of one sample of ym2610_generate_ev */
static inline int fm_ev(ym2610_t *y, ym_fmev_t *ev) {
    int any = 0;
    ev->prepare = ev->steps = ev->lfo_am_set = 0;
    y->total_clocks++;
    uint8_t old_am = y->lfo_am;
    int32_t old_pm = (int32_t)y->prepare_count_pm;
    int prep = y->modified != 0 || y->prepare_count++ >= 4096;
    if (BF(++y->env_counter, 0, 2) == 3) y->env_counter += 4 - 3;
    int32_t lfo_raw_pm = clock_noise_and_lfo(y);
    if (prep) {
        for (uint32_t n = 0, slot = 0; n < 6; n++)
            if (BF(FM_MASK, n, 1)) {
                ym_ch_t *ch = &y->ch[n];
                uint32_t c = ch->choffs, b0 = R(0xb0 + c), b4 = R(0xb4 + c);
                ev->ctl[slot] = (uint16_t)(BF(b0, 0, 3) | (BF(b0, 3, 3) << 3) | ((BF(b4, 4, 2) ^ 3) << 6) |
                                           (BF(b4, 7, 1) << 8) | (BF(b4, 6, 1) << 9));
                for (int k = 0; k < 4; k++) {
                    ym_op_t *o = ch->op[k];
                    cache_operator_data(y, c, o);
                    uint32_t step = o->phase_step == PHASE_STEP_DYNAMIC ? compute_phase_step(y, c, o, lfo_raw_pm) : o->phase_step;
                    ev_fill_op(y, &ev->op[slot * 4 + k], o, step);
                    o->keyon_live &= ~(1 << 2);
                }
                slot++;
            }
        y->modified = y->prepare_count = 0;
        ev->prepare = 1; any = 1;
    } else if (lfo_raw_pm != old_pm) {
        for (uint32_t n = 0, slot = 0; n < 6; n++)
            if (BF(FM_MASK, n, 1)) {
                ym_ch_t *ch = &y->ch[n];
                for (int k = 0; k < 4; k++) {
                    ym_op_t *o = ch->op[k];
                    ev->step[slot * 4 + k] = o->phase_step == PHASE_STEP_DYNAMIC ? compute_phase_step(y, ch->choffs, o, lfo_raw_pm) : o->phase_step;
                }
                slot++;
            }
        ev->steps = 1; any = 1;
    }
    y->prepare_count_pm = (uint32_t)lfo_raw_pm;
    if (y->lfo_am != old_am || prep) { ev->lfo_am_set = 1; ev->lfo_am = y->lfo_am; any = 1; }
    return any;
}
int ym2610_generate_ev(ym2610_t *y, int32_t out[3], ym_fmev_t *ev) {
    P0;
    int any = fm_ev(y, ev);
    uint32_t env_counter = y->env_counter;
    PT(0);
    if (y->arec) {   /* ADPCM on the RSP: the records, the SSG */
        arec_begin(y);
        uint32_t a_eos = 0;
        if (BF(env_counter, 0, 2) == 0) arec_put_aclk(y, y->arec_i, arec_aclk_word(y, &a_eos));
        arec_bsample(y, NULL, NULL);
        update_eos(y, a_eos);
        y->arec_i++;
        out[0] = out[1] = 0;
        out[2] = ssg_resample_2_9(y);
        return any;
    }
    uint32_t a_eos = BF(env_counter, 0, 2) == 0 ? adpcma_clock(y) : 0;
    PT(2);
    adpcmb_clock(y);
    update_eos(y, a_eos);
    PT(3);
    int32_t o[2] = { 0, 0 };
    adpcma_output(y, o);
    PT(2);
    adpcmb_output(y, o);
    PT(3);
    out[0] = o[0];
    out[1] = o[1];
    out[2] = ssg_resample_2_9(y);
    PT(4);
    return any;
}
/* n samples of ssg_resample_2_9 (not silent, nothing pending, ssg_last the
 * output of the current state) when the noise and the envelope are lazy
 * (ssg_lazy_mask 3): each channel then outputs a fixed amplitude while its
 * tone is on (mixer tone bit | tone_state) and 0 otherwise, so the channels
 * are summed one by one: per sample, the carried output of the last clock
 * (odd samples, weight 1) and the clocks' outputs with weights 2 (the
 * fifth clock of an even sample: 1); (s0 + s1 + s2) * 2 / 27 as there */
#define SSG_CHUNK 256
static void ssg_tone_block(ym2610_t *y, int32_t (*out)[3], uint32_t n) {
    int32_t amp[3];
    uint32_t ts[3] = { y->tone_state[0], y->tone_state[1], y->tone_state[2] };
    y->tone_state[0] = y->tone_state[1] = y->tone_state[2] = 1;
    ssg_output(y, amp);   /* each channel's output when on */
    y->tone_state[0] = ts[0]; y->tone_state[1] = ts[1]; y->tone_state[2] = ts[2];
    uint32_t idx0 = y->ssg_sampindex;
    for (uint32_t j0 = 0; j0 < n; j0 += SSG_CHUNK) {
        uint32_t nn = n - j0 < SSG_CHUNK ? n - j0 : SSG_CHUNK;
        int32_t sum[SSG_CHUNK];
        memset(sum, 0, nn * sizeof sum[0]);
        uint32_t clocks = 0;
        for (int c = 0; c < 3; c++) {
            uint32_t p = ssg_tone_period(y, c), cnt = y->tone_count[c], st = y->tone_state[c];
            uint32_t fix = BF(y->ssg_regs[7], c, 1);
            int32_t a = amp[c];
            clocks = 0;
            for (uint32_t j = 0; j < nn; j++) {
                uint32_t odd = BF(idx0 + j0 + j, 0, 1), k = odd ? 4 : 5;
                int32_t w = odd ? (int32_t)(fix | st) : 0;
                clocks += k;
                if (cnt + k < p) {   /* no clock of this sample reaches the period */
                    cnt += k;
                    w += (int32_t)(fix | st) * (2 * (int32_t)k - !odd);
                } else
                    for (uint32_t t = 0; t < k; t++) {
                        if (++cnt >= p) { st ^= 1; cnt = 0; }
                        w += (int32_t)(fix | st) * (t == 4 ? 1 : 2);
                    }
                if (a) sum[j] += a * w;
            }
            y->tone_count[c] = cnt; y->tone_state[c] = st;
        }
        y->ssg_lazy_noise += clocks; y->ssg_lazy_env += clocks;
        for (uint32_t j = 0; j < nn; j++) out[j0 + j][2] = sum[j] * 2 / (3 * 9);
    }
    y->ssg_sampindex = idx0 + n;
    ssg_output(y, y->ssg_last);
}
/* nc clocks of ADPCM-A channel c (adpcma_clock_ch each), adding its value
 * after clock t (adpcma_value with mul / shf; 0 for acc 0) to sum[t]. A byte
 * gives two clocks (high nibble, then low); the bytes through read_line
 * when there is one: one call per 256-byte line, which the addresses then
 * walk in sequence. a_tab[16 * step + data]: a_delta in the low half,
 * 16 * a_next in the high half. Returns the channel's EOS bit. */
#define A_CHUNK 128
#define A_CLK(d) do { uint32_t e_ = a_tab[si + (d)]; acc = (acc + (int16_t)e_) & 0xfff; si = e_ >> 16; \
    sum[t] += (int16_t)(((int16_t)(acc << 4) * mul) >> shf) & ~3; t++; } while (0)
static uint32_t adpcma_block_ch(ym2610_t *y, int c, uint32_t nc, int32_t mul, uint32_t shf, int32_t *sum) {
    ym_adpcma_ch_t *a = &y->a[c];
    if (nc == 0) return 0;
    if (!a->playing) { a->acc = 0; return 0; }
    uint32_t end = (uint32_t)((y->a_regs[c + 0x20] | (y->a_regs[c + 0x28] << 8)) + 1) << 8;
    uint32_t addr = a->addr, nib = a->nibble, byte = a->byte, si = 16 * (uint32_t)a->step;
    int32_t acc = a->acc;
    const uint8_t *(*rl)(uint32_t) = y->read_line, *line = NULL;
    uint32_t eos = 0, t = 0;
    if (nib) { A_CLK(byte & 0xf); nib = 0; }
    while (t < nc) {
        if (((addr ^ end) & 0xfffff) == 0) { a->playing = 0; acc = 0; eos = 1u << c; break; }
        if (rl) {
            if (!line || (addr & 0xff) == 0) line = rl(addr >> 8);
            byte = line[addr & 0xff];
        } else byte = y->read(addr);
        addr++;
        A_CLK(byte >> 4);
        if (t == nc) { nib = 1; break; }
        A_CLK(byte & 0xf);
    }
    a->addr = addr; a->nibble = nib; a->byte = byte; a->step = (int32_t)(si >> 4); a->acc = acc;
    return eos;
}
/* n samples of ym2610_generate_ev with no access in between, each part over
 * the whole block: the FM events sample by sample (cb(ctx, i, ev) for each
 * sample whose event carries something; a nonzero return ends the block
 * after that sample), then ADPCM-A channel by channel (between two clocks
 * the output of a channel does not change), ADPCM-B and the SSG. The parts
 * share no state within a sample but the EOS flags: the ADPCM-A ones are
 * ORed in, and the ADPCM-B one can only be set (by its end without repeat)
 * between two writes, so update_eos once at the end gives the same flags.
 * Returns the samples generated. */
uint32_t ym2610_generate_ev_block(ym2610_t *y, uint32_t n, int32_t (*out)[3], ym_fmev_t *ev,
                                  int (*cb)(void *ctx, uint32_t i, const ym_fmev_t *ev), void *ctx) {
    P0;
    uint32_t env0 = y->env_counter, m = 0;
    while (m < n) {
        /* LFO off (clock_noise_and_lfo leaves lfo_counter 0, lfo_am 0x3f, PM
         * 0), nothing modified: no event until the sample whose
         * prepare_count reaches 4096. Those samples only advance the
         * counters: env_counter steps through low values 0, 1, 2 (3 is
         * skipped), i.e. index 3 * (env >> 2) + (env & 3) */
        if (!BF(R(0x22), 3, 1) && !y->modified && y->lfo_counter == 0 && y->lfo_am == 0x3f &&
            y->prepare_count_pm == 0 && y->prepare_count < 4096) {
            uint32_t r = 4096 - y->prepare_count;
            if (r > n - m) r = n - m;
            y->total_clocks += r; y->prepare_count += r;
            uint64_t idx = (3ull * (y->env_counter >> 2) + (y->env_counter & 3) + r) % (3ull << 30);
            y->env_counter = (uint32_t)(4 * (idx / 3) + idx % 3);
            m += r;
            continue;
        }
        int any = fm_ev(y, ev);
        m++;
        if (any && cb(ctx, m - 1, ev)) break;
    }
    PT(0);
    /* ADPCM-A clocks at the samples whose env_counter (after its
     * increment) has low bits 0: every third sample from the first */
    uint32_t first = 0;
    for (uint32_t e = env0; ; first++) {
        e++; if (BF(e, 0, 2) == 3) e++;
        if (BF(e, 0, 2) == 0) break;
    }
    if (y->arec) {   /* ADPCM on the RSP: the records (ym2610.h), then the SSG below */
        arec_begin(y);
        ym_arec_t *r = y->arec;
        uint32_t nclk = m > first ? (m - first + 2) / 3 : 0, a_eos = 0;
        if (nclk) {
            if (r->hdr[0] == 0) r->hdr[1] = (uint16_t)(y->arec_i + first);
            uint32_t *w = &r->aclk[r->hdr[0]];
            ym_dcache_create(w, nclk * 4);   /* (its lines wholly inside: fresh, written whole just below) */
            for (uint32_t t = 0; t < nclk; t++) w[t] = 0x3fu << 24;
            /* channel by channel: arec_aclk_word's steps for one channel, the bytes through read_line */
            for (int c = 0; c < 6; c++) {
                ym_adpcma_ch_t *a = &y->a[c];
                if (!a->playing) continue;
                uint32_t end = (uint32_t)((y->a_regs[c + 0x20] | (y->a_regs[c + 0x28] << 8)) + 1) << 8;
                uint32_t addr = a->addr, nib = a->nibble, byte = a->byte, zc = ~(1u << (24 + c)), sh = 4 * (uint32_t)c;
                const uint8_t *line = NULL;
                const uint8_t *(*rl)(uint32_t) = y->read_line;
                if (rl) {
                    /* the same steps a byte at a time: the low nibble's clock of a byte begun before, then from
                     * each byte start (the end address checked, the line called at the first byte and at each line
                     * start, as above) a run of whole bytes, two clocks each, inside the line and short of the end
                     * address; a last single clock is the next byte's high nibble */
                    uint32_t t = 0;
                    if (nib && t < nclk) { w[t] = (w[t] & zc) | (byte & 0xfu) << sh; nib = 0; t++; }
                    while (t < nclk) {
                        if (((addr ^ end) & 0xfffff) == 0) { a->playing = 0; a_eos |= 1u << c; break; }
                        if (!line || (addr & 0xff) == 0) line = rl(addr >> 8);
                        uint32_t kmax = 0x100u - (addr & 0xff), toend = (end - addr) & 0xfffff, kc = (nclk - t) >> 1;
                        if (toend < kmax) kmax = toend;
                        if (kc < kmax) kmax = kc;
                        const uint8_t *q = line + (addr & 0xff);
                        if (kmax == 0) {   /* one clock left */
                            byte = q[0]; addr++;
                            w[t] = (w[t] & zc) | (byte >> 4) << sh; nib = 1; t++;
                            break;
                        }
                        for (uint32_t k = 0; k < kmax; k++, t += 2) {
                            byte = q[k];
                            w[t] = (w[t] & zc) | (byte >> 4) << sh;
                            w[t + 1] = (w[t + 1] & zc) | (byte & 0xfu) << sh;
                        }
                        addr += kmax;
                    }
                } else
                for (uint32_t t = 0; t < nclk; t++) {
                    uint32_t d;
                    if (nib == 0) {
                        if (((addr ^ end) & 0xfffff) == 0) { a->playing = 0; a_eos |= 1u << c; break; }
                        byte = y->read(addr);
                        addr++;
                        d = byte >> 4; nib = 1;
                    } else { d = byte & 0xf; nib = 0; }
                    w[t] = (w[t] & zc) | d << sh;
                }
                a->addr = addr; a->nibble = nib; a->byte = byte;
            }
            r->hdr[0] = (uint16_t)(r->hdr[0] + nclk);
        }
        PT(2);
        /* ADPCM-B */
        if (!b_playing(y)) y->b_status &= ~B_PLAYING;
        else if (B_EXT(y) && y->read_line) {
            /* arec_bclk's steps with the external memory, the state in locals (the record's byte stores may
             * alias the chip for the compiler): the position, nibble, byte and address; the end and limit
             * addresses are fixed inside the block. A repeat (b_load_start) and the end without repeat go
             * through the chip's state as arec_bclk does */
            const uint8_t *line = NULL; uint32_t lno = ~0u;
            uint32_t rate = y->b_regs[9] | (y->b_regs[0x0a] << 8);
            uint32_t end = ((b_end(y) + 1) << 8) - 1, lim = ((b_limit(y) + 1) << 8) - 1;
            uint32_t pos = y->b_pos, nib = y->b_nibble, byte = y->b_byte, addr = y->b_addr, h = r->hdr[2];
            uint8_t *bc = r->bcode;
            for (uint32_t i = 0; i < m; i++) {
                pos += rate;
                if (pos < 0x10000) continue;
                pos &= 0xffffu;
                if (nib == 0) {
                    if ((addr >> 8) != lno) { lno = addr >> 8; line = y->read_line(lno); }
                    byte = line[addr & 0xff];
                }
                uint32_t code = (uint8_t)(byte << (4 * nib)) >> 4;
                nib ^= 1;
                if (nib == 0) {
                    if (addr == end) {
                        if (B_REP(y)) { b_load_start(y); code |= 0x10; pos = 0; nib = 0; byte = 0; addr = y->b_addr; }
                        else {
                            y->b_acc = y->b_prev = 0; y->b_status = (y->b_status & ~B_PLAYING) | B_EOS;
                            bc[h++] = 0x20; break;   /* the other samples only clear PLAYING */
                        }
                    } else if (addr == lim) addr = 0;
                    else addr = (addr + 1) & 0xffffff;
                }
                bc[h++] = (uint8_t)code;
            }
            y->b_pos = pos; y->b_nibble = nib; y->b_byte = byte; y->b_addr = addr; r->hdr[2] = (uint16_t)h;
        } else {
            const uint8_t *line = NULL; uint32_t lno = 0;
            uint32_t rate = y->b_regs[9] | (y->b_regs[0x0a] << 8);
            for (uint32_t i = 0; i < m; i++) {
                uint32_t position = y->b_pos + rate;
                y->b_pos = (uint16_t)position;
                if (position < 0x10000) continue;
                r->bcode[r->hdr[2]++] = (uint8_t)arec_bclk(y, &line, &lno);
                if (!(y->b_status & B_PLAYING)) break;   /* the end without repeat: the other samples only clear it */
            }
        }
        update_eos(y, a_eos);
        y->arec_i += m;
        PT(3);
        goto ssg;
    }
    /* channel by channel (the channels share nothing but the EOS bits,
     * ORed): between two clocks a channel's value is constant, so each
     * channel adds its value after clock t to sum[t] (L / R by its pan),
     * and every sample is written once from the sums. pre: the values
     * before the first clock. The volume and pan registers cannot change
     * inside a block. */
    uint32_t a_eos = 0;
    uint32_t nclk = m > first ? (m - first + 2) / 3 : 0;
    int32_t prel = 0, prer = 0;
    for (uint32_t t0 = 0; ; t0 += A_CHUNK) {
        uint32_t nc = nclk - t0 < A_CHUNK ? nclk - t0 : A_CHUNK;
        /* per pan: [0] left only, [1] right only, [2] both */
        int32_t sum[3][A_CHUNK]; uint32_t used = 0;
        for (int c = 0; c < 6; c++) {
            ym_adpcma_ch_t *a = &y->a[c];
            if (!a->playing && a->acc == 0) continue;   /* its clocks leave acc at 0: output 0 */
            uint8_t lp = y->a_regs[c + 0x08];
            int vol = (int)(BF(lp, 0, 5) ^ 0x1f) + (int)(BF(y->a_regs[0x01], 0, 6) ^ 0x3f);
            if (vol >= 63) {   /* value 0: only the clocks */
                for (uint32_t t = 0; t < nc; t++) a_eos |= adpcma_clock_ch(y, c);
                continue;
            }
            int32_t mul = 15 - (vol & 7); uint32_t shf = 4 + 1 + (vol >> 3);
            uint32_t pl = BF(lp, 7, 1), pr = BF(lp, 6, 1);
            if (t0 == 0 && a->acc) {
                int32_t v = (int16_t)(((int16_t)(a->acc << 4) * mul) >> shf) & ~3;
                if (pl) prel += v;
                if (pr) prer += v;
            }
            if (!(pl | pr)) { for (uint32_t t = 0; t < nc; t++) a_eos |= adpcma_clock_ch(y, c); continue; }
            uint32_t k = pl & pr ? 2 : pr;
            if (!(used & (1u << k))) { memset(sum[k], 0, nc * sizeof sum[k][0]); used |= 1u << k; }
            a_eos |= adpcma_block_ch(y, c, nc, mul, shf, sum[k]);
        }
        /* samples: [0, first) pre, then sum[t] from first + 3 t */
        uint32_t j = t0 ? first + 3 * t0 : 0;
        {   /* the samples [j, je) this chunk writes first ([0] and [1] here, [2] in the SSG part, all before the
             * ADPCM-B part reads them): their lines are nobody's yet */
            uint32_t je = t0 + nc >= nclk ? m : first + 3 * (t0 + nc);
            if (je > j) ym_dcache_create(out + j, (je - j) * sizeof out[0]);
        }
        if (!t0) for (uint32_t e = first < m ? first : m; j < e; j++) { out[j][0] = prel; out[j][1] = prer; }
        for (int k = 0; k < 3; k++) if (!(used & (1u << k))) memset(sum[k], 0, nc * sizeof sum[k][0]);
        for (uint32_t t = 0; t < nc; t++) {
            int32_t l = sum[0][t] + sum[2][t], r = sum[1][t] + sum[2][t];
            for (uint32_t e = j + 3 < m ? j + 3 : m; j < e; j++) { out[j][0] = l; out[j][1] = r; }
        }
        if (t0 + nc >= nclk) break;
    }
    PT(2);
    /* ADPCM-B */
    if (!B_EXEC(y) || B_REC(y) || (y->b_status & B_PLAYING) == 0) {
        y->b_status &= ~B_PLAYING;   /* every clock does only this */
        int32_t o[2] = { 0, 0 };
        adpcmb_output(y, o);
        if (o[0]) for (uint32_t i = 0; i < m; i++) out[i][0] += o[0];
        if (o[1]) for (uint32_t i = 0; i < m; i++) out[i][1] += o[1];
    } else {
        /* playing: EXEC / REC and the rate, volume and pan registers are
         * fixed inside the block; a clock that does not carry the position
         * past 0x10000 only advances it (adpcmb_clock), one that does runs
         * adpcmb_clock; after an end without repeat it only clears PLAYING */
        uint32_t rate = y->b_regs[9] | (y->b_regs[0x0a] << 8);
        int32_t vol = y->b_regs[0x0b];
        int bl = BF(y->b_regs[1], 7, 1), br = BF(y->b_regs[1], 6, 1);
        /* the state in locals (out may alias the chip for the compiler),
         * written back around each full clock */
        /* a clock that carries the position past 0x10000 with the external
         * memory, away from the end and the limit address, runs here on
         * locals: adpcmb_clock's steps for that case (step > 0, so its
         * divisions by 8 and 64 are shifts); any other runs adpcmb_clock */
        static const uint8_t s_step_scale_b[8] = { 57, 57, 57, 57, 77, 102, 128, 153 };
        uint32_t pos = y->b_pos, playing = y->b_status & B_PLAYING;
        int32_t prev = y->b_prev, acc = y->b_acc, step = y->b_step;
        uint32_t addr = y->b_addr, nib = y->b_nibble, byte = y->b_byte, ext = B_EXT(y);
        uint32_t endaddr = ((b_end(y) + 1) << 8) - 1, limaddr = ((b_limit(y) + 1) << 8) - 1;
        const uint8_t *line = NULL; uint32_t lno = 0;
        for (uint32_t i = 0; i < m; i++) {
            if (playing) {
                uint32_t position = pos + rate;
                if (position < 0x10000) pos = position;
                else if (ext && y->read_line && (nib == 0 || (addr != endaddr && addr != limaddr))) {
                    pos = position & 0xffff;
                    uint32_t data;
                    if (nib == 0) {
                        if (!line || (addr >> 8) != lno) { lno = addr >> 8; line = y->read_line(lno); }
                        byte = line[addr & 0xff];
                        data = byte >> 4; nib = 1;
                    } else { data = byte & 0xf; nib = 0; addr = (addr + 1) & 0xffffff; }
                    prev = acc;
                    int32_t delta = ((2 * (int32_t)(data & 7) + 1) * step) >> 3;
                    if (data & 8) delta = -delta;
                    acc = clampi(acc + delta, -32768, 32767);
                    step = clampi((step * s_step_scale_b[data & 7]) >> 6, 127, 24576);
                } else {
                    y->b_pos = pos; y->b_prev = prev; y->b_acc = acc; y->b_step = step;
                    y->b_addr = addr; y->b_nibble = nib; y->b_byte = byte;
                    adpcmb_clock_x(y, y->read_line ? &line : NULL, &lno);
                    pos = y->b_pos; prev = y->b_prev; acc = y->b_acc; step = y->b_step;
                    addr = y->b_addr; nib = y->b_nibble; byte = y->b_byte;
                    playing = y->b_status & B_PLAYING;
                }
            }
            if (prev == 0 && acc == 0) continue;   /* adpcmb_output adds 0 */
            int32_t result = (prev * (int32_t)((pos ^ 0xffff) + 1) + acc * (int32_t)pos) >> 16;
            result = (result * vol) >> (8 + 1);
            if (bl) out[i][0] += result;
            if (br) out[i][1] += result;
        }
        y->b_pos = pos; y->b_prev = prev; y->b_acc = acc; y->b_step = step;
        y->b_addr = addr; y->b_nibble = nib; y->b_byte = byte;
    }
    update_eos(y, a_eos);
    PT(3);
ssg:;
    /* SSG */
    uint32_t i = 0;
    y->ssg_unwritten = m;
    if (m) out[i++][2] = ssg_resample_2_9(y);   /* may still add the last clock of the sample before */
    if (ssg_silent(y)) {
        /* each sample adds 4 clocks if its index is odd, else 5: of the k from s0, (k + (s0 & 1)) / 2 are odd */
        uint32_t k = m - i, odd = (k + (y->ssg_sampindex & 1)) / 2;
        y->ssg_pending += 4 * odd + 5 * (k - odd);
        y->ssg_sampindex += k;
        if (y->ssg_unwritten_ok) y->ssg_unwritten = i;
        else for (; i < m; i++) out[i][2] = 0;
        y->ssg_last[0] = y->ssg_last[1] = y->ssg_last[2] = 0;
    } else
        while (i < m) {
            /* after a non-silent ssg_resample_2_9, ssg_last is the output
             * of the current state and nothing is pending. The samples
             * whose clocks (5, 4 alternately) all lie before the next
             * counter reset output that state with weights summing to 9
             * (1 + 2 * 4, or 2 * 4 + 1): (9 * s0 + 9 * s1 + 9 * s2) * 2 / 27,
             * and only advance the counters */
            uint32_t lazy = ssg_lazy_mask(y);
            /* both lazy: so they stay for the block (the registers are fixed
             * and the envelope does not step) */
            if (lazy == 3) { ssg_tone_block(y, out + i, m - i); break; }
            uint32_t L = ssg_free_clocks(y, lazy), used = 0, q = 0;
            while (i + q < m) {
                uint32_t c = BF(y->ssg_sampindex + q, 0, 1) ? 4 : 5;
                if (used + c > L) break;
                used += c; q++;
            }
            if (!q) { out[i++][2] = ssg_resample_2_9(y); continue; }
            for (int c = 0; c < 3; c++) y->tone_count[c] += used;
            if (lazy & 1) y->ssg_lazy_noise += used; else y->noise_count += used;
            if (lazy & 2) y->ssg_lazy_env += used; else y->env_count += used;
            y->ssg_sampindex += q;
            int32_t v = (9 * y->ssg_last[0] + 9 * y->ssg_last[1] + 9 * y->ssg_last[2]) * 2 / (3 * 9);
            for (uint32_t e = i + q; i < e; i++) out[i][2] = v;
        }
    PT(4);
    return m;
}

/* engine side: fm_clock's operator part and output_4op, from events only */
void ym2610_fmeng_init(ym_fmeng_t *e) {
    memset(e, 0, sizeof *e);
    for (int i = 0; i < 16; i++) { e->env_att[i] = 0x3ff; e->env_state[i] = EG_RELEASE; }
    e->active = 0xf;
}
static void eng_start_attack(ym_fmeng_t *e, int i, int is_restart) {
    if (e->env_state[i] == EG_ATTACK) return;
    e->env_state[i] = EG_ATTACK;
    if (!is_restart) e->ssg_inv[i] = BF(e->ssg[i], 3, 1) & BF(e->ssg[i], 2, 1);
    if (!is_restart) e->phase[i] = 0;
    if (e->eg_rate[i][0] >= 62) e->env_att[i] = 0;
}
static void eng_start_release(ym_fmeng_t *e, int i) {
    if (e->env_state[i] >= EG_RELEASE) return;
    e->env_state[i] = EG_RELEASE;
    if (e->ssg_inv[i]) { e->env_att[i] = (0x200 - e->env_att[i]) & 0x3ff; e->ssg_inv[i] = 0; }
}
static void eng_ssg_eg(ym_fmeng_t *e, int i) {
    if (!BF(e->env_att[i], 9, 1)) return;
    uint32_t mode = BF(e->ssg[i], 0, 3);
    if (BF(mode, 0, 1)) {
        e->ssg_inv[i] = BF(mode, 2, 1) ^ BF(mode, 1, 1);
        if (e->env_state[i] != EG_ATTACK) e->env_att[i] = e->ssg_inv[i] ? 0x200 : 0x3ff;
    } else {
        e->ssg_inv[i] ^= BF(mode, 1, 1);
        if (e->env_state[i] == EG_DECAY || e->env_state[i] == EG_SUSTAIN) eng_start_attack(e, i, 1);
        if (BF(mode, 1, 1) == 0) e->phase[i] = 0;
    }
    if (e->env_state[i] == EG_RELEASE) e->env_att[i] = 0x3ff;
}
static void eng_envelope(ym_fmeng_t *e, int i, uint32_t env_counter) {
    if (e->env_state[i] == EG_ATTACK && e->env_att[i] == 0) e->env_state[i] = EG_DECAY;
    if (e->env_state[i] == EG_DECAY && e->env_att[i] >= e->eg_sustain[i]) e->env_state[i] = EG_SUSTAIN;
    uint32_t rate = e->eg_rate[i][e->env_state[i] - EG_ATTACK];
    uint32_t rate_shift = rate >> 2;
    env_counter <<= rate_shift;
    if (BF(env_counter, 0, 11) != 0) return;
    uint32_t relevant = BF(env_counter, rate_shift <= 11 ? 11 : rate_shift, 3);
    uint32_t inc = attenuation_increment(rate, relevant);
    if (e->env_state[i] == EG_ATTACK) {
        if (rate < 62) e->env_att[i] += (~(uint32_t)e->env_att[i] * inc) >> 4;
    } else {
        if (!BF(e->ssg[i], 3, 1)) e->env_att[i] += inc;
        else if (e->env_att[i] < 0x200) e->env_att[i] += 4 * inc;
        if (e->env_att[i] >= 0x400) e->env_att[i] = 0x3ff;
    }
}
static int32_t eng_volume(ym_fmeng_t *e, int i, uint32_t phase, uint32_t am_offset) {
    if (e->env_att[i] > EG_QUIET) return 0;
    uint32_t sin_att = s_waveform[phase & 0x3ff];
    uint32_t env = e->env_att[i];
    if (e->ssg_inv[i]) env = (0x200 - env) & 0x3ff;
    if (e->am_en[i]) env += am_offset;
    env += e->total_level[i];
    if (env > 0x3ff) env = 0x3ff;
    int32_t result = (int32_t)attenuation_to_volume((sin_att & 0x7fff) + (env << 2));
    return BF(sin_att, 15, 1) ? -result : result;
}
/* the chip's reset (ym2610_reset: fm_engine_base::reset): the operators and
 * channels as fm_operator::reset / fm_channel::reset leave them (phase 0,
 * attenuation 0x3ff, release, no SSG inversion, key off; feedback 0); the
 * envelope counter, the LFO AM value and the active mask stay, as in the
 * chip, and so do the operator parameters until the next prepare */
void ym2610_fmeng_reset(ym_fmeng_t *e) {
    for (int i = 0; i < 16; i++) {
        e->phase[i] = 0; e->env_att[i] = 0x3ff; e->env_state[i] = EG_RELEASE;
        e->ssg_inv[i] = 0; e->key_state[i] = 0;
    }
    memset(e->fb, 0, sizeof e->fb); memset(e->fb_in, 0, sizeof e->fb_in);
}
void ym2610_fmeng_sample(ym_fmeng_t *e, const ym_fmev_t *ev, int32_t fm[2]) {
    if (ev && ev->lfo_am_set) e->lfo_am = ev->lfo_am;
    if (ev && ev->prepare) {
        e->active = 0;
        for (int s = 0; s < 4; s++) {
            e->ctl[s] = ev->ctl[s];
            int any = 0;
            for (int k = 0; k < 4; k++) {
                int i = s * 4 + k; const ym_fmev_op_t *p = &ev->op[i];
                e->step[i] = p->step; e->total_level[i] = p->total_level; e->eg_sustain[i] = p->eg_sustain;
                for (int r = 0; r < 4; r++) e->eg_rate[i][r] = p->eg_rate[r];
                e->am_en[i] = p->am_en; e->ssg[i] = p->ssg;
                if ((p->key ^ e->key_state[i]) != 0) {   /* clock_keystate */
                    e->key_state[i] = p->key;
                    if (p->key) eng_start_attack(e, i, 0);
                    else eng_start_release(e, i);
                }
                any |= e->env_state[i] != EG_RELEASE || e->env_att[i] < EG_QUIET;
            }
            if (any) e->active |= 1u << s;
        }
    } else if (ev && ev->steps)
        for (int i = 0; i < 16; i++) e->step[i] = ev->step[i];
    if (BF(++e->env_counter, 0, 2) == 3) e->env_counter += 4 - 3;
    for (int s = 0; s < 4; s++) {
        e->fb[s][0] = e->fb[s][1];
        e->fb[s][1] = e->fb_in[s];
        for (int k = 0; k < 4; k++) {
            int i = s * 4 + k;
            if (BF(e->ssg[i], 3, 1)) eng_ssg_eg(e, i);
            else e->ssg_inv[i] = 0;
            if (BF(e->env_counter, 0, 2) == 0) eng_envelope(e, i, e->env_counter >> 2);
            e->phase[i] += e->step[i];
        }
    }
    fm[0] = fm[1] = 0;
    for (int s = 0; s < 4; s++) {
        if (!BF(e->active, s, 1)) continue;
        uint32_t ctl = e->ctl[s];
        uint32_t am_offset = ((uint32_t)e->lfo_am << 1) >> ((1u << BF(ctl, 6, 2)) - 1);
        int32_t opmod = 0;
        uint32_t feedback = BF(ctl, 3, 3);
        if (feedback != 0) opmod = (e->fb[s][0] + e->fb[s][1]) >> (10 - feedback);
        int i = s * 4;
        int32_t op1value = eng_volume(e, i, (e->phase[i] >> 10) + opmod, am_offset);
        e->fb_in[s] = (int16_t)op1value;
        if (BF(ctl, 8, 2) == 0) continue;
        uint32_t alg = s_algorithm_ops[BF(ctl, 0, 3)];
        int16_t opout[8];
        opout[0] = 0;
        opout[1] = (int16_t)op1value;
        opmod = opout[BF(alg, 0, 1)] >> 1;
        opout[2] = (int16_t)eng_volume(e, i + 1, (e->phase[i + 1] >> 10) + opmod, am_offset);
        opout[5] = opout[1] + opout[2];
        opmod = opout[BF(alg, 1, 3)] >> 1;
        opout[3] = (int16_t)eng_volume(e, i + 2, (e->phase[i + 2] >> 10) + opmod, am_offset);
        opout[6] = opout[1] + opout[3];
        opout[7] = opout[2] + opout[3];
        opmod = opout[BF(alg, 4, 3)] >> 1;
        int32_t result = eng_volume(e, i + 3, (e->phase[i + 3] >> 10) + opmod, am_offset);
        result >>= 1;
        if (BF(alg, 7, 1)) result = clampi(result + (opout[1] >> 1), -32768, 32767);
        if (BF(alg, 8, 1)) result = clampi(result + (opout[2] >> 1), -32768, 32767);
        if (BF(alg, 9, 1)) result = clampi(result + (opout[3] >> 1), -32768, 32767);
        if (BF(ctl, 8, 1)) fm[0] += result;
        if (BF(ctl, 9, 1)) fm[1] += result;
    }
}
const uint32_t *ym2610_increment_table(void) { return s_increment_table; }
const uint16_t *ym2610_rsp_tables(void) {
    /* sin[256], power[256], algorithm_ops[8], then for rsp_fmv.S the
     * per-algorithm lane masks (op2 <- op1; op3 <- op1, op2; op4 <- op1,
     * op2, op3; output += op1, op2, op3 >> 1), read from s_algorithm_ops,
     * and the vectors 0x3ff, 0x200, 0x8000: 616 halfwords. */
    static uint16_t t[616];
    for (int i = 0; i < 256; i++) { t[i] = s_sin_table[i]; t[256 + i] = s_power_table[i]; }
    for (int i = 0; i < 8; i++) {
        uint32_t alg = s_algorithm_ops[i], b = BF(alg, 1, 3), c = BF(alg, 4, 3);
        uint16_t *m = &t[520 + 9 * i];
        t[512 + i] = (uint16_t)alg;
        m[0] = BF(alg, 0, 1) ? 0xffff : 0;                 /* opout[1] */
        m[1] = (b == 1 || b == 5) ? 0xffff : 0;            /* opout[1], opout[5] */
        m[2] = (b == 2 || b == 5) ? 0xffff : 0;            /* opout[2], opout[5] */
        m[3] = (c == 1 || c == 6) ? 0xffff : 0;            /* opout[1], opout[6] */
        m[4] = (c == 2 || c == 5 || c == 7) ? 0xffff : 0;  /* opout[2], [5], [7] */
        m[5] = (c == 3 || c == 6 || c == 7) ? 0xffff : 0;  /* opout[3], [6], [7] */
        m[6] = BF(alg, 7, 1) ? 0xffff : 0;
        m[7] = BF(alg, 8, 1) ? 0xffff : 0;
        m[8] = BF(alg, 9, 1) ? 0xffff : 0;
    }
    for (int l = 0; l < 8; l++) { t[592 + l] = 0x3ff; t[600 + l] = 0x200; t[608 + l] = 0x8000; }
    return t;
}
const uint16_t *ym2610_rspv_tables(void) {
    /* rsp_fmv.S: the sine table mirrored to 512 entries (sin[x & 0x1ff] =
     * s_sin_table[x < 256 ? x : 511 - x], ymfm's abs_sin_attenuation), then
     * as ym2610_rsp_tables with the power table << 3 and, at 872,
     * mul[32] = s <= 13 ? 1 << (13 - s) : 0, so that
     * power[x] >> s == (u16)(power[x] << 3) * mul[s] >> 16 (vmudl) for every
     * x and s (power[x] < 2^13: s > 13 gives 0); 904 halfwords */
    static uint16_t t[904];
    const uint16_t *a = ym2610_rsp_tables();
    for (int i = 0; i < 512; i++) t[i] = a[i < 256 ? i : 511 - i];
    memcpy(t + 512, a + 256, 360 * 2);
    for (int i = 0; i < 256; i++) t[512 + i] = (uint16_t)(s_power_table[i] << 3);
    for (int s = 0; s < 32; s++) t[872 + s] = s <= 13 ? (uint16_t)(1u << (13 - s)) : 0;
    return t;
}
