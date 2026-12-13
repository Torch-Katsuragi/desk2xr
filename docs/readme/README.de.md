<details>
<summary>🌐 <b>Language / 言語 / 语言 / 언어</b> (Deutsch · English · 日本語 · 한국어 · 简体中文 · 繁體中文 · Français · Español · Português · Русский)</summary>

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
<details>
<summary>📸 Weitere Screenshots (QR-Kopplung &amp; räumliches Monitor-Layout)</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Desk2XR QR-Kopplung und räumliche Monitoranordnung im Android XR Home Space" width="100%">
</p>
</details>

## Hauptfunktionen

- **Home Space Multi-Window**: Jeden PC-Monitor oder jedes Anwendungsfenster als eigenes räumliches Fenster parallel zu anderen XR-Apps öffnen
- **Ein-Scan-QR-Pairing**: QR-Code auf dem Windows-Host mit der XR-Kamera scannen – IP, Port, Codec und Einmal-Schlüssel werden automatisch eingerichtet
- **Nahtloser USB- & Wi-Fi / Tailscale-Wechsel**: Automatische Erkennung und Umschaltung zwischen `adb reverse` per USB-Kabel und WLAN / Tailscale
- **10-bit HEVC (`Main10`) Streaming**: NVIDIA NVENC D3D11 Zero-Copy mit Hardware-Fallback über Media Foundation (Intel/AMD)
- **Virtuelle Displays & dynamisches Seitenverhältnis**: Nutzt Virtual Display Driver (MttVDD) für bis zu 4 virtuelle Monitore bei ausgeschalteten physischen Bildschirmen (AR-Only-Modus); bietet Matrix für Auflösung × Seitenverhältnis × Hochformat, Standard-Presets, DPI-Skalierung, automatische Anpassung der Home-Space-Fensterform und Drag-and-Drop-Anordnung
- **Pop-up-freier `PC-Eingabe -> XR`-Modus & Touch**: Maus und physische Tastatur des PCs (inkl. Windows-IME-Eingabe, stiller IME-Umschaltung via `WRITE_SECURE_SETTINGS` und bidirektionaler Zwischenablage) direkt im XR-Raum nutzen oder pro Monitor zwischen 10-Punkt-Multitouch und Mausmodus wechseln
- **UAC- & Secure-Desktop-Unterstützung**: Optionaler `Desk2XRHostService` ermöglicht das Anzeigen und Bedienen von Windows-Administratorabfragen
- **Zwei-Wege-Audio**: PC-Audio auf dem Headset (mit Soft-Limiter-Boost & Auto-Mute am PC) sowie XR-Mikrofon zum PC
- **Zweispaltige Android-Einstellungen & 35 Sprachen**: Automatische Spracherkennung, manuelle Wahl aus 35 Sprachen und integriertes Feedback-Formular

## Google Play Closed Beta Test

Der Google Play Closed Test (`Alpha`) ist jetzt aktiv! Folgen Sie unserer mehrsprachigen Anleitung (35 Sprachen):

- Beta-Tester-Seite: https://torch-katsuragi.github.io/desk2xr/beta/

## Schnellstart (5 Schritte)

1. Laden Sie `Desk2XR-AndroidXR-v0.3.0.apk` aus den [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) herunter (oder treten Sie über [Google Play Beta](https://torch-katsuragi.github.io/desk2xr/beta/) bei) und installieren Sie die App auf Ihrer XREAL AURA.
2. Laden Sie auf Ihrem Windows-PC `Desk2XR-Host-Setup-v0.3.0.exe` herunter und führen Sie den Assistenten aus (richtet Autostart, Firewall, UAC-Dienst und optional MttVDD ein; alternativ als portables `Desk2XRHost-Windows-x64.zip`).
3. Nach dem Start zeigt der Desk2XR Host einen QR-Code auf Ihrem PC-Bildschirm an.
4. Tippen Sie in der XR-App auf **QR Pair** und richten Sie die Kamera auf den QR-Code.
5. Alle Verbindungsparameter werden automatisch übernommen; tippen Sie auf ein Monitor-Vorschaubild, um den Bildschirm im Home Space zu öffnen.

## Voraussetzungen

- **Windows PC (Host)**: Windows 10 / 11 (x64). NVIDIA-GPU empfohlen (NVENC 10-bit HEVC), alternativ Intel/AMD über Media Foundation. Optional [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest).
- **Android XR (Client)**: Android 11 (API 30)+ / Android XR-Gerät (z. B. XREAL AURA).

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
