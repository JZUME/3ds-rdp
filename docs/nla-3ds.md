# NLA on 3DS (T06)

**Status:** The client authenticates with CredSSP (SPNEGO → NTLMv2) using a user name and password typed on the 3DS, continues through the RDP connection sequence into an active session, and disconnects cleanly when the user presses **B**. Certificates go through an explicit decision path, and a changed certificate is rejected without asking. On Linux, the unchanged backend source was run against a FreeRDP NLA server on loopback, with every case below ([desktop loopback check](#desktop-loopback-check)). **Not yet run on hardware against Windows.** T06 is done only when the [hardware procedure](#hardware-test-procedure) passes on a stock NLA-required Windows host.
**Date:** 18 October 2026
**Issue:** [T06](https://github.com/soup-bowl/3ds-rdp/issues/6)
**Scope:** Credential entry, CredSSP/NTLMv2, certificate decisions for trusted, self-signed and changed certificates, wrong-password handling, the connection sequence after NLA, and a clean disconnect. Drawing the desktop is T07. Remembered certificate decisions on the SD card are T13.

## What changed from T05

| Area | T05 | T06 |
| --- | --- | --- |
| Credentials | `AuthenticateEx` declined, so the probe stopped at `nla` | User name and password asked for **before** connecting and set in FreeRDP's settings, so FreeRDP never calls `AuthenticateEx` |
| `nla` stage | Ended at the credential request | Covers the whole CredSSP exchange, from the end of TLS to the first MCS state |
| `session` stage | Not reached | MCS, licensing, capabilities exchange, activation, then the session until **B** or the server ends it |
| Certificate decision | Accept for this connection or reject; asked again every time | Accept until the app exits (in memory only) or reject. The same certificate is accepted again without a prompt; a different one for the same host and port is rejected |
| Changed certificate | Shown in the prompt | Rejected without a prompt |
| Multitransport flags | FreeRDP default (`TRANSPORT_TYPE_UDP_FECR`) | 0. [Below](#multitransport-flags) |

## Credentials

**SELECT** opens the system keyboard twice, before anything connects:

1. **User**, pre-filled with the last user name typed in this run. `DOMAIN\user` sets the domain. Anything else, including a Microsoft account e-mail address or `user@domain`, is sent as the user name with no domain, which NTLM accepts. A local account is just its name.
2. **Password**, in password mode (each character is hidden after a short delay). An empty password is refused, because Windows does not allow blank-password network logons by default.

Cancelling either keyboard cancels the probe. Asking first keeps typing time out of the server's CredSSP exchange and out of the connection timings, and FreeRDP does not need its credential callback. `AuthenticateEx` is still installed: if FreeRDP asks anyway (for example after a server redirection that sends no credentials), it declines with the note "credentials requested again" rather than prompting while a server waits.

### Keeping the password secret

- The password is never logged, displayed or written to the SD card. `diag.log` gets the user name and domain only. `rdp-wlog.log` stays at INFO level, where FreeRDP and WinPR log no credentials. The loopback check searched both logs for the test passwords and found none.
- `rdp_start()` copies the password into FreeRDP's settings and wipes the caller's buffer with a non-elidable loop (`rdp_wipe()`) on every path, including failures. The probe also wipes its whole credentials struct.
- FreeRDP keeps the password in the context's settings (and its backup copy) until the context is freed, and frees setting strings with `winpr_zfree()`, which clears them. WinPR's NTLM identity is cleared the same way when NLA is freed. The context is freed when the probe screen closes.
- The user name is remembered in memory for the next prompt and never saved.
- **Known gap:** libctru's software keyboard hands the text back through a shared-memory block that it frees without clearing (`swkbdInputText()` in `libctru/source/applets/swkbd.c`, v2.7.0). The password can therefore stay in freed heap memory until something reuses it. Nothing in the app reads freed memory, and this is acceptable for the experiment, but a release build should clear that block (for example with a patched `swkbdInputText()` or a wrapper that allocates it).

## Authentication path

FreeRDP's NLA code runs unchanged: CredSSP over the TLS channel, with an SPNEGO (Negotiate) token. The build has no Kerberos (`WITH_KRB5=OFF`), so SPNEGO offers NTLM only. WinPR's NTLM defaults to NTLMv2 (`LmCompatibilityLevel` 3) with a message integrity code. Once the server accepts the NTLM exchange and the TLS public key binding, CredSSP sends the credentials inside TLS and the RDP connection sequence begins.

When the first MCS state is reached, the client logs the negotiated protocol from `FreeRDP_SelectedProtocol`: `HYBRID (CredSSP)` (0x2) or `HYBRID_EX (CredSSP, EUA)` (0x8, with Early User Authorization). TLS-only and standard RDP security are still off, so a host that refuses NLA fails in `x224` and never downgrades.

### Logon errors

A failed NLA logon ends in the `nla` stage with FreeRDP's error and a short note:

| FreeRDP error | Note shown |
| --- | --- |
| `ERRCONNECT_LOGON_FAILURE`, `ERRCONNECT_WRONG_PASSWORD` | logon failed: wrong user name or password |
| `ERRCONNECT_AUTHENTICATION_FAILED` | NLA authentication failed (see `rdp-wlog.log`) |
| `ERRCONNECT_ACCESS_DENIED` | access denied: user may not log on remotely |
| `ERRCONNECT_ACCOUNT_LOCKED_OUT`, `_DISABLED`, `_EXPIRED`, `_RESTRICTION` | account locked out / disabled / expired / restriction |
| `ERRCONNECT_PASSWORD_EXPIRED`, `_MUST_CHANGE` | password expired or must change |
| `ERRCONNECT_LOGON_TYPE_NOT_GRANTED` | logon type not granted |

There is no automatic retry. Each wrong password counts towards the host's account lockout policy, so the user starts the next attempt with **SELECT**.

## Certificate decision path

FreeRDP checks the server certificate with OpenSSL (chain and host name), then against its certificate store under `ConfigPath` (`/3ds/3ds-rdp/server/<host>_<port>.pem`). Only if neither accepts it does it call the client. The client never writes to the store and has no accept-all setting.

| Case | What happens | `cert` line on screen and in the summary |
| --- | --- | --- |
| Chain and name verify, or the store holds the same certificate | Accepted by FreeRDP with no prompt; logged | `trusted (CA chain or store)` |
| Self-signed, unknown CA or name mismatch, first time in this run | Prompt with host, CN, issuer, SHA-256 fingerprint and mismatch flag. **A** accepts until the app exits (in memory, not saved); **B** rejects | `accepted by user` / `rejected by user` |
| The same certificate again in this run | Accepted without a prompt; the fingerprint is logged | `accepted earlier in this run` |
| A different certificate for a host and port accepted earlier in this run | **Rejected without a prompt.** Both fingerprints are logged. Restart the app to accept a legitimately renewed certificate | `rejected: changed (since accepted in this run)` |
| The store holds a different certificate for the host (`VerifyChangedCertificateEx`) | **Rejected without a prompt** | `rejected: changed (certificate store)` |
| A reconnect inside one connection (for example a deactivate-reactivate) | FreeRDP keeps the accepted certificate in the settings and accepts the same one silently | unchanged; logged as "cert unchanged since accepted on this connection" |

Up to 8 accepted certificates are remembered per run. There is still no CA bundle on the 3DS, so in practice every Windows host with its default self-signed certificate reaches the prompt. The "trusted" row needs a CA bundle or a store file. T13 decides how to ship and remember those.

## Multitransport flags

FreeRDP's client settings default to `MultitransportFlags = TRANSPORT_TYPE_UDP_FECR`. With `SupportMultitransport`, `SupportHeartbeatPdu` and `NetworkAutoDetect` off (as the audit requires, because each one makes FreeRDP load `rdpdr`), the client asks for no message channel, but `gcc_write_client_multitransport_channel_data()` still sends those flags. A server that honours them sends an Initiate Multitransport Request on the message channel during the connection sequence. The client has not joined that channel, logs "MCS message channel id == 0" and "unexpected MCS channel id 0000", and fails at capabilities exchange with `ERRCONNECT_CONNECT_TRANSPORT_FAILED`.

The FreeRDP server did exactly this in the loopback check. A Windows host with UDP transport enabled (the default) decides whether to send that request from the same flags, so it could fail the same way. The client now sets `FreeRDP_MultitransportFlags` to 0, so it sends no multitransport flags and skips the bootstrapping state. With that one change the loopback connection reached an active session.

## Stages and figures

| Stage | From | Until | Typical failure |
| --- | --- | --- | --- |
| `setup` | credentials entered | `TCPConnect` | context or settings |
| `tcp` | `TCPConnect` | connected socket | DNS, unreachable, timeout |
| `x224` | connected | `TLSConnect` | host refuses NLA |
| `tls` | `TLSConnect` | handshake and certificate decision done | handshake failure, certificate rejected or changed |
| `nla` | TLS done | first MCS state | wrong password and the other [logon errors](#logon-errors) |
| `session` | first MCS state | disconnect | capabilities or activation failure; otherwise the session runs until **B** (`disconnected by user`) or the server ends it |

The screen and the summary in `diag.log` also show:

- `cert`: how the certificate was decided ([above](#certificate-decision-path)).
- `sec`: the negotiated protocol.
- `connect`: start of the connection to the session being active, **without** the time spent at the certificate prompt (`user waits`).
- The heap at start, the sampled peak and the end, the arena, and after the context is freed (as in T05). A new checkpoint, `rdp heap session active`, is logged once the session is up.
- How the session ended: by the user (a clean disconnect: FreeRDP sends the user-requested Disconnect Provider Ultimatum) or by the server, with the server's error info (`freerdp_error_info()`) logged.

`gdi_init()` (RGB565, 800 × 480) runs in `PostConnect`, so FreeRDP decodes the host's updates into a 750 KiB GDI surface during the session. Nothing is drawn on the 3DS screen yet (T07).

## Desktop loopback check

As in [T05](freerdp-3ds.md#desktop-loopback-check), `source/rdp/rdp_client.c` was compiled **unchanged** for Linux against the T03 desktop reference libraries (FreeRDP 3.32.2, OpenSSL 3.5.9, the minimal profile), with `-Wall -Wextra` and with ASan and UBSan, plus host stand-ins for `<3ds.h>`, `diag` and `net_tcp_connect()` and a driver that plays the probe's part. The server was Ubuntu's `freerdp-shadow-cli3` 3.32.1 on Xvfb with NLA through a WinPR NTLM SAM file holding a local user (`tester`) and a domain user (`TESTDOM\duser`). The stand-ins are not committed. The 3DS cross-build (`scripts/freerdp-3ds-build.sh` in the `devkitpro/devkitarm` image) also builds the final source, at 3,382,776 bytes for `3ds-rdp.3dsx` (T05: 3,379,720); its only warnings are the upstream deprecation notices from T05. A plain `make` still builds without FreeRDP.

| Case | Result |
| --- | --- |
| Correct password, accept the certificate | `tcp` → `x224` → `tls` (prompt) → `nla` → `session`. `HYBRID (CredSSP)`, GDI 800 × 480 RGB565, session active about 60 ms after the start; **B** after 3 s: `disconnected by user`, and the server logged `ERRINFO_LOGOFF_BY_USER` |
| Before the multitransport fix | NLA succeeded, then `ERRCONNECT_CONNECT_TRANSPORT_FAILED` at capabilities exchange, as [above](#multitransport-flags) |
| Same server again in the same run | No prompt, `accepted earlier in this run`, session active |
| Wrong password | Fails in `nla`: `ERRCONNECT_LOGON_FAILURE`, "logon failed: wrong user name or password". The server logged an NTLM MIC verification failure, as expected for a wrong NTLMv2 response |
| `TESTDOM\duser` | Session active |
| Server certificate replaced, same run | Fails in `tls` without a prompt: `rejected: changed (since accepted in this run)`, both fingerprints logged |
| Reject at the prompt | Fails in `tls`: `ERRCONNECT_TLS_CONNECT_FAILED`, `rejected by user` |
| Store file with a different certificate | Fails in `tls` without a prompt: `rejected: changed (certificate store)` |
| Store file with the same certificate | No prompt, `trusted (CA chain or store)`, session active |
| Server certificate from a test CA, CA given through `SSL_CERT_FILE`, connecting by name | No prompt, `trusted (CA chain or store)`, session active |
| Same server without the CA, or by IP address with the CA | Prompt (unknown issuer, or name mismatch) |
| Secrets in the logs | None of the three test passwords appears in the `diag` log or `rdp-wlog.log` |
| ASan, UBSan, LeakSanitizer over all of the above | No errors, no leaks |
| 20 sessions then a wrong password, no sanitizer | glibc heap growth falls from about 490 KB after the first session (one-time global state) to 0 B in most rounds from round 12 (main arena only; see the T05 caveat) |

The shadow server's own certificate has no subject or issuer, so those prompt lines were empty for it. FreeRDP's sample server is not Windows. **This is not evidence for T06's hardware result.** It shows that the credential handling, NLA, the certificate paths, the connection sequence and the disconnect work with FreeRDP's code. It says nothing about Windows, the 3DS's network stack under a longer session, or timing on the ARM11.

## Hardware test procedure

1. Build with `scripts/freerdp-3ds-build.sh` (or download the `freerdp-3ds` CI artifact) and copy `3ds-rdp.3dsx` to `sdmc:/3ds/`.
2. Use a stock Windows Pro, Enterprise or Server host with Remote Desktop on and **"Require devices to use Network Level Authentication" ticked** (the default). Do not change any other Remote Desktop setting. Record the edition and build (`winver`). Use an account that is allowed to sign in remotely: a local account, or a Microsoft account with its e-mail address and **password** (a Windows Hello PIN does not work over NLA).
3. In the app, set the host with **X** (and the port with **Y** if it is not 3389). Press **SELECT**, type the user name and the password.
4. At the certificate prompt, compare the SHA-256 fingerprint with the host's (`Get-ChildItem Cert:\LocalMachine\"Remote Desktop"` shows the SHA-1 thumbprint; note both). Press **A**.
5. Expected: `nla` ok, `session` with `result SESSION ACTIVE`, `sec HYBRID (CredSSP)` or `HYBRID_EX`. Leave it for about 30 s, then press **B**. Expected: `connected, disconnected` and "disconnected by user". On the host, the session should show as disconnected (`qwinsta`), not active. Press **A** to close.
6. Repeat **SELECT** with the correct password at least four more times. The second and later runs should not show the prompt (`accepted earlier in this run`). Compare the "context freed" heap each time.
7. **Wrong password:** **SELECT** with a wrong password once. Expected: fails in `nla` with "logon failed: wrong user name or password". Then the correct password once more, to show the host still accepts it.
8. **Certificate:** restart the app, **SELECT**, and press **B** at the prompt: expected `rejected by user`. If you can change the host's RDP certificate (or point the same host name at a second Windows host), do it after accepting the first one in the same run: expected `rejected: changed` without a prompt.
9. Exit with **START** and copy `diag.log` and `rdp-wlog.log` from `sdmc:/3ds/3ds-rdp/`. Check that neither contains the password. Record the results below.

## Hardware results

Not run yet. Record, per the issue:

| Item | Result |
| --- | --- |
| Console | |
| Windows edition and build | |
| NLA required on the host, unchanged | |
| Negotiated security (`sec`) | |
| Connection time (`connect`, without user waits); `tls` and `nla` stage times | |
| Peak heap (sampled), arena, heap after context free | |
| Repeated attempts (at least 5) | |
| Wrong-password behaviour | |
| Certificate behaviour (prompt, remembered, rejected, changed) | |
| Clean disconnect (3DS and host side) | |
| `.3dsx` size | |

## Open items

- **Hardware run** against stock Windows (above). This is the first decisive feasibility gate.
- **Microsoft accounts** sign in with the e-mail address as the user name. If a host rejects that, try `MicrosoftAccount\name@example.com`.
- **Keyboard shared memory** is not cleared after password entry ([above](#keeping-the-password-secret)).
- **Account lockout:** there is no retry limit in the client; the host's lockout policy applies.
- **Kerberos-only** hosts and domains are still out of scope (`WITH_KRB5=OFF`).
- **CA bundle and remembered decisions** on the SD card: T13.
