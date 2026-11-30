# 3DS RDP

A native Homebrew Remote Desktop (RDP) client for the Nintendo 3DS. It connects straight to a stock Windows RDP host, including Network Level Authentication, with no relay or proxy in between. It is built on FreeRDP.

The remote desktop is shown on the top screen. The lower screen has a PC keyboard, a trackpad and a touch copy of the desktop. The Circle Pad, buttons and D-pad also drive the pointer and keys. Connection profiles and certificate decisions are saved to the SD card. Saving passwords is optional and off by default.

A New 3DS or New 2DS XL is recommended. Hosts that only offer the RDP graphics pipeline, such as GNOME Remote Desktop, need a New console. See [docs/compatibility-3ds.md](docs/compatibility-3ds.md) for which hosts and consoles have been tested.

## Install

Download `3ds-rdp.3dsx` or `3ds-rdp.cia` from the [latest release](https://github.com/JZUME/3ds-rdp/releases/latest). You need a console with custom firmware.

- **3DSX:** copy it to `sdmc:/3ds/` and launch it from the Homebrew Launcher.
- **CIA:** install it with FBI or another CIA installer, then start it from the HOME Menu.

Settings, profiles and logs are kept in `sdmc:/3ds/3ds-rdp/`. The TCP connect timeout is `timeout_ms` in `settings.cfg` there (5000 by default, 500 to 30000); edit it on a PC if a slow network needs longer.

**Logging** (Settings tab, off by default) writes `diag.log` and `rdp-wlog.log` there for bug reports. They hold host names, user names and certificate details, never passwords, and are kept to about 1 MiB in all. Turning Logging off (touch it twice) deletes them, and so does starting the app with it off: copy them off first.

Nothing from the remote desktop is saved to the SD card in normal use. With **Logging** on (Settings tab), **Y** on the status screen saves a diagnostic snapshot (`desktop.bmp`, `viewport.bmp`, `pointer.bmp`). It holds whatever the remote screen showed, unencrypted, and is deleted the next time the app starts or Logging is turned off.

## Controls

Add a host on the lower screen's **Hosts** tab, then press **SELECT** or **A** (or touch **Connect**) to connect. Before connecting:

| 3DS | Does |
| --- | --- |
| **L** / **R**, **ZL** / **ZR** | Previous / next tab on the lower screen |
| **↑** / **↓** | Select a host (**Hosts** tab) or a setting (**Settings** tab) |
| **A** | Connect to the selected host, or press the selected setting (again to confirm) |
| **←** / **→** | Step the selected setting either way (CPU, desktop size) |
| **B** | Cancel a confirmation, or close Help |
| **X** / **Y** | Edit the selected host's name / port |
| **START** | Exit |

Once the desktop is shown:

| 3DS | Remote desktop |
| --- | --- |
| Circle Pad | Move the pointer |
| **A** / **B** | Left / right button (hold to drag) |
| **L** / **R** | Wheel up / down |
| **ZL** / **ZR** | Previous / next tab on the lower screen (New 3DS; otherwise touch the tab bar) |
| D-pad | Arrow keys |
| **X** | Type text on the system keyboard (a new line is Enter) |
| **Y** | Zoom: the whole desktop (fit) or one to one, following the pointer |
| **SELECT** | Switch to the status screen and back |
| **START** | Disconnect |

The lower screen's **Keys**, **Pad** and **Touch** tabs give you a PC keyboard with sticky modifiers, a trackpad and direct touch on a copy of the desktop.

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

Build the client, with FreeRDP:

```sh
./scripts/freerdp-3ds-build.sh              # builds 3ds-rdp.3dsx
BUILD_CIA=1 ./scripts/freerdp-3ds-build.sh  # also builds 3ds-rdp.cia
PROFILE=1 ./scripts/freerdp-3ds-build.sh   # with the T08/T09 profiling (docs/desktop-3ds.md#profiling-builds-t25)
```

The script fetches the pinned FreeRDP, WinPR and OpenSSL sources and applies the patches in `ports/`. To build the `.cia`, first run `./scripts/cia-tools.sh` once to install `makerom` and `bannertool`.

The app is only built this way: a plain `make` stops and points to the script.

On GitHub, the **3DS FreeRDP cross-build** workflow uploads both as the `freerdp-3ds` artifact, and each release has them attached.

More detail on the port, the controls and the hardware test procedures is in [docs/](docs/).

## Licence

3DS RDP is licensed under the [Apache License 2.0](LICENSE). It is built on FreeRDP, WinPR and OpenSSL (also Apache-2.0) and libctru (zlib); see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

---

This project was vibe coded as a personal experiment of setting agents tasks in an agile setup. This will be maintained as I have a genuine use-case for it, but other than overseeing the design and architecture I did not write the code for it.
