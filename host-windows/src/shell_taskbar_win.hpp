#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <UIAutomation.h>
#include <winrt/base.h>

#include "sources.hpp"
#include "window_tools_win.hpp"
#include "shell_jumplist_win.hpp"
#include "text_json_win.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace desk2xr {

struct ShellTaskbarNavItem {
    std::string kind;   // "start" | "search" | "app"
    std::string app_id;
    std::string name;
    std::string raw_name;
    RECT rect{};        // screen coords
    bool is_running = false;
    bool is_pinned = false;
    std::vector<std::string> window_ids;
};

struct ShellTaskbarRegionState {
    bool available = false;
    MonitorSource monitor{};
    RECT trayRect{};               // screen coordinates clamped to monitor.rect
    RECT systrayRect{};            // TrayNotifyWnd bounds clamped to trayRect
    RECT flyoutUnionRect{};        // bounding union of active flyoutRects (monitor-clamped)
    std::vector<RECT> flyoutRects; // screen coordinates clamped to monitor.rect
    bool hasActiveFlyout = false;
    bool hasWin32PopupMenu = false;
};

namespace shell_taskbar_detail {

inline bool intersect_rect_nonempty(const RECT& a, const RECT& b, RECT& out) {
    out.left = std::max(a.left, b.left);
    out.top = std::max(a.top, b.top);
    out.right = std::min(a.right, b.right);
    out.bottom = std::min(a.bottom, b.bottom);
    return out.right > out.left && out.bottom > out.top;
}

inline RECT get_extended_or_window_rect(HWND hwnd) {
    RECT rc{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)))) {
        GetWindowRect(hwnd, &rc);
    }
    return rc;
}

inline bool is_window_uncloaked_visible(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd)) {
        return false;
    }
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }
    return true;
}

inline std::string get_process_basename_lower_cached(HWND hwnd) {
    struct ProcCacheEntry {
        std::string lowerName;
        std::chrono::steady_clock::time_point fetchedAt{};
    };
    thread_local std::unordered_map<DWORD, ProcCacheEntry> cache;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) return {};

    const auto now = std::chrono::steady_clock::now();
    auto it = cache.find(pid);
    if (it != cache.end() && (now - it->second.fetchedAt) < std::chrono::seconds(10)) {
        return it->second.lowerName;
    }

    if (cache.size() > 128) {
        cache.clear();
    }
    std::string lower = ascii_lower_copy(get_process_basename(hwnd));
    cache[pid] = { lower, now };
    return lower;
}

inline std::string get_window_title_utf8(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return {};
    int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return {};
    std::wstring buf(static_cast<size_t>(len) + 1, L'\0');
    int copied = GetWindowTextW(hwnd, buf.data(), len + 1);
    if (copied <= 0) return {};
    buf.resize(static_cast<size_t>(copied));
    return wide_to_utf8(buf);
}

inline std::string normalize_match_text_lower(const std::string& utf8) {
    if (utf8.empty()) return {};
    std::string out = ascii_lower_copy(utf8);
    // Trim surrounding ASCII whitespace
    size_t b = 0;
    while (b < out.size() && (out[b] == ' ' || out[b] == '\t' || out[b] == '\r' || out[b] == '\n')) ++b;
    size_t e = out.size();
    while (e > b && (out[e - 1] == ' ' || out[e - 1] == '\t' || out[e - 1] == '\r' || out[e - 1] == '\n')) --e;
    return out.substr(b, e - b);
}

struct TaskbarItemsCacheState {
    struct CachedRawItem {
        std::string kind;
        std::string app_id;
        std::string name;
        std::string raw_name;
        RECT rect{};
        bool rawRunningHint = false;
    };
    std::mutex mtx;
    std::vector<CachedRawItem> cachedRaw;
    std::chrono::steady_clock::time_point cachedAt{};
    RECT cachedTrayRc{};
};

inline void dedupe_taskbar_raw_items(std::vector<TaskbarItemsCacheState::CachedRawItem>& items) {
    if (items.size() < 2u) return;
    std::vector<TaskbarItemsCacheState::CachedRawItem> out;
    out.reserve(items.size());
    std::unordered_map<std::string, size_t> appIndexById;
    for (auto& it : items) {
        if (it.kind != "app" || it.app_id.empty()) {
            out.push_back(std::move(it));
            continue;
        }
        const std::string key = ascii_lower_copy(it.app_id);
        auto found = appIndexById.find(key);
        if (found == appIndexById.end()) {
            appIndexById[key] = out.size();
            out.push_back(std::move(it));
        } else {
            auto& dst = out[found->second];
            if (it.rect.left < dst.rect.left) {
                dst.rect = it.rect;
            }
            dst.rawRunningHint = dst.rawRunningHint || it.rawRunningHint;
            if (dst.name.empty() && !it.name.empty()) {
                dst.name = std::move(it.name);
            }
            if (dst.raw_name.empty() && !it.raw_name.empty()) {
                dst.raw_name = std::move(it.raw_name);
            }
        }
    }
    items = std::move(out);
}

inline void assign_unmatched_windows_by_running_taskbar_name(
    std::vector<ShellTaskbarNavItem>& items,
    const std::vector<bool>& rawRunningHints,
    const std::vector<WindowSource>& wins,
    std::unordered_set<std::string>& matchedWinIds
) {
    auto ends_with_sep_name = [](const std::string& titleLower, const std::string& nameLower) -> bool {
        static const char* kSeps[] = { " - ", " \xE2\x80\x94 ", " \xE2\x80\x93 ", " | " };
        for (const char* sep : kSeps) {
            const std::string suffix = std::string(sep) + nameLower;
            if (titleLower.size() > suffix.size() &&
                titleLower.compare(titleLower.size() - suffix.size(), suffix.size(), suffix) == 0) {
                return true;
            }
        }
        return false;
    };

    for (const auto& w : wins) {
        if (w.id.empty() || matchedWinIds.count(w.id)) continue;
        const std::string titleLower = normalize_match_text_lower(w.title);
        if (titleLower.empty()) continue;

        size_t matchCount = 0;
        size_t bestIdx = 0;
        for (size_t i = 0; i < items.size(); ++i) {
            const auto& it = items[i];
            if (it.kind != "app" || !it.window_ids.empty()) continue;
            if (i >= rawRunningHints.size() || !rawRunningHints[i]) continue;

            const std::string nameLower = normalize_match_text_lower(it.name);
            const std::string rawLower = normalize_match_text_lower(it.raw_name);
            bool nameMatch = false;
            if (nameLower.size() >= 2u) {
                if (titleLower == nameLower || ends_with_sep_name(titleLower, nameLower)) {
                    nameMatch = true;
                }
            }
            bool rawMatch = false;
            if (!rawLower.empty()) {
                const std::string titlePrefix = titleLower + " - ";
                if (rawLower == titleLower || rawLower.rfind(titlePrefix, 0) == 0) {
                    rawMatch = true;
                }
            }
            if (nameMatch || rawMatch) {
                bestIdx = i;
                ++matchCount;
                if (matchCount > 1u) break;
            }
        }
        if (matchCount == 1u) {
            items[bestIdx].window_ids.push_back(w.id);
            matchedWinIds.insert(w.id);
        }
    }
}

inline bool bytes_contain_utf16le_ci(
    const std::vector<uint8_t>& blob,
    const std::wstring& needleLower
) {
    if (needleLower.size() < 4 || blob.size() < needleLower.size() * 2u) {
        return false;
    }
    const size_t nChars = needleLower.size();
    for (size_t align = 0; align <= 1; ++align) {
        if (blob.size() < align + nChars * 2u) continue;
        const size_t totalChars = (blob.size() - align) / 2u;
        std::wstring hay;
        hay.resize(totalChars);
        for (size_t i = 0; i < totalChars; ++i) {
            const size_t off = align + i * 2u;
            wchar_t ch = static_cast<wchar_t>(
                static_cast<uint16_t>(blob[off]) |
                (static_cast<uint16_t>(blob[off + 1u]) << 8u)
            );
            hay[i] = static_cast<wchar_t>(std::towlower(ch));
        }
        if (hay.find(needleLower) != std::wstring::npos) {
            return true;
        }
    }
    return false;
}

inline std::atomic<bool>& taskbar_pinned_cache_dirty() {
    static std::atomic<bool> dirty{ false };
    return dirty;
}

inline void invalidate_taskbar_pinned_cache() {
    taskbar_pinned_cache_dirty().store(true, std::memory_order_release);
}

inline bool is_taskbar_appid_pinned_cached(
    const std::string& appId,
    const std::string& cleanName,
    bool isRunning
) {
    if (!isRunning) return true;
    struct PinnedCache {
        std::mutex mtx;
        std::chrono::steady_clock::time_point refreshedAt{};
        std::vector<uint8_t> favoritesBlob;
        std::unordered_map<std::string, bool> verdicts;
    };
    static PinnedCache s_cache;
    const auto now = std::chrono::steady_clock::now();
    const std::string key = appId + "|" + cleanName;
    std::vector<uint8_t> blobCopy;
    {
        std::lock_guard<std::mutex> lk(s_cache.mtx);
        const bool forced = taskbar_pinned_cache_dirty().exchange(false, std::memory_order_acq_rel);
        const bool stale = forced ||
                           (s_cache.refreshedAt.time_since_epoch().count() == 0) ||
                           ((now - s_cache.refreshedAt) >= std::chrono::milliseconds(2000));
        if (!stale) {
            auto it = s_cache.verdicts.find(key);
            if (it != s_cache.verdicts.end()) {
                return it->second;
            }
            blobCopy = s_cache.favoritesBlob;
        } else {
            s_cache.verdicts.clear();
            s_cache.favoritesBlob.clear();
            HKEY hk = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER,
                              L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Taskband",
                              0, KEY_READ, &hk) == ERROR_SUCCESS && hk) {
                DWORD type = 0;
                DWORD cb = 0;
                if (RegQueryValueExW(hk, L"Favorites", nullptr, &type, nullptr, &cb) == ERROR_SUCCESS &&
                    type == REG_BINARY && cb > 0 && cb <= 262144) {
                    s_cache.favoritesBlob.resize(cb);
                    if (RegQueryValueExW(hk, L"Favorites", nullptr, &type,
                                         s_cache.favoritesBlob.data(), &cb) != ERROR_SUCCESS) {
                        s_cache.favoritesBlob.clear();
                    }
                }
                RegCloseKey(hk);
            }
            s_cache.refreshedAt = now;
            blobCopy = s_cache.favoritesBlob;
        }
    }

    const std::wstring appIdW = utf8_to_wide(appId);
    const std::wstring cleanNameW = utf8_to_wide(cleanName);
    bool pinned = false;
    std::wstring dummyStem;
    if (!window_tools_detail::find_pinned_taskbar_lnk_for_app_w(appIdW, cleanNameW, dummyStem).empty()) {
        pinned = true;
    } else if (!appIdW.empty() && !blobCopy.empty()) {
        std::wstring appIdLower = window_tools_detail::to_lower_wide(appIdW);
        if (bytes_contain_utf16le_ci(blobCopy, appIdLower)) {
            pinned = true;
        }
    }
    {
        std::lock_guard<std::mutex> lk(s_cache.mtx);
        if (s_cache.verdicts.size() > 128) s_cache.verdicts.clear();
        s_cache.verdicts[key] = pinned;
    }
    return pinned;
}

