/**
 * WinPR: Windows Portable Runtime
 * Nintendo 3DS platform layer (3ds-rdp port, not upstream)
 *
 * Copied into winpr/include/winpr/ by scripts/winpr-3ds-build.sh.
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

#ifndef WINPR_N3DS_H
#define WINPR_N3DS_H

#include <winpr/winpr.h>
#include <winpr/wtypes.h>

#if defined(__3DS__)

#ifdef __cplusplus
extern "C"
{
#endif

	/** Default upper bound, in ms, for one SOC poll() call inside a wait. */
#define WINPR_N3DS_DEFAULT_POLL_SLICE_MS 10

	/**
	 * Waits that include sockets call the SOC service's poll() for at most
	 * this many milliseconds at a time, then re-check WinPR events and
	 * pipes. It bounds how late a SetEvent() is noticed by such a wait, and
	 * how late socket readiness is noticed if poll() does not return early.
	 * Waits on events and pipes only do not use it; they wake as soon as one
	 * becomes ready.
	 * Values are clamped to 1..1000.
	 */
	WINPR_API void winpr_n3ds_set_poll_slice(UINT32 milliseconds);
	WINPR_API UINT32 winpr_n3ds_get_poll_slice(void);

	/**
	 * Number of platform file descriptors currently open: one per WinPR event
	 * and two per pipe (semaphores use one pipe each). Sockets and files are
	 * not counted. For leak checks.
	 */
	WINPR_API size_t winpr_n3ds_fd_count(void);

	/** Highest winpr_n3ds_fd_count() seen since start-up. */
	WINPR_API size_t winpr_n3ds_fd_peak(void);

#ifdef __cplusplus
}
#endif

#endif /* __3DS__ */

#endif /* WINPR_N3DS_H */
