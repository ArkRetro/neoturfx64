#include "rdp_lspc.h"
/* .bss.0lspc052's variables declared first in the order GCC then lays them out as it did when they were all static
 * (the reverse of their first declarations: places unchanged, docs/CPU.md); rdp_lspc_rec.h declares some again */
extern LSPC_HOT_DATA(2) const uint8_t *rdp_fix_tiles;extern LSPC_HOT_DATA(2) const uint16_t *rdp_tlut;
extern LSPC_HOT_DATA(2) uint64_t *rdp_recs,*rdp_rec_buf[];extern LSPC_HOT_DATA(2) int rdp_nrec;extern LSPC_HOT_DATA(2) uint32_t *rdp_ktab;
extern LSPC_HOT_DATA(2) uint32_t rdp_pin_tag,rdp_pin_era,rdp_zoomy_addr,rdp_zrun_addr;
extern LSPC_HOT_DATA(2) int16_t *rdp_remap;extern LSPC_HOT_DATA(2) uint8_t *rdp_used_pal;extern LSPC_HOT_DATA(2) int *rdp_kpal;
#include "rdp_lspc_rec.h"
#include "spr_cache.h"
#include "sprite_pack.h"
#include <malloc.h>
#include <stddef.h>
#include <string.h>
#ifndef KOF_RECTS_RSP
#define KOF_RECTS_RSP 1
#endif
/* 1: the sprites' lines worked out into runs on the RSP (rdp_lspc_job; docs/VIDEO.md, N4 step 2: measured, off) */
#ifndef KOF_RECTS_JOBS
#define KOF_RECTS_JOBS 0
#endif
/* src/rdp_lspc.h */

/* The rectangles' RDP commands are written by the CPU into an uncached buffer, as the rectangles are worked out,
 * and run with rdpq_exec: rdpq calls cost about 200 CPU cycles a command in ares, and a write through the data
 * cache (line fill, write-back) more than an uncached 64-bit store (measured: 6.6, 8.1 and 4.7 ms for the same
 * 7687 words with Create Dirty Exclusive, plain cached writes and uncached stores). */
#define CMD_WORDS 32768
#if !KOF_RECTS_RSP
static uint64_t *cmd,*cmd_buf[2];   /* two: the RDP runs one frame's while the next frame's is written */
static int m;
#endif
#if !KOF_RECTS_RSP
static LSPC_HOT_DATA(2) int cpar;
#endif
/* (global, as the record state below is: GCC lays out a section's statics and its globals apart, so all of
 * .bss.0lspc052 keeps one kind for its places to stay as they were) */
#define fix_tiles rdp_fix_tiles
#define tlut rdp_tlut
LSPC_HOT_DATA(2) const uint8_t *fix_tiles;
LSPC_HOT_DATA(2) const uint16_t *tlut;

/* TMEM below the TLUT: 4 groups of 512 bytes, each holding 4 consecutive tiles (sprite tiles code&~3..+3, 128
 * bytes each, or fix tiles, 64 bytes each with 8-byte lines) loaded by one command; the least recently drawn
 * group makes room. TILE0 draws, TILE7 loads (as rdpq_tex_upload does it: LOAD_BLOCK for sprite tiles, LOAD_TILE
 * as I8 for fix tiles). Syncs as libdragon's autosync puts them: SYNC_TILE before a tile descriptor a command
 * still uses is changed, SYNC_LOAD before TMEM a drawn rectangle used is loaded. */
enum {TGROUPS=4,TGROUP_BYTES=512,USE_TILE0=1,USE_TILE7=2,USE_TMEM=4};
static LSPC_HOT_DATA(2) uint32_t key[TGROUPS],age[TGROUPS],now;
static LSPC_HOT_DATA(2) int group,desc,use,last_g;

