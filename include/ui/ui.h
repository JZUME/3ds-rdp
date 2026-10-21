#ifndef UI_UI_H
#define UI_UI_H

#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

#include "config/profiles.h"
#include "config/settings.h"
#include "rdp/region.h"

/*
 * The lower screen (T12, T11, T13, T15): tabs picked by touching the tab
 * bar. Choosing a host shows Hosts, Settings and Logs; a connection, from
 * its start until it is closed, Keys, Pad, Touch, Clip and Logs. Each
 * change goes back to the first of them.
 *
 * - Keys: a PC keyboard, US ANSI layout, on two pages, sent to the remote
 *   desktop as scancodes, with sticky modifiers.
 * - Pad: a trackpad with Left and Right buttons for the remote pointer.
 * - Touch: a copy of the top screen; touching it points and clicks there.
 * - Clip: the clipboard, plain text either way, only when asked (T15).
 * - Logs: the session panel and the diag log (T08). While another tab is
 *   shown they go on printing off-screen and come back whole.
 * - Hosts (shown at start, T13): the connection profiles.
 * - Settings: the CPU speed, default desktop size, logging to the SD card,
 *   the clipboard channel, and Help (version, model, screens, libraries).
 *
 * Main thread only.
 */

/*
 * First, after platform_init() and before diag_init(): load SETTINGS_PATH,
 * set the CPU speed and whether diag_init() opens the log file.
 */
void ui_settings_init(void);

/* The settings as the Settings tab last set them. */
const app_settings *ui_settings(void);

/* The desktop size to ask for: the profile's, or the Settings tab's if the profile's is "default". */
void ui_profile_desktop(const profile *p, u16 *width, u16 *height);
/* "800x480", or "default 400x240". */
const char *ui_profile_size_name(const profile *p);

/* After net_init(): the first profile may come from the T02 harness's old settings. */
void ui_init(void);

/* Once a frame, with the frame's buttons: the tab bar and the keyboard read the touchscreen. */
void ui_update(u32 down, u32 held);

/* Draw the whole lower screen again, after something else drew over it (the system keyboard). */
void ui_redraw(void);

/*
 * Keys and the pointer tabs reach the host only while the desktop is shown
 * (rdp_view.c). Turning them off releases a held key, every modifier and
 * any button the stylus holds on the host first.
 */
void ui_input_enable(bool enabled);

/* A click or a D-pad key has ended: modifiers latched for one key are released. */
void ui_keyboard_used(void);

/* --- Connection profiles (T13), kept by the Hosts tab ------------------------ */

/* The selected profile; NULL if there is none yet. */
const profile *ui_profile(void);
size_t ui_profile_index(void);
size_t ui_profile_count(void);

/* Select the next (+1) or previous (-1) profile. Not while connected. */
void ui_profile_step(int step);

/* The system keyboard for the selected profile's host (a new profile if there is none) or port. */
void ui_profile_edit_host(void);
void ui_profile_edit_port(void);

/* Connect was touched since the last call. */
bool ui_connect_requested(void);

/* The TCP connect timeout for a connection. */
u32 ui_connect_timeout_ms(void);

/* --- The top screen while choosing a host (no connection) -------------------- */

/* Below the status header: the selected profile and the buttons. */
void ui_top_draw(void);

/* X and Y edit the selected profile's host and port; Up and Down select one. */
void ui_top_update(u32 keys_down);

/*
 * The top screen was drawn from the viewport (row-major, 400 pixels a row):
 * the Touch tab copies the rectangles that changed (T11). rdp_view.c calls
 * it every frame while it holds the viewport.
 */
void ui_touch_mirror(const u16 *viewport, const rdp_rect *rects, size_t count);

#endif
