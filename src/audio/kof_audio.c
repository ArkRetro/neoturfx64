#include "kof_audio.h"
#include "adpcma.h"
#include <libdragon.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

/* rom:/audio/index.bin (tools/build_audio_index.py) */
typedef struct __attribute__((packed)) {
    uint16_t key; uint8_t kind, priority, group, set, index, flags;
    uint16_t start, end; uint8_t level_pan, pad; uint32_t offset;
} entry_t;
enum { F_STEREO = 1, F_ENDLESS = 2, F_WAV64 = 4, F_NATIVE = 8 };
static uint32_t vrom_pi;   /* PI address of rom:/audio/vrom.bin */
enum { KIND_MUSIC = 1, KIND_FM = 2, KIND_ADPCM = 3 };
static entry_t *table; static int count;

/* A playing stream: its file and mixer channel. */
typedef struct { wav64_t wav; bool open; int ch; uint32_t loop_byte; bool at_end; } stream_t;   /* wav first: it is the read ctx */
static stream_t music = {.ch = 0}, fm = {.ch = 2};
/* Native ADPCM-A voice: the original data decoded by adpcma.c as the mixer
 * asks for it (DMA from vrom.bin, one window per read). */
typedef struct { waveform_t wave; adpcma_t dec; const entry_t *e; } native_t;
/* ADPCM-A effect slots F9E0/F9E5/F9EA: active, priority, set, index. */
typedef struct { stream_t s; native_t n; bool native; bool active; uint8_t priority, set, index; } slot_t;
static slot_t slots[3] = {{.s = {.ch = 4}}, {.s = {.ch = 6}}, {.s = {.ch = 8}}};
static bool fm_active; static uint8_t fm_priority;
static bool music_off = true, sfx_off = true;   /* FD11, FD12 after reset */
static bool native_rate;
static kof_audio_last_t last;

/* Parameter bytes of the commands 0x00..0x1F (handlers of jump table 0D7B
 * that call 01AC): 0A, 0E, 15..1E take one, 14 takes two. */
static int params(uint8_t c) {
    if (c == 0x14) return 2;
    if (c == 0x0A || c == 0x0E || (c >= 0x15 && c <= 0x1E)) return 1;
    return 0;
}
/* 0x14's first parameter -> set (table 2C4C, index prefix-0x16). */
static const uint8_t prefix_set[10] = {6, 5, 0, 8, 1, 4, 2, 7, 3, 9};

static const entry_t *find(uint16_t key) {
    int lo = 0, hi = count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (table[mid].key == key) return &table[mid];
        if (table[mid].key < key) lo = mid + 1; else hi = mid - 1;
    }
    return NULL;
}

static void ring_stop(void);
static void stop(stream_t *s) {
    if (!s->open) return;
    if (s == &music) ring_stop();
    mixer_ch_stop(s->ch);
    wav64_close(&s->wav); s->open = false;
}

/* Music loop (docs/AUDIO.md §9). tools/pack_music.py packs intro + one sequencer period: the
 * header's loop_len is the period and <label>.loop holds the byte offset of the loop point's first
 * frame (from the start of the frames). The pinned libdragon readers cannot loop part of a file: at
 * the end they assert loop_len == len, the VADPCM seek to the loop point is relative to the current
 * position and the Opus one is refused. This read callback seeks itself and calls the reader as for a
 * whole-file loop, whose end handling only undoes the overread (none: the period and the loop point
 * are whole decoder blocks). VADPCM: the state at the loop point comes from the header
 * (loop_state, written by pack_music.py). Opus: the decoder keeps its state across the jump; the
 * 100 ms before the loop point are already periodic, so it holds what it held there.
 * Layout of the VADPCM reader's extended header: wav64_internal.h, wav64_header_vadpcm_t. */
typedef struct { int8_t npredictors, order; uint16_t pad; uint32_t pad1;
                 int16_t loop_state[2][8]; int16_t state[2][8]; } vadpcm_head_t;
static uint32_t st_decode, st_wait, st_under, st_starts;   /* music decode: CPU, wait for the RSP, decodes the mixer waited
                                                            * for; starts: a song's first frame, decoded at its first read */
/* music_start_waits: decodes a read waited for before the ring first caught up with a new song (ring_read);
 * ai_dry: feeds that found the AI idle (status busy bit clear: every buffer played, a gap in the sound) */
static uint32_t st_start_waits, st_ai_dry;
static WaveformRead codec_read[4];   /* libdragon's reader of each WAV64 format */
static void loop_read(void *ctx, samplebuffer_t *sbuf, int wpos, int wlen, bool seeking) {
    stream_t *s = ctx; wav64_t *w = &s->wav;
    int loop_start = w->wave.len - w->wave.loop_len;
    /* the mixer comes back to the loop point with seeking set when a read crosses the end, but
     * without it when the previous read ended exactly at the end (mixer.c, waveform_read) */
    if (wpos != 0 && (seeking || s->at_end)) {
        assertf(wpos == loop_start, "music seek %d (loop %d)", wpos, loop_start);
        if (w->format == 1) {   /* VADPCM: 9 bytes per channel per 16 samples */
            vadpcm_head_t *h = w->ext;
            memcpy(h->state, h->loop_state, sizeof h->state);
            lseek(w->current_fd, w->base_offset + loop_start / 16 * 9 * w->wave.channels, SEEK_SET);
        } else lseek(w->current_fd, w->base_offset + (int)s->loop_byte, SEEK_SET);
        seeking = false;
    }
    /* the decoder block: 32 samples (VADPCM on the RSP), one Opus frame (the first word of libdragon's
     * wav64_opus_state, wav64_opus.c: the header's frame size) */
    int blk = w->format == 1 ? 32 : (int)*(const uint32_t *)w->ext;
    s->at_end = wpos + (wlen + blk - 1) / blk * blk >= w->wave.len;
    int loop_len = w->wave.loop_len;
    w->wave.loop_len = w->wave.len;
    codec_read[w->format](ctx, sbuf, wpos, wlen, seeking);
    w->wave.loop_len = loop_len;
}

