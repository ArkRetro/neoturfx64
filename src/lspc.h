#ifndef KOF_LSPC_H
#define KOF_LSPC_H
/* The LSPC's picture (sprites and fix layer) as textured rectangles for the
 * RDP (src/lspc.c, docs/VIDEO.md). The rules are MAME 0.264's
 * neosprite_base_device (src/mame/neogeo/neogeo_spr.cpp): the per-line
 * sprite list (parse_sprites, 381 sprites, 96 a line), draw_sprites
 * (chaining, the 000-lo vertical zoom, the horizontal zoom table, flips,
 * auto-animation, wrap-around) and draw_fixed_layer. Each line is worked out
 * as MAME does it; consecutive lines that sample consecutive rows of the same
 * tile with the same position, zoom and attributes become one rectangle, and
 * each horizontal run of drawn pixels one rectangle. Drawn in the list's
 * order (sprite number, then the trailing sprite 0 MAME draws after the
 * list), they cover each line exactly as MAME's line buffer does. */
#include <stdint.h>
#include <stdbool.h>
#define LSPC_SCREEN_W 320
#define LSPC_SCREEN_H 224
#define LSPC_FIRST_LINE 16          /* MAME NEOGEO_VBEND: the first visible scanline */
/* N64: the functions that run for every rectangle (here, the sink, the RDP commands, the sprite cache's hits) go
 * side by side into .text.0hot, which the link puts first (--sort-section=name): the instruction cache (16 KB,
 * direct-mapped) then holds them all at once. Placed apart, the sink and the RDP command writer took the same
 * cache lines and missed on every rectangle (ares: 48 count ticks a line). */
#ifdef N64
#define LSPC_HOT __attribute__((section(".text.0hot")))
#else
#define LSPC_HOT
#endif
/* N64: the small data the rectangles' code reads for every rectangle (main.c, rdp_lspc.c, spr_cache.c), next to
 * lspc.c's (src/lspc.c: LSPC_DATA_AT), at fixed places in the data cache */
#ifdef N64
#define LSPC_HOT_DATA(n) __attribute__((section(".bss.0lspc05" #n)))
#else
#define LSPC_HOT_DATA(n)
#endif
typedef struct {
    uint16_t *vram;                 /* 0x8800 words; the frame's writes are applied to it */
    uint8_t aa_counter, aa_disabled, fix_source;
    /* 1: this VRAM is the previous lspc_build_path's with all of that frame's writes applied (the next frame
     * after the one built last); 0: not known (the fix layer cache then compares each row) */
    uint8_t follows;
    /* fix_known 1: fix_dirty has bit k set for fix map rows 2k and 2k+1 (0x7000-0x74ff, row = address & 31) if a
     * write may have changed them since the previous lspc_build_path, which then drew rows equal to the map (nhw.c
     * nhw_frame_state); its fix layer cache takes the other rows without comparing them. On return, fix_dirty is
     * the rows to give the next build (written during this picture, or all it was given when the cache was not
     * brought up to date) */
    uint16_t fix_dirty;
    uint8_t fix_known;
    /* wcount_ok 1: the counts of the writes from the first visible line on (lspc_build_path's sprite path counts
     * them otherwise): SCB2/SCB4, fix map, SCB1, the others (SCB3 among them), and wcount_stop bit 0 a mode write,
     * bit 1 an SCB3 write among them (nhw.c nhw_frame_state works them out on its pass over the log) */
    uint8_t wcount_ok, wcount_stop;
    uint16_t wcount[4];
    /* wsplit 1 (with wcount_ok): the same pass also left those writes in lspc_wpool, each list in log order: SCB2/SCB4
     * at [0, wcount[0]), the fix map's ending at LSPC_WPOOL/2, the others from LSPC_WPOOL/2, SCB1's ending at
     * LSPC_WPOOL. lspc only reads them, so a second build of the same picture takes them again */
    uint8_t wsplit;
} lspc_state_t;
typedef struct {int16_t line;uint16_t addr,data;} lspc_vw_t;
#define LSPC_WPOOL 8192
extern lspc_vw_t lspc_wpool[LSPC_WPOOL];
/* A video write during the frame (tools/mame/capture_video.lua): MAME parses
 * line L's sprite list at the start of L and draws L at the start of L+1, so
 * a write made during line L is seen by the draw of L and the parse of L+1. */
