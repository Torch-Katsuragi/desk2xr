---
name: local-host-dev
description: >-
  Guides local builds, self-tests, restarts, and local installer updates of the
  Desk2XR desktop hosts (host-windows, host-macos, host-linux) and local debug
  Android XR APK deployment on a development machine. Use this skill whenever
  rebuilding host-windows\build\desk2xr-host.exe, running --self-test,
  updating %ProgramFiles%\Desk2XR Host, or restarting the host process.
---

# Local Host Development & Safe Restart

Procedures for building, self-testing, and locally updating Desk2XR hosts without accidentally leaving the user's streaming host stopped.

## 1. Never Blanket-Kill `desk2xr-host.exe` Before Building

Running `Stop-Process -Name desk2xr-host` or `taskkill /IM desk2xr-host.exe` kills **every** instance, including the installed `%ProgramFiles%\Desk2XR Host\desk2xr-host.exe` and active user streaming sessions (which can also trigger disconnect safety auto-lock when AR-Only or blackout mode is active).

When unlocking `host-windows\build\desk2xr-host.exe` before a rebuild, stop only the repository build copy:

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\agents\skills\local-host-dev\scripts\Ensure-UserHostRunning.ps1 -StopBuildCopyOnly
```

## 2. Verify Interactive User Session (`SessionId != 0`), Not Session 0

`Desk2XRHostService` keeps `desk2xr-host.exe --system-agent` resident in **Session 0** (`SessionId == 0`) solely for UAC and Winlogon desktop assistance. It does **not** stream monitors, windows, or audio.

A naive `Get-Process desk2xr-host` check can falsely report success when only Session 0 is alive while the user-session tray host is closed.

After any local installer run (`Desk2XR-Host-Setup-v*.exe /SILENT /NORESTART`), host stop, or restart, always verify and recover the interactive user-session host:

```powershell
# Inspect status only (shows Session0ServicePid vs UserSessionPids and port 49152)
pwsh -NoProfile -ExecutionPolicy Bypass -File .\agents\skills\local-host-dev\scripts\Ensure-UserHostRunning.ps1 -StatusOnly

# Verify and relaunch %ProgramFiles%\Desk2XR Host\desk2xr-host.exe --minimized if missing
pwsh -NoProfile -ExecutionPolicy Bypass -File .\agents\skills\local-host-dev\scripts\Ensure-UserHostRunning.ps1
```

Confirm both `UserSessionPids` (`SessionId != 0`) and `Port 49152 Listen : True` before finishing.

## 3. Standard Build & Self-Test Commands

```powershell
# Windows Host build + self-test (must print ALL SELF-TESTS PASSED and exit 0)
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# Android XR Debug APK build
if (-not $env:ANDROID_HOME) { $env:ANDROID_HOME = "$env:LOCALAPPDATA\Android\Sdk" }
.\android-xr\gradlew.bat -p android-xr assembleDebug

# Linux Host build + self-test + package (Ubuntu 24.04+)
./host-linux/package.sh
./host-linux/build/desk2xr-host --self-test

# macOS Host DMG build (macOS)
cd host-macos && ./build_dmg.sh
```
