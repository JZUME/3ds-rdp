/*
 * Desktop view (T08, T09): presents the session's 400 x 240 viewport on the
 * top screen with the remote cursor over it, turns the 3DS buttons into RDP
 * pointer and keyboard input, and shows the session panel on the bottom
 * screen. Main thread only.
 *
 * The viewport holds the whole desktop, scaled down to fit if it is larger
 * than the screen (rdp_graphics.c). The pointer moves in desktop pixels and
 * is drawn at its place in the viewport; the cursor keeps its own size.
 *
 * The top screen is the console's RGB565 framebuffer, single-buffered
 * (consoleInit() sets both), so the desktop is drawn straight into it and
 * the main loop's gfxFlushBuffers() makes it visible. The framebuffer is
 * rotated: 240 pixels a column, 400 columns, pixel (x, y) of the screen at
 * x * 240 + 239 - y. Only what changed since the last frame is copied
 * (T09): the 8 x 8 tiles the updates touched (rdp_viewport_acquire()) and
 * the cursor's old and new places, as rectangles that do not overlap.
 *
 * The cursor is blended over the screen, so it must be drawn exactly once
 * over freshly copied pixels: whenever a copied tile touches it, all of it
 * is copied again and redrawn, and it is not drawn otherwise. The render
 * modes in rdp_view.h compare this with simpler paths, and check it.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <3ds.h>

#include "diag/diag.h"
#include "platform/platform.h"
#include "rdp_view.h"
#include "ui/ui.h"

#define SCREEN_W RDP_VIEWPORT_WIDTH
#define SCREEN_H RDP_VIEWPORT_HEIGHT

/* Circle Pad: values reach about +-155; below this the pad is at rest. */
#define PAD_DEADZONE 16
/* Pointer speed: deflection squared over this, in 1/256 pixel a frame (about 7 px a frame at full tilt). */
#define PAD_DIVISOR 2800

/* Held D-pad keys and shoulder wheel: first repeat, then every. */
#define KEY_REPEAT_DELAY_MS 500
#define KEY_REPEAT_MS 50
#define WHEEL_REPEAT_DELAY_MS 400
#define WHEEL_REPEAT_MS 100

#define PANEL_EVERY_FRAMES 10
#define PRESENT_LOG_MS 10000

/* Typed text, in characters (two input events each). */
#define TEXT_MAX 128

/* Check mode: stale pixels or cursor errors logged one by one, then only counted. */
#define CHECK_LOG_MAX 8
/* Check mode also compares frames that drew nothing this often, in case something else drew on the screen. */
#define CHECK_IDLE_MS 1000

typedef struct {
	int x0, y0, x1, y1; /* x0 >= x1 or y0 >= y1: empty */
} rect;

typedef struct {
	u32 count;
	u64 total_us;
	u32 max_us;
} timing;

/* Presentation in one render mode. */
typedef struct {
	timing present; /* frames that drew something */
	u64 pixels;     /* copied from the viewport */
	u64 rects;
	u32 frames;     /* frames shown in this mode */
} render_stats;

static const char *const s_render_names[RDP_RENDER_COUNT] = { "dirty", "check", "box", "full" };

/* Kept across sessions, so a mode can be chosen once and used for a whole test. */
static rdp_render_mode s_mode;

static bool s_shown;
static bool s_full;
/* Set by the APT hook when the app comes back from the HOME Menu or sleep. */
static volatile bool s_resumed;
static bool s_apt_hooked;
static aptHookCookie s_apt_cookie;
static bool s_cursor_dirty;
static bool s_bad_screen_logged;

/* Pointer position in desktop pixels (-1 until the desktop size is known), and its 1/256 pixel remainders. */
static int s_px;
static int s_py;

/* The desktop's size, and where the viewport shows it (all of it, scaled down if larger). */
static int s_desk_w;
static int s_desk_h;
static int s_view_x;
static int s_view_y;
static int s_view_w;
static int s_view_h;
static int s_fx;
static int s_fy;
static u32 s_position_generation;

static rdp_cursor s_cursor;
static u32 s_cursor_generation;
static u16 s_cursor_rgb[RDP_POINTER_MAX * RDP_POINTER_MAX];
static u8 s_cursor_alpha[RDP_POINTER_MAX * RDP_POINTER_MAX];
static rect s_cursor_drawn;

static bool s_left;
static bool s_right;
static bool s_key_held[RDP_KEY_COUNT];
static u64 s_key_next_ms[RDP_KEY_COUNT];
static u64 s_wheel_next_ms;

static u32 s_presented_seq;
static u32 s_marker_done;

/* The rectangles of one frame's dirty region. */
static rdp_rect s_rects[RDP_REGION_RECTS_MAX];

/* Presentation figures: the whole session per mode, and the current mode at the last periodic log line. */
static render_stats s_render[RDP_RENDER_COUNT];
static render_stats s_render_logged;
static timing s_flush;
static u32 s_frames_shown;
static u64 s_log_ms;

