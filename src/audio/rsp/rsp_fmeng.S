# rsp_fmeng.S: YM2610 FM engine on the RSP (lane C).
#
# The engine side of the FM split by events (ym2610_fmeng_sample in
# src/audio/ym2610.c, MAME 0.264 ymfm): phases, envelopes, SSG-EG, the
# keystate and `active` at each prepare, and for each sample the 72-byte
# record that rsp_fmv.S reads (control word per channel, phase word and
# envelope word per operator). The CPU (ym2610_generate_ev) sends events
# per block, as big-endian halfwords:
#   sample index in the block, flags (1 prepare, 2 steps, 4 lfo_am), then
#   [lfo_am]
#   [prepare: per channel slot: record control (alg << 1 | fb << 4 |
#    panL << 7 | panR << 8), am shift ((1 << (B4[5:4] ^ 3)) - 1);
#    per operator (slot * 4 + k): step hi, step lo, total level, sustain,
#    attack << 8 | decay rate, sustain << 8 | release rate,
#    am_en << 8 | R(0x90) & 15, key]
#   [steps: per operator, step hi, step lo]
# and 0xffff after the last one.
#
# Operators live in lane L = k * 4 + s (the record's order). The phase add,
# the phase word ((phase >> 10) & 0x3ff, bit 15 above EG_QUIET) and the
# envelope word (min(att', 0x3ff) << 2, att' = SSG-inverted attenuation +
# AM + total level) are vector work for the 16 operators every sample. The
# phase is kept modulo 2^20: only its bits 10-19 are ever read, and it is
# only ever added to or set to 0. The envelope clock (every 3rd sample) and
# SSG-EG are scalar, per operator; an operator in release at 0x3ff without
# SSG-EG is parked there (its envelope cannot change until a prepare). For
# an operator without SSG-EG, ssg_inv is cleared right after the prepare's
# keystate (op_clock would clear it before anything reads it).
#include <rsp_queue.inc>

#define RCHUNK 16                       /* records in RECBUF */
#define RHALF 8                         /* records per DMA: RECBUF is two halves,
                                           one filled while the other goes out */

    .set noreorder
    .set at

    .data

RSPQ_BeginOverlayHeader
    RSPQ_DefineCommand FmeCmd_Init, 4    # a0 & 0xffffff = RDRAM address of s_increment_table (256 bytes)
    RSPQ_DefineCommand FmeCmd_Run, 12    # a0 & 0xffffff = samples, a1 = events, a2 = records out
    RSPQ_DefineCommand FmeCmd_Reset, 4   # the chip's reset (ym2610_fmeng_reset); no argument
RSPQ_EndOverlayHeader

# scalar operator data (32 bytes per lane)
#define O_SUS 0
#define O_STATE 2
#define O_KEY 3
#define O_AMEN 4
#define O_SSG 5
#define O_PK 6
#define O_SLOT 7
#define O_RATE 8
#define O_SKM 12                        /* (c & O_SKM) != 0: this envelope clock does nothing */

RSPQ_BeginSavedState
    .align 4
INC_TABLE: .ds.b 256
OPS:       .ds.b 16 * 32
PHLO:      .ds.b 32                     # phase bits 0-15, per lane
PHHI:      .ds.b 32                     # phase bits 16-19
STLO:      .ds.b 32                     # step bits 0-15
STHI:      .ds.b 32                     # step bits 16-19
ATT:       .ds.b 32                     # env_att
TL:        .ds.b 32                     # total_level
AMV:       .ds.b 32                     # am_en ? am offset of the channel : 0
INV:       .ds.b 32                     # ssg_inv as 0 / 0xffff
CONSTV:    .ds.b 7 * 16                 # 0x000f 0x0040 0x0380 0x8000 0x0200 0x03ff 0x0004
CTL:       .ds.b 8                      # record control per slot (without active)
AMSH:      .ds.b 8                      # am shift per slot
AMOFF:     .ds.b 8                      # am offset per slot
ENVCNT:    .ds.b 4
LFOAM:     .ds.b 4
ACTIVE:    .ds.b 4
ANYSSG:    .ds.b 4
LIVEN:     .ds.b 4                      # number of operators not parked
LIVEDIRTY: .ds.b 4                      # LIVE must be rebuilt
CTLDIRTY:  .ds.b 4                      # the next CTLDIRTY halves' control words must be rewritten
LIVE:      .ds.b 32                     # lane offsets (2L) of the operators not parked
RSPQ_EndSavedState

    .align 4
