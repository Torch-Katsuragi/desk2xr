# AGENTS.md

Guide for AI coding agents (Claude Code, Codex, Cursor, Antigravity, etc.) contributing to **Desk2XR**.

## 1. Project Overview & Non-Negotiable Invariants

1. **Android XR Home Space Coexistence by Default (Optional Full Space Mode)**:
   - Every streamed PC monitor or individual app window runs by default as an independent **Home Space** window (`StreamWindowActivity` with `documentLaunchMode="always"`) so users can place Windows screens side-by-side with YouTube XR, browsers, and other XR apps.
   - An optional user-toggled **Full Space** spatial multi-window cockpit mode (`FullSpaceSessionController.kt`) is also provided using Jetpack XR SceneCore `PanelEntity` windows; **never** remove Home Space coexistence or force Full Space lock-in.
2. **Zero-Bloat Standalone C++20 Windows Host**:
   - `host-windows/` compiles with MSVC (`host-windows\build.bat`) into a single standalone `desk2xr-host.exe` backed strictly by native OS APIs (Win32, D3D11/DXGI, NVENC, Media Foundation, WinHTTP, BCrypt, Windows 11 Process Loopback, UHID/ADB bridge).
   - Keep external runtime dependencies at zero — do not require third-party runtime DLLs or heavy external frameworks.
3. **Zero Telemetry & Strict Local Privacy**:
   - All video, audio, input, and clipboard traffic stays directly between the user's PC and Android XR headset over LAN, Tailscale, or USB (`adb reverse`).
   - **Never** hardcode local user paths (`C:\...` user directories or `$HOME`), real LAN IPs (use `192.168.x.x` in docs), ADB serials, tokens, or personal emails anywhere in source, docs, or binaries.
   - Commit with a GitHub `noreply` email (`@users.noreply.github.com`); `scripts/Test-PrivacyCheck.ps1` enforces this across commits and artifacts.
4. **Keep Content Focused on Desk2XR**:
   - Keep source comments, commit messages, and documentation strictly focused on Desk2XR's own behavior without naming competing third-party products.
5. **Clean-Room & Dual-License Hygiene (`GPL-3.0-or-later` AND `Apache-2.0`)**:
   - Reference and incorporate external headers or specifications strictly from official OS/SDK documentation and permissive-licensed sources (`Apache-2.0`, `MIT`, `BSD`).
   - **Never** copy, translate-port, or link code from third-party copyleft (`GPL`, `AGPL`, `LGPL`) repositories, and never include third-party copyleft-only code in contributions.
6. **English-Only by Default (Minimum 10 Languages When Localizing)**:
   - Keep all repository files, documentation, code comments, commit messages, and GitHub Issues/PRs in **English only** — never append a single second language (such as EN + JA bilingual blocks).
   - Whenever multi-language support is intentionally provided (e.g., localized docs under `docs/readme/`, app/host UI strings, or installer translations), cover **at least 10 languages** (and all 35 languages when adding to existing 35-language tables such as `AppI18n*`, `i18n_win.hpp`, and `desk2xr-host.iss`).

## 2. Repository Map

### Shared Host Headers (`host-common/`)
- `host-common/media_core.hpp`, `fmp4_muxer.hpp`, `mcp_core.hpp` — Cross-platform media hub primitives, 2-track fMP4 muxer, and zero-dependency built-in MCP server shared between Windows and Linux hosts

