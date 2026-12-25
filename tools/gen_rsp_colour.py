#!/usr/bin/env python3
"""Writes src/rsp_colour.S (the colour pass microcode, unrolled): python3 tools/gen_rsp_colour.py"""
G=10   # groups of 8 pixels a chunk
CH=G*8
head = f'''# The colour pass on the RSP (src/colour.h, docs/VIDEO.md): the RDP's pen
# surface (16-bit words (id << 2) | 1) becomes 32-bit colours through a table
# of the frame's colours (three bytes per id: red, green, blue).
#
# A chunk of {CH} pixels at a time: its pens are loaded into {G} vector registers
# (8 a register) and turned into table addresses (3 * id = (pen * 0xC000) >>
# 16, plus the table) with a VMUDL and a vector add, which frees the input
# buffer for the next chunk's DMA at once; then each pixel's colour is one LLV
# from its address (the byte after the blue, the next id's red, is replaced by
# the alpha 0xff with one VOR a vector) into a vector of 4 colours, stored
# with SQV. Output buffers alternate: a chunk's colours go out by DMA while
# the next chunk is coloured. The DMA queue is in order, so "not full" at the
# top of a chunk means its input has arrived. The loop is unrolled by
# tools/gen_rsp_colour.py (generated, not edited by hand).
#include <rsp_queue.inc>

#define CHUNK_PIXELS {CH}
#define COLOUR_TABLE_BYTES 2560   /* 853 colours: see colour.h */

    .set noreorder
    .set at

    .data

RSPQ_BeginOverlayHeader
    RSPQ_DefineCommand ColourCmd_Lines, 20
    RSPQ_DefineCommand ColourCmd_Range, 24
RSPQ_EndOverlayHeader

RSPQ_BeginSavedState
    .align 3
COLOUR_DUMMY: .quad 0
RSPQ_EndSavedState
    .align 4
COLOUR_IDX:   .half 0, 4, 8, 12, 16, 20, 24, 28   /* ColourCmd_Range: a group's pixels in its output */

    .bss
    .align 4
COLOUR_IN:    .ds.b CHUNK_PIXELS*2
    .align 4
COLOUR_ADDR:  .ds.b CHUNK_PIXELS*2
    .align 4
COLOUR_OUT0:  .ds.b CHUNK_PIXELS*4
    .align 4
COLOUR_OUT1:  .ds.b CHUNK_PIXELS*4
    .align 4
COLOUR_TABLE: .ds.b COLOUR_TABLE_BYTES

    .text

    #############################################################
    # ColourCmd_Lines
    #   a0: [15:0] table bytes (a multiple of 8)
    #   a1: table (RDRAM), a2: pens (RDRAM), a3: colours (RDRAM)
    #   5th word: pixels (a multiple of CHUNK_PIXELS)
    #############################################################
ColourCmd_Lines:
    # pixels: the 5th word of the command (after a0..a3)
    lw s7, CMD_ADDR(16, 20)
    move s5, a2
    move s6, a3
    # the table, then the first chunk's pens (DMAIn waits for both)
    move s0, a1
    li s4, %lo(COLOUR_TABLE)
    andi t0, a0, 0xFFFF
    jal DMAInAsync
    addiu t0, -1
    move s0, s5
    li s4, %lo(COLOUR_IN)
    jal DMAIn
    li t0, DMA_SIZE(CHUNK_PIXELS*2, 1)
    # the table's address and the pen's multiplier in every lane's reach (lanes 0 and 1, used broadcast); VCO
    # cleared for vadd; the alpha in the low byte of each colour's second lane ($v07)
    li t0, %lo(COLOUR_TABLE)
    mtc2 t0, $v09.e0
    li t0, 0xC000
    mtc2 t0, $v09.e1
    vxor $v07, $v07, $v07
    li t0, 0xFF
    mtc2 t0, $v07.e1
    mtc2 t0, $v07.e3
    mtc2 t0, $v07.e5
    mtc2 t0, $v07.e7
    vaddc $v08, vzero, vzero
    li s2, %lo(COLOUR_OUT0)
    li s3, %lo(COLOUR_ADDR)
    li a0, %lo(COLOUR_OUT1)
    xor a0, s2
    li s4, %lo(COLOUR_IN)
    li s1, DMA_SIZE(CHUNK_PIXELS*2, 1)
    li s0, DMA_SIZE(CHUNK_PIXELS*4, 1)
ColourChunk:
'''
body=[]
# Slots are timed with ares' RSP pipeline (n64/rsp/rsp.hpp): a load's register is used three slots later at the
# earliest, a vector register four, and a store (SQV, and MTC0/MFC0, which also count as loads) never has a load
# two slots before it. A VU instruction pairs with the SU instruction just before it.
# the pens' addresses: slot -> (SU, VU); each register's LQV, VMUDL, VADD and SQV four slots apart at least
su={k:f'    lqv $v{10+k:02d}, {k*16}, s4' for k in range(G)}
su[G]='    addiu s5, CHUNK_PIXELS*2'; su[G+1]='    addiu s7, -CHUNK_PIXELS'
vu={}
mul=lambda r:f'    vmudl $v{r:02d}, $v{r:02d}, $v09.e1'
add=lambda r:f'    vadd $v{r:02d}, $v{r:02d}, $v09.e0'
for k in range(4): vu[4+k]=mul(10+k)
for k in range(5): vu[8+2*k]=mul(14+k); vu[9+2*k]=add(10+k)
vu[18]=mul(19); vu[19]=add(15)
for k in range(4): vu[20+k]=add(16+k)
addslot={10+k:[s for s,v in vu.items() if v==add(10+k)][0] for k in range(G)}
mulslot={10+k:[s for s,v in vu.items() if v==mul(10+k)][0] for k in range(G)}
for r in range(10,10+G): assert mulslot[r]>=(r-10)+4 and addslot[r]>=mulslot[r]+4
t=G+2
for k in range(G):
    t=max(t,addslot[10+k]+4); su[t]=f'    sqv $v{10+k:02d}, {k*16}, s3'; t+=1
