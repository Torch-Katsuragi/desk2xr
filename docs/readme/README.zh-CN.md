<p align="center">
  <img src="../assets/demo.gif" alt="Desk2XR v0.4.2 演示（XREAL AURA）：统一任务栏悬停缩略图、Windows 应用窗口实时缩放、Krita 绘图及 Windows 11/macOS/Ubuntu Linux 空间座舱" width="100%">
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
  <img src="../assets/fullspace-appwindows.jpg" alt="Desk2XR v0.4.2：在 XREAL AURA 中将 Krita 应用窗口与统一任务栏、Chrome 及 macOS 并排悬浮" width="100%">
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
- **免驱动双向音频与应用级空间音频（`v0.4.2`）**：端到端 48kHz `float32` Windows 11 Process Loopback（无需虚拟声卡）、按需应用窗口空间音频路由（`KDA2`）及 XR 麦克风回传
- **三系统一键主机自动更新 & 35 种语言（`v0.4.2`）**：在 XR 首页自动检测 Windows、macOS（本地证书重签名保留 TCC 权限）与 Ubuntu/Linux（便携替换与 `.deb` Polkit 辅助程序）更新，经 SHA-256 校验后一键更新重连；黑白双栏设置支持 35 种语言及内置反馈表单
- **可选 Full Space 空间座舱（`v0.4.2`）**：默认保持 Home Space 并存体验，按需切换至平滑转头透视（最大 12.5%、1.0 秒保持）、自定义副手掌心手势栏、Spatial Pose v2、恢复时手势追踪自动重连、XR 预设菜单、双层布局预设、6DoF 整体移动、跟随模式与焦点联动 PC 标签切换
- **App Window 模式、三系统启动器、防遮挡与 IME 候选叠加（`v0.4.4`）**：统一汇集 Windows 任务栏、macOS Dock（支持弹窗合成）、Ubuntu Linux Mutter `RecordWindow`（GNOME 收藏与 Wayland CSD 阴影裁剪）的固定应用与运行中窗口，支持去重匹配、多窗口角标、可关闭缩略图、无 VDD 非管理员主机默认进入 Apps 页、Full Space 等比实时缩放、跳转列表、GPU 叠加层、防遮挡保持后台视频播放、0 Mbps 保活、视野外限帧、零拷贝与奇数尺寸 1:1 裁剪、通知中继、蓝牙键盘抓取、安全 ASCII 软键盘、Win11 IME 叠加、`rcWork` 限制及重连/解锁后 AR 专属与自动熄屏恢复
- **三系统远程锁屏、Lock/UAC 磁贴与自动锁屏（`v0.4.4`）**：可从 XR 面板锁定 Windows / macOS / Ubuntu Linux，支持三系统锁屏自动打开（含 Apps 页 Lock/UAC 磁贴、macOS 锁屏唤醒与 ASCII 按键输入）及意外断线自动锁屏
- **四平台内置免 VPN Tailscale（`v0.4.5`）**：在 Windows、macOS、Ubuntu Linux 主机与 Android XR 上内置用户态 Tailscale（`tsnet`, BSD-3-Clause），无需单独安装 VPN 应用或申请 `VpnService` 权限；系统级 Tailscale 运行时自动让路，二进制体积精简约 21–23%，并提供全部 35 种语言 UI（[指南](../tailscale-remote-access.md)）
- **标签页窗口状态保存/恢复与 App Window 比例保护（`v0.4.6`）**：按 `HWND + PID + 进程创建时间` 唯一标识为 `Monitors`/`Apps` 标签页分别保存并恢复窗口位置、尺寸与最小化状态（多浏览器窗口互不冲突），切回时最小化新增窗口，仅在 Full Space 精确恢复 3D 姿态/尺寸/缩放（Home Space 不自动弹窗），并新增暂存缩放同步、拓扑塌陷修复与低于 256px 等比缩放
- **实验功能 Full Space PCVR、3D 自动检测、控制页整合与防过热加固（`v0.5.0`）**：新增实验性 Full Space SteamVR 叠加层（`driver_desk2xr.dll`），支持 26 关节手部追踪、检测外部 SteamVR 手柄时自动让出的虚拟 Index 手柄、VRChat/通用 PCVR 输入配置、右摇杆 X 转向、颈部枢轴坐姿及退出时按 VR 应用静音；并新增左右/上下 3D 自动检测与一键切换、集成主音量/麦克风（0–200%）/复合静音/按目标空间音频/锁定与连接状态的 Control 标签页、50% 半透明焦点框、35 语言 Windows 主机 UI 与安装器、`MediaCodec` 温度/崩溃安全释放及非默认 USB 端口支持（感谢 `@NV7150`）
- **PCVR Push-Frame 视口、原生抓取/使用/放下、Dance Lock 与指南视频（`v0.5.1`）**：新增独立 VR 设置页、自动光学标定与 3 种视口模式（默认 Push-Frame 无畸变兼顾边缘 UI、Direct 100%、广角）；支持下三指抓取/使用/放下（含剪刀手/摇滚手防误抓）、左小指短按 Quick Menu / 长按 Dance Lock（保留 31 骨骼实时手指追踪与空间 HUD 提示）、右 Action Menu 二维拖动、VRChat 与通用 PCVR 双套手势彻底分离、键鼠左右手独立抑制、`M`/`V` 麦克风相位修复与长按 PTT、鼠标抓取/使用/滚轮及 `F2` 原生鼠标直通、手柄 `LB`/`RB`/`X`/`L3` 映射与 2D 窗口软键盘焦点修复（[PCVR 完整视频指南（英文 MP4）](https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.5.1/Desk2XR-PCVR-Complete-Guide-v0.5.1-EN.mp4) · [键鼠速查图](../assets/pcvr-kbm-guide-en.png)）
- **PCVR 稳定性、性能监视器与更新日志（0.5.2）**：修复 Android XR Binder/InputEvent JNI 本地引用泄漏（隐藏所有显示器时通过预捏合 0ms 自动挂载/2.2s 保持，继续显示系统捏合光标与射线）、零分配 AES-GCM 加密、ATW/帧队列节流与 Push-Frame 边距修正、注视跟随 VR 文本 HUD、投掷惯性、VRChat 快捷键、可弹出式 AURA 性能监视器（Java Heap、FPS、热余量、PSS J/N/O 与可用内存）、Windows Defender 防火墙 COM 显式注册（ActiveStore）、虚拟麦/扬声器恢复、锁定 DLL 更新加固、幽灵窗口过滤及应用内[更新日志](https://torch-katsuragi.github.io/desk2xr/changelog/)链接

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

## 社区与反馈

- Discord（英语 / 日语）: [Oberg's Workbench](https://discord.gg/ZeGF6suAHf) — 使用感想、配置协助、问题反馈与想法交流
- GitHub Issues: [Torch-Katsuragi/desk2xr/issues](https://github.com/Torch-Katsuragi/desk2xr/issues)
- 产品主页: [sleeptree.jp/desk2xr](https://sleeptree.jp/desk2xr)

## 贡献与 AI PR 策略

- 本项目使用 AI 编程代理协助开发，欢迎经过充分测试验证的高质量 AI 辅助/编写 PR。
- 为保持代码简洁与架构一致性，合并 PR 时可能会采取部分采纳、重构或重新实现的方式。
- 详情请参阅 [CONTRIBUTING.md](../../CONTRIBUTING.md)。

## 许可证

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — 详见 [LICENSE](../../LICENSE)。
