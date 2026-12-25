#ifndef P3_SOUND_H
#define P3_SOUND_H
/* P3 (docs/P3_SONIDO.md): Pulstar's sound by commands. Every command the 68000 writes to the sound latch was recorded
 * in isolation in MAME 0.264 from the user's ROM (tools/p3_render.py, tools/p3_pack.py) and is played by libdragon's
 * mixer; the Z80 driver (089-m1) is not run: its rules for the commands the game sends (reset, start, the ADPCM-B
 * slot and the three ADPCM-A slots with their priorities) are src/audio/p3_sound.c's, read from the driver. */
#include <stdbool.h>
#include <stdint.h>

/* rom:/p3/index.bin and the WAV64s of rom:/p3/; audio_init at the files' rate (55 556 Hz) and the mixer's 4
 * channels. false (and silence from then on) without the files. */
bool p3_sound_init(void);
/* one byte written to the sound latch, as the 68000 does (its routine 0x1218's write of 0x320000) */
void p3_sound_cmd(uint8_t cmd);
/* once a step of the game's logic (one VBlank of the arcade, 59.1856 Hz): the clock of the driver's slot times */
void p3_sound_frame(void);
/* feeds the AI: as many mixer buffers as it takes (call it at least once a frame) */
void p3_sound_update(void);
extern uint32_t p3_sound_busy;

/* statistics for the test cartridge (src/p3test.c) */
/* since power-on: ai_dry, the updates that found the AI stopped (its BUSY bit) once the sound had started, each a gap;
 * dry_ticks, those gaps' length. Since the reader last set depth_min to ~0: the least sound left to play (ticks) when an
 * update began, from the AI's own rate. resync: the times
 * every buffer counted as given and the AI had room: its interrupt still to come, or lost (without this, silence for good) */
typedef struct { uint32_t played, dropped, ignored, buffers, ai_dry, dry_ticks, depth_min, resync; } p3_sound_stats_t;
#define P3_AI_BUSY() (*(volatile uint32_t *)0xA450000C & (1u << 30))
#define P3_AI_LEFT() (*(volatile uint32_t *)0xA4500004 & 0x3FFFF)   /* bytes left of the buffer it plays */
#define P3_AI_FULL() (*(volatile uint32_t *)0xA450000C & (1u << 31))
extern p3_sound_stats_t p3_sound_stats;
extern uint32_t kof_mixer_badpos;   /* (tools/patch_mixer.py) mixes that left a channel in another place than the one asked for */
void p3_sound_line(char *o, int n, bool from_zero);   /* the speed panel's line (src/kof_main.c pan_frame) */
#endif
