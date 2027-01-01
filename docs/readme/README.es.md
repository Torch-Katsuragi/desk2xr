<p align="center">
  <img src="../assets/demo.gif" alt="Demo de Desk2XR v0.4.2 en XREAL AURA: barra de tareas unificada con vista previa, ventanas de Windows flotantes con cambio de tamaño en vivo, dibujo en Krita y cabina con Windows 11, macOS y Ubuntu Linux" width="100%">
</p>
<details>
<summary>Language</summary>

- [English](../../README.md)
- [日本語 (Japanese)](README.ja.md)
- [한국어 (Korean)](README.ko.md)
- [简体中文 (Simplified Chinese)](README.zh-CN.md)
- [繁體中文 (Traditional Chinese)](README.zh-TW.md)
- [Deutsch (German)](README.de.md)
- [Français (French)](README.fr.md)
- **Español (Spanish)** (Idioma actual)
- [Português (Portuguese)](README.pt.md)
- [Русский (Russian)](README.ru.md)

</details>

# Desk2XR (Español)

Un sistema de transmisión multimonitor y multiventana de baja latencia desde PC Windows, macOS y Ubuntu Linux hacia Android XR (como XREAL AURA) ejecutándose directamente en **Home Space**.

En lugar de aislarte en un entorno Full Space cerrado, Desk2XR permite colocar pantallas físicas, pantallas virtuales y ventanas de aplicaciones de Windows junto a YouTube XR, navegadores y cualquier otra app de Android XR.

<p align="center">
  <img src="../assets/fullspace-appwindows.jpg" alt="Desk2XR v0.4.2: ventana flotante de Krita junto al panel unificado, Chrome y macOS en XREAL AURA" width="100%">
</p>
<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="Desk2XR ejecutando varios monitores de Windows junto a YouTube XR en XREAL AURA Home Space" width="100%">
</p>
<p align="center">
  <strong><a href="https://groups.google.com/g/desk2xr-testers">1. Unirse al grupo Google de testers</a></strong> &rarr;
  <strong><a href="https://play.google.com/apps/testing/com.k_root.desk2xr">2. Instalar en Google Play</a></strong> &middot;
  <strong><a href="https://github.com/Torch-Katsuragi/desk2xr/releases/latest">3. Descargar Host (Windows .exe / macOS .dmg / Ubuntu .deb)</a></strong> &middot;
  <a href="https://torch-katsuragi.github.io/desk2xr/beta/">Guía beta (35 idiomas)</a>
</p>

<details>
<summary>Más capturas (emparejamiento QR y diseño espacial de monitores)</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Emparejamiento QR y disposición espacial de monitores en Android XR Home Space" width="100%">
</p>
</details>

## Instalación e Inicio rápido (3 pasos)

La beta cerrada en Google Play (`Alpha`) es **de acceso inmediato y autoservicio** — sin esperar invitación manual:

