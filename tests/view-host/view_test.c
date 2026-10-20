/*
 * Host test of the desktop presentation (T09, T10): builds the real
 * source/rdp/rdp_view.c, rdp_region.c and rdp_layout.c on Linux against
 * stand-ins for libctru, diag, platform, the lower-screen UI and the
 * FreeRDP backend, then drives scripted sessions and compares the
 * framebuffer after every frame with what it must show: the viewport, with
 * the cursor drawn over it exactly once.
 *
 * The stand-in backend keeps a desktop surface and fills the viewport from
 * it with the real rdp_layout.c, as rdp_graphics.c does, and applies a zoom
 * or pan the view asks for before the next frame, as the connection thread
 * does between updates.
 *
 *   region    rdp_region against a brute-force tile map
 *   layout    rdp_layout_make(): fit as T08 laid it out, one to one panned
 *             and kept on the desktop, at every size
 *   scaler    the viewport against the desktop, pixel for pixel, one to one
 *             and box-filtered, whole and update by update
 *   present   random updates, cursor moves and shapes, zoom switches,
 *             keyboard and HOME Menu redraws, in every render mode and
 *             desktop layout
 *   check     check mode finds and repairs stale and double-drawn pixels
 *   pointer   the cursor is drawn in the screen pixel that shows the
 *             desktop pixel under it, and a click goes to that desktop
 *             pixel, at every scale and pan
 *   follow    one to one, the window follows the Circle Pad pointer to
 *             every edge of the desktop and keeps it in view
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

/* Room for the largest desktop the harness asks for (1200 x 720) and the letterboxed 1024 x 768. */
#define DESK_MAX_W 1200
#define DESK_MAX_H 768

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

/* The desktop surface (DESK_MAX_W pixels a row), and how the viewport shows it now. */
static u16 t_desk[DESK_MAX_W * DESK_MAX_H];
static int t_desk_w;
static int t_desk_h;
static rdp_scaler t_scaler;

/* The zoom the view asked for, applied before the next frame. */
static bool t_zoom_pending;
static rdp_zoom t_zoom;
static int t_pan_x;
static int t_pan_y;
static u32 t_zoom_requests;
/* Draw it in the view's own frame, between its status read and its acquire, not before the frame. */
static bool t_zoom_late;

/* The last button press sent, in desktop pixels. */
static int t_click_x;
static int t_click_y;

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

static void backend_zoom(void);

const u16 *rdp_viewport_acquire(rdp_region *changed, u32 *seq, rdp_layout *layout)
{
	CHECK(!t_locked, "viewport acquired twice");
	/* Sometimes the connection thread got there after the view read the status: its layout is older than this. */
	if (t_zoom_late) {
		backend_zoom();
	}
	t_locked = true;
	*changed = t_changed;
	*seq = t_seq;
	*layout = t_scaler.layout;
	rdp_region_clear(&t_changed);
	return t_viewport;
}

void rdp_viewport_zoom(rdp_zoom zoom, int pan_x, int pan_y)
{
	t_zoom_pending = true;
	t_zoom = zoom;
	t_pan_x = pan_x;
	t_pan_y = pan_y;
	t_zoom_requests++;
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
	if (down) {
		t_click_x = x;
		t_click_y = y;
	}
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
	rdp_zoom zoom;
	u16 view_x; /* where the desktop must be in the viewport: for fit, where T08 put it */
	u16 view_y;
	u16 view_width;
	u16 view_height;
} layout;

static const layout s_layouts[] = {
	{ "400x240 1:1", 400, 240, RDP_ZOOM_FIT, 0, 0, 400, 240 },
	{ "600x360 fit", 600, 360, RDP_ZOOM_FIT, 0, 0, 400, 240 },
	{ "1200x720 fit", 1200, 720, RDP_ZOOM_FIT, 0, 0, 400, 240 },
	{ "1024x768 letterbox", 1024, 768, RDP_ZOOM_FIT, 40, 0, 320, 240 },
	{ "320x200 1:1", 320, 200, RDP_ZOOM_FIT, 0, 0, 320, 200 },
	{ "800x480 zoom 1:1", 800, 480, RDP_ZOOM_ONE, 0, 0, 400, 240 },
	{ "1200x720 zoom 1:1", 1200, 720, RDP_ZOOM_ONE, 0, 0, 400, 240 },
	{ "1024x200 zoom 1:1", 1024, 200, RDP_ZOOM_ONE, 0, 0, 400, 200 },
};

