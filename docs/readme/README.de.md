<p align="center">
  <img src="../assets/demo.gif" alt="Desk2XR demo in Android XR Home Space: multi-PC colored windows, cross-OS keyboard/mouse input, and zero-touch screenshot sync" width="100%">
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

Ein Multi-Monitor- und Multi-Window-Streaming-System mit geringer Latenz für Windows-PCs auf Android XR (z. B. XREAL AURA) direkt im **Home Space**.

Anstatt Sie in einen isolierten Full-Space-Modus zu sperren, platziert Desk2XR physische Monitore, virtuelle Displays und einzelne Anwendungsfenster frei neben YouTube XR, Browsern und anderen Android XR-Apps.

<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="Desk2XR mit mehreren Windows-Monitoren neben nativem YouTube XR im XREAL AURA Home Space" width="100%">
</p>
<p align="center">
  <strong><a href="https://groups.google.com/g/desk2xr-testers">1. Tester-Google-Gruppe beitreten</a></strong> &rarr;
  <strong><a href="https://play.google.com/apps/testing/com.k_root.desk2xr">2. Bei Google Play installieren</a></strong> &middot;
  <strong><a href="https://github.com/Torch-Katsuragi/desk2xr/releases/latest">3. Windows Host (.exe) laden</a></strong> &middot;
  <a href="https://torch-katsuragi.github.io/desk2xr/beta/">Beta-Guide (35 Sprachen)</a>
</p>

<details>
<summary>📸 Weitere Screenshots (QR-Kopplung &amp; räumliches Monitor-Layout)</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Desk2XR QR-Kopplung und räumliche Monitoranordnung im Android XR Home Space" width="100%">
</p>
</details>

## Installation & Schnellstart (3 Schritte)

Die Google Play Closed Beta (`Alpha`) ist **sofort per Selbstbeitritt zugänglich** – kein Warten auf manuelle Einladungen:

