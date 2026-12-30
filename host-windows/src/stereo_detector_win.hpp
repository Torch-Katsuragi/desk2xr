#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <d3d11.h>
#include <d3dcommon.h>
#include <winrt/base.h>

#include "input_crypto_win.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace desk2xr {

struct Stereo3dDetection {
    uint8_t  mode = D2X_STEREO_MODE_NONE;
    uint8_t  confidence = 0u;
    uint16_t flags = 0u;
};

// Pure-CPU stereoscopic 3D layout detector operating on small luma frames
// (for example 128x72 downsampled on the GPU). Distinguishes genuine
// horizontal-disparity SBS / Top-Bottom stereo frames from flat scenes,
// 2D split-screens, mirrored images, and exact zero-disparity duplicates.
class Stereo3dAnalyzer {
public:
    static constexpr uint32_t kDefaultW = 128u;
    static constexpr uint32_t kDefaultH = 72u;

    void reset() {
        m_prevLuma.clear();
        m_prevW = 0u;
        m_prevH = 0u;
        m_motionHistory = 0u;
        m_stableMode = D2X_STEREO_MODE_NONE;
        m_stableConfidence = 0u;
        m_stableFlags = 0u;
        m_pendingMode = D2X_STEREO_MODE_NONE;
        m_pendingCount = 0u;
        m_noneStreak = 0u;
    }

    uint8_t stable_mode() const noexcept { return m_stableMode; }

    Stereo3dDetection analyze_frame(
        const uint8_t* luma,
        uint32_t w,
        uint32_t h,
        uint32_t srcW,
        uint32_t srcH,
        const std::string& titleUtf8,
        uint64_t /*nowMs*/) {
        const TitleHints hints = parse_title_hints(titleUtf8);

        if (!luma || w < 32u || h < 24u || srcW < 16u || srcH < 16u) {
            return apply_hysteresis(D2X_STEREO_MODE_NONE, 0u, 0u, hints.hasAny3dHint(), false);
        }

        const size_t pxCount = static_cast<size_t>(w) * static_cast<size_t>(h);
        bool motionThisFrame = false;
        if (m_prevW == w && m_prevH == h && m_prevLuma.size() == pxCount) {
            uint64_t diffSum = 0u;
            for (size_t i = 0; i < pxCount; ++i) {
                diffSum += static_cast<uint64_t>(std::abs(static_cast<int>(luma[i]) - static_cast<int>(m_prevLuma[i])));
            }
            const float frameMad = static_cast<float>(diffSum) / static_cast<float>(pxCount);
            motionThisFrame = (frameMad > 0.8f);
        } else {
            m_prevLuma.resize(pxCount);
            m_prevW = w;
            m_prevH = h;
            m_motionHistory = 0u;
        }
        std::memcpy(m_prevLuma.data(), luma, pxCount);
        m_motionHistory = ((m_motionHistory << 1u) | (motionThisFrame ? 1u : 0u)) & 0x0Fu;
        const bool recentMotion = (m_motionHistory != 0u);

        ActiveBox box{};
        if (!find_active_box(luma, w, h, box)) {
            return apply_hysteresis(D2X_STEREO_MODE_NONE, 0u, 0u, hints.hasAny3dHint(), recentMotion);
        }

        const LayoutScore sbsScore = evaluate_layout(luma, w, h, box, /*isSbs=*/true);
        const LayoutScore tbScore = evaluate_layout(luma, w, h, box, /*isSbs=*/false);

        const float sbsThresh = hints.sbsHint ? 0.76f : 0.82f;
        const float tbThresh = hints.tbHint ? 0.76f : 0.82f;
        const bool sbsOk = sbsScore.valid && sbsScore.meanBestNcc >= sbsThresh;
        const bool tbOk = tbScore.valid && tbScore.meanBestNcc >= tbThresh;

        uint8_t candMode = D2X_STEREO_MODE_NONE;
        uint8_t candConf = 0u;
        uint16_t candFlags = 0u;

        bool pickSbs = false;
        bool pickTb = false;
        if (sbsOk && !tbOk) {
            pickSbs = true;
        } else if (tbOk && !sbsOk) {
            pickTb = true;
        } else if (sbsOk && tbOk) {
            if (sbsScore.meanBestNcc >= tbScore.meanBestNcc + 0.05f) {
                pickSbs = true;
            } else if (tbScore.meanBestNcc >= sbsScore.meanBestNcc + 0.05f) {
                pickTb = true;
            }
        }

        if (pickSbs || pickTb) {
            const float actPhysW = (static_cast<float>(box.x1 - box.x0) / static_cast<float>(w)) * static_cast<float>(srcW);
            const float actPhysH = (static_cast<float>(box.y1 - box.y0) / static_cast<float>(h)) * static_cast<float>(srcH);
            const float actAspect = actPhysH > 1.0f ? (actPhysW / actPhysH) : 1.0f;

            if (pickSbs) {
                if (hints.explicitFull && hints.sbsHint) {
                    candMode = D2X_STEREO_MODE_FULL_SBS;
                    candFlags |= D2X_STEREO_HINT_FLAG_TITLE | D2X_STEREO_HINT_FLAG_FULL_ASPECT;
                } else if (hints.explicitHalf && hints.sbsHint) {
                    candMode = D2X_STEREO_MODE_HALF_SBS;
                    candFlags |= D2X_STEREO_HINT_FLAG_TITLE;
                } else if (actAspect >= 2.85f) {
                    candMode = D2X_STEREO_MODE_FULL_SBS;
                    candFlags |= D2X_STEREO_HINT_FLAG_FULL_ASPECT;
                    if (hints.hasAny3dHint()) candFlags |= D2X_STEREO_HINT_FLAG_TITLE;
                } else {
                    candMode = D2X_STEREO_MODE_HALF_SBS;
                    if (hints.hasAny3dHint()) candFlags |= D2X_STEREO_HINT_FLAG_TITLE;
                }
                const float rawConf = std::clamp((sbsScore.meanBestNcc - 0.55f) / 0.45f, 0.0f, 1.0f);
                candConf = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(rawConf * 100.0f)), 1, 100));
            } else {
                if (hints.explicitFull && hints.tbHint) {
                    candMode = D2X_STEREO_MODE_FULL_TB;
                    candFlags |= D2X_STEREO_HINT_FLAG_TITLE | D2X_STEREO_HINT_FLAG_FULL_ASPECT;
                } else if (hints.explicitHalf && hints.tbHint) {
                    candMode = D2X_STEREO_MODE_HALF_TB;
                    candFlags |= D2X_STEREO_HINT_FLAG_TITLE;
                } else if (actAspect <= 1.15f) {
                    candMode = D2X_STEREO_MODE_FULL_TB;
                    candFlags |= D2X_STEREO_HINT_FLAG_FULL_ASPECT;
                    if (hints.hasAny3dHint()) candFlags |= D2X_STEREO_HINT_FLAG_TITLE;
                } else {
                    candMode = D2X_STEREO_MODE_HALF_TB;
                    if (hints.hasAny3dHint()) candFlags |= D2X_STEREO_HINT_FLAG_TITLE;
                }
                const float rawConf = std::clamp((tbScore.meanBestNcc - 0.55f) / 0.45f, 0.0f, 1.0f);
                candConf = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(rawConf * 100.0f)), 1, 100));
            }
        }

        return apply_hysteresis(candMode, candConf, candFlags, hints.hasAny3dHint(), recentMotion);
    }

