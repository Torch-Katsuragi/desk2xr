#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <tlhelp32.h>
#include <winrt/Windows.Foundation.Metadata.h>

#include "text_json_win.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cwctype>
#include <set>
#include <string>
#include <vector>
#include <sstream>
#include <iomanip>
#include <cstdint>
#include <mutex>
#include <atomic>
#include <chrono>

namespace desk2xr {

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
    bool is_minimized = false;
    bool is_resizable = true;
};

inline int extract_display_num(const std::string& devName) {
    size_t pos = devName.find_last_not_of("0123456789");
    if (pos == std::string::npos || pos + 1 >= devName.size()) return 9999;
    return std::atoi(devName.substr(pos + 1).c_str());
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

    return list;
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

inline std::string format_hwnd_hex_id(HWND hwnd) {
    if (!hwnd) return {};
    std::ostringstream idOss;
    idOss << "0x" << std::hex << reinterpret_cast<uintptr_t>(hwnd);
    return idOss.str();
}

inline bool is_wgc_include_secondary_windows_supported() {
    static std::atomic<int> s_cached{ -1 };
    int cur = s_cached.load(std::memory_order_acquire);
    if (cur >= 0) return cur != 0;
    try {
        const bool present = winrt::Windows::Foundation::Metadata::ApiInformation::IsPropertyPresent(
            L"Windows.Graphics.Capture.GraphicsCaptureSession",
            L"IncludeSecondaryWindows"
        );
        s_cached.store(present ? 1 : 0, std::memory_order_release);
        return present;
    } catch (winrt::hresult_error const& e) {
        if (e.code() == CO_E_NOTINITIALIZED) {
            return false; // Do not permanently cache false if called before WinRT apartment init
        }
        s_cached.store(0, std::memory_order_release);
        return false;
    } catch (...) {
        s_cached.store(0, std::memory_order_release);
        return false;
    }
}

inline bool is_valid_merge_owner_app_window(HWND cand, RECT& outRc) {
    outRc = RECT{};
    if (!cand || !IsWindow(cand) || !IsWindowVisible(cand) || IsIconic(cand)) return false;

    wchar_t clsBuf[96]{};
    if (GetClassNameW(cand, clsBuf, ARRAYSIZE(clsBuf)) > 0) {
        if (_wcsicmp(clsBuf, L"Progman") == 0 ||
            _wcsicmp(clsBuf, L"WorkerW") == 0 ||
            _wcsicmp(clsBuf, L"Shell_TrayWnd") == 0 ||
            _wcsicmp(clsBuf, L"Shell_SecondaryTrayWnd") == 0) {
            return false;
        }
    }

    const LONG_PTR oEx = GetWindowLongPtrW(cand, GWL_EXSTYLE);
    if ((oEx & WS_EX_TOOLWINDOW) && !(oEx & WS_EX_APPWINDOW)) return false;

    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(cand, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }

    if (GetWindowTextLengthW(cand) <= 0) return false;

    if (FAILED(DwmGetWindowAttribute(cand, DWMWA_EXTENDED_FRAME_BOUNDS, &outRc, sizeof(outRc)))) {
        if (!GetWindowRect(cand, &outRc)) return false;
    }
    return (outRc.right - outRc.left) >= 120 && (outRc.bottom - outRc.top) >= 80;
}

inline bool is_embedded_same_pid_secondary_dialog_candidate_style(LONG_PTR style, LONG_PTR exStyle) {
    if (((style & WS_POPUP) == 0) && ((exStyle & WS_EX_TOOLWINDOW) == 0)) return false;
    if ((exStyle & WS_EX_TOPMOST) != 0) return false;
    if ((style & WS_THICKFRAME) != 0) return false;
    if ((style & WS_MAXIMIZEBOX) != 0) return false;
    return true;
}

inline HWND find_embedded_same_pid_secondary_dialog_owner(
    HWND hwnd,
    LONG_PTR style,
    LONG_PTR exStyle,
    const RECT* optDialogVisRc = nullptr,
    RECT* outOwnerRc = nullptr
) {
    if (outOwnerRc) *outOwnerRc = RECT{};
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd) || IsZoomed(hwnd)) {
        return nullptr;
    }
    if (!is_embedded_same_pid_secondary_dialog_candidate_style(style, exStyle)) {
        return nullptr;
    }

    DWORD dlgPid = 0;
    GetWindowThreadProcessId(hwnd, &dlgPid);
    if (dlgPid == 0) return nullptr;

    RECT dlgRc{};
    if (optDialogVisRc && (optDialogVisRc->right > optDialogVisRc->left) && (optDialogVisRc->bottom > optDialogVisRc->top)) {
        dlgRc = *optDialogVisRc;
    } else if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &dlgRc, sizeof(dlgRc)))) {
        if (!GetWindowRect(hwnd, &dlgRc)) return nullptr;
    }
    const int dw = dlgRc.right - dlgRc.left;
    const int dh = dlgRc.bottom - dlgRc.top;
    if (dw <= 0 || dh <= 0) return nullptr;
    const int64_t dlgArea = static_cast<int64_t>(dw) * static_cast<int64_t>(dh);

    HWND explicitOwner = nullptr;
    HWND walk = hwnd;
    for (int d = 0; d < 8 && walk; ++d) {
        HWND owner = GetWindow(walk, GW_OWNER);
        if (!owner) break;
        HWND ownerRoot = GetAncestor(owner, GA_ROOT);
        if (!ownerRoot) ownerRoot = owner;
        if (ownerRoot == hwnd) break;
        RECT tmpRc{};
        if (is_valid_merge_owner_app_window(ownerRoot, tmpRc)) {
            explicitOwner = ownerRoot;
        }
        walk = ownerRoot;
    }

    HWND cur = GetWindow(hwnd, GW_HWNDNEXT);
    for (int z = 0; z < 96 && cur; ++z, cur = GetWindow(cur, GW_HWNDNEXT)) {
        if (!IsWindowVisible(cur) || IsIconic(cur)) continue;
        const LONG_PTR cEx = GetWindowLongPtrW(cur, GWL_EXSTYLE);
        if ((cEx & (WS_EX_LAYERED | WS_EX_TRANSPARENT)) == (WS_EX_LAYERED | WS_EX_TRANSPARENT)) {
            continue;
        }
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(cur, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
            continue;
        }

        const LONG_PTR cSt = GetWindowLongPtrW(cur, GWL_STYLE);
        DWORD cPid = 0;
        GetWindowThreadProcessId(cur, &cPid);

        RECT candRc{};
        if ((cPid == dlgPid || (explicitOwner && cur == explicitOwner)) &&
            is_valid_merge_owner_app_window(cur, candRc)) {
            const bool candLooksLikeParentApp =
                ((cSt & WS_THICKFRAME) != 0) ||
                ((cSt & WS_MAXIMIZEBOX) != 0) ||
                ((cSt & WS_POPUP) == 0) ||
                (explicitOwner && cur == explicitOwner);
            const int ow = candRc.right - candRc.left;
            const int oh = candRc.bottom - candRc.top;
            if (candLooksLikeParentApp && dw < ow && dh < oh) {
                RECT inter{};
                if (IntersectRect(&inter, &dlgRc, &candRc)) {
                    const int64_t iw = inter.right - inter.left;
                    const int64_t ih = inter.bottom - inter.top;
                    const int64_t interArea = iw * ih;
                    if (interArea * 100 >= dlgArea * 85) {
                        if (outOwnerRc) *outOwnerRc = candRc;
                        return cur;
                    }
                }
            }
        }

        if (((cSt & WS_POPUP) == 0) && ((cEx & WS_EX_TOOLWINDOW) == 0)) {
            RECT blkRc{};
            if (FAILED(DwmGetWindowAttribute(cur, DWMWA_EXTENDED_FRAME_BOUNDS, &blkRc, sizeof(blkRc)))) {
                GetWindowRect(cur, &blkRc);
            }
            if ((blkRc.right - blkRc.left) >= 16 && (blkRc.bottom - blkRc.top) >= 16) {
                break;
            }
        }
    }

    return nullptr;
}

