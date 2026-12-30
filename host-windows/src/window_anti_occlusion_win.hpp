#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

#include "sources.hpp"
#include "text_json_win.hpp"
#include "logger_win.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace desk2xr {

struct AntiOcclusionZEntry {
    HWND hwnd = nullptr;
    RECT rect{};
    bool isStreamedTarget = false;
    bool eligibleOccluder = false;
    bool alreadyAppliedByUs = false;
};

namespace anti_occlusion_detail {

struct ScopedRgn {
    HRGN h = nullptr;
    explicit ScopedRgn(HRGN r = nullptr) : h(r) {}
    ~ScopedRgn() {
        if (h) DeleteObject(h);
    }
    ScopedRgn(const ScopedRgn&) = delete;
    ScopedRgn& operator=(const ScopedRgn&) = delete;
};

inline int64_t steady_now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()
    ).count();
}

inline RECT query_visible_rect(HWND hw) {
    RECT rc{};
    if (!hw || !IsWindow(hw)) return rc;
    if (FAILED(DwmGetWindowAttribute(hw, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)))) {
        GetWindowRect(hw, &rc);
    }
    return rc;
}

inline bool is_known_browser_process_lower(const std::string& procLow) {
    return procLow == "chrome.exe" ||
           procLow == "msedge.exe" ||
           procLow == "brave.exe" ||
           procLow == "vivaldi.exe" ||
           procLow == "opera.exe" ||
           procLow == "firefox.exe" ||
           procLow == "waterfox.exe" ||
           procLow == "librewolf.exe" ||
           procLow == "arc.exe" ||
           procLow == "zen.exe";
}

inline bool is_occlusion_throttled_window_class_or_proc(const wchar_t* cls, const std::string& procLow) {
    if (cls && (_wcsicmp(cls, L"Chrome_WidgetWin_1") == 0 ||
                _wcsicmp(cls, L"Chrome_WidgetWin_0") == 0 ||
                _wcsicmp(cls, L"MozillaWindowClass") == 0 ||
                _wcsicmp(cls, L"TaskManagerWindow") == 0)) {
        return true;
    }
    if (procLow == "taskmgr.exe") {
        return true;
    }
    return is_known_browser_process_lower(procLow);
}

inline bool does_streamed_window_need_anti_occlusion(HWND hw) {
    if (!hw || !IsWindow(hw)) return false;
    wchar_t clsBuf[96]{};
    GetClassNameW(hw, clsBuf, ARRAYSIZE(clsBuf));
    std::string procLow = ascii_lower_copy(get_process_basename(hw));
    return is_occlusion_throttled_window_class_or_proc(clsBuf, procLow);
}

inline bool is_excluded_system_or_overlay_class(const wchar_t* cls) {
    if (!cls || cls[0] == L'\0') return false;
    return _wcsicmp(cls, L"Shell_TrayWnd") == 0 ||
           _wcsicmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
           _wcsicmp(cls, L"Progman") == 0 ||
           _wcsicmp(cls, L"WorkerW") == 0 ||
           _wcsicmp(cls, L"Windows.UI.Core.CoreWindow") == 0 ||
           _wcsicmp(cls, L"XamlExplorerHostIslandWindow") == 0 ||
           _wcsicmp(cls, L"TopLevelWindowForOverflowXamlIsland") == 0 ||
           _wcsicmp(cls, L"ForegroundStaging") == 0 ||
           _wcsicmp(cls, L"IME") == 0 ||
           _wcsicmp(cls, L"MSCTFIME UI") == 0 ||
           _wcsicmp(cls, L"tooltips_class32") == 0 ||
           _wcsicmp(cls, L"CursorWindow") == 0 ||
           _wcsicmp(cls, L"#32768") == 0 ||
           _wcsicmp(cls, L"TaskListThumbnailWnd") == 0 ||
           _wcsicmp(cls, L"LogonUI Logon Window") == 0 ||
           _wcsicmp(cls, L"Credential Dialog Xaml Host") == 0 ||
           _wcsicmp(cls, L"Desk2XRPhysicalBlackoutWnd") == 0 ||
           _wcsicmp(cls, L"Desk2XR_BlackoutOverlay") == 0 ||
           _wcsicmp(cls, L"Desk2XR_HandwritingCanvas") == 0 ||
           _wcsicmp(cls, L"Desk2XR_StagingOpaqueBarrier") == 0 ||
           _wcsicmp(cls, L"Desk2XRImeCaptureWnd") == 0;
}