### Windows Host (`host-windows/`)
- `host-windows/src/main.cpp`, `self_test_win.hpp`, `e2e_test_win.hpp` — Entry point, CLI flags (`--minimized`, `--system-agent`, `--self-test`, `--e2e-test`, `--mcp`), self-test & live socket E2E suites
- `host-windows/src/server.hpp`, `server_api_routes_win.hpp`, `server_audio_input_win.hpp`, `net_http_io.hpp`, `wire_packets.hpp`, `stream_abr.hpp` — HTTP/REST & binary streaming server, modular API/display/clipboard routes, UDP/audio/input/KB-bridge/XR-view handlers, packet structs, ABR controller
- `host-windows/src/shell_taskbar_win.hpp`, `shell_jumplist_win.hpp`, `window_tools_win.hpp` — Unified taskbar UIA/icon extraction, cropped Start/Search/Jump List flyout capture & hit-testing, native Jump List parsing/invocation, app-window icon PNG/DWM resize/Z-order promotion
- `host-windows/src/capture.hpp`, `sources.hpp` — DXGI Desktop Duplication / WGC screen & window capture
- `host-windows/src/encoder_nvenc.hpp`, `encoder_mf.hpp` — 10-bit HEVC NVENC D3D11 zero-copy & Media Foundation fallback (Intel/AMD)
- `host-windows/src/qos_win.hpp` — Process priority (`ABOVE_NORMAL_PRIORITY_CLASS`), EcoQoS disable, frame/input QoS
- `host-windows/src/audio.hpp` — Driverless Windows 11 Process Loopback audio + soft-knee limiter + XR mic forwarding
- `host-windows/src/input.hpp`, `kb_bridge_win.hpp`, `uhid_adb_win.hpp` — Multi-touch/mouse injection + zero-root 200Hz `/dev/uhid` PC-to-XR input crossover
- `host-windows/src/display_ctrl.hpp`, `display_layout_solver.hpp`, `vdd_config_win.hpp` — Virtual Display Driver (`MttVDD`) toggle, DPI scaling, topology layout solver, XML mode config
- `host-windows/src/sys_bridge_win.hpp`, `secure_desktop_win.hpp` — Optional `Desk2XRHostService` Session-1 `SYSTEM` bridge & Winlogon transition/recovery state machine
- `host-windows/src/updater_win.hpp` — WinHTTP `releases/latest` check + BCrypt SHA-256 verification + Inno Setup `/SILENT` auto-update
- `host-windows/src/gui_win.hpp`, `i18n_win.hpp`, `text_json_win.hpp` — Win32 host tray/status window UI, 35-language localization, UTF-8/JSON helpers
- `host-windows/src/usb_bridge.hpp`, `discovery.hpp`, `tsbridge_win.hpp` — `adb reverse` USB bridge, mDNS/LAN discovery, and built-in `tsnet` sidecar supervisor
- `host-windows/src/vr_shared_win.hpp`, `vr_host_win.hpp`, `vr_input_mapper_win.hpp`, `vr_shader_win.hpp`, `vr_driver_dll.cpp`, `host-windows/vrdriver/` — Experimental Full Space SteamVR direct-mode virtual HMD/controller driver (`driver_desk2xr.dll`), D3D11 SBS stereo shader pipeline, IPC/SHM bridge, and input mapper
- `host-windows/installer/desk2xr-host.iss` — Inno Setup 6 wizard (35 languages)

### macOS Host (`host-macos/`)
- `host-macos/src/main.swift`, `HttpServer.swift`, `ConfigStore.swift` — Menu bar / daemon host, HTTP/REST & binary streaming server, `HostConfig` persistence
- `host-macos/src/CapturePipeline.swift`, `VideoEncoder.swift`, `AudioPipeline.swift` — ScreenCaptureKit capture, VideoToolbox H.264/HEVC encoding, audio forwarding
- `host-macos/src/InputInjector.swift`, `KbBridge.swift`, `UsbBridge.swift`, `TsBridgeSupervisor.swift`, `Discovery.swift`, `Updater.swift` — Input injection, spatial keyboard bridge, `adb reverse`, built-in `tsnet` sidecar supervisor, mDNS discovery, update checks
- `host-macos/build_dmg.sh` — Builds `Desk2XRHost.app` and `Desk2XRHost-macOS-*.dmg`

