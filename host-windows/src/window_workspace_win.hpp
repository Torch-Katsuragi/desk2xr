#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

#include "sources.hpp"
#include "text_json_win.hpp"
#include "window_anti_occlusion_win.hpp"
#include "window_staging_win.hpp"
#include "display_ctrl.hpp"
#include "sys_bridge_win.hpp"
#include "logger_win.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace desk2xr {

inline uint64_t query_process_create_time_u64(DWORD pid) {
    if (pid == 0) return 0;
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return 0;
    FILETIME ftCreate{}, ftExit{}, ftKernel{}, ftUser{};
    uint64_t out = 0;
    if (GetProcessTimes(hProc, &ftCreate, &ftExit, &ftKernel, &ftUser)) {
        out = (static_cast<uint64_t>(ftCreate.dwHighDateTime) << 32) |
              static_cast<uint64_t>(ftCreate.dwLowDateTime);
    }
    CloseHandle(hProc);
    return out;
}

struct WindowIdentityKey {
    HWND hwnd = nullptr;
    DWORD pid = 0;
    uint64_t procCreateTime = 0;

    bool matches(const WindowIdentityKey& other) const {
        if (!hwnd || !other.hwnd || hwnd != other.hwnd) return false;
        if (pid == 0 || other.pid == 0 || pid != other.pid) return false;
        if (procCreateTime != 0 && other.procCreateTime != 0 &&
            procCreateTime != other.procCreateTime) {
            return false;
        }
        return true;
    }
};

enum class WorkspaceShowState {
    Normal,
    Maximized,
    Minimized,
};

struct SavedWorkspaceWindowState {
    WindowIdentityKey id;
    WorkspaceShowState showState = WorkspaceShowState::Normal;
    RECT visRect{};
    uint32_t dpi = 96u;
    bool isResizable = true;
};

struct LiveWorkspaceWindow {
    WindowIdentityKey id;
    WorkspaceShowState showState = WorkspaceShowState::Normal;
    RECT visRect{};
    RECT outerRect{};
    uint32_t dpi = 96u;
    bool isResizable = true;
    bool isBorderlessFullscreen = false;
};

enum class WorkspaceRestoreActionKind {
    RestoreNormal,
    RestoreMaximized,
    Minimize,
};

struct WorkspaceRestoreAction {
    HWND hwnd = nullptr;
    DWORD pid = 0;
    WorkspaceRestoreActionKind kind = WorkspaceRestoreActionKind::RestoreNormal;
    RECT targetVisRect{};
    bool updateSize = true;
};

namespace window_workspace_detail {

inline int64_t steady_now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()
    ).count();
}

inline RECT pick_best_work_rect(
    const RECT& savedVisRc,
    const RECT& curVisRc,
    const std::vector<RECT>& monitorWorkRects,
    const RECT& fallbackWorkRc
) {
    if (monitorWorkRects.empty()) return fallbackWorkRc;
    const POINT savedCenter{
        (savedVisRc.left + savedVisRc.right) / 2,
        (savedVisRc.top + savedVisRc.bottom) / 2
    };
    for (const RECT& wr : monitorWorkRects) {
        if (wr.right > wr.left && wr.bottom > wr.top && PtInRect(&wr, savedCenter)) {
            return wr;
        }
    }
    long long bestArea = 0;
    RECT bestRc = fallbackWorkRc;
    for (const RECT& wr : monitorWorkRects) {
        if (wr.right <= wr.left || wr.bottom <= wr.top) continue;
        RECT inter{};
        if (IntersectRect(&inter, &wr, &savedVisRc)) {
            const long long area = static_cast<long long>(inter.right - inter.left) *
                                   static_cast<long long>(inter.bottom - inter.top);
            if (area > bestArea) {
                bestArea = area;
                bestRc = wr;
            }
        }
    }
    if (bestArea > 0) return bestRc;

    const POINT curCenter{
        (curVisRc.left + curVisRc.right) / 2,
        (curVisRc.top + curVisRc.bottom) / 2
    };
    for (const RECT& wr : monitorWorkRects) {
        if (wr.right > wr.left && wr.bottom > wr.top && PtInRect(&wr, curCenter)) {
            return wr;
        }
    }
    return (monitorWorkRects[0].right > monitorWorkRects[0].left &&
            monitorWorkRects[0].bottom > monitorWorkRects[0].top)
        ? monitorWorkRects[0]
        : fallbackWorkRc;
}

