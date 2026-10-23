/*
 * The Settings tab, shown while choosing a host: one row a setting, each
 * with a button that steps it to its next value, saved at once.
 *
 *   CPU        268 MHz      804 MHz + L2 on a New 3DS
 *   Desktop    400x240      for profiles whose size is "default"
 *   Logging    Off          diag.log and rdp-wlog.log on the SD card;
 *                           turning it off deletes them (T21)
 *   Passwords  Off          saved passwords, encrypted (T19)
 *   Help       Show         version, model, screens and libraries
 *
 * Help replaces the rows until the screen is touched again (or A or B).
 * Passwords needs a second touch either way: turning it on first says
 * what the encryption does and does not protect against, and turning it
 * off deletes every saved password. Turning Logging off needs one too: it
 * deletes the logs from the SD card (T21).
 *
 * The buttons work it too: Up and Down select a row, A presses it (a
 * second A confirms), Left and Right step the CPU and the desktop size
 * either way, and B cancels a second press being waited for.
 */
#include <stdio.h>
#include <string.h>
#if defined(__has_include)
#if __has_include(<newlib.h>)
#include <newlib.h>
#endif
#endif

#include "app_version.h"
#include "config/profiles.h"
#include "config/settings.h"
#include "diag/diag.h"
#include "graphics/status.h"
#include "platform/platform.h"
#include "rdp/passwords.h"
#include "rdp/rdp.h"
#include "ui/ui.h"
#include "ui_draw.h"
#include "ui_settings.h"

#define ROW_Y 4 /* below the tab bar */
#define ROW_H 26
#define ROW_GAP 4
#define LABEL_X 8
#define BUTTON_X0 136
#define BUTTON_X1 312
#define NOTE_Y (ROW_Y + ROW_COUNT * (ROW_H + ROW_GAP) + 2)
#define HELP_LINE_H 12
#define NOTE_LINE_H 11

#define COLOR_BACK UI_RGB(24, 24, 24)
#define COLOR_TEXT UI_RGB(240, 240, 240)
#define COLOR_DIM UI_RGB(140, 140, 140)
#define COLOR_OFF UI_RGB(90, 90, 90)
#define COLOR_ROW_ON UI_RGB(40, 56, 88)
#define COLOR_BUTTON UI_RGB(72, 72, 72)
#define COLOR_HELP UI_RGB(40, 110, 170)
#define COLOR_CONFIRM UI_RGB(210, 120, 30)
#define COLOR_WARN UI_RGB(240, 170, 80)

typedef enum {
	ROW_CPU,
	ROW_DESKTOP,
	ROW_LOGGING,
	ROW_PASSWORDS,
	ROW_HELP,
	ROW_COUNT,
} row;

static const char *const s_row_names[ROW_COUNT] = { "CPU", "Desktop", "Logging", "Passwords", "Help" };

static app_settings s_settings;
static bool s_loaded;
static size_t s_skipped;
static bool s_help;
static u32 s_generation;
static char s_note[41];
/*
 * The row touched once that waits for a second touch (Passwords either way,
 * Logging to turn it off), or ROW_COUNT.
 */
static row s_confirm = ROW_COUNT;
/* The row Up and Down select and A presses. */
static row s_cursor = ROW_CPU;

/* What turning Passwords on means, shown until the second touch (T19's threat model). */
static const char *const s_password_warning[] = {
	"Passwords are encrypted with a key",
	"from this 3DS. Safe if the SD card is",
	"copied; NOT from anyone who has this",
	"3DS or other homebrew on it.",
	"Press A or touch again to turn it on.",
};

/* What the logs hold and that turning Logging off deletes them (T21). */
static const char *const s_logging_warning[] = {
	"The logs hold host names, user names",
	"and certificate details, never",
	"passwords. Turning Logging off",
	"deletes them from the SD card.",
	"Press A or touch again to turn it off.",
};

static void changed(void)
{
	s_generation++;
}

static void note(const char *text)
{
	snprintf(s_note, sizeof(s_note), "%s", text);
	changed();
}

