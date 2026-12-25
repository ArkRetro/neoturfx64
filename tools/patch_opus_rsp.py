#!/usr/bin/env python3
"""Write a copy of the pinned libdragon's src/audio/libopus_rsp.c whose RSP
IMDCT runs any CELT mode the RSP microcode can hold, not only 48 kHz with
960-sample frames (docs/AUDIO.md §9.5).

libdragon's file has two hand-written FFT plans, fft_480 and fft_60 (the long
and short blocks of 48 kHz / 960), and picks one with `nfft == 480 ? fft_480
: fft_60`. The microcode itself (rsp_opus_imdct.S, the butterflies, pre- and
post-rotation) takes N, the number of bands, the shift and a plan as
arguments. This copy builds the plan of each kiss_fft state from the state's
own factors, as opus_fft_impl (opus/kiss_fft.c) walks them: one pass per
factor, from the last to the first, with stride = fstride << shift,
m = the factor's m, n = fstride, mm = the previous factor's m; the
pre-rotation's 8 start angles and step for N/2 = 2 * nfft, and the
post-rotation's for N = 4 * nfft. The constants of each pass are libdragon's
own macros. kof_opus_plan_selftest() rebuilds the two plans of 48 kHz / 960
this way and compares them with libdragon's tables, which stay in the file.

The microcode's limits stay: N/2 values a multiple of 8 per band (the
pre-rotation's compaction), the window's overlap a multiple of 8 and < 256,
radix 2 only after a radix 4 with m = 4 (as kf_bfly2 asserts). A mode that
breaks them fails the asserts.

  patch_opus_rsp.py LIBDRAGON_SRC/src/audio/libopus_rsp.c OUT.c"""
import sys

src, out = sys.argv[1], sys.argv[2]
s = open(src).read()
import os, re
dsp = open(os.path.join(os.path.dirname(src), 'rsp_opus_dsp.S')).read()
window2 = [int(v) for v in re.search(r'WINDOW2: \.half ([^\n]*)', dsp).group(1).split(',')]
assert len(window2) == 120 and re.search(r'#define OVERLAP\s+120', dsp)

def rep(old, new, count=1):
    global s
    assert s.count(old) == count, (old, s.count(old))
    s = s.replace(old, new)

