#ifndef UI_UI_CLIP_H
#define UI_UI_CLIP_H

/*
 * The Clip tab (T15): the session's clipboard, plain text only. Private to
 * source/ui/: ui.c owns the screen. The backend is rdp_clip_*() in
 * rdp/rdp.h.
 */

#include <3ds.h>

/* Below the tab bar: the rest of the lower screen. */
void clip_draw(u16 *fb, int top);

/* A touch began on the tab, in screen pixels. */
void clip_touch(int x, int y, int top);

/* The tab is left (also when the session ends): its copy of the host's text is wiped. */
void clip_leave(void);

/* Changes whenever something drawn would change; polls the backend. */
u32 clip_generation(void);

#endif