### Linux Host (`host-linux/`)
- `host-linux/src/main.cpp`, `self_test.cpp`, `watchdog.cpp`, `gui_linux.cpp` — Entry point (`--show-ui`, `--install`, `--uninstall`, `--watchdog`, `--self-test`), crash recovery watchdog, GTK4 pairing UI
- `host-linux/src/mutter_backend.cpp` — GNOME Mutter `ScreenCast` (`RecordVirtual`), `DisplayConfig` (`layout-mode` 1/2, HiDPI scaling), `RemoteDesktop` input/touch/clipboard, blackout overlay
- `host-linux/src/video_encoder.cpp`, `audio_pipeline.cpp`, `clipboard_sync.cpp` — FFmpeg H.264/HEVC (optional VAAPI/NVENC), pre-mute null-sink audio redirect & XR virtual mic, event-driven clipboard sync
- `host-linux/src/http_server.cpp`, `discovery.cpp`, `tsbridge_linux.hpp`, `tsbridge_linux.cpp`, `input_crypto.cpp`, `wire_protocol.hpp`, `vk_keymap.hpp` — Proto v1/v2 AES-256-GCM server, dedicated `/input` TCP lane, built-in `tsnet` sidecar supervisor, ABR jitter guard, VK/Numpad/JIS keymap
- `host-linux/src/gamepad_uinput.cpp`, `kb_bridge.cpp`, `uhid_adb.cpp`, `updater.cpp` — `/dev/uinput` Xbox 360 gamepad + rumble, `evdev` + ADB `shell hid -` spatial KVM, GitHub Releases updater
- `host-linux/packaging/`, `host-linux/package.sh` — systemd user unit (`%t`), udev rules, desktop entry/icon, `.deb` and `.tar.gz` packaging

