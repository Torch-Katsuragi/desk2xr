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
- [Deutsch (German)](README.de.md)
- [Français (French)](README.fr.md)
- **Español (Spanish)** (Idioma actual)
- [Português (Portuguese)](README.pt.md)
- [Русский (Russian)](README.ru.md)

</details>

# Desk2XR (Español)

Un sistema de transmisión multimonitor y multiventana de baja latencia desde PC Windows hacia Android XR (como XREAL AURA) ejecutándose directamente en **Home Space**.

En lugar de aislarte en un entorno Full Space cerrado, Desk2XR permite colocar pantallas físicas, pantallas virtuales y ventanas de aplicaciones de Windows junto a YouTube XR, navegadores y cualquier otra app de Android XR.

<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="Desk2XR ejecutando varios monitores de Windows junto a YouTube XR en XREAL AURA Home Space" width="100%">
</p>
<p align="center">
  <strong><a href="https://groups.google.com/g/desk2xr-testers">1. Unirse al grupo Google de testers</a></strong> &rarr;
  <strong><a href="https://play.google.com/apps/testing/com.k_root.desk2xr">2. Instalar en Google Play</a></strong> &middot;
  <strong><a href="https://github.com/Torch-Katsuragi/desk2xr/releases/latest">3. Descargar Host Windows (.exe)</a></strong> &middot;
  <a href="https://torch-katsuragi.github.io/desk2xr/beta/">Guía beta (35 idiomas)</a>
</p>

<details>
<summary>📸 Más capturas (emparejamiento QR y diseño espacial de monitores)</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Emparejamiento QR y disposición espacial de monitores en Android XR Home Space" width="100%">
</p>
</details>

## Instalación e Inicio rápido (3 pasos)

La beta cerrada en Google Play (`Alpha`) es **de acceso inmediato y autoservicio** — sin esperar invitación manual:

