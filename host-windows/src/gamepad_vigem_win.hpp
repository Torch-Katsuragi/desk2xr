#pragma once
// Phase 4: ViGEmBus virtual Xbox 360 gamepad passthrough, rumble feedback
// listener, and 200ms neutral state watchdog.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <winioctl.h>
#include <setupapi.h>

#include "input_crypto_win.hpp"
#include "logger_win.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace desk2xr {

// Official MIT ViGEmBus kernel-user interface constants & IOCTLs
inline constexpr GUID kGuidDevInterfaceViGEmBus = {
    0x96E42B22u, 0xF5E9u, 0x42F8u, { 0xB0u, 0x43u, 0xEDu, 0x0Fu, 0x93u, 0x2Fu, 0x01u, 0x4Fu }
};

inline constexpr ULONG kVigemCommonVersion      = 0x0001u;
inline constexpr ULONG kFileDeviceBusenum       = FILE_DEVICE_BUS_EXTENDER;
inline constexpr ULONG kIoctlVigemBase          = 0x801u;

inline constexpr DWORD kIoctlVigemPluginTarget        = CTL_CODE(kFileDeviceBusenum, kIoctlVigemBase + 0x000u, METHOD_BUFFERED, FILE_WRITE_DATA);
inline constexpr DWORD kIoctlVigemUnplugTarget        = CTL_CODE(kFileDeviceBusenum, kIoctlVigemBase + 0x001u, METHOD_BUFFERED, FILE_WRITE_DATA);
inline constexpr DWORD kIoctlVigemCheckVersion        = CTL_CODE(kFileDeviceBusenum, kIoctlVigemBase + 0x002u, METHOD_BUFFERED, FILE_WRITE_DATA);
inline constexpr DWORD kIoctlVigemWaitDeviceReady     = CTL_CODE(kFileDeviceBusenum, kIoctlVigemBase + 0x003u, METHOD_BUFFERED, FILE_WRITE_DATA);
inline constexpr DWORD kIoctlXusbRequestNotification  = CTL_CODE(kFileDeviceBusenum, kIoctlVigemBase + 0x200u, METHOD_BUFFERED, FILE_WRITE_DATA | FILE_READ_DATA);
inline constexpr DWORD kIoctlXusbSubmitReport         = CTL_CODE(kFileDeviceBusenum, kIoctlVigemBase + 0x201u, METHOD_BUFFERED, FILE_WRITE_DATA);

struct XusbReport {
    USHORT wButtons = 0;
    BYTE   bLeftTrigger = 0;
    BYTE   bRightTrigger = 0;
    SHORT  sThumbLX = 0;
    SHORT  sThumbLY = 0;
    SHORT  sThumbRX = 0;
    SHORT  sThumbRY = 0;

    bool operator==(const XusbReport& o) const {
        return wButtons == o.wButtons &&
               bLeftTrigger == o.bLeftTrigger &&
               bRightTrigger == o.bRightTrigger &&
               sThumbLX == o.sThumbLX &&
               sThumbLY == o.sThumbLY &&
               sThumbRX == o.sThumbRX &&
               sThumbRY == o.sThumbRY;
    }
    bool operator!=(const XusbReport& o) const { return !(*this == o); }
    bool is_neutral() const {
        return wButtons == 0 && bLeftTrigger == 0 && bRightTrigger == 0 &&
               sThumbLX == 0 && sThumbLY == 0 && sThumbRX == 0 && sThumbRY == 0;
    }
};
static_assert(sizeof(XusbReport) == 12, "XusbReport must be 12 bytes");

struct VigemPluginTarget {
    ULONG  Size = sizeof(VigemPluginTarget);
    ULONG  SerialNo = 0;
    ULONG  TargetType = 0; // 0 = Xbox360Wired
    USHORT VendorId = 0x045Eu;
    USHORT ProductId = 0x028Eu;
};
static_assert(sizeof(VigemPluginTarget) == 16, "VigemPluginTarget must be 16 bytes");

struct VigemUnplugTarget {
    ULONG Size = sizeof(VigemUnplugTarget);
    ULONG SerialNo = 0;
};
static_assert(sizeof(VigemUnplugTarget) == 8, "VigemUnplugTarget must be 8 bytes");

