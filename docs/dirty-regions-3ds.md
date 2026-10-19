# Dirty regions and pointer correctness on 3DS (T09)

**Status:** The top screen is now updated from **dirty regions** instead of one bounding box a frame: the viewport is tracked as a grid of 8 × 8 tiles plus the exact bounding box of what changed, and each frame copies the changed tiles as rectangles that do not overlap. A single change is copied exactly as T08 did; changes spread over the screen no longer drag everything between them along. Two cursor bugs in T08 are fixed: the cursor was **blended again over itself** whenever anything else on the screen changed (darkening the shadow and soft edges of Windows pointers), and on a scaled desktop it was drawn **one screen pixel off** from the desktop pixel under it. The screen is also redrawn after the HOME Menu or sleep. Four **render modes** sit side by side for comparison: `dirty` (the default), `check` (dirty, then every pixel on the screen compared with the viewport and the cursor; stale pixels are counted, logged and repaired), `box` (T08's one box a frame) and `full` (everything, every frame: the simple, known-correct path). **Bitmap caching stays off**: the traces so far do not warrant it, and the client now logs how much of each session's bitmap data repeated, which is what a cache could save. On Linux a host test drives the real view code through every mode and desktop layout and checks the screen pixel for pixel after every frame, and a backend check drives the real graphics code through FreeRDP's GDI ([below](#checks-on-linux)). **A hardware run is still needed** for the timings and to confirm each graphical case on a Windows host ([procedure](#hardware-test-procedure)).
**Date:** 19 October 2026
**Issue:** [T09](https://github.com/soup-bowl/3ds-rdp/issues/9)
**Scope:** Bounded dirty-region presentation instead of a full-surface or whole-box redraw, a verified cursor path, invalidation, overlapping windows, scrolling and text, bitmap caching where the protocol and traces warrant it, and a simple known-correct mode for comparison. Zoom and pan are T10; the lower-screen keyboard and pointer are T10–T12.

## What changed from T08

| Area | T08 | T09 |
| --- | --- | --- |
| What changed in the viewport | One bounding box since the last frame | **A region**: 8 × 8 tiles (one bit each, 1,500 tiles) and the exact bounding box of what was added ([`include/rdp/region.h`](../include/rdp/region.h)) |
| What a frame copies | That box, plus the cursor's old and new boxes merged into it | The region's tiles inside its bounds, as non-overlapping rectangles; each pixel at most once |
| Cursor redraw | Drawn again whenever anything was copied, even far from it | Drawn only when a copied pixel touches it (then all of it is restored and drawn once) or it moved or changed |
| Cursor position when scaled | `p × view / desktop`: one screen pixel left of or above the block that shows desktop pixel `p` at 1.5× and 2.5× | The screen pixel whose block holds `p`, the same mapping as the box filter |
| HOME Menu, sleep | Not redrawn | Whole screen redrawn on return (APT hook) |
| Render modes | One | `dirty`, `check`, `box`, `full`; **X** on the status screen switches |
| Logs | `rdp present: …` | `rdp present <mode>: …` with rectangles; one summary line per mode used; `rdp check` results; `rdp cache trace` |
| Version | 0.0.11 | 0.0.12 (`T09 dirty regions`) |

The connection thread still copies each painted rectangle of the surface into the viewport exactly as in T08 (one to one, or box-filtered when scaled); what it records about it is now a region instead of a box.

## Dirty regions

The viewport is 400 × 240, a whole number of 8 × 8 tiles: 50 a row, 30 rows, so a row of tiles is one 64-bit word. A region is those 30 words and an exact bounding box. Adding a rectangle sets the bits of every tile it touches and grows the box. The region is the set tiles **inside** the box, so:

- it never covers less than was added, and covers at most 7 pixels more on each side of each rectangle;
- one rectangle added alone is covered exactly (its tiles, cut to itself), so a single change copies no more than T08's box did;
- it is a fixed 248 bytes: no allocation, no list to overflow, any number of overlapping rectangles. Adding is a few word ORs per row of tiles.

To present, the region is turned into rectangles: each row's runs of set tiles, merged downwards while the next row has a run with the same ends, then cut to the bounding box. No pixel is in two rectangles, so nothing is copied twice. A checkerboard of tiles is the worst case: 750 rectangles; the buffer for them is static.

The connection thread adds every painted rectangle (after scaling, if the desktop is scaled) to the region under the viewport lock; the main thread takes the region with the viewport and clears it, as it took the box before. A resize or the first update marks everything.

### Each graphical case

| Case | What the host sends (classic graphics, no caches) | What the region does |
| --- | --- | --- |
| Invalidation (caret, clock, hover) | Small bitmap updates, sometimes in opposite corners | Each change is copied on its own; nothing between them |
| Overlapping windows | Bitmap updates for the exposed parts and the window in front | The GDI paints both into the surface in order; the region has the union, so the screen gets the final result |
| Moving a window | Bitmap updates or ScrBlt for the window, bitmaps for what it uncovered | Old and new places are both in the region; one frame may hold several updates, all of them in the region |
| Scrolling | ScrBlt (a copy inside the surface) and bitmaps for the new lines | The GDI invalidates the ScrBlt's destination; it is in the region like any paint. Scaled, the destination's blocks are recomputed from the surface |
| Text | Bitmaps (no glyph cache is offered) | As any bitmap |
| The cursor | Pointer shapes and positions, not pixels | [Below](#cursor) |

## Cursor

The cursor is not part of the viewport: it is drawn over the screen after the viewport is copied, with its alpha. A translucent pixel blended twice comes out darker, so the cursor must be drawn exactly once over freshly copied pixels. The rules each frame:

1. If the cursor moved, changed shape or was hidden, its old and new places are added to the region.
2. Otherwise, if any pixel the region will copy is under the cursor, all of the cursor's rectangle is added (in box mode, after the box is formed, since the box can grow over it).
3. The region is copied.
4. The cursor is drawn only if 1 or 2 applied. If nothing touched it, the pixels on the screen are still correct from before.

T08 drew the cursor whenever anything was copied anywhere. Windows sends 32 bpp pointers with a shadow and anti-aliased edges, so every update elsewhere on the screen (a clock, a blinking caret) blended those pixels once more until they were solid. The host test shows the T08 rule fails on a translucent cursor, and that check mode reports it (`cursor pixels wrong`).

**Position when scaled.** The box filter averages desktop pixels `⌊c × D / V⌋` to `⌊(c + 1) × D / V⌋ − 1` into screen pixel `c` (desktop size `D`, scaled size `V`). The pointer's hotspot at desktop pixel `p` belongs in the screen pixel whose block holds `p`, which is `⌊((p + 1) × V − 1) / D⌋`. T08 used `⌊p × V / D⌋`, which is one pixel short whenever a block starts at `p`: at 600 × 360 (1.5×), desktop pixel 1 is shown in screen pixel 1, but the cursor was drawn at 0. One to one, both are `p`. Clicks always went to the exact desktop pixel; only where the cursor was drawn was wrong.

**Edges and clipping.** The cursor's rectangle is clipped to the screen; a hotspot near the edge draws only the visible part. Hidden pointers draw nothing and restore what was under the last one. The system arrow (the host's default pointer) is opaque, so it was never affected by the double blend.

**Monochrome pointers.** FreeRDP decodes "inverted" pixels of monochrome pointers (the text I-beam on some hosts) as a black and white checkerboard rather than inverting the screen. That is FreeRDP's behaviour, unchanged here; drawing true XOR pixels is possible in software and is listed [below](#open-items).

## Render modes

**X** on the status screen (**SELECT** during a session) steps through the modes; the status screen's last row and the panel's fourth row show the current one. The mode is kept across sessions until the app exits.

| Mode | Copies each frame | For |
| --- | --- | --- |
| `dirty` | The region and the cursor | Normal use (the default) |
| `check` | As `dirty`; then, holding the viewport, compares **every screen pixel** with the viewport (outside the cursor) and every cursor pixel with the cursor drawn once over the viewport. Anything wrong is counted, logged (`rdp check: N stale pixels in WxH at X,Y`, the first 8 of each kind) and repaired by a full redraw. Frames that copied nothing are compared once a second | Proving a case has no stale rectangles or cursor artefacts on hardware |
| `box` | One rectangle: the region's bounding box (exactly T08's box) | Measuring the improvement over T08 |
| `full` | All 96,000 pixels and the cursor, every frame | The simple, known-correct path, and the upper bound of the cost |

The panel shows the current mode's mean and worst present time (in `check`, the comparison's time and the stale count instead). The log gets a line per mode every 10 s while it is in use, and at the end one line for each mode used in the session:

