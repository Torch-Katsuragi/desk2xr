# Desk2XR macOS Host

Native, zero-dependency macOS host for Desk2XR built with Swift + Objective-C (`ScreenCaptureKit`, `VideoToolbox`, `CoreGraphics`, `CoreAudio`, `CryptoKit`, `ServiceManagement`).

## Requirements

- macOS 13.0 or later (Apple Silicon recommended for hardware HEVC encoding)
- Xcode Command Line Tools (`xcode-select --install`)

## Build

```bash
cd host-macos
./build.sh
```

This produces `host-macos/build/Desk2XRHost.app`.

### Code Signing Identity (Recommended for Local Development)

To keep macOS Screen Recording and Input Control permissions across rebuilds, create a self-signed Code Signing certificate in Keychain Access (or pass `DESK2XR_SIGN_IDENTITY="Your Identity"`):

```bash
DESK2XR_SIGN_IDENTITY="Your Code Signing Identity" ./build.sh
```

If no signing identity is found, `build.sh` automatically falls back to ad-hoc signing (`-`).

## Self-Test

```bash
./build/Desk2XRHost.app/Contents/MacOS/Desk2XRHost --self-test
```

## Create Distributable DMG

```bash
./build_dmg.sh
```

This generates `host-macos/build/Desk2XRHost-macOS-v<version>-<arch>.dmg` with a drag-to-Applications layout.

## Permissions

1. Copy `Desk2XRHost.app` to `/Applications` and launch it.
2. Grant **Screen Recording** permission in **System Settings → Privacy & Security → Screen & System Audio Recording**.
3. Grant input control permission in **System Settings → Privacy & Security → Accessibility** (on newer macOS releases, also check **System & App Protection Override** if prompted).
4. Click the `Desk2XR` menu bar icon → **Show Pairing QR...** and scan with the Desk2XR Android XR app.

## Features

- Hardware HEVC / H.264 capture & streaming via `ScreenCaptureKit` + `VideoToolbox`
- Individual window streaming & thumbnails
- System audio streaming (`KDA1`, 48 kHz Stereo PCM16) with automatic host mute/restore
- Native virtual displays (`CGVirtualDisplay`) with dynamic resolution, HiDPI, layout, and aspect adaptation
- AR-Only mode & Physical Display Blackout (capture-excluded overlay windows)
- Proto v2 (`KDV2`) + AES-256-GCM encrypted input (`KDE1`/`KDE2`/`KUE1`/`KUE2`), ABR bitrate adaptation, and Spatial Deck shortcuts
- Bidirectional clipboard sync (text, PNG images, and `D2XF` v1 file/folder bundles)
- Spatial keyboard bridge (`/kb_bridge`, `KDK1`)
- Automatic USB ADB reverse bridge (`adb reverse tcp:49152`) when `adb` is installed
- Launch at Login (`SMAppService`) and automatic English / Japanese menu localization
