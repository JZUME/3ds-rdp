# NLA on 3DS (T06)

**Status:** The client authenticates with CredSSP (SPNEGO → NTLMv2) using a user name and password typed on the 3DS, continues through the RDP connection sequence into an active session, and disconnects cleanly when the user presses **B**. Certificates go through an explicit decision path, and a changed certificate is rejected without asking. On Linux, the unchanged backend source was run against a FreeRDP NLA server on loopback, with every case below ([desktop loopback check](#desktop-loopback-check)). **On a New 3DS it authenticated to Windows with NLA and reached an active session three times in a row, with a clean disconnect each time** ([hardware results](#hardware-results)). The project owner accepted this run as meeting T06. The wrong-password case was not reached on hardware (that attempt timed out in `tcp` before NLA). It is covered by the [loopback check](#desktop-loopback-check).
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
- **Known gap (closed in [T19](credentials-3ds.md#keeping-secrets-out-of-logs-and-memory)):** libctru's software keyboard hands the text back through a shared-memory block that it frees without clearing (`swkbdInputText()` in `libctru/source/applets/swkbd.c`, v2.7.0). The password could therefore stay in freed heap memory until something reused it. The app now links with `--wrap=memalign,--wrap=free` and clears that block before it is freed whenever a password prompt is open.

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

T13 replaces this path: the client now says why a certificate is not trusted, can save the decision, and has a CA file. See [profiles-3ds.md](profiles-3ds.md#certificates). The table below is T06's.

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

`gdi_init()` (RGB565, 800 × 480) runs in `PostConnect`, so FreeRDP decodes the host's updates into a 750 KiB GDI surface during the session. Nothing is drawn on the 3DS screen yet. T07 changes the size, the advertised graphics and what is done with the surface: see [graphics-3ds.md](graphics-3ds.md).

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

**Run 1** (New 3DS, 19 October 2026, the PR's CI build, `.3dsx` 3,383,672 bytes; logs in [the PR](https://github.com/soup-bowl/3ds-rdp/pull/23#issuecomment-6275914889)). Host: the Windows machine from T05 (192.168.1.15, certificate CN `DESKTOP-79P3JDR`), local account. Four **SELECT** attempts in one app run: three with the correct password, then one meant to use a wrong password.

| Item | Result |
| --- | --- |
| Console | New 3DS |
| Windows edition and build | Not recorded |
| NLA required on the host, unchanged | Yes: the client offers NLA only, and Windows accepted it in X.224 |
| Negotiated security (`sec`) | `HYBRID (CredSSP)` (0x2), NTLMv2 through SPNEGO, every time |
| Connection time without user waits | **2,226 ms** first, then **1,447** and **1,427 ms** |
| `tcp` / `x224` / `tls` handshake / `nla` | about 100 / 52–68 / 470–500 / **99–109 ms** |
| Capabilities exchange | about 810 ms the first time, 110–125 ms after that |
| Peak heap (sampled) | **20,315K**. 18,797K at `tcp` as in T05, 20,100K once the session is active (about 1.1 MB for NLA, the session and the 750 KiB GDI surface). Arena up to 22,803K |
| Heap after context free | 1,290K after every attempt (start 1,043K; the +247K is the one-time global state seen in T05). No growth across attempts |
| Repeated attempts | 3 of 3 with the correct password reached `CONNECTION_STATE_ACTIVE`. Windows logged the client on as `DESKTOP-79P3JDR\casey` each time (Logon Info V2 in `rdp-wlog.log`) |
| Session length | 27.7 s, 12.2 s and 21.7 s, ended with **B** |
| Clean disconnect | All three: `disconnected by user`, `session ended by user (clean disconnect)`. Host-side state (`qwinsta`) not recorded |
| Certificate behaviour | First attempt: prompt with CN, subject, issuer and the same SHA-256 fingerprint as T05 (`65:b8:9a:8f:…:4d:07`), self-signed and name mismatch, accepted after 9.3 s. Second and third attempts: no prompt, `accepted earlier in this run`, fingerprint logged. Rejected and changed certificates not tried |
| Wrong-password behaviour | **Not reached.** The fourth attempt failed in `tcp`: the connect timed out after 5,000 ms (the 3DS reports a refused connect the same way), about 25 s after the third session ended. It never got to NLA, so the wrong password was never sent |
| Secrets in the logs | Only the user name (`casey`). No password |
| `.3dsx` size | 3,383,672 bytes (CI build; the local build was 3,382,776, the difference is the embedded source paths, as in T05) |

The `rdp-wlog.log` lines are as in T05: OpenSSL's legacy provider, the unsupported `SO_KEEPALIVE` and `SO_RCVBUF`, and FreeRDP's misleading "REMOTE HOST IDENTIFICATION HAS CHANGED" block for a host that is not in the store. There were no errors after the prompt. The multitransport fix held: Windows went from licensing straight to capabilities exchange, with no bootstrapping state.

**What this shows:** NLA works on hardware against an unchanged NLA-required Windows host, repeatably, and goes on into an active session, within about 20 MB of heap and about 1.5 s of connection time once the certificate is known.

**Not covered by this run**, and accepted as such for T06:
- The wrong password on Windows. The loopback check shows `ERRCONNECT_LOGON_FAILURE` and the note for it.
- Five attempts (three were run).
- The Windows edition and build, and the host-side session state.
- A rejected or changed certificate on hardware. The loopback check covers both.

## Open items

- **Wrong password on Windows** is untested on hardware ([above](#hardware-results)). Check it when the client next runs against a host.
- **Why the fourth connect timed out** after three clean sessions. Watch for it in the next run: if it repeats, check whether the host still listens (`netstat -an | findstr 3389`) and whether a T02 TCP probe connects.
- **Microsoft accounts** sign in with the e-mail address as the user name. If a host rejects that, try `MicrosoftAccount\name@example.com`.
- ~~**Keyboard shared memory** is not cleared after password entry~~: cleared since [T19](credentials-3ds.md#keeping-secrets-out-of-logs-and-memory).
- **Account lockout:** there is no retry limit in the client; the host's lockout policy applies.
- **Kerberos-only** hosts and domains are still out of scope (`WITH_KRB5=OFF`).
- **CA bundle and remembered decisions** on the SD card: T13.
