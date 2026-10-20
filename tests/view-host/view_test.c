/*
 * Host test of the desktop presentation (T09): builds the real
 * source/rdp/rdp_view.c and rdp_region.c on Linux against stand-ins for
 * libctru, diag, platform, the lower-screen UI and the FreeRDP backend,
 * then drives scripted sessions and compares the framebuffer after every
 * frame with what it must show: the viewport, with the cursor drawn over it
 * exactly once.
 *
 *   region    rdp_region against a brute-force tile map
 *   present   random updates, cursor moves and shapes, keyboard and HOME
 *             Menu redraws, in every render mode and desktop layout
 *   check     check mode finds and repairs stale and double-drawn pixels
 *   pointer   the cursor is drawn in the screen pixel that shows the
 *             desktop pixel under it, at every scale
 *   workload  pixels and rectangles copied per mode for typical desktop
 *             activity (printed, not checked)
 *
 * Exit status 0 when every check passes. See tests/view-host/Makefile.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <3ds.h>

#include "diag/diag.h"
#include "platform/platform.h"
#include "rdp_view.h"

#define W RDP_VIEWPORT_WIDTH
#define H RDP_VIEWPORT_HEIGHT

static int s_failures;

#define CHECK(cond, ...)                                                                                     \
	do {                                                                                                 \
		if (!(cond)) {                                                                               \
			s_failures++;                                                                        \
			fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                                 \
			fprintf(stderr, __VA_ARGS__);                                                        \
			fprintf(stderr, "\n");                                                               \
		}                                                                                            \
	} while (0)

/* --- Stand-ins ----------------------------------------------------------- */

static u16 t_viewport[W * H];
static u16 t_fb[W * H]; /* rotated, as the 3DS top screen: 400 columns of 240 */
static rdp_region t_changed;
static u32 t_seq;
static bool t_locked;

static rdp_cursor t_cursor;
static u32 t_cursor_generation = 1;
static u16 t_host_x;
static u16 t_host_y;
static u32 t_host_generation;

/* Where the pointer must be, in desktop pixels: the last move the view sent or the host set. */
static int t_px;
static int t_py;
static circlePosition t_pad;

static aptHookFn t_apt;
static void *t_apt_param;
static bool t_keyboard_scribbles;
static u64 t_ms;

/* Log lines that matter to the checks, and the last session report. */
static u32 t_stale_lines;
static u32 t_cursor_lines;
static char t_report[RDP_RENDER_COUNT][160];

void hidCircleRead(circlePosition *pos)
{
	*pos = t_pad;
}

u8 *gfxGetFramebuffer(gfxScreen_t screen, gfx3dSide_t side, u16 *width, u16 *height)
{
	(void)screen;
	(void)side;
	*width = H;
	*height = W;
	return (u8 *)t_fb;
}

GSPGPU_FramebufferFormat gfxGetScreenFormat(gfxScreen_t screen)
{
	(void)screen;
	return GSP_RGB565_OES;
}

void consoleClear(void)
{
	memset(t_fb, 0, sizeof(t_fb));
}

void aptHook(aptHookCookie *cookie, aptHookFn callback, void *param)
{
	(void)cookie;
	t_apt = callback;
	t_apt_param = param;
}

void swkbdInit(SwkbdState *swkbd, SwkbdType type, int numButtons, int maxTextLength)
{
	(void)numButtons;
	(void)maxTextLength;
	swkbd->type = (int)type;
}

void swkbdSetHintText(SwkbdState *swkbd, const char *text)
{
	(void)swkbd;
	(void)text;
}

void swkbdSetFeatures(SwkbdState *swkbd, u32 features)
{
	(void)swkbd;
	(void)features;
}

/* The applet draws over the screen; cancelled, so nothing is typed. */
SwkbdButton swkbdInputText(SwkbdState *swkbd, char *buf, size_t bufsize)
{
	(void)swkbd;
	(void)buf;
	(void)bufsize;
	if (t_keyboard_scribbles) {
		for (size_t i = 0; i < W * H; i += 7) {
			t_fb[i] = (u16)(i * 31);
		}
	}
	return SWKBD_BUTTON_NONE;
}

