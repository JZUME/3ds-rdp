#ifndef RDP_RDP_VIEW_H
#define RDP_RDP_VIEW_H

/*
 * Desktop view (T08): the session's viewport on the top screen, the 3DS
 * buttons as pointer and keyboard input, and the session panel on the
 * bottom screen. Main thread only; rdp_probe.c drives it.
 */

#include "rdp/rdp.h"

/* A new session: pointer to the centre, statistics cleared. */
void rdp_view_reset(void);

/*
 * Show or hide the desktop. Showing redraws the whole top screen at the
 * next frame. Hiding releases any button or key still held on the host
 * and clears the top screen for the console.
 */
void rdp_view_show(bool shown);
bool rdp_view_shown(void);

/* Once a frame while shown: buttons to input, then the changed pixels and the cursor to the screen. */
void rdp_view_frame(const rdp_status *st, u32 down, u32 held, u32 up);

/* Bottom-screen panel, redrawn every few frames (force: now). */
void rdp_view_panel(const rdp_status *st, bool force);
void rdp_view_panel_clear(void);

/* Session over: log the presentation and latency figures. */
void rdp_view_report(void);

#endif