static void save(void)
{
	if (!settings_save(&s_settings, SETTINGS_PATH)) {
		diag_logf("settings: could not save %s", SETTINGS_PATH);
		note("Could not save to the SD card");
	}
	changed();
}

/* --- Public (ui/ui.h) -------------------------------------------------------- */

void ui_settings_init(void)
{
	s_loaded = settings_load(&s_settings, SETTINGS_PATH, &s_skipped);
	platform_set_fast_cpu(s_settings.fast_cpu);
	diag_set_file_logging(s_settings.logging);
}

const app_settings *ui_settings(void)
{
	return &s_settings;
}

u32 ui_connect_timeout_ms(void)
{
	return s_settings.timeout_ms;
}

void ui_profile_desktop(const profile *p, u16 *width, u16 *height)
{
	if (p->width == 0 && p->height == 0) {
		*width = s_settings.width;
		*height = s_settings.height;
	} else {
		*width = p->width;
		*height = p->height;
	}
}

const char *ui_profile_size_name(const profile *p)
{
	static char text[24];

	if (p->width != 0 || p->height != 0) {
		return profile_size_name(p);
	}
	snprintf(text, sizeof(text), "default %s", profile_size_text(s_settings.width, s_settings.height));
	return text;
}

/* --- The tab ------------------------------------------------------------------ */

void settings_log(void)
{
	diag_logf("settings: %s, cpu %s, desktop %s, log %s, passwords %s, connect timeout %lums",
		s_loaded ? "loaded" : "defaults", platform_cpu_name(), profile_size_text(s_settings.width, s_settings.height),
		s_settings.logging ? "on" : "off", s_settings.passwords ? "on" : "off", (unsigned long)s_settings.timeout_ms);
	if (s_skipped > 0) {
		diag_logf("settings: %lu invalid lines skipped", (unsigned long)s_skipped);
	}
}

static void value_text(row r, char *out, size_t size)
{
	switch (r) {
	case ROW_CPU:
		snprintf(out, size, "%s", !platform_is_new_3ds() ? "268 MHz (Old 3DS)" :
			(s_settings.fast_cpu ? "804 MHz + L2" : "268 MHz"));
		break;
	case ROW_DESKTOP:
		snprintf(out, size, "%s", profile_size_text(s_settings.width, s_settings.height));
		break;
	case ROW_LOGGING:
		snprintf(out, size, "%s", s_confirm == ROW_LOGGING ? "Off and delete?" : (s_settings.logging ? "On" : "Off"));
		break;
	case ROW_PASSWORDS:
		if (s_confirm == ROW_PASSWORDS) {
			snprintf(out, size, "%s", passwords_enabled() ? "Delete all?" : "Turn on?");
		} else {
			snprintf(out, size, "%s", passwords_enabled() ? "On" : "Off");
		}
		break;
	default:
		snprintf(out, size, "Show");
		break;
	}
}

static void row_rect(row r, int top, int *y0, int *y1)
{
	*y0 = top + ROW_Y + (int)r * (ROW_H + ROW_GAP);
	*y1 = *y0 + ROW_H;
}