u64 diag_now_ms(void)
{
	return t_ms;
}

u64 diag_now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (u64)ts.tv_sec * 1000000u + (u64)ts.tv_nsec / 1000u;
}

void diag_mem_sample(diag_mem *out)
{
	memset(out, 0, sizeof(*out));
}

void diag_logf(const char *fmt, ...)
{
	char line[256];
	va_list args;

	va_start(args, fmt);
	vsnprintf(line, sizeof(line), fmt, args);
	va_end(args);
	if (strstr(line, "stale pixels in") != NULL && strstr(line, "rdp check:") != NULL) {
		t_stale_lines++;
	}
	if (strstr(line, "cursor pixels wrong in") != NULL && strstr(line, "rdp check:") != NULL) {
		t_cursor_lines++;
	}
	for (int mode = 0; mode < RDP_RENDER_COUNT; mode++) {
		char prefix[32];

		snprintf(prefix, sizeof(prefix), "rdp present %-5s ", rdp_view_render_name((rdp_render_mode)mode));
		if (strncmp(line, prefix, strlen(prefix)) == 0) {
			snprintf(t_report[mode], sizeof(t_report[mode]), "%s", line + strlen(prefix));
		}
	}
	if (getenv("VIEW_TEST_LOG") != NULL) {
		fprintf(stderr, "log: %s\n", line);
	}
}

void platform_select_top(void)
{
}

void platform_select_panel(void)
{
}

u32 platform_last_flush_us(void)
{
	return 0;
}

const char *platform_cpu_name(void)
{
	return "host";
}

const u16 *rdp_viewport_acquire(rdp_region *changed, u32 *seq)
{
	CHECK(!t_locked, "viewport acquired twice");
	t_locked = true;
	*changed = t_changed;
	*seq = t_seq;
	rdp_region_clear(&t_changed);
	return t_viewport;
}

void rdp_viewport_release(void)
{
	CHECK(t_locked, "viewport released without being acquired");
	t_locked = false;
}

bool rdp_cursor_get(u32 *generation, rdp_cursor *out)
{
	if (*generation == t_cursor_generation) {
		return false;
	}
	*generation = t_cursor_generation;
	*out = t_cursor;
	return true;
}

bool rdp_pointer_moved(u32 *generation, u16 *x, u16 *y)
{
	if (*generation == t_host_generation) {
		return false;
	}
	*generation = t_host_generation;
	*x = t_host_x;
	*y = t_host_y;
	return true;
}

bool rdp_input_move(u16 x, u16 y)
{
	t_px = x;
	t_py = y;
	return true;
}

bool rdp_input_button(rdp_button button, bool down, u16 x, u16 y)
{
	(void)button;
	(void)down;
	(void)x;
	(void)y;
	return true;
}

bool rdp_input_wheel(int steps, u16 x, u16 y)
{
	(void)steps;
	(void)x;
	(void)y;
	return true;
}

bool rdp_input_key(rdp_key key, bool down, bool repeat)
{
	(void)key;
	(void)down;
	(void)repeat;
	return true;
}

size_t rdp_input_text(const char *utf8)
{
	return strlen(utf8);
}

/* The lower-screen keyboard (T12) is not under test here. */
void ui_redraw(void)
{
}

void ui_keyboard_enable(bool enabled)
{
	(void)enabled;
}

void ui_keyboard_used(void)
{
}

/* --- Reference ----------------------------------------------------------- */

typedef struct {
	const char *name;
	u16 width; /* desktop */
	u16 height;
	u16 view_x; /* where rdp_graphics.c puts it in the viewport */
	u16 view_y;
	u16 view_width;
	u16 view_height;
} layout;

static const layout s_layouts[] = {
	{ "400x240 1:1", 400, 240, 0, 0, 400, 240 },
	{ "600x360 fit", 600, 360, 0, 0, 400, 240 },
	{ "1200x720 fit", 1200, 720, 0, 0, 400, 240 },
	{ "1024x768 letterbox", 1024, 768, 40, 0, 320, 240 },
	{ "320x200 1:1", 320, 200, 0, 0, 320, 200 },
};

static u32 s_rand = 1;

