# 3DS RDP

Native Homebrew RDP client for Nintendo 3DS. Direct connection to a stock Microsoft RDP host, including Network Level Authentication, is the project go/no-go condition. See [docs/technical-basis.md](docs/technical-basis.md).

This repository currently contains the T01 bootstrap: a `devkitARM` / `libctru` application that builds a `.3dsx`, shows a top-screen status display, and shuts down cleanly. FreeRDP is **not** vendored yet.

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

## Build

```sh
make
```

That produces `3ds-rdp.3dsx` (and `3ds-rdp.elf` / `3ds-rdp.smdh`) in the repository root.

```sh
make clean              # remove build outputs
make toolchain-info     # print compiler and dkp package versions
```

## Run

Copy `3ds-rdp.3dsx` to `sdmc:/3ds/` and launch it from the Homebrew Launcher. Press **START** to return to the launcher.

**Hardware verification is pending.** This bootstrap has not been confirmed on a real 3DS as part of T01.

## Layout

| Path | Later use |
| --- | --- |
| `source/` / `include/` | Application entry and shared headers |
| `source/platform/` | 3DS services: init, input, shutdown |
| `source/graphics/` | Display / status rendering |
| `source/rdp/` | FreeRDP/WinPR client backend (empty until T03+) |
| `source/ui/` | Lower-screen keyboard and pointer (T10–T12) |
| `docs/` | Technical basis and toolchain record |

## Status

Milestone A is port viability. The next tasks are a network/diagnostics harness (T02) and a stripped FreeRDP/WinPR cross-build (T03–T05), then an NLA session on unmodified Windows (T06–T08).
