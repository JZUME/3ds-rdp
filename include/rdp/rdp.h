#ifndef RDP_RDP_H
#define RDP_RDP_H

#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

/*
 * Direct RDP client backend on FreeRDP/WinPR (T05, T06, T07).
 *
 * One connection at a time. rdp_start() sets up a FreeRDP client context and
 * runs freerdp_connect() on its own WinPR thread; the main thread polls
 * rdp_get_status(), answers certificate prompts and finally calls
 * rdp_finish(). Each stage is logged through diag.
 *
 * Credentials are collected before the connection starts and handed to
 * FreeRDP's settings in rdp_start(), which wipes the caller's password. They
 * are never logged or written to the SD card.
 *
 * Graphics (T07) are classic bitmap updates and drawing orders painted by
 * FreeRDP's software GDI into an RGB565 surface of the negotiated desktop
 * size, plus pointer shapes. The 400 x 240 top-left of that surface is
 * copied into a fixed viewport buffer as each update ends.
 */

#define RDP_HOST_MAX 64
#define RDP_FINGERPRINT_MAX 128
#define RDP_NAME_MAX 128
#define RDP_USER_MAX 128
#define RDP_PASSWORD_MAX 128

/* The top screen: the local viewport keeps this size whatever the host negotiates. */
#define RDP_VIEWPORT_WIDTH 400
#define RDP_VIEWPORT_HEIGHT 240

/* Desktop sizes the client may ask for ([MS-RDPBCGR] 2.2.1.3.2 allows 200 to 8192). */
#define RDP_DESKTOP_MIN 200
#define RDP_DESKTOP_MAX 2048

typedef enum {
	RDP_STAGE_SETUP,   /* context, settings, callbacks */
	RDP_STAGE_TCP,     /* our TCPConnect callback (T02 bounded connect) */
	RDP_STAGE_X224,    /* X.224 connection request/confirm, security negotiation */
	RDP_STAGE_TLS,     /* TLS handshake and server certificate decision */
	RDP_STAGE_NLA,     /* CredSSP: SPNEGO/NTLMv2 and the TLS public key binding */
	RDP_STAGE_SESSION, /* MCS, licensing, capabilities, activation, then the session */
	RDP_STAGE_COUNT,
} rdp_stage;

typedef enum {
	RDP_CERT_REJECT,
	/* Until the app exits: kept in memory only, nothing is written to the store. */
	RDP_CERT_ACCEPT,
} rdp_cert_decision;

typedef struct {
	bool mismatch; /* name does not match the host */
	bool is_pem;   /* fingerprint holds a PEM certificate, not a hash */
	u16 port;
	char host[RDP_HOST_MAX];
	char common_name[RDP_NAME_MAX];
	char subject[RDP_NAME_MAX];
	char issuer[RDP_NAME_MAX];
	char fingerprint[RDP_FINGERPRINT_MAX];
} rdp_cert_info;

typedef struct {
	char host[RDP_HOST_MAX];
	u16 port;
	u32 timeout_ms; /* TCP connect */
	u16 width;      /* desktop size asked for in the client core data */
	u16 height;
} rdp_target;

/* "user", "DOMAIN\user" or "user@domain" in user; the domain is split off here. */
typedef struct {
	char user[RDP_USER_MAX];
	char password[RDP_PASSWORD_MAX];
} rdp_credentials;

/* What the session negotiated and painted (T07). Counts are since activation. */
typedef struct {
	bool active;            /* GDI surface allocated: the session is painting */
	u16 width;              /* negotiated desktop size (the server's Demand Active) */
	u16 height;
	u8 color_depth;         /* negotiated bits per pixel */
	bool classic;           /* no surface commands and no graphics pipeline negotiated */
	u32 frames;             /* updates (BeginPaint to EndPaint) that painted something */
	u32 viewport_frames;    /* of those, the ones that touched the 400 x 240 viewport */
	u32 first_frame_ms;     /* activation to the end of the first painted update; 0 if none */
	u32 bitmap_updates;     /* bitmap update PDUs */
	u32 orders;             /* primary drawing orders */
	u32 cache_orders;       /* secondary (cache) orders */
	u32 surface_bits;       /* surface commands: should stay 0 with classic graphics */
	u32 rects;              /* invalid rectangles reported by the GDI */
	u32 rects_clipped;      /* of those, outside the surface and clipped: should stay 0 */
	u32 resizes;            /* desktop resizes after activation */
	u32 pointer_shapes;     /* shapes set (new, color, large or cached) */
	u16 pointer_width;      /* the current shape; 0 if hidden or the system default */
	u16 pointer_height;
	u8 pointer_bpp;
	u32 pointer_errors;     /* shapes too large for the bounded buffer or not decoded */
	u32 snapshots;          /* snapshot sets written to the SD card */
	bool snapshot_pending;
	char snapshot_note[48]; /* the last snapshot's result */
} rdp_graphics;

typedef struct {
	bool running;           /* connection thread started and not finished */
	bool finished;          /* thread done; call rdp_finish() */
	bool connected;         /* freerdp_connect() succeeded */
	rdp_stage stage;        /* furthest stage entered */
	bool stage_ok[RDP_STAGE_COUNT];
	u32 stage_ms[RDP_STAGE_COUNT]; /* time spent in each stage */
	bool cert_pending;      /* waiting for rdp_decide_certificate() */
	rdp_cert_info cert;
	char cert_result[48];   /* how the server certificate was decided */
	u32 wait_ms;            /* time spent waiting for the user inside the stages */
	char security[32];      /* negotiated protocol, once known */
	u32 connect_ms;         /* start to session, without wait_ms; 0 if not connected */
	bool user_disconnect;   /* the session was ended from the 3DS */
	char state[48];         /* last FreeRDP connection state */
	u32 error;              /* freerdp_get_last_error() at the end */
	char error_name[64];
	char note[96];          /* why the last stage stopped, in our words */
	u32 elapsed_ms;
	rdp_graphics graphics;
} rdp_status;

const char *rdp_stage_name(rdp_stage stage);

/* "FreeRDP 3.32.2, OpenSSL 3.5.9" or similar. */
const char *rdp_backend_version(void);

/* Wipes credentials->password whether or not it succeeds. */
bool rdp_start(const rdp_target *target, rdp_credentials *credentials);
void rdp_get_status(rdp_status *out);
void rdp_decide_certificate(rdp_cert_decision decision);
void rdp_abort(void);

/*
 * Write the surface, the viewport and the current pointer as BMP files next
 * to diag.log (desktop.bmp, viewport.bmp, pointer.bmp), from the connection
 * thread between updates. One is also written when a session ends.
 */
void rdp_request_snapshot(void);

/* Join the connection thread and free the context. Blocks until it ends. */
void rdp_finish(void);

/* Clear a buffer that held a secret; not optimised away. */
void rdp_wipe(void *buffer, size_t size);

/*
 * Top-screen connection probe built on the backend (T05, T06, T07). The main loop
 * hands it the frame's input while it is active. Without FreeRDP in the
 * build (plain `make`) rdp_probe_available() is false and nothing starts.
 */
bool rdp_probe_available(void);
const char *rdp_probe_backend(void);
bool rdp_probe_active(void);
void rdp_probe_start(const char *host, u16 port, u32 timeout_ms);
/* Step through the desktop sizes the probe asks for; "400x240" first. */
void rdp_probe_cycle_size(int step);
const char *rdp_probe_size_name(void);
/* Returns false once the probe has ended and the caller owns the screen again. */
bool rdp_probe_update(u32 keys_down);
/* Abort and clean up before the app exits. */
void rdp_probe_shutdown(void);

#endif
