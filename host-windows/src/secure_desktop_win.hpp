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
#include <windows.h>
#include <winrt/base.h>

#include "capture.hpp"
#include "encoder_nvenc.hpp"
#include "thumbnail.hpp"
#include "stereo_detector_win.hpp"
#include "sys_bridge_win.hpp"

#include <chrono>
#include <cwchar>
#include <utility>

namespace desk2xr {

inline bool is_input_desktop_non_default() {
    HDESK hd = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (hd) {
        wchar_t deskName[128]{};
        DWORD needed = 0;
        bool nonDefault = GetUserObjectInformationW(hd, UOI_NAME, deskName, sizeof(deskName), &needed) &&
                          (_wcsicmp(deskName, L"Default") != 0);
        CloseDesktop(hd);
        return nonDefault;
    }
    return GetLastError() == ERROR_ACCESS_DENIED;
}

inline bool is_input_desktop_or_lock_cover_active() {
    return is_input_desktop_non_default() ||
           detail::is_lock_cover_active_on_current_thread_desktop();
}

inline constexpr int64_t kMaxCachedSecureFrameHoldMs = 2500;

inline bool should_hold_cached_secure_frame(
    bool sawLiveSecureVideoSinceEnter,
    int64_t msSinceLastLiveSecureVideo,
    int64_t maxHoldMs = kMaxCachedSecureFrameHoldMs
) noexcept {
    return sawLiveSecureVideoSinceEnter &&
           msSinceLastLiveSecureVideo >= 0 &&
           msSinceLastLiveSecureVideo <= maxHoldMs;
}

inline bool is_host_currently_locked() {
    return SysBridgeClient::instance().is_raw_secure_desktop_active() ||
           is_input_desktop_or_lock_cover_active();
}

// Per-session GPU device + staging textures that must be released together whenever the D3D11 device is replaced.
struct StreamGpuResources {
    D3DContext d3d;
    winrt::com_ptr<ID3D11Texture2D> frameCopy;
    winrt::com_ptr<ID3D11Texture2D> shellMaskedTex;
    winrt::com_ptr<ID3D11RenderTargetView> shellMaskedRtv;
    GpuThumbResources streamThumbRes;
    GpuNonBlackProbe nonBlackProbe;
    GpuTextureChangeDetector systrayChangeDet;
    GpuTextureChangeDetector popupChangeDet;
    GpuStereo3dDetector stereoDetector;

    void adopt_fresh_device(D3DContext&& fresh, VideoEncoder& enc) {
        enc.shutdown();
        frameCopy = nullptr;
        shellMaskedRtv = nullptr;
        shellMaskedTex = nullptr;
        streamThumbRes.reset();
        nonBlackProbe.reset();
        systrayChangeDet.reset();
        popupChangeDet.reset();
        stereoDetector.reset();
        d3d = std::move(fresh);
    }
};

// State machine coordinating WGC pause during Winlogon/UAC, DWM settle after unlock, and non-black frame recovery.
struct SecureDesktopTransition {
    enum class ExitAction {
        NotPending = 0,
        WaitSettle,
        ReturnedToSecure,
        ReadyToRebind
    };

    enum class VerifyResult {
        Inactive = 0,
        ConfirmedNonBlack,
        WaitNextProbe,
        RebindAgain,
        Exhausted
    };

    bool wasRawSecure = false;
    bool pendingSecureExitRebind = false;
    bool forceFreshD3dOnRebind = false;
    int postSecureVerifyRetriesLeft = 0;
    int lowFreqRecoveryRetriesLeft = 0;
    uint64_t lastVerifiedBlackSeq = 0;
    std::chrono::steady_clock::time_point secureExitTime{};
    std::chrono::steady_clock::time_point lastPostSecureVerifyTime{};
    std::chrono::steady_clock::time_point lastRawDesktopProbe{};
    bool cachedFallbackNonDefaultDesk = false;

    bool has_pending_post_unlock_verify() const {
        return postSecureVerifyRetriesLeft > 0 || lowFreqRecoveryRetriesLeft > 0;
    }

    void reset(bool initiallySecure, std::chrono::steady_clock::time_point now) {
        wasRawSecure = false;
        pendingSecureExitRebind = false;
        forceFreshD3dOnRebind = false;
        postSecureVerifyRetriesLeft = 0;
        lowFreqRecoveryRetriesLeft = 0;
        lastVerifiedBlackSeq = 0;
        secureExitTime = now;
        lastPostSecureVerifyTime = now;
        lastRawDesktopProbe = now - std::chrono::seconds(1);
        cachedFallbackNonDefaultDesk = initiallySecure;
    }