struct VigemCheckVersion {
    ULONG Size = sizeof(VigemCheckVersion);
    ULONG Version = kVigemCommonVersion;
};
static_assert(sizeof(VigemCheckVersion) == 8, "VigemCheckVersion must be 8 bytes");

struct VigemWaitDeviceReady {
    ULONG Size = sizeof(VigemWaitDeviceReady);
    ULONG SerialNo = 0;
};
static_assert(sizeof(VigemWaitDeviceReady) == 8, "VigemWaitDeviceReady must be 8 bytes");

struct XusbRequestNotification {
    ULONG Size = sizeof(XusbRequestNotification);
    ULONG SerialNo = 0;
    UCHAR LargeMotor = 0;
    UCHAR SmallMotor = 0;
    UCHAR LedNumber = 0;
};
static_assert(sizeof(XusbRequestNotification) == 12, "XusbRequestNotification must be 12 bytes");

struct XusbSubmitReport {
    ULONG      Size = sizeof(XusbSubmitReport);
    ULONG      SerialNo = 0;
    XusbReport Report{};
};
static_assert(sizeof(XusbSubmitReport) == 20, "XusbSubmitReport must be 20 bytes");

struct GamepadBackendOps {
    using RumbleCb = std::function<void(uint8_t slot, uint8_t largeMotor, uint8_t smallMotor, uint8_t led)>;

    std::function<bool(std::chrono::steady_clock::time_point now)> ensure_bus;
    std::function<bool(uint8_t slot, RumbleCb onRumble)> plug_slot;
    std::function<void(uint8_t slot)> unplug_slot;
    std::function<bool(uint8_t slot, const XusbReport& report)> submit_xusb;
    std::function<void()> close_bus;
    std::function<void()> reset_probe;
};

class RealViGEmBusBackend {
public:
    RealViGEmBusBackend() = default;
    ~RealViGEmBusBackend() { close_bus(); }

    void reset_probe_cooldown() {
        std::lock_guard<std::mutex> lk(m_busMtx);
        m_hasProbeFail = false;
    }

    GamepadBackendOps make_ops() {
        GamepadBackendOps ops;
        ops.ensure_bus = [this](std::chrono::steady_clock::time_point now) { return ensure_bus(now); };
        ops.plug_slot = [this](uint8_t slot, GamepadBackendOps::RumbleCb cb) { return plug_slot(slot, std::move(cb)); };
        ops.unplug_slot = [this](uint8_t slot) { unplug_slot(slot); };
        ops.submit_xusb = [this](uint8_t slot, const XusbReport& rep) { return submit_xusb(slot, rep); };
        ops.close_bus = [this]() { close_bus(); };
        ops.reset_probe = [this]() { reset_probe_cooldown(); };
        return ops;
    }

