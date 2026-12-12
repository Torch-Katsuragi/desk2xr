# Kokage Desk

Android XR（XREAL AURA 等）の Home Space 上に、Windows PC の物理ディスプレイ・仮想ディスプレイおよび個別アプリウィンドウを独立した空間ウィンドウとして並べて表示する低遅延マルチモニター配信システム。

Full Space に閉じこもらず、YouTube XR やブラウザ等の Android XR アプリと同居しながらマルチモニター作業・PC ゲームプレイが行えます。

## 主な特徴

- Home Space マルチウィンドウ共存: 他の XR アプリを隠さず、PC の各モニターを独立パネルとして空間に並列配置可能
- QR コード一発ペアリング: PC 側に表示される QR コードを XREAL AURA のカメラで読み取るだけで、IP・ポート・推奨コーデック・ワンタイム鍵を自動設定して接続
- USB 有線 ＆ Wi-Fi シームレス切替: `adb reverse` による USB 有線ブリッジと LAN / Tailscale 接続を自動判別・自動復帰
- 10-bit HEVC (`Main10`) 低遅延配信: NVIDIA NVENC D3D11 ゼロコピー（および Media Foundation フォールバック）対応
- 仮想モニター・AR専用モード: Virtual Display Driver (MttVDD) 連携により、物理モニターを消灯したまま最大 4 枚の仮想モニターを展開・解像度/DPI 変更可能
- 双方向音声・マルチタッチ入力: PC 音声の AURA 再生（ソフトリミッター付き音量ブースト・空間オーディオ共通 UI 連動）、AURA マイクの PC 転送、10点マルチタッチ・Bluetooth キーボード対応

## かんたんセットアップ（6ステップ）

1. XREAL AURA に Kokage Desk アプリをインストールして起動します
2. アプリ内の案内から Windows PC 向け配布ページ（Releases）を確認します
3. Windows PC に `KokageDeskHost-Windows-x64.zip` を展開し、`kokage-desk-host.exe` を起動します（初回は「PCへインストール」ボタンでスタートメニューと自動起動を登録できます）
4. PC 画面にペアリング用の QR コードが表示されます
5. AURA アプリ側で「QRペアリング」を押し、PC 画面の QR コードをカメラで読み取ります
6. 接続先 IP や推奨コーデックが自動設定され、そのまま PC 画面の配信が始まります

## プライバシーとセキュリティ

- すべての映像・音声・入力・クリップボードデータは、ローカルネットワークまたは USB ケーブル経由でユーザー自身の PC と XREAL AURA の間でのみ直接送受信されます
- 外部サーバーへのテレメトリ送信、音声録音データの保存・アップロード、アカウント登録は一切ありません
- `RECORD_AUDIO` 権限はマイク入力を自分の PC へ転送する目的のみに、`CAMERA` 権限はペアリング用 QR コードを読み取る目的のみに使用します

## リポジトリ構成

- `host-windows/`: Windows ネイティブホスト（C++20 / Win32 / GDI+ / D3D11 / WGC / NVENC / Media Foundation）
- `android-xr/`: Android XR クライアント（Kotlin / MediaCodec / Camera2 + ZXing / AudioTrack）
- `scripts/`: 起動スクリプト、リリース梱包（`Package-Release.ps1`）、個人情報混入チェック（`Test-PrivacyCheck.ps1`）

## ソースからのビルド

```powershell
# 1. Windows ホストのビルドとセルフテスト
.\host-windows\build.bat
.\host-windows\build\kokage-desk-host.exe --self-test

# 2. リリース用 ZIP の作成 (dist/KokageDeskHost-Windows-x64.zip)
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 3. Android XR APK のビルド
cd android-xr
gradle assembleDebug

# 4. 公開前プライバシーチェック
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## ライセンス

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — 詳細は [LICENSE](LICENSE) を参照してください。