EVBUF:  .ds.b 1024
RECBUF: .ds.b RCHUNK * 72

    .text
    .set reorder

.macro CFILL off, val
    li t0, \val
    li t1, %lo(CONSTV) + \off
    li t2, 8
1:  sh t0, 0(t1)
    addiu t2, t2, -1
    addiu t1, t1, 2
    bnez t2, 1b
.endm

FmeCmd_Init:
    li t1, 0xffffff
    and s0, a0, t1
    li s4, %lo(INC_TABLE)
    li t0, DMA_SIZE(256, 1)
    jal DMAIn
    # operators in release at 0x3ff, all channels active, counter 0
    li t1, %lo(OPS)
    li t2, 0
    li t3, 0x3ff
    li t4, 4
1:  sh t3, %lo(ATT)(t2)
    sb t4, O_STATE(t1)
    srl t5, t2, 1
    andi t5, t5, 3
    sb t5, O_SLOT(t1)
    addiu t2, t2, 2
    addiu t1, t1, 32
    sltiu t0, t2, 32
    bnez t0, 1b
    CFILL 0, 0x000f
    CFILL 16, 0x0040
    CFILL 32, 0x0380
    CFILL 48, 0x8000
    CFILL 64, 0x0200
    CFILL 80, 0x03ff
    CFILL 96, 0x0004
    li t0, 0xf
    sw t0, %lo(ACTIVE)
    sw zero, %lo(ENVCNT)
    sw zero, %lo(ANYSSG)
    li t0, 1
    sw t0, %lo(LIVEDIRTY)
    j RSPQ_Loop

# --- the chip's reset (ym2610_reset; ym2610_fmeng_reset in the C model):
# every operator in release at 0x3ff, phase 0, key off, no SSG inversion,
# not parked (LIVE rebuilt); ENVCNT, LFOAM, ACTIVE and the operator
# parameters stay, as in the chip. The feedback lives in rsp_fmv (its state
# cleared and its tables loaded again).
FmeCmd_Reset:
    li t1, %lo(OPS)
    li t2, 0
    li t3, 0x3ff
    li t4, 4
1:  sh t3, %lo(ATT)(t2)
    sh zero, %lo(PHLO)(t2)
    sh zero, %lo(PHHI)(t2)
    sh zero, %lo(INV)(t2)
    sb t4, O_STATE(t1)
    sb zero, O_KEY(t1)
    sb zero, O_PK(t1)
    addiu t2, t2, 2
    addiu t1, t1, 32
    sltiu t0, t2, 32
    bnez t0, 1b
    li t0, 1
    sw t0, %lo(LIVEDIRTY)
    j RSPQ_Loop

# --- LIVE: the lanes whose PK is 0
RebuildLive:
    li t1, %lo(OPS)
    li t2, 0
    li t3, 0
1:  lbu t0, O_PK(t1)
    bnez t0, 2f
    sh t2, %lo(LIVE)(t3)
    addiu t3, t3, 2
2:  addiu t2, t2, 2
    addiu t1, t1, 32
    sltiu t0, t2, 32
    bnez t0, 1b
    sw t3, %lo(LIVEN)           # in bytes
    sw zero, %lo(LIVEDIRTY)
    jr ra

# --- am offsets: AMOFF[s] = (lfo_am << 1) >> AMSH[s]; AMV per lane
AmOff:
    lw t0, %lo(LFOAM)
    sll t0, t0, 1
    li t1, 0
