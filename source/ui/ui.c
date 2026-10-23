/*
 * The lower screen (T12, T11, T13): a tab bar along the top, then the Keys
 * tab (ui_keyboard.c), the Pad and Touch tabs (ui_pointer.c), the Logs tab
 * (the session panel and the diag log, printed by the platform consoles),
 * the Hosts tab (ui_hosts.c, the connection profiles, shown at start) or
 * the Settings tab (ui_settings.c).
 *
 * The tabs depend on the mode: choosing a host shows Hosts, Settings and
 * Logs, a connection (from its start until it is closed) Keys, Pad, Touch
 * and Logs.
 * Each change of mode goes back to the mode's first tab.
 *
 * ZL and ZR (New 3DS) step through the tabs in either mode, and so do L
 * and R while choosing a host (during a connection they turn the wheel).
 * While choosing a host the D-pad, A and B go to the tab shown too (Up and
 * Down select a profile outside the Settings tab).
 *
 * The tab bar takes the console rows above the panel (PLATFORM_TAB_ROWS),
 * so the consoles never print over it. While another tab than Logs is
 * shown the consoles print off-screen (platform_bottom_console_hidden());
 * the tab bar shows the modifiers that are down in every tab.
 */
#include <3ds.h>

#include "diag/diag.h"
#include "platform/platform.h"
#include "rdp/rdp.h"
#include "ui/ui.h"
#include "ui_draw.h"
#include "ui_hosts.h"
#include "ui_keyboard.h"
#include "ui_pointer.h"
#include "ui_settings.h"

#define TAB_H (PLATFORM_TAB_ROWS * UI_CHAR_H)
/* Four session tabs leave room for "no desktop" or the modifiers' initials beside them. */
#define TAB_W 47
/* Choosing a host shows nothing beside the tabs: room for "Settings". */
#define HOST_TAB_W 72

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
	TAB_TRACKPAD,
	TAB_TOUCH,
	TAB_LOGS,
	TAB_HOSTS,
	TAB_SETTINGS,
	TAB_COUNT,
} tab;

static const char *const s_tab_names[TAB_COUNT] = { "Keys", "Pad", "Touch", "Logs", "Hosts", "Settings" };

/* The tab bar of each mode, left to right; the first is shown when the mode starts. */
static const tab s_host_tabs[] = { TAB_HOSTS, TAB_SETTINGS, TAB_LOGS };
static const tab s_session_tabs[] = { TAB_KEYBOARD, TAB_TRACKPAD, TAB_TOUCH, TAB_LOGS };

#define SESSION_TABS (int)(sizeof(s_session_tabs) / sizeof(s_session_tabs[0]))
#define HOST_TABS (int)(sizeof(s_host_tabs) / sizeof(s_host_tabs[0]))

static bool s_ready;
static bool s_session;
static tab s_tab;
static u32 s_drawn_keyboard;
static u32 s_drawn_pointer;
static u32 s_drawn_hosts;
static u32 s_drawn_settings;

static bool pointer_tab(tab t)
{
	return t == TAB_TRACKPAD || t == TAB_TOUCH;
}

static pointer_mode pointer_tab_mode(tab t)
{
	return t == TAB_TOUCH ? POINTER_TOUCH : POINTER_TRACKPAD;
}

static const tab *mode_tabs(int *count)
{
	*count = s_session ? SESSION_TABS : HOST_TABS;
	return s_session ? s_session_tabs : s_host_tabs;
}

static int tab_width(void)
{
	return s_session ? TAB_W : HOST_TAB_W;
}

static void draw_bar(u16 *fb)
{
	keyboard_modifier mods[4];
	int count = keyboard_modifiers(mods);
	int tab_count;
	const tab *tabs = mode_tabs(&tab_count);
	int x = UI_W - 4;
	int width = 0;
	int tab_w = tab_width();
	bool initials;

	ui_fill(fb, 0, 0, UI_W, TAB_H, COLOR_BAR);
	for (int i = 0; i < tab_count; i++) {
		tab t = tabs[i];
		bool on = t == s_tab;
		int x0 = i * tab_w;

		ui_fill(fb, x0 + 1, 2, x0 + tab_w - 1, TAB_H, on ? COLOR_TAB_ON : COLOR_TAB);
		if (on) {
			ui_fill(fb, x0 + 1, 2, x0 + tab_w - 1, 4, COLOR_LINE);
		}
		ui_text_centred(fb, x0 + 1, 4, x0 + tab_w - 1, TAB_H, s_tab_names[t],
			on ? COLOR_TAB_TEXT_ON : COLOR_TAB_TEXT);
	}

	/* Right-aligned: the modifiers that are down, or why keys do nothing. Choosing a host has no keys. */
	if (!s_session) {
		return;
	}
	if (!keyboard_enabled()) {
		x -= ui_text_width("no desktop");
		ui_text(fb, x, (TAB_H - UI_CHAR_H) / 2, UI_W, "no desktop", COLOR_NOTE);
		return;
	}
	/* Initials (C A S W) when the names do not fit beside the tabs. */
	for (int i = 0; i < count; i++) {
		width += ui_text_width(mods[i].name) + (i > 0 ? UI_CHAR_W : 0);
	}
	initials = width > x - tab_count * tab_w - UI_CHAR_W;
	for (int i = count - 1; i >= 0; i--) {
		char initial[2] = { mods[i].name[0], '\0' };
		const char *name = initials ? initial : mods[i].name;

		x -= ui_text_width(name);
		ui_text(fb, x, (TAB_H - UI_CHAR_H) / 2, UI_W, name, mods[i].locked ? COLOR_LOCKED : COLOR_LATCHED);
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
	} else if (pointer_tab(s_tab)) {
		pointer_draw(fb, TAB_H, pointer_tab_mode(s_tab));
	} else if (s_tab == TAB_HOSTS) {
		hosts_draw(fb, TAB_H);
	} else if (s_tab == TAB_SETTINGS) {
		settings_draw(fb, TAB_H);
	}
	s_drawn_keyboard = keyboard_generation();
	s_drawn_pointer = pointer_generation();
	s_drawn_hosts = hosts_generation();
	s_drawn_settings = settings_generation();
}

