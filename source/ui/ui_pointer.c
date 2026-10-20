/*
 * The lower-screen pointer (T11): two tabs that drive the remote pointer
 * with the stylus, through rdp_touch_*() (rdp_view.c).
 *
 * Trackpad: a pad over two buttons. Sliding on the pad moves the pointer
 * relatively, faster the faster the stylus moves; a tap (a short touch
 * that stays within TAP_SLOP pixels) is a left click, two taps a double
 * click, since a tap never moves the pointer. Left and Right are held
 * while touched; sliding from one moves the pointer with the button held,
 * which is a drag. A and B still hold the same buttons, so A held over
 * several strokes is a longer drag.
 *
 * Touch: the top screen copied at four fifths (320 x 192), touched where
 * it shows something. A touch puts the pointer on the desktop pixel the
 * top screen shows there. Then: lifted, it is a left click; slid, a drag
 * with the left button down from where it began; held still for HOLD_MS, a
 * right click. A second tap within DOUBLE_TAP_MS near the first goes where
 * the first did, so a double click is not split by a pixel of stylus
 * wobble. One to one, holding the stylus at the copy's edge for EDGE_MS
 * moves the window that way, if it can go further, and the touch is no
 * longer a click; dragging there moves it too.
 *
 * The stylus releases what it holds when it lifts, when the tab is left,
 * when the desktop is hidden and when the session ends. A lift the main
 * loop never saw (the HOME Menu) counts as a lift on the next frame.
 */
#include <stdlib.h>

#include "rdp/rdp.h"
#include "ui_draw.h"
#include "ui_pointer.h"

/* A touch that stays this close to where it began (in screen pixels each way) has not moved. */
#define TAP_SLOP 4
/* Trackpad: a tap is at most this long. */
#define TAP_MS 300
/* Touch: a second tap this soon after the first, and within TAP_SLOP of it, goes to the same pixel. */
#define DOUBLE_TAP_MS 500
/* Touch: held still this long, a right click. */
#define HOLD_MS 600
/* Touch: this close to an edge of the copy, for EDGE_MS, the window moves that way. */
#define EDGE 8
#define EDGE_MS 300

/*
 * Trackpad speed: a stylus move of d pixels in a frame moves the pointer
 * d * (GAIN + min(d, ACCEL_MAX) * ACCEL) / 256 top-screen pixels: one for
 * one when slow, about three for one when fast.
 */
#define TRACK_GAIN 256
#define TRACK_ACCEL 40
#define TRACK_ACCEL_MAX 12

/* Trackpad: the buttons along the bottom. */
#define BUTTON_H 48

#define COLOR_BACK UI_RGB(24, 24, 24)
#define COLOR_PAD UI_RGB(48, 48, 48)
#define COLOR_BUTTON UI_RGB(72, 72, 72)
#define COLOR_PRESSED UI_RGB(90, 150, 220)
#define COLOR_OFF UI_RGB(40, 40, 40)
#define COLOR_LABEL UI_RGB(240, 240, 240)
#define COLOR_HINT UI_RGB(150, 150, 150)
#define COLOR_LABEL_OFF UI_RGB(120, 120, 120)

typedef enum {
	TOUCH_NONE,
	TOUCH_PAD,    /* Trackpad, on the pad */
	TOUCH_BUTTON, /* Trackpad, began on a button, which is held */
	TOUCH_DIRECT, /* Touch */
} touch_kind;

/* Touch: what a touch has turned out to be. */
typedef enum {
	DIRECT_PENDING, /* still, not yet long: a click if lifted now */
	DIRECT_DRAG,    /* slid: the left button is down */
	DIRECT_HOVER,   /* held at an edge to move the window: the pointer follows, nothing is clicked */
	DIRECT_DONE,    /* right-clicked: the lift does nothing */
} direct_state;

static bool s_enabled;
static u32 s_generation = 1;
static int s_top;

static struct {
	touch_kind kind;
	direct_state direct;
	rdp_button button; /* TOUCH_BUTTON */
	bool moved;        /* beyond TAP_SLOP from the start */
	int start_x;
	int start_y;
	int last_x;
	int last_y;
	u64 start_ms;
	u64 edge_ms; /* Touch: since when the stylus is at an edge; 0 if it is not */
} s_touch;

/* Touch: the last tap, for a double click. */
static bool s_tap;
static int s_tap_x;
static int s_tap_y;
static u64 s_tap_ms;

