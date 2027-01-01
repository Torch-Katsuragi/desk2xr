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

A low-latency multi-monitor and multi-window Windows, macOS, and Ubuntu Linux PC streaming system for Android XR (such as XREAL AURA) running directly inside **Home Space**.

Instead of locking you inside an isolated Full Space environment, Desk2XR lets you place your Windows physical displays, virtual displays, and individual app windows side-by-side with YouTube XR, browsers, and any other Android XR apps.

<p align="center">
  <strong><a href="https://groups.google.com/g/desk2xr-testers">1. Join Tester Google Group</a></strong> &rarr;
  <strong><a href="https://play.google.com/apps/testing/com.k_root.desk2xr">2. Install on Google Play</a></strong> &middot;
  <strong><a href="https://github.com/Torch-Katsuragi/desk2xr/releases/latest">3. Download Host (Windows .exe / macOS .dmg / Ubuntu .deb)</a></strong> &middot;
  <a href="https://torch-katsuragi.github.io/desk2xr/beta/">35-Language Beta Guide</a> &middot;
  <strong><a href="https://discord.gg/ZeGF6suAHf">Discord (Oberg's Workbench)</a></strong>
</p>

<p align="center">
  <img src="docs/assets/demo.gif" alt="Desk2XR v0.4.2 demo in XREAL AURA: unified taskbar hover thumbnail preview, floating Windows App Windows with live resize, Krita drawing, and Windows 11, macOS, and Ubuntu Linux side-by-side in the optional Full Space cockpit" width="100%">
</p>
<details>
<summary>More Screenshots (One-Scan QR Pairing &amp; Spatial Monitor Layout)</summary>
<br>
<p align="center">
  <img src="docs/assets/fullspace-appwindows.jpg" alt="Desk2XR v0.4.2 floating Krita creative App Window alongside the unified taskbar hub, Chrome, and macOS in XREAL AURA" width="100%">
</p>
<p align="center">
  <img src="docs/assets/homespace-multimonitor.jpg" alt="Desk2XR running multiple Windows 11 physical and virtual monitors alongside native YouTube XR in XREAL AURA Home Space" width="100%">
</p>
<p align="center">
  <img src="docs/assets/qr-pairing-layout.jpg" alt="Desk2XR QR Pairing and Spatial Monitor Layout Canvas in Android XR Home Space" width="100%">
</p>
<p align="center">
  <img src="docs/assets/fullspace-rightclick-gesture.gif" alt="Desk2XR bare-hand right-click gesture in Full Space: keep index finger straight and pinch thumb + middle finger to open context menus instantly" width="84%">
</p>
</details>

## Install & Quick Start (3 Steps)

Google Play Closed Beta (`Alpha`) is **self-serve with instant access** — no waiting for manual email invites:

1. **Install Desk2XR on XREAL AURA / Android XR** *(Google Play Store — strongly recommended)*:
   - First, join the [**Tester Google Group**](https://groups.google.com/g/desk2xr-testers) using the same Google account signed in on your headset.
   - Next, open the [**Google Play Opt-in Page**](https://play.google.com/apps/testing/com.k_root.desk2xr) (or direct [Play Store link](https://play.google.com/store/apps/details?id=com.k_root.desk2xr) after opting in) to become a tester and install Desk2XR from Google Play (see also the [35-language Beta Guide](https://torch-katsuragi.github.io/desk2xr/beta/)).
   - *(Please prefer Google Play above if possible so your install counts toward the 12-tester × 14-day public release goal! For devices without Google Play, manual sideloading via `Desk2XR-AndroidXR-v*.apk` is available on [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest).)*
2. **Install Host on your PC (Windows 10/11, macOS, or Ubuntu 24.04+ Linux)**:
   - **Windows**: Download and run [**`Desk2XR-Host-Setup-v*.exe`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (supports both x64 and ARM64; sets up Start Menu, auto-start, Windows Firewall, optional `Desk2XRHostService` UAC access, MttVDD virtual displays, optional ViGEmBus gamepad driver, and built-in one-tap updates; portable `Desk2XRHost-Windows-x64.zip` and `arm64.zip` are also available).
   - **macOS**: Download [**`Desk2XRHost-macOS-*.dmg`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) and drag **Desk2XR Host** to Applications.
   - **Ubuntu / Linux**: Download [**`Desk2XRHost-Linux-x64.deb`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (or `arm64.deb`, Ubuntu 24.04+ GNOME Wayland + PipeWire) and install with `sudo dpkg -i Desk2XRHost-Linux-*.deb && sudo apt-get install -f`. Portable `.tar.gz` archives are also available.
3. **Scan QR & Open Your Monitors**:
   - Launch **Desk2XR Host** on your PC (a pairing QR code appears), tap **QR Pair** in Desk2XR on your headset to scan it, and tap any monitor thumbnail (or **Open All Monitors**) to float your Windows screens in Home Space.

## Key Features

- **Home Space Multi-Window Coexistence**: Spawn each PC monitor or individual app window as an independent spatial window alongside other Android XR apps
- **One-Scan QR Pairing**: Scan the QR code displayed on the Windows host with your XR device's camera to automatically configure IP addresses, port, recommended codec, and a one-time pairing key
- **Seamless USB Wired & Wi-Fi / Tailscale Handover**: Automatically detects and switches between `adb reverse` USB wired bridge and LAN / Tailscale with fast Happy-Eyeballs probing, Tailscale / WAN-aware Adaptive Bitrate (ABR), and Protocol v2 (`HKDF-SHA256` encrypted input & 1024-bit anti-replay)
- **AV1 & 10-bit HEVC (`Main10`) Low-Latency Streaming**: Supports hardware AV1 (8-bit), 10-bit HEVC, and H.264 via NVIDIA NVENC D3D11 zero-copy encoding or Media Foundation hardware fallback (Intel / AMD / Qualcomm), with live codec & bitrate switching, real-time QoS prioritization, and pure-black SDR rendering for optical see-through displays
- **Virtual Displays & Live Aspect-Ratio Reshaping**: Integrates with Virtual Display Driver (MttVDD) to turn off physical monitors (AR-Only mode) while running up to 4 virtual screens; features a Resolution x Aspect Ratio x Portrait matrix (including `2160p` 4K & `21:9` / `32:9` ultrawide), Default Virtual Monitor presets, DPI scaling, live spatial window reshaping in Home Space when changing aspect ratios or resizing corners, and drag-and-drop monitor layout rearrangement
- **Zero-Popup `PC Input -> XR` Crossover, Touch, Quick Deck & Keyboard**: Seamlessly steer Android XR apps and streamed PC monitors using your PC mouse and physical keyboard (including Windows IME conversion, silent IME switching via `WRITE_SECURE_SETTINGS`, per-PC KB/mouse sharing auto-restore on connect, and two-way clipboard sync), switch per-monitor between 10-point multi-touch and mouse mode, or enable the optional Quick Deck pinch shortcut toolbar (sticky Ctrl/Shift/Alt/Win, wheel scroll, Copy/Paste/Undo/Snip)
- **Bluetooth Gamepad Passthrough**: Forward Bluetooth controllers paired to your XR device as a native Xbox 360 controller on Windows via ViGEmBus (with one-tap host driver install, rumble vibration feedback, and a 200ms disconnect safety neutral watchdog)
- **UAC & Secure Desktop Support**: Optional `Desk2XRHostService` lets you view and interact with Windows UAC / administrator prompts cleanly
- **Driverless Two-Way Audio & Per-App Spatial Audio (`v0.4.2`)**: Streams PC audio via end-to-end 48kHz `float32` Windows 11 Process Loopback (no virtual audio driver install required, with soft-knee limiter boost and auto-mute PC), on-demand per-app spatial audio routing (`KDA2`) for App Windows, and XR microphone forwarding to PC
- **Live `AURA View -> PC`, Virtual Camera & 3-Ch Audio Mixer**: Stream the full 3D Home Space or a single 2D app (chosen directly in Android's standard `MediaProjection` prompt, no Developer Mode required) to a dedicated GPU-accelerated Windows preview window with zero-transcode MP4 + AAC recording (`F9` -> `Videos\Desk2XR`), automatic Windows 11 Virtual Camera (`Desk2XR AURA Camera`), dedicated `Desk2XR Broadcast Mic`, and `Spout2` output for OBS, Discord, Zoom, Chrome, or YouTube Studio — complete with a collapsible 3-channel visual audio mixer (`AURA App` including other connected PCs/Macs without echoing the receiving PC, `AURA Mic`, `PC Sound`), live VU meters, and automatic UI language sync with the streaming headset
- **One-Tap 3-OS Host Self-Update & 35 Languages (`v0.4.2`)**: Detect Windows, macOS (with TCC-preserving local cert re-signing), and Ubuntu/Linux (portable swap & `.deb` Polkit helper) host updates right on the XR home screen to download, SHA-256 verify, install, and auto-reconnect in one tap; features a monochrome two-pane Android settings UI across 35 languages and a localized feedback form
- **Optional Full Space Spatial Cockpit (`v0.4.2`)**: Toggle between Home Space coexistence and an optional Full Space multi-window cockpit featuring smoothed head-turn passthrough dimming (12.5% max transparency, 1.0s pre-fade hold), customizable secondary-hand palm gesture bar, Spatial Pose v2, OpenXR hand-tracking resume recovery, XR preset action menu, two-layer monitor/spatial presets, 6DoF group placement, follow mode, focus-linked host tab switching, and bare-hand `Index-Up + Middle-Pinch` instant right-click (plus 0.55s pinch-hold right-click parity in Mouse Mode and macOS Touch Mode)
- **App Window Mode, 3-OS Launcher, Anti-Occlusion & IME Overlay (`v0.4.4`)**: Browse pinned taskbar/Dock/GNOME Favorites apps and running PC windows across Windows, macOS (popup/dropdown compositing & Dock parity), and Ubuntu Linux (Mutter `RecordWindow`, GNOME Shell bridge, PipeWire Wayland CSD crop) in a unified icon grid with deduplicated matching, multi-window badges, and hover thumbnails (`×` close); includes non-admin no-VDD Apps tab default, aspect-preserving Full Space live resize, native Jump Lists, on-demand GPU overlays (`#32768`, Chromium/Electron, Qt, WinUI3, WebView2), dynamic anti-occlusion for occluded browser/Electron/Firefox video, 0 Mbps idle keepalive, off-view FPS capping, zero-copy frame borrowing, 1:1 odd-size cropping, notification relay, BT keyboard grab, secure ASCII soft keyboard, Win11 IME overlay, `rcWork` clamp, `AURA View` capture, Start/Search/Quick Settings flyouts, and reliable Apps-tab AR-Only/blackout recovery
- **3-OS Remote `Lock PC`, Lock/UAC Tile & Auto-Lock (`v0.4.4`)**: Lock any connected Windows, macOS, or Ubuntu Linux PC from the XR hub, open lock/UAC screens automatically across all 3 OSes (including a dedicated Lock/UAC status tile in the Apps tab, macOS lock-screen wake & ASCII key injection), and auto-lock workstations on unexpected disconnects when physical screens are hidden
- **Built-in Zero-VPN Tailscale Across All 4 OSes (`v0.4.5`)**: Optional embedded userspace Tailscale (`tsnet`, BSD-3-Clause) on Windows, macOS, Ubuntu Linux hosts and Android XR with zero separate VPN app or `VpnService` permission required; auto-yields to OS Tailscale when active, routes encrypted input via dedicated TCP/UDP relay lanes, prunes unused Go packages (~21–23% smaller), and localizes Tailscale settings into all 35 UI languages ([guide](docs/tailscale-remote-access.md))
- **Per-Tab Window Workspace Save/Restore & Aspect-Safe App Windows (`v0.4.6`)**: Automatically saves and restores window size, position, and minimize state per `Monitors`/`Apps` tab using unique `HWND + PID + ProcessCreateTime` identity (keeping multi-window browsers distinct), minimizes unseen windows on tab return, restores exact 3D panel pose/size/scale in Full Space only without auto-opening in Home Space, syncs staged resize state, repairs topology-collapsed windows, and scales sub-256px App Windows proportionally
- **Experimental Full Space PCVR, Stereo 3D, Control Tab & Hardening (`v0.5.0`)**: Adds experimental Full Space SteamVR / PCVR direct-mode overlay (`driver_desk2xr.dll`) with 26-joint skeletal hand tracking, virtual Valve Index controllers (auto-yielding whenever external SteamVR controllers are connected), VRChat / Generic PCVR input profiles, right-stick X turn mode, neck-pivot seated pose, and per-VR-app speaker mute on exit; adds SBS / Top-Bottom stereo 3D auto-detection with one-tap switching, an integrated Control tab with master speaker/mic (0–200%), composite Quick Action mute, per-target spatial audio, lock/stash/connectivity states, selective 50%-opacity white focus frame, 35-language Windows Host UI & Inno Setup installer, thermal/crash-safe `MediaCodec` teardown, and non-default USB port parity (thanks to `@NV7150`)
- **PCVR Push-Frame Viewport, Native Grab/Use/Drop, Dance Lock & Guide Video (`v0.5.1`)**: Adds a dedicated VR Settings tab with automatic optics calibration and 3 viewport modes (Push-Frame default for zero distortion + full edge-UI access, Direct 100%, and Wide Fit); adds native 3-finger hand Grab/Use/Drop (with peace/rock-on false-grab guard), left-pinky Quick Menu (short pinch) / Dance Lock (long hold with live 31-bone finger tracking & spatial HUD toast), right-hand Action Menu 2D drag, full VRChat vs Generic PCVR 2-system gesture separation, independent per-side KB/mouse hand suppression, `M`/`V` mic phase-inversion & sustained PTT fix, mouse Grab/Use/Drop/Wheel + `F2` native PC mouse passthrough, gamepad `LB`/`RB`/`X`/`L3` parity, and 2D panel soft-keyboard focus fix — see the [Complete PCVR Video Guide (EN, MP4)](https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.5.1/Desk2XR-PCVR-Complete-Guide-v0.5.1-EN.mp4) and [Keyboard & Mouse Cheat Sheet](docs/assets/pcvr-kbm-guide-en.png)
- **PCVR Stability, Performance Monitor & Changelog (0.5.2)**: Eliminates the Android XR Binder/InputEvent JNI local-ref leak (pre-pinch auto-attach with 0ms engage & 2.2s hold keeps the OS pinch cursor and beam working with monitors stowed), adds zero-alloc AES-GCM crypto, ATW/frame-drain pacing & Push-Frame margin fixes, gaze-following VR text HUD, throw follow-through, VRChat keybinds, a pop-out Windows-style AURA Performance Monitor (Java Heap, FPS, thermal headroom, PSS J/N/O & Free RAM), permanent Windows Defender Firewall COM registration (ActiveStore), virtual mic/speaker lease recovery, self-update locked-DLL hardening, ghost window filtering, and an in-app [Changelog](https://torch-katsuragi.github.io/desk2xr/changelog/) link

## Example Setup: Multi-PC Spatial KVM

With Desk2XR, a single physical keyboard and mouse connected only to your primary PC (**PC 1**) can steer **PC 1**, native Android XR apps, and an independent **PC 2** (with no keyboard or mouse attached) side-by-side inside Home Space, complete with per-PC colored frames and shared clipboard (`Ctrl+V` screenshots across PCs):

<p align="center">
  <img src="docs/assets/multi-pc-spatial-kvm.png" alt="Desk2XR Multi-PC Spatial KVM hardware and Home Space setup diagram: PC 1 with 1 keyboard/mouse and standalone PC 2 both connecting to Android XR, expanding color-coded virtual monitors alongside XR Apps with shared clipboard" width="88%">
</p>

## Live `AURA View -> PC` Streaming, Virtual Camera & 3-Ch Audio Mixer

Stream or demo what you see inside Home Space straight to a Windows 11 PC — select **`Desk2XR AURA Camera`** and **`Desk2XR Broadcast Mic`** in OBS, Discord, Zoom, or YouTube Studio, balance **`AURA App`**, **`AURA Mic`**, and **`PC Sound`** on the built-in 3-channel live VU mixer, or record lossless MP4 clips with **`F9`**:

<p align="center">
  <img src="docs/assets/aura-view-stream.gif" alt="Desk2XR v0.3.22 streaming XREAL AURA live AR view to Windows 11 PC with 3-channel audio mixer, Virtual Camera, Broadcast Mic, and direct MP4 recording alongside multi-PC spatial windows" width="88%">
</p>

## Requirements

- **Windows PC (Host)**: Windows 10 / 11 (x64 or ARM64). NVIDIA GPU recommended (NVENC AV1 / 10-bit HEVC), with Media Foundation hardware fallback for Intel / AMD / Qualcomm GPUs. Optional [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest) for virtual monitors and optional [ViGEmBus](https://github.com/nefarius/ViGEmBus/releases/latest) for gamepad passthrough.
- **macOS (Host)**: macOS with ScreenCaptureKit & VideoToolbox support (`Desk2XRHost-macOS-*.dmg`).
- **Ubuntu / Linux (Host)**: Ubuntu 24.04 LTS+ with GNOME 46+ Wayland & PipeWire (x64 or ARM64). Supports Mutter virtual displays, H.264/HEVC (optional VAAPI/NVENC), virtual mic, `/dev/uinput` gamepad, and `evdev`/ADB keyboard bridge (`Desk2XRHost-Linux-*.deb` / `.tar.gz`).
- **Android XR (Client)**: Android 11 (API 30)+ / Android XR device (e.g., XREAL AURA).

## Building from Source

```powershell
# 1. Build and self-test the Windows Host
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Build the Android XR APK
cd android-xr
.\gradlew.bat assembleDebug

# 3. Package release ZIP / APK into dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. Build, self-test, and package the Linux Host (Ubuntu 24.04+)
./host-linux/package.sh

# 5. Build the macOS Host & DMG (macOS)
cd host-macos
./build_dmg.sh

# 6. Run privacy & PII check
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## Privacy & Security

- All video, audio, input, and clipboard traffic stays strictly between your own PC and Android XR device over your local network or USB cable.
- Zero telemetry, zero cloud relay, zero analytics, and zero account registration.
- See [PRIVACY.md](PRIVACY.md) for the full privacy policy.

## Community & Feedback

- Discord (English / Japanese): [Oberg's Workbench](https://discord.gg/ZeGF6suAHf) — impressions, setup help, bug reports, and ideas
- GitHub Issues: [Torch-Katsuragi/desk2xr/issues](https://github.com/Torch-Katsuragi/desk2xr/issues)
- Website: [sleeptree.jp/desk2xr](https://sleeptree.jp/desk2xr)

## Contributing & AI PR Policy

- Desk2XR is built with AI coding agents and welcomes verified, high-quality AI-assisted / AI-authored PRs — no real-name DCO sign-off or prior Issue required for small changes, and English, Japanese, or AI-translated PRs are all welcome.
- Point AI agents to [`AGENTS.md`](AGENTS.md) for architecture rules and build/test commands.
- Submitted PRs may be adopted partially, refactored, or re-implemented before merging to preserve simplicity and architectural fit, with contributor credit in release notes and Acknowledgments.
- See [CONTRIBUTING.md](CONTRIBUTING.md) for full guidelines.

## Special Thanks

See [`special-thanks/`](special-thanks/README.md) for contributor credits, including [Oberg](special-thanks/Oberg.md) and [@NV7150](special-thanks/NV7150.md).

## License

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — see [LICENSE](LICENSE) for details.
