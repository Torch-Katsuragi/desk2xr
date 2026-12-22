#pragma once

// OS-independent C++20 media hub core for Desk2XR reverse streaming (XrMediaHub).
// Contains zero platform headers so Windows and Linux hosts can share it directly.

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace desk2xr {

struct Nv12Frame {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> data; // Tightly packed Y (w*h) followed by UV (w*(h/2))
};

struct EncodedVideo {
    std::shared_ptr<const std::vector<uint8_t>> annexb;
    int64_t host_us = 0;     // Monotonic host timestamp (ClockMapper output)
    uint64_t raw_pts_us = 0; // Sender presentation timestamp
    bool is_key = false;
    uint32_t gen = 0;
    uint32_t width = 0;
    uint32_t height = 0;
};

struct AudioBlock {
    static constexpr size_t kFramesPerBlock = 960u; // 20ms @ 48kHz
    static constexpr size_t kChannels = 2u;
    std::array<int16_t, kFramesPerBlock * kChannels> pcm{};
    int64_t host_us = 0;
    bool has_signal = false;
};

struct AacFrame {
    std::shared_ptr<const std::vector<uint8_t>> raw_block; // Raw AAC (no ADTS header)
    std::vector<uint8_t> asc;                              // 2-byte AudioSpecificConfig
    int64_t host_us = 0;
    uint32_t sample_rate = 48000u;
    uint8_t channels = 2u;

    static int sample_rate_index(uint32_t sr) {
        static constexpr uint32_t kRates[13] = {
            96000u, 88200u, 64000u, 48000u, 44100u, 32000u, 24000u,
            22050u, 16000u, 12000u, 11025u, 8000u, 7350u
        };
        for (int i = 0; i < 13; ++i) {
            if (kRates[i] == sr) return i;
        }
        return 3; // 48kHz
    }

    static void build_adts_header(size_t rawLen, uint32_t sampleRate, uint8_t channels, uint8_t out7[7]) {
        const size_t fullLen = rawLen + 7u;
        const uint8_t profile = 1u; // AAC-LC (objectType - 1)
        const uint8_t freqIdx = static_cast<uint8_t>(sample_rate_index(sampleRate));
        const uint8_t chanCfg = static_cast<uint8_t>(std::clamp<int>(channels, 1, 7));
        out7[0] = 0xFFu;
        out7[1] = 0xF1u; // MPEG-4, layer 0, protection_absent=1
        out7[2] = static_cast<uint8_t>(((profile & 0x03u) << 6) | ((freqIdx & 0x0Fu) << 2) | ((chanCfg >> 2) & 0x01u));
        out7[3] = static_cast<uint8_t>(((chanCfg & 0x03u) << 6) | ((fullLen >> 11) & 0x03u));
        out7[4] = static_cast<uint8_t>((fullLen >> 3) & 0xFFu);
        out7[5] = static_cast<uint8_t>(((fullLen & 0x07u) << 5) | 0x1Fu);
        out7[6] = 0xFCu;
    }
};

struct StreamParams {
    uint32_t gen = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t fps = 60u;
    uint32_t bitrate = 16000000u;
    std::vector<uint8_t> sps;
    std::vector<uint8_t> pps;
    std::string cap_tag;
};

inline int64_t steady_now_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Scans an Annex-B H.264 buffer, extracts SPS (NAL 7) and PPS (NAL 8) normalized with 4-byte start
// codes, and reports whether an IDR slice (NAL 5) is present.
inline void extract_h264_nal_info(
    const uint8_t* data,
    size_t len,
    std::vector<uint8_t>& outSps,
    std::vector<uint8_t>& outPps,
    bool& outHasIdr
) {
    outSps.clear();
    outPps.clear();
    outHasIdr = false;
    if (!data || len < 4u) return;

    static constexpr uint8_t kSc4[4] = { 0x00, 0x00, 0x00, 0x01 };
    auto findSc = [&](size_t from, size_t& scPos, size_t& scLen) -> bool {
        for (size_t i = from; i + 2u < len; ++i) {
            if (data[i] == 0x00 && data[i + 1] == 0x00) {
                if (data[i + 2] == 0x01) {
                    scPos = i;
                    scLen = 3u;
                    return true;
                }
                if (i + 3u < len && data[i + 2] == 0x00 && data[i + 3] == 0x01) {
                    scPos = i;
                    scLen = 4u;
                    return true;
                }
            }
        }
        return false;
    };

    size_t curPos = 0, curLen = 0;
    if (!findSc(0, curPos, curLen)) return;

    while (curPos + curLen < len) {
        const size_t nalOff = curPos + curLen;
        size_t nextPos = 0, nextLen = 0;
        const bool hasNext = findSc(nalOff, nextPos, nextLen);
        const size_t nalEnd = hasNext ? nextPos : len;
        if (nalEnd > nalOff) {
            const uint8_t nalType = data[nalOff] & 0x1Fu;
            if (nalType == 7u && outSps.empty()) {
                outSps.insert(outSps.end(), kSc4, kSc4 + 4);
                outSps.insert(outSps.end(), data + nalOff, data + nalEnd);
            } else if (nalType == 8u && outPps.empty()) {
                outPps.insert(outPps.end(), kSc4, kSc4 + 4);
                outPps.insert(outPps.end(), data + nalOff, data + nalEnd);
            } else if (nalType == 5u) {
                outHasIdr = true;
            }
        }
        if (!hasNext) break;
        curPos = nextPos;
        curLen = nextLen;
    }
}

inline bool annexb_starts_with_aud(const uint8_t* data, size_t len) {
    if (!data || len < 5u) return false;
    if (data[0] == 0x00 && data[1] == 0x00 && data[2] == 0x00 && data[3] == 0x01) {
        return (data[4] & 0x1Fu) == 9u;
    }
    if (data[0] == 0x00 && data[1] == 0x00 && data[2] == 0x01) {
        return (data[3] & 0x1Fu) == 9u;
    }
    return false;
}

inline bool annexb_contains_sps(const uint8_t* data, size_t len) {
    if (!data || len < 4u) return false;
    for (size_t i = 0; i + 3u < len; ++i) {
        if (data[i] == 0x00 && data[i + 1] == 0x00) {
            if (data[i + 2] == 0x01) {
                if ((data[i + 3] & 0x1Fu) == 7u) return true;
            } else if (i + 4u < len && data[i + 2] == 0x00 && data[i + 3] == 0x01) {
                if ((data[i + 4] & 0x1Fu) == 7u) return true;
            }
        }
    }
    return false;
}

// BT.709 limited-range NV12 -> BGRA32 helper (fallback rendering, WIC JPEG, self-test).
inline void convert_nv12_to_bgra_bt709(
    const uint8_t* nv12,
    uint32_t w,
    uint32_t h,
    std::vector<uint8_t>& outBgra
) {
    if (!nv12 || w == 0 || h == 0) return;
    const uint32_t evenH = h & ~1u;
    const uint8_t* yBase = nv12;
    const uint8_t* uvBase = nv12 + static_cast<size_t>(w) * evenH;
    outBgra.resize(static_cast<size_t>(w) * evenH * 4u);

    for (uint32_t row = 0; row < evenH; ++row) {
        const uint8_t* yRow = yBase + static_cast<size_t>(row) * w;
        const uint8_t* uvRow = uvBase + static_cast<size_t>(row >> 1u) * w;
        uint8_t* dstRow = outBgra.data() + static_cast<size_t>(row) * w * 4u;
        for (uint32_t col = 0; col < w; ++col) {
            const uint32_t uvOff = (col & ~1u);
            int y = static_cast<int>(yRow[col]) - 16;
            if (y < 0) y = 0;
            const int u = static_cast<int>(uvRow[uvOff]) - 128;
            const int v = static_cast<int>(uvRow[uvOff + 1u]) - 128;
            const int c = 298 * y;
            const int r = std::clamp((c + 459 * v + 128) >> 8, 0, 255);
            const int g = std::clamp((c - 55 * u - 136 * v + 128) >> 8, 0, 255);
            const int b = std::clamp((c + 541 * u + 128) >> 8, 0, 255);
            uint8_t* px = dstRow + static_cast<size_t>(col) * 4u;
            px[0] = static_cast<uint8_t>(b);
            px[1] = static_cast<uint8_t>(g);
            px[2] = static_cast<uint8_t>(r);
            px[3] = 255u;
        }
    }
}

// Converts NV12 into BGRA32 while optionally downscaling with bilinear filtering so max(w,h) <= maxEdge.
inline void convert_nv12_to_bgra_bt709_scaled(
    const Nv12Frame& frame,
    uint32_t maxEdge,
    uint32_t& outW,
    uint32_t& outH,
    std::vector<uint8_t>& outBgra
) {
    outW = 0;
    outH = 0;
    outBgra.clear();
    if (frame.width == 0 || frame.height < 2u || frame.data.empty()) return;
    const uint32_t srcW = frame.width;
    const uint32_t srcH = frame.height & ~1u;
    if (frame.data.size() < static_cast<size_t>(srcW) * srcH + static_cast<size_t>(srcW) * (srcH >> 1u)) {
        return;
    }

    uint32_t dstW = srcW;
    uint32_t dstH = srcH;
    const uint32_t longEdge = std::max(srcW, srcH);
    if (maxEdge >= 128u && longEdge > maxEdge) {
        const double sc = static_cast<double>(maxEdge) / static_cast<double>(longEdge);
        dstW = std::max<uint32_t>(2u, static_cast<uint32_t>(std::lround(srcW * sc)) & ~1u);
        dstH = std::max<uint32_t>(2u, static_cast<uint32_t>(std::lround(srcH * sc)) & ~1u);
    }

    if (dstW == srcW && dstH == srcH) {
        convert_nv12_to_bgra_bt709(frame.data.data(), srcW, srcH, outBgra);
        outW = dstW;
        outH = dstH;
        return;
    }

    const uint8_t* yBase = frame.data.data();
    const uint8_t* uvBase = frame.data.data() + static_cast<size_t>(srcW) * srcH;
    outBgra.resize(static_cast<size_t>(dstW) * dstH * 4u);

    for (uint32_t dy = 0; dy < dstH; ++dy) {
        const uint32_t sy = std::min<uint32_t>(srcH - 1u, (dy * srcH) / dstH);
        const uint8_t* yRow = yBase + static_cast<size_t>(sy) * srcW;
        const uint8_t* uvRow = uvBase + static_cast<size_t>(sy >> 1u) * srcW;
        uint8_t* dstRow = outBgra.data() + static_cast<size_t>(dy) * dstW * 4u;
        for (uint32_t dx = 0; dx < dstW; ++dx) {
            const uint32_t sx = std::min<uint32_t>(srcW - 1u, (dx * srcW) / dstW);
            const uint32_t uvOff = (sx & ~1u);
            int y = static_cast<int>(yRow[sx]) - 16;
            if (y < 0) y = 0;
            const int u = static_cast<int>(uvRow[uvOff]) - 128;
            const int v = static_cast<int>(uvRow[uvOff + 1u]) - 128;
            const int c = 298 * y;
            uint8_t* px = dstRow + static_cast<size_t>(dx) * 4u;
            px[0] = static_cast<uint8_t>(std::clamp((c + 541 * u + 128) >> 8, 0, 255));
            px[1] = static_cast<uint8_t>(std::clamp((c - 55 * u - 136 * v + 128) >> 8, 0, 255));
            px[2] = static_cast<uint8_t>(std::clamp((c + 459 * v + 128) >> 8, 0, 255));
            px[3] = 255u;
        }
    }
    outW = dstW;
    outH = dstH;
}

// Estimates a smooth remote-to-host clock offset using a 10-second sliding minimum envelope
// so Wi-Fi arrival jitter does not corrupt video PTS, while slewing slowly (<= 1 ms/s) to absorb drift.
class ClockMapper {
public:
    void reset() {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_initialized = false;
        m_offsetUs = 0;
        m_lastMappedUs = 0;
        m_lastUpdateArrivalUs = 0;
        for (auto& b : m_buckets) {
            b.valid = false;
            b.secIndex = -1;
            b.minDiffUs = 0;
        }
    }

    int64_t map_video_pts(uint64_t remotePtsUs, int64_t arrivalHostUs) {
        std::lock_guard<std::mutex> lk(m_mtx);
        const int64_t rawDiff = arrivalHostUs - static_cast<int64_t>(remotePtsUs);
        const int64_t secIdx = arrivalHostUs / 1000000LL;

        if (!m_initialized || std::llabs(rawDiff - m_offsetUs) > 500000LL) {
            m_initialized = true;
            m_offsetUs = rawDiff;
            m_lastUpdateArrivalUs = arrivalHostUs;
            for (auto& b : m_buckets) {
                b.valid = false;
                b.secIndex = -1;
                b.minDiffUs = 0;
            }
            const size_t bi = static_cast<size_t>((secIdx >= 0 ? secIdx : -secIdx) % kBuckets);
            m_buckets[bi] = Bucket{ true, secIdx, rawDiff };
            const int64_t mapped = static_cast<int64_t>(remotePtsUs) + m_offsetUs;
            m_lastMappedUs = (m_lastMappedUs > 0 && mapped <= m_lastMappedUs) ? (m_lastMappedUs + 50LL) : mapped;
            return m_lastMappedUs;
        }

        const size_t bi = static_cast<size_t>((secIdx >= 0 ? secIdx : -secIdx) % kBuckets);
        if (!m_buckets[bi].valid || m_buckets[bi].secIndex != secIdx) {
            m_buckets[bi] = Bucket{ true, secIdx, rawDiff };
        } else if (rawDiff < m_buckets[bi].minDiffUs) {
            m_buckets[bi].minDiffUs = rawDiff;
        }

        bool foundMin = false;
        int64_t windowMin = rawDiff;
        for (const auto& b : m_buckets) {
            if (b.valid && (secIdx - b.secIndex) <= static_cast<int64_t>(kBuckets)) {
                if (!foundMin || b.minDiffUs < windowMin) {
                    windowMin = b.minDiffUs;
                    foundMin = true;
                }
            }
        }

        const int64_t dtUs = std::max<int64_t>(0, arrivalHostUs - m_lastUpdateArrivalUs);
        m_lastUpdateArrivalUs = arrivalHostUs;
        const int64_t maxStepUs = std::max<int64_t>(1LL, dtUs / 1000LL); // 1000 ppm = 1 ms/s
        const int64_t err = windowMin - m_offsetUs;
        if (err > maxStepUs) {
            m_offsetUs += maxStepUs;
        } else if (err < -maxStepUs) {
            m_offsetUs -= maxStepUs;
        } else {
            m_offsetUs = windowMin;
        }

        int64_t mapped = static_cast<int64_t>(remotePtsUs) + m_offsetUs;
        if (mapped <= m_lastMappedUs) {
            mapped = m_lastMappedUs + 50LL;
        }
        m_lastMappedUs = mapped;
        return mapped;
    }

    int64_t map_same_domain_audio_pts(uint64_t remotePtsUs, int64_t arrivalHostUs) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_initialized) {
            return arrivalHostUs;
        }
        const int64_t mapped = static_cast<int64_t>(remotePtsUs) + m_offsetUs;
        if (std::llabs(mapped - arrivalHostUs) > 500000LL) {
            return arrivalHostUs;
        }
        return mapped;
    }

    int64_t current_offset_us() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_offsetUs;
    }

