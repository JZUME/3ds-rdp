/*
 * The system keyboard's shared memory, cleared before it is freed while a
 * password is typed (platform_secret_input(), T19). The Makefile links with
 * --wrap=memalign,--wrap=free, so every memalign() and free() in the app,
 * libctru and the libraries comes here first. Outside a password prompt
 * this is one comparison each.
 *
 * swkbdInputText() (libctru 2.x, source/applets/swkbd.c) makes one
 * memalign(0x1000, size) for the block it shares with the keyboard applet,
 * converts the text out of it, and frees it. That is the only page-aligned
 * allocation made between platform_secret_input(true) and (false): the
 * prompt runs on the main thread before any connection thread starts.
 */
#include <stddef.h>
#include <stdint.h>

#include "platform/platform.h"

#define SHARED_ALIGN 0x1000

void *__real_memalign(size_t alignment, size_t size);
void __real_free(void *ptr);
void *__wrap_memalign(size_t alignment, size_t size);
void __wrap_free(void *ptr);

static volatile bool s_armed;
static void *volatile s_block;
static volatile size_t s_size;
static volatile bool s_cleared;

bool platform_secret_input(bool on)
{
	bool cleared = s_cleared;

	s_armed = on;
	s_cleared = false;
	/* Freed by now; a prompt that failed before allocating leaves nothing to forget. */
	s_block = NULL;
	s_size = 0;
	return !on && cleared;
}

void *__wrap_memalign(size_t alignment, size_t size)
{
	void *ptr = __real_memalign(alignment, size);

	if (s_armed && alignment == SHARED_ALIGN && ptr != NULL && s_block == NULL) {
		s_size = size;
		s_block = ptr;
	}
	return ptr;
}

void __wrap_free(void *ptr)
{
	if (ptr != NULL && ptr == s_block) {
		volatile uint8_t *p = ptr;

		for (size_t i = 0; i < s_size; i++) {
			p[i] = 0;
		}
		s_block = NULL;
		s_size = 0;
		s_cleared = true;
	}
	__real_free(ptr);
}