inline bool is_excluded_security_or_lock_process_lower(const std::string& procLow) {
    return procLow == "lockapp.exe" ||
           procLow == "logonui.exe" ||
           procLow == "consent.exe" ||
           procLow == "credentialuibroker.exe";
}

inline void poke_window_frame_changed(HWND hw) {
    if (!hw || !IsWindow(hw)) return;
    const DWORD selfTid = GetCurrentThreadId();
    const UINT asyncFlag = (GetWindowThreadProcessId(hw, nullptr) == selfTid) ? 0u : SWP_ASYNCWINDOWPOS;
    SetWindowPos(hw, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | asyncFlag);
}

inline std::vector<RECT> enumerate_active_monitor_rects() {
    std::vector<RECT> out;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR, HDC, LPRECT lprc, LPARAM lp) -> BOOL {
        if (lprc && lprc->right > lprc->left && lprc->bottom > lprc->top) {
            reinterpret_cast<std::vector<RECT>*>(lp)->push_back(*lprc);
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&out));
    return out;
}

inline std::wstring encode_applied_list_for_reg(const std::vector<std::pair<HWND, DWORD>>& items) {
    std::wostringstream oss;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0) oss << L',';
        oss << std::hex << reinterpret_cast<uintptr_t>(items[i].first)
            << L':' << std::dec << items[i].second;
    }
    return oss.str();
}

inline std::vector<std::pair<HWND, DWORD>> decode_applied_list_from_reg(const std::wstring& s) {
    std::vector<std::pair<HWND, DWORD>> out;
    size_t pos = 0;
    while (pos < s.size()) {
        size_t comma = s.find(L',', pos);
        std::wstring tok = (comma == std::wstring::npos) ? s.substr(pos) : s.substr(pos, comma - pos);
        pos = (comma == std::wstring::npos) ? s.size() : (comma + 1);
        size_t colon = tok.find(L':');
        if (colon == std::wstring::npos || colon == 0 || colon + 1 >= tok.size()) continue;
        wchar_t* end1 = nullptr;
        wchar_t* end2 = nullptr;
        unsigned long long rawHw = std::wcstoull(tok.substr(0, colon).c_str(), &end1, 16);
        unsigned long rawPid = std::wcstoul(tok.substr(colon + 1).c_str(), &end2, 10);
        if (rawHw != 0 && rawPid != 0 && end1 && *end1 == L'\0' && end2 && *end2 == L'\0') {
            out.emplace_back(reinterpret_cast<HWND>(static_cast<uintptr_t>(rawHw)), static_cast<DWORD>(rawPid));
        }
    }
    return out;
}

} // namespace anti_occlusion_detail

inline bool is_eligible_anti_occlusion_window(
    HWND hw,
    DWORD selfPid,
    bool alreadyAppliedByUs,
    const std::vector<RECT>& monitorRects,
    RECT* outVisRect = nullptr
) {
    if (!hw || !IsWindow(hw) || !IsWindowVisible(hw) || IsIconic(hw)) return false;

    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hw, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(hw, &pid);
    if (pid == 0 || (selfPid != 0 && pid == selfPid && !is_streamable_self_window_hwnd(hw))) {
        return false;
    }

    const LONG_PTR exStyle = GetWindowLongPtrW(hw, GWL_EXSTYLE);
    if ((exStyle & WS_EX_TOOLWINDOW) != 0 && (exStyle & WS_EX_APPWINDOW) == 0) {
        return false;
    }
    // Critical safety rule: never touch windows that already own WS_EX_LAYERED.
    if ((exStyle & WS_EX_LAYERED) != 0 && !alreadyAppliedByUs) {
        return false;
    }

    wchar_t clsBuf[96]{};
    if (GetClassNameW(hw, clsBuf, ARRAYSIZE(clsBuf)) > 0) {
        if (anti_occlusion_detail::is_excluded_system_or_overlay_class(clsBuf)) {
            return false;
        }
    }
    if (anti_occlusion_detail::is_excluded_security_or_lock_process_lower(
            ascii_lower_copy(get_process_basename(hw)))) {
        return false;
    }

    RECT visRc = anti_occlusion_detail::query_visible_rect(hw);
    const int w = static_cast<int>(visRc.right - visRc.left);
    const int h = static_cast<int>(visRc.bottom - visRc.top);
    if (w < 120 || h < 80) {
        return false;
    }

    // Protect borderless fullscreen games / Independent Flip swapchains.
    const LONG_PTR style = GetWindowLongPtrW(hw, GWL_STYLE);
    const bool isBorderless = ((style & WS_CAPTION) == 0) && ((style & WS_THICKFRAME) == 0);
    if (isBorderless && !monitorRects.empty()) {
        bool coversMonitor = false;
        for (const RECT& mon : monitorRects) {
            if (visRc.left <= mon.left && visRc.top <= mon.top &&
                visRc.right >= mon.right && visRc.bottom >= mon.bottom) {
                coversMonitor = true;
                break;
            }
        }
        if (coversMonitor) {
            std::string procLow = ascii_lower_copy(get_process_basename(hw));
            if (!anti_occlusion_detail::is_known_browser_process_lower(procLow)) {
                return false;
            }
        }
    }

    if (outVisRect) *outVisRect = visRc;
    return true;
}