private:
    static constexpr size_t kBuckets = 10u;
    struct Bucket {
        bool valid = false;
        int64_t secIndex = -1;
        int64_t minDiffUs = 0;
    };
    mutable std::mutex m_mtx;
    bool m_initialized = false;
    int64_t m_offsetUs = 0;
    int64_t m_lastMappedUs = 0;
    int64_t m_lastUpdateArrivalUs = 0;
    std::array<Bucket, kBuckets> m_buckets{};
};

// Stores the active stream parameters (SPS/PPS) and the latest GOP starting from the most recent IDR.
class GopCache {
public:
    static constexpr size_t kMaxFrames = 180u;
    static constexpr size_t kMaxBytes = 16u * 1024u * 1024u;

    void set_params(const StreamParams& params) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (params.gen != m_params.gen) {
            m_frames.clear();
            m_totalBytes = 0;
        }
        m_params = params;
    }

    void update_sps_pps(const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!sps.empty()) m_params.sps = sps;
        if (!pps.empty()) m_params.pps = pps;
    }

    void clear() {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_frames.clear();
        m_totalBytes = 0;
    }

    void push_video(const EncodedVideo& au) {
        if (!au.annexb || au.annexb->empty()) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (au.is_key) {
            m_frames.clear();
            m_totalBytes = 0;
        } else if (m_frames.empty()) {
            // Do not cache orphan P-frames without a leading IDR
            return;
        }
        const size_t sz = au.annexb->size();
        if (sz > kMaxBytes) return;
        if (m_frames.size() >= kMaxFrames || m_totalBytes + sz > kMaxBytes) {
            // Exceeded single-GOP cap; wait for next IDR to reset cleanly
            return;
        }
        m_frames.push_back(au);
        m_totalBytes += sz;
    }

    void snapshot(StreamParams& outParams, std::vector<EncodedVideo>& outFrames) const {
        std::lock_guard<std::mutex> lk(m_mtx);
        outParams = m_params;
        outFrames.assign(m_frames.begin(), m_frames.end());
    }

    StreamParams params() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_params;
    }

