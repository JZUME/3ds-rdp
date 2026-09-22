#include "app_version.h"
#include "graphics/status.h"
#include "platform/platform.h"

int main(int argc, char **argv)
{
	(void)argc;
	(void)argv;

	if (!platform_init()) {
		return 1;
	}

	graphics_draw_status();

	while (platform_running()) {
		platform_begin_frame();

		if (platform_keys_down() & KEY_START) {
			break;
		}

		platform_end_frame();
	}

	platform_exit();
	return 0;
}
