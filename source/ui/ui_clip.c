/*
 * The Clip tab (T15), shown during a connection: the session's clipboard,
 * plain text only, and nothing moves until a button is touched.
 *
 *   To host   type a text on the system keyboard; the host pastes it
 *   Get       fetch the text copied on the host, once it says it has some
 *   Clear     wipe both texts: the host then pastes nothing from the 3DS
 *   Up Down   page through the host's text
 *
 * Above the buttons: what each side has, the last thing that happened,
 * and the host's text (ASCII only on this font: anything else is '?').
 * The tab's copy of that text is wiped when the tab is left.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "rdp/clip.h"
#include "rdp/rdp.h"
#include "ui/ui.h"
#include "ui_clip.h"
#include "ui_draw.h"

#define MARGIN 8
#define LINE_H 10
#define STATE_Y 4 /* below the tab bar */
#define BOX_Y (STATE_Y + 3 * LINE_H + 4)
#define BOX_LINES 12 /* of text, then a row for where they are */
#define BOX_H ((BOX_LINES + 1) * LINE_H + 4)
#define BUTTON_Y (BOX_Y + BOX_H + 4)
#define BUTTON_H 36
#define BUTTON_W 64
#define COLS ((UI_W - 2 * MARGIN) / UI_CHAR_W)

#define COLOR_BACK UI_RGB(24, 24, 24)
#define COLOR_BOX UI_RGB(8, 8, 8)
#define COLOR_TEXT UI_RGB(240, 240, 240)
#define COLOR_DIM UI_RGB(140, 140, 140)
#define COLOR_OFF UI_RGB(90, 90, 90)
#define COLOR_NOTE UI_RGB(90, 170, 230)
#define COLOR_BUTTON UI_RGB(72, 72, 72)
#define COLOR_SEND UI_RGB(40, 110, 170)

typedef enum {
	BUTTON_SEND,
	BUTTON_GET,
	BUTTON_CLEAR,
	BUTTON_UP,
	BUTTON_DOWN,
	BUTTON_COUNT,
} button;

static const char *const s_button_names[BUTTON_COUNT] = { "To host", "Get", "Clear", "\x18", "\x19" };

static const char *const s_help[] = {
	"Nothing is sent until you touch:",
	"",
	"To host  type text on the 3DS for the",
	"         host to paste (Ctrl+V there).",
	"Get      show the text last copied on",
	"         the host, once it has some.",
	"Clear    forget both texts.",
	"",
	"Plain text only. The host's first 4096",
	"characters are kept, and only until",
	"the session ends.",
};

static rdp_clip_status s_status;
static u32 s_generation;
/* The host's text as last fetched from the backend, and which text_seq it is. */
static char s_text[CLIP_KEEP_BYTES];
static u32 s_text_seq;
static bool s_have_text;
static size_t s_lines;
static size_t s_scroll;
/* What the system keyboard returns: up to CLIP_OFFER_MAX code units of UTF-8. */
static char s_typed[CLIP_OFFER_MAX * 4 + 1];

static void changed(void)
{
	s_generation++;
}

static void wipe_text(void)
{
	memset(s_text, 0, sizeof(s_text));
	s_have_text = false;
	s_lines = 0;
	s_scroll = 0;
}

/* The backend has another text from the host: copy it, and count its lines once. */
static void refresh_text(void)
{
	char line[COLS + 1];

	wipe_text();
	s_text_seq = s_status.text_seq;
	if (s_status.text_chars == 0 || rdp_clip_text(s_text, sizeof(s_text)) == 0) {
		return;
	}
	s_have_text = true;
	for (const char *p = s_text; *p != '\0'; s_lines++) {
		p = clip_wrap(p, line, COLS);
	}
}

static bool usable(button b)
{
	switch (b) {
	case BUTTON_SEND:
		return s_status.enabled && !s_status.ended;
	case BUTTON_GET:
		return s_status.ready && s_status.host_text && !s_status.fetching;
	case BUTTON_CLEAR:
		return s_have_text || s_status.offer_chars > 0;
	case BUTTON_UP:
		return s_scroll > 0;
	case BUTTON_DOWN:
		return s_scroll + BOX_LINES < s_lines;
	default:
		return false;
	}
}

static void state_lines(char *to_host, char *from_host, size_t size)
{
	if (!s_status.enabled) {
		snprintf(to_host, size, "Clipboard off: see the Settings tab");
		snprintf(from_host, size, "%s", "");
		return;
	}
	if (s_status.ended) {
		snprintf(to_host, size, "Connection over");
		snprintf(from_host, size, "%s", "");
		return;
	}
	if (s_status.offer_chars == 0) {
		snprintf(to_host, size, "To host:   nothing");
	} else if (s_status.offered) {
		snprintf(to_host, size, "To host:   %lu chars, pasted %lux", (unsigned long)s_status.offer_chars,
			(unsigned long)s_status.pastes);
	} else {
		snprintf(to_host, size, "To host:   %lu chars, %s", (unsigned long)s_status.offer_chars,
			s_status.ready ? "replaced on the host" : "waiting for it");
	}

	if (!s_status.ready) {
		snprintf(from_host, size, "From host: %s", s_status.joined ? "not linked yet" : "-");
	} else if (s_status.fetching) {
		snprintf(from_host, size, "From host: asking...");
	} else if (s_status.host_text) {
		snprintf(from_host, size, "From host: text copied, Get it");
	} else {
		snprintf(from_host, size, "From host: no text copied");
	}
}

