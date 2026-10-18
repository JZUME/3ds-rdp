#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <3ds.h>

#include <winpr/n3ds.h>

#include "app_version.h"
#include "diag/diag.h"
#include "platform/net.h"
#include "platform/platform.h"
#include "winpr_tests.h"

#define CONFIG_PATH DIAG_DIR "/winpr-test.cfg"
#define DEFAULT_ECHO_PORT 3390
#define REPEAT_ROUNDS 20

/*
 * Heap may grow by this much between the second and last round before the
 * repeat run is reported as growing. Round 1 is a warm-up: WinPR, WLog and
 * OpenSSL allocate their global state on first use.
 */
#define HEAP_GROWTH_LIMIT (16 * 1024)

static const u32 s_slices[] = { 1, 5, 10, 20, 50 };

static winpr_test_endpoint s_endpoint;
static size_t s_slice_index = 2;

static char *trim(char *text)
{
	char *end;

	while (isspace((unsigned char)*text)) {
		text++;
	}

	end = text + strlen(text);
	while (end > text && isspace((unsigned char)end[-1])) {
		*--end = '\0';
	}

	return text;
}

static void load_config(void)
{
	char line[128];
	FILE *file;

	s_endpoint.host[0] = '\0';
	s_endpoint.port = DEFAULT_ECHO_PORT;

	file = fopen(CONFIG_PATH, "r");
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
		key = trim(line);
		value = trim(eq + 1);

		if (strcmp(key, "host") == 0) {
			snprintf(s_endpoint.host, sizeof(s_endpoint.host), "%s", value);
		} else if (strcmp(key, "port") == 0) {
			u32 port = strtoul(value, NULL, 10);
			if (port >= 1 && port <= 65535) {
				s_endpoint.port = (u16)port;
			}
		}
	}

	fclose(file);
}

static void save_config(void)
{
	FILE *file = fopen(CONFIG_PATH, "w");

	if (file == NULL) {
		diag_logf("could not save %s", CONFIG_PATH);
		return;
	}

	fprintf(file, "# 3DS RDP WinPR test: echo endpoint (scripts/tcp-endpoint.py --echo).\n");
	fprintf(file, "host=%s\n", s_endpoint.host);
	fprintf(file, "port=%u\n", s_endpoint.port);
	fclose(file);
}

static void edit_host(void)
{
	SwkbdState kbd;
	char buf[WINPR_TEST_HOST_MAX];

	swkbdInit(&kbd, SWKBD_TYPE_WESTERN, 2, WINPR_TEST_HOST_MAX - 1);
	swkbdSetHintText(&kbd, "Echo endpoint host or IPv4 address");
	swkbdSetInitialText(&kbd, s_endpoint.host);
	swkbdSetValidation(&kbd, SWKBD_NOTBLANK_NOTEMPTY, 0, 0);

	if (swkbdInputText(&kbd, buf, sizeof(buf)) == SWKBD_BUTTON_CONFIRM) {
		snprintf(s_endpoint.host, sizeof(s_endpoint.host), "%s", trim(buf));
		save_config();
		diag_logf("echo host set to %s:%u", s_endpoint.host, s_endpoint.port);
	}
}

static void draw(const char *status)
{
	platform_select_top();
	printf("\x1b[2J");
	printf("\x1b[2;2H%s %s", APP_NAME, APP_VERSION);
	printf("\x1b[3;2H%s", APP_MILESTONE);
	printf("\x1b[5;2Hmodel  %s", platform_is_new_3ds() ? "New 3DS" : "Old 3DS");
	printf("\x1b[6;2Hecho   %s:%u", s_endpoint.host[0] ? s_endpoint.host : "(none)", s_endpoint.port);
	printf("\x1b[7;2Hslice  %lu ms", (unsigned long)winpr_n3ds_get_poll_slice());
	printf("\x1b[9;2HA  run all tests once");
	printf("\x1b[10;2HR  run %d rounds (leak check)", REPEAT_ROUNDS);
	printf("\x1b[11;2HX  set echo host");
	printf("\x1b[12;2HY  change poll slice");
	printf("\x1b[13;2HSTART  exit");
	printf("\x1b[15;2H%-46s", status);
	printf("\x1b[17;2HLog: %s", DIAG_LOG_PATH);
}

