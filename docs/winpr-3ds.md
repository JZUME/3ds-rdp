# WinPR on 3DS (T04)

**Status:** The WinPR subset FreeRDP needs, and OpenSSL 3.5.9 under it, cross-compile with devkitARM and link into a test `.3dsx` (`tests/winpr-3ds`) that exercises the primitives below. On a New 2DS XL every non-socket test passes, and 20 repeated rounds show no heap or fd growth ([results](#hardware-results)). **The two socket tests have not run yet**: the echo endpoint refused the connection, so the SOC `poll()` wake-up behaviour and the default poll slice are still open.
**Date:** 18 October 2026
**Issue:** [T04](https://github.com/soup-bowl/3ds-rdp/issues/4)
**Scope:** The [required WinPR primitives](freerdp-audit.md#required-winpr-primitives-t04-scope) from the T03 audit: time, synchronisation, threads, sockets, entropy and crypto, files and paths. No FreeRDP protocol code is built yet (T05).

## Build

```sh
./scripts/winpr-3ds-build.sh
```

Run it in the devkitARM toolchain: the `devkitpro/devkitarm` image (as CI and the Codespace use), or a `3ds-dev` install with `DEVKITPRO`/`DEVKITARM` set. It also needs `git`, `cmake` ≥ 3.13, `perl`, `python3` and `make`; `ninja` is used when present.

1. Fetches the same pinned FreeRDP and OpenSSL commits as the [desktop reference build](freerdp-audit.md#reproducing-the-desktop-reference-build) into `.freerdp/src/`, and refuses checkouts that are modified or at another commit.
2. Cross-builds a static OpenSSL with the audit's `OPENSSL_CONFIG_OPTIONS`, the `3ds-arm` Configure target in [`ports/openssl/3ds.conf`](../ports/openssl/3ds.conf) and `--with-rand-seed=getrandom`. No OpenSSL source is patched.
3. Exports `winpr/` and `cmake/` from the pristine FreeRDP checkout into `.freerdp/3ds/src/freerdp`, applies [`ports/winpr/patches/`](../ports/winpr/patches) and copies in the platform module from [`ports/winpr/n3ds/`](../ports/winpr/n3ds).
4. Configures **WinPR alone** (`winpr/` is its own CMake project) with devkitPro's `3DS.cmake` and [`cmake/winpr-3ds.cmake`](../cmake/winpr-3ds.cmake), which loads the T03 profile and adds the 3DS overrides. Builds and installs `libwinpr3.a` under `.freerdp/3ds/install/winpr`.
5. Links `tests/winpr-3ds/winpr-test.3dsx`, checks that the [weakly referenced symbols](#linking-against-the-3ds-build) were forced in, and prints the configure results, library sizes and a `--gc-sections` size report.

A clean run, including both clones, takes about 65 s on a 4-core container, most of it OpenSSL; OpenSSL is reused while its options and Configure target are unchanged. CI runs it as the first step of the T05 build ([`scripts/freerdp-3ds-build.sh`](../scripts/freerdp-3ds-build.sh), workflow [`.github/workflows/freerdp-3ds.yml`](../.github/workflows/freerdp-3ds.yml)) whenever the port, the profile, the scripts or the app code change, and uploads the test `.3dsx`, its map file and the report.

### Result (devkitARM r68, GCC 16.1.0, libctru 2.7.0)

| Measure | Value |
| --- | --- |
| `libwinpr3.a` / `libcrypto.a` / `libssl.a` | 4,811,578 / 5,818,860 / 930,426 bytes (static archives, with debug info) |
| `winpr-test.3dsx` | 1,652,100 bytes |
| `winpr-test.elf` text / data / bss | 1,568,332 / 10,628 / 22,172 bytes |
| WinPR code and data retained in the test | 74,284 bytes (of which the 3DS module is 6,292) |
| `libcrypto.a` retained in the test | 1,143,933 bytes |
| String literals, all objects | 139,736 bytes (merged by `ld`, cannot be attributed) |

These are the test binary's figures, not FreeRDP's. The test pulls in most of OpenSSL's provider and DRBG code through `winpr_RAND()` and the digests; TLS itself is not linked yet. `freerdp-size-report.py` now reports merged string literals on their own line; see [the audit](freerdp-audit.md#retained-modules) for what that changed.

## Configure results

`WinPR` probes with `try_compile` executables linked by devkitARM, so these are real results for newlib + libctru. The script prints the full list. The ones that matter:

| Probe | Result | Note |
| --- | --- | --- |
| `WINPR_HAVE_POLL_H` | **forced on** | `3DS.cmake` does not set `UNIX`, so WinPR skips this probe and would fall back to `select()`. libctru has `poll()`, which the platform module wraps. Set in `cmake/winpr-3ds.cmake`. |
| `WINPR_HAVE_SYS_EVENTFD_H`, `WINPR_HAVE_SYS_TIMERFD_H`, `WINPR_HAVE_PIPE2` | no | No eventfd, timerfd or pipe in newlib/libctru. See [platform module](#platform-module). |
| `WINPR_HAVE_PTHREAD_MUTEX_TIMEDLOCK` | no | WinPR uses its own fallback (see [limitations](#limitations-and-missing-apis)). |
| `WINPR_HAVE_TM_GMTOFF` | no | newlib's `struct tm` has neither `tm_gmtoff` nor `tm_zone` (patch 0003). |
| `WINPR_HAVE_SYSLOG_H`, `WINPR_HAVE_EXECINFO_H`, `WINPR_HAVE_GETPWUID_R`, `WINPR_HAVE_GETLOGIN_R`, `WINPR_HAVE_SYS_XATTR_H`, `WINPR_HAVE_AIO_H` | no | As the audit expected. The code paths behind them are skipped. |
| `WINPR_HAVE_STRNDUP`, `WINPR_HAVE_STRNSTR`, `WINPR_HAVE_STRERROR_R`, `WINPR_HAVE_UNWIND_H` | yes | `USE_UNWIND` is off in the profile, so `unwind.h` is unused. |
| `TIMER_CREATE` (POSIX timers) | no | No waitable timer implementation; see limitations. |
| `CMAKE_POSITION_INDEPENDENT_CODE`, `CMAKE_INTERPROCEDURAL_OPTIMIZATION` | **forced off** | FreeRDP defaults both on. `.3dsx` code is linked at a fixed address, and LTO hides objects from the size report. |

## Platform module

New files only, under [`ports/winpr/n3ds/`](../ports/winpr/n3ds). The build copies `src/` to `winpr/libwinpr/n3ds/` (added to `WINPR_CORE` by patch 0002) and `public/winpr/n3ds.h` to `winpr/include/winpr/`.

### Events, pipes and waits (`n3ds_wait.c`)

WinPR waits on file descriptors with `poll()`: every waitable handle (event, thread, semaphore, socket event) reports an fd, and `WaitForMultipleObjects` polls them together. On the 3DS, `poll()` is the SOC service's and only accepts sockets, and there is no `eventfd`, `pipe` or `socketpair`.

- **Events and pipes are newlib file descriptors on a private device** (`winpr-fd:`, registered with `AddDevice`). They come from the same handle table as files and sockets, so their numbers never collide with a socket's, and `read`, `write` and `close` work on them. One lock and one condition variable cover all of them.
- **Events:** patch 0002 points `winpr_event_init/set/reset` at the module. An event is a flag; `SetEvent` sets it and wakes every waiter.
- **`pipe()`:** newlib declares it but nothing implements it on the 3DS. The module implements it as a 1 KiB ring buffer with EOF and `EPIPE`. WinPR builds semaphores and anonymous pipes on `pipe()`, so both work unpatched. Writes never block; a full pipe returns `EAGAIN`.
- **`winpr_n3ds_poll()`** replaces `poll()` in `synch/pollset.c` (patch 0002). It answers for device fds itself and passes only sockets to the SOC service:
  - device fds only: sleeps on the condition variable, so a wait on events, threads or semaphores wakes as soon as one is signalled;
  - with sockets: calls the SOC `poll()` for at most one **slice** (default 10 ms, `winpr_n3ds_set_poll_slice()`), then re-checks the device fds, until something is ready or the timeout ends. It never blocks in the SOC service while a device fd is already ready.

The slice bounds how late a `SetEvent` (for example FreeRDP's abort event) ends a wait that includes the transport socket. It also bounds how late socket data is noticed **if** the SOC `poll()` does not return early when data arrives. T02 found that it does not return early when a connect completes; whether it does for readable data on a connected socket is exactly what the `echo` test measures. FreeRDP's transport waits on its socket event plus other events, so this decides the input-to-display floor. Pick the default from the hardware figures.

### Thread-local keys (`n3ds_tls.c`)

newlib's `pthread_key_create`, `pthread_setspecific` and `pthread_getspecific` forward to `__syscall_tls_*` hooks, which libctru does not implement. Out of the box they fail with `ENOSYS` and `pthread_getspecific` returns `NULL`. In WinPR that breaks `CreateThread`, `GetCurrentThread`, `TlsAlloc` and `GetLastError`/`SetLastError` (kept in a per-thread TEB). In OpenSSL it breaks the per-thread DRBGs and error queue. None of this shows at link time: libsysbase's references are weak.

The module implements the hooks with ELF thread-local storage, which libctru sets up for every thread it creates, pthreads included. There are 128 keys, and a per-key generation makes a recycled key read `NULL` everywhere. libctru has no thread-exit hook, so key destructors run only for threads started with WinPR's `CreateThread` (patch 0002 calls `winpr_n3ds_tls_thread_exit()` at the end of WinPR's thread launcher). Every FreeRDP thread is created that way.

### Entropy (`n3ds_entropy.c`)

newlib's `getentropy()` calls `_getentropy_r()`, which neither newlib nor libctru define for the 3DS. The module defines it on the **PS service** (`PS_GenerateRandomBytes`), with the **SSL service** (`sslcGenerateRandomData`, what devkitPro's mbedTLS uses) as a fallback. If both fail it returns `EIO`. OpenSSL is configured with `--with-rand-seed=getrandom`, whose seed source calls `getentropy()`. `winpr_RAND()` uses OpenSSL's DRBG, so all randomness has the system service as its seed. There is no fallback to a weak source: without the services, `RAND_bytes` fails.

### Missing C library entry points (`n3ds_compat.c`, `include/`)

| Item | Provided as | Used by |
| --- | --- | --- |
| `include/sys/un.h` | `struct sockaddr_un`, `AF_UNIX` = 1, which the SOC service rejects | WinPR named pipes, FreeRDP's Unix-socket connect (not used by the client) |
| `include/dlfcn.h` | `dlopen` always fails with a clear `dlerror()` | `LoadLibrary`: add-ins and custom SSPI modules |
| `include/netinet/in.h` | `#include_next` plus `struct in6_addr`, `struct sockaddr_in6` (28 bytes, matching libctru's `sockaddr_storage`) | WinPR and FreeRDP address formatting |
| `include/netdb.h` | `#include_next` plus `struct servent`/`protoent` and their lookups | WinPR `_getservbyname()` and friends |
| `getservbyname`, `getservbyport`, `getprotobyname`, `getprotobynumber` | always fail | as above |
| `waitpid` | `ECHILD` | `WaitForSingleObject` on process handles |
| `flock` | always succeeds | `CreateFile` share modes, `LockFile` |
| `posix_memalign` | newlib `memalign` | OpenSSL `CRYPTO_aligned_alloc` |
| `getuid`, `geteuid`, `getgid`, `getegid` | 0 | OpenSSL `OPENSSL_issetugid` |

T05 added `sys/termios.h`, `net/if.h`, `sys/socket.h` (`SO_KEEPALIVE`), `IPV6_V6ONLY`, `popen`/`pclose`/`ctermid` and `umask` for FreeRDP; see [freerdp-3ds.md](freerdp-3ds.md#c-library-additions-portswinprn3ds).

The compat headers must be found before libctru's include directory, which the toolchain adds with `-isystem`, so they are passed with `-I`. WinPR is also built with `-D__LINUX_ERRNO_EXTENSIONS__`, which makes newlib define `ESHUTDOWN`, `EUSERS` and the other errno names WinPR's winsock maps.

## Upstream deviations

Every change to FreeRDP's files, as applied by `scripts/winpr-3ds-build.sh`. All are against `winpr/`; nothing outside WinPR is touched. **Upstreamable** means the change is useful to FreeRDP as it stands; **3DS only** changes reference the platform module or `__3DS__`.

| Patch | File | Change | Reason | Upstream |
| --- | --- | --- | --- | --- |
| 0001 | `winpr/CMakeLists.txt` | `include(FindFeature)` in the standalone branch | Standalone WinPR configure fails: `find_feature` is used before it is defined. Affects every platform. | Upstreamable (bug) |
| 0002 | `winpr/libwinpr/CMakeLists.txt` | Add the `n3ds` module when `NINTENDO_3DS` | Platform layer | 3DS only |
| 0002 | `synch/event.c` | Event init/set/reset use the module on `__3DS__`; `winpr_event_init_from_fd` no longer copies a borrowed fd into `fds[1]` there | No eventfd or pipe. On non-eventfd platforms the copy means closing a `CreateFileDescriptorEvent` event also closes the borrowed fd. | 3DS only (the `fds[1]` point is worth reporting) |
| 0002 | `synch/pollset.c` | `poll` → `winpr_n3ds_poll` on `__3DS__` | SOC `poll()` only takes sockets | 3DS only |
| 0002 | `thread/thread.c` | Thread launcher calls `winpr_n3ds_tls_thread_exit()` on `__3DS__` | libctru runs no pthread key destructors | 3DS only |
| 0003 | `crt/string.c` | `GetLine` uses its portable loop on `__3DS__` | newlib for 3DS exports only `__getline` | 3DS only (could become a `getline` probe) |
| 0003 | `timezone/timezone.c`, `TimeZoneIanaAbbrevMap.c` | Without `WINPR_HAVE_TM_GMTOFF`, derive the UTC offset with `mktime`/`gmtime_r` and use `tzname[]` for the zone abbreviation | newlib has no `tm_gmtoff`/`tm_zone`. WinPR already probes `WINPR_HAVE_TM_GMTOFF` but never used it. | Upstreamable |
| 0003 | `file/file.c` | `futimens` path also requires `UTIME_OMIT` | newlib declares `futimens` but not `UTIME_OMIT` | Upstreamable |
| 0003 | `synch/timer.c` | Timer-queue thread priority only with `_POSIX_PRIORITY_SCHEDULING` and `_POSIX_THREAD_PRIORITY_SCHEDULING` | newlib hides `sched_get_priority_max` and `pthread_attr_setschedpolicy` without them | Upstreamable |
| 0003 | `thread/thread.c` | `GetCurrentThreadId` only folds the upper 32 bits when `uintptr_t` is wider than 32 bits | `ptid >> 32` on a 32-bit `uintptr_t` is undefined behaviour (GCC warns) | Upstreamable (bug on 32-bit) |
| 0004 | `comm/CMakeLists.txt`, `file/generic.c` | Serial-port module not built on 3DS, its `CreateFile` handler not registered | No termios or serial ports | 3DS only |
| 0004 | `handle/handle.c` | `winpr_set_cloexec` succeeds without doing anything on `__3DS__` | No `exec()`, and `fcntl()` only takes sockets. Without this, **every `CreateFile` on `sdmc:` fails.** | 3DS only |
| 0004 | `include/winpr/winsock.h`, `winsock/winsock.c` | No `<net/if.h>`; `WSAIoctl` returns `WSAEOPNOTSUPP`; WinPR's `closesocket` not declared or defined | No interface ioctls on SOC. libctru's `<sys/socket.h>` already declares `int closesocket(int)`, which conflicts with WinPR's `closesocket(SOCKET)`; libctru's does the same thing. | 3DS only |

The patches total about 110 changed lines. The rest of the port is new files: `ports/winpr/n3ds/` (platform module and compat headers), `ports/openssl/3ds.conf` and `cmake/winpr-3ds.cmake`.

## Linking against the 3DS build

[`ports/winpr/winpr-3ds.mk`](../ports/winpr/winpr-3ds.mk) carries the flags; the test Makefile includes it, and the T05 app build should too.

- **Force the weakly referenced symbols in.** OpenSSL references `getentropy` only weakly, and newlib's pthread keys reference `__syscall_tls_*` only weakly. A weak reference does not pull an object out of an archive, so without `-Wl,--undefined=...` for each of them the binary still links, but has no entropy source and no thread-local keys. `winpr-3ds-build.sh` checks the linked test for all six and fails the build otherwise.
- **Link WinPR and OpenSSL as a group** (`--start-group -lwinpr3 -lssl -lcrypto --end-group`): OpenSSL needs C library functions that the WinPR module supplies.
- **Include `<3ds.h>` before any WinPR header.** libctru's error applet has an `ERROR_SUCCESS` enumerator; WinPR's `#define ERROR_SUCCESS 0` turns it into a syntax error if WinPR comes first.
- Put the compat include directory before libctru's, and build with `-D__LINUX_ERRNO_EXTENSIONS__`, as for WinPR itself.

## Coverage of the required primitives

| T04 area | 3DS implementation | Test |
| --- | --- | --- |
| Time: `winpr_GetTickCount64(NS)`, `winpr_GetUnixTimeNS`, `Sleep`, `USleep`, `GetTimeZoneInformation` and friends | Upstream on libctru's `clock_gettime` and `nanosleep`. UTC offset derived without `tm_gmtoff` (0003). | `time` |
| Synchronisation: events, `WaitForSingleObject(Ex)`, `WaitForMultipleObjects(Ex)`, critical sections, `InitOnceExecuteOnce`, interlocked, `Get/SetLastError` | Events and waits on the module. Critical sections, once and interlocked are upstream on pthreads and GCC atomics. Last error needs the TLS keys. | `event`, `waitmul`, `wake`, `once`, `threads` |
| Threading: `CreateThread`, `ExitThread`, `GetCurrentProcessId`, TLS | Upstream on newlib pthreads, which are libctru threads. Keys from the module. | `threads`, `tls`, `mutex` |
| Mutexes and semaphores | Mutexes upstream (pthread mutex). Semaphores on the module's `pipe()`. | `mutex`, `sem` |
| Thread pool | Builds unchanged. Only RemoteFX, progressive and YUV use it, and the 3DS client does not advertise them. | not tested |
| Sockets: `_socket`/`_connect`/`_send`/`_recv`/`closesocket`/`_ioctlsocket`, `WSACreateEvent`, `WSAEventSelect`, `WSAGetLastError` | Upstream winsock on libctru sockets. `WSAEventSelect` attaches the socket fd to the event, so waits see a real socket and use the SOC `poll()` slices. | `sockwait`, `echo` |
| Entropy and crypto: `winpr_RAND`, `winpr_Digest*`, `winpr_HMAC*`, `winpr_RC4*`, internal MD4 | OpenSSL 3.5.9 cross-build, seeded through `getentropy()` from the PS service. MD4 and RC4 are WinPR's internal copies. | `entropy`, `crypto` |
| Files, paths, environment: `CreateFile`, `ReadFile`, `WriteFile`, `winpr_PathMakePath`, `winpr_PathFileExists`, `winpr_DeleteFile`, `GetKnownPath`, `GetComputerNameExA`, `GetEnvironmentVariableA` | Upstream on libctru's sdmc device, with `winpr_set_cloexec` as a no-op (0004). | `files`, `env` |
| Registry | Upstream. With no `.reg` file the calls fail softly. | `env` (logged) |
| Dynamic loading | `dlopen` always fails (compat `dlfcn.h`) | `env` |
| Logging (`WLog`) | Upstream file appender on sdmc | `wlog` |

## Limitations and missing APIs

These are compiled-in behaviours of the port, found while building. None of them blocks T05 as far as the build shows, but they must be kept in mind.

| Item | Effect | For T05 |
| --- | --- | --- |
| **Paths must not start with `sdmc:`** for WinPR's path helpers. `PathMakePathA` only accepts paths beginning with `/`. | `winpr_PathMakePath("sdmc:/…")` fails. `/3ds/3ds-rdp/…` works, because libctru resolves paths without a device against sdmc. | Set `FreeRDP_ConfigPath` to `/3ds/3ds-rdp`, not `sdmc:/3ds/3ds-rdp` (the audit's runtime settings table is updated). |
| **pthreads run at priority 0x3F on core 0 with a 32 KiB stack** (libctru defaults for `pthread_create`). 0x3F is lower than the main thread's usual 0x30. | WinPR threads only get the CPU while the main thread blocks or sleeps, and deep call chains may overflow 32 KiB. | Keep the UI loop blocking on `gspWaitForVBlank`, pass explicit `dwStackSize` to FreeRDP threads, and measure stack use. |
| **No waitable timers** (`CreateWaitableTimer`, `SetWaitableTimer`) | No timerfd or POSIX timers; `SetWaitableTimer` fails with "os specific implementation is missing". | The FreeRDP client does not use them. |
| **Auto-reset events behave like manual-reset ones** | Upstream WinPR on every non-Windows platform; it logs "auto-reset events not yet implemented". | Unchanged by this port. |
| **Timed waits on a contended mutex** use WinPR's `pthread_mutex_timedlock` fallback, which sleeps for the whole remaining timeout on the first failed try | Late wake-ups for `WaitForSingleObject(mutex, n)`. | The client path does not wait on WinPR mutexes. |
| **TLS destructors** only run for `CreateThread` threads | Other threads leak their OpenSSL and TEB per-thread data when they exit. | Create every thread through WinPR. |
| **`flock` always succeeds** | Share modes and `LockFile` are not enforced between handles in this process. | Single process; harmless for the certificate store. |
| **Unix-domain sockets and named pipes** compile but fail at run time | `socket(AF_UNIX)` is rejected by the SOC service. | Not used by the client. |
| **No interface enumeration, service or protocol database** | `WSAIoctl(SIO_GET_INTERFACE_LIST)` and `_getservbyname()` and friends fail. | Not used by FreeRDP. |
| **No processes or dynamic loading** | `waitpid` returns `ECHILD`, `LoadLibrary` returns `NULL`. | Static add-ins only, as the audit planned. |
| **Time zones**: newlib has no zone database, only POSIX `TZ` strings, and the 3DS clock is local time | `GetTimeZoneInformation` reports UTC unless `TZ` holds a POSIX rule. | Set the client time zone explicitly. |
| **Pipes hold 1 KiB** and never block on write | A semaphore with more than 1024 outstanding counts fails `ReleaseSemaphore`. | Not used by the client. |
| **One handle table of 1024 fds** (libsysbase `MAX_HANDLES`) for files, sockets, events and pipes | Each WinPR event, thread and semaphore costs one or two. | The `repeat` test watches the module's fd count. |
| **SOC calls from different threads** | Unknown whether a thread blocked in a SOC `poll()` slice delays another thread's `send()` on the same SOC session. | Measure in T05 once the transport has its own thread. |

## Test binary

`tests/winpr-3ds` builds `winpr-test.3dsx` from its own `main.c` and `winpr_tests.c`, plus the app's `source/platform` (console, SOC start-up, the T02 bounded connect, now also exposed as `net_tcp_connect`) and `source/diag` (SD log with heap figures). It logs to `sdmc:/3ds/3ds-rdp/winpr-test.log`. WinPR's own messages go to `winpr-wlog.log` next to it.

| Button | Action |
| --- | --- |
| **A** | Run every test once |
| **R** | Run 20 rounds and check for growth |
| **X** | Set the echo endpoint host (port in the config file, default 3390) |
| **Y** | Cycle the poll slice: 1, 5, 10, 20, 50 ms |
| **START** | Exit |

The endpoint lives in `sdmc:/3ds/3ds-rdp/winpr-test.cfg` (`host=`, `port=`). Without a host the two socket tests are skipped.

| Test | Checks | Pass when |
| --- | --- | --- |
| `time` | `Sleep(20)` against the system tick, `GetTickCount64`, `winpr_GetTickCount64NS`, Unix time, `GetTimeZoneInformation` | 20–40 ms, ticks move, zone call succeeds |
| `event` | Manual-reset set/reset, `WaitForSingleObject` with 0 and 30 ms timeouts | Right results; 30 ms wait lasts 29–60 ms |
| `waitmul` | `WaitForMultipleObjects` any/all over three events | Returns the set index; wait-all times out until all are set |
| `wake` | Another thread sets an event after 20 ms, ten times | All wake; worst `SetEvent` → wake under 20 ms |
| `threads` | Four threads × 1000 interlocked and critical-section increments, `SetLastError` per thread, exit codes, wait-all join | Exact counts, per-thread last error, main's last error untouched |
| `tls` | `TlsAlloc`/`TlsSetValue`/`TlsGetValue` across threads, recycled key | Values are per thread; recycled key reads NULL |
| `mutex` | Two threads × 200 increments under `CreateMutex`; a contended 20 ms wait | Count 400; contended wait times out |
| `sem` | Counts, and a release from another thread | Correct counts; waiter wakes |
| `once` | `InitOnceExecuteOnce` twice | Callback ran once |
| `entropy` | `getentropy`, two `winpr_RAND` calls, `RAND_status` | All succeed, non-zero, different |
| `crypto` | Known answers: SHA-256, MD5, MD4 (internal), HMAC-MD5 (RFC 2104), RC4 | All match |
| `files` | `winpr_PathMakePath` with and without `sdmc:`, 4 KiB `CreateFile`/`WriteFile`/`ReadFile`, exists, delete, remove directories | Plain-path variant works and data round-trips |
| `env` | Computer name, `GetKnownPath(HOME/TEMP)`, a registry read, `LoadLibrary` | `LoadLibrary` fails; the rest is logged for T05 |
| `wlog` | One message through WLog's file appender | `winpr-wlog.log` grows |
| `sockwait` | Connected socket (T02 bounded connect) attached with `WSAEventSelect`: idle 50 ms wait on socket + event; event set from another thread after 20 ms | Idle wait times out on time; event ends the wait within one slice + 20 ms |
| `echo` | 20 one-byte round trips through the echo endpoint, alternating a direct SOC `poll()` and `WaitForMultipleObjects` | All round trips complete. The figures are the result. |
| `repeat` (after **R**) | Heap after round 2 against the last round; module fds open after each round | Heap grows by at most 16 KiB; no fds left |

Round 1 is a warm-up for growth purposes: WinPR, WLog and OpenSSL allocate their global state on first use.

## Hardware test procedure

1. Build (or download the CI artifact) and copy `tests/winpr-3ds/winpr-test.3dsx` to `sdmc:/3ds/`.
2. On a PC on the same network, start the echo endpoint:

   ```sh
   python3 scripts/tcp-endpoint.py --echo --port 3390
   ```

   Check that it prints `listening on 0.0.0.0:3390 (echo)` and keeps running. From another machine on the LAN (not the PC itself), `nc <pc-ip> 3390` should connect and echo what you type. If that fails, allow inbound TCP 3390 in the PC's firewall (`sudo ufw allow 3390/tcp`, or allow Python through Windows Defender Firewall for private networks). While the 3DS test runs, the endpoint prints one `echoing` line per connection; if none appear, the 3DS never reached it.
3. Launch **3DS RDP WinPR test** from the Homebrew Launcher, press **X** and enter the PC's address.
4. Press **A** once and check the bottom screen for `FAIL` lines.
5. Press **R** for the 20-round run and wait for the `repeat` line.
6. Press **Y** to change the poll slice and repeat **A**, at least for 1 ms and 50 ms, to see how `sockwait` and `echo` follow the slice.
7. Exit with **START** and copy `winpr-test.log` and `winpr-wlog.log` from `sdmc:/3ds/3ds-rdp/`. Record the results below.

The logs contain no credentials: the test never asks for any.

## Hardware results

New Nintendo 2DS XL, 18 October 2026, test 0.0.9 from the PR's CI build. It is a New-family console (same CPU, memory and system services as the New 3DS; `APT_CheckNew3DS` reports it as New). There is no Old-family console available, so Old 3DS/2DS results stay open, as the technical basis already treats Old-model support as a separate goal.

**Run 1:** one round (**A**) and the 20-round repeat (**R**), poll slice 10 ms. 14 of 16 tests passed in every round. `sockwait` and `echo` failed at connect because nothing accepted the connection (see below), so the socket figures are still missing.

| Item | New 2DS XL |
| --- | --- |
| Non-socket tests (14) | **All pass, all 21 rounds** |
| `time` | `Sleep(20)` 20,036–20,041 µs; tick +20 ms |
| `event` | 30 ms timeout took 30,062–30,072 µs |
| `wake`: SetEvent → wake (event-only wait), avg / max | 46–51 µs / 62 µs worst |
| `sem`: cross-thread release → wake | 56–78 µs |
| `threads` | 4 × 1000 increments in 8.5–9.7 ms, per-thread last error correct |
| `tls`, `once`, `waitmul`, `mutex` | pass every round |
| `entropy`: services available | `ps+sslc`; `getentropy`, `winpr_RAND` and `RAND_status` all succeed |
| `crypto` | All known answers match (SHA-256, MD5, internal MD4, HMAC-MD5, internal RC4) |
| `files` | `sdmc:` path fails and `/` path works, as predicted; 4 KiB round trip; about 420 ms per test (one outlier at 1.5 s) |
| `env` | Computer name `192`; HOME unset; TEMP `/tmp`; registry read fails softly (−1); `LoadLibrary` NULL |
| `repeat`: heap round 2 → 20, fds left | **1198K → 1198K (+0 B)**; no fds left (peak 4) |
| `sockwait`, `echo` | **Not measured.** Connect to the echo endpoint failed every time |
| Does SOC `poll()` return early on readable data? | open |
| Chosen default poll slice | open (10 ms meanwhile) |

What the run settles:

- **The wait layer works on hardware.** Waits on events and semaphores wake about 50 µs after the signal, so there is no polling delay on that path. Timeouts are accurate to well under 0.1 ms.
- **The pthread key fix works.** Without it, `tls`, `threads` (per-thread `GetLastError`) and `entropy` (`RAND_status`) would have failed.
- **Entropy:** both the PS and SSL services work for a Homebrew Launcher app, so the primary source and the fallback are both available.
- **No unbounded growth:** the heap is unchanged from round 2 to round 20, and every event, pipe and thread fd is closed after each round. That includes 80 threads with per-thread TEBs, so the destructor hook works.

Notes for T05 from this run:

- **`GetComputerNameExA` returns `192`.** The 3DS host name is its IP address, and WinPR cuts the NetBIOS name at the first dot. Set the RDP client host name explicitly, as the audit already planned.
- **`GetKnownPath(KNOWN_PATH_TEMP)` returns `/tmp`,** which does not exist on the SD card. Nothing on the client path should rely on a temp directory.
- **SD writes are slow:** about 0.4 s for the create/write/read/delete sequence. Keep certificate store writes off the session's critical path.
- WinPR's timed mutex fallback once returned after 19.07 ms for a 20 ms timeout. It measures against wall-clock time; this is harmless.

**Why the socket tests failed.** Each connect ended with `rev 0x00 recheck 120 peek 0 so_error -7`. That is exactly T02's signature for a **closed port** ([network-harness.md](network-harness.md)): the PC at 192.168.1.64 answered, but nothing was accepting on port 3390, and the 3DS non-blocking connect reports a refusal as a timeout. A firewall that silently drops packets would not normally produce this signature. Usually the endpoint was not running, was listening on another port, or a firewall rejected the connection. The run needs repeating with the endpoint reachable (see the checks in the [procedure](#hardware-test-procedure)).
