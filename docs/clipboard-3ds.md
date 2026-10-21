# Clipboard text (T15)

**Status:** Plain text can be copied both ways between the 3DS and the host over RDP's standard clipboard channel (`cliprdr`, [MS-RDPECLIP]). FreeRDP's own channel code does it; no companion software runs on the host. Nothing moves until the user touches a button on the new **Clip** tab, and every step shows there. The channel can be turned off on the **Settings** tab. Text from the 3DS is cut at 1,024 UTF-16 units. The first 4,096 characters of the host's text are kept, and a clipboard message over 64 KiB is dropped before FreeRDP buffers it. Neither text is ever logged or saved, and both are wiped when the session ends. On Linux, a host test covers the text conversions, the line wrapping and the size guard ([below](#host-test)). The unchanged backend was also run against a FreeRDP server with NLA and a scripted clipboard on loopback, through every rule below and every failure ([below](#desktop-loopback-check)). The 3DS cross-build links the channel and adds 26 KB of code. **It has not run on hardware or against Windows yet.**
**Date:** 21 October 2026
**Issue:** [T15](https://github.com/soup-bowl/3ds-rdp/issues/15)
**Scope:** Plain text in both directions through the standard RDP clipboard channel, within the 3DS's input and screen limits, with the directions, the size limits, consent and visibility set out below. No files, images or rich text, and no companion host service.

## The rules

These were settled before the channel was turned on, as the issue asks.

| | 3DS → host | Host → 3DS |
| --- | --- | --- |
| **Started by** | Touching **To host** and typing the text on the system keyboard. Only that text is offered | Touching **Get**. Copying on the host only tells the 3DS that the host has text |
| **What the other side learns before that** | Nothing | That the host's clipboard changed, and whether it holds text: the format list. Never the text |
| **Moves when** | The host pastes (Ctrl+V or similar), as often as it pastes. Every paste is counted on the tab | Once per **Get** |
| **Stops when** | The host copies something itself, **Clear** is touched, or the session ends. A paste after that gets nothing | Once the text has arrived. A new copy on the host needs a new **Get** |
| **Format** | `CF_UNICODETEXT` only. Every other format the host asks for is refused | `CF_UNICODETEXT` only. A copy without it (an image, files) shows as "not text" and cannot be fetched |
| **Limit** | 1,024 UTF-16 code units, the system keyboard's limit. A line break counts 2 (CR LF). Longer text is cut at a whole character | The first 4,096 characters are kept and shown. The rest is counted, not kept. A message over 64 KiB (about 32,000 characters) is dropped unread |
| **Shown** | The number of characters offered, and how often the host pasted them | Whether the host has text, then the text itself, with how much was cut |
| **Kept** | In memory, until replaced, cleared or the session ends; then wiped | The same |

And for both:

- **Off switch:** **Clipboard** on the **Settings** tab, **On** by default. Off, the client does not ask for the channel at all: the host sees a client without a clipboard, as before T15. The setting applies from the next connection.
- **Logged:** that something happened, with sizes and counts: `clip: host clipboard changed, 2 formats, text`, `clip: got 64 bytes from the host, 29 of 29 characters kept`, `clip: host asked for format 13: 3DS text sent`, and a summary as each session ends. **Never the text.**
- **Saved:** nothing. The texts are never written to the SD card.
- **Not supported:** files, images, HTML or RTF, and locking the clipboard. The client's capabilities say so: long format names only, no file streams, no locking.

On the host, a 3DS text pastes wherever text pastes. Many Windows apps and the host's own clipboard history also see it then, as with any RDP client.

Why both directions, and why each needs a touch: the 3DS's way in is a system keyboard, slow for anything long, so 3DS → host is the useful direction: type a URL, a command or a paragraph once, then paste it into a field that ignores the Unicode key events **X** sends (some games and remote tools), or paste it again and again. Host → 3DS lets the user read a long line on the lower screen (a path, an error message, a code to type elsewhere) without zooming. Neither direction is worth the user's clipboard reaching the other side by surprise, so neither happens unasked.

## The Clip tab

The fourth of the session tabs: **Keys**, **Pad**, **Touch**, **Clip**, **Logs**. Like them, it is there from the start of a connection until it is closed.

```
 Keys | Pad | Touch | Clip | Logs
 To host:   21 chars, pasted 2x
 From host: text copied, Get it
 Host pasted the 3DS text                    <- the last thing that happened
 +--------------------------------------+
 | Hello from host                      |    <- the host's text, after Get
 | line 2 caf? ?                        |
 |                                      |
 | 1-12/40              first 4096 of 9000
 +--------------------------------------+
 [To host][  Get  ][ Clear ][  ↑  ][  ↓  ]
```

| Button | Does | Usable when |
| --- | --- | --- |
| **To host** | Opens the system keyboard (multi-line, up to 1,024 characters). **OK** offers the text to the host's clipboard; cancel offers nothing. The session goes on while it is open; held buttons and latched modifiers are let go first, as for **X** | The clipboard is on in **Settings** |
| **Get** | Asks the host for its text. It shows when it arrives, or why not | The host's clipboard has text and no request is outstanding |
| **Clear** | Wipes both texts: the host then pastes nothing from the 3DS | There is a text either way |
| **↑** / **↓** | A page (12 lines) up or down through the host's text | There is more to see |

Before the first **Get** the box explains the buttons. The host's text is wrapped at 38 columns, at spaces where it can be. The font is ASCII: any other character shows as `?` there, though it is kept and sent as it is. The tab's copy of the text is wiped when the tab is left; coming back shows it again from the backend's copy.

The status lines say what each side has: `To host: nothing`, `21 chars, pasted 2x`, `21 chars, waiting for it` (offered before the host's clipboard was ready: it is sent then), `21 chars, replaced on the host` (the host copied since); `From host: -` (not linked), `not linked yet`, `no text copied`, `text copied, Get it`, `asking...`. Below them is the last event, in words:

| Event | Note |
| --- | --- |
| Channel joined; host's clipboard ready | `Waiting for the host's clipboard`, `Linked to the host's clipboard` |
| The host copies | `Host copied text: Get fetches it`, or `Host copied something that is not text` |
| The host pastes the 3DS's text | `Host pasted the 3DS text` |
| The host's text arrives | `Got 29 characters`, or `Got the first 4096 of 20000 characters` |
| The host refuses, or does not answer in 10 s | `The host gave no text`, `No answer from the host` |
| The host's text is over 64 KiB | `Host text too large: 195 KB (most 64 KB)` |
| A host format list over 64 KiB | `Host clipboard list too large` (treated as a copy that is not text) |
| The connection ends | `Connection over: both texts wiped`; **To host** is greyed out |

## Protocol

[MS-RDPECLIP] in FreeRDP's client plugin (`channels/cliprdr/client`, unchanged), driven by [`rdp_clipboard.c`](../source/rdp/rdp_clipboard.c):

1. The client asks for the `cliprdr` static channel (`RedirectClipboard`), and FreeRDP loads the plugin from its static channel table. The host joins it at connection.
2. The host sends its capabilities and Monitor Ready. The client answers with its capabilities (version 2, `CB_USE_LONG_FORMAT_NAMES` only) and its first format list: empty, or `CF_UNICODETEXT` if a text was offered already.
3. **Host copies:** the host sends a format list. The client notes whether it has `CF_UNICODETEXT`, drops its own offered text (the host's clipboard is the host's now), and answers with a Format List Response (OK).
4. **Get:** the client sends a Format Data Request for `CF_UNICODETEXT`. The answer (UTF-16LE, CR LF, NUL-terminated) is converted to UTF-8 with `\n` lines and cut to 4,096 characters. Unpaired surrogates become U+FFFD.
5. **To host:** the client sends a format list with `CF_UNICODETEXT` alone. Each Format Data Request from the host for it is answered with the text, NUL-terminated. Requests for anything else, or after the text is gone, get a failure response.

FreeRDP sends no empty format list after the first one, so **Clear** cannot withdraw the announcement from the host. It wipes the text, and the next paste on the host gets a failure response and pastes nothing.

### Settings

| FreeRDP setting | Value | Why |
| --- | --- | --- |
| `FreeRDP_RedirectClipboard` | The **Clipboard** setting | Loads the plugin, and so asks for the channel |
| `FreeRDP_ClipboardFeatureMask` | `CLIPRDR_FLAG_LOCAL_TO_REMOTE \| CLIPRDR_FLAG_REMOTE_TO_LOCAL` | Text both ways; FreeRDP refuses file transfers either way without the `_FILES` flags |
| `FreeRDP_ThreadingFlags` | adds `THREADING_FLAGS_DISABLE_THREADS` | The plugin otherwise starts a thread of its own; this way its callbacks run on the connection thread, inside `freerdp_check_event_handles()` |

### The size guard

FreeRDP gathers each virtual channel message from its chunks (1,600 bytes each) into one buffer, grown to whatever length the host sends, before the plugin sees it. A host could make that buffer as large as it likes, and an honest one sends the whole clipboard when asked: 20 MB of text if 20 MB was copied. That would not fit in the 3DS's heap beside the session, and the allocation would fail inside FreeRDP.

So the client puts itself in front of FreeRDP's `ReceiveChannelData` and passes each chunk of the clipboard channel through `clip_guard_chunk()` ([`rdp/clip.h`](../include/rdp/clip.h)) first. A message whose first chunk announces more than 64 KiB is dropped there, every chunk of it, and FreeRDP never buffers any of it. When its last chunk has gone by, whoever was waiting hears so: a Get shows "too large"; a dropped format list is answered with a failure response and treated as a copy that is not text. Other channels and smaller messages pass unchanged. The limit allows a host's text of about 32,000 characters, of which the first 4,096 are kept.

### Threads

The channel's callbacks and the guard run on the connection thread, which is the only thread that talks to FreeRDP ([T08](desktop-3ds.md)). The Clip tab runs on the main thread: **To host**, **Get** and **Clear** set a request under a lock and wake the connection thread through the input event ([`rdp_input.c`](../source/rdp/rdp_input.c)), which sends it before it reads the next update. The texts and the status are behind the same lock.

## Build and size

The minimal profile ([`cmake/freerdp-minimal.cmake`](../cmake/freerdp-minimal.cmake)) now turns channels on (`WITH_CHANNELS`, `WITH_CLIENT_CHANNELS`) and every channel but `cliprdr` off, by name, so that none comes back with a FreeRDP update. `drdynvc` off keeps every dynamic channel out too. `scripts/freerdp-3ds-build.sh` checks that `cliprdr_VirtualChannelEntryEx` is in the binary.

Measured with `scripts/freerdp-3ds-build.sh` in the `devkitpro/devkitarm` image, `--gc-sections`:

| | Before T15 | Profile change only | T15 |
| --- | --- | --- | --- |
| `3ds-rdp.3dsx` | 3,460,460 | 3,486,932 | 3,501,048 |
| `.text` | 3,311,436 | 3,337,444 | 3,351,372 |
| `.bss` | 662,252 | 662,268 | 701,492 |
| `libfreerdp-client3.a` | 1,146,508 | 1,691,218 | 1,691,218 |
| FreeRDP and WinPR, retained | 970,567 | 990,750 | 990,842 |

The channel costs 26 KB of code: the plugin (about 17 KB), FreeRDP's channel loader (2 KB) and the rest of the client common code it pulls in. The client's own code adds 14 KB more. The 39 KB of `.bss` are the fixed text buffers: the host's text in the backend and the tab's copy of it (16 KB each, up to 4,096 characters of 4 UTF-8 bytes), the system keyboard's output (4 KB) and the offered text (2 KB). At run time FreeRDP's buffer for one clipboard message is at most 64 KiB, briefly, while a host's text arrives. The plugin's own state is small, and the channel has no thread. The heap during a session has not been measured on hardware.

## Code

| File | What |
| --- | --- |
| [`include/rdp/clip.h`](../include/rdp/clip.h), [`source/rdp/rdp_clip.c`](../source/rdp/rdp_clip.c) | The limits; UTF-8 ↔ `CF_UNICODETEXT`; line wrapping for the tab; the size guard. No FreeRDP: the host test builds it |
| [`source/rdp/rdp_clipboard.c`](../source/rdp/rdp_clipboard.c) | The channel: settings, callbacks, the guard in front of `ReceiveChannelData`, the requests from the main thread, the summary |
| [`source/ui/ui_clip.c`](../source/ui/ui_clip.c) | The Clip tab |
| [`include/rdp/rdp.h`](../include/rdp/rdp.h) | `rdp_clip_*()` for the main thread; `rdp_screen_suspend()` and `rdp_screen_restore()` around the system keyboard, shared with **X** |
| [`source/config/settings.c`](../source/config/settings.c), [`source/ui/ui_settings.c`](../source/ui/ui_settings.c) | `clipboard=on` in `settings.cfg`, and its button |
| [`source/rdp/rdp_input.c`](../source/rdp/rdp_input.c) | Uses the shared UTF-8 decoder, which now also refuses overlong forms and encoded surrogates |

## Host test

```sh
make -C tests/clip-host
```

[`tests/clip-host`](../tests/clip-host) builds the real `rdp_clip.c` for Linux with ASan and UBSan, every buffer allocated to its exact size:

| Test | Checks |
| --- | --- |
| `utf8` | Every sequence length; a lone continuation byte, `0xFF`, sequences cut off by the NUL, overlong forms, an encoded surrogate and a code point past U+10FFFF are each one U+FFFD of the right length |
| `to16` | `\n` becomes CR LF and a CR LF stays one; pairs outside the BMP; exactly full is not cut, one more is; never half a CR LF or half a pair; 2,000 random texts at random limits never write past the buffer or end on half a character |
| `from16` | CR LF to `\n`, a lone CR kept; stops at the first NUL, works without one, ignores an odd byte; unpaired surrogates either way; the character limit; a small buffer takes only whole characters and none after the first left out; 5,000 characters keep 4,096 and count 5,000 |
| `round` | 2,000 random texts (ASCII, Latin, CJK, emoji, line breaks) to `CF_UNICODETEXT` and back are unchanged |
| `wrap` | Breaks at the last space that fits, splits long words, a leading space is not a break, `\n` and blank lines, tabs and control characters, non-ASCII as `?`; 1,000 random texts: every line fits and the text always moves on |
| `guard` | Small and chunked messages pass; exactly 64 KiB passes, one byte more is dropped, every chunk, and reported at its last with its type and length; a too-large single chunk; the next message passes again; a new first chunk ends a dropped message that never sent its last |

81,969 checks, all passing. `tests/config-host` also checks the `clipboard` setting: on by default and for a file from before T15, `off` read back, invalid values skipped.

## Desktop loopback check

As in [T13](profiles-3ds.md#desktop-loopback-check), the backend (`rdp_client.c`, `rdp_clipboard.c`, `rdp_clip.c`, `rdp_graphics.c`, `rdp_input.c`, `rdp_cert.c`, `rdp_trust.c` and the layout, region and certificate-store code) was compiled **unchanged** for Linux with ASan and UBSan, against FreeRDP 3.32.2 built with this profile plus the server side, with host stand-ins for `<3ds.h>`, `diag` and `net_tcp_connect()`. A driver played the probe's and the Clip tab's part. The server ran in the same process: FreeRDP's peer API with NLA through a WinPR SAM file, and FreeRDP's `cliprdr` server channel, whose clipboard the driver scripted. None of it is committed.

| Case | Result |
| --- | --- |
| Clipboard **off** | The host sees no `cliprdr` channel; `rdp_clip_offer()` refused |
| Clipboard on | Channel joined; capabilities, then an empty first format list |
| Host copies a bitmap | `not text`; **Get** refused; nothing requested |
| Host copies text with `é` and an emoji, two lines | Nothing requested until **Get**; then the text exactly, CR LF as `\n`, 29 characters |
| **To host** with two lines | Format list with `CF_UNICODETEXT`; the host pastes twice and gets the text both times, CR LF and NUL, exactly; `CF_TEXT` refused; `pasted 2x` |
| Host copies after that | The 3DS text is no longer given: the next paste is refused |
| Offer, then **Clear** | The next paste is refused; both texts empty |
| 3,000 characters offered | The host gets the first 1,024 |
| Host text of 20,000 characters (40 KB) | Arrives; the first 4,096 kept, 20,000 counted |
| Host text of 100,000 characters (200 KB) | Dropped at the guard: `Host text too large`, the session goes on, and the next copy is fetched normally |
| Host refuses its own text | `The host gave no text` |
| Host never answers | Given up after 10,018 ms: `No answer from the host`; the next **Get** works |
| Host format list of about 100 KB (1,000 long format names) | Dropped; a failure response sent; `not text`; the next copy works |
| Session ends with a text offered | Both texts wiped, the status cleared; offering or fetching after the end refused |
| Text offered before the host's clipboard is ready | Sent in the first format list; the host pastes it |
| Secrets in the log | Neither the test texts nor the password appear in the `diag` log or the output |
| ASan, UBSan, LeakSanitizer over all of the above | 121 checks, no errors, no leaks |

The session summaries read `rdp clip: linked; host copied 10 times, 8 fetched; 4 3DS texts offered, pasted 3 times; 2 dropped`.

FreeRDP's server is not Windows. **This is not evidence for Windows.** It shows that the client keeps to [MS-RDPECLIP] as FreeRDP implements it, keeps to its own rules, survives every failure above, and keeps the texts out of the log. Windows's clipboard (`rdpclip.exe`) sends more formats, synthesises `CF_TEXT` and `CF_OEMTEXT` from `CF_UNICODETEXT`, and may be turned off by policy; only a hardware run shows how the client fares with it.

## Hardware test procedure

On the Windows 11 host from [T14](compatibility-3ds.md), with **Logging** on:

1. **Settings:** **Clipboard** shows **On**. Connect. The log says `clipboard on` and, once the session is up, `clip: channel joined` and `clip: host clipboard ready`. The Clip tab says `Linked to the host's clipboard`.
2. **Host → 3DS:** on the host, copy a word in Notepad. The tab says `Host copied text: Get fetches it`. Touch **Get**: the word appears. Copy a paragraph with a line break and an accented letter: **Get** shows the lines, the accent as `?`.
3. **Not text:** copy a file in Explorer, then an image (Print Screen). The tab says `not text`; **Get** stays grey.
4. **3DS → host:** touch **To host**, type two lines, **OK**. Paste in Notepad (Ctrl+V on the **Keys** tab, or the host's Edit menu): both lines, as typed. Paste again: the tab counts `pasted 2x`. Paste into a browser's address bar and into a PowerShell window.
5. **Replaced, cleared:** copy something on the host: the tab says `replaced on the host`. Offer a text again, **Clear**, paste on the host: nothing pastes.
6. **Long:** offer the longest text the keyboard takes; paste it and count. On the host, copy about 10,000 characters (a long web page): **Get** says `first 4096 of …`; page through it with **↓**. Copy a very large text (select all in a large log file): **Get** says `Host text too large`, and the session goes on.
7. **Clipboard history:** on the host, Win+V: the 3DS text is in the history. (Expected: the host treats it like any pasted text.)
8. **Off:** disconnect, set **Clipboard** to **Off**, connect: the tab says `Clipboard off`; on the host, copying and pasting work locally and nothing reaches the 3DS.
9. **Policy:** if the host can be changed, turn clipboard redirection off (Group Policy: *Do not allow Clipboard redirection*) and connect with **Clipboard** on: the tab should stay at `Waiting for the host's clipboard`, and the session should be unaffected.
10. Copy `diag.log` and `rdp-wlog.log`: the `clip:` lines and the `rdp clip:` summary are there, and none of the texts is.

## Hardware results

Not yet run.

## Open items

- **Hardware run** ([above](#hardware-test-procedure)): the issue's "done when" asks for the supported Windows matrix, which is one Windows 11 host today ([T14](compatibility-3ds.md#matrix-clipboard-t15)).
- **The system keyboard's limit:** 1,024 characters are asked for; whether the keyboard applet allows that many, and how usable it is that long, is for the hardware run.
- **Characters outside ASCII** are kept and sent as they are but shown as `?` on the tab. A font with Latin-1 would show most European text.
- **Withdrawing an offer:** FreeRDP sends no empty format list after the first, so **Clear** wipes the text but the host still lists the 3DS as having some until it next copies. Pasting then gets nothing, which is safe but may puzzle; sending an empty list would need a FreeRDP patch.
- **Heap at run time** with the channel on, against off, on hardware: the `rdp matrix` heap peak of two runs would show it.
