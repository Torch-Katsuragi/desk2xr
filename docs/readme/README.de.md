<p align="center">
  <img src="../assets/demo.gif" alt="Desk2XR v0.4.2 Demo in XREAL AURA: Vereinte Taskleiste mit Hover-Vorschau, schwebende Windows-App-Fenster mit Live-Skalierung, Krita-Zeichnung und Windows 11, macOS sowie Ubuntu Linux im Raum-Cockpit" width="100%">
</p>
<details>
<summary>Language</summary>

- [English](../../README.md)
- [日本語 (Japanese)](README.ja.md)
- [한국어 (Korean)](README.ko.md)
- [简体中文 (Simplified Chinese)](README.zh-CN.md)
- [繁體中文 (Traditional Chinese)](README.zh-TW.md)
- **Deutsch (German)** (Aktuelle Sprache)
- [Français (French)](README.fr.md)
- [Español (Spanish)](README.es.md)
- [Português (Portuguese)](README.pt.md)
- [Русский (Russian)](README.ru.md)

</details>

# Desk2XR (Deutsch)

Ein Multi-Monitor- und Multi-Window-Streaming-System mit geringer Latenz für Windows-, macOS- und Ubuntu-Linux-PCs auf Android XR (z. B. XREAL AURA) direkt im **Home Space**.

Anstatt Sie in einen isolierten Full-Space-Modus zu sperren, platziert Desk2XR physische Monitore, virtuelle Displays und einzelne Anwendungsfenster frei neben YouTube XR, Browsern und anderen Android XR-Apps.

<p align="center">
  <img src="../assets/fullspace-appwindows.jpg" alt="Desk2XR v0.4.2: Schwebendes Krita-App-Fenster neben Taskleisten-Hub, Chrome und macOS in XREAL AURA" width="100%">
</p>
<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="Desk2XR mit mehreren Windows-Monitoren neben nativem YouTube XR im XREAL AURA Home Space" width="100%">
</p>
<p align="center">
  <strong><a href="https://groups.google.com/g/desk2xr-testers">1. Tester-Google-Gruppe beitreten</a></strong> &rarr;
  <strong><a href="https://play.google.com/apps/testing/com.k_root.desk2xr">2. Bei Google Play installieren</a></strong> &middot;
  <strong><a href="https://github.com/Torch-Katsuragi/desk2xr/releases/latest">3. Host laden (Windows .exe / macOS .dmg / Ubuntu .deb)</a></strong> &middot;
  <a href="https://torch-katsuragi.github.io/desk2xr/beta/">Beta-Guide (35 Sprachen)</a>
</p>

<details>
<summary>Weitere Screenshots (QR-Kopplung &amp; räumliches Monitor-Layout)</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Desk2XR QR-Kopplung und räumliche Monitoranordnung im Android XR Home Space" width="100%">
</p>
</details>

## Installation & Schnellstart (3 Schritte)

Die Google Play Closed Beta (`Alpha`) ist **sofort per Selbstbeitritt zugänglich** – kein Warten auf manuelle Einladungen:

