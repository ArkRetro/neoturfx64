# rsp_mix.S: the YM2610's ADPCM and the last step of each sample on the RSP (lane B; docs/AUDIO.md P6).
#
# After rsp_fmeng / rsp_fmv (the FM, int32 L and R per sample), for a batch of n samples (at most 256):
#   ADPCM-A and ADPCM-B from the batch's records (ym_arec_t, src/audio/ym2610.h: the nibbles each clock takes and
#   the writes that change the output; the CPU's chip keeps the addresses and the flags), decoded as
#   ym2610_arec_run does in C (src/audio/ym2610.c; that one against the CPU's chip: snd_cpu.c SND_AREC_CHECK)
#   x = clamp16(ADPCM + fm)       ym2610_generate's output, L and R
#   y = trunc((float)x * 0.98f)   MAME's neogeo route (0.98) and sound.cpp's conversion of the stream to 16 bits
# y = sign(x) * ((|x| * 1027605) >> 20) for every x in [-32768, 32767] (exhaustive on the host against the IEEE
# single product, tools/ym2610/mix098_check.c), here as (15 |x| + ((|x| * 0xAE15) >> 16)) >> 4: the accumulator
# after vmudl (u x u >> 16) and vmadn (u x s) holds 15 |x| + that floor (< 2^19), read back with vsar and shifted
# by 4 (vmudl / vmudn by 4096).
# The decoders run in the scalar unit sample by sample; it has no multiplier, so the products by a step or a scale
# are shifts and adds of the factor's bits. ADPCM-A's six outputs and their sums in vectors at each clock (VSUMS);
# ADPCM-B's interpolation and volume in vectors, eight samples at a time:
#   (prev * (0x10000 - pos) + acc * pos) >> 16 = bits 16-31 of acc * pos + prev * ((-pos) & 0xffff)
#   + (pos == 0 ? prev << 16 : 0)   (vmudm, vmadm, vmadh: the sum fits in 32 bits)
#   (r * vol) >> 9 = (r * (vol << 7)) >> 16   (vmudm)
# Lanes past the batch's end are 0. The DMAs: the records whole (960 bytes), the FM by chunk (8 bytes a sample),
# the output by chunk rounded up to 8 bytes (an odd count writes one pair more: the CPU's buffers have room).
#include <rsp_queue.inc>

#define CH 32                           /* samples per FM / output DMA (multiple of 8) */
#define AREC_SIZE 960                   /* sizeof(ym_arec_t) */
#define AR_CLK 16                       /* offsetof aclk */
#define AR_BC 368                       /* offsetof bcode */
#define AR_EV 640                       /* offsetof ev */
#define F_RAW 1                         /* the output is x (clamped, before the mix): the CPU mixes */
#define F_XOUT 2                        /* x to the fifth argument too (KOF_FM_CHECK) */

    .set noreorder
    .set at

    .data

RSPQ_BeginOverlayHeader
    RSPQ_DefineCommand MixCmd_Run, 20    # a0 = samples | flags << 20, a1 = records, a2 = FM (int32 x 2), a3 = output (int16 x 2), 5th: x output
    RSPQ_DefineCommand MixCmd_Reset, 4   # the chip's reset: the decoders' start values (ym2610_arec_st_reset)
    RSPQ_DefineCommand MixCmd_Init, 4    # a0 = ym2610_arec_tables() (144 bytes)
RSPQ_EndOverlayHeader

    .align 4
MIXK:   .half 0xAE15, 0xAE15, 0xAE15, 0xAE15, 0xAE15, 0xAE15, 0xAE15, 0xAE15
        .half 15, 15, 15, 15, 15, 15, 15, 15
        .half 4096, 4096, 4096, 4096, 4096, 4096, 4096, 4096
        .half 1, 1, 1, 1, 1, 1, 1, 1
        .half 0xfffc, 0xfffc, 0xfffc, 0xfffc, 0xfffc, 0xfffc, 0xfffc, 0xfffc
        .half 0x8000, 0x8000, 0x8000, 0x8000, 0x8000, 0x8000, 0x8000, 0x8000
        .half 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff
        .half 0, 1, 2, 3, 4, 5, 6, 7
AK:     .half 7, 8, 0x2000, 0x0fff, 16, 48, 0, 0   # AClock's constants (e0-e5)

    .align 4
