/* C-ROM -> rom:/sprites.pak (src/sprite_pack.h, docs/VIDEO.md).
 *
 * The sprite region is MAME 0.264's (tools/game.py): ROM_LOAD16_BYTE of the
 * pairs c1/c2, c3/c4, c5/c6, c7/c8 (even byte from the odd-numbered file), pair
 * p at p * 2 * size(c1) (kof98: 16 MiB a pair; pulstar: 8 MiB, the last pair 4
 * MiB). With --tiles N the pack holds N tiles: MAME's sprite address mask + 1
 * (neosprite_base_device::get_region_mask, the region rounded up to a power of
 * two), the tiles past the region's end zero as in MAME's resized buffer. A tile is 0x80 bytes of it; its pixel (x, y) is MAME's
 * neosprite_optimized_device::optimize_helper: bytes 0x40..0x43 | y<<2 for
 * x 0..7 and 0x00..0x03 | y<<2 for x 8..15, bit (x & 7) of each, planes
 * 3,2,1,0 from bytes +3,+1,+2,+0. Written as CI4 (two pixels a byte, left in
 * the high nibble), compressed in LZ4 blocks (tools/lz4opt.c's optimal parse),
 * every block decoded back before it is written.
 *
 * build_sprites [--tiles N] OUT C1 C2 ... C8 [first_block block_count]  (a part: tools/build_sprites.py) */
#define main lz4opt_main
#include "lz4opt.c"
#undef main
#include "../src/lz4_block.h"
#include "../src/sprite_pack.h"

static uint8_t *load(const char *p,size_t *n) {
    FILE *f=fopen(p,"rb");if (!f) {perror(p);exit(1);}
    fseek(f,0,SEEK_END);*n=(size_t)ftell(f);fseek(f,0,SEEK_SET);
    uint8_t *b=malloc(*n);if (fread(b,1,*n,f)!=*n) exit(1);fclose(f);return b;
}
static void be32(uint8_t *p,uint32_t v) {p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;}
int main(int argc,char **argv) {
    size_t want_tiles=0;
    if (argc>2 && !strcmp(argv[1],"--tiles")) {want_tiles=strtoul(argv[2],0,0);argc-=2;argv+=2;}
    const int pairs=argc==4?1:4;   /* (turfmast: one pair of C ROMs) */
    if (argc!=4 && argc!=10 && argc!=12) {fprintf(stderr,"usage: build_sprites [--tiles N] OUT C1 C2 | C1..C8 [first count]\n");return 2;}
    size_t sz[8]={0};uint8_t *c[8];
    for (int i=0;i<2*pairs;i++) {c[i]=load(argv[2+i],&sz[i]);if (sz[i]!=sz[i&~1] || sz[i]>sz[0]) return 1;}
    size_t region=pairs==1?2*sz[0]:(size_t)3*2*sz[0]+2*sz[6],tiles=region/0x80;
    if (want_tiles) {if (want_tiles<tiles) {fprintf(stderr,"--tiles %zu: the region has %zu\n",want_tiles,tiles);return 1;} tiles=want_tiles;}
    uint8_t *reg=calloc(tiles,0x80);
    for (int p=0;p<pairs;p++) for (size_t k=0;k<sz[2*p];k++) {reg[(size_t)p*2*sz[0]+2*k]=c[2*p][k];reg[(size_t)p*2*sz[0]+2*k+1]=c[2*p+1][k];}
    size_t blocks=tiles/KOF_SPR_BLOCK_TILES,first=0,count=blocks;
    if (argc==12) {first=strtoul(argv[10],0,0);count=strtoul(argv[11],0,0);if (first+count>blocks) count=blocks-first;}
    FILE *o=fopen(argv[1],"wb");if (!o) {perror(argv[1]);return 1;}
    static uint8_t blk[KOF_SPR_BLOCK_BYTES],chk[KOF_SPR_BLOCK_BYTES];
    if (argc!=12) {   /* whole pack: header and offsets are written by the part merger otherwise */
        uint8_t h[16];be32(h,KOF_SPR_MAGIC);be32(h+4,(uint32_t)tiles);be32(h+8,KOF_SPR_BLOCK_TILES);be32(h+12,(uint32_t)blocks);
        fwrite(h,1,16,o);
    }
    uint8_t *lens=malloc(count*4);size_t total=0;
    FILE *data=tmpfile();
    for (size_t b=first;b<first+count;b++) {
        for (size_t t=0;t<KOF_SPR_BLOCK_TILES;t++) {
            const uint8_t *src=reg+(b*KOF_SPR_BLOCK_TILES+t)*0x80;uint8_t *dst=blk+t*KOF_SPR_TILE_BYTES;
            for (int y=0;y<16;y++) for (int x=0;x<16;x++) {
                int base=(x<8?0x40:0x00)|y<<2,bit=x&7;
                int v=((src[base|3]>>bit)&1)<<3|((src[base|1]>>bit)&1)<<2|((src[base|2]>>bit)&1)<<1|((src[base|0]>>bit)&1);
                uint8_t *d=dst+y*8+x/2;
                if (x&1) *d=(uint8_t)((*d&0xf0)|v); else *d=(uint8_t)(v<<4);
            }
        }
        memcpy(in,blk,KOF_SPR_BLOCK_BYTES);
        size_t n=compress(KOF_SPR_BLOCK_BYTES);
        const uint8_t *w=out;
        if (n>=KOF_SPR_BLOCK_BYTES) {n=KOF_SPR_BLOCK_BYTES;w=blk;}
        else if (!lz4_block_decode(chk,KOF_SPR_BLOCK_BYTES,out,n) || memcmp(chk,blk,KOF_SPR_BLOCK_BYTES)) {fprintf(stderr,"block %zu does not decode\n",b);return 1;}
        fwrite(w,1,n,data);be32(lens+(b-first)*4,(uint32_t)n);total+=n;
    }
    if (argc!=12) {
        uint8_t v[4];uint32_t off=16+4*(uint32_t)(blocks+1);
        for (size_t b=0;b<=blocks;b++) {be32(v,off);fwrite(v,1,4,o);if (b<blocks) off+=(uint32_t)lens[b*4]<<24|(uint32_t)lens[b*4+1]<<16|(uint32_t)lens[b*4+2]<<8|lens[b*4+3];}
    } else fwrite(lens,1,count*4,o);
    rewind(data);uint8_t buf[65536];size_t r;
    while ((r=fread(buf,1,sizeof buf,data))>0) fwrite(buf,1,r,o);
    fclose(o);
    fprintf(stderr,"%zu blocks, %zu bytes of %zu (%.1f%%)\n",count,total,count*(size_t)KOF_SPR_BLOCK_BYTES,100.0*total/(count*(double)KOF_SPR_BLOCK_BYTES));
    return 0;
}