inline std::vector<RECT> enumerate_active_monitor_work_rects() {
    std::vector<RECT> rects;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hmon, HDC, LPRECT, LPARAM lp) -> BOOL {
        auto* out = reinterpret_cast<std::vector<RECT>*>(lp);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(hmon, &mi) &&
            mi.rcWork.right > mi.rcWork.left && mi.rcWork.bottom > mi.rcWork.top) {
            out->push_back(mi.rcWork);
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&rects));
    return rects;
}

inline RECT get_primary_work_rect_fallback() {
    RECT wr{};
    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &wr, 0) &&
        wr.right > wr.left && wr.bottom > wr.top) {
        return wr;
    }
    return RECT{ 0, 0, 1920, 1080 };
}

inline bool is_self_test_window(HWND hw) {
    if (!hw) return false;
    wchar_t titleBuf[64]{};
    if (GetWindowTextW(hw, titleBuf, ARRAYSIZE(titleBuf)) > 0) {
        if (wcsncmp(titleBuf, L"D2XR_WS_Test_", 13) == 0) return true;
    }
    return false;
}

} // namespace window_workspace_detail

inline bool compute_workspace_restore_vis_rect(
    const RECT& savedVisRc,
    uint32_t savedDpi,
    const RECT& curVisRc,
    uint32_t curDpi,
    const RECT& workRc,
    bool isResizable,
    RECT& outTargetVisRc
) {
    const int workW = static_cast<int>(workRc.right - workRc.left);
    const int workH = static_cast<int>(workRc.bottom - workRc.top);
    const int savedW = static_cast<int>(savedVisRc.right - savedVisRc.left);
    const int savedH = static_cast<int>(savedVisRc.bottom - savedVisRc.top);
    if (workW < 120 || workH < 80 || savedW <= 0 || savedH <= 0) {
        return false;
    }

    int targetW = savedW;
    int targetH = savedH;
    if (isResizable) {
        const double sDpi = static_cast<double>(std::clamp<uint32_t>(savedDpi, 96u, 480u));
        const double cDpi = static_cast<double>(std::clamp<uint32_t>(curDpi, 96u, 480u));
        const double ratio = cDpi / sDpi;
        double tw = static_cast<double>(savedW) * ratio;
        double th = static_cast<double>(savedH) * ratio;
        if (tw > static_cast<double>(workW) || th > static_cast<double>(workH)) {
            const double down = std::min(static_cast<double>(workW) / tw, static_cast<double>(workH) / th);
            tw *= down;
            th *= down;
        }
        targetW = std::clamp<int>(static_cast<int>(std::lround(tw)), 1, workW);
        targetH = std::clamp<int>(static_cast<int>(std::lround(th)), 1, workH);
    } else {
        const int curW = static_cast<int>(curVisRc.right - curVisRc.left);
        const int curH = static_cast<int>(curVisRc.bottom - curVisRc.top);
        targetW = (curW > 0) ? curW : savedW;
        targetH = (curH > 0) ? curH : savedH;
    }

    const int maxX = std::max<int>(static_cast<int>(workRc.left), static_cast<int>(workRc.right) - targetW);
    const int maxY = std::max<int>(static_cast<int>(workRc.top), static_cast<int>(workRc.bottom) - targetH);
    const int newX = std::clamp<int>(static_cast<int>(savedVisRc.left), static_cast<int>(workRc.left), maxX);
    const int newY = std::clamp<int>(static_cast<int>(savedVisRc.top), static_cast<int>(workRc.top), maxY);
    outTargetVisRc = RECT{ newX, newY, newX + targetW, newY + targetH };
    return true;
}

