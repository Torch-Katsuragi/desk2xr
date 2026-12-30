#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <winrt/base.h>

#include "window_anti_occlusion_win.hpp"
#include "sys_bridge_win.hpp"
#include "logger_win.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace desk2xr {

// Lightweight 16x24 (384-pixel) GPU motion ratio probe matching GpuNonBlackProbe's 12-ROI layout.
class GpuWindowMotionProbe {
public:
    void reset() {
        m_staging = nullptr;
        m_fmt = DXGI_FORMAT_UNKNOWN;
        m_prevPixels.clear();
        m_hasPrev = false;
    }

    // Returns ratio in [0.0f, 1.0f] of sampled pixels whose RGB L1 delta >= 18.
    // Returns 0.0f on the first sample after reset().
    float sample_changed_ratio(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* tex) {
        if (!dev || !ctx || !tex) return 0.0f;
        D3D11_TEXTURE2D_DESC desc{};
        tex->GetDesc(&desc);
        if (desc.SampleDesc.Count != 1 || desc.Width < 16 || desc.Height < 16) {
            return 0.0f;
        }
        if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM &&
            desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM_SRGB &&
            desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM &&
            desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) {
            return 0.0f;
        }
        if (!m_staging || m_fmt != desc.Format) {
            m_staging = nullptr;
            m_fmt = DXGI_FORMAT_UNKNOWN;
            m_hasPrev = false;
            D3D11_TEXTURE2D_DESC sd{};
            sd.Width = 16;
            sd.Height = 24;
            sd.MipLevels = 1;
            sd.ArraySize = 1;
            sd.Format = desc.Format;
            sd.SampleDesc.Count = 1;
            sd.Usage = D3D11_USAGE_STAGING;
            sd.BindFlags = 0;
            sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(dev->CreateTexture2D(&sd, nullptr, m_staging.put()))) {
                return 0.0f;
            }
            m_fmt = desc.Format;
        }

        const uint32_t marginX = std::min<uint32_t>(desc.Width / 12, desc.Width - 16);
        const uint32_t xs[3] = {
            marginX,
            (desc.Width - 16) / 2,
            desc.Width - 16 - marginX
        };
        const uint32_t ys[4] = {
            std::min<uint32_t>(desc.Height / 8, desc.Height - 2),
            (desc.Height - 2) / 2,
            std::min<uint32_t>((desc.Height * 3) / 4, desc.Height - 2),
            (desc.Height >= 24) ? (desc.Height - 20) : (desc.Height - 2)
        };

        UINT boxIdx = 0;
        for (int ry = 0; ry < 4; ++ry) {
            for (int rx = 0; rx < 3; ++rx) {
                D3D11_BOX box{ xs[rx], ys[ry], 0, xs[rx] + 16, ys[ry] + 2, 1 };
                ctx->CopySubresourceRegion(m_staging.get(), 0, 0, boxIdx * 2, 0, tex, 0, &box);
                ++boxIdx;
            }
        }

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(m_staging.get(), 0, D3D11_MAP_READ, 0, &mapped))) {
            return 0.0f;
        }

        constexpr size_t kTotalPx = 16u * 24u;
        std::vector<uint8_t> cur(kTotalPx * 3u, 0u);
        const uint8_t* base = static_cast<const uint8_t*>(mapped.pData);
        size_t idx = 0;
        for (int row = 0; row < 24; ++row) {
            const uint8_t* rowPtr = base + static_cast<size_t>(row) * mapped.RowPitch;
            for (int col = 0; col < 16; ++col) {
                const uint8_t* px = rowPtr + static_cast<size_t>(col) * 4u;
                cur[idx * 3u + 0u] = px[0];
                cur[idx * 3u + 1u] = px[1];
                cur[idx * 3u + 2u] = px[2];
                ++idx;
            }
        }
        ctx->Unmap(m_staging.get(), 0);

        float ratio = 0.0f;
        if (m_hasPrev && m_prevPixels.size() == cur.size()) {
            size_t changed = 0;
            for (size_t i = 0; i < kTotalPx; ++i) {
                const int d0 = std::abs(static_cast<int>(cur[i * 3u + 0u]) - static_cast<int>(m_prevPixels[i * 3u + 0u]));
                const int d1 = std::abs(static_cast<int>(cur[i * 3u + 1u]) - static_cast<int>(m_prevPixels[i * 3u + 1u]));
                const int d2 = std::abs(static_cast<int>(cur[i * 3u + 2u]) - static_cast<int>(m_prevPixels[i * 3u + 2u]));
                if ((d0 + d1 + d2) >= 18) {
                    ++changed;
                }
            }
            ratio = static_cast<float>(changed) / static_cast<float>(kTotalPx);
        }
        m_prevPixels.swap(cur);
        m_hasPrev = true;
        return ratio;
    }

