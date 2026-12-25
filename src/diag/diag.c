/* Diagnostic build (src/diag/diag.h, docs/DIAG_N64.md). What each figure is, exactly:
 *  - CPU: the frame's 68000 + scheduler + Z80 time and the video's CPU part, as src/kof_main.c measures them
 *    (the same figures as its KOF LIVE lines), handed over by kof_debug_frame.
 *  - RDP: the RDP's own busy counter (DP_BUSY, RCP clock 62.5 MHz), its increase between two frames: exact.
 *  - RSP: the RSP has no busy counter. A 10 kHz timer reads SP_STATUS (halted = idle: rspq halts when it has no
 *    work) and counts the samples it was running: busy time = samples x 100 us, so each frame's figure has a
 *    resolution of 100 us (+-1 sample). Stated as such on screen ("RSP~").
 *  - TOT: from the end of the previous frame's CPU work to the end of this one's, or to the first RDP interrupt
 *    (SYNC_FULL: the RDP really finished) after it if that comes later.
 *  - FPS: pictures shown (display_show) in the last 60 VI fields x 59.18 / 60. REP: VI fields that showed no new
 *    picture (the previous one stayed on screen). LOST: emulated frames whose picture was never shown.
 *  - DRY: VI fields with the audio interface idle (AI_STATUS not busy) after the sound started: a gap.
 *  - RAM: RDRAM in use (memory size - heap free), and its maximum.
 *  - OVH: the time the diagnostic itself takes per frame (its interrupts, its panel, its log), measured.
 * CSV: one row per frame, kept in RAM and written in blocks of DIAG_ROWS / 2 (the rows written in a block's frame
 * carry flag W: their times include the write). */
#include "diag.h"
#include "../audio/ai_clock.h"
#include "bootstage.h"
#include <stdio.h>
#include <string.h>
#include <libdragon.h>

#ifdef KOF_DIAG

#ifndef KOF_GIT
#define KOF_GIT "nogit"
#endif
#define BUDGET_US 16896u                 /* one Neo Geo frame at 59.185606 Hz (docs/PERFORMANCE.md) */
#define DIAG_ROWS 4096
#define SAMPLE_US 100
#define AI_STATUS_REG ((volatile uint32_t *)0xA450000C)   /* AI_STATUS: bit 30 busy (libdragon audio.c) */
#define AI_BUSY (1u << 30)

typedef struct {
    uint32_t frame, tot, cpu, video, audio, rsp, rdp, ram_kb, ovh;
    int32_t ai_lvl;                      /* samples made - samples the AI has consumed (ai_clock_stat); 0 if inactive */
    uint16_t dry, rep;
    uint8_t flags;                       /* 1 W: a CSV block was written in this frame; 2 panel on; 4 RSP sampler off */
} row_t;

enum { M_TOT, M_CPU, M_VIDEO, M_AUDIO, M_RSP, M_RDP, M_N };
static const char *const m_name[M_N] = {"TOT", "CPU", "VID", "AUD", "RSP~", "RDP"};
static uint64_t m_sum[M_N]; static uint32_t m_n[M_N]; static uint32_t m_max[M_N], m_max_frame[M_N], m_cur[M_N];
static uint32_t n_frames, n_over, peak_n;
#define NPEAK 8
static struct { uint32_t frame, us; } peak[NPEAK];

static row_t rows[DIAG_ROWS]; static uint32_t nrows, nflushed;
static bool inited, panel = true, sd_ok, csv_started, sampling = true;
#ifdef DIAG_NO_SD
#define DIAG_SD 0
#else
#define DIAG_SD 1
#endif
static timer_link_t *smp_timer;
#ifdef DIAG_NO_DP
#define DP_BUSY_READ() 0u
#else
#define DP_BUSY_READ() (*DP_BUSY & 0xffffff)
#endif
static char fname[64];

