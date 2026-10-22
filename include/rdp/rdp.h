#ifndef RDP_RDP_H
#define RDP_RDP_H

#include <3ds.h>
#include <stdbool.h>
#include <stddef.h>

#include "config/profiles.h"
#include "rdp/layout.h"
#include "rdp/region.h"

/*
 * Direct RDP client backend on FreeRDP/WinPR (T05, T06, T07, T08, T09).
 *
 * One connection at a time. rdp_start() sets up a FreeRDP client context and
 * runs freerdp_connect() on its own WinPR thread; the main thread polls
 * rdp_get_status(), answers certificate prompts and finally calls
 * rdp_finish(). Each stage is logged through diag.
 *
 * Credentials are collected before the connection starts and handed to
 * FreeRDP's settings in rdp_start(), which wipes the caller's password. They
 * are never logged. A password reaches the SD card only sealed, when the
 * user turned saved passwords on (T19, rdp/passwords.h).
 *
 * T13 checks an untrusted server certificate again to say why it is not
 * trusted, offers to save the decision (rdp/trust.h), and ends each failed
 * connection with a category the user can act on (rdp_failure).
 *
 * Graphics (T07) are classic bitmap updates and drawing orders painted by
 * FreeRDP's software GDI into an RGB565 surface of the negotiated desktop
 * size, plus pointer shapes. As each update ends, the surface is copied
 * into a fixed 400 x 240 viewport buffer: one to one if it fits, otherwise
 * scaled down to fit, keeping its shape (T08).
 *
 * T08 shows that viewport on the top screen and sends input. The main
 * thread queues pointer, wheel and keyboard events; the connection thread
 * sends them between updates, so only that thread ever talks to FreeRDP.
 * Each stage of the graphics path is timed (rdp_perf).
 *
 * T09 tracks what changed as dirty regions of the viewport (rdp/region.h)
 * rather than one bounding box, so the view copies only those tiles.
 *
 * T10 adds one to one zoom: the viewport then shows a 400 x 240 window of
 * the desktop, panned by the view (rdp/layout.h, rdp_viewport_zoom()).
 *
 * T18 adds the graphics pipeline for hosts that refuse classic graphics
 * (GNOME Remote Desktop). Every connection starts classic. A host that
 * answers the client's capabilities with a Deactivate All instead of its
 * first Demand Active has refused them: on a New 3DS (pipeline_allowed)
 * the connection is made again at 32 bpp with the drdynvc and rdpgfx
 * channels, and the pipeline's surfaces are copied into the same RGB565
 * surface, so the viewport, zoom and dirty regions work as before. AVC is
 * never advertised (T16 deferred it); hosts fall back to RemoteFX
 * progressive.
 */

#define RDP_HOST_MAX 64
#define RDP_FINGERPRINT_MAX 128
#define RDP_NAME_MAX 128
#define RDP_USER_MAX 128
#define RDP_PASSWORD_MAX 128

/* The top screen: the local viewport keeps this size whatever the host negotiates. */
#define RDP_VIEWPORT_WIDTH 400
#define RDP_VIEWPORT_HEIGHT 240

/* Without the large pointer capability a pointer is at most 96 x 96 ([MS-RDPBCGR] 2.2.9.1.1.4.4). */
#define RDP_POINTER_MAX 96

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
	/* Until the app exits: kept in memory only. */
	RDP_CERT_ACCEPT,
	/* Saved on the SD card as well (T13); only when the prompt allows it (can_save). */
	RDP_CERT_ACCEPT_SAVE,
} rdp_cert_decision;

typedef struct {
	bool mismatch; /* name does not match the host */
	u32 problems;  /* RDP_CERT_* (rdp/trust.h), the name mismatch included */
	bool can_save; /* the prompt may offer RDP_CERT_ACCEPT_SAVE */
	bool known;    /* accepted or saved before, but now outside its dates */
	u16 port;
	char host[RDP_HOST_MAX];
	char common_name[RDP_NAME_MAX];
	char subject[RDP_NAME_MAX];
	char issuer[RDP_NAME_MAX];
	char not_before[24];
	char not_after[24];
	char fingerprint[RDP_FINGERPRINT_MAX]; /* SHA-256, colon-separated hex */
} rdp_cert_info;

