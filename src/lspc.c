/* src/lspc.h. MAME 0.264 src/mame/neogeo/neogeo_spr.cpp: parse_sprites (the
 * list a line), draw_sprites (what each list entry draws on that line) and
 * draw_fixed_layer, gathered into rectangles. */
#include "lspc.h"
#include <string.h>
#include <stdlib.h>
#if defined LSPC_CHECK_FOLLOWS || defined LSPC_PRE_CHECK || defined LSPC_DROP_CHECK || defined LSPC_DROP_STAT
#include <stdio.h>
#endif
/* N64: the build's data in sections of its own (.bss.0lspcNN, placed in NN order by --sort-section=name): with
 * -fdata-sections the statics of every file are otherwise interleaved by name, and a change anywhere (statics
 * added or removed in colour.c) moved these arrays by multiples of 4 KB against each other in the direct-mapped
 * 8 KB data cache (0.4 to 3 ms a frame of difference in the sprite stage in ares). The big arrays are multiples
 * of 8 KB, so the pads fix where the used start of each falls in the cache: runs 0x000 (then zrun, 128 KB), items
 * 0x400, item_order 0xa00 (then item_job's job), then the small ones (scalars, the line list, zxp, open_run, last_item, item_count, whead) from 0xc00. */
#ifdef N64
#define LSPC_DATA_AT(n) __attribute__((section(".bss.0lspc" #n)))
#else
#define LSPC_DATA_AT(n)
#endif
#define LSPC_DATA LSPC_DATA_AT(99)
/* table use of the last build (docs/MEMORY.md): the sprite path's item bounds, the runs, 1 when the line path ran */
uint32_t lspc_stat[4];
int lspc_win[2]={-0x8000,0x7fff};   /* the lines the sprite path makes runs for (lspc.h) */
#ifdef KOF_LIVE_STAT
/* runs of simple sprites (every item zoom_y 0xff, zx 15, 1..0x20 rows, no SCB1 write mark), of the others; their
 * sprites (docs/RENDER_PULSTAR.md step 1) */
uint32_t lspc_simple[4];
#endif
uint32_t lspc_fix_stat[3];
bool lspc_check_wsplit;uint32_t lspc_wsplit_checked;   /* kof_main.c's check build: build_sprites checks lspc_state_t.wsplit's lists */   /* fix layer: pictures without effective map writes, pictures with them, rows from the cache */
#include "native/feed_poll.h"   /* (p1_feed_poll: nothing on the host) */
#ifdef N64
#include <libdragon.h>
uint32_t lspc_prof[8];
static LSPC_DATA_AT(05) uint32_t _pt;
#define PT(i) do{uint32_t _t=TICKS_READ();lspc_prof[i]+=_t-_pt;_pt=_t;}while(0)
/* memset of a table the build fills again each picture: its whole 16-byte lines are made valid and dirty in the
 * data cache first (VR4300 CACHE Create Dirty Exclusive, D: op 0x0d; a dirty line of another address there is
 * written back), so the stores do not read lines from RAM they then overwrite (about 23 000 line fills a second
 * of combat in ares: docs/PERFORMANCE.md, "MAX_SKIP=1"); the lines at the ends that the table only shares are
 * written by memset alone */
static inline void tclear(void *p,int c,size_t n) {
    uintptr_t a=((uintptr_t)p+15)&~(uintptr_t)15,e=((uintptr_t)p+n)&~(uintptr_t)15;
    for (;a<e;a+=16) __asm__ volatile("cache 0x0d,0(%0)"::"r"(a):"memory");
    memset(p,c,n);
}
#else
#define PT(i)
#define tclear memset
#endif

#define MAX_SPRITES_PER_SCREEN 381
#define MAX_SPRITES_PER_LINE   96
#define EXTRA_SLOT             MAX_SPRITES_PER_SCREEN   /* list entries past the parsed ones (MAME's "+1") */
#define NSLOTS                 (MAX_SPRITES_PER_SCREEN+1)
#define MAX_RUNS               16384
#define END_LINE               (LSPC_FIRST_LINE+LSPC_SCREEN_H)

/* horizontal zoom table - verified on real hardware (MAME's zoom_x_tables) */
static const uint16_t zoom_x_tables[16] = {
    0x0080,0x0880,0x0888,0x2888,0x288a,0x2a8a,0x2aaa,0xaaaa,0xaaea,0xbaea,0xbaeb,0xbbeb,0xbbef,0xfbef,0xfbff,0xffff };

typedef lspc_run_t run_t;
static LSPC_DATA_AT(00) run_t runs[MAX_RUNS] __attribute__((aligned(8192)));
#ifdef N64
/* sprite_items' lines with more than 96 sprites (keep_a, drop0, drop1) in pad01: the others' places unchanged */
static LSPC_DATA_AT(01) union {struct {int16_t keep_a[END_LINE];int drop0,drop1;} d;uint8_t pad[0x400];} pad01 __attribute__((used));
#define keep_a pad01.d.keep_a
#define drop0 pad01.d.drop0
#define drop1 pad01.d.drop1
static LSPC_DATA_AT(03) uint8_t pad03[0x600] __attribute__((used));
/* item_job's job (0xa00, in the pad before the small ones): out of zrun[0xff]'s lines (0x1e00), which it took
 * when it was next to zrun (zrun[0xff] is zrun's last 0x200 bytes, the lines just before zrun's start) */
static LSPC_DATA_AT(045) union {lspc_job_t j;uint8_t pad[0x200];} pad045 __attribute__((used));
#define job pad045.j
#else
static int16_t keep_a[END_LINE];static int drop0,drop1;
static lspc_job_t job;
#endif
static LSPC_DATA_AT(05) int nruns;
static LSPC_DATA_AT(07) int open_run[NSLOTS];
static LSPC_DATA uint16_t slot_count[NSLOTS+1];
static LSPC_DATA uint16_t order[MAX_RUNS];

static inline bool sprite_on_scanline(int scanline,int y,int rows) {
    return (rows==0) || (rows>=0x20) || ((scanline-y)&0x1ff)<(rows*0x10);
}

typedef struct {uint32_t code;int16_t line0,line1;uint8_t pal,col;} fixrun_t;
static LSPC_DATA fixrun_t fixruns[40*LSPC_SCREEN_H];
static LSPC_DATA int fix_open[40],nfix;
#define MAX_SPAN_WRITES 8192
/* The sprite path's VRAM writes during the picture, sorted out once (side by side, for the data cache): SCB2 and
 * SCB4 (pw), the fix map (fw), SCB1 (sw), the rest (ow, read by neither path during the picture) */
typedef lspc_vw_t vw_t;
/* one pool of MAX_SPAN_WRITES, cut into the four lists by a count first (they never hold more than the picture's
 * writes together; docs/MEMORY.md), or as nhw's pass left them (lspc_state_t.wsplit, lspc.h) */
_Static_assert(LSPC_WPOOL==MAX_SPAN_WRITES,"lspc_wpool is the sprite path's pool");
LSPC_DATA vw_t lspc_wpool[MAX_SPAN_WRITES];
#define vw_pool lspc_wpool
static LSPC_DATA vw_t *pw,*fw,*sw,*ow;
static LSPC_DATA_AT(05) int npw,nfw,nsw,now_,pwi;

/* The sprite path's fix layer, drawn after the sprites a row of 8 lines at a time: the row's words as fix_line
 * sees them at its first line and at each line a fix map write reaches (snapshots); the fix map writes are applied
 * to VRAM as their lines come (neither the sprites nor anything else reads the map before) */
#define FIX_ROWS (LSPC_SCREEN_H/8)
static LSPC_DATA_AT(05) bool fix_snapped;
static bool fix_emit_rows(uint16_t *v,const uint8_t *fix_blank,unsigned changed_rows,unsigned *carry);

/* SCB2..4 of each sprite side by side, and the last SCB1 tile each sprite read (forgotten when its SCB1 is
 * written): the same words as v[], kept close for the data cache */
static LSPC_DATA struct {uint16_t zc,yc,xc;int8_t tile;uint16_t attr;uint32_t code;} sp[512];
/* parse_sprites' view of SCB3: the sprites with rows, their (chained) y and rows */
static LSPC_DATA uint16_t act_n[MAX_SPRITES_PER_SCREEN];static LSPC_DATA int16_t act_y[MAX_SPRITES_PER_SCREEN];static LSPC_DATA uint8_t act_rows[MAX_SPRITES_PER_SCREEN];
static LSPC_DATA_AT(05) int nact;
/* lines (mod 0x200) where a sprite starts or stops being on the line: the list only changes there */
static LSPC_DATA_AT(05) uint8_t edge[0x200/8];
static LSPC_DATA_AT(05) uint16_t list[MAX_SPRITES_PER_LINE+1];
static LSPC_DATA_AT(05) int count;

/* build_sprites' parse of SCB3 and sprite_items' counts from it (ondiff, drop0/drop1, keep_a, xr0/xr1, the extra
 * pieces) kept from one build to the next (a band's pieces and builds, the next frame): they read only the act list,
 * which only SCB3 makes. pre_scb3 is SCB3 as that parse found it; pre_ok while nothing parsed SCB3 again since (the
 * line path and the stop path parse it at other lines: parse_scb3 clears it), pre_items bit 0 when the counts are its,
 * bit 1 when act_pos is (lane B 18: it only reads the act list) */
static uint16_t pre_scb3[0x200] __attribute__((aligned(8)));
static bool pre_ok;static uint8_t pre_items;static int pre_extra,pre_nx;
#ifdef LSPC_PRE_CHECK
uint32_t lspc_pre_hits,lspc_pre_checked,lspc_actpos_checked;
#endif
/* (lspc.h) a frame's first build: nothing kept compared, the parse kept for its later builds */
#if defined LSPC_DROP_CHECK && !defined N64
extern uint64_t lspc_drop_checked,lspc_drop_n[2];
void lspc_pre_reset(void) {pre_ok=false;static unsigned fr;if (!(++fr%100)) fprintf(stderr,"LSPC DROPF %u %llu %llu %llu\n",fr,(unsigned long long)lspc_drop_checked,(unsigned long long)lspc_drop_n[0],(unsigned long long)lspc_drop_n[1]);}
#else
void lspc_pre_reset(void) {pre_ok=false;}
#endif
/* the rows a sprite is drawn with (both ways but the line by line one): past 0x20 its shrunk strip repeats every 2 * (zoom_y
 * + 1) lines; at full size that is the 0x200 lines there are, the same lines as with 0x20 rows (a job for the RSP) */
static inline int draw_rows(unsigned yc,int zoom_y) {const int r=yc&0x3f;return r>0x20 && zoom_y==0xff?0x20:r;}
LSPC_HOT static void parse_scb3(const uint16_t *v) {
    pre_ok=false;
    int y=0,rows=0;nact=0;
    tclear(edge,0,sizeof edge);
    for (int n=0;n<MAX_SPRITES_PER_SCREEN;n++) {
        uint16_t yc=v[0x8200|n];
        if (~yc&0x40) {y=0x200-(yc>>7);rows=yc&0x3f;}
        if (rows==0) continue;   /* skip sprites with 0 rows */
        act_n[nact]=(uint16_t)n;act_y[nact]=(int16_t)y;act_rows[nact]=(uint8_t)rows;nact++;
        if (rows<0x20) {
            int a=y&0x1ff,b=(y+rows*0x10)&0x1ff;
            edge[a>>3]|=(uint8_t)(1<<(a&7));edge[b>>3]|=(uint8_t)(1<<(b&7));
        }
    }
}

/* parse_sprites(scanline) */
LSPC_HOT static void parse_list(int scanline) {
    count=0;
    for (int a=0;a<nact;a++) {
        if (!sprite_on_scanline(scanline,act_y[a],act_rows[a])) continue;
        list[count++]=act_n[a];
        if (count==MAX_SPRITES_PER_LINE) break;
    }
    list[count]=0;   /* MAME fills the rest with 0; only the entry after the last is ever read */
}

/* draw_sprites: the last non-zero entry, plus one unless it is the 96th; list[0] is the only entry that can be
 * sprite 0 and everything after the parsed ones is 0 */
LSPC_HOT static int list_max_index(void) {
    int max_index=count-1;
    if (max_index==0 && list[0]==0) max_index=-1;
    if (max_index!=MAX_SPRITES_PER_LINE-1) max_index++;
    return max_index;
}

/* draw_fixed_layer(scanline): row scanline >> 3 of the 40 columns, the open runs ended or extended */
static void fix_line(const uint16_t *v,int scanline) {
    for (int col=0;col<40;col++) {
        uint16_t cp=v[0x7000|(col*0x20+(scanline>>3))];
        uint32_t code=cp&0x0fff;uint8_t pal=(uint8_t)(cp>>12);
        int r=fix_open[col];
        if (r>=0) fixruns[r].line1=(int16_t)(scanline-1);
        if (r>=0 && fixruns[r].code==code && fixruns[r].pal==pal && (scanline&7)) {fixruns[r].line1=(int16_t)scanline;continue;}
        fixruns[nfix]=(fixrun_t){code,(int16_t)scanline,(int16_t)scanline,pal,(uint8_t)col};
        fix_open[col]=nfix++;
    }
}

/* One list entry's pixels on one line: extends the slot's open run when the line continues it (same tile,
 * position, zoom, palette and flip, the tile row moving by the same step), opens a new run otherwise */
static inline bool put(uint16_t slot,int scanline,int x,int zoom_x,uint32_t code,uint8_t pal,uint8_t flip,int sprite_y) {
    int r=open_run[slot];
    if (r>=0) {
        run_t *u=&runs[r];
        if (u->line1==scanline-1 && u->x==x && u->zx==zoom_x && u->code==code && u->pal==pal && u->flip==flip) {
            int last=u->r0+u->step*(u->line1-u->line0);
            if (u->line1==u->line0) {u->step=(int8_t)(sprite_y-last);u->line1=(int16_t)scanline;return true;}
            if (sprite_y==last+u->step) {u->line1=(int16_t)scanline;return true;}
        }
    }
    if (nruns==MAX_RUNS) return false;
    run_t *u=&runs[nruns];
    u->code=code;u->line0=u->line1=(int16_t)scanline;u->x=(int16_t)x;u->slot=slot;
    u->r0=(int8_t)sprite_y;u->step=1;u->zx=(uint8_t)zoom_x;u->pal=pal;u->flip=flip;u->fix=0;
    open_run[slot]=nruns++;
    return true;
}

/* draw_sprites' vertical part for one line: the tile (0..31), and its row (0..15) in *row */
static inline int zoom_row(const uint8_t *zoomy,int scanline,int y,int rows,int zoom_y,int *row) {
    int sprite_line=(scanline-y)&0x1ff,zoom_line=sprite_line&0xff,invert=sprite_line&0x100;
    if (invert) zoom_line^=0xff;
    if (rows>0x20) {
        zoom_line=zoom_line%((zoom_y+1)<<1);
        if (zoom_line>zoom_y) {zoom_line=((zoom_y+1)<<1)-1-zoom_line;invert=!invert;}
    }
    uint8_t yt=zoomy[(zoom_y<<8)|zoom_line];
    int sprite_y=yt&0x0f,tile=yt>>4;
    if (invert) {sprite_y^=0x0f;tile^=0x1f;}
    *row=sprite_y;
    return tile;
}

/* the tile number of an SCB1 word pair, with auto-animation and the C-ROM mask
 * (gfx address ((code<<8)|(sprite_y<<4)) & mask) */
static inline uint32_t tile_code_aa(const lspc_state_t *st,int aa_disabled,uint16_t attr,uint32_t code,uint32_t code_mask) {
    if (!aa_disabled) {
        if (attr&0x0008) code=(code&~7u)|(st->aa_counter&7u);
        else if (attr&0x0004) code=(code&~3u)|(st->aa_counter&3u);
    }
    return code&code_mask;
}
#define tile_code(st,attr,code,mask) tile_code_aa(st,(st)->aa_disabled,attr,code,mask)