1. **Desk2XR auf XREAL AURA / Android XR installieren** *(Google Play Store dringend empfohlen)*:
   - Treten Sie zunächst der [**Tester-Google-Gruppe**](https://groups.google.com/g/desk2xr-testers) mit demselben Google-Konto bei, das auf Ihrem Headset angemeldet ist.
   - Öffnen Sie anschließend die [**Google-Play-Opt-in-Seite**](https://play.google.com/apps/testing/com.k_root.desk2xr) (oder direkt den [Play-Store-Link](https://play.google.com/store/apps/details?id=com.k_root.desk2xr) nach dem Beitritt), werden Sie Tester und installieren Sie Desk2XR direkt aus dem Play Store (siehe auch [Beta-Guide in 35 Sprachen](https://torch-katsuragi.github.io/desk2xr/beta/)).
   - *(Bitte nutzen Sie nach Möglichkeit Google Play oben, damit Ihre Installation für die Bedingung „12 Tester × 14 Tage“ zählt! Für Geräte ohne Play Store steht `Desk2XR-AndroidXR-v*.apk` unter [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) bereit.)*
2. **Host auf Ihrem PC installieren (Windows 10 / 11, macOS oder Ubuntu 24.04+ Linux)**:
   - **Windows**: Laden Sie [**`Desk2XR-Host-Setup-v*.exe`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) herunter und starten Sie den Assistenten (richtet Autostart, Firewall, optionalen UAC-Systemdienst `Desk2XRHostService`, MttVDD-Displays und Ein-Klick-Selbstupdates ein; portables `Desk2XRHost-Windows-x64.zip` ebenfalls verfügbar).
   - **macOS**: Laden Sie [**`Desk2XRHost-macOS-*.dmg`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) herunter und ziehen Sie **Desk2XR Host** in den Programme-Ordner.
   - **Ubuntu / Linux**: Laden Sie [**`Desk2XRHost-Linux-x64.deb`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (oder `arm64.deb`, Ubuntu 24.04+ GNOME Wayland + PipeWire) herunter und installieren Sie es mit `sudo dpkg -i Desk2XRHost-Linux-*.deb && sudo apt-get install -f` (portables `.tar.gz` ebenfalls verfügbar).
3. **QR scannen & Monitore öffnen**:
   - Starten Sie **Desk2XR Host** auf dem PC (zeigt einen QR-Code), tippen Sie in der XR-App auf **QR Pair**, scannen Sie den Code und tippen Sie auf ein Monitor-Vorschaubild, um Ihren Desktop im Home Space zu öffnen.

## Hauptfunktionen

- **Home Space Multi-Window**: Jeden PC-Monitor oder jedes Anwendungsfenster als eigenes räumliches Fenster parallel zu anderen XR-Apps öffnen
- **Ein-Scan-QR-Pairing**: QR-Code auf dem Windows-Host mit der XR-Kamera scannen – IP, Port, Codec und Einmal-Schlüssel werden automatisch eingerichtet
- **Nahtloser USB- & Wi-Fi / Tailscale-Wechsel mit WAN-ABR**: Automatische Erkennung und Umschaltung zwischen `adb reverse` per USB-Kabel und WLAN / Tailscale samt schnellem Happy-Eyeballs-Probing, Tailscale-/WAN-fähigem Adaptive Bitrate (ABR) und Protocol v2 (`HKDF-SHA256`-verschlüsselte Eingaben & 1024-Bit-Replay-Schutz)
- **AV1 & 10-bit HEVC (`Main10`) Streaming**: Hardware-AV1 (8-bit), 10-bit HEVC und H.264 per NVIDIA NVENC D3D11 Zero-Copy oder Media Foundation (Intel/AMD/Qualcomm) mit nahtlosem Live-Wechsel von Codec & Bitrate, Echtzeit-QoS und reinem Schwarz-SDR-Rendering für optische Durchsicht-Displays
- **Virtuelle Displays & dynamisches Seitenverhältnis**: Nutzt Virtual Display Driver (MttVDD) für bis zu 4 virtuelle Monitore bei ausgeschalteten physischen Bildschirmen (AR-Only-Modus, inkl. 4K `2160p` & `21:9`/`32:9`-Ultrawide); bietet Matrix für Auflösung × Seitenverhältnis × Hochformat, Standard-Presets, DPI-Erhalt, automatische Anpassung der Home-Space-Fensterform und Drag-and-Drop-Anordnung
- **Pop-up-freier `PC-Eingabe -> XR`-Modus, Auto-Restore & Quick Deck**: Maus und physische Tastatur des PCs (inkl. Windows-IME-Eingabe, stiller IME-Umschaltung via `WRITE_SECURE_SETTINGS`, automatischer Wiederherstellung der Tastatur-/Mausfreigabe pro PC und bidirektionaler Zwischenablage) direkt im XR-Raum nutzen, pro Monitor zwischen 10-Punkt-Multitouch und Mausmodus wechseln oder die optionale Quick-Deck-Leiste (Ctrl/Shift/Alt/Win, Kopieren/Einfügen/Rückgängig/Screenshot) aktivieren
- **Bluetooth-Gamepad-Passthrough**: Leitet mit dem XR-Gerät gekoppelte Bluetooth-Controller über ViGEmBus als nativen Xbox-360-Controller an Windows weiter (inkl. Ein-Tipp-Treiberinstallation am Host, Vibrationsfeedback und 200-ms-Neutralstellungs-Watchdog bei Verbindungsabbruch)
- **UAC- & Secure-Desktop-Unterstützung**: Optionaler `Desk2XRHostService` ermöglicht das Anzeigen und Bedienen von Windows-Administratorabfragen
- **Treiberloses Zwei-Wege-Audio**: Überträgt PC-Audio via Windows 11 Process Loopback ohne virtuellen Audiotreiber aufs Headset (mit Soft-Limiter-Boost & Auto-Mute am PC) sowie XR-Mikrofon zum PC
- **Live-`AURA View -> PC`, virtuelle Kamera & 3-Kanal-Audiomixer**: Übertrage den gesamten 3D-Home-Space oder eine einzelne 2D-App (Auswahl direkt im standardmäßigen `MediaProjection`-Dialog, ohne Entwicklermodus) in ein dediziertes GPU-Vorschaufenster unter Windows mit verlustfreier MP4+AAC-Aufnahme (`F9` -> `Videos\Desk2XR`), automatischer Windows-11-Virtuellkamera (`Desk2XR AURA Camera`), eigenem `Desk2XR Broadcast Mic`, `Spout2`-Ausgabe für OBS / Discord / Zoom / Chrome / YouTube Studio, ausklappbarem 3-Kanal-VU-Mixer (`AURA App` inkl. Audio anderer verbundener PCs/Macs ohne Echo, `AURA Mic`, `PC Sound`) und automatischer UI-Sprachsynchronisation mit dem Headset
- **Ein-Tipp-Host-Update für 3 OS & 35 Sprachen (`v0.4.2`)**: Updates für Windows, macOS (mit TCC-erhaltender lokaler Neusignierung) und Ubuntu/Linux (portabler Austausch & `.deb`-Polkit-Helfer) direkt auf dem XR-Startbildschirm per SHA-256 prüfen, installieren und automatisch neu verbinden; zweispaltige Einstellungen in 35 Sprachen
- **Optionales Full-Space-Cockpit (`v0.4.2`)**: Geglättete Kopf-Dreh-Transparenz (max. 12,5%, 1,0 s Haltezeit), anpassbare Handflächen-Gestenleiste, Spatial Pose v2, OpenXR-Handtracking-Wiederherstellung, XR-Preset-Menü, zweistufige Presets, 6DoF-Gruppenverschiebung, Follow-Modus und fokusgekoppelter Host-Tab-Wechsel
- **App-Window-Modus, 3-OS-Launcher, Anti-Occlusion & IME-Overlay (`v0.4.4`)**: Vereinte Symbolleiste für Windows-Taskleiste, macOS-Dock (Popup-Compositing) und Ubuntu-Linux Mutter `RecordWindow` (GNOME-Favoriten, Wayland-CSD-Zuschnitt) mit Duplikaterkennung, Mehrfenster-Badges, Hover-Thumbnails (`×`), Apps-Tab als Standard ohne VDD/Admin, seitenverhältnistreuer Full-Space-Größenänderung, Sprunglisten, GPU-Popup-Overlay, dynamischem Anti-Occlusion, 0-Mbps-Idle-Keepalive, Off-View-FPS-Limit, Zero-Copy & 1:1-Crop, App-Raum-Audio (`KDA2`, 48 kHz `float32`), Benachrichtigungs-Relay, BT-Tastatur-Grab, sicherer ASCII-Softwaretastatur, Win11-IME-Overlay, `rcWork`-Begrenzung und zuverlässiger AR-Only-/Blackout-Wiederherstellung nach Neuverbindung/Entsperrung
- **Remote-`Lock PC`, Lock/UAC-Kachel & Auto-Sperre für 3 OS (`v0.4.4`)**: Sperren Sie Windows-, macOS- und Ubuntu-Linux-PCs direkt aus dem XR-Hub; automatisches Öffnen von Sperrbildschirm/UAC auf allen 3 OS (inkl. Lock/UAC-Kachel, macOS-Aufwecken & ASCII-Eingabe) sowie automatische Sperre bei unerwartetem Abbruch
- **Integriertes Zero-VPN-Tailscale auf 4 OS (`v0.4.5`)**: Optionales Userspace-Tailscale (`tsnet`, BSD-3-Clause) für Windows-, macOS- und Ubuntu-Linux-Hosts sowie Android XR ohne separate VPN-App oder `VpnService`-Berechtigung; weicht automatisch einem aktiven System-Tailscale, ~21–23 % kleinere Binaries und 35 UI-Sprachen ([Guide](../tailscale-remote-access.md))
- **Tab-Fensterstatus speichern/wiederherstellen & seitenverhältnissichere App-Fenster (`v0.4.6`)**: Speichert und stellt Fensterposition, -größe und Minimierungsstatus getrennt für `Monitors`/`Apps` anhand von `HWND + PID + ProcessCreateTime` wieder her (keine Verwechslung bei mehreren Browser-Fenstern), minimiert fehlende Fenster beim Rückwechsel, stellt 3D-Pose/Größe/Skalierung nur im Full Space wieder her (kein automatisches Öffnen im Home Space) und ergänzt Staging-Resize-Sync, Topologie-Kollaps-Reparatur sowie proportionale Sub-256px-Skalierung
- **Experimentelles Full-Space-PCVR, Stereo-3D, Control-Tab & Härtung (`v0.5.0`)**: Fügt ein experimentelles Full-Space-SteamVR-Overlay (`driver_desk2xr.dll`) mit 26-Gelenk-Handtracking, virtuellen Index-Controllern (weichen externen SteamVR-Controllern automatisch), VRChat-/Generic-PCVR-Profilen, rechtem Stick X, Hals-Pivot-Sitzhaltung und VR-App-spezifischer Stummschaltung beim Beenden hinzu; ergänzt SBS-/Top-Bottom-3D-Autoerkennung, integrierten Control-Tab mit Master-Audio/Mikrofon (0–200 %), Kombi-Mute, objektbezogenem Raum-Audio, Sperr-/Verbindungsstatus, 50-%-Fokusrahmen, 35-sprachiger Windows-Host-UI & Installer, thermisch sicherem `MediaCodec`-Abbau und Unterstützung für Nicht-Standard-USB-Ports (danke an `@NV7150`)
- **PCVR Push-Frame-Viewport, natives Grab/Use/Drop, Dance Lock & Guide-Video (`v0.5.1`)**: Neuer VR-Einstellungstab mit automatischer Optik-Kalibrierung und 3 Modi (Standard Push-Frame, Direct 100 %, Wide Fit), natives 3-Finger-Grab/Use/Drop (mit Peace-/Rock-Guard), linker kleiner Finger kurz=Quick Menu / lang=Dance Lock (Live-31-Knochen-Fingertracking & räumlicher HUD-Toast), rechtes Action Menu per 2D-Drag, saubere Trennung VRChat vs. Generic-PCVR, seitenunabhängige KB/Maus-Handunterdrückung, `M`/`V`-PTT-Fix, Maus-Grab/Use/Wheel + `F2`-Passthrough und Gamepad `LB`/`RB`/`X`/`L3` ([Komplettes PCVR-Video-Guide (EN, MP4)](https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.5.1/Desk2XR-PCVR-Complete-Guide-v0.5.1-EN.mp4) · [KB/M-Übersicht](../assets/pcvr-kbm-guide-en.png))
- **PCVR-Stabilität, Leistungsmonitor & Changelog (0.5.2)**: Behebt das Binder/InputEvent-JNI-Speicherleck auf Android XR (Pre-Pinch-Auto-Attach mit 0 ms / 2,2 s Haltezeit erhält Cursor & Strahl bei ausgeblendeten Monitoren), Zero-Alloc-AES-GCM, ATW-/Drain-Pacing & Push-Frame-Ränder, blickfolgendes VR-Text-HUD, Wurf-Follow-Through, VRChat-Tasten, Pop-out-AURA-Leistungsmonitor (Heap, FPS, Thermal-Headroom, PSS J/N/O, freies RAM), permanente Windows-Firewall-COM-Registrierung (ActiveStore), Mikrofon/Lautsprecher-Wiederherstellung, Update-Härtung für gesperrte DLLs, Ghost-Window-Filter und In-App-Link zum [Changelog](https://torch-katsuragi.github.io/desk2xr/changelog/)

## Beispiel-Setup: Multi-PC Spatial KVM

Mit Desk2XR genügt eine einzige physische Tastatur und Maus an **PC 1**, um **PC 1**, native Android-XR-Apps und einen unabhängigen **PC 2** (ohne eigene Tastatur oder Maus) nebeneinander im Home Space zu steuern — inklusive farbiger Fensterrahmen pro PC und gemeinsamer Zwischenablage (`Ctrl+V` für Screenshots zwischen PCs).

<p align="center">
  <img src="../assets/multi-pc-spatial-kvm.png" alt="Desk2XR Multi-PC Spatial KVM Hardware- und Home-Space-Schema" width="88%">
</p>

## Live-`AURA View -> PC`-Streaming, virtuelle Kamera & 3-Kanal-Mixer

Teile deine Home-Space-Ansicht direkt auf einem Windows-11-PC: Wähle **`Desk2XR AURA Camera`** und **`Desk2XR Broadcast Mic`** in OBS, Discord, Zoom oder YouTube Studio, regle **`AURA App`**, **`AURA Mic`** und **`PC Sound`** im integrierten 3-Kanal-Live-VU-Mixer oder nimm verlustfreie MP4-Clips mit **`F9`** auf:

<p align="center">
  <img src="../assets/aura-view-stream.gif" alt="Desk2XR v0.3.22 überträgt die Live-AR-Ansicht von XREAL AURA an Windows 11 mit 3-Kanal-Mixer, virtueller Kamera, Broadcast-Mikrofon und MP4-Aufnahme" width="88%">
</p>

## Voraussetzungen

- **Windows PC (Host)**: Windows 10 / 11 (x64 / ARM64). NVIDIA-GPU empfohlen (NVENC AV1 / 10-bit HEVC), alternativ Intel/AMD/Qualcomm über Media Foundation. Optional [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest) und [ViGEmBus](https://github.com/nefarius/ViGEmBus/releases/latest) für Gamepad-Passthrough.
- **macOS (Host)**: macOS mit ScreenCaptureKit & VideoToolbox (`Desk2XRHost-macOS-*.dmg`).
- **Ubuntu / Linux (Host)**: Ubuntu 24.04 LTS+ mit GNOME 46+ Wayland & PipeWire (x64 / ARM64). Unterstützt virtuelle Mutter-Displays, H.264/HEVC (optional VAAPI/NVENC), virtuelles Mikrofon, `/dev/uinput`-Gamepad und `evdev`/ADB-Tastaturbrücke (`Desk2XRHost-Linux-*.deb` / `.tar.gz`).
- **Android XR (Client)**: Android 11 (API 30)+ / Android XR-Gerät (z. B. XREAL AURA).

## Aus dem Quellcode erstellen

```powershell
# 1. Windows Host bauen & testen
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Android XR APK bauen
cd android-xr
.\gradlew.bat assembleDebug

# 3. Release-Pakete in dist/ erzeugen
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. Linux Host bauen, testen & paketieren (Ubuntu 24.04+)
./host-linux/package.sh

# 5. macOS Host & DMG bauen (macOS)
cd host-macos
./build_dmg.sh

# 6. Datenschutzprüfung ausführen
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## Datenschutz & Sicherheit

- Alle Video-, Audio-, Eingabe- und Zwischenablagedaten verbleiben direkt zwischen Ihrem eigenen PC und Ihrem XR-Gerät im lokalen Netzwerk oder per USB-Kabel.
- Keine Telemetrie, kein Cloud-Relay, keine Analysedienste und keine Kontoregistrierung.
- Details finden Sie in [PRIVACY.md](../../PRIVACY.md).

## Community & Feedback

- Discord (Englisch / Japanisch): [Oberg's Workbench](https://discord.gg/ZeGF6suAHf) — Eindrücke, Einrichtungshilfe, Fehlerberichte und Ideen
- GitHub Issues: [Torch-Katsuragi/desk2xr/issues](https://github.com/Torch-Katsuragi/desk2xr/issues)
- Website: [sleeptree.jp/desk2xr](https://sleeptree.jp/desk2xr)

## Mitwirken & KI-PR-Richtlinie

- Desk2XR wird mit Unterstützung von KI-Coding-Agenten entwickelt und begrüßt verifizierte, qualitativ hochwertige KI-gestützte PRs.
- Eingereichte PRs können zur Wahrung der Architektur teilweise übernommen, angepasst oder neu implementiert werden.
- Weitere Hinweise finden Sie in [CONTRIBUTING.md](../../CONTRIBUTING.md).

## Lizenz

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — Details siehe [LICENSE](../../LICENSE).