inline bool should_merge_owned_secondary_window_into_owner(
    HWND hwnd,
    bool iconic,
    LONG_PTR style,
    LONG_PTR exStyle,
    int w,
    int h,
    bool includeSecondarySupported
) {
    if (!includeSecondarySupported || !hwnd || iconic) return false;
    if ((style & WS_POPUP) == 0 && (exStyle & WS_EX_TOOLWINDOW) == 0) return false;

    if ((exStyle & WS_EX_APPWINDOW) == 0) {
        HWND bestOwner = nullptr;
        RECT bestOwnerRc{};
        HWND cur = hwnd;
        for (int d = 0; d < 8 && cur; ++d) {
            HWND owner = GetWindow(cur, GW_OWNER);
            if (!owner) break;
            HWND ownerRoot = GetAncestor(owner, GA_ROOT);
            if (!ownerRoot) ownerRoot = owner;
            if (ownerRoot == hwnd) break;
            RECT candRc{};
            if (is_valid_merge_owner_app_window(ownerRoot, candRc)) {
                bestOwner = ownerRoot;
                bestOwnerRc = candRc;
            }
            cur = ownerRoot;
        }
        if (bestOwner && bestOwner != hwnd) {
            const int ownerW = bestOwnerRc.right - bestOwnerRc.left;
            const int ownerH = bestOwnerRc.bottom - bestOwnerRc.top;
            if (w <= ownerW && h <= ownerH) {
                return true;
            }
        }
    }

    RECT embeddedOwnerRc{};
    if (find_embedded_same_pid_secondary_dialog_owner(hwnd, style, exStyle, nullptr, &embeddedOwnerRc) != nullptr) {
        const int ownerW = embeddedOwnerRc.right - embeddedOwnerRc.left;
        const int ownerH = embeddedOwnerRc.bottom - embeddedOwnerRc.top;
        if (w < ownerW && h < ownerH) {
            return true;
        }
    }
    return false;
}

