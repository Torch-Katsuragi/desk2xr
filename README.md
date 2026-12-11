# こかげデスク (Kokage Desk)

Android XR（XREAL AURA 等）の `Home Space` 上に、Windows PC の全物理ディスプレイ・仮想ディスプレイおよび個別アプリケーションウィンドウ（`HWND`）を独立した複数の空間ウィンドウとして並列表示する低遅延ストリーミングシステム。

## 特徴

- Home Space マルチウィンドウ対応: `StreamWindowActivity`（`documentLaunchMode="always"` + 固有URI）により、モニターごと・ウィンドウごとに独立した空間ウィンドウを生成し、YouTube XR や Chrome 等のネイティブ XR アプリと同居配置可能
- マウス非専有設計: PC 側の物理マウスを空間端で奪わないため、PC 本体と全空間ウィンドウを自然なマルチモニター感覚で運用可能（必要なときだけ HUD の「タッチ操作 ON」で XR 側から逆操作可能）
- モニター単位 & 個別ウィンドウ単位（`HWND`）の二重キャプチャ: `Windows.Graphics.Capture` + D3D11 VideoProcessor による GPU BGRA->NV12 変換と Media Foundation H.264 低遅延エンコード
- 静的画面ペーサー: 画面変化がない静止デスクトップでも初回バースト送信および 5Hz キープアライブにより Android `MediaCodec` の初回フレーム停滞を防止
- クリーンルーム OSS 構成: Apache-2.0（Windows SDK / Android SDK 標準 API のみ使用）

## ディレクトリ構成

- `host-windows/`: Windows ネイティブホスト（C++20 / Win32 / D3D11 / WGC / Media Foundation）
- `android-xr/`: Android XR クライアント（Kotlin / `MediaCodec` 低遅延ハードウェアデコード）
- `scripts/`: 対話デスクトップ起動スクリプト（`Start-KokageDeskHost.ps1`）および結合テスト（`test_stream_client.py`）

## 通信プロトコル（TCP 49152 / UDP 49153）

- UDP `49153`: `"KOKAGE_DESK_DISCOVER"` に対してホスト名・ポート JSON を応答
- HTTP REST (`TCP 49152`):
  - `GET /api/info`: ホスト情報
  - `POST /api/pair`: 6桁 PIN 認証 → Bearer トークン発行
  - `GET /api/sources`: モニター一覧と表示中ウィンドウ（`HWND`）一覧を返却
  - `GET /stream?type=monitor|window&id=<id>&fps=60&bitrate=40000000&token=<token>`: 24バイト Little-Endian `KDV1` ヘッダ + Annex-B H.264 フレームストリーム（双方向ソケット上でクライアントから 16バイト `KDI1` ヘッダで IDR 要求・マウス入力を送信）

## ビルドと起動

```powershell
# 1. Windows ホストのビルド
.\host-windows\build.bat

# 2. 対話デスクトップセッションでのセルフテスト
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\Start-KokageDeskHost.ps1 -SelfTest

# 3. ホスト起動（既定 PIN: 246810）
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\Start-KokageDeskHost.ps1 -Pin 246810

# 4. Android XR APK ビルド
cd android-xr
C:\Android\gradle-8.11.1\bin\gradle.bat assembleDebug
```