private:
    winrt::com_ptr<ID3D11Texture2D> m_staging;
    DXGI_FORMAT m_fmt = DXGI_FORMAT_UNKNOWN;
    std::vector<uint8_t> m_prevPixels;
    bool m_hasPrev = false;
};

// Pure hysteresis classifier: ignores tiny cursor blinks (<3%) and promotes windows with
// sustained visual motion (>=3% area changed at least twice within 4s).
class WindowMotionClassifier {
public:
    static constexpr float kChangedRatioThreshold = 0.03f;
    static constexpr int64_t kPromoteWindowMs = 4000;
    static constexpr size_t kMinHitsToPromote = 2;
    static constexpr int64_t kDemoteIdleMs = 8000;

    void reset() {
        m_hitTimesMs.clear();
        m_lastMotionMs = 0;
        m_isDynamic = false;
    }

    bool observe(int64_t nowMs, float changedRatio) {
        if (changedRatio >= kChangedRatioThreshold) {
            m_lastMotionMs = nowMs;
            m_hitTimesMs.push_back(nowMs);
            while (!m_hitTimesMs.empty() && (nowMs - m_hitTimesMs.front()) > kPromoteWindowMs) {
                m_hitTimesMs.pop_front();
            }
            if (!m_isDynamic && m_hitTimesMs.size() >= kMinHitsToPromote) {
                m_isDynamic = true;
            }
        } else {
            tick_idle(nowMs);
        }
        return m_isDynamic;
    }

    bool tick_idle(int64_t nowMs) {
        while (!m_hitTimesMs.empty() && (nowMs - m_hitTimesMs.front()) > kPromoteWindowMs) {
            m_hitTimesMs.pop_front();
        }
        if (m_isDynamic && m_lastMotionMs > 0 && (nowMs - m_lastMotionMs) >= kDemoteIdleMs) {
            m_isDynamic = false;
        }
        return m_isDynamic;
    }

    bool is_dynamic() const { return m_isDynamic; }

private:
    std::deque<int64_t> m_hitTimesMs;
    int64_t m_lastMotionMs = 0;
    bool m_isDynamic = false;
};

struct StagingWindowInput {
    HWND hwnd = nullptr;
    RECT visRect{};
    bool isFocused = false;
    bool isDynamic = false;
    bool isStubbornTopmost = false;
    bool isMaximized = false;
    bool isEligibleForMove = true;
    bool alreadyStaged = false;
};

struct StagingPlacement {
    HWND hwnd = nullptr;
    int targetVisX = 0;
    int targetVisY = 0;
    bool isDynamicTier = false;
    bool isStubbornTopmost = false;
};

inline bool rects_overlap_positive(const RECT& a, const RECT& b) {
    RECT inter{};
    return IntersectRect(&inter, &a, &b) != FALSE;
}

inline bool is_rect_center_inside(const RECT& inner, const RECT& container) {
    const LONG cx = (inner.left + inner.right) / 2;
    const LONG cy = (inner.top + inner.bottom) / 2;
    return cx >= container.left && cx < container.right &&
           cy >= container.top && cy < container.bottom;
}