    bool ensure_bus(std::chrono::steady_clock::time_point now) {
        std::lock_guard<std::mutex> lk(m_busMtx);
        if (m_hBus != INVALID_HANDLE_VALUE) {
            return true;
        }
        if (m_hasProbeFail && (now - m_lastProbeFail) < std::chrono::seconds(5)) {
            return false;
        }

        HDEVINFO devInfo = SetupDiGetClassDevsW(
            &kGuidDevInterfaceViGEmBus, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        if (devInfo == INVALID_HANDLE_VALUE) {
            m_hasProbeFail = true;
            m_lastProbeFail = now;
            return false;
        }

        HANDLE found = INVALID_HANDLE_VALUE;
        SP_DEVICE_INTERFACE_DATA ifData{};
        ifData.cbSize = sizeof(ifData);
        for (DWORD idx = 0; SetupDiEnumDeviceInterfaces(devInfo, nullptr, &kGuidDevInterfaceViGEmBus, idx, &ifData); ++idx) {
            DWORD reqSize = 0;
            SetupDiGetDeviceInterfaceDetailW(devInfo, &ifData, nullptr, 0, &reqSize, nullptr);
            if (reqSize == 0) continue;
            std::vector<uint8_t> detailBuf(reqSize);
            auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(detailBuf.data());
            detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
            if (!SetupDiGetDeviceInterfaceDetailW(devInfo, &ifData, detail, reqSize, nullptr, nullptr)) {
                continue;
            }

            HANDLE h = CreateFileW(
                detail->DevicePath,
                GENERIC_READ | GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr,
                OPEN_EXISTING,
                FILE_FLAG_OVERLAPPED,
                nullptr);
            if (h == INVALID_HANDLE_VALUE) {
                continue;
            }

            VigemCheckVersion chk{};
            DWORD unusedErr = 0;
            if (sync_ioctl(h, kIoctlVigemCheckVersion, &chk, sizeof(chk), &chk, sizeof(chk), unusedErr)) {
                found = h;
                break;
            }
            CloseHandle(h);
        }
        SetupDiDestroyDeviceInfoList(devInfo);

        if (found == INVALID_HANDLE_VALUE) {
            m_hasProbeFail = true;
            m_lastProbeFail = now;
            return false;
        }

        m_hBus = found;
        m_hasProbeFail = false;
        DESK2XR_LOG_INFO("[gamepad] Connected to ViGEmBus driver");
        return true;
    }

    bool plug_slot(uint8_t slot, GamepadBackendOps::RumbleCb onRumble) {
        if (slot >= 4) return false;
        HANDLE hBus = INVALID_HANDLE_VALUE;
        {
            std::lock_guard<std::mutex> lk(m_busMtx);
            hBus = m_hBus;
        }
        if (hBus == INVALID_HANDLE_VALUE) return false;

        const ULONG serialNo = static_cast<ULONG>(slot) + 1u;
        VigemPluginTarget plug{};
        plug.Size = sizeof(plug);
        plug.SerialNo = serialNo;
        plug.TargetType = 0; // Xbox360Wired
        plug.VendorId = 0x045Eu;
        plug.ProductId = 0x028Eu;

        DWORD err = 0;
        if (!sync_ioctl(hBus, kIoctlVigemPluginTarget, &plug, sizeof(plug), nullptr, 0, err)) {
            DESK2XR_LOG_WARN("[gamepad] IOCTL_VIGEM_PLUGIN_TARGET slot=%u failed (err=%lu)", slot, err);
            return false;
        }

        VigemWaitDeviceReady waitReady{};
        waitReady.Size = sizeof(waitReady);
        waitReady.SerialNo = serialNo;
        if (!sync_ioctl(hBus, kIoctlVigemWaitDeviceReady, &waitReady, sizeof(waitReady), nullptr, 0, err)) {
            if (err != ERROR_INVALID_FUNCTION && err != ERROR_NOT_SUPPORTED) {
                DESK2XR_LOG_WARN("[gamepad] IOCTL_VIGEM_WAIT_DEVICE_READY slot=%u err=%lu", slot, err);
            }
        }

        stop_notify_thread(slot);
        auto rt = std::make_unique<NotifyRuntime>();
        rt->cancelEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (rt->cancelEvent) {
            NotifyRuntime* rtPtr = rt.get();
            rt->thread = std::thread([hBus, slot, serialNo, rtPtr, cb = std::move(onRumble)]() {
                while (!rtPtr->stop.load(std::memory_order_acquire)) {
                    XusbRequestNotification req{};
                    req.Size = sizeof(req);
                    req.SerialNo = serialNo;
                    OVERLAPPED ov{};
                    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                    if (!ov.hEvent) break;

                    DWORD bytes = 0;
                    BOOL immediate = DeviceIoControl(
                        hBus, kIoctlXusbRequestNotification,
                        &req, sizeof(req), &req, sizeof(req), &bytes, &ov);
                    bool got = false;
                    if (immediate) {
                        got = true;
                    } else if (GetLastError() == ERROR_IO_PENDING) {
                        HANDLE waits[2] = { ov.hEvent, rtPtr->cancelEvent };
                        DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                        if (wr == WAIT_OBJECT_0) {
                            got = (GetOverlappedResult(hBus, &ov, &bytes, FALSE) != FALSE);
                        } else {
                            CancelIoEx(hBus, &ov);
                            GetOverlappedResult(hBus, &ov, &bytes, TRUE);
                            CloseHandle(ov.hEvent);
                            break;
                        }
                    } else {
                        CloseHandle(ov.hEvent);
                        break;
                    }
                    CloseHandle(ov.hEvent);
                    if (got && !rtPtr->stop.load(std::memory_order_acquire) && cb) {
                        cb(slot, req.LargeMotor, req.SmallMotor, req.LedNumber);
                    }
                }
            });
            m_notify[slot] = std::move(rt);
        }
        DESK2XR_LOG_INFO("[gamepad] Plugged virtual Xbox 360 slot=%u (serial=%lu)", slot, serialNo);
        return true;
    }

    void unplug_slot(uint8_t slot) {
        if (slot >= 4) return;
        stop_notify_thread(slot);
        HANDLE hBus = INVALID_HANDLE_VALUE;
        {
            std::lock_guard<std::mutex> lk(m_busMtx);
            hBus = m_hBus;
        }
        if (hBus == INVALID_HANDLE_VALUE) return;
        VigemUnplugTarget unplug{};
        unplug.Size = sizeof(unplug);
        unplug.SerialNo = static_cast<ULONG>(slot) + 1u;
        DWORD err = 0;
        sync_ioctl(hBus, kIoctlVigemUnplugTarget, &unplug, sizeof(unplug), nullptr, 0, err);
    }

    bool submit_xusb(uint8_t slot, const XusbReport& report) {
        if (slot >= 4) return false;
        HANDLE hBus = INVALID_HANDLE_VALUE;
        {
            std::lock_guard<std::mutex> lk(m_busMtx);
            hBus = m_hBus;
        }
        if (hBus == INVALID_HANDLE_VALUE) return false;
        XusbSubmitReport req{};
        req.Size = sizeof(req);
        req.SerialNo = static_cast<ULONG>(slot) + 1u;
        req.Report = report;
        DWORD err = 0;
        return sync_ioctl(hBus, kIoctlXusbSubmitReport, &req, sizeof(req), nullptr, 0, err);
    }

    void close_bus() {
        for (uint8_t s = 0; s < 4; ++s) {
            unplug_slot(s);
        }
        std::lock_guard<std::mutex> lk(m_busMtx);
        if (m_hBus != INVALID_HANDLE_VALUE) {
            CloseHandle(m_hBus);
            m_hBus = INVALID_HANDLE_VALUE;
        }
    }

private:
    struct NotifyRuntime {
        std::atomic<bool> stop{ false };
        HANDLE cancelEvent = nullptr;
        std::thread thread;
        ~NotifyRuntime() {
            stop.store(true, std::memory_order_release);
            if (cancelEvent) SetEvent(cancelEvent);
            if (thread.joinable()) thread.join();
            if (cancelEvent) CloseHandle(cancelEvent);
        }
    };

    void stop_notify_thread(uint8_t slot) {
        if (slot < 4) {
            m_notify[slot].reset();
        }
    }

    static bool sync_ioctl(HANDLE h, DWORD code, void* inBuf, DWORD inSz,
                           void* outBuf, DWORD outSz, DWORD& outErr) {
        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ov.hEvent) {
            outErr = GetLastError();
            return false;
        }
        DWORD bytes = 0;
        BOOL ok = DeviceIoControl(h, code, inBuf, inSz, outBuf, outSz, &bytes, &ov);
        if (!ok) {
            DWORD e = GetLastError();
            if (e == ERROR_IO_PENDING) {
                ok = GetOverlappedResult(h, &ov, &bytes, TRUE);
                outErr = ok ? ERROR_SUCCESS : GetLastError();
            } else {
                outErr = e;
            }
        } else {
            outErr = ERROR_SUCCESS;
        }
        CloseHandle(ov.hEvent);
        return ok != FALSE;
    }

