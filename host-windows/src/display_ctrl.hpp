#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "sources.hpp"
#include "text_json_win.hpp"
#include "display_layout_solver.hpp"
#include "screen_tools_win.hpp"
#include "sys_bridge_win.hpp"
#include "vdd_config_win.hpp"
#include "logger_win.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace desk2xr {

inline constexpr const wchar_t* DISPLAY_RESTORE_MUTEX_NAME = L"Local\\Desk2XRDisplayRestoreMutex";

class ScopedDisplayRestoreLock {
public:
    explicit ScopedDisplayRestoreLock(DWORD timeoutMs = 10000) {
        ScopedSddlSecurity sec;
        m_mtx = CreateMutexW(sec.valid ? &sec.sa : nullptr, FALSE, DISPLAY_RESTORE_MUTEX_NAME);
        if (m_mtx) {
            DWORD wr = WaitForSingleObject(m_mtx, timeoutMs);
            m_owned = (wr == WAIT_OBJECT_0 || wr == WAIT_ABANDONED);
        }
    }
    ~ScopedDisplayRestoreLock() {
        if (m_mtx) {
            if (m_owned) ReleaseMutex(m_mtx);
            CloseHandle(m_mtx);
        }
    }
    ScopedDisplayRestoreLock(const ScopedDisplayRestoreLock&) = delete;
    ScopedDisplayRestoreLock& operator=(const ScopedDisplayRestoreLock&) = delete;
    bool owned() const { return m_owned; }
private:
    HANDLE m_mtx = nullptr;
    bool m_owned = false;
};

inline void write_active_data_dir_reg(const std::string& dataDirUtf8) {
    if (dataDirUtf8.empty()) return;
    std::wstring w = utf8_to_wide(dataDirUtf8);
    HKEY hk = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Desk2XR", 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &hk, nullptr) == ERROR_SUCCESS) {
        DWORD cb = static_cast<DWORD>((w.size() + 1) * sizeof(wchar_t));
        RegSetValueExW(hk, L"ActiveDataDir", 0, REG_SZ, reinterpret_cast<const BYTE*>(w.c_str()), cb);
        RegCloseKey(hk);
    }
}

inline std::string read_active_data_dir_reg() {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Desk2XR", 0, KEY_READ, &hk) != ERROR_SUCCESS) {
        return {};
    }
    DWORD type = 0, cb = 0;
    std::string out;
    if (RegQueryValueExW(hk, L"ActiveDataDir", nullptr, &type, nullptr, &cb) == ERROR_SUCCESS &&
        type == REG_SZ && cb >= sizeof(wchar_t)) {
        std::wstring buf(cb / sizeof(wchar_t), L'\0');
        if (RegQueryValueExW(hk, L"ActiveDataDir", nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &cb) == ERROR_SUCCESS) {
            while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
            out = wide_to_utf8(buf);
        }
    }
    RegCloseKey(hk);
    return out;
}

inline bool peek_self_update_preserve_reg() {
    uint64_t untilUnix = 0;
    DWORD sz = sizeof(untilUnix), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Desk2XR", L"SelfUpdatePreserveUntilUnix",
                     RRF_RT_REG_QWORD, &type, &untilUnix, &sz) == ERROR_SUCCESS && untilUnix > 0) {
        uint64_t now = static_cast<uint64_t>(std::time(nullptr));
        return now <= untilUnix;
    }
    return false;
}

inline bool consume_self_update_preserve_reg() {
    bool active = peek_self_update_preserve_reg();
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Desk2XR", 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS) {
        RegDeleteValueW(hk, L"SelfUpdatePreserveUntilUnix");
        RegCloseKey(hk);
    }
    return active;
}

struct DisplayStreamHealthSnapshot {
    size_t healthy_monitor_streams = 0;
    size_t healthy_secure_monitor_streams = 0;
    size_t healthy_app_or_shell_streams = 0;
    size_t total_open_video_streams = 0;
    int64_t ms_since_client_activity = -1;
    bool raw_secure_desktop = false;
    bool secure_control_operational = false;
};

struct DisplayVisibilitySafetyEvaluator {
    static constexpr int64_t kInitialConnectGraceMs       = 18000;
    static constexpr int64_t kTopologyTransitionGraceMs   = 12000;
    static constexpr int64_t kStreamLossTimeoutMs         = 12000;
    static constexpr int64_t kUncontrollableSecureGraceMs = 1200;
    static constexpr int64_t kStalledSecureStreamGraceMs  = 5500;

    bool activeGuard = false;
    bool hadHealthyStream = false;
    int64_t guardEnteredMs = 0;
    int64_t graceUntilMs = 0;
    int64_t lastHealthyMs = 0;
    int64_t secureUnhandledSinceMs = 0;

    void reset() {
        activeGuard = false;
        hadHealthyStream = false;
        guardEnteredMs = 0;
        graceUntilMs = 0;
        lastHealthyMs = 0;
        secureUnhandledSinceMs = 0;
    }

    void sync_grace_until(int64_t untilMs) {
        if (untilMs > graceUntilMs) {
            graceUntilMs = untilMs;
        }
    }

    void notify_transition_grace(int64_t nowMs, int64_t durationMs = kTopologyTransitionGraceMs) {
        sync_grace_until(nowMs + durationMs);
    }

    const char* evaluate(bool hiddenPhysicalMode, const DisplayStreamHealthSnapshot& snap, int64_t nowMs) {
        if (!hiddenPhysicalMode) {
            reset();
            return nullptr;
        }
        if (!activeGuard) {
            activeGuard = true;
            hadHealthyStream = false;
            guardEnteredMs = nowMs;
            graceUntilMs = std::max(graceUntilMs, nowMs + kInitialConnectGraceMs);
            lastHealthyMs = nowMs;
            secureUnhandledSinceMs = 0;
        }

        // 1. Secure Desktop (UAC / Winlogon / Lock screen) takes top priority so the user is never
        //    trapped on an unseen/unclickable UAC prompt while physical monitors are detached or blacked out.
        if (snap.raw_secure_desktop) {
            bool secureDisplayed = snap.secure_control_operational && (snap.healthy_secure_monitor_streams > 0);
            if (secureDisplayed) {
                secureUnhandledSinceMs = 0;
                hadHealthyStream = true;
                lastHealthyMs = nowMs;
                return nullptr;
            }
            if (secureUnhandledSinceMs == 0) {
                secureUnhandledSinceMs = nowMs;
            }
            const int64_t limitMs = snap.secure_control_operational
                ? kStalledSecureStreamGraceMs
                : kUncontrollableSecureGraceMs;
            if ((nowMs - secureUnhandledSinceMs) >= limitMs) {
                reset();
                return snap.secure_control_operational
                    ? "secure_desktop_stream_stalled"
                    : "secure_desktop_uncontrollable_in_xr";
            }
            return nullptr;
        }
        secureUnhandledSinceMs = 0;

        // 2. Normal desktop stream delivery + client decode acknowledgement check
        //    (Allow App-Window-Only / Shell-Only AR-Only sessions without requiring a monitor window.)
        if (snap.healthy_monitor_streams > 0 || snap.healthy_app_or_shell_streams > 0) {
            hadHealthyStream = true;
            lastHealthyMs = nowMs;
            return nullptr;
        }

        // 2b. Connected control session with 0 open video windows (e.g. Close All, Monitors tab,
        //     or focusing a 2nd PC while heartbeating /api/ping every 4s).
        if (!snap.raw_secure_desktop &&
            snap.total_open_video_streams == 0 &&
            snap.ms_since_client_activity >= 0 &&
            snap.ms_since_client_activity <= 7500) {
            const int64_t activityMs = std::max<int64_t>(0, nowMs - snap.ms_since_client_activity);
            hadHealthyStream = true;
            lastHealthyMs = std::max(lastHealthyMs, activityMs);
            return nullptr;
        }

        if (nowMs < graceUntilMs) {
            return nullptr;
        }

        if (!hadHealthyStream) {
            if ((nowMs - guardEnteredMs) >= kInitialConnectGraceMs) {
                reset();
                return "initial_monitor_stream_timeout";
            }
            return nullptr;
        }

        if ((nowMs - lastHealthyMs) >= kStreamLossTimeoutMs) {
            reset();
            return "monitor_stream_lost_or_stalled";
        }
        return nullptr;
    }
};

inline bool is_ar_only_allowed_on_current_desktop(
    bool rawSecureOrNonDefault,
    bool secureControlAllowed,
    bool sysBridgeAvailable
) noexcept {
    if (!rawSecureOrNonDefault) return true;
    return secureControlAllowed && sysBridgeAvailable;
}

inline bool is_input_desktop_non_default_display_check() {
    HDESK hd = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (hd) {
        wchar_t deskName[128]{};
        DWORD needed = 0;
        bool nonDefault = GetUserObjectInformationW(hd, UOI_NAME, deskName, sizeof(deskName), &needed) &&
                          (_wcsicmp(deskName, L"Default") != 0);
        CloseDesktop(hd);
        return nonDefault;
    }
    return GetLastError() == ERROR_ACCESS_DENIED;
}

class DisplayTopologyManager {
public:
    struct SavedPhysMonitor {
        std::string device_name;
        std::string monitor_device_path;
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        int hz = 60;
        bool is_primary = false;
        uint16_t edid_mfg_id = 0;
        uint16_t edid_prod_id = 0;
        uint64_t pixel_rate = 0;
        uint32_t vsync_num = 0;
        uint32_t vsync_den = 0;
        uint32_t rotation = DISPLAYCONFIG_ROTATION_IDENTITY;
        uint32_t scaling = DISPLAYCONFIG_SCALING_PREFERRED;
        bool has_signal_info = false;
        DISPLAYCONFIG_VIDEO_SIGNAL_INFO signal_info{};
    };

    struct VirtualModeSpec {
        int width = 1920;
        int height = 1080;
        int hz = 60;
        int dpi = 0;
        bool customized = false;
    };

    struct FitWindowResult {
        bool ok = false;
        std::string error;
        int fitted_count = 0;
        std::vector<std::string> titles;
    };

    DisplayTopologyManager(std::string exeDir, std::function<size_t()> activeStreamsFn)
        : m_dataDir(exeDir),
          m_flagPath(exeDir + "\\ar_only_active.json"),
          m_preserveUpdateFlagPath(exeDir + "\\self_update_preserve_topology.flag"),
          m_activeStreamsFn(std::move(activeStreamsFn)),
          m_lastClientActivity(std::chrono::steady_clock::now()) {}

    ~DisplayTopologyManager() { stop(); }

    void start() {
        ScopedDisplayRestoreLock restoreGuard;
        write_active_data_dir_reg(m_dataDir);
        m_stop.store(false);
        m_userRequestedVirtualCount = 0;
        m_preArVirtualCount = 0;
        m_headlessAutoVirt = false;

        bool recentSelfUpdate = consume_self_update_preserve_reg();
        {
            std::wstring pFlagW = utf8_to_wide(m_preserveUpdateFlagPath);
            std::ifstream pifs(std::filesystem::path(pFlagW), std::ios::binary);
            if (pifs.good()) {
                long long ts = 0;
                pifs >> ts;
                pifs.close();
                DeleteFileW(pFlagW.c_str());
                if (ts > 0 && std::abs(static_cast<long long>(std::time(nullptr)) - ts) <= 300) {
                    recentSelfUpdate = true;
                }
            }
        }

        bool preservedArOnly = false;
        m_shuttingDown.store(false);
        std::ifstream ifs(std::filesystem::path(utf8_to_wide(m_flagPath)), std::ios::binary);
        if (ifs.good()) {
            ifs.close();
            if (recentSelfUpdate) {
                int availPhys = 0, activePhys = 0, availVirt = 0, activeVirt = 0;
                if (query_ccd_counts(availPhys, activePhys, availVirt, activeVirt) &&
                    activeVirt >= 1 && activePhys == 0) {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    load_saved_state_from_disk();
                    m_lastObservedAvailPhys = availPhys;
                    m_arOnlyMode.store(true);
                    touch_activity();
                    preservedArOnly = true;
                    DESK2XR_LOG_INFO("[display] Preserved AR-Only Mode across Host self-update (virtual=%d)", activeVirt);
                }
            }
            if (!preservedArOnly) {
                load_saved_state_from_disk();
                m_preArVirtualCount = 0;
                DESK2XR_LOG_INFO("[display] Found stale ar_only_active.json on startup; restoring physical displays...");
                std::string err;
                set_ar_only_mode(false, 0, err);
            }
        }

        if (!preservedArOnly) {
            std::lock_guard<std::mutex> lock(m_mutex);
            int availPhys = 0, activePhys = 0, availVirt = 0, activeVirt = 0;
            if (query_ccd_counts(availPhys, activePhys, availVirt, activeVirt)) {
                m_lastObservedAvailPhys = availPhys;
                if (availPhys > 0) {
                    if (activePhys < availPhys || activeVirt > 0) {
                        m_preArVirtualCount = 0;
                        std::string err;
                        restore_all_displays_locked(err, m_savedPhys.empty());
                    } else {
                        ensure_physical_primary_locked(false);
                    }
                } else {
                    m_headlessAutoVirt = true;
                    if (activeVirt != 1) {
                        std::string err;
                        set_virtual_count_locked(1, err);
                    }
                }
            } else {
                ensure_physical_primary_locked(false);
            }
        }

        auto initMons = enumerate_monitors();
        sync_virtual_slots_from_active(initMons);
        m_activeVirtualSlots = detect_active_virtual_slots_locked(initMons);
        m_desiredVirtualCount = static_cast<int>(m_activeVirtualSlots.size());

        m_watchdogThread = std::thread(&DisplayTopologyManager::watchdog_loop, this);
        m_hotkeyThread = std::thread(&DisplayTopologyManager::hotkey_loop, this);
    }

    void stop() {
        if (m_stop.exchange(true)) return;
        if (m_arOnlyMode.load()) {
            std::string err;
            set_ar_only_mode(false, 0, err);
        }
        DWORD hkTid = m_hotkeyTid.load();
        if (hkTid != 0) {
            PostThreadMessageW(hkTid, WM_QUIT, 0, 0);
        }
        if (m_watchdogThread.joinable()) m_watchdogThread.join();
        if (m_hotkeyThread.joinable()) m_hotkeyThread.join();
    }

    void touch_activity() {
        std::lock_guard<std::mutex> lock(m_activityMutex);
        m_lastClientActivity = std::chrono::steady_clock::now();
    }