// Pure layout solver for resident staging monitor placement:
// - Never moves newly-focused, maximized, or ineligible windows (e.g., borderless games).
// - Keeps already-staged windows resident on the staging monitor even when focused or temporarily
//   idle/paused (preserving their current position when already inside stagingWorkRect so clicks
//   never snap or teleport them), except when a focused normal window inside stagingWorkRect is
//   overlapped by a stubborn topmost window also inside stagingWorkRect (temporarily restore the
//   normal window to the main monitor so clicks are not intercepted).
// - Moves non-focused dynamic windows overlapped by another non-staging window (left-aligned) and
//   stubborn topmost windows overlapping another non-staging window (right-aligned) into staggered
//   cascade offsets inside stagingWorkRect.
inline std::vector<StagingPlacement> compute_staging_placements(
    const std::vector<StagingWindowInput>& windows,
    const RECT& stagingWorkRect
) {
    std::vector<StagingPlacement> out;
    const int sw = static_cast<int>(stagingWorkRect.right - stagingWorkRect.left);
    const int sh = static_cast<int>(stagingWorkRect.bottom - stagingWorkRect.top);
    if (sw < 120 || sh < 80) {
        return out;
    }

    size_t cascadeIdx = 0;
    for (const auto& w : windows) {
        if (!w.hwnd || !w.isEligibleForMove || w.isMaximized) {
            continue;
        }
        const int ww = static_cast<int>(w.visRect.right - w.visRect.left);
        const int wh = static_cast<int>(w.visRect.bottom - w.visRect.top);
        if (ww <= 0 || wh <= 0) continue;

        const bool inStaging = is_rect_center_inside(w.visRect, stagingWorkRect);
        if (w.alreadyStaged) {
            if (w.isFocused && !w.isStubbornTopmost && inStaging) {
                bool overlappedByTopmostInStaging = false;
                for (const auto& occ : windows) {
                    if (!occ.hwnd || occ.hwnd == w.hwnd || !occ.isStubbornTopmost) continue;
                    if (!is_rect_center_inside(occ.visRect, stagingWorkRect)) continue;
                    if (rects_overlap_positive(w.visRect, occ.visRect)) {
                        overlappedByTopmostInStaging = true;
                        break;
                    }
                }
                if (overlappedByTopmostInStaging) {
                    continue;
                }
            }
            StagingPlacement pl;
            pl.hwnd = w.hwnd;
            if (inStaging) {
                pl.targetVisX = static_cast<int>(w.visRect.left);
                pl.targetVisY = static_cast<int>(w.visRect.top);
                cascadeIdx++;
            } else {
                const int slackX = std::max(0, sw - ww);
                const int slackY = std::max(0, sh - wh);
                const int stepX = (slackX >= 24) ? ((static_cast<int>(cascadeIdx) * 24) % (slackX + 1)) : 0;
                const int stepY = (slackY >= 24) ? ((static_cast<int>(cascadeIdx) * 24) % (slackY + 1)) : 0;
                pl.targetVisX = w.isStubbornTopmost
                    ? std::max<int>(static_cast<int>(stagingWorkRect.left), static_cast<int>(stagingWorkRect.right) - ww - stepX)
                    : (static_cast<int>(stagingWorkRect.left) + stepX);
                pl.targetVisY = static_cast<int>(stagingWorkRect.top) + stepY;
                cascadeIdx++;
            }
            pl.isDynamicTier = w.isDynamic || w.isStubbornTopmost;
            pl.isStubbornTopmost = w.isStubbornTopmost;
            out.push_back(pl);
            continue;
        }

        if (w.isFocused) {
            continue;
        }

        bool overlapsOtherNonStaging = false;
        for (const auto& other : windows) {
            if (!other.hwnd || other.hwnd == w.hwnd) continue;
            if (is_rect_center_inside(other.visRect, stagingWorkRect)) continue;
            if (rects_overlap_positive(w.visRect, other.visRect)) {
                overlapsOtherNonStaging = true;
                break;
            }
        }

        const bool wantStage =
            (w.isStubbornTopmost && overlapsOtherNonStaging) ||
            (w.isDynamic && !inStaging && overlapsOtherNonStaging);
        if (!wantStage) continue;

        const int slackX = std::max(0, sw - ww);
        const int slackY = std::max(0, sh - wh);
        const int stepX = (slackX >= 24) ? ((static_cast<int>(cascadeIdx) * 24) % (slackX + 1)) : 0;
        const int stepY = (slackY >= 24) ? ((static_cast<int>(cascadeIdx) * 24) % (slackY + 1)) : 0;

        StagingPlacement pl;
        pl.hwnd = w.hwnd;
        pl.targetVisX = w.isStubbornTopmost
            ? std::max<int>(static_cast<int>(stagingWorkRect.left), static_cast<int>(stagingWorkRect.right) - ww - stepX)
            : (static_cast<int>(stagingWorkRect.left) + stepX);
        pl.targetVisY = static_cast<int>(stagingWorkRect.top) + stepY;
        pl.isDynamicTier = w.isDynamic || w.isStubbornTopmost;
        pl.isStubbornTopmost = w.isStubbornTopmost;
        out.push_back(pl);
        cascadeIdx++;
    }
    return out;
}

