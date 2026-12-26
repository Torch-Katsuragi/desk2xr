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

#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <windows.h>

#include "input_crypto_win.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <mutex>

namespace desk2xr {

struct SocketTcpSnapshot {
    bool valid = false;
    uint32_t rttUs = 0;
    uint32_t minRttUs = 0;
    uint32_t bytesInFlight = 0;
    uint32_t cwnd = 0;
};

inline SocketTcpSnapshot query_socket_tcp_info(SOCKET s) {
    SocketTcpSnapshot snap;
#if defined(SIO_TCP_INFO) && (NTDDI_VERSION >= NTDDI_WIN10_RS2)
    if (s == INVALID_SOCKET) return snap;
    DWORD infoVer = 0;
    TCP_INFO_v0 info{};
    DWORD bytesReturned = 0;
    if (WSAIoctl(s, SIO_TCP_INFO, &infoVer, sizeof(infoVer),
                 &info, sizeof(info), &bytesReturned, nullptr, nullptr) == 0 &&
        bytesReturned >= sizeof(TCP_INFO_v0)) {
        snap.valid = true;
        snap.rttUs = info.RttUs;
        snap.minRttUs = info.MinRttUs;
        snap.bytesInFlight = info.BytesInFlight;
        snap.cwnd = info.Cwnd;
    }
#else
    (void)s;
#endif
    return snap;
}

class StreamAbrController {
public:
    enum Tier : uint8_t {
        TIER_USB = 0,
        TIER_LAN = 1,
        TIER_TAILSCALE_DIRECT = 2,
        TIER_WAN_RELAY = 3,
    };

    StreamAbrController(bool isUsb, uint32_t initBitrate, uint32_t userCeiling, uint8_t initTier, bool isTailscaleIp = false)
        : m_isUsb(isUsb),
          m_isTailscaleIp(isTailscaleIp),
          m_currentBitrate(initBitrate),
          m_estBitrate(initBitrate),
          m_userCeiling(userCeiling),
          m_tier((isTailscaleIp && !isUsb && initTier < TIER_TAILSCALE_DIRECT) ? TIER_TAILSCALE_DIRECT : initTier),
          m_tierAtomic(m_tier),
          m_bitrateAtomic(initBitrate) {
        auto now = std::chrono::steady_clock::now();
        m_lastReconfigAt = now - std::chrono::seconds(1);
        m_lastOveruseAt = now - std::chrono::seconds(2);
        m_lastCutAt = now - std::chrono::seconds(1);
        m_lastGrowAt = now - std::chrono::seconds(1);
    }

    uint8_t current_tier() const { return m_tierAtomic.load(std::memory_order_relaxed); }
    uint32_t current_bitrate() const { return m_bitrateAtomic.load(std::memory_order_relaxed); }

    void on_client_feedback(const D2xFeedbackPayload& fb,
                            std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_lastFb = fb;
        m_hasFb = true;
        m_lastFbAt = now;
    }

    bool should_gate_pre_encode(const SocketTcpSnapshot& tcp, bool forceKeyOrInitial) const {
        if (forceKeyOrInitial || !tcp.valid) return false;
        uint32_t br = m_bitrateAtomic.load(std::memory_order_relaxed);
        uint64_t bdpMs = std::clamp<uint64_t>(static_cast<uint64_t>(tcp.rttUs / 1000u) + 28ULL, 28ULL, 180ULL);
        uint32_t maxInFlight = static_cast<uint32_t>(std::max<uint64_t>(
            131072ULL, (static_cast<uint64_t>(br) / 8ULL) * bdpMs / 1000ULL));
        return tcp.bytesInFlight > maxInFlight;
    }