inline std::vector<WorkspaceRestoreAction> plan_workspace_restore_actions(
    bool hasSavedSnapshot,
    const std::vector<SavedWorkspaceWindowState>& saved,
    const std::vector<LiveWorkspaceWindow>& live,
    const std::unordered_set<HWND>& userTouchedHwnds,
    bool applyMinimize,
    const RECT& fallbackWorkRc,
    const std::vector<RECT>& monitorWorkRects = {}
) {
    std::vector<WorkspaceRestoreAction> actions;
    if (!hasSavedSnapshot) return actions;

    for (const auto& lw : live) {
        if (!lw.id.hwnd || lw.isBorderlessFullscreen) continue;
        if (userTouchedHwnds.count(lw.id.hwnd) > 0) continue;

        const SavedWorkspaceWindowState* matched = nullptr;
        for (const auto& sw : saved) {
            if (sw.id.matches(lw.id)) {
                matched = &sw;
                break;
            }
        }

        if (!matched) {
            if (applyMinimize && lw.showState != WorkspaceShowState::Minimized) {
                WorkspaceRestoreAction a;
                a.hwnd = lw.id.hwnd;
                a.pid = lw.id.pid;
                a.kind = WorkspaceRestoreActionKind::Minimize;
                actions.push_back(a);
            }
            continue;
        }

        if (matched->showState == WorkspaceShowState::Minimized) {
            if (applyMinimize && lw.showState != WorkspaceShowState::Minimized) {
                WorkspaceRestoreAction a;
                a.hwnd = lw.id.hwnd;
                a.pid = lw.id.pid;
                a.kind = WorkspaceRestoreActionKind::Minimize;
                actions.push_back(a);
            }
        } else if (matched->showState == WorkspaceShowState::Maximized) {
            if (lw.showState != WorkspaceShowState::Maximized) {
                WorkspaceRestoreAction a;
                a.hwnd = lw.id.hwnd;
                a.pid = lw.id.pid;
                a.kind = WorkspaceRestoreActionKind::RestoreMaximized;
                actions.push_back(a);
            }
        } else {
            const RECT workRc = window_workspace_detail::pick_best_work_rect(
                matched->visRect, lw.visRect, monitorWorkRects, fallbackWorkRc
            );
            RECT targetVis{};
            if (!compute_workspace_restore_vis_rect(
                    matched->visRect, matched->dpi, lw.visRect, lw.dpi,
                    workRc, lw.isResizable, targetVis)) {
                continue;
            }
            const int targetW = static_cast<int>(targetVis.right - targetVis.left);
            const int targetH = static_cast<int>(targetVis.bottom - targetVis.top);
            const int curW = static_cast<int>(lw.visRect.right - lw.visRect.left);
            const int curH = static_cast<int>(lw.visRect.bottom - lw.visRect.top);
            const bool posDrift = (std::abs(targetVis.left - lw.visRect.left) > 6) ||
                                  (std::abs(targetVis.top - lw.visRect.top) > 6);
            const bool sizeDrift = lw.isResizable &&
                                   ((std::abs(targetW - curW) > 6) || (std::abs(targetH - curH) > 6));
            if (lw.showState != WorkspaceShowState::Normal || posDrift || sizeDrift) {
                WorkspaceRestoreAction a;
                a.hwnd = lw.id.hwnd;
                a.pid = lw.id.pid;
                a.kind = WorkspaceRestoreActionKind::RestoreNormal;
                a.targetVisRect = targetVis;
                a.updateSize = lw.isResizable;
                actions.push_back(a);
            }
        }
    }
    return actions;
}

