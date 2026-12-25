/* P1's start (src/native/p1hw.h): the exact port's machine at an IRQ1 handler's entry, from the host check
 * (tools/recomp/nathost.c NATHOST_P1STATE) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "native/nhw.h"
#include "native/p1hw.h"
#include "../../tools/recomp/m68k_rt.h"
extern m68k_t R;
void p1_state_save(const char *path, uint64_t cyc) {
    static p1_state_t st;
    memset(&st, 0, sizeof st); memcpy(st.magic, "P1STATE1", 8);
    for (int i = 0; i < 8; i++) { st.d[i] = R.d[i]; st.a[i] = R.a[i]; }
    st.other_sp = R.other_sp; st.sr = get_sr(); st.cyc = cyc;
    memcpy(st.ram, NEO.ram, sizeof st.ram); memcpy(st.sram, NEO.sram, sizeof st.sram);
    memcpy(st.vram, NEO.vram, sizeof st.vram); memcpy(st.pal, NEO.pal, sizeof st.pal);
    st.vram_off = nhw_h.off; st.vram_mod = nhw_h.mod;
    st.aa_speed = NEO.aa_speed; st.aa_disabled = NEO.aa_disabled; st.aa_counter = NEO.aa_counter; st.aa_frame = NEO.aa_frame;
    st.latch = NEO.latch; st.irq2ctrl = NEO.irq2ctrl; st.bank_base = NEO.bank_base;
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(&st, sizeof st, 1, f) != 1) { perror(path); exit(2); }
    fclose(f);
}