inline TaskbarItemsCacheState& taskbar_items_cache() {
    static TaskbarItemsCacheState state;
    return state;
}

inline bool is_start_or_search_shell_process(const std::string& lowerProc) {
    return lowerProc == "startmenuexperiencehost.exe" ||
           lowerProc == "searchhost.exe" ||
           lowerProc == "searchapp.exe";
}

inline bool is_allowed_shell_core_process(const std::string& lowerProc) {
    return is_start_or_search_shell_process(lowerProc) ||
           lowerProc == "shellexperiencehost.exe" ||
           lowerProc == "shellhost.exe" ||
           lowerProc == "widgets.exe";
}

inline bool is_ime_or_input_host_process(const std::string& lowerProc) {
    return lowerProc == "textinputhost.exe" ||
           lowerProc == "ctfmon.exe" ||
           lowerProc == "chsime.exe" ||
           lowerProc == "chtime.exe" ||
           lowerProc == "imjpuex.exe" ||
           lowerProc == "imjpmig.exe" ||
           lowerProc.rfind("googleimeja", 0) == 0 ||
           lowerProc.rfind("atok", 0) == 0;
}

inline bool is_allowed_shell_popup_process(const std::string& lowerProc) {
    return !is_ime_or_input_host_process(lowerProc) &&
           (lowerProc == "explorer.exe" || is_allowed_shell_core_process(lowerProc));
}

inline bool is_allowed_shell_flyout_window_process(const wchar_t* clsName, const std::string& lowerProc) {
    if (is_ime_or_input_host_process(lowerProc)) {
        return false;
    }
    if (clsName &&
        (wcscmp(clsName, L"Windows.UI.Core.CoreWindow") == 0 ||
         wcscmp(clsName, L"ApplicationFrameWindow") == 0)) {
        return is_allowed_shell_core_process(lowerProc);
    }
    if (clsName && wcscmp(clsName, L"Xaml_WindowedPopupClass") == 0) {
        return is_allowed_shell_popup_process(lowerProc);
    }
    return true;
}

inline bool is_win32_menu_near_taskbar(
    const RECT& menuRc,
    const RECT& trayRc,
    const std::string& lowerProc,
    LONG marginPx = 220
) {
    if (lowerProc == "explorer.exe" || is_allowed_shell_core_process(lowerProc)) {
        return true;
    }
    if (trayRc.right <= trayRc.left || trayRc.bottom <= trayRc.top) {
        return false;
    }
    const RECT expandedTray{
        trayRc.left - marginPx,
        trayRc.top - marginPx,
        trayRc.right + marginPx,
        trayRc.bottom + marginPx
    };
    RECT inter{};
    return intersect_rect_nonempty(menuRc, expandedTray, inter);
}

inline bool is_taskbar_aligned_left() {
    DWORD val = 1;
    DWORD cb = sizeof(val);
    if (RegGetValueW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
            L"TaskbarAl",
            RRF_RT_REG_DWORD,
            nullptr,
            &val,
            &cb) == ERROR_SUCCESS) {
        return val == 0;
    }
    return false;
}

inline bool is_interactive_flyout_control(CONTROLTYPEID ct) {
    switch (ct) {
        case UIA_ButtonControlTypeId:
        case UIA_SplitButtonControlTypeId:
        case UIA_MenuItemControlTypeId:
        case UIA_ListItemControlTypeId:
        case UIA_DataItemControlTypeId:
        case UIA_TreeItemControlTypeId:
        case UIA_TabItemControlTypeId:
        case UIA_EditControlTypeId:
        case UIA_SliderControlTypeId:
        case UIA_CheckBoxControlTypeId:
        case UIA_RadioButtonControlTypeId:
        case UIA_ComboBoxControlTypeId:
        case UIA_HyperlinkControlTypeId:
        case UIA_CalendarControlTypeId:
            return true;
        default:
            return false;
    }
}

inline bool is_atomic_leaf_flyout_control(CONTROLTYPEID ct) {
    if (is_interactive_flyout_control(ct)) return true;
    switch (ct) {
        case UIA_TextControlTypeId:
        case UIA_ImageControlTypeId:
        case UIA_ProgressBarControlTypeId:
        case UIA_SpinnerControlTypeId:
        case UIA_HeaderItemControlTypeId:
        case UIA_ScrollBarControlTypeId:
        case UIA_SeparatorControlTypeId:
        case UIA_ToolTipControlTypeId:
            return true;
        default:
            return false;
    }
}

inline bool is_concrete_flyout_content_control(CONTROLTYPEID ct) {
    switch (ct) {
        case UIA_ButtonControlTypeId:
        case UIA_CalendarControlTypeId:
        case UIA_CheckBoxControlTypeId:
        case UIA_ComboBoxControlTypeId:
        case UIA_EditControlTypeId:
        case UIA_HyperlinkControlTypeId:
        case UIA_ImageControlTypeId:
        case UIA_ListItemControlTypeId:
        case UIA_MenuItemControlTypeId:
        case UIA_ProgressBarControlTypeId:
        case UIA_RadioButtonControlTypeId:
        case UIA_SliderControlTypeId:
        case UIA_SpinnerControlTypeId:
        case UIA_TabItemControlTypeId:
        case UIA_TextControlTypeId:
        case UIA_ToolBarControlTypeId:
        case UIA_TreeItemControlTypeId:
        case UIA_DataItemControlTypeId:
        case UIA_DocumentControlTypeId:
        case UIA_SplitButtonControlTypeId:
        case UIA_HeaderItemControlTypeId:
            return true;
        default:
            return false;
    }
}

inline bool finalize_tight_flyout_bounds(
    const std::vector<RECT>& contentRects,
    const std::vector<RECT>& candidateCards,
    const RECT& hwndClipped,
    const RECT& monRect,
    const RECT& trayRect,
    int dpiPercent,
    RECT& outBounds
) {
    if (contentRects.empty()) return false;
    RECT contentUnion = contentRects[0];
    for (size_t i = 1; i < contentRects.size(); ++i) {
        contentUnion.left = std::min(contentUnion.left, contentRects[i].left);
        contentUnion.top = std::min(contentUnion.top, contentRects[i].top);
        contentUnion.right = std::max(contentUnion.right, contentRects[i].right);
        contentUnion.bottom = std::max(contentUnion.bottom, contentRects[i].bottom);
    }

    const int dpi = std::max(100, dpiPercent);
    const LONG shellGap = (12L * dpi) / 100L; // Win11 floating flyout screen/taskbar gap (~15px @ 125%)

    RECT effectiveClip = hwndClipped;
    // Only inset an edge by shellGap when the HWND touches that screen/taskbar edge AND content is safely inset
    if (hwndClipped.bottom >= trayRect.top - 2 && (trayRect.top - contentUnion.bottom) >= (shellGap + 2)) {
        effectiveClip.bottom = std::min(effectiveClip.bottom, trayRect.top - shellGap);
    }
    if (hwndClipped.right >= monRect.right - 2 && (monRect.right - contentUnion.right) >= (shellGap + 2)) {
        effectiveClip.right = std::min(effectiveClip.right, monRect.right - shellGap);
        if ((hwndClipped.right - hwndClipped.left) <= (520L * dpi) / 100L &&
            (contentUnion.left - hwndClipped.left) >= (shellGap + 2)) {
            effectiveClip.left = std::max(effectiveClip.left, hwndClipped.left + shellGap);
        }
    }
    if (hwndClipped.left <= monRect.left + 2 && (contentUnion.left - monRect.left) >= (shellGap + 2)) {
        effectiveClip.left = std::max(effectiveClip.left, monRect.left + shellGap);
    }

    const LONG maxPadTop = (26L * dpi) / 100L;
    const LONG maxPadBottom = (24L * dpi) / 100L;
    const LONG maxPadSide = (36L * dpi) / 100L;

    auto isQualifyingTightCard = [&](const RECT& cardRc, const RECT& innerUnion) -> bool {
        if (cardRc.left < effectiveClip.left - 2 || cardRc.right > effectiveClip.right + 2 ||
            cardRc.bottom > effectiveClip.bottom + 2 || cardRc.top < effectiveClip.top - 2) {
            return false;
        }
        if (cardRc.left > innerUnion.left + 2 || cardRc.top > innerUnion.top + 2 ||
            cardRc.right < innerUnion.right - 2 || cardRc.bottom < innerUnion.bottom - 2) {
            return false;
        }
        const LONG innerH = innerUnion.bottom - innerUnion.top;
        const LONG minPad = (innerH < (180L * dpi) / 100L) ? 2L : (4L * dpi) / 100L;
        if ((innerUnion.top - cardRc.top) < minPad || (cardRc.bottom - innerUnion.bottom) < minPad) {
            return false;
        }
        if ((innerUnion.top - cardRc.top) > maxPadTop ||
            (cardRc.bottom - innerUnion.bottom) > maxPadBottom ||
            (innerUnion.left - cardRc.left) > maxPadSide ||
            (cardRc.right - innerUnion.right) > maxPadSide) {
            return false;
        }
        return true;
    };

    auto rectArea = [](const RECT& r) -> int64_t {
        return static_cast<int64_t>(std::max<LONG>(0, r.right - r.left)) *
               static_cast<int64_t>(std::max<LONG>(0, r.bottom - r.top));
    };

    // 1. Single-card selection: pick the minimum-area qualifying card enclosing all controls
    bool foundSingle = false;
    RECT merged{};
    int64_t bestSingleArea = 0;
    for (const auto& cardRc : candidateCards) {
        if (!isQualifyingTightCard(cardRc, contentUnion)) continue;
        const int64_t area = rectArea(cardRc);
        if (!foundSingle || area < bestSingleArea) {
            foundSingle = true;
            bestSingleArea = area;
            merged = cardRc;
        }
    }

    // 2. Multi-card / Border-without-UIA-peer fallback
    if (!foundSingle) {
        const LONG minMultiCardW = (140L * dpi) / 100L;
        const LONG minMultiCardH = (40L * dpi) / 100L;
        struct QualifyingCard {
            RECT rc{};
            int64_t area = 0;
        };
        std::vector<QualifyingCard> validCards;
        for (const auto& cardRc : candidateCards) {
            if ((cardRc.right - cardRc.left) < minMultiCardW ||
                (cardRc.bottom - cardRc.top) < minMultiCardH) {
                continue;
            }
            bool hasInner = false;
            RECT subUnion{};
            for (const auto& ctrlRc : contentRects) {
                if (ctrlRc.left >= cardRc.left - 2 && ctrlRc.top >= cardRc.top - 2 &&
                    ctrlRc.right <= cardRc.right + 2 && ctrlRc.bottom <= cardRc.bottom + 2) {
                    if (!hasInner) {
                        subUnion = ctrlRc;
                        hasInner = true;
                    } else {
                        subUnion.left = std::min(subUnion.left, ctrlRc.left);
                        subUnion.top = std::min(subUnion.top, ctrlRc.top);
                        subUnion.right = std::max(subUnion.right, ctrlRc.right);
                        subUnion.bottom = std::max(subUnion.bottom, ctrlRc.bottom);
                    }
                }
            }
            if (hasInner && isQualifyingTightCard(cardRc, subUnion)) {
                validCards.push_back({ cardRc, rectArea(cardRc) });
            }
        }

        const LONG padX = (12L * dpi) / 100L;
        const LONG padTop = (15L * dpi) / 100L;
        const LONG padBottom = (13L * dpi) / 100L;
        bool haveMerged = false;
        for (const auto& ctrlRc : contentRects) {
            bool matchedCard = false;
            RECT chosen{};
            int64_t chosenArea = 0;
            for (const auto& vc : validCards) {
                if (ctrlRc.left >= vc.rc.left - 2 && ctrlRc.top >= vc.rc.top - 2 &&
                    ctrlRc.right <= vc.rc.right + 2 && ctrlRc.bottom <= vc.rc.bottom + 2) {
                    if (!matchedCard || vc.area < chosenArea) {
                        matchedCard = true;
                        chosen = vc.rc;
                        chosenArea = vc.area;
                    }
                }
            }
            RECT contrib{};
            if (matchedCard) {
                contrib = chosen;
            } else {
                RECT padded{
                    ctrlRc.left - padX,
                    ctrlRc.top - padTop,
                    ctrlRc.right + padX,
                    ctrlRc.bottom + padBottom
                };
                if (!intersect_rect_nonempty(padded, effectiveClip, contrib)) {
                    contrib = ctrlRc;
                }
            }
            if (!haveMerged) {
                merged = contrib;
                haveMerged = true;
            } else {
                merged.left = std::min(merged.left, contrib.left);
                merged.top = std::min(merged.top, contrib.top);
                merged.right = std::max(merged.right, contrib.right);
                merged.bottom = std::max(merged.bottom, contrib.bottom);
            }
        }

        // Compact ~360dp sidebar card snap (e.g. main Quick Settings where tiles sit ~20dp inside the card)
        if ((effectiveClip.right - effectiveClip.left) <= (380L * dpi) / 100L) {
            merged.left = effectiveClip.left;
            merged.right = effectiveClip.right;
            if ((effectiveClip.bottom - contentUnion.bottom) <= (28L * dpi) / 100L) {
                merged.bottom = effectiveClip.bottom;
            }
        }
    }

    return intersect_rect_nonempty(merged, monRect, outBounds);
}

