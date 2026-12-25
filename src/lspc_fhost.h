/* The host's check of item_job's records (lane B 15; src/lspc.c, NATIVE_XCF=-DLSPC_FUSED_HOST): every job item
 * both ways, each on its own copy of src/rdp_lspc.c's record state (rdp_lspc_rec.h) with a sprite cache of its own
 * that only logs: A as before (item_job_slow: the job, then rdp_lspc_job, copied here from src/rdp_lspc.c), B as the
 * N64 build takes it (item_rects when the room holds 9 records, else as A). Compared after each item: the result,
 * the record count, the records, the pins table, the palette numbering and the cache's log of pins (codes, in
 * order). LSPC_FHOST_FAIL=n: the n-th pin of each picture fails (both copies alike); LSPC_FHOST_ROOM=n: a picture's
 * records start n short of the room's end (the room check, and the slow way past it). Included once, by lspc.c. */
#include <stdio.h>
#include <stdlib.h>
#ifndef LSPC_FHOST_ROOM
#define LSPC_FHOST_ROOM RDP_REC_CAP_JOBS
#endif
typedef struct {uint64_t recs[RDP_REC_CAP_JOBS*4];int nrec,kpal;rdp_pin_t pins[64];int16_t remap[256];uint8_t used[256];
                uint32_t log[4096];int nlog,npin;} fh_state_t;
static fh_state_t fh[2],*fh_cur;
static unsigned long fh_items,fh_fast,fh_fails,fh_full,fh_frames;
uint64_t *rdp_recs;int rdp_nrec;rdp_pin_t rdp_pins[64];uint32_t rdp_pin_tag;int16_t *rdp_remap;uint8_t *rdp_used_pal;int *rdp_kpal;
uint32_t rdp_zoomy_addr=0x100000,rdp_zrun_addr=0x200000;
/* the sprite cache: the block's place from its number, the pin logged; LSPC_FHOST_FAIL: that pin fails */
const uint8_t *spr_cache_pin(uint32_t code) {
    fh_state_t *h=fh_cur;
    if (h->nlog<4096) h->log[h->nlog]=code;
    h->nlog++;
#ifdef LSPC_FHOST_FAIL
    if (h->nlog==LSPC_FHOST_FAIL) return NULL;
#endif
    return (const uint8_t *)(uintptr_t)(0x10000000u+(code/KOF_SPR_BLOCK_TILES)*KOF_SPR_BLOCK_BYTES);
}
/* src/rdp_lspc.c's rdp_lspc_job (KOF_RECTS_JOBS), as it is there */
bool rdp_lspc_job(void *ctx,const lspc_job_t *j) {
    (void)ctx;
    if (!j) return true;
    int nt=j->visible?j->ntiles:0,nr=(nt+3)/4+1;
    if (rdp_nrec>RDP_REC_CAP_JOBS-nr) return false;
    rdp_word_t *c=(rdp_word_t*)(rdp_recs+4*rdp_nrec);
    uint32_t lb=~0u,la=0;
    for (int i=0;i<nt;i+=4) {
        for (int t=0;t<4;t++) {
            if (i+t>=nt) {c[2*t]=0x80000000u;c[2*t+1]=0;continue;}
            const lspc_tile_t *e=&j->tile[i+t];
            uint32_t addr=rdp_tile_addr(lspc_tile_code(e),&lb,&la);
            if (!addr) return false;
            c[2*t]=0xA0000000u|(uint32_t)e->tile<<24|addr;
            c[2*t+1]=e->bw|(uint32_t)rdp_rpal(e->pal)<<20;
        }
        c+=8;
    }
    rdp_job_header(c,j->visible,j->n,j->x,j->y,j->s0,j->s1,j->zx,j->zoom_y,j->rows);
    rdp_nrec+=nr;
    return true;
}
static void fh_in(fh_state_t *h) {fh_cur=h;rdp_recs=h->recs;rdp_nrec=h->nrec;rdp_kpal=&h->kpal;rdp_remap=h->remap;rdp_used_pal=h->used;memcpy(rdp_pins,h->pins,sizeof rdp_pins);}
static void fh_out(fh_state_t *h) {h->nrec=rdp_nrec;memcpy(h->pins,rdp_pins,sizeof rdp_pins);}
static void lspc_fhost_frame(void) {
    fh_frames++;
    for (int k=0;k<2;k++) {
        fh_state_t *h=&fh[k];
        h->nrec=RDP_REC_CAP_JOBS-LSPC_FHOST_ROOM;h->kpal=0;h->nlog=0;
        memset(h->pins,0,sizeof h->pins);for (int i=0;i<256;i++) h->remap[i]=-1;
    }
    rdp_pin_tag=(uint32_t)(fh_frames&0xfffff)<<12|1u;
}
__attribute__((destructor)) static void lspc_fhost_pr(void) {
    fprintf(stderr,"LSPC FUSED items %lu, the fused way %lu, failed pins %lu, room full %lu, pictures %lu: all equal\n",fh_items,fh_fast,fh_fails,fh_full,fh_frames);
}
static void lspc_fhost_item(const lspc_state_t *st,const item_t *it,int s0,int s1,const uint8_t *zoomy,uint32_t code_mask) {
    lspc_job_sink_t js=job_sink;
    fh_items++;const int nl0=fh[0].nlog;
    fh_in(&fh[0]);job_sink=rdp_lspc_job;bool ra=item_job_slow(st,it,s0,s1,zoomy,code_mask);job_sink=js;fh_out(&fh[0]);
    const int n0=fh[1].nrec;
    fh_in(&fh[1]);bool rb;
    if (rdp_nrec<=RDP_REC_CAP_JOBS-9) {fh_fast++;rb=item_rects(st,it,s0,s1,zoomy,code_mask,0);}
    else {job_sink=rdp_lspc_job;rb=item_job_slow(st,it,s0,s1,zoomy,code_mask);job_sink=js;}
    fh_out(&fh[1]);
    fh_fails+=!ra;fh_full+=!ra && fh[0].nlog==nl0;
    fh_state_t *a=&fh[0],*b=&fh[1];
    int nl=a->nlog<4096?a->nlog:4096;
    if (ra!=rb || a->nrec!=b->nrec || a->kpal!=b->kpal || a->nlog!=b->nlog || memcmp(a->log,b->log,(size_t)nl*4)
        || memcmp(a->pins,b->pins,sizeof a->pins) || memcmp(a->remap,b->remap,sizeof a->remap) || memcmp(a->used,b->used,(size_t)a->kpal)
        || (ra && memcmp(a->recs+4*n0,b->recs+4*n0,(size_t)(a->nrec-n0)*32))) {
        fprintf(stderr,"LSPC FUSED differs: picture %lu sprite %u ret %d/%d nrec %d/%d pins logged %d/%d\n",fh_frames,(unsigned)(it->n&0x1ff),(int)ra,(int)rb,a->nrec,b->nrec,a->nlog,b->nlog);
        exit(3);
    }
}
