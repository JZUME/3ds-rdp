# Building and testing

The quick start is in the [README](../README.md#build). This page covers the toolchain pins, what the build scripts do, the host tests and CI.

## Toolchain

devkitPro's `3ds-dev` group: devkitARM, libctru, `3dstools`, `general-tools` and `devkit-env`. CI, releases and the [devcontainer](../.devcontainer/devcontainer.json) all use the `devkitpro/devkitarm` image instead of a local install, which also avoids `apt.devkitpro.org` (many CI, VPN and cloud networks are blocked there).

`./scripts/print-toolchain.sh` (or `make toolchain-info`) prints the compiler and package versions; CI's *Record toolchain* step runs it on every build.

If `dkp-pacman -Sy` returns HTTP 403, set this in `/opt/devkitpro/pacman/etc/pacman.conf` and retry:

```
XferCommand = /usr/bin/wget -U "dkp-pacman" --passive-ftp -c -O %o %u
```

### The pinned devkitARM image

The image is pinned by tag and digest as `DEVKITARM_IMAGE` in [`scripts/freerdp-pins.sh`](../scripts/freerdp-pins.sh), so a release builds with the toolchain the pull request was reviewed with. To bump it:

1. Pick a dated tag on [Docker Hub](https://hub.docker.com/r/devkitpro/devkitarm/tags) and read its digest (or `docker buildx imagetools inspect devkitpro/devkitarm:<tag>`).
2. Set `DEVKITARM_IMAGE=devkitpro/devkitarm:<tag>@sha256:<digest>` in `freerdp-pins.sh`, and the same string in every `container:` line under `.github/workflows/` and in `.devcontainer/devcontainer.json`.
3. Run `./scripts/check-image-pin.sh` (the Checks workflow runs it too): it fails if any of them differ.

### makerom and bannertool

The `.cia` needs `makerom` and `bannertool`, which devkitPro does not ship. [`scripts/cia-tools.sh`](../scripts/cia-tools.sh) downloads pinned releases (`bannertool` from the `diasurgical` fork, as the original release is gone) and checks the SHA-256 of each zip and of the binary taken from it before installing anything. To bump either, update its version, both hashes and the path of the binary inside the zip in that script.

## The build

```sh
./scripts/freerdp-3ds-build.sh              # 3ds-rdp.3dsx
BUILD_CIA=1 ./scripts/freerdp-3ds-build.sh  # and 3ds-rdp.cia
```

Run it in the devkitARM toolchain. It also needs `git`, `cmake` ≥ 3.13, `perl`, `python3` and `make`; `ninja` is used when present. A plain `make` stops and points to the script.

1. [`scripts/winpr-3ds-build.sh`](../scripts/winpr-3ds-build.sh) fetches the pinned FreeRDP and OpenSSL into `.freerdp/src/`, cross-builds a static OpenSSL (reused while its options and Configure target are unchanged), exports `winpr/` into its own tree, applies `ports/winpr/patches/`, copies in the platform module and builds `libwinpr3.a` alone. It prints WinPR's configure results.
2. FreeRDP is exported without `winpr/`, `ports/freerdp/patches/` are applied, and `libfreerdp3.a` and `libfreerdp-client3.a` are built against the installed 3DS WinPR.
3. The app is built clean against all three.
4. The script checks that the weakly referenced symbols ([porting.md](porting.md#linking)) and the FreeRDP core, pipeline channels and progressive decoder are in `3ds-rdp.elf`, then prints library sizes and the bytes retained per upstream directory (`scripts/freerdp-size-report.py` on the map file).

| Variable | Default | |
| --- | --- | --- |
| `FREERDP_WORK_DIR` | `.freerdp/` | Where sources and builds go (git-ignored) |
| `JOBS` | `nproc` | Parallel jobs |
| `BUILD_CIA` | | `1` also builds the `.cia` (run `scripts/cia-tools.sh` once first) |
| `APP_VERSION` | the commit hash | What the app reports; releases pass the tag |

A clean build takes a couple of minutes on a 4-core machine, most of it OpenSSL.

### Desktop reference build

```sh
./scripts/freerdp-reference-build.sh
```

Builds the same FreeRDP profile ([`cmake/freerdp-minimal.cmake`](../cmake/freerdp-minimal.cmake)) natively on Linux, from unpatched sources, and links FreeRDP's sample client (`sfreerdp`) against it. It is a quick check that the profile still configures and links when the pins or the profile change, and its size report is a comparison point for the ARM build. It needs `git`, `cmake`, a C compiler, `perl`, `make` and `python3`; system OpenSSL is not used. The *FreeRDP reference build* workflow runs it when the profile, the pins or the scripts change.

## Host tests

The parts of the app that do not need the console are built for Linux with ASan and UBSan, against small stand-ins for libctru, and run on every push (the *Checks* workflow):

| Test | Run with | Covers |
| --- | --- | --- |
| [`tests/view-host`](../tests/view-host) | `make -C tests/view-host` | The real `rdp_view.c`, `rdp_region.c`, `rdp_layout.c` and `ui_pointer.c`: dirty regions, every render mode, fit and 1:1, the cursor, the pointer tabs. The screen is compared pixel for pixel with an independent reference after every frame, and every button pressed must be released exactly once |
| [`tests/config-host`](../tests/config-host) | `make -C tests/config-host` (needs `libssl-dev`) | Profiles, settings, `known-hosts`, the certificate checks against certificates the test makes, the trust rules, and saved passwords: format, encryption, binding, tampering, and that no password reaches a file or the log |
| [`tests/diag-host`](../tests/diag-host) | `make -C tests/diag-host` | The log's size bounds and its deletion when Logging is turned off |

## CI and releases

| Workflow | When | What |
| --- | --- | --- |
| *Checks* (`build.yml`) | Every push and pull request | The image pin check and the three host tests |
| *3DS FreeRDP cross-build* (`freerdp-3ds.yml`) | Changes to the app, ports, cmake, scripts or CIA files | The full build; uploads `3ds-rdp.3dsx`, `3ds-rdp.cia`, the map file, the report and the build logs as the `freerdp-3ds` artifact |
| *FreeRDP reference build* (`freerdp-reference.yml`) | Changes to the profile, pins or scripts | The desktop reference build and its report |
| *Release* (`release.yml`) | Publishing a GitHub release | Builds with the release tag as the version (`v0.1.0` reports `0.1.0`; a tag that is not a version fails) and attaches the `.3dsx` and `.cia` |

Before publishing a release, run through the [release checklist](compatibility.md#release-checklist) on a console.
