#ifndef UI_UI_DRAW_H
#define UI_UI_DRAW_H

/*
 * Drawing on the lower screen's framebuffer (T12). Private to source/ui/.
 *
 * The framebuffer is RGB565 and rotated like the top screen's: 240 pixels
 * a column, 320 columns, pixel (x, y) of the screen at x * 240 + 239 - y.
 * Rectangles are [x0, x1) x [y0, y1) in screen pixels and are clipped to
 * the screen.
 */

#include <3ds.h>

#define UI_W 320
#define UI_H 240

#define UI_RGB(r, g, b) ((u16)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))

/*
 * Characters are 8 x 8, in the console's own font. 0x18 to 0x1B are the
 * arrows up, down, right and left, as in code page 437.
 */
#define UI_CHAR_W 8
#define UI_CHAR_H 8

void ui_fill(u16 *fb, int x0, int y0, int x1, int y1, u16 color);

/* Text in one colour over what is there, cut off at x1. */
void ui_text(u16 *fb, int x, int y, int x1, const char *text, u16 color);
int ui_text_width(const char *text);

/* Centred in the rectangle. */
void ui_text_centred(u16 *fb, int x0, int y0, int x1, int y1, const char *text, u16 color);

#endif
