/*
 * The desktop's place in the viewport and the copy into it (T08, T10): see
 * include/rdp/layout.h. Plain C, no 3DS or FreeRDP dependency.
 */
#include <string.h>

#include "rdp/layout.h"

#define VIEW_W RDP_REGION_WIDTH
#define VIEW_H RDP_REGION_HEIGHT

static int clamp(int value, int low, int high)
{
	return value < low ? low : (value > high ? high : value);
}

rdp_layout rdp_layout_make(int desk_width, int desk_height, rdp_zoom zoom, int pan_x, int pan_y)
{
	rdp_layout l;
	uint32_t w = (uint32_t)desk_width;
	uint32_t h = (uint32_t)desk_height;

	memset(&l, 0, sizeof(l));
	if (desk_width <= 0 || desk_height <= 0) {
		return l;
	}
	l.desk_width = (uint16_t)w;
	l.desk_height = (uint16_t)h;
	l.src_width = (uint16_t)w;
	l.src_height = (uint16_t)h;

	if (w <= VIEW_W && h <= VIEW_H) {
		l.width = (uint16_t)w;
		l.height = (uint16_t)h;
	} else if (zoom == RDP_ZOOM_ONE) {
		/* As much of the desktop as the screen holds, at the top left if one side fits. */
		l.src_width = (uint16_t)(w < VIEW_W ? w : VIEW_W);
		l.src_height = (uint16_t)(h < VIEW_H ? h : VIEW_H);
		l.src_x = (uint16_t)clamp(pan_x, 0, (int)(w - l.src_width));
		l.src_y = (uint16_t)clamp(pan_y, 0, (int)(h - l.src_height));
		l.width = l.src_width;
		l.height = l.src_height;
	} else {
		if (w * VIEW_H >= h * VIEW_W) {
			l.width = VIEW_W;
			l.height = (uint16_t)((h * VIEW_W + w / 2) / w);
		} else {
			l.height = VIEW_H;
			l.width = (uint16_t)((w * VIEW_H + h / 2) / h);
		}
		l.width = l.width ? l.width : 1;
		l.height = l.height ? l.height : 1;
		l.x = (uint16_t)((VIEW_W - l.width) / 2);
		l.y = (uint16_t)((VIEW_H - l.height) / 2);
	}
	return l;
}

bool rdp_layout_equal(const rdp_layout *a, const rdp_layout *b)
{
	return memcmp(a, b, sizeof(*a)) == 0;
}

bool rdp_layout_scaled(const rdp_layout *layout)
{
	return layout->width != layout->src_width || layout->height != layout->src_height;
}

bool rdp_layout_cropped(const rdp_layout *layout)
{
	return layout->src_width < layout->desk_width || layout->src_height < layout->desk_height;
}

static int floor_div(int a, int b)
{
	return a >= 0 ? a / b : -((-a + b - 1) / b);
}

/*
 * Scaled, viewport pixel c averages desktop pixels floor(c * src / view) up
 * to floor((c + 1) * src / view) - 1, so desktop pixel p (from the source's
 * start) is in block floor(((p + 1) * view - 1) / src). Plain p * view / src
 * is one block short whenever a block starts at p (at 1.5x, desktop pixel 1
 * is shown in viewport pixel 1, not 0). One to one, it is p.
 */
static int to_view(int p, int src_start, int src, int view_start, int view)
{
	if (src == 0) {
		return view_start;
	}
	p -= src_start;
	if (src == view) {
		return view_start + p;
	}
	return view_start + floor_div((p + 1) * view - 1, src);
}

int rdp_layout_view_x(const rdp_layout *layout, int p)
{
	return to_view(p, layout->src_x, layout->src_width, layout->x, layout->width);
}

int rdp_layout_view_y(const rdp_layout *layout, int p)
{
	return to_view(p, layout->src_y, layout->src_height, layout->y, layout->height);
}

/* Viewport pixel c (from the desktop's place) shows the block cols[c] to cols[c + 1] - 1: its middle pixel. */
static int to_desk(int v, int src_start, int src, int view_start, int view)
{
	int c;
	int first;
	int end;

	if (src == 0 || view == 0) {
		return -1;
	}
	c = clamp(v - view_start, 0, view - 1);
	if (src == view) {
		return src_start + c;
	}
	first = c * src / view;
	end = (c + 1) * src / view;
	return src_start + (first + end - 1) / 2;
}

int rdp_layout_desk_x(const rdp_layout *layout, int v)
{
	return to_desk(v, layout->src_x, layout->src_width, layout->x, layout->width);
}

int rdp_layout_desk_y(const rdp_layout *layout, int v)
{
	return to_desk(v, layout->src_y, layout->src_height, layout->y, layout->height);
}

