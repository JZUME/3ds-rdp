/*
 * RDP connection probe (T05 to T10, T13): one FreeRDP connection to a
 * connection profile, drawn on the top screen while it runs. It asks for
 * the password (and the user name, if the profile has none) first, then
 * shows the stages and the certificate prompt. Once the session paints, the top screen shows the
 * remote desktop and the buttons drive its pointer and keyboard
 * (rdp_view.c); SELECT switches to the status screen with the negotiated
 * graphics and the updates received. START (or B on the status screen)
 * disconnects. On the desktop Y switches between fit and one to one zoom
 * (T10); on the status screen Y saves a snapshot of the surface (with
 * Logging on only, T20) and X chooses how the desktop is drawn (T09). A
 * summary with timings and heap figures goes to diag; the password never
 * does. Once the connection has ended, the screen says why in plain words
 * (T13); A connects to the same profile again and B closes.
 *
 * T19: with Passwords on (Settings), a profile's saved password is used
 * without the keyboard, and the password prompt offers Remember: the
 * password is sealed at once and saved only once the connection is made.
 * A session that ends as Connection lost is connected to again on its own,
 * with the saved password, up to RETRY_MAX times with a countdown that B
 * or START cancels; a failure to reach the host during those attempts
 * counts towards them, anything else stops them. A saved password the host
 * refuses is never tried again on its own: X forgets it and asks, A asks.
 *
 * T18: on a New 3DS a host that refuses classic graphics is connected to
 * with the graphics pipeline, and the probe turns on 804 MHz and the L2
 * cache for that session, whatever the Settings tab says; the setting is
 * back when the probe closes. Anywhere else such a host ends the connection
 * with "Host needs a New 3DS".
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <3ds.h>

#include "diag/diag.h"
#include "graphics/status.h"
#include "platform/platform.h"
#include "config/known_hosts.h"
#include "rdp/passwords.h"
#include "rdp/rdp.h"
#include "rdp/trust.h"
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
/* What the probe connected to, for A to reconnect (T13). */
static profile s_profile;
/* The old certificate was forgotten after a change: the next connection asks about the new one. */
static bool s_forgot;
static diag_mem s_mem_start;
static u32 s_heap_peak;
static u32 s_global_peak_start;
/* The Wi-Fi bars at the start and the fewest seen while connected, so a weak-signal run says so (T14). */
static u8 s_wifi_start;
static u8 s_wifi_min;
/* Pre-fills the next prompt. Kept in memory only, never saved. */
static char s_last_user[RDP_USER_MAX];
/* 804 MHz and the L2 cache were turned on for a graphics pipeline session (T18). */
static bool s_cpu_raised;

/* Automatic reconnects after a lost session (T19), and the wait before each. */
#define RETRY_MAX 3
static const u32 s_retry_delay_s[RETRY_MAX] = { 5, 10, 20 };

/* Where the password comes from (T19). */
typedef enum {
	ASK_SAVED,      /* the saved one if there is one, otherwise the keyboard */
	ASK_TYPE,       /* the keyboard, whatever is saved: after the host refused the saved one */
	ASK_SAVED_ONLY, /* an automatic reconnect: the saved one, or no connection */
} ask_mode;

typedef enum {
	GOT_NOTHING,
	GOT_TYPED,
	GOT_SAVED,
} got_password;

/* This connection used the saved password, and the host refused it. */
static bool s_saved_used;
static bool s_refused;
/* Automatic reconnects since the last session was made, or the user last connected. */
static u32 s_retries;
/* When the next one starts; 0 while none is counting down. */
static u64 s_retry_at_ms;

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

/* The 3DS's own date, which the validity dates are checked against. */
static void today(char *out, size_t size)
{
	time_t now = time(NULL);
	struct tm *tm = gmtime(&now);

	if (tm == NULL || strftime(out, size, "%Y-%m-%d", tm) == 0) {
		snprintf(out, size, "?");
	}
}

