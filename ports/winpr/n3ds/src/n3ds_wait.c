/**
 * WinPR: Windows Portable Runtime
 * Nintendo 3DS platform layer: event and pipe file descriptors, and poll()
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

#include <winpr/config.h>

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iosupport.h>
#include <unistd.h>

#include <3ds.h>

#include "n3ds.h"

/* Waits with up to this many sockets keep the SOC poll set on the stack. */
#define N3DS_STATIC_SOCKETS 64

/* Bytes a pipe holds before write() returns EAGAIN (POSIX PIPE_BUF is 512). */
#define N3DS_PIPE_SIZE 1024

typedef struct
{
	UINT8 data[N3DS_PIPE_SIZE];
	size_t head;
	size_t length;
	unsigned readers;
	unsigned writers;
} n3ds_pipe;

typedef enum
{
	N3DS_FD_EVENT,
	N3DS_FD_PIPE_READ,
	N3DS_FD_PIPE_WRITE
} n3ds_fd_kind;

/* fileStruct of every fd on the device. */
typedef struct
{
	n3ds_fd_kind kind;
	BOOL signalled;  /* N3DS_FD_EVENT */
	n3ds_pipe* pipe; /* N3DS_FD_PIPE_* */
} n3ds_fd;

static pthread_once_t s_once = PTHREAD_ONCE_INIT;
static int s_device = -1;

/* s_lock guards every n3ds_fd and n3ds_pipe, the counters and s_generation. */
static LightLock s_lock;
/* Broadcast whenever any fd may have become ready; s_generation counts that. */
static CondVar s_cond;
static UINT32 s_generation;
static size_t s_count;
static size_t s_peak;

static volatile UINT32 s_slice_ms = WINPR_N3DS_DEFAULT_POLL_SLICE_MS;

static void notify_locked(void)
{
	s_generation++;
	CondVar_Broadcast(&s_cond);
}

static int device_open(struct _reent* r, void* fileStruct, const char* path, int flags, int mode)
{
	(void)fileStruct;
	(void)path;
	(void)flags;
	(void)mode;
	r->_errno = ENOSYS;
	return -1;
}

static int device_close(struct _reent* r, void* fileStruct)
{
	n3ds_fd* fd = (n3ds_fd*)fileStruct;
	n3ds_pipe* unused = nullptr;
	(void)r;

	LightLock_Lock(&s_lock);
	if (fd->kind == N3DS_FD_PIPE_READ)
		fd->pipe->readers--;
	else if (fd->kind == N3DS_FD_PIPE_WRITE)
		fd->pipe->writers--;
	if (fd->pipe && (fd->pipe->readers == 0) && (fd->pipe->writers == 0))
		unused = fd->pipe;
	s_count--;
	/* The other end of a pipe sees EOF or EPIPE now. */
	notify_locked();
	LightLock_Unlock(&s_lock);

	free(unused);
	return 0;
}

static ssize_t device_write(struct _reent* r, void* fileStruct, const char* ptr, size_t len)
{
	n3ds_fd* fd = (n3ds_fd*)fileStruct;
	ssize_t result = -1;

	LightLock_Lock(&s_lock);
	if (fd->kind == N3DS_FD_EVENT)
	{
		/* Same as the pipe WinPR uses for events on other platforms. */
		fd->signalled = TRUE;
		notify_locked();
		result = (ssize_t)len;
	}
	else if (fd->kind != N3DS_FD_PIPE_WRITE)
		r->_errno = EBADF;
	else if (fd->pipe->readers == 0)
		r->_errno = EPIPE;
	else if (len == 0)
		result = 0;
	else if (fd->pipe->length == N3DS_PIPE_SIZE)
		r->_errno = EAGAIN;
	else
	{
		n3ds_pipe* pipe = fd->pipe;
		const size_t space = N3DS_PIPE_SIZE - pipe->length;
		const size_t n = (len < space) ? len : space;
		for (size_t i = 0; i < n; i++)
			pipe->data[(pipe->head + pipe->length + i) % N3DS_PIPE_SIZE] = (UINT8)ptr[i];
		pipe->length += n;
		notify_locked();
		result = (ssize_t)n;
	}
	LightLock_Unlock(&s_lock);
	return result;
}

static ssize_t device_read(struct _reent* r, void* fileStruct, char* ptr, size_t len)
{
	n3ds_fd* fd = (n3ds_fd*)fileStruct;
	ssize_t result = -1;

	LightLock_Lock(&s_lock);
	if (fd->kind == N3DS_FD_EVENT)
	{
		if (!fd->signalled)
			r->_errno = EAGAIN;
		else
		{
			fd->signalled = FALSE;
			if (len > 0)
				ptr[0] = 1;
			result = (len > 0) ? 1 : 0;
		}
	}
	else if (fd->kind != N3DS_FD_PIPE_READ)
		r->_errno = EBADF;
	else if (fd->pipe->length == 0)
	{
		if (fd->pipe->writers == 0)
			result = 0; /* EOF */
		else
			r->_errno = EAGAIN;
	}
	else
	{
		n3ds_pipe* pipe = fd->pipe;
		const size_t n = (len < pipe->length) ? len : pipe->length;
		for (size_t i = 0; i < n; i++)
			ptr[i] = (char)pipe->data[(pipe->head + i) % N3DS_PIPE_SIZE];
		pipe->head = (pipe->head + n) % N3DS_PIPE_SIZE;
		pipe->length -= n;
		notify_locked();
		result = (ssize_t)n;
	}
	LightLock_Unlock(&s_lock);
	return result;
}

