#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <tlhelp32.h>
#include <winrt/base.h>

#include "logger_win.hpp"
#include "text_json_win.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <limits>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace desk2xr {

namespace audio_router_detail {

inline std::wstring to_lower_wide(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return s;
}

inline std::wstring query_process_image_path_w(DWORD pid) {
    if (pid == 0) return {};
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return {};
    wchar_t buf[MAX_PATH * 2]{};
    DWORD size = static_cast<DWORD>(sizeof(buf) / sizeof(buf[0]));
    std::wstring full;
    if (QueryFullProcessImageNameW(hProc, 0, buf, &size)) {
        full.assign(buf, size);
    }
    CloseHandle(hProc);
    return full;
}

inline std::wstring wide_basename(const std::wstring& full) {
    size_t pos = full.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? full : full.substr(pos + 1);
}

inline DWORD resolve_window_effective_pid_w(HWND hwnd) {
    DWORD ownerPid = 0;
    GetWindowThreadProcessId(hwnd, &ownerPid);
    std::wstring exePath = query_process_image_path_w(ownerPid);
    if (to_lower_wide(wide_basename(exePath)) == L"applicationframehost.exe") {
        struct ChildSearchCtx {
            DWORD hostPid = 0;
            DWORD foundPid = 0;
        } ctx{ ownerPid, 0 };
        EnumChildWindows(hwnd, [](HWND child, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<ChildSearchCtx*>(lp);
            DWORD cpid = 0;
            GetWindowThreadProcessId(child, &cpid);
            if (cpid != 0 && cpid != c->hostPid) {
                std::wstring p = query_process_image_path_w(cpid);
                if (!p.empty() && to_lower_wide(wide_basename(p)) != L"applicationframehost.exe") {
                    c->foundPid = cpid;
                    return FALSE;
                }
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));
        if (ctx.foundPid != 0) {
            return ctx.foundPid;
        }
    }
    return ownerPid;
}

} // namespace audio_router_detail

constexpr size_t kMaxAppAudioRoutes = 4u;
constexpr size_t kMaxResidualAudioRoots = 4u;
constexpr size_t kMaxAppAudioControlWindows = 32u;
constexpr float kAppAudioAudiblePeakThreshold = 0.0005f;
constexpr uint64_t kAppAudioAudibleHoldMs = 4000ULL;
constexpr uint64_t kAppAudioSplitHoldMs = 4000ULL;
constexpr uint64_t kAppAudioFailedRootCooldownMs = 15000ULL;
constexpr uint64_t kAppAudioPruneStaleMs = 15000ULL;
constexpr float kAppAudioDtxSilenceThreshold = 1e-5f;
constexpr int kAppAudioDtxSilenceBlocks = 150; // 1.5s at 10ms/block

struct AppAudioWindowRef {
    std::string id;
    uint64_t order = 0;
    DWORD effectivePid = 0;
};

struct AppAudioRouteControl {
    bool enabled = false;
    bool spatial = false;
    bool dropResidual = false;
    bool hasMonitor = false;
    std::vector<AppAudioWindowRef> windows;
};

struct ProcTreeNode {
    DWORD pid = 0;
    DWORD parentPid = 0;
    std::wstring exeLower;
};

struct ActiveAudioSessionSample {
    DWORD pid = 0;
    bool isSystemSounds = false;
    float peak = 0.0f;
    bool sessionActive = false;
};

struct AppAudioRouteEntry {
    uint32_t routeId = 0;
    std::string windowId;
    std::string kind;
    DWORD rootPid = 0;
};

struct AppAudioRoutePlan {
    bool splitMode = false;
    std::string singleAnchorWindowId;
    std::vector<AppAudioRouteEntry> appRoutes;
    std::vector<DWORD> residualRootPids;
};

inline bool parse_app_audio_route_control_json(const std::string& json, AppAudioRouteControl& out) {
    out = AppAudioRouteControl{};
    if (json.empty() || json.size() > 8192u) return false;
    if (json.find('{') == std::string::npos) return false;

    out.enabled = extract_json_bool(json, "enabled", false);
    out.spatial = extract_json_bool(json, "spatial", false);
    out.hasMonitor = extract_json_bool(json, "has_monitor", false);
    std::string residualMode = ascii_lower_copy(extract_json_str_val(json, "residual"));
    out.dropResidual = (residualMode == "drop");

    const std::string winKey = "\"windows\"";
    size_t wkPos = json.find(winKey);
    if (wkPos != std::string::npos) {
        size_t col = json.find(':', wkPos + winKey.size());
        size_t arrStart = (col != std::string::npos) ? json.find('[', col + 1) : std::string::npos;
        if (arrStart != std::string::npos) {
            size_t pos = arrStart + 1;
            while (pos < json.size() && out.windows.size() < kMaxAppAudioControlWindows) {
                while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n' || json[pos] == ',')) {
                    ++pos;
                }
                if (pos >= json.size() || json[pos] == ']') break;
                if (json[pos] != '{') {
                    ++pos;
                    continue;
                }
                int depth = 0;
                bool inStr = false;
                bool escaped = false;
                size_t objEnd = std::string::npos;
                for (size_t i = pos; i < json.size(); ++i) {
                    char c = json[i];
                    if (inStr) {
                        if (escaped) {
                            escaped = false;
                        } else if (c == '\\') {
                            escaped = true;
                        } else if (c == '"') {
                            inStr = false;
                        }
                        continue;
                    }
                    if (c == '"') {
                        inStr = true;
                    } else if (c == '{') {
                        ++depth;
                    } else if (c == '}') {
                        --depth;
                        if (depth == 0) {
                            objEnd = i;
                            break;
                        }
                    }
                }
                if (objEnd == std::string::npos) break;
                std::string obj = json.substr(pos, objEnd - pos + 1);
                std::string id = extract_json_str_val(obj, "id");
                uint64_t order = extract_json_u64(obj, "order", 0);
                if (!id.empty() && id.size() <= 64u) {
                    AppAudioWindowRef ref{};
                    ref.id = std::move(id);
                    ref.order = order;
                    out.windows.push_back(std::move(ref));
                }
                pos = objEnd + 1;
            }
        }
    }
    return true;
}

