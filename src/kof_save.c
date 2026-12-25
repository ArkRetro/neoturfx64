#include "native/feed_poll.h"
#include <libdragon.h>
#include <string.h>
#include "kof_save.h"

/* The Neo Geo's backup RAM (0xD00000-0xD0FFFF, 64 KB: the BIOS's book-keeping, the soft DIP of each slot, the game's
 * high scores) kept in the cartridge's 128 KB FlashRAM (N64_ROM_SAVETYPE flashram), as MAME keeps it in its nvram:
 * the first 64 KB of the FlashRAM hold the RAM as the 68000 sees it (big-endian, 0xD00000 at offset 0).
 *
 * Loading: the RAM is taken from the FlashRAM only when it holds what the BIOS writes when it initialises the RAM:
 * the 16 bytes of its own ROM at 0xC125B8 ("BACKUP RAM OK !" and 0x80) at 0xD00010, which the BIOS compares at
 * 0xC125D0 before keeping the RAM (else it clears it and writes them, 0xC12602-0xC1263C). Otherwise the RAM starts
 * at zero, as in MAME with no nvram file (and as the port did before the FlashRAM).
 *
 * Saving (decided by the user, docs/CONTROLES.md): when the options screen closes with a change (kof_options.c:
 * sector 0, at once, before the 68000 runs) and at each game over (kof_main.c: a player's BIOS mode byte, 0x10FDB6
 * or 0x10FDB7, entering or leaving 3). kof_save_request copies the RAM as it is then; the 16 KB sectors whose copy
 * differs from what the FlashRAM holds (a hash per sector of the last copy written or read; from a FlashRAM without
 * the BIOS's RAM, every sector) are written from that copy, the sector erased, then its 128 pages programmed, one
 * FlashRAM command per frame end and only when the FlashRAM is not busy, so no frame waits on it. A request while a
 * copy is being written takes a new copy once that one is done. No saving on a timer or when the RAM is idle.
 *
 * The FlashRAM (n64brew, ares 146 n64/cartridge/flash.cpp): commands written to 0x08010000; 0x4B sector offset,
 * 0x78 erase mode, 0xB4 write mode, 0xA5 page offset, 0xD2 execute, 0xE1 status mode, 0xF0 read mode; the status
 * word at 0x08000000, bits 0 and 1 busy (program, erase). The RAM is read in one transfer from the start of the
 * array (offset 0, the same address whether the chip addresses its array by bytes, as ares does, or by halves, as
 * libultra's "new flash"). */

#define FLASH_DATA 0x08000000u
#define FLASH_CMD  0x08010000u
#define SECTOR     16384u
#define PAGE       128u
#define NSECTOR    (65536u / SECTOR)

static uint8_t snap[65536];               /* the RAM as kof_save_request found it */
static uint32_t flash_hash[NSECTOR];      /* per sector, the hash of what the FlashRAM holds */
static uint8_t dirty, job_sector;
static unsigned job_step;                 /* 0 idle, else the next of the journal's ops (job_op) */
static bool requested;                    /* a request waits for the current copy to be written */
static bool from_blank;   /* the last kof_save_read found no RAM the BIOS initialised: the RAM starts at zero */

static void pi_dom2(void) {   /* libultra's FlashRAM timing on PI domain 2: latency 5, pulse 12, page size 15, release 2 */
    *(volatile uint32_t *)0xA4600024 = 0x05; *(volatile uint32_t *)0xA4600028 = 0x0C;
    *(volatile uint32_t *)0xA460002C = 0x0F; *(volatile uint32_t *)0xA4600030 = 0x02;
}
static uint32_t hash(const uint8_t *p) {
    const uint32_t *w = (const uint32_t *)p; uint32_t h = 2166136261u;
    for (unsigned i = 0; i < SECTOR / 4; i++) h = (h ^ w[i]) * 16777619u;
    return h;
}
/* (libdragon's dma_read and dma_write address the cartridge ROM, 0x10000000: the FlashRAM's DMAs go through the raw
 * calls, a page at a time through an aligned buffer) */
static void flash_read_at(uint8_t *dst, uint32_t at, unsigned len) {
    uint8_t tmp[PAGE] __attribute__((aligned(16)));
    for (unsigned o = 0; o < len; o += PAGE) {
        data_cache_hit_writeback_invalidate(tmp, PAGE);
        dma_read_raw_async(tmp, FLASH_DATA + at + o, PAGE); dma_wait();
        memcpy(dst + o, tmp, PAGE);
    }
}
static void flash_read(uint8_t *dst, unsigned len) { flash_read_at(dst, 0, len); }
static void flash_page(const uint8_t *src) {
    uint8_t tmp[PAGE] __attribute__((aligned(16)));
    memcpy(tmp, src, PAGE);
    data_cache_hit_writeback(tmp, PAGE);
    dma_write_raw_async(tmp, FLASH_DATA, PAGE); dma_wait();
}
static bool bios_ok(const uint8_t *sram, const uint8_t *bios) { return memcmp(sram + 0x10, bios + 0x125b8, 16) == 0; }

