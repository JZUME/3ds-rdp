/*
 * FreeRDP client backend (T05, T06, T07, T08): client entry point, settings,
 * transport and certificate callbacks, credentials, and the connection
 * thread. The graphics callbacks (T07) are in rdp_graphics.c, the input
 * queue (T08) in rdp_input.c.
 *
 * Threads: rdp_start(), rdp_get_status(), rdp_decide_certificate(),
 * rdp_abort() and rdp_finish() are called by the main thread. Every FreeRDP
 * callback runs on the connection thread. s_lock guards s_status and the
 * certificate decision.
 */
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <arpa/inet.h>

/* <3ds.h> (through diag.h) must come before WinPR: see docs/winpr-3ds.md. */
#include "diag/diag.h"
#include "platform/net.h"
#include "rdp/rdp.h"
#include "rdp_graphics.h"
#include "rdp_input.h"

#include <openssl/crypto.h>
#include <winpr/synch.h>
#include <winpr/thread.h>
#include <winpr/wlog.h>
#include <freerdp/client.h>
#include <freerdp/freerdp.h>
#include <freerdp/settings.h>
#include <freerdp/transport_io.h>

/* Same directory as diag.log. WinPR's path helpers need no sdmc: prefix (T04). */
#define RDP_CONFIG_PATH "/3ds/3ds-rdp"
#define RDP_WLOG_FILE "rdp-wlog.log"
#define RDP_WLOG_MAX_BYTES (512 * 1024)

/* NetBIOS-style name: at most 15 characters. The 3DS's own host name is its IP. */
#define RDP_CLIENT_NAME "3DS-RDP"

/* libctru's pthread default is 32 KiB; TLS and NLA run deeper than that. */
#define RDP_THREAD_STACK (256 * 1024)

/* How long a session event wait may block before re-checking for an abort. */
#define RDP_EVENT_WAIT_MS 100

/* Certificates accepted since the app started; never written to the SD card. */
#define RDP_TRUSTED_MAX 8

/* [MS-RDPBCGR] 2.2.1.2.1 selectedProtocol; FreeRDP keeps its names private. */
#define RDP_PROTOCOL_SSL 0x00000001
#define RDP_PROTOCOL_HYBRID 0x00000002
#define RDP_PROTOCOL_HYBRID_EX 0x00000008

typedef struct {
	rdpClientContext common;
} rdp3ds_context;

static CRITICAL_SECTION s_lock;
static bool s_lock_ready;
static rdp_status s_status;
static rdp_target s_target;
static rdpContext *s_context;
static HANDLE s_thread;
static HANDLE s_decision_event;
static rdp_cert_decision s_decision;
static rdpTransportIo s_default_io;
static u64 s_start_ms;
static u64 s_stage_start_ms;
static bool s_cert_decided; /* a callback decided the certificate on this connection */

typedef struct {
	u16 port;
	char host[RDP_HOST_MAX];
	char fingerprint[RDP_FINGERPRINT_MAX];
} trusted_cert;

static trusted_cert s_trusted[RDP_TRUSTED_MAX];
static size_t s_trusted_next;

static u32 since(u64 start)
{
	return (u32)(diag_now_ms() - start);
}

const char *rdp_stage_name(rdp_stage stage)
{
	static const char *const names[RDP_STAGE_COUNT] = {
		[RDP_STAGE_SETUP] = "setup",
		[RDP_STAGE_TCP] = "tcp",
		[RDP_STAGE_X224] = "x224",
		[RDP_STAGE_TLS] = "tls",
		[RDP_STAGE_NLA] = "nla",
		[RDP_STAGE_SESSION] = "session",
	};

	return stage < RDP_STAGE_COUNT ? names[stage] : "?";
}

const char *rdp_backend_version(void)
{
	static char text[64];

	if (text[0] == '\0') {
		snprintf(text, sizeof(text), "FreeRDP %s, OpenSSL %s", freerdp_get_version_string(),
			OpenSSL_version(OPENSSL_VERSION_STRING));
	}
	return text;
}

/*
 * Heap checkpoints around context creation and connect. Hardware run 2
 * showed about 17 MB in use before TCP on the 3DS, against about 7 MB for
 * the same steps on Linux; these lines show where it is allocated.
 */
static void log_heap(const char *where)
{
	diag_mem mem;

	diag_mem_sample(&mem);
	diag_logf("rdp heap %s: %luK, arena %luK", where, (unsigned long)(mem.heap_used / 1024),
		(unsigned long)(mem.heap_arena / 1024));
}

/* --- Stage bookkeeping -------------------------------------------------- */

static void set_note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void set_note(const char *fmt, ...)
{
	va_list args;

	EnterCriticalSection(&s_lock);
	va_start(args, fmt);
	vsnprintf(s_status.note, sizeof(s_status.note), fmt, args);
	va_end(args);
	LeaveCriticalSection(&s_lock);
}