inline std::string serialize_app_audio_route_map_json(const AppAudioRoutePlan& plan) {
    std::ostringstream oss;
    oss << "{\"mode\":\"" << (plan.splitMode ? "split" : "single") << "\""
        << ",\"single_anchor_window_id\":\"" << json_escape(plan.singleAnchorWindowId) << "\""
        << ",\"routes\":[";
    bool first = true;
    if (plan.splitMode && !plan.residualRootPids.empty()) {
        oss << "{\"route_id\":0,\"window_id\":\"\",\"kind\":\"residual\"}";
        first = false;
    }
    if (plan.splitMode) {
        for (const auto& r : plan.appRoutes) {
            if (!first) oss << ",";
            first = false;
            oss << "{\"route_id\":" << r.routeId
                << ",\"window_id\":\"" << json_escape(r.windowId) << "\""
                << ",\"kind\":\"" << json_escape(r.kind) << "\""
                << ",\"pid\":" << r.rootPid << "}";
        }
    }
    oss << "]}";
    return oss.str();
}

inline std::unordered_map<DWORD, ProcTreeNode> snapshot_process_tree() {
    std::unordered_map<DWORD, ProcTreeNode> tree;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return tree;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == 0) continue;
            ProcTreeNode node{};
            node.pid = pe.th32ProcessID;
            node.parentPid = pe.th32ParentProcessID;
            node.exeLower = audio_router_detail::to_lower_wide(std::wstring(pe.szExeFile));
            tree[node.pid] = std::move(node);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return tree;
}

inline DWORD resolve_same_exe_tree_root(
    DWORD pid,
    const std::unordered_map<DWORD, ProcTreeNode>& tree
) {
    if (pid == 0) return 0;
    auto it = tree.find(pid);
    if (it == tree.end() || it->second.exeLower.empty()) return pid;

    const std::wstring targetExe = it->second.exeLower;
    DWORD curPid = pid;
    std::unordered_set<DWORD> visited;
    visited.insert(curPid);

    for (int depth = 0; depth < 16; ++depth) {
        auto curIt = tree.find(curPid);
        if (curIt == tree.end()) break;
        DWORD ppid = curIt->second.parentPid;
        if (ppid == 0 || ppid == curPid || visited.count(ppid) != 0) break;
        auto pIt = tree.find(ppid);
        if (pIt == tree.end()) break;
        if (pIt->second.exeLower != targetExe) {
            // Unify steamwebhelper.exe (Steam Soundtrack / Store / Chat) under parent steam.exe.
            if (curIt->second.exeLower == L"steamwebhelper.exe" && pIt->second.exeLower == L"steam.exe") {
                curPid = ppid;
                visited.insert(curPid);
                for (int sDepth = 0; sDepth < 16; ++sDepth) {
                    auto sCurIt = tree.find(curPid);
                    if (sCurIt == tree.end()) break;
                    DWORD sPpid = sCurIt->second.parentPid;
                    if (sPpid == 0 || sPpid == curPid || visited.count(sPpid) != 0) break;
                    auto sPIt = tree.find(sPpid);
                    if (sPIt == tree.end() || sPIt->second.exeLower != L"steam.exe") break;
                    curPid = sPpid;
                    visited.insert(curPid);
                }
            }
            break;
        }
        curPid = ppid;
        visited.insert(curPid);
    }
    return curPid;
}

inline bool is_pid_in_tree_of(
    DWORD pid,
    DWORD ancestorRootPid,
    const std::unordered_map<DWORD, ProcTreeNode>& tree
) {
    if (pid == 0 || ancestorRootPid == 0) return false;
    if (pid == ancestorRootPid) return true;

    DWORD curPid = pid;
    std::unordered_set<DWORD> visited;
    visited.insert(curPid);
    for (int depth = 0; depth < 16; ++depth) {
        auto it = tree.find(curPid);
        if (it == tree.end()) return false;
        DWORD ppid = it->second.parentPid;
        if (ppid == 0 || ppid == curPid || visited.count(ppid) != 0) return false;
        if (ppid == ancestorRootPid) return true;
        curPid = ppid;
        visited.insert(curPid);
    }
    return false;
}

inline DWORD resolve_window_effective_pid(const std::string& winId) {
    if (winId.size() <= 2 || winId[0] != '0' || (winId[1] != 'x' && winId[1] != 'X')) {
        return 0;
    }
    char* endp = nullptr;
    unsigned long long val = std::strtoull(winId.c_str() + 2, &endp, 16);
    if (!endp || endp == winId.c_str() + 2 || *endp != '\0' || val == 0) {
        return 0;
    }
    HWND hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(val));
    if (!IsWindow(hwnd)) return 0;
    return audio_router_detail::resolve_window_effective_pid_w(hwnd);
}

inline void populate_window_effective_pids(AppAudioRouteControl& ctrl) {
    for (auto& w : ctrl.windows) {
        w.effectivePid = resolve_window_effective_pid(w.id);
    }
}

