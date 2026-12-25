#ifndef KOF_BLK_PACK_H
#define KOF_BLK_PACK_H
/* A file cut in blocks of the same size, each compressed on its own with one of libdragon's asset levels
 * (tools/asset_blocks.c: 1 LZ4HC, 2 aPLib, 3 Shrinkler) or stored raw when that is not smaller, so that any block
 * can be read and decoded alone (src/blk_pack.c).
 *   header (BLK_HEADER bytes): 'KBLK', u32 level, u32 block size, u32 block count, u32 original size,
 *   u32 largest in-place margin, 8 bytes 0; u32 offsets[blocks+1] (from the start of the file; a block whose
 *   stored length equals its size is raw); then the blocks, each from a 4-byte boundary at levels 2 and 3 (its
 *   stored length then counts the padding up to the next one, which the decoders do not read). Big-endian. */
#define BLK_MAGIC  0x4B424C4Bu
#define BLK_HEADER 32
#endif