/* RDP command words, laid out as libdragon's rdpq.h and rdpq_rect.h lay them out */
#define W(op,hi,lo) ((uint64_t)((uint32_t)(op)<<24|(uint32_t)(hi))<<32|(uint32_t)(lo))
#define SET_TEXTURE_IMAGE(fmt,width,height,addr) \
    W(RDPQ_CMD_SET_TEXTURE_IMAGE,(uint32_t)(fmt)<<19|((width)-1)|((height)-1)<<10,(addr)&0xFFFFFF)
#define SET_TILE(tile,fmt,tmem,pitch,pal) \
    W(RDPQ_CMD_SET_TILE,(uint32_t)(fmt)<<19|((pitch)/8)<<9|((tmem)/8),(tile)<<24|(pal)<<20|1<<19|1<<9)
#define SET_TILE_SIZE(tile,s1,t1)   W(RDPQ_CMD_SET_TILE_SIZE,0,(tile)<<24|((s1)*4-4)<<12|((t1)*4-4))
#define LOAD_BLOCK(tile,texels,dxt) W(RDPQ_CMD_LOAD_BLOCK,0,(tile)<<24|((texels)-1)<<12|(dxt))
#define LOAD_TILE(tile,s1,t1)       W(RDPQ_CMD_LOAD_TILE,0,(tile)<<24|((s1)*4-4)<<12|((t1)*4-4))
#define LOAD_TLUT(tile,first,count) W(RDPQ_CMD_LOAD_TLUT,(first)<<14,(tile)<<24|((first)+(count)-1)<<14)
#define SYNC(op)                    W(op,0,0)
#define CHANGE_TILE(bit) do {if (use&(bit)) {cmd[m++]=SYNC(RDPQ_CMD_SYNC_TILE);use&=~(USE_TILE0|USE_TILE7);}} while (0)
#define CHANGE_TMEM() do {if (use&USE_TMEM) {cmd[m++]=SYNC(RDPQ_CMD_SYNC_LOAD);use&=~USE_TMEM;}} while (0)

#if KOF_RECTS_RSP
/* The command writer on the RSP (src/rsp_rects.S): one 32-byte record a run, written uncached: the run's 20 bytes
 * as lspc.c leaves them (lspc_run_t), its tile address and its renumbered palette; the RSP makes its pieces
 * (lspc_run_pieces: the table below, wrapped and clipped) */
DEFINE_RSP_UCODE(rsp_rects);
static uint32_t rects_ovl;
#define MAX_RECS 8192
/* the offsets rsp_rects.S reads (RUN_*) */
_Static_assert(sizeof(lspc_run_t)==20 && offsetof(lspc_run_t,line0)==4 && offsetof(lspc_run_t,line1)==6 && offsetof(lspc_run_t,x)==8
               && offsetof(lspc_run_t,r0)==12 && offsetof(lspc_run_t,step)==13 && offsetof(lspc_run_t,zx)==14
               && offsetof(lspc_run_t,flip)==16 && offsetof(lspc_run_t,fix)==17,"rsp_rects.S: RUN_*");
typedef rdp_word_t word_t;
#define KTAB_BYTES (112+16*32)   /* rsp_rects.S K_BYTES: the constant words, then the pieces of each zx */
/* one record buffer: the next frame's records are written once the RSP has read this frame's (rects_sp, the
 * syncpoint after its command; the RSP runs it right after the frame is drawn, long before the next frame's build
 * starts, so the wait is short; docs/MEMORY.md) */
/* KOF_RECTS_JOBS: two halves of the same room, a picture's records in one while the RSP reads the other's (with the
 * jobs the RSP takes longer and a picture's build would wait for the one before: 400 us a frame, docs/RENDER_PULSTAR.md) */
