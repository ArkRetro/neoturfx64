/* LD_PRELOAD shim for MAME 0.264: time() returns KOF_EPOCH (seconds since
 * 1970, UTC) so that the power-on date MAME gives the uPD4990A calendar
 * (running_machine::start, ::time(&m_base_time)) is the same in every run.
 * The calendar bits change the boot and attract timing (docs/INTEGRATION.md:
 * one second later and chain_live separates at IRQ 61), so without this the
 * same input script lands in different screens from one run to the next.
 * MAME's own timing uses the monotonic clock, not time().
 *   cc -shared -fPIC -O2 -o build/fixtime.so tools/mame/fixtime.c
 *   LD_PRELOAD=build/fixtime.so KOF_EPOCH=1796539434 mame ...            */
#include <stdlib.h>
#include <time.h>
time_t time(time_t *t)
{
    static time_t v = -1;
    if (v < 0) { const char *e = getenv("KOF_EPOCH"); v = e ? (time_t)atoll(e) : 0; }
    if (t) *t = v;
    return v;
}