RSPQ_BeginSavedState
TABLES: .space 144                      # s_steps_a[49] at 0, s_step_inc_a[8] at 100, ADPCM-B scale[8] at 116
A_S16:  .half 0, 0, 0, 0, 0, 0, 0, 0    # each channel's (int16)(acc << 4) (VSUMS; lanes 6, 7 stay 0)
A_FACT: .half 0, 0, 0, 0, 0, 0, 0, 0    # mul << (16 - shift)
A_MLV:  .half 0, 0, 0, 0, 0, 0, 0, 0    # 0xffff if panned left
A_MRV:  .half 0, 0, 0, 0, 0, 0, 0, 0
A_ACC:  .half 0, 0, 0, 0, 0, 0, 0, 0    # (lanes 6, 7 stay 0)
A_STEP: .half 0, 0, 0, 0, 0, 0, 0, 0
ASUM:   .word 0, 0                      # the outputs' sums, L and R
BPREV:  .half 0
BACC:   .half 0
BSTEP:  .half 127
BVOL7:  .half 0
BML:    .half 0                         # 0xffff if panned left
BMR:    .half 0
BPOS:   .half 0
BRATE:  .half 0
BPLAY:  .half 0
        .half 0
RSPQ_EndSavedState

    .bss
    .align 4
AREC:   .space AREC_SIZE
FMBUF:  .space CH * 8
OUTB:   .space CH * 4
XOUTB:  .space CH * 4
LACC:   .space 16                       # ADPCM-B, per lane: acc, prev, pos, (-pos) & 0xffff, prev if pos == 0,
LPREV:  .space 16                       # vol << 7, the pan masks
LPOS:   .space 16
LNPOS:  .space 16
LPREVZ: .space 16
LVOL:   .space 16
LML:    .space 16
LMR:    .space 16
BOL:    .space 16                       # ADPCM-B's output L, R
BOR:    .space 16
LASL:   .space 32                       # ADPCM-A's sums (int32 lanes)
LASR:   .space 32
EVEND:  .space 4                        # the events' end
CHUNKN: .space 4                        # the chunk's samples
FMPTR:  .space 4                        # the FM pointer (DMEM)
    .align 4
ASCR:   .space 64                       # AClock: the nibbles, s_step_inc_a[d & 7], s_steps_a[step], reset masks

    .text
    .set reorder

# registers through MixCmd_Run: a0 flags, a1 x output (RDRAM), k1 output (RDRAM), s3 FM (RDRAM), s2 samples left,
# s6 the sample's index in the batch, a2 event pointer, a3 next event's sample (0xffff: none), v0 clock pointer,
# v1 next clock's sample (0xffff: none), fp clocks left, t8 ADPCM-B code pointer, t9 ADPCM-B position, k0 its rate,
# s1 ADPCM-B playing, sp samples left in the chunk, s5 the lane (pass 1) or the FM pointer (pass 2, kept in FMPTR),
# s7 output pointer, s0 lanes in the group.
# Scratch: t0-t7, s4.

# ASUM (ADPCM-A's L and R sums) from all six channels at once: each one's adpcma_value
# ((int16)(acc << 4) * mul) >> shift & ~3 is (S * FACT) >> 16 & ~3 with S = (int16)(acc << 4) and
# FACT = mul << (16 - shift) (shift 5-16, mul 0-15: FACT < 2^15; vmudm's high half is the floor, as the arithmetic
# shift), masked by the pans and summed lane by lane in the accumulator (<< 16: bits 32-47 and 16-31 the int32 sum).
# Uses t4, t5, $v24-$v28 ($v19 = 0xfffc, $v23 = 1)
    .macro VSUMS
    li t4, %lo(A_S16)
    lqv $v24, 0, 0, t4          # S
    lqv $v25, 0, 16, t4         # FACT
    lqv $v26, 0, 32, t4         # 0xffff where panned left
    lqv $v27, 0, 48, t4         # right
    vmudm $v24, $v24, $v25
    vand $v24, $v24, $v19       # the values (lanes 6, 7: 0)
    vand $v26, $v26, $v24
    vand $v27, $v27, $v24
    vmudh $v28, $v23, $v26.e0
    vmadh $v28, $v23, $v26.e1
    vmadh $v28, $v23, $v26.e2
    vmadh $v28, $v23, $v26.e3
    vmadh $v28, $v23, $v26.e4
    vmadh $v28, $v23, $v26.e5
    vsar $v28, COP2_ACC_HI
    vsar $v25, COP2_ACC_MD
    mfc2 t4, $v28.e0
    mfc2 t5, $v25.e0
    sll t4, t4, 16
    andi t5, t5, 0xffff
    or t4, t4, t5
    sw t4, %lo(ASUM) + 0
    vmudh $v28, $v23, $v27.e0
    vmadh $v28, $v23, $v27.e1
    vmadh $v28, $v23, $v27.e2
    vmadh $v28, $v23, $v27.e3
    vmadh $v28, $v23, $v27.e4
    vmadh $v28, $v23, $v27.e5
    vsar $v28, COP2_ACC_HI
    vsar $v25, COP2_ACC_MD
    mfc2 t4, $v28.e0
    mfc2 t5, $v25.e0
    sll t4, t4, 16
    andi t5, t5, 0xffff
    or t4, t4, t5
    sw t4, %lo(ASUM) + 4
    .endm

