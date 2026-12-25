# The RDP commands of a frame's rectangles, written on the RSP (src/rdp_lspc.c,
# docs/VIDEO.md): the CPU leaves one 32-byte record per run (the run as
# src/lspc.c works it out, lspc_run_t, its tile address and its renumbered
# palette) and this overlay does what rdp_lspc.c's command writer did on the
# CPU: the TLUT group, the four TMEM groups (least recently drawn makes room),
# the tile descriptor and the syncs, in the same order, then one
# TEXTURE_RECTANGLE for each of the run's pieces (lspc_run_pieces: the zoom
# table's pieces at x, wrapped at 0x200 and clipped at 320), so the command
# stream is the same word for word. The commands go to the RDP through rdpq
# (RDPQ_Send).
#
# Most sprites come as jobs instead (lspc_job_t, rdp_lspc_job): records of
# their tiles (renumbered and pinned by the CPU), then the job, whose lines are
# worked out into runs here as lspc_jobs_run (src/lspc.c) does it: item_lines'
# put() rule with 000-lo's row and the zrun row of the job's zoom (DMA), the
# sprite's open run kept until its next run starts, a job of another sprite or
# off the screen comes, a run record comes, or the records end.
#include <rsp_queue.inc>
#include <rdpq_macros.h>

#define REC_BYTES   32
#define REC_CHUNK   16            /* records a DMA */
#define OUT_BYTES   1024
#define OUT_ROOM    232           /* the most one record writes: 5+5+3 commands and 8 rectangles */

/* a record: lspc_run_t (rdp_lspc.c checks the offsets), the tile address, the renumbered palette */
#define RUN_CODE    0
#define RUN_LINE0   4
#define RUN_LINE1   6
#define RUN_X       8
#define RUN_R0      12
#define RUN_STEP    13
#define RUN_ZX      14
#define RUN_FLIP    16
#define RUN_FIX     17
#define REC_ADDR    20
#define REC_PAL     24
#define FIRST_LINE  16            /* LSPC_FIRST_LINE */
#define SCREEN_W    320           /* LSPC_SCREEN_W */

/* constants (rdp_lspc.c fills them with the libdragon macros the CPU writer used) */
#define K_TLUT_IMG_HI    0
#define K_SYNC_TILE_HI   4
#define K_TILE7_TLUT     8        /* hi, lo */
#define K_SYNC_LOAD_HI   16
#define K_LOAD_TLUT      20       /* hi, lo */
#define K_SPR_IMG_HI     28
#define K_SPR_TILE7      32       /* hi (| g << 6), lo */
#define K_LOAD_BLOCK     40       /* hi, lo */
#define K_FIX_IMG_HI     48
#define K_FIX_TILE7      52       /* hi (| g << 6), lo */
#define K_LOAD_TILE      60       /* hi, lo */
#define K_TILE0          68       /* hi (| tmem >> 3), lo (| pal << 20) */
#define K_SIZE16         76       /* hi, lo */
#define K_SIZE8          84       /* hi, lo */
#define K_RECT_HI        96       /* TEXTURE_RECTANGLE's command byte */
#define K_RECT_LO        100      /* its tile */
#define K_DSDX_POS       104      /* dsdx 1 (5.10) << 16 */
#define K_DSDX_NEG       108      /* dsdx -1 */
#define K_PIECES         112      /* zx * 32: count, then dx, s0, len of each piece (flip 0; flipped from 15 - s0) */
#define K_BYTES          (112+16*32)

/* a job (rdp_lspc_job): 0xC0000000 | visible << 16 | sprite, then */
#define JOB_X       4
#define JOB_Y       6
#define JOB_S0      8
#define JOB_S1      10
#define JOB_ZX      12
#define JOB_ZOOMY   13
#define JOB_LIM     14            /* the sprite lines it draws (0x200: all) */
#define JOB_ZROW    16            /* 000-lo's row of zoom_y (RDRAM) */
#define JOB_ZRUN    20            /* lspc.c's zrun rows of zoom_y, down then up (RDRAM) */
/* the open run: a record, with */
#define OPEN_LAST   18            /* the tile row of its last line */
#define OPEN_KEY    28            /* flip << 31 | palette << 20 | code: what the next line must have to continue it */

    .set noreorder
    .set at

    .data

