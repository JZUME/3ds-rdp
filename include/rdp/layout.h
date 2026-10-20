#ifndef RDP_LAYOUT_H
#define RDP_LAYOUT_H

/*
 * Where the desktop is in the 400 x 240 viewport (T08, T10), and the copy
 * of painted desktop pixels into it.
 *
 * Fit shows the whole desktop: one to one at the top left if it fits,
 * otherwise scaled down by the same factor both ways until it does, and
 * centred. One to one shows a window of the desktop as large as the
 * screen, from a pan position kept on the desktop; a desktop that fits is
 * shown as in fit.
 *
 * Plain C with no 3DS dependency (tests/view-host builds it on Linux).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rdp/region.h"

typedef enum {
	RDP_ZOOM_FIT, /* the whole desktop, scaled down if it is larger than the screen */
	RDP_ZOOM_ONE, /* one desktop pixel to a screen pixel, panned */
	RDP_ZOOM_COUNT,
} rdp_zoom;

/*
 * Desktop pixels [src_x, src_x + src_width) x [src_y, src_y + src_height)
 * are shown at [x, x + width) x [y, y + height) of the viewport. width ==
 * src_width (and the same for height) is one to one. All zero: no desktop.
 */
typedef struct {
	uint16_t desk_width;
	uint16_t desk_height;
	uint16_t src_x;
	uint16_t src_y;
	uint16_t src_width;
	uint16_t src_height;
	uint16_t x;
	uint16_t y;
	uint16_t width;
	uint16_t height;
} rdp_layout;

/* pan_x and pan_y (one to one) are the desktop pixel wanted at the top left; they are kept on the desktop. */
rdp_layout rdp_layout_make(int desk_width, int desk_height, rdp_zoom zoom, int pan_x, int pan_y);
bool rdp_layout_equal(const rdp_layout *a, const rdp_layout *b);
bool rdp_layout_scaled(const rdp_layout *layout);
/* Shows less than the whole desktop: one to one, panned. */
bool rdp_layout_cropped(const rdp_layout *layout);

/*
 * The viewport column (row) that shows desktop column (row) p: the one
 * whose block of desktop pixels holds p when scaled, p moved by the pan one
 * to one. Outside the viewport for a p that is not shown.
 */
int rdp_layout_view_x(const rdp_layout *layout, int p);
int rdp_layout_view_y(const rdp_layout *layout, int p);

/*
 * The inverse (T11): the desktop column (row) that viewport column (row) v
 * shows, for a touch. Scaled, the middle of v's block of desktop pixels;
 * one to one, v moved by the pan. A v outside the desktop's place in the
 * viewport (a letterbox bar) counts as its nearest edge. So
 * rdp_layout_view_x(layout, rdp_layout_desk_x(layout, v)) == v for every v
 * that shows the desktop. -1 with no desktop.
 */
int rdp_layout_desk_x(const rdp_layout *layout, int v);
int rdp_layout_desk_y(const rdp_layout *layout, int v);

/*
 * Scaled (T08): viewport column x of the layout averages desktop columns
 * cols[x] to cols[x + 1] - 1, rows likewise; a box filter over whole
 * pixels, so a 1.5x scale alternates 1 and 2 pixel spans. recip[n] is
 * 65536 / n for averaging n pixels without a division (the ARM11 has no
 * divide instruction).
 */
#define RDP_SCALER_RECIP_MAX 256

typedef struct {
	rdp_layout layout;
	uint16_t cols[RDP_REGION_WIDTH + 1];
	uint16_t rows[RDP_REGION_HEIGHT + 1];
	uint32_t recip[RDP_SCALER_RECIP_MAX];
} rdp_scaler;

void rdp_scaler_setup(rdp_scaler *scaler, const rdp_layout *layout);

/*
 * Copy desktop pixels [x0, x1) x [y0, y1), already clipped to the desktop,
 * from an RGB565 surface (stride bytes a row) into the viewport (row-major,
 * RDP_REGION_WIDTH pixels a row): the part the layout shows, scaled if it
 * is. The viewport pixels written are added to changed. False if none were.
 */
bool rdp_scaler_copy(const rdp_scaler *scaler, const uint8_t *surface, size_t stride, int x0, int y0, int x1, int y1,
	uint16_t *viewport, rdp_region *changed);

#endif