// Pure, GDI-leak-free occlusion solver over a top-to-bottom Z-order snapshot.
// Windows already applied by us are treated as geometrically opaque so selection never oscillates.
inline std::vector<HWND> compute_anti_occlusion_targets(
    const std::vector<AntiOcclusionZEntry>& zOrderTopToBottom,
    const std::vector<RECT>& monitorRects
) {
    using anti_occlusion_detail::ScopedRgn;
    std::vector<HWND> result;
    std::unordered_set<HWND> seen;

    ScopedRgn monUnion(CreateRectRgn(0, 0, 0, 0));
    bool hasMonUnion = false;
    if (monUnion.h) {
        for (const RECT& mr : monitorRects) {
            if (mr.right <= mr.left || mr.bottom <= mr.top) continue;
            ScopedRgn r(CreateRectRgnIndirect(&mr));
            if (r.h) {
                CombineRgn(monUnion.h, hasMonUnion ? monUnion.h : r.h, r.h, hasMonUnion ? RGN_OR : RGN_COPY);
                hasMonUnion = true;
            }
        }
    }

    for (size_t i = 0; i < zOrderTopToBottom.size(); ++i) {
        const auto& target = zOrderTopToBottom[i];
        if (!target.isStreamedTarget) continue;

        const int tw = static_cast<int>(target.rect.right - target.rect.left);
        const int th = static_cast<int>(target.rect.bottom - target.rect.top);
        if (tw <= 0 || th <= 0) continue;

        const int insetX = (tw > 32) ? 12 : 0;
        const int insetY = (th > 32) ? 12 : 0;
        RECT innerRc{
            target.rect.left + insetX,
            target.rect.top + insetY,
            target.rect.right - insetX,
            target.rect.bottom - insetY
        };
        if (innerRc.right <= innerRc.left || innerRc.bottom <= innerRc.top) continue;

        ScopedRgn remRgn(CreateRectRgnIndirect(&innerRc));
        if (!remRgn.h) continue;
        if (hasMonUnion) {
            CombineRgn(remRgn.h, remRgn.h, monUnion.h, RGN_AND);
        }

        RECT box{};
        if (GetRgnBox(remRgn.h, &box) == NULLREGION) {
            continue;
        }

        std::vector<HWND> coveringEligible;
        for (size_t j = 0; j < i; ++j) {
            const auto& above = zOrderTopToBottom[j];
            if (!above.eligibleOccluder && !above.alreadyAppliedByUs) continue;
            RECT inter{};
            if (!IntersectRect(&inter, &above.rect, &innerRc)) continue;
            ScopedRgn occRgn(CreateRectRgnIndirect(&above.rect));
            if (!occRgn.h) continue;
            CombineRgn(remRgn.h, remRgn.h, occRgn.h, RGN_DIFF);
            if (above.eligibleOccluder) {
                coveringEligible.push_back(above.hwnd);
            }
        }

        if (GetRgnBox(remRgn.h, &box) == NULLREGION) {
            for (HWND hw : coveringEligible) {
                if (hw && seen.insert(hw).second) {
                    result.push_back(hw);
                }
            }
        }
    }

    return result;
}

class WindowAntiOcclusionManager {
public:
    static constexpr BYTE kAntiOcclusionAlpha = 254;
    static constexpr int64_t kRestoreHysteresisMs = 500;
    static constexpr int64_t kAccessDeniedCooldownMs = 5000;
    static constexpr int64_t kAppConflictCooldownMs = 15000;
    static constexpr int kMaxAppClearedRetries = 2;
    static constexpr const wchar_t* kRegSubkey = L"Software\\Desk2XR";
    static constexpr const wchar_t* kRegValue = L"AntiOcclusionHwnds";

