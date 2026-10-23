# How the client works

3DS RDP is a thin client on top of FreeRDP. FreeRDP and WinPR do the protocol: TLS, NLA, the connection sequence, decoding and the software GDI. The app supplies the 3DS side: the TCP connect, certificate decisions, the screens, input and the files on the SD card. How FreeRDP, WinPR and OpenSSL are built for the 3DS is in [porting.md](porting.md).

## Source layout

| Directory | What |
| --- | --- |
| `source/main.c` | Start-up, the main loop, exit |
| `source/rdp/` | The FreeRDP backend: `rdp_client.c` (entry point, settings, callbacks, connection thread), `rdp_session.c` (the session controller and its screens), `rdp_graphics.c` (classic graphics, the viewport), `rdp_pipeline.c` (the graphics pipeline), `rdp_view.c` (presentation and input on the main thread), `rdp_input.c` (the input queue), `rdp_layout.c` and `rdp_region.c` (scaling and dirty regions), `rdp_cert.c` and `rdp_trust.c` (certificates), `rdp_passwords.c` (saved password rules) |
| `source/ui/` | The lower screen: the tab bar and the Hosts, Keys, Pad, Touch, Logs and Settings tabs |
| `source/config/` | The files on the SD card: settings, profiles, known hosts, saved passwords, and the atomic write they all use |
| `source/platform/` | Console, screens, the CPU mode, the model and Wi-Fi bars, the console secret, the bounded TCP connect (`net.c`), the password keyboard wipe |
| `source/diag/` | The diagnostic log and its bounds |
| `include/` | Headers, by the same areas |
| `ports/` | The FreeRDP, WinPR and OpenSSL port ([porting.md](porting.md)) |
| `tests/` | Host tests, built and run on Linux ([building.md](building.md#host-tests)) |

## Threads

- **Main thread** (libctru priority 0x30): input, the lower screen, presenting the desktop, prompts. It never calls FreeRDP. Each frame it waits for VBlank.
- **Connection thread**: created with WinPR's `CreateThread` and a 256 KiB stack, so per-thread state is freed when it ends. It runs `freerdp_connect()` and the session loop, and is the only thread that touches FreeRDP or the GDI surface. It runs at pthread priority 0x3F, below the main thread, so presenting always preempts decoding.

They meet in three places, each under a lock:

- **Status:** the main thread reads a copy of the connection's state each frame (`rdp_get_status()`).
- **Viewport:** the connection thread writes the 400 × 240 viewport and its dirty region; the main thread takes them to present (`rdp_viewport_acquire()`).
- **Input:** the main thread queues events (`rdp_input.c`, 384 entries, consecutive pointer moves merged) and sets an event the session loop waits on with FreeRDP's handles. The connection thread sends everything queued before it processes what arrived. The same event carries zoom and pan requests.

Questions the connection thread needs answered (a certificate prompt) block it until the main thread has the user's decision.

Both threads run on core 0. The New 3DS's other cores are not used, and FreeRDP's own thread pools are turned off.

## A connection

1. **Profile and password.** The Hosts tab's profile gives host, port, user name and desktop size. The password is typed on the system keyboard before anything connects, or comes from a saved password ([security.md](security.md#saved-passwords)). `DOMAIN\user` sets the domain.
2. **TCP.** `rdpTransportIo.TCPConnect` is replaced with `net_tcp_connect()` (`source/platform/net.c`). The 3DS socket layer gives wrong answers to the usual checks for a non-blocking connect (`SO_ERROR` reads `EINPROGRESS` after the connection is up, `poll()` returns only at its timeout, and a refused connect never shows), so it decides by calling `connect()` again and peeking. A closed port is therefore reported as a timeout. The timeout is `timeout_ms` in `settings.cfg`.
3. **X.224 and TLS.** Only NLA is offered: TLS-only and RDP security are off, so a host that refuses NLA fails here and nothing is downgraded.
4. **Certificate.** FreeRDP checks the chain and name first; if that fails it calls `VerifyX509Certificate`, and the client decides ([security.md](security.md#certificates)).
5. **NLA.** CredSSP with SPNEGO, which offers only NTLMv2 (no Kerberos in the build).
6. **Connection sequence.** MCS, licensing, capability exchange and activation are FreeRDP's own code.
7. **Session.** Until **START**, the host ends it, or the connection drops.

Each stage is timed (`setup`, `tcp`, `x224`, `tls`, `nla`, `session`), and the furthest one reached says where a failure happened. A failed or ended connection is shown as a category the user can act on (Host name not found, Could not reach the host, Host would not use NLA, Wrong user name or password, SERVER CERTIFICATE CHANGED, Connection lost, ...), with FreeRDP's note and a hint (`rdp_client.c`, `rdp_failure`).

**A** on the outcome screen connects again. With a saved password, a **Connection lost** is retried on its own after 5, 10 and 20 s, three attempts at most; a refused password is never retried, since each attempt counts towards the host's lockout policy.

### Settings the client sets

The command-line parser is never used; `rdp_start()` sets FreeRDP's settings directly. The ones that matter beyond the obvious:

| Setting | Value | Why |
| --- | --- | --- |
| `NetworkAutoDetect`, `SupportHeartbeatPdu`, `SupportMultitransport` | off | Each one makes FreeRDP load `rdpdr`, which is not built |
| `MultitransportFlags` | 0 | Otherwise a host may send a multitransport request on a channel the client never joined, and the connection fails at capabilities exchange |
| `ConfigPath` | `/3ds/3ds-rdp` | No `sdmc:` prefix: WinPR's path helpers need a leading `/`. `HOME` is set too, because `freerdp_settings_new()` fails without one |
| `ClientHostname`, `ComputerName` | `3DS-RDP` | |
| `KeyboardLayout` | 0x0409 (US) | The keyboard sends scancodes for a US layout |
| `ThreadingFlags` | `THREADING_FLAGS_DISABLE_THREADS` | No decoder thread pools |
| `SynchronousDynamicChannels` | on | Pipeline messages are handled on the connection thread, so only one thread paints |

## Graphics

### Classic graphics

Every connection starts with classic graphics: 16 bpp, bitmap updates and seven drawing orders (DstBlt, PatBlt, ScrBlt, OpaqueRect, MultiOpaqueRect, LineTo, Polyline), no surface commands, no bitmap, glyph or offscreen caches, and pointer shapes up to 96 × 96. This is what Windows sends to a client that asks for little, and it keeps memory small. `rdp_graphics_settings()` sets it before connecting.

FreeRDP 3.32.2 copies the host's large pointer capability over the client's when it reads the Demand Active, so the client sets its own values back at the Confirm Active (`rdp_graphics_confirm_active()`), on every reactivation.

The host decides the desktop size; the client asks for one of 400 × 240, 600 × 360, 800 × 480, 1000 × 600 or 1200 × 720 (the screen's 5:3 shape) and follows whatever the host chooses, including a later resize. FreeRDP's software GDI paints into an RGB565 surface at the negotiated size. If the host chooses 32 bpp, the planar decoder is added after activation.

FreeRDP sets up every decoder before connecting, sized for the desktop. [Patch 0003](porting.md#freerdp-patches) leaves out the ones a classic 16 bpp session never uses, which keeps a 1200 × 720 session around 10 MB of heap instead of about 30.

### The graphics pipeline

GNOME Remote Desktop refuses a client without the graphics pipeline, 32 bpp and the `drdynvc` channel. It does so with a Deactivate All before the first Demand Active, which [patch 0004](porting.md#freerdp-patches) reports as `ERRINFO_SERVER_DENIED_CONNECTION`. Then:

- **On a New 3DS or New 2DS XL**, the client connects again at once with the pipeline, in a fresh context, with the same credentials and certificate decision. The host is remembered until the app exits, so the next connection offers the pipeline straight away. The session runs at 804 MHz with the L2 cache, whatever the Settings tab says, and the CPU goes back afterwards.
- **On an Old console**, it ends with "Host needs a New 3DS".

With the pipeline, FreeRDP's GDI (`libfreerdp/gdi/gfx.c`) decodes into 32 bpp surfaces and copies the changed parts into the same RGB565 surface at each End Frame, so everything after that is shared with classic graphics. AVC is never advertised (the build has no H.264 decoder), so hosts send RemoteFX progressive. Progressive and RemoteFX are set up when the channel opens; planar and ClearCodec only at their first command. Progressive keeps about 75 KB for each 64 × 64 tile the host has sent: about 17 MB at 1200 × 720, which fits in a New console's 90 MB heap.

GNOME Remote Login redirects the connection after its login screen; FreeRDP reconnects with RDSTLS through the same callbacks, and the client frees the bitmap decoders FreeRDP sets up again for the new connection.

### Surface to viewport

At each update's `EndPaint`, the connection thread copies the painted rectangles from the surface into the **viewport**, a static 400 × 240 RGB565 buffer laid out like the 3DS framebuffer, and adds them to the viewport's dirty region. How the desktop maps into the viewport is the **layout** (`rdp_layout.c`):

- **Fit** (default): a desktop larger than the screen is scaled down by the same factor both ways until it fits, and centred. Each screen pixel is the average of the block of desktop pixels it covers (a box filter, with tables made once per size and no division per pixel), so thin lines and text stay visible.
- **1:1**: a 400 × 240 window of the desktop. The window follows the pointer: when the pointer comes within 64 pixels of the left or right edge or 40 of the top or bottom, the window moves to keep it there, up to the desktop's edge.

**Y** on the desktop switches. A zoom or pan is applied by the connection thread between updates (only it may read the surface), which then refills the whole viewport.

### Viewport to screen

The libctru console has the top screen in RGB565 with single buffering, so `rdp_view.c` copies straight into the framebuffer (rotated: 240 pixels a column) and `gfxFlushBuffers()` makes it visible. No GPU.

What changed is tracked as a **dirty region** (`rdp_region.c`): one bit per 8 × 8 tile (50 × 30 tiles, a 64-bit word a row) and the exact bounding box of what was added. Each frame the region becomes non-overlapping rectangles and only those are copied. It is a fixed 248 bytes and never overflows.

The cursor is drawn over the screen after the copy, with its alpha. A translucent pixel blended twice comes out darker, so the cursor is drawn only when it moved or changed, or when a copied pixel touched it, and then it is restored and drawn exactly once. When the desktop is scaled, it is drawn on the screen pixel whose block holds the pointer's desktop pixel, the same mapping the box filter uses. The whole screen is redrawn after the HOME Menu, sleep, the system keyboard or the status screen.

**X** on the status screen cycles four render modes for diagnosis: `dirty` (default), `check` (dirty, then every screen pixel compared with the viewport; stale pixels are counted, logged and repaired), `box` (one bounding box a frame) and `full` (everything, every frame).

## Input

| 3DS | Remote desktop |
| --- | --- |
| Circle Pad | Pointer, relative with a squared response and a dead zone; in desktop pixels, scaled so it crosses the screen in the same time at every size |
| **A** / **B** | Left / right button, held while held |
| **L** / **R** | Wheel, repeating after 400 ms |
| D-pad | Arrow keys, repeating like a PC keyboard |
| **X** | System keyboard; the text is sent as Unicode key events, a new line as Enter. Never logged |
| **Y** | Fit or 1:1 |
| **SELECT** | Status screen and back |
| **START** | Disconnect |

The lower screen has tabs (`source/ui/`): **Hosts**, **Settings** and **Logs** while choosing a host; **Keys**, **Pad**, **Touch** and **Logs** during a connection.

- **Keys**: a US ANSI keyboard on two pages (main block; function and navigation keys) sending scan code set 1, with FreeRDP's extended flag where needed. Shift, Ctrl, Alt and Win are sticky: one touch latches until the next key or click, a second locks, a third releases. Characters depend on the host's keyboard layout, as with a physical US keyboard; **X** sends Unicode and does not.
- **Pad**: a trackpad over **Left** and **Right** buttons. Slide to move (faster strokes move further), tap to click, slide from a button to drag.
- **Touch**: the top screen copied at four fifths; a touch points at what it shows, a tap clicks, a slide drags, a 600 ms hold right-clicks, and at 1:1 holding at an edge moves the window.

Every button and key is released exactly once: when the stylus lifts, when the tab changes, when the desktop is hidden, when the system keyboard opens and when the session ends. **A**/**B** and the stylus are separate holders of the same button, so the host sees one press while either holds it.

## Diagnostics

With **Logging** on (Settings tab, off by default), `diag.log` and FreeRDP's `rdp-wlog.log` are written to `sdmc:/3ds/3ds-rdp/`. What they hold and how they are bounded is in [security.md](security.md#logs-and-snapshots).

- **Header**: version, console model, CPU mode, Wi-Fi bars, heap limit.
- **Each connection**: every stage with its time, the certificate decision, the negotiated protocol, size and depth, the heap at start, peak and end, and the outcome.
- **During a session, every 10 s**: the connection thread's busy share and the time in decode, colour conversion (FreeRDP's image copies, wrapped at link time) and copy; the main thread's present and flush times; input-to-screen latency for clicks and key presses; for the pipeline, frames, commands and decode times per codec.
- **At the end**: two `rdp matrix` lines (four with the pipeline) with what a [compatibility](compatibility.md) row needs, and every non-zero FreeRDP update counter.
- **Bitmap repeats** (`rdp cache trace`): how much bitmap data repeated recently, which is what a bitmap cache could save. It has been 2–16 % so far, too little to justify one.

**Y** on the status screen, with Logging on, writes `desktop.bmp`, `viewport.bmp` and `pointer.bmp`: the client's decoded output.

The **Logs** tab shows a session panel (size, updates, pointer, timings, latency, heap, CPU) above the log.