/*
 * Why a connection ended, in terms the user can act on (T13). The note in
 * rdp_status says more; rdp_failure_title() and rdp_failure_hint() give
 * the words for the screen.
 */
typedef enum {
	RDP_FAILURE_NONE,         /* still running, or a session that ended cleanly */
	RDP_FAILURE_SETUP,        /* the client could not set up the connection */
	RDP_FAILURE_DNS,          /* host name not found */
	RDP_FAILURE_NETWORK,      /* no Wi-Fi, unreachable, timed out, refused */
	RDP_FAILURE_SECURITY,     /* the host would not use NLA */
	RDP_FAILURE_TLS,          /* TLS handshake failed */
	RDP_FAILURE_CERT_REJECTED, /* the user (or a faulty certificate) said no */
	RDP_FAILURE_CERT_CHANGED, /* a different certificate from the one known */
	RDP_FAILURE_PASSWORD,     /* wrong user name or password */
	RDP_FAILURE_LOGON,        /* any other logon refusal: locked, disabled, not allowed */
	RDP_FAILURE_CANCELLED,    /* the user aborted before the session */
	RDP_FAILURE_SERVER,       /* the host ended or refused the session */
	RDP_FAILURE_LOST,         /* the connection dropped */
	RDP_FAILURE_CAPABILITIES, /* the host refused the client's capabilities (T18) */
	RDP_FAILURE_NEEDS_NEW,    /* the host needs the graphics pipeline, and this is not a New 3DS (T18) */
	RDP_FAILURE_OTHER,
	RDP_FAILURE_COUNT,
} rdp_failure;

typedef struct {
	char host[RDP_HOST_MAX];
	u16 port;
	u32 timeout_ms; /* TCP connect */
	u16 width;      /* desktop size asked for in the client core data */
	u16 height;
	bool log_file;  /* FreeRDP's log goes to rdp-wlog.log; otherwise it is off */
	/*
	 * New 3DS only (T18): a host that refuses classic graphics is connected
	 * to again with the graphics pipeline. Otherwise that ends the
	 * connection with RDP_FAILURE_NEEDS_NEW.
	 */
	bool pipeline_allowed;
} rdp_target;

/* "user", "DOMAIN\user" or "user@domain" in user; the domain is split off here. */
typedef struct {
	char user[RDP_USER_MAX];
	char password[RDP_PASSWORD_MAX];
} rdp_credentials;

/* Count, total and worst case of one timed step. */
typedef struct {
	u32 count;
	u64 total_us;
	u32 max_us;
} rdp_timing;

/*
 * Where the connection thread's time goes (T08), since activation. paint
 * contains convert; rx contains paint and copy. decode is paint - convert.
 */
typedef struct {
	rdp_timing rx;      /* freerdp_check_event_handles(): TLS, decompression, parsing, decoding, painting */
	rdp_timing paint;   /* BeginPaint to EndPaint: one update decoded and painted into the surface */
	rdp_timing convert; /* inside paint: FreeRDP's pixel copies and colour conversion (freerdp_image_copy*) */
	rdp_timing copy;    /* EndPaint: the painted rectangles copied into the viewport */
	rdp_timing send;    /* input events sent */
	rdp_timing zoom;    /* the viewport laid out again and filled for a zoom or pan (T10) */
	u32 send_errors;    /* input events FreeRDP refused */
	u32 input_dropped;  /* input events lost to a full queue */
	u32 session_ms;     /* activation to now */
} rdp_perf;

/*
 * Latency probe: the last click or key press sent, and the first update
 * that changed the viewport after it. A rough measure: that update need
 * not be the answer to the input. Times are diag_now_us().
 */