    std::mutex m_busMtx;
    HANDLE m_hBus = INVALID_HANDLE_VALUE;
    bool m_hasProbeFail = false;
    std::chrono::steady_clock::time_point m_lastProbeFail{};
    std::array<std::unique_ptr<NotifyRuntime>, 4> m_notify;
};

class GamepadController {
public:
    using TimePoint = std::chrono::steady_clock::time_point;

    GamepadController()
        : m_backend(std::make_unique<RealViGEmBusBackend>()),
          m_ops(m_backend->make_ops()) {}

    explicit GamepadController(GamepadBackendOps customOps)
        : m_ops(std::move(customOps)) {}

    ~GamepadController() {
        unplug_all();
        if (m_ops.close_bus) m_ops.close_bus();
    }

    GamepadController(const GamepadController&) = delete;
    GamepadController& operator=(const GamepadController&) = delete;

    static constexpr auto kWatchdogTimeout = std::chrono::milliseconds(200);

    void apply_snapshot(const D2xGamepadPayload& p, TimePoint now = std::chrono::steady_clock::now()) {
        if (p.slot >= 4) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        auto& st = m_slots[p.slot];

        if (p.active == 0) {
            if (st.plugged) {
                XusbReport zero{};
                if (st.lastReport != zero && m_ops.submit_xusb) {
                    m_ops.submit_xusb(p.slot, zero);
                }
                if (m_ops.unplug_slot) m_ops.unplug_slot(p.slot);
                st.plugged = false;
                st.hasReport = false;
                st.isNonNeutral = false;
                st.lastReport = zero;
            }
            return;
        }

        if (!m_busReady) {
            if (m_ops.ensure_bus && m_ops.ensure_bus(now)) {
                m_busReady = true;
                m_missingNotified = false;
            } else {
                const bool nonNeutral =
                    (p.buttons != 0 || p.left_trigger != 0 || p.right_trigger != 0 ||
                     p.thumb_lx != 0 || p.thumb_ly != 0 || p.thumb_rx != 0 || p.thumb_ry != 0);
                if (nonNeutral && !m_missingNotified) {
                    m_missingNotified = true;
                    D2xGamepadFeedbackPayload fb{};
                    fb.slot = p.slot;
                    fb.status = D2X_GAMEPAD_STATUS_VIGEM_MISSING;
                    push_feedback(fb);
                }
                return;
            }
        }

        if (!st.plugged) {
            auto rumbleCb = [this](uint8_t s, uint8_t lm, uint8_t sm, uint8_t led) {
                D2xGamepadFeedbackPayload fb{};
                fb.slot = s;
                fb.status = D2X_GAMEPAD_STATUS_OK;
                fb.large_motor = lm;
                fb.small_motor = sm;
                fb.led_number = led;
                push_feedback(fb);
            };
            if (!m_ops.plug_slot || !m_ops.plug_slot(p.slot, std::move(rumbleCb))) {
                return;
            }
            st.plugged = true;
            st.hasReport = false;
            st.isNonNeutral = false;
            st.lastReport = XusbReport{};
        }

        XusbReport rep{};
        rep.wButtons = static_cast<USHORT>(p.buttons);
        rep.bLeftTrigger = p.left_trigger;
        rep.bRightTrigger = p.right_trigger;
        rep.sThumbLX = static_cast<SHORT>(p.thumb_lx);
        rep.sThumbLY = static_cast<SHORT>(p.thumb_ly);
        rep.sThumbRX = static_cast<SHORT>(p.thumb_rx);
        rep.sThumbRY = static_cast<SHORT>(p.thumb_ry);

        st.lastPacketAt = now;
        st.isNonNeutral = !rep.is_neutral();
        if (!st.hasReport || rep != st.lastReport) {
            if (m_ops.submit_xusb && !m_ops.submit_xusb(p.slot, rep)) {
                return;
            }
            st.lastReport = rep;
            st.hasReport = true;
        }
    }

