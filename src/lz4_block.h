#ifndef KOF_LZ4_BLOCK_H
#define KOF_LZ4_BLOCK_H
/* One LZ4 block (format of tools/lz4opt.c), every read and write bounded:
 * false unless the block is well formed and decodes to exactly `size` bytes.
 * The Metal Slug X port's scene decoder (src/scene_codec.h there). Shared by
 * the host build tool (which decodes every block it writes) and the N64. */
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
/* Forward copy in 8-byte steps (unaligned loads and stores of one word), then
 * bytes: valid for non-overlapping copies and for matches whose offset is 8
 * or more (each step reads only bytes already written). */
static inline void lz4_copy(uint8_t *d,const uint8_t *s,size_t n) {
    while (n>=8) {uint64_t t;__builtin_memcpy(&t,s,8);__builtin_memcpy(d,&t,8);d+=8;s+=8;n-=8;}
    while (n--) *d++=*s++;
}
static inline bool lz4_block_decode(uint8_t *out,size_t size,const uint8_t *in,size_t length) {
    const uint8_t *ip=in,*ie=in+length;uint8_t *op=out,*oe=out+size;
    for (;;) {
        if (ip>=ie) return false;
        unsigned t=*ip++;size_t l=t>>4;
        if (l==15) {unsigned b;do {if (ip>=ie) return false;b=*ip++;l+=b;} while (b==255);}
        if (l>(size_t)(ie-ip) || l>(size_t)(oe-op)) return false;
        lz4_copy(op,ip,l);op+=l;ip+=l;
        if (ip==ie) return op==oe;   /* the last sequence has no match */
        if (ie-ip<2) return false;
        size_t off=(size_t)ip[0]|(size_t)ip[1]<<8,m=t&15u;ip+=2;
        if (m==15) {unsigned b;do {if (ip>=ie) return false;b=*ip++;m+=b;} while (b==255);}
        m+=4;
        if (!off || off>(size_t)(op-out) || m>(size_t)(oe-op)) return false;
        const uint8_t *s=op-off;
        if (off>=8) lz4_copy(op,s,m);
        else if (off==1) memset(op,*s,m);
        else for (size_t i=0;i<m;i++) op[i]=s[i];   /* overlapping: byte by byte, as the format defines */
        op+=m;
    }
}
#endif