inline RECT compute_side_flyout_fallback_rect(
    const RECT& clippedHwnd,
    const MonitorSource& shellMon,
    const RECT& trayRect
) {
    const int dpi = std::max(100, shellMon.dpi_percent);
    const LONG bottom = std::max<LONG>(clippedHwnd.top + 160, std::min<LONG>(clippedHwnd.bottom, trayRect.top));
    const LONG cardH = std::min<LONG>(bottom - clippedHwnd.top, (540L * dpi) / 100L);
    return RECT{ clippedHwnd.left, bottom - cardH, clippedHwnd.right, bottom };
}

enum class UiaFlyoutProbeResult {
    TightFlyout,
    RejectNonFlyout,
    Unresolved
};

inline RECT compute_start_menu_fallback_rect_for_bounds(const RECT& monRect, const RECT& trayRect, int dpiPercent) {
    const int dpi = std::max(100, dpiPercent);
    const LONG monW = std::max<LONG>(1, monRect.right - monRect.left);
    const LONG maxH = std::max<LONG>(160, trayRect.top - monRect.top);
    const LONG cardW = std::min<LONG>(monW, (780L * dpi) / 100L);
    const LONG cardH = std::min<LONG>(maxH, (840L * dpi) / 100L);
    const LONG bottom = std::max<LONG>(monRect.top + cardH, trayRect.top);
    const LONG top = std::max<LONG>(monRect.top, bottom - cardH);
    LONG left = monRect.left;
    if (is_taskbar_aligned_left()) {
        left = monRect.left + (12L * dpi) / 100L;
    } else {
        left = monRect.left + (monW - cardW) / 2;
    }
    const LONG right = std::min<LONG>(monRect.right, left + cardW);
    left = std::max<LONG>(monRect.left, right - cardW);
    return RECT{ left, top, right, bottom };
}

inline bool resolve_start_or_search_full_card_bounds(
    const std::vector<RECT>& contentRects,
    const std::vector<RECT>& candidateCards,
    const RECT& hwndClipped,
    const RECT& monRect,
    const RECT& trayRect,
    int dpiPercent,
    bool haveTightCandidate,
    RECT& outBounds
) {
    const int dpi = std::max(100, dpiPercent);
    const LONG shellGap = (12L * dpi) / 100L;
    const LONG monW = std::max<LONG>(1, monRect.right - monRect.left);
    const LONG workAreaH = std::max<LONG>(240, trayRect.top - monRect.top);
    const LONG minFullCardH = std::min<LONG>((520L * dpi) / 100L, std::max<LONG>(220L, (workAreaH * 65) / 100));
    const LONG minFullCardW = std::min<LONG>((480L * dpi) / 100L, std::max<LONG>(240L, (monW * 45) / 100));

    if (haveTightCandidate &&
        (outBounds.bottom - outBounds.top) >= minFullCardH &&
        (outBounds.right - outBounds.left) >= minFullCardW) {
        return true;
    }

    bool hasContentUnion = !contentRects.empty();
    RECT contentUnion{};
    if (hasContentUnion) {
        contentUnion = contentRects[0];
        for (size_t i = 1; i < contentRects.size(); ++i) {
            contentUnion.left = std::min(contentUnion.left, contentRects[i].left);
            contentUnion.top = std::min(contentUnion.top, contentRects[i].top);
            contentUnion.right = std::max(contentUnion.right, contentRects[i].right);
            contentUnion.bottom = std::max(contentUnion.bottom, contentRects[i].bottom);
        }
    }

    RECT effectiveClip = hwndClipped;
    if (hwndClipped.bottom >= trayRect.top - 2 && (trayRect.top - hwndClipped.top) > (minFullCardH + shellGap)) {
        effectiveClip.bottom = std::min(effectiveClip.bottom, trayRect.top - shellGap);
    }

    const LONG maxPadSide = (36L * dpi) / 100L;
    const LONG maxPadTop = (32L * dpi) / 100L;
    bool foundCard = false;
    RECT bestCard{};
    int64_t bestArea = 0;

    for (const auto& cardRc : candidateCards) {
        const LONG cw = cardRc.right - cardRc.left;
        const LONG ch = cardRc.bottom - cardRc.top;
        if (cw < minFullCardW || ch < minFullCardH) continue;
        if (cardRc.left < effectiveClip.left - 4 || cardRc.right > effectiveClip.right + 4 ||
            cardRc.top < effectiveClip.top - 4 || cardRc.bottom > effectiveClip.bottom + 4) {
            continue;
        }
        if (hasContentUnion) {
            // Do NOT enforce maxPadBottom: SearchHost uses WebView2 for the lower ~90% while typing.
            if (cardRc.left > contentUnion.left + 2 || (contentUnion.left - cardRc.left) > maxPadSide ||
                cardRc.right < contentUnion.right - 2 || (cardRc.right - contentUnion.right) > maxPadSide ||
                cardRc.top > contentUnion.top + 2 || (contentUnion.top - cardRc.top) > maxPadTop) {
                continue;
            }
        }
        const int64_t area = static_cast<int64_t>(cw) * static_cast<int64_t>(ch);
        if (!foundCard || area < bestArea) {
            foundCard = true;
            bestArea = area;
            bestCard = cardRc;
        }
    }

    if (foundCard) {
        return intersect_rect_nonempty(bestCard, monRect, outBounds);
    }

    const RECT fbSpan = compute_start_menu_fallback_rect_for_bounds(monRect, trayRect, dpiPercent);
    LONG left = fbSpan.left;
    LONG right = fbSpan.right;
    if (haveTightCandidate && (outBounds.right - outBounds.left) >= minFullCardW) {
        left = std::max<LONG>(monRect.left, outBounds.left);
        right = std::min<LONG>(monRect.right, outBounds.right);
    }
    const LONG bottom = std::min<LONG>(monRect.bottom, std::max<LONG>(trayRect.top - shellGap, monRect.top + minFullCardH));
    LONG top = hasContentUnion
        ? std::max<LONG>(monRect.top, contentUnion.top - (20L * dpi) / 100L)
        : std::max<LONG>(monRect.top, bottom - std::min<LONG>(std::max<LONG>(minFullCardH, workAreaH - shellGap), (760L * dpi) / 100L));
    if ((bottom - top) < minFullCardH) {
        top = std::max<LONG>(monRect.top, bottom - minFullCardH);
    }
    RECT synth{ left, top, right, bottom };
    return intersect_rect_nonempty(synth, monRect, outBounds);
}

inline UiaFlyoutProbeResult classify_uia_flyout_probe(
    bool isTooltipWindowOrControl,
    bool isTransientIslandOrPopup,
    int interactiveControlCount,
    const std::vector<RECT>& contentRects,
    const std::vector<RECT>& candidateCards,
    const RECT& hwndClipped,
    const RECT& monRect,
    const RECT& trayRect,
    int dpiPercent,
    RECT& outBounds,
    bool isStartOrSearchCard = false
) {
    if (isTooltipWindowOrControl && interactiveControlCount == 0 && !isStartOrSearchCard) {
        return UiaFlyoutProbeResult::RejectNonFlyout;
    }
    const int dpi = std::max(100, dpiPercent);
    if (isTransientIslandOrPopup && interactiveControlCount == 0 && !isStartOrSearchCard) {
        if (contentRects.empty()) {
            return UiaFlyoutProbeResult::RejectNonFlyout;
        }
        RECT u = contentRects[0];
        for (size_t i = 1; i < contentRects.size(); ++i) {
            u.left = std::min(u.left, contentRects[i].left);
            u.top = std::min(u.top, contentRects[i].top);
            u.right = std::max(u.right, contentRects[i].right);
            u.bottom = std::max(u.bottom, contentRects[i].bottom);
        }
        if ((u.bottom - u.top) < (96L * dpi) / 100L ||
            (u.right - u.left) < (120L * dpi) / 100L) {
            return UiaFlyoutProbeResult::RejectNonFlyout;
        }
    }
    const bool haveTight = finalize_tight_flyout_bounds(
        contentRects, candidateCards, hwndClipped, monRect, trayRect, dpiPercent, outBounds);
    if (isStartOrSearchCard) {
        if (resolve_start_or_search_full_card_bounds(
                contentRects, candidateCards, hwndClipped, monRect, trayRect, dpiPercent, haveTight, outBounds)) {
            return UiaFlyoutProbeResult::TightFlyout;
        }
    }
    if (haveTight) {
        return UiaFlyoutProbeResult::TightFlyout;
    }
    return UiaFlyoutProbeResult::Unresolved;
}

struct SharedUiaBoundsCache {
    struct Entry {
        RECT hwndClipped{};
        RECT bounds{};
        UiaFlyoutProbeResult result = UiaFlyoutProbeResult::Unresolved;
        std::chrono::steady_clock::time_point queriedAt{};
    };
    std::mutex mtx;
    std::unordered_map<HWND, Entry> entries;
};

inline SharedUiaBoundsCache& shared_uia_bounds_cache() {
    static SharedUiaBoundsCache cache;
    return cache;
}

inline void invalidate_shell_uia_bounds_cache() {
    auto& cache = shared_uia_bounds_cache();
    std::lock_guard<std::mutex> lock(cache.mtx);
    cache.entries.clear();
}

