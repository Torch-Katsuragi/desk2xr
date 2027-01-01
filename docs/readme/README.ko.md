<p align="center">
  <img src="../assets/demo.gif" alt="Desk2XR v0.4.2 데모(XREAL AURA): 통합 작업 표시줄 호버 미리보기, Windows 앱 창 실시간 리사이즈, Krita 드로잉, Windows 11·macOS·Ubuntu Linux 공간 콕핏" width="100%">
</p>
<details>
<summary>Language</summary>

- [English](../../README.md)
- [日本語 (Japanese)](README.ja.md)
- **한국어 (Korean)** (현재 문서)
- [简体中文 (Simplified Chinese)](README.zh-CN.md)
- [繁體中文 (Traditional Chinese)](README.zh-TW.md)
- [Deutsch (German)](README.de.md)
- [Français (French)](README.fr.md)
- [Español (Spanish)](README.es.md)
- [Português (Portuguese)](README.pt.md)
- [Русский (Russian)](README.ru.md)

</details>

# Desk2XR (한국어)

Android XR(XREAL AURA 등)의 **Home Space**에서 Windows, macOS, Ubuntu Linux PC의 물리 모니터, 가상 디스플레이 및 개별 앱 창을 독립된 공간 창으로 나란히 띄워 조작할 수 있는 저지연 멀티 모니터 스트리밍 시스템입니다.

독립된 Full Space에 갇히지 않고 YouTube XR, 브라우저 등 다른 Android XR 앱과 함께 멀티 모니터 작업과 PC 게임을 즐길 수 있습니다.

<p align="center">
  <img src="../assets/fullspace-appwindows.jpg" alt="Desk2XR v0.4.2: XREAL AURA에서 통합 작업 표시줄 허브, Chrome, macOS와 나란히 띄운 Krita App Window" width="100%">
</p>
<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="XREAL AURA Home Space에서 YouTube XR과 여러 Windows 물리/가상 모니터를 동시에 실행하는 Desk2XR" width="100%">
</p>
<p align="center">
  <strong><a href="https://groups.google.com/g/desk2xr-testers">1. 테스터 Google 그룹 가입</a></strong> &rarr;
  <strong><a href="https://play.google.com/apps/testing/com.k_root.desk2xr">2. Google Play에서 설치</a></strong> &middot;
  <strong><a href="https://github.com/Torch-Katsuragi/desk2xr/releases/latest">3. 호스트 받기 (Windows .exe / macOS .dmg / Ubuntu .deb)</a></strong> &middot;
  <a href="https://torch-katsuragi.github.io/desk2xr/beta/">35개 언어 베타 가이드</a>
</p>

<details>
<summary>추가 스크린샷 (QR 페어링 및 공간 모니터 배치)</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Android XR Home Space의 QR 페어링 및 공간 모니터 배치 화면" width="100%">
</p>
</details>

## 설치 및 빠른 시작 (3단계)

Google Play 비공개 베타(`Alpha`)는 **수동 초대 대기 없이 바로 참여**할 수 있습니다.

