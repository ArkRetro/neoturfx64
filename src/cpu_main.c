/* CPU benchmark cartridge (kof98-cpu.z64, docs/CPU.md "Binario N64"): the
 * recompiled kof98 68000 program (build/recomp/kof98_recomp.c, from the
 * user's ROM) on the hardware layer src/neo/, from power-on through the BIOS,
 * the watchdog reset and the attract, on the N64. Resident: the fixed 1 MB of
 * the P ROM and a 1 MB cache of 4 KB pages of the banks (PI DMA on a miss). The outside world (input
 * ports, the Z80's replies, the calendar bits) is the one of the MAME capture
 * chain_pv, replayed in read order (romfs-cpu/ext.bin, tools/recomp/hwchain.c
 * HWCHAIN_EXT_OUT); everything else is worked out here. At every vertical
 * blank interrupt the cycle count and the CRC-32 of work RAM are compared
 * with MAME's (romfs-cpu/irq.bin) and the time the VR4300 spent running the
 * 68000 since the previous interrupt is printed, with the overlay loads:
 *   KOF CPU irq=N cyc=C ok=1 us=T ovl=L
 * With CPU_BENCH: the MiSTer timing cartridge (end of the file).
 * No video or sound yet: this measures the CPU part alone. */
#include <libdragon.h>
#include <malloc.h>
#include <string.h>
#include "m68k_rt.h"
#include "neo/neo_hw.h"

m68k_t R;
uint32_t recomp_step(uint32_t pc);

static void fail(const char *what, uint32_t a) {
    debugf("KOF ERROR: %s %08lx\n", what, (unsigned long)a);
#ifdef CPU_BENCH
    static char m[41]; snprintf(m, sizeof m, "ERROR %s %08lx", what, (unsigned long)a);
    surface_t *d = display_get(); graphics_fill_screen(d, 0); graphics_draw_text(d, 8, 100, m); display_show(d);
#endif
    for (;;) {}
}
/* exceptions the recompiled code does not continue from (not seen in kof98, docs/CPU.md) */
uint32_t m68k_exception(uint32_t vector, uint32_t return_pc) { (void)vector; R.pc = return_pc; return PC_FAULT; }
void m68k_reset_instruction(void) { fail("RESET instruction", R.pc); }

static void *load_part(const char *name, int *size, int max) {
    int fh = dfs_open(name);
    if (fh < 0) fail("dfs_open", 0);
    int n = dfs_size(fh);
    if (max && n > max) n = max;
    void *p = memalign(16, n);
    if (!p) fail("memory", (uint32_t)n);
    if (dfs_read(p, 1, n, fh) != n) fail("dfs_read", 0);
    dfs_close(fh);
    if (size) *size = n;
    return p;
}
static void *load(const char *name, int *size) { return load_part(name, size, 0); }

/* the P ROM beyond the fixed 1 MB stays in the cartridge: 4 KB pages read by
 * PI DMA into neo_hw's page cache when the 68000 reads a bank */
#define PAGE_SLOTS 128                    /* 512 KB */
/* bytes of the P ROM kept in RDRAM from 0; the rest, the fixed 1 MB
 * included, goes through the page cache (0: all of it; the same bytes, only
 * the time changes: docs/CPU.md 7) */
#ifndef PROM_RESIDENT
#define PROM_RESIDENT 0
#endif
static uint32_t prom_cart;
static void rom_fetch(uint8_t *dst, uint32_t off, uint32_t len) {
    data_cache_hit_writeback_invalidate(dst, len);
    dma_read(dst, prom_cart + off, len);
}

#ifdef CPU_OVL
/* the cold chunks of the recompiled code stay in the cartridge (ovl.bin,
 * tools/link_cpu_overlays.py): group g runs in the window ovl.bin gives it,
 * linked there; on a miss it is read by PI DMA (the same code: only the time
 * changes). ovl_ticks: COUNT ticks spent loading (DMA and cache upkeep). */
