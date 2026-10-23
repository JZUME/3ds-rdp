# Interactive desktop on 3DS (T08)

**Status:** Once the session paints, the remote desktop replaces the status screen on the **400 × 240 top screen**, with the remote cursor drawn over it. The Circle Pad moves the pointer, **A**/**B** are the left and right buttons (held, so drag works), **L**/**R** turn the wheel, the D-pad sends arrow keys, and **X** opens the system keyboard and types the text on the host. Each stage of the graphics path is timed separately (protocol, decode, colour conversion, copy, presentation), and every click or key press measures how long until the next update is on screen. On Linux the unchanged backend and view code drove a FreeRDP NLA server on loopback, under ASan and UBSan: every input type reached the X server, and the presented framebuffer matched the decoded viewport pixel for pixel outside the cursor ([below](#desktop-loopback-check)). **On a New 3DS against the Windows 11 host, the project owner found the desktop rendered correctly and every button worked as expected of an RDP client** ([run 1](#hardware-results)); a desktop larger than 400 × 240 ran off the screen. That is now fixed: larger desktops, offered in the screen's 5:3 shape up to 1200 × 720, are **scaled down to fit** ([below](#larger-desktops-fit-to-the-screen)), and a FreeRDP patch stops it allocating decoders this client never uses, which cut the loopback heap peak at 1200 × 720 from 30.7 MB to 9.9 MB. A second hardware run confirmed it, and the owner judged **milestone A passed** ([decision record](decision-milestone-a.md)). Logs from a hardware run are still needed for the timing and memory figures.
**Date:** 19 October 2026
**Issue:** [T08](https://github.com/soup-bowl/3ds-rdp/issues/8)
**Scope:** The session surface on the full top screen, the smallest working pointer, left/right click and one keyboard path, timings for each stage, and the evidence for the milestone A decision. Dirty-region presentation and caches are T09; pan, zoom and a larger workspace are T10; the lower-screen keyboard and touch pointer are T10–T12.

## What changed from T07

| Area | T07 | T08 |
| --- | --- | --- |
| Top screen during a session | Status text only | **The remote desktop**, from the first update on; **SELECT** switches between it and the status screen |
| Desktop sizes offered | 400 × 240, 640 × 480, 800 × 480, 800 × 600, 1024 × 768 | **5:3 only**: 400 × 240, 600 × 360, 800 × 480, 1000 × 600, 1200 × 720. Anything larger than the screen is **scaled down to fit** |
| FreeRDP decoders | All, sized for the desktop (12.5 MB at 800 × 480 in T05) | Interleaved only, unless the host chooses 32 bpp ([patch 0003](#decoders-and-memory)) |
| Bottom screen | Diagnostics log | A 9-row **session panel** (size, updates, pointer, timings, latency, heap, CPU, controls) above the log |
| Cursor | Decoded into a buffer, not drawn | Drawn over the desktop with its hotspot and alpha; the system arrow is drawn for the host's default pointer; hidden when the host hides it; follows the host's pointer moves |
| Input | None | Pointer, left/right button, wheel, arrow keys, Enter and Unicode text, queued to the connection thread |
| Disconnect | **B** | **START** (and **B** on the status screen); **START** no longer exits the app during a session |
| Timings | Connect, first update | Plus `rx`, `paint`, `convert`, `copy`, `send`, `present`, `flush` and input-to-screen latency, every 10 s and at the end |
| CPU | Not set (268 MHz) | New 3DS: **804 MHz and the L2 cache** by default; **↑**/**↓** on the harness screen switch to 268 MHz without L2, an approximation of an Old 3DS |
| Log header | Heap and linear heap at start | Plus the heap limit and the CPU mode |

The connection, NLA, certificate path and graphics capabilities are unchanged from T06 and T07.

## Display

The libctru console already sets the top screen to RGB565 and single buffering, so the client draws straight into that framebuffer and the main loop's `gfxFlushBuffers()` makes it visible: no texture upload, no GPU. The framebuffer is rotated (240 pixels a column, 400 columns), so a pixel at (x, y) on screen is at `x × 240 + 239 − y`.

Each frame `rdp_view.c` on the main thread:

1. takes the viewport lock (`rdp_viewport_acquire()`) and reads the bounding box of everything the connection thread copied in since the last frame;
2. adds the cursor's old and new rectangles if it moved or changed shape, and the whole cursor if an update touched any part of it;
3. copies that box from the 400 × 240 viewport into the framebuffer, one screen column at a time, and releases the lock;
4. draws the cursor: opaque pixels are written, partly transparent ones blended in RGB565.

Only the box that changed is copied. One bounding box is crude (two small changes in opposite corners copy the whole screen); T09 replaces it with real dirty regions and fixes the cursor being blended again on every unrelated update ([dirty-regions-3ds.md](dirty-regions-3ds.md)). Switching to the status screen and back, and closing the system keyboard, redraw the whole screen.

If the desktop is larger than the screen, the viewport holds all of it, scaled down ([below](#larger-desktops-fit-to-the-screen)).

## Larger desktops: fit to the screen

The first hardware run showed a desktop larger than 400 × 240 running off the screen: only its top-left corner was shown. Now the connection thread scales the whole desktop into the viewport as it copies each update:

- **Sizes:** **←**/**→** on the harness offer 400 × 240, 600 × 360, 800 × 480, 1000 × 600 and 1200 × 720: the screen's 5:3 shape at 1, 1.5, 2, 2.5 and 3 desktop pixels to a screen pixel, so a 5:3 desktop fills the screen exactly. A host can still answer with another size (FreeRDP's shadow server always uses its own screen's); the desktop is then scaled by the same factor both ways until it fits, and centred with black bars.
- **Filter:** each screen pixel is the average of the block of desktop pixels it covers, per RGB565 channel (a box filter over whole pixels: at 1.5× the blocks alternate one and two pixels wide). At 2× and 3× every block is the same size. Thin lines and text stay visible as grey rather than dropping out, as they would with nearest-neighbour sampling, but small text becomes hard to read at 2.5× and 3×. Reading it needs zoom, which is T10. No floating point and no division per pixel: the block edges come from two tables made once per size, and the average uses a table of reciprocals.
- **Only what changed:** each painted rectangle maps to the screen pixels whose blocks it touches, and only those are recomputed.
- **Pointer:** the pointer moves in desktop pixels, so a small Circle Pad tilt still moves one desktop pixel even at 3×; the speed is scaled with the desktop, so the cursor crosses the screen in the same time at every size. The cursor is drawn at its own size at the scaled position, not shrunk. Clicks go to the exact desktop pixel.
- **Cost:** `copy` now includes the scaling. A full 1200 × 720 update reads 864,000 pixels to make 96,000; the [profile](#profile) shows what it costs on the ARM11.

The panel's first row shows the scale (`1200x720 16bpp classic fit 33%`), and the log records the layout (`rdp gfx: desktop scaled to 400x240 at 0,0 to fit in the 400x240 viewport`).

### Decoders and memory

FreeRDP sets up its bitmap decoders before connecting, sized for the desktop asked for, and by default sets up all of them. At 800 × 480 they took 12.5 MB in [T05](freerdp-3ds.md#hardware-results): progressive 3.6 MB and ClearCodec 1.9 MB, which only the graphics pipeline uses, and planar 6.75 MB, which decodes only 32 bpp bitmaps. They grow with the desktop, so 1200 × 720 would not have fitted. [`ports/freerdp/patches/0003-codecs-without-graphics-pipeline.patch`](../ports/freerdp/patches/0003-codecs-without-graphics-pipeline.patch) changes `freerdp_settings_get_codecs_flags()`: without the graphics pipeline it leaves out the pipeline codecs, and planar too while the colour depth is below 32 bpp. Interleaved, which decodes the 16 bpp bitmaps Windows sends, stays. If a host answers with 32 bpp, the client adds planar after activation, sized for the desktop, before any bitmap arrives (`rdp gfx: host chose 32 bpp, planar decoder added`).

Peak heap in the [loopback check](#desktop-loopback-check), Linux, the same session with and without the patch:

| Desktop | FreeRDP as pinned | With patch 0003 |
| --- | --- | --- |
| 400 × 240 | 15.6 MB | **8.4 MB** |
| 1200 × 720 | 30.7 MB | **9.9 MB** |

About 7 MB of that is the context itself (mostly the bulk compression contexts) before anything connects. On the 3DS, T07 peaked at 14.6 MB at 400 × 240.

## Input

| 3DS | Sent | Notes |
| --- | --- | --- |
| Circle Pad | Pointer move (absolute, desktop pixels) | Relative motion with a squared response: about 7 pixels a frame at full tilt, single pixels at small tilts. A dead zone of 16 |
| **A** / **B** | Left / right button down while held, up when released | So holding **A** and moving drags |
| **L** / **R** | Wheel one notch up / down (120) | Repeats every 100 ms after 400 ms held |
| D-pad | Arrow key down, repeats, up (scancodes, extended) | Repeats every 50 ms after 500 ms held, as a PC keyboard would |
| **X** | System keyboard; the text is sent as Unicode key events, a new line as Enter (scancode) | Up to 128 characters. Blocks the main thread while open; the session keeps running. The text is never logged, only its length |
| **Y** | Snapshot (as T07) | |
| **SELECT** | Switch to the status screen | Releases any button or key still held on the host |
| **START** | Disconnect | |

The host's input capability decides whether Unicode text works; Windows supports it. FreeRDP's shadow server does not implement it (the loopback check shows the events arriving and being ignored). A full keyboard with modifiers and scancodes is the T10–T12 lower-screen UI; the keyboard is now in place ([T12](keyboard-3ds.md)).

### Threads

Only the connection thread talks to FreeRDP. The main thread queues events (`rdp_input.c`, 384 entries; consecutive moves are merged) and sets an event that the session loop waits on together with FreeRDP's handles. The connection thread sends everything queued before it processes what arrived, so input is not held up behind a large update. With the WinPR port's waits, that event ends a socket wait within one poll slice (10 ms, [T04](winpr-3ds.md)). Keeping all FreeRDP calls on one thread also avoids the open question of SOC calls from two threads on the same socket.

libctru starts pthreads (and so WinPR's connection thread) at priority 0x3F on the application core, below the main thread (0x30). Presentation therefore always preempts decoding; decoding runs while the main thread waits for the next VBlank. Both run on core 0; the New 3DS's extra cores are unused.

## Profile

The issue asks for protocol decode, colour conversion, copying and presentation to be measured separately. The client records, from activation to disconnect:

| Name | Thread | What is timed |
| --- | --- | --- |
| `rx` | connection | Each `freerdp_check_event_handles()` call: reading the socket, TLS, bulk decompression, parsing, decoding, painting and `copy`. Its share of the session time is the connection thread's **busy** figure |
| `paint` | connection | `BeginPaint` to `EndPaint` of one update: parsing it, decoding bitmaps and drawing orders into the GDI surface |
| `convert` | connection | **`PROFILE=1` builds only.** Inside `paint`: FreeRDP's pixel copies and colour conversion (`freerdp_image_copy()` and `freerdp_image_copy_no_overlap()`), timed by wrapping both at link time (`-Wl,--wrap`). This catches the codecs writing pixels in the surface format and the GDI blitting bitmaps into the surface. At 16 bpp into RGB565 it is a copy; at 32 bpp it would be a real conversion |
| decode | — | `paint` − `convert` (`PROFILE=1` builds): interleaved RLE decoding, parsing and order drawing |
| `copy` | connection | `EndPaint`: the painted rectangles copied from the surface into the viewport |
| `send` | connection | Each input event handed to FreeRDP |
| `present` | main | Steps 1–4 [above](#display) for a frame that changed: the rotated copy and the cursor |
| `flush` | main | `gfxFlushBuffers()` each frame while the desktop is shown: writing the framebuffers back from the CPU cache so the LCD sees them |

### Profiling builds (T25)

The T08 and T09 questions are answered, so the measurements that cost the connection thread time on every update are left out of normal builds. Build with `PROFILE=1` to put them back:

```
PROFILE=1 scripts/freerdp-3ds-build.sh        # or: make clean && make PROFILE=1 FREERDP_PREFIX=...
```

| | Default and release builds | `PROFILE=1` |
| --- | --- | --- |
| `-Wl,--wrap=freerdp_image_copy*` (`convert`) | Not linked: `RDP_LDFLAGS` is empty | Linked; `rdp time convert` and `convert` in `rdp perf` / `rdp profile` |
| Bitmap cache trace ([T09](dirty-regions-3ds.md#bitmap-caching)) | No bitmap data is hashed; no `rdp cache trace` line | Every bitmap rectangle hashed; `rdp cache trace` at the end |
| `rdp perf` and `rdp pipe:` every 10 s | Not logged | Logged |
| `rx`, `paint`, `copy`, `send`, `zoom` timings, `rdp time …`, `rdp profile` | Kept: the panel's busy figure and the T14 run records need them | Kept |
| `rdp matrix:` lines (T14) | Unchanged | Unchanged |

`scripts/freerdp-3ds-build.sh` checks the link: it fails if a default build has the wrap, or a `PROFILE=1` build lacks it. Without `PROFILE=1` the end-of-session profile line splits `paint` from `copy` only:

```
rdp profile over 7266 ms: rx 1.8% busy; paint 108 ms, copy 7 ms; 67 input sent, 0 refused, 0 dropped
```

In a `PROFILE=1` build, every 10 s during a session the log gets two lines, and at the end the totals:

```
rdp perf 7266 ms: 118 upd, rx 137 ms (1.8%), paint 108 (convert 9), copy 7 ms; 67 input; heap 0K
rdp present: 145 of 400 frames drawn, 55 ms, 11050 Kpx; flush mean 250 us
...
rdp time rx       302 x, total    137 ms, mean   453 us, max   2192 us
rdp time paint    118 x, total    108 ms, mean   913 us, max   1930 us
rdp time convert  118 x, total      9 ms, mean    74 us, max    267 us
rdp time copy     118 x, total      7 ms, mean    61 us, max    191 us
rdp time send      67 x, total     13 ms, mean   190 us, max    875 us
rdp profile over 7266 ms: rx 1.8% busy; decode 99 ms, convert 9 ms, copy 7 ms; 67 input sent, 0 refused, 0 dropped
rdp present 145 x, mean 377 us, max 3491 us, 11050 Kpx; flush 399 x, mean 250 us, max 250 us
rdp latency 11 probes: mean 42 ms, max 68 ms (queue->sent 0, ->1st update 32, ->screen 9)
```

(One session of the Linux loopback check, not the 3DS. The heap and flush figures there come from stand-ins.) The panel shows the running means.

### Input-to-screen latency

A left or right click, a wheel notch, a key press (not a repeat) or the first character of a typed text starts a **latency probe**, unless one is still waiting. The connection thread records when it sent the event and when the next update that changed the viewport ended; the main thread records when that update was on screen. Each answered probe is logged:

```
rdp latency left click: 34 ms to screen (queue->sent 0, ->1st update 24, ->screen 10 ms)
```

- `queue->sent`: the main thread queued it, the connection thread sent it (bounded by the poll slice);
- `->1st update`: the network round trip plus the host's reaction plus decoding;
- `->screen`: until the next presentation, at most one frame plus `present`.

It is a rough measure: the first update after an input is not necessarily its answer (Task Manager redrawing would answer it). Use clicks with a visible effect on an otherwise still desktop, as in the [procedure](#hardware-test-procedure). A probe without an update for 3 s is given up. The local cursor itself moves in the frame the Circle Pad is read; it does not wait for the host.

## CPU speed

On a New 3DS the app now turns on 804 MHz and the L2 cache at start (`osSetSpeedupEnable()`), as most New 3DS homebrew does. T05–T07 ran at the default 268 MHz. On the harness screen **↑** or **↓** switches between the two; the mode is on the status header, in the log header and on every `rdp probe` line. 268 MHz without the L2 cache is the closest a New 3DS gets to an Old 3DS's CPU, so the same session at both speeds gives a first Old-class estimate without Old hardware. It is not an Old 3DS: the memory available and the Wi-Fi are different.

## Screens and controls

**Harness** (no session): as T07, plus **↑**/**↓** for the CPU speed on a New 3DS.

**Desktop** (session, from the first update): the remote desktop and cursor on the top screen; the panel on the bottom (figures for illustration):

```
400x240 16bpp classic  desktop
upd 118  ptr 338,188 --
rx 1.8%  paint 913 cvt 74 copy 61 us
present 377 us (max 3491) flush 250
input->screen 34 ms (mean 42, n 11)
heap 14612K  804 MHz + L2
typed 3 characters
Pad move A/B click L/R wheel D-pad keys
X type Y snap SELECT status START end
```

`ERR` appears on the second row if any rectangle fell outside the surface, any surface bits or undecodable pointer arrived, or an input event was refused or dropped.

**Status** (**SELECT** during a session): the T07 probe screen. **B** or **START** disconnects, **Y** snapshots (with Logging on only: [T20](graphics-3ds.md#snapshots)), **SELECT** goes back to the desktop. When the session ends the status screen comes back with the result; **A**, **B** or **START** closes it.

## Desktop loopback check

As in [T07](graphics-3ds.md#desktop-loopback-check), the client was compiled **unchanged** for Linux against the T03 desktop reference libraries (FreeRDP 3.32.2, OpenSSL 3.5.9, the minimal profile) with `-Wall -Wextra`, ASan and UBSan, and the same `-Wl,--wrap` flags. This time that includes the main-thread code: `rdp_probe.c` and `rdp_view.c` ran as on the 3DS, behind host stand-ins for `<3ds.h>` (scripted buttons and Circle Pad, a 240 × 400 RGB565 framebuffer in memory, a scripted system keyboard), `diag`, `platform` and `net_tcp_connect()`. A driver played `main.c`'s part at 60 frames a second: it typed the user name and password, accepted the certificate, then pressed buttons in sequence. The server was Ubuntu's `freerdp-shadow-cli3` 3.32.1 with NLA through a WinPR SAM file, sharing an Xvfb display with a full-screen `xev` (which logs every input event it receives) and an `xclock`. The stand-ins and driver are not committed.

The 3DS cross-build (`scripts/freerdp-3ds-build.sh` in `devkitpro/devkitarm`) builds `3ds-rdp.3dsx` at **3,416,096 bytes** with patch 0003 (T07: 3,394,556); `.bss` grows by 82 KB (the cursor copy and its RGB565 and alpha planes, the input queue, the scaling tables). Its only warnings are the upstream deprecation notices. The wrap is in effect: ten call sites in the FreeRDP libraries call `__wrap_freerdp_image_copy*`.

| Case | Result |
| --- | --- |
| Desktop shown | The view took over the top screen as soon as the first update arrived. Compared with the viewport after idle, after cursor moves, after a snapshot and after **SELECT** to the status screen and back: **0 pixels differ outside the cursor** every time. The framebuffer, de-rotated, shows the Xvfb desktop with the clock and the arrow cursor |
| Pointer | After full-tilt and small Circle Pad moves the 3DS pointer and the X pointer (`xdotool getmouselocation`) were the same, **338,188**; after a drag, 270,188; pushed into the corner, 399,239 |
| Buttons | `xev`: button 1 twice (click and drag), button 3 once, at the pointer |
| Wheel | One notch up (button 4); **R** held for 40 frames gave four notches down (button 5): one, then repeats at 400, 500 and 600 ms |
| Keys | Up with repeats, Right, and Return from the typed text's new line, each with its release |
| Unicode text | "hi" arrived as Unicode key events; the shadow server logged `x11_shadow_input_unicode_keyboard_event: not implemented` for each, as expected from its source. Not verifiable further without a Windows host |
| Latency probes | 11 probes per session answered, 17–68 ms to screen on loopback |
| Larger desktop (first version, top-left crop) | Xvfb at 1024 × 768: the server reactivated at 1024 × 768 straight after activation; the client followed, presented the top-left 400 × 240 with 0 pixels wrong, and the pointer stopped at 399,239 |
| Fit to the screen | Xvfb at 1200 × 720, each of the five sizes asked for in turn; the server reactivated at 1200 × 720 every time and the client scaled it to 400 × 240. **Every pixel of `viewport.bmp` was within one RGB565 step of an independent box filter (Python) of `desktop.bmp`**, and the framebuffer matched the viewport outside the cursor. The 3DS pointer and the X pointer matched in desktop pixels (1018,566 after the moves, drawn at 339,188 on the screen), and pushed into the corner the pointer reached 1199,719 |
| Letterbox | Xvfb at 1024 × 768 (4:3): scaled to 320 × 240 at 40,0 with black bars; the box-filter check passed and all 19,200 border pixels were black; the pointer reached 1023,767 |
| Text when scaled | An `xterm` of 9-point text filling the desktop: at 800 × 480 (2×) the scaled viewport is readable line by line; at 1200 × 720 (3×) the layout and line lengths show but most characters do not |
| Codec patch | Patched and pinned FreeRDP built the same way and run in the same session: heap peak [above](#decoders-and-memory). The connection, decoding and every check above behaved the same |
| Cursor colours | FreeRDP's pointer decoder writes BGRA32 as bytes B, G, R, A; a red 32 bpp pointer pixel became RGB565 0xF800 in the view |
| Disconnect | **START**: `disconnected by user`, `ERRCONNECT_CONNECT_CANCELLED`; the server logged `ERRINFO_LOGOFF_BY_USER`. **A** closed the probe |
| 5 sessions in one process, ASan, UBSan, LeakSanitizer | All 5 passed every check above, at 400 × 240 and again scaled from 1200 × 720 with the patched FreeRDP; no errors, no leaks |
| Secrets in the logs | The password is in neither `diag.log` nor `rdp-wlog.log`; the typed text is in neither |

**This is not evidence for the hardware result.** FreeRDP's shadow server is not Windows: it sends only bitmap updates and no pointer shapes, ignores Unicode input, and the timings are a PC's. It shows that the presentation, the cursor, the input mapping, the queue and FreeRDP's input calls work together without memory errors.

## Hardware test procedure

The issue asks for text, scrolling and a moving window on an NLA-required host, with resource and latency figures in the logs.

1. Build with `scripts/freerdp-3ds-build.sh` (or download the `freerdp-3ds` CI artifact) and copy `3ds-rdp.3dsx` to `sdmc:/3ds/`.
2. Use the Windows host from T06 and T07, NLA required, nothing else changed. Record the edition and build (`winver`). Whether or not the user is signed in at the host does not matter: if they are, the RDP connection takes that session over.
3. Start the app. Check the header shows `cpu 804 MHz + L2`. Set the host with **X**, check `SELECT RDP probe  400x240`, press **SELECT**, enter the user name and password, accept the certificate.
4. **Desktop:** the desktop should replace the status screen when the first update arrives. Note whether the taskbar, icons and text are legible at 400 × 240.
5. **Pointer and clicks:** move the cursor over the taskbar with the Circle Pad (hover highlights should follow). Click the Start button with **A** (the menu opens) and again (it closes). Do this **five times** on the Start button: each click is a latency probe. Right-click the desktop with **B**: the context menu opens; close it with a left click elsewhere.
6. **Text:** click the Start button, press **X**, type `notepad` and a new line on the system keyboard, and confirm. Notepad should open. In Notepad press **X** and type two or three lines of text (use new lines). Check the text appears and is readable. Move the caret with the D-pad.
7. **Scrolling:** in Notepad type (or paste) enough lines to scroll, or open Settings. Scroll with **L**/**R**, single notches and held. Also drag the scroll bar with **A** held.
8. **Moving window:** drag Notepad by its title bar with **A** held and the Circle Pad, slowly and then quickly. Watch whether the window follows and whether the screen keeps up.
9. Press **Y** once with Notepad open. Press **SELECT** to look at the status screen, **SELECT** again to go back.
10. Press **START** to disconnect (`disconnected by user`), then **A** to close.
11. **Old-class approximation:** press **↑** (the header shows `cpu 268 MHz, no L2`) and repeat steps 3, 5 and 8 briefly. Press **↑** again to go back.
12. **Larger desktops:** connect at 800 × 480 (**→** twice) and at 1200 × 720 (**→** four times). Check the whole desktop fits the screen, note how readable text is, and repeat a click, some typing and a window drag at each. Optional: once from further away from the access point (degraded Wi-Fi).
13. Exit with **START** and copy `diag.log`, `rdp-wlog.log`, `desktop.bmp`, `viewport.bmp` and `pointer.bmp` from `sdmc:/3ds/3ds-rdp/`. Check that neither log has the password or the typed text. Record the results below, and a photo of the top screen if you can: the snapshots are the client's decoded output, not what the LCD shows.

## Hardware results

**Run 1** (New 3DS, 19 October 2026, the PR's first build; reported by the project owner, no logs posted). Host: the Windows 11 machine from T05–T07, NLA required.

- The desktop rendered correctly on the top screen and the client "operates as I would expect from an RDP client".
- All the button functions worked: pointer, left and right click, wheel, arrow keys and typed text.
- A desktop larger than 400 × 240 loaded off the screen: only its top-left corner was visible. Fixed by [fit to the screen](#larger-desktops-fit-to-the-screen).

**Run 2** (New 3DS, 19 October 2026, the fit-to-screen build; reported by the project owner, no logs posted). Same host. Larger desktops now fit the screen: "Works perfectly, and proves the project works!" On the strength of the two runs the owner judged **milestone A passed** ([decision record](decision-milestone-a.md)).

The table below is for a logged run, still to do, that records the figures. Make it with a `PROFILE=1` build to get `convert`.

### Cost of the profiling (T25)

Step 8 (dragging Notepad, slowly then quickly, for about 20 s) at 400 × 240, once with a default build and once with `PROFILE=1`, on the same console, CPU mode and host. Compare `rx` busy and the `paint` mean from `rdp profile` and `rdp time paint`; the difference is what the copy wraps and the cache trace cost.

| Build | Console, CPU mode | `rx` busy | `paint` mean (us) | `rdp present` mean (us) |
| --- | --- | --- | --- | --- |
| `PROFILE=1` (before T25) | | | | |
| Default (after T25) | | | | |

Not measured yet: no hardware run since T25.

| Item | Result |
| --- | --- |
| Console, CPU mode | |
| Windows edition and build | |
| Heap limit (log header) | |
| Desktop visible on the top screen | |
| Pointer, hover, left and right click | |
| Text: Notepad opened from Start, typed text visible | |
| Scrolling (wheel, scroll bar) | |
| Moving window (drag), slow and fast | |
| Update types (orders as well as bitmaps?) | |
| `rx` busy, `paint`, `convert`, `copy` (means, max) | |
| `present`, `flush` (means, max) | |
| Input-to-screen latency (Start button clicks) | |
| Peak heap; heap after the context is freed | |
| Same at 268 MHz | |
| Errors (`ERR`, refused or dropped input) | |
| Secrets in the logs | |

## Open items

- **A logged hardware run** for the figures in the table above (the [milestone A decision](decision-milestone-a.md) is made: pass), and the [before/after cost of the profiling](#cost-of-the-profiling-t25).
- **Dirty regions:** one bounding box per frame. Done in [T09](dirty-regions-3ds.md).
- **Zoom and pan:** larger desktops are only shown scaled to fit; reading small text at 2.5× and 3× needs a 1:1 zoom that pans with the pointer (T10).
- **Keyboard:** the arrows, Enter and Unicode text are the only keys; no modifiers, shortcuts, function keys or Backspace on the host yet (T10–T12). Typing mistakes can only be fixed in the system keyboard before confirming.
- **Second core:** decoding and presentation share core 0. Moving the connection thread to core 2 on a New 3DS is the first experiment if `rx` busy is high.
- **Poll slice:** a queued event waits up to 10 ms for the connection thread's socket poll to end. Smaller slices cost more SOC calls; tune from the `queue->sent` figures.
- **HOME Menu and sleep:** returning from the HOME Menu does not force a full redraw yet, and closing the lid during a session is untested. T09 redraws on return; the lid is in its [procedure](dirty-regions-3ds.md#hardware-test-procedure).
