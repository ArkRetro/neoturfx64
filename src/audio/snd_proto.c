/* snd_proto.c: the Z80 sound side as the 68000 sees it, without the Z80.
 *
 * The 68000 writes the sound latch (0x320000 high byte, an NMI on the Z80)
 * and reads the reply latch (soundlatch2, the Z80's out ($0C)). This model
 * gives the reply the 68000 reads, and when it changes, from the two drivers'
 * NMI handlers (docs/AUDIO.md, section 9):
 *
 *   m1 (242-m1, 0066): in a,($00);
 *     00 -> no reply;
 *     03 -> out ($0C),0 (0DCA), then the driver restarts at 0000;
 *     01 while no command waits for a parameter (FDBA = 0) -> out ($0C),0
 *        (0DBC), then 0E20: YM silenced, "JP $FFFD" written to RAM,
 *        out ($0C),1 (0E75) and the loop in RAM until the next NMI, which
 *        enters the ROM mapped then;
 *     anything else -> queued, out ($0C),byte (0094).
 *   sm1 (BIOS, 0066): in a,($00);
 *     01 -> out ($0C),0 (0B7B), 0BAF: out ($0C),0 twice (0BB1, 0BB8), YM
 *        silenced, "JP $FFFD", out ($0C),1 (0C38);
 *     00 -> no reply;
 *     03, 10 and any other byte: not modelled (03 and 10 never reach the
 *        BIOS driver in the captures; any other byte answers (FE69) | 80,
 *        FE69 being the Z80's R register at 015D: it needs the Z80 itself).
 *        Counted in sndp_unmodelled.
 *
 * Times. Every out ($0C) comes a fixed number of Z80 cycles after the NMI
 * is taken (straight code; the YM busy waits on the way are a fixed number
 * of YM clocks, 2 per Z80 cycle): measured on MAME-exact runs of the
 * recompiled driver (tools/proto_events.py), the same in every capture.
 * The NMI itself is taken when the Z80 finishes the instruction it is in
 * when the latch write lands: 0..22 Z80 cycles that depend on the Z80's
 * instruction stream. That part is the one thing this model cannot derive:
 *   - from power-on the system is deterministic (no input reaches the
 *     sound side before the BIOS's handshakes), and the captures give it
 *     for the BIOS's two slot-switch handshakes (after power-on and after
 *     the watchdog reset): SNDP_BOOT_LAT;
 *   - otherwise it is taken as 0 and the NMI is counted in
 *     sndp_undetermined: where the 68000 polls the reply (only the slot
 *     switch handshakes do), the poll that first sees the new value may
 *     be one later (docs/AUDIO.md, section 9, pending).
 *
 * NMI enable: port 08 / 18. Power-on and the watchdog reset disable it;
 * the BIOS driver enables it 49255 Z80 cycles later (sm1 0133), and the
 * game driver keeps it enabled. A latch write while it is disabled raises
 * the NMI when it is enabled (the latch's "written" flag stays set until
 * the Z80 reads port 00).
 *
 * All times here are 68000 cycles from power-on (a Z80 cycle is 3 of
 * them; the attosecond remainder, one per Z80 cycle, never reaches a
 * cycle within a run). */
#include "snd_proto.h"
#ifdef SNDP_TRACE
/* SNDP_TRACE: the latch writes, NMIs and replies on stderr (diagnosis) */
#include <stdio.h>
#define TR(...) fprintf(stderr, __VA_ARGS__)
#else
#define TR(...) ((void)0)
#endif

#define Z(n) (3ull * (n))
/* the replies after the NMI, Z80 cycles (tools/proto_events.py) */
static const uint32_t m1_echo = 230, m1_echo_param = 218;  /* 0094; FDBA != 0 takes the jr at 008C */
static const uint32_t m1_reset = 178;                       /* 0DCA */
static const uint32_t m1_slot[2] = {227, 10117};            /* 0DBC 00, 0E75 01 */
static const uint32_t sm1_slot[4] = {101, 176, 817, 9938};  /* 0B7B 00, 0BB1 00, 0BB8 00, 0C38 01 */
static const uint32_t sm1_nmi_enable = 49255;               /* 0133 out ($08) after power-on / reset */
#if defined GAME_PULSTAR
/* 089-m1 (Pulstar): 0099 (FE99)|80; 03: 0BAC, 0D26 (then 0000); 01: 0B9D,
 * 0BD3, 0BDA 00 and 0C5A 01, the same code and cycles as sm1's slot switch */
