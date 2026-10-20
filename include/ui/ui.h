#ifndef UI_UI_H
#define UI_UI_H

#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

#include "rdp/region.h"

/*
 * The lower screen (T12, T11): four tabs, picked by touching the tab bar.
 *
 * - Keys (the default): a PC keyboard, US ANSI layout, on two pages, sent
 *   to the remote desktop as scancodes, with sticky modifiers.
 * - Pad: a trackpad with Left and Right buttons for the remote pointer.
 * - Touch: a copy of the top screen; touching it points and clicks there.
 * - Logs: the session panel and the diag log (T08). While another tab is
 *   shown they go on printing off-screen and come back whole.
 *
 * Main thread only.
 */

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

/*
 * The top screen was drawn from the viewport (row-major, 400 pixels a row):
 * the Touch tab copies the rectangles that changed (T11). rdp_view.c calls
 * it every frame while it holds the viewport.
 */
void ui_touch_mirror(const u16 *viewport, const rdp_rect *rects, size_t count);

#endif
