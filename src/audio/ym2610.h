/* YM2610 (OPNB) for the N64 port: a C translation of MAME 0.264's ymfm
 * (3rdparty/ymfm, BSD-3-Clause, Aaron Giles) restricted to what the YM2610
 * has: FM (channels 1, 2, 4, 5 of the OPNA register map), SSG, ADPCM-A and
 * ADPCM-B, configured as MAME's ym2610_device (OPN_FIDELITY_MED: one output
 * per 144 input clocks, SSG resampled 2:9). The output must equal ymfm's
 * ym2610::generate() sample for sample (tools/check_ym2610.py).
 *
 * Exact shortcuts (same results, less work):
 *  - SSG: while no channel can produce a non-zero amplitude (amplitude 0 and
 *    envelope off on all three), its counters are not clocked one by one;
 *    the pending clocks are applied in closed form before the next SSG
 *    register write or the next audible sample.
 *  - ADPCM-B: nothing is computed while it is stopped with a zero output.
 *  - ADPCM-A: step deltas tabulated from the same arithmetic.
 *  - Register fields read straight from the register array. */
#ifndef KOF_YM2610_H
#define KOF_YM2610_H
#include <stdint.h>

typedef uint8_t (*ym2610_read_fn)(uint32_t address);   /* V-ROM byte */

typedef struct {
    uint32_t phase;
    uint16_t env_att;
    uint8_t env_state, ssg_inv, key_state, keyon_live;
    uint16_t opoffs;
    /* opdata_cache */
    uint32_t phase_step, total_level, block_freq, multiple, eg_sustain;
    int32_t detune;
    uint8_t eg_rate[6];
} ym_op_t;

typedef struct {
    uint16_t choffs;
    int16_t fb[2], fb_in;
    ym_op_t *op[4];
} ym_ch_t;

typedef struct {
    uint32_t playing, nibble, byte, addr;
    int32_t acc, step;
} ym_adpcma_ch_t;

/* ADPCM on the RSP (src/audio/rsp/rsp_mix.S, docs/AUDIO.md P6): with ym2610_t.arec set, the chip keeps only what
 * its status and the V-ROM addresses need (ADPCM-A addresses, nibble, playing, EOS; ADPCM-B position, address,
 * nibble, status) and records, for a batch of up to YM_AREC_N samples, what the decoders need: the nibbles each
 * clock takes, the register writes that change their output, as events at the sample they precede. The decoders
 * (accumulators, steps, ADPCM-B's previous value) live on the RSP, or in ym2610_arec_run (the same in C). The
 * samples' out[0] and out[1] are not written; out[2] (SSG) is.
 * Layout (DMA'd whole; all offsets multiples of 16):
 *   hdr[0] A clocks, hdr[1] the batch sample of the first (the others every 3 samples: env_counter's cadence),
 *   hdr[2] ADPCM-B codes, hdr[3] event halfwords, hdr[4] started (the snapshot is in), hdr[5-7] 0
 *   aclk[t]: bits 4c..4c+3 channel c's nibble at clock t, bit 24 + c: channel c's accumulator to 0 instead (not
 *            playing, or its end), its step kept
 *   bcode[k]: at the k-th sample whose ADPCM-B position passes 0x10000: the nibble (bits 0-3), 0x10: the decoder
 *             restarts first (end with repeat: position 0, accumulators 0, step 127), 0x20: the end without repeat
 *             (accumulators 0, stopped; no nibble)
 *   ev[]: halfwords: sample index (0..n; n: after the batch's last sample), then one of
 *         0x100 | mask: key on (ADPCM-A channels in mask: accumulator and step to 0)
 *         0x200 | c, mul, shf | panL << 8 | panR << 9: channel c's output (mul 0: silent)
 *         0x300 | reset, pos, rate, vol << 7, playing | panL << 1 | panR << 2: ADPCM-B (reset: decoder to its start
 *         values, position included)
 *         at the batch's first record: the state of all seven (the snapshot), so the RSP keeps only the decoders */
