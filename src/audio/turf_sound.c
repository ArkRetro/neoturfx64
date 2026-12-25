/* turfmast's sound by commands (docs/TURF_SONIDO.md, paso 4): every command the game sends, recorded in isolation in
 * MAME 0.264 from the user's ROM (tools/turf_render.py, turf_cut.py, turf_loops.py, turf_pack.py) and played by
 * libdragon's mixer. No Z80, no YM2610 and no FM synthesis: the rules of 200-m1 for the bytes the game sends are
 * this file's, read from the driver (the routine of each in brackets):
 *   - a byte under 0x20 other than 0F is the mode (2050, F81C); 02, 04, 05, 06, 0C and 0F act at once (2076):
 *       02 the empty song 24DE (2101): the music stops, and the song start's volume (4FA3: F805 = 0, F808 = 0, the
 *          step of 4F88(0) = FFFF: full at the next tick);
 *       04 music and effects stop (215D: 4C84, 504E); 05 the music (4C84); 06 the effects (504E);
 *       0C the next effect word does not play: it stops the effects that word started (210F, 2115 -> 5210);
 *       0F the driver's own effect 24F7, the coin (2156 -> 507B); it leaves the mode as it is;
 *   - a byte from 0x20 on is the value (F81B), by the mode (20B3):
 *       00 the song 0x22-0x33 (20D4; 4FA3 resets the volume as 02 does);
 *       0A the fade out: F808 = 1 and 4F88(byte - 0x20): the master volume F804 (16 bits) goes down by the step
 *          0x1500[n] x 16 (n = 0: FFFF) at every pass of the main loop (4D40), one per tick of timer A (71 928
 *          cycles of the 68000, 5.994 ms), down to 0. The music's level is L x F805 / 255 (the tables 0x1400 /
 *          0x1500: 2D5C): here the music channel's volume F805 / 255;
 *       10-1F the effect (2126 -> 507B), its word mode << 8 | byte: its header's four stop words are stopped first
 *          (5210), then each track gets one of the 8 slots by 50DB's rule (below), or is dropped;
 *       07, 08, 09, 0B (tempo, the next song's fade, fade in): the game sends none; logged if they come.
 *   - 50DB, per track (its group D, priority E; lower = more important), over the 8 slots in order: a free slot is
 *     taken (D = 0: at once; else the search goes on); a slot of the same group D started by another command: if its
 *     priority < E the track is dropped (at once), else that slot's track is ended and the slot taken; any other busy
 *     slot, when no free one was found: the one with the largest priority >= E (the last of equals) is taken from
 *     its track. A slot is busy for its command's track time (index busy_us, the driver's), from the command.
 *   - 03 never reaches the ring (the NMI's reset, 1F4B): everything stops, mode 0, full volume.
 * The sound of an effect plays on the mixer pair of its first track's slot; its slot taken or stopped, it stops.
 * The music has its own pair. Two things of the driver are not here (docs/TURF_SONIDO.md, desviaciones): its
 * channel allocator 4A03 / 4389 lets an effect take a music note's ADPCM-A channel when all six sound, and its
 * ticks are lost under load (1E91). The replies the 68000 reads are src/audio/snd_proto.c's. */
#include "p3_sound.h"
#include <libdragon.h>
#include <samplebuffer.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

typedef struct __attribute__((packed)) {
    uint16_t word; uint8_t kind, flags, group, tracks, prio[4]; uint32_t busy_us, samples; float freq; uint16_t stops[4];
} tf_entry_t;
enum { KIND_SONG = 1, KIND_EFFECT = 2, KIND_SILENT = 3 };
enum { CH_MUSIC = 0, CH_SLOT0 = 2, NSLOT = 8, CHANNELS = CH_SLOT0 + 2 * NSLOT };   /* a pair each: a stereo WAV64 takes two */

