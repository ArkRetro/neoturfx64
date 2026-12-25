#pragma once
#include <stdbool.h>
#include <stdint.h>
/* src/kof_options.c: the soft DIP screen (at every power-on, after the NEOGEO logo) */
void kof_options_screen(void (*fetch)(uint8_t *dst, uint32_t off, uint32_t len), const uint8_t *bios);
/* the values chosen on it, on the 68000's backup RAM (after kof_save_start); false: none, the RAM stays as it is */
bool kof_options_apply(uint8_t *sram);
/* the port's own options (not the cartridge's soft DIP), as the screen left them: kof_port_n of them shown (0 by
 * default; kof_main.c sets it for the game before the screen: Pulstar 1, its energy bar, 0 off, 1 on) */
#define KOF_NPORT_MAX 1
enum { KOF_PORT_ENERGY = 0 };
extern uint8_t kof_port_opt[KOF_NPORT_MAX];
extern int kof_port_n;