/* Close the current stage and open a later one. Earlier stages are ignored. */
static void stage_enter(rdp_stage stage)
{
	rdp_stage previous;
	u32 ms;

	EnterCriticalSection(&s_lock);
	previous = s_status.stage;
	if (stage <= previous) {
		LeaveCriticalSection(&s_lock);
		return;
	}
	ms = since(s_stage_start_ms);
	s_status.stage_ms[previous] = ms;
	s_status.stage_ok[previous] = true;
	s_status.stage = stage;
	s_status.note[0] = '\0';
	s_stage_start_ms = diag_now_ms();
	LeaveCriticalSection(&s_lock);

	diag_stage(rdp_stage_name(previous), true, ms, "-> %s", rdp_stage_name(stage));
}

/* --- Transport callbacks ------------------------------------------------ */

/* net_wait_fn for the T02 connect: give up as soon as FreeRDP is aborted. */
static bool tcp_wait(u32 elapsed_ms, u32 timeout_ms)
{
	(void)elapsed_ms;
	(void)timeout_ms;
	return s_context == NULL || !freerdp_shall_disconnect_context(s_context);
}

static void tcp_tune(rdpSettings *settings, int fd)
{
	struct sockaddr_in local;
	socklen_t length = sizeof(local);
	int flags = fcntl(fd, F_GETFL, 0);
	int one = 1;
	int rcvbuf = 0;
	socklen_t optlen = sizeof(rcvbuf);

	/* FreeRDP's own connect hands the transport a blocking socket. */
	if (flags >= 0) {
		fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
	}

	if (setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one)) != 0) {
		diag_logf("rdp: TCP_NODELAY not set");
	}

	/* Upstream raises the receive buffer to at least 32 KiB; a refusal is only logged here. */
	if (getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, &optlen) == 0 && rcvbuf < 32 * 1024) {
		rcvbuf = 32 * 1024;
		if (setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf)) != 0) {
			diag_logf("rdp: SO_RCVBUF 32K not set");
		}
	}

	/* Sent to the host in the client info PDU. */
	if (getsockname(fd, (struct sockaddr *)&local, &length) != 0 || local.sin_addr.s_addr == 0) {
		local.sin_addr.s_addr = (in_addr_t)gethostid();
	}
	if (!freerdp_settings_set_string(settings, FreeRDP_ClientAddress, inet_ntoa(local.sin_addr)) ||
		!freerdp_settings_set_bool(settings, FreeRDP_IPv6Enabled, FALSE)) {
		diag_logf("rdp: client address not recorded");
	}
}

/*
 * Replaces freerdp_tcp_default_connect(). FreeRDP's own connect waits for
 * the socket event and then trusts SO_ERROR, both of which misreport on the
 * 3DS (T02). net_tcp_connect() decides by re-calling connect() and peeking.
 */
static int rdp_tcp_connect(rdpContext *context, rdpSettings *settings, const char *hostname, int port,
	DWORD timeout)
{
	net_result result;
	int fd;

	stage_enter(RDP_STAGE_TCP);

	if (hostname == NULL || port <= 0 || port > 65535 || hostname[0] == '/' || hostname[0] == '|') {
		set_note("unsupported target %s:%d", hostname ? hostname : "(null)", port);
		freerdp_set_last_error_if_not(context, FREERDP_ERROR_CONNECT_FAILED);
		return -1;
	}

	fd = net_tcp_connect(hostname, (u16)port, timeout > 0 ? timeout : s_target.timeout_ms, tcp_wait, &result);
	if (fd < 0) {
		if (result.failed_stage == NET_STAGE_CONNECT && result.error == ETIMEDOUT) {
			/* The 3DS reports a refused non-blocking connect as a timeout (T02). */
			set_note("timed out: unreachable, filtered or closed port");
		} else {
			set_note("%s: %s", net_stage_name(result.failed_stage), net_error_text(&result));
		}
		if (result.failed_stage == NET_STAGE_DNS) {
			freerdp_set_last_error_if_not(context, FREERDP_ERROR_DNS_NAME_NOT_FOUND);
		} else if (result.error == ECANCELED) {
			freerdp_set_last_error_if_not(context, FREERDP_ERROR_CONNECT_CANCELLED);
		} else {
			freerdp_set_last_error_if_not(context, FREERDP_ERROR_CONNECT_FAILED);
		}
		return -1;
	}

	tcp_tune(settings, fd);
	stage_enter(RDP_STAGE_X224);
	return fd;
}

/*
 * Wraps the default TLS connect to time it and mark the stages. FreeRDP
 * starts CredSSP as soon as this returns, so success opens the NLA stage.
 */
