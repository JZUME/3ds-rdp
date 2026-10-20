/*
 * The lower screen (T12): a tab bar along the top, then the Keyboard tab
 * (ui_keyboard.c, the default) or the Logs tab (the session panel and the
 * diag log, printed by the platform consoles).
 *
 * The tab bar takes the console rows above the panel (PLATFORM_TAB_ROWS),
 * so the consoles never print over it. While the Keyboard tab is shown the
 * consoles print off-screen (platform_bottom_console_hidden()); the tab
 * bar shows the modifiers that are down in both tabs.
 */
#include <3ds.h>

#include "diag/diag.h"
#include "platform/platform.h"
#include "ui/ui.h"
#include "ui_draw.h"
#include "ui_keyboard.h"

#define TAB_H (PLATFORM_TAB_ROWS * UI_CHAR_H)
#define TAB_W 80

#define COLOR_BAR UI_RGB(0, 0, 0)
#define COLOR_TAB UI_RGB(40, 40, 40)
#define COLOR_TAB_ON UI_RGB(24, 24, 24) /* the keyboard's background: the tab joins its page */
#define COLOR_TAB_TEXT UI_RGB(140, 140, 140)
#define COLOR_TAB_TEXT_ON UI_RGB(240, 240, 240)
#define COLOR_LINE UI_RGB(90, 150, 220)
#define COLOR_LATCHED UI_RGB(90, 170, 230)
#define COLOR_LOCKED UI_RGB(240, 150, 50)
#define COLOR_NOTE UI_RGB(120, 120, 120)

typedef enum {
	TAB_KEYBOARD,
	TAB_LOGS,
	TAB_COUNT,
} tab;

static const char *const s_tab_names[TAB_COUNT] = { "Keyboard", "Logs" };

static bool s_ready;
static tab s_tab;
static u32 s_drawn;

static void draw_bar(u16 *fb)
{
	keyboard_modifier mods[4];
	int count = keyboard_modifiers(mods);
	int x = UI_W - 4;

	ui_fill(fb, 0, 0, UI_W, TAB_H, COLOR_BAR);
	for (int t = 0; t < TAB_COUNT; t++) {
		bool on = t == (int)s_tab;
		int x0 = t * TAB_W;

		ui_fill(fb, x0 + 1, 2, x0 + TAB_W - 1, TAB_H, on ? COLOR_TAB_ON : COLOR_TAB);
		if (on) {
			ui_fill(fb, x0 + 1, 2, x0 + TAB_W - 1, 4, COLOR_LINE);
		}
		ui_text_centred(fb, x0 + 1, 4, x0 + TAB_W - 1, TAB_H, s_tab_names[t],
			on ? COLOR_TAB_TEXT_ON : COLOR_TAB_TEXT);
	}

	/* Right-aligned: the modifiers that are down, or why keys do nothing. */
	if (!keyboard_enabled()) {
		x -= ui_text_width("no desktop");
		ui_text(fb, x, (TAB_H - UI_CHAR_H) / 2, UI_W, "no desktop", COLOR_NOTE);
		return;
	}
	for (int i = count - 1; i >= 0; i--) {
		x -= ui_text_width(mods[i].name);
		ui_text(fb, x, (TAB_H - UI_CHAR_H) / 2, UI_W, mods[i].name, mods[i].locked ? COLOR_LOCKED : COLOR_LATCHED);
		x -= UI_CHAR_W;
	}
}

void ui_redraw(void)
{
	u16 *fb = platform_bottom_framebuffer();

	if (!s_ready || fb == NULL) {
		return;
	}
	draw_bar(fb);
	if (s_tab == TAB_KEYBOARD) {
		keyboard_draw(fb, TAB_H);
	}
	s_drawn = keyboard_generation();
}

static void select_tab(tab next)
{
	if (next == s_tab) {
		return;
	}
	if (s_tab == TAB_KEYBOARD) {
		keyboard_cancel();
	}
	s_tab = next;
	platform_bottom_console_hidden(next != TAB_LOGS);
	ui_redraw();
	diag_logf("ui: %s tab", s_tab_names[next]);
}

void ui_init(void)
{
	if (platform_bottom_framebuffer() == NULL) {
		diag_logf("ui: bottom framebuffer not 320x240 RGB565: no keyboard");
		return;
	}
	s_ready = true;
	s_tab = TAB_KEYBOARD;
	platform_bottom_console_hidden(true);
	ui_redraw();
}

void ui_update(u32 down, u32 held)
{
	touchPosition touch;
	u64 now = diag_now_ms();

	if (!s_ready) {
		return;
	}

	if (down & KEY_TOUCH) {
		hidTouchRead(&touch);
		if (touch.py < TAB_H) {
			if (touch.px < TAB_COUNT * TAB_W) {
				select_tab((tab)(touch.px / TAB_W));
			}
		} else if (s_tab == TAB_KEYBOARD) {
			keyboard_touch_start(touch.px, touch.py, TAB_H, now);
		}
	} else if (held & KEY_TOUCH) {
		hidTouchRead(&touch);
		keyboard_touch_held(touch.px, touch.py, now);
	} else {
		/* Lifted, or a release this loop never saw (the HOME Menu): nothing is held now. */
		keyboard_touch_end();
	}

	if (keyboard_generation() != s_drawn) {
		ui_redraw();
	}
}

void ui_keyboard_enable(bool enabled)
{
	keyboard_enable(enabled);
}

void ui_keyboard_used(void)
{
	keyboard_used();
}