static const uint32_t p_echo = 251, p_reset[2] = {118, 213}, p_slot[4] = {101, 176, 817, 9938};
#endif
#if defined GAME_TURFMAST
/* 200-m1 (Neo Turf Masters): the replies its songs give, from the ROM by tools/turf_replies.py (docs/TURFMAST_NATIVO.md).
 * 0066 -> 1ED6: 01 -> slot switch, 1 (1F47); 03 -> the driver's start, 0 (1E01); any other byte is queued, no answer:
 * the main loop (207B) keeps a byte below 0x20 but 0x0F as the mode, and 0x20 up is that mode's: with 0, a song */
#include "p1/turf_replies.h"
static uint8_t tm_mode;
#endif
static uint8_t p_fe99_unknown;   /* Pulstar: an 15 reached the driver, FE99 holds R (not modelled) */
/* latch write -> NMI taken, 68000 cycles, for the BIOS's slot switch after
 * power-on and after the watchdog reset (chain_* captures: the same in all) */
static const uint32_t boot_lat[2] = {30, 26};

/* parameters of the game driver's commands < 0x20 (0D7B table; 01AC reads them) */
static int nparams(uint8_t b)
{
    switch (b) {
    case 0x0a: case 0x0e: case 0x15: return 1;
    case 0x14: return 2;
    default: return b >= 0x16 && b <= 0x1e ? 1 : 0;
    }
}

#define NQ 16
static struct { uint64_t at; uint8_t v, mark; } q[NQ];   /* mark: a song's (turfmast), no answer to wait for */
static int nq;
static uint8_t reply, latch, written, nmi_en, cart, params_left, boot_n;
static uint64_t nmi_en_at;   /* the BIOS driver's NMI enable after power-on / reset */
static int ram_loop;         /* in the RAM loop after a slot switch */
static uint32_t unmodelled, undetermined, nmis;
static int wrote;   /* the last sndp_advance applied an out ($0C) */

static void push(uint64_t at, uint8_t v)
{
    if (nq == NQ) { unmodelled++; return; }
    int i = nq++;
    while (i && q[i - 1].at > at) { q[i] = q[i - 1]; i--; }
    q[i].at = at; q[i].v = v; q[i].mark = 0;
}
static void nmi(uint64_t t)
{
    uint8_t b = latch; written = 0; nmis++;
    TR("SNDP nmi t=%llu b=%02x cart=%d\n", (unsigned long long)t, b, cart);
    if (!cart) {   /* the BIOS driver (or its RAM loop, entering sm1 again) */
        ram_loop = 0;
        if (b == 0x00) return;
        if (b == 0x01) { for (int i = 0; i < 4; i++) push(t + Z(sm1_slot[i]), i == 3); ram_loop = 1; return; }
        unmodelled++;
        return;
    }
    ram_loop = 0;
#if defined GAME_PULSTAR
    /* 089-m1 (Pulstar), 0066: in a,($00), no parameter state at the NMI;
     * cycles from tools/pulstar_proto_cycles.py */
    if (b == 0x00) return;
    if (b == 0x01) { for (int i = 0; i < 4; i++) push(t + Z(p_slot[i]), i == 3); ram_loop = 1; return; }
    if (b == 0x03) { push(t + Z(p_reset[0]), 0); push(t + Z(p_reset[1]), 0); p_fe99_unknown = 0; return; }   /* 0000 clears the RAM */
    if (b == 0x10 || p_fe99_unknown) { unmodelled++; return; }   /* 0E5A; FE99 = R (0171) after an 15 */
    if (b == 0x15) p_fe99_unknown = 1;   /* sets FE95 (0CC4): the main loop then writes R to FE99 and the reply */
    push(t + Z(p_echo), 0x80);           /* 0094: (FE99) | 80, FE99 = 0 (cleared at 0000, written only at 0173) */
    return;
#endif
#if defined GAME_TURFMAST
    if (b == 0x01) { nq = 0; push(t + TM_SLOT, 1); ram_loop = 1; return; }
    if (b == 0x03) { nq = 0; push(t + TM_RESET, 0); tm_mode = 0; return; }
    if (b < 0x20) {
        if (b != 0x0f) tm_mode = b;
        if (b == 0x02) { nq = 0; push(t + TM_STOP, 0); }   /* 2101: the empty song */
        if (b == 0x04 || b == 0x05) nq = 0;   /* the song goes no further */
        return;
    }
    if (tm_mode == 0x08 && nq) unmodelled++;   /* a tempo: the marks' times change (no song with marks gets one) */
    if (tm_mode || tm_first[b - 0x20] == tm_first[b - 0x1f]) return;
    nq = 0;
    for (int i = tm_first[b - 0x20]; i < tm_first[b - 0x1f]; i++) {
        push(t + tm_ev[i].at, tm_ev[i].v);
        for (int k = 0; k < nq; k++) q[k].mark = 1;
    }
    return;
#endif
    if (b == 0x03) { push(t + Z(m1_reset), 0); params_left = 0; return; }
    int param = params_left != 0;
    if (b == 0x01 && !param) { push(t + Z(m1_slot[0]), 0); push(t + Z(m1_slot[1]), 1); ram_loop = 1; return; }
    push(t + Z(param ? m1_echo_param : m1_echo), b);
    if (param) params_left--;
    else params_left = (uint8_t)nparams(b);
}
static void take(uint64_t now)
{
    if (!(written && nmi_en)) return;
    uint64_t t = now;
    if (boot_n < 2 && !cart && latch == 0x01) t += boot_lat[boot_n++];
    else undetermined++;
    nmi(t);
}