#define YM_AREC_N 256
#define YM_AREC_CLK 88
#define YM_AREC_B 272
#define YM_AREC_EV 160
typedef struct {
    uint16_t hdr[8];
    uint32_t aclk[YM_AREC_CLK];
    uint8_t bcode[YM_AREC_B];
    uint16_t ev[YM_AREC_EV];
} __attribute__((aligned(16))) ym_arec_t;
/* the decoders' state (the RSP's, in C) */
typedef struct {
    int32_t acc[6], step[6], mul[6], shf[6], pl[6], pr[6];
    uint32_t pos, rate, vol7, playing, bpl, bpr;
    int32_t prev, bacc, bstep;
} ym_arec_st_t;
void ym2610_arec_st_reset(ym_arec_st_t *st);   /* the chip's reset (and power-on): the decoders' start values */
/* the batch's n samples' ADPCM part (ADPCM-A + ADPCM-B, as out[0] and out[1] of ym2610_generate_ev) */
void ym2610_arec_run(ym_arec_st_t *st, const ym_arec_t *r, uint32_t n, int32_t (*out)[2]);
const uint16_t *ym2610_arec_tables(void);   /* rsp_mix.S: 72 halfwords (s_steps_a[49] at 0, s_step_inc_a[8] at 50,
                                              * the ADPCM-B step scale[8] at 58, padding) */

typedef struct {
    /* FM */
    uint8_t regs[0x200];
    uint32_t lfo_counter; uint8_t lfo_am;
    uint32_t env_counter, total_clocks, active, modified, prepare_count;
    uint32_t prepare_count_pm;        /* ym2610_generate_ev: last lfo_raw_pm */
    ym_op_t op[24];
    ym_ch_t ch[6];
    /* SSG */
    uint8_t ssg_regs[16];
    uint32_t tone_count[3], tone_state[3], env_count, env_state, noise_count, noise_state;
    int32_t ssg_last[3];
    uint32_t ssg_sampindex, ssg_pending;
    uint32_t ssg_lazy_noise, ssg_lazy_env;   /* clocks not yet applied to a counter that cannot change the output */
    /* ADPCM-A */
    uint8_t a_regs[0x30];
    ym_adpcma_ch_t a[6];
    /* ADPCM-B */
    uint8_t b_regs[0x10];
    uint32_t b_status, b_nibble, b_byte, b_dummy, b_pos, b_addr;
    int32_t b_acc, b_prev, b_step;
    /* timers, status and IRQ (fm_engine_base / ym2610, MAME's ymfm glue);
     * times in input clocks (8 MHz) since power-on */
    uint64_t now;                     /* time of the current access (caller) */
    uint64_t t_expire[2];             /* timer A, B expiry; YM_NEVER if off */
    /* changes with t_expire (a cache of ym2610_next_timer can check it: neo_sched.c head()). t_expire is an
     * absolute input clock, written only by update_timer (mode register 0x27 writes: enable / disable; a timer's
     * expiry, which restarts it) and ym2610_init (power-on, and ym2610_reset: the 68000's and the watchdog's
     * resets), each of which steps t_gen. Nothing else moves it: the prescaler is fixed (x 6, ymfm's ym2610 has no
     * 0x2d-0x2f), the period registers 0x24-0x26 are read only when a timer starts, the flag resets (0x27 bits
     * 4-5) and the IRQ only touch the status */
    uint32_t t_gen;
    uint8_t status, irq, t_running[2];
    uint8_t eos, flag_mask;           /* ym2610 m_eos_status, m_flag_mask */
    /* chip */
    uint16_t address;
    int32_t last_fm[2];
    ym2610_read_fn read;
    /* optional (ym2610_set_read_line): the 256-byte line L of the V-ROM,
     * p[i] == read((L << 8) + i), valid until the next read or read_line */
    const uint8_t *(*read_line)(uint32_t line);
    /* optional (the caller's; ym2610_reset keeps them): ADPCM on the RSP, the batch being recorded and the index in
     * it of the next sample (the caller sets it when it starts a batch; generation advances it) */
    ym_arec_t *arec;
    uint32_t arec_i;
    /* optional (the caller's; ym2610_reset keeps it): ssg_unwritten_ok set, ym2610_generate_ev_block leaves the
     * SSG slots (out[i][2]) of a silent SSG unwritten and reports the first of them in ssg_unwritten (m: none);
     * their value is 0 */
    uint32_t ssg_unwritten_ok, ssg_unwritten;
} ym2610_t;

void ym2610_init(ym2610_t *y, ym2610_read_fn read);   /* constructor + reset() */
void ym2610_reset(ym2610_t *y);   /* reset() alone (machine reset) */
/* the block path (ym2610_generate_ev_block) reads ADPCM-A bytes through it */
void ym2610_set_read_line(ym2610_t *y, const uint8_t *(*read_line)(uint32_t line));
void ym2610_write(ym2610_t *y, uint32_t offset, uint8_t data);   /* ports 0-3 */
/* one output sample: out[0], out[1] = FM+ADPCM left/right, out[2] = SSG */
void ym2610_generate(ym2610_t *y, int32_t out[3]);
/* FM output stage on the RSP (src/audio/rsp/rsp_fm.S): everything but
 * output_4op, which the RSP runs from the 36-halfword record; out[0..1] =
 * ADPCM sums, out[2] = SSG. ym2610_rsp_tables(): the 1232-byte table blob. */