MixCmd_Init:
    move s0, a0
    li s4, %lo(TABLES)
    li t0, DMA_SIZE(144, 1)
    jal DMAIn
    j RSPQ_Loop

MixCmd_Reset:
    sw zero, %lo(ASUM) + 0
    sw zero, %lo(ASUM) + 4
    li t0, 0
1:  srl t1, t0, 1
    sh zero, %lo(A_S16)(t1)
    sh zero, %lo(A_ACC)(t1)
    sh zero, %lo(A_STEP)(t1)
    addiu t0, t0, 4
    sltiu t1, t0, 24
    bnez t1, 1b
    sh zero, %lo(BPREV)
    sh zero, %lo(BACC)
    li t0, 127
    sh t0, %lo(BSTEP)
    sh zero, %lo(BPOS)
    j RSPQ_Loop

MixCmd_Run:
    andi s2, a0, 0xffff         # samples
    srl a0, a0, 20
    andi a0, a0, 0xf            # flags
    move s3, a2                 # FM
    move k1, a3                 # output
    move s0, a1                 # the records
    lw a1, CMD_ADDR(16, 20)     # x output
    li s4, %lo(AREC)
    li t0, DMA_SIZE(AREC_SIZE, 1)
    jal DMAIn
    li a2, %lo(AREC) + AR_EV
    lhu t0, %lo(AREC) + 6       # event halfwords
    sll t0, t0, 1
    addu t0, t0, a2
    sw t0, %lo(EVEND)
    li a3, 0xffff
    beq a2, t0, 1f
    lhu a3, 0(a2)
1:  li v0, %lo(AREC) + AR_CLK
    lhu fp, %lo(AREC) + 0       # clocks
    li v1, 0xffff
    beqz fp, 2f
    lhu v1, %lo(AREC) + 2       # the first one's sample
2:  li t8, %lo(AREC) + AR_BC
    lhu t9, %lo(BPOS)
    lhu k0, %lo(BRATE)
    lhu s1, %lo(BPLAY)
    li s6, 0
    li t0, %lo(MIXK)
    lqv $v20, 0, 0, t0          # 0xAE15
    lqv $v21, 0, 16, t0         # 15
    lqv $v22, 0, 32, t0         # 4096
    lqv $v23, 0, 48, t0         # 1
    lqv $v19, 0, 64, t0         # 0xfffc
Chunk:
    beqz s2, Done
    move sp, s2
    sltiu t1, s2, CH + 1
    bnez t1, 1f
    li sp, CH                   # samples in this chunk
1:  subu s2, s2, sp
    sw sp, %lo(CHUNKN)
    # the FM: 8 bytes a sample
    move s0, s3
    li s4, %lo(FMBUF)
    sll t0, sp, 3
    addu s3, s3, t0
    addiu t0, t0, -1
    jal DMAIn
    sw s4, %lo(FMPTR)
    li s7, %lo(OUTB)
Group:
    move s0, sp
    sltiu t1, sp, 9
    bnez t1, 1f
    li s0, 8                    # lanes in this group
1:  subu sp, sp, s0
    li s5, 0                    # lane * 2 (the subroutines take t0-t7)
Pass1:
    bne s6, a3, 1f
    jal ApplyEvents
1:  bne s6, v1, 2f
    jal AClock
2:  beqz s1, 3f                 # ADPCM-B not playing: the position stays
    addu t9, t9, k0
    srl t0, t9, 16
    beqz t0, 3f
    andi t9, t9, 0xffff
    jal BCarry
3:  lh t0, %lo(BACC)
    sh t0, %lo(LACC)(s5)
    lh t1, %lo(BPREV)
    sh t1, %lo(LPREV)(s5)
    sh t9, %lo(LPOS)(s5)
    subu t2, zero, t9
    sh t2, %lo(LNPOS)(s5)       # (-pos) & 0xffff
    move t2, zero
    bnez t9, 4f
    move t2, t1
4:  sh t2, %lo(LPREVZ)(s5)
    lhu t0, %lo(BVOL7)
    sh t0, %lo(LVOL)(s5)
    lhu t0, %lo(BML)
    sh t0, %lo(LML)(s5)
    lhu t0, %lo(BMR)
    sh t0, %lo(LMR)(s5)
    sll t4, s5, 1
    lw t0, %lo(ASUM) + 0
    sw t0, %lo(LASL)(t4)
    lw t0, %lo(ASUM) + 4
    sw t0, %lo(LASR)(t4)
    addiu s6, s6, 1
    addiu s5, s5, 2
    sll t0, s0, 1
    bne s5, t0, Pass1
