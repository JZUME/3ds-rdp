#ifndef RDP_RDP_H
#define RDP_RDP_H

#include <3ds.h>
#include <stdbool.h>

/*
 * Direct RDP client backend on FreeRDP/WinPR (T05).
 *
 * One connection at a time. rdp_start() sets up a FreeRDP client context and
 * runs freerdp_connect() on its own WinPR thread; the main thread polls
 * rdp_get_status(), answers certificate prompts and finally calls
 * rdp_finish(). Each stage is logged through diag.
 *
 * T05 stops after TLS: when NLA asks for credentials the backend declines,
 * because credential entry is T06. Nothing here stores or logs credentials.
 */

#define RDP_HOST_MAX 64
#define RDP_FINGERPRINT_MAX 128
#define RDP_NAME_MAX 128

typedef enum {
	RDP_STAGE_SETUP,   /* context, settings, callbacks */
	RDP_STAGE_TCP,     /* our TCPConnect callback (T02 bounded connect) */
	RDP_STAGE_X224,    /* X.224 connection request/confirm, security negotiation */
	RDP_STAGE_TLS,     /* TLS handshake and server certificate decision */
	RDP_STAGE_NLA,     /* CredSSP/NTLM; T05 declines the credential request */
	RDP_STAGE_SESSION, /* MCS, licensing, capabilities, activation (T06+) */
	RDP_STAGE_COUNT,
} rdp_stage;

typedef enum {
	RDP_CERT_REJECT,
	RDP_CERT_ACCEPT_ONCE, /* this connection only; nothing is written to the store */
} rdp_cert_decision;

typedef struct {
	bool changed;  /* differs from the certificate stored for this host */
	bool mismatch; /* name does not match the host */
	bool is_pem;   /* fingerprint holds a PEM certificate, not a hash */
	u16 port;
	char host[RDP_HOST_MAX];
	char common_name[RDP_NAME_MAX];
	char subject[RDP_NAME_MAX];
	char issuer[RDP_NAME_MAX];
	char fingerprint[RDP_FINGERPRINT_MAX];
	char old_fingerprint[RDP_FINGERPRINT_MAX];
} rdp_cert_info;

typedef struct {
	char host[RDP_HOST_MAX];
	u16 port;
	u32 timeout_ms; /* TCP connect */
} rdp_target;

typedef struct {
	bool running;           /* connection thread started and not finished */
	bool finished;          /* thread done; call rdp_finish() */
	bool connected;         /* freerdp_connect() succeeded */
	rdp_stage stage;        /* furthest stage entered */
	bool stage_ok[RDP_STAGE_COUNT];
	u32 stage_ms[RDP_STAGE_COUNT]; /* time spent in each stage */
	bool cert_pending;      /* waiting for rdp_decide_certificate() */
	rdp_cert_info cert;
	char state[48];         /* last FreeRDP connection state */
	u32 error;              /* freerdp_get_last_error() at the end */
	char error_name[64];
	char note[96];          /* why the last stage stopped, in our words */
	u32 elapsed_ms;
} rdp_status;

const char *rdp_stage_name(rdp_stage stage);

/* "FreeRDP 3.32.2, OpenSSL 3.5.9" or similar. */
const char *rdp_backend_version(void);

bool rdp_start(const rdp_target *target);
void rdp_get_status(rdp_status *out);
void rdp_decide_certificate(rdp_cert_decision decision);
void rdp_abort(void);

/* Join the connection thread and free the context. Blocks until it ends. */
void rdp_finish(void);

/*
 * Top-screen connection probe built on the backend (T05). The main loop
 * hands it the frame's input while it is active. Without FreeRDP in the
 * build (plain `make`) rdp_probe_available() is false and nothing starts.
 */
bool rdp_probe_available(void);
const char *rdp_probe_backend(void);
bool rdp_probe_active(void);
void rdp_probe_start(const char *host, u16 port, u32 timeout_ms);
/* Returns false once the probe has ended and the caller owns the screen again. */
bool rdp_probe_update(u32 keys_down);
/* Abort and clean up before the app exits. */
void rdp_probe_shutdown(void);

#endif
