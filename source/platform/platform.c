#include "platform/platform.h"

static PrintConsole s_top;
static PrintConsole s_bottom;
static bool s_ready;

bool platform_init(void)
{
	if (s_ready) {
		return true;
	}

	gfxInitDefault();
	consoleInit(GFX_TOP, &s_top);
	consoleInit(GFX_BOTTOM, &s_bottom);
	s_ready = true;
	return true;
}

void platform_exit(void)
{
	if (!s_ready) {
		return;
	}

	gfxExit();
	s_ready = false;
}

bool platform_running(void)
{
	return aptMainLoop();
}

void platform_begin_frame(void)
{
	hidScanInput();
}

void platform_end_frame(void)
{
	gfxFlushBuffers();
	gfxSwapBuffers();
	gspWaitForVBlank();
}

u32 platform_keys_down(void)
{
	return hidKeysDown();
}

u32 platform_keys_held(void)
{
	return hidKeysHeld();
}

bool platform_is_new_3ds(void)
{
	bool is_new = false;
	APT_CheckNew3DS(&is_new);
	return is_new;
}

void platform_select_top(void)
{
	consoleSelect(&s_top);
}

void platform_select_bottom(void)
{
	consoleSelect(&s_bottom);
}

void platform_flush_screen(void)
{
	gfxFlushBuffers();
}