RSPQ_BeginOverlayHeader
    RSPQ_DefineCommand RectsCmd_Draw, 16
RSPQ_EndOverlayHeader

    # The whole working state is the overlay's saved state, so that the command can stop where RDPQ_Send would wait
    # for the RDP (RectsSend) and go on later from there, after the queue's highpri list (the mixer) has had the RSP
    # and other overlays the DMEM. Only when the commands are sent changes, not the commands.
RSPQ_BeginSavedState
SUSPENDED: .word 0                /* 1: the command stopped at RectsSend, its registers in YREGS */
YRA:    .word 0                   /* where RectsSend returns */
YREGS:  .ds.b 11*4                /* v0 v1 k0 k1 t8 s1 s2 s5 s6 s7 s8 */
    .align 4
RECS:   .ds.b REC_BYTES*REC_CHUNK
    .align 4
OUT:    .ds.b OUT_BYTES
    .align 4
KTAB:   .ds.b K_BYTES
    .align 4
KEYS:   .ds.b 16
AGES:   .ds.b 16
    .align 4
ZROW:   .ds.b 256                 /* 000-lo's row of the loaded zoom */
ZRUN:   .ds.b 512                 /* its zrun rows */
TTAB:   .ds.b 32*8                /* the sprite's tiles: A, B (rdp_lspc_job) */
OPEN:   .ds.b REC_BYTES           /* the open run */
JON:    .ds.b 4                   /* a run is open */
JSPRITE: .ds.b 4                  /* the sprite of the last job */
JZOOM:  .ds.b 4                   /* the zoom whose rows are loaded (-1: none) */
JS:     .ds.b 4
FLUSH_RA: .ds.b 4
FLUSH_S7: .ds.b 4
EMIT_RA: .ds.b 4
#ifdef RECTS_STRESS
STRESSN: .ds.b 4
#endif
RSPQ_EndSavedState

    .text

    # state: v0 group, v1 desc, k0 use, k1 last_g, t8 now
    # s5 records (RDRAM), s6 records left, s7 record (DMEM), s8 end of the chunk (DMEM), s1 output (DMEM),
    # s2 TLUT (RDRAM)
    #############################################################
    # RectsCmd_Draw
    #   a0: records (RDRAM), a1: record count, a2: TLUT (RDRAM), a3: constants (RDRAM)
    #############################################################
RectsCmd_Draw:
    # stopped at RectsSend: its registers back and the send again (the command's own arguments are the same)
    lw t0, %lo(SUSPENDED)
    beqz t0, RectsStart
    nop
    sw zero, %lo(SUSPENDED)
    lw v0, %lo(YREGS)+0
    lw v1, %lo(YREGS)+4
    lw k0, %lo(YREGS)+8
    lw k1, %lo(YREGS)+12
    lw t8, %lo(YREGS)+16
    lw s1, %lo(YREGS)+20
    lw s2, %lo(YREGS)+24
    lw s5, %lo(YREGS)+28
    lw s6, %lo(YREGS)+32
    lw s7, %lo(YREGS)+36
    lw s8, %lo(YREGS)+40
    lw ra, %lo(YRA)
    li s4, %lo(OUT)
    j RectsSend
    move s3, s1
