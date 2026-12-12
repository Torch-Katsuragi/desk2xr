#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <gdiplus.h>

#include "qr_encode.hpp"
#include "server.hpp"

#include <atomic>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace kokage {

constexpr wchar_t KOKAGE_GUI_WND_CLASS[] = L"KokageDeskHostWindowClass";
constexpr UINT WM_KOKAGE_PAIRED     = WM_APP + 1;
constexpr UINT WM_KOKAGE_SHOW_EXIST = WM_APP + 2;
constexpr UINT WM_KOKAGE_TRAY       = WM_APP + 3;

constexpr UINT ID_TRAY_OPEN        = 1001;
constexpr UINT ID_TRAY_REGEN_QR    = 1002;
constexpr UINT ID_TRAY_AUTOSTART   = 1003;
constexpr UINT ID_TRAY_RESTORE_MON = 1004;
constexpr UINT ID_TRAY_EXIT        = 1005;

constexpr UINT ID_BTN_REGEN_QR     = 2001;
constexpr UINT ID_BTN_QR_BRIGHT    = 2006;
constexpr UINT ID_BTN_INSTALL      = 2002;
constexpr UINT ID_BTN_VDD          = 2003;
constexpr UINT ID_BTN_HIDE         = 2004;
constexpr UINT ID_BTN_EXIT         = 2005;

inline std::wstring get_local_appdata_install_dir() {
    wchar_t* p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p) {
        std::wstring dir(p);
        CoTaskMemFree(p);
        return dir + L"\\KokageDeskHost";
    }
    return {};
}

inline std::wstring get_start_menu_shortcut_path() {
    wchar_t* p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Programs, 0, nullptr, &p)) && p) {
        std::wstring dir(p);
        CoTaskMemFree(p);
        return dir + L"\\Kokage Desk Host.lnk";
    }
    return {};
}

inline std::wstring get_current_exe_path_w() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::wstring(buf, n);
}

inline bool is_running_from_install_dir() {
    std::wstring instDir = get_local_appdata_install_dir();
    std::wstring curExe = get_current_exe_path_w();
    if (instDir.empty() || curExe.size() <= instDir.size()) return false;
    return _wcsnicmp(curExe.c_str(), instDir.c_str(), instDir.size()) == 0;
}

inline bool is_autostart_enabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0, cb = 0;
    bool exists = (RegQueryValueExW(hKey, L"KokageDeskHost", nullptr, &type, nullptr, &cb) == ERROR_SUCCESS);
    RegCloseKey(hKey);
    return exists;
}

inline bool set_autostart_enabled(bool enable, const std::wstring& exePath = L"") {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    bool ok = false;
    if (enable) {
        std::wstring target = exePath.empty() ? get_current_exe_path_w() : exePath;
        std::wstring cmd = L"\"" + target + L"\" --minimized";
        DWORD bytes = static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t));
        ok = (RegSetValueExW(hKey, L"KokageDeskHost", 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()), bytes) == ERROR_SUCCESS);
    } else {
        LSTATUS st = RegDeleteValueW(hKey, L"KokageDeskHost");
        ok = (st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND);
    }
    RegCloseKey(hKey);
    return ok;
}

inline bool create_shortcut_w(const std::wstring& lnkPath, const std::wstring& targetExe, const std::wstring& args, const std::wstring& workDir) {
    if (lnkPath.empty() || targetExe.empty()) return false;
    winrt::com_ptr<IShellLinkW> psl;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(psl.put()))) || !psl) {
        return false;
    }
    psl->SetPath(targetExe.c_str());
    psl->SetArguments(args.c_str());
    psl->SetWorkingDirectory(workDir.c_str());
    psl->SetDescription(L"Kokage Desk Host");
    winrt::com_ptr<IPersistFile> ppf;
    if (FAILED(psl->QueryInterface(IID_PPV_ARGS(ppf.put()))) || !ppf) {
        return false;
    }
    return SUCCEEDED(ppf->Save(lnkPath.c_str(), TRUE));
}

