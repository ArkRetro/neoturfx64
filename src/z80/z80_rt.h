/* Runtime of the recompiled Z80 driver (tools/recompz80.py).
 *
 * Includes the mechanical C port of MAME 0.264's Z80 core (z80_core.h) and
 * adds what z80_device::execute_run does between instructions: the interrupt
 * check (check_interrupts / take_interrupt, translated from z80.cpp; the
 * Neo Geo has no daisy chain and acknowledges with the default vector) and
 * the end-of-instruction test used by the generated code.
 *
 * The file that includes this header (Z80_SYS_H) defines z80_read,
 * z80_write, z80_in, z80_out, z80_fault and, optionally, Z80_HOOK(pc)
 * (called where MAME calls debugger_instruction_hook) and Z80_POLL()
 * (called at every instruction boundary before the interrupt check).
 */
#ifndef Z80_RT_H
#define Z80_RT_H
#include "z80_core.h"

#ifndef Z80_HOOK
#define Z80_HOOK(pc) ((void)0)
#endif
#ifndef Z80_POLL
#define Z80_POLL() ((void)0)
#endif
#ifndef Z80_ON_INT
#define Z80_ON_INT(kind) ((void)0)	/* an interrupt is taken ('N' / 'I') */
#endif
#ifndef Z80_OUT_START
/* at the start of an instruction that writes an I/O port (OUT, OUTI...),
 * before its fetches: the includer can note the cycle it starts at */
#define Z80_OUT_START() ((void)0)
#endif
#ifndef Z80_IRQ_VECTOR
#define Z80_IRQ_VECTOR 0xff
#endif

static void z80_fault(u16 pc);

/* z80_device::take_interrupt (z80.cpp), without the daisy chain */
static void take_interrupt(void)
{
	leave_halt();
	m_iff1 = m_iff2 = 0;
	m_r++;
	int irq_vector = Z80_IRQ_VECTOR;
	T(2);
	if (m_im == 2) {
		T(5);
		wm16_sp(&m_pc);
		irq_vector = (irq_vector & 0xff) | (m_i << 8);
		rm16(irq_vector, &m_pc);
	} else if (m_im == 1) {
		T(5);
		wm16_sp(&m_pc);
		PCD = 0x0038;
	} else if (irq_vector != 0x00) {
		switch (irq_vector & 0xff0000) {
		case 0xcd0000: T(11); wm16_sp(&m_pc); PCD = irq_vector & 0xffff; break;
		case 0xc30000: T(10); PCD = irq_vector & 0xffff; break;
		default:
			if (irq_vector == 0xfb) { T(4); ei(); }
			else if ((irq_vector & 0xc7) == 0xc7) { T(5); wm16_sp(&m_pc); PCD = irq_vector & 0x0038; }
			break;
		}
	}
	WZ = PCD;
}

static u32 z80_ints;	/* interrupts taken (idle loop skip, below) */

/* z80_device::check_interrupts */
static inline void check_interrupts(void)
{
	if (m_nmi_pending)
		{ Z80_ON_INT('N'); take_nmi(); z80_ints++; }
	else if (m_irq_state && m_iff1 && !m_after_ei)
		{ Z80_ON_INT('I'); take_interrupt(); z80_ints++; }
}

/* Exact skip of the driver's idle loop (tools/recompz80.py, IDLE): a loop
 * whose only effect, while the RAM bytes it compares stay equal, is to
 * increment one RAM counter. Z80_IDLE_MARK at the loop head records the
 * cycle (Z80_IDLE_NOW), R and the interrupt count; when the loop's back
 * branch is taken and no interrupt came in between, the iteration just run
 * costs exactly `cyc` cycles and `dr` R increments and left every register
 * as the next iteration will (same RAM in, same values out), so k more
 * iterations are the counter + k, the budget - k*cyc and R + k*dr, with k
 * chosen so the budget stays positive: MAME's loop would not have stopped
 * inside them and, the interrupt lines being fixed within one z80_exec()
 * call, no interrupt would have been taken. The next iteration then runs
 * normally.
 * Z80_IDLE_NOW() is the current cycle: by default within the call (the
 * budget), and Z80_IDLE_ENTRY() forgets the mark at each call. An includer
 * that keeps an absolute cycle across calls (snd_cpu.c) defines both so a
 * lap measured across calls counts: the lap ran for real, and nothing
 * between two calls touches the Z80's RAM; an interrupt taken there moves
 * z80_ints. Only the k laps skipped must lie within the current call.
 * Define Z80_NO_IDLE_SKIP to run every iteration (trace bench). */
