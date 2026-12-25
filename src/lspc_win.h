/* A live band's window of the sprite path's records (NHW_LIVE; kof_main.c band_build, src/lspc_win.c). */
#ifndef LSPC_WIN_H
#define LSPC_WIN_H
#include "lspc.h"
/* the band's rows [lspc_win_r0, lspc_win_r1) (the picture's numbering, from 0) */
extern int lspc_win_r0, lspc_win_r1;
/* lspc_build_path's sinks for the band: lspc_win_run gives rdp_lspc_run only the runs with a line among the rows,
 * lspc_win_job gives rdp_lspc_jobs a job with none of their lines as an invisible one */
bool lspc_win_run(void *ctx, const lspc_run_t *u, int n);
bool lspc_win_job(void *ctx, const lspc_job_t *j);
#endif
