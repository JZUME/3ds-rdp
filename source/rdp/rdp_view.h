#ifndef RDP_RDP_VIEW_H
#define RDP_RDP_VIEW_H

/*
 * Desktop view (T08, T09, T10, T11): the session's viewport on the top
 * screen, the 3DS buttons and the lower-screen pointer (rdp_touch_*() in
 * rdp/rdp.h) as pointer and keyboard input, and the session panel on the
 * bottom screen. Main thread only; rdp_session.c drives it.
 */

#include "rdp/rdp.h"

/*
 * How the viewport reaches the screen (T09). dirty is the default; the
 * others are there to compare it with. The mode is kept across sessions.
 */
typedef enum {
	RDP_RENDER_DIRTY, /* only the tiles that changed, and the cursor's */
	RDP_RENDER_CHECK, /* dirty, then the whole screen compared with the viewport: stale pixels are counted and repaired */
	RDP_RENDER_BOX,   /* one bounding box of the changed tiles a frame, as T08 did */
	RDP_RENDER_FULL,  /* the whole viewport and the cursor every frame: simple and known to be correct */
	RDP_RENDER_COUNT,
} rdp_render_mode;

void rdp_view_cycle_render(void);
rdp_render_mode rdp_view_render(void);
const char *rdp_view_render_name(rdp_render_mode mode);

/*
 * Fit or one to one (T10): Y on the desktop switches. Kept across sessions;
 * one to one, the shown part of the desktop follows the pointer.
 */
rdp_zoom rdp_view_zoom(void);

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