1. **Desk2XR auf XREAL AURA / Android XR – oder auf jedem Android-11+-Smartphone/Tablet – installieren** *(Google Play Store dringend empfohlen)*:
   - Treten Sie zunächst der [**Tester-Google-Gruppe**](https://groups.google.com/g/desk2xr-testers) mit demselben Google-Konto bei, das auf Ihrem Gerät angemeldet ist.
   - Öffnen Sie anschließend die [**Google-Play-Opt-in-Seite**](https://play.google.com/apps/testing/com.k_root.desk2xr) (oder direkt den [Play-Store-Link](https://play.google.com/store/apps/details?id=com.k_root.desk2xr) nach dem Beitritt), werden Sie Tester und installieren Sie Desk2XR (siehe auch [Beta-Guide in 35 Sprachen](https://torch-katsuragi.github.io/desk2xr/beta/)). **Auch reguläre Android-11+-Smartphones und -Tablets sind willkommen** — Desk2XR funktioniert darauf als tragbarer Windows-Zweitbildschirm, und 14 Tage Installation helfen direkt bei der Erfüllung der Google-Play-Freigabebedingung (12 Tester × 14 Tage).
   - *(Bitte nutzen Sie nach Möglichkeit Google Play oben, damit Ihre Installation für die 12-Tester-Hürde zählt! Für Geräte ohne Play Store steht `Desk2XR-AndroidXR-v0.3.6.apk` unter [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) bereit.)*
2. **Windows Host auf Windows 10 / 11 PC installieren**:
   - Laden Sie [**`Desk2XR-Host-Setup-v0.3.6.exe`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) herunter und starten Sie den Assistenten (richtet Autostart, Firewall, optionalen UAC-Systemdienst `Desk2XRHostService`, MttVDD-Displays und Ein-Klick-Selbstupdates ein; portables `Desk2XRHost-Windows-x64.zip` ebenfalls verfügbar).
3. **QR scannen & Monitore öffnen**:
   - Starten Sie **Desk2XR Host** auf dem PC (zeigt einen QR-Code), tippen Sie in der XR-App auf **QR Pair**, scannen Sie den Code und tippen Sie auf ein Monitor-Vorschaubild, um Ihren Desktop im Home Space zu öffnen.

## Hauptfunktionen

- **Home Space Multi-Window**: Jeden PC-Monitor oder jedes Anwendungsfenster als eigenes räumliches Fenster parallel zu anderen XR-Apps öffnen
- **Ein-Scan-QR-Pairing**: QR-Code auf dem Windows-Host mit der XR-Kamera scannen – IP, Port, Codec und Einmal-Schlüssel werden automatisch eingerichtet
- **Nahtloser USB- & Wi-Fi / Tailscale-Wechsel**: Automatische Erkennung und Umschaltung zwischen `adb reverse` per USB-Kabel und WLAN / Tailscale
- **10-bit HEVC (`Main10`) Streaming**: NVIDIA NVENC D3D11 Zero-Copy mit Hardware-Fallback über Media Foundation (Intel/AMD) und Echtzeit-QoS-Optimierung
- **Virtuelle Displays & dynamisches Seitenverhältnis**: Nutzt Virtual Display Driver (MttVDD) für bis zu 4 virtuelle Monitore bei ausgeschalteten physischen Bildschirmen (AR-Only-Modus); bietet Matrix für Auflösung × Seitenverhältnis × Hochformat, Standard-Presets, DPI-Skalierung, automatische Anpassung der Home-Space-Fensterform und Drag-and-Drop-Anordnung
- **Pop-up-freier `PC-Eingabe -> XR`-Modus & Touch**: Maus und physische Tastatur des PCs (inkl. Windows-IME-Eingabe, stiller IME-Umschaltung via `WRITE_SECURE_SETTINGS` und bidirektionaler Zwischenablage) direkt im XR-Raum nutzen oder pro Monitor zwischen 10-Punkt-Multitouch und Mausmodus wechseln
- **UAC- & Secure-Desktop-Unterstützung**: Optionaler `Desk2XRHostService` ermöglicht das Anzeigen und Bedienen von Windows-Administratorabfragen
- **Treiberloses Zwei-Wege-Audio**: Überträgt PC-Audio via Windows 11 Process Loopback ohne virtuellen Audiotreiber aufs Headset (mit Soft-Limiter-Boost & Auto-Mute am PC) sowie XR-Mikrofon zum PC
- **Ein-Tipp-Host-Update aus XR & 35 Sprachen**: Host-Updates direkt auf dem XR-Startbildschirm erkennen, per SHA-256 prüfen, installieren und automatisch neu verbinden; zweispaltige Android-Einstellungen in 35 Sprachen samt Feedback-Formular

## Beispiel-Setup: Multi-PC Spatial KVM

Mit Desk2XR genügt eine einzige physische Tastatur und Maus an **PC 1**, um **PC 1**, native Android-XR-Apps und einen unabhängigen **PC 2** (ohne eigene Tastatur oder Maus) nebeneinander im Home Space zu steuern — inklusive farbiger Fensterrahmen pro PC und gemeinsamer Zwischenablage (`Ctrl+V` für Screenshots zwischen PCs).

<p align="center">
  <img src="../assets/multi-pc-spatial-kvm.png" alt="Desk2XR Multi-PC Spatial KVM Hardware- und Home-Space-Schema" width="88%">
</p>

## Voraussetzungen

- **Windows PC (Host)**: Windows 10 / 11 (x64). NVIDIA-GPU empfohlen (NVENC 10-bit HEVC), alternativ Intel/AMD über Media Foundation. Optional [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest).
- **Android XR / Android (Client)**: Android 11 (API 30)+ — Android-XR-Geräte (z. B. XREAL AURA) sowie reguläre Android-Smartphones und -Tablets (als drahtloser/USB-Windows-Zweitbildschirm).

## Aus dem Quellcode erstellen

```powershell
# 1. Windows Host bauen & testen
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Android XR APK bauen
cd android-xr
gradle assembleDebug

# 3. Release-Pakete in dist/ erzeugen
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. Datenschutzprüfung ausführen
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## Datenschutz & Sicherheit

- Alle Video-, Audio-, Eingabe- und Zwischenablagedaten verbleiben direkt zwischen Ihrem eigenen PC und Ihrem XR-Gerät im lokalen Netzwerk oder per USB-Kabel.
- Keine Telemetrie, kein Cloud-Relay, keine Analysedienste und keine Kontoregistrierung.
- Details finden Sie in [PRIVACY.md](../../PRIVACY.md).

## Mitwirken & KI-PR-Richtlinie

- Desk2XR wird mit Unterstützung von KI-Coding-Agenten entwickelt und begrüßt verifizierte, qualitativ hochwertige KI-gestützte PRs.
- Eingereichte PRs können zur Wahrung der Architektur teilweise übernommen, angepasst oder neu implementiert werden.
- Weitere Hinweise finden Sie in [CONTRIBUTING.md](../../CONTRIBUTING.md).

## Lizenz

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — Details siehe [LICENSE](../../LICENSE).