# the next chunk's pens (past the end on the last chunk: read, never used), in the free slots (no MTC0 two slots
# before an SQV)
fill={12:'    move a1, s2',14:'    mtc0 s5, COP0_DMA_RAMADDR',16:'    mtc0 s4, COP0_DMA_SPADDR',
      18:'    mtc0 s1, COP0_DMA_READ',20:'    xor s2, a0'}
for i,v in fill.items(): assert i not in su; su[i]=v
for i in range(max(max(su),max(vu))+1):
    if i not in su: su[i]='    nop'
    body.append(su[i])   # (the SU instruction, then the VU one it pairs with: ares pairs an instruction with the next)
    if i in vu: body.append(vu[i])
# groups: two addresses a word (the first in the high half; an address only uses the low 12 bits of the base). A
# group's VOR of $v01 is paired in its slot 15 and its SQV in the next group's slot 6; its VOR of $v02 in the next
# group's slot 3 and its SQV in slot 8 (the first group: NOPs in their place)
for k in range(G):
    a=k*16
    if k in (3,6):   # a never-taken branch: ends ares' recompiled block, where its DMA steps (no cost on hardware but a slot)
        body.append('    bnez zero, ColourChunk')
    body+=[f'    lw t0, {a}(s3)',f'    lw t1, {a+4}(s3)',f'    lw t2, {a+8}(s3)',f'    lw t3, {a+12}(s3)']
    if k>0: body.append('    vor $v02, $v02, $v07')
    body+=['    srl t4, t0, 16','    srl t5, t1, 16']
    body.append(f'    sqv $v01, {(k-1)*32}, a1' if k>0 else '    nop')
    body.append('    llv $v01.e2, 0, t0')
    body.append(f'    sqv $v02, {(k-1)*32+16}, a1' if k>0 else '    nop')
    body+=['    llv $v01.e0, 0, t4','    llv $v01.e6, 0, t1','    llv $v01.e4, 0, t5',
           '    srl t6, t2, 16','    srl t7, t3, 16','    llv $v02.e2, 0, t2',
           '    llv $v02.e0, 0, t6','    vor $v01, $v01, $v07','    llv $v02.e6, 0, t3','    llv $v02.e4, 0, t7']
