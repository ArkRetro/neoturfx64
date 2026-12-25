############################################################################
# rsp_deemph.S: libopus' two-tap de-emphasis on the RSP (lane C).
#
# Translates deemphasis() of libopus (celt/celt_decoder.c): Copyright (c)
# 2007-2008 CSIRO, 2007-2010 Xiph.Org Foundation, 2008 Gregory Maxwell;
# written by Jean-Marc Valin and Gregory Maxwell; BSD-3-Clause (THIRD_PARTY.md).
# The vmrg split of 32-bit samples follows libdragon's rsp_opus_dsp.S
# (public domain).
#
# deemphasis() of opus/celt_decoder.c (CUSTOM_MODES, coef[1] != 0: the
# CELT modes below 40 kHz, opus/modes.c), stereo, downsample 1, no accum,
# fixed point, with the same result bit for bit. Per channel and sample j:
#
#   t   = x[j] + m                                  (32-bit, wraps)
#   m   = MULT16_32_Q15(coef0, t) - MULT16_32_Q15(coef1, x[j])
#   y   = SIG2WORD16(SHL32(MULT16_32_Q15(coef3, t), 2))
#
# MULT16_32_Q15(a, b) is (int32)(((int64)a * b) >> 15): bits 15..46 of the
# product, floored. SIG2WORD16(v) is SATURATE16((v + 2048) >> 12).
#
# The chain is serial: t[j] = Q15(coef0, t[j-1]) + e[j], with
# e[j] = x[j] - Q15(coef1, x[j-1]) computed ahead, 8 samples at a time. Each
# step is four multiply-accumulates and two accumulator reads, with the
# left channel in lane 0 and the right one in lane 4:
#   ACC  = ef (unsigned) + ei << 16                (vmudm, vmadh by 1)
#   ACC += (tf * 2*coef0) >> 16                    (vmadl, both unsigned)
#   ACC += ti * 2*coef0                            (vmadm, ti signed)
# that is ACC = floor(coef0 * t / 2^15) + e exactly (48 bits), and t is its
# low 32 bits (vsar LO, MD): the C code's 32-bit wrap. The products by coef1
# and coef3 use the same identities, 8 lanes at a time. The step loads
# nothing it needs at once: e comes in with one ldv per step for the next
# group, 4 samples of each channel per register ([L0..L3 R0..R3]), and the
# step picks its pair with a half selector (.h0-.h3: lanes 0 and 4).
#
# The 32-bit samples are split into halves with vmrg as in rsp_opus_dsp.S
# (OPUS_deemphasis), which leaves the 8 samples of a group in the lane order
# 0 4 1 5 2 6 3 7; the chain's selectors follow that order. x[j-1] comes
# from the same split of the input read 4 bytes earlier.
#
# Command 0 (28 bytes):
#   a0: RDRAM address of the left input (int32 x N), 8-aligned
#   a1: RDRAM address of the right input, 8-aligned; bits 24..31: N / 64
#   a2: RDRAM address of the output (int16 x 2N, L R interleaved), 8-aligned
#   a3: RDRAM address of the state (int32 mem[2]), 8-aligned
#   +16: (2*coef0) << 16 | (uint16)(2*coef1)
#   +20: 2*coef3
#   +24: RDRAM address where the state as read is copied first, or 0
############################################################################
#include <rsp_queue.inc>

    .set noreorder
    .set at

    .data

    RSPQ_BeginOverlayHeader
        RSPQ_DefineCommand DeemphCmd, 28
    RSPQ_EndOverlayHeader

    .align 4
    .ascii "KOF98 RSP DEEMPH"

    .align 4
    RSPQ_BeginSavedState
DE_UNUSED: .long 0
    RSPQ_EndSavedState

    .bss

# One chunk is 64 samples of each channel.
    .align 4
            .space 16   # the last sample of the previous chunk at DE_RAWL - 4 (x[-1])
DE_RAWL:    .space 256  # left input chunk (int32)
            .space 16
