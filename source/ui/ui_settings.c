/*
 * The Settings tab, shown while choosing a host: one row a setting, each
 * with a button that steps it to its next value, saved at once.
 *
 *   CPU        268 MHz      804 MHz + L2 on a New 3DS
 *   Connect    Non-blocking the T02 TCP probe's connect()
 *   Desktop    400x240      for profiles whose size is "default"
 *   Logging    Off          diag.log and rdp-wlog.log on the SD card
 *   Help       Show         version, model, screens and libraries
 *
 * Help replaces the rows until the screen is touched again.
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
#include "diag/net_harness.h"
#include "graphics/status.h"
#include "platform/platform.h"
#include "rdp/rdp.h"
#include "ui/ui.h"
#include "ui_draw.h"
#include "ui_settings.h"

#define ROW_Y 4 /* below the tab bar */
#define ROW_H 30
#define ROW_GAP 6
#define LABEL_X 8
#define BUTTON_X0 136
#define BUTTON_X1 312
#define NOTE_Y (ROW_Y + ROW_COUNT * (ROW_H + ROW_GAP) + 2)
#define HELP_LINE_H 12

#define COLOR_BACK UI_RGB(24, 24, 24)
#define COLOR_TEXT UI_RGB(240, 240, 240)
#define COLOR_DIM UI_RGB(140, 140, 140)
#define COLOR_OFF UI_RGB(90, 90, 90)
#define COLOR_BUTTON UI_RGB(72, 72, 72)
#define COLOR_HELP UI_RGB(40, 110, 170)

typedef enum {
	ROW_CPU,
	ROW_CONNECT,
	ROW_DESKTOP,
	ROW_LOGGING,
	ROW_HELP,
	ROW_COUNT,
} row;

static const char *const s_row_names[ROW_COUNT] = { "CPU", "Connect", "Desktop", "Logging", "Help" };

static app_settings s_settings;
static bool s_loaded;
static size_t s_skipped;
static bool s_help;
static u32 s_generation;
static char s_note[41];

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
	diag_logf("settings: %s, cpu %s, %s, desktop %s, log %s", s_loaded ? "loaded" : "defaults",
		platform_cpu_name(), s_settings.blocking ? "blocking" : "nonblocking",
		profile_size_text(s_settings.width, s_settings.height), s_settings.logging ? "on" : "off");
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
	case ROW_CONNECT:
		snprintf(out, size, "%s", s_settings.blocking ? "Blocking" : "Non-blocking");
		break;
	case ROW_DESKTOP:
		snprintf(out, size, "%s", profile_size_text(s_settings.width, s_settings.height));
		break;
	case ROW_LOGGING:
		snprintf(out, size, "%s", s_settings.logging ? "On" : "Off");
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
	HELP_LINE(COLOR_DIM, "%s", APP_MILESTONE);
	y += HELP_LINE_H / 2;
	HELP_LINE(COLOR_TEXT, "Model    %s", platform_is_new_3ds() ? "New 3DS" : "Old 3DS");
	HELP_LINE(COLOR_TEXT, "CPU      %s", platform_cpu_name());
	HELP_LINE(COLOR_TEXT, "Screens  top 400x240, lower 320x240");
	HELP_LINE(COLOR_TEXT, "Desktop  %s unless a profile says", profile_size_text(s_settings.width, s_settings.height));
	y += HELP_LINE_H / 2;
	HELP_LINE(COLOR_TEXT, "Libraries");
	HELP_LINE(COLOR_DIM, " %s", rdp_probe_backend());
#ifdef _NEWLIB_VERSION
	HELP_LINE(COLOR_DIM, " GCC %s, newlib %s", __VERSION__, _NEWLIB_VERSION);
#else
	HELP_LINE(COLOR_DIM, " GCC %s", __VERSION__);
#endif
	y += HELP_LINE_H / 2;
	HELP_LINE(COLOR_TEXT, "Log      %s", diag_file_logging() ? DIAG_LOG_PATH : "off (screen only)");
	HELP_LINE(COLOR_TEXT, "Settings %s", SETTINGS_PATH);
#undef HELP_LINE

	ui_text(fb, LABEL_X, UI_H - 12, UI_W, "Touch to go back", COLOR_DIM);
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
		bool usable = r != ROW_CPU || platform_is_new_3ds();

		row_rect((row)r, top, &y0, &y1);
		ui_text(fb, LABEL_X, y0 + (ROW_H - UI_CHAR_H) / 2, BUTTON_X0, s_row_names[r], COLOR_TEXT);
		value_text((row)r, text, sizeof(text));
		ui_fill(fb, BUTTON_X0, y0, BUTTON_X1, y1,
			!usable ? COLOR_BACK : (r == ROW_HELP ? COLOR_HELP : COLOR_BUTTON));
		ui_text_centred(fb, BUTTON_X0, y0, BUTTON_X1, y1, text, usable ? COLOR_TEXT : COLOR_OFF);
	}
	ui_text(fb, LABEL_X, top + NOTE_Y, UI_W, s_note, COLOR_TEXT);
}

static void press(row r)
{
	s_note[0] = '\0';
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
	case ROW_CONNECT:
		s_settings.blocking = !s_settings.blocking;
		diag_logf("settings: connect mode %s", s_settings.blocking ? "blocking" : "nonblocking");
		if (s_settings.blocking) {
			note("Blocking: a probe cannot be cancelled");
		}
		break;
	case ROW_DESKTOP:
		profile_size_step(&s_settings.width, &s_settings.height, 1, false);
		diag_logf("settings: desktop %s", profile_size_text(s_settings.width, s_settings.height));
		break;
	case ROW_LOGGING:
		s_settings.logging = !s_settings.logging;
		/* Logged either side of the file, so the file shows it was turned on or off. */
		if (!s_settings.logging) {
			diag_logf("settings: log to SD card off");
		}
		if (!diag_set_file_logging(s_settings.logging)) {
			note("Could not open the log on the SD card");
		}
		if (s_settings.logging) {
			diag_logf("settings: log to SD card on");
		}
		break;
	case ROW_HELP:
		s_help = true;
		return;
	default:
		return;
	}
	save();
	/* The top screen shows the connect mode and the profile's desktop size. */
	net_harness_draw();
}

void settings_touch(int x, int y, int top)
{
	if (s_help) {
		s_help = false;
		changed();
		return;
	}
	if (x < BUTTON_X0 || x >= BUTTON_X1) {
		return;
	}
	for (int r = 0; r < ROW_COUNT; r++) {
		int y0, y1;

		row_rect((row)r, top, &y0, &y1);
		if (y >= y0 && y < y1) {
			press((row)r);
			return;
		}
	}
}

void settings_leave(void)
{
	if (s_help || s_note[0] != '\0') {
		s_help = false;
		s_note[0] = '\0';
		changed();
	}
}

u32 settings_generation(void)
{
	return s_generation;
}