/* ---- Memory: everything the sound needs is taken at boot (kof_audio_init), none while the game runs ----
 * kof_main.c sizes the sprite cache after kof_audio_init with what the heap has left, so the sound's memory must be
 * taken before: a malloc while playing could find no room (kof98-native.z64 ran out at its first ADPCM-A voice and
 * at its second song). The most that plays at once, from the design: one song (music, channel 0), one FM effect
 * (channel 2), three ADPCM-A effects (slots, channels 4, 6, 8), each either a native voice or a set-7 WAV64.
 *  - files: every WAV64 of the index is opened at boot, one handle per stream that can play it (3 for the set-7
 *    effects, one per slot); wav64_open gets that handle (--wrap=must_open) and wav64_close leaves it open
 *    (--wrap=close). The music's .loop words are read at boot;
 *  - Opus (music only): one decoder of the music's one mode (mono 16 kHz/384 since docs/AUDIO.md 9.9; before, stereo 24 kHz/512), created at boot by libdragon's
 *    wav64_opus_init; each song re-initialises it with opus_custom_decoder_init, as opus_custom_decoder_create
 *    does after its allocation (--wrap=wav64_opus_init/close);
 *  - VADPCM (FM, set 7, old music packs): 5 headers + codebooks (one per stream), uncached, of the largest
 *    codebook of the pack (--wrap=wav64_vadpcm_init/close);
 *  - the mixer's sample buffers of the 5 stream channels, stereo (mixer.c allocates them on a channel's first play:
 *    played once at boot with a silent waveform);
 *  - the music ring (RING stereo samples) and its decoder samplebuffer (2 frames of KOF_OPUS_FRAME_MAX).
 * Check: with --wrap=_malloc_r/_calloc_r/_realloc_r/_memalign_r, any allocation inside kof_audio_frame,
 * kof_audio_latch or kof_audio_update after kof_audio_init asserts. */
enum { KOF_OPUS_FRAME_MAX = 512, VAD_STREAMS = 5, VAD_HEAD = 72 };
typedef struct { int16_t fd[3]; bool loop_ok; uint32_t loop_byte, loop_len; } efile_t;
static efile_t *efile;              /* one per WAV64 of the index: a handle per stream (stream 0 for music and FM, the
                                     * slot for set 7), the .loop words */
static int16_t *eidx;               /* each index entry's efile, -1 without a WAV64 */
static const efile_t *efile_of(const entry_t *e) { int i = eidx[e - table]; return i < 0 ? NULL : &efile[i]; }
static int mixer_mono_bytes, mixer_stereo_bytes;   /* the channels' sample buffers (kof_audio_init) */
static int pending_fd = -1;         /* the handle wav64_open gets (start) */
static int *audio_fd, audio_nfd;   /* the boot-time handles: close() leaves them open */
static volatile bool audio_strict, audio_inside;
static void entry_path(char *path, size_t n, const entry_t *e) {
    char kind = e->kind == KIND_MUSIC ? 'm' : e->kind == KIND_FM ? 'f' : 'a';
    if (e->key > 0xFF) snprintf(path, n, "rom:/audio/%c%04X.wav64", kind, e->key);
    else snprintf(path, n, "rom:/audio/%c%02X.wav64", kind, e->key);
}
int __real_must_open(const char *fn);
int __wrap_must_open(const char *fn) {
    if (pending_fd >= 0) { lseek(pending_fd, 0, SEEK_SET); return pending_fd; }
    return __real_must_open(fn);
}
int __real_close(int fd);
int __wrap_close(int fd) {
    for (int i = 0; i < audio_nfd; i++) if (audio_fd[i] == fd) return 0;
    return __real_close(fd);
}
/* libdragon's wav64_opus_state (wav64_opus.c) */
typedef struct { uint32_t frame_size, max_cmp_frame_size, bitrate_bps; void *mode; void *dec; } opus_state_t;
extern int opus_custom_decoder_init(void *st, const void *mode, int channels);
static struct { opus_state_t *st; WaveformRead read; int freq, channels; bool busy; } opus1;
void __real_wav64_opus_init(wav64_t *wav);
void __wrap_wav64_opus_init(wav64_t *wav) {
    assertf(!opus1.busy, "two Opus streams at once");
    if (!opus1.st) {   /* the first (boot): libdragon's, which creates the mode and the decoder */
        assertf(!audio_strict, "Opus decoder created while playing");
        __real_wav64_opus_init(wav);
        opus1.st = wav->ext; opus1.read = wav->wave.read; opus1.freq = (int)wav->wave.frequency; opus1.channels = wav->wave.channels;
    } else {
        opus_state_t *st = opus1.st;
        uint32_t x[3];
        read(wav->current_fd, x, sizeof x);
        assertf(x[0] == st->frame_size && (int)wav->wave.frequency == opus1.freq && wav->wave.channels == opus1.channels,
                "Opus mode %d/%lu/%d, not %d/%lu/%d", (int)wav->wave.frequency, (unsigned long)x[0], wav->wave.channels,
                opus1.freq, (unsigned long)st->frame_size, opus1.channels);
        st->frame_size = x[0]; st->max_cmp_frame_size = x[1]; st->bitrate_bps = x[2];
        int err = opus_custom_decoder_init(st->dec, st->mode, wav->wave.channels);
        assertf(err == 0, "opus_custom_decoder_init %d", err);
        wav->ext = st; wav->wave.read = opus1.read; wav->wave.ctx = wav;
    }
    opus1.busy = true;
}
void __wrap_wav64_opus_close(wav64_t *wav) { assert(wav->ext == opus1.st); opus1.busy = false; wav->ext = NULL; }
static struct { uint8_t *buf[VAD_STREAMS]; bool busy[VAD_STREAMS]; int cap; WaveformRead read; } vad;
void __real_wav64_vadpcm_init(wav64_t *wav);
void __wrap_wav64_vadpcm_init(wav64_t *wav) {
    int i = 0;
    while (i < VAD_STREAMS && vad.busy[i]) i++;
    assertf(i < VAD_STREAMS, "more than %d VADPCM streams", VAD_STREAMS);
    uint8_t *ext = vad.buf[i];
    if (!vad.read) {   /* the first (boot): libdragon's, for its reader; its allocation moves to the pool */
        assertf(!audio_strict, "VADPCM reader taken while playing");
        __real_wav64_vadpcm_init(wav);
        vad.read = wav->wave.read;
        const int8_t *h = wav->ext;
        int cb = h[0] * h[1] * wav->wave.channels * 16;
        assertf(VAD_HEAD + cb <= vad.cap, "VADPCM codebook %d", cb);
        memcpy(ext, wav->ext, (size_t)(VAD_HEAD + cb));
        free_uncached(wav->ext);
    } else {   /* wav64_vadpcm_init (wav64_vadpcm.c) into the stream's buffer */
        uint8_t h[VAD_HEAD] __attribute__((aligned(8)));
        read(wav->current_fd, h, sizeof h);
        int cb = (int8_t)h[0] * (int8_t)h[1] * wav->wave.channels * 16;
        assertf(VAD_HEAD + cb <= vad.cap, "VADPCM codebook %d", cb);
        memcpy(ext, h, sizeof h);
        read(wav->current_fd, CachedAddr(ext + VAD_HEAD), cb);
        wav->wave.read = vad.read; wav->wave.ctx = wav;
        assertf(wav->wave.loop_len == 0 || wav->wave.loop_len % 16 == 0, "wav64: invalid loop length for VADPCM: %d\n", wav->wave.loop_len);
    }
    wav->ext = ext; vad.busy[i] = true;
}
void __wrap_wav64_vadpcm_close(wav64_t *wav) {
    for (int i = 0; i < VAD_STREAMS; i++) if (wav->ext == vad.buf[i]) { vad.busy[i] = false; wav->ext = NULL; return; }
    assertf(0, "VADPCM close of an unknown stream");
}
/* mixer.c bug: mixer_ch_play's configuration overwrites the channel's flags, CH_FLAGS_STEREO_ALLOC included, so
 * every stereo play after the first frees the channel's buffer (samplebuffer_close) and allocates it again, of the
 * same size. While playing, that close leaves the buffer as it is (allocated stereo at boot, reserve): mixer_ch_play
 * then finds it initialised and configures it (samplebuffer_flush, set_bps, set_waveform), which sets every field
 * samplebuffer_init would; only the buffer's address is the old one */
