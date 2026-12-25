#ifndef KOF_RDP_LSPC_H
#define KOF_RDP_LSPC_H
/* The rectangles of src/lspc.c on the RDP (docs/VIDEO.md). The RDP writes
 * pen numbers, not colours: a 16-bit RGBA surface whose texels come from a
 * TLUT holding (pen << 1) | opaque, colour 0 of each palette with alpha 0
 * (alpha compare drops it, like MAME's "if (gfx)"). 1-cycle mode, point
 * sampling, no dither, no blending: the TLUT word reaches the surface bit for
 * bit in bits 15..1. The pens become MAME's colours afterwards, line by line
 * (main.c), because the palette can change between lines. */
#include <libdragon.h>
#include "lspc.h"
/* zoomy: 000-lo, after lspc_init (the RSP reads its rows and lspc.c's zrun rows) */
void rdp_lspc_init(const uint8_t *zoomy);
/* A frame: fix, the 4096 CI4 8x8 tiles of the active fix ROM; tlut, 16 words
 * for each palette number of the rectangles, the word the RDP writes for each
 * colour (src/colour.h), 0 for colour 0. tlut is only read by the RDP, so it
 * can be filled (and written back) after the rectangles, before the draw. */
void rdp_lspc_begin(const uint8_t *fix,const uint16_t *tlut,int16_t *remap,uint8_t *used_pal,int *k);
/* Runs in drawing order (lspc_build_path's sink; the ones not on the screen, !lspc_run_visible, skipped): renumbers
 * the palette as it first appears (remap[pal] = k, used_pal[k] = pal, k++; the caller starts remap at -1: a port
 * choice of numbering, so that the colour pass's tables only hold the frame's palettes), pins the sprite tile's
 * block in the cache and leaves the run for the RSP (src/rsp_rects.S: TMEM, the tile, then one TEXTURE_RECTANGLE a
 * piece, lspc_run_pieces). false: the cache or the record buffer is full. */
bool rdp_lspc_run(void *ctx,const lspc_run_t *u,int n);
/* lspc_build_path's job sink: the sprites it gives as jobs (lspc_job_t) are worked out into runs on the RSP
 * (rsp_rects.S, as lspc_jobs_run does it), their tiles renumbered and pinned here; NULL when the commands are
 * written on the CPU (KOF_RECTS_RSP 0) */
extern const lspc_job_sink_t rdp_lspc_jobs;
int rdp_lspc_words(void);
/* Fills the surface with the word bg and runs the frame's commands. */
void rdp_lspc_draw(surface_t *pens,uint16_t bg);
void rdp_lspc_draw_rows(surface_t *pens,uint16_t bg,int y0,int y1);
/* microseconds rdp_lspc_begin waited for the RSP to read the previous frame's records, since the last call */
uint32_t rdp_lspc_rects_wait_us(void);
#endif