inline UiaFlyoutProbeResult query_tight_uia_child_bounds(
    HWND hwnd,
    const RECT& hwndClipped,
    const MonitorSource& shellMon,
    const RECT& trayRect,
    bool isTransientIslandOrPopup,
    bool isStartOrSearchCard,
    RECT& outBounds
) {
    thread_local bool uiaInitAttempted = false;
    thread_local winrt::com_ptr<IUIAutomation> uia;

    const auto now = std::chrono::steady_clock::now();
    {
        auto& cache = shared_uia_bounds_cache();
        std::lock_guard<std::mutex> lock(cache.mtx);
        auto cit = cache.entries.find(hwnd);
        if (cit != cache.entries.end() && EqualRect(&cit->second.hwndClipped, &hwndClipped)) {
            const auto ttl = (cit->second.result == UiaFlyoutProbeResult::RejectNonFlyout)
                ? std::chrono::milliseconds(250)
                : std::chrono::milliseconds(450);
            if ((now - cit->second.queriedAt) < ttl) {
                outBounds = cit->second.bounds;
                return cit->second.result;
            }
        }
    }

    if (!uiaInitAttempted) {
        uiaInitAttempted = true;
        HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        (void)hrCo;
        winrt::com_ptr<IUIAutomation> created;
        if (SUCCEEDED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                       __uuidof(IUIAutomation), created.put_void()))) {
            uia = std::move(created);
        }
    }

    std::vector<RECT> contentRects;
    std::vector<RECT> candidateCards;
    int interactiveControlCount = 0;
    bool isTooltipWindowOrControl = false;

    auto isTooltipClassNameBstr = [](BSTR b) -> bool {
        if (!b) return false;
        return wcscmp(b, L"ToolTip") == 0 || wcscmp(b, L"ToolTipPopup") == 0;
    };

    if (uia) {
        winrt::com_ptr<IUIAutomationElement> root;
        winrt::com_ptr<IUIAutomationTreeWalker> walker;
        if (SUCCEEDED(uia->ElementFromHandle(hwnd, root.put())) && root) {
            CONTROLTYPEID rootCt = 0;
            if (SUCCEEDED(root->get_CurrentControlType(&rootCt)) && rootCt == UIA_ToolTipControlTypeId) {
                isTooltipWindowOrControl = true;
            }
            BSTR rootCls = nullptr;
            if (SUCCEEDED(root->get_CurrentClassName(&rootCls)) && rootCls) {
                if (isTooltipClassNameBstr(rootCls)) {
                    isTooltipWindowOrControl = true;
                }
                SysFreeString(rootCls);
            }
            if (FAILED(uia->get_RawViewWalker(walker.put())) || !walker) {
                walker = nullptr;
                uia->get_ControlViewWalker(walker.put());
            }
        }
        if (root && walker) {
            const LONG workAreaH = std::max<LONG>(200, trayRect.top - shellMon.rect.top);
            const LONG maxCardW = (shellMon.width * 85) / 100;
            const LONG maxCardH = (workAreaH * 82) / 100;
            int visited = 0;

            auto walk = [&](auto& self, IUIAutomationElement* el, int depth) -> void {
                if (!el || depth > 9 || visited++ > 480) return;

                BOOL offscreen = FALSE;
                if (SUCCEEDED(el->get_CurrentIsOffscreen(&offscreen)) && offscreen != FALSE) {
                    return;
                }

                CONTROLTYPEID ct = 0;
                el->get_CurrentControlType(&ct);
                if (ct == UIA_ToolTipControlTypeId) {
                    isTooltipWindowOrControl = true;
                } else {
                    BSTR clsBstr = nullptr;
                    if (SUCCEEDED(el->get_CurrentClassName(&clsBstr)) && clsBstr) {
                        if (isTooltipClassNameBstr(clsBstr)) {
                            isTooltipWindowOrControl = true;
                        }
                        SysFreeString(clsBstr);
                    }
                }

                RECT rc{};
                if (SUCCEEDED(el->get_CurrentBoundingRectangle(&rc))) {
                    RECT clipped{};
                    if (intersect_rect_nonempty(rc, hwndClipped, clipped)) {
                        const LONG cw = clipped.right - clipped.left;
                        const LONG ch = clipped.bottom - clipped.top;
                        if (is_interactive_flyout_control(ct) &&
                            cw >= 8 && ch >= 8 && cw < maxCardW && ch < maxCardH) {
                            ++interactiveControlCount;
                        }
                        if (is_concrete_flyout_content_control(ct) &&
                            cw >= 8 && ch >= 8 && cw < maxCardW && ch < maxCardH) {
                            contentRects.push_back(clipped);
                        } else if (ct != UIA_ScrollBarControlTypeId &&
                                   ct != UIA_SeparatorControlTypeId &&
                                   ct != UIA_ToolTipControlTypeId &&
                                   cw >= 100 && ch >= 40 && cw < maxCardW && ch < maxCardH) {
                            candidateCards.push_back(clipped);
                        }
                    }
                }

                if (depth >= 9 || is_atomic_leaf_flyout_control(ct)) {
                    return;
                }

                winrt::com_ptr<IUIAutomationElement> child;
                if (SUCCEEDED(walker->GetFirstChildElement(el, child.put()))) {
                    int siblingCount = 0;
                    while (child && siblingCount++ < 48) {
                        self(self, child.get(), depth + 1);
                        winrt::com_ptr<IUIAutomationElement> nextChild;
                        if (FAILED(walker->GetNextSiblingElement(child.get(), nextChild.put()))) break;
                        child = std::move(nextChild);
                    }
                }
            };

            winrt::com_ptr<IUIAutomationElement> firstChild;
            if (SUCCEEDED(walker->GetFirstChildElement(root.get(), firstChild.put()))) {
                int topCount = 0;
                while (firstChild && topCount++ < 48) {
                    walk(walk, firstChild.get(), 1);
                    winrt::com_ptr<IUIAutomationElement> nextTop;
                    if (FAILED(walker->GetNextSiblingElement(firstChild.get(), nextTop.put()))) break;
                    firstChild = std::move(nextTop);
                }
            }
        }
    }

    const UiaFlyoutProbeResult result = classify_uia_flyout_probe(
        isTooltipWindowOrControl,
        isTransientIslandOrPopup,
        interactiveControlCount,
        contentRects,
        candidateCards,
        hwndClipped,
        shellMon.rect,
        trayRect,
        shellMon.dpi_percent,
        outBounds,
        isStartOrSearchCard);

    if (result == UiaFlyoutProbeResult::TightFlyout ||
        result == UiaFlyoutProbeResult::RejectNonFlyout) {
        auto& cache = shared_uia_bounds_cache();
        std::lock_guard<std::mutex> lock(cache.mtx);
        if (cache.entries.size() > 32) {
            cache.entries.clear();
        }
        cache.entries[hwnd] = { hwndClipped, outBounds, result, now };
    }
    return result;
}

inline RECT compute_start_menu_fallback_rect(const MonitorSource& shellMon, const RECT& trayRect) {
    return compute_start_menu_fallback_rect_for_bounds(shellMon.rect, trayRect, shellMon.dpi_percent);
}

inline int64_t steady_now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()
    ).count();
}

inline std::atomic<int64_t>& flyout_dismiss_suppress_until_ms() {
    static std::atomic<int64_t> untilMs{ 0 };
    return untilMs;
}

inline void arm_shell_flyout_dismiss_suppression(int64_t durationMs = 700) {
    const int64_t target = steady_now_ms() + std::max<int64_t>(0, durationMs);
    auto& atom = flyout_dismiss_suppress_until_ms();
    int64_t cur = atom.load(std::memory_order_acquire);
    while (target > cur && !atom.compare_exchange_weak(cur, target, std::memory_order_acq_rel)) {
    }
}

inline void clear_shell_flyout_dismiss_suppression() {
    flyout_dismiss_suppress_until_ms().store(0, std::memory_order_release);
}

inline bool is_shell_flyout_dismiss_suppressed() {
    return steady_now_ms() < flyout_dismiss_suppress_until_ms().load(std::memory_order_acquire);
}

inline std::atomic<int64_t>& flyout_fast_poll_until_ms() {
    static std::atomic<int64_t> untilMs{ 0 };
    return untilMs;
}

inline void arm_shell_flyout_fast_poll_window(int64_t durationMs = 550) {
    const int64_t target = steady_now_ms() + std::max<int64_t>(0, durationMs);
    auto& atom = flyout_fast_poll_until_ms();
    int64_t cur = atom.load(std::memory_order_acquire);
    while (target > cur && !atom.compare_exchange_weak(cur, target, std::memory_order_acq_rel)) {
    }
}

inline void clear_shell_flyout_fast_poll_window() {
    flyout_fast_poll_until_ms().store(0, std::memory_order_release);
}

inline bool is_shell_flyout_fast_poll_active() {
    return steady_now_ms() < flyout_fast_poll_until_ms().load(std::memory_order_acquire);
}

inline bool is_shell_or_flyout_foreground_window_excluding_desktop(HWND fg) {
    if (!fg || !IsWindow(fg)) return false;
    const std::string procLower = get_process_basename_lower_cached(fg);
    if (is_ime_or_input_host_process(procLower)) {
        return false;
    }
    if (is_allowed_shell_core_process(procLower)) {
        return true;
    }
    wchar_t clsBuf[128]{};
    int len = GetClassNameW(fg, clsBuf, 127);
    if (len <= 0) return false;
    clsBuf[len] = L'\0';
    if (wcscmp(clsBuf, L"Xaml_WindowedPopupClass") == 0) {
        return is_allowed_shell_popup_process(procLower);
    }
    static const wchar_t* kExactClasses[] = {
        L"Shell_TrayWnd",
        L"Shell_SecondaryTrayWnd",
        L"ControlCenterWindow",
        L"XamlExplorerHostIslandWindow",
        L"TopLevelWindowForOverflowXamlIsland",
        L"NotifyIconOverflowWindow",
        L"Shell_InputSwitchTopLevelWindow",
        L"#32768"
    };
    for (const wchar_t* k : kExactClasses) {
        if (wcscmp(clsBuf, k) == 0) return true;
    }
    return false;
}

inline bool is_shell_or_flyout_foreground_window(HWND fg) {
    if (is_shell_or_flyout_foreground_window_excluding_desktop(fg)) {
        return true;
    }
    if (!fg || !IsWindow(fg)) return false;
    wchar_t clsBuf[128]{};
    int len = GetClassNameW(fg, clsBuf, 127);
    if (len <= 0) return false;
    clsBuf[len] = L'\0';
    return wcscmp(clsBuf, L"Progman") == 0 || wcscmp(clsBuf, L"WorkerW") == 0;
}

class ShellFlyoutWinEventWatcher {
public:
    static ShellFlyoutWinEventWatcher& instance() {
        static ShellFlyoutWinEventWatcher inst;
        return inst;
    }

    ~ShellFlyoutWinEventWatcher() {
        stop();
    }

    void ensure_started(std::function<void()> wakeCallback) {
        {
            std::lock_guard<std::mutex> lock(m_mtx);
            m_wakeCallback = std::move(wakeCallback);
            if (m_started) return;
            m_started = true;
            m_stopRequested.store(false, std::memory_order_release);
            m_threadId.store(0, std::memory_order_release);
        }
        m_thread = std::thread([this]() { run_thread(); });
    }

