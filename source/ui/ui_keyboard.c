/*
 * The lower-screen PC keyboard (T12): a US ANSI layout on two pages of
 * five rows, sent to the host as scancodes (rdp_input_scancode()), so
 * Ctrl, Alt and Win shortcuts work as on a PC.
 *
 * - abc: the main block. Esc, the number row and Backspace; Tab to \;
 *   Caps Lock to Enter; Shift to Shift; then Fn, Ctrl, Win, Alt, Space and `.
 * - Fn: F1 to F12; Insert, Home, Page Up, Print Screen and Menu; Delete,
 *   End, Page Down, Up and Esc; then abc, Ctrl, Win, Alt, Left, Down and Right.
 *
 * Keys: down when touched, repeating while held (as the D-pad does), up
 * when the stylus lifts or slides off the key. Sliding onto another key
 * does not press it.
 *
 * Modifiers (Shift, Ctrl, Alt, Win) are sticky. One touch latches one and
 * sends its key down: it stays down for the next key, click or D-pad key,
 * then goes up. A second touch locks it down until a third touch, which
 * sends it up. So a modifier alone (Win for the Start menu) is three
 * touches. The modifiers keep their state across pages and tabs: only
 * hiding the desktop, the system keyboard or the end of the session
 * releases them.
 *
 * What is typed is never logged.
 */
#include <string.h>

#include "rdp/rdp.h"
#include "ui_draw.h"
#include "ui_keyboard.h"

#define ROWS 5
/* Key widths are in quarters of a letter key; each row is 15 letter keys wide. */
#define ROW_QUARTERS 60
/* A held touch stays on its key while it is this close to it. */
#define SLIDE_MARGIN 6

#define KEY_REPEAT_DELAY_MS 500
#define KEY_REPEAT_MS 50

#define COLOR_BACK UI_RGB(24, 24, 24)
#define COLOR_KEY UI_RGB(72, 72, 72)
#define COLOR_SPECIAL UI_RGB(48, 48, 48)
#define COLOR_PAGE UI_RGB(40, 56, 88)
#define COLOR_PRESSED UI_RGB(90, 150, 220)
#define COLOR_LATCHED UI_RGB(40, 110, 170)
#define COLOR_LOCKED UI_RGB(210, 120, 30)
#define COLOR_LABEL UI_RGB(240, 240, 240)
#define COLOR_LABEL_OFF UI_RGB(120, 120, 120)

typedef enum {
	MOD_SHIFT,
	MOD_CTRL,
	MOD_ALT,
	MOD_WIN,
	MOD_COUNT,
} modifier;

typedef enum {
	MOD_OFF,
	MOD_LATCHED,
	MOD_LOCKED,
} modifier_state;

typedef enum {
	KIND_KEY,
	KIND_SPECIAL, /* a key, drawn darker: not a character */
	KIND_MOD,
	KIND_PAGE,
} key_kind;

typedef struct {
	u8 width; /* quarters; 0 ends a row */
	u8 kind;
	u8 mod;   /* KIND_MOD */
	u16 scancode;
	const char *label;
	const char *shifted; /* with Shift on; NULL: the same */
} key_def;

static const struct {
	u16 scancode;
	const char *name;
} s_mods[MOD_COUNT] = {
	[MOD_SHIFT] = { 0x2A, "Shift" },
	[MOD_CTRL] = { 0x1D, "Ctrl" },
	[MOD_ALT] = { 0x38, "Alt" },
	[MOD_WIN] = { 0x15B, "Win" },
};

/* Scan code set 1; 0x100 marks an extended key, as FreeRDP's RDP_SCANCODE_* do. */
#define CHAR(sc, label, shifted) { 4, KIND_KEY, 0, sc, label, shifted }
#define SPECIAL(w, sc, label) { w, KIND_SPECIAL, 0, sc, label, NULL }
#define MOD(w, mod, label) { w, KIND_MOD, mod, 0, label, NULL }
#define PAGE(w, label) { w, KIND_PAGE, 0, 0, label, NULL }
#define END { 0, 0, 0, 0, NULL, NULL }

