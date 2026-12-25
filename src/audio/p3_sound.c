/* P3: Pulstar's sound by commands (src/audio/p3_sound.h, docs/P3_SONIDO.md). The rules are the Z80 driver's
 * (089-m1, "Ver 2.0 by Mr.Pac h Ber.02/02/14", docs/AUDIO.md P1), for the commands the game sends:
 *   03       0D1F: reset; the YM2610 silenced, and 00EF/00F2 set FE30 = FE31 = FF: music and effects off;
 *   07       0DA3: FE30 = FE31 = 0, both on;
 *   80-BF    04C3: ADPCM-B, one slot (FCD0); refused while FE31 != 0; a playing record more important (its byte 0
 *            lower) keeps the slot: every record's byte 0 is 0, so a new one always replaces the old;
 *   C0-FF    01F5 -> 0376: ADPCM-A, three slots (FBEC, FBF5, FBFE: the YM2610's channels 3, 4, 5); refused while
 *            FE31 != 0; the first free slot, else the first whose priority (byte 2) is >= the new one's (lower =
 *            more important), else the command is dropped. A slot is free again when the driver sees the end of its
 *            sample (the flag reset of its channel): the busy time tools/p3_pack.py measured in the recording,
 *            here counted in the arcade's frames from the command (p3_sound_frame);
 *   7F       08AF: the coin's FM/SSG effect (the game's pc 05F4 and the BIOS's C129FC send it). It plays even while
 *            FE31 != 0 (08CF: the command [52F5] skips that check and sets FE40 = 4); a playing one keeps the effect
 *            only if more important (FE18 set and FE19 lower than the new record's byte 0): 7F is the only one, so a
 *            new 7F restarts it. It takes none of the ADPCM's slots: its own channel. 03 stops it;
 *   00       nothing (the NMI handler's 0066 ignores it); 01, 02 are the BIOS's (no BIOS in P3).
 * Any other command (04-06, 08-1F, 20-7E) the game does not send: counted as ignored and logged once. Those of them
 * with a parameter (0A, 0E, 14, 18, 19: 01D4 takes the next byte of the ring as it, or dispatches it as a command
 * when it is 0) take the next byte with them, ignored too: it is not a command (18 n would play the ADPCM-A n of the
 * map 0x44E7, which P3 does not have; a P-ROM table could send 18: docs/P3_SONIDO.md 1). The reply the 68000 reads is
 * not P3's: src/audio/snd_proto.c gives (FE99) | 80 for every such byte, as 0094 does.
 * Each slot has its own mixer channel (0 ADPCM-B, 1-3 ADPCM-A, 4 the FM effect): a command in a slot cuts what that
 * slot was playing, as a key-on on the chip's channel does. */
#include "p3_sound.h"
#include <libdragon.h>
#include <samplebuffer.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define P3_FPS 59.185606   /* the arcade's VBlank: 24 MHz / 4 / 384 / 264 */
typedef struct __attribute__((packed)) { uint8_t kind, priority, flags, pad; uint32_t busy, samples; } p3_entry_t;
enum { KIND_NONE, KIND_A, KIND_B, KIND_FM };
enum { CH_B = 0, CH_A = 1, CH_FM = 4, CHANNELS = 5 };

p3_sound_stats_t p3_sound_stats;
static p3_entry_t ent[256];
/* one wav64_t per (command, channel) that may play it: a wav64_t has one file position, so the same recording on two
 * channels at once (an effect retriggered while its earlier copy still sounds in another slot) needs two */
static wav64_t wavb[64], wava[64][3], wavfm;
static bool have[256];
static uint32_t rate;
static bool ready;
static bool sfx_off = true;   /* FE31 after the driver's reset */
static uint32_t frame;
static struct { bool on; uint8_t cmd, priority; uint32_t frame; } slot[3];
static bool warned[256];
static bool param;   /* the next byte is a parameter (01D4) */

/* The loop of a VADPCM WAV64 that does not start at 0 (14 records: 80-87, 8A, 8C-8E, 91, FF). The installed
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
#ifdef P3_LOOPCHK
    /* (where this read's samples go: the buffer's index then, less what samplebuffer_append discards before it) */
    int idx0 = sbuf->widx, pos0 = sbuf->wpos;
#endif
    if (loop_len) w->wave.loop_len = w->wave.len;
    vadpcm_read(ctx, sbuf, wpos, wlen, seeking);
    w->wave.loop_len = loop_len;