#include "ovl_cfg.h"
uint8_t recomp_ovl_windows[RECOMP_OVL_WINDOWS * RECOMP_OVL_WINDOW_BYTES] __attribute__((aligned(16)));
static uint32_t ovl_cart; static const uint8_t *ovl_head; static int ovl_count;
static int ovl_resident[RECOMP_OVL_WINDOWS]; static uint32_t ovl_loads, ovl_ticks, ovl_bytes;
void recomp_find_flush(void);
static uint32_t be32(const uint8_t *p) { return (uint32_t)(p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]); }
uint32_t recomp_ovl_call(int g, uint32_t pc) {
    const uint8_t *e = ovl_head + 16 + 12 * g;
    uint32_t w = be32(e + 8);
    uint8_t *win = recomp_ovl_windows + w * RECOMP_OVL_WINDOW_BYTES;
    if (ovl_resident[w] != g + 1) {
        uint32_t t0 = TICKS_READ();
        uint32_t off = be32(e), n = be32(e + 4);
        data_cache_hit_writeback_invalidate(win, n);
        dma_read(win, ovl_cart + off, n);
        inst_cache_hit_invalidate(win, n);
        recomp_find_flush();          /* the old group's tables sat at the same addresses */
        ovl_resident[w] = g + 1; ovl_loads++; ovl_bytes += n;
        ovl_ticks += TICKS_READ() - t0;
    }
    return ((uint32_t (*)(uint32_t))(void *)win)(pc);
}
#endif

#ifdef CPU_PROF
/* Sampling profile of the steady combat (bench, -DCPU_PROF): a COUNT timer
 * interrupt every PROF_US records where the VR4300 was (EPC) in 16-byte
 * buckets of KSEG0's first 4 MB; printed at the end as "KOF PROF addr n"
 * lines (tools/cpu_prof.py maps them to the ELF's symbols and to the
 * overlay groups of the windows, "KOF PROFWIN w g"). */
#ifndef PROF_EXT
#define PROF_EXT "ext_c.bin"   /* the set profiled from its steady interrupt on (-DPROF_EXT=\"ext_a.bin\": the attract) */
#endif
#ifndef PROF_US
#define PROF_US 50
#endif
#define PROF_BUCKETS (0x400000 >> 4)
static uint16_t *prof_hist; static uint32_t prof_other, prof_total, prof_hi[64]; static volatile int prof_on, prof_in;
static void prof_tick(int ovfl) {
    (void)ovfl;
    if (!prof_on || !prof_in) return;   /* only inside recomp_step: the time the bench measures */
    uint32_t epc = (uint32_t)C0_EPC() - 0x80000000u;
    prof_total++;
    if (epc < 0x400000u && prof_hist[epc >> 4] != 0xffff) prof_hist[epc >> 4]++;
    else { prof_other++; prof_hi[(epc >> 26) & 63]++; }
}
static void prof_start(void) {
    prof_hist = calloc(PROF_BUCKETS, sizeof *prof_hist);
    if (!prof_hist) fail("memory", PROF_BUCKETS * 2);
    timer_init();
    new_timer(TIMER_TICKS(PROF_US), TF_CONTINUOUS, prof_tick);
}
static void prof_dump(void) {
    prof_on = 0;
    debugf("KOF PROFSTART us=%d total=%lu other=%lu\n", PROF_US, (unsigned long)prof_total, (unsigned long)prof_other);
    for (int i = 0; i < 64; i++) if (prof_hi[i]) debugf("KOF PROFHI %08lx %lu\n", (unsigned long)(0x80000000u + ((uint32_t)i << 26)), (unsigned long)prof_hi[i]);
    for (uint32_t i = 0; i < PROF_BUCKETS; i++) if (prof_hist[i]) debugf("KOF PROF %08lx %u\n", (unsigned long)(0x80000000u + (i << 4)), prof_hist[i]);
#ifdef CPU_OVL
    for (int w = 0; w < RECOMP_OVL_WINDOWS; w++)
        debugf("KOF PROFWIN %d %d %08lx\n", w, ovl_resident[w] - 1, (unsigned long)(uintptr_t)(recomp_ovl_windows + w * RECOMP_OVL_WINDOW_BYTES));
#endif
    debugf("KOF PROFEND\n");
}
#endif