#if KOF_RECTS_JOBS
#define REC_BUFS 2
#else
#define REC_BUFS 1
#endif
#define REC_CAP (MAX_RECS/REC_BUFS)
#if KOF_RECTS_JOBS
_Static_assert(REC_CAP==RDP_REC_CAP_JOBS,"rdp_lspc_rec.h: RDP_REC_CAP_JOBS");
#endif
/* (recs, nrec, pins, pin_tag, zoomy_addr, zrun_addr, remap, used_pal and kpal: rdp_lspc_rec.h's, for lspc.c's item_job) */
#define recs rdp_recs
#define nrec rdp_nrec
#define pins rdp_pins
#define pin_tag rdp_pin_tag
#define remap rdp_remap
#define used_pal rdp_used_pal
#define kpal rdp_kpal
#define rec_buf rdp_rec_buf
LSPC_HOT_DATA(2) uint64_t *recs;LSPC_HOT_DATA(2) uint64_t *rec_buf[REC_BUFS];
static rspq_syncpoint_t rects_sps[REC_BUFS];static bool rects_lives[REC_BUFS];static int rec_cur;
#define rects_sp rects_sps[rec_cur]
#define rects_live rects_lives[rec_cur]
static uint32_t rects_wait_ticks;
uint32_t rdp_lspc_rects_wait_us(void) {uint32_t t=(uint32_t)TICKS_TO_US(rects_wait_ticks);rects_wait_ticks=0;return t;}
LSPC_HOT_DATA(2) int nrec;
#define ktab rdp_ktab
LSPC_HOT_DATA(2) uint32_t *ktab;
/* a pinned block: key = (frame number & 0xfffff) << 12 | (block >> 6) << 1 | 1 (0: none; the table is cleared when
 * the frame number's bits from 20 up change, so a key never matches a block pinned 1 << 20 frames before) */
typedef rdp_pin_t pin_t;
_Static_assert((1u<<20)/KOF_SPR_BLOCK_TILES>>6<=(1u<<11),"rdp_lspc: a block's number past its pins index takes 11 bits");
LSPC_HOT_DATA(3) pin_t pins[64];LSPC_HOT_DATA(2) uint32_t pin_tag;LSPC_HOT_DATA(2) uint32_t rdp_pin_era;
#define pin_era rdp_pin_era
#endif

#define zoomy_addr rdp_zoomy_addr
#define zrun_addr rdp_zrun_addr
LSPC_HOT_DATA(2) uint32_t zoomy_addr,zrun_addr;