inline std::vector<LiveWorkspaceWindow> enumerate_workspace_windows(bool includeSelfTestHwnds = false) {
    struct EnumCtx {
        DWORD selfPid = 0;
        bool includeSelfTestHwnds = false;
        std::vector<RECT> monitorRects;
        std::vector<LiveWorkspaceWindow>* out = nullptr;
    };
    std::vector<LiveWorkspaceWindow> out;
    EnumCtx ctx{
        GetCurrentProcessId(),
        includeSelfTestHwnds,
        anti_occlusion_detail::enumerate_active_monitor_rects(),
        &out
    };

    EnumWindows([](HWND hw, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<EnumCtx*>(lp);
        if (!hw || !IsWindow(hw) || !IsWindowVisible(hw)) return TRUE;

        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(hw, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
            return TRUE;
        }

        DWORD pid = 0;
        GetWindowThreadProcessId(hw, &pid);
        if (pid == 0) return TRUE;
        if (c->selfPid != 0 && pid == c->selfPid) {
            const bool okSelf = is_streamable_self_window_hwnd(hw) ||
                (c->includeSelfTestHwnds && window_workspace_detail::is_self_test_window(hw));
            if (!okSelf) return TRUE;
        }

        wchar_t clsBuf[96]{};
        if (GetClassNameW(hw, clsBuf, ARRAYSIZE(clsBuf)) > 0) {
            if (anti_occlusion_detail::is_excluded_system_or_overlay_class(clsBuf)) {
                return TRUE;
            }
        }
        const std::string procLow = ascii_lower_copy(get_process_basename(hw));
        if (anti_occlusion_detail::is_excluded_security_or_lock_process_lower(procLow)) {
            return TRUE;
        }

        const LONG_PTR style = GetWindowLongPtrW(hw, GWL_STYLE);
        const LONG_PTR exStyle = GetWindowLongPtrW(hw, GWL_EXSTYLE);
        if ((exStyle & WS_EX_TOOLWINDOW) && !(exStyle & WS_EX_APPWINDOW)) return TRUE;
        if (GetWindow(hw, GW_OWNER) != nullptr && !(exStyle & WS_EX_APPWINDOW)) return TRUE;

        const bool isMin = (IsIconic(hw) != FALSE);
        const bool isMax = !isMin && (IsZoomed(hw) != FALSE);
        WorkspaceShowState showState = WorkspaceShowState::Normal;
        if (isMin) showState = WorkspaceShowState::Minimized;
        else if (isMax) showState = WorkspaceShowState::Maximized;

        RECT outerRc{};
        RECT visRc{};
        if (isMin) {
            WINDOWPLACEMENT wp{};
            wp.length = sizeof(wp);
            if (!GetWindowPlacement(hw, &wp)) return TRUE;
            outerRc = wp.rcNormalPosition;
            visRc = wp.rcNormalPosition;
        } else {
            if (!GetWindowRect(hw, &outerRc)) return TRUE;
            visRc = anti_occlusion_detail::query_visible_rect(hw);
            if (!isMax) {
                RECT logicalOuter{};
                if (WindowStagingManager::instance().get_logical_outer_rect(hw, logicalOuter)) {
                    const int dxL = visRc.left - outerRc.left;
                    const int dyT = visRc.top - outerRc.top;
                    const int dxR = visRc.right - outerRc.right;
                    const int dyB = visRc.bottom - outerRc.bottom;
                    outerRc = logicalOuter;
                    visRc = RECT{
                        logicalOuter.left + dxL,
                        logicalOuter.top + dyT,
                        logicalOuter.right + dxR,
                        logicalOuter.bottom + dyB
                    };
                }
            }
        }

        const int visW = visRc.right - visRc.left;
        const int visH = visRc.bottom - visRc.top;
        if (visW < 120 || visH < 80) return TRUE;

        const bool isResizable = ((style & WS_THICKFRAME) != 0) && ((style & WS_CAPTION) == WS_CAPTION);
        bool isBorderlessFullscreen = false;
        const bool isBorderless = ((style & WS_CAPTION) == 0) && ((style & WS_THICKFRAME) == 0);
        if (isBorderless && !isMin && !c->monitorRects.empty()) {
            for (const RECT& mon : c->monitorRects) {
                if (visRc.left <= mon.left && visRc.top <= mon.top &&
                    visRc.right >= mon.right && visRc.bottom >= mon.bottom) {
                    if (!anti_occlusion_detail::is_known_browser_process_lower(procLow)) {
                        isBorderlessFullscreen = true;
                    }
                    break;
                }
            }
        }

        LiveWorkspaceWindow lw;
        lw.id.hwnd = hw;
        lw.id.pid = pid;
        lw.id.procCreateTime = query_process_create_time_u64(pid);
        lw.showState = showState;
        lw.visRect = visRc;
        lw.outerRect = outerRc;
        lw.dpi = query_window_dpi_safe(hw);
        lw.isResizable = isResizable;
        lw.isBorderlessFullscreen = isBorderlessFullscreen;
        c->out->push_back(lw);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));

    return out;
}