#define APPLY_UPTO(L) \
    for (;wi<nw && w[wi].line<=(L);wi++) { \
        if (w[wi].kind==LSPC_W_VRAM) { \
            uint16_t a=w[wi].addr,d=w[wi].data;v[a]=d; \
            if (a<0x7000) sp[(a>>6)&511].tile=-1; \
            else if (a<0x8000) {if (a<0x7500) fix_dirty=true;} \
            else if (a<0x8200) sp[a&511].zc=d; \
            else if (a<0x8400) {sp[a&511].yc=d;scb3_dirty=true;} \
            else if (a<0x8600) sp[a&511].xc=d; } \
        else if (w[wi].kind==LSPC_W_MODE) st->aa_disabled=(w[wi].data&0x0008)!=0; }

/* Every line on its own, as MAME does it. A write made during line L is seen by the draw of L and the parse of
 * L+1 (MAME parses L at its start and draws it at the start of L+1). */
__attribute__((noinline)) static bool build_lines(lspc_state_t *st,const lspc_write_t *w,int nw,int wi,const uint8_t *zoomy,uint32_t code_mask) {
    uint16_t *v=st->vram;
    for (int n=0;n<512;n++) {sp[n].zc=v[0x8000|n];sp[n].yc=v[0x8200|n];sp[n].xc=v[0x8400|n];sp[n].tile=-1;}
    bool scb3_dirty=true,fix_dirty=true;
    for (int scanline=LSPC_FIRST_LINE;scanline<END_LINE;scanline++) {
        bool reparse=scanline==LSPC_FIRST_LINE;
        if (scb3_dirty) {parse_scb3(v);scb3_dirty=false;reparse=true;}
        if (reparse || (edge[scanline>>3]>>(scanline&7)&1)) parse_list(scanline);
        APPLY_UPTO(scanline)
        if (fix_dirty || !(scanline&7)) {fix_line(v,scanline);fix_dirty=false;}
        /* draw_sprites(scanline) */
        int max_index=list_max_index();
        int y=0,x=0,rows=0,zoom_y=0,zoom_x=0;
        for (int idx=0;idx<=max_index;idx++) {
            uint16_t n=list[idx]&0x1ff;
            uint16_t yc=sp[n].yc,zc=sp[n].zc;
            if (yc&0x40) {x=(x+zoom_x+1)&0x1ff;zoom_x=(zc>>8)&0x0f;}
            else {y=0x200-(yc>>7);x=sp[n].xc>>7;zoom_y=zc&0xff;zoom_x=(zc>>8)&0x0f;rows=yc&0x3f;}
            if (x>=0x140 && x<=0x1f0) continue;
            if (!sprite_on_scanline(scanline,y,rows)) continue;
            int sprite_y,tile=zoom_row(zoomy,scanline,y,rows,zoom_y,&sprite_y);
            if (sp[n].tile!=tile) {
                unsigned offs=((unsigned)n<<6)|((unsigned)tile<<1);
                sp[n].tile=(int8_t)tile;sp[n].attr=v[offs+1];sp[n].code=(((uint32_t)sp[n].attr<<12)&0xf0000)|v[offs];
            }
            uint16_t attr=sp[n].attr;
            uint32_t code=tile_code(st,attr,sp[n].code,code_mask);
            if (attr&0x0002) sprite_y^=0x0f;
            if (!put(idx<count?n:EXTRA_SLOT,scanline,x,zoom_x,code,(uint8_t)(attr>>8),attr&1,sprite_y)) return false;
        }
    }
    return true;
}

/* The drawn columns of each horizontal zoom and flip as pieces of consecutive tile columns (first drawn pixel,
 * its tile column, length), for a sprite drawn whole on the screen: the same pieces the general loop finds */
typedef struct {uint8_t n,width;lspc_piece_t p[16];} zx_pieces_t;
static LSPC_DATA_AT(06) zx_pieces_t zxp[16][2];
static LSPC_DATA_AT(05) bool zxp_ready;

static void zx_pieces_init(void) {
    for (int zx=0;zx<16;zx++) for (int flip=0;flip<2;flip++) {
        zx_pieces_t *z=&zxp[zx][flip];
        uint16_t table=zoom_x_tables[zx];
        int dir=flip?-1:1,col=flip?15:0,drawn=0;
        z->n=0;
        for (int i=0;i<0x10;i++) {
            if (table&0x8000) {
                if (z->n && col==z->p[z->n-1].s0+dir*z->p[z->n-1].len) z->p[z->n-1].len++;
                else {z->p[z->n].dx=(int16_t)drawn;z->p[z->n].s0=(int8_t)col;z->p[z->n].len=1;z->n++;}
                drawn++;
            }
            table<<=1;
            if (table==0) break;
            col+=dir;
        }
        z->width=(uint8_t)drawn;
    }
    zxp_ready=true;
}

/* The runs go to the caller's sink as they are worked out, in drawing order */
static LSPC_DATA_AT(05) lspc_sink_t sink;
static LSPC_DATA_AT(05) void *sink_ctx;
static LSPC_DATA_AT(05) int nout;

static inline bool out_runs(const run_t *u,int n) {
    nout+=n;
    return sink(sink_ctx,u,n);
}

int lspc_zx_pieces(int zx,int flip,lspc_piece_t p[LSPC_MAX_PIECES]) {
    if (!zxp_ready) zx_pieces_init();
    const zx_pieces_t *z=&zxp[zx][flip];
    for (int i=0;i<z->n;i++) p[i]=z->p[i];
    return z->n;
}

/* draw_sprites' columns of a run: the table's pieces at x (whole on the screen when x + width <= 320), each wrapped
 * at 0x200 and clipped at the right edge. A piece is at most 16 columns, so it crosses at most one of 320 and 0x200:
 * it keeps its part below 320, or the part past 0x200 (from screen x 0, its first column moved by the columns
 * left behind). Pieces never join: in the table, the next piece's first column does not follow the previous one's
 * last (tools/test_lspc.c compares this with the pixel loop of draw_sprites for every x, zx and flip). */
int lspc_run_pieces(const lspc_run_t *u,lspc_piece_t p[LSPC_MAX_PIECES]) {
    if (u->fix) {p[0]=(lspc_piece_t){u->x,0,8};return 1;}
    if (!zxp_ready) zx_pieces_init();
    const zx_pieces_t *z=&zxp[u->zx][u->flip];
    int dir=u->flip?-1:1,n=0;
    for (int i=0;i<z->n;i++) {
        int q0=(u->x+z->p[i].dx)&0x1ff,len=z->p[i].len,s0=z->p[i].s0;
        if (q0<LSPC_SCREEN_W) {if (q0+len>LSPC_SCREEN_W) len=LSPC_SCREEN_W-q0;}
        else if (q0+len>0x200) {s0+=dir*(0x200-q0);len=q0+len-0x200;q0=0;}
        else continue;
        p[n++]=(lspc_piece_t){(int16_t)q0,(int8_t)s0,(uint8_t)len};
    }
    return n;
}

/* The same result sprite by sprite, when neither SCB3 nor the auto-animation mode is written during the picture
 * (the lists then only change at the edges). First, a span of lines at a time (cut at the edges and at writes to
 * SCB2, SCB4 or the fix map), each list entry's chain position and zooms: an item, joined to the slot's previous
 * one when nothing changed. Then each sprite's items in line order, with that sprite's SCB1 writes applied as
 * their lines come: the sprite's SCB1 words stay in the data cache and each slot still gets its lines in order,
 * so the runs are the line-by-line path's. Sprite 0 can be two slots at once (its list entry and the trailing
 * entries), so its items go a line at a time. */
/* lines l0..l1-1 (from LSPC_FIRST_LINE) of sprite n (EXTRA_ITEM: as the trailing list entry) */
/* aad: the auto-animation mode (lspc_state_t.aa_disabled) its lines are drawn with */
typedef struct {uint8_t l0,l1;int16_t x,y;uint16_t n;uint8_t zx,zoom_y,rows,aad;} item_t;
_Static_assert(sizeof(item_t)==12,"item_t");
#ifdef KOF_REUSE_STAT
/* the tile-list reuse study (docs/RSP_ITEMS.md; counters only, the build unchanged): each item_job / item_lines call's
 * inputs (the item, its lines a..b, the sprite's SCB1 words as that call reads them, the auto-animation counter where
 * a tile of it animates, code_mask, job or lines) hashed; a call whose hash the previous build had is a hit. lspc_rs:
 * builds, calls, hits, lines, hit lines, calls past RS_MAX (not compared), kof_main.c's KOF RS line per frame */
uint32_t lspc_rs[6];
#define RS_MAX 4096
#define RS_TAB 8192
static uint32_t rs_cur[RS_MAX],rs_tab[RS_TAB];static int rs_n;
static uint32_t rs_hash(const lspc_state_t *st,const item_t *it,int a,int b,const uint16_t *v,uint32_t code_mask,bool asj) {
    uint32_t h=2166136261u;
#define RSH(x) (h=(h^(uint32_t)(x))*16777619u)
    const uint8_t *ib=(const uint8_t *)it;for (unsigned i=0;i<sizeof *it;i++) RSH(ib[i]);
    RSH(a);RSH(b);RSH(code_mask);RSH(asj);
    unsigned n=it->n&0x1ff,rows=it->rows>32?32:it->rows,aa=0;
    for (unsigned r=0;r<2u*rows;r++) {uint16_t w=v[n*64+r];RSH(w);RSH(w>>8);if ((r&1) && (w&0xc)) aa=1;}
    if (aa) RSH(st->aa_counter);
#undef RSH
    return h|1u;
}
static inline bool rs_had(uint32_t h) {for (unsigned i=h&(RS_TAB-1);rs_tab[i];i=(i+1)&(RS_TAB-1)) if (rs_tab[i]==h) return true;return false;}
static void rs_call(const lspc_state_t *st,const item_t *it,int a,int b,const uint16_t *v,uint32_t code_mask,bool asj) {
    uint32_t h=rs_hash(st,it,a,b,v,code_mask,asj);
    lspc_rs[1]++;lspc_rs[3]+=(uint32_t)(b-a);
    if (rs_had(h)) {lspc_rs[2]++;lspc_rs[4]+=(uint32_t)(b-a);}
    if (rs_n<RS_MAX) rs_cur[rs_n++]=h; else lspc_rs[5]++;
}
/* kof_main.c at each frame's end: this frame's calls (all its builds, bands included) the next frame's previous */
void lspc_rs_frame(void) {
    memset(rs_tab,0,sizeof rs_tab);
    for (int i=0;i<rs_n;i++) {unsigned j=rs_cur[i]&(RS_TAB-1);while (rs_tab[j] && rs_tab[j]!=rs_cur[i]) j=(j+1)&(RS_TAB-1);rs_tab[j]=rs_cur[i];}
    rs_n=0;
}
#endif
static LSPC_DATA_AT(05) uint8_t cur_aad;   /* the mode at the line the items are being made for */
#define EXTRA_ITEM 0x8000
#define MAX_ITEMS 16384
static LSPC_DATA_AT(02) item_t items[MAX_ITEMS];
/* The items by sprite (lane B 17): item_count[n] the head of sprite n's list (item index + 1, 0: none), item_order[i]
 * the next one after item i (index + 1, 0: the end). An item goes in at its sprite's head as it is made, so a list
 * runs from the newest item down; build_sprites turns each one around as it takes the sprite, then walks it in item
 * order: the same order as a stable sort of the items by n (what this was). item_count[512] is 1 while a build may
 * have left heads set (an early return): the next build clears them all; else build_sprites set each back to 0. */
static LSPC_DATA_AT(04) uint16_t item_order[MAX_ITEMS];static LSPC_DATA_AT(09) uint16_t item_count[513];
#define item_link(i,in) do{unsigned _n=(in)&0x1ffu;item_order[i]=item_count[_n];item_count[_n]=(uint16_t)((i)+1);}while(0)
static LSPC_DATA_AT(08) int16_t last_item[NSLOTS];
static LSPC_DATA_AT(10) int16_t whead[512];static LSPC_DATA int16_t wtail[512],wnext[MAX_SPAN_WRITES];

/* For each vertical zoom and each zoom line, going down (0) or up (1) the 000-lo row: how many zoom lines a run
 * opened there takes under put()'s rule while the tile stays the same (the second line sets the row step, the
 * next ones must keep it). Worked out from 000-lo the first time a zoom is used. */
/* aligned: the RSP reads its rows (DMA); 8 KB, after runs (.bss.0lspc001): zrun[0xff], the zoom most sprites have,
 * at 0x1e00 of the data cache */
static LSPC_DATA_AT(001) uint8_t zrun[256][2][256] __attribute__((aligned(8192)));
static LSPC_DATA uint8_t zrun_ready[256];
/* the tiles a range of zoom lines draws, without going over the lines: 000-lo's tile number (its high nibble) never goes
 * back along a zoom's 256 lines (checked here for each zoom made), so the lines a..b draw the tiles from a's to b's that
 * the zoom has at all: zpres, bit t for a tile t of the zoom, bit 31 - t for the same tile of the inverted half (tile ^
 * 0x1f), whose lines go from 0xff down */
static LSPC_DATA uint32_t zpres[256];

static void zrun_make(const uint8_t *zoomy,int zoom_y) {
    const uint8_t *t=zoomy+(zoom_y<<8);
    for (int d=0;d<2;d++) for (int z=0;z<256;z++) {
        int dz=d?-1:1,len=1,step=0;
        for (int k=z+dz;k>=0 && k<256;k+=dz) {
            if ((t[k]>>4)!=(t[z]>>4)) break;
            int diff=(t[k]&15)-(t[k-dz]&15);
            if (len==1) step=diff; else if (diff!=step) break;
            if (++len==255) break;
        }
        zrun[zoom_y][d][z]=(uint8_t)len;
    }
    zrun_ready[zoom_y]=1;
    {uint32_t m=0;
     for (int z=0;z<256;z++) {
         const int k=t[z]>>4;
         if (z && k<(t[z-1]>>4)) {   /* (no such table: 000-lo is the board's) */
#ifdef N64
             assertf(0,"lspc: 000-lo row %d goes back",zoom_y);
#else
             abort();
#endif
         }
         m|=1u<<k|0x80000000u>>k;
     }
     zpres[zoom_y]=m;}
    /* full size (0xff, nearly every sprite of the combat): when its row of 000-lo is zoom line = tile << 4 | row, as
     * checked here with its runs, item_lines works it out without reading either table (2: checked) */
    if (zoom_y==0xff) {
        bool id=true;
        for (int z=0;z<256;z++)
            if (t[z]!=z || zrun[0xff][0][z]!=16-(z&15) || zrun[0xff][1][z]!=(z&15)+1) id=false;
        if (id) zrun_ready[0xff]=2;
    }
}

const uint8_t *lspc_zrun_row(int zoom_y) {return zrun[zoom_y][0];}
/* the tiles drawn by len lines of a sprite of at most 0x20 rows from its line sl (0..0x1ff, going round), bit t for tile
 * t; lim: the lines it has (0x200: all); id: the zoom's row is the identity (zrun_make) */
static inline __attribute__((always_inline)) uint32_t tiles_of(const uint8_t *zrow,uint32_t pres,bool id,int sl,int len,int lim) {
    uint32_t m=0;
    while (len>0) {
        if (sl>=lim) {len-=0x200-sl;sl=0;continue;}
        int e=sl<0x100?0x100:0x200;
        if (e>lim) e=lim;
        int k=e-sl;
        if (k>len) k=len;
        if (id) m|=(2u<<((sl+k-1)>>4))-(1u<<(sl>>4));
        else if (sl<0x100) m|=((2u<<(zrow[sl+k-1]>>4))-(1u<<(zrow[sl]>>4)))&pres;
        else m|=((2u<<(31-(zrow[0x200-sl-k]>>4)))-(1u<<(31-(zrow[0x1ff-sl]>>4))))&pres;
        len-=k;sl=(sl+k)&0x1ff;
    }
    return m;
}