    void stop() {
        std::thread toJoin;
        DWORD tid = 0;
        {
            std::lock_guard<std::mutex> lock(m_mtx);
            if (!m_started) return;
            m_started = false;
            m_stopRequested.store(true, std::memory_order_release);
            m_wakeCallback = nullptr;
            tid = m_threadId.load(std::memory_order_acquire);
            toJoin = std::move(m_thread);
        }
        if (tid != 0) {
            PostThreadMessageW(tid, WM_QUIT, 0, 0);
        }
        if (toJoin.joinable()) {
            toJoin.join();
        }
        m_threadId.store(0, std::memory_order_release);
    }

private:
    static void CALLBACK win_event_proc(
        HWINEVENTHOOK /*hook*/,
        DWORD /*event*/,
        HWND hwnd,
        LONG idObject,
        LONG idChild,
        DWORD /*idEventThread*/,
        DWORD /*eventTime*/
    ) {
        if (idObject != OBJID_WINDOW || idChild != 0 || !hwnd) return;
        invalidate_top_level_windows_epoch_cache();
        arm_shell_flyout_fast_poll_window(350);
        auto& self = instance();
        const int64_t nowMs = steady_now_ms();
        int64_t lastMs = self.m_lastWakeDispatchMs.load(std::memory_order_relaxed);
        if ((nowMs - lastMs) < 4) return;
        if (!self.m_lastWakeDispatchMs.compare_exchange_strong(lastMs, nowMs, std::memory_order_relaxed)) {
            return;
        }
        std::function<void()> cb;
        {
            std::lock_guard<std::mutex> lock(self.m_mtx);
            cb = self.m_wakeCallback;
        }
        if (cb) cb();
    }

    void run_thread() {
        MSG msg{};
        PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
        const DWORD tid = GetCurrentThreadId();
        m_threadId.store(tid, std::memory_order_release);
        if (m_stopRequested.load(std::memory_order_acquire)) {
            return;
        }

        const DWORD flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
        HWINEVENTHOOK hooks[5]{};
        hooks[0] = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, win_event_proc, 0, 0, flags);
        hooks[1] = SetWinEventHook(EVENT_SYSTEM_MENUPOPUPSTART, EVENT_SYSTEM_MENUPOPUPEND, nullptr, win_event_proc, 0, 0, flags);
        hooks[2] = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE, nullptr, win_event_proc, 0, 0, flags);
        hooks[3] = SetWinEventHook(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED, nullptr, win_event_proc, 0, 0, flags);
        hooks[4] = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, win_event_proc, 0, 0, flags);

        while (!m_stopRequested.load(std::memory_order_acquire)) {
            const BOOL gm = GetMessageW(&msg, nullptr, 0, 0);
            if (gm <= 0) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        for (HWINEVENTHOOK hk : hooks) {
            if (hk) UnhookWinEvent(hk);
        }
    }

    std::mutex m_mtx;
    bool m_started = false;
    std::atomic<bool> m_stopRequested{ false };
    std::atomic<DWORD> m_threadId{ 0 };
    std::atomic<int64_t> m_lastWakeDispatchMs{ 0 };
    std::function<void()> m_wakeCallback;
    std::thread m_thread;
};

} // namespace shell_taskbar_detail

inline bool find_shell_taskbar_monitor_and_tray(
    const std::vector<MonitorSource>& mons,
    MonitorSource& outMon,
    RECT& outTrayRect,
    const std::string& excludeMonitorId = {}
) {
    if (mons.empty()) return false;

    std::vector<const MonitorSource*> candidates;
    candidates.reserve(mons.size());
    for (const auto& m : mons) {
        if (excludeMonitorId.empty() || m.id != excludeMonitorId) {
            candidates.push_back(&m);
        }
    }
    if (candidates.empty()) {
        for (const auto& m : mons) {
            candidates.push_back(&m);
        }
    }

    HWND trayHwnd = FindWindowW(L"Shell_TrayWnd", nullptr);
    HMONITOR trayMon = trayHwnd ? MonitorFromWindow(trayHwnd, MONITOR_DEFAULTTONEAREST) : nullptr;

    const MonitorSource* chosen = nullptr;
    if (trayMon) {
        for (const MonitorSource* m : candidates) {
            if (m->hmon == trayMon) {
                chosen = m;
                break;
            }
        }
    }
    if (!chosen) {
        for (const MonitorSource* m : candidates) {
            if (m->is_primary) {
                chosen = m;
                break;
            }
        }
    }
    if (!chosen) {
        chosen = candidates[0];
    }

    outMon = *chosen;
    RECT rawTray{};
    bool validTray = false;
    if (trayHwnd && GetWindowRect(trayHwnd, &rawTray)) {
        RECT clipped{};
        if (shell_taskbar_detail::intersect_rect_nonempty(rawTray, outMon.rect, clipped)) {
            if ((clipped.bottom - clipped.top) >= 20 && (clipped.right - clipped.left) >= 120) {
                outTrayRect = clipped;
                validTray = true;
            }
        }
    }
    if (!validTray) {
        const int dpi = std::max(100, outMon.dpi_percent);
        const LONG stripH = std::max<LONG>(40, (48L * dpi) / 100L);
        outTrayRect = RECT{
            outMon.rect.left,
            std::max<LONG>(outMon.rect.top, outMon.rect.bottom - stripH),
            outMon.rect.right,
            outMon.rect.bottom
        };
    }
    return true;
}

inline RECT query_systray_notify_rect(const MonitorSource& shellMon, const RECT& trayRect) {
    HWND trayHwnd = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (trayHwnd) {
        HWND notifyHwnd = FindWindowExW(trayHwnd, nullptr, L"TrayNotifyWnd", nullptr);
        if (notifyHwnd && IsWindowVisible(notifyHwnd)) {
            RECT raw{};
            RECT clipped{};
            if (GetWindowRect(notifyHwnd, &raw) &&
                shell_taskbar_detail::intersect_rect_nonempty(raw, trayRect, clipped) &&
                (clipped.right - clipped.left) >= 60 && (clipped.bottom - clipped.top) >= 20) {
                return clipped;
            }
        }
    }
    const int dpi = std::max(100, shellMon.dpi_percent);
    const LONG trayW = trayRect.right - trayRect.left;
    const LONG fallbackW = std::min<LONG>(trayW, (420L * dpi) / 100L);
    return RECT{
        std::max<LONG>(trayRect.left, trayRect.right - fallbackW),
        trayRect.top,
        trayRect.right,
        trayRect.bottom
    };
}

inline void invalidate_shell_taskbar_items_cache() {
    auto& cache = shell_taskbar_detail::taskbar_items_cache();
    std::lock_guard<std::mutex> lock(cache.mtx);
    cache.cachedAt = {};
}

inline std::vector<ShellTaskbarNavItem> enumerate_shell_taskbar_items_cached(
    const MonitorSource& shellMon,
    const RECT& trayRect,
    const std::vector<WindowSource>& wins,
    uint32_t maxAgeMs = 800
) {
    using CachedRawItem = shell_taskbar_detail::TaskbarItemsCacheState::CachedRawItem;
    auto& cache = shell_taskbar_detail::taskbar_items_cache();

    const auto now = std::chrono::steady_clock::now();
    std::vector<CachedRawItem> rawItems;
    bool cacheHit = false;
    if (maxAgeMs > 0) {
        std::lock_guard<std::mutex> lock(cache.mtx);
        if (!cache.cachedRaw.empty() && EqualRect(&cache.cachedTrayRc, &trayRect) &&
            cache.cachedAt.time_since_epoch().count() > 0 &&
            (now - cache.cachedAt) < std::chrono::milliseconds(maxAgeMs)) {
            rawItems = cache.cachedRaw;
            cacheHit = true;
        }
    }

    if (!cacheHit) {
        thread_local bool uiaInit = false;
        thread_local winrt::com_ptr<IUIAutomation> uia;
        if (!uiaInit) {
            uiaInit = true;
            HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            (void)hrCo;
            winrt::com_ptr<IUIAutomation> created;
            if (SUCCEEDED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                           __uuidof(IUIAutomation), created.put_void()))) {
                uia = std::move(created);
            }
        }

        HWND trayHwnd = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (uia && trayHwnd && IsWindow(trayHwnd)) {
            winrt::com_ptr<IUIAutomationElement> root;
            winrt::com_ptr<IUIAutomationTreeWalker> walker;
            if (SUCCEEDED(uia->ElementFromHandle(trayHwnd, root.put())) && root &&
                SUCCEEDED(uia->get_ControlViewWalker(walker.put())) && walker) {
                auto readBstr = [](BSTR b) -> std::string {
                    if (!b) return {};
                    std::wstring w(b, SysStringLen(b));
                    SysFreeString(b);
                    return wide_to_utf8(w);
                };
                auto isRunningFromRawName = [](const std::string& rawName) -> bool {
                    return rawName.find("実行中") != std::string::npos ||
                           rawName.find("running window") != std::string::npos ||
                           rawName.find("Running") != std::string::npos;
                };
                int visited = 0;
                auto walk = [&](auto& self, IUIAutomationElement* el, int depth) -> void {
                    if (!el || depth > 5 || visited++ > 220) return;
                    BSTR bCls = nullptr;
                    BSTR bAid = nullptr;
                    BSTR bName = nullptr;
                    el->get_CurrentClassName(&bCls);
                    el->get_CurrentAutomationId(&bAid);
                    el->get_CurrentName(&bName);
                    std::string cls = readBstr(bCls);
                    std::string aid = readBstr(bAid);
                    std::string name = readBstr(bName);

                    RECT rc{};
                    bool hasRc = SUCCEEDED(el->get_CurrentBoundingRectangle(&rc)) &&
                                 (rc.right - rc.left) >= 16 && (rc.bottom - rc.top) >= 16;

                    if (hasRc) {
                        RECT clipped{};
                        if (shell_taskbar_detail::intersect_rect_nonempty(rc, shellMon.rect, clipped)) {
                            if (aid == "StartButton") {
                                rawItems.push_back({ "start", "start", "Start", name, clipped, false });
                            } else if (aid == "SearchButton" || aid == "SearchBox") {
                                rawItems.push_back({ "search", "search", "Search", name, clipped, false });
                            } else if (cls == "Taskbar.TaskListButtonAutomationPeer" ||
                                       aid.rfind("Appid:", 0) == 0 ||
                                       aid.rfind("Appid: ", 0) == 0) {
                                std::string appId = aid;
                                if (appId.rfind("Appid: ", 0) == 0) appId = appId.substr(7);
                                else if (appId.rfind("Appid:", 0) == 0) appId = appId.substr(6);
                                while (!appId.empty() && appId[0] == ' ') appId.erase(appId.begin());
                                if (!appId.empty()) {
                                    rawItems.push_back({
                                        "app",
                                        appId,
                                        resolve_clean_taskbar_app_name(appId, name),
                                        name,
                                        clipped,
                                        isRunningFromRawName(name)
                                    });
                                }
                            }
                        }
                    }

                    // Do not descend into TaskList buttons or SystemTray icons
                    if (cls != "Taskbar.TaskListButtonAutomationPeer" &&
                        cls.rfind("SystemTray.", 0) != 0 &&
                        cls != "TrayNotifyWnd") {
                        winrt::com_ptr<IUIAutomationElement> child;
                        if (SUCCEEDED(walker->GetFirstChildElement(el, child.put()))) {
                            int siblingCount = 0;
                            while (child && siblingCount++ < 48) {
                                self(self, child.get(), depth + 1);
                                winrt::com_ptr<IUIAutomationElement> next;
                                if (FAILED(walker->GetNextSiblingElement(child.get(), next.put()))) break;
                                child = std::move(next);
                            }
                        }
                    }
                };
                walk(walk, root.get(), 0);
            }
        }

        if (!rawItems.empty()) {
            std::sort(rawItems.begin(), rawItems.end(), [](const CachedRawItem& a, const CachedRawItem& b) {
                auto rank = [](const std::string& k) -> int {
                    if (k == "start") return 0;
                    if (k == "search") return 1;
                    return 2;
                };
                if (rank(a.kind) != rank(b.kind)) return rank(a.kind) < rank(b.kind);
                return a.rect.left < b.rect.left;
            });
            shell_taskbar_detail::dedupe_taskbar_raw_items(rawItems);
            std::lock_guard<std::mutex> lock(cache.mtx);
            cache.cachedRaw = rawItems;
            cache.cachedAt = now;
            cache.cachedTrayRc = trayRect;
        }
    }

    std::vector<ShellTaskbarNavItem> result;
    std::vector<bool> rawRunningHints;
    std::unordered_set<std::string> matchedWinIds;
    result.reserve(rawItems.size());
    rawRunningHints.reserve(rawItems.size());
    for (const auto& r : rawItems) {
        ShellTaskbarNavItem item;
        item.kind = r.kind;
        item.app_id = r.app_id;
        item.name = r.name;
        item.raw_name = r.raw_name;
        item.rect = r.rect;
        if (r.kind == "app") {
            for (const auto& w : wins) {
                if (does_window_match_taskbar_appid(w.hwnd, w.process_name, r.app_id)) {
                    item.window_ids.push_back(w.id);
                    if (!w.id.empty()) {
                        matchedWinIds.insert(w.id);
                    }
                }
            }
        }
        rawRunningHints.push_back(r.rawRunningHint);
        result.push_back(std::move(item));
    }

    shell_taskbar_detail::assign_unmatched_windows_by_running_taskbar_name(
        result, rawRunningHints, wins, matchedWinIds);

    for (size_t i = 0; i < result.size(); ++i) {
        auto& item = result[i];
        if (item.kind == "app") {
            item.is_running = rawRunningHints[i] || !item.window_ids.empty();
            item.is_pinned = shell_taskbar_detail::is_taskbar_appid_pinned_cached(
                item.app_id, item.name, item.is_running);
        }
    }
    return result;
}

