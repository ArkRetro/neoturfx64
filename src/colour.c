#include <libdragon.h>
#include <malloc.h>
#include <string.h>
#include "colour.h"
/* src/colour.h */
DEFINE_RSP_UCODE(rsp_colour);
static uint32_t ovl;
#define MAX_PAL_WRITES 2048
typedef struct {int16_t y;uint16_t e,data;} palw_t;
static palw_t *pw;   /* the picture's writes to drawn entries (heap: a static here moved the LSPC build's data) */
static uint8_t lut[4][32];
static uint8_t *tables,*table_buf;      /* COLOUR_MAX_BANDS tables of COLOUR_MAX_IDS colours (COLOUR_TABLE_BYTES apart),
                                         * two sets: the RSP reads one frame's while the next frame's are filled */
static int tcur;
/* 2: the RSP reads one frame's tables while the next frame's are filled; 1 (kof_main.c): the caller waits for
 * the previous frame's colour pass before colour_prepare (docs/MEMORY.md) */
int colour_table_sets=2;
#ifdef KOF_COLOUR_STAT
colour_stat_t colour_stat;
#endif
static int band_y[COLOUR_MAX_BANDS+1],nbands,nids;
/* Work space (heap: statics here move the LSPC build's data), one 8 KB-aligned block so that the arrays used
 * together do not take each other's lines in the direct-mapped 8 KB data cache: the id hash (4 KB), the drawn
 * entries' words of this frame and of the previous one (alternating; 2 KB apart in the cache) and their ids */
static uint32_t *hash;
static uint16_t *words[2];
static int16_t *ids;
/* the previous frame: its shadow and its writes during the picture */
static int pshadow,pnpw,wcur;
/* Each source palette (0-255 of the bank drawn) as last worked out: its 16 words and their TLUT words (ids in the
 * current tables). Valid while gen is cgen: the ids and the hash are the same (a full pass starts them again), the
 * frame has no writes during the picture and the shadow has not changed (cache_on). A frame then works out only the
 * palettes whose words changed, whatever their order (heap: statics here move the LSPC build's data). */
typedef struct {uint32_t gen;uint16_t word[16],tl[16];} pcache_t;
static pcache_t *pc;
/* the banded pictures' tables (colour_rows): a ring, each slot free again once the RSP has read it (its syncpoint) */
#define COLOUR_RING 16
static uint8_t *ring; static rspq_syncpoint_t ring_sp[COLOUR_RING]; static bool ring_live[COLOUR_RING]; static int ring_i;
static uint32_t cgen=1,gen;   /* gen: the hash's frame stamp (6 bits) */
static bool cache_on,toggled;

void colour_init(const uint8_t l[4][32]) {
    memcpy(lut,l,sizeof lut);
    ovl=rspq_overlay_register(&rsp_colour);
    table_buf=memalign(16,(size_t)colour_table_sets*COLOUR_MAX_BANDS*COLOUR_TABLE_BYTES);
    pw=malloc(MAX_PAL_WRITES*sizeof *pw);
    uint8_t *ws=memalign(8192,4096+3*8192+4096);
    hash=(uint32_t*)ws;words[0]=(uint16_t*)(ws+4096);words[1]=(uint16_t*)(ws+4096+8192+2048);ids=(int16_t*)(ws+4096+2*8192+4096);
    memset(hash,0,4096);
    pc=calloc(256,sizeof *pc);
    ring=memalign(16,COLOUR_RING*COLOUR_TABLE_BYTES);
}

/* MAME's colour for a palette word: the 5 bits and the shared dark bit of each component through the levels
 * captured from MAME's palette device (palette_lut.bin: normal, dark, and both with shadow) */
uint32_t colour_rgba(uint16_t w,int shadow) {
    int col=(w>>15)+(shadow?2:0);
    int r=((w>>14)&1)|((w>>7)&0x1e),g=((w>>13)&1)|((w>>3)&0x1e),b=((w>>12)&1)|((w<<1)&0x1e);
    return (uint32_t)lut[col][r]<<24|(uint32_t)lut[col][g]<<16|(uint32_t)lut[col][b]<<8|0xff;
}
/* an id's colour in a table: its red, green and blue (rsp_colour.S puts the alpha 0xff after them) */
static inline void put(uint8_t *t,int id,uint16_t w,int shadow) {
    uint32_t c=colour_rgba(w,shadow);
    t+=id*3;t[0]=(uint8_t)(c>>24);t[1]=(uint8_t)(c>>16);t[2]=(uint8_t)(c>>8);
}

