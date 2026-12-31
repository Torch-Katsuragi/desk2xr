# Privacy Policy — Desk2XR

Last updated: 2026-12-31

Desk2XR ("the App") is open-source software distributed under the GNU General Public License v3.0 or later (`GPL-3.0-or-later`), with contributions dual-licensed under `GPL-3.0-or-later` and `Apache-2.0`.

## 1. Data Collection and Transmission

- **Zero personal data collection**: The App does not collect, store, sell, or transmit any personal information, usage analytics, crash reports, or telemetry to the developer or any third party.
- **Direct device-to-device communication only**: All screen video, audio, touch/mouse/keyboard/gamepad input, clipboard items, files, and reverse-streamed AR view frames are transmitted directly between your own Windows, macOS, or Ubuntu Linux PC and your Android XR device over your local network (LAN / private VPN) or direct USB cable. No Desk2XR cloud servers or relay servers are operated or used.
- **Optional built-in Tailscale (`tsnet`, disabled by default)**: Local LAN, USB (`adb reverse`), and existing OS-level VPNs work without contacting any external servers. Only when you explicitly enable the optional built-in Tailscale feature and sign in with your own Tailscale account does the embedded `tailscale.com/tsnet` (`BSD-3-Clause`) module communicate with Tailscale's coordination and DERP relay servers to establish end-to-end WireGuard-encrypted peer connections between your own devices. Built-in Tailscale is compiled with `ts_omit_logtail` so no Tailscale telemetry logs are uploaded, and its node keys and state are stored strictly locally (`tsnet-state` on your device).
- **Local storage only**: Pairing tokens, host IP addresses, monitor and spatial layout presets, and UI preferences (selected language, bitrate, codec, audio boost) are stored solely in local app preferences (`SharedPreferences` on Android / local host config files on Windows, macOS, and Ubuntu Linux) on your own devices.
- **Local reverse broadcast and AI loopback endpoint**: When you enable `AURA View -> PC`, optional MP4 recordings are saved locally to `Videos\Desk2XR`, virtual camera/microphone/`Spout2` streams remain strictly local on your PC, and the optional local AI frame endpoint binds exclusively to loopback (`127.0.0.1:49164`).

## 2. Permissions Used on Android

- `INTERNET` / `ACCESS_NETWORK_STATE` / `ACCESS_WIFI_STATE` / `CHANGE_WIFI_MULTICAST_STATE`: Used solely to discover and connect to your Desk2XR Host on your local network, USB `adb reverse` bridge, or opt-in Tailscale tailnet.
- `CAMERA` (optional, requested on demand): Used solely on-device to scan the pairing QR code displayed on your Windows, macOS, or Ubuntu Linux PC screen. Camera frames are processed transiently in memory and are never saved or transmitted.
- `RECORD_AUDIO` / `MODIFY_AUDIO_SETTINGS` (optional, requested on demand): Used solely when you explicitly enable microphone forwarding or audio routing to stream voice input directly to your paired PC and adjust local playback volume. Audio is never written to storage or sent to external servers.
- `READ_MEDIA_IMAGES` (Android 13+) / `READ_EXTERNAL_STORAGE` (Android 12 and lower, optional, requested on demand): Used solely when you enable "Auto-Sync AURA Screenshots" to detect newly captured screenshots on your Android XR device via `MediaStore` and copy them directly to your paired PC's clipboard over your local network, USB connection, or opt-in Tailscale tailnet. Existing photo libraries are never scanned, indexed, or uploaded, and no image data is ever transmitted to external servers.
- `FOREGROUND_SERVICE` / `FOREGROUND_SERVICE_MEDIA_PROJECTION` / `POST_NOTIFICATIONS` (optional, requested on demand): Used solely when you explicitly start `AURA View -> PC` via Android's standard `MediaProjection` consent dialog to show an active foreground notification and stream your selected screen or single app directly to your paired PC.
- `HEAD_TRACKING` / `HAND_TRACKING` (Android XR system permissions): Used solely on-device for spatial window placement, optional Full Space cockpit interactions, bare-hand gestures, and optional experimental PCVR pose/hand input sent directly to your own paired PC. Tracking data is never stored or uploaded to external servers.
- `WRITE_SECURE_SETTINGS` (optional privileged permission, granted only if you run the ADB setup): Used solely for silent automatic switching to the Desk2XR PC keyboard IME while steering XR apps with your PC's physical keyboard. No other system settings are modified.
- `WAKE_LOCK` / `VIBRATE`: Used solely to keep active streaming sessions awake and provide haptic feedback during interactions.

## 3. Contact

If you have any questions about this privacy policy, please open an issue at:
https://github.com/Torch-Katsuragi/desk2xr/issues