    int64_t ms_since_last_activity() const {
        std::chrono::steady_clock::time_point last;
        {
            std::lock_guard<std::mutex> lock(m_activityMutex);
            last = m_lastClientActivity;
        }
        auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - last
        ).count();
        return diff < 0 ? 0 : diff;
    }

    bool is_ar_only_mode() const { return m_arOnlyMode.load(); }

    uint64_t topology_epoch() const { return m_topologyEpoch.load(); }

    bool is_vdd_available() const {
        if (WaitNamedPipeW(L"\\\\.\\pipe\\MTTVirtualDisplayPipe", 200)) {
            return true;
        }
        for (DWORD i = 0;; ++i) {
            DISPLAY_DEVICEW dd{};
            dd.cb = sizeof(dd);
            if (!EnumDisplayDevicesW(nullptr, i, &dd, 0)) break;
            if (wcsstr(dd.DeviceID, L"MttVDD") != nullptr ||
                wcsstr(dd.DeviceString, L"Virtual Display Driver") != nullptr) {
                return true;
            }
        }
        return false;
    }

    std::string get_state_json() {
        auto mons = enumerate_monitors();
        int virt = 0, phys = 0;
        for (const auto& m : mons) {
            if (m.is_virtual) virt++;
            else phys++;
        }
        bool arOnly = m_arOnlyMode.load() && (phys == 0);
        bool blackout = ScreenToolsManager::instance().is_blackout_enabled() && !arOnly && (phys > 0);
        std::ostringstream oss;
        oss << "{\"ok\":true"
            << ",\"vdd_available\":" << (is_vdd_available() ? "true" : "false")
            << ",\"ar_only_mode\":" << (arOnly ? "true" : "false")
            << ",\"physical_blackout\":" << (blackout ? "true" : "false")
            << ",\"virtual_count\":" << virt
            << ",\"physical_active_count\":" << phys
            << "}";
        return oss.str();
    }

    bool set_virtual_count(
        int count, std::string& errOut,
        int defW = 0, int defH = 0, int defHz = 0, int defDpi = 0
    ) {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto mons = enumerate_monitors();
        sync_virtual_slots_from_active(mons);
        std::set<int> activeBefore = detect_active_virtual_slots_locked(mons);
        apply_default_spec_to_inactive_slots_locked(activeBefore, defW, defH, defHz, defDpi);
        m_userRequestedVirtualCount = std::max(0, std::min(4, count));
        m_headlessAutoVirt = false;
        return set_virtual_count_locked(count, errOut, false);
    }

    bool add_virtual_monitor(std::string& outAddedId, std::string& errOut,
                             int reqW = 0, int reqH = 0, int reqHz = 0, int reqDpi = 0) {
        std::lock_guard<std::mutex> lock(m_mutex);
        outAddedId.clear();
        m_headlessAutoVirt = false;

        auto availVddTargets = collect_sorted_vdd_targets();
        if (availVddTargets.empty()) {
            errOut = "vdd_targets_unavailable";
            return false;
        }
        auto mons = enumerate_monitors();
        sync_virtual_slots_from_active(mons);
        std::set<int> activeSlots = detect_active_virtual_slots_locked(mons);
        int maxSlots = std::min(4, static_cast<int>(availVddTargets.size()));
        int nextSlot = -1;
        for (int s = 0; s < maxSlots; ++s) {
            if (!activeSlots.count(s)) {
                nextSlot = s;
                break;
            }
        }
        if (nextSlot < 0) {
            errOut = "max_virtual_monitors_reached";
            return false;
        }

        apply_default_spec_to_inactive_slots_locked(activeSlots, reqW, reqH, reqHz, reqDpi);

        std::set<int> nextSlots = activeSlots;
        nextSlots.insert(nextSlot);
        m_userRequestedVirtualCount = static_cast<int>(nextSlots.size());
        if (!apply_virtual_slots_locked(nextSlots, errOut, false)) {
            return false;
        }
        recompact_layout_after_resize_locked();
        bump_topology_epoch();
        outAddedId = "VIRTUAL" + std::to_string(nextSlot + 1);
        DESK2XR_LOG_INFO("[display] Added virtual monitor %s (active=%zu)", outAddedId.c_str(), nextSlots.size());
        return true;
    }

    bool remove_virtual_monitor(const std::string& id, std::string& errOut) {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto mons = enumerate_monitors();
        sync_virtual_slots_from_active(mons);

        const MonitorSource* target = nullptr;
        for (const auto& m : mons) {
            if (m.id == id || m.device_name == id) {
                target = &m;
                break;
            }
        }
        if (!target) {
            errOut = "monitor_not_found";
            return false;
        }
        if (!target->is_virtual) {
            errOut = "not_virtual_monitor";
            return false;
        }

        int targetSlot = parse_virtual_slot_idx(target->id);
        std::set<int> activeSlots = detect_active_virtual_slots_locked(mons);
        if (targetSlot < 0 || !activeSlots.count(targetSlot)) {
            errOut = "virtual_slot_not_found";
            return false;
        }

        if (m_arOnlyMode.load() && activeSlots.size() <= 1) {
            errOut = "cannot_remove_last_in_ar_only";
            return false;
        }

        int availPhys = 0, activePhys = 0, availVirt = 0, activeVirt = 0;
        if (query_ccd_counts(availPhys, activePhys, availVirt, activeVirt) &&
            availPhys == 0 && activePhys == 0 && activeSlots.size() <= 1) {
            errOut = "cannot_remove_last_headless_display";
            return false;
        }

        std::string removedId = target->id;
        std::set<int> nextSlots = activeSlots;
        nextSlots.erase(targetSlot);
        m_savedLayoutById.erase(removedId);
        m_headlessAutoVirt = false;
        m_userRequestedVirtualCount = static_cast<int>(nextSlots.size());

        if (!apply_virtual_slots_locked(nextSlots, errOut)) {
            return false;
        }
        m_virtualSlots[targetSlot] = m_defaultVirtualSpec.customized ? m_defaultVirtualSpec : VirtualModeSpec{};
        recompact_layout_after_resize_locked();
        bump_topology_epoch();
        DESK2XR_LOG_INFO("[display] Removed virtual monitor %s (remaining=%zu)", removedId.c_str(), nextSlots.size());
        return true;
    }

    bool set_monitor_resolution(const std::string& id, int width, int height, int hz, std::string& errOut, int dpiPercent = 0) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (width < 480 || height < 480 || std::max(width, height) < 640 || hz < 30 || hz > 240) {
            errOut = "invalid_resolution";
            return false;
        }
        auto findTarget = [](const std::vector<MonitorSource>& list, const std::string& targetId) -> const MonitorSource* {
            for (const auto& m : list) {
                if (m.id == targetId || m.device_name == targetId) return &m;
            }
            return nullptr;
        };
        auto mons = enumerate_monitors();
        const MonitorSource* target = findTarget(mons, id);
        if (!target) {
            errOut = "monitor_not_found";
            return false;
        }
        if (!target->is_virtual) {
            errOut = "not_virtual_monitor";
            return false;
        }
        const int prevDpi = (target->dpi_percent >= 100 && target->dpi_percent <= 300) ? target->dpi_percent : 0;
        const int effectiveDpi = (dpiPercent >= 100 && dpiPercent <= 300) ? dpiPercent : prevDpi;

        ensure_live_vdd_mode_ready_locked(id, width, height, hz);
        mons = enumerate_monitors();
        target = findTarget(mons, id);
        if (!target || !target->is_virtual) {
            errOut = "monitor_not_found_after_reload";
            return false;
        }

        if (!apply_monitor_resolution_raw(*target, width, height, hz, errOut)) {
            return false;
        }

        bool dpiApplied = false;
        if (effectiveDpi >= 100 && effectiveDpi <= 300) {
            std::this_thread::sleep_for(std::chrono::milliseconds(80));
            dpiApplied = apply_monitor_dpi_percent(*target, effectiveDpi);
        }

        recompact_layout_after_resize_locked();
        bump_topology_epoch();
        if (target->id.rfind("VIRTUAL", 0) == 0 && target->id.size() >= 8) {
            int idx = std::atoi(target->id.c_str() + 7) - 1;
            if (idx >= 0 && idx < 4) {
                int savedDpi = (effectiveDpi >= 100) ? effectiveDpi : m_virtualSlots[idx].dpi;
                m_virtualSlots[idx] = { width, height, hz, savedDpi, true };
            }
        }
        DESK2XR_LOG_INFO("[display] Resolution changed: %s (%s) -> %dx%d @ %dHz (dpi=%d applied=%d)",
                         target->id.c_str(), target->device_name.c_str(), width, height, hz,
                         effectiveDpi, dpiApplied ? 1 : 0);
        return true;
    }

    bool set_monitor_dpi(const std::string& id, int dpiPercent, std::string& errOut) {
        if (dpiPercent < 100 || dpiPercent > 300) {
            errOut = "invalid_dpi";
            return false;
        }
        std::lock_guard<std::mutex> lock(m_mutex);
        auto mons = enumerate_monitors();
        const MonitorSource* target = nullptr;
        for (const auto& m : mons) {
            if (m.id == id || m.device_name == id) {
                target = &m;
                break;
            }
        }
        if (!target) {
            errOut = "monitor_not_found";
            return false;
        }
        if (!target->is_virtual) {
            errOut = "not_virtual_monitor";
            return false;
        }
        if (!apply_monitor_dpi_percent(*target, dpiPercent)) {
            errOut = "dpi_apply_failed";
            return false;
        }
        if (target->id.rfind("VIRTUAL", 0) == 0 && target->id.size() >= 8) {
            int idx = std::atoi(target->id.c_str() + 7) - 1;
            if (idx >= 0 && idx < 4) {
                m_virtualSlots[idx] = { target->width, target->height, target->refresh_hz, dpiPercent, true };
            }
        }
        bump_topology_epoch();
        DESK2XR_LOG_INFO("[display] DPI changed: %s (%s) -> %d%%",
                         target->id.c_str(), target->device_name.c_str(), dpiPercent);
        return true;
    }

    struct AspectCandidateMode {
        int width = 0;
        int height = 0;
        int hz = 60;
        DWORD orientation = DMDO_DEFAULT;
    };

    static bool pick_best_aspect_mode(
        const std::vector<AspectCandidateMode>& modes,
        double targetRatio,
        int64_t anchorArea,
        int prefHz,
        AspectCandidateMode& outBest
    ) {
        if (modes.empty() || targetRatio <= 0.05) return false;
        double clampedRatio = std::clamp(targetRatio, 0.35, 3.65);
        int64_t safeAnchor = std::clamp<int64_t>(anchorArea, 750000LL, 9500000LL);
        double logAnchor = std::log(static_cast<double>(safeAnchor));

        double bestScore = 1e18;
        bool found = false;
        for (const auto& m : modes) {
            if (m.width < 720 || m.height < 720) continue;
            int64_t area = static_cast<int64_t>(m.width) * static_cast<int64_t>(m.height);
            if (area < 750000LL || area > 9600000LL) continue;
            double mr = static_cast<double>(m.width) / static_cast<double>(m.height);
            double aspectErr = std::abs(std::log(mr / clampedRatio));
            double areaErr = std::abs(std::log(static_cast<double>(area)) - logAnchor);
            double hzPenalty = (m.hz == prefHz) ? 0.0 : ((m.hz == 72 || m.hz == 60) ? 0.02 : 0.06);
            double score = aspectErr * 6.0 + areaErr * 1.0 + hzPenalty;
            if (!found || score < bestScore) {
                bestScore = score;
                outBest = m;
                found = true;
            }
        }
        return found;
    }

    static bool is_monitor_cloned_in_ccd(const MonitorSource& target) {
        UINT32 numPaths = 0, numModes = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &numPaths, &numModes) != ERROR_SUCCESS || numPaths == 0) {
            return false;
        }
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &numPaths, paths.data(), &numModes, modes.data(), nullptr) != ERROR_SUCCESS) {
            return false;
        }
        paths.resize(numPaths);
        const DISPLAYCONFIG_PATH_INFO* targetPath = nullptr;
        for (const auto& p : paths) {
            if ((p.flags & DISPLAYCONFIG_PATH_ACTIVE) &&
                same_luid(p.targetInfo.adapterId, target.ccd_adapter_id) &&
                p.targetInfo.id == target.ccd_target_id) {
                targetPath = &p;
                break;
            }
        }
        if (!targetPath) return false;
        int sharingCount = 0;
        for (const auto& p : paths) {
            if ((p.flags & DISPLAYCONFIG_PATH_ACTIVE) &&
                same_luid(p.sourceInfo.adapterId, targetPath->sourceInfo.adapterId) &&
                p.sourceInfo.id == targetPath->sourceInfo.id) {
                sharingCount++;
            }
        }
        return sharingCount > 1;
    }

    bool adapt_monitor_aspect(
        const std::string& id,
        double targetRatio,
        int64_t anchorArea,
        int& outW,
        int& outH,
        int& outHz,
        bool& outChanged,
        std::string& errOut
    ) {
        outChanged = false;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto mons = enumerate_monitors();
        const MonitorSource* target = nullptr;
        for (const auto& m : mons) {
            if (m.id == id || m.device_name == id) {
                target = &m;
                break;
            }
        }
        if (!target) {
            errOut = "monitor_not_found";
            return false;
        }
        if (!target->is_virtual) {
            errOut = "not_virtual_monitor";
            return false;
        }
        if (is_monitor_cloned_in_ccd(*target)) {
            outW = target->width;
            outH = target->height;
            outHz = target->refresh_hz;
            outChanged = false;
            DESK2XR_LOG_INFO("[display] Skipping aspect adaptation for %s while in duplicate/clone mode", target->id.c_str());
            return true;
        }

        ensure_live_vdd_mode_ready_locked(id, 3840, 2160, 72);
        mons = enumerate_monitors();
        target = nullptr;
        for (const auto& m : mons) {
            if (m.id == id || m.device_name == id) {
                target = &m;
                break;
            }
        }
        if (!target || !target->is_virtual) {
            errOut = "monitor_not_found_after_reload";
            return false;
        }

        std::wstring devW = utf8_to_wide(target->device_name);
        auto collectModes = [&]() -> std::vector<AspectCandidateMode> {
            std::vector<AspectCandidateMode> list;
            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            for (DWORD i = 0; EnumDisplaySettingsExW(devW.c_str(), i, &dm, EDS_ROTATEDMODE); ++i) {
                int w = static_cast<int>(dm.dmPelsWidth);
                int h = static_cast<int>(dm.dmPelsHeight);
                int hz = static_cast<int>(dm.dmDisplayFrequency);
                if (w < 720 || h < 720 || hz < 50 || hz > 120) continue;
                bool wantPortrait = (w < h);
                if (!wantPortrait && dm.dmDisplayOrientation != DMDO_DEFAULT) continue;
                if (wantPortrait && dm.dmDisplayOrientation != DMDO_90 && dm.dmDisplayOrientation != DMDO_DEFAULT) continue;
                list.push_back({ w, h, hz, dm.dmDisplayOrientation });
            }
            return list;
        };

        auto modes = collectModes();
        if (modes.empty()) {
            errOut = "no_modes_available";
            return false;
        }

        int prefHz = (target->refresh_hz >= 50) ? target->refresh_hz : 72;
        int64_t effectiveAnchor = (anchorArea > 0)
            ? anchorArea
            : (static_cast<int64_t>(target->width) * static_cast<int64_t>(target->height));
        AspectCandidateMode best{};
        if (!pick_best_aspect_mode(modes, targetRatio, effectiveAnchor, prefHz, best)) {
            errOut = "no_matching_aspect_mode";
            return false;
        }

        outW = best.width;
        outH = best.height;
        outHz = best.hz;
        if (best.width == target->width && best.height == target->height) {
            outChanged = false;
            return true;
        }

        const int prevDpi = (target->dpi_percent >= 100 && target->dpi_percent <= 300) ? target->dpi_percent : 0;
        if (!apply_monitor_resolution_raw(*target, best.width, best.height, best.hz, errOut)) {
            return false;
        }
        if (prevDpi >= 100) {
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
            apply_monitor_dpi_percent(*target, prevDpi);
        }

        recompact_layout_after_resize_locked();
        bump_topology_epoch();
        if (target->id.rfind("VIRTUAL", 0) == 0 && target->id.size() >= 8) {
            int idx = std::atoi(target->id.c_str() + 7) - 1;
            if (idx >= 0 && idx < 4) {
                int savedDpi = (prevDpi >= 100) ? prevDpi : m_virtualSlots[idx].dpi;
                m_virtualSlots[idx] = { best.width, best.height, best.hz, savedDpi, true };
            }
        }
        outChanged = true;
        DESK2XR_LOG_INFO("[display] Aspect adapted: %s -> %dx%d @ %dHz (ratio=%.3f)",
                         target->id.c_str(), best.width, best.height, best.hz, targetRatio);
        return true;
    }

    bool set_monitor_layout(const std::vector<MonitorLayoutEntry>& entries, std::string& errOut) {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto mons = enumerate_monitors();
        if (mons.empty()) {
            errOut = "no_monitors";
            return false;
        }
        if (mons.size() == 1) {
            return true;
        }

        std::vector<SolvedMonitorRect> req;
        req.reserve(mons.size());
        for (const auto& m : mons) {
            SolvedMonitorRect sr;
            sr.id = m.id;
            sr.device_name = m.device_name;
            sr.x = m.rect.left;
            sr.y = m.rect.top;
            sr.width = m.width;
            sr.height = m.height;
            sr.is_primary = m.is_primary;
            sr.is_virtual = m.is_virtual;
            for (const auto& e : entries) {
                if (e.id == m.id || e.id == m.device_name) {
                    sr.x = e.x;
                    sr.y = e.y;
                    break;
                }
            }
            req.push_back(std::move(sr));
        }

        auto solved = solve_connected_monitor_layout(std::move(req));
        if (!apply_solved_layout_locked(solved, errOut)) {
            return false;
        }
        for (const auto& s : solved) {
            m_savedLayoutById[s.id] = { s.x, s.y };
        }
        bump_topology_epoch();
        DESK2XR_LOG_INFO("[display] Applied custom monitor layout (%zu monitors)", solved.size());
        return true;
    }

    void recompact_layout_after_resize_locked() {
        auto postMons = enumerate_monitors();
        if (postMons.size() < 2) return;
        std::vector<SolvedMonitorRect> req;
        req.reserve(postMons.size());
        for (const auto& m : postMons) {
            req.push_back({ m.id, m.device_name, m.rect.left, m.rect.top, m.width, m.height, m.is_primary, m.is_virtual });
        }
        auto solved = solve_connected_monitor_layout(std::move(req));
        bool moved = false;
        for (const auto& s : solved) {
            for (const auto& m : postMons) {
                if (m.id == s.id && (m.rect.left != s.x || m.rect.top != s.y)) {
                    moved = true;
                    break;
                }
            }
            if (moved) break;
        }
        if (!moved) return;
        std::string layoutErr;
        if (apply_solved_layout_locked(solved, layoutErr)) {
            for (const auto& s : solved) {
                m_savedLayoutById[s.id] = { s.x, s.y };
            }
        }
    }

    FitWindowResult fit_overflowing_windows(const std::string& id) {
        FitWindowResult res;
        auto mons = enumerate_monitors();
        const MonitorSource* target = nullptr;
        for (const auto& m : mons) {
            if (m.id == id || m.device_name == id) {
                target = &m;
                break;
            }
        }
        if (!target) {
            res.error = "monitor_not_found";
            return res;
        }

        const RECT monRc = target->rect;
        const int monW = monRc.right - monRc.left;
        const int monH = monRc.bottom - monRc.top;
        RECT workRc = target->work_rect;
        if (workRc.right <= workRc.left || workRc.bottom <= workRc.top) {
            workRc = monRc;
        }
        const int workW = workRc.right - workRc.left;
        const int workH = workRc.bottom - workRc.top;

        struct FitCtx {
            const MonitorSource* target;
            RECT monRc;
            int monW;
            int monH;
            RECT workRc;
            int workW;
            int workH;
            DWORD selfPid;
            FitWindowResult* res;
        } ctx{ target, monRc, monW, monH, workRc, workW, workH, GetCurrentProcessId(), &res };

        EnumWindows([](HWND hwnd, LPARAM lparam) -> BOOL {
            auto* c = reinterpret_cast<FitCtx*>(lparam);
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

            wchar_t clsBuf[128]{};
            int clsLen = GetClassNameW(hwnd, clsBuf, 128);
            if (clsLen > 0) {
                if (_wcsicmp(clsBuf, L"Progman") == 0 ||
                    _wcsicmp(clsBuf, L"WorkerW") == 0 ||
                    _wcsicmp(clsBuf, L"Shell_TrayWnd") == 0 ||
                    _wcsicmp(clsBuf, L"SecondaryTrayWnd") == 0 ||
                    _wcsicmp(clsBuf, L"Windows.UI.Core.CoreWindow") == 0 ||
                    _wcsicmp(clsBuf, L"XamlExplorerHostIslandWindow") == 0) {
                    return TRUE;
                }
            }

            RECT winRc{};
            if (!GetWindowRect(hwnd, &winRc)) return TRUE;
            RECT visRc{};
            if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &visRc, sizeof(visRc)))) {
                visRc = winRc;
            }
            const int visW = visRc.right - visRc.left;
            const int visH = visRc.bottom - visRc.top;
            if (visW < 120 || visH < 80) return TRUE;

            const bool nearOrigin = (std::abs(visRc.left - c->monRc.left) <= 24 && std::abs(visRc.top - c->monRc.top) <= 24);
            const bool assignedToMon = (MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST) == c->target->hmon) || nearOrigin;
            if (!assignedToMon) return TRUE;

            LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
            const bool isBorderless = ((style & WS_CAPTION) == 0);
            bool fitted = false;

            if (isBorderless) {
                const bool overflow = (visW > c->monW + 2 || visH > c->monH + 2 ||
                    ((visW >= c->monW || visH >= c->monH) &&
                     (visRc.left < c->monRc.left - 2 || visRc.top < c->monRc.top - 2 ||
                      visRc.right > c->monRc.right + 2 || visRc.bottom > c->monRc.bottom + 2)));
                if (overflow) {
                    if (SetWindowPos(hwnd, nullptr, c->monRc.left, c->monRc.top, c->monW, c->monH,
                                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS)) {
                        fitted = true;
                    }
                }
            } else if ((style & WS_THICKFRAME) != 0 && !IsZoomed(hwnd)) {
                const bool overflow = (visW > c->workW + 4 || visH > c->workH + 4 ||
                    visRc.left < c->workRc.left - 4 || visRc.top < c->workRc.top - 4 ||
                    visRc.right > c->workRc.right + 4 || visRc.bottom > c->workRc.bottom + 4);
                if (overflow) {
                    int newVisW = std::min(visW, c->workW);
                    int newVisH = std::min(visH, c->workH);
                    int newVisX = std::max<int>(c->workRc.left, std::min<int>(visRc.left, c->workRc.right - newVisW));
                    int newVisY = std::max<int>(c->workRc.top, std::min<int>(visRc.top, c->workRc.bottom - newVisH));

                    int dxLeft = winRc.left - visRc.left;
                    int dyTop = winRc.top - visRc.top;
                    int dwExtra = (winRc.right - winRc.left) - visW;
                    int dhExtra = (winRc.bottom - winRc.top) - visH;
                    if (SetWindowPos(hwnd, nullptr, newVisX + dxLeft, newVisY + dyTop,
                                     newVisW + dwExtra, newVisH + dhExtra,
                                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS)) {
                        fitted = true;
                    }
                }
            }

            if (fitted) {
                std::string label;
                int titleLen = GetWindowTextLengthW(hwnd);
                if (titleLen > 0) {
                    std::wstring tw(titleLen + 1, L'\0');
                    int copied = GetWindowTextW(hwnd, tw.data(), titleLen + 1);
                    if (copied > 0) {
                        tw.resize(copied);
                        label = wide_to_utf8(tw);
                    }
                }
                if (label.empty()) {
                    label = get_process_basename(hwnd);
                }
                if (label.empty()) {
                    label = "Window";
                }
                c->res->fitted_count++;
                c->res->titles.push_back(std::move(label));
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));

        res.ok = true;
        DESK2XR_LOG_INFO("[display] Fit windows on %s: fitted=%d", target->id.c_str(), res.fitted_count);
        return res;
    }

    bool set_ar_only_mode(
        bool enable, int requestedVirtualCount, std::string& errOut,
        int defW = 0, int defH = 0, int defHz = 0, int defDpi = 0
    ) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (enable) {
            m_shuttingDown.store(false);
            const bool secureNow = SysBridgeClient::instance().is_raw_secure_desktop_active() ||
                                   is_input_desktop_non_default_display_check();
            const bool secureOk = is_ar_only_allowed_on_current_desktop(
                secureNow,
                SysBridgeClient::instance().is_secure_desktop_control_allowed(),
                SysBridgeClient::instance().is_available()
            );
            if (!secureOk) {
                errOut = "secure_desktop_uncontrollable_in_xr";
                DESK2XR_LOG_WARN("[display] Refusing AR-Only Mode while secure desktop is uncontrollable via SysBridge");
                return false;
            }
            auto mons = enumerate_monitors();
            sync_virtual_slots_from_active(mons);
            std::set<int> activeBefore = detect_active_virtual_slots_locked(mons);
            apply_default_spec_to_inactive_slots_locked(activeBefore, defW, defH, defHz, defDpi);

            int curVirt = 0;
            int curPhys = 0;
            for (const auto& m : mons) {
                if (m.is_virtual) curVirt++;
                else curPhys++;
            }
            if (curPhys > 0) {
                m_preArVirtualCount = m_userRequestedVirtualCount;
                m_preArVirtualSlots = activeBefore;
                snapshot_physical_locked(mons);
            }
            int targetVirt = (requestedVirtualCount > 0)
                ? std::min(4, requestedVirtualCount)
                : std::max(1, m_userRequestedVirtualCount);
            if (curVirt == 0) {
                if (!set_virtual_count_locked(targetVirt, errOut, false)) {
                    return false;
                }
            }
            mons = enumerate_monitors();
            m_activeVirtualSlots = detect_active_virtual_slots_locked(mons);
            m_desiredVirtualCount = static_cast<int>(m_activeVirtualSlots.size());
            curVirt = m_desiredVirtualCount;
            if (curVirt < 1) {
                errOut = "no_active_virtual_monitor";
                return false;
            }

            std::string ccdErr;
            if (!apply_virtual_only_ccd_locked(ccdErr, false)) {
                if (curPhys == 0 && curVirt >= 1 && ccdErr == "secure_desktop_active_uac_or_lock" &&
                    is_ar_only_allowed_on_current_desktop(
                        true,
                        SysBridgeClient::instance().is_secure_desktop_control_allowed(),
                        SysBridgeClient::instance().is_available())) {
                    DESK2XR_LOG_INFO("[display] Virtual-only topology already active during controllable secure desktop; marking AR-Only active (virtual=%d)", curVirt);
                } else {
                    errOut = (ccdErr == "secure_desktop_active_uac_or_lock") ? "secure_desktop_uncontrollable_in_xr" : ccdErr;
                    return false;
                }
            }

            m_arOnlyMode.store(true);
            bump_topology_epoch();
            touch_activity();
            DESK2XR_LOG_INFO("[display] Entered AR-Only Mode (physical monitors OFF, virtual=%d)", curVirt);
            return true;
        } else {
            m_headlessAutoVirt = false;
            bool restored = restore_all_displays_locked(errOut, m_savedPhys.empty());
            m_arOnlyMode.store(false);
            auto afterMons = enumerate_monitors();
            std::set<int> activeAfter = detect_active_virtual_slots_locked(afterMons);
            for (int s = 0; s < 4; ++s) {
                if (!activeAfter.count(s)) {
                    m_virtualSlots[s] = m_defaultVirtualSpec.customized ? m_defaultVirtualSpec : VirtualModeSpec{};
                }
            }
            bump_topology_epoch();
            DeleteFileW(utf8_to_wide(m_flagPath).c_str());
            m_savedPaths.clear();
            m_savedModes.clear();
            m_savedPhys.clear();
            int ap = 0, actP = 0, av = 0, actV = 0;
            if (query_ccd_counts(ap, actP, av, actV)) {
                m_lastObservedAvailPhys = ap;
            }
            DESK2XR_LOG_INFO("[display] Exited AR-Only Mode (restored=%d)", restored ? 1 : 0);
            return restored;
        }
    }

    bool emergency_restore_from_disk(std::string& errOut) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_shuttingDown.store(true);
        m_headlessAutoVirt = false;
        m_preArVirtualCount = 0;
        m_savedPaths.clear();
        m_savedModes.clear();
        m_savedPhys.clear();

        bool hasFlagFile = false;
        {
            std::ifstream ifs(std::filesystem::path(utf8_to_wide(m_flagPath)), std::ios::binary);
            hasFlagFile = ifs.good();
        }
        if (hasFlagFile) {
            load_saved_state_from_disk();
        }

        int availPhys = 0, activePhys = 0, availVirt = 0, activeVirt = 0;
        bool ccdOk = query_ccd_counts(availPhys, activePhys, availVirt, activeVirt);
        bool needsRestore = hasFlagFile || (ccdOk && availPhys > 0 && (activePhys == 0 || activeVirt > 0));
        if (!needsRestore) {
            consume_self_update_preserve_reg();
            DeleteFileW(utf8_to_wide(m_preserveUpdateFlagPath).c_str());
            return true;
        }

        bool restored = restore_all_displays_locked(errOut, m_savedPhys.empty());
        m_arOnlyMode.store(false);
        if (restored) {
            DeleteFileW(utf8_to_wide(m_flagPath).c_str());
            DeleteFileW(utf8_to_wide(m_preserveUpdateFlagPath).c_str());
            consume_self_update_preserve_reg();
        }
        DESK2XR_LOG_INFO("[display] Emergency display restore finished (restored=%d flag=%d availPhys=%d activePhys=%d err=%s)",
                         restored ? 1 : 0, hasFlagFile ? 1 : 0, availPhys, activePhys, errOut.c_str());
        return restored;
    }

    void set_on_system_shutdown_callback(std::function<void(bool queryPhase, bool confirmedEnd)> cb) {
        std::lock_guard<std::mutex> lk(m_shutdownCbMtx);
        m_onShutdownCb = std::move(cb);
    }

    void set_stream_health_callbacks(
        std::function<DisplayStreamHealthSnapshot()> probeFn,
        std::function<void(const char* reason)> onFallbackFn
    ) {
        std::lock_guard<std::mutex> lk(m_healthCbMtx);
        m_healthProbeFn = std::move(probeFn);
        m_onSafetyFallbackFn = std::move(onFallbackFn);
    }

    void notify_display_transition_grace(int64_t durationMs = DisplayVisibilitySafetyEvaluator::kTopologyTransitionGraceMs) {
        int64_t untilMs = steady_now_ms() + durationMs;
        int64_t prev = m_transitionGraceUntilMs.load(std::memory_order_relaxed);
        while (untilMs > prev &&
               !m_transitionGraceUntilMs.compare_exchange_weak(prev, untilMs, std::memory_order_relaxed)) {}
    }

    bool disconnect_to_normal_physical(std::string& errOut) {
        ScreenToolsManager::instance().clear_blackout();
        bool ok = true;
        if (m_arOnlyMode.load()) {
            ok = set_ar_only_mode(false, 0, errOut);
        }
        int availPhys = 0, activePhys = 0, availVirt = 0, activeVirt = 0;
        if (query_ccd_counts(availPhys, activePhys, availVirt, activeVirt) &&
            availPhys > 0 && activeVirt > 0) {
            std::string vcErr;
            if (!set_virtual_count(0, vcErr) && errOut.empty()) {
                errOut = vcErr;
            }
            query_ccd_counts(availPhys, activePhys, availVirt, activeVirt);
        }
        DESK2XR_LOG_INFO("[display] Disconnected XR session -> normal physical mode (availPhys=%d activePhys=%d activeVirt=%d)",
                         availPhys, activePhys, activeVirt);
        return ok;
    }