/* interrupt-side counters */
static volatile uint32_t rsp_busy, rsp_samples, fields, field_shows_seen, rep_fields, dry_fields, dp_ints;
static volatile uint32_t t_dp;           /* TICKS_READ at the last DP interrupt */
static volatile uint32_t ovh_ticks;      /* ticks spent in the diagnostic's code (callbacks, frame, panel) */
static uint32_t ovh_panel_ticks, panel_draws;   /* of which drawing the panel, and how many times it was drawn */
static uint32_t smp_cost_t16;            /* one sampling interrupt, entry and exit included, in ticks x 16 (measured) */
static uint32_t ovh_frame0, samples_frame0;
static volatile uint32_t shows;
static volatile bool audio_started;
static uint32_t rsp_busy0, dp_busy0, rep0, dry0, t_end_prev, ram_max_kb, ram_kb;
static uint32_t lost, frames_seen, fps10;
static ai_clock_stat_t ai_cur;
#define NFPSW 60
static uint32_t shows_ring[NFPSW]; static uint32_t fps_i;

static void sample_cb(int ovfl) {
    (void)ovfl;               /* its cost is counted whole, by calibrate() */
    rsp_samples++;
    if (!(*SP_STATUS & SP_STATUS_HALTED)) rsp_busy++;
}
static void vi_cb(void) {
    uint32_t t0 = TICKS_READ();
    fields++;
    if (shows == field_shows_seen) rep_fields++;
    field_shows_seen = shows;
    shows_ring[fps_i++ % NFPSW] = shows;
    /* the sound has started once the AI was seen busy; from then on a field with the AI idle is a gap */
    if (*AI_STATUS_REG & AI_BUSY) audio_started = true;
    else if (audio_started) dry_fields++;
    ovh_ticks += TICKS_READ() - t0;
}
static void dp_cb(void) { t_dp = TICKS_READ(); dp_ints++; }

/* the whole cost of one 10 kHz sampling interrupt on this console (exception entry and exit, the timer list, the
 * callback, the cache lines it evicts): the same fixed loop timed with the timer stopped and running */
static uint32_t spin_ticks(void) {
    volatile uint32_t x = 0; uint32_t t0 = TICKS_READ();
    for (int i = 0; i < 400000; i++) x += (uint32_t)i;
    (void)x;
    return TICKS_READ() - t0;
}
static void calibrate(timer_link_t *t) {
    /* the fastest of three runs each way: another interrupt (VI, audio) falling into a run only makes it slower */
    stop_timer(t);
    uint32_t off = ~0u, on = ~0u, n = 0;
    for (int k = 0; k < 3; k++) { uint32_t x = spin_ticks(); if (x < off) off = x; }
    start_timer(t, TICKS_FROM_US(SAMPLE_US), TF_CONTINUOUS, sample_cb);
    for (int k = 0; k < 3; k++) {
        uint32_t s0 = rsp_samples, x = spin_ticks(), m = rsp_samples - s0;
        if (x < on) { on = x; n = m; }
    }
    smp_cost_t16 = n && on > off ? (uint32_t)(((uint64_t)(on - off) << 4) / n) : 0;
    debugf("DIAG sampler: loop %lu ticks without, %lu with %lu samples: %lu.%02lu us each\n", (unsigned long)off,
           (unsigned long)on, (unsigned long)n, (unsigned long)(TICKS_TO_US(smp_cost_t16) / 16),
           (unsigned long)(TICKS_TO_US(smp_cost_t16 * 100ull) / 16 % 100));
}

/* the console bisection's switches (make KOF_DIAG_NO="-DDIAG_NO_RSP ...", docs/DIAG_N64.md "Etapas de arranque"):
 * DIAG_NO_RSP: no sampling timer (no RSP figure); DIAG_NO_SD: no SD card (the CSV on USB/ISViewer only);
 * DIAG_NO_DP: no DP interrupt handler and no DP_BUSY read (no RDP figure). The stages 0x4N on the screen
 * (src/diag/bootstage.c) say which step of diag_init was reached. */
