<details>
<summary>🌐 <b>Language / 言語 / 语言 / 언어</b> (Русский · English · 日本語 · 한국어 · 简体中文 · 繁體中文 · Deutsch · Français · Español · Português)</summary>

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
<details>
<summary>📸 Другие скриншоты (QR-сопряжение и пространственное расположение мониторов)</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="QR-сопряжение и пространственное расположение мониторов в Android XR Home Space" width="100%">
</p>
</details>

## Основные возможности

- **Многооконность в Home Space**: Каждый монитор или окно программы ПК открывается как независимое пространственное окно рядом с другими XR-приложениями
- **Подключение по одному QR-коду**: Отсканируйте QR-код на экране Windows-хоста камерой XR-устройства — IP, порт, рекомендуемый кодек и одноразовый ключ настроятся автоматически
- **Плавное переключение USB и Wi-Fi / Tailscale**: Автоматическое распознавание и переход без разрыва между проводным мостом `adb reverse` (USB) и LAN / Tailscale
- **10-bit HEVC (`Main10`) с минимальной задержкой**: Аппаратное кодирование NVIDIA NVENC D3D11 zero-copy с резервным переходом на Media Foundation (Intel/AMD)
- **Виртуальные мониторы и автоподстройка пропорций**: Интеграция с Virtual Display Driver (MttVDD) для работы до 4 виртуальных экранов при выключенных физических мониторах (режим «Только AR»); матрица Разрешение × Соотношение сторон × Портрет, профили по умолчанию, масштабирование DPI, автоматическое изменение формы пространственного окна в Home Space при смене соотношения сторон и перетаскивание раскладки мониторов
- **Режим `PC Input -> XR` без всплывающих окон и мультитач**: Передача мыши и физической клавиатуры ПК (включая IME Windows и бесшумное переключение клавиатуры через `WRITE_SECURE_SETTINGS`, плюс двусторонний буфер обмена) в XR-пространство или переключение каждого экрана между 10-точечным мультитачем и мышью
- **Поддержка UAC и защищённого рабочего стола**: Опциональная служба `Desk2XRHostService` позволяет видеть и управлять окнами запросов прав администратора Windows
- **Двустороннее аудио**: Воспроизведение звука ПК на гарнитуре (с мягким лимитером усиления и авто-отключением звука на ПК) и передача микрофона XR на ПК
- **Двухпанельные настройки Android и 35 языков**: Автоматический выбор языка системы, переключение между 35 языками и встроенная форма обратной связи

## Закрытое бета-тестирование Google Play

Закрытый тест в Google Play (`Alpha`) уже открыт! Подключитесь, чтобы получать автоматические обновления из Play Store (инструкция на 35 языках):

- Страница бета-теста: https://torch-katsuragi.github.io/desk2xr/beta/

## Быстрый старт (5 шагов)

1. Скачайте `Desk2XR-AndroidXR-v0.3.0.apk` со страницы [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (или присоединитесь через [Google Play Beta](https://torch-katsuragi.github.io/desk2xr/beta/)), установите на XREAL AURA и запустите.
2. На ПК Windows скачайте и запустите установщик `Desk2XR-Host-Setup-v0.3.0.exe` (мастер настроит автозапуск, брандмауэр, службу UAC и при необходимости MttVDD; также доступен портативный архив `Desk2XRHost-Windows-x64.zip`).
3. После запуска Desk2XR Host на экране ПК появится QR-код.
4. Нажмите **QR Pair** в XR-приложении и наведите камеру на QR-код.
5. Подключение настроится автоматически; нажмите на миниатюру любого монитора, чтобы открыть его в Home Space.

## Требования

- **Windows PC (Хост)**: Windows 10 / 11 (x64). Рекомендуется NVIDIA GPU (NVENC 10-bit HEVC), поддерживается аппаратное кодирование Media Foundation для Intel/AMD. Для виртуальных экранов — опциональный [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest).
- **Android XR (Клиент)**: Android 11 (API 30)+ / устройство Android XR (например, XREAL AURA).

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