RectsStart:
    move s5, a0
    move s6, a1
    move s2, a2
    # the constants
    move s0, a3
    li s4, %lo(KTAB)
    jal DMAIn
    li t0, DMA_SIZE(K_BYTES, 1)
    # rdp_lspc_begin's state: group -1, desc -1, use 0, last_g 0, now 0, keys ~0, ages 0
    li v0, -1
    li v1, -1
    move k0, zero
    move k1, zero
    move t8, zero
    li t0, -1
    sw t0, %lo(KEYS)+0
    sw t0, %lo(KEYS)+4
    sw t0, %lo(KEYS)+8
    sw t0, %lo(KEYS)+12
    sw zero, %lo(AGES)+0
    sw zero, %lo(AGES)+4
    sw zero, %lo(AGES)+8
    sw zero, %lo(AGES)+12
    li s1, %lo(OUT)
    li s7, 0
    li s8, 0
    # no run open, no sprite, no zoom loaded; the open run is a sprite run
    sw zero, %lo(JON)
    li t0, -1
    sw t0, %lo(JSPRITE)
    sw t0, %lo(JZOOM)
    sb zero, %lo(OPEN)+RUN_FIX

RectsNext:
    beqz s6, RectsDone
    nop
    bne s7, s8, RectsHave
    nop
    # the next chunk of records: min(left, REC_CHUNK)
    move t1, s6
    li t0, REC_CHUNK
    blt t1, t0, 3f
    nop
    move t1, t0
3:  sll t1, 5                       # bytes
    move s0, s5
    li s4, %lo(RECS)
    addu s5, t1
    addiu t0, t1, -1
    jal DMAIn
    nop
    li s7, %lo(RECS)
    addu s8, s7, t1

RectsHave:
    lw a0, RUN_CODE(s7)
    bltz a0, RectsTag
    nop
    # a run: the open run first (lspc_jobs_runs)
    lw t0, %lo(JON)
    beqz t0, 1f
    li t1, -1
    jal Flush
    nop
    li t1, -1
1:  jal EmitRun
    sw t1, %lo(JSPRITE)
RectsAdvance:
    addiu s7, REC_BYTES
    b RectsNext
    addiu s6, -1

RectsTag:
    sll t0, a0, 1
    bltz t0, RectsJob
    nop
    # a job's tiles: the entries with bit 29 to the table, at tile * 8
    li t3, 4
    move t2, s7
1:  lw t0, 0(t2)
    lw t1, 4(t2)
    sll t4, t0, 2
    bgez t4, 2f
    srl t4, t0, 21
    andi t4, 0xF8
    sw t0, %lo(TTAB)+0(t4)
    sw t1, %lo(TTAB)+4(t4)
2:  addiu t3, -1
    bnez t3, 1b
    addiu t2, 8
    b RectsAdvance
    nop

    #############################################################
    # A job: lspc_jobs_run
    #   a1 line s, a2 s1, a3 y, s3 the lines it draws, s4 ext (the open run can go on: same x and zx)
    #############################################################
RectsJob:
    # a job of another sprite ends the open run
    andi t1, a0, 0xffff
    lw t0, %lo(JSPRITE)
    beq t0, t1, 1f
    nop
    jal Flush
    sw t1, %lo(JSPRITE)
1:  lw a0, 0(s7)
    srl t0, a0, 16
    andi t0, 1
    bnez t0, 2f
    nop
    # off the screen: it ends the open run
    jal Flush
    nop
    b RectsAdvance
    nop
2:  # the rows of its zoom
    lbu t0, JOB_ZOOMY(s7)
    lw t1, %lo(JZOOM)
    beq t0, t1, 3f
    nop
    sw t0, %lo(JZOOM)
    lw s0, JOB_ZROW(s7)
    li s4, %lo(ZROW)
    jal DMAIn
    li t0, DMA_SIZE(256, 1)
    lw s0, JOB_ZRUN(s7)
    li s4, %lo(ZRUN)
    jal DMAIn
    li t0, DMA_SIZE(512, 1)
3:  # ext = on && x == the open run's && zx == the open run's
    lw s4, %lo(JON)
    lh t0, %lo(OPEN)+RUN_X
    lh t1, JOB_X(s7)
    bne t0, t1, 4f
    nop
    lbu t0, %lo(OPEN)+RUN_ZX
    lbu t1, JOB_ZX(s7)
    beq t0, t1, 5f
    nop