inline bool select_taskbar_nav_item_for_action(
    const std::vector<ShellTaskbarNavItem>& items,
    const std::string& kind,
    const std::string& appId,
    HWND targetWindowHwnd,
    const std::string& targetProcName,
    const std::string& targetWindowTitle,
    ShellTaskbarNavItem& outItem
) {
    if (kind == "start" || kind == "search") {
        for (const auto& it : items) {
            if (it.kind == kind) {
                outItem = it;
                return true;
            }
        }
        return false;
    }
    if (kind != "app") return false;

    const std::string appIdLower = ascii_lower_copy(appId);
    const std::string titleLower = shell_taskbar_detail::normalize_match_text_lower(targetWindowTitle);
    auto pickBestCandidate = [&](const std::vector<const ShellTaskbarNavItem*>& cands) -> bool {
        if (cands.empty()) return false;
        if (cands.size() > 1 && !titleLower.empty()) {
            for (const auto* c : cands) {
                const std::string rawLower = shell_taskbar_detail::normalize_match_text_lower(c->raw_name);
                if (!rawLower.empty() && rawLower.find(titleLower) != std::string::npos) {
                    outItem = *c;
                    return true;
                }
            }
        }
        outItem = *cands[0];
        return true;
    };

    // 1. Primary match by exact app_id
    if (!appIdLower.empty()) {
        std::vector<const ShellTaskbarNavItem*> matches;
        for (const auto& it : items) {
            if (it.kind == "app" && ascii_lower_copy(it.app_id) == appIdLower) {
                matches.push_back(&it);
            }
        }
        if (pickBestCandidate(matches)) return true;
    }

    // 2. Fallback by HWND AUMID / executable match
    if (targetWindowHwnd && IsWindow(targetWindowHwnd)) {
        std::vector<const ShellTaskbarNavItem*> matches;
        for (const auto& it : items) {
            if (it.kind == "app" && does_window_match_taskbar_appid(targetWindowHwnd, targetProcName, it.app_id)) {
                matches.push_back(&it);
            }
        }
        if (pickBestCandidate(matches)) return true;
    }

    // 3. Fallback by running taskbar button raw_name / clean name vs window title
    if (!titleLower.empty()) {
        std::vector<const ShellTaskbarNavItem*> exactOrSub;
        for (const auto& it : items) {
            if (it.kind != "app" || !it.is_running) continue;
            const std::string rawLower = shell_taskbar_detail::normalize_match_text_lower(it.raw_name);
            const std::string nameLower = shell_taskbar_detail::normalize_match_text_lower(it.name);
            if ((!rawLower.empty() && (rawLower.find(titleLower) != std::string::npos || titleLower.find(rawLower) != std::string::npos)) ||
                (!nameLower.empty() && nameLower.size() >= 2 &&
                 (titleLower.find(nameLower) != std::string::npos || nameLower.find(titleLower) != std::string::npos))) {
                exactOrSub.push_back(&it);
            }
        }
        if (pickBestCandidate(exactOrSub)) return true;
    }
    return false;
}

inline bool resolve_shell_taskbar_action_point(
    const MonitorSource& shellMon,
    const RECT& trayRect,
    const std::string& kind,
    const std::string& appId,
    int fallbackRelCx,
    int fallbackRelCy,
    POINT& outScreenPt,
    HWND targetWindowHwnd = nullptr
) {
    const std::string targetProc = (targetWindowHwnd && IsWindow(targetWindowHwnd))
        ? get_process_basename(targetWindowHwnd)
        : std::string();
    const std::string targetTitle = (targetWindowHwnd && IsWindow(targetWindowHwnd))
        ? shell_taskbar_detail::get_window_title_utf8(targetWindowHwnd)
        : std::string();

    auto tryScan = [&](uint32_t maxAgeMs) -> bool {
        auto items = enumerate_shell_taskbar_items_cached(shellMon, trayRect, {}, maxAgeMs);
        ShellTaskbarNavItem matched{};
        if (select_taskbar_nav_item_for_action(items, kind, appId, targetWindowHwnd, targetProc, targetTitle, matched)) {
            outScreenPt.x = (matched.rect.left + matched.rect.right) / 2;
            outScreenPt.y = (matched.rect.top + matched.rect.bottom) / 2;
            return true;
        }
        return false;
    };

    if (tryScan(2500)) {
        return true;
    }
    if (kind == "app" && (!appId.empty() || (targetWindowHwnd && IsWindow(targetWindowHwnd)))) {
        if (tryScan(0)) {
            return true;
        }
    }
    if (fallbackRelCx > 0 && fallbackRelCy > 0) {
        outScreenPt.x = shellMon.rect.left + std::clamp(fallbackRelCx, 1, std::max(1, shellMon.width - 1));
        outScreenPt.y = shellMon.rect.top + std::clamp(fallbackRelCy, 1, std::max(1, shellMon.height - 1));
        return true;
    }
    return false;
}

inline ShellTaskbarRegionState collect_shell_taskbar_regions(
    const MonitorSource& shellMon,
    const RECT& trayRect,
    bool applyDismissSuppression = true
) {
    ShellTaskbarRegionState state;
    state.available = true;
    state.monitor = shellMon;
    state.trayRect = trayRect;
    state.systrayRect = query_systray_notify_rect(shellMon, trayRect);

    static const wchar_t* kShellClasses[] = {
        L"Windows.UI.Core.CoreWindow",
        L"Xaml_WindowedPopupClass",
        L"XamlExplorerHostIslandWindow",
        L"TopLevelWindowForOverflowXamlIsland",
        L"ControlCenterWindow",
        L"NotifyIconOverflowWindow",
        L"Shell_InputSwitchTopLevelWindow",
        L"#32768",
        L"ApplicationFrameWindow"
    };

    const LONG workAreaH = std::max<LONG>(200, trayRect.top - shellMon.rect.top);
    const LONG fullWidthThreshold = (shellMon.width * 85) / 100;
    const LONG fullHeightThreshold = std::min<LONG>((shellMon.height * 85) / 100, (workAreaH * 88) / 100);
    thread_local std::unordered_map<HWND, std::chrono::steady_clock::time_point> firstUncloakedSeen;
    const auto now = std::chrono::steady_clock::now();
    if (firstUncloakedSeen.size() > 64) {
        firstUncloakedSeen.clear();
    }
    for (const wchar_t* clsName : kShellClasses) {
        const bool isCoreOrFrame = (wcscmp(clsName, L"Windows.UI.Core.CoreWindow") == 0 ||
                                    wcscmp(clsName, L"ApplicationFrameWindow") == 0);
        const bool isExplorerIsland = (wcscmp(clsName, L"XamlExplorerHostIslandWindow") == 0);
        const bool isControlCenter = (wcscmp(clsName, L"ControlCenterWindow") == 0);
        const bool isTransientIslandOrPopup = isExplorerIsland ||
                                              (wcscmp(clsName, L"Xaml_WindowedPopupClass") == 0);
        const bool isWin32Menu = (wcscmp(clsName, L"#32768") == 0);

        HWND h = nullptr;
        int guard = 0;
        while ((h = FindWindowExW(nullptr, h, clsName, nullptr)) != nullptr && guard++ < 64) {
            if (!shell_taskbar_detail::is_window_uncloaked_visible(h)) {
                continue;
            }
            if ((GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TRANSPARENT) != 0) {
                continue;
            }
            const std::string lowerProc = shell_taskbar_detail::get_process_basename_lower_cached(h);
            if (!shell_taskbar_detail::is_allowed_shell_flyout_window_process(clsName, lowerProc)) {
                continue;
            }

            RECT rawRc = shell_taskbar_detail::get_extended_or_window_rect(h);
            RECT clipped{};
            if (!shell_taskbar_detail::intersect_rect_nonempty(rawRc, shellMon.rect, clipped)) {
                continue;
            }
            const LONG iw = clipped.right - clipped.left;
            const LONG ih = clipped.bottom - clipped.top;
            if (iw < 64 || ih < 48) {
                continue;
            }

            const bool isXamlPopup = isCoreOrFrame || isExplorerIsland || isControlCenter ||
                                     wcscmp(clsName, L"TopLevelWindowForOverflowXamlIsland") == 0 ||
                                     wcscmp(clsName, L"Xaml_WindowedPopupClass") == 0 ||
                                     wcscmp(clsName, L"NotifyIconOverflowWindow") == 0;
            const bool isOversized = (iw >= fullWidthThreshold || ih >= fullHeightThreshold);

            if (isXamlPopup) {
                const bool isStartOrSearchCard = shell_taskbar_detail::is_start_or_search_shell_process(lowerProc);
                RECT tightRc{};
                const auto probeRes = shell_taskbar_detail::query_tight_uia_child_bounds(
                    h, clipped, shellMon, trayRect, isTransientIslandOrPopup, isStartOrSearchCard, tightRc);
                if (probeRes == shell_taskbar_detail::UiaFlyoutProbeResult::TightFlyout) {
                    state.flyoutRects.push_back(tightRc);
                    continue;
                }
                if (probeRes == shell_taskbar_detail::UiaFlyoutProbeResult::RejectNonFlyout) {
                    continue;
                }
                if (isOversized) {
                    if (iw >= fullWidthThreshold) {
                        if (isStartOrSearchCard) {
                            state.flyoutRects.push_back(
                                shell_taskbar_detail::compute_start_menu_fallback_rect(shellMon, trayRect)
                            );
                        }
                        // Skip unrefined full-width XamlExplorerHostIslandWindow (e.g. TaskbarExtendedUIFlyout)
                        continue;
                    }
                    // Narrow full-height sidebar flyout (e.g. ControlCenterWindow / NotificationCenter)
                    auto sit = firstUncloakedSeen.find(h);
                    if (sit == firstUncloakedSeen.end() || (now - sit->second) > std::chrono::seconds(3)) {
                        firstUncloakedSeen[h] = now;
                        continue;
                    }
                    if ((now - sit->second) < std::chrono::milliseconds(150)) {
                        continue;
                    }
                    state.flyoutRects.push_back(
                        shell_taskbar_detail::compute_side_flyout_fallback_rect(clipped, shellMon, trayRect)
                    );
                    continue;
                }
                if (isTransientIslandOrPopup) {
                    // Never fall back to raw bounds on unverified transient XAML popups/islands.
                    continue;
                }
            }

            if (isWin32Menu && !shell_taskbar_detail::is_win32_menu_near_taskbar(clipped, trayRect, lowerProc)) {
                continue;
            }

            if (isWin32Menu) {
                state.hasWin32PopupMenu = true;
            }
            state.flyoutRects.push_back(clipped);
        }
    }

    if (state.flyoutRects.empty()) {
        shell_taskbar_detail::clear_shell_flyout_dismiss_suppression();
    } else if (applyDismissSuppression && shell_taskbar_detail::is_shell_flyout_dismiss_suppressed()) {
        state.flyoutRects.clear();
        state.flyoutUnionRect = RECT{ 0, 0, 0, 0 };
        state.hasWin32PopupMenu = false;
    }

    state.hasActiveFlyout = !state.flyoutRects.empty();
    thread_local bool prevHadFlyout = false;
    if (prevHadFlyout && !state.hasActiveFlyout) {
        invalidate_shell_taskbar_items_cache();
        shell_taskbar_detail::invalidate_shell_uia_bounds_cache();
    }
    prevHadFlyout = state.hasActiveFlyout;
    if (state.hasActiveFlyout) {
        RECT u = state.flyoutRects[0];
        for (size_t i = 1; i < state.flyoutRects.size(); ++i) {
            u.left = std::min(u.left, state.flyoutRects[i].left);
            u.top = std::min(u.top, state.flyoutRects[i].top);
            u.right = std::max(u.right, state.flyoutRects[i].right);
            u.bottom = std::max(u.bottom, state.flyoutRects[i].bottom);
        }
        state.flyoutUnionRect = u;
    }
    return state;
}

