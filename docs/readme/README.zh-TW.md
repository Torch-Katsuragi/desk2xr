<p align="center">
  <img src="../assets/demo.gif" alt="Desk2XR v0.4.1 示範（XREAL AURA）：整合工作列懸停縮圖、Windows 應用程式視窗即時縮放、Krita 繪圖與 Windows 11/macOS/Ubuntu Linux 空間座艙" width="100%">
</p>
<details>
<summary>Language</summary>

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

專為 Android XR（如 XREAL AURA）**Home Space** 設計的低延遲多螢幕與多視窗 Windows、macOS 與 Ubuntu Linux PC 串流系統。

不必受限於封閉的 Full Space 環境，Desk2XR 讓您將 Windows 實體螢幕、虛擬顯示器與單一應用程式視窗，與 YouTube XR、瀏覽器和其他 Android XR App 並排顯示。

<p align="center">
  <img src="../assets/fullspace-appwindows.jpg" alt="Desk2XR v0.4.1：在 XREAL AURA 中將 Krita 應用程式視窗與整合工作列、Chrome 及 macOS 並列懸浮" width="100%">
</p>
<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="在 XREAL AURA Home Space 中與原生 YouTube XR 同框執行多個 Windows 實體與虛擬螢幕的 Desk2XR" width="100%">
</p>
<p align="center">
  <strong><a href="https://groups.google.com/g/desk2xr-testers">1. 加入測試者 Google 群組</a></strong> &rarr;
  <strong><a href="https://play.google.com/apps/testing/com.k_root.desk2xr">2. 前往 Google Play 安裝</a></strong> &middot;
  <strong><a href="https://github.com/Torch-Katsuragi/desk2xr/releases/latest">3. 下載主機端 (Windows .exe / macOS .dmg / Ubuntu .deb)</a></strong> &middot;
  <a href="https://torch-katsuragi.github.io/desk2xr/beta/">35 種語言測試指南</a>
</p>

<details>
<summary>更多截圖（一鍵掃碼配對與空間螢幕配置）</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Android XR Home Space 中的掃碼配對與空間螢幕配置畫面" width="100%">
</p>
</details>

## 安裝與快速開始（3 步驟）

Google Play 封閉測試（`Alpha`）採**自助即時加入**，無需等待開發者手動邀請：