static BOOL rdp_tls_connect(rdpTransport *transport)
{
	BOOL ok;

	stage_enter(RDP_STAGE_TLS);
	s_cert_decided = false;
	ok = s_default_io.TLSConnect(transport);
	if (!ok) {
		EnterCriticalSection(&s_lock);
		if (s_status.note[0] == '\0') {
			snprintf(s_status.note, sizeof(s_status.note), "TLS handshake failed (see %s)", RDP_WLOG_FILE);
		}
		LeaveCriticalSection(&s_lock);
		return ok;
	}

	/*
	 * No callback: OpenSSL verified the chain and name, the store had it, or
	 * this is a reconnect inside the same connection and FreeRDP matched the
	 * certificate accepted earlier (it keeps it in the settings).
	 */
	if (!s_cert_decided) {
		bool first;

		EnterCriticalSection(&s_lock);
		first = s_status.cert_result[0] == '\0';
		if (first) {
			snprintf(s_status.cert_result, sizeof(s_status.cert_result), "trusted (CA chain or store)");
		}
		LeaveCriticalSection(&s_lock);
		diag_logf("%s", first ? "cert trusted by CA chain or certificate store, no prompt"
				      : "cert unchanged since accepted on this connection");
	}
	stage_enter(RDP_STAGE_NLA);
	return ok;
}

/* --- Certificate decision ----------------------------------------------- */

static void copy_text(char *dst, size_t size, const char *src)
{
	snprintf(dst, size, "%s", src != NULL ? src : "");
}