inline std::string build_shell_taskbar_json_fields(
    const std::vector<MonitorSource>& mons,
    const std::vector<WindowSource>& wins = {},
    bool secureDesktopActive = false
) {
    std::ostringstream oss;
    std::string fgId = resolve_foreground_enumerated_window_id(wins);
    if (fgId.empty()) {
        HWND fg = GetForegroundWindow();
        if (fg) fgId = format_hwnd_hex_id(fg);
    }
    oss << ",\"foreground_window_id\":\"" << json_escape(fgId) << "\""
        << ",\"secure_desktop_active\":" << (secureDesktopActive ? "true" : "false");

    MonitorSource shellMon{};
    RECT trayRc{};
    if (!find_shell_taskbar_monitor_and_tray(mons, shellMon, trayRc)) {
        oss << ",\"shell_taskbar\":{\"available\":false}";
        return oss.str();
    }

    auto state = collect_shell_taskbar_regions(shellMon, trayRc);
    auto clampRelX = [&](LONG sx) -> LONG { return std::clamp<LONG>(sx - shellMon.rect.left, 0, shellMon.width); };
    auto clampRelY = [&](LONG sy) -> LONG { return std::clamp<LONG>(sy - shellMon.rect.top, 0, shellMon.height); };

    const LONG relL = clampRelX(trayRc.left);
    const LONG relT = clampRelY(trayRc.top);
    const LONG relR = clampRelX(trayRc.right);
    const LONG relB = clampRelY(trayRc.bottom);

    const LONG sysL = clampRelX(state.systrayRect.left);
    const LONG sysT = clampRelY(state.systrayRect.top);
    const LONG sysR = clampRelX(state.systrayRect.right);
    const LONG sysB = clampRelY(state.systrayRect.bottom);

    const LONG flyL = state.hasActiveFlyout ? clampRelX(state.flyoutUnionRect.left) : 0;
    const LONG flyT = state.hasActiveFlyout ? clampRelY(state.flyoutUnionRect.top) : 0;
    const LONG flyR = state.hasActiveFlyout ? clampRelX(state.flyoutUnionRect.right) : 0;
    const LONG flyB = state.hasActiveFlyout ? clampRelY(state.flyoutUnionRect.bottom) : 0;

    auto navItems = enumerate_shell_taskbar_items_cached(shellMon, trayRc, wins, 800);

    oss << ",\"shell_taskbar\":{"
        << "\"available\":true,"
        << "\"monitor_id\":\"" << json_escape(shellMon.id) << "\","
        << "\"width\":" << shellMon.width << ","
        << "\"height\":" << shellMon.height << ","
        << "\"tray_left\":" << relL << ","
        << "\"tray_top\":" << relT << ","
        << "\"tray_right\":" << relR << ","
        << "\"tray_bottom\":" << relB << ","
        << "\"systray_left\":" << sysL << ","
        << "\"systray_top\":" << sysT << ","
        << "\"systray_right\":" << sysR << ","
        << "\"systray_bottom\":" << sysB << ","
        << "\"flyout_open\":" << (state.hasActiveFlyout ? "true" : "false") << ","
        << "\"flyout_left\":" << flyL << ","
        << "\"flyout_top\":" << flyT << ","
        << "\"flyout_right\":" << flyR << ","
        << "\"flyout_bottom\":" << flyB << ","
        << "\"items\":[";
    for (size_t i = 0; i < navItems.size(); ++i) {
        const auto& it = navItems[i];
        if (i > 0) oss << ",";
        const LONG cx = clampRelX((it.rect.left + it.rect.right) / 2);
        const LONG cy = clampRelY((it.rect.top + it.rect.bottom) / 2);
        oss << "{"
            << "\"kind\":\"" << json_escape(it.kind) << "\","
            << "\"app_id\":\"" << json_escape(it.app_id) << "\","
            << "\"name\":\"" << json_escape(it.name) << "\","
            << "\"cx\":" << cx << ","
            << "\"cy\":" << cy << ","
            << "\"running\":" << (it.is_running ? "true" : "false") << ","
            << "\"pinned\":" << (it.is_pinned ? "true" : "false") << ","
            << "\"window_ids\":[";
        for (size_t j = 0; j < it.window_ids.size(); ++j) {
            if (j > 0) oss << ",";
            oss << "\"" << json_escape(it.window_ids[j]) << "\"";
        }
        oss << "]}";
    }
    oss << "]}";
    return oss.str();
}

inline bool apply_shell_taskbar_gpu_mask(
    ID3D11Device* dev,
    ID3D11DeviceContext* ctx,
    ID3D11Texture2D* srcTex,
    uint32_t texW,
    uint32_t texH,
    const RECT& monRect,
    const RECT& trayRect,
    const std::vector<RECT>& flyoutRects,
    winrt::com_ptr<ID3D11Texture2D>& maskedTex,
    winrt::com_ptr<ID3D11RenderTargetView>& maskedRtv
) {
    if (!dev || !ctx || !srcTex || texW == 0 || texH == 0) return false;
    const LONG monW = monRect.right - monRect.left;
    const LONG monH = monRect.bottom - monRect.top;
    if (monW <= 0 || monH <= 0) return false;

    bool needAlloc = (!maskedTex || !maskedRtv);
    if (!needAlloc) {
        D3D11_TEXTURE2D_DESC td{};
        maskedTex->GetDesc(&td);
        if (td.Width != texW || td.Height != texH || td.Format != DXGI_FORMAT_B8G8R8A8_UNORM) {
            needAlloc = true;
        }
    }
    if (needAlloc) {
        maskedRtv = nullptr;
        maskedTex = nullptr;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = texW;
        td.Height = texH;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, maskedTex.put()))) {
            return false;
        }
        if (FAILED(dev->CreateRenderTargetView(maskedTex.get(), nullptr, maskedRtv.put()))) {
            maskedTex = nullptr;
            return false;
        }
    }

    const float blackRgba[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    ctx->ClearRenderTargetView(maskedRtv.get(), blackRgba);

    auto copyScreenRectToMasked = [&](const RECT& scrRc) {
        RECT clipped{};
        if (!shell_taskbar_detail::intersect_rect_nonempty(scrRc, monRect, clipped)) {
            return;
        }
        int x0 = MulDiv(clipped.left - monRect.left, static_cast<int>(texW), static_cast<int>(monW));
        int y0 = MulDiv(clipped.top - monRect.top, static_cast<int>(texH), static_cast<int>(monH));
        int x1 = MulDiv(clipped.right - monRect.left, static_cast<int>(texW), static_cast<int>(monW));
        int y1 = MulDiv(clipped.bottom - monRect.top, static_cast<int>(texH), static_cast<int>(monH));
        x0 = std::clamp(x0, 0, static_cast<int>(texW));
        y0 = std::clamp(y0, 0, static_cast<int>(texH));
        x1 = std::clamp(x1, 0, static_cast<int>(texW));
        y1 = std::clamp(y1, 0, static_cast<int>(texH));
        if (x1 <= x0 || y1 <= y0) return;

        D3D11_BOX box{
            static_cast<UINT>(x0),
            static_cast<UINT>(y0),
            0u,
            static_cast<UINT>(x1),
            static_cast<UINT>(y1),
            1u
        };
        ctx->CopySubresourceRegion(maskedTex.get(), 0u, box.left, box.top, 0u, srcTex, 0u, &box);
    };

    copyScreenRectToMasked(trayRect);
    for (const auto& rc : flyoutRects) {
        copyScreenRectToMasked(rc);
    }
    return true;
}

