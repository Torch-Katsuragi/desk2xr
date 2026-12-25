#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "sources.hpp"
#include "sys_bridge_win.hpp"
#include "blackout_cursor_win.hpp"
#include "logger_win.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

inline bool is_windows_build_19041_or_later() {
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) return false;
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"));
    if (!fn) return false;
    OSVERSIONINFOW ovi{};
    ovi.dwOSVersionInfoSize = sizeof(ovi);
    if (fn(&ovi) != 0) return false;
    return (ovi.dwMajorVersion > 10) ||
           (ovi.dwMajorVersion == 10 && ovi.dwBuildNumber >= 19041);
}

inline bool is_secure_desktop_for_blackout() {
    HDESK hd = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (hd) {
        wchar_t deskName[128]{};
        DWORD needed = 0;
        bool nonDefault = GetUserObjectInformationW(hd, UOI_NAME, deskName, sizeof(deskName), &needed) &&
                          (_wcsicmp(deskName, L"Default") != 0);
        CloseDesktop(hd);
        if (nonDefault) return true;
    } else if (GetLastError() == ERROR_ACCESS_DENIED) {
        return true;
    }
    HWND fg = GetForegroundWindow();
    if (fg) {
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        if (pid != 0) {
            HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (hProc) {
                wchar_t exePath[MAX_PATH * 2]{};
                DWORD cch = ARRAYSIZE(exePath);
                bool lockProc = false;
                if (QueryFullProcessImageNameW(hProc, 0, exePath, &cch)) {
                    const wchar_t* base = std::wcsrchr(exePath, L'\\');
                    base = base ? (base + 1) : exePath;
                    lockProc = (_wcsicmp(base, L"LockApp.exe") == 0 ||
                                _wcsicmp(base, L"LogonUI.exe") == 0);
                }
                CloseHandle(hProc);
                if (lockProc) return true;
            }
        }
    }
    return false;
}

inline std::wstring blackout_helper_ready_event_name(DWORD pid) {
    return L"Local\\Desk2XRBlackoutReady_" + std::to_wstring(pid);
}

inline std::wstring blackout_helper_stop_event_name(DWORD pid) {
    return L"Local\\Desk2XRBlackoutStop_" + std::to_wstring(pid);
}

inline std::wstring blackout_helper_exited_event_name(DWORD pid) {
    return L"Local\\Desk2XRBlackoutExited_" + std::to_wstring(pid);
}

inline LRESULT CALLBACK blackout_overlay_wnd_proc(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEACTIVATE) {
        return MA_NOACTIVATE;
    }
    if (msg == WM_ERASEBKGND) {
        return 1;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hw, &ps);
        RECT rc{};
        GetClientRect(hw, &rc);
        HBRUSH black = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        FillRect(hdc, &rc, black);
        EndPaint(hw, &ps);
        return 0;
    }
    return DefWindowProcW(hw, msg, wp, lp);
}

