# rsp_fmv.S: YM2610 FM output stage on the RSP, vector version (lane C).
#
# Same work and same record as rsp_fm.S (output_4op of src/audio/ym2610.c,
# MAME 0.264 ymfm, with the operator-1 feedback history), with the four FM
# channels in the lanes of the vector unit, two samples at a time
# (lanes 0-3 = sample n, lanes 4-7 = sample n + 1; operator 1 is computed
# for each sample in turn because of the feedback, operators 2-4 and the
# mix for both at once; an odd count computes a dummy last sample n + 1
# and keeps the feedback state of sample n):
#   * phase + modulation, sign and silence, the >> 1 (vmudm by 0x8000,
#     floor like C's >> on int32), the algorithm routing (per-lane masks:
#     a sum of 0/1-weighted opout values, which never leaves int16 since
#     |opout| <= 0x1fe8) and the saturating adds (= clampi) in vectors;
#   * the feedback (fb0 + fb1) >> (10 - fb) as vmudm by 2^(6+fb);
#   * the table reads gathered with lsv: the vectors compute the DMEM
#     address of each lane's entry (index * 2 + table), the scalar unit
#     loads it (lhu) and lsv puts the entry in the lane; the power shift
#     power[x] >> s is vmudl(power[x] << 3, mul[s]) with mul[s] =
#     2^(13 - s) (0 for s > 13), equal for every x and s (exhaustive check
#     in ym2610_rspv_tables' comment).
# The per-lane masks are rebuilt only when a control word changes.
#include <rsp_queue.inc>
#include "rsp_fmv_sched.inc"

#define CHUNK 16                        /* samples per DMA (even) */

    .set noreorder
    .set at

    .data

RSPQ_BeginOverlayHeader
    RSPQ_DefineCommand FmvCmd_Init, 4    # a0 & 0xffffff = RDRAM address of the blob (1808 bytes, ym2610_rspv_tables)
    RSPQ_DefineCommand FmvCmd_Run, 12    # a0 & 0xffffff = samples, a1 = records in, a2 = output
RSPQ_EndOverlayHeader

RSPQ_BeginSavedState
    .align 4
SIN_TABLE: .ds.b 1024                   # ymfm s_sin_table mirrored to 512 entries (u16)
POW_TABLE: .ds.b 512                    # ymfm s_power_table << 3 (u16)
ALG_TABLE: .ds.b 16                     # ymfm s_algorithm_ops (unused here)
ALGMASK:   .ds.b 144                    # per algorithm: M2A M3A M3B M4A M4B M4C OA OB OC
CONSTS:    .ds.b 48                     # vectors 0x3ff, 0x200, 0x8000
MUL_TABLE: .ds.b 64                     # 2^(13 - s), 0 for s > 13
KV:        .ds.b 16                     # 0xff, SIN_TABLE, POW_TABLE, MUL_TABLE, 0x100, 0x3fe, 1 (set by Init)
    .align 4
FBV:       .ds.b 48                     # fb[0], fb[1], fb_in vectors
MASKBUF:   .ds.b 208                    # 13 x 8 lanes: ACT M2A M3A M3B M4A M4B M4C OA OB OC PL PR FBMUL
LASTCTL:   .ds.b 16
SCRATCH:   .ds.b 128
RSPQ_EndSavedState

    .align 3
INBUF:  .ds.b CHUNK * 72
OUTBUF: .ds.b CHUNK * 8

    .text
    .set reorder

FmvCmd_Init:
    li t1, 0xffffff
    and s0, a0, t1
    li s4, %lo(SIN_TABLE)
    li t0, DMA_SIZE(1808, 1)
    jal DMAIn
    li t0, 0xff
    sh t0, %lo(KV) + 0
    li t0, %lo(SIN_TABLE)
    sh t0, %lo(KV) + 2
    li t0, %lo(POW_TABLE)
    sh t0, %lo(KV) + 4
    li t0, %lo(MUL_TABLE)
    sh t0, %lo(KV) + 6
    li t0, 0x100
    sh t0, %lo(KV) + 8
    li t0, 0x3fe
    sh t0, %lo(KV) + 10
    li t0, 1
    sh t0, %lo(KV) + 12
    li t0, -1
    sw t0, %lo(LASTCTL)
    sw t0, %lo(LASTCTL) + 4
    sw t0, %lo(LASTCTL) + 8
    sw t0, %lo(LASTCTL) + 12
    j RSPQ_Loop