private:
    mutable std::mutex m_mtx;
    StreamParams m_params;
    std::deque<EncodedVideo> m_frames;
    size_t m_totalBytes = 0;
};

enum class AudioSourceId : uint8_t {
    AuraUnified = 0,   // Phase P3 multiplexed on /xr_view (AudioPlaybackCapture + optional mic)
    AuraLegacyMic = 1, // Phase P2 tapped from /audio KDA1 type=2 (mono)
    PcLoopback = 2,    // Host-owned WASAPI Process Loopback (stereo)
};

// 48kHz stereo jitter buffer with PI-controlled fractional resampling (+/- 300 ppm)
// and smooth silence fill on underruns or >150ms gaps.
class AdaptivePcmSource {
public:
    static constexpr uint32_t kSampleRate = 48000u;
    static constexpr size_t kMaxFrames = 19200u;        // 400ms ring capacity
    static constexpr size_t kTargetDepthFrames = 2880u; // 60ms target jitter cushion
    static constexpr int64_t kGapResetUs = 150000LL;

    void reset() {
        m_ring.clear();
        m_lastPushUs = 0;
        m_readPhase = 0.0;
        m_integralErr = 0.0;
        m_ratio = 1.0;
        m_lastSampleL = 0;
        m_lastSampleR = 0;
        m_wasPlaying = false;
        m_extraDelayFrames = 0;
    }

    void set_extra_delay_ms(int ms) {
        const int clamped = std::clamp(ms, 0, 200);
        m_extraDelayFrames = static_cast<size_t>(clamped) * 48u;
    }

    void push_interleaved_stereo(const int16_t* samples, size_t frameCount, int64_t hostUs) {
        if (!samples || frameCount == 0) return;
        if (m_lastPushUs > 0 && (hostUs - m_lastPushUs) > kGapResetUs) {
            m_ring.clear();
            m_readPhase = 0.0;
            m_integralErr = 0.0;
            m_ratio = 1.0;
        }
        m_lastPushUs = hostUs;
        for (size_t i = 0; i < frameCount; ++i) {
            m_ring.push_back(samples[i * 2u]);
            m_ring.push_back(samples[i * 2u + 1u]);
        }
        trim_excess();
    }

    void push_mono_as_stereo(const int16_t* samples, size_t frameCount, int64_t hostUs) {
        if (!samples || frameCount == 0) return;
        if (m_lastPushUs > 0 && (hostUs - m_lastPushUs) > kGapResetUs) {
            m_ring.clear();
            m_readPhase = 0.0;
            m_integralErr = 0.0;
            m_ratio = 1.0;
        }
        m_lastPushUs = hostUs;
        for (size_t i = 0; i < frameCount; ++i) {
            const int16_t s = samples[i];
            m_ring.push_back(s);
            m_ring.push_back(s);
        }
        trim_excess();
    }

    bool active_within(int64_t hostUs, int64_t windowUs) const {
        return m_lastPushUs > 0 && (hostUs - m_lastPushUs) <= windowUs;
    }

    double current_ratio() const { return m_ratio; }
    size_t buffered_frames() const { return m_ring.size() / 2u; }

    // Pulls exactly outFrames stereo frames into outBuf (adds with fade on underrun/resume).
    // Returns true if real audio samples were mixed.
    bool pull_and_add(float* outBuf, size_t outFrames, int64_t /*nowUs*/) {
        const size_t target = std::min<size_t>(kMaxFrames / 2u, kTargetDepthFrames + m_extraDelayFrames);
        const size_t avail = m_ring.size() / 2u;

        if (!m_wasPlaying) {
            if (avail < target) {
                return false;
            }
            m_wasPlaying = true;
            m_readPhase = 0.0;
            m_integralErr = 0.0;
            m_ratio = 1.0;
        }

        if (avail < outFrames + 2u) {
            // Underrun: short fade-out to silence to prevent click artifacts
            const size_t fade = std::min<size_t>(64u, outFrames);
            for (size_t i = 0; i < fade; ++i) {
                const float g = 1.0f - static_cast<float>(i) / static_cast<float>(fade);
                outBuf[i * 2u] += static_cast<float>(m_lastSampleL) * g;
                outBuf[i * 2u + 1u] += static_cast<float>(m_lastSampleR) * g;
            }
            m_lastSampleL = 0;
            m_lastSampleR = 0;
            m_wasPlaying = false;
            m_readPhase = 0.0;
            return false;
        }

        // PI loop keeps buffer depth centered near target within +/- 300 ppm (imperceptible pitch shift)
        const double err = static_cast<double>(static_cast<int64_t>(avail) - static_cast<int64_t>(target));
        m_integralErr = std::clamp(m_integralErr + err * 1e-8, -0.00025, 0.00025);
        m_ratio = std::clamp(1.0 + err * 2.5e-7 + m_integralErr, 0.9997, 1.0003);

        bool hadSignal = false;
        double phase = m_readPhase;
        for (size_t i = 0; i < outFrames; ++i) {
            const size_t idx = static_cast<size_t>(phase);
            if ((idx + 1u) * 2u + 1u >= m_ring.size()) {
                break;
            }
            const float frac = static_cast<float>(phase - static_cast<double>(idx));
            const float l0 = static_cast<float>(m_ring[idx * 2u]);
            const float r0 = static_cast<float>(m_ring[idx * 2u + 1u]);
            const float l1 = static_cast<float>(m_ring[(idx + 1u) * 2u]);
            const float r1 = static_cast<float>(m_ring[(idx + 1u) * 2u + 1u]);
            const float l = l0 + (l1 - l0) * frac;
            const float r = r0 + (r1 - r0) * frac;
            if (std::fabs(l) > 2.0f || std::fabs(r) > 2.0f) hadSignal = true;
            outBuf[i * 2u] += l;
            outBuf[i * 2u + 1u] += r;
            m_lastSampleL = static_cast<int16_t>(std::clamp(std::lrintf(l), -32768L, 32767L));
            m_lastSampleR = static_cast<int16_t>(std::clamp(std::lrintf(r), -32768L, 32767L));
            phase += m_ratio;
        }

        const size_t consume = std::min<size_t>(static_cast<size_t>(phase), m_ring.size() / 2u);
        if (consume > 0) {
            m_ring.erase(m_ring.begin(), m_ring.begin() + static_cast<std::ptrdiff_t>(consume * 2u));
        }
        m_readPhase = phase - static_cast<double>(consume);
        return hadSignal;
    }

private:
    void trim_excess() {
        const size_t maxSamples = kMaxFrames * 2u;
        if (m_ring.size() > maxSamples) {
            const size_t drop = ((m_ring.size() - maxSamples) + 1u) & ~1u;
            m_ring.erase(m_ring.begin(), m_ring.begin() + static_cast<std::ptrdiff_t>(drop));
        }
    }

    std::deque<int16_t> m_ring;
    int64_t m_lastPushUs = 0;
    double m_readPhase = 0.0;
    double m_integralErr = 0.0;
    double m_ratio = 1.0;
    int16_t m_lastSampleL = 0;
    int16_t m_lastSampleR = 0;
    bool m_wasPlaying = false;
    size_t m_extraDelayFrames = 0;
};

enum AudioChannelIdx : size_t {
    kAudioChAuraApp = 0,
    kAudioChAuraMic = 1,
    kAudioChPcAudio = 2,
    kAudioChannelCount = 3,
};

struct AudioChannelState {
    int volume_pct = 100;   // 0..200 (100 = 0 dB unity, 200 = +6 dB)
    bool muted = false;
    float meter = 0.0f;     // 0.0..1.0 smoothed perceptual dB (-50..0 dBFS)
    float peak_hold = 0.0f; // 0.0..1.0 peak-hold tick
    bool active = false;    // source received samples within last 450ms
};

struct AudioMixerSnapshot {
    std::array<AudioChannelState, kAudioChannelCount> ch{};
    float master_meter = 0.0f;
    float master_peak = 0.0f;
    int av_offset_ms = 40;
};

