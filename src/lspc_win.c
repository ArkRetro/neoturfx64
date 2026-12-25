/* kof_main.c's live band sinks (NHW_LIVE), apart from kof_main so that they go into .text.0hot with lspc_build_path,
 * which calls them for every sprite, and rdp_lspc_run/rdp_lspc_job, which they call (tools/icache_layout_game.sh
 * TOGETHER: kof_main's code is not placed for the I-cache, and lspc_win_job took the lines of lspc_build_path's loop,
 * 45 000 fills in the frames 6181-6300 of chain_play_s1). The same code as kof_main.c had (win_run, win_job). */
#include "lspc_win.h"
#include "rdp_lspc.h"
#ifdef NHW_LIVE
/* a live band's records: only those of its rows (live_band: one band can be a row, and each band is the whole
 * picture's build). A run with none of the rows goes; a job with none of their lines goes out invisible (it then
 * only ends the sprite's open run, as rsp_rects.S takes an off-screen job). The rows drawn are the band's
 * (rdp_lspc_draw_rows), so what goes was not drawn */
int lspc_win_r0, lspc_win_r1;
#define WIN_RUNS 64
LSPC_HOT bool lspc_win_run(void *ctx, const lspc_run_t *u, int n) {
    lspc_run_t b[WIN_RUNS] __attribute__((uninitialized)); int k = 0;
    for (int i = 0; i < n; i++) {
        if (u[i].line1 < lspc_win_r0 + LSPC_FIRST_LINE || u[i].line0 >= lspc_win_r1 + LSPC_FIRST_LINE) continue;   /* (lines inclusive) */
        b[k++] = u[i];
        if (k == WIN_RUNS) { if (!rdp_lspc_run(ctx, b, k)) return false; k = 0; }
    }
    return !k || rdp_lspc_run(ctx, b, k);
}
/* (not in .text.0hot: lspc.c's item_job does what it does for the jobs it takes) */
bool lspc_win_job(void *ctx, const lspc_job_t *j) {
    if (j && j->visible && (j->s1 <= lspc_win_r0 + LSPC_FIRST_LINE || j->s0 >= lspc_win_r1 + LSPC_FIRST_LINE)) {
        lspc_job_t q = *j; q.visible = false; q.ntiles = 0;
        return rdp_lspc_jobs(ctx, &q);
    }
    return rdp_lspc_jobs(ctx, j);
}
#endif