inline bool is_xr_view_preview_hwnd(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return false;
    wchar_t clsBuf[64]{};
    if (GetClassNameW(hwnd, clsBuf, ARRAYSIZE(clsBuf)) <= 0) return false;
    return _wcsicmp(clsBuf, L"Desk2XR_XrViewWindowClass") == 0;
}

inline bool is_host_gui_hwnd(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return false;
    wchar_t clsBuf[64]{};
    if (GetClassNameW(hwnd, clsBuf, ARRAYSIZE(clsBuf)) <= 0) return false;
    return _wcsicmp(clsBuf, L"Desk2XRHostWindowClass") == 0;
}

inline bool is_streamable_self_window_hwnd(HWND hwnd) {
    return is_xr_view_preview_hwnd(hwnd) || is_host_gui_hwnd(hwnd);
}

inline const wchar_t* path_basename_w(const wchar_t* path) {
    if (!path || !*path) return L"";
    const wchar_t* base = path;
    for (const wchar_t* p = path; *p; ++p) {
        if (*p == L'\\' || *p == L'/') {
            base = p + 1;
        }
    }
    return base;
}

inline bool is_exe_basename_elevated_prompt_host_w(const wchar_t* path) {
    const wchar_t* base = path_basename_w(path);
    if (!*base) return false;
    return (_wcsicmp(base, L"PickerHost.exe") == 0 ||
            _wcsicmp(base, L"rundll32.exe") == 0 ||
            _wcsicmp(base, L"dllhost.exe") == 0);
}

