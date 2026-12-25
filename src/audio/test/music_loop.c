/* kof-music-test.z64 (make -C src/audio kof-music-test.z64 MUSIC=m22):
 * the music loop of kof_audio (docs/AUDIO.md §9) and its CPU cost.
 * 03, 07 and the song's byte go to kof_audio_latch(); the mixer runs at
 * KOF_AUDIO_RATE in blocks of one 59.19 Hz frame of samples. The output of
 * the first pass of the period [s0, s0 + N) is kept and compared with the
 * second pass (after the jump back of kof_audio's reader): the decoder keeps
 * its state across the jump, so the second pass may differ only where the
 * decoder's memory of the end of the period differs from that of the intro's
 * end. Prints the difference per 100 ms and the CPU per frame. */
#include <libdragon.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kof_audio.h"

#ifndef MUSIC
#define MUSIC 0x22
#endif
/* one 59.185606 Hz frame of output (32 kHz: 540; 24 kHz: 404); mixer_poll takes an even count */
#define FRAME ((int)((uint64_t)KOF_AUDIO_RATE * 1000000 / 59185606) & ~1)

/* linked with --wrap rspq_wait: the time the CPU waits for the RSP inside the decoder */
void __real_rspq_wait(void);
static uint64_t rspwait_ticks;
void __wrap_rspq_wait(void) { uint32_t t = TICKS_READ(); __real_rspq_wait(); rspwait_ticks += TICKS_READ() - t; }

#ifdef MUSIC_PROFILE   /* sampling profile: the interrupted PC (C0 EPC) every ~50 us */
#define NPROF 65536
static uint32_t *prof; static volatile int nprof;
static void prof_tick(int ovfl) { (void)ovfl; if (nprof < NPROF) prof[nprof++] = (uint32_t)C0_EPC(); }
static int cmp_u32(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }
#endif

#ifdef MUSIC_DECODE_CHECK
/* The decoder (libdragon's Opus with tools/patch_opus_rsp.py's RSP plans) against the C decoder of the
 * same libopus on the host (audioconv64 -d: m<song>.opus.wav, as big-endian m<song>.ref): the whole file
 * from 0, without the mixer. Prints the correlation per channel and the largest difference. */
#include <samplebuffer.h>
void kof_opus_finish(void);
void kof_opus_set_comb_window(int fs, int frame);
static void decode_check(const char *path, const char *ref) {
    wav64_t w; wav64_open(&w, path);
    kof_opus_set_comb_window(w.wave.frequency, (int)*(const uint32_t *)w.ext);
    extern int kof_opus_deemph_check; extern uint32_t kof_opus_deemph_diffs, kof_opus_deemph_samples;
    kof_opus_deemph_check = 1;   /* kof_opus_finish's de-emphasis against libopus' deemphasis() on every frame */
    w.wave.loop_len = 0;   /* straight through (the music's header loop is for kof_audio's reader) */
    samplebuffer_t sb; int cap = 4096;
    samplebuffer_init(&sb, malloc_uncached(cap * 4), cap);
    samplebuffer_set_bps(&sb, 32);   /* bits per stereo frame */
    samplebuffer_set_waveform(&sb, w.wave.read, w.wave.ctx);
    FILE *f = fopen(ref, "rb");
    if (!f) { debugf("KOF MUSIC TEST FAIL ref %s\n", ref); return; }
    static int16_t r[2 * 1024];
    assert(*(const uint32_t *)w.ext <= 1024);
    double sxy[2] = {0}, sxx[2] = {0}, syy[2] = {0}; int32_t maxd = 0; uint32_t t = 0;
    for (int pos = 0; pos < w.wave.len;) {
        int fr = (int)*(const uint32_t *)w.ext;   /* the frame (wav64_opus_state) */
        int n = w.wave.len - pos < fr ? w.wave.len - pos : fr;
        uint32_t t0 = TICKS_READ();
        int16_t *x = samplebuffer_get(&sb, pos, &n);
        kof_opus_finish();   /* the de-emphasis below 40 kHz (tools/patch_opus_rsp.py) */
        rspq_wait();
        t += TICKS_READ() - t0;
        if (n <= 0 || fread(r, 4, n, f) != (size_t)n) { debugf("KOF MUSIC TEST FAIL read at %d\n", pos); break; }
        for (int i = 0; i < 2 * n; i++) {
            double a = x[i], b = r[i]; int c = i & 1;
            sxy[c] += a * b; sxx[c] += a * a; syy[c] += b * b;
            int32_t d = x[i] - r[i]; if (d < 0) d = -d; if (d > maxd) maxd = d;
        }
        pos += n;
    }
    fclose(f);
    kof_opus_deemph_check = 0;
    debugf("KOF MUSIC DEEMPHASIS CHECK %lu of %lu samples differ from libopus' deemphasis()\n", (unsigned long)kof_opus_deemph_diffs,
           (unsigned long)kof_opus_deemph_samples);
    debugf("KOF MUSIC DECODE CHECK %s: corr L=%.6f R=%.6f max_abs_diff=%ld decode_us_per_second=%lu\n", path,
           sxy[0] / __builtin_sqrt(sxx[0] * syy[0]), sxy[1] / __builtin_sqrt(sxx[1] * syy[1]), (long)maxd,
           (unsigned long)(TICKS_TO_US((uint64_t)t) * w.wave.frequency / w.wave.len));
    wav64_close(&w);
}
#endif

