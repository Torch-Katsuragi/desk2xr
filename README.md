[日本語](#kokage-desk-日本語) | [English](#kokage-desk-english)

---

# Kokage Desk (日本語)

Android XR（XREAL AURA 等）の Home Space 上に、Windows PC の物理ディスプレイ・仮想ディスプレイおよび個別アプリウィンドウを独立した空間ウィンドウとして並べて表示する低遅延マルチモニター配信システム。

Full Space に閉じこもらず、YouTube XR やブラウザ等の Android XR アプリと同居しながらマルチモニター作業・PC ゲームプレイが行えます。

## 主な特徴

- **Home Space マルチウィンドウ共存**: 他の XR アプリを隠さず、PC の各モニターや個別アプリウィンドウを独立パネルとして空間に並列配置可能
- **QR コード一発ペアリング**: PC 側に表示される QR コードを XREAL AURA のカメラで読み取るだけで、IP・ポート・推奨コーデック・ワンタイム鍵を自動設定して接続
- **USB 有線 ＆ Wi-Fi / Tailscale シームレス切替**: `adb reverse` による USB 有線ブリッジと LAN / Tailscale 接続を自動判別・自動復帰
- **10-bit HEVC (`Main10`) 低遅延配信**: NVIDIA NVENC D3D11 ゼロコピー（および Media Foundation フォールバック）対応
- **仮想モニター・AR専用モード**: Virtual Display Driver (MttVDD) 連携により、物理モニターを消灯したまま最大 4 枚の仮想モニターを展開・解像度/DPI 変更・はみ出しウィンドウ枠合わせが可能
- **双方向音声・マルチタッチ入力**: PC 音声の AURA 再生（ソフトリミッター付き音量ブースト・Android XR 空間オーディオ共通 UI 連動）、AURA マイクの PC 転送、10 点マルチタッチ／マウス切替・Bluetooth キーボード・双方向クリップボード対応
- **35 言語対応**: PC ホスト側・Android XR 側ともに OS 言語を自動検出し、XREAL AURA が対応する全 35 言語の切り替えに対応

## かんたんセットアップ（6ステップ）

1. [Releases](https://github.com/Torch-Katsuragi/kokage-desk/releases/latest) から `KokageDesk-AndroidXR-v0.2.0.apk` をダウンロードし、XREAL AURA にインストールして起動します
2. アプリ内の案内（または上記 Releases ページ）から Windows PC 向け配布アーカイブ `KokageDeskHost-Windows-x64.zip` をダウンロードします
3. Windows PC に ZIP を展開し、`KokageDeskHost.exe`（または初回登録用の `Install-KokageDeskHost.cmd`）を起動します
4. PC 画面にペアリング用の QR コードが表示されます
5. AURA アプリ側で「QRペアリング」を押し、PC 画面の QR コードをカメラで読み取ります
6. 接続先 IP や推奨コーデックが自動設定され、サムネイルをタップすると PC 画面が Home Space に開きます

## 動作要件

- **Windows PC (ホスト)**: Windows 10 / 11 (x64)。NVIDIA GPU（NVENC 10-bit HEVC 推奨）または Media Foundation H.264/HEVC 対応 GPU。仮想モニターを使う場合は [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest)（同梱スクリプトから導入可能）
- **Android XR (クライアント)**: Android 11 (API 30) 以上、XREAL AURA 等の Android XR デバイス

## ソースからのビルド

```powershell
# 1. Windows ホストのビルドとセルフテスト
.\host-windows\build.bat
.\host-windows\build\kokage-desk-host.exe --self-test

# 2. Android XR APK のビルド
cd android-xr
gradle assembleDebug

# 3. リリース用 ZIP / APK の梱包 (dist/)
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. 公開前プライバシーチェック
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## プライバシーとセキュリティ

- すべての映像・音声・入力・クリップボードデータは、ローカルネットワーク（LAN / プライベート VPN）または USB ケーブル経由でユーザー自身の PC と Android XR デバイスの間でのみ直接送受信されます
- 外部サーバーへのテレメトリ送信、音声録音データの保存・アップロード、アカウント登録は一切ありません
- 詳細は [PRIVACY.md](PRIVACY.md) を参照してください

## ライセンス

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — 詳細は [LICENSE](LICENSE) を参照してください。

---

# Kokage Desk (English)

A low-latency multi-monitor and multi-window Windows PC streaming system for Android XR (such as XREAL AURA) running directly inside **Home Space**.

Instead of locking you inside an isolated Full Space environment, Kokage Desk lets you place your Windows physical displays, virtual displays, and individual app windows side-by-side with YouTube XR, browsers, and any other Android XR apps.

## Key Features

- **Home Space Multi-Window Coexistence**: Spawn each PC monitor or individual app window as an independent spatial window alongside other Android XR apps
- **One-Scan QR Pairing**: Scan the QR code displayed on the Windows host with XREAL AURA's camera to automatically configure IP addresses, port, recommended codec, and a one-time pairing key
- **Seamless USB Wired & Wi-Fi / Tailscale Handover**: Automatically detects and switches between `adb reverse` USB wired bridge and LAN / Tailscale
- **10-bit HEVC (`Main10`) Low-Latency Streaming**: NVIDIA NVENC D3D11 zero-copy encoding with Media Foundation fallback
- **Virtual Displays & AR-Only Mode**: Integrates with Virtual Display Driver (MttVDD) to turn off physical monitors while running up to 4 virtual displays with per-monitor resolution, DPI scaling, and overflowing window fit
- **Two-Way Audio & Multi-Touch Input**: Low-latency PC audio playback on AURA (with soft-knee limiter boost and native Android XR Spatial Audio UI compatibility), AURA mic forwarding to PC, 10-point multi-touch / mouse toggle, Bluetooth keyboard, and two-way clipboard sync
- **35-Language Support**: Automatically follows the OS language on both Windows Host and Android XR, with manual switching across all 35 languages supported by XREAL AURA

## Quick Start (6 Steps)

1. Download `KokageDesk-AndroidXR-v0.2.0.apk` from [Releases](https://github.com/Torch-Katsuragi/kokage-desk/releases/latest), install it on your XREAL AURA, and launch it.
2. Download `KokageDeskHost-Windows-x64.zip` from the same [Releases](https://github.com/Torch-Katsuragi/kokage-desk/releases/latest) page on your Windows PC.
3. Extract the ZIP and run `KokageDeskHost.exe` (or `Install-KokageDeskHost.cmd` to register Start Menu shortcut, auto-start, and firewall rules).
4. A pairing QR code appears on your Windows PC screen.
5. Tap **QR Pair** in the AURA app and point the camera at the QR code on your PC.
6. Connection settings are configured automatically; tap any monitor thumbnail to open it in Home Space.

## Requirements

- **Windows PC (Host)**: Windows 10 / 11 (x64). NVIDIA GPU recommended (NVENC 10-bit HEVC), with Media Foundation fallback for AMD/Intel GPUs. Optional [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest) for virtual monitors.
- **Android XR (Client)**: Android 11 (API 30)+ / Android XR device (e.g., XREAL AURA).

## Building from Source

```powershell
# 1. Build and self-test the Windows Host
.\host-windows\build.bat
.\host-windows\build\kokage-desk-host.exe --self-test

# 2. Build the Android XR APK
cd android-xr
gradle assembleDebug

# 3. Package release ZIP / APK into dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. Run privacy & PII check
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## Privacy & Security

- All video, audio, input, and clipboard traffic stays strictly between your own PC and Android XR device over your local network or USB cable.
- Zero telemetry, zero cloud relay, zero analytics, and zero account registration.
- See [PRIVACY.md](PRIVACY.md) for the full privacy policy.

## License

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — see [LICENSE](LICENSE) for details.
