#ifndef KOF_RDP_LSPC_REC_H
#define KOF_RDP_LSPC_REC_H
/* src/rdp_lspc.c's record state for the RSP's rectangles (KOF_RECTS_RSP), shared with src/lspc.c's item_job, which
 * writes a job's records itself (its walk and rdp_lspc_job in one loop: no job in between; lane B 15). The same
 * definitions rdp_lspc.c uses: it includes this. N64, and the host's check of lspc.c (src/lspc_fhost.h). */
#ifdef N64
#include <libdragon.h>
#else   /* the host check (src/lspc_fhost.h) */
#define PhysicalAddr(p) ((uint32_t)(uintptr_t)(p))
#endif
#include "lspc.h"
#include "spr_cache.h"
#include "sprite_pack.h"
typedef uint32_t __attribute__((may_alias)) rdp_word_t;
/* a pinned block (rdp_lspc.c) */
typedef struct {uint32_t key,addr;} rdp_pin_t;
/* the record room of a picture with jobs (KOF_RECTS_JOBS: 2 halves of 8192 records; rdp_lspc.c checks it) */
#define RDP_REC_CAP_JOBS (8192/2)
/* (their sections as rdp_lspc.c places them: not small data, which a GP-relative access would assume) */
extern LSPC_HOT_DATA(2) uint64_t *rdp_recs;
extern LSPC_HOT_DATA(2) int rdp_nrec;
extern LSPC_HOT_DATA(3) rdp_pin_t rdp_pins[64];
extern LSPC_HOT_DATA(2) uint32_t rdp_pin_tag;
extern LSPC_HOT_DATA(2) int16_t *rdp_remap;
extern LSPC_HOT_DATA(2) uint8_t *rdp_used_pal;
extern LSPC_HOT_DATA(2) int *rdp_kpal;
extern LSPC_HOT_DATA(2) uint32_t rdp_zoomy_addr,rdp_zrun_addr;
bool rdp_lspc_job(void *ctx,const lspc_job_t *j);
/* the palette renumbered as it first appears */
static inline int rdp_rpal(int p) {
    int r=rdp_remap[p];
    if (r<0) {r=rdp_remap[p]=(int16_t)*rdp_kpal;rdp_used_pal[(*rdp_kpal)++]=(uint8_t)p;}
    return r;
}
/* the address of a sprite tile's group of 4 (code & ~3), its block pinned: the blocks this frame has pinned, by
 * block number mod 64 (1 KB that stays in the data cache), are not asked for again (spr_cache_need would only pin
 * them again); 0: the cache is full */
static inline uint32_t rdp_tile_addr(uint32_t code,uint32_t *lb,uint32_t *la) {
    uint32_t b=code/KOF_SPR_BLOCK_TILES;
    if (b!=*lb) {
        rdp_pin_t *p=&rdp_pins[b&63];
        const uint32_t k=rdp_pin_tag|(b>>6)<<1;
        if (p->key!=k) {
            const uint8_t *blk=spr_cache_pin(code);
            if (!blk) return 0;
            p->key=k;p->addr=PhysicalAddr(blk);
        }
        *lb=b;*la=p->addr;
    }
    return *la+((code&~3u)%KOF_SPR_BLOCK_TILES)*KOF_SPR_TILE_BYTES;
}
/* a job's header record (rsp_rects.S), as rdp_lspc_job writes it */
static inline void rdp_job_header(rdp_word_t *c,bool visible,unsigned n,int x,int y,int s0,int s1,int zx,int zoom_y,int rows) {
    c[0]=0xC0000000u|(uint32_t)visible<<16|n;
    c[1]=(uint32_t)(uint16_t)x<<16|(uint16_t)y;
    c[2]=(uint32_t)(uint16_t)s0<<16|(uint16_t)s1;
    c[3]=(uint32_t)zx<<24|(uint32_t)zoom_y<<16|(uint32_t)((rows==0 || rows>=0x20)?0x200:rows*0x10);
    c[4]=rdp_zoomy_addr+((uint32_t)zoom_y<<8);
    c[5]=rdp_zrun_addr+((uint32_t)zoom_y<<9);
}
#endif