/* Lines s0..s1-1 of an item, the SCB1 words fixed: put() for each line, with the slot's open run held in
 * registers */
LSPC_HOT static bool item_lines(const lspc_state_t *st,const item_t *it,int s0,int s1,const uint8_t *zoomy,uint32_t code_mask) {
    unsigned n=it->n&0x1ff;
    uint16_t slot=(it->n&EXTRA_ITEM)?EXTRA_SLOT:(uint16_t)n;
    const int x=it->x,y=it->y,rows=it->rows,zoom_y=it->zoom_y,zx=it->zx,lim=rows*0x10,aad=it->aad;
    const bool every=rows==0 || rows>=0x20;
    const uint8_t *zrow=zoomy+(zoom_y<<8);
    if (!zrun_ready[zoom_y]) zrun_make(zoomy,zoom_y);
    const bool id=zoom_y==0xff && zrun_ready[0xff]==2;   /* 000-lo's row is the identity (zrun_make) */
    const uint16_t *scb1=st->vram+(n<<6);
    int ctile=-1;uint32_t code=0;int pal=0,flip=0,vflip=0;
    /* the open run, if it can still be extended (same position and zoom) */
    run_t *u=NULL;int ulast=0,uline0=0,uline1=-2,ustep=0;uint32_t ucode=0;int upal=-1,uflip=-1;
    int r=open_run[slot];
    if (r>=0 && runs[r].x==x && runs[r].zx==zx) {
        u=&runs[r];uline0=u->line0;uline1=u->line1;ustep=u->step;ucode=u->code;upal=u->pal;uflip=u->flip;
        ulast=u->r0+ustep*(uline1-uline0);
    }
    for (int s=s0;s<s1;s++) {
        int sprite_line=(s-y)&0x1ff;
        if (!every && sprite_line>=lim) continue;
        int zoom_line=sprite_line&0xff,invert=sprite_line&0x100;
        if (invert) zoom_line^=0xff;
        if (rows>0x20) {
            zoom_line=zoom_line%((zoom_y+1)<<1);
            if (zoom_line>zoom_y) {zoom_line=((zoom_y+1)<<1)-1-zoom_line;invert=!invert;}
        }
        int yt=id?zoom_line:zrow[zoom_line],row=yt&0x0f,tile=yt>>4;
        if (invert) {row^=0x0f;tile^=0x1f;}
        if (tile!=ctile) {
            uint16_t attr=scb1[(tile<<1)+1];
            ctile=tile;
            code=tile_code_aa(st,aad,attr,(((uint32_t)attr<<12)&0xf0000)|scb1[tile<<1],code_mask);
            pal=attr>>8;flip=attr&1;vflip=(attr&2)?0x0f:0;
        }
        row^=vflip;
        if (uline1==s-1 && ucode==code && upal==pal && uflip==flip) {
            if (uline1==uline0) {ustep=row-ulast;u->step=(int8_t)ustep;u->line1=(int16_t)s;uline1=s;ulast=row;continue;}
            if (row==ulast+ustep) {u->line1=(int16_t)s;uline1=s;ulast=row;continue;}
        }
        if (nruns==MAX_RUNS) return false;
        u=&runs[nruns];
        u->code=code;u->line0=u->line1=(int16_t)s;u->x=(int16_t)x;u->slot=slot;
        u->r0=(int8_t)row;u->step=1;u->zx=(uint8_t)zx;u->pal=(uint8_t)pal;u->flip=(uint8_t)flip;u->fix=0;
        open_run[slot]=nruns++;
        uline0=uline1=s;ustep=1;ucode=code;upal=pal;uflip=flip;ulast=row;
        if (rows>0x20) continue;
        /* the lines this new run takes at once: zrun[], cut where the item stops, where the sprite stops being
         * on the line or where the inversion changes (the line after is then checked as above) */
        int len=id?(invert?(zoom_line&15)+1:16-(zoom_line&15)):zrun[zoom_y][invert?1:0][zoom_line],left=s1-s;
        if (len>left) len=left;
        if (!every && lim-sprite_line<len) len=lim-sprite_line;
        if ((invert?0x200:0x100)-sprite_line<len) len=(invert?0x200:0x100)-sprite_line;
        if (len<2) continue;
        int dz=invert?-1:1,flipy=(invert?0x0f:0)^vflip;
        int row1=((id?zoom_line+dz:zrow[zoom_line+dz])&0x0f)^flipy;
        /* the run's rows step by the same amount (zrun), so its last row needs no other line of 000-lo */
        ustep=row1-row;u->step=(int8_t)ustep;
        s+=len-1;uline1=s;u->line1=(int16_t)s;ulast=row+ustep*(len-1);
    }
    return true;
}

/* The same lines as a job (lspc_job_t): the tiles they draw, in the order of their lines. zrun[] never takes a run
 * past a tile change, so stepping by it visits a line of every tile the lines draw (item_lines' runs start on those
 * lines or continue from them). A job off the screen has no tiles (its runs draw nothing). */
static LSPC_DATA_AT(05) lspc_job_sink_t job_sink;
/* The jobs' tiles and lspc_build_path's job sink in one loop (lane B 15): when the sink is src/rdp_lspc.c's
 * (rdp_lspc_job, or lspc_win_job before it), item_job writes the job's records for the RSP itself as its walk finds
 * the tiles (rdp_lspc_rec.h: the same records, pins and palette numbers rdp_lspc_job makes from the job, in the same
 * order), with no job in between. The walk reads only SCB1 (st->vram), 000-lo, zrun, the counter and code_mask, which
 * neither a pin (spr_cache_pin: the sprite cache) nor the palette numbering (remap, used_pal, kpal) writes: the tiles,
 * and so the pins, come in the order rdp_lspc_job takes them from the whole list, and a pin that fails stops at the
 * same tile, the tiles before it pinned and numbered, the record count unchanged (rdp_lspc_job's false). Taken only
 * with room for the largest job (32 tiles, 9 records): with less, item_job_slow (the job, then the sink), whose room
 * check is rdp_lspc_job's. lspc_win_job's band: a job with none of its rows goes out invisible, without tiles.
 * make KOF_FUSED_CHECK=1 (LSPC_FUSED_CHECK): each such item both ways, the records and the state compared (KOF FCHK);
 * the host (NATIVE_XCF=-DLSPC_FUSED_HOST): both ways on two copies of the state, a pin log each (lspc_fhost). */
#if (defined N64 && !defined KOF_REUSE_STAT) || defined LSPC_FUSED_HOST
#define LSPC_FUSED 1
#include "rdp_lspc_rec.h"
extern bool lspc_win_job(void *ctx,const lspc_job_t *j) __attribute__((weak));
extern int lspc_win_r0 __attribute__((weak)),lspc_win_r1 __attribute__((weak));
#endif
__attribute__((noinline,cold)) static bool item_job_slow(const lspc_state_t *st,const item_t *it,int s0,int s1,const uint8_t *zoomy,uint32_t code_mask) {
    unsigned n=it->n&0x1ff;
    const int x=it->x,y=it->y,rows=it->rows,zoom_y=it->zoom_y,zx=it->zx,lim=rows*0x10,aad=it->aad;
    lspc_job_t *j=&job;
    j->n=(uint16_t)n;j->x=(int16_t)x;j->y=(int16_t)y;j->s0=(int16_t)s0;j->s1=(int16_t)s1;
    j->zx=(uint8_t)zx;j->zoom_y=(uint8_t)zoom_y;j->rows=(uint8_t)rows;j->ntiles=0;
    lspc_run_t v;v.fix=0;v.x=(int16_t)x;v.zx=(uint8_t)zx;
    j->visible=lspc_run_visible(&v);
    if (j->visible) {
        const uint16_t *scb1=st->vram+(n<<6);
        uint32_t m=tiles_of(zoomy+(zoom_y<<8),zpres[zoom_y],false,(s0-y)&0x1ff,s1-s0,rows==0 || rows>=0x20?0x200:lim);
        for (int tile=0;m;tile++,m>>=1) if (m&1) {
            uint16_t attr=scb1[(tile<<1)+1];
            uint32_t code=tile_code_aa(st,aad,attr,(((uint32_t)attr<<12)&0xf0000)|scb1[tile<<1],code_mask);
            j->tile[j->ntiles++]=(lspc_tile_t){(uint32_t)(attr&1)<<31|(uint32_t)(attr&2)<<29|code,(uint8_t)tile,(uint8_t)(attr>>8),(uint8_t)(attr&1),(uint8_t)((attr&2)?0x0f:0)};
        }
    }
    return job_sink(sink_ctx,j);
}
#ifdef LSPC_FUSED
static inline __attribute__((always_inline)) bool item_rects(const lspc_state_t *st,const item_t *it,int s0,int s1,const uint8_t *zoomy,uint32_t code_mask,int win) {
    unsigned n=it->n&0x1ff;
    const int x=it->x,y=it->y,rows=it->rows,zoom_y=it->zoom_y,zx=it->zx,lim=rows*0x10,aad=it->aad;
    lspc_run_t v;v.fix=0;v.x=(int16_t)x;v.zx=(uint8_t)zx;
    bool visible=lspc_run_visible(&v);
    if (win && visible && (s1<=lspc_win_r0+LSPC_FIRST_LINE || s0>=lspc_win_r1+LSPC_FIRST_LINE)) visible=false;
    rdp_word_t *c=(rdp_word_t*)(rdp_recs+4*rdp_nrec);
    int nt=0;
    if (visible) {
        const uint16_t *scb1=st->vram+(n<<6);
        uint32_t lb=~0u,la=0,m=tiles_of(zoomy+(zoom_y<<8),zpres[zoom_y],false,(s0-y)&0x1ff,s1-s0,rows==0 || rows>=0x20?0x200:lim);
        for (int tile=0;m;tile++,m>>=1) if (m&1) {
            uint16_t attr=scb1[(tile<<1)+1];
            uint32_t code=tile_code_aa(st,aad,attr,(((uint32_t)attr<<12)&0xf0000)|scb1[tile<<1],code_mask);
            uint32_t addr=rdp_tile_addr(code,&lb,&la);
            if (!addr) return false;
            int t=nt&3;
            c[2*t]=0xA0000000u|(uint32_t)tile<<24|addr;
            c[2*t+1]=((uint32_t)(attr&1)<<31|(uint32_t)(attr&2)<<29|code)|(uint32_t)rdp_rpal(attr>>8)<<20;
            if (t==3) c+=8;
            nt++;
        }
        if (nt&3) {for (int t=nt&3;t<4;t++) {c[2*t]=0x80000000u;c[2*t+1]=0;}c+=8;}
    }
    rdp_job_header(c,visible,n,x,y,s0,s1,zx,zoom_y,rows);
    rdp_nrec+=(nt+3)/4+1;
    return true;
}
#endif
#ifdef LSPC_FUSED_CHECK   /* N64: both ways from the same state (the second's pins find the first's blocks) */
static bool item_rects_x(const lspc_state_t *st,const item_t *it,int s0,int s1,const uint8_t *zoomy,uint32_t code_mask,int win) __attribute__((noinline));
static bool item_rects_x(const lspc_state_t *st,const item_t *it,int s0,int s1,const uint8_t *zoomy,uint32_t code_mask,int win) {
    return item_rects(st,it,s0,s1,zoomy,code_mask,win);
}
static struct {uint32_t items,bad,fails,inv;int16_t remap[256];uint8_t used[256];rdp_pin_t pins[64];uint64_t rec[9*4];} fck;
static bool fused_check(const lspc_state_t *st,const item_t *it,int s0,int s1,const uint8_t *zoomy,uint32_t code_mask,int win) {
    const int n0=rdp_nrec,k0=*rdp_kpal;
    int16_t rm0[256];uint8_t up0[256];rdp_pin_t pn0[64];
    memcpy(rm0,rdp_remap,sizeof rm0);memcpy(up0,rdp_used_pal,sizeof up0);memcpy(pn0,rdp_pins,sizeof pn0);
    bool r1=item_rects_x(st,it,s0,s1,zoomy,code_mask,win);
    const int n1=rdp_nrec,k1=*rdp_kpal;
    memcpy(fck.remap,rdp_remap,sizeof fck.remap);memcpy(fck.used,rdp_used_pal,sizeof fck.used);memcpy(fck.pins,rdp_pins,sizeof fck.pins);
    if (r1) memcpy(fck.rec,rdp_recs+4*n0,(size_t)(n1-n0)*32);
    rdp_nrec=n0;*rdp_kpal=k0;memcpy(rdp_remap,rm0,sizeof rm0);memcpy(rdp_used_pal,up0,sizeof up0);memcpy(rdp_pins,pn0,sizeof pn0);
    bool r2=item_job_slow(st,it,s0,s1,zoomy,code_mask);
    bool bad=r1!=r2 || rdp_nrec!=n1 || *rdp_kpal!=k1 || memcmp(fck.remap,rdp_remap,sizeof fck.remap) || memcmp(fck.used,rdp_used_pal,(size_t)k1)
             || memcmp(fck.pins,rdp_pins,sizeof fck.pins) || (r1 && memcmp(fck.rec,rdp_recs+4*n0,(size_t)(n1-n0)*32));
    fck.items++;fck.bad+=bad;fck.fails+=!r1;fck.inv+=n1-n0==1;
    if (bad) debugf("KOF FCHK bad sprite=%u ret=%d/%d nrec=%d/%d\n",(unsigned)(it->n&0x1ff),(int)r1,(int)r2,n1,rdp_nrec);
    if (!(fck.items%200000)) debugf("KOF FCHK items=%lu bad=%lu fails=%lu invisible=%lu\n",(unsigned long)fck.items,(unsigned long)fck.bad,(unsigned long)fck.fails,(unsigned long)fck.inv);
    return r2;
}
#endif
#ifdef LSPC_FUSED_HOST
#include "lspc_fhost.h"
#endif
__attribute__((noinline)) static bool item_job(const lspc_state_t *st,const item_t *it,int s0,int s1,const uint8_t *zoomy,uint32_t code_mask) {
#if defined LSPC_FUSED && defined N64
    const int win=lspc_win_job && job_sink==lspc_win_job;
    if ((job_sink==rdp_lspc_job || win) && rdp_nrec<=RDP_REC_CAP_JOBS-9) {
#ifdef LSPC_FUSED_CHECK
        return fused_check(st,it,s0,s1,zoomy,code_mask,win);
#else
        return item_rects(st,it,s0,s1,zoomy,code_mask,win);
#endif
    }
#endif
#ifdef LSPC_FUSED_HOST
    lspc_fhost_item(st,it,s0,s1,zoomy,code_mask);
#endif
    return item_job_slow(st,it,s0,s1,zoomy,code_mask);
}