    void tick_watchdog(TimePoint now = std::chrono::steady_clock::now()) {
        std::lock_guard<std::mutex> lk(m_mtx);
        for (uint8_t slot = 0; slot < 4; ++slot) {
            auto& st = m_slots[slot];
            if (!st.plugged || !st.isNonNeutral) continue;
            if ((now - st.lastPacketAt) >= kWatchdogTimeout) {
                XusbReport zero{};
                if (m_ops.submit_xusb) {
                    m_ops.submit_xusb(slot, zero);
                }
                st.lastReport = zero;
                st.hasReport = true;
                st.isNonNeutral = false;
            }
        }
    }

    void unplug_all() {
        std::lock_guard<std::mutex> lk(m_mtx);
        for (uint8_t slot = 0; slot < 4; ++slot) {
            auto& st = m_slots[slot];
            if (st.plugged) {
                XusbReport zero{};
                if (st.lastReport != zero && m_ops.submit_xusb) {
                    m_ops.submit_xusb(slot, zero);
                }
                if (m_ops.unplug_slot) m_ops.unplug_slot(slot);
                st.plugged = false;
                st.hasReport = false;
                st.isNonNeutral = false;
                st.lastReport = zero;
            }
        }
        m_missingNotified = false;
    }

    void reset_missing_state() {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_missingNotified = false;
        if (m_ops.reset_probe) {
            m_ops.reset_probe();
        }
    }