5:  sltiu t0, s5, 16            # lanes past the batch: 0
    beqz t0, 6f
    sh zero, %lo(LACC)(s5)
    sh zero, %lo(LPREV)(s5)
    sh zero, %lo(LPOS)(s5)
    sh zero, %lo(LNPOS)(s5)
    sh zero, %lo(LPREVZ)(s5)
    sh zero, %lo(LVOL)(s5)
    sh zero, %lo(LML)(s5)
    sh zero, %lo(LMR)(s5)
    sll t4, s5, 1
    sw zero, %lo(LASL)(t4)
    sw zero, %lo(LASR)(t4)
    addiu s5, s5, 2
    b 5b
6:  # ADPCM-B: interpolation, volume, pan
    li t0, %lo(LACC)
    lqv $v01, 0, 0, t0          # acc
    lqv $v02, 0, 16, t0         # prev
    lqv $v03, 0, 32, t0         # pos
    lqv $v04, 0, 48, t0         # (-pos) & 0xffff
    lqv $v05, 0, 64, t0         # pos == 0 ? prev : 0
    lqv $v06, 0, 80, t0         # vol << 7
    lqv $v07, 0, 96, t0         # pan masks
    lqv $v08, 0, 112, t0
    vmudm $v09, $v01, $v03      # acc * pos
    vmadm $v09, $v02, $v04      # + prev * ((-pos) & 0xffff)
    vmadh $v09, $v05, $v23      # + (pos == 0 ? prev : 0) << 16
    vsar $v10, COP2_ACC_MD      # r: the sum >> 16
    vmudm $v10, $v10, $v06      # (r * vol) >> 9
    vand $v11, $v10, $v07
    vand $v12, $v10, $v08
    li t0, %lo(BOL)
    sqv $v11, 0, 0, t0
    sqv $v12, 0, 16, t0
    # x = clamp16(ADPCM-A + ADPCM-B + FM) and |x| for the 8 lanes in vectors: the int32 sums as high and low
    # halves (FM: L, R int32 a sample; ADPCM-A: LASL / LASR int32 a lane; ADPCM-B: int16), added with vaddc
    # (the low halves' carry) and vadd (high + high + carry; |high| <= 2, no saturation); clamp16: the low half
    # where the high one is its sign, else 0x8000 / 0x7fff by the high one's sign; |x| = (x ^ -1) + 1 modulo 2^16
    # where x < 0 (0x8000 for -32768, as the unsigned operand of the mix); lanes past the group's samples: 0
    lw s5, %lo(FMPTR)
    li t4, %lo(LASL)
    li t5, %lo(LASR)
    lsv $v13, 0, 0, s5
    lsv $v14, 0, 2, s5
    lsv $v15, 0, 4, s5
    lsv $v16, 0, 6, s5
    lsv $v13, 2, 8, s5
    lsv $v14, 2, 10, s5
    lsv $v15, 2, 12, s5
    lsv $v16, 2, 14, s5
    lsv $v13, 4, 16, s5
    lsv $v14, 4, 18, s5
    lsv $v15, 4, 20, s5
    lsv $v16, 4, 22, s5
    lsv $v13, 6, 24, s5
    lsv $v14, 6, 26, s5
    lsv $v15, 6, 28, s5
    lsv $v16, 6, 30, s5
    lsv $v13, 8, 32, s5
    lsv $v14, 8, 34, s5
    lsv $v15, 8, 36, s5
    lsv $v16, 8, 38, s5
    lsv $v13, 10, 40, s5
    lsv $v14, 10, 42, s5
    lsv $v15, 10, 44, s5
    lsv $v16, 10, 46, s5
    lsv $v13, 12, 48, s5
    lsv $v14, 12, 50, s5
    lsv $v15, 12, 52, s5
    lsv $v16, 12, 54, s5
    lsv $v13, 14, 56, s5
    lsv $v14, 14, 58, s5
    lsv $v15, 14, 60, s5
    lsv $v16, 14, 62, s5
    lsv $v17, 0, 0, t4
    lsv $v18, 0, 2, t4
    lsv $v24, 0, 0, t5
    lsv $v25, 0, 2, t5
    lsv $v17, 2, 4, t4
    lsv $v18, 2, 6, t4
    lsv $v24, 2, 4, t5
    lsv $v25, 2, 6, t5
    lsv $v17, 4, 8, t4
    lsv $v18, 4, 10, t4
    lsv $v24, 4, 8, t5
    lsv $v25, 4, 10, t5
    lsv $v17, 6, 12, t4
    lsv $v18, 6, 14, t4
    lsv $v24, 6, 12, t5
    lsv $v25, 6, 14, t5
    lsv $v17, 8, 16, t4
    lsv $v18, 8, 18, t4
    lsv $v24, 8, 16, t5
    lsv $v25, 8, 18, t5
    lsv $v17, 10, 20, t4
    lsv $v18, 10, 22, t4
    lsv $v24, 10, 20, t5
    lsv $v25, 10, 22, t5
    lsv $v17, 12, 24, t4
    lsv $v18, 12, 26, t4
    lsv $v24, 12, 24, t5
    lsv $v25, 12, 26, t5
    lsv $v17, 14, 28, t4
    lsv $v18, 14, 30, t4
    lsv $v24, 14, 28, t5
    lsv $v25, 14, 30, t5
    li t0, %lo(BOL)
    lqv $v26, 0, 0, t0          # ADPCM-B L
    lqv $v27, 0, 16, t0         # ADPCM-B R
    li t0, %lo(MIXK)
    lqv $v31, 0, 80, t0         # 0x8000
    lqv $v30, 0, 96, t0         # 0x7fff
    lqv $v29, 0, 112, t0        # the lane numbers
    mtc2 s0, $v28.e0
    vlt $v28, $v29, $v28.e0     # lanes in the group
    vnor $v29, vzero, vzero     # all ones
    vmrg $v28, $v29, vzero      # their mask
    vlt $v12, $v26, vzero
    vmrg $v12, $v29, vzero      # ADPCM-B L's high half (sign)
    vlt $v10, $v27, vzero
    vmrg $v10, $v29, vzero      # R
    vaddc $v14, $v14, $v18      # FM + ADPCM-A, L
    vadd $v13, $v13, $v17
    vaddc $v14, $v14, $v26      # + ADPCM-B
    vadd $v13, $v13, $v12
    vaddc $v16, $v16, $v25      # R
    vadd $v15, $v15, $v24
    vaddc $v16, $v16, $v27
    vadd $v15, $v15, $v10
    vlt $v17, $v13, vzero
    vmrg $v17, $v31, $v30       # saturation value, L
    vlt $v18, $v14, vzero
    vmrg $v18, $v29, vzero      # the low half's sign
    veq $v18, $v13, $v18
    vmrg $v01, $v14, $v17       # x L
    vand $v01, $v01, $v28
    vlt $v17, $v15, vzero
    vmrg $v17, $v31, $v30
    vlt $v18, $v16, vzero
    vmrg $v18, $v29, vzero
    veq $v18, $v15, $v18
    vmrg $v11, $v16, $v17       # x R
    vand $v11, $v11, $v28
    vxor $v02, $v01, $v29
    vaddc $v02, $v02, $v23      # -x modulo 2^16
    vlt $v17, $v01, vzero
    vmrg $v02, $v02, $v01       # |x| L
    vxor $v12, $v11, $v29
    vaddc $v12, $v12, $v23
    vlt $v17, $v11, vzero
    vmrg $v12, $v12, $v11       # |x| R
    sll t0, s0, 3
    addu s5, s5, t0
    sw s5, %lo(FMPTR)
    vmudl $v03, $v02, $v20      # acc = (|x| * 0xAE15) >> 16
    vmadn $v03, $v02, $v21      # acc += |x| * 15
    vsar $v04, COP2_ACC_LO
    vsar $v05, COP2_ACC_MD
    vmudl $v04, $v04, $v22      # low 16 bits >> 4
    vmudn $v05, $v05, $v22      # bits 16-18 << 12
    vor $v04, $v04, $v05        # |y|
    vsub $v05, vzero, $v04
    vlt $v06, $v01, vzero       # x < 0
    vmrg $v04, $v05, $v04       # y
    vmudl $v13, $v12, $v20
    vmadn $v13, $v12, $v21
    vsar $v14, COP2_ACC_LO
    vsar $v15, COP2_ACC_MD
    vmudl $v14, $v14, $v22
    vmudn $v15, $v15, $v22
    vor $v14, $v14, $v15
    vsub $v15, vzero, $v14
    vlt $v16, $v11, vzero
    vmrg $v14, $v15, $v14
    andi t0, a0, F_RAW
    beqz t0, 1f
    vor $v04, $v01, vzero       # the output is x
    vor $v14, $v11, vzero