1:  lhu t2, %lo(AMSH)(t1)
    srlv t3, t0, t2
    sh t3, %lo(AMOFF)(t1)
    addiu t1, t1, 2
    sltiu t2, t1, 8
    bnez t2, 1b
    li t1, %lo(OPS)
    li t2, 0
2:  lbu t3, O_AMEN(t1)
    lbu t4, O_SLOT(t1)
    sll t4, t4, 1
    lhu t4, %lo(AMOFF)(t4)
    bnez t3, 3f
    li t4, 0
3:  sh t4, %lo(AMV)(t2)
    addiu t2, t2, 2
    addiu t1, t1, 32
    sltiu t0, t2, 32
    bnez t0, 2b
    jr ra

# --- start_attack(op s1, lane offset a2, restart t7); uses t0-t3
StartAttack:
    sh zero, O_SKM(s1)
    lbu t0, O_STATE(s1)
    li t1, 1
    beq t0, t1, 9f
    sb t1, O_STATE(s1)
    bnez t7, 1f
    lbu t2, O_SSG(s1)
    srl t3, t2, 1
    and t2, t2, t3
    srl t2, t2, 2
    andi t2, t2, 1
    subu t2, zero, t2
    sh t2, %lo(INV)(a2)         # ssg_inv = bit 3 & bit 2
    sh zero, %lo(PHLO)(a2)
    sh zero, %lo(PHHI)(a2)
1:  lbu t2, (O_RATE + 0)(s1)
    sltiu t2, t2, 62
    bnez t2, 9f
    sh zero, %lo(ATT)(a2)
9:  jr ra

# --- apply the events of this sample (s5 -> after them)
ApplyEvent:
    move v1, ra
    lhu t5, 2(s5)               # flags
    addiu s5, s5, 4
    andi t0, t5, 4
    beqz t0, 1f
    lhu t0, 0(s5)
    sw t0, %lo(LFOAM)
    addiu s5, s5, 2
1:  andi t0, t5, 1
    beqz t0, NoPrepare
    # control words
    li t1, 0
2:  lhu t0, 0(s5)
    sh t0, %lo(CTL)(t1)
    lhu t0, 2(s5)
    sh t0, %lo(AMSH)(t1)
    addiu s5, s5, 4
    addiu t1, t1, 2
    sltiu t0, t1, 8
    bnez t0, 2b
    # operators, in event order i = slot * 4 + k
    li t6, 0                    # active
    li t9, 0
    sw zero, %lo(ANYSSG)
3:  andi t0, t9, 3
    sll t0, t0, 2
    srl t1, t9, 2
    addu t0, t0, t1             # lane L = k * 4 + s
    sll a2, t0, 1
    sll s1, t0, 5
    addiu s1, s1, %lo(OPS)
    lhu t0, 0(s5)
    andi t0, t0, 0xf
    sh t0, %lo(STHI)(a2)
    lhu t0, 2(s5)
    sh t0, %lo(STLO)(a2)
    lhu t0, 4(s5)
    sh t0, %lo(TL)(a2)
    lhu t0, 6(s5)
    sh t0, O_SUS(s1)
    lhu t0, 8(s5)
    srl t1, t0, 8
    sb t1, (O_RATE + 0)(s1)
    sb t0, (O_RATE + 1)(s1)
    lhu t0, 10(s5)
    srl t1, t0, 8
    sb t1, (O_RATE + 2)(s1)
    sb t0, (O_RATE + 3)(s1)
    lhu t0, 12(s5)
    srl t1, t0, 8
    sb t1, O_AMEN(s1)
    sb t0, O_SSG(s1)
    andi t0, t0, 8
    lw t1, %lo(ANYSSG)
    or t1, t1, t0
    sw t1, %lo(ANYSSG)
    lhu t4, 14(s5)              # key
    addiu s5, s5, 16
    sb zero, O_PK(s1)
    sh zero, O_SKM(s1)
    # clock_keystate
    lbu t0, O_KEY(s1)
    beq t0, t4, 5f
    sb t4, O_KEY(s1)
    beqz t4, 4f
    li t7, 0
    jal StartAttack
    j 5f
