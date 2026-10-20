#ifndef RDP_REGION_H
#define RDP_REGION_H

/*
 * Dirty regions of the 400 x 240 viewport (T09): a fixed grid of 8 x 8
 * pixel tiles, one bit each, so a region never allocates, never overflows
 * and copes with any number of overlapping rectangles. Adding a rectangle
 * marks every tile it touches and grows the region's exact bounding box;
 * the region is the marked tiles inside that box. It never covers less
 * than what was added, and one rectangle added alone is covered exactly.
 *
 * Plain C with no 3DS dependency (tests/view-host builds it on Linux).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RDP_REGION_WIDTH 400
#define RDP_REGION_HEIGHT 240
#define RDP_TILE 8
#define RDP_TILES_X (RDP_REGION_WIDTH / RDP_TILE)
#define RDP_TILES_Y (RDP_REGION_HEIGHT / RDP_TILE)

/* rdp_region_rects() never returns more: each tile row has at most half its tiles as separate runs. */
#define RDP_REGION_RECTS_MAX (((RDP_TILES_X + 1) / 2) * RDP_TILES_Y)

typedef struct {
	uint16_t x0, y0, x1, y1; /* x0 == x1: empty */
} rdp_rect;

typedef struct {
	uint64_t rows[RDP_TILES_Y]; /* bit x of row y: tile (x, y) */
	rdp_rect bounds;            /* exact bounding box of what was added; empty when no tile is */
} rdp_region;

void rdp_region_clear(rdp_region *region);
void rdp_region_fill(rdp_region *region);
bool rdp_region_empty(const rdp_region *region);

/* Pixels x0..x1-1, y0..y1-1, clipped to the viewport; an empty rectangle adds nothing. */
void rdp_region_add(rdp_region *region, int x0, int y0, int x1, int y1);
void rdp_region_union(rdp_region *region, const rdp_region *add);

/* The rectangle shares a pixel with the region (conservatively: a marked tile it touches, within the bounds). */
bool rdp_region_overlaps(const rdp_region *region, int x0, int y0, int x1, int y1);
/* Exactly: the pixel is in the region. */
bool rdp_region_contains(const rdp_region *region, int x, int y);

/* The tiles marked, and the pixels the region covers. */
uint32_t rdp_region_tiles(const rdp_region *region);
uint32_t rdp_region_pixels(const rdp_region *region);

/* Smallest rectangle holding the region; empty if the region is. */
rdp_rect rdp_region_bounds(const rdp_region *region);

/*
 * The region as rectangles that do not overlap, each pixel in exactly one:
 * runs of tiles in a row, merged down while the next row has the same run,
 * clipped to the bounds. out must hold RDP_REGION_RECTS_MAX. Returns the
 * count, top to bottom.
 */
size_t rdp_region_rects(const rdp_region *region, rdp_rect *out);

#endif
