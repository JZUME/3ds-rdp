# T16 spike: RDP AVC420 on the New 3DS decoder (MVD)

**Issue:** [#16](https://github.com/soup-bowl/3ds-rdp/issues/16) · **Milestone:** C, optional follow-on · **Basis:** [technical-basis.md](technical-basis.md)

**Scope:** Find out whether the New 3DS H.264 decoder (MVD) can decode the AVC420 updates of the RDP graphics pipeline ([MS-RDPEGFX](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdpegfx/da5c75f9-cd99-450c-98c4-014a496942b0)) correctly and fast enough, and decide whether to integrate it. AVC444 is out of scope. The app is not changed: it still asks for classic graphics only ([T07](graphics-3ds.md)), and nothing in `source/` or the FreeRDP 3DS build is touched by this spike.

## Decision

**Defer.** Do not integrate AVC420 now. The hardware run ([run 2](#mvd-on-a-new-3ds)) answered the main question: MVD decodes RDP AVC420 updates quickly at 400 × 240 and 800 × 480 (a median of 4.6 and 9.4 ms an update at 268 MHz), but shows each picture one to three updates late, with errors that persist in part of the picture, and **crashes the whole console at 1200 × 720**. None of the [conditions](#conditions-to-revisit) is met. Revisit only if those three problems are each explained and fixed, and then against a Windows stream.

The issue's done condition is met except for one part: the decode result, latency and memory are measured on a New 3DS, but from AVC420 streams of FreeRDP's encoder, not Windows'. Given the results, a Windows capture would not change the decision, so it is left for a revisit. What the spike delivers:

- A **capture client** that records every graphics pipeline update a real RDP host sends, with its arrival time and FreeRDP's own decode time, and tools that split the AVC420 updates into H.264 streams, describe them, decode them with a desktop reference decoder and compare pictures.
- A **New 3DS test app** (`mvd-test.3dsx`) that decodes those streams on MVD one update at a time, as a client would, timing each stage at 268 and 804 MHz and saving pictures for the comparison.
- **Real AVC420 streams from an RDP server** (FreeRDP's shadow server, through its H.264 encoder) at 400 × 240, 800 × 480 and 1200 × 720, captured and decoded end to end on Linux ([results](#loopback-streams-freerdps-encoder)). They exercise the tools; they are not evidence about what Windows sends.

Why defer, beyond the hardware results:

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
| [`tests/avc420-host/avc420_capture.c`](../tests/avc420-host/avc420_capture.c) | `avc420-capture`: a FreeRDP client that decodes normally and records every surface command (codec, rectangles, the payload, when it reached the GDI, how long FreeRDP took over it) as one `.raw` file each, in the format of FreeRDP's `WITH_GFX_FRAME_DUMP`. FreeRDP's Sample client cannot do this: it turns client decoding off, so its GDI never sees a surface command |
| [`scripts/avc420-loopback.sh`](../scripts/avc420-loopback.sh) | A virtual X display with a scrolling terminal, the shadow server sharing it with AVC420 only, and the capture client connected for 12 s; then the extraction. Runs anywhere with Xvfb |
| [`scripts/avc420-extract.py`](../scripts/avc420-extract.py) | Keeps the AVC420 commands, strips the metablocks and writes `<name>-<n>.h264` and `<name>-<n>.idx` per surface and size; reports profile, level, size and crop, reference frames, CABAC or CAVLC, slices and IDR spacing, update sizes and rates, the region rectangles and QPs, and FreeRDP's decode time |
| [`tests/avc420-host/avc420_ref.c`](../tests/avc420-host/avc420_ref.c) | `avc420-ref`: the desktop reference. libavcodec on one thread, one update at a time; per-update decode time, whether each gave a picture at once, and the pictures `mvd-test` also saves (and the one before each) |
| [`tests/mvd-3ds/`](../tests/mvd-3ds/) | `mvd-test.3dsx`: decodes a chosen stream from `sdmc:/3ds/3ds-rdp/avc420/` (or all, smallest first) on MVD, one update at a time, into a linear RGB565 buffer at the coded size, fed as the Video player for 3DS feeds it (work buffer from `mvdstdCalculateBufferSize()`, parameter sets one call each, the rest of an update in one call; or one NAL unit a call; SEI units in or out); times copy, processing and render; logs MVD's status codes and linear memory; runs at 268 MHz, then 804 MHz + L2; writes `mvd-progress.txt` before every MVD call so a crash leaves its place behind |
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

**Not captured yet**, and only needed if MVD passes [stage 1](#hardware-test-procedure).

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

Run 2 below (New 2DS XL, MVD test 0.2.0, the loopback streams of the kit from commit `3b312e7`, whole access units, SEI sent):

| | 400 × 240 | 800 × 480 | 1200 × 720 |
| --- | --- | --- | --- |
| Stream | 77 updates, 1,879 KiB | 102 updates, 2,472 KiB | 104 updates, 2,325 KiB |
| Work buffer (calculated; the browser's default is 9,217K) | 2,793K | 9,191K | 10,339K |
| `mvdstdInit`; linear memory free after `mvdstdExit` | OK; 29,981K | OK; 29,419K | OK; then **the console crashed** |
| Updates with a picture / without / failed MVD calls | 76 / 1 (the first) / 0 | 101 / 1 (the first) / 0 | crashed in the `mvd` system module during the first update |
| Per update, 268 MHz: copy + process (no render was needed), µs: median / p95 / max | 4,564 / 14,246 / 15,738 | 9,371 / 23,333 / 36,346 | |
| Per update, 804 MHz + L2: same | 3,212 / 10,737 / 11,677 | 8,187 / 18,596 / 28,683 | |
| libavcodec on one 2.1 GHz desktop core, same stream: median / p95 / max | 1,682 / 8,881 / 13,144 | 1,911 / 11,487 / 22,352 | |
| Which picture MVD gave after updates 30, 60 (and 90) | 29, 57 | 29, 57, 89 | |
| Mean absolute luma error against the best-matching reference picture | 2.2–2.5 (of 255), most of it in the left fifth of the picture | 3.0–3.6, up to 18.7 in the left tenth | |
| Seen on the top screen (project owner) | Text, "not fully legible", a black border, no artefacts | Same | |

Stage 1 of the [procedure](#hardware-test-procedure) filled this table from the loopback streams. Stage 1 of the [procedure](#hardware-test-procedure) fills this table from the loopback streams.

**Run 1** (New 2DS XL, 268 MHz, 21 October 2026; `mvd-test.log` and a Luma crash dump posted by the project owner). The first test build: streams in directory order, so `loopback-1200x720` first (93 updates, coded 1200 × 720); the browser's default work buffer (9,217K); one NAL unit a call. `mvdstdInit` succeeded in 24 ms and took 9,222K of linear memory (28,481K free → 19,259K). Then the **console crashed in the MVD system module** (`mvd`, title 0004013000004102): a data abort on ARM11 core 1, a write through a null pointer (DFSR 0x805, FAR 0), with no further line in the log. It is not known which update or NAL unit triggered it. So MVD does not reject input it cannot handle: it can take the whole console down, which a client would have to rule out before ever using it.

The test then changed to what is known to work (the [Video player for 3DS](https://github.com/Core-2-Extreme/Video_player_for_3DS)'s use of MVD): a work buffer from `mvdstdCalculateBufferSize()` for the stream's level and size, parameter sets one call each and the rest of an update in one call, a render only when the process call has not written the picture already. It runs one chosen stream at a time, smallest first, can leave out SEI units or go back to one NAL unit a call, and writes what it is about to do to `mvd-progress.txt` before every MVD call, so a crash leaves its place behind.

**Run 2** (New 2DS XL, 21 October 2026; `mvd-test.log`, the decoded pictures, timings and a Luma crash dump posted by the project owner). The 0.2.0 test, fed as above.

- **MVD decodes RDP AVC420 at 400 × 240 and 800 × 480**: High profile, CABAC, three or four slices a picture, three reference frames, with no refused NAL unit. The picture for every update but the first came out of the process call itself; no render was needed. The first update (SPS, PPS, SEI and the IDR slices) returned `INCOMPLETEPROCESSING` and no picture: MVD wants its first picture fed twice, as the Video player for 3DS does.
- **It is fast enough to matter**: a median of 4.6 ms an update at 400 × 240 and 9.4 ms at 800 × 480, at 268 MHz without L2, against 15.6–18.9 ms mean for classic graphics at 1200 × 720 at that speed (T14). The CPU only copies the input; the time is MVD's.
- **It does not give the right picture.** After update 30 the picture is update 29's, after 60 it is 57's, after 90 it is 89's: MVD holds pictures back by one to three updates, which an RDP client cannot accept (each update must be shown before the frame is acknowledged). And even against the picture it matches best, a band at the left of the picture is wrong (up to 18.7 of 255 mean error in the left tenth at 800 × 480), which is the "not fully legible" text: errors that persist from update to update. Which conversion MVD uses cannot be judged until the pictures match.
- **1200 × 720 crashes the console**, with the calculated work buffer as well as with the default: the same data abort at the same place in the `mvd` module (PC 0x10f530, a write through a null pointer) during the first update. 1200 × 720 is one of the client's desktop sizes.

**Reading.** MVD can decode these streams, quickly, at the two smaller sizes; but as used here it shows each update late and not exactly, and it takes the console down at 1200 × 720 instead of reporting an error. The delay may come from MVD's output buffering (the stream's SPS says nothing about how many pictures a decoder may hold back, so it may hold as many as its reference buffer allows); the persistent errors and the crash have no known cause. Each would need its own experiment, and each one's answer depends on what Windows sends, which is still not known.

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

In two stages, so the Windows question is only asked if MVD passes the first:

1. **MVD on RDP streams from FreeRDP's encoder** (below). No Windows host and no PC tools are needed on the tester's side. These streams use High profile, CABAC and three or four slices per picture, which a fixed-function decoder may refuse. If MVD fails here (refused NAL units, wrong or late pictures, colours that cannot be fixed), the spike ends without a Windows run.
2. **Only if stage 1 passes: Windows' own stream.** The 3DS already connects and signs in to the Windows host, so the MVD test itself would connect, offer AVC420, and decode the updates on MVD as they arrive, saving them to the SD card. That needs FreeRDP's graphics-pipeline channel (`rdpgfx`, through `drdynvc`) in a 3DS build, which is also the first step any integration would take. The Linux capture client (`avc420-capture`) does the same job from a Linux PC.

### Stage 1

1. **Get the kit:** the `mvd-test-kit` artifact of the [MVD test kit workflow](../.github/workflows/mvd-test-kit.yml) on the pull request (or `./scripts/avc420-capture-build.sh` and `./scripts/mvd-test-kit.sh` on Linux). It holds `3ds/mvd-test.3dsx`, `3ds/3ds-rdp/avc420/loopback-<size>.h264` and `.idx` at 400 × 240, 800 × 480 and 1200 × 720, the stream reports, and a README.
2. **Copy** the kit's `3ds` folder onto the root of the New 3DS's SD card, merging it with the `3ds` folder there.
3. **Run** *3DS RDP MVD test* from the Homebrew Launcher. The top screen lists the streams, smallest first: choose one with **Up**/**Down** and press **A** (**X** runs them all). Each run goes at 268 MHz, then at 804 MHz + L2; the top screen shows every 30th picture (a terminal with scrolling text). Wait for `mvd: done`; **START** stops a stream that hangs. **Y** switches to one NAL unit a call, **B** leaves SEI units out.
4. **If the console crashes,** keep `sdmc:/3ds/3ds-rdp/mvd-progress.txt` (the next run overwrites it): its last line is the MVD call that crashed it. Then try that stream with **B**, and with **Y**.
5. **Send back** `mvd-test.log`, `mvd-progress.txt` and the whole `sdmc:/3ds/3ds-rdp/avc420/` folder (it now holds `.mvd.txt`, `.mvd-268.txt` and `.mvd.rgb565` beside each stream), and what the top screen showed.
6. **Analysis** (Linux): `tests/avc420-host/avc420-ref avc420/loopback-800x480` and `scripts/avc420-compare.py avc420/loopback-800x480` for each size; fill the [MVD table](#mvd-on-a-new-3ds) from the log (`mvd … init`, the two summary lines per run) and the comparison, and decide whether stage 2 is worth doing against the [conditions](#conditions-to-revisit).

## Files

| File | Purpose |
| --- | --- |
| `cmake/freerdp-avc420-capture.cmake` | Linux FreeRDP profile for the capture: graphics pipeline, H.264 through FFmpeg, shadow server |
| `scripts/avc420-capture-build.sh` | Builds it and the capture client |
| `scripts/avc420-loopback.sh` | Loopback capture from the shadow server |
| `scripts/mvd-test-kit.sh`, `.github/workflows/mvd-test-kit.yml`, `tests/mvd-3ds/README-kit.txt` | The MVD test kit: `mvd-test.3dsx` and the loopback streams at three sizes, laid out like the SD card |
| `scripts/avc420-extract.py` | Capture → `.h264` + `.idx`, and the stream report |
| `scripts/avc420-compare.py` | MVD pictures against the reference |
| `tests/avc420-host/` | `avc420-capture`, `avc420-ref` and the self-test |
| `tests/mvd-3ds/` | `mvd-test.3dsx`, the New 3DS decoder test |
