/*
 * The top screen while choosing a host, below the status header: the
 * selected profile and the buttons that work here.
 *
 *   X   edit the selected profile's host (with none yet, add one)
 *   Y   edit its port
 *   Up / Down   select the previous or next profile
 *
 * SELECT connects (main.c).
 */
#include <stdio.h>
#include <3ds.h>

#include "config/profiles.h"
#include "platform/net.h"
#include "platform/platform.h"
#include "rdp/rdp.h"
#include "ui/ui.h"

/* Rows the status header leaves free, and the width printed in them. */
#define ROW_FIRST 12
#define ROW_LAST 25
#define COLS 48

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
	snprintf(line, sizeof(line), "timeout   %lu ms", (unsigned long)ui_connect_timeout_ms());
	row(ROW_FIRST + 3, line);
	if (!net_ready()) {
		row(ROW_FIRST + 5, "sockets unavailable");
	}

	snprintf(line, sizeof(line), "SELECT connect%s   START exit", rdp_session_available() ? "" : " (not built)");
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
