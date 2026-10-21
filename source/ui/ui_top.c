/*
 * The top screen while choosing a host, below the status header: the
 * selected profile and the buttons that work here.
 *
 *   X   edit the selected profile's host (with none yet, add one)
 *   Y   edit its port
 *   Up / Down   select the previous or next profile
 *
 * SELECT connects (main.c). The connect timeout comes from TOP_CONFIG_PATH,
 * the T02 harness's old file.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <3ds.h>

#include "config/config_file.h"
#include "config/profiles.h"
#include "diag/diag.h"
#include "platform/net.h"
#include "platform/platform.h"
#include "rdp/rdp.h"
#include "ui/ui.h"
#include "ui_top.h"

#define DEFAULT_TIMEOUT_MS 5000
#define TIMEOUT_MIN_MS 500
#define TIMEOUT_MAX_MS 30000

/* Rows the status header leaves free, and the width printed in them. */
#define ROW_FIRST 12
#define ROW_LAST 25
#define COLS 48

static u32 s_timeout_ms = DEFAULT_TIMEOUT_MS;
static char s_legacy_host[PROFILE_HOST_MAX];
static u16 s_legacy_port = PROFILE_DEFAULT_PORT;

void top_init(void)
{
	char line[128];
	FILE *file = fopen(TOP_CONFIG_PATH, "r");

	if (file == NULL) {
		return;
	}
	while (fgets(line, sizeof(line), file) != NULL) {
		char *eq = strchr(line, '=');
		char *key;
		char *value;

		if (line[0] == '#' || eq == NULL) {
			continue;
		}
		*eq = '\0';
		key = config_trim(line);
		value = config_trim(eq + 1);

		if (strcmp(key, "host") == 0) {
			snprintf(s_legacy_host, sizeof(s_legacy_host), "%s", value);
		} else if (strcmp(key, "port") == 0) {
			unsigned long port = strtoul(value, NULL, 10);

			if (port >= 1 && port <= 65535) {
				s_legacy_port = (u16)port;
			}
		} else if (strcmp(key, "timeout_ms") == 0) {
			unsigned long ms = strtoul(value, NULL, 10);

			s_timeout_ms = ms < TIMEOUT_MIN_MS ? TIMEOUT_MIN_MS : (ms > TIMEOUT_MAX_MS ? TIMEOUT_MAX_MS : (u32)ms);
		}
	}
	fclose(file);
	diag_logf("connect timeout %lums", (unsigned long)s_timeout_ms);
}

void top_legacy_target(const char **host, u16 *port)
{
	*host = s_legacy_host;
	*port = s_legacy_port;
}

/* --- Public (ui/ui.h) -------------------------------------------------------- */

u32 ui_connect_timeout_ms(void)
{
	return s_timeout_ms;
}

static void row(int y, const char *text)
{
	printf("\x1b[%d;2H%-*.*s", y, COLS, COLS, text);
}

void ui_top_draw(void)
{
	const profile *p = ui_profile();
	char line[COLS + 1];

	platform_select_top();
	for (int y = ROW_FIRST; y <= ROW_LAST; y++) {
		row(y, "");
	}

	if (p != NULL) {
		snprintf(line, sizeof(line), "profile   %u/%u  %.20s%s%.16s", (unsigned)(ui_profile_index() + 1),
			(unsigned)ui_profile_count(), p->user, p->user[0] ? " @ " : "", p->host);
		row(ROW_FIRST, line);
		snprintf(line, sizeof(line), "host      %s", p->host);
		row(ROW_FIRST + 1, line);
		snprintf(line, sizeof(line), "port      %-5u  size %s", p->port, ui_profile_size_name(p));
		row(ROW_FIRST + 2, line);
	} else {
		row(ROW_FIRST, "profile   (none - Hosts tab, or press X)");
	}
	snprintf(line, sizeof(line), "timeout   %lu ms", (unsigned long)s_timeout_ms);
	row(ROW_FIRST + 3, line);
	if (!net_ready()) {
		row(ROW_FIRST + 5, "sockets unavailable");
	}

	snprintf(line, sizeof(line), "SELECT connect%s   START exit", rdp_probe_available() ? "" : " (not built)");
	row(ROW_LAST - 3, line);
	row(ROW_LAST - 2, "X edit host   Y edit port   \x18/\x19 profile");
	row(ROW_LAST - 1, "CPU, logging, help: Settings tab");
}

void ui_top_update(u32 keys_down)
{
	if (keys_down & KEY_X) {
		ui_profile_edit_host();
	} else if (keys_down & KEY_Y) {
		ui_profile_edit_port();
	} else if (keys_down & (KEY_DUP | KEY_DDOWN)) {
		/* Down to the next profile, as the Hosts tab lists them. */
		ui_profile_step((keys_down & KEY_DDOWN) ? 1 : -1);
	} else {
		return;
	}
	ui_top_draw();
}