/* No writes during the picture, the same shadow and the ids of the last full pass: each palette's TLUT words from
 * the cache, the ones whose words changed worked out again (a new word: a new id at the end of the table, in the
 * other set when the RSP can still be reading this one). false: no room for the new ids (a full pass then). */
static bool reuse(const uint16_t *word,const int16_t *remap,const uint8_t *used_pal,int k,int shadow,uint16_t *tlut,uint16_t *bg) {
    bool added=false;
    for (int j=0;j<k;j++) {
        pcache_t *c=&pc[used_pal[j]];
        const uint16_t *wj=word+j*16;
        if (c->gen!=cgen || memcmp(c->word,wj,32)) {
            c->gen=0;
            c->tl[0]=0;   /* colour 0: transparent, never drawn */
            for (int i=1;i<16;i++) {
                uint32_t wd=wj[i];
                unsigned h=(wd*0x9E3779B1u)>>22;
                uint32_t he;
                while ((he=hash[h])>>26==gen && (he&0xffff)!=wd) h=(h+1)&1023;
                int id;
                if (he>>26!=gen) {
                    if (nids>=COLOUR_MAX_IDS) return false;
                    if (!added && colour_table_sets==2) {
                        uint8_t *n=table_buf+(tcur^1)*COLOUR_MAX_BANDS*COLOUR_TABLE_BYTES;
                        memcpy(n,tables,(size_t)nids*3);
                        tcur^=1;tables=n;toggled=true;
                    }
                    added=true;
                    id=nids++;hash[h]=gen<<26|(uint32_t)id<<16|wd;
                    put(tables,id,(uint16_t)wd,shadow);
                } else id=(int)(he>>16&1023);
                c->tl[i]=(uint16_t)(id<<2|1);
            }
            memcpy(c->word,wj,32);c->gen=cgen;
        }
        memcpy(tlut+j*16,c->tl,32);
    }
    *bg=tlut[remap[255]*16+15];
    nbands=1;band_y[0]=0;band_y[1]=LSPC_SCREEN_H;
    if (added) data_cache_hit_writeback(tables,(unsigned)((nids*3+15)&~15));
    pnpw=0;
    return true;
}