    static const wchar_t* active_reg_value_name() {
        return reg_value_name_storage();
    }

    struct ScopedRegValueOverrideForTest {
        const wchar_t* prev = nullptr;
        explicit ScopedRegValueOverrideForTest(const wchar_t* testName)
            : prev(reg_value_name_storage()) {
            reg_value_name_storage() = (testName && testName[0] != L'\0') ? testName : kRegValue;
            delete_reg_value();
        }
        ~ScopedRegValueOverrideForTest() {
            delete_reg_value();
            reg_value_name_storage() = prev;
        }
        ScopedRegValueOverrideForTest(const ScopedRegValueOverrideForTest&) = delete;
        ScopedRegValueOverrideForTest& operator=(const ScopedRegValueOverrideForTest&) = delete;
    };

    static WindowAntiOcclusionManager& instance() {
        static WindowAntiOcclusionManager inst;
        return inst;
    }

    static bool restore_hwnd_if_anti_occluded(HWND hw, DWORD expectedPid) {
        if (!hw || !IsWindow(hw)) return false;
        DWORD curPid = 0;
        GetWindowThreadProcessId(hw, &curPid);
        if (expectedPid != 0 && curPid != expectedPid) return false;

        const LONG_PTR curEx = GetWindowLongPtrW(hw, GWL_EXSTYLE);
        if ((curEx & WS_EX_LAYERED) == 0) return false;

        COLORREF ck = 0;
        BYTE alpha = 0;
        DWORD flags = 0;
        if (!GetLayeredWindowAttributes(hw, &ck, &alpha, &flags)) {
            return false;
        }
        if ((flags & LWA_ALPHA) == 0 || (flags & LWA_COLORKEY) != 0 || alpha != kAntiOcclusionAlpha) {
            return false;
        }

        // Restore full opacity before stripping WS_EX_LAYERED to avoid a 1-frame flash.
        SetLayeredWindowAttributes(hw, 0, 255, LWA_ALPHA);
        SetWindowLongPtrW(hw, GWL_EXSTYLE, curEx & ~static_cast<LONG_PTR>(WS_EX_LAYERED));
        anti_occlusion_detail::poke_window_frame_changed(hw);
        return true;
    }

