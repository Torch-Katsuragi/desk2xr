<details>
<summary>🌐 <b>Language / 言語 / 语言 / 언어</b> (English · 日本語 · 한국어 · 简体中文 · 繁體中文 · Deutsch · Français · Español · Português · Русский)</summary>

- **English** (Current)
- [日本語 (Japanese)](docs/readme/README.ja.md)
- [한국어 (Korean)](docs/readme/README.ko.md)
- [简体中文 (Simplified Chinese)](docs/readme/README.zh-CN.md)
- [繁體中文 (Traditional Chinese)](docs/readme/README.zh-TW.md)
- [Deutsch (German)](docs/readme/README.de.md)
- [Français (French)](docs/readme/README.fr.md)
- [Español (Spanish)](docs/readme/README.es.md)
- [Português (Portuguese)](docs/readme/README.pt.md)
- [Русский (Russian)](docs/readme/README.ru.md)

</details>

# Desk2XR

A low-latency multi-monitor and multi-window Windows PC streaming system for Android XR (such as XREAL AURA) running directly inside **Home Space**.

Instead of locking you inside an isolated Full Space environment, Desk2XR lets you place your Windows physical displays, virtual displays, and individual app windows side-by-side with YouTube XR, browsers, and any other Android XR apps.

<p align="center">
  <img src="docs/assets/homespace-multimonitor.jpg" alt="Desk2XR running multiple Windows 11 physical and virtual monitors alongside native YouTube XR in XREAL AURA Home Space" width="100%">
</p>
<details>
<summary>📸 More Screenshots (One-Scan QR Pairing &amp; Spatial Monitor Layout)</summary>
<br>
<p align="center">
  <img src="docs/assets/qr-pairing-layout.jpg" alt="Desk2XR QR Pairing and Spatial Monitor Layout Canvas in Android XR Home Space" width="100%">
</p>
</details>

## Key Features

- **Home Space Multi-Window Coexistence**: Spawn each PC monitor or individual app window as an independent spatial window alongside other Android XR apps
- **One-Scan QR Pairing**: Scan the QR code displayed on the Windows host with your XR device's camera to automatically configure IP addresses, port, recommended codec, and a one-time pairing key
- **Seamless USB Wired & Wi-Fi / Tailscale Handover**: Automatically detects and switches between `adb reverse` USB wired bridge and LAN / Tailscale
- **10-bit HEVC (`Main10`) Low-Latency Streaming**: NVIDIA NVENC D3D11 zero-copy encoding with Media Foundation fallback (Intel Quick Sync / AMD)
- **Virtual Displays & Live Aspect-Ratio Reshaping**: Integrates with Virtual Display Driver (MttVDD) to turn off physical monitors (AR-Only mode) while running up to 4 virtual screens; features a Resolution x Aspect Ratio x Portrait matrix, Default Virtual Monitor presets, DPI scaling, live spatial window reshaping in Home Space when changing aspect ratios or resizing corners, and drag-and-drop monitor layout rearrangement
- **Zero-Popup `PC Input -> XR` Crossover, Touch & Keyboard**: Seamlessly steer Android XR apps and streamed PC monitors using your PC mouse and physical keyboard (including Windows IME conversion, silent IME switching via `WRITE_SECURE_SETTINGS`, and two-way clipboard sync), or switch per-monitor between 10-point multi-touch and mouse mode
- **UAC & Secure Desktop Support**: Optional `Desk2XRHostService` lets you view and interact with Windows UAC / administrator prompts cleanly
- **Two-Way Audio**: Low-latency PC audio playback on XR (with soft-knee limiter boost and auto-mute PC) and XR microphone forwarding to PC
- **Monochrome Android Settings UI & 35 Languages**: Two-pane settings interface with automatic OS locale detection, manual switching across all 35 supported languages, and an integrated localized feedback form

## Join the Google Play Closed Beta Test

Google Play Closed Testing (`Alpha`) is now live! Join to install and receive automatic updates directly from the Play Store. See our multi-language guide (35 languages supported):

- Beta Tester Page: https://torch-katsuragi.github.io/desk2xr/beta/

## Quick Start (5 Steps)

1. Download `Desk2XR-AndroidXR-v0.3.0.apk` from [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (or join via [Google Play Beta](https://torch-katsuragi.github.io/desk2xr/beta/)), install it on your XREAL AURA / Android XR device, and launch it.
2. Download and run `Desk2XR-Host-Setup-v0.3.0.exe` from the same [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) page on your Windows PC (the installer wizard configures Start Menu, auto-start, Windows Firewall, UAC system service, and optional MttVDD virtual displays; a portable `Desk2XRHost-Windows-x64.zip` is also available).
3. When Desk2XR Host launches, a pairing QR code appears on your Windows PC screen.
4. Tap **QR Pair** in the XR app and point the camera at the QR code on your PC.
5. Connection settings are configured automatically; tap any monitor thumbnail (or **Open All Monitors**) to open it in Home Space.

## Requirements

- **Windows PC (Host)**: Windows 10 / 11 (x64). NVIDIA GPU recommended (NVENC 10-bit HEVC), with Media Foundation hardware fallback for Intel/AMD GPUs. Optional [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest) for virtual monitors.
- **Android XR (Client)**: Android 11 (API 30)+ / Android XR device (e.g., XREAL AURA).

## Building from Source

```powershell
# 1. Build and self-test the Windows Host
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Build the Android XR APK
cd android-xr
gradle assembleDebug

# 3. Package release ZIP / APK into dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. Run privacy & PII check
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## Privacy & Security

- All video, audio, input, and clipboard traffic stays strictly between your own PC and Android XR device over your local network or USB cable.
- Zero telemetry, zero cloud relay, zero analytics, and zero account registration.
- See [PRIVACY.md](PRIVACY.md) for the full privacy policy.

## Contributing & AI PR Policy

- Desk2XR is built with AI coding agents and welcomes verified, high-quality AI-assisted / AI-authored PRs.
- Submitted PRs may be adopted partially, refactored, or re-implemented before merging to preserve simplicity and architectural fit.
- See [CONTRIBUTING.md](CONTRIBUTING.md) for full guidelines.

## License

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — see [LICENSE](LICENSE) for details.
