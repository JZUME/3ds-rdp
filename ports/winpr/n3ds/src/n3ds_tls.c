/**
 * WinPR: Windows Portable Runtime
 * Nintendo 3DS platform layer: pthread keys (3ds-rdp port, not upstream)
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <winpr/config.h>

#include <errno.h>
#include <stdint.h>
#include <sys/iosupport.h>

#include "n3ds.h"

/*
 * newlib's pthread_key_create(), pthread_setspecific() and friends forward to
 * the __syscall_tls_* hooks, which libctru does not implement, so on the 3DS
 * they fail with ENOSYS (pthread_getspecific() returns NULL). WinPR keeps the
 * current thread, GetLastError() (NtCurrentTeb) and TlsAlloc() slots in
 * pthread keys, and OpenSSL keeps its per-thread DRBGs and error state there.
 *
 * The values live in ELF thread-local storage, which libctru sets up for
 * every thread it creates (including pthreads). Keys are slots in a fixed
 * table; a per-slot generation makes a recycled key read NULL in every
 * thread, as POSIX requires.
 *
 * libctru has no thread-exit hook, so destructors do not run by themselves.
 * WinPR's thread launcher calls winpr_n3ds_tls_thread_exit() when a thread
 * created with CreateThread() finishes (patch 0002); threads created any other
 * way leak their key values.
 */

/* POSIX requires at least 128 (_POSIX_THREAD_KEYS_MAX). */
#define N3DS_TLS_KEYS 128
/* POSIX PTHREAD_DESTRUCTOR_ITERATIONS. */
#define N3DS_TLS_DESTRUCTOR_PASSES 4

typedef void (*tls_destructor)(void*);

static volatile UINT32 s_used[N3DS_TLS_KEYS];
static volatile UINT32 s_generation[N3DS_TLS_KEYS];
static tls_destructor volatile s_destructor[N3DS_TLS_KEYS];

static __thread const void* t_value[N3DS_TLS_KEYS];
static __thread UINT32 t_generation[N3DS_TLS_KEYS];

static BOOL key_valid(uint32_t key)
{
	return (key < N3DS_TLS_KEYS) && __atomic_load_n(&s_used[key], __ATOMIC_ACQUIRE);
}

int __syscall_tls_create(uint32_t* key, void (*destructor)(void*))
{
	for (uint32_t i = 0; i < N3DS_TLS_KEYS; i++)
	{
		UINT32 expected = 0;
		if (!__atomic_compare_exchange_n(&s_used[i], &expected, 1, FALSE, __ATOMIC_ACQ_REL,
		                                 __ATOMIC_RELAXED))
			continue;

		s_destructor[i] = destructor;
		__atomic_add_fetch(&s_generation[i], 1, __ATOMIC_RELEASE);
		*key = i;
		return 0;
	}

	return EAGAIN;
}

int __syscall_tls_set(uint32_t key, const void* value)
{
	if (!key_valid(key))
		return EINVAL;

	t_value[key] = value;
	t_generation[key] = __atomic_load_n(&s_generation[key], __ATOMIC_ACQUIRE);
	return 0;
}

void* __syscall_tls_get(uint32_t key)
{
	if (!key_valid(key))
		return nullptr;

	if (t_generation[key] != __atomic_load_n(&s_generation[key], __ATOMIC_ACQUIRE))
		return nullptr;

	return (void*)t_value[key];
}

int __syscall_tls_delete(uint32_t key)
{
	if (!key_valid(key))
		return EINVAL;

	s_destructor[key] = nullptr;
	__atomic_store_n(&s_used[key], 0, __ATOMIC_RELEASE);
	return 0;
}

void winpr_n3ds_tls_thread_exit(void)
{
	for (int pass = 0; pass < N3DS_TLS_DESTRUCTOR_PASSES; pass++)
	{
		BOOL called = FALSE;

		for (uint32_t key = 0; key < N3DS_TLS_KEYS; key++)
		{
			void* value = __syscall_tls_get(key);
			tls_destructor destructor = s_destructor[key];

			if (!value || !destructor)
				continue;

			t_value[key] = nullptr;
			destructor(value);
			called = TRUE;
		}

		if (!called)
			break;
	}
}