class AppAudioRoutingPlanner {
public:
    void reset() {
        m_lastAudibleMsByRootPid.clear();
        m_failedRootPidsUntilMs.clear();
        m_stableRouteIdByRootPid.clear();
        m_splitMode = false;
        m_lastMultiAudibleMs = 0;
        m_nextRouteId = 1u;
    }

    void mark_root_failed(DWORD rootPid, uint64_t nowMs) {
        if (rootPid == 0) return;
        m_failedRootPidsUntilMs[rootPid] = nowMs + kAppAudioFailedRootCooldownMs;
    }

    bool is_root_failed(DWORD rootPid, uint64_t nowMs) const {
        auto it = m_failedRootPidsUntilMs.find(rootPid);
        return it != m_failedRootPidsUntilMs.end() && nowMs < it->second;
    }

    AppAudioRoutePlan compute_plan(
        const AppAudioRouteControl& ctrl,
        const std::unordered_map<DWORD, ProcTreeNode>& tree,
        const std::vector<ActiveAudioSessionSample>& sessions,
        DWORD selfPid,
        uint64_t nowMs
    ) {
        AppAudioRoutePlan plan{};

        // Prune expired failure cooldowns.
        for (auto it = m_failedRootPidsUntilMs.begin(); it != m_failedRootPidsUntilMs.end();) {
            if (nowMs >= it->second) {
                it = m_failedRootPidsUntilMs.erase(it);
            } else {
                ++it;
            }
        }

        // 1. Group open App Windows by same-exe tree root, picking the most recently opened window.
        struct AppGroup {
            DWORD rootPid = 0;
            std::string anchorWindowId;
            uint64_t maxOrder = 0;
        };
        std::unordered_map<DWORD, AppGroup> groupsByRoot;
        std::unordered_set<DWORD> presentRoots;

        for (const auto& w : ctrl.windows) {
            if (w.id.empty() || w.effectivePid == 0 || w.effectivePid == selfPid) continue;
            if (!tree.empty() && tree.find(w.effectivePid) == tree.end()) continue;
            DWORD rootPid = resolve_same_exe_tree_root(w.effectivePid, tree);
            if (rootPid == 0 || rootPid == selfPid) continue;
            presentRoots.insert(rootPid);
            auto& grp = groupsByRoot[rootPid];
            if (grp.rootPid == 0) {
                grp.rootPid = rootPid;
                grp.anchorWindowId = w.id;
                grp.maxOrder = w.order;
            } else if (w.order > grp.maxOrder || (w.order == grp.maxOrder && w.id > grp.anchorWindowId)) {
                grp.anchorWindowId = w.id;
                grp.maxOrder = w.order;
            }
        }

        std::vector<DWORD> orderedGroupRoots;
        orderedGroupRoots.reserve(groupsByRoot.size());
        for (const auto& kv : groupsByRoot) {
            orderedGroupRoots.push_back(kv.first);
        }

        // Helper mapping any session PID to its open app group root (if any) or same-exe root.
        auto map_session_to_root = [&](DWORD spid, bool& outIsAppGroup) -> DWORD {
            outIsAppGroup = false;
            DWORD sameExeRoot = resolve_same_exe_tree_root(spid, tree);
            if (groupsByRoot.count(sameExeRoot) != 0) {
                outIsAppGroup = true;
                return sameExeRoot;
            }
            for (DWORD gRoot : orderedGroupRoots) {
                if (is_pid_in_tree_of(spid, gRoot, tree)) {
                    outIsAppGroup = true;
                    return gRoot;
                }
            }
            return sameExeRoot;
        };

        // 2. Collect present roots and update audible timestamps from current audio sessions.
        std::unordered_set<DWORD> rawAudibleAppRoots;
        std::unordered_set<DWORD> rawAudibleResidualRoots;
        for (const auto& s : sessions) {
            if (s.isSystemSounds || s.pid == 0 || s.pid == selfPid) continue;
            if (is_pid_in_tree_of(s.pid, selfPid, tree)) continue;
            bool isAppGrp = false;
            DWORD mappedRoot = map_session_to_root(s.pid, isAppGrp);
            if (mappedRoot == 0 || mappedRoot == selfPid) continue;
            presentRoots.insert(mappedRoot);
            if (s.peak > kAppAudioAudiblePeakThreshold) {
                m_lastAudibleMsByRootPid[mappedRoot] = nowMs;
                if (!is_root_failed(mappedRoot, nowMs)) {
                    if (isAppGrp) {
                        rawAudibleAppRoots.insert(mappedRoot);
                    } else if (!ctrl.dropResidual) {
                        rawAudibleResidualRoots.insert(mappedRoot);
                    }
                }
            }
        }

        // Prune stale audible timestamps.
        for (auto it = m_lastAudibleMsByRootPid.begin(); it != m_lastAudibleMsByRootPid.end();) {
            const uint64_t age = (nowMs >= it->second) ? (nowMs - it->second) : 0ULL;
            if (age > kAppAudioPruneStaleMs) {
                it = m_lastAudibleMsByRootPid.erase(it);
            } else {
                ++it;
            }
        }

        // 3. Determine active-audible app groups and residual roots (excluding cooled-down failed PIDs).
        std::vector<AppGroup> activeAppGroups;
        std::vector<DWORD> activeResidualRoots;
        std::unordered_set<DWORD> seenResidualRoots;

        for (const auto& kv : groupsByRoot) {
            DWORD rootPid = kv.first;
            if (is_root_failed(rootPid, nowMs)) continue;
            auto audIt = m_lastAudibleMsByRootPid.find(rootPid);
            if (audIt == m_lastAudibleMsByRootPid.end()) continue;
            if (nowMs < audIt->second || (nowMs - audIt->second) <= kAppAudioAudibleHoldMs) {
                activeAppGroups.push_back(kv.second);
            }
        }
        std::sort(activeAppGroups.begin(), activeAppGroups.end(), [](const AppGroup& a, const AppGroup& b) {
            if (a.maxOrder != b.maxOrder) return a.maxOrder > b.maxOrder;
            return a.anchorWindowId > b.anchorWindowId;
        });

        for (const auto& kv : m_lastAudibleMsByRootPid) {
            DWORD rootPid = kv.first;
            if (groupsByRoot.count(rootPid) != 0) continue;
            if (presentRoots.count(rootPid) == 0 && tree.find(rootPid) == tree.end()) continue;
            if (is_root_failed(rootPid, nowMs)) continue;
            if (nowMs < kv.second || (nowMs - kv.second) <= kAppAudioAudibleHoldMs) {
                if (seenResidualRoots.insert(rootPid).second) {
                    activeResidualRoots.push_back(rootPid);
                }
            }
        }
        std::sort(activeResidualRoots.begin(), activeResidualRoots.end(), [&](DWORD a, DWORD b) {
            uint64_t ta = m_lastAudibleMsByRootPid[a];
            uint64_t tb = m_lastAudibleMsByRootPid[b];
            if (ta != tb) return ta > tb;
            return a < b;
        });

        // 4. Anchor-count gate & split hysteresis.
        const bool hasFallbackAnchor = ctrl.hasMonitor || !ctrl.dropResidual;
        const size_t totalAnchors = groupsByRoot.size() + (hasFallbackAnchor ? 1u : 0u);
        const bool splitAllowed = ctrl.enabled && ctrl.spatial && !groupsByRoot.empty() && totalAnchors >= 2u;
        const size_t rawDistinctActive = rawAudibleAppRoots.size() + rawAudibleResidualRoots.size();
        const size_t totalDistinctActive =
            activeAppGroups.size() + (ctrl.dropResidual ? 0u : activeResidualRoots.size());

        bool wantSplit = false;
        if (splitAllowed && !activeAppGroups.empty() && rawDistinctActive >= 2u && !rawAudibleAppRoots.empty()) {
            wantSplit = true;
            m_lastMultiAudibleMs = nowMs;
        } else if (splitAllowed && !m_splitMode && !activeAppGroups.empty() && totalDistinctActive >= 2u) {
            wantSplit = true;
            m_lastMultiAudibleMs = nowMs;
        } else if (m_splitMode && splitAllowed && !activeAppGroups.empty() &&
                   nowMs >= m_lastMultiAudibleMs &&
                   (nowMs - m_lastMultiAudibleMs) <= kAppAudioSplitHoldMs) {
            wantSplit = true;
        }

        // 5. Build plan.
        if (wantSplit) {
            plan.splitMode = true;
            const size_t appCount = std::min(activeAppGroups.size(), kMaxAppAudioRoutes);
            for (size_t i = 0; i < appCount; ++i) {
                const auto& grp = activeAppGroups[i];
                uint32_t routeId = assign_stable_route_id(grp.rootPid);
                plan.appRoutes.push_back({ routeId, grp.anchorWindowId, "app", grp.rootPid });
            }
            if (!ctrl.dropResidual) {
                auto add_deduped_residual_pid = [&](DWORD candPid) {
                    if (candPid == 0) return;
                    for (const auto& r : plan.appRoutes) {
                        if (is_pid_in_tree_of(candPid, r.rootPid, tree)) return;
                    }
                    for (auto& existing : plan.residualRootPids) {
                        if (existing == candPid || is_pid_in_tree_of(candPid, existing, tree)) {
                            return;
                        }
                        if (is_pid_in_tree_of(existing, candPid, tree)) {
                            existing = candPid;
                            return;
                        }
                    }
                    if (plan.residualRootPids.size() < kMaxResidualAudioRoots) {
                        plan.residualRootPids.push_back(candPid);
                    }
                };
                for (size_t i = appCount; i < activeAppGroups.size(); ++i) {
                    add_deduped_residual_pid(activeAppGroups[i].rootPid);
                }
                for (DWORD rPid : activeResidualRoots) {
                    add_deduped_residual_pid(rPid);
                }
            }
            if (plan.appRoutes.empty()) {
                plan.splitMode = false;
                plan.residualRootPids.clear();
            }
        }

        m_splitMode = plan.splitMode;

        if (!plan.splitMode) {
            if (ctrl.enabled && ctrl.spatial && !activeAppGroups.empty()) {
                if (activeAppGroups.size() == 1 && (activeResidualRoots.empty() || ctrl.dropResidual)) {
                    plan.singleAnchorWindowId = activeAppGroups[0].anchorWindowId;
                } else if (!ctrl.hasMonitor && activeResidualRoots.empty()) {
                    plan.singleAnchorWindowId = activeAppGroups[0].anchorWindowId;
                } else {
                    plan.singleAnchorWindowId.clear();
                }
            } else {
                plan.singleAnchorWindowId.clear();
            }
        }

        // Prune unused route IDs only when no longer in any open group and not active.
        for (auto it = m_stableRouteIdByRootPid.begin(); it != m_stableRouteIdByRootPid.end();) {
            if (groupsByRoot.count(it->first) == 0 && m_lastAudibleMsByRootPid.count(it->first) == 0) {
                it = m_stableRouteIdByRootPid.erase(it);
            } else {
                ++it;
            }
        }

        return plan;
    }

private:
    uint32_t assign_stable_route_id(DWORD rootPid) {
        auto it = m_stableRouteIdByRootPid.find(rootPid);
        if (it != m_stableRouteIdByRootPid.end()) return it->second;
        uint32_t id = m_nextRouteId++;
        if (m_nextRouteId == 0u) m_nextRouteId = 1u;
        m_stableRouteIdByRootPid[rootPid] = id;
        return id;
    }

