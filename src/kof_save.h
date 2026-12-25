#pragma once
#include <stdbool.h>
#include <stdint.h>
/* src/kof_save.c: the Neo Geo backup RAM in the cartridge's FlashRAM */
bool kof_save_read(uint8_t *sram, const uint8_t *bios);    /* true: the FlashRAM held a RAM the BIOS initialised */
void kof_save_write_sector(const uint8_t *buf, unsigned sector);
void kof_save_start(const uint8_t *sram);                   /* the hashes of the RAM the 68000 starts with */
void kof_save_request(const uint8_t *sram);                 /* save the RAM as it is now (a game over) */
void kof_save_frame(const uint8_t *sram);                   /* at each frame's end: the writes, a command at a time */
bool kof_save_port_read(uint8_t page[128]);                 /* the port's own options' page (FlashRAM 0x10000) */
void kof_save_port_write(const uint8_t page[128]);