4:  # start_release
    lbu t0, O_STATE(s1)
    sltiu t1, t0, 4
    beqz t1, 5f
    li t0, 4
    sb t0, O_STATE(s1)
    lhu t0, %lo(INV)(a2)
    beqz t0, 5f
    lhu t1, %lo(ATT)(a2)
    li t2, 0x200
    subu t1, t2, t1
    andi t1, t1, 0x3ff
    sh t1, %lo(ATT)(a2)
    sh zero, %lo(INV)(a2)
5:  # without SSG-EG, op_clock clears ssg_inv before it is read
    lbu t0, O_SSG(s1)
    andi t0, t0, 8
    bnez t0, 6f
    sh zero, %lo(INV)(a2)
6:  # active |= state != release || att < EG_QUIET
    lbu t0, O_STATE(s1)
    xori t0, t0, 4
    lhu t1, %lo(ATT)(a2)
    sltiu t1, t1, 0x380
    or t0, t0, t1
    beqz t0, 7f
    srl t1, t9, 2
    li t2, 1
    sllv t2, t2, t1
    or t6, t6, t2
7:  addiu t9, t9, 1
    sltiu t0, t9, 16
    bnez t0, 3b
    sw t6, %lo(ACTIVE)
    li t0, 1
    sw t0, %lo(LIVEDIRTY)
    li t0, 2                    # both halves at their next chunk
    sw t0, %lo(CTLDIRTY)
    move t4, s7
    jal WriteCtl
    j 8f
NoPrepare:
    andi t0, t5, 2
    beqz t0, 8f
    li t9, 0
7:  andi t0, t9, 3
    sll t0, t0, 2
    srl t1, t9, 2
    addu t0, t0, t1
    sll a2, t0, 1
    lhu t0, 0(s5)
    andi t0, t0, 0xf
    sh t0, %lo(STHI)(a2)
    lhu t0, 2(s5)
    sh t0, %lo(STLO)(a2)
    addiu s5, s5, 4
    addiu t9, t9, 1
    sltiu t0, t9, 16
    bnez t0, 7b
8:  jal AmOff
    move ra, v1
    jr ra

# --- clock_ssg_eg_state for op s1 / lane offset a2
SsgEg:
    move a3, ra
    sh zero, O_SKM(s1)
    lhu t1, %lo(ATT)(a2)
    andi t0, t1, 0x200
    beqz t0, 9f
    lbu t2, O_SSG(s1)
    andi t3, t2, 1
    beqz t3, 2f
    # mode bit 0: ssg_inv = bit2 ^ bit1; not attack: att = inv ? 0x200 : 0x3ff
    srl t3, t2, 2
    srl t4, t2, 1
    xor t3, t3, t4
    andi t3, t3, 1
    subu t4, zero, t3
    sh t4, %lo(INV)(a2)
    lbu t0, O_STATE(s1)
    li t4, 1
    beq t0, t4, 8f
    li t1, 0x3ff
    beqz t3, 1f
    li t1, 0x200
1:  sh t1, %lo(ATT)(a2)
    j 8f
2:  # ssg_inv ^= bit1; decay/sustain: restart attack; bit1 == 0: phase = 0
    srl t3, t2, 1
    andi t3, t3, 1
    subu t3, zero, t3
    lhu t4, %lo(INV)(a2)
    xor t4, t4, t3
    sh t4, %lo(INV)(a2)
    lbu t0, O_STATE(s1)
    addiu t0, t0, -2
    sltiu t0, t0, 2
    beqz t0, 3f
    li t7, 1
    jal StartAttack
3:  lbu t2, O_SSG(s1)
    andi t3, t2, 2
    bnez t3, 8f
    sh zero, %lo(PHLO)(a2)
    sh zero, %lo(PHHI)(a2)
8:  lbu t0, O_STATE(s1)
    li t4, 4
    bne t0, t4, 9f
    li t1, 0x3ff
    sh t1, %lo(ATT)(a2)
9:  move ra, a3
    jr ra

