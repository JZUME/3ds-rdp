#include <stdio.h>

#include "platform/platform.h"

static PrintConsole s_top;
static PrintConsole s_panel;
static PrintConsole s_bottom;
static bool s_ready;
static bool s_fast_cpu;
static u32 s_flush_us;

static u32 ticks_to_us(u64 ticks)
{
	return (u32)(ticks / (SYSCLOCK_ARM11 / 1000000));
}

bool platform_init(void)
{
	if (s_ready) {
		return true;
	}

	gfxInitDefault();
	consoleInit(GFX_TOP, &s_top);

	/* Panel above, log below: each console scrolls only inside its own window. */
	consoleInit(GFX_BOTTOM, &s_panel);
	consoleSetWindow(&s_panel, 1, 1, PLATFORM_PANEL_COLS, PLATFORM_PANEL_ROWS + 1);
	consoleInit(GFX_BOTTOM, &s_bottom);
	consoleSetWindow(&s_bottom, 1, PLATFORM_PANEL_ROWS + 2, PLATFORM_PANEL_COLS, 30 - PLATFORM_PANEL_ROWS - 1);
	/* Each consoleInit() clears the whole screen, so the rule goes in last. */
	consoleSelect(&s_panel);
	printf("\x1b[%d;1H%s", PLATFORM_PANEL_ROWS + 1, "----------------------------------------");
	consoleSelect(&s_bottom);

	platform_set_fast_cpu(true);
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
	u64 start = svcGetSystemTick();

	gfxFlushBuffers();
	s_flush_us = ticks_to_us(svcGetSystemTick() - start);
	gfxSwapBuffers();
	gspWaitForVBlank();
}

u32 platform_last_flush_us(void)
{
	return s_flush_us;
}

u32 platform_keys_down(void)
{
	return hidKeysDown();
}

u32 platform_keys_held(void)
{
	return hidKeysHeld();
}

u32 platform_keys_up(void)
{
	return hidKeysUp();
}

bool platform_is_new_3ds(void)
{
	bool is_new = false;
	APT_CheckNew3DS(&is_new);
	return is_new;
}

void platform_set_fast_cpu(bool fast)
{
	if (!platform_is_new_3ds()) {
		s_fast_cpu = false;
		return;
	}
	/* libctru applies it again when the app comes back from the HOME Menu. */
	s_fast_cpu = fast;
	osSetSpeedupEnable(fast);
}

bool platform_fast_cpu(void)
{
	return s_fast_cpu;
}

const char *platform_cpu_name(void)
{
	if (!platform_is_new_3ds()) {
		return "268 MHz (Old 3DS)";
	}
	return s_fast_cpu ? "804 MHz + L2" : "268 MHz, no L2";
}

void platform_select_top(void)
{
	consoleSelect(&s_top);
}

void platform_select_bottom(void)
{
	consoleSelect(&s_bottom);
}

void platform_select_panel(void)
{
	consoleSelect(&s_panel);
}

void platform_flush_screen(void)
{
	gfxFlushBuffers();
}
