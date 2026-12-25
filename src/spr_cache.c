#include <libdragon.h>
#include <malloc.h>
#include <string.h>
#include "spr_cache.h"
#include "sprite_pack.h"
#include "lz4_block.h"
#include "lspc.h"
#include "blk_pack.h"
#include "blk_read.h"
#include "native/feed_poll.h"
/* src/spr_cache.h */
LSPC_HOT_DATA(2) spr_cache_stats_t spr_cache_stats;
static uint32_t rom,ntiles,nblocks,*offsets;
static LSPC_HOT_DATA(2) int16_t *block_slot;
static int nslots,hand;
static LSPC_HOT_DATA(2) int32_t *slot_block;
static LSPC_HOT_DATA(2) uint32_t *slot_frame,frame_no;
static int npinned;   /* the slots with a block and this frame's number (spr_cache_pinned) */
static LSPC_HOT_DATA(2) uint8_t *slots,*staging[2];
static uint32_t *pending;static int npending;
static uint8_t *slot_held;static int nheld;static bool hold_armed;   /* spr_cache_hold */
/* rom:/sprites.pak (src/sprite_pack.h: lane B's LZ4 blocks) or a block pack of the same tiles (src/blk_pack.h:
 * libdragon's level 2, kof98.z64), whose decoder may write 8 bytes past a block: then each slot has SLOT_PAD more */
static blk_pack_t blk;static bool use_blk;
#define SLOT_PAD 16
static LSPC_HOT_DATA(2) uint32_t slot_bytes;

bool spr_cache_init(const char *path,int count) {
    rom=dfs_rom_addr(path);
    if (!rom) {debugf("KOF ERROR: %s not in the DFS\n",path);return false;}
    uint32_t *h=malloc_uncached(16);
    dma_read(h,rom,16);
    use_blk=h[0]==BLK_MAGIC;
    if (use_blk) {
        free_uncached(h);
        if (!blk_open(&blk,path) || blk.bs!=KOF_SPR_BLOCK_BYTES) {debugf("KOF ERROR: %s is not a pack of %u-byte blocks\n",path,KOF_SPR_BLOCK_BYTES);return false;}
        nblocks=blk.nb;ntiles=nblocks*KOF_SPR_BLOCK_TILES;
    } else {
        if (h[0]!=KOF_SPR_MAGIC || h[2]!=KOF_SPR_BLOCK_TILES) {debugf("KOF ERROR: sprites.pak header %08lx\n",(unsigned long)h[0]);return false;}
        ntiles=h[1];nblocks=h[3];free_uncached(h);
        /* (cached, as blk_pack.c's: read by DMA through the uncached view) */
        size_t on=(4*(nblocks+1)+15)&~(size_t)15;
        offsets=memalign(16,on);
        if (!offsets) {debugf("KOF ERROR: sprites.pak: no room for its offsets\n");return false;}
        data_cache_hit_writeback_invalidate(offsets,on);
        dma_read(UncachedAddr(offsets),rom+16,4*(nblocks+1));
    }
    slot_bytes=KOF_SPR_BLOCK_BYTES+(use_blk?SLOT_PAD:0);
    block_slot=malloc(2*nblocks);for (uint32_t i=0;i<nblocks;i++) block_slot[i]=-1;
    nslots=count;
    slot_block=malloc(4*count);slot_frame=malloc(4*count);pending=malloc(4*count);npending=0;slot_held=calloc(count,1);
    for (int i=0;i<count;i++) {slot_block[i]=-1;slot_frame[i]=0;}
    slots=memalign(64,(size_t)count*slot_bytes);
    staging[0]=memalign(16,KOF_SPR_BLOCK_BYTES+32);staging[1]=memalign(16,KOF_SPR_BLOCK_BYTES+32);
    frame_no=1;
    if (!slots || !staging[0] || !staging[1]) debugf("KOF ERROR: no RDRAM for %d sprite slots\n",count);
    return slots && staging[0] && staging[1];
}
uint32_t spr_cache_tiles(void) {return ntiles;}
static void hold_end(void) {memset(slot_held,0,nslots);nheld=0;hold_armed=false;}
void spr_cache_frame(void) {
    /* the hold (spr_cache_hold) ends after the 68000's reset, once a frame has used a held block again */
    if (hold_armed) for (int i=0;i<nslots;i++) if (slot_held[i] && slot_frame[i]==frame_no) {hold_end();break;}
    frame_no++; npinned=0;
    /* a held slot looks used by the previous frame: no block takes it (load_block, spr_cache_prefetch's free_slot),
     * and a frame that uses it marks it with its own number */
    if (nheld) for (int i=0;i<nslots;i++) if (slot_held[i]) slot_frame[i]=frame_no-1;
}
/* Blocks given a slot this frame, read and decoded by spr_cache_flush: all at once after the frame's rectangles,
 * so that reading and decoding (8 KB a block) does not empty the data and instruction caches in the middle of
 * them (the RDP only reads the slots when the frame is drawn) */
