# Zoom, fit and pan on 3DS (T10)

**Status:** A desktop larger than the 400 × 240 top screen can now be seen two ways, switched with **Y**: **fit**, the whole desktop scaled down as in T08, and **1:1**, a 400 × 240 window of it with one desktop pixel to a screen pixel. At 1:1 the window **follows the pointer**: when the pointer comes within 64 pixels of the left or right edge of the screen, or 40 of the top or bottom, the window moves with it until the desktop's own edge, so every edge can be reached with the Circle Pad alone. That is the first of the two options the project owner asked for, so there is no separate pan control (no hold-and-move, no C-stick). The pointer is drawn where the screen shows the desktop pixel a click goes to, in both modes and at every pan. Nothing new is allocated: the viewport stays 400 × 240 and the surface stays the negotiated size. On Linux a host test builds the real view and the new layout and scaling code ([`rdp_layout.c`](../source/rdp/rdp_layout.c)), drives fit and 1:1 sessions at 800 × 480, 1200 × 720 and an odd 1024 × 200 through every render mode, and checks the screen pixel for pixel after every frame, the pointer and clicks at every desktop column, and that the window follows the pointer to all four edges ([below](#checks-on-linux)). **It has not run on hardware yet**; the devkitARM and FreeRDP builds are left to CI.
**Date:** 20 October 2026
**Issue:** [T10](https://github.com/soup-bowl/3ds-rdp/issues/10)
**Scope:** Fit and 1:1 for desktops larger than the screen, starting with 800 × 480; smooth, bounded pan; pointer coordinates correct at every scale; the display path; the resolutions hosts negotiate and the memory they cost. The lower-screen trackpad and direct touch are [T11](https://github.com/soup-bowl/3ds-rdp/issues/11).

## What changed from T09

| Area | T09 | T10 |
| --- | --- | --- |
| Larger desktop | Always scaled down to fit | **Fit** (the default) or **1:1**, switched with **Y** on the desktop |
| Pan | None | At 1:1 the window follows the pointer ([below](#following-the-pointer)) |
| Layout | Fit tables inside `rdp_graphics.c` | [`include/rdp/layout.h`](../include/rdp/layout.h) and [`source/rdp/rdp_layout.c`](../source/rdp/rdp_layout.c): the desktop's place in the viewport and the copy into it, plain C, built by the host test. The fit layout and box filter are T08's, moved |
| Cursor position | Scaled block of the pointer's desktop pixel | The same when scaled; one to one, the desktop pixel moved by the pan, always from the layout the viewport was drawn with |
| `rdp_viewport_acquire()` | Viewport, changed tiles, sequence | Also the layout, read under the same lock |
| **Y** on the desktop | Snapshot | Zoom. Snapshots are still **Y** on the status screen (**SELECT**, **Y**, **SELECT**) |
| Panel | `fit 33%` | `fit 33%` or `1:1`; at 1:1 the second row adds the window's place (`at 400,240`) |
| Logs | `rdp gfx: desktop scaled to …` | Also `rdp view: zoom 1:1, pointer x,y` and `zoom fit`; the session summary says `(1:1, panned)` when it ended zoomed; `rdp time zoom` is how long redrawing the viewport for a zoom or pan took |
| Version | 0.0.12 | 0.0.13 (`T10 zoom and pan`) |

## Fit and 1:1

| Mode | What the screen shows | Pointer speed |
| --- | --- | --- |
| **Fit** (default) | The whole desktop. A desktop that fits is one to one at the top left; a larger one is scaled down by the same factor both ways until it fits, and centred: T08's [box filter](desktop-3ds.md#larger-desktops-fit-to-the-screen), unchanged | Scaled with the desktop, so the cursor crosses the screen in the same time at every size |
| **1:1** | A window of the desktop as large as the screen, from the pan position. If one side of the desktop fits (1024 × 200, say), that side is shown whole at the top or left, as a small desktop is in fit | One desktop pixel per screen pixel: as at 400 × 240 |

**Y** switches. Going to 1:1 centres the window on the pointer (as far as the desktop's edges allow), so what was under the cursor in fit is under it at 1:1, at full size. Going back to fit shows the whole desktop again. A desktop that fits the screen looks the same in both; the panel's note says `zoom: 1:1 (the desktop fits)`.

The mode is kept across sessions, like the render mode. Every session starts in fit in the backend; the view asks for 1:1 again at its first frame, centred on the pointer.

At 1:1 there is no filtering at all: each screen pixel is a desktop pixel, so small text is as legible as on a PC screen at that size, which fit cannot give at 2× and above.

## Following the pointer

At 1:1 the window moves only when the pointer pushes it:

- While the pointer is more than **64 pixels** inside the left and right edges of the screen and **40** inside the top and bottom (16 % of the screen each way), the window stays where it is and the pointer moves over a still desktop.
- When it comes closer, the window moves just enough to keep it that far in. The cursor then stays put on the screen and the desktop scrolls under it at the pointer's speed (up to about 7 pixels a frame at full tilt, as before). Smaller tilts scroll more slowly, down to a pixel at a time. So the window moves as smoothly as the pointer does.
- At the desktop's edge the window stops and the pointer carries on into the margin, up to the edge pixel itself: the Start button, the system tray and the window controls are reached the same way as everything else.
- When the host moves the pointer (a dialog that puts the pointer on its default button, say), the window jumps to keep it in view, by the least it can.

The owner preferred this to a pan control, if it worked ([issue comment](https://github.com/soup-bowl/3ds-rdp/issues/10#issuecomment-6293188789)), so the C-stick and a hold-to-pan button are not used. The New 3DS's C-stick stays free for T11 or later.

The margins are `FOLLOW_MARGIN_X` and `FOLLOW_MARGIN_Y` in [`rdp_view.c`](../source/rdp/rdp_view.c): a quarter of the window at most, so they are smaller on a desktop that is only a little wider than the screen. Whether 64 × 40 is the right amount to see ahead is for the hardware run.

## Coordinates

The pointer is in desktop pixels, as since T08. A click, a wheel notch or a drag goes to the pointer's desktop pixel whatever the zoom, so clicks are right by construction; what has to be right is **where the cursor is drawn**: on the screen pixel that shows the desktop pixel the click will go to.

- **Scaled (fit):** the screen pixel whose box filter block holds the pointer's desktop pixel, as fixed in [T09](dirty-regions-3ds.md#cursor): `⌊((p + 1) × V − 1) / D⌋` for desktop pixel `p`, desktop size `D` and scaled size `V`.
- **1:1:** `p − pan`. A pointer left of or above the window would be at −1 and beyond (off the screen, clipped); following keeps that from lasting more than a frame.

The view takes the layout with the viewport, under the viewport lock, and draws the cursor with it. The connection thread can apply a pan between the view's status read and its next frame: had the view used the layout from the status, the cursor would have been drawn one frame's pan away from the pixel it is over. The host test makes the pan land there half the time and checks every frame; a view that ignores the layout from the lock fails it ([below](#checks-on-linux)).

T11's direct-touch mode needs the inverse, screen pixel to desktop pixel; at 1:1 that is `x + pan`, from the same layout (`rdp_layout_desk_x()`, [touch-3ds.md](touch-3ds.md#coordinates)).

## Redrawing for a zoom or pan

The connection thread alone touches the surface, so the main thread cannot copy the newly shown part of the desktop itself. It asks instead (`rdp_viewport_zoom()`, only when the zoom or the pan changes), and wakes the connection thread with the input queue's event, which the session loop already waits on with FreeRDP's handles. Between updates (`rdp_graphics_poll()`), the connection thread lays the viewport out again (`rdp_layout_make()`, which keeps the window on the desktop) and fills it whole from the surface under the viewport lock, then marks all of it changed, so the view copies the whole screen at its next frame.

| Step | What it costs |
| --- | --- |
| Connection thread, 1:1 window | 240 rows of 800 bytes copied from the surface: a straight copy, the same work as a full-screen update at 400 × 240 (`copy` in the T08 profile). Timed as `rdp time zoom` |
| Connection thread, back to fit | The whole desktop box-filtered once, as after the first update: 864,000 pixels read at 1200 × 720 |
| Main thread | The whole screen, as `full` mode: **1.5 ms** on a New 3DS ([T09 run 2](dirty-regions-3ds.md#run-2)) |

So while the window moves, every frame costs about as much as `full` mode always did: under a tenth of a 16.7 ms frame. When the window stands still, nothing is asked and the dirty regions work as before. Copying only the strip that came into view would need the screen's existing pixels scrolled first; it is not worth it at these costs.

A desktop resize keeps the zoom and pan, kept on the new size.

## Display path

The issue asks for the device display or GPU path where appropriate. The client still draws with the CPU into the console's RGB565 framebuffer, for these reasons:

- **1:1 needs no scaling**: it is a copy, and the copy into the framebuffer was already measured: 23 µs per thousand pixels, 1.5 ms for the whole screen.
- **The GPU would need the desktop as a texture**: tiled, in a power-of-two size (1024 × 1024 for 800 × 480, 2048 × 1024 for 1200 × 720: 2 and 4 MB of linear memory at RGB565), re-tiled by the CPU or the GX transfer engine after every update, then drawn with citro3d in place of the console on the top screen. The GPU's bilinear filter would also be a worse fit-to-screen filter than the box filter for text at 2× and above, since it reads only 4 pixels per screen pixel.
- **Nothing measured is slow enough to need it.** In T09 the most a frame cost was the 0.3 ms framebuffer flush, which every frame pays, and the box filter at 1200 × 720 kept `rx` under 21 % busy.

A GPU path is worth revisiting for zoom levels between fit and 1:1, which would need resampling every update, or if the hardware run shows the 1:1 pan costing more than expected.

## Resolutions and memory

**Negotiation.** The client asks for a size (**←**/**→** on the harness: 400 × 240, 600 × 360, 800 × 480, 1000 × 600 or 1200 × 720) in its core data; the host decides in its Demand Active, and may resize the desktop later. Nothing assumes the host accepted what was asked: the surface, the layout and the pointer bounds all follow the negotiated size, and zoom and pan follow a resize too. The log records both (`rdp desktop asked 800x480, negotiated 800x480 16 bpp, …`), and the panel's first row shows the negotiated one.

| Host | Asked | Negotiated | Source |
| --- | --- | --- | --- |
| Windows 11 (NLA) | 400 × 240 | 400 × 240, 16 bpp | [T07](graphics-3ds.md#hardware-results), T08, T09 |
| Windows 11 (NLA) | 1200 × 720 | 1200 × 720, 16 bpp | [T09 run 1](dirty-regions-3ds.md#hardware-results) |
| Windows 11 (NLA) | 800 × 480 | Not yet run: the first T10 test ([procedure](#hardware-test-procedure)) | |
| FreeRDP shadow server (Linux, loopback) | 400 × 240, 640 × 480 | Accepted, then resized to its own screen, 1024 × 768 | [T07](graphics-3ds.md#desktop-loopback-check) |

A host that refuses a size ends the connection in the `session` stage; then step the size down and try again.

**Memory.** What the client holds for the desktop, by size (16 bpp, which Windows chose every time):

| Desktop | Fit scale | GDI surface (RGB565) | Viewport | Zoom and layout state |
| --- | --- | --- | --- | --- |
| 400 × 240 | 1 | 188 KiB | 188 KiB | 2.3 KiB |
| 600 × 360 | 1.5 | 422 KiB | 188 KiB | 2.3 KiB |
| **800 × 480** | 2 | **750 KiB** | 188 KiB | 2.3 KiB |
| 1000 × 600 | 2.5 | 1,172 KiB | 188 KiB | 2.3 KiB |
| 1200 × 720 | 3 | 1,688 KiB | 188 KiB | 2.3 KiB |

- The **viewport** is static (in the `.3dsx`'s data), 400 × 240 whatever the desktop and the zoom. T10 adds **no buffer**: the 1:1 window is copied into the same viewport, and the layout and box filter tables (`rdp_scaler`: 802 + 482 bytes of block edges and a 1 KiB reciprocal table) are the ones T08 already kept, moved into one structure.
- The **surface** is FreeRDP's, on the heap, allocated at the negotiated size (`rdp gfx: negotiated …, GDI RGB565 750 KiB`).
- **Measured peak heap** on a New 3DS: 9,244K at 400 × 240 and 10,659K at 1200 × 720 ([T09 run 1](dirty-regions-3ds.md#hardware-results)), against a heap limit of 90,496K. The difference, 1.4 MB, is about the surface's growth (1.5 MB); the decoder that matters (interleaved, for 16 bpp) is small. A host that answers with **32 bpp** adds FreeRDP's planar decoder at about 17 bytes a desktop pixel ([T08](desktop-3ds.md#decoders-and-memory)): 6.75 MB at 800 × 480 in T05, so about 15 MB at 1200 × 720, which still fits.

The panel's `heap` row and the log's `rdp context freed, heap …` line give the figures for each run.

## Controls

| 3DS | Desktop |
| --- | --- |
| **Y** | Fit or 1:1 (was: snapshot) |
| Circle Pad | Move the pointer; at 1:1 the window follows it |
| Everything else | As [T08](desktop-3ds.md#input) and [T12](keyboard-3ds.md) |

The status screen (**SELECT**) is unchanged: **Y** snapshots, **X** switches the render mode. The snapshot's `viewport.bmp` is what the screen shows, so at 1:1 it is the window.

## Checks on Linux

[`tests/view-host/`](../tests/view-host) now builds `rdp_layout.c` with the view, and its stand-in backend keeps a desktop surface (up to 1200 × 768) and fills the viewport from it with the real layout and scaling code, as `rdp_graphics.c` does. A zoom or pan the view asks for is applied before the next frame, or in half the frames of the random tests between the view's status read and its viewport read, as the connection thread may. `make -C tests/view-host` runs it with ASan and UBSan; CI runs it on every push.

| Part | What it does | Result |
| --- | --- | --- |
| `layout` | Fit for the five T09 layouts is exactly where T08 put them; for 13 sizes from 200 × 1024 to 2048 × 2048 and 200 random pans each (including far off the desktop), 1:1 is one to one, screen-sized (or the desktop's size on a side that fits), kept on the desktop, and maps desktop pixels to the screen by the pan; a desktop that fits is laid out the same in both | pass |
| `scaler` | The viewport against the desktop, every pixel, in all 8 layouts (fit and 1:1 at 6 random pans): whole, then after each of 60 random updates; no viewport pixel changes outside the changed region. Scaled pixels within one step a channel of an exact average (the T08 filter's reciprocal is truncated) | pass |
| `present` | T09's 3,000 random frames in each of 4 modes, now in 8 layouts (adding 1:1 at 800 × 480, 1200 × 720 and 1024 × 200, where the window follows every pointer move and host jump), with **Y** pressed at random | **every frame exact** in all 32 runs |
| `pointer` | A one-pixel cursor at every desktop column of every layout, a click there: at 1:1 the window follows, the cursor is on the screen, on the screen pixel that shows exactly that desktop pixel, and the click goes to it | pass |
| `follow` | At 1:1 in each of the three zoomed layouts: **Y** centres the window on the pointer; the Circle Pad at full tilt drives the pointer to the right, bottom, left, top and bottom-right edges in turn: it reaches the edge pixel, the window reaches the desktop's edge, the pointer is never off the screen and never more than a frame's movement into the margin while the window can still move; nothing is asked while nothing moves; a host jump to the far corner is followed; **Y** goes back to fit, which asks for nothing as the pointer moves | pass |

To be sure it can fail, each part of the change was undone in turn: the view ignoring the layout from the lock, the window not following after the first frame, following only left and up, no centring on **Y**, the pointer's speed scaled by the whole desktop at 1:1, the cursor mapping ignoring the pan, the 1:1 copy ignoring the pan, and the pan not kept on the desktop each make it fail.

The T09 workload figures are unchanged.

## Hardware test procedure

1. Build with `scripts/freerdp-3ds-build.sh` (or download the `freerdp-3ds` CI artifact) and copy `3ds-rdp.3dsx` to `sdmc:/3ds/`. Use the Windows host from T08.
2. On the harness, press **→** twice: `800x480`. Connect as in T08.
3. Note what the host negotiated: the panel's first row (`800x480 16bpp classic fit 50%`) and the status screen's `gfx` line.
4. **Fit:** the whole desktop is on the screen. Click the Start button and a desktop icon: each opens what was under the cursor.
5. **1:1:** move the pointer onto the clock and press **Y**. The clock is under the cursor, at full size and legible; the panel says `1:1`, and the second row shows the window's place.
6. **Edges:** tilt the Circle Pad fully right until the pointer stops: the window has moved with it, the right edge of the desktop (the tray, the clock) is on the screen and the pointer is on the last column. Do the same down, left (the Start button) and up. Then slowly: small tilts scroll a pixel at a time, without jumps. Click the Start button, a tray icon and a window's close button at 1:1.
7. **Host jumps:** open a dialog that moves the pointer, or press Win, type a few letters and Enter: if the pointer jumps, the window follows.
8. **Drag:** hold **A** on a window's title bar and move it across the screen edge: the window follows, the drag continues.
9. **Back to fit:** **Y**. The whole desktop again; the pointer is where it was.
10. Repeat 2 to 9 at **1200x720**, and once at **400x240** (Y changes nothing visible; the panel's note says `zoom: 1:1 (the desktop fits)`).
11. For each size note from the log: `rdp desktop asked …, negotiated …`, `rdp time zoom`, `rdp present …`, the panel's heap row at its highest and `rdp context freed, heap …`.

## Hardware results

Not yet run.

## Open items

- **Hardware run** for the figures above, and for whether the 64 × 40 margins feel right.
- **In-between zoom levels** (1.5×, 2× of the 1200 × 720 desktop): not asked for. They would need resampling on every update and would be the case for the [GPU path](#display-path).
- **Direct touch** (T11) maps a touch through the same layout: done, [touch-3ds.md](touch-3ds.md).