class WindowWorkspaceManager {
public:
    void save_workspace(const std::string& name, bool includeSelfTestHwnds = false) {
        if (name.empty()) return;
        const auto live = enumerate_workspace_windows(includeSelfTestHwnds);
        WorkspaceSnapshot snap;
        snap.valid = true;
        snap.windows.reserve(live.size());
        snap.fallbackCollapseSnaps.reserve(live.size());
        for (const auto& lw : live) {
            if (lw.isBorderlessFullscreen) continue;
            SavedWorkspaceWindowState sw;
            sw.id = lw.id;
            sw.showState = lw.showState;
            sw.visRect = lw.visRect;
            sw.dpi = lw.dpi;
            sw.isResizable = lw.isResizable;
            snap.windows.push_back(sw);

            if (lw.showState == WorkspaceShowState::Normal && lw.isResizable) {
                ArSwitchWindowSnapshot cs;
                cs.hwnd = lw.id.hwnd;
                cs.pid = lw.id.pid;
                cs.beforeVisW = lw.visRect.right - lw.visRect.left;
                cs.beforeVisH = lw.visRect.bottom - lw.visRect.top;
                cs.beforeDpi = lw.dpi;
                snap.fallbackCollapseSnaps.push_back(cs);
            }
        }
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_snapshots[name] = std::move(snap);
        }
        DESK2XR_LOG_INFO("[workspace] Saved '%s' (%zu window(s))", name.c_str(), live.size());
    }

    bool has_snapshot(const std::string& name) const {
        std::lock_guard<std::mutex> lk(m_mtx);
        auto it = m_snapshots.find(name);
        return it != m_snapshots.end() && it->second.valid;
    }

    std::string active_workspace() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_activeWorkspace;
    }

    void set_active_workspace(const std::string& name) {
        if (name.empty()) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        m_activeWorkspace = name;
    }

    void notify_user_resized(HWND hw) {
        if (!hw) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        m_userTouchedHwnds.insert(hw);
    }

    int restore_workspace(
        const std::string& name,
        bool minimizeUnseen,
        bool scheduleSettle,
        const std::string& fallbackFrom = "",
        bool includeSelfTestHwnds = false
    ) {
        if (name.empty()) return 0;
        const uint64_t gen = m_restoreGen.fetch_add(1, std::memory_order_acq_rel) + 1;
        m_lastRestoreMs.store(window_workspace_detail::steady_now_ms(), std::memory_order_release);

        bool hasSnap = false;
        std::vector<SavedWorkspaceWindowState> savedWindows;
        std::vector<ArSwitchWindowSnapshot> fallbackSnaps;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_userTouchedHwnds.clear();
            m_activeWorkspace = name;
            m_lastRestoredWorkspace = name;
            auto it = m_snapshots.find(name);
            if (it != m_snapshots.end() && it->second.valid) {
                hasSnap = true;
                savedWindows = it->second.windows;
            } else if (!fallbackFrom.empty()) {
                auto fit = m_snapshots.find(fallbackFrom);
                if (fit != m_snapshots.end() && fit->second.valid) {
                    fallbackSnaps = fit->second.fallbackCollapseSnaps;
                }
            }
        }

        if (!hasSnap) {
            int repaired = 0;
            if (!fallbackSnaps.empty()) {
                repaired = repair_collapsed_windows_after_topology_switch(fallbackSnaps);
                if (scheduleSettle && !m_stopped.load(std::memory_order_acquire)) {
                    try {
                        std::thread([this, gen, snaps = std::move(fallbackSnaps)]() {
                            std::this_thread::sleep_for(std::chrono::milliseconds(350));
                            if (m_stopped.load(std::memory_order_acquire) || m_restoreGen.load(std::memory_order_acquire) != gen) return;
                            repair_collapsed_windows_after_topology_switch(snaps);
                            std::this_thread::sleep_for(std::chrono::milliseconds(550));
                            if (m_stopped.load(std::memory_order_acquire) || m_restoreGen.load(std::memory_order_acquire) != gen) return;
                            repair_collapsed_windows_after_topology_switch(snaps);
                        }).detach();
                    } catch (...) {
                    }
                }
            }
            DESK2XR_LOG_INFO("[workspace] No snapshot for '%s' (fallback='%s' repaired=%d)",
                             name.c_str(), fallbackFrom.c_str(), repaired);
            return repaired;
        }

        const int applied = execute_restore_pass(name, savedWindows, minimizeUnseen, includeSelfTestHwnds);
        if (scheduleSettle && !m_stopped.load(std::memory_order_acquire)) {
            try {
                std::thread([this, gen, name, includeSelfTestHwnds]() {
                    std::this_thread::sleep_for(std::chrono::milliseconds(350));
                    if (m_stopped.load(std::memory_order_acquire) || m_restoreGen.load(std::memory_order_acquire) != gen) return;
                    std::vector<SavedWorkspaceWindowState> snapCopy;
                    {
                        std::lock_guard<std::mutex> lk(m_mtx);
                        auto it = m_snapshots.find(name);
                        if (it == m_snapshots.end() || !it->second.valid) return;
                        snapCopy = it->second.windows;
                    }
                    execute_restore_pass(name, snapCopy, /*applyMinimize=*/false, includeSelfTestHwnds);

                    std::this_thread::sleep_for(std::chrono::milliseconds(550));
                    if (m_stopped.load(std::memory_order_acquire) || m_restoreGen.load(std::memory_order_acquire) != gen) return;
                    {
                        std::lock_guard<std::mutex> lk(m_mtx);
                        auto it = m_snapshots.find(name);
                        if (it == m_snapshots.end() || !it->second.valid) return;
                        snapCopy = it->second.windows;
                    }
                    execute_restore_pass(name, snapCopy, /*applyMinimize=*/false, includeSelfTestHwnds);
                }).detach();
            } catch (...) {
            }
        }
        return applied;
    }

    bool ensure_window_settled_before_stream(HWND hw, RECT* outTargetRect = nullptr) {
        if (!hw || !IsWindow(hw)) return false;
        const int64_t lastMs = m_lastRestoreMs.load(std::memory_order_acquire);
        if (lastMs <= 0 || (window_workspace_detail::steady_now_ms() - lastMs) > 2500) {
            return false;
        }
        DWORD pid = 0;
        if (GetWindowThreadProcessId(hw, &pid) == 0 || pid == 0) return false;
        const WindowIdentityKey liveKey{ hw, pid, query_process_create_time_u64(pid) };

        SavedWorkspaceWindowState matched{};
        bool found = false;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (m_userTouchedHwnds.count(hw) > 0) return false;
            auto it = m_snapshots.find(m_lastRestoredWorkspace);
            if (it == m_snapshots.end() || !it->second.valid) return false;
            for (const auto& sw : it->second.windows) {
                if (sw.id.matches(liveKey)) {
                    matched = sw;
                    found = true;
                    break;
                }
            }
        }
        if (!found || matched.showState != WorkspaceShowState::Normal || IsZoomed(hw)) {
            return false;
        }
        if (IsIconic(hw)) {
            ShowWindow(hw, SW_RESTORE);
            Sleep(25);
        }
        RECT outerRc{};
        if (!GetWindowRect(hw, &outerRc)) return false;
        const RECT curVisRc = anti_occlusion_detail::query_visible_rect(hw);
        const auto monWorks = window_workspace_detail::enumerate_active_monitor_work_rects();
        const RECT fallbackWork = window_workspace_detail::get_primary_work_rect_fallback();
        const RECT workRc = window_workspace_detail::pick_best_work_rect(matched.visRect, curVisRc, monWorks, fallbackWork);
        const LONG_PTR style = GetWindowLongPtrW(hw, GWL_STYLE);
        const bool isResizable = ((style & WS_THICKFRAME) != 0) && ((style & WS_CAPTION) == WS_CAPTION);
        RECT targetVis{};
        if (!compute_workspace_restore_vis_rect(
                matched.visRect, matched.dpi, curVisRc, query_window_dpi_safe(hw),
                workRc, isResizable, targetVis)) {
            return false;
        }
        const int targetW = targetVis.right - targetVis.left;
        const int targetH = targetVis.bottom - targetVis.top;
        const int curW = curVisRc.right - curVisRc.left;
        const int curH = curVisRc.bottom - curVisRc.top;
        const bool posDrift = (std::abs(targetVis.left - curVisRc.left) > 6) ||
                              (std::abs(targetVis.top - curVisRc.top) > 6);
        const bool sizeDrift = isResizable &&
                               ((std::abs(targetW - curW) > 6) || (std::abs(targetH - curH) > 6));
        if (!posDrift && !sizeDrift) {
            return false;
        }
        const int curVisW = curVisRc.right - curVisRc.left;
        const int curVisH = curVisRc.bottom - curVisRc.top;
        const int padW = std::clamp<int>((outerRc.right - outerRc.left) - curVisW, 0, 64);
        const int padH = std::clamp<int>((outerRc.bottom - outerRc.top) - curVisH, 0, 64);
        const int dxLeft = outerRc.left - curVisRc.left;
        const int dyTop = outerRc.top - curVisRc.top;
        const int newX = targetVis.left + dxLeft;
        const int newY = targetVis.top + dyTop;
        const int newW = targetW + padW;
        const int newH = targetH + padH;
        const bool useAsync = (IsHungAppWindow(hw) != FALSE);
        UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | (useAsync ? SWP_ASYNCWINDOWPOS : 0u);
        if (!isResizable) flags |= SWP_NOSIZE;
        SetLastError(0);
        BOOL ok = SetWindowPos(hw, nullptr, newX, newY, isResizable ? newW : 0, isResizable ? newH : 0, flags);
        if (!ok && GetLastError() == ERROR_ACCESS_DENIED) {
            ok = SysBridgeClient::instance().set_window_pos(hw, newX, newY, isResizable ? newW : 0, isResizable ? newH : 0, flags) ? TRUE : FALSE;
        }
        if (ok && outTargetRect) {
            *outTargetRect = targetVis;
        }
        return ok != FALSE;
    }

    void stop() {
        m_stopped.store(true, std::memory_order_release);
        m_restoreGen.fetch_add(1, std::memory_order_acq_rel);
    }

    void reset_for_test() {
        m_stopped.store(false, std::memory_order_release);
        m_restoreGen.fetch_add(1, std::memory_order_acq_rel);
        m_lastRestoreMs.store(0, std::memory_order_release);
        std::lock_guard<std::mutex> lk(m_mtx);
        m_snapshots.clear();
        m_userTouchedHwnds.clear();
        m_activeWorkspace = "monitors";
        m_lastRestoredWorkspace.clear();
    }