#ifdef P3_LOOPCHK
    /* make P3_LOOPCHK=1 (tools/p3test.mk): the 8 samples decoded at the loop's start, in the first pass ("P3 LOOP1")
     * and at each read from there ("P3 LOOP", "P3 LOOP0" when the mixer did not seek): all must be tools/p3_loopchk.c's "P3 LOOPREF" */
    int ls = w->wave.len - w->wave.loop_len;
    if (loop_len && ls && (to_loop || (wpos <= ls && wpos + wlen >= ls + 8))) {
        rspq_wait();
        const int16_t *q = (const int16_t *)SAMPLES_PTR(sbuf) + (idx0 - (sbuf->wpos - pos0) + (to_loop ? 0 : ls - wpos)) * w->wave.channels;
        int cmd = w >= wavb && w < wavb + 64 ? 0x80 + (int)(w - wavb) : 0xC0 + (int)(w - &wava[0][0]) / 3;
        debugf("P3 LOOP%s %02x at %x:", to_loop ? (sought ? "" : "0") : "1", cmd, ls);
        for (int i = 0; i < 8; i++) debugf(" %d", q[i * w->wave.channels]);
        debugf("\n");
    }
#endif
}
static void loop_fix(wav64_t *w) {
    if (!w->wave.loop_len || w->wave.loop_len == w->wave.len || w->format != 1) return;   /* (1: VADPCM) */
    assertf((w->wave.len - w->wave.loop_len) % 32 == 0, "p3: %s: loop start %x not a multiple of 32 (tools/p3_rate.py)",
            w->wave.name, w->wave.len - w->wave.loop_len);
    assertf(!vadpcm_read || vadpcm_read == w->wave.read, "p3: another reader");
    vadpcm_read = w->wave.read; w->wave.read = p3_vadpcm_read;
}

bool p3_sound_init(void) {
    FILE *f = fopen("rom:/p3/index.bin", "rb");
    if (!f) { debugf("P3 SOUND no rom:/p3/index.bin: silent\n"); return false; }
    char magic[4]; uint32_t r;
    bool ok = fread(magic, 4, 1, f) == 1 && !memcmp(magic, "P3SN", 4) && fread(&r, 4, 1, f) == 1 &&
              fread(ent, sizeof ent, 1, f) == 1;
    /* then (tools/p3_rate.py) "FREQ" and each command's playback frequency: a looping file's own (its loop resampled
     * to whole 16-sample frames, played at 55556 x L' / L Hz); a WAV64 header's rate is an integer */
    static float freq[256];
    bool have_freq = ok && fread(magic, 4, 1, f) == 1 && !memcmp(magic, "FREQ", 4) && fread(freq, sizeof freq, 1, f) == 1;
    fclose(f);
    if (!ok) { debugf("P3 SOUND bad rom:/p3/index.bin: silent\n"); return false; }
    rate = r;   /* big-endian on both sides */
    audio_init(rate, 4);
    mixer_init(CHANNELS);
    for (int c = 0; c < 256; c++) {
        if (ent[c].kind == KIND_NONE) continue;
        char path[24]; snprintf(path, sizeof path, "rom:/p3/%02x.wav64", c);
        /* the loop (its start and length) is the file's own (tools/p3_pack.py, audioconv64 --wav-loop-offset):
         * wav64_set_loop would replace it with the whole file */
        if (ent[c].kind == KIND_B && c >= 0x80 && c < 0xC0) { wav64_open(&wavb[c - 0x80], path); loop_fix(&wavb[c - 0x80]); }
        else if (ent[c].kind == KIND_FM && c == 0x7F) wav64_open(&wavfm, path);
        else if (ent[c].kind == KIND_A && c >= 0xC0) for (int i = 0; i < 3; i++) { wav64_open(&wava[c - 0xC0][i], path); loop_fix(&wava[c - 0xC0][i]); }
        else continue;
        if (have_freq && freq[c] > 0) {
            if (ent[c].kind == KIND_FM) wavfm.wave.frequency = freq[c];
            else if (ent[c].kind == KIND_B) wavb[c - 0x80].wave.frequency = freq[c];
            else for (int i = 0; i < 3; i++) wava[c - 0xC0][i].wave.frequency = freq[c];
        }
        have[c] = true;
    }
    /* (a looping file plays at its own rate, a hair off the pack's: tools/p3_rate.py) */
    for (int ch = 0; ch < CHANNELS; ch++) mixer_ch_set_limits(ch, 16, rate + rate / 64, 0);
    ready = true;
    return true;
}

