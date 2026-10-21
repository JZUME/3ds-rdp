/*
 * Clipboard channel (T15): plain text between the 3DS and the host over
 * FreeRDP's cliprdr static channel ([MS-RDPECLIP]), and only when the user
 * asks for it. docs/clipboard-3ds.md has the rules.
 *
 * - 3DS to host: rdp_clip_offer() keeps a text and announces it with a
 *   format list of CF_UNICODETEXT alone. The host asks for the data when
 *   something on it pastes; it gets the text, and every other format, or
 *   a request once the text is gone, is refused.
 * - Host to 3DS: a format list from the host only says which formats its
 *   clipboard has; nothing is fetched until rdp_clip_fetch(), which asks
 *   for CF_UNICODETEXT once. Its first CLIP_KEEP_MAX characters are kept.
 * - Every message of the channel passes the size guard (rdp/clip.h)
 *   before FreeRDP buffers it: one longer than CLIP_PDU_MAX is dropped.
 * - No files, no other formats, no locking ([MS-RDPECLIP] 2.2.2.1.1.1
 *   general flags: long format names only). Text is never logged or
 *   saved; it is wiped when replaced, cleared or when the session ends.
 *
 * Threads: FreeRDP calls the channel's callbacks on the connection thread
 * (THREADING_FLAGS_DISABLE_THREADS: the channel has no thread of its own),
 * inside freerdp_check_event_handles(), and rdp_clipboard_poll() sends
 * what the main thread asked for from the same thread. The rdp_clip_*()
 * calls run on the main thread. s_lock guards s_status, the texts and the
 * requests between them.
 */
#include <stdio.h>
#include <string.h>

/* <3ds.h> (through diag.h) must come before WinPR: see docs/winpr-3ds.md. */
#include "diag/diag.h"
#include "rdp/clip.h"
#include "rdp_clipboard.h"
#include "rdp_input.h"

#include <winpr/synch.h>
#include <winpr/user.h>
#include <winpr/wtsapi.h>
#include <freerdp/channels/channels.h>
#include <freerdp/client/cliprdr.h>
#include <freerdp/event.h>
#include <freerdp/settings.h>

/* An answer to a fetch that takes longer than this is not waited for. */
#define FETCH_TIMEOUT_MS 10000

/* Clipboard changes on the host are logged a few times a session, then only counted. */
#define CHANGE_LOG_MAX 8

_Static_assert(CLIP_CHUNK_FIRST == CHANNEL_FLAG_FIRST && CLIP_CHUNK_LAST == CHANNEL_FLAG_LAST,
	"rdp/clip.h has other channel flags than WinPR");
_Static_assert(CLIP_MSG_FORMAT_LIST == CB_FORMAT_LIST && CLIP_MSG_FORMAT_DATA_RESPONSE == CB_FORMAT_DATA_RESPONSE,
	"rdp/clip.h has other message types than FreeRDP");

static CRITICAL_SECTION s_lock;
static bool s_lock_ready;

/* Guarded by s_lock. */
static rdp_clip_status s_status;
static u16 s_offer[CLIP_OFFER_MAX + 1]; /* CF_UNICODETEXT, NUL-terminated */
static size_t s_offer_units;            /* 0: no text from the 3DS */
static bool s_offer_pending;            /* announce s_offer once the channel is ready */
static bool s_fetch_pending;            /* ask for the host's text at the connection thread's next pass */
static char s_text[CLIP_KEEP_BYTES];    /* the host's text, UTF-8 */
static size_t s_text_len;

/* Connection thread only. */
static rdpContext *s_context;
static CliprdrClientContext *s_cliprdr;
static pReceiveChannelData s_default_receive;
static clip_guard s_guard;
static u64 s_fetch_ms;
static u32 s_changes_logged;
/* For the summary: what the whole session did, whatever was cleared since. */
static bool s_linked;
static u32 s_fetches;
static u32 s_offers;
static u32 s_pastes;

static void set_note(const char *text)
{
	snprintf(s_status.note, sizeof(s_status.note), "%s", text);
}

/* Caller holds s_lock. */
static void wipe_offer(void)
{
	rdp_wipe(s_offer, sizeof(s_offer));
	s_offer_units = 0;
	s_offer_pending = false;
	s_status.offered = false;
}