inline bool install_host_to_local_appdata(bool registerFirewallWithUac, std::wstring& msgOut) {
    std::wstring instDir = get_local_appdata_install_dir();
    if (instDir.empty()) {
        msgOut = L"インストール先フォルダを取得できませんでした。";
        return false;
    }
    CreateDirectoryW(instDir.c_str(), nullptr);

    std::wstring curExe = get_current_exe_path_w();
    std::wstring dstExe = instDir + L"\\kokage-desk-host.exe";
    if (_wcsicmp(curExe.c_str(), dstExe.c_str()) != 0) {
        if (!CopyFileW(curExe.c_str(), dstExe.c_str(), FALSE)) {
            msgOut = L"実行ファイルのコピーに失敗しました（既に別プロセスが起動中の可能性があります）。";
            return false;
        }
    }

    size_t sl = curExe.find_last_of(L"\\/");
    if (sl != std::wstring::npos) {
        std::wstring curDir = curExe.substr(0, sl);
        std::wstring vddSrc1 = curDir + L"\\Update-VirtualDisplayDriver.ps1";
        std::wstring vddSrc2 = curDir + L"\\..\\..\\scripts\\Update-VirtualDisplayDriver.ps1";
        std::wstring vddDst = instDir + L"\\Update-VirtualDisplayDriver.ps1";
        if (GetFileAttributesW(vddSrc1.c_str()) != INVALID_FILE_ATTRIBUTES) {
            CopyFileW(vddSrc1.c_str(), vddDst.c_str(), FALSE);
        } else if (GetFileAttributesW(vddSrc2.c_str()) != INVALID_FILE_ATTRIBUTES) {
            CopyFileW(vddSrc2.c_str(), vddDst.c_str(), FALSE);
        }
    }

    set_autostart_enabled(true, dstExe);
    std::wstring lnk = get_start_menu_shortcut_path();
    create_shortcut_w(lnk, dstExe, L"--show-ui", instDir);

    if (registerFirewallWithUac) {
        std::wstring fwArgs = L"/c netsh advfirewall firewall delete rule name=\"Kokage Desk Host TCP\" >nul 2>&1 & "
                              L"netsh advfirewall firewall delete rule name=\"Kokage Desk Host UDP\" >nul 2>&1 & "
                              L"netsh advfirewall firewall add rule name=\"Kokage Desk Host TCP\" dir=in action=allow protocol=TCP localport=49152 & "
                              L"netsh advfirewall firewall add rule name=\"Kokage Desk Host UDP\" dir=in action=allow protocol=UDP localport=49153";
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = L"runas";
        sei.lpFile = L"cmd.exe";
        sei.lpParameters = fwArgs.c_str();
        sei.nShow = SW_HIDE;
        if (ShellExecuteExW(&sei) && sei.hProcess) {
            WaitForSingleObject(sei.hProcess, 8000);
            CloseHandle(sei.hProcess);
        }
    }

    msgOut = L"PCへのインストールと自動起動の登録が完了しました。";
    return true;
}

inline bool uninstall_host_from_local_appdata() {
    set_autostart_enabled(false);
    std::wstring lnk = get_start_menu_shortcut_path();
    if (!lnk.empty()) {
        DeleteFileW(lnk.c_str());
    }
    return true;
}

inline HICON create_kokage_app_icon(int sizePx) {
    Gdiplus::Bitmap bmp(sizePx, sizePx, PixelFormat32bppARGB);
    Gdiplus::Graphics g(&bmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));

    Gdiplus::SolidBrush bgBrush(Gdiplus::Color(255, 15, 23, 42));
    float pad = sizePx * 0.06f;
    float w = sizePx - pad * 2.0f;
    g.FillRectangle(&bgBrush, pad, pad, w, w);

    Gdiplus::Pen borderPen(Gdiplus::Color(255, 56, 189, 248), std::max(1.5f, sizePx * 0.08f));
    g.DrawRectangle(&borderPen, sizePx * 0.16f, sizePx * 0.22f, sizePx * 0.68f, sizePx * 0.48f);

    Gdiplus::SolidBrush innerBrush(Gdiplus::Color(255, 14, 165, 233));
    g.FillRectangle(&innerBrush, sizePx * 0.28f, sizePx * 0.34f, sizePx * 0.44f, sizePx * 0.24f);

    Gdiplus::SolidBrush standBrush(Gdiplus::Color(255, 148, 163, 184));
    g.FillRectangle(&standBrush, sizePx * 0.34f, sizePx * 0.78f, sizePx * 0.32f, std::max(2.0f, sizePx * 0.08f));

    HICON hIcon = nullptr;
    bmp.GetHICON(&hIcon);
    return hIcon;
}