DE_RAWR:    .space 256
DE_E:       .space 512  # e in the split order: EF_L +0, EF_R +128, EI_L +256, EI_R +384
            .space 16   # the chain's first store of each chunk (the previous step's t) lands here
DE_TF:      .space 256  # t, low halves, L R interleaved
DE_TI:      .space 256  # t, high halves (DE_TF + 256)
DE_Y:       .space 256  # output chunk
DE_ST:      .space 16   # mem[2]
DE_K:       .space 16   # constants

    .text

    #define vk      $v01    /* e0 2*coef0, e1 2*coef1, e2 2*coef3, e3 -1, e4 1, e5 4, e6 16, e7 64 */
    #define v512    $v02
    #define vone    $v03
    #define vtf     $v04    /* t, lanes 0 (L) and 4 (R) */
    #define vti     $v05
    #define vjunk   $v06
    #define efa0    $v07    /* e of a group: positions 0-3 (a) and 4-7 (b), L in lanes 0-3, R in 4-7 */
    #define efb0    $v08
    #define eia0    $v09
    #define eib0    $v10
    #define efa1    $v11    /* ... the next group */
    #define efb1    $v12
    #define eia1    $v13
    #define eib1    $v14
    #define rx0     $v15    /* raw input: x[j], x[j-1] */
    #define rx1     $v16
    #define rp0     $v17
    #define rp1     $v18
    #define vxi     $v19
    #define vxf     $v20
    #define vpi     $v21
    #define vpf     $v22
    #define vdi     $v23
    #define vdf     $v24
    #define vei     $v25
    #define vef     $v26
    #define vb0     $v27
    #define vb1     $v28
    #define vy      $v15    /* output pass (the raw registers are free there) */
    #define vy2     $v16
    #define vtf2    $v17
    #define vti2    $v18

    #define chunks  k0
    #define in_l    a0
    #define in_r    a1
    #define out     a2
    #define state   a3

    .func DeemphCmd
DeemphCmd:
    li t1, 0xFFFFFF
    and in_l, t1
    srl chunks, in_r, 24
    and in_r, t1
    and out, t1
    and state, t1

    # constants
    lw t0, CMD_ADDR(16, 28)
    lw t1, CMD_ADDR(20, 28)
    lw s7, CMD_ADDR(24, 28)
    sw t0, %lo(DE_K)+0(zero)
    sll t1, 16
    ori t1, 0xFFFF
    sw t1, %lo(DE_K)+4(zero)
    li t0, 0x00010004
    sw t0, %lo(DE_K)+8(zero)
    li t0, 0x00100040
    sw t0, %lo(DE_K)+12(zero)
    li s0, %lo(DE_K)
    lqv vk, 0x00,s0
    vor v512, vzero, K512
    vor vone, vzero, vk.e4
    li t0, 0x55                 # vmrg: even lanes from vs
    ctc2 t0, COP2_CTRL_VCC

    # state in (and its copy), first chunk in, x[-1] = 0
    move s0, state
    li s4, %lo(DE_ST)
    jal DMAIn
    li t0, DMA_SIZE(8, 1)
    beqz s7, 1f
    move s0, s7
    li s4, %lo(DE_ST)
    jal DMAOut
    li t0, DMA_SIZE(8, 1)
1:  sw zero, %lo(DE_RAWL)-4(zero)
    sw zero, %lo(DE_RAWR)-4(zero)
    jal DE_Fetch
    nop
    vxor vtf, vtf, vtf
    vxor vti, vti, vti
    li v1, 1                    # first chunk

DE_Chunk:
    jal DMAWaitIdle             # this chunk's input and the previous chunk's output
    nop

    ##### e = x[j] - Q15(coef1, x[j-1]), both channels, 8 groups
    li s1, %lo(DE_RAWL)
    li s2, %lo(DE_RAWR)
    li s3, %lo(DE_E)
    li t3, 8
    # raw of group 0
    lqv rx0, 0x00,s1
    lqv rx1, 0x10,s1
    addiu t4, s1, -4
    lqv rp0, 0x00,t4
    lrv rp0, 0x10,t4
    lqv rp1, 0x10,t4
    lrv rp1, 0x20,t4