/* Check mode: the comparisons, and what they found. */
static timing s_check;
static u64 s_check_ms;
static u32 s_stale_frames;
static u64 s_stale_pixels;
static u32 s_cursor_frames;
static u64 s_cursor_pixels;

/* Latency probes answered and shown on screen. */
static u32 s_latency_count;
static u64 s_latency_total_us;
static u32 s_latency_max_us;
static u64 s_latency_sent_us;   /* queued to sent */
static u64 s_latency_update_us; /* sent to the first viewport update */
static u64 s_latency_screen_us; /* that update to the end of its presentation */
static u32 s_latency_last_us;
static char s_note[40];

/*
 * The system arrow, drawn when the host asks for its default pointer:
 * 'X' black outline, '.' white, ' ' transparent. Hotspot at the tip.
 */
static const char *const s_arrow[] = {
	"X",
	"XX",
	"X.X",
	"X..X",
	"X...X",
	"X....X",
	"X.....X",
	"X......X",
	"X.......X",
	"X........X",
	"X.........X",
	"X......XXXXX",
	"X...X..X",
	"X..XX..X",
	"X.X  X..X",
	"XX   X..X",
	"X     X..X",
	"      X..X",
	"       XX",
};

static void time_add(timing *t, u64 us)
{
	u32 value = us > UINT32_MAX ? UINT32_MAX : (u32)us;

	t->count++;
	t->total_us += value;
	if (value > t->max_us) {
		t->max_us = value;
	}
}

static bool rect_empty(const rect *r)
{
	return r->x0 >= r->x1 || r->y0 >= r->y1;
}

static void rect_union(rect *r, const rect *add)
{
	if (rect_empty(add)) {
		return;
	}
	if (rect_empty(r)) {
		*r = *add;
		return;
	}
	r->x0 = add->x0 < r->x0 ? add->x0 : r->x0;
	r->y0 = add->y0 < r->y0 ? add->y0 : r->y0;
	r->x1 = add->x1 > r->x1 ? add->x1 : r->x1;
	r->y1 = add->y1 > r->y1 ? add->y1 : r->y1;
}

static void region_add_rect(rdp_region *region, const rect *r)
{
	rdp_region_add(region, r->x0, r->y0, r->x1, r->y1);
}

static bool region_overlaps_rect(const rdp_region *region, const rect *r)
{
	return rdp_region_overlaps(region, r->x0, r->y0, r->x1, r->y1);
}

/* Box mode: the region grows to its bounding box. */
static void region_to_box(rdp_region *region)
{
	rdp_rect bounds = rdp_region_bounds(region);

	rdp_region_add(region, bounds.x0, bounds.y0, bounds.x1, bounds.y1);
}

static void rect_clip_screen(rect *r)
{
	r->x0 = r->x0 < 0 ? 0 : r->x0;
	r->y0 = r->y0 < 0 ? 0 : r->y0;
	r->x1 = r->x1 > SCREEN_W ? SCREEN_W : r->x1;
	r->y1 = r->y1 > SCREEN_H ? SCREEN_H : r->y1;
}