static const devoptab_t s_devoptab = {
	.name = "winpr-fd",
	.structSize = sizeof(n3ds_fd),
	.open_r = device_open,
	.close_r = device_close,
	.write_r = device_write,
	.read_r = device_read,
};

static void n3ds_wait_init(void)
{
	LightLock_Init(&s_lock);
	CondVar_Init(&s_cond);
	s_device = AddDevice(&s_devoptab);
}

static n3ds_fd* get_fd(int fd)
{
	if ((fd < 0) || (s_device < 0))
		return nullptr;

	__handle* handle = __get_handle(fd);
	if (!handle || ((int)handle->device != s_device))
		return nullptr;

	return (n3ds_fd*)handle->fileStruct;
}

/* Allocate a device fd. The caller fills it in and counts it under s_lock. */
static int alloc_fd(n3ds_fd_kind kind, n3ds_pipe* pipe)
{
	pthread_once(&s_once, n3ds_wait_init);
	if (s_device < 0)
	{
		errno = ENODEV;
		return -1;
	}

	const int fd = __alloc_handle(s_device);
	if (fd < 0)
		return -1;

	n3ds_fd* object = get_fd(fd);
	object->kind = kind;
	object->signalled = FALSE;
	object->pipe = pipe;
	return fd;
}

static void count_locked(size_t n)
{
	s_count += n;
	if (s_count > s_peak)
		s_peak = s_count;
}

int winpr_n3ds_event_fd_create(void)
{
	const int fd = alloc_fd(N3DS_FD_EVENT, nullptr);
	if (fd < 0)
		return -1;

	LightLock_Lock(&s_lock);
	count_locked(1);
	LightLock_Unlock(&s_lock);
	return fd;
}

BOOL winpr_n3ds_event_fd_set(int fd)
{
	n3ds_fd* object = get_fd(fd);
	if (!object || (object->kind != N3DS_FD_EVENT))
	{
		errno = EBADF;
		return FALSE;
	}

	LightLock_Lock(&s_lock);
	object->signalled = TRUE;
	notify_locked();
	LightLock_Unlock(&s_lock);
	return TRUE;
}

BOOL winpr_n3ds_event_fd_reset(int fd)
{
	n3ds_fd* object = get_fd(fd);
	if (!object || (object->kind != N3DS_FD_EVENT))
	{
		errno = EBADF;
		return FALSE;
	}

	LightLock_Lock(&s_lock);
	object->signalled = FALSE;
	LightLock_Unlock(&s_lock);
	return TRUE;
}

/*
 * newlib declares pipe() but neither newlib nor libctru implement it. WinPR
 * builds semaphores (synch/semaphore.c) and anonymous pipes (pipe/pipe.c) on
 * it. Writes never block: a full pipe returns EAGAIN.
 */
int pipe(int fds[2])
{
	n3ds_pipe* shared = calloc(1, sizeof(n3ds_pipe));
	if (!shared)
	{
		errno = ENOMEM;
		return -1;
	}

	const int rfd = alloc_fd(N3DS_FD_PIPE_READ, shared);
	if (rfd < 0)
	{
		free(shared);
		return -1;
	}

	const int wfd = alloc_fd(N3DS_FD_PIPE_WRITE, shared);
	if (wfd < 0)
	{
		const int saved = errno;
		/* Not counted yet: undo by hand rather than through close(). */
		__release_handle(rfd);
		free(shared);
		errno = saved;
		return -1;
	}

	LightLock_Lock(&s_lock);
	shared->readers = 1;
	shared->writers = 1;
	count_locked(2);
	LightLock_Unlock(&s_lock);

	fds[0] = rfd;
	fds[1] = wfd;
	return 0;
}

static UINT64 now_ns(void)
{
	return (UINT64)((double)svcGetSystemTick() * (1000000000.0 / SYSCLOCK_ARM11));
}

