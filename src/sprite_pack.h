#ifndef KOF_SPRITE_PACK_H
#define KOF_SPRITE_PACK_H
/* rom:/sprites.pak (tools/build_sprites.c, docs/VIDEO.md): the C-ROM's
 * 16x16 tiles as CI4 (8 bytes a row, left pixel in the high nibble), in LZ4
 * blocks of KOF_SPR_BLOCK_TILES tiles.
 *   header: 'KSPR', u32 tile count, u32 tiles per block, u32 block count
 *   u32 offsets[blocks+1] (from the start of the file; a block whose stored
 *   length equals the block size is raw), then the blocks. Big-endian. */
#define KOF_SPR_MAGIC        0x4B535052u
#define KOF_SPR_TILE_BYTES   128u
#define KOF_SPR_BLOCK_TILES  8u
#define KOF_SPR_BLOCK_BYTES  (KOF_SPR_TILE_BYTES*KOF_SPR_BLOCK_TILES)
#endif
