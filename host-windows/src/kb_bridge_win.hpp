#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000006
#endif

#include <winsock2.h>
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <imm.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "input.hpp"
#include "uiaccess_input_hook_win.hpp"
#include "i18n_win.hpp"
#include "logger_win.hpp"
#include "uhid_adb_win.hpp"
#include "qos_win.hpp"

namespace desk2xr {

constexpr uint32_t KDK1_MAGIC = 0x4B444B31u; // 'KDK1'
constexpr uint16_t KDK_CMD_HEARTBEAT        = 1;
constexpr uint16_t KDK_CMD_COMMIT_TEXT      = 2;
constexpr uint16_t KDK_CMD_COMPOSING_TEXT   = 3;
constexpr uint16_t KDK_CMD_KEY_ACTION       = 4;
constexpr uint16_t KDK_CMD_HOST_STOPPED     = 5;
constexpr uint16_t KDK_CMD_CLIENT_STOP      = 6;
constexpr uint16_t KDK_CMD_SET_PC_CLIPBOARD = 7;
constexpr uint16_t KDK_CMD_EDITOR_STATE     = 8;
constexpr uint16_t KDK_CMD_BRIDGE_CAPS      = 9;
constexpr uint16_t KDK_CMD_RAW_KEY           = 10;
constexpr uint16_t KDK_CMD_RAW_MOUSE_DELTA   = 11;
constexpr uint16_t KDK_CMD_CLIPBOARD_CHANGED = 12;
constexpr uint16_t KDK_CMD_SUMMON_LAUNCHER   = 13;
constexpr uint16_t KDK_CMD_SET_SENSITIVITY   = 14;
constexpr uint16_t KDK_CMD_OPEN_AURA_VOICE   = 15;
constexpr uint16_t KDK_CMD_SET_WIN_H_HOOK    = 16;
constexpr uint16_t KDK_CMD_REMOTE_MOUSE_REL  = 17;

constexpr uint16_t KDK_EDITOR_FLAG_ACTIVE               = 0x0001u;
constexpr uint16_t KDK_EDITOR_FLAG_EXTERNAL_WINDOW      = 0x0002u;
constexpr uint16_t KDK_EDITOR_FLAG_REMOTE_STREAM        = 0x0004u;
constexpr uint16_t KDK_EDITOR_FLAG_REMOTE_CURSOR_LOCKED = 0x0008u;
constexpr uint16_t KDK_EDITOR_FLAG_LAUNCHER_LOCAL_PASS  = 0x0010u;
constexpr uint16_t KDK_EDITOR_FLAG_LAUNCHER_PARK_SHELL        = 0x0020u;
constexpr uint16_t KDK_EDITOR_FLAG_VR_LOCAL_MOUSE_PASSTHROUGH = 0x0040u;

constexpr uint16_t KDK_MOD_SHIFT = 0x0100u;
constexpr uint16_t KDK_MOD_CTRL  = 0x0200u;
constexpr uint16_t KDK_MOD_ALT   = 0x0400u;

constexpr uint16_t KDK_ACT_BACKSPACE  = 1;
constexpr uint16_t KDK_ACT_DELETE     = 2;
constexpr uint16_t KDK_ACT_ENTER      = 3;
constexpr uint16_t KDK_ACT_TAB        = 4;
constexpr uint16_t KDK_ACT_ESCAPE     = 5;
constexpr uint16_t KDK_ACT_LEFT       = 6;
constexpr uint16_t KDK_ACT_RIGHT      = 7;
constexpr uint16_t KDK_ACT_UP         = 8;
constexpr uint16_t KDK_ACT_DOWN       = 9;
constexpr uint16_t KDK_ACT_HOME       = 10;
constexpr uint16_t KDK_ACT_END        = 11;
constexpr uint16_t KDK_ACT_PAGE_UP    = 12;
constexpr uint16_t KDK_ACT_PAGE_DOWN  = 13;
constexpr uint16_t KDK_ACT_SELECT_ALL = 20;
constexpr uint16_t KDK_ACT_CUT        = 21;
constexpr uint16_t KDK_ACT_COPY       = 22;
constexpr uint16_t KDK_ACT_PASTE      = 23;
constexpr uint16_t KDK_ACT_UNDO       = 24;
constexpr uint16_t KDK_ACT_REDO       = 25;

#pragma pack(push, 1)
struct KdkHeader {
    uint32_t magic;
    uint16_t cmd;
    uint16_t arg1;
    uint32_t payloadLen;
};
#pragma pack(pop)

static_assert(sizeof(KdkHeader) == 12, "KdkHeader must be 12 bytes");

inline std::vector<uint8_t> serialize_kdk_packet(uint16_t cmd, uint16_t arg1, const std::string& payload) {
    KdkHeader hdr{};
    hdr.magic = KDK1_MAGIC;
    hdr.cmd = cmd;
    hdr.arg1 = arg1;
    hdr.payloadLen = static_cast<uint32_t>(std::min<size_t>(payload.size(), 65536));
    std::vector<uint8_t> buf(sizeof(KdkHeader) + hdr.payloadLen);
    std::memcpy(buf.data(), &hdr, sizeof(KdkHeader));
    if (hdr.payloadLen > 0) {
        std::memcpy(buf.data() + sizeof(KdkHeader), payload.data(), hdr.payloadLen);
    }
    return buf;
}

inline bool parse_kdk_header(const uint8_t* bytes, size_t len, KdkHeader& outHdr) {
    if (!bytes || len < sizeof(KdkHeader)) return false;
    std::memcpy(&outHdr, bytes, sizeof(KdkHeader));
    if (outHdr.magic != KDK1_MAGIC) return false;
    if (outHdr.payloadLen > 65536u) return false;
    return true;
}

// Scales raw Win32 mouse sensor counts linearly with sub-pixel remainder accumulation.
// Note: WM_INPUT reads raw unscaled hardware counts (bypassing Windows SPI_GETMOUSESPEED), and Android's
// CursorInputMapper applies its own native 1.0x->3.0x VelocityControl ballistics across AURA's spatial viewport.
// A pure 1.5x linear baseline at 100% gives comfortable XR multi-window reach without double-acceleration distortion,
// while the AURA Mouse Speed slider (50%-250%) scales linearly (e.g. ~67% = raw 1.0x AURA USB mouse, 100% = 1.5x).
inline void scale_uhid_mouse_delta(
    int rawDx,
    int rawDy,
    double dtMs,
    int mousePct,
    double& remX,
    double& remY,
    int& outDx,
    int& outDy
) {
    (void)dtMs;
    if (rawDx == 0 && rawDy == 0) {
        outDx = 0;
        outDy = 0;
        return;
    }
    int clampedPct = std::clamp(mousePct, 25, 400);
    double baseGain = 1.5 * (static_cast<double>(clampedPct) / 100.0);
    remX += static_cast<double>(rawDx) * baseGain;
    remY += static_cast<double>(rawDy) * baseGain;
    outDx = static_cast<int>(std::trunc(remX));
    outDy = static_cast<int>(std::trunc(remY));
    remX -= static_cast<double>(outDx);
    remY -= static_cast<double>(outDy);
}

// Preserves crisp 1-click notches while damping consecutive wheel bursts before Android's velocity gain.
inline int accumulate_uhid_wheel_steps(
    int rawWheelDelta,
    int64_t nowMs,
    int wheelPct,
    double& accum,
    int64_t& lastInputMs
) {
    if (rawWheelDelta == 0) return 0;
    int clampedPct = std::clamp(wheelPct, 25, 300);
    if ((rawWheelDelta > 0 && accum < 0.0) ||
        (rawWheelDelta < 0 && accum > 0.0) ||
        (lastInputMs > 0 && (nowMs - lastInputMs) > 280)) {
        accum = 0.0;
    }
    bool freshClick = (lastInputMs <= 0 || (nowMs - lastInputMs) > 180);
    lastInputMs = nowMs;
    double userScale = static_cast<double>(clampedPct) / 100.0;
    double factor = userScale * (freshClick ? 1.0 : 0.55);
    accum += static_cast<double>(rawWheelDelta) * factor;
    int steps = static_cast<int>(std::trunc(accum / 120.0));
    accum -= static_cast<double>(steps) * 120.0;
    return steps;
}

// Scales raw 1:1 hardware sensor counts for direct FPS relative mouse forwarding without UHID 1.5x boost.
inline void scale_raw_fps_mouse_delta(
    int rawDx,
    int rawDy,
    int mousePct,
    double& remX,
    double& remY,
    int& outDx,
    int& outDy
) {
    if (rawDx == 0 && rawDy == 0) {
        outDx = 0;
        outDy = 0;
        return;
    }
    int clampedPct = std::clamp(mousePct, 25, 400);
    if (clampedPct == 100) {
        outDx = std::clamp(rawDx, -16384, 16384);
        outDy = std::clamp(rawDy, -16384, 16384);
        return;
    }
    double gain = static_cast<double>(clampedPct) / 100.0;
    remX += static_cast<double>(rawDx) * gain;
    remY += static_cast<double>(rawDy) * gain;
    outDx = std::clamp(static_cast<int>(std::trunc(remX)), -16384, 16384);
    outDy = std::clamp(static_cast<int>(std::trunc(remY)), -16384, 16384);
    remX -= static_cast<double>(outDx);
    remY -= static_cast<double>(outDy);
}

inline int accumulate_raw_fps_wheel_steps(
    int rawWheelDelta,
    int wheelPct,
    double& accum
) {
    if (rawWheelDelta == 0) return 0;
    int clampedPct = std::clamp(wheelPct, 25, 300);
    if ((rawWheelDelta > 0 && accum < 0.0) || (rawWheelDelta < 0 && accum > 0.0)) {
        accum = 0.0;
    }
    accum += static_cast<double>(rawWheelDelta) * (static_cast<double>(clampedPct) / 100.0);
    int steps = std::clamp(static_cast<int>(std::trunc(accum / 120.0)), -120, 120);
    accum -= static_cast<double>(steps) * 120.0;
    return steps;
}

inline std::string encode_kdk_remote_mouse_rel_payload(int dx, int dy, int wheelSteps, int hwheelSteps) {
    int16_t sdx = static_cast<int16_t>(std::clamp(dx, -16384, 16384));
    int16_t sdy = static_cast<int16_t>(std::clamp(dy, -16384, 16384));
    int8_t sw = static_cast<int8_t>(std::clamp(wheelSteps, -120, 120));
    int8_t shw = static_cast<int8_t>(std::clamp(hwheelSteps, -120, 120));
    char buf[6] = {
        static_cast<char>(static_cast<uint16_t>(sdx) & 0xFFu),
        static_cast<char>((static_cast<uint16_t>(sdx) >> 8) & 0xFFu),
        static_cast<char>(static_cast<uint16_t>(sdy) & 0xFFu),
        static_cast<char>((static_cast<uint16_t>(sdy) >> 8) & 0xFFu),
        static_cast<char>(static_cast<uint8_t>(sw)),
        static_cast<char>(static_cast<uint8_t>(shw)),
    };
    return std::string(buf, sizeof(buf));
}

inline bool decode_kdk_remote_mouse_rel_payload(
    const std::string& payload,
    int16_t& outDx,
    int16_t& outDy,
    int8_t& outWheelSteps,
    int8_t& outHwheelSteps
) {
    if (payload.size() < 6) return false;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(payload.data());
    outDx = static_cast<int16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
    outDy = static_cast<int16_t>(static_cast<uint16_t>(p[2]) | (static_cast<uint16_t>(p[3]) << 8));
    outWheelSteps = static_cast<int8_t>(p[4]);
    outHwheelSteps = static_cast<int8_t>(p[5]);
    return true;
}

inline bool test_kdk_protocol_roundtrip() {
    const std::string sample = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9EIME\xF0\x9F\x8E\xAE";
    auto pkt = serialize_kdk_packet(KDK_CMD_COMMIT_TEXT, KDK_ACT_PASTE | KDK_MOD_CTRL, sample);
    if (pkt.size() != sizeof(KdkHeader) + sample.size()) return false;
    KdkHeader hdr{};
    if (!parse_kdk_header(pkt.data(), pkt.size(), hdr)) return false;
    if (hdr.magic != KDK1_MAGIC || hdr.cmd != KDK_CMD_COMMIT_TEXT) return false;
    if (hdr.arg1 != (KDK_ACT_PASTE | KDK_MOD_CTRL) || hdr.payloadLen != sample.size()) return false;
    std::string decoded(reinterpret_cast<const char*>(pkt.data() + sizeof(KdkHeader)), hdr.payloadLen);
    if (decoded != sample) return false;

    auto edPkt = serialize_kdk_packet(KDK_CMD_EDITOR_STATE, KDK_EDITOR_FLAG_ACTIVE | KDK_EDITOR_FLAG_EXTERNAL_WINDOW | KDK_EDITOR_FLAG_REMOTE_STREAM | KDK_EDITOR_FLAG_VR_LOCAL_MOUSE_PASSTHROUGH, "");
    if (edPkt.size() != sizeof(KdkHeader)) return false;
    KdkHeader edHdr{};
    if (!parse_kdk_header(edPkt.data(), edPkt.size(), edHdr)) return false;
    if (edHdr.cmd != KDK_CMD_EDITOR_STATE ||
        edHdr.arg1 != (KDK_EDITOR_FLAG_ACTIVE | KDK_EDITOR_FLAG_EXTERNAL_WINDOW | KDK_EDITOR_FLAG_REMOTE_STREAM | KDK_EDITOR_FLAG_VR_LOCAL_MOUSE_PASSTHROUGH) ||
        edHdr.payloadLen != 0) {
        return false;
    }
    const std::string rawSc("\x1A\x00", 2);
    auto rkPkt = serialize_kdk_packet(KDK_CMD_RAW_KEY, 0x01C0u, rawSc);
    KdkHeader rkHdr{};
    if (!parse_kdk_header(rkPkt.data(), rkPkt.size(), rkHdr)) return false;
    if (rkHdr.cmd != KDK_CMD_RAW_KEY || rkHdr.arg1 != 0x01C0u || rkHdr.payloadLen != 2 ||
        static_cast<uint8_t>(rkPkt[sizeof(KdkHeader)]) != 0x1Au) {
        return false;
    }
    auto ccPkt = serialize_kdk_packet(KDK_CMD_CLIPBOARD_CHANGED, 0, "image:0123456789abcdef");
    KdkHeader ccHdr{};
    if (!parse_kdk_header(ccPkt.data(), ccPkt.size(), ccHdr)) return false;
    if (ccHdr.cmd != KDK_CMD_CLIPBOARD_CHANGED || ccHdr.payloadLen != 22) return false;
    auto sumPkt = serialize_kdk_packet(KDK_CMD_SUMMON_LAUNCHER, 0, "");
    KdkHeader sumHdr{};
    if (!parse_kdk_header(sumPkt.data(), sumPkt.size(), sumHdr)) return false;
    if (sumHdr.cmd != KDK_CMD_SUMMON_LAUNCHER || sumHdr.payloadLen != 0) return false;

    const std::string sensPayload("\x96\x00\x4B\x00", 4); // mouse=150, wheel=75 LE
    auto sensPkt = serialize_kdk_packet(KDK_CMD_SET_SENSITIVITY, 0, sensPayload);
    KdkHeader sensHdr{};
    if (!parse_kdk_header(sensPkt.data(), sensPkt.size(), sensHdr)) return false;
    if (sensHdr.cmd != KDK_CMD_SET_SENSITIVITY || sensHdr.payloadLen != 4) return false;

    auto voicePkt = serialize_kdk_packet(KDK_CMD_OPEN_AURA_VOICE, 0, "");
    KdkHeader voiceHdr{};
    if (!parse_kdk_header(voicePkt.data(), voicePkt.size(), voiceHdr)) return false;
    if (voiceHdr.cmd != KDK_CMD_OPEN_AURA_VOICE || voiceHdr.payloadLen != 0) return false;

    auto whPkt = serialize_kdk_packet(KDK_CMD_SET_WIN_H_HOOK, 1, "");
    KdkHeader whHdr{};
    if (!parse_kdk_header(whPkt.data(), whPkt.size(), whHdr)) return false;
    if (whHdr.cmd != KDK_CMD_SET_WIN_H_HOOK || whHdr.arg1 != 1) return false;

    double remX = 0.0, remY = 0.0;
    int outDx = 0, outDy = 0;
    int sum100 = 0;
    for (int i = 0; i < 2; ++i) {
        scale_uhid_mouse_delta(1, 0, 8.0, 100, remX, remY, outDx, outDy);
        sum100 += outDx;
    }
    if (sum100 != 3 || outDy != 0) return false; // 2 * 1.5 = 3.0 -> 1 + 2 = 3 counts preserved via sub-pixel remainder
    remX = 0.0; remY = 0.0;
    scale_uhid_mouse_delta(1, 0, 8.0, 25, remX, remY, outDx, outDy);
    if (outDx != 0) return false;
    scale_uhid_mouse_delta(2, 0, 8.0, 25, remX, remY, outDx, outDy);
    if (outDx != 1) return false; // 3 * (1.5 * 0.25) = 1.125 -> 1

    double wAccum = 0.0;
    int64_t lastWMs = 0;
    if (accumulate_uhid_wheel_steps(120, 1000, 100, wAccum, lastWMs) != 1) return false;
    if (accumulate_uhid_wheel_steps(120, 1020, 100, wAccum, lastWMs) != 0) return false;
    if (accumulate_uhid_wheel_steps(120, 1040, 100, wAccum, lastWMs) != 1) return false;
    if (accumulate_uhid_wheel_steps(-120, 1060, 100, wAccum, lastWMs) != 0 || wAccum >= 0.0) return false;

    // Extreme sensitivity values must clamp cleanly without overflow
    remX = 0.0; remY = 0.0;
    scale_uhid_mouse_delta(3, 0, 8.0, 5, remX, remY, outDx, outDy);
    if (outDx != 1 || outDy != 0) return false;
    remX = 0.0; remY = 0.0;
    scale_uhid_mouse_delta(1, 0, 8.0, 999, remX, remY, outDx, outDy);
    if (outDx != 6 || outDy != 0) return false; // clamps to 400%: 1 * 1.5 * 4.0 = 6.0 -> 6
    wAccum = 0.0; lastWMs = 0;
    if (accumulate_uhid_wheel_steps(120, 2000, 5, wAccum, lastWMs) != 0) return false;
    if (accumulate_uhid_wheel_steps(120, 2500, 999, wAccum, lastWMs) != 3) return false;

    // UHID wheel 45ms single-tick pacer & immediate sign-reversal reset
    int pW = 0, pHw = 0, outW = 0, outHw = 0;
    uint64_t lastTick = 0;
    queue_uhid_wheel_delta(pW, 8); // clamps to +5
    if (pW != 5) return false;
    if (!step_uhid_wheel_pacer(pW, pHw, 1000u, lastTick, outW, outHw, 45u) || outW != 1 || pW != 4) return false;
    if (step_uhid_wheel_pacer(pW, pHw, 1020u, lastTick, outW, outHw, 45u) || outW != 0 || pW != 4) return false;
    if (!step_uhid_wheel_pacer(pW, pHw, 1045u, lastTick, outW, outHw, 45u) || outW != 1 || pW != 3) return false;
    queue_uhid_wheel_delta(pW, -2); // cancels +3 backlog immediately and switches to -2
    if (pW != -2) return false;
    if (!step_uhid_wheel_pacer(pW, pHw, 1090u, lastTick, outW, outHw, 45u) || outW != -1 || pW != -1) return false;
    return true;
}

class AsyncKdkPacketSender {
public:
    AsyncKdkPacketSender() = default;
    ~AsyncKdkPacketSender() {
        stop();
    }