private:
    bool query_ccd_counts(int& availPhys, int& activePhys, int& availVirt, int& activeVirt) const {
        availPhys = 0;
        activePhys = 0;
        availVirt = 0;
        activeVirt = 0;

        UINT32 numPaths = 0, numModes = 0;
        if (GetDisplayConfigBufferSizes(QDC_ALL_PATHS, &numPaths, &numModes) != ERROR_SUCCESS || numPaths == 0) {
            return false;
        }
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
        if (QueryDisplayConfig(QDC_ALL_PATHS, &numPaths, paths.data(), &numModes, modes.data(), nullptr) != ERROR_SUCCESS) {
            return false;
        }
        paths.resize(numPaths);

        using AdapterKey = std::pair<LONG, DWORD>;
        using TargetKey = std::pair<AdapterKey, UINT32>;
        std::set<TargetKey> seenAvailPhys, seenActivePhys, seenAvailVirt, seenActiveVirt;

        for (const auto& p : paths) {
            if (is_ignored_puck_sink_target(p.targetInfo.adapterId, p.targetInfo.id)) continue;
            AdapterKey tak{ p.targetInfo.adapterId.HighPart, p.targetInfo.adapterId.LowPart };
            TargetKey tk{ tak, p.targetInfo.id };
            bool vdd = is_vdd_target(p.targetInfo.adapterId, p.targetInfo.id);
            bool avail = (p.targetInfo.targetAvailable != 0);
            bool active = ((p.flags & DISPLAYCONFIG_PATH_ACTIVE) != 0);
            if (vdd) {
                if (avail && seenAvailVirt.insert(tk).second) availVirt++;
                if (active && seenActiveVirt.insert(tk).second) activeVirt++;
            } else {
                if (avail && seenAvailPhys.insert(tk).second) availPhys++;
                if (active && seenActivePhys.insert(tk).second) activePhys++;
            }
        }
        return true;
    }

    static bool is_ignored_puck_sink_target(LUID adapterId, UINT32 targetId) {
        DISPLAYCONFIG_TARGET_DEVICE_NAME tname{};
        tname.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        tname.header.size = sizeof(tname);
        tname.header.adapterId = adapterId;
        tname.header.id = targetId;
        if (DisplayConfigGetDeviceInfo(&tname.header) == ERROR_SUCCESS) {
            if (wcsstr(tname.monitorDevicePath, L"TCL03D4") != nullptr ||
                wcsstr(tname.monitorFriendlyDeviceName, L"AXR Puck") != nullptr) {
                return true;
            }
        }
        return false;
    }

    static bool has_ignored_puck_sink_connected() {
        UINT32 numPaths = 0, numModes = 0;
        if (GetDisplayConfigBufferSizes(QDC_ALL_PATHS, &numPaths, &numModes) != ERROR_SUCCESS || numPaths == 0) {
            return false;
        }
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
        if (QueryDisplayConfig(QDC_ALL_PATHS, &numPaths, paths.data(), &numModes, modes.data(), nullptr) != ERROR_SUCCESS) {
            return false;
        }
        paths.resize(numPaths);
        for (const auto& p : paths) {
            if (p.targetInfo.targetAvailable != 0 &&
                is_ignored_puck_sink_target(p.targetInfo.adapterId, p.targetInfo.id)) {
                return true;
            }
        }
        return false;
    }

    static bool is_vdd_target(LUID adapterId, UINT32 targetId) {
        return is_vdd_ccd_target(adapterId, targetId);
    }

    static int parse_virtual_slot_idx(const std::string& id) {
        if (id.rfind("VIRTUAL", 0) == 0 && id.size() >= 8) {
            int num = std::atoi(id.c_str() + 7);
            if (num >= 1 && num <= 8) return num - 1;
        }
        return -1;
    }

    static std::set<int> detect_active_virtual_slots_locked(const std::vector<MonitorSource>& mons) {
        std::set<int> slots;
        for (const auto& m : mons) {
            if (!m.is_virtual) continue;
            int idx = parse_virtual_slot_idx(m.id);
            if (idx >= 0 && idx < 4) {
                slots.insert(idx);
            }
        }
        return slots;
    }

    bool ensure_live_vdd_mode_ready_locked(const std::string& targetId, int reqW, int reqH, int reqHz) {
        ensure_vdd_extra_resolutions_xml(/*reloadPipeIfChanged=*/false, reqW, reqH, reqHz);

        auto findTarget = [](const std::vector<MonitorSource>& list, const std::string& tid) -> const MonitorSource* {
            for (const auto& m : list) {
                if (m.id == tid || m.device_name == tid) return &m;
            }
            return nullptr;
        };

        auto mons = enumerate_monitors();
        const MonitorSource* target = findTarget(mons, targetId);
        if (!target || !target->is_virtual) return false;

        std::wstring devW = utf8_to_wide(target->device_name);
        if (gdi_display_has_landscape_mode(devW.c_str(), reqW, reqH)) {
            return true;
        }

        const bool wasArOnly = m_arOnlyMode.load();
        sync_virtual_slots_from_active(mons);
        std::set<int> activeSlots = detect_active_virtual_slots_locked(mons);
        if (activeSlots.empty()) {
            activeSlots.insert(0);
        }

        if (!trigger_vdd_driver_reload_pipe()) {
            DESK2XR_LOG_WARN("[display] MttVDD reload via pipe failed while preparing %dx%d for %s",
                             reqW, reqH, target->id.c_str());
            return false;
        }

        for (int i = 0; i < 25; ++i) {
            if (collect_sorted_vdd_targets().size() >= activeSlots.size()) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }

        std::string restoreErr;
        apply_virtual_slots_locked(activeSlots, restoreErr, /*syncActiveFirst=*/false);
        if (wasArOnly) {
            apply_virtual_only_ccd_locked(restoreErr, /*syncActiveFirst=*/false);
        }

        auto afterMons = enumerate_monitors();
        const MonitorSource* afterTarget = findTarget(afterMons, targetId);
        bool ready = afterTarget && gdi_display_has_landscape_mode(utf8_to_wide(afterTarget->device_name).c_str(), reqW, reqH);
        DESK2XR_LOG_INFO("[display] Live-reloaded MttVDD for %s (%dx%d ready=%d, arOnly=%d)",
                         targetId.c_str(), reqW, reqH, ready ? 1 : 0, wasArOnly ? 1 : 0);
        return ready;
    }

    static bool send_vdd_pipe_command(const wchar_t* cmd) {
        if (!cmd || !*cmd) return false;
        if (!WaitNamedPipeW(L"\\\\.\\pipe\\MTTVirtualDisplayPipe", 500)) {
            return false;
        }
        HANDLE hPipe = CreateFileW(
            L"\\\\.\\pipe\\MTTVirtualDisplayPipe",
            GENERIC_READ | GENERIC_WRITE,
            0,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr
        );
        if (hPipe == INVALID_HANDLE_VALUE) {
            return false;
        }
        DWORD bytesToWrite = static_cast<DWORD>((std::wcslen(cmd) + 1) * sizeof(wchar_t));
        DWORD written = 0;
        BOOL ok = WriteFile(hPipe, cmd, bytesToWrite, &written, nullptr);
        if (ok) {
            FlushFileBuffers(hPipe);
        }
        CloseHandle(hPipe);
        return ok && written == bytesToWrite;
    }

    static bool apply_monitor_dpi_percent(const MonitorSource& target, int dpiPercent) {
        if (dpiPercent < 100 || dpiPercent > 300) return false;
        std::wstring devW = utf8_to_wide(target.device_name);
        if (devW.empty()) return false;

        UINT32 numPaths = 0, numModes = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &numPaths, &numModes) != ERROR_SUCCESS || numPaths == 0) {
            return false;
        }
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &numPaths, paths.data(), &numModes, modes.data(), nullptr) != ERROR_SUCCESS) {
            return false;
        }
        paths.resize(numPaths);

        for (const auto& p : paths) {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME sname{};
            sname.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
            sname.header.size = sizeof(sname);
            sname.header.adapterId = p.sourceInfo.adapterId;
            sname.header.id = p.sourceInfo.id;
            if (DisplayConfigGetDeviceInfo(&sname.header) != ERROR_SUCCESS) continue;
            if (devW != sname.viewGdiDeviceName) continue;

            struct DpiScaleGet {
                DISPLAYCONFIG_DEVICE_INFO_HEADER header;
                int32_t minScaleRel;
                int32_t curScaleRel;
                int32_t maxScaleRel;
            };
            struct DpiScaleSet {
                DISPLAYCONFIG_DEVICE_INFO_HEADER header;
                int32_t scaleRel;
            };

            DpiScaleGet getPkt{};
            getPkt.header.type = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(-3);
            getPkt.header.size = sizeof(getPkt);
            getPkt.header.adapterId = p.sourceInfo.adapterId;
            getPkt.header.id = p.sourceInfo.id;
            if (DisplayConfigGetDeviceInfo(&getPkt.header) != ERROR_SUCCESS) {
                return false;
            }

            static constexpr int kDpiSteps[] = { 100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500 };
            constexpr int kStepCount = static_cast<int>(sizeof(kDpiSteps) / sizeof(kDpiSteps[0]));
            int recIdx = -getPkt.minScaleRel;
            if (recIdx < 0 || recIdx >= kStepCount) return false;

            int bestIdx = 0;
            int bestDiff = 999999;
            for (int i = 0; i < kStepCount; ++i) {
                int diff = std::abs(kDpiSteps[i] - dpiPercent);
                if (diff < bestDiff) {
                    bestDiff = diff;
                    bestIdx = i;
                }
            }
            int rel = std::max(getPkt.minScaleRel, std::min(getPkt.maxScaleRel, bestIdx - recIdx));

            DpiScaleSet setPkt{};
            setPkt.header.type = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(-4);
            setPkt.header.size = sizeof(setPkt);
            setPkt.header.adapterId = p.sourceInfo.adapterId;
            setPkt.header.id = p.sourceInfo.id;
            setPkt.scaleRel = rel;
            return DisplayConfigSetDeviceInfo(&setPkt.header) == ERROR_SUCCESS;
        }
        return false;
    }

    static bool apply_monitor_resolution_raw(const MonitorSource& target, int width, int height, int hz, std::string& errOut) {
        std::wstring devW = utf8_to_wide(target.device_name);
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (!EnumDisplaySettingsExW(devW.c_str(), ENUM_CURRENT_SETTINGS, &dm, EDS_ROTATEDMODE)) {
            if (!EnumDisplaySettingsExW(devW.c_str(), ENUM_CURRENT_SETTINGS, &dm, 0)) {
                errOut = "enum_display_settings_failed";
                return false;
            }
        }
        dm.dmDriverExtra = 0;
        auto tryApply = [&](int reqHz, DWORD orient) -> LONG {
            DEVMODEW cand = dm;
            cand.dmPelsWidth = static_cast<DWORD>(width);
            cand.dmPelsHeight = static_cast<DWORD>(height);
            cand.dmDisplayOrientation = orient;
            cand.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYORIENTATION;
            if (reqHz > 0) {
                cand.dmDisplayFrequency = static_cast<DWORD>(reqHz);
                cand.dmFields |= DM_DISPLAYFREQUENCY;
            }
            LONG rc = ChangeDisplaySettingsExW(devW.c_str(), &cand, nullptr, CDS_UPDATEREGISTRY, nullptr);
            if (rc != DISP_CHANGE_SUCCESSFUL) {
                rc = ChangeDisplaySettingsExW(devW.c_str(), &cand, nullptr, 0, nullptr);
            }
            return rc;
        };

        const DWORD primaryOrient = (width < height) ? DMDO_90 : DMDO_DEFAULT;
        LONG rc = tryApply(hz, primaryOrient);
        if (rc != DISP_CHANGE_SUCCESSFUL && hz != 60) {
            rc = tryApply(60, primaryOrient);
        }
        if (rc != DISP_CHANGE_SUCCESSFUL) {
            rc = tryApply(0, primaryOrient);
        }
        if (rc != DISP_CHANGE_SUCCESSFUL && width < height) {
            rc = tryApply(hz, DMDO_DEFAULT);
            if (rc != DISP_CHANGE_SUCCESSFUL) {
                rc = tryApply(0, DMDO_DEFAULT);
            }
        }
        if (rc != DISP_CHANGE_SUCCESSFUL) {
            errOut = "change_display_settings_failed_" + std::to_string(rc);
            return false;
        }
        return true;
    }

    bool apply_virtual_only_ccd_locked(std::string& errOut, bool syncActiveFirst = true) {
        if (syncActiveFirst) {
            sync_virtual_slots_from_active(enumerate_monitors());
        }

        UINT32 numPaths = 0, numModes = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &numPaths, &numModes) != ERROR_SUCCESS || numPaths == 0) {
            errOut = "query_display_config_size_failed";
            return false;
        }
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &numPaths, paths.data(), &numModes, modes.data(), nullptr) != ERROR_SUCCESS) {
            errOut = "query_display_config_failed";
            return false;
        }
        paths.resize(numPaths);
        modes.resize(numModes);

        std::vector<DISPLAYCONFIG_PATH_INFO> vddPaths;
        for (const auto& p : paths) {
            if ((p.flags & DISPLAYCONFIG_PATH_ACTIVE) && is_vdd_target(p.targetInfo.adapterId, p.targetInfo.id)) {
                vddPaths.push_back(p);
            }
        }
        std::sort(vddPaths.begin(), vddPaths.end(), [](const DISPLAYCONFIG_PATH_INFO& a, const DISPLAYCONFIG_PATH_INFO& b) {
            return a.targetInfo.id < b.targetInfo.id;
        });

        using AdapterKey = std::pair<LONG, DWORD>;
        std::set<std::pair<AdapterKey, UINT32>> seenTargets;
        std::vector<DISPLAYCONFIG_PATH_INFO> keptPaths;
        std::vector<DISPLAYCONFIG_MODE_INFO> keptModes;
        LONG nextX = 0;
        for (auto p : vddPaths) {
            AdapterKey tak{ p.targetInfo.adapterId.HighPart, p.targetInfo.adapterId.LowPart };
            if (!seenTargets.insert({ tak, p.targetInfo.id }).second) continue;

            UINT32 sIdx = p.sourceInfo.modeInfoIdx;
            if (sIdx != DISPLAYCONFIG_PATH_MODE_IDX_INVALID && sIdx < modes.size() &&
                modes[sIdx].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE) {
                DISPLAYCONFIG_MODE_INFO sm = modes[sIdx];
                sm.sourceMode.position.x = nextX;
                sm.sourceMode.position.y = 0;
                nextX += static_cast<LONG>(sm.sourceMode.width);
                p.sourceInfo.modeInfoIdx = static_cast<UINT32>(keptModes.size());
                keptModes.push_back(sm);
            } else {
                p.sourceInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
            }
            p.targetInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
            keptPaths.push_back(p);
        }
        if (keptPaths.empty()) {
            errOut = "no_vdd_paths_found";
            return false;
        }

        LONG rc = SetDisplayConfig(
            static_cast<UINT32>(keptPaths.size()), keptPaths.data(),
            static_cast<UINT32>(keptModes.size()), keptModes.data(),
            SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES | SDC_SAVE_TO_DATABASE
        );
        if (rc != ERROR_SUCCESS) {
            rc = SetDisplayConfig(
                static_cast<UINT32>(keptPaths.size()), keptPaths.data(),
                static_cast<UINT32>(keptModes.size()), keptModes.data(),
                SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES
            );
        }
        if (rc != ERROR_SUCCESS) {
            errOut = (rc == ERROR_ACCESS_DENIED)
                ? "secure_desktop_active_uac_or_lock"
                : ("set_display_config_ar_only_failed_" + std::to_string(rc));
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        auto mons = enumerate_monitors();
        for (const auto& m : mons) {
            if (m.is_virtual && m.id.rfind("VIRTUAL", 0) == 0 && m.id.size() >= 8) {
                int idx = std::atoi(m.id.c_str() + 7) - 1;
                if (idx >= 0 && idx < 4) {
                    const auto& spec = m_virtualSlots[idx];
                    if (spec.customized && (m.width != spec.width || m.height != spec.height || m.refresh_hz != spec.hz)) {
                        std::string resErr;
                        apply_monitor_resolution_raw(m, spec.width, spec.height, spec.hz, resErr);
                    }
                    if (spec.dpi >= 100) {
                        apply_monitor_dpi_percent(m, spec.dpi);
                    }
                }
            }
        }
        reapply_saved_layout_if_any_locked();
        return true;
    }

    void apply_default_spec_to_inactive_slots_locked(
        const std::set<int>& activeSlots, int reqW, int reqH, int reqHz, int reqDpi
    ) {
        if (reqW >= 480 && reqH >= 480 && std::max(reqW, reqH) >= 640) {
            int safeHz = (reqHz >= 30 && reqHz <= 240) ? reqHz : 72;
            int safeDpi = (reqDpi >= 100 && reqDpi <= 300) ? reqDpi : 100;
            ensure_vdd_extra_resolutions_xml(true, reqW, reqH, safeHz);
            m_defaultVirtualSpec = { reqW, reqH, safeHz, safeDpi, true };
        }
        if (m_defaultVirtualSpec.customized) {
            for (int s = 0; s < 4; ++s) {
                if (!activeSlots.count(s)) {
                    m_virtualSlots[s] = m_defaultVirtualSpec;
                }
            }
        }
    }

    void sync_virtual_slots_from_active(const std::vector<MonitorSource>& mons) {
        std::set<int> activeSlots;
        for (const auto& m : mons) {
            if (m.is_virtual && m.id.rfind("VIRTUAL", 0) == 0 && m.id.size() >= 8) {
                int idx = std::atoi(m.id.c_str() + 7) - 1;
                if (idx >= 0 && idx < 4) {
                    activeSlots.insert(idx);
                    int prevDpi = (m.dpi_percent >= 100) ? m.dpi_percent : m_virtualSlots[idx].dpi;
                    m_virtualSlots[idx] = { m.width, m.height, m.refresh_hz, prevDpi, true };
                }
            }
        }
        if (m_defaultVirtualSpec.customized) {
            for (int k = 0; k < 4; ++k) {
                if (!activeSlots.count(k) && !m_virtualSlots[k].customized) {
                    m_virtualSlots[k] = m_defaultVirtualSpec;
                }
            }
        }
    }

    bool set_virtual_count_locked(int count, std::string& errOut, bool syncActiveFirst = true) {
        if (count < 0) count = 0;
        if (count > 4) count = 4;
        if (m_arOnlyMode.load() && count < 1) count = 1;
        std::set<int> targetSlots;
        for (int ti = 0; ti < count; ++ti) {
            targetSlots.insert(ti);
        }
        return apply_virtual_slots_locked(std::move(targetSlots), errOut, syncActiveFirst);
    }

    bool apply_virtual_slots_locked(std::set<int> targetSlots, std::string& errOut, bool syncActiveFirst = true) {
        if (syncActiveFirst) {
            sync_virtual_slots_from_active(enumerate_monitors());
        }

        UINT32 numPaths = 0, numModes = 0;
        if (GetDisplayConfigBufferSizes(QDC_ALL_PATHS, &numPaths, &numModes) != ERROR_SUCCESS || numPaths == 0) {
            errOut = "query_display_config_size_failed";
            return false;
        }
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
        if (QueryDisplayConfig(QDC_ALL_PATHS, &numPaths, paths.data(), &numModes, modes.data(), nullptr) != ERROR_SUCCESS) {
            errOut = "query_display_config_failed";
            return false;
        }
        paths.resize(numPaths);

        // Collect all unique available MttVDD target IDs sorted ascending
        using AdapterKey = std::pair<LONG, DWORD>;
        std::set<std::pair<AdapterKey, UINT32>> seenVdd;
        std::vector<std::pair<AdapterKey, UINT32>> availVddTargets;
        for (const auto& p : paths) {
            if (!p.targetInfo.targetAvailable) continue;
            if (!is_vdd_target(p.targetInfo.adapterId, p.targetInfo.id)) continue;
            AdapterKey tak{ p.targetInfo.adapterId.HighPart, p.targetInfo.adapterId.LowPart };
            if (!seenVdd.count({ tak, p.targetInfo.id })) {
                seenVdd.insert({ tak, p.targetInfo.id });
                availVddTargets.push_back({ tak, p.targetInfo.id });
            }
        }
        std::sort(availVddTargets.begin(), availVddTargets.end(), [](const auto& a, const auto& b) {
            return a.second < b.second;
        });

        std::set<int> sanitizedSlots;
        int maxSlots = std::min(4, static_cast<int>(availVddTargets.size()));
        for (int s : targetSlots) {
            if (s >= 0 && s < maxSlots) {
                sanitizedSlots.insert(s);
            }
        }
        if (availVddTargets.empty() && !targetSlots.empty()) {
            errOut = "vdd_targets_unavailable";
            return false;
        }
        if (m_arOnlyMode.load() && sanitizedSlots.empty() && maxSlots > 0) {
            sanitizedSlots.insert(0);
        }

        std::map<AdapterKey, std::set<UINT32>> usedSources;
        std::set<std::pair<AdapterKey, UINT32>> activeTargets;
        std::vector<DISPLAYCONFIG_PATH_INFO> desired;
        int physInDesired = 0;

        // Keep active physical paths if not in AR-Only Mode
        if (!m_arOnlyMode.load()) {
            for (auto p : paths) {
                if ((p.flags & DISPLAYCONFIG_PATH_ACTIVE) && !is_vdd_target(p.targetInfo.adapterId, p.targetInfo.id)) {
                    AdapterKey sak{ p.sourceInfo.adapterId.HighPart, p.sourceInfo.adapterId.LowPart };
                    AdapterKey tak{ p.targetInfo.adapterId.HighPart, p.targetInfo.adapterId.LowPart };
                    if (!activeTargets.count({ tak, p.targetInfo.id }) && !usedSources[sak].count(p.sourceInfo.id)) {
                        usedSources[sak].insert(p.sourceInfo.id);
                        activeTargets.insert({ tak, p.targetInfo.id });
                        p.flags = DISPLAYCONFIG_PATH_ACTIVE;
                        p.sourceInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
                        p.targetInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
                        desired.push_back(p);
                        physInDesired++;
                    }
                }
            }
        }

        // Activate exact requested virtual target slots (pure CCD toggle, zero driver restart)
        for (int slotIdx : sanitizedSlots) {
            const auto& vTarget = availVddTargets[static_cast<size_t>(slotIdx)];
            for (auto p : paths) {
                AdapterKey tak{ p.targetInfo.adapterId.HighPart, p.targetInfo.adapterId.LowPart };
                if (tak != vTarget.first || p.targetInfo.id != vTarget.second) continue;
                AdapterKey sak{ p.sourceInfo.adapterId.HighPart, p.sourceInfo.adapterId.LowPart };
                if (usedSources[sak].count(p.sourceInfo.id)) continue;
                usedSources[sak].insert(p.sourceInfo.id);
                activeTargets.insert(vTarget);
                p.flags = DISPLAYCONFIG_PATH_ACTIVE;
                p.sourceInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
                p.targetInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
                desired.push_back(p);
                break;
            }
        }

        if (desired.empty()) {
            if (!availVddTargets.empty()) {
                // No physical monitors are currently targetAvailable (headless or powered off); keep 1 virtual display alive.
                const auto& vTarget = availVddTargets[0];
                for (auto p : paths) {
                    AdapterKey tak{ p.targetInfo.adapterId.HighPart, p.targetInfo.adapterId.LowPart };
                    if (tak != vTarget.first || p.targetInfo.id != vTarget.second) continue;
                    p.flags = DISPLAYCONFIG_PATH_ACTIVE;
                    p.sourceInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
                    p.targetInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
                    desired.push_back(p);
                    sanitizedSlots.insert(0);
                    break;
                }
            }
            if (desired.empty()) {
                return restore_all_displays_locked(errOut);
            }
        }

        int count = static_cast<int>(sanitizedSlots.size());
        UINT32 sdcFlags = SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES;
        if (m_arOnlyMode.load() && count >= 1) {
            sdcFlags |= SDC_SAVE_TO_DATABASE;
        }
        LONG rc = SetDisplayConfig(
            static_cast<UINT32>(desired.size()), desired.data(),
            0, nullptr,
            sdcFlags
        );
        if (rc != ERROR_SUCCESS) {
            errOut = "set_display_config_vcount_failed_" + std::to_string(rc);
            return false;
        }

        if (!m_arOnlyMode.load() && physInDesired > 0) {
            verify_and_persist_physical_timings_locked();
        }

        if (!m_arOnlyMode.load() && count == 0 && physInDesired > 0) {
            ensure_physical_primary_locked(true);
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        auto mons = enumerate_monitors();
        bool anyResChanged = false;
        for (const auto& m : mons) {
            if (m.is_virtual && m.id.rfind("VIRTUAL", 0) == 0 && m.id.size() >= 8) {
                int idx = std::atoi(m.id.c_str() + 7) - 1;
                if (idx >= 0 && idx < 4) {
                    const auto& spec = m_virtualSlots[idx];
                    if (m.width != spec.width || m.height != spec.height || m.refresh_hz != spec.hz) {
                        ensure_vdd_extra_resolutions_xml(true, spec.width, spec.height, spec.hz);
                        std::string resErr;
                        if (apply_monitor_resolution_raw(m, spec.width, spec.height, spec.hz, resErr)) {
                            anyResChanged = true;
                        }
                    }
                    if (spec.dpi >= 100 && m.dpi_percent != spec.dpi) {
                        apply_monitor_dpi_percent(m, spec.dpi);
                    }
                }
            }
        }
        m_activeVirtualSlots = sanitizedSlots;
        m_desiredVirtualCount = count;
        reapply_saved_layout_if_any_locked();
        if (anyResChanged) {
            recompact_layout_after_resize_locked();
        }
        bump_topology_epoch();
        DESK2XR_LOG_INFO("[display] Virtual monitor count set to %d via CCD", count);
        return true;
    }

    static bool same_luid(const LUID& a, const LUID& b) {
        return a.LowPart == b.LowPart && a.HighPart == b.HighPart;
    }

    const SavedPhysMonitor* find_saved_phys_for_target(
        LUID adapterId, UINT32 targetId, const std::string& gdiName = {}
    ) const {
        if (m_savedPhys.empty()) return nullptr;
        DISPLAYCONFIG_TARGET_DEVICE_NAME tname{};
        tname.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        tname.header.size = sizeof(tname);
        tname.header.adapterId = adapterId;
        tname.header.id = targetId;
        std::string targetPath;
        uint16_t mfg = 0, prod = 0;
        if (DisplayConfigGetDeviceInfo(&tname.header) == ERROR_SUCCESS) {
            targetPath = wide_to_utf8(tname.monitorDevicePath);
            mfg = tname.edidManufactureId;
            prod = tname.edidProductCodeId;
        }
        if (!targetPath.empty()) {
            for (const auto& sp : m_savedPhys) {
                if (!sp.monitor_device_path.empty() &&
                    _stricmp(sp.monitor_device_path.c_str(), targetPath.c_str()) == 0) {
                    return &sp;
                }
            }
        }
        if (mfg != 0) {
            const SavedPhysMonitor* uniqueEdid = nullptr;
            int matches = 0;
            for (const auto& sp : m_savedPhys) {
                if (sp.edid_mfg_id == mfg && sp.edid_prod_id == prod) {
                    uniqueEdid = &sp;
                    matches++;
                }
            }
            if (matches == 1 && uniqueEdid) {
                return uniqueEdid;
            }
        }
        if (!gdiName.empty()) {
            for (const auto& sp : m_savedPhys) {
                if (sp.device_name == gdiName) {
                    if (sp.edid_mfg_id != 0 && mfg != 0 &&
                        (sp.edid_mfg_id != mfg || sp.edid_prod_id != prod)) {
                        continue;
                    }
                    return &sp;
                }
            }
        }
        return nullptr;
    }

    static void sanitize_inactive_ccd_path(DISPLAYCONFIG_PATH_INFO& p, const SavedPhysMonitor* saved) {
        p.flags = DISPLAYCONFIG_PATH_ACTIVE;
        p.sourceInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
        p.sourceInfo.statusFlags = 0;
        p.targetInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
        p.targetInfo.statusFlags = 0;
        p.targetInfo.refreshRate = { 0, 0 };
        p.targetInfo.scanLineOrdering = DISPLAYCONFIG_SCANLINE_ORDERING_UNSPECIFIED;
        p.targetInfo.rotation = (saved && saved->rotation >= DISPLAYCONFIG_ROTATION_IDENTITY &&
                                 saved->rotation <= DISPLAYCONFIG_ROTATION_ROTATE270)
            ? static_cast<DISPLAYCONFIG_ROTATION>(saved->rotation)
            : DISPLAYCONFIG_ROTATION_IDENTITY;
        p.targetInfo.scaling = (saved && saved->scaling >= DISPLAYCONFIG_SCALING_IDENTITY)
            ? static_cast<DISPLAYCONFIG_SCALING>(saved->scaling)
            : DISPLAYCONFIG_SCALING_PREFERRED;
    }

    void snapshot_physical_locked(const std::vector<MonitorSource>& mons) {
        m_savedPhys.clear();
        m_savedPaths.clear();
        m_savedModes.clear();

        UINT32 numPaths = 0, numModes = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &numPaths, &numModes) == ERROR_SUCCESS && numPaths > 0) {
            m_savedPaths.resize(numPaths);
            m_savedModes.resize(numModes);
            if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &numPaths, m_savedPaths.data(), &numModes, m_savedModes.data(), nullptr) == ERROR_SUCCESS) {
                m_savedPaths.resize(numPaths);
                m_savedModes.resize(numModes);
            } else {
                m_savedPaths.clear();
                m_savedModes.clear();
            }
        }

        for (const auto& m : mons) {
            if (!m.is_virtual) {
                SavedPhysMonitor sp;
                sp.device_name = m.device_name;
                sp.monitor_device_path = m.monitor_device_path;
                sp.x = m.rect.left;
                sp.y = m.rect.top;
                sp.width = m.width;
                sp.height = m.height;
                sp.hz = m.refresh_hz;
                sp.is_primary = m.is_primary;
                sp.edid_mfg_id = m.edid_mfg_id;
                sp.edid_prod_id = m.edid_prod_id;

                for (const auto& cp : m_savedPaths) {
                    if (same_luid(cp.targetInfo.adapterId, m.ccd_adapter_id) &&
                        cp.targetInfo.id == m.ccd_target_id) {
                        sp.rotation = static_cast<uint32_t>(cp.targetInfo.rotation);
                        sp.scaling = static_cast<uint32_t>(cp.targetInfo.scaling);
                        UINT32 tIdx = cp.targetInfo.modeInfoIdx;
                        if (tIdx != DISPLAYCONFIG_PATH_MODE_IDX_INVALID && tIdx < m_savedModes.size() &&
                            m_savedModes[tIdx].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_TARGET) {
                            sp.signal_info = m_savedModes[tIdx].targetMode.targetVideoSignalInfo;
                            sp.has_signal_info = (sp.signal_info.pixelRate > 0);
                            sp.pixel_rate = sp.signal_info.pixelRate;
                            sp.vsync_num = sp.signal_info.vSyncFreq.Numerator;
                            sp.vsync_den = sp.signal_info.vSyncFreq.Denominator;
                        }
                        break;
                    }
                }
                m_savedPhys.push_back(std::move(sp));
            }
        }

        write_active_data_dir_reg(m_dataDir);
        std::ofstream ofs(std::filesystem::path(utf8_to_wide(m_flagPath)), std::ios::trunc | std::ios::binary);
        if (ofs) {
            ofs << "{\"ar_only\":true,\"prev_virtual_count\":" << m_preArVirtualCount << ",\"physical\":[";
            for (size_t i = 0; i < m_savedPhys.size(); ++i) {
                const auto& p = m_savedPhys[i];
                if (i > 0) ofs << ",";
                ofs << "{\"device\":\"" << json_escape(p.device_name) << "\","
                    << "\"path\":\"" << json_escape(p.monitor_device_path) << "\","
                    << "\"x\":" << p.x << ",\"y\":" << p.y << ","
                    << "\"w\":" << p.width << ",\"h\":" << p.height << ","
                    << "\"hz\":" << p.hz << ",\"primary\":" << (p.is_primary ? "true" : "false") << ","
                    << "\"edid_mfg\":" << p.edid_mfg_id << ",\"edid_prod\":" << p.edid_prod_id << ","
                    << "\"pclk\":" << p.pixel_rate << ",\"vs_num\":" << p.vsync_num << ",\"vs_den\":" << p.vsync_den << ","
                    << "\"rot\":" << p.rotation << ",\"scale\":" << p.scaling << "}";
            }
            ofs << "]}\n";
        }
    }

    void load_saved_state_from_disk() {
        std::ifstream ifs(std::filesystem::path(utf8_to_wide(m_flagPath)), std::ios::binary);
        if (!ifs) return;
        std::ostringstream ss;
        ss << ifs.rdbuf();
        std::string content = ss.str();

        m_preArVirtualCount = std::max(0, std::min(4, extract_json_int(content, "prev_virtual_count", 0)));
        m_savedPhys.clear();

        size_t arrPos = content.find("\"physical\"");
        if (arrPos == std::string::npos) return;
        size_t lb = content.find('[', arrPos);
        size_t rb = content.find(']', lb == std::string::npos ? arrPos : lb);
        if (lb == std::string::npos || rb == std::string::npos || rb <= lb) return;

        size_t p = lb + 1;
        while (p < rb) {
            size_t ob = content.find('{', p);
            if (ob == std::string::npos || ob >= rb) break;
            size_t cb = content.find('}', ob);
            if (cb == std::string::npos || cb > rb) break;
            std::string obj = content.substr(ob, cb - ob + 1);

            SavedPhysMonitor sp;
            sp.device_name = extract_json_str_val(obj, "device");
            sp.monitor_device_path = extract_json_str_val(obj, "path");
            sp.x = extract_json_int(obj, "x", 0);
            sp.y = extract_json_int(obj, "y", 0);
            sp.width = extract_json_int(obj, "w", 0);
            sp.height = extract_json_int(obj, "h", 0);
            sp.hz = extract_json_int(obj, "hz", 60);
            sp.is_primary = extract_json_bool(obj, "primary", false);
            sp.edid_mfg_id = static_cast<uint16_t>(std::max(0, extract_json_int(obj, "edid_mfg", 0)));
            sp.edid_prod_id = static_cast<uint16_t>(std::max(0, extract_json_int(obj, "edid_prod", 0)));
            sp.pixel_rate = extract_json_u64(obj, "pclk", 0);
            sp.vsync_num = static_cast<uint32_t>(std::max(0, extract_json_int(obj, "vs_num", 0)));
            sp.vsync_den = static_cast<uint32_t>(std::max(0, extract_json_int(obj, "vs_den", 0)));
            sp.rotation = static_cast<uint32_t>(std::max(1, extract_json_int(obj, "rot", static_cast<int>(DISPLAYCONFIG_ROTATION_IDENTITY))));
            sp.scaling = static_cast<uint32_t>(std::max(1, extract_json_int(obj, "scale", static_cast<int>(DISPLAYCONFIG_SCALING_PREFERRED))));
            if (!sp.device_name.empty() || !sp.monitor_device_path.empty()) {
                m_savedPhys.push_back(std::move(sp));
            }
            p = cb + 1;
        }
    }

    void ensure_physical_primary_locked(bool preferHighestResIfUnsaved = false) {
        auto mons = enumerate_monitors();
        std::vector<MonitorSource> phys;
        std::vector<MonitorSource> virt;
        bool anyPhysPrimary = false;
        for (const auto& m : mons) {
            if (m.is_virtual) {
                virt.push_back(m);
            } else {
                if (m.friendly_name.find("AXR Puck") != std::string::npos) continue;
                phys.push_back(m);
                if (m.is_primary) anyPhysPrimary = true;
            }
        }
        if (phys.empty()) return;

        // Pick primary physical monitor: match m_savedPhys primary, else highest-resolution physical monitor
        const MonitorSource* primaryPhys = &phys[0];
        for (const auto& m : phys) {
            const SavedPhysMonitor* sp = find_saved_phys_for_target(m.ccd_adapter_id, m.ccd_target_id, m.device_name);
            if (sp && sp->is_primary) {
                primaryPhys = &m;
                break;
            }
            if ((m.width * m.height) > (primaryPhys->width * primaryPhys->height)) {
                primaryPhys = &m;
            }
        }

        if (!preferHighestResIfUnsaved && anyPhysPrimary) return;
        if (preferHighestResIfUnsaved && primaryPhys->is_primary &&
            primaryPhys->rect.left == 0 && primaryPhys->rect.top == 0) {
            return;
        }

        bool anyApplied = false;
        LONG nextX = primaryPhys->width;
        {
            std::wstring devW = utf8_to_wide(primaryPhys->device_name);
            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            if (EnumDisplaySettingsExW(devW.c_str(), ENUM_CURRENT_SETTINGS, &dm, 0)) {
                dm.dmDriverExtra = 0;
                if (!primaryPhys->is_primary || dm.dmPosition.x != 0 || dm.dmPosition.y != 0) {
                    dm.dmPosition.x = 0;
                    dm.dmPosition.y = 0;
                    dm.dmFields = DM_POSITION;
                    if (ChangeDisplaySettingsExW(devW.c_str(), &dm, nullptr, CDS_UPDATEREGISTRY | CDS_NORESET | CDS_SET_PRIMARY, nullptr) == DISP_CHANGE_SUCCESSFUL) {
                        anyApplied = true;
                    }
                }
            }
        }
        for (const auto& m : phys) {
            if (m.device_name == primaryPhys->device_name) continue;
            std::wstring devW = utf8_to_wide(m.device_name);
            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            LONG targetX = nextX;
            nextX += m.width;
            if (EnumDisplaySettingsExW(devW.c_str(), ENUM_CURRENT_SETTINGS, &dm, 0)) {
                dm.dmDriverExtra = 0;
                if (dm.dmPosition.x != targetX || dm.dmPosition.y != 0) {
                    dm.dmPosition.x = targetX;
                    dm.dmPosition.y = 0;
                    dm.dmFields = DM_POSITION;
                    if (ChangeDisplaySettingsExW(devW.c_str(), &dm, nullptr, CDS_UPDATEREGISTRY | CDS_NORESET, nullptr) == DISP_CHANGE_SUCCESSFUL) {
                        anyApplied = true;
                    }
                }
            }
        }
        for (const auto& m : virt) {
            std::wstring devW = utf8_to_wide(m.device_name);
            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            LONG targetX = nextX;
            nextX += m.width;
            if (EnumDisplaySettingsExW(devW.c_str(), ENUM_CURRENT_SETTINGS, &dm, 0)) {
                dm.dmDriverExtra = 0;
                if (dm.dmPosition.x != targetX || dm.dmPosition.y != 0) {
                    dm.dmPosition.x = targetX;
                    dm.dmPosition.y = 0;
                    dm.dmFields = DM_POSITION;
                    if (ChangeDisplaySettingsExW(devW.c_str(), &dm, nullptr, CDS_UPDATEREGISTRY | CDS_NORESET, nullptr) == DISP_CHANGE_SUCCESSFUL) {
                        anyApplied = true;
                    }
                }
            }
        }
        if (anyApplied) {
            ChangeDisplaySettingsExW(nullptr, nullptr, nullptr, 0, nullptr);
            bump_topology_epoch();
            DESK2XR_LOG_INFO("[display] Restored physical monitor %s (%s) as Primary (0,0)",
                             primaryPhys->id.c_str(), primaryPhys->friendly_name.c_str());
        }
    }

    struct ActivePhysSigSample {
        LUID adapterId{};
        UINT32 targetId = 0;
        uint64_t pixelRate = 0;
        uint32_t vsNum = 0;
        uint32_t vsDen = 0;

        bool operator==(const ActivePhysSigSample& o) const {
            return aEqual(adapterId, o.adapterId) && targetId == o.targetId &&
                   pixelRate == o.pixelRate && vsNum == o.vsNum && vsDen == o.vsDen;
        }
        static bool aEqual(const LUID& a, const LUID& b) {
            return a.LowPart == b.LowPart && a.HighPart == b.HighPart;
        }
    };

    bool query_active_ccd_snapshot(
        std::vector<DISPLAYCONFIG_PATH_INFO>& outPaths,
        std::vector<DISPLAYCONFIG_MODE_INFO>& outModes,
        std::vector<ActivePhysSigSample>& outSamples
    ) const {
        outPaths.clear();
        outModes.clear();
        outSamples.clear();
        UINT32 numPaths = 0, numModes = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &numPaths, &numModes) != ERROR_SUCCESS || numPaths == 0) {
            return false;
        }
        outPaths.resize(numPaths);
        outModes.resize(numModes);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &numPaths, outPaths.data(), &numModes, outModes.data(), nullptr) != ERROR_SUCCESS) {
            return false;
        }
        outPaths.resize(numPaths);
        outModes.resize(numModes);
        for (const auto& p : outPaths) {
            if ((p.flags & DISPLAYCONFIG_PATH_ACTIVE) == 0) continue;
            if (is_vdd_target(p.targetInfo.adapterId, p.targetInfo.id)) continue;
            if (is_ignored_puck_sink_target(p.targetInfo.adapterId, p.targetInfo.id)) continue;
            UINT32 tIdx = p.targetInfo.modeInfoIdx;
            ActivePhysSigSample smp{};
            smp.adapterId = p.targetInfo.adapterId;
            smp.targetId = p.targetInfo.id;
            if (tIdx != DISPLAYCONFIG_PATH_MODE_IDX_INVALID && tIdx < outModes.size() &&
                outModes[tIdx].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_TARGET) {
                const auto& sig = outModes[tIdx].targetMode.targetVideoSignalInfo;
                smp.pixelRate = sig.pixelRate;
                smp.vsNum = sig.vSyncFreq.Numerator;
                smp.vsDen = sig.vSyncFreq.Denominator;
            }
            outSamples.push_back(smp);
        }
        return true;
    }

    bool verify_and_persist_physical_timings_locked() {
        if (m_shuttingDown.load()) return true;

        std::vector<DISPLAYCONFIG_PATH_INFO> curPaths;
        std::vector<DISPLAYCONFIG_MODE_INFO> curModes;
        std::vector<ActivePhysSigSample> prevSamples, curSamples;

        auto pollUntilSettled = [&](int maxIters) {
            prevSamples.clear();
            for (int it = 0; it < maxIters; ++it) {
                if (m_shuttingDown.load()) return;
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                if (!query_active_ccd_snapshot(curPaths, curModes, curSamples) || curSamples.empty()) {
                    prevSamples.clear();
                    continue;
                }
                if (!prevSamples.empty() && prevSamples == curSamples) {
                    return;
                }
                prevSamples = curSamples;
            }
            query_active_ccd_snapshot(curPaths, curModes, curSamples);
        };

        pollUntilSettled(9);
        if (m_shuttingDown.load()) return true;
        if (curPaths.empty() || curSamples.empty()) return false;

        auto resolveRefSignal = [&](
            const DISPLAYCONFIG_PATH_INFO& p,
            const DISPLAYCONFIG_VIDEO_SIGNAL_INFO& curSig,
            DISPLAYCONFIG_VIDEO_SIGNAL_INFO& outRefSig,
            bool& outHasFullSig,
            uint32_t& outRefW,
            uint32_t& outRefH,
            double& outRefHz
        ) -> bool {
            outHasFullSig = false;
            outRefW = 0;
            outRefH = 0;
            outRefHz = 0.0;

            const SavedPhysMonitor* saved = find_saved_phys_for_target(p.targetInfo.adapterId, p.targetInfo.id);
            if (saved && saved->has_signal_info && saved->signal_info.pixelRate > 0) {
                outRefSig = saved->signal_info;
                outHasFullSig = true;
                outRefW = outRefSig.activeSize.cx;
                outRefH = outRefSig.activeSize.cy;
                outRefHz = ccd_rational_hz(outRefSig.vSyncFreq);
                return outRefW > 0 && outRefH > 0 && outRefHz > 0.0;
            }

            DISPLAYCONFIG_TARGET_PREFERRED_MODE pref{};
            pref.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_PREFERRED_MODE;
            pref.header.size = sizeof(pref);
            pref.header.adapterId = p.targetInfo.adapterId;
            pref.header.id = p.targetInfo.id;
            if (DisplayConfigGetDeviceInfo(&pref.header) == ERROR_SUCCESS &&
                pref.targetMode.targetVideoSignalInfo.pixelRate > 0) {
                outRefSig = pref.targetMode.targetVideoSignalInfo;
                outHasFullSig = true;
                outRefW = outRefSig.activeSize.cx;
                outRefH = outRefSig.activeSize.cy;
                outRefHz = ccd_rational_hz(outRefSig.vSyncFreq);
                if (saved && saved->vsync_den > 0) {
                    double savedHz = static_cast<double>(saved->vsync_num) / static_cast<double>(saved->vsync_den);
                    if (savedHz > 1.0 && savedHz < 50.0 &&
                        saved->width == static_cast<int>(curSig.activeSize.cx) &&
                        saved->height == static_cast<int>(curSig.activeSize.cy)) {
                        outRefHz = savedHz;
                    }
                }
                return outRefW > 0 && outRefH > 0 && outRefHz > 0.0;
            }
            return false;
        };

        auto inspectAndBuildRepair = [&](bool& outAnyDegraded,
                                         std::vector<DISPLAYCONFIG_PATH_INFO>& outFixPaths,
                                         std::vector<DISPLAYCONFIG_MODE_INFO>& outFixModes,
                                         bool& outCanRepair,
                                         double& outOldHz,
                                         double& outNewHz,
                                         uint64_t& outNewPclk) {
            outAnyDegraded = false;
            outCanRepair = false;
            outFixPaths = curPaths;
            outFixModes = curModes;
            for (size_t i = 0; i < curPaths.size(); ++i) {
                const auto& p = curPaths[i];
                if ((p.flags & DISPLAYCONFIG_PATH_ACTIVE) == 0) continue;
                if (is_vdd_target(p.targetInfo.adapterId, p.targetInfo.id)) continue;
                if (is_ignored_puck_sink_target(p.targetInfo.adapterId, p.targetInfo.id)) continue;
                UINT32 tIdx = p.targetInfo.modeInfoIdx;
                if (tIdx == DISPLAYCONFIG_PATH_MODE_IDX_INVALID || tIdx >= curModes.size()) continue;
                if (curModes[tIdx].infoType != DISPLAYCONFIG_MODE_INFO_TYPE_TARGET) continue;

                const auto& curSig = curModes[tIdx].targetMode.targetVideoSignalInfo;
                double curHz = ccd_rational_hz(curSig.vSyncFreq);

                DISPLAYCONFIG_VIDEO_SIGNAL_INFO refSig{};
                bool hasFullSig = false;
                uint32_t refW = 0, refH = 0;
                double refHz = 0.0;
                if (!resolveRefSignal(p, curSig, refSig, hasFullSig, refW, refH, refHz)) continue;

                if (is_degraded_fallback_vrefresh(curSig.activeSize.cx, curSig.activeSize.cy, curHz, refW, refH, refHz)) {
                    outAnyDegraded = true;
                    if (hasFullSig) {
                        outFixModes[tIdx].targetMode.targetVideoSignalInfo = refSig;
                        outFixPaths[i].targetInfo.refreshRate = refSig.vSyncFreq;
                        outFixPaths[i].targetInfo.scanLineOrdering = refSig.scanLineOrdering;
                        outCanRepair = true;
                        outOldHz = curHz;
                        outNewHz = ccd_rational_hz(refSig.vSyncFreq);
                        outNewPclk = refSig.pixelRate;
                    }
                }
            }
        };

        bool anyDegraded = false, canRepair = false;
        std::vector<DISPLAYCONFIG_PATH_INFO> fixPaths, fixModesPaths;
        std::vector<DISPLAYCONFIG_MODE_INFO> fixModes;
        double oldHz = 0.0, newHz = 0.0;
        uint64_t newPclk = 0;
        inspectAndBuildRepair(anyDegraded, fixPaths, fixModes, canRepair, oldHz, newHz, newPclk);

        if (anyDegraded && canRepair) {
            LONG vrc = SetDisplayConfig(
                static_cast<UINT32>(fixPaths.size()), fixPaths.data(),
                static_cast<UINT32>(fixModes.size()), fixModes.data(),
                SDC_VALIDATE | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES
            );
            if (vrc == ERROR_SUCCESS) {
                LONG arc = SetDisplayConfig(
                    static_cast<UINT32>(fixPaths.size()), fixPaths.data(),
                    static_cast<UINT32>(fixModes.size()), fixModes.data(),
                    SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES
                );
                if (arc == ERROR_SUCCESS) {
                    DESK2XR_LOG_INFO("[display] Repaired degraded physical timing (%.2f Hz -> %.2f Hz, pclk=%llu)",
                                     oldHz, newHz, static_cast<unsigned long long>(newPclk));
                    pollUntilSettled(4);
                    inspectAndBuildRepair(anyDegraded, fixModesPaths, fixModes, canRepair, oldHz, newHz, newPclk);
                } else {
                    DESK2XR_LOG_WARN("[display] Physical timing repair apply failed (rc=%ld)", arc);
                }
            } else {
                DESK2XR_LOG_WARN("[display] Physical timing repair rejected by SDC_VALIDATE (rc=%ld); preserving OS mode", vrc);
            }
        }

        if (anyDegraded) {
            for (const auto& p : curPaths) {
                if ((p.flags & DISPLAYCONFIG_PATH_ACTIVE) == 0) continue;
                if (is_vdd_target(p.targetInfo.adapterId, p.targetInfo.id)) continue;
                if (is_ignored_puck_sink_target(p.targetInfo.adapterId, p.targetInfo.id)) continue;
                UINT32 tIdx = p.targetInfo.modeInfoIdx;
                if (tIdx != DISPLAYCONFIG_PATH_MODE_IDX_INVALID && tIdx < curModes.size() &&
                    curModes[tIdx].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_TARGET) {
                    const auto& sig = curModes[tIdx].targetMode.targetVideoSignalInfo;
                    DESK2XR_LOG_WARN("[display] Skipping SDC_SAVE_TO_DATABASE because physical timing looks degraded (%ux%u @ %.2f Hz, pclk=%llu)",
                                     sig.activeSize.cx, sig.activeSize.cy, ccd_rational_hz(sig.vSyncFreq),
                                     static_cast<unsigned long long>(sig.pixelRate));
                }
            }
            return false;
        }

        SetDisplayConfig(
            static_cast<UINT32>(curPaths.size()), curPaths.data(),
            static_cast<UINT32>(curModes.size()), curModes.data(),
            SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES | SDC_SAVE_TO_DATABASE
        );
        return true;
    }

    bool restore_all_displays_locked(std::string& errOut, bool preferHighestResPrimary = false) {
        bool ok = false;
        int targetRestoreVirt = std::max(0, std::min(4, m_preArVirtualCount));

        auto availVddTargets = collect_sorted_vdd_targets();

        // Check if physical monitors came back; helper declared upfront
        auto check_phys_count = [this]() {
            int ap = 0, actP = 0, av = 0, actV = 0;
            if (query_ccd_counts(ap, actP, av, actV)) {
                return actP;
            }
            int pc = 0;
            for (const auto& m : enumerate_monitors()) {
                if (!m.is_virtual && m.friendly_name.find("AXR Puck") == std::string::npos) pc++;
            }
            return pc;
        };

        // Stage 1: Prefer validated exact pre-AR-Only CCD snapshot (preserves 148.5MHz/HDR/VRR/rotation) without saving yet
        if (!m_savedPaths.empty() && !m_savedModes.empty()) {
            int savedVirtCount = 0;
            for (const auto& p : m_savedPaths) {
                if ((p.flags & DISPLAYCONFIG_PATH_ACTIVE) && is_vdd_target(p.targetInfo.adapterId, p.targetInfo.id)) {
                    savedVirtCount++;
                }
            }
            if (savedVirtCount == targetRestoreVirt) {
                LONG vrc = SetDisplayConfig(
                    static_cast<UINT32>(m_savedPaths.size()), m_savedPaths.data(),
                    static_cast<UINT32>(m_savedModes.size()), m_savedModes.data(),
                    SDC_VALIDATE | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES
                );
                if (vrc == ERROR_SUCCESS) {
                    LONG arc = SetDisplayConfig(
                        static_cast<UINT32>(m_savedPaths.size()), m_savedPaths.data(),
                        static_cast<UINT32>(m_savedModes.size()), m_savedModes.data(),
                        SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES
                    );
                    if (arc == ERROR_SUCCESS) {
                        ok = true;
                        std::this_thread::sleep_for(std::chrono::milliseconds(150));
                    }
                }
            }
        }

        // Stage 2: Reconstruct from QDC_ALL_PATHS with sanitized inactive paths (refreshRate={0,0}, statusFlags=0) without saving yet
        if (!ok || check_phys_count() == 0) {
            UINT32 numPaths = 0, numModes = 0;
            if (GetDisplayConfigBufferSizes(QDC_ALL_PATHS, &numPaths, &numModes) == ERROR_SUCCESS && numPaths > 0) {
                std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
                std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
                if (QueryDisplayConfig(QDC_ALL_PATHS, &numPaths, paths.data(), &numModes, modes.data(), nullptr) == ERROR_SUCCESS) {
                    paths.resize(numPaths);

                    using AdapterKey = std::pair<LONG, DWORD>;
                    std::map<AdapterKey, std::set<UINT32>> usedSources;
                    std::set<std::pair<AdapterKey, UINT32>> activeTargets;
                    std::vector<DISPLAYCONFIG_PATH_INFO> desired;

                    // Keep virtual paths matching m_preArVirtualSlots (or up to m_preArVirtualCount)
                    int keptVirt = 0;
                    for (auto p : paths) {
                        if ((p.flags & DISPLAYCONFIG_PATH_ACTIVE) && is_vdd_target(p.targetInfo.adapterId, p.targetInfo.id)) {
                            bool shouldKeep = false;
                            if (!m_preArVirtualSlots.empty()) {
                                VddTargetKey key{ p.targetInfo.adapterId.HighPart, p.targetInfo.adapterId.LowPart, p.targetInfo.id };
                                for (size_t ti = 0; ti < availVddTargets.size(); ++ti) {
                                    if (availVddTargets[ti] == key) {
                                        shouldKeep = m_preArVirtualSlots.count(static_cast<int>(ti)) > 0;
                                        break;
                                    }
                                }
                            } else {
                                shouldKeep = (keptVirt < targetRestoreVirt);
                            }
                            if (!shouldKeep) continue;
                            AdapterKey sak{ p.sourceInfo.adapterId.HighPart, p.sourceInfo.adapterId.LowPart };
                            AdapterKey tak{ p.targetInfo.adapterId.HighPart, p.targetInfo.adapterId.LowPart };
                            if (!activeTargets.count({ tak, p.targetInfo.id }) && !usedSources[sak].count(p.sourceInfo.id)) {
                                usedSources[sak].insert(p.sourceInfo.id);
                                activeTargets.insert({ tak, p.targetInfo.id });
                                p.flags = DISPLAYCONFIG_PATH_ACTIVE;
                                p.sourceInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
                                p.targetInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
                                desired.push_back(p);
                                keptVirt++;
                            }
                        }
                    }

                    // Add every available physical monitor target cleanly
                    for (auto p : paths) {
                        if (!p.targetInfo.targetAvailable) continue;
                        if (is_vdd_target(p.targetInfo.adapterId, p.targetInfo.id)) continue;
                        if (is_ignored_puck_sink_target(p.targetInfo.adapterId, p.targetInfo.id)) continue;
                        AdapterKey tak{ p.targetInfo.adapterId.HighPart, p.targetInfo.adapterId.LowPart };
                        if (activeTargets.count({ tak, p.targetInfo.id })) continue;

                        AdapterKey sak{ p.sourceInfo.adapterId.HighPart, p.sourceInfo.adapterId.LowPart };
                        if (usedSources[sak].count(p.sourceInfo.id)) continue;

                        usedSources[sak].insert(p.sourceInfo.id);
                        activeTargets.insert({ tak, p.targetInfo.id });
                        sanitize_inactive_ccd_path(p, find_saved_phys_for_target(p.targetInfo.adapterId, p.targetInfo.id));
                        desired.push_back(p);
                    }

                    if (!desired.empty()) {
                        LONG rc = SetDisplayConfig(
                            static_cast<UINT32>(desired.size()), desired.data(),
                            0, nullptr,
                            SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES
                        );
                        if (rc == ERROR_SUCCESS) {
                            ok = true;
                            std::this_thread::sleep_for(std::chrono::milliseconds(150));
                        }
                    }
                }
            }
        }

        if ((!ok || check_phys_count() == 0) && !has_ignored_puck_sink_connected()) {
            LONG rc = SetDisplayConfig(0, nullptr, 0, nullptr, SDC_TOPOLOGY_EXTEND | SDC_APPLY);
            if (rc == ERROR_SUCCESS) {
                ok = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
            }
        }
        if (ok && check_phys_count() == 0) {
            int headlessKeep = std::max(1, std::min(4, m_preArVirtualCount));
            std::string clampErr;
            set_virtual_count_locked(headlessKeep, clampErr);
        }

        // Restore saved physical positions/primary ONLY if they differ, and before verify_and_persist
        if (ok && !m_savedPhys.empty()) {
            auto curMons = enumerate_monitors();
            bool anyApplied = false;
            for (const auto& m : curMons) {
                if (m.is_virtual) continue;
                const SavedPhysMonitor* sp = find_saved_phys_for_target(m.ccd_adapter_id, m.ccd_target_id, m.device_name);
                if (!sp) continue;
                std::wstring devW = utf8_to_wide(m.device_name);
                DEVMODEW dm{};
                dm.dmSize = sizeof(dm);
                if (EnumDisplaySettingsExW(devW.c_str(), ENUM_CURRENT_SETTINGS, &dm, 0)) {
                    dm.dmDriverExtra = 0;
                    if (dm.dmPosition.x != sp->x || dm.dmPosition.y != sp->y || (sp->is_primary && !m.is_primary)) {
                        dm.dmPosition.x = sp->x;
                        dm.dmPosition.y = sp->y;
                        dm.dmFields = DM_POSITION;
                        DWORD flags = CDS_UPDATEREGISTRY | CDS_NORESET | (sp->is_primary ? CDS_SET_PRIMARY : 0);
                        if (ChangeDisplaySettingsExW(devW.c_str(), &dm, nullptr, flags, nullptr) == DISP_CHANGE_SUCCESSFUL) {
                            anyApplied = true;
                        }
                    }
                }
            }
            if (anyApplied) {
                ChangeDisplaySettingsExW(nullptr, nullptr, nullptr, 0, nullptr);
            }
        }
        if (ok) {
            ensure_physical_primary_locked(preferHighestResPrimary);
            m_activeVirtualSlots = m_preArVirtualSlots;
            m_desiredVirtualCount = m_preArVirtualCount;

            if (check_phys_count() > 0) {
                if (m_shuttingDown.load()) {
                    SetDisplayConfig(0, nullptr, 0, nullptr, SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_SAVE_TO_DATABASE);
                } else {
                    verify_and_persist_physical_timings_locked();
                }
            }
        }

        if (!ok) {
            errOut = "restore_displays_failed";
        }
        return ok;
    }

    void watchdog_loop() {
        int idleTick = 0;
        bool keepingSystemAwake = false;
        auto lastAwakeRefresh = std::chrono::steady_clock::now() - std::chrono::seconds(30);
        auto clearAwake = [&]() {
            if (keepingSystemAwake) {
                SetThreadExecutionState(ES_CONTINUOUS);
                keepingSystemAwake = false;
            }
        };
        while (!m_stop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            if (m_stop.load()) break;

            const bool arOnlyNow = m_arOnlyMode.load();
            const bool blackoutNow = ScreenToolsManager::instance().is_blackout_enabled();
            const bool hasStreamNow = (m_activeStreamsFn && m_activeStreamsFn() > 0);
            const bool shouldKeepAwake = !m_shuttingDown.load() &&
                (arOnlyNow || blackoutNow || hasStreamNow || ms_since_last_activity() <= 10000);
            const auto awakeNow = std::chrono::steady_clock::now();
            if (shouldKeepAwake) {
                if (!keepingSystemAwake || (awakeNow - lastAwakeRefresh) >= std::chrono::seconds(15)) {
                    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
                    keepingSystemAwake = true;
                    lastAwakeRefresh = awakeNow;
                }
            } else {
                clearAwake();
            }
            if (!m_shuttingDown.load()) {
                std::function<DisplayStreamHealthSnapshot()> probeFn;
                std::function<void(const char*)> fallbackFn;
                {
                    std::lock_guard<std::mutex> hlk(m_healthCbMtx);
                    probeFn = m_healthProbeFn;
                    fallbackFn = m_onSafetyFallbackFn;
                }
                if (probeFn) {
                    bool guardApplicable = blackoutNow;
                    if (arOnlyNow && !guardApplicable) {
                        int avP = 0, acP = 0, avV = 0, acV = 0;
                        if (query_ccd_counts(avP, acP, avV, acV)) {
                            guardApplicable = (avP > 0);
                        } else {
                            guardApplicable = (m_lastObservedAvailPhys > 0);
                        }
                    }
                    if (guardApplicable) {
                        DisplayStreamHealthSnapshot snap = probeFn();
                        m_safetyEval.sync_grace_until(m_transitionGraceUntilMs.load(std::memory_order_relaxed));
                        const char* fbReason = m_safetyEval.evaluate(true, snap, steady_now_ms());
                        if (fbReason != nullptr) {
                            const bool needLock = should_lock_on_display_safety_fallback(fbReason, arOnlyNow || blackoutNow);
                            DESK2XR_LOG_WARN("[display] Safety failsafe triggered (%s, auto_lock=%d) -> disconnecting XR display lock and restoring physical display(s)",
                                             fbReason, needLock ? 1 : 0);
                            std::string fbErr;
                            if (needLock && !arOnlyNow && blackoutNow) {
                                // Blackout-only: no SetDisplayConfig needed, so lock BEFORE removing black overlay.
                                lock_local_workstation(fbReason);
                                std::this_thread::sleep_for(std::chrono::milliseconds(60));
                                disconnect_to_normal_physical(fbErr);
                            } else {
                                // AR-Only: run SetDisplayConfig on Default desktop first so CCD succeeds,
                                // then lock immediately while physical panels are still dark in link training.
                                disconnect_to_normal_physical(fbErr);
                                if (needLock) {
                                    lock_local_workstation(fbReason);
                                }
                            }
                            if (fallbackFn) {
                                fallbackFn(fbReason);
                            }
                            continue;
                        }
                    } else {
                        m_safetyEval.reset();
                    }
                }
            }

            if (!arOnlyNow) {
                if ((++idleTick % 4) != 0) continue;
                if (ScreenToolsManager::instance().is_blackout_enabled()) {
                    bool hasProbe = false;
                    {
                        std::lock_guard<std::mutex> hlk(m_healthCbMtx);
                        hasProbe = static_cast<bool>(m_healthProbeFn);
                    }
                    if (!hasProbe) {
                        bool hasActive = (m_activeStreamsFn && m_activeStreamsFn() > 0);
                        if (hasActive) {
                            touch_activity();
                        } else {
                            auto nowBlk = std::chrono::steady_clock::now();
                            std::chrono::steady_clock::time_point lastActBlk;
                            {
                                std::lock_guard<std::mutex> actLk(m_activityMutex);
                                lastActBlk = m_lastClientActivity;
                            }
                            if ((nowBlk - lastActBlk) > std::chrono::seconds(15)) {
                                DESK2XR_LOG_INFO("[blackout] Idle timeout (15s without active stream) -> locking workstation and restoring physical display visibility");
                                lock_local_workstation("blackout_idle_timeout");
                                std::this_thread::sleep_for(std::chrono::milliseconds(60));
                                ScreenToolsManager::instance().clear_blackout();
                            }
                        }
                    }
                }
                int availPhys = 0, activePhys = 0, availVirt = 0, activeVirt = 0;
                if (!query_ccd_counts(availPhys, activePhys, availVirt, activeVirt)) continue;

                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_arOnlyMode.load()) continue;
                int prevAvail = m_lastObservedAvailPhys;
                m_lastObservedAvailPhys = availPhys;
                if (availPhys != prevAvail || activePhys > 0) {
                    m_blackoutWakeAttempts = 0;
                }

                if (availPhys > 0) {
                    bool hotpluggedNewPhys = (prevAvail >= 0 && availPhys > prevAvail && activePhys < availPhys);
                    bool totalBlackout = (activePhys == 0 && activeVirt == 0 && m_blackoutWakeAttempts < 1);
                    bool needWake = hotpluggedNewPhys || totalBlackout || m_headlessAutoVirt;
                    if (needWake) {
                        m_headlessAutoVirt = false;
                        m_blackoutWakeAttempts++;
                        m_preArVirtualCount = m_userRequestedVirtualCount;
                        std::string err;
                        if (restore_all_displays_locked(err, true)) {
                            bump_topology_epoch();
                            DESK2XR_LOG_INFO("[display] Hotplug guardian: restored physical display(s) (avail=%d, virt=%d)",
                                             availPhys, m_userRequestedVirtualCount);
                        }
                    } else if (activePhys == 0 && activeVirt == 0 && m_blackoutWakeAttempts >= 1) {
                        std::string err;
                        if (set_virtual_count_locked(1, err)) {
                            DESK2XR_LOG_INFO("[display] Guardian: physical restore unavailable -> enabled 1 virtual display");
                        }
                    }
                } else {
                    if (m_userRequestedVirtualCount == 0 && activeVirt != 1) {
                        m_headlessAutoVirt = true;
                        std::string err;
                        if (set_virtual_count_locked(1, err)) {
                            DESK2XR_LOG_INFO("[display] Headless guardian: no physical displays available -> clamped virtual count to 1");
                        }
                    }
                }
                continue;
            }

            {
                bool hasProbe = false;
                {
                    std::lock_guard<std::mutex> hlk(m_healthCbMtx);
                    hasProbe = static_cast<bool>(m_healthProbeFn);
                }
                if (!hasProbe) {
                    bool hasActiveStreams = (m_activeStreamsFn && m_activeStreamsFn() > 0);
                    if (hasActiveStreams) {
                        touch_activity();
                    } else {
                        auto now = std::chrono::steady_clock::now();
                        std::chrono::steady_clock::time_point lastAct;
                        {
                            std::lock_guard<std::mutex> lock(m_activityMutex);
                            lastAct = m_lastClientActivity;
                        }
                        if ((now - lastAct) > std::chrono::seconds(60)) {
                            DESK2XR_LOG_INFO("[display] Watchdog: no AURA activity for 60s in AR-Only Mode -> restoring physical displays and locking workstation");
                            std::string err;
                            set_ar_only_mode(false, 0, err);
                            lock_local_workstation("ar_only_idle_timeout");
                            continue;
                        }
                    }
                }
            }

            // Re-assert virtual-only CCD if USB-C physical monitor HPD pulsed back awake
            auto mons = enumerate_monitors();
            int phys = 0;
            for (const auto& m : mons) {
                if (!m.is_virtual) phys++;
            }
            if (phys > 0) {
                auto nowHpd = std::chrono::steady_clock::now();
                if ((nowHpd - m_lastArHotplugDetach) >= std::chrono::milliseconds(2000)) {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    if (m_arOnlyMode.load()) {
                        m_lastArHotplugDetach = nowHpd;
                        std::string err;
                        if (apply_virtual_only_ccd_locked(err)) {
                            bump_topology_epoch();
                            DESK2XR_LOG_INFO("[display] HPD hotplug woke %d physical monitor(s) during AR-Only Mode -> re-detached", phys);
                        }
                    }
                }
            }
        }
        clearAwake();
    }

    void fire_shutdown_callback(bool queryPhase, bool confirmedEnd) {
        std::function<void(bool, bool)> cb;
        {
            std::lock_guard<std::mutex> lk(m_shutdownCbMtx);
            cb = m_onShutdownCb;
        }
        if (cb) cb(queryPhase, confirmedEnd);
    }

    static LRESULT CALLBACK guard_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        auto* self = reinterpret_cast<DisplayTopologyManager*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_QUERYENDSESSION) {
            if (self) {
                self->m_shuttingDown.store(true);
                self->fire_shutdown_callback(true, false);
                std::this_thread::sleep_for(std::chrono::milliseconds(40));
                if (self->m_arOnlyMode.load()) {
                    DESK2XR_LOG_INFO("[display] WM_QUERYENDSESSION received -> restoring physical displays before shutdown/reboot");
                    std::string err;
                    self->set_ar_only_mode(false, 0, err);
                }
            }
            return TRUE;
        }
        if (msg == WM_ENDSESSION) {
            if (self) {
                if (wParam == FALSE) {
                    self->m_shuttingDown.store(false);
                } else {
                    self->m_shuttingDown.store(true);
                }
                self->fire_shutdown_callback(false, wParam != FALSE);
                if (wParam != FALSE && self->m_arOnlyMode.load()) {
                    std::string err;
                    self->set_ar_only_mode(false, 0, err);
                }
            }
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    void hotkey_loop() {
        m_hotkeyTid.store(GetCurrentThreadId());

        HINSTANCE hInst = GetModuleHandleW(nullptr);
        WNDCLASSW wc{};
        wc.lpfnWndProc = &DisplayTopologyManager::guard_wnd_proc;
        wc.hInstance = hInst;
        wc.lpszClassName = L"Desk2XRDisplayGuardClass";
        RegisterClassW(&wc);
        HWND guardHwnd = CreateWindowExW(
            0, L"Desk2XRDisplayGuardClass", L"Desk2XRDisplayGuard",
            WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, hInst, this
        );

        BOOL regOk = RegisterHotKey(nullptr, 1, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, 'R');
        if (regOk) {
            DESK2XR_LOG_INFO("[display] Emergency display restore hotkey registered: Ctrl+Alt+Shift+R");
        } else {
            DESK2XR_LOG_WARN("[display] RegisterHotKey(Ctrl+Alt+Shift+R) failed (err=%lu)", GetLastError());
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == WM_HOTKEY && msg.wParam == 1) {
                DESK2XR_LOG_WARN("[display] Emergency hotkey Ctrl+Alt+Shift+R pressed -> restoring physical displays");
                ScreenToolsManager::instance().clear_blackout();
                std::string err;
                set_ar_only_mode(false, 0, err);
                MessageBeep(MB_OK);
            } else {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        if (regOk) {
            UnregisterHotKey(nullptr, 1);
        }
        if (guardHwnd) {
            DestroyWindow(guardHwnd);
        }
        m_hotkeyTid.store(0);
    }

    static int64_t steady_now_ms() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()
        ).count();
    }

    void bump_topology_epoch() {
        m_topologyEpoch.fetch_add(1);
        notify_display_transition_grace();
    }

    bool apply_solved_layout_locked(const std::vector<SolvedMonitorRect>& solved, std::string& errOut) {
        if (solved.size() <= 1) return true;

        auto monsNow = enumerate_monitors();
        bool alreadyMatches = true;
        for (const auto& s : solved) {
            bool foundMon = false;
            for (const auto& m : monsNow) {
                if (m.device_name == s.device_name) {
                    foundMon = true;
                    if (m.rect.left != s.x || m.rect.top != s.y || (s.is_primary && !m.is_primary)) {
                        alreadyMatches = false;
                    }
                    break;
                }
            }
            if (!foundMon || !alreadyMatches) {
                alreadyMatches = false;
                break;
            }
        }
        if (alreadyMatches) {
            errOut.clear();
            return true;
        }

        bool anyStaged = false;
        for (const auto& s : solved) {
            if (!s.is_primary) continue;
            std::wstring devW = utf8_to_wide(s.device_name);
            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            if (EnumDisplaySettingsExW(devW.c_str(), ENUM_CURRENT_SETTINGS, &dm, 0)) {
                dm.dmDriverExtra = 0;
                dm.dmPosition.x = 0;
                dm.dmPosition.y = 0;
                dm.dmFields = DM_POSITION;
                if (ChangeDisplaySettingsExW(devW.c_str(), &dm, nullptr, CDS_UPDATEREGISTRY | CDS_NORESET | CDS_SET_PRIMARY, nullptr) == DISP_CHANGE_SUCCESSFUL) {
                    anyStaged = true;
                }
            }
        }
        for (const auto& s : solved) {
            if (s.is_primary) continue;
            std::wstring devW = utf8_to_wide(s.device_name);
            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            if (EnumDisplaySettingsExW(devW.c_str(), ENUM_CURRENT_SETTINGS, &dm, 0)) {
                dm.dmDriverExtra = 0;
                dm.dmPosition.x = s.x;
                dm.dmPosition.y = s.y;
                dm.dmFields = DM_POSITION;
                if (ChangeDisplaySettingsExW(devW.c_str(), &dm, nullptr, CDS_UPDATEREGISTRY | CDS_NORESET, nullptr) == DISP_CHANGE_SUCCESSFUL) {
                    anyStaged = true;
                }
            }
        }
        if (anyStaged) {
            LONG rc = ChangeDisplaySettingsExW(nullptr, nullptr, nullptr, 0, nullptr);
            if (rc == DISP_CHANGE_SUCCESSFUL) {
                return true;
            }
            errOut = "change_display_settings_layout_failed_" + std::to_string(rc);
        } else {
            errOut = "stage_layout_failed";
        }

        // CCD fallback
        UINT32 numPaths = 0, numModes = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &numPaths, &numModes) != ERROR_SUCCESS || numPaths == 0) {
            return false;
        }
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &numPaths, paths.data(), &numModes, modes.data(), nullptr) != ERROR_SUCCESS) {
            return false;
        }
        paths.resize(numPaths);
        modes.resize(numModes);

        bool updatedAny = false;
        for (const auto& p : paths) {
            if ((p.flags & DISPLAYCONFIG_PATH_ACTIVE) == 0) continue;
            UINT32 sIdx = p.sourceInfo.modeInfoIdx;
            if (sIdx == DISPLAYCONFIG_PATH_MODE_IDX_INVALID || sIdx >= modes.size()) continue;
            if (modes[sIdx].infoType != DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE) continue;

            DISPLAYCONFIG_SOURCE_DEVICE_NAME sname{};
            sname.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
            sname.header.size = sizeof(sname);
            sname.header.adapterId = p.sourceInfo.adapterId;
            sname.header.id = p.sourceInfo.id;
            if (DisplayConfigGetDeviceInfo(&sname.header) != ERROR_SUCCESS) continue;

            for (const auto& sr : solved) {
                if (utf8_to_wide(sr.device_name) == sname.viewGdiDeviceName) {
                    modes[sIdx].sourceMode.position.x = sr.x;
                    modes[sIdx].sourceMode.position.y = sr.y;
                    updatedAny = true;
                    break;
                }
            }
        }
        if (!updatedAny) return false;
        LONG rc = SetDisplayConfig(
            static_cast<UINT32>(paths.size()), paths.data(),
            static_cast<UINT32>(modes.size()), modes.data(),
            SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES | SDC_SAVE_TO_DATABASE
        );
        if (rc != ERROR_SUCCESS) {
            errOut = "set_display_config_layout_failed_" + std::to_string(rc);
            return false;
        }
        errOut.clear();
        return true;
    }

    void reapply_saved_layout_if_any_locked() {
        if (m_savedLayoutById.empty()) return;
        auto mons = enumerate_monitors();
        if (mons.size() <= 1) return;
        int matched = 0;
        std::vector<SolvedMonitorRect> req;
        req.reserve(mons.size());
        for (const auto& m : mons) {
            SolvedMonitorRect sr;
            sr.id = m.id;
            sr.device_name = m.device_name;
            sr.x = m.rect.left;
            sr.y = m.rect.top;
            sr.width = m.width;
            sr.height = m.height;
            sr.is_primary = m.is_primary;
            sr.is_virtual = m.is_virtual;
            auto it = m_savedLayoutById.find(m.id);
            if (it != m_savedLayoutById.end()) {
                sr.x = it->second.first;
                sr.y = it->second.second;
                matched++;
            }
            req.push_back(std::move(sr));
        }
        if (matched < 2) return;
        auto solved = solve_connected_monitor_layout(std::move(req));
        std::string err;
        apply_solved_layout_locked(solved, err);
    }

    std::string m_dataDir;
    std::string m_flagPath;
    std::string m_preserveUpdateFlagPath;
    std::function<size_t()> m_activeStreamsFn;
    std::mutex m_shutdownCbMtx;
    std::function<void(bool, bool)> m_onShutdownCb;
    std::mutex m_healthCbMtx;
    std::function<DisplayStreamHealthSnapshot()> m_healthProbeFn;
    std::function<void(const char*)> m_onSafetyFallbackFn;
    DisplayVisibilitySafetyEvaluator m_safetyEval;
    std::atomic<int64_t> m_transitionGraceUntilMs{ 0 };

    std::mutex m_mutex;
    mutable std::mutex m_activityMutex;
    std::chrono::steady_clock::time_point m_lastClientActivity;

    std::atomic<bool> m_arOnlyMode{ false };
    std::atomic<bool> m_stop{ false };
    std::atomic<bool> m_shuttingDown{ false };
    std::chrono::steady_clock::time_point m_lastArHotplugDetach{};
    std::atomic<DWORD> m_hotkeyTid{ 0 };
    std::atomic<uint64_t> m_topologyEpoch{ 1 };

    std::thread m_watchdogThread;
    std::thread m_hotkeyThread;

    std::vector<DISPLAYCONFIG_PATH_INFO> m_savedPaths;
    std::vector<DISPLAYCONFIG_MODE_INFO> m_savedModes;
    std::vector<SavedPhysMonitor> m_savedPhys;
    VirtualModeSpec m_defaultVirtualSpec{ 1920, 1080, 72, 100, false };
    VirtualModeSpec m_virtualSlots[4]{};
    std::set<int> m_activeVirtualSlots;
    std::set<int> m_preArVirtualSlots;
    std::map<std::string, std::pair<int, int>> m_savedLayoutById;
    int m_desiredVirtualCount = 0;
    int m_userRequestedVirtualCount = 0;
    int m_preArVirtualCount = 0;
    bool m_headlessAutoVirt = false;
    int m_lastObservedAvailPhys = -1;
    int m_blackoutWakeAttempts = 0;
    bool m_vddReloadedOnce = false;
};

} // namespace desk2xr