p3_sound_stats_t p3_sound_stats;
static tf_entry_t *ent; static int nent;
static uint8_t fade_tab[256];
static wav64_t wav[CHANNELS / 2]; static bool wav_open[CHANNELS / 2];
static uint32_t rate; static float dac_hz;   /* (the mixer's rate asked, and the DAC's real one) */
static bool ready;
static uint32_t frame;
static uint8_t mode;          /* F81C */
static uint8_t f81b;          /* F81B: the last value byte */
static bool stop_next;        /* F816 */
static uint32_t serial;       /* F819: one a byte */
static struct { bool on, sound; uint16_t word; uint8_t prio, group; uint32_t serial, busy_us; uint64_t t0; } slot[NSLOT];
static uint32_t f804 = 0xFFFF, f806 = 0xFFFF; static bool f808;   /* the master volume, its step, fade out */
static uint64_t mixpos;       /* samples given to the mixer since power-on: the sound's own clock, as the Z80's is its own */
static float tick_acc;        /* samples toward the next tick (4D40: a pass of the main loop, 71 928 cycles of the 68000's clock, 6 ms) */
static uint16_t warned[64]; static int nwarned;

static const tf_entry_t *find(uint16_t word) {
    int lo = 0, hi = nent - 1;   /* (sorted by word: tools/turf_pack.py) */
    while (lo <= hi) { int m = (lo + hi) / 2; if (ent[m].word == word) return &ent[m]; if (ent[m].word < word) lo = m + 1; else hi = m - 1; }
    return NULL;
}
static void warn(uint16_t word, const char *what) {
    for (int i = 0; i < nwarned; i++) if (warned[i] == word) return;
    if (nwarned < 64) warned[nwarned++] = word;
    debugf("TF SOUND %04x %s\n", word, what);
}

/* The loop of a VADPCM WAV64 that does not start at 0 (here the songs and 105C-105E; src/audio/p3_sound.c's reader
 * wrapper, copied with its comment: in Pulstar 80-87, 8A, 8C-8E, 91, FF). The installed
 * libdragon's reader (src/audio/wav64_vadpcm.c waveform_vadpcm_read) cannot play it:
 *   - at the loop's start it seeks with SEEK_CUR from where the file pointer is (past the data), not from
 *     base_offset: the next read is short and asserts ("invalid read past end");
 *   - a read that reaches the end asserts loop_len == len (the whole file looping). In ares 8A stops on that at the
 *     end of its first pass (25 s; docs/P3_SONIDO.md 6).
 *   - the mixer's next read after one that ended right at the end starts at the loop's start without a seek.
 * p3_vadpcm_read wraps the reader. At the loop's start (every read from there) it waits for the RSP (its decode of the previous read writes
 * the decoder's state back when it ends), puts back the state at that point (loop_state: tools/p3_loopchk.c --fix
 * writes it, this audioconv64 leaves it 0), seeks itself, SEEK_SET to base_offset + start / 16 * 9 * channels (a
 * 16-sample frame is 9 bytes a channel), and hands over to the reader as an ordinary read. During that call loop_len
 * reads as len, so the reader's end check takes back what it decoded past the end (samplebuffer_undo) and asserts
 * nothing.
 * The loop's start must be a multiple of 32 (tools/p3_rate.py puts it there): the reader decodes 32 samples, two
 * frames, at a time into a buffer of an even address, and reads the ROM straight into it only when the file offset
 * is even too; from an odd frame its reads go through a copy that stays in the CPU's cache, and the RSP decodes
 * what was in RDRAM. From the loop's start the reads may also pass the end by one frame: --fix adds it.
 * The header's start is the libdragon one (src/audio/wav64_internal.h, wav64_header_vadpcm_t, version 2). */
