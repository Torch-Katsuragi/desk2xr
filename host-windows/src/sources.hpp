#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>
#include <sstream>
#include <iomanip>
#include <cstdint>
#include <mutex>
#include <chrono>

namespace desk2xr {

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
    std::string monitor_device_path;
    HMONITOR hmon = nullptr;
    RECT rect{};
    RECT work_rect{};
    int width = 0;
    int height = 0;
    int refresh_hz = 60;
    int dpi_percent = 100;
    int display_number = 0;
    LUID ccd_adapter_id{};
    uint32_t ccd_target_id = 0;
    uint16_t edid_mfg_id = 0;
    uint16_t edid_prod_id = 0;
    bool is_primary = false;
    bool is_virtual = false;
};

struct VddTargetKey {
    LONG adapter_high = 0;
    DWORD adapter_low = 0;
    uint32_t target_id = 0;

    bool operator<(const VddTargetKey& o) const {
        if (adapter_high != o.adapter_high) return adapter_high < o.adapter_high;
        if (adapter_low != o.adapter_low) return adapter_low < o.adapter_low;
        return target_id < o.target_id;
    }
    bool operator==(const VddTargetKey& o) const {
        return adapter_high == o.adapter_high && adapter_low == o.adapter_low && target_id == o.target_id;
    }
};

inline bool is_vdd_ccd_target(LUID adapterId, UINT32 targetId) {
    DISPLAYCONFIG_TARGET_DEVICE_NAME tname{};
    tname.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
    tname.header.size = sizeof(tname);
    tname.header.adapterId = adapterId;
    tname.header.id = targetId;
    if (DisplayConfigGetDeviceInfo(&tname.header) == ERROR_SUCCESS) {
        if (wcsstr(tname.monitorDevicePath, L"MTT1337") != nullptr ||
            wcsstr(tname.monitorFriendlyDeviceName, L"VDD") != nullptr) {
            return true;
        }
    }
    DISPLAYCONFIG_ADAPTER_NAME aname{};
    aname.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADAPTER_NAME;
    aname.header.size = sizeof(aname);
    aname.header.adapterId = adapterId;
    if (DisplayConfigGetDeviceInfo(&aname.header) == ERROR_SUCCESS) {
        if (wcsstr(aname.adapterDevicePath, L"MttVDD") != nullptr) {
            return true;
        }
    }
    return false;
}

inline std::vector<VddTargetKey> collect_sorted_vdd_targets() {
    std::vector<VddTargetKey> result;
    UINT32 numPaths = 0, numModes = 0;
    if (GetDisplayConfigBufferSizes(QDC_ALL_PATHS, &numPaths, &numModes) != ERROR_SUCCESS || numPaths == 0) {
        return result;
    }
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
    if (QueryDisplayConfig(QDC_ALL_PATHS, &numPaths, paths.data(), &numModes, modes.data(), nullptr) != ERROR_SUCCESS) {
        return result;
    }
    paths.resize(numPaths);

    std::set<VddTargetKey> seen;
    for (const auto& p : paths) {
        if (!p.targetInfo.targetAvailable) continue;
        if (!is_vdd_ccd_target(p.targetInfo.adapterId, p.targetInfo.id)) continue;
        VddTargetKey key{ p.targetInfo.adapterId.HighPart, p.targetInfo.adapterId.LowPart, p.targetInfo.id };
        if (seen.insert(key).second) {
            result.push_back(key);
        }
    }
    std::sort(result.begin(), result.end(), [](const VddTargetKey& a, const VddTargetKey& b) {
        if (a.target_id != b.target_id) return a.target_id < b.target_id;
        return a < b;
    });
    return result;
}

struct WindowSource {
    std::string id;
    std::string title;
    std::string process_name;
    HWND hwnd = nullptr;
    RECT rect{};
    int width = 0;
    int height = 0;
};

inline int extract_display_num(const std::string& devName) {
    size_t pos = devName.find_last_not_of("0123456789");
    if (pos == std::string::npos || pos + 1 >= devName.size()) return 9999;
    return std::atoi(devName.substr(pos + 1).c_str());
}

