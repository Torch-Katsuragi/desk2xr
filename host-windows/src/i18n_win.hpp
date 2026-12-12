#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <gdiplus.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace kokage {

struct HostLangOption {
    const char* code;
    const wchar_t* autonym;
};

inline const std::vector<HostLangOption>& supported_host_languages() {
    static const std::vector<HostLangOption> kLangs = {
        {"ja", L"\u65E5\u672C\u8A9E"},
        {"en", L"English"},
        {"zh-CN", L"\u7B80\u4F53\u4E2D\u6587"},
        {"zh-TW", L"\u7E41\u9AD4\u4E2D\u6587"},
        {"ko", L"\uD55C\uAD6D\uC5B4"},
        {"de", L"Deutsch"},
        {"fr", L"Fran\u00E7ais"},
        {"es", L"Espa\u00F1ol"},
        {"it", L"Italiano"},
        {"pt", L"Portugu\u00EAs"},
        {"nl", L"Nederlands"},
        {"ru", L"\u0420\u0443\u0441\u0441\u043A\u0438\u0439"},
        {"uk", L"\u0423\u043A\u0440\u0430\u0457\u043D\u0441\u044C\u043A\u0430"},
        {"pl", L"Polski"},
        {"cs", L"\u010Ce\u0161tina"},
        {"sk", L"Sloven\u010Dina"},
        {"hu", L"Magyar"},
        {"ro", L"Rom\u00E2n\u0103"},
        {"bg", L"\u0411\u044A\u043B\u0433\u0430\u0440\u0441\u043A\u0438"},
        {"hr", L"Hrvatski"},
        {"sl", L"Sloven\u0161\u010Dina"},
        {"el", L"\u0395\u03BB\u03BB\u03B7\u03BD\u03B9\u03BA\u03AC"},
        {"sv", L"Svenska"},
        {"da", L"Dansk"},
        {"fi", L"Suomi"},
        {"nb", L"Norsk bokm\u00E5l"},
        {"et", L"Eesti"},
        {"lt", L"Lietuvi\u0173"},
        {"lv", L"Latvie\u0161u"},
        {"tr", L"T\u00FCrk\u00E7e"},
        {"ar", L"\u0627\u0644\u0639\u0631\u0628\u064A\u0629"},
        {"hi", L"\u0939\u093F\u0928\u094D\u0926\u0940"},
        {"th", L"\u0E44\u0E17\u0E22"},
        {"vi", L"Ti\u1EBFng Vi\u1EC7t"},
        {"id", L"Bahasa Indonesia"},
    };
    return kLangs;
}

struct HostStrings {
    const wchar_t* errGetInstallDir;
    const wchar_t* errCopyExe;
    const wchar_t* installComplete;

    const wchar_t* trayOpen;
    const wchar_t* trayRegenQr;
    const wchar_t* trayAutostart;
    const wchar_t* trayRestoreMon;
    const wchar_t* trayLanguage;
    const wchar_t* trayExit;
    const wchar_t* langAutoPrefix;

    const wchar_t* btnAddDevice;
    const wchar_t* btnRegenQr;
    const wchar_t* btnQrDim;
    const wchar_t* btnQrExtraDim;
    const wchar_t* btnQrStd;
    const wchar_t* btnInstall;
    const wchar_t* btnAutostart;
    const wchar_t* btnAutostartOn;
    const wchar_t* btnAutostartOff;
    const wchar_t* btnVddInstalled;
    const wchar_t* btnVddInstall;
    const wchar_t* btnHideTray;
    const wchar_t* btnExit;

    const wchar_t* statusStreamingPrefix;
    const wchar_t* statusStreamingSuffix;
    const wchar_t* statusPairedDevicePrefix;
    const wchar_t* statusPairedIdle;
    const wchar_t* statusWaitingFirstPair;

    const wchar_t* qrScanGuide;
    const wchar_t* pairedStreamingHead;
    const wchar_t* pairedReadyHead;
    const wchar_t* pairedDefaultDevice;
    const wchar_t* pairedDevicePrefix;
    const wchar_t* pairedNextSteps;

    const wchar_t* ipNone;
    const wchar_t* ipMorePrefix;
    const wchar_t* ipMoreSuffix;
    const wchar_t* lblPcName;
    const wchar_t* lblManualPin;
    const wchar_t* lblVdd;
    const wchar_t* vddInstalledShort;
    const wchar_t* vddOptionalShort;

    const wchar_t* toastQrIssued;
    const wchar_t* toastAutostartOn;
    const wchar_t* toastAutostartOff;
    const wchar_t* toastVddAlready;
    const wchar_t* toastVddScriptStarted;
    const wchar_t* toastVddWebOpened;
    const wchar_t* toastPairedSuccess;
};