DE_Pass:
    # left: split x and x[j-1]
    vor vxf, vzero, rx0.q1
    vmrg vxi, rx0, rx1.q0
    vmrg vxf, vxf, rx1.q1
    vor vpf, vzero, rp0.q1
    vmrg vpi, rp0, rp1.q0
    vmrg vpf, vpf, rp1.q1
    # right raw (the registers are free)
    lqv rx0, 0x00,s2
    lqv rx1, 0x10,s2
    addiu t4, s2, -4
    lqv rp0, 0x00,t4
    vmudn vjunk, vpf, vk.e1     # Q15(coef1, x[j-1]) = bits 16..47 of (2*coef1) * x[j-1]
    vmadh vjunk, vpi, vk.e1;    lrv rp0, 0x10,t4
    vsar vdf, COP2_ACC_MD;      lqv rp1, 0x10,t4
    vsar vdi, COP2_ACC_HI;      lrv rp1, 0x20,t4
    vmudn vjunk, vxf, vk.e4
    vmadh vjunk, vxi, vk.e4
    vmadn vjunk, vdf, vk.e3
    vmadh vjunk, vdi, vk.e3
    vsar vef, COP2_ACC_LO
    vsar vei, COP2_ACC_MD
    # right
    vor vxf, vzero, rx0.q1
    vmrg vxi, rx0, rx1.q0
    vmrg vxf, vxf, rx1.q1;      sqv vef, 0x000,s3
    vor vpf, vzero, rp0.q1;     sqv vei, 0x100,s3
    vmrg vpi, rp0, rp1.q0;      addiu s1, 32
    vmrg vpf, vpf, rp1.q1;      addiu s2, 32
    # left raw of the next group
    lqv rx0, 0x00,s1
    lqv rx1, 0x10,s1
    addiu t4, s1, -4
    lqv rp0, 0x00,t4
    vmudn vjunk, vpf, vk.e1
    vmadh vjunk, vpi, vk.e1;    lrv rp0, 0x10,t4
    vsar vdf, COP2_ACC_MD;      lqv rp1, 0x10,t4
    vsar vdi, COP2_ACC_HI;      lrv rp1, 0x20,t4
    vmudn vjunk, vxf, vk.e4
    vmadh vjunk, vxi, vk.e4
    vmadn vjunk, vdf, vk.e3
    vmadh vjunk, vdi, vk.e3
    vsar vef, COP2_ACC_LO
    vsar vei, COP2_ACC_MD
    addiu t3, -1
    sqv vef, 0x080,s3
    sqv vei, 0x180,s3
    bgtz t3, DE_Pass
    addiu s3, 16

    # x[-1] of the next chunk; e[0] += mem in the first chunk (x[-1] was 0)
    lw t0, %lo(DE_RAWL)+252(zero)
    lw t1, %lo(DE_RAWR)+252(zero)
    sw t0, %lo(DE_RAWL)-4(zero)
    beqz v1, 2f
    sw t1, %lo(DE_RAWR)-4(zero)
    li s3, %lo(DE_E)
    lw t0, %lo(DE_ST)+0(zero)
    jal DE_AddE0
    lw t1, %lo(DE_ST)+4(zero)
    move v1, zero
2:
    # the next chunk's input, while this one goes on
    addiu chunks, -1
    blez chunks, 3f
    nop
    jal DE_Fetch
    nop
