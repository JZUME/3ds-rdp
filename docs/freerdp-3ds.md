# FreeRDP core on 3DS (T05)

**Status:** The FreeRDP core (`libfreerdp3`), the client library (`libfreerdp-client3`), WinPR and OpenSSL cross-compile with devkitARM and link into `3ds-rdp.3dsx`. The app has a client entry point, a `TCPConnect` callback built on the T02 connect, an explicit certificate decision and a connection thread. It runs a probe through TCP → X.224 → TLS → NLA and stops when NLA asks for credentials (T06). The same backend source was run on Linux against a FreeRDP NLA server on loopback ([below](#desktop-loopback-check)). **On a New 3DS it reached `nla` against Windows and GNOME Remote Desktop** ([hardware results](#hardware-results)).

> **T06 update:** credentials, NLA, the session stage and the certificate decision path have moved on. See [nla-3ds.md](nla-3ds.md). The tables below describe the client as T05 left it.
>
> **T07 update:** the graphics settings, the desktop size and the GDI callbacks moved to `source/rdp/rdp_graphics.c`. See [graphics-3ds.md](graphics-3ds.md).

**Date:** 18 October 2026
**Issue:** [T05](https://github.com/soup-bowl/3ds-rdp/issues/5)
**Scope:** The minimal FreeRDP client core and its TLS backend in the 3DS build, the client entry point and the callbacks needed to reach server negotiation. Channels and video codecs are excluded, as in the [T03 profile](freerdp-audit.md#selected-feature-switches). Credentials and NLA are T06, the session and graphics T07.

## Build

```sh
./scripts/freerdp-3ds-build.sh
```

Run it in the devkitARM toolchain, with the same requirements as the [WinPR build](winpr-3ds.md#build), which it runs first.

1. Runs `scripts/winpr-3ds-build.sh`: OpenSSL, the patched WinPR and the WinPR test `.3dsx` (T04).
2. Exports the pristine FreeRDP checkout **without `winpr/`** into `.freerdp/3ds/src/freerdp-core` and applies [`ports/freerdp/patches/`](../ports/freerdp/patches).
3. Configures FreeRDP with devkitPro's `3DS.cmake` and [`cmake/freerdp-3ds.cmake`](../cmake/freerdp-3ds.cmake): the WinPR 3DS cache (the T03 profile plus the 3DS overrides) and `FREERDP_UNIFIED_BUILD=OFF`, so FreeRDP finds the installed 3DS WinPR with `find_package(WinPR)`. The WinPR port and its probe results are therefore used once, and FreeRDP's own copy of WinPR cannot be picked up by accident.
4. Builds and installs `libfreerdp3.a` and `libfreerdp-client3.a` under `.freerdp/3ds/install/freerdp`.
5. Runs `make clean` and `make` for the app with `FREERDP_PREFIX`, `WINPR_PREFIX`, `OPENSSL_PREFIX` and `COMPAT_INCLUDE`. The app Makefile then includes [`ports/freerdp/freerdp-3ds.mk`](../ports/freerdp/freerdp-3ds.mk) and builds `source/rdp/rdp_client.c` and `rdp_session.c` instead of `rdp_stub.c`.
6. Checks that the weakly referenced symbols ([T04](winpr-3ds.md#linking-against-the-3ds-build)) and the FreeRDP core (`freerdp_connect`, `nla_client_begin`, `freerdp_tls_connect`, `SSL_connect`, `gdi_init`) are in `3ds-rdp.elf`, then prints library sizes and a `--gc-sections` size report.

A plain `make` still builds `3ds-rdp.3dsx` without FreeRDP; the **SELECT** probe then says it is not built. Run `make clean` when switching between the two builds. A clean run of the script takes about 95 s on a 4-core container, about 30 s when OpenSSL is reused. CI runs it in [`.github/workflows/freerdp-3ds.yml`](../.github/workflows/freerdp-3ds.yml), which replaces the T04 workflow, and uploads both `.3dsx` files, the map files and the report.

### Result (devkitARM r68, GCC 16.1.0, libctru 2.7.0)

| Measure | Value |
| --- | --- |
| `3ds-rdp.3dsx` | **3,378,824 bytes** (3.2 MiB); a plain `make` without FreeRDP is 218,944 bytes |
| `3ds-rdp.elf` text / data / bss | 3,231,284 / 25,964 / 101,060 bytes |
| FreeRDP + WinPR code and data retained | 967,728 bytes, without string literals |
| `libcrypto.a` / `libssl.a` retained | 1,358,477 / 284,971 bytes |
| String literals, all objects | 467,895 bytes (merged by `ld`, cannot be attributed) |
| newlib, libctru, libsysbase, libgcc | 248,424 bytes |
| Static archives (with debug info) | `libfreerdp3.a` 16,840,360, `libfreerdp-client3.a` 1,146,404, `libwinpr3.a` 4,819,444 |

As in [T03](freerdp-audit.md#result-x86-64-gcc-133-minsizerel), `text` and the string pool shift by a few hundred bytes with the work directory, because FreeRDP's log macros embed source paths; the CI artifact's report will differ slightly. The FreeRDP/WinPR total does not change.

Retained bytes per upstream directory, largest first:

| Directory | Bytes | Note |
| --- | ---: | --- |
| `libfreerdp/core` | 368,507 | Needed |
| `libfreerdp/core/gateway` | 106,493 | **Not needed.** RD Gateway; `transport.c` references it unconditionally (as in T03) |
| `libfreerdp/codec` | 79,596 | Partly needed (planar, interleaved, bitmap, bulk) |
| `libfreerdp/common` | 53,187 | Settings tables |
| `libfreerdp/crypto` | 39,805 | TLS, X.509, certificate store |
| `winpr/libwinpr/nt` | 36,280 | **Trim**: mostly the `NTSTATUS` name table |
| `libfreerdp/gdi` | 29,737 | Needed from T07 |
| `winpr/libwinpr/sspi/NTLM` | 27,882 | Needed |
| `libfreerdp/primitives` | 27,587 | Partly needed |
| `libfreerdp/cache` | 17,747 | Needed from T07 |
| `winpr/libwinpr/utils` (+ `wlog`, `collections`, `asn1`) | 47,769 | Needed |
| `winpr/libwinpr/timezone` | 14,120 | Trim |
| `winpr/libwinpr/crt` | 13,706 | Needed |
| `winpr/libwinpr/sspi` (+ `Negotiate`, `CredSSP`) | 26,973 | Needed |
| `libfreerdp/utils` | 10,834 | Partly needed |
| `client/common` | 10,655 | `client.c` only. The command-line and `.rdp` parsers are gone, because the 3DS client never calls them (T03 predicted this). |
| `winpr/libwinpr/sspi/Schannel` | 5,857 | **Not needed** |
| `libfreerdp/locale` | 3,888 | The keyboard layout tables are gone because the client sets the layout |
| Everything else | 47,105 | WinPR synch, file, crypto, the 3DS module (6,025), thread, registry, path, ncrypt, pool and small items |

Compared with the x86-64 reference (1,165,727 bytes of FreeRDP + WinPR), the ARM build keeps 967,728 bytes. The main differences are `client/common` (74 KB → 11 KB) and `locale` (32 KB → 4 KB), which a real client drops by not calling the parsers. The items marked **not needed** or **trim** add up to about 163 KB plus their strings. Removing them needs link stubs or narrow patches; it is left as the optional size task on the [checklist](freerdp-audit.md#t05-openssl-and-the-freerdp-core) until a hardware run shows size or memory to be a constraint.

## Port changes for FreeRDP

FreeRDP needed two source patches (0003 came with T08, 0004 with T18) and a few more C library pieces in the WinPR 3DS module. Every other file builds unchanged; the remaining compiler warnings are upstream deprecation notices.

### Upstream deviations

| Patch | File | Change | Reason | Upstream |
| --- | --- | --- | --- | --- |
| 0001 | `libfreerdp/crypto/x509_utils.c` | `fp_len` is `unsigned int`, not `UINT32` | `X509_digest()` takes `unsigned int*`. On 32-bit ARM `UINT32` is `unsigned long`, and GCC 14+ makes the mismatch an error. | Upstreamable (bug on 32-bit) |
| 0002 | `libfreerdp/utils/http.c` | Under `OPENSSL_NO_SOCK`, `freerdp_http_request()` fails with a log line instead of using `BIO_s_connect()` | A `no-sock` OpenSSL has no connect BIO, so the file does not compile with GCC 14+. The desktop reference build has the same latent problem and only links because `--gc-sections` drops the function. Only Azure AD uses it. | Upstreamable |
| 0003 (T08) | `libfreerdp/common/settings.c` | Without the graphics pipeline, `freerdp_settings_get_codecs_flags()` leaves out the pipeline codecs (ClearCodec, progressive, alpha, AVC), and planar while the colour depth is below 32 bpp | They are set up before connecting and sized for the desktop: 12.5 MB at 800 × 480, of which a classic 16 bpp session uses none. The client adds planar if a host chooses 32 bpp ([desktop-3ds.md](desktop-3ds.md#decoders-and-memory)) | Upstreamable in spirit (the function has a TODO for it) |
| 0004 (T18) | `libfreerdp/core/connection.c` | A Deactivate All before the first Demand Active sets the last error to `ERRINFO_SERVER_DENIED_CONNECTION` and logs that the server refused the client's capabilities; FreeRDP still ends the connection as before | GNOME Remote Desktop answers a client without the graphics pipeline that way. Upstream reports only `ERRCONNECT_CONNECT_TRANSPORT_FAILED`, which also starts a pointless second attempt; the client could not tell the refusal from a dropped connection ([pipeline-3ds.md](pipeline-3ds.md#how-a-connection-goes-now)) | Upstreamable (a clearer error) |

### C library additions (`ports/winpr/n3ds/`)

| Item | Provided as | Used by |
| --- | --- | --- |
| `include/sys/termios.h` | `struct termios`, `ECHO`/`ICANON`, `TCSANOW`/`TCSAFLUSH`; `tcgetattr`/`tcsetattr` fail with `ENOTTY`, `cfmakeraw` only clears the flags | FreeRDP's terminal passphrase prompt and POSIX signal handler. newlib's `<termios.h>` includes this header, which devkitARM does not ship. |
| `include/net/if.h` | `IF_NAMESIZE` only | `core/tcp.c`, `core/listener.c` include it and call nothing from it |
| `include/sys/socket.h` | `#include_next` plus `SO_KEEPALIVE` = `0x0008` | `freerdp_tcp_set_keep_alive_mode()`. libctru's option values use the BSD numbering, so the BSD value is used. Whether the SOC service honours it is not known; FreeRDP only logs a warning if not. |
| `include/netinet/in.h` | adds `IPV6_V6ONLY` | Server-side listener only |
| `popen`, `pclose`, `ctermid` | always fail | FreeRDP's askpass and TTY password prompts, which the client never uses |
| `umask` | returns 0 | Certificate store file creation. FAT has no modes. |

## Client backend (`source/rdp/`)

| File | Role |
| --- | --- |
| [`rdp_client.c`](../source/rdp/rdp_client.c) | Client entry point, settings, callbacks, connection thread. Uses only FreeRDP, WinPR, `diag` and `net_tcp_connect()`. |
| [`rdp_session.c`](../source/rdp/rdp_session.c) | The session controller: draws stages and the certificate prompt on the top screen, takes input, writes the summary. |
| [`rdp_stub.c`](../source/rdp/rdp_stub.c) | Built by a plain `make` instead of the two above. |
| [`include/rdp/rdp.h`](../include/rdp/rdp.h) | The interface between them and `main.c`. |

### Entry point and settings

`rdp_start()` fills `RDP_CLIENT_ENTRY_POINTS` itself (no `RdpClientEntry` export is needed in a static build), creates the context with `freerdp_client_context_new()` and applies the [runtime settings from the audit](freerdp-audit.md#runtime-settings-the-3ds-client-must-set) directly. The command-line parser is never called.

| Setting | Value |
| --- | --- |
| Security | `NlaSecurity` on; `TlsSecurity`, `RdpSecurity`, `ExtSecurity`, `AadSecurity` off |
| Certificates | `IgnoreCertificate`, `AutoAcceptCertificate`, `AutoDenyCertificate` off |
| Channels | `NetworkAutoDetect`, `SupportHeartbeatPdu`, `SupportMultitransport`, `DeviceRedirection`, `AudioPlayback`, `AudioCapture`, `RedirectClipboard` off |
| Graphics | `SupportGraphicsPipeline`, `RemoteFxCodec`, `NSCodec`, `GfxH264`, `GfxAVC444` off; `ColorDepth` 16; 800 × 480 |
| Paths and names | `ConfigPath` `/3ds/3ds-rdp`; `ClientHostname` and `ComputerName` `3DS-RDP` (WinPR would report `192`, [T04](winpr-3ds.md#hardware-results)); `KeyboardLayout` 0x0409 |
| Target | `ServerHostname`, `ServerPort` and `TcpConnectTimeout` from the T02 harness configuration |

### Callbacks

| Callback | 3DS implementation |
| --- | --- |
| `rdpTransportIo.TCPConnect` | `net_tcp_connect()` from T02, which decides connect completion by re-calling `connect()` and peeking instead of trusting `SO_ERROR` and `poll()`. Its wait callback cancels as soon as FreeRDP is aborted. The connected socket is set back to blocking (as FreeRDP's own connect leaves it), gets `TCP_NODELAY` and a 32 KiB receive buffer, and its address is stored as `ClientAddress`. A timeout is reported as "timed out: unreachable, filtered or closed port", because the 3DS reports a refused non-blocking connect as a timeout. Only the connect is replaced; TLS and PDU I/O stay upstream. |
| `rdpTransportIo.TLSConnect` | The default, wrapped to time the TLS stage |
| `VerifyCertificateEx`, `VerifyChangedCertificateEx` | The [certificate decision](#certificate-decision) |
| `AuthenticateEx` | Marks the NLA stage and returns `FALSE`: T05 does not collect credentials. FreeRDP then ends the connection with `ERRCONNECT_CONNECT_CANCELLED`. T06 replaces this. |
| `PostConnect` / `PostDisconnect` | `gdi_init(PIXEL_FORMAT_RGB16)` / `gdi_free`. Not reached in T05, but it links the GDI path T07 needs, so the size figures include it. |
| `LogonErrorInfo` | Logged |
| `GetAccessToken`, `ChooseSmartcard`, `PresentGatewayMessage` | `client_failsafe_get_access_token` and `NULL`: libfreerdp-client's defaults prompt on a terminal |
| `StateChanged` event | Every FreeRDP connection state is logged; MCS and later states mark the session stage |

### Threads

`freerdp_connect()` and the session loop run on a thread created with WinPR's `CreateThread` and a 256 KiB stack (libctru's pthread default is 32 KiB). Per-thread state is then freed when it ends ([T04](winpr-3ds.md#thread-local-keys-n3ds_tlsc)). The thread runs at libctru's pthread priority (0x3F), below the main thread, which only draws and blocks in `gspWaitForVBlank`. The main thread reads a copy of the status under a lock, answers the certificate prompt and joins the thread at the end.

`diag` became thread-safe for this. A line logged on another thread is written to the SD log at once, and its screen copy is queued until the main thread calls `diag_pump()`, because libctru's console is not thread-safe and `consoleSelect()` is global. Up to 32 lines are queued. Beyond that only the log file gets them, and the screen says how many were left out.

### Certificate decision

FreeRDP first checks the chain and host name, then its certificate store under `ConfigPath`. Only if both fail does it call the callback. There is no CA bundle on the 3DS yet, so in practice every host reaches the callback. The callback:

- logs the host, port, common name, subject, issuer, SHA-256 fingerprint and the mismatch/changed flags (and the old fingerprint for a changed certificate);
- shows them on the top screen and blocks the connection thread until the user decides;
- returns 2 (accept for this connection only) for **A** and 0 (reject) for **B**. An abort also rejects.

There is no accept-all setting, and nothing is written to the certificate store, so the next connection asks again. Remembered decisions and the changed-key flow are T13. A rejection fails TLS with `ERRCONNECT_TLS_CONNECT_FAILED` and the note "certificate rejected".

### Stages

The probe records these stages and the time spent in each. The furthest one reached is the failure stage when the connection ends.

| Stage | From | Until | Typical failure |
| --- | --- | --- | --- |
| `setup` | **SELECT** | `TCPConnect` | context or settings (would be a bug) |
| `tcp` | `TCPConnect` | connected socket | DNS, unreachable, timeout (including a closed port) |
| `x224` | connected | `TLSConnect` | `ERRCONNECT_SECURITY_NEGO_CONNECT_FAILED` when the host refuses NLA; a stall if the port is not RDP (**B** aborts) |
| `tls` | `TLSConnect` | NLA asks for credentials | handshake failure, certificate rejected |
| `nla` | credential request | — | T05 always stops here: `ERRCONNECT_CONNECT_CANCELLED`, "NLA wants credentials" |
| `session` | MCS | disconnect | Not reached in T05 |

**Reaching `nla` is the T05 success result**: TCP connected through the 3DS callback, the host accepted NLA in the X.224 exchange, and the TLS handshake and certificate decision completed.

### Memory

The probe samples the heap every frame and at every logged stage, and logs the start, sampled peak and end heap, the arena size, and the heap after the context is freed. Peak heap is sampled rather than tracked, so a short spike between frames can be missed. The `arena` figure (what newlib took from the system) is a hard upper bound. Compare "context freed" with "start" across repeated probes to look for leaks.

## Desktop loopback check

The 3DS cannot be run here, so `rdp_client.c` was compiled **unchanged** for Linux with the T03 desktop reference libraries (same pins and profile), with ASan and UBSan, and with small host stand-ins for `<3ds.h>`, `diag` and `net_tcp_connect()` (a non-blocking connect in 20 ms slices with the same wait callback). A driver polled `rdp_get_status()` and answered the prompt the way `rdp_probe.c` does. The server was Ubuntu's `freerdp-shadow-cli3` 3.32.1 on Xvfb, with NLA through an NTLM SAM file. That is the mechanism GNOME Remote Desktop uses; it is not Windows. The stand-ins are not committed.

| Case | Result |
| --- | --- |
| Accept the certificate | `tcp` → `x224` → `tls` (cert prompt with SHA-256 fingerprint and name-mismatch flag) → `nla` → `ERRCONNECT_CONNECT_CANCELLED`, "NLA wants credentials". About 75 ms in all. |
| Reject the certificate | Fails in `tls`: `ERRCONNECT_TLS_CONNECT_FAILED`, "certificate rejected" |
| Abort while the prompt is open | Fails in `tls` within one 100 ms wait: `ERRCONNECT_CONNECT_CANCELLED`, "aborted by user" |
| Host with TLS security only (`/sec:tls`) | Fails in `x224`: `ERRCONNECT_SECURITY_NEGO_CONNECT_FAILED`. No fallback from NLA. |
| Port that accepts and never answers | Waits in `x224`; abort ends it at once with `ERRCONNECT_CONNECT_CANCELLED` |
| Closed port | Fails in `tcp`: `ERRCONNECT_CONNECT_FAILED`. On Linux the refusal is visible; on the 3DS it shows as the timeout above. |
| 5 rounds each of accept and reject, ASan + LeakSanitizer | No errors, no leaks |
| 40 rounds, no sanitizer | Heap growth falls from about 10 KB per round at first to about 260 B per round after round 20. glibc's `mallinfo2` only counts the main arena, so this is inconclusive. The 3DS figure (one newlib heap) is the one to trust. |

The shadow server's own certificate has no subject, so the common name and issuer lines were empty. That is the server's certificate, not the client.

**This is not evidence for T05's hardware result.** It shows that the callbacks, the stage bookkeeping, the decision handshake between threads and the cleanup work with FreeRDP. It does not test the 3DS socket layer, the WinPR port under FreeRDP, timing on the ARM11, or a Windows host.

## Hardware test procedure

1. Build with `scripts/freerdp-3ds-build.sh` (or download the `freerdp-3ds` CI artifact) and copy `3ds-rdp.3dsx` to `sdmc:/3ds/`.
2. Use a stock Windows Pro, Enterprise or Server host with Remote Desktop on and **NLA required** (the default). No companion software. Note the Windows edition and build.
3. In the app, set the host with **X** (and the port with **Y** if it is not 3389). Optionally press **A** for a T02 TCP probe first.
4. Press **SELECT**. Watch the stages on the top screen.
5. At the certificate prompt, compare the SHA-256 fingerprint with the host's. On the host, run `Get-ChildItem Cert:\LocalMachine\"Remote Desktop"` in PowerShell and compare the `Thumbprint`. That is SHA-1, so note both. Press **A** to accept for this connection.
6. Expected end: stage `nla`, `ERRCONNECT_CONNECT_CANCELLED`, "NLA wants credentials". Press **A** or **B** to close the probe.
7. Repeat **SELECT** a few times (accept, then reject once, then **B** during `x224` or at the prompt) and compare the "context freed" heap with the start heap each time.
8. Exit with **START** and copy `diag.log` and `rdp-wlog.log` from `sdmc:/3ds/3ds-rdp/`. Record the results below.

The logs contain no credentials: T05 never asks for any. `rdp-wlog.log` holds FreeRDP's own messages at INFO level and is restarted once it passes 512 KiB.

## Hardware results

**Run 1** (New 3DS, 18 October 2026, the PR's CI build, `.3dsx` 3,379,276 bytes): every probe failed in `setup` with "freerdp_client_context_new failed", about 60–170 ms after **SELECT**, three times in a row, before any network traffic. `rdp-wlog.log` had one line per attempt: `GetKnownPath: Path KNOWN_PATH_HOME is nullptr`.

- **Cause:** `freerdp_settings_new()` (`libfreerdp/core/settings.c`) refuses to create a client context when WinPR cannot resolve a home directory: it stores `HomePath` and derives the default `ConfigPath` from it, before the client can set either. The 3DS has no `HOME` (the T04 test logged "HOME unset"). The desktop check always had one, so it did not show this. Unsetting `HOME` on Linux reproduces the failure exactly.
- **Fix:** `rdp_start()` sets `HOME` to `/3ds/3ds-rdp` when it is unset, before creating the context. `ConfigPath` is still set explicitly. On Linux with `HOME` and `XDG_CONFIG_HOME` unset, accept, reject and abort-at-prompt now behave as in the loopback table.
- **Good news from the run:** WinPR's WLog file appender, the probe UI, the summary and the cleanup all worked. Heap was 1,043K → 1,046K after the first context attempt and stayed at 1,046K across the next two, so failed setups do not leak.

**Run 2** (New 3DS, 18 October 2026, CI build with the `HOME` fix, `.3dsx` 3,379,364 bytes). The host at 192.168.1.12 is **GNOME Remote Desktop** (certificate CN `GNOME`), not Windows. **Result: reached `nla`** (TCP through the 3DS callback, X.224 with NLA accepted, TLS handshake and certificate decision), then stopped as designed with `ERRCONNECT_CONNECT_CANCELLED`, "NLA wants credentials".

| Item | Result |
| --- | --- |
| Console and host | New 3DS; GNOME Remote Desktop (edition not recorded) |
| Furthest stage and error | `nla`, `ERRCONNECT_CONNECT_CANCELLED` (expected end for T05) |
| `setup` / `tcp` / `x224` | 303 / 79 / 36 ms. The TCP connect itself took 22 ms. |
| `tls` | 5,401 ms, of which about 570 ms is the handshake up to the prompt and 4,820 ms the user reading it |
| Certificate prompt | CN, subject, issuer, SHA-256 fingerprint, self-signed and name-mismatch shown and logged correctly; accepted for this connection |
| Heap | start 1,043K; **18,797K at `tcp`**; sampled peak 19,017K; 8,326K after disconnect; 1,289K after the context was freed. Arena 19,051K. |
| Repeated probes | Two more probes (to 192.168.1.64, which timed out in `tcp`: nothing listening there) started and ended at 1,289K. The +246K after the first probe is one-time global state (OpenSSL, WLog), not a per-connection leak. |
| Timeout path | `tcp` FAIL after 5,000 ms with "timed out: unreachable, filtered or closed port", as designed |
| `.3dsx` size | 3,379,364 bytes |
| Not tried | **B** at the prompt and **B** while connecting. The loopback check covers both. |

Findings:

- **Heap before TCP is about 17.7 MB.** Run 3's checkpoints split it (see below). It is FreeRDP's own up-front allocation, not something 3DS-specific: an earlier Linux trace missed it because it only counted `malloc`/`calloc`, not aligned allocations.
- **`SO_RCVBUF` and `SO_KEEPALIVE` are rejected by the SOC service.** Both are logged and ignored; neither stopped the connection.
- **`x509_utils_from_pem: BIO_new failed` and "REMOTE HOST IDENTIFICATION HAS CHANGED"** in `rdp-wlog.log` are harmless. FreeRDP looks for a stored certificate (`/3ds/3ds-rdp/server/<host>_<port>.pem`), finds none because T05 stores nothing, and prints its misleading changed-key block, as the [audit](freerdp-audit.md#runtime-settings-the-3ds-client-must-set) noted. The prompt correctly says "not trusted", not "changed".
- **`OpenSSL LEGACY provider failed to load`** is expected: MD4 and RC4 come from WinPR ([audit](freerdp-audit.md#tlscrypto-backend)).

**Run 3** (New 3DS, 18 October 2026, CI build with the heap checkpoints, `.3dsx` 3,379,720 bytes). **Both hosts reached `nla`**:

| Item | GNOME Remote Desktop (192.168.1.12) | **Windows** (192.168.1.15) |
| --- | --- | --- |
| Furthest stage and error | `nla`, `ERRCONNECT_CONNECT_CANCELLED` | `nla`, `ERRCONNECT_CONNECT_CANCELLED` |
| `setup` / `tcp` / `x224` | 364 / 98 / 36 ms | 265 / 102 / 123 ms |
| `tls` to the prompt (handshake) | about 560 ms | about 470 ms |
| Certificate | CN `GNOME`, self-signed, name mismatch | CN `DESKTOP-79P3JDR`, self-signed, name mismatch; SHA-256 `65:b8:9a:8f:…:4d:07` |
| Heap after the context was freed | 1,289K (start 1,043K: one-time global state) | 1,289K (start 1,289K) |

Heap checkpoints, the same on both hosts:

| Point | Heap | Step |
| --- | ---: | --- |
| before context | 1,044K | |
| after context | 7,951K | **+6.9 MB**: bulk compression contexts (two XCRUSH at 2.6 MB, two NCRUSH, four MPPC), created in `rdp_new()` |
| after thread start | 8,212K | +260K: the 256 KiB connection thread stack |
| at pre-connect | 8,212K | |
| at `tcp` | 18,797K | **+10.5 MB**: `rdp_client_connect()` creates the decoders before connecting |
| after disconnect | 8,326K | decoders freed |
| after context free | 1,289K | |

On Linux, with aligned allocations counted, the decoder step is 12.5 MB at 800 × 480: progressive 3.6 MB, ClearCodec 1.9 MB and planar 6.75 MB (four buffers sized for the desktop). Progressive and ClearCodec are graphics-pipeline codecs that this client never uses. A small patch to `freerdp_settings_get_codecs_flags()` that skips them while the pipeline is off took the Linux step from 12.5 MB to 7.0 MB, and the connection still reached `nla`. On the 3DS that would take the peak from about 19 MB to about 13.5 MB. It is **deferred** to a later memory pass, so the hardware-tested build stays the one in this change. Planar is used for 32 bpp classic bitmaps. At 16 bpp the host should send interleaved RLE, so T07 can check whether planar is needed at all.

Windows took 123 ms for X.224 against GNOME's 36 ms, and both TLS handshakes took about 0.5 s on the ARM11 (RSA-2048 server keys).

**T05 is met on hardware:** a New 3DS reaches TLS negotiation and the NLA credential request on stock Windows and GNOME hosts, with binary size, peak heap and failure stage recorded. Credentials are T06.

## CIA access control (T24)

[`cia/3ds-rdp.rsf`](../cia/3ds-rdp.rsf) started as the generic homebrew template, which grants nearly every system call and service. The app parses data from a network host through FreeRDP, OpenSSL and the codecs, so a memory-safety bug anywhere in that stack runs with whatever the title is allowed. The RSF now grants only what the app, WinPR and libctru call; each entry has a comment there naming its user. This applies to the `.cia` only: the `.3dsx` runs with the Homebrew Launcher's permissions.

The list comes from the app and WinPR port sources and from libctru's own calls behind them (srv, APT, GSP, HID, FS, the allocators, threads and synchronization, the swkbd applet, `osSetSpeedupEnable`). FreeRDP and OpenSSL make no system or service calls of their own; they go through newlib, WinPR and the socket layer.

| Kind | Granted |
| --- | --- |
| System calls (26) | `ControlMemory`, `QueryMemory`, `ExitProcess`, `CreateThread`, `ExitThread`, `SleepThread`, `ReleaseMutex`, `CreateEvent`, `SignalEvent`, `ClearEvent`, `CreateMemoryBlock`, `MapMemoryBlock`, `UnmapMemoryBlock`, `CreateAddressArbiter`, `ArbitrateAddress`, `CloseHandle`, `WaitSynchronization1`, `WaitSynchronizationN`, `DuplicateHandle`, `GetSystemTick`, `ConnectToPort`, `SendSyncRequest`, `GetResourceLimit`, `GetResourceLimitLimitValues`, `GetResourceLimitCurrentValues`, `Break` |
| Services (11) | `APT:U`, `ac:u`, `cfg:u`, `fs:USER`, `gsp::Gpu`, `hid:USER`, `ir:rst`, `ps:ps`, `ptm:sysm`, `soc:U`, `ssl:C` |
| Memory and I/O | None: no `IORegisterMapping` (the DSP mapping is gone) and no `MemoryMapping` (VRAM; the framebuffers are in the linear heap) |
| Dependencies | `ac`, `cfg`, `gsp`, `hid`, `ir`, `ps`, `ptm`, `socket`, `ssl` |

Removed, among others: `KernelSetState`, `OpenProcess`, `MapProcessMemory`/`UnmapProcessMemory`, `ControlProcessMemory`, the DMA calls, `BindInterrupt`/`UnbindInterrupt`, `CreatePort`/`AcceptSession`/`ReplyAndReceive*`, `ControlPerformanceCounter`, `GetThreadContext`, the timer, mutex-creation and semaphore calls; and the camera, microphone, IR, news, BOSS, StreetPass, friends, HTTP, AM, PXI, MCU, local-wireless, RO loader, Y2R, DSP, CSND, `cfg:i`, `cfg:nor` and `ndm:u` services.

Notes on the list:

- **`ir:rst`** is not used by the app, but libctru's `hidInit()` opens it on a New 3DS (for ZL/ZR and the C-Stick) and returns an error if it cannot.
- **`ptm:u` and `gsp::Lcd`** were expected from the source but nothing opens them: the CPU speed goes through `ptm:sysm`, and neither the app nor libctru's APT, GSP or swkbd code uses the LCD service. They are left out; add them back only if the hardware run shows a failure.
- libctru asks for some **privileged names first** (`APT:S`/`APT:A`, `ac:i`, `cfg:i`/`cfg:s`, `hid:SPVR`) and falls back to the user service when srv refuses. Those refusals are expected.
- **Custom firmware may relax these checks.** Luma3DS and similar firmware can patch the kernel's system-call check and the service access check, and some setups do so for every title. The trimmed RSF limits the damage on a stock-like setup, not on every console.

`makerom` 0.18.4 builds the CIA from this RSF, and the exheader holds exactly the services, dependencies and system calls above (checked by decoding the exheader of a test build).

### Hardware run

**Not done yet.** The trimmed CIA has not been installed on a console. Until it passes on hardware, treat the list as derived from source. A missing system call faults at the call; a missing service makes the service's init fail (usually shown on screen or in `diag.log`).

Procedure, on a New 3DS and on an Old 3DS if available, with the CIA installed through FBI:

1. Boot from the HOME Menu. The profile list appears.
2. Settings: set the CPU speed to 804 MHz (New 3DS), turn Passwords on (the console secret, `cfg:u`) and save.
3. A classic session and a graphics-pipeline session (New 3DS) to a Windows host, with a saved password.
4. The software keyboard: type a host name and a password, and use the in-session keyboard.
5. Drop the connection (disconnect the host from the network for a moment) and let the app reconnect.
6. HOME Menu during a session and back; close and reopen the lid.
7. Exit with **START**, then from the HOME Menu.

Record the console, firmware, CIA build, and any step that failed with its `diag.log` lines here.

## Open items

- **Memory pass (deferred):** skip the graphics-pipeline decoders when the pipeline is off (about 5.5 MB, see run 3), then planar (about 6.7 MB at 800 × 480) and the bulk compression contexts (6.9 MB). This matters for T07 and the Old 3DS budget.
- **Thread stack use.** 256 KiB is a guess with margin. Measure it, for example by filling the stack with a pattern.
- **SOC calls from two threads.** The main thread makes no socket calls while the probe runs, so this is still unmeasured ([T04 limitations](winpr-3ds.md#limitations-and-missing-apis)).
- **CA bundle.** None is shipped, so trusted certificates also reach the prompt. Decide in T13.
- **Size work** (optional): gateway, `ntstatus` strings, timezone tables and Schannel, about 163 KB.