inline bool is_security_prompt_module_basename_w(const wchar_t* path) {
    const wchar_t* base = path_basename_w(path);
    if (!*base) return false;
    return (_wcsicmp(base, L"FirewallUX.dll") == 0 ||
            _wcsicmp(base, L"FirewallControlPanel.dll") == 0 ||
            _wcsicmp(base, L"FirewallAPI.dll") == 0 ||
            _wcsicmp(base, L"AuthBroker.dll") == 0 ||
            _wcsicmp(base, L"Windows.Security.Credentials.UI.CredentialPicker.dll") == 0);
}

inline bool is_security_prompt_title_w(const wchar_t* title) {
    if (!title || !*title) return false;
    std::wstring low;
    for (const wchar_t* p = title; *p; ++p) {
        wchar_t ch = *p;
        if (ch >= L'A' && ch <= L'Z') {
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
        }
        low.push_back(ch);
    }
    static constexpr const wchar_t* kPatterns[] = {
        L"windows security",
        L"windows defender",
        L"microsoft defender",
        L"firewall",
        L"user account control",
        L"windows \u30bb\u30ad\u30e5\u30ea\u30c6\u30a3",
        L"\u30d5\u30a1\u30a4\u30a2\u30a6\u30a9\u30fc\u30eb",
        L"\u30e6\u30fc\u30b6\u30fc \u30a2\u30ab\u30a6\u30f3\u30c8\u5236\u5fa1",
        L"\u30d1\u30d6\u30ea\u30c3\u30af \u30cd\u30c3\u30c8\u30ef\u30fc\u30af",
        L"\u30d1\u30d6\u30ea\u30c3\u30af\u30cd\u30c3\u30c8\u30ef\u30fc\u30af"
    };
    for (const wchar_t* pat : kPatterns) {
        if (low.find(pat) != std::wstring::npos) return true;
    }
    return false;
}

inline bool is_process_elevated_or_protected_for_prompt(DWORD pid, bool allowMediumTokenDeniedHeuristic) {
    if (pid == 0 || pid == GetCurrentProcessId()) return false;
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) {
        return allowMediumTokenDeniedHeuristic && (GetLastError() == ERROR_ACCESS_DENIED);
    }
    bool result = false;
    HANDLE hTok = nullptr;
    if (!OpenProcessToken(hProc, TOKEN_QUERY, &hTok)) {
        if (allowMediumTokenDeniedHeuristic && (GetLastError() == ERROR_ACCESS_DENIED)) {
            result = true;
        }
        CloseHandle(hProc);
        return result;
    }
    TOKEN_ELEVATION te{};
    DWORD retLen = 0;
    if (GetTokenInformation(hTok, TokenElevation, &te, sizeof(te), &retLen) && te.TokenIsElevated != 0) {
        result = true;
    }
    if (!result) {
        alignas(8) uint8_t ilBuf[sizeof(TOKEN_MANDATORY_LABEL) + SECURITY_MAX_SID_SIZE]{};
        retLen = 0;
        if (GetTokenInformation(hTok, TokenIntegrityLevel, ilBuf, sizeof(ilBuf), &retLen)) {
            const auto* tml = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(ilBuf);
            if (tml->Label.Sid && IsValidSid(tml->Label.Sid)) {
                const PUCHAR cntPtr = GetSidSubAuthorityCount(tml->Label.Sid);
                if (cntPtr && *cntPtr > 0) {
                    const DWORD rid = *GetSidSubAuthority(tml->Label.Sid, static_cast<DWORD>(*cntPtr - 1));
                    if (rid >= SECURITY_MANDATORY_HIGH_RID) {
                        result = true;
                    }
                }
            }
        }
    }
    CloseHandle(hTok);
    CloseHandle(hProc);
    return result;
}

