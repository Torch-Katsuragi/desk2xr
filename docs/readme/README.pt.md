<p align="center">
  <img src="../assets/demo.gif" alt="Demonstração Desk2XR v0.4.2 no XREAL AURA: barra de tarefas unificada com miniaturas, janelas Windows flutuantes com redimensionamento ao vivo, desenho no Krita e cockpit com Windows 11, macOS e Ubuntu Linux" width="100%">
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
- [Español (Spanish)](README.es.md)
- **Português (Portuguese)** (Idioma atual)
- [Русский (Russian)](README.ru.md)

</details>

# Desk2XR (Português)

Um sistema de streaming multimonitor e multijanela de baixa latência de PCs Windows, macOS e Ubuntu Linux para o Android XR (como o XREAL AURA) rodando diretamente no **Home Space**.

Em vez de prendê-lo em um Full Space isolado, o Desk2XR permite posicionar monitores físicos, monitores virtuais e janelas individuais do Windows lado a lado com o YouTube XR, navegadores e outros aplicativos Android XR.

<p align="center">
  <img src="../assets/fullspace-appwindows.jpg" alt="Desk2XR v0.4.2: janela flutuante do Krita ao lado do hub, Chrome e macOS no XREAL AURA" width="100%">
</p>
<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="Desk2XR executando vários monitores do Windows ao lado do YouTube XR no XREAL AURA Home Space" width="100%">
</p>
<p align="center">
  <strong><a href="https://groups.google.com/g/desk2xr-testers">1. Entrar no Grupo Google de Testers</a></strong> &rarr;
  <strong><a href="https://play.google.com/apps/testing/com.k_root.desk2xr">2. Instalar no Google Play</a></strong> &middot;
  <strong><a href="https://github.com/Torch-Katsuragi/desk2xr/releases/latest">3. Baixar Host (Windows .exe / macOS .dmg / Ubuntu .deb)</a></strong> &middot;
  <a href="https://torch-katsuragi.github.io/desk2xr/beta/">Guia Beta (35 idiomas)</a>
</p>

<details>
<summary>Mais capturas de tela (pareamento QR e layout espacial)</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Pareamento QR e layout espacial de monitores no Android XR Home Space" width="100%">
</p>
</details>

## Instalação e Início rápido (3 passos)

O Beta Fechado no Google Play (`Alpha`) tem **acesso imediato por autoinscrição** — sem aguardar convite manual:

1. **Instale o Desk2XR na XREAL AURA / Android XR** *(Google Play Store fortemente recomendado)*:
   - Primeiro entre no [**Grupo Google de Testers**](https://groups.google.com/g/desk2xr-testers) usando a mesma conta Google conectada no seu headset.
   - Em seguida, abra a [**página de inscrição do Google Play**](https://play.google.com/apps/testing/com.k_root.desk2xr) (ou o [link direto da Play Store](https://play.google.com/store/apps/details?id=com.k_root.desk2xr) após entrar) para participar e instalar pela Play Store (veja também o [guia em 35 idiomas](https://torch-katsuragi.github.io/desk2xr/beta/)).
   - *(Prefira o Google Play acima sempre que possível para contar na meta de 12 testers × 14 dias! Para dispositivos sem Play Store, `Desk2XR-AndroidXR-v*.apk` segue disponível em [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest).)*
2. **Instale o Host no seu PC (Windows 10 / 11, macOS ou Ubuntu 24.04+ Linux)**:
   - **Windows**: Baixe e execute [**`Desk2XR-Host-Setup-v*.exe`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (o assistente configura inicialização, firewall, serviço UAC opcional, telas MttVDD e autoatualização em 1 toque; também há o pacote portátil `Desk2XRHost-Windows-x64.zip`).
   - **macOS**: Baixe [**`Desk2XRHost-macOS-*.dmg`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) e arraste **Desk2XR Host** para Aplicativos.
   - **Ubuntu / Linux**: Baixe [**`Desk2XRHost-Linux-x64.deb`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (ou `arm64.deb`, Ubuntu 24.04+ GNOME Wayland + PipeWire) e instale com `sudo dpkg -i Desk2XRHost-Linux-*.deb && sudo apt-get install -f` (também disponível `.tar.gz`).
3. **Escaneie o QR e abra seus monitores**:
   - Abra o **Desk2XR Host** no PC (mostra um QR Code), toque em **QR Pair** no app XR para lê-lo e toque em qualquer miniatura de tela para abrir no Home Space.

## Principais recursos

- **Coexistência multijanela no Home Space**: Abra cada monitor ou janela de aplicativo do PC como uma janela espacial independente junto a outros apps XR
- **Pareamento QR com um escaneamento**: Leia o código QR exibido no host Windows para configurar automaticamente IPs, porta, codec e chave temporária
- **Troca automática USB e Wi-Fi / Tailscale com ABR WAN**: Sondagem Happy-Eyeballs rápida e alternância automática entre ponte USB (`adb reverse`) e rede local / Tailscale, com bitrate adaptativo (ABR) para Tailscale/WAN e Protocolo v2 (entrada criptografada com `HKDF-SHA256` e proteção anti-replay de 1024 bits)
- **Streaming de baixa latência AV1 e HEVC 10-bit (`Main10`)**: Codificação por hardware AV1 (8-bit), HEVC 10-bit e H.264 com NVIDIA NVENC D3D11 zero-copy ou Media Foundation (Intel/AMD/Qualcomm), troca ao vivo de codec e bitrate, QoS em tempo real e renderização SDR em preto puro para visores ópticos transparentes
- **Monitores virtuais e redimensionamento de proporção**: Integração com Virtual Display Driver (MttVDD) para desligar monitores físicos (modo somente AR) com até 4 telas virtuais (incluindo 4K `2160p` e ultrawide `21:9`/`32:9`); matriz Resolução × Proporção × Retrato, predefinições padrão, preservação de DPI, ajuste automático da janela espacial e rearranjo de layout via arrastar e soltar
- **Modo `PC Input -> XR` sem pop-ups, restauração automática e Quick Deck**: Use o mouse e teclado físico do PC (incluindo conversão IME, troca silenciosa via `WRITE_SECURE_SETTINGS`, restauração automática por PC do compartilhamento de teclado/mouse e área de transferência bidirecional), alterne por monitor entre multitoque de 10 pontos e mouse, ou ative a barra rápida Quick Deck (Ctrl/Shift/Alt/Win, Copiar/Colar/Desfazer/Recortar)
- **Passthrough de controle Bluetooth**: Encaminhe controles Bluetooth pareados no dispositivo XR como um controle Xbox 360 nativo no Windows via ViGEmBus (instalação do driver em 1 toque, feedback de vibração e watchdog neutro de 200 ms ao desconectar)
- **Suporte a UAC e área segura**: Serviço opcional `Desk2XRHostService` para visualizar e interagir com prompts de administrador do Windows
- **Áudio bidirecional sem driver extra**: Áudio do PC no XR via Windows 11 Process Loopback sem drivers virtuais (com limiter e mudo automático no PC) + microfone XR para o PC
- **Prévia reversa `AURA View -> PC`, câmera virtual e mixer de 3 canais**: Transmita todo o espaço 3D ou um único app 2D (escolhido no diálogo padrão do `MediaProjection`, sem modo desenvolvedor) para uma janela GPU dedicada no Windows com gravação MP4+AAC sem recodificação (`F9` -> `Videos\Desk2XR`), câmera virtual do Windows 11 (`Desk2XR AURA Camera`), `Desk2XR Broadcast Mic` dedicado, saída `Spout2` para OBS / Discord / Zoom / Chrome / YouTube Studio, mixer visual de 3 canais com medidores VU ao vivo (`AURA App` incluindo áudio de outros PCs/Macs sem eco, `AURA Mic`, `PC Sound`) e sincronização automática de idioma com o headset
- **Atualização remota 3 OS em 1 toque e 35 idiomas (`v0.4.2`)**: Detecte, verifique (SHA-256) e instale atualizações para Windows, macOS (reassinatura local preservando TCC) e Ubuntu/Linux (troca portátil e assistente Polkit `.deb`) pela tela inicial do XR com reconexão automática; ajustes em 35 idiomas
- **Cockpit espacial Full Space opcional (`v0.4.2`)**: Transparência suavizada ao girar a cabeça (máx. 12,5%, 1,0 s), barra de gestos na palma personalizável, Spatial Pose v2, recuperação de rastreamento das mãos OpenXR, menu de predefinições XR, predefinições de 2 camadas, movimento 6DoF em grupo, modo seguir e troca de aba pelo foco
- **Modo App Window, inicializador 3 OS, anti-oclusão e overlay IME (`v0.4.4`)**: Barra unificada para Windows, Dock do macOS (composição de popups) e Ubuntu Linux Mutter `RecordWindow` (favoritos GNOME, recorte CSD Wayland) com deduplicação, selos multijanela, miniaturas `×`, aba Apps padrão sem VDD/admin, redimensionamento proporcional no Full Space, Jump Lists, sobreposição GPU, anti-oclusão dinâmica, ociosidade 0 Mbps, limite FPS fora de visão, zero-copy e corte 1:1, áudio espacial por janela (`KDA2`, `float32` 48 kHz), notificações, teclado BT, teclado virtual ASCII seguro, IME Win11, `rcWork` e recuperação confiável de AR-Only/tela escura ao reconectar ou desbloquear
- **Bloqueio `Lock PC`, bloco Lock/UAC e autobloqueio 3 OS (`v0.4.4`)**: Bloqueie PCs Windows, macOS e Ubuntu Linux pelo hub XR, abra telas de bloqueio/UAC automaticamente nos 3 OS (bloco Lock/UAC, despertar macOS e entrada ASCII) e bloqueie a sessão automaticamente em quedas inesperadas
- **Tailscale integrado sem VPN nos 4 OS (`v0.4.5`)**: Tailscale em espaço de usuário (`tsnet`, BSD-3-Clause) opcional em hosts Windows, macOS, Ubuntu Linux e Android XR sem app VPN separado nem permissão `VpnService`; cede automaticamente ao Tailscale do sistema, binários ~21–23% menores e UI em 35 idiomas ([guia](../tailscale-remote-access.md))
- **Salvar/restaurar por aba e proporção segura em App Window (`v0.4.6`)**: Salva e restaura tamanho, posição e estado minimizado por aba `Monitors`/`Apps` com chave única `HWND + PID + ProcessCreateTime` (sem conflito entre múltiplas janelas do navegador), minimiza janelas ausentes ao voltar, restaura pose/tamanho/escala 3D apenas no Full Space (sem abertura automática no Home Space), sincroniza staging, repara janelas colapsadas e escala proporcionalmente abaixo de 256 px
- **PCVR Full Space experimental, 3D estéreo, aba Controle e proteção térmica (`v0.5.0`)**: Adiciona camada experimental SteamVR no Full Space (`driver_desk2xr.dll`) com rastreamento de mãos de 26 articulações, controles virtuais Index (cedem automaticamente a controles externos), perfis VRChat/PCVR genérico, rotação pelo analógico direito X, pivô cervical sentado e mudo por app VR ao sair; traz detecção automática SBS/Top-Bottom 3D, aba Controle integrada com volume/microfone mestre (0–200%), mudo combinado, áudio espacial por alvo, status de bloqueio/conexão, moldura de foco branca a 50%, host Windows e instalador em 35 idiomas, encerramento seguro do `MediaCodec` e suporte a portas USB não padrão (obrigado a `@NV7150`)
- **Viewport PCVR Push-Frame, Grab/Use/Drop nativo, Dance Lock e vídeo guia (`v0.5.1`)**: Nova aba de ajustes VR com calibração óptica automática e 3 modos (Push-Frame padrão, Direct 100%, Wide Fit), Grab/Use/Drop nativo com 3 dedos (proteção contra falso agarre), mindinho esquerdo curto=Quick Menu / longo=Dance Lock (rastreamento de 31 ossos ao vivo e aviso HUD espacial), menu de ação direito 2D, separação VRChat/PCVR genérico, supressão independente por lado, correção de microfone/PTT `M`/`V`, Grab/Use/scroll do mouse + `F2` nativo e controle `LB`/`RB`/`X`/`L3` ([Guia completo de PCVR em vídeo (EN, MP4)](https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.5.1/Desk2XR-PCVR-Complete-Guide-v0.5.1-EN.mp4) · [Cola rápida KB/M](../assets/pcvr-kbm-guide-en.png))
- **Estabilidade PCVR, monitor de desempenho e Changelog (0.5.2)**: Corrige o vazamento JNI Binder/InputEvent no Android XR (acoplamento pré-pinça 0 ms / retenção 2,2 s mantendo cursor do SO e feixe com monitores ocultos), criptografia AES-GCM sem alocações, cadência ATW/drenagem e margens Push-Frame, HUD de texto VR acompanhando o olhar, inércia de arremesso, atalhos VRChat, monitor de desempenho AURA destacável (Heap, FPS, margem térmica, PSS J/N/O, RAM livre), registro COM do firewall do Windows (ActiveStore), recuperação de microfone/alto-falante virtual, atualização segura para DLLs travadas, filtro de janelas fantasma e link interno para o [Changelog](https://torch-katsuragi.github.io/desk2xr/changelog/)

## Exemplo de configuração: KVM espacial multi-PC

Com o Desk2XR, um único teclado e mouse conectados apenas ao **PC 1** controlam o **PC 1**, apps nativos do Android XR e um **PC 2** independente (sem teclado ou mouse) lado a lado no Home Space, com bordas coloridas por PC e área de transferência compartilhada (`Ctrl+V` entre PCs).

<p align="center">
  <img src="../assets/multi-pc-spatial-kvm.png" alt="Diagrama de hardware e Home Space do KVM espacial multi-PC Desk2XR" width="88%">
</p>

## Streaming `AURA View -> PC`, câmera virtual e mixer de 3 canais

Compartilhe sua visão do Home Space direto no Windows 11: escolha **`Desk2XR AURA Camera`** e **`Desk2XR Broadcast Mic`** no OBS, Discord, Zoom ou YouTube Studio, ajuste **`AURA App`**, **`AURA Mic`** e **`PC Sound`** no mixer VU de 3 canais integrado, ou grave em MP4 sem perda com **`F9`**:

<p align="center">
  <img src="../assets/aura-view-stream.gif" alt="Desk2XR v0.3.22 transmitindo a visão AR ao vivo do XREAL AURA para Windows 11 com mixer de 3 canais, câmera virtual e gravação MP4" width="88%">
</p>

## Requisitos

- **Windows PC (Host)**: Windows 10 / 11 (x64 / ARM64). GPU NVIDIA recomendada (NVENC AV1 / 10-bit HEVC) ou GPU Intel/AMD/Qualcomm com Media Foundation. [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest) e [ViGEmBus](https://github.com/nefarius/ViGEmBus/releases/latest) opcionais.
- **macOS (Host)**: macOS com ScreenCaptureKit e VideoToolbox (`Desk2XRHost-macOS-*.dmg`).
- **Ubuntu / Linux (Host)**: Ubuntu 24.04 LTS+ com GNOME 46+ Wayland e PipeWire (x64 / ARM64). Telas virtuais Mutter, H.264/HEVC (VAAPI/NVENC opcional), microfone virtual, controle `/dev/uinput` e ponte de teclado `evdev`/ADB (`Desk2XRHost-Linux-*.deb` / `.tar.gz`).
- **Android XR (Cliente)**: Android 11 (API 30)+ / dispositivo Android XR (ex.: XREAL AURA).

## Compilar a partir do código-fonte

```powershell
# 1. Compilar e testar o Host Windows
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Compilar o APK Android XR
cd android-xr
.\gradlew.bat assembleDebug

# 3. Empacotar arquivos de release em dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. Compilar, testar e empacotar o Host Linux (Ubuntu 24.04+)
./host-linux/package.sh

# 5. Compilar o Host macOS e DMG (macOS)
cd host-macos
./build_dmg.sh

# 6. Verificar privacidade e dados pessoais
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## Privacidade e segurança

- Todo tráfego de vídeo, áudio, entrada e área de transferência circula exclusivamente entre o seu PC e dispositivo Android XR via rede local ou cabo USB.
- Zero telemetria, zero servidor em nuvem, zero analytics e sem cadastro de conta.
- Veja [PRIVACY.md](../../PRIVACY.md).

## Comunidade e feedback

- Discord (inglês / japonês): [Oberg's Workbench](https://discord.gg/ZeGF6suAHf) — impressões, ajuda na configuração, bugs e ideias
- GitHub Issues: [Torch-Katsuragi/desk2xr/issues](https://github.com/Torch-Katsuragi/desk2xr/issues)
- Site: [sleeptree.jp/desk2xr](https://sleeptree.jp/desk2xr)

## Contribuições e política de PR por IA

- O Desk2XR é desenvolvido com agentes de código IA e aceita PRs assistidos ou escritos por IA devidamente verificados.
- Os PRs enviados podem ser adotados parcialmente, refatorados ou reimplementados antes do merge para preservar a simplicidade arquitetural.
- Veja [CONTRIBUTING.md](../../CONTRIBUTING.md).

## Licença

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — veja [LICENSE](../../LICENSE).