#if defined(MUSIC_MIXER_CHECK) && defined(MUSIC_DECODE_CHECK)
/* The mixer alone: a stereo waveform whose reads copy the host decode (.ref) from RAM, at the mixer's rate
 * (one output sample per input sample), against the same data. No Opus, no ring. */
static int16_t *mref; static int mref_len;
static int mref_ch;
static void mref_read(void *ctx, samplebuffer_t *sbuf, int wpos, int wlen, bool seeking) {
    int16_t *out = samplebuffer_append(sbuf, wlen);
    for (int i = 0; i < wlen; i++) { int k = wpos + i < mref_len ? wpos + i : 0;
        if (mref_ch == 2) { out[2 * i] = mref[2 * k]; out[2 * i + 1] = mref[2 * k + 1]; } else out[i] = mref[2 * k]; }
}
static void mixer_check(const char *ref, int chans) {
    mref_ch = chans;
    FILE *f = fopen(ref, "rb"); fseek(f, 0, SEEK_END); mref_len = (int)(ftell(f) / 4); fseek(f, 0, SEEK_SET);
    if (mref_len > 65536) mref_len = 65536;
    mref = malloc(mref_len * 4); fread(mref, 4, mref_len, f); fclose(f);
    static waveform_t w; w = (waveform_t){.name = "mref", .bits = 16, .channels = chans, .frequency = KOF_AUDIO_RATE, .len = mref_len, .read = mref_read};
    mixer_ch_play(0, &w); mixer_ch_set_vol(0, 1.0f, 1.0f);
    int16_t *b = malloc_uncached(2 * FRAME * sizeof(int16_t)); int bad = 0, first = -1; int32_t maxd = 0;
    for (int pos = 0; pos + FRAME <= mref_len - 64; pos += FRAME) {
        mixer_poll(b, FRAME);
        for (int i = 0; i < 2 * FRAME; i++) {
            int32_t d = b[i] - mref[2 * pos + (chans == 2 ? i : (i & ~1))]; if (d < 0) d = -d;
            if (d > maxd) maxd = d;
            if (d > 2) { bad++; if (first < 0) first = pos + i / 2; }
        }
    }
    mixer_ch_stop(0);
    debugf("KOF MUSIC MIXER CHECK %d channels, %d samples, poll %d: %d values off by more than 2, first at %d, max_abs_diff=%ld\n", chans, mref_len, FRAME, bad, first, (long)maxd);
    free(mref);
    for (int i = 0; i < 4; i++) mixer_poll(b, FRAME);   /* the channel's end */
    free_uncached(b);
}
#endif