1:  ssv $v04, 0, 0, s7
    ssv $v14, 0, 2, s7
    ssv $v04, 2, 4, s7
    ssv $v14, 2, 6, s7
    ssv $v04, 4, 8, s7
    ssv $v14, 4, 10, s7
    ssv $v04, 6, 12, s7
    ssv $v14, 6, 14, s7
    ssv $v04, 8, 16, s7
    ssv $v14, 8, 18, s7
    ssv $v04, 10, 20, s7
    ssv $v14, 10, 22, s7
    ssv $v04, 12, 24, s7
    ssv $v14, 12, 26, s7
    ssv $v04, 14, 28, s7
    ssv $v14, 14, 30, s7
    andi t0, a0, F_XOUT
    beqz t0, 2f
    addiu t0, s7, XOUTB - OUTB
    ssv $v01, 0, 0, t0
    ssv $v11, 0, 2, t0
    ssv $v01, 2, 4, t0
    ssv $v11, 2, 6, t0
    ssv $v01, 4, 8, t0
    ssv $v11, 4, 10, t0
    ssv $v01, 6, 12, t0
    ssv $v11, 6, 14, t0
    ssv $v01, 8, 16, t0
    ssv $v11, 8, 18, t0
    ssv $v01, 10, 20, t0
    ssv $v11, 10, 22, t0
    ssv $v01, 12, 24, t0
    ssv $v11, 12, 26, t0
    ssv $v01, 14, 28, t0
    ssv $v11, 14, 30, t0
