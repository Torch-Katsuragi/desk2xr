<p align="center">
  <img src="../assets/demo.gif" alt="Démo Desk2XR v0.4.2 sur XREAL AURA : barre des tâches unifiée avec aperçus au survol, fenêtres Windows flottantes redimensionnées en direct, dessin Krita et cockpit Windows 11, macOS et Ubuntu Linux" width="100%">
</p>
<details>
<summary>Language</summary>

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

Un système de streaming multi-écran et multi-fenêtre à faible latence pour PC Windows, macOS et Ubuntu Linux sur Android XR (tel que XREAL AURA) fonctionnant directement dans le **Home Space**.

Au lieu de vous enfermer dans un Full Space isolé, Desk2XR place vos écrans physiques Windows, écrans virtuels et fenêtres d'applications côte à côte avec YouTube XR, le navigateur et toute autre application Android XR.

<p align="center">
  <img src="../assets/fullspace-appwindows.jpg" alt="Desk2XR v0.4.2 : fenêtre Krita flottante aux côtés du hub, de Chrome et de macOS dans XREAL AURA" width="100%">
</p>
<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="Desk2XR exécutant plusieurs moniteurs Windows aux côtés de YouTube XR dans XREAL AURA Home Space" width="100%">
</p>
<p align="center">
  <strong><a href="https://groups.google.com/g/desk2xr-testers">1. Rejoindre le groupe Google testeurs</a></strong> &rarr;
  <strong><a href="https://play.google.com/apps/testing/com.k_root.desk2xr">2. Installer via Google Play</a></strong> &middot;
  <strong><a href="https://github.com/Torch-Katsuragi/desk2xr/releases/latest">3. Télécharger l'hôte (Windows .exe / macOS .dmg / Ubuntu .deb)</a></strong> &middot;
  <a href="https://torch-katsuragi.github.io/desk2xr/beta/">Guide bêta (35 langues)</a>
</p>

<details>
<summary>Plus de captures d'écran (appairage QR &amp; disposition spatiale)</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Appairage QR et disposition spatiale des moniteurs dans Android XR Home Space" width="100%">
</p>
</details>

## Installation & Démarrage rapide (3 étapes)

La bêta fermée Google Play (`Alpha`) est **en libre-service immédiat** — aucune attente d'invitation manuelle :

