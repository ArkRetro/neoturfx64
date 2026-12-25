// license:BSD-3-Clause
// copyright-holders:Curt Coder, hap
/* NEC uPD4990A serial calendar of the MVS board: a C translation of MAME
 * 0.264 src/devices/machine/upd1990a.cpp (uPD4990A variant) and of the parts
 * of src/emu/dirtc.cpp it uses, wired as in src/mame/neogeo/neogeo.cpp
 * (io_control_w offset 0x28: DATA IN bit 0, CLK bit 1, STB bit 2; port
 * 0x320000 bit 6 TP, bit 7 DATA OUT; machine_start: CS, OE, C0-C2 high,
 * serial mode). The time base is the 68000's power-on cycle count; MAME's
 * timers keep their attotime expiries and a timer that expires at T has
 * fired before the 68000 access at cycle c when floor(T / attoseconds per
 * cycle) <= c (the scheduler runs the 68000 to that cycle before it fires
 * the timer; checked read by read against the chain_live capture,
 * docs/INTEGRATION.md). */
#ifndef UPD4990A_H
#define UPD4990A_H
#include <stdint.h>

/* MAME sets the clock from the host's clock when the machine starts
 * (device_rtc_interface::set_current_time, local time): year (full),
 * month 1-12, day 1-31, day_of_week 1-7 (1 = Sunday), hour, minute, second */
void upd4990a_init(int year, int month, int day, int day_of_week, int hour, int minute, int second);
/* io_control_w offset 0x28 at power-on cycle CYC */
void upd4990a_write(uint64_t cyc, uint8_t data);
/* port 0x320000 bits 7 (DATA OUT) and 6 (TP) at power-on cycle CYC */
uint8_t upd4990a_bits(uint64_t cyc);
/* after upd4990a_bits: the cycle before which a read gets the same bits (the next timer expiry's floor, as sync fires
 * them; 0 after a write) */
uint64_t upd4990a_bits_until(void);

/* for the scheduler (src/neo/neo_sched.c): timer i (UPD4990A_TIMERS of
 * them) as last adjusted or enabled: enabled, expiry and period (attotime
 * seconds + attoseconds); returns a count that changes with every adjust or
 * enable change of that timer (not with its firings). upd4990a_adjusts
 * counts the adjusts (each one aborts MAME's slice: a zero-delay timer at
 * the head) */
#define UPD4990A_TIMERS 4
uint32_t upd4990a_timer(int i, int *enabled, uint64_t *es, uint64_t *ea, uint64_t *ps, uint64_t *pa);
extern uint32_t upd4990a_adjusts;

#endif