namespace window_staging_detail {

struct SavedRectEntry {
    HWND hwnd = nullptr;
    DWORD pid = 0;
    int origLeft = 0;
    int origTop = 0;
    int origW = 0;
    int origH = 0;
    bool wasTopmost = false;
};

inline std::wstring encode_saved_rects_for_reg(const std::vector<SavedRectEntry>& items) {
    std::wostringstream oss;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0) oss << L',';
        oss << std::hex << reinterpret_cast<uintptr_t>(items[i].hwnd)
            << L':' << std::dec << items[i].pid
            << L':' << items[i].origLeft
            << L':' << items[i].origTop
            << L':' << items[i].origW
            << L':' << items[i].origH;
    }
    return oss.str();
}

inline std::vector<SavedRectEntry> decode_saved_rects_from_reg(const std::wstring& s) {
    std::vector<SavedRectEntry> out;
    size_t pos = 0;
    while (pos < s.size()) {
        size_t comma = s.find(L',', pos);
        std::wstring tok = (comma == std::wstring::npos) ? s.substr(pos) : s.substr(pos, comma - pos);
        pos = (comma == std::wstring::npos) ? s.size() : (comma + 1);
        std::vector<std::wstring> parts;
        size_t p = 0;
        while (p <= tok.size()) {
            size_t col = tok.find(L':', p);
            if (col == std::wstring::npos) {
                parts.push_back(tok.substr(p));
                break;
            }
            parts.push_back(tok.substr(p, col - p));
            p = col + 1;
        }
        if (parts.size() != 6) continue;
        wchar_t* e1 = nullptr;
        unsigned long long rawHw = std::wcstoull(parts[0].c_str(), &e1, 16);
        unsigned long rawPid = std::wcstoul(parts[1].c_str(), nullptr, 10);
        int l = std::wcstol(parts[2].c_str(), nullptr, 10);
        int t = std::wcstol(parts[3].c_str(), nullptr, 10);
        int w = std::wcstol(parts[4].c_str(), nullptr, 10);
        int h = std::wcstol(parts[5].c_str(), nullptr, 10);
        if (rawHw != 0 && rawPid != 0 && w > 0 && h > 0 && e1 && *e1 == L'\0') {
            SavedRectEntry e;
            e.hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(rawHw));
            e.pid = static_cast<DWORD>(rawPid);
            e.origLeft = l;
            e.origTop = t;
            e.origW = w;
            e.origH = h;
            out.push_back(e);
        }
    }
    return out;
}

inline bool is_window_eligible_for_staging(HWND hw, DWORD selfPid, const std::vector<RECT>& monitorRects) {
    if (!hw || !IsWindow(hw) || !IsWindowVisible(hw) || IsIconic(hw) || IsZoomed(hw)) {
        return false;
    }
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hw, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hw, &pid);
    if (pid == 0 || (selfPid != 0 && pid == selfPid && !is_streamable_self_window_hwnd(hw))) {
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
    // Reuse borderless fullscreen game guard so games are never moved across monitors.
    const RECT visRc = anti_occlusion_detail::query_visible_rect(hw);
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
    return true;
}