tail=f'''    move a2, s6
    addiu s6, CHUNK_PIXELS*4
    sqv $v01, {(G-1)*32}, a1
    nop
    vor $v02, $v02, $v07
    # the DMA idle: this chunk's buffer and the next chunk's pens are free to use (queued long ago)
3:  mfc0 t8, COP0_DMA_BUSY
    nop
    nop
    sqv $v02, {(G-1)*32+16}, a1
    bnez t8, 3b
    nop
    # this chunk's colours out
    mtc0 a2, COP0_DMA_RAMADDR
    mtc0 a1, COP0_DMA_SPADDR
    nop
    nop
    mtc0 s0, COP0_DMA_WRITE
    bgtz s7, ColourChunk
    nop
    # everything out before the next command (or the CPU) can see it
    jal DMAWaitIdle
    nop
    j RSPQ_Loop
    nop

    #############################################################
    # ColourCmd_Range: ColourCmd_Lines for the pens of ids lo..lo+n-1 only, when the surface's ids do not fit one
    # table (colour.c colour_rows: a pass a table, the first one ColourCmd_Lines). The other pixels keep the colour
    # an earlier pass gave them: each chunk's colours are read in first and such a pixel's address is its own
    # colour there (one LLV either way). Not unrolled: only the banded pictures with more than 53 palettes.
    #   a0: [15:0] table bytes (a multiple of 8)
    #   a1: table (RDRAM, ids lo..), a2: pens (RDRAM), a3: colours (RDRAM)
    #   5th word: pixels (a multiple of CHUNK_PIXELS); 6th: [31:16] the pen of id lo (4 lo + 1), [15:0] 4 n
    #############################################################
ColourCmd_Range:
    lw s7, CMD_ADDR(16, 24)
    lw t3, CMD_ADDR(20, 24)
    move s5, a2
    move s6, a3
    move s0, a1
    li s4, %lo(COLOUR_TABLE)
    andi t0, a0, 0xFFFF
    jal DMAIn
    addiu t0, -1
    # lanes of $v09: e0 the table less 3 lo (3 id + it: id's colour), e1 the pen's multiplier, e2 the group's
    # output (set a group), e3 the pen of id lo, e4 4 n; $v20 the offsets of a group's 8 colours
    srl t4, t3, 16
    srl t5, t4, 2
    sll t6, t5, 1
    addu t6, t5
    li t0, %lo(COLOUR_TABLE)
    subu t0, t6
    mtc2 t0, $v09.e0
    li t0, 0xC000
    mtc2 t0, $v09.e1
    mtc2 t4, $v09.e3
    andi t3, 0xFFFF
    mtc2 t3, $v09.e4
    li t0, %lo(COLOUR_IDX)
    lqv $v20, 0, t0
    vxor $v07, $v07, $v07
    li t0, 0xFF
    mtc2 t0, $v07.e1
    mtc2 t0, $v07.e3
    mtc2 t0, $v07.e5
    mtc2 t0, $v07.e7
    vaddc $v08, vzero, vzero
RangeChunk:
    # this chunk's pens and its colours now
    move s0, s5
    li s4, %lo(COLOUR_IN)
    jal DMAInAsync
    li t0, DMA_SIZE(CHUNK_PIXELS*2, 1)
    move s0, s6
    li s4, %lo(COLOUR_OUT0)
    jal DMAIn
    li t0, DMA_SIZE(CHUNK_PIXELS*4, 1)
    li s3, %lo(COLOUR_IN)
    li s2, %lo(COLOUR_OUT0)
    li s1, %lo(COLOUR_ADDR)
RangeGroup:
    lqv $v10, 0, s3
    mtc2 s2, $v09.e2
    vsub $v11, $v10, $v09.e3
    vmudl $v10, $v10, $v09.e1
    vadd $v10, $v10, $v09.e0
    vadd $v12, $v20, $v09.e2
    vlt $v13, $v11, $v09.e4
    vmrg $v10, $v10, $v12
    vge $v13, $v11, vzero
    vmrg $v10, $v10, $v12
    sqv $v10, 0, s1
    lw t4, 0(s1)
    lw t5, 4(s1)
    lw t6, 8(s1)
    lw t7, 12(s1)
    srl t8, t4, 16
    llv $v01.e0, 0, t8
    llv $v01.e2, 0, t4
    srl t8, t5, 16
    llv $v01.e4, 0, t8
    llv $v01.e6, 0, t5
    srl t8, t6, 16
    llv $v02.e0, 0, t8
    llv $v02.e2, 0, t6
    srl t8, t7, 16
    llv $v02.e4, 0, t8
    llv $v02.e6, 0, t7
    vor $v01, $v01, $v07
    vor $v02, $v02, $v07
    sqv $v01, 0, s2
    sqv $v02, 16, s2
    addiu s3, 16
    li t0, %lo(COLOUR_IN)+CHUNK_PIXELS*2
    bne s3, t0, RangeGroup
    addiu s2, 32
    # the chunk out (DMAOut waits for it: the next chunk reads its colours in)
    move s0, s6
    li s4, %lo(COLOUR_OUT0)
    jal DMAOut
    li t0, DMA_SIZE(CHUNK_PIXELS*4, 1)
    addiu s5, CHUNK_PIXELS*2
    addiu s7, -CHUNK_PIXELS
    bgtz s7, RangeChunk
    addiu s6, CHUNK_PIXELS*4
    j RSPQ_Loop
    nop
'''
open(__import__('pathlib').Path(__file__).resolve().parents[1]/'src/rsp_colour.S','w').write(head+'\n'.join(body)+'\n'+tail)
