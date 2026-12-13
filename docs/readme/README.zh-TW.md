<details>
<summary>🌐 <b>Language / 言語 / 语言 / 언어</b> (繁體中文 · English · 日本語 · 한국어 · 简体中文 · Deutsch · Français · Español · Português · Русский)</summary>

- [English](../../README.md)
- [日本語 (Japanese)](README.ja.md)
- [한국어 (Korean)](README.ko.md)
- [简体中文 (Simplified Chinese)](README.zh-CN.md)
- **繁體中文 (Traditional Chinese)** (目前頁面)
- [Deutsch (German)](README.de.md)
- [Français (French)](README.fr.md)
- [Español (Spanish)](README.es.md)
- [Português (Portuguese)](README.pt.md)
- [Русский (Russian)](README.ru.md)

</details>

# Desk2XR (繁體中文)

專為 Android XR（如 XREAL AURA）**Home Space** 設計的低延遲多螢幕與多視窗 Windows PC 串流系統。

不必受限於封閉的 Full Space 環境，Desk2XR 讓您將 Windows 實體螢幕、虛擬顯示器與單一應用程式視窗，與 YouTube XR、瀏覽器和其他 Android XR App 並排顯示。

<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="在 XREAL AURA Home Space 中與原生 YouTube XR 同框執行多個 Windows 實體與虛擬螢幕的 Desk2XR" width="100%">
</p>
<details>
<summary>📸 更多截圖（一鍵掃碼配對與空間螢幕配置）</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Android XR Home Space 中的掃碼配對與空間螢幕配置畫面" width="100%">
</p>
</details>

## 主要特色

- **Home Space 多視窗共存**：將每個電腦螢幕或應用視窗作為獨立空間視窗展開，與其他 Android XR App 同時並存
- **掃碼一鍵配對**：用 XR 裝置相機掃描 Windows 主機上的 QR Code，自動設定 IP、連接埠、推薦編碼與一次性配對金鑰
- **USB 有線與 Wi-Fi / Tailscale 無縫切換**：自動偵測並在 `adb reverse` USB 有線橋接與區域網路 / Tailscale 間熱切換
- **10-bit HEVC (`Main10`) 低延遲串流**：支援 NVIDIA NVENC D3D11 零拷貝編碼，以及 Intel/AMD Media Foundation 硬體備援
- **虛擬螢幕與比例自動調整**：整合 Virtual Display Driver (MttVDD)，可在關閉實體螢幕（僅 AR 模式）下展開最多 4 個虛擬顯示器；提供「解析度 × 長寬比 × 直向螢幕」矩陣、預設配置、DPI 縮放、切換長寬比時 Home Space 視窗自動變形及拖曳調整螢幕排列
- **無彈窗「PC 操作 -> XR」跨裝置輸入與觸控**：可將電腦滑鼠、實體鍵盤與系統輸入法（透過 `WRITE_SECURE_SETTINGS` 靜默切換輸入法）直接傳送至 XR 空間並支援雙向剪貼簿，每個螢幕亦可獨立切換 10 點觸控或滑鼠模式
- **UAC 與安全桌面支援**：可選安裝 `Desk2XRHostService`，直接檢視並操作 Windows 系統管理員權限提示視窗
- **雙向音訊**：低延遲於 XR 播放 PC 音訊（支援軟限幅音量增益與 PC 自動靜音），並將 XR 麥克風回傳給 PC
- **雙欄 Android 風格設定介面與 35 種語言**：自動偵測系統語系、支援 35 種語言切換並內建多語系意見回饋表單

## 加入 Google Play 封閉測試

Google Play 封閉測試（`Alpha`）現已開放！加入即可直接透過 Play 商店安裝與接收自動更新（支援 35 種語言說明）：

- 測試招募頁面：https://torch-katsuragi.github.io/desk2xr/beta/

## 快速開始（5 步驟）

1. 從 [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) 下載 `Desk2XR-AndroidXR-v0.3.0.apk`（或加入 [Google Play Beta](https://torch-katsuragi.github.io/desk2xr/beta/)），安裝至 XREAL AURA / Android XR 裝置並啟動。
2. 於同一 [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) 頁面下載並執行 Windows 安裝程式 `Desk2XR-Host-Setup-v0.3.0.exe`（精靈會設定開機啟動、防火牆、UAC 服務與選用 MttVDD 虛擬螢幕；亦提供免安裝 `Desk2XRHost-Windows-x64.zip`）。
3. 啟動 Desk2XR Host 後，電腦螢幕上會顯示配對用 QR Code。
4. 在 XR App 中點擊 **QR 配對**，將相機對準電腦上的 QR Code。
5. 連線自動設定完成後，點擊任一螢幕縮圖（或 **開啟全部顯示器**）即可在 Home Space 展開桌面。

## 系統需求

- **Windows PC（主機端）**：Windows 10 / 11 (x64)。建議使用 NVIDIA GPU（NVENC 10-bit HEVC），並相容 Intel/AMD Media Foundation。虛擬顯示器可安裝 [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest)。
- **Android XR（用戶端）**：Android 11 (API 30)+ / Android XR 裝置（例如 XREAL AURA）。

## 從原始碼建置

```powershell
# 1. 建置 Windows 主機並執行自我檢測
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. 建置 Android XR APK
cd android-xr
gradle assembleDebug

# 3. 打包發布檔案至 dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. 執行隱私權檢查
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## 隱私與安全性

- 所有影像、音訊、輸入與剪貼簿資料皆透過區域網路或 USB 連接線，直接在您自己的電腦與 XR 裝置間點對點傳輸。
- 無任何遙測蒐集、雲端中繼、分析追蹤或帳號註冊。
- 詳見 [PRIVACY.md](../../PRIVACY.md)。

## 貢獻與 AI PR 方針

- 本專案結合 AI 編碼代理開發，歡迎經過充分驗證的高品質 AI 輔助或撰寫 PR。
- 為維持架構精簡與一致性，合併 PR 時可能採取部分採用、重構或重新實作的方式。
- 詳見 [CONTRIBUTING.md](../../CONTRIBUTING.md)。

## 授權條款

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — 詳見 [LICENSE](../../LICENSE)。