static u32 rnd(u32 n)
{
	s_rand = s_rand * 1103515245u + 12345u;
	return (s_rand >> 8) % n;
}

/* The screen pixel whose block of desktop pixels holds p, from the box filter's own tables (rdp_graphics.c). */
static int block_of(int p, int desk, int view)
{
	if (desk == view) {
		return p;
	}
	for (int c = 0; c < view; c++) {
		if (c * desk / view <= p && p < (c + 1) * desk / view) {
			return c;
		}
	}
	return -1;
}

static u16 ref_blend(u16 dst, u16 src, u32 alpha)
{
	u32 inv = 255 - alpha;
	u32 r = (((src >> 11) & 0x1F) * alpha + ((dst >> 11) & 0x1F) * inv) / 255;
	u32 g = (((src >> 5) & 0x3F) * alpha + ((dst >> 5) & 0x3F) * inv) / 255;
	u32 b = ((src & 0x1F) * alpha + (dst & 0x1F) * inv) / 255;

	return (u16)((r << 11) | (g << 5) | b);
}

/* What the screen must show, row-major: the viewport and the cursor over it, once. */
static void expected(const layout *l, u16 *out)
{
	memcpy(out, t_viewport, sizeof(t_viewport));
	if (t_cursor.kind != RDP_CURSOR_SHAPE || t_cursor.width == 0) {
		return;
	}
	int ox = l->view_x + block_of(t_px, l->width, l->view_width) - t_cursor.hot_x;
	int oy = l->view_y + block_of(t_py, l->height, l->view_height) - t_cursor.hot_y;

	for (int cy = 0; cy < t_cursor.height; cy++) {
		for (int cx = 0; cx < t_cursor.width; cx++) {
			int x = ox + cx;
			int y = oy + cy;
			const u8 *bgra = (const u8 *)&t_cursor.pixels[cy * RDP_POINTER_MAX + cx];
			u16 rgb = (u16)(((bgra[2] >> 3) << 11) | ((bgra[1] >> 2) << 5) | (bgra[0] >> 3));
			u16 *p;

			if (x < 0 || y < 0 || x >= W || y >= H) {
				continue;
			}
			p = &out[y * W + x];
			*p = bgra[3] >= 250 ? rgb : (bgra[3] != 0 ? ref_blend(*p, rgb, bgra[3]) : *p);
		}
	}
}

/* Pixels where the screen differs from what it must show. */
static u32 compare(const layout *l, int *first_x, int *first_y)
{
	static u16 want[W * H];
	u32 wrong = 0;

	expected(l, want);
	for (int x = 0; x < W; x++) {
		for (int y = 0; y < H; y++) {
			if (t_fb[x * H + (H - 1 - y)] != want[y * W + x]) {
				if (wrong++ == 0) {
					*first_x = x;
					*first_y = y;
				}
			}
		}
	}
	return wrong;
}

/* --- Session helpers ----------------------------------------------------- */

static rdp_status s_st;

static void set_mode(rdp_render_mode mode)
{
	while (rdp_view_render() != mode) {
		rdp_view_cycle_render();
	}
}

static void new_cursor(u16 width, u16 height, u16 hot_x, u16 hot_y, bool translucent)
{
	memset(&t_cursor, 0, sizeof(t_cursor));
	t_cursor.kind = RDP_CURSOR_SHAPE;
	t_cursor.width = width;
	t_cursor.height = height;
	t_cursor.hot_x = hot_x;
	t_cursor.hot_y = hot_y;
	for (int y = 0; y < height; y++) {
		for (int x = 0; x < width; x++) {
			/* Opaque body, a translucent shadow and transparent gaps, like the Windows arrow with its shadow. */
			u32 alpha = translucent ? (u32[]){ 0, 64, 128, 200, 255, 255 }[rnd(6)] : 255;

			t_cursor.pixels[y * RDP_POINTER_MAX + x] = (alpha << 24) | (rnd(256) << 16) | (rnd(256) << 8) | rnd(256);
		}
	}
	t_cursor_generation++;
}

