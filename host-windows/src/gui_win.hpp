#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <propsys.h>
#include <gdiplus.h>
#include <winrt/base.h>

#include "qr_encode.hpp"
#include "server.hpp"
#include "text_json_win.hpp"
#include "i18n_win.hpp"

#include <atomic>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

constexpr wchar_t DESK2XR_GUI_WND_CLASS[] = L"Desk2XRHostWindowClass";
constexpr UINT WM_DESK2XR_PAIRED       = WM_APP + 1;
constexpr UINT WM_DESK2XR_SHOW_EXIST   = WM_APP + 2;
constexpr UINT WM_DESK2XR_TRAY         = WM_APP + 3;
constexpr UINT WM_DESK2XR_KB_STATE     = WM_APP + 4;
constexpr UINT WM_DESK2XR_UPDATE_STATE = WM_APP + 5;

constexpr UINT ID_TRAY_OPEN         = 1001;
constexpr UINT ID_TRAY_REGEN_QR     = 1002;
constexpr UINT ID_TRAY_AUTOSTART    = 1003;
constexpr UINT ID_TRAY_RESTORE_MON  = 1004;
constexpr UINT ID_TRAY_EXIT         = 1005;
constexpr UINT ID_TRAY_STOP_KB      = 1006;
constexpr UINT ID_TRAY_UPDATE_HOST  = 1007;
constexpr UINT ID_TRAY_CHECK_UPDATE = 1008;
constexpr UINT ID_TRAY_OPEN_LOG     = 1009;
constexpr UINT ID_TRAY_ALLOW_LOCK   = 1010;
constexpr UINT ID_TRAY_RELAY_NOTIF  = 1013;
constexpr UINT ID_TRAY_SHOW_XRVIEW  = 1011;
constexpr UINT ID_TRAY_STOP_XRVIEW  = 1012;
constexpr UINT ID_TRAY_TS_TOGGLE    = 1014;
constexpr UINT ID_TRAY_TS_LOGIN     = 1015;
constexpr UINT ID_TRAY_TS_LOGOUT    = 1016;

constexpr UINT ID_BTN_REGEN_QR      = 2001;
constexpr UINT ID_BTN_QR_BRIGHT     = 2006;
constexpr UINT ID_BTN_INSTALL       = 2002;
constexpr UINT ID_BTN_VDD           = 2003;
constexpr UINT ID_BTN_HIDE          = 2004;
constexpr UINT ID_BTN_EXIT          = 2005;
constexpr UINT ID_BTN_LANG          = 2007;
constexpr UINT ID_BTN_CARD_NEW_QR   = 2008;
constexpr UINT ID_BTN_STOP_KB       = 2009;
constexpr UINT ID_BTN_UPDATE_HOST   = 2010;

constexpr UINT ID_LANG_AUTO        = 3000;
constexpr UINT ID_LANG_FIRST       = 3001;

inline std::wstring get_local_appdata_install_dir() {
    wchar_t* p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p) {
        std::wstring dir(p);
        CoTaskMemFree(p);
        return dir + L"\\Desk2XRHost";
    }
    return {};
}

inline std::wstring get_start_menu_shortcut_path() {
    wchar_t* p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Programs, 0, nullptr, &p)) && p) {
        std::wstring dir(p);
        CoTaskMemFree(p);
        return dir + L"\\Desk2XR Host.lnk";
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
    if (!instDir.empty() && curExe.size() > instDir.size() &&
        _wcsnicmp(curExe.c_str(), instDir.c_str(), instDir.size()) == 0) {
        return true;
    }
    if (curExe.find(L"\\Desk2XR Host\\") != std::wstring::npos ||
        curExe.find(L"\\Program Files\\") != std::wstring::npos ||
        curExe.find(L"\\Program Files (x86)\\") != std::wstring::npos) {
        return true;
    }
    return false;
}

inline bool is_autostart_enabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0, cb = 0;
    bool exists = (RegQueryValueExW(hKey, L"Desk2XRHost", nullptr, &type, nullptr, &cb) == ERROR_SUCCESS);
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
        ok = (RegSetValueExW(hKey, L"Desk2XRHost", 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()), bytes) == ERROR_SUCCESS);
    } else {
        LSTATUS st = RegDeleteValueW(hKey, L"Desk2XRHost");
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
    psl->SetDescription(L"Desk2XR Host");
    {
        winrt::com_ptr<IPropertyStore> pps;
        if (SUCCEEDED(psl->QueryInterface(IID_PPV_ARGS(pps.put()))) && pps) {
            static const PROPERTYKEY kPkeyAppUserModelId = {
                {0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}},
                5
            };
            PROPVARIANT pv{};
            pv.vt = VT_LPWSTR;
            pv.pwszVal = const_cast<LPWSTR>(L"TorchKatsuragi.Desk2XR.Host");
            if (SUCCEEDED(pps->SetValue(kPkeyAppUserModelId, pv))) {
                pps->Commit();
            }
        }
    }
    winrt::com_ptr<IPersistFile> ppf;
    if (FAILED(psl->QueryInterface(IID_PPV_ARGS(ppf.put()))) || !ppf) {
        return false;
    }
    return SUCCEEDED(ppf->Save(lnkPath.c_str(), TRUE));
}