inline bool process_has_security_prompt_module(DWORD pid) {
    if (pid == 0 || pid == GetCurrentProcessId()) return false;
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (hSnap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    bool found = false;
    if (Module32FirstW(hSnap, &me)) {
        do {
            if (is_security_prompt_module_basename_w(me.szModule)) {
                found = true;
                break;
            }
        } while (Module32NextW(hSnap, &me));
    }
    CloseHandle(hSnap);
    return found;
}

inline bool is_hwnd_default_desktop_security_prompt(HWND hw, bool allowMediumTokenDeniedHeuristic) {
    if (!hw || !IsWindow(hw)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(hw, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) return false;

    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return false;
    wchar_t exePath[MAX_PATH * 2]{};
    DWORD cch = ARRAYSIZE(exePath);
    const bool pathOk = (QueryFullProcessImageNameW(hProc, 0, exePath, &cch) != FALSE);
    CloseHandle(hProc);
    if (!pathOk || !is_exe_basename_elevated_prompt_host_w(exePath)) return false;

    wchar_t titleBuf[256]{};
    GetWindowTextW(hw, titleBuf, ARRAYSIZE(titleBuf));
    const bool titleHit = is_security_prompt_title_w(titleBuf);
    const bool elevatedOrProtected = is_process_elevated_or_protected_for_prompt(pid, allowMediumTokenDeniedHeuristic);
    if (titleHit && elevatedOrProtected) return true;

    const bool moduleHit = process_has_security_prompt_module(pid);
    return (titleHit && moduleHit) || (elevatedOrProtected && moduleHit);
}

inline bool is_security_or_lock_ui_window(HWND hwnd, const std::string& procName) {
    const std::string procLow = ascii_lower_copy(procName);
    if (procLow == "lockapp.exe" ||
        procLow == "logonui.exe" ||
        procLow == "consent.exe" ||
        procLow == "credentialuibroker.exe") {
        return true;
    }
    if (hwnd && IsWindow(hwnd)) {
        wchar_t clsBuf[96]{};
        if (GetClassNameW(hwnd, clsBuf, ARRAYSIZE(clsBuf)) > 0) {
            if (_wcsicmp(clsBuf, L"LogonUI Logon Window") == 0 ||
                _wcsicmp(clsBuf, L"Credential Dialog Xaml Host") == 0) {
                return true;
            }
        }
        if (procLow == "pickerhost.exe" ||
            procLow == "rundll32.exe" ||
            procLow == "dllhost.exe") {
            if (is_hwnd_default_desktop_security_prompt(hwnd, true)) {
                return true;
            }
        }
    }
    return false;
}

inline bool is_transient_or_invisible_window_style(
    LONG_PTR exStyle,
    bool hasLayeredAlpha,
    BYTE layeredAlpha
) {
    if ((exStyle & WS_EX_NOACTIVATE) != 0 && (exStyle & WS_EX_APPWINDOW) == 0) {
        return true;
    }
    if ((exStyle & WS_EX_LAYERED) != 0 && hasLayeredAlpha && layeredAlpha == 0) {
        return true;
    }
    return false;
}

inline bool is_other_desk2xr_host_process_window(
    DWORD selfPid,
    DWORD windowPid,
    const std::string& procName
) {
    if (selfPid == 0 || windowPid == 0 || windowPid == selfPid) {
        return false;
    }
    return ascii_lower_copy(procName) == "desk2xr-host.exe";
}

inline std::vector<WindowSource> enumerate_windows(DWORD selfPid = GetCurrentProcessId()) {
    std::vector<WindowSource> list;
    struct Ctx {
        std::vector<WindowSource>* out;
        DWORD selfPid;
        bool includeSecondary;
    } ctx{ &list, selfPid, is_wgc_include_secondary_windows_supported() };

    EnumWindows([](HWND hwnd, LPARAM lparam) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lparam);
        if (!IsWindowVisible(hwnd)) return TRUE;
        bool iconic = (IsIconic(hwnd) != FALSE);

        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (c->selfPid != 0 && pid == c->selfPid && !is_streamable_self_window_hwnd(hwnd)) return TRUE;

        LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if ((exStyle & WS_EX_TOOLWINDOW) && !(exStyle & WS_EX_APPWINDOW)) return TRUE;

        bool hasLayeredAlpha = false;
        BYTE layeredAlpha = 255;
        if ((exStyle & WS_EX_LAYERED) != 0) {
            COLORREF lwaKey = 0;
            DWORD lwaFlags = 0;
            if (GetLayeredWindowAttributes(hwnd, &lwaKey, &layeredAlpha, &lwaFlags) &&
                (lwaFlags & LWA_ALPHA) != 0) {
                hasLayeredAlpha = true;
            }
        }
        if (is_transient_or_invisible_window_style(exStyle, hasLayeredAlpha, layeredAlpha)) {
            return TRUE;
        }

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
        if (iconic) {
            WINDOWPLACEMENT wp{};
            wp.length = sizeof(wp);
            if (!GetWindowPlacement(hwnd, &wp)) return TRUE;
            rc = wp.rcNormalPosition;
        } else {
            if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)))) {
                if (!GetWindowRect(hwnd, &rc)) return TRUE;
            }
        }
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        if (w < 120 || h < 80) return TRUE;

        LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        if (should_merge_owned_secondary_window_into_owner(hwnd, iconic, style, exStyle, w, h, c->includeSecondary)) {
            return TRUE;
        }
        std::string procName = get_process_basename(hwnd);
        if (is_other_desk2xr_host_process_window(c->selfPid, pid, procName)) {
            return TRUE;
        }
        if (is_security_or_lock_ui_window(hwnd, procName)) {
            return TRUE;
        }
        WindowSource ws;
        ws.id = format_hwnd_hex_id(hwnd);
        ws.title = wide_to_utf8(titleW);
        ws.process_name = std::move(procName);
        ws.hwnd = hwnd;
        ws.rect = rc;
        ws.width = w;
        ws.height = h;
        ws.is_minimized = iconic;
        ws.is_resizable = (style & WS_THICKFRAME) != 0;
        c->out->push_back(std::move(ws));
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));

    return list;
}