#ifndef Z80_IDLE_NOW
#define Z80_IDLE_NOW() (-(int64_t)m_icount)
#endif
#ifndef Z80_IDLE_ENTRY
#define Z80_IDLE_ENTRY() (z80_idle_ok = 0)
#endif
static u32 z80_idle_skipped;	/* iterations skipped (statistics) */
static uint64_t z80_idle_cycles;	/* cycles they stood for (statistics) */
static int64_t z80_idle_t; static u8 z80_idle_r; static u32 z80_idle_ints; static int z80_idle_ok;
#define Z80_IDLE_MARK() do { z80_idle_t = Z80_IDLE_NOW(); z80_idle_r = m_r; \
	z80_idle_ints = z80_ints; z80_idle_ok = 1; } while (0)
#ifdef Z80_NO_IDLE_SKIP
#define Z80_IDLE_SKIP(counter, cond) ((void)0)
#else
#define Z80_IDLE_SKIP(counter, cond) do { \
	if (z80_idle_ok && z80_idle_ints == z80_ints && (cond)) { \
		int64_t cyc64_ = Z80_IDLE_NOW() - z80_idle_t; \
		int cyc_ = cyc64_ < 0x10000 ? (int)cyc64_ : 0; \
		if (cyc_ > 0 && m_icount > cyc_) { \
			int k_ = (m_icount - 1) / cyc_; \
			if ((counter) >= 0) z80_write((u16)(counter), z80_read((u16)(counter)) + k_); \
			m_icount -= k_ * cyc_; z80_idle_skipped += k_; z80_idle_cycles += (uint64_t)k_ * cyc_; \
			m_r += (u8)(k_ * (u8)(m_r - z80_idle_r)); \
		} \
	} \
	z80_idle_ok = 0; \
} while (0)
#endif

/* end of one execute_run iteration: leave when the budget is spent; the
 * slow path (z_slow) takes interrupts and runs the HALT loop */
#define Z80_END() do { \
	if (m_icount <= 0) return; \
	Z80_POLL(); \
	if (m_nmi_pending | m_halt | (m_irq_state & m_iff1 & !m_after_ei)) goto z_slow; \
	m_after_ei = false; \
	m_after_ldair = false; \
} while (0)

/* rop() in a fast run, where the PC is known: the same effects, with PC++
 * written as the store of the next PC (the opcode itself was resolved by
 * the recompiler) */
#define Z80_ROPK(next) do { T(m_m1_cycles - 2); T(2); PC = (next); m_r++; \
	Q = m_qtemp; m_qtemp = YF | XF; } while (0)

/* the cycles and the PC store of rop() (the generator writes the R, Q and
 * qtemp updates that are live) */
#define Z80_ROPF(next) do { T(m_m1_cycles - 2); T(2); PC = (next); } while (0)

/* An instruction outside the recompiled ROM 0x0000-0x7fff: the BIOS and the
 * driver write "JP $FFFD" to RAM and loop there while the 68000 switches the
 * audio ROM. Run as execute_run runs every instruction (EXEC(op, rop())),
 * so the includer's Z80_FETCH must read that memory: it says so by defining
 * Z80_RAM_FETCH, otherwise such a PC is a z80_fault.
 * With Z80_RAM_FETCH, an instruction of the ROM that the recompiler did not
 * translate (no trace reached it) runs the same way, MAME's own code for
 * it, and is counted in z80_untranslated (Z80_UNTRANSLATED_FAULT: a
 * z80_fault instead). */
static uint32_t z80_untranslated;
#ifdef Z80_RAM_FETCH
static __attribute__((noinline)) void z80_run_ram(void)
{
	Z80_HOOK(PC);
	Z80_OUT_START();	/* any instruction may be one here */
	u8 op_ = rop();
	EXEC(op, op_);
}
#ifndef Z80_RAM_PC
#define Z80_RAM_PC(a) ((a) >= 0x8000)
#endif
#ifndef Z80_UNTRANSLATED_FAULT
#define Z80_INTERP_ROM 1
#endif
#else
#define z80_run_ram() z80_fault(PC)
#define Z80_RAM_PC(a) 0
#endif
#ifndef Z80_INTERP_ROM
#define Z80_INTERP_ROM 0
#endif
/* Z80_INTERP_ALL (with Z80_RAM_FETCH and Z80_RAM_PC(a) = 1): every
 * instruction through z80_run_ram, to measure the interpreter's cost */
#ifndef Z80_INTERP_ALL
#define Z80_INTERP_ALL 0
#endif

static void z80_init(void)
{
	z80_init_tables();
}
#endif
