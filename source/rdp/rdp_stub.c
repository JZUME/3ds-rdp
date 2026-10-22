/*
 * Built instead of the FreeRDP backend by a plain `make`, which does not
 * link FreeRDP. scripts/freerdp-3ds-build.sh builds the real one.
 */
#include "diag/diag.h"
#include "rdp/passwords.h"
#include "rdp/rdp.h"

bool rdp_session_available(void)
{
	return false;
}

const char *rdp_backend_version(void)
{
	return "FreeRDP not linked (plain make)";
}

bool rdp_session_active(void)
{
	return false;
}

void rdp_session_start(const profile *target, u32 timeout_ms)
{
	(void)target;
	(void)timeout_ms;
	diag_logf("rdp: connecting needs scripts/freerdp-3ds-build.sh");
}

bool rdp_session_update(u32 keys_down, u32 keys_held, u32 keys_up)
{
	(void)keys_down;
	(void)keys_held;
	(void)keys_up;
	return false;
}

void rdp_session_shutdown(void)
{
}

void rdp_log_release(void)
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

/* Saved passwords (T19) need OpenSSL: without a connection there is nothing to save. */
bool passwords_supported(void)
{
	return false;
}

void passwords_init(bool enabled, const profile_list *profiles)
{
	(void)profiles;
	if (enabled) {
		diag_logf("passwords: not in this build (plain make)");
	}
}

bool passwords_enabled(void)
{
	return false;
}

bool passwords_enable(bool enabled)
{
	return !enabled;
}

bool passwords_saved(const profile *p)
{
	(void)p;
	return false;
}

password_lookup passwords_get(const profile *p, char *out, size_t size)
{
	(void)p;
	if (size > 0) {
		out[0] = '\0';
	}
	return PASSWORD_NONE;
}

bool passwords_hold(const profile *p, const char *password)
{
	(void)p;
	(void)password;
	return false;
}

bool passwords_holding(void)
{
	return false;
}

bool passwords_commit(void)
{
	return false;
}

void passwords_release(void)
{
}

bool passwords_forget(const profile *p)
{
	(void)p;
	return false;
}
