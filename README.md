# 3DS RDP

Native Homebrew RDP client for Nintendo 3DS. Direct connection to a stock Microsoft RDP host, including Network Level Authentication, is the project go/no-go condition. See [docs/technical-basis.md](docs/technical-basis.md).

This repository currently contains the T01 bootstrap (a `devkitARM` / `libctru` application that builds a `.3dsx`, shows a top-screen status display and shuts down cleanly) and the T02 network harness, a TCP probe with stage-by-stage diagnostics (since removed; its bounded connect is what the RDP client uses). The pinned upstream versions and the minimal FreeRDP/WinPR profile are recorded in [docs/freerdp-audit.md](docs/freerdp-audit.md) (T03). WinPR (FreeRDP's platform layer) and OpenSSL cross-build for the 3DS and link into a separate primitives test `.3dsx` (T04, [docs/winpr-3ds.md](docs/winpr-3ds.md)). The FreeRDP core now cross-builds too and links into the app, which can run an RDP probe through TCP, X.224 and TLS up to the NLA credential request (T05, [docs/freerdp-3ds.md](docs/freerdp-3ds.md)), and now through NLA with a typed user name and password into an RDP session (T06, [docs/nla-3ds.md](docs/nla-3ds.md)) that receives classic graphics updates into a bounded surface (T07, [docs/graphics-3ds.md](docs/graphics-3ds.md)), shows the desktop on the top screen and takes pointer and keyboard input from the 3DS buttons (T08, [docs/desktop-3ds.md](docs/desktop-3ds.md)), and updates the screen from dirty regions with a checked cursor path (T09, [docs/dirty-regions-3ds.md](docs/dirty-regions-3ds.md)). A desktop larger than the screen can be shown whole or one to one, with the view following the pointer (T10, [docs/zoom-3ds.md](docs/zoom-3ds.md)). The lower screen has a PC keyboard with sticky modifiers, and the log on a second tab (T12, [docs/keyboard-3ds.md](docs/keyboard-3ds.md)), and a trackpad and a direct-touch copy of the top screen for the pointer (T11, [docs/touch-3ds.md](docs/touch-3ds.md)). Connection profiles (host, port, user, desktop size; never a password) are kept on a Hosts tab, certificate decisions can be saved and a changed certificate is refused, and a failed connection says why in plain words (T13, [docs/profiles-3ds.md](docs/profiles-3ds.md)). Which Windows hosts and consoles the client is known to work with, what was measured on each and how to test the rest are in the compatibility matrix (T14, [docs/compatibility-3ds.md](docs/compatibility-3ds.md)). Whether the New 3DS hardware H.264 decoder could take RDP's AVC420 updates instead is a spike with its own capture tools and a New 3DS test app; the decision so far is to defer it (T16, [docs/avc420-3ds.md](docs/avc420-3ds.md)). FreeRDP is not vendored: the build scripts fetch the pinned upstream and apply the patches in `ports/`.

## Prerequisites

- [devkitPro pacman](https://devkitpro.org/wiki/devkitPro_pacman)
- The `3ds-dev` package group (`devkitARM`, `libctru`, `3dstools`)
- GNU Make

Install on Debian/Ubuntu:

```sh
wget -U "dkp-apt" https://apt.devkitpro.org/install-devkitpro-pacman
chmod +x ./install-devkitpro-pacman
sudo ./install-devkitpro-pacman
sudo dkp-pacman -S --noconfirm 3ds-dev
source /etc/profile.d/devkit-env.sh
```

Current toolchain notes and a place to paste package versions are in [docs/toolchain.md](docs/toolchain.md).

## GitHub Codespaces

The repo includes a [devcontainer](.devcontainer/devcontainer.json) based on the same `devkitpro/devkitarm` image used by CI. Open a codespace on this branch to verify a `.3dsx` build without installing the toolchain locally:

- On GitHub: **Code → Codespaces → Create codespace on this branch**
- Direct link (replace the ref if needed): https://codespaces.new/soup-bowl/3ds-rdp

On first start, `postCreateCommand` prints toolchain versions and runs `make`. After that, `make` in the terminal rebuilds `3ds-rdp.3dsx`. Download that file from the codespace and copy it to `sdmc:/3ds/` on a console.

The container runs as root because that is how the official image ships `/opt/devkitpro`. It does not call `dkp-pacman` at create time, so Codespaces is not blocked by pkg.devkitpro.org 403s.

## Build

```sh
make
```

That produces `3ds-rdp.3dsx` (and `3ds-rdp.elf` / `3ds-rdp.smdh`) in the repository root, **without** FreeRDP: the RDP probe is disabled in this build. For the full client use the FreeRDP 3DS cross-build below.

```sh
make clean              # remove build outputs
make toolchain-info     # print compiler and dkp package versions
make -C tests/view-host # host test of the desktop presentation (Linux, any C compiler)
make -C tests/config-host # host test of profiles and certificate decisions (Linux, needs libssl-dev)
```

The version the app shows (top screen, **Settings**, the log banner) is the short commit hash, or `dev` outside a git checkout. Set it with `make APP_VERSION=1.2.3`.

### Releases

Publishing a release on GitHub runs [.github/workflows/release.yml](.github/workflows/release.yml): it builds the full client (the FreeRDP cross-build below) with the release tag as its version, dropping a leading `v` (tag `v0.1.0` reports `0.1.0`), and attaches `3ds-rdp.3dsx` to the release.

### FreeRDP desktop reference build

```sh
./scripts/freerdp-reference-build.sh
```

Builds the pinned FreeRDP and OpenSSL with the minimal profile from `cmake/freerdp-minimal.cmake` on a Linux host (not the 3DS) and prints size and dependency reports. Sources and build output go to `.freerdp/`. See [docs/freerdp-audit.md](docs/freerdp-audit.md).

### AVC420 spike tools (T16)

```sh
./scripts/avc420-capture-build.sh   # Linux FreeRDP with the graphics pipeline, and the capture client
./scripts/avc420-loopback.sh        # capture AVC420 from FreeRDP's shadow server on Xvfb
./scripts/mvd-test-kit.sh           # mvd-test.3dsx and streams at three sizes, laid out like the SD card
make -C tests/avc420-host           # the reference decoder and the stream tools' self-test
make -C tests/mvd-3ds               # mvd-test.3dsx, the New 3DS decoder test (devkitARM)
```

None of this goes into the app. See [docs/avc420-3ds.md](docs/avc420-3ds.md) for capturing from Windows, the hardware run and the comparison.

### WinPR 3DS cross-build and test binary

```sh
./scripts/winpr-3ds-build.sh
```

Run inside the devkitARM toolchain (for example the Codespace or the `devkitpro/devkitarm` image). It cross-builds OpenSSL and the WinPR subset with the 3DS port in `ports/`, then links `tests/winpr-3ds/winpr-test.3dsx`, a separate test app for WinPR's events, waits, threads, locks, entropy, crypto, files and sockets. See [docs/winpr-3ds.md](docs/winpr-3ds.md) for the port, its deviations from upstream and the hardware test procedure.

### FreeRDP 3DS cross-build and the full app

```sh
./scripts/freerdp-3ds-build.sh
```

Runs the WinPR build above, then cross-builds `libfreerdp3` and `libfreerdp-client3` against that WinPR and rebuilds `3ds-rdp.3dsx` with the FreeRDP backend in `source/rdp/`. It prints the binary size and a size report. Run `make clean` before going back to a plain `make`. See [docs/freerdp-3ds.md](docs/freerdp-3ds.md).

## Run

Copy `3ds-rdp.3dsx` to `sdmc:/3ds/` and launch it from the Homebrew Launcher. Press **START** to return to the launcher (during an RDP session, **START** disconnects first).

The lower screen starts on the **Hosts** tab: touch **New** to add a connection profile (host, then an optional user name), and **Host**, **Port**, **User** and **Size** to change the selected one. Profiles are saved to `sdmc:/3ds/3ds-rdp/profiles.cfg`; passwords never are. On the top screen **↑**/**↓** also choose the profile and **X**/**Y** edit its host and port. The log is shown on the **Logs** tab, and written to `sdmc:/3ds/3ds-rdp/diag.log` while **Logging** is on (see the Settings tab below). The TCP connect timeout is `timeout_ms` in `sdmc:/3ds/3ds-rdp/net-test.cfg` (5000 by default); see [docs/network-harness.md](docs/network-harness.md) for how the connect is bounded.

In the FreeRDP build, **SELECT** (or **Connect** on the Hosts tab) connects to the selected profile: it asks for the password (and the user name, if the profile has none) on the system keyboard, shows each stage, and authenticates with NLA. The password is never logged or saved. An untrusted server certificate is shown with what is wrong with it (self-signed, unknown issuer, name mismatch, expired or not yet valid), its dates and its SHA-256 fingerprint: **A** accepts it until the app exits, **X** accepts and saves it to `sdmc:/3ds/3ds-rdp/known-hosts` (not offered for a certificate outside its dates), **B** rejects it. A different certificate for a host accepted or saved before is rejected without a prompt; **Y** then forgets the old one. When the connection ends the screen says why (host name not found, host unreachable, wrong user name or password, certificate changed, ...) and **A** connects again. A profile's **Size** is the desktop size asked for: **default** (the Settings tab's **Desktop**), or 400 × 240, 600 × 360, 800 × 480, 1000 × 600 or 1200 × 720, which are scaled down to fit the screen (**Y** on the desktop shows them one to one instead).

The lower screen has tabs; touch the tab bar to switch, at any time. While choosing a host they are **Hosts** (the connection profiles, shown at start), **Settings** and **Logs**. Once a connection starts they are **Keys**, **Pad**, **Touch** and **Logs**, starting on **Keys**, until the connection is closed and the screen goes back to **Hosts**. **Keys** is a US ANSI PC keyboard on two pages (**Fn** switches to F1–F12, navigation keys and arrows, **abc** back). It types on the remote desktop while the desktop is shown. Shift, Ctrl, Alt and Win are sticky: one touch latches a modifier for the next key or click, a second locks it, a third releases it. See [docs/keyboard-3ds.md](docs/keyboard-3ds.md). **Pad** is a trackpad: slide to move the pointer, tap to click, tap twice to double click, **Left** and **Right** below it to click, hold, or slide from to drag. **Touch** shows the top screen at four fifths: touch to point there, lift to click, slide to drag, hold to right-click; at 1:1, hold at an edge to move the window. See [docs/touch-3ds.md](docs/touch-3ds.md). **Logs** shows the session panel and the log.

The **Settings** tab, shown only while no connection is open, has one button a setting; touch it to step to the next value. They are saved at once to `sdmc:/3ds/3ds-rdp/settings.cfg`.

| Setting | Values | Default |
| --- | --- | --- |
| **CPU** | 268 MHz (no L2 cache) or, on a New 3DS, 804 MHz + L2 | 268 MHz |
| **Desktop** | The desktop size asked for by profiles whose **Size** is **default**: 400 × 240 to 1200 × 720 | 400 × 240 |
| **Logging** | Off: the log is only on the **Logs** tab. On: also `diag.log` and FreeRDP's `rdp-wlog.log` on the SD card | Off |
| **Help** | Shows the version, the model, the CPU speed, the screen and desktop sizes, and the FreeRDP, OpenSSL, GCC and newlib versions; touch again to go back | |

When the first update arrives, the remote desktop fills the top screen and the Logs tab shows a session panel above the log:

| 3DS | Remote desktop |
| --- | --- |
| Circle Pad | Move the pointer |
| **A** / **B** | Left / right button (hold to drag; also while sliding on **Pad**) |
| **L** / **R** | Wheel up / down |
| D-pad | Arrow keys |
| **X** | Type text on the system keyboard (a new line is Enter) |
| **Y** | Zoom: the whole desktop (fit, the default) or one to one; one to one, the shown part follows the pointer to every edge (T10, [docs/zoom-3ds.md](docs/zoom-3ds.md)) |
| **SELECT** | Switch to the status screen (negotiated graphics, updates) and back; there **Y** saves the decoded desktop as BMP files next to the log, and **X** switches how the screen is drawn: `dirty` (default), `check` (compares every pixel and logs stale ones), `box` (T08's way) or `full` |
| **START** | Disconnect |

With **Logging** on, FreeRDP's own log goes to `sdmc:/3ds/3ds-rdp/rdp-wlog.log`. Turn it on before a hardware test, so the run leaves its logs on the SD card. See [docs/desktop-3ds.md](docs/desktop-3ds.md#hardware-test-procedure) for the test procedure and what is timed, and [docs/dirty-regions-3ds.md](docs/dirty-regions-3ds.md#hardware-test-procedure) for the graphical cases and the render modes.

The T05 RDP probe has run on a New 3DS: it reaches TLS and the NLA credential request on both a Windows and a GNOME Remote Desktop host ([docs/freerdp-3ds.md](docs/freerdp-3ds.md#hardware-results)). That run also exercised the T02 TCP probe. The T04 WinPR test has run on a New 2DS XL. It passes every non-socket test with no growth over 20 rounds, and its socket tests still need a run with a reachable echo endpoint ([docs/winpr-3ds.md](docs/winpr-3ds.md#hardware-results)).

## Layout

| Path | Later use |
| --- | --- |
| `source/` / `include/` | Application entry and shared headers |
| `source/platform/` | 3DS services: init, input, sockets (including the bounded connect FreeRDP will reuse), shutdown |
| `source/diag/` | Stage/timing/memory diagnostics log |
| `source/graphics/` | Display / status rendering |
| `source/rdp/` | FreeRDP client backend and the RDP probe (T05, T06), classic graphics (T07), the desktop view and input queue (T08), dirty regions (T09), fit and one-to-one zoom with pan (T10), certificate checks and decisions (T13); `rdp_stub.c` for builds without FreeRDP |
| `source/config/` | Connection profiles, saved certificate fingerprints and the app settings on the SD card, written atomically (T13) |
| `source/ui/` | Lower-screen tabs, the PC keyboard (T12), the trackpad and direct-touch pointer (T11), the Hosts tab (T13), the Settings tab, and the top screen while choosing a host |
| `docs/` | Technical basis, toolchain record, network harness notes, FreeRDP/WinPR audit, the WinPR 3DS port, the FreeRDP 3DS build, NLA, graphics, the interactive desktop, the lower-screen keyboard, the milestone A decision record, dirty regions, zoom, the lower-screen pointer, profiles and certificates, the compatibility matrix, and the AVC420 spike report |
| `cmake/` | Minimal FreeRDP/WinPR build profile (T03), its 3DS overrides (T04, T05), and the Linux profile for the AVC420 capture (T16) |
| `ports/` | 3DS port of upstream code: OpenSSL Configure target, WinPR patches and the WinPR 3DS platform module (T04), FreeRDP patches and link flags (T05) |
| `tests/winpr-3ds/` | WinPR primitives test `.3dsx` (T04) |
| `tests/view-host/` | Linux test of the desktop presentation, pixel for pixel, and of the lower-screen pointer, with ASan and UBSan (T09, T10, T11) |
| `tests/config-host/` | Linux test of the profiles, the settings file, the saved certificate decisions and the certificate checks, with ASan and UBSan (T13) |
| `tests/avc420-host/` | AVC420 spike (T16): the capture client, the desktop reference decoder and the self-test of the stream tools |
| `tests/mvd-3ds/` | AVC420 spike (T16): `mvd-test.3dsx`, captured streams on the New 3DS decoder |
| `scripts/` | Toolchain report, host-side test endpoint, FreeRDP pins, the desktop reference build, the WinPR and FreeRDP 3DS cross-builds, and the AVC420 spike's capture build, loopback, extraction and comparison (T16) |

## Status

Milestone A is port viability. The network/diagnostics harness (T02) is in place, the FreeRDP/WinPR audit and desktop reference build (T03) are recorded in [docs/freerdp-audit.md](docs/freerdp-audit.md), WinPR cross-builds for the 3DS with a primitives test (T04, [docs/winpr-3ds.md](docs/winpr-3ds.md)), and the FreeRDP core links into the app with an RDP probe that reaches NLA on Windows from a New 3DS (T05, [docs/freerdp-3ds.md](docs/freerdp-3ds.md)). On a New 3DS the client now authenticates to an unchanged NLA-required Windows host and reaches an active session repeatably, with a clean disconnect (T06, [docs/nla-3ds.md](docs/nla-3ds.md#hardware-results)). The client now asks for classic graphics only (bitmap updates, seven GDI orders, pointer shapes up to 96 × 96) and a 400 × 240 desktop, and paints the updates into a bounded RGB565 surface and a 400 × 240 viewport; on a New 3DS a Windows 11 host accepted 400 × 240 at 16 bpp and sent a real desktop update that the client decoded with no buffer errors, in about 14.6 MB of heap (T07, [docs/graphics-3ds.md](docs/graphics-3ds.md#hardware-results)). A second run with Task Manager redrawing gave the same result. The desktop is now drawn on the top screen with the remote cursor and driven by the 3DS buttons, with each stage of the graphics path and the input-to-screen latency timed (T08, [docs/desktop-3ds.md](docs/desktop-3ds.md)); desktops larger than the screen, up to 1200 × 720, are scaled to fit. On a New 3DS against Windows 11 it rendered the desktop and every control worked. **Milestone A passed**: direct, NLA-authenticated RDP on the 3DS is viable ([docs/decision-milestone-a.md](docs/decision-milestone-a.md)).

Milestone B is a usable desktop. The screen is now updated from dirty regions (8 × 8 tiles cut to the exact bounds of what changed) instead of one box a frame, and two T08 cursor bugs are fixed: translucent pointer pixels were blended again whenever anything else changed, and a scaled desktop drew the cursor a pixel off. A check mode compares every pixel on the screen with the decoded desktop and logs anything stale; bitmap caching stays off until a logged trace shows it would pay (T09, [docs/dirty-regions-3ds.md](docs/dirty-regions-3ds.md)). On Linux the presentation is exact in every frame of every mode and layout tested, and copies up to 9 times fewer pixels than T08 when changes are apart. On a New 3DS against Windows 11, check mode compared the screen 3,625 times at 400 × 240 and 1200 × 720 and found nothing stale and no cursor artefacts; dirty regions cost about 25 times less per frame than redrawing everything (0.06 against 1.5 ms); bitmap data repeated only 9–16 %, so the cache stays off ([hardware results](docs/dirty-regions-3ds.md#hardware-results)). The HOME Menu is handled; closing the lid still ends the session, since the 3DS turns its Wi-Fi off in sleep. Desktops larger than the screen can now also be shown one to one, legible at full size, with the shown part following the pointer so that every edge is reached with the Circle Pad; on Linux the host test checks the screen, the cursor and clicks at every scale and pan, and the window following to all four edges. It has not run on hardware yet (T10, [docs/zoom-3ds.md](docs/zoom-3ds.md)). The stylus can now drive the pointer too, as a trackpad or by touching a copy of the top screen on the lower one, with every button it holds let go on lift, tab switch, hidden desktop or session end; on Linux the host test drives clicks, double clicks, drags, holds, every edge and taps across the copy at every scale and pan. It has not run on hardware yet, and whether direct touch is usable on a scaled desktop is for that run to decide (T11, [docs/touch-3ds.md](docs/touch-3ds.md)). Connections now go to saved profiles, with no stored passwords; certificate decisions can be saved and a changed certificate is refused; and each failed connection says why. On Linux, a host test covers the files and the trust rules, and a loopback run against FreeRDP's NLA server covers every certificate case and the wrong-password, DNS, network and lost-session outcomes. It has not run on hardware yet (T13, [docs/profiles-3ds.md](docs/profiles-3ds.md)). The compatibility matrix records what has been tested: so far one Windows 11 host and a New 3DS. Every other Windows version, Windows Server, and every Old 3DS, 3DS XL and 2DS are untested, and **Old-class consoles are not supported** until one has been measured. The log now names the console model and the Wi-Fi signal, and ends each connection with two `rdp matrix` lines that fill in a row of the matrix (T14, [docs/compatibility-3ds.md](docs/compatibility-3ds.md)).

Milestone C is optional follow-on work. The first item is a spike on the New 3DS hardware H.264 decoder (MVD) for the graphics pipeline's AVC420 updates. A capture client records what an RDP host sends, and tools turn the AVC420 updates into H.264 streams, describe them, decode them with a desktop reference decoder and compare pictures. A New 3DS test app decodes the same streams on MVD one update at a time, timing every stage. On Linux the tools capture and decode real AVC420 streams from FreeRDP's shadow server at 400 × 240 to 1200 × 720: High profile, CABAC, three or four slices a picture, up to 147 KB an update. On a New 2DS XL, MVD decoded those streams at 400 × 240 and 800 × 480 in a median of 4.6 and 9.4 ms an update at 268 MHz, but gave each picture one to three updates late, with lasting errors in part of it, and crashed the whole console at 1200 × 720. **The decision is to defer**: those three problems first, the classic path already works and is cheap on the New consoles measured, Old consoles (no MVD) would need it anyway, AVC420 only comes inside the graphics pipeline with its other codecs and their memory, and MVD's colour conversion may not match RDP's (T16, [docs/avc420-3ds.md](docs/avc420-3ds.md)).