1. **於 XREAL AURA / Android XR 安裝 Desk2XR** *（強烈建議透過 Google Play 商店安裝）*：
   - 先以頭戴裝置所登入的相同 Google 帳號加入[**測試者 Google 群組**](https://groups.google.com/g/desk2xr-testers)。
   - 接著開啟 [**Google Play 加入測試頁面**](https://play.google.com/apps/testing/com.k_root.desk2xr)（加入後亦可直接使用 [Play 商店直連](https://play.google.com/store/apps/details?id=com.k_root.desk2xr)）成為測試人員並直接自 Play 商店安裝（詳見 [35 種語言說明](https://torch-katsuragi.github.io/desk2xr/beta/)）。
   - *（為協助達成正式發布所需的「12 名測試者 × 14 天」門檻，請盡可能優先透過上方 Google Play 參加！無 Play 商店的裝置仍可於 [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) 下載 `Desk2XR-AndroidXR-v*.apk`。）*
2. **於 PC 安裝主機端（Windows 10 / 11、macOS 或 Ubuntu 24.04+ Linux）**：
   - **Windows**：於 [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) 下載並執行 [**`Desk2XR-Host-Setup-v*.exe`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest)（精靈可設定開機啟動、防火牆、選用 UAC 系統服務、MttVDD 虛擬螢幕與一鍵自我更新；亦提供免安裝 `Desk2XRHost-Windows-x64.zip`）。
   - **macOS**：下載 [**`Desk2XRHost-macOS-*.dmg`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) 並將 **Desk2XR Host** 拖移至 Applications。
   - **Ubuntu / Linux**：下載 [**`Desk2XRHost-Linux-x64.deb`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest)（或 `arm64.deb`，Ubuntu 24.04+ GNOME Wayland + PipeWire），執行 `sudo dpkg -i Desk2XRHost-Linux-*.deb && sudo apt-get install -f` 安裝（亦提供可攜式 `.tar.gz`）。
3. **掃碼並展開顯示器**：
   - 在電腦啟動 **Desk2XR Host**（畫面將顯示配對用 QR Code），於 XR App 中點擊 **QR 配對** 掃描即完成連線，點擊任一螢幕縮圖（或 **開啟全部顯示器**）即可在 Home Space 展開桌面。

## 主要特色

- **Home Space 多視窗共存**：將每個電腦螢幕或應用視窗作為獨立空間視窗展開，與其他 Android XR App 同時並存
- **掃碼一鍵配對**：用 XR 裝置相機掃描 Windows 主機上的 QR Code，自動設定 IP、連接埠、推薦編碼與一次性配對金鑰
- **USB 有線與 Wi-Fi / Tailscale 無縫切換及 WAN ABR**：透過高速 Happy-Eyeballs 探測在 `adb reverse` USB 有線橋接與區域網路 / Tailscale 間自動切換，並支援 Tailscale / WAN 調適位元率（ABR）與 Proto v2（`HKDF-SHA256` 加密輸入及 1024-bit 防重放）
- **AV1 與 10-bit HEVC (`Main10`) 低延遲串流與即時切換**：支援硬體 AV1 (8-bit)、10-bit HEVC 及 H.264（NVIDIA NVENC D3D11 零拷貝與 Intel / AMD / Qualcomm Media Foundation 硬體備援），提供串流中即時切換編碼器與位元率、QoS 排程最佳化及光學穿透顯示器專用純黑 SDR 呈現
- **虛擬螢幕與比例自動調整**：整合 Virtual Display Driver (MttVDD)，可在關閉實體螢幕（僅 AR 模式）下展開最多 4 個虛擬顯示器（支援 4K `2160p` 與 `21:9` / `32:9` 超寬螢幕）；提供「解析度 × 長寬比 × 直向螢幕」矩陣、預設配置、DPI 維持、切換長寬比時 Home Space 視窗自動變形及拖曳調整螢幕排列
- **無彈窗「PC 操作 -> XR」自動還原與 Quick Deck**：將電腦滑鼠、實體鍵盤與系統輸入法（透過 `WRITE_SECURE_SETTINGS` 靜默切換輸入法並支援雙向剪貼簿）直接傳送至 XR 空間，支援依 PC 自動還原鍵鼠共用狀態、各螢幕獨立切換 10 點觸控或滑鼠模式，以及選用 Quick Deck 捏合快捷列（Ctrl/Shift/Alt/Win 鎖定、複製/貼上/復原/擷取畫面）
- **藍牙遊戲手把透傳**：將配對至 XR 裝置的藍牙控制器透過 ViGEmBus 模擬為 Windows 原生 Xbox 360 手把（支援主機端單鍵安裝驅動、震動回饋與斷線 200ms 安全歸零守護）
- **UAC 與安全桌面支援**：可選安裝 `Desk2XRHostService`，直接檢視並操作 Windows 系統管理員權限提示視窗
- **免驅動程式雙向音訊**：透過 Windows 11 Process Loopback 無需額外虛擬音效卡即可於 XR 低延遲播放 PC 音訊（支援軟限幅音量增益與 PC 自動靜音），並將 XR 麥克風回傳給 PC
- **即時 `AURA畫面→PC` 串流、虛擬攝影機與 3 聲道混音器**：無需開發者模式，直接在標準 `MediaProjection` 視窗中選擇全螢幕或單一應用程式並串流至 Windows 專用 GPU 預覽視窗。支援無重編碼 MP4 + AAC 錄影（`F9` → `Videos\Desk2XR`）、OBS / Discord / Zoom / Chrome / YouTube Studio 直接選用的 Windows 11 虛擬攝影機（`Desk2XR AURA Camera`）、專用 `Desk2XR Broadcast Mic`、`Spout2` 輸出、附即時 VU 錶的 3 聲道視覺化混音器（含防回音合併其他連線 PC/Mac 音訊的 `AURA 應用`、`AURA 麥克風`、`PC 聲音`），並自動同步串流端 AURA 的介面語言
- **自 XR 端一鍵更新 Windows 主機 & 35 種語言**：可在 XR 主畫面偵測新版並經 SHA-256 驗證後一鍵更新與自動重連；雙欄 Android 風格設定支援 35 種語言與內建意見回饋表單
- **可選 Full Space 空間座艙（`v0.4.1`）**：預設維持 Home Space 並存體驗，可按需切換至具備平滑轉頭透視（最大 12.5% 透明度、停止後保留 1.0 秒）、雙層配置預設、6DoF 整體移動、跟隨模式與焦點連動 PC 分頁切換的 Full Space 模式
- **App Window 模式、整合工作列與通用彈出疊加層（`v0.4.1`）**：將釘選應用程式與執行中視窗整合於附多視窗徽章與可互動懸停縮圖（`×` 關閉）的圖示格線；長按或右鍵可開啟原生跳躍清單卡片選單，並透過隨選 GPU 疊加層顯示右鍵選單/下拉式選單（`#32768`、Chromium/Electron、Qt、WinUI3、WebView2），支援工作區（`rcWork`）自動限制與拖曳回彈、`AURA View` 自身視窗串流、開始/搜尋/快速設定以及 UAC/鎖定暫時視窗
- **三系統遠端鎖定與斷線安全自動鎖定（`v0.4.1`）**：可由 XR 控制中心直接鎖定 Windows / macOS / Ubuntu Linux；在 AR 專用或實體螢幕關閉狀態下意外斷線恢復畫面時會自動鎖定

## 配置範例：多 PC 空間 KVM

透過 Desk2XR，只需在主電腦（**PC 1**）接上一組實體鍵盤滑鼠，就能在 Home Space 中同時操作 **PC 1**、原生 Android XR 應用程式與未接鍵鼠的獨立 **PC 2**，並具備依主機區分的彩色邊框及跨 PC 共用剪貼簿（支援 `Ctrl+V` 貼圖）。

<p align="center">
  <img src="../assets/multi-pc-spatial-kvm.png" alt="Desk2XR 多 PC 空間 KVM 硬體連線與 Home Space 配置圖" width="88%">
</p>

## 即時 `AURA畫面→PC` 串流、虛擬攝影機與 3 聲道混音器

將 Home Space 視角即時串流至 Windows 11 PC：在 OBS、Discord、Zoom 或 YouTube Studio 中直接選擇 **`Desk2XR AURA Camera`** 與 **`Desk2XR Broadcast Mic`**，透過內建 3 聲道即時 VU 混音器平衡 **`AURA 應用`**、**`AURA 麥克風`** 與 **`PC 聲音`**，或按 **`F9`** 無損錄製 MP4：

<p align="center">
  <img src="../assets/aura-view-stream.gif" alt="Desk2XR v0.3.22 將 XREAL AURA 即時 AR 視角串流至 Windows 11 PC 並搭配 3 聲道混音器、虛擬攝影機與無損 MP4 錄影示範" width="88%">
</p>

## 系統需求

- **Windows PC（主機端）**：Windows 10 / 11 (x64 / ARM64)。建議使用 NVIDIA GPU（NVENC AV1 / 10-bit HEVC），並相容 Intel / AMD / Qualcomm Media Foundation。虛擬顯示器可安裝 [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest)，手把透傳可安裝 [ViGEmBus](https://github.com/nefarius/ViGEmBus/releases/latest)。
- **macOS（主機端）**：支援 ScreenCaptureKit 與 VideoToolbox 的 macOS（`Desk2XRHost-macOS-*.dmg`）。
- **Ubuntu / Linux（主機端）**：Ubuntu 24.04 LTS+、GNOME 46+ Wayland 與 PipeWire（x64 / ARM64），支援 Mutter 虛擬螢幕、H.264/HEVC（選用 VAAPI/NVENC）、虛擬麥克風、`/dev/uinput` 手把及 `evdev`/ADB 鍵鼠橋接（`Desk2XRHost-Linux-*.deb` / `.tar.gz`）。
- **Android XR（用戶端）**：Android 11 (API 30)+ / Android XR 裝置（例如 XREAL AURA）。

## 從原始碼建置

```powershell
# 1. 建置 Windows 主機並執行自我檢測
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. 建置 Android XR APK
cd android-xr
.\gradlew.bat assembleDebug

# 3. 打包發布檔案至 dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. 建置、自我檢測並打包 Linux 主機端 (Ubuntu 24.04+)
./host-linux/package.sh

# 5. 建置 macOS 主機端與 DMG (macOS)
cd host-macos
./build_dmg.sh

# 6. 執行隱私權檢查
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