    template <typename FnProbeNonDefault>
    bool poll_is_secure(
        bool isWindow,
        bool sysBridgeRawSecure,
        std::chrono::steady_clock::time_point now,
        FnProbeNonDefault&& probeNonDefault
    ) {
        if (isWindow) return false;
        if (sysBridgeRawSecure) {
            cachedFallbackNonDefaultDesk = true;
            return true;
        }
        auto interval = (wasRawSecure || pendingSecureExitRebind || has_pending_post_unlock_verify())
            ? std::chrono::milliseconds(25)
            : std::chrono::milliseconds(45);
        if ((now - lastRawDesktopProbe) >= interval) {
            lastRawDesktopProbe = now;
            cachedFallbackNonDefaultDesk = probeNonDefault();
        }
        return cachedFallbackNonDefaultDesk;
    }

    struct HostSecureProbeCache {
        std::chrono::steady_clock::time_point lastProbe{};
        bool cachedNonDefault = false;
        bool initialized = false;

        template <typename FnProbeNonDefault>
        bool poll(
            bool sysBridgeRawSecure,
            std::chrono::steady_clock::time_point now,
            FnProbeNonDefault&& probeNonDefault
        ) {
            if (sysBridgeRawSecure) {
                cachedNonDefault = true;
                initialized = true;
                return true;
            }
            const auto interval = cachedNonDefault
                ? std::chrono::milliseconds(25)
                : std::chrono::milliseconds(45);
            if (!initialized || (now - lastProbe) >= interval) {
                initialized = true;
                lastProbe = now;
                cachedNonDefault = probeNonDefault();
            }
            return cachedNonDefault;
        }
    };

    void on_enter_secure() {
        wasRawSecure = true;
        pendingSecureExitRebind = false;
        postSecureVerifyRetriesLeft = 0;
        lowFreqRecoveryRetriesLeft = 0;
        lastVerifiedBlackSeq = 0;
    }

    void on_exit_secure(std::chrono::steady_clock::time_point now) {
        wasRawSecure = false;
        pendingSecureExitRebind = true;
        forceFreshD3dOnRebind = false;
        postSecureVerifyRetriesLeft = 4;
        lowFreqRecoveryRetriesLeft = 2;
        lastVerifiedBlackSeq = 0;
        secureExitTime = now;
        lastPostSecureVerifyTime = now;
    }

    void on_rebind_completed(std::chrono::steady_clock::time_point now) {
        lastVerifiedBlackSeq = 0;
        if (has_pending_post_unlock_verify()) {
            lastPostSecureVerifyTime = now;
        }
    }

    template <typename FnProbeNonDefault>
    ExitAction check_exit_rebind(
        std::chrono::steady_clock::time_point now,
        FnProbeNonDefault&& probeNonDefault,
        bool& wgcNeedsInitialBind
    ) {
        if (!pendingSecureExitRebind) return ExitAction::NotPending;
        if ((now - secureExitTime) < std::chrono::milliseconds(120)) {
            return ExitAction::WaitSettle;
        }
        if (probeNonDefault()) {
            cachedFallbackNonDefaultDesk = true;
            lastRawDesktopProbe = now;
            return ExitAction::ReturnedToSecure;
        }
        pendingSecureExitRebind = false;
        wgcNeedsInitialBind = false;
        lastPostSecureVerifyTime = now;
        lastVerifiedBlackSeq = 0;
        return ExitAction::ReadyToRebind;
    }

