/*
 * Desktop view (T08): presents the session's 400 x 240 viewport on the top
 * screen with the remote cursor over it, turns the 3DS buttons into RDP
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
 * x * 240 + 239 - y. Only what changed since the last frame is copied:
 * the bounding box of the updates (rdp_viewport_acquire()) and the
 * cursor's old and new places.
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

typedef struct {
	int x0, y0, x1, y1; /* x0 >= x1 or y0 >= y1: empty */
} rect;

typedef struct {
	u32 count;
	u64 total_us;
	u32 max_us;
} timing;

static bool s_shown;
static bool s_full;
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

/* Presentation figures: the whole session, and since the last periodic log line. */
static timing s_present;
static timing s_flush;
static u64 s_present_pixels;
static u32 s_frames_shown;
static timing s_present_logged;
static u64 s_pixels_logged;
static u32 s_frames_logged;
static u64 s_log_ms;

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

static bool rect_overlaps(const rect *a, const rect *b)
{
	return !rect_empty(a) && !rect_empty(b) && a->x0 < b->x1 && b->x0 < a->x1 && a->y0 < b->y1 && b->y0 < a->y1;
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

/* Where the pointer's hotspot is on the screen. */
static int screen_x(void)
{
	return s_view_x + s_px * s_view_w / s_desk_w;
}

static int screen_y(void)
{
	return s_view_y + s_py * s_view_h / s_desk_h;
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

static void draw_cursor(u16 *fb, const rect *on_screen)
{
	int ox = screen_x() - s_cursor.hot_x;
	int oy = screen_y() - s_cursor.hot_y;

	for (int y = on_screen->y0; y < on_screen->y1; y++) {
		for (int x = on_screen->x0; x < on_screen->x1; x++) {
			size_t i = (size_t)(y - oy) * RDP_POINTER_MAX + (size_t)(x - ox);
			u32 alpha = s_cursor_alpha[i];
			u16 *pixel = &fb[x * SCREEN_H + (SCREEN_H - 1 - y)];

			if (alpha >= 250) {
				*pixel = s_cursor_rgb[i];
			} else if (alpha != 0) {
				*pixel = blend(*pixel, s_cursor_rgb[i], alpha);
			}
		}
	}
}

/* --- Presentation -------------------------------------------------------- */

/* Copy a rectangle of the row-major viewport into the rotated framebuffer, one screen column at a time. */
static void blit(u16 *fb, const u16 *viewport, const rect *r)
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

static void present(void)
{
	u16 *fb = top_framebuffer();
	u64 start = diag_now_us();
	const u16 *viewport;
	rdp_rect changed;
	rect dirty = { 0, 0, 0, 0 };
	rect cursor;
	u32 seq;

	if (fb == NULL) {
		return;
	}

	viewport = rdp_viewport_acquire(&changed, &seq);
	if (viewport == NULL) {
		return;
	}

	if (s_full) {
		dirty.x1 = SCREEN_W;
		dirty.y1 = SCREEN_H;
	} else if (changed.x0 < changed.x1) {
		dirty.x0 = changed.x0;
		dirty.y0 = changed.y0;
		dirty.x1 = changed.x1;
		dirty.y1 = changed.y1;
	}

	/* Restore what the cursor covered and draw it again where it is now, whole. */
	cursor = cursor_rect();
	if (s_cursor_dirty) {
		rect_union(&dirty, &s_cursor_drawn);
		rect_union(&dirty, &cursor);
	} else if (rect_overlaps(&dirty, &cursor)) {
		rect_union(&dirty, &cursor);
	}

	if (!rect_empty(&dirty)) {
		blit(fb, viewport, &dirty);
	}
	rdp_viewport_release();

	if (!rect_empty(&dirty)) {
		if (!rect_empty(&cursor)) {
			draw_cursor(fb, &cursor);
		}
		time_add(&s_present, diag_now_us() - start);
		s_present_pixels += (u64)(dirty.x1 - dirty.x0) * (u64)(dirty.y1 - dirty.y0);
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

static void log_present(bool final)
{
	u32 frames = s_present.count - s_present_logged.count;
	u64 us = s_present.total_us - s_present_logged.total_us;
	u64 pixels = s_present_pixels - s_pixels_logged;
	u32 shown = s_frames_shown - s_frames_logged;

	if (shown == 0 && !final) {
		return;
	}
	diag_logf("rdp present: %lu of %lu frames drawn, %lu ms, %lu Kpx; flush mean %lu us",
		(unsigned long)frames, (unsigned long)shown, (unsigned long)((us + 500) / 1000),
		(unsigned long)(pixels / 1000),
		(unsigned long)(s_flush.count ? s_flush.total_us / s_flush.count : 0));
	s_present_logged = s_present;
	s_pixels_logged = s_present_pixels;
	s_frames_logged = s_frames_shown;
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

void rdp_view_reset(void)
{
	s_shown = false;
	ui_keyboard_enable(false);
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
	memset(&s_present, 0, sizeof(s_present));
	memset(&s_flush, 0, sizeof(s_flush));
	memset(&s_present_logged, 0, sizeof(s_present_logged));
	s_present_pixels = 0;
	s_pixels_logged = 0;
	s_frames_shown = 0;
	s_frames_logged = 0;
	s_log_ms = diag_now_ms();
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

void rdp_view_frame(const rdp_status *st, u32 down, u32 held, u32 up)
{
	u64 now = diag_now_ms();
	u16 x;
	u16 y;

	if (!s_shown) {
		return;
	}
	s_frames_shown++;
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
	errors = gfx->rects_clipped + gfx->surface_bits + gfx->pointer_errors + perf->send_errors + perf->input_dropped;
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
	panel_row(4, "present %lu us (max %lu) flush %lu",
		(unsigned long)(s_present.count ? s_present.total_us / s_present.count : 0),
		(unsigned long)s_present.max_us,
		(unsigned long)(s_flush.count ? s_flush.total_us / s_flush.count : 0));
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
	diag_logf("rdp present %lu x, mean %lu us, max %lu us, %lu Kpx; flush %lu x, mean %lu us, max %lu us",
		(unsigned long)s_present.count,
		(unsigned long)(s_present.count ? s_present.total_us / s_present.count : 0),
		(unsigned long)s_present.max_us, (unsigned long)(s_present_pixels / 1000), (unsigned long)s_flush.count,
		(unsigned long)(s_flush.count ? s_flush.total_us / s_flush.count : 0), (unsigned long)s_flush.max_us);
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