static void start(const layout *l, rdp_render_mode mode)
{
	memset(&s_st, 0, sizeof(s_st));
	s_st.graphics.active = true;
	s_st.graphics.width = l->width;
	s_st.graphics.height = l->height;
	s_st.graphics.view_x = l->view_x;
	s_st.graphics.view_y = l->view_y;
	s_st.graphics.view_width = l->view_width;
	s_st.graphics.view_height = l->view_height;
	for (size_t i = 0; i < W * H; i++) {
		t_viewport[i] = (u16)(i * 2654435761u >> 16);
	}
	memset(t_fb, 0, sizeof(t_fb));
	rdp_region_fill(&t_changed);
	t_seq++;
	memset(t_report, 0, sizeof(t_report));
	/* As rdp_graphics_reset(): a new session starts with no host-set position. */
	t_host_generation = 0;
	t_px = l->width / 2;
	t_py = l->height / 2;
	t_pad.dx = 0;
	t_pad.dy = 0;
	new_cursor(12, 19, 0, 0, true);
	rdp_view_reset();
	set_mode(mode);
	rdp_view_show(true);
}

static void frame(u32 down, u32 held, u32 up)
{
	t_ms += 16;
	rdp_view_frame(&s_st, down, held, up);
}

/* An update: a rectangle of the viewport painted, as rdp_graphics.c copies it, and its tiles marked. */
static void paint(int x0, int y0, int x1, int y1, u16 colour, bool pattern)
{
	x0 = x0 < 0 ? 0 : x0;
	y0 = y0 < 0 ? 0 : y0;
	x1 = x1 > W ? W : x1;
	y1 = y1 > H ? H : y1;
	for (int y = y0; y < y1; y++) {
		for (int x = x0; x < x1; x++) {
			t_viewport[y * W + x] = pattern ? (u16)(colour ^ (x * 7 + y * 13)) : colour;
		}
	}
	rdp_region_add(&t_changed, x0, y0, x1, y1);
	t_seq++;
}

static void host_moves_pointer(const layout *l, int x, int y)
{
	t_host_x = (u16)x;
	t_host_y = (u16)y;
	t_host_generation++;
	t_px = x < l->width ? x : l->width - 1;
	t_py = y < l->height ? y : l->height - 1;
}

/* --- Tests --------------------------------------------------------------- */

