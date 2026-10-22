# Classic graphics on 3DS (T07)

**Status:** After NLA and activation ([T06](nla-3ds.md)) the client now advertises classic graphics only: bitmap updates, seven drawing orders the software GDI paints without caches, and pointer shapes up to 96 × 96. It asks the host for a **400 × 240** desktop by default (other sizes can be chosen), follows any size the host chooses instead, paints every update into a bounded RGB565 surface, copies the top-left 400 × 240 into a fixed viewport buffer, and records the negotiated size, colour depth, update types, timings and buffer-error counts. **B** disconnects; **Y** writes the surface, the viewport and the current pointer to the SD card as BMP files. On Linux the unchanged backend was run against a FreeRDP NLA server on loopback ([below](#desktop-loopback-check)). **On a New 3DS, an NLA-required Windows 11 host accepted 400 × 240 at 16 bpp, sent classic bitmap updates and a pointer shape, and the client decoded them with no buffer errors; `desktop.bmp` shows the Windows desktop** ([hardware results](#hardware-results)). A second connection, with Task Manager redrawing in the session, gave the same result with three times as many updates. Repeated sessions within one app run were not done: the project owner left them for later while this is a proof of concept. Nothing is drawn on the 3DS screen yet: that is T08 ([desktop-3ds.md](desktop-3ds.md)).
**Date:** 19 October 2026
**Issue:** [T07](https://github.com/soup-bowl/3ds-rdp/issues/7)
**Scope:** Licensing, capability exchange and activation (FreeRDP's, unchanged since T06), the graphics capabilities the client advertises, the desktop size, the first desktop update into a bounded surface, pointer shapes, and what is recorded about them. Showing the surface on the top screen and input are [T08](https://github.com/soup-bowl/3ds-rdp/issues/8); dirty-region presentation and caches are T09; pan and zoom are T10.

## What changed from T06

| Area | T06 | T07 |
| --- | --- | --- |
| Desktop size asked for | 800 × 480 | **400 × 240** by default; 640 × 480, 800 × 480, 800 × 600 or 1024 × 768 with the D-pad |
| Drawing orders | FreeRDP's defaults | The [seven orders](#advertised-capabilities) the GDI paints, set explicitly (today the same list) |
| Surface commands | Advertised (FreeRDP default: SetSurfaceBits, StreamSurfaceBits, frame markers) | **None**: `SurfaceCommandsSupported` 0, so the host can only send classic updates |
| Pointer | FreeRDP defaults: 128-entry caches, large pointers up to 384 × 384, no shape handling | 25-entry caches, no large pointers (96 × 96 at most), each shape decoded into one 36 KiB buffer |
| Surface | `gdi_init()`, nothing read | Each update's painted rectangles are clipped to the surface and copied into a fixed 400 × 240 viewport |
| Size change after activation | Not handled | The surface follows (`gdi_resize()`), the viewport keeps its size |
| Recorded | Session only | Negotiated size and depth, classic or not, updates, bitmap updates, orders, pointer shapes, first-update time, out-of-surface rectangles, every FreeRDP update counter, snapshots |

Licensing, capability exchange and activation are FreeRDP's own code and did not change: T06 already went through licensing and reached `CONNECTION_STATE_ACTIVE` against Windows three times, with nothing to configure in the client. What T07 changes is what the client says in the capability exchange, and what it does with the updates that follow.

## Advertised capabilities

`rdp_graphics_settings()` in [`source/rdp/rdp_graphics.c`](../source/rdp/rdp_graphics.c) sets these before connecting. They are logged as two `rdp gfx: ask …` lines.

| Capability | Value | Why |
| --- | --- | --- |
| Desktop size | The probe's choice, 400 × 240 first | The top screen. The host may answer with another size |
| Colour depth | 16 bpp | The host may answer with another depth; the GDI converts to RGB565 either way |
| Graphics pipeline, RemoteFX, NSCodec, H.264, AVC444 | Off | As since T05 |
| Surface commands (`SurfaceCommandsSupported`) | 0 | FreeRDP's default advertises SetSurfaceBits and StreamSurfaceBits, so a host may send surface bits instead of bitmap updates. The client still agrees to the host's frame markers when offered, which carry no pixels |
| Drawing orders | DstBlt, PatBlt, ScrBlt, OpaqueRect, MultiOpaqueRect, LineTo, Polyline | Painted by FreeRDP's GDI with no cache. FreeRDP rejects any other primary order, so this is also what the client can receive |
| Bitmap cache (MemBlt, Mem3Blt), glyph cache, offscreen cache, persistent cache | Off | Text and images come as bitmap updates instead. T09 adds caches only where traces show they pay off |
| Brush cache | FreeRDP default (`BRUSH_COLOR_FULL`) | PatBlt brushes; small |
| Pointer | 25 + 25 cache entries, no large pointer capability | Every shape fits the 96 × 96 decode buffer |
| Unannounced orders (`AllowUnanouncedOrdersFromServer`) | Off (FreeRDP's default, set explicitly) | An order the client did not advertise fails the update instead of being painted |
| Desktop resize | On | A host that changes the size on reactivation is followed |

### Capabilities the host must not raise

FreeRDP 3.32.2 reads the host's Demand Active into a separate settings object and then copies some values into the client's own settings. For the large pointer capability it **replaces** the client's flags with the host's (`rdp_apply_large_pointer_capability_set()`), so a client that asked for no large pointers would still send the large pointer capability set with 96 × 96 and 384 × 384 in its Confirm Active. The loopback check showed this (`FreeRDP_LargePointerFlag 0x3 taken from the host`). A 384 × 384 shape is 576 KiB, and the pointer cache holds 25 of them.

FreeRDP raises its `StateChanged` event synchronously when it enters `CONNECTION_STATE_CAPABILITIES_EXCHANGE_CONFIRM_ACTIVE`, after it has read the Demand Active and before it writes the Confirm Active. The client uses that point (`rdp_graphics_confirm_active()`) to set the client-only values back: no large pointers, no surface commands, no glyph, offscreen or bitmap caches. Anything it has to set back is logged. This runs again on every reactivation. It is an upstream bug worth reporting; a one-line patch (`&=` instead of `=`) would fix it at the source.

After activation the client logs what was negotiated (`rdp gfx: negotiated …`): the size and depth from the host's Demand Active, the GDI surface size, whether the session is **classic** (no SetSurfaceBits or StreamSurfaceBits agreed and no graphics pipeline), the surface command flags, the pointer cache sizes and fast-path output.

## Desktop size

The host decides the size in its Demand Active PDU; FreeRDP stores it before `PostConnect`, so the GDI surface is created at the negotiated size and the screen shows `gfx <negotiated> … asked <requested>`. A host that answers with a larger size than asked is not a failure: the surface takes the host's size and the 400 × 240 viewport stays its top-left. A host that refuses the size outright would end the connection in `session`; then step up with the D-pad and try again, and record the smallest size that works ([procedure](#hardware-test-procedure)).

The surface is `width × height × 2` bytes: 187.5 KiB at 400 × 240, 750 KiB at 800 × 480, 1.5 MiB at 1024 × 768. The upper bound is 2048 × 2048 (8 MiB), checked in `rdp_start()`; the probe offers 1024 × 768 at most.

## Bounded surface and viewport

FreeRDP's software GDI decodes bitmap updates (interleaved RLE at 16 bpp, planar at 32 bpp) and paints orders into its RGB565 surface, and lists the rectangles it touched. At the end of each update (`EndPaint`), `rdp_end_paint()`:

1. clips each rectangle to the surface, and counts any that reached outside it (a correct update never produces one; the count is shown as `ERR` and logged);
2. copies the part inside the top-left 400 × 240 into `s_viewport`, a fixed 187.5 KiB RGB565 buffer in `.bss`, the same pixel layout as the 3DS framebuffer (red in the high bits);
3. counts the update, and records the time of the first one after activation.

Nothing else is allocated per update. The viewport is what T08 will present on the top screen; T10 adds pan and zoom over the surface. If the host resizes the desktop after activation (`DesktopResize`), the GDI surface is reallocated at the new size, the viewport is cleared and keeps 400 × 240, and the resize is counted and logged.

## Pointer shapes

The client registers a pointer class with FreeRDP. FreeRDP keeps each shape's masks in its pointer cache; when the host sets a shape (new, colour, large or cached), `rdp_pointer_set()` decodes it with `freerdp_image_copy_from_pointer_data()` into one 96 × 96 BGRA32 buffer (36 KiB). A shape that is larger or does not decode is counted and logged, and the session goes on with the previous shape. A hidden pointer or the system default clears it. The first shape's size, depth and hotspot are logged. Drawing the cursor is T08/T09.

## Update types

FreeRDP counts every update PDU and order it parses. The client looks these counters up by name (`rdp_stats_name_for_index()`, a public API since FreeRDP 3.27) and shows four of them live: updates painted, bitmap updates, primary orders and pointer shapes. When the session ends it logs every counter that is not zero as `rdp updates <name>: <count>`, which is the full record of what the host sent, and a summary:

```
rdp gfx: 400x240 16 bpp classic; 57 updates (57 in viewport), first 23 ms after activation
rdp gfx: 57 bitmap updates, 0 orders, 0 cache orders, 0 surface bits, 0 resizes
rdp gfx: 57 rects, 0 outside the surface; 0 pointer shapes, 0 not decoded
```

`surface bits` should stay 0 with classic graphics. Nothing in the client turns a parse or decode failure into a silent success: FreeRDP ends the session with an error, which the probe shows in `result` and logs, so "without buffer errors" means the session ended by **B** with 0 rectangles outside the surface and 0 surface bits.

## Snapshots

Snapshots are a diagnostic, not a feature ([T20](https://github.com/soup-bowl/3ds-rdp/issues/47)). With **Logging** on (Settings tab), **Y** on the status screen asks the connection thread to write, between two updates:

| File (`sdmc:/3ds/3ds-rdp/`) | Content |
| --- | --- |
| `desktop.bmp` | The whole surface at the negotiated size, 16 bpp RGB565 BMP (`BI_BITFIELDS`) |
| `viewport.bmp` | The 400 × 240 viewport buffer, same format |
| `pointer.bmp` | The current pointer shape over mid grey, 24 bpp; only if a shape is set (otherwise an older one is deleted) |

**They hold whatever the remote screen showed, unencrypted:** an open email, a document, a password manager. Anyone who reads the SD card can see them. So nothing is written unasked:

- **No snapshot at session end.** Builds before T20 wrote the set whenever a session that had received an update ended, whatever Logging said; that also held session end up by the time of the write (0.9 s at 1200 × 720).
- **Logging off:** **Y** on the status screen does nothing and its hint is not shown.
- **Logging on:** the status line says `saved desktop.bmp to the SD card` (or `snapshot FAILED (SD card?)`), and `diag.log` has a `snapshot` stage line with its time.
- **Cleanup:** every start of the app, and turning Logging off, deletes `desktop.bmp`, `viewport.bmp` and `pointer.bmp`, including ones left by earlier builds; the log says which (`snapshots deleted at start: …`). Copy them off before starting the app again.

The files are overwritten each time. The writes go through one 64 KiB stdio buffer: with newlib's default 1 KiB buffer a snapshot of two 400 × 240 files took about 3.7 s on a New 3DS ([run 1](#hardware-results)), all of it blocking the session. They are the client's own decoded RDP output, not a screenshot taken on the host, so they are the evidence T07 asks for. They contain whatever was on the remote desktop, so treat them like the screen itself.

## Screen and controls

Before **SELECT**, **←**/**→** on the D-pad step through the desktop sizes; the harness shows the current one next to `SELECT RDP probe`. It is kept until the app exits.

During a session the probe screen shows, in addition to the T06 lines:

| Line | Content |
| --- | --- |
| `gfx` | Negotiated size and depth, `classic` or `NOT classic`, and the size asked for (replaces `state` once the host has sent its Demand Active) |
| `result` | `ACTIVE in <connect> ms, 1st update +<ms>`, or `no update yet` |
| `upd` | Updates painted, bitmap updates, primary orders, pointer shapes; `ERR` if any rectangle fell outside the surface, any surface bits arrived or a pointer shape was not decoded |
| note | The last snapshot's result |
| footer | `B disconnect   Y snapshot` (**Y** only with Logging on, T20) |

The summary in `diag.log` adds the asked and negotiated size, the viewport, the first-update time after activation and from the start (without user waits), and the buffer-error counts.

## Desktop loopback check

As in [T06](nla-3ds.md#desktop-loopback-check), `source/rdp/rdp_client.c` and `rdp_graphics.c` were compiled **unchanged** for Linux against the T03 desktop reference libraries (FreeRDP 3.32.2, OpenSSL 3.5.9, the minimal profile), with `-Wall -Wextra`, ASan and UBSan, plus host stand-ins for `<3ds.h>`, `diag` and `net_tcp_connect()` and a driver that plays the probe's part (accepts the certificate, asks for a snapshot halfway, disconnects after a few seconds). The server was Ubuntu's `freerdp-shadow-cli3` 3.32.1 with NLA through a WinPR SAM file, sharing an Xvfb 1024 × 768 display running `xclock` and `xterm` with `top`. The stand-ins are not committed. The 3DS cross-build (`scripts/freerdp-3ds-build.sh` in the `devkitpro/devkitarm` image) builds the same source at **3,394,556 bytes** for `3ds-rdp.3dsx` (T06: 3,382,776); `.bss` grows by 295,744 bytes, almost all of it the 187.5 KiB viewport, the 36 KiB pointer buffer and the 64 KiB snapshot buffer. Its only warnings are the upstream deprecation notices from T05. A plain `make` still builds without FreeRDP (219,012 bytes).

| Case | Result |
| --- | --- |
| Ask 400 × 240 | NLA (`HYBRID`), then the shadow server's Demand Active **accepted 400 × 240**: `negotiated 400x240 16 bpp, GDI RGB565 187 KiB, classic updates`, surface commands 0x0. Straight after activation it deactivated and reactivated the session at its own screen size: `desktop resized to 1024x768`, GDI reallocated, codecs reset, viewport kept at 400 × 240 |
| Capabilities | `FreeRDP_LargePointerFlag 0x3 taken from the host, set back to 0x0` before the Confirm Active; afterwards `large pointers 0x0`, pointer caches 25/25 |
| First update | 27–38 ms after activation in most runs (97 and 117 ms in two of the repeated runs); connect about 57 ms. 192 rectangles (64 × 64 tiles) covering the whole 1024 × 768 surface, including the viewport |
| Update types | Only bitmap updates: 64 in 4 s, about 12,000 rectangles, **0 outside the surface, 0 surface bits**, 0 orders (the shadow server never sends orders), one resize. `rdp updates` also listed `BEGIN_PAINT`, `END_PAINT` and `RESIZE` |
| Snapshots | `desktop.bmp` (1024 × 768, 1,572,930 bytes) and `viewport.bmp` (400 × 240, 192,066 bytes) on request and at the end, 1–10 ms each on Linux. Both show the Xvfb desktop correctly: clock face, `top` output with readable text, the 400 × 240 crop in `viewport.bmp` |
| Pointer from the server | The shadow server only sent `POINTER_DEFAULT` and `POINTER_POSITION` (counted), never a shape, while the X cursor moved over the clock and the xterm |
| Pointer shapes, direct | A host test drove the pointer callbacks with FreeRDP's own decoder: 32 × 32 at 32 bpp and 1 bpp and 96 × 96 at 32 bpp decoded; 128 × 128 and 0 × 0 were counted as errors and ignored, the session carrying on with the previous shape; `pointer.bmp` (96 × 96, 24 bpp) written; `SetNull` cleared the shape. ASan and UBSan clean |
| Asked 640 × 480 | Negotiated 640 × 480 (600 KiB surface), then resized to 1024 × 768 as above |
| Server killed mid-session | `ERRCONNECT_CONNECT_TRANSPORT_FAILED` in `session`; the end-of-session snapshot was still written from the last frame |
| 5 sessions in one process, ASan, UBSan, LeakSanitizer | All 5 connected, painted and ended with **B**; no errors, no leaks |
| 20 sessions, no sanitizer | glibc heap growth falls from about 13 KB per session at first to 0–2 KB from round 11 (main arena only, as in T06) |
| Secrets in the logs | The test password appears in neither `diag.log` nor `rdp-wlog.log` |

FreeRDP's shadow server is not Windows: it sends only bitmap updates, at its own desktop size, and never a pointer shape. **This is not evidence for T07's hardware result.** It shows that the classic path, the resize, the viewport copy, the counters, the snapshots and the pointer decoder work with FreeRDP's code, without buffer errors under ASan.

## Hardware test procedure

1. Build with `scripts/freerdp-3ds-build.sh` (or download the `freerdp-3ds` CI artifact) and copy `3ds-rdp.3dsx` to `sdmc:/3ds/`.
2. Use the stock Windows host from T06, with NLA required and no other Remote Desktop setting changed. Record the edition and build (`winver`). The client sends no input until T08, and the host's own mouse and keyboard do not reach the RDP session (the console shows the lock screen while it is connected). So updates during the session can only come from something that changes by itself. Before connecting, sign in at the host as the same user and leave something like that open: Task Manager on the **Performance** tab (its graphs redraw every second) or a page with a running clock. A Windows client hands that session over to the RDP connection, so it stays running.
3. Set the host with **X**. Check that the harness shows `SELECT RDP probe  400x240`. Press **SELECT**, enter the user name and password, accept the certificate.
4. Expected: `session` with `result ACTIVE in … ms, 1st update +… ms`, `gfx 400x240 16bpp classic, asked 400x240` (or the size and depth the host chose), and the `upd` counts rising as the open window redraws. With Logging on, press **Y** and wait for `saved desktop.bmp to the SD card`. Press **B** after about 30 s, then **A** to close.
5. If the host does not accept 400 × 240 (the connection fails in `session`, or `gfx` shows a different size), press **→** to step up and repeat step 3 for each size until one works. Record each result.
6. Repeat step 3 at 400 × 240 (or the smallest working size) four more times, ending each with **B**. Then once at 800 × 480, to compare memory and timings.
7. Exit with **START** and copy `diag.log`, `rdp-wlog.log`, `desktop.bmp`, `viewport.bmp` and `pointer.bmp` from `sdmc:/3ds/3ds-rdp/`. Check that the BMPs show the real Windows desktop, and that the password is in neither log. Record the results below.

## Hardware results

**Run 1** (New 3DS, 19 October 2026, the PR's CI build, `.3dsx` 3,395,328 bytes; log in [the PR](https://github.com/soup-bowl/3ds-rdp/pull/24#issuecomment-6276811271)). Host: the Windows 11 machine from T05 and T06 (192.168.1.15, certificate CN `DESKTOP-79P3JDR`), local account, NLA required. One session at 400 × 240, two snapshots on request with **Y**, ended with **B** after 49 s.

| Item | Result |
| --- | --- |
| Console | New 3DS |
| Windows edition and build | Windows 11; edition and build not recorded |
| Negotiated security | `HYBRID (CredSSP)` (0x2), NTLMv2 through SPNEGO |
| 400 × 240 accepted? Negotiated size and depth | **Yes: 400 × 240 at 16 bpp**, no resize during the session. FreeRDP's GDI logged the remote format as `PIXEL_FORMAT_RGB16` |
| Smallest working size | 400 × 240, the size asked for; no fallback needed |
| Graphics path | **Classic**: surface command flags 0x0, no graphics pipeline. Windows offered large pointers (0x3); the client set that back to 0 before the Confirm Active |
| Update types | `RDP_STATS_BITMAP_UPDATE` 11, `BEGIN_PAINT`/`END_PAINT` 11, `POINTER_SYSTEM` 1, `POINTER_DEFAULT` 1, `POINTER_NEW` 1. No drawing orders, no cache orders, no surface bits, no resizes |
| Connect / first update | Connected in 1,868 ms without user waits. First update **2,696 ms after activation** (4,564 ms from the start without user waits): 28 rectangles covering the whole 400 × 240 desktop and the viewport. Windows logged the user on (Logon Info V2) during that time |
| Updates, buffer errors | 11 updates, 128 rectangles, all in the viewport. **0 rectangles outside the surface, 0 surface bits, 0 pointer shapes not decoded**; the session ended by **B** (`ERRCONNECT_CONNECT_CANCELLED`, a clean disconnect) |
| Pointer shapes | 1 shape: 32 × 32 at 32 bpp, hotspot 0,0, decoded; `pointer.bmp` written |
| Peak heap | **14,609K** (sampled). T06 peaked at 20,315K at 800 × 480: the codec buffers FreeRDP sizes for the desktop shrink with it. 14,475K once the session was active |
| Heap after disconnect / context free | 8,345K after disconnect, **1,290K after the context was freed**, the same as every T06 attempt (start 1,043K) |
| Snapshots | Written three times (two on request, one at session end), **3.7 s each**. `desktop.bmp` shows the Windows 11 desktop at 400 × 240 (checked by the project owner). The write time is fixed in this change ([above](#snapshots)) but not yet re-measured |
| Repeat and reconnect | One session in this run; see run 2 |
| Secrets in the logs | Only the user name (`casey`) |

`rdp-wlog.log` had the same lines as T06 (legacy provider, `SO_KEEPALIVE`, the certificate banners) and nothing from the graphics path. Windows sent only bitmap updates: with no bitmap or glyph cache offered, it drew text and the desktop as bitmaps and used no drawing orders at all on an idle desktop.

**What this shows:** an unchanged NLA-required Windows 11 host accepts the 3DS top-screen size, negotiates the classic path at 16 bpp, and sends a real desktop update over RDP that the client decodes into its bounded surface and viewport without buffer errors, within about 14.6 MB of heap.

**Run 2** (New 3DS, 19 October 2026, the same build: `.3dsx` 3,395,328 bytes, so **without** the 64 KiB snapshot buffer; log in [the PR](https://github.com/soup-bowl/3ds-rdp/pull/24#issuecomment-6277153498)). Same host and account, a fresh app run. Task Manager was left open in the user's session before connecting, so something redrew during the session. One session at 400 × 240, two snapshots on request, ended with **B** after 23 s.

| Item | Result |
| --- | --- |
| Negotiation | As run 1: `HYBRID (CredSSP)`, 400 × 240 at 16 bpp, classic, surface command flags 0x0; Windows' large pointer flags (0x3) set back to 0 |
| Connect / first update | Connected in 1,688 ms without user waits; first update 2,226 ms after activation (3,914 ms from the start without user waits), again 28 rectangles over the whole desktop |
| Updates | **36 bitmap updates** in 23 s (run 1: 11 in 49 s), 352 rectangles, all in the viewport. Still no drawing orders, cache orders or surface bits: Windows redrew Task Manager with bitmap updates |
| Buffer errors | **0** rectangles outside the surface, 0 surface bits, 0 pointer shapes not decoded |
| Pointer shapes | 1 shape, 32 × 32 at 32 bpp, decoded. The first snapshot came before it, so it had no `pointer.bmp` |
| Peak heap; context freed | 14,586K peak; **1,290K after the context was freed**, the same as run 1 and every T06 attempt |
| Snapshots | 3.5–3.8 s each, as in run 1: this build predates the buffer. `desktop.bmp` shows Windows 11 with Task Manager open, laid out for 400 × 240 (checked by the project owner) |
| Clean disconnect | `disconnected by user`, `ERRCONNECT_CONNECT_CANCELLED` |

The two runs give the same negotiation, the same first-update shape, the same heap peak within 25K and the same heap after the context is freed.

At 400 × 240 Windows lays the desktop out for that size, so the taskbar and a Task Manager window take most of it and little else fits. That is the trade-off R1 expects: a larger workspace with fit, pan and zoom is T10, and the D-pad sizes already let a host be asked for 800 × 480 or more.

**Still to record:** repeated sessions within one app run; the snapshot time with the 64 KiB buffer; the Windows edition and build; drawing orders, which an idle or self-redrawing Windows 11 desktop did not use (window moves, scrolling and typing need input, which is T08).

## Open items

- **Repeated sessions in one app run** on hardware ([above](#hardware-results)), deferred by the project owner. Two connections in separate app runs behaved the same.
- **Snapshot time** with the 64 KiB buffer: 0.88–0.91 s at 1200 × 720 on a New 2DS XL at 268 MHz ([T14 run 2](compatibility-3ds.md#run-2)), against 3.5–3.8 s at 400 × 240 before it.
- **Old 3DS budget:** 400 × 240 keeps the surface at 187.5 KiB, but the codec contexts FreeRDP allocates for the desktop size (planar is about 6.7 MB at 800 × 480, [T05](freerdp-3ds.md#hardware-results)) and the bulk compression contexts dominate the heap. The deferred memory pass still applies.
- **Text** arrives as bitmap updates while the glyph cache is off. T09 decides from traces whether glyph or bitmap caches are worth their memory.
- **Planar**: Windows answered 16 bpp, so its bitmap updates are interleaved RLE and the planar decoder ([T05](freerdp-3ds.md#hardware-results)) is unused while the client asks for 16 bpp. The memory pass can drop it.
- **Large pointer flags**: report the FreeRDP bug [above](#capabilities-the-host-must-not-raise) upstream; the client's workaround can go once a fixed release is pinned.
- **Viewport origin** is fixed at the top-left until T10 adds pan and zoom.