static void diag_init(void) {
    inited = true;
    BOOTSTAGE(0x41);
    /* (no SD here: the card is opened only by the manual dump, R+C-up held 2 s, out of the game's frames) */
    BOOTSTAGE(0x43);
    debugf("DIAG start commit=%s csv=%s\n", KOF_GIT, DIAG_SD ? "sd on R+C-up dump" : "usb/isviewer");
    register_VI_handler(vi_cb);
#ifndef DIAG_NO_DP
    register_DP_handler(dp_cb);
#endif
    BOOTSTAGE(0x44);
#ifndef DIAG_NO_RSP
    timer_init();
    smp_timer = new_timer(TICKS_FROM_US(SAMPLE_US), TF_CONTINUOUS, sample_cb);
    BOOTSTAGE(0x45);
    calibrate(smp_timer);
#else
    sampling = false;
#endif
    BOOTSTAGE(0x46);
    ovh_frame0 = ovh_ticks; samples_frame0 = rsp_samples;
    rsp_busy0 = rsp_busy; dp_busy0 = DP_BUSY_READ(); t_end_prev = TICKS_READ();
    BOOTSTAGE(0x47);
}

/* the manual dump's CSV (R+C-up held 2 s): the SD card is opened, the rows kept in RAM since the last dump (the last
 * DIAG_ROWS at most) written and the file closed, all in that one frame (which the dump flags) and never in another:
 * no frame of the game waits on the card, and without a card (or with DIAG_NO_SD) the log is the USB/ISViewer one */
static bool sd_tried;
static void sd_dump(const char *summary_line) {
#if DIAG_SD
    BOOTSTAGE(0x48);
    if (!sd_tried) { sd_tried = true; sd_ok = debug_init_sdfs("sd:/", -1); snprintf(fname, sizeof fname, "sd:/pulstar_diag_%s.csv", KOF_GIT); }
    BOOTSTAGE(0x49);
    if (!sd_ok) return;
    bool fresh = !csv_started;
    FILE *f = fopen(fname, fresh ? "w" : "a");
    if (!f) { sd_ok = false; return; }
    if (fresh) { csv_started = true; fprintf(f, "# pulstar diag %s, budget %u us\nframe,tot_us,cpu_us,video_us,audio_us,rsp_us,rdp_us,ram_kb,dry_fields,rep_fields,flags,ovh_us,ai_lvl\n", KOF_GIT, BUDGET_US); }
    uint32_t from = nrows - nflushed > DIAG_ROWS ? nrows - DIAG_ROWS : nflushed;
    static char buf[96 * 256]; int w = 0;
    for (uint32_t i = from; i < nrows; i++) {
        const row_t *r = &rows[i % DIAG_ROWS];
        w += snprintf(buf + w, sizeof buf - (size_t)w, "%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%u,%u,%u,%lu,%ld\n", (unsigned long)r->frame,
                      (unsigned long)r->tot, (unsigned long)r->cpu, (unsigned long)r->video, (unsigned long)r->audio,
                      (unsigned long)r->rsp, (unsigned long)r->rdp, (unsigned long)r->ram_kb, r->dry, r->rep, r->flags, (unsigned long)r->ovh, (long)r->ai_lvl);
        if (w > (int)sizeof buf - 96) { fwrite(buf, 1, (size_t)w, f); w = 0; }
    }
    if (w) fwrite(buf, 1, (size_t)w, f);
    fprintf(f, "%s", summary_line);
    fclose(f);
    nflushed = nrows;
    BOOTSTAGE(0x4C);
#else
    (void)summary_line;
#endif
}

static void summary(const char *why, bool dump) {
    char p[NPEAK * 20 + 1]; int w = 0; p[0] = 0;
    for (uint32_t i = 0; i < peak_n; i++) w += snprintf(p + w, sizeof p - (size_t)w, " %lu:%lu", (unsigned long)peak[i].frame, (unsigned long)peak[i].us);
    debugf("DIAG %s commit=%s frames=%lu over=%lu lost=%lu rep=%lu dry=%lu ram_max_kb=%lu", why, KOF_GIT, (unsigned long)n_frames,
           (unsigned long)n_over, (unsigned long)lost, (unsigned long)rep_fields, (unsigned long)dry_fields, (unsigned long)ram_max_kb);
    if (ai_cur.len) debugf(" ai_lvl=%ld ai877=%lu/%lu", (long)rows[(nrows - 1) % DIAG_ROWS].ai_lvl, (unsigned long)ai_cur.slow, (unsigned long)ai_cur.starts);
    for (int m = 0; m < M_N; m++)
        debugf(" %s=%lu/%lu@%lu", m_name[m], (unsigned long)(m_n[m] ? m_sum[m] / m_n[m] : 0), (unsigned long)m_max[m], (unsigned long)m_max_frame[m]);
    debugf(" peaks%s\n", p);
    if (dump) {
        static char line[NPEAK * 20 + 128];
        snprintf(line, sizeof line, "# %s frames=%lu over=%lu lost=%lu peaks%s\n", why, (unsigned long)n_frames, (unsigned long)n_over, (unsigned long)lost, p);
        sd_dump(line);
    }
}

