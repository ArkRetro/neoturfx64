#ifndef KOF_COLOUR_H
#define KOF_COLOUR_H
/* The colour pass (docs/VIDEO.md): the RDP draws pen ids, and the ids become
 * MAME's 32-bit colours. On the RSP (src/rsp_colour.S) when the frame's
 * colours fit in its table: each id is one colour of the palettes the frame
 * draws with, the entries with the same palette word sharing an id (the same
 * colour all frame), and each entry the frame writes while the picture is
 * drawn having its own; those writes split the picture into bands with their
 * own tables. Otherwise main.c does it on the CPU with one pen a palette
 * entry. */
#include <stdint.h>
#include <stdbool.h>
#include "lspc.h"
#define COLOUR_TABLE_BYTES 2560        /* rsp_colour.S: the table in DMEM (a band's in RDRAM, 8-aligned) */
#define COLOUR_MAX_IDS   853            /* COLOUR_TABLE_BYTES / 3: red, green and blue an id */
#ifndef COLOUR_PASS_IDS          /* ids a pass of colour_rows (checks: make KOF_COLOUR_PASS_IDS=n, more passes) */
#define COLOUR_PASS_IDS  COLOUR_MAX_IDS
#endif
#define COLOUR_MAX_BANDS 8
extern int colour_table_sets;   /* colour.c: set before colour_init */
#ifdef KOF_COLOUR_STAT
/* make KOF_COLOUR_STAT=1: the pictures colour_prepare sent to the CPU pass (fails), how many by each limit, the last
 * one's bands (cuts + 1), ids it would need, palettes and writes during the picture, and the most of each */
typedef struct { uint32_t fails, by_bands, by_ids; int bands, ids, palettes, writes, bands_max, ids_max; } colour_stat_t;
extern colour_stat_t colour_stat;
#endif
void colour_init(const uint8_t lut[4][32]);
uint32_t colour_rgba(uint16_t word,int shadow);
/* palram: the frame's palette RAM before its writes; remap/used_pal/k: the palettes drawn (main.c). Fills
 * tlut[0..k*16) with the TLUT words for the RDP and *bg with the background's; true: the RSP path is set up,
 * false: tlut holds one pen a palette entry (pen = palette*16+colour) for the CPU path. */
bool colour_prepare(const uint16_t *palram,const int16_t *remap,const uint8_t *used_pal,int k,int shadow,
                    const lspc_write_t *w,int nw,uint16_t *tlut,uint16_t *bg);
/* After colour_prepare returned true and the RDP is done (rdpq_fence): queues the RSP work. pens: the RDP's
 * 320x224 surface, out: where line 0 of the 320-pixel-wide 32-bit picture goes. */
void colour_submit(const void *pens,void *out);
/* a banded picture's rows on the RSP: pen p << 2 | 1 is colour pens[p] (n of them) */
void colour_rows_fence(void);
void colour_rows(const uint32_t *pens,int n,const void *pensurf,void *out,int y0,int y1);
/* colour_rows for a picture without a display buffer yet (kof_main.c: a banded picture's rows while both buffers
 * are taken): its pens kept, sent by colour_rows_flush once there is one, in the same order; false: no room */
bool colour_rows_defer(const uint32_t *pens,int n,const void *pensurf,int y0,int y1);
void colour_rows_flush(void *out);
int colour_rows_pending(void);
#endif