    std::unordered_map<DWORD, uint64_t> m_lastAudibleMsByRootPid;
    std::unordered_map<DWORD, uint64_t> m_failedRootPidsUntilMs;
    std::unordered_map<DWORD, uint32_t> m_stableRouteIdByRootPid;
    bool m_splitMode = false;
    uint64_t m_lastMultiAudibleMs = 0;
    uint32_t m_nextRouteId = 1u;
};

inline std::vector<ActiveAudioSessionSample> collect_active_audio_sessions(DWORD selfPid) {
    std::vector<ActiveAudioSessionSample> out;
    winrt::com_ptr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.put()))) || !en) {
        return out;
    }
    winrt::com_ptr<IMMDeviceCollection> col;
    if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, col.put())) || !col) {
        return out;
    }
    UINT devCount = 0;
    col->GetCount(&devCount);
    if (devCount == 0) return out;

    bool hasPhysical = false;
    for (UINT i = 0; i < devCount; ++i) {
        winrt::com_ptr<IMMDevice> d;
        if (FAILED(col->Item(i, d.put())) || !d) continue;
        if (!is_any_virtual_audio_endpoint_name(get_endpoint_friendly_name(d.get()))) {
            hasPhysical = true;
            break;
        }
    }

    for (UINT i = 0; i < devCount; ++i) {
        winrt::com_ptr<IMMDevice> d;
        if (FAILED(col->Item(i, d.put())) || !d) continue;
        if (hasPhysical && is_any_virtual_audio_endpoint_name(get_endpoint_friendly_name(d.get()))) {
            continue;
        }
        winrt::com_ptr<IAudioSessionManager2> mgr;
        if (FAILED(d->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, mgr.put_void())) || !mgr) {
            continue;
        }
        winrt::com_ptr<IAudioSessionEnumerator> sEnum;
        if (FAILED(mgr->GetSessionEnumerator(sEnum.put())) || !sEnum) {
            continue;
        }
        int sCount = 0;
        sEnum->GetCount(&sCount);
        for (int si = 0; si < sCount; ++si) {
            winrt::com_ptr<IAudioSessionControl> ctrl;
            if (FAILED(sEnum->GetSession(si, ctrl.put())) || !ctrl) continue;
            winrt::com_ptr<IAudioSessionControl2> ctrl2;
            if (FAILED(ctrl->QueryInterface(IID_PPV_ARGS(ctrl2.put()))) || !ctrl2) continue;

            AudioSessionState state = AudioSessionStateInactive;
            ctrl->GetState(&state);
            if (state == AudioSessionStateExpired) continue;

            const bool isSys = (ctrl2->IsSystemSoundsSession() == S_OK);
            DWORD pid = 0;
            if (!isSys) {
                if (FAILED(ctrl2->GetProcessId(&pid))) continue;
                if (pid == 0 || pid == selfPid) continue;
            }
            float peak = 0.0f;
            winrt::com_ptr<IAudioMeterInformation> meter;
            if (SUCCEEDED(ctrl->QueryInterface(IID_PPV_ARGS(meter.put()))) && meter) {
                meter->GetPeakValue(&peak);
            }
            if (state == AudioSessionStateActive || peak > kAppAudioAudiblePeakThreshold) {
                ActiveAudioSessionSample sample{};
                sample.pid = pid;
                sample.isSystemSounds = isSys;
                sample.peak = peak;
                sample.sessionActive = (state == AudioSessionStateActive);
                out.push_back(sample);
            }
        }
    }
    return out;
}