void clip_draw(u16 *fb, int top)
{
	/* Longer than a line: ui_text() cuts them at the margin. */
	char to_host[64];
	char from_host[64];
	char line[COLS + 1];
	int y = top + STATE_Y;

	ui_fill(fb, 0, top, UI_W, UI_H, COLOR_BACK);
	state_lines(to_host, from_host, sizeof(to_host));
	ui_text(fb, MARGIN, y, UI_W - MARGIN, to_host, COLOR_TEXT);
	ui_text(fb, MARGIN, y + LINE_H, UI_W - MARGIN, from_host, COLOR_TEXT);
	ui_text(fb, MARGIN, y + 2 * LINE_H, UI_W - MARGIN, s_status.note, COLOR_NOTE);

	ui_fill(fb, MARGIN / 2, top + BOX_Y, UI_W - MARGIN / 2, top + BOX_Y + BOX_H, COLOR_BOX);
	y = top + BOX_Y + 3;
	if (s_have_text) {
		const char *p = s_text;
		size_t n = 0;

		for (; *p != '\0' && n < s_scroll; n++) {
			p = clip_wrap(p, line, COLS);
		}
		for (int i = 0; i < BOX_LINES && *p != '\0'; i++, y += LINE_H) {
			p = clip_wrap(p, line, COLS);
			ui_text(fb, MARGIN, y, UI_W - MARGIN, line, COLOR_TEXT);
		}
		y = top + BOX_Y + 3 + BOX_LINES * LINE_H;
		if (s_lines > BOX_LINES) {
			size_t last = s_scroll + BOX_LINES < s_lines ? s_scroll + BOX_LINES : s_lines;

			snprintf(line, sizeof(line), "%lu-%lu/%lu", (unsigned long)(s_scroll + 1), (unsigned long)last,
				(unsigned long)s_lines);
			ui_text(fb, MARGIN, y, UI_W - MARGIN, line, COLOR_DIM);
		}
		if (s_status.text_total > s_status.text_chars) {
			snprintf(line, sizeof(line), "first %lu of %lu", (unsigned long)s_status.text_chars,
				(unsigned long)s_status.text_total);
			ui_text(fb, UI_W - MARGIN - ui_text_width(line), y, UI_W, line, COLOR_NOTE);
		}
	} else {
		for (size_t i = 0; i < sizeof(s_help) / sizeof(s_help[0]); i++, y += LINE_H) {
			ui_text(fb, MARGIN, y, UI_W - MARGIN, s_help[i], COLOR_DIM);
		}
	}

	for (int b = 0; b < BUTTON_COUNT; b++) {
		int x0 = b * BUTTON_W;
		bool on = usable((button)b);

		ui_fill(fb, x0 + 2, top + BUTTON_Y, x0 + BUTTON_W - 2, top + BUTTON_Y + BUTTON_H,
			on ? (b == BUTTON_SEND ? COLOR_SEND : COLOR_BUTTON) : COLOR_BACK);
		ui_text_centred(fb, x0 + 2, top + BUTTON_Y, x0 + BUTTON_W - 2, top + BUTTON_Y + BUTTON_H, s_button_names[b],
			on ? COLOR_TEXT : COLOR_OFF);
	}
}

/*
 * The system keyboard for the text to offer. It blocks this thread while
 * it is open; the session goes on. The text is never logged.
 */
static void type_offer(void)
{
	SwkbdState kbd;
	SwkbdButton pressed;

	rdp_screen_suspend();
	memset(s_typed, 0, sizeof(s_typed));
	swkbdInit(&kbd, SWKBD_TYPE_NORMAL, 2, CLIP_OFFER_MAX);
	swkbdSetHintText(&kbd, "Text for the host to paste");
	swkbdSetFeatures(&kbd, SWKBD_MULTILINE);
	pressed = swkbdInputText(&kbd, s_typed, sizeof(s_typed));
	if (pressed == SWKBD_BUTTON_CONFIRM && s_typed[0] != '\0') {
		rdp_clip_offer(s_typed);
	}
	memset(s_typed, 0, sizeof(s_typed));
	rdp_screen_restore();
}

void clip_touch(int x, int y, int top)
{
	button b;

	if (y < top + BUTTON_Y || y >= top + BUTTON_Y + BUTTON_H || x < 0 || x >= BUTTON_COUNT * BUTTON_W) {
		return;
	}
	b = (button)(x / BUTTON_W);
	if (!usable(b)) {
		return;
	}
	switch (b) {
	case BUTTON_SEND:
		type_offer();
		break;
	case BUTTON_GET:
		rdp_clip_fetch();
		break;
	case BUTTON_CLEAR:
		rdp_clip_clear();
		wipe_text();
		break;
	case BUTTON_UP:
		s_scroll = s_scroll > BOX_LINES ? s_scroll - BOX_LINES : 0;
		break;
	case BUTTON_DOWN:
		s_scroll += BOX_LINES;
		break;
	default:
		break;
	}
	changed();
}

void clip_leave(void)
{
	wipe_text();
	/* Coming back fetches the text from the backend again, if it still has one. */
	memset(&s_status, 0, sizeof(s_status));
	s_text_seq = UINT32_MAX;
	changed();
}

u32 clip_generation(void)
{
	rdp_clip_status st;

	rdp_clip_get(&st);
	if (memcmp(&st, &s_status, sizeof(st)) != 0) {
		s_status = st;
		if (st.text_seq != s_text_seq) {
			refresh_text();
		}
		changed();
	}
	return s_generation;
}
