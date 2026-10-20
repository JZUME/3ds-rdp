#ifndef UI_UI_KEYBOARD_H
#define UI_UI_KEYBOARD_H

/*
 * The lower-screen PC keyboard (T12). Private to source/ui/: ui.c owns the
 * screen and hands it the touches while the Keyboard tab is shown.
 */

#include <3ds.h>
#include <stdbool.h>

/* Below the tab bar: the rest of the lower screen. */
void keyboard_draw(u16 *fb, int top);

/* A touch began, moved or held (a key repeats), or ended. Coordinates are screen pixels. */
void keyboard_touch_start(int x, int y, int top, u64 now_ms);
void keyboard_touch_held(int x, int y, u64 now_ms);
void keyboard_touch_end(void);

/* The tab was left with a key down: release it, keep the modifiers. */
void keyboard_cancel(void);

void keyboard_enable(bool enabled);
bool keyboard_enabled(void);
void keyboard_used(void);

/* Changes whenever something drawn would change: the keyboard, or the modifiers in the tab bar. */
u32 keyboard_generation(void);

/*
 * The modifiers for the tab bar: up to four names ("Ctrl", ...), each
 * latched (for one key) or locked. Returns how many.
 */
typedef struct {
	const char *name;
	bool locked;
} keyboard_modifier;

int keyboard_modifiers(keyboard_modifier out[4]);

#endif