/* a block not in a slot: the next slot from the hand on that neither this frame nor the previous one uses (the RDP
 * can still be drawing the previous frame while this one's blocks are decoded: main.c) (kept out of the hot code) */
int spr_cache_keep=1;   /* the frames before this one whose slots stay (rdp_lspc.c: 2 with two record buffers) */
__attribute__((noinline)) static bool load_block(uint32_t b) {
    int best=-1;
    for (int k=0;k<nslots;k++) {
        int i=(hand+k)%nslots;
        if (slot_block[i]<0 || slot_frame[i]+(uint32_t)spr_cache_keep<frame_no) {best=i;break;}
    }
    if (best<0 && nheld) hold_end();   /* a frame that needs the held slots ends the hold (kof_main.c builds it again) */
    if (best<0) return false;
    hand=(best+1)%nslots;
    if (slot_block[best]>=0) block_slot[slot_block[best]]=-1;
    slot_block[best]=(int32_t)b;slot_frame[best]=frame_no;npinned++;block_slot[b]=(int16_t)best;
    pending[npending++]=b;
    return true;
}
/* Starts the PI DMA of pending block i into staging[i&1], from the 8-byte boundary at or before it (what the
 * asynchronous PI DMA needs); its first byte lands at staging[i&1] + skip(i). */
static uint32_t skip(int i) {return (rom+offsets[pending[i]])&7u;}
static void start_read(int i) {
    uint32_t b=pending[i],o0=offsets[b],len=offsets[b+1]-o0,k=skip(i);
    data_cache_hit_writeback_invalidate(staging[i&1],(len+k+15)&~15u);
    dma_read_async(staging[i&1],(rom+o0-k)&0x1FFFFFFFu,(len+k+7)&~7u);   /* PI address (dfs_rom_addr gives the KSEG1 one), whole 8-byte words */
}
/* Reads and decodes the pending blocks; the PI reads block i+1 while the CPU decodes block i. The slot's
 * lines are created dirty in the data cache (CACHE 0x0D) instead of being read from RDRAM: the decoder writes
 * every byte of the block. */
