/*
 * Input for the FreeRDP backend (T08): pointer, wheel and keyboard events
 * queued by the main thread and sent by the connection thread.
 *
 * Only the connection thread calls FreeRDP. Whether a SOC call on one
 * thread delays another thread's send() on the same socket is still open
 * (docs/winpr-3ds.md), and FreeRDP's transport is driven from that thread
 * anyway. The main thread queues an event and sets s_event, which
 * rdp_client.c adds to the session's wait; the connection thread then
 * sends everything queued, in order, before it reads the next update.
 *
 * Threads: rdp_input_reset() runs on the main thread before a connection
 * starts; rdp_input_flush() on the connection thread; the rdp_input_*()
 * queueing calls on the main thread. s_lock guards the queue.
 */
#include <string.h>

/* <3ds.h> (through diag.h) must come before WinPR: see docs/winpr-3ds.md. */
#include "diag/diag.h"
#include "rdp_graphics.h"
#include "rdp_input.h"

#include <winpr/synch.h>
#include <freerdp/input.h>
#include <freerdp/scancode.h>

/* A typed text of up to 128 characters is two events a character. */
#define QUEUE_MAX 384

/* Sent per batch; the lock is not held while FreeRDP sends. */
#define BATCH_MAX 32

/* One notch of a mouse wheel ([MS-RDPBCGR] 2.2.8.1.1.3.1.1.3). */
#define WHEEL_NOTCH 120

typedef enum {
	EVENT_MOUSE,
	EVENT_KEY,
	EVENT_UNICODE,
} event_type;

typedef struct {
	event_type type;
	bool repeat;
	u16 flags;  /* PTR_FLAGS_* or, for EVENT_UNICODE, KBD_FLAGS_RELEASE */
	u16 x;
	u16 y;
	u32 code;   /* RDP scancode or UTF-16 code unit */
	bool down;  /* EVENT_KEY */
	const char *marker; /* starts a latency probe when sent */
	u64 queued_us;
} input_event;

static CRITICAL_SECTION s_lock;
static bool s_ready;
static bool s_open;
static HANDLE s_event;
static input_event s_queue[QUEUE_MAX];
static size_t s_head;
static size_t s_count;
/* Refusals are logged a few times per session, not once per typed character. */
static u32 s_refused;

#define REFUSED_LOG_MAX 5

static const struct {
	u32 scancode;
	const char *name;
} s_keys[RDP_KEY_COUNT] = {
	[RDP_KEY_UP] = { RDP_SCANCODE_UP, "Up" },
	[RDP_KEY_DOWN] = { RDP_SCANCODE_DOWN, "Down" },
	[RDP_KEY_LEFT] = { RDP_SCANCODE_LEFT, "Left" },
	[RDP_KEY_RIGHT] = { RDP_SCANCODE_RIGHT, "Right" },
	[RDP_KEY_ENTER] = { RDP_SCANCODE_RETURN, "Enter" },
};

const char *rdp_key_name(rdp_key key)
{
	return key < RDP_KEY_COUNT ? s_keys[key].name : "?";
}

bool rdp_input_reset(void)
{
	if (!s_ready) {
		InitializeCriticalSection(&s_lock);
		s_event = CreateEventA(NULL, TRUE, FALSE, NULL);
		if (s_event == NULL) {
			DeleteCriticalSection(&s_lock);
			return false;
		}
		s_ready = true;
	}

	EnterCriticalSection(&s_lock);
	s_head = 0;
	s_count = 0;
	s_open = false;
	s_refused = 0;
	ResetEvent(s_event);
	LeaveCriticalSection(&s_lock);
	return true;
}

void rdp_input_open(bool open)
{
	if (!s_ready) {
		return;
	}

	EnterCriticalSection(&s_lock);
	s_open = open;
	if (!open) {
		s_head = 0;
		s_count = 0;
	}
	LeaveCriticalSection(&s_lock);
}