private:
    struct TitleHints {
        bool sbsHint = false;
        bool tbHint = false;
        bool explicitHalf = false;
        bool explicitFull = false;
        bool generic3d = false;
        bool hasAny3dHint() const noexcept { return sbsHint || tbHint || generic3d; }
    };

    struct ActiveBox {
        int x0 = 0;
        int y0 = 0;
        int x1 = 0;
        int y1 = 0;
    };

    struct LayoutScore {
        bool valid = false;
        float meanBestNcc = -1.0f;
    };

    static bool contains_token(const std::string& upper, const char* tok) {
        const size_t tLen = std::strlen(tok);
        if (tLen == 0u || upper.size() < tLen) return false;
        size_t pos = 0u;
        while ((pos = upper.find(tok, pos)) != std::string::npos) {
            const bool leftOk = (pos == 0u) || !std::isalnum(static_cast<unsigned char>(upper[pos - 1u]));
            const size_t end = pos + tLen;
            const bool rightOk = (end == upper.size()) || !std::isalnum(static_cast<unsigned char>(upper[end]));
            if (leftOk && rightOk) return true;
            ++pos;
        }
        return false;
    }

    static TitleHints parse_title_hints(const std::string& titleUtf8) {
        TitleHints h{};
        if (titleUtf8.empty()) return h;
        std::string up;
        up.reserve(titleUtf8.size());
        for (unsigned char c : titleUtf8) {
            up.push_back(static_cast<char>(std::toupper(c)));
        }
        if (contains_token(up, "HSBS") || contains_token(up, "HALF-SBS") || contains_token(up, "HALF_SBS")) {
            h.sbsHint = true;
            h.explicitHalf = true;
        }
        if (contains_token(up, "FSBS") || contains_token(up, "FULL-SBS") || contains_token(up, "FULL_SBS")) {
            h.sbsHint = true;
            h.explicitFull = true;
        }
        if (contains_token(up, "SBS") || contains_token(up, "3D-SBS") || contains_token(up, "SIDE-BY-SIDE")) {
            h.sbsHint = true;
        }
        if (contains_token(up, "HTAB") || contains_token(up, "HOU") ||
            contains_token(up, "HALF-TB") || contains_token(up, "HALF-OU")) {
            h.tbHint = true;
            h.explicitHalf = true;
        }
        if (contains_token(up, "FTAB") || contains_token(up, "FOU") ||
            contains_token(up, "FULL-TB") || contains_token(up, "FULL-OU")) {
            h.tbHint = true;
            h.explicitFull = true;
        }
        if (contains_token(up, "TAB") || contains_token(up, "TOP-BOTTOM") || contains_token(up, "OVER-UNDER")) {
            h.tbHint = true;
        }
        if (contains_token(up, "3D")) {
            h.generic3d = true;
        }
        return h;
    }

    static bool find_active_box(const uint8_t* luma, uint32_t w, uint32_t h, ActiveBox& outBox) {
        const int marginX = std::max(1, static_cast<int>(w * 6u / 100u));
        const int marginY = std::max(1, static_cast<int>(h * 6u / 100u));
        const int rx0 = marginX;
        const int rx1 = static_cast<int>(w) - marginX;
        const int ry0 = marginY;
        const int ry1 = static_cast<int>(h) - marginY;
        if (rx1 - rx0 < 24 || ry1 - ry0 < 16) return false;

        int top = -1, bot = -1;
        for (int y = ry0; y < ry1; ++y) {
            double sum = 0.0, sumSq = 0.0;
            const int n = rx1 - rx0;
            for (int x = rx0; x < rx1; ++x) {
                const double v = static_cast<double>(luma[static_cast<size_t>(y) * w + static_cast<size_t>(x)]);
                sum += v;
                sumSq += v * v;
            }
            const double mean = sum / n;
            const double var = std::max(0.0, (sumSq / n) - (mean * mean));
            if (mean > 12.0 || std::sqrt(var) > 5.0) {
                if (top < 0) top = y;
                bot = y + 1;
            }
        }
        if (top < 0 || bot <= top) return false;

        int left = -1, right = -1;
        for (int x = rx0; x < rx1; ++x) {
            double sum = 0.0, sumSq = 0.0;
            const int n = bot - top;
            for (int y = top; y < bot; ++y) {
                const double v = static_cast<double>(luma[static_cast<size_t>(y) * w + static_cast<size_t>(x)]);
                sum += v;
                sumSq += v * v;
            }
            const double mean = sum / n;
            const double var = std::max(0.0, (sumSq / n) - (mean * mean));
            if (mean > 12.0 || std::sqrt(var) > 5.0) {
                if (left < 0) left = x;
                right = x + 1;
            }
        }
        if (left < 0 || right <= left) return false;

        const int actW = right - left;
        const int actH = bot - top;
        if (actW < static_cast<int>(w * 55u / 100u) || actH < static_cast<int>(h * 45u / 100u)) {
            return false;
        }
        outBox = { left, top, right, bot };
        return true;
    }

    static bool compute_eye_stats(
        const uint8_t* luma, uint32_t stride,
        int x0, int y0, int ew, int eh,
        float& outVar, float& outHorizGrad) {
        if (ew < 4 || eh < 3) return false;
        double sum = 0.0, sumSq = 0.0, gradSum = 0.0;
        const int n = ew * eh;
        int gradN = 0;
        for (int y = y0; y < y0 + eh; ++y) {
            const uint8_t* row = luma + static_cast<size_t>(y) * stride + static_cast<size_t>(x0);
            for (int x = 0; x < ew; ++x) {
                const double v = static_cast<double>(row[x]);
                sum += v;
                sumSq += v * v;
                if (x + 1 < ew) {
                    gradSum += std::abs(static_cast<double>(row[x + 1]) - v);
                    ++gradN;
                }
            }
        }
        const double mean = sum / n;
        outVar = static_cast<float>(std::max(0.0, (sumSq / n) - (mean * mean)));
        outHorizGrad = gradN > 0 ? static_cast<float>(gradSum / gradN) : 0.0f;
        return true;
    }

    static float compute_ncc_shift(
        const uint8_t* luma, uint32_t stride,
        int ax0, int ay0, int bx0, int by0,
        int xStart, int xEnd, int yStart, int yEnd,
        int eyeW, int eyeH,
        int dx, int dy,
        bool mirrorB) {
        double sumA = 0.0, sumB = 0.0;
        int count = 0;
        for (int y = yStart; y < yEnd; ++y) {
            const int by = y + dy;
            if (by < 0 || by >= eyeH) continue;
            const uint8_t* rowA = luma + static_cast<size_t>(ay0 + y) * stride;
            const uint8_t* rowB = luma + static_cast<size_t>(by0 + by) * stride;
            for (int x = xStart; x < xEnd; ++x) {
                const int bx = mirrorB ? (eyeW - 1 - (x + dx)) : (x + dx);
                if (bx < 0 || bx >= eyeW) continue;
                sumA += static_cast<double>(rowA[ax0 + x]);
                sumB += static_cast<double>(rowB[bx0 + bx]);
                ++count;
            }
        }
        if (count < 24) return -1.0f;
        const double meanA = sumA / count;
        const double meanB = sumB / count;
        double num = 0.0, denA = 0.0, denB = 0.0;
        for (int y = yStart; y < yEnd; ++y) {
            const int by = y + dy;
            if (by < 0 || by >= eyeH) continue;
            const uint8_t* rowA = luma + static_cast<size_t>(ay0 + y) * stride;
            const uint8_t* rowB = luma + static_cast<size_t>(by0 + by) * stride;
            for (int x = xStart; x < xEnd; ++x) {
                const int bx = mirrorB ? (eyeW - 1 - (x + dx)) : (x + dx);
                if (bx < 0 || bx >= eyeW) continue;
                const double da = static_cast<double>(rowA[ax0 + x]) - meanA;
                const double db = static_cast<double>(rowB[bx0 + bx]) - meanB;
                num += da * db;
                denA += da * da;
                denB += db * db;
            }
        }
        const double den = std::sqrt(denA * denB);
        if (den < 1e-3) return -1.0f;
        return static_cast<float>(num / den);
    }

    static LayoutScore evaluate_layout(
        const uint8_t* luma, uint32_t w, uint32_t h, const ActiveBox& box, bool isSbs) {
        LayoutScore res{};

        int ax0 = 0, ay0 = 0, bx0 = 0, by0 = 0, eyeW = 0, eyeH = 0;
        int xStart = 0, xEnd = 0, yStart = 0, yEnd = 0;
        int trimX = 0, trimY = 0, maxShift = 0;
        if (isSbs) {
            // Split at the true frame midline so eye-local (x, y) coordinates never drift
            // when outer chrome margins are asymmetric or inside a single half.
            eyeW = static_cast<int>(w / 2u);
            eyeH = static_cast<int>(h);
            ax0 = 0;
            ay0 = 0;
            bx0 = eyeW;
            by0 = 0;
            if (eyeW < 20 || eyeH < 16) return res;
            trimX = std::max(1, eyeW * 5 / 100);
            trimY = std::max(1, eyeH * 5 / 100);
            maxShift = std::clamp(eyeW / 14, 3, 10);
            const int marginX = std::max(box.x0, static_cast<int>(w) - box.x1);
            xStart = std::max({ trimX, maxShift, marginX });
            xEnd = eyeW - std::max({ trimX, maxShift, marginX });
            yStart = std::max(trimY, box.y0);
            yEnd = std::min(eyeH - trimY, box.y1);
        } else {
            // Split at the true vertical midline so top-eye and bottom-eye rows stay aligned.
            eyeW = static_cast<int>(w);
            eyeH = static_cast<int>(h / 2u);
            ax0 = 0;
            ay0 = 0;
            bx0 = 0;
            by0 = eyeH;
            if (eyeW < 20 || eyeH < 16) return res;
            trimX = std::max(1, eyeW * 5 / 100);
            trimY = std::max(1, eyeH * 5 / 100);
            maxShift = std::clamp(eyeW / 14, 3, 10);
            xStart = std::max({ trimX, maxShift, box.x0 });
            xEnd = std::min(eyeW - std::max(trimX, maxShift), box.x1);
            const int marginY = std::max(box.y0, static_cast<int>(h) - box.y1);
            yStart = std::max(trimY, marginY);
            yEnd = eyeH - std::max(trimY, marginY);
        }
        if (xEnd - xStart < 12 || yEnd - yStart < 8) return res;

        float varA = 0.0f, gradA = 0.0f;
        float varB = 0.0f, gradB = 0.0f;
        if (!compute_eye_stats(luma, w, ax0 + xStart, ay0 + yStart, xEnd - xStart, yEnd - yStart, varA, gradA) ||
            !compute_eye_stats(luma, w, bx0 + xStart, by0 + yStart, xEnd - xStart, yEnd - yStart, varB, gradB)) {
            return res;
        }
        if (varA < 80.0f || varB < 80.0f || gradA < 2.0f || gradB < 2.0f) {
            return res;
        }

        // Exact zero-shift MAD for duplicate-frame rejection.
        double zeroDiffSum = 0.0;
        int zeroCount = 0;
        for (int y = yStart; y < yEnd; ++y) {
            const uint8_t* rowA = luma + static_cast<size_t>(ay0 + y) * w;
            const uint8_t* rowB = luma + static_cast<size_t>(by0 + y) * w;
            for (int x = xStart; x < xEnd; ++x) {
                zeroDiffSum += std::abs(static_cast<int>(rowA[ax0 + x]) - static_cast<int>(rowB[bx0 + x]));
                ++zeroCount;
            }
        }
        if (zeroCount <= 0) return res;
        const float stdDev = std::sqrt(0.5f * (varA + varB));
        const float zeroMad = static_cast<float>(zeroDiffSum / zeroCount);
        const float normZeroMad = stdDev > 1e-3f ? (zeroMad / stdDev) : 0.0f;

        // Horizontal-band disparity search (stereo disparity is horizontal for BOTH SBS and TB).
        const int kBands = std::clamp((yEnd - yStart) / 4, 2, 4);
        const int bandH = (yEnd - yStart) / kBands;
        if (bandH < 3) return res;

        float bestNccSum = 0.0f;
        float epipolarDropSum = 0.0f;
        int validBands = 0;
        bool anyBandImprovedAtNonZeroDx = false;
        const int dyProbe = (eyeH >= 28) ? 2 : 1;

        for (int b = 0; b < kBands; ++b) {
            const int bys = yStart + b * bandH;
            const int bye = (b == kBands - 1) ? yEnd : (bys + bandH);
            float bVar = 0.0f, bGrad = 0.0f;
            if (!compute_eye_stats(luma, w, ax0 + xStart, ay0 + bys, xEnd - xStart, bye - bys, bVar, bGrad)) {
                continue;
            }
            if (bVar < 40.0f || bGrad < 1.4f) continue;

            const float ncc0 = compute_ncc_shift(luma, w, ax0, ay0, bx0, by0,
                                                 xStart, xEnd, bys, bye, eyeW, eyeH, 0, 0, false);
            float bestNcc = ncc0;
            int bestDx = 0;
            for (int dx = -maxShift; dx <= maxShift; ++dx) {
                if (dx == 0) continue;
                const float n = compute_ncc_shift(luma, w, ax0, ay0, bx0, by0,
                                                  xStart, xEnd, bys, bye, eyeW, eyeH, dx, 0, false);
                if (n > bestNcc) {
                    bestNcc = n;
                    bestDx = dx;
                }
            }
            if (bestDx != 0 && bestNcc > ncc0 + 0.015f) {
                anyBandImprovedAtNonZeroDx = true;
            }

            const float nccUp = compute_ncc_shift(luma, w, ax0, ay0, bx0, by0,
                                                  xStart, xEnd, bys, bye, eyeW, eyeH, bestDx, -dyProbe, false);
            const float nccDn = compute_ncc_shift(luma, w, ax0, ay0, bx0, by0,
                                                  xStart, xEnd, bys, bye, eyeW, eyeH, bestDx, dyProbe, false);
            const float vAvg = 0.5f * (nccUp + nccDn);
            epipolarDropSum += (bestNcc - vAvg);

            bestNccSum += bestNcc;
            ++validBands;
        }
        if (validBands < 2) return res;

        const float meanBestNcc = bestNccSum / static_cast<float>(validBands);
        const float meanEpipolarDrop = epipolarDropSum / static_cast<float>(validBands);

        // Reject vertically uniform stripes/patterns that match regardless of vertical offset.
        if (meanEpipolarDrop < 0.02f) {
            return res;
        }

        // Reject identical 2D clones with zero stereo disparity.
        if (normZeroMad < 0.04f && !anyBandImprovedAtNonZeroDx) {
            return res;
        }
        if (!anyBandImprovedAtNonZeroDx && normZeroMad < 0.055f) {
            return res;
        }

        // Reject horizontally mirrored 2D frames.
        const float mirrorNcc = compute_ncc_shift(luma, w, ax0, ay0, bx0, by0,
                                                  xStart, xEnd, yStart, yEnd, eyeW, eyeH, 0, 0, true);
        if (meanBestNcc - mirrorNcc < 0.15f) {
            return res;
        }

        res.valid = true;
        res.meanBestNcc = meanBestNcc;
        return res;
    }

    Stereo3dDetection apply_hysteresis(
        uint8_t candMode, uint8_t candConf, uint16_t candFlags,
        bool hasTitleHint, bool recentMotion) {
        if (candMode == D2X_STEREO_MODE_NONE) {
            m_pendingMode = D2X_STEREO_MODE_NONE;
            m_pendingCount = 0u;
            if (m_stableMode != D2X_STEREO_MODE_NONE) {
                ++m_noneStreak;
                if (m_noneStreak >= 5u) {
                    m_stableMode = D2X_STEREO_MODE_NONE;
                    m_stableConfidence = 0u;
                    m_stableFlags = 0u;
                    m_noneStreak = 0u;
                }
            } else {
                m_noneStreak = 0u;
            }
            return { m_stableMode, m_stableConfidence, m_stableFlags };
        }

        m_noneStreak = 0u;
        if (candMode == m_stableMode) {
            m_pendingMode = D2X_STEREO_MODE_NONE;
            m_pendingCount = 0u;
            m_stableConfidence = candConf;
            m_stableFlags = candFlags;
            return { m_stableMode, m_stableConfidence, m_stableFlags };
        }

        if (m_pendingMode == candMode) {
            ++m_pendingCount;
        } else {
            m_pendingMode = candMode;
            m_pendingCount = 1u;
        }

        const bool enterAllowed = (m_stableMode != D2X_STEREO_MODE_NONE) || recentMotion || hasTitleHint;
        if (m_pendingCount >= 3u && enterAllowed) {
            m_stableMode = candMode;
            m_stableConfidence = candConf;
            m_stableFlags = candFlags;
            m_pendingMode = D2X_STEREO_MODE_NONE;
            m_pendingCount = 0u;
        }
        return { m_stableMode, m_stableConfidence, m_stableFlags };
    }

    std::vector<uint8_t> m_prevLuma;
    uint32_t m_prevW = 0u;
    uint32_t m_prevH = 0u;
    uint32_t m_motionHistory = 0u;
    uint8_t  m_stableMode = D2X_STEREO_MODE_NONE;
    uint8_t  m_stableConfidence = 0u;
    uint16_t m_stableFlags = 0u;
    uint8_t  m_pendingMode = D2X_STEREO_MODE_NONE;
    uint32_t m_pendingCount = 0u;
    uint32_t m_noneStreak = 0u;
};

