/*
 * RDP connection probe (T05): one FreeRDP connection to the T02 harness's
 * host and port, drawn on the top screen while it runs. Stages, the
 * certificate prompt and a summary with heap figures go to diag.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <3ds.h>

#include "diag/diag.h"
#include "platform/platform.h"
#include "rdp/rdp.h"

/* Top-screen rows owned by the probe while it is active (the harness's area). */
#define ROW_FIRST 12
#define ROW_LAST 28
#define COLS 48

static bool s_active;
static bool s_reported;
static rdp_target s_target;
static diag_mem s_mem_start;
static u32 s_heap_peak;
static u32 s_global_peak_start;

bool rdp_probe_available(void)
{
	return true;
}

const char *rdp_probe_backend(void)
{
	return rdp_backend_version();
}

bool rdp_probe_active(void)
{
	return s_active;
}

static void row(int y, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

static void row(int y, const char *fmt, ...)
{
	char text[COLS + 1];
	va_list args;

	va_start(args, fmt);
	vsnprintf(text, sizeof(text), fmt, args);
	va_end(args);
	printf("\x1b[%d;2H%-*s", y, COLS, text);
}

static void clear_rows(int from, int to)
{
	for (int y = from; y <= to; y++) {
		row(y, "%s", "");
	}
}

/* Print a long value over several rows, after a 7-column label. */
static int wrap(int y, int last, const char *label, const char *text)
{
	const int n = COLS - 7;
	size_t len = strlen(text);
	size_t at = 0;

	do {
		row(y++, "%-7s%.*s", at == 0 ? label : "", n, text + at);
		at += (size_t)n;
	} while (at < len && y <= last);
	return y;
}

/* A colon-separated SHA-256 fingerprint is 95 characters: two rows of 16 bytes. */
static int fingerprint(int y, int last, const char *label, const char *text)
{
	size_t len = strlen(text);

	row(y++, "%s", label);
	for (size_t at = 0; at < len && y <= last; at += COLS) {
		row(y++, "%.*s", COLS, text + at);
	}
	return y;
}

static void draw_cert(const rdp_status *st)
{
	const rdp_cert_info *cert = &st->cert;
	int y = ROW_FIRST + 2;

	row(y++, "SERVER CERTIFICATE: %s%s", cert->changed ? "CHANGED since last time" : "not trusted",
		cert->mismatch ? ", name mismatch" : "");
	row(y++, "host   %s:%u", cert->host, cert->port);
	row(y++, "cn     %s", cert->common_name);
	y = wrap(y, ROW_FIRST + 7, "issuer", cert->issuer);
	y = fingerprint(y, ROW_LAST - 3, "sha256 fingerprint", cert->fingerprint);
	if (cert->changed) {
		y = fingerprint(y, ROW_LAST - 3, "previous fingerprint", cert->old_fingerprint);
	}
	clear_rows(y, ROW_LAST - 3);
	row(ROW_LAST - 2, "Check the fingerprint on the host first.");
	row(ROW_LAST - 1, "A accept for this connection only");
	row(ROW_LAST, "B reject");
}

static void draw_stages(const rdp_status *st)
{
	int y = ROW_FIRST + 2;
	diag_mem mem;

	for (int stage = 0; stage < RDP_STAGE_COUNT; stage++) {
		const char *state;

		if (stage > (int)st->stage) {
			state = "-";
		} else if (stage < (int)st->stage || st->stage_ok[stage]) {
			state = "ok";
		} else if (st->running) {
			state = "...";
		} else {
			state = "FAIL";
		}
		if (stage <= (int)st->stage) {
			row(y++, "  %-8s %-5s %6lu ms", rdp_stage_name(stage), state, (unsigned long)st->stage_ms[stage]);
		} else {
			row(y++, "  %-8s %-5s", rdp_stage_name(stage), state);
		}
	}

	diag_mem_sample(&mem);
	row(y++, "state  %s", st->state[0] ? st->state : "-");
	row(y++, "heap   %luK, peak %luK (start %luK)", (unsigned long)(mem.heap_used / 1024),
		(unsigned long)(s_heap_peak / 1024), (unsigned long)(s_mem_start.heap_used / 1024));
	row(y++, "time   %lu ms", (unsigned long)st->elapsed_ms);
	if (st->finished) {
		row(y++, "result %s", st->connected ? "connected" : st->error_name);
	} else {
		row(y++, "%s", "");
	}
	row(y++, "%s", st->note);
	clear_rows(y, ROW_LAST - 1);
	row(ROW_LAST, "%s", st->finished ? "A/B close" : "B abort");
}

static void draw(const rdp_status *st)
{
	platform_select_top();
	row(ROW_FIRST, "RDP probe  %s:%u", s_target.host, s_target.port);
	row(ROW_FIRST + 1, "%s", rdp_backend_version());
	if (st->cert_pending) {
		draw_cert(st);
	} else {
		draw_stages(st);
	}
	platform_flush_screen();
}

static void sample_heap(void)
{
	diag_mem mem;

	diag_mem_sample(&mem);
	if (mem.heap_used > s_heap_peak) {
		s_heap_peak = mem.heap_used;
	}
	/* diag samples on every stage line too; a new session peak happened during the probe. */
	if (mem.heap_peak > s_global_peak_start && mem.heap_peak > s_heap_peak) {
		s_heap_peak = mem.heap_peak;
	}
}

/* One summary for the log: what the issue asks T05 to record. */
static void report(const rdp_status *st)
{
	diag_mem mem;
	rdp_stage failed = st->stage;
	bool ok = st->connected && st->error == 0;

	sample_heap();
	diag_mem_sample(&mem);
	diag_logf("rdp result: %s, furthest stage %s%s%s", ok ? "connected" : "FAIL", rdp_stage_name(failed),
		ok ? "" : ", failed there: ", ok ? "" : (st->note[0] ? st->note : st->error_name));
	diag_logf("rdp error 0x%08lX %s", (unsigned long)st->error, st->error_name);
	for (int stage = 0; stage <= (int)st->stage && stage < RDP_STAGE_COUNT; stage++) {
		diag_logf("rdp   %-8s %-4s %lu ms", rdp_stage_name(stage),
			(stage < (int)st->stage || st->stage_ok[stage]) ? "ok" : "FAIL", (unsigned long)st->stage_ms[stage]);
	}
	diag_logf("rdp time %lu ms, heap start %luK peak %luK (sampled) end %luK, arena %luK",
		(unsigned long)st->elapsed_ms, (unsigned long)(s_mem_start.heap_used / 1024),
		(unsigned long)(s_heap_peak / 1024), (unsigned long)(mem.heap_used / 1024),
		(unsigned long)(mem.heap_arena / 1024));
}

void rdp_probe_start(const char *host, u16 port, u32 timeout_ms)
{
	rdp_status st;

	if (s_active) {
		return;
	}
	if (host == NULL || host[0] == '\0') {
		diag_logf("set a host first (X)");
		return;
	}

	memset(&s_target, 0, sizeof(s_target));
	snprintf(s_target.host, sizeof(s_target.host), "%s", host);
	s_target.port = port;
	s_target.timeout_ms = timeout_ms;

	diag_mem_sample(&s_mem_start);
	s_heap_peak = s_mem_start.heap_used;
	s_global_peak_start = s_mem_start.heap_peak;
	s_reported = false;
	s_active = true;

	platform_select_top();
	clear_rows(ROW_FIRST, ROW_LAST);
	diag_logf("rdp probe %s:%u", s_target.host, s_target.port);

	rdp_start(&s_target);
	rdp_get_status(&st);
	draw(&st);
}

bool rdp_probe_update(u32 keys_down)
{
	rdp_status st;

	if (!s_active) {
		return false;
	}

	sample_heap();
	rdp_get_status(&st);

	if (st.cert_pending) {
		if (keys_down & KEY_A) {
			rdp_decide_certificate(RDP_CERT_ACCEPT_ONCE);
		} else if (keys_down & KEY_B) {
			rdp_decide_certificate(RDP_CERT_REJECT);
		}
	} else if (st.finished) {
		if (!s_reported) {
			report(&st);
			s_reported = true;
		}
		if (keys_down & (KEY_A | KEY_B)) {
			diag_mem mem;

			rdp_finish();
			diag_mem_sample(&mem);
			diag_logf("rdp context freed, heap %luK (start %luK)", (unsigned long)(mem.heap_used / 1024),
				(unsigned long)(s_mem_start.heap_used / 1024));
			s_active = false;
			platform_select_top();
			clear_rows(ROW_FIRST, ROW_LAST);
			return false;
		}
	} else if (keys_down & KEY_B) {
		rdp_abort();
	}

	draw(&st);
	return true;
}

void rdp_probe_shutdown(void)
{
	rdp_status st;

	if (!s_active) {
		return;
	}

	rdp_abort();
	rdp_finish();
	rdp_get_status(&st);
	if (!s_reported) {
		report(&st);
	}
	diag_pump();
	s_active = false;
}