rep("    data_cache_hit_writeback_invalidate(fft_60, sizeof(fft_60));\n"
    "    data_cache_hit_writeback_invalidate(fft_480, sizeof(fft_480));\n}\n",
    "    data_cache_hit_writeback_invalidate(fft_60, sizeof(fft_60));\n"
    "    data_cache_hit_writeback_invalidate(fft_480, sizeof(fft_480));\n}\n" + r'''
/* KOF98 (tools/patch_opus_rsp.py): the plan of any kiss_fft state, from its factors. */
static int kof_plan_build(const kiss_fft_state *st, opus_fft_pass_t *p, int max)
{
    const int shift = st->shift > 0 ? st->shift : 0;
    const int NB = st->nfft << shift;          /* the base FFT the twiddles are for */
    const int NH = 2 * st->nfft;               /* N/2 of the IMDCT */
    const int NM = 4 * st->nfft;               /* N of the IMDCT */
    int fstride[MAXFACTORS + 1], L = 0, m, k = 0;
    fstride[0] = 1;
    do { int f = st->factors[2*L]; m = st->factors[2*L+1]; fstride[L+1] = fstride[L] * f; L++; } while (m != 1);
    assert(L + 2 <= max);
    /* pre-rotation: angle (i + 1/8) * 65536 / (N/2), rounded; step 8 * 65536 / (N/2), rounded */
    p[k] = (opus_fft_pass_t){ .func_rdram = PhysicalAddr(rsp_opus_fft_prerot.code) };
    for (int i = 0; i < 8; i++)
        p[k].consts[0][i] = (uint16_t)(((8*i + 1) * 8192 * 2 + NH) / (2 * NH));
    p[k].consts[1][0] = (uint16_t)((2 * 524288 + NH) / (2 * NH));
    k++;
    m = st->factors[2*L-1];
    for (int i = L - 1; i >= 0; i--) {
        int m2 = i ? st->factors[2*i-1] : 1, f = st->factors[2*i], stride = fstride[i] << shift, n = fstride[i];
        switch (f) {
        case 2:
            assert(m == 4);
            p[k] = (opus_fft_pass_t){ KF_BFLY2(stride, NB), .stride = 0, .m = m, .n = n, .mm = 0 };
            break;
        case 3:
            p[k] = (opus_fft_pass_t){ KF_BFLY3(stride, NB), .stride = stride, .m = m, .n = n, .mm = m2 };
            break;
        case 4:
            if (m == 1) p[k] = (opus_fft_pass_t){ KF_BFLY4M1(stride, NB), .stride = stride, .m = m, .n = n, .mm = m2 };
            else        p[k] = (opus_fft_pass_t){ KF_BFLY4(stride, NB),   .stride = stride, .m = m, .n = n, .mm = m2 };
            break;
        case 5:
            p[k] = (opus_fft_pass_t){ KF_BFLY5(stride, NB), .stride = stride, .m = m, .n = n, .mm = m2 };
            break;
        default:
            assertf(0, "opus fft radix %d", f);
        }
        k++;
        m = m2;
    }
    p[k] = (opus_fft_pass_t){
        .consts = { KF_POSTROT_TWIDDLE1(NM), KF_POSTROT_TWIDDLE2(NM), KF_POSTROT_TWINCR1(NM), KF_POSTROT_TWINCR2(NM) },
        .func_rdram = PhysicalAddr(rsp_opus_fft_postrot.code),
        .n = NM / 2,
    };
    k++;
    for (int i = 0; i < k; i++) p[i].next_pass_rdram = i + 1 < k ? PhysicalAddr(&p[i+1]) : 0;
    return k;
}

#define KOF_MAX_PASSES 8
static struct { const kiss_fft_state *st; opus_fft_pass_t *plan; } kof_plans[16];
static opus_fft_pass_t *kof_plan(const kiss_fft_state *st)
{
    int i;
    for (i = 0; i < 16 && kof_plans[i].st; i++)
        if (kof_plans[i].st == st) return kof_plans[i].plan;
    assertf(i < 16, "too many opus fft plans");
    opus_fft_pass_t *p = memalign(16, KOF_MAX_PASSES * sizeof(opus_fft_pass_t));
    kof_plan_build(st, p, KOF_MAX_PASSES);
    data_cache_hit_writeback_invalidate(p, KOF_MAX_PASSES * sizeof(opus_fft_pass_t));
    kof_plans[i].st = st; kof_plans[i].plan = p;
    return p;
}

/* KOF98: builds at boot the FFT plans a stream of `frame` samples per frame uses, so that no decode allocates while
 * the game runs (kof_audio.c, reserve). celt_synthesis takes the IMDCT shift maxLM - LM for a long block and maxLM
 * for the short ones of a transient frame, LM being the frame's (shortMdctSize << LM == frame, celt_decode_with_ec) */
void kof_opus_reserve_plans(const void *m, int frame)
{
    const OpusCustomMode *mode = m;
    int LM = 0;
    while (LM <= mode->maxLM && mode->shortMdctSize << LM != frame) LM++;
    assertf(LM <= mode->maxLM, "Opus frame %d not in the mode", frame);
    kof_plan(mode->mdct.kfft[mode->maxLM - LM]);
    kof_plan(mode->mdct.kfft[mode->maxLM]);
}

/* The plans built for 48 kHz / 960 against libdragon's tables: returns the number of differing bytes. */
int kof_opus_plan_selftest(void)
{
    int err, bad = 0;
    OpusCustomMode *mode = opus_custom_mode_create(48000, 960, &err);
    assert(err == OPUS_OK);
    const mdct_lookup *l = &mode->mdct;
    opus_fft_pass_t p[KOF_MAX_PASSES];
    int n480 = kof_plan_build(l->kfft[0], p, KOF_MAX_PASSES);
    assert(n480 == 7);
    for (int i = 0; i < 7; i++) {
        p[i].next_pass_rdram = fft_480[i].next_pass_rdram;
        const uint8_t *a = (const uint8_t *)&p[i], *b = (const uint8_t *)&fft_480[i];
        for (int j = 0; j < (int)sizeof p[i]; j++) if (a[j] != b[j]) { if (bad < 8) debugf("opus plan 480 pass %d byte %d: %02x %02x\n", i, j, a[j], b[j]); bad++; }
    }
    int n60 = kof_plan_build(l->kfft[3], p, KOF_MAX_PASSES);
    assert(n60 == 5);
    for (int i = 0; i < 5; i++) {
        p[i].next_pass_rdram = fft_60[i].next_pass_rdram;
        const uint8_t *a = (const uint8_t *)&p[i], *b = (const uint8_t *)&fft_60[i];
        for (int j = 0; j < (int)sizeof p[i]; j++) if (a[j] != b[j]) { if (bad < 8) debugf("opus plan 60 pass %d byte %d: %02x %02x\n", i, j, a[j], b[j]); bad++; }
    }
    opus_custom_mode_destroy(mode);
    return bad;
}

/* KOF98: the RSP IMDCT of a mode against libopus' C one (clt_mdct_backward_c), on random input, for the long
 * and the short blocks as celt_synthesis calls them. Prints the largest difference and the SNR. */
void kof_opus_imdct_selftest(int fs, int frame)
{
    int err;
    OpusCustomMode *mode = opus_custom_mode_create(fs, frame, &err);
    assert(err == OPUS_OK);
    const mdct_lookup *l = &mode->mdct;
    int overlap = mode->overlap;
    kiss_fft_scalar *in = memalign(16, frame * 4), *oc = memalign(16, (frame + overlap) * 4), *orr = memalign(16, (frame + overlap) * 4);
    uint32_t seed = 12345;
    for (int k = 0; k < 2; k++) {
        int B = k ? mode->nbShortMdcts : 1, shift = k ? mode->maxLM : 0, NB = k ? mode->shortMdctSize : frame;
        int32_t md = 0; double e = 0, r = 0;
        for (int rep = 0; rep < 8; rep++) {
            for (int i = 0; i < frame; i++) { seed = seed * 1103515245u + 12345u; in[i] = ((int32_t)(seed >> 8) >> 8) << 1; }
            for (int i = 0; i < frame + overlap; i++) { seed = seed * 1103515245u + 12345u; oc[i] = orr[i] = ((int32_t)(seed >> 8) >> 10); }
            data_cache_hit_writeback_invalidate(orr, (frame + overlap) * 4);
            for (int b = 0; b < B; b++) clt_mdct_backward_c(l, &in[b], oc + NB * b, mode->window, overlap, shift, B, 0);
            rsp_clt_mdct_backward(l, in, orr, mode->window, overlap, shift, B, B, NB, 0);
            rspq_wait();
            data_cache_hit_invalidate(orr, (frame + overlap) * 4);
            for (int i = 0; i < frame + overlap; i++) {
                int32_t d = orr[i] - oc[i]; if (d < 0) d = -d; if (d > md) md = d;
                e += (double)d * d; r += (double)oc[i] * oc[i];
            }
        }
        debugf("KOF OPUS IMDCT %d Hz / %d %s: nfft %d, max_abs_diff %ld, snr %.1f dB\n", fs, frame, k ? "short" : "long",
               l->kfft[shift]->nfft, (long)md, e ? 10 * log10(r / e) : 999.0);
    }
    free(in); free(oc); free(orr);
}
''')