struct ProcessLoopbackTap {
    winrt::com_ptr<IAudioClient> client;
    winrt::com_ptr<IAudioCaptureClient> cap;
    HANDLE sampleEvent = nullptr;
    DWORD rootPid = 0;
    uint32_t routeId = 0;
    std::vector<float> pendingFloat;
    size_t pendingFloatOffset = 0;
    std::vector<int16_t> pendingPcm;
    size_t pendingPcmOffset = 0;
    int consecutiveSilentBlocks = 0;
    bool dtxMuted = false;
    uint64_t lastPacketTickMs = 0ULL;

    ProcessLoopbackTap() = default;
    ProcessLoopbackTap(const ProcessLoopbackTap&) = delete;
    ProcessLoopbackTap& operator=(const ProcessLoopbackTap&) = delete;

    ProcessLoopbackTap(ProcessLoopbackTap&& other) noexcept {
        *this = std::move(other);
    }

    ProcessLoopbackTap& operator=(ProcessLoopbackTap&& other) noexcept {
        if (this != &other) {
            close();
            client = std::move(other.client);
            cap = std::move(other.cap);
            sampleEvent = other.sampleEvent;
            other.sampleEvent = nullptr;
            rootPid = other.rootPid;
            routeId = other.routeId;
            pendingFloat = std::move(other.pendingFloat);
            pendingFloatOffset = other.pendingFloatOffset;
            pendingPcm = std::move(other.pendingPcm);
            pendingPcmOffset = other.pendingPcmOffset;
            consecutiveSilentBlocks = other.consecutiveSilentBlocks;
            dtxMuted = other.dtxMuted;
            lastPacketTickMs = other.lastPacketTickMs;
            other.pendingFloatOffset = 0;
            other.pendingPcmOffset = 0;
            other.consecutiveSilentBlocks = 0;
            other.dtxMuted = false;
            other.lastPacketTickMs = 0ULL;
        }
        return *this;
    }

    ~ProcessLoopbackTap() {
        close();
    }