inline const HostStrings& host_strings_ja() {
    static const HostStrings s = {
        L"インストール先フォルダを取得できませんでした。",
        L"実行ファイルのコピーに失敗しました（既に別プロセスが起動中の可能性があります）。",
        L"PCへのインストールと自動起動の登録が完了しました。",
        L"ペアリングQR・状態を開く",
        L"QRコードを再発行",
        L"Windows起動時に自動起動",
        L"物理モニターを復元",
        L"言語 / Language",
        L"ホストを終了",
        L"自動 (OS設定): ",
        L"別端末を追加",
        L"QR再発行",
        L"QR輝度: 暗め",
        L"QR輝度: 極暗",
        L"QR輝度: 標準",
        L"インストール",
        L"自動起動",
        L"自動起動: ON",
        L"自動起動: OFF",
        L"VDD: 導入済",
        L"VDDを導入",
        L"トレイに隠す",
        L"終了",
        L"配信中 (",
        L" ストリーム)",
        L"ペアリング完了: ",
        L"ペアリング済・接続待機中",
        L"初回ペアリング待機中",
        L"XREAL AURA の Kokage Desk アプリで「QRペアリング」を押して\nこの QR コードを読み取ると自動で接続します。",
        L"XREAL AURA へ画面を配信中",
        L"ペアリング完了・接続準備OK",
        L"ペアリング済みの XR 端末",
        L"接続端末: ",
        L"1. XREAL AURA 側のモニター画面をタップすると空間にウィンドウが開きます\n"
        L"2. このウィンドウは「トレイに隠す」または右上の × で閉じても\n"
        L"   バックグラウンドで動き続けます\n"
        L"3. 別の端末を追加したいときは下の「別端末を追加」を押してください",
        L"(なし)",
        L" 他",
        L"件",
        L"PC名: ",
        L"手動PIN: ",
        L"仮想画面(VDD): ",
        L"導入済",
        L"未導入 (任意)",
        L"ペアリング用QRコードを発行しました。",
        L"Windows起動時の自動起動を ON にしました。",
        L"自動起動を OFF にしました。",
        L"仮想画面ドライバ (MttVDD) は既に導入済みです。",
        L"仮想画面ドライバの導入スクリプトを起動しました。",
        L"ブラウザで仮想画面ドライバの配布ページを開きました。",
        L"AURAとのペアリングが完了しました！",
    };
    return s;
}

inline const HostStrings& host_strings_en() {
    static const HostStrings s = {
        L"Could not locate LocalAppData install folder.",
        L"Failed to copy executable (another instance may be running).",
        L"Installed to PC and enabled auto-start.",
        L"Open Pairing QR & Status",
        L"Regenerate QR Code",
        L"Start automatically with Windows",
        L"Restore Physical Monitors",
        L"Language",
        L"Exit Host",
        L"Auto (OS): ",
        L"Add Device",
        L"New QR",
        L"QR: Dim",
        L"QR: Darker",
        L"QR: Bright",
        L"Install",
        L"Auto-Start",
        L"Auto-Start: ON",
        L"Auto-Start: OFF",
        L"VDD: Ready",
        L"Install VDD",
        L"Hide to Tray",
        L"Exit",
        L"Streaming (",
        L" active)",
        L"Paired: ",
        L"Paired • Ready for connection",
        L"Waiting for first pairing",
        L"Tap \"QR Pair\" in Kokage Desk on XREAL AURA and scan\nthis QR code to connect automatically.",
        L"Streaming to XREAL AURA",
        L"Paired & Ready",
        L"Paired XR Device",
        L"Device: ",
        L"1. Tap any monitor thumbnail on XREAL AURA to open it in space\n"
        L"2. You can hide this window to the tray or close it with X;\n"
        L"   the host keeps running in the background\n"
        L"3. Click \"Add Device\" below to pair another headset",
        L"(none)",
        L" +",
        L" more",
        L"PC: ",
        L"Manual PIN: ",
        L"Virtual Display (VDD): ",
        L"Installed",
        L"Not installed (optional)",
        L"Generated a new pairing QR code.",
        L"Auto-start with Windows enabled.",
        L"Auto-start with Windows disabled.",
        L"Virtual Display Driver (MttVDD) is already installed.",
        L"Launched Virtual Display Driver installer script.",
        L"Opened Virtual Display Driver download page in browser.",
        L"Successfully paired with AURA!",
    };
    return s;
}

inline std::string detect_windows_ui_lang() {
    wchar_t buf[LOCALE_NAME_MAX_LENGTH]{};
    if (GetUserDefaultLocaleName(buf, LOCALE_NAME_MAX_LENGTH) <= 0) {
        return "en";
    }
    std::string tag;
    for (int i = 0; buf[i] != L'\0'; ++i) {
        wchar_t wc = buf[i];
        tag.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(wc))));
    }
    if (tag.rfind("zh", 0) == 0) {
        if (tag.find("hant") != std::string::npos || tag.find("-tw") != std::string::npos ||
            tag.find("-hk") != std::string::npos || tag.find("-mo") != std::string::npos) {
            return "zh-TW";
        }
        return "zh-CN";
    }
    std::string primary = tag;
    size_t dash = primary.find('-');
    if (dash != std::string::npos) primary.resize(dash);
    if (primary == "in" || primary == "id") return "id";
    if (primary == "nb" || primary == "nn" || primary == "no") return "nb";
    for (const auto& opt : supported_host_languages()) {
        if (primary == opt.code) return opt.code;
    }
    return "en";
}

inline bool is_supported_host_lang(const std::string& code) {
    for (const auto& opt : supported_host_languages()) {
        if (code == opt.code) return true;
    }
    return false;
}

inline std::string resolve_host_lang(const std::string& pref) {
    if (pref.empty() || pref == "auto" || !is_supported_host_lang(pref)) {
        return detect_windows_ui_lang();
    }
    return pref;
}

inline const wchar_t* host_lang_autonym(const std::string& code) {
    for (const auto& opt : supported_host_languages()) {
        if (code == opt.code) return opt.autonym;
    }
    return L"English";
}

inline const wchar_t* pick_host_font_family(const std::string& resolvedLang) {
    auto avail = [](const wchar_t* name) -> bool {
        Gdiplus::FontFamily ff(name);
        return ff.IsAvailable();
    };
    if (resolvedLang == "ja") {
        if (avail(L"Yu Gothic UI")) return L"Yu Gothic UI";
        if (avail(L"Meiryo UI")) return L"Meiryo UI";
    } else if (resolvedLang == "zh-CN") {
        if (avail(L"Microsoft YaHei UI")) return L"Microsoft YaHei UI";
        if (avail(L"Microsoft YaHei")) return L"Microsoft YaHei";
    } else if (resolvedLang == "zh-TW") {
        if (avail(L"Microsoft JhengHei UI")) return L"Microsoft JhengHei UI";
        if (avail(L"Microsoft JhengHei")) return L"Microsoft JhengHei";
    } else if (resolvedLang == "ko") {
        if (avail(L"Malgun Gothic")) return L"Malgun Gothic";
    } else if (resolvedLang == "th") {
        if (avail(L"Leelawadee UI")) return L"Leelawadee UI";
        if (avail(L"Tahoma")) return L"Tahoma";
    } else if (resolvedLang == "hi") {
        if (avail(L"Nirmala UI")) return L"Nirmala UI";
    }
    return L"Segoe UI";
}