# --- clock_envelope for op s1 / lane offset a2, counter t8 (env_counter >> 2)
Envelope:
    .set noreorder
    lbu t0, O_STATE(s1)
Envelope1:                      # entry with t0 = O_STATE already loaded
    lhu t1, %lo(ATT)(a2)
    li t2, 1
    bne t0, t2, 1f
    li t2, 2
    bnez t1, 1f
    nop
    li t0, 2
1:  bne t0, t2, 2f
    lhu t3, O_SUS(s1)
    sltu t3, t1, t3
    bnez t3, 2f
    nop
    li t0, 3
2:  sb t0, O_STATE(s1)
    addu t2, s1, t0
    lbu t2, (O_RATE - 1)(t2)    # rate
    li t6, 0x7ff
    srl t3, t2, 2               # rate_shift
    sllv t4, t8, t3             # env_counter << rate_shift
    andi t5, t4, 0x7ff
    beqz t5, 1f
    srlv t6, t6, t3
    # nothing to do: until att, the state or the rates change from outside
    # (which clear O_SKM), the clocks with (c & (0x7ff >> rate_shift)) != 0
    # do nothing either (the transitions above are already applied)
    jr ra
    sh t6, O_SKM(s1)
1:  sh zero, O_SKM(s1)
    sltiu t5, t3, 12
    bnez t5, 3f
    li t6, 11
    move t6, t3
3:  srlv t4, t4, t6
    sll t5, t2, 2
    lw t5, %lo(INC_TABLE)(t5)
    andi t4, t4, 7              # relevant
    sll t4, t4, 2
    li t6, 28
    subu t6, t6, t4
    sllv t5, t5, t6
    li t6, 1
    bne t0, t6, 5f
    srl t5, t5, 28              # inc = BF(table[rate], 4 * relevant, 4)
    # attack: rate < 62: att += (~att * inc) >> 4  (16-bit store)
    sltiu t6, t2, 62
    beqz t6, 9f
    nor t6, t1, zero            # ~att
    sll t3, t5, 31
    sra t3, t3, 31
    and t7, t6, t3
    sll t6, t6, 1
    sll t3, t5, 30
    sra t3, t3, 31
    and t3, t3, t6
    addu t7, t7, t3
    sll t6, t6, 1
    sll t3, t5, 29
    sra t3, t3, 31
    and t3, t3, t6
    addu t7, t7, t3
    sll t6, t6, 1
    sll t3, t5, 28
    sra t3, t3, 31
    and t3, t3, t6
    addu t7, t7, t3
    srl t7, t7, 4
    addu t1, t1, t7
    andi t1, t1, 0xffff
    jr ra
    sh t1, %lo(ATT)(a2)
5:  lbu t3, O_SSG(s1)
    sltiu t4, t1, 0x200
    andi t3, t3, 8
    bnez t3, 6f
    nop
    b 7f
    addu t1, t1, t5
6:  beqz t4, 7f
    sll t5, t5, 2
    addu t1, t1, t5
7:  sltiu t4, t1, 0x400
    bnez t4, 8f
    nop
    li t1, 0x3ff
8:  # release at 0x3ff without SSG-EG: parked until the next prepare
    bnez t3, 9f
    sh t1, %lo(ATT)(a2)
    xori t4, t1, 0x3ff
    bnez t4, 9f
    li t4, 4
    bne t0, t4, 9f
    li t4, 1
    sb t4, O_PK(s1)
    sw t4, %lo(LIVEDIRTY)
9:  jr ra
    nop
    .set reorder

# --- control words (CTL | active bit) into the records from t4 to the end
# of the current half a1 (from the current one after a prepare; the whole
# half at a chunk after one)
WriteCtl:
    lw t3, %lo(ACTIVE)
2:  li t1, 0
1:  lhu t0, %lo(CTL)(t1)
    srl t2, t1, 1
    srlv t2, t3, t2
    andi t2, t2, 1
    or t0, t0, t2
    addu t2, t4, t1
    sh t0, 0(t2)
    addiu t1, t1, 2
    sltiu t0, t1, 8
    bnez t0, 1b
    addiu t4, t4, 72
    sltu t0, t4, a1
    bnez t0, 2b
    jr ra