// Mixes 3 independent 48kHz stereo sources (AURA App, AURA Mic, PC Loopback) on a constant
// 20ms (960-frame) clock with per-channel 0..200% gain, mute toggles, and perceptual dBFS meters.
// Legacy mix modes remain supported for backward compatibility:
//   0=AURA App+Mic (default, echo-safe), 1=AURA App Only, 2=AURA Mic Only, 3=AURA+Mic+PC, 4=Mute
class AudioMixerCore {
public:
    AudioMixerCore() {
        m_volPct[kAudioChAuraApp].store(100, std::memory_order_relaxed);
        m_volPct[kAudioChAuraMic].store(100, std::memory_order_relaxed);
        m_volPct[kAudioChPcAudio].store(100, std::memory_order_relaxed);
        m_muted[kAudioChAuraApp].store(false, std::memory_order_relaxed);
        m_muted[kAudioChAuraMic].store(false, std::memory_order_relaxed);
        m_muted[kAudioChPcAudio].store(true, std::memory_order_relaxed);
    }

    void set_channel_volume(size_t ch, int pct) {
        if (ch >= kAudioChannelCount) return;
        m_volPct[ch].store(std::clamp(pct, 0, 200), std::memory_order_relaxed);
    }

    int channel_volume(size_t ch) const {
        if (ch >= kAudioChannelCount) return 100;
        return m_volPct[ch].load(std::memory_order_relaxed);
    }

    void set_channel_muted(size_t ch, bool muted) {
        if (ch >= kAudioChannelCount) return;
        m_muted[ch].store(muted, std::memory_order_relaxed);
    }

    bool channel_muted(size_t ch) const {
        if (ch >= kAudioChannelCount) return false;
        return m_muted[ch].load(std::memory_order_relaxed);
    }

    void set_mix_mode(int mode) {
        const int clamped = std::clamp(mode, 0, 4);
        const bool mApp = (clamped == 2 || clamped == 4);
        const bool mMic = (clamped == 1 || clamped == 4);
        const bool mPc  = (clamped != 3);
        m_muted[kAudioChAuraApp].store(mApp, std::memory_order_relaxed);
        m_muted[kAudioChAuraMic].store(mMic, std::memory_order_relaxed);
        m_muted[kAudioChPcAudio].store(mPc, std::memory_order_relaxed);
    }

    int mix_mode() const {
        const bool mApp = m_muted[kAudioChAuraApp].load(std::memory_order_relaxed);
        const bool mMic = m_muted[kAudioChAuraMic].load(std::memory_order_relaxed);
        const bool mPc  = m_muted[kAudioChPcAudio].load(std::memory_order_relaxed);
        if (mApp && mMic && mPc) return 4;
        if (!mApp && !mMic && !mPc) return 3;
        if (!mApp && mMic && mPc) return 1;
        if (mApp && !mMic && mPc) return 2;
        return 0;
    }

    void set_av_offset_ms(int ms) {
        const int clamped = std::clamp(ms, -100, 200);
        m_avOffsetMs.store(clamped, std::memory_order_relaxed);
        std::lock_guard<std::mutex> lk(m_mtx);
        const bool unifiedHasMic = (m_lastUnifiedMicUs > 0 && (steady_now_us() - m_lastUnifiedMicUs) <= 250000LL);
        m_auraMic.set_extra_delay_ms(unifiedHasMic ? 0 : std::max(0, clamped));
    }

    int av_offset_ms() const {
        return m_avOffsetMs.load(std::memory_order_relaxed);
    }

    void reset_all() {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_auraApp.reset();
        m_auraMic.reset();
        m_pcLoopback.reset();
        m_lastUnifiedMicUs = 0;
        m_meterSmooth.fill(0.0f);
        m_peakHold.fill(0.0f);
        m_holdTicks.fill(0);
        m_chActive.fill(false);
        m_masterSmooth = 0.0f;
        m_masterPeakHold = 0.0f;
        m_masterHoldTicks = 0;
    }

    void push_aura_unified_pcm(const int16_t* samples, size_t frameCount, uint16_t channels, uint16_t srcMask, int64_t hostUs) {
        if (!samples || frameCount == 0) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (srcMask == 0x0002u) {
            m_lastUnifiedMicUs = hostUs;
            if (channels == 1u) {
                m_auraMic.push_mono_as_stereo(samples, frameCount, hostUs);
            } else {
                m_auraMic.push_interleaved_stereo(samples, frameCount, hostUs);
            }
            return;
        }
        if ((srcMask & 0x0002u) != 0u) {
            m_lastUnifiedMicUs = hostUs;
        }
        if (channels == 1u) {
            m_auraApp.push_mono_as_stereo(samples, frameCount, hostUs);
        } else {
            m_auraApp.push_interleaved_stereo(samples, frameCount, hostUs);
        }
    }

    void push_legacy_mic_mono(const int16_t* samples, size_t frameCount, int64_t hostUs) {
        if (!samples || frameCount == 0) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        // Suppress legacy /audio mic tap when unified /xr_view audio already carries mic samples
        if (is_legacy_mic_suppressed_by_unified(m_lastUnifiedMicUs, hostUs)) {
            return;
        }
        m_auraMic.push_mono_as_stereo(samples, frameCount, hostUs);
    }

    void push_pc_loopback_stereo(const int16_t* samples, size_t frameCount, int64_t hostUs) {
        if (!samples || frameCount == 0) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        m_pcLoopback.push_interleaved_stereo(samples, frameCount, hostUs);
    }

    static float linear_peak_to_db_meter(float peakNorm) {
        if (peakNorm <= 0.0031623f) return 0.0f; // -50 dBFS floor
        const float db = 20.0f * std::log10(std::min(peakNorm, 1.0f));
        return std::clamp((db + 50.0f) / 50.0f, 0.0f, 1.0f);
    }

    bool pop_mixed_20ms(int64_t hostUs, AudioBlock& out, int overrideMixMode = -1) {
        out.host_us = hostUs;
        out.has_signal = false;

        std::array<bool, kAudioChannelCount> chMuted{};
        std::array<float, kAudioChannelCount> chGain{};
        for (size_t c = 0; c < kAudioChannelCount; ++c) {
            chGain[c] = static_cast<float>(m_volPct[c].load(std::memory_order_relaxed)) * 0.01f;
            chMuted[c] = m_muted[c].load(std::memory_order_relaxed);
        }
        if (overrideMixMode >= 0) {
            const int m = std::clamp(overrideMixMode, 0, 4);
            chMuted[kAudioChAuraApp] = (m == 2 || m == 4);
            chMuted[kAudioChAuraMic] = (m == 1 || m == 4);
            chMuted[kAudioChPcAudio] = (m != 3);
        }

        std::array<float, AudioBlock::kFramesPerBlock * 2u> acc{};
        bool anySignal = false;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            const bool unifiedHasMic = is_legacy_mic_suppressed_by_unified(m_lastUnifiedMicUs, hostUs);
            m_auraMic.set_extra_delay_ms(unifiedHasMic ? 0 : std::max(0, m_avOffsetMs.load(std::memory_order_relaxed)));

            AdaptivePcmSource* sources[kAudioChannelCount] = { &m_auraApp, &m_auraMic, &m_pcLoopback };
            std::array<float, AudioBlock::kFramesPerBlock * 2u> chBuf{};
            for (size_t c = 0; c < kAudioChannelCount; ++c) {
                chBuf.fill(0.0f);
                const bool hadRaw = sources[c]->pull_and_add(chBuf.data(), AudioBlock::kFramesPerBlock, hostUs);
                float rawPeak = 0.0f;
                for (float s : chBuf) {
                    const float a = std::fabs(s);
                    if (a > rawPeak) rawPeak = a;
                }
                const float g = chGain[c];
                const float visGain = chMuted[c] ? (g > 0.01f ? g : 1.0f) : g;
                const float visPeakNorm = (rawPeak * visGain) / 32768.0f;
                update_ballistics(linear_peak_to_db_meter(visPeakNorm),
                                  m_meterSmooth[c], m_peakHold[c], m_holdTicks[c]);
                m_chActive[c] = sources[c]->active_within(hostUs, 450000LL);

                if (!chMuted[c] && g > 0.0f) {
                    for (size_t i = 0; i < acc.size(); ++i) {
                        acc[i] += chBuf[i] * g;
                    }
                    if (hadRaw || rawPeak * g > 2.0f) {
                        anySignal = true;
                    }
                }
            }

            // Soft-knee tanh limiter above 28000 prevents clipping when mixing multiple sources
            float masterPeak = 0.0f;
            for (size_t i = 0; i < acc.size(); ++i) {
                float v = acc[i];
                const float av = std::fabs(v);
                if (av > 28000.0f) {
                    const float sgn = (v >= 0.0f) ? 1.0f : -1.0f;
                    v = sgn * (28000.0f + 4767.0f * std::tanh((av - 28000.0f) / 4767.0f));
                }
                const int16_t s16 = static_cast<int16_t>(std::clamp(std::lrintf(v), -32768L, 32767L));
                out.pcm[i] = s16;
                const float as = std::fabs(static_cast<float>(s16));
                if (as > masterPeak) masterPeak = as;
            }
            update_ballistics(linear_peak_to_db_meter(masterPeak / 32768.0f),
                              m_masterSmooth, m_masterPeakHold, m_masterHoldTicks);
        }

