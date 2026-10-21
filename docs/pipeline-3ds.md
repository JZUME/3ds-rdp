# GNOME Remote Desktop through the graphics pipeline (T18)

**Status:** **Works on hardware in Remote Login mode**: a New 2DS XL connected to GNOME Remote Desktop, went through GNOME's two redirections over RDSTLS, and showed and controlled the session through RemoteFX progressive, with no update failing to decode; the project owner found it usable ([hardware results](#hardware-results)). Windows was unchanged in the same build. Also checked on Linux against a FreeRDP server patched to behave like GNOME ([loopback check](#desktop-loopback-check)). **Not yet covered:** Desktop Sharing mode, the GNOME version and encoder, and an Old console.
**Milestone:** C, optional follow-on. Depends on T14; T16 decided AVC420 ([defer](#codecs)).

GNOME Remote Desktop used to end every connection from this client right after NLA. It now connects on a New 3DS or New 2DS XL, in Desktop Sharing and in Remote Login mode, through the RDP graphics pipeline. An Old 3DS or Old 2DS says why it cannot, in plain words. Windows hosts are unchanged: every connection still starts with classic graphics, and only a host that refuses them gets anything else.

## Why GNOME refused the client

GNOME checks the client's capabilities before it sends its Demand Active (`rdp_peer_capabilities` in `src/grd-session-rdp.c`). It closes the connection unless the client:

- advertises the graphics pipeline (`RNS_UD_CS_SUPPORT_DYNVC_GFX_PROTOCOL` in the client core data),
- supports 32 bpp,
- supports desktop resizing (the client already does),
- and has joined the `drdynvc` static channel.

The classic client did none of the first, second and fourth. GNOME then closes the peer, and FreeRDP's server side sends a **Deactivate All** before disconnecting. The client was still waiting for the first Demand Active, so FreeRDP failed with "expected PDU_TYPE_DEMAND_ACTIVE, got PDU_TYPE_DEACTIVATE_ALL", reported `ERRCONNECT_CONNECT_TRANSPORT_FAILED`, and even tried once more by itself with the same capabilities. The screen said "Connection failed".

After activation GNOME also requires a pointer cache and fast-path output. The client has both.

## How a connection goes now

1. **Every connection starts classic**, as before: 16 bpp, bitmap updates and orders, no channels. Windows accepts that, so nothing changes there.
2. **A refusal is recognised on every model.** [Patch 0004](freerdp-3ds.md#upstream-deviations) makes FreeRDP report a Deactivate All before the first Demand Active as `ERRINFO_SERVER_DENIED_CONNECTION`, without error info from the host. A host that denies a connection for another reason says so in an Error Info PDU, so the two cannot be confused. FreeRDP's own pointless second attempt no longer happens.
3. **On a New 3DS or New 2DS XL** (`APT_CheckNew3DS`), the client connects again straight away with the graphics pipeline, in a fresh FreeRDP context with the same credentials. Nothing is asked again: FreeRDP still holds the user name and password from the first attempt, and the certificate accepted or saved a moment ago is found again without a prompt. The screen's stage list starts again from `setup`; `state` shows `classic refused: pipeline`.
4. **On an Old 3DS or Old 2DS**, the connection ends with **"Host needs a New 3DS"** and the hint "This host requires the graphics pipeline, which needs a New 3DS." It never shows "Connection failed" and never falls back to something that only half works.
5. If a host refuses the pipeline too, the connection ends with **"Host refused the client's capabilities"**.
6. A host that refused classic graphics is remembered until the app exits: the next connection to the same host and port offers the pipeline at once, without the classic attempt.

### 804 MHz and the L2 cache

The pipeline runs only on New consoles, and it switches on **804 MHz and the L2 cache** for the session as soon as the connection offers it, whatever the Settings tab says. When the connection's screen closes (**B**, or **A** to connect again), the CPU goes back to the Settings tab's choice. The log says `rdp: cpu 804 MHz + L2 for the graphics pipeline` and `rdp: cpu back to …`.

## What the pipeline path offers

On top of the classic settings ([graphics-3ds.md](graphics-3ds.md#advertised-capabilities)), which stay as they are:

| Setting | Value | Why |
| --- | --- | --- |
| `SupportGraphicsPipeline` | on | Sets the early capability flag; FreeRDP's client then loads `rdpgfx` inside `drdynvc` |
| `SupportDynamicChannels` | on (off when classic) | Joins `drdynvc`, which GNOME checks for |
| `ColorDepth` | 32 (16 when classic) | GNOME requires it; the pipeline's surfaces are 32 bpp anyway |
| `GfxH264`, `GfxAVC444` | off | AVC is not offered: every capability set says AVC disabled (T16 deferred it) |
| `GfxSmallCache` | on | The host's surface cache is the small one (4,096 entries rather than 25,600) |
| `GfxThinClient` | off | FreeRDP's default |
| `SynchronousDynamicChannels` | on | `drdynvc` messages are handled on the connection thread inside `freerdp_check_event_handles()`, like every classic update, instead of on a thread of its own. Everything that touches the surface stays on one thread. |
| `ThreadingFlags` | `THREADING_FLAGS_DISABLE_THREADS` | No decoder thread pools (RemoteFX and progressive would otherwise start them). The New 3DS's second application core is not used. |

The build turns on exactly two channels, `drdynvc` and `rdpgfx`, client side only, and turns every other channel off by name ([`cmake/freerdp-minimal.cmake`](../cmake/freerdp-minimal.cmake)). A classic connection loads neither.

### Into the existing view

FreeRDP's GDI already implements the pipeline (`libfreerdp/gdi/gfx.c`). When the host opens `rdpgfx`, the client hands it to `gdi_graphics_pipeline_init()` (`source/rdp/rdp_pipeline.c`). The pipeline's surfaces are 32 bpp buffers; at each End Frame FreeRDP copies the changed parts of every mapped surface into the GDI's RGB565 surface, between BeginPaint and EndPaint, exactly where a classic update would have painted. From there the existing path takes over unchanged: the invalid rectangles go into the viewport through `rdp_layout`'s scaler, the dirty regions say which tiles changed, and zoom, pan, snapshots and the pointer all work as before. A Reset Graphics resizes the GDI surface through the same `DesktopResize` callback as a classic reactivation.

## Codecs

GNOME chooses RemoteFX progressive, AVC420 or AVC444v2 for each frame. Since the client says AVC is disabled, GNOME uses **RemoteFX progressive**, which FreeRDP decodes in software.

| Codec | Decoded | Set up | Notes |
| --- | --- | --- | --- |
| RemoteFX progressive (v1 and v2) | Yes | When the channel opens | What GNOME sends without AVC. Required. |
| RemoteFX (CAVIDEO) | Yes | When the channel opens | Small |
| Planar | Yes | At its first command | About 17 bytes per desktop pixel, so not set up until a host uses it |
| ClearCodec | Yes | At its first command | Windows uses it heavily; GNOME does not use it |
| Uncompressed, alpha | Yes | Nothing to set up | |
| Solid fill, surface to surface, cache to surface | Yes | | Counted in the log |
| AVC420, AVC444 | **No** | Never | [T16](https://github.com/soup-bowl/3ds-rdp/issues/16) **deferred** MVD decoding (late and partly wrong pictures, and a console crash at 1200 × 720), so the issue's "#16 defers" branch applies: AVC stays disabled in every capability set and hosts fall back to RemoteFX progressive. The build has no H.264 decoder at all (`WITH_GFX_H264` is off), so a host that sent AVC anyway would get its commands refused, counted under `avc`. |

## Memory

FreeRDP sets up decoders generously, and on a 3DS that matters. Measured in the [loopback check](#desktop-loopback-check) at the host's 1024 × 768 desktop (x86-64; the buffers are the same size on the 3DS, the bookkeeping smaller):

| Item | As FreeRDP does it | What the client keeps |
| --- | --- | --- |
| Bitmap update decoders, set up at connect for the whole desktop | 12,303K more than needed: planar for 32 bpp bitmaps, unused under the pipeline | Interleaved only. Planar comes back with the first 32 bpp bitmap update, if a host ever sends one |
| Pipeline decoders, set up when `rdpgfx` opens | 19,375K (planar 13,824K, progressive 3,598K, ClearCodec 1,919K) | 3,602K: progressive and RemoteFX. Planar and ClearCodec are set up at their first command |
| Pipeline surface | 3,084K (32 bpp, rows padded to 16 bytes) | The same |
| Progressive tiles | 14,344K for 192 tiles (about 75K each: the pixels, plus FreeRDP's sign and coefficient buffers for progressive refinement) | The same: kept for each 64 × 64 tile the host has sent |
| **Peak heap of the session** | **71,469K** | **36,334K** |

Tiles and surface grow with the desktop. Estimated from the measured per-tile and per-pixel figures; on the 3DS at 1200 × 720 the tiles took **14,765K** and the surface **3,386K** ([hardware results](#hardware-results)), a little under the estimate:

| Desktop | Tiles | Tiles' memory | Surface |
| --- | ---: | ---: | ---: |
| 400 × 240 | 28 | about 2.1 MB | 0.4 MB |
| 800 × 480 | 104 | about 7.8 MB | 1.5 MB |
| 1200 × 720 | 228 | about 17 MB | 3.3 MB |

A New console's application heap is about 90 MB ([T14](compatibility-3ds.md#matrix-consoles)), so even 1200 × 720 leaves room. The host chooses the desktop size: GNOME's Desktop Sharing mirrors the host's monitor whatever the client asks for, so the session follows the host's resolution, scaled down to fit the top screen.

Every session's log records these figures as measured on the console ([below](#what-the-log-records)).

## Binary size

The 3DS cross-build (`scripts/freerdp-3ds-build.sh` in `devkitpro/devkitarm`) builds `3ds-rdp.3dsx` at **3,584,508 bytes**, against 3,459,780 before this change (+124,728 bytes, +3.6 %): the two channels, the pipeline half of FreeRDP's GDI, the RemoteFX, progressive and ClearCodec decoders that `--gc-sections` used to drop, and `rdp_pipeline.c`.

## GNOME Remote Login

In Remote Login mode the first connection goes to GNOME's system daemon, which shows the GDM login screen through the pipeline. After a graphical login the daemon sends a **Server Redirection** (routing token, user name, a one-time password, a redirection GUID and its certificate). FreeRDP reconnects inside the session with **RDSTLS**, using those credentials ([audit](freerdp-audit.md#authentication-coverage)); GNOME hands the connection over to the user's session.

What the client needs for that, and has:

- The reconnect goes through the same TCP and certificate callbacks. GNOME's user session uses the system daemon's own certificate, so the certificate accepted or saved for the first connection matches and there is no prompt. If one is ever asked for during a session, the desktop gives way to the prompt.
- FreeRDP does not ask the client for credentials: the redirection supplies them.
- The pipeline channel closes and opens again with the new connection; the client sets the decoders up again each time (`rdp pipe: opened 2 time(s)`).
- FreeRDP also sets its bitmap update decoders up again for each new connection, about 19 MB at 1200 × 720, and the client frees them again once the new connection is active. The first hardware run showed the session's heap about 16 MB higher after each redirection; this fixes it (in the loopback check the pipeline now opens at 18,592K after the redirection, against 18,585K the first time).
- The client already offers the pipeline, so GNOME's user session accepts its capabilities.
- The log says `rdp: connected again inside the session (server redirection), security 0x00000004 RDSTLS (redirection)`.

## What the log records

On top of the [T14 lines](compatibility-3ds.md#what-the-log-records):

- `rdp: host refused classic graphics (Deactivate All before the first Demand Active)` and `rdp: connecting again with the graphics pipeline, 32 bpp`, or on an Old console `…; it needs the graphics pipeline, which needs a New 3DS`.
- `rdp capabilities: refused by the host (Deactivate All); connected again with the graphics pipeline` in the end-of-connection summary.
- When `rdpgfx` opens: `rdp pipe: one decoder context at WxH: progressive …K, remotefx …K, planar …K, clearcodec …K` (once per desktop size in a run), `rdp pipe: rdpgfx open, decoders …K`, each surface created with its size and memory, and the first command of each codec with its size, decode time and heap growth.
- Every 10 s with the profile line: `rdp pipe: N frames, mean … us; N commands, decode … ms; surfaces …K; heap peak …K`.
- At the end of the session, per codec: commands, kilobytes received, decode time per command (mean, max, total), memory kept, one context's size, and commands not decoded.
- **Two more `rdp matrix` lines** for a pipeline session, with the cells the T14 matrix rows need:

  ```
  rdp matrix: pipeline after classic was refused, progressive 36 cmd, decode mean 92234 us max 134364 us; frame mean 125401 us max 190683 us; 0 not decoded
  rdp matrix: pipeline heap peak 36334K (at open 14980K), decoders 3602K, progressive kept 14344K, surfaces peak 3084K
  ```

  (Illustrative, with figures from the loopback check on x86-64; the 3DS's times will differ.) "Decode" is one surface command; "frame" is Start Frame to End Frame, which includes decoding the frame's commands and copying them into the screen's surface.

## Desktop loopback check

The 3DS cannot be run here, so the unchanged `rdp_client.c`, `rdp_graphics.c`, `rdp_pipeline.c`, `rdp_input.c`, `rdp_cert.c` and `rdp_trust.c` were built for Linux against FreeRDP 3.32.2 built with this project's profile and patches 0001–0004, with ASan and UBSan, plus small stand-ins for `<3ds.h>`, `diag` and `net_tcp_connect()`. A driver accepted certificates and connected like `rdp_probe.c`. The stand-ins are not committed.

The server was FreeRDP 3.32.2's shadow server on Xvfb (1024 × 768, `xterm` running `top`, and `xclock`), NLA through an NTLM SAM file, AVC turned off. A test-only patch, also not committed, made it behave like GNOME:

- **GNOME-like:** the same checks as `rdp_peer_capabilities` (pipeline, 32 bpp, `drdynvc` joined), and on failure `peer->Close()` before disconnecting, as GNOME does, which sends the Deactivate All.
- **Remote Login:** 2 s after activation it sends a Server Redirection with GNOME's fields (routing token, user name, PK-encrypted password, redirection GUID, target certificate), and accepts the reconnect over RDSTLS with those credentials.

| Case | Result |
| --- | --- |
| GNOME-like, pipeline not allowed (Old console) | Fails in `session` after NLA: `ERRINFO_SERVER_DENIED_CONNECTION`, **"Host needs a New 3DS"**, "This host requires the graphics pipeline, which needs a New 3DS." No second attempt by FreeRDP. |
| The same without patch 0004 (before this change) | `ERRCONNECT_CONNECT_TRANSPORT_FAILED`, "Connection failed", after FreeRDP's own second attempt: the symptom from the issue |
| GNOME-like, pipeline allowed (New console) | Classic refused, connected again with the pipeline (certificate accepted earlier in this run, no prompt), 32 bpp, RemoteFX progressive only. 28–48 frames in 5–6 s, 0 commands not decoded. `desktop.bmp` and `viewport.bmp` show the host's screen correctly. |
| The same, connecting again in the same run | Pipeline offered at once (`refused classic earlier in this run`), no classic attempt |
| GNOME-like with progressive and RemoteFX off at the host | Planar set up at its first command; 39 frames decoded |
| GNOME-like, wrong password | `nla` fails, "Wrong user name or password", as before: the capability check comes later |
| Ordinary shadow server (accepts classic), pipeline allowed | Classic as before: 16 bpp, bitmap updates, no channel loaded, no retry |
| Remote Login | Refused, pipeline, session; then the redirection: reconnect with `RDSTLS` (requested `SSL|RDSTLS`, selected `RDSTLS`), certificate matched, pipeline open again, frames continue until the user disconnects |
| Three sessions in a row, heap counted with mmapped blocks | Back to the same heap after each (470–487K before the context); no growth |
| ASan, UBSan, LeakSanitizer | No errors, no leaks |

**This is not evidence for the issue's hardware result.** It shows that the refusal is recognised, that the retry, the pipeline, its codecs, the redirection and the cleanup work with FreeRDP, and what FreeRDP's decoders cost. It does not test GNOME itself, the 3DS's memory and timing, or the 3DS socket layer.

## Hardware test procedure

Use the `freerdp-3ds` CI build. On the **Settings** tab turn **Logging** on. Leave **CPU** at 268 MHz: the pipeline turns 804 MHz on by itself, and the log should show it.

### Prepare the host

1. A Linux desktop with GNOME. Record the GNOME version (`gnome-shell --version`, `grdctl --version` or the package version of `gnome-remote-desktop`).
2. Record whether the host has a **hardware H.264 encoder** GNOME can use (`vainfo` lists an `H264` encode entry point, or the NVIDIA driver with NVENC). With one, GNOME would prefer AVC if the client offered it; the client does not, so progressive must still be what the log shows.
3. **Desktop Sharing:** Settings → System → Remote Desktop → Desktop Sharing on, remote control on, a user name and password set. Stay signed in at the host.
4. **Remote Login:** Settings → System → Remote Desktop → Remote Login on, with its own user name and password. Sign out at the host.
5. Note the certificate fingerprint GNOME shows on that page.

### New 3DS or New 2DS XL

6. **Desktop Sharing:** add a profile for the host (port 3389 unless changed) and connect with the Desktop Sharing credentials. Expect the certificate prompt (GNOME's own self-signed certificate; compare the fingerprint), then `classic refused: pipeline` while it connects again, and the desktop. The log: `host refused classic graphics`, `connecting again with the graphics pipeline`, `cpu 804 MHz + L2 for the graphics pipeline`, `rdp pipe: rdpgfx open`, `first progressive command`.
7. Use it for a few minutes of ordinary desktop work: open the Activities overview, a terminal, a file manager, drag a window, type. Five clicks with **A** as latency probes. Record whether the frame rate and input response are usable.
8. **START**, then **A** to connect again: no classic attempt this time (`refused classic earlier in this run`). Try **Y** for one to one, and the Touch tab.
9. **Remote Login:** connect to the Remote Login port with its credentials. Expect GDM's login screen; sign in on it with the user's own account. The log should then say `connected again inside the session (server redirection)` with `RDSTLS`, `rdp pipe: opened 2 time(s)` at the end, and the user's session on screen.
10. Exit with **START** and copy `diag.log` and `rdp-wlog.log`.

### Old 3DS or Old 2DS (if available)

11. Connect to the same GNOME host. Expected: **"Host needs a New 3DS"** with the hint about the graphics pipeline. Then connect to the Windows host from T14: unchanged.

### Report

12. Post: the GNOME version, whether the host has a hardware encoder, the codec the log shows (`rdp pipe codec …`), the two `rdp matrix: pipeline` lines, the `rdp pipe:` periodic lines (decode time per update), whether it felt usable, and the Remote Login result. Fill the GNOME rows in the [compatibility matrix](compatibility-3ds.md#matrix-gnome-remote-desktop).

## Hardware results

New 2DS XL, Settings CPU 268 MHz without L2, Wi-Fi 3 of 3 bars (1 at the lowest); build `8649fdd` (this PR), 21 October 2026; `diag.log` and `rdp-wlog.log` posted by the project owner. The GNOME version and whether the host has a hardware H.264 encoder were not recorded.

**GNOME Remote Desktop, Remote Login** (192.168.1.12, certificate CN `GNOME`, self-signed, SHA-256 `8b:0d:45:88:…:54:b4`, saved earlier). 1200 × 720 asked for.

| Step | What the log shows |
| --- | --- |
| Classic attempt | TLS, NLA (`HYBRID`), then `host refused classic graphics (Deactivate All before the first Demand Active)` 1.1 s after the start |
| Pipeline | `connecting again with the graphics pipeline, 32 bpp`, `cpu 804 MHz + L2 for the graphics pipeline`; the saved certificate matched again, no prompt. Connected in **2,427 ms** without user waits, both attempts included |
| Redirections | **Two**, 3.7 s and 20.5 s after activation, each `connected again inside the session (server redirection), security 0x00000004 RDSTLS`, the certificate matched without a prompt (`cert unchanged since accepted on this connection`); `rdp pipe: opened 2 time(s)` |
| Desktop | 1200 × 720 at 32 bpp, first update 5,544 ms after activation (GNOME sent nothing before the first redirection); zoom 1:1 and back, Keys, Pad and Touch tabs used |
| Codec | **RemoteFX progressive only**: 93 commands, 790 KB, **0 not decoded**. Decode per command mean **23.9 ms**, max 392.5 ms (the first, full-screen one: 385 ms). Frame (decode and copy to the screen) mean **49.2 ms**, max 715 ms; the 10 s means ranged from 25 to 216 ms |
| Input | 14 latency probes, mean 501 ms, but one of 5,885 ms came as the session was being logged off; the other 13 took 66–135 ms (mean 87 ms) |
| Memory | Peak **54,993K** of 90,168K. Bitmap update decoders freed at activation: 18,994K. One decoder context at 1200 × 720: progressive 2,062K, RemoteFX 1K, planar 15,187K, ClearCodec 1,712K; pipeline decoders 2,063K. Progressive tiles 14,765K for the first screen, 29,533K over both channel openings; surface 3,386K. The heap was about 16 MB higher after the redirections (decoders FreeRDP set up again, [now freed](#gnome-remote-login)), so the peak with the fix should be nearer 39 MB; not yet measured |
| End | Logged off at the host: "Host ended the session" (`ERRINFO_LOGOFF_BY_USER`), `cpu back to 268 MHz, no L2`, context freed, heap back to 1,291K |

The project owner's verdict: "it works flawless".

**Before this change**, the same console and host (build `e3d9ed7`, earlier the same day) failed twice with "Connection failed", `ERRCONNECT_CONNECT_TRANSPORT_FAILED`, after FreeRDP's own second attempt; `rdp-wlog.log` had "expected PDU_TYPE_DEMAND_ACTIVE, got PDU_TYPE_DEACTIVATE_ALL" for each. That is the issue's symptom.

**Windows 11** (192.168.1.15, the T14 host) in the same build: classic as before, 1200 × 720 at 16 bpp, no retry, connected in 1,662 ms, first update 1,911 ms after activation, peak heap 10,649K (T14 run 2: 10,656–10,659K).

**Not covered:** Desktop Sharing mode; the GNOME version and encoder; an Old console's "Host needs a New 3DS".

## Open items

- **Desktop Sharing** on hardware, the GNOME version and encoder for the matrix, and an Old console if one becomes available.
- **Peak heap after the redirection fix** on hardware (expected about 39 MB at 1200 × 720).

- **Speed on the ARM11.** RemoteFX progressive is decoded in software on one core at 804 MHz, with no NEON. If it is too slow at larger desktops, the first things to try are a smaller desktop on the host (GNOME's Desktop Sharing follows the host's monitor), and then a decoder thread on the New 3DS's second application core.
- **Progressive's memory** grows with the tiles a host has sent: about 75K each, mostly FreeRDP's buffers for progressive refinement. A narrower upstream patch could keep only the pixels for tiles that are already final.
- **AVC** stays off until T16's problems (delay, wrong pictures, the crash at 1200 × 720) are solved.