void diag_frame(uint64_t frame_no, uint32_t frame_us, uint32_t cpu_us, uint32_t video_us, uint32_t audio_us) {
    (void)frame_us;
    BOOTSTAGE(0x40);
    if (!inited) diag_init();
    uint32_t t0 = TICKS_READ();
    /* this frame: from the previous frame's end to now, or to the RDP's finish after the previous end if later */
    uint32_t end = t0;
    if ((int32_t)(t_dp - t_end_prev) > 0 && (int32_t)(t_dp - end) > 0) end = t_dp;
    uint32_t tot = TICKS_TO_US(end - t_end_prev);
    t_end_prev = t0;
    uint32_t rb = rsp_busy, db = DP_BUSY_READ();
    uint32_t rsp = (rb - rsp_busy0) * SAMPLE_US, rdp = (uint32_t)(((db - dp_busy0) & 0xffffff) * 2ull / 125);   /* 62.5 MHz */
    rsp_busy0 = rb; dp_busy0 = db;
    frames_seen++;
    lost = frames_seen > shows ? frames_seen - shows : 0;
    if ((n_frames & 63) == 0) {
        heap_stats_t h; sys_get_heap_stats(&h);
        ram_kb = (uint32_t)((get_memory_size() - (h.total - h.used)) >> 10);
        if (ram_kb > ram_max_kb) ram_max_kb = ram_kb;
    }
    uint32_t v[M_N] = {tot, cpu_us, video_us, audio_us, rsp, rdp};
    for (int m = 0; m < M_N; m++) {
        if (m == M_RSP && !sampling) { m_cur[m] = 0; continue; }     /* sampler stopped: no figure */
        m_cur[m] = v[m]; m_sum[m] += v[m]; m_n[m]++;
        if (v[m] > m_max[m]) { m_max[m] = v[m]; m_max_frame[m] = (uint32_t)frame_no; }
    }
    n_frames++;
    if (tot > BUDGET_US) {
        n_over++;
        /* the NPEAK slowest frames, slowest first */
        uint32_t i = peak_n < NPEAK ? peak_n++ : NPEAK - 1;
        if (i < NPEAK - 1 || tot > peak[i].us) {
            peak[i].frame = (uint32_t)frame_no; peak[i].us = tot;
            for (; i > 0 && peak[i].us > peak[i - 1].us; i--) { __typeof__(peak[0]) x = peak[i]; peak[i] = peak[i - 1]; peak[i - 1] = x; }
        }
    }
    {
        uint32_t a = shows_ring[fps_i % NFPSW], b = shows_ring[(fps_i + NFPSW - 1) % NFPSW];
        fps10 = fields >= NFPSW ? (uint32_t)((b - a) * 59185ull / (NFPSW - 1) / 100) : 0;
    }
    row_t *r = &rows[nrows % DIAG_ROWS];
    /* the AI's level: the samples the logic has made (2816 / 3 per Neo Geo frame, from power-on) minus those the AI
     * has consumed; with the clock locked (src/audio/ai_clock.c) it keeps within a bound, without drifting */
    ai_clock_stat_t as; ai_clock_stat(&as);
    int32_t lvl = as.len ? (int32_t)((int64_t)(frame_no * 2816u / 3u) - (int64_t)as.played) : 0;
    ai_cur = as;
    *r = (row_t){(uint32_t)frame_no, tot, cpu_us, video_us, audio_us, rsp, rdp, ram_kb, 0, lvl,
                 (uint16_t)(dry_fields - dry0), (uint16_t)(rep_fields - rep0), (uint8_t)((panel ? 2 : 0) | (sampling ? 0 : 4))};
    dry0 = dry_fields; rep0 = rep_fields;
    nrows++;
    /* pad 1, only the buttons that do not reach the Neo Geo (L, R, C-up; src/kof_main.c read_pads), away from the DEBUG
     * mode's L+R and L+C-up: R + C-up tapped (released within 2 s) shows or hides the panel, held 2 s writes the
     * log now; L tapped alone stops or restarts the RSP sampler (to compare the CPU times without its interrupts) */
    joypad_buttons_t jb = joypad_get_buttons(JOYPAD_PORT_1);
    static uint32_t rc_held; static bool l_alone, l_prev;
    bool rc = jb.r && jb.c_up && !jb.l, now_dump = false;
    if (rc) { if (++rc_held == 120) now_dump = true; }
    else { if (rc_held && rc_held < 120) panel = !panel; rc_held = 0; }
    if (jb.l && !l_prev) l_alone = true;
    if (jb.l && (jb.r || jb.c_up || jb.c_down || jb.c_left || jb.c_right || jb.a || jb.b || jb.z || jb.start)) l_alone = false;
    if (!jb.l && l_prev && l_alone) {
        sampling = !sampling;
#ifdef DIAG_NO_RSP
        sampling = false;
#endif
        if (sampling && smp_timer) start_timer(smp_timer, TICKS_FROM_US(SAMPLE_US), TF_CONTINUOUS, sample_cb); else if (smp_timer) stop_timer(smp_timer);
    }
    l_prev = jb.l;
    if (now_dump) r->flags |= 1;
    if ((n_frames && n_frames % 3600 == 0) || now_dump) summary(now_dump ? "dump" : "every3600", now_dump);
    ovh_ticks += TICKS_READ() - t0;
    /* this frame's overhead: the diagnostic's code since the last row (the previous picture's panel included) and
     * its sampling interrupts at their measured cost (the sampling callback is counted only there) */
    uint32_t oc = ovh_ticks, sc = rsp_samples, ns = sc - samples_frame0;
    r->ovh = TICKS_TO_US((oc - ovh_frame0) + (uint32_t)(((uint64_t)ns * smp_cost_t16) >> 4)) ;
    ovh_frame0 = oc; samples_frame0 = sc;
}