static void test_region(void)
{
	static rdp_rect rects[RDP_REGION_RECTS_MAX];
	static bool added[H][W];
	static bool want[H][W];
	static bool seen[H][W];

	for (int round = 0; round < 600; round++) {
		rdp_region region;
		bool tiles[RDP_TILES_Y][RDP_TILES_X];
		int adds = (int)rnd(10);
		int bx0 = W, by0 = H, bx1 = 0, by1 = 0;
		u32 area = 0;
		u32 first_area = 0;
		size_t count;
		rdp_rect bounds;

		rdp_region_clear(&region);
		memset(tiles, 0, sizeof(tiles));
		memset(added, 0, sizeof(added));
		memset(seen, 0, sizeof(seen));
		if (round % 50 == 49) {
			/* A checkerboard of single pixels: the most rectangles a region can need. */
			for (int ty = 0; ty < RDP_TILES_Y; ty++) {
				for (int tx = (ty & 1); tx < RDP_TILES_X; tx += 2) {
					int x = tx * RDP_TILE + (ty == 0 ? 0 : 3);
					int y = ty * RDP_TILE + (ty == RDP_TILES_Y - 1 ? 7 : 3);

					rdp_region_add(&region, x, y, x + 1, y + 1);
					added[y][x] = true;
				}
			}
		}
		for (int a = 0; a < adds; a++) {
			int x0 = (int)rnd(W + 40) - 20;
			int y0 = (int)rnd(H + 40) - 20;
			int x1 = x0 + (int)rnd(a == 0 ? 3 : 200);
			int y1 = y0 + (int)rnd(a == 0 ? 3 : 120);

			rdp_region_add(&region, x0, y0, x1, y1);
			for (int y = y0 < 0 ? 0 : y0; y < y1 && y < H; y++) {
				for (int x = x0 < 0 ? 0 : x0; x < x1 && x < W; x++) {
					added[y][x] = true;
				}
			}
		}

		/* What the region must be: the tiles anything touched, inside the bounding box of what was added. */
		for (int y = 0; y < H; y++) {
			for (int x = 0; x < W; x++) {
				if (added[y][x]) {
					tiles[y / RDP_TILE][x / RDP_TILE] = true;
					bx0 = x < bx0 ? x : bx0;
					by0 = y < by0 ? y : by0;
					bx1 = x + 1 > bx1 ? x + 1 : bx1;
					by1 = y + 1 > by1 ? y + 1 : by1;
					first_area++;
				}
			}
		}
		for (int y = 0; y < H; y++) {
			for (int x = 0; x < W; x++) {
				want[y][x] = tiles[y / RDP_TILE][x / RDP_TILE] && x >= bx0 && x < bx1 && y >= by0 && y < by1;
				area += want[y][x];
				CHECK(!added[y][x] || want[y][x], "added pixel %d,%d not in the region", x, y);
				if (rdp_region_contains(&region, x, y) != want[y][x]) {
					CHECK(false, "round %d: contains %d,%d", round, x, y);
					y = H;
					break;
				}
			}
		}
		/* One rectangle alone is covered exactly. */
		if (adds == 1 && round % 50 != 49) {
			CHECK(area == first_area, "one rectangle: %u pixels for %u added", area, first_area);
		}

		count = rdp_region_rects(&region, rects);
		CHECK(count <= RDP_REGION_RECTS_MAX, "%zu rects", count);
		for (size_t i = 0; i < count; i++) {
			const rdp_rect *r = &rects[i];

			CHECK(r->x0 < r->x1 && r->y0 < r->y1 && r->x1 <= W && r->y1 <= H, "bad rect %u,%u-%u,%u", r->x0, r->y0,
				r->x1, r->y1);
			for (int y = r->y0; y < r->y1; y++) {
				for (int x = r->x0; x < r->x1; x++) {
					if (!want[y][x] || seen[y][x]) {
						CHECK(false, "round %d: pixel %d,%d %s", round, x, y, seen[y][x] ? "in two rects" : "not in the region");
						y = r->y1;
						break;
					}
					seen[y][x] = true;
				}
			}
		}
		CHECK(memcmp(seen, want, sizeof(seen)) == 0, "round %d: rects do not cover the region", round);
		CHECK(rdp_region_pixels(&region) == area, "round %d: %u pixels, want %u", round, rdp_region_pixels(&region), area);

		bounds = rdp_region_bounds(&region);
		if (bx1 == 0) {
			CHECK(rdp_region_empty(&region) && count == 0 && bounds.x0 == bounds.x1, "empty region");
		} else {
			CHECK(!rdp_region_empty(&region) && bounds.x0 == bx0 && bounds.y0 == by0 && bounds.x1 == bx1 &&
					bounds.y1 == by1,
				"bounds %u,%u-%u,%u", bounds.x0, bounds.y0, bounds.x1, bounds.y1);
		}
		for (int probe = 0; probe < 16; probe++) {
			int x0 = (int)rnd(W);
			int y0 = (int)rnd(H);
			int x1 = x0 + 1 + (int)rnd(40);
			int y1 = y0 + 1 + (int)rnd(40);
			bool shares = false;
			bool meets_bounds = x0 < bx1 && bx0 < x1 && y0 < by1 && by0 < y1;

			for (int y = y0; y < y1 && y < H; y++) {
				for (int x = x0; x < x1 && x < W; x++) {
					shares = shares || want[y][x];
				}
			}
			/* Conservative: never false when a pixel is shared, never true away from the bounds. */
			CHECK(!shares || rdp_region_overlaps(&region, x0, y0, x1, y1), "overlaps %d,%d-%d,%d", x0, y0, x1, y1);
			CHECK(meets_bounds || !rdp_region_overlaps(&region, x0, y0, x1, y1), "overlaps outside %d,%d-%d,%d", x0,
				y0, x1, y1);
		}
	}
}

