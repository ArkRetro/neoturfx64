/* kof98-native-ovllog.z64 (lane B): each load of a native overlay group, for lane A's placement of the groups.
 * Linked with --wrap=nat_ovl_fetch: native_rt.h's nat_ovl_load calls this before src/native/nat_nhw.c's
 * nat_ovl_fetch (neither file changes). One line per load:
 *   KOF OVLLOG i=IRQ f=FRAME g=GROUP w=WINDOW n=WINDOWS ev=EVICTED ipc=PC top=TOP ret=RET
 * IRQ: nat_irq_n (the interrupts taken so far, -1 before the first); FRAME: neo_hw's frame_no; EVICTED: the groups
 * that held the windows the load takes (as native_rt.h nat_ovl_load drops them; '-' for none, '+' after 4);
 * PC: R.ipc's 68000 PC (the last instruction start marked, at its latest bus access or poll); TOP: the long at
 * the top of the 68000 stack (a call into the group: its caller's return address); RET: nat_ret (the return
 * address the last RTS/RTE/RTR popped: a return into the group). tools/ovllog_report.py reads them. */
#if defined(N64) && defined(NAT_OVL)
#include <stdint.h>
#include <debug.h>
#include "neo/neo_hw.h"
#include "m68k_rt.h"
#include "nat_ovl_cfg.h"
void *__real_nat_ovl_fetch(int g, int w);
extern int nat_irq_n;
extern uint32_t nat_ret;
extern uint8_t nat_ovl_span[];
static int16_t res[NAT_OVL_WINDOWS] = {[0 ... NAT_OVL_WINDOWS - 1] = -1};
static uint32_t top_long(void) {
    uint32_t a = R.a[7] & 0xfffe;
    return (uint32_t)NEO.ram[a] << 24 | (uint32_t)NEO.ram[(a + 1) & 0xffff] << 16 |
           (uint32_t)NEO.ram[(a + 2) & 0xffff] << 8 | NEO.ram[(a + 3) & 0xffff];
}
void *__wrap_nat_ovl_fetch(int g, int w) {
    char ev[48]; int nev = 0, p = 0, e = w + nat_ovl_span[g];
    for (int x = 0; x < e && x < NAT_OVL_WINDOWS; x++) {
        int h = res[x];
        if (h >= 0 && x + nat_ovl_span[h] > w) {
            res[x] = -1;
            if (nev < 4) p += snprintf(ev + p, sizeof ev - p, nev ? ",%d" : "%d", h);
            else if (nev == 4) p += snprintf(ev + p, sizeof ev - p, "+");
            nev++;
        }
    }
    if (!nev) { ev[0] = '-'; ev[1] = 0; }
    res[w] = (int16_t)g;
    debugf("KOF OVLLOG i=%d f=%llu g=%d w=%d n=%d ev=%s ipc=%06lx top=%08lx ret=%06lx\n", nat_irq_n,
           (unsigned long long)NEO.frame_no, g, w, (int)nat_ovl_span[g], ev, (unsigned long)(R.ipc & 0xffffff),
           (unsigned long)top_long(), (unsigned long)(nat_ret & 0xffffff));
    return __real_nat_ovl_fetch(g, w);
}
#endif