static void journal_recover(void);
bool kof_save_read(uint8_t *sram, const uint8_t *bios) {
    pi_dom2();
    io_write(FLASH_CMD, 0xF0000000u);   /* (also after a reset that left the chip in another mode) */
    journal_recover();
    flash_read(sram, 65536);
    if (bios_ok(sram, bios)) { from_blank = false; return true; }
    memset(sram, 0, 65536);
    from_blank = true;
    return false;
}

/* waits until the FlashRAM is not busy, 1 s at most: a cartridge without one must not stop the port */
static __attribute__((noinline)) void flash_wait(void) {
    uint32_t t0 = TICKS_READ();
    while ((io_read(FLASH_DATA) & 3) && TICKS_READ() - t0 < TICKS_PER_SECOND) {}
}

/* The journal: a sector of the RAM is never erased before a whole copy of what goes there is in the FlashRAM, so a
 * reset (src/kof_reset.c) or a power cut in the middle of a save leaves either the old sector, untouched, or a copy
 * to finish from. Sector 5 (offset 0x14000) takes the copy; sector 6 (0x18000) its header in page 0 (written once the
 * copy is whole: "KJRN", the sector, the copy's hash, "KJRN"), erased again once the RAM's sector is written from
 * it. A power-on (kof_save_read) that finds a header writes the sector again from the copy. (Erased, not marked
 * "done" in another page: ares 146's FlashRAM erases only the first 128 bytes at the offset, flash.cpp 0xD2, the
 * console the whole sector; the header's page goes in both.) The ops of one sector's save, each a FlashRAM command
 * that the chip finishes by itself (job_op k, from 1):
 *   1 erase 5, 2..129 program 5's pages, 130 erase 6, 131 program the header, 132 erase the sector,
 *   133..260 program its pages, 261 erase 6; then the read mode. */
#define J_COPY 5u
#define J_HEAD 6u
#define J_LAST 261u
static void cmd_erase(unsigned sector) {
    io_write(FLASH_CMD, 0x4B000000u | sector * (SECTOR / PAGE));
    io_write(FLASH_CMD, 0x78000000u);
    io_write(FLASH_CMD, 0xD2000000u);
}
static void cmd_program(unsigned sector, unsigned page, const uint8_t *src) {
    io_write(FLASH_CMD, 0xB4000000u);
    flash_page(src);
    io_write(FLASH_CMD, 0xA5000000u | (sector * (SECTOR / PAGE) + page));
    io_write(FLASH_CMD, 0xD2000000u);
}
static void head_page(uint8_t *p, unsigned sector, uint32_t h) {
    memset(p, 0, PAGE); memcpy(p, "KJRN", 4); p[4] = (uint8_t)sector;
    p[8] = (uint8_t)(h >> 24); p[9] = (uint8_t)(h >> 16); p[10] = (uint8_t)(h >> 8); p[11] = (uint8_t)h; memcpy(p + 12, "KJRN", 4);
}
/* the k-th op of the journal's save of sector from buf (16 KB) */
static void job_op(unsigned k, unsigned sector, const uint8_t *buf) {
    uint8_t p[PAGE];
    if (k == 1) cmd_erase(J_COPY);
    else if (k <= 129) cmd_program(J_COPY, k - 2, buf + (k - 2) * PAGE);
    else if (k == 130) cmd_erase(J_HEAD);
    else if (k == 131) { head_page(p, sector, hash(buf)); cmd_program(J_HEAD, 0, p); }
    else if (k == 132) cmd_erase(sector);
    else if (k <= 260) cmd_program(sector, k - 133, buf + (k - 133) * PAGE);
    else cmd_erase(J_HEAD);
}
static bool recovering;
/* one sector from buf, waiting on the FlashRAM (the options screen, before the 68000 runs; the power-on's recovery) */
void kof_save_write_sector(const uint8_t *buf, unsigned sector) {
    pi_dom2();
    for (unsigned k = 1; k <= J_LAST; k++) {
        job_op(k, sector, buf); flash_wait();
#ifdef KOF_SAVE_CUT   /* (test, make KOF_SAVE_CUT=k: the save stops after its k-th op, as a reset there leaves it) */
        if (k == KOF_SAVE_CUT && !recovering) { debugf("KOF SAVE cut after op %u of sector %u (test)\n", k, sector); for (;;) {} }
#endif
    }
    io_write(FLASH_CMD, 0xF0000000u);
}
static void journal_recover(void) {
    uint8_t h[PAGE];
    flash_read_at(h, J_HEAD * SECTOR, PAGE);
    if (memcmp(h, "KJRN", 4) || memcmp(h + 12, "KJRN", 4) || h[4] >= NSECTOR) return;
    static uint8_t copy[SECTOR];
    flash_read_at(copy, J_COPY * SECTOR, SECTOR);
    uint32_t want = (uint32_t)h[8] << 24 | (uint32_t)h[9] << 16 | (uint32_t)h[10] << 8 | h[11];
    if (hash(copy) != want) { debugf("KOF SAVE journal: sector %u's copy does not match its header: left\n", h[4]); return; }
    debugf("KOF SAVE journal: sector %u was cut, written again from its copy\n", h[4]);
    recovering = true; kof_save_write_sector(copy, h[4]); recovering = false;
}