#define LAYOUTS (sizeof(s_layouts) / sizeof(s_layouts[0]))

static u32 s_rand = 1;

static u32 rnd(u32 n)
{
	s_rand = s_rand * 1103515245u + 12345u;
	return (s_rand >> 8) % n;
}

/* The screen pixel whose block of desktop pixels holds p, from the box filter's own tables (rdp_layout.c). */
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

/* The screen column (row) that must show desktop column (row) p in the layout the viewport holds. */
static int ref_x(int p)
{
	const rdp_layout *l = &t_scaler.layout;

	return l->x + (l->width == l->src_width ? p - l->src_x : block_of(p, l->src_width, l->width));
}

static int ref_y(int p)
{
	const rdp_layout *l = &t_scaler.layout;

	return l->y + (l->height == l->src_height ? p - l->src_y : block_of(p, l->src_height, l->height));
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
static void expected(u16 *out)
{
	memcpy(out, t_viewport, sizeof(t_viewport));
	if (t_cursor.kind != RDP_CURSOR_SHAPE || t_cursor.width == 0) {
		return;
	}
	int ox = ref_x(t_px) - t_cursor.hot_x;
	int oy = ref_y(t_py) - t_cursor.hot_y;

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
static u32 compare(int *first_x, int *first_y)
{
	static u16 want[W * H];
	u32 wrong = 0;

	expected(want);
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

/* The backend lays the viewport out again and fills it from the desktop, as rdp_graphics.c does. */
static void relayout(rdp_zoom zoom, int pan_x, int pan_y)
{
	rdp_layout layout = rdp_layout_make(t_desk_w, t_desk_h, zoom, pan_x, pan_y);

	if (rdp_layout_equal(&layout, &t_scaler.layout)) {
		return;
	}
	rdp_scaler_setup(&t_scaler, &layout);
	memset(t_viewport, 0, sizeof(t_viewport));
	rdp_scaler_copy(&t_scaler, (const u8 *)t_desk, DESK_MAX_W * sizeof(u16), 0, 0, t_desk_w, t_desk_h, t_viewport,
		&t_changed);
	rdp_region_fill(&t_changed);
	t_seq++;
}

/* The whole desktop copied into the viewport again, in the same layout. */
static void repaint(void)
{
	rdp_layout layout = t_scaler.layout;

	memset(&t_scaler.layout, 0, sizeof(t_scaler.layout));
	relayout(rdp_layout_cropped(&layout) ? RDP_ZOOM_ONE : RDP_ZOOM_FIT, layout.src_x, layout.src_y);
}

/* The view as it is set up for zoom: Y until it is. */
static void set_zoom(rdp_zoom zoom);

static void start(const layout *l, rdp_render_mode mode)
{
	memset(&s_st, 0, sizeof(s_st));
	t_desk_w = l->width;
	t_desk_h = l->height;
	for (size_t i = 0; i < DESK_MAX_W * DESK_MAX_H; i++) {
		t_desk[i] = (u16)(i * 2654435761u >> 16);
	}
	/* As rdp_graphics_reset() and rdp_graphics_start(): every session starts in fit. */
	memset(&t_scaler.layout, 0, sizeof(t_scaler.layout));
	t_zoom_pending = false;
	relayout(RDP_ZOOM_FIT, 0, 0);
	s_st.graphics.active = true;
	s_st.graphics.width = l->width;
	s_st.graphics.height = l->height;
	s_st.graphics.layout = t_scaler.layout;
	memset(t_fb, 0, sizeof(t_fb));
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
	set_zoom(l->zoom);
}

/* The connection thread, between updates: a zoom or pan asked for is drawn. */
static void backend_zoom(void)
{
	if (t_zoom_pending) {
		t_zoom_pending = false;
		relayout(t_zoom, t_pan_x, t_pan_y);
	}
}

static void frame(u32 down, u32 held, u32 up)
{
	backend_zoom();
	s_st.graphics.layout = t_scaler.layout;
	t_ms += 16;
	rdp_view_frame(&s_st, down, held, up);
}

static void set_zoom(rdp_zoom zoom)
{
	bool cropped = zoom == RDP_ZOOM_ONE && (t_desk_w > W || t_desk_h > H);

	if (rdp_view_zoom() != zoom) {
		frame(KEY_Y, 0, 0);
	}
	/*
	 * The view asks at its first frame of a session (one to one is kept from
	 * the last); the backend draws it before the next.
	 */
	for (int i = 0; i < 3 && rdp_layout_cropped(&t_scaler.layout) != cropped; i++) {
		frame(0, 0, 0);
	}
	CHECK(rdp_view_zoom() == zoom && rdp_layout_cropped(&t_scaler.layout) == cropped, "zoom not switched");
}

/* An update: a rectangle of the desktop painted, and copied into the viewport as rdp_graphics.c does. */
static void paint(int x0, int y0, int x1, int y1, u16 colour, bool pattern)
{
	x0 = x0 < 0 ? 0 : x0;
	y0 = y0 < 0 ? 0 : y0;
	x1 = x1 > t_desk_w ? t_desk_w : x1;
	y1 = y1 > t_desk_h ? t_desk_h : y1;
	if (x0 >= x1 || y0 >= y1) {
		return;
	}
	for (int y = y0; y < y1; y++) {
		for (int x = x0; x < x1; x++) {
			t_desk[y * DESK_MAX_W + x] = pattern ? (u16)(colour ^ (x * 7 + y * 13)) : colour;
		}
	}
	if (rdp_scaler_copy(&t_scaler, (const u8 *)t_desk, DESK_MAX_W * sizeof(u16), x0, y0, x1, y1, t_viewport,
		&t_changed)) {
		t_seq++;
	}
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

/* Fit is laid out as T08 did; one to one is a screen-sized window kept on the desktop, at every size and pan. */
static void test_layout(void)
{
	static const struct {
		int width;
		int height;
	} sizes[] = {
		{ 400, 240 }, { 600, 360 }, { 800, 480 }, { 1000, 600 }, { 1200, 720 }, { 1024, 768 }, { 1280, 720 },
		{ 1024, 200 }, { 200, 1024 }, { 320, 200 }, { 401, 240 }, { 400, 241 }, { 2048, 2048 },
	};

	for (size_t li = 0; li < LAYOUTS; li++) {
		const layout *l = &s_layouts[li];
		rdp_layout got = rdp_layout_make(l->width, l->height, l->zoom, 0, 0);

		CHECK(got.x == l->view_x && got.y == l->view_y && got.width == l->view_width && got.height == l->view_height,
			"%s: laid out %ux%u at %u,%u", l->name, got.width, got.height, got.x, got.y);
	}

	for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
		int dw = sizes[i].width;
		int dh = sizes[i].height;
		int ww = dw < W ? dw : W;
		int wh = dh < H ? dh : H;
		rdp_layout fit = rdp_layout_make(dw, dh, RDP_ZOOM_FIT, 0, 0);

		/* Fit: all of the desktop, in the viewport, the same factor both ways (to a pixel), centred. */
		CHECK(fit.src_x == 0 && fit.src_y == 0 && fit.src_width == dw && fit.src_height == dh, "%dx%d fit source", dw,
			dh);
		CHECK(fit.x + fit.width <= W && fit.y + fit.height <= H && (fit.width == W || fit.height == H ||
			!rdp_layout_scaled(&fit)), "%dx%d fit %ux%u at %u,%u", dw, dh, fit.width, fit.height, fit.x, fit.y);
		CHECK(abs(fit.width * dh - fit.height * dw) <= (dw > dh ? dw : dh), "%dx%d fit changes the shape: %ux%u", dw,
			dh, fit.width, fit.height);
		CHECK(!rdp_layout_cropped(&fit), "%dx%d fit is cropped", dw, dh);

		for (int round = 0; round < 200; round++) {
			int px = (int)rnd((u32)dw + 400) - 200;
			int py = (int)rnd((u32)dh + 400) - 200;
			int want_x = px < 0 ? 0 : (px > dw - ww ? dw - ww : px);
			int want_y = py < 0 ? 0 : (py > dh - wh ? dh - wh : py);
			rdp_layout one = rdp_layout_make(dw, dh, RDP_ZOOM_ONE, px, py);

			if (round == 0) {
				px = 0;
				py = 0;
				one = rdp_layout_make(dw, dh, RDP_ZOOM_ONE, dw, dh);
				want_x = dw - ww;
				want_y = dh - wh;
			}
			CHECK(!rdp_layout_scaled(&one) && one.width == ww && one.height == wh && one.x == 0 && one.y == 0 &&
				one.src_x == want_x && one.src_y == want_y && one.desk_width == dw && one.desk_height == dh,
				"%dx%d one to one from %d,%d: %ux%u of it from %u,%u at %u,%u", dw, dh, px, py, one.src_width,
				one.src_height, one.src_x, one.src_y, one.x, one.y);
			CHECK(rdp_layout_cropped(&one) == (dw > W || dh > H), "%dx%d one to one cropped", dw, dh);
			for (int p = 0; p < 4; p++) {
				int x = one.src_x + (int)rnd(ww);
				int y = one.src_y + (int)rnd(wh);

				CHECK(rdp_layout_view_x(&one, x) == x - one.src_x && rdp_layout_view_y(&one, y) == y - one.src_y,
					"%dx%d one to one maps %d,%d to %d,%d", dw, dh, x, y, rdp_layout_view_x(&one, x),
					rdp_layout_view_y(&one, y));
			}
			/* Left of or above the window: off the screen, one pixel per desktop pixel. */
			CHECK(one.src_x == 0 || rdp_layout_view_x(&one, one.src_x - 1) == -1, "%dx%d left of the window", dw, dh);
			CHECK(one.src_y == 0 || rdp_layout_view_y(&one, one.src_y - 1) == -1, "%dx%d above the window", dw, dh);
		}
		/* A desktop that fits is shown the same way in both. */
		if (dw <= W && dh <= H) {
			rdp_layout one = rdp_layout_make(dw, dh, RDP_ZOOM_ONE, 50, 50);

			CHECK(rdp_layout_equal(&one, &fit), "%dx%d fits but one to one differs from fit", dw, dh);
		}
	}
	{
		rdp_layout none = rdp_layout_make(0, 0, RDP_ZOOM_ONE, 0, 0);

		CHECK(none.width == 0 && none.src_width == 0, "no desktop, a layout");
	}
}

/* Viewport pixel x, y of the layout, by an independent reference: the desktop pixel, or its block's average. */
static u16 ref_pixel(const rdp_layout *l, int x, int y)
{
	int x0;
	int x1;
	int y0;
	int y1;
	u32 r = 0;
	u32 g = 0;
	u32 b = 0;
	u32 n;

	if (!rdp_layout_scaled(l)) {
		return t_desk[(l->src_y + y) * DESK_MAX_W + l->src_x + x];
	}
	x0 = x * l->src_width / l->width;
	x1 = (x + 1) * l->src_width / l->width;
	y0 = y * l->src_height / l->height;
	y1 = (y + 1) * l->src_height / l->height;
	n = (u32)((x1 - x0) * (y1 - y0));
	for (int sy = y0; sy < y1; sy++) {
		for (int sx = x0; sx < x1; sx++) {
			u16 p = t_desk[sy * DESK_MAX_W + sx];

			r += p >> 11;
			g += (p >> 5) & 0x3F;
			b += p & 0x1F;
		}
	}
	return (u16)((((r * 2 + n) / (2 * n)) << 11) | (((g * 2 + n) / (2 * n)) << 5) | ((b * 2 + n) / (2 * n)));
}

/* The same pixel, allowing the box filter's rounding: its reciprocal 65536 / n is truncated, a channel one off. */
static bool same_pixel(u16 got, u16 want, bool scaled)
{
	if (!scaled) {
		return got == want;
	}
	return abs((got >> 11) - (want >> 11)) <= 1 && abs(((got >> 5) & 0x3F) - ((want >> 5) & 0x3F)) <= 1 &&
		abs((got & 0x1F) - (want & 0x1F)) <= 1;
}

/* Every viewport pixel against ref_pixel(), outside the desktop black. Returns the wrong ones. */
static u32 check_viewport(const char *what, int round)
{
	const rdp_layout *l = &t_scaler.layout;
	u32 wrong = 0;

	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			bool inside = x >= l->x && x < l->x + l->width && y >= l->y && y < l->y + l->height;
			u16 want = inside ? ref_pixel(l, x - l->x, y - l->y) : 0;

			if (!same_pixel(t_viewport[y * W + x], want, inside && rdp_layout_scaled(l)) && wrong++ == 0) {
				CHECK(false, "%s (%d): viewport %d,%d is %04X, want %04X", what, round, x, y, t_viewport[y * W + x],
					want);
			}
		}
	}
	return wrong;
}

/*
 * The scaler against the desktop: the whole of it laid out in every
 * layout, then random updates, each copied as it is painted. Every pixel
 * the update changed is in the changed region.
 */
static void test_scaler(void)
{
	static u16 before[W * H];

	for (size_t li = 0; li < LAYOUTS; li++) {
		const layout *l = &s_layouts[li];
		u32 wrong = 0;

		for (int pan = 0; pan < (l->zoom == RDP_ZOOM_ONE ? 6 : 1); pan++) {
			t_desk_w = l->width;
			t_desk_h = l->height;
			for (size_t i = 0; i < DESK_MAX_W * DESK_MAX_H; i++) {
				t_desk[i] = (u16)rnd(65536);
			}
			memset(&t_scaler.layout, 0, sizeof(t_scaler.layout));
			relayout(l->zoom, (int)rnd(l->width), (int)rnd(l->height));
			wrong += check_viewport(l->name, -1);

			for (int round = 0; round < 60 && wrong == 0; round++) {
				int x = (int)rnd(l->width) - 8;
				int y = (int)rnd(l->height) - 8;
				int w = 1 + (int)rnd(rnd(4) == 0 ? l->width : 40);
				int h = 1 + (int)rnd(rnd(4) == 0 ? l->height : 30);

				memcpy(before, t_viewport, sizeof(before));
				rdp_region_clear(&t_changed);
				paint(x, y, x + w, y + h, (u16)rnd(65536), true);
				wrong += check_viewport(l->name, round);
				for (int vy = 0; vy < H; vy++) {
					for (int vx = 0; vx < W; vx++) {
						bool changed = t_viewport[vy * W + vx] != before[vy * W + vx];

						if (changed && !rdp_region_contains(&t_changed, vx, vy) && wrong++ == 0) {
							CHECK(false, "%s (%d): viewport %d,%d changed outside the region", l->name, round, vx, vy);
						}
					}
				}
			}
		}
		CHECK(wrong == 0, "%s: %u viewport pixels wrong", l->name, wrong);
	}
}

/*
 * One to one, the Circle Pad drives the pointer to each edge of the desktop
 * in turn: the window follows it there, the pointer never leaves the
 * screen, and away from the desktop's edges it stays the margin inside the
 * window. The screen is exact after every frame. Y goes back to fit, and a
 * host jump far away brings the window along.
 */
static void test_follow(void)
{
	static const struct {
		s16 dx;
		s16 dy;
		const char *edge;
	} moves[] = {
		{ 155, 0, "right" },
		{ 0, -155, "bottom" },
		{ -155, 0, "left" },
		{ 0, 155, "top" },
		{ 155, -155, "bottom right" },
	};

	for (size_t li = 0; li < LAYOUTS; li++) {
		const layout *l = &s_layouts[li];
		u32 off = 0;
		u32 lagging = 0;
		u32 wrong = 0;
		u32 requests;
		int x;
		int y;

		if (l->zoom != RDP_ZOOM_ONE) {
			continue;
		}
		start(l, RDP_RENDER_DIRTY);
		/* Y centred the window on the pointer. */
		CHECK(abs(ref_x(t_px) - t_scaler.layout.src_width / 2) <= 1 &&
				abs(ref_y(t_py) - t_scaler.layout.src_height / 2) <= 1,
			"%s: pointer at %d,%d on the screen after Y, not the middle", l->name, ref_x(t_px), ref_y(t_py));

		for (size_t m = 0; m < sizeof(moves) / sizeof(moves[0]); m++) {
			int want_x = moves[m].dx > 0 ? l->width - 1 : (moves[m].dx < 0 ? 0 : -1);
			int want_y = moves[m].dy < 0 ? l->height - 1 : (moves[m].dy > 0 ? 0 : -1);

			t_pad.dx = moves[m].dx;
			t_pad.dy = moves[m].dy;
			for (int f = 0; f < 400; f++) {
				int sx;
				int sy;

				t_zoom_late = rnd(2) == 0;
				frame(0, 0, 0);
				t_zoom_late = false;
				sx = ref_x(t_px);
				sy = ref_y(t_py);
				/* The window catches up a frame later: the pointer may be up to a frame's move into the margin. */
				if (sx < 0 || sx >= W || sy < 0 || sy >= H) {
					if (off++ == 0) {
						CHECK(false, "%s, %s: pointer %d,%d off the screen at %d,%d", l->name, moves[m].edge, t_px,
							t_py, sx, sy);
					}
				} else if ((t_scaler.layout.src_x > 0 && sx < 64 - 8) ||
					(t_scaler.layout.src_x + t_scaler.layout.src_width < l->width && sx > W - 1 - 64 + 8) ||
					(t_scaler.layout.src_y > 0 && sy < 40 - 8) ||
					(t_scaler.layout.src_y + t_scaler.layout.src_height < l->height && sy > H - 1 - 40 + 8)) {
					if (lagging++ == 0) {
						CHECK(false, "%s, %s: pointer at %d,%d on the screen, in the margin but not followed",
							l->name, moves[m].edge, sx, sy);
					}
				}
				if (compare(&x, &y) != 0 && wrong++ == 0) {
					CHECK(false, "%s, %s, frame %d: screen wrong at %d,%d", l->name, moves[m].edge, f, x, y);
				}
			}
			CHECK((want_x < 0 || t_px == want_x) && (want_y < 0 || t_py == want_y),
				"%s: the pointer did not reach the %s edge: %d,%d", l->name, moves[m].edge, t_px, t_py);
			/* The desktop's edge is on the screen, and the pointer on it. */
			CHECK((want_x != 0 || t_scaler.layout.src_x == 0) &&
					(want_x != l->width - 1 || t_scaler.layout.src_x + t_scaler.layout.src_width == l->width) &&
					(want_y != 0 || t_scaler.layout.src_y == 0) &&
					(want_y != l->height - 1 || t_scaler.layout.src_y + t_scaler.layout.src_height == l->height),
				"%s: the %s edge is not on the screen: window from %u,%u", l->name, moves[m].edge,
				t_scaler.layout.src_x, t_scaler.layout.src_y);
		}
		CHECK(off == 0 && lagging == 0 && wrong == 0, "%s: %u frames off the screen, %u not followed, %u wrong",
			l->name, off, lagging, wrong);

		/* Still: no more requests. */
		t_pad.dx = 0;
		t_pad.dy = 0;
		frame(0, 0, 0);
		requests = t_zoom_requests;
		for (int f = 0; f < 30; f++) {
			frame(0, 0, 0);
		}
		CHECK(t_zoom_requests == requests, "%s: %u zoom requests while nothing moved", l->name,
			t_zoom_requests - requests);

		/* The host jumps the pointer to the far corner: the window goes with it. */
		host_moves_pointer(l, l->width - 10, l->height - 10);
		frame(0, 0, 0);
		frame(0, 0, 0);
		CHECK(ref_x(t_px) >= 0 && ref_x(t_px) < W && ref_y(t_py) >= 0 && ref_y(t_py) < H,
			"%s: host jump to %d,%d not followed (%d,%d)", l->name, t_px, t_py, ref_x(t_px), ref_y(t_py));
		CHECK(compare(&x, &y) == 0, "%s: screen wrong after the host jump at %d,%d", l->name, x, y);

		/* Y: fit again, the whole desktop; moving the pointer asks for nothing more. */
		set_zoom(RDP_ZOOM_FIT);
		CHECK(!rdp_layout_cropped(&t_scaler.layout), "%s: Y did not go back to fit", l->name);
		CHECK(compare(&x, &y) == 0, "%s: screen wrong after fit at %d,%d", l->name, x, y);
		requests = t_zoom_requests;
		t_pad.dx = -155;
		for (int f = 0; f < 60; f++) {
			frame(0, 0, 0);
		}
		t_pad.dx = 0;
		CHECK(t_zoom_requests == requests, "%s: %u zoom requests in fit", l->name, t_zoom_requests - requests);
		rdp_view_show(false);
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
				int w = rnd(4) == 0 ? (int)rnd(l->width) : 1 + (int)rnd(24);
				int h = rnd(4) == 0 ? (int)rnd(l->height) : 1 + (int)rnd(16);

				x = (int)rnd(l->width) - 8;
				y = (int)rnd(l->height) - 8;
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
			paint(t_px - 4, t_py - 4, t_px + 6, t_py + 6, (u16)rnd(65536), false);
		} else if (roll < 643) {
			/* Y: fit or one to one, applied by the backend before the next frame. */
			down = KEY_Y;
		}
		if (roll >= 600 || roll < 520) {
			if (rnd(3) == 0) {
				t_pad.dx = 0;
				t_pad.dy = 0;
			}
		}

		t_zoom_late = rnd(2) == 0;
		frame(down, 0, 0);
		t_zoom_late = false;
		t_keyboard_scribbles = false;
		wrong = compare(&x, &y);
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
	CHECK(compare(&x, &y) == 0, "stale rectangle not repaired (%d,%d)", x, y);

	/* A cursor blended twice: what drawing it over itself would leave. */
	cx = ref_x(t_px);
	cy = ref_y(t_py);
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
	CHECK(compare(&x, &y) == 0, "double-blended cursor not repaired (%d,%d)", x, y);
	rdp_view_show(false);
}

/*
 * A one-pixel cursor lands on the screen pixel that shows the desktop pixel
 * the pointer is on, and a click there goes to that desktop pixel. One to
 * one, that pixel of the viewport is the desktop pixel itself, wherever the
 * window has been panned to follow the pointer.
 */
static void test_pointer(void)
{
	for (size_t li = 0; li < LAYOUTS; li++) {
		const layout *l = &s_layouts[li];
		u32 wrong = 0;
		u32 shown = 0;
		u32 clicked = 0;

		start(l, RDP_RENDER_DIRTY);
		memset(&t_cursor, 0, sizeof(t_cursor));
		t_cursor.kind = RDP_CURSOR_SHAPE;
		t_cursor.width = 1;
		t_cursor.height = 1;
		t_cursor.pixels[0] = 0xFF000000u; /* opaque black */
		t_cursor_generation++;
		for (size_t i = 0; i < DESK_MAX_W * DESK_MAX_H; i++) {
			t_desk[i] = (u16)(0x8000 | (i * 2654435761u >> 17)); /* never black */
		}
		repaint();
		frame(0, 0, 0);

		for (int p = 0; p < l->width; p++) {
			int py = p * l->height / l->width;
			int want_x;
			int want_y;

			host_moves_pointer(l, p, py);
			/* The view asks for the pan in this frame; the backend draws it before the next. */
			frame(0, 0, 0);
			frame(KEY_A, KEY_A, 0);
			frame(0, 0, KEY_A);
			want_x = ref_x(p);
			want_y = ref_y(py);
			if (want_x < 0 || want_x >= W || want_y < 0 || want_y >= H) {
				if (shown++ == 0) {
					CHECK(false, "%s: desktop %d,%d is not on the screen (%d,%d)", l->name, p, py, want_x, want_y);
				}
				continue;
			}
			if (t_fb[want_x * H + (H - 1 - want_y)] != 0x0000) {
				if (wrong++ == 0) {
					CHECK(false, "%s: desktop %d,%d is shown at %d,%d but the cursor is not there", l->name, p, py,
						want_x, want_y);
				}
			}
			if (l->zoom == RDP_ZOOM_ONE && t_viewport[want_y * W + want_x] != t_desk[py * DESK_MAX_W + p]) {
				if (wrong++ == 0) {
					CHECK(false, "%s: screen %d,%d does not show desktop %d,%d", l->name, want_x, want_y, p, py);
				}
			}
			if (t_click_x != p || t_click_y != py) {
				if (clicked++ == 0) {
					CHECK(false, "%s: click at desktop %d,%d went to %d,%d", l->name, p, py, t_click_x, t_click_y);
				}
			}
		}
		CHECK(wrong == 0, "%s: cursor misplaced at %u of %u positions", l->name, wrong, l->width);
		CHECK(shown == 0, "%s: pointer off the screen at %u of %u positions", l->name, shown, l->width);
		CHECK(clicked == 0, "%s: clicks misplaced at %u of %u positions", l->name, clicked, l->width);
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
		CHECK(compare(&x, &y) == 0, "workload %s, %s: screen wrong at %d,%d", name,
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
	{
		int before = s_failures;

		test_layout();
		fprintf(results, "layout: %s\n", s_failures == before ? "ok" : "FAIL");
		before = s_failures;
		test_scaler();
		fprintf(results, "scaler: %s\n", s_failures == before ? "ok" : "FAIL");
	}

	for (size_t li = 0; li < LAYOUTS; li++) {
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
		before = s_failures;
		test_follow();
		fprintf(results, "follow: %s\n", s_failures == before ? "ok" : "FAIL");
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
