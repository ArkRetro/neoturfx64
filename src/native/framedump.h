/* Native KOF98 (docs/PLAN_NATIVO.md): the per-frame dump that
 * tools/framediff.py compares against a MAME 0.264 chain capture.
 * Owner: lane A. Host only (stdio). One writer per run: framedump_open,
 * then framedump_access for every hardware access the game makes and
 * framedump_frame at every VBlank interrupt entry (MAME's IRQ1 n, the
 * capture's e{n}_ram.bin), with the work RAM as it stands there.
 *
 * File: "NFD1", then records, all integers big-endian:
 *   'F' u32 n                    interrupt n's entry; the work RAM follows as
 *   'R' u16 k, k x (u16 line, 16 bytes)   the 16-byte lines that changed
 *                                since the previous 'R' (all zero before
 *                                the first)
 *   'W' u32 addr u16 data u8 size   a hardware write (size 1 or 2)
 *   'I' u32 addr u16 data u8 size   a hardware read and the value it gave
 * Accesses between 'F' n and 'F' n+1 belong to frame n (in MAME: cycles
 * from IRQ n's entry to IRQ n+1's); those before 'F' 0 to frame -1.
 * Hardware: 0x200000-0x2fffff writes (bank switch) and every access to
 * 0x300000-0x401fff (I/O, LSPC, palette), as the capture's watchpoints. */
#ifndef KOF_NATIVE_FRAMEDUMP_H
#define KOF_NATIVE_FRAMEDUMP_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static FILE *framedump_f;
static uint8_t framedump_prev[0x10000];
static inline void framedump_be(uint32_t v, int n) { for (int i = n - 1; i >= 0; i--) fputc((int)(v >> (8 * i)) & 0xff, framedump_f); }
static inline int framedump_open(const char *path) {
    framedump_f = fopen(path, "wb");
    if (!framedump_f) return 0;
    fwrite("NFD1", 1, 4, framedump_f); memset(framedump_prev, 0, sizeof framedump_prev);
    return 1;
}
/* is a the hardware framediff compares (w: a write) */
static inline int framedump_hw(uint32_t a, int w) { a &= 0xffffff; return (a >= 0x300000 && a < 0x402000) || (w && a >= 0x200000 && a < 0x300000); }
/* (P1, tools/recomp/nathost.c NATHOST_P1PORTS: each I/O read's value too) */
__attribute__((weak)) void (*framedump_io_hook)(int w, uint32_t a, uint32_t d, int size);
static inline void framedump_access(int w, uint32_t a, uint32_t d, int size) {
    if (framedump_io_hook) framedump_io_hook(w, a, d, size);
    if (!framedump_f || !framedump_hw(a, w)) return;
    fputc(w ? 'W' : 'I', framedump_f); framedump_be(a & 0xffffff, 4); framedump_be(d & (size == 1 ? 0xff : 0xffff), 2); fputc(size, framedump_f);
}
static inline void framedump_frame(int n, const uint8_t ram[0x10000]) {
    if (!framedump_f) return;
    fputc('F', framedump_f); framedump_be((uint32_t)n, 4);
    int k = 0;
    for (int l = 0; l < 0x1000; l++) if (memcmp(ram + l * 16, framedump_prev + l * 16, 16)) k++;
    fputc('R', framedump_f); framedump_be((uint32_t)k, 2);
    for (int l = 0; l < 0x1000; l++)
        if (memcmp(ram + l * 16, framedump_prev + l * 16, 16)) { framedump_be((uint32_t)l, 2); fwrite(ram + l * 16, 1, 16, framedump_f); memcpy(framedump_prev + l * 16, ram + l * 16, 16); }
}
static inline void framedump_close(void) { if (framedump_f) { fclose(framedump_f); framedump_f = NULL; } }
#endif
