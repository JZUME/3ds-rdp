#ifndef UI_UI_H
#define UI_UI_H

#include <3ds.h>
#include <stdbool.h>

/*
 * The lower screen (T12): two tabs, picked by touching the tab bar.
 *
 * - Keyboard (the default): a PC keyboard, US ANSI layout, on two pages,
 *   sent to the remote desktop as scancodes, with sticky modifiers.
 * - Logs: the session panel and the diag log (T08). While the keyboard is
 *   shown they go on printing off-screen and come back whole.
 *
 * Main thread only. The trackpad and direct-touch pointer modes (T10, T11)
 * will be further tabs.
 */

void ui_init(void);

/* Once a frame, with the frame's buttons: the tab bar and the keyboard read the touchscreen. */
void ui_update(u32 down, u32 held);

/* Draw the whole lower screen again, after something else drew over it (the system keyboard). */
void ui_redraw(void);

/*
 * Keys reach the host only while the desktop is shown (rdp_view.c). Turning
 * them off releases a held key and every modifier on the host first.
 */
void ui_keyboard_enable(bool enabled);

/* A click or a D-pad key has ended: modifiers latched for one key are released. */
void ui_keyboard_used(void);

#endif
