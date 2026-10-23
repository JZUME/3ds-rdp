#ifndef UI_UI_SETTINGS_H
#define UI_UI_SETTINGS_H

/*
 * The Settings tab: the CPU speed, the default desktop size, logging to
 * the SD card, saved passwords, and Help. Private to source/ui/: ui.c owns
 * the screen. The public calls are in ui/ui.h.
 */

#include <3ds.h>

/* Log what ui_settings_init() loaded, once the log is open. */
void settings_log(void);

/* Below the tab bar: the rest of the lower screen. */
void settings_draw(u16 *fb, int top);

/* A touch began on the tab, in screen pixels. */
void settings_touch(int x, int y, int top);

/*
 * The frame's buttons while the tab is shown: Up and Down select a row, A
 * presses it, Left and Right step the CPU or desktop size, B cancels.
 */
void settings_buttons(u32 down);

/* The tab is left: Help goes back to the settings. */
void settings_leave(void);

/* Changes whenever something drawn would change. */
u32 settings_generation(void);

#endif