static u16 rgb565(u32 r, u32 g, u32 b)
{
	return (u16)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

/* --- Cursor -------------------------------------------------------------- */

/* Turn the host's shape (or the built-in arrow) into RGB565 and alpha once, not every frame. */
static void prepare_cursor(void)
{
	if (s_cursor.kind == RDP_CURSOR_DEFAULT) {
		size_t rows = sizeof(s_arrow) / sizeof(s_arrow[0]);

		memset(s_cursor_alpha, 0, sizeof(s_cursor_alpha));
		s_cursor.width = 12;
		s_cursor.height = (u16)rows;
		s_cursor.hot_x = 0;
		s_cursor.hot_y = 0;
		for (size_t y = 0; y < rows; y++) {
			for (size_t x = 0; s_arrow[y][x] != '\0'; x++) {
				size_t i = y * RDP_POINTER_MAX + x;

				if (s_arrow[y][x] != ' ') {
					s_cursor_rgb[i] = s_arrow[y][x] == 'X' ? 0x0000 : 0xFFFF;
					s_cursor_alpha[i] = 255;
				}
			}
		}
		return;
	}

	for (u32 y = 0; y < s_cursor.height; y++) {
		for (u32 x = 0; x < s_cursor.width; x++) {
			size_t i = y * RDP_POINTER_MAX + x;
			const u8 *bgra = (const u8 *)&s_cursor.pixels[i];

			s_cursor_rgb[i] = rgb565(bgra[2], bgra[1], bgra[0]);
			s_cursor_alpha[i] = bgra[3];
		}
	}
}

/* Follow the desktop's size and its place in the viewport; the first time, put the pointer in the middle. */
static void update_layout(const rdp_graphics *gfx)
{
	int w = gfx->width > 0 ? gfx->width : SCREEN_W;
	int h = gfx->height > 0 ? gfx->height : SCREEN_H;
	int vw = gfx->view_width > 0 ? gfx->view_width : (w < SCREEN_W ? w : SCREEN_W);
	int vh = gfx->view_height > 0 ? gfx->view_height : (h < SCREEN_H ? h : SCREEN_H);

	if (w == s_desk_w && h == s_desk_h && vw == s_view_w && vh == s_view_h && gfx->view_x == s_view_x &&
		gfx->view_y == s_view_y) {
		return;
	}
	s_desk_w = w;
	s_desk_h = h;
	s_view_x = gfx->view_x;
	s_view_y = gfx->view_y;
	s_view_w = vw;
	s_view_h = vh;
	if (s_px < 0 || s_py < 0) {
		s_px = w / 2;
		s_py = h / 2;
	}
	s_px = s_px < w ? s_px : w - 1;
	s_py = s_py < h ? s_py : h - 1;
	s_cursor_dirty = true;
}

/*
 * Where the pointer's hotspot is on the screen: the screen pixel whose
 * block of desktop pixels holds it. rdp_graphics.c averages desktop pixels
 * floor(c * desk / view) up to floor((c + 1) * desk / view) - 1 into screen
 * pixel c, so desktop pixel p is in block ((p + 1) * view - 1) / desk. Plain
 * p * view / desk is one block short whenever a block starts at p (at 1.5x,
 * desktop pixel 1 is shown in screen pixel 1, not 0). One to one, it is p.
 */
static int screen_x(void)
{
	return s_view_x + ((s_px + 1) * s_view_w - 1) / s_desk_w;
}

static int screen_y(void)
{
	return s_view_y + ((s_py + 1) * s_view_h - 1) / s_desk_h;
}

static rect cursor_rect(void)
{
	rect r = { 0, 0, 0, 0 };

	if (s_cursor.kind == RDP_CURSOR_HIDDEN || s_cursor.width == 0) {
		return r;
	}
	r.x0 = screen_x() - s_cursor.hot_x;
	r.y0 = screen_y() - s_cursor.hot_y;
	r.x1 = r.x0 + s_cursor.width;
	r.y1 = r.y0 + s_cursor.height;
	rect_clip_screen(&r);
	return r;
}

static u16 blend(u16 dst, u16 src, u32 alpha)
{
	u32 inv = 255 - alpha;
	u32 r = (((src >> 11) & 0x1F) * alpha + ((dst >> 11) & 0x1F) * inv) / 255;
	u32 g = (((src >> 5) & 0x3F) * alpha + ((dst >> 5) & 0x3F) * inv) / 255;
	u32 b = ((src & 0x1F) * alpha + (dst & 0x1F) * inv) / 255;

	return (u16)((r << 11) | (g << 5) | b);
}

/* One cursor pixel (index i of the shape) over the pixel under it: opaque, blended or transparent. */
static u16 cursor_over(u16 under, size_t i)
{
	u32 alpha = s_cursor_alpha[i];

	if (alpha >= 250) {
		return s_cursor_rgb[i];
	}
	return alpha != 0 ? blend(under, s_cursor_rgb[i], alpha) : under;
}

/* Over freshly copied pixels only: drawn twice, its translucent parts would darken. */
static void draw_cursor(u16 *fb, const rect *on_screen)
{
	int ox = screen_x() - s_cursor.hot_x;
	int oy = screen_y() - s_cursor.hot_y;

	for (int y = on_screen->y0; y < on_screen->y1; y++) {
		for (int x = on_screen->x0; x < on_screen->x1; x++) {
			size_t i = (size_t)(y - oy) * RDP_POINTER_MAX + (size_t)(x - ox);
			u16 *pixel = &fb[x * SCREEN_H + (SCREEN_H - 1 - y)];

			*pixel = cursor_over(*pixel, i);
		}
	}
}

/* --- Presentation -------------------------------------------------------- */

/* Copy a rectangle of the row-major viewport into the rotated framebuffer, one screen column at a time. */
static void blit(u16 *fb, const u16 *viewport, const rdp_rect *r)
{
	for (int x = r->x0; x < r->x1; x++) {
		u16 *dst = &fb[x * SCREEN_H + (SCREEN_H - r->y1)];
		const u16 *src = &viewport[(r->y1 - 1) * SCREEN_W + x];

		for (int y = r->y1; y > r->y0; y--) {
			*dst++ = *src;
			src -= SCREEN_W;
		}
	}
}

static u16 *top_framebuffer(void)
{
	u16 width = 0;
	u16 height = 0;
	u16 *fb = (u16 *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &width, &height);

	if (fb == NULL || width != SCREEN_H || height != SCREEN_W || gfxGetScreenFormat(GFX_TOP) != GSP_RGB565_OES) {
		if (!s_bad_screen_logged) {
			s_bad_screen_logged = true;
			diag_logf("rdp view: top framebuffer %ux%u format %d, not 240x400 RGB565: not drawn", width, height,
				(int)gfxGetScreenFormat(GFX_TOP));
		}
		return NULL;
	}
	return fb;
}

static bool in_rect(const rect *r, int x, int y)
{
	return x >= r->x0 && x < r->x1 && y >= r->y0 && y < r->y1;
}

/*
 * Check mode: every screen pixel against the viewport, except under the
 * cursor, which count_cursor_errors() checks, and where the cursor still
 * covers it from an earlier frame (the part of s_cursor_drawn this frame
 * did not copy; if that is wrong, the next frame finds it). Caller holds
 * the viewport. Returns the stale pixels, and their bounds.
 */
static u32 count_stale(const u16 *fb, const u16 *viewport, const rdp_region *copied, const rect *cursor,
	rect *bounds)
{
	u32 stale = 0;

	memset(bounds, 0, sizeof(*bounds));
	for (int x = 0; x < SCREEN_W; x++) {
		const u16 *column = &fb[x * SCREEN_H + SCREEN_H - 1];

		for (int y = 0; y < SCREEN_H; y++) {
			if (in_rect(cursor, x, y) || (in_rect(&s_cursor_drawn, x, y) && !rdp_region_contains(copied, x, y))) {
				continue;
			}
			if (column[-y] != viewport[y * SCREEN_W + x]) {
				rect one = { x, y, x + 1, y + 1 };

				stale++;
				rect_union(bounds, &one);
			}
		}
	}
	return stale;
}

/* Check mode, after the cursor: its pixels on the screen against the cursor drawn once over the viewport. */
static u32 count_cursor_errors(const u16 *fb, const u16 *viewport, const rect *cursor)
{
	int ox = screen_x() - s_cursor.hot_x;
	int oy = screen_y() - s_cursor.hot_y;
	u32 errors = 0;

	for (int y = cursor->y0; y < cursor->y1; y++) {
		for (int x = cursor->x0; x < cursor->x1; x++) {
			size_t i = (size_t)(y - oy) * RDP_POINTER_MAX + (size_t)(x - ox);

			if (fb[x * SCREEN_H + (SCREEN_H - 1 - y)] != cursor_over(viewport[y * SCREEN_W + x], i)) {
				errors++;
			}
		}
	}
	return errors;
}

/*
 * Check mode: compare the screen with the viewport and the cursor, log and
 * count what is wrong, and repair it so each fault is counted once. Caller
 * holds the viewport; the cursor is drawn already if it was going to be.
 */
static void check_frame(u16 *fb, const u16 *viewport, const rdp_region *copied, const rect *cursor)
{
	static const rdp_rect all = { 0, 0, SCREEN_W, SCREEN_H };
	u64 start = diag_now_us();
	rect bounds;
	u32 stale = count_stale(fb, viewport, copied, cursor, &bounds);
	u32 cursor_errors = rect_empty(cursor) ? 0 : count_cursor_errors(fb, viewport, cursor);

	if (stale != 0) {
		s_stale_frames++;
		s_stale_pixels += stale;
		if (s_stale_frames <= CHECK_LOG_MAX) {
			diag_logf("rdp check: %lu stale pixels in %dx%d at %d,%d (frame %lu), repaired", (unsigned long)stale,
				bounds.x1 - bounds.x0, bounds.y1 - bounds.y0, bounds.x0, bounds.y0, (unsigned long)s_frames_shown);
		}
	}
	if (cursor_errors != 0) {
		s_cursor_frames++;
		s_cursor_pixels += cursor_errors;
		if (s_cursor_frames <= CHECK_LOG_MAX) {
			diag_logf("rdp check: %lu cursor pixels wrong in %dx%d at %d,%d (frame %lu), repaired",
				(unsigned long)cursor_errors, cursor->x1 - cursor->x0, cursor->y1 - cursor->y0, cursor->x0,
				cursor->y0, (unsigned long)s_frames_shown);
		}
	}
	if (stale != 0 || cursor_errors != 0) {
		blit(fb, viewport, &all);
		if (!rect_empty(cursor)) {
			draw_cursor(fb, cursor);
		}
	}
	time_add(&s_check, diag_now_us() - start);
}

static void present(void)
{
	u16 *fb = top_framebuffer();
	u64 start = diag_now_us();
	u64 checked_us = 0;
	render_stats *stats = &s_render[s_mode];
	bool check = s_mode == RDP_RENDER_CHECK;
	const u16 *viewport;
	rdp_region dirty;
	rect cursor;
	bool cursor_redraw;
	size_t count = 0;
	u32 seq;

	if (fb == NULL) {
		return;
	}

	viewport = rdp_viewport_acquire(&dirty, &seq);
	if (viewport == NULL) {
		return;
	}
	if (s_full || s_mode == RDP_RENDER_FULL) {
		rdp_region_fill(&dirty);
	}

	/* Restore what the cursor covered and draw it again where it is now, whole. */
	cursor = cursor_rect();
	cursor_redraw = s_cursor_dirty;
	if (s_cursor_dirty) {
		region_add_rect(&dirty, &s_cursor_drawn);
		region_add_rect(&dirty, &cursor);
	}
	for (;;) {
		if (s_mode == RDP_RENDER_BOX) {
			region_to_box(&dirty);
		}
		/* A tile over part of the cursor is copied: copy the rest of it too, and draw it again. */
		if (cursor_redraw || rect_empty(&cursor) || !region_overlaps_rect(&dirty, &cursor)) {
			break;
		}
		cursor_redraw = true;
		region_add_rect(&dirty, &cursor);
	}

	if (!rdp_region_empty(&dirty)) {
		count = rdp_region_rects(&dirty, s_rects);
		for (size_t i = 0; i < count; i++) {
			blit(fb, viewport, &s_rects[i]);
		}
	}
	if (!check) {
		rdp_viewport_release();
	}

	if (cursor_redraw && !rect_empty(&cursor)) {
		draw_cursor(fb, &cursor);
	}

	if (check) {
		u64 now = diag_now_ms();

		/* Frames that drew nothing changed nothing; still compare now and then. */
		if (count > 0 || now - s_check_ms >= CHECK_IDLE_MS) {
			u64 check_start = diag_now_us();

			s_check_ms = now;
			check_frame(fb, viewport, &dirty, &cursor);
			checked_us = diag_now_us() - check_start;
		}
		rdp_viewport_release();
	}

	if (count > 0) {
		time_add(&stats->present, diag_now_us() - start - checked_us);
		stats->pixels += rdp_region_pixels(&dirty);
		stats->rects += count;
	}
	s_cursor_drawn = cursor;
	s_full = false;
	s_cursor_dirty = false;
	s_presented_seq = seq;
}

/* The first update after a click or key press is now on screen: how long did each part take? */
static void check_latency(const rdp_marker *marker)
{
	u64 now;
	u32 total;

	if (marker->id == 0 || marker->id == s_marker_done || marker->update_us == 0 ||
		(s32)(s_presented_seq - marker->update_seq) < 0) {
		return;
	}
	s_marker_done = marker->id;
	now = diag_now_us();
	total = (u32)(now - marker->queued_us);

	s_latency_count++;
	s_latency_total_us += total;
	s_latency_sent_us += marker->sent_us - marker->queued_us;
	s_latency_update_us += marker->update_us - marker->sent_us;
	s_latency_screen_us += now - marker->update_us;
	s_latency_last_us = total;
	if (total > s_latency_max_us) {
		s_latency_max_us = total;
	}
	diag_logf("rdp latency %s: %lu ms to screen (queue->sent %lu, ->1st update %lu, ->screen %lu ms)", marker->what,
		(unsigned long)(total / 1000), (unsigned long)((marker->sent_us - marker->queued_us) / 1000),
		(unsigned long)((marker->update_us - marker->sent_us) / 1000),
		(unsigned long)((now - marker->update_us) / 1000));
}

static u32 mean_of(const timing *t)
{
	return t->count ? (u32)(t->total_us / t->count) : 0;
}

/* What the current mode drew since the last line. */
static void log_present(bool final)
{
	const render_stats *now = &s_render[s_mode];
	u32 frames = now->present.count - s_render_logged.present.count;
	u64 us = now->present.total_us - s_render_logged.present.total_us;
	u64 pixels = now->pixels - s_render_logged.pixels;
	u64 rects = now->rects - s_render_logged.rects;
	u32 shown = now->frames - s_render_logged.frames;

	if (shown == 0 && !final) {
		return;
	}
	diag_logf("rdp present %s: %lu of %lu frames drawn, %lu ms, %lu Kpx in %lu rects; flush mean %lu us",
		s_render_names[s_mode], (unsigned long)frames, (unsigned long)shown,
		(unsigned long)((us + 500) / 1000), (unsigned long)(pixels / 1000), (unsigned long)rects,
		(unsigned long)mean_of(&s_flush));
	s_render_logged = *now;
}

/* --- Input --------------------------------------------------------------- */


static int pad_speed(int value)
{
	int magnitude = value < 0 ? -value : value;

	if (magnitude <= PAD_DEADZONE) {
		return 0;
	}
	magnitude -= PAD_DEADZONE;
	magnitude = magnitude * magnitude * 256 / PAD_DIVISOR;
	return value < 0 ? -magnitude : magnitude;
}

/*
 * Circle Pad: relative motion with a squared response, so small tilts give
 * single desktop pixels. The speed is scaled with the desktop, so the cursor
 * crosses the screen in the same time whatever the desktop size.
 */
static void move_pointer(void)
{
	circlePosition pad;
	int x;
	int y;

	hidCircleRead(&pad);
	s_fx += pad_speed(pad.dx) * s_desk_w / s_view_w;
	s_fy -= pad_speed(pad.dy) * s_desk_h / s_view_h;
	if (s_fx == 0 && s_fy == 0) {
		return;
	}

	x = s_px + s_fx / 256;
	y = s_py + s_fy / 256;
	s_fx %= 256;
	s_fy %= 256;
	x = x < 0 ? 0 : (x >= s_desk_w ? s_desk_w - 1 : x);
	y = y < 0 ? 0 : (y >= s_desk_h ? s_desk_h - 1 : y);
	if (pad_speed(pad.dx) == 0) {
		s_fx = 0;
	}
	if (pad_speed(pad.dy) == 0) {
		s_fy = 0;
	}
	if (x != s_px || y != s_py) {
		s_px = x;
		s_py = y;
		s_cursor_dirty = true;
		rdp_input_move((u16)s_px, (u16)s_py);
	}
}

static void button(rdp_button which, bool *held, bool down)
{
	if (*held != down) {
		*held = down;
		rdp_input_button(which, down, (u16)s_px, (u16)s_py);
		if (!down) {
			/* Ctrl+click and the like: a modifier latched on the keyboard was for this click. */
			ui_keyboard_used();
		}
	}
}

static void release_all(void)
{
	button(RDP_BUTTON_LEFT, &s_left, false);
	button(RDP_BUTTON_RIGHT, &s_right, false);
	for (int key = 0; key < RDP_KEY_COUNT; key++) {
		if (s_key_held[key]) {
			s_key_held[key] = false;
			rdp_input_key((rdp_key)key, false, false);
		}
	}
}

/* D-pad as arrow keys: down, repeats while held (as a PC keyboard would send them), up. */
static void arrow_keys(u32 down, u32 held, u32 up, u64 now)
{
	static const struct {
		u32 button;
		rdp_key key;
	} map[] = {
		{ KEY_DUP, RDP_KEY_UP },
		{ KEY_DDOWN, RDP_KEY_DOWN },
		{ KEY_DLEFT, RDP_KEY_LEFT },
		{ KEY_DRIGHT, RDP_KEY_RIGHT },
	};

	for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
		rdp_key key = map[i].key;

		if (down & map[i].button) {
			s_key_held[key] = true;
			s_key_next_ms[key] = now + KEY_REPEAT_DELAY_MS;
			rdp_input_key(key, true, false);
		} else if ((up & map[i].button) && s_key_held[key]) {
			s_key_held[key] = false;
			rdp_input_key(key, false, false);
			ui_keyboard_used();
		} else if ((held & map[i].button) && s_key_held[key] && now >= s_key_next_ms[key]) {
			s_key_next_ms[key] = now + KEY_REPEAT_MS;
			rdp_input_key(key, true, true);
		}
	}
}