void rdp_lspc_init(const uint8_t *zoomy) {
#if KOF_RECTS_RSP
    /* the RSP reads 000-lo's rows and lspc.c's zrun rows (all worked out by lspc_init) by DMA */
    data_cache_hit_writeback(zoomy,256*256);
    data_cache_hit_writeback(lspc_zrun_row(0),256*512);
    zoomy_addr=PhysicalAddr(zoomy);zrun_addr=PhysicalAddr(lspc_zrun_row(0));
    assert(!(zoomy_addr&7) && lspc_zrun_row(1)==lspc_zrun_row(0)+512);
    rec_buf[0]=malloc_uncached(MAX_RECS*32);
    for (int i=1;i<REC_BUFS;i++) rec_buf[i]=rec_buf[0]+(size_t)i*REC_CAP*4;
    {extern int spr_cache_keep;spr_cache_keep=REC_BUFS;}   /* (the RSP can be a picture later reading the blocks) */
    rects_ovl=rspq_overlay_register(&rsp_rects);
    /* the constant command words, from the same macros as the CPU writer (rsp_rects.S: K_*) */
    ktab=malloc_uncached(KTAB_BYTES);
    const uint64_t k64[]={SET_TILE(TILE7,FMT_I4,0x800,256,0),LOAD_TLUT(TILE7,0,256),SET_TILE(TILE7,FMT_RGBA16,0,0,0),
        LOAD_BLOCK(TILE7,256,2048),SET_TILE(TILE7,FMT_I8,0,8,0),LOAD_TILE(TILE7,4,32),SET_TILE(TILE0,FMT_CI4,0,8,0),
        SET_TILE_SIZE(TILE0,16,16),SET_TILE_SIZE(TILE0,8,8)};
    uint32_t *k=ktab;
    k[0]=(uint32_t)(SET_TEXTURE_IMAGE(FMT_RGBA16,256,1,0)>>32);k[1]=(uint32_t)(SYNC(RDPQ_CMD_SYNC_TILE)>>32);
    k[2]=(uint32_t)(k64[0]>>32);k[3]=(uint32_t)k64[0];k[4]=(uint32_t)(SYNC(RDPQ_CMD_SYNC_LOAD)>>32);
    k[5]=(uint32_t)(k64[1]>>32);k[6]=(uint32_t)k64[1];k[7]=(uint32_t)(SET_TEXTURE_IMAGE(FMT_RGBA16,4,64,0)>>32);
    k[8]=(uint32_t)(k64[2]>>32);k[9]=(uint32_t)k64[2];k[10]=(uint32_t)(k64[3]>>32);k[11]=(uint32_t)k64[3];
    k[12]=(uint32_t)(SET_TEXTURE_IMAGE(FMT_I8,4,32,0)>>32);k[13]=(uint32_t)(k64[4]>>32);k[14]=(uint32_t)k64[4];
    k[15]=(uint32_t)(k64[5]>>32);k[16]=(uint32_t)k64[5];k[17]=(uint32_t)(k64[6]>>32);k[18]=(uint32_t)k64[6];
    k[19]=(uint32_t)(k64[7]>>32);k[20]=(uint32_t)k64[7];k[21]=(uint32_t)(k64[8]>>32);k[22]=(uint32_t)k64[8];
    k[23]=0;
    /* TEXTURE_RECTANGLE's fixed bits (rdpq_rect.h: x/y 10.2, s/t 10.5, steps 5.10) and dsdx for each flip */
    k[24]=(uint32_t)RDPQ_CMD_TEXTURE_RECTANGLE<<24;k[25]=(uint32_t)TILE0<<24;
    k[26]=(uint32_t)(uint16_t)(1*1024)<<16;k[27]=(uint32_t)(uint16_t)(-1*1024)<<16;
    /* the pieces of zoom zx at 112 + zx*32: their count, then dx, s0, len each (lspc_zx_pieces, flip 0); flipped,
     * the same pieces from column 15 - s0 (the table's bits read from column 15 down: checked here) */
    uint8_t *pt=(uint8_t*)ktab+112;
    for (int zx=0;zx<16;zx++) {
        lspc_piece_t p[LSPC_MAX_PIECES],q[LSPC_MAX_PIECES];
        uint8_t *e=pt+zx*32;
        int n=lspc_zx_pieces(zx,0,p);
        assert(lspc_zx_pieces(zx,1,q)==n);
        e[0]=(uint8_t)n;
        for (int i=0;i<n;i++) {
            assert(q[i].dx==p[i].dx && q[i].len==p[i].len && q[i].s0==15-p[i].s0);
            e[1+3*i]=(uint8_t)p[i].dx;e[2+3*i]=(uint8_t)p[i].s0;e[3+3*i]=p[i].len;
        }
    }
#else
    (void)zoomy;
    cmd_buf[0]=malloc_uncached(CMD_WORDS*8);cmd_buf[1]=malloc_uncached(CMD_WORDS*8);
#endif
}


LSPC_HOT_DATA(2) int16_t *remap;LSPC_HOT_DATA(2) uint8_t *used_pal;LSPC_HOT_DATA(2) int *kpal;
static LSPC_HOT_DATA(2) uint32_t last_block;

void rdp_lspc_begin(const uint8_t *fix,const uint16_t *t,int16_t *rm,uint8_t *used,int *k) {
#if KOF_RECTS_RSP
    rec_cur=(rec_cur+1)%REC_BUFS;
    if (rects_live) {uint32_t t0=TICKS_READ();rspq_syncpoint_wait(rects_sp);rects_wait_ticks+=TICKS_READ()-t0;rects_live=false;}
    recs=rec_buf[rec_cur];nrec=0;
#else
    cmd=cmd_buf[cpar];cpar^=1;m=0;
#endif
    fix_tiles=fix;tlut=t;remap=rm;used_pal=used;kpal=k;now=0;group=-1;desc=-1;use=0;last_g=0;last_block=~0u;
    for (int i=0;i<TGROUPS;i++) {key[i]=~0u;age[i]=0;}
    spr_cache_frame();
#if KOF_RECTS_RSP
    {uint32_t f=spr_cache_frame_no();
     if (f>>20!=pin_era) {memset(pins,0,sizeof pins);pin_era=f>>20;}
     pin_tag=(f&0xfffffu)<<12|1u;}
#endif
}