static void draw_help(u16 *fb, int top)
{
	char text[48];
	int y = top + 6;

#define HELP_LINE(color, ...)                                     \
	do {                                                          \
		snprintf(text, sizeof(text), __VA_ARGS__);                \
		ui_text(fb, LABEL_X, y, UI_W - LABEL_X, text, color);     \
		y += HELP_LINE_H;                                         \
	} while (0)

	HELP_LINE(COLOR_TEXT, "%s %s", APP_NAME, APP_VERSION);
	y += HELP_LINE_H / 2;
	HELP_LINE(COLOR_TEXT, "Model    %s", platform_is_new_3ds() ? "New 3DS" : "Old 3DS");
	HELP_LINE(COLOR_TEXT, "CPU      %s", platform_cpu_name());
	HELP_LINE(COLOR_TEXT, "Screens  top 400x240, lower 320x240");
	HELP_LINE(COLOR_TEXT, "Desktop  %s unless a profile says", profile_size_text(s_settings.width, s_settings.height));
	y += HELP_LINE_H / 2;
	HELP_LINE(COLOR_TEXT, "Libraries");
	HELP_LINE(COLOR_DIM, " %s", rdp_backend_version());
#ifdef _NEWLIB_VERSION
	HELP_LINE(COLOR_DIM, " GCC %s, newlib %s", __VERSION__, _NEWLIB_VERSION);
#else
	HELP_LINE(COLOR_DIM, " GCC %s", __VERSION__);
#endif
	y += HELP_LINE_H / 2;
	HELP_LINE(COLOR_TEXT, "Log      %s", diag_file_logging() ? DIAG_LOG_PATH : "off (screen only)");
	HELP_LINE(COLOR_DIM, " hosts, user names, certificates;");
	HELP_LINE(COLOR_DIM, " never passwords. Off deletes it.");
	HELP_LINE(COLOR_TEXT, "Settings %s", SETTINGS_PATH);
	HELP_LINE(COLOR_TEXT, "Passwords %s", passwords_enabled() ? "saved, encrypted" : "never saved");
#undef HELP_LINE

	ui_text(fb, LABEL_X, UI_H - 12, UI_W, "Touch or B to go back", COLOR_DIM);
}

void settings_draw(u16 *fb, int top)
{
	char text[32];

	ui_fill(fb, 0, top, UI_W, UI_H, COLOR_BACK);
	if (s_help) {
		draw_help(fb, top);
		return;
	}

	for (int r = 0; r < ROW_COUNT; r++) {
		int y0, y1;
		bool usable = (r != ROW_CPU || platform_is_new_3ds());
		u16 color = r == ROW_HELP ? COLOR_HELP : ((row)r == s_confirm ? COLOR_CONFIRM : COLOR_BUTTON);

		row_rect((row)r, top, &y0, &y1);
		if ((row)r == s_cursor) {
			ui_fill(fb, 0, y0 - ROW_GAP / 2, UI_W, y1 + ROW_GAP / 2, COLOR_ROW_ON);
		}
		ui_text(fb, LABEL_X, y0 + (ROW_H - UI_CHAR_H) / 2, BUTTON_X0, s_row_names[r], COLOR_TEXT);
		value_text((row)r, text, sizeof(text));
		ui_fill(fb, BUTTON_X0, y0, BUTTON_X1, y1, usable ? color : COLOR_BACK);
		ui_text_centred(fb, BUTTON_X0, y0, BUTTON_X1, y1, text, usable ? COLOR_TEXT : COLOR_OFF);
	}
	if (s_confirm == ROW_PASSWORDS && !passwords_enabled()) {
		for (size_t i = 0; i < sizeof(s_password_warning) / sizeof(s_password_warning[0]); i++) {
			ui_text(fb, LABEL_X, top + NOTE_Y + (int)i * NOTE_LINE_H, UI_W, s_password_warning[i],
				i == 2 ? COLOR_WARN : COLOR_TEXT);
		}
		return;
	}
	if (s_confirm == ROW_LOGGING) {
		for (size_t i = 0; i < sizeof(s_logging_warning) / sizeof(s_logging_warning[0]); i++) {
			ui_text(fb, LABEL_X, top + NOTE_Y + (int)i * NOTE_LINE_H, UI_W, s_logging_warning[i],
				i == 3 ? COLOR_WARN : COLOR_TEXT);
		}
		return;
	}
	ui_text(fb, LABEL_X, top + NOTE_Y, UI_W, s_note, COLOR_TEXT);
}

/* The second touch on Passwords: on (if this console's secret can be read), or off and everything deleted. */
static void toggle_passwords(void)
{
	bool on = !passwords_enabled();

	if (!passwords_enable(on)) {
		note(on ? "This 3DS's secret could not be read" : "Could not delete the saved passwords");
		if (on) {
			return;
		}
	} else {
		note(on ? "Passwords: Remember on the prompt" : "Saved passwords deleted");
	}
	s_settings.passwords = on;
	diag_logf("settings: passwords %s", on ? "on" : "off");
}