1. **Instalar Desk2XR en XREAL AURA / Android XR — o cualquier teléfono/tablet Android 11+** *(se recomienda encarecidamente Google Play Store)*:
   - Primero únete al [**Grupo Google de testers**](https://groups.google.com/g/desk2xr-testers) con la misma cuenta de Google iniciada en tu dispositivo.
   - Después abre la [**página de suscripción de Google Play**](https://play.google.com/apps/testing/com.k_root.desk2xr) (o el [enlace directo de Play Store](https://play.google.com/store/apps/details?id=com.k_root.desk2xr) tras unirte) para participar e instalar Desk2XR (consulta también la [guía en 35 idiomas](https://torch-katsuragi.github.io/desk2xr/beta/)). **Los teléfonos y tablets Android 11+ estándar son bienvenidos**: Desk2XR funciona en ellos como segundo monitor portátil de Windows, y mantenerla instalada 14 días ayuda directamente a desbloquear la publicación en Play Store (requisito de 12 testers × 14 días).
   - *(Si puedes, elige Google Play arriba para que tu instalación cuente hacia los 12 testers necesarios. Para dispositivos sin Play Store, `Desk2XR-AndroidXR-v0.3.6.apk` sigue disponible en [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest).)*
2. **Instalar Host Windows en tu PC Windows 10 / 11**:
   - Descarga y ejecuta [**`Desk2XR-Host-Setup-v0.3.6.exe`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (configura inicio automático, firewall, servicio UAC opcional, pantallas MttVDD y autoactualización; también disponible `Desk2XRHost-Windows-x64.zip`).
3. **Escanear QR y abrir tus monitores**:
   - Inicia **Desk2XR Host** en el PC (muestra un QR), pulsa **QR Pair** en la app XR para escanearlo y toca cualquier miniatura de pantalla para abrirla en Home Space.

## Características principales

- **Convivencia multiventana en Home Space**: Abre cada monitor o ventana de aplicación del PC como una ventana espacial independiente junto con otras apps XR
- **Emparejamiento QR en un escaneo**: Escanea el código QR del host de Windows con la cámara XR para configurar automáticamente IP, puerto, códec recomendado y clave de un solo uso
- **Cambio automático entre USB y Wi-Fi / Tailscale**: Detecta y alterna sin cortes entre el puente cableado USB (`adb reverse`) y red local / Tailscale
- **Streaming HEVC de 10 bits (`Main10`) de baja latencia**: Codificación NVIDIA NVENC D3D11 zero-copy con respaldo por hardware Media Foundation (Intel/AMD) y prioridad QoS en tiempo real
- **Pantallas virtuales y adaptación de relación de aspecto**: Integración con Virtual Display Driver (MttVDD) para apagar monitores físicos (modo solo AR) con hasta 4 pantallas virtuales; matriz de Resolución × Relación de aspecto × Vertical, ajustes predeterminados, escala DPI, ajuste automático de la ventana espacial al cambiar proporción y reordenación arrastrando miniaturas
- **Cruce `PC Input -> XR` sin ventanas emergentes y multitáctil**: Controla apps XR y monitores transmitidos usando el ratón y teclado físico del PC (incluyendo conversión IME, cambio silencioso de teclado mediante `WRITE_SECURE_SETTINGS` y portapapeles bidireccional), o alterna por pantalla entre multitáctil de 10 puntos y modo ratón
- **Soporte UAC y escritorio seguro**: El servicio opcional `Desk2XRHostService` permite ver e interactuar con avisos de administrador en Windows
- **Audio bidireccional sin controladores extra**: Audio del PC en XR mediante Windows 11 Process Loopback sin instalar drivers virtuales (con limitador de ganancia y silencio automático en PC) y envío del micrófono XR al PC
- **Actualización remota del Host en un toque y 35 idiomas**: Detecta nuevas versiones del host desde el inicio XR, verifica SHA-256, instala y reconecta con un toque; ajustes de dos paneles en 35 idiomas con formulario de comentarios integrado

## Ejemplo de configuración: KVM espacial multi-PC

Con Desk2XR, un único teclado y ratón conectados solo a **PC 1** pueden controlar **PC 1**, apps nativas de Android XR y un **PC 2** independiente (sin teclado ni ratón) lado a lado en Home Space, con bordes de color por PC y portapapeles compartido (`Ctrl+V` de capturas entre PCs).

<p align="center">
  <img src="../assets/multi-pc-spatial-kvm.png" alt="Diagrama de hardware y Home Space del KVM espacial multi-PC Desk2XR" width="88%">
</p>

## Requisitos

- **PC Windows (Host)**: Windows 10 / 11 (x64). Se recomienda GPU NVIDIA (NVENC HEVC 10 bits), compatible con Media Foundation en Intel/AMD. [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest) opcional para pantallas virtuales.
- **Android XR / Android (Cliente)**: Android 11 (API 30)+ — dispositivos Android XR (p. ej. XREAL AURA) y teléfonos/tablets Android estándar (segundo monitor Windows).

## Compilar desde el código fuente

```powershell
# 1. Compilar y autoverificar el Host de Windows
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Compilar el APK de Android XR
cd android-xr
gradle assembleDebug

# 3. Empaquetar ZIP / APK en dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. Ejecutar comprobación de privacidad
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## Privacidad y seguridad

- Todo el tráfico de vídeo, audio, entrada y portapapeles viaja exclusivamente entre tu propio PC y tu dispositivo XR por red local o cable USB.
- Cero telemetría, cero servidores intermedios, cero analíticas y sin registro de cuentas.
- Consulta [PRIVACY.md](../../PRIVACY.md).

## Contribuciones y política de PR con IA

- Desk2XR se desarrolla con agentes de programación IA y acepta PRs asistidos o creados por IA debidamente verificados.
- Los PR enviados pueden adoptarse parcialmente, refactorizarse o reimplementarse antes de fusionarse para mantener la simplicidad arquitectónica.
- Consulta [CONTRIBUTING.md](../../CONTRIBUTING.md).

## Licencia

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — ver [LICENSE](../../LICENSE).
