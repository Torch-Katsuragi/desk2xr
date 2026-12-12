# Privacy Policy — Kokage Desk

Last updated: 2026-12-13

## English

Kokage Desk ("the App") is open-source software licensed under the GNU General Public License v3.0 or later (`GPL-3.0-or-later`).

### 1. Data Collection and Transmission
- **Zero personal data collection**: The App does not collect, store, sell, or transmit any personal information, usage analytics, crash reports, or telemetry to the developer or any third party.
- **Direct device-to-device communication only**: All screen video, audio, touch/mouse/keyboard input, and clipboard data are transmitted directly between your own Windows PC and your Android XR device over your local network (LAN / private VPN) or direct USB cable. No external or cloud servers are used.
- **Local storage only**: Pairing tokens, host IP addresses, and UI preferences (selected language, bitrate, codec, audio boost) are stored solely in local app preferences (`SharedPreferences` on Android / `host_config.json` on Windows) on your own devices.

### 2. Permissions Used on Android
- `android.permission.INTERNET` / `ACCESS_NETWORK_STATE` / `ACCESS_WIFI_STATE` / `CHANGE_WIFI_MULTICAST_STATE`: Used solely to discover and connect to your Kokage Desk Host on your local network or USB `adb reverse` bridge.
- `android.permission.CAMERA` (optional, requested on demand): Used solely on-device to scan the pairing QR code displayed on your Windows PC screen. Camera frames are processed transiently in memory and are never saved or transmitted.
- `android.permission.RECORD_AUDIO` (optional, requested on demand): Used solely when you explicitly enable microphone forwarding to stream voice input directly to your paired Windows PC. Audio is never written to storage or sent to external servers.

### 3. Contact
If you have any questions about this privacy policy, please open an issue at:
https://github.com/Torch-Katsuragi/kokage-desk/issues

---

## 日本語 (プライバシーポリシー)

Kokage Desk（以下「本アプリ」）は GNU General Public License v3.0 or later (`GPL-3.0-or-later`) のもとで公開されているオープンソースソフトウェアです。

### 1. データの収集と送信について
- **個人データの収集なし**: 本アプリは、開発者や第三者サーバーに対して個人情報、利用統計、クラッシュレポート、テレメトリを一切収集・保存・送信しません。
- **端末間の直接通信のみ**: 画面映像、音声、タッチ／マウス／キーボード入力、クリップボード同期データは、すべてユーザー自身のローカルネットワーク（LAN / プライベート VPN）または USB ケーブルを経由して、ユーザー自身の Windows PC と Android XR 端末の間でのみ直接送受信されます。
- **ローカル保存のみ**: ペアリングトークン、接続先ホスト情報、UI 設定（言語、ビットレート、コーデック、音量ブースト等）は、ユーザー自身の端末内のローカル設定領域（Android の `SharedPreferences` および Windows の `host_config.json`）にのみ保存されます。

### 2. Android アプリの権限について
- `INTERNET` / `ACCESS_NETWORK_STATE` / `ACCESS_WIFI_STATE` / `CHANGE_WIFI_MULTICAST_STATE`: ローカルネットワークや USB 有線ブリッジ（`adb reverse`）経由で自身の PC ホストを検出・接続する目的のみに使用します。
- `CAMERA`（任意・機能利用時に要求）: PC 画面に表示されたペアリング用 QR コードを端末内で読み取る目的のみに使用します。カメラ映像はメモリ上で一時処理されるのみで、保存や外部送信は一切行いません。
- `RECORD_AUDIO`（任意・機能利用時に要求）: ユーザーが明示的に「AURAマイク」を ON にした際、自身のペアリング済み PC へ音声入力を直接転送する目的のみに使用します。音声データの録音保存や外部サーバーへの送信は一切行いません。

### 3. お問い合わせ
本プライバシーポリシーに関するお問い合わせは、以下の GitHub Issues までお願いいたします。
https://github.com/Torch-Katsuragi/kokage-desk/issues