/* The second touch on Logging off: close both logs, then delete them. */
static void logging_off(void)
{
	/* Logged before the file closes, so the file shows it was turned off. */
	diag_logf("settings: log to SD card off");
	rdp_log_release();
	s_settings.logging = false;
	note(diag_set_file_logging(false) ? "Logs deleted from the SD card" : "Could not delete the logs: SD card?");
}

/* A touch or A on row r; Left and Right step the desktop size back (-1) or on (1). */
static void press(row r, int step)
{
	bool confirmed = s_confirm == r;

	s_note[0] = '\0';
	s_confirm = ROW_COUNT;
	changed();

	switch (r) {
	case ROW_CPU:
		if (!platform_is_new_3ds()) {
			note("An Old 3DS runs at 268 MHz only");
			return;
		}
		/* 268 MHz without the L2 cache approximates an Old 3DS's CPU (T08). */
		s_settings.fast_cpu = !s_settings.fast_cpu;
		platform_set_fast_cpu(s_settings.fast_cpu);
		diag_logf("settings: cpu %s", platform_cpu_name());
		graphics_draw_status();
		break;
	case ROW_DESKTOP:
		profile_size_step(&s_settings.width, &s_settings.height, step, false);
		diag_logf("settings: desktop %s", profile_size_text(s_settings.width, s_settings.height));
		break;
	case ROW_LOGGING:
		if (!s_settings.logging) {
			s_settings.logging = true;
			if (!diag_set_file_logging(true)) {
				note("Could not open the log on the SD card");
			} else {
				note("Log: hosts, user names; no passwords");
			}
			/* Logged after the file opens, so the file shows it was turned on. */
			diag_logf("settings: log to SD card on");
		} else if (!confirmed) {
			s_confirm = ROW_LOGGING;
			return;
		} else {
			logging_off();
		}
		break;
	case ROW_PASSWORDS:
		if (!confirmed) {
			s_confirm = ROW_PASSWORDS;
			if (passwords_enabled()) {
				note("A or touch again: delete them all");
			}
			return;
		}
		toggle_passwords();
		break;
	case ROW_HELP:
		s_help = true;
		return;
	default:
		return;
	}
	save();
	/* The top screen shows the profile's desktop size. */
	ui_top_draw();
}

/* Drop the second press Passwords or Logging waits for. */
static void cancel(void)
{
	if (s_confirm != ROW_COUNT) {
		s_confirm = ROW_COUNT;
		s_note[0] = '\0';
		changed();
	}
}

void settings_touch(int x, int y, int top)
{
	if (s_help) {
		s_help = false;
		changed();
		return;
	}
	if (x >= BUTTON_X0 && x < BUTTON_X1) {
		for (int r = 0; r < ROW_COUNT; r++) {
			int y0, y1;

			row_rect((row)r, top, &y0, &y1);
			if (y >= y0 && y < y1) {
				s_cursor = (row)r;
				press((row)r, 1);
				return;
			}
		}
	}
	/* Anywhere else cancels the second touch Passwords or Logging waits for. */
	cancel();
}

void settings_buttons(u32 down)
{
	if (s_help) {
		if (down & (KEY_A | KEY_B)) {
			s_help = false;
			changed();
		}
		return;
	}
	if (down & (KEY_DUP | KEY_DDOWN)) {
		s_cursor = (row)((s_cursor + ROW_COUNT + ((down & KEY_DDOWN) ? 1 : -1)) % ROW_COUNT);
		/* A second press waited for is for the row that was selected. */
		cancel();
		changed();
	} else if (down & KEY_A) {
		press(s_cursor, 1);
	} else if ((down & (KEY_DLEFT | KEY_DRIGHT)) && (s_cursor == ROW_CPU || s_cursor == ROW_DESKTOP)) {
		/* The rows with more than one value to step through; CPU has two, so either way toggles. */
		press(s_cursor, (down & KEY_DLEFT) ? -1 : 1);
	} else if (down & KEY_B) {
		cancel();
	}
}

void settings_leave(void)
{
	if (s_help || s_confirm != ROW_COUNT || s_note[0] != '\0') {
		s_help = false;
		s_confirm = ROW_COUNT;
		s_note[0] = '\0';
		changed();
	}
}

u32 settings_generation(void)
{
	return s_generation;
}