typedef struct __attribute__((packed, aligned(8))) {
    int8_t npredictors, order; uint16_t padding; uint32_t padding1;
    struct __attribute__((aligned(8))) { int16_t v[8]; } loop_state[2], state[2];
} p3_vadpcm_head_t;
static WaveformRead vadpcm_read;   /* the reader wav64_open set (the same for every VADPCM file) */
static void p3_vadpcm_read(void *ctx, samplebuffer_t *sbuf, int wpos, int wlen, bool seeking) {
    wav64_t *w = ctx;
    /* every read from the loop's start, seeking or not: when a read ended right at the end, the mixer's next one
     * (src/audio/mixer.c waveform_read) starts at the loop's start without seeking (it forces it only for a loop
     * from 0), and the file pointer is at the end. In the first pass a read can start there too: then the state put
     * back is the one it had (loop_state is the first pass's, tools/p3_loopchk.c) and the seek goes where it was */
    bool to_loop = wpos != 0 && wpos == w->wave.len - w->wave.loop_len, sought = seeking;
    (void)sought;
    assertf(!seeking || wpos == 0 || to_loop, "p3: seek to %x (%x %x)", wpos, w->wave.len, w->wave.loop_len);
    if (to_loop) {
        p3_vadpcm_head_t *h = w->ext;
        rspq_wait();   /* the RSP's decode of the previous read writes the state back when it ends: after it */
        memcpy(h->state, h->loop_state, sizeof h->state);
        lseek(w->current_fd, w->base_offset + wpos / 16 * 9 * w->wave.channels, SEEK_SET);
        seeking = false;
    }
    int loop_len = w->wave.loop_len;
    if (loop_len) w->wave.loop_len = w->wave.len;
    vadpcm_read(ctx, sbuf, wpos, wlen, seeking);
    w->wave.loop_len = loop_len;
}
static void loop_fix(wav64_t *w) {
    if (!w->wave.loop_len || w->wave.loop_len == w->wave.len || w->format != 1) return;   /* (1: VADPCM) */
    assertf((w->wave.len - w->wave.loop_len) % 32 == 0, "p3: %s: loop start %x not a multiple of 32 (tools/p3_rate.py)",
            w->wave.name, w->wave.len - w->wave.loop_len);
    assertf(!vadpcm_read || vadpcm_read == w->wave.read, "p3: another reader");
    vadpcm_read = w->wave.read; w->wave.read = p3_vadpcm_read;
}


#ifdef TF_LOOPTEST   /* make TF_LOOPTEST=1 TF_AIDUMP=1 (development, tools/turf_aicheck.py --loops): at power-on every looping
                     * item from 2 s before its loop's end, through the AI (dumped) for 4 s: the seam as the console
                     * plays it. The time before is mixed and dropped (mixer_poll at full speed), so no 100 s wait */
static void ai_dump(const short *b, int len, uint32_t n); static void play_pair(int ch, const tf_entry_t *e); static void stop_pair(int ch);
static void loop_test(void) {
    static short scratch[2 * 2048] __attribute__((aligned(16)));
    int len = audio_get_buffer_length();
    for (int i = 0; i < nent; i++) {
        const tf_entry_t *e = &ent[i];
        if (!(e->flags & 1)) continue;
        play_pair(CH_MUSIC, e); mixer_ch_set_vol(CH_MUSIC, 1, 1);
        double seam = (double)e->samples * 32000.0 / e->freq;   /* (the output sample of the loop's end, at the mixer's 32 kHz) */
        uint32_t nff = seam > 64000 ? (uint32_t)((seam - 64000) / len) : 0;
        for (uint32_t k = 0; k < nff; k++) mixer_poll(scratch, len);
        debugf("KOF LOOPTEST %04x %lu %lu %lu\n", e->word, (unsigned long)p3_sound_stats.buffers, (unsigned long)(nff * (uint32_t)len), (unsigned long)len);
        for (int k = 0; k < 4 * 32000 / len + 1; k++) {
            short *b = audio_write_begin(); mixer_poll(b, len);
            ai_dump(b, len, p3_sound_stats.buffers++); audio_write_end();
        }
        stop_pair(CH_MUSIC);
    }
    debugf("KOF LOOPTEST end\n");
}
#endif
bool p3_sound_init(void) {
    FILE *f = fopen("rom:/tf/index.bin", "rb");
    if (!f) { debugf("TF SOUND no rom:/tf/index.bin: silent\n"); return false; }
    char magic[4]; uint32_t n = 0;
    bool ok = fread(magic, 4, 1, f) == 1 && !memcmp(magic, "TFSN", 4) && fread(&n, 4, 1, f) == 1 && n && n < 1024;
    if (ok) { ent = malloc(n * sizeof *ent); ok = ent && fread(ent, sizeof *ent, n, f) == n; }
    ok = ok && fread(magic, 4, 1, f) == 1 && !memcmp(magic, "FADE", 4) && fread(fade_tab, 256, 1, f) == 1;
    fclose(f);
    if (!ok) { debugf("TF SOUND bad rom:/tf/index.bin: silent\n"); return false; }
    nent = (int)n;   /* (big-endian on both sides) */
    rate = 32000;
#ifndef P3_AI_BUFFERS   /* (make P3_AI_BPS / P3_AI_BUFFERS: the AI's queue, docs/TURF_SONIDO.md) */
#define P3_AI_BUFFERS 4
#endif
    audio_init(rate, P3_AI_BUFFERS);
    {   /* the AI's real rate: its clock over audio.c's divider */
        int clk = get_tv_type() == TV_PAL ? 49656530 : get_tv_type() == TV_MPAL ? 48628322 : 48681818;   /* (audio.c AI_*_DACRATE) */
        dac_hz = (float)clk / (float)(((2 * clk / (int)rate) + 1) / 2);
    }
    mixer_init(CHANNELS);
    for (int ch = 0; ch < CHANNELS; ch++) mixer_ch_set_limits(ch, 16, rate + rate / 64, 0);
    ready = true;
    debugf("TF SOUND %d commands\n", nent);
#ifdef TF_LOOPTEST
    loop_test();
#endif
    return true;
}