static void draw_cert(const rdp_status *st)
{
	const rdp_cert_info *cert = &st->cert;
	char problems[80];
	char date[16];
	int y = ROW_FIRST + 2;

	rdp_cert_problems_text(cert->problems, problems, sizeof(problems));
	row(y++, "%s", cert->known ? "KNOWN CERTIFICATE, NOW OUTSIDE ITS DATES" : "SERVER CERTIFICATE NOT TRUSTED");
	y = wrap(y, y + 1, "why", problems);
	row(y++, "host   %s:%u", cert->host, cert->port);
	row(y++, "cn     %s", cert->common_name);
	y = wrap(y, y + 1, "issuer", cert->issuer);
	if (cert->problems & RDP_CERT_VALIDITY) {
		today(date, sizeof(date));
		row(y++, "valid  %.10s to %.10s, 3DS %s", cert->not_before, cert->not_after, date);
	} else {
		row(y++, "valid  %.10s to %.10s", cert->not_before, cert->not_after);
	}
	y = fingerprint(y, ROW_LAST - 4, "sha256 fingerprint", cert->fingerprint);
	clear_rows(y, ROW_LAST - 4);
	row(ROW_LAST - 3, "Check the fingerprint on the host first.");
	row(ROW_LAST - 2, "A accept until exit");
	if (cert->can_save) {
		row(ROW_LAST - 1, "X accept and remember (saved on the SD card)");
	} else {
		row(ROW_LAST - 1, "(cannot be remembered: %s)",
			(cert->problems & RDP_CERT_VALIDITY) ? "outside its dates" : "faulty");
	}
	row(ROW_LAST, "B reject");
}

/* Stage timings in two rows: "tcp 98  x224 52  tls 480  nla FAIL". */
static int stage_summary(int y, const rdp_status *st)
{
	char text[2][COLS + 1] = { "", "" };
	size_t used[2] = { 0, 0 };

	for (int stage = 0; stage <= (int)st->stage && stage < RDP_STAGE_COUNT; stage++) {
		bool ok = stage < (int)st->stage || st->stage_ok[stage];
		int line = stage < 3 ? 0 : 1;
		int n;

		if (ok) {
			n = snprintf(text[line] + used[line], sizeof(text[line]) - used[line], "%s %lu ms  ",
				rdp_stage_name(stage), (unsigned long)st->stage_ms[stage]);
		} else {
			n = snprintf(text[line] + used[line], sizeof(text[line]) - used[line], "%s FAIL  ",
				rdp_stage_name(stage));
		}
		if (n > 0 && (size_t)n < sizeof(text[line]) - used[line]) {
			used[line] += (size_t)n;
		}
	}
	row(y++, "%s", text[0]);
	row(y++, "%s", text[1]);
	return y;
}

/* Two rows of hint, split at its newline. */
static int hint(int y, const char *text)
{
	const char *newline = strchr(text, '\n');

	if (newline != NULL) {
		row(y++, "%.*s", (int)(newline - text), text);
		row(y++, "%s", newline + 1);
	} else {
		row(y++, "%s", text);
		row(y++, "%s", "");
	}
	return y;
}

