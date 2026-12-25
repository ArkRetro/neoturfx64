/* turfmast's cartridge before its sound phase (docs/TURFMAST_NATIVO.md): p3_sound.h's calls without a sound. Each command
 * the 68000 writes to the latch is a debug line with the VBlank it came in ("KOF SNDCMD vblank cmd"); nothing goes to
 * the AI. The replies the 68000 reads are src/audio/snd_proto.c's */
#include <libdragon.h>
#include "p3_sound.h"
#ifndef TF_SOUND   /* (the playable cartridge's sound is src/audio/turf_sound.c: Makefile TF_SOUND) */
static uint32_t vblank;
uint32_t p3_sound_busy, kof_mixer_badpos; p3_sound_stats_t p3_sound_stats;
bool p3_sound_init(void) { return true; }
void p3_sound_cmd(uint8_t cmd) { p3_sound_stats.ignored++; debugf("KOF SNDCMD %lu %02x\n", (unsigned long)vblank, cmd); }
void p3_sound_frame(void) { vblank++; }
void p3_sound_update(void) {}
void p3_sound_line(char *o, int n, bool from_zero) { (void)from_zero; if (o) snprintf(o, (size_t)n, "SONIDO: MUDO"); }
#endif
#include "kof_audio.h"
/* src/kof_main.c's other sound side, which the P1 cartridge does not call */
uint32_t kof_audio_decode_ticks;
void kof_audio_latch(uint8_t byte) { (void)byte; }
void kof_audio_frame(void) {}
kof_audio_stats_t kof_audio_stats(void) { return (kof_audio_stats_t){0}; }
bool kof_audio_init(void) { return true; }