static void stop_pair(int ch) {
    mixer_ch_stop(ch); mixer_ch_stop(ch + 1);
    int w = ch / 2;
    if (wav_open[w]) { wav64_close(&wav[w]); wav_open[w] = false; }
}
static void play_pair(int ch, const tf_entry_t *e) {
    stop_pair(ch);
    int w = ch / 2; char path[24];
    snprintf(path, sizeof path, e->word == 0x0F ? "rom:/tf/%02X.wav64" : "rom:/tf/%04X.wav64", e->word);   /* (tools/turf_pack.py: 0F, then 0022-0033, 10xx, 11xx) */
    wav64_open(&wav[w], path); wav_open[w] = true;
    loop_fix(&wav[w]);
    /* the file's rate (tools/turf_pack.py: the DAC's, 32 006.45 Hz, or 3/4 of it; a loop a hair off). The mixer's step
     * (12 fraction bits, truncated: mixer.c MIXER_FX64) is the rate over audio_get_frequency(), which says 31 995 while
     * the AI's divider plays 32 006.45 (audio.c): a 32 kHz file came out 202 ppm fast. The step wanted is the file's
     * rate over the DAC's, to the nearest 1/4096; the rate given is the middle of that step's interval */
    { float st = (float)(int)(e->freq / dac_hz * 4096.0f + 0.5f);   /* (rounded by hand: libm's rintf is in a .text the P1 layout has no room for) */
      wav[w].wave.frequency = (st + 0.5f) / 4096.0f * (float)audio_get_frequency(); }
    wav64_play(&wav[w], ch);
    if (ch == CH_MUSIC) { float g = (float)(f804 >> 8) / 255.0f; mixer_ch_set_vol(ch, g, g); }   /* (a stereo pair: only its first channel takes a volume) */
    else mixer_ch_set_vol(ch, e->flags & 8 ? 0.0f : 1.0f, e->flags & 4 ? 0.0f : 1.0f);   /* (a sound panned to one side: mono, to that side only, tools/turf_pack.py) */
    p3_sound_stats.played++;
}