    bool open(DWORD targetRootPid, uint32_t targetRouteId) {
        close();
        if (targetRootPid == 0) return false;
        winrt::com_ptr<IAudioClient> c;
        winrt::com_ptr<IAudioCaptureClient> cp;
        HANDLE ev = nullptr;
        if (!try_open_process_loopback(c, cp, ev, targetRootPid, D2XR_PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE)) {
            if (ev) CloseHandle(ev);
            return false;
        }
        if (FAILED(c->Start())) {
            if (ev) CloseHandle(ev);
            return false;
        }
        client = std::move(c);
        cap = std::move(cp);
        sampleEvent = ev;
        rootPid = targetRootPid;
        routeId = targetRouteId;
        lastPacketTickMs = GetTickCount64();
        pendingFloat.reserve(960 * 4);
        pendingPcm.reserve(960 * 4);
        return true;
    }

    void close() {
        if (client) {
            client->Stop();
        }
        cap = nullptr;
        client = nullptr;
        if (sampleEvent) {
            CloseHandle(sampleEvent);
            sampleEvent = nullptr;
        }
        pendingFloat.clear();
        pendingFloatOffset = 0;
        pendingPcm.clear();
        pendingPcmOffset = 0;
        consecutiveSilentBlocks = 0;
        dtxMuted = false;
        lastPacketTickMs = 0ULL;
        rootPid = 0;
        routeId = 0;
    }

    bool drain_into_pending(bool preferFloat) {
        if (!cap) return false;
        UINT32 pktFrames = 0;
        if (FAILED(cap->GetNextPacketSize(&pktFrames))) {
            return false;
        }
        while (pktFrames > 0) {
            BYTE* pData = nullptr;
            UINT32 numFrames = 0;
            DWORD flags = 0;
            if (FAILED(cap->GetBuffer(&pData, &numFrames, &flags, nullptr, nullptr))) {
                break;
            }
            if (numFrames > 0) {
                lastPacketTickMs = GetTickCount64();
            }
            const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !pData;
            if (preferFloat) {
                append_float32_frames(pData, numFrames, silent, 48000, 2, true, pendingFloat);
            } else {
                append_pcm16_frames_cubic(pData, numFrames, silent, 48000, 2, true, pendingPcm);
            }
            cap->ReleaseBuffer(numFrames);
            if (FAILED(cap->GetNextPacketSize(&pktFrames))) {
                break;
            }
        }
        // Bound buffered latency strictly to <= 120ms (12 blocks)
        constexpr size_t kMaxSamples = 480u * 2u * 12u;
        if (preferFloat) {
            size_t avail = pendingFloat.size() - pendingFloatOffset;
            if (avail > kMaxSamples) {
                pendingFloatOffset = pendingFloat.size() - kMaxSamples;
            }
        } else {
            size_t avail = pendingPcm.size() - pendingPcmOffset;
            if (avail > kMaxSamples) {
                pendingPcmOffset = pendingPcm.size() - kMaxSamples;
            }
        }
        return true;
    }

    bool has_chunk(bool preferFloat) const {
        constexpr size_t kChunkSamples = 480u * 2u;
        if (preferFloat) return (pendingFloat.size() - pendingFloatOffset) >= kChunkSamples;
        return (pendingPcm.size() - pendingPcmOffset) >= kChunkSamples;
    }

    size_t pending_chunks(bool preferFloat) const {
        constexpr size_t kChunkSamples = 480u * 2u;
        if (preferFloat) return (pendingFloat.size() - pendingFloatOffset) / kChunkSamples;
        return (pendingPcm.size() - pendingPcmOffset) / kChunkSamples;
    }

    void trim_pending_to_max_chunks(bool preferFloat, size_t maxChunks) {
        constexpr size_t kChunkSamples = 480u * 2u;
        const size_t maxSamples = maxChunks * kChunkSamples;
        if (preferFloat) {
            const size_t avail = pendingFloat.size() - pendingFloatOffset;
            if (avail > maxSamples) {
                pendingFloatOffset = pendingFloat.size() - maxSamples;
                compact_if_needed(true);
            }
        } else {
            const size_t avail = pendingPcm.size() - pendingPcmOffset;
            if (avail > maxSamples) {
                pendingPcmOffset = pendingPcm.size() - maxSamples;
                compact_if_needed(false);
            }
        }
    }

    void compact_if_needed(bool preferFloat) {
        if (preferFloat) {
            if (pendingFloatOffset > 0 && (pendingFloatOffset >= 480u * 2u * 4u || pendingFloatOffset == pendingFloat.size())) {
                pendingFloat.erase(pendingFloat.begin(), pendingFloat.begin() + static_cast<std::ptrdiff_t>(pendingFloatOffset));
                pendingFloatOffset = 0;
            }
        } else {
            if (pendingPcmOffset > 0 && (pendingPcmOffset >= 480u * 2u * 4u || pendingPcmOffset == pendingPcm.size())) {
                pendingPcm.erase(pendingPcm.begin(), pendingPcm.begin() + static_cast<std::ptrdiff_t>(pendingPcmOffset));
                pendingPcmOffset = 0;
            }
        }
    }
};

inline bool should_emit_residual_mix_chunk(
    size_t readyCount,
    size_t liveActiveCount,
    size_t maxPendingChunks,
    uint64_t nowMs,
    uint64_t lastEmitMs,
    uint64_t minIntervalMs = 9ULL
) {
    if (readyCount == 0u) return false;
    if (liveActiveCount == 0u || readyCount >= liveActiveCount) return true;
    if (maxPendingChunks >= 4u &&
        (lastEmitMs == 0ULL || nowMs < lastEmitMs || (nowMs - lastEmitMs) >= minIntervalMs)) {
        return true;
    }
    return false;
}