2:  addiu s7, s7, 32
    bnez sp, Group
    # the chunk out (rounded up to 8 bytes)
    lw t1, %lo(CHUNKN)
    sll t1, t1, 2
    addiu t0, t1, 7
    li t2, ~7
    and t0, t0, t2
    addiu t0, t0, -1
    move s0, k1
    li s4, %lo(OUTB)
    jal DMAOut
    addu k1, k1, t1
    andi t2, a0, F_XOUT
    beqz t2, Chunk
    move s0, a1
    li s4, %lo(XOUTB)
    jal DMAOut
    addu a1, a1, t1
    b Chunk

Done:
    bne s6, a3, 1f              # the events after the batch's last sample
    jal ApplyEvents
1:  sh t9, %lo(BPOS)
    sh k0, %lo(BRATE)
    sh s1, %lo(BPLAY)
    j RSPQ_Loop

# the events at sample s6 (arec_apply)
ApplyEvents:
    lhu t0, 2(a2)
    srl t1, t0, 8
    li t2, 1
    beq t1, t2, EvKey
    li t2, 2
    beq t1, t2, EvVol
    andi t2, t0, 1              # ADPCM-B
    beqz t2, 1f
    sh zero, %lo(BPREV)
    sh zero, %lo(BACC)
    li t2, 127
    sh t2, %lo(BSTEP)
1:  lhu t9, 4(a2)
    lhu k0, 6(a2)
    lhu t2, 8(a2)
    sh t2, %lo(BVOL7)
    lhu t2, 10(a2)
    andi s1, t2, 1
    srl t3, t2, 1
    andi t3, t3, 1
    subu t3, zero, t3
    sh t3, %lo(BML)
    srl t3, t2, 2
    andi t3, t3, 1
    subu t3, zero, t3
    sh t3, %lo(BMR)
    addiu a2, a2, 12
    b EvNext
EvKey:                          # key on: accumulator and step 0
    andi t1, t0, 0x3f
    li t2, 0
    li t3, 0
2:  andi t4, t1, 1
    beqz t4, 3f
    sh zero, %lo(A_ACC)(t2)
    sh zero, %lo(A_STEP)(t2)
    sh zero, %lo(A_S16)(t2)
3:  srl t1, t1, 1
    addiu t2, t2, 2
    addiu t3, t3, 4
    bnez t1, 2b
    addiu a2, a2, 4
    b EvSums
EvVol:                          # a channel's output parameters
    andi t1, t0, 7
    sll t2, t1, 1
    lhu t3, 4(a2)               # mul
    lhu t4, 6(a2)               # shift | panL << 8 | panR << 9
    andi t5, t4, 0xff
    li t6, 16
    subu t5, t6, t5
    sllv t3, t3, t5
    sh t3, %lo(A_FACT)(t2)      # mul << (16 - shift)
    srl t5, t4, 8
    andi t5, t5, 1
    subu t5, zero, t5
    sh t5, %lo(A_MLV)(t2)
    srl t5, t4, 9
    andi t5, t5, 1
    subu t5, zero, t5
    sh t5, %lo(A_MRV)(t2)
    addiu a2, a2, 8
EvSums:
    VSUMS
EvNext:
    lw t0, %lo(EVEND)
    li a3, 0xffff
    beq a2, t0, 4f
    lhu a3, 0(a2)
4:  beq a3, s6, ApplyEvents
    jr ra

# an ADPCM-A clock (the arec_run loop's): each channel's nibble or its accumulator to 0
AClock:
    lw t0, 0(v0)
    addiu v0, v0, 4
    addiu fp, fp, -1
    addiu v1, v1, 3
    bnez fp, 1f
    li v1, 0xffff               # no more clocks in the batch