static const key_def s_abc[ROWS][16] = {
	{
		SPECIAL(5, 0x01, "Esc"), CHAR(0x02, "1", "!"), CHAR(0x03, "2", "@"), CHAR(0x04, "3", "#"),
		CHAR(0x05, "4", "$"), CHAR(0x06, "5", "%"), CHAR(0x07, "6", "^"), CHAR(0x08, "7", "&"),
		CHAR(0x09, "8", "*"), CHAR(0x0A, "9", "("), CHAR(0x0B, "0", ")"), CHAR(0x0C, "-", "_"),
		CHAR(0x0D, "=", "+"), SPECIAL(7, 0x0E, "Bksp"), END,
	},
	{
		SPECIAL(6, 0x0F, "Tab"), CHAR(0x10, "q", "Q"), CHAR(0x11, "w", "W"), CHAR(0x12, "e", "E"),
		CHAR(0x13, "r", "R"), CHAR(0x14, "t", "T"), CHAR(0x15, "y", "Y"), CHAR(0x16, "u", "U"),
		CHAR(0x17, "i", "I"), CHAR(0x18, "o", "O"), CHAR(0x19, "p", "P"), CHAR(0x1A, "[", "{"),
		CHAR(0x1B, "]", "}"), { 6, KIND_KEY, 0, 0x2B, "\\", "|" }, END,
	},
	{
		SPECIAL(7, 0x3A, "Caps"), CHAR(0x1E, "a", "A"), CHAR(0x1F, "s", "S"), CHAR(0x20, "d", "D"),
		CHAR(0x21, "f", "F"), CHAR(0x22, "g", "G"), CHAR(0x23, "h", "H"), CHAR(0x24, "j", "J"),
		CHAR(0x25, "k", "K"), CHAR(0x26, "l", "L"), CHAR(0x27, ";", ":"), CHAR(0x28, "'", "\""),
		SPECIAL(9, 0x1C, "Enter"), END,
	},
	{
		MOD(9, MOD_SHIFT, "Shift"), CHAR(0x2C, "z", "Z"), CHAR(0x2D, "x", "X"), CHAR(0x2E, "c", "C"),
		CHAR(0x2F, "v", "V"), CHAR(0x30, "b", "B"), CHAR(0x31, "n", "N"), CHAR(0x32, "m", "M"),
		CHAR(0x33, ",", "<"), CHAR(0x34, ".", ">"), CHAR(0x35, "/", "?"), MOD(11, MOD_SHIFT, "Shift"), END,
	},
	{
		PAGE(6, "Fn"), MOD(7, MOD_CTRL, "Ctrl"), MOD(6, MOD_WIN, "Win"), MOD(6, MOD_ALT, "Alt"),
		{ 31, KIND_KEY, 0, 0x39, "Space", NULL }, CHAR(0x29, "`", "~"), END,
	},
};

/* Navigation keys in the same columns as on a PC; Up sits over Down. */
static const key_def s_fn[ROWS][16] = {
	{
		SPECIAL(10, 0x3B, "F1"), SPECIAL(10, 0x3C, "F2"), SPECIAL(10, 0x3D, "F3"),
		SPECIAL(10, 0x3E, "F4"), SPECIAL(10, 0x3F, "F5"), SPECIAL(10, 0x40, "F6"), END,
	},
	{
		SPECIAL(10, 0x41, "F7"), SPECIAL(10, 0x42, "F8"), SPECIAL(10, 0x43, "F9"),
		SPECIAL(10, 0x44, "F10"), SPECIAL(10, 0x57, "F11"), SPECIAL(10, 0x58, "F12"), END,
	},
	{
		SPECIAL(12, 0x152, "Ins"), SPECIAL(12, 0x147, "Home"), SPECIAL(12, 0x149, "PgUp"),
		SPECIAL(12, 0x137, "PrtSc"), SPECIAL(12, 0x15D, "Menu"), END,
	},
	{
		SPECIAL(12, 0x153, "Del"), SPECIAL(12, 0x14F, "End"), SPECIAL(12, 0x151, "PgDn"),
		SPECIAL(12, 0x148, "\x18"), SPECIAL(12, 0x01, "Esc"), END,
	},
	{
		PAGE(6, "abc"), MOD(7, MOD_CTRL, "Ctrl"), MOD(6, MOD_WIN, "Win"), MOD(6, MOD_ALT, "Alt"),
		SPECIAL(11, 0x14B, "\x1b"), SPECIAL(12, 0x150, "\x19"), SPECIAL(12, 0x14D, "\x1a"), END,
	},
};

