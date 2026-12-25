#include <libdragon.h>
#include <malloc.h>
#include "blk_pack.h"
#include "blk_read.h"
/* src/blk_read.h. The decoders are libdragon's (src/compress/ of libdragon, the _fast.S files, what asset_load runs for each level): they
 * read the compressed block while the PI DMA is still writing it (they wait on PI_DRAM_ADDR), and may write up to 8
 * bytes past the block's end. */
extern int decompress_lz4_full_inplace(const uint8_t *in, size_t cmp_size, uint8_t *out, size_t size);
extern int decompress_aplib_full_inplace(const uint8_t *in, size_t cmp_size, uint8_t *out, size_t size);
extern int decompress_shrinkler_full_inplace(const uint8_t *in, size_t cmp_size, uint8_t *out, size_t size);

bool blk_open(blk_pack_t *p, const char *name) {
    p->rom = dfs_rom_addr(name);
    if (!p->rom || (p->rom & 3)) { debugf("KOF ERROR: %s not in the DFS or not on 4 bytes (%08lx)\n", name, (unsigned long)p->rom); return false; }
    uint32_t *h = malloc_uncached(BLK_HEADER);
    dma_read(h, p->rom, BLK_HEADER);
    if (h[0] != BLK_MAGIC) { debugf("KOF ERROR: %s is not a block pack\n", name); free_uncached(h); return false; }
    p->level = h[1]; p->bs = h[2]; p->nb = h[3]; p->size = h[4]; p->margin = h[5];
    free_uncached(h);
    /* (cached: a block's decode reads two offsets, and an uncached read stops the CPU for the bus; the table read by
     * DMA through its uncached view, its lines out of the data cache first) */
    size_t on = (4 * (p->nb + 1) + 15) & ~(size_t)15;
    p->off = memalign(16, on);
    if (!p->off) { debugf("KOF ERROR: %s: no room for its offsets\n", name); return false; }
    data_cache_hit_writeback_invalidate(p->off, on);
    dma_read(UncachedAddr(p->off), p->rom + BLK_HEADER, 4 * (p->nb + 1));
    return true;
}
static int decode(const blk_pack_t *p, const uint8_t *in, uint32_t len, uint8_t *dst, uint32_t n) {
    switch (p->level) {
    case 1: return decompress_lz4_full_inplace(in, len, dst, n);
    case 2: return decompress_aplib_full_inplace(in, len, dst, n);
    default: return decompress_shrinkler_full_inplace(in, len, dst, n);
    }
}
/* the PI DMA of block b's stored bytes to at (from the 8-byte boundary at or before them: they land at at + k) */
static const uint8_t *start(const blk_pack_t *p, uint32_t b, uint8_t *at, uint32_t *len) {
    uint32_t o0 = p->off[b], k = (p->rom + o0) & 7u;
    *len = p->off[b + 1] - o0;
    data_cache_hit_writeback_invalidate(at, (*len + k + 15) & ~15u);
    dma_read_async(at, (p->rom + o0 - k) & 0x1FFFFFFFu, (*len + k + 7) & ~7u);
    return at + k;
}
bool blk_read(const blk_pack_t *p, uint32_t b, uint8_t *dst, uint8_t *staging) {
    uint32_t n = b + 1 < p->nb ? p->bs : p->size - b * p->bs, len;
    const uint8_t *in = start(p, b, staging, &len);
    if (len == n) { dma_wait(); memcpy(dst, in, n); return true; }   /* stored raw */
    int got = decode(p, in, len, dst, n);
    dma_wait();
    return got == (int)n;
}
/* as asset_load: the stored bytes at the end of the buffer, decoded to its start (the decoder stays behind its
 * input by the pack's margin; 8 more bytes for what it writes past the end) */
bool blk_read_inplace(const blk_pack_t *p, uint32_t b, uint8_t *buf) {
    uint32_t n = b + 1 < p->nb ? p->bs : p->size - b * p->bs, len = p->off[b + 1] - p->off[b];
    uint32_t at = ((blk_inplace_bytes(p) - 16 - len) & ~7u);
    const uint8_t *in = start(p, b, buf + at, &len);
    if (len == n) { dma_wait(); memmove(buf, in, n); return true; }
    int got = decode(p, in, len, buf, n);
    dma_wait();
    return got == (int)n;
}