#if KOF_RECTS_RSP
/* The same as the CPU writer below, the TLUT, TMEM and tile state and the pieces left to the RSP: the palette
 * renumbered, the block pinned, then the run's record */
#define rpal rdp_rpal
#define tile_addr rdp_tile_addr
/* (rpal, tile_addr: rdp_lspc_rec.h) */
LSPC_HOT bool rdp_lspc_run(void *ctx,const lspc_run_t *u,int n) {
    (void)ctx;
    if (nrec>REC_CAP-n) return false;
    word_t *c=(word_t*)(recs+4*nrec);
    int k=0;
    uint32_t lb=~0u,la=0;   /* the last block (in registers) */
    for (const lspc_run_t *e=u+n;u<e;u++) {
        if (!lspc_run_visible(u)) continue;
        int pal=rpal(u->pal);
        uint32_t addr;
        if (u->fix) addr=PhysicalAddr(fix_tiles+(u->code&~3u)*32);
        else if (!(addr=tile_addr(u->code,&lb,&la))) {nrec+=k;return false;}
        const word_t *w=(const word_t*)u;
        c[0]=w[0];c[1]=w[1];c[2]=w[2];c[3]=w[3];c[4]=w[4];c[5]=addr;c[6]=(uint32_t)pal;
        c+=8;k++;
    }
    nrec+=k;
    return true;
}
/* A job (rsp_rects.S works its lines into runs as lspc_jobs_run does): its tiles, 4 a record, each with its
 * renumbered palette and its group's address (A = 0x80000000 | 1 << 29 | tile << 24 | address, B = flip << 31 |
 * vflip << 30 | palette << 20 | code; an unused entry's A has no bit 29), then the job (0xC0000000 | visible << 16 |
 * sprite, x, y, s0, s1, zx, zoom_y, the lines it draws (0x200: all), its 000-lo and zrun rows). The tiles are
 * renumbered and pinned in the order their lines first draw them, as the runs would be. */
#ifdef KOF_REUSE_STAT
/* the record reuse study (docs/PRESUPUESTO_W5.md; counters only): each job's record hashed four ways, whole, without
 * the renumbered palettes (B's bits 20-27), without the tile addresses (A's low 24 bits), without both; a record
 * whose hash the previous frame had is a hit of that kind. rdp_rs: jobs, tiles, the four hits, the tiles of whole
 * hits, the block changes and palette changes along the tiles, record bytes; kof_main.c's KOF RS line */
