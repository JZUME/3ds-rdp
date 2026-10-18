/*
 * 3DS compatibility header: dynamic loading.
 *
 * 3DS homebrew is a single static executable with no dynamic loader, so
 * newlib has no <dlfcn.h>. WinPR's LoadLibrary/GetProcAddress (add-ins,
 * optional SSPI modules) is built on these calls. Every load fails with a
 * clear dlerror() text, so callers take their "module not found" paths.
 */
#ifndef RDP3DS_COMPAT_DLFCN_H
#define RDP3DS_COMPAT_DLFCN_H

#include <stddef.h>

#define RTLD_LAZY 0x0001
#define RTLD_NOW 0x0002
#define RTLD_GLOBAL 0x0100
#define RTLD_LOCAL 0x0000
#define RTLD_NOLOAD 0x0004

static inline void* dlopen(const char* file, int mode)
{
	(void)file;
	(void)mode;
	return NULL;
}

static inline void* dlsym(void* handle, const char* name)
{
	(void)handle;
	(void)name;
	return NULL;
}

static inline int dlclose(void* handle)
{
	(void)handle;
	return -1;
}

static inline char* dlerror(void)
{
	return (char*)"dynamic loading is not supported on 3DS";
}

#endif
