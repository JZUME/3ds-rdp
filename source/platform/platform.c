#include <stdio.h>
#include <string.h>

#include "platform/platform.h"

static PrintConsole s_top;
static PrintConsole s_panel;
static PrintConsole s_bottom;
static bool s_ready;
static bool s_fast_cpu;
static const char *s_model = "unknown model";
static u32 s_flush_us;
/* Where the bottom consoles print while the keyboard has the screen. */
static u16 s_bottom_hidden[PLATFORM_BOTTOM_WIDTH * PLATFORM_BOTTOM_HEIGHT];
static bool s_bottom_is_hidden;

static u32 ticks_to_us(u64 ticks)
{
	return (u32)(ticks / (SYSCLOCK_ARM11 / 1000000));
}

/* Read once: the model is what a test result is recorded against (T14). */
static void read_model(void)
{
	static const char *const names[] = { "Old 3DS", "Old 3DS XL", "New 3DS", "Old 2DS", "New 3DS XL",
		"New 2DS XL" };
	u8 model;

	if (R_FAILED(cfguInit())) {
		return;
	}
	if (R_SUCCEEDED(CFGU_GetSystemModel(&model)) && model < sizeof(names) / sizeof(names[0])) {
		s_model = names[model];
	}
	cfguExit();
}

bool platform_init(void)
{
	if (s_ready) {
		return true;
	}

	gfxInitDefault();
	consoleInit(GFX_TOP, &s_top);

	/* Tab bar, panel, log: each console scrolls only inside its own window. */
	consoleInit(GFX_BOTTOM, &s_panel);
	consoleSetWindow(&s_panel, 1, PLATFORM_TAB_ROWS + 1, PLATFORM_PANEL_COLS, PLATFORM_PANEL_ROWS + 1);
	consoleInit(GFX_BOTTOM, &s_bottom);
	consoleSetWindow(&s_bottom, 1, PLATFORM_TAB_ROWS + PLATFORM_PANEL_ROWS + 2, PLATFORM_PANEL_COLS,
		30 - PLATFORM_TAB_ROWS - PLATFORM_PANEL_ROWS - 1);
	/* Each consoleInit() clears the whole screen, so the rule goes in last. */
	consoleSelect(&s_panel);
	printf("\x1b[%d;1H%s", PLATFORM_PANEL_ROWS + 1, "----------------------------------------");
	consoleSelect(&s_bottom);

	/* The Settings tab picks the CPU speed (268 MHz unless it is changed). */
	platform_set_fast_cpu(false);
	read_model();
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

const char *platform_model_name(void)
{
	return s_model;
}

u8 platform_wifi_bars(void)
{
	return osGetWifiStrength();
}

/* Only the low 20 bits count. Any app can ask for any salt: this only keeps the value apart from other apps' hashes. */
#define SECRET_SALT 0x3D5DBu

bool platform_console_secret(u8 out[PLATFORM_SECRET_SIZE])
{
	u64 hash = 0;
	bool ok;

	if (R_FAILED(cfguInit())) {
		return false;
	}
	ok = R_SUCCEEDED(CFGU_GenHashConsoleUnique(SECRET_SALT, &hash)) && hash != 0;
	cfguExit();
	for (int i = 0; i < PLATFORM_SECRET_SIZE; i++) {
		out[i] = ok ? (u8)(hash >> (8 * i)) : 0;
	}
	/* Not optimised away: the compiler cannot see the caller is done with it. */
	*(volatile u64 *)&hash = 0;
	return ok;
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

u16 *platform_bottom_framebuffer(void)
{
	u16 width = 0;
	u16 height = 0;
	u16 *fb = (u16 *)gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &width, &height);

	if (fb == NULL || width != PLATFORM_BOTTOM_HEIGHT || height != PLATFORM_BOTTOM_WIDTH ||
		gfxGetScreenFormat(GFX_BOTTOM) != GSP_RGB565_OES) {
		return NULL;
	}
	return fb;
}

void platform_bottom_console_hidden(bool hidden)
{
	u16 *fb = platform_bottom_framebuffer();

	if (hidden == s_bottom_is_hidden || fb == NULL) {
		return;
	}
	s_bottom_is_hidden = hidden;
	if (hidden) {
		memcpy(s_bottom_hidden, fb, sizeof(s_bottom_hidden));
		s_panel.frameBuffer = s_bottom_hidden;
		s_bottom.frameBuffer = s_bottom_hidden;
	} else {
		memcpy(fb, s_bottom_hidden, sizeof(s_bottom_hidden));
		s_panel.frameBuffer = fb;
		s_bottom.frameBuffer = fb;
	}
}

void platform_flush_screen(void)
{
	gfxFlushBuffers();
}