HANDLE rdp_input_event(void)
{
	return s_event;
}

void rdp_input_wake(void)
{
	if (s_ready) {
		SetEvent(s_event);
	}
}

/* Caller holds s_lock. */
static input_event *last_locked(void)
{
	return s_count == 0 ? NULL : &s_queue[(s_head + s_count - 1) % QUEUE_MAX];
}

static bool push(const input_event *event)
{
	bool ok = false;
	input_event *last;

	if (!s_ready) {
		return false;
	}

	EnterCriticalSection(&s_lock);
	last = last_locked();
	if (!s_open) {
		ok = false;
	} else if (event->type == EVENT_MOUSE && event->flags == PTR_FLAGS_MOVE && last != NULL &&
		last->type == EVENT_MOUSE && last->flags == PTR_FLAGS_MOVE) {
		/* Not sent yet: only the newest position matters. */
		last->x = event->x;
		last->y = event->y;
		ok = true;
	} else if (s_count < QUEUE_MAX) {
		s_queue[(s_head + s_count) % QUEUE_MAX] = *event;
		s_queue[(s_head + s_count) % QUEUE_MAX].queued_us = diag_now_us();
		s_count++;
		ok = true;
	}
	if (ok) {
		SetEvent(s_event);
	}
	LeaveCriticalSection(&s_lock);

	if (!ok && s_open) {
		rdp_graphics_input_dropped();
	}
	return ok;
}

bool rdp_input_move(u16 x, u16 y)
{
	input_event event = { .type = EVENT_MOUSE, .flags = PTR_FLAGS_MOVE, .x = x, .y = y };

	return push(&event);
}

bool rdp_input_button(rdp_button button, bool down, u16 x, u16 y)
{
	input_event event = { .type = EVENT_MOUSE, .x = x, .y = y };

	event.flags = (button == RDP_BUTTON_RIGHT ? PTR_FLAGS_BUTTON2 : PTR_FLAGS_BUTTON1) | (down ? PTR_FLAGS_DOWN : 0);
	if (down) {
		event.marker = button == RDP_BUTTON_RIGHT ? "right click" : "left click";
	}
	return push(&event);
}

bool rdp_input_wheel(int steps, u16 x, u16 y)
{
	input_event event = { .type = EVENT_MOUSE, .x = x, .y = y, .marker = "wheel" };
	bool ok = true;

	/* The rotation is 9-bit two's complement: the sign is PTR_FLAGS_WHEEL_NEGATIVE. */
	event.flags = steps > 0 ? (u16)(PTR_FLAGS_WHEEL | WHEEL_NOTCH)
				: (u16)(PTR_FLAGS_WHEEL | PTR_FLAGS_WHEEL_NEGATIVE | ((0x100 - WHEEL_NOTCH) & 0xFF));
	for (int i = steps < 0 ? -steps : steps; i > 0 && ok; i--) {
		ok = push(&event);
		event.marker = NULL;
	}
	return ok;
}

/* rdp_input_scancode() takes FreeRDP's own encoding of the extended keys. */
_Static_assert(RDP_SCANCODE_UP == (0x100 | 0x48), "RDP_SCANCODE_* is no longer set 1 plus KBDEXT");

bool rdp_input_scancode(u16 scancode, bool down, bool repeat)
{
	input_event event = { .type = EVENT_KEY, .down = down, .repeat = down && repeat, .code = scancode };

	if (down && !repeat) {
		event.marker = "key";
	}
	return push(&event);
}

bool rdp_input_key(rdp_key key, bool down, bool repeat)
{
	if (key >= RDP_KEY_COUNT) {
		return false;
	}
	return rdp_input_scancode((u16)s_keys[key].scancode, down, repeat);
}