    uint64_t current_feedback_seq() const {
        std::lock_guard<std::mutex> lk(m_fbMtx);
        return m_fbSeq;
    }

    void push_feedback(const D2xGamepadFeedbackPayload& fb) {
        std::lock_guard<std::mutex> lk(m_fbMtx);
        if (!m_fbQueue.empty()) {
            const auto& back = m_fbQueue.back().payload;
            if (back.slot == fb.slot && back.status == fb.status &&
                back.large_motor == fb.large_motor && back.small_motor == fb.small_motor &&
                back.led_number == fb.led_number) {
                return;
            }
        }
        if (m_fbQueue.size() >= 16) {
            m_fbQueue.pop_front();
        }
        m_fbQueue.push_back({ ++m_fbSeq, fb });
    }

    bool poll_feedback(uint64_t& ioSeenSeq, D2xGamepadFeedbackPayload& out) {
        std::lock_guard<std::mutex> lk(m_fbMtx);
        for (const auto& item : m_fbQueue) {
            if (item.seq > ioSeenSeq) {
                ioSeenSeq = item.seq;
                out = item.payload;
                return true;
            }
        }
        ioSeenSeq = m_fbSeq;
        return false;
    }

private:
    struct SlotState {
        bool plugged = false;
        bool hasReport = false;
        bool isNonNeutral = false;
        XusbReport lastReport{};
        TimePoint lastPacketAt{};
    };

    struct FeedbackEntry {
        uint64_t seq = 0;
        D2xGamepadFeedbackPayload payload{};
    };

    std::unique_ptr<RealViGEmBusBackend> m_backend;
    GamepadBackendOps m_ops;
    std::mutex m_mtx;
    std::array<SlotState, 4> m_slots{};
    bool m_busReady = false;
    bool m_missingNotified = false;

    mutable std::mutex m_fbMtx;
    std::deque<FeedbackEntry> m_fbQueue;
    uint64_t m_fbSeq = 0;
};

