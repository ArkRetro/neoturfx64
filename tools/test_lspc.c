/* Host check of src/lspc.c (make check, docs/VIDEO.md): every captured frame
 * in romfs/frames is turned into rectangles, the rectangles are drawn the way
 * the RDP samples them (point sampling, texel (s0 + dsdx*dx, t0 + dtdy*dy),
 * colour 0 transparent), the pens are coloured with MAME's levels
 * (romfs/palette_lut.bin) and the picture is compared byte for byte with
 * MAME's (build/expected/<name>.rgb). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/lspc.h"
#include "../src/lz4_block.h"
#include "../src/sprite_pack.h"
#include "../src/frame_file.h"
static uint8_t *load(const char *p,size_t *n) {
    FILE *f=fopen(p,"rb");if (!f) {perror(p);exit(1);}
    fseek(f,0,SEEK_END);*n=(size_t)ftell(f);fseek(f,0,SEEK_SET);
    uint8_t *b=malloc(*n?*n:1);if (fread(b,1,*n,f)!=*n) exit(1);fclose(f);return b;
}
static uint32_t be32(const uint8_t *p) {return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static uint8_t *pak,*blocks[1<<16];static uint32_t nblocks,ntiles;
static const uint8_t *sprite_tile(uint32_t code) {
    uint32_t b=code/KOF_SPR_BLOCK_TILES;
    if (!blocks[b]) {
        uint32_t o0=be32(pak+16+4*b),o1=be32(pak+20+4*b);
        blocks[b]=malloc(KOF_SPR_BLOCK_BYTES);
        if (o1-o0==KOF_SPR_BLOCK_BYTES) memcpy(blocks[b],pak+o0,KOF_SPR_BLOCK_BYTES);
        else if (!lz4_block_decode(blocks[b],KOF_SPR_BLOCK_BYTES,pak+o0,o1-o0)) {fprintf(stderr,"bad block %u\n",b);exit(1);}
    }
    return blocks[b]+(code%KOF_SPR_BLOCK_TILES)*KOF_SPR_TILE_BYTES;
}
static lspc_rect_t rects[200000];
static lspc_rect_t ref[2][200000];static int nref_fill[2];
static bool ref_sink(void *ctx,const lspc_run_t *u,int n) {
    int k=ctx!=NULL;
    for (;n;n--,u++) {
        lspc_piece_t p[LSPC_MAX_PIECES];
        int np=lspc_run_pieces(u,p);
        if ((np>0)!=lspc_run_visible(u)) {fprintf(stderr,"lspc_run_visible differs from lspc_run_pieces\n");exit(1);}
        for (int i=0;i<np;i++) {if (nref_fill[k]==200000) return false;ref[k][nref_fill[k]++]=lspc_piece_rect(u,p+i);}
    }
    return true;
}
/* lspc_run_pieces (the table, wrapped and clipped; the RSP does the same, src/rsp_rects.S) against draw_sprites'
 * pixel loop (MAME 0.264 neogeo_spr.cpp: each set bit of zoom_x_tables[zx] draws the next column at
 * (x + drawn) & 0x1ff, kept below 320), joined into pieces of consecutive x and columns, for every x, zx and flip */
static int pieces_check(void) {
    static const uint16_t zoom_x_tables[16]={0x0080,0x0880,0x0888,0x2888,0x288a,0x2a8a,0x2aaa,0xaaaa,0xaaea,0xbaea,0xbaeb,0xbbeb,0xbbef,0xfbef,0xfbff,0xffff};
    int bad=0;
    for (int zx=0;zx<16;zx++) for (int flip=0;flip<2;flip++) for (int x=0;x<0x200;x++) {
        lspc_piece_t want[16],got[LSPC_MAX_PIECES];int nw=0;
        uint16_t table=zoom_x_tables[zx];
        int dir=flip?-1:1,col=flip?15:0,drawn=0;
        for (int i=0;i<16;i++) {
            if (table&0x8000) {
                int pos=(x+drawn)&0x1ff;drawn++;
                if (pos<320) {
                    if (nw && pos==want[nw-1].dx+want[nw-1].len && col==want[nw-1].s0+dir*want[nw-1].len) want[nw-1].len++;
                    else want[nw++]=(lspc_piece_t){(int16_t)pos,(int8_t)col,1};
                }
            }
            table<<=1;
            col+=dir;
        }
        lspc_run_t u={0,16,16,(int16_t)x,0,0,1,(uint8_t)zx,0,(uint8_t)flip,0};
        int ng=lspc_run_pieces(&u,got);
        if (ng!=nw || (ng>0)!=lspc_run_visible(&u) || memcmp(got,want,(size_t)nw*sizeof *got)) bad++;
    }
    printf("pieces: %d of %d (x, zx, flip) differ from draw_sprites' pixel loop\n",bad,0x200*32);
    return bad;
}
static int same_rects(const lspc_rect_t *a,const lspc_rect_t *b,int n) {
    for (int i=0;i<n;i++,a++,b++)
        if (a->x0!=b->x0||a->y0!=b->y0||a->x1!=b->x1||a->y1!=b->y1||a->s0!=b->s0||a->t0!=b->t0||a->dsdx!=b->dsdx||a->dtdy!=b->dtdy
            ||a->pal!=b->pal||a->fix!=b->fix||a->code!=b->code) return 0;
    return 1;
}
/* test_lspc ROOT N: N made-up logs of raster writes (SCB4 and SCB3 of a few chain heads, as turfmast's IRQ2 writes
 * them, at random lines and with random words) on each frame's VRAM: the line path's rectangles against the sprite
 * path's, with runs and with jobs */