void ym2610_generate_split(ym2610_t *y, int32_t out[3], uint16_t rec[36]);
const uint16_t *ym2610_rsp_tables(void);
const uint16_t *ym2610_rspv_tables(void);   /* rsp_fmv.S: 904 halfwords */
const uint32_t *ym2610_increment_table(void);   /* s_increment_table[64] */

/* FM split by events (model of the FM engine on the RSP): the CPU keeps the
 * registers, the operator caches (cache_operator_data), the key-on latches
 * and the LFO, and sends per sample only what changed; the engine
 * (ym2610_fmeng.c) keeps phases, envelopes, feedback and the output. */
typedef struct {
    uint32_t step;                    /* phase step, PM already applied */
    uint16_t total_level, eg_sustain;
    uint8_t eg_rate[4];               /* attack, decay, sustain, release */
    uint8_t am_en, ssg, key;          /* R(0x60) bit 7, R(0x90) & 15, keyon_live != 0 */
} ym_fmev_op_t;
typedef struct {
    uint8_t prepare;                  /* op[], ctl[] valid: run op_prepare */
    uint8_t steps;                    /* step[] valid (LFO PM changed) */
    uint8_t lfo_am_set; uint8_t lfo_am;
    uint16_t ctl[4];                  /* alg | fb << 3 | am_shift << 6 | panL << 8 | panR << 9 */
    ym_fmev_op_t op[16];              /* slot * 4 + k */
    uint32_t step[16];
} ym_fmev_t;
/* one sample: like ym2610_generate_split, but the FM part goes to ev
 * (returns nonzero if ev carries anything); out[0..1] ADPCM, out[2] SSG */
int ym2610_generate_ev(ym2610_t *y, int32_t out[3], ym_fmev_t *ev);
/* n samples of ym2610_generate_ev with no access in between (each part over
 * the whole block): cb(ctx, i, ev) for each sample i whose event carries
 * something (ev is reused); a nonzero return ends the block after sample i.
 * Returns the number of samples generated (out[0..m-1]). */
uint32_t ym2610_generate_ev_block(ym2610_t *y, uint32_t n, int32_t (*out)[3], ym_fmev_t *ev,
                                  int (*cb)(void *ctx, uint32_t i, const ym_fmev_t *ev), void *ctx);
/* the engine side (to run on the RSP): state, init (= after ym2610_init),
 * one sample (ev may be NULL when ym2610_generate_ev returned 0); fm[0..1]
 * = FM left/right, not clamped */
typedef struct {
    uint32_t phase[16], step[16];
    uint16_t env_att[16], total_level[16], eg_sustain[16];
    uint8_t env_state[16], ssg_inv[16], key_state[16], eg_rate[16][4], am_en[16], ssg[16];
    int16_t fb[4][2], fb_in[4];
    uint16_t ctl[4];
    uint32_t env_counter, active;
    uint8_t lfo_am;
} ym_fmeng_t;
void ym2610_fmeng_init(ym_fmeng_t *e);
/* with ym2610_reset (a machine reset): not ym2610_fmeng_init, which also
 * clears the envelope counter the chip keeps */
void ym2610_fmeng_reset(ym_fmeng_t *e);
void ym2610_fmeng_sample(ym_fmeng_t *e, const ym_fmev_t *ev, int32_t fm[2]);

/* Timers (exact, from ymfm + MAME 0.264's ym_generic_device): the caller
 * keeps y->now at the time of each access (input clocks since power-on) and,
 * as MAME's update_streams(), generates every output sample due before an
 * access (ym2610_samples_due). When ym2610_next_timer() <= the time reached,
 * it calls ym2610_timer_expired() at that time (y->now = the expiry). y->irq
 * is the IRQ line. */
#define YM_NEVER UINT64_MAX
uint8_t ym2610_read(ym2610_t *y, uint32_t offset);   /* ports 0-3 */
static inline uint64_t ym2610_next_timer(const ym2610_t *y)
{ return y->t_expire[0] < y->t_expire[1] ? y->t_expire[0] : y->t_expire[1]; }
void ym2610_timer_expired(ym2610_t *y, uint32_t tnum);
/* samples MAME's sound stream (55555 Hz, HZ_TO_ATTOSECONDS, restarting each
 * second) has generated by time t (input clocks at 8 MHz) */
uint64_t ym2610_samples_due(uint64_t t);

#define YM2610_RATE_DIV 144   /* output rate = clock / 144 (8 MHz: 55555 Hz) */
#endif