static int readiness_locked(const n3ds_fd* fd, int events)
{
	int revents = 0;

	switch (fd->kind)
	{
		case N3DS_FD_EVENT:
			if ((events & POLLIN) && fd->signalled)
				revents |= POLLIN;
			if (events & POLLOUT)
				revents |= POLLOUT;
			break;
		case N3DS_FD_PIPE_READ:
			if ((events & POLLIN) && (fd->pipe->length > 0))
				revents |= POLLIN;
			if (fd->pipe->writers == 0)
				revents |= POLLHUP;
			break;
		case N3DS_FD_PIPE_WRITE:
			if (fd->pipe->readers == 0)
				revents |= POLLERR;
			else if ((events & POLLOUT) && (fd->pipe->length < N3DS_PIPE_SIZE))
				revents |= POLLOUT;
			break;
		default:
			break;
	}

	return revents;
}

/*
 * Fill revents for the device fds and count the ready ones. Socket entries
 * are left alone. Call with s_lock held.
 */
static int scan_locked(struct pollfd* fds, nfds_t nfds)
{
	int ready = 0;

	for (nfds_t i = 0; i < nfds; i++)
	{
		const n3ds_fd* fd = get_fd(fds[i].fd);
		if (!fd)
			continue;

		fds[i].revents = readiness_locked(fd, fds[i].events);
		if (fds[i].revents)
			ready++;
	}

	return ready;
}

int winpr_n3ds_poll(struct pollfd* fds, nfds_t nfds, int timeout)
{
	struct pollfd staticSockets[N3DS_STATIC_SOCKETS];
	nfds_t staticMap[N3DS_STATIC_SOCKETS];
	struct pollfd* sockets = staticSockets;
	nfds_t* map = staticMap;
	nfds_t nsockets = 0;
	int result = -1;

	pthread_once(&s_once, n3ds_wait_init);

	if (nfds > N3DS_STATIC_SOCKETS)
	{
		sockets = calloc(nfds, sizeof(*sockets));
		map = calloc(nfds, sizeof(*map));
		if (!sockets || !map)
		{
			errno = ENOMEM;
			goto out;
		}
	}

	for (nfds_t i = 0; i < nfds; i++)
	{
		fds[i].revents = 0;
		if ((fds[i].fd < 0) || get_fd(fds[i].fd))
			continue;

		sockets[nsockets] = fds[i];
		map[nsockets] = i;
		nsockets++;
	}

	const BOOL infinite = (timeout < 0);
	const UINT64 deadline = infinite ? 0 : now_ns() + (UINT64)timeout * 1000000ULL;

	for (;;)
	{
		UINT64 remaining = 0;
		if (!infinite)
		{
			const UINT64 now = now_ns();
			remaining = (now < deadline) ? (deadline - now) : 0;
		}

		LightLock_Lock(&s_lock);
		int ready = scan_locked(fds, nfds);

		if (nsockets == 0)
		{
			if (ready || (!infinite && (remaining == 0)))
			{
				LightLock_Unlock(&s_lock);
				result = ready;
				goto out;
			}

			/* Device fds only: sleep until one may have changed or the time is up. */
			const UINT32 generation = s_generation;
			while (generation == s_generation)
			{
				if (infinite)
					CondVar_Wait(&s_cond, &s_lock);
				else if (CondVar_WaitTimeout(&s_cond, &s_lock, (s64)remaining) != 0)
					break;
			}
			LightLock_Unlock(&s_lock);
			continue;
		}
		LightLock_Unlock(&s_lock);

		/*
		 * With sockets in the set, poll them for at most one slice, then come
		 * back to the device fds. Never block in the SOC service while a device
		 * fd is already ready.
		 */
		int wait = 0;
		if (!ready)
		{
			const UINT64 slice = (UINT64)s_slice_ms * 1000000ULL;
			const UINT64 ns = (infinite || (remaining > slice)) ? slice : remaining;
			wait = (int)((ns + 999999ULL) / 1000000ULL);
		}

		const int status = poll(sockets, nsockets, wait);
		if (status < 0)
		{
			if (errno == EINTR)
				continue;
			goto out;
		}

		for (nfds_t i = 0; i < nsockets; i++)
			fds[map[i]].revents = sockets[i].revents;

		ready += status;
		if (ready || (!infinite && (remaining == 0)))
		{
			result = ready;
			goto out;
		}
	}

out:
	if (sockets != staticSockets)
		free(sockets);
	if (map != staticMap)
		free(map);
	return result;
}

void winpr_n3ds_set_poll_slice(UINT32 milliseconds)
{
	if (milliseconds < 1)
		milliseconds = 1;
	if (milliseconds > 1000)
		milliseconds = 1000;
	s_slice_ms = milliseconds;
}

UINT32 winpr_n3ds_get_poll_slice(void)
{
	return s_slice_ms;
}

size_t winpr_n3ds_fd_count(void)
{
	pthread_once(&s_once, n3ds_wait_init);
	LightLock_Lock(&s_lock);
	const size_t count = s_count;
	LightLock_Unlock(&s_lock);
	return count;
}

size_t winpr_n3ds_fd_peak(void)
{
	pthread_once(&s_once, n3ds_wait_init);
	LightLock_Lock(&s_lock);
	const size_t peak = s_peak;
	LightLock_Unlock(&s_lock);
	return peak;
}