inline std::string resolve_foreground_enumerated_window_id(const std::vector<WindowSource>& wins) {
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindow(fg) || wins.empty()) return "";
    auto findByHwnd = [&](HWND cand) -> std::string {
        if (!cand || !IsWindow(cand)) return "";
        for (const auto& w : wins) {
            if (w.hwnd == cand) return w.id;
        }
        return "";
    };
    std::string id = findByHwnd(fg);
    if (!id.empty()) return id;
    HWND root = GetAncestor(fg, GA_ROOT);
    id = findByHwnd(root);
    if (!id.empty()) return id;
    HWND rootOwner = GetAncestor(fg, GA_ROOTOWNER);
    id = findByHwnd(rootOwner);
    if (!id.empty()) return id;
    HWND cur = root ? root : fg;
    for (int hop = 0; hop < 4 && cur; ++hop) {
        cur = GetWindow(cur, GW_OWNER);
        id = findByHwnd(cur);
        if (!id.empty()) return id;
    }
    if (is_wgc_include_secondary_windows_supported()) {
        HWND fgRoot = root ? root : fg;
        const LONG_PTR fgSt = GetWindowLongPtrW(fgRoot, GWL_STYLE);
        const LONG_PTR fgEx = GetWindowLongPtrW(fgRoot, GWL_EXSTYLE);
        HWND embeddedOwner = find_embedded_same_pid_secondary_dialog_owner(fgRoot, fgSt, fgEx);
        if (embeddedOwner) {
            id = findByHwnd(embeddedOwner);
            if (!id.empty()) return id;
        }
    }
    return "";
}