// D3D11 GPU-accelerated luma downsampler (128x72 R8_UNORM) feeding Stereo3dAnalyzer.
// Throttled to <= 2 probes/sec (~9 KB staging copy) and restores all modified pipeline slots.
class GpuStereo3dDetector {
public:
    static constexpr uint32_t kProbeW = Stereo3dAnalyzer::kDefaultW;
    static constexpr uint32_t kProbeH = Stereo3dAnalyzer::kDefaultH;
    static constexpr uint64_t kProbeIntervalMs = 500ULL;

    void reset() {
        m_stagingTex = nullptr;
        m_rtv = nullptr;
        m_lumaTex = nullptr;
        m_scratchSrcTex = nullptr;
        m_scratchW = 0u;
        m_scratchH = 0u;
        m_scratchFmt = DXGI_FORMAT_UNKNOWN;
        m_sampler = nullptr;
        m_rsState = nullptr;
        m_ps = nullptr;
        m_vs = nullptr;
        m_shaderFailed = false;
        m_lastProbeMs = 0ULL;
        m_analyzer.reset();
    }

    bool should_probe_now(uint64_t nowMs) const noexcept {
        if (m_shaderFailed) return false;
        return (m_lastProbeMs == 0ULL) || ((nowMs - m_lastProbeMs) >= kProbeIntervalMs);
    }