int main(void) {
    debug_init_isviewer(); debug_init_usblog();
    dfs_init(DFS_DEFAULT_LOCATION);
    audio_init(KOF_AUDIO_RATE, 4); mixer_init(KOF_AUDIO_MIXER_CHANNELS);
    if (!kof_audio_init()) { debugf("KOF MUSIC TEST FAIL index\n"); for (;;) {} }
    { extern void rsp_opus_init(void); extern int kof_opus_plan_selftest(void);
      rsp_opus_init(); debugf("KOF MUSIC TEST opus plans of 48 kHz/960 against libdragon's: %d bytes differ\n", kof_opus_plan_selftest());
      extern void kof_opus_imdct_selftest(int fs, int frame);
      kof_opus_imdct_selftest(48000, 960); kof_opus_imdct_selftest(24000, 640); kof_opus_imdct_selftest(24000, 512); }
#ifdef MUSIC_DECODE_CHECK
    { char p[32], r[32]; snprintf(p, sizeof p, "rom:/audio/m%02X.wav64", MUSIC); snprintf(r, sizeof r, "rom:/audio/m%02X.ref", MUSIC);
      decode_check(p, r);
#ifdef MUSIC_MIXER_CHECK
      mixer_check(r, 1); mixer_check(r, 2);
#endif
    }
#endif
    char path[32]; snprintf(path, sizeof path, "rom:/audio/m%02X.wav64", MUSIC);
    wav64_t w; wav64_open(&w, path);
    uint32_t len = w.wave.len, per = w.wave.loop_len, freq = (uint32_t)w.wave.frequency, loop = len - per; wav64_close(&w);
    /* positions at the mixer's rate (whole for Opus' 48 kHz frames x 2/3; not for 24 kHz frames of 512 x 4/3) */
#ifdef MUSIC_NATIVE
    /* the song at the mixer's rate, one output sample per sample of the file: the loop check for a rate whose
     * loop point or period is not a whole number of output samples (24 kHz: 512-sample frames x 4/3); the pitch
     * is wrong and the CPU per frame is not the game's */
    kof_audio_test_native_rate(true);
    const uint32_t orate = freq;
#else
    const uint32_t orate = KOF_AUDIO_RATE;
#endif
    uint32_t s0 = (uint32_t)((uint64_t)loop * orate / freq), n = (uint32_t)((uint64_t)per * orate / freq);
    /* the passes are compared only when both start on an output sample */
    const bool check = (uint64_t)loop * orate % freq == 0 && (uint64_t)per * orate % freq == 0;
    if (!check) debugf("KOF MUSIC TEST loop %lu / period %lu are not whole output samples: no loop check (MUSIC_NATIVE=1 checks it)\n",
                       (unsigned long)loop, (unsigned long)per);
    uint32_t end = s0 + 2 * n + FRAME;
    uint32_t len48 = len, loop48 = loop, per48 = per;
    debugf("KOF MUSIC TEST m%02X len=%lu loop=%lu period=%lu s0=%lu n=%lu\n", MUSIC, (unsigned long)len48,
           (unsigned long)loop48, (unsigned long)per48, (unsigned long)s0, (unsigned long)n);
    int16_t *first = malloc(n * 4);
    if (!first) { debugf("KOF MUSIC TEST FAIL memory\n"); for (;;) {} }
    /* the mixer's RSP writes the output to RDRAM and mixer_poll does not invalidate it (the AI's buffers,
     * audio_write_begin, are uncached): an uncached buffer, as those */
    int16_t *buf = malloc_uncached(2 * FRAME * sizeof(int16_t));
    kof_audio_latch(0x03); kof_audio_latch(0x07); kof_audio_latch(MUSIC);
#ifdef MUSIC_PROFILE
    prof = malloc(NPROF * 4); timer_init(); new_timer(TICKS_FROM_US(50), TF_CONTINUOUS, prof_tick);
#endif
    uint32_t pos = 0, worst = 0; uint64_t ticks = 0; uint32_t frames = 0, out_fnv = 2166136261u;
    double win_err = 0, win_ref = 0; int win = 0, bad = 0; int32_t maxd = 0;
    while (pos < end) {
        uint32_t t0 = TICKS_READ();
        kof_audio_test_music_mix(buf, FRAME);   /* as kof_audio_frame: the Opus frames decoded ahead of the mixer */
        uint32_t dt = TICKS_READ() - t0; ticks += dt; frames++; if (dt > worst) worst = dt;
        for (int i = 0; i < 2 * FRAME; i++) out_fnv = (out_fnv ^ (uint16_t)buf[i]) * 16777619u;   /* the whole output, bit for bit */
        for (int i = 0; i < FRAME; i++, pos++) {
#ifdef MUSIC_DUMP   /* the output at the start and around both passes' starts (host check of the alignment) */
            if (pos < 8192 || (pos >= s0 - 4096 && pos < s0 + 4096) || (pos >= s0 + n - 4096 && pos < s0 + n + 4096))
                debugf("S %lu %d %d\n", (unsigned long)pos, buf[i * 2], buf[i * 2 + 1]);
#endif
            if (!check) continue;
            if (pos >= s0 && pos < s0 + n) memcpy(&first[(pos - s0) * 2], &buf[i * 2], 4);
            else if (pos >= s0 + n && pos < s0 + 2 * n) {
                for (int c = 0; c < 2; c++) {
                    int32_t d = buf[i * 2 + c] - first[(pos - s0 - n) * 2 + c], r = first[(pos - s0 - n) * 2 + c];
                    win_err += (double)d * d; win_ref += (double)r * r; if (d > maxd) maxd = d; if (-d > maxd) maxd = -d;
                }
                if (++win == (int)orate / 10) {
                    /* windows whose difference is above 1 % of the signal (-40 dB) */
                    if (win_err > win_ref * 1e-4) { if (bad++ < 20) debugf("WIN at=%lu err_rms=%ld ref_rms=%ld\n",
                        (unsigned long)(pos - s0 - n), (long)__builtin_sqrt(win_err / win / 2), (long)__builtin_sqrt(win_ref / win / 2)); }
                    win_err = win_ref = 0; win = 0;
                }
            }
        }
    }
#ifdef MUSIC_PROFILE
    { int n = nprof; nprof = NPROF; qsort(prof, n, 4, cmp_u32);
      for (int i = 0; i < n;) { int j = i; while (j < n && prof[j] == prof[i]) j++; debugf("P %08lx %d\n", (unsigned long)prof[i], j - i); i = j; } }
#endif
    kof_audio_stats_t st = kof_audio_stats();
    extern uint32_t kof_opus_wait_ticks;
    debugf("KOF MUSIC TEST COST us_per_frame: music_queue=%lu music_finish=%lu of_which_rsp_wait=%lu underruns=%lu starts=%lu mixer_rsp=%lu rspq_wait=%lu\n",
           (unsigned long)(TICKS_TO_US((uint64_t)st.music_decode_ticks) / frames), (unsigned long)(TICKS_TO_US((uint64_t)st.music_finish_ticks) / frames),
           (unsigned long)(TICKS_TO_US((uint64_t)kof_opus_wait_ticks) / frames), (unsigned long)st.music_underruns, (unsigned long)st.music_starts,
           (unsigned long)(TICKS_TO_US((uint64_t)st.rsp_ticks) / frames), (unsigned long)(TICKS_TO_US(rspwait_ticks) / frames));
    debugf("KOF MUSIC TEST DONE frames=%lu us_per_frame=%lu worst_us=%lu windows_above_-40dB=%d max_abs_diff=%ld playing=%d out_fnv=%08lX\n",
           (unsigned long)frames, (unsigned long)(TICKS_TO_US(ticks) / frames), (unsigned long)TICKS_TO_US(worst), bad, (long)maxd,
           mixer_ch_playing(0), (unsigned long)out_fnv);
    for (;;) {}
}