bool colour_prepare(const uint16_t *palram,const int16_t *remap,const uint8_t *used_pal,int k,int shadow,
                    const lspc_write_t *w,int nw,uint16_t *tlut,uint16_t *bg) {
    /* the drawn entries' words as MAME draws line 0 (after the writes up to that line), a palette (32 bytes) at a
     * time */
    wcur^=1;
    uint16_t *word=words[wcur];
    for (int j=0;j<k;j++) {
        /* (lane B 20) its two data cache lines (word is 16-byte aligned) made dirty first, as tclear: the copy
         * writes them whole, so they are not read from RAM */
        __asm__ volatile("cache 0x0d,0(%0)\n\tcache 0x0d,16(%0)"::"r"(word+j*16):"memory");
#ifdef KOF_DIRTY_POISON   /* (check build) garbage in the lines: a read before the copy would show in the pictures */
        for (int q=0;q<8;q++) ((volatile uint32_t *)(word+j*16))[q]=0xA5C3E1F7u^(uint32_t)q^(uint32_t)j;
#endif
        memcpy(word+j*16,palram+used_pal[j]*16,32);
    }
    /* the writes to drawn entries during the picture, kept for the bands (one pass over the frame's writes) */
    int cuts=0,last=-1,npw=0;
    for (int i=0;i<nw;i++) {
        if (w[i].kind!=LSPC_W_PALETTE) continue;
        unsigned a=w[i].addr&0xfff;
        if (remap[a>>4]<0) continue;
        int e=remap[a>>4]*16+(a&15);
        if (w[i].line<=LSPC_FIRST_LINE) word[e]=w[i].data;
        else if (w[i].line<LSPC_FIRST_LINE+LSPC_SCREEN_H) {
            if (w[i].line!=last) {cuts++;last=w[i].line;}
            if (npw==MAX_PAL_WRITES) cuts=COLOUR_MAX_BANDS;   /* too many: the CPU pass */
            else pw[npw++]=(palw_t){(int16_t)(w[i].line-LSPC_FIRST_LINE),(uint16_t)e,w[i].data};
        }
    }
    toggled=false;
    if (cache_on && shadow==pshadow && !npw && reuse(word,remap,used_pal,k,shadow,tlut,bg)) return true;
    cache_on=false;cgen++;
    bool ok=cuts+1<=COLOUR_MAX_BANDS;
    /* ids: one per palette word among the entries not written later (-2), one per entry written later */
    for (int e=0;e<k*16;e++) ids[e]=0;
    for (int i=0;i<npw;i++) ids[pw[i].e]=-2;
    /* open addressing, one word an entry (4 KB: few data cache lines): frame stamp (6 bits), id (10), palette word */
    gen=(gen+1)&63;
    if (!gen) {memset(hash,0,4096);gen=1;}
#ifdef KOF_COLOUR_ID_BASE   /* make KOF_COLOUR_ID_BASE=n (checks): the ids from n, the table's end in use */
    nids=KOF_COLOUR_ID_BASE;
#else
    nids=0;
#endif
    if (colour_table_sets==2 && !toggled) tcur^=1;   /* (reuse may have moved to the other set already) */
    tables=table_buf+tcur*COLOUR_MAX_BANDS*COLOUR_TABLE_BYTES;
    uint8_t *t=tables;
    for (int e=0;ok && e<k*16;e++) {
        if (!(e&15)) {ids[e]=-1;tlut[e]=0;continue;}   /* colour 0: transparent, never drawn */
        uint32_t wd=word[e];
        int i;
        if (ids[e]==-2) i=nids++;
        else {
            unsigned h=(wd*0x9E3779B1u)>>22;
            uint32_t he;
            while ((he=hash[h])>>26==gen && (he&0xffff)!=wd) h=(h+1)&1023;
            if (he>>26!=gen) {
                if (nids>=COLOUR_MAX_IDS) {ok=false;break;}
                he=gen<<26|(uint32_t)nids<<16|wd;hash[h]=he;nids++;
            }
            i=(int)(he>>16&1023);
        }
        if (i>=COLOUR_MAX_IDS) {ok=false;break;}
        if (i==nids-1) put(t,i,(uint16_t)wd,shadow);   /* band 0's colour, from the id's first entry */
        ids[e]=(int16_t)i;tlut[e]=(uint16_t)(i<<2|1);   /* rsp_colour.S: pen + table - 1 is the colour's address */
    }
    if (!ok) {
#ifdef KOF_COLOUR_STAT   /* (make KOF_COLOUR_STAT=1: why the CPU pass, colour.h colour_stat) */
        { int need=0; static uint8_t seen[8192];   /* (a bit per palette word) */
          memset(seen,0,sizeof seen);
          for (int e=0;e<k*16;e++) ids[e]=0;   /* (the loop above may have numbered some) */
          for (int i=0;i<npw;i++) if (!ids[pw[i].e]) {ids[pw[i].e]=-3;need++;}   /* (written later: one id each) */
          for (int e=0;e<k*16;e++) {
              if (!(e&15)||ids[e]==-3) continue;
              unsigned wd=word[e]; if (!(seen[wd>>3]>>(wd&7)&1)) {seen[wd>>3]|=(uint8_t)(1u<<(wd&7));need++;}
          }
          colour_stat.fails++; colour_stat.bands=cuts+1; colour_stat.ids=need; colour_stat.palettes=k; colour_stat.writes=npw;
          colour_stat.by_bands+=cuts+1>COLOUR_MAX_BANDS; colour_stat.by_ids+=need>COLOUR_MAX_IDS;
          if (cuts+1>colour_stat.bands_max) colour_stat.bands_max=cuts+1;
          if (need>colour_stat.ids_max) colour_stat.ids_max=need; }
#endif
        for (int p=0;p<k*16;p++) tlut[p]=(p&15)?(uint16_t)(p<<1|1):0;
        *bg=(uint16_t)((remap[255]*16+15)<<1|1);
        return false;
    }
    *bg=tlut[remap[255]*16+15];
    /* then one band from each line a write reaches */
    nbands=0;band_y[0]=0;
    for (int i=0;i<npw;i++) {
        int y=pw[i].y;
        if (y!=band_y[nbands]) {
            uint8_t *n=tables+(nbands+1)*COLOUR_TABLE_BYTES;
            memcpy(n,t,(size_t)nids*3);t=n;
            band_y[++nbands]=y;
        }
        if (ids[pw[i].e]>=0) put(t,ids[pw[i].e],pw[i].data,shadow);   /* (colour 0, never drawn, has no id: -1 wrote the band before's id 852) */
    }
    nbands++;band_y[nbands]=LSPC_SCREEN_H;
    for (int b=0;b<nbands;b++) data_cache_hit_writeback(tables+b*COLOUR_TABLE_BYTES,(unsigned)((nids*3+15)&~15));
    pshadow=shadow;pnpw=npw;
    if (!npw) {   /* the palettes' TLUT words for the next frames */
        for (int j=0;j<k;j++) {
            pcache_t *c=&pc[used_pal[j]];
            c->gen=cgen;memcpy(c->word,word+j*16,32);memcpy(c->tl,tlut+j*16,32);
        }
        cache_on=true;
    }
    return true;
}