static bool slot_busy(int i) {
    if (!slot[i].on) return false;
    if ((float)(mixpos - slot[i].t0) >= (float)slot[i].busy_us * dac_hz * 1e-6f) { slot[i].on = false; }   /* (its track's time, on the sound's clock) */
    return slot[i].on;
}
static void slot_end(int i) {   /* 578D / 5210: the slot's track ends; its sound with it */
    if (slot[i].sound) stop_pair(CH_SLOT0 + 2 * i);
    slot[i].on = slot[i].sound = false;
}
static void stop_word(uint16_t w) {   /* 5210 */
    if (!w) return;
    for (int i = 0; i < NSLOT; i++) if (slot_busy(i) && slot[i].word == w && slot[i].serial != serial) slot_end(i);
}
static void stop_effects(void) { for (int i = 0; i < NSLOT; i++) if (slot[i].on) slot_end(i); }   /* 504E */
static void stop_music(void) { stop_pair(CH_MUSIC); }   /* 4C84 */
static int alloc(uint8_t D, uint8_t E) {   /* 50DB */
    int h = 0, pick = -1; uint8_t c = E;
    for (int i = 0; i < NSLOT; i++) {
        if (!slot_busy(i)) { h = 2; pick = i; if (!D) return pick; continue; }
        if (D && slot[i].group == D && slot[i].serial != serial) {
            if (slot[i].prio < E) return -1;
            slot_end(i); h = 2; pick = i; continue;
        }
        if (h == 2) continue;
        if (slot[i].prio >= c) { c = slot[i].prio; h = 1; pick = i; }
    }
    if (h == 1) slot_end(pick);
    return h ? pick : -1;
}
static void effect(uint16_t word, uint16_t sword) {   /* 507B; sword: the slots' word, F81C << 8 | F81B (52D0) */
    const tf_entry_t *e = find(word);
    if (!e || e->kind == KIND_SONG) { p3_sound_stats.ignored++; warn(word, "not in the pack: nothing plays"); return; }
    for (int k = 0; k < 4; k++) stop_word(e->stops[k]);
    int first = -1;
    for (int t = 0; t < e->tracks; t++) {
        int s = alloc(e->group, e->prio[t]);
        if (s < 0) continue;
        slot[s].on = true; slot[s].sound = false; slot[s].word = sword; slot[s].prio = e->prio[t]; slot[s].group = e->group;
        slot[s].serial = serial; slot[s].t0 = mixpos; slot[s].busy_us = e->busy_us;
        if (first < 0) first = s;
    }
    if (first < 0) { p3_sound_stats.dropped++; return; }
    if (e->kind == KIND_SILENT) return;   /* (keyed by the driver at pan and level 00: silent there too) */
    slot[first].sound = true; play_pair(CH_SLOT0 + 2 * first, e);
}
static void song(uint8_t b) {   /* 20D4 -> 4FA3 */
    const tf_entry_t *e = find(b);
    f804 = 0; f806 = 0xFFFF; f808 = false;   /* F805 = 0, F808 = 0, 4F88(F818 = 0); at the next tick FFFF (the recording has that tick) */
    if (!e || e->kind != KIND_SONG) { stop_music(); p3_sound_stats.ignored++; warn(b, "song not in the pack: the music stops"); return; }
    play_pair(CH_MUSIC, e);
}
static void tick(void) {   /* 4D40, once a pass of the main loop */
    uint32_t h = f804;
    if (!f808) { if ((h >> 8) != 0xFF) { h += f806; if (h > 0xFFFF || (h >> 8) == 0xFF) h = 0xFFFF; } }
    else if (h) h = h >= f806 ? h - f806 : 0;
    if (h != f804) { f804 = h; float g = (float)(f804 >> 8) / 255.0f; mixer_ch_set_vol(CH_MUSIC, g, g); }
}
void p3_sound_frame(void) {
    frame++;
}

