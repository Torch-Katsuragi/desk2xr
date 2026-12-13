<details>
<summary>🌐 <b>Language / 言語 / 语言 / 언어</b> (Español · English · 日本語 · 한국어 · 简体中文 · 繁體中文 · Deutsch · Français · Português · Русский)</summary>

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
<details>
<summary>📸 Más capturas (emparejamiento QR y diseño espacial de monitores)</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Emparejamiento QR y disposición espacial de monitores en Android XR Home Space" width="100%">
</p>
</details>

## Características principales

- **Convivencia multiventana en Home Space**: Abre cada monitor o ventana de aplicación del PC como una ventana espacial independiente junto con otras apps XR
- **Emparejamiento QR en un escaneo**: Escanea el código QR del host de Windows con la cámara XR para configurar automáticamente IP, puerto, códec recomendado y clave de un solo uso
- **Cambio automático entre USB y Wi-Fi / Tailscale**: Detecta y alterna sin cortes entre el puente cableado USB (`adb reverse`) y red local / Tailscale
- **Streaming HEVC de 10 bits (`Main10`) de baja latencia**: Codificación NVIDIA NVENC D3D11 zero-copy con respaldo por hardware Media Foundation (Intel/AMD)
- **Pantallas virtuales y adaptación de relación de aspecto**: Integración con Virtual Display Driver (MttVDD) para apagar monitores físicos (modo solo AR) con hasta 4 pantallas virtuales; matriz de Resolución × Relación de aspecto × Vertical, ajustes predeterminados, escala DPI, ajuste automático de la ventana espacial al cambiar proporción y reordenación arrastrando miniaturas
- **Cruce `PC Input -> XR` sin ventanas emergentes y multitáctil**: Controla apps XR y monitores transmitidos usando el ratón y teclado físico del PC (incluyendo conversión IME, cambio silencioso de teclado mediante `WRITE_SECURE_SETTINGS` y portapapeles bidireccional), o alterna por pantalla entre multitáctil de 10 puntos y modo ratón
- **Soporte UAC y escritorio seguro**: El servicio opcional `Desk2XRHostService` permite ver e interactuar con avisos de administrador en Windows
- **Audio bidireccional**: Reproducción de audio del PC en XR (con limitador de ganancia y silencio automático en PC) y envío del micrófono XR al PC
- **Ajustes estilo Android de dos paneles y 35 idiomas**: Detección automática de idioma, selector de 35 idiomas y formulario de comentarios integrado

## Únete a la beta cerrada de Google Play

La prueba cerrada en Google Play (`Alpha`) ya está activa. Consulta nuestra guía en 35 idiomas para instalar y recibir actualizaciones automáticas:

- Página para testers: https://torch-katsuragi.github.io/desk2xr/beta/

## Inicio rápido (5 pasos)

1. Descarga `Desk2XR-AndroidXR-v0.3.0.apk` desde [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (o únete en [Google Play Beta](https://torch-katsuragi.github.io/desk2xr/beta/)), instálalo en tu XREAL AURA y ábrelo.
2. Descarga y ejecuta `Desk2XR-Host-Setup-v0.3.0.exe` en tu PC Windows (el asistente configura inicio automático, firewall, servicio UAC y MttVDD opcional; también disponible `Desk2XRHost-Windows-x64.zip`).
3. Al iniciar Desk2XR Host aparecerá un código QR en la pantalla del PC.
4. Pulsa **QR Pair** en la app XR y apunta la cámara al código QR.
5. La conexión se configura automáticamente; toca cualquier miniatura de pantalla para abrirla en Home Space.

## Requisitos

- **PC Windows (Host)**: Windows 10 / 11 (x64). Se recomienda GPU NVIDIA (NVENC HEVC 10 bits), compatible con Media Foundation en Intel/AMD. [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest) opcional para pantallas virtuales.
- **Android XR (Cliente)**: Android 11 (API 30)+ / dispositivo Android XR (p. ej. XREAL AURA).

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