void colour_submit(const void *pens,void *out) {
    uint32_t bytes=(uint32_t)(nids*3+7)&~7u;
    for (int b=0;b<nbands;b++) {
        int y0=band_y[b],y1=band_y[b+1];
        rspq_write(ovl,0,bytes,PhysicalAddr(tables+b*COLOUR_TABLE_BYTES),
                   PhysicalAddr((const uint16_t*)pens+y0*LSPC_SCREEN_W),PhysicalAddr((uint32_t*)out+y0*LSPC_SCREEN_W),
                   (uint32_t)((y1-y0)*LSPC_SCREEN_W));
    }
}

/* a banded picture's rows y0..y1-1 on the RSP (kof_main.c band_colour): pen p (the TLUT's p << 2 | 1) is table id p,
 * its colour pens[p]; n ids (n <= COLOUR_MAX_IDS). The rows' RDP work must be queued before (and rdpq_fence after
 * it: colour_rows_fence) */
void colour_rows_fence(void) {rdpq_fence();}
void colour_rows(const uint32_t *pens,int n,const void *pensurf,void *out,int y0,int y1) {
    /* ids past one table's (more than 53 palettes): a pass for each table's worth of ids, the first as one table
     * (its pixels of later ids get any colour), the others keeping the pixels of other ids (ColourCmd_Range) */
    for (int b=0;b<n;b+=COLOUR_PASS_IDS) {
        int m=n-b<COLOUR_PASS_IDS?n-b:COLOUR_PASS_IDS;
        int i=ring_i;ring_i=(ring_i+1)%COLOUR_RING;
        if (ring_live[i]) {rspq_syncpoint_wait(ring_sp[i]);ring_live[i]=false;}
        uint8_t *t=ring+i*COLOUR_TABLE_BYTES;
        for (int e=0;e<m;e++) {uint32_t c=pens[b+e];t[e*3]=(uint8_t)(c>>24);t[e*3+1]=(uint8_t)(c>>16);t[e*3+2]=(uint8_t)(c>>8);}
        uint32_t bytes=(uint32_t)(m*3+7)&~7u;
        data_cache_hit_writeback(t,(bytes+15)&~15u);
        uint32_t ps=PhysicalAddr((const uint16_t*)pensurf+y0*LSPC_SCREEN_W),po=PhysicalAddr((uint32_t*)out+y0*LSPC_SCREEN_W),
                 px=(uint32_t)((y1-y0)*LSPC_SCREEN_W);
        if (!b) rspq_write(ovl,0,bytes,PhysicalAddr(t),ps,po,px);
        else rspq_write(ovl,1,bytes,PhysicalAddr(t),ps,po,px,(uint32_t)(4*b+1)<<16|(uint32_t)(4*m));
        ring_sp[i]=rspq_syncpoint_new();ring_live[i]=true;
    }
}

#define DEFER_MAX 32
#define DEFER_WORDS 8192
static uint32_t defer_pens[DEFER_WORDS];
static struct {uint16_t off,n;int16_t y0,y1;const void *pensurf;} defer[DEFER_MAX];
static int ndefer,defer_used;
bool colour_rows_defer(const uint32_t *pens,int n,const void *pensurf,int y0,int y1) {
    if (ndefer==DEFER_MAX || defer_used+n>DEFER_WORDS) return false;
    memcpy(defer_pens+defer_used,pens,(size_t)n*4);
    defer[ndefer].off=(uint16_t)defer_used;defer[ndefer].n=(uint16_t)n;defer[ndefer].y0=(int16_t)y0;defer[ndefer].y1=(int16_t)y1;
    defer[ndefer].pensurf=pensurf;ndefer++;defer_used+=n;
    return true;
}
void colour_rows_flush(void *out) {
    for (int i=0;i<ndefer;i++) colour_rows(defer_pens+defer[i].off,defer[i].n,defer[i].pensurf,out,defer[i].y0,defer[i].y1);
    ndefer=0;defer_used=0;
}
int colour_rows_pending(void) {return ndefer;}
