/*
 * App settings (the Settings tab). The file, as written:
 *
 *   # 3DS RDP settings.
 *   cpu=268
 *   size=400x240
 *   logging=off
 *   passwords=off
 *   timeout_ms=5000
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config/config_file.h"
#include "config/profiles.h"
#include "config/settings.h"

#define LINE_MAX_LEN 64

void settings_defaults(app_settings *s)
{
	memset(s, 0, sizeof(*s));
	profile_size(0, &s->width, &s->height);
	s->timeout_ms = SETTINGS_TIMEOUT_DEFAULT_MS;
}

/* A whole number of milliseconds in range into *out; false otherwise. */
static bool parse_timeout(const char *value, u32 *out)
{
	char *end;
	unsigned long ms;

	if (value[0] < '0' || value[0] > '9') {
		return false;
	}
	ms = strtoul(value, &end, 10);
	if (*end != '\0' || ms < SETTINGS_TIMEOUT_MIN_MS || ms > SETTINGS_TIMEOUT_MAX_MS) {
		return false;
	}
	*out = (u32)ms;
	return true;
}

/* "on"/"off" and the like into *out; false if it is neither. */
static bool parse_choice(const char *value, const char *yes, const char *no, bool *out)
{
	if (strcmp(value, yes) == 0) {
		*out = true;
		return true;
	}
	if (strcmp(value, no) == 0) {
		*out = false;
		return true;
	}
	return false;
}

bool settings_load(app_settings *s, const char *path, size_t *skipped)
{
	char line[LINE_MAX_LEN];
	size_t dropped = 0;
	bool too_long = false;
	FILE *file;

	settings_defaults(s);
	file = config_open_read(path);
	if (file == NULL) {
		if (skipped != NULL) {
			*skipped = 0;
		}
		return false;
	}

	while (fgets(line, sizeof(line), file) != NULL) {
		size_t len = strlen(line);
		char *text;
		char *eq;
		char *key;
		char *value;
		bool ok;

		/* The rest of a line too long for the buffer: skip it with its start. */
		if (len > 0 && line[len - 1] != '\n' && !feof(file)) {
			too_long = true;
			continue;
		}
		if (too_long) {
			too_long = false;
			dropped++;
			continue;
		}

		text = config_trim(line);
		if (text[0] == '\0' || text[0] == '#') {
			continue;
		}
		eq = strchr(text, '=');
		if (eq == NULL) {
			dropped++;
			continue;
		}
		*eq = '\0';
		key = config_trim(text);
		value = config_trim(eq + 1);

		if (strcmp(key, "cpu") == 0) {
			ok = parse_choice(value, "804", "268", &s->fast_cpu);
		} else if (strcmp(key, "size") == 0) {
			ok = profile_size_parse(value, false, &s->width, &s->height);
		} else if (strcmp(key, "logging") == 0) {
			ok = parse_choice(value, "on", "off", &s->logging);
		} else if (strcmp(key, "passwords") == 0) {
			ok = parse_choice(value, "on", "off", &s->passwords);
		} else if (strcmp(key, "timeout_ms") == 0) {
			ok = parse_timeout(value, &s->timeout_ms);
		} else {
			ok = false;
		}
		if (!ok) {
			dropped++;
		}
	}
	fclose(file);

	if (skipped != NULL) {
		*skipped = dropped;
	}
	return true;
}

bool settings_save(const app_settings *s, const char *path)
{
	char text[192];
	int n = snprintf(text, sizeof(text),
		"# 3DS RDP settings.\ncpu=%s\nsize=%s\nlogging=%s\npasswords=%s\ntimeout_ms=%lu\n", s->fast_cpu ? "804" : "268",
		profile_size_text(s->width, s->height), s->logging ? "on" : "off", s->passwords ? "on" : "off",
		(unsigned long)s->timeout_ms);

	if (n < 0 || (size_t)n >= sizeof(text)) {
		return false;
	}
	return config_write_atomic(path, text, (size_t)n);
}