void __real_samplebuffer_close(samplebuffer_t *buf);
void __wrap_samplebuffer_close(samplebuffer_t *buf) {
    if (audio_strict && audio_inside && samplebuffer_is_inited(buf) && (buf->size << SAMPLES_BPS_SHIFT(buf)) == mixer_stereo_bytes) return;
    __real_samplebuffer_close(buf);
}
/* the allocation check (newlib's entry points; malloc_uncached is memalign) */
struct _reent;
void *__real__malloc_r(struct _reent *r, size_t n);
void *__real__calloc_r(struct _reent *r, size_t a, size_t b);
void *__real__realloc_r(struct _reent *r, void *p, size_t n);
void *__real__memalign_r(struct _reent *r, size_t al, size_t n);
#define AUDIO_NO_ALLOC(n) do { if (audio_strict && audio_inside) { audio_strict = false; debugf("KOF AUDIO allocation while playing:\n"); debug_backtrace(); assertf(0, "sound allocation of %u bytes while playing", (unsigned)(n)); } } while (0)
void *__wrap__malloc_r(struct _reent *r, size_t n) { AUDIO_NO_ALLOC(n); return __real__malloc_r(r, n); }
void *__wrap__calloc_r(struct _reent *r, size_t a, size_t b) { AUDIO_NO_ALLOC(a * b); return __real__calloc_r(r, a, b); }
void *__wrap__realloc_r(struct _reent *r, void *p, size_t n) { AUDIO_NO_ALLOC(n); return __real__realloc_r(r, p, n); }
void *__wrap__memalign_r(struct _reent *r, size_t al, size_t n) { AUDIO_NO_ALLOC(n); return __real__memalign_r(r, al, n); }

/* Opus music: decode ahead (docs/AUDIO.md §9.5). The mixer plays `ring.wave`, whose reads copy decoded
 * frames out of a ring of PCM. kof_audio_frame() decodes one Opus frame after mixing when the ring is
 * below RING_AHEAD: the decoder's CPU part runs there and queues its RSP part (IMDCT, comb filter), which
 * runs while the game goes on; the next kof_audio_frame() finishes it before mixing (the de-emphasis of
 * a mode below 40 kHz, kof_opus_finish in tools/patch_opus_rsp.py) and copies it to the ring. A read the
 * ring cannot serve (several AI buffers at once after a long frame) decodes in place, as before.
 * The stream's reader (loop_read for intro + period, else libdragon's) gets one Opus frame per call from
 * a private samplebuffer, in order; at the end of a looping song the next frame is the loop point's,
 * asked for with seeking set as the mixer would. */
enum { RING = 4096, RING_AHEAD = 2048 };   /* stereo samples at the file's rate */
static struct {
    bool on, loops, eof, pending;
    bool caught;           /* since ring_start, a mixer read was served without a decode in it (ring_read) */
    int frame, len, loop_start;
    int dpos;              /* the next file position to decode */
    int ppos, pn;          /* the queued decode: position, samples */
    int16_t *psrc;         /* ... and its PCM in `sb` */
    uint32_t wr, rd;       /* samples written to / read from the ring */
    int16_t *pcm;          /* RING stereo samples */
    samplebuffer_t sb;
    waveform_t wave;
} ring;
#ifdef KOF_AUDIO_TRACE
/* make KOF_AUDIO_TRACE=1 (diagnostic): the music ring around each song start and every decode the mixer's read
 * waits for (KOF ATRACE lines); kof_main.c sets the frame */