        out.has_signal = anySignal;
        return anySignal;
    }

    AudioMixerSnapshot snapshot() const {
        AudioMixerSnapshot snap;
        snap.av_offset_ms = m_avOffsetMs.load(std::memory_order_relaxed);
        std::lock_guard<std::mutex> lk(m_mtx);
        for (size_t c = 0; c < kAudioChannelCount; ++c) {
            snap.ch[c].volume_pct = m_volPct[c].load(std::memory_order_relaxed);
            snap.ch[c].muted = m_muted[c].load(std::memory_order_relaxed);
            snap.ch[c].meter = m_meterSmooth[c];
            snap.ch[c].peak_hold = m_peakHold[c];
            snap.ch[c].active = m_chActive[c];
        }
        snap.master_meter = m_masterSmooth;
        snap.master_peak = m_masterPeakHold;
        return snap;
    }

    static bool is_legacy_mic_suppressed_by_unified(int64_t lastUnifiedMicUs, int64_t nowUs) {
        return lastUnifiedMicUs > 0 && (nowUs - lastUnifiedMicUs) <= 250000LL;
    }

    static void build_streaming_wav_header(uint32_t sampleRate, uint16_t channels, uint8_t out44[44]) {
        const uint32_t byteRate = sampleRate * channels * 2u;
        const uint16_t blockAlign = static_cast<uint16_t>(channels * 2u);
        const uint32_t unknownSize = 0xFFFFFFFFu;
        auto wr32 = [&](size_t off, uint32_t v) {
            out44[off + 0] = static_cast<uint8_t>(v & 0xFFu);
            out44[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
            out44[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
            out44[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
        };
        auto wr16 = [&](size_t off, uint16_t v) {
            out44[off + 0] = static_cast<uint8_t>(v & 0xFFu);
            out44[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        };
        std::memcpy(out44 + 0, "RIFF", 4);
        wr32(4, unknownSize);
        std::memcpy(out44 + 8, "WAVE", 4);
        std::memcpy(out44 + 12, "fmt ", 4);
        wr32(16, 16u);
        wr16(20, 1u); // PCM
        wr16(22, channels);
        wr32(24, sampleRate);
        wr32(28, byteRate);
        wr16(32, blockAlign);
        wr16(34, 16u);
        std::memcpy(out44 + 36, "data", 4);
        wr32(40, unknownSize);
    }

    static void downsample_48k_stereo_to_16k_mono(const AudioBlock& in, int16_t out320[320]) {
        for (size_t i = 0; i < 320u; ++i) {
            int32_t sum = 0;
            for (size_t k = 0; k < 3u; ++k) {
                const size_t fi = (i * 3u + k) * 2u;
                sum += static_cast<int32_t>(in.pcm[fi]) + static_cast<int32_t>(in.pcm[fi + 1u]);
            }
            out320[i] = static_cast<int16_t>(std::clamp(sum / 6, -32768, 32767));
        }
    }

    double legacy_mic_ratio() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_auraMic.current_ratio();
    }

    bool unified_has_recent_mic(int64_t nowUs) const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return is_legacy_mic_suppressed_by_unified(m_lastUnifiedMicUs, nowUs);
    }

private:
    static void update_ballistics(float instMeter, float& smoothMeter, float& peakHold, int& holdTicks) {
        if (instMeter >= smoothMeter) {
            smoothMeter = instMeter;
        } else {
            smoothMeter = std::max(0.0f, smoothMeter - 0.045f);
        }
        if (instMeter >= peakHold) {
            peakHold = instMeter;
            holdTicks = 28;
        } else if (holdTicks > 0) {
            --holdTicks;
        } else {
            peakHold = std::max(smoothMeter, peakHold - 0.025f);
        }
    }

    mutable std::mutex m_mtx;
    std::array<std::atomic<int>, kAudioChannelCount> m_volPct{};
    std::array<std::atomic<bool>, kAudioChannelCount> m_muted{};
    std::atomic<int> m_avOffsetMs{ 40 };
    AdaptivePcmSource m_auraApp;
    AdaptivePcmSource m_auraMic;
    AdaptivePcmSource m_pcLoopback;
    int64_t m_lastUnifiedMicUs = 0;

    std::array<float, kAudioChannelCount> m_meterSmooth{};
    std::array<float, kAudioChannelCount> m_peakHold{};
    std::array<int, kAudioChannelCount> m_holdTicks{};
    std::array<bool, kAudioChannelCount> m_chActive{};
    float m_masterSmooth = 0.0f;
    float m_masterPeakHold = 0.0f;
    int m_masterHoldTicks = 0;
};

// Lightweight 188-byte MPEG-TS muxer (PAT/PMT + H.264 with AUD NAL + ADTS AAC + PCR).
class MpegTsMuxer {
public:
    static constexpr uint16_t kPidPat = 0x0000u;
    static constexpr uint16_t kPidPmt = 0x1000u;
    static constexpr uint16_t kPidVideo = 0x0100u;
    static constexpr uint16_t kPidAudio = 0x0101u;
    static constexpr size_t kTsPacketSize = 188u;

    void reset() {
        m_ccPat = 0;
        m_ccPmt = 0;
        m_ccVideo = 0;
        m_ccAudio = 0;
        m_needDiscontinuity = true;
        m_hasBaseTime = false;
        m_baseHostUs = 0;
    }

    void emit_discontinuity() {
        m_needDiscontinuity = true;
    }

    static uint32_t mpeg2_crc32(const uint8_t* data, size_t len) {
        uint32_t crc = 0xFFFFFFFFu;
        for (size_t i = 0; i < len; ++i) {
            crc ^= static_cast<uint32_t>(data[i]) << 24;
            for (int b = 0; b < 8; ++b) {
                crc = (crc & 0x80000000u) ? ((crc << 1) ^ 0x04C11DB7u) : (crc << 1);
            }
        }
        return crc;
    }

    void emit_pat_pmt(std::vector<uint8_t>& outTs) {
        append_pat(outTs);
        append_pmt(outTs);
    }

    void mux_video_au(
        const uint8_t* annexb,
        size_t len,
        const std::vector<uint8_t>& cachedSps,
        const std::vector<uint8_t>& cachedPps,
        int64_t hostUs,
        bool isKey,
        std::vector<uint8_t>& outTs
    ) {
        if (!annexb || len == 0) return;
        const uint64_t pts90k = to_pts_90k(hostUs);

        if (isKey || m_needDiscontinuity) {
            emit_pat_pmt(outTs);
        }

        // Build PES payload: ensure 6-byte H.264 AUD NAL precedes every AU, and SPS/PPS precede IDR.
        std::vector<uint8_t> es;
        es.reserve(len + cachedSps.size() + cachedPps.size() + 16u);
        if (!annexb_starts_with_aud(annexb, len)) {
            static constexpr uint8_t kAud[6] = { 0x00, 0x00, 0x00, 0x01, 0x09, 0xF0 };
            es.insert(es.end(), kAud, kAud + 6);
        }
        if (isKey && !annexb_contains_sps(annexb, len)) {
            es.insert(es.end(), cachedSps.begin(), cachedSps.end());
            es.insert(es.end(), cachedPps.begin(), cachedPps.end());
        }
        es.insert(es.end(), annexb, annexb + len);

        std::vector<uint8_t> pes;
        build_pes(0xE0u, es.data(), es.size(), pts90k, /*useUnboundedVideoLen=*/true, pes);
        packetize_pes(kPidVideo, m_ccVideo, pes.data(), pes.size(),
                      /*emitPcr=*/true, pts90k * 300ULL, isKey, m_needDiscontinuity, outTs);
        m_needDiscontinuity = false;
    }

    void mux_aac_frame(
        const AacFrame& aac,
        std::vector<uint8_t>& outTs
    ) {
        if (!aac.raw_block || aac.raw_block->empty()) return;
        const uint64_t pts90k = to_pts_90k(aac.host_us);
        uint8_t adts[7]{};
        AacFrame::build_adts_header(aac.raw_block->size(), aac.sample_rate, aac.channels, adts);

        std::vector<uint8_t> es;
        es.reserve(7u + aac.raw_block->size());
        es.insert(es.end(), adts, adts + 7);
        es.insert(es.end(), aac.raw_block->begin(), aac.raw_block->end());

        std::vector<uint8_t> pes;
        build_pes(0xC0u, es.data(), es.size(), pts90k, /*useUnboundedVideoLen=*/false, pes);
        packetize_pes(kPidAudio, m_ccAudio, pes.data(), pes.size(),
                      /*emitPcr=*/false, 0, false, false, outTs);
    }

private:
    uint64_t to_pts_90k(int64_t hostUs) {
        if (!m_hasBaseTime || hostUs < m_baseHostUs) {
            m_hasBaseTime = true;
            m_baseHostUs = hostUs;
        }
        const uint64_t relUs = static_cast<uint64_t>(std::max<int64_t>(0, hostUs - m_baseHostUs));
        // Add small 100ms lead offset so PTS starts comfortably positive for demuxers
        const uint64_t pts = ((relUs + 100000ULL) * 90ULL) / 1000ULL;
        return pts & ((1ULL << 33) - 1ULL);
    }

    void append_pat(std::vector<uint8_t>& outTs) {
        uint8_t pkt[kTsPacketSize];
        std::memset(pkt, 0xFF, sizeof(pkt));
        pkt[0] = 0x47u;
        pkt[1] = 0x40u | static_cast<uint8_t>((kPidPat >> 8) & 0x1Fu);
        pkt[2] = static_cast<uint8_t>(kPidPat & 0xFFu);
        pkt[3] = 0x10u | (m_ccPat++ & 0x0Fu);
        pkt[4] = 0x00u; // pointer_field

        uint8_t* sec = pkt + 5;
        sec[0] = 0x00u; // table_id = PAT
        sec[1] = 0xB0u;
        sec[2] = 0x0Du; // section_length = 13
        sec[3] = 0x00u; sec[4] = 0x01u; // transport_stream_id = 1
        sec[5] = 0xC1u; // version 0, current_next = 1
        sec[6] = 0x00u; // section_number
        sec[7] = 0x00u; // last_section_number
        sec[8] = 0x00u; sec[9] = 0x01u; // program_number = 1
        sec[10] = 0xE0u | static_cast<uint8_t>((kPidPmt >> 8) & 0x1Fu);
        sec[11] = static_cast<uint8_t>(kPidPmt & 0xFFu);
        const uint32_t crc = mpeg2_crc32(sec, 12u);
        sec[12] = static_cast<uint8_t>((crc >> 24) & 0xFFu);
        sec[13] = static_cast<uint8_t>((crc >> 16) & 0xFFu);
        sec[14] = static_cast<uint8_t>((crc >> 8) & 0xFFu);
        sec[15] = static_cast<uint8_t>(crc & 0xFFu);
        outTs.insert(outTs.end(), pkt, pkt + kTsPacketSize);
    }

    void append_pmt(std::vector<uint8_t>& outTs) {
        uint8_t pkt[kTsPacketSize];
        std::memset(pkt, 0xFF, sizeof(pkt));
        pkt[0] = 0x47u;
        pkt[1] = 0x40u | static_cast<uint8_t>((kPidPmt >> 8) & 0x1Fu);
        pkt[2] = static_cast<uint8_t>(kPidPmt & 0xFFu);
        pkt[3] = 0x10u | (m_ccPmt++ & 0x0Fu);
        pkt[4] = 0x00u; // pointer_field

        uint8_t* sec = pkt + 5;
        sec[0] = 0x02u; // table_id = PMT
        sec[1] = 0xB0u;
        sec[2] = 0x17u; // section_length = 23 (9 + 5 + 5 + 4)
        sec[3] = 0x00u; sec[4] = 0x01u; // program_number = 1
        sec[5] = 0xC1u; // version 0, current_next = 1
        sec[6] = 0x00u;
        sec[7] = 0x00u;
        sec[8] = 0xE0u | static_cast<uint8_t>((kPidVideo >> 8) & 0x1Fu);
        sec[9] = static_cast<uint8_t>(kPidVideo & 0xFFu); // PCR PID = video
        sec[10] = 0xF0u; sec[11] = 0x00u; // program_info_length = 0
        // Stream 1: H.264 (0x1B)
        sec[12] = 0x1Bu;
        sec[13] = 0xE0u | static_cast<uint8_t>((kPidVideo >> 8) & 0x1Fu);
        sec[14] = static_cast<uint8_t>(kPidVideo & 0xFFu);
        sec[15] = 0xF0u; sec[16] = 0x00u;
        // Stream 2: ADTS AAC (0x0F)
        sec[17] = 0x0Fu;
        sec[18] = 0xE0u | static_cast<uint8_t>((kPidAudio >> 8) & 0x1Fu);
        sec[19] = static_cast<uint8_t>(kPidAudio & 0xFFu);
        sec[20] = 0xF0u; sec[21] = 0x00u;
        const uint32_t crc = mpeg2_crc32(sec, 22u);
        sec[22] = static_cast<uint8_t>((crc >> 24) & 0xFFu);
        sec[23] = static_cast<uint8_t>((crc >> 16) & 0xFFu);
        sec[24] = static_cast<uint8_t>((crc >> 8) & 0xFFu);
        sec[25] = static_cast<uint8_t>(crc & 0xFFu);
        outTs.insert(outTs.end(), pkt, pkt + kTsPacketSize);
    }

    static void build_pes(
        uint8_t streamId,
        const uint8_t* payload,
        size_t payloadLen,
        uint64_t pts90k,
        bool useUnboundedVideoLen,
        std::vector<uint8_t>& outPes
    ) {
        const size_t totalAfterLen = 3u + 5u + payloadLen;
        const uint16_t pesPacketLen = (useUnboundedVideoLen || totalAfterLen > 0xFFFFu)
            ? 0u
            : static_cast<uint16_t>(totalAfterLen);
        outPes.clear();
        outPes.reserve(14u + payloadLen);
        outPes.push_back(0x00u);
        outPes.push_back(0x00u);
        outPes.push_back(0x01u);
        outPes.push_back(streamId);
        outPes.push_back(static_cast<uint8_t>((pesPacketLen >> 8) & 0xFFu));
        outPes.push_back(static_cast<uint8_t>(pesPacketLen & 0xFFu));
        outPes.push_back(0x80u); // Marker 10
        outPes.push_back(0x80u); // PTS_DTS_flags = 10 (PTS only; B-frames disabled)
        outPes.push_back(0x05u); // PES header data length
        outPes.push_back(static_cast<uint8_t>(0x21u | (((pts90k >> 30) & 0x07u) << 1)));
        outPes.push_back(static_cast<uint8_t>((pts90k >> 22) & 0xFFu));
        outPes.push_back(static_cast<uint8_t>(0x01u | (((pts90k >> 15) & 0x7Fu) << 1)));
        outPes.push_back(static_cast<uint8_t>((pts90k >> 7) & 0xFFu));
        outPes.push_back(static_cast<uint8_t>(0x01u | ((pts90k & 0x7Fu) << 1)));
        outPes.insert(outPes.end(), payload, payload + payloadLen);
    }

    static void packetize_pes(
        uint16_t pid,
        uint8_t& cc,
        const uint8_t* data,
        size_t len,
        bool emitPcr,
        uint64_t pcr27m,
        bool randomAccess,
        bool discontinuity,
        std::vector<uint8_t>& outTs
    ) {
        size_t offset = 0;
        bool first = true;
        while (offset < len) {
            uint8_t pkt[kTsPacketSize];
            pkt[0] = 0x47u;
            pkt[1] = (first ? 0x40u : 0x00u) | static_cast<uint8_t>((pid >> 8) & 0x1Fu);
            pkt[2] = static_cast<uint8_t>(pid & 0xFFu);

            const bool needAfPcr = (first && (emitPcr || randomAccess || discontinuity));
            const size_t minAfBytes = needAfPcr ? (emitPcr ? 8u : 2u) : 0u;
            const size_t maxPayloadWithMinAf = kTsPacketSize - 4u - minAfBytes;
            const size_t remaining = len - offset;

            if (needAfPcr || remaining < 184u) {
                const size_t payloadBytes = std::min(remaining, maxPayloadWithMinAf);
                const size_t afTotal = kTsPacketSize - 4u - payloadBytes; // >= 1
                const size_t afLen = afTotal - 1u;
                pkt[3] = 0x30u | (cc++ & 0x0Fu);
                pkt[4] = static_cast<uint8_t>(afLen);
                size_t p = 5u;
                if (afLen >= 1u) {
                    uint8_t flags = 0x00u;
                    if (first && discontinuity) flags |= 0x80u;
                    if (first && randomAccess) flags |= 0x40u;
                    if (first && emitPcr && afLen >= 7u) flags |= 0x10u;
                    pkt[p++] = flags;
                    if ((flags & 0x10u) != 0u) {
                        const uint64_t pcrBase = (pcr27m / 300ULL) & ((1ULL << 33) - 1ULL);
                        const uint16_t pcrExt = static_cast<uint16_t>(pcr27m % 300ULL);
                        pkt[p++] = static_cast<uint8_t>((pcrBase >> 25) & 0xFFu);
                        pkt[p++] = static_cast<uint8_t>((pcrBase >> 17) & 0xFFu);
                        pkt[p++] = static_cast<uint8_t>((pcrBase >> 9) & 0xFFu);
                        pkt[p++] = static_cast<uint8_t>((pcrBase >> 1) & 0xFFu);
                        pkt[p++] = static_cast<uint8_t>(((pcrBase & 1ULL) << 7) | 0x7Eu | ((pcrExt >> 8) & 0x01u));
                        pkt[p++] = static_cast<uint8_t>(pcrExt & 0xFFu);
                    }
                    while (p < 4u + afTotal) {
                        pkt[p++] = 0xFFu;
                    }
                }
                std::memcpy(pkt + 4u + afTotal, data + offset, payloadBytes);
                offset += payloadBytes;
            } else {
                pkt[3] = 0x10u | (cc++ & 0x0Fu);
                std::memcpy(pkt + 4u, data + offset, 184u);
                offset += 184u;
            }
            outTs.insert(outTs.end(), pkt, pkt + kTsPacketSize);
            first = false;
        }
    }

    uint8_t m_ccPat = 0;
    uint8_t m_ccPmt = 0;
    uint8_t m_ccVideo = 0;
    uint8_t m_ccAudio = 0;
    bool m_needDiscontinuity = true;
    bool m_hasBaseTime = false;
    int64_t m_baseHostUs = 0;
};

struct IMediaSink {
    enum Need : uint8_t {
        Encoded  = 1u << 0,
        RawVideo = 1u << 1,
        Pcm      = 1u << 2,
        Aac      = 1u << 3,
    };
    enum class StartPolicy : uint8_t {
        FromCachedGop,
        NextIdr,
    };

    virtual ~IMediaSink() = default;
    virtual uint8_t needs() const = 0;
    virtual StartPolicy start_policy() const = 0;
    virtual void on_reset(const StreamParams& params) = 0;
    virtual void on_video(const EncodedVideo& au) {}
    virtual void on_raw(const Nv12Frame& frame, int64_t hostUs, uint32_t gen) {}
    virtual void on_audio(const AudioBlock& block) {}
    virtual void on_aac(const AacFrame& frame) {}
};

struct SinkQueuePolicy {
    size_t maxVideoQueue = 120u; // ~2s @ 60fps
    size_t maxRawQueue = 4u;     // Keep preview/AI snappy without ballooning RAM
    size_t maxAudioQueue = 150u; // ~3s @ 20ms blocks
};

// Runs a single IMediaSink on its own dedicated worker thread so slow sinks never block producers.
class SinkRunner {
public:
    SinkRunner(std::shared_ptr<IMediaSink> sink, SinkQueuePolicy policy)
        : m_sink(std::move(sink)), m_policy(policy), m_needs(m_sink->needs()),
          m_waitingForIdr(m_sink->start_policy() == IMediaSink::StartPolicy::NextIdr) {
        m_worker = std::thread([this]() { worker_main(); });
    }

    ~SinkRunner() {
        stop();
    }

    uint8_t needs() const { return m_needs; }
    std::shared_ptr<IMediaSink> sink() const { return m_sink; }

    void stop() {
        if (m_stopped.exchange(true)) return;
        m_cv.notify_all();
        if (m_worker.joinable()) {
            m_worker.join();
        }
    }

    void enqueue_reset(const StreamParams& params) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_stopped.load()) return;
        m_videoQ.clear();
        m_rawQ.clear();
        if (m_sink->start_policy() == IMediaSink::StartPolicy::NextIdr) {
            m_waitingForIdr = true;
        }
        m_events.push_back(Event{ EventType::Reset, params, {}, {}, {}, {} });
        m_cv.notify_one();
    }

    void enqueue_video(const EncodedVideo& au) {
        if ((m_needs & IMediaSink::Encoded) == 0u) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_stopped.load()) return;
        if (m_waitingForIdr) {
            if (!au.is_key) return;
            m_waitingForIdr = false;
        }
        if (m_videoQ.size() >= m_policy.maxVideoQueue) {
            // Overflow: drop video frames for this sink only until next IDR
            m_videoQ.clear();
            m_droppedVideoCount.fetch_add(1u, std::memory_order_relaxed);
            if (!au.is_key) {
                m_waitingForIdr = true;
                return;
            }
        }
        m_videoQ.push_back(au);
        m_cv.notify_one();
    }

    void enqueue_raw(const std::shared_ptr<const Nv12Frame>& frame, int64_t hostUs, uint32_t gen) {
        if ((m_needs & IMediaSink::RawVideo) == 0u || !frame) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_stopped.load()) return;
        while (m_rawQ.size() >= m_policy.maxRawQueue) {
            m_rawQ.pop_front(); // Always keep freshest raw frame
        }
        m_rawQ.push_back(RawItem{ frame, hostUs, gen });
        m_cv.notify_one();
    }

    void enqueue_audio(const AudioBlock& block) {
        if ((m_needs & IMediaSink::Pcm) == 0u) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_stopped.load()) return;
        while (m_audioQ.size() >= m_policy.maxAudioQueue) {
            m_audioQ.pop_front();
        }
        m_audioQ.push_back(block);
        m_cv.notify_one();
    }

    void enqueue_aac(const AacFrame& frame) {
        if ((m_needs & IMediaSink::Aac) == 0u) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_stopped.load()) return;
        while (m_aacQ.size() >= m_policy.maxAudioQueue) {
            m_aacQ.pop_front();
        }
        m_aacQ.push_back(frame);
        m_cv.notify_one();
    }

    uint64_t dropped_video_overflows() const {
        return m_droppedVideoCount.load(std::memory_order_relaxed);
    }