1:  srl t1, t0, 24              # the bits "accumulator to 0"
    # the six channels' clock (ym2610_arec_run's ADPCM-A step) in the lanes: per channel the scalar unit puts the
    # nibble d, s_step_inc_a[d & 7], s_steps_a[step] and the reset mask in ASCR; then
    #   delta = ((2 (d & 7) + 1) * s) >> 3, negated if d & 8 (the product < 2^15: vmudn's low half; >> 3: vmudl
    #   by 0x2000); acc = (acc + delta) & 0xfff; S16 = (int16)(acc << 4) (vmudn by 16: the low half);
    #   step = clamp(step + inc, 0, 48); reset: acc = S16 = 0, step kept (its other lanes are left as they were).
    # Lanes 6, 7 as reset (they stay 0).
    andi t2, t1, 0x3f
    li t3, 0x3f
    bne t2, t3, 2f
    li t4, %lo(A_ACC)           # all six channels reset: acc and S16 0 (step kept), the sums 0
    sqv vzero, 0, 0, t4
    li t4, %lo(A_S16)
    sqv vzero, 0, 0, t4
    sw zero, %lo(ASUM) + 0
    sw zero, %lo(ASUM) + 4
    jr ra
2:  li t3, %lo(ASCR)
    andi t7, t1, 1
    subu t7, zero, t7
    sh t7, 48(t3)
    bnez t7, 30f              # reset: its other lanes are not used
    andi t4, t0, 15
    sh t4, 0(t3)
    andi t5, t4, 7
    sll t5, t5, 1
    lh t5, %lo(TABLES) + 100(t5)
    sh t5, 16(t3)
    lhu t6, %lo(A_STEP) + 0
    sll t6, t6, 1
    lhu t6, %lo(TABLES)(t6)
    sh t6, 32(t3)
30: srl t0, t0, 4
    srl t1, t1, 1
    andi t7, t1, 1
    subu t7, zero, t7
    sh t7, 50(t3)
    bnez t7, 31f              # reset: its other lanes are not used
    andi t4, t0, 15
    sh t4, 2(t3)
    andi t5, t4, 7
    sll t5, t5, 1
    lh t5, %lo(TABLES) + 100(t5)
    sh t5, 18(t3)
    lhu t6, %lo(A_STEP) + 2
    sll t6, t6, 1
    lhu t6, %lo(TABLES)(t6)
    sh t6, 34(t3)
31: srl t0, t0, 4
    srl t1, t1, 1
    andi t7, t1, 1
    subu t7, zero, t7
    sh t7, 52(t3)
    bnez t7, 32f              # reset: its other lanes are not used
    andi t4, t0, 15
    sh t4, 4(t3)
    andi t5, t4, 7
    sll t5, t5, 1
    lh t5, %lo(TABLES) + 100(t5)
    sh t5, 20(t3)
    lhu t6, %lo(A_STEP) + 4
    sll t6, t6, 1
    lhu t6, %lo(TABLES)(t6)
    sh t6, 36(t3)
32: srl t0, t0, 4
    srl t1, t1, 1
    andi t7, t1, 1
    subu t7, zero, t7
    sh t7, 54(t3)
    bnez t7, 33f              # reset: its other lanes are not used
    andi t4, t0, 15
    sh t4, 6(t3)
    andi t5, t4, 7
    sll t5, t5, 1
    lh t5, %lo(TABLES) + 100(t5)
    sh t5, 22(t3)
    lhu t6, %lo(A_STEP) + 6
    sll t6, t6, 1
    lhu t6, %lo(TABLES)(t6)
    sh t6, 38(t3)
33: srl t0, t0, 4
    srl t1, t1, 1
    andi t7, t1, 1
    subu t7, zero, t7
    sh t7, 56(t3)
    bnez t7, 34f              # reset: its other lanes are not used
    andi t4, t0, 15
    sh t4, 8(t3)
    andi t5, t4, 7
    sll t5, t5, 1
    lh t5, %lo(TABLES) + 100(t5)
    sh t5, 24(t3)
    lhu t6, %lo(A_STEP) + 8
    sll t6, t6, 1
    lhu t6, %lo(TABLES)(t6)
    sh t6, 40(t3)
34: srl t0, t0, 4
    srl t1, t1, 1
    andi t7, t1, 1
    subu t7, zero, t7
    sh t7, 58(t3)
    bnez t7, 35f              # reset: its other lanes are not used
    andi t4, t0, 15
    sh t4, 10(t3)
    andi t5, t4, 7
    sll t5, t5, 1
    lh t5, %lo(TABLES) + 100(t5)
    sh t5, 26(t3)
    lhu t6, %lo(A_STEP) + 10
    sll t6, t6, 1
    lhu t6, %lo(TABLES)(t6)
    sh t6, 42(t3)