inline void assign_monitor_display_numbers(std::vector<MonitorSource>& list) {
    std::vector<MonitorSource*> physSorted;
    std::vector<MonitorSource*> virtSorted;
    for (auto& m : list) {
        if (m.is_virtual) virtSorted.push_back(&m);
        else physSorted.push_back(&m);
    }
    std::sort(physSorted.begin(), physSorted.end(), [](const MonitorSource* a, const MonitorSource* b) {
        if (a->is_primary != b->is_primary) return a->is_primary > b->is_primary;
        if (a->rect.left != b->rect.left) return a->rect.left < b->rect.left;
        if (a->rect.top != b->rect.top) return a->rect.top < b->rect.top;
        return a->id < b->id;
    });
    std::sort(virtSorted.begin(), virtSorted.end(), [](const MonitorSource* a, const MonitorSource* b) {
        return a->id < b->id;
    });
    int num = 1;
    for (auto* pm : physSorted) {
        pm->display_number = num++;
    }
    for (auto* vm : virtSorted) {
        vm->display_number = num++;
    }
}

inline std::vector<MonitorSource> enumerate_monitors() {
    struct CcdInfo {
        std::wstring gdiName;
        std::wstring friendlyName;
        std::wstring monitorPath;
        int dpiPercent = 100;
        LUID adapterId{};
        UINT32 targetId = 0;
        uint16_t edidMfg = 0;
        uint16_t edidProd = 0;
    };
    struct DpiScaleGet {
        DISPLAYCONFIG_DEVICE_INFO_HEADER header;
        int32_t minScaleRel;
        int32_t curScaleRel;
        int32_t maxScaleRel;
    };
    static constexpr int kDpiSteps[] = { 100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500 };
    constexpr int kStepCount = static_cast<int>(sizeof(kDpiSteps) / sizeof(kDpiSteps[0]));

    std::vector<CcdInfo> ccdList;
    UINT32 numPaths = 0, numModes = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &numPaths, &numModes) == ERROR_SUCCESS && numPaths > 0) {
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &numPaths, paths.data(), &numModes, modes.data(), nullptr) == ERROR_SUCCESS) {
            for (UINT32 i = 0; i < numPaths; ++i) {
                DISPLAYCONFIG_SOURCE_DEVICE_NAME sname{};
                sname.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
                sname.header.size = sizeof(sname);
                sname.header.adapterId = paths[i].sourceInfo.adapterId;
                sname.header.id = paths[i].sourceInfo.id;
                if (DisplayConfigGetDeviceInfo(&sname.header) != ERROR_SUCCESS) continue;

                DISPLAYCONFIG_TARGET_DEVICE_NAME tname{};
                tname.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
                tname.header.size = sizeof(tname);
                tname.header.adapterId = paths[i].targetInfo.adapterId;
                tname.header.id = paths[i].targetInfo.id;
                DisplayConfigGetDeviceInfo(&tname.header);

                int dpiPct = 100;
                DpiScaleGet getPkt{};
                getPkt.header.type = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(-3);
                getPkt.header.size = sizeof(getPkt);
                getPkt.header.adapterId = paths[i].sourceInfo.adapterId;
                getPkt.header.id = paths[i].sourceInfo.id;
                if (DisplayConfigGetDeviceInfo(&getPkt.header) == ERROR_SUCCESS) {
                    int recIdx = -getPkt.minScaleRel;
                    if (recIdx >= 0 && recIdx < kStepCount) {
                        int curIdx = std::max(0, std::min(kStepCount - 1, recIdx + getPkt.curScaleRel));
                        dpiPct = kDpiSteps[curIdx];
                    }
                }

                ccdList.push_back({ sname.viewGdiDeviceName, tname.monitorFriendlyDeviceName, tname.monitorDevicePath, dpiPct, paths[i].targetInfo.adapterId, paths[i].targetInfo.id, tname.edidManufactureId, tname.edidProductCodeId });
            }
        }
    }

    std::vector<MonitorSource> list;
    struct Ctx {
        std::vector<MonitorSource>* out;
        const std::vector<CcdInfo>* ccdList;
    } ctx{ &list, &ccdList };

    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hmon, HDC, LPRECT, LPARAM lparam) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lparam);
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(hmon, &mi)) return TRUE;

        MonitorSource m;
        m.device_name = wide_to_utf8(mi.szDevice);
        m.hmon = hmon;
        m.rect = mi.rcMonitor;
        m.work_rect = mi.rcWork;
        m.width = mi.rcMonitor.right - mi.rcMonitor.left;
        m.height = mi.rcMonitor.bottom - mi.rcMonitor.top;
        m.is_primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;

        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsExW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm, 0) && dm.dmDisplayFrequency > 0) {
            m.refresh_hz = static_cast<int>(dm.dmDisplayFrequency);
        }

        for (DWORD idx = 0;; ++idx) {
            DISPLAY_DEVICEW adapterDd{};
            adapterDd.cb = sizeof(adapterDd);
            if (!EnumDisplayDevicesW(nullptr, idx, &adapterDd, 0)) break;
            if (_wcsicmp(adapterDd.DeviceName, mi.szDevice) == 0) {
                if (wcsstr(adapterDd.DeviceID, L"MttVDD") != nullptr ||
                    wcsstr(adapterDd.DeviceString, L"Virtual Display Driver") != nullptr) {
                    m.is_virtual = true;
                }
                if (adapterDd.DeviceString[0] != L'\0') {
                    m.friendly_name = wide_to_utf8(adapterDd.DeviceString);
                }
                break;
            }
        }

        for (const auto& ccd : *c->ccdList) {
            if (_wcsicmp(ccd.gdiName.c_str(), mi.szDevice) == 0) {
                if (ccd.monitorPath.find(L"MTT1337") != std::wstring::npos) {
                    m.is_virtual = true;
                }
                if (!ccd.friendlyName.empty()) {
                    m.friendly_name = wide_to_utf8(ccd.friendlyName);
                }
                if (ccd.dpiPercent >= 100) {
                    m.dpi_percent = ccd.dpiPercent;
                }
                m.monitor_device_path = wide_to_utf8(ccd.monitorPath);
                m.ccd_adapter_id = ccd.adapterId;
                m.ccd_target_id = ccd.targetId;
                m.edid_mfg_id = ccd.edidMfg;
                m.edid_prod_id = ccd.edidProd;
                break;
            }
        }

        if (m.friendly_name.empty()) {
            DISPLAY_DEVICEW dd{};
            dd.cb = sizeof(dd);
            if (EnumDisplayDevicesW(mi.szDevice, 0, &dd, 0) && dd.DeviceString[0] != L'\0') {
                m.friendly_name = wide_to_utf8(dd.DeviceString);
            }
        }
        if (m.friendly_name.empty()) {
            m.friendly_name = m.device_name;
        }
        c->out->push_back(std::move(m));
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));

    std::vector<MonitorSource*> physList;
    std::vector<MonitorSource*> virtList;
    for (auto& m : list) {
        if (m.is_virtual) virtList.push_back(&m);
        else physList.push_back(&m);
    }
    std::sort(physList.begin(), physList.end(), [](const MonitorSource* a, const MonitorSource* b) {
        if (a->friendly_name != b->friendly_name) return a->friendly_name < b->friendly_name;
        if (a->ccd_target_id != 0 && b->ccd_target_id != 0 && a->ccd_target_id != b->ccd_target_id) {
            return a->ccd_target_id < b->ccd_target_id;
        }
        int na = extract_display_num(a->device_name);
        int nb = extract_display_num(b->device_name);
        if (na != nb) return na < nb;
        return a->device_name < b->device_name;
    });
    std::sort(virtList.begin(), virtList.end(), [](const MonitorSource* a, const MonitorSource* b) {
        if (a->ccd_target_id != 0 && b->ccd_target_id != 0 && a->ccd_target_id != b->ccd_target_id) {
            return a->ccd_target_id < b->ccd_target_id;
        }
        int na = extract_display_num(a->device_name);
        int nb = extract_display_num(b->device_name);
        if (na != nb) return na < nb;
        return a->device_name < b->device_name;
    });
    for (size_t i = 0; i < physList.size(); ++i) {
        physList[i]->id = "PHYSICAL" + std::to_string(i + 1);
    }
    auto availVddTargets = collect_sorted_vdd_targets();
    std::set<int> usedVirtNums;
    for (auto* vm : virtList) {
        if (vm->ccd_target_id != 0) {
            VddTargetKey key{ vm->ccd_adapter_id.HighPart, vm->ccd_adapter_id.LowPart, vm->ccd_target_id };
            for (size_t ti = 0; ti < availVddTargets.size(); ++ti) {
                if (availVddTargets[ti] == key) {
                    int num = static_cast<int>(ti + 1);
                    if (usedVirtNums.insert(num).second) {
                        vm->id = "VIRTUAL" + std::to_string(num);
                    }
                    break;
                }
            }
        }
    }
    for (auto* vm : virtList) {
        if (!vm->id.empty()) continue;
        int num = 1;
        while (usedVirtNums.count(num)) num++;
        usedVirtNums.insert(num);
        vm->id = "VIRTUAL" + std::to_string(num);
    }

    assign_monitor_display_numbers(list);
    return list;
}

