/* kof98 sound commands on the N64 (docs/AUDIO.md).
 *
 * The 68000 code of the port writes the bytes it would write to the Neo Geo
 * sound latch 0x320000 with kof_audio_latch(), one byte per call, as the
 * original writes them. The bytes are split into driver commands exactly as
 * the Z80 driver of 242-m1 does (parameter counts of its handlers) and each
 * command is played from its MAME 0.264 render (rom:/audio/<label>.wav64,
 * tools/render_sound_commands.py + tools/pack_audio.py) with the driver's
 * channel rules:
 *   - music: one stereo stream, a new song replaces the current one;
 *   - FM/SSG effect (0x65, 0x70..0x7F): one slot, a new one plays when the
 *     slot is free or its priority value <= the current one (0AF9);
 *   - ADPCM-A effects: decoded from the original data (adpcma.c, bit-exact
 *     with MAME 0.264's ymfm) except the set-7 repeats (renders); three
 *     slots (YM2610 ADPCM-A channels 3..5); first free
 *     slot of the code's group, else the busy slot with the largest priority
 *     value >= the new one (ties: the later slot), else dropped (0463);
 *   - 03 reset: everything stops and both music and effects stay disabled
 *     until 07 (or 08 / 09); 04, 05, 06 stop and disable; 0F stops the FM
 *     effect; 14 p n stops the ADPCM-A effect (set of p, index n).
 * Music: intro + one sequencer period, looped (tools/pack_music.py), or
 * once when the song ends. Not covered (docs/AUDIO.md, pending): endless
 * loops of set 7, 01, 02, 0A, 0D, 0E, 11. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define KOF_AUDIO_MIXER_CHANNELS 10   /* music 0-1, FM 2-3, ADPCM-A 4-5, 6-7, 8-9 */

/* the mixer's output rate: that of the music (Opus at 24 kHz, docs/AUDIO.md 9.2) and of the FM and set-7 renders,
 * which then play without resampling; only the ADPCM-A voices (18 518 Hz) are resampled (32 kHz before: the
 * mixer's RSP work is per output sample, docs/AUDIO.md 9.5) */
#define KOF_AUDIO_RATE 24000

/* Loads rom:/audio/index.bin (false: none, the game runs silent).
 * audio_init(KOF_AUDIO_RATE, 4) and mixer_init(KOF_AUDIO_MIXER_CHANNELS) first. */
bool kof_audio_init(void);
/* One latch byte, as written by the 68000 to 0x320000. */
void kof_audio_latch(uint8_t byte);
/* Once per frame: frees the slots whose sound ended (kof_audio_update) and
 * mixes every free AI buffer (mixer_poll). */
void kof_audio_frame(void);
/* Frees the slots whose sound ended (the driver's end-of-sample IRQ, 0306). */
void kof_audio_update(void);
/* Statistics since the last call: CPU ticks in kof_audio_frame, samples
 * mixed, the ticks spent waiting for the RSP, the peak of the output, and the
 * music's decode: CPU ticks queueing frames, ticks finishing them (the wait
 * for the RSP and the de-emphasis), the frames the mixer had to wait for, and
 * the songs started (their first frame, decoded at the first read: no gap); music_start_waits, the frames the
 * mixer waited for before the ring first caught up with a new song (not counted in music_underruns); ai_dry,
 * the feeds that found the AI idle (a gap in the sound). */
typedef struct { uint32_t ticks, samples, rsp_ticks; int peak; uint32_t music_decode_ticks, music_finish_ticks, music_underruns, music_starts,
                 music_start_waits, ai_dry; } kof_audio_stats_t;
kof_audio_stats_t kof_audio_stats(void);
/* Test hook: play every stream at the mixer's output rate (no resampling). */
void kof_audio_test_native_rate(bool on);
/* Test hook: kof_audio_frame's mixing of one buffer with the music's decode ahead (ring_complete, mixer_poll with
 * the decode inside its RSP wait, ring_issue), for a test that mixes into its own buffer. */
void kof_audio_test_music_mix(int16_t *b, int n);

bool kof_audio_test_play_native(int ch, uint16_t key, bool native_rate_now);
bool kof_audio_test_entry(uint16_t key, uint16_t *start, uint16_t *end, uint8_t *level_pan, uint32_t *pi);
extern uint32_t kof_audio_decode_ticks;

typedef struct { uint16_t key; int8_t slot; bool played; } kof_audio_last_t;
kof_audio_last_t kof_audio_last(void);
