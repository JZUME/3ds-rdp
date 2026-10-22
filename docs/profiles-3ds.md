# Connection profiles and certificate decisions (T13)

**Status:** Connections are now made to saved **profiles** (host, port, user name, desktop size), managed on a new lower-screen **Hosts** tab. No password is stored (since [T19](credentials-3ds.md), unless the user turns on saved passwords, which are encrypted in a file of their own). An untrusted server certificate is checked again to say **why** it is not trusted: self-signed, unknown issuer, name mismatch, expired or not yet valid. The prompt shows that with the host, the dates and the SHA-256 fingerprint. The user can accept the certificate until the app exits or **save** the decision on the SD card. A certificate outside its dates can be accepted but never saved. A **different** certificate for a host accepted or saved before is rejected without a prompt; the old one can then be forgotten on purpose. Each failed connection ends with a plain-words category (host name not found, host unreachable, wrong user name or password, certificate changed, ...) and **A** connects again. On Linux, a host test checks the file formats, the trust rules and the certificate checks against certificates it makes ([below](#host-test)). The unchanged backend source was also run against FreeRDP's NLA server on loopback, with every certificate case and every failure category ([below](#desktop-loopback-check)). **It has not run on hardware yet.**
**Date:** 20 October 2026
**Issue:** [T13](https://github.com/soup-bowl/3ds-rdp/issues/13)
**Scope:** Host, port and user settings; the certificate warning; saved trust decisions and changed-certificate detection; no stored passwords; understandable errors; disconnect and reconnect.

## What changed

| Area | Before | T13 |
| --- | --- | --- |
| Target | One host and port in `net-test.cfg` (T02 harness), desktop size chosen with **←**/**→** for the run | Up to six profiles in `profiles.cfg`: host, port, user name (optional) and desktop size. The first one is made from `net-test.cfg` once |
| Credentials | User name and password asked for at every connection; the user name remembered in memory | The profile's user name is used and only the password is asked for (both if the profile has no user name). Passwords are still never stored (T19 adds an opt-in, encrypted, [elsewhere](credentials-3ds.md)) |
| Certificate callback | `VerifyCertificateEx` with FreeRDP's fingerprint, and a mismatch flag | `VerifyX509Certificate` with the PEM of the certificate and its chain, which the client checks again with OpenSSL ([`rdp_cert.c`](../source/rdp/rdp_cert.c)) |
| Prompt | Host, CN, issuer, fingerprint, mismatch. **A** until exit, **B** reject | Also why it is not trusted, the validity dates (with the 3DS's own date when they are the problem). **A** until exit, **X** accept and save, **B** reject |
| Remembered certificates | In memory until exit | In memory until exit, or saved in `known-hosts` |
| Changed certificate | Rejected; restart the app to accept a renewed one | Rejected; both fingerprints shown, **Y** forgets the old one |
| CA certificates | None | `ca-certs.pem` next to the log, if present |
| End of a connection | FreeRDP's error name and a note; **A**/**B** close | A category in plain words, the note, what to try, the stage times; **A** connects again, **B** closes |

## Profiles

The **Hosts** tab is the first of the two lower-screen tabs shown while choosing a host, before **Logs**, and the app starts on it. During a connection, from its start until it is closed, the tab bar shows **Keys**, **Pad**, **Touch** and **Logs** instead, starting on **Keys** (the profiles cannot change during a connection); closing it goes back to **Hosts**.

```
 Keyboard | Logs | Hosts
 casey @ 192.168.1.15:3389                       <- selected
     800x480                          cert saved
 pc.example.org:3389
     400x240  user asked
 ...
 Profile added
 [ New ][ Host ][ Port  ][ User    ]
 [ Size][Forget][Delete ][ Connect ]
```

| Button | Does |
| --- | --- |
| Touch a profile | Select it |
| **New** | Asks for a host, then a user name (cancel or leave it empty to be asked for it each time). Port 3389, 400 × 240 |
| **Host**, **Port**, **User** | Edit the selected profile with the system keyboard |
| **Size** | The desktop size asked for: 400 × 240, 600 × 360, 800 × 480, 1000 × 600, 1200 × 720, then round again |
| **Forget** | Drop the certificate decision for the selected host and port (saved or for this run). Touch twice |
| **Delete** | Remove the profile, and its saved certificate unless another profile uses the same host and port. Touch twice |
| **Connect** | Connect, as **SELECT** does |

On the top screen, **←**/**→** select the previous or next profile and **X**/**Y** edit its host and port, as in T02. The TCP probe (**A**, **R**) uses the selected profile's host and port.

Host names are letters, digits, `.`, `-` and `_`, at most 63 characters: anything else (a space, `/`, `|`, a newline) is refused before it reaches a file or FreeRDP. A user name is any printable text up to 127 bytes, UTF-8 included.

### The file

`sdmc:/3ds/3ds-rdp/profiles.cfg`, written by the app:

```ini
# 3DS RDP connection profiles. Passwords are never stored here.
selected=0

[profile]
host=192.168.1.15
port=3389
user=casey
size=800x480
```

It is read leniently: unknown keys, invalid values and sections without a valid host are skipped (and counted in the log), and the rest is kept. **There is no password key.** A `password=` line added by hand is ignored and is gone after the next save. The host test checks this. Saved passwords ([T19](credentials-3ds.md)), when turned on, go in `credentials.bin`, encrypted, never here.

## Certificates

FreeRDP verifies the server certificate first: OpenSSL checks the chain against the CA certificates it knows, and FreeRDP checks the name. If both pass, the certificate is trusted with no prompt (`trusted (CA chain or store)`). Otherwise FreeRDP calls `VerifyX509Certificate` with the PEM of the certificate and the chain the server sent. The client then:

1. Verifies the chain again with OpenSSL, as a TLS server certificate, against `ca-certs.pem` (if present), at the current time, with a callback that **notes every error and carries on**. This is how one certificate can be both self-signed and expired. FreeRDP's flag adds the name mismatch. If FreeRDP failed a certificate this check passes (another CA file in `SSL_CERT_FILE`, say), it is marked "other error" rather than shown as having no problem.
2. Looks up what is known for the host and port (saved, or accepted earlier in this run) and decides:

| Case | What happens | `cert` line |
| --- | --- | --- |
| Chain to a CA in `ca-certs.pem`, name matches | No prompt (FreeRDP never asks) | `trusted (CA chain or store)` |
| **Self-signed** (Windows's default), **unknown issuer** or **name mismatch** (connecting by IP to a certificate for the computer name), first time | Prompt. **A** accepts until the app exits; **X** accepts and saves; **B** rejects | `accepted by user until exit` / `accepted and saved by user` / `rejected by user` |
| **Expired** or **not yet valid** | Prompt with `EXPIRED` / `NOT YET VALID` and the 3DS's date. **A** or **B**; **X** is not offered: such a decision is never saved | as above |
| The certificate saved, or accepted earlier in this run, within its dates | No prompt | `saved certificate` / `accepted earlier in this run` |
| The same certificate, now outside its dates | Prompt again (headed "known certificate, now outside its dates"), without **X** | as above |
| **A different certificate** for a host and port saved or accepted before | **Rejected without a prompt.** The outcome screen shows the new and the old fingerprint. If the host's certificate was renewed on purpose, **Y** forgets the old one, and **A** connects again to review the new one at the prompt | `rejected: changed (since saved)` / `(since accepted in this run)` |
| FreeRDP's own store has a different certificate (only if a file was put in `server/` by hand) | Rejected without a prompt. **Y** cannot help: remove the file | `rejected: changed (certificate store)` |
| The PEM cannot be read | Rejected | `rejected: not readable` |
| **START** at the prompt | Rejected, connection cancelled | `aborted at prompt` |

Windows renews its self-signed Remote Desktop certificate with a new key, by default before it expires (about every six months). A saved host will then show as **changed**. That is deliberate: the client cannot tell a renewal from an interception. Compare the new fingerprint with the host's before forgetting the old one.

A certificate is identified by the SHA-256 of the server's own certificate, printed as FreeRDP prints it (`65:b8:9a:…`). Host names are compared without regard to case, as DNS does. `pc` and `pc.example.org` are different hosts, and so are `pc:3389` and `pc:3390`.

### Saved decisions

`sdmc:/3ds/3ds-rdp/known-hosts`, one line each:

```
# 3DS RDP: server certificates remembered at the prompt (host port sha256 fingerprint).
192.168.1.15 3389 sha256 65:b8:9a:8f:…:4d:07
```

It holds fingerprints only: no certificate, no key, no user name, nothing secret. At most 32 entries; when it is full, **X** still accepts the certificate until exit and the log says it was not saved. Lines that are not exactly `host port sha256 fingerprint`, and a second line for the same host and port, are skipped. The list in memory changes only after the file has been written. FreeRDP's own certificate store (`/3ds/3ds-rdp/server/`) is still never written to: the client always answers FreeRDP "accept for this connection only".

### CA certificates

To trust certificates from your own CA (or a public one) without a prompt, put their PEM in `sdmc:/3ds/3ds-rdp/ca-certs.pem`. The client points OpenSSL's `SSL_CERT_FILE` at it before connecting, so FreeRDP's check uses it, and uses the same file for its own check. A certificate from such a CA that does not match the name (connecting by IP) is still shown, as **name mismatch** only.

### Writing files safely

Both files are written whole to `<file>.tmp`, flushed and closed, then renamed over the old one. The 3DS's SD card driver will not rename onto an existing file, so the old file is removed first when it must be. If the app stops between those two steps, the next read uses `<file>.tmp` ([`config_file.c`](../source/config/config_file.c)). A write that fails leaves the old file as it was. The files are small (at most about 2 KB and 6 KB) and are written only when something changes.

## When a connection ends

The top screen then says why, in a category the user can act on, then FreeRDP's note, a hint, and the stage times:

```
>> Wrong user name or password
logon failed: wrong user name or password
Check both and try again. Repeated failures
can lock the account.
setup 21 ms  tcp 98 ms  x224 52 ms
tls 480 ms  nla FAIL
cert   accepted by user until exit
...
A connect again   B close
```

| Category | When | Hint |
| --- | --- | --- |
| Host name not found | DNS failed (`net_tcp_connect()` in the `dns` stage, or `ERRCONNECT_DNS_NAME_NOT_FOUND`) | Check the name, or use the IP address |
| Could not reach the host | No Wi-Fi, refused, unreachable, timed out (`tcp`), or the connection dropped during X.224 | Check the address, port and Wi-Fi, and that Remote Desktop is on |
| Host would not use NLA | X.224 negotiation failed (`ERRCONNECT_SECURITY_NEGO_CONNECT_FAILED`, `HYBRID_REQUIRED_BY_SERVER`) | Turn on NLA at the host |
| Secure connection failed | TLS failed other than by a certificate decision | See `rdp-wlog.log` |
| Certificate not accepted | Rejected at the prompt, or unreadable | Check the fingerprint before accepting |
| SERVER CERTIFICATE CHANGED | [Above](#certificates) | May be an interception; compare the fingerprint |
| **Wrong user name or password** | `ERRCONNECT_LOGON_FAILURE` or `ERRCONNECT_WRONG_PASSWORD` | Repeated failures can lock the account |
| Logon refused | The other logon errors (locked out, disabled, expired, password must change, not allowed to log on remotely, ...), each with its own note as in [T06](nla-3ds.md#logon-errors) | |
| Cancelled | **START** before the session | |
| Host ended the session | The host sent error info (logged off, another user took the session, ...): its words are the note | |
| Connection lost | The session dropped without error info (Wi-Fi off, lid closed, host gone) | |
| Session ended | **START** during the session, or a clean end | |

Like the password, the outcome is in the log as well (`rdp outcome: ...`).

**Disconnect and reconnect:** **START** disconnects as before (FreeRDP sends the user-requested ultimatum). Afterwards, **A** connects to the same profile again: the password is asked for again, because it was never kept; the certificate accepted or saved is not asked about again. There is still no automatic retry: each wrong password counts towards the host's lockout policy. ([T19](credentials-3ds.md#reconnection-rules): with saved passwords on and one saved for the profile, **A** uses it, and a lost session is connected to again on its own a few times; a refused saved password is still never retried.)

## Keeping secrets out of files and logs

With saved passwords off (the default, [T19](credentials-3ds.md)), all of this still holds as written. With them on, a password is written only to `credentials.bin`, sealed with AES-256-GCM under a key from the console, and the rest of the list still holds.

- No password field in any of these files, and none in any struct that is saved with them. The password goes from the system keyboard into FreeRDP's settings and is wiped from the client's buffers on every path, as in [T06](nla-3ds.md#keeping-the-password-secret).
- `profiles.cfg` holds the user name, which is not a secret, and only when the user typed it into the profile.
- `known-hosts` holds public fingerprints only.
- `diag.log` gets hosts, ports, user names, fingerprints, stages and errors. The [loopback check](#desktop-loopback-check) searched every file the client wrote (`diag.log`, `rdp-wlog.log`, `known-hosts`, the snapshots) for both test passwords and found none.

### What the logs hold, and when they go (T21)

The logs are written only with **Logging** on (Settings tab; off by default). [T21](https://github.com/soup-bowl/3ds-rdp/issues/48) bounds them and removes them:

| File (`sdmc:/3ds/3ds-rdp/`) | Holds | Bound |
| --- | --- | --- |
| `diag.log`, `diag.log.1` | Host names and ports, user names and domains (`rdp: user DOMAIN\user`), which saved password was used (`passwords: using the saved password for user@host:port`), certificate subjects and fingerprints, stages, timings, errors, perf lines. Never a password. | `diag.log` moves to `diag.log.1` whenever it passes 256 KiB, at start and while it is written, so the two hold at most about 512 KiB. |
| `rdp-wlog.log` | FreeRDP's and WinPR's own messages at `INFO`: the same kind of host and certificate detail. Never a password. | Deleted at the start of any connection (not only the first of a run) once it passes 512 KiB. |

- **Turning Logging off deletes them.** The first touch shows `Off and delete?` and says what the logs hold; the second closes both logs and deletes `diag.log`, `diag.log.1`, `rdp-wlog.log` and any `.tmp` of them, along with the [snapshots](graphics-3ds.md#snapshots). The note says `Logs deleted from the SD card`, or `Could not delete the logs: SD card?` if one is still there. Copy the logs off before turning Logging off.
- **Starting with Logging off deletes them too**, so a log left by an earlier build, or by a run that ended without turning Logging off from the app, does not stay behind.
- The **Help** page says the same in short.
- Each `diag.log` line is still flushed on its own, so a crash or power-off keeps the lines before it. With rotation, that costs SD-card time but cannot fill the card.

`make -C tests/diag-host` runs the real `diag.c` on Linux with a 16 KiB limit: 20 000 lines never take `diag.log` and `diag.log.1` past twice the limit, and turning Logging off, or starting with it off, leaves none of the logs or snapshots.

**Hardware result (T21):** passed on a 3DS with the FreeRDP build against a Windows host. With Logging on, two connections in one run both wrote to `rdp-wlog.log`. The second touch on Logging deleted `diag.log` and `rdp-wlog.log` after those connections, and a connection with Logging off did not create them again. Touching elsewhere cancelled `Off and delete?`. Starting with Logging off deleted a leftover `diag.log`. The confirmation lines and the Help lines fit on the screen.
- The known gap from T06 is closed by T19: the software keyboard's shared buffer is cleared before it is freed after a password ([credentials-3ds.md](credentials-3ds.md#keeping-secrets-out-of-logs-and-memory)).

## Code

| File | What |
| --- | --- |
| `source/config/config_file.c` | Trimming, host name validation, `<file>.tmp` writes and the fallback read |
| `source/config/profiles.c` | `profiles.cfg`, the desktop sizes |
| `source/config/known_hosts.c` | `known-hosts` |
| `source/rdp/rdp_trust.c` | The decision rules, the certificates accepted for this run, the saved ones (thread-safe). In both builds |
| `source/rdp/rdp_cert.c` | The OpenSSL check: fingerprint, names, dates, every verification error. FreeRDP build only |
| `source/rdp/rdp_client.c` | `VerifyX509Certificate`, `ca-certs.pem`, the outcome categories |
| `source/rdp/rdp_probe.c` | The prompt, the outcome screen, **Y** forget and **A** reconnect |
| `source/ui/ui_hosts.c` | The Hosts tab |
| `source/diag/net_harness.c` | The TCP probe now uses the selected profile |

The `.3dsx` grows from 3,432,396 to 3,451,376 bytes in the FreeRDP build (+18,980) and from 227,532 to 238,916 in a plain `make`. The new state is about 17 KB of static data (the saved list, a copy for the save, its text buffer and the profiles), kept off the main thread's stack.

## Host test

`make -C tests/config-host` builds `config_file.c`, `profiles.c`, `known_hosts.c`, `rdp_trust.c` and `rdp_cert.c` for Linux with ASan and UBSan against the system's OpenSSL, and runs 150 checks:

- **Profiles:** a hand-edited file with a `password=` line, an invalid host, an out-of-range port, an unknown key and a 400-character line: the valid parts are kept, the rest counted; saved again, the password is gone. Round trip, six at most, the selection after removals, sizes both ways, host and user validation.
- **Writes:** replacing a file, the `.tmp` fallback, a failed write.
- **Known hosts:** case-insensitive hosts and fingerprints, replace, remove, invalid and duplicate lines, 32 entries.
- **Certificates**, made by the test: from a test CA with the CA file (no problem), the same without it, or with the CA only in the chain sent (unknown issuer), expired from the CA (expired only), self-signed (self-signed only), self-signed and expired, self-signed and not yet valid, not a certificate. The fingerprint matches OpenSSL's own digest.
- **Decisions:** first time, with a mismatch (asked, savable); expired (asked, not savable); accepted until exit (no file written, accepted again); saved (in the file, accepted again after the file is read again); a new key for the same host, saved or accepted (rejected as changed); another port (unknown); the same certificate now expired (asked, not savable); forget, then the new key is asked about and can be saved.

## Desktop loopback check

As in [T06](nla-3ds.md#desktop-loopback-check), `rdp_client.c`, `rdp_graphics.c`, `rdp_input.c`, the new files and the layout and region code were compiled **unchanged** for Linux against Ubuntu's FreeRDP 3.32.1 (the 3DS build pins 3.32.2), with ASan and UBSan, host stand-ins for `<3ds.h>`, `diag` and `net_tcp_connect()`, and a driver playing the probe's part (none committed). The server was `freerdp-shadow-cli3` 3.32.1 on Xvfb with NLA through a SAM file, its certificate swapped between cases. The 3DS cross-build (`scripts/freerdp-3ds-build.sh` in the `devkitpro/devkitarm` image) builds the final source with no new warnings, and so does a plain `make`.

| Case | Result |
| --- | --- |
| Self-signed, by IP, **B** | Prompt `self-signed, name mismatch`, savable; `Certificate not accepted` |
| **A**, then again in the same run | Session; then no prompt, `accepted earlier in this run` |
| **X**, then again, then a new process (as after restarting the app) | Session; no prompt, `saved certificate`, both times. `known-hosts` has the one line |
| Server given a **new key** (renewed) | No prompt; `SERVER CERTIFICATE CHANGED`, `rejected: changed (since saved)`, both fingerprints |
| Forget, then connect | Prompt for the new certificate; **X** saves it |
| **Expired** self-signed, by name | Prompt `EXPIRED, self-signed, name mismatch`, not savable; **X** was taken as **A** (`accepted by user until exit`) and `known-hosts` was unchanged |
| From a test CA, no `ca-certs.pem` | Prompt `unknown issuer` |
| The CA in `ca-certs.pem`, by name | **No prompt**: `trusted (CA chain or store)`, session |
| Same, by another IP | Prompt `name mismatch` only |
| Same, by the IP saved with the old key | Rejected as changed |
| Expired, from the trusted CA | Prompt `EXPIRED` only, not savable |
| **Wrong password** | Fails in `nla`: **Wrong user name or password** (`ERRCONNECT_LOGON_FAILURE`) |
| Unknown user | The same category: NTLM does not tell the two apart |
| `no-such-host.invalid` | **Host name not found** (`dns: Name or service not known`) |
| A closed port | **Could not reach the host** (`connect: Connection refused`) |
| **START** at the prompt | **Cancelled**, `aborted at prompt` |
| Server killed during the session | **Connection lost** |
| Secrets | Neither password appears in any file the client wrote |
| ASan, UBSan, LeakSanitizer | No errors, no leaks |

The sandbox's own `HTTPS_PROXY` and `SSL_CERT_FILE` had to be unset for the check: FreeRDP sends a connection through a proxy named in the environment, and OpenSSL prefers `SSL_CERT_FILE`. The 3DS has neither. This is **not evidence for hardware**: it shows the certificate paths, the saved decisions and the categories work with FreeRDP's code, not how Windows or the 3DS behave.

## Hardware test procedure

1. Build with `scripts/freerdp-3ds-build.sh` (or the `freerdp-3ds` CI artifact) and copy `3ds-rdp.3dsx` to `sdmc:/3ds/`. Use the Windows host from T06 with its default self-signed certificate. Delete `known-hosts` from `sdmc:/3ds/3ds-rdp/` if it exists.
2. Start the app: the Hosts tab. If `net-test.cfg` had a host, it is the first profile. Otherwise touch **New** and type the host's IP, then the user name. Check **Size** cycles and **Port** edits.
3. **Self-signed:** **Connect**, type the password. The prompt should say `self-signed, name mismatch` (connecting by IP), with the dates and the fingerprint (compare it with the host's). Press **A**. Session; **START**; the screen says `Session ended`. Press **A**: only the password is asked for, and no prompt.
4. **Saved:** restart the app, connect, press **X** at the prompt. The Hosts tab shows `cert saved`. Restart the app, connect: no prompt, `cert saved certificate`. Check `known-hosts` on a PC: one line, no secrets.
5. **Wrong password:** connect with a wrong password: `Wrong user name or password`. Then **A** and the right password: session.
6. **Network and DNS:** add a profile for an unused IP on the LAN: `Could not reach the host` after the timeout. Add one for `no-such-host.invalid`: `Host name not found`. Turn Wi-Fi off and connect: `Could not reach the host`.
7. **Changed:** if the host's certificate can be replaced (or another Windows host can be given the same IP), do it: no prompt, `SERVER CERTIFICATE CHANGED` with both fingerprints. Press **Y**, then **A**: the prompt for the new certificate.
8. **Expired:** set the 3DS's date a year ahead (System Settings) and connect to the saved host: the prompt says `KNOWN CERTIFICATE, NOW OUTSIDE ITS DATES`, `EXPIRED`, with the 3DS's date, and has no **X**. Set the date back.
9. **CA (optional):** with a certificate from your own CA on the host, copy the CA's PEM to `ca-certs.pem` and connect by the certificate's name: no prompt.
10. **Session lost:** during a session, close the lid for a few seconds: `Connection lost`; **A** reconnects.
11. Copy `diag.log`, `rdp-wlog.log`, `profiles.cfg` and `known-hosts`, and check that none of them holds the password.

## Hardware results

Not yet run.

## Open items

- **Hardware run** ([above](#hardware-test-procedure)).
- **Windows certificate renewal** shows a saved host as changed, as intended; how often that happens in practice (by default every six months) will show whether the forget-and-review step needs to be easier.
- ~~**Keyboard shared memory** is still not cleared after password entry~~: cleared since [T19](credentials-3ds.md#keeping-secrets-out-of-logs-and-memory).
- **A CA bundle** is not shipped: public CAs rarely sign RDP host certificates, and `ca-certs.pem` covers an organisation's own CA.