3:
    ##### the chain: 64 steps, 16 per iteration (two groups, two register sets)
    li s3, %lo(DE_E)
    li s5, %lo(DE_TF)
    li s6, %lo(DE_TI)
    ldv efa0.e0, 0x000,s3
    ldv efa0.e4, 0x080,s3
    ldv efb0.e0, 0x008,s3
    ldv efb0.e4, 0x088,s3
    ldv eia0.e0, 0x100,s3
    ldv eia0.e4, 0x180,s3
    ldv eib0.e0, 0x108,s3
    ldv eib0.e4, 0x188,s3
    li t3, 4

    # one step: e from ef.sel and ei.sel; stores the previous step's t at pk (offset in the T arrays from s5/s6);
    # loads ldr.lde (a register of the next group) from lo(s3)
#define CHAIN_STEP(ef, ei, sel, pk, ldr, lde, lo) \
    vmudm vjunk, vone, ef.sel;  ssv vtf.e0, (pk),s5;     \
    vmadh vjunk, vone, ei.sel;  ssv vtf.e4, (pk)+2,s5;   \
    vmadl vjunk, vtf, vk.e0;    ssv vti.e0, (pk),s6;     \
    vmadm vjunk, vti, vk.e0;    ssv vti.e4, (pk)+2,s6;   \
    vsar vtf, COP2_ACC_LO;      ldv ldr.lde, (lo),s3;    \
    vsar vti, COP2_ACC_MD

DE_Chain:
    # the first group of the pair (set 0); loads set 1 from s3 + 16
    CHAIN_STEP(efa0, eia0, h0, -4, efa1, e0, 0x010)
    CHAIN_STEP(efa0, eia0, h2,  0, efa1, e4, 0x090)
    CHAIN_STEP(efb0, eib0, h0,  4, efb1, e0, 0x018)
    CHAIN_STEP(efb0, eib0, h2,  8, efb1, e4, 0x098)
    CHAIN_STEP(efa0, eia0, h1, 12, eia1, e0, 0x110)
    CHAIN_STEP(efa0, eia0, h3, 16, eia1, e4, 0x190)
    CHAIN_STEP(efb0, eib0, h1, 20, eib1, e0, 0x118)
    CHAIN_STEP(efb0, eib0, h3, 24, eib1, e4, 0x198)
    addiu s5, 32
    addiu s6, 32
    # the second group (set 1); loads set 0 from s3 + 32
    CHAIN_STEP(efa1, eia1, h0, -4, efa0, e0, 0x020)
    CHAIN_STEP(efa1, eia1, h2,  0, efa0, e4, 0x0A0)
    CHAIN_STEP(efb1, eib1, h0,  4, efb0, e0, 0x028)
    CHAIN_STEP(efb1, eib1, h2,  8, efb0, e4, 0x0A8)
    CHAIN_STEP(efa1, eia1, h1, 12, eia0, e0, 0x120)
    CHAIN_STEP(efa1, eia1, h3, 16, eia0, e4, 0x1A0)
    CHAIN_STEP(efb1, eib1, h1, 20, eib0, e0, 0x128)
    CHAIN_STEP(efb1, eib1, h3, 24, eib0, e4, 0x1A8)
    addiu s5, 32
    addiu s6, 32
    addiu t3, -1
    bgtz t3, DE_Chain
    addiu s3, 32
    ssv vtf.e0, -4,s5
    ssv vtf.e4, -2,s5
    ssv vti.e0, -4,s6
    ssv vti.e4, -2,s6

    ##### y from t, 16 values (8 stereo samples) per iteration
    li s1, %lo(DE_TF)
    li s2, %lo(DE_Y)
    li t3, 8
    lqv vxf, 0x000,s1
    lqv vxi, 0x100,s1
    lqv vtf2, 0x010,s1
    lqv vti2, 0x110,s1