```
rdp present dirty 2410 of 6020 frames, mean 212 us, max 3102 us, 3381 Kpx in 2603 rects
rdp present box   1980 of 4100 frames, mean 254 us, max 3480 us, 4120 Kpx in 1980 rects
rdp present full  3002 of 3002 frames, mean 1807 us, max 2510 us, 288192 Kpx in 3002 rects
rdp flush 13122 x, mean 250 us, max 260 us
rdp check 1802 x, mean 640 us: 0 stale pixels in 0 frames, 0 cursor pixels wrong in 0 frames
```

(Figures for illustration; the format is what the client writes.) `present` excludes the comparison in check mode; `rdp check` has its own time.

## Bitmap caching

Not enabled. The issue asks for caching only where the negotiated protocol and actual traces warrant it, and they do not yet:

- **Traces:** the T07 hardware runs against Windows 11 received **only bitmap updates**, 11 in 49 s idle and 36 in 23 s with Task Manager redrawing (352 rectangles), and no drawing orders ([T07](graphics-3ds.md#hardware-results)). That volume is small, and nothing yet says how much of it repeats.
- **Protocol:** offering bitmap cache v2 makes Windows send cached bitmaps with MemBlt orders, which the client would also have to advertise. FreeRDP's default cells hold 600, 600, 65,536, 4,096 and 2,048 entries of up to 64 × 64 pixels, filled as the host chooses: far more than the 3DS can hold. A cache here would need its own small cells, and every cell costs heap that T10–T12 also need.
- **Cost of decoding is unknown on hardware:** if `rx` busy stays low (the [T08 profile](desktop-3ds.md#profile) records it), bitmaps are cheap enough to resend.

The client now records what a cache could save. Every bitmap rectangle's compressed data is hashed (FNV-1a, with its size and depth) into a 1,024-entry direct-mapped table, about the size of the first two cells FreeRDP offers by default (600 entries each); a rectangle whose hash is already there is a **repeat**. At the end of each session:

```
rdp cache trace: 500 bitmap rects, 400 KB; 50 repeated a recent one (40 KB, 10% of bytes)
```

(For illustration.)

The table is small, so the count is a lower bound of what a large cache would catch, and a 32-bit hash can in principle call two different bitmaps equal (it only affects this count, never the screen). Hashing costs a few cycles per compressed byte, inside `paint`. **Rule for the next step:** if a logged run of the [procedure](#hardware-test-procedure) shows repeats above about a third of the bitmap bytes *and* `rx` busy above about 30 % during window drags or scrolling, add bitmap cache v2 with capped cells (a few hundred KB) as a follow-up, and compare the same procedure with and without it. Otherwise keep it off.

The glyph cache stays off for the same reason: Windows draws text as bitmaps without it, and the trace counts those too.

## Checks on Linux

### Host test of the presentation (committed)

[`tests/view-host/`](../tests/view-host) builds the real `rdp_view.c` and `rdp_region.c` for Linux with ASan and UBSan, against stand-ins for libctru, diag, platform and the backend's viewport, cursor and input calls, and drives scripted sessions. After **every frame** it compares the framebuffer (rotated, as on the 3DS) with an independent reference: the viewport with the cursor blended over it exactly once, at the screen pixel computed from the box filter's own block tables. `make -C tests/view-host` runs it; CI runs it on every push (`view-host` job in [`build.yml`](../.github/workflows/build.yml)).

| Part | What it does | Result |
| --- | --- | --- |
| `region` | 600 rounds of random rectangles, single pixels and a checkerboard against a brute-force pixel map: the rectangles cover exactly the region, never a pixel twice, never miss an added pixel; one rectangle alone is exact; bounds, pixel count, `contains` and `overlaps` agree | pass |
| `present` | 3,000 frames in each of the 4 modes and 5 layouts (400 × 240, 600 × 360 and 1200 × 720 scaled, 1024 × 768 letterboxed, 320 × 200 smaller than the screen): random updates from one pixel to the whole screen, host and Circle Pad pointer moves (including moves of a few pixels, so old and new places overlap), random cursor shapes up to 96 × 96 with translucent pixels and hotspots, hidden cursors, an update under the cursor in the same frame, the system keyboard and the HOME Menu drawing over the screen | **every frame exact** in all 20 runs; check mode reported nothing |
| `check` | Corrupts screen pixels nothing will redraw, then blends the cursor twice by hand | check mode reports each once and repairs it |
| `pointer` | A one-pixel cursor at every desktop column of every layout | always on the screen pixel that shows that desktop pixel |

To be sure it can fail, each fix was undone in turn and the test run again: T08's cursor rule, T08's pointer mapping, no redraw when an update touches the cursor, the old cursor place not restored, and no redraw after the HOME Menu each make it fail (between 10 and 21 failing checks each). T08's own `rdp_view.c`, built against the same test with an adapter for its box interface, is wrong in 1,046 to 2,205 of 3,000 frames in every run: mostly the double-blended cursor, plus the scaled cursor position and the missing redraw after the HOME Menu.

### Measured: pixels copied to the screen

The test also replays typical activity on a 400 × 240 desktop with the cursor on screen and counts what each mode copies. `T08` is T08's `rdp_view.c` itself; `box` reproduces its counts exactly.

| Activity | Frames | `full` | `T08` / `box` | `dirty` | dirty vs T08 |
| --- | --- | --- | --- | --- | --- |
| Caret blinking top left, clock bottom right | 600 | 57,696 Kpx | 939 Kpx | **102 Kpx** | **9.2 × fewer** |
| Typing a line of text | 600 | 57,696 Kpx | 108 Kpx | 108 Kpx | same |
| Dragging a 160 × 100 window | 200 | 19,296 Kpx | 3,385 Kpx | 3,380 Kpx | same |
| Scrolling a 320 × 180 area | 200 | 19,296 Kpx | 2,976 Kpx | 2,976 Kpx | same |
| Only the pointer moving | 300 | 28,896 Kpx | 227 Kpx | **192 Kpx** | 15 % fewer |

Dirty regions never copy more than T08's box, and copy far less when changes are apart: a blinking caret and a clock in opposite corners made T08 copy most of the screen twice a second. Against `full`, `dirty` copies between 6 and 565 times less. These are pixel counts, not times: the time per pixel on the ARM11 and the per-rectangle cost (`dirty` used more rectangles than `box`: 225 against 201 for the drag, 31 against 21 for the caret and clock) come from the hardware run. Copying is the largest part of `present`; the [T08 profile](desktop-3ds.md#profile) has the rest of the graphics path.

### Backend check against FreeRDP (not committed)

`rdp_graphics.c` and `rdp_region.c` were built for Linux against the pinned FreeRDP 3.32.2 reference build (`scripts/freerdp-reference-build.sh`) with ASan and UBSan and the same `-Wl,--wrap` flags, and driven through FreeRDP's own GDI: a context, `gdi_init()`, and 400 updates per session of random OpaqueRect, ScrBlt (scrolls) and uncompressed bitmap updates between BeginPaint and EndPaint, at 400 × 240, 600 × 360, 800 × 480, 1200 × 720, 1024 × 768 and 320 × 200, each followed by a resize. After every update (3,018 checks):

- the viewport matched the surface exactly at one to one, and an independent box filter of it within one RGB565 step when scaled;
- **every viewport pixel that changed was inside the changed region**: nothing a presenter could miss. Shortening the scaled rectangle by one pixel makes this fail;
- the cache trace counted the same bitmap sent twice in a row as two repeats of three rectangles, and a resize marked every tile.

The stand-ins and driver are not committed (they need the reference build). This is not a session with a host: the [T08 loopback check](desktop-3ds.md#desktop-loopback-check) covered that path, and it is unchanged apart from the region and the bitmap trace.

### 3DS build

`scripts/freerdp-3ds-build.sh` in `devkitpro/devkitarm` builds `3ds-rdp.3dsx` at **3,426,236 bytes** (5,332 more than before this change); `.bss` grows by 10.6 KB (the rectangle buffer and the trace table). No warnings from the client's own files. A plain `make` builds without FreeRDP (219,952 bytes).

## Hardware test procedure

The issue asks for a documented hardware test that reproduces each graphical case without stale rectangles or cursor artefacts, with a measured improvement or a reason to keep the simpler path.

1. Build with `scripts/freerdp-3ds-build.sh` (or download the `freerdp-3ds` CI artifact) and copy `3ds-rdp.3dsx` to `sdmc:/3ds/`. The top screen's status header shows `T09 dirty regions`.
2. Use the Windows host from T06–T08, NLA required, nothing changed. Connect at 400 × 240 as in T08.
3. **Check mode.** Press **SELECT**, then **X** until the last row says `X render check`, then **SELECT** to go back. The panel's fourth row now reads `check … stale 0`.
4. Work through each case for about 20 s, watching the screen and the `stale` count:
   - **Invalidation:** leave the desktop idle with the clock showing. Open Notepad and leave the caret blinking.
   - **Cursor:** rest the cursor on the blinking caret and over the clock for 10 s each (the T08 double-blend case: the cursor's shadow must not darken). Hover over text (I-beam), a window edge (resize arrows), a link or the Start button; move slowly and quickly; push it into each corner of the screen.
   - **Overlapping windows:** open File Explorer as well. Drag Notepad over it and back, slowly and quickly. Click each to bring it to the front. Minimise and restore one.
   - **Scrolling:** type or paste enough lines in Notepad to scroll; scroll with **L**/**R** (single notches and held) and by dragging the scroll bar with **A**.
   - **Text:** type two lines with **X**; select text by dragging with **A** held (the highlight follows); click elsewhere to clear it.
   - **Interruptions:** open the system keyboard with **X** and cancel it; press **HOME** and come back; close the lid for a few seconds and open it.
5. Connect again at **1200 × 720** (**→** four times on the harness screen; the mode is still `check`) and repeat the cursor and window cases. On the scaled desktop, hover over a one-pixel-wide target (a window border) and check the highlight appears when the cursor's tip is on it.
6. **Measurement.** Back at 400 × 240, in one session, do the same three activities in each of `dirty`, `box` and `full` (switch with **SELECT**, **X**, **SELECT**): 20 s idle with the caret blinking and the cursor resting, 20 s typing, 20 s dragging a window. Disconnect with **START**.
7. Optional: press **↑** on the harness screen (268 MHz, no L2) and repeat step 6.
8. Copy `diag.log` from `sdmc:/3ds/3ds-rdp/` and record below: every `rdp check` line, the `rdp present <mode>` summary lines, `rdp flush`, `rdp perf` lines during the drags, the `rdp profile` line and `rdp cache trace`. If anything looks wrong on the screen, photograph it and press **Y** for a snapshot.

**Pass:** no `rdp check:` fault lines and `0 stale pixels in 0 frames, 0 cursor pixels wrong in 0 frames` for every check-mode session, nothing wrong seen on the screen, and `dirty` no slower than `box` in mean `present`. If `dirty` is slower anywhere (more rectangles cost more than the pixels they save), the log says by how much, and `box` becomes the default until that is fixed.

## Hardware results

Not run yet.

| Item | Result |
| --- | --- |
| Console, CPU mode | |
| Windows edition and build | |
| Check mode, 400 × 240: stale and cursor faults per case | |
| Check mode, 1200 × 720 | |
| Anything wrong seen on the screen | |
| `present` mean / max, `dirty` vs `box` vs `full` (idle, typing, drag) | |
| Kpx and rectangles per mode | |
| `check` cost (mean) | |
| Same at 268 MHz | |
| `rx` busy during drags | |
| `rdp cache trace` | |
| Decision: keep `dirty` as default; bitmap cache yes / no | |

## Open items

- **The hardware run** above.
- **Bitmap cache:** decide from the run's `rdp cache trace` and `rx` figures ([rule](#bitmap-caching)).
- **Connection-thread copy:** overlapping rectangles in one update are still each copied from the surface into the viewport (and box-filtered when scaled). The `copy` timing shows whether that needs the same treatment.
- **Inverted pointer pixels:** draw monochrome pointers' invert pixels as true XOR against the desktop instead of FreeRDP's checkerboard.
- **Zoom and pan** (T10) will change the layout under the region; the region and the cursor mapping are in viewport pixels, so only the copy into the viewport changes.