/* Random desktop activity; the screen must be exactly right after every frame. */
static void test_present(const layout *l, rdp_render_mode mode, int frames)
{
	u32 wrong_frames = 0;

	start(l, mode);
	frame(0, 0, 0);
	for (int f = 0; f < frames; f++) {
		u32 down = 0;
		u32 roll = rnd(1000);
		int x;
		int y;
		u32 wrong;

		if (roll < 300) {
			/* Updates: small (caret, text) to large (windows, scrolling). */
			for (u32 n = 1 + rnd(4); n > 0; n--) {
				int w = rnd(4) == 0 ? (int)rnd(W) : 1 + (int)rnd(24);
				int h = rnd(4) == 0 ? (int)rnd(H) : 1 + (int)rnd(16);

				x = (int)rnd(W) - 8;
				y = (int)rnd(H) - 8;
				paint(x, y, x + w, y + h, (u16)rnd(65536), rnd(2) == 0);
			}
		} else if (roll < 450) {
			host_moves_pointer(l, (int)rnd(l->width), (int)rnd(l->height));
		} else if (roll < 520) {
			/* A small host move: the cursor's old and new places overlap. */
			x = t_px + (int)rnd(7) - 3;
			y = t_py + (int)rnd(7) - 3;
			host_moves_pointer(l, x < 0 ? 0 : x, y < 0 ? 0 : y);
		} else if (roll < 600) {
			/* The Circle Pad moves the pointer; the view reports where through rdp_input_move(). */
			t_pad.dx = (s16)((int)rnd(311) - 155);
			t_pad.dy = (s16)((int)rnd(311) - 155);
		} else if (roll < 620) {
			u16 w = (u16)(1 + rnd(RDP_POINTER_MAX));
			u16 h = (u16)(1 + rnd(RDP_POINTER_MAX));

			new_cursor(w, h, (u16)rnd(w), (u16)rnd(h), rnd(4) != 0);
		} else if (roll < 625) {
			memset(&t_cursor, 0, sizeof(t_cursor));
			t_cursor.kind = RDP_CURSOR_HIDDEN;
			t_cursor_generation++;
		} else if (roll < 630) {
			/* The system keyboard draws over the screen. */
			t_keyboard_scribbles = true;
			down = KEY_X;
		} else if (roll < 635) {
			/* Back from the HOME Menu, which drew over the screen. */
			for (size_t i = 0; i < W * H; i += 3) {
				t_fb[i] = 0x1234;
			}
			t_apt(APTHOOK_ONRESTORE, t_apt_param);
		} else if (roll < 640) {
			/* Update and cursor in the same frame, over each other. */
			host_moves_pointer(l, (int)rnd(l->width), (int)rnd(l->height));
			x = l->view_x + block_of(t_px, l->width, l->view_width);
			y = l->view_y + block_of(t_py, l->height, l->view_height);
			paint(x - 4, y - 4, x + 6, y + 6, (u16)rnd(65536), false);
		}
		if (roll >= 600 || roll < 520) {
			if (rnd(3) == 0) {
				t_pad.dx = 0;
				t_pad.dy = 0;
			}
		}

		frame(down, 0, 0);
		t_keyboard_scribbles = false;
		wrong = compare(l, &x, &y);
		if (wrong != 0 && wrong_frames++ < 3) {
			CHECK(false, "%s, %s, frame %d: %u pixels wrong, first at %d,%d", l->name,
				rdp_view_render_name(mode), f, wrong, x, y);
		}
	}
	CHECK(wrong_frames == 0, "%s, %s: %u of %d frames wrong", l->name, rdp_view_render_name(mode), wrong_frames,
		frames);
	if (mode == RDP_RENDER_CHECK) {
		CHECK(t_stale_lines == 0 && t_cursor_lines == 0, "%s: check mode reported %u stale, %u cursor faults", l->name,
			t_stale_lines, t_cursor_lines);
	}
	rdp_view_report();
	rdp_view_show(false);
}