enum { LSPC_W_VRAM=1, LSPC_W_PALETTE=2, LSPC_W_MODE=3, LSPC_W_LATCH=4 };
typedef struct {
    int16_t line;                   /* scanline (240..263 as -24..-1) */
    uint8_t kind;
    uint16_t addr,data;
    uint16_t old;                   /* LSPC_W_VRAM: the word at addr just before this write (undoing the log
                                     * backwards gives the frame-start VRAM; kof_main.c's retry), else 0 */
} lspc_write_t;
typedef struct {
    int16_t x0,y0,x1,y1;            /* screen, exclusive x1/y1 */
    int8_t s0,t0,dsdx,dtdy;         /* texel of (x0,y0) and step per pixel / line */
    uint8_t pal;                    /* palette 0..255 */
    uint8_t fix;                    /* 1: fix tile (8x8), 0: sprite tile (16x16) */
    uint32_t code;                  /* tile number (sprite: masked to the C-ROM) */
} lspc_rect_t;
/* Works out tables from 000-lo (zoomy) once, so that lspc_build does not
 * have to the first time a zoom is used. */
void lspc_init(const uint8_t *zoomy);
/* Fills out[] (up to max) with the frame's rectangles in drawing order;
 * returns their count, or -1 if max was too small. code_mask: sprite tiles - 1. */
int lspc_build(lspc_state_t *st,const lspc_write_t *w,int nw,const uint8_t *zoomy,uint32_t code_mask,const uint8_t *fix_blank,lspc_rect_t *out,int max);
/* A run: lines line0..line1 (scanlines, inclusive) of one tile drawn at x (0..0x1ff, wrapping at 0x200) with the
 * horizontal zoom zx (draw_sprites' zoom_x_tables[zx], whose zx+1 set bits are the drawn columns) and flip, the tile
 * row r0 at line0 moving by step a line. A fix run (fix 1) is one 8x8 fix tile cell at x, its row r0 at line0, step
 * 1. The layout is fixed (src/rsp_rects.S reads it as the CPU leaves it, src/rdp_lspc.c). */
typedef struct {
    uint32_t code;                  /* tile number (sprite: masked to the C-ROM) */
    int16_t line0,line1;
    int16_t x;
    uint16_t slot;                  /* lspc.c's: the list entry that drew it */
    int8_t r0,step;
    uint8_t zx,pal,flip,fix;
} lspc_run_t;
/* A run's horizontal pieces (draw_sprites' zoom table, flip and wrap-around): piece i covers screen x dx..dx+len-1
 * from texel column s0 (moving by -1 a pixel when flipped). A run on the screen has at least one. */
typedef struct {int16_t dx;int8_t s0;uint8_t len;} lspc_piece_t;
#define LSPC_MAX_PIECES 8           /* zoom_x_tables[7] = 0xaaaa: 8 single columns */
int lspc_run_pieces(const lspc_run_t *u,lspc_piece_t p[LSPC_MAX_PIECES]);
/* lspc_run_pieces(u) > 0: a fix cell is always on the screen; a sprite run starting at x < 320 draws its first
 * column there, one at 320..0x1ff only its columns past 0x200 (x + its zx + 1 columns; tools/test_lspc.c checks
 * this against lspc_run_pieces for every x, zx and flip) */
static inline bool lspc_run_visible(const lspc_run_t *u) {
    return u->fix || u->x<LSPC_SCREEN_W || u->x+u->zx+1>0x200;
}
static inline lspc_rect_t lspc_piece_rect(const lspc_run_t *u,const lspc_piece_t *p) {
    lspc_rect_t q={p->dx,(int16_t)(u->line0-LSPC_FIRST_LINE),(int16_t)(p->dx+p->len),(int16_t)(u->line1-LSPC_FIRST_LINE+1),
                   p->s0,u->r0,(int8_t)(u->flip?-1:1),u->step,u->pal,u->fix,u->code};
    return q;
}
/* The pieces of the table lspc_run_pieces works from (zx 0..15, flip 0..1: dx from x, s0 and len, before the
 * wrap-around and the clip at the right edge), for the RSP's copy (src/rdp_lspc.c) */
