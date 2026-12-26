<p align="center">
  <img src="../assets/demo.gif" alt="Desk2XR v0.4.1 演示（XREAL AURA）：统一任务栏悬停缩略图、Windows 应用窗口实时缩放、Krita 绘图及 Windows 11/macOS/Ubuntu Linux 空间座舱" width="100%">
</p>
<details>
<summary>Language</summary>

- [English](../../README.md)
- [日本語 (Japanese)](README.ja.md)
- [한국어 (Korean)](README.ko.md)
- **简体中文 (Simplified Chinese)** (当前页面)
- [繁體中文 (Traditional Chinese)](README.zh-TW.md)
- [Deutsch (German)](README.de.md)
- [Français (French)](README.fr.md)
- [Español (Spanish)](README.es.md)
- [Português (Portuguese)](README.pt.md)
- [Русский (Russian)](README.ru.md)

</details>

# Desk2XR (简体中文)

一款面向 Android XR（如 XREAL AURA）**Home Space** 的低延迟多屏及多窗口 Windows、macOS 与 Ubuntu Linux PC 串流系统。

无需被锁定在封闭的 Full Space 环境中，Desk2XR 让您可以将 Windows 物理显示器、虚拟显示器以及独立应用窗口与 YouTube XR、浏览器和其他 Android XR 应用并排摆放。

<p align="center">
  <img src="../assets/fullspace-appwindows.jpg" alt="Desk2XR v0.4.1：在 XREAL AURA 中将 Krita 应用窗口与统一任务栏、Chrome 及 macOS 并排悬浮" width="100%">
</p>
<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="在 XREAL AURA Home Space 中与原生 YouTube XR 同屏运行多个 Windows 物理与虚拟显示器的 Desk2XR" width="100%">
</p>
<p align="center">
  <strong><a href="https://groups.google.com/g/desk2xr-testers">1. 加入测试者 Google 群组</a></strong> &rarr;
  <strong><a href="https://play.google.com/apps/testing/com.k_root.desk2xr">2. 前往 Google Play 安装</a></strong> &middot;
  <strong><a href="https://github.com/Torch-Katsuragi/desk2xr/releases/latest">3. 下载主机端 (Windows .exe / macOS .dmg / Ubuntu .deb)</a></strong> &middot;
  <a href="https://torch-katsuragi.github.io/desk2xr/beta/">35 种语言测试指南</a>
</p>

<details>
<summary>更多截图（一键扫码配对与空间显示器布局）</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Android XR Home Space 中的扫码配对与空间显示器布局画面" width="100%">
</p>
</details>

## 安装与快速上手（3 步）

Google Play 封闭测试（`Alpha`）为**自助即时加入**，无需等待开发者手动邀请：

