<p align="center">
  <img src="../assets/demo.gif" alt="Desk2XR v0.4.2 示範（XREAL AURA）：整合工作列懸停縮圖、Windows 應用程式視窗即時縮放、Krita 繪圖與 Windows 11/macOS/Ubuntu Linux 空間座艙" width="100%">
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
  <img src="../assets/fullspace-appwindows.jpg" alt="Desk2XR v0.4.2：在 XREAL AURA 中將 Krita 應用程式視窗與整合工作列、Chrome 及 macOS 並列懸浮" width="100%">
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
- **自 XR 端一鍵更新 3 OS 主機 & 35 種語言（`v0.4.2`）**：可於 XR 主畫面偵測 Windows、macOS（本機憑證重簽保留 TCC 權限）與 Ubuntu/Linux（可攜式替換與 `.deb` Polkit 輔助程式）更新，經 SHA-256 驗證後一鍵更新與自動重連；雙欄設定支援 35 種語言與意見回饋表單
- **可選 Full Space 空間座艙（`v0.4.2`）**：預設維持 Home Space 並存體驗，按需切換至平滑轉頭透視（最大 12.5%、1.0 秒保留）、自訂副手掌心手勢列、Spatial Pose v2、恢復時手部追蹤自動重連、XR 預設選單、雙層配置預設、6DoF 整體移動、跟隨模式與焦點連動 PC 分頁切換
- **App Window 模式、3 OS 啟動器、防遮蔽與 IME 候選疊加（`v0.4.4`）**：整合 Windows 工作列、macOS Dock（支援彈出視窗合成）、Ubuntu Linux Mutter `RecordWindow`（GNOME 最愛與 Wayland CSD 陰影裁切）的釘選程式與執行中視窗，具備去重比對、多視窗徽章、可關閉縮圖、無 VDD 非管理員主機預設開啟 Apps 分頁、Full Space 等比即時縮放、跳躍清單、GPU 疊加層、動態防遮蔽維持背景影片播放、0 Mbps 保活、視野外限幀、零拷貝與奇數尺寸 1:1 裁切、通知轉送、藍牙鍵盤擷取、安全 ASCII 軟鍵盤、Win11 IME 疊加、`rcWork` 限制及重連/解鎖後 AR 專用與自動關閉螢幕復原，並支援 48kHz `float32` 與應用別空間音訊（`KDA2`）
- **三系統遠端鎖定、Lock/UAC 磚塊與自動鎖定（`v0.4.4`）**：可由 XR 控制中心鎖定 Windows / macOS / Ubuntu Linux，支援三系統鎖定畫面自動開啟（含 Apps 分頁 Lock/UAC 磚塊、macOS 鎖定喚醒與 ASCII 按鍵輸入）與意外斷線自動鎖定
- **四平台內建免 VPN Tailscale（`v0.4.5`）**：於 Windows、macOS、Ubuntu Linux 主機與 Android XR 內建使用者空間 Tailscale（`tsnet`, BSD-3-Clause），無需另裝 VPN App 或 `VpnService` 權限；系統 Tailscale 啟用時自動禮讓，二進位檔精簡約 21–23%，並支援 35 種語言介面（[指南](../tailscale-remote-access.md)）
- **分頁視窗狀態儲存/還原與 App Window 比例保護（`v0.4.6`）**：以 `HWND + PID + 處理程序建立時間` 唯一識別分別儲存並還原 `Monitors`/`Apps` 分頁的視窗位置、大小與最小化狀態（多個瀏覽器視窗不衝突），切回時最小化不在快照內的視窗，僅在 Full Space 精確還原 3D 姿態/大小/縮放（Home Space 不自動開啟），並支援暫存縮放同步、拓撲塌陷修復與小於 256px 等比縮放
- **實驗功能 Full Space PCVR、3D 自動偵測、控制分頁整合與防過熱強化（`v0.5.0`）**：新增實驗性 Full Space SteamVR 疊加層（`driver_desk2xr.dll`），支援 26 關節手部追蹤、偵測外部 SteamVR 控制器時自動禮讓的虛擬 Index 控制器、VRChat/通用 PCVR 輸入設定檔、右搖桿 X 轉向、頸部樞軸坐姿及結束時依 VR 應用程式靜音；另新增 SBS/上下 3D 自動偵測與一鍵切換、整合主音量/麥克風（0–200%）/複合靜音/依目標空間音訊/鎖定與連線狀態的 Control 分頁、50% 半透明焦點框、35 語言 Windows 主機 UI 與安裝程式、`MediaCodec` 溫度/當機安全釋放及非預設 USB 連接埠支援（感謝 `@NV7150`）
- **PCVR Push-Frame 視口、原生抓取/使用/放下、Dance Lock 與教學影片（`v0.5.1`）**：新增獨立 VR 設定分頁、自動光學校正與 3 種視口模式（預設 Push-Frame 無變形兼顧邊緣 UI、Direct 100%、廣角）；支援下三指抓取/使用/放下（含剪刀手/搖滾手防誤抓）、左小指短按 Quick Menu / 長按 Dance Lock（保留 31 骨骼即時手指追蹤與空間 HUD 提示）、右 Action Menu 二維拖曳、VRChat 與通用 PCVR 雙系統手勢完全分離、鍵鼠左右手獨立抑制、`M`/`V` 麥克風相位修復與長按 PTT、滑鼠抓取/使用/滾輪及 `F2` 原生滑鼠直通、手把 `LB`/`RB`/`X`/`L3` 對應與 2D 視窗軟鍵盤焦點修復（[PCVR 完整教學影片（英文 MP4）](https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.5.1/Desk2XR-PCVR-Complete-Guide-v0.5.1-EN.mp4) · [鍵鼠速查圖](../assets/pcvr-kbm-guide-en.png)）
- **PCVR 穩定性、效能監視器與更新日誌（0.5.2）**：修復 Android XR Binder/InputEvent JNI 本機參照洩漏（隱藏所有螢幕時透過預捏合 0ms 自動掛載/2.2s 保持，繼續顯示系統捏合游標與射線）、零配置 AES-GCM 加密、ATW/影格佇列節流與 Push-Frame 邊距修正、視線跟隨 VR 文字 HUD、投擲跟隨、VRChat 快捷鍵、可彈出式 AURA 效能監視器（Java Heap、FPS、熱餘量、PSS J/N/O 與可用記憶體）、Windows Defender 防火牆 COM 明確註冊（ActiveStore）、虛擬麥克風/喇叭恢復、鎖定 DLL 更新強化、幽靈視窗過濾及應用程式內[更新日誌](https://torch-katsuragi.github.io/desk2xr/changelog/)連結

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

## 社群與回饋

- Discord（英文 / 日文）: [Oberg's Workbench](https://discord.gg/ZeGF6suAHf) — 使用心得、設定協助、錯誤回報與建議交流
- GitHub Issues: [Torch-Katsuragi/desk2xr/issues](https://github.com/Torch-Katsuragi/desk2xr/issues)
- 產品頁面: [sleeptree.jp/desk2xr](https://sleeptree.jp/desk2xr)

## 貢獻與 AI PR 方針

- 本專案結合 AI 編碼代理開發，歡迎經過充分驗證的高品質 AI 輔助或撰寫 PR。
- 為維持架構精簡與一致性，合併 PR 時可能採取部分採用、重構或重新實作的方式。
- 詳見 [CONTRIBUTING.md](../../CONTRIBUTING.md)。

## 授權條款

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — 詳見 [LICENSE](../../LICENSE)。
