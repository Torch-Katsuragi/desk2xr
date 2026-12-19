#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>

namespace desk2xr {

namespace detail {

using SetProcessInformationFn = BOOL(WINAPI*)(HANDLE, PROCESS_INFORMATION_CLASS, LPVOID, DWORD);
using SetThreadInformationFn  = BOOL(WINAPI*)(HANDLE, THREAD_INFORMATION_CLASS, LPVOID, DWORD);

struct PowerThrottlingStateCompat {
    ULONG Version;
    ULONG ControlMask;
    ULONG StateMask;
};

constexpr ULONG kPowerThrottlingVersion = 1;
constexpr ULONG kExecSpeedFlag = 0x1;   // PROCESS_POWER_THROTTLING_EXECUTION_SPEED / THREAD_POWER_THROTTLING_EXECUTION_SPEED
constexpr ULONG kIgnoreTimerResFlag = 0x4; // PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION

} // namespace detail

inline void disable_current_process_power_throttling() {
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (!k32) return;
    auto fn = reinterpret_cast<detail::SetProcessInformationFn>(
        GetProcAddress(k32, "SetProcessInformation"));
    if (!fn) return;

    // Opt out of EcoQoS execution throttling and timer-resolution throttling on Windows 11.
    detail::PowerThrottlingStateCompat state{};
    state.Version = detail::kPowerThrottlingVersion;
    state.ControlMask = detail::kExecSpeedFlag | detail::kIgnoreTimerResFlag;
    state.StateMask = 0;
    if (!fn(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof(state))) {
        // Fallback for Windows 10 builds without IGNORE_TIMER_RESOLUTION support.
        state.ControlMask = detail::kExecSpeedFlag;
        state.StateMask = 0;
        fn(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof(state));
    }
}

inline void disable_current_thread_power_throttling() {
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (!k32) return;
    auto fn = reinterpret_cast<detail::SetThreadInformationFn>(
        GetProcAddress(k32, "SetThreadInformation"));
    if (!fn) return;

    detail::PowerThrottlingStateCompat state{};
    state.Version = detail::kPowerThrottlingVersion;
    state.ControlMask = detail::kExecSpeedFlag;
    state.StateMask = 0;
    fn(GetCurrentThread(), ThreadPowerThrottling, &state, sizeof(state));
}

inline void harden_realtime_process_qos() {
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
    disable_current_process_power_throttling();
}

struct ScopedThreadQoS {
    explicit ScopedThreadQoS(int targetPriority) {
        m_prevPriority = GetThreadPriority(GetCurrentThread());
        m_hasPrev = (m_prevPriority != THREAD_PRIORITY_ERROR_RETURN);
        SetThreadPriority(GetCurrentThread(), targetPriority);
        disable_current_thread_power_throttling();
    }

    ~ScopedThreadQoS() {
        if (m_hasPrev) {
            SetThreadPriority(GetCurrentThread(), m_prevPriority);
        }
    }

    ScopedThreadQoS(const ScopedThreadQoS&) = delete;
    ScopedThreadQoS& operator=(const ScopedThreadQoS&) = delete;

private:
    int m_prevPriority = THREAD_PRIORITY_NORMAL;
    bool m_hasPrev = false;
};

struct ScopedTimerResolution {
    explicit ScopedTimerResolution(UINT periodMs = 1u) : m_period(periodMs) {
        m_active = (timeBeginPeriod(m_period) == TIMERR_NOERROR);
    }

    ~ScopedTimerResolution() {
        if (m_active) {
            timeEndPeriod(m_period);
        }
    }

    bool is_active() const { return m_active; }

    ScopedTimerResolution(const ScopedTimerResolution&) = delete;
    ScopedTimerResolution& operator=(const ScopedTimerResolution&) = delete;

private:
    UINT m_period = 1u;
    bool m_active = false;
};

struct ScopedMmcssThreadQoS {
    explicit ScopedMmcssThreadQoS(const wchar_t* taskName = L"Games") {
        using AvSetFn = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
        using AvRevertFn = BOOL(WINAPI*)(HANDLE);
        static HMODULE avrtMod = LoadLibraryExW(L"avrt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        static AvSetFn pSet = avrtMod
            ? reinterpret_cast<AvSetFn>(GetProcAddress(avrtMod, "AvSetMmThreadCharacteristicsW"))
            : nullptr;
        static AvRevertFn pRevert = avrtMod
            ? reinterpret_cast<AvRevertFn>(GetProcAddress(avrtMod, "AvRevertMmThreadCharacteristics"))
            : nullptr;
        m_revertFn = pRevert;
        if (pSet && taskName) {
            DWORD taskIdx = 0;
            m_handle = pSet(taskName, &taskIdx);
        }
    }

    ~ScopedMmcssThreadQoS() {
        if (m_handle && m_revertFn) {
            m_revertFn(m_handle);
        }
    }

    bool is_active() const { return m_handle != nullptr; }

    ScopedMmcssThreadQoS(const ScopedMmcssThreadQoS&) = delete;
    ScopedMmcssThreadQoS& operator=(const ScopedMmcssThreadQoS&) = delete;

private:
    using AvRevertFn = BOOL(WINAPI*)(HANDLE);
    HANDLE m_handle = nullptr;
    AvRevertFn m_revertFn = nullptr;
};

inline bool test_qos_helpers() {
    DWORD cls = GetPriorityClass(GetCurrentProcess());
    if ((cls & (ABOVE_NORMAL_PRIORITY_CLASS | HIGH_PRIORITY_CLASS | REALTIME_PRIORITY_CLASS)) == 0) {
        return false;
    }
    int basePrio = GetThreadPriority(GetCurrentThread());
    if (basePrio == THREAD_PRIORITY_ERROR_RETURN) return false;
    bool raisedOk = false;
    {
        ScopedThreadQoS scoped(THREAD_PRIORITY_ABOVE_NORMAL);
        ScopedTimerResolution timerRes(1u);
        int cur = GetThreadPriority(GetCurrentThread());
        raisedOk = (cur == THREAD_PRIORITY_ABOVE_NORMAL || cur >= THREAD_PRIORITY_ABOVE_NORMAL);
    }
    int restored = GetThreadPriority(GetCurrentThread());
    return raisedOk && (restored == basePrio);
}

} // namespace desk2xr