uint32_t kof_audio_trace_frame;
static uint32_t tr_after_start = ~0u;   /* kof_audio_frame calls since the last ring_start */
#endif
extern void kof_opus_finish(void);
extern void kof_opus_set_dst(int16_t *dst);
extern int16_t *kof_opus_target(void);
extern void kof_opus_cancel_dst(void);
static void ring_issue(void) {
    if (!ring.on || ring.pending || ring.eof || RING - (ring.wr - ring.rd) < (uint32_t)ring.frame) return;
    int n = ring.frame;
    if (ring.dpos + n > ring.len) n = ring.len - ring.dpos;
    uint32_t t0 = TICKS_READ();
    int got = n, at = (int)(ring.wr % RING);
    /* a mode below 40 kHz: the de-emphasis writes the whole frame straight into the ring (cached), whose free space
     * is checked above (the RSP's DMA needs an 8-byte aligned address) */
    kof_opus_set_dst(at + ring.frame <= RING && !(at & 1) ? ring.pcm + 2 * at : NULL);
    ring.psrc = samplebuffer_get(&ring.sb, ring.dpos, &got);
    kof_opus_cancel_dst();
    st_decode += TICKS_READ() - t0;
    assertf(got >= n, "music decode %d of %d at %d", got, n, ring.dpos);
    ring.ppos = ring.dpos; ring.pn = n; ring.pending = true;
    ring.dpos += n;
    if (ring.dpos >= ring.len) { if (ring.loops) ring.dpos = ring.loop_start; else ring.eof = true; }
}
static void ring_complete(void) {
    if (!ring.pending) return;
    uint32_t t0 = TICKS_READ();
    int at = (int)(ring.wr % RING);
    if (kof_opus_target()) {   /* the frame's PCM is in the ring already (ring_issue) */
        kof_opus_finish();
        ring.wr += (uint32_t)ring.pn;
    } else {
        kof_opus_finish();
        rspq_highpri_sync();   /* a mode of 48 kHz: the de-emphasis is the RSP's, in the samplebuffer (uncached) */
        for (int i = 0; i < ring.pn;) {
            int k = ring.pn - i < RING - at ? ring.pn - i : RING - at;
            memcpy(ring.pcm + 2 * at, ring.psrc + 2 * i, (size_t)k * 4);
            i += k; ring.wr += (uint32_t)k; at = (int)(ring.wr % RING);
        }
    }
    st_wait += TICKS_READ() - t0;
    samplebuffer_discard(&ring.sb, ring.ppos + ring.pn);
    ring.pending = false;
}
static void ring_read(void *ctx, samplebuffer_t *sbuf, int wpos, int wlen, bool seeking) {
    (void)ctx; (void)seeking;
    assertf((uint32_t)wpos == ring.rd, "music ring read at %d, ring at %lu", wpos, (unsigned long)ring.rd);
    int16_t *out = samplebuffer_append(sbuf, wlen);
    bool waited = false;
    for (int done = 0; done < wlen;) {
        if (ring.wr == ring.rd) {
            if (!ring.pending) {
                if (ring.eof) { memset(out + 2 * done, 0, (size_t)(wlen - done) * 4); break; }
                /* a song's first read: ring_start leaves the ring empty and nothing was due before it (the same
                 * samples, no gap); counted apart, so that underruns are only reads the decode ahead fell behind */
#ifdef KOF_AUDIO_TRACE
                uint32_t trd = ring.rd, tt = TICKS_READ();
#endif
                /* a song's first frame (start); then, until a read needs no decode in it, the frames a read of the
                 * new song waits for: an AI buffer is 952 samples at 24 kHz, 636-650 at the songs' 16 kHz, and the
                 * decode ahead adds one 384-sample frame a feed to the ring ring_start leaves empty (start waits);
                 * after that, underruns: reads the decode ahead fell behind with the song going on */
                ring_issue(); waited = true;
                if (ring.rd == 0) st_starts++; else if (ring.caught) st_under++; else st_start_waits++;
#ifdef KOF_AUDIO_TRACE
                ring_complete();
                debugf("KOF ATRACE frame=%lu read_decode %s rd=%lu wpos=%d wlen=%d done=%d opus_frame=%d us=%lu calls_after_start=%lu\n",
                       (unsigned long)kof_audio_trace_frame, !trd ? "start" : ring.caught ? "under" : "start_wait", (unsigned long)trd, wpos, wlen, done, ring.frame,
                       (unsigned long)TICKS_TO_US(TICKS_READ() - tt), (unsigned long)tr_after_start);
#endif
            }
            ring_complete();
            continue;
        }
        int at = (int)(ring.rd % RING), k = (int)(ring.wr - ring.rd);
        if (k > RING - at) k = RING - at;
        if (k > wlen - done) k = wlen - done;
        memcpy(out + 2 * done, ring.pcm + 2 * at, (size_t)k * 4);
        done += k; ring.rd += (uint32_t)k;
    }
    if (!waited) ring.caught = true;
}
/* The mixer's RSP wait (libdragon mixer.c: rspq_highpri_sync after queueing the mix) holds the CPU about as long as
 * the RSP mixes. Linked with --wrap=rspq_highpri_sync, that wait first decodes the music's next frame (ring_issue,
 * mostly CPU) while the RSP mixes. The decoder (tools/patch_libopus.py) calls kof_opus_before_rsp() before it queues
 * its own RSP work: there the only highpri work queued is the mix, so the real wait there is the mixer's, and the
 * mixer goes on without waiting for the decoder's RSP work (the next kof_audio_frame's ring_complete waits for
 * that, as before). Only the timing changes: the frames decoded and the PCM are the same. */
void __real_rspq_highpri_sync(void) __attribute__((weak));   /* undefined without --wrap: no overlap then */
static bool ov_armed, ov_active, ov_synced;
static uint32_t st_overlap;   /* ticks decoding inside the mixer's wait (subtracted from the RSP wait) */
void __wrap_rspq_highpri_sync(void) {
    if (ov_armed && !ov_active) {
        ov_armed = false;
        if (ring.on && ring.wr - ring.rd < RING_AHEAD) {
            uint32_t t0 = TICKS_READ();
            ov_active = true; ov_synced = false;
            ring_issue();
            ov_active = false;
            st_overlap += TICKS_READ() - t0;
            if (ov_synced) return;
        }
    }
    __real_rspq_highpri_sync();
}
void kof_opus_before_rsp(void) {
    if (ov_active && !ov_synced) { __real_rspq_highpri_sync(); ov_synced = true; }
}
/* mixer_poll with the music's next decode inside the mixer's RSP wait (once per call) */
static void mix(int16_t *b, int n) {
    ov_armed = &__real_rspq_highpri_sync != NULL;
    mixer_poll(b, n);
    ov_armed = false;
}

static void ring_stop(void) {
    if (!ring.on) return;
    ring_complete();   /* the decoder's state is in the stream's wav64 */
    ring.on = false;
}
/* the squared comb window of the music's Opus mode is set at boot (reserve; tools/patch_opus_rsp.py); every song
 * is in that mode (__wrap_wav64_opus_init) */
extern void kof_opus_set_comb_window(int fs, int frame);
static bool ring_start(stream_t *s) {
    wav64_t *w = &s->wav;
    if (w->format != 3 || (w->wave.channels != 2 && w->wave.channels != 1)) return false;   /* mono: written as stereo (tools/patch_opus_rsp.py) */
    int frame = (int)*(const uint32_t *)w->ext;   /* the first word of wav64_opus_state (wav64_opus.c) */
    assertf(frame <= KOF_OPUS_FRAME_MAX, "Opus frame %d", frame);   /* ring.pcm and ring.sb: kof_audio_init */
    samplebuffer_flush(&ring.sb);
    samplebuffer_set_waveform(&ring.sb, w->wave.read, w->wave.ctx);
    ring.frame = frame; ring.len = w->wave.len;
    ring.loops = w->wave.loop_len != 0; ring.loop_start = w->wave.len - w->wave.loop_len;
    ring.dpos = 0; ring.wr = ring.rd = 0; ring.eof = ring.pending = ring.caught = false; ring.on = true;
#ifdef KOF_AUDIO_TRACE
    tr_after_start = 0;
    debugf("KOF ATRACE frame=%lu ring_start opus_frame=%d rate=%lu len=%d\n", (unsigned long)kof_audio_trace_frame, frame,
           (unsigned long)w->wave.frequency, ring.len);
#endif
    ring.wave = (waveform_t){.name = "music", .bits = 16, .channels = 2, .frequency = w->wave.frequency,
                             .len = ring.loops ? WAVEFORM_UNKNOWN_LEN : w->wave.len, .loop_len = 0, .read = ring_read};
    mixer_ch_play(s->ch, &ring.wave);
    return true;
}