private:
    enum class EventType { Reset };
    struct Event {
        EventType type;
        StreamParams params;
        EncodedVideo video;
        AudioBlock audio;
        AacFrame aac;
        std::shared_ptr<const Nv12Frame> raw;
    };
    struct RawItem {
        std::shared_ptr<const Nv12Frame> frame;
        int64_t hostUs = 0;
        uint32_t gen = 0;
    };

    void worker_main() {
        for (;;) {
            std::deque<Event> evBatch;
            std::deque<EncodedVideo> vBatch;
            std::deque<RawItem> rBatch;
            std::deque<AudioBlock> aBatch;
            std::deque<AacFrame> aacBatch;
            {
                std::unique_lock<std::mutex> lk(m_mtx);
                m_cv.wait(lk, [this]() {
                    return m_stopped.load() || !m_events.empty() || !m_videoQ.empty() ||
                           !m_rawQ.empty() || !m_audioQ.empty() || !m_aacQ.empty();
                });
                if (m_stopped.load() && m_events.empty() && m_videoQ.empty() &&
                    m_rawQ.empty() && m_audioQ.empty() && m_aacQ.empty()) {
                    break;
                }
                evBatch.swap(m_events);
                vBatch.swap(m_videoQ);
                rBatch.swap(m_rawQ);
                aBatch.swap(m_audioQ);
                aacBatch.swap(m_aacQ);
            }

            for (const auto& ev : evBatch) {
                if (ev.type == EventType::Reset) {
                    m_sink->on_reset(ev.params);
                }
            }
            for (const auto& v : vBatch) {
                if (m_stopped.load()) break;
                m_sink->on_video(v);
            }
            for (const auto& r : rBatch) {
                if (m_stopped.load()) break;
                if (r.frame) {
                    m_sink->on_raw(*r.frame, r.hostUs, r.gen);
                }
            }
            for (const auto& a : aBatch) {
                if (m_stopped.load()) break;
                m_sink->on_audio(a);
            }
            for (const auto& aac : aacBatch) {
                if (m_stopped.load()) break;
                m_sink->on_aac(aac);
            }
        }
    }

    std::shared_ptr<IMediaSink> m_sink;
    SinkQueuePolicy m_policy;
    uint8_t m_needs = 0;
    std::atomic<bool> m_stopped{ false };
    std::atomic<uint64_t> m_droppedVideoCount{ 0 };

    std::mutex m_mtx;
    std::condition_variable m_cv;
    bool m_waitingForIdr = false;
    std::deque<Event> m_events;
    std::deque<EncodedVideo> m_videoQ;
    std::deque<RawItem> m_rawQ;
    std::deque<AudioBlock> m_audioQ;
    std::deque<AacFrame> m_aacQ;
    std::thread m_worker;
};