typedef struct {
	u32 id;           /* 0: none yet */
	char what[16];    /* "left click", "key", ... */
	u64 queued_us;    /* main thread queued it */
	u64 sent_us;      /* connection thread sent it */
	u64 update_us;    /* first viewport update after it; 0 while waiting */
	u32 update_seq;   /* that update's viewport_seq */
} rdp_marker;

/* Graphics pipeline codecs (T18), from the surface commands' codec IDs. */
typedef enum {
	RDP_CODEC_UNCOMPRESSED,
	RDP_CODEC_PROGRESSIVE, /* RemoteFX progressive, v1 and v2: what GNOME sends without AVC */
	RDP_CODEC_REMOTEFX,    /* RemoteFX (CAVIDEO) */
	RDP_CODEC_PLANAR,
	RDP_CODEC_CLEARCODEC,
	RDP_CODEC_ALPHA,
	RDP_CODEC_AVC,         /* AVC420 and AVC444: never advertised (T16 deferred them), so refused */
	RDP_CODEC_OTHER,
	RDP_CODEC_COUNT,
} rdp_codec;

typedef struct {
	u32 commands;      /* surface commands */
	u32 errors;        /* of those, the ones FreeRDP could not decode */
	u32 bytes;         /* compressed bytes */
	u32 heap_kept;     /* heap growth across its commands: tiles and buffers the decoder kept */
	rdp_timing decode; /* one surface command decoded into its surface */
} rdp_codec_stats;

/* The graphics pipeline (T18), since its channel opened. */
typedef struct {
	bool open;              /* the rdpgfx channel is open */
	u32 opens;              /* times it opened: twice after a redirection (GNOME's login screen) */
	u32 heap_open;          /* heap when it last opened */
	u32 heap_decoders;      /* heap FreeRDP's pipeline decoders took when it opened */
	u32 heap_peak;          /* sampled around each surface command and frame */
	u32 surfaces;           /* surfaces now */
	u32 surface_bytes;      /* their 32 bpp pixels now */
	u32 surface_bytes_peak;
	u32 frames;             /* EndFrame PDUs */
	rdp_timing frame;       /* StartFrame to EndFrame: the frame's commands, and its copy to the screen */
	u32 fills;              /* solid fills */
	u32 surface_copies;     /* surface to surface */
	u32 cache_copies;       /* surface to cache and cache to surface */
	rdp_codec_stats codec[RDP_CODEC_COUNT];
} rdp_pipeline;

/* What the session negotiated and painted (T07). Counts are since activation. */
typedef struct {
	bool active;            /* GDI surface allocated: the session is painting */
	u16 width;              /* negotiated desktop size (the server's Demand Active) */
	u16 height;
	u8 color_depth;         /* negotiated bits per pixel */
	bool classic;           /* no surface commands and no graphics pipeline negotiated */
	bool pipeline;          /* the graphics pipeline was negotiated (T18) */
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
	/*
	 * Bitmap cache trace (T09): bitmap rectangles received, and of those the
	 * ones whose compressed data repeated one seen recently. The repeats are
	 * what a bitmap cache could have saved.
	 */
	u32 bitmap_rects;
	u32 bitmap_bytes;
	u32 bitmap_repeats;
	u32 bitmap_repeat_bytes;
	u32 snapshots;          /* snapshot sets written to the SD card */
	bool snapshot_pending;
	char snapshot_note[48]; /* the last snapshot's result */
	u32 viewport_seq;       /* updates that changed the viewport (T08) */
	/*
	 * Where the desktop is in the viewport: all of it, scaled down to fit if
	 * it is larger (T08), or a window of it one to one (T10).
	 */
	rdp_layout layout;
	rdp_marker marker;
	rdp_perf perf;
	rdp_pipeline gfx;       /* the graphics pipeline, when negotiated (T18) */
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
	bool cert_changed;      /* rejected as changed: cert holds the new one */
	bool cert_changed_saved; /* the old one is saved on the SD card (not only for this run) */
	char cert_old_fingerprint[RDP_FINGERPRINT_MAX];
	u32 wait_ms;            /* time spent waiting for the user inside the stages */
	char security[32];      /* negotiated protocol, once known */
	u32 connect_ms;         /* start to session, without wait_ms; 0 if not connected */
	bool user_disconnect;   /* the session was ended from the 3DS */
	char state[48];         /* last FreeRDP connection state */
	u32 error;              /* freerdp_get_last_error() at the end */
	char error_name[64];
	char note[96];          /* why the last stage stopped, in our words */
	/*
	 * T18: caps_refused, the host deactivated before its first Demand
	 * Active, refusing the client's capabilities. pipeline, the connection
	 * offers the graphics pipeline: connected to again with it after such a
	 * refusal of classic graphics (pipeline_retry), or straight away to a
	 * host that refused them earlier in this run.
	 */
	bool caps_refused;
	bool pipeline;
	bool pipeline_retry;
	rdp_failure failure;    /* once finished (T13) */
	u32 elapsed_ms;
	rdp_graphics graphics;
} rdp_status;