static short *wbuf; static int wpos;   /* (the buffer being mixed, below) */
static void do_cmd(uint16_t c) {
    if (!ready) return;
#ifdef TF_SNDLOG   /* make TF_SNDLOG=1: each byte with the arcade frame it came in (snd_none.c's line; a word: the port's own) */
    debugf("KOF SNDCMD %lu %02x %lu\n", (unsigned long)frame, c, (unsigned long)(p3_sound_stats.buffers * (uint32_t)audio_get_buffer_length() + (wbuf ? (uint32_t)wpos : 0)));   /* (the sample it starts at) */
#endif
    if (c >= 0x100) { serial++; effect(c, c); return; }   /* tf_sound_effect: the word alone, the mode left as it is */
    uint8_t b = (uint8_t)c;
    serial++;
    if (b == 0x03) {   /* the NMI's reset (1F4B) */
        stop_music(); stop_effects(); mode = 0; f81b = 0; stop_next = false; f804 = f806 = 0xFFFF; f808 = false; return;   /* (the restart's 2040: F81B, F81C 0) */
    }
    if (b == 0x01) return;   /* the NMI's bank switch (1F0A): the BIOS's */
    if (b < 0x20) {
        if (b != 0x0F) mode = b;
        switch (b) {
        case 0x02: stop_music(); f804 = 0; f806 = 0xFFFF; f808 = false; break;
        case 0x04: stop_music(); stop_effects(); break;
        case 0x05: stop_music(); break;
        case 0x06: stop_effects(); break;
        case 0x0C: stop_next = true; break;
        case 0x0F: effect(0x000F, (uint16_t)(mode << 8 | f81b)); break;   /* (2156: F81B and F81C as they were, the slot's word) */
        default: break;
        }
        return;
    }
    uint8_t n = (uint8_t)(b - 0x20);
    f81b = b;   /* (205B -> 2096: every value byte) */
    if (mode >= 0x10) {
        uint16_t word = (uint16_t)(mode << 8 | b);
        if (stop_next) { stop_next = false; stop_word(word); return; }   /* 2115 */
        if (mode >= 0x12) { warn(word, "mode 12-1F: 10's table"); word = (uint16_t)(0x1000 | b); }
        effect(word, (uint16_t)(mode << 8 | b));
        return;
    }
    switch (mode) {
    case 0x00: song(b); break;
    case 0x0A: f808 = true; f806 = n ? (uint32_t)fade_tab[n] << 4 : 0xFFFF; break;   /* 2185 -> 4F88 */
    case 0x07: case 0x08: case 0x09: case 0x0B: p3_sound_stats.ignored++; warn((uint16_t)(mode << 8 | b), "tempo / fade in: not done (the game sends none)"); break;
    default: break;
    }
}

/* src/audio/p3_sound.c's mixing, AI queue and panel line, copied unchanged but for its test switches (its comments there) */
/* The mixing spread over the steps, and without waiting for the RSP. libdragon's buffer (1/25 s) mixed whole at one
 * call cost a step some 6 ms and the next one nothing; and the mixer waited for the RSP at each mix, some 1 ms a step.
 * Each call ends the mix queued by the last one (long done), hands its buffer to the AI if it was filled, takes the
 * commands that came meanwhile, and mixes the time since the last call and an eighth more (so the queue fills again
 * after a wait) into the buffer being written, in pieces of 8 samples; under 256 it waits for the next call. The last piece is
 * left queued (tools/patch_mixer.py). The first call fills every buffer. */
extern bool kof_mixer_split; extern void kof_mixer_finish(void);
static uint32_t mix_last; static uint64_t mix_credit; static bool mix_on;
static void do_cmd(uint16_t cmd);
static struct { uint16_t cmd; uint32_t frame; } cq[64]; static int ncq;   /* the commands since the last mix (>= 0x100: tf_sound_effect's words) */
static void flush_cmds(void) {
    uint32_t now = frame;
    for (int i = 0; i < ncq; i++) { frame = cq[i].frame; do_cmd(cq[i].cmd); }
    ncq = 0; frame = now;
}
/* the AI's queue on the CPU's clock: when it will have played all it was given. A buffer lasts its samples times the DAC's
 * period, which audio_init sets (src/audio.c: dacrate, the NTSC clock 48681818 Hz over the rate, rounded) */