/* The connection has ended: why, what to do, then the details (T13). */
static void draw_outcome(const rdp_status *st)
{
	const rdp_graphics *gfx = &st->graphics;
	bool forgettable = st->cert_changed && known_fingerprint_valid(st->cert_old_fingerprint);
	int y = ROW_FIRST + 2;
	diag_mem mem;

	row(y++, ">> %s", rdp_failure_title(st->failure));
	row(y++, "%s", st->note);
	y = hint(y, rdp_failure_hint(st->failure));
	y = stage_summary(y, st);

	if (st->cert_changed) {
		y = fingerprint(y, y + 2, "new sha256", st->cert.fingerprint);
		y = fingerprint(y, y + 2, st->cert_changed_saved ? "saved sha256" : "sha256 accepted in this run",
			st->cert_old_fingerprint);
	} else {
		diag_mem_sample(&mem);
		row(y++, "cert   %s", st->cert_result[0] ? st->cert_result : "-");
		row(y++, "sec    %s", st->security[0] ? st->security : "-");
		if (gfx->width != 0) {
			row(y++, "gfx    %ux%u %ubpp %s, upd %lu", gfx->width, gfx->height, gfx->color_depth,
				gfx->pipeline ? "pipeline" : "classic", (unsigned long)gfx->frames);
		} else {
			row(y++, "state  %s", st->state[0] ? st->state : "-");
		}
		row(y++, "error  %s", st->error_name);
		row(y++, "time   %lu ms, heap %luK, peak %luK", (unsigned long)st->elapsed_ms,
			(unsigned long)(mem.heap_used / 1024), (unsigned long)(s_heap_peak / 1024));
	}
	clear_rows(y, ROW_LAST - 2);
	if (s_refused) {
		row(ROW_LAST - 1, "Saved password refused: X forget it, A type it");
	} else if (s_forgot) {
		row(ROW_LAST - 1, "Old certificate forgotten: A to review the new one.");
	} else if (forgettable) {
		row(ROW_LAST - 1, "Renewed on purpose? Y forgets the old one.");
	} else {
		row(ROW_LAST - 1, "%s", "");
	}
	if (s_retry_at_ms != 0) {
		u64 now = diag_now_ms();
		u32 left = s_retry_at_ms > now ? (u32)((s_retry_at_ms - now + 999) / 1000) : 0;

		row(ROW_LAST, "Reconnecting in %lu s (%lu of %d)   B cancel", (unsigned long)left,
			(unsigned long)s_retries + 1, RETRY_MAX);
	} else {
		row(ROW_LAST, "A connect again   B close");
	}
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
			gfx->classic ? "classic" : (gfx->pipeline ? "pipeline" : "NOT classic"), s_target.width,
			s_target.height);
	} else if (st->pipeline_retry) {
		row(y++, "state  classic refused: pipeline, %s", st->state[0] ? st->state : "-");
	} else {
		row(y++, "state  %s", st->state[0] ? st->state : "-");
	}
	row(y++, "heap   %luK, peak %luK (start %luK)", (unsigned long)(mem.heap_used / 1024),
		(unsigned long)(s_heap_peak / 1024), (unsigned long)(s_mem_start.heap_used / 1024));
	row(y++, "time   %lu ms", (unsigned long)st->elapsed_ms);
	if (st->connected && gfx->frames > 0) {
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

		if (gfx->pipeline) {
			const rdp_pipeline *p = &gfx->gfx;

			for (int c = 0; c < RDP_CODEC_COUNT; c++) {
				errors += p->codec[c].errors;
			}
			row(y++, "upd    %lu, frames %lu, rfx-p %lu, ptr %lu%s", (unsigned long)gfx->frames,
				(unsigned long)p->frames, (unsigned long)p->codec[RDP_CODEC_PROGRESSIVE].commands,
				(unsigned long)gfx->pointer_shapes, errors ? " ERR" : "");
		} else {
			row(y++, "upd    %lu, bmp %lu, ord %lu, ptr %lu%s", (unsigned long)gfx->frames,
				(unsigned long)gfx->bitmap_updates, (unsigned long)gfx->orders,
				(unsigned long)gfx->pointer_shapes, errors ? " ERR" : "");
		}
	}
	clear_rows(y, ROW_LAST - 1);
	if (!gfx->active) {
		row(ROW_LAST, "%s", st->connected ? "B disconnect" : "B abort");
	} else {
		/* Y snapshots only with logging on (T20). */
		row(ROW_LAST, "B end  %sSELECT desktop  X render %s", diag_file_logging() ? "Y snap  " : "",
			rdp_view_render_name(rdp_view_render()));
	}
}