    static void recover_stale_on_boot() {
        HKEY hk = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegSubkey, 0, KEY_READ | KEY_SET_VALUE, &hk) != ERROR_SUCCESS) {
            return;
        }
        wchar_t buf[2048]{};
        DWORD bytes = sizeof(buf) - sizeof(wchar_t);
        DWORD type = 0;
        if (RegQueryValueExW(hk, active_reg_value_name(), nullptr, &type, reinterpret_cast<LPBYTE>(buf), &bytes) == ERROR_SUCCESS &&
            type == REG_SZ) {
            auto entries = anti_occlusion_detail::decode_applied_list_from_reg(buf);
            int restored = 0;
            for (const auto& [hw, pid] : entries) {
                if (restore_hwnd_if_anti_occluded(hw, pid)) {
                    restored++;
                }
            }
            if (restored > 0) {
                DESK2XR_LOG_INFO("[anti_occlusion] Recovered %d stale window(s) on boot/crash recovery", restored);
            }
            RegDeleteValueW(hk, active_reg_value_name());
        }
        RegCloseKey(hk);
    }

    void reconcile(
        const std::vector<HWND>& activeStreamedWindows,
        bool includeAllTargetsForTest = false,
        const std::unordered_set<HWND>* dynamicTargetHwnds = nullptr
    ) {
        if (activeStreamedWindows.empty()) {
            restore_all();
            return;
        }

        const int64_t nowMs = anti_occlusion_detail::steady_now_ms();
        const DWORD selfPid = GetCurrentProcessId();
        std::vector<RECT> monitorRects = anti_occlusion_detail::enumerate_active_monitor_rects();

        std::unordered_set<HWND> streamedSet;
        streamedSet.reserve(activeStreamedWindows.size());
        for (HWND hw : activeStreamedWindows) {
            if (hw && IsWindow(hw) && IsWindowVisible(hw) && !IsIconic(hw)) {
                DWORD cloaked = 0;
                if (!(SUCCEEDED(DwmGetWindowAttribute(hw, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0)) {
                    const bool isDynamicTarget = (dynamicTargetHwnds && dynamicTargetHwnds->count(hw) > 0);
                    if (includeAllTargetsForTest ||
                        isDynamicTarget ||
                        anti_occlusion_detail::does_streamed_window_need_anti_occlusion(hw)) {
                        streamedSet.insert(hw);
                    }
                }
            }
        }

        std::lock_guard<std::mutex> lk(m_mtx);
        prune_dead_locked();

        if (streamedSet.empty()) {
            if (restore_expired_or_all_locked(nowMs, {}, /*forceAll=*/false)) {
                persist_reg_locked();
            }
            return;
        }

        std::vector<AntiOcclusionZEntry> zEntries;
        zEntries.reserve(64);
        size_t seenStreamed = 0;
        HWND cur = GetTopWindow(nullptr);
        for (int z = 0; z < 256 && cur && seenStreamed < streamedSet.size(); ++z, cur = GetWindow(cur, GW_HWNDNEXT)) {
            if (!IsWindow(cur) || !IsWindowVisible(cur) || IsIconic(cur)) continue;
            const bool isStreamed = (streamedSet.count(cur) > 0);
            const bool alreadyApplied = (m_applied.count(cur) > 0);
            if (isStreamed) {
                RECT visRc = anti_occlusion_detail::query_visible_rect(cur);
                if (visRc.right > visRc.left && visRc.bottom > visRc.top) {
                    const bool elig = is_eligible_anti_occlusion_window(cur, selfPid, alreadyApplied, monitorRects);
                    zEntries.push_back({ cur, visRc, true, elig, alreadyApplied });
                }
                seenStreamed++;
            } else {
                RECT visRc{};
                if (is_eligible_anti_occlusion_window(cur, selfPid, alreadyApplied, monitorRects, &visRc)) {
                    zEntries.push_back({ cur, visRc, false, true, alreadyApplied });
                }
            }
        }

        std::vector<HWND> wantList = compute_anti_occlusion_targets(zEntries, monitorRects);
        std::unordered_set<HWND> wantSet(wantList.begin(), wantList.end());
        bool regDirty = false;

        for (HWND hw : wantList) {
            auto cdIt = m_cooldownUntilMs.find(hw);
            if (cdIt != m_cooldownUntilMs.end()) {
                if (nowMs < cdIt->second) continue;
                m_cooldownUntilMs.erase(cdIt);
            }

            auto it = m_applied.find(hw);
            if (it != m_applied.end()) {
                it->second.lastWantedMs = nowMs;
                const LONG_PTR curEx = GetWindowLongPtrW(hw, GWL_EXSTYLE);
                COLORREF ck = 0;
                BYTE alpha = 0;
                DWORD flags = 0;
                const bool stillApplied = ((curEx & WS_EX_LAYERED) != 0) &&
                                          GetLayeredWindowAttributes(hw, &ck, &alpha, &flags) &&
                                          ((flags & LWA_ALPHA) != 0) &&
                                          alpha == kAntiOcclusionAlpha;
                if (!stillApplied) {
                    if ((curEx & WS_EX_LAYERED) != 0 || it->second.clearedByAppRetries >= kMaxAppClearedRetries) {
                        m_cooldownUntilMs[hw] = nowMs + kAppConflictCooldownMs;
                        m_applied.erase(it);
                        regDirty = true;
                        continue;
                    }
                    it->second.clearedByAppRetries++;
                    if (!apply_alpha_254(hw, curEx)) {
                        m_cooldownUntilMs[hw] = nowMs + kAccessDeniedCooldownMs;
                        m_applied.erase(it);
                        regDirty = true;
                    }
                }
                continue;
            }

            DWORD pid = 0;
            GetWindowThreadProcessId(hw, &pid);
            if (pid == 0) continue;
            const LONG_PTR origEx = GetWindowLongPtrW(hw, GWL_EXSTYLE);
            if ((origEx & WS_EX_LAYERED) != 0) continue;

            if (apply_alpha_254(hw, origEx)) {
                m_applied.emplace(hw, AppliedEntry{ hw, pid, nowMs, 0 });
                regDirty = true;
                DESK2XR_LOG_INFO("[anti_occlusion] Applied alpha=254 to hwnd=0x%llx pid=%lu",
                                 static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hw)),
                                 static_cast<unsigned long>(pid));
            } else {
                m_cooldownUntilMs[hw] = nowMs + kAccessDeniedCooldownMs;
            }
        }

        if (restore_expired_or_all_locked(nowMs, wantSet, /*forceAll=*/false)) {
            regDirty = true;
        }
        if (regDirty) {
            persist_reg_locked();
        }
    }

    void restore_all() {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_applied.empty()) {
            delete_reg_value();
            return;
        }
        restore_expired_or_all_locked(anti_occlusion_detail::steady_now_ms(), {}, /*forceAll=*/true);
        delete_reg_value();
    }

    size_t applied_count() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_applied.size();
    }

