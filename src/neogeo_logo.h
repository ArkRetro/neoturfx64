#ifndef KOF_NEOGEO_LOGO_H
#define KOF_NEOGEO_LOGO_H
#include <stdbool.h>
/* Native 3D NEOGEO boot logo with the eyecatch jingle (docs/LOGO_NEOGEO.md).
 * The mesh (rom:/neogeo-logo.mesh) and jingle (rom:/neogeo-jingle.wav64) are
 * private assets built by tools/build_neogeo_logo.py; without them the logo is
 * skipped and this returns false. Needs rdpq, display and joypad started, and
 * the AI closed (it plays the jingle on its own stream and closes it).
 * Start (pressed edge) skips it. Ends on black. */
bool kof_neogeo_logo(void);
/* Optional work run in each logo frame's spare time, after the frame is
 * submitted: called until it returns false; it must return false before the
 * next vertical blank. NULL: none. */
void kof_neogeo_logo_set_idle(bool (*idle)(void));
/* the RSP's lost wakeup woken at each vertical blank (src/logo_credit.c); kof_rsp_kicks: the times, since power-on */
#include <stdint.h>
void kof_rsp_watch_init(void);
extern uint32_t kof_rsp_kicks;
#endif
