# rsp_fm.S: YM2610 FM output stage on the RSP (prototype, lane C).
#
# Bit-exact translation of output_4op() of src/audio/ym2610.c (itself a
# translation of MAME 0.264's ymfm) for the four FM channels of the YM2610,
# including the operator-1 feedback history, which lives here. The CPU runs
# fm_clock() (phases, envelopes, LFO) and hands, per sample, a 72-byte
# record (ym2610_generate_split): 4 control words, one per channel,
#   bit0 active, bits1-3 algorithm, bits4-6 feedback, bit7 left, bit8 right,
# then for each operator k, 4 phase words (one per channel) and 4 env words:
# the phase word ((phase >> 10) & 0x3ff, bit15 = envelope
# above EG_QUIET, i.e. output 0) and env << 2 (envelope + SSG inversion +
# AM + total level, clamped to 0x3ff, as in compute_volume). Output per
# sample: the FM sums left, right (int32), before the ADPCM and the clamp.
#
# This first version runs on the scalar unit (the table lookups of the
# sine and power tables are per lane anyway); see docs/AUDIO.md.
#include <rsp_queue.inc>

    .set noreorder
    .set at

    .data

RSPQ_BeginOverlayHeader
    RSPQ_DefineCommand FmCmd_Init, 4     # a0 & 0xffffff = RDRAM address of the tables (1040 bytes)
    RSPQ_DefineCommand FmCmd_Run, 12     # a0 & 0xffffff = samples, a1 = records in, a2 = output
RSPQ_EndOverlayHeader

RSPQ_BeginSavedState
    .align 3
SIN_TABLE: .ds.b 512                    # ymfm s_sin_table (u16)
POW_TABLE: .ds.b 512                    # ymfm s_power_table (u16)
ALG_TABLE: .ds.b 16                     # ymfm s_algorithm_ops (u16)
FB0:       .ds.b 8                      # per channel: fb[0], fb[1], fb_in (s16)
FB1:       .ds.b 8
FBIN:      .ds.b 8
OPOUT:     .ds.b 16                     # opout[8] of the current channel (s16)
RSPQ_EndSavedState

    .data
    .align 3
INBUF:  .ds.b 8 * 72
OUTBUF: .ds.b 8 * 8

    .text
    .set reorder

FmCmd_Init:
    li t1, 0xffffff
    and s0, a0, t1
    li s4, %lo(SIN_TABLE)
    li t0, DMA_SIZE(1040, 1)
    jal DMAIn
    j RSPQ_Loop

# Vol: compute_volume. in t3 phase word, t4 env<<2, t5 opmod; out t6.
Vol:
    andi t7, t3, 0x8000
    bnez t7, VolZero
    addu t7, t3, t5
    andi t7, t7, 0x3ff
    andi t8, t7, 0xff
    andi t6, t7, 0x100
    beqz t6, 1f
    xori t8, t8, 0xff
1:  sll t8, t8, 1
    lhu t8, %lo(SIN_TABLE)(t8)
    addu t8, t8, t4
    andi t6, t8, 0xff
    sll t6, t6, 1
    lhu t6, %lo(POW_TABLE)(t6)
    srl t8, t8, 8
    srlv t6, t6, t8
    andi t7, t7, 0x200
    beqz t7, 2f
    subu t6, zero, t6
2:  jr ra
VolZero:
    move t6, zero
    jr ra

# Clamp a3 to int16
# (slti takes a 16-bit immediate: compare with 32767 in a register)
#define CLAMP16 \
    li t2, 32767; slt t1, t2, a3; beqz t1, 8f; li a3, 32767; 8: slti t1, a3, -32768; beqz t1, 9f; li a3, -32768; 9:

FmCmd_Run:
    li t1, 0xffffff
    and s2, a0, t1              # samples left
    move s3, a1                 # records (RDRAM)
    move k1, a2                 # output (RDRAM)
Chunk:
    beqz s2, Done
    move k0, s2
    sltiu t1, s2, 9
    bnez t1, 1f
    li k0, 8                    # samples in this chunk
1:  move s0, s3
    li s4, %lo(INBUF)
    sll t0, k0, 3
    sll t1, k0, 6
    addu t0, t0, t1             # 72 * k0
    addu s3, s3, t0
    addiu t0, t0, -1
    jal DMAIn
    li s5, %lo(INBUF)
    li s6, %lo(OUTBUF)
    move s7, k0
Sample:
    # fm_clock: fb[0] = fb[1]; fb[1] = fb_in, every channel
    li t9, 0