private:
    struct AppliedEntry {
        HWND hwnd = nullptr;
        DWORD pid = 0;
        int64_t lastWantedMs = 0;
        int clearedByAppRetries = 0;
    };

    static bool apply_alpha_254(HWND hw, LONG_PTR origEx) {
        SetLastError(0);
        LONG_PTR prev = SetWindowLongPtrW(hw, GWL_EXSTYLE, origEx | static_cast<LONG_PTR>(WS_EX_LAYERED));
        DWORD setExErr = GetLastError();
        if (prev == 0 && setExErr != 0) {
            return false;
        }
        if (!SetLayeredWindowAttributes(hw, 0, kAntiOcclusionAlpha, LWA_ALPHA)) {
            // Immediately roll back so the window is never left invisible.
            SetWindowLongPtrW(hw, GWL_EXSTYLE, origEx);
            return false;
        }
        anti_occlusion_detail::poke_window_frame_changed(hw);
        return true;
    }

    void prune_dead_locked() {
        for (auto it = m_applied.begin(); it != m_applied.end(); ) {
            DWORD curPid = 0;
            if (!IsWindow(it->first) ||
                (GetWindowThreadProcessId(it->first, &curPid) == 0) ||
                curPid != it->second.pid) {
                it = m_applied.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = m_cooldownUntilMs.begin(); it != m_cooldownUntilMs.end(); ) {
            if (!IsWindow(it->first)) {
                it = m_cooldownUntilMs.erase(it);
            } else {
                ++it;
            }
        }
    }

    bool restore_expired_or_all_locked(
        int64_t nowMs,
        const std::unordered_set<HWND>& wantSet,
        bool forceAll
    ) {
        bool changed = false;
        for (auto it = m_applied.begin(); it != m_applied.end(); ) {
            const bool unwanted = (wantSet.count(it->first) == 0);
            if (forceAll || (unwanted && (nowMs - it->second.lastWantedMs) >= kRestoreHysteresisMs)) {
                if (restore_hwnd_if_anti_occluded(it->first, it->second.pid)) {
                    DESK2XR_LOG_INFO("[anti_occlusion] Restored hwnd=0x%llx pid=%lu",
                                     static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(it->first)),
                                     static_cast<unsigned long>(it->second.pid));
                }
                it = m_applied.erase(it);
                changed = true;
            } else {
                ++it;
            }
        }
        return changed;
    }

    static const wchar_t*& reg_value_name_storage() {
        static const wchar_t* name = kRegValue;
        return name;
    }

    void persist_reg_locked() const {
        if (m_applied.empty()) {
            delete_reg_value();
            return;
        }
        std::vector<std::pair<HWND, DWORD>> items;
        items.reserve(m_applied.size());
        for (const auto& [hw, e] : m_applied) {
            items.emplace_back(hw, e.pid);
        }
        std::wstring encoded = anti_occlusion_detail::encode_applied_list_for_reg(items);
        HKEY hk = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegSubkey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hk, nullptr) == ERROR_SUCCESS) {
            const DWORD bytes = static_cast<DWORD>((encoded.size() + 1) * sizeof(wchar_t));
            RegSetValueExW(hk, active_reg_value_name(), 0, REG_SZ, reinterpret_cast<const BYTE*>(encoded.c_str()), bytes);
            RegCloseKey(hk);
        }
    }

    static void delete_reg_value() {
        HKEY hk = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegSubkey, 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS) {
            RegDeleteValueW(hk, active_reg_value_name());
            RegCloseKey(hk);
        }
    }

    mutable std::mutex m_mtx;
    std::unordered_map<HWND, AppliedEntry> m_applied;
    std::unordered_map<HWND, int64_t> m_cooldownUntilMs;
};

} // namespace desk2xr
