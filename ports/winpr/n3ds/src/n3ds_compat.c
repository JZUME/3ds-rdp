/**
 * WinPR: Windows Portable Runtime
 * Nintendo 3DS platform layer: missing C library entry points
 * (3ds-rdp port, not upstream)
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

#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <netdb.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

/*
 * The 3DS has no services or protocols database (see the compat <netdb.h>).
 * WinPR's _getservbyname() and friends wrap these; every lookup fails.
 */

struct servent* getservbyname(const char* name, const char* proto)
{
	(void)name;
	(void)proto;
	errno = ENOENT;
	return NULL;
}

struct servent* getservbyport(int port, const char* proto)
{
	(void)port;
	(void)proto;
	errno = ENOENT;
	return NULL;
}

struct protoent* getprotobyname(const char* name)
{
	(void)name;
	errno = ENOENT;
	return NULL;
}

struct protoent* getprotobynumber(int proto)
{
	(void)proto;
	errno = ENOENT;
	return NULL;
}

/*
 * Declared by newlib but not implemented for the 3DS. A 3DS homebrew
 * application is a single process run by no particular user.
 */

/* WinPR's WaitForSingleObject() on process handles. There are no child processes. */
pid_t waitpid(pid_t pid, int* status, int options)
{
	(void)pid;
	(void)status;
	(void)options;
	errno = ECHILD;
	return -1;
}

/*
 * WinPR's CreateFile() emulates share modes and LockFile() with flock().
 * Nothing else can open the file at the same time, so locking always
 * succeeds; share modes are not enforced between handles of this process.
 */
int flock(int fd, int operation)
{
	(void)fd;
	(void)operation;
	return 0;
}

/* OpenSSL's CRYPTO_aligned_alloc(). newlib's memalign() memory is free()able. */
int posix_memalign(void** memptr, size_t alignment, size_t size)
{
	if ((alignment == 0) || ((alignment & (alignment - 1)) != 0) || ((alignment % sizeof(void*)) != 0))
		return EINVAL;

	void* p = memalign(alignment, size);
	if (!p)
		return ENOMEM;

	*memptr = p;
	return 0;
}

/* OpenSSL's OPENSSL_issetugid(): never set-uid, so environment variables are trusted. */
uid_t getuid(void)
{
	return 0;
}

uid_t geteuid(void)
{
	return 0;
}

gid_t getgid(void)
{
	return 0;
}

gid_t getegid(void)
{
	return 0;
}
