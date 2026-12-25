/* Video test cartridge (docs/VIDEO.md): every frame captured in MAME 0.264
 * (rom:/frames) is drawn by the RDP from its LSPC state and the video writes
 * MAME saw during it, coloured with MAME's palette levels line by line, shown
 * (320x224 in the middle of the 320x240 picture, 8 black lines above and
 * below: a port decision, docs/VIDEO.md) and written to the emulator log as
 * RGB888 rows for tools/compare_frames.py, with its CRC-32 against MAME's. */
#include <libdragon.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include "neo_vi.h"
#include "lspc.h"
#include "rdp_lspc.h"
#include "spr_cache.h"
#include "frame_file.h"
#include "colour.h"
extern uint32_t lspc_prof[8];

#define CACHE_SLOTS 3072                /* 3 MiB of decoded 1 KiB sprite blocks (8 tiles) */
#define MAX_WRITES  8192

static void fail(const char *what) {debugf("KOF ERROR: %s\n",what);for (;;) {}}

static void *load(const char *path,int *size) {
    FILE *f=fopen(path,"rb");if (!f) fail(path);
    fseek(f,0,SEEK_END);int n=(int)ftell(f);fseek(f,0,SEEK_SET);
    void *b=memalign(16,(size_t)n+16);
    if ((int)fread(b,1,(size_t)n,f)!=n) fail(path);
    fclose(f);data_cache_hit_writeback(b,(unsigned)n);
    if (size) *size=n;
    return b;
}

static uint32_t crc_table[256];
static uint32_t crc32_update(uint32_t c,const uint8_t *p,size_t n) {
    for (size_t i=0;i<n;i++) c=crc_table[(c^p[i])&255]^(c>>8);
    return c;
}

static uint8_t lut[4][32];
#define pen_rgba colour_rgba
static uint16_t ftlut[2][4096] __attribute__((aligned(16)));   /* a frame's TLUT words, read by the RDP while the next frame is built */

static LSPC_HOT_DATA(1) int16_t remap[256];static LSPC_HOT_DATA(1) uint8_t used_pal[256];static LSPC_HOT_DATA(1) int kpal;
static lspc_write_t writes[MAX_WRITES],palwrites[MAX_WRITES];
static uint16_t vram[KOF_FRAME_VRAM_WORDS],palram[KOF_FRAME_PAL_WORDS];
static uint32_t pens[KOF_FRAME_PAL_WORDS];
static uint8_t row_rgb[LSPC_SCREEN_W*3];
static char hex[LSPC_SCREEN_W*6+1];

/* A frame whose RDP and RSP work is done: its picture's CRC against MAME's, the KOF FRAME line (build: the
 * rectangles and their RDP commands; cache_us: spr_cache_flush, the new blocks read and decoded) and, when it
 * differs, its rows */
typedef struct {bool live,sync;rspq_syncpoint_t sp;surface_t *disp;uint32_t expect;int n,nw;char name[64];
                uint32_t build,dec,rdp,colour,misses,in_bytes,dma;int set,pass;} shown_t;

#ifdef KOF_BENCH
/* Timing cartridge (docs/MISTER_BENCH.md): every frame is played twice. Pass 0 is the normal pipelined loop and
 * gives the CPU stages; pass 1 runs each frame alone (the RSP and the RDP idle when it starts) to time the RSP
 * (rectangles, colour) and the RDP from the CPU, polling syncpoints. Median and maximum per set are shown on a
 * screen of their own at the end (the measured frames are not drawn on). */
#define BENCH_PASSES 2
enum {B_PREP,B_SCB3,B_ITEMS,B_SPRITES,B_FIX,B_COLOUR,B_CPU,B_MISS,B_WAIT,B_RSP_RECTS,B_RSP_COLOUR,B_RSP,B_RDP,B_N};
static const char *const bench_label[B_N]={"prep","SCB3","items","sprites","fix","colour","CPU","misses","wait",
                                           "RSP rect","RSP col","RSP","RDP"};
