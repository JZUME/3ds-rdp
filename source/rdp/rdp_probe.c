/*
 * RDP connection probe (T05 to T10): one FreeRDP connection to the
 * T02 harness's host and port, drawn on the top screen while it runs. It
 * asks for a user name and password first, then shows the stages and the
 * certificate prompt. Once the session paints, the top screen shows the
 * remote desktop and the buttons drive its pointer and keyboard
 * (rdp_view.c); SELECT switches to the status screen with the negotiated
 * graphics and the updates received. START (or B on the status screen)
 * disconnects. On the desktop Y switches between fit and one to one zoom
 * (T10); on the status screen Y saves a snapshot of the surface and X
 * chooses how the desktop is drawn (T09). A summary with timings and heap
 * figures goes to diag; the password never does.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <3ds.h>

#include "diag/diag.h"
#include "graphics/status.h"
#include "platform/platform.h"
#include "rdp/rdp.h"
#include "rdp_view.h"
#include "ui/ui.h"

/* Top-screen rows owned by the probe while it is active (the harness's area). */
#define ROW_FIRST 12
#define ROW_LAST 28
#define COLS 48

static bool s_active;
static bool s_reported;
/* The desktop was shown once by itself; after that only SELECT switches. */
static bool s_view_started;
static rdp_target s_target;
static diag_mem s_mem_start;
static u32 s_heap_peak;
static u32 s_global_peak_start;
/* Pre-fills the next prompt. Kept in memory only, never saved. */
static char s_last_user[RDP_USER_MAX];

/*
 * Desktop sizes to ask the host for, smallest first: the top screen, then
 * larger ones with the same 5:3 shape, which the client scales down to fill
 * it (T08): 1.5, 2, 2.5 and 3 desktop pixels to a screen pixel. Not saved.
 */
static const struct {
	u16 width;
	u16 height;
	const char *name;
} s_sizes[] = {
	{ 400, 240, "400x240" },
	{ 600, 360, "600x360" },
	{ 800, 480, "800x480" },
	{ 1000, 600, "1000x600" },
	{ 1200, 720, "1200x720" },
};
static size_t s_size;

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

void rdp_probe_cycle_size(int step)
{
	const size_t count = sizeof(s_sizes) / sizeof(s_sizes[0]);

	s_size = (s_size + count + (step < 0 ? count - 1 : 1)) % count;
	diag_logf("rdp desktop size %s", s_sizes[s_size].name);
}

const char *rdp_probe_size_name(void)
{
	return s_sizes[s_size].name;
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

	row(y++, "SERVER CERTIFICATE: not trusted%s", cert->mismatch ? ", name mismatch" : "");
	row(y++, "host   %s:%u", cert->host, cert->port);
	row(y++, "cn     %s", cert->common_name);
	y = wrap(y, ROW_FIRST + 7, "issuer", cert->issuer);
	y = fingerprint(y, ROW_LAST - 3, "sha256 fingerprint", cert->fingerprint);
	clear_rows(y, ROW_LAST - 3);
	row(ROW_LAST - 2, "Check the fingerprint on the host first.");
	row(ROW_LAST - 1, "A accept until exit (not saved)");
	row(ROW_LAST, "B reject");
}