    template <typename FnIsNonBlack>
    VerifyResult verify_post_unlock_frame(
        std::chrono::steady_clock::time_point now,
        uint64_t frameSeq,
        FnIsNonBlack&& checkNonBlack
    ) {
        if (!has_pending_post_unlock_verify()) return VerifyResult::Inactive;
        if (frameSeq == 0 || frameSeq != lastVerifiedBlackSeq) {
            if (checkNonBlack()) {
                postSecureVerifyRetriesLeft = 0;
                lowFreqRecoveryRetriesLeft = 0;
                forceFreshD3dOnRebind = false;
                lastVerifiedBlackSeq = 0;
                return VerifyResult::ConfirmedNonBlack;
            }
            lastVerifiedBlackSeq = frameSeq;
        }
        if (postSecureVerifyRetriesLeft > 0) {
            if ((now - lastPostSecureVerifyTime) < std::chrono::milliseconds(450)) {
                return VerifyResult::WaitNextProbe;
            }
            lastPostSecureVerifyTime = now;
            --postSecureVerifyRetriesLeft;
            if (postSecureVerifyRetriesLeft > 0) {
                forceFreshD3dOnRebind = (postSecureVerifyRetriesLeft <= 2);
                lastVerifiedBlackSeq = 0;
                return VerifyResult::RebindAgain;
            }
            if (lowFreqRecoveryRetriesLeft > 0) {
                return VerifyResult::WaitNextProbe;
            }
            return VerifyResult::Exhausted;
        }
        if ((now - lastPostSecureVerifyTime) < std::chrono::milliseconds(3000)) {
            return VerifyResult::WaitNextProbe;
        }
        lastPostSecureVerifyTime = now;
        --lowFreqRecoveryRetriesLeft;
        if (lowFreqRecoveryRetriesLeft > 0) {
            forceFreshD3dOnRebind = true;
            lastVerifiedBlackSeq = 0;
            return VerifyResult::RebindAgain;
        }
        return VerifyResult::Exhausted;
    }
};

inline bool test_secure_desktop_transition_self_test() {
    auto t0 = std::chrono::steady_clock::now();
    SecureDesktopTransition st;
    st.reset(false, t0);

    bool sysRaw = false;
    bool nonDef = false;
    auto probe = [&]() { return nonDef; };

    // Idle polling caches for 45ms, then picks up non-default desktop.
    if (st.poll_is_secure(false, sysRaw, t0, probe)) return false;
    nonDef = true;
    if (st.poll_is_secure(false, sysRaw, t0 + std::chrono::milliseconds(20), probe)) return false;
    if (!st.poll_is_secure(false, sysRaw, t0 + std::chrono::milliseconds(50), probe)) return false;

    st.on_enter_secure();
    if (!st.wasRawSecure || st.pendingSecureExitRebind || st.postSecureVerifyRetriesLeft != 0) return false;

    // Exit secure desktop at t1: should wait 120ms, bounce if Winlogon returns, then rebind when clear.
    auto t1 = t0 + std::chrono::milliseconds(300);
    bool wgcNeedsBind = true;
    st.on_exit_secure(t1);
    if (st.check_exit_rebind(t1 + std::chrono::milliseconds(60), probe, wgcNeedsBind) !=
        SecureDesktopTransition::ExitAction::WaitSettle) {
        return false;
    }
    if (st.check_exit_rebind(t1 + std::chrono::milliseconds(130), probe, wgcNeedsBind) !=
        SecureDesktopTransition::ExitAction::ReturnedToSecure) {
        return false;
    }
    nonDef = false;
    if (st.check_exit_rebind(t1 + std::chrono::milliseconds(140), probe, wgcNeedsBind) !=
        SecureDesktopTransition::ExitAction::ReadyToRebind || wgcNeedsBind) {
        return false;
    }

    // Black frames after unlock: duplicate frameSeq skips GPU probe; wait 450ms between attempts.
    auto t2 = t1 + std::chrono::milliseconds(140);
    bool hasContent = false;
    int probeCalls = 0;
    auto checkContent = [&]() { ++probeCalls; return hasContent; };
    if (st.verify_post_unlock_frame(t2 + std::chrono::milliseconds(100), 101, checkContent) !=
        SecureDesktopTransition::VerifyResult::WaitNextProbe || probeCalls != 1) {
        return false;
    }
    // Same frameSeq within settle window should NOT invoke checkContent again.
    if (st.verify_post_unlock_frame(t2 + std::chrono::milliseconds(200), 101, checkContent) !=
        SecureDesktopTransition::VerifyResult::WaitNextProbe || probeCalls != 1) {
        return false;
    }
    // Retry 4 -> 3 (fresh D3D false)
    if (st.verify_post_unlock_frame(t2 + std::chrono::milliseconds(460), 101, checkContent) !=
        SecureDesktopTransition::VerifyResult::RebindAgain || st.forceFreshD3dOnRebind ||
        st.postSecureVerifyRetriesLeft != 3) {
        return false;
    }
    // Even if rebind takes 1200ms blocking, on_rebind_completed resets the 450ms settle window.
    auto t3 = t2 + std::chrono::milliseconds(1660);
    st.on_rebind_completed(t3);
    if (st.verify_post_unlock_frame(t3 + std::chrono::milliseconds(50), 102, checkContent) !=
        SecureDesktopTransition::VerifyResult::WaitNextProbe) {
        return false;
    }
    // Retry 3 -> 2 (fresh D3D true)
    if (st.verify_post_unlock_frame(t3 + std::chrono::milliseconds(460), 102, checkContent) !=
        SecureDesktopTransition::VerifyResult::RebindAgain || !st.forceFreshD3dOnRebind ||
        st.postSecureVerifyRetriesLeft != 2) {
        return false;
    }

    // First non-black frame clears both fast & low-freq retries and resets escalation flag.
    hasContent = true;
    if (st.verify_post_unlock_frame(t3 + std::chrono::milliseconds(500), 103, checkContent) !=
        SecureDesktopTransition::VerifyResult::ConfirmedNonBlack ||
        st.has_pending_post_unlock_verify() || st.forceFreshD3dOnRebind) {
        return false;
    }
    if (!should_hold_cached_secure_frame(true, 0) ||
        !should_hold_cached_secure_frame(true, kMaxCachedSecureFrameHoldMs) ||
        should_hold_cached_secure_frame(true, kMaxCachedSecureFrameHoldMs + 1) ||
        should_hold_cached_secure_frame(false, 0) ||
        should_hold_cached_secure_frame(true, -1)) {
        return false;
    }
    return true;
}

} // namespace desk2xr
