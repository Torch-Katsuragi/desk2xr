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
  <a href="https://torch-katsuragi.github.io/desk2xr/beta/">35言語ガイド</a> &middot;
  <strong><a href="https://discord.gg/ZeGF6suAHf">Discord (感想・バグ報告)</a></strong>
</p>

<p align="center">
  <img src="../assets/demo.gif" alt="Desk2XR v0.4.2 デモ（XREAL AURA）: 統合タスクバーのホバーサムネイル、フローティング App Window のリアルタイムリサイズ、Krita 描画、Windows 11・macOS・Ubuntu Linux 並列空間コックピット" width="100%">
</p>
<details>
<summary>その他のスクリーンショット（QRペアリング・空間モニター配置）</summary>
<br>
<p align="center">
  <img src="../assets/fullspace-appwindows.jpg" alt="Desk2XR v0.4.2: XREAL AURA 上で統合タスクバーハブ・Chrome・macOS と並べて Krita の App Window を浮かべた様子" width="100%">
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
- **ドライバレス双方向音声・アプリ別空間オーディオ（`v0.4.2`）**: エンドツーエンド 48kHz `float32` の Windows 11 Process Loopback により追加仮想オーディオドライバなしで PC 音声を XR へ配信（ソフトリミッター付き音量ブースト・PC 自動消音対応）、App Window 単位のオンデマンド空間オーディオ（`KDA2`）、XR マイクの PC 転送に対応
- **`AURA画面→PC` 逆配信・仮想カメラ・3ch 音量ミキサー**: 開発者モード不要の標準 OS `MediaProjection` で配信範囲（画面全体・単一アプリ）を都度選び、Windows 専用 GPU プレビューウィンドウへ逆配信。無劣化 MP4 + AAC 直接録画（`F9` → `Videos\Desk2XR`）に加え、OBS / Discord / Zoom / Chrome / YouTube Studio からそのまま選べる Windows 11 仮想カメラ（`Desk2XR AURA Camera`）・配信用専用仮想マイク（`Desk2XR Broadcast Mic`）・`Spout2` 出力・3ch ビジュアル音量ミキサー（エコー防止付き他接続 PC/Mac 音声合流の `AURA アプリ音`・`AURA マイク`・`PC サウンド`、ライブ VU メーター付）・配信元 AURA の言語設定への UI 自動同期に対応
- **3OS ワンタップ自己アップデート ＆ 35 言語対応（`v0.4.2`）**: XR ホーム画面から Windows・macOS（TCC 権限維持のローカル証明書再署名対応）・Ubuntu/Linux（ポータブル置換＆`.deb` Polkit ヘルパー対応）の更新を検知し、SHA-256 検証付きでワンタップ更新・自動再接続が可能。2ペイン Android 風モノクロ設定 UI・35 言語切替・言語別フィードバックフォームを備えます
- **任意の Full Space 空間コックピット（`v0.4.2`）**: 従来の Home Space 同居を既定に保ったまま、平滑化角速度ベースの首振り透過（最大 12.5%・停止後 1.0 秒保持）・カスタム可能な逆手パームジェスチャーバー・Spatial Pose v2・レジューム時の OpenXR ハンドトラッキング自動復旧・XR プリセット操作メニュー・2 層モニタ/空間配置プリセット・6DoF 一括移動・追従モード・フォーカス連動 PC タブ切替・Full Space での「人差し指立て＋中指ピンチ」即右クリック（および 0.55 秒ピンチ静止長押し右クリック）を備えた Full Space モードへ切り替えられます
- **App Window モード・3OS ランチャー・非表示動画維持・IME オーバーレイ（`v0.4.4`）**: Windows 統合タスクバー・macOS Dock（ポップアップ合成対応）・Ubuntu Linux Mutter `RecordWindow`（GNOME お気に入り・Wayland CSD 影クロップ対応）のアプリ一覧と起動中ウィンドウを重複排除付きアイコン一覧＋複数窓バッジ＋操作可能ホバーサムネイル（`×` で閉じる）で統合表示。VDD なし非管理者ホストの Apps タブ既定化、Full Space 比率維持ライブ・リサイズ、ジャンプリスト、GPU オーバーレイ、背面動画再生維持（動的アンチオクルージョン）、0 Mbps アイドル維持・視界外 FPS 制限・ゼロコピー借用・奇数サイズ 1:1 クロップ、通知リレー、BT キーボード奪取、セキュア ASCII ソフトキーボード、Win11 IME 候補オーバーレイ、`rcWork` クランプ、`AURA View` 配信、スタート／検索／クイック設定、および接続／復帰／ロック解除時の Apps タブ AR 専用・自動消灯復旧に対応します
- **3OS リモート `Lock PC`・Lock/UAC タイル・切断時自動ロック（`v0.4.4`）**: 接続中の Windows / macOS / Ubuntu Linux を XR コントロールハブから即ロックでき、3OS 横断のロック画面自動表示（Apps タブの Lock/UAC タイル、macOS スリープ復帰＆ASCII キー入力対応）と、AR 専用／画面消灯中の予期せぬ切断時の自動ロックを備えます
- **4OS 内蔵ゼロ VPN Tailscale（`v0.4.5`）**: Windows・macOS・Ubuntu Linux 各ホストおよび Android XR に、別アプリや `VpnService` 権限不要のユーザー空間内蔵 Tailscale（`tsnet`, BSD-3-Clause）を搭載。OS 側 Tailscale 稼働時は自動で譲り、暗号化入力を専用 TCP/UDP リレー経由で転送。不要パッケージ削減でバイナリを約 21〜23% 軽量化し、35 言語 UI に対応しました（[詳細ガイド](../tailscale-remote-access.md)）
- **タブ別ウィンドウ状態保存・復元＆App Window 比率維持強化（`v0.4.6`）**: `Monitors`／`Apps` タブごとに `HWND + PID + プロセス作成時刻` の一意キーでウィンドウの位置・サイズ・最小化状態を自動保存・復元（複数ブラウザ窓も衝突なし）。タブ復帰時に未存在ウィンドウを最小化し、Full Space 限定で 3D 座標・サイズ・スケールまで自動復元（Home Space では自動オープンなし）。さらにステージング中リサイズ同期、トポロジ切替時の極端な潰れ修復、256px 未満 App Window の等比スケール対応を追加しました
- **実験機能 Full Space PCVR・3D 自動検知・Control タブ統合・過熱防止（`v0.5.0`）**: 26 関節ハンドトラッキング・外部コントローラ接続時に自動で譲る仮想 Index コントローラ・VRChat／汎用 PCVR 入力プロファイル・右スティック X 旋回・首支点シーテッド姿勢・終了時 VR アプリ別音声ミュートを備えた実験機能 Full Space SteamVR オーバーレイ（`driver_desk2xr.dll`）を追加。SBS / 上下 3D 映像の自動検知・ワンタップ切替、マスター音量／マイク（0–200%）・複合クイックアクションミュート・対象別空間オーディオ・ロック／退避／接続状態表示を備えた統合コントロールタブ、50% 半透明フォーカス枠、Windows ホスト UI ＆インストーラー 35 言語化、熱暴走・クラッシュ時の `MediaCodec` 安全解放、非デフォルト USB ポート対応（`@NV7150` 氏に感謝）を実装しました
- **PCVR Push-Frame 視界・純正 Grab/Use/Drop・Dance Lock・操作ガイド動画（`v0.5.1`）**: 専用 VR 設定タブと自動光学キャリブレーション・3 種ビューポート切替（既定 Push-Frame で歪みゼロ＆端 UI 到達／Direct 100%／広角）を追加。下 3 指の純正 Grab/Use/Drop（ピース・メロイック誤掴み防止付き）、左手小指短押し Quick Menu／長押し Dance Lock（指骨格ライブ追跡＆空間 HUD トースト）、右手 Action Menu 2D ドラッグ、VRChat／汎用 PCVR 2 系統ジェスチャー完全分離、KB/マウス左右独立ハンド抑止、`M`/`V` 位相反転修正＆PTT 長押し、マウス Grab/Use/Drop/ホイール＆`F2` 物理マウスパススルー、ゲームパッド `LB`/`RB`/`X`/`L3` 解放クリア、2D パネル消滅修正を実装しました（[PCVR 完全ガイド動画（英語 MP4）](https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.5.1/Desk2XR-PCVR-Complete-Guide-v0.5.1-EN.mp4)・[キーマウ早見表](../assets/pcvr-kbm-guide-en.png)）
- **PCVR 安定化・パフォーマンスモニタ・更新履歴ページ（0.5.2）**: Android XR 上の Binder/InputEvent JNI ローカル参照リークを根本解消（モニタ全退避時もプリピンチ連動 0ms 立ち上がり・2.2秒保持で OS ピンチカーソルとビームが動作）、暗号化ゼロアロケ・ATW/フレームドレイン制御・Push-Frame 余白修正、視線追従 VR テキスト HUD・投げフォロースルー・VRChat キーバインド、Home/Full Space 両対応のポップアウト型 AURA パフォーマンスモニタ（Java Heap / FPS / サーマル余裕度 / PSS J/N/O / 空き RAM）、Windows Defender ファイアウォール COM 明示登録（ActiveStore）、仮想マイク・スピーカー復帰、ロック DLL 耐性アップデート・一時ゴースト除外、アプリ内リンク付き [更新履歴ページ](https://torch-katsuragi.github.io/desk2xr/changelog/?lang=ja) を追加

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

## コミュニティ・フィードバック

- Discord（日本語・英語 OK）: [Oberg's Workbench](https://discord.gg/ZeGF6suAHf) — 感想・セットアップ相談・バグ報告・アイデア
- GitHub Issues: [Torch-Katsuragi/desk2xr/issues](https://github.com/Torch-Katsuragi/desk2xr/issues)
- 製品ページ: [sleeptree.jp/desk2xr](https://sleeptree.jp/desk2xr)

## コントリビュート・PR 方針

- 本プロジェクトは AI コーディングエージェントを活用して開発されており、検証を通過した AI による Pull Request も歓迎しています（本名での DCO 署名や小規模修正の事前 Issue 相談は不要、日英・AI 翻訳いずれも歓迎）。
- AI エージェント向けの構成図とビルド/検証コマンドは [`AGENTS.md`](../../AGENTS.md) にまとめています。
- いただいた PR はシンプルさや設計整合性を保つため一部のみ採用・改変・再実装して取り込む場合がありますが、採用時はリリースノート等で貢献者をクレジット表記いたします。
- 詳細は [CONTRIBUTING.md](../../CONTRIBUTING.md) を参照してください。

## ライセンス

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — 詳細は [LICENSE](../../LICENSE) を参照してください。