/* L and R as one wheel notch up or down, repeating while held. */
static void wheel(u32 down, u32 held, u64 now)
{
	int steps = 0;

	if (down & (KEY_L | KEY_R)) {
		steps = (down & KEY_L) ? 1 : -1;
		s_wheel_next_ms = now + WHEEL_REPEAT_DELAY_MS;
	} else if ((held & (KEY_L | KEY_R)) && now >= s_wheel_next_ms) {
		steps = (held & KEY_L) ? 1 : -1;
		s_wheel_next_ms = now + WHEEL_REPEAT_MS;
	}
	if (steps != 0) {
		rdp_input_wheel(steps, (u16)s_px, (u16)s_py);
	}
}

/*
 * The system keyboard for text, sent as Unicode key events; a new line is
 * Enter. Blocks this thread while it is open; the session keeps running.
 * The text itself is never logged.
 */
static void type_text(void)
{
	SwkbdState kbd;
	char text[TEXT_MAX * 4 + 1];
	SwkbdButton pressed;

	/* Unicode text is not typed with Shift or Ctrl held: the lower-screen keyboard lets go too. */
	release_all();
	ui_keyboard_enable(false);
	memset(text, 0, sizeof(text));
	swkbdInit(&kbd, SWKBD_TYPE_NORMAL, 2, TEXT_MAX);
	swkbdSetHintText(&kbd, "Text to type on the remote desktop");
	swkbdSetFeatures(&kbd, SWKBD_MULTILINE);
	pressed = swkbdInputText(&kbd, text, sizeof(text));
	if (pressed == SWKBD_BUTTON_CONFIRM && text[0] != '\0') {
		size_t typed = rdp_input_text(text);

		diag_logf("rdp input: %lu characters typed", (unsigned long)typed);
		snprintf(s_note, sizeof(s_note), "typed %lu characters", (unsigned long)typed);
	} else {
		s_note[0] = '\0';
	}
	/* The keyboard applet drew over both screens. */
	s_full = true;
	s_cursor_dirty = true;
	ui_keyboard_enable(true);
	ui_redraw();
	rdp_view_panel(NULL, true);
}

