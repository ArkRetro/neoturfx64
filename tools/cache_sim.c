/* Host model of the sprite block cache (src/spr_cache.c, docs/VIDEO.md) over
 * a list of captured frames, in order (consecutive MAME frames: the cache
 * carries over as in the cartridge). For each frame: the 8 KiB blocks its
 * sprite rectangles use (src/lspc.c, as the cartridge builds them), the ones
 * the cache must read and decode (same slot choice as spr_cache.c), and the
 * ones that were not already used by the rectangles the previous frame's end
 * state gives with no writes (what the video RAM tells about the next
 * picture before the 68K's writes of this one).
 *
 *   cache_sim <root> [slots]     root: romfs/ and frames.txt as tools/test_lspc
 * One line per frame: name used misses decode_lz4_bytes unpredicted
 * (CACHE_SIM_BLOCKS=1: each miss's block on stderr). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/lspc.h"
#include "../src/sprite_pack.h"
#include "../src/frame_file.h"
static uint8_t *load(const char *p,size_t *n) {
    FILE *f=fopen(p,"rb");if (!f) {perror(p);exit(1);}
    fseek(f,0,SEEK_END);*n=(size_t)ftell(f);fseek(f,0,SEEK_SET);
    uint8_t *b=malloc(*n?*n:1);if (fread(b,1,*n,f)!=*n) exit(1);fclose(f);return b;
}
static uint32_t be32(const uint8_t *p) {return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static lspc_rect_t rects[200000];
/* spr_cache.c's slots */
static int nslots,hand;static int32_t *slot_block;static uint32_t *slot_frame,frame_no=1;static int16_t *block_slot;
static int need(uint32_t b) {
    int s=block_slot[b];
    if (s>=0) {slot_frame[s]=frame_no;return 0;}
    int best=-1;
    for (int k=0;k<nslots;k++) {
        int i=(hand+k)%nslots;
        if (slot_block[i]<0 || slot_frame[i]+1<frame_no) {best=i;break;}
    }
    if (best<0) {fprintf(stderr,"no free slot\n");exit(1);}
    hand=(best+1)%nslots;
    if (slot_block[best]>=0) block_slot[slot_block[best]]=-1;
    slot_block[best]=(int32_t)b;slot_frame[best]=frame_no;block_slot[b]=(int16_t)best;
    return 1;
}
int main(int argc,char **argv) {
    const char *root=argc>1?argv[1]:".";char p[512];size_t n;
    nslots=argc>2?atoi(argv[2]):3072;
    snprintf(p,sizeof p,"%s/romfs/sprites.pak",root);uint8_t *pak=load(p,&n);
    if (be32(pak)!=KOF_SPR_MAGIC) return 1;
    uint32_t ntiles=be32(pak+4),nblocks=be32(pak+12);
    snprintf(p,sizeof p,"%s/romfs/zoomy.bin",root);uint8_t *zoomy=load(p,&n);
    snprintf(p,sizeof p,"%s/romfs/fix.bin",root);uint8_t *fix=load(p,&n);
    static uint8_t blank[2][512];
    for (int s=0;s<2;s++) for (int c=0;c<4096;c++) {
        int z=1;for (int i=0;i<32;i++) if (fix[(s*4096+c)*32+i]) z=0;
        if (z) blank[s][c>>3]|=(uint8_t)(1<<(c&7));
    }
    slot_block=malloc(4*nslots);slot_frame=calloc(nslots,4);block_slot=malloc(2*nblocks);
    for (int i=0;i<nslots;i++) slot_block[i]=-1;
    for (uint32_t i=0;i<nblocks;i++) block_slot[i]=-1;
    uint32_t *seen=calloc(nblocks,4),*pred=calloc(nblocks,4),*ever=calloc(nblocks,4);
    snprintf(p,sizeof p,"%s/romfs/frames.txt",root);uint8_t *names=load(p,&n);names=realloc(names,n+1);names[n]=0;
    long tot_used=0,tot_miss=0,tot_unpred=0,distinct=0;int frames=0;
    for (char *name=strtok((char*)names,"\n");name;name=strtok(NULL,"\n")) {
        snprintf(p,sizeof p,"%s/romfs/frames/%s.kfr",root,name);uint8_t *fr=load(p,&n);
        static uint16_t vram[KOF_FRAME_VRAM_WORDS],vram0[KOF_FRAME_VRAM_WORDS];
        for (unsigned i=0;i<KOF_FRAME_VRAM_WORDS;i++) vram[i]=(uint16_t)(fr[8+2*i]<<8|fr[9+2*i]);
        const uint8_t *q=fr+8+2*KOF_FRAME_VRAM_WORDS+2*KOF_FRAME_PAL_WORDS;
        lspc_state_t st={vram,q[1],q[2],q[0]};q+=8;
        int nw=(int)be32(q);q+=4;
        static lspc_write_t w[1<<17];
        for (int i=0;i<nw;i++,q+=8) w[i]=(lspc_write_t){(int16_t)(q[0]<<8|q[1]),q[2],(uint16_t)(q[4]<<8|q[5]),(uint16_t)(q[6]<<8|q[7]),0};
        /* the previous end state with no writes (the counter as in the previous picture) */
        memcpy(vram0,vram,sizeof vram);
        lspc_state_t s0=st;s0.vram=vram0;
        int n0=lspc_build(&s0,w,0,zoomy,ntiles-1,blank[st.fix_source?0:1],rects,200000);
        for (int k=0;k<n0;k++) if (!rects[k].fix) pred[rects[k].code/KOF_SPR_BLOCK_TILES]=frame_no;
        int nr=lspc_build(&st,w,nw,zoomy,ntiles-1,blank[st.fix_source?0:1],rects,200000);
        if (nr<0 || n0<0) {fprintf(stderr,"%s: too many rectangles\n",name);return 1;}
        int used=0,miss=0,unpred=0;long bytes=0;
        for (int k=0;k<nr;k++) {
            if (rects[k].fix) continue;
            uint32_t b=rects[k].code/KOF_SPR_BLOCK_TILES;
            if (seen[b]==frame_no) continue;
            seen[b]=frame_no;used++;
            if (!ever[b]) {ever[b]=1;distinct++;}
            if (need(b)) {if (getenv("CACHE_SIM_BLOCKS")) fprintf(stderr,"%s miss %u\n",name,b);miss++;bytes+=be32(pak+20+4*b)-be32(pak+16+4*b);if (pred[b]!=frame_no) unpred++;}
        }
        printf("%s %d %d %ld %d\n",name,used,miss,bytes,unpred);
        tot_used+=used;tot_miss+=miss;tot_unpred+=unpred;frames++;frame_no++;
        free(fr);
    }
    fprintf(stderr,"%d frames, %d slots: %ld blocks used, %ld misses, %ld not in the previous end state, %ld distinct blocks\n",
            frames,nslots,tot_used,tot_miss,tot_unpred,distinct);
    return 0;
}
