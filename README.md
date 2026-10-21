# 3DS RDP

A native Homebrew Remote Desktop (RDP) client for the Nintendo 3DS. It connects straight to a stock Windows RDP host, including Network Level Authentication, with no relay or proxy in between. It is built on FreeRDP.

The remote desktop is shown on the top screen. The lower screen has a PC keyboard, a trackpad and a touch copy of the desktop. The Circle Pad, buttons and D-pad also drive the pointer and keys. Connection profiles and certificate decisions are saved to the SD card. Saving passwords is optional and off by default.

A New 3DS or New 2DS XL is recommended. Hosts that only offer the RDP graphics pipeline, such as GNOME Remote Desktop, need a New console. See [docs/compatibility-3ds.md](docs/compatibility-3ds.md) for which hosts and consoles have been tested.

## Install

Download `3ds-rdp.3dsx` or `3ds-rdp.cia` from the [latest release](https://github.com/soup-bowl/3ds-rdp/releases/latest). You need a console with custom firmware.

- **3DSX:** copy it to `sdmc:/3ds/` and launch it from the Homebrew Launcher.
- **CIA:** install it with FBI or another CIA installer, then start it from the HOME Menu.

Settings, profiles and logs are kept in `sdmc:/3ds/3ds-rdp/`.

## Build

You need [devkitPro pacman](https://devkitpro.org/wiki/devkitPro_pacman) with the `3ds-dev` group and GNU Make. On Debian or Ubuntu:

```sh
wget -U "dkp-apt" https://apt.devkitpro.org/install-devkitpro-pacman
chmod +x ./install-devkitpro-pacman
sudo ./install-devkitpro-pacman
sudo dkp-pacman -S --noconfirm 3ds-dev
source /etc/profile.d/devkit-env.sh
```

If you don't want to install the toolchain locally, the repo also ships a [devcontainer](.devcontainer/devcontainer.json) for GitHub Codespaces.

Build the full client, with FreeRDP:

```sh
./scripts/freerdp-3ds-build.sh              # builds 3ds-rdp.3dsx
BUILD_CIA=1 ./scripts/freerdp-3ds-build.sh  # also builds 3ds-rdp.cia
```

The script fetches the pinned FreeRDP, WinPR and OpenSSL sources and applies the patches in `ports/`. To build the `.cia`, first run `./scripts/cia-tools.sh` once to install `makerom` and `bannertool`.

Running plain `make` builds the app shell without FreeRDP, so it can't connect. Run `make clean` before switching between the two builds.

More detail on the port, the controls and the hardware test procedures is in [docs/](docs/).

---

This project was vibe coded as a personal experiment of setting agents tasks in an agile setup. This will be maintained as I have a genuine use-case for it, but other than overseeing the design and architecture I did not write the code for it.
