# Toolchain versions

Recorded for issue T01. Re-run `make toolchain-info` (or `./scripts/print-toolchain.sh`) whenever the toolchain is updated and paste the output here.

## Install

On Debian/Ubuntu, using [devkitPro pacman](https://devkitpro.org/wiki/devkitPro_pacman):

```sh
wget -U "dkp-apt" https://apt.devkitpro.org/install-devkitpro-pacman
chmod +x ./install-devkitpro-pacman
sudo ./install-devkitpro-pacman
sudo dkp-pacman -S --noconfirm 3ds-dev
source /etc/profile.d/devkit-env.sh
```

Required environment:

```sh
export DEVKITPRO=/opt/devkitpro
export DEVKITARM="${DEVKITPRO}/devkitARM"
export PATH="${DEVKITPRO}/tools/bin:${DEVKITARM}/bin:${PATH}"
```

CI and the [GitHub Codespaces devcontainer](../.devcontainer/devcontainer.json) both use the `devkitpro/devkitarm` image, so they do not need to hit the apt.devkitpro.org installer (that host currently blocks many CI/VPN/cloud networks).

## Pinned devkitARM image

The image is pinned by tag and digest as `DEVKITARM_IMAGE` in [`scripts/freerdp-pins.sh`](../scripts/freerdp-pins.sh), next to the FreeRDP and OpenSSL pins, so a release builds with the same toolchain as the pull request that was reviewed. It is currently `devkitpro/devkitarm:20260610@sha256:116afba8df8453961de2936ffab20dd441edf4d682856c1ec8b0e53d7ed0bbf5`, which was `latest` when it was pinned.

To bump it:

1. Pick a dated tag from [Docker Hub](https://hub.docker.com/r/devkitpro/devkitarm/tags) and read its digest there, or with `docker buildx imagetools inspect devkitpro/devkitarm:<tag>` (the top-level `Digest:`).
2. Set `DEVKITARM_IMAGE=devkitpro/devkitarm:<tag>@sha256:<digest>` in `scripts/freerdp-pins.sh`, and the same string in every `container:` line under `.github/workflows/` and in `.devcontainer/devcontainer.json`.
3. Run `./scripts/check-image-pin.sh` (the Checks workflow's `pins` job runs it too): it fails if any of them differ.
4. Let CI build, then update the package table below from the *Record toolchain* step's output.

## makerom and bannertool

`make cia` needs `makerom` and `bannertool`, which devkitPro does not ship. [`scripts/cia-tools.sh`](../scripts/cia-tools.sh) downloads pinned releases (`bannertool` from the `diasurgical` fork, as the original release is gone) and checks the SHA-256 of each zip, and of the binary it takes from the zip, before unzipping or installing anything; a mismatch stops the script. To bump either tool, update its version, both hashes and the path of the x86_64 Linux binary inside the zip in that script.

## Expected packages

Install the `3ds-dev` group. The bootstrap needs at least:

| Package | Role |
| --- | --- |
| `devkitARM` | ARM compiler and `3ds_rules` |
| `libctru` | 3DS OS services (apt, gfx, hid, console) |
| `3dstools` | `.3dsx` / `.smdh` packaging |
| `general-tools` | helper binaries used by the template Makefile |
| `devkit-env` | `/etc/profile.d/devkit-env.sh` |

`citro2d` / `citro3d` come with `3ds-dev` but are not linked in T01.

## Current `3ds-dev` package versions

Read from the `dkp-libs` package database on 22 September 2026. These are the versions a current `dkp-pacman -S 3ds-dev` install should resolve to; confirm with `./scripts/print-toolchain.sh` after installing.

| Package | Version |
| --- | --- |
| `devkitARM` | r68-1 |
| `devkitarm-crtls` | 1.2.6-1 |
| `devkitarm-newlib` | 4.6.0.20260123-5 |
| `libctru` | 2.7.0-1 |
| `citro3d` | 1.7.1-2 |
| `citro2d` | 1.7.0-1 |
| `3ds-cmake` | 1.5.2-1 |
| `3ds-examples` | 20240917-1 |

Host-side tools (`3dstools`, `picasso`, `tex3ds`, `general-tools`) live in the `dkp-linux` repo. If `dkp-pacman -Sy` returns HTTP 403, set this in `/opt/devkitpro/pacman/etc/pacman.conf` and retry:

```
XferCommand = /usr/bin/wget -U "dkp-pacman" --passive-ftp -c -O %o %u
```

After a successful `./scripts/freerdp-3ds-build.sh`, run `./scripts/print-toolchain.sh` and keep this file in sync if versions moved.

GitHub Actions builds `3ds-rdp.3dsx` and `3ds-rdp.cia` with FreeRDP in `devkitpro/devkitarm` and uploads them as the `freerdp-3ds` artifact. A Codespace using `.devcontainer/devcontainer.json` is the same image: after create (which runs `scripts/freerdp-3ds-build.sh`), `3ds-rdp.3dsx` should already be in the workspace root. Use that or the Actions artifact if a local install is blocked.

## Hardware verification

**Pending.** T01 requires the app to start and exit on a real 3DS, or for this fact to be recorded. This bootstrap has not been run on hardware in this change.