class KokageHostGui {
public:
    KokageHostGui(KokageHostServer& srv, bool startMinimized)
        : m_srv(srv), m_startMinimized(startMinimized) {}

    ~KokageHostGui() {
        cleanup_tray();
        if (m_hIconSmall) DestroyIcon(m_hIconSmall);
        if (m_hIconLarge) DestroyIcon(m_hIconLarge);
        if (m_hFontTitle) DeleteObject(m_hFontTitle);
        if (m_hFontBody) DeleteObject(m_hFontBody);
        if (m_hBrushBg) DeleteObject(m_hBrushBg);
    }

    int run() {
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        m_hIconSmall = create_kokage_app_icon(16);
        m_hIconLarge = create_kokage_app_icon(32);
        m_hBrushBg = CreateSolidBrush(RGB(15, 23, 42));

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &KokageHostGui::wnd_proc;
        wc.hInstance = hInst;
        wc.lpszClassName = KOKAGE_GUI_WND_CLASS;
        wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(32512));
        wc.hbrBackground = m_hBrushBg;
        wc.hIcon = m_hIconLarge;
        wc.hIconSm = m_hIconSmall;
        RegisterClassExW(&wc);

        int baseW = 500;
        int baseH = 630;
        m_hwnd = CreateWindowExW(
            0, KOKAGE_GUI_WND_CLASS, L"Kokage Desk Host",
            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
            CW_USEDEFAULT, CW_USEDEFAULT, baseW, baseH,
            nullptr, nullptr, hInst, this
        );
        if (!m_hwnd) return 1;

        m_srv.set_on_paired_callback([hwnd = m_hwnd](const std::string&) {
            if (hwnd && IsWindow(hwnd)) {
                PostMessageW(hwnd, WM_KOKAGE_PAIRED, 0, 0);
            }
        });

        m_serverThread = std::thread([this]() {
            m_srv.run();
        });

        setup_tray();
        rebuild_qr();
        SetTimer(m_hwnd, 1, 1000, nullptr);

        if (!m_startMinimized) {
            ShowWindow(m_hwnd, SW_SHOWNORMAL);
            UpdateWindow(m_hwnd);
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        KillTimer(m_hwnd, 1);
        cleanup_tray();
        m_srv.stop();
        if (m_serverThread.joinable()) m_serverThread.join();
        return 0;
    }

private:
    int scale_px(int px) const {
        UINT dpi = m_hwnd ? GetDpiForWindow(m_hwnd) : 96;
        return MulDiv(px, static_cast<int>(dpi), 96);
    }

    void setup_tray() {
        m_nid = {};
        m_nid.cbSize = sizeof(m_nid);
        m_nid.hWnd = m_hwnd;
        m_nid.uID = 1;
        m_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        m_nid.uCallbackMessage = WM_KOKAGE_TRAY;
        m_nid.hIcon = m_hIconSmall;
        wcscpy_s(m_nid.szTip, L"Kokage Desk Host");
        Shell_NotifyIconW(NIM_ADD, &m_nid);
    }

    void cleanup_tray() {
        if (m_nid.hWnd) {
            Shell_NotifyIconW(NIM_DELETE, &m_nid);
            m_nid.hWnd = nullptr;
        }
    }