static void select_tab(tab next)
{
	if (next == s_tab) {
		return;
	}
	/* Nothing the stylus held down stays down in a tab that is not shown. */
	if (s_tab == TAB_KEYBOARD) {
		keyboard_cancel();
	} else if (pointer_tab(s_tab)) {
		pointer_cancel();
	} else if (s_tab == TAB_SETTINGS) {
		settings_leave();
	}
	s_tab = next;
	platform_bottom_console_hidden(next != TAB_LOGS);
	ui_redraw();
	diag_logf("ui: %s tab", s_tab_names[next]);
}

/* L and R: the previous or next tab of the mode, round again. */
static void step_tab(int step)
{
	int tab_count;
	const tab *tabs = mode_tabs(&tab_count);
	int i = 0;

	while (i < tab_count && tabs[i] != s_tab) {
		i++;
	}
	select_tab(tabs[(i + tab_count + step) % tab_count]);
}

/* The buttons while choosing a host. SELECT, START, X and Y are main.c's and ui_top.c's. */
static void host_buttons(u32 down)
{
	if (s_tab == TAB_HOSTS) {
		hosts_buttons(down);
	} else if (s_tab == TAB_SETTINGS) {
		settings_buttons(down);
	} else if (down & (KEY_DUP | KEY_DDOWN)) {
		/* The top screen shows the selected profile on every tab. */
		ui_profile_step((down & KEY_DDOWN) ? 1 : -1);
	}
}

void ui_init(void)
{
	/* The profiles are needed even without the screen: SELECT connects to the selected one. */
	hosts_init();
	settings_log();
	if (platform_bottom_framebuffer() == NULL) {
		diag_logf("ui: bottom framebuffer not 320x240 RGB565: no keyboard");
		return;
	}
	s_ready = true;
	s_session = false;
	s_tab = s_host_tabs[0];
	platform_bottom_console_hidden(true);
	ui_redraw();
}

void ui_update(u32 down, u32 held)
{
	touchPosition touch;
	u64 now = diag_now_ms();
	int tab_count;
	const tab *tabs;
	bool switched = false;

	if (!s_ready) {
		return;
	}

	/*
	 * A connection started or was closed: the other mode's tabs, from its
	 * first. No tab is first in one mode and shown in the other, so the
	 * tab always changes and select_tab() draws the new bar.
	 */
	if (rdp_session_active() != s_session) {
		s_session = !s_session;
		diag_logf("ui: %s tabs", s_session ? "session" : "host");
		select_tab(mode_tabs(&tab_count)[0]);
		switched = true;
	}
	/* Not on the frame the mode changed: that press ended or started the connection. */
	if (!switched) {
		u32 tab_keys = KEY_ZL | KEY_ZR | (s_session ? 0 : KEY_L | KEY_R);

		if (down & tab_keys) {
			step_tab((down & (KEY_R | KEY_ZR)) ? 1 : -1);
		} else if (!s_session) {
			host_buttons(down);
		}
	}

	tabs = mode_tabs(&tab_count);
	if (down & KEY_TOUCH) {
		hidTouchRead(&touch);
		if (touch.py < TAB_H) {
			if (touch.px < tab_count * tab_width()) {
				select_tab(tabs[touch.px / tab_width()]);
			}
		} else if (s_tab == TAB_KEYBOARD) {
			keyboard_touch_start(touch.px, touch.py, TAB_H, now);
		} else if (pointer_tab(s_tab)) {
			pointer_touch_start(pointer_tab_mode(s_tab), touch.px, touch.py, TAB_H, now);
		} else if (s_tab == TAB_HOSTS) {
			hosts_touch(touch.px, touch.py, TAB_H);
		} else if (s_tab == TAB_SETTINGS) {
			settings_touch(touch.px, touch.py, TAB_H);
		}
	} else if (held & KEY_TOUCH) {
		hidTouchRead(&touch);
		keyboard_touch_held(touch.px, touch.py, now);
		pointer_touch_held(touch.px, touch.py, now);
	} else {
		/* Lifted, or a release this loop never saw (the HOME Menu): nothing is held now. */
		keyboard_touch_end();
		pointer_touch_end(now);
	}

	if (keyboard_generation() != s_drawn_keyboard || pointer_generation() != s_drawn_pointer ||
		(s_tab == TAB_HOSTS && hosts_generation() != s_drawn_hosts) ||
		(s_tab == TAB_SETTINGS && settings_generation() != s_drawn_settings)) {
		ui_redraw();
	}
}

void ui_input_enable(bool enabled)
{
	keyboard_enable(enabled);
	pointer_enable(enabled);
}

void ui_touch_mirror(const u16 *viewport, const rdp_rect *rects, size_t count)
{
	if (s_ready && s_tab == TAB_TOUCH) {
		pointer_mirror(platform_bottom_framebuffer(), TAB_H, viewport, rects, count);
	}
}

void ui_keyboard_used(void)
{
	keyboard_used();
}
