/*
 * Dirty regions of the viewport as a grid of 8 x 8 tiles (T09): see
 * include/rdp/region.h. Plain C, no 3DS or FreeRDP dependency.
 */
#include <string.h>

#include "rdp/region.h"

#define ROW_ALL ((UINT64_C(1) << RDP_TILES_X) - 1)

void rdp_region_clear(rdp_region *region)
{
	memset(region, 0, sizeof(*region));
}

void rdp_region_fill(rdp_region *region)
{
	for (int y = 0; y < RDP_TILES_Y; y++) {
		region->rows[y] = ROW_ALL;
	}
	region->bounds.x0 = 0;
	region->bounds.y0 = 0;
	region->bounds.x1 = RDP_REGION_WIDTH;
	region->bounds.y1 = RDP_REGION_HEIGHT;
}

static bool rect_empty(const rdp_rect *r)
{
	return r->x0 >= r->x1 || r->y0 >= r->y1;
}

static void bounds_union(rdp_rect *r, int x0, int y0, int x1, int y1)
{
	if (rect_empty(r)) {
		r->x0 = (uint16_t)x0;
		r->y0 = (uint16_t)y0;
		r->x1 = (uint16_t)x1;
		r->y1 = (uint16_t)y1;
		return;
	}
	r->x0 = x0 < r->x0 ? (uint16_t)x0 : r->x0;
	r->y0 = y0 < r->y0 ? (uint16_t)y0 : r->y0;
	r->x1 = x1 > r->x1 ? (uint16_t)x1 : r->x1;
	r->y1 = y1 > r->y1 ? (uint16_t)y1 : r->y1;
}

/* The bounds are empty exactly when no tile is marked. */
bool rdp_region_empty(const rdp_region *region)
{
	return rect_empty(&region->bounds);
}

/* Clip a pixel rectangle to the viewport: false if nothing is left. */
static bool clip(int *x0, int *y0, int *x1, int *y1)
{
	*x0 = *x0 < 0 ? 0 : *x0;
	*y0 = *y0 < 0 ? 0 : *y0;
	*x1 = *x1 > RDP_REGION_WIDTH ? RDP_REGION_WIDTH : *x1;
	*y1 = *y1 > RDP_REGION_HEIGHT ? RDP_REGION_HEIGHT : *y1;
	return *x0 < *x1 && *y0 < *y1;
}

/* The tiles a clipped pixel rectangle touches. */
static void tile_span(int x0, int y0, int x1, int y1, int *ty0, int *ty1, uint64_t *mask)
{
	int tx0 = x0 / RDP_TILE;
	int tx1 = (x1 + RDP_TILE - 1) / RDP_TILE;

	*ty0 = y0 / RDP_TILE;
	*ty1 = (y1 + RDP_TILE - 1) / RDP_TILE;
	*mask = ((UINT64_C(1) << (tx1 - tx0)) - 1) << tx0;
}

void rdp_region_add(rdp_region *region, int x0, int y0, int x1, int y1)
{
	int ty0;
	int ty1;
	uint64_t mask;

	if (!clip(&x0, &y0, &x1, &y1)) {
		return;
	}
	tile_span(x0, y0, x1, y1, &ty0, &ty1, &mask);
	for (int y = ty0; y < ty1; y++) {
		region->rows[y] |= mask;
	}
	bounds_union(&region->bounds, x0, y0, x1, y1);
}

void rdp_region_union(rdp_region *region, const rdp_region *add)
{
	if (rect_empty(&add->bounds)) {
		return;
	}
	for (int y = 0; y < RDP_TILES_Y; y++) {
		region->rows[y] |= add->rows[y];
	}
	bounds_union(&region->bounds, add->bounds.x0, add->bounds.y0, add->bounds.x1, add->bounds.y1);
}

bool rdp_region_overlaps(const rdp_region *region, int x0, int y0, int x1, int y1)
{
	const rdp_rect *b = &region->bounds;
	int ty0;
	int ty1;
	uint64_t mask;

	if (!clip(&x0, &y0, &x1, &y1) || x1 <= b->x0 || b->x1 <= x0 || y1 <= b->y0 || b->y1 <= y0) {
		return false;
	}
	tile_span(x0, y0, x1, y1, &ty0, &ty1, &mask);
	for (int y = ty0; y < ty1; y++) {
		if (region->rows[y] & mask) {
			return true;
		}
	}
	return false;
}