/* The panel: its text is rendered every PANEL_EVERY pictures into a 1-bit mask (cached); each picture writes the
 * box from the mask into the frame buffer, two pixels per 64-bit store. */
#define PANEL_W 256
#define PANEL_LINES 14
#define PANEL_H (9 * PANEL_LINES + 3)
#define PANEL_EVERY 15
static uint8_t pmask[PANEL_H][PANEL_W / 8];
static uint32_t lbuf[8 * PANEL_W] __attribute__((aligned(16)));

static void panel_text(void) {
    static uint32_t pnl_shown, all_shown, pnl0, pd0, nr0;
    if (nrows - nr0 >= 30) {
        uint64_t a = 0; for (uint32_t i = nr0; i < nrows; i++) a += rows[i % DIAG_ROWS].ovh;
        all_shown = (uint32_t)(a / (nrows - nr0)); /* PANEL per drawing (per picture shown), not per emulated frame: with pictures skipped the same
         * drawing read as half its cost */
        pnl_shown = panel_draws != pd0 ? TICKS_TO_US(ovh_panel_ticks - pnl0) / (panel_draws - pd0) : 0;
        pnl0 = ovh_panel_ticks; pd0 = panel_draws; nr0 = nrows;
    }
    char l[PANEL_LINES][44]; int k = 0;
    snprintf(l[k++], 44, "DIAG %s F%lu", KOF_GIT, (unsigned long)rows[(nrows - 1) % DIAG_ROWS].frame);
    snprintf(l[k++], 44, "FPS %2lu.%lu REP %lu LOST %lu", (unsigned long)(fps10 / 10), (unsigned long)(fps10 % 10), (unsigned long)rep_fields, (unsigned long)lost);
    snprintf(l[k++], 44, "      now   avg   max @frame");
    for (int m = 0; m < M_N; m++)
        snprintf(l[k++], 44, "%-4s %5lu %5lu %6lu %lu", m_name[m], (unsigned long)m_cur[m], (unsigned long)(m_n[m] ? m_sum[m] / m_n[m] : 0),
                 (unsigned long)m_max[m], (unsigned long)m_max_frame[m]);
    snprintf(l[k++], 44, "OVER %lu/%lu DRY %lu", (unsigned long)n_over, (unsigned long)n_frames, (unsigned long)dry_fields);
    snprintf(l[k++], 44, "RAM %luK max %luK", (unsigned long)ram_kb, (unsigned long)ram_max_kb);
    if (ai_cur.len) snprintf(l[k++], 44, "AI %ld 877:%lu/%lu", (long)rows[(nrows - 1) % DIAG_ROWS].ai_lvl, (unsigned long)ai_cur.slow, (unsigned long)ai_cur.starts);
    else snprintf(l[k++], 44, "AI clock off");
    snprintf(l[k++], 44, "OVH %luus PANEL %luus", (unsigned long)all_shown, (unsigned long)pnl_shown);
    snprintf(l[k++], 44, "LOG %s%s", !DIAG_SD ? "USB" : !sd_tried ? "USB, SD R+C-UP" : sd_ok ? "SD" : "USB, NO SD", sampling ? "" : "  RSP OFF");
    memset(pmask, 0, sizeof pmask);
    surface_t ls = surface_make(lbuf, FMT_RGBA32, PANEL_W, 8, PANEL_W * 4);
    graphics_set_color(0xffffffffu, 0);
    for (int i = 0; i < k; i++) {
        memset(lbuf, 0, sizeof lbuf);
        graphics_draw_text(&ls, 2, 0, l[i]);
        for (int y = 0; y < 8; y++) {
            uint8_t *m = pmask[2 + 9 * i + y];
            for (int x = 0; x < PANEL_W; x++) if (lbuf[y * PANEL_W + x]) m[x >> 3] |= (uint8_t)(0x80 >> (x & 7));
        }
    }
}