void sndp_init(void)
{
    nq = 0; reply = latch = written = cart = params_left = boot_n = 0;
    nmi_en = 0; nmi_en_at = Z(sm1_nmi_enable); ram_loop = 0;
    unmodelled = undetermined = nmis = 0; p_fe99_unknown = 0;
#if defined GAME_TURFMAST
    tm_mode = 0;
#endif
}
void sndp_reset(uint64_t now)
{
    /* machine reset: the BIOS ROM, NMI disabled, the latch's flag cleared;
     * the reply latch keeps its value */
    cart = 0; nmi_en = 0; written = 0; params_left = 0; ram_loop = 0;
    nmi_en_at = now + Z(sm1_nmi_enable);
    nq = 0;
}
void sndp_audio_rom(uint64_t now, int c) { (void)now; cart = c != 0; }
void sndp_latch(uint64_t now, uint8_t b)
{
    sndp_advance(now);
    TR("SNDP latch now=%llu b=%02x written=%d nmi_en=%d cart=%d nq=%d\n", (unsigned long long)now, b, written, nmi_en, cart, nq);
    latch = b;
    int edge = !written && nmi_en;
    written = 1;
    if (edge) take(now);
}
uint64_t sndp_wait(void)
{
    uint64_t t = SNDP_NEVER;
    for (int i = 0; i < nq && t == SNDP_NEVER; i++) if (!q[i].mark) t = q[i].at;
    if (!nmi_en && nmi_en_at < t) t = nmi_en_at;
    return t;
}
uint64_t sndp_next(void)
{
    uint64_t t = nq ? q[0].at : SNDP_NEVER;
    if (!nmi_en && nmi_en_at < t) t = nmi_en_at;
    return t;
}
void sndp_advance(uint64_t now)
{
    wrote = 0;
    for (;;) {
        uint64_t t = sndp_next();
        if (t > now) return;
        if (!nmi_en && t == nmi_en_at) {
            nmi_en = 1; nmi_en_at = SNDP_NEVER;
            take(t);
            continue;
        }
        reply = q[0].v; wrote = 1;
        TR("SNDP out t=%llu v=%02x\n", (unsigned long long)q[0].at, reply);
        for (int i = 1; i < nq; i++) q[i - 1] = q[i];
        nq--;
    }
}
uint8_t sndp_reply(void) { return reply; }
int sndp_wrote(void) { return wrote; }
uint32_t sndp_unmodelled(void) { return unmodelled; }
uint32_t sndp_undetermined(void) { return undetermined; }
uint32_t sndp_nmis(void) { return nmis; }
