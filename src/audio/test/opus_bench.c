/* kof-opus-bench.z64 (make -C src/audio kof-opus-bench.z64 OPUS_BENCH_DIR=<tools/pack_music.py output>):
 * each listed song's whole Opus stream decoded the way kof_audio.c's ring does it (libdragon's reader through a
 * samplebuffer, one frame per call, then kof_opus_finish), without the mixer. Prints, per song, the FNV-1a hash
 * of the PCM (big-endian int16 bytes, both channels interleaved: any change to the decoder that is not bit-exact
 * changes it) and the CPU per 1/59.185606 s of audio: the decode call (CELT on the CPU, RSP work queued) and the
 * finish (the wait for the RSP's highpri queue; with OPUS_BENCH_CPU_DEEMPH, then the de-emphasis on the CPU, as
 * before src/audio/rsp/rsp_deemph.S). First, rsp_deemph against libopus' deemphasis() on random frames. */
#include <libdragon.h>
#include <samplebuffer.h>
#include <stdio.h>
#include <stdlib.h>

void kof_opus_finish(void);
void kof_opus_set_comb_window(int fs, int frame);
extern uint32_t kof_opus_wait_ticks;
void rsp_opus_init(void);
int kof_opus_deemph_selftest(int fs, int frame, int trials);
extern int kof_opus_deemph_cpu;

#ifndef OPUS_BENCH_SONGS
#define OPUS_BENCH_SONGS "m21", "m22", "m2E"
#endif
static const char *const songs[] = {OPUS_BENCH_SONGS};

#ifdef OPUS_BENCH_PROFILE   /* sampling profile of the decode and finish calls: the interrupted PC every ~50 us */
#define NPROF 65536
static uint32_t *prof; static volatile int nprof, profiling;
static void prof_tick(int ovfl) { (void)ovfl; if (profiling && nprof < NPROF) prof[nprof++] = (uint32_t)C0_EPC(); }
static int cmp_u32(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }
#define PROF(on) (profiling = (on))
#else
#define PROF(on) ((void)0)
#endif

static void bench(const char *name) {
    char path[48]; snprintf(path, sizeof path, "rom:/audio/%s.wav64", name);
    wav64_t w; wav64_open(&w, path);
    int frame = (int)*(const uint32_t *)w.ext;   /* the first word of wav64_opus_state (wav64_opus.c) */
    static int fs0;
    if (!fs0) {   /* the songs' mode: its comb window, and rsp_deemph against deemphasis() with its coefficients */
        fs0 = (int)w.wave.frequency;
        kof_opus_set_comb_window(fs0, frame);
        kof_opus_deemph_selftest(fs0, frame, 256);
    }
    w.wave.loop_len = 0;   /* straight through */
    samplebuffer_t sb; int cap = 2 * frame * 4;
    samplebuffer_init(&sb, malloc_uncached(cap), cap);
    samplebuffer_set_bps(&sb, 32);
    samplebuffer_set_waveform(&sb, w.wave.read, w.wave.ctx);
    uint32_t h = 2166136261u; uint64_t tq = 0, tf = 0; uint32_t w0 = kof_opus_wait_ticks;
    for (int pos = 0; pos < w.wave.len;) {
        int n = w.wave.len - pos < frame ? w.wave.len - pos : frame;
        PROF(1);
        uint32_t t0 = TICKS_READ();
        int16_t *x = samplebuffer_get(&sb, pos, &n);
        uint32_t t1 = TICKS_READ();
        kof_opus_finish();
        rspq_highpri_sync();
        tf += TICKS_READ() - t1; tq += t1 - t0;
        PROF(0);
        for (int i = 0; i < 2 * n; i++) { h = (h ^ ((uint16_t)x[i] >> 8)) * 16777619u; h = (h ^ ((uint16_t)x[i] & 0xff)) * 16777619u; }
        samplebuffer_discard(&sb, pos + n);
        pos += n;
    }
    /* per 1/59.185606 s of audio: us * frequency * 1e6 / (len * 59185606) */
    uint64_t den = (uint64_t)w.wave.len * 59185606u, fq = (uint64_t)w.wave.frequency * 1000000u;
    debugf("KOF OPUS BENCH %s: %d Hz/%d x%d samples=%d fnv=%08lX us_per_audio_frame: decode=%lu finish=%lu of_which_wait=%lu\n", name, (int)w.wave.frequency, frame, w.wave.channels, w.wave.len,
           (unsigned long)h, (unsigned long)(TICKS_TO_US(tq) * fq / den), (unsigned long)(TICKS_TO_US(tf) * fq / den),
           (unsigned long)(TICKS_TO_US((uint64_t)(kof_opus_wait_ticks - w0)) * fq / den));
    free_uncached(SAMPLES_PTR(&sb));
    wav64_close(&w);
}

int main(void) {
    debug_init_isviewer(); debug_init_usblog();
    dfs_init(DFS_DEFAULT_LOCATION);
    audio_init(24000, 4); mixer_init(2);
    wav64_init_compression(3);
    rsp_opus_init();
#ifdef OPUS_BENCH_CPU_DEEMPH
    kof_opus_deemph_cpu = 1;
#endif
#ifdef OPUS_BENCH_PROFILE
    prof = malloc(NPROF * 4); timer_init(); new_timer(TICKS_FROM_US(50), TF_CONTINUOUS, prof_tick);
#endif
#ifdef OPUS_BENCH_IMDCT   /* the RSP IMDCT of the candidate modes against clt_mdct_backward_c (docs/AUDIO.md 9.9) */
    { extern void kof_opus_imdct_selftest(int fs, int frame);
      static const int modes[][2] = {{16000, 256}, {12000, 256}, {16000, 256}, {16000, 384}, {24000, 512}, {16000, 384}};
      for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) kof_opus_imdct_selftest(modes[i][0], modes[i][1]); }
#endif
    for (unsigned i = 0; i < sizeof songs / sizeof songs[0]; i++) bench(songs[i]);
#ifdef OPUS_BENCH_PROFILE
    { int n = nprof; nprof = NPROF; qsort(prof, n, 4, cmp_u32);
      for (int i = 0; i < n;) { int j = i; while (j < n && prof[j] == prof[i]) j++; debugf("P %08lx %d\n", (unsigned long)prof[i], j - i); i = j; } }
#endif
    debugf("KOF OPUS BENCH done\n");
    for (;;) {}
}