/* lspc_jobs_run: item_lines with the jobs' tiles, the sprite's open run kept until its next one starts */
void lspc_jobs_begin(lspc_jobs_t *m,lspc_sink_t snk,void *ctx,const uint8_t *zoomy) {
    m->sink=snk;m->ctx=ctx;m->zoomy=zoomy;m->on=false;m->sprite=-1;
}
static bool jobs_flush(lspc_jobs_t *m) {
    bool ok=!m->on || m->sink(m->ctx,&m->o,1);
    m->on=false;
    return ok;
}
bool lspc_jobs_runs(lspc_jobs_t *m,const lspc_run_t *u,int n) {
    m->sprite=-1;
    return jobs_flush(m) && m->sink(m->ctx,u,n);
}
bool lspc_jobs_run(lspc_jobs_t *m,const lspc_job_t *j) {
    if (!j) {m->sprite=-1;return jobs_flush(m);}
    if (j->n!=m->sprite) {if (!jobs_flush(m)) return false;m->sprite=j->n;}
    if (!j->visible) return jobs_flush(m);
    for (int i=0;i<j->ntiles;i++) m->table[j->tile[i].tile]=j->tile[i];
    const int x=j->x,y=j->y,rows=j->rows,zoom_y=j->zoom_y,zx=j->zx,lim=rows*0x10;
    const bool every=rows==0 || rows>=0x20;
    const uint8_t *zrow=m->zoomy+(zoom_y<<8),*zr=zrun[zoom_y][0];
    lspc_run_t *u=&m->o;
    bool ext=m->on && u->x==x && u->zx==zx;
    for (int s=j->s0;s<j->s1;s++) {
        int sl=(s-y)&0x1ff;
        if (!every && sl>=lim) continue;
        int zl=sl&0xff,inv=sl>>8;
        if (inv) zl^=0xff;
        int yt=zrow[zl],row=yt&0x0f,tile=yt>>4;
        if (inv) {row^=0x0f;tile^=0x1f;}
        const lspc_tile_t *e=&m->table[tile];
        row^=e->vflip;
        if (ext && u->line1==s-1 && u->code==lspc_tile_code(e) && u->pal==e->pal && u->flip==e->flip) {
            if (u->line1==u->line0) {u->step=(int8_t)(row-m->last);u->line1=(int16_t)s;m->last=row;continue;}
            if (row==m->last+u->step) {u->line1=(int16_t)s;m->last=row;continue;}
        }
        if (!jobs_flush(m)) return false;
        m->on=ext=true;
        *u=(lspc_run_t){lspc_tile_code(e),(int16_t)s,(int16_t)s,(int16_t)x,j->n,(int8_t)row,1,(uint8_t)zx,e->pal,e->flip,0};
        m->last=row;
        int len=zr[inv<<8|zl],left=j->s1-s;
        if (len>left) len=left;
        if (!every && lim-sl<len) len=lim-sl;
        if ((inv?0x200:0x100)-sl<len) len=(inv?0x200:0x100)-sl;
        if (len<2) continue;
        int dz=inv?-1:1,flipy=(inv?0x0f:0)^e->vflip;
        int row1=(zrow[zl+dz]&0x0f)^flipy,rowl=(zrow[zl+dz*(len-1)]&0x0f)^flipy;
        u->step=(int8_t)(row1-row);s+=len-1;u->line1=(int16_t)s;m->last=rowl;
    }
    return true;
}

/* The SCB2 and SCB4 writes up to line l applied (the SCB1 ones go to their sprites once the items are known:
 * build_sprites) */
static inline void take_writes(uint16_t *v,int l) {
    for (;pwi<npw && pw[pwi].line<=l;pwi++) v[pw[pwi].addr]=pw[pwi].data;
}
/* the same with SCB3 and mode writes among them (build_sprites' stop): true if SCB3 was written */
#define MODE_ADDR 0xffffu
static uint16_t scb_save[0x600];   /* SCB2..4 as the span loop found them (undone on a fall back) */
static bool take_writes_stop(uint16_t *v,int l) {
    bool scb3=false;
    for (;pwi<npw && pw[pwi].line<=l;pwi++) {
        unsigned a=pw[pwi].addr;
        if (a==MODE_ADDR) {cur_aad=(pw[pwi].data&0x0008)!=0;continue;}
        v[a]=pw[pwi].data;
        if (a-0x8200u<0x200u) scb3=true;
    }
    return scb3;
}

/* The items a sprite at a time, when sprite 0 is not chained: every list is then the sprites on its line in order,
 * the first 96 of them (MAME parse_sprites stops there), followed by sprite 0 as the trailing entry unless the list
 * is full (96: draw_sprites' last entry is not 0) or sprite 0 is the line's only sprite; a chained sprite's list
 * predecessor is the sprite before it (same rows and y, so on the same lines; the sprites past the 96th are the
 * list's end, so no kept one loses its predecessor); so a sprite's position and zooms are its chain's, and they
 * only change at SCB2 and SCB4 writes. Lines in [l0, l1) where the sprite is on: up to two pieces (wrap-around at
 * 0x200), less the lines where it is past the 96th. Returns false, having changed nothing, when it does not apply. */
static LSPC_DATA int16_t ondiff[0x200+1];
static LSPC_DATA uint8_t wcut[END_LINE+1];
static LSPC_DATA uint8_t xr0[LSPC_SCREEN_H],xr1[LSPC_SCREEN_H];
/* the list entries' values (position, zooms; skip: x in 0x140..0x1f0) and their items (up to two each) */
static LSPC_DATA int16_t act_pos[512],act_done[MAX_SPRITES_PER_SCREEN],ax[MAX_SPRITES_PER_SCREEN],ay[MAX_SPRITES_PER_SCREEN];
static LSPC_DATA uint8_t azx[MAX_SPRITES_PER_SCREEN],azy[MAX_SPRITES_PER_SCREEN],arows[MAX_SPRITES_PER_SCREEN],askip[MAX_SPRITES_PER_SCREEN];
static LSPC_DATA int16_t ait[MAX_SPRITES_PER_SCREEN][2];   /* the entry's items: ait[a][0] to ait[a][1] - 1 */
/* lines with more than 96 sprites (pad01): entry a is on line l's list only if a < keep_a[l], for l in
 * [drop0, drop1) (0x7fff on the lines between with 96 or fewer); drop0 == drop1: none */
static LSPC_DATA int ex0,ex1,exx,exy,exzx,exzy,exrows,exskip;
static inline int new_item(int nitems,int a,int b,int l0,int x,int y,uint16_t in,int zx,int zoom_y,int rows,int16_t *at) {
    if (a<l0) a=l0;
    if (b>END_LINE) b=END_LINE;
    /* a band's build (lspc_win): only the window's lines, the ones build_sprites draws of it (a cut at line l
     * then leaves [a, l) clipped as it would the whole item) */
    if (a<lspc_win[0]) a=lspc_win[0];
    if (b>lspc_win[1]) b=lspc_win[1];
    if (a>=b) return nitems;
#ifdef N64
    /* items[] is written in order from 0: the line where this item ends, when no earlier item reaches it, made valid and
     * dirty in the data cache first (as tclear), so the store does not read it from RAM; only lines inside items[]
     * (the last one's tail past nitems is never read) */
    {uintptr_t p=(uintptr_t)&items[nitems],e=(p+sizeof(item_t)-1)&~(uintptr_t)15;
     if (e!=((p-1)&~(uintptr_t)15) && e>=(uintptr_t)items && e+16<=(uintptr_t)(items+MAX_ITEMS))
         {__asm__ volatile("cache 0x0d,0(%0)"::"r"(e):"memory");
#ifdef KOF_DIRTY_POISON   /* (check build) garbage in the line: a read before its stores would show in the pictures */
          for (int k=0;k<4;k++) ((volatile uint32_t *)e)[k]=0x5A3C1E7Fu^(uint32_t)e^(uint32_t)k;
#endif
         }}
#endif
    items[nitems]=(item_t){(uint8_t)(a-LSPC_FIRST_LINE),(uint8_t)(b-LSPC_FIRST_LINE),(int16_t)x,(int16_t)y,in,(uint8_t)zx,(uint8_t)zoom_y,(uint8_t)rows,cur_aad};
    item_link(nitems,in);
    if (at) *at=(int16_t)nitems;
    return nitems+1;
}
/* new_item for list entry e: the lines of [a, b) where e is on the list, a piece for each stretch of them */
static inline bool dropped(int e,int l) {return l>=drop0 && l<drop1 && e>=keep_a[l];}
#if defined LSPC_DROP_CHECK || defined LSPC_DROP_STAT
uint64_t lspc_drop_checked,lspc_drop_n[2];   /* checked calls; line steps (line by line), run steps */
#define LSPC_DROP_L(k) (lspc_drop_n[0]+=(k))
#define LSPC_DROP_N(k) (lspc_drop_n[1]+=(k))
#ifdef N64
#define LSPC_DROP_FAIL(e,n1,n2) assertf(0,"lspc: entry %d's items by runs (%d) differ from the line walk's (%d)",e,n1,n2)
#else
#define LSPC_DROP_FAIL(e,n1,n2) (fprintf(stderr,"lspc: entry %d's items by runs (%d) differ from the line walk's (%d)\n",e,n1,n2),abort())
__attribute__((destructor)) static void lspc_drop_pr(void) {fprintf(stderr,"LSPC DROP checked %llu line-steps %llu run-steps %llu\n",(unsigned long long)lspc_drop_checked,(unsigned long long)lspc_drop_n[0],(unsigned long long)lspc_drop_n[1]);}
#endif
#else
#define LSPC_DROP_L(k) ((void)0)
#define LSPC_DROP_N(k) ((void)0)
#endif
static inline int new_item_e_lines(int nitems,int a,int b,int l0,int x,int y,uint16_t in,int zx,int zoom_y,int rows,int e) {
    if (a<l0) a=l0;
    if (b>END_LINE) b=END_LINE;
    /* (a band's build, lspc_win: new_item keeps only the window's lines of each piece, and the pieces of [a, b)
     * cut to the window are those of [a, b) in it, so the lines outside it are not looked at) */
    if (a<lspc_win[0]) a=lspc_win[0];
    if (b>lspc_win[1]) b=lspc_win[1];
    if (a>=b) return nitems;
    if (b<=drop0 || a>=drop1) return new_item(nitems,a,b,l0,x,y,in,zx,zoom_y,rows,NULL);
    for (int s=a;s<b;) {
        while (s<b && dropped(e,s)) {s++;LSPC_DROP_L(1);}
        if (s>=b) break;
        /* (lines before drop0 and from drop1 on are never dropped: the stretch goes past them in one step) */
        int t=s+1;
        if (t<drop0) t=drop0<b?drop0:b;
        while (t<b && t<drop1 && !dropped(e,t)) {t++;LSPC_DROP_L(1);}
        if (t>=drop1) t=b;
        nitems=new_item(nitems,s,t,l0,x,y,in,zx,zoom_y,rows,NULL);
        s=t;
    }
    return nitems;
}
/* new_item_e: the stretches of lines where e is not dropped, by chains of keep_a, for l in [drop0, drop1):
 * drop_dn(l) the next line with a smaller keep_a, drop_up(l) the next with a greater one (drop1 if none; keep_lines'
 * pass from drop1 down, into ondiff, which is not used again until items_pre clears it). From a line e is kept on
 * (keep_a > e), the lines before drop_dn have keep_a at least as great: kept too; from one it is dropped on
 * (keep_a <= e), those before drop_up have keep_a at most as great: dropped too */
#define drop_dn(l) ondiff[l]
#define drop_up(l) ondiff[0x100+(l)]
_Static_assert(END_LINE<=0x100 && 0x100+END_LINE<=0x201,"lspc: drop_dn and drop_up in ondiff");
static inline int new_item_e(int nitems,int a,int b,int l0,int x,int y,uint16_t in,int zx,int zoom_y,int rows,int e) {
    if (a<l0) a=l0;
    if (b>END_LINE) b=END_LINE;
    if (a<lspc_win[0]) a=lspc_win[0];
    if (b>lspc_win[1]) b=lspc_win[1];
    if (a>=b) return nitems;
    if (b<=drop0 || a>=drop1) return new_item(nitems,a,b,l0,x,y,in,zx,zoom_y,rows,NULL);
    for (int s=a;s<b;) {
        while (s<b && dropped(e,s)) {s=drop_up(s);LSPC_DROP_N(1);}
        if (s>=b) break;
        int t=s;
        if (t<drop0) t=drop0<b?drop0:b;
        while (t<b && t<drop1 && !dropped(e,t)) {t=drop_dn(t);LSPC_DROP_N(1);}
        if (t>=drop1 || t>b) t=b;
        nitems=new_item(nitems,s,t,l0,x,y,in,zx,zoom_y,rows,NULL);
        s=t;
    }
    return nitems;
}
#ifdef LSPC_DROP_CHECK
/* the check build: each call's items against the line by line walk's */
static inline int new_item_e_chk(int nitems,int a,int b,int l0,int x,int y,uint16_t in,int zx,int zoom_y,int rows,int e) {
    int n1=new_item_e(nitems,a,b,l0,x,y,in,zx,zoom_y,rows,e);
    static item_t keep[END_LINE];
    memcpy(keep,items+nitems,(size_t)(n1-nitems)*sizeof *items);
    int n2=new_item_e_lines(nitems,a,b,l0,x,y,in,zx,zoom_y,rows,e);
    if (n1!=n2 || memcmp(keep,items+nitems,(size_t)(n1-nitems)*sizeof *items)) LSPC_DROP_FAIL(e,n1-nitems,n2-nitems);
    lspc_drop_checked++;
    return n1;
}
#define new_item_e new_item_e_chk
#endif
static inline void cut_item(int k,int l) {
    item_t *it=&items[k];
    int e=l-LSPC_FIRST_LINE;
    if (it->l1>e) it->l1=(uint8_t)(it->l0>e?it->l0:e);
}
/* (lane B 20) the data cache lines that start in [s, e) and end by `end`, made valid and dirty (as tclear) for
 * stores that write all of them before anything reads them */
static inline void dirty_lines(const void *s,const void *e,const void *end) {
#ifdef N64
    uintptr_t a=((uintptr_t)s+15)&~(uintptr_t)15;
    for (;a<(uintptr_t)e && a+16<=(uintptr_t)end;a+=16) {
        __asm__ volatile("cache 0x0d,0(%0)"::"r"(a):"memory");
#ifdef KOF_DIRTY_POISON   /* (check build) garbage in the line: a read before the stores would show in the pictures */
        for (int k=0;k<4;k++) ((volatile uint32_t *)a)[k]=0xA5C3E1F7u^(uint32_t)a^(uint32_t)k;
#endif
    }
#else
    (void)s;(void)e;(void)end;
#endif
}
__attribute__((noinline)) static void chain_dirty(int a,int b,int a1) {
    dirty_lines(&ax[a],&ax[b],&ax[a1]);dirty_lines(&ay[a],&ay[b],&ay[a1]);dirty_lines(&ait[a],&ait[b],&ait[a1]);
    dirty_lines(&azx[a],&azx[b],&azx[a1]);dirty_lines(&azy[a],&azy[b],&azy[a1]);
    dirty_lines(&arows[a],&arows[b],&arows[a1]);dirty_lines(&askip[a],&askip[b],&askip[a1]);
}
/* entries a0..a1-1 (a0 the head of a chain, or 0) from line l */
static int chain_items(const uint16_t *v,int a0,int a1,int l,int nitems) {
    int x=0,zoom_x=0,y=0,zoom_y=0,rows=0;
    /* the whole list from the first line writes every entry's ax..askip and ait, from 0 to a1, before any is read:
     * their lines inside [0, a1) made dirty 16 entries at a time, just ahead of the stores */
    const bool whole=a0==0 && l==LSPC_FIRST_LINE;
    for (int a=a0;a<a1;a++) {
        if (whole && !(a&15)) chain_dirty(a,a+16<a1?a+16:a1,a1);
        unsigned n=act_n[a];
        uint16_t yc=v[0x8200|n],zc=v[0x8000|n];
        if (yc&0x40) {x=(x+zoom_x+1)&0x1ff;zoom_x=(zc>>8)&0x0f;}
        else {y=0x200-(yc>>7);x=v[0x8400|n]>>7;zoom_y=zc&0xff;zoom_x=(zc>>8)&0x0f;rows=draw_rows(yc,zoom_y);}
        int skip=x>=0x140 && x<=0x1f0;
        if (l>LSPC_FIRST_LINE) {
            if (skip==askip[a] && (skip || (x==ax[a] && y==ay[a] && zoom_x==azx[a] && zoom_y==azy[a] && rows==arows[a]))) continue;
            for (int k=ait[a][0];k<ait[a][1];k++) cut_item(k,l);
        }
        ax[a]=(int16_t)x;ay[a]=(int16_t)y;azx[a]=(uint8_t)zoom_x;azy[a]=(uint8_t)zoom_y;arows[a]=(uint8_t)rows;askip[a]=(uint8_t)skip;
        ait[a][0]=ait[a][1]=(int16_t)nitems;
        if (skip) continue;
        if (rows>=0x20) nitems=new_item_e(nitems,l,END_LINE,l,x,y,(uint16_t)n,zoom_x,zoom_y,rows,a);
        else {
            int s0=y&0x1ff,e=s0+rows*0x10;
            if (e>0x200) nitems=new_item_e(nitems,0,e-0x200,l,x,y,(uint16_t)n,zoom_x,zoom_y,rows,a);
            nitems=new_item_e(nitems,s0,e,l,x,y,(uint16_t)n,zoom_x,zoom_y,rows,a);
        }
        ait[a][1]=(int16_t)nitems;
    }
    return nitems;
}
/* the trailing entry (sprite 0, not chained) on its lines (xr0/xr1) from line l */
static int extra_items(const uint16_t *v,int nx,int l,int nitems,bool first) {
    uint16_t yc=v[0x8200],zc=v[0x8000];
    int x=v[0x8400]>>7,y=0x200-(yc>>7),zx=(zc>>8)&0x0f,zy=zc&0xff,rows=yc&0x3f,skip=x>=0x140 && x<=0x1f0;
    if (!first) {
        if (skip==exskip && (skip || (x==exx && y==exy && zx==exzx && zy==exzy && rows==exrows))) return nitems;
        for (int k=ex0;k<ex1;k++) cut_item(k,l);
    }
    exx=x;exy=y;exzx=zx;exzy=zy;exrows=rows;exskip=skip;
    ex0=ex1=nitems;
    if (skip) return nitems;
    for (int r=0;r<nx;r++) nitems=new_item(nitems,xr0[r]+LSPC_FIRST_LINE,xr1[r]+LSPC_FIRST_LINE,l,x,y,EXTRA_ITEM,zx,zy,rows,NULL);
    ex1=nitems;
    return nitems;
}
/* keep_a for [drop0, drop1) (and the extra pieces): the entry a is past the 96th on line l (MAME's parse_sprites)
 * when a >= keep_a[l] = index of the 96th entry with sprite_on_scanline(l) + 1 (nact + 1 if fewer). The entries on
 * line l as a bitmap, kept from line to line: on line l, entry a comes on when l == y&0x1ff and goes off when
 * l == (y&0x1ff)+rows*0x10 (mod 0x200; rows 0 or >= 0x20: on every line) */