// OS-independent Pub/Sub fan-out hub coordinating sinks, GOP cache, and reference-counted codec demand.
class XrMediaHubCore {
public:
    class SinkHandle {
    public:
        SinkHandle() = default;
        SinkHandle(XrMediaHubCore* hub, uint64_t id) : m_hub(hub), m_id(id) {}
        ~SinkHandle() { reset(); }
        SinkHandle(const SinkHandle&) = delete;
        SinkHandle& operator=(const SinkHandle&) = delete;
        SinkHandle(SinkHandle&& o) noexcept : m_hub(o.m_hub), m_id(o.m_id) {
            o.m_hub = nullptr;
            o.m_id = 0;
        }
        SinkHandle& operator=(SinkHandle&& o) noexcept {
            if (this != &o) {
                reset();
                m_hub = o.m_hub;
                m_id = o.m_id;
                o.m_hub = nullptr;
                o.m_id = 0;
            }
            return *this;
        }
        void reset() {
            if (m_hub && m_id != 0) {
                m_hub->detach(m_id);
                m_hub = nullptr;
                m_id = 0;
            }
        }
        explicit operator bool() const { return m_hub != nullptr && m_id != 0; }
    private:
        XrMediaHubCore* m_hub = nullptr;
        uint64_t m_id = 0;
    };