int lspc_zx_pieces(int zx,int flip,lspc_piece_t p[LSPC_MAX_PIECES]);
typedef bool (*lspc_sink_t)(void *ctx,const lspc_run_t *u,int n);   /* false: stop (lspc_build_path returns -1) */
/* A sprite's lines s0..s1-1 (one stretch of one of its items, src/lspc.c: position, zooms and SCB1 words fixed), for
 * the RSP to work out into runs (src/rsp_rects.S; lspc_jobs_run is the same in C): the tiles those lines draw, in
 * the order the lines first draw them, as SCB1 gives them (tile_code: auto-animation and C-ROM mask applied). A job
 * whose runs are off the screen (visible 0) has no tiles: its runs would only end the sprite's open run. Only sprites
 * other than 0, with fewer than 0x21 rows (no zoom_line modulo); the others go out as runs. */
/* bw: the RSP record's word B less the palette (flip << 31 | vflip << 30 | code, code below 1 << 20); vflip: 0 or 0x0f */
typedef struct {uint32_t bw;uint8_t tile,pal,flip,vflip;} lspc_tile_t;
static inline uint32_t lspc_tile_code(const lspc_tile_t *e) {return e->bw&0xfffffu;}
typedef struct {
    uint16_t n;
    bool visible;
    int16_t x,y,s0,s1;
    uint8_t zx,zoom_y,rows;
    int ntiles;
    lspc_tile_t tile[32];
} lspc_job_t;
/* gets the jobs in drawing order among the runs; NULL: the sprites are done */
typedef bool (*lspc_job_sink_t)(void *ctx,const lspc_job_t *j);
/* the zrun table's row for zoom_y (both directions, 2 x 256 bytes; src/lspc.c): what the RSP reads */
const uint8_t *lspc_zrun_row(int zoom_y);
/* The jobs worked out into runs, as the RSP does it: item_lines (src/lspc.c) with the jobs' tiles. A sprite's open
 * run goes to sink when the sprite's next run starts, when a job of another sprite or one off the screen comes,
 * before runs that come in between (lspc_jobs_runs) and at the end (j NULL). */
typedef struct {
    lspc_sink_t sink;void *ctx;const uint8_t *zoomy;
    bool on;int sprite,last;lspc_run_t o;
    lspc_tile_t table[32];
} lspc_jobs_t;
void lspc_jobs_begin(lspc_jobs_t *m,lspc_sink_t sink,void *ctx,const uint8_t *zoomy);
bool lspc_jobs_run(lspc_jobs_t *m,const lspc_job_t *j);
bool lspc_jobs_runs(lspc_jobs_t *m,const lspc_run_t *u,int n);   /* runs among the jobs (the open run first) */
/* The same as lspc_build, each run given to sink in drawing order as it is worked out (n runs side by side; a run
 * with no piece on the screen, !lspc_run_visible, draws nothing and the sink skips it), with the way of working it
 * out forced: 0 line by line (MAME's order), 1 a span of lines at a time (only valid when neither SCB3 nor the
 * auto-animation mode is written during the picture), -1 chosen as lspc_build does. Both give the same rectangles
 * (tools/test_lspc.c). With job (not NULL), the span path gives the sprites it can as jobs (lspc_job_t) in their
 * place. Returns the number of runs given, or -1 when a sink returned false. */
/* lines [lspc_win[0], lspc_win[1]) (from LSPC_FIRST_LINE's numbering): the sprite path makes runs and jobs only for
 * them (kof_main.c band_build: a band's window, its other rows outside the RDP's scissor); all lines by default */
extern int lspc_win[2];
/* the frame's first build next (kof_main.c, nat_pics.c): lspc.c keeps SCB3's parse and the sprite counts from one
 * build to the next of the same frame only */
void lspc_pre_reset(void);
int lspc_build_path(lspc_state_t *st,const lspc_write_t *w,int nw,const uint8_t *zoomy,uint32_t code_mask,const uint8_t *fix_blank,lspc_sink_t sink,lspc_job_sink_t job,void *ctx,int path);
#endif