# scratch (t8): stream A (operators 2-4) 0 sine, 16 power, 32 mul entry addresses; stream B (operator 1)
# 64 / 80 / 96 the same, 112 op1 of sample n, 120 lane moves; NextCtl 0-31 (before the pair).
# $v31 = KV: e0 0xff, e1 SIN_TABLE, e2 POW_TABLE, e3 MUL_TABLE, e4 0x100, e5 0x3fe, e6 1
# The stage of each operator (compute_volume for 8 lanes: modulation in $v29, result in $v09; the entry
# addresses computed in the vectors, only the loads scalar) and the two streams' registers are in
# tools/ym2610/fmv_sched.py, which writes rsp_fmv_sched.inc.

FmvCmd_Run:
    li t1, 0xffffff
    and s2, a0, t1              # samples left
    move s3, a1                 # records (RDRAM)
    move k1, a2                 # output (RDRAM)
    li s7, 0
    li t0, %lo(CONSTS)
    lqv $v01, 0, 0, t0
    lqv $v02, 0, 16, t0
    lqv $v03, 0, 32, t0
    li t0, %lo(FBV)
    lqv $v12, 0, 0, t0
    lqv $v13, 0, 16, t0
    lqv $v14, 0, 32, t0
    vmudm $v04, $v01, $v03      # 0x3ff >> 1 = 0x1ff
    li t0, %lo(KV)
    lqv $v31, 0, 0, t0
Chunk:
    beqz s2, Done
    move k0, s2
    sltiu t1, s2, CHUNK + 1
    bnez t1, 1f
    li k0, CHUNK                # samples in this chunk (DMEM)
1:  move s0, s3
    li s4, %lo(INBUF)
    sll t0, k0, 3
    sll t1, k0, 6
    addu t0, t0, t1             # 72 * k0
    addu s3, s3, t0
    addiu t0, t0, -1
    jal DMAIn
    li s5, %lo(INBUF)
    # every channel inactive in every record of the chunk (no active bit in the control words: output_4op runs
    # for none, ym2610.c ym2610_generate): the output is 0 and each sample only moves the feedback history
    # (fb[0] = fb[1], fb[1] = fb_in, as the pair loop does for an inactive lane)
    move t9, zero
    move t1, s5
    move t2, k0
3:  lw t0, 0(t1)
    lw t3, 4(t1)
    or t9, t9, t0
    or t9, t9, t3
    addiu t2, t2, -1
    addiu t1, t1, 72
    bnez t2, 3b
    li t0, 0x00010001
    and t9, t9, t0
    bnez t9, Work
    li t0, %lo(OUTBUF)
    sll t1, k0, 3
    addu t1, t1, t0
4:  sw zero, 0(t0)
    sw zero, 4(t0)
    addiu t0, t0, 8
    bne t0, t1, 4b
    vor $v12, vzero, $v13
    vor $v13, vzero, $v14
    sltiu t0, k0, 2
    bnez t0, 5f
    vor $v12, vzero, $v14
5:  li s7, 0
    j ChunkOut
Work:
    li s6, %lo(OUTBUF)
    li t7, %lo(MASKBUF)
    li t8, %lo(SCRATCH)
    move s7, k0
    # operator 1 of the chunk's first pair, alone; then the pair loop computes the next pair's while it runs
    # operators 2-4 (rsp_fmv_sched.inc)
    move t8, s5
    jal NextCtl
    li t8, %lo(SCRATCH)
    FMV_OP1_FIRST
    beqz s1, Pair
    nop
    jal Rebuild
    nop
Pair:
    # $v20 = O1 of this pair (lanes 0-3 sample n, 4-7 sample n + 1)
    vor $v10, vzero, $v20
    li s4, 0
    sltiu t0, s7, 3
    bnez t0, Last
    addiu t8, s5, 144
    jal NextCtl                 # the next pair's ACT and FBMUL ($v23, $v24); s1 = its masks change
    b Both