1. **XREAL AURA / Android XR에 Desk2XR 설치** *(Google Play 스토어 이용을 적극 권장)*:
   - 먼저 헤드셋과 동일한 Google 계정으로 [**테스터 Google 그룹**](https://groups.google.com/g/desk2xr-testers)에 가입합니다.
   - 다음으로 [**Google Play 옵트인 페이지**](https://play.google.com/apps/testing/com.k_root.desk2xr)(가입 후 [Play 스토어 바로가기](https://play.google.com/store/apps/details?id=com.k_root.desk2xr)도 이용 가능)를 열어 테스터로 참여하고 Google Play에서 설치합니다([35개 언어 베타 가이드](https://torch-katsuragi.github.io/desk2xr/beta/) 참조).
   - *(정식 출시를 위한 '테스터 12명 × 14일' 조건 달성을 위해 가급적 위 Google Play 경로로 참여해 주세요! Play 스토어가 없는 기기용으로 [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest)에서 `Desk2XR-AndroidXR-v*.apk`도 제공합니다.)*
2. **PC에 호스트 설치 (Windows 10 / 11, macOS, Ubuntu 24.04+ Linux)**:
   - **Windows**: [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest)에서 [**`Desk2XR-Host-Setup-v*.exe`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest)를 다운로드해 실행합니다(자동 실행, 방화벽, 선택적 UAC 시스템 서비스, MttVDD 가상 모니터, 원탭 호스트 자동 업데이트 지원. 무설치 `Desk2XRHost-Windows-x64.zip`도 제공).
   - **macOS**: [**`Desk2XRHost-macOS-*.dmg`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest)를 다운로드하여 **Desk2XR Host**를 Applications로 드래그합니다.
   - **Ubuntu / Linux**: [**`Desk2XRHost-Linux-x64.deb`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest)(또는 `arm64.deb`, Ubuntu 24.04+ GNOME Wayland + PipeWire)를 다운로드하여 `sudo dpkg -i Desk2XRHost-Linux-*.deb && sudo apt-get install -f`로 설치합니다(포터블 `.tar.gz`도 제공).
3. **QR 스캔 및 모니터 열기**:
   - PC에서 **Desk2XR Host**를 실행한 뒤 XR 앱에서 **QR 페어링**을 눌러 PC 화면의 QR 코드를 비추세요. 모니터 썸네일(또는 **전체 모니터 열기**)을 탭하면 Home Space에 PC 화면이 열립니다.

## 주요 기능

- **Home Space 멀티 윈도우 공존**: 다른 XR 앱을 가리지 않고 각 PC 모니터나 앱 창을 독립적인 공간 패널로 배치
- **QR 코드 원스캔 페어링**: Windows 호스트의 QR 코드를 XR 카메라로 스캔하면 IP, 포트, 권장 코덱, 일회용 페어링 키를 자동 설정
- **USB 유선 & Wi-Fi / Tailscale 자동 전환 · WAN ABR**: `adb reverse` 유선 브리지와 LAN / Tailscale 연결을 고속 Happy-Eyeballs 탐색으로 자동 전환하며, Tailscale / WAN 지연에 대응하는 적응형 비트레이트(ABR)와 Proto v2(`HKDF-SHA256` 암호화 입력 · 1024-bit 재생 방지) 지원
- **AV1 & 10-bit HEVC (`Main10`) 저지연 스트리밍 · 실시간 코덱 전환**: 하드웨어 AV1(8-bit), 10-bit HEVC, H.264를 NVIDIA NVENC D3D11 제로 카피 또는 Media Foundation(Intel/AMD/Qualcomm)으로 인코딩하며, 스트리밍 중 코덱·비트레이트 즉시 전환 및 광학 시스루(OST)용 순수 블랙 SDR 렌더링 제공
- **가상 모니터 & 화면 비율 자동 추종**: Virtual Display Driver(MttVDD)와 연동해 물리 모니터를 끈 상태(AR 전용 모드)에서도 최대 4개 가상 모니터 생성(4K `2160p` 및 `21:9` / `32:9` 울트라와이드 지원). 해상도 × 화면비 × 세로 화면 매트릭스, 기본 프리셋, DPI 유지, 화면비 변경 시 Home Space 창 자동 리사이즈 및 드래그 배치 지원
- **팝업 없는 `PC 입력 -> XR` 자동 복원 & Quick Deck**: PC 마우스와 물리 키보드(Windows IME 변환, 양방향 클립보드, `WRITE_SECURE_SETTINGS` 무음 자동 IME 전환)를 XR 공간으로 전송하며, 연결 시 PC별 키보드·마우스 공유 상태 자동 복원, 모니터별 10포인트 멀티터치/마우스 전환, 선택형 Quick Deck 단축키 바(고정 Ctrl/Shift/Alt/Win, 복사/붙여넣기/실행취소/캡처) 지원
- **Bluetooth 게임패드 패스스루**: XR 기기에 연결한 Bluetooth 컨트롤러를 ViGEmBus를 통해 Windows Xbox 360 컨트롤러로 전달(호스트 드라이버 원탭 설치, 진동 피드백, 연결 끊김 시 200ms 안전 중립 워치독 포함)
- **UAC / 관리자 권한 창 지원**: 선택 설치되는 `Desk2XRHostService`를 통해 Windows UAC 프롬프트 및 보안 데스크톱 제어 가능
- **드라이버 없는 양방향 오디오**: Windows 11 Process Loopback으로 별도 가상 오디오 드라이버 없이 XR 기기로 PC 오디오 재생(소프트 리미터 볼륨 부스트 및 PC 자동 음소거 지원) 및 XR 마이크 전송
- **실시간 `AURA 화면→PC` 역송출 · 가상 카메라 · 3채널 오디오 믹서**: 개발자 모드 없이 표준 OS `MediaProjection` 대화상자로 전체 화면 또는 단일 앱을 선택해 전용 Windows GPU 미리보기 창으로 전송. 무손실 MP4 + AAC 녹화(`F9` → `Videos\Desk2XR`), OBS / Discord / Zoom / Chrome / YouTube Studio에서 바로 선택하는 Windows 11 가상 카메라(`Desk2XR AURA Camera`), 전용 `Desk2XR Broadcast Mic`, `Spout2` 출력, 실시간 VU 미터가 포함된 3채널 오디오 믹서(수신 PC 에코 없는 타 PC/Mac 합류 `AURA 앱`, `AURA 마이크`, `PC 사운드`) 및 송출 AURA 언어 설정 자동 동기화 지원
- **드라이버 없는 양방향 오디오 & 앱별 공간 오디오 (`v0.4.2`)**: 종단 간 48kHz `float32` Process Loopback으로 별도 가상 오디오 드라이버 없이 PC 오디오 재생, 앱 창별 온디맨드 공간 오디오(`KDA2`) 및 XR 마이크 전송 지원
- **XR에서 원탭 3OS 호스트 자동 업데이트 & 35개 언어 (`v0.4.2`)**: XR 홈 화면에서 Windows·macOS(TCC 권한 유지 로컬 인증서 재서명)·Ubuntu/Linux(포터블 교체 & `.deb` Polkit 헬퍼) 업데이트를 감지해 SHA-256 검증 후 원탭 업데이트·자동 재연결 지원. 모노크롬 2단 Android 설정 UI 및 다국어 피드백 폼 내장
- **선택형 Full Space 공간 콕핏 (`v0.4.2`)**: 기본 Home Space 공존 모드를 유지하면서, 부드러운 고개 돌림 투과(최대 12.5%, 1.0초 유지)·사용자 지정 보조 손바닥 제스처 바·Spatial Pose v2·핸드 트래킹 자동 복구·XR 프리셋 메뉴·2계층 프리셋·6DoF 그룹 이동·추종 모드·포커스 연동 PC 탭 전환 지원
- **App Window 모드·3OS 런처·안티 오클루전·IME 오버레이 (`v0.4.4`)**: Windows 작업 표시줄·macOS Dock(팝업 합성)·Ubuntu Linux Mutter `RecordWindow`(GNOME 즐겨찾기·Wayland CSD 크롭)의 앱과 실행 중인 창을 중복 제거된 아이콘 그리드·다중 창 배지·호버 썸네일(`×` 닫기)로 통합 표시. VDD 없는 비관리자 호스트의 Apps 탭 기본값, Full Space 비율 유지 리사이즈, 점프 목록, GPU 팝업 오버레이, 가려진 브라우저 영상 재생 유지, 0 Mbps 유휴·시야 밖 FPS 제한·제로카피·홀수 크기 1:1 크롭, 알림 릴레이, BT 키보드 그랩, 보안 ASCII 소프트 키보드, Win11 IME 후보 오버레이, `rcWork` 제한, 시작/검색/빠른 설정 및 재연결/잠금 해제 시 AR 전용·자동 소등 복구 지원
- **3OS 원격 `Lock PC`·Lock/UAC 타일·자동 잠금 (`v0.4.4`)**: XR 허브에서 Windows·macOS·Ubuntu Linux를 즉시 잠그고 3OS 잠금 화면 자동 열기(Apps 탭 Lock/UAC 타일, macOS 화면 깨우기 및 ASCII 입력)와 끊김 시 자동 잠금을 지원합니다
- **4OS 내장 제로-VPN Tailscale (`v0.4.5`)**: Windows·macOS·Ubuntu Linux 호스트 및 Android XR에 별도 앱이나 `VpnService` 권한이 필요 없는 사용자 공간 내장 Tailscale(`tsnet`, BSD-3-Clause)을 탑재. OS Tailscale 실행 시 자동 양보, 전용 TCP/UDP 릴레이 암호화 입력, 바이너리 약 21~23% 경량화 및 35개 언어 UI 지원 ([가이드](../tailscale-remote-access.md))
- **탭별 창 작업공간 저장/복원 및 App Window 비율 유지 (`v0.4.6`)**: 고유 `HWND + PID + 프로세스 생성 시각` 기준으로 `Monitors`/`Apps` 탭별 창 위치·크기·최소화 상태를 자동 저장·복원(다중 브라우저 창 충돌 방지), 복귀 시 없던 창 최소화, Full Space 전용 3D 포즈·크기·배율 복원(Home Space 자동 열기 금지), 스테이징 리사이즈 동기화, 토폴로지 붕괴 복구 및 256px 미만 등비 스케일링 추가
- **실험 기능 Full Space PCVR · 3D 자동 감지 · Control 탭 통합 · 과열 방지 (`v0.5.0`)**: 26관절 핸드 트래킹, 외부 SteamVR 컨트롤러 감지 시 자동 양보하는 가상 Index 컨트롤러, VRChat/범용 PCVR 입력 프로필, 오른쪽 스틱 X 회전, 목 회전축 좌식 모드, 종료 시 VR 앱별 음소거를 지원하는 실험 기능 Full Space SteamVR 오버레이(`driver_desk2xr.dll`)를 추가했습니다. SBS/상하 3D 자동 감지 및 원탭 전환, 마스터 스피커/마이크(0–200%), 복합 퀵 액션 음소거, 대상별 공간 오디오, 잠금/숨김/연결 상태가 통합된 Control 탭, 50% 반투명 포커스 프레임, Windows 호스트 UI·설치 프로그램 35개 언어 지원, `MediaCodec` 안전 해제 및 비기본 USB 포트 대응(`@NV7150` 감사) 포함
- **PCVR Push-Frame 시야·네이티브 Grab/Use/Drop·Dance Lock·가이드 영상 (`v0.5.1`)**: 전용 VR 설정 탭과 자동 광학 캘리브레이션 및 3가지 뷰포트 모드(기본 Push-Frame·Direct 100%·광각)를 추가했습니다. 하단 3손가락 Grab/Use/Drop(오인식 방지 가드), 왼손 새끼 단축 Quick Menu / 길게 누르기 Dance Lock(실시간 31본 손가락 추적·공간 HUD 토스트), 오른손 Action Menu 2D 드래그, VRChat/범용 PCVR 2계통 제스처 완전 분리, 좌우 독립 KB/마우스 손 억제, `M`/`V` 마이크 위상 수정 및 PTT 홀드, 마우스 Grab/Use/Drop/휠 및 `F2` 네이티브 마우스 패스스루, 게임패드 `LB`/`RB`/`X`/`L3` 대응을 포함합니다 ([PCVR 전체 가이드 영상(영어 MP4)](https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.5.1/Desk2XR-PCVR-Complete-Guide-v0.5.1-EN.mp4) · [키보드/마우스 치트시트](../assets/pcvr-kbm-guide-en.png))
- **PCVR 안정화·성능 모니터·변경 로그 (0.5.2)**: Android XR의 Binder/InputEvent JNI 로컬 참조 누수 해결(모니터 숨김 시 프리핀치 자동 연결 0ms/2.2초 유지로 OS 핀치 커서와 빔 유지), 제로 할당 AES-GCM 암호화, ATW/드레인 페이싱 및 Push-Frame 여백 수정, 시선 추적 VR 텍스트 HUD, 던지기 팔로스루, VRChat 키바인딩, 팝아웃형 AURA 성능 모니터(Java Heap, FPS, 온도 여유, PSS J/N/O, 여유 RAM), Windows Defender 방화벽 COM 등록(ActiveStore), 가상 마이크/스피커 복구, 잠긴 DLL 업데이트 보호, 유령 창 필터링 및 앱 내 [변경 로그](https://torch-katsuragi.github.io/desk2xr/changelog/) 링크 추가

## 구성 예시: 멀티 PC 공간 KVM

Desk2XR을 사용하면 **PC 1**에만 연결된 물리 키보드와 마우스 1세트로 **PC 1**, 네이티브 Android XR 앱, 그리고 키보드·마우스가 없는 별도 **PC 2**까지 Home Space에서 함께 제어할 수 있으며, PC별 고유 색상 테두리와 PC 간 클립보드 공유(`Ctrl+V`)도 바로 사용할 수 있습니다.

<p align="center">
  <img src="../assets/multi-pc-spatial-kvm.png" alt="Desk2XR 멀티 PC 공간 KVM 하드웨어 및 Home Space 구성도" width="88%">
</p>

## 실시간 `AURA 화면→PC` 스트리밍 · 가상 카메라 · 3채널 믹서

Home Space 화면을 Windows 11 PC로 바로 송출하세요. OBS, Discord, Zoom, YouTube Studio에서 **`Desk2XR AURA Camera`**와 **`Desk2XR Broadcast Mic`**을 선택하고, 내장 3채널 실시간 VU 믹서로 **`AURA 앱`** · **`AURA 마이크`** · **`PC 사운드`**를 조절하거나 **`F9`**로 무손실 MP4 녹화를 할 수 있습니다.

<p align="center">
  <img src="../assets/aura-view-stream.gif" alt="Desk2XR v0.3.22 XREAL AURA 실시간 AR 화면 PC 역송출, 가상 카메라, 방송 마이크 및 3채널 오디오 믹서 데모" width="88%">
</p>

## 시스템 요구 사항

- **Windows PC (호스트)**: Windows 10 / 11 (x64 / ARM64). NVIDIA GPU(NVENC AV1 / 10-bit HEVC 권장) 또는 Intel/AMD/Qualcomm Media Foundation 지원 GPU. 가상 모니터용 [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest) 및 게임패드용 [ViGEmBus](https://github.com/nefarius/ViGEmBus/releases/latest) 선택 설치 지원.
- **macOS (호스트)**: ScreenCaptureKit 및 VideoToolbox 지원 macOS (`Desk2XRHost-macOS-*.dmg`).
- **Ubuntu / Linux (호스트)**: Ubuntu 24.04 LTS+, GNOME 46+ Wayland & PipeWire (x64 / ARM64). Mutter 가상 디스플레이, H.264/HEVC(선택적 VAAPI/NVENC), 가상 마이크, `/dev/uinput` 게임패드, `evdev`/ADB 키보드 브리지 지원 (`Desk2XRHost-Linux-*.deb` / `.tar.gz`).
- **Android XR (클라이언트)**: Android 11 (API 30) 이상 / Android XR 기기(예: XREAL AURA).

## 소스에서 빌드

```powershell
# 1. Windows 호스트 빌드 및 자가 테스트
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Android XR APK 빌드
cd android-xr
.\gradlew.bat assembleDebug

# 3. 릴리스 ZIP / APK 패키징 (dist/)
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. Linux 호스트 빌드, 자가 테스트 및 패키징 (Ubuntu 24.04+)
./host-linux/package.sh

# 5. macOS 호스트 및 DMG 빌드 (macOS)
cd host-macos
./build_dmg.sh

# 6. 개인정보 점검 실행
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## 개인정보 보호 및 보안

- 모든 영상, 오디오, 입력 및 클립보드 트래픽은 로컬 네트워크 또는 USB 케이블을 통해 사용자의 PC와 Android XR 기기 사이에서만 직접 전송됩니다.
- 텔레메트리, 클라우드 릴레이, 분석 수집, 계정 가입이 전혀 없습니다.
- 자세한 내용은 [PRIVACY.md](../../PRIVACY.md)를 참조하세요.

## 커뮤니티 및 피드백

- Discord (영어 / 일본어): [Oberg's Workbench](https://discord.gg/ZeGF6suAHf) — 사용 소감, 설정 도움말, 버그 제보 및 아이디어
- GitHub Issues: [Torch-Katsuragi/desk2xr/issues](https://github.com/Torch-Katsuragi/desk2xr/issues)
- 공식 페이지: [sleeptree.jp/desk2xr](https://sleeptree.jp/desk2xr)

## 기여 및 AI PR 정책

- 본 프로젝트는 AI 코딩 에이전트와 함께 개발되며 검증된 AI 지원/작성 PR을 환영합니다.
- 제출된 PR은 아키텍처 일관성과 간결함을 위해 부분 채택, 리팩터링 또는 재구현될 수 있습니다.
- 자세한 내용은 [CONTRIBUTING.md](../../CONTRIBUTING.md)를 참조하세요.

## 라이선스

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — 자세한 내용은 [LICENSE](../../LICENSE)를 참조하세요.