4:  move s4, zero
5:  lh a1, JOB_S0(s7)
JobReload:
    lh a2, JOB_S1(s7)
    lh a3, JOB_Y(s7)
    lh s3, JOB_LIM(s7)
JobLine:
    # (t0 sprite line, t1 zoom line, t2 inverted, t3 tile * 8, t4 row, a0 A, t5 B, t6 key, t7 vflip)
    slt t0, a1, a2
    beqz t0, RectsAdvance
    nop
    subu t0, a1, a3
    andi t0, 0x1ff
    slt t1, t0, s3
    beqz t1, JobSkip
    andi t1, t0, 0xff
    srl t2, t0, 8
    beqz t2, 1f
    nop
    xori t1, 0xff
1:  lbu t3, %lo(ZROW)(t1)
    andi t4, t3, 15
    srl t3, 4
    beqz t2, 2f
    nop
    xori t4, 15
    xori t3, 31
2:  sll t3, 3
    lw a0, %lo(TTAB)+0(t3)
    lw t5, %lo(TTAB)+4(t3)
    sll t6, t5, 1
    bgez t6, 3f
    li t7, 0
    li t7, 15
3:  xor t4, t7
    li t6, 0xBFFFFFFF
    and t6, t5
    # the open run goes on: the line after its last, the same tile, palette and flip, the row moving by its step
    beqz s4, JobNew
    nop
    lh t9, %lo(OPEN)+RUN_LINE1
    addiu s0, a1, -1
    bne t9, s0, JobNew
    nop
    lw s0, %lo(OPEN)+OPEN_KEY
    bne s0, t6, JobNew
    nop
    lh s0, %lo(OPEN)+RUN_LINE0
    bne t9, s0, 5f
    lbu s0, %lo(OPEN)+OPEN_LAST
    # its second line sets the step
    subu s0, t4, s0
    b JobExt
    sb s0, %lo(OPEN)+RUN_STEP
5:  lb t9, %lo(OPEN)+RUN_STEP
    addu s0, t9
    bne t4, s0, JobNew
    nop
JobExt:
    sh a1, %lo(OPEN)+RUN_LINE1
    sb t4, %lo(OPEN)+OPEN_LAST
JobSkip:
    b JobLine
    addiu a1, 1

JobNew:
    # a new run: the open one out first, then this line again (nothing open)
    lw s0, %lo(JON)
    beqz s0, JobOpen
    nop
    jal Flush
    sw a1, %lo(JS)
    lw a1, %lo(JS)
    b JobReload
    move s4, zero
JobOpen:
    li s4, 1
    sw s4, %lo(JON)
    # {code, s, s, x, sprite, row, 1, zx, pal, flip, 0}, its group's address and its palette, its key, last = row
    li t9, 0xFFFFF
    and t9, t5
    sw t9, %lo(OPEN)+RUN_CODE
    sh a1, %lo(OPEN)+RUN_LINE0
    sh a1, %lo(OPEN)+RUN_LINE1
    lh t9, JOB_X(s7)
    sh t9, %lo(OPEN)+RUN_X
    sb t4, %lo(OPEN)+RUN_R0
    sb s4, %lo(OPEN)+RUN_STEP
    lbu t9, JOB_ZX(s7)
    sb t9, %lo(OPEN)+RUN_ZX
    srl t9, t5, 31
    sb t9, %lo(OPEN)+RUN_FLIP
    sw a0, %lo(OPEN)+REC_ADDR
    srl t9, t5, 20
    andi t9, 0xff
    sw t9, %lo(OPEN)+REC_PAL
    sw t6, %lo(OPEN)+OPEN_KEY
    sb t4, %lo(OPEN)+OPEN_LAST
    # the lines it takes at once: zrun, cut at s1, where the sprite stops and where the inversion changes
    sll s0, t2, 8
    or s0, t1
    lbu s0, %lo(ZRUN)(s0)
    subu t9, a2, a1
    slt t3, t9, s0
    beqz t3, 1f
    nop
    move s0, t9