### Android XR Client (`android-xr/`)
- `android-xr/app/src/main/java/com/k_root/desk2xr/LauncherActivity.kt`, `LauncherControlCenterView.kt`, `LauncherSettingsPage.kt`, `LauncherHostCoordinator.kt`, `LauncherShellAppsController.kt`, `LauncherUiComponents.kt`, `LauncherDialogs.kt` — Control hub, embedded Control Center view, two-pane settings & update banners, host discovery/connection/disconnect cleanup, Apps tab & shell flyout/UAC coordination, tab UI components, dialogs
- `android-xr/app/src/main/java/com/k_root/desk2xr/AppWindowIconGridView.kt`, `EmbeddedTaskbarDockView.kt` — Unified pinned taskbar & running app icon grid (white-bordered squircles, hover tooltips, taskbar Jump List long-press/right-click) and compact Start/Search/systray dock
- `android-xr/app/src/main/java/com/k_root/desk2xr/StreamWindowActivity.kt`, `StreamPanelSession.kt`, `StreamPanelInput.kt`, `StreamPanelMediaNet.kt`, `StreamWindowService.kt`, `StreamWindowOverlays.kt`, `StreamInputMapper.kt` — Home Space window wrapper, shared stream session lifecycle & UI, pointer/touch/KB/gamepad input routing, TCP/UDP + `MediaCodec` playback pipeline, overlays & key mapper
- `android-xr/app/src/main/java/com/k_root/desk2xr/FullSpaceSessionController.kt`, `FullSpaceGeometry.kt`, `FullSpaceWindowChrome.kt` — Optional Full Space spatial cockpit mode, pure 3D geometry/arc/pose math & topology helpers, spatial window chrome
- `android-xr/app/src/main/java/com/k_root/desk2xr/FullSpaceVrSurfaceController.kt`, `FullSpaceVrPoseBridge.kt`, `FullSpaceVrHandInputMapper.kt`, `FullSpaceVrStickGuideController.kt` — Experimental Full Space SteamVR overlay (`SurfaceEntity`), 6DoF/3DoF pose bridge, 26-joint skeletal hand mapper, and 3D stick guide
- `android-xr/app/src/main/java/com/k_root/desk2xr/DisplayCanvasView.kt` — Drag-and-drop monitor arrangement map
- `android-xr/app/src/main/java/com/k_root/desk2xr/AndroidSettingsUi.kt`, `MonitorSettingsScreen.kt` — Monochrome two-pane settings & virtual monitor matrix
- `android-xr/app/src/main/java/com/k_root/desk2xr/PcKeyboardImeService.kt`, `PcKeyboardBridge.kt` — Physical PC keyboard / IME crossover bridge
- `android-xr/app/src/main/java/com/k_root/desk2xr/AudioBridge.kt`, `HostDiscovery.kt`, `Desk2XRNet.kt`, `EmbeddedTailscaleManager.kt`, `Protocol.kt`, `StreamWireCodec.kt`, `MonitorControlPrefs.kt`, `HostDisplayProfileStore.kt`, `HostAppPresetStore.kt` — Audio playback/mic, dual USB/Wi-Fi probing, built-in `tsnet` routing & manager, protocol & wire codecs, per-monitor/host/app-preset stores
- `android-xr/app/src/main/java/com/k_root/desk2xr/AppI18n.kt`, `AppI18nModels.kt`, `AppI18nTranslations.kt`, `AppI18nTailscaleTranslations.kt`, `AppI18nHandGestureTranslations.kt`, `AppI18nPcvrTranslations.kt` — 35-language UI strings (including built-in Tailscale, hand gesture, and PCVR labels) split cleanly without large `data class` `copy$default` methods (avoiding Android DEX's 255-register limit)

### Docs, CI & Scripts
- `agents/skills/*` & `.agents/skills.json` — Task-specific Agent Skills (`local-host-dev`, `release-and-privacy`); inspect their `SKILL.md` descriptions before local host builds/updates or release packaging
- `README.md` & `docs/readme/README.*.md` — Keep top install quick-links and 3-step onboarding aligned when editing `README.md`
- `scripts/Test-PrivacyCheck.ps1` — Mandatory PII/path/commit/binary check
- `tsbridge/` (`internal/tscore/`, `cmd/desk2xr-tsbridge/`, `cmd/android-jni/`), `scripts/Stage-TsBridge.ps1`, `scripts/stage_tsbridge.sh`, `THIRD_PARTY_LICENSES.md` — Optional zero-VPN built-in Tailscale (`tsnet`, BSD-3-Clause) Go core, Windows/macOS/Linux host sidecar, 16 KB aligned Android `libdesk2xr_tsnet.so` library, cross-platform staging scripts, and third-party license notices
- `scripts/Package-Release.ps1`, `scripts/Update-VirtualDisplayDriver.ps1` — Release packaging & MttVDD setup helpers
- `.github/workflows/ci.yml` — CI builds Windows Host + Inno installer, Android XR Debug APK, macOS `.dmg`, and Linux `.deb`/`.tar.gz`

## 3. Build & Verification Commands

Run relevant checks before submitting a PR:

```powershell
# 1. Windows Host build + self-test (must print ALL SELF-TESTS PASSED and exit 0)
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Android XR Debug APK build (set ANDROID_HOME to %LOCALAPPDATA%\Android\Sdk if unset)
if (-not $env:ANDROID_HOME) { $env:ANDROID_HOME = "$env:LOCALAPPDATA\Android\Sdk" }
.\android-xr\gradlew.bat -p android-xr assembleDebug

# 3. Linux Host build + self-test + package (on Ubuntu 24.04+)
./host-linux/package.sh
./host-linux/build/desk2xr-host --self-test

# 4. Mandatory privacy & PII check (scans tracked files, commit authors, and history)
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1 -IncludeHistory
```

## 4. Coding Conventions

- Keep changes minimal, localized, and easy to review; avoid speculative refactors unrelated to your PR.
- Preserve existing multi-language i18n keys (`AppI18n.kt` / `i18n_win.hpp` / `desk2xr-host.iss`) when adding UI or installer strings: never ship English + 1 language only; localize at least 10 languages (all 35 languages for existing 35-language tables) with safe English fallback.
- Mention verified commands and observed outputs briefly in your PR summary.
