# Lower-screen pointer: trackpad and direct touch (T11)

**Status:** The lower screen has two more tabs that drive the remote pointer with the stylus. **Pad** is a trackpad over **Left** and **Right** buttons: slide to move, tap to click, tap twice to double click, slide from a button to drag. **Touch** is a prototype of direct touch: the top screen copied at four fifths, where a touch points at what it shows, a tap clicks, a slide drags and a hold right-clicks; at 1:1, holding the stylus at an edge moves the window. Both move the same pointer as the Circle Pad and hold the same buttons as **A** and **B**, so they work together, and every button the stylus holds is let go when it lifts, when the tab changes, when the desktop is hidden, when the system keyboard opens and when the session ends. On Linux the host test builds the real pointer tabs with the real view and drives taps, double taps, slides, drags, holds, every desktop edge, taps all over the copy at every scale and pan, tab switches and zoom switches mid-drag, and checks that every button pressed is released exactly once ([below](#checks-on-linux)). **It has not run on hardware yet**; the devkitARM and FreeRDP builds are left to CI. Whether direct touch is usable on the copy is for the hardware run to decide ([below](#is-direct-touch-usable)).
**Date:** 20 October 2026
**Issue:** [T11](https://github.com/soup-bowl/3ds-rdp/issues/11)
**Scope:** A lower-screen trackpad with movement, left and right click, double click and drag; a prototype of direct touch on a scaled or cropped copy of the remote view; a mode switch that works while connected; no stuck or lost pointer state when the stylus lifts or the mode changes.

## What changed from T10 and T12

| Area | Before | T11 |
| --- | --- | --- |
| Lower-screen tabs | **Keyboard**, **Logs** (80 pixels each) | **Keys**, **Pad**, **Touch**, **Logs** (56 pixels each). Keys is the T12 keyboard, renamed to fit |
| Modifiers in the tab bar | Full names | Full names when they fit beside the tabs, otherwise initials (`C A S W`), in the same colours |
| Pointer | Circle Pad | Circle Pad, the Pad tab (relative) or the Touch tab (absolute), all the same pointer |
| Buttons | **A**, **B** | **A** or the stylus holds left, **B** or the stylus holds right: down on the host while either holds it |
| One to one, following the pointer | 64 × 40 pixel margins | The same, except after a touch on the Touch tab: no margin, so the window does not move what the stylus is on away from under it |
| Layout | Desktop pixel to screen pixel | Also screen pixel to desktop pixel (`rdp_layout_desk_x()`, `rdp_layout_desk_y()`), the inverse T10 left for T11 |
| Version | 0.0.13 | 0.0.14 (`T11 touch pointer`) |

## Switching

Touch the tab bar: **Keys**, **Pad**, **Touch** or **Logs**. It works at any time, connected or not; a tab switch lets go of anything the stylus held in the tab it leaves (a key, or a button mid-drag), so nothing stays down on the host in a tab that is not shown. Modifiers latched or locked on the keyboard stay as they are in every tab, so **Ctrl** locked on Keys, then a tap on Pad, is a Ctrl+click. Without a desktop on the top screen (before the session paints, on the status screen) the pointer tabs say `no desktop` and do nothing.

The tab is not saved: the app starts on Keys.

## Pad (trackpad)

The pad fills the tab above two buttons, **Left** and **Right**.

| Stylus | Remote |
| --- | --- |
| Slide on the pad | Move the pointer, relative, from where it is |
| Tap the pad (lifted within 300 ms, moved no more than 4 pixels) | Left click where the pointer is |
| Tap twice | Double click: a tap never moves the pointer, so both clicks are on the same pixel |
| Rest on the pad without moving | Nothing |
| Touch **Left** / **Right** | That button down until the stylus lifts: a click, or a held click |
| Touch **Left**, slide anywhere | Drag: the pointer moves with the button held, released where the stylus lifts |
| Hold **A** (or **B**) and slide, lift, slide again | A drag over several strokes, released with **A** |

A stroke does not move the pointer until the stylus has moved more than 4 pixels from where it came down, so a tap with a little wobble is still a tap and still clicks in the same place. After that every movement counts, from where the stylus last was.

**Speed.** A stylus move of *d* pixels in a frame moves the pointer *d* × (256 + 40 × min(*d*, 12)) / 256 top-screen pixels: about one for one when slow (a pixel at a time is possible), rising to about three for one when the stylus moves 12 pixels a frame or more. One stroke across the pad at moderate speed crosses most of the top screen. As with the Circle Pad, top-screen pixels are turned into desktop pixels with the desktop shown, so a scaled 1200 × 720 desktop moves three desktop pixels per screen pixel and 1:1 one; at 1:1 the window follows the pointer with T10's margins.

**Edges.** The pointer stops at the desktop's edges; a stroke that ends at the pad's edge is simply lifted and started again, as on a laptop.

There is no tap-and-a-half drag (tap, then touch again and slide). Done without a delay, its first tap would be a click and its second touch a second press within the double-click time: Windows would see a double click, which on a title bar maximises the window. With the delay laptops use, every tap would click 300 ms late. Sliding from **Left**, or **A** held, drags without either problem.

## Touch (direct)

The tab shows the top screen at four fifths (320 × 192) under the tab bar, with a line of hints below. A pixel (*u*, *v*) of the copy shows top-screen pixel (⌊(400 *u* + 200) / 320⌋, ⌊(240 *v* + 120) / 192⌋), so every fifth column and row of the top screen is left out and none is shown twice; the copy is nearest-neighbour, not filtered. It is copied from the same viewport and the same rectangles as the top screen in the same frame, so it is never behind: only what changed is copied, and all of it when the tab opens or the lower screen was drawn over (the system keyboard, the HOME Menu). The cursor is not drawn on the copy: the stylus is where it points.

| Stylus | Remote |
| --- | --- |
| Touch | The pointer moves to the desktop pixel the top screen shows under the stylus |
| Lift (not slid, not held) | Left click there |
| Tap twice (the second within 500 ms and 4 pixels of the first) | Double click: the second tap goes to the first one's pixel, so a pixel of wobble (up to 4 desktop pixels when scaled) does not split it |
| Slide more than 4 pixels | Drag: left down where the stylus came down, the pointer follows the stylus, left up where it lifts |
| Hold still for 600 ms | Right click there; the lift does nothing |
| Hold within 8 pixels of an edge for 300 ms, at 1:1 | The window moves that way, 6 desktop pixels a frame, until the desktop's edge; the pointer stays under the stylus and nothing is clicked |
| Drag to an edge and hold there, at 1:1 | The window moves the same way during the drag, so a drag can go past the window |

A touch in a letterbox bar (a 1024 × 768 desktop in fit) points at the nearest pixel of the desktop. The hint line under the copy is not part of the screen and ignores touches.

The edge hold only moves the window when it can: in fit, or at 1:1 on a side the desktop fits, an edge is not special and a hold there is a right click. A tap at an edge is still a click (a tap lasts less than 300 ms).

### Coordinates

A touch is mapped in two steps, both exact:

1. **Copy to top screen:** the formula above.
2. **Top screen to desktop:** the inverse of the T10 layout, from the layout the screen was last drawn with (the one the copy shows). One to one it is `x + pan`. Scaled, a screen pixel shows a block of desktop pixels, and the touch goes to the **middle** of that block; `rdp_layout_view_x()` maps that desktop pixel back to the same screen pixel, so the cursor is drawn exactly where the stylus touched.

At 1:1, T10's window follows the pointer once it is within 64 × 40 pixels of the screen's edge. After a touch that would move what the stylus is on away from under it, so a pointer put by the stylus is followed with no margin (it is on the screen already, so the window stays). The Circle Pad and the Pad tab bring the margins back with their next move.

### Is direct touch usable?

The issue asks for direct touch only if its scaled or cropped view stays usable. What the copy costs, by desktop and zoom:

| Desktop, zoom | Desktop pixels per copy pixel | Notes |
| --- | --- | --- |
| 400 × 240, or any desktop at 1:1 | 1.25 | Text is drawn with every fifth column and row left out: words are readable at Windows' default size, small print is not. Buttons, icons, list rows and window controls are easy targets |
| 600 × 360 fit | 1.9 | Icons and buttons are clear; text is a guide only |
| 800 × 480 fit | 2.5 | Large targets only (taskbar buttons, icons, title bars) |
| 1200 × 720 fit | 3.75 | A target narrower than about 16 desktop pixels is hard to hit: use 1:1, or the Pad |

So the prototype is in, but the expectation is that Touch is the way to use a 1:1 or small desktop and the Pad the way to use a large one in fit; the top screen is the real view in both. The hardware run should say whether that holds with real Windows text and real fingers on the stylus, and whether the copy's cost (up to 61,440 pixels in a frame where the whole screen changes, inside the view's present timing) is noticeable on an Old 3DS.

## Buttons and release

The view keeps one state per button and two holders for it: **A**/**B** (read every frame) and the stylus (`rdp_touch_button()`). The host sees the button go down when the first holder takes it and up when the last lets go, so **A** held and **Left** touched and lifted is still one press, and the stylus lifted during an **A** drag does not end it.

| When | What is released |
| --- | --- |
| Stylus lifted | The button the stylus held (Pad: **Left**/**Right**; Touch: a drag) |
| A lift the main loop never saw (the HOME Menu) | The same, at the next frame: no touch is a lift |
| Tab switch, any tab | Whatever the stylus held in the tab it leaves (a tab switch is a new touch, so the stylus has lifted already; this covers a lift the loop missed) |
| **SELECT** (status screen), **X** (system keyboard), session end | Every button, whoever holds it, and every key and modifier (T08, T12) |
| **Y** (zoom) | Nothing: a drag carries on through the zoom switch and ends with the lift |

A tap and a hold's right click are a press and a release in the same frame. A tap is not sent while that button is held already (**A** down), so the host never sees a press twice.

## Code

| File | What |
| --- | --- |
| `source/ui/ui_pointer.c`, `ui_pointer.h` | The Pad and Touch tabs: drawing, the gestures, the copy |
| `source/ui/ui.c` | Four tabs, the narrower tab bar, touch dispatch, `ui_input_enable()` (was `ui_keyboard_enable()`) and `ui_touch_mirror()` |
| `source/rdp/rdp_view.c` | `rdp_touch_move()`, `rdp_touch_point()`, `rdp_touch_scroll()`, `rdp_touch_button()`, `rdp_touch_click()`; the two holders per button; following with no margin after a touch; the copy called from the presentation |
| `source/rdp/rdp_layout.c` | `rdp_layout_desk_x()`, `rdp_layout_desk_y()` |
| `source/rdp/rdp_stub.c` | The `rdp_touch_*()` calls in a plain `make` (no FreeRDP): nothing to point at |

## Checks on Linux

[`tests/view-host/`](../tests/view-host) now also builds `source/ui/ui_pointer.c` and drives it as `ui.c` does, after the view's frame in each pass of the main loop. The stand-in for the host checks every button event: a press while that button is down, or a release while it is up, fails the test. `make -C tests/view-host` runs it with ASan and UBSan; CI runs it on every push.

| Part | What it does | Result |
| --- | --- | --- |
| `layout` | Also: for 13 desktop sizes in fit and at 200 random pans at 1:1, every screen column and row, and 8 beyond each edge, maps back to a desktop pixel that maps to the same screen pixel (the nearest edge's for a bar or beyond) | pass |
| `copy map` | The copy's 320 columns cover the top screen's 400 in order, edge to edge, skipping at most one; the same for the rows | pass |
| `trackpad` | In all 8 layouts: a tap clicks at the pointer without moving it; two taps with 4 pixels of wobble are two clicks on one pixel; resting is nothing; a slow slide moves right only; strokes reach all four desktop edges, the window reaching each edge at 1:1 with the pointer on the screen and the screen exact; a drag from **Left** presses where the pointer was and releases where it ended; **Right** right-clicks; **A** held over two strokes, a **Left** touch and a tap on the pad is one press, released with **A**; a button the stylus held does not come back after the desktop is hidden and shown; **Left** lifted while **A** is held keeps it down; a tab switch and hiding the desktop mid-drag release it, and the lift after sends nothing; a drag carries on through **Y** | pass |
| `touch` | In all 8 layouts: the copy is exact after the tab opens and after each of 200 random updates and pointer jumps; 36 × 29 taps across the copy, corners and letterbox bars included, each click on the desktop pixel the top screen shows under the stylus (at 1:1, the very pixel), the window not moving; a tap under the copy does nothing; a double tap 4 pixels apart clicks one pixel twice, and a tap away after it goes where it is; a drag presses and releases under the stylus; a hold is one right click; at 1:1, held at each edge the window can move past, it moves to the desktop's edge with no click, the screen exact and the pointer under the stylus, and a drag held at the right edge ends beyond the first window; in fit, a hold at an edge is a right click; tab switches both ways mid-drag release; a drag carries on through **Y**, and the copy follows the zoom | pass |

To be sure it can fail, each part of the change was undone in turn: following with the margins after a touch, the inverse one block off, a tab switch not releasing, the stylus overriding **A**, the copy only ever drawn whole, the copy's rectangles one column short, no double-tap snap, no window move during a drag, hiding the desktop not releasing the stylus's button, the touch not offset by the tab bar, no slop on the pad and a tap sent while the button is held each make it fail.

The T09 and T10 parts are unchanged and pass.

## Hardware test procedure

1. Build with `scripts/freerdp-3ds-build.sh` (or download the `freerdp-3ds` CI artifact) and copy `3ds-rdp.3dsx` to `sdmc:/3ds/`. Use the Windows host from T08, with the double-click speed at its default.
2. Start the app: the tab bar shows **Keys Pad Touch Logs**. Touch **Pad** and **Touch**: both say `no desktop`.
3. Connect at **400x240** as in T08. When the desktop appears, open **Pad**.
4. **Move:** slide slowly: the pointer moves a pixel at a time. Slide fast: it crosses the screen in one stroke. Strokes to each edge: the pointer reaches the last pixel; the Start button and the clock can be pointed at.
5. **Click and double click:** tap on a desktop icon: it is selected. Tap twice quickly: it opens. Tap **Right** on the desktop: the context menu; tap **Left** on an entry.
6. **Drag:** touch **Left** on a window's title bar (point at it first), slide up into the pad and move: the window moves; lift: it stays. Hold **A** and drag a window across the screen in three strokes; release **A**.
7. **Selection:** in Notepad, with text, touch **Left** and slide: text is selected. Latch **Shift** on Keys, back to **Pad**, tap: the selection extends (Shift+click).
8. **Touch:** open **Touch**. The copy matches the top screen and keeps up as windows change. Tap the Start button, an entry, a window's close button: each hits what the stylus is on. Tap twice on an icon: it opens. Slide a window by its title bar. Hold on the desktop: the context menu.
9. **Zoom:** switch to **1200x720** (disconnect, **→**, reconnect). In **Touch** at fit, check what is still hittable (note it). **Y** for 1:1: tap a tray icon. Hold the stylus at the right edge of the copy: the window moves right and stops at the desktop's edge, with no click. Do the other three edges. Drag a file in Explorer to the copy's edge and hold: the window moves, the drag continues; lift.
10. **Mode switching:** hold **A** and slide on **Pad** to drag a window, then touch **Touch** in the tab bar and carry on dragging with the Circle Pad: the drag goes on (**A** holds it); release **A**. Drag on **Touch** and press **SELECT** mid-drag, then **SELECT** again: nothing stays down (click elsewhere: no stray selection or moved window). Press **Y** mid-drag on **Touch**: the drag carries on and ends with the lift.
11. **Stuck state:** during a **Pad** drag from **Left**, press HOME, lift the stylus and come back: the button was let go. During a **Touch** drag, press **X** (system keyboard), cancel: nothing is down.
12. **START** to disconnect. Note from the log: `ui: Pad tab`, `ui: Touch tab`, `rdp present …` with the Touch tab open against closed, and whether anything stayed held on the host at any point.

## Hardware results

Not yet run.

## Open items

- **Hardware run**, above; in particular whether Touch is usable on a scaled desktop, what the copy costs on an Old 3DS, and whether the speed curve, the 4 pixel slop, the 600 ms hold and the 300 ms edge delay feel right.
- **Middle button** and a **wheel** on the lower screen: not asked for; **L**/**R** remain the wheel.
- **A drag lock** on the Pad (a drag kept across strokes without **A**): **A** does it now.
- **The cursor on the copy**: left out (the stylus shows where it points). It might help with the Circle Pad or the Pad while the Touch tab is open.
- **The tab is not remembered** across runs.