1. **在 XREAL AURA / Android XR 设备安装 Desk2XR** *（强烈建议通过 Google Play 商店安装）*：
   - 首先使用与头显端相同的 Google 账号加入[**测试者 Google 群组**](https://groups.google.com/g/desk2xr-testers)。
   - 接着打开 [**Google Play 加入测试页面**](https://play.google.com/apps/testing/com.k_root.desk2xr)（加入后也可直接访问 [Play 商店页面](https://play.google.com/store/apps/details?id=com.k_root.desk2xr)），成为测试员并直接从 Play 商店安装（详见[35 种语言指南](https://torch-katsuragi.github.io/desk2xr/beta/)）。
   - *（为助力达成正式版发布所需的「12 名测试者 × 14 天」门槛，请尽量优先通过上方 Google Play 参与！无 Play 商店的设备也可从 [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) 下载 `Desk2XR-AndroidXR-v*.apk`。）*
2. **在 PC 安装主机端（Windows 10 / 11、macOS 或 Ubuntu 24.04+ Linux）**：
   - **Windows**：从 [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) 下载并运行 [**`Desk2XR-Host-Setup-v*.exe`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest)（向导可一键配置开机启动、防火墙、可选 UAC 系统服务、MttVDD 虚拟屏及一键自我更新；亦提供免安装 `Desk2XRHost-Windows-x64.zip`）。
   - **macOS**：下载 [**`Desk2XRHost-macOS-*.dmg`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) 并将 **Desk2XR Host** 拖入 Applications。
   - **Ubuntu / Linux**：下载 [**`Desk2XRHost-Linux-x64.deb`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest)（或 `arm64.deb`，Ubuntu 24.04+ GNOME Wayland + PipeWire），运行 `sudo dpkg -i Desk2XRHost-Linux-*.deb && sudo apt-get install -f` 安装（亦提供便携 `.tar.gz`）。
3. **扫码配对并展开显示器**：
   - 在电脑运行 **Desk2XR Host**（屏幕会显示配对二维码），在 XR 应用内点击 **QR 配对** 扫码即可完成配置，点击任意屏幕缩略图（或 **打开全部显示器**）在 Home Space 展开电脑桌面。

## 核心特性

- **Home Space 多窗口共存**：将每个电脑屏幕或应用窗口作为独立空间窗口显示，不遮挡其他 Android XR 应用
- **扫码一键配对**：使用 XR 设备摄像头扫描 Windows 主机端二维码，自动配置 IP、端口、推荐编码器与一次性配对密钥
- **USB 有线与 Wi-Fi / Tailscale 无缝切换与 WAN ABR**：通过高速 Happy-Eyeballs 探测在 `adb reverse` USB 桥接与局域网 / Tailscale 之间无感切换，支持 Tailscale / WAN 自适应码率（ABR）与 Proto v2（`HKDF-SHA256` 加密输入与 1024 位防重放）
- **AV1 与 10-bit HEVC (`Main10`) 低延迟串流与实时切换**：支持硬件 AV1 (8-bit)、10-bit HEVC 与 H.264（NVIDIA NVENC D3D11 零拷贝与 Intel / AMD / Qualcomm Media Foundation 硬件回退），支持串流中实时切换编码器与码率、实时 QoS 调度及面向光学透视显示器的纯黑 SDR 渲染
- **虚拟显示器与窗口比例自适应**：集成 Virtual Display Driver (MttVDD)，支持在关闭物理屏幕（仅 AR 模式）下展开最多 4 块虚拟屏（含 4K `2160p` 与 `21:9` / `32:9` 超宽屏）；支持「分辨率 × 宽高比 × 竖屏」矩阵、默认预设、DPI 保持、切换宽高比时 Home Space 空间窗口自动变形及拖拽调整多屏拓扑
- **无弹窗「PC 键鼠 -> XR」自动恢复与 Quick Deck**：将 PC 鼠标、实体键盘与系统输入法（支持 `WRITE_SECURE_SETTINGS` 静默切换输入法及双向剪贴板）转发至 XR 空间，支持重连时按 PC 自动恢复键鼠共享状态、单屏切换 10 点触控/鼠标模式，以及可选 Quick Deck 捏合快捷工具栏（Ctrl/Shift/Alt/Win 锁定、复制/粘贴/撤销/截图）
- **蓝牙手柄透传**：将与 XR 设备配对的蓝牙手柄通过 ViGEmBus 映射为 Windows 原生 Xbox 360 控制器（支持主机端一键安装驱动、震动反馈及断连 200ms 安全归零看门狗）
- **UAC 与安全桌面支持**：可选安装 `Desk2XRHostService` 系统服务，直接显示并操作 Windows 管理员权限弹窗
- **免驱动双向音频**：通过 Windows 11 Process Loopback 无需安装虚拟声卡即可低延迟播放 PC 声音到 XR（带软限幅音量增益与 PC 自动静音），并将 XR 麦克风回传至 PC
- **实时 `AURA画面→PC` 推流、虚拟摄像头与 3 通道混音器**：无需开发者模式，直接在标准 `MediaProjection` 弹窗中选择全屏或单个应用并推流至 Windows 专用 GPU 预览窗口。支持无重编码 MP4 + AAC 录制（`F9` → `Videos\Desk2XR`）、OBS / Discord / Zoom / Chrome / YouTube Studio 直接选用的 Windows 11 虚拟摄像头（`Desk2XR AURA Camera`）、专用 `Desk2XR Broadcast Mic`、`Spout2` 输出、带实时 VU 电平表的 3 通道可视化混音器（含防回声合并其他已连接 PC/Mac 音频的 `AURA 应用`、`AURA 麦克风`、`PC 声音`），并自动同步推流端 AURA 的界面语言
- **XR 端一键更新 Windows 主机 & 35 种语言**：在 XR 首页自动检测主机新版并经 SHA-256 校验后一键更新重连；黑白双栏 Android 风格设置支持 35 种语言及内置本地化反馈表单
- **可选 Full Space 空间座舱（`v0.4.1`）**：默认保持 Home Space 并存体验，按需切换至具备平滑转头透视（最大 12.5% 透明度、停止后保持 1.0 秒）、双层布局预设、6DoF 整体移动、跟随模式和焦点联动 PC 标签切换的 Full Space 模式
- **App Window 模式、统一任务栏与通用弹出叠加层（`v0.4.1`）**：将固定任务栏应用与运行中窗口统一呈现在带多窗口角标与可交互悬停缩略图（`×` 关闭）的图标网格中；长按或右键即可打开原生跳转列表卡片菜单，并通过按需 GPU 叠加层显示右键菜单/下拉框（`#32768`、Chromium/Electron、Qt、WinUI3、WebView2），支持工作区（`rcWork`）自动约束与拖动回弹、`AURA View` 自身窗口推流、开始/搜索/快速设置以及 UAC/锁屏临时窗口
- **三系统远程锁屏与断线安全自动锁屏（`v0.4.1`）**：可直接从 XR 控制面板锁定 Windows / macOS / Ubuntu Linux；在 AR 专属或物理屏熄灭模式下意外断线恢复屏幕时自动锁屏

## 部署示例：多 PC 空间 KVM

借助 Desk2XR，只需在主电脑（**PC 1**）连接一套实体键鼠，即可在 Home Space 中同时操作 **PC 1**、原生 Android XR 应用以及未接键鼠的独立 **PC 2**，并提供区分主机的彩色边框与跨 PC 共享剪贴板（支持 `Ctrl+V` 传图）。

<p align="center">
  <img src="../assets/multi-pc-spatial-kvm.png" alt="Desk2XR 多 PC 空间 KVM 硬件连接与 Home Space 架构图" width="88%">
</p>

## 实时 `AURA画面→PC` 推流、虚拟摄像头与 3 通道混音器

将 Home Space 视角实时推送到 Windows 11 PC：在 OBS、Discord、Zoom 或 YouTube Studio 中直接选择 **`Desk2XR AURA Camera`** 与 **`Desk2XR Broadcast Mic`**，通过内置 3 通道实时 VU 混音器平衡 **`AURA 应用`**、**`AURA 麦克风`** 与 **`PC 声音`**，或按 **`F9`** 无损录制 MP4：

<p align="center">
  <img src="../assets/aura-view-stream.gif" alt="Desk2XR v0.3.22 将 XREAL AURA 实时 AR 视角推流至 Windows 11 PC 并配备 3 通道混音器、虚拟摄像头与无损 MP4 录制演示" width="88%">
</p>

## 运行要求

- **Windows PC（主机端）**：Windows 10 / 11 (x64 / ARM64)。推荐使用 NVIDIA 显卡（NVENC AV1 / 10-bit HEVC），兼容 Intel / AMD / Qualcomm Media Foundation 硬件编码。虚拟屏可选 [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest)，手柄透传可选 [ViGEmBus](https://github.com/nefarius/ViGEmBus/releases/latest)。
- **macOS（主机端）**：支持 ScreenCaptureKit 与 VideoToolbox 的 macOS（`Desk2XRHost-macOS-*.dmg`）。
- **Ubuntu / Linux（主机端）**：Ubuntu 24.04 LTS+、GNOME 46+ Wayland 与 PipeWire（x64 / ARM64），支持 Mutter 虚拟屏、H.264/HEVC（可选 VAAPI/NVENC）、虚拟麦克风、`/dev/uinput` 手柄及 `evdev`/ADB 键鼠桥接（`Desk2XRHost-Linux-*.deb` / `.tar.gz`）。
- **Android XR（客户端）**：Android 11 (API 30)+ / Android XR 设备（如 XREAL AURA）。

## 从源码构建

```powershell
# 1. 构建 Windows 主机端并运行自检
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. 构建 Android XR APK
cd android-xr
.\gradlew.bat assembleDebug

# 3. 打包发布产物到 dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. 构建、自检并打包 Linux 主机端 (Ubuntu 24.04+)
./host-linux/package.sh

# 5. 构建 macOS 主机端与 DMG (macOS)
cd host-macos
./build_dmg.sh

# 6. 运行隐私合规检查
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## 隐私与安全

- 所有视频、音频、输入与剪贴板数据仅在本地网络或 USB 线缆上于您自己的电脑与 XR 设备之间直接传输。
- 无任何遥测上报、云端中转、统计分析或账号注册。
- 详情请参阅 [PRIVACY.md](../../PRIVACY.md)。

## 贡献与 AI PR 策略

- 本项目使用 AI 编程代理协助开发，欢迎经过充分测试验证的高质量 AI 辅助/编写 PR。
- 为保持代码简洁与架构一致性，合并 PR 时可能会采取部分采纳、重构或重新实现的方式。
- 详情请参阅 [CONTRIBUTING.md](../../CONTRIBUTING.md)。

## 许可证

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — 详见 [LICENSE](../../LICENSE)。
