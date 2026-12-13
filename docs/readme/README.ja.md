<details>
<summary>🌐 <b>Language / 言語 / 语言 / 언어</b> (日本語 · English · 한국어 · 简体中文 · 繁體中文 · Deutsch · Français · Español · Português · Русский)</summary>

- [English](../../README.md)
- **日本語 (Japanese)** (現在表示中)
- [한국어 (Korean)](README.ko.md)
- [简体中文 (Simplified Chinese)](README.zh-CN.md)
- [繁體中文 (Traditional Chinese)](README.zh-TW.md)
- [Deutsch (German)](README.de.md)
- [Français (French)](README.fr.md)
- [Español (Spanish)](README.es.md)
- [Português (Portuguese)](README.pt.md)
- [Русский (Russian)](README.ru.md)

</details>

# Desk2XR (日本語)

Android XR（XREAL AURA 等）の **Home Space** 上に、Windows PC の物理ディスプレイ・仮想ディスプレイおよび個別アプリウィンドウを独立した空間ウィンドウとして並べて表示する低遅延マルチモニター配信システム。

Full Space に閉じこもらず、YouTube XR やブラウザなど他の Android XR アプリと同居しながらマルチモニター作業・PC ゲームプレイが行えます。

<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="XREAL AURA の Home Space 上で YouTube XR と複数の Windows 物理・仮想モニターを同時表示する Desk2XR" width="100%">
</p>
<details>
<summary>📸 その他のスクリーンショット（QRペアリング・空間モニター配置）</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Android XR Home Space 上の QR ペアリングと空間モニター配置画面" width="100%">
</p>
</details>

## 主な特徴

- **Home Space マルチウィンドウ共存**: 他の XR アプリを隠さず、PC の各モニターや個別アプリウィンドウを独立パネルとして空間に並列配置可能
- **QR コード一発ペアリング**: PC 側に表示される QR コードを XR 端末のカメラで読み取るだけで、IP・ポート・推奨コーデック・ワンタイム鍵を自動設定して接続
- **USB 有線 ＆ Wi-Fi / Tailscale シームレス切替**: `adb reverse` による USB 有線ブリッジと LAN / Tailscale 接続を自動判別・自動復帰
- **10-bit HEVC (`Main10`) 低遅延配信**: NVIDIA NVENC D3D11 ゼロコピー（および Intel Quick Sync / AMD 等の Media Foundation フォールバック）対応
- **仮想モニター・空間ウィンドウ比率追従**: Virtual Display Driver (MttVDD) 連携により物理モニターを消灯（AR専用モード）したまま最大 4 枚の仮想画面を展開。「解像度 × アスペクト比 × 縦長画面」選択、仮想モニター既定プリセット設定、DPI 変更、アス比や角ドラッグに応じた XR 空間ウィンドウ自動追従、モニター配置ドラッグ変更に対応
- **ポップアップ無し「PC操作→XR」連携・マルチタッチ入力**: PC のマウスと物理キーボード（Windows IME 変換や双方向クリップボード、および `WRITE_SECURE_SETTINGS` による無言 IME 切替）をそのまま XR 空間へ転送でき、モニターごとに 10 点マルチタッチ／マウスモードの切替も可能
- **UAC / 管理者画面対応**: オプションの `Desk2XRHostService` により Windows の UAC 確認画面・セキュアデスクトップもそのまま表示・操作可能
- **双方向音声**: PC 音声の XR 再生（ソフトリミッター付き音量ブースト・PC 自動消音対応）および XR マイクの PC 転送に対応
- **2ペイン Android 風設定 UI ＆ 35 言語対応**: OS 言語の自動検出・35 言語の手動切替・言語別の設定内フィードバックフォームに対応

## Google Play クローズドベータテスト参加

Google Play のクローズドテスト（`Alpha`）を公開しました。Play ストアからの自動アップデート付きで試用いただけます（35 言語対応ガイド）:

- テスター募集ページ: https://torch-katsuragi.github.io/desk2xr/beta/

## かんたんセットアップ（5ステップ）

1. [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) から `Desk2XR-AndroidXR-v0.3.0.apk`（または [Google Play ベータ](https://torch-katsuragi.github.io/desk2xr/beta/)）を XREAL AURA / Android XR 端末にインストールして起動します。
2. 同じ [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) ページから Windows PC 向けインストーラー `Desk2XR-Host-Setup-v0.3.0.exe` をダウンロードして実行します（ウィザードで自動起動・ファイアウォール・UAC サービス・任意の仮想画面 MttVDD をまとめて設定可能。ポータブル版 `Desk2XRHost-Windows-x64.zip` もあります）。
3. 起動すると、PC 画面にペアリング用の QR コードが表示されます。
4. XR アプリ側で「QRペアリング」を押し、PC 画面の QR コードをカメラで読み取ります。
5. 接続設定が自動登録され、モニターのサムネイル（または「全モニターを展開」）をタップすると Home Space に PC 画面が開きます。

## 動作要件

- **Windows PC (ホスト)**: Windows 10 / 11 (x64)。NVIDIA GPU（NVENC 10-bit HEVC 推奨）または Intel / AMD 等の Media Foundation H.264/HEVC 対応 GPU。仮想モニターを使う場合は [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest)（同梱スクリプト／ウィザードから導入可能）。
- **Android XR (クライアント)**: Android 11 (API 30) 以上、XREAL AURA 等の Android XR デバイス。

## ソースからのビルド

```powershell
# 1. Windows ホストのビルドとセルフテスト
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Android XR APK のビルド
cd android-xr
gradle assembleDebug

# 3. リリース用 ZIP / APK の梱包 (dist/)
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. 公開前プライバシーチェック
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## プライバシーとセキュリティ

- 映像・音声・入力・クリップボードデータはすべて、ローカルネットワークまたは USB ケーブル経由でユーザー自身の PC と Android XR デバイスの間でのみ直接通信されます。
- 外部サーバーへのテレメトリ送信、音声録音データの保存・アップロード、アカウント登録は一切ありません。
- 詳細は [PRIVACY.md](../../PRIVACY.md) を参照してください。

## コントリビュート・PR 方針

- 本プロジェクトは AI コーディングエージェントを活用して開発されており、検証を通過した AI による Pull Request も歓迎しています。
- いただいた PR はシンプルさや設計整合性を保つため、一部のみ採用・改変・再実装して取り込む場合があります。
- 詳細は [CONTRIBUTING.md](../../CONTRIBUTING.md) を参照してください。

## ライセンス

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — 詳細は [LICENSE](../../LICENSE) を参照してください。