/* Touch: the copy needs drawing whole. */
static bool s_mirror_full = true;

static void changed(void)
{
	s_generation++;
}

static bool near(int x0, int y0, int x1, int y1)
{
	return abs(x1 - x0) <= TAP_SLOP && abs(y1 - y0) <= TAP_SLOP;
}

int pointer_top_x(int u)
{
	u = u < 0 ? 0 : (u >= POINTER_MIRROR_W ? POINTER_MIRROR_W - 1 : u);
	return (u * RDP_VIEWPORT_WIDTH + RDP_VIEWPORT_WIDTH / 2) / POINTER_MIRROR_W;
}

int pointer_top_y(int v)
{
	v = v < 0 ? 0 : (v >= POINTER_MIRROR_H ? POINTER_MIRROR_H - 1 : v);
	return (v * RDP_VIEWPORT_HEIGHT + RDP_VIEWPORT_HEIGHT / 2) / POINTER_MIRROR_H;
}

/* --- Trackpad ------------------------------------------------------------ */

static int buttons_y(void)
{
	return UI_H - BUTTON_H;
}

/* A stylus move in screen pixels to a pointer move in 1/256 top-screen pixels. */
static int accelerate(int d, int speed)
{
	speed = speed < TRACK_ACCEL_MAX ? speed : TRACK_ACCEL_MAX;
	return d * (TRACK_GAIN + speed * TRACK_ACCEL);
}

/* Once past the slop, every move of the stylus moves the pointer, from where it last was. */
static void track(int x, int y)
{
	int dx;
	int dy;
	int speed;

	if (!s_touch.moved) {
		if (near(s_touch.start_x, s_touch.start_y, x, y)) {
			return;
		}
		s_touch.moved = true;
	}
	dx = x - s_touch.last_x;
	dy = y - s_touch.last_y;
	speed = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
	if (speed != 0) {
		rdp_touch_move(accelerate(dx, speed), accelerate(dy, speed));
	}
	s_touch.last_x = x;
	s_touch.last_y = y;
}

static void trackpad_start(int x, int y)
{
	if (y >= buttons_y()) {
		s_touch.kind = TOUCH_BUTTON;
		s_touch.button = x < UI_W / 2 ? RDP_BUTTON_LEFT : RDP_BUTTON_RIGHT;
		rdp_touch_button(s_touch.button, true);
		changed();
	} else {
		s_touch.kind = TOUCH_PAD;
	}
}

static void draw_button(u16 *fb, int x0, int x1, const char *label, bool held)
{
	int y0 = buttons_y();

	ui_fill(fb, x0 + 1, y0 + 1, x1 - 1, UI_H - 1, held ? COLOR_PRESSED : (s_enabled ? COLOR_BUTTON : COLOR_OFF));
	ui_text_centred(fb, x0 + 1, y0 + 1, x1 - 1, y0 + BUTTON_H / 2 + 4, label, s_enabled ? COLOR_LABEL : COLOR_LABEL_OFF);
	ui_text_centred(fb, x0 + 1, y0 + BUTTON_H / 2, x1 - 1, UI_H - 4, "slide to drag",
		s_enabled ? COLOR_HINT : COLOR_LABEL_OFF);
}

static void trackpad_draw(u16 *fb, int top)
{
	int y1 = buttons_y();
	int mid = (top + y1) / 2;
	u16 hint = s_enabled ? COLOR_HINT : COLOR_LABEL_OFF;

	ui_fill(fb, 0, top, UI_W, UI_H, COLOR_BACK);
	ui_fill(fb, 1, top + 1, UI_W - 1, y1 - 1, s_enabled ? COLOR_PAD : COLOR_OFF);
	if (!s_enabled) {
		ui_text_centred(fb, 0, top, UI_W, y1, "no desktop", COLOR_LABEL_OFF);
	} else {
		ui_text_centred(fb, 0, mid - 20, UI_W, mid - 12, "slide: move the pointer", hint);
		ui_text_centred(fb, 0, mid - 4, UI_W, mid + 4, "tap: click   tap twice: double click", hint);
		ui_text_centred(fb, 0, mid + 12, UI_W, mid + 20, "A or B held while sliding: drag", hint);
	}
	draw_button(fb, 0, UI_W / 2, "Left",
		s_touch.kind == TOUCH_BUTTON && s_touch.button == RDP_BUTTON_LEFT);
	draw_button(fb, UI_W / 2, UI_W, "Right",
		s_touch.kind == TOUCH_BUTTON && s_touch.button == RDP_BUTTON_RIGHT);
}

