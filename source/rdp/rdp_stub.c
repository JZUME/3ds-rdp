/*
 * Built instead of the FreeRDP backend by a plain `make`, which does not
 * link FreeRDP. scripts/freerdp-3ds-build.sh builds the real one.
 */
#include <string.h>

#include "diag/diag.h"
#include "rdp/rdp.h"

bool rdp_probe_available(void)
{
	return false;
}

const char *rdp_probe_backend(void)
{
	return "FreeRDP not linked (plain make)";
}

bool rdp_probe_active(void)
{
	return false;
}

void rdp_probe_start(const profile *target, u32 timeout_ms)
{
	(void)target;
	(void)timeout_ms;
	diag_logf("RDP probe needs scripts/freerdp-3ds-build.sh");
}

bool rdp_probe_update(u32 keys_down, u32 keys_held, u32 keys_up)
{
	(void)keys_down;
	(void)keys_held;
	(void)keys_up;
	return false;
}

void rdp_probe_shutdown(void)
{
}

bool rdp_input_scancode(u16 scancode, bool down, bool repeat)
{
	(void)scancode;
	(void)down;
	(void)repeat;
	return false;
}

/* The lower-screen pointer (T11): no desktop to point at. */
void rdp_touch_move(int dx, int dy)
{
	(void)dx;
	(void)dy;
}

void rdp_touch_point(int x, int y)
{
	(void)x;
	(void)y;
}

bool rdp_touch_scroll(int dir_x, int dir_y)
{
	(void)dir_x;
	(void)dir_y;
	return false;
}

void rdp_touch_button(rdp_button button, bool down)
{
	(void)button;
	(void)down;
}

void rdp_touch_click(rdp_button button)
{
	(void)button;
}

/* The system keyboard over a desktop that is never shown. */
void rdp_screen_suspend(void)
{
}

void rdp_screen_restore(void)
{
}

/* The clipboard (T15): no session, no channel. */
void rdp_clip_get(rdp_clip_status *out)
{
	memset(out, 0, sizeof(*out));
}

bool rdp_clip_offer(const char *utf8)
{
	(void)utf8;
	return false;
}

bool rdp_clip_fetch(void)
{
	return false;
}

size_t rdp_clip_text(char *out, size_t size)
{
	if (size > 0) {
		out[0] = '\0';
	}
	return 0;
}

void rdp_clip_clear(void)
{
}
