#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <3ds.h>

#include "diag/diag.h"
#include "diag/net_harness.h"
#include "graphics/status.h"
#include "platform/net.h"
#include "platform/platform.h"
#include "rdp/rdp.h"
#include "ui/ui.h"

#define HOST_MAX 64

#define DEFAULT_PORT 3389
#define DEFAULT_TIMEOUT_MS 5000
#define DEFAULT_ATTEMPTS 10

#define TIMEOUT_MIN_MS 500
#define TIMEOUT_MAX_MS 30000
#define ATTEMPTS_MAX 100

typedef struct {
	/* Before T13 the target was kept here; now it is the selected profile, and these are only read once. */
	char legacy_host[HOST_MAX];
	u16 legacy_port;
	u32 timeout_ms;
	u32 attempts;
} harness_config;

typedef struct {
	u32 total;
	u32 done;
	u32 ok;
	u32 failed[NET_STAGE_COUNT];
	u32 connect_min_ms;
	u32 connect_max_ms;
	u64 connect_sum_ms;
	u64 start_ms;
	diag_mem mem_start;
} harness_run;

static harness_config s_config;
/* Session only: a blocking connect has no timeout of ours, so never persist it. */
static bool s_blocking;
static harness_run s_run;
static bool s_running;
static bool s_have_result;
static net_result s_last;

static u32 clamp_u32(u32 value, u32 min, u32 max)
{
	return value < min ? min : (value > max ? max : value);
}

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

	s_config.legacy_host[0] = '\0';
	s_config.legacy_port = DEFAULT_PORT;
	s_config.timeout_ms = DEFAULT_TIMEOUT_MS;
	s_config.attempts = DEFAULT_ATTEMPTS;

	file = fopen(NET_HARNESS_CONFIG_PATH, "r");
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
			snprintf(s_config.legacy_host, sizeof(s_config.legacy_host), "%s", value);
		} else if (strcmp(key, "port") == 0) {
			u32 port = strtoul(value, NULL, 10);
			if (port >= 1 && port <= 65535) {
				s_config.legacy_port = (u16)port;
			}
		} else if (strcmp(key, "timeout_ms") == 0) {
			s_config.timeout_ms = clamp_u32(strtoul(value, NULL, 10), TIMEOUT_MIN_MS, TIMEOUT_MAX_MS);
		} else if (strcmp(key, "attempts") == 0) {
			s_config.attempts = clamp_u32(strtoul(value, NULL, 10), 1, ATTEMPTS_MAX);
		}
	}

	fclose(file);
}

/* The target is the selected connection profile (T13). */
static const char *target_host(void)
{
	const profile *p = ui_profile();

	return p != NULL ? p->host : "";
}

static u16 target_port(void)
{
	const profile *p = ui_profile();

	return p != NULL ? p->port : DEFAULT_PORT;
}

void net_harness_init(void)
{
	load_config();
	diag_logf("probe timeout %lums %s", (unsigned long)s_config.timeout_ms, s_blocking ? "blocking" : "nonblocking");
}

void net_harness_legacy_target(const char **host, u16 *port)
{
	*host = s_config.legacy_host;
	*port = s_config.legacy_port;
}

void net_harness_draw(void)
{
	const profile *p = ui_profile();
	char line[64];

	platform_select_top();
	if (p != NULL) {
		snprintf(line, sizeof(line), "%u/%u  %.20s%s%.24s", (unsigned)(ui_profile_index() + 1),
			(unsigned)ui_profile_count(), p->user, p->user[0] ? " @ " : "", p->host);
	} else {
		snprintf(line, sizeof(line), "(none - Hosts tab, or press X)");
	}
	printf("\x1b[12;2Hprofile   %-38.38s", line);
	printf("\x1b[13;2Hhost      %-38.38s", p != NULL ? p->host : "-");
	printf("\x1b[14;2Hport      %-5u  size %-10s", target_port(), p != NULL ? profile_size_name(p) : "-");
	printf("\x1b[15;2Htimeout   %-5lu ms   attempts %-3lu", (unsigned long)s_config.timeout_ms,
		(unsigned long)s_config.attempts);
	printf("\x1b[16;2Hconnect   %-30s", s_blocking ? "BLOCKING - no timeout, may hang" : "non-blocking");

	if (s_have_result && s_last.ok) {
		printf("\x1b[18;2Hlast      %-36.36s", "");
		printf("\x1b[18;12HOK  connect %lu ms, total %lu ms", (unsigned long)s_last.connect_ms,
			(unsigned long)s_last.total_ms);
	} else if (s_have_result) {
		char text[40];
		snprintf(text, sizeof(text), "%s: %s", net_stage_name(s_last.failed_stage), net_error_text(&s_last));
		printf("\x1b[18;2Hlast      FAIL %-31.31s", text);
	} else {
		printf("\x1b[18;2Hlast      %-36.36s", "-");
	}

	if (s_run.total > 0) {
		printf("\x1b[19;2Hrun       %lu/%lu  ok %lu  fail %lu%s      ", (unsigned long)s_run.done,
			(unsigned long)s_run.total, (unsigned long)s_run.ok, (unsigned long)(s_run.done - s_run.ok),
			s_running ? "  (B stops)" : "");
	}

	printf("\x1b[17;2Hstatus    %-36.36s", !net_ready() ? "sockets unavailable" : (s_running ? "running" : "idle"));

	printf("\x1b[21;2HTCP probe: A once  R run x%-3lu  B stop  L mode", (unsigned long)s_config.attempts);
	printf("\x1b[22;2HX edit host      Y edit port  </> profile");
	printf("\x1b[23;2HSELECT connect (RDP)%-12s START exit", rdp_probe_available() ? "" : " (not built)");
	if (platform_is_new_3ds()) {
		printf("\x1b[24;2H^/v CPU speed");
	}
	printf("\x1b[25;2Hlog  %s", DIAG_LOG_PATH);
}

