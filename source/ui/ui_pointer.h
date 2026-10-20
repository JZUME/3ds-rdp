#ifndef UI_UI_POINTER_H
#define UI_UI_POINTER_H

/*
 * The lower-screen pointer (T11): the Trackpad and Touch tabs. Private to
 * source/ui/: ui.c owns the screen and hands it the touches while one of
 * them is shown. No libctru calls of its own (tests/view-host builds it on
 * Linux with the real view).
 */

#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

#include "rdp/region.h"

typedef enum {
	POINTER_TRACKPAD, /* relative, like a laptop's trackpad */
	POINTER_TOUCH,    /* absolute: a copy of the top screen, touched where it shows something */
} pointer_mode;

/* Below the tab bar: the rest of the lower screen. */
void pointer_draw(u16 *fb, int top, pointer_mode mode);

/* A touch began, moved or held, or ended. Coordinates are screen pixels. */
void pointer_touch_start(pointer_mode mode, int x, int y, int top, u64 now_ms);
void pointer_touch_held(int x, int y, u64 now_ms);
void pointer_touch_end(u64 now_ms);

/* The tab was left: release whatever the stylus holds down. */
void pointer_cancel(void);

void pointer_enable(bool enabled);

/* Changes whenever something drawn would change. */
u32 pointer_generation(void);

/*
 * Touch: the viewport's rectangles that changed (row-major, 400 pixels a
 * row; rectangles in its pixels) copied into the lower screen's copy of it.
 * All of it once the page has been drawn again.
 */
void pointer_mirror(u16 *fb, int top, const u16 *viewport, const rdp_rect *rects, size_t count);

/*
 * The copy: 320 x 192 below the tab bar, the top screen at four fifths.
 * Copy pixel (u, v) shows, and a touch there means, top-screen pixel
 * (pointer_top_x(u), pointer_top_y(v)).
 */
#define POINTER_MIRROR_W 320
#define POINTER_MIRROR_H 192

int pointer_top_x(int u);
int pointer_top_y(int v);

#endif