1:  subu t9, s3, t0
    slt t3, t9, s0
    beqz t3, 1f
    nop
    move s0, t9
1:  beqz t2, 2f
    li t9, 0x100
    li t9, 0x200
2:  subu t9, t0
    slt t3, t9, s0
    beqz t3, 1f
    nop
    move s0, t9
1:  slti t3, s0, 2
    bnez t3, JobSkip
    nop
    # the step from the next zoom line, the last row from the last one (flipy = inverted ^ vflip)
    move t9, t7
    beqz t2, 3f
    addiu t3, t1, 1
    xori t9, 15
    addiu t3, t1, -1
3:  lbu t3, %lo(ZROW)(t3)
    andi t3, 15
    xor t3, t9
    subu t3, t4
    sb t3, %lo(OPEN)+RUN_STEP
    addiu s0, -1
    beqz t2, 4f
    addu t3, t1, s0
    subu t3, t1, s0
4:  lbu t3, %lo(ZROW)(t3)
    andi t3, 15
    xor t3, t9
    sb t3, %lo(OPEN)+OPEN_LAST
    addu a1, s0
    sh a1, %lo(OPEN)+RUN_LINE1
    b JobLine
    addiu a1, 1

    #############################################################
    # Flush: the open run's commands, if a run is open
    #############################################################
Flush:
    lw t0, %lo(JON)
    bnez t0, 1f
    nop
    jr ra
    nop
1:  sw zero, %lo(JON)
    sw ra, %lo(FLUSH_RA)
    sw s7, %lo(FLUSH_S7)
    jal EmitRun
    li s7, %lo(OPEN)
    lw s7, %lo(FLUSH_S7)
    lw ra, %lo(FLUSH_RA)
    jr ra
    nop

    #############################################################
    # EmitRun: the commands of the run record at s7
    #############################################################
EmitRun:
    lw a0, RUN_CODE(s7)
    lbu t7, RUN_FIX(s7)             # fix (t7 until the rectangles)
    lw t9, REC_PAL(s7)              # pal
    #### TLUT group
    srl t0, t9, 4
    beq t0, v0, RectsGroup
    nop
    move v0, t0
    lw t1, %lo(KTAB)+K_TLUT_IMG_HI
    sll t2, t0, 9
    addu t2, s2
    li t3, 0xFFFFFF
    and t2, t3
    sw t1, 0(s1)
    sw t2, 4(s1)
    addiu s1, 8
    andi t1, k0, 2                  # CHANGE_TILE(USE_TILE7)
    beqz t1, 1f
    nop
    lw t1, %lo(KTAB)+K_SYNC_TILE_HI
    sw t1, 0(s1)
    sw zero, 4(s1)
    addiu s1, 8
    andi k0, 0xFFFC
1:  lw t1, %lo(KTAB)+K_TILE7_TLUT
    lw t2, %lo(KTAB)+K_TILE7_TLUT+4
    sw t1, 0(s1)
    sw t2, 4(s1)
    addiu s1, 8
    andi t1, k0, 4                  # CHANGE_TMEM()
    beqz t1, 1f
    nop
    lw t1, %lo(KTAB)+K_SYNC_LOAD_HI
    sw t1, 0(s1)
    sw zero, 4(s1)
    addiu s1, 8
    andi k0, 0xFFFB
1:  lw t1, %lo(KTAB)+K_LOAD_TLUT
    lw t2, %lo(KTAB)+K_LOAD_TLUT+4
    sw t1, 0(s1)
    sw t2, 4(s1)
    addiu s1, 8
    ori k0, 2

RectsGroup:
    #### TMEM group: the previous one first, then 0..3, else the least recently drawn
    # key = code & ~3, bit 31 for a fix tile
    li t0, 0xFFFFFFFC
    and a1, a0, t0
    sll t0, t7, 31
    or a1, t0
    sll t0, k1, 2
    lw t1, %lo(KEYS)(t0)
    beq t1, a1, RectsHit
    move a3, k1
    li a3, 0
