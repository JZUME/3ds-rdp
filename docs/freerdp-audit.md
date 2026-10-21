# FreeRDP/WinPR build audit (T03)

**Status:** Audit and native desktop reference build done. The WinPR subset and OpenSSL cross-build for the 3DS (T04, see [winpr-3ds.md](winpr-3ds.md)), and the FreeRDP core now links into the app (T05, see [freerdp-3ds.md](freerdp-3ds.md)). Nothing here claims FreeRDP runs on a 3DS yet.
**Audit date:** 16 October 2026; updated 18 October 2026 with the T02 hardware socket findings, and again for T04 (corrected size figures, `ConfigPath`, T04 checklist)
**Issue:** [T03](https://github.com/soup-bowl/3ds-rdp/issues/3)

This document pins the upstream versions, records the smallest FreeRDP/WinPR configuration that still does TCP → TLS → CredSSP/NTLMv2 → RDP activation → classic graphics, and lists what has to change for devkitARM/libctru.

## Pinned upstream

| Component | Version | Commit | Why |
| --- | --- | --- | --- |
| FreeRDP (includes WinPR) | `3.32.2`, released 12 Oct 2026 | `97eff6ddfbbfaa8e42a126d362686bd001ff8bdc` | Latest stable 3.x release when the audit was done. 3.x is the maintained series, and patch releases carry security fixes. |
| OpenSSL | `openssl-3.5.9` | `45e844fa2a14ec92d146bd8f5778ac130b6625fb` | 3.5 is the current LTS branch, supported until April 2030. `libfreerdp` needs OpenSSL (see [TLS/crypto backend](#tlscrypto-backend)). |

The pins live in [`scripts/freerdp-pins.sh`](../scripts/freerdp-pins.sh). The build script refuses to run if a checkout is at a different commit or has local changes. To bump a pin, update that file, re-run the reference build and update this document in the same change.

## Reproducing the desktop reference build

```sh
./scripts/freerdp-reference-build.sh
```

- **Requirements:** Linux, `git`, `cmake` ≥ 3.13, a C compiler, `perl`, `make` and `python3`. `ninja` is used if it is installed. System OpenSSL is not used.
- **Steps:** The script clones both pinned commits into `.freerdp/` (git-ignored). It builds a static, stripped OpenSSL, then configures FreeRDP with [`cmake/freerdp-minimal.cmake`](../cmake/freerdp-minimal.cmake) and links the upstream **Sample client** (`client/Sample`, binary `sfreerdp`).
- **Unmodified upstream:** No upstream source is patched.
- **Time and options:** A clean run takes about 70 s on a 4-core container. Set `FREERDP_WORK_DIR` to build somewhere else, and `JOBS` to change parallelism.
- **Output:** The script prints the binary size, its dynamic dependencies and the bytes retained per upstream directory after `--gc-sections`, using [`scripts/freerdp-size-report.py`](../scripts/freerdp-size-report.py). The same report works on the devkitARM map file later; set `READELF=arm-none-eabi-readelf`.
- **CI:** [`.github/workflows/freerdp-reference.yml`](../.github/workflows/freerdp-reference.yml) runs the script whenever the profile, the pins or the scripts change.

The configure step also builds `libfreerdp-client3`, so the profile is the one T04/T05 will cross-compile. LTO is turned off (`CMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF`) only so the map file attributes code to real objects. That choice is not part of the profile.

### Result (x86-64, GCC 13.3, `MinSizeRel`)

| Measure | Value |
| --- | --- |
| Targets built | `libwinpr3.a`, `libfreerdp3.a`, `libfreerdp-client3.a`, `sfreerdp` |
| Dynamic dependencies | `libc.so.6` only. OpenSSL is static. There is no zlib, ICU, X11 or audio. |
| `sfreerdp` text / data / bss | 4,076,352 / 503,592 / 76,984 bytes |
| Retained FreeRDP + WinPR code and data | 1,165,727 bytes, not counting string literals |
| String literals, all objects | 1,010,622 bytes |
| Retained `libcrypto.a` + `libssl.a` | 1,499,900 + 296,512 bytes, not counting string literals |

These are x86-64 figures and only show proportions. The ARMv6K numbers have to be measured in T05. `text` shifts by a few hundred bytes with the work directory, because FreeRDP embeds source paths in its log macros. The FreeRDP/WinPR total does not change.

**Correction (T04):** the first version of this audit reported 1,528,370 bytes for FreeRDP + WinPR. `ld` merges the string literals of every object (FreeRDP, WinPR, OpenSSL and libc) into the first such input section it sees, and the size report credited that whole pool to one object. `freerdp-size-report.py` now lists merged string literals on a line of their own and leaves them out of every total, and the figures in this document are from that version. The binary is unchanged.

## TLS/crypto backend

**Decision: OpenSSL 3.5 LTS, built static and stripped, with WinPR's internal MD4 and RC4.**

- **OpenSSL is effectively required.** The top-level `CMakeLists.txt` marks OpenSSL as `REQUIRED`. `libfreerdp/crypto` (TLS, X.509, certificate store, private keys) and `libfreerdp/core/transport.c` call the OpenSSL API directly.
- **mbedTLS** is only an `OPTIONAL` WinPR crypto backend, flagged as experimental. It does not replace OpenSSL in `libfreerdp`. devkitPro ships `3ds-mbedtls` 2.28.8, but using it would mean rewriting FreeRDP's TLS layer, which this project should not do. **LibreSSL** support is experimental as well.
- **No OpenSSL package for 3DS.** devkitPro has no OpenSSL portlib for 3DS. The [pacman-packages](https://github.com/devkitPro/pacman-packages) `3ds/` tree has mbedtls, zlib and curl (curl on mbedtls), but no OpenSSL. OpenSSL has to be cross-built in T05.
- **Not using the 3DS `ssl:C` service.** As recommended in [technical-basis.md](technical-basis.md), FreeRDP's supported backend is used instead of the 3DS system SSL service.
- **No legacy provider.** NTLM needs MD4 and RC4, which OpenSSL 3 only ships in its legacy provider. With `WITH_INTERNAL_MD4=ON` and `WITH_INTERNAL_RC4=ON`, OpenSSL is built with `no-legacy no-md4 no-rc4`. The loopback test below confirms NTLMv2 still works. WinPR logs a harmless "LEGACY provider failed to load" warning at start-up.
- **No OpenSSL sockets.** FreeRDP brings its own socket BIOs (`BIO_s_simple_socket`, `BIO_s_buffered_socket`), so OpenSSL is built with `no-sock`.

The OpenSSL options in `OPENSSL_CONFIG_OPTIONS` (in `freerdp-pins.sh`) are:

| Group | Options | Reason |
| --- | --- | --- |
| Shape | `no-asm no-shared no-module no-dso no-engine no-autoload-config` | Static and portable C. There are no loadable modules or config files on the 3DS. ARMv4 assembly can be tried later as an optimisation. |
| Platform | `no-sock no-async no-ui-console` | No OpenSSL sockets, no `ucontext`, no terminal prompts. |
| Protocols | `no-dtls no-quic no-ssl3 no-srtp no-nextprotoneg no-comp` | TLS 1.0–1.3 over TCP only. DTLS is only needed for UDP multitransport, which is excluded. |
| Algorithms | `no-legacy no-md4 no-rc4 no-rc2 no-rc5 no-idea no-mdc2 no-bf no-cast no-seed no-camellia no-aria no-sm2 no-sm3 no-sm4 no-whirlpool no-srp no-rmd160 no-dsa no-ec2m no-gost` | Not used by FreeRDP, or provided by WinPR. |
| Post-quantum / KDFs | `no-ml-kem no-ml-dsa no-slh-dsa no-argon2 no-scrypt no-siphash no-blake2` | Not needed for RDP. TLS 1.3 falls back to X25519 or NIST curves. |
| PKI extras | `no-ocsp no-ts no-cms no-ct no-cmp` | FreeRDP does not call these APIs. |
| Build | `no-apps no-tests no-docs no-ssl-trace` | Build time and size. |

Still enabled: RSA, EC (P-256/384/521, X25519/X448), DH, AES, ChaCha20-Poly1305, 3DES, SHA-1/2/3, MD5 and HMAC. ChaCha20 is kept on purpose because the ARM11 has no AES instructions. DH and 3DES are kept for compatibility with older hosts until T14 shows they can go.

## Authentication coverage

Username-and-password logins are supported, and they are what NTLM provides. With NLA, the client runs CredSSP inside TLS. CredSSP carries an SPNEGO (Negotiate) token, and a client built without Kerberos offers NTLMv2 in it. NTLMv2 is a challenge-response proof of the account password; the password itself is not sent until NLA has succeeded. Then CredSSP sends the credentials to the host inside the TLS channel, so the host can log the session on without a second prompt. The loopback test below shows this ("Using direct NTLM" in the client log), and a wrong password fails in the NLA stage with its own error, `ERRCONNECT_LOGON_FAILURE`.

Turning off Kerberos (`WITH_KRB5=OFF`) only removes the Kerberos option inside SPNEGO. It does not remove authentication.

| Host | Expected path | Status |
| --- | --- | --- |
| Windows Pro / Enterprise / Server, local account | NLA → SPNEGO → NTLMv2 with the local user name and password | Standard Windows behaviour. Confirm on hardware in T06. |
| Windows, Microsoft account | Same, signing in with the account's e-mail address and **password** (a Windows Hello PIN does not work over NLA) | Not tested yet (T06/T14). |
| Windows, domain-joined | The host prefers Kerberos but accepts NTLMv2 unless domain policy restricts NTLM | Not tested yet. Kerberos-only domains stay deferred. |
| GNOME Remote Desktop, desktop sharing (user session) | NLA only: GNOME's FreeRDP-based server turns RDP and TLS-only security off, turns NLA on, and checks the configured user name and password through a WinPR NTLM SAM file (`src/grd-session-rdp.c`, `src/grd-rdp-sam.c` at `19a3efcf`, 17 Oct 2026) | NLA passes; GNOME then refuses any client without the graphics pipeline, so the session needs a New console ([T18](pipeline-3ds.md)). |
| GNOME Remote Desktop, remote login (system daemon, GDM) | First connection as above. After the graphical login GNOME sends a **server redirection** and the client reconnects with **RDSTLS**, using the redirection credentials the server encrypted to the client. | FreeRDP's client switches RDSTLS on by itself for such a redirect (`rdp_client_redirect` in `libfreerdp/core/connection.c`), and `rdstls.c` and `redirection.c` are in the retained build. No build switch is needed. The reconnect goes through the same `TCPConnect` and certificate callbacks; GNOME's user session presents the system daemon's certificate, so the one accepted for the first connection matches. Works in the [T18 loopback check](pipeline-3ds.md#desktop-loopback-check) against a server that redirects as GNOME does; not tested on hardware. Like desktop sharing, it needs the graphics pipeline and so a New console. |
| Hosts without NLA (TLS-only or legacy RDP security, for example older xrdp) | Not offered: the [runtime settings](#runtime-settings-the-3ds-client-must-set) turn TLS-only and RDP security off for the go/no-go work | Could come back later as an explicit, warned option. It is not needed for Windows or GNOME. |

**Long-term risk:** Microsoft has deprecated NTLM. NTLMv1 is already gone from current Windows releases, and Microsoft has said it intends to replace NTLM for local accounts with Kerberos-based mechanisms (IAKerb, local KDC). NTLMv2 still works for RDP on current Windows, but if a future release disables it by default, local-account logins would need Kerberos support that this profile leaves out. T14 should record the Windows builds tested and recheck this.

## Selected feature switches

The authoritative list is [`cmake/freerdp-minimal.cmake`](../cmake/freerdp-minimal.cmake), loaded with `cmake -C`. In summary:

| Group | Setting | Reason |
| --- | --- | --- |
| Build shape | `BUILD_SHARED_LIBS=OFF`, no tests, fuzzers, manpages, WinPR tools, rdtk or third-party | Homebrew has no dynamic loader. |
| Client | `WITH_CLIENT_COMMON=ON`, `WITH_CLIENT=ON`, `WITH_SAMPLE=ON`; SDL/X11/Wayland off | `libfreerdp-client` provides the context and entry-point API. `sfreerdp` is the thin reference client. |
| Server | `WITH_SERVER`, `WITH_SHADOW`, `WITH_PROXY` and their interfaces off | The project is client-only. |
| Channels | `WITH_CHANNELS=ON`, `WITH_CLIENT_CHANNELS=ON`, only `CHANNEL_DRDYNVC` and `CHANNEL_RDPGFX` (client side); every other `CHANNEL_<NAME>=OFF` | The graphics pipeline (T18) for hosts that refuse classic graphics. A classic connection loads neither. Clipboard (T15) is re-enabled individually later. |
| Crypto | OpenSSL on; `WITH_MBEDTLS`/`WITH_LIBRESSL` off; `WITH_INTERNAL_MD4=ON`, `WITH_INTERNAL_RC4=ON` | See above. |
| Authentication | `WITH_KRB5`, `WITH_AAD`, `WITH_PCSC`, `WITH_PKCS11`, smart-card emulation and `WITH_SSO_MIB` off; `WITH_JSON_DISABLED=ON` | Username/password logins through NTLMv2 inside CredSSP/SPNEGO (see [Authentication coverage](#authentication-coverage)). Kerberos-only sites are deferred. |
| Graphics | FFmpeg, OpenH264, AV1, JPEG, swscale/cairo, YUV and OpenCL off; `WITH_SIMD=OFF` | Classic graphics, and the pipeline with FreeRDP's own RemoteFX progressive, planar, ClearCodec and uncompressed decoders; no H.264, so AVC is never advertised (T16 deferred it). The ARM11 has no NEON. |
| Audio | All codecs and back-ends off | Audio is deferred. |
| Host integration | CUPS, FUSE, uriparser, systemd, unwind/execinfo off; `WITH_UNICODE_BUILTIN=ON`, `WITH_TIMEZONE_COMPILED=ON`, timezone/keyboard files off | No ICU, no files under `/usr/share`. Without `WITH_UNICODE_BUILTIN`, WinPR requires ICU on Linux. |
| Debug | `WITH_DEBUG_ALL=OFF`, `WITH_VERBOSE_WINPR_ASSERT=OFF` | `WITH_DEBUG_ALL` can leak secrets into logs. |

### Runtime settings the 3DS client must set

Some features cannot be turned off at build time and have to be disabled in `rdpSettings` before connecting:

| Setting | Value | Why |
| --- | --- | --- |
| `FreeRDP_NetworkAutoDetect`, `FreeRDP_SupportHeartbeatPdu`, `FreeRDP_SupportMultitransport` | `FALSE` | **Found during the smoke test.** Each one defaults to `TRUE`, and `client/common/cmdline.c` then forces `DeviceRedirection`, which loads the `rdpdr` channel. With channels compiled out, pre-connect fails with `ERRCONNECT_PRE_CONNECT_FAILED`. |
| `FreeRDP_DeviceRedirection`, `FreeRDP_AudioPlayback`, `FreeRDP_RedirectClipboard` | `FALSE` | Only `drdynvc` and `rdpgfx` are built. |
| `FreeRDP_SupportGraphicsPipeline`, `FreeRDP_SupportDynamicChannels` | `FALSE`; `TRUE` for the pipeline | Classic bitmap updates and orders, as T07 requires. On a New console a host that refuses them is connected to again with the pipeline ([T18](pipeline-3ds.md#how-a-connection-goes-now)). |
| `FreeRDP_RemoteFxCodec`, `FreeRDP_NSCodec`, `FreeRDP_GfxH264`, `FreeRDP_GfxAVC444` | `FALSE` | No surface bits codecs; no AVC in the pipeline |
| `FreeRDP_ColorDepth` | `16`; `32` for the pipeline | Matches the RGB565 surface. The pipeline's surfaces are 32 bpp and GNOME requires it. |
| `FreeRDP_SynchronousDynamicChannels` | `TRUE` | `drdynvc` is handled on the connection thread rather than a thread of its own, so only one thread paints ([T18](pipeline-3ds.md#what-the-pipeline-path-offers)) |
| `FreeRDP_ThreadingFlags` | `THREADING_FLAGS_DISABLE_THREADS` | No decoder thread pools |
| `FreeRDP_NlaSecurity` = `TRUE`; `FreeRDP_TlsSecurity`, `FreeRDP_RdpSecurity` = `FALSE` | — | No silent downgrade from NLA during the go/no-go experiments. |
| `FreeRDP_ConfigPath` | `/3ds/3ds-rdp` (no `sdmc:` prefix) | The certificate store (`server/<host>_<port>.pem`) would otherwise be derived from `HOME`/XDG. WinPR's `PathMakePath` only accepts paths starting with `/`; libctru resolves those against sdmc ([T04](winpr-3ds.md#limitations-and-missing-apis)). |

The 3DS client should implement its own `VerifyCertificateEx`/`VerifyChangedCertificateEx` callbacks (T05/T13) rather than use `/cert:tofu`. On a first connection, upstream TOFU logs a misleading "REMOTE HOST IDENTIFICATION HAS CHANGED" block before it accepts. This happens with system OpenSSL too, so it is not caused by the trimming.

## Minimal dependency graph

```mermaid
graph TD
  app["3DS client (T05+)<br/>reference: sfreerdp"] --> client["libfreerdp-client3<br/>context, entry points, settings"]
  client --> freerdp["libfreerdp3<br/>core, crypto, gdi, codec, cache, locale, primitives"]
  freerdp --> winpr["libwinpr3<br/>synch, thread, sspi (NTLM/Negotiate/CredSSP), crt, utils, crypto"]
  freerdp --> ssl["libssl (OpenSSL 3.5.9)"]
  winpr --> crypto["libcrypto (OpenSSL 3.5.9)"]
  ssl --> crypto
  winpr --> libc["C library + pthreads + BSD sockets<br/>(glibc on desktop; newlib + libctru on 3DS)"]
  crypto --> libc
```

FreeRDP needs no other third-party libraries in this profile.

## Retained modules

Bytes retained after `--gc-sections` in the reference link (x86-64, `.text`/`.rodata`/`.data`/`.bss`, without merged string literals), grouped by upstream directory. The **Needed** column says whether the target session needs the code.

| Upstream directory | Bytes | Needed | Contents |
| --- | ---: | --- | --- |
| `libfreerdp/core` | 391,822 | yes | Nego, NLA/CredSSP, MCS/GCC, licensing, capabilities, activation, fast-path, orders, update, input, settings, transport, TCP |
| `winpr/libwinpr/nt` | 72,264 | trim | Almost all of it is the `NTSTATUS` name table (`ntstatus.c`), plus its strings in the merged pool. |
| `libfreerdp/core/gateway` | 108,286 | **no** | RD Gateway: TSG, RPC, RTS, HTTP, WebSocket. `transport.c` references it unconditionally. |
| `client/common` | 74,023 | partly | `client.c` is needed. Most of `cmdline.c` (51.4 KB) is the argument parser and its tables, and `file.c` is the `.rdp` parser. `sfreerdp` uses both. `client.c` always calls `freerdp_client_load_addins` in `cmdline.c`, so part of that file stays linked anyway. |
| `libfreerdp/common` | 71,664 | yes | Settings getters, setters and string tables |
| `libfreerdp/codec` | 78,309 | partly | Planar, interleaved, bitmap, color, bulk/MPPC/NCRUSH/XCRUSH are needed. RFX, NSC, progressive, clear and the H.264 stubs are compiled unconditionally. |
| `libfreerdp/locale` | 31,513 | trim | Keyboard layout tables (`keyboard_layout.c`, 20.9 KB) |
| `libfreerdp/crypto` | 41,102 | yes | TLS, X.509, certificate store, private keys |
| `winpr/libwinpr/timezone` | 21,923 | trim | Compiled Windows ↔ IANA timezone tables |
| `libfreerdp/gdi` | 29,898 | yes | Software GDI surface, bitmap and order painting |
| `winpr/libwinpr/sspi/NTLM` | 29,520 | yes | NTLMv2 |
| `libfreerdp/primitives` | 26,795 | partly | Colour conversion and copy are needed. `prim_YUV.c` (17.9 KB) is only used by H.264/AVC. |
| `winpr/libwinpr/utils` (+ `wlog`, `collections`, `asn1`) | 57,175 | yes | Streams, logging, hash tables, ASN.1 (CredSSP TSRequest) |
| `libfreerdp/cache` | 17,549 | yes | Bitmap, glyph, brush, pointer and offscreen caches for classic orders |
| `libfreerdp/utils` | 13,735 | partly | Ring buffer, signal handling, string helpers |
| `winpr/libwinpr/sspi`, `sspi/Negotiate`, `sspi/CredSSP` | 27,147 | yes | SSPI dispatch, SPNEGO, CredSSP |
| `winpr/libwinpr/crt` | 14,298 | yes | String, Unicode (built-in) and allocation helpers |
| `winpr/libwinpr/synch`, `thread`, `pool` | 14,504 | yes | Events, waits, mutexes, critical sections, threads. **3DS port focus**, see below. |
| `winpr/libwinpr/file`, `path`, `registry`, `environment` | 15,019 | partly | Certificate store and config paths. The `.reg` registry reader is not needed. |
| `winpr/libwinpr/crypto` | 6,918 | yes | Hash, HMAC and cipher wrappers, internal MD4/RC4 |
| `winpr/libwinpr/sspi/Schannel` | 5,977 | **no** | Schannel SSP over OpenSSL |
| `winpr/libwinpr/comm` | 4,559 | **no** | Serial ports (termios) |
| `winpr/libwinpr/sspi/Kerberos` | 1,100 | **no** | Stub only, because Kerberos is off |
| Everything else in WinPR (`ncrypt`, `sysinfo`, `winsock`, `wtsapi`, `pipe`, `rpc`, `library`, `handle`, `io`, `error`, `interlocked`, `json`) | 9,407 | mixed | Small. `pipe`, `library`, `wtsapi` and `json` are not needed. |
| `libfreerdp/codec/sse`, `codec/neon` | 1,220 | **no** | Dispatch stubs with `WITH_SIMD=OFF` |
| **FreeRDP + WinPR total** | **1,165,727** | | |
| String literals, all objects (not attributable) | 1,010,622 | | Merged by `ld` across FreeRDP, WinPR, OpenSSL and libc |

None of the lines marked **no** or **trim** can be turned off with a CMake switch in 3.32.2. Removing them means narrow upstream patches or link-time stubs, which belong in T05's deviation list. They add up to roughly 250 KB of x86-64 code and data, plus their share of the string pool. A 3DS client that never calls the command-line or `.rdp` parsers should lose most of `cmdline.c` and `file.c` under `--gc-sections` with no patching. Measure this in T05.

## Required WinPR primitives (T04 scope)

[T04](https://github.com/soup-bowl/3ds-rdp/issues/4) is scoped to "only the WinPR facilities required by #3". This is that list. It holds the WinPR functions that `libfreerdp3` and `libfreerdp-client3` call and that survive the `--gc-sections` reference link. There are 321 such symbols. They come from `nm` on the archives, intersected with the symbols in the linked `sfreerdp`. The same command can be rerun on the ARM build.

Platform-facing functions, which need 3DS work:

| T04 area | WinPR functions FreeRDP calls | 3DS note |
| --- | --- | --- |
| Time | `winpr_GetTickCount64`, `winpr_GetTickCount64NS`, `winpr_GetUnixTimeNS`, `Sleep`, `USleep`; `GetTimeZoneInformation`, `GetDynamicTimeZoneInformation`, `EnumDynamicTimeZoneInformation` (client info PDU) | libctru provides `clock_gettime` and `nanosleep`. Timezone needs a fixed or configured zone. |
| Synchronisation | `CreateEventA`, `SetEvent`, `ResetEvent`, `WaitForSingleObject(Ex)`, `WaitForMultipleObjects(Ex)`, `CloseHandle`; `InitializeCriticalSection(AndSpinCount)`, `EnterCriticalSection`, `LeaveCriticalSection`, `DeleteCriticalSection`; `winpr_InitOnceExecuteOnce`; `InterlockedIncrement`/`Decrement`; `GetLastError`/`SetLastError` (thread-local) | The event and wait functions are the [highest-risk item](#unsupported-platform-assumptions-3ds). |
| Threading | `CreateThread`, `ExitThread`, `GetCurrentProcessId` | pthreads through libctru. |
| Thread pool | `winpr_CreateThreadpoolWork`, `winpr_SubmitThreadpoolWork`, `winpr_WaitForThreadpoolWorkCallbacks`, `winpr_CloseThreadpoolWork` | Only called from the RemoteFX, progressive and YUV codecs, which the 3DS client does not advertise. A stub is enough unless a later codec needs it. |
| Sockets | `_socket`, `_connect`, `_send`, `_recv`, `_shutdown`, `closesocket`, `_ioctlsocket`; `WSACreateEvent`, `WSAEventSelect`, `WSAResetEvent`, `WSAGetLastError`, `WSASetLastError` | `WSAEventSelect` ties a socket to a waitable event, so it depends on the wait layer. The connect itself is replaced by the T02-based `TCPConnect` callback (T05). |
| Entropy and crypto | `winpr_RAND`; `winpr_Digest*`, `winpr_HMAC*`, `winpr_RC4*`, `winpr_Cipher*`; `UuidCreate` and friends | Everything goes through OpenSSL, except RC4 and MD4, which are WinPR's own. Entropy needs the 3DS seed source. |
| Filesystem and environment | `CreateFileW`, `ReadFile`, `WriteFile`, `winpr_fopen`; `GetKnownPath`, `GetKnownSubPath(V)`, `GetCombinedPath(V)`, `PathIsRelativeA`, `PathGetSeparatorA`, `winpr_PathFileExists`, `winpr_PathMakePath`, `winpr_DeleteFile`, `winpr_MoveFileEx`; `GetEnvironmentVariableA`; `GetComputerNameExA` (client name sent to the host) | Needed for the certificate store and config under `sdmc:/`. Set the computer name explicitly. |
| Registry | `RegOpenKeyExA`, `RegQueryValueExA`, `RegCloseKey` (optional overrides in `settings.c`, `credssp_auth.c` and `rfx.c`) | WinPR reads a `.reg` file. If it is missing, the calls fail softly and defaults apply. Check this in T04. |
| Dynamic loading | `LoadLibraryA`/`LoadLibraryX`, `GetProcAddress`, `FreeLibrary` (add-ins and an optional custom SSPI module) | Stub them. Nothing is loaded at run time on 3DS. |

These are pulled in by code the 3DS client does not use, and only need to link: `NCrypt*` (smart-card logon), `WTSIsChildSessionsEnabled`/`WTSEnableChildSessions` and `GetOverlappedResult` (Windows child sessions), `SamOpen` (stored-hash login when no password is supplied), and `IsProcessorFeaturePresent(Ex)` (SIMD dispatch, which is off).

Portable C that should build unchanged: `utils` (streams, collections, ASN.1, wlog, command line, SAM, print; 156 symbols), `crt` (UTF-8/UTF-16 conversion and safe string helpers; 36), `sspi` (NTLM, Negotiate, CredSSP plumbing; 12), and `nt` (status names).

## Excluded modules

These are not built or linked in this profile.

- **Channels:** All of `channels/*` except the client sides of `drdynvc` and `rdpgfx` (T18): clipboard, rdpdr (drive, printer, serial, parallel, smartcard), rdpsnd/audin, disp, rdpei, geometry/video, rail, tsmf, urbdrc, rdpecam, encomsp, remdesk, ainput and the rest.
- **Server side:** The server library interface, sample server, shadow server and proxy.
- **Other clients and tooling:** The X11, Wayland (uwac), SDL, Windows, macOS, iOS and Android clients, rdtk, WinPR tools (makecert, hash), tests, fuzzers, benchmarks and manpages.
- **Codecs:** FFmpeg (audio/video/swscale), OpenH264, MediaFoundation and MediaCodec, AV1 (aom, dav1d), libyuv, JPEG, cairo, OpenCL and SIMD (SSE/AVX/NEON).
- **Audio:** All back-ends (ALSA, Pulse, OSS, sndio, OpenSLES, AAudio, macOS) and codecs (Opus, FDK-AAC, FAAC, FAAD2, GSM, LAME, soxr).
- **Authentication:** Kerberos (MIT/Heimdal), Azure AD (and JSON), PCSC and PKCS#11 smart cards, the SSO MIB and native SSPI.
- **System libraries:** CUPS, FUSE, uriparser, ICU, systemd/journald, libunwind and execinfo.

Optional channels for later tasks (clipboard in T15) go back on one at a time with `CHANNEL_<NAME>=ON`. Each one needs its own size and memory measurement. `drdynvc` and `rdpgfx` came back for T18 ([pipeline-3ds.md](pipeline-3ds.md)).

## Verification performed

1. **Reference build:** `scripts/freerdp-reference-build.sh` builds and links from pristine pinned sources, and its only dynamic dependency is libc (see above).
2. **Loopback NLA smoke test (desktop only):** The stripped `sfreerdp` was connected to FreeRDP's own sample server on `localhost`. The server came from a **separate scratch copy** of the same tag, with a two-line test-only change that turns NLA on and points it at an NTLM SAM file. That copy is not part of the reference build and is not committed. Results:
   - **Successful run:** negotiation selected `PROTOCOL_HYBRID`. The NLA states ran `NEGO_TOKEN → PUB_KEY_AUTH → AUTH_INFO → FINAL` (NTLM inside SPNEGO). The connection then went through MCS, secure settings exchange, licensing, capability exchange and finalisation, reached `CONNECTION_STATE_ACTIVE`, and stayed connected until it was stopped. MD4, RC4 and the legacy provider were all absent from OpenSSL.
   - **Wrong password:** the client fails in the NLA stage with `ERRCONNECT_LOGON_FAILURE`, which is a distinct error.
   - **Peak RSS** for the whole desktop process (32 bpp GDI and RemoteFX decoding): 26 MB at 800 × 480 and 36 MB at 1024 × 768. This is an upper-bound indicator, not a 3DS budget.
   - **Graphics limitation:** the sample server only ever sends RemoteFX surface bits, even when the client turns off `rfx`, `nsc` and `gfx`. It cannot test the classic bitmap path, which has to be checked against Windows in T07.

   This is **not** evidence for T06/T07. FreeRDP's own server is not a stock Windows host.

## Unsupported platform assumptions (3DS)

These were found by collecting every system header that the retained objects include on Linux (`ninja -t deps`). The list was then compared with devkitPro's newlib (`devkitPro/newlib` master, 7 Jan 2026) and libctru (`devkitPro/libctru` master, 30 Sep 2026) **sources**. A real devkitARM compile in T04 has to confirm it.

| Assumption | Where | 3DS situation | Plan |
| --- | --- | --- | --- |
| **Every waitable object is a file descriptor** that `poll()` can wait on. Events use `eventfd` or `pipe`, waitable timers use `timerfd`, and thread handles carry an event fd. | `winpr/libwinpr/synch/{event,wait,pollset,timer}.c`, `thread/thread.c` | libctru's `poll()` is the SOC service's poll and only accepts sockets (`soc_get_fd`). There is no `eventfd`, `timerfd`, `pipe` or `socketpair`. | **Highest-risk item.** T04 needs a 3DS wait/event implementation, for example libctru `LightEvent` or kernel events for non-socket handles, polled together with sockets in short slices, or loopback sockets if SOC allows them. Measure latency and CPU cost. |
| POSIX semaphores (`semaphore.h`, `sem_init`) | `synch/semaphore.c`, `synch/synch.h` | Not in newlib | Implement with libctru `LightSemaphore` or a mutex/cond pair. |
| pthreads with timed waits | `synch/mutex.c`, `thread/thread.c` | newlib declares `pthread_mutex_timedlock` and `pthread_cond_timedwait`. libctru backs threads, locks and timed cond waits through `__SYSCALL` hooks. | Check which symbols link. Set thread stack sizes explicitly. |
| Thread ids via `syscall(SYS_gettid)` | `thread/thread.c`, `thread/process.c`, `utils/wlog/Layout.c` | No `sys/syscall.h` | Use the libctru thread handle or id. |
| `dlopen`/`dlsym` (`dlfcn.h`) | `library/library.c`, `utils/unwind/debug.c`, `sysinfo/cpufeatures` | Not available | Stub `LoadLibrary`. Only static add-ins are possible. |
| Unix-domain and vsock sockets, `net/if.h` | `core/tcp.c`, `core/listener.c`, `winsock`, `pipe`, `io`, `file/generic.c` | No `sys/un.h`, `linux/vm_sockets.h` or `net/if.h` | Not needed by a client. Guard them out (the listener is server-only). |
| `syslog`/journald appenders | `utils/wlog/SyslogAppender.c`, `JournaldAppender.c` | No `syslog.h` | Exclude them and log to a file or console appender (T02 diagnostics). |
| Filesystem extras: `statvfs`, `xattr`, `linux/msdos_fs.h` | `file/generic.c`, `file/file.c` | Not available | Guard them out. Only plain file I/O on `sdmc:` is needed. |
| Serial ports (`termios`, `linux/serial.h`) | `comm/` | Not applicable | Exclude. |
| `endian.h` at the top level | `winpr/include/winpr/platform.h` | newlib has `sys/endian.h` and `machine/endian.h` | Map in the platform header or a shim. |
| User name from `getpwuid_r` / `getlogin_r` | WinPR `GetUserNameExA` | newlib declares them; real results are unlikely | Always set `FreeRDP_Username` explicitly. |
| Config and certificate store under `HOME`/XDG | `winpr/libwinpr/path`, `libfreerdp/crypto/certificate_store`, `libfreerdp/core/settings.c` | No `HOME` | Set `FreeRDP_ConfigPath` to `/3ds/3ds-rdp`. **Not enough on its own (T05 hardware run 1):** `freerdp_settings_new()` fails without a home directory, so the client also sets `HOME` before creating the context. |
| System CA store (`X509_STORE_set_default_paths`) | `libfreerdp/crypto/tls.c` | None. devkitPro's curl uses `sdmc:/config/ssl/cacert.pem`. | Decide in T05/T13: ship a bundle, use explicit fingerprint decisions, or both. Never accept everything. |
| Entropy for OpenSSL (`getrandom`, `/dev/urandom`) | OpenSSL `rand_unix.c`; WinPR `winpr_RAND` → `RAND_bytes` | Neither exists. The 3DS offers `sslcGenerateRandomData` (used by devkitPro's mbedtls) and `PS_GenerateRandomBytes`. | Build OpenSSL with a custom seed source (for example `--with-rand-seed=none` plus explicit seeding from the 3DS service before any TLS use) and document it. |
| Unicode via ICU | `winpr/libwinpr/crt` | No ICU | Already handled by `WITH_UNICODE_BUILTIN=ON`. |
| Thread-local storage (`thread_local`/`__thread`) | `WINPR_TLS` in `platform.h` | devkitARM uses `-mtp=soft` with libctru's `__aeabi_read_tp` | Check that TLS variables work across `CreateThread` threads. |
| **Non-blocking connect completion.** FreeRDP connects non-blocking, waits for the socket event with `WaitForMultipleObjects` (socket plus abort event), then fails the connection if `getsockopt(SO_ERROR)` is non-zero. | `libfreerdp/core/tcp.c` (`freerdp_tcp_connect_timeout`) | T02 measured on a New 3DS ([network-harness.md](network-harness.md)): `SO_ERROR` reads 3DS-numbered `EINPROGRESS` (-26) after the connection is up and repeats the last call's result, `poll` does not wake early, and a refused connect never shows up on a non-blocking socket. This is the exact pattern that made T02 0.0.3 reject good connections. | Do not use the default connect on 3DS. Install a client `rdpTransportIo.TCPConnect` callback (`freerdp_set_io_callbacks`, public API, no upstream patch) that reuses the T02 connect logic and returns the connected fd. Only the connect is replaced; TLS and PDU I/O stay upstream. |
| `poll` wake-up latency on established sockets | `winpr/libwinpr/synch/pollset.c`, every `WaitForMultipleObjects` on the transport | T02 saw `poll` return only at its timeout while connecting. Its behaviour for readable data on a connected socket has not been measured. | Measure in T04 with a connected socket and an echo endpoint. If reads also wait out the timeout, the wait layer must use short slices, which sets a floor on input-to-display latency. |
| `revents` and `SO_ERROR` numbering | `pollset.c`, `tcp.c` | libctru returns `revents` and `SO_ERROR` in the 3DS stack's numbering without conversion (T02). libctru's `POLLIN`/`POLLOUT` constants use the same numbering, so flag tests agree; error values do not match newlib `errno`. | Never compare `SO_ERROR` with newlib errno constants in 3DS code paths. |
| Socket options (keepalive, `TCP_NODELAY`, `SO_RCVBUF`) | `core/tcp.c` | SOC supports a limited set | Check which failures are only warnings and which abort the connection. |
| CMake platform detection | Top-level and `winpr/CMakeLists.txt` | devkitPro's `3DS.cmake` sets `CMAKE_SYSTEM_NAME=Nintendo3DS`, does not set `UNIX`, and uses static-library `try_compile` | `if(UNIX)` branches (such as the `poll.h` probe) are skipped. Record every `WINPR_HAVE_*` result and correct the wrong ones in a 3DS cache file. |

**T04 outcome** (details in [winpr-3ds.md](winpr-3ds.md)): the wait/event item is handled by a platform module that makes events and pipes newlib fds on a private device and splits each wait between them and the SOC `poll()`. Semaphores needed no `sem_init` (WinPR builds them on `pipe()`, which the module provides). Thread ids needed only a 32-bit fix. `__thread` works in libctru threads, but pthread **keys** did not, which the module also fixes. `dlopen` and Unix sockets are covered by compat headers. The syslog, journald, `statvfs` and xattr paths are already skipped by WinPR's own probes, and `endian.h` caused no problem. Serial ports are not built. Entropy is wired through `getentropy()`.

## 3DS porting checklist

### T04: WinPR on 3DS

Done except the hardware run; see [winpr-3ds.md](winpr-3ds.md).

- [x] Install `3ds-dev` and record versions in [`toolchain.md`](toolchain.md). Add the devkitPro CMake toolchain (`/opt/devkitpro/cmake/3DS.cmake`). The `devkitpro/devkitarm` image used by CI matches the recorded versions.
- [x] Add a 3DS cache file that loads `cmake/freerdp-minimal.cmake` plus 3DS overrides: [`cmake/winpr-3ds.cmake`](../cmake/winpr-3ds.cmake). Only `WINPR_HAVE_POLL_H` needed correcting; PIC and LTO are turned off.
- [x] Configure **WinPR alone first**, and record every probe result. Standalone configure needed an upstream fix (patch 0001).
- [x] Work through the [required primitives](#required-winpr-primitives-t04-scope) and the [platform assumptions](#unsupported-platform-assumptions-3ds). The build also found two problems the table did not predict: newlib's pthread keys and `getentropy()` depend on syscall hooks libctru does not provide, and both fail silently because the references are weak.
- [x] Keep every change as a narrow patch under a dedicated directory, plus a deviation list: [`ports/winpr/`](../ports/winpr), [deviations](winpr-3ds.md#upstream-deviations).
- [x] Build a small `.3dsx` test that exercises the primitives, repeats for growth and measures wake latency against a socket: [`tests/winpr-3ds`](../tests/winpr-3ds), with an echo mode in `scripts/tcp-endpoint.py`. Waitable timers are not implemented on the 3DS and are not tested; FreeRDP's client does not use them.
- [x] Run the test on hardware (New 2DS XL; no Old-family console is available): every non-socket test passes, with no heap or fd growth over 20 rounds.
- [ ] Repeat the socket tests (`sockwait`, `echo`) with a reachable echo endpoint, and choose the default poll slice. The first run hit a closed port.

### T05: OpenSSL and the FreeRDP core

Done, including the hardware run; only the optional size work is open. See [freerdp-3ds.md](freerdp-3ds.md).

- [x] Cross-build OpenSSL 3.5.9 with `OPENSSL_CONFIG_OPTIONS` and a custom Configure target, and wire in the 3DS entropy source. Done in T04, because WinPR's crypto and `winpr_RAND()` need it: [`ports/openssl/3ds.conf`](../ports/openssl/3ds.conf), seeded through `getentropy()` from the PS service. pthreads are kept; the T04 platform module makes pthread keys work.
- [x] Configure FreeRDP with `WITH_CLIENT_COMMON=ON`, `WITH_CLIENT=OFF` and `WITH_SAMPLE=OFF`, and link `libfreerdp-client3`/`libfreerdp3`/`libwinpr3`/OpenSSL into the `.3dsx` with `-ffunction-sections -fdata-sections -Wl,--gc-sections`. Record `.3dsx` size and a size report using `READELF=arm-none-eabi-readelf`. FreeRDP is built against the installed 3DS WinPR (`FREERDP_UNIFIED_BUILD=OFF`) with two patches; `3ds-rdp.3dsx` is 3,379,720 bytes in the hardware-tested CI build ([result](freerdp-3ds.md#result-devkitarm-r68-gcc-1610-libctru-270)).
- [x] Write the client entry point: apply the [runtime settings](#runtime-settings-the-3ds-client-must-set), implement explicit certificate callbacks with no global accept-all, use an RGB565 GDI surface, and skip the command-line parser ([client backend](freerdp-3ds.md#client-backend-sourcerdp)).
- [x] Install a `rdpTransportIo.TCPConnect` callback built on the T02 connect code (`source/platform/net.c`), since FreeRDP's own connect trusts `SO_ERROR` and `poll` (see the [platform table](#unsupported-platform-assumptions-3ds)). Keep the T02 behaviour of reporting a closed port as a timeout, and say so in the error text.
- [x] Reach TCP → X.224 → TLS on a stock Windows host and record peak heap, failure stage and timings with the T02 harness. Done on a New 3DS against Windows and GNOME Remote Desktop: both reach the NLA credential request; peak heap about 19 MB ([results](freerdp-3ds.md#hardware-results)).
- [ ] Optional size work, measured: drop the gateway, `ntstatus` strings, unused timezone and keyboard tables, Schannel and comm through link stubs or narrow patches. The keyboard tables and most of `client/common` already drop out under `--gc-sections`; the rest is about 163 KB.

### T06 onwards

- [ ] Run the NLA, activation and classic-graphics experiments against a real NLA-required Windows host. The loopback test above does not count. NLA and activation now pass on a New 3DS against an unchanged NLA-required Windows host: three sessions in a row, HYBRID (CredSSP), about 20 MB peak heap ([T06](nla-3ds.md#hardware-results)). Classic graphics also pass on a New 3DS: Windows 11 accepted 400 × 240 at 16 bpp and sent bitmap updates the client decoded without buffer errors, in two separate runs ([T07](graphics-3ds.md#hardware-results)).
- [x] Send no multitransport flags while multitransport is off (`FreeRDP_MultitransportFlags` = 0), or a server sends a multitransport request on a message channel the client never joined and the connection fails at capabilities exchange ([nla-3ds.md](nla-3ds.md#multitransport-flags)).
- [ ] Re-check the OpenSSL algorithm trimming against the T14 host matrix before removing DH, 3DES or TLS 1.0/1.1.

## Open risks

- **Wait/event model:** this is the biggest unknown for T04. If WinPR's fd-based waits cannot be mapped cheaply onto the 3DS, the port needs a larger platform layer than "narrowly scoped patches". T02's finding that `poll` does not wake early while connecting makes this more likely; T04 has to measure it on connected sockets.
- **Binary size and heap on Old 3DS:** the ARM build is 3.2 MiB with about 0.97 MB FreeRDP/WinPR and 1.6 MB OpenSSL retained ([T05](freerdp-3ds.md#result-devkitarm-r68-gcc-1610-libctru-270)); peak heap on a New 3DS was about 19 MB per connection, mostly decoder and compression buffers FreeRDP creates up front; about 5.5 MB of it is decoders this client never uses, which a deferred patch can remove ([T05](freerdp-3ds.md#hardware-results)).
- **Classic graphics:** FreeRDP's sample server sends RemoteFX only, so the classic bitmap and order path was not exercised by this audit. T07's client advertises no surface commands, and FreeRDP's shadow server then sends classic bitmap updates, which the loopback check decodes ([T07](graphics-3ds.md#desktop-loopback-check)). On an idle Windows 11 desktop the host sent only bitmap updates, so the orders are still untested on Windows.
- **NTLM deprecation on Windows:** local-account and GNOME logins rely on NTLMv2. If a future Windows release turns NTLM off by default, Kerberos support (IAKerb, local KDC) would be needed. See [Authentication coverage](#authentication-coverage).
- **Upstream cadence:** FreeRDP 3.x patch releases often contain security fixes. Re-pin deliberately (scripts, profile, this document) rather than tracking `master`.
