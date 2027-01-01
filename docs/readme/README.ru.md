<p align="center">
  <img src="../assets/demo.gif" alt="Демо Desk2XR v0.4.2 на XREAL AURA: единая панель задач с превью, плавающие окна Windows с изменением размера, рисование в Krita и Windows 11, macOS и Ubuntu Linux рядом" width="100%">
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

Система потоковой передачи нескольких мониторов и отдельных окон Windows, macOS и Ubuntu Linux PC с низкой задержкой в **Home Space** для устройств Android XR (например, XREAL AURA).

В отличие от приложений, запирающих пользователя в изолированном Full Space, Desk2XR позволяет размещать физические и виртуальные мониторы Windows, а также отдельные окна программ рядом с YouTube XR, браузерами и любыми другими приложениями Android XR.

<p align="center">
  <img src="../assets/fullspace-appwindows.jpg" alt="Desk2XR v0.4.2: плавающее окно Krita рядом с панелью управления, Chrome и macOS в XREAL AURA" width="100%">
</p>
<p align="center">
  <img src="../assets/homespace-multimonitor.jpg" alt="Desk2XR с несколькими мониторами Windows рядом с YouTube XR в XREAL AURA Home Space" width="100%">
</p>
<p align="center">
  <strong><a href="https://groups.google.com/g/desk2xr-testers">1. Вступить в Google-группу тестеров</a></strong> &rarr;
  <strong><a href="https://play.google.com/apps/testing/com.k_root.desk2xr">2. Установить из Google Play</a></strong> &middot;
  <strong><a href="https://github.com/Torch-Katsuragi/desk2xr/releases/latest">3. Скачать хост (Windows .exe / macOS .dmg / Ubuntu .deb)</a></strong> &middot;
  <a href="https://torch-katsuragi.github.io/desk2xr/beta/">Гайд (35 языков)</a>
</p>

<details>
<summary>Другие скриншоты (QR-сопряжение и пространственное расположение мониторов)</summary>
<br>
<p align="center">
  <img src="../assets/qr-pairing-layout.jpg" alt="QR-сопряжение и пространственное расположение мониторов в Android XR Home Space" width="100%">
</p>
</details>

## Установка и быстрый старт (3 шага)

Закрытая бета Google Play (`Alpha`) открыта **для мгновенного самостоятельного входа** — ждать ручного приглашения не нужно:

1. **Установите Desk2XR на XREAL AURA / Android XR** *(крайне рекомендуется через Google Play Store)*:
   - Сначала вступите в [**Google-группу тестеров**](https://groups.google.com/g/desk2xr-testers) под тем же Google-аккаунтом, который используется на гарнитуре.
   - Затем откройте [**страницу участия Google Play**](https://play.google.com/apps/testing/com.k_root.desk2xr) (или прямую [ссылку в Play Store](https://play.google.com/store/apps/details?id=com.k_root.desk2xr) после входа) и установите приложение из Play Store (также доступна [инструкция на 35 языках](https://torch-katsuragi.github.io/desk2xr/beta/)).
   - *(Пожалуйста, по возможности используйте Google Play выше, чтобы ваша установка зачлась в цель 12 тестеров × 14 дней! Для устройств без Play Store файл `Desk2XR-AndroidXR-v*.apk` доступен в [Releases](https://github.com/Torch-Katsuragi/desk2xr/releases/latest).)*
2. **Установите хост на ПК (Windows 10 / 11, macOS или Ubuntu 24.04+ Linux)**:
   - **Windows**: Скачайте и запустите [**`Desk2XR-Host-Setup-v*.exe`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (мастер настроит автозапуск, брандмауэр, опциональную службу UAC, MttVDD и встроенное обновление в 1 клик; также доступен портативный архив `Desk2XRHost-Windows-x64.zip`).
   - **macOS**: Скачайте [**`Desk2XRHost-macOS-*.dmg`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) и перетащите **Desk2XR Host** в «Программы» (Applications).
   - **Ubuntu / Linux**: Скачайте [**`Desk2XRHost-Linux-x64.deb`**](https://github.com/Torch-Katsuragi/desk2xr/releases/latest) (или `arm64.deb`, Ubuntu 24.04+ GNOME Wayland + PipeWire) и установите командой `sudo dpkg -i Desk2XRHost-Linux-*.deb && sudo apt-get install -f` (также доступен `.tar.gz`).
3. **Отсканируйте QR-код и откройте мониторы**:
   - Запустите **Desk2XR Host** на ПК (на экране появится QR-код), нажмите **QR Pair** в XR-приложении и наведите камеру, затем нажмите на миниатюру любого монитора для открытия в Home Space.

## Основные возможности

- **Многооконность в Home Space**: Каждый монитор или окно программы ПК открывается как независимое пространственное окно рядом с другими XR-приложениями
- **Подключение по одному QR-коду**: Отсканируйте QR-код на экране Windows-хоста камерой XR-устройства — IP, порт, рекомендуемый кодек и одноразовый ключ настроятся автоматически
- **Плавное переключение USB и Wi-Fi / Tailscale с WAN ABR**: Быстрый опрос Happy-Eyeballs и бесшовный переход между проводным мостом `adb reverse` (USB) и LAN / Tailscale, адаптивный битрейт (ABR) для Tailscale/WAN и Protocol v2 (шифрование ввода `HKDF-SHA256` и защита от повтора 1024 бита)
- **AV1 и 10-bit HEVC (`Main10`) с минимальной задержкой**: Аппаратное кодирование AV1 (8 бит), 10-bit HEVC и H.264 через NVIDIA NVENC D3D11 zero-copy или Media Foundation (Intel/AMD/Qualcomm), смена кодека и битрейта на лету, QoS в реальном времени и передача чистого чёрного в SDR для оптических прозрачных дисплеев
- **Виртуальные мониторы и автоподстройка пропорций**: Интеграция с Virtual Display Driver (MttVDD) для работы до 4 виртуальных экранов при выключенных физических мониторах (режим «Только AR», включая 4K `2160p` и ультраширокие `21:9`/`32:9`); матрица Разрешение × Соотношение сторон × Портрет, профили по умолчанию, сохранение DPI, автоматическое изменение формы пространственного окна в Home Space при смене соотношения сторон и перетаскивание раскладки мониторов
- **Режим `PC Input -> XR` без всплывающих окон, автовосстановление и Quick Deck**: Передача мыши и физической клавиатуры ПК (включая IME Windows, бесшумное переключение через `WRITE_SECURE_SETTINGS`, автовосстановление общего ввода для каждого ПК и двусторонний буфер обмена) в XR-пространство, переключение между 10-точечным мультитачем и мышью, а также опциональная панель Quick Deck (Ctrl/Shift/Alt/Win, Копировать/Вставить/Отменить/Снимок)
- **Проброс Bluetooth-геймпадов**: Передача Bluetooth-контроллеров, подключённых к XR-устройству, как нативного геймпада Xbox 360 в Windows через ViGEmBus (установка драйвера в 1 касание, виброотклик и безопасный сброс в нейтраль через 200 мс при обрыве связи)
- **Поддержка UAC и защищённого рабочего стола**: Опциональная служба `Desk2XRHostService` позволяет видеть и управлять окнами запросов прав администратора Windows
- **Двустороннее аудио без сторонних драйверов**: Передача звука ПК через Windows 11 Process Loopback без установки виртуального аудиодрайвера (с мягким лимитером и авто-отключением звука на ПК) плюс передача микрофона XR на ПК
- **Обратная трансляция `AURA View -> PC`, виртуальная камера и 3-канальный микшер**: Передавайте всё 3D-пространство или одно 2D-приложение (из стандартного окна `MediaProjection`, без режима разработчика) в отдельное GPU-окно Windows с записью MP4+AAC без перекодирования (`F9` -> `Videos\Desk2XR`), виртуальной камерой Windows 11 (`Desk2XR AURA Camera`), выделенным `Desk2XR Broadcast Mic`, выводом `Spout2` для OBS / Discord / Zoom / Chrome / YouTube Studio, 3-канальным визуальным аудиомикшером с VU-метрами (`AURA App`, включая звук других подключённых ПК/Mac без эха, `AURA Mic`, `PC Sound`) и автосинхронизацией языка интерфейса со шлемом
- **Удалённое обновление хоста для 3 ОС в 1 касание и 35 языков (`v0.4.2`)**: Обновления для Windows, macOS (локальная переподпись с сохранением прав TCC) и Ubuntu/Linux (портативная замена и Polkit-помощник `.deb`) с проверкой SHA-256 и автопереподключением прямо с экрана XR; настройки на 35 языках
- **Опциональный пространственный режим Full Space (`v0.4.2`)**: Сглаженная прозрачность при повороте головы (макс. 12,5%, задержка 1,0 с), настраиваемая панель жестов ладони, Spatial Pose v2, автовосстановление трекинга рук OpenXR, меню пресетов XR, двухуровневые пресеты, групповое перемещение 6DoF, режим следования и автопереключение вкладки по фокусу
- **Режим App Window, лаунчер 3 ОС, анти-окклюзия и IME-оверлей (`v0.4.4`)**: Единая панель для Windows, Dock macOS (композитинг всплывающих меню) и Ubuntu Linux Mutter `RecordWindow` (избранное GNOME, обрезка Wayland CSD) с дедупликацией значков, бейджами, миниатюрами `×`, вкладкой Apps по умолчанию без VDD/админа, пропорциональным ресайзом Full Space, Jump Lists, GPU-оверлеем, анти-окклюзией видео, 0 Mbps в простое, лимитом FPS, zero-copy и 1:1 обрезкой, звуком по окнам (`KDA2`, `float32` 48 кГц), уведомлениями, безопасной ASCII-клавиатурой, IME Win11, `rcWork` и надёжным восстановлением AR-Only/затемнения при переподключении или разблокировке
- **Удалённая блокировка `Lock PC`, плитка Lock/UAC и автоблокировка на 3 ОС (`v0.4.4`)**: Блокируйте Windows, macOS и Ubuntu Linux из хаба XR, автоматически открывайте экран блокировки/UAC на всех 3 ОС (с плиткой Lock/UAC, пробуждением macOS и вводом ASCII) и блокируйте ПК при обрыве связи
- **Встроенный Tailscale без VPN на 4 ОС (`v0.4.5`)**: Опциональный пользовательский Tailscale (`tsnet`, BSD-3-Clause) для хостов Windows, macOS, Ubuntu Linux и Android XR без отдельного VPN-приложения и разрешения `VpnService`; автоматически уступает системному Tailscale, бинарные файлы меньше на ~21–23%, интерфейс переведён на 35 языков ([руководство](../tailscale-remote-access.md))
- **Сохранение/восстановление по вкладкам и пропорции App Window (`v0.4.6`)**: Автоматически сохраняет и восстанавливает размер, позицию и свёрнутость окон для вкладок `Monitors`/`Apps` по уникальному ключу `HWND + PID + ProcessCreateTime` (несколько окон браузера не путаются), сворачивает лишние окна при возврате, восстанавливает 3D-позу/размер/масштаб только в Full Space (без автооткрытия в Home Space), синхронизирует staging, чинит сжатие при смене топологии и пропорционально масштабирует кадры меньше 256 px
- **Экспериментальный Full Space PCVR, стерео 3D, вкладка управления и защита от перегрева (`v0.5.0`)**: Добавлен экспериментальный оверлей SteamVR для Full Space (`driver_desk2xr.dll`) с 26-суставным трекингом рук, виртуальными контроллерами Index (автоматически уступают внешним), профилями VRChat/общий PCVR, поворотом правым стиком X, шейным шарниром в сидячем режиме и отключением звука VR-приложения при выходе; добавлены автоопределение SBS/Top-Bottom 3D, объединённая вкладка управления с общими громкостью/микрофоном (0–200%), составным выключением звука, пространственным аудио по целям, статусами блокировки/подключения, 50% белой рамкой фокуса, 35 языков для Windows-хоста и установщика, безопасное освобождение `MediaCodec` и поддержка нестандартных USB-портов (спасибо `@NV7150`)
- **PCVR Push-Frame, нативный Grab/Use/Drop, Dance Lock и видеогайд (`v0.5.1`)**: Новая вкладка настроек VR с автокалибровкой оптики и 3 режимами (Push-Frame по умолчанию, Direct 100%, Wide Fit), нативный хват 3 пальцами Grab/Use/Drop (защита от ложного хвата), левый мизинец короткое=Quick Menu / долгое=Dance Lock (живой трекинг 31 кости и пространственный HUD-тост), правое Action Menu 2D, разделение профилей VRChat/общий PCVR, раздельное подавление рук по сторонам, фикс микрофона/PTT `M`/`V`, Grab/Use/колесо мыши + `F2` и геймпад `LB`/`RB`/`X`/`L3` ([Полный видеогайд PCVR (EN, MP4)](https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.5.1/Desk2XR-PCVR-Complete-Guide-v0.5.1-EN.mp4) · [Шпаргалка KB/M](../assets/pcvr-kbm-guide-en.png))
- **Стабильность PCVR, монитор производительности и Changelog (0.5.2)**: Устранена утечка JNI Binder/InputEvent на Android XR (автоподключение по пре-пинчу 0 мс / удержание 2,2 с сохраняет курсор ОС и луч при скрытых мониторах), AES-GCM без аллокаций, улучшенный пейсинг ATW/очереди кадров и поля Push-Frame, текстовый HUD VR по взгляду, инерция броска, клавиши VRChat, всплывающий монитор производительности AURA (Heap, FPS, термозапас, PSS J/N/O, свободная ОЗУ), COM-регистрация брандмауэра Windows (ActiveStore), восстановление виртуального микрофона/динамика, защита обновления при занятых DLL, фильтр фантомных окон и ссылка в приложении на [Changelog](https://torch-katsuragi.github.io/desk2xr/changelog/)

## Пример схемы: пространственный KVM для нескольких ПК

С Desk2XR одна физическая клавиатура и мышь, подключённые только к **PC 1**, управляют **PC 1**, нативными приложениями Android XR и независимым **PC 2** (без собственных клавиатуры и мыши) рядом в Home Space — с цветными рамками для каждого ПК и общим буфером обмена (`Ctrl+V` между ПК).

<p align="center">
  <img src="../assets/multi-pc-spatial-kvm.png" alt="Схема оборудования и Home Space пространственного KVM Desk2XR для нескольких ПК" width="88%">
</p>

## Трансляция `AURA View -> PC`, виртуальная камера и 3-канальный микшер

Показывайте экран Home Space прямо на Windows 11: выберите **`Desk2XR AURA Camera`** и **`Desk2XR Broadcast Mic`** в OBS, Discord, Zoom или YouTube Studio, настройте баланс **`AURA App`**, **`AURA Mic`** и **`PC Sound`** на встроенном 3-канальном микшере с VU-метрами или запишите MP4 без потерь клавишей **`F9`**:

<p align="center">
  <img src="../assets/aura-view-stream.gif" alt="Desk2XR v0.3.22: живая трансляция AR-вида XREAL AURA на Windows 11 с 3-канальным микшером, виртуальной камерой и записью MP4" width="88%">
</p>

## Требования

- **Windows PC (Хост)**: Windows 10 / 11 (x64 / ARM64). Рекомендуется NVIDIA GPU (NVENC AV1 / 10-bit HEVC), поддерживается аппаратное кодирование Media Foundation для Intel/AMD/Qualcomm. Опциональные [Virtual Display Driver (MttVDD)](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest) и [ViGEmBus](https://github.com/nefarius/ViGEmBus/releases/latest) для геймпадов.
- **macOS (Хост)**: macOS с поддержкой ScreenCaptureKit и VideoToolbox (`Desk2XRHost-macOS-*.dmg`).
- **Ubuntu / Linux (Хост)**: Ubuntu 24.04 LTS+ с GNOME 46+ Wayland и PipeWire (x64 / ARM64). Виртуальные мониторы Mutter, H.264/HEVC (опционально VAAPI/NVENC), виртуальный микрофон, геймпад `/dev/uinput` и мост клавиатуры `evdev`/ADB (`Desk2XRHost-Linux-*.deb` / `.tar.gz`).
- **Android XR (Клиент)**: Android 11 (API 30)+ / устройство Android XR (например, XREAL AURA).

## Сборка из исходников

```powershell
# 1. Сборка и самопроверка Windows-хоста
.\host-windows\build.bat
.\host-windows\build\desk2xr-host.exe --self-test

# 2. Сборка Android XR APK
cd android-xr
.\gradlew.bat assembleDebug

# 3. Упаковка релиза в dist/
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Package-Release.ps1

# 4. Сборка, самопроверка и упаковка Linux-хоста (Ubuntu 24.04+)
./host-linux/package.sh

# 5. Сборка macOS-хоста и DMG (macOS)
cd host-macos
./build_dmg.sh

# 6. Проверка отсутствия приватных данных
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\Test-PrivacyCheck.ps1
```

## Конфиденциальность и безопасность

- Весь трафик видео, аудио, ввода и буфера обмена передаётся напрямую только между вашим собственным ПК и XR-устройством по локальной сети или USB-кабелю.
- Никакой телеметрии, облачных ретрансляторов, аналитики и регистрации аккаунтов.
- Подробности в [PRIVACY.md](../../PRIVACY.md).

## Сообщество и обратная связь

- Discord (английский / японский): [Oberg's Workbench](https://discord.gg/ZeGF6suAHf) — впечатления, помощь с настройкой, отчёты об ошибках и идеи
- GitHub Issues: [Torch-Katsuragi/desk2xr/issues](https://github.com/Torch-Katsuragi/desk2xr/issues)
- Сайт: [sleeptree.jp/desk2xr](https://sleeptree.jp/desk2xr)

## Участие в разработке и политика ИИ-PR

- Проект разрабатывается с использованием ИИ-агентов и приветствует проверенные качественные PR, созданные или дополненные с помощью ИИ.
- Присланные PR могут быть приняты частично, переработаны или переписаны перед слиянием ради сохранения простоты архитектуры.
- Подробнее в [CONTRIBUTING.md](../../CONTRIBUTING.md).

## Лицензия

GNU General Public License v3.0 or later (`GPL-3.0-or-later`) — см. [LICENSE](../../LICENSE).