/* --- Public -------------------------------------------------------------- */

/* Back from the HOME Menu, an applet or sleep: whatever ran meanwhile may have drawn on the screen. */
static void on_apt(APT_HookType hook, void *param)
{
	(void)param;
	if (hook == APTHOOK_ONRESTORE || hook == APTHOOK_ONWAKEUP) {
		s_resumed = true;
	}
}

void rdp_view_reset(void)
{
	if (!s_apt_hooked) {
		aptHook(&s_apt_cookie, on_apt, NULL);
		s_apt_hooked = true;
	}
	s_shown = false;
	ui_keyboard_enable(false);
	s_resumed = false;
	s_px = -1;
	s_py = -1;
	s_desk_w = 0;
	s_desk_h = 0;
	s_fx = 0;
	s_fy = 0;
	s_position_generation = 0;
	s_cursor_generation = 0;
	memset(&s_cursor, 0, sizeof(s_cursor));
	memset(&s_cursor_drawn, 0, sizeof(s_cursor_drawn));
	s_left = false;
	s_right = false;
	memset(s_key_held, 0, sizeof(s_key_held));
	s_presented_seq = 0;
	s_marker_done = 0;
	memset(s_render, 0, sizeof(s_render));
	memset(&s_render_logged, 0, sizeof(s_render_logged));
	memset(&s_flush, 0, sizeof(s_flush));
	s_frames_shown = 0;
	s_log_ms = diag_now_ms();
	memset(&s_check, 0, sizeof(s_check));
	s_check_ms = 0;
	s_stale_frames = 0;
	s_stale_pixels = 0;
	s_cursor_frames = 0;
	s_cursor_pixels = 0;
	s_latency_count = 0;
	s_latency_total_us = 0;
	s_latency_max_us = 0;
	s_latency_sent_us = 0;
	s_latency_update_us = 0;
	s_latency_screen_us = 0;
	s_latency_last_us = 0;
	s_note[0] = '\0';
}