/* Caller holds s_lock. */
static void wipe_text(void)
{
	rdp_wipe(s_text, sizeof(s_text));
	s_text_len = 0;
	s_status.text_chars = 0;
	s_status.text_total = 0;
	s_status.text_seq++;
}

/* --- Sending (connection thread) ------------------------------------------ */

static UINT send_format_list(bool text)
{
	CLIPRDR_FORMAT format = { .formatId = CF_UNICODETEXT, .formatName = NULL };
	CLIPRDR_FORMAT_LIST list = { 0 };

	list.common.msgType = CB_FORMAT_LIST;
	list.numFormats = text ? 1 : 0;
	list.formats = text ? &format : NULL;
	return s_cliprdr->ClientFormatList(s_cliprdr, &list);
}

static UINT send_list_response(bool ok)
{
	CLIPRDR_FORMAT_LIST_RESPONSE response = { 0 };

	response.common.msgType = CB_FORMAT_LIST_RESPONSE;
	response.common.msgFlags = ok ? CB_RESPONSE_OK : CB_RESPONSE_FAIL;
	return s_cliprdr->ClientFormatListResponse(s_cliprdr, &response);
}

/* --- Channel callbacks (connection thread) --------------------------------- */

static UINT on_server_capabilities(CliprdrClientContext *context, const CLIPRDR_CAPABILITIES *capabilities)
{
	(void)context;
	(void)capabilities;
	return CHANNEL_RC_OK;
}

/*
 * The host's clipboard is ready: the client's capabilities, then its
 * first format list, which has the 3DS's text if one was offered already.
 */
static UINT on_monitor_ready(CliprdrClientContext *context, const CLIPRDR_MONITOR_READY *ready)
{
	CLIPRDR_GENERAL_CAPABILITY_SET general = {
		.capabilitySetType = CB_CAPSTYPE_GENERAL,
		.capabilitySetLength = CB_CAPSTYPE_GENERAL_LEN,
		.version = CB_CAPS_VERSION_2,
		.generalFlags = CB_USE_LONG_FORMAT_NAMES,
	};
	CLIPRDR_CAPABILITIES caps = { 0 };
	bool text;
	UINT rc;

	(void)ready;
	caps.common.msgType = CB_CLIP_CAPS;
	caps.cCapabilitiesSets = 1;
	caps.capabilitySets = (CLIPRDR_CAPABILITY_SET *)&general;
	rc = context->ClientCapabilities(context, &caps);
	if (rc != CHANNEL_RC_OK) {
		diag_logf("clip: capabilities not sent (%lu)", (unsigned long)rc);
		return rc;
	}

	EnterCriticalSection(&s_lock);
	text = s_offer_units > 0;
	s_offer_pending = false;
	LeaveCriticalSection(&s_lock);

	rc = send_format_list(text);
	EnterCriticalSection(&s_lock);
	s_status.ready = rc == CHANNEL_RC_OK;
	s_status.offered = s_status.ready && text && s_offer_units > 0;
	s_linked = s_status.ready;
	s_offers += s_status.offered ? 1 : 0;
	set_note(s_status.ready ? (s_status.offered ? "Linked; the 3DS text is ready to paste" : "Linked to the host's clipboard")
				: "Host's clipboard not linked");
	LeaveCriticalSection(&s_lock);
	diag_logf("clip: host clipboard ready%s%s", text ? ", 3DS text offered" : "",
		rc == CHANNEL_RC_OK ? "" : ", but the format list was not sent");
	return rc;
}

/* The host's clipboard changed: note whether it has text, and acknowledge. Nothing is fetched. */
static UINT on_server_format_list(CliprdrClientContext *context, const CLIPRDR_FORMAT_LIST *list)
{
	bool text = false;
	bool replaced;

	(void)context;
	for (UINT32 i = 0; i < list->numFormats; i++) {
		if (list->formats[i].formatId == CF_UNICODETEXT) {
			text = true;
		}
	}

	EnterCriticalSection(&s_lock);
	/* The host's clipboard now has its own data, not the 3DS's text. */
	replaced = s_status.offered;
	wipe_offer();
	s_status.host_text = text;
	s_status.host_copies++;
	set_note(text ? "Host copied text: Get fetches it" : "Host copied something that is not text");
	LeaveCriticalSection(&s_lock);

	if (++s_changes_logged <= CHANGE_LOG_MAX) {
		diag_logf("clip: host clipboard changed, %lu formats, %s%s", (unsigned long)list->numFormats,
			text ? "text" : "no text", replaced ? "; 3DS text no longer offered" : "");
	}
	return send_list_response(true);
}