/* the outside world, run-length coded: u16 word, u16 run */
static const uint8_t *ext; static int ext_len, ext_pos; static uint16_t ext_w; static uint32_t ext_left;
static void ext_fill(void) {
    if (ext_left) return;
    if (ext_pos + 4 > ext_len) fail("outside world log ended", (uint32_t)ext_pos);
    ext_w = (uint16_t)(ext[ext_pos] << 8 | ext[ext_pos + 1]); ext_left = (uint32_t)(ext[ext_pos + 2] << 8 | ext[ext_pos + 3]); ext_pos += 4;
}
/* neo_hw reads 0x320000 as sound_reply() then port(): one logged read */
static uint8_t reply_cb(void) { ext_fill(); return (uint8_t)(ext_w >> 8); }
static uint16_t port_cb(uint32_t addr) { (void)addr; ext_fill(); ext_left--; return ext_w; }

static uint32_t crc_tab[256];
static uint32_t crc32(const uint8_t *p, int n) {
    uint32_t c = 0xffffffffu;
    while (n--) c = crc_tab[(c ^ *p++) & 0xff] ^ (c >> 8);
    return ~c;
}

static const uint8_t *prom, *bios; static int prom_n; static uint8_t *pages;

/* one capture from power-on: its outside world (EXT) and MAME's interrupts
 * (IRQ); the 68000 time of every interrupt in us_out[] (NULL: printed);
 * ovl_out: overlay loads in all, from interrupt STEADY on, the most in one
 * interrupt from there, the us spent loading, the bytes loaded */