static bool start(stream_t *s, const entry_t *e) {
    char path[32];
    entry_path(path, sizeof path, e);
    stop(s);
    if (!(e->flags & F_WAV64)) return false;   /* no pack (silent render) */
    /* kof98.z64 hook (docs/INTEGRATION.md): a cartridge may carry only part of the renders (without the songs it
     * fits 64 MB); a missing one stays silent. Its file was opened at boot (efile), one handle per stream */
    int k = s == &music || s == &fm ? 0 : (int)(((slot_t *)s) - slots);
    const efile_t *ef = efile_of(e);
    int fd = ef ? ef->fd[k] : -1;
    if (fd < 0) { debugf("KOF AUDIO missing %s\n", path); return false; }
    pending_fd = fd;
    wav64_open(&s->wav, path); s->open = true;
    pending_fd = -1;
    debugf("KOF AUDIO play %s\n", path);
    s->loop_byte = 0;
    if (e->kind == KIND_MUSIC && s->wav.wave.loop_len && s->wav.wave.loop_len != s->wav.wave.len &&
        (s->wav.format == 1 || s->wav.format == 3)) {
        /* intro + one period, back to the loop point (<label>.loop, read at boot) */
        bool ok = true;
        if (s->wav.format == 3) {
            const efile_t *f = efile_of(e);
            s->loop_byte = f->loop_byte;
            ok = f->loop_ok && f->loop_len == (uint32_t)(s->wav.wave.len - s->wav.wave.loop_len);
        }
        if (ok) { codec_read[s->wav.format] = s->wav.wave.read; s->wav.wave.read = loop_read; s->wav.wave.ctx = s; s->at_end = false; }
        else { debugf("KOF AUDIO no loop point for %s: played once\n", path); wav64_set_loop(&s->wav, false); }
    } else if (!(e->kind == KIND_MUSIC && s->wav.wave.loop_len)) wav64_set_loop(&s->wav, false);
    if (!(e->kind == KIND_MUSIC && ring_start(s))) wav64_play(&s->wav, s->ch);
    if (native_rate) mixer_ch_set_freq(s->ch, audio_get_frequency());
    return true;
}

uint32_t kof_audio_decode_ticks;   /* CPU time spent decoding (TICKS) */
static void native_read(void *ctx, samplebuffer_t *sbuf, int wpos, int wlen, bool seeking) {
    native_t *v = ctx; const entry_t *e = v->e;
    if (seeking) {   /* only wpos 0: no loop, no set_pos */
        assertf(wpos == 0, "adpcma seek %d", wpos);
        adpcma_keyon(&v->dec, e->start, e->end, e->level_pan, 0x3f);
    }
    uint32_t t0 = TICKS_READ();
    int16_t *out = samplebuffer_append(sbuf, wlen);
    int done = 0;
    while (done < wlen && v->dec.playing) {
        int n = wlen - done > 2048 ? 2048 : wlen - done;
        /* bytes [address, address + n/2 + 1) of the V-ROM, DMA'd from vrom.bin */
        uint32_t first = v->dec.address, bytes = (uint32_t)n / 2 + 1;
        uint32_t off = e->offset + (first - ((uint32_t)e->start << 8));
        static uint8_t tmp[1056] __attribute__((aligned(16)));
        /* dma_read: RAM and PI addresses must share their bit 0 */
        uint8_t *dst = tmp + ((vrom_pi + off) & 1);
        data_cache_hit_writeback_invalidate(tmp, sizeof tmp);
        dma_read(dst, vrom_pi + off, bytes);
        int k = adpcma_decode(&v->dec, dst, first, out + done, n);
        done += k;
        if (k < n) break;
    }
    for (; done < wlen; done++) out[done] = 0;
    kof_audio_decode_ticks += TICKS_READ() - t0;
}

static bool playing(const stream_t *s) { return s->open && mixer_ch_playing(s->ch); }

static void slot_stop(slot_t *sl) {
    if (sl->native) { mixer_ch_stop(sl->s.ch); sl->native = false; }
    stop(&sl->s); sl->active = false;
}

void kof_audio_update(void) {
    for (int i = 0; i < 3; i++)
        if (slots[i].active && !(slots[i].native ? mixer_ch_playing(slots[i].s.ch) : playing(&slots[i].s))) slot_stop(&slots[i]);
    if (fm_active && !playing(&fm)) fm_active = false;
}

/* 0463: the slot for a new ADPCM-A effect of priority `p` and group `g`,
 * or -1 (dropped). Group 0: slots 0..2, else slot g-1 only. */
static int choose(uint8_t p, uint8_t g) {
    int first = g ? g - 1 : 0, last_slot = g ? g - 1 : 2, best = -1; uint8_t c = p;
    for (int i = first; i <= last_slot; i++) {
        if (!slots[i].active) return i;
        if (slots[i].priority >= c) {
            /* The last slot of the scan does not raise the threshold (051B). */
            if (i < 2) c = slots[i].priority;
            best = i;
        }
    }
    return best;
}

static void adpcm(uint16_t key) {
    const entry_t *e = find(key);
    if (!e || e->kind != KIND_ADPCM || sfx_off) return;
    kof_audio_update();
    int i = choose(e->priority, e->group);
    last.slot = (int8_t)i;
    if (i < 0) return;
    slot_t *s = &slots[i];
    slot_stop(s);
    s->active = true; s->priority = e->priority; s->set = e->set; s->index = e->index;
    if (e->flags & F_NATIVE) {
        native_t *v = &s->n;
        v->e = e;
        v->wave = (waveform_t){.name = "adpcma", .bits = 16, .channels = 1, .frequency = ADPCMA_RATE,
                               .len = (int)adpcma_length(e->start, e->end), .loop_len = 0, .read = native_read, .ctx = v};
        s->native = true;
        mixer_ch_play(s->s.ch, &v->wave);
        debugf("KOF AUDIO play adpcma %04X slot %d\n", key, i);
        /* pan bits 7/6 of register 08+ch; 0.98: neogeo.cpp ymsnd FM routes */
        mixer_ch_set_vol(s->s.ch, (e->level_pan & 0x80) ? 0.98f : 0.0f, (e->level_pan & 0x40) ? 0.98f : 0.0f);
        if (native_rate) mixer_ch_set_freq(s->s.ch, audio_get_frequency());
        last.played = true;
    } else {
        last.played = start(&s->s, e);
    }
}