static const key_def (*const s_pages[])[16] = { s_abc, s_fn };
#define PAGES (sizeof(s_pages) / sizeof(s_pages[0]))

typedef struct {
	int x0, y0, x1, y1;
} box;

static bool s_enabled;
static u32 s_generation = 1;
static size_t s_page;
static modifier_state s_mod[MOD_COUNT];

/* The key the stylus is holding down, and where it is. */
static const key_def *s_pressed;
static box s_pressed_box;
static u64 s_repeat_ms;

static box key_box(int top, int row, int q0, int q1)
{
	box b;

	b.x0 = q0 * UI_W / ROW_QUARTERS;
	b.x1 = q1 * UI_W / ROW_QUARTERS;
	b.y0 = top + row * (UI_H - top) / ROWS;
	b.y1 = top + (row + 1) * (UI_H - top) / ROWS;
	return b;
}

/* The key under a point of the current page, and its box. */
static const key_def *key_at(int x, int y, int top, box *out)
{
	const key_def(*rows)[16] = s_pages[s_page];
	int row;
	int q = 0;

	if (y < top || y >= UI_H || x < 0 || x >= UI_W) {
		return NULL;
	}
	row = (y - top) * ROWS / (UI_H - top);
	for (const key_def *key = rows[row]; key->width != 0; key++) {
		box b = key_box(top, row, q, q + key->width);

		if (x >= b.x0 && x < b.x1) {
			*out = b;
			return key;
		}
		q += key->width;
	}
	return NULL;
}

static void changed(void)
{
	s_generation++;
}

static void send_modifier(modifier mod, bool down)
{
	rdp_input_scancode(s_mods[mod].scancode, down, false);
}

/* After a key, a click or a D-pad key: the modifiers latched for it go up. */
static void spend_latched(void)
{
	for (int mod = 0; mod < MOD_COUNT; mod++) {
		if (s_mod[mod] == MOD_LATCHED) {
			s_mod[mod] = MOD_OFF;
			send_modifier((modifier)mod, false);
			changed();
		}
	}
}

/* Off -> latched (down) -> locked -> off (up). */
static void tap_modifier(modifier mod)
{
	switch (s_mod[mod]) {
	case MOD_OFF:
		s_mod[mod] = MOD_LATCHED;
		send_modifier(mod, true);
		break;
	case MOD_LATCHED:
		s_mod[mod] = MOD_LOCKED;
		break;
	case MOD_LOCKED:
		s_mod[mod] = MOD_OFF;
		send_modifier(mod, false);
		break;
	}
	changed();
}

static void release_pressed(void)
{
	if (s_pressed == NULL) {
		return;
	}
	rdp_input_scancode(s_pressed->scancode, false, false);
	s_pressed = NULL;
	spend_latched();
	changed();
}

void keyboard_touch_start(int x, int y, int top, u64 now_ms)
{
	box b;
	const key_def *key = key_at(x, y, top, &b);

	release_pressed();
	if (key == NULL) {
		return;
	}
	if (key->kind == KIND_PAGE) {
		s_page = (s_page + 1) % PAGES;
		changed();
		return;
	}
	if (!s_enabled) {
		return;
	}
	if (key->kind == KIND_MOD) {
		tap_modifier((modifier)key->mod);
		return;
	}
	s_pressed = key;
	s_pressed_box = b;
	s_repeat_ms = now_ms + KEY_REPEAT_DELAY_MS;
	rdp_input_scancode(key->scancode, true, false);
	changed();
}