inline bool test_monitor_display_number_self_test() {
    std::vector<MonitorSource> mixed(3);
    mixed[0].id = "PHYSICAL1"; mixed[0].rect = { 1920, 0, 3840, 1080 }; mixed[0].is_primary = false; mixed[0].is_virtual = false;
    mixed[1].id = "PHYSICAL2"; mixed[1].rect = { 0, 0, 1920, 1080 }; mixed[1].is_primary = true; mixed[1].is_virtual = false;
    mixed[2].id = "VIRTUAL1"; mixed[2].rect = { -1920, 0, 0, 1080 }; mixed[2].is_primary = false; mixed[2].is_virtual = true;
    assign_monitor_display_numbers(mixed);
    if (mixed[1].display_number != 1 || mixed[0].display_number != 2 || mixed[2].display_number != 3) {
        return false;
    }

    std::vector<MonitorSource> virtOnly(2);
    virtOnly[0].id = "VIRTUAL2"; virtOnly[0].is_virtual = true;
    virtOnly[1].id = "VIRTUAL1"; virtOnly[1].is_virtual = true;
    assign_monitor_display_numbers(virtOnly);
    return virtOnly[1].display_number == 1 && virtOnly[0].display_number == 2;
}

inline std::vector<MonitorSource> enumerate_monitors_cached(uint64_t topologyEpoch, uint32_t maxAgeMs = 1000) {
    static std::mutex cacheMutex;
    static uint64_t cachedEpoch = 0;
    static std::chrono::steady_clock::time_point cachedAt{};
    static std::vector<MonitorSource> cachedMons;

    auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        if (cachedEpoch == topologyEpoch && !cachedMons.empty() &&
            (now - cachedAt) < std::chrono::milliseconds(maxAgeMs)) {
            return cachedMons;
        }
    }

    auto fresh = enumerate_monitors();
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        cachedEpoch = topologyEpoch;
        cachedAt = std::chrono::steady_clock::now();
        cachedMons = fresh;
    }
    return fresh;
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
            << "\"display_number\":" << m.display_number << ","
            << "\"name\":\"" << json_escape(m.friendly_name) << "\","
            << "\"device\":\"" << json_escape(m.device_name) << "\","
            << "\"x\":" << m.rect.left << ","
            << "\"y\":" << m.rect.top << ","
            << "\"width\":" << m.width << ","
            << "\"height\":" << m.height << ","
            << "\"refresh_hz\":" << m.refresh_hz << ","
            << "\"dpi_percent\":" << m.dpi_percent << ","
            << "\"is_primary\":" << (m.is_primary ? "true" : "false") << ","
            << "\"is_virtual\":" << (m.is_virtual ? "true" : "false")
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

} // namespace desk2xr