#define BENCH_MAX 512
static uint32_t bench_v[2][B_N][BENCH_MAX];static int bench_n[2][B_N];static int bench_eq[2][2],bench_fr[2][2];
static void bench_add(int set,int m,uint32_t ticks) {if (bench_n[set][m]<BENCH_MAX) bench_v[set][m][bench_n[set][m]++]=TICKS_TO_US(ticks);}
static uint32_t poll_sync(rspq_syncpoint_t s) {while (!rspq_syncpoint_check(s)) {} return TICKS_READ();}
static int cmp_u32(const void *a,const void *b) {uint32_t x=*(const uint32_t*)a,y=*(const uint32_t*)b;return x<y?-1:x>y;}
static void bench_stat(int set,int m,uint32_t *med,uint32_t *max) {
    int n=bench_n[set][m];*med=*max=0;if (!n) return;
    static uint32_t t[BENCH_MAX];memcpy(t,bench_v[set][m],(size_t)n*4);qsort(t,(size_t)n,4,cmp_u32);
    *med=t[n/2];*max=t[n-1];   /* n is odd for both sets (241 and 39): t[n/2] is the median */
}
static void bench_screen(void) {
    static char line[B_N+8][48];int nl=0;
    snprintf(line[nl++],48,"KOF98 VIDEO BENCH   us (COUNT)");
    snprintf(line[nl++],48,"         COMBAT        ATTRACT");
    snprintf(line[nl++],48,"         med    max    med    max");
    for (int m=0;m<B_N;m++) {
        uint32_t a,b,c,d;bench_stat(0,m,&a,&b);bench_stat(1,m,&c,&d);
        snprintf(line[nl++],48,"%-8s%6lu %6lu %6lu %6lu",bench_label[m],(unsigned long)a,(unsigned long)b,(unsigned long)c,(unsigned long)d);
        debugf("KOF BENCH %s combat_med=%lu combat_max=%lu attract_med=%lu attract_max=%lu\n",bench_label[m],
               (unsigned long)a,(unsigned long)b,(unsigned long)c,(unsigned long)d);
    }
    snprintf(line[nl++],48,"equal %3d/%-3d %3d/%-3d %2d/%-2d %2d/%-2d",bench_eq[0][0],bench_fr[0][0],bench_eq[0][1],bench_fr[0][1],
             bench_eq[1][0],bench_fr[1][0],bench_eq[1][1],bench_fr[1][1]);
    debugf("KOF BENCH equal combat=%d/%d,%d/%d attract=%d/%d,%d/%d\n",bench_eq[0][0],bench_fr[0][0],bench_eq[0][1],bench_fr[0][1],
           bench_eq[1][0],bench_fr[1][0],bench_eq[1][1],bench_fr[1][1]);
    surface_t *d=display_get();
    graphics_fill_screen(d,graphics_make_color(0,0,0,255));
    graphics_set_color(graphics_make_color(255,255,255,255),graphics_make_color(0,0,0,255));
    for (int i=0;i<nl;i++) graphics_draw_text(d,12,18+i*12,line[i]);   /* 37 columns of 8 pixels, centred */
    display_show(d);
}
#else
#define BENCH_PASSES 1
#endif
static int check(const shown_t *f) {
    const uint32_t *out=f->disp->buffer;
    uint32_t crc=~0u;
    for (int y=0;y<LSPC_SCREEN_H;y++) {
        const uint32_t *s=out+(y+8)*320;
        for (int x=0;x<LSPC_SCREEN_W;x++) {row_rgb[3*x]=(uint8_t)(s[x]>>24);row_rgb[3*x+1]=(uint8_t)(s[x]>>16);row_rgb[3*x+2]=(uint8_t)(s[x]>>8);}
        crc=crc32_update(crc,row_rgb,sizeof row_rgb);
    }
    crc=~crc;
#ifdef KOF_BENCH
    bench_fr[f->set][f->pass]++;bench_eq[f->set][f->pass]+=crc==f->expect;
#endif
    debugf("KOF FRAME %s rects=%d writes=%d crc=%08lx expect=%08lx match=%d build_us=%lu cache_us=%lu rdp_us=%lu colour_us=%lu misses=%lu decode_us=%lu lz4_in=%lu dma_us=%lu\n",
           f->name,f->n,f->nw,(unsigned long)crc,(unsigned long)f->expect,crc==f->expect,(unsigned long)f->build,(unsigned long)f->dec,
           (unsigned long)f->rdp,(unsigned long)f->colour,(unsigned long)f->misses,(unsigned long)f->dec,(unsigned long)f->in_bytes,(unsigned long)f->dma);
    if (crc!=f->expect) {
        for (int y=0;y<LSPC_SCREEN_H;y++) {
            const uint32_t *s=out+(y+8)*320;
            static const char hx[]="0123456789abcdef";
            for (int x=0;x<LSPC_SCREEN_W;x++) for (int k=0;k<3;k++) {uint8_t b=(uint8_t)(s[x]>>(24-8*k));hex[6*x+2*k]=hx[b>>4];hex[6*x+2*k+1]=hx[b&15];}
            hex[sizeof hex-1]=0;
            debugf("KOF ROW %s %d %s\n",f->name,y,hex);
        }
    }
    return crc==f->expect;
}

