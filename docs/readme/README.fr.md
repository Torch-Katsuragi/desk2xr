<details>
<summary>🌐 <b>Language / 言語 / 语言 / 언어</b> (Français · English · 日本語 · 한국어 · 简体中文 · 繁體中文 · Deutsch · Español · Português · Русский)</summary>

- [English](../../README.md)
- [日本語 (Japanese)](README.ja.md)
- [한국어 (Korean)](README.ko.md)
- [简体中文 (Simplified Chinese)](README.zh-CN.md)
- [繁體中文 (Traditional Chinese)](README.zh-TW.md)
- [Deutsch (German)](README.de.md)
- **Français (French)** (Langue actuelle)
- [Español (Spanish)](README.es.md)
- [Português (Portuguese)](README.pt.md)
- [Русский (Russian)](README.ru.md)

</details>

# Desk2XR (Français)

Un système de streaming multi-écran et multi-fenêtre à faible latence pour PC Windows sur Android XR (tel que XREAL AURA) fonctionnant directement dans le **Home Space**.

Au lieu de vous enfermer dans un Full Space isolé, Desk2XR place vos écrans physiques Windows, écrans virtuels et fenêtres d'applications côte à côte avec YouTube XR, le navigateur et toute autre application Android XR.

<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="Desk2XR exécutant plusieurs moniteurs Windows aux côtés de YouTube XR dans XREAL AURA Home Space" width="100%">
</p>
<details>
<summary>📸 Plus de captures d'écran (appairage QR &amp; disposition spatiale)</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Appairage QR et disposition spatiale des moniteurs dans Android XR Home Space" width="100%">
</p>
</details>

## Fonctionnalités principales

- **Cohabitation multi-fenêtre dans Home Space** : Affichez chaque écran ou application PC sous forme de fenêtre spatiale indépendante aux côtés des autres apps XR
- **Appairage QR en un scan** : Scannez le QR code affiché par l'hôte Windows avec la caméra du casque XR pour configurer automatiquement IP, port, codec et clé à usage unique
- **Bascule transparente USB & Wi-Fi / Tailscale** : Détection et bascule automatiques entre le pont filaire `adb reverse` USB et le réseau local / Tailscale
- **Streaming faible latence HEVC 10 bits (`Main10`)** : Encodage NVIDIA NVENC D3D11 zéro-copie avec repli matériel Media Foundation (Intel/AMD)
- **Écrans virtuels et redimensionnement dynamique** : Intégration Virtual Display Driver (MttVDD) pour éteindre les écrans physiques (mode AR uniquement) avec jusqu'à 4 écrans virtuels ; matrice Résolution × Ratio × Portrait, préréglages par défaut, mise à l'échelle DPI, adaptation automatique de la fenêtre spatiale au changement de ratio et réorganisation par glisser-déposer
- **Mode `PC Input -> XR` sans fenêtre contextuelle & tactile** : Utilisez la souris et le clavier physique du PC (IME Windows inclus, bascule IME silencieuse via `WRITE_SECURE_SETTINGS` et presse-papiers bidirectionnel) dans tout l'espace XR, ou alternez par écran entre multitouch 10 points et mode souris
- **Support UAC et bureau sécurisé** : Le service optionnel `Desk2XRHostService` permet d'afficher et de contrôler les demandes d'élévation administrateur Windows
- **Audio bidirectionnel** : Lecture audio du PC sur le casque XR (avec limiteur doux et coupure auto du son PC) et micro XR vers le PC
- **Interface Android à deux panneaux & 35 langues** : Détection automatique de la langue système, choix manuel parmi 35 langues et formulaire de retour intégré

## Rejoindre la bêta fermée Google Play

Le test fermé Google Play (`Alpha`) est désormais ouvert ! Rejoignez le programme pour recevoir les mises à jour automatiques (guide en 35 langues) :

- Page bêta : https://torch-katsuragi.github.io/desk2xr/beta/

## Démarrage rapide (5 étapes)

1. Téléchargez `Desk2XR-AndroidXR-v0.3.0.apk` depuis [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (ou rejoignez la [bêta Google Play](https://torch-katsuragi.github.io/desk2xr/beta/)), installez l'app sur votre XREAL AURA et lancez-la.
2. Sur votre PC Windows, téléchargez et exécutez `Desk2XR-Host-Setup-v0.3.0.exe` (l'assistant configure le démarrage automatique, le pare-feu, le service UAC et MttVDD en option ; version portable `Desk2XRHost-Windows-x64.zip` également disponible).
3. Au lancement de Desk2XR Host, un QR code apparaît sur l'écran du PC.
4. Appuyez sur **QR Pair** dans l'app XR et visez le QR code.
5. Les paramètres sont configurés automatiquement ; touchez une vignette d'écran pour l'ouvrir dans le Home Space.

## Prérequis

- **PC Windows (Hôte)** : Windows 10 / 11 (x64). GPU NVIDIA recommandé (NVENC HEVC 10 bits), compatible Media Foundation Intel/AMD. Pilote [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest) en option pour les écrans virtuels.
- **Android XR (Client)** : Android 11 (API 30)+ / appareil Android XR (ex. XREAL AURA).

## Compiler depuis les sources

```powershell
# 1. Compiler et tester l'hôte Windows
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Compiler l'APK Android XR
cd android-xr
gradle assembleDebug

# 3. Empaqueter la release dans dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. Vérification de confidentialité
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## Confidentialité et sécurité

- Tous les flux vidéo, audio, entrées et presse-papiers circulent uniquement en direct entre votre propre PC et votre casque Android XR sur réseau local ou câble USB.
- Aucune télémétrie, aucun relais cloud, aucune analyse et aucune création de compte.
- Voir [PRIVACY.md](../../PRIVACY.md) pour la politique complète.

## Contributions et politique de PR IA

- Desk2XR est développé avec des agents de code IA et accueille volontiers les PR assistées ou rédigées par IA dûment vérifiées.
- Les PR soumises peuvent être adoptées partiellement, refactorisées ou réimplémentées avant fusion afin de préserver la cohérence architecturale.
- Voir [CONTRIBUTING.md](../../CONTRIBUTING.md).

## Licence

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — voir [LICENSE](../../LICENSE).