#ifdef NATIVE
extern uint32_t (*nat_irq_cb)(uint32_t pc);
extern uint32_t (*nat_reset_cb)(void);
void nat_run(uint32_t pc);
static struct { const uint8_t *irq; int nirq, n, bad, steady, prof; uint32_t *us, t0; uint64_t total, hw_st; } nv;
extern uint32_t nat_hw_ticks;   /* native_rt.h: time in the hardware layer (non-RAM accesses and polls) */
/* an interrupt: the time since the last one (the 68000 code and the hardware layer), MAME's cycle and RAM */
static uint32_t nat_irq(uint32_t npc) {
    uint32_t ticks = TICKS_READ() - nv.t0;
    if (NEO.unmodelled) fail("unmodelled", NEO.unmodelled);
    uint32_t pc = neo_hw_take_irq(npc); int n = ++nv.n;
    const uint8_t *e = nv.irq + 12 * n;
    uint64_t want = (uint64_t)e[0] << 56 | (uint64_t)e[1] << 48 | (uint64_t)e[2] << 40 | (uint64_t)e[3] << 32 | (uint32_t)(e[4] << 24 | e[5] << 16 | e[6] << 8 | e[7]);
    uint32_t wcrc = (uint32_t)(e[8] << 24 | e[9] << 16 | e[10] << 8 | e[11]);
    int ok = m68k_cycles() == want && crc32(NEO.ram, sizeof NEO.ram) == wcrc;
    if (!ok) nv.bad++;
    nv.total += ticks;
    if (n > nv.steady) nv.hw_st += nat_hw_ticks;
    nat_hw_ticks = 0;
    if (nv.us) nv.us[n] = (uint32_t)TICKS_TO_US(ticks);
    else debugf("KOF CPU irq=%d cyc=%llu ok=%d us=%lu\n", n, (unsigned long long)m68k_cycles(), ok, (unsigned long)TICKS_TO_US(ticks));
#ifdef CPU_PROF
    if (nv.prof && n == nv.steady) prof_on = 1;
#endif
    nv.t0 = TICKS_READ();
    return n >= nv.nirq - 1 ? ~0u : pc;
}
static uint32_t nat_reset(void) { return neo_hw_reset(); }
#endif
static int run_set(const char *ext_name, const char *irq_name, uint32_t **us_out, int *bad_out, int steady, uint32_t *ovl_out) {
    int nirq;
    ext = load(ext_name, &ext_len); ext_pos = 0; ext_left = 0;
    uint8_t *irq = load(irq_name, &nirq); nirq /= 12;   /* u64 cycles, u32 RAM CRC per interrupt */
    uint32_t *us = us_out ? malloc(sizeof(uint32_t) * (size_t)nirq) : NULL;
    neo_hw_init(prom, 0x500000, bios);
    NEO.rom_resident = (uint32_t)prom_n;
    NEO.rom_fetch = rom_fetch; NEO.page_buf = pages; NEO.page_slots = PAGE_SLOTS;
    NEO.port = port_cb; NEO.sound_reply = reply_cb;
    memset(&R, 0, sizeof R);
    set_sr(0x2700);
    R.a[7] = mr32(0);
    uint32_t pc = mr32(4) & 0xffffff;
    m68k_set_cycles(34); m68k_mark_start(pc);
    int n = -1, bad = 0; uint32_t ticks = 0, ovl_total = 0, ovl_st = 0, ovl_st_max = 0; uint64_t total = 0;
#ifdef CPU_OVL
    ovl_loads = 0; ovl_ticks = 0; ovl_bytes = 0;
#endif
#ifdef NATIVE
    /* the native code (tools/native68k.py): it takes the interrupts itself and calls back at each one */
    nv.irq = irq; nv.nirq = nirq; nv.n = -1; nv.bad = 0; nv.us = us; nv.total = 0; nv.steady = steady; nv.hw_st = 0;
    nat_irq_cb = nat_irq; nat_reset_cb = nat_reset; nat_hw_ticks = 0; nv.t0 = TICKS_READ();
#ifdef CPU_PROF
    nv.prof = !strcmp(ext_name, PROF_EXT); prof_in = 1;
#endif
    nat_run(pc);
#ifdef CPU_PROF
    prof_in = 0;
#endif
    n = nv.n; bad = nv.bad; total = nv.total;
    if (n > steady) debugf("KOF NATSPLIT %s hw_us_per_frame=%lu (steady: the hardware layer, non-RAM accesses and polls)\n", ext_name,
                           (unsigned long)TICKS_TO_US(nv.hw_st / (uint64_t)(n - steady)));
    while (0) {
#else
    while (n < nirq - 1) {
#endif
        uint32_t t0 = TICKS_READ();
#ifdef CPU_PROF
        prof_in = 1;
#endif
        uint32_t npc = recomp_step(pc);
#ifdef CPU_PROF
        prof_in = 0;
#endif
        ticks += TICKS_READ() - t0;
        if (NEO.unmodelled) fail("unmodelled", NEO.unmodelled);
        if (NEO.want_irq) {
            pc = neo_hw_take_irq(npc); n++;
            const uint8_t *e = irq + 12 * n;
            uint64_t want = (uint64_t)e[0] << 56 | (uint64_t)e[1] << 48 | (uint64_t)e[2] << 40 | (uint64_t)e[3] << 32 | (uint32_t)(e[4] << 24 | e[5] << 16 | e[6] << 8 | e[7]);
            uint32_t wcrc = (uint32_t)(e[8] << 24 | e[9] << 16 | e[10] << 8 | e[11]);
            int ok = m68k_cycles() == want && crc32(NEO.ram, sizeof NEO.ram) == wcrc;
            if (!ok) bad++;
            total += ticks;
            uint32_t loads = 0;
#ifdef CPU_OVL
            loads = ovl_loads; ovl_loads = 0; ovl_total += loads;
#endif
            if (n >= steady) { ovl_st += loads; if (loads > ovl_st_max) ovl_st_max = loads; }
#ifdef CPU_PROF
            if (!strcmp(ext_name, PROF_EXT) && n == steady) prof_on = 1;
#endif
            if (us) us[n] = (uint32_t)TICKS_TO_US(ticks);
            else { extern uint32_t neo_sched_ticks;
                debugf("KOF CPU irq=%d cyc=%llu ok=%d us=%lu ovl=%lu sched_us=%lu\n", n, (unsigned long long)m68k_cycles(), ok, (unsigned long)TICKS_TO_US(ticks), (unsigned long)loads, (unsigned long)TICKS_TO_US(neo_sched_ticks));
                neo_sched_ticks = 0; }
            ticks = 0;
            continue;
        }
        if (NEO.want_reset) { pc = neo_hw_reset(); continue; }
        if (npc == PC_FAULT || npc == PC_STOP) fail(npc == PC_FAULT ? "untranslated PC" : "STOP", R.pc);
        pc = npc;
    }
    uint32_t ovl_us = 0, ovl_b = 0;
#ifdef CPU_OVL
    ovl_us = (uint32_t)TICKS_TO_US(ovl_ticks); ovl_b = ovl_bytes;
#endif
    debugf("KOF CPU set %s irqs=%d bad=%d total_us=%llu ovl=%lu ovl_from_%d=%lu ovl_max=%lu ovl_us=%lu ovl_bytes=%lu\n", ext_name, n + 1, bad,
           (unsigned long long)(total * 1000000ull / TICKS_PER_SECOND), (unsigned long)ovl_total, steady, (unsigned long)ovl_st,
           (unsigned long)ovl_st_max, (unsigned long)ovl_us, (unsigned long)ovl_b);
    free((void *)ext); free(irq);
    if (us_out) *us_out = us;
    if (bad_out) *bad_out = bad;
#ifdef CPU_PROF
    prof_on = 0;   /* the profiled set only */
#endif
    if (ovl_out) { ovl_out[0] = ovl_total; ovl_out[1] = ovl_st; ovl_out[2] = ovl_st_max; ovl_out[3] = ovl_us; ovl_out[4] = ovl_b; }
    return n + 1;
}

static void load_common(void) {
    debug_init_emulog();
    debug_init_isviewer();
    if (dfs_init(DFS_DEFAULT_LOCATION) != DFS_ESUCCESS) fail("DragonFS", 0);
    for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1; crc_tab[i] = c; }
    debugf("KOF CPU memory=%d\n", get_memory_size());
    prom_cart = dfs_rom_addr("p.bin");
    if (!prom_cart) fail("dfs_rom_addr", 0);
    pages = memalign(16, PAGE_SLOTS * 4096);
    if (!pages) fail("memory", PAGE_SLOTS * 4096);
    if (PROM_RESIDENT) prom = load_part("p.bin", &prom_n, PROM_RESIDENT);
    else { prom = pages; prom_n = 0; }                     /* (rom[] is never read below rom_resident = 0) */
    bios = load("bios.bin", NULL);                          /* big-endian bytes */
#ifdef CPU_OVL
    ovl_head = load_part("ovl.bin", NULL, 16 + 12 * 1024);
    ovl_cart = dfs_rom_addr("ovl.bin");
    ovl_count = (int)be32(ovl_head + 4);
    if (memcmp(ovl_head, "KOVL", 4) || !ovl_cart || be32(ovl_head + 8) != RECOMP_OVL_WINDOWS || be32(ovl_head + 12) != RECOMP_OVL_WINDOW_BYTES)
        fail("ovl.bin", 0);
    debugf("KOF CPU overlays=%d windows=%d x %d\n", ovl_count, RECOMP_OVL_WINDOWS, RECOMP_OVL_WINDOW_BYTES);
#endif
}