void p3_sound_frame(void) { frame++; }

/* 0376's "free": the driver has freed it (its sample's end seen) */
static bool slot_busy(int i) {
    if (!slot[i].on) return false;
    const p3_entry_t *e = &ent[slot[i].cmd];
    if (e->flags & 1) return true;   /* a looping record (FF): restarted at every end, never freed */
    return (double)(frame - slot[i].frame) * rate / P3_FPS < e->busy;
}

static void play(int ch, uint8_t cmd) {
    mixer_ch_stop(ch);
    wav64_play(ch == CH_FM ? &wavfm : ch == CH_B ? &wavb[cmd - 0x80] : &wava[cmd - 0xC0][ch - CH_A], ch);
    p3_sound_stats.played++;
}

#ifdef P3_PCMSTAT
static void pcm_line(uint8_t cmd);
#endif
static void do_cmd(uint8_t cmd) {
    if (!ready) return;
    /* 01D4: 0 is a command; 03 never reaches the ring (the NMI's 0072 resets the driver) */
    if (param && cmd != 0x03) { param = false; if (cmd) { p3_sound_stats.ignored++; return; } }
    param = false;
    if (cmd == 0x00) return;
#ifdef P3_PCMSTAT
    if (cmd == 0x03 || (cmd >= 0x80 && cmd < 0xC0)) pcm_line(cmd);
#endif
    if (cmd == 0x03) {   /* 0D1F */
        for (int ch = 0; ch < CHANNELS; ch++) mixer_ch_stop(ch);
        memset(slot, 0, sizeof slot);
        sfx_off = true;
        return;
    }
    if (cmd == 0x07) { sfx_off = false; return; }   /* 0DA3 */
    const p3_entry_t *e = &ent[cmd];
    if (cmd == 0x7F && have[cmd]) { play(CH_FM, cmd); return; }   /* 08AF: before the FE31 check */
    if (cmd < 0x80 || !have[cmd]) {
        p3_sound_stats.ignored++;
        param = cmd == 0x0A || cmd == 0x0E || cmd == 0x14 || cmd == 0x18 || cmd == 0x19;
        if (!warned[cmd]) { warned[cmd] = true; debugf("P3 SOUND command %02x not handled\n", cmd); }
        return;
    }
    if (sfx_off) { p3_sound_stats.ignored++; return; }   /* 04EA / 01F5: FE31 != 0 */
    if (e->kind == KIND_B) { play(CH_B, cmd); return; }   /* 04F6: priority 0 everywhere, so always taken */
    int pick = -1;
    for (int i = 0; i < 3 && pick < 0; i++) if (!slot_busy(i)) pick = i;   /* 0382: the first free slot */
    for (int i = 0; i < 3 && pick < 0; i++) if (slot[i].priority >= e->priority) pick = i;   /* 039A: not more important */
    if (pick < 0) { p3_sound_stats.dropped++; return; }   /* 03BB: carry, dropped */
    slot[pick].on = true; slot[pick].cmd = cmd; slot[pick].priority = e->priority; slot[pick].frame = frame;
    play(CH_A + pick, cmd);
}

/* The mixing spread over the steps, and without waiting for the RSP. libdragon's buffer (1/25 s) mixed whole at one
 * call cost a step some 6 ms and the next one nothing; and the mixer waited for the RSP at each mix, some 1 ms a step.
 * Each call ends the mix queued by the last one (long done), hands its buffer to the AI if it was filled, takes the
 * commands that came meanwhile, and mixes the time since the last call and an eighth more (so the queue fills again
 * after a wait) into the buffer being written, in pieces of 8 samples; under 256 it waits for the next call. The last piece is
 * left queued (tools/patch_mixer.py). The first call fills every buffer. */