    Stereo3dDetection probe(
        ID3D11Device* dev,
        ID3D11DeviceContext* ctx,
        ID3D11Texture2D* srcTex,
        uint32_t srcW,
        uint32_t srcH,
        const std::string& titleUtf8,
        uint64_t nowMs) {
        Stereo3dDetection lastOut{ m_analyzer.stable_mode(), 0u, 0u };
        if (!dev || !ctx || !srcTex || srcW < 32u || srcH < 24u || !should_probe_now(nowMs)) {
            return lastOut;
        }
        m_lastProbeMs = nowMs;

        if (!ensure_pipeline(dev)) {
            m_shaderFailed = true;
            return { D2X_STEREO_MODE_NONE, 0u, 0u };
        }

        D3D11_TEXTURE2D_DESC sd{};
        srcTex->GetDesc(&sd);
        if (sd.SampleDesc.Count != 1u || sd.Width < 32u || sd.Height < 24u) {
            return lastOut;
        }

        ID3D11Texture2D* srvSource = srcTex;
        if ((sd.BindFlags & D3D11_BIND_SHADER_RESOURCE) == 0u) {
            if (!m_scratchSrcTex || m_scratchW != sd.Width || m_scratchH != sd.Height || m_scratchFmt != sd.Format) {
                m_scratchSrcTex = nullptr;
                D3D11_TEXTURE2D_DESC sc{};
                sc.Width = sd.Width;
                sc.Height = sd.Height;
                sc.MipLevels = 1u;
                sc.ArraySize = 1u;
                sc.Format = sd.Format;
                sc.SampleDesc.Count = 1u;
                sc.Usage = D3D11_USAGE_DEFAULT;
                sc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                if (FAILED(dev->CreateTexture2D(&sc, nullptr, m_scratchSrcTex.put()))) {
                    return lastOut;
                }
                m_scratchW = sd.Width;
                m_scratchH = sd.Height;
                m_scratchFmt = sd.Format;
            }
            ctx->CopyResource(m_scratchSrcTex.get(), srcTex);
            srvSource = m_scratchSrcTex.get();
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = sd.Format;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1u;
        srvDesc.Texture2D.MostDetailedMip = 0u;
        winrt::com_ptr<ID3D11ShaderResourceView> srcSrv;
        if (FAILED(dev->CreateShaderResourceView(srvSource, &srvDesc, srcSrv.put())) || !srcSrv) {
            return lastOut;
        }

        // Save minimal pipeline state so the encoder context remains untouched.
        UINT oldVpCount = 1u;
        D3D11_VIEWPORT oldVp{};
        ctx->RSGetViewports(&oldVpCount, &oldVp);

        winrt::com_ptr<ID3D11RenderTargetView> oldRtv;
        winrt::com_ptr<ID3D11DepthStencilView> oldDsv;
        ctx->OMGetRenderTargets(1u, oldRtv.put(), oldDsv.put());

        winrt::com_ptr<ID3D11RasterizerState> oldRs;
        ctx->RSGetState(oldRs.put());

        winrt::com_ptr<ID3D11VertexShader> oldVs;
        winrt::com_ptr<ID3D11PixelShader> oldPs;
        ctx->VSGetShader(oldVs.put(), nullptr, nullptr);
        ctx->PSGetShader(oldPs.put(), nullptr, nullptr);

        winrt::com_ptr<ID3D11SamplerState> oldSamp;
        ctx->PSGetSamplers(0u, 1u, oldSamp.put());

        D3D11_PRIMITIVE_TOPOLOGY oldTopo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
        ctx->IAGetPrimitiveTopology(&oldTopo);

        winrt::com_ptr<ID3D11InputLayout> oldLayout;
        ctx->IAGetInputLayout(oldLayout.put());

        // Render downsampled luma into 128x72 R8_UNORM.
        D3D11_VIEWPORT vp{};
        vp.Width = static_cast<float>(kProbeW);
        vp.Height = static_cast<float>(kProbeH);
        vp.MaxDepth = 1.0f;

        ID3D11RenderTargetView* rtvRaw = m_rtv.get();
        ID3D11ShaderResourceView* srvRaw = srcSrv.get();
        ID3D11SamplerState* sampRaw = m_sampler.get();
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->RSSetViewports(1u, &vp);
        ctx->RSSetState(m_rsState.get());
        ctx->OMSetRenderTargets(1u, &rtvRaw, nullptr);
        ctx->VSSetShader(m_vs.get(), nullptr, 0u);
        ctx->PSSetShader(m_ps.get(), nullptr, 0u);
        ctx->PSSetShaderResources(0u, 1u, &srvRaw);
        ctx->PSSetSamplers(0u, 1u, &sampRaw);
        ctx->Draw(3u, 0u);

        // Immediately unbind transient SRV and RTV before copying/restoring.
        ID3D11ShaderResourceView* nullSrv = nullptr;
        ctx->PSSetShaderResources(0u, 1u, &nullSrv);
        ID3D11RenderTargetView* nullRtv = nullptr;
        ctx->OMSetRenderTargets(1u, &nullRtv, nullptr);

        // Restore previous pipeline state.
        ctx->IASetInputLayout(oldLayout.get());
        ctx->IASetPrimitiveTopology(oldTopo);
        if (oldVpCount > 0u) ctx->RSSetViewports(oldVpCount, &oldVp);
        ctx->RSSetState(oldRs.get());
        ID3D11RenderTargetView* oldRtvRaw = oldRtv.get();
        ctx->OMSetRenderTargets(1u, &oldRtvRaw, oldDsv.get());
        ctx->VSSetShader(oldVs.get(), nullptr, 0u);
        ctx->PSSetShader(oldPs.get(), nullptr, 0u);
        ID3D11SamplerState* oldSampRaw = oldSamp.get();
        ctx->PSSetSamplers(0u, 1u, &oldSampRaw);

        ctx->CopyResource(m_stagingTex.get(), m_lumaTex.get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(m_stagingTex.get(), 0u, D3D11_MAP_READ, 0u, &mapped))) {
            return lastOut;
        }
        uint8_t lumaBuf[kProbeW * kProbeH];
        const uint8_t* base = static_cast<const uint8_t*>(mapped.pData);
        for (uint32_t y = 0u; y < kProbeH; ++y) {
            std::memcpy(lumaBuf + static_cast<size_t>(y) * kProbeW,
                        base + static_cast<size_t>(y) * mapped.RowPitch,
                        kProbeW);
        }
        ctx->Unmap(m_stagingTex.get(), 0u);

        return m_analyzer.analyze_frame(lumaBuf, kProbeW, kProbeH, srcW, srcH, titleUtf8, nowMs);
    }

private:
    typedef HRESULT(WINAPI* PFN_D3DCompile)(
        LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*,
        LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

    bool ensure_pipeline(ID3D11Device* dev) {
        if (m_vs && m_ps && m_lumaTex && m_rtv && m_stagingTex && m_sampler && m_rsState) {
            return true;
        }
        HMODULE mod = GetModuleHandleW(L"d3dcompiler_47.dll");
        if (!mod) mod = LoadLibraryW(L"d3dcompiler_47.dll");
        if (!mod) return false;
        auto fnCompile = reinterpret_cast<PFN_D3DCompile>(GetProcAddress(mod, "D3DCompile"));
        if (!fnCompile) return false;

        static const char* kHlsl = R"(
Texture2D<float4> gSrcTex : register(t0);
SamplerState      gLinear : register(s0);
struct VSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};
VSOut VS_Main(uint id : SV_VertexID) {
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.0f, 1.0f);
    o.uv = uv;
    return o;
}
float4 PS_DownsampleLuma(VSOut inp) : SV_Target {
    float3 rgb = gSrcTex.Sample(gLinear, inp.uv).rgb;
    float y = saturate(dot(rgb, float3(0.2126f, 0.7152f, 0.0722f)));
    return float4(y, y, y, 1.0f);
}
)";
        winrt::com_ptr<ID3DBlob> vsBlob, psBlob, errBlob;
        if (FAILED(fnCompile(kHlsl, std::strlen(kHlsl), nullptr, nullptr, nullptr,
                             "VS_Main", "vs_4_0", 0, 0, vsBlob.put(), errBlob.put())) || !vsBlob) {
            return false;
        }
        errBlob = nullptr;
        if (FAILED(fnCompile(kHlsl, std::strlen(kHlsl), nullptr, nullptr, nullptr,
                             "PS_DownsampleLuma", "ps_4_0", 0, 0, psBlob.put(), errBlob.put())) || !psBlob) {
            return false;
        }
        if (FAILED(dev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, m_vs.put()))) {
            return false;
        }
        if (FAILED(dev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, m_ps.put()))) {
            return false;
        }

        D3D11_SAMPLER_DESC samp{};
        samp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        samp.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        samp.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        samp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        samp.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(dev->CreateSamplerState(&samp, m_sampler.put()))) {
            return false;
        }

        D3D11_RASTERIZER_DESC rs{};
        rs.FillMode = D3D11_FILL_SOLID;
        rs.CullMode = D3D11_CULL_NONE;
        rs.DepthClipEnable = FALSE;
        if (FAILED(dev->CreateRasterizerState(&rs, m_rsState.put()))) {
            return false;
        }

        D3D11_TEXTURE2D_DESC td{};
        td.Width = kProbeW;
        td.Height = kProbeH;
        td.MipLevels = 1u;
        td.ArraySize = 1u;
        td.Format = DXGI_FORMAT_R8_UNORM;
        td.SampleDesc.Count = 1u;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, m_lumaTex.put()))) {
            return false;
        }
        if (FAILED(dev->CreateRenderTargetView(m_lumaTex.get(), nullptr, m_rtv.put()))) {
            return false;
        }

        D3D11_TEXTURE2D_DESC sd = td;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.BindFlags = 0u;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(dev->CreateTexture2D(&sd, nullptr, m_stagingTex.put()))) {
            return false;
        }
        return true;
    }

    winrt::com_ptr<ID3D11VertexShader> m_vs;
    winrt::com_ptr<ID3D11PixelShader> m_ps;
    winrt::com_ptr<ID3D11SamplerState> m_sampler;
    winrt::com_ptr<ID3D11RasterizerState> m_rsState;
    winrt::com_ptr<ID3D11Texture2D> m_lumaTex;
    winrt::com_ptr<ID3D11RenderTargetView> m_rtv;
    winrt::com_ptr<ID3D11Texture2D> m_stagingTex;
    winrt::com_ptr<ID3D11Texture2D> m_scratchSrcTex;
    uint32_t m_scratchW = 0u;
    uint32_t m_scratchH = 0u;
    DXGI_FORMAT m_scratchFmt = DXGI_FORMAT_UNKNOWN;
    bool m_shaderFailed = false;
    uint64_t m_lastProbeMs = 0ULL;
    Stereo3dAnalyzer m_analyzer;
};

} // namespace desk2xr