uint32_t rdp_rs[10];
#define RD_MAX 4096
#define RD_TAB 8192
static uint32_t rd_cur[4][RD_MAX],rd_tab[4][RD_TAB];static int rd_n;
static bool rd_had(int k,uint32_t h) {for (unsigned i=h&(RD_TAB-1);rd_tab[k][i];i=(i+1)&(RD_TAB-1)) if (rd_tab[k][i]==h) return true;return false;}
static void rd_job(const word_t *c,int nr,int nt) {
    uint32_t h[4]={2166136261u,2166136261u,2166136261u,2166136261u};
    for (int i=0;i<8*nr;i++) {
        uint32_t w=c[i],tile=i<8*(nr-1);
        uint32_t wp=(tile && (i&1))?w&~(0xffu<<20):w, wa=(tile && !(i&1))?w&0xff000000u:w;
        uint32_t wb=(tile && (i&1))?wp:wa;
        h[0]=(h[0]^w)*16777619u;h[1]=(h[1]^wp)*16777619u;h[2]=(h[2]^wa)*16777619u;h[3]=(h[3]^wb)*16777619u;
    }
    rdp_rs[0]++;rdp_rs[1]+=(uint32_t)nt;rdp_rs[9]+=(uint32_t)nr*32u;
    for (int k=0;k<4;k++) {h[k]|=1u;if (rd_had(k,h[k])) {rdp_rs[2+k]++;if (!k) rdp_rs[6]+=(uint32_t)nt;}}
    if (rd_n<RD_MAX) {for (int k=0;k<4;k++) rd_cur[k][rd_n]=h[k];rd_n++;}
}
void rdp_rs_frame(void) {
    for (int k=0;k<4;k++) {
        memset(rd_tab[k],0,sizeof rd_tab[k]);
        for (int i=0;i<rd_n;i++) {unsigned j=rd_cur[k][i]&(RD_TAB-1);while (rd_tab[k][j] && rd_tab[k][j]!=rd_cur[k][i]) j=(j+1)&(RD_TAB-1);rd_tab[k][j]=rd_cur[k][i];}
    }
    rd_n=0;
}
#endif
/* (lspc.c's item_job writes the jobs' records itself: this is for the jobs it does not, lspc_win_job's, the
 * record room's end and the checks) */
bool rdp_lspc_job(void *ctx,const lspc_job_t *j) {
    (void)ctx;
    if (!j) return true;   /* the next record, or the end, ends the open run */
    int nt=j->visible?j->ntiles:0,nr=(nt+3)/4+1;
    if (nrec>REC_CAP-nr) return false;
    word_t *c=(word_t*)(recs+4*nrec);
    uint32_t lb=~0u,la=0;
    for (int i=0;i<nt;i+=4) {
        for (int t=0;t<4;t++) {
            if (i+t>=nt) {c[2*t]=0x80000000u;c[2*t+1]=0;continue;}
            const lspc_tile_t *e=&j->tile[i+t];
            uint32_t addr=tile_addr(lspc_tile_code(e),&lb,&la);
            if (!addr) return false;
            c[2*t]=0xA0000000u|(uint32_t)e->tile<<24|addr;
            c[2*t+1]=e->bw|(uint32_t)rpal(e->pal)<<20;
        }
        c+=8;
    }
#ifdef KOF_REUSE_STAT
    {uint32_t pb=~0u;int pp=-1;for (int i=0;i<nt;i++) {uint32_t b=lspc_tile_code(&j->tile[i])/KOF_SPR_BLOCK_TILES;if (b!=pb) {rdp_rs[7]++;pb=b;}if (j->tile[i].pal!=pp) {rdp_rs[8]++;pp=j->tile[i].pal;}}}
#endif
    rdp_job_header(c,j->visible,j->n,j->x,j->y,j->s0,j->s1,j->zx,j->zoom_y,j->rows);
#ifdef KOF_REUSE_STAT
    rd_job((const word_t *)(recs+4*nrec),nr,nt);
#endif
    nrec+=nr;
    return true;
}
int rdp_lspc_words(void) {return nrec;}
/* (P1_HASH, src/native/p1_n64.c) the hash of the last picture's records, a sprite's tile address (its cache slot depends on
 * the time left for the prefetch) as 1 if it is where the cache has the tile's group, else 0 */