static UINT on_server_format_list_response(CliprdrClientContext *context, const CLIPRDR_FORMAT_LIST_RESPONSE *response)
{
	(void)context;
	if (response->common.msgFlags & CB_RESPONSE_FAIL) {
		EnterCriticalSection(&s_lock);
		if (s_status.offered) {
			wipe_offer();
			set_note("Host refused the 3DS text");
		}
		LeaveCriticalSection(&s_lock);
		diag_logf("clip: host refused the format list");
	}
	return CHANNEL_RC_OK;
}

/* Something on the host pastes: the 3DS's text if it is still offered, a refusal otherwise. */
static UINT on_server_format_data_request(CliprdrClientContext *context, const CLIPRDR_FORMAT_DATA_REQUEST *request)
{
	u16 data[CLIP_OFFER_MAX + 1];
	CLIPRDR_FORMAT_DATA_RESPONSE response = { 0 };
	size_t units = 0;
	UINT rc;

	EnterCriticalSection(&s_lock);
	if (request->requestedFormatId == CF_UNICODETEXT && s_status.offered && s_offer_units > 0) {
		units = s_offer_units;
		memcpy(data, s_offer, (units + 1) * sizeof(data[0]));
		s_status.pastes++;
		s_pastes++;
		set_note("Host pasted the 3DS text");
	}
	LeaveCriticalSection(&s_lock);

	response.common.msgType = CB_FORMAT_DATA_RESPONSE;
	if (units > 0) {
		/* Little-endian on the 3DS already, as CF_UNICODETEXT is. With its NUL. */
		response.common.msgFlags = CB_RESPONSE_OK;
		response.common.dataLen = (UINT32)((units + 1) * sizeof(data[0]));
		response.requestedFormatData = (const BYTE *)data;
	} else {
		response.common.msgFlags = CB_RESPONSE_FAIL;
	}
	rc = context->ClientFormatDataResponse(context, &response);
	rdp_wipe(data, sizeof(data));

	diag_logf("clip: host asked for format %lu: %s", (unsigned long)request->requestedFormatId,
		units > 0 ? "3DS text sent" : "refused");
	return rc;
}

static UINT on_server_format_data_response(CliprdrClientContext *context, const CLIPRDR_FORMAT_DATA_RESPONSE *response)
{
	clip_text_info info = { 0 };
	bool asked;
	bool failed = (response->common.msgFlags & CB_RESPONSE_FAIL) != 0 || response->requestedFormatData == NULL;

	(void)context;
	EnterCriticalSection(&s_lock);
	asked = s_status.fetching;
	s_status.fetching = false;
	if (asked && failed) {
		set_note("The host gave no text");
	} else if (asked) {
		rdp_wipe(s_text, sizeof(s_text));
		s_text_len = clip_from_utf16(response->requestedFormatData, response->common.dataLen, s_text, sizeof(s_text),
			CLIP_KEEP_MAX, &info);
		s_status.text_chars = (u32)info.kept;
		s_status.text_total = (u32)info.chars;
		s_status.text_seq++;
		snprintf(s_status.note, sizeof(s_status.note), info.cut ? "Got the first %lu of %lu characters" : "Got %lu characters",
			(unsigned long)info.kept, (unsigned long)info.chars);
	}
	LeaveCriticalSection(&s_lock);

	if (!asked) {
		diag_logf("clip: host sent data that was not asked for: ignored");
	} else if (failed) {
		diag_logf("clip: host refused the text");
	} else {
		diag_logf("clip: got %lu bytes from the host, %lu of %lu characters kept, in %lu ms",
			(unsigned long)response->common.dataLen, (unsigned long)info.kept, (unsigned long)info.chars,
			(unsigned long)(diag_now_ms() - s_fetch_ms));
	}
	return CHANNEL_RC_OK;
}

/* --- Size guard (connection thread) ---------------------------------------- */