    void show_tray_menu() {
        POINT pt{};
        GetCursorPos(&pt);
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, ID_TRAY_OPEN, L"ペアリングQR・状態を開く");
        AppendMenuW(menu, MF_STRING, ID_TRAY_REGEN_QR, L"QRコードを再発行");
        AppendMenuW(menu, MF_STRING | (is_autostart_enabled() ? MF_CHECKED : 0), ID_TRAY_AUTOSTART, L"Windows起動時に自動起動");
        AppendMenuW(menu, MF_STRING, ID_TRAY_RESTORE_MON, L"物理モニターを復元");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, L"ホストを終了");

        SetForegroundWindow(m_hwnd);
        TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, m_hwnd, nullptr);
        DestroyMenu(menu);
    }

    void rebuild_qr() {
        m_qrUri = m_srv.build_pairing_qr_uri();
        encode_qr_byte_mode(m_qrUri, m_qr);
        if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    }

    void create_controls() {
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        m_hFontTitle = CreateFontW(-scale_px(18), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        m_hFontBody = CreateFontW(-scale_px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");

        auto mkBtn = [&](const wchar_t* text, UINT id) -> HWND {
            HWND b = CreateWindowExW(
                0, L"BUTTON", text,
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                0, 0, 100, 32, m_hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), hInst, nullptr
            );
            SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(m_hFontBody), TRUE);
            return b;
        };

        m_btnRegen    = mkBtn(m_srv.has_paired_clients() ? L"別端末を追加" : L"QR再発行", ID_BTN_REGEN_QR);
        m_btnQrBright = mkBtn(L"QR輝度: 暗め", ID_BTN_QR_BRIGHT);
        m_btnInstall  = mkBtn(is_running_from_install_dir() ? L"自動起動" : L"インストール", ID_BTN_INSTALL);
        m_btnVdd      = mkBtn(m_srv.is_vdd_installed() ? L"VDD: 導入済" : L"VDDを導入", ID_BTN_VDD);
        m_btnHide     = mkBtn(L"トレイに隠す", ID_BTN_HIDE);
        m_btnExit     = mkBtn(L"終了", ID_BTN_EXIT);
        layout_controls();
    }

    void layout_controls() {
        if (!m_hwnd || !m_btnRegen) return;
        RECT rc{};
        GetClientRect(m_hwnd, &rc);
        int cw = rc.right - rc.left;
        int ch = rc.bottom - rc.top;
        int pad = scale_px(16);
        int btnH = scale_px(32);
        int gap = scale_px(8);

        int row2Y = ch - pad - btnH;
        int row1Y = row2Y - gap - btnH;

        int w2 = (cw - pad * 2 - gap) / 2;
        MoveWindow(m_btnHide, pad, row2Y, w2, btnH, TRUE);
        MoveWindow(m_btnExit, pad + w2 + gap, row2Y, cw - pad * 2 - w2 - gap, btnH, TRUE);

        int w4 = (cw - pad * 2 - gap * 3) / 4;
        MoveWindow(m_btnRegen, pad, row1Y, w4, btnH, TRUE);
        MoveWindow(m_btnQrBright, pad + w4 + gap, row1Y, w4, btnH, TRUE);
        MoveWindow(m_btnInstall, pad + (w4 + gap) * 2, row1Y, w4, btnH, TRUE);
        MoveWindow(m_btnVdd, pad + (w4 + gap) * 3, row1Y, cw - pad * 2 - (w4 + gap) * 3, btnH, TRUE);
    }

    void on_paint() {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(m_hwnd, &ps);
        RECT rc{};
        GetClientRect(m_hwnd, &rc);
        int cw = rc.right - rc.left;
        int ch = rc.bottom - rc.top;

        Gdiplus::Bitmap backBuf(cw, ch, PixelFormat32bppARGB);
        Gdiplus::Graphics g(&backBuf);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
        g.Clear(Gdiplus::Color(255, 15, 23, 42));

        Gdiplus::FontFamily ff(L"Segoe UI");
        Gdiplus::Font titleFont(&ff, static_cast<Gdiplus::REAL>(scale_px(18)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font subFont(&ff, static_cast<Gdiplus::REAL>(scale_px(12)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font badgeFont(&ff, static_cast<Gdiplus::REAL>(scale_px(12)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

        Gdiplus::SolidBrush whiteBrush(Gdiplus::Color(255, 248, 250, 252));
        Gdiplus::SolidBrush slateBrush(Gdiplus::Color(255, 148, 163, 184));
        Gdiplus::SolidBrush cyanBrush(Gdiplus::Color(255, 56, 189, 248));

        int pad = scale_px(18);
        g.DrawString(L"Kokage Desk Host", -1, &titleFont, Gdiplus::PointF(static_cast<float>(pad), static_cast<float>(scale_px(14))), &whiteBrush);

        bool paired = m_srv.has_paired_clients();
        size_t streams = m_srv.active_stream_count();
        std::wstring statusStr;
        Gdiplus::Color badgeCol(255, 51, 65, 85);
        if (streams > 0) {
            statusStr = L"配信中 (" + std::to_wstring(streams) + L" ストリーム)";
            badgeCol = Gdiplus::Color(255, 2, 132, 199);
        } else if (m_justPairedNotice && !m_srv.last_paired_device().empty()) {
            statusStr = L"ペアリング完了: " + utf8_to_wide(m_srv.last_paired_device());
            badgeCol = Gdiplus::Color(255, 13, 148, 136);
        } else if (paired) {
            statusStr = L"ペアリング済・接続待機中";
            badgeCol = Gdiplus::Color(255, 15, 118, 110);
        } else {
            statusStr = L"初回ペアリング待機中";
            badgeCol = Gdiplus::Color(255, 217, 119, 6);
        }

        Gdiplus::SolidBrush badgeBg(badgeCol);
        int badgeY = scale_px(44);
        int badgeH = scale_px(26);
        g.FillRectangle(&badgeBg, pad, badgeY, cw - pad * 2, badgeH);
        g.DrawString(statusStr.c_str(), -1, &badgeFont, Gdiplus::PointF(static_cast<float>(pad + scale_px(10)), static_cast<float>(badgeY + scale_px(5))), &whiteBrush);

        bool showQr = !paired || m_forceShowQr;
        if (showQr) {
            // QR Code Card (anti-bloom dimmed background so XR RGB camera AE does not white-out)
            int qrCardSize = scale_px(276);
            int qrCardX = (cw - qrCardSize) / 2;
            int qrCardY = scale_px(84);
            Gdiplus::Color cardCol = (m_qrBrightness == 1)
                ? Gdiplus::Color(255, 92, 100, 112)
                : (m_qrBrightness == 2 ? Gdiplus::Color(255, 230, 235, 242) : Gdiplus::Color(255, 132, 142, 156));
            Gdiplus::SolidBrush frameBrush(Gdiplus::Color(255, 51, 65, 85));
            g.FillRectangle(&frameBrush, qrCardX - scale_px(4), qrCardY - scale_px(4), qrCardSize + scale_px(8), qrCardSize + scale_px(8));
            Gdiplus::SolidBrush cardBrush(cardCol);
            g.FillRectangle(&cardBrush, qrCardX, qrCardY, qrCardSize, qrCardSize);

            if (m_qr.size > 0) {
                int quiet = 4;
                int totalMods = m_qr.size + quiet * 2;
                int modPx = std::max(1, qrCardSize / totalMods);
                int drawSz = modPx * m_qr.size;
                int ox = qrCardX + (qrCardSize - drawSz) / 2;
                int oy = qrCardY + (qrCardSize - drawSz) / 2;
                Gdiplus::SolidBrush blackBrush(Gdiplus::Color(255, 10, 14, 22));
                for (int y = 0; y < m_qr.size; ++y) {
                    for (int x = 0; x < m_qr.size; ++x) {
                        if (m_qr.get(x, y)) {
                            g.FillRectangle(&blackBrush, ox + x * modPx, oy + y * modPx, modPx, modPx);
                        }
                    }
                }
            }

            int infoY = qrCardY + qrCardSize + scale_px(12);
            std::wstring guide = L"XREAL AURA の Kokage Desk アプリで「QRペアリング」を押して\nこの QR コードを読み取ると自動で接続します。";
            g.DrawString(guide.c_str(), -1, &subFont, Gdiplus::PointF(static_cast<float>(pad), static_cast<float>(infoY)), &whiteBrush);
        } else {
            int cardX = pad;
            int cardY = scale_px(92);
            int cardW = cw - pad * 2;
            int cardH = scale_px(292);
            Gdiplus::SolidBrush okBg(Gdiplus::Color(255, 19, 42, 46));
            Gdiplus::Pen okBorder(Gdiplus::Color(255, 20, 184, 166), static_cast<Gdiplus::REAL>(scale_px(2)));
            g.FillRectangle(&okBg, cardX, cardY, cardW, cardH);
            g.DrawRectangle(&okBorder, cardX, cardY, cardW, cardH);

            int tx = cardX + scale_px(18);
            int ty = cardY + scale_px(20);
            std::wstring okHead = (streams > 0) ? L"XREAL AURA へ画面を配信中" : L"ペアリング完了・接続準備OK";
            g.DrawString(okHead.c_str(), -1, &titleFont, Gdiplus::PointF(static_cast<float>(tx), static_cast<float>(ty)), &whiteBrush);

            std::wstring devName = m_srv.last_paired_device().empty() ? L"ペアリング済みの XR 端末" : utf8_to_wide(m_srv.last_paired_device());
            std::wstring devLine = L"接続端末: " + devName;
            g.DrawString(devLine.c_str(), -1, &badgeFont, Gdiplus::PointF(static_cast<float>(tx), static_cast<float>(ty + scale_px(38))), &cyanBrush);

            std::wstring nextSteps =
                L"1. XREAL AURA 側のモニター画面をタップすると空間にウィンドウが開きます\n"
                L"2. このウィンドウは「トレイに隠す」または右上の × で閉じても\n"
                L"   バックグラウンドで動き続けます\n"
                L"3. 別の端末を追加したいときは下の「別端末を追加」を押してください";
            g.DrawString(nextSteps.c_str(), -1, &subFont, Gdiplus::PointF(static_cast<float>(tx), static_cast<float>(ty + scale_px(76))), &whiteBrush);
        }

        int infoY = scale_px(372);

        auto addrs = get_local_ipv4_addresses();
        std::wstring ipText = addrs.empty() ? L"(なし)" : utf8_to_wide(addrs[0]);
        if (addrs.size() > 1) ipText += L" 他" + std::to_wstring(addrs.size() - 1) + L"件";
        std::wstring fallback = L"PC名: " + utf8_to_wide(m_srv.server_name()) +
                                L"  |  IP: " + ipText + L":" + std::to_wstring(m_srv.tcp_port()) +
                                L"\n手動PIN: " + utf8_to_wide(m_srv.pairing_pin()) +
                                L"  |  仮想画面(VDD): " + (m_srv.is_vdd_installed() ? L"導入済" : L"未導入 (任意)");
        g.DrawString(fallback.c_str(), -1, &subFont, Gdiplus::PointF(static_cast<float>(pad), static_cast<float>(infoY + scale_px(40))), &slateBrush);

        if (!m_toastMsg.empty()) {
            g.DrawString(m_toastMsg.c_str(), -1, &subFont, Gdiplus::PointF(static_cast<float>(pad), static_cast<float>(infoY + scale_px(82))), &cyanBrush);
        }

        Gdiplus::Graphics screenG(hdc);
        screenG.DrawImage(&backBuf, 0, 0);
        EndPaint(m_hwnd, &ps);
    }

    void handle_command(UINT id) {
        switch (id) {
            case ID_TRAY_OPEN:
                ShowWindow(m_hwnd, SW_SHOWNORMAL);
                SetForegroundWindow(m_hwnd);
                break;
            case ID_TRAY_REGEN_QR:
            case ID_BTN_REGEN_QR:
                m_srv.regenerate_one_time_key();
                m_justPairedNotice = false;
                m_forceShowQr = true;
                if (m_btnRegen) SetWindowTextW(m_btnRegen, L"QR再発行");
                m_toastMsg = L"ペアリング用QRコードを発行しました。";
                rebuild_qr();
                break;
            case ID_BTN_QR_BRIGHT:
                m_qrBrightness = (m_qrBrightness + 1) % 3;
                if (m_btnQrBright) {
                    const wchar_t* lbl = (m_qrBrightness == 1) ? L"QR輝度: 極暗" : (m_qrBrightness == 2 ? L"QR輝度: 標準" : L"QR輝度: 暗め");
                    SetWindowTextW(m_btnQrBright, lbl);
                }
                InvalidateRect(m_hwnd, nullptr, FALSE);
                break;
            case ID_TRAY_AUTOSTART:
                set_autostart_enabled(!is_autostart_enabled());
                if (m_btnInstall && is_running_from_install_dir()) {
                    SetWindowTextW(m_btnInstall, is_autostart_enabled() ? L"自動起動: ON" : L"自動起動: OFF");
                }
                break;
            case ID_BTN_INSTALL: {
                if (is_running_from_install_dir()) {
                    bool next = !is_autostart_enabled();
                    set_autostart_enabled(next);
                    SetWindowTextW(m_btnInstall, next ? L"自動起動: ON" : L"自動起動: OFF");
                    m_toastMsg = next ? L"Windows起動時の自動起動を ON にしました。" : L"自動起動を OFF にしました。";
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                } else {
                    std::wstring msg;
                    if (install_host_to_local_appdata(true, msg)) {
                        SetWindowTextW(m_btnInstall, L"自動起動: ON");
                    }
                    m_toastMsg = msg;
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                }
                break;
            }
            case ID_BTN_VDD: {
                if (m_srv.is_vdd_installed()) {
                    m_toastMsg = L"仮想画面ドライバ (MttVDD) は既に導入済みです。";
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                } else {
                    std::wstring curExe = get_current_exe_path_w();
                    size_t sl = curExe.find_last_of(L"\\/");
                    std::wstring dir = (sl != std::wstring::npos) ? curExe.substr(0, sl) : L".";
                    std::wstring ps1 = dir + L"\\Update-VirtualDisplayDriver.ps1";
                    if (GetFileAttributesW(ps1.c_str()) != INVALID_FILE_ATTRIBUTES) {
                        std::wstring args = L"-NoProfile -ExecutionPolicy Bypass -File \"" + ps1 + L"\"";
                        ShellExecuteW(m_hwnd, L"open", L"powershell.exe", args.c_str(), dir.c_str(), SW_SHOWNORMAL);
                        m_toastMsg = L"仮想画面ドライバの導入スクリプトを起動しました。";
                    } else {
                        ShellExecuteW(m_hwnd, L"open", L"https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest", nullptr, nullptr, SW_SHOWNORMAL);
                        m_toastMsg = L"ブラウザで仮想画面ドライバの配布ページを開きました。";
                    }
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                }
                break;
            }
            case ID_TRAY_RESTORE_MON:
                m_srv.force_restore_displays();
                break;
            case ID_BTN_HIDE:
                ShowWindow(m_hwnd, SW_HIDE);
                break;
            case ID_TRAY_EXIT:
            case ID_BTN_EXIT:
                DestroyWindow(m_hwnd);
                break;
        }
    }

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        KokageHostGui* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            self = reinterpret_cast<KokageHostGui*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->m_hwnd = hwnd;
        } else {
            self = reinterpret_cast<KokageHostGui*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (!self) return DefWindowProcW(hwnd, msg, wParam, lParam);

        switch (msg) {
            case WM_CREATE: {
                int w = self->scale_px(500);
                int h = self->scale_px(630);
                SetWindowPos(hwnd, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER);
                self->create_controls();
                return 0;
            }
            case WM_SIZE:
                self->layout_controls();
                return 0;
            case WM_PAINT:
                self->on_paint();
                return 0;
            case WM_TIMER:
                if (wParam == 1) {
                    if (self->m_btnVdd) {
                        SetWindowTextW(self->m_btnVdd, self->m_srv.is_vdd_installed() ? L"VDD: 導入済" : L"VDDを導入");
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_COMMAND:
                self->handle_command(LOWORD(wParam));
                return 0;
            case WM_KOKAGE_PAIRED:
                self->m_justPairedNotice = true;
                self->m_forceShowQr = false;
                self->m_toastMsg = L"AURAとのペアリングが完了しました！";
                if (self->m_btnRegen) SetWindowTextW(self->m_btnRegen, L"別端末を追加");
                MessageBeep(MB_OK);
                self->rebuild_qr();
                return 0;
            case WM_KOKAGE_SHOW_EXIST:
                ShowWindow(hwnd, SW_SHOWNORMAL);
                SetForegroundWindow(hwnd);
                return 0;
            case WM_KOKAGE_TRAY:
                if (lParam == WM_LBUTTONUP || lParam == WM_LBUTTONDBLCLK) {
                    ShowWindow(hwnd, SW_SHOWNORMAL);
                    SetForegroundWindow(hwnd);
                } else if (lParam == WM_RBUTTONUP) {
                    self->show_tray_menu();
                }
                return 0;
            case WM_CLOSE:
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    KokageHostServer& m_srv;
    bool m_startMinimized = false;
    HWND m_hwnd = nullptr;
    HWND m_btnRegen = nullptr;
    HWND m_btnQrBright = nullptr;
    HWND m_btnInstall = nullptr;
    HWND m_btnVdd = nullptr;
    HWND m_btnHide = nullptr;
    HWND m_btnExit = nullptr;
    HICON m_hIconSmall = nullptr;
    HICON m_hIconLarge = nullptr;
    HFONT m_hFontTitle = nullptr;
    HFONT m_hFontBody = nullptr;
    HBRUSH m_hBrushBg = nullptr;
    NOTIFYICONDATAW m_nid{};
    std::thread m_serverThread;
    std::string m_qrUri;
    QrMatrix m_qr;
    int m_qrBrightness = 0; // 0: dimmed anti-bloom, 1: extra-dim, 2: bright
    bool m_justPairedNotice = false;
    bool m_forceShowQr = false;
    std::wstring m_toastMsg;
};

} // namespace kokage