private:
    struct WorkspaceSnapshot {
        bool valid = false;
        std::vector<SavedWorkspaceWindowState> windows;
        std::vector<ArSwitchWindowSnapshot> fallbackCollapseSnaps;
    };

    int execute_restore_pass(
        const std::string& name,
        const std::vector<SavedWorkspaceWindowState>& savedWindows,
        bool applyMinimize,
        bool includeSelfTestHwnds
    ) {
        if (((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0) {
            return 0;
        }
        std::unordered_set<HWND> touched;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            touched = m_userTouchedHwnds;
        }
        const auto live = enumerate_workspace_windows(includeSelfTestHwnds);
        const auto monWorks = window_workspace_detail::enumerate_active_monitor_work_rects();
        const RECT fallbackWork = window_workspace_detail::get_primary_work_rect_fallback();
        const auto actions = plan_workspace_restore_actions(
            /*hasSavedSnapshot=*/true,
            savedWindows,
            live,
            touched,
            applyMinimize,
            fallbackWork,
            monWorks
        );

        int applied = 0;
        for (const auto& a : actions) {
            HWND hw = a.hwnd;
            if (!hw || !IsWindow(hw) || IsHungAppWindow(hw)) continue;
            DWORD curPid = 0;
            if (GetWindowThreadProcessId(hw, &curPid) == 0 || curPid != a.pid) continue;
            const DWORD targetTid = GetWindowThreadProcessId(hw, nullptr);
            GUITHREADINFO gti{};
            gti.cbSize = sizeof(gti);
            if (targetTid != 0 && GetGUIThreadInfo(targetTid, &gti) && (gti.flags & GUI_INMOVESIZE) != 0) {
                continue;
            }

            if (a.kind == WorkspaceRestoreActionKind::Minimize) {
                ShowWindowAsync(hw, SW_SHOWMINNOACTIVE);
                applied++;
                continue;
            }
            if (a.kind == WorkspaceRestoreActionKind::RestoreMaximized) {
                if (IsIconic(hw)) {
                    ShowWindowAsync(hw, SW_RESTORE);
                }
                ShowWindowAsync(hw, SW_SHOWMAXIMIZED);
                applied++;
                continue;
            }

            // RestoreNormal
            if (IsIconic(hw) || IsZoomed(hw)) {
                ShowWindowAsync(hw, SW_RESTORE);
                Sleep(20);
            }
            RECT outerRc{};
            if (!GetWindowRect(hw, &outerRc)) continue;
            const RECT curVisRc = anti_occlusion_detail::query_visible_rect(hw);
            const int curVisW = curVisRc.right - curVisRc.left;
            const int curVisH = curVisRc.bottom - curVisRc.top;
            const int padW = std::clamp<int>((outerRc.right - outerRc.left) - curVisW, 0, 64);
            const int padH = std::clamp<int>((outerRc.bottom - outerRc.top) - curVisH, 0, 64);
            const int dxLeft = outerRc.left - curVisRc.left;
            const int dyTop = outerRc.top - curVisRc.top;
            const int targetW = a.targetVisRect.right - a.targetVisRect.left;
            const int targetH = a.targetVisRect.bottom - a.targetVisRect.top;
            const int newX = a.targetVisRect.left + dxLeft;
            const int newY = a.targetVisRect.top + dyTop;
            const int newW = targetW + padW;
            const int newH = targetH + padH;
            UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS;
            if (!a.updateSize) flags |= SWP_NOSIZE;
            SetLastError(0);
            BOOL ok = SetWindowPos(hw, nullptr, newX, newY, a.updateSize ? newW : 0, a.updateSize ? newH : 0, flags);
            if (!ok && GetLastError() == ERROR_ACCESS_DENIED) {
                ok = SysBridgeClient::instance().set_window_pos(hw, newX, newY, a.updateSize ? newW : 0, a.updateSize ? newH : 0, flags) ? TRUE : FALSE;
            }
            if (ok) {
                applied++;
            }
        }
        if (applied > 0) {
            DESK2XR_LOG_INFO("[workspace] Restored '%s' (min=%d applied=%d)",
                             name.c_str(), applyMinimize ? 1 : 0, applied);
        }
        return applied;
    }

    mutable std::mutex m_mtx;
    std::unordered_map<std::string, WorkspaceSnapshot> m_snapshots;
    std::string m_activeWorkspace = "monitors";
    std::string m_lastRestoredWorkspace;
    std::unordered_set<HWND> m_userTouchedHwnds;
    std::atomic<uint64_t> m_restoreGen{ 0 };
    std::atomic<int64_t> m_lastRestoreMs{ 0 };
    std::atomic<bool> m_stopped{ false };
};

} // namespace desk2xr