    void set_on_need_idr_callback(std::function<void()> cb) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_onNeedIdr = std::move(cb);
    }

    SinkHandle attach(std::shared_ptr<IMediaSink> sink, SinkQueuePolicy policy = {}) {
        if (!sink) return {};
        auto runner = std::make_shared<SinkRunner>(std::move(sink), policy);
        const uint8_t needs = runner->needs();
        const bool wantGopBurst = (runner->sink()->start_policy() == IMediaSink::StartPolicy::FromCachedGop);
        const bool wantNextIdr = (runner->sink()->start_policy() == IMediaSink::StartPolicy::NextIdr);

        uint64_t id = 0;
        StreamParams snapParams;
        std::vector<EncodedVideo> snapGop;
        std::function<void()> needIdrCb;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            id = ++m_nextId;
            m_sinks.push_back(Entry{ id, runner });
            recount_needs_locked();
            if (wantGopBurst && ((needs & IMediaSink::Encoded) != 0u || (needs & IMediaSink::RawVideo) != 0u)) {
                m_gop.snapshot(snapParams, snapGop);
            }
            if (wantNextIdr && (needs & IMediaSink::Encoded) != 0u) {
                needIdrCb = m_onNeedIdr;
            }
        }

        if (wantGopBurst && snapParams.gen > 0) {
            runner->enqueue_reset(snapParams);
            if ((needs & IMediaSink::Encoded) != 0u) {
                for (const auto& au : snapGop) {
                    runner->enqueue_video(au);
                }
            }
        }
        if (needIdrCb) {
            needIdrCb();
        }
        return SinkHandle(this, id);
    }

    void detach(uint64_t id) {
        std::shared_ptr<SinkRunner> removed;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            for (auto it = m_sinks.begin(); it != m_sinks.end(); ++it) {
                if (it->id == id) {
                    removed = it->runner;
                    m_sinks.erase(it);
                    break;
                }
            }
            recount_needs_locked();
        }
        if (removed) {
            removed->stop();
        }
    }

    void reset_stream(const StreamParams& params) {
        m_gop.set_params(params);
        std::vector<std::shared_ptr<SinkRunner>> targets;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            for (const auto& e : m_sinks) targets.push_back(e.runner);
        }
        for (auto& r : targets) {
            r->enqueue_reset(params);
        }
    }

    void update_sps_pps(const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) {
        m_gop.update_sps_pps(sps, pps);
    }

    void clear_stream_cache() {
        m_gop.clear();
    }

    void publish_video(const EncodedVideo& au) {
        m_gop.push_video(au);
        std::vector<std::shared_ptr<SinkRunner>> targets;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            for (const auto& e : m_sinks) {
                if ((e.runner->needs() & IMediaSink::Encoded) != 0u) {
                    targets.push_back(e.runner);
                }
            }
        }
        for (auto& r : targets) {
            r->enqueue_video(au);
        }
    }

    void publish_raw(const std::shared_ptr<const Nv12Frame>& frame, int64_t hostUs, uint32_t gen) {
        std::vector<std::shared_ptr<SinkRunner>> targets;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            for (const auto& e : m_sinks) {
                if ((e.runner->needs() & IMediaSink::RawVideo) != 0u) {
                    targets.push_back(e.runner);
                }
            }
        }
        for (auto& r : targets) {
            r->enqueue_raw(frame, hostUs, gen);
        }
    }

    void publish_audio(const AudioBlock& block) {
        std::vector<std::shared_ptr<SinkRunner>> targets;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            for (const auto& e : m_sinks) {
                if ((e.runner->needs() & IMediaSink::Pcm) != 0u) {
                    targets.push_back(e.runner);
                }
            }
        }
        for (auto& r : targets) {
            r->enqueue_audio(block);
        }
    }

    void publish_aac(const AacFrame& frame) {
        std::vector<std::shared_ptr<SinkRunner>> targets;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            for (const auto& e : m_sinks) {
                if ((e.runner->needs() & IMediaSink::Aac) != 0u) {
                    targets.push_back(e.runner);
                }
            }
        }
        for (auto& r : targets) {
            r->enqueue_aac(frame);
        }
    }

    void snapshot_gop(StreamParams& outParams, std::vector<EncodedVideo>& outFrames) const {
        m_gop.snapshot(outParams, outFrames);
    }

    StreamParams stream_params() const {
        return m_gop.params();
    }

    uint32_t raw_video_consumers() const { return m_rawCount.load(std::memory_order_relaxed); }
    uint32_t aac_consumers() const { return m_aacCount.load(std::memory_order_relaxed); }
    uint32_t pcm_consumers() const { return m_pcmCount.load(std::memory_order_relaxed); }
    uint32_t encoded_consumers() const { return m_encCount.load(std::memory_order_relaxed); }

    uint64_t total_sink_overflows() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        uint64_t sum = 0;
        for (const auto& e : m_sinks) sum += e.runner->dropped_video_overflows();
        return sum;
    }

private:
    void recount_needs_locked() {
        uint32_t enc = 0, raw = 0, pcm = 0, aac = 0;
        for (const auto& e : m_sinks) {
            const uint8_t n = e.runner->needs();
            if (n & IMediaSink::Encoded) ++enc;
            if (n & IMediaSink::RawVideo) ++raw;
            if (n & IMediaSink::Pcm) ++pcm;
            if (n & IMediaSink::Aac) ++aac;
        }
        m_encCount.store(enc, std::memory_order_relaxed);
        m_rawCount.store(raw, std::memory_order_relaxed);
        m_pcmCount.store(pcm, std::memory_order_relaxed);
        m_aacCount.store(aac, std::memory_order_relaxed);
    }

    struct Entry {
        uint64_t id = 0;
        std::shared_ptr<SinkRunner> runner;
    };

    mutable std::mutex m_mtx;
    uint64_t m_nextId = 0;
    std::vector<Entry> m_sinks;
    std::function<void()> m_onNeedIdr;
    GopCache m_gop;
    std::atomic<uint32_t> m_encCount{ 0 };
    std::atomic<uint32_t> m_rawCount{ 0 };
    std::atomic<uint32_t> m_pcmCount{ 0 };
    std::atomic<uint32_t> m_aacCount{ 0 };
};

} // namespace desk2xr