inline bool is_window_stubborn_topmost(HWND hw) {
    if (!hw || !IsWindow(hw)) return false;
    if ((GetWindowLongPtrW(hw, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0) return true;
    wchar_t clsBuf[96]{};
    if (GetClassNameW(hw, clsBuf, ARRAYSIZE(clsBuf)) > 0) {
        if (_wcsicmp(clsBuf, L"TaskManagerWindow") == 0) {
            return (GetWindowLongPtrW(hw, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        }
    }
    return false;
}

inline void move_window_vis_rect(HWND hw, int targetVisX, int targetVisY, HWND insertAfter, bool changeZ, bool synchronousMove = false) {
    if (!hw || !IsWindow(hw)) return;
    RECT outer{};
    if (!GetWindowRect(hw, &outer)) return;
    const RECT vis = anti_occlusion_detail::query_visible_rect(hw);
    const int dstX = targetVisX + static_cast<int>(outer.left - vis.left);
    const int dstY = targetVisY + static_cast<int>(outer.top - vis.top);
    const bool useAsync = !(synchronousMove && !IsHungAppWindow(hw));
    const UINT baseFlags = SWP_NOSIZE | SWP_NOACTIVATE | (useAsync ? SWP_ASYNCWINDOWPOS : 0u) | (changeZ ? 0u : SWP_NOZORDER);
    if (!SetWindowPos(hw, changeZ ? insertAfter : nullptr, dstX, dstY, 0, 0, baseFlags)) {
        if (changeZ) {
            SysBridgeClient::instance().set_window_pos_z(hw, insertAfter, dstX, dstY, 0, 0, baseFlags);
        } else {
            SysBridgeClient::instance().set_window_pos(hw, dstX, dstY, 0, 0, baseFlags);
        }
    }
}

inline void restore_window_outer_rect(HWND hw, int x, int y, int w, int h, bool synchronousMove = false) {
    if (!hw || !IsWindow(hw)) return;
    const bool useAsync = !(synchronousMove && !IsHungAppWindow(hw));
    const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | (useAsync ? SWP_ASYNCWINDOWPOS : 0u);
    if (!SetWindowPos(hw, nullptr, x, y, w, h, flags)) {
        SysBridgeClient::instance().set_window_pos(hw, x, y, w, h, flags);
    }
}

} // namespace window_staging_detail

class WindowStagingManager {
public:
    static constexpr const wchar_t* kRegSubkey = L"Software\\Desk2XR";
    static constexpr const wchar_t* kRegValue = L"StagedWindowRects";
    static constexpr const wchar_t* kBarrierClassName = L"Desk2XR_StagingOpaqueBarrier";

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

    static WindowStagingManager& instance() {
        static WindowStagingManager inst;
        return inst;
    }

    ~WindowStagingManager() {
        destroy_barrier_hwnd();
    }

    static void recover_stale_on_boot() {
        HKEY hk = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegSubkey, 0, KEY_READ | KEY_SET_VALUE, &hk) != ERROR_SUCCESS) {
            return;
        }
        wchar_t buf[4096]{};
        DWORD bytes = sizeof(buf) - sizeof(wchar_t);
        DWORD type = 0;
        if (RegQueryValueExW(hk, active_reg_value_name(), nullptr, &type, reinterpret_cast<LPBYTE>(buf), &bytes) == ERROR_SUCCESS &&
            type == REG_SZ) {
            auto entries = window_staging_detail::decode_saved_rects_from_reg(buf);
            int restored = 0;
            for (const auto& e : entries) {
                DWORD curPid = 0;
                if (!IsWindow(e.hwnd)) continue;
                GetWindowThreadProcessId(e.hwnd, &curPid);
                if (curPid != e.pid) continue;
                window_staging_detail::restore_window_outer_rect(e.hwnd, e.origLeft, e.origTop, e.origW, e.origH);
                restored++;
            }
            if (restored > 0) {
                DESK2XR_LOG_INFO("[staging] Recovered %d stale staged window(s) on boot/crash recovery", restored);
            }
            RegDeleteValueW(hk, active_reg_value_name());
        }
        RegCloseKey(hk);
    }

    bool is_hwnd_staged(HWND hw) const {
        if (!hw) return false;
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_saved.count(hw) > 0;
    }

    void notify_window_resized(HWND hw) {
        if (!hw || !IsWindow(hw)) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        auto it = m_saved.find(hw);
        if (it == m_saved.end()) return;
        DWORD curPid = 0;
        if (GetWindowThreadProcessId(hw, &curPid) == 0 || curPid != it->second.pid) return;
        RECT outer{};
        if (!GetWindowRect(hw, &outer)) return;
        const int newW = std::max<int>(1, outer.right - outer.left);
        const int newH = std::max<int>(1, outer.bottom - outer.top);
        if (it->second.origW != newW || it->second.origH != newH) {
            it->second.origW = newW;
            it->second.origH = newH;
            persist_reg_locked();
            DESK2XR_LOG_INFO("[staging] Synced staged window size hwnd=0x%llx pid=%lu -> %dx%d",
                             static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hw)),
                             static_cast<unsigned long>(curPid),
                             newW, newH);
        }
    }

    bool get_logical_outer_rect(HWND hw, RECT& outLogicalOuter) const {
        if (!hw || !IsWindow(hw)) return false;
        std::lock_guard<std::mutex> lk(m_mtx);
        auto it = m_saved.find(hw);
        if (it == m_saved.end()) return false;
        DWORD curPid = 0;
        if (GetWindowThreadProcessId(hw, &curPid) == 0 || curPid != it->second.pid) return false;
        int curW = it->second.origW;
        int curH = it->second.origH;
        RECT curOuter{};
        if (GetWindowRect(hw, &curOuter)) {
            curW = std::max<int>(1, curOuter.right - curOuter.left);
            curH = std::max<int>(1, curOuter.bottom - curOuter.top);
        }
        outLogicalOuter = RECT{
            it->second.origLeft,
            it->second.origTop,
            it->second.origLeft + curW,
            it->second.origTop + curH
        };
        return true;
    }

    void reconcile(
        const std::vector<StagingWindowInput>& rawInputs,
        bool hasStagingMonitor,
        const RECT& stagingWorkRect
    ) {
        if (!hasStagingMonitor || rawInputs.empty()) {
            restore_all();
            return;
        }

        const DWORD selfPid = GetCurrentProcessId();
        const std::vector<RECT> monitorRects = anti_occlusion_detail::enumerate_active_monitor_rects();

        std::lock_guard<std::mutex> lk(m_mtx);
        prune_dead_locked();

        std::unordered_set<HWND> activeSet;
        std::unordered_set<HWND> focusedSet;
        std::vector<StagingWindowInput> enriched;
        enriched.reserve(rawInputs.size());
        for (auto w : rawInputs) {
            if (!w.hwnd || !IsWindow(w.hwnd)) continue;
            activeSet.insert(w.hwnd);
            if (w.isFocused) {
                focusedSet.insert(w.hwnd);
            }
            w.visRect = anti_occlusion_detail::query_visible_rect(w.hwnd);
            w.isMaximized = (IsZoomed(w.hwnd) != FALSE);
            w.isStubbornTopmost = window_staging_detail::is_window_stubborn_topmost(w.hwnd);
            w.isEligibleForMove = window_staging_detail::is_window_eligible_for_staging(w.hwnd, selfPid, monitorRects);
            w.alreadyStaged = (m_saved.count(w.hwnd) > 0);
            enriched.push_back(w);
        }

        std::vector<StagingPlacement> placements = compute_staging_placements(enriched, stagingWorkRect);
        std::unordered_set<HWND> wantStaged;
        bool regDirty = false;

        for (const auto& pl : placements) {
            wantStaged.insert(pl.hwnd);
            if (m_saved.count(pl.hwnd) == 0) {
                RECT outer{};
                DWORD pid = 0;
                if (GetWindowRect(pl.hwnd, &outer) && GetWindowThreadProcessId(pl.hwnd, &pid) != 0 && pid != 0) {
                    window_staging_detail::SavedRectEntry entry;
                    entry.hwnd = pl.hwnd;
                    entry.pid = pid;
                    entry.origLeft = outer.left;
                    entry.origTop = outer.top;
                    entry.origW = std::max<int>(1, outer.right - outer.left);
                    entry.origH = std::max<int>(1, outer.bottom - outer.top);
                    entry.wasTopmost = (GetWindowLongPtrW(pl.hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
                    m_saved.emplace(pl.hwnd, entry);
                    regDirty = true;
                    DESK2XR_LOG_INFO("[staging] Staging hwnd=0x%llx pid=%lu -> (%d,%d) dyn=%d",
                                     static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(pl.hwnd)),
                                     static_cast<unsigned long>(pid), pl.targetVisX, pl.targetVisY,
                                     pl.isDynamicTier ? 1 : 0);
                }
            }
            const RECT curVis = anti_occlusion_detail::query_visible_rect(pl.hwnd);
            if (std::abs(curVis.left - pl.targetVisX) > 4 || std::abs(curVis.top - pl.targetVisY) > 4) {
                window_staging_detail::move_window_vis_rect(
                    pl.hwnd, pl.targetVisX, pl.targetVisY, nullptr, false, /*synchronousMove=*/pl.isStubbornTopmost
                );
            }
        }

        // Maintain opaque alpha=255 barrier immediately below staged windows so unrelated
        // background apps underneath remain fully occluded and do not spin up GPU 3D.
        if (!wantStaged.empty()) {
            HWND lowestNonTopmostStaged = nullptr;
            int steps = 0;
            for (HWND cur = GetTopWindow(nullptr); cur && steps < 256; cur = GetWindow(cur, GW_HWNDNEXT), ++steps) {
                if (wantStaged.count(cur) == 0) continue;
                if ((GetWindowLongPtrW(cur, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0) {
                    lowestNonTopmostStaged = cur;
                }
            }
            ensure_and_position_barrier_locked(
                stagingWorkRect,
                lowestNonTopmostStaged ? lowestNonTopmostStaged : HWND_TOP
            );
        } else {
            destroy_barrier_hwnd_locked();
        }

        // Restore windows that are no longer streamed or no longer staged.
        for (auto it = m_saved.begin(); it != m_saved.end(); ) {
            const bool keep = (activeSet.count(it->first) > 0) && (wantStaged.count(it->first) > 0);
            if (!keep) {
                restore_entry_locked(it->second, /*synchronousMove=*/(focusedSet.count(it->first) > 0));
                it = m_saved.erase(it);
                regDirty = true;
            } else {
                ++it;
            }
        }

        if (regDirty) {
            persist_reg_locked();
        }
    }

    void restore_all() {
        std::lock_guard<std::mutex> lk(m_mtx);
        destroy_barrier_hwnd_locked();
        if (m_saved.empty()) {
            delete_reg_value();
            return;
        }
        for (const auto& [hw, entry] : m_saved) {
            restore_entry_locked(entry);
        }
        m_saved.clear();
        delete_reg_value();
    }

    size_t staged_count() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_saved.size();
    }

    void destroy_barrier_hwnd() {
        std::lock_guard<std::mutex> lk(m_mtx);
        destroy_barrier_hwnd_locked();
    }

private:
    static const wchar_t*& reg_value_name_storage() {
        static const wchar_t* name = kRegValue;
        return name;
    }

    static constexpr UINT WM_BARRIER_UPDATE = WM_APP + 1;
    static constexpr UINT WM_BARRIER_CLOSE  = WM_APP + 2;

    static LRESULT CALLBACK barrier_wnd_proc(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (msg == WM_ERASEBKGND) return 1;
        if (msg == WM_PAINT) {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hw, &ps);
            RECT rc{};
            GetClientRect(hw, &rc);
            FillRect(hdc, &rc, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            EndPaint(hw, &ps);
            return 0;
        }
        if (msg == WM_BARRIER_CLOSE) {
            DestroyWindow(hw);
            return 0;
        }
        if (msg == WM_DESTROY) {
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hw, msg, wp, lp);
    }

    void ensure_and_position_barrier_locked(const RECT& workRc, HWND insertAfterHwnd) {
        const int w = std::max<int>(1, workRc.right - workRc.left);
        const int h = std::max<int>(1, workRc.bottom - workRc.top);
        if (!m_barrierHwnd || !IsWindow(m_barrierHwnd)) {
            if (m_barrierThread.joinable()) {
                m_barrierThread.join();
            }
            HANDLE hReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            HWND createdHwnd = nullptr;
            m_barrierThread = std::thread([this, workRc, w, h, hReady, &createdHwnd]() {
                HINSTANCE hInst = GetModuleHandleW(nullptr);
                WNDCLASSEXW wc{};
                wc.cbSize = sizeof(wc);
                wc.lpfnWndProc = &barrier_wnd_proc;
                wc.hInstance = hInst;
                wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
                wc.lpszClassName = kBarrierClassName;
                RegisterClassExW(&wc);

                // Strictly opaque (NO WS_EX_LAYERED) so DWM treats it as a hard occlusion barrier.
                HWND hw = CreateWindowExW(
                    WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                    kBarrierClassName,
                    L"Desk2XR Staging Barrier",
                    WS_POPUP,
                    workRc.left, workRc.top, w, h,
                    nullptr, nullptr, hInst, nullptr
                );
                if (hw) {
                    SetWindowDisplayAffinity(hw, 0x00000011u /* WDA_EXCLUDEFROMCAPTURE */);
                    ShowWindow(hw, SW_SHOWNOACTIVATE);
                }
                createdHwnd = hw;
                if (hReady) SetEvent(hReady);
                if (!hw) return;

                MSG msg{};
                while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            });
            if (hReady) {
                WaitForSingleObject(hReady, 500);
                CloseHandle(hReady);
            }
            m_barrierHwnd = createdHwnd;
        }
        if (m_barrierHwnd && IsWindow(m_barrierHwnd)) {
            SetWindowPos(
                m_barrierHwnd,
                insertAfterHwnd ? insertAfterHwnd : HWND_BOTTOM,
                workRc.left, workRc.top, w, h,
                SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_ASYNCWINDOWPOS
            );
        }
    }

    void destroy_barrier_hwnd_locked() {
        HWND hw = m_barrierHwnd;
        m_barrierHwnd = nullptr;
        if (hw && IsWindow(hw)) {
            PostMessageW(hw, WM_BARRIER_CLOSE, 0, 0);
        }
        if (m_barrierThread.joinable()) {
            m_barrierThread.join();
        }
    }

    void prune_dead_locked() {
        for (auto it = m_saved.begin(); it != m_saved.end(); ) {
            DWORD curPid = 0;
            if (!IsWindow(it->first) ||
                GetWindowThreadProcessId(it->first, &curPid) == 0 ||
                curPid != it->second.pid) {
                it = m_saved.erase(it);
            } else {
                ++it;
            }
        }
    }

    static void restore_entry_locked(const window_staging_detail::SavedRectEntry& entry, bool synchronousMove = false) {
        DWORD curPid = 0;
        if (!IsWindow(entry.hwnd)) return;
        GetWindowThreadProcessId(entry.hwnd, &curPid);
        if (curPid != entry.pid) return;
        window_staging_detail::restore_window_outer_rect(
            entry.hwnd, entry.origLeft, entry.origTop, entry.origW, entry.origH, synchronousMove
        );
        DESK2XR_LOG_INFO("[staging] Restored hwnd=0x%llx pid=%lu -> (%d,%d %dx%d)",
                         static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(entry.hwnd)),
                         static_cast<unsigned long>(entry.pid),
                         entry.origLeft, entry.origTop, entry.origW, entry.origH);
    }

    void persist_reg_locked() const {
        if (m_saved.empty()) {
            delete_reg_value();
            return;
        }
        std::vector<window_staging_detail::SavedRectEntry> items;
        items.reserve(m_saved.size());
        for (const auto& [hw, e] : m_saved) {
            items.push_back(e);
        }
        std::wstring encoded = window_staging_detail::encode_saved_rects_for_reg(items);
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
    std::unordered_map<HWND, window_staging_detail::SavedRectEntry> m_saved;
    HWND m_barrierHwnd = nullptr;
    std::thread m_barrierThread;
};

} // namespace desk2xr
