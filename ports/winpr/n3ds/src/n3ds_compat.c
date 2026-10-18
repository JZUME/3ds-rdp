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
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/termios.h>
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

/* FreeRDP's terminal passphrase prompt (compat <sys/termios.h>). There is no terminal. */
int tcgetattr(int fd, struct termios* termios_p)
{
	(void)fd;
	(void)termios_p;
	errno = ENOTTY;
	return -1;
}

int tcsetattr(int fd, int optional_actions, const struct termios* termios_p)
{
	(void)fd;
	(void)optional_actions;
	(void)termios_p;
	errno = ENOTTY;
	return -1;
}

void cfmakeraw(struct termios* termios_p)
{
	termios_p->c_lflag &= ~(tcflag_t)(ECHO | ECHONL | ICANON | ISIG);
}

/*
 * FreeRDP's askpass and terminal password prompts (libfreerdp/utils/
 * passphrase.c). There are no processes and no controlling terminal; the
 * client never uses these prompts.
 */
FILE* popen(const char* command, const char* type)
{
	(void)command;
	(void)type;
	errno = ENOSYS;
	return NULL;
}

int pclose(FILE* stream)
{
	(void)stream;
	errno = ECHILD;
	return -1;
}

/* An empty name: opening it fails, so the prompt gives up. */
char* ctermid(char* s)
{
	static char none[1];

	if (s)
	{
		s[0] = '\0';
		return s;
	}
	return none;
}

/* FreeRDP's certificate store sets 077 around file creation. FAT on sdmc has no modes. */
mode_t umask(mode_t mask)
{
	(void)mask;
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