bool rdp_region_contains(const rdp_region *region, int x, int y)
{
	const rdp_rect *b = &region->bounds;

	if (x < b->x0 || y < b->y0 || x >= b->x1 || y >= b->y1) {
		return false;
	}
	return (region->rows[y / RDP_TILE] >> (x / RDP_TILE)) & 1;
}

uint32_t rdp_region_tiles(const rdp_region *region)
{
	uint32_t tiles = 0;

	for (int y = 0; y < RDP_TILES_Y; y++) {
		tiles += (uint32_t)__builtin_popcountll(region->rows[y]);
	}
	return tiles;
}

/* Pixels of tiles start..end-1 that lie between lo and hi. */
static uint32_t clipped(int start, int end, int lo, int hi)
{
	int a = start * RDP_TILE > lo ? start * RDP_TILE : lo;
	int b = end * RDP_TILE < hi ? end * RDP_TILE : hi;

	return b > a ? (uint32_t)(b - a) : 0;
}

uint32_t rdp_region_pixels(const rdp_region *region)
{
	const rdp_rect *b = &region->bounds;
	uint32_t pixels = 0;

	for (int ty = 0; ty < RDP_TILES_Y; ty++) {
		uint32_t rows = clipped(ty, ty + 1, b->y0, b->y1);
		uint64_t bits = region->rows[ty];

		while (rows != 0 && bits != 0) {
			int tx = __builtin_ctzll(bits);

			bits &= bits - 1;
			pixels += rows * clipped(tx, tx + 1, b->x0, b->x1);
		}
	}
	return pixels;
}

rdp_rect rdp_region_bounds(const rdp_region *region)
{
	return region->bounds;
}

size_t rdp_region_rects(const rdp_region *region, rdp_rect *out)
{
	/* Rectangles that reach the bottom of the previous row, which a run in this row may extend. */
	size_t open[(RDP_TILES_X + 1) / 2];
	size_t open_count = 0;
	size_t count = 0;

	for (int ty = 0; ty < RDP_TILES_Y; ty++) {
		size_t next[(RDP_TILES_X + 1) / 2];
		size_t next_count = 0;
		uint64_t bits = region->rows[ty];
		uint16_t y0 = (uint16_t)(ty * RDP_TILE);
		uint16_t y1 = (uint16_t)(y0 + RDP_TILE);

		while (bits != 0) {
			int start = __builtin_ctzll(bits);
			int end = start + __builtin_ctzll(~(bits >> start));
			uint16_t x0 = (uint16_t)(start * RDP_TILE);
			uint16_t x1 = (uint16_t)(end * RDP_TILE);
			size_t index = count;

			bits &= end >= 64 ? 0 : ~UINT64_C(0) << end;
			for (size_t i = 0; i < open_count; i++) {
				if (out[open[i]].x0 == x0 && out[open[i]].x1 == x1) {
					index = open[i];
					break;
				}
			}
			if (index == count) {
				out[count].x0 = x0;
				out[count].y0 = y0;
				out[count].x1 = x1;
				count++;
			}
			out[index].y1 = y1;
			next[next_count++] = index;
		}
		memcpy(open, next, next_count * sizeof(next[0]));
		open_count = next_count;
	}

	/* Every marked tile was touched by something inside the bounds, so no rectangle clips to nothing. */
	for (size_t i = 0; i < count; i++) {
		rdp_rect *r = &out[i];

		r->x0 = r->x0 > region->bounds.x0 ? r->x0 : region->bounds.x0;
		r->y0 = r->y0 > region->bounds.y0 ? r->y0 : region->bounds.y0;
		r->x1 = r->x1 < region->bounds.x1 ? r->x1 : region->bounds.x1;
		r->y1 = r->y1 < region->bounds.y1 ? r->y1 : region->bounds.y1;
	}
	return count;
}
