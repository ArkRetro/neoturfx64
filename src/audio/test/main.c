/* kof-audio-test.z64 (tools/test_audio_ares.py):
 *  1. ADPCM-A decode on the N64: for each listed code, the original data is
 *     DMA'd from rom:/audio/vrom.bin and decoded by adpcma.c; the program
 *     prints a hash of the samples (the host compares it with MAME 0.264's
 *     ymfm on the same V-ROM, tools/check_adpcma.py).
 *  2. CPU cost: six native ADPCM-A voices mixed for one second of output
 *     (mixer_poll at the AI rate), against the same second with no voice.
 *  3. Channel policy of kof_audio_latch() (03,07 then five effects).
 *  4. Mixer output of a few codes (native ADPCM-A, mono VADPCM, PCM16 FM,
 *     stereo VADPCM music), every stream at the AI rate (no
 *     resampling), dumped for the comparison with the WAV64 decode and the
 *     MAME render. */
#include <libdragon.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kof_audio.h"
#include "../adpcma.h"

#define RATE 24000
/* the mixer's output: the RSP writes it to RDRAM and mixer_poll does not invalidate it, so it is uncached
 * (as the AI's buffers, audio_write_begin); a cached buffer reads stale lines */
static int16_t *buf;

static void latch(const uint8_t *b, int n) { for (int i = 0; i < n; i++) kof_audio_latch(b[i]); }

static void dump(const char *name, const uint8_t *code, int n, int samples) {
    static const uint8_t reset[] = {0x03, 0x07};
    latch(reset, 2); latch(code, n);
    kof_audio_last_t l = kof_audio_last();
    debugf("PCM %s key=%04X slot=%d played=%d samples=%d\n", name, l.key, l.slot, l.played, samples);
    for (int done = 0; done < samples;) {
        int np = audio_get_buffer_length();   /* one AI buffer per mixer_poll, as kof_audio_init sizes the channels for */
        int k = samples - done > np ? np : samples - done;
        mixer_poll(buf, k);
        for (int i = 0; i < 2 * k; i += 32) {
            char line[32 * 4 + 1]; int p = 0;
            for (int j = i; j < i + 32 && j < 2 * k; j++) p += sprintf(line + p, "%04X", (uint16_t)buf[j]);
            debugf("D %s\n", line);
        }
        done += k;
    }
    debugf("END %s\n", name);
}

static const uint16_t hash_keys[] = {0x1A1E, 0x1C90, 0x1A11, 0x1D28, 0x1B6B, 0x1696, 0x00C4, 0x17F7, 0x1A2C, 0x1E5A};
static uint8_t data[64 * 1024 + 16] __attribute__((aligned(16)));
static int16_t pcm[2 * 64 * 1024];

int main(void) {
    debug_init_isviewer(); debug_init_usblog();
    dfs_init(DFS_DEFAULT_LOCATION);
    audio_init(RATE, 4); mixer_init(KOF_AUDIO_MIXER_CHANNELS);
    buf = malloc_uncached(2 * 4096 * sizeof(int16_t));
    if (!kof_audio_init()) { debugf("KOF AUDIO TEST FAIL index\n"); for (;;) {} }
    debugf("KOF AUDIO TEST rate=%d\n", audio_get_frequency());

    /* 1. decode hashes (FNV-1a over the int16 samples, big-endian bytes) */
    for (unsigned i = 0; i < sizeof hash_keys / sizeof hash_keys[0]; i++) {
        uint16_t s, e; uint8_t lp; uint32_t pi;
        if (!kof_audio_test_entry(hash_keys[i], &s, &e, &lp, &pi)) { debugf("HASH %04X missing\n", hash_keys[i]); continue; }
        uint32_t n = adpcma_length(s, e), bytes = n / 2;
        assertf(bytes <= 64 * 1024, "sample too long");
        uint8_t *dst = data + (pi & 1);
        data_cache_hit_writeback_invalidate(data, sizeof data);
        dma_read(dst, pi, bytes + (bytes & 1));
        adpcma_t c; adpcma_keyon(&c, s, e, lp, 0x3f);
        uint32_t t0 = TICKS_READ();
        int got = adpcma_decode(&c, dst, (uint32_t)s << 8, pcm, (int)n);
        uint32_t t1 = TICKS_READ();
        uint32_t h = 2166136261u;
        for (int k = 0; k < got; k++) { h = (h ^ ((uint16_t)pcm[k] >> 8)) * 16777619u; h = (h ^ ((uint16_t)pcm[k] & 0xff)) * 16777619u; }
        debugf("HASH %04X samples=%d fnv=%08lX us=%lu\n", hash_keys[i], got, (unsigned long)h, (unsigned long)TICKS_TO_US(t1 - t0));
    }

    /* 2. CPU: one second of mixer output with 0 and with 6 native voices */
    static const uint16_t six[] = {0x1A2C, 0x1D28, 0x1B6B, 0x1696, 0x17F7, 0x1E5A};
    for (int voices = 0; voices <= 6; voices += 6) {
        for (int ch = 0; ch < voices; ch++) kof_audio_test_play_native(ch, six[ch], false);
        kof_audio_decode_ticks = 0;
        uint32_t t0 = TICKS_READ();
        for (int done = 0, np = audio_get_buffer_length(); done < RATE; done += np) mixer_poll(buf, np);
        uint32_t t1 = TICKS_READ();
        int playing = 0; for (int ch = 0; ch < 6; ch++) playing += mixer_ch_playing(ch);
        debugf("CPU voices=%d still_playing=%d mix_us=%lu decode_us=%lu per_second_of_audio\n", voices, playing,
               (unsigned long)TICKS_TO_US(t1 - t0), (unsigned long)TICKS_TO_US(kof_audio_decode_ticks));
        for (int ch = 0; ch < 6; ch++) mixer_ch_stop(ch);
    }

    /* 3. channel policy */
    kof_audio_test_native_rate(true);
    static const uint8_t init[] = {0x03, 0x07};
    latch(init, 2);
    static const uint8_t seq[][2] = {{0x1A, 0x1E}, {0x1C, 0x90}, {0x1A, 0x11}, {0x1A, 0x26}, {0x1D, 0xAE}};
    for (unsigned i = 0; i < sizeof seq / sizeof seq[0]; i++) {
        latch(seq[i], 2); kof_audio_last_t l = kof_audio_last();
        debugf("POLICY %04X slot=%d played=%d\n", l.key, l.slot, l.played);
    }

    /* 4. mixer output (native ADPCM-A at the AI rate, FM and music WAV64) */
    static const uint8_t a1[] = {0x1A, 0x1E}, a2[] = {0x1D, 0x12}, f1[] = {0x65}, m1[] = {0x24};
    dump("a1A1E", a1, 2, 3200);
    dump("a1D12", a2, 2, 24000);   /* set 7 with repeats: mono VADPCM WAV64 */
    dump("f65", f1, 1, 64400);
    dump("m24", m1, 1, 171400);
    debugf("KOF AUDIO TEST DONE\n");
    for (;;) {}
}