static uint32_t play_end, pan_low; static float play_frac, buf_ticks;   /* (pan_low: depth_min for the panel) */
static void queue_put(int len) {
    if (!buf_ticks) buf_ticks = (float)((double)len * ((2 * 48681818 / (int)rate + 1) / 2) * TICKS_PER_SECOND / 48681818);
    uint32_t now = TICKS_READ();
    if (!p3_sound_stats.buffers) { play_end = now; p3_sound_stats.depth_min = ~0u; }
    else if ((int32_t)(now - play_end) > 0) { p3_sound_stats.dry_ticks += now - play_end; play_end = now; play_frac = 0; }
    play_frac += buf_ticks - (uint32_t)buf_ticks; play_end += (uint32_t)buf_ticks;
    if (play_frac >= 1) { play_frac -= 1; play_end++; }
}
volatile uint32_t tf_feed_t;   /* (the last feed: p1_n64.c TF_LPROF=2) */
uint32_t tf_gap_max, tf_gap_at, tf_depth_max, tf_depth_n; uint64_t tf_depth_sum;   /* (src/native/p1_n64.c's KOF TF AUDIO line) */
static void queue_look(uint32_t t) {
    if (!p3_sound_stats.buffers) return;
    int32_t d = (int32_t)(play_end - t); if (d < 0) d = 0;
    if (!P3_AI_BUSY()) { p3_sound_stats.ai_dry++; debugf("KOF TF DRY frame %lu queue_ms %ld\n", (unsigned long)frame, (long)TICKS_TO_MS((uint32_t)(t - play_end))); }   /* (rare: each cut, with how long the AI had been dry) */
    else if (d) {   /* the CPU's and the DAC's clocks drift apart (two crystals): what the AI has left of its buffer puts it right, whole
                     * buffers apart, to the nearest */
        int32_t b = (int32_t)buf_ticks, e = (int32_t)(buf_ticks * P3_AI_LEFT() / (4 * audio_get_buffer_length())) - d % b;
        if (e > b / 2) e -= b; else if (e < -b / 2) e += b;
        play_end += (uint32_t)e; d += e; if (d < 0) d = 0;
    }
    if ((uint32_t)d < p3_sound_stats.depth_min) p3_sound_stats.depth_min = (uint32_t)d;
    tf_depth_sum += (uint32_t)d; tf_depth_n++; if ((uint32_t)d > tf_depth_max) tf_depth_max = (uint32_t)d;
    if ((uint32_t)d < pan_low) pan_low = (uint32_t)d;
}
#ifdef TF_AIDUMP   /* make TF_AIDUMP=1 (development: tools/turf_aicheck.py): each buffer handed to the AI, as "KOF AI n ms_left
                    * base64" (n from 0; ms_left: the AI's queue before it, the play_end of queue_look), its samples
                    * big-endian L R pairs as libdragon has them */
static void ai_dump(const short *b, int len, uint32_t n) {
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static char o[4 * 1280 * 4 / 3 + 64];   /* (libdragon's buffer at 32 kHz: 1280 samples) */
    const uint8_t *p = (const uint8_t *)b; int m = len * 4, k = 0;
    int32_t d = (int32_t)(play_end - TICKS_READ()); if (d < 0) d = 0;
    /* (no sprintf, no fputs: those libc members would not fit the P1 layout's slot for the unnamed .text; debugf with
     * arguments is the fprintf already linked) */
    for (int i = 0; i < m; i += 3) {   /* (the last group zero-padded: the reader takes len * 4 bytes) */
        uint32_t v = (uint32_t)p[i] << 16 | (uint32_t)(i + 1 < m ? p[i + 1] : 0) << 8 | (i + 2 < m ? p[i + 2] : 0);
        o[k++] = t[v >> 18]; o[k++] = t[v >> 12 & 63]; o[k++] = t[v >> 6 & 63]; o[k++] = t[v & 63];
        if (k > (int)sizeof o - 8) break;
    }
    o[k] = 0; debugf("KOF AI %lu %lu %s\n", (unsigned long)n, (unsigned long)TICKS_TO_US((uint32_t)d) / 1000, o);
}
#endif
static void mix_end(void) {
    kof_mixer_finish();
    if (!wbuf || wpos < audio_get_buffer_length()) return;
#ifdef TF_AIDUMP
    ai_dump(wbuf, wpos, p3_sound_stats.buffers);
#endif
    queue_put(wpos); audio_write_end(); wbuf = NULL; p3_sound_stats.buffers++;
}
void p3_sound_cmd(uint8_t cmd) {
    if (ncq == (int)(sizeof cq / sizeof cq[0])) { mix_end(); flush_cmds(); }
    cq[ncq].cmd = cmd; cq[ncq++].frame = frame;
}
/* the port's own use of an effect (the pause's 102E, as the game's pause 0xD8EA sends it): its word played by the rules
 * above without the mode byte, so the driver's mode the game's sound API counts on (its 0x10ECDE) stays */