void rdp_view_show(bool shown)
{
	if (shown == s_shown) {
		return;
	}
	s_shown = shown;
	/* The lower-screen keyboard types only on a desktop that is shown. */
	ui_keyboard_enable(shown);
	if (shown) {
		s_full = true;
		s_cursor_dirty = true;
		diag_logf("rdp view: desktop on the top screen");
		return;
	}

	release_all();
	platform_select_top();
	consoleClear();
	diag_logf("rdp view: status screen");
}

bool rdp_view_shown(void)
{
	return s_shown;
}

void rdp_view_cycle_render(void)
{
	/* The periodic line covers one mode: close the old one's, if it was shown at all. */
	log_present(false);
	s_mode = (rdp_render_mode)((s_mode + 1) % RDP_RENDER_COUNT);
	s_render_logged = s_render[s_mode];
	s_full = true;
	s_cursor_dirty = true;
	diag_logf("rdp view: render %s", s_render_names[s_mode]);
}

rdp_render_mode rdp_view_render(void)
{
	return s_mode;
}

const char *rdp_view_render_name(rdp_render_mode mode)
{
	return mode < RDP_RENDER_COUNT ? s_render_names[mode] : "?";
}

void rdp_view_frame(const rdp_status *st, u32 down, u32 held, u32 up)
{
	u64 now = diag_now_ms();
	u16 x;
	u16 y;

	if (!s_shown) {
		return;
	}
	s_frames_shown++;
	s_render[s_mode].frames++;
	if (s_resumed) {
		s_resumed = false;
		s_full = true;
		s_cursor_dirty = true;
		diag_logf("rdp view: back from the HOME Menu, an applet or sleep, redrawn");
	}
	if (s_frames_shown > 1) {
		/* The previous frame's flush: part of what presenting costs. */
		time_add(&s_flush, platform_last_flush_us());
	}

	if (rdp_cursor_get(&s_cursor_generation, &s_cursor)) {
		prepare_cursor();
		s_cursor_dirty = true;
	}
	update_layout(&st->graphics);
	if (rdp_pointer_moved(&s_position_generation, &x, &y)) {
		s_px = x < s_desk_w ? x : s_desk_w - 1;
		s_py = y < s_desk_h ? y : s_desk_h - 1;
		s_cursor_dirty = true;
	}

	if (down & KEY_X) {
		type_text();
	} else {
		move_pointer();
		button(RDP_BUTTON_LEFT, &s_left, (held & KEY_A) != 0);
		button(RDP_BUTTON_RIGHT, &s_right, (held & KEY_B) != 0);
		wheel(down, held, now);
		arrow_keys(down, held, up, now);
	}

	present();
	check_latency(&st->graphics.marker);

	if (now - s_log_ms >= PRESENT_LOG_MS) {
		s_log_ms = now;
		log_present(false);
	}
}