/* A message over CLIP_PDU_MAX was dropped: whoever was waiting for it hears so. */
static void dropped(const clip_guard *guard)
{
	bool list = guard->msg_type == CLIP_MSG_FORMAT_LIST;
	char text[48];

	EnterCriticalSection(&s_lock);
	s_status.dropped++;
	if (guard->msg_type == CLIP_MSG_FORMAT_DATA_RESPONSE && s_status.fetching) {
		s_status.fetching = false;
		snprintf(text, sizeof(text), "Host text too large: %lu KB (most %u KB)",
			(unsigned long)(guard->total / 1024), CLIP_PDU_MAX / 1024);
	} else if (list) {
		/* The host's clipboard changed, to something too large to list: no text to fetch. */
		wipe_offer();
		s_status.host_text = false;
		s_status.host_copies++;
		snprintf(text, sizeof(text), "Host clipboard list too large");
	} else {
		snprintf(text, sizeof(text), "Dropped a clipboard message of %lu KB", (unsigned long)(guard->total / 1024));
	}
	set_note(text);
	LeaveCriticalSection(&s_lock);

	diag_logf("clip: dropped message type %u of %lu bytes (limit %u)", (unsigned)guard->msg_type,
		(unsigned long)guard->total, CLIP_PDU_MAX);
	if (list && s_cliprdr != NULL) {
		send_list_response(false);
	}
}

/* Every virtual channel chunk the host sends; the clipboard's pass the guard first. */
static BOOL receive_channel_data(freerdp *instance, UINT16 channel_id, const BYTE *data, size_t size, UINT32 flags,
	size_t total)
{
	const char *name = freerdp_channels_get_name_by_id(instance, channel_id);

	if (name != NULL && strcmp(name, CLIPRDR_SVC_CHANNEL_NAME) == 0) {
		switch (clip_guard_chunk(&s_guard, data, size, flags, total)) {
		case CLIP_CHUNK_DROP:
			return TRUE;
		case CLIP_CHUNK_DROPPED:
			dropped(&s_guard);
			return TRUE;
		case CLIP_CHUNK_PASS:
			break;
		}
	}
	return s_default_receive(instance, channel_id, data, size, flags, total);
}

/* --- Channel connection (connection thread) -------------------------------- */

static void on_channel_connected(void *context, const ChannelConnectedEventArgs *e)
{
	CliprdrClientContext *cliprdr = e->pInterface;

	(void)context;
	if (strcmp(e->name, CLIPRDR_SVC_CHANNEL_NAME) != 0 || cliprdr == NULL) {
		return;
	}
	s_cliprdr = cliprdr;
	cliprdr->custom = NULL;
	cliprdr->ServerCapabilities = on_server_capabilities;
	cliprdr->MonitorReady = on_monitor_ready;
	cliprdr->ServerFormatList = on_server_format_list;
	cliprdr->ServerFormatListResponse = on_server_format_list_response;
	cliprdr->ServerFormatDataRequest = on_server_format_data_request;
	cliprdr->ServerFormatDataResponse = on_server_format_data_response;

	EnterCriticalSection(&s_lock);
	s_status.joined = true;
	set_note("Waiting for the host's clipboard");
	LeaveCriticalSection(&s_lock);
	diag_logf("clip: channel joined");
}

static void on_channel_disconnected(void *context, const ChannelDisconnectedEventArgs *e)
{
	(void)context;
	if (strcmp(e->name, CLIPRDR_SVC_CHANNEL_NAME) != 0) {
		return;
	}
	s_cliprdr = NULL;
	EnterCriticalSection(&s_lock);
	s_status.ready = false;
	s_status.fetching = false;
	s_fetch_pending = false;
	LeaveCriticalSection(&s_lock);
}

/* --- Backend (rdp_clipboard.h) ---------------------------------------------- */

void rdp_clipboard_reset(bool enabled)
{
	u32 seq;

	if (!s_lock_ready) {
		InitializeCriticalSection(&s_lock);
		s_lock_ready = true;
	}

	EnterCriticalSection(&s_lock);
	wipe_offer();
	wipe_text();
	s_fetch_pending = false;
	/* text_seq goes on counting, so the screen sees a new session's text as new. */
	seq = s_status.text_seq;
	memset(&s_status, 0, sizeof(s_status));
	s_status.text_seq = seq;
	s_status.enabled = enabled;
	set_note(enabled ? "Waiting for the session" : "Off on the Settings tab");
	LeaveCriticalSection(&s_lock);

	s_cliprdr = NULL;
	clip_guard_reset(&s_guard);
	s_changes_logged = 0;
	s_linked = false;
	s_fetches = 0;
	s_offers = 0;
	s_pastes = 0;
}