void diag_show(surface_t *fb) {
    BOOTSTAGE(0x4A);
    uint32_t t0 = TICKS_READ();
    shows++;
    if (panel && inited && fb) {
        static uint32_t since = PANEL_EVERY;
        if (++since >= PANEL_EVERY) { since = 0; panel_text(); }
        const int x0 = 8, y0 = 10;
        if (surface_get_format(fb) == FMT_RGBA32 && fb->width >= x0 + PANEL_W && fb->height >= y0 + PANEL_H) {
            static const uint64_t two[4] = {0x000000ff000000ffull, 0x000000ffffffffffull, 0xffffffff000000ffull, 0xffffffffffffffffull};
            for (int y = 0; y < PANEL_H; y++) {
                uint64_t *d = (uint64_t *)((uint8_t *)fb->buffer + (y0 + y) * fb->stride + x0 * 4);
                const uint8_t *m = pmask[y];
                for (int b = 0; b < PANEL_W / 8; b++, d += 4) {
                    uint32_t v = m[b];
                    d[0] = two[v >> 6]; d[1] = two[(v >> 4) & 3]; d[2] = two[(v >> 2) & 3]; d[3] = two[v & 3];
                }
            }
        } else if (fb->width >= x0 + PANEL_W && fb->height >= y0 + PANEL_H) {        /* 16-bit */
            for (int y = 0; y < PANEL_H; y++) {
                uint16_t *d = (uint16_t *)((uint8_t *)fb->buffer + (y0 + y) * fb->stride) + x0;
                for (int x = 0; x < PANEL_W; x++) d[x] = (pmask[y][x >> 3] & (0x80 >> (x & 7))) ? 0xffffu : 0x0001u;
            }
        }
        ovh_panel_ticks += TICKS_READ() - t0; panel_draws++;
    }
    ovh_ticks += TICKS_READ() - t0;
    BOOTSTAGE(0x4B);
}

#endif /* KOF_DIAG */
