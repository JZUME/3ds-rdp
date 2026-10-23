# Security and stored data

What the app keeps on the SD card, how it decides whether to trust a host, how saved passwords are protected and what they are not protected against.

## Files

Everything is in `sdmc:/3ds/3ds-rdp/`.

| File | Holds | Secret? |
| --- | --- | --- |
| `settings.cfg` | CPU mode, default desktop size, Logging, Passwords, `timeout_ms` | No |
| `profiles.cfg` | Up to six profiles: host, port, user name (optional), desktop size | No. There is no password key; a `password=` line added by hand is ignored and dropped at the next save |
| `known-hosts` | Saved certificate decisions: `host port sha256 fingerprint`, at most 32 | No: public fingerprints |
| `ca-certs.pem` | CA certificates to trust without a prompt; put there by the user | No |
| `credentials.bin` | Saved passwords, encrypted; only with Passwords on | [Below](#saved-passwords) |
| `diag.log`, `diag.log.1`, `rdp-wlog.log` | Diagnostic logs; only with Logging on | [Below](#logs-and-snapshots) |
| `desktop.bmp`, `viewport.bmp`, `pointer.bmp` | Snapshots; only on request | [Below](#logs-and-snapshots) |

The text files are read leniently: unknown keys, invalid values and bad lines are skipped and counted in the log, and the rest is kept. Every file is written whole to `<file>.tmp`, flushed, then renamed over the old one (the 3DS's SD card driver will not rename onto an existing file, so the old one is removed first). If the app stops between the two, the next read uses the `.tmp` (`config_write_atomic()` in [`config_file.c`](../source/config/config_file.c)).

Host names are letters, digits, `.`, `-` and `_`, at most 63 characters; anything else is refused before it reaches a file or FreeRDP.

## Certificates

FreeRDP checks the server certificate first: the chain against the CA certificates OpenSSL knows (only `ca-certs.pem`, which the client points `SSL_CERT_FILE` at; the 3DS has no CA store), and the name. If both pass, the certificate is trusted with no prompt. Otherwise FreeRDP calls `VerifyX509Certificate` with the PEM of the certificate and its chain, and the client verifies it again with OpenSSL, noting **every** problem rather than stopping at the first ([`rdp_cert.c`](../source/rdp/rdp_cert.c)), then decides ([`rdp_trust.c`](../source/rdp/rdp_trust.c)):

| Case | What happens |
| --- | --- |
| Self-signed (Windows's default), unknown issuer or name mismatch (connecting by IP), first time | Prompt with the problems, the host, the dates and the SHA-256 fingerprint. **A** accepts until the app exits, **X** accepts and saves, **B** rejects |
| Expired or not yet valid | Prompt with the 3DS's date; **X** is not offered: such a decision is never saved |
| The same certificate, saved or accepted earlier, within its dates | No prompt |
| **A different certificate** for a host and port saved or accepted before | **Rejected without a prompt**, with both fingerprints. If the host's certificate was renewed on purpose, **Y** on the outcome screen forgets the old one and **A** connects again to review the new one |
| A different certificate in FreeRDP's own store (`server/`, only if put there by hand) | Rejected; remove the file |
| The PEM cannot be read, or **START** at the prompt | Rejected |

There is no accept-all setting, and the client never writes to FreeRDP's certificate store: it answers FreeRDP "accept for this connection only" and keeps its own decisions. Windows renews its self-signed certificate with a new key about every six months, so a saved host will then show as changed. That is deliberate: the client cannot tell a renewal from an interception. Compare the new fingerprint with the host's (`Get-ChildItem 'Cert:\LocalMachine\Remote Desktop'`) before forgetting the old one.

A certificate is identified by the SHA-256 of the server's own certificate. Host names are compared without regard to case; `pc` and `pc.example.org` are different hosts, and so are `pc:3389` and `pc:3390`.

The same callbacks and decisions apply to each automatic reconnect and to a server redirection inside a session.

## Saved passwords

**Off by default.** Settings → Passwords turns it on (two touches: the first explains what it protects against). Turning it off deletes `credentials.bin` and clears the store in memory.

- With it on and a user name in the profile, the password prompt has **Remember**. The password is saved only **once the connection is made**, so a mistyped one is never saved; until then it is held already sealed.
- Changing a profile's host, port or user, deleting the profile, or **Forget** drops its saved password.
- A saved password that the host refuses is never retried: "Saved password refused: X forget it, A type it".

### Key

HKDF-SHA-256 of a console-unique secret, with the file's random 16-byte salt and the info string `3ds-rdp saved passwords v1`, gives a 256-bit AES key. The secret is `CFGU_GenHashConsoleUnique()` with a fixed salt for this app (`platform_console_secret()`): 64 bits of a hash of the console's LocalFriendCodeSeed, available to every app through `cfg:u` and not stored on the SD card. Neither the secret nor the key is ever written or logged; both are derived for each use and cleared with `OPENSSL_cleanse()`. If the secret cannot be read, saving cannot be turned on.

Other sources were considered and rejected: the raw LocalFriendCodeSeed (`ps:ps`) is the same secret unhashed; the device ID is 32 bits and sent to Nintendo's servers; the AES keyslots `ps:ps` exposes hold keys shared by retail consoles, as far as 3dbrew documents them.

### File format

`credentials.bin`, integers big-endian:

| Bytes | Field |
| --- | --- |
| 8 | Magic `3DSRDPPW` |
| 1 | Version, 1 |
| 1 | Entry count, at most 16 |
| 2 | Reserved, 0 |
| 16 | Salt, random, made once for the file |
| per entry | u8 host length, host; u16 port; u8 user length, user; 12-byte nonce; 128-byte ciphertext; 16-byte tag |

- **AES-256-GCM**, with a fresh random nonce for every entry and every save.
- **Authenticated data:** the magic, version, salt, and the entry's host, port and user, each length-prefixed. An entry opens only in its own file, for its own host, port and user: edited, moved, or copied under another entry's host, it fails.
- **Padding:** the password is zero-padded to 128 bytes before sealing, so every entry is the same size.
- **Reading:** a header that is not ours means no saved passwords. Entries that do not open (another console's file, or changed) and entries no profile matches are dropped in memory, and the password is asked for. The file is rewritten only at the next save, so starting the app never destroys a file another console could still open.

### Threat model

**Protects:** saved passwords on an SD card that is copied, lost or read in a PC, away from the console it was made on. Without that console's secret the file gives up only host names, ports and user names (which `profiles.cfg` holds anyway) and how many passwords are saved.

**Does not protect against:**

- Someone holding the console: the app uses the saved password without asking.
- Other homebrew on the console, which can ask `cfg:u` for the same hash and derive the same key, or read the app's memory.
- Someone who has the console's LocalFriendCodeSeed: tools such as seedminer obtain it through the friend system.

So the protection is "a copied SD card is not enough", not strong encryption against someone who can interact with the console. The Settings tab says this in plain words before the setting is turned on. A PIN mixed into the key would protect against someone holding the console; it is not implemented.

## Secrets in memory and logs

- **The password** goes from the system keyboard (or the opened saved entry) into FreeRDP's settings, and the client's buffers are wiped with a non-elidable loop (`rdp_wipe()`) on every path, failures included. FreeRDP frees setting strings with `winpr_zfree()`, which clears them, when the context is freed. Saved entries are kept sealed in memory and opened only into a local buffer when used.
- **The system keyboard's buffer.** libctru's `swkbdInputText()` returns the text through a block from `memalign()` that it frees without clearing. The app links with `--wrap=memalign,--wrap=free` ([`secret_input.c`](../source/platform/secret_input.c)): while a password prompt is open the block is remembered and cleared before it is freed. The log says `rdp: keyboard memory cleared after the password` (or `NOT cleared`, which would be a bug). The keyboard applet's own memory, in its own process, is out of reach.
- **Typed text** (**X**) is never logged, only its length.
- **Logs** may say a saved password was used, saved, forgotten or refused, with host, port and user name; never the password, the secret or the key. `rdp-wlog.log` stays at INFO, where FreeRDP and WinPR log no credentials. The config host test searches everything it wrote and logged for its test passwords.

## Logs and snapshots

**Logging** (Settings tab) is **off by default**. With it on:

| File | Holds | Bound |
| --- | --- | --- |
| `diag.log`, `diag.log.1` | Host names and ports, user names and domains, which saved password was used, certificate subjects and fingerprints, stages, timings, errors | `diag.log` moves to `diag.log.1` past 256 KiB, so the two hold about 512 KiB |
| `rdp-wlog.log` | FreeRDP's and WinPR's own messages at INFO: the same kind of detail | Deleted at the start of a connection once past 512 KiB |

Never a password. Each `diag.log` line is flushed on its own, so a crash keeps the lines before it.

**Turning Logging off deletes them** (two touches: `Off and delete?`), along with any `.tmp` of them and the snapshots. **Starting the app with Logging off deletes them too**, so nothing is left behind by an earlier build. Copy the logs off first.

**Snapshots** (`desktop.bmp`, `viewport.bmp`, `pointer.bmp`) are written only when **Y** is pressed on the status screen with Logging on. They hold whatever the remote screen showed, unencrypted. They are deleted the next time the app starts or Logging is turned off.

## CIA access control

[`cia/3ds-rdp.rsf`](../cia/3ds-rdp.rsf) grants only the system calls and services the app, WinPR and libctru call, with a comment on each naming its user. The app parses data from a network host through FreeRDP, OpenSSL and the codecs, so a memory-safety bug anywhere in that stack runs with whatever the title is allowed.

| Kind | Granted |
| --- | --- |
| System calls (26) | Memory, threads, events, address arbiters, handles, waits, ports and sessions, resource limits, `GetSystemTick`, `Break` |
| Services (11) | `APT:U`, `ac:u`, `cfg:u`, `fs:USER`, `gsp::Gpu`, `hid:USER`, `ir:rst`, `ps:ps`, `ptm:sysm`, `soc:U`, `ssl:C` |
| Memory and I/O mappings | None |

`ir:rst` is not used by the app, but libctru's `hidInit()` opens it on a New 3DS and fails without it. libctru asks for some privileged service names first (`APT:S`, `ac:i`, `cfg:i`, `hid:SPVR`) and falls back to the user ones; those refusals are expected. This applies to the `.cia` only: the `.3dsx` runs with the Homebrew Launcher's permissions. Custom firmware can relax these checks, so the trimmed list limits the damage on a stock-like setup, not on every console.

If a `.cia` build fails where the `.3dsx` works, a missing system call faults at the call and a missing service makes its init fail (usually shown on screen or in `diag.log`).
