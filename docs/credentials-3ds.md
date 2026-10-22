# Saved passwords and automatic reconnection (T19)

**Status:** Implemented and checked on Linux: the host test covers the file format, the encryption round trip, nonce uniqueness, another console's key, every single-byte change to the file, binding to host, port and user, and removal on forget, on a profile that is gone and on turning the setting off ([host test](#host-test)). The 3DS-only parts (the console secret, the system keyboard's buttons, the keyboard memory wipe, the reconnect countdown) build in CI but **have not run on hardware yet**.
**Date:** 21 October 2026
**Issue:** [T19](https://github.com/soup-bowl/3ds-rdp/issues/43)
**Milestone:** C, optional follow-on. Depends on T13 (profiles) and the Settings tab.

Until now the password was typed for every connection and never kept ([T13](profiles-3ds.md#keeping-secrets-out-of-files-and-logs)). After a **Connection lost** (a Wi-Fi drop, the lid closed) the user had to type it again. This adds an **opt-in** way to save a profile's password, encrypted with a key tied to the console, and uses it to connect again on its own after a drop.

## The setting

**Settings → Passwords**, saved in `settings.cfg` as `passwords=on` or `passwords=off`. **Off by default.**

- **Off:** exactly as in T13. Nothing is read from or written to `credentials.bin`, the password prompt has no **Remember** button, and **A** after a drop asks for the password.
- **Turning it on** takes two touches. The first shows, in plain words, what the encryption protects against and what it does not ([threat model](#threat-model)); the second turns it on. If this console's secret cannot be read, it stays off and the tab says so.
- **Turning it off** takes two touches too ("Delete all?"). It deletes `credentials.bin` (and any `credentials.bin.tmp`), clears the store and any password waiting to be saved from memory, and the log says whether the file is gone.
- The plain `make` build (no FreeRDP, no OpenSSL) cannot connect, so it has nothing to save: the row says **Not in this build**.

## Saving and using a password

- **Remember.** With the setting on and a user name in the profile, the password prompt has three buttons: **Cancel**, **Remember** and **Connect**. **Connect** connects without saving. **Remember** connects and saves the password **only once the connection is made** (`freerdp_connect()` succeeded, after NLA and logon), so a mistyped password is never saved. Until then it is held in memory already sealed, never in plain text.
- **A profile without a user name** cannot have a saved password: there is nothing to bind it to, and the prompt shows no **Remember**.
- **Using it.** **Connect**, **SELECT** and **A** use the saved password without the keyboard. The log says `passwords: using the saved password for casey@192.168.1.15:3389`, never what it is.
- **Hosts tab.** A profile with a saved password shows **pw saved** under it. **Forget** drops the selected profile's saved password if it has one (the note says "Touch Forget again: the password"); with no password saved, it forgets the certificate as before. **Delete** drops the profile's saved password with it. Changing a profile's **Host**, **Port** or **User** drops its saved password, since it was saved for those.

## Reconnection rules

| How the connection ended | With a saved password | Without |
| --- | --- | --- |
| **Connection lost** (the session was running) | Connects again on its own after a countdown: 5 s, then 10 s, then 20 s, **3 attempts** at most. **B** or **START** cancels the countdown; **A** connects at once | **A** connects again and asks for the password |
| During those attempts: **Could not reach the host**, **Host name not found**, **Connection lost** | The next attempt, until the 3 are used up | |
| **Wrong user name or password**, or any **Logon refused** | **Stops at once**, never retried: "Saved password refused: X forget it, A type it". **X** forgets the saved password and asks for a new one; **A** asks without forgetting it (**Remember** replaces it) | As in T13 |
| **Session ended** (disconnected from the 3DS), **Cancelled**, **Host ended the session** (including a log off), a certificate rejected or **changed**, and everything else | Nothing automatic | Nothing automatic |

- A session that is made again gets all 3 attempts for its next drop.
- A saved or accepted certificate still applies to each attempt, and a changed one still stops it (`SERVER CERTIFICATE CHANGED`, not retried).
- Every attempt counts towards the host's account lockout policy, which is why a refused password is never retried. A failure in the `nla` stage without a logon error from the host is also treated as refused.
- The countdown is on the outcome screen's last line: `Reconnecting in 4 s (1 of 3)   B cancel`. Each attempt is logged (`rdp: reconnecting in 5 s, attempt 1 of 3`, `rdp: automatic reconnect 1 of 3`).

## Key source

The key is HKDF-SHA-256 (OpenSSL's `HKDF`) of a **console-unique secret**, with the file's random 16-byte salt and the info string `3ds-rdp saved passwords v1`, giving a 256-bit AES key. The secret is `CFGU_GenHashConsoleUnique()` with a fixed 20-bit salt for this app (`platform_console_secret()` in `source/platform/platform.c`).

Candidates considered:

| Source | What it is | Verdict |
| --- | --- | --- |
| **`CFGU_GenHashConsoleUnique(salt)`** (cfg:u) | 64 bits of a SHA-256 hash of console-unique data from the LocalFriendCodeSeed block and a 20-bit app salt (as 3dbrew describes it). The service every app can use, made for exactly this: a per-console, per-app value. Nothing on the SD card holds it | **Chosen.** Available through `cfg:u` on every homebrew entry point, deterministic, and a hash rather than the raw seed |
| LocalFriendCodeSeed, raw (`PS_GetLocalFriendCodeSeed()`, ps:ps) | The same 64-bit seed unhashed | No better: the same secret, exposed raw |
| Device ID (`PS_GetDeviceId()`, `AM_GetDeviceId()`) | 32 bits, in the console's device certificate, which it sends to Nintendo's servers | Too short, and not secret |
| AES keyslots through `PS_EncryptDecryptAes()` | The keyslots `ps:ps` exposes (0x0D, 0x2D, 0x2E, 0x31, 0x32, 0x36, 0x38, 0x39) | As far as 3dbrew documents them, they hold keys shared by retail consoles (DLP, NFC, SSL and the like), not console-unique ones; the service also only uses them, it never gives a key back. Ruled out unless one is shown to be console-unique |

Rules for the secret and the key:

- Neither is ever written to the SD card or the log. Both are derived for each use (loading, sealing, opening) and cleared with `OPENSSL_cleanse()` afterwards. OpenSSL clears its key schedule when the cipher context is freed.
- If the secret cannot be read, saving cannot be turned on, and a `passwords=on` setting is treated as off for that run (the log says why); the file is left alone.
- **Strength:** the secret is 64 bits. Someone with only the SD card has to guess it, which is impractical by brute force if the seed is random. But the LocalFriendCodeSeed is not a well-kept secret: tools such as seedminer obtain it from a console through the friend system. Treat the protection as "a copied SD card is not enough", not as strong encryption against a determined attacker who can interact with the console.

## File format

`sdmc:/3ds/3ds-rdp/credentials.bin`, written through `config_write_atomic()` like the other files (`credentials.bin.tmp`, then renamed). Binary, integers big-endian:

| Bytes | Field |
| --- | --- |
| 8 | Magic `3DSRDPPW` |
| 1 | Version, 1 |
| 1 | Entry count, at most 16 |
| 2 | Reserved, 0 |
| 16 | Salt: random, made once for the file |
| per entry | u8 host length, host; u16 port; u8 user length, user; 12-byte nonce; 128-byte ciphertext; 16-byte tag |

- **Cipher:** AES-256-GCM. A fresh random 96-bit nonce for every entry and every save (OpenSSL's DRBG, seeded from the PS service on the 3DS, [T04](winpr-3ds.md)).
- **Authenticated data:** the magic, the version, the salt, and the entry's host, port and user name, each length-prefixed. An entry opens only in its own file, for its own host, port and user name: edited by hand, moved to another profile's place, or copied with its ciphertext under another entry's host, it fails.
- **Padding:** the password is padded with zeros to 128 bytes before it is sealed, so every entry is the same size whatever the password's length. On opening, the padding must be all zeros after at least one byte of password.
- **Read leniently but never half-used:** a header that is not ours is no saved passwords (replaced at the next save). An entry that is not well formed ends the read; a second entry for the same host, port and user, and bytes after the last entry, are skipped and counted. Nothing is decrypted while loading; at start each entry is opened once to check it, and entries that do not open (another console's file, or changed) are dropped in memory, so the profile shows no **pw saved** and the password is asked for. Entries that no profile matches are dropped too. The file is rewritten only at the next save, so starting the app never destroys a file that another console could still open.
- `profiles.cfg` still has no password key: a `password=` line is ignored and dropped at the next save, as in T13.

## Threat model

**Protects:** saved passwords on an SD card that is copied, lost or read in a PC, away from the console it was made on. Without that console's secret the file gives up nothing but host names, ports and user names (which `profiles.cfg` holds in plain text anyway) and how many passwords are saved.

**Does not protect against:**

- Someone holding the console. The app uses the saved password without asking, and any homebrew on the same console can ask `cfg:u` for the same hash with the same salt and derive the same key.
- Other homebrew running on the console, for the same reason, or reading the app's memory while it runs.
- Someone who has obtained the console's LocalFriendCodeSeed some other way ([above](#key-source)).

The Settings tab says this in plain words before the setting is turned on: "Passwords are encrypted with a key from this 3DS. Safe if the SD card is copied; NOT from anyone who has this 3DS or other homebrew on it."

An optional PIN mixed into the key would protect against someone holding the console, at the cost of typing the PIN instead of the password. It is not implemented.

## Keeping secrets out of logs and memory

- **The T06 rules still apply** ([nla-3ds.md](nla-3ds.md#keeping-the-password-secret)). A saved password is opened into the same `rdp_credentials` buffer a typed one goes into, copied into FreeRDP's settings by `rdp_start()`, and wiped there with `rdp_wipe()` on every path. The probe wipes its whole credentials struct as before.
- **Opened only when used.** Memory holds sealed entries only. `cred_open()` decrypts into a local buffer, copies out only after the tag and the padding check pass, and clears the local buffer either way. A password waiting for **Remember** is sealed at the prompt and held sealed.
- **Logs.** `diag.log` and `rdp-wlog.log` may say that a saved password was used, saved, forgotten, could not be opened or was refused, with the host, port and user name. Never the password, the secret or the key. The host test captures everything logged and checks that none of its test passwords appears.
- **The T06 keyboard gap is closed.** libctru's `swkbdInputText()` hands the text back through a block it gets from `memalign(0x1000, ...)` and frees without clearing (`source/applets/swkbd.c`). The app now links with `--wrap=memalign,--wrap=free` (`source/platform/secret_input.c`). While a password prompt is open, the page-aligned block is remembered, and it is cleared before it is freed. Outside a prompt the wrappers cost one comparison. After every password prompt the log says `rdp: keyboard memory cleared after the password` (or `NOT cleared`, which would mean the wrap missed the block: report it). The keyboard applet's own memory, in its own process, is out of reach.

## Code

| File | What |
| --- | --- |
| `include/config/credentials.h`, `source/config/credentials.c` | The file format, HKDF, AES-256-GCM sealing and opening, the store. OpenSSL only: FreeRDP build and host test |
| `include/rdp/passwords.h`, `source/rdp/rdp_passwords.c` | The app's rules: on and off, load and check at start, hold and commit, forget, the key from the console secret for each use |
| `source/platform/platform.c` | `platform_console_secret()`: `CFGU_GenHashConsoleUnique()` |
| `source/platform/secret_input.c`, `Makefile` | The keyboard memory wipe (`--wrap=memalign,--wrap=free`) |
| `source/rdp/rdp_session.c` | Saved password, **Remember**, commit after connecting, the countdown and the refusal rules |
| `source/ui/ui_settings.c`, `source/ui/ui_hosts.c` | **Passwords** on the Settings tab; **pw saved**, **Forget**, and forgetting on delete and edits on the Hosts tab |
| `source/rdp/rdp_stub.c` | The plain `make` build: no saved passwords |

## Host test

`make -C tests/config-host` builds the real `credentials.c` and `rdp_passwords.c` (with a stand-in console secret that can be switched to another console's, or to none) with ASan and UBSan:

- **Format and round trip:** two entries saved and loaded back, same salt, both open; a profile without an entry is none. No password appears in the file, which is the same size for a 1-byte password as for a long one. A second entry for the same target, extra bytes at the end, and a header that is not ours are skipped.
- **Keys:** the same for the same secret and salt, different for another console's secret or another salt.
- **Nonces:** the same password sealed twice gives different nonces and ciphertexts; 500 seals give 500 different nonces.
- **Wrong key:** another console's key opens nothing and leaves the output empty; the start-up check drops every entry.
- **Tampering:** every single byte of the file changed in turn, and the file cut short at every seventh byte: never do both entries open with no skipped entries.
- **Binding:** an entry with its host, port or user changed, another entry's ciphertext under its host, and an entry opened in another file (salt): none opens.
- **Limits:** passwords of 0 and 128 bytes, bad hosts, port 0, no user and a control character are refused; 127 bytes is accepted; a full store refuses one more.
- **The app's rules:** off reads and writes nothing (an existing file is not touched); no console secret, no turning on; a held password not committed is never saved, nor one forgotten before the connection; committed ones survive a restart; another console's file and a changed entry are not used; an entry no profile matches is dropped; forgetting the last one removes the file; turning off removes it and memory; turning on again starts empty.
- **Secrets:** every file the test wrote, and everything it logged, is searched for the test passwords: none is there.

## Hardware test procedure

Not yet run. With a Windows host and logging on:

1. **Off:** with **Passwords** off, connect: the prompt has two buttons; `credentials.bin` is not created.
2. **On:** touch **Passwords**: the warning appears; touch again: **On**. The log says `passwords: ...`.
3. **Remember, wrong first:** connect, type a wrong password, **Remember**: `Wrong user name or password`; no **pw saved**, no `credentials.bin`.
4. **Remember:** **A**, type the right one, **Remember**: session; **pw saved** on the Hosts tab. The log says `keyboard memory cleared`.
5. **Restart:** exit and relaunch, **Connect**: no keyboard, session.
6. **Drop:** during the session, turn the host's network off for a minute (or close the lid): `Connection lost`, then `Reconnecting in 5 s (1 of 3)`. Bring the network back: the session comes back without the keyboard. Repeat and press **B** during the countdown: it stops.
7. **Refused:** change the account's password on the host, then **Connect**: `Saved password refused: X forget it, A type it`, after one attempt only (check the host's security log for one failed logon). **X**: the keyboard; type the new one with **Remember**.
8. **Another console** (if available): copy `credentials.bin` and `settings.cfg` to it: no **pw saved**, the password is asked for; the log says the entries could not be opened.
9. **Edit by hand:** change one byte of `credentials.bin` on a PC: that profile asks for its password.
10. **Off again:** **Passwords**, **Delete all?**: `credentials.bin` is gone.
11. Search `diag.log`, `rdp-wlog.log`, `profiles.cfg`, `settings.cfg`, `known-hosts` and `credentials.bin` for the passwords used: none should be found.

Repeat 5 and 6 on an Old 3DS where one is available.

## Open items

- **Hardware run** ([above](#hardware-test-procedure)), on a New and an Old console.
- **An optional PIN** in the key, against someone holding the console.
- **Delays** of 5, 10 and 20 s are a guess at how long the 3DS takes to bring Wi-Fi back after the lid opens; the hardware run should check that.
