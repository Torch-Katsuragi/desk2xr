<p align="center">
  <img src="../assets/demo.gif" alt="Desk2XR demo in Android XR Home Space: multi-PC colored windows, cross-OS keyboard/mouse input, and zero-touch screenshot sync" width="100%">
</p>
<details>
<summary>Language</summary>

- [English](../../README.md)
- [日本語 (Japanese)](README.ja.md)
- [한국어 (Korean)](README.ko.md)
- [简体中文 (Simplified Chinese)](README.zh-CN.md)
- [繁體中文 (Traditional Chinese)](README.zh-TW.md)
- [Deutsch (German)](README.de.md)
- [Français (French)](README.fr.md)
- [Español (Spanish)](README.es.md)
- [Português (Portuguese)](README.pt.md)
- **Русский (Russian)** (Текущий язык)

</details>

# Desk2XR (Русский)

Система потоковой передачи нескольких мониторов и отдельных окон Windows PC с низкой задержкой в **Home Space** для устройств Android XR (например, XREAL AURA).

В отличие от приложений, запирающих пользователя в изолированном Full Space, Desk2XR позволяет размещать физические и виртуальные мониторы Windows, а также отдельные окна программ рядом с YouTube XR, браузерами и любыми другими приложениями Android XR.

<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="Desk2XR с несколькими мониторами Windows рядом с YouTube XR в XREAL AURA Home Space" width="100%">
</p>
<p align="center">
  <strong><a href="https://groups.google.com/g/desk2xr-testers">1. Вступить в Google-группу тестеров</a></strong> &rarr;
  <strong><a href="https://play.google.com/apps/testing/com.k_root.desk2xr">2. Установить из Google Play</a></strong> &middot;
  <strong><a href="https://github.com/Torch-Katsuragi/desk2xr/releases/latest">3. Скачать Windows-хост (.exe)</a></strong> &middot;
  <a href="https://torch-katsuragi.github.io/desk2xr/beta/">Гайд (35 языков)</a>
</p>

<details>
<summary>📸 Другие скриншоты (QR-сопряжение и пространственное расположение мониторов)</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="QR-сопряжение и пространственное расположение мониторов в Android XR Home Space" width="100%">
</p>
</details>

## Установка и быстрый старт (3 шага)

Закрытая бета Google Play (`Alpha`) открыта **для мгновенного самостоятельного входа** — ждать ручного приглашения не нужно:

