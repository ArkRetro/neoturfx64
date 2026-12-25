/* Z80_HOOK as a per-PC counter for the host (tools/z80_hot.sh): NATIVE_SND_CFLAGS="-include tools/recomp/z80hc.h",
 * the counts go to the file named by Z80HC at exit, "PC count" lines (tools/z80_hot_order.py). */
#include <stdio.h>
#include <stdlib.h>
static unsigned long long z80hc[0x10000];
#define Z80_HOOK(pc) (z80hc[(pc) & 0xffff]++)
__attribute__((destructor)) static void z80hc_dump(void) {
    const char *p = getenv("Z80HC"); if (!p) return; FILE *f = fopen(p, "w"); if (!f) return;
    for (int i = 0; i < 0x10000; i++) if (z80hc[i]) fprintf(f, "%04X %llu\n", i, z80hc[i]);
    fclose(f);
}
