#ifndef UI_UI_HOSTS_H
#define UI_UI_HOSTS_H

/*
 * The Hosts tab (T13): the connection profiles, and buttons to add, edit,
 * delete and connect to them and to forget a saved certificate. Private to
 * source/ui/: ui.c owns the screen. The public calls are in ui/ui.h.
 */

#include <3ds.h>
#include <stdbool.h>

/* Load PROFILES_PATH, or make the first profile from the T02 harness's old host and port. */
void hosts_init(void);

/* Below the tab bar: the rest of the lower screen. */
void hosts_draw(u16 *fb, int top);

/* A touch began on the tab, in screen pixels. */
void hosts_touch(int x, int y, int top);

/* Changes whenever something drawn would change, including a connection starting or ending. */
u32 hosts_generation(void);

#endif
