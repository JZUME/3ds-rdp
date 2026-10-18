/**
 * WinPR: Windows Portable Runtime
 * Nintendo 3DS platform layer, internal interface (3ds-rdp port, not upstream)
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

#ifndef WINPR_LIBWINPR_N3DS_H
#define WINPR_LIBWINPR_N3DS_H

#include <winpr/wtypes.h>
#include <winpr/n3ds.h>

#include <poll.h>

/*
 * WinPR waits on file descriptors with poll(). On the 3DS, poll() is the SOC
 * service's and only accepts sockets, and there is no eventfd, pipe or
 * socketpair. Events and pipes are therefore newlib file descriptors on a
 * private device ("winpr-fd:"): they get real, non-colliding fd numbers,
 * read(), write() and close() work on them through the normal handle table,
 * and winpr_n3ds_poll() answers for them itself, handing only the real
 * sockets to the SOC service. n3ds_wait.c also provides pipe(). See
 * docs/winpr-3ds.md.
 */

/* Create an unsignalled event fd. Returns the fd, or -1 with errno set. */
int winpr_n3ds_event_fd_create(void);

/* Signal / clear an event fd created above. */
BOOL winpr_n3ds_event_fd_set(int fd);
BOOL winpr_n3ds_event_fd_reset(int fd);

/* poll() replacement used by synch/pollset.c. Same contract as poll(). */
int winpr_n3ds_poll(struct pollfd* fds, nfds_t nfds, int timeout);

/*
 * Run the pthread key destructors for the calling thread (n3ds_tls.c).
 * Called by thread/thread.c when a CreateThread() thread finishes, because
 * libctru never runs them.
 */
void winpr_n3ds_tls_thread_exit(void);

#endif /* WINPR_LIBWINPR_N3DS_H */
