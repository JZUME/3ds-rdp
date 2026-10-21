#ifndef PLATFORM_PLATFORM_H
#define PLATFORM_PLATFORM_H

#include <3ds.h>
#include <stdbool.h>

/*
 * The bottom screen is split: a tab bar in the first PLATFORM_TAB_ROWS rows
 * (source/ui, T12), then a fixed panel of PLATFORM_PANEL_ROWS rows (the RDP
 * session's status, T08), a rule, and the scrolling diag log in the rest.
 */
#define PLATFORM_TAB_ROWS 3
#define PLATFORM_PANEL_ROWS 9
#define PLATFORM_PANEL_COLS 40

/* The bottom screen in pixels; its framebuffer is rotated like the top one's. */
#define PLATFORM_BOTTOM_WIDTH 320
#define PLATFORM_BOTTOM_HEIGHT 240

bool platform_init(void);
void platform_exit(void);

bool platform_running(void);
void platform_begin_frame(void);
void platform_end_frame(void);

u32 platform_keys_down(void);
u32 platform_keys_held(void);
u32 platform_keys_up(void);
bool platform_is_new_3ds(void);

/*
 * New 3DS only: 804 MHz and the L2 cache, or 268 MHz like an Old 3DS (the
 * default; the Settings tab changes it). No effect on an Old 3DS, where
 * fast is always false.
 */
void platform_set_fast_cpu(bool fast);
bool platform_fast_cpu(void);
const char *platform_cpu_name(void);

/* The console model from the system settings, such as "New 2DS XL" or "Old 3DS XL" (T14). */
const char *platform_model_name(void);
/* The Wi-Fi signal in bars, 0 to 3, as the HOME Menu shows it (T14). */
u8 platform_wifi_bars(void);

/*
 * A secret unique to this console and the same every time (T19): the key
 * for saved passwords is derived from it. CFGU_GenHashConsoleUnique()
 * with this app's salt: a hash of the console's LocalFriendCodeSeed that
 * no file on the SD card holds. False if the cfg service will not give
 * it. The caller clears out after use; never log it.
 */
#define PLATFORM_SECRET_SIZE 8
bool platform_console_secret(u8 out[PLATFORM_SECRET_SIZE]);

/*
 * Around a system keyboard that takes a password (T19; the gap T06 left).
 * libctru's swkbdInputText() hands the text back through a block it gets
 * from memalign(0x1000, ...) and frees without clearing. While this is on,
 * that block is remembered and cleared before it is freed: the link wraps
 * memalign() and free() (secret_input.c, the Makefile). Turning it off
 * says whether a block was cleared since it was turned on. Main thread.
 */
bool platform_secret_input(bool on);

void platform_select_top(void);
void platform_select_bottom(void);
void platform_select_panel(void);

/*
 * Hidden: the panel and the log go on printing into an off-screen copy of
 * the bottom screen, so the screen is free for the keyboard (T12). Shown:
 * that copy is put back on the screen, the log whole and up to date.
 */
void platform_bottom_console_hidden(bool hidden);
/* RGB565, 240 pixels a column, 320 columns; NULL if it is not that. */
u16 *platform_bottom_framebuffer(void);

/* Push console text to the LCD now, for output written during a long call. */
void platform_flush_screen(void);

/* How long the last platform_end_frame() spent flushing the framebuffers to memory. */
u32 platform_last_flush_us(void);

#endif