typedef struct {
	u32 heap;
	size_t fds;
} round_sample;

static round_sample run_round(unsigned round, winpr_test_totals *all)
{
	winpr_test_totals totals = { 0, 0, 0 };
	round_sample sample;
	diag_mem mem;

	diag_logf("--- round %u ---", round);
	winpr_tests_run(&s_endpoint, &totals);

	diag_mem_sample(&mem);
	sample.heap = mem.heap_used;
	sample.fds = winpr_n3ds_fd_count();
	diag_logf("round %u: %u ok %u FAIL %u skip, heap %luK, winpr fds %u (peak %u)", round, totals.passed,
		totals.failed, totals.skipped, (unsigned long)(mem.heap_used / 1024), (unsigned)sample.fds,
		(unsigned)winpr_n3ds_fd_peak());

	all->passed += totals.passed;
	all->failed += totals.failed;
	all->skipped += totals.skipped;
	return sample;
}

static void run_rounds(unsigned rounds)
{
	winpr_test_totals all = { 0, 0, 0 };
	round_sample first = { 0, 0 };
	round_sample second = { 0, 0 };
	round_sample last = { 0, 0 };
	bool fds_leaked = false;
	char status[64];

	for (unsigned round = 1; round <= rounds; round++) {
		snprintf(status, sizeof(status), "running round %u/%u ...", round, rounds);
		draw(status);
		platform_flush_screen();

		last = run_round(round, &all);
		fds_leaked = fds_leaked || last.fds != 0;
		if (round == 1) {
			first = last;
		}
		if (round == 2) {
			second = last;
		}
	}

	if (rounds >= 3) {
		s32 growth = (s32)last.heap - (s32)second.heap;
		bool heap_ok = growth <= HEAP_GROWTH_LIMIT;
		diag_stage("repeat", heap_ok && !fds_leaked, 0,
			"%u rounds: heap r1 %luK r2 %luK last %luK (%+ld B), fds left %s", rounds,
			(unsigned long)(first.heap / 1024), (unsigned long)(second.heap / 1024),
			(unsigned long)(last.heap / 1024), (long)growth, fds_leaked ? "YES" : "none");
	}

	snprintf(status, sizeof(status), "done: %u ok, %u FAIL, %u skipped", all.passed, all.failed, all.skipped);
	diag_logf("%s", status);
	draw(status);
}

int main(int argc, char **argv)
{
	(void)argc;
	(void)argv;

	if (!platform_init()) {
		return 1;
	}

	if (!diag_init()) {
		diag_logf("SD log unavailable; screen only");
	}
	net_init();
	load_config();
	winpr_n3ds_set_poll_slice(s_slices[s_slice_index]);
	winpr_tests_init();
	draw("ready");

	while (platform_running()) {
		u32 down;

		platform_begin_frame();
		down = platform_keys_down();

		if (down & KEY_START) {
			break;
		}
		if (down & KEY_A) {
			run_rounds(1);
		} else if (down & KEY_R) {
			run_rounds(REPEAT_ROUNDS);
		} else if (down & KEY_X) {
			edit_host();
			draw("ready");
		} else if (down & KEY_Y) {
			s_slice_index = (s_slice_index + 1) % (sizeof(s_slices) / sizeof(s_slices[0]));
			winpr_n3ds_set_poll_slice(s_slices[s_slice_index]);
			diag_logf("poll slice %lu ms", (unsigned long)s_slices[s_slice_index]);
			draw("ready");
		}

		platform_end_frame();
	}

	winpr_tests_exit();
	net_exit();
	diag_exit();
	platform_exit();
	return 0;
}