# --- phase add, phase word and envelope word for the 16 lanes, the two
# groups of 8 interleaved (s4 = PHLO; the arrays follow it every 32 bytes;
# vaddc/vadd and vlt/vmrg pairs kept together for VCO/VCC)
.macro VGROUPS
    lqv $v01, 0, (16 * 0), s4
    lqv $v13, 0, (16 * 1), s4
    lqv $v02, 0, (32 + 16 * 0), s4
    lqv $v14, 0, (32 + 16 * 1), s4
    lqv $v03, 0, (64 + 16 * 0), s4
    lqv $v15, 0, (64 + 16 * 1), s4
    lqv $v04, 0, (96 + 16 * 0), s4
    lqv $v16, 0, (96 + 16 * 1), s4
    lqv $v07, 0, (128 + 16 * 0), s4    # att
    lqv $v19, 0, (128 + 16 * 1), s4    # att
    lqv $v09, 0, (224 + 16 * 0), s4    # inv
    lqv $v28, 0, (224 + 16 * 1), s4    # inv
    vaddc $v01, $v01, $v03
    vadd $v02, $v02, $v04
    vaddc $v13, $v13, $v15
    vadd $v14, $v14, $v16
    vsub $v10, $v24, $v07               # 0x200 - att
    vsub $v29, $v24, $v19               # 0x200 - att
    vand $v02, $v02, $v20
    vand $v14, $v14, $v20
    sqv $v01, 0, (16 * 0), s4
    sqv $v13, 0, (16 * 1), s4
    sqv $v02, 0, (32 + 16 * 0), s4
    sqv $v14, 0, (32 + 16 * 1), s4
    vmudl $v05, $v01, $v21              # lo >> 10
    vmudl $v17, $v13, $v21              # lo >> 10
    vmudh $v06, $v02, $v21              # hi << 6
    vmudh $v18, $v14, $v21              # hi << 6
    vand $v10, $v10, $v25
    vand $v29, $v29, $v25
    vlt $v08, $v22, $v07                # 0x380 < att
    vmrg $v08, $v23, vzero
    vlt $v27, $v22, $v19                # 0x380 < att
    vmrg $v27, $v23, vzero
    vor $v05, $v05, $v06
    vor $v17, $v17, $v18
    vxor $v10, $v10, $v07
    vxor $v29, $v29, $v19
    vand $v10, $v10, $v09
    vand $v29, $v29, $v28
    vor $v05, $v05, $v08
    vor $v17, $v17, $v27
    vxor $v10, $v10, $v07               # att, SSG-inverted where inv
    vxor $v29, $v29, $v19               # att, SSG-inverted where inv
    lqv $v11, 0, (192 + 16 * 0), s4    # am
    lqv $v30, 0, (192 + 16 * 1), s4    # am
    lqv $v12, 0, (160 + 16 * 0), s4    # tl
    lqv $v31, 0, (160 + 16 * 1), s4    # tl
    sdv $v05, 0, (8 + 32 * 0), s7
    sdv $v17, 0, (8 + 32 * 1), s7
    sdv $v05, 8, (24 + 32 * 0), s7
    sdv $v17, 8, (24 + 32 * 1), s7
    vadd $v10, $v10, $v11
    vadd $v29, $v29, $v30
    vadd $v10, $v10, $v12
    vadd $v29, $v29, $v31
    vlt $v10, $v10, $v25
    vlt $v29, $v29, $v25
    vmudh $v10, $v10, $v26              # << 2
    vmudh $v29, $v29, $v26              # << 2
    sdv $v10, 0, (16 + 32 * 0), s7
    sdv $v29, 0, (16 + 32 * 1), s7
    sdv $v10, 8, (32 + 32 * 0), s7
    sdv $v29, 8, (32 + 32 * 1), s7
.endm