bool rdp_clipboard_settings(rdpSettings *settings, bool enabled)
{
	UINT32 threading = freerdp_settings_get_uint32(settings, FreeRDP_ThreadingFlags);

	/* Text either way, never files. The channel's messages are handled on the connection thread. */
	return freerdp_settings_set_bool(settings, FreeRDP_RedirectClipboard, enabled) &&
		freerdp_settings_set_uint32(settings, FreeRDP_ClipboardFeatureMask,
			enabled ? (CLIPRDR_FLAG_LOCAL_TO_REMOTE | CLIPRDR_FLAG_REMOTE_TO_LOCAL) : 0) &&
		freerdp_settings_set_uint32(settings, FreeRDP_ThreadingFlags, threading | THREADING_FLAGS_DISABLE_THREADS);
}

bool rdp_clipboard_attach(rdpContext *context)
{
	s_context = context;
	s_default_receive = context->instance->ReceiveChannelData;
	if (s_default_receive == NULL) {
		return false;
	}
	context->instance->ReceiveChannelData = receive_channel_data;
	return PubSub_SubscribeChannelConnected(context->pubSub, on_channel_connected) >= 0 &&
		PubSub_SubscribeChannelDisconnected(context->pubSub, on_channel_disconnected) >= 0;
}

void rdp_clipboard_detach(rdpContext *context)
{
	if (context != s_context || context == NULL) {
		return;
	}
	PubSub_UnsubscribeChannelConnected(context->pubSub, on_channel_connected);
	PubSub_UnsubscribeChannelDisconnected(context->pubSub, on_channel_disconnected);
	if (s_default_receive != NULL) {
		context->instance->ReceiveChannelData = s_default_receive;
	}
	s_default_receive = NULL;
	s_context = NULL;
}

void rdp_clipboard_poll(void)
{
	bool offer;
	bool fetch;
	bool text;
	bool timed_out = false;
	u32 chars;
	UINT rc;

	if (s_cliprdr == NULL || !s_lock_ready) {
		return;
	}

	EnterCriticalSection(&s_lock);
	offer = s_status.ready && s_offer_pending;
	fetch = s_status.ready && s_fetch_pending;
	text = s_offer_units > 0;
	if (offer) {
		s_offer_pending = false;
	}
	if (fetch) {
		s_fetch_pending = false;
	}
	/* s_fetch_ms is when the request now answered went out. */
	if (s_status.fetching && !fetch && !s_fetch_pending && diag_now_ms() - s_fetch_ms > FETCH_TIMEOUT_MS) {
		s_status.fetching = false;
		set_note("No answer from the host");
		timed_out = true;
	}
	LeaveCriticalSection(&s_lock);

	if (timed_out) {
		diag_logf("clip: no answer to the fetch in %u ms", FETCH_TIMEOUT_MS);
	}

	if (offer && text) {
		rc = send_format_list(true);
		EnterCriticalSection(&s_lock);
		s_status.offered = rc == CHANNEL_RC_OK && s_offer_units > 0;
		set_note(s_status.offered ? "The 3DS text is ready to paste" : "The 3DS text could not be offered");
		chars = s_status.offer_chars;
		LeaveCriticalSection(&s_lock);
		s_offers++;
		diag_logf("clip: 3DS text offered, %lu characters%s", (unsigned long)chars,
			rc == CHANNEL_RC_OK ? "" : ": format list not sent");
	}

	if (fetch) {
		CLIPRDR_FORMAT_DATA_REQUEST request = { 0 };

		request.common.msgType = CB_FORMAT_DATA_REQUEST;
		request.requestedFormatId = CF_UNICODETEXT;
		s_fetch_ms = diag_now_ms();
		s_fetches++;
		rc = s_cliprdr->ClientFormatDataRequest(s_cliprdr, &request);
		if (rc != CHANNEL_RC_OK) {
			EnterCriticalSection(&s_lock);
			s_status.fetching = false;
			set_note("Could not ask the host for its text");
			LeaveCriticalSection(&s_lock);
			diag_logf("clip: data request not sent (%lu)", (unsigned long)rc);
		}
	}
}