Last:
    # the chunk's last pair: the next pair's half (stream B) runs on whatever follows the records and is dropped:
    # the feedback state is kept in FBV around it (with an odd count, FBV already has it: after sample n)
    li s4, 1
    li s1, 0
    andi t0, s7, 1
    bnez t0, Both
    li t0, %lo(FBV)
    sqv $v12, 0, 0, t0
    sqv $v13, 0, 16, t0
    sqv $v14, 0, 32, t0
Both:
    li t8, %lo(SCRATCH)
    FMV_PAIR
    beqz s4, Out
    li t0, %lo(FBV)
    lqv $v12, 0, 0, t0
    lqv $v13, 0, 16, t0
    lqv $v14, 0, 32, t0
Out:
    # result >> 1 + the routed operators >> 1 (clamped): OA OB OC PL PR from MASKBUF
    lqv $v26, 0, 112, t7
    lqv $v27, 0, 128, t7
    lqv $v28, 0, 144, t7
    lqv $v23, 0, 160, t7
    lqv $v24, 0, 176, t7
    vmudm $v29, $v09, $v03      # result >> 1
    vmudm $v30, $v10, $v03
    vand $v30, $v30, $v26
    vadd $v29, $v29, $v30       # + op1 >> 1, clamped
    vmudm $v30, $v11, $v03
    vand $v30, $v30, $v27
    vadd $v29, $v29, $v30
    vmudm $v30, $v15, $v03
    vand $v30, $v30, $v28
    vadd $v29, $v29, $v30
    # sum of the 4 channels of each sample, left and right, in 32 bits:
    # the accumulator gets ch0 + ch1 + ch2 + ch3 shifted left 16 in lanes
    # 0 (sample n) and 4 (sample n + 1); its high and middle halves are the
    # two halves of the int32 sum (|sum| < 2^17), stored as the word
    vor $v05, vzero, $v31.e6    # 1
    vand $v30, $v29, $v23       # left
    vand $v07, $v29, $v24       # right
    vmudh $v06, $v05, $v30.h0
    vmadh $v06, $v05, $v30.h1
    vmadh $v06, $v05, $v30.h2
    vmadh $v06, $v05, $v30.h3
    vsar $v08, COP2_ACC_HI
    vsar $v06, COP2_ACC_MD
    vmudh $v09, $v05, $v07.h0
    vmadh $v09, $v05, $v07.h1
    vmadh $v09, $v05, $v07.h2
    vmadh $v09, $v05, $v07.h3
    vsar $v30, COP2_ACC_HI
    vsar $v09, COP2_ACC_MD
    ssv $v08, 0, 0, s6
    ssv $v06, 0, 2, s6
    ssv $v08, 8, 8, s6
    ssv $v06, 8, 10, s6
    ssv $v30, 0, 4, s6
    ssv $v09, 0, 6, s6
    ssv $v30, 8, 12, s6
    ssv $v09, 8, 14, s6
    addiu s6, s6, 16
    addiu s5, s5, 144
    addiu s7, s7, -2
    beqz s1, 2f
    jal Rebuild                 # the next pair's control words changed: its masks
    nop
2:  bgtz s7, Pair
ChunkOut:
    # write the chunk out
    move s0, k1
    li s4, %lo(OUTBUF)
    sll t0, k0, 3
    addu k1, k1, t0
    addiu t0, t0, -1
    jal DMAOut
    subu s2, s2, k0
    j Chunk

# NextCtl: t8 = the records of a pair. Its control words against LASTCTL (MASKBUF's): the same, s1 = 0 and
# ACT / FBMUL from MASKBUF; changed, s1 = 1 and ACT / FBMUL of that pair computed into SCRATCH 0-31 (as Rebuild).
# $v23 ACT, $v24 FBMUL. Uses t0-t6, t9.
NextCtl:
    lw t0, 0(t8)
    lw t1, 4(t8)
    lw t4, 72(t8)
    lw t5, 76(t8)
    lw t2, %lo(LASTCTL)
    lw t3, %lo(LASTCTL) + 4
    bne t0, t2, 3f
    lw t2, %lo(LASTCTL) + 8
    bne t1, t3, 3f
    lw t3, %lo(LASTCTL) + 12
    bne t4, t2, 3f
    nop
    bne t5, t3, 3f
    li s1, 0
    lqv $v23, 0, 0, t7
    lqv $v24, 0, 192, t7
    jr ra