#define KW ((MAX_SPRITES_PER_SCREEN+31)/32)
static LSPC_DATA uint32_t kbm[KW];
static LSPC_DATA int16_t kon_head[END_LINE],koff_head[END_LINE],kon_nx[MAX_SPRITES_PER_SCREEN],koff_nx[MAX_SPRITES_PER_SCREEN];
static inline unsigned kpop(uint32_t w) {
    w=w-((w>>1)&0x55555555u);w=(w&0x33333333u)+((w>>2)&0x33333333u);w=(w+(w>>4))&0x0f0f0f0fu;
    return (w*0x01010101u)>>24;
}
__attribute__((noinline,section(".text.lspc_keep"))) static int keep_lines(int c) {
    for (int l=drop0+1;l<drop1;l++) kon_head[l]=koff_head[l]=-1;
    tclear(kbm,0,sizeof kbm);
    for (int a=nact-1;a>=0;a--) {
        int rows=act_rows[a],y0=act_y[a]&0x1ff;
        if (rows==0 || rows>=0x20) {kbm[a>>5]|=1u<<(a&31);continue;}
        int len=rows*0x10,e=(y0+len)&0x1ff;
        if (((drop0-y0)&0x1ff)<len) kbm[a>>5]|=1u<<(a&31);
        if (y0>drop0 && y0<drop1) {kon_nx[a]=kon_head[y0];kon_head[y0]=(int16_t)a;}
        if (e>drop0 && e<drop1) {koff_nx[a]=koff_head[e];koff_head[e]=(int16_t)a;}
    }
    int extra=0;
    for (int l=LSPC_FIRST_LINE;l<drop0;l++) c+=ondiff[l];
    for (int l=drop0;l<drop1;l++) {
        if (l>drop0) {
            for (int a=kon_head[l];a>=0;a=kon_nx[a]) kbm[a>>5]|=1u<<(a&31);
            for (int a=koff_head[l];a>=0;a=koff_nx[a]) kbm[a>>5]&=~(1u<<(a&31));
        }
        c+=ondiff[l];
        int kp=l==drop0?nact:keep_a[l-1]<nact?keep_a[l-1]:nact;
        if (c<=MAX_SPRITES_PER_LINE) {keep_a[l]=0x7fff;extra+=nact-kp;continue;}
        int a=nact,k=MAX_SPRITES_PER_LINE;
        for (int i=0;i<KW;i++) {
            uint32_t w=kbm[i];unsigned n=kpop(w);
            if ((int)n<k) {k-=n;continue;}
            while (--k) w&=w-1;
            int b=0;
            while (!(w&1)) {w>>=1;b++;}
            a=i*32+b;
            break;
        }
        if (a>nact) a=nact;
        keep_a[l]=(int16_t)(a+1);
        if (a+1>kp) extra+=a+1-kp;
    }
    extra+=nact-(keep_a[drop1-1]<nact?keep_a[drop1-1]:nact);
    /* new_item_e's chains of keep_a (drop_dn, drop_up): each line's next smaller (greater) one along the chain of
     * the line after it */
    for (int l=drop1-1;l>=drop0;l--) {
        const int k=keep_a[l];
        int j=l+1;
        while (j<drop1 && keep_a[j]>=k) j=drop_dn(j);
        drop_dn(l)=(int16_t)j;
        j=l+1;
        while (j<drop1 && keep_a[j]<=k) j=drop_up(j);
        drop_up(l)=(int16_t)j;
    }
    return extra;
}
/* sprite_items' counts from the act list: ondiff, drop0/drop1, xr0/xr1 (nx), keep_a (keep_lines); the extra pieces */
static int items_pre(int *pnx) {
    tclear(ondiff,0,sizeof ondiff);
    int always=0;
    for (int a=0;a<nact;a++) {
        int rows=act_rows[a];
        if (rows>=0x20) {always++;continue;}
        int s0=act_y[a]&0x1ff,e=s0+rows*0x10;
        ondiff[s0]++;
        if (e<=0x200) ondiff[e]--; else {ondiff[0]++;ondiff[e-0x200]--;}
    }
    /* the trailing entry's lines */
    bool z_on=nact && act_n[0]==0;
    int z_y=z_on?act_y[0]&0x1ff:0,z_len=z_on?act_rows[0]*0x10:0;
    int nx=0,c=always,c0;
    for (int l=0;l<LSPC_FIRST_LINE;l++) c+=ondiff[l];
    c0=c;
    drop0=drop1=0;
    for (int l=LSPC_FIRST_LINE;l<END_LINE;l++) {
        c+=ondiff[l];
        if (c>=MAX_SPRITES_PER_LINE) {   /* full: no trailing entry; past 96, the sprites after the 96th dropped */
            if (c>MAX_SPRITES_PER_LINE) {if (drop0==drop1) drop0=l;drop1=l+1;}
            continue;
        }
        bool z=z_on && (act_rows[0]>=0x20 || ((l-z_y)&0x1ff)<z_len);
        bool extra=!(c==1 && z);
        if (!extra) continue;
        if (nx && xr1[nx-1]==l-LSPC_FIRST_LINE) xr1[nx-1]++;
        else {xr0[nx]=(uint8_t)(l-LSPC_FIRST_LINE);xr1[nx]=(uint8_t)(l-LSPC_FIRST_LINE+1);nx++;}
    }
    /* each entry's pieces: one more at most for each line where it is on the list again after one where it was
     * dropped (keep_a going up; min'ed with nact) */
    *pnx=nx;
    return drop0<drop1?keep_lines(c0):0;
}
#ifdef LSPC_PRE_CHECK
/* the check build: the kept parse and counts against them worked out again */
static struct {uint16_t act_n[MAX_SPRITES_PER_SCREEN];int16_t act_y[MAX_SPRITES_PER_SCREEN];uint8_t act_rows[MAX_SPRITES_PER_SCREEN];int nact;uint8_t edge[0x200/8];} pck;
static struct {int16_t c_ondiff[0x200+1];int16_t c_keep[END_LINE];int c_d0,c_d1;uint8_t c_xr0[LSPC_SCREEN_H],c_xr1[LSPC_SCREEN_H];} pci;
#ifdef N64
#define PRE_FAIL(m) assertf(0,"lspc: kept %s differs",m)
#else
#define PRE_FAIL(m) (fprintf(stderr,"lspc: kept %s differs\n",m),abort())
#endif
static void pre_check_act(const uint16_t *v) {
    memcpy(pck.act_n,act_n,sizeof pck.act_n);memcpy(pck.act_y,act_y,sizeof pck.act_y);memcpy(pck.act_rows,act_rows,sizeof pck.act_rows);
    pck.nact=nact;memcpy(pck.edge,edge,sizeof pck.edge);
    parse_scb3(v);
    if (nact!=pck.nact || memcmp(edge,pck.edge,sizeof edge) || memcmp(act_n,pck.act_n,(size_t)nact*sizeof *act_n) ||
        memcmp(act_y,pck.act_y,(size_t)nact*sizeof *act_y) || memcmp(act_rows,pck.act_rows,(size_t)nact)) PRE_FAIL("SCB3 parse");
    pre_ok=true;lspc_pre_checked++;
}
static void pre_check_items(void) {
    memcpy(pci.c_ondiff,ondiff,sizeof pci.c_ondiff);memcpy(pci.c_keep,keep_a,sizeof pci.c_keep);pci.c_d0=drop0;pci.c_d1=drop1;
    memcpy(pci.c_xr0,xr0,sizeof pci.c_xr0);memcpy(pci.c_xr1,xr1,sizeof pci.c_xr1);
    int nx,extra=items_pre(&nx);
    bool bad=extra!=pre_extra || nx!=pre_nx || drop0!=pci.c_d0 || drop1!=pci.c_d1 || memcmp(ondiff,pci.c_ondiff,sizeof ondiff) ||
        memcmp(xr0,pci.c_xr0,(size_t)nx) || memcmp(xr1,pci.c_xr1,(size_t)nx);
    for (int l=drop0;l<drop1 && !bad;l++) bad=keep_a[l]!=pci.c_keep[l];
    if (bad) PRE_FAIL("sprite counts");
}
#endif
LSPC_HOT static bool sprite_items(uint16_t *v,int *pnitems) {
    if (v[0x8200]&0x40) return false;
    int extra,nx;
    if (pre_ok && (pre_items&1)) {
        extra=pre_extra;nx=pre_nx;
#ifdef LSPC_PRE_CHECK
        lspc_pre_hits++;pre_check_items();
#endif
    } else {
        extra=items_pre(&nx);
        if (pre_ok) {pre_items|=1;pre_extra=extra;pre_nx=nx;}
    }
    tclear(wcut,0,sizeof wcut);
    int segs=1;
    for (int i=0;i<npw;i++) if (!wcut[pw[i].line]) {wcut[pw[i].line]=1;segs++;}
    lspc_stat[0]=(uint32_t)(segs*(2*nact+2*extra+nx));
    if (segs*(2*nact+2*extra+nx)>MAX_ITEMS) return false;
    int nitems=0;
    take_writes(v,LSPC_FIRST_LINE);
    /* act_pos from the act list, again only when SCB3 was parsed again since (pre_items bit 1) */
#ifdef LSPC_PRE_CHECK
    if (pre_ok && (pre_items&2)) {
        static int16_t ck[512];memset(ck,0xff,sizeof ck);
        for (int a=0;a<nact;a++) ck[act_n[a]]=(int16_t)a;
        if (memcmp(ck,act_pos,sizeof ck)) PRE_FAIL("act_pos");
        lspc_actpos_checked++;
    }
#endif
    if (!pre_ok || !(pre_items&2)) {
        tclear(act_pos,0xff,sizeof act_pos);   /* -1 */
        for (int a=0;a<nact;a++) act_pos[act_n[a]]=(int16_t)a;
        if (pre_ok) pre_items|=2;
    }
    for (int a=0;a<nact;a++) act_done[a]=0;
    /* every entry's chain values for the whole picture, then, at each line SCB2 or SCB4 is written, those of the
     * written sprites' chains again: an entry whose values change has its items cut there and new ones from there */
    nitems=chain_items(v,0,nact,LSPC_FIRST_LINE,nitems);
    nitems=extra_items(v,nx,LSPC_FIRST_LINE,nitems,true);
    /* (a band's build, lspc_win: the lines from its end on have no runs, so their writes cut or open no item the
     * window keeps; they are applied by build_sprites' take_writes(END_LINE), in the same order) */
    const int lend=lspc_win[1]<END_LINE?lspc_win[1]:END_LINE;
    for (int l=LSPC_FIRST_LINE+1;l<lend;l++) {
        if (!wcut[l]) continue;
        int w0=pwi;
        take_writes(v,l);
        bool z=false;
        for (int i=w0;i<pwi;i++) {
            unsigned n=pw[i].addr&511;
            if (n==0) z=true;
            int h=act_pos[n];
            if (h<0) continue;
            while (h>0 && (v[0x8200|act_n[h]]&0x40)) h--;   /* the chain's head */
            if (act_done[h]==l) continue;
            act_done[h]=(int16_t)l;
            int e=h+1;
            while (e<nact && (v[0x8200|act_n[e]]&0x40)) e++;
            nitems=chain_items(v,h,e,l,nitems);
        }
        if (z) nitems=extra_items(v,nx,l,nitems,false);
    }
    *pnitems=nitems;
    return true;
}

#ifdef LSPC_ORDER_CHECK
/* the check build (lane B 17): each sprite's items as its list gives them against a stable sort of the items by n
 * (the build's order before the lists) */
#include <stdio.h>
static uint16_t ock_order[MAX_ITEMS],ock_count[513];static uint64_t ock_items,ock_sprites,ock_builds;
static void order_ref(int nitems) {
    memset(ock_count,0,sizeof ock_count);
    for (int i=0;i<nitems;i++) ock_count[(items[i].n&0x1ff)+1]++;
    for (int n=0;n<512;n++) ock_count[n+1]+=ock_count[n];
    static uint16_t c[513];memcpy(c,ock_count,sizeof c);
    for (int i=0;i<nitems;i++) ock_order[c[items[i].n&0x1ff]++]=(uint16_t)i;
    for (int n=0;n<512;n++) if ((item_count[n]!=0)!=(ock_count[n+1]!=ock_count[n])) {fprintf(stderr,"lspc: sprite %d's list head differs\n",n);abort();}
    ock_builds++;
}
static void order_chk(int n,int h) {
    int k=ock_count[n],k1=ock_count[n+1];
    for (int i=h;i;i=item_order[i-1],k++) if (k>=k1 || ock_order[k]!=i-1) {fprintf(stderr,"lspc: sprite %d's items differ in order\n",n);abort();}
    if (k!=k1) {fprintf(stderr,"lspc: sprite %d's list is short\n",n);abort();}
    ock_items+=(uint64_t)(k1-ock_count[n]);ock_sprites++;
}
__attribute__((destructor)) static void order_pr(void) {fprintf(stderr,"LSPC ORDER builds %llu sprites %llu items %llu: all in order\n",(unsigned long long)ock_builds,(unsigned long long)ock_sprites,(unsigned long long)ock_items);}
#endif
/* The picture whose VRAM and mode no write changes while it is drawn (no VRAM or mode entry in its log: the logic
 * without time, docs/P1_SIN_MAQUINA.md, writes everything before the first line), sprite 0 not chained: sprite_items'
 * and build_sprites' result in one pass over the act list, each entry's stretches of lines drawn as they are found, with
 * no items, lists by sprite or cuts in between. The same stretches (chain_items, new_item_e), given in the same order:
 * sprite 0's and the trailing entry's items first (the lists by sprite went from 0 up, an entry's in the order it made
 * them), then each entry's own; the trailing entry's runs last. -1: a sink stopped; 0: not taken, nothing changed */