const char *rdp_stage_name(rdp_stage stage);
/* "progressive", "planar", ... */
const char *rdp_codec_name(rdp_codec codec);

/* "Wrong user name or password" and similar: one line of at most 40 characters. */
const char *rdp_failure_title(rdp_failure failure);
/* What to try next: at most 2 lines of 48 characters, split at '\n'. */
const char *rdp_failure_hint(rdp_failure failure);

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
 * thread between updates. Only while file logging is on, otherwise nothing:
 * a diagnostic, never written unasked (T20).
 */
void rdp_request_snapshot(void);

/* Join the connection thread and free the context. Blocks until it ends. */
void rdp_finish(void);

/* --- Display (T08), main thread ------------------------------------------ */

/*
 * Lock the 400 x 240 RGB565 viewport (row-major, 400 pixels a row) and
 * report the tiles that changed since the last call (T09), the latest
 * viewport_seq and the layout the viewport holds now (T10). NULL without a
 * session; otherwise the caller must call rdp_viewport_release() soon: the
 * connection thread waits for it.
 */
const u16 *rdp_viewport_acquire(rdp_region *changed, u32 *seq, rdp_layout *layout);
void rdp_viewport_release(void);

/*
 * Show the desktop to fit or one to one from desktop pixel (pan_x, pan_y)
 * (T10), kept on the desktop. The connection thread redraws the viewport
 * between updates, marks it all changed, and keeps the zoom across a resize.
 * A new session starts in fit.
 */
void rdp_viewport_zoom(rdp_zoom zoom, int pan_x, int pan_y);

typedef enum {
	RDP_CURSOR_HIDDEN,  /* the host hid it */
	RDP_CURSOR_DEFAULT, /* the system arrow: the client draws its own */
	RDP_CURSOR_SHAPE,
} rdp_cursor_kind;

typedef struct {
	rdp_cursor_kind kind;
	u16 width;
	u16 height;
	u16 hot_x;
	u16 hot_y;
	u32 pixels[RDP_POINTER_MAX * RDP_POINTER_MAX]; /* BGRA32, RDP_POINTER_MAX pixels a row */
} rdp_cursor;

/* Copy the cursor if it changed since *generation (start at 0). True when out was written. */
bool rdp_cursor_get(u32 *generation, rdp_cursor *out);

/* The host moved the pointer since *generation: true, with the position. */
bool rdp_pointer_moved(u32 *generation, u16 *x, u16 *y);

/* --- Input (T08), main thread --------------------------------------------- */

typedef enum {
	RDP_BUTTON_LEFT,
	RDP_BUTTON_RIGHT,
} rdp_button;

