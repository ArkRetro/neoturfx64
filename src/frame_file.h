#ifndef KOF_FRAME_FILE_H
#define KOF_FRAME_FILE_H
/* rom:/frames/<name>.kfr (tools/build_romfs.py, docs/VIDEO.md): one frame
 * captured in MAME 0.264: the video state at the end of the previous picture
 * and every video write until the end of this one. Big-endian.
 *   'KFRM', u32 frame number
 *   u16 vram[0x8800]     LSPC video RAM (SCB1 0000-6FFF, fix 7000-74FF,
 *                        SCB2 8000, SCB3 8200, SCB4 8400, lists 8600/8680)
 *   u16 palette[0x1000]  palette RAM of the bank MAME drew with
 *   u8 fix_source (0 BIOS sfix, else cartridge s1), u8 auto-animation
 *   counter, u8 auto-animation disabled, u8 screen shadow
 *   u32 CRC-32 of MAME's 320x224 picture as RGB888 rows */
#include <stdint.h>
#define KOF_FRAME_VRAM_WORDS 0x8800u
#define KOF_FRAME_PAL_WORDS  0x1000u
#define KOF_FRAME_HEAD_BYTES (8u+2u*KOF_FRAME_VRAM_WORDS+2u*KOF_FRAME_PAL_WORDS+4u+4u+4u)
#endif