1:  sll t0, a3, 2
    lw t1, %lo(KEYS)(t0)
    beq t1, a1, RectsHit
    nop
    addiu a3, 1
    li t1, 4
    bne a3, t1, 1b
    nop
    # g = 0; for j = 1..3: if (age[j] < age[g]) g = j
    li a3, 0
    lw t2, %lo(AGES)+0              # age[g]
    li t3, 1
2:  sll t0, t3, 2
    lw t1, %lo(AGES)(t0)
    sltu t4, t1, t2
    beqz t4, 3f
    nop
    move a3, t3
    move t2, t1
3:  addiu t3, 1
    li t4, 4
    bne t3, t4, 2b
    nop
    sll t0, a3, 2
    sw a1, %lo(KEYS)(t0)
    lw t5, REC_ADDR(s7)             # tile address
    beqz t7, 4f
    nop
    lw t1, %lo(KTAB)+K_FIX_IMG_HI
    lw t3, %lo(KTAB)+K_FIX_TILE7
    lw t4, %lo(KTAB)+K_FIX_TILE7+4
    lw a2, %lo(KTAB)+K_LOAD_TILE
    b 5f
    lw t6, %lo(KTAB)+K_LOAD_TILE+4
4:  lw t1, %lo(KTAB)+K_SPR_IMG_HI
    lw t3, %lo(KTAB)+K_SPR_TILE7
    lw t4, %lo(KTAB)+K_SPR_TILE7+4
    lw a2, %lo(KTAB)+K_LOAD_BLOCK
    lw t6, %lo(KTAB)+K_LOAD_BLOCK+4
5:  li t0, 0xFFFFFF
    and t5, t0
    sw t1, 0(s1)
    sw t5, 4(s1)
    addiu s1, 8
    andi t1, k0, 2                  # CHANGE_TILE(USE_TILE7)
    beqz t1, 1f
    nop
    lw t1, %lo(KTAB)+K_SYNC_TILE_HI
    sw t1, 0(s1)
    sw zero, 4(s1)
    addiu s1, 8
    andi k0, 0xFFFC
1:  sll t0, a3, 6
    or t3, t0
    sw t3, 0(s1)
    sw t4, 4(s1)
    addiu s1, 8
    andi t1, k0, 4                  # CHANGE_TMEM()
    beqz t1, 1f
    nop
    lw t1, %lo(KTAB)+K_SYNC_LOAD_HI
    sw t1, 0(s1)
    sw zero, 4(s1)
    addiu s1, 8
    andi k0, 0xFFFB
1:  sw a2, 0(s1)
    sw t6, 4(s1)
    addiu s1, 8
    ori k0, 2

RectsHit:
    # age[g] = ++now; last_g = g
    addiu t8, 1
    sll t0, a3, 2
    sw t8, %lo(AGES)(t0)
    move k1, a3
    #### tile descriptor: tmem = g*512 + (code & 3) * (fix ? 64 : 128), d = tmem << 5 | fix << 4 | pal & 15
    andi t1, a0, 3
    move t0, t7                     # fix
    sll t2, t1, 7
    beqz t0, 1f
    nop
    sll t2, t1, 6
1:  sll t3, a3, 9
    addu t2, t3                     # tmem
    sll t3, t2, 5
    sll t4, t0, 4
    or t3, t4
    andi t4, t9, 15
    or t3, t4                       # d
    beq t3, v1, RectsRect
    nop
    move v1, t3
    andi t1, k0, 1                  # CHANGE_TILE(USE_TILE0)
    beqz t1, 1f
    nop
    lw t1, %lo(KTAB)+K_SYNC_TILE_HI
    sw t1, 0(s1)
    sw zero, 4(s1)
    addiu s1, 8
    andi k0, 0xFFFC