#ifndef CPU_BENCH
int main(void) {
    load_common();
    int bad = 0;
    int n = run_set("ext.bin", "irq.bin", NULL, &bad, 400, NULL);
    debugf("KOF CPU done irqs=%d bad=%d\n", n, bad);
    for (;;) {}
}
#else
/* MiSTer timing cartridge kof98-cpu-bench.z64 (docs/MISTER_BENCH.md): the
 * attract (chain_pv) and the combat (chain_pv_cmb) from power-on, one after
 * the other; then a screen with the 68000 time per frame (median, maximum)
 * over all the interrupts (from the first; one interrupt can span several
 * frames while the BIOS masks them) and over the steady part, the interrupts
 * equal to MAME and the overlay loads. Time: the COUNT register (46.875 MHz). */
static int cmp_u32(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }
static void bench_stat(const uint32_t *v, int from, int to, uint32_t *med, uint32_t *max) {
    int n = to - from; uint32_t *t = malloc(sizeof(uint32_t) * (size_t)n);
    memcpy(t, v + from, sizeof(uint32_t) * (size_t)n); qsort(t, (size_t)n, sizeof *t, cmp_u32);
    *med = n & 1 ? t[n / 2] : (t[n / 2 - 1] + t[n / 2]) / 2; *max = t[n - 1]; free(t);
}
/* 8x8 font scaled 2x: 20 columns, legible on a TV */
static void text2x(surface_t *d, int x, int y, const char *s) {
    static surface_t tmp; static int made;
    if (!made) { tmp = surface_alloc(FMT_RGBA16, 8 * 40, 8); made = 1; }
    graphics_fill_screen(&tmp, graphics_make_color(0, 0, 0, 255));
    graphics_draw_text(&tmp, 0, 0, s);
    const uint16_t *src = tmp.buffer; uint16_t *dst = d->buffer;
    int w = (int)strlen(s) * 8; if (w > 8 * 40) w = 8 * 40;
    for (int yy = 0; yy < 8; yy++) for (int xx = 0; xx < w; xx++) {
        uint16_t c = src[yy * (tmp.stride / 2) + xx];
        for (int k = 0; k < 4; k++) {
            int X = x + 2 * xx + (k & 1), Y = y + 2 * yy + (k >> 1);
            if (X >= 0 && X < (int)d->width && Y >= 0 && Y < (int)d->height) dst[Y * (d->stride / 2) + X] = c;
        }
    }
}
static void screen(const char *const *lines, int n) {
    surface_t *d = display_get();
    graphics_fill_screen(d, graphics_make_color(0, 0, 0, 255));
    graphics_set_color(graphics_make_color(255, 255, 255, 255), graphics_make_color(0, 0, 0, 255));
    for (int i = 0; i < n; i++) text2x(d, 16, 16 + i * 16, lines[i]);
    display_show(d);
}
#define MS(us) (unsigned)((us) / 1000), (unsigned)((us) % 1000 / 100)
int main(void) {
    display_init(RESOLUTION_320x240, DEPTH_16_BPP, 2, GAMMA_NONE, FILTERS_RESAMPLE);
    { const char *l[] = {"KOF98 CPU BENCH", "", "running the", "attract and", "the combat"}; screen(l, 5); }
    load_common();
    struct { const char *ext, *irq, *name; int steady; uint32_t *us; int n, bad; uint32_t ovl[5]; } set[2] = {
        {"ext_a.bin", "irq_a.bin", "ATTRACT", 400}, {"ext_c.bin", "irq_c.bin", "COMBAT", 1800}};
#ifdef CPU_PROF
    prof_start();
#endif
    for (int k = 0; k < 2; k++) set[k].n = run_set(set[k].ext, set[k].irq, &set[k].us, &set[k].bad, set[k].steady, set[k].ovl);
#ifdef CPU_PROF
    prof_dump();
#endif
    /* at most 18 columns and 13 rows of 16 pixels inside a 16-pixel margin
     * (TV overscan) */
    static char buf[13][48]; const char *l[13]; int nl = 0;
    snprintf(buf[nl++], 48, "KOF98 CPU BENCH");
    snprintf(buf[nl++], 48, "ms med/max (16.9)");
    for (int k = 0; k < 2; k++) {
        uint32_t am, ax, sm, sx;
        bench_stat(set[k].us, 1, set[k].n, &am, &ax);            /* interrupt 0 holds the power-on */
        bench_stat(set[k].us, set[k].steady, set[k].n, &sm, &sx);
        if (k) snprintf(buf[nl++], 48, "%s", "");
        snprintf(buf[nl++], 48, "%s %d/%d", set[k].name, set[k].n - set[k].bad, set[k].n);
        snprintf(buf[nl++], 48, " all %u.%u/%u.%u", MS(am), MS(ax));
        snprintf(buf[nl++], 48, " %d+ %u.%u/%u.%u", set[k].steady, MS(sm), MS(sx));
        snprintf(buf[nl++], 48, " ovl %lu st %lu/%lu", (unsigned long)set[k].ovl[0], (unsigned long)set[k].ovl[1], (unsigned long)set[k].ovl[2]);
        debugf("KOF BENCH %s equal=%d/%d all_med_us=%lu all_max_us=%lu steady_from=%d steady_med_us=%lu steady_max_us=%lu ovl=%lu ovl_steady=%lu ovl_steady_max=%lu ovl_us=%lu ovl_bytes=%lu\n",
               set[k].name, set[k].n - set[k].bad, set[k].n, (unsigned long)am, (unsigned long)ax, set[k].steady,
               (unsigned long)sm, (unsigned long)sx, (unsigned long)set[k].ovl[0],
               (unsigned long)set[k].ovl[1], (unsigned long)set[k].ovl[2], (unsigned long)set[k].ovl[3], (unsigned long)set[k].ovl[4]);
    }
    snprintf(buf[nl++], 48, "%s", "");
    snprintf(buf[nl++], 48, "N/N: IRQs = MAME");
    for (int i = 0; i < nl; i++) l[i] = buf[i];
    screen(l, nl);
    debugf("KOF CPU done irqs=%d bad=%d\n", set[0].n + set[1].n, set[0].bad + set[1].bad);
    for (;;) {}
}
#endif