void tf_sound_effect(uint16_t word) {
    if (ncq == (int)(sizeof cq / sizeof cq[0])) { mix_end(); flush_cmds(); }
    cq[ncq].cmd = word; cq[ncq++].frame = frame;
}
uint32_t p3_sound_busy;   /* (ticks, since power-on: the updates that mixed) */
void p3_sound_update(void) {
    if (!ready) { ncq = 0; return; }
    uint32_t t = TICKS_READ();
    int len = audio_get_buffer_length(), todo;
    { static uint32_t last; if (last && t - last > tf_gap_max) { tf_gap_max = t - last; tf_gap_at = frame; } last = t; }
    tf_feed_t = t;
#ifdef TF_SNDLOG   /* (development: the feed points either side of each longest gap so far, src/native/p1_n64.c kick_feed's caller) */
    { extern void *tf_feed_ra; static void *last_ra; static uint32_t last, gmax;
      if (last && t - last > gmax && t - last > TICKS_FROM_MS(12)) { gmax = t - last; debugf("KOF TF GAP %lu us frame %lu from %p to %p\n", (unsigned long)TICKS_TO_US(t - last), (unsigned long)frame, last_ra, tf_feed_ra); }
      last = t; last_ra = tf_feed_ra; tf_feed_ra = 0; }
#endif
    queue_look(t);
    if (!mix_on) { mix_on = true; todo = 1 << 20; }
    else {
        mix_credit += (uint64_t)(t - mix_last) * rate * 9 / 8;
        todo = (int)(mix_credit / TICKS_PER_SECOND) & ~7;
        if (todo < 256) { mix_last = t; return; }
        mix_credit -= (uint64_t)todo * TICKS_PER_SECOND;
    }
    mix_last = t;
    mix_end(); flush_cmds();
    while (todo > 0) {
        mix_end();
        if (!wbuf) {
            if (!audio_can_write()) {
                if (P3_AI_FULL()) { mix_credit = 0; break; }   /* the queue is full */
                p3_sound_stats.resync++;   /* the AI has room but its interrupt did not say so (yet): audio_write_begin asks it itself */
            }
            wbuf = audio_write_begin(); wpos = 0;
        }
        int k = len - wpos < todo ? len - wpos : todo;
        /* the driver's ticks (4D40) on the sound's clock: while the volume moves, a piece ends at the next tick, so
         * each step of F805 starts at its own sample (8-sample pieces, the split mixing's) */
        const float per_tick = 71928.0f / 12000000.0f * dac_hz;
        bool moving = f808 ? f804 != 0 : (f804 >> 8) != 0xFF;
        if (moving) { int t = ((int)(per_tick - tick_acc) + 7) & ~7; if (t < 8) t = 8; if (t < k) k = t; }
        kof_mixer_split = true; mixer_poll(wbuf + 2 * wpos, k); kof_mixer_split = false;
        wpos += k; todo -= k; mixpos += (uint64_t)k;
        for (tick_acc += (float)k; tick_acc >= per_tick; tick_acc -= per_tick) tick();
    }
    p3_sound_busy += TICKS_READ() - t;
}

/* SON. since the panel went on: C the updates that found the AI stopped (cuts), ms their length, COLA the least queue in
 * ms, R the resyncs, P the misplaced mixes */
void p3_sound_line(char *o, int n, bool from_zero) {
    static p3_sound_stats_t z; static uint32_t zp;
    if (from_zero) { z = p3_sound_stats; zp = kof_mixer_badpos; pan_low = ~0u; return; }
    snprintf(o, (size_t)n, "SON. C%lu %luMS COLA%lu R%lu P%lu", (unsigned long)(p3_sound_stats.ai_dry - z.ai_dry), (unsigned long)TICKS_TO_MS(p3_sound_stats.dry_ticks - z.dry_ticks),
             (unsigned long)TICKS_TO_MS(pan_low), (unsigned long)(p3_sound_stats.resync - z.resync), (unsigned long)(kof_mixer_badpos - zp));
}