#ifndef N64
int lspc_no_direct;   /* (host checks: the general path for the same picture) */
#endif
#if defined LSPC_FUSED && defined N64 && !defined LSPC_FUSED_CHECK
#define DIRECT_RECS 1
#endif
#ifdef DIRECT_RECS
/* the tiles of m (tiles_of) of sprite n as records (rdp_lspc_job's); the next record's place, NULL: the cache is full */
static inline __attribute__((always_inline)) uint64_t *rec_tiles(uint64_t *c,const uint16_t *scb1,uint32_t m,bool aa,uint32_t aac,uint32_t code_mask,uint32_t *lb,uint32_t *la) {
    const uint64_t *const c0=c;
    uint32_t k=0;
    if (!(m&0xffffu)) {m>>=16;k=16;}
    if (!(m&0xffu)) {m>>=8;k+=8;}
    const uint32_t __attribute__((may_alias)) *q=(const uint32_t __attribute__((may_alias)) *)__builtin_assume_aligned(scb1,4)+k;
    for (;m;m>>=1,k++,q++) {
        if (!(m&1)) continue;
        const uint32_t w=*q,attr=w&0xffffu;
        uint32_t code=(attr<<12&0xf0000u)|w>>16;
        if (aa && (attr&0xc)) code=attr&8?(code&~7u)|(aac&7u):(code&~3u)|(aac&3u);
        code&=code_mask;
        const uint32_t addr=rdp_tile_addr(code,lb,la);
        if (!addr) return NULL;
        *c++=(uint64_t)(0xA0000000u|k<<24|addr)<<32|((attr&1)<<31|(attr&2)<<29|code|(uint32_t)rdp_rpal((int)(attr>>8))<<20);
    }
    while ((c-c0)&3) *c++=0x80000000ull<<32;
    return c;
}
#endif
/* Rasters (turfmast's IRQ2, docs/TURFMAST_NATIVO.md): a picture whose log only has writes of SCB4 and SCB3 (the
 * sticky bit left as it was), each moving or cutting a whole chain by its head. The chains written are followed line by
 * line (rst_scan: MAME parses a line's list at its start and draws it at the next line's, so a line's own writes count
 * for its drawing and not for its list), equal lines joined into stretches; direct_sprites draws each of their sprites as
 * its tiles once and one job a stretch (the RSP keeps a sprite's tiles from job to job: rsp_rects.S TTAB,
 * lspc_jobs_run's table), and every other sprite as in a picture without writes. Only with 96 sprites or fewer on
 * every line, sprite 0 not written and no more than 0x20 rows (or full size): else the general path */
#define RST_CHAINS 4
typedef struct {uint8_t s0,s1;int16_t x,y;uint8_t rows;} rst_t;   /* lines s0..s1-1: the head's position and rows */
static struct {int16_t h,e;uint16_t yc,xc,pyc;bool full;int n;rst_t r[END_LINE-LSPC_FIRST_LINE];} rst[RST_CHAINS];
static int nrst;
uint32_t lspc_rst_stat[2];   /* pictures with writes taken here; not taken */
__attribute__((noinline)) static bool rst_scan(const uint16_t *v,const lspc_write_t *w,int nw,int wi) {
    nrst=0;
    int i;
    for (i=wi;i<nw && w[i].line<END_LINE;i++) {   /* the chains written, by their heads */
        if (w[i].kind!=LSPC_W_VRAM) {if (w[i].kind==LSPC_W_MODE) return false;continue;}
        const unsigned a=w[i].addr;unsigned n=a&0x1ff;
        if (a<0x8200 || a>=0x8600 || !n || n>=MAX_SPRITES_PER_SCREEN) return false;
        if (a<0x8400 && ((w[i].data^w[i].old)&0x40)) return false;
        int k=0;
        while (k<nrst && !((int)n>=rst[k].h && (int)n<rst[k].e)) k++;
        if (k<nrst) continue;
        if (nrst==RST_CHAINS) return false;
        while (n && (v[0x8200|n]&0x40)) n--;
        int e=(int)(a&0x1ff)+1;
        while (e<MAX_SPRITES_PER_SCREEN && (v[0x8200|e]&0x40)) e++;
        if (!n) return false;
        for (k=nrst++;k && rst[k-1].h>(int)n;k--) rst[k]=rst[k-1];   /* (in sprite order) */
        rst[k].h=(int16_t)n;rst[k].e=(int16_t)e;rst[k].yc=rst[k].pyc=v[0x8200|n];rst[k].xc=v[0x8400|n];rst[k].n=0;
        rst[k].full=(v[0x8000|n]&0xff)==0xff;
        if ((rst[k].yc&0x3f)>0x20 && !rst[k].full) return false;
    }
    if (!nrst) return false;
    /* the lists' lengths without those chains (items_pre's counts), then line by line with them */
    tclear(ondiff,0,sizeof ondiff);
    int c=0;
    for (int a=0,k=0;a<nact;a++) {
        const int n=act_n[a],rows=act_rows[a];
        while (k<nrst && n>=rst[k].e) k++;
        if (k<nrst && n>=rst[k].h) continue;
        if (rows>=0x20) {c++;continue;}
        int s0=act_y[a]&0x1ff,e=s0+rows*0x10;
        ondiff[s0]++;
        if (e<=0x200) ondiff[e]--; else {ondiff[0]++;ondiff[e-0x200]--;}
    }
    const bool z_on=nact && act_n[0]==0;
    const int z_y=z_on?act_y[0]&0x1ff:0,z_len=z_on?act_rows[0]*0x10:0;
    int nx=0;
    for (int l=0;l<LSPC_FIRST_LINE;l++) c+=ondiff[l];
    i=wi;
    for (int l=LSPC_FIRST_LINE;l<END_LINE;l++) {
        c+=ondiff[l];
        for (;i<nw && w[i].line<=l;i++) {
            if (w[i].kind!=LSPC_W_VRAM) continue;
            const unsigned a=w[i].addr;
            for (int k=0;k<nrst;k++) if ((int)(a&0x1ff)==rst[k].h) {
                if (a>=0x8400) rst[k].xc=w[i].data;
                else {if ((w[i].data&0x3f)>0x20 && !rst[k].full) return false;rst[k].yc=w[i].data;}
            }
        }
        int cl=c;
        for (int k=0;k<nrst;k++) {
            const unsigned pr=rst[k].pyc&0x3f;
            const bool on=pr && (pr>=0x20 || ((l-(0x200-(rst[k].pyc>>7)))&0x1ff)<(int)pr*0x10);
            rst[k].pyc=rst[k].yc;
            if (!on) continue;
            cl+=rst[k].e-rst[k].h;
            const int x=rst[k].xc>>7,y=0x200-(rst[k].yc>>7);int rows=rst[k].yc&0x3f;if (rows>0x20) rows=0x20;   /* (full size: direct_sprites) */
            rst_t *u=&rst[k].r[rst[k].n-1];
            if (rst[k].n && u->s1==l && u->x==x && u->y==y && u->rows==rows) {u->s1=(uint8_t)(l+1);continue;}
            u[1]=(rst_t){(uint8_t)l,(uint8_t)(l+1),(int16_t)x,(int16_t)y,(uint8_t)rows};rst[k].n++;
        }
        if (cl>=MAX_SPRITES_PER_LINE) {if (cl>MAX_SPRITES_PER_LINE) return false;continue;}
        const bool z=z_on && (act_rows[0]>=0x20 || ((l-z_y)&0x1ff)<z_len);
        if (cl==1 && z) continue;
        if (nx && xr1[nx-1]==l-LSPC_FIRST_LINE) xr1[nx-1]++;
        else {xr0[nx]=(uint8_t)(l-LSPC_FIRST_LINE);xr1[nx]=(uint8_t)(l-LSPC_FIRST_LINE+1);nx++;}
    }
    pre_items&=(uint8_t)~1u;   /* (ondiff and xr0/xr1 are this picture's) */
    pre_nx=nx;drop0=drop1=0;
    return true;
}
/* the sprites of chain k; false: a sink stopped */
__attribute__((noinline)) static bool rst_chain(const lspc_state_t *st,int k,const uint8_t *zoomy,uint32_t code_mask) {
    const uint16_t *v=st->vram;
    const int h=rst[k].h,e=rst[k].e,nr=rst[k].n;
    const rst_t *const r=rst[k].r;
    const int w0=lspc_win[0]>LSPC_FIRST_LINE?lspc_win[0]:LSPC_FIRST_LINE,w1=lspc_win[1]<END_LINE?lspc_win[1]:END_LINE;
    const int zoom_y=v[0x8000|h]&0xff;
#ifdef DIRECT_RECS
    const bool rec=job_sink==rdp_lspc_job && w0==LSPC_FIRST_LINE && w1==END_LINE;
    uint32_t lb=~0u,la=0;
    const uint64_t c2=(uint64_t)(rdp_zoomy_addr+((uint32_t)zoom_y<<8))<<32|(rdp_zrun_addr+((uint32_t)zoom_y<<9));
#endif
    int dx=0;
    for (int n=h;n<e;n++) {
        const int zx=(v[0x8000|n]>>8)&0x0f;
        const int over=0x200-zx-1;   /* (lspc_run_visible) */
        const int r0=nruns;
        for (int g=0,g1;g<nr;g=g1) {   /* stretches with the same y and rows: one set of tiles */
            const int y=r[g].y,rows=r[g].rows,lim=rows==0 || rows>=0x20?0x200:rows*0x10;
            int lo=END_LINE,hi=0,nv=0;
            for (g1=g;g1<nr && r[g1].y==y && r[g1].rows==rows;g1++) {
                const int x=(r[g1].x+dx)&0x1ff;
                if (x>=LSPC_SCREEN_W && x<=over) continue;
                int a=r[g1].s0,b=r[g1].s1;
                if (a<w0) a=w0;
                if (b>w1) b=w1;
                if (a>=b) continue;
                nv++;
                if (a<lo) lo=a;
                hi=b;
            }
            if (!nv) continue;
            /* (the tiles of the lines from the first stretch on the screen to the last: those between them too) */
            const uint32_t m=tiles_of(zoomy+(zoom_y<<8),zpres[zoom_y],false,(lo-y)&0x1ff,hi-lo,lim);
            if (!m) continue;
#ifdef DIRECT_RECS
            if (rec) {
                if (rdp_nrec+9+nv>RDP_REC_CAP_JOBS) return false;
                uint64_t *const c0=rdp_recs+4*rdp_nrec;
                uint64_t *c=rec_tiles(c0,v+(n<<6),m,!st->aa_disabled,st->aa_counter,code_mask,&lb,&la);
                if (!c) return false;
                const uint64_t w0_=(uint64_t)(0xC0010000u|(uint32_t)n)<<32|(uint16_t)y,w1_=(uint32_t)zx<<24|(uint32_t)zoom_y<<16|(uint32_t)lim;
                for (int i=g;i<g1;i++) {
                    const uint32_t x=(uint32_t)(r[i].x+dx)&0x1ff;
                    if (x>=LSPC_SCREEN_W && x<=(uint32_t)over) continue;
                    c[0]=w0_|x<<16;c[1]=(uint64_t)((uint32_t)r[i].s0<<16|r[i].s1)<<32|w1_;c[2]=c2;
                    c+=4;
                }
                rdp_nrec+=(int)(c-c0)/4;
                continue;
            }
#endif
            bool first=true;
            for (int i=g;i<g1;i++) {
                const int x=(r[i].x+dx)&0x1ff;
                if (x>=LSPC_SCREEN_W && x<=over) continue;
                int a=r[i].s0,b=r[i].s1;
                if (a<w0) a=w0;
                if (b>w1) b=w1;
                if (a>=b) continue;
                item_t it={0,0,(int16_t)x,(int16_t)y,(uint16_t)n,(uint8_t)zx,(uint8_t)zoom_y,(uint8_t)rows,(uint8_t)st->aa_disabled};
                if (!job_sink) {
                    if (!item_lines(st,&it,a,b,zoomy,code_mask)) return false;
                    continue;
                }
                /* the tiles with the first job, the others only their lines */
                job.n=(uint16_t)n;job.x=(int16_t)x;job.y=(int16_t)y;job.s0=(int16_t)a;job.s1=(int16_t)b;
                job.zx=(uint8_t)zx;job.zoom_y=(uint8_t)zoom_y;job.rows=(uint8_t)rows;job.visible=true;job.ntiles=0;
                if (first) {
                    uint32_t mm=m;const uint16_t *scb1=v+(n<<6);
                    for (int tile=0;mm;tile++,mm>>=1) if (mm&1) {
                        const uint16_t attr=scb1[(tile<<1)+1];
                        const uint32_t code=tile_code_aa(st,st->aa_disabled,attr,(((uint32_t)attr<<12)&0xf0000)|scb1[tile<<1],code_mask);
                        job.tile[job.ntiles++]=(lspc_tile_t){(uint32_t)(attr&1)<<31|(uint32_t)(attr&2)<<29|code,(uint8_t)tile,(uint8_t)(attr>>8),(uint8_t)(attr&1),(uint8_t)((attr&2)?0x0f:0)};
                    }
                    first=false;
                }
                if (!job_sink(sink_ctx,&job)) return false;
            }
        }
        if (nruns>r0 && !out_runs(&runs[r0],nruns-r0)) return false;
        nruns=r0;
        dx+=zx+1;
    }
    return true;
}
/* rst: the picture's log is rst_scan's */
LSPC_HOT static int direct_sprites(lspc_state_t *st,const uint8_t *zoomy,uint32_t code_mask,bool raster) {
    const uint16_t *v=st->vram;
    int extra,nx;
    if (v[0x8200]&0x40) return 0;
#ifndef N64
    if (lspc_no_direct) return 0;
#elif defined KOF_NO_DIRECT
    return 0;
#endif
    if (raster) {extra=0;nx=pre_nx;}
    else if (pre_ok && (pre_items&1)) {extra=pre_extra;nx=pre_nx;}
    else {
        extra=items_pre(&nx);
        if (pre_ok) {pre_items|=1;pre_extra=extra;pre_nx=nx;}
    }
    (void)extra;
    int rk=0;const int rn=raster?nrst:0;int rh=rn?rst[0].h:0x7fff;
    const int w0=lspc_win[0]>LSPC_FIRST_LINE?lspc_win[0]:LSPC_FIRST_LINE,w1=lspc_win[1]<END_LINE?lspc_win[1]:END_LINE;
    const bool full=w0==LSPC_FIRST_LINE && w1==END_LINE;
    fix_snapped=true;
    int x=0,zoom_x=0,y=0,zoom_y=0,rows=0,a=0,extra1;
#ifdef DIRECT_RECS
    const bool rec=job_sink==rdp_lspc_job,id=zrun_ready[0xff]==2;
    const uint32_t aac=st->aa_counter;const bool aa=!cur_aad;
    uint32_t lb=~0u,la=0;
#endif
    /* sprite 0: its items and the trailing entry's, their runs as build_sprites gives them */
    {   int nitems=0;
        if (nact && act_n[0]==0) {
            uint16_t yc=v[0x8200],zc=v[0x8000];
            y=0x200-(yc>>7);x=v[0x8400]>>7;zoom_y=zc&0xff;zoom_x=(zc>>8)&0x0f;rows=yc&0x3f;
            if (!(x>=0x140 && x<=0x1f0)) {
                if (rows>=0x20) nitems=new_item_e(nitems,LSPC_FIRST_LINE,END_LINE,LSPC_FIRST_LINE,x,y,0,zoom_x,zoom_y,rows,0);
                else {
                    int s0=y&0x1ff,e=s0+rows*0x10;
                    if (e>0x200) nitems=new_item_e(nitems,0,e-0x200,LSPC_FIRST_LINE,x,y,0,zoom_x,zoom_y,rows,0);
                    nitems=new_item_e(nitems,s0,e,LSPC_FIRST_LINE,x,y,0,zoom_x,zoom_y,rows,0);
                }
            }
            a=1;
        }
        nitems=extra_items(v,nx,LSPC_FIRST_LINE,nitems,true);
        item_count[0]=0;
        for (int i=0;i<nitems;i++) if (!item_lines(st,&items[i],items[i].l0+LSPC_FIRST_LINE,items[i].l1+LSPC_FIRST_LINE,zoomy,code_mask)) return -1;
        for (int r=0;r<nruns;r++) if (runs[r].slot!=EXTRA_SLOT && !out_runs(&runs[r],1)) return -1;
        extra1=nruns;
    }
    item_t it;
    it.aad=cur_aad;
    for (;a<nact;a++) {
        const unsigned n=act_n[a];
        if ((int)n>=rh) {   /* a chain the log moves, in its place (its head may have no rows at the picture's start) */
            const int e=rst[rk].e;
            if (!rst_chain(st,rk,zoomy,code_mask)) return -1;
            rh=++rk<rn?rst[rk].h:0x7fff;
            while (a<nact && act_n[a]<e) a++;
            a--;continue;
        }
        const uint16_t yc=v[0x8200|n],zc=v[0x8000|n];
        if (yc&0x40) {x=(x+zoom_x+1)&0x1ff;zoom_x=(zc>>8)&0x0f;}
        else {y=0x200-(yc>>7);x=v[0x8400|n]>>7;zoom_y=zc&0xff;zoom_x=(zc>>8)&0x0f;rows=draw_rows(yc,zoom_y);}
        if (x>=0x140 && x<=0x1f0) continue;
        /* up to two pieces (the wrap-around at 0x200), each cut to the window */
        int pa[2],pb[2],np=1;
        if (rows>=0x20) {pa[0]=w0;pb[0]=w1;}
        else {
            pa[0]=y&0x1ff;pb[0]=pa[0]+rows*0x10;
            if (pb[0]>0x200) {pa[1]=pa[0];pb[1]=pb[0];pb[0]-=0x200;pa[0]=0;np=2;}
        }
        const bool asjob=job_sink && rows<=0x20;
        const int r0=nruns;
        bool made=false;
        for (int p=0;p<np;p++) {
            int s=pa[p],b=pb[p];
            if (s<w0) s=w0;
            if (b>w1) b=w1;
            while (s<b) {
                int t=b;
                if (b>drop0 && s<drop1) {   /* (new_item_e's stretches) */
                    while (s<b && dropped(a,s)) s=drop_up(s);
                    if (s>=b) break;
                    t=s;
                    if (t<drop0) t=drop0<b?drop0:b;
                    while (t<b && t<drop1 && !dropped(a,t)) t=drop_dn(t);
                    if (t>=drop1 || t>b) t=b;
                }
#ifdef DIRECT_RECS
                if (asjob && rec && rdp_nrec<=RDP_REC_CAP_JOBS-9) {
                    if (x>=LSPC_SCREEN_W && x+zoom_x+1<=0x200) {s=t;continue;}   /* (off the screen: no record) */
                    uint64_t *const c0=rdp_recs+4*rdp_nrec;
                    uint64_t *c=rec_tiles(c0,v+(n<<6),tiles_of(zoomy+(zoom_y<<8),zpres[zoom_y],id && zoom_y==0xff,(s-y)&0x1ff,t-s,rows>=0x20?0x200:rows*0x10),aa,aac,code_mask,&lb,&la);
                    if (!c) return -1;
                    c[0]=(uint64_t)(0xC0010000u|n)<<32|((uint32_t)x<<16|(uint16_t)y);
                    c[1]=(uint64_t)((uint32_t)s<<16|(uint32_t)t)<<32|((uint32_t)zoom_x<<24|(uint32_t)zoom_y<<16|(uint32_t)(rows>=0x20?0x200:rows*0x10));
                    c[2]=(uint64_t)(rdp_zoomy_addr+((uint32_t)zoom_y<<8))<<32|(rdp_zrun_addr+((uint32_t)zoom_y<<9));
                    rdp_nrec+=(int)(c-c0)/4+1;
                    s=t;continue;
                }
#endif
                it.x=(int16_t)x;it.y=(int16_t)y;it.n=(uint16_t)n;it.zx=(uint8_t)zoom_x;it.zoom_y=(uint8_t)zoom_y;it.rows=(uint8_t)rows;
                if (!(asjob?item_job(st,&it,s,t,zoomy,code_mask):item_lines(st,&it,s,t,zoomy,code_mask))) return -1;
                made=true;
                p1_feed_poll();   /* (src/native/feed_poll.h: a frame drawn by the CPU can take 160 ms, the boot's) */
                s=t;
            }
        }
        if (made) {if (nruns>r0 && !out_runs(&runs[r0],nruns-r0)) return -1;nruns=r0;}
    }
    for (;rk<rn;rk++) if (!rst_chain(st,rk,zoomy,code_mask)) return -1;
    if (job_sink && !job_sink(sink_ctx,NULL)) return -1;
    for (int r=0;r<extra1;r++) if (runs[r].slot==EXTRA_SLOT && !out_runs(&runs[r],1)) return -1;
    return 1;
}

