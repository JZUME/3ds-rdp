#include <stdio.h>
#include <3ds.h>

#include "app_version.h"
#include "graphics/status.h"
#include "platform/platform.h"

void graphics_draw_status(void)
{
	platform_select_top();
	printf("\x1b[2;2H%s", APP_NAME);
	printf("\x1b[3;2Hversion %s", APP_VERSION);
	printf("\x1b[4;2H%s", APP_MILESTONE);
	printf("\x1b[6;2Htop screen  400 x 240");
	printf("\x1b[7;2Hmodel       %s", platform_is_new_3ds() ? "New 3DS" : "Old 3DS");
	printf("\x1b[9;2HDirect RDP client (NLA gate).");
	printf("\x1b[10;2HFreeRDP is not vendored yet.");

	platform_select_bottom();
	printf("\x1b[2;2H3DS RDP");
	printf("\x1b[4;2HPress START to exit.");
}
