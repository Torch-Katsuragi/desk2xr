<details>
<summary>🌐 <b>Language / 言語 / 语言 / 언어</b> (Português · English · 日本語 · 한국어 · 简体中文 · 繁體中文 · Deutsch · Français · Español · Русский)</summary>

- [English](../../README.md)
- [日本語 (Japanese)](README.ja.md)
- [한국어 (Korean)](README.ko.md)
- [简体中文 (Simplified Chinese)](README.zh-CN.md)
- [繁體中文 (Traditional Chinese)](README.zh-TW.md)
- [Deutsch (German)](README.de.md)
- [Français (French)](README.fr.md)
- [Español (Spanish)](README.es.md)
- **Português (Portuguese)** (Idioma atual)
- [Русский (Russian)](README.ru.md)

</details>

# Desk2XR (Português)

Um sistema de streaming multimonitor e multijanela de baixa latência do Windows PC para o Android XR (como o XREAL AURA) rodando diretamente no **Home Space**.

Em vez de prendê-lo em um Full Space isolado, o Desk2XR permite posicionar monitores físicos, monitores virtuais e janelas individuais do Windows lado a lado com o YouTube XR, navegadores e outros aplicativos Android XR.

<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="Desk2XR executando vários monitores do Windows ao lado do YouTube XR no XREAL AURA Home Space" width="100%">
</p>
<details>
<summary>📸 Mais capturas de tela (pareamento QR e layout espacial)</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Pareamento QR e layout espacial de monitores no Android XR Home Space" width="100%">
</p>
</details>

## Principais recursos

- **Coexistência multijanela no Home Space**: Abra cada monitor ou janela de aplicativo do PC como uma janela espacial independente junto a outros apps XR
- **Pareamento QR com um escaneamento**: Leia o código QR exibido no host Windows para configurar automaticamente IPs, porta, codec e chave temporária
- **Troca automática USB e Wi-Fi / Tailscale**: Detecta e alterna automaticamente entre ponte USB (`adb reverse`) e rede local / Tailscale
- **Streaming HEVC 10-bit (`Main10`) de baixa latência**: Codificação NVIDIA NVENC D3D11 zero-copy com fallback de hardware Media Foundation (Intel/AMD)
- **Monitores virtuais e redimensionamento de proporção**: Integração com Virtual Display Driver (MttVDD) para desligar monitores físicos (modo somente AR) com até 4 telas virtuais; matriz Resolução × Proporção × Retrato, predefinições padrão, escala DPI, ajuste automático da janela espacial e rearranjo de layout via arrastar e soltar
- **Modo `PC Input -> XR` sem pop-ups e multitoque**: Use o mouse e teclado físico do PC (incluindo conversão IME e troca silenciosa de teclado via `WRITE_SECURE_SETTINGS`, além de área de transferência bidirecional) ou alterne por monitor entre multitoque de 10 pontos e mouse
- **Suporte a UAC e área segura**: Serviço opcional `Desk2XRHostService` para visualizar e interagir com prompts de administrador do Windows
- **Áudio bidirecional**: Áudio do PC no XR (com limiter e mudo automático no PC) e microfone do XR para o PC
- **Configurações em dois painéis e 35 idiomas**: Detecção automática de idioma, suporte manual a 35 idiomas e formulário de feedback integrado

## Participe do Beta Fechado no Google Play

O teste fechado (`Alpha`) no Google Play já está no ar! Acesse o guia multilíngue (35 idiomas):

- Página de Beta Testers: https://torch-katsuragi.github.io/desk2xr/beta/

## Início rápido (5 passos)

1. Baixe `Desk2XR-AndroidXR-v0.3.0.apk` em [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (ou entre pelo [Google Play Beta](https://torch-katsuragi.github.io/desk2xr/beta/)), instale na sua XREAL AURA e abra o app.
2. Baixe e execute `Desk2XR-Host-Setup-v0.3.0.exe` no PC Windows (configura inicialização, firewall, serviço UAC e MttVDD opcional; há também o pacote portátil `Desk2XRHost-Windows-x64.zip`).
3. Ao abrir o Desk2XR Host, um código QR aparecerá na tela do PC.
4. Toque em **QR Pair** no app XR e aponte a câmera para o QR Code.
5. A conexão será configurada automaticamente; toque em qualquer miniatura de monitor para abri-lo no Home Space.

## Requisitos

- **Windows PC (Host)**: Windows 10 / 11 (x64). GPU NVIDIA recomendada (NVENC 10-bit HEVC) ou GPU Intel/AMD com Media Foundation. [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest) opcional para telas virtuais.
- **Android XR (Cliente)**: Android 11 (API 30)+ / dispositivo Android XR (ex.: XREAL AURA).

## Compilar a partir do código-fonte

```powershell
# 1. Compilar e testar o Host Windows
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Compilar o APK Android XR
cd android-xr
gradle assembleDebug

# 3. Empacotar arquivos de release em dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. Verificar privacidade e dados pessoais
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## Privacidade e segurança

- Todo tráfego de vídeo, áudio, entrada e área de transferência circula exclusivamente entre o seu PC e dispositivo Android XR via rede local ou cabo USB.
- Zero telemetria, zero servidor em nuvem, zero analytics e sem cadastro de conta.
- Veja [PRIVACY.md](../../PRIVACY.md).

## Contribuições e política de PR por IA

- O Desk2XR é desenvolvido com agentes de código IA e aceita PRs assistidos ou escritos por IA devidamente verificados.
- Os PRs enviados podem ser adotados parcialmente, refatorados ou reimplementados antes do merge para preservar a simplicidade arquitetural.
- Veja [CONTRIBUTING.md](../../CONTRIBUTING.md).

## Licença

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — veja [LICENSE](../../LICENSE).
