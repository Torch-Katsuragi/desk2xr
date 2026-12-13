<details>
<summary>🌐 <b>Language / 言語 / 语言 / 언어</b> (简体中文 · English · 日本語 · 한국어 · 繁體中文 · Deutsch · Français · Español · Português · Русский)</summary>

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

一款面向 Android XR（如 XREAL AURA）**Home Space** 的低延迟多屏及多窗口 Windows PC 串流系统。

无需被锁定在封闭的 Full Space 环境中，Desk2XR 让您可以将 Windows 物理显示器、虚拟显示器以及独立应用窗口与 YouTube XR、浏览器和其他 Android XR 应用并排摆放。

<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="在 XREAL AURA Home Space 中与原生 YouTube XR 同屏运行多个 Windows 物理与虚拟显示器的 Desk2XR" width="100%">
</p>
<details>
<summary>📸 更多截图（一键扫码配对与空间显示器布局）</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="Android XR Home Space 中的扫码配对与空间显示器布局画面" width="100%">
</p>
</details>

## 核心特性

- **Home Space 多窗口共存**：将每个电脑屏幕或应用窗口作为独立空间窗口显示，不遮挡其他 Android XR 应用
- **扫码一键配对**：使用 XR 设备摄像头扫描 Windows 主机端二维码，自动配置 IP、端口、推荐编码器与一次性配对密钥
- **USB 有线与 Wi-Fi / Tailscale 无缝切换**：自动识别并在 `adb reverse` USB 有线桥接与局域网 / Tailscale 之间热切换
- **10-bit HEVC (`Main10`) 低延迟串流**：支持 NVIDIA NVENC D3D11 零拷贝编码，以及 Intel/AMD Media Foundation 硬件回退
- **虚拟显示器与窗口比例自适应**：集成 Virtual Display Driver (MttVDD)，支持在关闭物理屏幕（仅 AR 模式）下展开最多 4 块虚拟屏；支持「分辨率 × 宽高比 × 竖屏」矩阵、默认预设、DPI 缩放、切换宽高比时 Home Space 空间窗口自动变形及拖拽调整多屏拓扑
- **无弹窗「PC 键鼠 -> XR」控制与触控**：可将 PC 鼠标、实体键盘及系统输入法（通过 `WRITE_SECURE_SETTINGS` 实现无弹窗静默切换输入法）无缝转发至 XR 空间，并支持每块屏幕独立切换 10 点触控或鼠标模式与双向剪贴板同步
- **UAC 与安全桌面支持**：可选安装 `Desk2XRHostService` 系统服务，直接显示并操作 Windows 管理员权限弹窗
- **双向音频**：低延迟播放 PC 声音到 XR（带软限幅音量增益与 PC 自动静音），并将 XR 麦克风回传至 PC
- **黑白双栏 Android 风格设置与 35 种语言**：自动跟随系统语言并支持 35 种语言切换，内置本地化反馈表单

## 加入 Google Play 封闭测试

Google Play 封闭测试（`Alpha`）现已上线！加入测试即可直接通过 Play 商店安装和接收自动更新（支持 35 种语言指南）：

- 测试者招募页：https://torch-katsuragi.github.io/desk2xr/beta/

## 快速上手（5 步）

1. 从 [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) 下载 `Desk2XR-AndroidXR-v0.3.0.apk`（或加入 [Google Play Beta](https://torch-katsuragi.github.io/desk2xr/beta/)），安装到 XREAL AURA / Android XR 设备并打开。
2. 在同一 [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) 页面下载并运行 Windows 安装包 `Desk2XR-Host-Setup-v0.3.0.exe`（向导会自动配置启动项、防火墙、UAC 服务和可选 MttVDD 虚拟屏；也提供绿色版 `Desk2XRHost-Windows-x64.zip`）。
3. 启动 Desk2XR Host 后，电脑屏幕会显示配对二维码。
4. 在 XR 应用中点击 **QR 配对** 并对准电脑上的二维码扫描。
5. 连接配置自动完成后，点击任意屏幕缩略图（或 **打开全部显示器**）即可在 Home Space 中打开电脑桌面。

## 运行要求

- **Windows PC（主机端）**：Windows 10 / 11 (x64)。推荐使用 NVIDIA 显卡（NVENC 10-bit HEVC），兼容 Intel/AMD Media Foundation 硬件编码。虚拟屏可选 [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest)。
- **Android XR（客户端）**：Android 11 (API 30)+ / Android XR 设备（如 XREAL AURA）。

## 从源码构建

```powershell
# 1. 构建 Windows 主机端并运行自检
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. 构建 Android XR APK
cd android-xr
gradle assembleDebug

# 3. 打包发布产物到 dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. 运行隐私合规检查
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
