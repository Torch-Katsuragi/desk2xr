<details>
<summary>Language</summary>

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

Android XR（XREAL AURA 等）の **Home Space** 上に、Windows・macOS・Ubuntu Linux PC の物理ディスプレイ・仮想ディスプレイおよび個別アプリウィンドウを独立した空間ウィンドウとして並べて表示する低遅延マルチモニター配信システム。

Full Space に閉じこもらず、YouTube XR やブラウザなど他の Android XR アプリと同居しながらマルチモニター作業・PC ゲームプレイが行えます。

<p align="center">
  <strong><a href="https://groups.google.com/g/desk2xr-testers">1. テスター用 Google グループに参加</a></strong> &rarr;
  <strong><a href="https://play.google.com/apps/testing/com.k_root.desk2xr">2. Google Play からインストール</a></strong> &middot;
  <strong><a href="https://github.com/Torch-Katsuragi/desk2xr/releases/latest">3. ホストを取得 (Windows .exe / macOS .dmg / Ubuntu .deb)</a></strong> &middot;
  <a href="https://torch-katsuragi.github.io/desk2xr/beta/">35言語ガイド</a>
</p>

<p align="center">
  <img src="../assets/demo.gif" alt="Desk2XR v0.4.1 デモ（XREAL AURA）: 統合タスクバーのホバーサムネイル、フローティング App Window のリアルタイムリサイズ、Krita 描画、Windows 11・macOS・Ubuntu Linux 並列空間コックピット" width="100%">
</p>
<details>
<summary>その他のスクリーンショット（QRペアリング・空間モニター配置）</summary>
<br>
<p align="center">
  <img src="../assets/fullspace-appwindows.jpg" alt="Desk2XR v0.4.1: XREAL AURA 上で統合タスクバーハブ・Chrome・macOS と並べて Krita の App Window を浮かべた様子" width="100%">
</p>
<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="XREAL AURA の Home Space 上で YouTube XR と複数の Windows 物理・仮想モニターを同時表示する Desk2XR" width="100%">
</p>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Android XR Home Space 上の QR ペアリングと空間モニター配置画面" width="100%">
</p>
<p align="center">
  <img src="../assets/fullspace-rightclick-gesture.gif" alt="Desk2XR Full Space 素手右クリックジェスチャー: 人差し指を伸ばしたまま親指＋中指をピンチして即座に右クリックメニューを開く様子" width="84%">
</p>
</details>

## インストール ＆ クイックスタート（3ステップ）

Google Play クローズドベータ（`Alpha`）は **招待待ち不要でその場ですぐ参加** できます。

