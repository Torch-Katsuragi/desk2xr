#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <string>
#include <vector>
#include <sstream>
#include <iomanip>
#include <cstdint>

namespace kokage {

inline std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), out.data(), len, nullptr, nullptr);
    return out;
}

inline std::string json_escape(const std::string& s) {
    std::ostringstream oss;
    for (unsigned char c : s) {
        switch (c) {
            case '"': oss << "\\\""; break;
            case '\\': oss << "\\\\"; break;
            case '\b': oss << "\\b"; break;
            case '\f': oss << "\\f"; break;
            case '\n': oss << "\\n"; break;
            case '\r': oss << "\\r"; break;
            case '\t': oss << "\\t"; break;
            default:
                if (c < 0x20) {
                    oss << "\\u" << std::hex << std::setw(4) << std::setfill('0') << (int)c << std::dec;
                } else {
                    oss << (char)c;
                }
                break;
        }
    }
    return oss.str();
}

struct MonitorSource {
    std::string id;
    std::string device_name;
    std::string friendly_name;
    HMONITOR hmon = nullptr;
    RECT rect{};
    int width = 0;
    int height = 0;
    bool is_primary = false;
};

struct WindowSource {
    std::string id;
    std::string title;
    std::string process_name;
    HWND hwnd = nullptr;
    RECT rect{};
    int width = 0;
    int height = 0;
};

inline std::vector<MonitorSource> enumerate_monitors() {
    std::vector<MonitorSource> list;
    struct Ctx {
        std::vector<MonitorSource>* out;
    } ctx{ &list };

    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hmon, HDC, LPRECT, LPARAM lparam) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lparam);
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(hmon, &mi)) return TRUE;

        MonitorSource m;
        m.id = std::to_string(c->out->size());
        m.device_name = wide_to_utf8(mi.szDevice);
        m.hmon = hmon;
        m.rect = mi.rcMonitor;
        m.width = mi.rcMonitor.right - mi.rcMonitor.left;
        m.height = mi.rcMonitor.bottom - mi.rcMonitor.top;
        m.is_primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;

        DISPLAY_DEVICEW dd{};
        dd.cb = sizeof(dd);
        if (EnumDisplayDevicesW(mi.szDevice, 0, &dd, 0)) {
            m.friendly_name = wide_to_utf8(dd.DeviceString);
        }
        if (m.friendly_name.empty()) {
            m.friendly_name = m.device_name;
        }
        c->out->push_back(std::move(m));
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));

    return list;
}

inline std::string get_process_basename(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) return {};
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return {};
    wchar_t buf[MAX_PATH]{};
    DWORD size = MAX_PATH;
    std::wstring full;
    if (QueryFullProcessImageNameW(hProc, 0, buf, &size)) {
        full.assign(buf, size);
    }
    CloseHandle(hProc);
    if (full.empty()) return {};
    size_t pos = full.find_last_of(L"\\/");
    std::wstring base = (pos == std::wstring::npos) ? full : full.substr(pos + 1);
    return wide_to_utf8(base);
}

inline std::vector<WindowSource> enumerate_windows(DWORD selfPid = GetCurrentProcessId()) {
    std::vector<WindowSource> list;
    struct Ctx {
        std::vector<WindowSource>* out;
        DWORD selfPid;
    } ctx{ &list, selfPid };

    EnumWindows([](HWND hwnd, LPARAM lparam) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lparam);
        if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;

        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == c->selfPid) return TRUE;

        LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if ((exStyle & WS_EX_TOOLWINDOW) && !(exStyle & WS_EX_APPWINDOW)) return TRUE;

        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
            return TRUE;
        }

        int len = GetWindowTextLengthW(hwnd);
        if (len <= 0) return TRUE;
        std::wstring titleW(len + 1, L'\0');
        int copied = GetWindowTextW(hwnd, titleW.data(), len + 1);
        if (copied <= 0) return TRUE;
        titleW.resize(copied);

        RECT rc{};
        if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)))) {
            if (!GetWindowRect(hwnd, &rc)) return TRUE;
        }
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        if (w < 120 || h < 80) return TRUE;

        WindowSource ws;
        std::ostringstream idOss;
        idOss << "0x" << std::hex << reinterpret_cast<uintptr_t>(hwnd);
        ws.id = idOss.str();
        ws.title = wide_to_utf8(titleW);
        ws.process_name = get_process_basename(hwnd);
        ws.hwnd = hwnd;
        ws.rect = rc;
        ws.width = w;
        ws.height = h;
        c->out->push_back(std::move(ws));
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));

    return list;
}

inline std::string sources_to_json(const std::vector<MonitorSource>& mons, const std::vector<WindowSource>& wins) {
    std::ostringstream oss;
    oss << "{\"monitors\":[";
    for (size_t i = 0; i < mons.size(); ++i) {
        const auto& m = mons[i];
        if (i > 0) oss << ",";
        oss << "{"
            << "\"id\":\"" << json_escape(m.id) << "\","
            << "\"name\":\"" << json_escape(m.friendly_name) << "\","
            << "\"device\":\"" << json_escape(m.device_name) << "\","
            << "\"x\":" << m.rect.left << ","
            << "\"y\":" << m.rect.top << ","
            << "\"width\":" << m.width << ","
            << "\"height\":" << m.height << ","
            << "\"is_primary\":" << (m.is_primary ? "true" : "false")
            << "}";
    }
    oss << "],\"windows\":[";
    for (size_t i = 0; i < wins.size(); ++i) {
        const auto& w = wins[i];
        if (i > 0) oss << ",";
        oss << "{"
            << "\"id\":\"" << json_escape(w.id) << "\","
            << "\"title\":\"" << json_escape(w.title) << "\","
            << "\"process\":\"" << json_escape(w.process_name) << "\","
            << "\"x\":" << w.rect.left << ","
            << "\"y\":" << w.rect.top << ","
            << "\"width\":" << w.width << ","
            << "\"height\":" << w.height
            << "}";
    }
    oss << "]}";
    return oss.str();
}

} // namespace kokage