/* check: the path not forced, so a write to SCB3 or to the mode in the picture (the lists or the auto-animation
 * change in it) sends the frame to the line path (0, nothing changed), found on the same pass as the counts */
LSPC_HOT static int build_sprites(lspc_state_t *st,const lspc_write_t *w,int nw,int wi,const uint8_t *zoomy,uint32_t code_mask,bool check) {
    uint16_t *v=st->vram;
    if (nw>MAX_SPAN_WRITES) return 0;
    { bool same=pre_ok;   /* (SCB3 against the kept copy: by 32-bit words, as NEO.vram is 4-byte aligned) */
      if (same && !((uintptr_t)(v+0x8200)&3)) {
          typedef uint32_t __attribute__((may_alias)) u32a_t;
          const u32a_t *a=(const u32a_t *)(v+0x8200),*b=(const u32a_t *)pre_scb3;
          for (int i=0;i<0x200/2;i++) if (a[i]!=b[i]) {same=false;break;}
      } else if (same) same=!memcmp(v+0x8200,pre_scb3,sizeof pre_scb3);
      if (!same) {parse_scb3(v);memcpy(pre_scb3,v+0x8200,sizeof pre_scb3);pre_ok=true;pre_items=0;}
#ifdef LSPC_PRE_CHECK
      else pre_check_act(v);
#endif
    }
    npw=nfw=nsw=now_=pwi=0;
    cur_aad=st->aa_disabled;
    /* stop: SCB3 or the mode written in the picture (check only). The lists change at the line after an SCB3
     * write (its draw already reads the new words), the mode at the draw of its line: those writes go into pw
     * (the mode's as address MODE_ADDR) and cut the spans there, and the lists are parsed again after them */
    bool stop=false;
    if (st->wcount_ok) {   /* (counted on nhw's pass over the log) */
        if (check && st->wcount_stop) stop=true;
        else {npw=st->wcount[0];nfw=st->wcount[1];nsw=st->wcount[2];now_=st->wcount[3];}
    }
    if (!st->wcount_ok || stop)
    for (int i=wi;i<nw && w[i].line<END_LINE;i++) {
        if (w[i].kind!=LSPC_W_VRAM) {if (check && w[i].kind==LSPC_W_MODE) {stop=true;npw++;}continue;}
        uint16_t a=w[i].addr;
        if (a<0x7000) nsw++;
        else if (a<0x7500) nfw++;
        else if ((a>=0x8000 && a<0x8200) || (a>=0x8400 && a<0x8600)) npw++;
        else if (check && a>=0x8200 && a<0x8400) {stop=true;npw++;}
        else now_++;
    }
    if (!stop && !(npw|nfw|nsw|now_)) {
        PT(2);
        int r=direct_sprites(st,zoomy,code_mask,false);
        if (r) {PT(5);return r;}
    }
    else if (check && !nsw && !nfw && !now_ && lspc_win[0]<=LSPC_FIRST_LINE && lspc_win[1]>=END_LINE
#ifndef N64
             && !lspc_no_direct
#endif
             && !(v[0x8200]&0x40)) {
        const bool ok=rst_scan(v,w,nw,wi);
        lspc_rst_stat[!ok]++;
        PT(2);
        if (ok) {
            int r=direct_sprites(st,zoomy,code_mask,true);
            for (int i=wi;i<nw && w[i].line<END_LINE;i++) if (w[i].kind==LSPC_W_VRAM) v[w[i].addr]=w[i].data;
            PT(5);
            return r;
        }
    }
    if (st->wcount_ok && st->wsplit && !stop) {   /* sorted out on nhw's pass (lspc.h) */
        pw=vw_pool;fw=vw_pool+LSPC_WPOOL/2-nfw;ow=vw_pool+LSPC_WPOOL/2;sw=vw_pool+LSPC_WPOOL-nsw;
#ifdef N64
        /* the check build (lspc_check_wsplit): the lists against the log, as the loop below sorts them out */
        if (lspc_check_wsplit) {
        int k[4]={0,0,0,0};
        for (int i=wi;i<nw && w[i].line<END_LINE;i++) {
            if (w[i].kind!=LSPC_W_VRAM) continue;
            uint16_t a=w[i].addr;
            int c=a<0x7000?2:a<0x7500?1:((a>=0x8000 && a<0x8200) || (a>=0x8400 && a<0x8600))?0:3;
            const vw_t *e=(c==0?pw:c==1?fw:c==2?sw:ow)+k[c]++;
            assertf(e->line==w[i].line && e->addr==a && e->data==w[i].data,"lspc: nhw's write lists differ from the log at %d",i);
        }
        assertf(k[0]==npw && k[1]==nfw && k[2]==nsw && k[3]==now_,"lspc: nhw's write counts differ");
        lspc_wsplit_checked++;
        }
#endif
    } else {
    if (npw+nfw+nsw+now_>MAX_SPAN_WRITES) return 0;
    pw=vw_pool;fw=pw+npw;sw=fw+nfw;ow=sw+nsw;
    npw=nfw=nsw=now_=0;
    for (int i=wi;i<nw && w[i].line<END_LINE;i++) {
        if (w[i].kind!=LSPC_W_VRAM) {
            if (stop && w[i].kind==LSPC_W_MODE) pw[npw++]=(vw_t){w[i].line,MODE_ADDR,w[i].data};
            continue;
        }
        vw_t e={w[i].line,w[i].addr,w[i].data};
        if (e.addr<0x7000) sw[nsw++]=e;
        else if (e.addr<0x7500) fw[nfw++]=e;
        else if ((e.addr>=0x8000 && e.addr<0x8200) || (e.addr>=0x8400 && e.addr<0x8600) || (stop && e.addr>=0x8200 && e.addr<0x8400)) pw[npw++]=e;
        else ow[now_++]=e;
    }
    }
    static LSPC_DATA uint8_t cut[END_LINE+1];
    tclear(cut,0,sizeof cut);
    for (int l=LSPC_FIRST_LINE;l<END_LINE;l++) cut[l]=edge[l>>3]>>(l&7)&1;
    for (int i=0;i<npw;i++) {
        cut[pw[i].line]=1;
        if (stop && pw[i].addr-0x8200u<0x200u && pw[i].line+1<END_LINE) cut[pw[i].line+1]=1;
    }
    cut[END_LINE]=1;
    int spans=0;
    for (int l=LSPC_FIRST_LINE;l<END_LINE;l++) spans+=cut[l] || l==LSPC_FIRST_LINE;
    lspc_stat[1]=(uint32_t)(spans*(MAX_SPRITES_PER_LINE+1));
    /* (with stop, the spans are only known as the lists are parsed again: checked a span at a time) */
    if (!stop && spans*(MAX_SPRITES_PER_LINE+1)>MAX_ITEMS) return 0;
    if (stop) memcpy(scb_save,v+0x8000,sizeof scb_save);
    fix_snapped=true;
    tclear(whead,0xff,sizeof whead);tclear(last_item,0xff,sizeof last_item);   /* -1 */
    if (item_count[512]) tclear(item_count,0,sizeof item_count);   /* (heads left by an early return) */
    item_count[512]=1;
    int nitems=0;
    PT(2);
    bool reparse=false;
    if (stop || !sprite_items(v,&nitems))
    for (int l0=LSPC_FIRST_LINE,l1;l0<END_LINE;l0=l1) {
        if (stop) {
            if (nitems+MAX_SPRITES_PER_LINE+1>MAX_ITEMS) {   /* nothing changed: back to the line path */
                memcpy(v+0x8000,scb_save,sizeof scb_save);
                fix_snapped=false;
                return 0;
            }
            if (reparse) {   /* SCB3 written on the line before: parse_sprites sees it from this line on */
                parse_scb3(v);reparse=false;
                for (int l=l0+1;l<END_LINE;l++) cut[l]|=edge[l>>3]>>(l&7)&1;
                parse_list(l0);
            }
            else if (l0==LSPC_FIRST_LINE || (edge[l0>>3]>>(l0&7)&1)) parse_list(l0);
            for (l1=l0+1;!cut[l1];l1++) {}
            reparse=take_writes_stop(v,l0);
        } else {
        for (l1=l0+1;!cut[l1];l1++) {}
        if (l0==LSPC_FIRST_LINE || (edge[l0>>3]>>(l0&7)&1)) parse_list(l0);
        take_writes(v,l0);
        }
        int max_index=list_max_index();
        int y=0,x=0,rows=0,zoom_y=0,zoom_x=0;
        for (int idx=0;idx<=max_index;idx++) {
            uint16_t n=list[idx]&0x1ff;
            uint16_t yc=v[0x8200|n],zc=v[0x8000|n];
            if (yc&0x40) {x=(x+zoom_x+1)&0x1ff;zoom_x=(zc>>8)&0x0f;}
            else {y=0x200-(yc>>7);x=v[0x8400|n]>>7;zoom_y=zc&0xff;zoom_x=(zc>>8)&0x0f;rows=draw_rows(yc,zoom_y);}
            if (x>=0x140 && x<=0x1f0) continue;
            uint16_t slot=idx<count?n:EXTRA_SLOT,in=idx<count?n:EXTRA_ITEM;
            int k=last_item[slot];
            if (k>=0) {
                item_t *it=&items[k];
                if (it->l1==l0-LSPC_FIRST_LINE && it->n==in && it->x==x && it->y==y && it->zx==zoom_x && it->zoom_y==zoom_y && it->rows==rows && it->aad==cur_aad) {
                    it->l1=(uint8_t)(l1-LSPC_FIRST_LINE);continue;
                }
            }
            items[nitems]=(item_t){(uint8_t)(l0-LSPC_FIRST_LINE),(uint8_t)(l1-LSPC_FIRST_LINE),(int16_t)x,(int16_t)y,in,(uint8_t)zoom_x,(uint8_t)zoom_y,(uint8_t)rows,cur_aad};
            item_link(nitems,in);
            last_item[slot]=(int16_t)nitems++;
        }
    }
    if (stop) {take_writes_stop(v,END_LINE);st->aa_disabled=cur_aad;}
    else take_writes(v,END_LINE);
    for (int i=0;i<now_;i++) v[ow[i].addr]=ow[i].data;   /* the fix map's: fix_emit_rows */
    PT(4);
#ifdef LSPC_ORDER_CHECK
    order_ref(nitems);
#endif
    /* the SCB1 writes: a sprite without items has them applied now (nothing reads its SCB1 in the picture), the
     * others are kept in order for their sprite (whead, wnext), which applies them as their lines come */
    for (int i=0;i<nsw;i++) {
        unsigned a=sw[i].addr,n=(a>>6)&511;
        if (!item_count[n]) {v[a]=sw[i].data;continue;}
        wnext[i]=-1;
        if (whead[n]<0) whead[n]=(int16_t)i; else wnext[wtail[n]]=(int16_t)i;
        wtail[n]=(int16_t)i;
    }
    /* each sprite's items a stretch at a time, between the lines of its SCB1 writes */
    int extra1=0;
    for (unsigned n=0;n<512;n++) {
        int h=item_count[n],r0=nruns;
        int wc=whead[n];
        if (!h) continue;   /* (its SCB1 writes are applied) */
        item_count[n]=0;
        int first=LSPC_FIRST_LINE,last=LSPC_FIRST_LINE;
        bool asjob=job_sink && n;   /* as jobs: a sprite other than 0 with fewer than 0x21 rows (lspc_job_t) */
        /* its list turned around (item order), the bounds on the way */
        {int prev=0;
         for (int i=h;i;) {
             int nx=item_order[i-1];item_order[i-1]=(uint16_t)prev;prev=i;
             const item_t *it=&items[i-1];
             int e=it->l1+LSPC_FIRST_LINE;if (e>last) last=e;
             if (it->rows>0x20) asjob=false;
             i=nx;
         }
         h=prev;}
#ifdef LSPC_ORDER_CHECK
        order_chk(n,h);
#endif
        for (int s=first;s<last;) {
            for (;wc>=0 && sw[wc].line<=s;wc=wnext[wc]) v[sw[wc].addr]=sw[wc].data;
            int e=last;
            if (wc>=0 && sw[wc].line<e) e=sw[wc].line;
            for (int i=h;i;i=item_order[i-1]) {
                const item_t *it=&items[i-1];
                int a=it->l0+LSPC_FIRST_LINE,b=it->l1+LSPC_FIRST_LINE;
                if (a<s) a=s;
                if (b>e) b=e;
                if (a<lspc_win[0]) a=lspc_win[0];
                if (b>lspc_win[1]) b=lspc_win[1];
#ifdef KOF_REUSE_STAT
                if (a<b) rs_call(st,it,a,b,v,code_mask,asjob);
#endif
                if (a<b && !(asjob?item_job(st,it,a,b,zoomy,code_mask):item_lines(st,it,a,b,zoomy,code_mask))) return -1;
            }
            s=e;
        }
#ifdef KOF_LIVE_STAT
        {bool simple=whead[n]<0;
         for (int i=h;i && simple;i=item_order[i-1]) {const item_t *it=&items[i-1];
             if (it->zoom_y!=0xff || it->zx!=15 || it->rows==0 || it->rows>0x20) simple=false;}
         lspc_simple[simple?0:1]+=(uint32_t)(nruns-r0);lspc_simple[simple?2:3]++;}
#endif
        for (;wc>=0;wc=wnext[wc]) v[sw[wc].addr]=sw[wc].data;
        /* this sprite's runs are done: they go out now, in the order they were opened (the trailing entries'
         * ones, all sprite 0's, after every sprite) */
        if (n) {if (nruns>r0 && !out_runs(&runs[r0],nruns-r0)) return -1;}
        else for (int r=r0;r<nruns;r++) if (runs[r].slot!=EXTRA_SLOT && !out_runs(&runs[r],1)) return -1;
        /* their room is used again by the next sprite (it stays in the data cache); sprite 0's runs stay, its
         * trailing entries' runs among them */
        if (n==0) extra1=nruns; else nruns=r0;
    }
    item_count[512]=0;   /* (every head back to 0) */
    if (job_sink && !job_sink(sink_ctx,NULL)) return -1;
    for (int r=0;r<extra1;r++) if (runs[r].slot==EXTRA_SLOT && !out_runs(&runs[r],1)) return -1;
    PT(5);
#ifdef KOF_REUSE_STAT
    lspc_rs[0]++;
#endif
    return 1;
}