static uint32_t rnd_s=1;
static uint32_t rnd(uint32_t n) {rnd_s^=rnd_s<<13;rnd_s^=rnd_s>>17;rnd_s^=rnd_s<<5;return rnd_s%n;}
extern uint32_t lspc_rst_stat[2];
static int raster_fuzz(const char *name,const uint16_t *vram,const lspc_state_t *st,int count,const uint8_t *zoomy,const uint8_t *blank) {
    static uint16_t v[3][KOF_FRAME_VRAM_WORDS];static lspc_write_t w[1024];int bad=0;
    for (int k=0;k<count;k++) {
        memcpy(v[0],vram,sizeof v[0]);
        int heads[3],nh=1+(int)rnd(3),nw=0;
        for (int i=0;i<nh;i++) {int n=1+(int)rnd(379);if (rnd(3)) while (n>1 && (v[0][0x8200+n]&0x40)) n--;heads[i]=n;}
        if (!rnd(3)) v[0][0x8200+heads[0]]=(uint16_t)(v[0][0x8200+heads[0]]&0x40);   /* (without rows at the start) */
        memcpy(v[1],v[0],sizeof v[0]);memcpy(v[2],v[0],sizeof v[0]);
        int step=1+(int)rnd(4),l=16+(int)rnd(100),x=(int)rnd(0x200)<<7,dx=(int)rnd(400)-200;
        for (;l<240 && nw<1000;l+=step) {
            for (int i=0;i<nh;i++) {
                unsigned a=0x8400u+(unsigned)heads[i];uint16_t d=(uint16_t)(x+=dx);
                if (!rnd(40)) {a-=0x200;d=(uint16_t)((rnd(0x200)<<7)|(v[1][a]&0x40)|rnd(rnd(4)?12:0x21));}
                w[nw++]=(lspc_write_t){(int16_t)l,LSPC_W_VRAM,(uint16_t)a,d,v[1][a]};v[1][a]=d;
            }
            if (!rnd(30)) l+=(int)rnd(60);
        }
        memcpy(v[1],v[0],sizeof v[0]);
        lspc_state_t s0=*st,s1=*st,s2=*st;s0.vram=v[0];s1.vram=v[1];s2.vram=v[2];
        nref_fill[0]=nref_fill[1]=0;
        int a=lspc_build_path(&s1,w,nw,zoomy,ntiles-1,blank,ref_sink,NULL,ref,-1);
        int b=lspc_build_path(&s0,w,nw,zoomy,ntiles-1,blank,ref_sink,NULL,NULL,0);
        int c=lspc_build(&s2,w,nw,zoomy,ntiles-1,blank,rects,200000);
        if (a<0 || b<0 || c<0 || nref_fill[0]!=nref_fill[1] || c!=nref_fill[0] || !same_rects(ref[0],ref[1],c) || !same_rects(rects,ref[0],c)
            || memcmp(v[0],v[1],sizeof v[0]) || memcmp(v[0],v[2],sizeof v[0])) {
            if (!bad++) fprintf(stderr,"%s: raster log %d (heads %d %d %d of %d, %d writes): line path %d, runs %d, jobs %d\n",name,k,heads[0],heads[1],heads[2],nh,nw,nref_fill[0],nref_fill[1],c);
        }
    }
    return bad;
}
int main(int argc,char **argv) {
    const int fuzz=argc>2?atoi(argv[2]):0;
    const char *root=argc>1?argv[1]:".";char p[512];size_t n;
    snprintf(p,sizeof p,"%s/romfs/sprites.pak",root);pak=load(p,&n);
    if (be32(pak)!=KOF_SPR_MAGIC) return 1;
    ntiles=be32(pak+4);nblocks=be32(pak+12);
    snprintf(p,sizeof p,"%s/romfs/zoomy.bin",root);uint8_t *zoomy=load(p,&n);
    lspc_init(zoomy);   /* as on the N64: the zrun tables and the fix layer cache */
    snprintf(p,sizeof p,"%s/romfs/fix.bin",root);uint8_t *fix=load(p,&n);
    snprintf(p,sizeof p,"%s/romfs/palette_lut.bin",root);uint8_t *lut=load(p,&n);
    static uint8_t blank[2][512];
    for (int s=0;s<2;s++) for (int c=0;c<4096;c++) {
        int z=1;for (int i=0;i<32;i++) if (fix[(s*4096+c)*32+i]) z=0;
        if (z) blank[s][c>>3]|=(uint8_t)(1<<(c&7));
    }
    snprintf(p,sizeof p,"%s/romfs/frames.txt",root);uint8_t *names=load(p,&n);names=realloc(names,n+1);names[n]=0;
    int fails=pieces_check()!=0,frames=0;
    for (char *name=strtok((char*)names,"\n");name;name=strtok(NULL,"\n")) {
        snprintf(p,sizeof p,"%s/romfs/frames/%s.kfr",root,name);uint8_t *fr=load(p,&n);
        if (n<KOF_FRAME_HEAD_BYTES) {fprintf(stderr,"%s: size\n",name);return 1;}
        static uint16_t vram[KOF_FRAME_VRAM_WORDS],pal[KOF_FRAME_PAL_WORDS];
        for (unsigned i=0;i<KOF_FRAME_VRAM_WORDS;i++) vram[i]=(uint16_t)(fr[8+2*i]<<8|fr[9+2*i]);
        const uint8_t *q=fr+8+2*KOF_FRAME_VRAM_WORDS;
        for (unsigned i=0;i<KOF_FRAME_PAL_WORDS;i++) pal[i]=(uint16_t)(q[2*i]<<8|q[2*i+1]);
        q+=2*KOF_FRAME_PAL_WORDS;
        lspc_state_t st={vram,q[1],q[2],q[0],0,0,0,0,0,{0},0};int shadow=q[3];q+=8;
        int nw=(int)be32(q);q+=4;
        if (KOF_FRAME_HEAD_BYTES+8u*(unsigned)nw!=n) {fprintf(stderr,"%s: size\n",name);return 1;}
        static lspc_write_t w[1<<17];
        if (nw>(1<<17)) return 1;
        for (int i=0;i<nw;i++,q+=8) w[i]=(lspc_write_t){(int16_t)(q[0]<<8|q[1]),q[2],(uint16_t)(q[4]<<8|q[5]),(uint16_t)(q[6]<<8|q[7]),0};
        if (fuzz) fails+=raster_fuzz(name,vram,&st,fuzz,zoomy,blank[st.fix_source?0:1])!=0;
        /* the line-by-line path (MAME's order), the span path with its runs all worked out on the CPU and the span
         * path with jobs (lspc_build: the jobs worked out into runs as the RSP does it) must give the same rectangles */
        static uint16_t vram0[KOF_FRAME_VRAM_WORDS],vram1[KOF_FRAME_VRAM_WORDS];nref_fill[0]=nref_fill[1]=0;
        memcpy(vram0,vram,sizeof vram);memcpy(vram1,vram,sizeof vram);
        lspc_state_t st0=st,st1=st;st0.vram=vram0;st1.vram=vram1;
        /* the span path first, with lspc_state_t.follows when this frame is the capture's next one (the build
         * before it was the previous frame's last; lspc.c, built with LSPC_CHECK_FOLLOWS, stops if its fix layer
         * cache is taken by continuity for another map) */
        {static char last[64];static long lastn=-2;const char *d=name+strlen(name);while (d>name && d[-1]>='0' && d[-1]<='9') d--;
         long k=strtol(d,NULL,10);size_t pl=(size_t)(d-name);
         st1.follows=pl<sizeof last && k==lastn+1 && !strncmp(last,name,pl) && last[pl]==0;
         if (pl<sizeof last) {memcpy(last,name,pl);last[pl]=0;lastn=k;} else lastn=-2;}
        int ncpu=lspc_build_path(&st1,w,nw,zoomy,ntiles-1,blank[st.fix_source?0:1],ref_sink,NULL,ref,-1);
        int nref=lspc_build_path(&st0,w,nw,zoomy,ntiles-1,blank[st.fix_source?0:1],ref_sink,NULL,NULL,0);
        int nr=lspc_build(&st,w,nw,zoomy,ntiles-1,blank[st.fix_source?0:1],rects,200000);
        if (nr<0 || nref<0 || ncpu<0) {fprintf(stderr,"%s: too many rectangles\n",name);return 1;}
        nref=nref_fill[0];ncpu=nref_fill[1];
        if (nr!=nref || !same_rects(rects,ref[0],nr) || ncpu!=nref || !same_rects(ref[1],ref[0],nr) || memcmp(vram,vram0,sizeof vram)
            || memcmp(vram1,vram0,sizeof vram) || st.aa_disabled!=st0.aa_disabled) {
            fprintf(stderr,"%s: line path %d rectangles, span path %d, with jobs %d (or a different one)\n",name,nref,ncpu,nr);fails++;
        }
        static uint16_t idx[LSPC_SCREEN_H][LSPC_SCREEN_W];
        for (int y=0;y<LSPC_SCREEN_H;y++) for (int x=0;x<LSPC_SCREEN_W;x++) idx[y][x]=0xfff;
        for (int k=0;k<nr;k++) {
            const lspc_rect_t *r=&rects[k];
            const uint8_t *t=r->fix?fix+((st.fix_source?0:4096)+r->code)*32:sprite_tile(r->code);
            int pitch=r->fix?4:8;
            for (int y=r->y0;y<r->y1;y++) for (int x=r->x0;x<r->x1;x++) {
                if (x<0||x>=LSPC_SCREEN_W||y<0||y>=LSPC_SCREEN_H) continue;
                int s=r->s0+r->dsdx*(x-r->x0),tt=r->t0+r->dtdy*(y-r->y0);
                int c=t[tt*pitch+s/2];c=(s&1)?c&15:c>>4;
                if (c) idx[y][x]=(uint16_t)(r->pal*16+c);
            }
        }
        snprintf(p,sizeof p,"%s/build/expected/%s.rgb",root,name);uint8_t *exp=load(p,&n);
        int bad=0,fx=-1,fy=-1;
        static uint8_t got[LSPC_SCREEN_H*LSPC_SCREEN_W*3];
        int wi=0;
        for (int y=0;y<LSPC_SCREEN_H;y++) for (int x=0;x<LSPC_SCREEN_W;x++) {
            if (x==0) for (;wi<nw && w[wi].line<=y+LSPC_FIRST_LINE;wi++) if (w[wi].kind==LSPC_W_PALETTE) pal[w[wi].addr&0xfff]=w[wi].data;
            uint16_t pw=pal[idx[y][x]];int col=(pw>>15)+(shadow?2:0);
            int rr=((pw>>14)&1)|((pw>>7)&0x1e),gg=((pw>>13)&1)|((pw>>3)&0x1e),bb=((pw>>12)&1)|((pw<<1)&0x1e);
            const uint8_t *e=exp+(y*LSPC_SCREEN_W+x)*3;uint8_t *g=got+(y*LSPC_SCREEN_W+x)*3;
            g[0]=lut[col*32+rr];g[1]=lut[col*32+gg];g[2]=lut[col*32+bb];
            if (e[0]!=lut[col*32+rr]||e[1]!=lut[col*32+gg]||e[2]!=lut[col*32+bb]) {if (!bad) {fx=x;fy=y;}bad++;}
        }
        printf("%s: %d rects, %d of %d pixels differ%s",name,nr,bad,LSPC_SCREEN_W*LSPC_SCREEN_H,bad?"":" (equal)\n");
        if (bad) printf(" first at %d,%d (pen %03x)\n",fx,fy,idx[fy][fx]);
        if (bad) {snprintf(p,sizeof p,"%s/build/host/%s.rgb",root,name);FILE *f=fopen(p,"wb");if (f) {fwrite(got,1,sizeof got,f);fclose(f);}}
        fails+=bad!=0;frames++;
        free(fr);free(exp);
    }
    printf("raster pictures: %u taken in one pass, %u by the general path\n",lspc_rst_stat[0],lspc_rst_stat[1]);
    printf("%d of %d frames equal to MAME\n",frames-fails,frames);
    return fails!=0;
}