void rdp_scaler_setup(rdp_scaler *scaler, const rdp_layout *layout)
{
	const rdp_layout *l = layout;

	scaler->layout = *layout;
	for (uint32_t x = 0; x <= l->width && l->width != 0; x++) {
		scaler->cols[x] = (uint16_t)(l->src_x + x * l->src_width / l->width);
	}
	for (uint32_t y = 0; y <= l->height && l->height != 0; y++) {
		scaler->rows[y] = (uint16_t)(l->src_y + y * l->src_height / l->height);
	}
	scaler->recip[0] = 0;
	for (uint32_t n = 1; n < RDP_SCALER_RECIP_MAX; n++) {
		scaler->recip[n] = 65536 / n;
	}
}

/* Average each viewport pixel's block of desktop pixels, per RGB565 channel. x0..y1 are layout pixels. */
static void scale_block(const rdp_scaler *scaler, const uint8_t *surface, size_t stride, uint32_t x0, uint32_t y0,
	uint32_t x1, uint32_t y1, uint16_t *viewport)
{
	const rdp_layout *l = &scaler->layout;

	for (uint32_t y = y0; y < y1; y++) {
		uint32_t top = scaler->rows[y];
		uint32_t bottom = scaler->rows[y + 1];
		uint16_t *dst = &viewport[(size_t)(l->y + y) * VIEW_W + l->x + x0];

		for (uint32_t x = x0; x < x1; x++) {
			uint32_t left = scaler->cols[x];
			uint32_t right = scaler->cols[x + 1];
			uint32_t n = (right - left) * (bottom - top);
			uint32_t r = 0;
			uint32_t g = 0;
			uint32_t b = 0;
			uint32_t m;

			for (uint32_t sy = top; sy < bottom; sy++) {
				const uint16_t *src = (const uint16_t *)(surface + (size_t)sy * stride) + left;

				for (uint32_t sx = left; sx < right; sx++) {
					uint32_t p = *src++;

					r += p >> 11;
					g += (p >> 5) & 0x3F;
					b += p & 0x1F;
				}
			}
			m = scaler->recip[n < RDP_SCALER_RECIP_MAX ? n : RDP_SCALER_RECIP_MAX - 1];
			*dst++ = (uint16_t)((((r * m + 0x8000) >> 16) << 11) | (((g * m + 0x8000) >> 16) << 5) |
				((b * m + 0x8000) >> 16));
		}
	}
}

bool rdp_scaler_copy(const rdp_scaler *scaler, const uint8_t *surface, size_t stride, int x0, int y0, int x1, int y1,
	uint16_t *viewport, rdp_region *changed)
{
	const rdp_layout *l = &scaler->layout;
	uint32_t vx0;
	uint32_t vy0;
	uint32_t vx1;
	uint32_t vy1;

	/* Only the part the viewport shows. */
	x0 = x0 > l->src_x ? x0 : l->src_x;
	y0 = y0 > l->src_y ? y0 : l->src_y;
	x1 = x1 < l->src_x + l->src_width ? x1 : l->src_x + l->src_width;
	y1 = y1 < l->src_y + l->src_height ? y1 : l->src_y + l->src_height;
	if (x0 >= x1 || y0 >= y1) {
		return false;
	}
	x0 -= l->src_x;
	y0 -= l->src_y;
	x1 -= l->src_x;
	y1 -= l->src_y;

	if (!rdp_layout_scaled(l)) {
		for (int row = y0; row < y1; row++) {
			const uint8_t *src =
				surface + (size_t)(l->src_y + row) * stride + (size_t)(l->src_x + x0) * sizeof(uint16_t);

			memcpy(&viewport[(size_t)(l->y + row) * VIEW_W + l->x + x0], src, (size_t)(x1 - x0) * sizeof(uint16_t));
		}
		rdp_region_add(changed, l->x + x0, l->y + y0, l->x + x1, l->y + y1);
		return true;
	}

	/* The viewport pixels whose blocks the rectangle touches. */
	vx0 = (uint32_t)x0 * l->width / l->src_width;
	vy0 = (uint32_t)y0 * l->height / l->src_height;
	vx1 = ((uint32_t)x1 * l->width + l->src_width - 1) / l->src_width;
	vy1 = ((uint32_t)y1 * l->height + l->src_height - 1) / l->src_height;
	vx1 = vx1 > l->width ? l->width : vx1;
	vy1 = vy1 > l->height ? l->height : vy1;
	if (vx0 >= vx1 || vy0 >= vy1) {
		return false;
	}
	scale_block(scaler, surface, stride, vx0, vy0, vx1, vy1, viewport);
	rdp_region_add(changed, (int)(l->x + vx0), (int)(l->y + vy0), (int)(l->x + vx1), (int)(l->y + vy1));
	return true;
}
