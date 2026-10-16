#ifndef PLATFORM_PLATFORM_H
#define PLATFORM_PLATFORM_H

#include <3ds.h>
#include <stdbool.h>

bool platform_init(void);
void platform_exit(void);

bool platform_running(void);
void platform_begin_frame(void);
void platform_end_frame(void);

u32 platform_keys_down(void);
u32 platform_keys_held(void);
bool platform_is_new_3ds(void);

void platform_select_top(void);
void platform_select_bottom(void);

#endif
