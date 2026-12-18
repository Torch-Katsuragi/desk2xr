#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000006
#endif

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace desk2xr {

inline double ccd_rational_hz(const DISPLAYCONFIG_RATIONAL& r) {
    return (r.Denominator > 0) ? (static_cast<double>(r.Numerator) / static_cast<double>(r.Denominator)) : 0.0;
}

inline bool is_degraded_fallback_vrefresh(
    uint32_t curW, uint32_t curH, double curHz,
    uint32_t refW, uint32_t refH, double refHz
) {
    return curW > 0 && curH > 0 && curW == refW && curH == refH &&
           refHz >= 50.0 && curHz > 1.0 && curHz < (refHz * 0.60);
}

inline bool test_ccd_timing_guard_self_test() {
    if (!is_degraded_fallback_vrefresh(1920, 1080, 7417582.0 / 247500.0, 1920, 1080, 14850000.0 / 247500.0)) {
        return false;
    }
    if (is_degraded_fallback_vrefresh(1920, 1080, 60000.0 / 1001.0, 1920, 1080, 60.0)) {
        return false;
    }
    if (is_degraded_fallback_vrefresh(3840, 2160, 30.0, 3840, 2160, 30.0)) {
        return false;
    }
    if (is_degraded_fallback_vrefresh(3840, 2160, 30.0, 1920, 1080, 60.0)) {
        return false;
    }
    if (is_degraded_fallback_vrefresh(2560, 1440, 144.0, 2560, 1440, 60.0)) {
        return false;
    }
    return true;
}

struct MonitorLayoutEntry {
    std::string id;
    int x = 0;
    int y = 0;
};

struct SolvedMonitorRect {
    std::string id;
    std::string device_name;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    bool is_primary = false;
    bool is_virtual = false;
};

namespace detail {

inline bool rects_overlap(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh) {
    return std::max(ax, bx) < std::min(ax + aw, bx + bw) &&
           std::max(ay, by) < std::min(ay + ah, by + bh);
}

inline int min_shared_edge(int lenA, int lenB) {
    return std::max(1, std::min(64, std::min(lenA, lenB) / 4));
}

inline bool rects_touch(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh) {
    if (ax + aw == bx || bx + bw == ax) {
        int ovY = std::min(ay + ah, by + bh) - std::max(ay, by);
        if (ovY >= min_shared_edge(ah, bh)) return true;
    }
    if (ay + ah == by || by + bh == ay) {
        int ovX = std::min(ax + aw, bx + bw) - std::max(ax, bx);
        if (ovX >= min_shared_edge(aw, bw)) return true;
    }
    return false;
}

inline std::pair<int, int> snap_rect_to_placed(
    int w, int h, int rawX, int rawY,
    const std::vector<SolvedMonitorRect>& placed) {
    if (placed.empty()) return { rawX, rawY };

    bool hasBest = false;
    int bestX = rawX;
    int bestY = rawY;
    int64_t bestDist2 = std::numeric_limits<int64_t>::max();

    auto consider = [&](int cx, int cy) {
        for (const auto& p : placed) {
            if (rects_overlap(cx, cy, w, h, p.x, p.y, p.width, p.height)) return;
        }
        bool touches = false;
        for (const auto& p : placed) {
            if (rects_touch(cx, cy, w, h, p.x, p.y, p.width, p.height)) {
                touches = true;
                break;
            }
        }
        if (!touches) return;

        int64_t dx = static_cast<int64_t>(cx) - static_cast<int64_t>(rawX);
        int64_t dy = static_cast<int64_t>(cy) - static_cast<int64_t>(rawY);
        int64_t d2 = dx * dx + dy * dy;
        if (!hasBest || d2 < bestDist2) {
            hasBest = true;
            bestX = cx;
            bestY = cy;
            bestDist2 = d2;
        }
    };

    for (const auto& b : placed) {
        const int minOvY = min_shared_edge(h, b.height);
        const int yMin = b.y - h + minOvY;
        const int yMax = b.y + b.height - minOvY;
        if (yMin <= yMax) {
            std::vector<int> yCands = {
                std::max(yMin, std::min(yMax, rawY)),
                b.y,
                b.y + b.height - h,
                b.y + (b.height - h) / 2
            };
            for (const auto& c : placed) {
                yCands.push_back(c.y - h);
                yCands.push_back(c.y + c.height);
                yCands.push_back(c.y);
                yCands.push_back(c.y + c.height - h);
            }
            for (int cy : yCands) {
                if (cy < yMin || cy > yMax) continue;
                consider(b.x - w, cy);
                consider(b.x + b.width, cy);
            }
        }

        const int minOvX = min_shared_edge(w, b.width);
        const int xMin = b.x - w + minOvX;
        const int xMax = b.x + b.width - minOvX;
        if (xMin <= xMax) {
            std::vector<int> xCands = {
                std::max(xMin, std::min(xMax, rawX)),
                b.x,
                b.x + b.width - w,
                b.x + (b.width - w) / 2
            };
            for (const auto& c : placed) {
                xCands.push_back(c.x - w);
                xCands.push_back(c.x + c.width);
                xCands.push_back(c.x);
                xCands.push_back(c.x + c.width - w);
            }
            for (int cx : xCands) {
                if (cx < xMin || cx > xMax) continue;
                consider(cx, b.y - h);
                consider(cx, b.y + b.height);
            }
        }
    }

    if (hasBest) return { bestX, bestY };

    // Fallback: place cleanly to the right of the bounding box
    int maxRight = placed[0].x + placed[0].width;
    int refY = placed[0].y;
    for (const auto& p : placed) {
        if (p.x + p.width > maxRight) {
            maxRight = p.x + p.width;
            refY = p.y;
        }
    }
    return { maxRight, refY };
}

} // namespace detail

inline std::vector<SolvedMonitorRect> solve_connected_monitor_layout(std::vector<SolvedMonitorRect> items) {
    if (items.empty()) return items;
    if (items.size() == 1) {
        items[0].x = 0;
        items[0].y = 0;
        return items;
    }

    size_t anchorIdx = 0;
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].is_primary) {
            anchorIdx = i;
            break;
        }
    }

    std::vector<bool> used(items.size(), false);
    std::vector<SolvedMonitorRect> placed;
    used[anchorIdx] = true;
    placed.push_back(items[anchorIdx]);

    while (placed.size() < items.size()) {
        // First, greedily add any unplaced item already touching placed without overlapping
        bool addedValid = true;
        while (addedValid) {
            addedValid = false;
            for (size_t i = 0; i < items.size(); ++i) {
                if (used[i]) continue;
                const auto& cand = items[i];
                bool overlaps = false;
                bool touches = false;
                for (const auto& p : placed) {
                    if (detail::rects_overlap(cand.x, cand.y, cand.width, cand.height, p.x, p.y, p.width, p.height)) {
                        overlaps = true;
                        break;
                    }
                    if (detail::rects_touch(cand.x, cand.y, cand.width, cand.height, p.x, p.y, p.width, p.height)) {
                        touches = true;
                    }
                }
                if (!overlaps && touches) {
                    used[i] = true;
                    placed.push_back(cand);
                    addedValid = true;
                }
            }
        }
        if (placed.size() >= items.size()) break;

        // Pick unplaced item closest to placed and snap it
        size_t bestIdx = 0;
        int bestSnapX = 0;
        int bestSnapY = 0;
        int64_t bestDist2 = std::numeric_limits<int64_t>::max();
        bool found = false;
        for (size_t i = 0; i < items.size(); ++i) {
            if (used[i]) continue;
            auto snapped = detail::snap_rect_to_placed(items[i].width, items[i].height, items[i].x, items[i].y, placed);
            int64_t dx = static_cast<int64_t>(snapped.first) - static_cast<int64_t>(items[i].x);
            int64_t dy = static_cast<int64_t>(snapped.second) - static_cast<int64_t>(items[i].y);
            int64_t d2 = dx * dx + dy * dy;
            if (!found || d2 < bestDist2) {
                found = true;
                bestIdx = i;
                bestSnapX = snapped.first;
                bestSnapY = snapped.second;
                bestDist2 = d2;
            }
        }
        if (!found) break;
        used[bestIdx] = true;
        items[bestIdx].x = bestSnapX;
        items[bestIdx].y = bestSnapY;
        placed.push_back(items[bestIdx]);
    }

    int primX = items[anchorIdx].x;
    int primY = items[anchorIdx].y;
    for (auto& item : items) {
        item.x -= primX;
        item.y -= primY;
    }
    return items;
}

} // namespace desk2xr