/* a fix cell's run: column c, scanlines line0..line1 (its row at line0: line0 & 7) */
static inline void fixrun(run_t *u,int c,int line0,int line1,uint8_t pal,uint32_t code) {
    *u=(run_t){code,(int16_t)line0,(int16_t)line1,(int16_t)(c*8),0,(int8_t)(line0&7),1,0,pal,0,1};
}

/* The fix layer's rows as last drawn (in the heap, lspc_init: the statics' layout stays as it is): for each row
 * drawn with no fix map write after its first line, its 40 map words and its runs as they went to the sink. A row
 * is the same runs again when its words and the blank-tile table are the same (fix_emit_rows reads nothing else),
 * so they go out again as they are, in the same calls, without building them cell by cell.
 * live: the last build changed no fix map word during its picture, so every row's words are its final map; a
 * state that follows it (lspc_state_t.follows) and changed nothing before its first line has them all. */
typedef struct {
    const uint8_t *blank;
    bool live,prev_live,follows;   /* prev_live: live as the build started; follows: see lspc_build_path */
    uint8_t rok[FIX_ROWS],nrow[FIX_ROWS];
    uint16_t row[FIX_ROWS][40];
    run_t runs[FIX_ROWS][40];
} fixc_t;
static fixc_t *fixc;
/* a fix map write of the picture applied, its row pair marked in *carry when it changes the word */
static inline void fix_apply(uint16_t *v,const vw_t *e,unsigned *carry) {
    if (v[e->addr]!=e->data) {v[e->addr]=e->data;*carry|=1u<<((e->addr>>1)&15);}
}
/* changed_rows: bit k for fix map rows 2k and 2k+1 that may differ from the cache's (lspc_state_t.fix_dirty), ~0 when not
 * known; *carry: the row pairs this picture's writes changed (lspc_state_t.fix_dirty for the next build) */
static bool fix_emit_rows(uint16_t *v,const uint8_t *fix_blank,unsigned changed_rows,unsigned *carry) {
    run_t frun[40] __attribute__((uninitialized));   /* a row's runs, given to the sink 40 at most at a time (kept small for the data cache) */
    uint16_t snap[8][40] __attribute__((uninitialized));
    uint8_t sline[8] __attribute__((uninitialized));
    const int r0=LSPC_FIRST_LINE>>3;
    /* fix map writes that all leave the word as it is (the game rewrites its HUD every frame) change nothing the
     * rows read: as if there were none (the snapshots of such a row would all be equal and give the same runs,
     * in the same calls) */
    int nw=nfw;
    for (int i=0;i<nfw;i++) if (v[fw[i].addr]!=fw[i].data) goto changed;
    nw=0;
changed:;
    fixc_t *fc=fixc;
    *carry=0;
    lspc_fix_stat[nw?1:0]++;
    if (fc && fc->blank!=fix_blank) {memset(fc->rok,0,sizeof fc->rok);fc->blank=fix_blank;}
    /* every row as the cache has it: the state follows the last build, which ended with the cache's words */
    bool all=fc && !nw && fc->follows && fc->prev_live;
    bool trimmed=false;
    for (int r=0,fi=0;r<FIX_ROWS;r++) {
        const int l0=LSPC_FIRST_LINE+r*8;
        const uint16_t *col0=v+0x7000+r0+r;   /* column c's word: col0[c*0x20] */
        /* a row with no line in lspc_win (a band, kof_main.c band_build_x): its runs would all be dropped by the
         * window's sink, so it gives none; its writes are applied as below (the same words and carry), and its cache
         * entry is left as it was (its words and its runs still go together; a later build compares the words, as
         * a band's build and the one after a banded picture do: not live, so no build takes it unchecked) */
        if (l0+7<lspc_win[0] || l0>=lspc_win[1]) {
            for (;fi<nw && fw[fi].line<l0+8;fi++) fix_apply(v,&fw[fi],carry);
            trimmed=true;
            continue;
        }
        for (;fi<nw && fw[fi].line<=l0;fi++) fix_apply(v,&fw[fi],carry);
        int ns=0;
        if (fi<nw && fw[fi].line<l0+8)   /* a write in the row after its first line: snapshots */
            for (int l=l0;l<l0+8;l++) {
                bool dirty=l==l0;
                for (;fi<nw && fw[fi].line<=l;fi++) {fix_apply(v,&fw[fi],carry);dirty=true;}
                if (!dirty) continue;
                for (int c=0;c<40;c++) snap[ns][c]=col0[c*0x20];
                sline[ns++]=(uint8_t)(l-LSPC_FIRST_LINE);
            }
        int nf=0;
        if (!ns) {
            if (fc && fc->rok[r]) {
                bool same=all || !(changed_rows>>((r0+r)>>1)&1);   /* no write changed the row since it was drawn */
#ifdef LSPC_CHECK_FOLLOWS
                if (same) for (int c=0;c<40;c++) if (col0[c*0x20]!=fc->row[r][c]) {fprintf(stderr,"lspc: fix cache taken by follows or fix_dirty with another map\n");exit(1);}
#endif
                if (!same) {
                    const uint16_t *k=fc->row[r];int c=0;
                    while (c<40 && col0[c*0x20]==k[c]) c++;
                    same=c==40;
                }
                if (same) {
                    lspc_fix_stat[2]++;
                    if (fc->nrow[r] && !out_runs(fc->runs[r],fc->nrow[r])) return false;
                    continue;
                }
            }
            if (fc) fc->rok[r]=0;   /* until its runs are out */
            for (int c=0;c<40;c++) {
                uint16_t cp=col0[c*0x20];uint32_t code=cp&0x0fff;
                if (fc) fc->row[r][c]=cp;
                if (fix_blank && fix_blank[code>>3]>>(code&7)&1) continue;   /* no opaque pixel: draws nothing */
                fixrun(&frun[nf++],c,l0,l0+7,(uint8_t)(cp>>12),code);
            }
            if (nf && !out_runs(frun,nf)) return false;
            if (fc) {memcpy(fc->runs[r],frun,(size_t)nf*sizeof frun[0]);fc->nrow[r]=(uint8_t)nf;fc->rok[r]=1;}
            continue;
        }
        if (fc) fc->rok[r]=0;
        for (int j=0;j<ns;j++) for (int c=0;c<40;c++) {
            uint16_t cp=snap[j][c];
            if (j && snap[j-1][c]==cp) continue;
            int k=j+1;
            while (k<ns && snap[k][c]==cp) k++;
            uint32_t code=cp&0x0fff;
            if (fix_blank && fix_blank[code>>3]>>(code&7)&1) continue;
            int y0=sline[j],y1=k<ns?sline[k]:r*8+8;
            if (nf==40) {if (!out_runs(frun,nf)) return false;nf=0;}
            fixrun(&frun[nf++],c,y0+LSPC_FIRST_LINE,y1+LSPC_FIRST_LINE-1,(uint8_t)(cp>>12),code);
        }
        if (nf && !out_runs(frun,nf)) return false;
    }
    if (fc) fc->live=!nw && !trimmed;
    return true;
}

void lspc_init(const uint8_t *zoomy) {
    if (!fixc) fixc=calloc(1,sizeof *fixc);
#ifdef N64
    pad01.pad[0]=pad03[0]=pad045.pad[0]=0;   /* referenced: the linker keeps the pads (LSPC_DATA_AT) */
#endif
    for (int z=0;z<256;z++) if (!zrun_ready[z]) zrun_make(zoomy,z);
}

typedef struct {lspc_rect_t *out;int max,n;lspc_jobs_t jobs;} array_sink_t;
static bool to_array_rects(void *ctx,const lspc_run_t *u,int n) {
    array_sink_t *a=ctx;
    for (;n;n--,u++) {
        lspc_piece_t p[LSPC_MAX_PIECES];
        int np=lspc_run_pieces(u,p);
        if (a->n+np>a->max) return false;
        for (int i=0;i<np;i++) a->out[a->n++]=lspc_piece_rect(u,p+i);
    }
    return true;
}

/* the runs, and the jobs worked out into runs as the RSP does it (lspc_jobs_run) */
static bool to_array(void *ctx,const lspc_run_t *u,int n) {return lspc_jobs_runs(&((array_sink_t*)ctx)->jobs,u,n);}
static bool to_array_job(void *ctx,const lspc_job_t *j) {return lspc_jobs_run(&((array_sink_t*)ctx)->jobs,j);}

int lspc_build(lspc_state_t *st,const lspc_write_t *w,int nw,const uint8_t *zoomy,uint32_t code_mask,const uint8_t *fix_blank,lspc_rect_t *out,int max) {
    static array_sink_t a;
    a.out=out;a.max=max;a.n=0;
    lspc_jobs_begin(&a.jobs,to_array_rects,&a,zoomy);
    return lspc_build_path(st,w,nw,zoomy,code_mask,fix_blank,to_array,to_array_job,&a,-1)<0?-1:a.n;
}

LSPC_HOT int lspc_build_path(lspc_state_t *st,const lspc_write_t *w,int nw,const uint8_t *zoomy,uint32_t code_mask,const uint8_t *fix_blank,lspc_sink_t snk,lspc_job_sink_t jsnk,void *ctx,int path) {
    uint16_t *v=st->vram;
#ifdef N64
    _pt=TICKS_READ();
#endif
    if (!zxp_ready) zx_pieces_init();
    sink=snk;job_sink=jsnk;sink_ctx=ctx;nout=0;
#ifdef LSPC_FUSED_HOST
    lspc_fhost_frame();
#endif
    nruns=0;nfix=0;fix_snapped=false;
    tclear(open_run,0xff,sizeof open_run);   /* -1 */
    for (int i=0;i<40;i++) fix_open[i]=-1;
    int wi=0;
    /* the fix layer cache: live only if this build ends in fix_emit_rows with the map unchanged; follows only
     * if no write before the first line changes the map either */
    bool follows=st->follows;
    for (;wi<nw && w[wi].line<LSPC_FIRST_LINE;wi++) {
        if (w[wi].kind==LSPC_W_VRAM) {
            if (w[wi].addr-0x7000u<0x500u && v[w[wi].addr]!=w[wi].data) follows=false;
            v[w[wi].addr]=w[wi].data;
        }
        else if (w[wi].kind==LSPC_W_MODE) st->aa_disabled=(w[wi].data&0x0008)!=0;
    }
    if (fixc) {fixc->prev_live=fixc->live;fixc->live=false;fixc->follows=follows;}
    PT(1);
    int ok=path?build_sprites(st,w,nw,wi,zoomy,code_mask,path<0):0;
    if (ok<0) return -1;
    /* line by line when asked, or when the sprite path's tables could be too small (it then changed nothing);
     * its runs go out by slot (sprite number, the trailing entries last); a slot's runs never share a line */
    lspc_stat[3]=!ok;
    if (!ok) {
        if (!build_lines(st,w,nw,wi,zoomy,code_mask)) return -1;
        memset(slot_count,0,sizeof slot_count);
        for (int i=0;i<nruns;i++) slot_count[runs[i].slot+1]++;
        for (int s=0;s<NSLOTS;s++) slot_count[s+1]+=slot_count[s];
        for (int i=0;i<nruns;i++) order[slot_count[runs[i].slot]++]=(uint16_t)i;
        for (int k=0;k<nruns;k++) if (!out_runs(&runs[order[k]],1)) return -1;
    }
    PT(0);
    lspc_stat[2]=(uint32_t)nruns;
    if (fix_snapped) {
        /* for the next build: the rows this picture's writes changed (a row's cache has its words as drawn); every
         * other row is now as the cache has it */
        unsigned carry;
        if (!fix_emit_rows(v,fix_blank,st->fix_known?st->fix_dirty:~0u,&carry)) return -1;
        st->fix_dirty=(uint16_t)carry;
        PT(3);
        return nout;
    }
    for (int col=0;col<40;col++) if (fix_open[col]>=0) fixruns[fix_open[col]].line1=END_LINE-1;
    /* the fix layer over the sprites (screen_update: draw_sprites, then draw_fixed_layer) */
    for (int k=0;k<nfix;k++) {
        const fixrun_t *f=&fixruns[k];
        if (fix_blank && fix_blank[f->code>>3]>>(f->code&7)&1) continue;   /* no opaque pixel: draws nothing */
        run_t u;fixrun(&u,f->col,f->line0,f->line1,f->pal,f->code);
        if (!out_runs(&u,1)) return -1;
    }
    PT(3);
    return nout;
}