static void panel_row(int y, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

static void panel_row(int y, const char *fmt, ...)
{
	char text[PLATFORM_PANEL_COLS + 1];
	va_list args;

	va_start(args, fmt);
	vsnprintf(text, sizeof(text), fmt, args);
	va_end(args);
	printf("\x1b[%d;1H%-*s", y, PLATFORM_PANEL_COLS, text);
}

static u32 mean_us(const rdp_timing *t)
{
	return t->count ? (u32)(t->total_us / t->count) : 0;
}

static u32 check_errors(void)
{
	return s_stale_frames + s_cursor_frames;
}

void rdp_view_panel(const rdp_status *st, bool force)
{
	static rdp_status last;
	static u32 calls;
	const rdp_graphics *gfx;
	const rdp_perf *perf;
	u32 busy;
	u32 errors;
	diag_mem mem;

	if (st != NULL) {
		last = *st;
	}
	/* Printing nine rows costs more than presenting a typical update: not every frame. */
	if (!force && (calls++ % PANEL_EVERY_FRAMES) != 0) {
		return;
	}
	gfx = &last.graphics;
	perf = &gfx->perf;
	busy = perf->session_ms ? (u32)(perf->rx.total_us / perf->session_ms) : 0;
	errors = gfx->rects_clipped + gfx->surface_bits + gfx->pointer_errors + perf->send_errors + perf->input_dropped +
		check_errors();
	diag_mem_sample(&mem);

	platform_select_panel();
	panel_row(1, "%ux%u %ubpp %s %s%u%% %s", gfx->width, gfx->height, gfx->color_depth,
		gfx->classic ? "classic" : "NOT classic", gfx->view_width < gfx->width ? "fit " : "",
		gfx->width ? (unsigned)(gfx->view_width * 100u / gfx->width) : 100u, s_shown ? "desktop" : "status");
	panel_row(2, "upd %lu  ptr %d,%d %s%s%s", (unsigned long)gfx->frames, s_px, s_py, s_left ? "L" : "-",
		s_right ? "R" : "-", errors ? "  ERR" : "");
	panel_row(3, "rx %lu.%lu%%  paint %lu cvt %lu copy %lu us", (unsigned long)(busy / 10),
		(unsigned long)(busy % 10), (unsigned long)mean_us(&perf->paint), (unsigned long)mean_us(&perf->convert),
		(unsigned long)mean_us(&perf->copy));
	if (s_mode == RDP_RENDER_CHECK) {
		/* What the comparison costs, and what it found. */
		panel_row(4, "check %lu us (max %lu) stale %lu", (unsigned long)mean_of(&s_check),
			(unsigned long)s_check.max_us, (unsigned long)(s_stale_pixels + s_cursor_pixels));
	} else {
		panel_row(4, "%s %lu us (max %lu) flush %lu", s_render_names[s_mode],
			(unsigned long)mean_of(&s_render[s_mode].present), (unsigned long)s_render[s_mode].present.max_us,
			(unsigned long)mean_of(&s_flush));
	}
	if (s_latency_count > 0) {
		panel_row(5, "input->screen %lu ms (mean %lu, n %lu)", (unsigned long)(s_latency_last_us / 1000),
			(unsigned long)(s_latency_total_us / s_latency_count / 1000), (unsigned long)s_latency_count);
	} else {
		panel_row(5, "input->screen -");
	}
	panel_row(6, "heap %luK  %s", (unsigned long)(mem.heap_used / 1024), platform_cpu_name());
	panel_row(7, "%s", gfx->snapshot_pending ? "writing snapshot..." : (s_note[0] ? s_note : gfx->snapshot_note));
	if (s_shown) {
		panel_row(8, "Pad move A/B click L/R wheel D-pad keys");
		panel_row(9, "X type Y snap SELECT status START end");
	} else {
		panel_row(8, "SELECT desktop  Y snapshot");
		panel_row(9, "B or START disconnect");
	}
}

void rdp_view_panel_clear(void)
{
	platform_select_panel();
	for (int y = 1; y <= PLATFORM_PANEL_ROWS; y++) {
		panel_row(y, "%s", "");
	}
}

void rdp_view_report(void)
{
	log_present(true);
	/* Each mode used this session, for comparison: copying the same session's updates. */
	for (int mode = 0; mode < RDP_RENDER_COUNT; mode++) {
		const render_stats *r = &s_render[mode];

		if (r->frames == 0) {
			continue;
		}
		diag_logf("rdp present %-5s %lu of %lu frames, mean %lu us, max %lu us, %lu Kpx in %lu rects",
			s_render_names[mode], (unsigned long)r->present.count, (unsigned long)r->frames,
			(unsigned long)mean_of(&r->present), (unsigned long)r->present.max_us, (unsigned long)(r->pixels / 1000),
			(unsigned long)r->rects);
	}
	diag_logf("rdp flush %lu x, mean %lu us, max %lu us", (unsigned long)s_flush.count,
		(unsigned long)mean_of(&s_flush), (unsigned long)s_flush.max_us);
	if (s_render[RDP_RENDER_CHECK].frames > 0) {
		diag_logf("rdp check %lu x, mean %lu us: %lu stale pixels in %lu frames, %lu cursor pixels wrong in %lu frames",
			(unsigned long)s_check.count, (unsigned long)mean_of(&s_check), (unsigned long)s_stale_pixels,
			(unsigned long)s_stale_frames, (unsigned long)s_cursor_pixels, (unsigned long)s_cursor_frames);
	}
	if (s_latency_count == 0) {
		diag_logf("rdp latency: no click or key press answered by an update");
		return;
	}
	diag_logf("rdp latency %lu probes: mean %lu ms, max %lu ms (queue->sent %lu, ->1st update %lu, ->screen %lu)",
		(unsigned long)s_latency_count, (unsigned long)(s_latency_total_us / s_latency_count / 1000),
		(unsigned long)(s_latency_max_us / 1000), (unsigned long)(s_latency_sent_us / s_latency_count / 1000),
		(unsigned long)(s_latency_update_us / s_latency_count / 1000),
		(unsigned long)(s_latency_screen_us / s_latency_count / 1000));
}