/* --- Touch --------------------------------------------------------------- */

/* The top-screen pixel under the stylus, through the copy. */
static void point(int x, int y)
{
	rdp_touch_point(pointer_top_x(x), pointer_top_y(y - s_top));
}

/* -1, 0 or 1: the edge of the copy the stylus is at, if any. */
static int edge_dir(int p, int size)
{
	return p < EDGE ? -1 : (p >= size - EDGE ? 1 : 0);
}

static void direct_start(int x, int y, u64 now_ms)
{
	s_touch.kind = TOUCH_DIRECT;
	s_touch.direct = DIRECT_PENDING;
	if (y >= s_top + POINTER_MIRROR_H) {
		/* The hint line under the copy: not part of the screen. */
		s_touch.kind = TOUCH_NONE;
		return;
	}
	/* The second tap of a double click goes where the first did, wobble or not. */
	if (!(s_tap && now_ms - s_tap_ms <= DOUBLE_TAP_MS && near(s_tap_x, s_tap_y, x, y))) {
		point(x, y);
	}
}

static void direct_held(int x, int y, u64 now_ms)
{
	int dir_x = edge_dir(x, POINTER_MIRROR_W);
	int dir_y = edge_dir(y - s_top, POINTER_MIRROR_H);

	if (dir_x == 0 && dir_y == 0) {
		s_touch.edge_ms = 0;
	} else if (s_touch.edge_ms == 0) {
		s_touch.edge_ms = now_ms;
	}

	if (s_touch.direct == DIRECT_PENDING) {
		if (!s_touch.moved && !near(s_touch.start_x, s_touch.start_y, x, y)) {
			/* Pressed where the touch began, then dragged. */
			s_touch.moved = true;
			s_touch.direct = DIRECT_DRAG;
			rdp_touch_button(RDP_BUTTON_LEFT, true);
		} else if (s_touch.edge_ms != 0 && now_ms - s_touch.edge_ms >= EDGE_MS && rdp_touch_scroll(dir_x, dir_y)) {
			/* Held at an edge the window can move past: moving it, not clicking. */
			s_touch.direct = DIRECT_HOVER;
			point(x, y);
			return;
		} else if (now_ms - s_touch.start_ms >= HOLD_MS) {
			s_touch.direct = DIRECT_DONE;
			rdp_touch_click(RDP_BUTTON_RIGHT);
			return;
		} else {
			return;
		}
	}
	if (s_touch.direct == DIRECT_DONE) {
		return;
	}
	if (s_touch.edge_ms != 0 && now_ms - s_touch.edge_ms >= EDGE_MS) {
		rdp_touch_scroll(dir_x, dir_y);
	}
	point(x, y);
}

static void direct_end(u64 now_ms)
{
	s_tap = false;
	switch (s_touch.direct) {
	case DIRECT_PENDING:
		rdp_touch_click(RDP_BUTTON_LEFT);
		s_tap = true;
		s_tap_x = s_touch.start_x;
		s_tap_y = s_touch.start_y;
		s_tap_ms = now_ms;
		break;
	case DIRECT_DRAG:
		rdp_touch_button(RDP_BUTTON_LEFT, false);
		break;
	case DIRECT_HOVER:
	case DIRECT_DONE:
		break;
	}
}

static void touch_draw(u16 *fb, int top)
{
	int y1 = top + POINTER_MIRROR_H;

	ui_fill(fb, 0, y1, UI_W, UI_H, COLOR_BACK);
	if (s_enabled) {
		/* The copy is drawn at the next frame, whole. */
		ui_fill(fb, 0, top, UI_W, y1, 0x0000);
		s_mirror_full = true;
		ui_text_centred(fb, 0, y1, UI_W, UI_H, "tap: click  slide: drag  hold: right", COLOR_HINT);
	} else {
		ui_fill(fb, 0, top, UI_W, y1, COLOR_OFF);
		ui_text_centred(fb, 0, top, UI_W, y1, "no desktop", COLOR_LABEL_OFF);
		ui_text_centred(fb, 0, y1, UI_W, UI_H, "tap: click  slide: drag  hold: right", COLOR_LABEL_OFF);
	}
}