inline bool compute_shell_flyout_crop_rect(
    const RECT& monRect,
    const RECT& flyoutUnionRect,
    uint32_t texW,
    uint32_t texH,
    RECT& outScreenCropRect,
    D3D11_BOX& outSrcBox,
    uint32_t& outCropW,
    uint32_t& outCropH,
    uint32_t minCropW = 144u,
    uint32_t minCropH = 96u
) {
    outScreenCropRect = RECT{ 0, 0, 0, 0 };
    outSrcBox = D3D11_BOX{ 0, 0, 0, 0, 0, 1 };
    outCropW = 0;
    outCropH = 0;
    const LONG monW = monRect.right - monRect.left;
    const LONG monH = monRect.bottom - monRect.top;
    if (monW <= 0 || monH <= 0 || texW < 2u || texH < 2u) return false;

    RECT clipped{};
    if (!shell_taskbar_detail::intersect_rect_nonempty(flyoutUnionRect, monRect, clipped)) {
        return false;
    }

    int x0 = MulDiv(clipped.left - monRect.left, static_cast<int>(texW), static_cast<int>(monW));
    int y0 = MulDiv(clipped.top - monRect.top, static_cast<int>(texH), static_cast<int>(monH));
    int x1 = MulDiv(clipped.right - monRect.left, static_cast<int>(texW), static_cast<int>(monW));
    int y1 = MulDiv(clipped.bottom - monRect.top, static_cast<int>(texH), static_cast<int>(monH));
    x0 = std::clamp(x0, 0, static_cast<int>(texW));
    y0 = std::clamp(y0, 0, static_cast<int>(texH));
    x1 = std::clamp(x1, 0, static_cast<int>(texW));
    y1 = std::clamp(y1, 0, static_cast<int>(texH));
    if (x1 <= x0 || y1 <= y0) return false;

    const int maxEvenW = static_cast<int>(texW & ~1u);
    const int maxEvenH = static_cast<int>(texH & ~1u);
    const int targetMinW = std::min(static_cast<int>((minCropW + 1u) & ~1u), maxEvenW);
    const int targetMinH = std::min(static_cast<int>((minCropH + 1u) & ~1u), maxEvenH);

    int cw = (x1 - x0 + 1) & ~1;
    int ch = (y1 - y0 + 1) & ~1;
    cw = std::clamp(cw, targetMinW, maxEvenW);
    ch = std::clamp(ch, targetMinH, maxEvenH);

    const int cx = (x0 + x1) / 2;
    const int cy = (y0 + y1) / 2;
    x0 = std::clamp(cx - cw / 2, 0, maxEvenW - cw);
    y0 = std::clamp(cy - ch / 2, 0, maxEvenH - ch);
    x0 &= ~1;
    y0 &= ~1;
    x1 = x0 + cw;
    y1 = y0 + ch;

    outSrcBox = D3D11_BOX{
        static_cast<UINT>(x0),
        static_cast<UINT>(y0),
        0u,
        static_cast<UINT>(x1),
        static_cast<UINT>(y1),
        1u
    };
    outCropW = static_cast<uint32_t>(cw);
    outCropH = static_cast<uint32_t>(ch);
    outScreenCropRect = RECT{
        monRect.left + MulDiv(x0, static_cast<int>(monW), static_cast<int>(texW)),
        monRect.top + MulDiv(y0, static_cast<int>(monH), static_cast<int>(texH)),
        monRect.left + MulDiv(x1, static_cast<int>(monW), static_cast<int>(texW)),
        monRect.top + MulDiv(y1, static_cast<int>(monH), static_cast<int>(texH))
    };
    return (outScreenCropRect.right > outScreenCropRect.left && outScreenCropRect.bottom > outScreenCropRect.top);
}

template <typename InjectKeyFn>
inline bool dismiss_active_shell_flyouts(
    const MonitorSource& shellMon,
    const RECT& trayRect,
    InjectKeyFn&& injectEscapeTap
) {
    auto state = collect_shell_taskbar_regions(shellMon, trayRect, /*applyDismissSuppression=*/false);
    HWND prevFg = GetForegroundWindow();
    const bool shellFg = shell_taskbar_detail::is_shell_or_flyout_foreground_window(prevFg);

    // Suppress reporting the fading/closing flyout card as open during Win11's ~300ms slide-out animation.
    shell_taskbar_detail::arm_shell_flyout_dismiss_suppression(750);

    if (!state.hasActiveFlyout && !shellFg) {
        return false;
    }

    HWND trayHwnd = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (trayHwnd && IsWindow(trayHwnd)) {
        DWORD_PTR res = 0;
        SendMessageTimeoutW(trayHwnd, WM_CANCELMODE, 0, 0, SMTO_ABORTIFHUNG, 50, &res);
    }

    if (shellFg) {
        // Send Escape FIRST while the flyout itself holds foreground focus so StartMenu/Search/QuickSettings receive it.
        if (prevFg != nullptr && prevFg != trayHwnd) {
            for (int attempt = 0; attempt < 2; ++attempt) {
                auto cur = collect_shell_taskbar_regions(shellMon, trayRect, /*applyDismissSuppression=*/false);
                if (!cur.hasActiveFlyout) break;
                if (!shell_taskbar_detail::is_shell_or_flyout_foreground_window(GetForegroundWindow())) break;
                injectEscapeTap();
                Sleep(attempt == 0 ? 35 : 25);
            }
        }
        auto afterEsc = collect_shell_taskbar_regions(shellMon, trayRect, /*applyDismissSuppression=*/false);
        if (afterEsc.hasActiveFlyout && trayHwnd && IsWindow(trayHwnd) && GetForegroundWindow() != trayHwnd) {
            SetForegroundWindow(trayHwnd);
            Sleep(20);
            if (shell_taskbar_detail::is_shell_or_flyout_foreground_window(GetForegroundWindow())) {
                injectEscapeTap();
                Sleep(20);
            }
        }
    } else if (state.hasActiveFlyout && trayHwnd && IsWindow(trayHwnd)) {
        // Flyout is visible without foreground focus (e.g. background card): do not steal focus away from user apps permanently.
        SetForegroundWindow(trayHwnd);
        Sleep(10);
        if (GetForegroundWindow() == trayHwnd) {
            injectEscapeTap();
            Sleep(15);
        }
        if (prevFg && IsWindow(prevFg) && IsWindowVisible(prevFg)) {
            SetForegroundWindow(prevFg);
        }
    }

    invalidate_shell_taskbar_items_cache();
    return true;
}

inline RECT make_padded_systray_crop_union(const RECT& monRect, const RECT& systrayRect) {
    if (monRect.right <= monRect.left || monRect.bottom <= monRect.top ||
        systrayRect.right <= systrayRect.left || systrayRect.bottom <= systrayRect.top) {
        return systrayRect;
    }
    RECT padded{
        std::max<LONG>(monRect.left, systrayRect.left - 96),
        std::max<LONG>(monRect.top, systrayRect.top - 16),
        std::min<LONG>(monRect.right, systrayRect.right + 16),
        std::min<LONG>(monRect.bottom, systrayRect.bottom + 16)
    };
    return (padded.right > padded.left && padded.bottom > padded.top) ? padded : systrayRect;
}

inline bool should_shrink_settled_systray_union(const RECT& settledUnion, const RECT& curSystray) {
    if (settledUnion.right <= settledUnion.left || settledUnion.bottom <= settledUnion.top ||
        curSystray.right <= curSystray.left || curSystray.bottom <= curSystray.top) {
        return false;
    }
    const LONG settledW = settledUnion.right - settledUnion.left;
    const LONG settledH = settledUnion.bottom - settledUnion.top;
    const LONG curW = curSystray.right - curSystray.left;
    const LONG curH = curSystray.bottom - curSystray.top;
    return (settledW - curW) > 140 || (settledH - curH) > 64;
}

inline bool crop_shell_flyout_gpu_texture(
    ID3D11Device* dev,
    ID3D11DeviceContext* ctx,
    ID3D11Texture2D* srcTex,
    uint32_t texW,
    uint32_t texH,
    const RECT& monRect,
    const RECT& flyoutUnionRect,
    const std::vector<RECT>& flyoutRects,
    winrt::com_ptr<ID3D11Texture2D>& croppedTex,
    winrt::com_ptr<ID3D11RenderTargetView>& croppedRtv,
    RECT& outScreenCropRect,
    uint32_t& outCropW,
    uint32_t& outCropH,
    uint32_t minCropW = 144u,
    uint32_t minCropH = 96u
) {
    if (!dev || !ctx || !srcTex || texW == 0 || texH == 0) return false;
    D3D11_BOX cropBox{};
    if (!compute_shell_flyout_crop_rect(
            monRect, flyoutUnionRect, texW, texH,
            outScreenCropRect, cropBox, outCropW, outCropH,
            minCropW, minCropH)) {
        return false;
    }

    const LONG monW = monRect.right - monRect.left;
    const LONG monH = monRect.bottom - monRect.top;
    bool needAlloc = (!croppedTex || !croppedRtv);
    if (!needAlloc) {
        D3D11_TEXTURE2D_DESC td{};
        croppedTex->GetDesc(&td);
        if (td.Width != outCropW || td.Height != outCropH || td.Format != DXGI_FORMAT_B8G8R8A8_UNORM) {
            needAlloc = true;
        }
    }
    if (needAlloc) {
        croppedRtv = nullptr;
        croppedTex = nullptr;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = outCropW;
        td.Height = outCropH;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, croppedTex.put()))) {
            return false;
        }
        if (FAILED(dev->CreateRenderTargetView(croppedTex.get(), nullptr, croppedRtv.put()))) {
            croppedTex = nullptr;
            return false;
        }
    }

    const float blackRgba[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    ctx->ClearRenderTargetView(croppedRtv.get(), blackRgba);

    for (const auto& rc : flyoutRects) {
        RECT clipped{};
        if (!shell_taskbar_detail::intersect_rect_nonempty(rc, outScreenCropRect, clipped)) {
            continue;
        }
        int sx0 = MulDiv(clipped.left - monRect.left, static_cast<int>(texW), static_cast<int>(monW));
        int sy0 = MulDiv(clipped.top - monRect.top, static_cast<int>(texH), static_cast<int>(monH));
        int sx1 = MulDiv(clipped.right - monRect.left, static_cast<int>(texW), static_cast<int>(monW));
        int sy1 = MulDiv(clipped.bottom - monRect.top, static_cast<int>(texH), static_cast<int>(monH));
        sx0 = std::clamp(sx0, static_cast<int>(cropBox.left), static_cast<int>(cropBox.right));
        sy0 = std::clamp(sy0, static_cast<int>(cropBox.top), static_cast<int>(cropBox.bottom));
        sx1 = std::clamp(sx1, static_cast<int>(cropBox.left), static_cast<int>(cropBox.right));
        sy1 = std::clamp(sy1, static_cast<int>(cropBox.top), static_cast<int>(cropBox.bottom));
        if (sx1 <= sx0 || sy1 <= sy0) continue;

        D3D11_BOX subBox{
            static_cast<UINT>(sx0),
            static_cast<UINT>(sy0),
            0u,
            static_cast<UINT>(sx1),
            static_cast<UINT>(sy1),
            1u
        };
        const UINT dstX = static_cast<UINT>(sx0) - cropBox.left;
        const UINT dstY = static_cast<UINT>(sy0) - cropBox.top;
        ctx->CopySubresourceRegion(croppedTex.get(), 0u, dstX, dstY, 0u, srcTex, 0u, &subBox);
    }
    return true;
}

inline bool hit_test_shell_taskbar_point(
    float normX,
    float normY,
    const RECT& monRect,
    const RECT& trayRect,
    const std::vector<RECT>& flyoutRects,
    LONG padPx = 8
) {
    const LONG monW = monRect.right - monRect.left;
    const LONG monH = monRect.bottom - monRect.top;
    if (monW <= 0 || monH <= 0) return false;
    const float cx = std::clamp(normX, 0.0f, 1.0f);
    const float cy = std::clamp(normY, 0.0f, 1.0f);
    const POINT pt{
        monRect.left + static_cast<LONG>(cx * static_cast<float>(monW)),
        monRect.top + static_cast<LONG>(cy * static_cast<float>(monH))
    };
    auto hitRect = [&](const RECT& r) -> bool {
        if (r.right <= r.left || r.bottom <= r.top) return false;
        return pt.x >= (r.left - padPx) && pt.x <= (r.right + padPx) &&
               pt.y >= (r.top - padPx) && pt.y <= (r.bottom + padPx);
    };
    if (hitRect(trayRect)) return true;
    for (const auto& r : flyoutRects) {
        if (hitRect(r)) return true;
    }
    return false;
}

} // namespace desk2xr
