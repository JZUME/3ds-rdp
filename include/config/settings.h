#ifndef CONFIG_SETTINGS_H
#define CONFIG_SETTINGS_H

#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

/*
 * App settings, changed on the Settings tab and saved to SETTINGS_PATH as
 * text, one key a line (written through config_write_atomic()):
 *
 *   cpu=268       268 (no L2 cache) or 804 (with it; New 3DS only)
 *   size=400x240  the desktop size for a profile whose size is "default"
 *   logging=off   on: diag.log and rdp-wlog.log on the SD card
 *   passwords=off on: passwords may be saved, encrypted (T19, rdp/passwords.h)
 *   timeout_ms=5000  the TCP connect timeout, SETTINGS_TIMEOUT_MIN_MS to
 *                 SETTINGS_TIMEOUT_MAX_MS; only set by editing the file
 *
 * Read back leniently: unknown keys and invalid values are skipped and
 * keep their defaults.
 */

/* tests/config-host points it elsewhere. */
#ifndef SETTINGS_PATH
#define SETTINGS_PATH "sdmc:/3ds/3ds-rdp/settings.cfg"
#endif

#define SETTINGS_TIMEOUT_DEFAULT_MS 5000
#define SETTINGS_TIMEOUT_MIN_MS 500
#define SETTINGS_TIMEOUT_MAX_MS 30000

typedef struct {
	bool fast_cpu; /* 804 MHz and the L2 cache; ignored on an Old 3DS */
	u16 width;     /* one of profile_size(), never the default */
	u16 height;
	bool logging; /* the diag log and FreeRDP's log go to the SD card too */
	bool passwords; /* saved passwords (T19): off by default */
	u32 timeout_ms; /* TCP connect */
} app_settings;

/* 268 MHz, 400 x 240, no logging, no saved passwords, a 5 s connect timeout. */
void settings_defaults(app_settings *s);

/*
 * Replace s with the settings in path, each invalid line counted in
 * *skipped if it is not NULL. A missing file is the defaults, and false.
 */
bool settings_load(app_settings *s, const char *path, size_t *skipped);
bool settings_save(const app_settings *s, const char *path);

#endif