inline std::string compute_windows_epoch_signature(
    const std::vector<WindowSource>& wins,
    const std::string& foregroundWinId = ""
) {
    std::vector<std::pair<std::string, bool>> sorted;
    sorted.reserve(wins.size());
    for (const auto& w : wins) {
        if (!w.id.empty()) {
            sorted.emplace_back(w.id, w.is_minimized);
        }
    }
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first < b.first;
        return a.second < b.second;
    });
    std::string sig;
    sig.reserve(sorted.size() * 14u + foregroundWinId.size() + 8u);
    for (const auto& entry : sorted) {
        sig += entry.first;
        sig.push_back(entry.second ? 'm' : 'v');
        sig.push_back(';');
    }
    if (!foregroundWinId.empty()) {
        sig += "|fg:";
        sig += foregroundWinId;
    }
    return sig;
}

struct TopLevelWindowsEpochTracker {
    std::mutex mtx;
    std::string lastSignature;
    std::chrono::steady_clock::time_point lastCheckedAt{};
    std::atomic<bool> invalidated{ true };
    std::atomic<bool> seeded{ false };
    std::atomic<uint32_t> epoch{ 1u };

    uint32_t observe_signature_locked(const std::string& sig, std::chrono::steady_clock::time_point now) {
        lastCheckedAt = now;
        invalidated.store(false, std::memory_order_release);
        if (!seeded.load(std::memory_order_acquire)) {
            lastSignature = sig;
            seeded.store(true, std::memory_order_release);
            return epoch.load(std::memory_order_acquire);
        }
        if (sig != lastSignature) {
            lastSignature = sig;
            uint32_t next = epoch.load(std::memory_order_relaxed) + 1u;
            if (next == 0u) next = 1u;
            epoch.store(next, std::memory_order_release);
        }
        return epoch.load(std::memory_order_acquire);
    }

    uint32_t observe(const std::vector<WindowSource>& wins) {
        const std::string fgId = resolve_foreground_enumerated_window_id(wins);
        const std::string sig = compute_windows_epoch_signature(wins, fgId);
        const auto now = std::chrono::steady_clock::now();
        std::lock_guard<std::mutex> lock(mtx);
        return observe_signature_locked(sig, now);
    }

    void invalidate() {
        invalidated.store(true, std::memory_order_release);
    }

    uint32_t poll_cached(uint32_t maxAgeMs = 160) {
        const auto now = std::chrono::steady_clock::now();
        if (seeded.load(std::memory_order_acquire) && !invalidated.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lock(mtx);
            if (lastCheckedAt.time_since_epoch().count() > 0 &&
                (now - lastCheckedAt) < std::chrono::milliseconds(maxAgeMs)) {
                return epoch.load(std::memory_order_acquire);
            }
        }
        auto wins = enumerate_windows();
        return observe(wins);
    }
};

inline TopLevelWindowsEpochTracker& top_level_windows_epoch_tracker() {
    static TopLevelWindowsEpochTracker tracker;
    return tracker;
}

inline void invalidate_top_level_windows_epoch_cache() {
    top_level_windows_epoch_tracker().invalidate();
}

inline uint32_t observe_enumerated_windows_for_epoch(const std::vector<WindowSource>& wins) {
    return top_level_windows_epoch_tracker().observe(wins);
}

inline uint32_t poll_top_level_windows_epoch_cached(uint32_t maxAgeMs = 160) {
    return top_level_windows_epoch_tracker().poll_cached(maxAgeMs);
}

inline std::string sources_to_json(const std::vector<MonitorSource>& mons, const std::vector<WindowSource>& wins,
                                  const std::string& extraJsonFields = "") {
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
            << "\"height\":" << w.height << ","
            << "\"minimized\":" << (w.is_minimized ? "true" : "false") << ","
            << "\"resizable\":" << (w.is_resizable ? "true" : "false")
            << "}";
    }
    oss << "]" << extraJsonFields << "}";
    return oss.str();
}

} // namespace desk2xr
