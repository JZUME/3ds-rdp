/*
 * Built instead of the FreeRDP backend by a plain `make`, which does not
 * link FreeRDP. scripts/freerdp-3ds-build.sh builds the real one.
 */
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