3:  li s1, 1
    li t9, 0
4:  addu t1, t8, t9
    sltiu t2, t9, 8
    bnez t2, 5f
    nop
    addiu t1, t1, 64            # lanes 4-7: record of sample n + 1 (72 - 8)
5:  lhu t0, 0(t1)
    li t6, %lo(SCRATCH)
    addu t6, t6, t9
    andi t1, t0, 1
    subu t1, zero, t1
    sh t1, 0(t6)                # ACT
    srl t2, t0, 4
    andi t2, t2, 7
    move t3, zero
    beqz t2, 6f
    addiu t2, t2, 6
    li t3, 1
    sllv t3, t3, t2             # 2^(6+fb)
6:  sh t3, 16(t6)               # FBMUL
    addiu t9, t9, 2
    sltiu t1, t9, 16
    bnez t1, 4b
    li t6, %lo(SCRATCH)
    lqv $v23, 0, 0, t6
    lqv $v24, 0, 16, t6
    jr ra

# Rebuild: the masks of the pair at s5 into MASKBUF, its control words into LASTCTL. Uses t0-t6, t9, a0, a1.
Rebuild:
    lw t0, 0(s5)
    lw t1, 4(s5)
    lw t4, 72(s5)
    lw t5, 76(s5)
    sw t0, %lo(LASTCTL)
    sw t1, %lo(LASTCTL) + 4
    sw t4, %lo(LASTCTL) + 8
    sw t5, %lo(LASTCTL) + 12
    li t9, 0
RebuildLane:
    addu t1, s5, t9
    sltiu t2, t9, 8
    bnez t2, 2f
    nop
    addiu t1, t1, 64            # lanes 4-7: record of sample n + 1 (72 - 8)
2:  lhu t0, 0(t1)               # control word
    addu t6, t7, t9             # lane in MASKBUF
    andi a0, t0, 1
    subu a1, zero, a0
    sh a1, 0(t6)                # ACT
    srl t1, t0, 1
    andi t1, t1, 7
    sll t2, t1, 4
    sll t1, t1, 1
    addu t1, t1, t2             # alg * 18
    lhu t2, %lo(ALGMASK) + 0(t1)
    sh t2, 16(t6)
    lhu t2, %lo(ALGMASK) + 2(t1)
    sh t2, 32(t6)
    lhu t2, %lo(ALGMASK) + 4(t1)
    sh t2, 48(t6)
    lhu t2, %lo(ALGMASK) + 6(t1)
    sh t2, 64(t6)
    lhu t2, %lo(ALGMASK) + 8(t1)
    sh t2, 80(t6)
    lhu t2, %lo(ALGMASK) + 10(t1)
    sh t2, 96(t6)
    lhu t2, %lo(ALGMASK) + 12(t1)
    sh t2, 112(t6)
    lhu t2, %lo(ALGMASK) + 14(t1)
    sh t2, 128(t6)
    lhu t2, %lo(ALGMASK) + 16(t1)
    sh t2, 144(t6)
    srl t2, t0, 7
    and t2, t2, a0
    subu t2, zero, t2
    sh t2, 160(t6)               # PL (active and left)
    srl t2, t0, 8
    and t2, t2, a0
    subu t2, zero, t2
    sh t2, 176(t6)               # PR
    srl t2, t0, 4
    andi t2, t2, 7
    move t3, zero
    beqz t2, 1f
    addiu t2, t2, 6
    li t3, 1
    sllv t3, t3, t2             # 2^(6+fb)
1:  sh t3, 192(t6)               # FBMUL
    addiu t9, t9, 2
    sltiu t1, t9, 16
    bnez t1, RebuildLane
    nop
    jr ra
    nop

Done:
    bltz s7, 1f                 # odd count: saved before the last sample n + 1
    li t0, %lo(FBV)
    sqv $v12, 0, 0, t0
    sqv $v13, 0, 16, t0
    sqv $v14, 0, 32, t0
1:  j RSPQ_Loop
