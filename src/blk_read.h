#ifndef KOF_BLK_READ_H
#define KOF_BLK_READ_H
/* Random reads of a block pack (src/blk_pack.h) in the DFS */
#include <stdint.h>
#include <stdbool.h>
typedef struct {uint32_t rom,level,bs,nb,size,margin,*off;} blk_pack_t;
bool blk_open(blk_pack_t *p,const char *name);
/* block b into dst (its size + 8 bytes of room) through staging (16-aligned, block size + 32 bytes, cached) */
bool blk_read(const blk_pack_t *p,uint32_t b,uint8_t *dst,uint8_t *staging);
/* block b decoded in place in buf (16-aligned, blk_inplace_bytes of it) */
bool blk_read_inplace(const blk_pack_t *p,uint32_t b,uint8_t *buf);
#define blk_inplace_bytes(p) ((((p)->bs+(p)->margin+16+7)&~7u)+16)
#endif