static void draw(const rdp_status *st)
{
	platform_select_top();
	row(ROW_FIRST, "RDP  %s%s%s:%u", s_profile.user, s_profile.user[0] ? " @ " : "", s_target.host, s_target.port);
	row(ROW_FIRST + 1, "%s", rdp_backend_version());
	if (st->cert_pending) {
		draw_cert(st);
	} else if (st->finished) {
		draw_outcome(st);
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

/*
 * The graphics pipeline's cells of the T14 matrix (T18): the codec that
 * carried most commands, its decode time per command, the frame time (its
 * commands decoded and copied to the screen), and the memory.
 */
static void report_pipeline(const rdp_status *st)
{
	const rdp_pipeline *p = &st->graphics.gfx;
	rdp_codec most = RDP_CODEC_PROGRESSIVE;
	const rdp_codec_stats *c;
	u32 errors = 0;

	for (int i = 0; i < RDP_CODEC_COUNT; i++) {
		if (p->codec[i].commands > p->codec[most].commands) {
			most = (rdp_codec)i;
		}
		errors += p->codec[i].errors;
	}
	c = &p->codec[most];
	diag_logf("rdp matrix: pipeline%s, %s %lu cmd, decode mean %lu us max %lu us; frame mean %lu us max %lu us; "
		  "%lu not decoded",
		st->pipeline_retry ? " after classic was refused" : "", rdp_codec_name(most), (unsigned long)c->commands,
		(unsigned long)(c->commands ? c->decode.total_us / c->commands : 0), (unsigned long)c->decode.max_us,
		(unsigned long)(p->frames ? p->frame.total_us / p->frames : 0), (unsigned long)p->frame.max_us,
		(unsigned long)errors);
	diag_logf("rdp matrix: pipeline heap peak %luK (at open %luK), decoders %luK, %s kept %luK, surfaces peak %luK",
		(unsigned long)(p->heap_peak / 1024), (unsigned long)(p->heap_open / 1024),
		(unsigned long)(p->heap_decoders / 1024), rdp_codec_name(most), (unsigned long)(c->heap_kept / 1024),
		(unsigned long)(p->surface_bytes_peak / 1024));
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
	diag_logf("rdp outcome shown: %s", rdp_failure_title(st->failure));
	diag_logf("rdp error 0x%08lX %s", (unsigned long)st->error, st->error_name);
	diag_logf("rdp cert %s; security %s", st->cert_result[0] ? st->cert_result : "-",
		st->security[0] ? st->security : "-");
	if (st->caps_refused || st->pipeline) {
		diag_logf("rdp capabilities: %s%s", st->caps_refused ? "refused by the host (Deactivate All); " : "",
			st->pipeline_retry ? "connected again with the graphics pipeline"
					   : (st->pipeline ? "graphics pipeline offered, refused classic earlier in this run"
							   : (s_target.pipeline_allowed ? "pipeline not tried" : "not a New 3DS: no pipeline")));
	}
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
			gfx->classic ? "classic bitmap updates and orders" : (gfx->pipeline ? "graphics pipeline" : "NOT classic"),
			gfx->layout.width,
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
	/* Two lines per connection with a cell for each column of the T14 matrix (docs/compatibility-3ds.md). */
	diag_logf("rdp matrix: %s, cpu %s, wifi %u/3 (min %u); %s; heap peak %luK of %luK", platform_model_name(),
		platform_cpu_name(), (unsigned)s_wifi_start, (unsigned)s_wifi_min,
		st->security[0] ? st->security : "no security", (unsigned long)(s_heap_peak / 1024),
		(unsigned long)(mem.heap_limit / 1024));
	diag_logf("rdp matrix: %ux%u -> %ux%u %u bpp %s; connect %lu ms, 1st update %lu ms; %s", s_target.width,
		s_target.height, gfx->width, gfx->height, gfx->color_depth,
		gfx->width == 0 ? (st->caps_refused ? "capabilities refused" : "-")
				: (gfx->classic ? "classic" : (gfx->pipeline ? "pipeline" : "NOT classic")),
		(unsigned long)st->connect_ms, (unsigned long)(gfx->frames > 0 ? gfx->first_frame_ms : 0),
		rdp_failure_title(st->failure));
	if (gfx->pipeline) {
		report_pipeline(st);
	}
}

/*
 * The system keyboard, before anything connects, so the server's CredSSP
 * exchange never waits on typing. A profile with a user name only asks for
 * the password, or takes the saved one (T19). "DOMAIN\user" and
 * "user@domain" work; a local account is just its name.
 *
 * With Passwords on and a user name in the profile, the prompt has a
 * Remember button: *remember is set, and the caller seals the password.
 */
static got_password ask_credentials(const profile *target, rdp_credentials *credentials, ask_mode mode,
	bool *remember)
{
	char hint[64];
	SwkbdState kbd;
	SwkbdButton pressed;
	bool offer = passwords_enabled() && target->user[0] != '\0';

	memset(credentials, 0, sizeof(*credentials));
	*remember = false;

	if (mode != ASK_TYPE && target->user[0] != '\0' &&
		passwords_get(target, credentials->password, sizeof(credentials->password)) == PASSWORD_FOUND) {
		snprintf(credentials->user, sizeof(credentials->user), "%s", target->user);
		return GOT_SAVED;
	}
	rdp_wipe(credentials->password, sizeof(credentials->password));
	if (mode == ASK_SAVED_ONLY) {
		return GOT_NOTHING;
	}

	if (target->user[0] != '\0') {
		snprintf(credentials->user, sizeof(credentials->user), "%s", target->user);
	} else {
		swkbdInit(&kbd, SWKBD_TYPE_WESTERN, 2, RDP_USER_MAX - 1);
		swkbdSetHintText(&kbd, "User (DOMAIN\\user or user@domain)");
		swkbdSetInitialText(&kbd, s_last_user);
		swkbdSetValidation(&kbd, SWKBD_NOTBLANK_NOTEMPTY, 0, 0);
		if (swkbdInputText(&kbd, credentials->user, sizeof(credentials->user)) != SWKBD_BUTTON_CONFIRM) {
			return GOT_NOTHING;
		}
		snprintf(s_last_user, sizeof(s_last_user), "%s", credentials->user);
	}

	snprintf(hint, sizeof(hint), "Password for %.40s", credentials->user);
	swkbdInit(&kbd, SWKBD_TYPE_WESTERN, offer ? 3 : 2, RDP_PASSWORD_MAX - 1);
	if (offer) {
		/* Saving takes its own button: Connect stays where it always was, on the right. */
		swkbdSetButton(&kbd, SWKBD_BUTTON_LEFT, "Cancel", false);
		swkbdSetButton(&kbd, SWKBD_BUTTON_MIDDLE, "Remember", true);
		swkbdSetButton(&kbd, SWKBD_BUTTON_RIGHT, "Connect", true);
	}
	swkbdSetHintText(&kbd, hint);
	swkbdSetPasswordMode(&kbd, SWKBD_PASSWORD_HIDE_DELAY);
	swkbdSetValidation(&kbd, SWKBD_NOTEMPTY, 0, 0);
	/* The keyboard's shared memory is cleared before it is freed (T19). */
	platform_secret_input(true);
	pressed = swkbdInputText(&kbd, credentials->password, sizeof(credentials->password));
	diag_logf("rdp: keyboard memory %s after the password", platform_secret_input(false) ? "cleared" : "NOT cleared");
	if (pressed == SWKBD_BUTTON_RIGHT || (offer && pressed == SWKBD_BUTTON_MIDDLE)) {
		*remember = offer && pressed == SWKBD_BUTTON_MIDDLE;
		return GOT_TYPED;
	}
	rdp_wipe(credentials->password, sizeof(credentials->password));
	return GOT_NOTHING;
}

static void connect_profile(const profile *target, u32 timeout_ms, ask_mode mode)
{
	rdp_credentials credentials;
	rdp_status st;
	got_password got;
	bool remember;

	if (s_active) {
		return;
	}
	if (target == NULL || !profile_valid(target)) {
		diag_logf("set a host first (Hosts tab or X)");
		return;
	}
	got = ask_credentials(target, &credentials, mode, &remember);
	/* The system keyboard drew over the lower screen. */
	if (got != GOT_SAVED) {
		ui_redraw();
	}
	if (got == GOT_NOTHING) {
		diag_logf("%s", mode == ASK_SAVED_ONLY ? "rdp: no saved password: not reconnected"
						   : "rdp probe cancelled at credentials");
		return;
	}
	/* Sealed now, saved once the connection is made: never a password the host refused. */
	if (!remember || !passwords_hold(target, credentials.password)) {
		passwords_release();
	}
	s_saved_used = got == GOT_SAVED;
	s_refused = false;
	s_retry_at_ms = 0;

	s_profile = *target;
	memset(&s_target, 0, sizeof(s_target));
	snprintf(s_target.host, sizeof(s_target.host), "%s", target->host);
	s_target.port = target->port;
	s_target.timeout_ms = timeout_ms;
	ui_profile_desktop(target, &s_target.width, &s_target.height);
	s_target.log_file = ui_settings()->logging;
	/* The pipeline needs the New 3DS's 804 MHz mode (T18). */
	s_target.pipeline_allowed = platform_is_new_3ds();

	diag_mem_sample(&s_mem_start);
	s_heap_peak = s_mem_start.heap_used;
	s_global_peak_start = s_mem_start.heap_peak;
	s_reported = false;
	s_view_started = false;
	s_forgot = false;
	s_wifi_start = platform_wifi_bars();
	s_wifi_min = s_wifi_start;
	s_active = true;
	rdp_view_reset();

	platform_select_top();
	clear_rows(ROW_FIRST, ROW_LAST);
	diag_logf("rdp probe %s:%u, desktop %ux%u, %s, cpu %s, wifi %u/3", s_target.host, s_target.port,
		s_target.width, s_target.height, platform_model_name(), platform_cpu_name(), (unsigned)s_wifi_start);

	/* rdp_start() wipes the password; the user name is not secret. */
	rdp_start(&s_target, &credentials);
	rdp_wipe(&credentials, sizeof(credentials));
	rdp_get_status(&st);
	draw(&st);
}

void rdp_probe_start(const profile *target, u32 timeout_ms)
{
	/* The user connected: the automatic attempts start again from none. */
	s_retries = 0;
	connect_profile(target, timeout_ms, ASK_SAVED);
}

/* A drop the network caused: the host may be back once the Wi-Fi is (T19). */
static bool transport_failure(rdp_failure failure)
{
	return failure == RDP_FAILURE_LOST || failure == RDP_FAILURE_NETWORK || failure == RDP_FAILURE_DNS;
}

/*
 * The connection has ended: refuse to try a saved password again that the
 * host refused, or count down to an automatic reconnect after a lost
 * session (T19). The first needs Connection lost; the attempts after it
 * go on while the host cannot be reached, RETRY_MAX in all.
 */
static void plan_after(const rdp_status *st)
{
	if (s_saved_used && (st->failure == RDP_FAILURE_PASSWORD || st->failure == RDP_FAILURE_LOGON)) {
		s_refused = true;
		diag_logf("passwords: the host refused the saved password for %s@%s:%u: not tried again", s_profile.user,
			s_profile.host, s_profile.port);
		return;
	}
	if (!(st->failure == RDP_FAILURE_LOST || (s_retries > 0 && transport_failure(st->failure)))) {
		return;
	}
	if (!passwords_saved(&s_profile)) {
		if (s_retries == 0) {
			diag_logf("rdp: no saved password for this profile: A connects again");
		}
		return;
	}
	if (s_retries >= RETRY_MAX) {
		diag_logf("rdp: %d automatic reconnects made: A connects again", RETRY_MAX);
		return;
	}
	s_retry_at_ms = diag_now_ms() + (u64)s_retry_delay_s[s_retries] * 1000;
	diag_logf("rdp: reconnecting in %lu s, attempt %lu of %d", (unsigned long)s_retry_delay_s[s_retries],
		(unsigned long)s_retries + 1, RETRY_MAX);
}

/* The CPU speed the Settings tab chose, after a graphics pipeline session (T18). */
static void restore_cpu(void)
{
	if (s_cpu_raised) {
		s_cpu_raised = false;
		platform_set_fast_cpu(ui_settings()->fast_cpu);
		diag_logf("rdp: cpu back to %s", platform_cpu_name());
	}
}

/* Free the finished connection's context. */
static void close_probe(void)
{
	diag_mem mem;

	rdp_finish();
	restore_cpu();
	diag_mem_sample(&mem);
	diag_logf("rdp context freed, heap %luK (start %luK)", (unsigned long)(mem.heap_used / 1024),
		(unsigned long)(s_mem_start.heap_used / 1024));
	s_active = false;
	rdp_view_panel_clear();
	platform_select_top();
	consoleClear();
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
	/* Logged on: a password typed with Remember was right, and the next drop gets every attempt again (T19). */
	if (st.connected) {
		if (passwords_holding()) {
			passwords_commit();
		}
		s_retries = 0;
	}
	if (!st.finished) {
		u8 bars = platform_wifi_bars();

		if (bars < s_wifi_min) {
			s_wifi_min = bars;
		}
	}
	/* The graphics pipeline runs at 804 MHz with the L2 cache, as soon as it is offered (T18). */
	if (st.pipeline && !st.finished && !platform_fast_cpu()) {
		platform_set_fast_cpu(true);
		s_cpu_raised = true;
		diag_logf("rdp: cpu %s for the graphics pipeline", platform_cpu_name());
		graphics_draw_status();
	}

	if (st.cert_pending) {
		/* A reconnect inside the session (GNOME's redirection after the login screen) can ask too. */
		if (rdp_view_shown()) {
			show_status();
		}
		if (keys_down & KEY_A) {
			rdp_decide_certificate(RDP_CERT_ACCEPT);
		} else if ((keys_down & KEY_X) && st.cert.can_save) {
			rdp_decide_certificate(RDP_CERT_ACCEPT_SAVE);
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
			/* Not connected: a password held to be remembered is never saved. */
			passwords_release();
			plan_after(&st);
		}
		if (s_retry_at_ms != 0 && (keys_down & (KEY_B | KEY_START))) {
			s_retry_at_ms = 0;
			diag_logf("rdp: automatic reconnect cancelled");
		} else if (s_retry_at_ms != 0 && !(keys_down & KEY_A) && diag_now_ms() >= s_retry_at_ms) {
			profile again = s_profile;

			s_retries++;
			diag_logf("rdp: automatic reconnect %lu of %d", (unsigned long)s_retries, RETRY_MAX);
			close_probe();
			graphics_draw_status();
			connect_profile(&again, s_target.timeout_ms, ASK_SAVED_ONLY);
			return s_active;
		} else if (s_refused && (keys_down & (KEY_X | KEY_A))) {
			/* The saved password was refused: it is asked for, and X forgets the saved one first. */
			profile again = s_profile;
			u32 timeout_ms = s_target.timeout_ms;

			if (keys_down & KEY_X) {
				passwords_forget(&again);
			}
			close_probe();
			graphics_draw_status();
			s_retries = 0;
			connect_profile(&again, timeout_ms, ASK_TYPE);
			return s_active;
		} else if ((keys_down & KEY_Y) && st.cert_changed && !s_forgot &&
			known_fingerprint_valid(st.cert_old_fingerprint)) {
			s_forgot = rdp_trust_forget(st.cert.host, st.cert.port);
			diag_logf("cert for %s:%u %s", st.cert.host, st.cert.port,
				s_forgot ? "forgotten: the next connection asks about the new one" : "not forgotten");
		} else if (keys_down & KEY_A) {
			/* Reconnect: the saved password if there is one (T19), otherwise it is asked for again. */
			profile again = s_profile;

			close_probe();
			graphics_draw_status();
			rdp_probe_start(&again, s_target.timeout_ms);
			return s_active;
		} else if (keys_down & (KEY_B | KEY_START)) {
			close_probe();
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
	restore_cpu();
	passwords_release();
	rdp_get_status(&st);
	if (!s_reported) {
		report(&st);
		rdp_view_report();
	}
	diag_pump();
	s_active = false;
}