inline bool test_gamepad_watchdog_and_vigem_self_test() {
    // 1) Missing ViGEmBus notification emission when non-neutral snapshot arrives
    {
        GamepadBackendOps noBus{};
        noBus.ensure_bus = [](auto) { return false; };
        GamepadController ctrl(noBus);
        uint64_t seen = ctrl.current_feedback_seq();

        D2xGamepadPayload snap{};
        snap.slot = 0;
        snap.active = 1;
        snap.buttons = 0x1000u; // XUSB_A
        ctrl.apply_snapshot(snap, std::chrono::steady_clock::now());

        D2xGamepadFeedbackPayload fb{};
        if (!ctrl.poll_feedback(seen, fb) || fb.status != D2X_GAMEPAD_STATUS_VIGEM_MISSING || fb.slot != 0) {
            std::fprintf(stderr, "FAIL [GamepadViGEm]: missing driver notification mismatch\n");
            return false;
        }
    }

    // 2) Plug-in, report fidelity, 200ms neutral watchdog, rumble callback, & explicit unplug
    {
        int plugCount = 0;
        int unplugCount = 0;
        std::vector<std::pair<uint8_t, XusbReport>> submitted;
        GamepadBackendOps::RumbleCb capturedRumble;

        GamepadBackendOps mock{};
        mock.ensure_bus = [](auto) { return true; };
        mock.plug_slot = [&](uint8_t, GamepadBackendOps::RumbleCb cb) {
            plugCount++;
            capturedRumble = std::move(cb);
            return true;
        };
        mock.unplug_slot = [&](uint8_t) { unplugCount++; };
        mock.submit_xusb = [&](uint8_t slot, const XusbReport& r) {
            submitted.push_back({ slot, r });
            return true;
        };
        mock.close_bus = []() {};

        GamepadController ctrl(mock);
        const auto t0 = std::chrono::steady_clock::now();

        D2xGamepadPayload snap{};
        snap.slot = 1;
        snap.active = 1;
        snap.buttons = 0x1000u; // A
        snap.left_trigger = 128;
        snap.right_trigger = 255;
        snap.thumb_lx = 12345;
        snap.thumb_ly = -20000;
        ctrl.apply_snapshot(snap, t0);

        if (plugCount != 1 || submitted.size() != 1 || submitted[0].first != 1 ||
            submitted[0].second.wButtons != 0x1000u || submitted[0].second.sThumbLX != 12345) {
            std::fprintf(stderr, "FAIL [GamepadViGEm]: plug/report fidelity mismatch\n");
            return false;
        }

        // 190ms elapsed: still within 200ms window -> must NOT zero yet
        ctrl.tick_watchdog(t0 + std::chrono::milliseconds(190));
        if (submitted.size() != 1) {
            std::fprintf(stderr, "FAIL [GamepadViGEm]: watchdog triggered prematurely\n");
            return false;
        }

        // 210ms elapsed: must neutralize sticks & buttons while leaving slot plugged
        ctrl.tick_watchdog(t0 + std::chrono::milliseconds(210));
        if (submitted.size() != 2 || !submitted.back().second.is_neutral() || unplugCount != 0) {
            std::fprintf(stderr, "FAIL [GamepadViGEm]: 200ms watchdog neutral/keep-plugged failed\n");
            return false;
        }

        // Rumble notification test
        uint64_t seen = ctrl.current_feedback_seq();
        if (!capturedRumble) return false;
        capturedRumble(1, 200, 90, 2);
        D2xGamepadFeedbackPayload fb{};
        if (!ctrl.poll_feedback(seen, fb) || fb.status != D2X_GAMEPAD_STATUS_OK ||
            fb.slot != 1 || fb.large_motor != 200 || fb.small_motor != 90 || fb.led_number != 2) {
            std::fprintf(stderr, "FAIL [GamepadViGEm]: rumble feedback capture mismatch\n");
            return false;
        }

        // Explicit unplug
        D2xGamepadPayload unplugPkt{};
        unplugPkt.slot = 1;
        unplugPkt.active = 0;
        ctrl.apply_snapshot(unplugPkt, t0 + std::chrono::milliseconds(220));
        if (unplugCount != 1) {
            std::fprintf(stderr, "FAIL [GamepadViGEm]: explicit unplug failed\n");
            return false;
        }
    }

    // 3) H2C KDE2 cipher roundtrip for D2X_CHAN_GAMEPAD feedback
    {
        V2SessionCiphers h2cSender, h2cReceiver;
        const std::string tok = "test_gamepad_token_0123456789abcdef";
        const std::string nonce = "00112233445566778899aabbccddeeff";
        if (!h2cSender.init(tok, nonce, D2X_DIR_H2C) || !h2cReceiver.init(tok, nonce, D2X_DIR_H2C)) {
            std::fprintf(stderr, "FAIL [GamepadViGEm]: H2C cipher init failed\n");
            return false;
        }
        D2xGamepadFeedbackPayload fb{};
        fb.slot = 0;
        fb.status = D2X_GAMEPAD_STATUS_OK;
        fb.large_motor = 255;
        fb.small_motor = 64;
        std::vector<uint8_t> frame;
        auto* txCh = h2cSender.channel(D2X_CHAN_GAMEPAD);
        auto* rxCh = h2cReceiver.channel(D2X_CHAN_GAMEPAD);
        if (!txCh || !rxCh ||
            !txCh->encrypt_kde2(D2X_TYPE_GAMEPAD_FEEDBACK, 0, 1ull,
                                reinterpret_cast<const uint8_t*>(&fb), sizeof(fb), frame)) {
            std::fprintf(stderr, "FAIL [GamepadViGEm]: H2C KDE2 encrypt failed\n");
            return false;
        }
        Kde2Header hdr{};
        std::memcpy(&hdr, frame.data(), sizeof(hdr));
        std::vector<uint8_t> dec;
        if (!rxCh->decrypt_kde2(hdr, frame.data() + sizeof(hdr),
                                frame.data() + sizeof(hdr) + hdr.payload_len, dec) ||
            dec.size() != sizeof(fb) || std::memcmp(dec.data(), &fb, sizeof(fb)) != 0) {
            std::fprintf(stderr, "FAIL [GamepadViGEm]: H2C KDE2 decrypt failed\n");
            return false;
        }
    }

    return true;
}

} // namespace desk2xr