1. **Установите Desk2XR на XREAL AURA / Android XR — или любой смартфон/планшет Android 11+** *(крайне рекомендуется через Google Play Store)*:
   - Сначала вступите в [**Google-группу тестеров**](https://groups.google.com/g/desk2xr-testers) под тем же Google-аккаунтом, который используется на устройстве.
   - Затем откройте [**страницу участия Google Play**](https://play.google.com/apps/testing/com.k_root.desk2xr) (или прямую [ссылку в Play Store](https://play.google.com/store/apps/details?id=com.k_root.desk2xr) после входа) и установите приложение (также доступна [инструкция на 35 языках](https://torch-katsuragi.github.io/desk2xr/beta/)). **Обычные смартфоны и планшеты Android 11+ тоже подходят**: Desk2XR работает на них как второй монитор Windows, а сохранение установки 14 дней помогает пройти требование Google Play для публичного релиза (12 тестеров × 14 дней).
   - *(Пожалуйста, по возможности используйте Google Play выше, чтобы ваша установка зачлась в цель 12 тестеров! Для устройств без Play Store файл `Desk2XR-AndroidXR-v0.3.6.apk` доступен в [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest).)*
2. **Установите Windows-хост на ПК Windows 10 / 11**:
   - Скачайте и запустите [**`Desk2XR-Host-Setup-v0.3.6.exe`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (мастер настроит автозапуск, брандмауэр, опциональную службу UAC, MttVDD и встроенное обновление в 1 клик; также доступен портативный архив `Desk2XRHost-Windows-x64.zip`).
3. **Отсканируйте QR-код и откройте мониторы**:
   - Запустите **Desk2XR Host** на ПК (на экране появится QR-код), нажмите **QR Pair** в XR-приложении и наведите камеру, затем нажмите на миниатюру любого монитора для открытия в Home Space.

## Основные возможности

- **Многооконность в Home Space**: Каждый монитор или окно программы ПК открывается как независимое пространственное окно рядом с другими XR-приложениями
- **Подключение по одному QR-коду**: Отсканируйте QR-код на экране Windows-хоста камерой XR-устройства — IP, порт, рекомендуемый кодек и одноразовый ключ настроятся автоматически
- **Плавное переключение USB и Wi-Fi / Tailscale**: Автоматическое распознавание и переход без разрыва между проводным мостом `adb reverse` (USB) и LAN / Tailscale
- **10-bit HEVC (`Main10`) с минимальной задержкой**: Аппаратное кодирование NVIDIA NVENC D3D11 zero-copy с резервным переходом на Media Foundation (Intel/AMD) и оптимизацией QoS в реальном времени
- **Виртуальные мониторы и автоподстройка пропорций**: Интеграция с Virtual Display Driver (MttVDD) для работы до 4 виртуальных экранов при выключенных физических мониторах (режим «Только AR»); матрица Разрешение × Соотношение сторон × Портрет, профили по умолчанию, масштабирование DPI, автоматическое изменение формы пространственного окна в Home Space при смене соотношения сторон и перетаскивание раскладки мониторов
- **Режим `PC Input -> XR` без всплывающих окон и мультитач**: Передача мыши и физической клавиатуры ПК (включая IME Windows и бесшумное переключение клавиатуры через `WRITE_SECURE_SETTINGS`, плюс двусторонний буфер обмена) в XR-пространство или переключение каждого экрана между 10-точечным мультитачем и мышью
- **Поддержка UAC и защищённого рабочего стола**: Опциональная служба `Desk2XRHostService` позволяет видеть и управлять окнами запросов прав администратора Windows
- **Двустороннее аудио без сторонних драйверов**: Передача звука ПК через Windows 11 Process Loopback без установки виртуального аудиодрайвера (с мягким лимитером и авто-отключением звука на ПК) плюс передача микрофона XR на ПК
- **Удалённое обновление хоста в 1 касание и 35 языков**: Проверка обновлений Windows-хоста прямо с главного экрана XR с проверкой SHA-256 и автопереподключением; двухпанельные настройки на 35 языках и форма обратной связи

## Пример схемы: пространственный KVM для нескольких ПК

С Desk2XR одна физическая клавиатура и мышь, подключённые только к **PC 1**, управляют **PC 1**, нативными приложениями Android XR и независимым **PC 2** (без собственных клавиатуры и мыши) рядом в Home Space — с цветными рамками для каждого ПК и общим буфером обмена (`Ctrl+V` между ПК).

<p align="center">
  <img src="../assets/multi-pc-spatial-kvm.png" alt="Схема оборудования и Home Space пространственного KVM Desk2XR для нескольких ПК" width="88%">
</p>

## Требования

- **Windows PC (Хост)**: Windows 10 / 11 (x64). Рекомендуется NVIDIA GPU (NVENC 10-bit HEVC), поддерживается аппаратное кодирование Media Foundation для Intel/AMD. Для виртуальных экранов — опциональный [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest).
- **Android XR / Android (Клиент)**: Android 11 (API 30)+ — устройства Android XR (например, XREAL AURA), а также обычные смартфоны и планшеты Android (второй экран Windows).

## Сборка из исходников

```powershell
# 1. Сборка и самопроверка Windows-хоста
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Сборка Android XR APK
cd android-xr
gradle assembleDebug

# 3. Упаковка релиза в dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. Проверка отсутствия приватных данных
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## Конфиденциальность и безопасность

- Весь трафик видео, аудио, ввода и буфера обмена передаётся напрямую только между вашим собственным ПК и XR-устройством по локальной сети или USB-кабелю.
- Никакой телеметрии, облачных ретрансляторов, аналитики и регистрации аккаунтов.
- Подробности в [PRIVACY.md](../../PRIVACY.md).

## Участие в разработке и политика ИИ-PR

- Проект разрабатывается с использованием ИИ-агентов и приветствует проверенные качественные PR, созданные или дополненные с помощью ИИ.
- Присланные PR могут быть приняты частично, переработаны или переписаны перед слиянием ради сохранения простоты архитектуры.
- Подробнее в [CONTRIBUTING.md](../../CONTRIBUTING.md).

## Лицензия

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — см. [LICENSE](../../LICENSE).