# --- the same when no operator has SSG-EG (ANYSSG == 0: every INV is 0, the
# prepare clears it for the operators without SSG-EG and only SSG-EG sets it):
# the envelope word is min(att + am + tl, 0x3ff) << 2 (no saturation: the sum
# stays below 0x8000; VCO is 0 after the vadd pairs)
.macro VGROUPS_N
    lqv $v01, 0, (16 * 0), s4
    lqv $v13, 0, (16 * 1), s4
    lqv $v02, 0, (32 + 16 * 0), s4
    lqv $v14, 0, (32 + 16 * 1), s4
    lqv $v03, 0, (64 + 16 * 0), s4
    lqv $v15, 0, (64 + 16 * 1), s4
    lqv $v04, 0, (96 + 16 * 0), s4
    lqv $v16, 0, (96 + 16 * 1), s4
    lqv $v07, 0, (128 + 16 * 0), s4    # att
    lqv $v19, 0, (128 + 16 * 1), s4    # att
    lqv $v11, 0, (192 + 16 * 0), s4    # am
    lqv $v30, 0, (192 + 16 * 1), s4    # am
    lqv $v12, 0, (160 + 16 * 0), s4    # tl
    lqv $v31, 0, (160 + 16 * 1), s4    # tl
    vaddc $v01, $v01, $v03
    vadd $v02, $v02, $v04
    vaddc $v13, $v13, $v15
    vadd $v14, $v14, $v16
    vlt $v08, $v22, $v07                # 0x380 < att
    vmrg $v08, $v23, vzero
    vlt $v27, $v22, $v19                # 0x380 < att
    vmrg $v27, $v23, vzero
    vadd $v11, $v11, $v12               # am + tl
    vadd $v30, $v30, $v31               # am + tl
    vand $v02, $v02, $v20
    vand $v14, $v14, $v20
    vadd $v10, $v07, $v11               # att + am + tl
    vadd $v29, $v19, $v30
    vmudl $v05, $v01, $v21              # lo >> 10
    vmudl $v17, $v13, $v21              # lo >> 10
    sqv $v01, 0, (16 * 0), s4
    sqv $v13, 0, (16 * 1), s4
    vmudh $v06, $v02, $v21              # hi << 6
    vmudh $v18, $v14, $v21              # hi << 6
    sqv $v02, 0, (32 + 16 * 0), s4
    sqv $v14, 0, (32 + 16 * 1), s4
    vlt $v10, $v10, $v25
    vlt $v29, $v29, $v25
    vor $v05, $v05, $v06
    vor $v17, $v17, $v18
    vmudh $v10, $v10, $v26              # << 2
    vmudh $v29, $v29, $v26              # << 2
    vor $v05, $v05, $v08
    vor $v17, $v17, $v27
    sdv $v10, 0, (16 + 32 * 0), s7
    sdv $v29, 0, (16 + 32 * 1), s7
    sdv $v10, 8, (32 + 32 * 0), s7
    sdv $v29, 8, (32 + 32 * 1), s7
    sdv $v05, 0, (8 + 32 * 0), s7
    sdv $v17, 0, (8 + 32 * 1), s7
    sdv $v05, 8, (24 + 32 * 0), s7
    sdv $v17, 8, (24 + 32 * 1), s7
.endm

FmeCmd_Run:
    li t1, 0xffffff
    and s2, a0, t1              # samples left
    move s3, a2                 # records out (RDRAM)
    move s0, a1
    li s4, %lo(EVBUF)
    li t0, DMA_SIZE(1024, 1)
    jal DMAIn
    li s5, %lo(EVBUF)
    li s6, 0                    # sample index in the block
    li t0, %lo(CONSTV)
    lqv $v20, 0, 0, t0
    lqv $v21, 0, 16, t0
    lqv $v22, 0, 32, t0
    lqv $v23, 0, 48, t0
    lqv $v24, 0, 64, t0
    lqv $v25, 0, 80, t0
    lqv $v26, 0, 96, t0
    li t0, 2
    sw t0, %lo(CTLDIRTY)        # RECBUF is not kept between commands
    li a0, %lo(RECBUF)          # current half