# KOF98: the decoder's freq buffer is uncached (tools/patch_libopus.py): no cache lines to write back
rep("    data_cache_hit_writeback_invalidate(in, N*2*stride); // FIXME: maybe *stride is wrong?\n",
    "    if (in == CachedAddr(in))\n        data_cache_hit_writeback_invalidate(in, N*2*stride); // FIXME: maybe *stride is wrong?\n")
rep("        PhysicalAddr(l->kfft[shift]->nfft == 480 ? fft_480 : fft_60),\n",
    "        PhysicalAddr(kof_plan(l->kfft[shift])),\n")
# KOF98: the window table follows the window it was made from (the self-test runs two modes)
rep("    static int16_t *rsp_window = NULL;\n    if (!rsp_window) {\n",
    "    static int16_t *rsp_window = NULL;\n    static const opus_val16 *rsp_window_src = NULL;\n"
    "    if (rsp_window_src != window) {\n        if (rsp_window) free_uncached(rsp_window);\n        rsp_window_src = window;\n")
rep("""      celt_sig *mem, int accum)
{
""", """      celt_sig *mem, int accum)
{
   if (coef[1] != 0) {   /* KOF98: a mode below 40 kHz, whose de-emphasis libdragon's RSP does not have (see kof_opus_finish) */
      assert(!kof_deemph.pending && !kof_rspd.pending && accum == 0 && downsample == 1);
      opus_val16 *out = kof_dst ? kof_dst : pcm;
      kof_target = kof_dst; kof_dst = NULL;
      if (C == 1) {
         /* a mono stream (the music's mono mode, docs/AUDIO.md 9.9): rsp_deemph runs it as two equal channels (the
          * same input and the same state on both, mem[1] being unused by a mono decoder), so the PCM comes out as
          * stereo with both channels equal to libopus' mono de-emphasis: 2 N samples, which the caller's buffer
          * holds (a samplebuffer of 32 bits per sample: kof_audio.c's ring, the tests) */
         assertf(N % 64 == 0 && N / 64 < 256 && PhysicalAddr(out) % 8 == 0 && !kof_opus_deemph_cpu, "mono de-emphasis N=%d", N);
         mem[1] = mem[0];
         celt_sig *in2[2] = { in[0], in[0] };
         kof_rsp_deemph(in2, out, N, coef, mem, kof_opus_deemph_check ? kof_dbg_mem : NULL);
         kof_rspd = (typeof(kof_rspd)){ 1, { in[0], in[0] }, out, N, coef, mem };
         return;
      }
      if (C == 2 && N % 64 == 0 && N / 64 < 256 && PhysicalAddr(out) % 8 == 0 && !kof_opus_deemph_cpu) {
         kof_rsp_deemph(in, out, N, coef, mem, kof_opus_deemph_check ? kof_dbg_mem : NULL);
         kof_rspd = (typeof(kof_rspd)){ 1, { in[0], in[1] }, out, N, coef, mem };
         return;
      }
      kof_deemph = (typeof(kof_deemph)){ 1, { in[0], C > 1 ? in[1] : NULL }, out, N, C, coef, mem };
      return;
   }
""")
rep("static void fft_init(void);\n", """static void fft_init(void);

/* KOF98 (tools/patch_opus_rsp.py). De-emphasis below 40 kHz: libopus uses a two-tap filter there (coef[1] != 0,
 * opus/modes.c), libdragon's RSP microcode only the one-tap filter of 48 kHz (0.85). For stereo,
 * rsp_opus_deemphasis queues src/audio/rsp/rsp_deemph.S (libopus' deemphasis() on the RSP, the same output bit for
 * bit) behind the frame's other RSP work in the highpri queue; otherwise (mono, or kof_opus_deemph_cpu) it leaves
 * the frame's de-emphasis pending and kof_opus_finish() runs it on the CPU (libopus' deemphasis(), or
 * kof_deemph_stereo2 with the same result). kof_opus_finish() waits for the RSP's highpri queue (outside the
 * decoder's highpri section, so the lowpri queue, e.g. graphics, is not waited for). It must run before the next
 * decode of the same stream (that decode moves the synthesis buffer) and before the PCM is read.
 * kof_opus_set_dst(dst): the next frame's PCM goes to dst (N stereo samples) instead of the decoder's output buffer;
 * kof_opus_target() is the dst of the pending frame (NULL: the decoder's buffer). The program calls
 * kof_opus_cancel_dst() after the decode call, in case it decoded no frame. */
extern void deemphasis(celt_sig *in[], opus_val16 *pcm, int N, int C, int downsample, const opus_val16 *coef,
      celt_sig *mem, int accum);
static struct { int pending; celt_sig *in[2]; opus_val16 *pcm; int N, C; const opus_val16 *coef; celt_sig *mem; } kof_deemph;
static struct { int pending; celt_sig *in[2]; opus_val16 *out; int N; const opus_val16 *coef; celt_sig *mem; } kof_rspd;
static opus_val16 *kof_dst, *kof_target;
int kof_opus_deemph_cpu;   /* 1: the de-emphasis on the CPU (measurements) */
int kof_opus_deemph_check;   /* see kof_opus_finish */
static celt_sig *kof_dbg_mem;   /* the state the RSP read, copied by it (uncached; kof_opus_deemph_check) */
void kof_opus_set_dst(opus_val16 *dst) { kof_dst = dst; kof_target = NULL; }
void kof_opus_cancel_dst(void) { kof_dst = NULL; }   /* after the decode: a dst no frame took */
opus_val16 *kof_opus_target(void) { return kof_target; }
int kof_opus_pending(void) { return kof_deemph.pending || kof_rspd.pending; }
uint32_t kof_opus_wait_ticks;   /* the CPU's wait for the RSP in kof_opus_finish, for the measurements */
DEFINE_RSP_UCODE(rsp_deemph);
static uint32_t kof_deemph_id;
/* rsp_deemph's command: N stereo samples from in[0], in[1] (int32) to out (int16, interleaved), state in mem; the
 * state as read is copied to dbg (16 bytes, uncached) unless NULL. Two channels, N a multiple of 64, out and mem
 * 8-aligned. Coefficients: 2*coef[0] and 2*coef[3] as unsigned 16 bits, 2*coef[1] as signed (asserted). */
static void kof_rsp_deemph(celt_sig *in[], opus_val16 *out, int N, const opus_val16 *coef, celt_sig *mem, celt_sig *dbg)
{
   assert(kof_deemph_id && N % 64 == 0 && N / 64 > 0 && N / 64 < 256);
   assert(PhysicalAddr(in[0]) % 8 == 0 && PhysicalAddr(in[1]) % 8 == 0 && PhysicalAddr(out) % 8 == 0 && PhysicalAddr(mem) % 8 == 0);
   assert(coef[0] > 0 && coef[1] < 0 && coef[1] >= -16384 && coef[3] > 0);
   data_cache_hit_writeback_invalidate(mem, 2 * sizeof(celt_sig));
   if (CachedAddr(out) == (void *)out) data_cache_hit_writeback_invalidate(out, N * 2 * sizeof(opus_val16));
   rspq_write(kof_deemph_id, 0x0, PhysicalAddr(in[0]), PhysicalAddr(in[1]) | ((N / 64) << 24), PhysicalAddr(out),
              PhysicalAddr(mem), ((uint32_t)(uint16_t)(2 * coef[0]) << 16) | (uint16_t)(2 * coef[1]),
              (uint16_t)(2 * coef[3]), dbg ? PhysicalAddr(dbg) : 0);
}
/* deemphasis() of the custom modes' two-tap filter (coef[1] != 0), stereo, downsample 1, no accum: both channels
 * in one pass and without the scratch buffer; the same operations, in the same order, on the same values */
/* MULT16_32_Q15(a, b) (OPUS_FAST_INT64: bits 15..46 of the 64-bit product) from mult's hi and lo, without building
 * the 64-bit value; the three instructions after mfhi keep the VR4300's hi/lo hazard inside the asm */
static inline __attribute__((always_inline)) int32_t kof_q15(int32_t a, int32_t b)
{
   int32_t r, lo, hi;
   __asm__("mult %3,%4\\n\\tmflo %1\\n\\tmfhi %2\\n\\tsrl %1,%1,15\\n\\tsll %2,%2,17\\n\\tor %0,%1,%2"
           : "=r"(r), "=&r"(lo), "=&r"(hi) : "r"(a), "r"(b) : "hi", "lo");
   return r;
}
/* SHL32(MULT16_32_Q15(a, b), 2) but for its two lowest bits (product bits 13 and 14 there instead of 0): the
 * de-emphasis adds 2048 and shifts it right by 12 (SIG2WORD16), which those bits cannot reach */
static inline __attribute__((always_inline)) int32_t kof_q13(int32_t a, int32_t b)
{
   int32_t r, lo, hi;
   __asm__("mult %3,%4\\n\\tmflo %1\\n\\tmfhi %2\\n\\tsrl %1,%1,13\\n\\tsll %2,%2,19\\n\\tor %0,%1,%2"
           : "=r"(r), "=&r"(lo), "=&r"(hi) : "r"(a), "r"(b) : "hi", "lo");
   return r;
}
static inline __attribute__((always_inline)) opus_val16 kof_sig2word16(int32_t v)
{
   v = (int32_t)((uint32_t)v + 2048) >> 12;   /* PSHR32(x, SIG_SHIFT) */
   if ((uint32_t)(v + 32768) > 65535u) v = v < 0 ? -32768 : 32767;
   return (opus_val16)v;
}
static void kof_deemph_stereo2(celt_sig *in[], opus_val16 *pcm, int N, const opus_val16 *coef, celt_sig *mem)
{
   const int32_t coef0 = coef[0], coef1 = coef[1], coef3 = coef[3];
   const celt_sig *x0 = in[0], *x1 = in[1];
   celt_sig m0 = mem[0], m1 = mem[1];
   _Static_assert(VERY_SMALL == 0, "fixed point");
   for (int j = 0; j < N; j++)
   {
      celt_sig a0 = x0[j], a1 = x1[j];
      celt_sig t0 = (int32_t)((uint32_t)a0 + (uint32_t)m0), t1 = (int32_t)((uint32_t)a1 + (uint32_t)m1);
      m0 = (int32_t)((uint32_t)kof_q15(coef0, t0) - (uint32_t)kof_q15(coef1, a0));
      m1 = (int32_t)((uint32_t)kof_q15(coef0, t1) - (uint32_t)kof_q15(coef1, a1));
      pcm[2*j]   = kof_sig2word16(kof_q13(coef3, t0));
      pcm[2*j+1] = kof_sig2word16(kof_q13(coef3, t1));
   }
   mem[0] = m0; mem[1] = m1;
}
/* kof_opus_deemph_check: each frame also through libopus' deemphasis(); kof_opus_deemph_diffs counts the samples
 * (and final states) where the two differ (the music test's decode check) */
uint32_t kof_opus_deemph_diffs, kof_opus_deemph_samples;
void kof_opus_finish(void)
{
   if (kof_rspd.pending) {
      uint32_t t0 = TICKS_READ();
      rspq_highpri_sync();   /* the decoder's RSP work, the de-emphasis last, is all in the highpri queue */
      kof_opus_wait_ticks += TICKS_READ() - t0;
      int N = kof_rspd.N;
      opus_val16 *out = kof_rspd.out;
      if (CachedAddr(out) == (void *)out) data_cache_hit_writeback_invalidate(out, N * 2 * sizeof(opus_val16));
      if (kof_opus_deemph_check) {
         static opus_val16 ref[2 * 1024];
         celt_sig m[2] = { kof_dbg_mem[0], kof_dbg_mem[1] };
         const celt_sig *mu = UncachedAddr(kof_rspd.mem);
         assert(N <= 1024);
         deemphasis(kof_rspd.in, ref, N, 2, 1, kof_rspd.coef, m, 0);
         for (int i = 0; i < 2 * N; i++) kof_opus_deemph_diffs += ref[i] != out[i];
         kof_opus_deemph_diffs += m[0] != mu[0] || m[1] != mu[1];
         kof_opus_deemph_samples += 2 * N;
      }
      kof_rspd.pending = 0;
      return;
   }
   if (!kof_deemph.pending) return;
   uint32_t t0 = TICKS_READ();
   rspq_highpri_sync();   /* the decoder's RSP work is all in the highpri queue (celt_decoder.c) */
   kof_opus_wait_ticks += TICKS_READ() - t0;
   for (int c = 0; c < kof_deemph.C; c++) data_cache_hit_invalidate(kof_deemph.in[c], kof_deemph.N * sizeof(celt_sig));
   opus_val16 *pcm = kof_deemph.pcm;
   if (kof_deemph.C == 2) {
      if (kof_opus_deemph_check) {
         static opus_val16 ref[2 * 1024];
         celt_sig mem[2] = { kof_deemph.mem[0], kof_deemph.mem[1] };
         assert(kof_deemph.N <= 1024);
         deemphasis(kof_deemph.in, ref, kof_deemph.N, 2, 1, kof_deemph.coef, mem, 0);
         kof_deemph_stereo2(kof_deemph.in, pcm, kof_deemph.N, kof_deemph.coef, kof_deemph.mem);
         for (int i = 0; i < 2 * kof_deemph.N; i++) kof_opus_deemph_diffs += ref[i] != pcm[i];
         kof_opus_deemph_diffs += mem[0] != kof_deemph.mem[0] || mem[1] != kof_deemph.mem[1];
         kof_opus_deemph_samples += 2 * kof_deemph.N;
      } else kof_deemph_stereo2(kof_deemph.in, pcm, kof_deemph.N, kof_deemph.coef, kof_deemph.mem);
   } else deemphasis(kof_deemph.in, pcm, kof_deemph.N, kof_deemph.C, 1, kof_deemph.coef, kof_deemph.mem, 0);
   kof_deemph.pending = 0;
}

/* rsp_deemph against libopus' deemphasis() and kof_deemph_stereo2 on random input of the whole 32-bit range and of
 * smaller ranges, with random states, `trials` frames of 512 in the mode fs/frame. Returns the number of
 * differing values (PCM samples and final states) against deemphasis(); prints both counts. Uses the lowpri
 * queue and waits for it. */
int kof_opus_deemph_selftest(int fs, int frame, int trials)
{
   int err, N = 512, bad = 0, bad2 = 0;
   OpusCustomMode *mode = opus_custom_mode_create(fs, frame, &err);
   assert(err == OPUS_OK && mode->preemph[1] != 0);
   celt_sig *x[2] = { malloc_uncached(N * 4), malloc_uncached(N * 4) }, *mem = malloc_uncached(16);
   opus_val16 *out = malloc_uncached(N * 4);
   static opus_val16 ref[2 * 512], ref2[2 * 512];
   uint32_t seed = 0x4B4F4639, ticks = 0;
   for (int t = 0; t < trials; t++) {
      int sh = (t % 4) * 6;   /* the whole range, then values of 26, 20 and 14 bits */
      for (int c = 0; c < 2; c++)
         for (int i = 0; i < N; i++) { seed = seed * 1664525u + 1013904223u; x[c][i] = (int32_t)seed >> sh; }
      if (t % 8 == 5)   /* runs at the extremes of the range */
         for (int i = 0; i < N; i++) { seed = seed * 1664525u + 1013904223u; x[0][i] = (seed >> 31) ? INT32_MAX - (int32_t)(seed & 255) : INT32_MIN + (int32_t)(seed & 255); x[1][i] = -x[0][i]; }
      seed = seed * 1664525u + 1013904223u; celt_sig m0 = (int32_t)seed >> sh;
      seed = seed * 1664525u + 1013904223u; celt_sig m1 = (int32_t)seed >> sh;
      celt_sig ma[2] = { m0, m1 }, mb[2] = { m0, m1 };
      mem[0] = m0; mem[1] = m1;
      rspq_wait();
      uint32_t t0 = TICKS_READ();
      kof_rsp_deemph(x, out, N, mode->preemph, mem, NULL);
      rspq_wait();
      ticks += TICKS_READ() - t0;
      deemphasis(x, ref, N, 2, 1, mode->preemph, ma, 0);
      kof_deemph_stereo2(x, ref2, N, mode->preemph, mb);
      for (int i = 0; i < 2 * N; i++) { bad += ref[i] != out[i]; bad2 += ref2[i] != out[i]; }
      bad += ma[0] != mem[0] || ma[1] != mem[1];
      bad2 += mb[0] != mem[0] || mb[1] != mem[1];
      if (bad && t < 4) debugf("KOF DEEMPH trial %d: first diffs out %d/%d ref %d mem %ld %ld ref %ld %ld\\n", t, out[0], out[1], ref[0], (long)mem[0], (long)mem[1], (long)ma[0], (long)ma[1]);
   }
   debugf("KOF DEEMPH SELFTEST %d Hz/%d coef %d %d %d: %d frames of %d, differ from deemphasis() %d, from kof_deemph_stereo2 %d; %lu us per frame (command and wait)\\n",
          fs, frame, mode->preemph[0], mode->preemph[1], mode->preemph[3], trials, N, bad, bad2, (unsigned long)(TICKS_TO_US((uint64_t)ticks) / trials));
   free_uncached(x[0]); free_uncached(x[1]); free_uncached(mem); free_uncached(out);
   opus_custom_mode_destroy(mode);
   return bad;
}

/* KOF98: the dual comb filter's squared window. rsp_opus_dsp.S holds the one of 48 kHz / 960 (WINDOW2, 120 values)
 * and walks it for the overlap's samples; this writes the squared window of the given mode (MULT16_16_Q15 of
 * mode->window, as comb_filter() in opus/celt.c) over its start in the overlay's data segment in RDRAM, which the
 * RSP loads each time it switches to the overlay. Call it with the RSP idle, before the first decode. */
static const int16_t kof_window2_48k[120] = { """ + ', '.join(map(str, window2)) + """ };
void kof_opus_set_comb_window(int fs, int frame)
{
   int err;
   OpusCustomMode *mode = opus_custom_mode_create(fs, frame, &err);
   assert(err == OPUS_OK && mode->overlap <= 120);
   int16_t *d = (int16_t *)rsp_opus_dsp.data;
   int n = (int)((int16_t *)rsp_opus_dsp.data_end - d), k;
   for (k = 0; k + 120 <= n; k++) {
      int i = 0;
      while (i < 120 && d[k+i] == kof_window2_48k[i]) i++;
      if (i == 120) break;
      i = 0;
      while (i < mode->overlap && d[k+i] == (int16_t)MULT16_16_Q15(mode->window[i], mode->window[i])) i++;
      if (i == mode->overlap) break;
   }
   assertf(k + 120 <= n, "opus comb window not found in rsp_opus_dsp's data");
   rspq_wait();
   for (int i = 0; i < mode->overlap; i++) d[k+i] = MULT16_16_Q15(mode->window[i], mode->window[i]);
   data_cache_hit_writeback(d + k, 120 * sizeof(int16_t));
   opus_custom_mode_destroy(mode);
}
""")
rep("        RSP_OPUS_IMDCT_ID = rspq_overlay_register(&rsp_opus_imdct);\n",
    "        RSP_OPUS_IMDCT_ID = rspq_overlay_register(&rsp_opus_imdct);\n"
    "        kof_deemph_id = rspq_overlay_register(&rsp_deemph);   /* KOF98: src/audio/rsp/rsp_deemph.S */\n"
    "        kof_dbg_mem = malloc_uncached(16);\n")
rep('#include "libopus_internal.h"\n', '#include "libopus_internal.h"\n#include "opus/modes.h"\n#include <math.h>\n#include <malloc.h>\n#include <string.h>\n')
open(out, 'w').write('/* Generated by tools/patch_opus_rsp.py from libdragon\'s src/audio/libopus_rsp.c. */\n' + s)