#ifdef KOF_DIRTY_POISON   /* (check build) garbage in each created line: a read before the decoder writes it would show */
#define SPR_POISON(l) do{for (int _k=0;_k<4;_k++) ((volatile uint32_t *)(l))[_k]=0x5A3C1E7Fu^(uint32_t)(uintptr_t)(l)^(uint32_t)_k;}while(0)
#else
#define SPR_POISON(l) ((void)0)
#endif
/* one block of the level-2 pack into its slot, timed: the slowest decode seen bounds what idle time can start */
static uint32_t decode_max;
static bool decode_blk(uint32_t b) {
    uint32_t t0=TICKS_READ();
    uint8_t *dst=slots+(size_t)block_slot[b]*slot_bytes;
    for (uint32_t k=0;k<slot_bytes;k+=16) {__asm__ volatile("cache 0x0D,0(%0)"::"r"(dst+k));SPR_POISON(dst+k);}
    if (!blk_read(&blk,b,dst,staging[0])) {debugf("KOF ERROR: sprite block %lu does not decode\n",(unsigned long)b);return false;}
    p1_feed_poll();   /* (src/native/feed_poll.h: the sound fed between the blocks of a long load) */
    data_cache_hit_writeback(dst,KOF_SPR_BLOCK_BYTES);
    spr_cache_stats.in_bytes+=blk.off[b+1]-blk.off[b];spr_cache_stats.out_bytes+=KOF_SPR_BLOCK_BYTES;
    uint32_t t=TICKS_READ()-t0;if (t>decode_max) decode_max=t;
    return true;
}
bool spr_cache_flush(void) {
    if (!npending) return true;
    uint32_t t0=TICKS_READ();
    if (use_blk) {
        /* each block read and decoded at once: libdragon's decoder runs behind the PI DMA (blk_read) */
        for (int i=0;i<npending;i++) {
            if (!decode_blk(pending[i])) return false;
            spr_cache_stats.misses++;
        }
        spr_cache_stats.decode_us+=TICKS_TO_US(TICKS_READ()-t0);
        npending=0;
        return true;
    }
    start_read(0);
    for (int i=0;i<npending;i++) {
        uint32_t b=pending[i],o0=offsets[b],len=offsets[b+1]-o0;
        uint32_t td=TICKS_READ();
        dma_wait();
        spr_cache_stats.dma_us+=TICKS_TO_US(TICKS_READ()-td);
        if (i+1<npending) start_read(i+1);
        uint8_t *dst=slots+(size_t)block_slot[b]*slot_bytes;
        for (uint32_t k=0;k<KOF_SPR_BLOCK_BYTES;k+=16) {__asm__ volatile("cache 0x0D,0(%0)"::"r"(dst+k));SPR_POISON(dst+k);}
        const uint8_t *src=staging[i&1]+skip(i);
        if (len==KOF_SPR_BLOCK_BYTES) memcpy(dst,src,KOF_SPR_BLOCK_BYTES);   /* stored raw */
        else if (!lz4_block_decode(dst,KOF_SPR_BLOCK_BYTES,src,len)) {debugf("KOF ERROR: sprite block %lu does not decode\n",(unsigned long)b);return false;}
        data_cache_hit_writeback(dst,KOF_SPR_BLOCK_BYTES);
        spr_cache_stats.misses++;spr_cache_stats.in_bytes+=len;spr_cache_stats.out_bytes+=KOF_SPR_BLOCK_BYTES;
    }
    spr_cache_stats.decode_us+=TICKS_TO_US(TICKS_READ()-t0);
    npending=0;
    return true;
}
LSPC_HOT bool spr_cache_need(uint32_t code) {
    uint32_t b=code/KOF_SPR_BLOCK_TILES;
    int s=block_slot[b];
    if (s>=0) {npinned+=slot_frame[s]!=frame_no;slot_frame[s]=frame_no;spr_cache_stats.hits++;return true;}
    return load_block(b);
}
/* spr_cache_need, then the block's first tile: NULL when every slot is pinned by this frame */
LSPC_HOT const uint8_t *spr_cache_pin(uint32_t code) {
    if (!spr_cache_need(code)) return NULL;
    return slots+(size_t)block_slot[code/KOF_SPR_BLOCK_TILES]*slot_bytes;
}
uint32_t spr_cache_frame_no(void) {return frame_no;}
/* the slots this frame's blocks hold (src/kof_main.c: pinned_max in KOF VIDEO, and the run's maximum in kof98-native-check) */
int spr_cache_pinned(void) {return npinned;}
LSPC_HOT const uint8_t *spr_cache_tile(uint32_t code) {
    return slots+(size_t)block_slot[code/KOF_SPR_BLOCK_TILES]*slot_bytes+(code%KOF_SPR_BLOCK_TILES)*KOF_SPR_TILE_BYTES;
}