Chunk:
    beqz s2, Done
    addiu a1, a0, RHALF * 72    # its end
    # its last transfer (two chunks ago) is over once DMA_FULL is clear
1:  mfc0 t0, COP0_DMA_FULL
    bnez t0, 1b
    lw t0, %lo(CTLDIRTY)
    beqz t0, 1f
    addiu t0, t0, -1
    sw t0, %lo(CTLDIRTY)
    move t4, a0
    jal WriteCtl
1:
    move k0, s2
    sltiu t1, s2, RHALF + 1
    bnez t1, 1f
    li k0, RHALF
1:  move s7, a0
    move k1, k0
Sample:
    .set noreorder
    lhu t0, 0(s5)
    nop
    bne t0, s6, 1f
    nop
    jal ApplyEvent
    nop
1:  # env_counter: +1, and +1 more when that lands on 3 (t0 & 3 == 2)
    lw t0, %lo(ENVCNT)
    li t2, 2
    andi t1, t0, 3
    bne t1, t2, 2f
    addiu t0, t0, 1
    addiu t0, t0, 1
2:  sw t0, %lo(ENVCNT)
    andi fp, t0, 3              # 0: envelope clock
    # scalar pass on an envelope clock or when some operator has SSG-EG
    beqz fp, 3f
    srl t8, t0, 2
    lw t0, %lo(ANYSSG)
    nop
    beqz t0, Vec
    nop
3:  lw t0, %lo(LIVEDIRTY)
    nop
    beqz t0, 4f
    lw v1, %lo(LIVEN)           # in bytes
    jal RebuildLive
    nop
    lw v1, %lo(LIVEN)
4:  li v0, 0                    # index into LIVE (bytes)
    bnez fp, OpS
    li ra, %lo(Op)              # Envelope returns to Op
    # envelope clock: SSG-EG (if any), then clock_envelope unless O_SKM says
    # this clock does nothing
Op: lhu a2, %lo(LIVE)(v0)
Op1:
    beq v0, v1, Vec
    addiu v0, v0, 2
    sll s1, a2, 4
    addiu s1, s1, %lo(OPS)
    lbu t0, O_SSG(s1)
    lhu t1, O_SKM(s1)
    andi t0, t0, 8
    bnez t0, OpSsg
    and t1, t1, t8
    beqz t1, Envelope1
    lbu t0, O_STATE(s1)
    b Op1
    lhu a2, %lo(LIVE)(v0)
OpSsg:
    jal SsgEg                   # clears O_SKM
    nop
    j Envelope
    li ra, %lo(Op)
    # not an envelope clock: SSG-EG only
OpS:
    lhu a2, %lo(LIVE)(v0)
    beq v0, v1, Vec
    addiu v0, v0, 2
    sll s1, a2, 4
    addiu s1, s1, %lo(OPS)
    lbu t0, O_SSG(s1)
    nop
    andi t0, t0, 8
    beqz t0, OpS
    nop
    jal SsgEg
    nop
    b OpS
    nop
    .set reorder
Vec:
    lw t0, %lo(ANYSSG)
    li s4, %lo(PHLO)
    bnez t0, VecS
    VGROUPS_N
    j VecEnd
VecS:
    VGROUPS
VecEnd:
    addiu s7, s7, 72
    addiu s6, s6, 1
    addiu k1, k1, -1
    bnez k1, Sample
    # write the chunk out
    move s0, s3
    move s4, a0
    sll t0, k0, 3
    sll t1, k0, 6
    addu t0, t0, t1             # 72 * k0
    addu s3, s3, t0
    addiu t0, t0, -1
    jal DMAOutAsync
    subu s2, s2, k0
    li t0, %lo(RECBUF)
    sll t0, t0, 1
    addiu t0, t0, RHALF * 72
    subu a0, t0, a0             # the other half
    j Chunk
Done:
    jal DMAWaitIdle
    j RSPQ_Loop