1. **XREAL AURA / Android XR に Desk2XR を導入**（**Google Play ストア** 経由を強く推奨）:
   - まず、ヘッドセット側と同じ Google アカウントで [**テスター用 Google グループ**](https://groups.google.com/g/desk2xr-testers) に参加します。
   - 続いて [**Google Play オプトインページ**](https://play.google.com/apps/testing/com.k_root.desk2xr)（参加後は [Play ストア直リンク](https://play.google.com/store/apps/details?id=com.k_root.desk2xr) も利用可）を開き、テストに参加して Play ストアからインストールします（詳しくは [35言語対応ベータ案内](https://torch-katsuragi.github.io/desk2xr/beta/)）。
   - *（Google Play 一般公開の「12人×14日」条件達成のため、可能な限り上の Google Play 経由でご参加いただけると大変助かります！Play 非搭載環境向けに [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) で `Desk2XR-AndroidXR-v*.apk` も配布しています。）*
2. **PC にホストを導入（Windows 10 / 11・macOS・Ubuntu 24.04+ Linux）**:
   - **Windows**: [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) から [**`Desk2XR-Host-Setup-v*.exe`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest)（x64 / ARM64 両対応）をダウンロードして実行します（自動起動・ファイアウォール・任意の UAC 用システムサービス・仮想画面 MttVDD・任意のゲームパッド用 ViGEmBus・ホスト自己アップデートを一括設定可能。ポータブル版 `Desk2XRHost-Windows-x64.zip` / `arm64.zip` もあります）。
   - **macOS**: [**`Desk2XRHost-macOS-*.dmg`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) をダウンロードし、**Desk2XR Host** を Applications へドラッグします。
   - **Ubuntu / Linux**: [**`Desk2XRHost-Linux-x64.deb`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest)（または `arm64.deb`、Ubuntu 24.04+ GNOME Wayland + PipeWire）をダウンロードし、`sudo dpkg -i Desk2XRHost-Linux-*.deb && sudo apt-get install -f` でインストールします（ポータブル `.tar.gz` もあります）。
3. **QR を読み取ってモニターを開く**:
   - PC で **Desk2XR Host** を起動し、XR アプリ側の **QRペアリング** で PC 画面の QR コードを読み取れば設定完了です。モニターのサムネイル（または **全モニターを展開**）をタップすると Home Space に PC 画面が開きます。

## 主な特徴

- **Home Space マルチウィンドウ共存**: 他の XR アプリを隠さず、PC の各モニターや個別アプリウィンドウを独立パネルとして空間に並列配置可能
- **QR コード一発ペアリング**: PC 側に表示される QR コードを XR 端末のカメラで読み取るだけで、IP・ポート・推奨コーデック・ワンタイム鍵を自動設定して接続
- **USB 有線 ＆ Wi-Fi / Tailscale シームレス切替・WAN 対応 ABR**: `adb reverse` USB 有線ブリッジと LAN / Tailscale 接続を高速 Happy-Eyeballs 探索で自動判別・無停止切替し、Tailscale / WAN 遅延に応じたアダプティブビットレート（ABR）と Proto v2（`HKDF-SHA256` 暗号化入力・1024-bit リプレイ保護）に対応
- **AV1 ＆ 10-bit HEVC (`Main10`) 低遅延配信・ライブ切替**: ハードウェア AV1 (8-bit) / 10-bit HEVC / H.264 に対応し、NVIDIA NVENC D3D11 ゼロコピーおよび Media Foundation（Intel / AMD / Qualcomm）フォールバック、配信中のコーデック・ビットレート即時切替、光学シースルー向けの純黒保持 SDR 表示を実現
- **仮想モニター・空間ウィンドウ比率追従**: Virtual Display Driver (MttVDD) 連携により物理モニターを消灯（AR専用モード）したまま最大 4 枚の仮想画面を展開。「解像度 × アスペクト比 × 縦長画面」選択（4K `2160p`・`21:9` / `32:9` ウルトラワイド対応）、仮想モニター既定プリセット設定、DPI 維持、アス比や角ドラッグに応じた XR 空間ウィンドウ自動追従、モニター配置ドラッグ変更に対応
- **ポップアップ無し「PC操作→XR」連携・キーマウ自動復元・Quick Deck**: PC のマウスと物理キーボード（Windows IME 変換、双方向クリップボード、`WRITE_SECURE_SETTINGS` による無言 IME 切替）をそのまま XR 空間へ転送でき、接続時のPC別キーマウ共有状態の排他自動復元、モニターごとの 10 点マルチタッチ／マウス切替、ピンチ操作向けの任意ショートカットバー Quick Deck（Ctrl/Shift/Alt/Win・コピー/ペースト/元に戻す/画面切り抜き）に対応
- **Bluetooth ゲームパッドパススルー**: XR 端末に繋いだ Bluetooth コントローラーを ViGEmBus 経由で Windows の Xbox 360 コントローラーとして転送（ホスト側ワンタップ導入・振動フィードバック・200ms 切断時安全ニュートラル機能付き）
- **UAC / 管理者画面対応**: オプションの `Desk2XRHostService` により Windows の UAC 確認画面・セキュアデスクトップもそのまま表示・操作可能
- **ドライバレス双方向音声**: Windows 11 Process Loopback により追加仮想オーディオドライバなしで PC 音声を XR へ配信（ソフトリミッター付き音量ブースト・PC 自動消音対応）、XR マイクの PC 転送にも対応
- **`AURA画面→PC` 逆配信・仮想カメラ・3ch 音量ミキサー**: 開発者モード不要の標準 OS `MediaProjection` で配信範囲（画面全体・単一アプリ）を都度選び、Windows 専用 GPU プレビューウィンドウへ逆配信。無劣化 MP4 + AAC 直接録画（`F9` → `Videos\Desk2XR`）に加え、OBS / Discord / Zoom / Chrome / YouTube Studio からそのまま選べる Windows 11 仮想カメラ（`Desk2XR AURA Camera`）・配信用専用仮想マイク（`Desk2XR Broadcast Mic`）・`Spout2` 出力・3ch ビジュアル音量ミキサー（エコー防止付き他接続 PC/Mac 音声合流の `AURA アプリ音`・`AURA マイク`・`PC サウンド`、ライブ VU メーター付）・配信元 AURA の言語設定への UI 自動同期に対応
- **AURA からのワンタップ PC 更新 ＆ 35 言語対応**: XR ホーム画面から Windows ホストの更新を検知して SHA-256 検証付きでワンタップ更新・自動再接続が可能。2ペイン Android 風モノクロ設定 UI・35 言語切替・言語別フィードバックフォームを備えます
- **任意の Full Space 空間コックピット（`v0.4.1`）**: 従来の Home Space 同居を既定に保ったまま、必要に応じて平滑化角速度ベースの首振り透過（最大 12.5%・停止後 1.0 秒保持）・2 層モニタ/空間配置プリセット・6DoF 一括移動・追従モード・フォーカス連動 PC タブ切替・Full Space での「人差し指立て＋中指ピンチ」即右クリック（およびマウスモード・macOS タッチモードでの 0.55 秒ピンチ静止長押し右クリック対応）を備えた Full Space モードへ切り替えられます
- **App Window モード・統合タスクバー・汎用ポップアップオーバーレイ（`v0.4.1`）**: タスクバーのピン留めアプリと起動中ウィンドウを白枠アイコン一覧＋複数窓バッジ＋操作可能ホバーサムネイル（`×` で閉じる）で統合表示。長押し／右クリックで Windows 標準のジャンプリストをチップメニュー表示し、オンデマンド GPU オーバーレイで各種右クリックメニュー／プルダウン（`#32768`・Chromium/Electron・Qt・WinUI3・WebView2）を描画。さらに作業領域（`rcWork`）自動クランプとドラッグ後スナップバック、`AURA View` の App Window 配信、スタート／検索／クイック設定、モニタ非表示時の UAC／ロック画面一時ウィンドウに対応します
- **3OS リモート `Lock PC` ＆切断時自動ロック（`v0.4.1`）**: 接続中の Windows / macOS / Ubuntu Linux を XR コントロールハブから即ロック可能。AR専用モードや物理画面消灯中に予期せず切断された場合は、物理画面復元と同時に自動で端末をロックして放置時の覗き見を防ぎます

## 構成例：マルチ PC 空間 KVM

Desk2XR を使うと、手元のメイン PC（**PC 1**）にだけ繋いだ 1 組の物理キーボード・マウスから、**PC 1**・ネイティブ Android XR アプリ・キーマウ未接続の独立した別 PC（**PC 2**）のすべてを Home Space 上で並列操作し、PC ごとの固有色枠や PC 間の画像クリップボード共有（`Ctrl+V`）まで組み合わせて使えます。

<p align="center">
  <img src="../assets/multi-pc-spatial-kvm.png" alt="Desk2XR マルチ PC 空間 KVM のハードウェア接続と Home Space 展開構成図" width="88%">
</p>

## `AURA画面→PC` ライブ配信・仮想カメラ・3ch 音量ミキサー

Home Space の視界を Windows 11 PC へそのまま配信・共有。OBS / Discord / Zoom / YouTube Studio で **`Desk2XR AURA Camera`** と **`Desk2XR Broadcast Mic`** を選ぶだけで配信でき、内蔵の 3ch ライブ VU ミキサーで **`AURA アプリ音`**・**`AURA マイク`**・**`PC サウンド`** を個別調整したり、**`F9`** で無劣化 MP4 録画できます。

<p align="center">
  <img src="../assets/aura-view-stream.gif" alt="Desk2XR v0.3.22 により XREAL AURA の視界を Windows 11 PC へライブ配信し、3ch 音量ミキサー・仮想カメラ・配信マイク・無劣化 MP4 録画をマルチ PC 空間ウィンドウと同時に動かすデモ" width="88%">
</p>

## 動作要件

- **Windows PC (ホスト)**: Windows 10 / 11 (x64 / ARM64)。NVIDIA GPU（NVENC AV1 / 10-bit HEVC 推奨）または Intel / AMD / Qualcomm 等の Media Foundation 対応 GPU。仮想モニター用の [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest) およびゲームパッド用の [ViGEmBus](https://github.com/nefarius/ViGEmBus/releases/latest)（任意・ワンタップ導入可）。
- **macOS (ホスト)**: ScreenCaptureKit および VideoToolbox 対応の macOS（`Desk2XRHost-macOS-*.dmg`）。
- **Ubuntu / Linux (ホスト)**: Ubuntu 24.04 LTS 以降、GNOME 46+ Wayland & PipeWire（x64 / ARM64）。Mutter 仮想ディスプレイ、H.264/HEVC（任意の VAAPI/NVENC）、仮想マイク、`/dev/uinput` ゲームパッド、`evdev`/ADB キーボードブリッジに対応（`Desk2XRHost-Linux-*.deb` / `.tar.gz`）。
- **Android XR (クライアント)**: Android 11 (API 30) 以上、XREAL AURA 等の Android XR デバイス。

## ソースからのビルド

```powershell
# 1. Windows ホストのビルドとセルフテスト
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Android XR APK のビルド
cd android-xr
.\gradlew.bat assembleDebug

# 3. リリース用 ZIP / APK の梱包 (dist/)
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. Linux ホストのビルド・セルフテスト・パッケージ作成 (Ubuntu 24.04+)
./host-linux/package.sh

# 5. macOS ホスト & DMG のビルド (macOS)
cd host-macos
./build_dmg.sh

# 6. 公開前プライバシーチェック
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## プライバシーとセキュリティ

- 映像・音声・入力・クリップボードデータはすべて、ローカルネットワークまたは USB ケーブル経由でユーザー自身の PC と Android XR デバイスの間でのみ直接通信されます。
- 外部サーバーへのテレメトリ送信、音声録音データの保存・アップロード、アカウント登録は一切ありません。
- 詳細は [PRIVACY.md](../../PRIVACY.md) を参照してください。

## コントリビュート・PR 方針

- 本プロジェクトは AI コーディングエージェントを活用して開発されており、検証を通過した AI による Pull Request も歓迎しています（本名での DCO 署名や小規模修正の事前 Issue 相談は不要、日英・AI 翻訳いずれも歓迎）。
- AI エージェント向けの構成図とビルド/検証コマンドは [`AGENTS.md`](../../AGENTS.md) にまとめています。
- いただいた PR はシンプルさや設計整合性を保つため一部のみ採用・改変・再実装して取り込む場合がありますが、採用時はリリースノート等で貢献者をクレジット表記いたします。
- 詳細は [CONTRIBUTING.md](../../CONTRIBUTING.md) を参照してください。

## ライセンス

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — 詳細は [LICENSE](../../LICENSE) を参照してください。
