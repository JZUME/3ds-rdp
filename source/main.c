#include "app_version.h"
#include "diag/diag.h"
#include "diag/net_harness.h"
#include "graphics/status.h"
#include "platform/net.h"
#include "platform/platform.h"

int main(int argc, char **argv)
{
	(void)argc;
	(void)argv;

	if (!platform_init()) {
		return 1;
	}

	graphics_draw_status();
	if (!diag_init()) {
		diag_logf("SD log unavailable; screen only");
	}
	net_init();
	net_harness_init();
	net_harness_draw();

	while (platform_running()) {
		platform_begin_frame();

		if (platform_keys_down() & KEY_START) {
			break;
		}

		net_harness_update(platform_keys_down(), platform_keys_held());

		platform_end_frame();
	}

	net_exit();
	diag_exit();
	platform_exit();
	return 0;
}