    AsyncKdkPacketSender(const AsyncKdkPacketSender&) = delete;
    AsyncKdkPacketSender& operator=(const AsyncKdkPacketSender&) = delete;

    void start(SOCKET sock, std::atomic<bool>& alive) {
        stop();
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_sock = sock;
            m_alivePtr = &alive;
            m_queue.clear();
            m_sendingNow = false;
            m_running = true;
        }
        m_worker = std::thread([this]() { worker_loop(); });
    }

    bool enqueue(uint16_t cmd, uint16_t arg1 = 0, const std::string& payload = {}) {
        const bool droppable = (cmd == KDK_CMD_HEARTBEAT || cmd == KDK_CMD_RAW_MOUSE_DELTA);
        std::vector<uint8_t> pkt = serialize_kdk_packet(cmd, arg1, payload);
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (!m_running || (m_alivePtr && !m_alivePtr->load(std::memory_order_relaxed))) {
                return false;
            }
            if (m_queue.size() >= 512) {
                for (auto it = m_queue.begin(); it != m_queue.end(); ++it) {
                    if (it->droppable) {
                        m_queue.erase(it);
                        break;
                    }
                }
            }
            if (m_queue.size() >= 2048) {
                if (m_alivePtr) {
                    m_alivePtr->store(false);
                }
                return false;
            }
            m_queue.push_back(Item{ std::move(pkt), droppable });
        }
        m_cv.notify_one();
        return true;
    }

    void flush_short(DWORD maxWaitMs = 60) {
        std::unique_lock<std::mutex> lk(m_mtx);
        m_drainedCv.wait_for(lk, std::chrono::milliseconds(maxWaitMs), [this]() {
            return (!m_running && !m_sendingNow) || (m_queue.empty() && !m_sendingNow);
        });
    }

    void stop() {
        std::thread workerToJoin;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (!m_running && !m_worker.joinable()) {
                m_queue.clear();
                m_sock = INVALID_SOCKET;
                m_alivePtr = nullptr;
                return;
            }
            m_running = false;
            workerToJoin = std::move(m_worker);
        }
        m_cv.notify_all();
        if (workerToJoin.joinable()) {
            workerToJoin.join();
        }
        std::lock_guard<std::mutex> lk(m_mtx);
        m_queue.clear();
        m_sendingNow = false;
        m_sock = INVALID_SOCKET;
        m_alivePtr = nullptr;
        m_drainedCv.notify_all();
    }

private:
    struct Item {
        std::vector<uint8_t> bytes;
        bool droppable = false;
    };

    void worker_loop() {
        ScopedThreadQoS workerQos(THREAD_PRIORITY_HIGHEST);
        std::vector<uint8_t> batch;
        batch.reserve(16384);
        while (true) {
            SOCKET s = INVALID_SOCKET;
            std::atomic<bool>* alivePtr = nullptr;
            batch.clear();
            {
                std::unique_lock<std::mutex> lk(m_mtx);
                m_cv.wait(lk, [this]() { return !m_running || !m_queue.empty(); });
                if (!m_running && m_queue.empty()) {
                    m_drainedCv.notify_all();
                    break;
                }
                while (!m_queue.empty()) {
                    Item& front = m_queue.front();
                    if (!batch.empty() && batch.size() + front.bytes.size() > 16384) {
                        break;
                    }
                    batch.insert(batch.end(), front.bytes.begin(), front.bytes.end());
                    m_queue.pop_front();
                }
                s = m_sock;
                alivePtr = m_alivePtr;
                m_sendingNow = true;
            }
            bool sendFailed = (s == INVALID_SOCKET);
            size_t off = 0;
            while (!sendFailed && off < batch.size()) {
                int n = send(
                    s,
                    reinterpret_cast<const char*>(batch.data() + off),
                    static_cast<int>(batch.size() - off),
                    0
                );
                if (n <= 0) {
                    sendFailed = true;
                    break;
                }
                off += static_cast<size_t>(n);
            }
            {
                std::lock_guard<std::mutex> lk(m_mtx);
                m_sendingNow = false;
                if (sendFailed) {
                    if (alivePtr) {
                        alivePtr->store(false);
                    }
                    m_queue.clear();
                    m_running = false;
                    m_drainedCv.notify_all();
                    break;
                }
                if (m_queue.empty()) {
                    m_drainedCv.notify_all();
                }
            }
        }
    }

    SOCKET m_sock = INVALID_SOCKET;
    std::atomic<bool>* m_alivePtr = nullptr;
    bool m_running = false;
    bool m_sendingNow = false;
    std::mutex m_mtx;
    std::condition_variable m_cv;
    std::condition_variable m_drainedCv;
    std::deque<Item> m_queue;
    std::thread m_worker;
};

class PcKeyboardBridgeSession {
public:
    static constexpr UINT WM_BRIDGE_HOST_STOP      = WM_APP + 1;
    static constexpr UINT WM_BRIDGE_EDITOR_CHANGED = WM_APP + 3;
    static constexpr UINT WM_BRIDGE_CLIP_CHANGED   = WM_APP + 6;

    static void set_host_gui_window(HWND guiHwnd, HWND stopBtnHwnd, UINT notifyMsg) {
        host_gui_hwnd().store(guiHwnd, std::memory_order_relaxed);
        host_gui_stop_btn().store(stopBtnHwnd, std::memory_order_relaxed);
        std::lock_guard<std::mutex> lk(active_mutex());
        host_gui_notify_msg() = notifyMsg;
    }

    static void notify_host_gui() {
        HWND guiHw = host_gui_hwnd().load(std::memory_order_relaxed);
        UINT msg = 0;
        {
            std::lock_guard<std::mutex> lk(active_mutex());
            msg = host_gui_notify_msg();
        }
        if (guiHw && msg != 0 && IsWindow(guiHw)) {
            PostMessageW(guiHw, msg, 0, 0);
        }
    }

    static bool is_session_active(bool* outUhidActive = nullptr) {
        std::lock_guard<std::mutex> lk(active_mutex());
        std::atomic<bool>* p = active_alive_ptr();
        bool active = (p != nullptr && p->load());
        if (outUhidActive) {
            *outUhidActive = active && active_uhid_flag().load();
        }
        return active;
    }

    static void request_stop_from_host() {
        HWND hw = nullptr;
        {
            std::lock_guard<std::mutex> lk(active_mutex());
            hw = active_hwnd();
        }
        if (hw && IsWindow(hw)) {
            PostMessageW(hw, WM_BRIDGE_HOST_STOP, 0, 0);
        }
    }

    static void get_relay_labels(const std::string& lang, bool uhidOn, const wchar_t*& outLabel, const wchar_t*& outStopBtn) {
        bool isJa = (lang == "ja");
        outLabel = uhidOn
            ? (isJa
                ? L"XR \u3078\u30DE\u30A6\u30B9\u30FB\u30AD\u30FC\u8EE2\u9001\u4E2D (Ctrl+Alt+K \u3067\u7D42\u4E86)"
                : L"Mouse & KB -> XR Active (Ctrl+Alt+K to stop)")
            : (isJa
                ? L"XR \u3078\u30AD\u30FC\u30DC\u30FC\u30C9\u5165\u529B\u4E2D (Ctrl+Alt+K \u3067\u7D42\u4E86)"
                : L"Typing to XR (Ctrl+Alt+K to stop)");
        outStopBtn = isJa ? L"\u505C\u6B62" : L"Stop";
    }

    static void notify_stream_focus_changed() {
        HWND hw = nullptr;
        {
            std::lock_guard<std::mutex> lk(active_mutex());
            hw = active_hwnd();
            if (active_session_ctx()) {
                active_session_ctx()->sync_helper_state();
            }
        }
        if (hw && IsWindow(hw)) {
            PostMessageW(hw, WM_BRIDGE_EDITOR_CHANGED, 0, 0);
        }
    }

