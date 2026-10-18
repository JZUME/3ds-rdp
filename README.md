# 3DS RDP

Native Homebrew RDP client for Nintendo 3DS. Direct connection to a stock Microsoft RDP host, including Network Level Authentication, is the project go/no-go condition. See [docs/technical-basis.md](docs/technical-basis.md).

This repository currently contains the T01 bootstrap (a `devkitARM` / `libctru` application that builds a `.3dsx`, shows a top-screen status display and shuts down cleanly) and the T02 network harness: a TCP probe to a configurable host and port with stage-by-stage diagnostics logged to the SD card. The pinned upstream versions and the minimal FreeRDP/WinPR profile are recorded in [docs/freerdp-audit.md](docs/freerdp-audit.md) (T03). WinPR (FreeRDP's platform layer) and OpenSSL cross-build for the 3DS and link into a separate primitives test `.3dsx` (T04, [docs/winpr-3ds.md](docs/winpr-3ds.md)). The FreeRDP core now cross-builds too and links into the app, which can run an RDP probe through TCP, X.224 and TLS up to the NLA credential request (T05, [docs/freerdp-3ds.md](docs/freerdp-3ds.md)). FreeRDP is not vendored: the build scripts fetch the pinned upstream and apply the patches in `ports/`.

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
```

### FreeRDP desktop reference build

```sh
./scripts/freerdp-reference-build.sh
```

Builds the pinned FreeRDP and OpenSSL with the minimal profile from `cmake/freerdp-minimal.cmake` on a Linux host (not the 3DS) and prints size and dependency reports. Sources and build output go to `.freerdp/`. See [docs/freerdp-audit.md](docs/freerdp-audit.md).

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

Copy `3ds-rdp.3dsx` to `sdmc:/3ds/` and launch it from the Homebrew Launcher. Press **START** to return to the launcher.

Press **X** to set a host, then **A** to probe it once or **R** to probe repeatedly. The log is written to `sdmc:/3ds/3ds-rdp/diag.log`. See [docs/network-harness.md](docs/network-harness.md) for controls, configuration, stages and the test procedure, and `scripts/tcp-endpoint.py` for a controlled endpoint to probe.

In the FreeRDP build, **SELECT** runs an RDP probe to the same host: it shows each stage, asks you to accept or reject the server certificate (for this connection only), and stops when NLA asks for credentials, which T06 adds. FreeRDP's own log goes to `sdmc:/3ds/3ds-rdp/rdp-wlog.log`. See [docs/freerdp-3ds.md](docs/freerdp-3ds.md#hardware-test-procedure).

**Hardware verification is pending** for the T01 bootstrap, the T02 harness and the T05 RDP probe: none has been confirmed on a real 3DS yet. The T05 backend has only run on a desktop loopback against a FreeRDP server ([docs/freerdp-3ds.md](docs/freerdp-3ds.md#desktop-loopback-check)). The T04 WinPR test has run on a New 2DS XL. It passes every non-socket test with no growth over 20 rounds, and its socket tests still need a run with a reachable echo endpoint ([docs/winpr-3ds.md](docs/winpr-3ds.md#hardware-results)).

## Layout

| Path | Later use |
| --- | --- |
| `source/` / `include/` | Application entry and shared headers |
| `source/platform/` | 3DS services: init, input, sockets (including the bounded connect FreeRDP will reuse), shutdown |
| `source/diag/` | Stage/timing/memory diagnostics log and the T02 TCP probe harness |
| `source/graphics/` | Display / status rendering |
| `source/rdp/` | FreeRDP client backend and the RDP probe (T05); `rdp_stub.c` for builds without FreeRDP |
| `source/ui/` | Lower-screen keyboard and pointer (T10–T12) |
| `docs/` | Technical basis, toolchain record, network harness notes, FreeRDP/WinPR audit, the WinPR 3DS port and the FreeRDP 3DS build |
| `cmake/` | Minimal FreeRDP/WinPR build profile (T03) and its 3DS overrides (T04, T05) |
| `ports/` | 3DS port of upstream code: OpenSSL Configure target, WinPR patches and the WinPR 3DS platform module (T04), FreeRDP patches and link flags (T05) |
| `tests/winpr-3ds/` | WinPR primitives test `.3dsx` (T04) |
| `scripts/` | Toolchain report, host-side test endpoint, FreeRDP pins, the desktop reference build and the WinPR and FreeRDP 3DS cross-builds |

## Status

Milestone A is port viability. The network/diagnostics harness (T02) is in place, the FreeRDP/WinPR audit and desktop reference build (T03) are recorded in [docs/freerdp-audit.md](docs/freerdp-audit.md), WinPR cross-builds for the 3DS with a primitives test (T04, [docs/winpr-3ds.md](docs/winpr-3ds.md)), and the FreeRDP core links into the app with an RDP probe up to NLA that is waiting for a hardware run against Windows (T05, [docs/freerdp-3ds.md](docs/freerdp-3ds.md)). Next is an NLA session on unmodified Windows (T06–T08).