/* The port's own options (not the Neo Geo's: kof_options.c), past the backup RAM's 64 KB: the first page of sector 4
 * (FlashRAM offset 0x10000), read by the same transfers as the RAM's and written alone (the sector erased, its page 0
 * programmed) when the options screen closes with a change, before the 68000 runs. */
bool kof_save_port_read(uint8_t page[128]) {
    uint8_t tmp[PAGE] __attribute__((aligned(16)));
    pi_dom2();
    io_write(FLASH_CMD, 0xF0000000u);
    data_cache_hit_writeback_invalidate(tmp, PAGE);
    dma_read_raw_async(tmp, FLASH_DATA + 65536u, PAGE); dma_wait();
    memcpy(page, tmp, PAGE);
    return true;
}
void kof_save_port_write(const uint8_t page[128]) {
    pi_dom2();
    io_write(FLASH_CMD, 0x4B000000u | 4u * (SECTOR / PAGE));
    io_write(FLASH_CMD, 0x78000000u);
    io_write(FLASH_CMD, 0xD2000000u);
    flash_wait();
    io_write(FLASH_CMD, 0xB4000000u);
    flash_page(page);
    io_write(FLASH_CMD, 0xA5000000u | 4u * (SECTOR / PAGE));
    io_write(FLASH_CMD, 0xD2000000u);
    flash_wait();
    io_write(FLASH_CMD, 0xF0000000u);
}

void kof_save_start(const uint8_t *sram) {
    /* what the FlashRAM holds: the RAM just read from it; from a FlashRAM without the BIOS's RAM (in blank: 0xFF, or
     * another cartridge's), nothing of it, so the first save writes every sector and the copy holds the whole RAM,
     * zeros included, as MAME's nvram does */
    for (unsigned s = 0; s < NSECTOR; s++) flash_hash[s] = hash(sram + s * SECTOR) ^ (from_blank ? 1u : 0u);
    dirty = 0; job_step = 0; requested = false;
}

static void take_copy(const uint8_t *sram) {
    for (unsigned s = 0; s < NSECTOR; s++) {   /* (a sector at a time, the sound fed between: src/native/feed_poll.h) */
        p1_feed_poll(); memcpy(snap + s * SECTOR, sram + s * SECTOR, SECTOR); p1_feed_poll();
        uint32_t h = hash(snap + s * SECTOR);
        if (h != flash_hash[s]) { dirty |= (uint8_t)(1u << s); flash_hash[s] = h; }
    }
}
/* the copy's hash as kof_main.c's "KOF SAVE backup RAM ... fnv1a" at the next power-on: the two must match (ms, at a request only) */
#if defined(KOF_REPLAY) || defined(KOF_SAVE_HASH)   /* (development builds: one more pass over the 64 KB) */
static uint32_t fnv_all(void) { uint32_t h = 2166136261u; for (unsigned i = 0; i < sizeof snap; i++) { if (!(i & (SECTOR - 1))) p1_feed_poll(); h = (h ^ snap[i]) * 16777619u; } return h; }
#define REQ_LOG() debugf("KOF SAVE request: sectors %x fnv1a %08lx\n", dirty, (unsigned long)fnv_all())
#else
#define REQ_LOG() debugf("KOF SAVE request: sectors %x\n", dirty)
#endif
void kof_save_request(const uint8_t *sram) {
    if (job_step == 0 && !dirty) { take_copy(sram); REQ_LOG(); }
    else requested = true;
}

static bool flash_busy(void) { return (io_read(FLASH_DATA) & 3) != 0; }

void kof_save_frame(const uint8_t *sram) {
    if (job_step == 0) {
        if (!dirty && requested) { requested = false; take_copy(sram); REQ_LOG(); }
        job_sector = 0;
        while (job_sector < NSECTOR && !(dirty >> job_sector & 1)) job_sector++;
        if (job_sector == NSECTOR) return;
        dirty &= (uint8_t)~(1u << job_sector);
        pi_dom2();
        job_op(1, job_sector, snap + job_sector * SECTOR);
        job_step = 2;
        return;
    }
    if (flash_busy()) return;
    if (job_step > J_LAST) { io_write(FLASH_CMD, 0xF0000000u); job_step = 0; debugf("KOF SAVE sector %u written\n", job_sector); return; }
    job_op(job_step, job_sector, snap + job_sector * SECTOR);
    job_step++;
}