/* Check mode notices a screen that is wrong where nothing was drawn, says so, and repairs it. */
static void test_check(void)
{
	const layout *l = &s_layouts[0];
	int x;
	int y;
	int cx;
	int cy;

	start(l, RDP_RENDER_CHECK);
	frame(0, 0, 0);
	t_stale_lines = 0;
	t_cursor_lines = 0;

	/* A stale rectangle: screen pixels away from the cursor that no update will touch. */
	for (int i = 0; i < 20; i++) {
		t_fb[(10 + i) * H + (H - 1 - 30)] ^= 0xFFFF;
	}
	paint(300, 200, 310, 210, 0x07E0, false);
	frame(0, 0, 0);
	CHECK(t_stale_lines == 1, "stale rectangle reported %u times", t_stale_lines);
	CHECK(compare(l, &x, &y) == 0, "stale rectangle not repaired (%d,%d)", x, y);

	/* A cursor blended twice: what drawing it over itself would leave. */
	cx = block_of(t_px, l->width, l->view_width);
	cy = block_of(t_py, l->height, l->view_height);
	for (int dy = 0; dy < t_cursor.height; dy++) {
		for (int dx = 0; dx < t_cursor.width; dx++) {
			u32 bgra = t_cursor.pixels[dy * RDP_POINTER_MAX + dx];
			u32 alpha = bgra >> 24;
			u16 rgb = (u16)(((((bgra >> 16) & 0xFF) >> 3) << 11) | ((((bgra >> 8) & 0xFF) >> 2) << 5) |
				((bgra & 0xFF) >> 3));
			u16 *p = &t_fb[(cx + dx) * H + (H - 1 - (cy + dy))];

			if (alpha != 0 && alpha < 250) {
				*p = ref_blend(*p, rgb, alpha);
			}
		}
	}
	/* Time passes with nothing drawn: the idle comparison still runs. */
	for (int i = 0; i < 80; i++) {
		frame(0, 0, 0);
	}
	CHECK(t_cursor_lines == 1, "double-blended cursor reported %u times", t_cursor_lines);
	CHECK(compare(l, &x, &y) == 0, "double-blended cursor not repaired (%d,%d)", x, y);
	rdp_view_show(false);
}

/* A one-pixel cursor lands on the screen pixel that shows the desktop pixel the pointer is on. */
static void test_pointer(void)
{
	for (size_t li = 0; li < sizeof(s_layouts) / sizeof(s_layouts[0]); li++) {
		const layout *l = &s_layouts[li];
		u32 wrong = 0;

		start(l, RDP_RENDER_DIRTY);
		memset(&t_cursor, 0, sizeof(t_cursor));
		t_cursor.kind = RDP_CURSOR_SHAPE;
		t_cursor.width = 1;
		t_cursor.height = 1;
		t_cursor.pixels[0] = 0xFF000000u; /* opaque black */
		t_cursor_generation++;
		memset(t_viewport, 0xFF, sizeof(t_viewport));
		rdp_region_fill(&t_changed);
		frame(0, 0, 0);

		for (int p = 0; p < l->width; p++) {
			int py = p * l->height / l->width;
			int want_x = l->view_x + block_of(p, l->width, l->view_width);
			int want_y = l->view_y + block_of(py, l->height, l->view_height);

			host_moves_pointer(l, p, py);
			frame(0, 0, 0);
			if (t_fb[want_x * H + (H - 1 - want_y)] != 0x0000) {
				if (wrong++ == 0) {
					CHECK(false, "%s: desktop %d,%d is shown at %d,%d but the cursor is not there", l->name, p, py,
						want_x, want_y);
				}
			}
		}
		CHECK(wrong == 0, "%s: cursor misplaced at %u of %u positions", l->name, wrong, l->width);
		rdp_view_show(false);
	}
}