1. **Installer Desk2XR sur XREAL AURA / Android XR** *(Google Play Store vivement recommandé)* :
   - Rejoignez d'abord le [**groupe Google des testeurs**](https://groups.google.com/g/desk2xr-testers) avec le même compte Google que sur votre casque.
   - Ouvrez ensuite la [**page d'inscription Google Play**](https://play.google.com/apps/testing/com.k_root.desk2xr) (ou le [lien direct Play Store](https://play.google.com/store/apps/details?id=com.k_root.desk2xr) après inscription) pour devenir testeur et installer Desk2XR depuis le Play Store (voir aussi le [guide en 35 langues](https://torch-katsuragi.github.io/desk2xr/beta/)).
   - *(Privilégiez Google Play ci-dessus si possible afin que votre test compte pour le seuil de 12 testeurs × 14 jours ! Pour les appareils sans Play Store, `Desk2XR-AndroidXR-v*.apk` reste disponible dans [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest).)*
2. **Installer l'hôte sur votre PC (Windows 10 / 11, macOS ou Ubuntu 24.04+ Linux)** :
   - **Windows** : Téléchargez et exécutez [**`Desk2XR-Host-Setup-v*.exe`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (configure démarrage automatique, pare-feu, service UAC optionnel, MttVDD et mise à jour intégrée ; archive portable `Desk2XRHost-Windows-x64.zip` aussi disponible).
   - **macOS** : Téléchargez [**`Desk2XRHost-macOS-*.dmg`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) et glissez **Desk2XR Host** dans Applications.
   - **Ubuntu / Linux** : Téléchargez [**`Desk2XRHost-Linux-x64.deb`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (ou `arm64.deb`, Ubuntu 24.04+ GNOME Wayland + PipeWire) et installez avec `sudo dpkg -i Desk2XRHost-Linux-*.deb && sudo apt-get install -f` (archive portable `.tar.gz` aussi disponible).
3. **Scanner le QR & ouvrir vos écrans** :
   - Lancez **Desk2XR Host** sur le PC (affiche un QR code), appuyez sur **QR Pair** dans l'app XR pour le scanner, puis touchez une vignette d'écran pour l'ouvrir dans le Home Space.

## Fonctionnalités principales

- **Cohabitation multi-fenêtre dans Home Space** : Affichez chaque écran ou application PC sous forme de fenêtre spatiale indépendante aux côtés des autres apps XR
- **Appairage QR en un scan** : Scannez le QR code affiché par l'hôte Windows avec la caméra du casque XR pour configurer automatiquement IP, port, codec et clé à usage unique
- **Bascule transparente USB & Wi-Fi / Tailscale avec ABR WAN** : Détection Happy-Eyeballs rapide et bascule sans interruption entre le pont filaire `adb reverse` USB et le réseau local / Tailscale, avec débit adaptatif (ABR) pour Tailscale/WAN et Protocol v2 (chiffrement d'entrée `HKDF-SHA256` et fenêtre anti-rejeu 1024 bits)
- **Streaming faible latence AV1 & HEVC 10 bits (`Main10`)** : Encodage matériel AV1 (8 bits), HEVC 10 bits et H.264 via NVIDIA NVENC D3D11 zéro-copie ou Media Foundation (Intel/AMD/Qualcomm), changement de codec et débit à chaud, QoS temps réel et rendu SDR noir pur pour écrans optiques transparents
- **Écrans virtuels et redimensionnement dynamique** : Intégration Virtual Display Driver (MttVDD) pour éteindre les écrans physiques (mode AR uniquement) avec jusqu'à 4 écrans virtuels (dont 4K `2160p` et ultrawide `21:9`/`32:9`) ; matrice Résolution × Ratio × Portrait, préréglages par défaut, préservation DPI, adaptation automatique de la fenêtre spatiale au changement de ratio et réorganisation par glisser-déposer
- **Mode `PC Input -> XR` sans fenêtre contextuelle, restauration auto & Quick Deck** : Utilisez la souris et le clavier physique du PC (IME Windows inclus, bascule silencieuse via `WRITE_SECURE_SETTINGS`, restauration automatique par PC du partage clavier/souris et presse-papiers bidirectionnel) dans tout l'espace XR, alternez par écran entre multitouch 10 points et mode souris, ou activez la barre d'accès rapide Quick Deck (Ctrl/Shift/Alt/Win, Copier/Coller/Annuler/Capture)
- **Relais de manette Bluetooth (Gamepad Passthrough)** : Transférez les manettes Bluetooth appairées à votre appareil XR comme une manette Xbox 360 native sous Windows via ViGEmBus (avec installation du pilote en un tap, retour de vibration et mise au neutre de sécurité sous 200 ms en cas de déconnexion)
- **Support UAC et bureau sécurisé** : Le service optionnel `Desk2XRHostService` permet d'afficher et de contrôler les demandes d'élévation administrateur Windows
- **Audio bidirectionnel sans pilote tiers** : Audio du PC diffusé via Windows 11 Process Loopback sans pilote audio virtuel (limiteur doux et coupure auto du son PC) + micro XR vers le PC
- **Aperçu inversé `AURA View -> PC`, caméra virtuelle & mixeur 3 canaux**: Diffusez tout l'espace 3D ou une application 2D unique (via la boîte de dialogue `MediaProjection` standard, sans mode développeur) vers une fenêtre GPU dédiée sous Windows avec enregistrement MP4+AAC sans réencodage (`F9` -> `Videos\Desk2XR`), caméra virtuelle Windows 11 (`Desk2XR AURA Camera`), `Desk2XR Broadcast Mic` dédié, sortie `Spout2` pour OBS / Discord / Zoom / Chrome / YouTube Studio, mixeur audio visuel 3 canaux avec VU-mètres en direct (`AURA App` incluant l'audio des autres PC/Mac connectés sans écho, `AURA Mic`, `PC Sound`) et synchronisation automatique de la langue avec le casque
- **Mise à jour distante 3 OS en un tap & 35 langues (`v0.4.2`)** : Détectez, vérifiez (SHA-256) et installez les mises à jour Windows, macOS (resignature locale préservant TCC) et Ubuntu/Linux (remplacement portable & assistant Polkit `.deb`) depuis l'accueil XR avec reconnexion automatique ; réglages en 35 langues
- **Cockpit spatial Full Space optionnel (`v0.4.2`)** : Transparence lissée lors des rotations de tête (max 12,5%, pause 1,0 s), barre gestuelle palmaire personnalisable, Spatial Pose v2, récupération auto du suivi des mains OpenXR, menu de préréglages XR, préréglages à 2 niveaux, déplacement 6DoF groupé, mode suivi et changement d'onglet selon le focus
- **Mode App Window, lanceur 3 OS, anti-occlusion & overlay IME (`v0.4.4`)** : Barre unifiée pour Windows, Dock macOS (composition de popups) et Ubuntu Linux Mutter `RecordWindow` (favoris GNOME, rognage CSD Wayland) avec déduplication, badges multi-fenêtres, miniatures `×`, onglet Apps par défaut sans VDD/admin, redimensionnement Full Space proportionnel, Jump Lists, superposition GPU, anti-occlusion vidéo dynamique, veille 0 Mbps, limite FPS hors champ, emprunt zero-copy & recadrage 1:1, audio spatial par fenêtre (`KDA2`, `float32` 48 kHz), relais de notifications, capture clavier BT, clavier virtuel ASCII sécurisé, candidats IME Win11, `rcWork` et reprise fiable AR-Only/écran noir après reconnexion ou déverrouillage
- **Verrouillage `Lock PC`, tuile Lock/UAC & verrouillage auto 3 OS (`v0.4.4`)** : Verrouillez Windows, macOS ou Ubuntu Linux depuis le hub XR, ouvrez automatiquement l'écran verrouillé/UAC sur les 3 OS (tuile dédiée, réveil macOS et saisie ASCII) et verrouillez automatiquement en cas de coupure imprévue
- **Tailscale intégré sans VPN sur 4 OS (`v0.4.5`)** : Tailscale en espace utilisateur (`tsnet`, BSD-3-Clause) optionnel sur les hôtes Windows, macOS, Ubuntu Linux et Android XR sans application VPN ni permission `VpnService` ; cède automatiquement la place au Tailscale système actif, binaires allégés d’environ 21–23 % et interface traduite en 35 langues ([guide](../tailscale-remote-access.md))
- **Sauvegarde/restauration par onglet et fenêtres d’app à proportions préservées (`v0.4.6`)** : Sauvegarde et restaure la taille, la position et l’état réduit par onglet `Monitors`/`Apps` via `HWND + PID + ProcessCreateTime` (plusieurs fenêtres de navigateur restent distinctes), réduit les fenêtres absentes au retour, restaure pose/taille/échelle 3D uniquement en Full Space (jamais d’ouverture auto en Home Space), synchronise le redimensionnement en staging, répare les fenêtres écrasées et met à l’échelle proportionnellement sous 256 px
- **PCVR Full Space expérimental, 3D stéréo, onglet Contrôle & fiabilisation (`v0.5.0`)** : Ajoute une superposition SteamVR Full Space expérimentale (`driver_desk2xr.dll`) avec suivi des mains 26 articulations, contrôleurs virtuels Index (cédant automatiquement la place aux contrôleurs externes), profils VRChat/PCVR générique, mode stick droit X, pivot cervical en mode assis et coupure audio par application VR à la fermeture ; inclut la détection auto SBS/Top-Bottom 3D, l’onglet Contrôle intégré avec volume/micro maître (0–200 %), mute combiné, audio spatial par cible, statuts verrouillage/connexion, cadre de focus blanc à 50 %, interface Windows & installateur en 35 langues, libération `MediaCodec` sécurisée et ports USB non standard (merci à `@NV7150`)
- **Viewport PCVR Push-Frame, Grab/Use/Drop natif, Dance Lock & vidéo guide (`v0.5.1`)** : Nouvel onglet Réglages VR avec calibration optique auto et 3 modes (Push-Frame par défaut, Direct 100 %, Wide Fit), Grab/Use/Drop natif à 3 doigts (garde anti-faux-grab), auriculaire gauche court=Quick Menu / long=Dance Lock (suivi 31 os en direct & toast HUD spatial), menu d’action droit 2D, séparation VRChat / PCVR générique, suppression main indépendante par côté, correctif micro/PTT `M`/`V`, Grab/Use/Molette souris + `F2` natif et manette `LB`/`RB`/`X`/`L3` ([Guide vidéo PCVR complet (EN, MP4)](https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.5.1/Desk2XR-PCVR-Complete-Guide-v0.5.1-EN.mp4) · [Aide-mémoire clavier/souris](../assets/pcvr-kbm-guide-en.png))
- **Stabilité PCVR, moniteur de performances & Changelog (0.5.2)** : Corrige la fuite JNI Binder/InputEvent sur Android XR (attachement auto pré-pinch 0 ms / maintien 2,2 s conservant curseur OS et faisceau moniteurs masqués), chiffrement AES-GCM sans allocation, cadence ATW/drain & marges Push-Frame, HUD texte VR suivant le regard, suivi de lancer, raccourcis VRChat, moniteur de performances AURA détachable (Heap, FPS, marge thermique, PSS J/N/O, RAM libre), enregistrement COM du pare-feu Windows (ActiveStore), récupération micro/haut-parleur virtuels, mise à jour tolérante aux DLL verrouillées, filtrage des fenêtres fantômes et lien intégré vers le [Changelog](https://torch-katsuragi.github.io/desk2xr/changelog/)

## Exemple de configuration : KVM spatial multi-PC

Avec Desk2XR, un seul clavier et une seule souris connectés uniquement à **PC 1** permettent de contrôler **PC 1**, les applications Android XR natives et un **PC 2** indépendant (sans clavier ni souris) côte à côte dans Home Space, avec des bordures colorées par PC et un presse-papiers partagé (`Ctrl+V` entre PC).

<p align="center">
  <img src="../assets/multi-pc-spatial-kvm.png" alt="Schéma matériel et Home Space du KVM spatial multi-PC Desk2XR" width="88%">
</p>

## Streaming `AURA View -> PC`, caméra virtuelle & mixeur 3 canaux

Partagez ce que vous voyez dans Home Space directement sur Windows 11 : sélectionnez **`Desk2XR AURA Camera`** et **`Desk2XR Broadcast Mic`** dans OBS, Discord, Zoom ou YouTube Studio, équilibrez **`AURA App`**, **`AURA Mic`** et **`PC Sound`** sur le mixeur VU 3 canaux intégré, ou enregistrez en MP4 sans perte avec **`F9`** :

<p align="center">
  <img src="../assets/aura-view-stream.gif" alt="Desk2XR v0.3.22 diffusant la vue AR en direct de XREAL AURA vers Windows 11 avec mixeur 3 canaux, caméra virtuelle et enregistrement MP4" width="88%">
</p>

## Prérequis

- **PC Windows (Hôte)** : Windows 10 / 11 (x64 / ARM64). GPU NVIDIA recommandé (NVENC AV1 / HEVC 10 bits), compatible Media Foundation Intel / AMD / Qualcomm. Pilotes optionnels [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest) et [ViGEmBus](https://github.com/nefarius/ViGEmBus/releases/latest) pour le relais manette.
- **macOS (Hôte)** : macOS avec ScreenCaptureKit & VideoToolbox (`Desk2XRHost-macOS-*.dmg`).
- **Ubuntu / Linux (Hôte)** : Ubuntu 24.04 LTS+ avec GNOME 46+ Wayland & PipeWire (x64 / ARM64). Écrans virtuels Mutter, H.264/HEVC (VAAPI/NVENC optionnel), micro virtuel, manette `/dev/uinput` et pont clavier `evdev`/ADB (`Desk2XRHost-Linux-*.deb` / `.tar.gz`).
- **Android XR (Client)** : Android 11 (API 30)+ / appareil Android XR (ex. XREAL AURA).

## Compiler depuis les sources

```powershell
# 1. Compiler et tester l'hôte Windows
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Compiler l'APK Android XR
cd android-xr
.\gradlew.bat assembleDebug

# 3. Empaqueter la release dans dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. Compiler, tester et empaqueter l'hôte Linux (Ubuntu 24.04+)
./host-linux/package.sh

# 5. Compiler l'hôte macOS & DMG (macOS)
cd host-macos
./build_dmg.sh

# 6. Vérification de confidentialité
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## Confidentialité et sécurité

- Tous les flux vidéo, audio, entrées et presse-papiers circulent uniquement en direct entre votre propre PC et votre casque Android XR sur réseau local ou câble USB.
- Aucune télémétrie, aucun relais cloud, aucune analyse et aucune création de compte.
- Voir [PRIVACY.md](../../PRIVACY.md) pour la politique complète.

## Communauté et retours

- Discord (anglais / japonais) : [Oberg's Workbench](https://discord.gg/ZeGF6suAHf) — retours, aide à la configuration, bugs et idées
- GitHub Issues : [Torch-Katsuragi/desk2xr/issues](https://github.com/Torch-Katsuragi/desk2xr/issues)
- Site web : [sleeptree.jp/desk2xr](https://sleeptree.jp/desk2xr)

## Contributions et politique de PR IA

- Desk2XR est développé avec des agents de code IA et accueille volontiers les PR assistées ou rédigées par IA dûment vérifiées.
- Les PR soumises peuvent être adoptées partiellement, refactorisées ou réimplémentées avant fusion afin de préserver la cohérence architecturale.
- Voir [CONTRIBUTING.md](../../CONTRIBUTING.md).

## Licence

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — voir [LICENSE](../../LICENSE).
