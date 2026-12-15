#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include "sources.hpp"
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
        std::unique_lock<std::mutex> lk(m_lifecycleMtx);
        if (!m_started.load() && !m_thread.joinable()) return;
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
    }

    bool is_blackout_enabled() const {
        return m_blackoutEnabled.load(std::memory_order_relaxed);
    }

    void identify(const std::string& targetMonitorId = "", uint32_t durationMs = 2000) {
        if (!m_started.load()) start();
        HWND hw = m_ctrlHwnd.load();
        if (!hw || !IsWindow(hw)) return;
        {
            std::lock_guard<std::mutex> lk(m_reqMtx);
            m_pendingIdentifyId = targetMonitorId;
            m_pendingIdentifyMs = std::clamp(durationMs, 500u, 8000u);
        }
        PostMessageW(hw, WM_REQ_IDENTIFY, 0, 0);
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
        return true;
    }

    void clear_blackout() {
        m_blackoutEnabled.store(false, std::memory_order_relaxed);
        HWND hw = m_ctrlHwnd.load();
        if (hw && IsWindow(hw)) {
            PostMessageW(hw, WM_REQ_BLACKOUT, 0, 0);
        }
    }

private:
    static constexpr UINT WM_REQ_IDENTIFY = WM_APP + 10;
    static constexpr UINT WM_REQ_BLACKOUT = WM_APP + 11;
    static constexpr UINT_PTR ID_TIMER_IDENTIFY = 1;
    static constexpr UINT_PTR ID_TIMER_BLACKOUT = 2;
    static constexpr int ID_HOTKEY_BLACKOUT = 201;
    static constexpr DWORD kWdaExcludeFromCapture = 0x00000011u;

    struct BlackoutEntry {
        HWND hwnd = nullptr;
        RECT rect{};
    };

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
            case WM_REQ_IDENTIFY:
                self->handle_identify_ui();
                return 0;
            case WM_REQ_BLACKOUT:
                self->handle_blackout_ui(wp != 0);
                return 0;
            case WM_TIMER:
                if (wp == ID_TIMER_IDENTIFY) {
                    KillTimer(hw, ID_TIMER_IDENTIFY);
                    self->destroy_identify_windows_ui();
                } else if (wp == ID_TIMER_BLACKOUT) {
                    self->refresh_blackout_ui();
                }
                return 0;
            case WM_DISPLAYCHANGE:
                if (self->m_blackoutEnabled.load()) {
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
                KillTimer(hw, ID_TIMER_IDENTIFY);
                KillTimer(hw, ID_TIMER_BLACKOUT);
                if (self->m_hotkeyOk) {
                    UnregisterHotKey(hw, ID_HOTKEY_BLACKOUT);
                    self->m_hotkeyOk = false;
                }
                self->destroy_identify_windows_ui();
                self->destroy_blackout_windows_ui();
                self->m_blackoutEnabled.store(false);
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(hw, msg, wp, lp);
    }

    static LRESULT CALLBACK overlay_wnd_proc(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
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

    void ui_thread_proc() {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        HINSTANCE hInst = GetModuleHandleW(nullptr);

        WNDCLASSEXW ctrlWc{};
        ctrlWc.cbSize = sizeof(ctrlWc);
        ctrlWc.lpfnWndProc = &ScreenToolsManager::ctrl_wnd_proc;
        ctrlWc.hInstance = hInst;
        ctrlWc.lpszClassName = L"Desk2XRScreenToolsCtrlWnd";
        RegisterClassExW(&ctrlWc);

        WNDCLASSEXW idWc{};
        idWc.cbSize = sizeof(idWc);
        idWc.lpfnWndProc = &ScreenToolsManager::overlay_wnd_proc;
        idWc.hInstance = hInst;
        idWc.lpszClassName = L"Desk2XRIdentifyBadgeWnd";
        RegisterClassExW(&idWc);

        WNDCLASSEXW blkWc{};
        blkWc.cbSize = sizeof(blkWc);
        blkWc.lpfnWndProc = &ScreenToolsManager::overlay_wnd_proc;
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

    void destroy_identify_windows_ui() {
        for (HWND h : m_identifyHwnds) {
            if (h && IsWindow(h)) DestroyWindow(h);
        }
        m_identifyHwnds.clear();
    }

    void destroy_blackout_windows_ui() {
        for (const auto& b : m_blackoutHwnds) {
            if (b.hwnd && IsWindow(b.hwnd)) DestroyWindow(b.hwnd);
        }
        m_blackoutHwnds.clear();
    }

    void paint_identify_badge_layered(HWND hw, int boxW, int boxH, float scale, int dispNum, const std::string& monId) {
        HDC hdcScreen = GetDC(nullptr);
        HDC hdcMem = hdcScreen ? CreateCompatibleDC(hdcScreen) : nullptr;
        if (!hdcMem) {
            if (hdcScreen) ReleaseDC(nullptr, hdcScreen);
            return;
        }
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = boxW;
        bmi.bmiHeader.biHeight = -boxH;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP hBmp = CreateDIBSection(hdcMem, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (hBmp && bits) {
            std::memset(bits, 0, static_cast<size_t>(boxW) * static_cast<size_t>(boxH) * 4u);
            HGDIOBJ oldBmp = SelectObject(hdcMem, hBmp);
            {
                Gdiplus::Bitmap gdipBmp(boxW, boxH, boxW * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
                Gdiplus::Graphics g(&gdipBmp);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

                float pad = 2.0f * scale;
                float r = 16.0f * scale;
                float w = static_cast<float>(boxW) - pad * 2.0f;
                float h = static_cast<float>(boxH) - pad * 2.0f;
                Gdiplus::GraphicsPath path;
                path.AddArc(pad, pad, r * 2.0f, r * 2.0f, 180.0f, 90.0f);
                path.AddArc(pad + w - r * 2.0f, pad, r * 2.0f, r * 2.0f, 270.0f, 90.0f);
                path.AddArc(pad + w - r * 2.0f, pad + h - r * 2.0f, r * 2.0f, r * 2.0f, 0.0f, 90.0f);
                path.AddArc(pad, pad + h - r * 2.0f, r * 2.0f, r * 2.0f, 90.0f, 90.0f);
                path.CloseFigure();

                Gdiplus::SolidBrush bgBrush(Gdiplus::Color(238, 17, 19, 24));
                Gdiplus::Pen borderPen(Gdiplus::Color(235, 226, 232, 240), std::max(1.5f, 2.4f * scale));
                g.FillPath(&bgBrush, &path);
                g.DrawPath(&borderPen, &path);

                Gdiplus::FontFamily ff(L"Segoe UI");
                Gdiplus::Font numFont(&ff, 44.0f * scale, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::Font subFont(&ff, 12.0f * scale, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::SolidBrush whiteBrush(Gdiplus::Color(255, 248, 250, 252));
                Gdiplus::SolidBrush slateBrush(Gdiplus::Color(225, 148, 163, 184));

                Gdiplus::StringFormat sf;
                sf.SetAlignment(Gdiplus::StringAlignmentCenter);
                sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);

                std::wstring numW = std::to_wstring(dispNum);
                Gdiplus::RectF numRc(pad, pad + 6.0f * scale, w, h * 0.66f);
                g.DrawString(numW.c_str(), -1, &numFont, numRc, &sf, &whiteBrush);

                std::wstring idW = wide_from_ascii(monId);
                Gdiplus::RectF idRc(pad, pad + h * 0.68f, w, h * 0.26f);
                g.DrawString(idW.c_str(), -1, &subFont, idRc, &sf, &slateBrush);
            }

            SIZE sz{ boxW, boxH };
            POINT ptSrc{ 0, 0 };
            BLENDFUNCTION bf{};
            bf.BlendOp = AC_SRC_OVER;
            bf.SourceConstantAlpha = 255;
            bf.AlphaFormat = AC_SRC_ALPHA;
            UpdateLayeredWindow(hw, hdcScreen, nullptr, &sz, hdcMem, &ptSrc, 0, &bf, ULW_ALPHA);

            SelectObject(hdcMem, oldBmp);
            DeleteObject(hBmp);
        }
        DeleteDC(hdcMem);
        if (hdcScreen) ReleaseDC(nullptr, hdcScreen);
    }

    static std::wstring wide_from_ascii(const std::string& s) {
        std::wstring out;
        out.reserve(s.size());
        for (unsigned char c : s) {
            out.push_back(static_cast<wchar_t>(c));
        }
        return out;
    }

    void handle_identify_ui() {
        std::string targetId;
        uint32_t durationMs = 2000;
        {
            std::lock_guard<std::mutex> lk(m_reqMtx);
            targetId = m_pendingIdentifyId;
            durationMs = m_pendingIdentifyMs;
        }
        destroy_identify_windows_ui();

        auto mons = enumerate_monitors();
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        for (const auto& m : mons) {
            if (!targetId.empty() && m.id != targetId) continue;
            float scale = static_cast<float>(std::clamp(m.dpi_percent, 100, 300)) / 100.0f;
            int boxW = static_cast<int>(std::lround(124.0f * scale));
            int boxH = static_cast<int>(std::lround(96.0f * scale));
            int inset = static_cast<int>(std::lround(24.0f * scale));

            RECT wr = (m.work_rect.right > m.work_rect.left && m.work_rect.bottom > m.work_rect.top) ? m.work_rect : m.rect;
            int x = wr.left + inset;
            int y = wr.bottom - boxH - inset;
            x = std::clamp(x, static_cast<int>(m.rect.left), static_cast<int>(m.rect.right - boxW));
            y = std::clamp(y, static_cast<int>(m.rect.top), static_cast<int>(m.rect.bottom - boxH));

            HWND hw = CreateWindowExW(
                WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
                L"Desk2XRIdentifyBadgeWnd",
                L"",
                WS_POPUP,
                x, y, boxW, boxH,
                nullptr, nullptr, hInst, nullptr
            );
            if (!hw) continue;
            // IMPORTANT: Do NOT set WDA_EXCLUDEFROMCAPTURE on Identify windows so virtual/physical streams capture the badge inside XR
            paint_identify_badge_layered(hw, boxW, boxH, scale, m.display_number, m.id);
            ShowWindow(hw, SW_SHOWNOACTIVATE);
            SetWindowPos(hw, HWND_TOPMOST, x, y, boxW, boxH, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            m_identifyHwnds.push_back(hw);
        }

        HWND ctrl = m_ctrlHwnd.load();
        if (ctrl && !m_identifyHwnds.empty()) {
            SetTimer(ctrl, ID_TIMER_IDENTIFY, durationMs, nullptr);
        }
        DESK2XR_LOG_INFO("[identify] Showing bottom-left badges count=%zu target=%s dur=%ums",
                         m_identifyHwnds.size(), targetId.empty() ? "ALL" : targetId.c_str(), durationMs);
    }

    bool create_blackout_windows_for_physical_monitors_ui(std::string& errOut) {
        destroy_blackout_windows_ui();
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
        for (const auto& m : phys) {
            int w = std::max<int>(1, m.rect.right - m.rect.left);
            int h = std::max<int>(1, m.rect.bottom - m.rect.top);
            HWND hw = CreateWindowExW(
                WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
                L"Desk2XRPhysicalBlackoutWnd",
                L"",
                WS_POPUP,
                m.rect.left, m.rect.top, w, h,
                nullptr, nullptr, hInst, nullptr
            );
            if (!hw) {
                destroy_blackout_windows_ui();
                errOut = "blackout_hwnd_create_failed";
                return false;
            }
            SetLayeredWindowAttributes(hw, 0, 255, LWA_ALPHA);
            if (!SetWindowDisplayAffinity(hw, kWdaExcludeFromCapture)) {
                DestroyWindow(hw);
                destroy_blackout_windows_ui();
                errOut = "exclude_from_capture_failed";
                return false;
            }
            DWORD actualAff = 0;
            if (!GetWindowDisplayAffinity(hw, &actualAff) || actualAff != kWdaExcludeFromCapture) {
                DestroyWindow(hw);
                destroy_blackout_windows_ui();
                errOut = "exclude_from_capture_failed";
                return false;
            }
            ShowWindow(hw, SW_SHOWNOACTIVATE);
            SetWindowPos(hw, HWND_TOPMOST, m.rect.left, m.rect.top, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            m_blackoutHwnds.push_back({ hw, m.rect });
        }
        return true;
    }

    void handle_blackout_ui(bool enable, bool signalWaiter = true) {
        HWND ctrl = m_ctrlHwnd.load();
        bool ok = true;
        std::string err;
        if (enable) {
            ok = create_blackout_windows_for_physical_monitors_ui(err);
            m_blackoutEnabled.store(ok, std::memory_order_relaxed);
            if (ok && ctrl) {
                SetTimer(ctrl, ID_TIMER_BLACKOUT, 500, nullptr);
            }
            DESK2XR_LOG_INFO("[blackout] Enabled=%d ok=%d count=%zu err=%s",
                             enable ? 1 : 0, ok ? 1 : 0, m_blackoutHwnds.size(), err.c_str());
        } else {
            if (ctrl) KillTimer(ctrl, ID_TIMER_BLACKOUT);
            destroy_blackout_windows_ui();
            m_blackoutEnabled.store(false, std::memory_order_relaxed);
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
        if (is_secure_desktop_for_blackout()) {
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

    std::mutex m_reqMtx;
    std::string m_pendingIdentifyId;
    uint32_t m_pendingIdentifyMs = 2000;

    std::mutex m_blackoutSyncMtx;
    std::condition_variable m_blackoutSyncCv;
    bool m_blackoutApplyDone = false;
    bool m_blackoutApplyOk = false;
    std::string m_blackoutApplyErr;

    std::atomic<bool> m_blackoutEnabled{ false };
    std::vector<HWND> m_identifyHwnds;
    std::vector<BlackoutEntry> m_blackoutHwnds;
};

} // namespace desk2xr