static void command(const uint8_t *b, int n) {
    uint8_t c = b[0];
    last = (kof_audio_last_t){.key = n == 2 ? (uint16_t)(c << 8 | b[1]) : c, .slot = -1};
    if (c < 0x20) {
        switch (c) {
        case 0x03: case 0x04:
            stop(&music); stop(&fm); fm_active = false;
            for (int i = 0; i < 3; i++) slot_stop(&slots[i]);
            music_off = sfx_off = true; break;
        case 0x05: stop(&music); music_off = true; break;
        case 0x06: stop(&fm); fm_active = false;
            for (int i = 0; i < 3; i++) slot_stop(&slots[i]);
            sfx_off = true; break;
        case 0x07: music_off = sfx_off = false; break;
        case 0x08: music_off = false; break;
        case 0x09: sfx_off = false; break;
        case 0x0F: stop(&fm); fm_active = false; break;
        case 0x14: {
            int k = b[1] == 0xFF ? -1 : b[1] - 0x16;
            if (k < 0 || k >= 10 || prefix_set[k] >= 8) break;   /* sequences: none in kof98 */
            for (int i = 0; i < 3; i++)
                if (slots[i].active && slots[i].set == prefix_set[k] && slots[i].index == b[2]) slot_stop(&slots[i]);
            break;
        }
        default:
            if (n == 2 && c >= 0x16) adpcm(last.key);
        }
        return;
    }
    const entry_t *e = find(c);
    if (!e) return;
    if (e->kind == KIND_MUSIC) {
        if (music_off) return;
        last.played = start(&music, e);
    } else if (e->kind == KIND_FM) {
        if (sfx_off && c != 0x7F) return;   /* 0AE4: 7F ignores FD12 */
        kof_audio_update();
        if (fm_active && fm_priority < e->priority) return;
        fm_active = true; fm_priority = e->priority;
        last.played = start(&fm, e);
    } else {
        adpcm(c);
    }
}

static uint8_t pending[3]; static int have, need;
void kof_audio_latch(uint8_t byte) {
    if (!table) return;
    if (!have) need = 1 + (byte < 0x20 ? params(byte) : 0);
    pending[have++] = byte;
    if (have == need) { bool in = audio_inside; audio_inside = true; command(pending, need); audio_inside = in; have = 0; }
}

static uint32_t st_ticks, st_samples; static int st_peak;
#ifdef KOF_AUDIO_PROF
/* Audio-only PC sampler (diagnostic build, make KOF_AUDIO_PROF=from,to): every 50 us the interrupted MIPS PC, counted
 * only inside kof_audio_frame, from its call `from` to `to`, in 32-byte buckets (an open-addressing table, no sample
 * kept); then the top buckets as KOF APROF lines (map them with mips64-elf-nm on the ELF) and the samples outside */
#define APROF_N 8192
static uint32_t ap_pc[APROF_N], ap_cnt[APROF_N], ap_in, ap_out, ap_lost, ap_calls; static volatile bool ap_on, ap_inside;
static void ap_tick(int ovfl) {
    (void)ovfl;
    if (!ap_on) return;
    if (!ap_inside) { ap_out++; return; }
    uint32_t pc = (uint32_t)C0_EPC() & ~31u, h = (pc >> 5) * 2654435761u >> 19;
    for (int k = 0; k < 64; k++, h = (h + 1) & (APROF_N - 1)) {
        if (ap_pc[h] == pc) { ap_cnt[h]++; ap_in++; return; }
        if (!ap_pc[h]) { ap_pc[h] = pc; ap_cnt[h] = 1; ap_in++; return; }
    }
    ap_lost++;
}
static void ap_frame(bool enter) {
    static const uint32_t r[2] = {KOF_AUDIO_PROF};
    if (!enter) { ap_inside = false; return; }
    ap_calls++;
    if (ap_calls == r[0]) {   /* the sampler's own timer is the one allocation allowed inside the sound */
        audio_strict = false; timer_init(); new_timer(TICKS_FROM_US(50), TF_CONTINUOUS, ap_tick); audio_strict = true; ap_on = true;
    }
    if (ap_calls == r[1] && ap_on) {
        ap_on = false;
        debugf("KOF APROF calls=%lu..%lu inside=%lu outside=%lu lost=%lu\n", (unsigned long)r[0], (unsigned long)r[1],
               (unsigned long)ap_in, (unsigned long)ap_out, (unsigned long)ap_lost);
        for (int n = 0; n < 300; n++) {
            uint32_t b = 0, bi = 0;
            for (uint32_t i = 0; i < APROF_N; i++) if (ap_cnt[i] > b) { b = ap_cnt[i]; bi = i; }
            if (!b) break;
            debugf("KOF APROF %08lx %lu\n", (unsigned long)ap_pc[bi], (unsigned long)b);
            ap_cnt[bi] = 0;
        }
    }
    ap_inside = ap_on;
}
#else
static inline void ap_frame(bool enter) { (void)enter; }
#endif
void kof_audio_frame(void) {
    audio_inside = true;
    ap_frame(true);
    uint32_t t0 = TICKS_READ();
    /* the AI idle (libdragon audio.c: AI status bit 30, busy): it played every buffer queued, and it stays idle
     * until this feed writes one (audio_write_end), so every gap in the sound is seen at the next feed */
    if (!(*(volatile uint32_t *)0xA450000C & (1u << 30))) st_ai_dry++;
#ifdef KOF_AUDIO_TRACE
    uint32_t lv0 = ring.wr - ring.rd; bool pd0 = ring.pending; int nmix = 0;
#endif
    ring_complete();
    kof_audio_update();
    while (audio_can_write()) {
        short *b = audio_write_begin(); int n = audio_get_buffer_length();
        mix(b, n);
        for (int i = 0; i < 2 * n; i += 16) { int v = b[i] < 0 ? -b[i] : b[i]; if (v > st_peak) st_peak = v; }   /* statistics */
        audio_write_end(); st_samples += (uint32_t)n;
#ifdef KOF_AUDIO_TRACE
        nmix++;
#endif
    }
    if (ring.on && ring.wr - ring.rd < RING_AHEAD) ring_issue();
#ifdef KOF_AUDIO_TRACE
    if (nmix >= 4) debugf("KOF ATRACE frame=%lu ai_all_free buffers=%d\n", (unsigned long)kof_audio_trace_frame, nmix);
    if (tr_after_start < 6)
        debugf("KOF ATRACE frame=%lu feed %lu after start: level_in=%lu pending_in=%d buffers=%d buffer_len=%d level_out=%lu pending_out=%d rd=%lu\n",
               (unsigned long)kof_audio_trace_frame, (unsigned long)tr_after_start, (unsigned long)lv0, pd0, nmix, audio_get_buffer_length(),
               (unsigned long)(ring.wr - ring.rd), ring.pending, (unsigned long)ring.rd);
    if (tr_after_start != ~0u) tr_after_start++;
#endif
    st_ticks += TICKS_READ() - t0;
    ap_frame(false);
    audio_inside = false;
}
kof_audio_stats_t kof_audio_stats(void) {
    extern int64_t __mixer_profile_rsp;   /* libdragon mixer.c: highpri begin .. highpri_sync */
    static int64_t rsp0;
    kof_audio_stats_t r = {st_ticks, st_samples, (uint32_t)(__mixer_profile_rsp - rsp0) - st_overlap, st_peak, st_decode, st_wait, st_under, st_starts, st_start_waits, st_ai_dry};
    rsp0 = __mixer_profile_rsp; st_ticks = st_samples = 0; st_peak = 0; st_decode = st_wait = st_under = st_starts = st_overlap = st_start_waits = st_ai_dry = 0;
    return r;
}