/* Copy columns u0..u1-1 and rows v0..v1-1 of the copy from the viewport. */
static void mirror_box(u16 *fb, int top, const u16 *viewport, int u0, int v0, int u1, int v1)
{
	for (int u = u0; u < u1; u++) {
		const u16 *src = &viewport[pointer_top_x(u)];
		u16 *dst = &fb[u * UI_H + (UI_H - 1 - (top + v0))];

		for (int v = v0; v < v1; v++) {
			*dst-- = src[pointer_top_y(v) * RDP_VIEWPORT_WIDTH];
		}
	}
}

/* The first column (row) of the copy that shows top-screen column (row) p or after: the inverse of pointer_top_x(). */
static int first_of(int p, int copy, int screen)
{
	int n = p * copy - screen / 2;

	return n <= 0 ? 0 : (n + screen - 1) / screen;
}

void pointer_mirror(u16 *fb, int top, const u16 *viewport, const rdp_rect *rects, size_t count)
{
	if (!s_enabled || fb == NULL || viewport == NULL) {
		return;
	}
	if (s_mirror_full) {
		s_mirror_full = false;
		mirror_box(fb, top, viewport, 0, 0, POINTER_MIRROR_W, POINTER_MIRROR_H);
		return;
	}
	for (size_t i = 0; i < count; i++) {
		mirror_box(fb, top, viewport, first_of(rects[i].x0, POINTER_MIRROR_W, RDP_VIEWPORT_WIDTH),
			first_of(rects[i].y0, POINTER_MIRROR_H, RDP_VIEWPORT_HEIGHT),
			first_of(rects[i].x1, POINTER_MIRROR_W, RDP_VIEWPORT_WIDTH),
			first_of(rects[i].y1, POINTER_MIRROR_H, RDP_VIEWPORT_HEIGHT));
	}
}

/* --- Both ---------------------------------------------------------------- */

void pointer_draw(u16 *fb, int top, pointer_mode mode)
{
	s_top = top;
	if (mode == POINTER_TOUCH) {
		touch_draw(fb, top);
	} else {
		trackpad_draw(fb, top);
	}
}

/* Let go of what the stylus holds down; a touch now is a new one. */
static void release(void)
{
	if (s_touch.kind == TOUCH_BUTTON) {
		rdp_touch_button(s_touch.button, false);
		changed();
	} else if (s_touch.kind == TOUCH_DIRECT && s_touch.direct == DIRECT_DRAG) {
		rdp_touch_button(RDP_BUTTON_LEFT, false);
	}
	s_touch.kind = TOUCH_NONE;
}

void pointer_touch_start(pointer_mode mode, int x, int y, int top, u64 now_ms)
{
	release();
	s_top = top;
	if (!s_enabled || y < top) {
		return;
	}
	s_touch.moved = false;
	s_touch.start_x = x;
	s_touch.start_y = y;
	s_touch.last_x = x;
	s_touch.last_y = y;
	s_touch.start_ms = now_ms;
	s_touch.edge_ms = 0;
	if (mode == POINTER_TOUCH) {
		direct_start(x, y, now_ms);
	} else {
		trackpad_start(x, y);
	}
}

void pointer_touch_held(int x, int y, u64 now_ms)
{
	switch (s_touch.kind) {
	case TOUCH_PAD:
	case TOUCH_BUTTON:
		track(x, y);
		break;
	case TOUCH_DIRECT:
		direct_held(x, y, now_ms);
		break;
	case TOUCH_NONE:
		break;
	}
}

void pointer_touch_end(u64 now_ms)
{
	switch (s_touch.kind) {
	case TOUCH_PAD:
		if (!s_touch.moved && now_ms - s_touch.start_ms <= TAP_MS) {
			rdp_touch_click(RDP_BUTTON_LEFT);
		}
		break;
	case TOUCH_BUTTON:
		rdp_touch_button(s_touch.button, false);
		changed();
		break;
	case TOUCH_DIRECT:
		direct_end(now_ms);
		break;
	case TOUCH_NONE:
		return;
	}
	s_touch.kind = TOUCH_NONE;
}

void pointer_cancel(void)
{
	release();
	s_tap = false;
}

void pointer_enable(bool enabled)
{
	if (enabled == s_enabled) {
		return;
	}
	if (!enabled) {
		pointer_cancel();
	}
	s_enabled = enabled;
	s_mirror_full = true;
	changed();
}

u32 pointer_generation(void)
{
	return s_generation;
}