    static void set_global_win_h_intercept(bool enabled, std::function<void()> onTriggered = nullptr) {
        global_win_h_enabled().store(enabled, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(global_win_h_mtx());
            if (onTriggered) {
                global_win_h_cb() = std::move(onTriggered);
            } else if (!enabled) {
                global_win_h_cb() = nullptr;
            }
        }
        sync_standalone_win_h_watcher(enabled && !is_session_active());
    }

    static void shutdown_global_win_h_watcher() {
        global_win_h_enabled().store(false, std::memory_order_release);
        sync_standalone_win_h_watcher(false);
    }

    static void set_local_win_key_callback(std::function<void()> cb) {
        std::lock_guard<std::mutex> lk(local_win_key_mtx());
        local_win_key_cb() = std::move(cb);
    }

    static void dispatch_local_win_key_triggered() {
        std::function<void()> cb;
        {
            std::lock_guard<std::mutex> lk(local_win_key_mtx());
            cb = local_win_key_cb();
        }
        if (cb) {
            cb();
        }
    }

    static bool is_launcher_local_focus_active() {
        return is_session_active() && active_launcher_local_focus_flag().load(std::memory_order_relaxed);
    }

    static bool is_global_win_h_intercept_enabled() {
        return global_win_h_enabled().load(std::memory_order_acquire);
    }

    static void dispatch_global_win_h_triggered() {
        std::function<void()> cb;
        {
            std::lock_guard<std::mutex> lk(global_win_h_mtx());
            cb = global_win_h_cb();
        }
        if (cb) {
            cb();
        }
    }

    static void notify_local_clipboard_changed() {
        std::lock_guard<std::mutex> lk(active_mutex());
        HWND hw = active_hwnd();
        if (hw && IsWindow(hw)) {
            PostMessageW(hw, WM_BRIDGE_CLIP_CHANGED, 0, 0);
        }
    }

    static void run(
        SOCKET s,
        const std::string& clientIp,
        const std::string& uiLang,
        std::atomic<bool>& serverStop,
        std::function<bool()> isStreamFocusedFn = nullptr,
        const std::string& adbPath = "",
        std::function<void()> onExternalXrFocusFn = nullptr,
        int clientAdbPort = 0,
        int initialMousePct = 100,
        int initialWheelPct = 100,
        std::function<bool()> isLocalStreamCursorLockedFn = nullptr
    ) {
        std::atomic<bool> sessionAlive{ true };
        {
            std::lock_guard<std::mutex> lk(active_mutex());
            if (active_alive_ptr()) {
                active_alive_ptr()->store(false);
            }
            if (active_hwnd()) {
                PostMessageW(active_hwnd(), WM_CLOSE, 0, 0);
            }
            active_alive_ptr() = &sessionAlive;
        }
        // Unhook standalone WH_KEYBOARD_LL while SessionCtx owns its own low-level keyboard hook.
        sync_standalone_win_h_watcher(false);

        int noDelay = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));

        const char* okHdr = "HTTP/1.1 200 OK\r\nContent-Type: application/x-desk2xr-kb\r\nCache-Control: no-cache\r\n\r\n";
        int hdrLen = static_cast<int>(std::strlen(okHdr));
        int sent = 0;
        while (sent < hdrLen) {
            int n = send(s, okHdr + sent, hdrLen - sent, 0);
            if (n <= 0) {
                clear_active_if(&sessionAlive);
                return;
            }
            sent += n;
        }

        DESK2XR_LOG_INFO("[kb_bridge] Session started (%s)", clientIp.c_str());

        SessionCtx ctx(
            s, clientIp, uiLang, sessionAlive, serverStop,
            std::move(isStreamFocusedFn), adbPath, std::move(onExternalXrFocusFn),
            clientAdbPort, initialMousePct, initialWheelPct,
            std::move(isLocalStreamCursorLockedFn)
        );
        ctx.run_loop();

        clear_active_if(&sessionAlive);
        DESK2XR_LOG_INFO("[kb_bridge] Session ended (%s)", clientIp.c_str());
    }

