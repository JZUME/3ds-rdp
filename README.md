# 3DS RDP

Native Homebrew RDP client for Nintendo 3DS. Direct connection to a stock Microsoft RDP host, including Network Level Authentication, is the project go/no-go condition. See [docs/technical-basis.md](docs/technical-basis.md).

This repository currently contains the T01 bootstrap (a `devkitARM` / `libctru` application that builds a `.3dsx`, shows a top-screen status display and shuts down cleanly) and the T02 network harness: a TCP probe to a configurable host and port with stage-by-stage diagnostics logged to the SD card. FreeRDP is **not** vendored and is **not** yet built for 3DS; the pinned upstream versions and the minimal FreeRDP/WinPR profile are recorded in [docs/freerdp-audit.md](docs/freerdp-audit.md) (T03).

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

That produces `3ds-rdp.3dsx` (and `3ds-rdp.elf` / `3ds-rdp.smdh`) in the repository root.

```sh
make clean              # remove build outputs
make toolchain-info     # print compiler and dkp package versions
```

### FreeRDP desktop reference build

```sh
./scripts/freerdp-reference-build.sh
```

Builds the pinned FreeRDP and OpenSSL with the minimal profile from `cmake/freerdp-minimal.cmake` on a Linux host (not the 3DS) and prints size and dependency reports. Sources and build output go to `.freerdp/`. See [docs/freerdp-audit.md](docs/freerdp-audit.md).

## Run

Copy `3ds-rdp.3dsx` to `sdmc:/3ds/` and launch it from the Homebrew Launcher. Press **START** to return to the launcher.

Press **X** to set a host, then **A** to probe it once or **R** to probe repeatedly. The log is written to `sdmc:/3ds/3ds-rdp/diag.log`. See [docs/network-harness.md](docs/network-harness.md) for controls, configuration, stages and the test procedure, and `scripts/tcp-endpoint.py` for a controlled endpoint to probe.

**Hardware verification is pending.** Neither the T01 bootstrap nor the T02 harness has been confirmed on a real 3DS yet.

## Layout

| Path | Later use |
| --- | --- |
| `source/` / `include/` | Application entry and shared headers |
| `source/platform/` | 3DS services: init, input, sockets, shutdown |
| `source/diag/` | Stage/timing/memory diagnostics log and the T02 TCP probe harness |
| `source/graphics/` | Display / status rendering |
| `source/rdp/` | FreeRDP/WinPR client backend (empty until T05) |
| `source/ui/` | Lower-screen keyboard and pointer (T10–T12) |
| `docs/` | Technical basis, toolchain record, network harness notes and FreeRDP/WinPR audit |
| `cmake/` | Minimal FreeRDP/WinPR build profile (T03) |
| `scripts/` | Toolchain report, host-side test endpoint, FreeRDP pins and the desktop reference build |

## Status

Milestone A is port viability. The network/diagnostics harness (T02) is in place and the FreeRDP/WinPR audit and desktop reference build (T03) are recorded in [docs/freerdp-audit.md](docs/freerdp-audit.md). The next tasks are the WinPR and FreeRDP cross-builds (T04–T05), then an NLA session on unmodified Windows (T06–T08).