uint32_t rdp_lspc_hash(void) {
    uint32_t h=2166136261u;const word_t *c=(const word_t*)recs;
    for (int i=0;i<nrec;i++,c+=8) {
        uint32_t w[8];
        for (int k=0;k<8;k++) w[k]=c[k];
        if ((w[0]>>30)==2) {
            for (int t=0;t<8;t+=2) if (w[t]&0x20000000u)
                w[t]=(w[t]&0xff000000u)|((w[t]&0xffffffu)==(PhysicalAddr(spr_cache_tile(w[t+1]&0xffffcu))&0xffffffu));
        } else if ((w[0]>>30)==3) {w[4]-=zoomy_addr;w[5]-=zrun_addr;w[6]=w[7]=0;}   /* (its rows in the tables; two words not written) */
        else {w[4]&=0xffff0000u;w[5]=(w[4]>>16&0xffu)?0:(w[5]&0xffffffu)==(PhysicalAddr(spr_cache_tile(w[0]&~3u))&0xffffffu);w[7]=0;}   /* (a run: its last two bytes are padding) */
        for (int k=0;k<8;k++) h=(h^w[k])*16777619u;
    }
    return h;
}
const lspc_job_sink_t rdp_lspc_jobs=KOF_RECTS_JOBS?rdp_lspc_job:NULL;
#else
static bool cpu_run(const lspc_rect_t *q,const lspc_piece_t *p,int n) {
    if (m>CMD_WORDS-24-2*n) return false;
    /* the palette renumbered as it first appears */
    int pal=remap[q->pal];
    if (pal<0) {pal=remap[q->pal]=(int16_t)*kpal;used_pal[(*kpal)++]=q->pal;}
    /* the tile's block pinned in the sprite cache (once a frame is enough) */
    if (!q->fix && q->code/KOF_SPR_BLOCK_TILES!=last_block) {
        if (!spr_cache_need(q->code)) return false;
        last_block=q->code/KOF_SPR_BLOCK_TILES;
    }
    if ((pal>>4)!=group) {
        group=pal>>4;
        cmd[m++]=SET_TEXTURE_IMAGE(FMT_RGBA16,256,1,PhysicalAddr(tlut+group*256));
        CHANGE_TILE(USE_TILE7);
        cmd[m++]=SET_TILE(TILE7,FMT_I4,0x800,256,0);
        CHANGE_TMEM();
        cmd[m++]=LOAD_TLUT(TILE7,0,256);
        use|=USE_TILE7;
    }
    uint32_t base=q->code&~3u,k=q->fix?0x80000000u|base:base;
    int g=last_g;   /* the previous rectangle's group first: the next tile of the same sprite column is usually in it */
    if (key[g]!=k) {g=0;while (g<TGROUPS && key[g]!=k) g++;}
    if (g==TGROUPS) {
        g=0;
        for (int j=1;j<TGROUPS;j++) if (age[j]<age[g]) g=j;
        key[g]=k;
        if (q->fix) {
            cmd[m++]=SET_TEXTURE_IMAGE(FMT_I8,4,32,PhysicalAddr(fix_tiles+base*32));
            CHANGE_TILE(USE_TILE7);
            cmd[m++]=SET_TILE(TILE7,FMT_I8,g*TGROUP_BYTES,8,0);
            CHANGE_TMEM();
            cmd[m++]=LOAD_TILE(TILE7,4,32);
        } else {
            cmd[m++]=SET_TEXTURE_IMAGE(FMT_RGBA16,4,64,PhysicalAddr(spr_cache_tile(base)));
            CHANGE_TILE(USE_TILE7);
            cmd[m++]=SET_TILE(TILE7,FMT_RGBA16,g*TGROUP_BYTES,0,0);
            CHANGE_TMEM();
            cmd[m++]=LOAD_BLOCK(TILE7,256,2048);
        }
        use|=USE_TILE7;
    }
    age[g]=++now;last_g=g;
    int tmem=g*TGROUP_BYTES+(int)(q->code&3)*(q->fix?64:128);
    int d=tmem<<5|q->fix<<4|(pal&15);
    if (d!=desc) {
        desc=d;
        CHANGE_TILE(USE_TILE0);
        cmd[m++]=SET_TILE(TILE0,FMT_CI4,tmem,8,(uint32_t)(pal&15));
        int size=q->fix?8:16;
        cmd[m++]=SET_TILE_SIZE(TILE0,size,size);
    }
    /* TEXTURE_RECTANGLE for each piece (1-cycle mode: exclusive bottom right), x/y 10.2, s/t 10.5, steps 5.10 */
    uint32_t hi=(uint32_t)RDPQ_CMD_TEXTURE_RECTANGLE<<24|(uint32_t)(q->y1*4),lo=TILE0<<24|(uint32_t)(q->y0*4);
    uint32_t t=(uint16_t)(q->t0*32),steps=(uint32_t)(uint16_t)(q->dsdx*1024)<<16|(uint16_t)(q->dtdy*1024);
    uint64_t *c=cmd+m;
    for (int i=0;i<n;i++) {
        uint32_t x0=(uint32_t)p[i].dx;
        c[0]=(uint64_t)(hi|(x0+p[i].len)<<14)<<32|(lo|x0<<14);
        c[1]=(uint64_t)((uint32_t)(uint16_t)(p[i].s0*32)<<16|t)<<32|steps;
        c+=2;
    }
    m+=2*n;
    use|=USE_TILE0|USE_TMEM;
    return true;
}
/* each run's pieces (lspc_run_pieces) as the RSP makes them */
LSPC_HOT bool rdp_lspc_run(void *ctx,const lspc_run_t *u,int n) {
    (void)ctx;
    for (;n;n--,u++) {
        lspc_piece_t p[LSPC_MAX_PIECES];
        int np=lspc_run_pieces(u,p);
        if (!np) continue;
        lspc_rect_t q=lspc_piece_rect(u,p);
        if (!cpu_run(&q,p,np)) return false;
    }
    return true;
}