void keyboard_touch_held(int x, int y, u64 now_ms)
{
	if (s_pressed == NULL) {
		return;
	}
	if (x < s_pressed_box.x0 - SLIDE_MARGIN || x >= s_pressed_box.x1 + SLIDE_MARGIN ||
		y < s_pressed_box.y0 - SLIDE_MARGIN || y >= s_pressed_box.y1 + SLIDE_MARGIN) {
		/* Slid off: the touch no longer means this key. */
		release_pressed();
	} else if (now_ms >= s_repeat_ms) {
		s_repeat_ms = now_ms + KEY_REPEAT_MS;
		rdp_input_scancode(s_pressed->scancode, true, true);
	}
}

void keyboard_touch_end(void)
{
	release_pressed();
}

void keyboard_cancel(void)
{
	release_pressed();
}

void keyboard_enable(bool enabled)
{
	if (enabled == s_enabled) {
		return;
	}
	if (!enabled) {
		release_pressed();
		for (int mod = 0; mod < MOD_COUNT; mod++) {
			if (s_mod[mod] != MOD_OFF) {
				s_mod[mod] = MOD_OFF;
				send_modifier((modifier)mod, false);
			}
		}
	}
	s_enabled = enabled;
	changed();
}

bool keyboard_enabled(void)
{
	return s_enabled;
}

void keyboard_used(void)
{
	spend_latched();
}

u32 keyboard_generation(void)
{
	return s_generation;
}

int keyboard_modifiers(keyboard_modifier out[4])
{
	int count = 0;

	/* In the order a shortcut is written: Ctrl+Alt+Shift+Win. */
	static const modifier order[MOD_COUNT] = { MOD_CTRL, MOD_ALT, MOD_SHIFT, MOD_WIN };

	for (int i = 0; i < MOD_COUNT; i++) {
		if (s_mod[order[i]] != MOD_OFF) {
			out[count].name = s_mods[order[i]].name;
			out[count].locked = s_mod[order[i]] == MOD_LOCKED;
			count++;
		}
	}
	return count;
}

static u16 key_color(const key_def *key)
{
	switch (key->kind) {
	case KIND_MOD:
		return s_mod[key->mod] == MOD_LOCKED ? COLOR_LOCKED
						       : (s_mod[key->mod] == MOD_LATCHED ? COLOR_LATCHED : COLOR_SPECIAL);
	case KIND_PAGE:
		return COLOR_PAGE;
	case KIND_SPECIAL:
		return key == s_pressed ? COLOR_PRESSED : COLOR_SPECIAL;
	default:
		return key == s_pressed ? COLOR_PRESSED : COLOR_KEY;
	}
}

void keyboard_draw(u16 *fb, int top)
{
	const key_def(*rows)[16] = s_pages[s_page];
	bool shift = s_mod[MOD_SHIFT] != MOD_OFF;

	ui_fill(fb, 0, top, UI_W, UI_H, COLOR_BACK);
	for (int row = 0; row < ROWS; row++) {
		int q = 0;

		for (const key_def *key = rows[row]; key->width != 0; key++) {
			box b = key_box(top, row, q, q + key->width);
			const char *label = shift && key->shifted != NULL ? key->shifted : key->label;
			bool live = s_enabled || key->kind == KIND_PAGE;

			/* A one-pixel border all round: two pixels between keys. */
			ui_fill(fb, b.x0 + 1, b.y0 + 1, b.x1 - 1, b.y1 - 1, key_color(key));
			ui_text_centred(fb, b.x0 + 1, b.y0 + 1, b.x1 - 1, b.y1 - 1, label,
				live ? COLOR_LABEL : COLOR_LABEL_OFF);
			q += key->width;
		}
	}
}