void rdp_clipboard_finish(void)
{
	rdp_clip_status st;

	if (!s_lock_ready) {
		return;
	}

	EnterCriticalSection(&s_lock);
	st = s_status;
	wipe_offer();
	wipe_text();
	s_fetch_pending = false;
	s_status.ended = true;
	s_status.joined = false;
	s_status.ready = false;
	s_status.fetching = false;
	s_status.host_text = false;
	if (st.enabled) {
		set_note("Connection over: both texts wiped");
	}
	LeaveCriticalSection(&s_lock);
	s_cliprdr = NULL;

	if (st.enabled) {
		diag_logf("rdp clip: %s; host copied %lu times, %lu fetched; %lu 3DS texts offered, pasted %lu times; %lu dropped",
			s_linked ? "linked" : (st.joined ? "joined, never ready" : "not joined"), (unsigned long)st.host_copies,
			(unsigned long)s_fetches, (unsigned long)s_offers, (unsigned long)s_pastes, (unsigned long)st.dropped);
	}
}

/* --- Main thread (rdp/rdp.h) ------------------------------------------------ */

void rdp_clip_get(rdp_clip_status *out)
{
	if (!s_lock_ready) {
		memset(out, 0, sizeof(*out));
		return;
	}
	EnterCriticalSection(&s_lock);
	*out = s_status;
	LeaveCriticalSection(&s_lock);
}

bool rdp_clip_offer(const char *utf8)
{
	size_t chars = 0;
	bool cut = false;
	bool ok;

	if (!s_lock_ready) {
		return false;
	}

	EnterCriticalSection(&s_lock);
	ok = s_status.enabled && !s_status.ended;
	if (ok) {
		wipe_offer();
		s_offer_units = clip_to_utf16(utf8, s_offer, CLIP_OFFER_MAX, &chars, &cut);
		s_status.offer_chars = (u32)chars;
		s_status.pastes = 0;
		s_offer_pending = s_offer_units > 0;
		if (s_offer_units == 0) {
			set_note("Nothing to offer");
		} else if (!s_status.ready) {
			set_note("Offered once the host is ready");
		} else {
			set_note(cut ? "Offering the text, cut short" : "Offering the text");
		}
	}
	LeaveCriticalSection(&s_lock);

	if (ok) {
		diag_logf("clip: 3DS text of %lu characters%s", (unsigned long)chars, cut ? " (cut to the limit)" : "");
		rdp_input_wake();
	}
	return ok && chars > 0;
}

bool rdp_clip_fetch(void)
{
	bool ok;

	if (!s_lock_ready) {
		return false;
	}

	EnterCriticalSection(&s_lock);
	ok = s_status.ready && s_status.host_text && !s_status.fetching;
	if (ok) {
		/* Fetching from now: the connection thread sends the request at its next pass. */
		s_fetch_pending = true;
		s_status.fetching = true;
		set_note("Asking the host for its text");
	}
	LeaveCriticalSection(&s_lock);

	if (ok) {
		rdp_input_wake();
	}
	return ok;
}

size_t rdp_clip_text(char *out, size_t size)
{
	size_t len = 0;

	if (size == 0) {
		return 0;
	}
	out[0] = '\0';
	if (!s_lock_ready) {
		return 0;
	}

	EnterCriticalSection(&s_lock);
	len = s_text_len < size - 1 ? s_text_len : size - 1;
	memcpy(out, s_text, len);
	out[len] = '\0';
	LeaveCriticalSection(&s_lock);
	return len;
}

void rdp_clip_clear(void)
{
	if (!s_lock_ready) {
		return;
	}

	EnterCriticalSection(&s_lock);
	wipe_offer();
	wipe_text();
	s_status.offer_chars = 0;
	s_status.pastes = 0;
	/* A fetch already asked for still arrives: it was asked for after what is cleared. */
	set_note("Cleared");
	LeaveCriticalSection(&s_lock);
	diag_logf("clip: cleared");
}