int rdp_lspc_words(void) {return m;}
const lspc_job_sink_t rdp_lspc_jobs=NULL;   /* the sprites as runs */
#endif

/* rows y0..y1-1 of the picture only (the RDP's scissor): a band of lines with its own fix layer source (kof_main.c
 * video_frame, a latch change in the frame), drawn over the bands before it; else as rdp_lspc_draw */
void rdp_lspc_draw_rows(surface_t *pens,uint16_t bg,int y0,int y1) {
    rdpq_attach(pens,NULL);
    rdpq_set_scissor(0,y0,LSPC_SCREEN_W,y1);
    rdpq_set_mode_fill(color_from_packed16(bg));
    rdpq_fill_rectangle(0,y0,LSPC_SCREEN_W,y1);
    rdpq_set_mode_standard();
    rdpq_mode_combiner(RDPQ_COMBINER_TEX);
    rdpq_mode_tlut(TLUT_RGBA16);
    rdpq_mode_alphacompare(1);
    rdpq_mode_filter(FILTER_POINT);
    rdpq_mode_dithering(DITHER_NONE_NONE);
#if KOF_RECTS_RSP
    if (nrec) {
        rspq_write(rects_ovl,0,PhysicalAddr(recs),(uint32_t)nrec,PhysicalAddr(tlut),PhysicalAddr(ktab));
        rects_sp=rspq_syncpoint_new();rects_live=true;
    }
#else
    if (m) rdpq_exec(cmd,m*8);
#endif
    rdpq_detach();
}
void rdp_lspc_draw(surface_t *pens,uint16_t bg) {
    rdpq_attach(pens,NULL);
    rdpq_set_mode_fill(color_from_packed16(bg));
    rdpq_fill_rectangle(0,0,LSPC_SCREEN_W,LSPC_SCREEN_H);
    rdpq_set_mode_standard();
    rdpq_mode_combiner(RDPQ_COMBINER_TEX);
    rdpq_mode_tlut(TLUT_RGBA16);
    rdpq_mode_alphacompare(1);
    rdpq_mode_filter(FILTER_POINT);
    rdpq_mode_dithering(DITHER_NONE_NONE);
#if KOF_RECTS_RSP
    if (nrec) {
        rspq_write(rects_ovl,0,PhysicalAddr(recs),(uint32_t)nrec,PhysicalAddr(tlut),PhysicalAddr(ktab));
        rects_sp=rspq_syncpoint_new();rects_live=true;
    }
#else
    if (m) rdpq_exec(cmd,m*8);
#endif
    rdpq_detach();
}
