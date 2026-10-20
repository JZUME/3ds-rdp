/*
 * Drawing on the lower screen (T12): filled rectangles and text in the
 * console's 8 x 8 font, straight into the rotated RGB565 framebuffer.
 */
#include <string.h>

#include "ui_draw.h"

/* Arrows drawn here, not taken from the font: rows top to bottom, the high bit on the left. */
static const u8 s_arrows[4][UI_CHAR_H] = {
	{ 0x18, 0x3C, 0x7E, 0xFF, 0x18, 0x18, 0x18, 0x00 }, /* 0x18 up */
	{ 0x18, 0x18, 0x18, 0xFF, 0x7E, 0x3C, 0x18, 0x00 }, /* 0x19 down */
	{ 0x10, 0x18, 0x1C, 0xFE, 0x1C, 0x18, 0x10, 0x00 }, /* 0x1A right */
	{ 0x10, 0x30, 0x70, 0xFE, 0x70, 0x30, 0x10, 0x00 }, /* 0x1B left */
};

static int clip(int value, int max)
{
	return value < 0 ? 0 : (value > max ? max : value);
}

void ui_fill(u16 *fb, int x0, int y0, int x1, int y1, u16 color)
{
	x0 = clip(x0, UI_W);
	x1 = clip(x1, UI_W);
	y0 = clip(y0, UI_H);
	y1 = clip(y1, UI_H);
	for (int x = x0; x < x1; x++) {
		u16 *dst = &fb[x * UI_H + (UI_H - y1)];

		for (int y = y0; y < y1; y++) {
			*dst++ = color;
		}
	}
}

static const u8 *glyph(unsigned char c)
{
	const ConsoleFont *font = &consoleGetDefault()->font;

	if (c >= 0x18 && c <= 0x1B) {
		return s_arrows[c - 0x18];
	}
	if (c < font->asciiOffset || c - font->asciiOffset >= font->numChars) {
		c = '?';
	}
	return font->gfx + UI_CHAR_H * (c - font->asciiOffset);
}

void ui_text(u16 *fb, int x, int y, int x1, const char *text, u16 color)
{
	x1 = clip(x1, UI_W);
	for (const unsigned char *p = (const unsigned char *)text; *p != '\0'; p++, x += UI_CHAR_W) {
		const u8 *rows = glyph(*p);

		for (int col = 0; col < UI_CHAR_W; col++) {
			int px = x + col;

			if (px < 0 || px >= x1) {
				continue;
			}
			for (int row = 0; row < UI_CHAR_H; row++) {
				int py = y + row;

				if (py >= 0 && py < UI_H && (rows[row] & (0x80 >> col))) {
					fb[px * UI_H + (UI_H - 1 - py)] = color;
				}
			}
		}
	}
}

int ui_text_width(const char *text)
{
	return (int)strlen(text) * UI_CHAR_W;
}

void ui_text_centred(u16 *fb, int x0, int y0, int x1, int y1, const char *text, u16 color)
{
	int x = x0 + (x1 - x0 - ui_text_width(text) + 1) / 2;

	ui_text(fb, x < x0 ? x0 : x, y0 + (y1 - y0 - UI_CHAR_H + 1) / 2, x1, text, color);
}