    bool evaluate_bitrate(
        std::chrono::steady_clock::time_point now,
        const SocketTcpSnapshot& tcp,
        double lastSendMs,
        bool isFg,
        uint32_t multiStreamCapBps,
        uint32_t& outNewBitrate
    ) {
        std::lock_guard<std::mutex> lk(m_mtx);
        uint32_t effectiveCap = std::min(m_userCeiling, multiStreamCapBps);

        if (m_isUsb) {
            m_tier = TIER_USB;
        } else {
            const uint8_t floorTier = m_isTailscaleIp ? TIER_TAILSCALE_DIRECT : TIER_LAN;
            if (tcp.valid && tcp.rttUs > 0) {
                uint32_t baseRtt = (tcp.minRttUs > 0) ? tcp.minRttUs : tcp.rttUs;
                if (m_minRttObservedUs == 0 || baseRtt < m_minRttObservedUs) {
                    m_minRttObservedUs = baseRtt;
                }
                if (tcp.rttUs >= 45000u && baseRtt >= 35000u) {
                    m_tier = TIER_WAN_RELAY;
                    m_lastRelayAt = now;
                } else if (tcp.rttUs < 20000u && (m_tier != TIER_WAN_RELAY || (now - m_lastRelayAt) >= std::chrono::milliseconds(1500))) {
                    m_tier = (m_minRttObservedUs >= 12000u) ? TIER_TAILSCALE_DIRECT : floorTier;
                } else if (m_tier == TIER_LAN && (m_isTailscaleIp || m_minRttObservedUs >= 12000u)) {
                    m_tier = TIER_TAILSCALE_DIRECT;
                }
            }
            if (m_tier < floorTier) {
                m_tier = floorTier;
            }
        }
        m_tierAtomic.store(m_tier, std::memory_order_relaxed);

        uint32_t fgCeiling = m_userCeiling;
        if (m_tier == TIER_WAN_RELAY) {
            fgCeiling = std::min<uint32_t>(m_userCeiling, 18000000u);
        } else if (m_tier == TIER_TAILSCALE_DIRECT) {
            fgCeiling = std::min<uint32_t>(m_userCeiling, 45000000u);
        }
        uint32_t outputCap = std::min(fgCeiling, multiStreamCapBps);

        if (m_isUsb) {
            outNewBitrate = outputCap;
            if (m_estBitrate > fgCeiling) m_estBitrate = fgCeiling;
            bool fgChanged = (isFg != m_lastIsFg);
            m_lastIsFg = isFg;
            bool diffBig = std::abs(static_cast<int64_t>(outNewBitrate) - static_cast<int64_t>(m_currentBitrate)) >
                           static_cast<int64_t>(m_currentBitrate / 10);
            if (!diffBig && !fgChanged) return false;
            if (outNewBitrate == m_currentBitrate) return false;
            m_currentBitrate = outNewBitrate;
            m_bitrateAtomic.store(m_currentBitrate, std::memory_order_relaxed);
            m_lastReconfigAt = now;
            return true;
        }

        bool fbFresh = m_hasFb && (now - m_lastFbAt) < std::chrono::milliseconds(600);
        if (!m_hasFirstEval) {
            m_hasFirstEval = true;
            m_firstEvalAt = now;
        }
        uint32_t minRtt = (tcp.valid && tcp.minRttUs > 0) ? tcp.minRttUs : m_minRttObservedUs;
        // Require >=64KB actually queued in flight before treating an RTT spike as TCP bufferbloat;
        // 20-35ms wireless radio/scan jitter with an empty TCP send pipe (inFlight ~ 0-2KB) is not congestion.
        bool tcpBloat = tcp.valid && minRtt > 0 &&
                        tcp.bytesInFlight >= 65536u &&
                        tcp.rttUs > minRtt + std::max<uint32_t>(20000u, minRtt / 2u);
        bool clientDecBacklog = (m_lastFb.client_flags & 2u) != 0 || m_lastFb.decode_queue_depth >= 4u;
        bool owdOveruse = m_lastFb.owd_slope_us_per_s > 25000;
        if (owdOveruse && !clientDecBacklog && m_tier == TIER_LAN &&
            tcp.valid && tcp.bytesInFlight < 49152u && lastSendMs < 10.0) {
            owdOveruse = (m_lastFb.owd_slope_us_per_s > 120000);
        }
        bool fbOveruse = fbFresh &&
                         (now - m_firstEvalAt) >= std::chrono::milliseconds(450) &&
                         (clientDecBacklog || owdOveruse);
        bool sendSlow = lastSendMs > 30.0;

        if (tcpBloat || fbOveruse || sendSlow) {
            m_lastOveruseAt = now;
            if ((now - m_lastCutAt) >= std::chrono::milliseconds(250)) {
                uint32_t measuredBps = 0;
                if (fbFresh && m_lastFb.interval_ms >= 50u && m_lastFb.rx_bytes_delta > 0u) {
                    measuredBps = static_cast<uint32_t>(
                        (static_cast<uint64_t>(m_lastFb.rx_bytes_delta) * 8000ULL) / m_lastFb.interval_ms);
                }
                uint32_t aimdCut = static_cast<uint32_t>(static_cast<uint64_t>(m_estBitrate) * 82ULL / 100ULL);
                uint32_t targetCut = aimdCut;
                const bool pipeSaturated = sendSlow || (tcp.valid && tcp.bytesInFlight > 131072u);
                if (pipeSaturated && measuredBps > 1500000u) {
                    uint32_t rxCut = static_cast<uint32_t>(static_cast<uint64_t>(measuredBps) * 85ULL / 100ULL);
                    uint32_t minStepCut = static_cast<uint32_t>(static_cast<uint64_t>(m_estBitrate) * 55ULL / 100ULL);
                    targetCut = std::min(aimdCut, std::max(rxCut, minStepCut));
                }
                uint32_t floorBps = (m_tier == TIER_LAN && isFg && !clientDecBacklog && !sendSlow)
                    ? std::min<uint32_t>(12000000u, fgCeiling)
                    : 3000000u;
                m_estBitrate = std::clamp<uint32_t>(targetCut, floorBps, fgCeiling);
                m_lastCutAt = now;
            }
        } else {
            if (m_estBitrate > fgCeiling) {
                m_estBitrate = fgCeiling;
            } else if ((now - m_lastOveruseAt) >= std::chrono::milliseconds(900) &&
                       isFg &&
                       (now - m_lastGrowAt) >= std::chrono::milliseconds(350)) {
                m_estBitrate = std::min<uint32_t>(
                    fgCeiling,
                    static_cast<uint32_t>(static_cast<uint64_t>(m_estBitrate) * 110ULL / 100ULL + 750000ULL)
                );
                m_lastGrowAt = now;
            }
        }

        uint32_t desiredBitrate = std::min(m_estBitrate, outputCap);
        bool fgChanged = (isFg != m_lastIsFg);
        m_lastIsFg = isFg;
        if (!fgChanged && (now - m_lastReconfigAt) < std::chrono::milliseconds(500)) {
            return false;
        }
        bool snapToCeiling = (desiredBitrate == outputCap && m_currentBitrate != outputCap);
        bool snapToFloor = (desiredBitrate == 3000000u && m_currentBitrate != 3000000u);
        bool bigChange = std::abs(static_cast<int64_t>(desiredBitrate) - static_cast<int64_t>(m_currentBitrate)) >=
                         static_cast<int64_t>(std::max<uint32_t>(500000u, m_currentBitrate / 12u));
        if (!bigChange && !snapToCeiling && !snapToFloor && !fgChanged) return false;
        if (desiredBitrate == m_currentBitrate) return false;

        m_currentBitrate = desiredBitrate;
        m_bitrateAtomic.store(m_currentBitrate, std::memory_order_relaxed);
        m_lastReconfigAt = now;
        outNewBitrate = m_currentBitrate;
        return true;
    }

private:
    bool m_isUsb = false;
    bool m_isTailscaleIp = false;
    std::mutex m_mtx;
    uint32_t m_currentBitrate = 50000000u;
    uint32_t m_estBitrate = 50000000u;
    uint32_t m_userCeiling = 50000000u;
    uint8_t m_tier = TIER_LAN;
    uint32_t m_minRttObservedUs = 0;
    D2xFeedbackPayload m_lastFb{};
    bool m_hasFb = false;
    bool m_hasFirstEval = false;
    bool m_lastIsFg = true;
    std::chrono::steady_clock::time_point m_firstEvalAt{};
    std::chrono::steady_clock::time_point m_lastFbAt{};
    std::chrono::steady_clock::time_point m_lastReconfigAt{};
    std::chrono::steady_clock::time_point m_lastOveruseAt{};
    std::chrono::steady_clock::time_point m_lastCutAt{};
    std::chrono::steady_clock::time_point m_lastGrowAt{};
    std::chrono::steady_clock::time_point m_lastRelayAt{};
    std::atomic<uint8_t> m_tierAtomic{ TIER_LAN };
    std::atomic<uint32_t> m_bitrateAtomic{ 50000000u };
};

class StillnessPolishController {
public:
    static constexpr int64_t kPolishDelayFastMs          = 350;
    static constexpr int64_t kPolishDelayWanMs           = 400;
    static constexpr int64_t kKeepaliveIntervalMs        = 1800;
    static constexpr uint32_t kSkipPolishBitrateThresh   = 20000000u; // 20 Mbps+ LAN/USB already sharp