1:  lw t1, %lo(KTAB)+K_TILE0
    lw t3, %lo(KTAB)+K_TILE0+4
    srl t5, t2, 3
    or t1, t5
    sll t5, t4, 20
    or t3, t5
    sw t1, 0(s1)
    sw t3, 4(s1)
    addiu s1, 8
    beqz t0, 2f
    nop
    lw t1, %lo(KTAB)+K_SIZE8
    b 3f
    lw t3, %lo(KTAB)+K_SIZE8+4
2:  lw t1, %lo(KTAB)+K_SIZE16
    lw t3, %lo(KTAB)+K_SIZE16+4
3:  sw t1, 0(s1)
    sw t3, 4(s1)
    addiu s1, 8

RectsRect:
    move a2, t7                     # fix
    #### the rectangles: hi = K_RECT_HI | (x1 << 14) | (line1 + 1 - FIRST_LINE) * 4, lo = K_RECT_LO | (x0 << 14) |
    #### (line0 - FIRST_LINE) * 4, then (s0 * 32) << 16 | (r0 * 32) & 0xffff, then dsdx << 16 | (step * 1024) & 0xffff
    lh t0, RUN_LINE0(s7)
    lh t1, RUN_LINE1(s7)
    addiu t0, -FIRST_LINE
    addiu t1, 1-FIRST_LINE
    sll t0, 2
    sll t1, 2
    lw t2, %lo(KTAB)+K_RECT_HI
    lw t3, %lo(KTAB)+K_RECT_LO
    or a1, t2, t1                   # hi
    or a3, t3, t0                   # lo
    lb t0, RUN_R0(s7)
    sll t0, 5
    andi t4, t0, 0xffff             # t
    lb t0, RUN_STEP(s7)
    sll t0, 10
    andi t0, 0xffff
    lbu t5, RUN_FLIP(s7)
    beqz t5, 1f
    lw t6, %lo(KTAB)+K_DSDX_POS
    lw t6, %lo(KTAB)+K_DSDX_NEG
1:  or t6, t0                       # steps
    lh t7, RUN_X(s7)
    beqz a2, RectsSprite
    nop
    # a fix cell: one piece of 8 from column 0
    move t0, t7
    li t1, 8
    b RectsEmit
    move t2, zero

RectsSprite:
    lbu t0, RUN_ZX(s7)
    sll t0, 5
    addiu s0, t0, %lo(KTAB)+K_PIECES
    lbu a2, 0(s0)                   # pieces
RectsPiece:
    lbu t0, 1(s0)                   # dx
    lbu t2, 2(s0)                   # s0
    beqz t5, 1f
    lbu t1, 3(s0)                   # len
    xori t2, 15                     # flipped: from column 15 - s0
1:  addu t0, t7
    andi t0, 0x1ff                  # q0 = (x + dx) & 0x1ff
    addu t9, t0, t1                 # q0 + len
    sltiu t3, t0, SCREEN_W
    beqz t3, 2f
    nop
    # q0 < 320: clipped at the right edge
    sltiu t3, t9, SCREEN_W+1
    bnez t3, RectsEmit
    nop
    li t1, SCREEN_W
    b RectsEmit
    subu t1, t0                     # len = 320 - q0
2:  # q0 >= 320: only what is past 0x200, from screen x 0, its first column moved by the 0x200 - q0 left behind
    sltiu t3, t9, 0x201
    bnez t3, RectsNoPiece
    li t3, 0x200
    subu t3, t0
    beqz t5, 3f
    addiu t1, t9, -0x200            # len = q0 + len - 0x200
    b 4f
    subu t2, t3                     # flipped: columns go down
3:  addu t2, t3
4:  move t0, zero
RectsEmit:
    # (t0 x0, t1 len, t2 s0)
    addu t3, t0, t1
    sll t3, 14
    or t3, a1
    sll t0, 14
    or t0, a3
    sll t2, 21
    or t2, t4
    sw t3, 0(s1)
    sw t0, 4(s1)
    sw t2, 8(s1)
    sw t6, 12(s1)
    addiu s1, 16
