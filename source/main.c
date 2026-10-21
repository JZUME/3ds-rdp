#include <stdio.h>
#include <sys/stat.h>

#include "app_version.h"
#include "diag/diag.h"
#include "diag/net_harness.h"
#include "graphics/status.h"
#include "platform/net.h"
#include "platform/platform.h"
#include "rdp/rdp.h"
#include "rdp/trust.h"
#include "ui/ui.h"

/* The Homebrew Launcher passes the .3dsx path; its size goes in the T05 record. */
static void log_binary(int argc, char **argv)
{
	struct stat st;

	if (argc > 0 && argv[0] != NULL && stat(argv[0], &st) == 0) {
		diag_logf("binary %s %ld bytes", argv[0], (long)st.st_size);
	}
}

int main(int argc, char **argv)
{
	if (!platform_init()) {
		return 1;
	}
	/* The CPU speed and whether to log to the SD card come first. */
	ui_settings_init();

	graphics_draw_status();
	if (!diag_init()) {
		diag_logf("SD log unavailable; screen only");
	}
	log_binary(argc, argv);
	net_init();
	net_harness_init();
	rdp_trust_init();
	ui_init();
	net_harness_draw();

	while (platform_running()) {
		u32 down;

		platform_begin_frame();
		down = platform_keys_down();

		/* During an RDP session START disconnects instead (T08). */
		if ((down & KEY_START) && !rdp_probe_active()) {
			break;
		}

		if (rdp_probe_active()) {
			if (!rdp_probe_update(down, platform_keys_held(), platform_keys_up())) {
				graphics_draw_status();
				net_harness_draw();
			}
		} else if (down & KEY_SELECT) {
			rdp_probe_start(ui_profile(), net_harness_timeout_ms());
		} else {
			net_harness_update(down, platform_keys_held());
		}

		ui_update(down, platform_keys_held());
		/* Connect on the Hosts tab (T13). */
		if (ui_connect_requested() && !rdp_probe_active()) {
			rdp_probe_start(ui_profile(), net_harness_timeout_ms());
		}
		diag_pump();
		platform_end_frame();
	}

	rdp_probe_shutdown();
	net_exit();
	diag_exit();
	platform_exit();
	return 0;
}
