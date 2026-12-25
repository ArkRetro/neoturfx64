/* z80_maxcyc: the most cycles each instruction of the fixed ROM can take,
 * measured with MAME 0.264's own Z80 code (src/z80/z80_core.h), for the
 * fast-run thresholds of tools/recompz80.py.
 *
 *   z80_maxcyc M1_ROM < addresses (hex, one per line) > "addr cycles" lines
 *
 * Each instruction runs once (z80_run_ram: rop() and EXEC, as execute_run)
 * from its ROM bytes for every combination of the inputs its cycle count
 * can depend on: F (all 256 values: the cc of JP/JR/CALL/RET), B (DJNZ,
 * INIR/OTIR...: 0, 1, 2), C (with B, BC for LDIR/CPIR...: 0, 1, 2) and
 * A == (HL) or not (CPIR/CPDR stop on a match). Nothing else decides a
 * branch inside an instruction; the memory has no wait states (Neo Geo:
 * m_memrq_cycles, m_iorq_cycles and m_m1_cycles are constants). */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

static uint8_t code[0x10000], mem[0x10000];
#define Z80_FETCH(a) code[(uint16_t)(a)]
#define Z80_RAM_FETCH
#define Z80_RAM_PC(a) 1
#include "z80_rt.h"
static u8 z80_read(u16 a) { return mem[a]; }
static void z80_write(u16 a, u8 v) { mem[a] = v; }
static u8 z80_in(u16 port) { (void)port; return 0; }
static void z80_out(u16 port, u8 v) { (void)port; (void)v; }
static void z80_fault(u16 pc) { fprintf(stderr, "fault %04X\n", pc); exit(1); }

int main(int argc, char **argv)
{
	if (argc < 2) { fprintf(stderr, "usage: z80_maxcyc M1_ROM < addresses\n"); return 2; }
	FILE *f = fopen(argv[1], "rb");
	if (!f || fread(code, 1, 0x8000, f) != 0x8000) { perror(argv[1]); return 2; }
	fclose(f);
	z80_init();
	unsigned a;
	while (scanf("%x", &a) == 1) {
		int mx = 0;
		for (int fl = 0; fl < 256; fl++)
		for (int av = 0; av < 2; av++)
		for (int b = 0; b < 3; b++)
		for (int c = 0; c < 3; c++) {
			PCD = a; SPD = 0xf000; HLD = 0x9000; DED = 0xa000; IXD = IYD = 0x9000;
			AFD = av << 8 | fl; BCD = b << 8 | c;
			mem[0x9000] = 0;
			m_halt = 0; m_after_ei = false; m_after_ldair = false;
			m_icount = 1000;
			z80_run_ram();
			if (1000 - m_icount > mx) mx = 1000 - m_icount;
		}
		printf("%04X %d\n", a, mx);
	}
	return 0;
}