static void draw_stages(const rdp_status *st)
{
	const rdp_graphics *gfx = &st->graphics;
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
	row(y++, "cert   %s", st->cert_result[0] ? st->cert_result : "-");
	row(y++, "sec    %s", st->security[0] ? st->security : "-");
	/* Once the host has sent its Demand Active, the negotiated graphics replace the state. */
	if (gfx->width != 0) {
		row(y++, "gfx    %ux%u %ubpp %s, asked %ux%u", gfx->width, gfx->height, gfx->color_depth,
			gfx->classic ? "classic" : "NOT classic", s_target.width, s_target.height);
	} else {
		row(y++, "state  %s", st->state[0] ? st->state : "-");
	}
	row(y++, "heap   %luK, peak %luK (start %luK)", (unsigned long)(mem.heap_used / 1024),
		(unsigned long)(s_heap_peak / 1024), (unsigned long)(s_mem_start.heap_used / 1024));
	row(y++, "time   %lu ms", (unsigned long)st->elapsed_ms);
	if (st->finished) {
		row(y++, "result %s", st->connected ? (st->user_disconnect ? "connected, disconnected" : st->error_name)
						    : st->error_name);
	} else if (st->connected && gfx->frames > 0) {
		row(y++, "result ACTIVE in %lu ms, 1st update +%lu ms", (unsigned long)st->connect_ms,
			(unsigned long)gfx->first_frame_ms);
	} else if (st->connected) {
		row(y++, "result SESSION ACTIVE in %lu ms, no update yet", (unsigned long)st->connect_ms);
	} else {
		row(y++, "%s", "");
	}
	if (st->note[0] != '\0' || gfx->width == 0) {
		row(y++, "%s", st->note);
	} else {
		row(y++, "%s", gfx->snapshot_pending ? "writing snapshot..." : gfx->snapshot_note);
	}
	if (gfx->width != 0) {
		u32 errors = gfx->rects_clipped + gfx->surface_bits + gfx->pointer_errors;

		row(y++, "upd    %lu, bmp %lu, ord %lu, ptr %lu%s", (unsigned long)gfx->frames,
			(unsigned long)gfx->bitmap_updates, (unsigned long)gfx->orders, (unsigned long)gfx->pointer_shapes,
			errors ? " ERR" : "");
	}
	clear_rows(y, ROW_LAST - 1);
	if (st->finished || !gfx->active) {
		row(ROW_LAST, "%s", st->finished ? "A/B close" : (st->connected ? "B disconnect" : "B abort"));
	} else {
		row(ROW_LAST, "B end  Y snap  SELECT desktop  X render %s", rdp_view_render_name(rdp_view_render()));
	}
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
	const rdp_graphics *gfx = &st->graphics;
	diag_mem mem;
	rdp_stage failed = st->stage;
	/* A session the user ended ends with ERRCONNECT_CONNECT_CANCELLED, which is still a success. */
	bool ok = st->connected && (st->error == 0 || st->user_disconnect);

	sample_heap();
	diag_mem_sample(&mem);
	diag_logf("rdp result: %s, furthest stage %s%s%s", ok ? "connected" : "FAIL", rdp_stage_name(failed),
		ok ? "" : ", failed there: ", ok ? "" : (st->note[0] ? st->note : st->error_name));
	diag_logf("rdp error 0x%08lX %s", (unsigned long)st->error, st->error_name);
	diag_logf("rdp cert %s; security %s", st->cert_result[0] ? st->cert_result : "-",
		st->security[0] ? st->security : "-");
	for (int stage = 0; stage <= (int)st->stage && stage < RDP_STAGE_COUNT; stage++) {
		diag_logf("rdp   %-8s %-4s %lu ms", rdp_stage_name(stage),
			(stage < (int)st->stage || st->stage_ok[stage]) ? "ok" : "FAIL", (unsigned long)st->stage_ms[stage]);
	}
	if (st->connected) {
		diag_logf("rdp connect %lu ms without user waits; session ended %s", (unsigned long)st->connect_ms,
			st->user_disconnect ? "by user (clean disconnect)" : "by server or error");
	}
	if (gfx->width != 0) {
		diag_logf("rdp desktop asked %ux%u, negotiated %ux%u %u bpp, %s; shown %ux%u at %u,%u%s",
			s_target.width, s_target.height, gfx->width, gfx->height, gfx->color_depth,
			gfx->classic ? "classic bitmap updates and orders" : "NOT classic", gfx->layout.width,
			gfx->layout.height, gfx->layout.x, gfx->layout.y,
			rdp_layout_cropped(&gfx->layout) ? " (1:1, panned)" : "");
		if (gfx->frames > 0) {
			diag_logf("rdp first update %lu ms after activation, %lu ms from start without user waits; %lu updates",
				(unsigned long)gfx->first_frame_ms, (unsigned long)(st->connect_ms + gfx->first_frame_ms),
				(unsigned long)gfx->frames);
		} else {
			diag_logf("rdp NO desktop update received");
		}
		diag_logf("rdp buffer errors: %lu rects outside the surface, %lu surface bits, %lu pointer shapes not decoded",
			(unsigned long)gfx->rects_clipped, (unsigned long)gfx->surface_bits, (unsigned long)gfx->pointer_errors);
	}
	diag_logf("rdp time %lu ms (user waits %lu ms), heap start %luK peak %luK (sampled) end %luK, arena %luK",
		(unsigned long)st->elapsed_ms, (unsigned long)st->wait_ms, (unsigned long)(s_mem_start.heap_used / 1024),
		(unsigned long)(s_heap_peak / 1024), (unsigned long)(mem.heap_used / 1024),
		(unsigned long)(mem.heap_arena / 1024));
}

/*
 * The system keyboard, before anything connects, so the server's CredSSP
 * exchange never waits on typing. "DOMAIN\user" and "user@domain" work;
 * a local account is just its name.
 */