1:  lh t1, %lo(FB1)(t9)
    sh t1, %lo(FB0)(t9)
    lh t1, %lo(FBIN)(t9)
    sh t1, %lo(FB1)(t9)
    addiu t9, t9, 2
    sltiu t1, t9, 8
    bnez t1, 1b
    move v0, zero
    move v1, zero
    li t9, 0                    # channel * 2
Channel:
    addu t1, s5, t9
    lhu t0, 0(t1)               # control word
    andi t1, t0, 1
    beqz t1, NextChannel
    addu fp, s5, t9             # lane of this channel in the operator vectors
    # feedback
    srl t1, t0, 4
    andi t1, t1, 7
    move t5, zero
    beqz t1, 1f
    lh a0, %lo(FB0)(t9)
    lh a1, %lo(FB1)(t9)
    addu a0, a0, a1
    li a2, 10
    subu a2, a2, t1
    srav t5, a0, a2
1:  lhu t3, 8(fp)
    lhu t4, 16(fp)
    jal Vol
    sh t6, %lo(FBIN)(t9)        # fb_in = op1
    andi t1, t0, 0x180
    beqz t1, NextChannel        # no output: ops 2-4 have no effect
    sh zero, %lo(OPOUT)+0
    sh t6, %lo(OPOUT)+2
    srl t1, t0, 1
    andi t1, t1, 7
    sll t1, t1, 1
    lhu s1, %lo(ALG_TABLE)(t1)  # algorithm
    # op2: opmod = opout[alg & 1] >> 1
    andi t2, s1, 1
    sll t2, t2, 1
    lh t2, %lo(OPOUT)(t2)
    sra t5, t2, 1
    lhu t3, 24(fp)
    lhu t4, 32(fp)
    jal Vol
    sh t6, %lo(OPOUT)+4
    lh a0, %lo(OPOUT)+2
    lh a1, %lo(OPOUT)+4
    addu a2, a0, a1
    sh a2, %lo(OPOUT)+10        # opout[5] = op1 + op2 (int16)
    # op3: opmod = opout[(alg >> 1) & 7] >> 1
    srl t2, s1, 1
    andi t2, t2, 7
    sll t2, t2, 1
    lh t2, %lo(OPOUT)(t2)
    sra t5, t2, 1
    lhu t3, 40(fp)
    lhu t4, 48(fp)
    jal Vol
    sh t6, %lo(OPOUT)+6
    lh a0, %lo(OPOUT)+2
    lh a1, %lo(OPOUT)+4
    lh a2, %lo(OPOUT)+6
    addu a3, a0, a2
    sh a3, %lo(OPOUT)+12        # opout[6] = op1 + op3
    addu a3, a1, a2
    sh a3, %lo(OPOUT)+14        # opout[7] = op2 + op3
    # op4: opmod = opout[(alg >> 4) & 7] >> 1
    srl t2, s1, 4
    andi t2, t2, 7
    sll t2, t2, 1
    lh t2, %lo(OPOUT)(t2)
    sra t5, t2, 1
    lhu t3, 56(fp)
    lhu t4, 64(fp)
    jal Vol
    sra a3, t6, 1               # result
    andi t1, s1, 0x80
    beqz t1, 1f
    lh a0, %lo(OPOUT)+2
    sra a0, a0, 1
    addu a3, a3, a0
    CLAMP16
1:  andi t1, s1, 0x100
    beqz t1, 1f
    lh a0, %lo(OPOUT)+4
    sra a0, a0, 1
    addu a3, a3, a0
    CLAMP16
1:  andi t1, s1, 0x200
    beqz t1, 1f
    lh a0, %lo(OPOUT)+6
    sra a0, a0, 1
    addu a3, a3, a0
    CLAMP16
1:  andi t1, t0, 0x80
    beqz t1, 1f
    addu v0, v0, a3
1:  andi t1, t0, 0x100
    beqz t1, NextChannel
    addu v1, v1, a3
NextChannel:
    addiu t9, t9, 2
    sltiu t1, t9, 8
    bnez t1, Channel
    sw v0, 0(s6)
    sw v1, 4(s6)
    addiu s6, s6, 8
    addiu s5, s5, 72
    addiu s7, s7, -1
    bnez s7, Sample
    # write the chunk out
    move s0, k1
    li s4, %lo(OUTBUF)
    sll t0, k0, 3
    addu k1, k1, t0
    addiu t0, t0, -1
    jal DMAOut
    subu s2, s2, k0
    j Chunk
Done:
    j RSPQ_Loop