inline HWND create_blackout_hwnd_best_band(
    DWORD exStyle,
    const wchar_t* clsName,
    DWORD style,
    int x, int y, int w, int h,
    HINSTANCE hInst,
    bool tryBand2,
    DWORD& outBand,
    std::string* outErr = nullptr
) {
    outBand = 0;
    constexpr DWORD kWdaExcludeFromCapture = 0x00000011u;
    using PFN_CreateWindowInBand = HWND(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID, DWORD);
    using PFN_GetWindowBand = BOOL(WINAPI*)(HWND, DWORD*);
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    auto pCreateBand = u32 ? reinterpret_cast<PFN_CreateWindowInBand>(GetProcAddress(u32, "CreateWindowInBand")) : nullptr;
    auto pGetBand = u32 ? reinterpret_cast<PFN_GetWindowBand>(GetProcAddress(u32, "GetWindowBand")) : nullptr;

    auto verifyAndShow = [&](HWND hw, DWORD fallbackBand) -> HWND {
        if (!hw) return nullptr;
        SetLayeredWindowAttributes(hw, 0, 255, LWA_ALPHA);
        if (!SetWindowDisplayAffinity(hw, kWdaExcludeFromCapture)) {
            if (outErr) *outErr = "exclude_from_capture_failed";
            DestroyWindow(hw);
            return nullptr;
        }
        DWORD actualAff = 0;
        if (!GetWindowDisplayAffinity(hw, &actualAff) || actualAff != kWdaExcludeFromCapture) {
            if (outErr) *outErr = "exclude_from_capture_failed";
            DestroyWindow(hw);
            return nullptr;
        }
        DWORD actualBand = fallbackBand;
        if (pGetBand) {
            DWORD b = 0;
            if (pGetBand(hw, &b) && b != 0) actualBand = b;
        }
        outBand = actualBand;
        ShowWindow(hw, SW_SHOWNOACTIVATE);
        SetWindowPos(hw, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        return hw;
    };

    std::vector<DWORD> bands;
    if (pCreateBand) {
        if (tryBand2) bands.push_back(2u);
        bands.push_back(16u);
    }
    for (DWORD candBand : bands) {
        HWND hw = pCreateBand(exStyle, clsName, L"", style, x, y, w, h, nullptr, nullptr, hInst, nullptr, candBand);
        if (HWND okHw = verifyAndShow(hw, candBand)) {
            return okHw;
        }
    }

    HWND hwFallback = CreateWindowExW(exStyle, clsName, L"", style, x, y, w, h, nullptr, nullptr, hInst, nullptr);
    if (!hwFallback) {
        if (outErr && outErr->empty()) *outErr = "blackout_hwnd_create_failed";
        return nullptr;
    }
    return verifyAndShow(hwFallback, 1u);
}

inline int run_uiaccess_blackout_helper(DWORD hostPid) {
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (hostPid == 0) return 1;

    HANDLE hHost = OpenProcess(SYNCHRONIZE, FALSE, hostPid);
    HANDLE hStop = OpenEventW(SYNCHRONIZE, FALSE, blackout_helper_stop_event_name(hostPid).c_str());
    HANDLE hReady = OpenEventW(EVENT_MODIFY_STATE, FALSE, blackout_helper_ready_event_name(hostPid).c_str());
    HANDLE hExited = OpenEventW(EVENT_MODIFY_STATE, FALSE, blackout_helper_exited_event_name(hostPid).c_str());

    struct ExitSignalGuard {
        HANDLE hHostEv = nullptr;
        HANDLE hStopEv = nullptr;
        HANDLE hReadyEv = nullptr;
        HANDLE hExitedEv = nullptr;
        ~ExitSignalGuard() {
            if (hExitedEv) {
                SetEvent(hExitedEv);
                CloseHandle(hExitedEv);
            }
            if (hReadyEv) CloseHandle(hReadyEv);
            if (hStopEv) CloseHandle(hStopEv);
            if (hHostEv) CloseHandle(hHostEv);
        }
    } exitGuard{ hHost, hStop, hReady, hExited };

    if (!hHost) return 1;
    if (hStop && WaitForSingleObject(hStop, 0) == WAIT_OBJECT_0) return 0;

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW blkWc{};
    blkWc.cbSize = sizeof(blkWc);
    blkWc.lpfnWndProc = &blackout_overlay_wnd_proc;
    blkWc.hInstance = hInst;
    blkWc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    blkWc.lpszClassName = L"Desk2XRPhysicalBlackoutWnd";
    RegisterClassExW(&blkWc);

    struct HelperEntry {
        HWND hwnd = nullptr;
        RECT rect{};
    };
    struct HelperCtx {
        HWND ctrlHwnd = nullptr;
        std::vector<HelperEntry> hwnds;
        bool validBand2 = false;
    } ctx;

    auto destroyAll = [&]() {
        for (const auto& e : ctx.hwnds) {
            if (e.hwnd && IsWindow(e.hwnd)) DestroyWindow(e.hwnd);
        }
        ctx.hwnds.clear();
    };

    auto rebuildAll = [&]() -> bool {
        destroyAll();
        auto mons = enumerate_monitors();
        std::vector<MonitorSource> phys;
        for (const auto& m : mons) {
            if (!m.is_virtual) phys.push_back(m);
        }
        if (phys.empty()) return false;

        for (const auto& m : phys) {
            int w = std::max<int>(1, m.rect.right - m.rect.left);
            int h = std::max<int>(1, m.rect.bottom - m.rect.top);
            DWORD actualBand = 0;
            HWND hw = create_blackout_hwnd_best_band(
                WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
                L"Desk2XRPhysicalBlackoutWnd",
                WS_POPUP,
                m.rect.left, m.rect.top, w, h,
                hInst,
                true,
                actualBand
            );
            if (!hw || actualBand != 2u) {
                if (hw) DestroyWindow(hw);
                destroyAll();
                ctx.validBand2 = false;
                return false;
            }
            ctx.hwnds.push_back({ hw, m.rect });
        }
        ctx.validBand2 = true;
        return true;
    };

    auto refreshAll = [&]() {
        if (is_secure_desktop_for_blackout()) {
            for (const auto& e : ctx.hwnds) {
                if (e.hwnd && IsWindow(e.hwnd)) ShowWindow(e.hwnd, SW_HIDE);
            }
            return;
        }
        auto mons = enumerate_monitors();
        std::vector<RECT> physRects;
        for (const auto& m : mons) {
            if (!m.is_virtual) physRects.push_back(m.rect);
        }
        if (physRects.empty()) {
            if (ctx.ctrlHwnd) PostMessageW(ctx.ctrlHwnd, WM_CLOSE, 0, 0);
            return;
        }
        bool match = (physRects.size() == ctx.hwnds.size());
        if (match) {
            for (size_t i = 0; i < physRects.size(); ++i) {
                const RECT& a = physRects[i];
                const RECT& b = ctx.hwnds[i].rect;
                if (!IsWindow(ctx.hwnds[i].hwnd) ||
                    a.left != b.left || a.top != b.top || a.right != b.right || a.bottom != b.bottom) {
                    match = false;
                    break;
                }
            }
        }
        if (!match && !rebuildAll()) {
            if (ctx.ctrlHwnd) PostMessageW(ctx.ctrlHwnd, WM_CLOSE, 0, 0);
            return;
        }
        for (const auto& e : ctx.hwnds) {
            if (e.hwnd && IsWindow(e.hwnd)) {
                int w = std::max<int>(1, e.rect.right - e.rect.left);
                int h = std::max<int>(1, e.rect.bottom - e.rect.top);
                SetWindowPos(e.hwnd, HWND_TOPMOST, e.rect.left, e.rect.top, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            }
        }
    };

    static HelperCtx* g_helperCtx = nullptr;
    static auto* g_refreshFn = &refreshAll;
    static auto* g_destroyFn = &destroyAll;
    g_helperCtx = &ctx;

    WNDCLASSEXW ctrlWc{};
    ctrlWc.cbSize = sizeof(ctrlWc);
    ctrlWc.lpfnWndProc = [](HWND hw, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
        switch (msg) {
            case WM_TIMER:
                if (wp == 1 && g_refreshFn) (*g_refreshFn)();
                return 0;
            case WM_DISPLAYCHANGE:
                if (g_refreshFn) (*g_refreshFn)();
                return 0;
            case WM_CLOSE:
                DestroyWindow(hw);
                return 0;
            case WM_DESTROY:
                KillTimer(hw, 1);
                if (g_destroyFn) (*g_destroyFn)();
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(hw, msg, wp, lp);
    };
    ctrlWc.hInstance = hInst;
    ctrlWc.lpszClassName = L"Desk2XRUiAccessBlackoutCtrl";
    RegisterClassExW(&ctrlWc);

    ctx.ctrlHwnd = CreateWindowExW(
        0, ctrlWc.lpszClassName, L"Desk2XRUiAccessBlackoutCtrl", 0,
        0, 0, 0, 0, HWND_MESSAGE, nullptr, hInst, nullptr
    );
    if (!ctx.ctrlHwnd) {
        g_helperCtx = nullptr;
        return 1;
    }

    if (!rebuildAll()) {
        DestroyWindow(ctx.ctrlHwnd);
        g_helperCtx = nullptr;
        return 2;
    }

    if (hReady) SetEvent(hReady);
    SetTimer(ctx.ctrlHwnd, 1, 200, nullptr);

    HANDLE hLocalDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::thread watcher([&]() {
        std::vector<HANDLE> waitHandles;
        waitHandles.push_back(hHost);
        if (hStop) waitHandles.push_back(hStop);
        if (hLocalDone) waitHandles.push_back(hLocalDone);
        WaitForMultipleObjects(static_cast<DWORD>(waitHandles.size()), waitHandles.data(), FALSE, INFINITE);
        HWND target = ctx.ctrlHwnd;
        if (target && IsWindow(target)) {
            PostMessageW(target, WM_CLOSE, 0, 0);
        }
    });

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (hLocalDone) SetEvent(hLocalDone);
    if (watcher.joinable()) watcher.join();
    if (hLocalDone) CloseHandle(hLocalDone);
    destroyAll();
    g_helperCtx = nullptr;
    return ctx.validBand2 ? 0 : 2;
}

class ScreenToolsManager {
public:
    static ScreenToolsManager& instance() {
        static ScreenToolsManager mgr;
        return mgr;
    }

    ~ScreenToolsManager() { stop(); }

    void start() {
        std::unique_lock<std::mutex> lk(m_lifecycleMtx);
        if (m_started.load()) return;
        m_ready = false;
        m_stop.store(false);
        m_thread = std::thread(&ScreenToolsManager::ui_thread_proc, this);
        m_readyCv.wait(lk, [&]() { return m_ready; });
        m_started.store(true);
    }

    void stop() {
        clear_blackout();
        std::unique_lock<std::mutex> lk(m_lifecycleMtx);
        if (!m_started.load() && !m_thread.joinable()) {
            close_helper_events();
            return;
        }
        m_stop.store(true);
        HWND hw = m_ctrlHwnd.load();
        if (hw && IsWindow(hw)) {
            PostMessageW(hw, WM_CLOSE, 0, 0);
        }
        lk.unlock();
        if (m_thread.joinable()) {
            m_thread.join();
        }
        m_started.store(false);
        m_blackoutEnabled.store(false);
        m_ctrlHwnd.store(nullptr);
        close_helper_events();
        BlackoutCursorManager::instance().set_physical_blackout_active(false);
        BlackoutCursorManager::instance().set_blanked(false);
    }

    bool is_blackout_enabled() const {
        return m_blackoutEnabled.load(std::memory_order_relaxed);
    }

    void set_data_dir(const std::string& dir) {
        std::lock_guard<std::mutex> lk(m_dataDirMtx);
        m_dataDir = dir;
    }

    bool set_blackout(bool enabled, std::string& errOut) {
        errOut.clear();
        if (!enabled) {
            clear_blackout();
            return true;
        }
        if (!is_windows_build_19041_or_later()) {
            errOut = "os_build_below_19041";
            return false;
        }
        if (!m_started.load()) start();
        HWND hw = m_ctrlHwnd.load();
        if (!hw || !IsWindow(hw)) {
            errOut = "screen_tools_ui_unavailable";
            return false;
        }

        std::unique_lock<std::mutex> lk(m_blackoutSyncMtx);
        m_blackoutApplyDone = false;
        m_blackoutApplyOk = false;
        m_blackoutApplyErr.clear();
        PostMessageW(hw, WM_REQ_BLACKOUT, 1, 0);
        m_blackoutSyncCv.wait(lk, [&]() { return m_blackoutApplyDone || m_stop.load(); });
        if (!m_blackoutApplyOk) {
            errOut = m_blackoutApplyErr.empty() ? "blackout_failed" : m_blackoutApplyErr;
            return false;
        }
        std::wstring flagPath = blackout_flag_path_w();
        if (!flagPath.empty()) {
            HANDLE hFlag = CreateFileW(flagPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                       nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hFlag != INVALID_HANDLE_VALUE) {
                DWORD bw = 0;
                const char one = '1';
                WriteFile(hFlag, &one, 1, &bw, nullptr);
                CloseHandle(hFlag);
            }
        }
        return true;
    }

    void clear_blackout() {
        m_blackoutEnabled.store(false, std::memory_order_relaxed);
        std::wstring flagPath = blackout_flag_path_w();
        if (!flagPath.empty()) {
            DeleteFileW(flagPath.c_str());
        }
        BlackoutCursorManager::instance().set_physical_blackout_active(false);
        BlackoutCursorManager::instance().set_blanked(false);
        if (m_helperStopEv) {
            SetEvent(m_helperStopEv);
        }
        HWND hw = m_ctrlHwnd.load();
        if (hw && IsWindow(hw)) {
            PostMessageW(hw, WM_REQ_BLACKOUT, 0, 0);
        }
    }

private:
    static constexpr UINT WM_REQ_BLACKOUT = WM_APP + 11;
    static constexpr UINT_PTR ID_TIMER_BLACKOUT = 2;
    static constexpr int ID_HOTKEY_BLACKOUT = 201;

    struct BlackoutEntry {
        HWND hwnd = nullptr;
        RECT rect{};
    };

    void ensure_helper_events() {
        DWORD pid = GetCurrentProcessId();
        if (!m_helperReadyEv) {
            m_helperReadyEv = CreateEventW(nullptr, TRUE, FALSE, blackout_helper_ready_event_name(pid).c_str());
        }
        if (!m_helperStopEv) {
            m_helperStopEv = CreateEventW(nullptr, TRUE, FALSE, blackout_helper_stop_event_name(pid).c_str());
        }
        if (!m_helperExitedEv) {
            m_helperExitedEv = CreateEventW(nullptr, TRUE, FALSE, blackout_helper_exited_event_name(pid).c_str());
        }
    }

    void close_helper_events() {
        if (m_helperReadyEv) { CloseHandle(m_helperReadyEv); m_helperReadyEv = nullptr; }
        if (m_helperStopEv) { SetEvent(m_helperStopEv); CloseHandle(m_helperStopEv); m_helperStopEv = nullptr; }
        if (m_helperExitedEv) { CloseHandle(m_helperExitedEv); m_helperExitedEv = nullptr; }
    }

    static LRESULT CALLBACK ctrl_wnd_proc(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hw, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        auto* self = reinterpret_cast<ScreenToolsManager*>(GetWindowLongPtrW(hw, GWLP_USERDATA));
        if (!self) return DefWindowProcW(hw, msg, wp, lp);

        switch (msg) {
            case WM_CREATE:
                self->m_hotkeyOk = (RegisterHotKey(hw, ID_HOTKEY_BLACKOUT, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, 'B') != FALSE);
                if (self->m_hotkeyOk) {
                    DESK2XR_LOG_INFO("[blackout] Emergency hotkey registered: Ctrl+Alt+Shift+B");
                }
                return 0;
            case WM_REQ_BLACKOUT:
                self->handle_blackout_ui(wp != 0);
                return 0;
            case WM_TIMER:
                if (wp == ID_TIMER_BLACKOUT) {
                    self->refresh_blackout_ui();
                }
                return 0;
            case WM_SETTINGCHANGE:
                if (self->m_blackoutEnabled.load()) {
                    BlackoutCursorManager::instance().reassert_blanked_if_active(true);
                }
                return 0;
            case WM_DISPLAYCHANGE:
                if (self->m_blackoutEnabled.load()) {
                    BlackoutCursorManager::instance().reassert_blanked_if_active(true);
                    self->refresh_blackout_ui();
                }
                return 0;
            case WM_HOTKEY:
                if (wp == ID_HOTKEY_BLACKOUT) {
                    bool next = !self->m_blackoutEnabled.load();
                    DESK2XR_LOG_WARN("[blackout] Hotkey Ctrl+Alt+Shift+B -> %s", next ? "ON" : "OFF");
                    self->handle_blackout_ui(next, false);
                    MessageBeep(MB_OK);
                }
                return 0;
            case WM_CLOSE:
                DestroyWindow(hw);
                return 0;
            case WM_DESTROY:
                KillTimer(hw, ID_TIMER_BLACKOUT);
                if (self->m_hotkeyOk) {
                    UnregisterHotKey(hw, ID_HOTKEY_BLACKOUT);
                    self->m_hotkeyOk = false;
                }
                self->m_blackoutEnabled.store(false);
                BlackoutCursorManager::instance().set_physical_blackout_active(false);
                BlackoutCursorManager::instance().set_blanked(false);
                if (self->m_helperStopEv) SetEvent(self->m_helperStopEv);
                self->m_usingUiAccessHelper = false;
                self->destroy_blackout_windows_ui();
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(hw, msg, wp, lp);
    }

    void ui_thread_proc() {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        ensure_helper_events();

        WNDCLASSEXW ctrlWc{};
        ctrlWc.cbSize = sizeof(ctrlWc);
        ctrlWc.lpfnWndProc = &ScreenToolsManager::ctrl_wnd_proc;
        ctrlWc.hInstance = hInst;
        ctrlWc.lpszClassName = L"Desk2XRScreenToolsCtrlWnd";
        RegisterClassExW(&ctrlWc);

        WNDCLASSEXW blkWc{};
        blkWc.cbSize = sizeof(blkWc);
        blkWc.lpfnWndProc = &blackout_overlay_wnd_proc;
        blkWc.hInstance = hInst;
        blkWc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        blkWc.lpszClassName = L"Desk2XRPhysicalBlackoutWnd";
        RegisterClassExW(&blkWc);

        HWND hw = CreateWindowExW(
            0, ctrlWc.lpszClassName, L"Desk2XRScreenToolsCtrl", 0,
            0, 0, 0, 0, HWND_MESSAGE, nullptr, hInst, this
        );
        m_ctrlHwnd.store(hw);
        {
            std::lock_guard<std::mutex> lk(m_lifecycleMtx);
            m_ready = true;
        }
        m_readyCv.notify_all();
        if (!hw) return;

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        m_ctrlHwnd.store(nullptr);
    }

    void destroy_blackout_windows_ui() {
        for (const auto& b : m_blackoutHwnds) {
            if (b.hwnd && IsWindow(b.hwnd)) DestroyWindow(b.hwnd);
        }
        m_blackoutHwnds.clear();
    }

    bool create_blackout_windows_for_physical_monitors_ui(std::string& errOut, DWORD* outBestBand = nullptr) {
        destroy_blackout_windows_ui();
        if (outBestBand) *outBestBand = 0;
        if (!is_windows_build_19041_or_later()) {
            errOut = "os_build_below_19041";
            return false;
        }
        auto mons = enumerate_monitors();
        std::vector<MonitorSource> phys;
        for (const auto& m : mons) {
            if (!m.is_virtual) phys.push_back(m);
        }
        if (phys.empty()) {
            errOut = "no_physical_monitors";
            return false;
        }

        HINSTANCE hInst = GetModuleHandleW(nullptr);
        DWORD bestBand = 0;
        for (const auto& m : phys) {
            int w = std::max<int>(1, m.rect.right - m.rect.left);
            int h = std::max<int>(1, m.rect.bottom - m.rect.top);
            DWORD actualBand = 0;
            HWND hw = create_blackout_hwnd_best_band(
                WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
                L"Desk2XRPhysicalBlackoutWnd",
                WS_POPUP,
                m.rect.left, m.rect.top, w, h,
                hInst,
                false,
                actualBand,
                &errOut
            );
            if (!hw) {
                destroy_blackout_windows_ui();
                if (errOut.empty()) errOut = "blackout_hwnd_create_failed";
                return false;
            }
            bestBand = actualBand;
            m_blackoutHwnds.push_back({ hw, m.rect });
        }
        if (outBestBand) *outBestBand = bestBand;
        return true;
    }

    bool try_start_uiaccess_helper_ui() {
        ensure_helper_events();
        if (!m_helperReadyEv || !m_helperStopEv || !m_helperExitedEv) return false;
        if (!SysBridgeClient::instance().is_available()) return false;

        SetEvent(m_helperStopEv);
        Sleep(20);
        ResetEvent(m_helperReadyEv);
        ResetEvent(m_helperExitedEv);
        ResetEvent(m_helperStopEv);

        if (!SysBridgeClient::instance().request_uiaccess_blackout()) {
            return false;
        }
        HANDLE evs[2] = { m_helperReadyEv, m_helperExitedEv };
        DWORD wr = WaitForMultipleObjects(2, evs, FALSE, 1200);
        if (wr == WAIT_OBJECT_0 && WaitForSingleObject(m_helperExitedEv, 0) != WAIT_OBJECT_0) {
            return true;
        }
        SetEvent(m_helperStopEv);
        return false;
    }

    void handle_blackout_ui(bool enable, bool signalWaiter = true) {
        HWND ctrl = m_ctrlHwnd.load();
        bool ok = true;
        std::string err;
        if (enable) {
            if (!is_windows_build_19041_or_later()) {
                ok = false;
                err = "os_build_below_19041";
            } else {
                auto mons = enumerate_monitors();
                bool hasPhys = false;
                for (const auto& m : mons) {
                    if (!m.is_virtual) { hasPhys = true; break; }
                }
                if (!hasPhys) {
                    ok = false;
                    err = "no_physical_monitors";
                } else {
                    m_usingUiAccessHelper = false;
                    if (try_start_uiaccess_helper_ui()) {
                        destroy_blackout_windows_ui();
                        m_usingUiAccessHelper = true;
                        ok = true;
                        DESK2XR_LOG_INFO("[blackout] Enabled Band-2 UIAccess helper overlay");
                    } else {
                        DWORD localBand = 0;
                        ok = create_blackout_windows_for_physical_monitors_ui(err, &localBand);
                        DESK2XR_LOG_INFO("[blackout] Enabled local overlay band=%lu ok=%d count=%zu err=%s",
                                         static_cast<unsigned long>(localBand), ok ? 1 : 0,
                                         m_blackoutHwnds.size(), err.c_str());
                    }
                }
            }
            m_blackoutEnabled.store(ok, std::memory_order_release);
            BlackoutCursorManager::instance().set_physical_blackout_active(ok);
            if (ok) {
                BlackoutCursorManager::instance().set_blanked(!is_secure_desktop_for_blackout());
                if (ctrl) SetTimer(ctrl, ID_TIMER_BLACKOUT, 200, nullptr);
            } else {
                BlackoutCursorManager::instance().set_blanked(false);
            }
        } else {
            if (ctrl) KillTimer(ctrl, ID_TIMER_BLACKOUT);
            m_blackoutEnabled.store(false, std::memory_order_release);
            BlackoutCursorManager::instance().set_physical_blackout_active(false);
            BlackoutCursorManager::instance().set_blanked(false);
            if (m_helperStopEv) SetEvent(m_helperStopEv);
            m_usingUiAccessHelper = false;
            destroy_blackout_windows_ui();
            DESK2XR_LOG_INFO("[blackout] Disabled");
        }
        if (signalWaiter) {
            {
                std::lock_guard<std::mutex> lk(m_blackoutSyncMtx);
                m_blackoutApplyDone = true;
                m_blackoutApplyOk = ok;
                m_blackoutApplyErr = err;
            }
            m_blackoutSyncCv.notify_all();
        }
    }

    void refresh_blackout_ui() {
        if (!m_blackoutEnabled.load()) return;
        bool sec = is_secure_desktop_for_blackout();
        bool exitedSec = (m_wasSecureDesktop && !sec);
        m_wasSecureDesktop = sec;
        BlackoutCursorManager::instance().set_blanked(!sec);
        if (!sec) {
            BlackoutCursorManager::instance().reassert_blanked_if_active(exitedSec);
        }

        if (sec) {
            for (const auto& b : m_blackoutHwnds) {
                if (b.hwnd && IsWindow(b.hwnd)) {
                    ShowWindow(b.hwnd, SW_HIDE);
                }
            }
            return;
        }
        auto mons = enumerate_monitors();
        std::vector<RECT> physRects;
        for (const auto& m : mons) {
            if (!m.is_virtual) physRects.push_back(m.rect);
        }
        if (physRects.empty()) {
            // AR-Only entered -> clear blackout automatically
            handle_blackout_ui(false, false);
            return;
        }
        if (m_usingUiAccessHelper) {
            if (!m_helperExitedEv || WaitForSingleObject(m_helperExitedEv, 0) != WAIT_OBJECT_0) {
                return;
            }
            DESK2XR_LOG_WARN("[blackout] UIAccess helper exited -> falling back to local Band-16 overlay");
            m_usingUiAccessHelper = false;
        }

        bool match = (physRects.size() == m_blackoutHwnds.size());
        if (match) {
            for (size_t i = 0; i < physRects.size(); ++i) {
                const RECT& a = physRects[i];
                const RECT& b = m_blackoutHwnds[i].rect;
                if (!IsWindow(m_blackoutHwnds[i].hwnd) ||
                    a.left != b.left || a.top != b.top || a.right != b.right || a.bottom != b.bottom) {
                    match = false;
                    break;
                }
            }
        }
        if (!match) {
            std::string err;
            if (!create_blackout_windows_for_physical_monitors_ui(err)) {
                handle_blackout_ui(false, false);
                return;
            }
        }
        for (const auto& b : m_blackoutHwnds) {
            if (b.hwnd && IsWindow(b.hwnd)) {
                int w = std::max<int>(1, b.rect.right - b.rect.left);
                int h = std::max<int>(1, b.rect.bottom - b.rect.top);
                SetWindowPos(b.hwnd, HWND_TOPMOST, b.rect.left, b.rect.top, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            }
        }
    }

    std::mutex m_lifecycleMtx;
    std::condition_variable m_readyCv;
    bool m_ready = false;
    std::atomic<bool> m_started{ false };
    std::atomic<bool> m_stop{ false };
    std::thread m_thread;
    std::atomic<HWND> m_ctrlHwnd{ nullptr };
    bool m_hotkeyOk = false;

    std::mutex m_blackoutSyncMtx;
    std::condition_variable m_blackoutSyncCv;
    bool m_blackoutApplyDone = false;
    bool m_blackoutApplyOk = false;
    std::string m_blackoutApplyErr;

    std::wstring blackout_flag_path_w() const {
        std::lock_guard<std::mutex> lk(m_dataDirMtx);
        if (m_dataDir.empty()) return {};
        return utf8_to_wide(m_dataDir) + L"\\blackout_active.flag";
    }

    mutable std::mutex m_dataDirMtx;
    std::string m_dataDir;
    std::atomic<bool> m_blackoutEnabled{ false };
    bool m_usingUiAccessHelper = false;
    bool m_wasSecureDesktop = false;
    HANDLE m_helperReadyEv = nullptr;
    HANDLE m_helperStopEv = nullptr;
    HANDLE m_helperExitedEv = nullptr;
    std::vector<BlackoutEntry> m_blackoutHwnds;
};

} // namespace desk2xr