1. **Instalar Desk2XR en XREAL AURA / Android XR** *(se recomienda encarecidamente Google Play Store)*:
   - Primero únete al [**Grupo Google de testers**](https://groups.google.com/g/desk2xr-testers) con la misma cuenta de Google iniciada en tu visor.
   - Después abre la [**página de suscripción de Google Play**](https://play.google.com/apps/testing/com.k_root.desk2xr) (o el [enlace directo de Play Store](https://play.google.com/store/apps/details?id=com.k_root.desk2xr) tras unirte) para participar e instalar Desk2XR desde Play Store (consulta también la [guía en 35 idiomas](https://torch-katsuragi.github.io/desk2xr/beta/)).
   - *(Si puedes, elige Google Play arriba para que tu instalación cuente hacia el requisito de 12 testers × 14 días. Para dispositivos sin Play Store, `Desk2XR-AndroidXR-v*.apk` sigue disponible en [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest).)*
2. **Instalar Host en tu PC (Windows 10 / 11, macOS o Ubuntu 24.04+ Linux)**:
   - **Windows**: Descarga y ejecuta [**`Desk2XR-Host-Setup-v*.exe`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (configura inicio automático, firewall, servicio UAC opcional, pantallas MttVDD y autoactualización; también disponible `Desk2XRHost-Windows-x64.zip`).
   - **macOS**: Descarga [**`Desk2XRHost-macOS-*.dmg`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) y arrastra **Desk2XR Host** a Aplicaciones.
   - **Ubuntu / Linux**: Descarga [**`Desk2XRHost-Linux-x64.deb`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (o `arm64.deb`, Ubuntu 24.04+ GNOME Wayland + PipeWire) e instala con `sudo dpkg -i Desk2XRHost-Linux-*.deb && sudo apt-get install -f` (también disponible `.tar.gz`).
3. **Escanear QR y abrir tus monitores**:
   - Inicia **Desk2XR Host** en el PC (muestra un QR), pulsa **QR Pair** en la app XR para escanearlo y toca cualquier miniatura de pantalla para abrirla en Home Space.

## Características principales

- **Convivencia multiventana en Home Space**: Abre cada monitor o ventana de aplicación del PC como una ventana espacial independiente junto con otras apps XR
- **Emparejamiento QR en un escaneo**: Escanea el código QR del host de Windows con la cámara XR para configurar automáticamente IP, puerto, códec recomendado y clave de un solo uso
- **Cambio automático USB y Wi-Fi / Tailscale con ABR WAN**: Detección rápida Happy-Eyeballs y alternancia fluida entre el puente cableado USB (`adb reverse`) y red local / Tailscale, con bitrate adaptativo (ABR) para Tailscale/WAN y Protocol v2 (entrada cifrada con `HKDF-SHA256` y protección anti-reproducción de 1024 bits)
- **Streaming de baja latencia AV1 y HEVC de 10 bits (`Main10`)**: Codificación por hardware AV1 (8 bits), HEVC de 10 bits y H.264 con NVIDIA NVENC D3D11 zero-copy o Media Foundation (Intel/AMD/Qualcomm), cambio en vivo de códec y bitrate, QoS en tiempo real y renderizado SDR en negro puro para pantallas ópticas transparentes
- **Pantallas virtuales y adaptación de relación de aspecto**: Integración con Virtual Display Driver (MttVDD) para apagar monitores físicos (modo solo AR) con hasta 4 pantallas virtuales (incluyendo 4K `2160p` y ultrapanorámico `21:9`/`32:9`); matriz de Resolución × Relación de aspecto × Vertical, ajustes predeterminados, conservación de DPI, ajuste automático de la ventana espacial al cambiar proporción y reordenación arrastrando miniaturas
- **Cruce `PC Input -> XR` sin ventanas emergentes, restauración auto y Quick Deck**: Controla apps XR y monitores transmitidos usando el ratón y teclado físico del PC (incluyendo conversión IME, cambio silencioso mediante `WRITE_SECURE_SETTINGS`, restauración automática por PC de teclado/ratón compartidos y portapapeles bidireccional), alterna por pantalla entre multitáctil de 10 puntos y modo ratón, o activa la barra rápida Quick Deck (Ctrl/Shift/Alt/Win, Copiar/Pegar/Deshacer/Recortar)
- **Pasarela de mando Bluetooth (Gamepad Passthrough)**: Reenvía mandos Bluetooth emparejados a tu dispositivo XR como un mando Xbox 360 nativo en Windows mediante ViGEmBus (instalación del controlador en un toque, vibración y retorno seguro a neutro en 200 ms al desconectar)
- **Soporte UAC y escritorio seguro**: El servicio opcional `Desk2XRHostService` permite ver e interactuar con avisos de administrador en Windows
- **Audio bidireccional sin controladores extra**: Audio del PC en XR mediante Windows 11 Process Loopback sin instalar drivers virtuales (con limitador de ganancia y silencio automático en PC) y envío del micrófono XR al PC
- **Vista inversa `AURA View -> PC`, cámara virtual y mezclador de 3 canales**: Transmite todo el espacio 3D o una sola app 2D (desde el diálogo estándar `MediaProjection`, sin modo desarrollador) a una ventana GPU dedicada en Windows con grabación MP4+AAC sin recodificar (`F9` -> `Videos\Desk2XR`), cámara virtual de Windows 11 (`Desk2XR AURA Camera`), `Desk2XR Broadcast Mic` dedicado, salida `Spout2` para OBS / Discord / Zoom / Chrome / YouTube Studio, mezclador visual de 3 canales con vúmetros en vivo (`AURA App` incluyendo audio de otros PC/Mac sin eco, `AURA Mic`, `PC Sound`) y sincronización automática del idioma del visor
- **Actualización remota 3 OS en un toque y 35 idiomas (`v0.4.2`)**: Detecta, verifica (SHA-256) e instala actualizaciones de Windows, macOS (refirma local conservando permisos TCC) y Ubuntu/Linux (reemplazo portátil y asistente Polkit `.deb`) desde el inicio XR con reconexión automática; ajustes en 35 idiomas
- **Cabina espacial Full Space opcional (`v0.4.2`)**: Transparencia suavizada al girar la cabeza (máx. 12,5%, 1,0 s), barra de gestos de palma personalizable, Spatial Pose v2, recuperación de seguimiento de manos OpenXR, menú de presets XR, presets de 2 niveles, movimiento 6DoF en grupo, modo seguimiento y cambio de pestaña según el foco
- **Modo App Window, lanzador 3 OS, anti-oclusión y overlay IME (`v0.4.4`)**: Barra unificada para Windows, Dock de macOS (composición de popups) y Ubuntu Linux Mutter `RecordWindow` (favoritos GNOME, recorte CSD Wayland) con deduplicación, insignias multiventana, miniaturas `×`, pestaña Apps por defecto sin VDD/admin, redimensionamiento proporcional en Full Space, Jump Lists, superposición GPU, anti-oclusión dinámica, reposo 0 Mbps, límite FPS fuera de vista, zero-copy y recorte 1:1, audio espacial por app (`KDA2`, `float32` 48 kHz), avisos de Windows, captura BT, teclado suave ASCII seguro, IME Win11, `rcWork` y recuperación AR-Only/pantalla negra al reconectar o desbloquear
- **Bloqueo `Lock PC`, mosaico Lock/UAC y autobloqueo 3 OS (`v0.4.4`)**: Bloquea equipos Windows, macOS y Ubuntu Linux desde el panel XR, abre automáticamente bloqueo/UAC en los 3 OS (mosaico Lock/UAC, despertar macOS y entrada ASCII) y bloquea la sesión si se pierde la conexión
- **Tailscale integrado sin VPN en 4 OS (`v0.4.5`)**: Tailscale en espacio de usuario (`tsnet`, BSD-3-Clause) opcional en hosts Windows, macOS, Ubuntu Linux y Android XR sin app VPN aparte ni permiso `VpnService`; cede automáticamente al Tailscale del sistema, binarios ~21–23 % más ligeros y UI en 35 idiomas ([guía](../tailscale-remote-access.md))
- **Guardado/restauración por pestaña y proporción segura en App Window (`v0.4.6`)**: Guarda y restaura tamaño, posición y minimizado por pestaña `Monitors`/`Apps` con clave única `HWND + PID + ProcessCreateTime` (sin colisiones entre varias ventanas del navegador), minimiza ventanas ausentes al volver, restaura pose/tamaño/escala 3D solo en Full Space (sin autoapertura en Home Space), sincroniza staging, repara colapsos de topología y escala proporcionalmente por debajo de 256 px
- **PCVR Full Space experimental, 3D estéreo, pestaña Control y protección térmica (`v0.5.0`)**: Añade capa experimental SteamVR en Full Space (`driver_desk2xr.dll`) con seguimiento de manos de 26 articulaciones, mandos virtuales Index (ceden automáticamente ante mandos externos), perfiles VRChat/PCVR genérico, giro con joystick derecho X, pivote cervical sentado y silencio por app VR al salir; además incluye autodetección SBS/Top-Bottom 3D, pestaña Control integrada con altavoz/micrófono maestro (0–200 %), silencio combinado, audio espacial por destino, estado de bloqueo/conexión, marco de enfoque blanco al 50 %, host Windows e instalador en 35 idiomas, liberación segura de `MediaCodec` y soporte de puertos USB no predeterminados (gracias a `@NV7150`)
- **Viewport PCVR Push-Frame, Grab/Use/Drop nativo, Dance Lock y vídeo guía (`v0.5.1`)**: Nueva pestaña de ajustes VR con calibración óptica automática y 3 modos (Push-Frame predeterminado, Direct 100 %, Wide Fit), Grab/Use/Drop nativo con 3 dedos (guarda anti-falsos agarres), meñique izquierdo corto=Quick Menu / largo=Dance Lock (seguimiento de 31 huesos en vivo y aviso HUD espacial), menú de acción derecho 2D, separación VRChat/PCVR genérico, supresión independiente por lado, corrección de micrófono/PTT `M`/`V`, Grab/Use/rueda de ratón + `F2` nativo y mando `LB`/`RB`/`X`/`L3` ([Guía completa de PCVR en vídeo (EN, MP4)](https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.5.1/Desk2XR-PCVR-Complete-Guide-v0.5.1-EN.mp4) · [Hoja rápida KB/M](../assets/pcvr-kbm-guide-en.png))
- **Estabilidad PCVR, monitor de rendimiento y Changelog (0.5.2)**: Elimina la fuga JNI Binder/InputEvent en Android XR (autoenganche pre-pellizco 0 ms / retención 2,2 s manteniendo cursor del SO y rayo con monitores ocultos), cifrado AES-GCM sin asignaciones, cadencia ATW/drenaje y márgenes Push-Frame, HUD de texto VR con seguimiento de mirada, inercia de lanzamiento, atajos VRChat, monitor de rendimiento AURA flotante (Heap, FPS, margen térmico, PSS J/N/O, RAM libre), registro COM del firewall de Windows (ActiveStore), recuperación de micrófono/altavoz virtual, protección frente a DLL bloqueadas, filtro de ventanas fantasma y enlace integrado al [Changelog](https://torch-katsuragi.github.io/desk2xr/changelog/)

## Ejemplo de configuración: KVM espacial multi-PC

Con Desk2XR, un único teclado y ratón conectados solo a **PC 1** pueden controlar **PC 1**, apps nativas de Android XR y un **PC 2** independiente (sin teclado ni ratón) lado a lado en Home Space, con bordes de color por PC y portapapeles compartido (`Ctrl+V` de capturas entre PCs).

<p align="center">
  <img src="../assets/multi-pc-spatial-kvm.png" alt="Diagrama de hardware y Home Space del KVM espacial multi-PC Desk2XR" width="88%">
</p>

## Streaming `AURA View -> PC`, cámara virtual y mezclador de 3 canales

Comparte tu vista de Home Space directamente en Windows 11: elige **`Desk2XR AURA Camera`** y **`Desk2XR Broadcast Mic`** en OBS, Discord, Zoom o YouTube Studio, ajusta **`AURA App`**, **`AURA Mic`** y **`PC Sound`** en el mezclador VU de 3 canales, o graba en MP4 sin pérdida con **`F9`**:

<p align="center">
  <img src="../assets/aura-view-stream.gif" alt="Desk2XR v0.3.22 transmitiendo la vista AR en vivo de XREAL AURA a Windows 11 con mezclador de 3 canales, cámara virtual y grabación MP4" width="88%">
</p>

## Requisitos

- **PC Windows (Host)**: Windows 10 / 11 (x64 / ARM64). Se recomienda GPU NVIDIA (NVENC AV1 / HEVC 10 bits), compatible con Media Foundation en Intel/AMD/Qualcomm. [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest) y [ViGEmBus](https://github.com/nefarius/ViGEmBus/releases/latest) opcionales.
- **macOS (Host)**: macOS con ScreenCaptureKit y VideoToolbox (`Desk2XRHost-macOS-*.dmg`).
- **Ubuntu / Linux (Host)**: Ubuntu 24.04 LTS+ con GNOME 46+ Wayland y PipeWire (x64 / ARM64). Pantallas virtuales Mutter, H.264/HEVC (VAAPI/NVENC opcional), micrófono virtual, mando `/dev/uinput` y puente de teclado `evdev`/ADB (`Desk2XRHost-Linux-*.deb` / `.tar.gz`).
- **Android XR (Cliente)**: Android 11 (API 30)+ / dispositivo Android XR (p. ej. XREAL AURA).

## Compilar desde el código fuente

```powershell
# 1. Compilar y autoverificar el Host de Windows
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Compilar el APK de Android XR
cd android-xr
.\gradlew.bat assembleDebug

# 3. Empaquetar ZIP / APK en dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. Compilar, probar y empaquetar el Host de Linux (Ubuntu 24.04+)
./host-linux/package.sh

# 5. Compilar el Host de macOS y DMG (macOS)
cd host-macos
./build_dmg.sh

# 6. Ejecutar comprobación de privacidad
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## Privacidad y seguridad

- Todo el tráfico de vídeo, audio, entrada y portapapeles viaja exclusivamente entre tu propio PC y tu dispositivo XR por red local o cable USB.
- Cero telemetría, cero servidores intermedios, cero analíticas y sin registro de cuentas.
- Consulta [PRIVACY.md](../../PRIVACY.md).

## Comunidad y comentarios

- Discord (inglés / japonés): [Oberg's Workbench](https://discord.gg/ZeGF6suAHf) — impresiones, ayuda de configuración, reportes de errores e ideas
- GitHub Issues: [Torch-Katsuragi/desk2xr/issues](https://github.com/Torch-Katsuragi/desk2xr/issues)
- Sitio web: [sleeptree.jp/desk2xr](https://sleeptree.jp/desk2xr)

## Contribuciones y política de PR con IA

- Desk2XR se desarrolla con agentes de programación IA y acepta PRs asistidos o creados por IA debidamente verificados.
- Los PR enviados pueden adoptarse parcialmente, refactorizarse o reimplementarse antes de fusionarse para mantener la simplicidad arquitectónica.
- Consulta [CONTRIBUTING.md](../../CONTRIBUTING.md).

## Licencia

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — ver [LICENSE](../../LICENSE).