inline bool install_host_to_local_appdata(bool registerFirewallWithUac, std::wstring& msgOut, const HostStrings* hs = nullptr) {
    const HostStrings& s = hs ? *hs : get_host_strings(detect_windows_ui_lang());
    std::wstring instDir = get_local_appdata_install_dir();
    if (instDir.empty()) {
        msgOut = s.errGetInstallDir;
        return false;
    }
    CreateDirectoryW(instDir.c_str(), nullptr);

    std::wstring curExe = get_current_exe_path_w();
    std::wstring dstExe = instDir + L"\\desk2xr-host.exe";
    if (_wcsicmp(curExe.c_str(), dstExe.c_str()) != 0) {
        if (!CopyFileW(curExe.c_str(), dstExe.c_str(), FALSE)) {
            msgOut = s.errCopyExe;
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
        std::wstring vigemSrc1 = curDir + L"\\Install-ViGEmBusDriver.ps1";
        std::wstring vigemSrc2 = curDir + L"\\..\\..\\scripts\\Install-ViGEmBusDriver.ps1";
        std::wstring vigemDst = instDir + L"\\Install-ViGEmBusDriver.ps1";
        if (GetFileAttributesW(vigemSrc1.c_str()) != INVALID_FILE_ATTRIBUTES) {
            CopyFileW(vigemSrc1.c_str(), vigemDst.c_str(), FALSE);
        } else if (GetFileAttributesW(vigemSrc2.c_str()) != INVALID_FILE_ATTRIBUTES) {
            CopyFileW(vigemSrc2.c_str(), vigemDst.c_str(), FALSE);
        }
        std::wstring adbSrcDir1 = curDir + L"\\adb";
        std::wstring adbSrcDir2 = curDir + L"\\..\\build\\adb";
        std::wstring adbSrcDir;
        if (GetFileAttributesW((adbSrcDir1 + L"\\adb.exe").c_str()) != INVALID_FILE_ATTRIBUTES) {
            adbSrcDir = adbSrcDir1;
        } else if (GetFileAttributesW((adbSrcDir2 + L"\\adb.exe").c_str()) != INVALID_FILE_ATTRIBUTES) {
            adbSrcDir = adbSrcDir2;
        }
        if (!adbSrcDir.empty()) {
            std::wstring adbDstDir = instDir + L"\\adb";
            CreateDirectoryW(adbDstDir.c_str(), nullptr);
            static constexpr const wchar_t* kAdbFiles[] = {
                L"adb.exe",
                L"AdbWinApi.dll",
                L"AdbWinUsbApi.dll",
                L"NOTICE.txt",
            };
            for (const wchar_t* fn : kAdbFiles) {
                std::wstring srcF = adbSrcDir + L"\\" + fn;
                if (GetFileAttributesW(srcF.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    CopyFileW(srcF.c_str(), (adbDstDir + L"\\" + fn).c_str(), FALSE);
                }
            }
        }
        std::wstring tsSrc1 = curDir + L"\\tsbridge\\desk2xr-tsbridge.exe";
        std::wstring tsSrc2 = curDir + L"\\..\\build\\tsbridge\\desk2xr-tsbridge.exe";
        std::wstring tsSrc;
        if (GetFileAttributesW(tsSrc1.c_str()) != INVALID_FILE_ATTRIBUTES) {
            tsSrc = tsSrc1;
        } else if (GetFileAttributesW(tsSrc2.c_str()) != INVALID_FILE_ATTRIBUTES) {
            tsSrc = tsSrc2;
        }
        if (!tsSrc.empty()) {
            std::wstring tsDstDir = instDir + L"\\tsbridge";
            CreateDirectoryW(tsDstDir.c_str(), nullptr);
            CopyFileW(tsSrc.c_str(), (tsDstDir + L"\\desk2xr-tsbridge.exe").c_str(), FALSE);
        }
    }

    set_autostart_enabled(true, dstExe);
    std::wstring lnk = get_start_menu_shortcut_path();
    create_shortcut_w(lnk, dstExe, L"--show-ui", instDir);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);

    {
        HKEY hUninst = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Desk2XRHost",
                            0, nullptr, 0, KEY_SET_VALUE, nullptr, &hUninst, nullptr) == ERROR_SUCCESS) {
            auto setStr = [&](const wchar_t* name, const std::wstring& val) {
                RegSetValueExW(hUninst, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()),
                               static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
            };
            auto setDword = [&](const wchar_t* name, DWORD val) {
                RegSetValueExW(hUninst, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(DWORD));
            };
            setStr(L"DisplayName", L"Desk2XR Host");
            setStr(L"DisplayVersion", DESK2XR_HOST_VERSION_W);
            setStr(L"Publisher", L"Torch-Katsuragi");
            setStr(L"DisplayIcon", dstExe);
            setStr(L"InstallLocation", instDir);
            setStr(L"UninstallString", L"\"" + dstExe + L"\" --uninstall");
            setStr(L"URLInfoAbout", L"https://github.com/Torch-Katsuragi/desk2xr");
            setDword(L"NoModify", 1);
            setDword(L"NoRepair", 1);
            RegCloseKey(hUninst);
        }
    }

    if (registerFirewallWithUac) {
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = L"runas";
        sei.lpFile = dstExe.c_str();
        sei.lpParameters = L"--register-firewall";
        sei.lpDirectory = instDir.c_str();
        sei.nShow = SW_HIDE;
        if (ShellExecuteExW(&sei) && sei.hProcess) {
            WaitForSingleObject(sei.hProcess, 10000);
            CloseHandle(sei.hProcess);
        }
    }

    msgOut = s.installComplete;
    return true;
}