static bool ask_credentials(rdp_credentials *credentials)
{
	SwkbdState kbd;

	memset(credentials, 0, sizeof(*credentials));

	swkbdInit(&kbd, SWKBD_TYPE_WESTERN, 2, RDP_USER_MAX - 1);
	swkbdSetHintText(&kbd, "User (DOMAIN\\user or user@domain)");
	swkbdSetInitialText(&kbd, s_last_user);
	swkbdSetValidation(&kbd, SWKBD_NOTBLANK_NOTEMPTY, 0, 0);
	if (swkbdInputText(&kbd, credentials->user, sizeof(credentials->user)) != SWKBD_BUTTON_CONFIRM) {
		return false;
	}
	snprintf(s_last_user, sizeof(s_last_user), "%s", credentials->user);

	swkbdInit(&kbd, SWKBD_TYPE_WESTERN, 2, RDP_PASSWORD_MAX - 1);
	swkbdSetHintText(&kbd, "Password");
	swkbdSetPasswordMode(&kbd, SWKBD_PASSWORD_HIDE_DELAY);
	swkbdSetValidation(&kbd, SWKBD_NOTEMPTY, 0, 0);
	if (swkbdInputText(&kbd, credentials->password, sizeof(credentials->password)) != SWKBD_BUTTON_CONFIRM) {
		rdp_wipe(credentials->password, sizeof(credentials->password));
		return false;
	}
	return true;
}

void rdp_probe_start(const char *host, u16 port, u32 timeout_ms)
{
	rdp_credentials credentials;
	rdp_status st;
	bool ok;

	if (s_active) {
		return;
	}
	if (host == NULL || host[0] == '\0') {
		diag_logf("set a host first (X)");
		return;
	}
	ok = ask_credentials(&credentials);
	/* The system keyboard drew over the lower screen. */
	ui_redraw();
	if (!ok) {
		diag_logf("rdp probe cancelled at credentials");
		return;
	}

	memset(&s_target, 0, sizeof(s_target));
	snprintf(s_target.host, sizeof(s_target.host), "%s", host);
	s_target.port = port;
	s_target.timeout_ms = timeout_ms;
	s_target.width = s_sizes[s_size].width;
	s_target.height = s_sizes[s_size].height;

	diag_mem_sample(&s_mem_start);
	s_heap_peak = s_mem_start.heap_used;
	s_global_peak_start = s_mem_start.heap_peak;
	s_reported = false;
	s_view_started = false;
	s_active = true;
	rdp_view_reset();

	platform_select_top();
	clear_rows(ROW_FIRST, ROW_LAST);
	diag_logf("rdp probe %s:%u, desktop %ux%u, cpu %s", s_target.host, s_target.port, s_target.width,
		s_target.height, platform_cpu_name());

	/* rdp_start() wipes the password; the user name is not secret. */
	rdp_start(&s_target, &credentials);
	rdp_wipe(&credentials, sizeof(credentials));
	rdp_get_status(&st);
	draw(&st);
}

/* Back to the console on the top screen: the status header, then the probe's rows. */
static void show_status(void)
{
	rdp_view_show(false);
	graphics_draw_status();
}

bool rdp_probe_update(u32 keys_down, u32 keys_held, u32 keys_up)
{
	rdp_status st;

	if (!s_active) {
		return false;
	}

	sample_heap();
	rdp_get_status(&st);

	if (st.cert_pending) {
		if (keys_down & KEY_A) {
			rdp_decide_certificate(RDP_CERT_ACCEPT);
		} else if (keys_down & KEY_B) {
			rdp_decide_certificate(RDP_CERT_REJECT);
		}
	} else if (st.finished) {
		if (rdp_view_shown()) {
			show_status();
		}
		if (!s_reported) {
			report(&st);
			rdp_view_report();
			s_reported = true;
		}
		if (keys_down & (KEY_A | KEY_B | KEY_START)) {
			diag_mem mem;

			rdp_finish();
			diag_mem_sample(&mem);
			diag_logf("rdp context freed, heap %luK (start %luK)", (unsigned long)(mem.heap_used / 1024),
				(unsigned long)(s_mem_start.heap_used / 1024));
			s_active = false;
			rdp_view_panel_clear();
			platform_select_top();
			consoleClear();
			return false;
		}
	} else if (keys_down & KEY_START) {
		rdp_abort();
	} else if (rdp_view_shown()) {
		if (keys_down & KEY_SELECT) {
			show_status();
		} else {
			rdp_view_frame(&st, keys_down, keys_held, keys_up);
		}
	} else if (keys_down & KEY_B) {
		rdp_abort();
	} else if (st.graphics.active && ((keys_down & KEY_SELECT) || (!s_view_started && st.graphics.frames > 0))) {
		/* The desktop replaces the status screen at the first update, and on SELECT. */
		s_view_started = true;
		rdp_view_show(true);
		rdp_view_frame(&st, 0, 0, 0);
	} else if ((keys_down & KEY_Y) && st.graphics.active) {
		rdp_request_snapshot();
	} else if ((keys_down & KEY_X) && st.graphics.active) {
		rdp_view_cycle_render();
	}

	if (st.graphics.width != 0) {
		rdp_view_panel(&st, false);
	}
	if (!rdp_view_shown()) {
		draw(&st);
	}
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
		rdp_view_report();
	}
	diag_pump();
	s_active = false;
}