/* the boot-time part of the memory plan (see "Memory" above) */
static void silent_read(void *ctx, samplebuffer_t *sbuf, int wpos, int wlen, bool seeking) {
    (void)ctx; (void)wpos; (void)seeking; memset(samplebuffer_append(sbuf, wlen), 0, (size_t)wlen << SAMPLES_BPS_SHIFT(sbuf));
}
static void reserve(void) {
    int nwav = 0, nfd = 0;
    for (int i = 0; i < count; i++) if (table[i].flags & F_WAV64) { nwav++; nfd += table[i].kind == KIND_ADPCM ? 3 : 1; }
    eidx = malloc((size_t)count * sizeof *eidx);
    efile = malloc((size_t)nwav * sizeof *efile);
    audio_fd = malloc((size_t)nfd * sizeof *audio_fd);
    int vad_cb = 0, first_opus = -1, first_vad = -1;
    for (int i = 0, j = 0; i < count; i++) {
        const entry_t *e = &table[i];
        eidx[i] = -1;
        if (!(e->flags & F_WAV64)) continue;
        efile_t *ef = &efile[j]; eidx[i] = (int16_t)j++;
        *ef = (efile_t){.fd = {-1, -1, -1}};
        char path[32]; entry_path(path, sizeof path, e);
        int n = e->kind == KIND_ADPCM ? 3 : 1;   /* set 7: one per slot */
        for (int k = 0; k < n; k++) {
            int fd = open(path, O_RDONLY);
            if (fd < 0) break;
            audio_fd[audio_nfd++] = fd;
            ef->fd[k] = (int16_t)fd;
        }
        int fd = ef->fd[0];
        if (fd < 0) continue;
        uint8_t h[24 + VAD_HEAD];
        int got = read(fd, h, sizeof h);
        lseek(fd, 0, SEEK_SET);
        if (got >= 24 && h[5] == 3 && first_opus < 0) first_opus = i;
        if (got == (int)sizeof h && h[5] == 1) {   /* VADPCM: npredictors * order * channels vectors of 16 bytes */
            int cb = (int8_t)h[24] * (int8_t)h[25] * (int8_t)h[6] * 16;
            if (cb > vad_cb) vad_cb = cb;
            if (first_vad < 0) first_vad = i;
        }
        if (e->kind == KIND_MUSIC) {   /* <label>.loop: the loop point's byte offset and the intro's length */
            strcpy(strrchr(path, '.'), ".loop");
            int lf = open(path, O_RDONLY);
            uint8_t b[8];
            if (lf >= 0) {
                efile_t *f = ef;
                f->loop_ok = read(lf, b, 8) == 8;
                f->loop_byte = (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3];
                f->loop_len = (uint32_t)b[4] << 24 | b[5] << 16 | b[6] << 8 | b[7];
                close(lf);
            }
        }
    }
    /* the mixer's sample buffers of the stream channels: stereo for the music, mono for FM and the slots (every FM and
     * set-7 render is mono, as the ADPCM-A voices) */
    static waveform_t silent2 = {.name = "silent", .bits = 16, .channels = 2, .frequency = KOF_AUDIO_RATE, .len = 1, .read = silent_read};
    static waveform_t silent1 = {.name = "silent", .bits = 16, .channels = 1, .frequency = KOF_AUDIO_RATE, .len = 1, .read = silent_read};
    const int chs[5] = {music.ch, fm.ch, slots[0].s.ch, slots[1].s.ch, slots[2].s.ch};
    for (int i = 0; i < 5; i++) { mixer_ch_play(chs[i], i ? &silent1 : &silent2); mixer_ch_stop(chs[i]); }
    /* the music ring */
    ring.pcm = malloc(RING * 4);
    int cap = 2 * KOF_OPUS_FRAME_MAX * 4;
    samplebuffer_init(&ring.sb, malloc_uncached(cap), cap);
    samplebuffer_set_bps(&ring.sb, 32);
    /* VADPCM headers + codebooks, one per stream; the readers and the Opus decoder, from one open of each */
    vad.cap = (VAD_HEAD + vad_cb + 15) & ~15;
    for (int i = 0; i < VAD_STREAMS; i++) vad.buf[i] = malloc_uncached(vad.cap);
    wav64_t w;
    char path[32];
    if (first_vad >= 0) { entry_path(path, sizeof path, &table[first_vad]); pending_fd = efile_of(&table[first_vad])->fd[0]; wav64_open(&w, path); wav64_close(&w); }
    if (first_opus >= 0) {
        entry_path(path, sizeof path, &table[first_opus]); pending_fd = efile_of(&table[first_opus])->fd[0]; wav64_open(&w, path);
        kof_opus_set_comb_window(opus1.freq, (int)opus1.st->frame_size);
        extern void kof_celt_freq_reserve(int n);   /* celt_synthesis' IMDCT input (tools/patch_libopus.py) */
        kof_celt_freq_reserve((int)opus1.st->frame_size);
        extern void kof_opus_reserve_plans(const void *mode, int frame);   /* the RSP FFT plans of its two IMDCT sizes (tools/patch_opus_rsp.py) */
        kof_opus_reserve_plans(opus1.st->mode, (int)opus1.st->frame_size);
        /* one frame decoded here takes what the decoder's RSP side allocates on its first use (libopus_rsp.c: the
         * IMDCT's work RAM, the mode's swizzled window); the next song re-initialises the decoder (wav64_open) */
        int n = (int)opus1.st->frame_size;
        samplebuffer_flush(&ring.sb); samplebuffer_set_waveform(&ring.sb, w.wave.read, w.wave.ctx);
        samplebuffer_get(&ring.sb, 0, &n);
        kof_opus_finish(); rspq_highpri_sync();
        samplebuffer_flush(&ring.sb);
        wav64_close(&w);
    }
    pending_fd = -1;
    audio_strict = true;
    heap_stats_t hs; sys_get_heap_stats(&hs);
    debugf("KOF AUDIO reserved at boot: index %d, WAV64 %d (%d handles), VADPCM %d x %d B, Opus %s, mixer %d B stereo + 4 x %d B mono, ring %d B; allocation check on; heap used %d\n",
           count, nwav, audio_nfd, VAD_STREAMS, vad.cap, opus1.st ? "1 decoder" : "none", mixer_stereo_bytes, mixer_mono_bytes, RING * 4 + cap, hs.used);
}
bool kof_audio_init(void) {
    wav64_init_compression(3);   /* the music is Opus (tools/pack_music.py, docs/AUDIO.md §9) */
    FILE *f = fopen("rom:/audio/index.bin", "rb");
    if (!f) return false;
    char magic[4]; uint8_t n[2];
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "KOFA", 4) || fread(n, 1, 2, f) != 2) { fclose(f); return false; }
    count = n[0] << 8 | n[1];
    table = malloc(count * sizeof(entry_t));
    bool ok = (int)fread(table, sizeof(entry_t), count, f) == count;
    fclose(f);
    if (!ok) { free(table); table = NULL; return false; }
    vrom_pi = dfs_rom_addr("audio/vrom.bin");
    if (!vrom_pi) { free(table); table = NULL; return false; }
    /* Each channel's sample buffer (mixer.c allocates it on the channel's first play: reserve), from the design
     * instead of mixer.c's 1/8 s. Every mixer_poll mixes one AI buffer, n = audio_get_buffer_length() samples
     * (kof_audio_frame; the tests poll in pieces of at most n). Every stream plays at KOF_AUDIO_RATE or below (music,
     * FM and set-7 renders at 24 kHz, ADPCM-A at 18 518 Hz or at the AI's rate), so a channel steps at most
     * s = max(1, KOF_AUDIO_RATE / AI rate) per output sample and mixer_exec asks samplebuffer_get for at most
     * w = ceil(s n) + 1 samples, plus MIXER_LOOP_OVERREAD bytes when the waveform has no loop (32 mono samples, 16
     * stereo; the music ring and every effect: the music loops in the ring, the rest is set not to loop) or a loop
     * longer than the buffer (a VADPCM song of an old pack: unrolled, no overread). Before the reader appends,
     * samplebuffer_append keeps only the samples already read past the request's start, from an 8-byte boundary (up
     * to 3 more mono samples, 1 stereo). The readers append at most: the request rounded to 8 bytes (samplebuffer_get;
     * raw PCM, ADPCM-A, the music ring) or to 32 samples (VADPCM, wav64_vadpcm.c), so at most 31 samples past it.
     * A mono channel holds at most w + 32 + 31 + 3 samples, the stereo one (music) w + 16 + 31 + 1. */
    int npoll = audio_get_buffer_length(), afreq = audio_get_frequency();
    int w = (int)(((int64_t)npoll * KOF_AUDIO_RATE + afreq - 1) / afreq);
    if (w < npoll) w = npoll;
    w += 1;
    mixer_mono_bytes = ((w + MIXER_LOOP_OVERREAD / 2 + 31 + 3) * 2 + 7) & ~7;
    mixer_stereo_bytes = ((w + MIXER_LOOP_OVERREAD / 4 + 31 + 1) * 4 + 7) & ~7;
    for (int ch = 0; ch < KOF_AUDIO_MIXER_CHANNELS; ch++)
        mixer_ch_set_limits(ch, 16, KOF_AUDIO_RATE, ch == music.ch ? mixer_stereo_bytes : mixer_mono_bytes);
    reserve();
    return true;
}