inline bool uninstall_host_from_local_appdata() {
    set_autostart_enabled(false);
    std::wstring lnk = get_start_menu_shortcut_path();
    if (!lnk.empty()) {
        DeleteFileW(lnk.c_str());
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Desk2XRHost");
    return true;
}

inline HICON create_desk2xr_app_icon(int sizePx) {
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

class Desk2XRHostGui {
public:
    Desk2XRHostGui(Desk2XRHostServer& srv, bool startMinimized)
        : m_srv(srv), m_startMinimized(startMinimized) {}

    ~Desk2XRHostGui() {
        PcKeyboardBridgeSession::set_host_gui_window(nullptr, nullptr, 0);
        cleanup_tray();
        if (m_hIconSmall) DestroyIcon(m_hIconSmall);
        if (m_hIconLarge) DestroyIcon(m_hIconLarge);
        if (m_hFontTitle) DeleteObject(m_hFontTitle);
        if (m_hFontBody) DeleteObject(m_hFontBody);
        if (m_hBrushBg) DeleteObject(m_hBrushBg);
    }

    int run() {
        SetCurrentProcessExplicitAppUserModelID(L"TorchKatsuragi.Desk2XR.Host");
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        m_hIconSmall = reinterpret_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
        m_hIconLarge = reinterpret_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0));
        if (!m_hIconSmall) m_hIconSmall = create_desk2xr_app_icon(16);
        if (!m_hIconLarge) m_hIconLarge = create_desk2xr_app_icon(32);
        m_hBrushBg = CreateSolidBrush(RGB(15, 23, 42));

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &Desk2XRHostGui::wnd_proc;
        wc.hInstance = hInst;
        wc.lpszClassName = DESK2XR_GUI_WND_CLASS;
        wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(32512));
        wc.hbrBackground = m_hBrushBg;
        wc.hIcon = m_hIconLarge;
        wc.hIconSm = m_hIconSmall;
        RegisterClassExW(&wc);

        int baseW = 500;
        int baseH = 668;
        m_hwnd = CreateWindowExW(
            0, DESK2XR_GUI_WND_CLASS, L"Desk2XR Host",
            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
            CW_USEDEFAULT, CW_USEDEFAULT, baseW, baseH,
            nullptr, nullptr, hInst, this
        );
        if (!m_hwnd) return 1;

        m_srv.set_on_paired_callback([hwnd = m_hwnd](const std::string&) {
            if (hwnd && IsWindow(hwnd)) {
                PostMessageW(hwnd, WM_DESK2XR_PAIRED, 0, 0);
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
        m_nid.uCallbackMessage = WM_DESK2XR_TRAY;
        m_nid.hIcon = m_hIconSmall;
        wcscpy_s(m_nid.szTip, L"Desk2XR Host");
        Shell_NotifyIconW(NIM_ADD, &m_nid);
    }

    void cleanup_tray() {
        if (m_nid.hWnd) {
            Shell_NotifyIconW(NIM_DELETE, &m_nid);
            m_nid.hWnd = nullptr;
        }
    }

    std::string active_lang() const {
        return resolve_host_lang(m_srv.ui_lang());
    }

    const HostStrings& active_strings() const {
        return get_host_strings(active_lang());
    }

    HMENU build_language_submenu() const {
        std::string pref = m_srv.ui_lang();
        std::string sysLang = detect_windows_ui_lang();
        const HostStrings& s = active_strings();

        HMENU sub = CreatePopupMenu();
        std::wstring autoLbl = std::wstring(s.langAutoPrefix) + host_lang_autonym(sysLang);
        UINT autoFlags = MF_STRING | ((pref.empty() || pref == "auto") ? MF_CHECKED : 0);
        AppendMenuW(sub, autoFlags, ID_LANG_AUTO, autoLbl.c_str());
        AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);

        const auto& langs = supported_host_languages();
        for (size_t i = 0; i < langs.size(); ++i) {
            UINT flags = MF_STRING | (pref == langs[i].code ? MF_CHECKED : 0);
            AppendMenuW(sub, flags, ID_LANG_FIRST + static_cast<UINT>(i), langs[i].autonym);
        }
        return sub;
    }

    void show_tray_menu() {
        const HostStrings& s = active_strings();
        POINT pt{};
        GetCursorPos(&pt);
        HMENU menu = CreatePopupMenu();
        HMENU langSub = build_language_submenu();
        AppendMenuW(menu, MF_STRING, ID_TRAY_OPEN, s.trayOpen);
        AppendMenuW(menu, MF_STRING, ID_TRAY_REGEN_QR, s.trayRegenQr);
        AppendMenuW(menu, MF_STRING | (is_autostart_enabled() ? MF_CHECKED : 0), ID_TRAY_AUTOSTART, s.trayAutostart);
        AppendMenuW(menu, MF_STRING, ID_TRAY_RESTORE_MON, s.trayRestoreMon);
        bool trayUhid = false;
        if (PcKeyboardBridgeSession::is_session_active(&trayUhid)) {
            const wchar_t* kbLbl = nullptr;
            const wchar_t* stopLbl = nullptr;
            PcKeyboardBridgeSession::get_relay_labels(active_lang(), trayUhid, kbLbl, stopLbl);
            std::wstring stopItem = std::wstring(kbLbl) + L" - " + stopLbl;
            AppendMenuW(menu, MF_STRING, ID_TRAY_STOP_KB, stopItem.c_str());
        }
        bool isJa = (active_lang() == "ja");
        if (m_srv.is_xr_view_active()) {
            AppendMenuW(menu, MF_STRING, ID_TRAY_SHOW_XRVIEW,
                        isJa ? L"AURA\u30D7\u30EC\u30D3\u30E5\u30FC\u3092\u8868\u793A" : L"Show AURA Preview");
            AppendMenuW(menu, MF_STRING, ID_TRAY_STOP_XRVIEW,
                        isJa ? L"AURA\u753B\u9762\u914D\u4FE1\u3092\u505C\u6B62" : L"Stop AURA View Stream");
        }
        auto upd = HostUpdater::instance().snapshot();
        if (upd.update_available &&
            upd.phase != HostUpdatePhase::Downloading &&
            upd.phase != HostUpdatePhase::Verifying &&
            upd.phase != HostUpdatePhase::Installing) {
            std::wstring verW = utf8_to_wide(upd.latest_version);
            std::wstring lbl = isJa
                ? (L"\u30A2\u30C3\u30D7\u30C7\u30FC\u30C8 v" + verW + L" \u3092\u30A4\u30F3\u30B9\u30C8\u30FC\u30EB")
                : (L"Install Update v" + verW);
            AppendMenuW(menu, MF_STRING, ID_TRAY_UPDATE_HOST, lbl.c_str());
        } else {
            std::wstring lbl = isJa
                ? (std::wstring(L"\u30A2\u30C3\u30D7\u30C7\u30FC\u30C8\u3092\u78BA\u8A8D (v") + DESK2XR_HOST_VERSION_W + L")")
                : (std::wstring(L"Check for Updates (v") + DESK2XR_HOST_VERSION_W + L")");
            AppendMenuW(menu, MF_STRING, ID_TRAY_CHECK_UPDATE, lbl.c_str());
        }
        std::wstring openLogLbl = isJa ? L"\u8A3A\u65AD\u30ED\u30B0\u3092\u958B\u304F" : L"Open Diagnostic Log";
        AppendMenuW(menu, MF_STRING, ID_TRAY_OPEN_LOG, openLogLbl.c_str());
        std::wstring allowLockLbl = isJa
            ? L"XR\u304B\u3089\u306E\u30ED\u30C3\u30AF\u753B\u9762\u30FB" L"UAC\u64CD\u4F5C\u3092\u8A31\u53EF"
            : L"Allow Lock Screen & UAC Control from XR";
        AppendMenuW(menu, MF_STRING | (m_srv.allow_lock_screen_input() ? MF_CHECKED : 0),
                    ID_TRAY_ALLOW_LOCK, allowLockLbl.c_str());
        std::wstring relayNotifLbl = isJa
            ? L"PC\u306E\u901A\u77E5\u3092XR\u3078\u8EE2\u9001"
            : L"Forward PC Notifications to XR";
        AppendMenuW(menu, MF_STRING | (m_srv.relay_notifications() ? MF_CHECKED : 0),
                    ID_TRAY_RELAY_NOTIF, relayNotifLbl.c_str());
        {
            auto ts = m_srv.tailscale_status();
            std::wstring tsLbl;
            if (ts.mode == "os_tailscale" && !ts.tailscale_ip.empty()) {
                tsLbl = (isJa ? L"Tailscale: OS\u63A5\u7D9A\u4E2D (" : L"Tailscale: OS Connected (")
                    + utf8_to_wide(ts.tailscale_ip) + L")";
                AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, tsLbl.c_str());
            } else {
                tsLbl = isJa ? L"Tailscale \u30EA\u30E2\u30FC\u30C8\u63A5\u7D9A (\u5185\u8535)" : L"Tailscale Remote Access (Built-in)";
                if (ts.enabled && ts.backend_state == "Running" && !ts.tailscale_ip.empty()) {
                    tsLbl += L" [" + utf8_to_wide(ts.tailscale_ip) + L"]";
                }
                AppendMenuW(menu, MF_STRING | (ts.enabled ? MF_CHECKED : 0), ID_TRAY_TS_TOGGLE, tsLbl.c_str());
                if (ts.enabled && ts.backend_state == "NeedsLogin") {
                    AppendMenuW(menu, MF_STRING, ID_TRAY_TS_LOGIN,
                                isJa ? L"Tailscale \u306B\u30ED\u30B0\u30A4\u30F3..." : L"Sign in to Tailscale...");
                } else if (ts.enabled && ts.backend_state == "Running") {
                    AppendMenuW(menu, MF_STRING, ID_TRAY_TS_LOGOUT,
                                isJa ? L"Tailscale \u304B\u3089\u30ED\u30B0\u30A2\u30A6\u30C8" : L"Sign out of Tailscale");
                }
            }
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(langSub), s.trayLanguage);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, s.trayExit);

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
        auto mkBtn = [&](UINT id) -> HWND {
            return CreateWindowExW(
                0, L"BUTTON", L"",
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                0, 0, 100, 32, m_hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), hInst, nullptr
            );
        };

        m_btnLang     = mkBtn(ID_BTN_LANG);
        m_btnRegen    = mkBtn(ID_BTN_REGEN_QR);
        m_btnQrBright = mkBtn(ID_BTN_QR_BRIGHT);
        m_btnInstall  = mkBtn(ID_BTN_INSTALL);
        m_btnVdd      = mkBtn(ID_BTN_VDD);
        m_btnHide     = mkBtn(ID_BTN_HIDE);
        m_btnExit     = mkBtn(ID_BTN_EXIT);
        m_btnCardNewQr = mkBtn(ID_BTN_CARD_NEW_QR);
        m_btnStopKb = CreateWindowExW(
            0, L"BUTTON", L"",
            WS_CHILD | BS_PUSHBUTTON,
            0, 0, 68, 26, m_hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_BTN_STOP_KB)), hInst, nullptr
        );
        m_btnUpdateHost = CreateWindowExW(
            0, L"BUTTON", L"",
            WS_CHILD | BS_PUSHBUTTON,
            0, 0, 108, 26, m_hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_BTN_UPDATE_HOST)), hInst, nullptr
        );
        PcKeyboardBridgeSession::set_host_gui_window(m_hwnd, m_btnStopKb, WM_DESK2XR_KB_STATE);
        HostUpdater::instance().set_gui_notify_window(m_hwnd, WM_DESK2XR_UPDATE_STATE);
        refresh_fonts_and_labels();
        layout_controls();
    }

    bool should_show_update_banner(const HostUpdateSnapshot& upd) const {
        return upd.update_available ||
               upd.phase == HostUpdatePhase::Downloading ||
               upd.phase == HostUpdatePhase::Verifying ||
               upd.phase == HostUpdatePhase::Installing ||
               (upd.phase == HostUpdatePhase::Error && (m_manualUpdateFeedback || !upd.latest_version.empty()));
    }

    void update_host_updater_controls() {
        auto upd = HostUpdater::instance().snapshot();
        bool showBtn = upd.update_available &&
            upd.phase != HostUpdatePhase::Downloading &&
            upd.phase != HostUpdatePhase::Verifying &&
            upd.phase != HostUpdatePhase::Installing;
        if (m_btnUpdateHost) {
            bool isJa = (active_lang() == "ja");
            SetWindowTextW(m_btnUpdateHost, isJa ? L"\u4ECA\u3059\u3050\u66F4\u65B0" : L"Update Now");
            ShowWindow(m_btnUpdateHost, showBtn ? SW_SHOW : SW_HIDE);
        }
        if (m_hwnd) {
            RECT rc{};
            GetClientRect(m_hwnd, &rc);
            int cw = rc.right - rc.left;
            int ch = rc.bottom - rc.top;
            int pad = scale_px(16);
            int btnH = scale_px(32);
            int gap = scale_px(8);
            int row2Y = ch - pad - btnH;
            int row1Y = row2Y - gap - btnH;
            bool kbActive = PcKeyboardBridgeSession::is_session_active();
            int kbBarH = scale_px(38);
            int barTop = kbActive ? (row1Y - gap - kbBarH) : row1Y;
            int updBarH = scale_px(38);
            int updBarY = barTop - gap - updBarH;
            if (m_btnUpdateHost) {
                int uBtnW = scale_px(98);
                int uBtnH = scale_px(26);
                MoveWindow(m_btnUpdateHost, cw - pad - scale_px(8) - uBtnW, updBarY + (updBarH - uBtnH) / 2, uBtnW, uBtnH, TRUE);
            }
        }
    }

    void update_kb_relay_controls() {
        bool uhidOn = false;
        bool kbOn = PcKeyboardBridgeSession::is_session_active(&uhidOn);
        const wchar_t* lbl = nullptr;
        const wchar_t* stopLbl = nullptr;
        PcKeyboardBridgeSession::get_relay_labels(active_lang(), uhidOn, lbl, stopLbl);
        if (m_btnStopKb) {
            SetWindowTextW(m_btnStopKb, stopLbl);
            ShowWindow(m_btnStopKb, kbOn ? SW_SHOW : SW_HIDE);
        }
    }

    void update_qr_card_controls() {
        bool showQr = !m_srv.has_paired_clients() || m_forceShowQr;
        if (m_btnCardNewQr) {
            ShowWindow(m_btnCardNewQr, showQr ? SW_HIDE : SW_SHOW);
        }
    }

    void issue_and_show_new_qr(bool showToast) {
        const HostStrings& s = active_strings();
        m_srv.regenerate_one_time_key();
        m_justPairedNotice = false;
        m_forceShowQr = true;
        if (m_btnRegen) SetWindowTextW(m_btnRegen, s.btnRegenQr);
        update_qr_card_controls();
        m_toastMsg = showToast ? s.toastQrIssued : L"";
        rebuild_qr();
        if (m_hwnd) {
            ShowWindow(m_hwnd, SW_SHOWNORMAL);
            SetForegroundWindow(m_hwnd);
        }
    }

    void refresh_fonts_and_labels() {
        std::string lang = active_lang();
        const HostStrings& s = get_host_strings(lang);
        const wchar_t* fontName = pick_host_font_family(lang);

        if (m_hFontTitle) DeleteObject(m_hFontTitle);
        if (m_hFontBody) DeleteObject(m_hFontBody);
        m_hFontTitle = CreateFontW(-scale_px(18), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, fontName);
        m_hFontBody = CreateFontW(-scale_px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, fontName);

        HWND btns[] = { m_btnLang, m_btnRegen, m_btnQrBright, m_btnInstall, m_btnVdd, m_btnHide, m_btnExit, m_btnCardNewQr, m_btnStopKb, m_btnUpdateHost };
        for (HWND b : btns) {
            if (b) SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(m_hFontBody), TRUE);
        }

        if (m_btnLang) {
            std::wstring langLabel = std::wstring(host_lang_autonym(lang)) + L" \u25BE";
            SetWindowTextW(m_btnLang, langLabel.c_str());
        }
        if (m_btnRegen) {
            bool showQr = !m_srv.has_paired_clients() || m_forceShowQr;
            SetWindowTextW(m_btnRegen, showQr ? s.btnRegenQr : s.btnAddDevice);
        }
        if (m_btnQrBright) {
            const wchar_t* lbl = (m_qrBrightness == 1) ? s.btnQrExtraDim : (m_qrBrightness == 2 ? s.btnQrStd : s.btnQrDim);
            SetWindowTextW(m_btnQrBright, lbl);
        }
        if (m_btnInstall) {
            if (is_running_from_install_dir()) {
                SetWindowTextW(m_btnInstall, is_autostart_enabled() ? s.btnAutostartOn : s.btnAutostartOff);
            } else {
                SetWindowTextW(m_btnInstall, s.btnInstall);
            }
        }
        if (m_btnVdd) {
            SetWindowTextW(m_btnVdd, m_srv.is_vdd_installed() ? s.btnVddInstalled : s.btnVddInstall);
        }
        if (m_btnHide) SetWindowTextW(m_btnHide, s.btnHideTray);
        if (m_btnExit) SetWindowTextW(m_btnExit, s.btnExit);
        if (m_btnCardNewQr) SetWindowTextW(m_btnCardNewQr, s.trayRegenQr);
        update_qr_card_controls();
        update_kb_relay_controls();
        update_host_updater_controls();
        if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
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

        if (m_btnLang) {
            int langW = scale_px(148);
            int langH = scale_px(26);
            MoveWindow(m_btnLang, cw - pad - langW, scale_px(11), langW, langH, TRUE);
        }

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

        if (m_btnCardNewQr) {
            int cardPad = scale_px(18);
            int cardY = scale_px(92);
            int cardW = cw - cardPad * 2;
            int cardH = scale_px(292);
            MoveWindow(m_btnCardNewQr, cardPad + scale_px(18), cardY + cardH - scale_px(46), cardW - scale_px(36), scale_px(34), TRUE);
        }
        int kbBarH = scale_px(38);
        int kbBarY = row1Y - gap - kbBarH;
        if (m_btnStopKb) {
            int stopW = scale_px(68);
            int stopH = scale_px(26);
            MoveWindow(m_btnStopKb, cw - pad - scale_px(8) - stopW, kbBarY + (kbBarH - stopH) / 2, stopW, stopH, TRUE);
        }
        update_qr_card_controls();
        update_kb_relay_controls();
        update_host_updater_controls();
    }

    void on_paint() {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(m_hwnd, &ps);
        RECT rc{};
        GetClientRect(m_hwnd, &rc);
        int cw = rc.right - rc.left;
        int ch = rc.bottom - rc.top;

        std::string lang = active_lang();
        const HostStrings& s = get_host_strings(lang);
        const wchar_t* fontName = pick_host_font_family(lang);

        Gdiplus::Bitmap backBuf(cw, ch, PixelFormat32bppARGB);
        Gdiplus::Graphics g(&backBuf);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
        g.Clear(Gdiplus::Color(255, 15, 23, 42));

        Gdiplus::FontFamily ff(fontName);
        Gdiplus::Font titleFont(&ff, static_cast<Gdiplus::REAL>(scale_px(18)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font subFont(&ff, static_cast<Gdiplus::REAL>(scale_px(12)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font badgeFont(&ff, static_cast<Gdiplus::REAL>(scale_px(12)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

        Gdiplus::SolidBrush whiteBrush(Gdiplus::Color(255, 248, 250, 252));
        Gdiplus::SolidBrush slateBrush(Gdiplus::Color(255, 148, 163, 184));
        Gdiplus::SolidBrush cyanBrush(Gdiplus::Color(255, 56, 189, 248));

        int pad = scale_px(18);
        std::wstring headerTitle = std::wstring(L"Desk2XR Host v") + DESK2XR_HOST_VERSION_W;
        g.DrawString(headerTitle.c_str(), -1, &titleFont, Gdiplus::PointF(static_cast<float>(pad), static_cast<float>(scale_px(12))), &whiteBrush);

        bool paired = m_srv.has_paired_clients();
        size_t streams = m_srv.active_stream_count();
        std::wstring statusStr;
        Gdiplus::Color badgeCol(255, 51, 65, 85);
        if (streams > 0) {
            statusStr = std::wstring(s.statusStreamingPrefix) + std::to_wstring(streams) + s.statusStreamingSuffix;
            badgeCol = Gdiplus::Color(255, 2, 132, 199);
        } else if (m_justPairedNotice && !m_srv.last_paired_device().empty()) {
            statusStr = std::wstring(s.statusPairedDevicePrefix) + utf8_to_wide(m_srv.last_paired_device());
            badgeCol = Gdiplus::Color(255, 13, 148, 136);
        } else if (paired) {
            statusStr = s.statusPairedIdle;
            badgeCol = Gdiplus::Color(255, 15, 118, 110);
        } else {
            statusStr = s.statusWaitingFirstPair;
            badgeCol = Gdiplus::Color(255, 217, 119, 6);
        }

        Gdiplus::SolidBrush badgeBg(badgeCol);
        int badgeY = scale_px(44);
        int badgeH = scale_px(26);
        g.FillRectangle(&badgeBg, pad, badgeY, cw - pad * 2, badgeH);
        g.DrawString(statusStr.c_str(), -1, &badgeFont, Gdiplus::PointF(static_cast<float>(pad + scale_px(10)), static_cast<float>(badgeY + scale_px(5))), &whiteBrush);

        bool showQr = !paired || m_forceShowQr;
        float textW = static_cast<float>(cw - pad * 2);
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

            int infoY = qrCardY + qrCardSize + scale_px(10);
            Gdiplus::RectF guideRect(static_cast<float>(pad), static_cast<float>(infoY), textW, static_cast<float>(scale_px(44)));
            g.DrawString(s.qrScanGuide, -1, &subFont, guideRect, nullptr, &whiteBrush);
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
            const wchar_t* okHead = (streams > 0) ? s.pairedStreamingHead : s.pairedReadyHead;
            g.DrawString(okHead, -1, &titleFont, Gdiplus::PointF(static_cast<float>(tx), static_cast<float>(ty)), &whiteBrush);

            std::wstring devName = m_srv.last_paired_device().empty() ? std::wstring(s.pairedDefaultDevice) : utf8_to_wide(m_srv.last_paired_device());
            std::wstring devLine = std::wstring(s.pairedDevicePrefix) + devName;
            g.DrawString(devLine.c_str(), -1, &badgeFont, Gdiplus::PointF(static_cast<float>(tx), static_cast<float>(ty + scale_px(38))), &cyanBrush);

            Gdiplus::RectF stepsRect(
                static_cast<float>(tx),
                static_cast<float>(ty + scale_px(76)),
                static_cast<float>(cardW - scale_px(36)),
                static_cast<float>(cardH - scale_px(96))
            );
            g.DrawString(s.pairedNextSteps, -1, &subFont, stepsRect, nullptr, &whiteBrush);
        }

        int infoY = scale_px(372);

        auto addrs = get_local_ipv4_addresses();
        std::wstring ipText = addrs.empty() ? std::wstring(s.ipNone) : utf8_to_wide(addrs[0]);
        if (addrs.size() > 1) {
            ipText += std::wstring(s.ipMorePrefix) + std::to_wstring(addrs.size() - 1) + s.ipMoreSuffix;
        }
        std::wstring fallback = std::wstring(s.lblPcName) + utf8_to_wide(m_srv.server_name()) +
                                L"  |  IP: " + ipText + L":" + std::to_wstring(m_srv.tcp_port()) +
                                L"\n" + s.lblManualPin + utf8_to_wide(m_srv.pairing_pin()) +
                                L"  |  " + s.lblVdd + (m_srv.is_vdd_installed() ? s.vddInstalledShort : s.vddOptionalShort);
        Gdiplus::RectF fallbackRect(static_cast<float>(pad), static_cast<float>(infoY + scale_px(40)), textW, static_cast<float>(scale_px(40)));
        g.DrawString(fallback.c_str(), -1, &subFont, fallbackRect, nullptr, &slateBrush);

        if (!m_toastMsg.empty()) {
            Gdiplus::RectF toastRect(static_cast<float>(pad), static_cast<float>(infoY + scale_px(82)), textW, static_cast<float>(scale_px(24)));
            g.DrawString(m_toastMsg.c_str(), -1, &subFont, toastRect, nullptr, &cyanBrush);
        }

        bool kbUhid = false;
        bool kbActive = PcKeyboardBridgeSession::is_session_active(&kbUhid);
        int ctrlPad = scale_px(16);
        int btnH = scale_px(32);
        int gap = scale_px(8);
        int row2Y = ch - ctrlPad - btnH;
        int row1Y = row2Y - gap - btnH;
        int kbBarH = scale_px(38);
        int kbBarY = row1Y - gap - kbBarH;

        if (kbActive) {
            int kbBarW = cw - ctrlPad * 2;

            Gdiplus::SolidBrush kbBg(Gdiplus::Color(255, 17, 24, 39));
            Gdiplus::Pen kbBorder(Gdiplus::Color(255, 16, 185, 129), 1.5f);
            g.FillRectangle(&kbBg, ctrlPad, kbBarY, kbBarW, kbBarH);
            g.DrawRectangle(&kbBorder, static_cast<float>(ctrlPad), static_cast<float>(kbBarY),
                            static_cast<float>(kbBarW), static_cast<float>(kbBarH));

            int dotSz = scale_px(8);
            int dotX = ctrlPad + scale_px(12);
            int dotY = kbBarY + (kbBarH - dotSz) / 2;
            Gdiplus::SolidBrush dotBrush(Gdiplus::Color(255, 16, 185, 129));
            g.FillEllipse(&dotBrush, dotX, dotY, dotSz, dotSz);

            const wchar_t* kbLbl = nullptr;
            const wchar_t* stopLbl = nullptr;
            PcKeyboardBridgeSession::get_relay_labels(lang, kbUhid, kbLbl, stopLbl);
            int stopW = scale_px(68);
            float txtX = static_cast<float>(dotX + dotSz + scale_px(8));
            float txtMaxX = static_cast<float>(cw - ctrlPad - scale_px(14) - stopW);
            Gdiplus::StringFormat sfKb;
            sfKb.SetAlignment(Gdiplus::StringAlignmentNear);
            sfKb.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            sfKb.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
            Gdiplus::RectF kbTxtRc(txtX, static_cast<float>(kbBarY),
                                  std::max(10.0f, txtMaxX - txtX), static_cast<float>(kbBarH));
            g.DrawString(kbLbl, -1, &badgeFont, kbTxtRc, &sfKb, &whiteBrush);
        }

        auto upd = HostUpdater::instance().snapshot();
        if (should_show_update_banner(upd)) {
            int updBarH = scale_px(38);
            int updBarY = (kbActive ? kbBarY : row1Y) - gap - updBarH;
            int updBarW = cw - ctrlPad * 2;
            Gdiplus::Color updBorderCol = (upd.phase == HostUpdatePhase::Error)
                ? Gdiplus::Color(255, 239, 68, 68)
                : Gdiplus::Color(255, 56, 189, 248);
            Gdiplus::SolidBrush updBg(Gdiplus::Color(255, 17, 28, 45));
            Gdiplus::Pen updBorder(updBorderCol, 1.5f);
            g.FillRectangle(&updBg, ctrlPad, updBarY, updBarW, updBarH);
            g.DrawRectangle(&updBorder, static_cast<float>(ctrlPad), static_cast<float>(updBarY),
                            static_cast<float>(updBarW), static_cast<float>(updBarH));

            bool isJa = (lang == "ja");
            std::wstring verW = utf8_to_wide(upd.latest_version);
            std::wstring updText;
            if (upd.phase == HostUpdatePhase::Downloading) {
                updText = isJa
                    ? (L"v" + verW + L" \u3092\u30C0\u30A6\u30F3\u30ED\u30FC\u30C9\u4E2D... (" + std::to_wstring(upd.progress_pct) + L"%)")
                    : (L"Downloading update v" + verW + L"... (" + std::to_wstring(upd.progress_pct) + L"%)");
            } else if (upd.phase == HostUpdatePhase::Verifying) {
                updText = isJa ? L"\u30D5\u30A1\u30A4\u30EB\u7F72\u540D\u30FBSHA-256 \u3092\u691C\u8A3C\u4E2D..." : L"Verifying SHA-256 checksum...";
            } else if (upd.phase == HostUpdatePhase::Installing) {
                updText = isJa ? L"\u30A4\u30F3\u30B9\u30C8\u30FC\u30E9\u30FC\u3092\u8D77\u52D5\u4E2D\u3067\u3059 (UAC \u304C\u51FA\u305F\u3089\u300C\u306F\u3044\u300D\u3092\u62BC\u3057\u3066\u304F\u3060\u3055\u3044)..." : L"Launching installer (approve UAC if prompted)...";
            } else if (upd.phase == HostUpdatePhase::Error) {
                std::wstring errW = utf8_to_wide(upd.last_error);
                updText = isJa ? (L"\u66F4\u65B0\u30A8\u30E9\u30FC: " + errW) : (L"Update error: " + errW);
            } else if (upd.last_error == "uac_cancelled") {
                updText = isJa ? (L"UAC \u304C\u30AD\u30E3\u30F3\u30BB\u30EB\u3055\u308C\u307E\u3057\u305F (v" + verW + L")") : (L"UAC cancelled - v" + verW + L" ready");
            } else {
                updText = isJa
                    ? (L"\u65B0\u3057\u3044\u30D0\u30FC\u30B8\u30E7\u30F3 v" + verW + L" \u304C\u3042\u308A\u307E\u3059")
                    : (L"Update available: v" + verW);
            }

            bool showBtn = upd.update_available &&
                upd.phase != HostUpdatePhase::Downloading &&
                upd.phase != HostUpdatePhase::Verifying &&
                upd.phase != HostUpdatePhase::Installing;
            int rightReserve = showBtn ? (scale_px(98) + scale_px(14)) : scale_px(12);
            Gdiplus::StringFormat sfUpd;
            sfUpd.SetAlignment(Gdiplus::StringAlignmentNear);
            sfUpd.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            sfUpd.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
            Gdiplus::RectF updRc(
                static_cast<float>(ctrlPad + scale_px(10)),
                static_cast<float>(updBarY),
                std::max(10.0f, static_cast<float>(cw - ctrlPad - rightReserve - (ctrlPad + scale_px(10)))),
                static_cast<float>(updBarH)
            );
            g.DrawString(updText.c_str(), -1, &badgeFont, updRc, &sfUpd, &whiteBrush);
        }

        Gdiplus::Graphics screenG(hdc);
        screenG.DrawImage(&backBuf, 0, 0);
        EndPaint(m_hwnd, &ps);
    }

    void handle_command(UINT id) {
        const HostStrings& s = active_strings();
        if (id == ID_LANG_AUTO) {
            m_srv.set_ui_lang("auto");
            m_toastMsg.clear();
            refresh_fonts_and_labels();
            return;
        }
        const auto& langs = supported_host_languages();
        if (id >= ID_LANG_FIRST && id < ID_LANG_FIRST + langs.size()) {
            m_srv.set_ui_lang(langs[id - ID_LANG_FIRST].code);
            m_toastMsg.clear();
            refresh_fonts_and_labels();
            return;
        }
        switch (id) {
            case ID_BTN_LANG: {
                if (m_btnLang) {
                    RECT br{};
                    GetWindowRect(m_btnLang, &br);
                    HMENU sub = build_language_submenu();
                    SetForegroundWindow(m_hwnd);
                    TrackPopupMenu(sub, TPM_RIGHTALIGN | TPM_TOPALIGN, br.right, br.bottom, 0, m_hwnd, nullptr);
                    DestroyMenu(sub);
                }
                break;
            }
            case ID_TRAY_OPEN:
                if (!IsWindowVisible(m_hwnd)) {
                    issue_and_show_new_qr(false);
                } else {
                    ShowWindow(m_hwnd, SW_SHOWNORMAL);
                    SetForegroundWindow(m_hwnd);
                }
                break;
            case ID_TRAY_REGEN_QR:
            case ID_BTN_REGEN_QR:
            case ID_BTN_CARD_NEW_QR:
                issue_and_show_new_qr(true);
                break;
            case ID_BTN_QR_BRIGHT:
                m_qrBrightness = (m_qrBrightness + 1) % 3;
                if (m_btnQrBright) {
                    const wchar_t* lbl = (m_qrBrightness == 1) ? s.btnQrExtraDim : (m_qrBrightness == 2 ? s.btnQrStd : s.btnQrDim);
                    SetWindowTextW(m_btnQrBright, lbl);
                }
                InvalidateRect(m_hwnd, nullptr, FALSE);
                break;
            case ID_TRAY_AUTOSTART:
                set_autostart_enabled(!is_autostart_enabled());
                if (m_btnInstall && is_running_from_install_dir()) {
                    SetWindowTextW(m_btnInstall, is_autostart_enabled() ? s.btnAutostartOn : s.btnAutostartOff);
                }
                break;
            case ID_BTN_INSTALL: {
                if (is_running_from_install_dir()) {
                    bool next = !is_autostart_enabled();
                    set_autostart_enabled(next);
                    SetWindowTextW(m_btnInstall, next ? s.btnAutostartOn : s.btnAutostartOff);
                    m_toastMsg = next ? s.toastAutostartOn : s.toastAutostartOff;
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                } else {
                    std::wstring msg;
                    if (install_host_to_local_appdata(true, msg, &s)) {
                        SetWindowTextW(m_btnInstall, s.btnAutostartOn);
                    }
                    m_toastMsg = msg;
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                }
                break;
            }
            case ID_BTN_VDD: {
                if (m_srv.is_vdd_installed()) {
                    m_toastMsg = s.toastVddAlready;
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                } else if (is_native_os_arm64()) {
                    m_toastMsg = (active_lang().rfind("ja", 0) == 0)
                        ? L"Windows 11 ARM64\u306E\u30C9\u30E9\u30A4\u30D0\u7F72\u540D\u5236\u9650\uFF08WHQL\u5FC5\u9808\uFF09\u306B\u3088\u308A\u73FE\u5728MttVDD\u306F\u5C0E\u5165\u3067\u304D\u307E\u305B\u3093"
                        : L"MttVDD is currently blocked on Windows 11 ARM64 due to WHQL driver signing limits";
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                } else {
                    std::wstring curExe = get_current_exe_path_w();
                    size_t sl = curExe.find_last_of(L"\\/");
                    std::wstring dir = (sl != std::wstring::npos) ? curExe.substr(0, sl) : L".";
                    std::wstring ps1 = dir + L"\\Update-VirtualDisplayDriver.ps1";
                    if (GetFileAttributesW(ps1.c_str()) != INVALID_FILE_ATTRIBUTES) {
                        std::wstring args = L"-NoProfile -ExecutionPolicy Bypass -File \"" + ps1 + L"\"";
                        ShellExecuteW(m_hwnd, L"open", L"powershell.exe", args.c_str(), dir.c_str(), SW_SHOWNORMAL);
                        m_toastMsg = s.toastVddScriptStarted;
                    } else {
                        ShellExecuteW(m_hwnd, L"open", L"https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest", nullptr, nullptr, SW_SHOWNORMAL);
                        m_toastMsg = s.toastVddWebOpened;
                    }
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                }
                break;
            }
            case ID_TRAY_RESTORE_MON:
                m_srv.force_restore_displays();
                break;
            case ID_BTN_STOP_KB:
            case ID_TRAY_STOP_KB:
                PcKeyboardBridgeSession::request_stop_from_host();
                update_kb_relay_controls();
                InvalidateRect(m_hwnd, nullptr, FALSE);
                break;
            case ID_TRAY_SHOW_XRVIEW:
                m_srv.show_xr_view_preview();
                break;
            case ID_TRAY_STOP_XRVIEW:
                m_srv.stop_xr_view_stream();
                break;
            case ID_BTN_UPDATE_HOST:
            case ID_TRAY_UPDATE_HOST:
                m_manualUpdateFeedback = true;
                HostUpdater::instance().start_apply_update_async();
                update_host_updater_controls();
                if (m_hwnd) {
                    ShowWindow(m_hwnd, SW_SHOWNORMAL);
                    SetForegroundWindow(m_hwnd);
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                }
                break;
            case ID_TRAY_CHECK_UPDATE: {
                m_manualUpdateFeedback = true;
                bool isJa = (active_lang() == "ja");
                m_toastMsg = isJa ? L"\u30A2\u30C3\u30D7\u30C7\u30FC\u30C8\u3092\u78BA\u8A8D\u4E2D..." : L"Checking for updates...";
                if (m_hwnd) {
                    ShowWindow(m_hwnd, SW_SHOWNORMAL);
                    SetForegroundWindow(m_hwnd);
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                }
                HWND hw = m_hwnd;
                std::thread([hw]() {
                    HostUpdater::instance().check_now_blocking(8000);
                    if (hw && IsWindow(hw)) {
                        PostMessageW(hw, WM_DESK2XR_UPDATE_STATE, 1, 0);
                    }
                }).detach();
                break;
            }
            case ID_BTN_HIDE:
                ShowWindow(m_hwnd, SW_HIDE);
                break;
            case ID_TRAY_OPEN_LOG: {
                std::wstring logPath = HostLogger::instance().log_path_w();
                if (!logPath.empty()) {
                    std::wstring quoted = L"\"" + logPath + L"\"";
                    ShellExecuteW(m_hwnd, L"open", L"notepad.exe", quoted.c_str(), nullptr, SW_SHOWNORMAL);
                }
                break;
            }
            case ID_TRAY_ALLOW_LOCK: {
                m_srv.set_allow_lock_screen_input(!m_srv.allow_lock_screen_input());
                break;
            }
            case ID_TRAY_RELAY_NOTIF: {
                m_srv.set_relay_notifications(!m_srv.relay_notifications());
                break;
            }
            case ID_TRAY_TS_TOGGLE: {
                bool next = !m_srv.tailscale_enabled();
                m_srv.set_tailscale_enabled(next);
                bool isJa = (active_lang() == "ja");
                m_toastMsg = next
                    ? (isJa ? L"Tailscale \u30EA\u30E2\u30FC\u30C8\u63A5\u7D9A\u3092\u6709\u52B9\u5316\u3057\u307E\u3057\u305F" : L"Built-in Tailscale enabled")
                    : (isJa ? L"Tailscale \u30EA\u30E2\u30FC\u30C8\u63A5\u7D9A\u3092\u7121\u52B9\u5316\u3057\u307E\u3057\u305F" : L"Built-in Tailscale disabled");
                InvalidateRect(m_hwnd, nullptr, FALSE);
                break;
            }
            case ID_TRAY_TS_LOGIN: {
                HWND hw = m_hwnd;
                std::thread([this, hw]() {
                    std::string authUrl, err;
                    if (m_srv.trigger_tailscale_login(authUrl, err) && !authUrl.empty()) {
                        std::wstring urlW = utf8_to_wide(authUrl);
                        ShellExecuteW(hw, L"open", urlW.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    }
                }).detach();
                break;
            }
            case ID_TRAY_TS_LOGOUT: {
                std::thread([this]() {
                    std::string err;
                    m_srv.trigger_tailscale_logout(err);
                }).detach();
                break;
            }
            case ID_TRAY_EXIT:
            case ID_BTN_EXIT:
                DestroyWindow(m_hwnd);
                break;
        }
    }

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        Desk2XRHostGui* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            self = reinterpret_cast<Desk2XRHostGui*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->m_hwnd = hwnd;
        } else {
            self = reinterpret_cast<Desk2XRHostGui*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (!self) return DefWindowProcW(hwnd, msg, wParam, lParam);

        switch (msg) {
            case WM_CREATE: {
                int w = self->scale_px(500);
                int h = self->scale_px(684);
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
                        const HostStrings& s = self->active_strings();
                        SetWindowTextW(self->m_btnVdd, self->m_srv.is_vdd_installed() ? s.btnVddInstalled : s.btnVddInstall);
                    }
                    self->update_kb_relay_controls();
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_DESK2XR_KB_STATE:
                self->update_kb_relay_controls();
                self->update_host_updater_controls();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_DESK2XR_UPDATE_STATE: {
                if (wParam == 1) {
                    auto u = HostUpdater::instance().snapshot();
                    bool isJa = (self->active_lang() == "ja");
                    if (!u.update_available && u.phase == HostUpdatePhase::Idle) {
                        self->m_toastMsg = isJa
                            ? (std::wstring(L"\u6700\u65B0\u30D0\u30FC\u30B8\u30E7\u30F3 (v") + DESK2XR_HOST_VERSION_W + L") \u3067\u3059")
                            : (std::wstring(L"Already up to date (v") + DESK2XR_HOST_VERSION_W + L")");
                    } else if (u.update_available) {
                        self->m_toastMsg.clear();
                    }
                }
                self->update_host_updater_controls();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            case WM_COMMAND:
                self->handle_command(LOWORD(wParam));
                return 0;
            case WM_DESK2XR_PAIRED: {
                const HostStrings& s = self->active_strings();
                self->m_justPairedNotice = true;
                self->m_forceShowQr = false;
                self->m_toastMsg = s.toastPairedSuccess;
                if (self->m_btnRegen) SetWindowTextW(self->m_btnRegen, s.btnAddDevice);
                self->update_qr_card_controls();
                MessageBeep(MB_OK);
                self->rebuild_qr();
                return 0;
            }
            case WM_DESK2XR_SHOW_EXIST:
                self->issue_and_show_new_qr(false);
                return 0;
            case WM_DESK2XR_TRAY:
                if (lParam == WM_LBUTTONUP || lParam == WM_LBUTTONDBLCLK) {
                    if (!IsWindowVisible(hwnd)) {
                        self->issue_and_show_new_qr(false);
                    } else {
                        ShowWindow(hwnd, SW_SHOWNORMAL);
                        SetForegroundWindow(hwnd);
                    }
                } else if (lParam == WM_RBUTTONUP) {
                    self->show_tray_menu();
                }
                return 0;
            case WM_QUERYENDSESSION:
                self->m_srv.notify_system_session_ending(true, false);
                return TRUE;
            case WM_ENDSESSION:
                self->m_srv.notify_system_session_ending(false, wParam != FALSE);
                return 0;
            case WM_CLOSE:
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            case WM_DESTROY:
                HostUpdater::instance().set_gui_notify_window(nullptr, 0);
                PcKeyboardBridgeSession::set_host_gui_window(nullptr, nullptr, 0);
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    Desk2XRHostServer& m_srv;
    bool m_startMinimized = false;
    HWND m_hwnd = nullptr;
    HWND m_btnLang = nullptr;
    HWND m_btnRegen = nullptr;
    HWND m_btnQrBright = nullptr;
    HWND m_btnInstall = nullptr;
    HWND m_btnVdd = nullptr;
    HWND m_btnHide = nullptr;
    HWND m_btnExit = nullptr;
    HWND m_btnCardNewQr = nullptr;
    HWND m_btnStopKb = nullptr;
    HWND m_btnUpdateHost = nullptr;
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
    bool m_forceShowQr = true;
    bool m_manualUpdateFeedback = false;
    std::wstring m_toastMsg;
};

} // namespace desk2xr