35: srl t0, t0, 4
    srl t1, t1, 1
    li t7, -1
    sh t7, 60(t3)
    sh t7, 62(t3)
    lqv $v01, 0, 0, t3          # d
    lqv $v02, 0, 16, t3         # inc
    lqv $v03, 0, 32, t3         # s
    lqv $v04, 0, 48, t3         # reset
    li t4, %lo(A_ACC)
    lqv $v05, 0, 0, t4          # acc
    lqv $v06, 0, 16, t4         # step
    li t5, %lo(AK)
    lqv $v07, 0, 0, t5
    vaddc $v08, vzero, vzero    # VCO to 0
    vand $v08, $v01, $v07.e0    # d & 7
    vadd $v08, $v08, $v08
    vadd $v08, $v08, $v23       # 2 (d & 7) + 1
    vmudn $v09, $v03, $v08      # s * that
    vmudl $v09, $v09, $v07.e2   # >> 3
    vsub $v10, vzero, $v09
    vand $v11, $v01, $v07.e1    # d & 8
    vne $v11, $v11, vzero
    vmrg $v09, $v10, $v09       # delta
    vadd $v05, $v05, $v09
    vand $v05, $v05, $v07.e3    # acc
    vmudn $v10, $v05, $v07.e4   # S16
    vadd $v06, $v06, $v02
    vlt $v11, $v06, vzero
    vmrg $v06, vzero, $v06
    vlt $v11, $v06, $v07.e5
    vmrg $v06, $v06, $v07.e5    # step
    lqv $v12, 0, 16, t4         # the old step
    vne $v11, $v04, vzero       # reset
    vmrg $v05, vzero, $v05
    vmrg $v10, vzero, $v10
    vmrg $v06, $v12, $v06
    sqv $v05, 0, 0, t4
    sqv $v06, 0, 16, t4
    li t4, %lo(A_S16)
    sqv $v10, 0, 0, t4
    VSUMS
    jr ra

# ADPCM-B: the position passed 0x10000 (t9 the new one); the next code
BCarry:
    lbu t0, 0(t8)
    addiu t8, t8, 1
    andi t1, t0, 0x20
    beqz t1, 1f
    sh zero, %lo(BPREV)         # the end without repeat
    sh zero, %lo(BACC)
    move s1, zero
    jr ra
1:  andi t1, t0, 0x10
    beqz t1, 2f
    move t9, zero               # the restart (end with repeat)
    sh zero, %lo(BPREV)
    sh zero, %lo(BACC)
    li t1, 127
    sh t1, %lo(BSTEP)
2:  andi t4, t0, 15             # the nibble d
    lh t5, %lo(BACC)
    sh t5, %lo(BPREV)           # prev = acc
    lhu t6, %lo(BSTEP)
    # the two products in the vector unit (lane 0: step * (2 (d & 7) + 1), lane 1: step * scale[d & 7]; vmudn:
    # step unsigned, the factors < 2^15; the 32-bit products from the accumulator's low and middle halves)
    andi t1, t4, 7
    sll t7, t1, 1
    addiu t7, t7, 1
    sll t1, t1, 1
    lhu t1, %lo(TABLES) + 116(t1)
    mtc2 t6, $v13.e0
    mtc2 t6, $v13.e1
    mtc2 t7, $v14.e0
    mtc2 t1, $v14.e1
    vmudn $v15, $v13, $v14
    vsar $v15, COP2_ACC_LO
    vsar $v16, COP2_ACC_MD
    mfc2 t7, $v15.e0
    mfc2 s4, $v16.e0
    andi t7, t7, 0xffff
    sll s4, s4, 16
    or t7, t7, s4
    sra t7, t7, 3               # delta = ((2 (d & 7) + 1) * step) >> 3
    andi s4, t4, 8
    beqz s4, 6f
    subu t7, zero, t7
6:  addu t5, t5, t7             # acc = clamp(acc + delta, -32768, 32767)
    li s4, 32767
    slt t1, s4, t5
    beqz t1, 7f
    move t5, s4
7:  li s4, -32768
    slt t1, t5, s4
    beqz t1, 8f
    move t5, s4
8:  sh t5, %lo(BACC)
    mfc2 t7, $v15.e1            # step = clamp((step * scale[d & 7]) >> 6, 127, 24576)
    mfc2 s4, $v16.e1
    andi t7, t7, 0xffff
    sll s4, s4, 16
    or t7, t7, s4
    srl t7, t7, 6
    slti t1, t7, 127
    beqz t1, 9f
    li t7, 127
9:  slti t1, t7, 24577
    bnez t1, 10f
    li t7, 24576
10: sh t7, %lo(BSTEP)
    jr ra