void kof_audio_test_native_rate(bool on) { native_rate = on; }
void kof_audio_test_music_mix(int16_t *b, int n) {   /* kof_audio_frame's music steps around one mixer_poll */
    ring_complete();
    mix(b, n);
    if (ring.on && ring.wr - ring.rd < RING_AHEAD) ring_issue();
}

/* Test hooks (src/audio/test): an index entry, and a native voice on any
 * mixer channel (the CPU measurement plays six at once). */
static native_t bench[8];
bool kof_audio_test_play_native(int ch, uint16_t key, bool native_rate_now) {
    const entry_t *e = find(key);
    if (!e || !(e->flags & F_NATIVE) || ch < 0 || ch >= 8) return false;
    native_t *v = &bench[ch];
    v->e = e;
    v->wave = (waveform_t){.name = "adpcma", .bits = 16, .channels = 1, .frequency = ADPCMA_RATE,
                           .len = (int)adpcma_length(e->start, e->end), .read = native_read, .ctx = v};
    mixer_ch_play(ch, &v->wave);
    mixer_ch_set_vol(ch, 1.0f, 1.0f);
    if (native_rate_now) mixer_ch_set_freq(ch, audio_get_frequency());
    return true;
}
bool kof_audio_test_entry(uint16_t key, uint16_t *start, uint16_t *end, uint8_t *level_pan, uint32_t *pi) {
    const entry_t *e = find(key);
    if (!e || !(e->flags & F_NATIVE)) return false;
    *start = e->start; *end = e->end; *level_pan = e->level_pan; *pi = vrom_pi + e->offset;
    return true;
}
kof_audio_last_t kof_audio_last(void) { return last; }