private:
    static std::mutex& active_mutex() {
        static std::mutex m;
        return m;
    }
    static std::atomic<bool>*& active_alive_ptr() {
        static std::atomic<bool>* p = nullptr;
        return p;
    }
    static HWND& active_hwnd() {
        static HWND hw = nullptr;
        return hw;
    }
    struct SessionCtx;
    static SessionCtx*& active_session_ctx() {
        static SessionCtx* c = nullptr;
        return c;
    }
    static std::atomic<bool>& active_uhid_flag() {
        static std::atomic<bool> f{ false };
        return f;
    }
    static std::atomic<bool>& active_launcher_local_focus_flag() {
        static std::atomic<bool> f{ false };
        return f;
    }
    static std::atomic<bool>& global_win_h_enabled() {
        static std::atomic<bool> en{ false };
        return en;
    }
    static std::mutex& global_win_h_mtx() {
        static std::mutex m;
        return m;
    }
    static std::function<void()>& global_win_h_cb() {
        static std::function<void()> fn;
        return fn;
    }
    static std::mutex& local_win_key_mtx() {
        static std::mutex m;
        return m;
    }
    static std::function<void()>& local_win_key_cb() {
        static std::function<void()> fn;
        return fn;
    }
    struct StandaloneWinHWatcher {
        std::mutex mtx;
        std::thread th;
        DWORD tid = 0;
        std::atomic<bool> running{ false };
        std::atomic<uint8_t> winMask{ 0 };
        std::atomic<int64_t> suppressUntilMs{ 0 };

        static StandaloneWinHWatcher& inst() {
            static StandaloneWinHWatcher w;
            return w;
        }

        static LRESULT CALLBACK LowLevelProc(int nCode, WPARAM wp, LPARAM lp) {
            auto& w = inst();
            if (nCode == HC_ACTION && w.running.load(std::memory_order_relaxed) &&
                is_global_win_h_intercept_enabled() &&
                !is_session_active()) {
                const KBDLLHOOKSTRUCT* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
                if ((kb->flags & LLKHF_INJECTED) == 0) {
                    bool isDown = (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN);
                    bool isUp = (wp == WM_KEYUP || wp == WM_SYSKEYUP);
                    if (kb->vkCode == VK_LWIN || kb->vkCode == VK_RWIN) {
                        uint8_t bit = (kb->vkCode == VK_LWIN) ? 0x01u : 0x02u;
                        uint8_t cur = w.winMask.load(std::memory_order_relaxed);
                        w.winMask.store(isDown ? static_cast<uint8_t>(cur | bit) : static_cast<uint8_t>(cur & ~bit),
                                        std::memory_order_relaxed);
                    }
                    int64_t nowMs = SessionCtx::now_ms();
                    if (isDown && kb->vkCode == 'H') {
                        bool win = (w.winMask.load(std::memory_order_relaxed) != 0) ||
                                   ((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) ||
                                   ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0);
                        bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                        bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                        bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
                        if (win && !ctrl && !alt && !shift) {
                            w.suppressUntilMs.store(nowMs + 3000, std::memory_order_relaxed);
                            dispatch_global_win_h_triggered();
                            return 1;
                        }
                    }
                    int64_t supUntil = w.suppressUntilMs.load(std::memory_order_relaxed);
                    if (isUp && supUntil > 0 && nowMs <= supUntil) {
                        if (kb->vkCode == 'H') {
                            return 1;
                        }
                        if (kb->vkCode == VK_LWIN || kb->vkCode == VK_RWIN) {
                            w.suppressUntilMs.store(0, std::memory_order_relaxed);
                            INPUT dummy[2]{};
                            dummy[0].type = INPUT_KEYBOARD;
                            dummy[0].ki.wVk = 0xFF;
                            dummy[0].ki.dwFlags = KEYEVENTF_KEYUP;
                            dummy[1].type = INPUT_KEYBOARD;
                            dummy[1].ki.wVk = static_cast<WORD>(kb->vkCode);
                            dummy[1].ki.wScan = static_cast<WORD>(MapVirtualKeyW(kb->vkCode, MAPVK_VK_TO_VSC));
                            dummy[1].ki.dwFlags = KEYEVENTF_KEYUP | KEYEVENTF_EXTENDEDKEY;
                            SendInput(2, dummy, sizeof(INPUT));
                            return 1;
                        }
                    }
                }
            }
            return CallNextHookEx(nullptr, nCode, wp, lp);
        }
    };
    static void sync_standalone_win_h_watcher(bool wantRunning) {
        auto& w = StandaloneWinHWatcher::inst();
        std::lock_guard<std::mutex> lk(w.mtx);
        if (wantRunning) {
            if (w.running.load()) return;
            w.running.store(true);
            w.winMask.store(0);
            w.suppressUntilMs.store(0);
            std::mutex readyMtx;
            std::condition_variable readyCv;
            bool ready = false;
            w.th = std::thread([&]() {
                MSG peekMsg{};
                PeekMessageW(&peekMsg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
                HHOOK hk = SetWindowsHookExW(WH_KEYBOARD_LL, StandaloneWinHWatcher::LowLevelProc,
                                             GetModuleHandleW(nullptr), 0);
                {
                    std::lock_guard<std::mutex> rlk(readyMtx);
                    w.tid = GetCurrentThreadId();
                    ready = true;
                }
                readyCv.notify_all();
                MSG msg{};
                while (w.running.load() && GetMessageW(&msg, nullptr, 0, 0) > 0) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                if (hk) UnhookWindowsHookEx(hk);
            });
            std::unique_lock<std::mutex> rlk(readyMtx);
            readyCv.wait(rlk, [&]() { return ready; });
        } else {
            if (!w.running.exchange(false)) return;
            if (w.tid != 0) {
                PostThreadMessageW(w.tid, WM_QUIT, 0, 0);
            }
            if (w.th.joinable()) {
                w.th.join();
            }
            w.tid = 0;
        }
    }
    static std::atomic<HWND>& host_gui_hwnd() {
        static std::atomic<HWND> hw{ nullptr };
        return hw;
    }
    static std::atomic<HWND>& host_gui_stop_btn() {
        static std::atomic<HWND> hw{ nullptr };
        return hw;
    }
    static UINT& host_gui_notify_msg() {
        static UINT msg = 0;
        return msg;
    }
    static void clear_active_if(std::atomic<bool>* ptr) {
        HWND guiHw = host_gui_hwnd().load(std::memory_order_relaxed);
        UINT msg = 0;
        bool cleared = false;
        {
            std::lock_guard<std::mutex> lk(active_mutex());
            if (active_alive_ptr() == ptr) {
                active_alive_ptr() = nullptr;
                active_hwnd() = nullptr;
                active_session_ctx() = nullptr;
                active_uhid_flag().store(false);
                active_launcher_local_focus_flag().store(false);
                cleared = true;
            }
            msg = host_gui_notify_msg();
        }
        if (cleared && guiHw && msg != 0 && IsWindow(guiHw)) {
            PostMessageW(guiHw, msg, 0, 0);
        }
        if (cleared && is_global_win_h_intercept_enabled() && !is_session_active()) {
            sync_standalone_win_h_watcher(true);
        }
    }

    static bool is_current_input_desktop_non_default() {
        HDESK hDesk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
        if (!hDesk) {
            return GetLastError() == ERROR_ACCESS_DENIED;
        }
        wchar_t name[64]{};
        DWORD needed = 0;
        bool nonDefault = false;
        if (GetUserObjectInformationW(hDesk, UOI_NAME, name, sizeof(name), &needed)) {
            nonDefault = (_wcsicmp(name, L"Default") != 0);
        }
        CloseDesktop(hDesk);
        return nonDefault;
    }

    struct SessionCtx {
        SOCKET sock;
        std::string clientIp;
        std::string lang;
        std::atomic<bool>& alive;
        std::atomic<bool>& serverStop;
        std::function<bool()> isStreamFocusedFn;
        std::function<bool()> isLocalStreamCursorLockedFn;
        std::string adbPath;
        std::function<void()> onExternalXrFocusFn;
        int clientAdbPort = 0;
        AsyncKdkPacketSender asyncSender;
        std::atomic<int64_t> lastClientActivityMs{ now_ms() };
        std::atomic<bool> xrEditorActive{ false };
        std::atomic<bool> xrRemoteStreamFocused{ false };
        std::atomic<bool> xrRemoteCursorLocked{ false };
        std::atomic<bool> xrVrLocalMousePassthrough{ false };
        std::atomic<bool> xrLauncherLocalPass{ false };
        std::atomic<bool> xrLauncherParkShell{ false };
        bool wasLauncherParkShell = false;
        std::atomic<uint8_t> hookModMask{ 0 };
        std::atomic<uint8_t> localPassedModMask{ 0 };
        std::atomic<uint8_t> llSwallowedMouseBtnMask{ 0 };
        bool wasSecureDesktop = false;

        void release_local_passed_modifiers() {
            uint8_t mask = localPassedModMask.exchange(0, std::memory_order_relaxed);
            if (mask == 0) return;
            struct ModSpec { uint8_t bit; WORD vk; bool ext; };
            static constexpr ModSpec kSpecs[] = {
                { 0x01u, VK_LSHIFT,   false },
                { 0x02u, VK_RSHIFT,   true  },
                { 0x04u, VK_LCONTROL, false },
                { 0x08u, VK_RCONTROL, true  },
                { 0x10u, VK_LMENU,    false },
                { 0x20u, VK_RMENU,    true  },
                { 0x40u, VK_LWIN,     true  },
                { 0x80u, VK_RWIN,     true  },
            };
            std::vector<INPUT> seq;
            seq.reserve(10);
            if ((mask & 0xC0u) != 0) {
                INPUT dummy{};
                dummy.type = INPUT_KEYBOARD;
                dummy.ki.wVk = 0xFF;
                dummy.ki.dwFlags = KEYEVENTF_KEYUP;
                seq.push_back(dummy);
            }
            for (const auto& s : kSpecs) {
                if ((mask & s.bit) == 0) continue;
                INPUT in{};
                in.type = INPUT_KEYBOARD;
                in.ki.wVk = s.vk;
                in.ki.wScan = static_cast<WORD>(MapVirtualKeyW(s.vk, MAPVK_VK_TO_VSC));
                in.ki.dwFlags = KEYEVENTF_KEYUP | (s.ext ? KEYEVENTF_EXTENDEDKEY : 0u);
                seq.push_back(in);
            }
            if (!seq.empty()) {
                SendInput(static_cast<UINT>(seq.size()), seq.data(), sizeof(INPUT));
            }
        }
        int64_t suppressWinUpUntilMs = 0;
        HWND hwnd = nullptr;
        HWND prevFg = nullptr;
        HWND prevNonSelfFg = nullptr;
        HHOOK hook = nullptr;
        HHOOK mouseHook = nullptr;
        bool rawMouseRegistered = false;
        bool isImeComposing = false;
        bool hadCompStr = false;
        wchar_t pendingHighSurrogate = 0;
        uint8_t mouseButtonsMask = 0;
        uint8_t uhidSentMouseBtnMask = 0;
        uint8_t remoteRelSentMouseBtnMask = 0;
        std::atomic<int> mouseSpeedPct{ 100 };
        std::atomic<int> wheelSpeedPct{ 100 };
        double mouseRemX = 0.0;
        double mouseRemY = 0.0;
        double remoteRelRemX = 0.0;
        double remoteRelRemY = 0.0;
        int64_t lastMouseMoveMs = 0;
        double wheelAccumF = 0.0;
        double hwheelAccumF = 0.0;
        double remoteRelWheelAccumF = 0.0;
        double remoteRelHwheelAccumF = 0.0;
        int64_t lastWheelMs = 0;
        int64_t lastHwheelMs = 0;
        int dragDeltaDx = 0;
        int dragDeltaDy = 0;
        int64_t lastDragDeltaMs = 0;
        UhidAdbBridge uhid;
        bool uhidActive = false;
        bool isJis106Keyboard = is_jis_106_keyboard_driver();
        UiAccessInputHookClient helperHookClient;
        bool usingHelperHook = false;
        std::array<int64_t, 256> lastRawTapMsByScan{};
        std::thread readerThread;

        uint32_t compute_shared_hook_flags() const {
            uint32_t f = 0;
            const bool edActive = xrEditorActive.load(std::memory_order_relaxed);
            const bool remoteFocused = xrRemoteStreamFocused.load(std::memory_order_relaxed);
            const bool launcherPass = xrLauncherLocalPass.load(std::memory_order_relaxed) && !edActive && !remoteFocused;
            if (alive.load(std::memory_order_relaxed)) f |= UIAIH_FLAG_SESSION_ACTIVE;
            if (uhid.is_connected()) f |= UIAIH_FLAG_UHID_CONNECTED;
            if ((isStreamFocusedFn && isStreamFocusedFn()) || launcherPass) f |= UIAIH_FLAG_STREAM_FOCUSED;
            if ((isLocalStreamCursorLockedFn && isLocalStreamCursorLockedFn()) ||
                xrVrLocalMousePassthrough.load(std::memory_order_relaxed)) f |= UIAIH_FLAG_LOCAL_CURSOR_LOCKED;
            if (remoteFocused) f |= UIAIH_FLAG_XR_REMOTE_STREAM_FOCUS;
            if (edActive) f |= UIAIH_FLAG_XR_EDITOR_ACTIVE;
            if (is_global_win_h_intercept_enabled()) f |= UIAIH_FLAG_GLOBAL_WIN_H_ENABLED;
            if (isJis106Keyboard) f |= UIAIH_FLAG_IS_JIS106_KB;
            return f;
        }

        static bool is_shell_or_security_hwnd_for_park(HWND fg) {
            if (!fg || !IsWindow(fg)) return true;
            wchar_t cls[96]{};
            if (GetClassNameW(fg, cls, ARRAYSIZE(cls)) > 0) {
                if (_wcsicmp(cls, L"Shell_TrayWnd") == 0 ||
                    _wcsicmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
                    _wcsicmp(cls, L"Progman") == 0 ||
                    _wcsicmp(cls, L"WorkerW") == 0 ||
                    _wcsicmp(cls, L"#32768") == 0 ||
                    _wcsicmp(cls, L"#32770") == 0 ||
                    _wcsicmp(cls, L"LogonUI Logon Window") == 0 ||
                    _wcsicmp(cls, L"Credential Dialog Xaml Host") == 0 ||
                    _wcsicmp(cls, L"Windows.UI.Core.CoreWindow") == 0 ||
                    _wcsicmp(cls, L"TopLevelWindowForOverflowXamlIsland") == 0 ||
                    _wcsicmp(cls, L"XamlExplorerHostIslandWindow") == 0) {
                    return true;
                }
            }
            DWORD pid = 0;
            GetWindowThreadProcessId(fg, &pid);
            if (pid != 0) {
                HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                if (hProc) {
                    wchar_t exePath[MAX_PATH * 2]{};
                    DWORD cch = ARRAYSIZE(exePath);
                    bool keep = false;
                    if (QueryFullProcessImageNameW(hProc, 0, exePath, &cch)) {
                        const wchar_t* base = exePath;
                        for (const wchar_t* p = exePath; *p; ++p) {
                            if (*p == L'\\' || *p == L'/') base = p + 1;
                        }
                        if (_wcsicmp(base, L"StartMenuExperienceHost.exe") == 0 ||
                            _wcsicmp(base, L"SearchHost.exe") == 0 ||
                            _wcsicmp(base, L"SearchApp.exe") == 0 ||
                            _wcsicmp(base, L"ShellExperienceHost.exe") == 0 ||
                            _wcsicmp(base, L"LockApp.exe") == 0 ||
                            _wcsicmp(base, L"LogonUI.exe") == 0 ||
                            _wcsicmp(base, L"consent.exe") == 0 ||
                            _wcsicmp(base, L"CredentialUIBroker.exe") == 0) {
                            keep = true;
                        }
                    }
                    CloseHandle(hProc);
                    if (keep) return true;
                }
            }
            return false;
        }

        static std::atomic<uintptr_t>& last_known_user_hkl() {
            static std::atomic<uintptr_t> s{ 0 };
            return s;
        }

        static bool is_non_user_hkl_window(HWND hw) {
            if (!hw || !IsWindow(hw)) return true;
            DWORD pid = 0;
            GetWindowThreadProcessId(hw, &pid);
            if (pid == 0 || pid == GetCurrentProcessId()) return true;
            if (is_shell_or_security_hwnd_for_park(hw)) return true;
            wchar_t cls[96]{};
            if (GetClassNameW(hw, cls, ARRAYSIZE(cls)) > 0) {
                if (_wcsicmp(cls, L"Progman") == 0 ||
                    _wcsicmp(cls, L"WorkerW") == 0 ||
                    _wcsicmp(cls, L"Desk2XRImeCaptureWnd") == 0) {
                    return true;
                }
            }
            return false;
        }

        static HKL query_hwnd_hkl_direct(HWND hw) {
            if (!hw || !IsWindow(hw)) return nullptr;
            DWORD tid = 0;
            if (hw == GetForegroundWindow()) {
                GUITHREADINFO gti{};
                gti.cbSize = sizeof(GUITHREADINFO);
                if (GetGUIThreadInfo(0, &gti)) {
                    HWND activeFocus = gti.hwndFocus ? gti.hwndFocus : gti.hwndActive;
                    if (activeFocus && IsWindow(activeFocus)) {
                        tid = GetWindowThreadProcessId(activeFocus, nullptr);
                    }
                }
            }
            if (tid == 0) {
                tid = GetWindowThreadProcessId(hw, nullptr);
            }
            if (tid == 0) return nullptr;
            return GetKeyboardLayout(tid);
        }

        static HKL capture_user_hkl_from_hwnd(HWND hw) {
            if (is_non_user_hkl_window(hw)) return nullptr;
            HKL h = query_hwnd_hkl_direct(hw);
            if (h != nullptr) {
                last_known_user_hkl().store(reinterpret_cast<uintptr_t>(h), std::memory_order_relaxed);
            }
            return h;
        }

        static HKL resolve_preferred_user_hkl(HWND preferredHwnd) {
            if (HKL h = capture_user_hkl_from_hwnd(preferredHwnd)) return h;
            if (HKL h = capture_user_hkl_from_hwnd(GetForegroundWindow())) return h;
            if (HKL saved = reinterpret_cast<HKL>(last_known_user_hkl().load(std::memory_order_relaxed))) {
                return saved;
            }
            HKL found = nullptr;
            EnumWindows([](HWND h, LPARAM lp) -> BOOL {
                if (!IsWindowVisible(h) || is_non_user_hkl_window(h)) return TRUE;
                if (HKL got = capture_user_hkl_from_hwnd(h)) {
                    *reinterpret_cast<HKL*>(lp) = got;
                    return FALSE;
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&found));
            return found;
        }

        static void apply_hkl_to_window(HWND targetHwnd, HKL desiredHkl) {
            if (desiredHkl == nullptr || !targetHwnd || !IsWindow(targetHwnd)) return;
            DWORD tid = GetWindowThreadProcessId(targetHwnd, nullptr);
            if (tid == GetCurrentThreadId()) {
                if (GetKeyboardLayout(0) != desiredHkl) {
                    ActivateKeyboardLayout(desiredHkl, 0);
                }
                PostMessageW(targetHwnd, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(desiredHkl));
            } else if (tid != 0 && GetKeyboardLayout(tid) != desiredHkl) {
                PostMessageW(targetHwnd, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(desiredHkl));
            }
        }

        static void park_foreground_on_shell_tray() {
            HWND fg = GetForegroundWindow();
            if (is_shell_or_security_hwnd_for_park(fg)) return;
            HKL userHkl = resolve_preferred_user_hkl(fg);
            HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
            if (tray && IsWindow(tray)) {
                apply_hkl_to_window(tray, userHkl);
                SetForegroundWindow(tray);
                apply_hkl_to_window(tray, userHkl);
            }
        }

        void sync_helper_state() {
            if (!helperHookClient.is_active()) return;
            HWND stopBtn = host_gui_stop_btn().load(std::memory_order_relaxed);
            HWND guiWnd = host_gui_hwnd().load(std::memory_order_relaxed);
            RECT sr{};
            bool stopVis = false;
            if (stopBtn && IsWindow(stopBtn) && IsWindowVisible(stopBtn) && (!guiWnd || !IsIconic(guiWnd))) {
                if (GetWindowRect(stopBtn, &sr)) {
                    stopVis = true;
                }
            }
            helperHookClient.update_state(compute_shared_hook_flags(), hwnd, stopVis ? &sr : nullptr, stopVis);
        }

        void process_raw_mouse_event(USHORT usFlags, USHORT bf, USHORT usButtonData, LONG lLastX, LONG lLastY) {
            if (!uhid.is_connected()) return;
            uint8_t prevMask = mouseButtonsMask;
            uint8_t mask = prevMask;
            if (bf & RI_MOUSE_LEFT_BUTTON_DOWN)   mask |= 0x01;
            if (bf & RI_MOUSE_LEFT_BUTTON_UP)     mask &= static_cast<uint8_t>(~0x01);
            if (bf & RI_MOUSE_RIGHT_BUTTON_DOWN)  mask |= 0x02;
            if (bf & RI_MOUSE_RIGHT_BUTTON_UP)    mask &= static_cast<uint8_t>(~0x02);
            if (bf & RI_MOUSE_MIDDLE_BUTTON_DOWN) mask |= 0x04;
            if (bf & RI_MOUSE_MIDDLE_BUTTON_UP)   mask &= static_cast<uint8_t>(~0x04);
            if (bf & RI_MOUSE_BUTTON_4_DOWN)      mask |= 0x08;
            if (bf & RI_MOUSE_BUTTON_4_UP)        mask &= static_cast<uint8_t>(~0x08);
            if (bf & RI_MOUSE_BUTTON_5_DOWN)      mask |= 0x10;
            if (bf & RI_MOUSE_BUTTON_5_UP)        mask &= static_cast<uint8_t>(~0x10);
            mouseButtonsMask = mask;

            bool localLocked = (isLocalStreamCursorLockedFn && isLocalStreamCursorLockedFn()) ||
                               xrVrLocalMousePassthrough.load(std::memory_order_relaxed);
            if (localLocked) {
                uint8_t keptUhid = static_cast<uint8_t>(uhidSentMouseBtnMask & mask);
                if (keptUhid != uhidSentMouseBtnMask) {
                    uhidSentMouseBtnMask = keptUhid;
                    uhid.set_mouse_buttons(keptUhid);
                }
                if (remoteRelSentMouseBtnMask != 0) {
                    release_remote_rel_mouse_buttons();
                }
                dragDeltaDx = 0;
                dragDeltaDy = 0;
                mouseRemX = 0.0;
                mouseRemY = 0.0;
                return;
            }

            bool remoteLocked = xrRemoteStreamFocused.load(std::memory_order_relaxed) &&
                                xrRemoteCursorLocked.load(std::memory_order_relaxed);
            if (remoteLocked) {
                uint8_t keptUhid = static_cast<uint8_t>(uhidSentMouseBtnMask & mask);
                if (keptUhid != uhidSentMouseBtnMask) {
                    uhidSentMouseBtnMask = keptUhid;
                    uhid.set_mouse_buttons(keptUhid);
                }
                dragDeltaDx = 0;
                dragDeltaDy = 0;
                int rdx = 0, rdy = 0;
                if ((usFlags & MOUSE_MOVE_ABSOLUTE) == 0 && (lLastX != 0 || lLastY != 0)) {
                    scale_raw_fps_mouse_delta(
                        static_cast<int>(lLastX),
                        static_cast<int>(lLastY),
                        mouseSpeedPct.load(std::memory_order_relaxed),
                        remoteRelRemX,
                        remoteRelRemY,
                        rdx,
                        rdy
                    );
                }
                int rwSteps = 0, rhwSteps = 0;
                if (bf & RI_MOUSE_WHEEL) {
                    rwSteps = accumulate_raw_fps_wheel_steps(
                        static_cast<SHORT>(usButtonData),
                        wheelSpeedPct.load(std::memory_order_relaxed),
                        remoteRelWheelAccumF
                    );
                }
                if (bf & RI_MOUSE_HWHEEL) {
                    rhwSteps = accumulate_raw_fps_wheel_steps(
                        static_cast<SHORT>(usButtonData),
                        wheelSpeedPct.load(std::memory_order_relaxed),
                        remoteRelHwheelAccumF
                    );
                }
                uint8_t relMask = static_cast<uint8_t>(mask & ~uhidSentMouseBtnMask);
                if (rdx != 0 || rdy != 0 || rwSteps != 0 || rhwSteps != 0 ||
                    relMask != remoteRelSentMouseBtnMask) {
                    remoteRelSentMouseBtnMask = relMask;
                    send_packet(
                        KDK_CMD_REMOTE_MOUSE_REL,
                        static_cast<uint16_t>(KDI_REL_MOUSE_HAS_BTN_MASK | (relMask & KDI_REL_MOUSE_BTN_MASK)),
                        encode_kdk_remote_mouse_rel_payload(rdx, rdy, rwSteps, rhwSteps)
                    );
                }
                return;
            }

            if (remoteRelSentMouseBtnMask != 0) {
                release_remote_rel_mouse_buttons();
            }
            uint8_t prevUhidMask = uhidSentMouseBtnMask;
            if (mask != prevUhidMask) {
                uhidSentMouseBtnMask = mask;
                uhid.set_mouse_buttons(mask);
            }
            int64_t curMs = now_ms();
            int dx = 0, dy = 0;
            if ((usFlags & MOUSE_MOVE_ABSOLUTE) == 0 && (lLastX != 0 || lLastY != 0)) {
                double dtMs = (lastMouseMoveMs > 0)
                    ? static_cast<double>(curMs - lastMouseMoveMs)
                    : 8.0;
                lastMouseMoveMs = curMs;
                scale_uhid_mouse_delta(
                    static_cast<int>(lLastX),
                    static_cast<int>(lLastY),
                    dtMs,
                    mouseSpeedPct.load(std::memory_order_relaxed),
                    mouseRemX,
                    mouseRemY,
                    dx,
                    dy
                );
            }
            int wSteps = 0, hwSteps = 0;
            if (bf & RI_MOUSE_WHEEL) {
                wSteps = accumulate_uhid_wheel_steps(
                    static_cast<SHORT>(usButtonData),
                    curMs,
                    wheelSpeedPct.load(std::memory_order_relaxed),
                    wheelAccumF,
                    lastWheelMs
                );
            }
            if (bf & RI_MOUSE_HWHEEL) {
                hwSteps = accumulate_uhid_wheel_steps(
                    static_cast<SHORT>(usButtonData),
                    curMs,
                    wheelSpeedPct.load(std::memory_order_relaxed),
                    hwheelAccumF,
                    lastHwheelMs
                );
            }
            if (dx != 0 || dy != 0 || wSteps != 0 || hwSteps != 0) {
                uhid.push_mouse_delta(dx, dy, wSteps, hwSteps);
            }
            if ((mask & 0x07u) != 0) {
                if (dx != 0 || dy != 0) {
                    dragDeltaDx += dx;
                    dragDeltaDy += dy;
                    if (now_ms() - lastDragDeltaMs >= 8) {
                        flush_drag_delta(mask);
                    }
                }
            } else if ((prevUhidMask & 0x07u) != 0) {
                flush_drag_delta(prevUhidMask);
                dragDeltaDx = 0;
                dragDeltaDy = 0;
            }
        }

        void handle_helper_event(const UiAccessInputEvent& ev) {
            switch (ev.kind) {
                case UIAIH_EV_RAW_MOUSE:
                    process_raw_mouse_event(ev.usFlags, ev.usButtonFlags, ev.usButtonData, ev.dx, ev.dy);
                    break;
                case UIAIH_EV_KB_UHID_KEY:
                    uhid.set_keyboard_key(ev.vkCode, (ev.flags & UIAIH_KEY_DOWN) != 0, ev.scanCode);
                    break;
                case UIAIH_EV_KB_RAW_KEY: {
                    WPARAM packed = static_cast<WPARAM>(
                        (ev.vkCode & 0xFFu) | ((ev.scanCode & 0xFFu) << 8) |
                        ((ev.flags & UIAIH_KEY_DOWN) ? RAW_KEY_DOWN_FLAG : 0u) |
                        ((ev.flags & UIAIH_KEY_EXT) ? RAW_KEY_EXT_FLAG : 0u) |
                        ((ev.flags & UIAIH_KEY_TAP) ? RAW_KEY_TAP_FLAG : 0u)
                    );
                    if (hwnd) PostMessageW(hwnd, WM_SEND_RAW_KEY, packed, 0);
                    break;
                }
                case UIAIH_EV_KB_CMD:
                    switch (ev.subCmd) {
                        case UIAIH_CMD_HOST_STOP:
                            if (hwnd) PostMessageW(hwnd, WM_HOST_STOP, 0, 0);
                            break;
                        case UIAIH_CMD_SUMMON_LAUNCHER:
                            if (hwnd) PostMessageW(hwnd, WM_SUMMON_LAUNCHER, 0, 0);
                            break;
                        case UIAIH_CMD_OPEN_AURA_VOICE:
                            if (hwnd) PostMessageW(hwnd, WM_OPEN_AURA_VOICE, 0, 0);
                            break;
                        case UIAIH_CMD_LOCK_PC:
                            lock_local_workstation("kb_bridge_local_ctrl_alt_shift_l");
                            break;
                        case UIAIH_CMD_LOCAL_WIN_KEY:
                            dispatch_local_win_key_triggered();
                            break;
                        case UIAIH_CMD_RECLAIM_FOCUS:
                            if (hwnd) PostMessageW(hwnd, WM_RECLAIM_FOCUS, static_cast<WPARAM>(ev.vkCode), 0);
                            break;
                        case UIAIH_CMD_EDITOR_CHANGED:
                            if (hwnd) PostMessageW(hwnd, WM_EDITOR_CHANGED, 0, 0);
                            break;
                        default:
                            break;
                    }
                    break;
                default:
                    break;
            }
        }

        static constexpr UINT WM_HOST_STOP       = WM_BRIDGE_HOST_STOP;
        static constexpr UINT WM_RECLAIM_FOCUS   = WM_APP + 2;
        static constexpr UINT WM_EDITOR_CHANGED  = WM_BRIDGE_EDITOR_CHANGED;
        static constexpr UINT WM_SEND_RAW_KEY    = WM_APP + 4;
        static constexpr UINT WM_SUMMON_LAUNCHER = WM_APP + 5;
        static constexpr UINT WM_OPEN_AURA_VOICE = WM_APP + 7;
        static constexpr UINT WM_PARK_SHELL_FOCUS = WM_APP + 8;
        static constexpr WPARAM RAW_KEY_DOWN_FLAG = 0x10000u;
        static constexpr WPARAM RAW_KEY_EXT_FLAG  = 0x20000u;
        static constexpr WPARAM RAW_KEY_TAP_FLAG  = 0x40000u;
        static constexpr UINT_PTR TIMER_ID       = 101;

        SessionCtx(
            SOCKET s,
            const std::string& ip,
            const std::string& l,
            std::atomic<bool>& a,
            std::atomic<bool>& ss,
            std::function<bool()> focusFn,
            const std::string& adb,
            std::function<void()> extFocusFn = nullptr,
            int adbPort = 0,
            int initialMousePct = 100,
            int initialWheelPct = 100,
            std::function<bool()> localCursorLockedFn = nullptr
        ) : sock(s), clientIp(ip), lang(l), alive(a), serverStop(ss),
            isStreamFocusedFn(std::move(focusFn)),
            isLocalStreamCursorLockedFn(std::move(localCursorLockedFn)),
            adbPath(adb),
            onExternalXrFocusFn(std::move(extFocusFn)), clientAdbPort(adbPort),
            mouseSpeedPct(std::clamp(initialMousePct, 25, 400)),
            wheelSpeedPct(std::clamp(initialWheelPct, 25, 300)) {}

        static int64_t now_ms() {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()
            ).count();
        }

        static SessionCtx*& hook_ctx() {
            static SessionCtx* c = nullptr;
            return c;
        }

        static std::string utf16_to_utf8(const wchar_t* ws, int wlen) {
            if (!ws || wlen <= 0) return {};
            int ulen = WideCharToMultiByte(CP_UTF8, 0, ws, wlen, nullptr, 0, nullptr, nullptr);
            if (ulen <= 0) return {};
            std::string out(static_cast<size_t>(ulen), '\0');
            WideCharToMultiByte(CP_UTF8, 0, ws, wlen, out.data(), ulen, nullptr, nullptr);
            return out;
        }

        static bool is_modifier_vk(DWORD vk) {
            return vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
                   vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
                   vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
                   vk == VK_LWIN || vk == VK_RWIN || vk == VK_CAPITAL ||
                   vk == VK_NUMLOCK || vk == VK_SCROLL;
        }

        static uint16_t current_mod_flags() {
            uint16_t m = 0;
            if (GetKeyState(VK_SHIFT) & 0x8000) m |= KDK_MOD_SHIFT;
            if (GetKeyState(VK_CONTROL) & 0x8000) m |= KDK_MOD_CTRL;
            if (GetKeyState(VK_MENU) & 0x8000) m |= KDK_MOD_ALT;
            return m;
        }

        static uint16_t map_nav_vk(WPARAM vk) {
            switch (vk) {
                case VK_BACK:   return KDK_ACT_BACKSPACE;
                case VK_DELETE: return KDK_ACT_DELETE;
                case VK_RETURN: return KDK_ACT_ENTER;
                case VK_TAB:    return KDK_ACT_TAB;
                case VK_ESCAPE: return KDK_ACT_ESCAPE;
                case VK_LEFT:   return KDK_ACT_LEFT;
                case VK_RIGHT:  return KDK_ACT_RIGHT;
                case VK_UP:     return KDK_ACT_UP;
                case VK_DOWN:   return KDK_ACT_DOWN;
                case VK_HOME:   return KDK_ACT_HOME;
                case VK_END:    return KDK_ACT_END;
                case VK_PRIOR:  return KDK_ACT_PAGE_UP;
                case VK_NEXT:   return KDK_ACT_PAGE_DOWN;
                default:        return 0;
            }
        }

        bool send_packet(uint16_t cmd, uint16_t arg1 = 0, const std::string& payload = {}) {
            return asyncSender.enqueue(cmd, arg1, payload);
        }

        void flush_drag_delta(uint8_t btnMask) {
            if (dragDeltaDx == 0 && dragDeltaDy == 0) return;
            int16_t sdx = static_cast<int16_t>(std::clamp(dragDeltaDx, -32767, 32767));
            int16_t sdy = static_cast<int16_t>(std::clamp(dragDeltaDy, -32767, 32767));
            dragDeltaDx = 0;
            dragDeltaDy = 0;
            lastDragDeltaMs = now_ms();
            char dbuf[4] = {
                static_cast<char>(static_cast<uint16_t>(sdx) & 0xFFu),
                static_cast<char>((static_cast<uint16_t>(sdx) >> 8) & 0xFFu),
                static_cast<char>(static_cast<uint16_t>(sdy) & 0xFFu),
                static_cast<char>((static_cast<uint16_t>(sdy) >> 8) & 0xFFu)
            };
            send_packet(KDK_CMD_RAW_MOUSE_DELTA, btnMask, std::string(dbuf, 4));
        }

        static bool recv_exact_sock(SOCKET s, void* buf, size_t len) {
            uint8_t* p = static_cast<uint8_t*>(buf);
            size_t off = 0;
            while (off < len) {
                int n = recv(s, reinterpret_cast<char*>(p + off), static_cast<int>(len - off), 0);
                if (n <= 0) return false;
                off += static_cast<size_t>(n);
            }
            return true;
        }

        static LRESULT CALLBACK LowLevelKbProc(int nCode, WPARAM wp, LPARAM lp) {
            SessionCtx* ctx = hook_ctx();
            if (nCode == HC_ACTION && ctx && ctx->alive.load()) {
                const KBDLLHOOKSTRUCT* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
                if ((kb->flags & LLKHF_INJECTED) != 0) {
                    return CallNextHookEx(nullptr, nCode, wp, lp);
                }
                bool isDown = (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN);
                bool isUp = (wp == WM_KEYUP || wp == WM_SYSKEYUP);
                uint8_t modBit = 0;
                if (isDown || isUp) {
                    if (kb->vkCode == VK_LSHIFT) modBit = 0x01;
                    else if (kb->vkCode == VK_RSHIFT) modBit = 0x02;
                    else if (kb->vkCode == VK_SHIFT) modBit = 0x03;
                    else if (kb->vkCode == VK_LCONTROL) modBit = 0x04;
                    else if (kb->vkCode == VK_RCONTROL) modBit = 0x08;
                    else if (kb->vkCode == VK_CONTROL) modBit = 0x0C;
                    else if (kb->vkCode == VK_LMENU) modBit = 0x10;
                    else if (kb->vkCode == VK_RMENU) modBit = 0x20;
                    else if (kb->vkCode == VK_MENU) modBit = 0x30;
                    else if (kb->vkCode == VK_LWIN) modBit = 0x40;
                    else if (kb->vkCode == VK_RWIN) modBit = 0x80;
                    if (modBit != 0) {
                        uint8_t cur = ctx->hookModMask.load(std::memory_order_relaxed);
                        uint8_t next = isDown ? static_cast<uint8_t>(cur | modBit) : static_cast<uint8_t>(cur & ~modBit);
                        ctx->hookModMask.store(next, std::memory_order_relaxed);
                    }
                }
                if (isDown) {
                    uint8_t mods = ctx->hookModMask.load(std::memory_order_relaxed);
                    bool ctrl = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) || ((mods & 0x0Cu) != 0);
                    bool alt = ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) || ((mods & 0x30u) != 0);
                    bool shift = ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) || ((mods & 0x03u) != 0);
                    bool win = ((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) ||
                               ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0) ||
                               ((mods & 0xC0u) != 0);
                    if (kb->vkCode == 'K' && ctrl && alt) {
                        if (ctx->hwnd) PostMessageW(ctx->hwnd, WM_HOST_STOP, 0, 0);
                        return 1;
                    }
                    if (kb->vkCode == VK_HOME && ctrl && alt && shift) {
                        if (ctx->hwnd) PostMessageW(ctx->hwnd, WM_SUMMON_LAUNCHER, 0, 0);
                        return 1;
                    }
                    if (kb->vkCode == 'H' && win && !ctrl && !alt && !shift &&
                        is_global_win_h_intercept_enabled()) {
                        ctx->suppressWinUpUntilMs = now_ms() + 3000;
                        if (ctx->hwnd) PostMessageW(ctx->hwnd, WM_OPEN_AURA_VOICE, 0, 0);
                        return 1;
                    }
                    if (kb->vkCode == 'L' && ctrl && alt && shift && !win &&
                        ctx->isStreamFocusedFn && ctx->isStreamFocusedFn()) {
                        lock_local_workstation("kb_bridge_local_ctrl_alt_shift_l");
                        return 1;
                    }
                }
                if (isUp && kb->vkCode == 'H' && ctx->suppressWinUpUntilMs > 0 &&
                    now_ms() <= ctx->suppressWinUpUntilMs) {
                    return 1;
                }
                if (isUp && (kb->vkCode == VK_LWIN || kb->vkCode == VK_RWIN) &&
                    ctx->suppressWinUpUntilMs > 0 && now_ms() <= ctx->suppressWinUpUntilMs) {
                    ctx->suppressWinUpUntilMs = 0;
                    // Inject harmless dummy VK up before releasing Win so Windows Start Menu does not pop open.
                    INPUT dummy[2]{};
                    dummy[0].type = INPUT_KEYBOARD;
                    dummy[0].ki.wVk = 0xFF;
                    dummy[0].ki.dwFlags = KEYEVENTF_KEYUP;
                    dummy[1].type = INPUT_KEYBOARD;
                    dummy[1].ki.wVk = static_cast<WORD>(kb->vkCode);
                    dummy[1].ki.wScan = static_cast<WORD>(MapVirtualKeyW(kb->vkCode, MAPVK_VK_TO_VSC));
                    dummy[1].ki.dwFlags = KEYEVENTF_KEYUP | KEYEVENTF_EXTENDEDKEY;
                    SendInput(2, dummy, sizeof(INPUT));
                    return 1;
                }

                if ((isDown || isUp) && (kb->vkCode == VK_LWIN || kb->vkCode == VK_RWIN)) {
                    dispatch_local_win_key_triggered();
                }

                bool launcherPass = ctx->xrLauncherLocalPass.load(std::memory_order_relaxed) &&
                                    !ctx->xrEditorActive.load(std::memory_order_relaxed) &&
                                    !ctx->xrRemoteStreamFocused.load(std::memory_order_relaxed);
                bool streamFocused = (ctx->isStreamFocusedFn && ctx->isStreamFocusedFn()) || launcherPass;
                if (streamFocused) {
                    if (modBit != 0) {
                        uint8_t lcur = ctx->localPassedModMask.load(std::memory_order_relaxed);
                        uint8_t lnext = isDown ? static_cast<uint8_t>(lcur | modBit) : static_cast<uint8_t>(lcur & ~modBit);
                        ctx->localPassedModMask.store(lnext, std::memory_order_relaxed);
                    }
                    if (ctx->hwnd && GetForegroundWindow() == ctx->hwnd) {
                        PostMessageW(ctx->hwnd, WM_EDITOR_CHANGED, 0, 0);
                    }
                    return CallNextHookEx(nullptr, nCode, wp, lp);
                }

                if (ctx->localPassedModMask.load(std::memory_order_relaxed) != 0) {
                    ctx->release_local_passed_modifiers();
                }

                if (ctx->xrRemoteStreamFocused.load()) {
                    if (isDown || isUp) {
                        uint32_t vk = kb->vkCode & 0xFFu;
                        uint32_t sc = kb->scanCode & 0xFFu;
                        bool ext = normalize_ps2_scancode_extended(
                            static_cast<uint16_t>(vk),
                            static_cast<uint16_t>(sc),
                            (kb->flags & LLKHF_EXTENDED) != 0
                        );
                        if (is_jis_nls_nonbreak_key(vk, sc, ctx->isJis106Keyboard)) {
                            if (isUp) {
                                return 1;
                            }
                            WPARAM packedTap = static_cast<WPARAM>(
                                vk | (sc << 8) | RAW_KEY_DOWN_FLAG | RAW_KEY_TAP_FLAG | (ext ? RAW_KEY_EXT_FLAG : 0u)
                            );
                            if (ctx->hwnd) {
                                PostMessageW(ctx->hwnd, WM_SEND_RAW_KEY, packedTap, 0);
                            }
                            return 1;
                        }
                        WPARAM packed = static_cast<WPARAM>(
                            vk | (sc << 8) | (isDown ? RAW_KEY_DOWN_FLAG : 0u) | (ext ? RAW_KEY_EXT_FLAG : 0u)
                        );
                        if (ctx->hwnd) {
                            PostMessageW(ctx->hwnd, WM_SEND_RAW_KEY, packed, 0);
                        }
                        return 1;
                    }
                }

                bool editorActive = ctx->xrEditorActive.load();
                bool uhidOn = ctx->uhid.is_connected();
                if (editorActive || !uhidOn) {
                    if (isDown && ctx->hwnd && GetForegroundWindow() != ctx->hwnd && !is_modifier_vk(kb->vkCode)) {
                        PostMessageW(ctx->hwnd, WM_RECLAIM_FOCUS, static_cast<WPARAM>(kb->vkCode), 0);
                        return 1;
                    }
                    return CallNextHookEx(nullptr, nCode, wp, lp);
                }

                if (isDown || isUp) {
                    ctx->uhid.set_keyboard_key(kb->vkCode, isDown, kb->scanCode);
                    return 1;
                }
            }
            return CallNextHookEx(nullptr, nCode, wp, lp);
        }

        static uint8_t ll_mouse_msg_button_bit(WPARAM wp, const MSLLHOOKSTRUCT* ms, bool& outIsDown, bool& outIsUp) {
            outIsDown = false;
            outIsUp = false;
            switch (wp) {
                case WM_LBUTTONDOWN: outIsDown = true; return 0x01u;
                case WM_LBUTTONUP:   outIsUp   = true; return 0x01u;
                case WM_RBUTTONDOWN: outIsDown = true; return 0x02u;
                case WM_RBUTTONUP:   outIsUp   = true; return 0x02u;
                case WM_MBUTTONDOWN: outIsDown = true; return 0x04u;
                case WM_MBUTTONUP:   outIsUp   = true; return 0x04u;
                case WM_XBUTTONDOWN:
                    outIsDown = true;
                    return (ms && HIWORD(ms->mouseData) == XBUTTON2) ? 0x10u : 0x08u;
                case WM_XBUTTONUP:
                    outIsUp = true;
                    return (ms && HIWORD(ms->mouseData) == XBUTTON2) ? 0x10u : 0x08u;
                default:
                    return 0u;
            }
        }

        void release_remote_rel_mouse_buttons() {
            if (remoteRelSentMouseBtnMask == 0) return;
            remoteRelSentMouseBtnMask = 0;
            remoteRelRemX = 0.0;
            remoteRelRemY = 0.0;
            remoteRelWheelAccumF = 0.0;
            remoteRelHwheelAccumF = 0.0;
            send_packet(
                KDK_CMD_REMOTE_MOUSE_REL,
                static_cast<uint16_t>(KDI_REL_MOUSE_HAS_BTN_MASK),
                encode_kdk_remote_mouse_rel_payload(0, 0, 0, 0)
            );
        }

        static LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wp, LPARAM lp) {
            SessionCtx* ctx = hook_ctx();
            if (nCode == HC_ACTION && ctx && ctx->alive.load() && ctx->uhid.is_connected()) {
                const MSLLHOOKSTRUCT* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
                if ((ms->flags & (LLMHF_INJECTED | LLMHF_LOWER_IL_INJECTED)) != 0) {
                    return CallNextHookEx(nullptr, nCode, wp, lp);
                }
                if (wp == WM_LBUTTONDOWN || wp == WM_LBUTTONUP) {
                    HWND stopBtn = host_gui_stop_btn().load(std::memory_order_relaxed);
                    HWND guiWnd = host_gui_hwnd().load(std::memory_order_relaxed);
                    if (stopBtn && IsWindow(stopBtn) && IsWindowVisible(stopBtn) &&
                        (!guiWnd || !IsIconic(guiWnd))) {
                        RECT sr{};
                        if (GetWindowRect(stopBtn, &sr) && PtInRect(&sr, ms->pt)) {
                            return CallNextHookEx(nullptr, nCode, wp, lp);
                        }
                    }
                }
                bool isBtnDown = false;
                bool isBtnUp = false;
                uint8_t btnBit = ll_mouse_msg_button_bit(wp, ms, isBtnDown, isBtnUp);
                bool localCursorLocked = (ctx->isLocalStreamCursorLockedFn && ctx->isLocalStreamCursorLockedFn()) ||
                                         ctx->xrVrLocalMousePassthrough.load(std::memory_order_relaxed);
                if (localCursorLocked) {
                    if (isBtnUp && btnBit != 0) {
                        ctx->llSwallowedMouseBtnMask.fetch_and(static_cast<uint8_t>(~btnBit), std::memory_order_relaxed);
                    }
                    return CallNextHookEx(nullptr, nCode, wp, lp);
                }
                if (isBtnUp && btnBit != 0) {
                    uint8_t prevSwallowed = ctx->llSwallowedMouseBtnMask.fetch_and(
                        static_cast<uint8_t>(~btnBit), std::memory_order_relaxed);
                    if ((prevSwallowed & btnBit) == 0) {
                        // Button down passed natively to win32k during local cursor lock; let button up pass through.
                        return CallNextHookEx(nullptr, nCode, wp, lp);
                    }
                } else if (isBtnDown && btnBit != 0) {
                    ctx->llSwallowedMouseBtnMask.fetch_or(btnBit, std::memory_order_relaxed);
                }
                return 1;
            }
            return CallNextHookEx(nullptr, nCode, wp, lp);
        }

        static void sync_thread_hkl_from_hwnd(HWND targetHwnd, HWND captureHwnd = nullptr) {
            HKL targetHkl = resolve_preferred_user_hkl(targetHwnd);
            if (targetHkl == nullptr) return;
            if (GetKeyboardLayout(0) != targetHkl) {
                ActivateKeyboardLayout(targetHkl, 0);
            }
            if (captureHwnd && IsWindow(captureHwnd)) {
                PostMessageW(captureHwnd, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(targetHkl));
            }
        }

        void claim_foreground_focus() {
            if (!hwnd || !IsWindow(hwnd)) return;
            HWND curFg = GetForegroundWindow();
            HKL desiredHkl = resolve_preferred_user_hkl(curFg);
            sync_thread_hkl_from_hwnd(curFg, hwnd);
            INPUT inp{};
            inp.type = INPUT_KEYBOARD;
            inp.ki.wVk = 0xFC;
            inp.ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput(1, &inp, sizeof(INPUT));
            SetForegroundWindow(hwnd);
            SetFocus(hwnd);
            apply_hkl_to_window(hwnd, desiredHkl);
        }

        void handle_ime_composition(LPARAM lParam) {
            HIMC hImc = ImmGetContext(hwnd);
            if (!hImc) return;
            if (lParam & GCS_RESULTSTR) {
                LONG bytes = ImmGetCompositionStringW(hImc, GCS_RESULTSTR, nullptr, 0);
                if (bytes > 0) {
                    std::wstring ws(static_cast<size_t>(bytes) / sizeof(wchar_t), L'\0');
                    LONG copied = ImmGetCompositionStringW(hImc, GCS_RESULTSTR, ws.data(), bytes);
                    if (copied > 0) {
                        int wcharCount = static_cast<int>(copied / sizeof(wchar_t));
                        std::string utf8 = utf16_to_utf8(ws.data(), wcharCount);
                        if (!utf8.empty()) {
                            send_packet(KDK_CMD_COMMIT_TEXT, 0, utf8);
                            hadCompStr = false;
                        }
                    }
                }
            }
            if (lParam & GCS_COMPSTR) {
                LONG bytes = ImmGetCompositionStringW(hImc, GCS_COMPSTR, nullptr, 0);
                std::string utf8;
                if (bytes > 0) {
                    std::wstring ws(static_cast<size_t>(bytes) / sizeof(wchar_t), L'\0');
                    LONG copied = ImmGetCompositionStringW(hImc, GCS_COMPSTR, ws.data(), bytes);
                    if (copied > 0) {
                        int wcharCount = static_cast<int>(copied / sizeof(wchar_t));
                        utf8 = utf16_to_utf8(ws.data(), wcharCount);
                    }
                }
                if (!utf8.empty()) {
                    send_packet(KDK_CMD_COMPOSING_TEXT, 0, utf8);
                    hadCompStr = true;
                } else if (hadCompStr) {
                    send_packet(KDK_CMD_COMPOSING_TEXT, 0, "");
                    hadCompStr = false;
                }
            }
            ImmReleaseContext(hwnd, hImc);
        }

        static LRESULT CALLBACK CaptureWndProc(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
            if (msg == WM_NCCREATE) {
                auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
                SetWindowLongPtrW(hw, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
                return DefWindowProcW(hw, msg, wp, lp);
            }
            auto* self = reinterpret_cast<SessionCtx*>(GetWindowLongPtrW(hw, GWLP_USERDATA));
            if (!self) return DefWindowProcW(hw, msg, wp, lp);

            switch (msg) {
                case WM_ERASEBKGND:
                    return 1;

                case WM_PAINT: {
                    PAINTSTRUCT ps{};
                    BeginPaint(hw, &ps);
                    EndPaint(hw, &ps);
                    return 0;
                }

                case WM_HOST_STOP:
                    self->release_remote_rel_mouse_buttons();
                    self->uhid.release_keyboard();
                    self->send_packet(KDK_CMD_HOST_STOPPED);
                    self->alive.store(false);
                    DestroyWindow(hw);
                    return 0;

                case WM_INPUT: {
                    if (!self->uhid.is_connected()) return 0;
                    UINT sz = 0;
                    GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, nullptr, &sz, sizeof(RAWINPUTHEADER));
                    if (sz == 0 || sz > 4096) return 0;
                    uint8_t stackBuf[128]{};
                    std::vector<uint8_t> heapBuf;
                    uint8_t* rawBytes = stackBuf;
                    if (sz > sizeof(stackBuf)) {
                        heapBuf.resize(sz);
                        rawBytes = heapBuf.data();
                    }
                    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, rawBytes, &sz, sizeof(RAWINPUTHEADER)) != sz) {
                        return 0;
                    }
                    const RAWINPUT* raw = reinterpret_cast<const RAWINPUT*>(rawBytes);
                    if (raw->header.dwType != RIM_TYPEMOUSE || raw->header.hDevice == nullptr) {
                        return 0;
                    }
                    const RAWMOUSE& rm = raw->data.mouse;
                    self->process_raw_mouse_event(rm.usFlags, rm.usButtonFlags, rm.usButtonData, rm.lLastX, rm.lLastY);
                    return 0;
                }

                case WM_SEND_RAW_KEY: {
                    uint16_t vk = static_cast<uint16_t>(wp & 0xFFu);
                    uint16_t sc = static_cast<uint16_t>((wp >> 8) & 0xFFu);
                    bool isDown = (wp & RAW_KEY_DOWN_FLAG) != 0;
                    bool isExt = (wp & RAW_KEY_EXT_FLAG) != 0;
                    bool isTap = (wp & RAW_KEY_TAP_FLAG) != 0;
                    char scBuf[2] = { static_cast<char>(sc & 0xFFu), static_cast<char>((sc >> 8) & 0xFFu) };
                    if (isTap) {
                        int64_t nowMs = now_ms();
                        int64_t& lastTap = self->lastRawTapMsByScan[sc & 0xFFu];
                        if (lastTap > 0 && (nowMs - lastTap) < 120) {
                            return 0;
                        }
                        lastTap = nowMs;
                        if (HostLogger::instance().should_log_throttled("kb_raw_ime", 1000)) {
                            DESK2XR_LOG_INFO("[kb] raw ime tap vk=0x%02X sc=0x%02X", vk, sc);
                        }
                        uint16_t argDown = static_cast<uint16_t>(vk | 0x0100u | (isExt ? 0x0200u : 0u));
                        uint16_t argUp   = static_cast<uint16_t>(vk | (isExt ? 0x0200u : 0u));
                        self->send_packet(KDK_CMD_RAW_KEY, argDown, std::string(scBuf, 2));
                        self->send_packet(KDK_CMD_RAW_KEY, argUp, std::string(scBuf, 2));
                        return 0;
                    }
                    if (is_jis_toggle_tap_vk(vk) || vk == VK_CAPITAL) {
                        if (HostLogger::instance().should_log_throttled("kb_raw_ime", 1000)) {
                            DESK2XR_LOG_INFO("[kb] raw ime key vk=0x%02X sc=0x%02X down=%d", vk, sc, isDown ? 1 : 0);
                        }
                    }
                    uint16_t arg1 = static_cast<uint16_t>(vk | (isDown ? 0x0100u : 0u) | (isExt ? 0x0200u : 0u));
                    self->send_packet(KDK_CMD_RAW_KEY, arg1, std::string(scBuf, 2));
                    return 0;
                }

                case WM_SUMMON_LAUNCHER: {
                    self->uhid.release_keyboard();
                    self->send_packet(KDK_CMD_SUMMON_LAUNCHER);
                    return 0;
                }

                case WM_OPEN_AURA_VOICE: {
                    self->uhid.release_keyboard();
                    self->send_packet(KDK_CMD_OPEN_AURA_VOICE);
                    dispatch_global_win_h_triggered();
                    return 0;
                }

                case WM_PARK_SHELL_FOCUS: {
                    if (self->xrLauncherLocalPass.load(std::memory_order_relaxed) &&
                        self->xrLauncherParkShell.load(std::memory_order_relaxed) &&
                        !self->xrEditorActive.load(std::memory_order_relaxed) &&
                        !self->xrRemoteStreamFocused.load(std::memory_order_relaxed)) {
                        park_foreground_on_shell_tray();
                    }
                    return 0;
                }

                case WM_RECLAIM_FOCUS:
                    self->claim_foreground_focus();
                    if (uint16_t act = map_nav_vk(wp)) {
                        self->send_packet(KDK_CMD_KEY_ACTION, act | current_mod_flags());
                    }
                    return 0;

                case WM_EDITOR_CHANGED: {
                    bool remoteFocused = self->xrRemoteStreamFocused.load();
                    bool edActive = self->xrEditorActive.load();
                    bool launcherPass = self->xrLauncherLocalPass.load() && !edActive && !remoteFocused;
                    bool launcherPark = launcherPass && self->xrLauncherParkShell.load();
                    bool streamFocused = (self->isStreamFocusedFn && self->isStreamFocusedFn()) || launcherPass;
                    bool localLocked = (self->isLocalStreamCursorLockedFn && self->isLocalStreamCursorLockedFn());
                    bool remoteLocked = !localLocked && remoteFocused && self->xrRemoteCursorLocked.load();
                    if (!streamFocused) {
                        self->release_local_passed_modifiers();
                    }
                    if (!remoteLocked && self->remoteRelSentMouseBtnMask != 0) {
                        self->release_remote_rel_mouse_buttons();
                    }
                    if ((localLocked || remoteLocked) && self->uhidSentMouseBtnMask != 0) {
                        uint8_t keptUhid = static_cast<uint8_t>(self->uhidSentMouseBtnMask & self->mouseButtonsMask);
                        if (keptUhid != self->uhidSentMouseBtnMask) {
                            self->uhidSentMouseBtnMask = keptUhid;
                            self->uhid.set_mouse_buttons(keptUhid);
                        }
                    }
                    if (remoteFocused) {
                        self->uhid.release_keyboard();
                        if (GetForegroundWindow() == hw && self->prevNonSelfFg && IsWindow(self->prevNonSelfFg)) {
                            SetForegroundWindow(self->prevNonSelfFg);
                        }
                    } else if (launcherPark) {
                        self->uhid.release_keyboard();
                        if (!self->wasLauncherParkShell || GetForegroundWindow() == hw) {
                            park_foreground_on_shell_tray();
                        }
                    } else if (!streamFocused && (edActive || !self->uhid.is_connected())) {
                        self->uhid.release_keyboard();
                        self->claim_foreground_focus();
                    } else if (GetForegroundWindow() == hw && self->prevNonSelfFg && IsWindow(self->prevNonSelfFg)) {
                        SetForegroundWindow(self->prevNonSelfFg);
                    }
                    self->wasLauncherParkShell = launcherPark;
                    self->sync_helper_state();
                    return 0;
                }

                case WM_BRIDGE_CLIP_CHANGED: {
                    auto snap = ClipboardWatcher::instance().snapshot();
                    if (!snap.hash.empty() && snap.kind != "none") {
                        self->send_packet(KDK_CMD_CLIPBOARD_CHANGED, 0, snap.kind + ":" + snap.hash);
                    }
                    return 0;
                }

                case WM_IME_STARTCOMPOSITION:
                    self->isImeComposing = true;
                    return 0;

                case WM_IME_COMPOSITION:
                    self->handle_ime_composition(lp);
                    return 0;

                case WM_IME_ENDCOMPOSITION:
                    self->isImeComposing = false;
                    if (self->hadCompStr) {
                        self->send_packet(KDK_CMD_COMPOSING_TEXT, 0, "");
                        self->hadCompStr = false;
                    }
                    return 0;

                case WM_IME_CHAR:
                    return 0;

                case WM_KEYDOWN:
                case WM_SYSKEYDOWN: {
                    if (self->isStreamFocusedFn && self->isStreamFocusedFn()) {
                        if (self->prevNonSelfFg && IsWindow(self->prevNonSelfFg)) {
                            SetForegroundWindow(self->prevNonSelfFg);
                        }
                        return 0;
                    }
                    if (wp == VK_PROCESSKEY || self->isImeComposing) {
                        return DefWindowProcW(hw, msg, wp, lp);
                    }
                    uint16_t mods = current_mod_flags();
                    bool ctrl = (mods & KDK_MOD_CTRL) != 0;
                    bool alt = (mods & KDK_MOD_ALT) != 0;
                    bool shift = (mods & KDK_MOD_SHIFT) != 0;
                    if (ctrl && !alt) {
                        if (wp == 'A') { self->send_packet(KDK_CMD_KEY_ACTION, KDK_ACT_SELECT_ALL | mods); return 0; }
                        if (wp == 'C') { self->send_packet(KDK_CMD_KEY_ACTION, KDK_ACT_COPY | mods); return 0; }
                        if (wp == 'X') { self->send_packet(KDK_CMD_KEY_ACTION, KDK_ACT_CUT | mods); return 0; }
                        if (wp == 'V') {
                            std::string clipText;
                            get_clipboard_utf8(clipText);
                            self->send_packet(KDK_CMD_KEY_ACTION, KDK_ACT_PASTE | mods, clipText);
                            return 0;
                        }
                        if (wp == 'Z') {
                            self->send_packet(KDK_CMD_KEY_ACTION, (shift ? KDK_ACT_REDO : KDK_ACT_UNDO) | mods);
                            return 0;
                        }
                        if (wp == 'Y') { self->send_packet(KDK_CMD_KEY_ACTION, KDK_ACT_REDO | mods); return 0; }
                    }
                    if (wp == VK_F2 && !ctrl && !alt && !shift) {
                        self->send_packet(KDK_CMD_RAW_KEY, static_cast<uint16_t>(VK_F2) | 0x0100u);
                        return 0;
                    }
                    if (uint16_t act = map_nav_vk(wp)) {
                        self->send_packet(KDK_CMD_KEY_ACTION, act | mods);
                        return 0;
                    }
                    return DefWindowProcW(hw, msg, wp, lp);
                }

                case WM_CHAR: {
                    if (self->isStreamFocusedFn && self->isStreamFocusedFn()) {
                        if (self->prevNonSelfFg && IsWindow(self->prevNonSelfFg)) {
                            SetForegroundWindow(self->prevNonSelfFg);
                        }
                        return 0;
                    }
                    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                    bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
                    if (ctrl && !alt) return 0;
                    wchar_t ch = static_cast<wchar_t>(wp);
                    if (ch < 0x20 || ch == 0x7F) return 0;
                    if (IS_HIGH_SURROGATE(ch)) {
                        self->pendingHighSurrogate = ch;
                        return 0;
                    }
                    if (IS_LOW_SURROGATE(ch) && self->pendingHighSurrogate != 0) {
                        wchar_t pair[2] = { self->pendingHighSurrogate, ch };
                        self->pendingHighSurrogate = 0;
                        std::string utf8 = utf16_to_utf8(pair, 2);
                        if (!utf8.empty()) self->send_packet(KDK_CMD_COMMIT_TEXT, 0, utf8);
                        return 0;
                    }
                    self->pendingHighSurrogate = 0;
                    std::string utf8 = utf16_to_utf8(&ch, 1);
                    if (!utf8.empty()) self->send_packet(KDK_CMD_COMMIT_TEXT, 0, utf8);
                    return 0;
                }

                case WM_TIMER: {
                    if (wp == TIMER_ID) {
                        static thread_local int tick = 0;
                        tick++;
                        if (tick % 10 == 0) {
                            self->send_packet(KDK_CMD_HEARTBEAT);
                        }
                        HWND curFg = GetForegroundWindow();
                        if (curFg && curFg != hw && IsWindow(curFg)) {
                            self->prevNonSelfFg = curFg;
                            capture_user_hkl_from_hwnd(curFg);
                        }
                        if (self->isStreamFocusedFn && self->isStreamFocusedFn()) {
                            self->uhid.release_keyboard();
                            if (curFg == hw && self->prevNonSelfFg && IsWindow(self->prevNonSelfFg)) {
                                SetForegroundWindow(self->prevNonSelfFg);
                            }
                        }
                        // Release stuck UHID mouse buttons & modifiers ONLY across actual UAC / Winlogon
                        // desktop transitions (Default <-> Secure Desktop). Never poll GetAsyncKeyState(VK_*BUTTON)
                        // on the Default desktop because LowLevelMouseProc swallows clicks (return 1), which leaves
                        // win32k's async button state bit at 0 during normal drags!
                        bool nowSec = SysBridgeClient::instance().is_raw_secure_desktop_active() ||
                                      is_current_input_desktop_non_default();
                        self->sync_helper_state();
                        if (nowSec != self->wasSecureDesktop) {
                            const bool returningFromSecure = self->wasSecureDesktop && !nowSec;
                            self->wasSecureDesktop = nowSec;
                            if (returningFromSecure) {
                                HKL savedHkl = reinterpret_cast<HKL>(last_known_user_hkl().load(std::memory_order_relaxed));
                                if (savedHkl != nullptr) {
                                    apply_hkl_to_window(hw, savedHkl);
                                    if (curFg && !is_non_user_hkl_window(curFg)) {
                                        apply_hkl_to_window(curFg, savedHkl);
                                    }
                                }
                            }
                            self->helperHookClient.bump_reset_epoch();
                            self->hookModMask.store(0, std::memory_order_relaxed);
                            self->localPassedModMask.store(0, std::memory_order_relaxed);
                            self->llSwallowedMouseBtnMask.store(0, std::memory_order_relaxed);
                            self->dragDeltaDx = 0;
                            self->dragDeltaDy = 0;
                            self->mouseRemX = 0.0;
                            self->mouseRemY = 0.0;
                            self->remoteRelRemX = 0.0;
                            self->remoteRelRemY = 0.0;
                            self->wheelAccumF = 0.0;
                            self->hwheelAccumF = 0.0;
                            self->remoteRelWheelAccumF = 0.0;
                            self->remoteRelHwheelAccumF = 0.0;
                            self->mouseButtonsMask = 0;
                            self->uhidSentMouseBtnMask = 0;
                            self->release_remote_rel_mouse_buttons();
                            self->uhid.release_all_inputs();
                        }
                        int64_t age = now_ms() - self->lastClientActivityMs.load();
                        if (!self->alive.load() || self->serverStop.load() || age > 6000) {
                            DestroyWindow(hw);
                        }
                    }
                    return 0;
                }

                case WM_CLOSE:
                    DestroyWindow(hw);
                    return 0;

                case WM_DESTROY:
                    KillTimer(hw, TIMER_ID);
                    PostQuitMessage(0);
                    return 0;
            }
            return DefWindowProcW(hw, msg, wp, lp);
        }

        void run_loop() {
            ScopedThreadQoS hookThreadQos(THREAD_PRIORITY_TIME_CRITICAL);
            asyncSender.start(sock, alive);
            readerThread = std::thread([this]() {
                uint8_t hdrBytes[sizeof(KdkHeader)]{};
                std::string payload;
                while (alive.load() && !serverStop.load()) {
                    if (!recv_exact_sock(sock, hdrBytes, sizeof(KdkHeader))) {
                        alive.store(false);
                        break;
                    }
                    KdkHeader hdr{};
                    if (!parse_kdk_header(hdrBytes, sizeof(KdkHeader), hdr)) {
                        alive.store(false);
                        break;
                    }
                    payload.clear();
                    if (hdr.payloadLen > 0) {
                        payload.resize(hdr.payloadLen);
                        if (!recv_exact_sock(sock, payload.data(), hdr.payloadLen)) {
                            alive.store(false);
                            break;
                        }
                    }
                    lastClientActivityMs.store(now_ms());
                    if (hdr.cmd == KDK_CMD_CLIENT_STOP) {
                        alive.store(false);
                        if (hwnd) PostMessageW(hwnd, WM_CLOSE, 0, 0);
                        break;
                    } else if (hdr.cmd == KDK_CMD_SET_PC_CLIPBOARD) {
                        if (!payload.empty()) {
                            set_clipboard_utf8(payload, false, false);
                        }
                    } else if (hdr.cmd == KDK_CMD_EDITOR_STATE) {
                        bool externalWin = (hdr.arg1 & KDK_EDITOR_FLAG_EXTERNAL_WINDOW) != 0;
                        bool remoteStream = (hdr.arg1 & KDK_EDITOR_FLAG_REMOTE_STREAM) != 0;
                        bool remoteCurLocked = remoteStream && ((hdr.arg1 & KDK_EDITOR_FLAG_REMOTE_CURSOR_LOCKED) != 0);
                        bool vrLocalMousePass = remoteStream && ((hdr.arg1 & KDK_EDITOR_FLAG_VR_LOCAL_MOUSE_PASSTHROUGH) != 0);
                        bool launcherLocalPass = (hdr.arg1 & KDK_EDITOR_FLAG_LAUNCHER_LOCAL_PASS) != 0;
                        bool launcherParkShell = launcherLocalPass && ((hdr.arg1 & KDK_EDITOR_FLAG_LAUNCHER_PARK_SHELL) != 0);
                        if (externalWin && onExternalXrFocusFn) {
                            onExternalXrFocusFn();
                        }
                        bool ed = (hdr.arg1 & KDK_EDITOR_FLAG_ACTIVE) != 0;
                        bool prev = xrEditorActive.exchange(ed);
                        bool prevRemote = xrRemoteStreamFocused.exchange(remoteStream);
                        bool prevRemoteLocked = xrRemoteCursorLocked.exchange(remoteCurLocked);
                        bool prevVrMousePass = xrVrLocalMousePassthrough.exchange(vrLocalMousePass);
                        bool prevLauncherPass = xrLauncherLocalPass.exchange(launcherLocalPass);
                        bool prevLauncherPark = xrLauncherParkShell.exchange(launcherParkShell);
                        active_launcher_local_focus_flag().store(launcherLocalPass && !ed && !remoteStream, std::memory_order_relaxed);
                        if ((ed != prev || remoteStream != prevRemote || remoteCurLocked != prevRemoteLocked ||
                             vrLocalMousePass != prevVrMousePass ||
                             launcherLocalPass != prevLauncherPass || launcherParkShell != prevLauncherPark || externalWin)) {
                            sync_helper_state();
                            if (hwnd) {
                                PostMessageW(hwnd, WM_EDITOR_CHANGED, ed ? 1 : 0, 0);
                            }
                        }
                    } else if (hdr.cmd == KDK_CMD_SET_SENSITIVITY && payload.size() >= 4) {
                        const uint8_t* p = reinterpret_cast<const uint8_t*>(payload.data());
                        int mPct = static_cast<int>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
                        int wPct = static_cast<int>(static_cast<uint16_t>(p[2]) | (static_cast<uint16_t>(p[3]) << 8));
                        mouseSpeedPct.store(std::clamp(mPct, 25, 400), std::memory_order_relaxed);
                        wheelSpeedPct.store(std::clamp(wPct, 25, 300), std::memory_order_relaxed);
                    } else if (hdr.cmd == KDK_CMD_SET_WIN_H_HOOK) {
                        set_global_win_h_intercept(hdr.arg1 != 0);
                    }
                }
                if (hwnd) PostMessageW(hwnd, WM_CLOSE, 0, 0);
            });

            HINSTANCE hInst = GetModuleHandleW(nullptr);
            const wchar_t* clsName = L"Desk2XRImeCaptureWnd";
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = CaptureWndProc;
            wc.hInstance = hInst;
            wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
            wc.lpszClassName = clsName;
            RegisterClassExW(&wc);

            uhidActive = uhid.start(clientIp, adbPath, clientAdbPort);
            active_uhid_flag().store(uhidActive);
            std::thread imeInitThread([this]() {
                if (uhidActive) {
                    uhid.activate_desk2xr_ime(clientIp, adbPath);
                }
            });
            send_packet(KDK_CMD_BRIDGE_CAPS, static_cast<uint16_t>(0x01u | (uhidActive ? 0x02u : 0x00u)));

            prevFg = GetForegroundWindow();
            prevNonSelfFg = prevFg;
            // Inherit the active foreground user window's input language (HKL) so this new thread never resets it to Preload #1.
            HKL startHkl = resolve_preferred_user_hkl(prevFg);
            sync_thread_hkl_from_hwnd(prevFg, nullptr);
            hwnd = CreateWindowExW(
                WS_EX_TOOLWINDOW | WS_EX_LAYERED,
                clsName,
                L"Desk2XR PC Keyboard Bridge",
                WS_POPUP,
                0, 0, 1, 1,
                nullptr, nullptr, hInst, this
            );

            if (hwnd) {
                SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA);
                SetWindowDisplayAffinity(hwnd, 0x00000011 /* WDA_EXCLUDEFROMCAPTURE */);
                ShowWindow(hwnd, SW_SHOWNOACTIVATE);
                {
                    std::lock_guard<std::mutex> lk(active_mutex());
                    if (active_alive_ptr() == &alive) {
                        active_hwnd() = hwnd;
                        active_session_ctx() = this;
                    }
                }
                notify_host_gui();
                ImmAssociateContextEx(hwnd, nullptr, IACE_DEFAULT);
                apply_hkl_to_window(hwnd, startHkl);
                if (!uhidActive) {
                    claim_foreground_focus();
                }
                hook_ctx() = this;

                auto installLocalHooks = [&]() {
                    if (!hook) {
                        hook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKbProc, hInst, 0);
                    }
                    if (uhidActive) {
                        if (!rawMouseRegistered) {
                            RAWINPUTDEVICE rid{};
                            rid.usUsagePage = 0x01;
                            rid.usUsage = 0x02;
                            rid.dwFlags = RIDEV_INPUTSINK;
                            rid.hwndTarget = hwnd;
                            rawMouseRegistered = (RegisterRawInputDevices(&rid, 1, sizeof(rid)) != FALSE);
                        }
                        if (!mouseHook) {
                            mouseHook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, hInst, 0);
                        }
                    }
                    g_unprivileged_uhid_hook_active.store(uhidActive, std::memory_order_relaxed);
                };

                {
                    HWND stopBtn = host_gui_stop_btn().load(std::memory_order_relaxed);
                    HWND guiWnd = host_gui_hwnd().load(std::memory_order_relaxed);
                    RECT sr{};
                    bool stopVis = false;
                    if (stopBtn && IsWindow(stopBtn) && IsWindowVisible(stopBtn) && (!guiWnd || !IsIconic(guiWnd))) {
                        stopVis = (GetWindowRect(stopBtn, &sr) != FALSE);
                    }
                    usingHelperHook = helperHookClient.start(compute_shared_hook_flags(), hwnd, stopVis ? &sr : nullptr, stopVis);
                }
                if (usingHelperHook) {
                    g_unprivileged_uhid_hook_active.store(false, std::memory_order_relaxed);
                    DESK2XR_LOG_INFO("[kb_bridge] Using UIAccess+HighIL input hook helper (UIPI-safe)");
                } else {
                    installLocalHooks();
                    DESK2XR_LOG_INFO("[kb_bridge] Using local Medium-IL input hooks (fallback)");
                }
                wasSecureDesktop = SysBridgeClient::instance().is_raw_secure_desktop_active() ||
                                   is_current_input_desktop_non_default();
                SetTimer(hwnd, TIMER_ID, 100, nullptr);

                bool quitLoop = false;
                while (!quitLoop) {
                    while (usingHelperHook && helperHookClient.is_active()) {
                        UiAccessInputEvent ev{};
                        if (!helperHookClient.pop_event(ev)) break;
                        handle_helper_event(ev);
                    }
                    HANDLE waitHandles[2]{};
                    DWORD waitCount = 0;
                    if (usingHelperHook && helperHookClient.is_active()) {
                        if (HANDLE hData = helperHookClient.data_event()) waitHandles[waitCount++] = hData;
                        if (HANDLE hExit = helperHookClient.exited_event()) waitHandles[waitCount++] = hExit;
                    }
                    DWORD wr = MsgWaitForMultipleObjectsEx(
                        waitCount, waitCount > 0 ? waitHandles : nullptr,
                        waitCount > 0 ? 50u : INFINITE,
                        QS_ALLINPUT, MWMO_INPUTAVAILABLE
                    );
                    if (usingHelperHook && helperHookClient.is_active() && wr < WAIT_OBJECT_0 + waitCount) {
                        HANDLE hit = waitHandles[wr - WAIT_OBJECT_0];
                        if (hit == helperHookClient.data_event()) {
                            UiAccessInputEvent ev{};
                            while (helperHookClient.pop_event(ev)) {
                                handle_helper_event(ev);
                            }
                        } else if (hit == helperHookClient.exited_event()) {
                            DESK2XR_LOG_WARN("[kb_bridge] UIAccess input hook helper exited unexpectedly -> falling back to local hooks");
                            usingHelperHook = false;
                            helperHookClient.stop();
                            if (alive.load()) {
                                installLocalHooks();
                            }
                        }
                    }
                    MSG msg{};
                    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                        if (msg.message == WM_QUIT) {
                            quitLoop = true;
                            break;
                        }
                        TranslateMessage(&msg);
                        DispatchMessageW(&msg);
                    }
                }
            }

            alive.store(false);
            {
                std::lock_guard<std::mutex> lk(active_mutex());
                if (active_session_ctx() == this) {
                    active_session_ctx() = nullptr;
                }
            }
            g_unprivileged_uhid_hook_active.store(false, std::memory_order_relaxed);
            usingHelperHook = false;
            helperHookClient.stop();
            if (mouseHook) {
                UnhookWindowsHookEx(mouseHook);
                mouseHook = nullptr;
            }
            if (rawMouseRegistered) {
                RAWINPUTDEVICE rid{};
                rid.usUsagePage = 0x01;
                rid.usUsage = 0x02;
                rid.dwFlags = RIDEV_REMOVE;
                rid.hwndTarget = nullptr;
                RegisterRawInputDevices(&rid, 1, sizeof(rid));
                rawMouseRegistered = false;
            }
            uhid.stop();
            if (imeInitThread.joinable()) {
                imeInitThread.join();
            }
            uhid.restore_previous_ime();
            if (hook) {
                UnhookWindowsHookEx(hook);
                hook = nullptr;
            }
            if (hook_ctx() == this) {
                hook_ctx() = nullptr;
            }
            if (hwnd && IsWindow(hwnd)) {
                DestroyWindow(hwnd);
            }
            hwnd = nullptr;
            asyncSender.flush_short(60);
            shutdown(sock, SD_BOTH);
            asyncSender.stop();
            if (readerThread.joinable()) {
                readerThread.join();
            }
            if (prevFg && IsWindow(prevFg)) {
                SetForegroundWindow(prevFg);
            }
        }
    };
};

} // namespace desk2xr
