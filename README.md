<details>
<summary>Language</summary>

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
  <strong><a href="https://groups.google.com/g/desk2xr-testers">1. Join Tester Google Group</a></strong> &rarr;
  <strong><a href="https://play.google.com/apps/testing/com.k_root.desk2xr">2. Install on Google Play</a></strong> &middot;
  <strong><a href="https://github.com/Torch-Katsuragi/desk2xr/releases/latest">3. Download Windows Host (.exe)</a></strong> &middot;
  <a href="https://torch-katsuragi.github.io/desk2xr/beta/">35-Language Beta Guide</a>
</p>

<p align="center">
  <img src="docs/assets/demo.gif" alt="Desk2XR demo in Android XR Home Space: multi-PC colored windows, cross-OS keyboard/mouse input, and zero-touch screenshot sync" width="100%">
</p>
<details>
<summary>📸 More Screenshots (One-Scan QR Pairing &amp; Spatial Monitor Layout)</summary>
<br>
<p align="center">
  <img src="docs/assets/homespace-multimonitor.jpg" alt="Desk2XR running multiple Windows 11 physical and virtual monitors alongside native YouTube XR in XREAL AURA Home Space" width="100%">
</p>
<p align="center">
  <img src="docs/assets/qr-pairing-layout.jpg" alt="Desk2XR QR Pairing and Spatial Monitor Layout Canvas in Android XR Home Space" width="100%">
</p>
</details>

## Install & Quick Start (3 Steps)

Google Play Closed Beta (`Alpha`) is **self-serve with instant access** — no waiting for manual email invites:

1. **Install Desk2XR on XREAL AURA / Android XR — or any Android 11+ Phone / Tablet** *(Google Play Store — strongly recommended)*:
   - First, join the [**Tester Google Group**](https://groups.google.com/g/desk2xr-testers) using the same Google account signed in on your device.
   - Next, open the [**Google Play Opt-in Page**](https://play.google.com/apps/testing/com.k_root.desk2xr) (or direct [Play Store link](https://play.google.com/store/apps/details?id=com.k_root.desk2xr) after opting in) to become a tester and install Desk2XR (see also the [35-language Beta Guide](https://torch-katsuragi.github.io/desk2xr/beta/)). **Standard Android 11+ phones and tablets are welcome** — Desk2XR works on them as a portable Windows second monitor, and keeping it installed for 14 days directly helps unlock public Google Play release (`12 testers × 14 days` requirement).
   - *(Please prefer Google Play above if possible so your install counts toward the 12-tester public release goal! For devices without Google Play, manual sideloading via `Desk2XR-AndroidXR-v0.3.6.apk` is available on [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest).)*
2. **Install Windows Host on your Windows 10 / 11 PC**:
   - Download and run [**`Desk2XR-Host-Setup-v0.3.6.exe`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (the wizard sets up Start Menu, auto-start, Windows Firewall, optional `Desk2XRHostService` UAC access, MttVDD virtual displays, and built-in one-tap updates; a portable `Desk2XRHost-Windows-x64.zip` is also available).
3. **Scan QR & Open Your Monitors**:
   - Launch **Desk2XR Host** on your PC (a pairing QR code appears), tap **QR Pair** in Desk2XR on your headset to scan it, and tap any monitor thumbnail (or **Open All Monitors**) to float your Windows screens in Home Space.

## Key Features

- **Home Space Multi-Window Coexistence**: Spawn each PC monitor or individual app window as an independent spatial window alongside other Android XR apps
- **One-Scan QR Pairing**: Scan the QR code displayed on the Windows host with your XR device's camera to automatically configure IP addresses, port, recommended codec, and a one-time pairing key
- **Seamless USB Wired & Wi-Fi / Tailscale Handover**: Automatically detects and switches between `adb reverse` USB wired bridge and LAN / Tailscale
- **10-bit HEVC (`Main10`) Low-Latency Streaming**: NVIDIA NVENC D3D11 zero-copy encoding with Media Foundation fallback (Intel Quick Sync / AMD) and real-time QoS frame/input prioritization
- **Virtual Displays & Live Aspect-Ratio Reshaping**: Integrates with Virtual Display Driver (MttVDD) to turn off physical monitors (AR-Only mode) while running up to 4 virtual screens; features a Resolution x Aspect Ratio x Portrait matrix, Default Virtual Monitor presets, DPI scaling, live spatial window reshaping in Home Space when changing aspect ratios or resizing corners, and drag-and-drop monitor layout rearrangement
- **Zero-Popup `PC Input -> XR` Crossover, Touch & Keyboard**: Seamlessly steer Android XR apps and streamed PC monitors using your PC mouse and physical keyboard (including Windows IME conversion, silent IME switching via `WRITE_SECURE_SETTINGS`, and two-way clipboard sync), or switch per-monitor between 10-point multi-touch and mouse mode
- **UAC & Secure Desktop Support**: Optional `Desk2XRHostService` lets you view and interact with Windows UAC / administrator prompts cleanly
- **Driverless Two-Way Audio**: Streams PC audio via Windows 11 Process Loopback (no virtual audio driver install required, with soft-knee limiter boost and auto-mute PC) plus XR microphone forwarding to PC
- **One-Tap Remote Host Update & 35 Languages**: Detect Windows Host updates right on the XR home screen to download, SHA-256 verify, install, and auto-reconnect in one tap; features a monochrome two-pane Android settings UI across 35 languages and a localized feedback form

## Example Setup: Multi-PC Spatial KVM

With Desk2XR, a single physical keyboard and mouse connected only to your primary PC (**PC 1**) can steer **PC 1**, native Android XR apps, and an independent **PC 2** (with no keyboard or mouse attached) side-by-side inside Home Space, complete with per-PC colored frames and shared clipboard (`Ctrl+V` screenshots across PCs):

<p align="center">
  <img src="docs/assets/multi-pc-spatial-kvm.png" alt="Desk2XR Multi-PC Spatial KVM hardware and Home Space setup diagram: PC 1 with 1 keyboard/mouse and standalone PC 2 both connecting to Android XR, expanding color-coded virtual monitors alongside XR Apps with shared clipboard" width="88%">
</p>

## Requirements

- **Windows PC (Host)**: Windows 10 / 11 (x64). NVIDIA GPU recommended (NVENC 10-bit HEVC), with Media Foundation hardware fallback for Intel/AMD GPUs. Optional [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest) for virtual monitors.
- **Android XR / Android (Client)**: Android 11 (API 30)+ — Android XR devices (e.g., XREAL AURA) as well as standard Android smartphones and tablets (works as a wireless/USB Windows second monitor).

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

- Desk2XR is built with AI coding agents and welcomes verified, high-quality AI-assisted / AI-authored PRs — no real-name DCO sign-off or prior Issue required for small changes, and English, Japanese, or AI-translated PRs are all welcome.
- Point AI agents to [`AGENTS.md`](AGENTS.md) for architecture rules and build/test commands.
- Submitted PRs may be adopted partially, refactored, or re-implemented before merging to preserve simplicity and architectural fit, with contributor credit in release notes and Acknowledgments.
- See [CONTRIBUTING.md](CONTRIBUTING.md) for full guidelines.

## License

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — see [LICENSE](LICENSE) for details.