inline bool test_audio_app_router_logic() {
    static_assert(sizeof(Kda2Header) == 12, "Kda2Header must be 12 bytes");
    const DWORD selfPid = GetCurrentProcessId();

    // 1) Control JSON parse + Route Map JSON serialize check
    {
        AppAudioRouteControl ctrl;
        const std::string ctrlJson =
            "{\"enabled\":true,\"spatial\":true,\"residual\":\"mix\",\"has_monitor\":false,"
            "\"windows\":[{\"id\":\"0x100\",\"order\":1},{\"id\":\"0x200\",\"order\":2}]}";
        if (!parse_app_audio_route_control_json(ctrlJson, ctrl)) return false;
        if (!ctrl.enabled || !ctrl.spatial || ctrl.dropResidual || ctrl.hasMonitor) return false;
        if (ctrl.windows.size() != 2 || ctrl.windows[0].id != "0x100" || ctrl.windows[0].order != 1 ||
            ctrl.windows[1].id != "0x200" || ctrl.windows[1].order != 2) {
            return false;
        }
        AppAudioRoutePlan plan;
        plan.splitMode = true;
        plan.appRoutes.push_back({ 3u, "0x200", "app", 500u });
        plan.residualRootPids.push_back(900u);
        std::string mapJson = serialize_app_audio_route_map_json(plan);
        if (mapJson.find("\"mode\":\"split\"") == std::string::npos ||
            mapJson.find("\"route_id\":0") == std::string::npos ||
            mapJson.find("\"route_id\":3") == std::string::npos ||
            mapJson.find("\"window_id\":\"0x200\"") == std::string::npos) {
            return false;
        }
    }

    // Synthetic process tree:
    //   explorer.exe (100)
    //     -> chrome.exe (200) -> chrome.exe (201, window A), chrome.exe (202, window B), chrome.exe (203, audio utility)
    //     -> game.exe (300) -> game_helper.exe (301, audio)
    //     -> discord.exe (400)
    //     -> app3.exe (500), app4.exe (600), app5.exe (700)
    std::unordered_map<DWORD, ProcTreeNode> tree;
    tree[100] = { 100, 4, L"explorer.exe" };
    tree[200] = { 200, 100, L"chrome.exe" };
    tree[201] = { 201, 200, L"chrome.exe" };
    tree[202] = { 202, 200, L"chrome.exe" };
    tree[203] = { 203, 200, L"chrome.exe" };
    tree[300] = { 300, 100, L"game.exe" };
    tree[301] = { 301, 300, L"game_helper.exe" };
    tree[400] = { 400, 100, L"discord.exe" };
    tree[500] = { 500, 100, L"app3.exe" };
    tree[600] = { 600, 100, L"app4.exe" };
    tree[700] = { 700, 100, L"app5.exe" };

    // 2) Same-exe tree root resolution keeps unrelated explorer children separate
    if (resolve_same_exe_tree_root(201, tree) != 200 ||
        resolve_same_exe_tree_root(203, tree) != 200 ||
        resolve_same_exe_tree_root(300, tree) != 300 ||
        !is_pid_in_tree_of(301, 300, tree) ||
        is_pid_in_tree_of(300, 200, tree)) {
        return false;
    }

    // 3) Chrome multi-window dedup -> latest order wins; closing latest falls back to older window
    {
        AppAudioRoutingPlanner planner;
        AppAudioRouteControl ctrl;
        ctrl.enabled = true;
        ctrl.spatial = true;
        ctrl.windows = {
            { "0xA1", 1, 201 },
            { "0xA2", 2, 202 },
        };
        std::vector<ActiveAudioSessionSample> sessions = {
            { 203, false, 0.25f, true }
        };
        auto p1 = planner.compute_plan(ctrl, tree, sessions, selfPid, 1000);
        if (p1.splitMode || p1.singleAnchorWindowId != "0xA2") return false;

        ctrl.windows = { { "0xA1", 1, 201 } };
        auto p2 = planner.compute_plan(ctrl, tree, sessions, selfPid, 1200);
        if (p2.splitMode || p2.singleAnchorWindowId != "0xA1") return false;
    }

    // 4) Unrelated apps under shared explorer.exe split when both audible + self/system-sounds ignored
    {
        AppAudioRoutingPlanner planner;
        AppAudioRouteControl ctrl;
        ctrl.enabled = true;
        ctrl.spatial = true;
        ctrl.windows = {
            { "0xC1", 1, 201 },
            { "0xG1", 2, 300 },
        };
        std::vector<ActiveAudioSessionSample> sessions = {
            { 0, true, 0.9f, true },
            { selfPid, false, 0.9f, true },
            { 203, false, 0.2f, true },
            { 301, false, 0.3f, true },
        };
        auto p = planner.compute_plan(ctrl, tree, sessions, selfPid, 2000);
        if (!p.splitMode || p.appRoutes.size() != 2 || !p.residualRootPids.empty()) return false;
        if (p.appRoutes[0].windowId != "0xG1" || p.appRoutes[1].windowId != "0xC1") return false;

        // 5) Hysteresis: drop to 1 audible app -> stay split at +2000ms, revert at +4500ms
        std::vector<ActiveAudioSessionSample> oneSession = {
            { 203, false, 0.2f, true }
        };
        auto pHold = planner.compute_plan(ctrl, tree, oneSession, selfPid, 4000);
        if (!pHold.splitMode) return false;
        auto pDrop = planner.compute_plan(ctrl, tree, oneSession, selfPid, 6500);
        if (pDrop.splitMode || pDrop.singleAnchorWindowId != "0xC1") return false;
    }

    // 6) > 4 simultaneous audible apps -> top 4 by maxOrder get app routes, 5th demoted to residual
    {
        AppAudioRoutingPlanner planner;
        AppAudioRouteControl ctrl;
        ctrl.enabled = true;
        ctrl.spatial = true;
        ctrl.windows = {
            { "0xW1", 1, 201 },
            { "0xW2", 2, 300 },
            { "0xW3", 3, 400 },
            { "0xW4", 4, 500 },
            { "0xW5", 5, 600 },
        };
        std::vector<ActiveAudioSessionSample> sessions = {
            { 203, false, 0.2f, true },
            { 300, false, 0.2f, true },
            { 400, false, 0.2f, true },
            { 500, false, 0.2f, true },
            { 600, false, 0.2f, true },
        };
        auto p = planner.compute_plan(ctrl, tree, sessions, selfPid, 10000);
        if (!p.splitMode || p.appRoutes.size() != 4 || p.residualRootPids.size() != 1) return false;
        if (p.residualRootPids[0] != 200u) return false;
    }

    // 7) 1 open App Window + no monitor + background app playing -> split (window vs Home panel route 0)
    {
        AppAudioRoutingPlanner planner;
        AppAudioRouteControl ctrl;
        ctrl.enabled = true;
        ctrl.spatial = true;
        ctrl.dropResidual = false;
        ctrl.hasMonitor = false;
        ctrl.windows = { { "0xC1", 1, 201 } };
        std::vector<ActiveAudioSessionSample> bothSessions = {
            { 203, false, 0.25f, true },
            { 400, false, 0.30f, true },
        };
        auto pSplit = planner.compute_plan(ctrl, tree, bothSessions, selfPid, 20000);
        if (!pSplit.splitMode || pSplit.appRoutes.size() != 1 || pSplit.residualRootPids.size() != 1) return false;
        if (pSplit.appRoutes[0].windowId != "0xC1" || pSplit.residualRootPids[0] != 400u) return false;
    }

    // 8) 1 open App Window + no monitor + ONLY background app playing -> single mode on Home panel ("")
    {
        AppAudioRoutingPlanner planner;
        AppAudioRouteControl ctrl;
        ctrl.enabled = true;
        ctrl.spatial = true;
        ctrl.dropResidual = false;
        ctrl.hasMonitor = false;
        ctrl.windows = { { "0xC1", 1, 201 } };
        std::vector<ActiveAudioSessionSample> bgOnly = {
            { 400, false, 0.30f, true },
        };
        auto pHome = planner.compute_plan(ctrl, tree, bgOnly, selfPid, 21000);
        if (pHome.splitMode || !pHome.singleAnchorWindowId.empty()) return false;
    }

    // 9) Live INCLUDE process loopback smoke test
    {
        ProcessLoopbackTap tap;
        if (!tap.open(selfPid, 99u)) return false;
        tap.close();
    }

    // 10) Steam + steamwebhelper tree unification and residual ancestor/descendant dedup
    {
        auto steamTree = tree;
        steamTree[800] = { 800, 100, L"steam.exe" };
        steamTree[801] = { 801, 800, L"steamwebhelper.exe" };
        steamTree[802] = { 802, 801, L"steamwebhelper.exe" };
        steamTree[900] = { 900, 100, L"parent_app.exe" };
        steamTree[901] = { 901, 900, L"child_audio.exe" };
        if (resolve_same_exe_tree_root(801, steamTree) != 800 ||
            resolve_same_exe_tree_root(802, steamTree) != 800) {
            return false;
        }
        AppAudioRoutingPlanner planner;
        AppAudioRouteControl ctrl;
        ctrl.enabled = true;
        ctrl.spatial = true;
        ctrl.dropResidual = false;
        ctrl.hasMonitor = false;
        ctrl.windows = { { "0xC1", 1, 201 } };
        std::vector<ActiveAudioSessionSample> sessions = {
            { 203, false, 0.25f, true },
            { 800, false, 0.25f, true },
            { 802, false, 0.30f, true },
        };
        auto pSteam = planner.compute_plan(ctrl, steamTree, sessions, selfPid, 30000);
        if (!pSteam.splitMode || pSteam.residualRootPids.size() != 1u || pSteam.residualRootPids[0] != 800u) {
            return false;
        }
        AppAudioRoutingPlanner genPlanner;
        std::vector<ActiveAudioSessionSample> genSessions = {
            { 203, false, 0.25f, true },
            { 901, false, 0.25f, true },
            { 900, false, 0.25f, true },
        };
        auto pGen = genPlanner.compute_plan(ctrl, steamTree, genSessions, selfPid, 31000);
        if (!pGen.splitMode || pGen.residualRootPids.size() != 1u || pGen.residualRootPids[0] != 900u) {
            return false;
        }
    }

    // 11) Time-aligned residual mix pacing prevents interleaving two out-of-phase taps
    {
        if (should_emit_residual_mix_chunk(0u, 2u, 0u, 1000ULL, 990ULL)) return false;
        if (should_emit_residual_mix_chunk(1u, 2u, 1u, 1000ULL, 995ULL)) return false;
        if (!should_emit_residual_mix_chunk(2u, 2u, 1u, 1000ULL, 995ULL)) return false;
        if (!should_emit_residual_mix_chunk(1u, 2u, 4u, 1000ULL, 990ULL)) return false;
        if (should_emit_residual_mix_chunk(1u, 2u, 4u, 1000ULL, 996ULL)) return false;
        if (!should_emit_residual_mix_chunk(1u, 1u, 1u, 1000ULL, 995ULL)) return false;
    }

    return true;
}

} // namespace desk2xr