    enum class IdleAction : uint8_t {
        Wait = 0,
        SendPolishFrame = 1,
        SendKeepalive = 2,
    };

    void reset(std::chrono::steady_clock::time_point now, bool /*isNvenc*/) {
        m_lastMotionTp = now;
        m_lastPolishTp = now;
        m_lastSocketWriteTp = now;
        m_polishRemaining = 1u;
        m_deepIdle = false;
    }

    void on_motion(std::chrono::steady_clock::time_point now, bool /*isNvenc*/) {
        m_lastMotionTp = now;
        m_polishRemaining = 1u;
        m_deepIdle = false;
    }

    void note_socket_write(std::chrono::steady_clock::time_point now) {
        m_lastSocketWriteTp = now;
    }

    bool is_deep_idle() const { return m_deepIdle; }
    uint8_t polish_remaining() const { return m_polishRemaining; }

    IdleAction evaluate_idle(
        std::chrono::steady_clock::time_point now,
        uint8_t abrTier,
        bool isNvenc,
        uint32_t effectiveBitrateBps = 0
    ) {
        const int64_t delayMs = (abrTier >= StreamAbrController::TIER_TAILSCALE_DIRECT)
            ? kPolishDelayWanMs
            : kPolishDelayFastMs;
        if (m_polishRemaining > 0u) {
            if ((now - m_lastMotionTp) < std::chrono::milliseconds(delayMs)) {
                return IdleAction::Wait;
            }
            m_polishRemaining = 0u;
            m_lastPolishTp = now;
            m_deepIdle = true;
            // At >=20 Mbps (LAN/USB), frames are already sharp; skip polish and go straight to 0 Mbps idle.
            if (effectiveBitrateBps >= kSkipPolishBitrateThresh) {
                if ((now - m_lastSocketWriteTp) >= std::chrono::milliseconds(kKeepaliveIntervalMs)) {
                    return IdleAction::SendKeepalive;
                }
                return IdleAction::Wait;
            }
            return IdleAction::SendPolishFrame;
        }
        m_deepIdle = true;
        if ((now - m_lastSocketWriteTp) >= std::chrono::milliseconds(kKeepaliveIntervalMs)) {
            return IdleAction::SendKeepalive;
        }
        return IdleAction::Wait;
    }

private:
    std::chrono::steady_clock::time_point m_lastMotionTp{};
    std::chrono::steady_clock::time_point m_lastPolishTp{};
    std::chrono::steady_clock::time_point m_lastSocketWriteTp{};
    uint8_t m_polishRemaining = 1u;
    bool m_deepIdle = false;
};

} // namespace desk2xr
