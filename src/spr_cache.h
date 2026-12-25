#ifndef KOF_SPR_CACHE_H
#define KOF_SPR_CACHE_H
/* Sprite tiles on demand (docs/VIDEO.md): rom:/sprites.pak's LZ4 blocks
 * (src/sprite_pack.h) are read from the cartridge by PI DMA and decoded into
 * a fixed set of RDRAM slots, least recently used first out. A frame first
 * asks for every tile it draws (spr_cache_need), which pins their blocks for
 * that frame and gives new blocks a slot; spr_cache_tile gives each tile's
 * address for the RDP; spr_cache_flush then reads and decodes the new blocks,
 * all together, before the RDP draws. */
#include <stdint.h>
#include <stdbool.h>
bool spr_cache_init(const char *path,int slots);
uint32_t spr_cache_tiles(void);              /* tiles in the pack (a power of two) */
void spr_cache_frame(void);                  /* a new frame: the previous frame's pins are released */
bool spr_cache_need(uint32_t code);          /* false: every slot is pinned by this frame */
const uint8_t *spr_cache_tile(uint32_t code);/* after spr_cache_need in the same frame (filled by spr_cache_flush) */
const uint8_t *spr_cache_pin(uint32_t code);  /* spr_cache_need, then its block's first tile (NULL: full) */
uint32_t spr_cache_frame_no(void);
int spr_cache_pinned(void);                  /* slots pinned by this frame (after its build) */
bool spr_cache_flush(void);                  /* reads and decodes the blocks spr_cache_need gave a slot since */
typedef struct {uint32_t hits,misses,in_bytes,out_bytes,decode_us,dma_us;} spr_cache_stats_t;   /* decode_us: all of it, dma_us: the PI part */
extern spr_cache_stats_t spr_cache_stats;
/* idle time: decodes blocks of the tiles SCB1 holds (vram: LSPC VRAM words) that are in no slot, while each still
 * ends before TICKS_READ() reaches until; gen: changes when the VRAM may have changed (src/spr_cache.c) */
void spr_cache_prefetch(const uint16_t *vram,uint32_t code_mask,uint32_t gen,uint32_t until);
typedef struct {uint32_t blocks,ticks;} spr_cache_prefetch_stats_t;
extern spr_cache_prefetch_stats_t spr_cache_prefetch_stats;
/* decodes blocks b[0..n) into slots now and holds them there (src/spr_cache.c); hold_arm: the 68000 was reset */
bool spr_cache_hold(const uint16_t *b,int n);
void spr_cache_hold_arm(void);
#endif