int main(void) {
    debug_init_emulog();
    if (dfs_init(DFS_DEFAULT_LOCATION)!=DFS_ESUCCESS) fail("DragonFS");
    display_init(RESOLUTION_320x240,DEPTH_32_BPP,3,GAMMA_NONE,FILTERS_DISABLED);
    neo_vi_init();
    rdpq_init();
    for (uint32_t i=0;i<256;i++) {uint32_t c=i;for (int k=0;k<8;k++) c=(c>>1)^(0xedb88320u&(0u-(c&1)));crc_table[i]=c;}
    const uint8_t *zoomy=load("rom:/zoomy.bin",NULL);
    uint32_t tz=TICKS_READ();lspc_init(zoomy);
    debugf("KOF VIDEO lspc_init_us=%lu\n",(unsigned long)TICKS_TO_US(TICKS_READ()-tz));
    const uint8_t *fix=load("rom:/fix.bin",NULL);
    memcpy(lut,load("rom:/palette_lut.bin",NULL),sizeof lut);
    static uint8_t blank[2][512];
    for (int s=0;s<2;s++) for (int c=0;c<4096;c++) {
        int z=1;for (int i=0;i<32;i++) if (fix[(s*4096+c)*32+i]) {z=0;break;}
        if (z) blank[s][c>>3]|=(uint8_t)(1<<(c&7));
    }
    debugf("KOF VIDEO memory=%d expanded=%d\n",get_memory_size(),is_memory_expanded());
    if (!spr_cache_init("sprites.pak",CACHE_SLOTS)) fail("sprites.pak");
    rdp_lspc_init(zoomy);
    colour_init((const uint8_t (*)[32])lut);
    /* cached RAM: the CPU reads it back once per frame (invalidated after the RDP wrote it) */
    surface_t pen_surfaces[2];
    for (int i=0;i<2;i++) {
        pen_surfaces[i]=surface_make(memalign(64,LSPC_SCREEN_W*LSPC_SCREEN_H*2),FMT_RGBA16,LSPC_SCREEN_W,LSPC_SCREEN_H,LSPC_SCREEN_W*2);
        data_cache_hit_writeback_invalidate(pen_surfaces[i].buffer,LSPC_SCREEN_W*LSPC_SCREEN_H*2);
    }
    int names_size;char *names=load("rom:/frames.txt",&names_size);names[names_size]=0;
    debugf("KOF VIDEO start tiles=%lu cache_slots=%d\n",(unsigned long)spr_cache_tiles(),CACHE_SLOTS);
    int frames=0,equal=0;
    /* Pipelined: frame N is built and queued while the RDP and the RSP still draw and colour frame N-1; the CPU
     * only waits for N-1 (its syncpoint) after N is queued, to show it and check it. What the RDP and the RSP of
     * N-1 read is not written while N is built: the RDP command buffers (rdp_lspc.c), the TLUTs (ftlut), the
     * colour tables (colour.c) and the pen surfaces alternate, and the sprite cache never gives a new block a
     * slot the previous frame used (spr_cache.c). */
    shown_t prev={0};
    int par=0;
    static char *namev[1024];int nnames=0;
    for (char *s=strtok(names,"\n");s && nnames<1024;s=strtok(NULL,"\n")) namev[nnames++]=s;
    int fi=0,pass=0;
    char *name=nnames?namev[0]:NULL;
    for (;;) {
        if (name) {
        int set=strncmp(name,"attract",7)==0;
#ifdef KOF_BENCH
        bool serial=pass==1;
        if (serial) rspq_wait();   /* the RSP and the RDP idle: what follows is this frame's alone */
#endif
        char path[96];snprintf(path,sizeof path,"rom:/frames/%s.kfr",name);
        int size;const uint8_t *fr=load(path,&size);
        const uint8_t *q=fr+8;
        memcpy(vram,q,sizeof vram);q+=sizeof vram;
        memcpy(palram,q,sizeof palram);q+=sizeof palram;
        lspc_state_t st={vram,q[1],q[2],q[0]};int shadow=q[3];q+=4;
        /* the capture's next frame after the one built last (same name, number + 1): its start state is that
         * frame's with all its writes (lspc's fix layer cache, lspc_state_t.follows) */
        {static char last[64];static long lastn=-2;const char *d=name+strlen(name);while (d>name && d[-1]>='0' && d[-1]<='9') d--;
         long k=strtol(d,NULL,10);size_t pl=(size_t)(d-name);
         st.follows=pl<sizeof last && k==lastn+1 && !strncmp(last,name,pl) && last[pl]==0;
         if (pl<sizeof last) {memcpy(last,name,pl);last[pl]=0;lastn=k;} else lastn=-2;}
        uint32_t expect=(uint32_t)q[0]<<24|(uint32_t)q[1]<<16|(uint32_t)q[2]<<8|q[3];q+=4;
        int nw=(int)((uint32_t)q[0]<<24|(uint32_t)q[1]<<16|(uint32_t)q[2]<<8|q[3]);q+=4;
        if (nw>MAX_WRITES || 8+(int)sizeof vram+(int)sizeof palram+12+8*nw!=size) fail("frame file size");
        /* the palette writes also on a list of their own, as the port's palette write handler would keep them
         * (colour_prepare reads only those) */
        int npal=0;
        for (int i=0;i<nw;i++,q+=8) {
            writes[i]=(lspc_write_t){(int16_t)(q[0]<<8|q[1]),q[2],(uint16_t)(q[4]<<8|q[5]),(uint16_t)(q[6]<<8|q[7]),0};
            if (writes[i].kind==LSPC_W_PALETTE) palwrites[npal++]=writes[i];
        }
        free((void*)fr);
        uint16_t *tl=ftlut[par];surface_t *pen_surface=&pen_surfaces[par];
        spr_cache_stats=(spr_cache_stats_t){0};
        uint32_t t0=TICKS_READ();
        /* The rectangles go straight to the RDP command buffer, their palettes renumbered 0..k-1 as they first
         * appear (255 first: its colour 15 is the background pen 0xFFF): the colour pass's tables then only
         * hold the palettes the frame draws with. A port choice of numbering only: the colours are the same. */
        for (int i=0;i<256;i++) remap[i]=-1;
        remap[255]=0;used_pal[0]=255;kpal=1;
        rdp_lspc_begin(fix+(st.fix_source?0:4096*32),tl,remap,used_pal,&kpal);
        int n=lspc_build_path(&st,writes,nw,zoomy,spr_cache_tiles()-1,blank[st.fix_source?0:1],rdp_lspc_run,rdp_lspc_jobs,NULL,-1);
        if (n<0) fail("sprite cache or RDP command buffer full");
        int k=kpal;
        uint32_t t2=TICKS_READ();
        uint16_t bgw;
        bool on_rsp=colour_prepare(palram,remap,used_pal,k,shadow,palwrites,npal,tl,&bgw);
        data_cache_hit_writeback(tl,(unsigned)((k*32+15)&~15));
        uint32_t t_prep=TICKS_READ();
        /* the sprite blocks the frame added to the cache, read and decoded (cache_us) before the RDP needs them */
        if (!spr_cache_flush()) fail("sprite block");
        uint32_t t_flush=TICKS_READ();
        rdp_lspc_draw(pen_surface,bgw);
        uint32_t t_enq=TICKS_READ();
#ifdef KOF_BENCH
        uint32_t tb=0;
        if (serial) {
            /* the rectangles' RSP work (from the flush to its syncpoint), then the RDP's (to the fence after it) */
            rspq_syncpoint_t s1=rspq_syncpoint_new();tb=TICKS_READ();rspq_flush();
            uint32_t tc=poll_sync(s1);
            rdpq_fence();rspq_syncpoint_t s2=rspq_syncpoint_new();rspq_flush();
            uint32_t td=poll_sync(s2);
            bench_add(set,B_RSP_RECTS,tc-tb);bench_add(set,B_RDP,td-tb);
            tb=tc-tb;
        }
#endif
        surface_t *disp=display_get();
        uint32_t *out=disp->buffer;
        memset(out,0,320*8*4);memset(out+(8+LSPC_SCREEN_H)*320,0,320*8*4);
        uint32_t t3,t4;
        bool sync=false;rspq_syncpoint_t sp=0;
        if (on_rsp) {
            /* the RSP waits for the RDP, then colours the pens into the display buffer */
            rdpq_fence();
            colour_submit(pen_surface->buffer,out+8*320);
            sp=rspq_syncpoint_new();sync=true;
            rspq_flush();   /* the RSP starts now (queued commands otherwise wait for the next flush) */
            t3=t4=TICKS_READ();
#ifdef KOF_BENCH
            if (serial) {uint32_t c=poll_sync(sp)-t3;bench_add(set,B_RSP_COLOUR,c);bench_add(set,B_RSP,tb+c);}
#endif
        } else {
            rspq_wait();
            t3=TICKS_READ();
            /* pens -> MAME's colours, each line with the palette of the moment MAME drew it */
            data_cache_hit_invalidate(pen_surface->buffer,LSPC_SCREEN_W*LSPC_SCREEN_H*2);
            /* the display buffers are uncached: written directly, two pixels a store (faster in ares than
             * writing through the cache and writing it back: 17 against 33 ms) */
            for (int j=0;j<k;j++) for (int c=0;c<16;c++) pens[j*16+c]=pen_rgba(palram[used_pal[j]*16+c],shadow);
            int wi=0;
            for (int y=0;y<LSPC_SCREEN_H;y++) {
                for (;wi<nw && writes[wi].line<=y+LSPC_FIRST_LINE;wi++)
                    if (writes[wi].kind==LSPC_W_PALETTE) {
                        unsigned a=writes[wi].addr&0xfff;palram[a]=writes[wi].data;
                        if (remap[a>>4]>=0) pens[remap[a>>4]*16+(a&15)]=pen_rgba(writes[wi].data,shadow);
                    }
                /* four pens a load: bits 15..1 of each 16-bit pixel, as byte offsets into pens[] (x4 = <<1) */
                const uint64_t *src=(const uint64_t*)pen_surface->buffer+y*(LSPC_SCREEN_W/4);
                uint64_t *dst=(uint64_t*)(out+(y+8)*320);
                const uint8_t *pb=(const uint8_t*)pens;
                for (int x=0;x<LSPC_SCREEN_W/4;x++) {
                    uint64_t p=src[x];
                    uint32_t a=(uint32_t)(p>>47)&0x3ffc,b=(uint32_t)(p>>31)&0x3ffc,c=(uint32_t)(p>>15)&0x3ffc,d=(uint32_t)(p<<1)&0x3ffc;
                    dst[2*x]=(uint64_t)*(const uint32_t*)(pb+a)<<32|*(const uint32_t*)(pb+b);
                    dst[2*x+1]=(uint64_t)*(const uint32_t*)(pb+c)<<32|*(const uint32_t*)(pb+d);
                }
            }
            t4=TICKS_READ();
#ifdef KOF_BENCH
            if (serial) {bench_add(set,B_RSP_COLOUR,0);bench_add(set,B_RSP,tb);}
#endif
        }
        par^=1;
        /* frame N-1: waited for (wait: what is left of its RDP and RSP work once N is queued), shown, checked */
        uint32_t tw=TICKS_READ();
        if (prev.live && prev.sync) rspq_syncpoint_wait(prev.sp);
        uint32_t wait=TICKS_READ()-tw;
        debugf("KOF PROF setup=%lu scb3=%lu items=%lu sprites=%lu fix=%lu words=%d colour_prep=%lu submit=%lu rsp=%d wait=%lu\n",
               TICKS_TO_US(lspc_prof[1]),TICKS_TO_US(lspc_prof[2]),TICKS_TO_US(lspc_prof[4]),TICKS_TO_US(lspc_prof[5]),TICKS_TO_US(lspc_prof[3]),
               rdp_lspc_words(),TICKS_TO_US(t_prep-t2),TICKS_TO_US(t3-t_enq),on_rsp,TICKS_TO_US(wait+(t4-t3)));
#ifdef KOF_BENCH
        if (!serial) {
            uint32_t colour=on_rsp?(t_prep-t2)+(t3-t_enq):(t_prep-t2)+(t4-t3);
            bench_add(set,B_PREP,lspc_prof[1]);bench_add(set,B_SCB3,lspc_prof[2]);bench_add(set,B_ITEMS,lspc_prof[4]);
            bench_add(set,B_SPRITES,lspc_prof[5]);bench_add(set,B_FIX,lspc_prof[3]);bench_add(set,B_COLOUR,colour);
            bench_add(set,B_CPU,(t2-t0)+(t_enq-t_flush)+colour);bench_add(set,B_MISS,t_flush-t_prep);bench_add(set,B_WAIT,wait);
        }
#endif
        memset(lspc_prof,0,sizeof lspc_prof);
        if (prev.live) {
            display_show(prev.disp);
            frames++;equal+=check(&prev);
        }
        /* build: the rectangles and their RDP commands; cache_us: spr_cache_flush, the new blocks read and decoded */
        prev.live=true;prev.sync=sync;prev.sp=sp;prev.disp=disp;prev.expect=expect;prev.n=n;prev.nw=nw;
        snprintf(prev.name,sizeof prev.name,"%s",name);
        prev.build=TICKS_TO_US(t2-t0);prev.dec=spr_cache_stats.decode_us;prev.rdp=TICKS_TO_US(t_enq-t_flush);
        prev.colour=on_rsp?TICKS_TO_US((t_prep-t2)+(t3-t_enq)):TICKS_TO_US((t_prep-t2)+(t4-t3));
        prev.misses=spr_cache_stats.misses;prev.in_bytes=spr_cache_stats.in_bytes;prev.dma=spr_cache_stats.dma_us;
        prev.set=set;prev.pass=pass;
        name=++fi<nnames?namev[fi]:NULL;
        if (!name && ++pass<BENCH_PASSES) {fi=0;name=namev[0];}
        } else {
            if (!prev.live) break;
            if (prev.sync) rspq_syncpoint_wait(prev.sp);
            display_show(prev.disp);
            frames++;equal+=check(&prev);
            break;
        }
    }
    debugf("KOF VIDEO done frames=%d equal=%d\n",frames,equal);
#ifdef KOF_BENCH
    bench_screen();
#endif
    for (;;) {}
}