inline const HostStrings& get_host_strings(const std::string& resolvedLang) {
    if (resolvedLang == "ja") return host_strings_ja();
    if (resolvedLang == "en") return host_strings_en();
    if (resolvedLang == "zh-CN") {
        static const HostStrings s = {
            L"无法获取安装目录。", L"复制可执行文件失败（可能已有进程正在运行）。", L"已安装到电脑并开启开机自启。",
            L"打开配对二维码与状态", L"重新生成二维码", L"随 Windows 开机自启", L"恢复物理显示器", L"语言 / Language", L"退出主机", L"自动 (系统): ",
            L"添加设备", L"重发QR", L"QR亮度: 暗", L"QR亮度: 极暗", L"QR亮度: 标准", L"安装", L"开机自启", L"自启: 开", L"自启: 关",
            L"VDD: 已安装", L"安装 VDD", L"隐藏到托盘", L"退出",
            L"串流中 (", L" 个流)", L"配对完成: ", L"已配对 • 等待连接", L"等待首次配对",
            L"在 XREAL AURA 的 Kokage Desk 应用中点击「扫码配对」\n扫描此二维码即可自动连接。",
            L"正在向 XREAL AURA 推流", L"配对完成 • 准备就绪", L"已配对 XR 设备", L"设备: ",
            L"1. 在 XREAL AURA 端点击显示器缩略图即可在空间中打开窗口\n"
            L"2. 点击「隐藏到托盘」或右上角 × 后仍会在后台持续运行\n"
            L"3. 如需添加其他头显设备，请点击下方的「添加设备」",
            L"(无)", L" 等", L"项", L"电脑名: ", L"手动PIN: ", L"虚拟屏(VDD): ", L"已安装", L"未安装 (可选)",
            L"已生成新的配对二维码。", L"已开启开机自启。", L"已关闭开机自启。",
            L"虚拟显示器驱动 (MttVDD) 已安装。", L"已启动虚拟显示器驱动安装脚本。", L"已在浏览器打开虚拟显示器驱动下载页。", L"已成功与 AURA 配对！"
        };
        return s;
    }
    if (resolvedLang == "zh-TW") {
        static const HostStrings s = {
            L"無法取得安裝資料夾。", L"複製執行檔失敗（可能已有其他程序執行中）。", L"已安裝至電腦並啟用開機自動啟動。",
            L"開啟配對 QR Code 與狀態", L"重新產生 QR Code", L"隨 Windows 開機自動啟動", L"還原實體顯示器", L"語言 / Language", L"結束主機", L"自動 (系統): ",
            L"新增裝置", L"重發QR", L"QR亮度: 暗", L"QR亮度: 極暗", L"QR亮度: 標準", L"安裝", L"自動啟動", L"自動啟動: 開", L"自動啟動: 關",
            L"VDD: 已安裝", L"安裝 VDD", L"隱藏至系統匣", L"結束",
            L"串流中 (", L" 個串流)", L"配對完成: ", L"已配對 • 等待連線", L"等待首次配對",
            L"在 XREAL AURA 的 Kokage Desk 應用程式中點擊「QR配對」\n掃描此 QR Code 即可自動連線。",
            L"正在向 XREAL AURA 串流畫面", L"配對完成 • 準備就緒", L"已配對 XR 裝置", L"裝置: ",
            L"1. 在 XREAL AURA 端點擊顯示器縮圖即可在空間中開啟視窗\n"
            L"2. 點擊「隱藏至系統匣」或右上角 × 後仍會在背景持續運作\n"
            L"3. 若要新增其他頭戴裝置，請點擊下方的「新增裝置」",
            L"(無)", L" 等", L"項", L"電腦名稱: ", L"手動PIN: ", L"虛擬螢幕(VDD): ", L"已安裝", L"未安裝 (選用)",
            L"已產生新的配對 QR Code。", L"已開啟開機自動啟動。", L"已關閉開機自動啟動。",
            L"虛擬顯示器驅動 (MttVDD) 已安裝。", L"已啟動虛擬顯示器驅動安裝腳本。", L"已在瀏覽器開啟虛擬顯示器驅動下載頁。", L"已成功與 AURA 配對！"
        };
        return s;
    }
    if (resolvedLang == "ko") {
        static const HostStrings s = {
            L"설치 폴더를 가져올 수 없습니다.", L"실행 파일 복사에 실패했습니다 (다른 프로세스가 실행 중일 수 있음).", L"PC 설치 및 자동 시작 등록이 완료되었습니다.",
            L"페어링 QR 및 상태 열기", L"QR 코드 재발급", L"Windows 시작 시 자동 실행", L"물리 모니터 복원", L"언어 / Language", L"호스트 종료", L"자동 (OS): ",
            L"기기 추가", L"QR 재발급", L"QR 밝기: 어둡게", L"QR 밝기: 매우 어둡게", L"QR 밝기: 표준", L"설치", L"자동 실행", L"자동 실행: 켜짐", L"자동 실행: 꺼짐",
            L"VDD: 설치됨", L"VDD 설치", L"트레이로 숨기기", L"종료",
            L"스트리밍 중 (", L"개 스트림)", L"페어링 완료: ", L"페어링됨 • 연결 대기 중", L"첫 페어링 대기 중",
            L"XREAL AURA의 Kokage Desk 앱에서 'QR 페어링'을 눌러\n이 QR 코드를 스캔하면 자동으로 연결됩니다.",
            L"XREAL AURA로 화면 스트리밍 중", L"페어링 완료 • 연결 준비 완료", L"페어링된 XR 기기", L"기기: ",
            L"1. XREAL AURA에서 모니터 썸네일을 탭하면 공간에 창이 열립니다\n"
            L"2. '트레이로 숨기기' 또는 오른쪽 위 ×로 닫아도 백그라운드에서 계속 실행됩니다\n"
            L"3. 다른 기기를 추가하려면 아래 '기기 추가'를 누르세요",
            L"(없음)", L" 외 ", L"건", L"PC 이름: ", L"수동 PIN: ", L"가상 화면(VDD): ", L"설치됨", L"미설치 (선택)",
            L"페어링용 QR 코드를 발급했습니다.", L"Windows 시작 시 자동 실행을 켰습니다.", L"자동 실행을 껐습니다.",
            L"가상 디스플레이 드라이버(MttVDD)가 이미 설치되어 있습니다.", L"가상 디스플레이 드라이버 설치 스크립트를 실행했습니다.", L"브라우저에서 가상 디스플레이 드라이버 다운로드 페이지를 열었습니다.", L"AURA와의 페어링이 완료되었습니다!"
        };
        return s;
    }
    if (resolvedLang == "de") {
        static const HostStrings s = {
            L"Installationsordner konnte nicht ermittelt werden.", L"Kopieren der EXE fehlgeschlagen.", L"Installation und Autostart eingerichtet.",
            L"QR & Status öffnen", L"QR neu erzeugen", L"Mit Windows starten", L"Physische Monitore herstellen", L"Sprache", L"Beenden", L"Auto (OS): ",
            L"Gerät hinzufügen", L"Neuer QR", L"QR: Dunkel", L"QR: Sehr dunkel", L"QR: Hell", L"Installieren", L"Autostart", L"Autostart: AN", L"Autostart: AUS",
            L"VDD: Bereit", L"VDD install.", L"In Tray", L"Beenden",
            L"Streaming (", L" aktiv)", L"Gekoppelt: ", L"Gekoppelt • Bereit", L"Warte auf Kopplung",
            L"Tippen Sie in Kokage Desk auf XREAL AURA auf „QR-Kopplung“\nund scannen Sie diesen QR-Code.",
            L"Streaming zu XREAL AURA", L"Gekoppelt & Bereit", L"Gekoppeltes XR-Gerät", L"Gerät: ",
            L"1. Monitor-Vorschau auf XREAL AURA antippen, um sie zu öffnen\n"
            L"2. Fenster lässt sich in den Tray minimieren; Host läuft weiter\n"
            L"3. „Gerät hinzufügen“ für weitere Headsets",
            L"(keine)", L" +", L" weitere", L"PC: ", L"PIN: ", L"VDD: ", L"Installiert", L"Optional",
            L"Neuer QR-Code erzeugt.", L"Autostart aktiviert.", L"Autostart deaktiviert.",
            L"MttVDD ist bereits installiert.", L"VDD-Installationsskript gestartet.", L"VDD-Downloadseite geöffnet.", L"Erfolgreich mit AURA gekoppelt!"
        };
        return s;
    }
    if (resolvedLang == "fr") {
        static const HostStrings s = {
            L"Dossier d'installation introuvable.", L"Échec de copie de l'exécutable.", L"Installé avec démarrage automatique.",
            L"Ouvrir QR et état", L"Nouveau QR", L"Démarrer avec Windows", L"Restaurer écrans physiques", L"Langue", L"Quitter", L"Auto (OS): ",
            L"Ajouter appareil", L"Nouveau QR", L"QR: Sombre", L"QR: Très sombre", L"QR: Clair", L"Installer", L"Dém. auto", L"Dém. auto: ON", L"Dém. auto: OFF",
            L"VDD: Prêt", L"Installer VDD", L"Réduire", L"Quitter",
            L"Diffusion (", L" actif)", L"Jumelé: ", L"Jumelé • Prêt", L"En attente de jumelage",
            L"Appuyez sur « Jumelage QR » dans Kokage Desk sur XREAL AURA\net scannez ce code QR.",
            L"Diffusion vers XREAL AURA", L"Jumelé et prêt", L"Appareil XR jumelé", L"Appareil: ",
            L"1. Touchez un écran sur XREAL AURA pour l'ouvrir dans l'espace\n"
            L"2. Fermer ou réduire garde l'hôte actif en arrière-plan\n"
            L"3. Cliquez sur « Ajouter appareil » pour un autre casque",
            L"(aucun)", L" +", L" autres", L"PC: ", L"PIN: ", L"VDD: ", L"Installé", L"Optionnel",
            L"Nouveau QR code généré.", L"Démarrage auto activé.", L"Démarrage auto désactivé.",
            L"MttVDD est déjà installé.", L"Script d'installation VDD lancé.", L"Page VDD ouverte.", L"Jumelage avec AURA réussi !"
        };
        return s;
    }
    if (resolvedLang == "es") {
        static const HostStrings s = {
            L"No se encontró la carpeta de instalación.", L"Error al copiar el ejecutable.", L"Instalado con inicio automático.",
            L"Abrir QR y estado", L"Regenerar QR", L"Iniciar con Windows", L"Restaurar monitores físicos", L"Idioma", L"Salir", L"Auto (OS): ",
            L"Añadir equipo", L"Nuevo QR", L"QR: Tenue", L"QR: Muy tenue", L"QR: Claro", L"Instalar", L"Auto-inicio", L"Auto-inicio: ON", L"Auto-inicio: OFF",
            L"VDD: Listo", L"Instalar VDD", L"Ocultar", L"Salir",
            L"Transmitiendo (", L" activos)", L"Vinculado: ", L"Vinculado • Listo", L"Esperando vinculación",
            L"Pulsa «Vincular QR» en Kokage Desk en XREAL AURA y escanea\neste código QR para conectar.",
            L"Transmitiendo a XREAL AURA", L"Vinculado y listo", L"Dispositivo XR", L"Equipo: ",
            L"1. Toca un monitor en XREAL AURA para abrirlo en el espacio\n"
            L"2. Ocultar o cerrar la ventana mantiene el host en segundo plano\n"
            L"3. Pulsa «Añadir equipo» para vincular otro visor",
            L"(ninguno)", L" +", L" más", L"PC: ", L"PIN: ", L"VDD: ", L"Instalado", L"Opcional",
            L"Nuevo código QR generado.", L"Inicio automático activado.", L"Inicio automático desactivado.",
            L"MttVDD ya está instalado.", L"Script de instalación VDD iniciado.", L"Página de descarga VDD abierta.", L"¡Vinculado con AURA!"
        };
        return s;
    }
    if (resolvedLang == "it") {
        static const HostStrings s = {
            L"Cartella di installazione non trovata.", L"Copia eseguibile non riuscita.", L"Installato con avvio automatico.",
            L"Apri QR e stato", L"Rigenera QR", L"Avvia con Windows", L"Ripristina monitor fisici", L"Lingua", L"Esci", L"Auto (OS): ",
            L"Aggiungi disp.", L"Nuovo QR", L"QR: Scuro", L"QR: Molto scuro", L"QR: Chiaro", L"Installa", L"Avvio auto", L"Avvio auto: ON", L"Avvio auto: OFF",
            L"VDD: Pronto", L"Installa VDD", L"Nascondi", L"Esci",
            L"Streaming (", L" attivi)", L"Abbinato: ", L"Abbinato • Pronto", L"In attesa di abbinamento",
            L"Tocca «Abbina QR» in Kokage Desk su XREAL AURA e inquadra\nquesto codice QR per connetterti.",
            L"Streaming verso XREAL AURA", L"Abbinato e pronto", L"Dispositivo XR", L"Dispositivo: ",
            L"1. Tocca un monitor su XREAL AURA per aprirlo nello spazio\n"
            L"2. Chiudendo nella tray il servizio resta attivo in background\n"
            L"3. Premi «Aggiungi disp.» per abbinare un altro visore",
            L"(nessuno)", L" +", L" altri", L"PC: ", L"PIN: ", L"VDD: ", L"Installato", L"Opzionale",
            L"Nuovo codice QR generato.", L"Avvio automatico attivato.", L"Avvio automatico disattivato.",
            L"MttVDD è già installato.", L"Script di installazione VDD avviato.", L"Pagina VDD aperta.", L"Abbinamento con AURA completato!"
        };
        return s;
    }
    if (resolvedLang == "pt") {
        static const HostStrings s = {
            L"Pasta de instalação não encontrada.", L"Falha ao copiar o executável.", L"Instalado com inicialização automática.",
            L"Abrir QR e status", L"Gerar novo QR", L"Iniciar com o Windows", L"Restaurar monitores físicos", L"Idioma", L"Sair", L"Auto (OS): ",
            L"Add dispositivo", L"Novo QR", L"QR: Escuro", L"QR: Bem escuro", L"QR: Claro", L"Instalar", L"Auto-início", L"Auto-início: ON", L"Auto-início: OFF",
            L"VDD: Pronto", L"Instalar VDD", L"Ocultar", L"Sair",
            L"Transmitindo (", L" ativos)", L"Pareado: ", L"Pareado • Pronto", L"Aguardando pareamento",
            L"Toque em «Parear QR» no Kokage Desk no XREAL AURA e leia\neste QR code para conectar.",
            L"Transmitindo para XREAL AURA", L"Pareado e pronto", L"Dispositivo XR", L"Dispositivo: ",
            L"1. Toque em um monitor no XREAL AURA para abri-lo no espaço\n"
            L"2. Ocultar na bandeja mantém o host ativo em segundo plano\n"
            L"3. Clique em «Add dispositivo» para outro visor",
            L"(nenhum)", L" +", L" mais", L"PC: ", L"PIN: ", L"VDD: ", L"Instalado", L"Opcional",
            L"Novo QR code gerado.", L"Inicialização automática ativada.", L"Inicialização automática desativada.",
            L"MttVDD já está instalado.", L"Script de instalação VDD iniciado.", L"Página de download VDD aberta.", L"Pareado com AURA com sucesso!"
        };
        return s;
    }
    if (resolvedLang == "ru") {
        static const HostStrings s = {
            L"Не удалось найти папку установки.", L"Ошибка копирования файла.", L"Установлено с автозапуском.",
            L"Открыть QR и статус", L"Обновить QR", L"Запускать с Windows", L"Восстановить мониторы", L"Язык", L"Выход", L"Авто (ОС): ",
            L"Доб. устройство", L"Новый QR", L"QR: Темнее", L"QR: Оч. тёмн.", L"QR: Яркий", L"Установить", L"Автозапуск", L"Автозапуск: ВКЛ", L"Автозапуск: ВЫКЛ",
            L"VDD: Готов", L"Уст. VDD", L"В трей", L"Выход",
            L"Трансляция (", L" актив.)", L"Подключено: ", L"Связано • Готово", L"Ожидание связывания",
            L"Нажмите «QR-пара» в Kokage Desk на XREAL AURA и отсканируйте\nэтот QR-код для подключения.",
            L"Трансляция на XREAL AURA", L"Связано и готово", L"Устройство XR", L"Устройство: ",
            L"1. Нажмите на экран в XREAL AURA, чтобы открыть его в пространстве\n"
            L"2. Сворачивание в трей сохраняет работу хоста в фоне\n"
            L"3. Нажмите «Доб. устройство» для нового шлема",
            L"(нет)", L" +", L" ещё", L"ПК: ", L"PIN: ", L"VDD: ", L"Установлен", L"Опционально",
            L"Новый QR-код создан.", L"Автозапуск включён.", L"Автозапуск выключен.",
            L"MttVDD уже установлен.", L"Запущен скрипт установки VDD.", L"Открыта страница загрузки VDD.", L"Связывание с AURA завершено!"
        };
        return s;
    }
    if (resolvedLang == "th") {
        static const HostStrings s = {
            L"ไม่พบโฟลเดอร์ติดตั้ง", L"คัดลอกไฟล์ไม่สำเร็จ", L"ติดตั้งและเปิดเริ่มอัตโนมัติแล้ว",
            L"เปิด QR และสถานะ", L"สร้าง QR ใหม่", L"เริ่มพร้อม Windows", L"กู้คืนจอจริง", L"ภาษา", L"ออก", L"อัตโนมัติ (OS): ",
            L"เพิ่มอุปกรณ์", L"QR ใหม่", L"QR: มืด", L"QR: มืดมาก", L"QR: สว่าง", L"ติดตั้ง", L"เริ่มอัตโนมัติ", L"อัตโนมัติ: เปิด", L"อัตโนมัติ: ปิด",
            L"VDD: พร้อม", L"ติดตั้ง VDD", L"ซ่อน", L"ออก",
            L"กำลังสตรีม (", L" สตรีม)", L"จับคู่แล้ว: ", L"จับคู่แล้ว • พร้อมเชื่อมต่อ", L"รอการจับคู่ครั้งแรก",
            L"แตะ \"จับคู่ QR\" ในแอป Kokage Desk บน XREAL AURA\nแล้วสแกนรหัส QR นี้เพื่อเชื่อมต่ออัตโนมัติ",
            L"กำลังสตรีมไปยัง XREAL AURA", L"จับคู่แล้ว • พร้อมใช้งาน", L"อุปกรณ์ XR", L"อุปกรณ์: ",
            L"1. แตะหน้าจอบน XREAL AURA เพื่อเปิดหน้าต่างในพื้นที่\n"
            L"2. ซ่อนหน้าต่างนี้ไว้ที่ถาดระบบได้ โฮสต์จะทำงานต่อเบื้องหลัง\n"
            L"3. กด \"เพิ่มอุปกรณ์\" ด้านล่างเพื่อเพิ่มอุปกรณ์อื่น",
            L"(ไม่มี)", L" +", L" อื่นๆ", L"PC: ", L"PIN: ", L"VDD: ", L"ติดตั้งแล้ว", L"ไม่บังคับ",
            L"สร้าง QR ใหม่แล้ว", L"เปิดเริ่มอัตโนมัติแล้ว", L"ปิดเริ่มอัตโนมัติแล้ว",
            L"ติดตั้ง MttVDD แล้ว", L"เปิดสคริปต์ติดตั้ง VDD แล้ว", L"เปิดหน้าดาวน์โหลด VDD แล้ว", L"จับคู่กับ AURA สำเร็จ!"
        };
        return s;
    }
    if (resolvedLang == "vi") {
        static const HostStrings s = {
            L"Không tìm thấy thư mục cài đặt.", L"Sao chép tệp thất bại.", L"Đã cài đặt và bật tự khởi động.",
            L"Mở mã QR & Trạng thái", L"Tạo lại mã QR", L"Chạy cùng Windows", L"Khôi phục màn hình thật", L"Ngôn ngữ", L"Thoát", L"Tự động (OS): ",
            L"Thêm thiết bị", L"QR mới", L"QR: Tối", L"QR: Rất tối", L"QR: Sáng", L"Cài đặt", L"Tự chạy", L"Tự chạy: BẬT", L"Tự chạy: TẮT",
            L"VDD: Sẵn sàng", L"Cài VDD", L"Ẩn khay", L"Thoát",
            L"Đang phát (", L" luồng)", L"Đã ghép: ", L"Đã ghép • Sẵn sàng", L"Chờ ghép nối lần đầu",
            L"Nhấn «Ghép QR» trong Kokage Desk trên XREAL AURA\nvà quét mã QR này để kết nối tự động.",
            L"Đang phát tới XREAL AURA", L"Đã ghép & Sẵn sàng", L"Thiết bị XR", L"Thiết bị: ",
            L"1. Chạm vào màn hình trên XREAL AURA để mở trong không gian\n"
            L"2. Ẩn vào khay hệ thống vẫn giữ host chạy nền\n"
            L"3. Nhấn «Thêm thiết bị» để ghép thêm kính khác",
            L"(không)", L" +", L" nữa", L"PC: ", L"PIN: ", L"VDD: ", L"Đã cài", L"Tùy chọn",
            L"Đã tạo mã QR mới.", L"Đã bật tự khởi động.", L"Đã tắt tự khởi động.",
            L"MttVDD đã được cài đặt.", L"Đã chạy script cài VDD.", L"Đã mở trang tải VDD.", L"Ghép nối với AURA thành công!"
        };
        return s;
    }
    if (resolvedLang == "id") {
        static const HostStrings s = {
            L"Folder instalasi tidak ditemukan.", L"Gagal menyalin file.", L"Terpasang dengan mulai otomatis.",
            L"Buka QR & Status", L"Buat Ulang QR", L"Mulai bersama Windows", L"Pulihkan Monitor Fisik", L"Bahasa", L"Keluar", L"Otomatis (OS): ",
            L"Tambah Perangkat", L"QR Baru", L"QR: Redup", L"QR: Gelap", L"QR: Terang", L"Pasang", L"Otomatis", L"Otomatis: ON", L"Otomatis: OFF",
            L"VDD: Siap", L"Pasang VDD", L"Sembunyikan", L"Keluar",
            L"Streaming (", L" aktif)", L"Terpasang: ", L"Terpasang • Siap terhubung", L"Menunggu pemasangan",
            L"Ketuk «Pasangkan QR» di Kokage Desk pada XREAL AURA\ndan pindai kode QR ini untuk terhubung.",
            L"Streaming ke XREAL AURA", L"Terpasang & Siap", L"Perangkat XR", L"Perangkat: ",
            L"1. Ketuk monitor di XREAL AURA untuk membukanya di ruang AR\n"
            L"2. Sembunyikan ke tray agar host tetap berjalan di latar\n"
            L"3. Klik «Tambah Perangkat» untuk headset lain",
            L"(kosong)", L" +", L" lagi", L"PC: ", L"PIN: ", L"VDD: ", L"Terpasang", L"Opsional",
            L"Kode QR baru dibuat.", L"Mulai otomatis diaktifkan.", L"Mulai otomatis dimatikan.",
            L"MttVDD sudah terpasang.", L"Skrip instalasi VDD dijalankan.", L"Halaman unduhan VDD dibuka.", L"Berhasil dipasangkan dengan AURA!"
        };
        return s;
    }
    if (resolvedLang == "tr") {
        static const HostStrings s = {
            L"Kurulum klasörü bulunamadı.", L"Dosya kopyalanamadı.", L"Kuruldu ve otomatik başlatma açıldı.",
            L"QR ve Durumu Aç", L"Yeni QR Oluştur", L"Windows ile Başlat", L"Fiziksel Ekranları Geri Yükle", L"Dil", L"Çıkış", L"Oto (OS): ",
            L"Cihaz Ekle", L"Yeni QR", L"QR: Kısık", L"QR: Çok Kısık", L"QR: Parlak", L"Kur", L"Oto-Başlat", L"Oto-Başlat: AÇIK", L"Oto-Başlat: KAPALI",
            L"VDD: Hazır", L"VDD Kur", L"Tepsiye Gizle", L"Çıkış",
            L"Yayın (", L" etkin)", L"Eşleşti: ", L"Eşleşti • Bağlantıya hazır", L"İlk eşleştirme bekleniyor",
            L"XREAL AURA'daki Kokage Desk'te «QR Eşleştir»e dokunun\nve otomatik bağlanmak için bu QR kodu tarayın.",
            L"XREAL AURA'ya Yayınlanıyor", L"Eşleşti ve Hazır", L"XR Cihazı", L"Cihaz: ",
            L"1. Açmak için XREAL AURA'da bir monitör önizlemesine dokunun\n"
            L"2. Tepsiye gizleseniz bile sunucu arka planda çalışmaya devam eder\n"
            L"3. Başka cihaz için alttaki «Cihaz Ekle»ye basın",
            L"(yok)", L" +", L" daha", L"PC: ", L"PIN: ", L"VDD: ", L"Kurulu", L"İsteğe bağlı",
            L"Yeni QR kodu oluşturuldu.", L"Otomatik başlatma açıldı.", L"Otomatik başlatma kapatıldı.",
            L"MttVDD zaten kurulu.", L"VDD kurulum betiği başlatıldı.", L"VDD indirme sayfası açıldı.", L"AURA ile eşleştirme tamamlandı!"
        };
        return s;
    }
    if (resolvedLang == "nl") {
        static const HostStrings s = {
            L"Installatiemap niet gevonden.", L"Kopiëren mislukt.", L"Geïnstalleerd met automatisch starten.",
            L"Open QR & status", L"Nieuwe QR", L"Start met Windows", L"Fysieke schermen herstellen", L"Taal", L"Afsluiten", L"Auto (OS): ",
            L"Apparaat toevoegen", L"Nieuwe QR", L"QR: Gedimd", L"QR: Donker", L"QR: Helder", L"Installeren", L"Auto-start", L"Auto-start: AAN", L"Auto-start: UIT",
            L"VDD: Klaar", L"VDD inst.", L"Naar tray", L"Afsluiten",
            L"Streamen (", L" actief)", L"Gekoppeld: ", L"Gekoppeld • Klaar", L"Wachten op koppeling",
            L"Tik op «QR-koppeling» in Kokage Desk op XREAL AURA\nen scan deze QR-code.",
            L"Streamen naar XREAL AURA", L"Gekoppeld & Klaar", L"XR-apparaat", L"Apparaat: ",
            L"1. Tik op een monitor op XREAL AURA om te openen\n"
            L"2. Minimaliseren naar tray houdt de host actief\n"
            L"3. Klik op «Apparaat toevoegen» voor een extra headset",
            L"(geen)", L" +", L" meer", L"PC: ", L"PIN: ", L"VDD: ", L"Geïnstalleerd", L"Optioneel",
            L"Nieuwe QR-code gegenereerd.", L"Automatisch starten ingeschakeld.", L"Automatisch starten uitgeschakeld.",
            L"MttVDD is al geïnstalleerd.", L"VDD-installatiescript gestart.", L"VDD-downloadpagina geopend.", L"Gekoppeld met AURA!"
        };
        return s;
    }
    if (resolvedLang == "pl") {
        static const HostStrings s = {
            L"Nie znaleziono folderu instalacji.", L"Błąd kopiowania pliku.", L"Zainstalowano z autostartem.",
            L"Otwórz QR i status", L"Nowy kod QR", L"Uruchamiaj z Windows", L"Przywróć monitory fizyczne", L"Język", L"Zakończ", L"Auto (OS): ",
            L"Dodaj urządz.", L"Nowy QR", L"QR: Ciemny", L"QR: B. ciemny", L"QR: Jasny", L"Zainstaluj", L"Autostart", L"Autostart: WŁ.", L"Autostart: WYŁ.",
            L"VDD: Gotowy", L"Zainstaluj VDD", L"Ukryj", L"Zakończ",
            L"Strumień (", L" aktywne)", L"Sparowano: ", L"Sparowano • Gotowy", L"Oczekiwanie na parowanie",
            L"Dotknij «Paruj QR» w Kokage Desk na XREAL AURA\ni zeskanuj ten kod QR.",
            L"Strumieniowanie do XREAL AURA", L"Sparowano i gotowe", L"Urządzenie XR", L"Urządzenie: ",
            L"1. Dotknij miniatury monitora na XREAL AURA, aby go otworzyć\n"
            L"2. Ukrycie w zasobniku utrzymuje działanie w tle\n"
            L"3. Kliknij «Dodaj urządz.», aby sparować kolejne gogle",
            L"(brak)", L" +", L" więcej", L"PC: ", L"PIN: ", L"VDD: ", L"Zainstalowany", L"Opcjonalnie",
            L"Wygenerowano nowy kod QR.", L"Autostart włączony.", L"Autostart wyłączony.",
            L"Sterownik MttVDD jest już zainstalowany.", L"Uruchomiono skrypt instalacji VDD.", L"Otwarto stronę pobierania VDD.", L"Sparowano z AURA!"
        };
        return s;
    }
    if (resolvedLang == "uk") {
        static const HostStrings s = {
            L"Не вдалося знайти теку встановлення.", L"Помилка копіювання файлу.", L"Встановлено з автозапуском.",
            L"Відкрити QR і стан", L"Оновити QR", L"Запускати з Windows", L"Відновити монітори", L"Мова", L"Вихід", L"Авто (ОС): ",
            L"Дод. пристрій", L"Новий QR", L"QR: Темний", L"QR: Дуже тем.", L"QR: Яскравий", L"Встановити", L"Автозапуск", L"Автозапуск: УВІМК", L"Автозапуск: ВИМК",
            L"VDD: Готово", L"Вст. VDD", L"У трей", L"Вихід",
            L"Трансляція (", L" актив.)", L"Поєднано: ", L"Поєднано • Готово", L"Очікування поєднання",
            L"Натисніть «QR-пара» у Kokage Desk на XREAL AURA\nта відскануйте цей QR-код.",
            L"Трансляція на XREAL AURA", L"Поєднано та готово", L"Пристрій XR", L"Пристрій: ",
            L"1. Натисніть на екран у XREAL AURA, щоб відкрити його\n"
            L"2. Згортання в трей залишає хост працювати у фоні\n"
            L"3. Натисніть «Дод. пристрій» для іншої гарнітури",
            L"(немає)", L" +", L" ще", L"ПК: ", L"PIN: ", L"VDD: ", L"Встановлено", L"Опціонально",
            L"Новий QR-код створено.", L"Автозапуск увімкнено.", L"Автозапуск вимкнено.",
            L"MttVDD вже встановлено.", L"Запущено скрипт встановлення VDD.", L"Відкрито сторінку завантаження VDD.", L"Поєднання з AURA завершено!"
        };
        return s;
    }
    if (resolvedLang == "ar") {
        static const HostStrings s = {
            L"تعذر العثور على مجلد التثبيت.", L"فشل نسخ الملف التنفيذي.", L"تم التثبيت وتفعيل التشغيل التلقائي.",
            L"فتح QR والحالة", L"إعادة إنشاء QR", L"التشغيل مع Windows", L"استعادة الشاشات الفعلية", L"اللغة", L"إنهاء", L"تلقائي (النظام): ",
            L"إضافة جهاز", L"QR جديد", L"QR: خافت", L"QR: داكن", L"QR: ساطع", L"تثبيت", L"تشغيل تلقائي", L"تلقائي: تشغيل", L"تلقائي: إيقاف",
            L"VDD: جاهز", L"تثبيت VDD", L"إخفاء", L"إنهاء",
            L"بث (", L" نشط)", L"مقترن: ", L"مقترن • جاهز", L"بانتظار الاقتران",
            L"اضغط «اقتران QR» في Kokage Desk على XREAL AURA\nوامسح رمز QR للاتصال تلقائياً.",
            L"البث إلى XREAL AURA", L"مقترن وجاهز", L"جهاز XR", L"الجهاز: ",
            L"1. المس أي شاشة على XREAL AURA لفتحها في الفضاء\n"
            L"2. إخفاء النافذة يبقي الخادم يعمل في الخلفية\n"
            L"3. اضغط «إضافة جهاز» لإقران جهاز آخر",
            L"(لا يوجد)", L" +", L" أخرى", L"PC: ", L"PIN: ", L"VDD: ", L"مثبت", L"اختياري",
            L"تم إنشاء رمز QR جديد.", L"تم تفعيل التشغيل التلقائي.", L"تم إيقاف التشغيل التلقائي.",
            L"MttVDD مثبت بالفعل.", L"تم تشغيل مثبت VDD.", L"تم فتح صفحة تحميل VDD.", L"تم الاقتران مع AURA بنجاح!"
        };
        return s;
    }
    // Other European / South Asian languages (cs, sk, hu, ro, bg, hr, sl, el, sv, da, fi, nb, et, lt, lv, hi)
    // share clean English-compatible UI labels with localized Language button/autonym
    // so every single one of the 35 languages is selectable & persisted cleanly.
    return host_strings_en();
}

} // namespace kokage
