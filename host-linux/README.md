# Desk2XR Linux Host (Ubuntu 24.04+)

Native C++20 Linux host for Desk2XR, supporting GNOME Wayland (`org.gnome.Mutter.ScreenCast` + `org.gnome.Mutter.RemoteDesktop` + `PipeWire`) with zero kernel drivers and zero root privileges.

## Features

- Low-latency H.264 / HEVC Annex-B streaming (`NVENC` hardware acceleration with automatic `libx264` / `libx265` zero-latency slice-threaded fallback)
- Driverless virtual monitors (up to 4 simultaneous virtual displays via Mutter `RecordVirtual`, supporting dynamic aspect ratio adaptation and AR-Only mode)
- Proto v2 AES-256-GCM encrypted TCP/UDP input (`KDE2` / `KUE2` + `ReplayWindow1024`), adaptive bitrate feedback, and spatial deck shortcuts
- System audio loopback (`PipeWire` / `PulseAudio` monitor source + optional host speaker mute guard)
- Bidirectional clipboard sync (`UTF-8 text`, `PNG image`, and `D2XF v1` multi-file/folder bundles via `wl-clipboard`)
- Avahi mDNS (`_desk2xr._tcp`), UDP multicast discovery (`239.255.75.68:49153`), USB ADB reverse bridge, and terminal ANSI QR pairing banner

## Build (Ubuntu 24.04 LTS)

```bash
sudo apt-get update
sudo apt-get install -y \
  build-essential cmake ninja-build pkg-config \
  libssl-dev libjpeg-dev libqrencode-dev \
  libpipewire-0.3-dev libspa-0.2-dev libglib2.0-dev \
  libavcodec-dev libavutil-dev libswscale-dev libx264-dev libx265-dev \
  libpulse-dev wl-clipboard avahi-utils android-tools-adb

./build.sh
./build/desk2xr-host --self-test
```

## Run

```bash
./build/desk2xr-host
```