static void set_cert_result(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void set_cert_result(const char *fmt, ...)
{
	va_list args;

	EnterCriticalSection(&s_lock);
	va_start(args, fmt);
	vsnprintf(s_status.cert_result, sizeof(s_status.cert_result), fmt, args);
	va_end(args);
	LeaveCriticalSection(&s_lock);
}

static trusted_cert *find_trusted(const char *host, UINT16 port)
{
	for (size_t i = 0; i < RDP_TRUSTED_MAX; i++) {
		if (s_trusted[i].host[0] != '\0' && s_trusted[i].port == port && strcmp(s_trusted[i].host, host) == 0) {
			return &s_trusted[i];
		}
	}
	return NULL;
}

static void remember_trusted(const char *host, UINT16 port, const char *fingerprint)
{
	trusted_cert *entry = find_trusted(host, port);

	if (entry == NULL) {
		entry = &s_trusted[s_trusted_next];
		s_trusted_next = (s_trusted_next + 1) % RDP_TRUSTED_MAX;
	}
	entry->port = port;
	copy_text(entry->host, sizeof(entry->host), host);
	copy_text(entry->fingerprint, sizeof(entry->fingerprint), fingerprint);
}

/* A changed certificate is never offered to the user: the connection is refused. */
static DWORD reject_changed(const char *host, UINT16 port, const char *fingerprint, const char *old_fingerprint,
	const char *why)
{
	diag_logf("cert CHANGED for %s:%u (%s): rejected without a prompt", host, port, why);
	diag_logf("cert sha256 %s", fingerprint);
	diag_logf("cert old %s", old_fingerprint);
	set_note("certificate CHANGED (%s): rejected", why);
	set_cert_result("rejected: changed (%s)", why);
	return 0;
}

/*
 * The explicit decision for an untrusted (for example self-signed)
 * certificate. A certificate the user accepted earlier in this run is
 * accepted again; a different one for the same host and port is a changed
 * certificate and is rejected. Otherwise the user decides. Nothing is
 * written to FreeRDP's certificate store (T13 adds remembered decisions).
 */
static DWORD ask_certificate(const char *host, UINT16 port, const char *common_name, const char *subject,
	const char *issuer, const char *fingerprint, DWORD flags)
{
	rdp_cert_info *cert = &s_status.cert;
	bool is_pem = (flags & VERIFY_CERT_FLAG_FP_IS_PEM) != 0;
	rdp_cert_decision decision = RDP_CERT_REJECT;
	const trusted_cert *known;
	u64 asked = diag_now_ms();
	bool aborted;
	u32 waited;

	s_cert_decided = true;
	host = host != NULL ? host : "";
	fingerprint = fingerprint != NULL ? fingerprint : "";

	known = is_pem ? NULL : find_trusted(host, port);
	if (known != NULL && strcmp(known->fingerprint, fingerprint) == 0) {
		diag_logf("cert for %s:%u accepted earlier in this run, sha256 %s", host, port, fingerprint);
		set_cert_result("accepted earlier in this run");
		return 2;
	}
	if (known != NULL) {
		return reject_changed(host, port, fingerprint, known->fingerprint, "since accepted in this run");
	}

	EnterCriticalSection(&s_lock);
	memset(cert, 0, sizeof(*cert));
	cert->mismatch = (flags & VERIFY_CERT_FLAG_MISMATCH) != 0;
	cert->is_pem = is_pem;
	cert->port = port;
	copy_text(cert->host, sizeof(cert->host), host);
	copy_text(cert->common_name, sizeof(cert->common_name), common_name);
	copy_text(cert->subject, sizeof(cert->subject), subject);
	copy_text(cert->issuer, sizeof(cert->issuer), issuer);
	copy_text(cert->fingerprint, sizeof(cert->fingerprint), is_pem ? "(PEM, see log)" : fingerprint);
	s_decision = RDP_CERT_REJECT;
	ResetEvent(s_decision_event);
	s_status.cert_pending = true;
	LeaveCriticalSection(&s_lock);

	diag_logf("cert untrusted%s%s for %s:%u", cert->mismatch ? ", name mismatch" : "", is_pem ? ", PEM" : "",
		cert->host, port);
	diag_logf("cert cn %s", cert->common_name);
	diag_logf("cert subject %s", cert->subject);
	diag_logf("cert issuer %s", cert->issuer);
	diag_logf("cert sha256 %s", cert->fingerprint);

	/* Wait for the main thread, but never past an abort. */
	while (WaitForSingleObject(s_decision_event, RDP_EVENT_WAIT_MS) == WAIT_TIMEOUT) {
		if (freerdp_shall_disconnect_context(s_context)) {
			break;
		}
	}

	/* An abort also signals the event (as a rejection); keep its note. */
	aborted = freerdp_shall_disconnect_context(s_context);
	waited = since(asked);

	EnterCriticalSection(&s_lock);
	if (!aborted && WaitForSingleObject(s_decision_event, 0) == WAIT_OBJECT_0) {
		decision = s_decision;
	}
	s_status.cert_pending = false;
	s_status.wait_ms += waited;
	if (decision != RDP_CERT_ACCEPT && !aborted) {
		snprintf(s_status.note, sizeof(s_status.note), "certificate rejected");
	}
	snprintf(s_status.cert_result, sizeof(s_status.cert_result), "%s",
		decision == RDP_CERT_ACCEPT ? "accepted by user" : (aborted ? "aborted at prompt" : "rejected by user"));
	LeaveCriticalSection(&s_lock);

	if (decision == RDP_CERT_ACCEPT && !is_pem) {
		remember_trusted(host, port, fingerprint);
	}

	diag_stage("cert", decision == RDP_CERT_ACCEPT, waited, "%s",
		decision == RDP_CERT_ACCEPT ? "accepted until exit" : (aborted ? "aborted" : "rejected"));

	/* 2: accept for this session only (FreeRDP stores nothing); 0: reject. */
	return decision == RDP_CERT_ACCEPT ? 2 : 0;
}

static DWORD rdp_verify_certificate(freerdp *instance, const char *host, UINT16 port, const char *common_name,
	const char *subject, const char *issuer, const char *fingerprint, DWORD flags)
{
	(void)instance;
	return ask_certificate(host, port, common_name, subject, issuer, fingerprint, flags);
}

/* FreeRDP's store has a different certificate for this host: always rejected. */
static DWORD rdp_verify_changed_certificate(freerdp *instance, const char *host, UINT16 port,
	const char *common_name, const char *subject, const char *issuer, const char *new_fingerprint,
	const char *old_subject, const char *old_issuer, const char *old_fingerprint, DWORD flags)
{
	(void)instance;
	(void)common_name;
	(void)subject;
	(void)issuer;
	(void)old_subject;
	(void)old_issuer;
	(void)flags;
	s_cert_decided = true;
	return reject_changed(host != NULL ? host : "", port, new_fingerprint != NULL ? new_fingerprint : "",
		old_fingerprint != NULL ? old_fingerprint : "", "certificate store");
}

/* --- Authentication and session callbacks ------------------------------- */

/*
 * Credentials are set before connecting, so FreeRDP only calls this when
 * they are missing or the server asks again. Prompting here would hold the
 * server's CredSSP exchange open while the user types, so decline; FreeRDP
 * then ends the connection as cancelled. The pointers are left untouched.
 */
static BOOL rdp_authenticate(freerdp *instance, char **username, char **password, char **domain,
	rdp_auth_reason reason)
{
	(void)instance;
	(void)username;
	(void)password;
	(void)domain;

	set_note("credentials requested again (reason %d): stopping", (int)reason);
	diag_logf("rdp: FreeRDP asked for credentials (reason %d); declined", (int)reason);
	return FALSE;
}

static int rdp_logon_error_info(freerdp *instance, UINT32 data, UINT32 type)
{
	(void)instance;
	diag_logf("rdp: logon error %s [%s]", freerdp_get_logon_error_info_data(data),
		freerdp_get_logon_error_info_type(type));
	return 1;
}

static const char *protocol_name(UINT32 protocol)
{
	switch (protocol) {
	case RDP_PROTOCOL_HYBRID:
		return "HYBRID (CredSSP)";
	case RDP_PROTOCOL_HYBRID_EX:
		return "HYBRID_EX (CredSSP, EUA)";
	case RDP_PROTOCOL_SSL:
		return "SSL (TLS only)";
	case 0:
		return "RDP (standard security)";
	default:
		return "unknown";
	}
}

static void rdp_state_changed(void *context, const StateChangedEventArgs *e)
{
	rdpContext *rdp_context = context;
	bool first_mcs;

	EnterCriticalSection(&s_lock);
	copy_text(s_status.state, sizeof(s_status.state), freerdp_state_string(e->newState));
	first_mcs = e->newState >= CONNECTION_STATE_MCS_CREATE_REQUEST && s_status.stage < RDP_STAGE_SESSION;
	LeaveCriticalSection(&s_lock);

	diag_logf("state %s", freerdp_state_string(e->newState));

	/* FreeRDP has read the host's Demand Active and is about to write the Confirm Active. */
	if (e->newState == CONNECTION_STATE_CAPABILITIES_EXCHANGE_CONFIRM_ACTIVE) {
		rdp_graphics_confirm_active(rdp_context->settings);
	}

	/* CredSSP has completed once MCS starts: record what was negotiated. */
	if (first_mcs) {
		UINT32 protocol = freerdp_settings_get_uint32(rdp_context->settings, FreeRDP_SelectedProtocol);

		EnterCriticalSection(&s_lock);
		snprintf(s_status.security, sizeof(s_status.security), "%s", protocol_name(protocol));
		LeaveCriticalSection(&s_lock);
		diag_logf("rdp: NLA complete, security 0x%08lX %s, NTLMv2 through SPNEGO", (unsigned long)protocol,
			protocol_name(protocol));
		stage_enter(RDP_STAGE_SESSION);
	}
}

static BOOL rdp_pre_connect(freerdp *instance)
{
	(void)instance;
	log_heap("at pre-connect");
	return TRUE;
}

/* Reached once the session is active, with the size the host chose in its Demand Active. */
static BOOL rdp_post_connect(freerdp *instance)
{
	if (!rdp_graphics_start(instance)) {
		set_note("GDI surface not set up");
		return FALSE;
	}
	return TRUE;
}

static void rdp_post_disconnect(freerdp *instance)
{
	rdp_graphics_stop(instance);
}

static BOOL rdp_client_new(freerdp *instance, rdpContext *context)
{
	(void)context;

	instance->PreConnect = rdp_pre_connect;
	instance->PostConnect = rdp_post_connect;
	instance->PostDisconnect = rdp_post_disconnect;
	instance->AuthenticateEx = rdp_authenticate;
	instance->VerifyCertificateEx = rdp_verify_certificate;
	instance->VerifyChangedCertificateEx = rdp_verify_changed_certificate;
	instance->LogonErrorInfo = rdp_logon_error_info;
	/* libfreerdp-client's defaults prompt on a terminal the 3DS does not have. */
	instance->GetAccessToken = client_failsafe_get_access_token;
	instance->ChooseSmartcard = NULL;
	instance->PresentGatewayMessage = NULL;
	return TRUE;
}

/* The 3DS client entry point: no command line, no channels, no global init. */
static int rdp_client_entry(RDP_CLIENT_ENTRY_POINTS *entry)
{
	memset(entry, 0, sizeof(*entry));
	entry->Version = RDP_CLIENT_INTERFACE_VERSION;
	entry->Size = sizeof(RDP_CLIENT_ENTRY_POINTS_V1);
	entry->ContextSize = sizeof(rdp3ds_context);
	entry->ClientNew = rdp_client_new;
	return 0;
}

/* --- Settings ----------------------------------------------------------- */

/* docs/freerdp-audit.md, "Runtime settings the 3DS client must set". */
static bool apply_settings(rdpSettings *settings, const rdp_target *target)
{
	static const struct {
		FreeRDP_Settings_Keys_Bool key;
		BOOL value;
	} bools[] = {
		/* NLA only: no silent downgrade during the go/no-go work. */
		{ FreeRDP_NlaSecurity, TRUE },
		{ FreeRDP_TlsSecurity, FALSE },
		{ FreeRDP_RdpSecurity, FALSE },
		{ FreeRDP_ExtSecurity, FALSE },
		{ FreeRDP_AadSecurity, FALSE },
		/* Certificates are always checked and decided by the user. */
		{ FreeRDP_IgnoreCertificate, FALSE },
		{ FreeRDP_AutoAcceptCertificate, FALSE },
		{ FreeRDP_AutoDenyCertificate, FALSE },
		/* Each of these would load the rdpdr channel, which is not built. */
		{ FreeRDP_NetworkAutoDetect, FALSE },
		{ FreeRDP_SupportHeartbeatPdu, FALSE },
		{ FreeRDP_SupportMultitransport, FALSE },
		{ FreeRDP_DeviceRedirection, FALSE },
		{ FreeRDP_AudioPlayback, FALSE },
		{ FreeRDP_AudioCapture, FALSE },
		{ FreeRDP_RedirectClipboard, FALSE },
	};

	for (size_t i = 0; i < sizeof(bools) / sizeof(bools[0]); i++) {
		if (!freerdp_settings_set_bool(settings, bools[i].key, bools[i].value)) {
			return false;
		}
	}

	/*
	 * The default multitransport flags are still sent in the client's GCC
	 * data when SupportMultitransport is off. A server then sends its
	 * multitransport request on a message channel the client never joined,
	 * and the connection fails at capabilities exchange (seen in T06).
	 */
	return freerdp_settings_set_uint32(settings, FreeRDP_MultitransportFlags, 0) &&
		rdp_graphics_settings(settings, target->width, target->height) &&
		freerdp_settings_set_string(settings, FreeRDP_ServerHostname, target->host) &&
		freerdp_settings_set_uint32(settings, FreeRDP_ServerPort, target->port) &&
		freerdp_settings_set_uint32(settings, FreeRDP_TcpConnectTimeout, target->timeout_ms) &&
		freerdp_settings_set_string(settings, FreeRDP_ConfigPath, RDP_CONFIG_PATH) &&
		freerdp_settings_set_string(settings, FreeRDP_ClientHostname, RDP_CLIENT_NAME) &&
		freerdp_settings_set_string(settings, FreeRDP_ComputerName, RDP_CLIENT_NAME) &&
		freerdp_settings_set_uint32(settings, FreeRDP_KeyboardLayout, 0x0409);
}

/* FreeRDP and WinPR log to their own file next to diag.log. */
static void setup_wlog(void)
{
	static bool done;
	char path[96];
	FILE *file;
	wLog *root;

	if (done) {
		return;
	}
	done = true;

	/* Keep it bounded: start over once it is large. */
	snprintf(path, sizeof(path), "%s/%s", DIAG_DIR, RDP_WLOG_FILE);
	file = fopen(path, "r");
	if (file != NULL) {
		fseek(file, 0, SEEK_END);
		if (ftell(file) > RDP_WLOG_MAX_BYTES) {
			fclose(file);
			remove(path);
		} else {
			fclose(file);
		}
	}

	root = WLog_GetRoot();
	if (root != NULL && WLog_SetLogAppenderType(root, WLOG_APPENDER_FILE)) {
		wLogAppender *appender = WLog_GetLogAppender(root);
		if (!WLog_ConfigureAppender(appender, "outputfilepath", (void *)DIAG_DIR) ||
			!WLog_ConfigureAppender(appender, "outputfilename", (void *)RDP_WLOG_FILE) ||
			!WLog_SetLogLevel(root, WLOG_INFO)) {
			diag_logf("rdp: WLog file appender not configured");
		}
	}
}

/* --- Connection thread -------------------------------------------------- */

/*
 * The session: wait for the host or for queued input, send the input, then
 * process whatever arrived. Input goes first because it was queued before
 * anything that arrives now. The time spent in FreeRDP is profiled (T08).
 */
static void run_session(rdpContext *context)
{
	HANDLE handles[MAXIMUM_WAIT_OBJECTS];

	rdp_input_open(true);
	while (!freerdp_shall_disconnect_context(context)) {
		DWORD count = freerdp_get_event_handles(context, handles, ARRAYSIZE(handles) - 1);
		u64 start;
		BOOL ok;

		if (count == 0) {
			diag_logf("rdp: freerdp_get_event_handles failed");
			break;
		}
		handles[count++] = rdp_input_event();
		if (WaitForMultipleObjects(count, handles, FALSE, RDP_EVENT_WAIT_MS) == WAIT_FAILED) {
			diag_logf("rdp: wait failed");
			/* The socket went away under FreeRDP (sleep turns the Wi-Fi off): not a clean end. */
			freerdp_set_last_error_if_not(context, FREERDP_ERROR_CONNECT_TRANSPORT_FAILED);
			break;
		}
		rdp_input_flush(context);
		start = diag_now_us();
		ok = freerdp_check_event_handles(context);
		rdp_graphics_time_rx((u32)(diag_now_us() - start));
		if (!ok) {
			freerdp_set_last_error_if_not(context, FREERDP_ERROR_CONNECT_TRANSPORT_FAILED);
			break;
		}
		rdp_graphics_poll(context);
	}
	rdp_input_open(false);
}

/* Our words for the errors an NLA logon can end with; NULL for anything else. */
static const char *logon_error_text(UINT32 error)
{
	switch (error) {
	case FREERDP_ERROR_CONNECT_LOGON_FAILURE:
	case FREERDP_ERROR_CONNECT_WRONG_PASSWORD:
		return "logon failed: wrong user name or password";
	case FREERDP_ERROR_AUTHENTICATION_FAILED:
		return "NLA authentication failed (see " RDP_WLOG_FILE ")";
	case FREERDP_ERROR_CONNECT_ACCESS_DENIED:
		return "access denied: user may not log on remotely";
	case FREERDP_ERROR_CONNECT_ACCOUNT_LOCKED_OUT:
		return "account locked out";
	case FREERDP_ERROR_CONNECT_ACCOUNT_DISABLED:
		return "account disabled";
	case FREERDP_ERROR_CONNECT_ACCOUNT_EXPIRED:
		return "account expired";
	case FREERDP_ERROR_CONNECT_ACCOUNT_RESTRICTION:
		return "account restriction (blank password?)";
	case FREERDP_ERROR_CONNECT_PASSWORD_EXPIRED:
	case FREERDP_ERROR_CONNECT_PASSWORD_MUST_CHANGE:
		return "password expired or must change";
	case FREERDP_ERROR_CONNECT_LOGON_TYPE_NOT_GRANTED:
		return "logon type not granted";
	case FREERDP_ERROR_CONNECT_NO_OR_MISSING_CREDENTIALS:
		return "no credentials";
	default:
		return NULL;
	}
}

static DWORD WINAPI rdp_thread(LPVOID arg)
{
	rdpContext *context = arg;
	freerdp *instance = context->instance;
	BOOL connected = freerdp_connect(instance);
	UINT32 error = freerdp_get_last_error(context);
	const char *logon_text;
	bool user_disconnect = false;
	rdp_stage stage;
	bool ok;
	u32 ms;

	EnterCriticalSection(&s_lock);
	s_status.connected = connected;
	if (connected) {
		s_status.connect_ms = since(s_start_ms) - s_status.wait_ms;
	}
	LeaveCriticalSection(&s_lock);

	if (connected) {
		stage_enter(RDP_STAGE_SESSION);
		diag_logf("rdp: connected in %lu ms (without user waits)", (unsigned long)s_status.connect_ms);
		log_heap("session active");
		run_session(context);
		error = freerdp_get_last_error(context);
		/* rdp_abort() in a session: freerdp_disconnect() sends the user-requested ultimatum. */
		user_disconnect = error == FREERDP_ERROR_CONNECT_CANCELLED;
		if (!user_disconnect) {
			UINT32 info = freerdp_error_info(instance);

			/* Without error info from the host, the connection was lost on our side. */
			if (info != 0) {
				diag_logf("rdp: server ended the session: %s (0x%08lX)", freerdp_get_error_info_string(info),
					(unsigned long)info);
			} else {
				diag_logf("rdp: session lost: %s", freerdp_get_last_error_name(error));
			}
		}
		rdp_graphics_finish(context);
	}

	freerdp_disconnect(instance);
	log_heap("after disconnect");

	ok = connected && (error == FREERDP_ERROR_SUCCESS || user_disconnect);
	logon_text = logon_error_text(error);

	EnterCriticalSection(&s_lock);
	stage = s_status.stage;
	ms = since(s_stage_start_ms);
	s_status.stage_ms[stage] = ms;
	s_status.stage_ok[stage] = ok;
	s_status.error = error;
	s_status.user_disconnect = user_disconnect;
	copy_text(s_status.error_name, sizeof(s_status.error_name), freerdp_get_last_error_name(error));
	if (user_disconnect) {
		snprintf(s_status.note, sizeof(s_status.note), "disconnected by user");
	} else if (logon_text != NULL && !connected) {
		snprintf(s_status.note, sizeof(s_status.note), "%s", logon_text);
	}
	s_status.elapsed_ms = since(s_start_ms);
	s_status.running = false;
	s_status.finished = true;
	LeaveCriticalSection(&s_lock);

	diag_stage(rdp_stage_name(stage), ok, ms, "%s",
		user_disconnect ? "disconnected by user"
				: (error == FREERDP_ERROR_SUCCESS ? "ended" : freerdp_get_last_error_name(error)));
	return 0;
}

/* --- Public API --------------------------------------------------------- */

static bool fail_setup(const char *what)
{
	EnterCriticalSection(&s_lock);
	snprintf(s_status.note, sizeof(s_status.note), "%s", what);
	s_status.elapsed_ms = since(s_start_ms);
	s_status.running = false;
	s_status.finished = true;
	LeaveCriticalSection(&s_lock);
	diag_stage("setup", false, since(s_start_ms), "%s", what);
	return false;
}

void rdp_wipe(void *buffer, size_t size)
{
	volatile unsigned char *p = buffer;

	while (size-- > 0) {
		*p++ = 0;
	}
}

/*
 * "DOMAIN\user" becomes a domain and a user. Anything else, including a
 * Microsoft account or UPN ("user@domain"), is passed as the user name with
 * no domain, which NTLM accepts.
 */
static bool apply_credentials(rdpSettings *settings, const rdp_credentials *credentials)
{
	const char *user = credentials->user;
	const char *slash = strchr(user, '\\');
	char domain[RDP_USER_MAX];

	domain[0] = '\0';
	if (slash != NULL) {
		snprintf(domain, sizeof(domain), "%.*s", (int)(slash - user), user);
		user = slash + 1;
	}
	if (user[0] == '\0' || credentials->password[0] == '\0') {
		return false;
	}

	diag_logf("rdp: user %s%s%s", domain, domain[0] ? "\\" : "", user);

	/* FreeRDP copies these and clears them with winpr_zfree() when the context is freed. */
	return freerdp_settings_set_string(settings, FreeRDP_Username, user) &&
		freerdp_settings_set_string(settings, FreeRDP_Domain, domain[0] ? domain : NULL) &&
		freerdp_settings_set_string(settings, FreeRDP_Password, credentials->password);
}

bool rdp_start(const rdp_target *target, rdp_credentials *credentials)
{
	RDP_CLIENT_ENTRY_POINTS entry;
	rdpTransportIo io;
	const rdpTransportIo *current;
	bool credentials_ok;

	if (!s_lock_ready) {
		InitializeCriticalSection(&s_lock);
		s_lock_ready = true;
	}
	if (s_context != NULL || target->width < RDP_DESKTOP_MIN || target->width > RDP_DESKTOP_MAX ||
		target->height < RDP_DESKTOP_MIN || target->height > RDP_DESKTOP_MAX) {
		rdp_wipe(credentials->password, sizeof(credentials->password));
		return false;
	}

	memset(&s_status, 0, sizeof(s_status));
	rdp_graphics_reset();
	s_target = *target;
	s_start_ms = diag_now_ms();
	s_stage_start_ms = s_start_ms;
	s_status.running = true;

	setup_wlog();

	if (!rdp_input_reset()) {
		rdp_wipe(credentials->password, sizeof(credentials->password));
		return fail_setup("no input event");
	}

	/*
	 * freerdp_settings_new() refuses to create a client context without a
	 * home directory, and the 3DS has no HOME (T04: "HOME unset"). Point it
	 * at the app's directory; ConfigPath is still set explicitly below.
	 */
	if (getenv("HOME") == NULL && setenv("HOME", RDP_CONFIG_PATH, 0) != 0) {
		rdp_wipe(credentials->password, sizeof(credentials->password));
		return fail_setup("could not set HOME");
	}

	if (s_decision_event == NULL) {
		s_decision_event = CreateEventA(NULL, TRUE, FALSE, NULL);
		if (s_decision_event == NULL) {
			rdp_wipe(credentials->password, sizeof(credentials->password));
			return fail_setup("no decision event");
		}
	}

	rdp_client_entry(&entry);
	log_heap("before context");
	s_context = freerdp_client_context_new(&entry);
	if (s_context == NULL) {
		rdp_wipe(credentials->password, sizeof(credentials->password));
		return fail_setup("freerdp_client_context_new failed");
	}
	log_heap("after context");

	credentials_ok = apply_credentials(s_context->settings, credentials);
	rdp_wipe(credentials->password, sizeof(credentials->password));

	if (!apply_settings(s_context->settings, target)) {
		rdp_finish();
		return fail_setup("settings rejected");
	}
	if (!credentials_ok) {
		rdp_finish();
		return fail_setup("credentials incomplete or rejected");
	}

	/* Replace only the connect, and wrap the TLS step to time it. */
	current = freerdp_get_io_callbacks(s_context);
	if (current == NULL) {
		rdp_finish();
		return fail_setup("no transport callbacks");
	}
	s_default_io = *current;
	io = *current;
	io.TCPConnect = rdp_tcp_connect;
	io.TLSConnect = rdp_tls_connect;
	if (!freerdp_set_io_callbacks(s_context, &io)) {
		rdp_finish();
		return fail_setup("freerdp_set_io_callbacks failed");
	}

	if (PubSub_SubscribeStateChanged(s_context->pubSub, rdp_state_changed) < 0) {
		rdp_finish();
		return fail_setup("state event subscription failed");
	}

	diag_logf("rdp: %s", rdp_backend_version());
	diag_logf("rdp: %s:%u, NLA only, %ux%u 16 bpp, tcp timeout %lu ms", target->host, target->port,
		target->width, target->height, (unsigned long)target->timeout_ms);

	/* WinPR's CreateThread, so per-thread state is freed when it exits (T04). */
	s_thread = CreateThread(NULL, RDP_THREAD_STACK, rdp_thread, s_context, 0, NULL);
	if (s_thread == NULL) {
		rdp_finish();
		return fail_setup("CreateThread failed");
	}
	log_heap("after thread start");
	return true;
}

void rdp_get_status(rdp_status *out)
{
	if (!s_lock_ready) {
		memset(out, 0, sizeof(*out));
		return;
	}

	EnterCriticalSection(&s_lock);
	*out = s_status;
	if (s_status.running) {
		out->elapsed_ms = since(s_start_ms);
		out->stage_ms[s_status.stage] = since(s_stage_start_ms);
	}
	LeaveCriticalSection(&s_lock);
	rdp_graphics_get(&out->graphics);
}

void rdp_decide_certificate(rdp_cert_decision decision)
{
	EnterCriticalSection(&s_lock);
	if (s_status.cert_pending) {
		s_decision = decision;
		SetEvent(s_decision_event);
	}
	LeaveCriticalSection(&s_lock);
}

void rdp_abort(void)
{
	if (s_context == NULL) {
		return;
	}

	EnterCriticalSection(&s_lock);
	if (s_status.running && s_status.note[0] == '\0') {
		snprintf(s_status.note, sizeof(s_status.note), "aborted by user");
	}
	LeaveCriticalSection(&s_lock);

	if (!freerdp_abort_connect_context(s_context)) {
		diag_logf("rdp: abort failed");
	}
	/* Also ends a pending certificate prompt: rejected. */
	rdp_decide_certificate(RDP_CERT_REJECT);
}

void rdp_finish(void)
{
	if (s_thread != NULL) {
		WaitForSingleObject(s_thread, INFINITE);
		CloseHandle(s_thread);
		s_thread = NULL;
	}

	if (s_context != NULL) {
		if (PubSub_UnsubscribeStateChanged(s_context->pubSub, rdp_state_changed) < 0) {
			diag_logf("rdp: state event unsubscribe failed");
		}
		freerdp_client_context_free(s_context);
		s_context = NULL;
	}
}