/* Typical activity; prints what each mode copies. */
static void workload(const char *name, int frames, void (*step)(int f))
{
	const layout *l = &s_layouts[0];

	printf("%-22s", name);
	for (int mode = 0; mode < RDP_RENDER_COUNT; mode++) {
		u32 kpx = 0;
		u32 rects = 0;
		const char *at;
		int x;
		int y;

		if (mode == RDP_RENDER_CHECK) {
			continue;
		}
		s_rand = 7;
		start(l, (rdp_render_mode)mode);
		host_moves_pointer(l, 200, 120);
		frame(0, 0, 0);
		for (int f = 0; f < frames; f++) {
			step(f);
			frame(0, 0, 0);
		}
		CHECK(compare(l, &x, &y) == 0, "workload %s, %s: screen wrong at %d,%d", name,
			rdp_view_render_name((rdp_render_mode)mode), x, y);
		rdp_view_report();
		at = strstr(t_report[mode], "Kpx in");
		if (at != NULL) {
			const char *num = at;

			while (num > t_report[mode] && num[-1] == ' ') {
				num--;
			}
			while (num > t_report[mode] && num[-1] >= '0' && num[-1] <= '9') {
				num--;
			}
			kpx = (u32)strtoul(num, NULL, 10);
			rects = (u32)strtoul(at + 6, NULL, 10);
		}
		printf("  %5s %6u Kpx %5u rects", rdp_view_render_name((rdp_render_mode)mode), kpx, rects);
		rdp_view_show(false);
	}
	printf("\n");
}

/* A caret blinking top left and a clock ticking bottom right, at once. */
static void step_corners(int f)
{
	if (f % 30 == 0) {
		paint(12, 14, 13, 30, (f / 30) & 1 ? 0x0000 : 0xFFFF, false);
	}
	if (f % 60 == 0) {
		paint(350, 226, 392, 236, (u16)f, true);
	}
}

/* Typing: one character every 6 frames along a line, the caret after it. */
static void step_typing(int f)
{
	if (f % 6 == 0) {
		int x = 20 + (f / 6) * 7 % 360;

		paint(x, 60, x + 9, 74, (u16)(f * 977), true);
	}
}

/* A 160 x 100 window dragged 4 pixels a frame: its old place exposed, its new place drawn. */
static void step_drag(int f)
{
	int x = 20 + (f * 4) % 200;

	paint(x - 4, 60, x, 160, 0x4208, false);
	paint(x, 60, x + 160, 160, (u16)(0xF800 ^ f), true);
}

/* Scrolling a document: a large area every 4 frames. */
static void step_scroll(int f)
{
	if (f % 4 == 0) {
		paint(40, 30, 360, 210, (u16)(f * 131), true);
	}
}

/* Only the pointer moves. */
static void step_pointer(int f)
{
	host_moves_pointer(&s_layouts[0], 40 + (f * 3) % 320, 40 + (f * 2) % 160);
}

int main(void)
{
	/* The panel prints to stdout through the console; the results go to stdout after it. */
	FILE *results = fdopen(dup(fileno(stdout)), "w");

	if (results == NULL || freopen("/dev/null", "w", stdout) == NULL) {
		return 2;
	}

	test_region();
	fprintf(results, "region: %s\n", s_failures ? "FAIL" : "ok");

	for (size_t li = 0; li < sizeof(s_layouts) / sizeof(s_layouts[0]); li++) {
		for (int mode = 0; mode < RDP_RENDER_COUNT; mode++) {
			int before = s_failures;

			t_stale_lines = 0;
			t_cursor_lines = 0;
			s_rand = (u32)(li * 31 + (size_t)mode + 1);
			test_present(&s_layouts[li], (rdp_render_mode)mode, 3000);
			fprintf(results, "present %-18s %-5s %s\n", s_layouts[li].name,
				rdp_view_render_name((rdp_render_mode)mode), s_failures == before ? "ok" : "FAIL");
		}
	}

	{
		int before = s_failures;

		test_check();
		fprintf(results, "check: %s\n", s_failures == before ? "ok" : "FAIL");
		before = s_failures;
		test_pointer();
		fprintf(results, "pointer: %s\n", s_failures == before ? "ok" : "FAIL");
	}

	fflush(results);
	fflush(stdout);
	if (dup2(fileno(results), fileno(stdout)) < 0) {
		return 2;
	}
	printf("\nworkload, 400x240 (pixels and rectangles copied to the screen):\n");
	workload("caret + clock, corners", 600, step_corners);
	workload("typing", 600, step_typing);
	workload("window drag", 200, step_drag);
	workload("scrolling", 200, step_scroll);
	workload("pointer only", 300, step_pointer);

	printf("\n%s (%d failures)\n", s_failures ? "FAILED" : "PASSED", s_failures);
	return s_failures ? 1 : 0;
}