extern bool kof_mixer_split; extern void kof_mixer_finish(void);
static short *wbuf; static int wpos; static uint32_t mix_last; static uint64_t mix_credit; static bool mix_on;
static void do_cmd(uint8_t cmd);
static struct { uint8_t cmd; uint32_t frame; } cq[64]; static int ncq;   /* the commands since the last mix */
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
static void queue_look(uint32_t t) {
    if (!p3_sound_stats.buffers) return;
    int32_t d = (int32_t)(play_end - t); if (d < 0) d = 0;
    if (!P3_AI_BUSY()) p3_sound_stats.ai_dry++;
    else if (d) {   /* the CPU's and the DAC's clocks drift apart (two crystals): what the AI has left of its buffer puts it right, whole
                     * buffers apart, to the nearest */
        int32_t b = (int32_t)buf_ticks, e = (int32_t)(buf_ticks * P3_AI_LEFT() / (4 * audio_get_buffer_length())) - d % b;
        if (e > b / 2) e -= b; else if (e < -b / 2) e += b;
        play_end += (uint32_t)e; d += e; if (d < 0) d = 0;
    }
    if ((uint32_t)d < p3_sound_stats.depth_min) p3_sound_stats.depth_min = (uint32_t)d;
    if ((uint32_t)d < pan_low) pan_low = (uint32_t)d;
}
#ifdef P3_PCMSTAT   /* make P3_PCMSTAT=1: the samples given to the AI since the last music command: their size, their steps, the zeros */
static uint64_t pcm_abs, pcm_step; static uint32_t pcm_zero, pcm_n; static int pcm_last;
static void pcm_stat(int len) {
    for (int i = 0; i < len; i++) { int v = wbuf[2 * i], d = v - pcm_last; pcm_last = v; pcm_abs += (uint32_t)(v < 0 ? -v : v); pcm_step += (uint32_t)(d < 0 ? -d : d); pcm_zero += !v; }
    pcm_n += (uint32_t)len;
}
static void pcm_line(uint8_t cmd) {
    debugf("P3 PCMSTAT before %02x at frame %lu: samples %lu zeros %lu abs %llu step %llu\n", cmd, (unsigned long)frame, (unsigned long)pcm_n, (unsigned long)pcm_zero, (unsigned long long)pcm_abs, (unsigned long long)pcm_step);
    pcm_abs = pcm_step = 0; pcm_zero = pcm_n = 0;
}
#endif
static void mix_end(void) {
    kof_mixer_finish();
    if (!wbuf || wpos < audio_get_buffer_length()) return;
#ifdef P3_PCMHASH
    { uint32_t h = 2166136261u; for (int i = 0; i < wpos; i++) h = (h ^ ((uint32_t *)wbuf)[i]) * 16777619u; debugf("P3 PCM %lu %08lx\n", (unsigned long)p3_sound_stats.buffers, (unsigned long)h); }
#endif
#ifdef P3_PCMSTAT
    pcm_stat(wpos);
#endif
    queue_put(wpos); audio_write_end(); wbuf = NULL; p3_sound_stats.buffers++;
}
void p3_sound_cmd(uint8_t cmd) {
    if (ncq == (int)(sizeof cq / sizeof cq[0])) { mix_end(); flush_cmds(); }
    cq[ncq].cmd = cmd; cq[ncq++].frame = frame;
}
uint32_t p3_sound_busy;   /* (ticks, since power-on: the updates that mixed) */
void p3_sound_update(void) {
    if (!ready) { ncq = 0; return; }
    uint32_t t = TICKS_READ();
    int len = audio_get_buffer_length(), todo;
    queue_look(t);
    if (!mix_on) { mix_on = true; todo = 1 << 20; }
    else {
        mix_credit += (uint64_t)(t - mix_last) * rate * 9 / 8;
        todo = (int)(mix_credit / TICKS_PER_SECOND) & ~7;
#ifndef P3_PCMHASH
        if (todo < 256) { mix_last = t; return; }
        mix_credit -= (uint64_t)todo * TICKS_PER_SECOND;
#endif
    }
    mix_last = t;
#ifdef P3_PCMHASH   /* make P3_PCMHASH=1|2 with P1_SND: a hash of each buffer, 544 samples a call whatever the time; 2 waits for the RSP at each mix, as libdragon */
    todo = todo < 1 << 19 ? 544 : 3 * len;
#endif
    mix_end(); flush_cmds();
    while (todo > 0) {
        mix_end();
        if (!wbuf) {
#ifdef P3_PCMHASH
            while (!audio_can_write()) {}
#endif
            if (!audio_can_write()) {
                if (P3_AI_FULL()) { mix_credit = 0; break; }   /* the queue is full */
                p3_sound_stats.resync++;   /* the AI has room but its interrupt did not say so (yet): audio_write_begin asks it itself */
            }
            wbuf = audio_write_begin(); wpos = 0;
        }
        int k = len - wpos < todo ? len - wpos : todo;
#if defined P3_PCMHASH && P3_PCMHASH == 2
        mixer_poll(wbuf + 2 * wpos, k);
#else
        kof_mixer_split = true; mixer_poll(wbuf + 2 * wpos, k); kof_mixer_split = false;
#endif
        wpos += k; todo -= k;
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
