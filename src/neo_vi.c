#include <libdragon.h>
#include "neo_vi.h"
/* src/neo_vi.h. VI registers (n64brew, libdragon vi.h): 0xA4400018 V_SYNC, 0xA440001C H_SYNC (bits 0..11 the line,
 * 16..20 the leap pattern), 0xA4400020 H_SYNC_LEAP (bits 0..11 leap A, 16..27 leap B). */
#define NEO_VI_REG(o) ((volatile uint32_t *)(0xA4400000u+(o)))
static volatile uint32_t vi_count;
static volatile uint32_t vi_t[2];   /* TICKS_READ() at the last two VI interrupts */
static void on_vi(void) {vi_count++;vi_t[0]=vi_t[1];vi_t[1]=TICKS_READ();}
void neo_vi_init(void) {
    static bool hooked;
    if (!hooked) {register_VI_handler(on_vi);hooked=true;}
    if (get_tv_type()!=TV_NTSC) return;   /* PAL and MPAL keep libdragon's timing (the derivation is for the NTSC clock) */
    disable_interrupts();
    *NEO_VI_REG(0x18)=NEO_VI_V_SYNC;MEMORY_BARRIER();
    *NEO_VI_REG(0x1C)=NEO_VI_H_SYNC;MEMORY_BARRIER();   /* leap pattern 0, as libdragon's NTSC */
    *NEO_VI_REG(0x20)=NEO_VI_H_SYNC<<16|NEO_VI_H_SYNC;MEMORY_BARRIER();
    enable_interrupts();
}
uint32_t neo_vi_count(void) {return vi_count;}
bool neo_vi_next(uint32_t *at) {
    disable_interrupts();uint32_t n=vi_count,a=vi_t[0],b=vi_t[1];enable_interrupts();
    if (n<2) return false;
    *at=b+(b-a);
    return true;
}
