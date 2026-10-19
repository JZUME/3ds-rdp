#ifndef PLATFORM_PLATFORM_H
#define PLATFORM_PLATFORM_H

#include <3ds.h>
#include <stdbool.h>

/*
 * The bottom screen is split: a fixed panel in the first PLATFORM_PANEL_ROWS
 * rows (the RDP session's status, T08), a rule, and the scrolling diag log
 * in the rest.
 */
#define PLATFORM_PANEL_ROWS 9
#define PLATFORM_PANEL_COLS 40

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
 * New 3DS only: 804 MHz and the L2 cache (on by default), or 268 MHz like
 * an Old 3DS. No effect on an Old 3DS, where fast is always false.
 */
void platform_set_fast_cpu(bool fast);
bool platform_fast_cpu(void);
const char *platform_cpu_name(void);

void platform_select_top(void);
void platform_select_bottom(void);
void platform_select_panel(void);

/* Push console text to the LCD now, for output written during a long call. */
void platform_flush_screen(void);

/* How long the last platform_end_frame() spent flushing the framebuffers to memory. */
u32 platform_last_flush_us(void);

#endif