DE_Out:
    vmudl vjunk, vxf, vk.e2
    vmadm vjunk, vxi, vk.e2     # W = Q15(coef3, t)
    vmadn vjunk, v512, vk.e4    # W + 512
    vsar vb0, COP2_ACC_LO
    vsar vb1, COP2_ACC_MD
    vmudl vjunk, vtf2, vk.e2;   addiu s1, 32
    vmadm vjunk, vti2, vk.e2;   lqv vxf, 0x000,s1
    vmadn vjunk, v512, vk.e4;   lqv vxi, 0x100,s1
    vsar vpf, COP2_ACC_LO;      lqv vtf2, 0x010,s1
    vsar vpi, COP2_ACC_MD;      lqv vti2, 0x110,s1
    vmudn vjunk, vb0, vk.e5
    vmadh vjunk, vb1, vk.e5     # 4 * (W + 512): its low 32 bits are SHL32(W, 2) + 2048, wrapped
    vsar vb0, COP2_ACC_LO
    vsar vb1, COP2_ACC_MD
    vmudn vjunk, vpf, vk.e5
    vmadh vjunk, vpi, vk.e5
    vsar vpf, COP2_ACC_LO
    vsar vpi, COP2_ACC_MD
    vmudn vjunk, vb0, vk.e6
    vmadh vy, vb1, vk.e6        # that value >> 12, saturated
    vmudn vjunk, vpf, vk.e6
    vmadh vy2, vpi, vk.e6
    addiu t3, -1
    sqv vy, 0x00,s2
    sqv vy2, 0x10,s2
    bgtz t3, DE_Out
    addiu s2, 32

    move s0, out
    li s4, %lo(DE_Y)
    jal DMAOutAsync
    li t0, DMA_SIZE(256, 1)
    bgtz chunks, DE_Chunk
    addiu out, 256

    ##### mem = Q15(coef0, t) - Q15(coef1, x[N-1])
    li s1, %lo(DE_RAWL) - 4
    li s2, %lo(DE_RAWR) - 4
    lsv vxi.e0, 0,s1
    lsv vxf.e0, 2,s1
    lsv vxi.e4, 0,s2
    lsv vxf.e4, 2,s2
    vmudn vjunk, vxf, vk.e1
    vmadh vjunk, vxi, vk.e1
    vsar vdf, COP2_ACC_MD
    vsar vdi, COP2_ACC_HI
    vmudl vjunk, vtf, vk.e0
    vmadm vjunk, vti, vk.e0
    vmadn vjunk, vdf, vk.e3
    vmadh vjunk, vdi, vk.e3
    vsar vb0, COP2_ACC_LO
    vsar vb1, COP2_ACC_MD
    li s4, %lo(DE_ST)
    ssv vb1.e0, 0,s4
    ssv vb0.e0, 2,s4
    ssv vb1.e4, 4,s4
    ssv vb0.e4, 6,s4
    move s0, state
    jal DMAOut
    li t0, DMA_SIZE(8, 1)
    j RSPQ_Loop
    nop
    .endfunc

    # DE_Fetch: the next 64 samples of each channel into DE_RAWL/DE_RAWR (asynchronous)
    .func DE_Fetch
DE_Fetch:
    move t9, ra
    move s0, in_l
    li s4, %lo(DE_RAWL)
    jal DMAInAsync
    li t0, DMA_SIZE(256, 1)
    move s0, in_r
    li s4, %lo(DE_RAWR)
    jal DMAInAsync
    li t0, DMA_SIZE(256, 1)
    addiu in_l, 256
    jr t9
    addiu in_r, 256
    .endfunc

    # DE_AddE0: e[0] += t0 (left), t1 (right), in the arrays at s3 (32-bit adds)
    .func DE_AddE0
DE_AddE0:
    lhu t4, 0x000(s3)
    lhu t5, 0x100(s3)
    sll t5, 16
    or t4, t5
    addu t4, t0
    sh t4, 0x000(s3)
    srl t4, 16
    sh t4, 0x100(s3)
    lhu t4, 0x080(s3)
    lhu t5, 0x180(s3)
    sll t5, 16
    or t4, t5
    addu t4, t1
    sh t4, 0x080(s3)
    srl t4, 16
    jr ra
    sh t4, 0x180(s3)
    .endfunc