static void start_run(u32 attempts)
{
	if (target_host()[0] == '\0') {
		diag_logf("set a host first (Hosts tab or X)");
		return;
	}

	memset(&s_run, 0, sizeof(s_run));
	s_run.total = attempts;
	s_run.connect_min_ms = UINT32_MAX;
	s_run.start_ms = diag_now_ms();
	diag_mem_sample(&s_run.mem_start);
	s_running = true;

	diag_logf("run: %lu x %s:%u timeout %lums %s", (unsigned long)attempts, target_host(), target_port(),
		(unsigned long)s_config.timeout_ms, s_blocking ? "blocking" : "nonblocking");
}

static void finish_run(bool cancelled)
{
	diag_mem mem;
	u32 avg = 0;
	char failures[64] = "";
	size_t used = 0;
	int stage;

	s_running = false;
	diag_mem_sample(&mem);

	if (s_run.ok > 0) {
		avg = (u32)(s_run.connect_sum_ms / s_run.ok);
	}

	for (stage = 0; stage < NET_STAGE_COUNT; stage++) {
		if (s_run.failed[stage] > 0 && used < sizeof(failures)) {
			used += snprintf(failures + used, sizeof(failures) - used, " %s=%lu", net_stage_name(stage),
				(unsigned long)s_run.failed[stage]);
		}
	}

	diag_logf("run %s: %lu/%lu ok%s%s", cancelled ? "stopped" : "done", (unsigned long)s_run.ok,
		(unsigned long)s_run.done, failures[0] ? ", failed" : "", failures);
	if (s_run.ok > 0) {
		diag_logf("connect min/avg/max %lu/%lu/%lu ms", (unsigned long)s_run.connect_min_ms,
			(unsigned long)avg, (unsigned long)s_run.connect_max_ms);
	}
	diag_logf("run time %lu ms, heap %luK -> %luK, peak %luK",
		(unsigned long)(diag_now_ms() - s_run.start_ms), s_run.mem_start.heap_used / 1024,
		mem.heap_used / 1024, mem.heap_peak / 1024);
}

/* Live countdown during a connect; B (held) cancels it. */
static bool connect_wait(u32 elapsed_ms, u32 timeout_ms)
{
	hidScanInput();
	if (hidKeysHeld() & KEY_B) {
		return false;
	}

	platform_select_top();
	printf("\x1b[17;2Hstatus    connecting %2lu.%lu / %lu s  (B cancels)    ", (unsigned long)(elapsed_ms / 1000),
		(unsigned long)(elapsed_ms % 1000 / 100), (unsigned long)(timeout_ms / 1000));
	platform_flush_screen();
	return true;
}

static void run_one(void)
{
	diag_logf("#%lu %s:%u", (unsigned long)(s_run.done + 1), target_host(), target_port());

	platform_select_top();
	printf("\x1b[17;2Hstatus    %-36.36s", s_blocking ? "connecting (blocking, no cancel)" : "connecting");
	platform_flush_screen();

	net_tcp_probe(target_host(), target_port(), s_config.timeout_ms, s_blocking, connect_wait, &s_last);
	s_have_result = true;
	s_run.done++;

	if (s_last.ok) {
		s_run.ok++;
		s_run.connect_sum_ms += s_last.connect_ms;
		if (s_last.connect_ms < s_run.connect_min_ms) {
			s_run.connect_min_ms = s_last.connect_ms;
		}
		if (s_last.connect_ms > s_run.connect_max_ms) {
			s_run.connect_max_ms = s_last.connect_ms;
		}
	} else if (s_last.failed_stage < NET_STAGE_COUNT) {
		s_run.failed[s_last.failed_stage]++;
	}

	diag_logf("#%lu %s in %lu ms", (unsigned long)s_run.done, s_last.ok ? "ok" : "FAIL",
		(unsigned long)s_last.total_ms);

	if (!s_last.ok && s_last.error == ECANCELED) {
		finish_run(true);
	} else if (s_run.done >= s_run.total) {
		finish_run(false);
	}
}

u32 net_harness_timeout_ms(void)
{
	return s_config.timeout_ms;
}

void net_harness_update(u32 keys_down, u32 keys_held)
{
	if (s_running) {
		/* Held as well as pressed: a press during a blocking probe is otherwise missed. */
		if ((keys_down | keys_held) & KEY_B) {
			finish_run(true);
		} else {
			run_one();
		}
		net_harness_draw();
		return;
	}

	if (keys_down & KEY_A) {
		start_run(1);
	} else if (keys_down & KEY_R) {
		start_run(s_config.attempts);
	} else if (keys_down & KEY_X) {
		ui_profile_edit_host();
	} else if (keys_down & KEY_Y) {
		ui_profile_edit_port();
	} else if (keys_down & KEY_L) {
		s_blocking = !s_blocking;
		diag_logf("connect mode %s (this session only)", s_blocking ? "blocking" : "nonblocking");
	} else if (keys_down & (KEY_DLEFT | KEY_DRIGHT)) {
		ui_profile_step((keys_down & KEY_DRIGHT) ? 1 : -1);
	} else if ((keys_down & (KEY_DUP | KEY_DDOWN)) && platform_is_new_3ds()) {
		/* 268 MHz without the L2 cache approximates an Old 3DS's CPU (T08). */
		platform_set_fast_cpu(!platform_fast_cpu());
		diag_logf("cpu %s", platform_cpu_name());
		graphics_draw_status();
	} else {
		return;
	}

	net_harness_draw();
}
