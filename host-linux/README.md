# Desk2XR Linux Host (`host-linux`)

Native C++20 host daemon for Ubuntu 24.04+ running GNOME Wayland and PipeWire.

## Features

- Physical and virtual displays via GNOME Mutter `ScreenCast` (`RecordVirtual`) and `DisplayConfig` (`layout-mode` 1 & 2, HiDPI scaling including 150% -> 2.0x tie-break, AR-Only mode, 2D layout, and aspect adaptation).
- Low-latency H.264 / HEVC video encoding via FFmpeg (`libx264` / `libx265`, with optional VAAPI hardware encoding when `/dev/dri/renderD128` is available and NVENC support).
- Protocol v1 and v2 over AES-256-GCM with ReplayWindow1024, UDP input fast lane, dedicated TCP `/input` lane, ABR congestion control with empty-pipe jitter guard, and `WINDOW_FOCUS` handling.
- Full input injection via Mutter `RemoteDesktop` with HiDPI logical/physical coordinate auto-calibration, relative mouse (`MOUSE_REL`), true multi-touch (`NotifyTouchDown/Motion/Up`), and expanded Windows VK / Numpad / JIS evdev mapping.
- Event-driven clipboard sync via Mutter `EnableClipboard` / `SelectionOwnerChanged` (zero idle CPU, text, PNG, and D2XF file bundles) with `wl-clipboard` and `xclip` fallback.
- System audio redirect via pre-mute null sink (`desk2xr_audio_capture`) so PipeWire captures full-volume audio while local speakers remain muted, plus XR virtual microphone (`desk2xr_virtual_mic`).
- Virtual Xbox 360 gamepad via `/dev/uinput` (4 slots, 200ms neutral watchdog, `FF_RUMBLE` feedback).
- Spatial keyboard/mouse bridge (`/kb_bridge`) using `evdev` and Android ADB `shell hid -` plus `POST /api/adb/pair`.
- Physical screen blackout (D-Bus `Brightness` with GTK4 black overlay fallback) and out-of-process crash-recovery watchdog (`--watchdog`).
- Desktop companion QR pairing window (`--show-ui`, GTK4 dark UI), `--install` / `--uninstall` systemd user autostart helpers, and GitHub Releases update checker.

## Requirements

- Ubuntu 24.04 LTS (or compatible GNOME 46+ Wayland + PipeWire desktop)
- Optional packages for full functionality: `wl-clipboard`, `avahi-utils`, `adb` (`android-tools-adb`), `python3-gi`, `gir1.2-gtk-4.0`

## Install (`.deb`)

```bash
sudo dpkg -i Desk2XRHost-Linux-x64.deb   # or Desk2XRHost-Linux-arm64.deb
sudo apt-get install -f                  # install any missing runtime dependencies
systemctl --user daemon-reload
systemctl --user enable --now desk2xr-host.service
```

To open the pairing QR UI from the terminal or application menu:

```bash
desk2xr-host --show-ui
```

To print the pairing PIN and terminal QR code without the GUI:

```bash
desk2xr-host --show-qr
```

## Build from Source

```bash
sudo apt-get update
sudo apt-get install -y build-essential cmake pkg-config \
  libpipewire-0.3-dev libglib2.0-dev libpulse-dev libssl-dev \
  libavcodec-dev libavutil-dev libswscale-dev libjpeg-dev \
  libqrencode-dev libva-dev libdrm-dev

./host-linux/package.sh
```

Packages are written to `host-linux/dist/`:
- `Desk2XRHost-Linux-<arch>.deb`
- `Desk2XRHost-Linux-<arch>.tar.gz`

To run unit/encoder/display self-tests directly:

```bash
./host-linux/build/desk2xr-host --self-test
```

## Permissions Note

The `.deb` installs `/usr/lib/udev/rules.d/60-desk2xr.rules` to allow local desktop users (`uaccess` / `input` group) access to `/dev/uinput` (virtual gamepad) and `/dev/uhid`. For reading physical keyboards/mice in `/kb_bridge`, add your user to the `input` group and re-login if needed:

```bash
sudo usermod -aG input "$USER"
```