/* Idle-time prefetch (docs/VIDEO.md, as Metal Slug X64's scene_assets_idle): the blocks of the tiles SCB1 holds
 * for the 381 sprites lspc.c parses, up to each one's height (SCB3 rows, a chained sprite keeps its leader's, as
 * parse_scb3), that are in no slot, are
 * decoded while there is time before `until`: a decode starts only when the slowest one seen so far still ends
 * by then, so the caller's frame never waits for it. Blocks only go into slots that are free or that no frame has
 * used for PREFETCH_IDLE_FRAMES, and are marked used now (the RDP never reads them before a frame asks for
 * them). The scan goes on from where the last call stopped; a whole pass with nothing to do ends it until the
 * VRAM changes (the caller says so with a new `gen`). Auto-animation changes the low 2-3 bits of a code, inside
 * one block of 8 tiles. */
#define PREFETCH_IDLE_FRAMES 60u
static int pf_sprite,pf_tile,pf_size;static uint32_t pf_gen=~0u;static bool pf_done;
spr_cache_prefetch_stats_t spr_cache_prefetch_stats;
static int free_slot(void) {
    for (int k=0;k<nslots;k++) {
        int i=(hand+k)%nslots;
        if (slot_block[i]<0 || slot_frame[i]+PREFETCH_IDLE_FRAMES<frame_no) return i;
    }
    return -1;
}
void spr_cache_prefetch(const uint16_t *vram,uint32_t code_mask,uint32_t gen,uint32_t until) {
    if (!use_blk || !decode_max) return;   /* no decode timed yet: no bound */
    if (gen!=pf_gen) {pf_gen=gen;pf_done=false;}
    if (pf_done) return;
    int scanned=0;
    while ((int32_t)(until-TICKS_READ())>(int32_t)decode_max) {
        if (pf_tile==0) {
            uint16_t scb3=vram[0x8200+pf_sprite];
            if (!(scb3&0x40)) pf_size=scb3&0x3f;
        }
        if (pf_tile<pf_size && pf_tile<32) {
            uint32_t o=(uint32_t)pf_sprite*64u+(uint32_t)pf_tile*2u;
            uint32_t code=((((uint32_t)vram[o+1]<<12)&0xf0000u)|vram[o])&code_mask;
            uint32_t b=code/KOF_SPR_BLOCK_TILES;
            if (b<nblocks && block_slot[b]<0) {
                int i=free_slot();
                if (i<0) {pf_done=true;return;}
                hand=(i+1)%nslots;
                if (slot_block[i]>=0) block_slot[slot_block[i]]=-1;
                slot_block[i]=(int32_t)b;slot_frame[i]=frame_no;block_slot[b]=(int16_t)i;npinned++;
                uint32_t t0=TICKS_READ();
                if (!decode_blk(b)) {block_slot[b]=-1;slot_block[i]=-1;npinned--;pf_done=true;return;}
                spr_cache_prefetch_stats.blocks++;spr_cache_prefetch_stats.ticks+=TICKS_READ()-t0;
                scanned=0;
            }
        }
        if (++pf_tile>=32) {pf_tile=0;if (++pf_sprite>=381) pf_sprite=pf_size=0;}
        if (++scanned>=381*32) {pf_done=true;return;}
    }
}

/* The blocks of the BIOS's first picture (src/kof_main.c, tools/boot_blocks.c: from the ROM in the build), decoded
 * into slots before the 68000 starts and held: no other block takes their slots until the 68000's watchdog reset
 * (spr_cache_hold_arm) and a frame after it that uses one of them again (the same picture: frames 133 and 385 of
 * the boot), or a frame that has no other slot left. Only the time the blocks are decoded changes: every frame's
 * tiles are the same. */
bool spr_cache_hold(const uint16_t *b,int n) {
    for (int k=0;k<n;k++) if (b[k]<nblocks && block_slot[b[k]]<0 && !load_block(b[k])) break;
    if (!spr_cache_flush()) return false;
    for (int k=0;k<n;k++) if (b[k]<nblocks && block_slot[b[k]]>=0 && !slot_held[block_slot[b[k]]]) {slot_held[block_slot[b[k]]]=1;nheld++;}
    spr_cache_stats=(spr_cache_stats_t){0};
    return true;
}
void spr_cache_hold_arm(void) {if (nheld) hold_armed=true;}
