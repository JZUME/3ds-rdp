# FreeRDP, WinPR and OpenSSL on the 3DS

The app links a trimmed, statically built FreeRDP 3, its WinPR runtime and OpenSSL, all cross-compiled with devkitARM against newlib and libctru. Upstream sources are fetched at pinned commits and changed only by the narrow patches and new files under [`ports/`](../ports). How to run the build is in [building.md](building.md).

## Pinned upstream

| Component | Version | Why |
| --- | --- | --- |
| FreeRDP (includes WinPR) | 3.32.2 | The maintained 3.x series; patch releases carry security fixes |
| OpenSSL | 3.5.9 | LTS, supported until April 2030. FreeRDP requires OpenSSL |

The commits are in [`scripts/freerdp-pins.sh`](../scripts/freerdp-pins.sh), and the build refuses a checkout at another commit or with local changes. Re-pin deliberately rather than tracking `master`: update the pins, check that every patch still applies, run the reference build and the 3DS build, and update this page in the same change.

## TLS and crypto

- **OpenSSL, not mbedTLS or the 3DS `ssl:C` service.** `libfreerdp/crypto` and the transport call the OpenSSL API directly; mbedTLS is only an experimental WinPR backend and would mean rewriting FreeRDP's TLS layer. devkitPro has no OpenSSL package for the 3DS, so it is cross-built with the `3ds-arm` Configure target in [`ports/openssl/3ds.conf`](../ports/openssl/3ds.conf). No OpenSSL source is patched.
- **No legacy provider.** NTLM needs MD4 and RC4; WinPR's internal copies are used (`WITH_INTERNAL_MD4`, `WITH_INTERNAL_RC4`), so OpenSSL is built without them. WinPR logs a harmless "LEGACY provider failed to load" at start.
- **No OpenSSL sockets** (`no-sock`): FreeRDP brings its own socket BIOs.
- **Entropy:** `--with-rand-seed=getrandom`, whose seed source calls `getentropy()`, which the WinPR platform module backs with the PS service ([below](#entropy-n3ds_entropyc)).

`OPENSSL_CONFIG_OPTIONS` in `freerdp-pins.sh`:

| Group | Options | Reason |
| --- | --- | --- |
| Shape | `no-asm no-shared no-module no-dso no-engine no-autoload-config` | Static, portable C; no loadable modules or config files |
| Platform | `no-sock no-async no-ui-console` | No OpenSSL sockets, no `ucontext`, no terminal prompts |
| Protocols | `no-dtls no-quic no-ssl3 no-srtp no-nextprotoneg no-comp` | TLS 1.0–1.3 over TCP only |
| Algorithms | `no-legacy no-md4 no-rc4 no-rc2 no-rc5 no-idea no-mdc2 no-bf no-cast no-seed no-camellia no-aria no-sm2 no-sm3 no-sm4 no-whirlpool no-srp no-rmd160 no-dsa no-ec2m no-gost` | Unused by FreeRDP, or provided by WinPR |
| Post-quantum, KDFs | `no-ml-kem no-ml-dsa no-slh-dsa no-argon2 no-scrypt no-siphash no-blake2` | Not needed for RDP |
| PKI extras | `no-ocsp no-ts no-cms no-ct no-cmp` | Not called |
| Build | `no-apps no-tests no-docs no-ssl-trace` | Time and size |

Still enabled: RSA, EC (P-256/384/521, X25519/X448), DH, AES, ChaCha20-Poly1305 (the ARM11 has no AES instructions), 3DES, SHA-1/2/3, MD5, HMAC. DH and 3DES are kept for older hosts.

## The FreeRDP profile

[`cmake/freerdp-minimal.cmake`](../cmake/freerdp-minimal.cmake) is the authoritative list, loaded with `cmake -C`. [`cmake/winpr-3ds.cmake`](../cmake/winpr-3ds.cmake) and [`cmake/freerdp-3ds.cmake`](../cmake/freerdp-3ds.cmake) load it and add only what differs on the 3DS.

| Group | Setting | Reason |
| --- | --- | --- |
| Build shape | Static; no tests, fuzzers, manpages, WinPR tools, rdtk | No dynamic loader |
| Client | `WITH_CLIENT_COMMON`; no SDL, X11 or Wayland client | `libfreerdp-client` gives the context and entry points |
| Server | Off | Client only |
| Channels | Only the client sides of `drdynvc` and `rdpgfx`; every other channel off by name | The graphics pipeline. A classic connection loads neither |
| Authentication | No Kerberos, Azure AD, smart cards, PKCS#11, SSO MIB; JSON off | User name and password through NTLMv2 inside CredSSP |
| Graphics | No FFmpeg, OpenH264, AV1, JPEG, cairo, OpenCL, SIMD | FreeRDP's own decoders only; no H.264, so AVC is never advertised. The ARM11 has no NEON |
| Audio | All off | |
| Host integration | No CUPS, FUSE, uriparser, systemd, unwind; built-in Unicode and compiled time zones | No ICU and no files under `/usr/share` |
| Debug | `WITH_DEBUG_ALL` off | It can leak secrets into logs |

On the 3DS, `CMAKE_POSITION_INDEPENDENT_CODE` and LTO are forced off (`.3dsx` code is linked at a fixed address, and LTO hides objects from the size report), and `WINPR_HAVE_POLL_H` is forced on, because devkitPro's `3DS.cmake` does not set `UNIX` and WinPR would otherwise skip the probe and fall back to `select()`.

FreeRDP is configured with `FREERDP_UNIFIED_BUILD=OFF` and built against the installed 3DS WinPR, from an export of the FreeRDP tree without `winpr/`, so FreeRDP's own copy of WinPR cannot be picked up by accident.

## WinPR platform module

New files under [`ports/winpr/n3ds/`](../ports/winpr/n3ds). The build copies `src/` to `winpr/libwinpr/n3ds/` and `public/winpr/n3ds.h` into WinPR's headers.

### Events, pipes and waits (`n3ds_wait.c`)

WinPR waits on file descriptors with `poll()`: every waitable handle reports an fd. On the 3DS `poll()` is the SOC service's and only takes sockets, and there is no `eventfd`, `pipe` or `socketpair`.

- **Events and pipes are newlib file descriptors on a private device** (`winpr-fd:`, registered with `AddDevice`), so their numbers never collide with a socket's and `read`, `write` and `close` work on them.
- **`pipe()`** is a 1 KiB ring buffer with EOF and `EPIPE`; writes never block. WinPR builds semaphores and anonymous pipes on it unchanged.
- **`winpr_n3ds_poll()`** replaces `poll()` in `synch/pollset.c`. With device fds only, it sleeps on a condition variable and wakes as soon as one is signalled. With sockets, it calls the SOC `poll()` for at most one **slice** (10 ms by default, `winpr_n3ds_set_poll_slice()`), then rechecks the device fds, until something is ready or the timeout ends. The slice bounds how late a `SetEvent` (FreeRDP's abort, the client's input event) ends a wait on the transport socket.

### Thread-local keys (`n3ds_tls.c`)

newlib's `pthread_key_*` forward to `__syscall_tls_*` hooks that libctru does not implement, so out of the box they fail and `pthread_getspecific` returns `NULL`. That silently breaks WinPR's threads and `GetLastError`, and OpenSSL's per-thread DRBGs and error queue (the references are weak, so nothing fails at link time). The module implements the hooks on ELF thread-local storage: 128 keys, with a generation per key so a recycled key reads `NULL`. libctru has no thread-exit hook, so key destructors run only for threads started by WinPR's `CreateThread`; create every thread that way.

### Entropy (`n3ds_entropy.c`)

`getentropy()` calls `_getentropy_r()`, which nothing defines on the 3DS. The module defines it on the PS service (`PS_GenerateRandomBytes`), with the SSL service (`sslcGenerateRandomData`) as a fallback, and returns `EIO` if both fail. There is no weak fallback: without the services, `RAND_bytes` fails.

### C library additions (`n3ds_compat.c`, `include/`)

| Item | Provided as | Used by |
| --- | --- | --- |
| `sys/un.h` | `sockaddr_un`; the SOC service rejects `AF_UNIX` | WinPR named pipes (unused) |
| `dlfcn.h` | `dlopen` always fails | `LoadLibrary`: static add-ins only |
| `netinet/in.h` | `in6_addr`, `sockaddr_in6`, `IPV6_V6ONLY` | Address formatting; the listener |
| `netdb.h` | `servent`, `protoent` and lookups that always fail | `_getservbyname()` and friends |
| `sys/termios.h` | Types and constants; `tcgetattr`/`tcsetattr` fail with `ENOTTY` | FreeRDP's terminal prompt, never used |
| `net/if.h` | `IF_NAMESIZE` only | Included, nothing called |
| `sys/socket.h` | `SO_KEEPALIVE` (BSD value) | FreeRDP only logs a warning if SOC ignores it |
| `waitpid`, `popen`, `pclose`, `ctermid` | Always fail | Unused paths |
| `flock`, `umask` | Succeed, do nothing | Share modes; FAT has no modes |
| `posix_memalign` | newlib `memalign` | OpenSSL |
| `getuid` and friends | 0 | OpenSSL |

The compat headers must come before libctru's include directory (added with `-isystem`), so they are passed with `-I`. WinPR and FreeRDP are built with `-D__LINUX_ERRNO_EXTENSIONS__`, which makes newlib define the errno names WinPR's winsock maps.

## Patches

Every change to upstream files. **Upstreamable** means useful to FreeRDP as it stands; **3DS only** references the module or `__3DS__`.

### WinPR patches

[`ports/winpr/patches/`](../ports/winpr/patches), about 110 changed lines in all.

| Patch | File | Change | Upstream |
| --- | --- | --- | --- |
| 0001 | `winpr/CMakeLists.txt` | `include(FindFeature)` in the standalone branch: standalone WinPR configure fails without it | Upstreamable (bug) |
| 0002 | `libwinpr/CMakeLists.txt` | Add the `n3ds` module | 3DS only |
| 0002 | `synch/event.c` | Events on the module; `winpr_event_init_from_fd` no longer copies a borrowed fd into `fds[1]`, which made closing the event close the borrowed fd | 3DS only (the `fds[1]` point is worth reporting) |
| 0002 | `synch/pollset.c` | `poll` → `winpr_n3ds_poll` | 3DS only |
| 0002 | `thread/thread.c` | The thread launcher runs the TLS key destructors | 3DS only |
| 0003 | `crt/string.c` | `GetLine` uses its portable loop: newlib for 3DS exports only `__getline` | 3DS only |
| 0003 | `timezone/timezone.c`, `TimeZoneIanaAbbrevMap.c` | Without `tm_gmtoff`, derive the offset with `mktime`/`gmtime_r` and use `tzname[]` | Upstreamable |
| 0003 | `file/file.c` | `futimens` path also needs `UTIME_OMIT` | Upstreamable |
| 0003 | `synch/timer.c` | Thread priority only with the POSIX scheduling options | Upstreamable |
| 0003 | `thread/thread.c` | `GetCurrentThreadId` shifts by 32 only when `uintptr_t` is wider | Upstreamable (UB on 32-bit) |
| 0004 | `comm/`, `file/generic.c` | No serial-port module | 3DS only |
| 0004 | `handle/handle.c` | `winpr_set_cloexec` is a no-op: `fcntl()` only takes sockets, and without this every `CreateFile` on `sdmc:` fails | 3DS only |
| 0004 | `winsock.h`, `winsock.c` | No `<net/if.h>`; `WSAIoctl` returns `WSAEOPNOTSUPP`; libctru's `closesocket` is used | 3DS only |

### FreeRDP patches

[`ports/freerdp/patches/`](../ports/freerdp/patches).

| Patch | File | Change | Upstream |
| --- | --- | --- | --- |
| 0001 | `crypto/x509_utils.c` | `fp_len` is `unsigned int`: on 32-bit ARM `UINT32` is `unsigned long`, which GCC 14+ rejects for `X509_digest()` | Upstreamable (bug) |
| 0002 | `utils/http.c` | Under `OPENSSL_NO_SOCK`, `freerdp_http_request()` fails with a log line instead of using `BIO_s_connect()`. Only Azure AD uses it | Upstreamable |
| 0003 | `common/settings.c` | Without the graphics pipeline, `freerdp_settings_get_codecs_flags()` leaves out the pipeline codecs, and planar below 32 bpp. They are set up before connecting and sized for the desktop: 12.5 MB at 800 × 480, none of it used by a 16 bpp classic session | Upstreamable in spirit (the function has a TODO for it) |
| 0004 | `core/connection.c` | A Deactivate All before the first Demand Active sets `ERRINFO_SERVER_DENIED_CONNECTION`. Upstream reports a transport failure and tries again pointlessly; GNOME Remote Desktop refuses a classic client this way | Upstreamable (a clearer error) |

Also worth reporting: FreeRDP 3.32.2 replaces the client's large pointer flags with the host's (`rdp_apply_large_pointer_capability_set()`, `=` where `&=` was meant). The client works around it ([architecture.md](architecture.md#classic-graphics)).

## Linking

[`ports/winpr/winpr-3ds.mk`](../ports/winpr/winpr-3ds.mk) and [`ports/freerdp/freerdp-3ds.mk`](../ports/freerdp/freerdp-3ds.mk), included by the app's Makefile, carry the flags.

- **Force the weakly referenced symbols in** with `-Wl,--undefined=` (`getentropy`, `_getentropy_r`, `__syscall_tls_*`). A weak reference does not pull an object out of an archive, so without them the binary links but has no entropy and no thread-local keys. `freerdp-3ds-build.sh` checks the linked app for all of them.
- **Link WinPR and OpenSSL as a group**: OpenSSL needs C library functions the WinPR module supplies.
- **Include `<3ds.h>` before any WinPR header.** libctru has an `ERROR_SUCCESS` enumerator that WinPR's `#define ERROR_SUCCESS 0` turns into a syntax error.
- The app also links with `--wrap` for FreeRDP's image copies (profiling) and for `memalign`/`free` (clearing the system keyboard's buffer after a password, [security.md](security.md#secrets-in-memory-and-logs)).

## Limitations

| Item | Effect |
| --- | --- |
| WinPR's path helpers need paths starting with `/` | Use `/3ds/3ds-rdp/…`, never `sdmc:/…` |
| pthreads start at priority 0x3F with a 32 KiB stack | Pass explicit stack sizes to `CreateThread` |
| No waitable timers | `SetWaitableTimer` fails; the client does not use them |
| Auto-reset events behave as manual-reset | Upstream WinPR on every non-Windows platform |
| Timed waits on a contended mutex sleep the whole timeout | The client does not wait on WinPR mutexes |
| `flock` always succeeds | Single process; harmless |
| No Unix sockets, interface list, service database, processes or `dlopen` | Not used by the client |
| No time zone database | `GetTimeZoneInformation` reports UTC unless `TZ` holds a POSIX rule |
| Pipes hold 1 KiB | Not used by the client |
| One 1024-entry handle table for files, sockets, events and pipes | Each event, thread or semaphore takes one or two |
| SOC socket results use the 3DS stack's numbering | Never compare `SO_ERROR` with newlib errno constants |
| Unknown whether a thread blocked in a SOC `poll()` delays another thread's `send()` on the same socket | Only the connection thread makes socket calls during a session |

## Size

The `.3dsx` is about 3.5 MB. FreeRDP and WinPR keep about 1 MB after `--gc-sections`, OpenSSL about 1.6 MB, and string literals another 0.5 MB. About 160 KB more could go (the RD Gateway, which `transport.c` references unconditionally, the `NTSTATUS` name table, time zone tables, Schannel), but only through link stubs or more patches; nothing so far has made size a constraint. The CI build's report lists retained bytes by upstream directory.