typedef enum {
	RDP_KEY_UP,
	RDP_KEY_DOWN,
	RDP_KEY_LEFT,
	RDP_KEY_RIGHT,
	RDP_KEY_ENTER,
	RDP_KEY_COUNT,
} rdp_key;

/*
 * Queued for the connection thread, which sends them in order. Coordinates
 * are desktop pixels. Consecutive moves are merged. False if the queue is
 * full or no session is active. A button or key press (not a repeat) and
 * the first character of a text also start a latency probe (rdp_marker).
 */
bool rdp_input_move(u16 x, u16 y);
bool rdp_input_button(rdp_button button, bool down, u16 x, u16 y);
/* One notch (120) up (positive) or down (negative) per step. */
bool rdp_input_wheel(int steps, u16 x, u16 y);
bool rdp_input_key(rdp_key key, bool down, bool repeat);
/*
 * Any key by its scancode (T12): scan code set 1, plus 0x100 for an
 * extended key, as FreeRDP's RDP_SCANCODE_* values. It is the key's place
 * on the keyboard: the character it makes is up to the host's layout.
 */
bool rdp_input_scancode(u16 scancode, bool down, bool repeat);
/* UTF-8, sent as Unicode key events; '\n' is Enter. Returns the characters queued. */
size_t rdp_input_text(const char *utf8);

const char *rdp_key_name(rdp_key key);

/* --- Lower-screen pointer (T11), main thread ------------------------------ */

/*
 * The Trackpad and Touch tabs (source/ui) move the same pointer as the
 * Circle Pad and hold the same buttons as A and B: a button is down on the
 * host while either holds it. They do nothing unless the desktop is shown;
 * hiding it, the system keyboard and a new session release every button.
 */

/* Trackpad: move the pointer by dx, dy top-screen pixels, in 1/256 pixel, as the Circle Pad does. */
void rdp_touch_move(int dx, int dy);
/* Touch: the pointer to the desktop pixel shown at top-screen pixel (x, y). */
void rdp_touch_point(int x, int y);
/*
 * Touch, one to one: move the window one step left or right (dir_x -1 or
 * 1), up or down, kept on the desktop. False if it could not move.
 */
bool rdp_touch_scroll(int dir_x, int dir_y);
/* Hold or release a button, as A or B held. */
void rdp_touch_button(rdp_button button, bool down);
/* Press and release now, at the pointer; nothing if the button is held already. */
void rdp_touch_click(rdp_button button);

/* Clear a buffer that held a secret; not optimised away. */
void rdp_wipe(void *buffer, size_t size);

/*
 * Top-screen connection probe built on the backend (T05, T06, T07). The main loop
 * hands it the frame's input while it is active. Without FreeRDP in the
 * build (plain `make`) rdp_probe_available() is false and nothing starts.
 * Once the session paints, it shows the desktop on the top screen and
 * turns the 3DS buttons into pointer and keyboard input (T08).
 *
 * T13: it connects to a profile (host, port, user, desktop size) and asks
 * for the password each time. After the connection ends, A connects to the
 * same profile again.
 *
 * T19: with saved passwords on, a profile's saved password is used instead
 * of the keyboard, and a lost session is connected to again on its own a
 * few times. A saved password the host refuses is never retried.
 */
bool rdp_probe_available(void);
const char *rdp_probe_backend(void);
bool rdp_probe_active(void);
void rdp_probe_start(const profile *target, u32 timeout_ms);
/*
 * Returns false once the probe has ended and the caller owns the top
 * screen again (it is cleared: redraw everything).
 */
bool rdp_probe_update(u32 keys_down, u32 keys_held, u32 keys_up);
/* Abort and clean up before the app exits. */
void rdp_probe_shutdown(void);
/*
 * Between connections: stop FreeRDP's log and close rdp-wlog.log, so
 * turning Logging off can delete it (T21). The next rdp_start() with
 * log_file set starts it again.
 */
void rdp_log_release(void);

#endif