RectsNoPiece:
    # the next piece (a fix cell: a2 is its fix flag, 1, so it ends here)
    addiu a2, -1
    bnez a2, RectsPiece
    addiu s0, 3

    ori k0, 5                       # USE_TILE0 | USE_TMEM
    # the commands so far to the RDP when the buffer could not take another run
    li t0, %lo(OUT) + OUT_BYTES - OUT_ROOM
    blt s1, t0, 1f
    nop
    sw ra, %lo(EMIT_RA)
    li s4, %lo(OUT)
    jal RectsSend
    move s3, s1
    lw ra, %lo(EMIT_RA)
    li s1, %lo(OUT)
1:  jr ra
    nop

RectsDone:
    jal Flush
    nop
    li s4, %lo(OUT)
    move s3, s1
    li ra, %lo(RSPQ_Loop)
    # fallthrough

    #############################################################
    # RectsSend: RDPQ_Send of s4..s3 (OUT..s1), returning to ra, unless the highpri list (the mixer) asked for the
    # RSP, or the send would wait for the RDP: the commands
    # take the next dynamic buffer (the current one has no room) and RDPQ_Send's wait (END_VALID, and BUSY with a
    # SYNC_FULL ongoing) or RSPQCmd_RdpSetBuffer's (the same, and DMA_BUSY when DP_START is the next buffer) would
    # not pass at once. Then the command stops (its registers saved, the queue's pointer back on it) and RSPQ_Loop
    # runs it again, which lets the highpri list in; the bits only clear while the RSP sends nothing, so once this
    # check passes RDPQ_Send does not wait.
    #############################################################
RectsSend:
#ifdef RECTS_STRESS
    # (make KOF_HWSTRESS=2) stops three times at each send, as when the RDP is full
    lw t0, %lo(STRESSN)
    addiu t0, 1
    andi t0, 3
    bnez t0, RectsYield
    sw t0, %lo(STRESSN)
#endif
    # the highpri list asked for the RSP (RSPQ_Loop's test): stop now, it goes in before the command runs again
    mfc0 t0, COP0_SP_STATUS
    li t1, SP_STATUS_SIG_HIGHPRI_REQUESTED
    andi t0, SP_STATUS_SIG_HIGHPRI_REQUESTED | SP_STATUS_SIG_HIGHPRI_RUNNING
    beq t0, t1, RectsYield
    nop
    lw t1, %lo(RDPQ_CURRENT)
    sub t0, s3, s4
    li t2, 0xFFFFFF
    and t1, t2
    lw t2, %lo(RDPQ_SENTINEL)
    sub t2, t0
    bge t2, t1, RDPQ_Send
    nop
    lbu t3, %lo(RDPQ_SYNCFULL_ONGOING)
    ori t3, DP_STATUS_END_VALID
    mfc0 t0, COP0_DP_START
    lw t1, %lo(RDPQ_DYNAMIC_BUFFERS) + 4
    bne t0, t1, 1f
    nop
    ori t3, DP_STATUS_DMA_BUSY
1:  mfc0 t2, COP0_DP_STATUS
    and t2, t3
    beqz t2, RDPQ_Send
    nop
RectsYield:
    sw v0, %lo(YREGS)+0
    sw v1, %lo(YREGS)+4
    sw k0, %lo(YREGS)+8
    sw k1, %lo(YREGS)+12
    sw t8, %lo(YREGS)+16
    sw s1, %lo(YREGS)+20
    sw s2, %lo(YREGS)+24
    sw s5, %lo(YREGS)+28
    sw s6, %lo(YREGS)+32
    sw s7, %lo(YREGS)+36
    sw s8, %lo(YREGS)+40
    sw ra, %lo(YRA)
    li t0, 1
    sw t0, %lo(SUSPENDED)
    j RSPQ_Loop
    addiu rspq_dmem_buf_ptr, -16    # (RectsCmd_Draw's size; rspq_cmd_size is t7, used above)

#include <rsp_rdpq.inc>
