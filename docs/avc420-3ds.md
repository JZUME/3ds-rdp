# T16 spike: RDP AVC420 on the New 3DS decoder (MVD)

**Issue:** [#16](https://github.com/soup-bowl/3ds-rdp/issues/16) · **Milestone:** C, optional follow-on · **Basis:** [technical-basis.md](technical-basis.md)

**Scope:** Find out whether the New 3DS H.264 decoder (MVD) can decode the AVC420 updates of the RDP graphics pipeline ([MS-RDPEGFX](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdpegfx/da5c75f9-cd99-450c-98c4-014a496942b0)) correctly and fast enough, and decide whether to integrate it. AVC444 is out of scope. The app is not changed: it still asks for classic graphics only ([T07](graphics-3ds.md)), and nothing in `source/` or the FreeRDP 3DS build is touched by this spike.

## Decision

**Defer.** Do not integrate AVC420 now. Revisit only when the [hardware run](#hardware-test-procedure) has been done against a Windows capture and meets every [condition](#conditions-to-revisit).

This spike delivers the tools for the measurement and the first half of the evidence. The issue's done condition (decode result and memory and latency measured on a New 3DS, from a Windows stream) is **not met yet**: no MVD run has happened and no Windows stream has been captured. What exists:

- A **capture client** that records every graphics pipeline update a real RDP host sends, with its arrival time and FreeRDP's own decode time, and tools that split the AVC420 updates into H.264 streams, describe them, decode them with a desktop reference decoder and compare pictures.
- A **New 3DS test app** (`mvd-test.3dsx`) that decodes those streams on MVD one update at a time, as a client would, timing each stage at 268 and 804 MHz and saving pictures for the comparison.
- **Real AVC420 streams from an RDP server** (FreeRDP's shadow server, through its H.264 encoder) at 400 × 240, 800 × 480 and 1200 × 720, captured and decoded end to end on Linux ([results](#loopback-streams-freerdps-encoder)). They exercise the tools; they are not evidence about what Windows sends.

Why defer even before the hardware numbers are in:

1. **The classic path already works and is cheap.** At 1200 × 720 and 268 MHz without L2, classic graphics decode in 15.6–18.9 ms per update on average (149 ms for a full-screen repaint), with the connection thread at most 38 % busy in any 10 s and the session peaking at 10.7 MB of a 90 MB heap ([T14 run 2](compatibility-3ds.md#run-2)). The comparison has to beat that, not a blank.
2. **AVC420 does not come alone.** It only travels inside the graphics pipeline (the `rdpgfx` dynamic channel, through `drdynvc`), which this build leaves out ([T03](freerdp-audit.md#selected-feature-switches)). A client with the pipeline has to handle the server's other pipeline codecs and its surface, cache and solid-fill commands as well; which codecs Windows actually mixes in when the client offers AVC420 is the first thing the [Windows capture](#windows-streams) shows. FreeRDP sets up the pipeline's decoders for the desktop size whenever the pipeline is on; at 800 × 480 progressive alone was 3.6 MB and ClearCodec 1.9 MB ([T05](freerdp-3ds.md#hardware-results)), which is why patch 0003 drops them while the pipeline is off.
3. **Two paths, not one.** MVD is New 3DS only. Old-class consoles would keep the classic path, so AVC420 adds a second graphics path to keep correct, not a replacement.
4. **Colour.** FreeRDP converts AVC420 to RGB with BT.709 full-range coefficients (403, 48, 120 and 475 over 256, `libfreerdp/primitives/prim_internal.h`). If MVD's built-in conversion is another (BT.601 limited range is the usual one for video), its RGB565 output is visibly wrong: on the self-test pattern the two differ by about 20 dB PSNR. Then MVD would have to output YUV and the colour conversion move to the CPU or the GPU, which takes away much of the saving. The comparison measures this.

## AVC420 in the graphics pipeline

A Wire To Surface 1 PDU with codec `RDPGFX_CODECID_AVC420` (0x000B) carries an `RDPGFX_AVC420_BITMAP_STREAM` (MS-RDPEGFX 2.2.4.4):

| Field | Size | Meaning |
| --- | --- | --- |
| `numRegionRects` | 4 bytes | How many rectangles follow |
| `regionRects` | 8 bytes each | The parts of the surface this update changes (left, top, right, bottom) |
| `quantQualityVals` | 2 bytes each | Per rectangle: QP (6 bits) and a progressive flag, then a quality value |
| `avc420EncodedBitstream` | the rest | One H.264 access unit (Annex B, start codes) in YUV 4:2:0 |

The H.264 picture covers the whole surface; the client decodes all of it but copies only the region rectangles into the surface (`avc420_decompress()` in `libfreerdp/codec/h264.c` converts only those). So a client on MVD decodes whole pictures and composites rectangles, and every update must produce its own picture at once: the decoder may not hold a picture back.

## Tools

| Path | What it does |
| --- | --- |
| [`scripts/avc420-capture-build.sh`](../scripts/avc420-capture-build.sh) | Builds the pinned FreeRDP for Linux with [`cmake/freerdp-avc420-capture.cmake`](../cmake/freerdp-avc420-capture.cmake): the minimal profile plus the graphics pipeline and H.264 through FFmpeg, shared, and the X11 shadow server. Then builds the capture client against it. Upstream is not modified |
| [`tests/avc420-host/avc420_capture.c`](../tests/avc420-host/avc420_capture.c) | `avc420-capture`, for Linux and Windows: a FreeRDP client that decodes normally and records every surface command (codec, rectangles, the payload, when it reached the GDI, how long FreeRDP took over it) as one `.raw` file each, in the format of FreeRDP's `WITH_GFX_FRAME_DUMP`, and writes the AVC420 updates as `.h264` + `.idx` streams ready for the 3DS itself. Its session has no window, so by default it acts as a user for 75 s with keystrokes. FreeRDP's Sample client cannot do this: it turns client decoding off, so its GDI never sees a surface command. An update that does not decode is recorded anyway and the session goes on |
| [`scripts/avc420-capture-windows.sh`](../scripts/avc420-capture-windows.sh) | Cross-compiles OpenSSL, FreeRDP (static, H.264 through Media Foundation, [`cmake/freerdp-avc420-capture-windows.cmake`](../cmake/freerdp-avc420-capture-windows.cmake)) and the capture client with MinGW-w64 into one `avc420-capture.exe`, zipped with `capture-windows.bat` (the three sizes in a row) and a README: a stock Windows machine needs nothing installed. Also a CI artifact |
| [`scripts/avc420-loopback.sh`](../scripts/avc420-loopback.sh) | A virtual X display with a scrolling terminal, the shadow server sharing it with AVC420 only, and the capture client connected for 12 s; then the extraction. Runs anywhere with Xvfb |
| [`scripts/avc420-extract.py`](../scripts/avc420-extract.py) | Keeps the AVC420 commands, strips the metablocks and writes `<name>-<n>.h264` and `<name>-<n>.idx` per surface and size; reports profile, level, size and crop, reference frames, CABAC or CAVLC, slices and IDR spacing, update sizes and rates, the region rectangles and QPs, and FreeRDP's decode time |
| [`tests/avc420-host/avc420_ref.c`](../tests/avc420-host/avc420_ref.c) | `avc420-ref`: the desktop reference. libavcodec on one thread, one update at a time; per-update decode time, whether each gave a picture at once, and the pictures `mvd-test` also saves (and the one before each) |
| [`tests/mvd-3ds/`](../tests/mvd-3ds/) | `mvd-test.3dsx`: decodes every stream in `sdmc:/3ds/3ds-rdp/avc420/` on MVD, each NAL unit with a 3-byte start code from linear memory, one render per update into a linear RGB565 buffer at the coded size; times the copy, the NAL processing and the render; logs MVD's status codes, linear memory before and after `mvdstdInit` (which takes a 9.0 MB work buffer, `MVD_DEFAULT_WORKBUF_SIZE`); runs at 268 MHz, then 804 MHz + L2 |
| [`scripts/avc420-compare.py`](../scripts/avc420-compare.py) | PSNR of MVD's pictures against the reference: finds which YUV→RGB conversion and channel order MVD uses, flags pictures that match the update before (MVD one update late), and measures MVD's colours against FreeRDP's BT.709 full range |
| [`tests/avc420-host/selftest.py`](../tests/avc420-host/selftest.py) | `make -C tests/avc420-host`, also in CI: a libx264 pattern at 1000 × 600 (coded 1008 × 608) wrapped as AVC420 updates, through the extraction, the reference decoder and the comparison (exact, a different conversion, and one update late) |

## Results

### Loopback streams (FreeRDP's encoder)

Linux, 21 October 2026: Intel Xeon at 2.1 GHz (4 vCPUs), FFmpeg 6.1.1, FreeRDP 3.32.2 (the pinned commit) shadow server on Xvfb with libx264 r3108, `scripts/avc420-loopback.sh` at three desktop sizes. The workload is a terminal: 100 lines scrolling in at about 25 a second, a 2 s pause, then four screens of colour listings.

| | 400 × 240 | 800 × 480 | 1200 × 720 |
| --- | --- | --- | --- |
| Commands captured | 80 AVC420, nothing else | 102 AVC420, nothing else | 92 AVC420, nothing else |
| Updates per second (over the capture) | 8.9 (8.9 s) | 11.0 (9.2 s) | 10.3 (8.8 s) |
| SPS | High, level 3.2, 4:2:0 8-bit, coded = shown size | same | same |
| Reference frames; POC; entropy coding | 3; type 2; CABAC | same | same |
| Slices per update | 3 | 4 | 4 |
| Slice types | 9 I, 231 P | 12 I, 396 P | 12 I, 356 P |
| IDR updates | 2 (the first and the 77th) | 2 (1st, 99th) | 2 (1st, 89th) |
| Bytes per update: median / p95 / max | 23,081 / 57,893 / 61,805 | 10,953 / 94,774 / 130,235 | 15,311 / 110,540 / 146,529 |
| Region rectangles per update: median (max) | 28 (28) | 56 (84) | 56 (84) |
| Area in the rectangles: median | 100 % | 59.7 % | 26.5 % |
| QP in the metablock | 0 in every rectangle | same | same |
| FreeRDP's GDI per update (decode, BT.709 conversion of the rectangles, copy), µs: median / p95 / max | 3,496 / 7,645 / 9,112 | 2,516 / 13,569 / 18,485 | 3,303 / 16,377 / 22,922 |
| libavcodec, one thread, decode only, µs: median / p95 / max | 2,256 / 7,709 / 8,348 | 1,470 / 10,962 / 15,356 | 2,619 / 15,118 / 18,198 |
| Updates without their picture at once | 0 | 0 | 0 |
| Reference decoder peak RSS | 24.5 MB | 28.0 MB | 34.7 MB |

**Reading.**

- **The capture path works end to end on a real RDP connection**: capability exchange with AVC420 only, Reset Graphics, Create Surface, then nothing but AVC420 updates from this server, every one parsed, extracted and decoded with no errors and no picture held back.
- **FreeRDP's encoder is not a friendly stream for a fixed-function decoder**: High profile, CABAC, three reference frames and three or four slices per picture (libx264 with `sliced_threads`, one slice per encoder thread, so it depends on the server's CPU). Whether MVD takes High profile, CABAC and several slices per picture is one of the [hardware questions](#what-the-hardware-run-must-answer); a Windows host encodes differently and has to be captured.
- **Update sizes are bursty**: a few kilobytes while text scrolls, up to 130–147 KB when a whole screen of text changes. On the desktop even the worst update decodes in under 23 ms, on a 2.1 GHz core.
- **The rectangles matter**: at 1200 × 720 a typical update changed a quarter of the picture in 56 rectangles. MVD renders the whole picture every time; the client would then copy only those rectangles, like `dirty` presenting does now ([T09](dirty-regions-3ds.md)).

### Windows streams

**Not captured yet.** The [procedure](#hardware-test-procedure) records these with `avc420-capture` against the Windows 11 host from T05–T14.

| | 400 × 240 | 800 × 480 | 1200 × 720 |
| --- | --- | --- | --- |
| Windows edition, build; H.264 policies (see step 2) | | | |
| Does the host accept the size with the pipeline on? | | | |
| Codec mix (AVC420, planar, ClearCodec, progressive, solid fill, cache…) per activity | | | |
| SPS: profile, level, coded and shown size, reference frames, CABAC | | | |
| Slices per update; IDR spacing | | | |
| Bytes per update: median / p95 / max; updates per second | | | |
| Region rectangles per update; area | | | |
| FreeRDP's GDI per update (desktop) | | | |
| libavcodec per update (desktop) | | | |

### MVD on a New 3DS

**Not run yet.**

| | 400 × 240 | 800 × 480 | 1200 × 720 |
| --- | --- | --- | --- |
| Console, model | | | |
| `mvdstdInit` result; linear memory before / after; after `mvdstdExit` | | | |
| Updates decoded / rendered / NAL failures (status codes) | | | |
| Per update, 268 MHz: copy + process + render, µs: median / p95 / max | | | |
| Per update, 804 MHz + L2: same | | | |
| Pictures one update late (`avc420-compare.py`) | | | |
| PSNR against the reference (worst); MVD's conversion and channel order | | | |
| PSNR against FreeRDP's BT.709 full-range colours (worst) | | | |

The loopback streams can go through the same run first: they show whether MVD takes High profile, CABAC and several slices at all, before a Windows stream is available.

### Self-test (tools only)

`make -C tests/avc420-host`: a libx264 test pattern at 1000 × 600, 61 updates. The extraction reads coded 1008 × 608 cropped to 1000 × 600 and every update; the reference decoder decodes all of them with a picture each time; the comparison finds an exact match where there is one, measures a BT.601 limited-range picture against FreeRDP's BT.709 full range (about 20 dB apart on this pattern), and flags pictures shown one update late. A generic H.264 stream says nothing about RDP or MVD; this only keeps the tools honest.

## What the hardware run must answer

1. **Does MVD decode the stream at all?** Profile and entropy coding (High, CABAC), several slices per picture, three reference frames, the desktop sizes (all multiples of 16 so far; a cropped size such as 1000 × 600 is not), and IDR updates that are tiny when the screen is flat. `mvd-test` logs every NAL unit MVD refuses and the status codes it returns.
2. **Is it correct, update by update?** Each update must give its own picture at once: any picture that matches the update before is a failure for RDP, where the client acknowledges each frame. PSNR against libavcodec should be high (near-identical decoders); a low value with the right conversion means wrong pictures.
3. **Are the colours right?** `avc420-compare.py` names the conversion MVD applies. Anything but BT.709 full range needs YUV output (`MVD_OUTPUT_YUYV422`) and a conversion elsewhere, which this test does not yet time.
4. **How long?** Copy, NAL processing and render per update, at 268 MHz and at 804 MHz + L2, against the classic path's `paint` (15.6–18.9 ms mean at 1200 × 720, 268 MHz) and against the updates' arrival rate (about 10 a second while scrolling, here).
5. **How much memory?** `mvdstdInit` takes its work buffer from linear memory, plus the output picture (1.6 MB at 1200 × 720 in RGB565) and the input buffer (1 MB here). Record linear memory before, during and after, and the heap.

## Conditions to revisit

Integration is worth a design only if **all** of these hold:

- MVD decodes Windows' AVC420 updates at 400 × 240 to 1200 × 720 with no refused NAL units and every picture on time (none late), with PSNR against libavcodec high enough that no difference is visible.
- Its colours match FreeRDP's to the same standard, or a YUV-output path with a CPU or GPU conversion is measured and still pays.
- Per update, MVD plus copying the region rectangles is clearly cheaper than the classic path on the same activities, at 268 MHz.
- The Windows capture shows what else the pipeline brings (the codec mix), and those codecs are measured on the 3DS for memory and time: integration means the pipeline, not just MVD.
- The memory (work buffer, pictures, the pipeline's own decoders) fits beside a session with room to spare.

If they hold, the integration is a separate task: the `rdpgfx` channel in the 3DS build, a pipeline surface backed by MVD for AVC420, the other codecs the capture shows, frame acknowledgement, and the classic path kept for Old consoles and as a fallback.

## Hardware test procedure

What runs where:

| Step | Where | Needs |
| --- | --- | --- |
| Capture | Any machine that reaches the Windows host: a stock Windows 10 or 11 PC, or Linux | Windows: the `avc420-capture-windows` zip (CI artifact of [.github/workflows/avc420-capture-windows.yml](../.github/workflows/avc420-capture-windows.yml), or `scripts/avc420-capture-windows.sh`), nothing installed. Linux: `scripts/avc420-capture-build.sh` |
| MVD run | The New 3DS | `mvd-test.3dsx` (CI artifact `mvd-test`, or `make -C tests/mvd-3ds`) |
| Report, reference decode, comparison | Linux (or this repository's maintainers, from the files sent back) | Python 3, FFmpeg headers: `make -C tests/avc420-host` |

1. **On the Windows host,** note the edition and build (`winver`), and the two group policies under *Computer Configuration → Administrative Templates → Windows Components → Remote Desktop Services → Remote Desktop Session Host → Remote Session Environment*: *Prioritize H.264/AVC 444 graphics mode for Remote Desktop Connections* and *Configure H.264/AVC hardware encoding for Remote Desktop Connections*. Leave them as they are for the first capture.
2. **Capture.** On Windows, unzip the capture zip and double-click `capture-windows.bat`; give the host and user name, then the password and the certificate answer (Y) for each of the three sessions (400 × 240, 800 × 480, 1200 × 720). On Linux:

   ```sh
   tests/avc420-host/avc420-capture --out capture-800x480 --name win800x480 \
     /v:HOST /u:USER /cert:tofu /gfx:AVC420 /size:800x480 /bpp:32
   ```

   and the same for the other sizes. The capture's session has no window, so it acts as a user itself for 75 s (Win+R, a Command Prompt, typed lines, `dir /s` scrolling for 12 s, the window maximised, restored and snapped left and right, then closed; `activity.txt` has the times), and nobody may use the account meanwhile: Windows moves a signed-in session to the capture and back afterwards. `--no-activity --seconds N` captures without it. Each `capture-<size>` folder has `summary.txt` (the codec mix), `streams/` (`.h264` and `.idx` per surface and size, the files `avc420-extract.py` would write) and `raw/` (every surface command). Keep streams under about 30 MB each: `mvd-test` loads a whole stream into the heap.
3. **On the 3DS:** copy every `capture-*/streams/*.h264` and `.idx` (and, if wanted, the loopback ones from `.freerdp/avc420/loopback*/`, renamed apart) to `sdmc:/3ds/3ds-rdp/avc420/`, and `mvd-test.3dsx` to `sdmc:/3ds/`. Start it from the Homebrew Launcher, press **A**, and wait for `mvd: done` (**START** stops a stream early). The top screen shows every 30th picture: note whether it looks like the desktop and how the colours look.
4. **Send back** (or keep, on Linux): the `capture-*` folders, `sdmc:/3ds/3ds-rdp/mvd-test.log`, and `sdmc:/3ds/3ds-rdp/avc420/*.mvd*`, with the Windows edition, build and policy states.
5. **Analysis, on Linux:** for each stream, `scripts/avc420-extract.py --out streams --name win800x480 capture-800x480/raw` (the report for the [Windows table](#windows-streams); its `.h264` and `.idx` are identical to the capture's), `tests/avc420-host/avc420-ref streams/win800x480-0`, the 3DS's `.mvd*` files copied into `streams/`, then `scripts/avc420-compare.py streams/win800x480-0`. Fill the [MVD table](#mvd-on-a-new-3ds) from the log (`mvd … init`, the two summary lines per run) and the comparison.
6. **Decide** against the [conditions](#conditions-to-revisit) and record the result here. If time allows, repeat 800 × 480 with *Prioritize H.264/AVC 444 graphics mode* enabled: it can change what Windows sends to an AVC420-only client.

## Files

| File | Purpose |
| --- | --- |
| `cmake/freerdp-avc420-capture.cmake` | Linux FreeRDP profile for the capture: graphics pipeline, H.264 through FFmpeg, shadow server |
| `scripts/avc420-capture-build.sh` | Builds it and the capture client |
| `cmake/freerdp-avc420-capture-windows.cmake`, `scripts/avc420-capture-windows.sh`, `.github/workflows/avc420-capture-windows.yml` | The capture client as one Windows `.exe` (MinGW-w64, static, Media Foundation), zipped with `capture-windows.bat` and a README |
| `scripts/avc420-loopback.sh` | Loopback capture from the shadow server |
| `scripts/avc420-extract.py` | Capture → `.h264` + `.idx`, and the stream report |
| `scripts/avc420-compare.py` | MVD pictures against the reference |
| `tests/avc420-host/` | `avc420-capture` (Makefile on Linux, CMakeLists.txt for the Windows build), `avc420-ref`, the self-test, and the Windows zip's `capture-windows.bat` and README |
| `tests/mvd-3ds/` | `mvd-test.3dsx`, the New 3DS decoder test |