/* Decode one UTF-8 sequence; invalid bytes become U+FFFD. Returns the bytes used. */
static size_t utf8_next(const unsigned char *s, u32 *out)
{
	u32 c = s[0];
	size_t n;

	if (c < 0x80) {
		*out = c;
		return 1;
	}
	if ((c & 0xE0) == 0xC0) {
		n = 2;
		c &= 0x1F;
	} else if ((c & 0xF0) == 0xE0) {
		n = 3;
		c &= 0x0F;
	} else if ((c & 0xF8) == 0xF0) {
		n = 4;
		c &= 0x07;
	} else {
		*out = 0xFFFD;
		return 1;
	}
	for (size_t i = 1; i < n; i++) {
		if ((s[i] & 0xC0) != 0x80) {
			*out = 0xFFFD;
			return i;
		}
		c = (c << 6) | (s[i] & 0x3F);
	}
	*out = c > 0x10FFFF ? 0xFFFD : c;
	return n;
}

static bool push_unicode(u16 unit, const char *marker)
{
	input_event event = { .type = EVENT_UNICODE, .code = unit, .marker = marker };

	if (!push(&event)) {
		return false;
	}
	event.flags = KBD_FLAGS_RELEASE;
	event.marker = NULL;
	return push(&event);
}

size_t rdp_input_text(const char *utf8)
{
	const unsigned char *p = (const unsigned char *)utf8;
	const char *marker = "text";
	size_t sent = 0;

	while (*p != '\0') {
		u32 c;
		bool ok;

		p += utf8_next(p, &c);
		if (c == '\r') {
			continue;
		}
		if (c == '\n') {
			ok = rdp_input_key(RDP_KEY_ENTER, true, false) && rdp_input_key(RDP_KEY_ENTER, false, false);
		} else if (c >= 0x10000) {
			/* Outside the BMP: a UTF-16 surrogate pair, one event each. */
			c -= 0x10000;
			ok = push_unicode((u16)(0xD800 | (c >> 10)), marker) && push_unicode((u16)(0xDC00 | (c & 0x3FF)), NULL);
		} else {
			ok = push_unicode((u16)c, marker);
		}
		if (!ok) {
			break;
		}
		marker = NULL;
		sent++;
	}
	return sent;
}

static bool send_event(rdpInput *input, const input_event *event)
{
	switch (event->type) {
	case EVENT_MOUSE:
		return freerdp_input_send_mouse_event(input, event->flags, event->x, event->y);
	case EVENT_KEY:
		return freerdp_input_send_keyboard_event_ex(input, event->down, event->repeat, event->code);
	case EVENT_UNICODE:
		return freerdp_input_send_unicode_keyboard_event(input, event->flags, (UINT16)event->code);
	}
	return false;
}

void rdp_input_flush(rdpContext *context)
{
	input_event batch[BATCH_MAX];
	size_t count;

	do {
		EnterCriticalSection(&s_lock);
		count = s_count < BATCH_MAX ? s_count : BATCH_MAX;
		for (size_t i = 0; i < count; i++) {
			batch[i] = s_queue[(s_head + i) % QUEUE_MAX];
		}
		s_head = (s_head + count) % QUEUE_MAX;
		s_count -= count;
		if (s_count == 0) {
			ResetEvent(s_event);
		}
		LeaveCriticalSection(&s_lock);

		for (size_t i = 0; i < count; i++) {
			u64 start = diag_now_us();
			bool ok = send_event(context->input, &batch[i]);
			u64 end = diag_now_us();

			rdp_graphics_time_send((u32)(end - start), ok);
			if (ok && batch[i].marker != NULL) {
				rdp_graphics_marker_sent(batch[i].marker, batch[i].queued_us, end);
			} else if (!ok && ++s_refused <= REFUSED_LOG_MAX) {
				diag_logf("rdp input: %s event 0x%04X refused",
					batch[i].type == EVENT_MOUSE ? "mouse" : (batch[i].type == EVENT_KEY ? "key" : "unicode"),
					(unsigned)(batch[i].type == EVENT_MOUSE ? batch[i].flags : batch[i].code));
			}
		}
	} while (count == BATCH_MAX);
}
