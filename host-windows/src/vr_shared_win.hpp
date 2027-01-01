#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <sddl.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace desk2xr {

static constexpr const wchar_t* kVrStateShmLocalName = L"Local\\Desk2XRVrStateShm_v1";
static constexpr const wchar_t* kVrIpcPipeName       = L"\\\\.\\pipe\\Desk2XRVrIpc";

// Grants SYSTEM, Administrators, and Interactive Users full access, Authenticated Users RW,
// with a Medium Integrity mandatory label so non-elevated SteamVR/vrserver can always connect
// even if the host process starts elevated.
static constexpr const wchar_t* kVrIpcMediumIntegritySddl =
    L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;IU)(A;;GRGW;;;AU)S:(ML;;NW;;;ME)";

struct VrScopedIpcSecurity {
    SECURITY_ATTRIBUTES sa{};
    PSECURITY_DESCRIPTOR sd = nullptr;
    bool valid = false;

    explicit VrScopedIpcSecurity(const wchar_t* sddl = kVrIpcMediumIntegritySddl) {
        if (sddl && ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr)) {
            sa.nLength = sizeof(sa);
            sa.lpSecurityDescriptor = sd;
            sa.bInheritHandle = FALSE;
            valid = true;
        }
    }
    ~VrScopedIpcSecurity() {
        if (sd) LocalFree(sd);
    }
    VrScopedIpcSecurity(const VrScopedIpcSecurity&) = delete;
    VrScopedIpcSecurity& operator=(const VrScopedIpcSecurity&) = delete;
};

static constexpr uint32_t kVrStateShmMagic   = 0x44325652u; // "D2VR"
static constexpr uint32_t kVrStateShmVersion = 1u;
static constexpr uint32_t kVrShmSlotCount    = 2u;
static constexpr uint32_t kVrHandBoneCount   = 26u;
static constexpr uint32_t kVrOpenVrBoneCount = 31u;
static constexpr uint32_t kVrMaxTrackers     = 8u;
static constexpr uint32_t kVrMaxSubmitLayers = 4u;

// Virtual controller button bitmask shared between host, client, and OpenVR driver.
static constexpr uint32_t kVrBtnTriggerClick    = 1u << 0;
static constexpr uint32_t kVrBtnGripClick       = 1u << 1;
static constexpr uint32_t kVrBtnThumbstickClick = 1u << 2;
static constexpr uint32_t kVrBtnA               = 1u << 3;
static constexpr uint32_t kVrBtnB               = 1u << 4;
static constexpr uint32_t kVrBtnSystem          = 1u << 5;
static constexpr uint32_t kVrBtnMenu            = 1u << 6;
static constexpr uint32_t kVrBtnTriggerTouch    = 1u << 7;
static constexpr uint32_t kVrBtnGripTouch       = 1u << 8;
static constexpr uint32_t kVrBtnThumbTouch      = 1u << 9;
static constexpr uint32_t kVrBtnTouchValid      = 1u << 10;

// Bitflags in VrControllerState::bonesValid (and low bits of VrHandSkeletonWirePayload::flags).
static constexpr uint32_t kVrBoneFlagBonesValid     = 1u << 0;
static constexpr uint32_t kVrBoneFlagSystemRayValid = 1u << 1;
static constexpr uint32_t kVrBoneFlagRawPose        = 1u << 2;
static constexpr uint32_t kVrBoneFlagFingerAngles   = 1u << 3;

static constexpr uint16_t kVrTurnImpulseMagic    = 0x5452u; // "TR"
static constexpr uint16_t kVrMouseFlagHasButtons = 1u << 0;
static constexpr uint16_t kVrMouseFlagLeftDown   = 1u << 1;
static constexpr uint16_t kVrMouseFlagRightDown  = 1u << 2;
static constexpr uint16_t kVrMouseFlagMiddleDown = 1u << 3;
static constexpr uint16_t kVrMouseFlagHasWheel   = 1u << 4;

// Bitflags packed into D2xVrSessionConfigPayload::reserved.
static constexpr uint16_t kVrCfgFlagFocusedValid  = 1u << 0;
static constexpr uint16_t kVrCfgFlagFocusedValue  = 1u << 1;
static constexpr uint16_t kVrCfgFlagMicMutedValid = 1u << 2;
static constexpr uint16_t kVrCfgFlagMicMutedValue = 1u << 3;
static constexpr uint16_t kVrCfgFlagTextModeValid     = 1u << 4;
static constexpr uint16_t kVrCfgFlagTextModeValue     = 1u << 5;
static constexpr uint16_t kVrCfgFlagCtrlModeValid     = 1u << 6;
static constexpr uint16_t kVrCfgCtrlModeShift         = 7u;  // bits 7..8 (0=Auto, 1=AlwaysOn, 2=Off)
static constexpr uint16_t kVrCfgFlagInputProfileValid = 1u << 9;
static constexpr uint16_t kVrCfgInputProfileShift     = 10u; // bits 10..11 (0=Auto, 1=VrChat, 2=Generic)
static constexpr uint16_t kVrCfgFlagRightTurnValid    = 1u << 12;
static constexpr uint16_t kVrCfgRightTurnShift        = 13u; // bits 13..14 (0=FollowProfile, 1=RightStickX, 2=HmdYaw)

// Bitmask packed into VrStateSlot::reserved0 (preserves exact SHM layout).
static constexpr uint32_t kVrSlotCtrlModeMask      = 0x3u;
static constexpr uint64_t kVrExtCtrlReleaseGraceNs = 1500000000ULL;

enum class VrVirtualCtrlMode : uint8_t {
    Auto     = 0,
    AlwaysOn = 1,
    Off      = 2,
};

enum class VrInputProfile : uint8_t {
    Auto    = 0,
    VrChat  = 1,
    Generic = 2,
};

enum class VrRightTurnMode : uint8_t {
    FollowProfile = 0,
    RightStickX   = 1,
    HmdYaw        = 2,
};

inline constexpr VrVirtualCtrlMode vr_virtual_ctrl_mode_from_u32(uint32_t v) noexcept {
    if (v <= 2u) return static_cast<VrVirtualCtrlMode>(v);
    return VrVirtualCtrlMode::Auto;
}

inline constexpr VrInputProfile vr_input_profile_from_u32(uint32_t v) noexcept {
    if (v <= 2u) return static_cast<VrInputProfile>(v);
    return VrInputProfile::Auto;
}

inline constexpr VrRightTurnMode vr_right_turn_mode_from_u32(uint32_t v) noexcept {
    if (v <= 2u) return static_cast<VrRightTurnMode>(v);
    return VrRightTurnMode::FollowProfile;
}

inline constexpr bool vr_should_enable_virtual_controllers(
    VrVirtualCtrlMode mode,
    bool hmdConnected,
    uint32_t externalCtrlCount,
    bool initialScanDone,
    uint64_t nowNs,
    uint64_t lastExternalSeenNs) noexcept {
    if (!hmdConnected || mode == VrVirtualCtrlMode::Off) {
        return false;
    }
    if (mode == VrVirtualCtrlMode::AlwaysOn) {
        return true;
    }
    // Auto: yield strictly when any external controller is present or during post-disconnect grace.
    if (!initialScanDone || externalCtrlCount > 0u) {
        return false;
    }
    if (lastExternalSeenNs != 0ULL && nowNs >= lastExternalSeenNs &&
        (nowNs - lastExternalSeenNs) < kVrExtCtrlReleaseGraceNs) {
        return false;
    }
    return true;
}

static constexpr uint8_t kVrKeyFlagExtended = 1u << 0;

static constexpr uint32_t kVrIpcMagic   = 0x49563244u; // "D2VI"
static constexpr uint16_t kVrIpcVersion = 1u;

enum class VrQualityTier : uint8_t {
    Light    = 0, // 2560x800 @ 72Hz (per-eye 1280x800)
    Standard = 1, // 3200x1000 @ 72Hz (per-eye 1600x1000, default)
    Native   = 2, // 3840x1200 @ 72Hz (per-eye 1920x1200)
    Smooth90 = 3, // 2560x800 @ 90Hz (per-eye 1280x800)
};

struct VrQualityTierSpec {
    VrQualityTier tier;
    uint32_t sbsWidth;
    uint32_t sbsHeight;
    uint32_t eyeWidth;
    uint32_t eyeHeight;
    uint32_t fps;
    float    overscanScale;
};

inline constexpr VrQualityTierSpec vr_quality_tier_spec(VrQualityTier tier) noexcept {
    switch (tier) {
    case VrQualityTier::Light:
        return { VrQualityTier::Light, 2560u, 800u, 1280u, 800u, 72u, 1.08f };
    case VrQualityTier::Native:
        return { VrQualityTier::Native, 3840u, 1200u, 1920u, 1200u, 72u, 1.08f };
    case VrQualityTier::Smooth90:
        return { VrQualityTier::Smooth90, 2560u, 800u, 1280u, 800u, 90u, 1.08f };
    case VrQualityTier::Standard:
    default:
        return { VrQualityTier::Standard, 3200u, 1000u, 1600u, 1000u, 72u, 1.08f };
    }
}

inline constexpr VrQualityTier vr_quality_tier_from_u32(uint32_t v) noexcept {
    if (v <= 3u) return static_cast<VrQualityTier>(v);
    return VrQualityTier::Standard;
}

static constexpr float kVrDefaultDiagonalFovDeg = 70.0f;
static constexpr float kVrDefaultEyeAspect = 1.6f;
static constexpr float kVrDefaultIpdMeters = 0.063f;
static constexpr float kVrDefaultOverscanScale = 1.08f;
static constexpr float kVrQuadDistanceMeters = 6.0f;
static constexpr float kVrNarrowFovVerticalDegThreshold = 55.0f;

struct VrOpticsParams {
    bool  valid = false;
    float tanHalfH = 0.0f;
    float tanUp = 0.0f;
    float tanDown = 0.0f;
    float ipdMeters = kVrDefaultIpdMeters;
    float overscanScale = kVrDefaultOverscanScale;
    float hudFitScale = 1.0f;
};

struct VrProjectionResult {
    float leftEye[4];  // left (<0), right (>0), top (<0), bottom (>0)
    float rightEye[4]; // left (<0), right (>0), top (<0), bottom (>0)
    float ipdMeters;
    float aspect;
};

struct VrShmOpticsSnapshot {
    uint32_t opticsGen = 0u;
    float    projTanHalfH = 0.0f;
    float    projTanUp = 0.0f;
    float    projTanDown = 0.0f;
    float    ipdMeters = kVrDefaultIpdMeters;
};

inline uint32_t vr_float_to_u32(float f) noexcept {
    uint32_t u = 0u;
    std::memcpy(&u, &f, sizeof(u));
    return u;
}

inline float vr_u32_to_float(uint32_t u) noexcept {
    float f = 0.0f;
    std::memcpy(&f, &u, sizeof(f));
    return f;
}

inline VrOpticsParams vr_sanitize_optics(const VrOpticsParams& in) noexcept {
    constexpr double kRadToDeg = 57.2957795130823208768;
    VrOpticsParams out = in;
    out.ipdMeters = std::isfinite(in.ipdMeters) ? std::clamp(in.ipdMeters, 0.045f, 0.085f) : kVrDefaultIpdMeters;
    out.overscanScale = std::isfinite(in.overscanScale) ? std::clamp(in.overscanScale, 1.00f, 1.25f) : kVrDefaultOverscanScale;
    out.hudFitScale = std::isfinite(in.hudFitScale) ? std::clamp(in.hudFitScale, 1.00f, 2.00f) : 1.0f;

    const bool tansFinite = std::isfinite(in.tanHalfH) && std::isfinite(in.tanUp) && std::isfinite(in.tanDown);
    if (in.valid && tansFinite &&
        in.tanHalfH >= 0.15f && in.tanHalfH <= 1.65f &&
        in.tanUp >= 0.15f && in.tanUp <= 1.65f &&
        in.tanDown >= 0.15f && in.tanDown <= 1.65f) {
        out.valid = true;
        out.tanHalfH = std::clamp(in.tanHalfH, 0.15f, 1.65f);
        out.tanUp = std::clamp(in.tanUp, 0.15f, 1.65f);
        out.tanDown = std::clamp(in.tanDown, 0.15f, 1.65f);
        const float vFovDeg = static_cast<float>((std::atan(out.tanUp) + std::atan(out.tanDown)) * kRadToDeg);
        if (vFovDeg >= kVrNarrowFovVerticalDegThreshold) {
            out.hudFitScale = 1.0f;
        }
    } else {
        out.valid = false;
        out.tanHalfH = 0.0f;
        out.tanUp = 0.0f;
        out.tanDown = 0.0f;
    }
    return out;
}

inline VrProjectionResult vr_compute_projection_from_optics(
    const VrOpticsParams& raw,
    VrQualityTier tier = VrQualityTier::Standard) noexcept {
    constexpr double kPi = 3.14159265358979323846;
    (void)tier;
    const VrOpticsParams opt = vr_sanitize_optics(raw);
    const float scale = opt.overscanScale * opt.hudFitScale;
    float projH = 0.0f;
    float projU = 0.0f;
    float projD = 0.0f;
    if (opt.valid) {
        projH = std::clamp(opt.tanHalfH * scale, 0.15f, 2.50f);
        projU = std::clamp(opt.tanUp * scale, 0.15f, 2.50f);
        projD = std::clamp(opt.tanDown * scale, 0.15f, 2.50f);
    } else {
        const float halfDiagRad = static_cast<float>((kVrDefaultDiagonalFovDeg * 0.5) * (kPi / 180.0));
        const float tanHalfDiag = std::tan(halfDiagRad) * scale;
        const float denom = std::sqrt(kVrDefaultEyeAspect * kVrDefaultEyeAspect + 1.0f);
        projH = std::clamp(tanHalfDiag * (kVrDefaultEyeAspect / denom), 0.15f, 2.50f);
        const float halfV = std::clamp(tanHalfDiag * (1.0f / denom), 0.15f, 2.50f);
        projU = halfV;
        projD = halfV;
    }
    const float ipd = opt.ipdMeters;
    const float ipdShift = (ipd * 0.5f) / kVrQuadDistanceMeters;
    // OpenVR ComposeProjection convention: pfTop maps to y_ndc=-1 (bottom of DX texture)
    // and pfBottom maps to y_ndc=+1 (top of DX texture), so pfTop = -tanDown and pfBottom = +tanUp.
    VrProjectionResult res{};
    res.leftEye[0] = -projH + ipdShift;
    res.leftEye[1] =  projH + ipdShift;
    res.leftEye[2] = -projD;
    res.leftEye[3] =  projU;
    res.rightEye[0] = -projH - ipdShift;
    res.rightEye[1] =  projH - ipdShift;
    res.rightEye[2] = -projD;
    res.rightEye[3] =  projU;
    res.ipdMeters = ipd;
    res.aspect = (2.0f * projH) / std::max(0.05f, projU + projD);
    return res;
}

inline void vr_compute_optics_eye_resolution(
    VrQualityTier tier,
    const VrOpticsParams& raw,
    uint32_t& outEyeW,
    uint32_t& outEyeH) noexcept {
    const VrQualityTierSpec spec = vr_quality_tier_spec(tier);
    const VrOpticsParams opt = vr_sanitize_optics(raw);
    if (!opt.valid) {
        outEyeW = spec.eyeWidth;
        outEyeH = spec.eyeHeight;
        return;
    }
    const float aspect = std::clamp((2.0f * opt.tanHalfH) / std::max(0.05f, opt.tanUp + opt.tanDown), 0.75f, 2.15f);
    const double area = static_cast<double>(spec.eyeWidth) * static_cast<double>(spec.eyeHeight);
    auto round16 = [](double v, uint32_t lo, uint32_t hi) noexcept -> uint32_t {
        uint32_t u = static_cast<uint32_t>(std::lround(std::max(0.0, v)));
        u = ((u + 8u) / 16u) * 16u;
        return std::clamp(u, lo, hi);
    };
    outEyeW = round16(std::sqrt(area * static_cast<double>(aspect)), 640u, 1920u);
    outEyeH = round16(static_cast<double>(outEyeW) / static_cast<double>(aspect), 480u, 1920u);
}

// Unified coordinate convention:
// - Internal / OpenXR / OpenVR world: right-handed (+X right, +Y up, -Z forward, meters).
// - External left-handed (Unity / OSC): left-handed (+X right, +Y up, +Z forward, meters).
// - Camera / OpenCV normalized space: (+X right, +Y down, +Z forward).
// - Quaternions in VrQuat / SHM arrays are stored as {x, y, z, w}.
//   NOTE: OpenVR vr::HmdQuaternion_t uses {w, x, y, z} ordering.

struct VrVec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct VrQuat {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;
};

inline VrQuat vr_quat_normalize(VrQuat q) noexcept {
    const float lenSq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (!(lenSq > 1e-12f)) {
        return { 0.0f, 0.0f, 0.0f, 1.0f };
    }
    const float invLen = 1.0f / std::sqrt(lenSq);
    return { q.x * invLen, q.y * invLen, q.z * invLen, q.w * invLen };
}

inline constexpr VrQuat vr_quat_conj(VrQuat q) noexcept {
    return { -q.x, -q.y, -q.z, q.w };
}

inline constexpr VrQuat vr_quat_mul(VrQuat a, VrQuat b) noexcept {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
    };
}

inline constexpr VrVec3 vr_quat_rotate(VrQuat q, VrVec3 v) noexcept {
    const float tx = 2.0f * (q.y * v.z - q.z * v.y);
    const float ty = 2.0f * (q.z * v.x - q.x * v.z);
    const float tz = 2.0f * (q.x * v.y - q.y * v.x);
    return {
        v.x + q.w * tx + (q.y * tz - q.z * ty),
        v.y + q.w * ty + (q.z * tx - q.x * tz),
        v.z + q.w * tz + (q.x * ty - q.y * tx)
    };
}

// Standard OpenXR (XR_EXT_hand_tracking) <-> OpenVR (reference hand skeleton) basis conversion constants.
// OpenXR: -Z distal, +Y dorsal, +X right.
// OpenVR wrist: -Z distal, +Y radial/thumb, palm inward (+X left, -X right).
//   Left  wrist: v_ovr = RotZ(+90 deg) * v_oxr
//   Right wrist: v_ovr = RotZ(-90 deg) * v_oxr
// OpenVR finger bone local frame:
//   Left  finger: +X distal, +Y palm, +Z ulnar (positive Z curls inward)
//   Right finger: -X distal, +Y dorsal, +Z radial (positive Z curls inward)
static constexpr float kVrSqrtHalf = 0.7071067811865475f;
static constexpr VrQuat kVrOxrToOvrWristLeft   = { 0.0f, 0.0f,  kVrSqrtHalf, kVrSqrtHalf };
static constexpr VrQuat kVrOxrToOvrWristRight  = { 0.0f, 0.0f, -kVrSqrtHalf, kVrSqrtHalf };
static constexpr VrQuat kVrOvrBoneFromOxrLeft  = { -kVrSqrtHalf, 0.0f,  kVrSqrtHalf, 0.0f };
static constexpr VrQuat kVrOvrBoneFromOxrRight = {  0.0f, -kVrSqrtHalf, 0.0f, kVrSqrtHalf };

inline VrQuat vr_openxr_wrist_to_openvr(VrQuat oxrWristQuat, bool isRight) noexcept {
    const VrQuat qWConv = isRight ? kVrOxrToOvrWristRight : kVrOxrToOvrWristLeft;
    return vr_quat_normalize(vr_quat_mul(oxrWristQuat, vr_quat_conj(qWConv)));
}

// Knuckles-compatible /pose/raw -> /pose/tip offset (-40 deg pitch around X, -/+5 deg yaw around Y).
inline VrQuat vr_knuckles_tip_offset(bool isRight) noexcept {
    const VrQuat qPitch{ -0.34202014f, 0.0f, 0.0f, 0.93969262f };
    const VrQuat qYaw{ 0.0f, isRight ? 0.04361939f : -0.04361939f, 0.0f, 0.99904822f };
    return vr_quat_normalize(vr_quat_mul(qYaw, qPitch));
}

inline VrVec3 vr_knuckles_tip_origin(bool isRight) noexcept {
    return { isRight ? -0.006f : 0.006f, -0.015f, 0.020f };
}

inline VrQuat vr_quat_from_axis_angle_deg(float ax, float ay, float az, float deg) noexcept {
    const float half = deg * 0.5f * (3.14159265f / 180.0f);
    const float s = std::sin(half);
    return { ax * s, ay * s, az * s, std::cos(half) };
}

// Standard Touch controller /pose/raw -> /pose/tip offset (-37.4 deg pitch around X, 0 yaw).
inline VrQuat vr_touch_tip_offset() noexcept {
    return { -0.32061298f, 0.0f, 0.0f, 0.94721028f };
}

inline VrVec3 vr_touch_tip_origin(bool isRight) noexcept {
    return { isRight ? -0.016694f : 0.016694f, -0.025220f, 0.024687f };
}

// Converts a row-major OpenVR HmdMatrix34_t (m[r*4 + c]) into position {x,y,z}
// and unit quaternion {x,y,z,w}. Returns false on non-finite or uninitialized matrices.
inline bool vr_mat34_to_pose(const float m[12], float outPos[3], float outQuat[4]) noexcept {
    if (!m || !outPos || !outQuat) return false;
    for (int i = 0; i < 12; ++i) {
        if (!std::isfinite(m[i])) return false;
    }
    const float r00 = m[0], r01 = m[1], r02 = m[2];
    const float r10 = m[4], r11 = m[5], r12 = m[6];
    const float r20 = m[8], r21 = m[9], r22 = m[10];

    const float c0 = std::sqrt(r00 * r00 + r10 * r10 + r20 * r20);
    const float c1 = std::sqrt(r01 * r01 + r11 * r11 + r21 * r21);
    const float c2 = std::sqrt(r02 * r02 + r12 * r12 + r22 * r22);
    if (c0 < 0.5f || c0 > 1.5f || c1 < 0.5f || c1 > 1.5f || c2 < 0.5f || c2 > 1.5f) {
        return false;
    }

    float qx = 0.0f, qy = 0.0f, qz = 0.0f, qw = 1.0f;
    const float tr = r00 + r11 + r22;
    if (tr > 0.0f) {
        const float S = 2.0f * std::sqrt(tr + 1.0f);
        qw = 0.25f * S;
        qx = (r21 - r12) / S;
        qy = (r02 - r20) / S;
        qz = (r10 - r01) / S;
    } else if (r00 > r11 && r00 > r22) {
        const float S = 2.0f * std::sqrt(1.0f + r00 - r11 - r22);
        qw = (r21 - r12) / S;
        qx = 0.25f * S;
        qy = (r01 + r10) / S;
        qz = (r02 + r20) / S;
    } else if (r11 > r22) {
        const float S = 2.0f * std::sqrt(1.0f + r11 - r00 - r22);
        qw = (r02 - r20) / S;
        qx = (r01 + r10) / S;
        qy = 0.25f * S;
        qz = (r12 + r21) / S;
    } else {
        const float S = 2.0f * std::sqrt(1.0f + r22 - r00 - r11);
        qw = (r10 - r01) / S;
        qx = (r02 + r20) / S;
        qy = (r12 + r21) / S;
        qz = 0.25f * S;
    }

    const VrQuat nq = vr_quat_normalize({ qx, qy, qz, qw });
    outPos[0] = m[3];
    outPos[1] = m[7];
    outPos[2] = m[11];
    outQuat[0] = nq.x;
    outQuat[1] = nq.y;
    outQuat[2] = nq.z;
    outQuat[3] = nq.w;
    return true;
}

inline constexpr VrVec3 vr_rh_to_lh_pos(VrVec3 p) noexcept {
    return { p.x, p.y, -p.z };
}

inline constexpr VrVec3 vr_lh_to_rh_pos(VrVec3 p) noexcept {
    return { p.x, p.y, -p.z };
}

inline VrQuat vr_rh_to_lh_quat(VrQuat q) noexcept {
    return vr_quat_normalize({ -q.x, -q.y, q.z, q.w });
}

inline VrQuat vr_lh_to_rh_quat(VrQuat q) noexcept {
    return vr_quat_normalize({ -q.x, -q.y, q.z, q.w });
}

inline constexpr VrVec3 vr_opencv_to_world_rh(VrVec3 p) noexcept {
    return { p.x, -p.y, -p.z };
}

inline constexpr VrVec3 vr_world_rh_to_opencv(VrVec3 p) noexcept {
    return { p.x, -p.y, -p.z };
}

inline uint64_t vr_monotonic_now_ns() noexcept {
    static const double s_nsPerTick = []() -> double {
        LARGE_INTEGER freq{};
        if (QueryPerformanceFrequency(&freq) && freq.QuadPart > 0) {
            return 1e9 / static_cast<double>(freq.QuadPart);
        }
        return 1.0;
    }();
    LARGE_INTEGER cnt{};
    if (!QueryPerformanceCounter(&cnt)) {
        return GetTickCount64() * 1000000ULL;
    }
    return static_cast<uint64_t>(static_cast<double>(cnt.QuadPart) * s_nsPerTick);
}

inline float vr_quat_angle_rad(VrQuat a, VrQuat b) noexcept {
    const VrQuat na = vr_quat_normalize(a);
    const VrQuat nb = vr_quat_normalize(b);
    const float dot = std::clamp(std::fabs(na.x * nb.x + na.y * nb.y + na.z * nb.z + na.w * nb.w), 0.0f, 1.0f);
    return 2.0f * std::acos(dot);
}

inline void vr_quat_to_mat3(VrQuat q, float outMat3x3[9]) noexcept {
    const VrQuat n = vr_quat_normalize(q);
    const float x = n.x, y = n.y, z = n.z, w = n.w;
    outMat3x3[0] = 1.0f - 2.0f * (y * y + z * z);
    outMat3x3[1] = 2.0f * (x * y - w * z);
    outMat3x3[2] = 2.0f * (x * z + w * y);
    outMat3x3[3] = 2.0f * (x * y + w * z);
    outMat3x3[4] = 1.0f - 2.0f * (x * x + z * z);
    outMat3x3[5] = 2.0f * (y * z - w * x);
    outMat3x3[6] = 2.0f * (x * z - w * y);
    outMat3x3[7] = 2.0f * (y * z + w * x);
    outMat3x3[8] = 1.0f - 2.0f * (x * x + y * y);
}

struct VrAtwWarpParams {
    bool  enabled = false;
    float rotMat3x3[9] = { 1.0f, 0.0f, 0.0f,
                           0.0f, 1.0f, 0.0f,
                           0.0f, 0.0f, 1.0f };
    float leftProj[4] = { -1.0f, 1.0f, -1.0f, 1.0f };  // left, right, -tanDown, +tanUp
    float rightProj[4] = { -1.0f, 1.0f, -1.0f, 1.0f }; // left, right, -tanDown, +tanUp
    float deltaAngleDeg = 0.0f;
};

inline VrAtwWarpParams vr_compute_atw_warp(
    VrQuat renderQuat,
    VrQuat targetQuat,
    const VrProjectionResult& proj,
    float maxWarpDeg = 35.0f) noexcept {
    constexpr float kRadToDeg = 57.2957795130823208768f;
    VrAtwWarpParams out{};
    std::memcpy(out.leftProj, proj.leftEye, sizeof(out.leftProj));
    std::memcpy(out.rightProj, proj.rightEye, sizeof(out.rightProj));

    const bool renderFinite = std::isfinite(renderQuat.x) && std::isfinite(renderQuat.y) &&
                              std::isfinite(renderQuat.z) && std::isfinite(renderQuat.w);
    const bool targetFinite = std::isfinite(targetQuat.x) && std::isfinite(targetQuat.y) &&
                              std::isfinite(targetQuat.z) && std::isfinite(targetQuat.w);
    const bool projFinite = std::isfinite(proj.leftEye[0]) && std::isfinite(proj.leftEye[1]) &&
                            std::isfinite(proj.leftEye[2]) && std::isfinite(proj.leftEye[3]) &&
                            std::isfinite(proj.rightEye[0]) && std::isfinite(proj.rightEye[1]) &&
                            std::isfinite(proj.rightEye[2]) && std::isfinite(proj.rightEye[3]) &&
                            (proj.leftEye[1] > proj.leftEye[0] + 1e-3f) &&
                            ((proj.leftEye[3] - proj.leftEye[2]) > 1e-3f) &&
                            (proj.rightEye[1] > proj.rightEye[0] + 1e-3f) &&
                            ((proj.rightEye[3] - proj.rightEye[2]) > 1e-3f);
    if (!renderFinite || !targetFinite || !projFinite) {
        return out;
    }

    const VrQuat nr = vr_quat_normalize(renderQuat);
    const VrQuat nt = vr_quat_normalize(targetQuat);
    const float deltaDeg = vr_quat_angle_rad(nr, nt) * kRadToDeg;
    out.deltaAngleDeg = std::isfinite(deltaDeg) ? deltaDeg : 0.0f;
    if (!std::isfinite(deltaDeg) || deltaDeg < 0.01f || deltaDeg > maxWarpDeg) {
        return out;
    }

    // Rotate target-camera ray into render-camera local space: qDelta = conj(qRender) * qTarget.
    const VrQuat qDelta = vr_quat_normalize(vr_quat_mul(vr_quat_conj(nr), nt));
    vr_quat_to_mat3(qDelta, out.rotMat3x3);
    out.enabled = true;
    return out;
}

inline bool vr_atw_reproject_eye_uv(
    float u,
    float v,
    const float proj[4],
    const float rotMat3x3[9],
    float& outU,
    float& outV) noexcept {
    if (!proj || !rotMat3x3) return false;
    const float L = proj[0];
    const float R = proj[1];
    const float tanDown = -proj[2];
    const float tanUp = proj[3];
    const float spanX = R - L;
    const float spanY = tanUp + tanDown;
    if (!(spanX > 1e-4f) || !(spanY > 1e-4f)) return false;
    const float dx = L + u * spanX;
    const float dy = tanUp - v * spanY;
    const float dz = -1.0f;
    const float rx = rotMat3x3[0] * dx + rotMat3x3[1] * dy + rotMat3x3[2] * dz;
    const float ry = rotMat3x3[3] * dx + rotMat3x3[4] * dy + rotMat3x3[5] * dz;
    const float rz = rotMat3x3[6] * dx + rotMat3x3[7] * dy + rotMat3x3[8] * dz;
    if (rz >= -1e-4f) {
        outU = 0.0f;
        outV = 0.0f;
        return false;
    }
    const float invNegZ = 1.0f / (-rz);
    const float px = rx * invNegZ;
    const float py = ry * invNegZ;
    outU = (px - L) / spanX;
    outV = (tanUp - py) / spanY;
    return std::isfinite(outU) && std::isfinite(outV) &&
           outU >= 0.0f && outU <= 1.0f && outV >= 0.0f && outV <= 1.0f;
}

class VrDirectModeTimingTracker {
public:
    void on_present(uint64_t nowNs, uint32_t targetFps) noexcept {
        const uint32_t clampedFps = std::clamp<uint32_t>(targetFps, 30u, 120u);
        const uint64_t periodNs = 1000000000ULL / clampedFps;
        if (m_lastPresentNs == 0ULL || nowNs <= m_lastPresentNs) {
            m_lastNumPresents = 1u;
            m_lastDroppedFrames = 0u;
        } else {
            const uint64_t dtNs = nowNs - m_lastPresentNs;
            const uint64_t rawIntervals = (dtNs + (periodNs / 2ULL)) / periodNs;
            const uint32_t intervals = static_cast<uint32_t>(std::clamp<uint64_t>(rawIntervals, 1ULL, 8ULL));
            m_lastNumPresents = intervals;
            m_lastDroppedFrames = (intervals > 1u) ? (intervals - 1u) : 0u;
        }
        m_lastPresentNs = nowNs;
    }

    uint32_t num_frame_presents() const noexcept { return m_lastNumPresents; }
    uint32_t num_dropped_frames() const noexcept { return m_lastDroppedFrames; }

    void reset() noexcept {
        m_lastPresentNs = 0ULL;
        m_lastNumPresents = 1u;
        m_lastDroppedFrames = 0u;
    }

private:
    uint64_t m_lastPresentNs = 0ULL;
    uint32_t m_lastNumPresents = 1u;
    uint32_t m_lastDroppedFrames = 0u;
};

// Fixed-cadence frame pacer preventing post-encode deadline drift and back-to-back
// reproj+Present bursts while adding zero latency to steady target-Hz real Presents.
class VrFramePacer {
public:
    void reset(uint32_t targetFps, uint64_t nowNs) noexcept {
        const uint32_t clampedFps = std::clamp<uint32_t>(targetFps, 30u, 120u);
        m_periodNs = 1000000000ULL / clampedFps;
        m_lastEmitStartNs = 0ULL;
        m_nextGridSlotNs = nowNs + m_periodNs;
        m_initialized = false;
        m_lastWasReproj = false;
    }

    uint64_t period_ns() const noexcept { return m_periodNs; }

    uint64_t next_reproj_deadline_ns(uint64_t nowNs) const noexcept {
        if (!m_initialized) {
            return nowNs + m_periodNs;
        }
        // Grant a small grace after a real Present so slightly jittery target-Hz frames
        // do not trigger a premature synthesized reprojection frame.
        return m_lastWasReproj ? m_nextGridSlotNs : (m_nextGridSlotNs + 2000000ULL);
    }

    uint64_t earliest_present_emit_ns() const noexcept {
        if (!m_initialized) {
            return 0ULL;
        }
        if (m_lastWasReproj) {
            const uint64_t leadNs = std::min<uint64_t>(1500000ULL, m_periodNs / 8ULL);
            return (m_nextGridSlotNs > leadNs) ? (m_nextGridSlotNs - leadNs) : 0ULL;
        }
        return m_lastEmitStartNs + (m_periodNs * 70ULL) / 100ULL;
    }

    void on_emit_started(uint64_t emitStartNs, bool isReproj) noexcept {
        m_lastEmitStartNs = emitStartNs;
        m_lastWasReproj = isReproj;
        m_initialized = true;
        if (isReproj) {
            m_nextGridSlotNs += m_periodNs;
            const uint64_t minNext = emitStartNs + (m_periodNs / 2ULL);
            const uint64_t maxNext = emitStartNs + (m_periodNs * 2ULL);
            if (m_nextGridSlotNs < minNext || m_nextGridSlotNs > maxNext) {
                m_nextGridSlotNs = emitStartNs + m_periodNs;
            }
        } else {
            m_nextGridSlotNs = emitStartNs + m_periodNs;
        }
    }

    void on_idle_skip(uint64_t nowNs) noexcept {
        m_nextGridSlotNs += m_periodNs;
        const uint64_t minNext = nowNs + (m_periodNs / 2ULL);
        const uint64_t maxNext = nowNs + (m_periodNs * 2ULL);
        if (m_nextGridSlotNs < minNext || m_nextGridSlotNs > maxNext) {
            m_nextGridSlotNs = nowNs + m_periodNs;
        }
    }

private:
    uint64_t m_periodNs = 1000000000ULL / 72ULL;
    uint64_t m_lastEmitStartNs = 0ULL;
    uint64_t m_nextGridSlotNs = 0ULL;
    bool m_initialized = false;
    bool m_lastWasReproj = false;
};

struct VrBonePose {
    float pos[3];  // {x, y, z} in meters
    float quat[4]; // {x, y, z, w}
};

struct VrHandFingerAngles {
    float thumbTuckDeg;    // CMC +Z adduction across palm [-15, 50]
    float thumbOpposeDeg;  // CMC +Y palmar opposition [-15, 50]
    float thumbCurl1Deg;   // MCP +Z curl [-10, 75]
    float thumbCurl2Deg;   // IP  +Z curl [-15, 85]
    float curlDeg[4][3];   // [0=index,1=middle,2=ring,3=pinky][0=MCP,1=PIP,2=DIP]
    float splayDeg[4];     // [0=index,1=middle,2=ring,3=pinky] +Y toward thumb [-25, 25]
};

struct VrControllerState {
    uint32_t           valid;
    float              aimPose[7];    // pos3 + quat4(x, y, z, w)
    float              gripPose[7];   // pos3 + quat4(x, y, z, w)
    float              triggerVal;
    float              gripVal;
    float              thumbstick[2];
    uint32_t           buttonsMask;
    float              handConfidence;
    uint32_t           bonesValid;
    VrBonePose         bones[kVrHandBoneCount];
    VrHandFingerAngles fingerAngles;
};

struct VrTrackerState {
    uint32_t active;
    uint32_t roleId;
    float    pose[7];    // pos3 + quat4(x, y, z, w)
    float    confidence;
};

struct VrSessionFlags {
    uint32_t hmdConnected;
    uint32_t danceLockActive;
    uint32_t targetFps;
    float    vrLuminance;
    uint32_t qualityTier;
    uint32_t cutoutMode; // 0=Off, 1=Desk, 2=Floor
    uint32_t eyeWidth;
    uint32_t eyeHeight;
    uint32_t vrFocused;  // 1 when PCVR space has input focus (0 resets WASD immediately)
    uint32_t micMuted;   // 0 by default (VR app applies its own mic brake)
};

struct VrStateSlot {
    uint64_t          hostMonotonicNs;
    uint32_t          poseSeq;
    uint32_t          reserved0; // low 2 bits = VrVirtualCtrlMode
    float             hmdPose[13]; // pos3 + quat4(x, y, z, w) + angVel3 + linVel3
    VrControllerState controllers[2];
    VrTrackerState    trackers[kVrMaxTrackers];
    VrSessionFlags    sessionFlags;
};

inline constexpr VrVirtualCtrlMode vr_virtual_ctrl_mode_from_slot(const VrStateSlot& s) noexcept {
    return vr_virtual_ctrl_mode_from_u32(s.reserved0 & kVrSlotCtrlModeMask);
}

struct Desk2XRVrStateShmHeader {
    uint32_t             magic;
    uint32_t             version;
    uint32_t             structSize;
    uint32_t             hostPid;
    alignas(4) std::atomic<uint32_t> seq;         // even = stable, odd = writer active
    alignas(4) std::atomic<uint32_t> activeSlot;  // 0 or 1
    alignas(8) std::atomic<uint64_t> lastWriteNs; // monotonic nanoseconds
    uint32_t             reserved[8];
};

struct Desk2XRVrStateShmLayout {
    Desk2XRVrStateShmHeader header;
    VrStateSlot             slots[kVrShmSlotCount];
};

static_assert(std::is_standard_layout_v<VrStateSlot>, "VrStateSlot must be standard layout");
static_assert(std::is_trivially_copyable_v<VrStateSlot>, "VrStateSlot must be trivially copyable");
static_assert(std::atomic<uint32_t>::is_always_lock_free, "uint32_t atomic must be lock-free");
static_assert(std::atomic<uint64_t>::is_always_lock_free, "uint64_t atomic must be lock-free");

inline VrStateSlot vr_make_default_state_slot(VrQualityTier tier = VrQualityTier::Standard) noexcept {
    VrStateSlot s{};
    const auto spec = vr_quality_tier_spec(tier);
    s.hmdPose[6] = 1.0f; // identity quat {0, 0, 0, 1}
    s.hmdPose[1] = 1.55f; // nominal eye height meters
    for (int i = 0; i < 2; ++i) {
        s.controllers[i].aimPose[6] = 1.0f;
        s.controllers[i].gripPose[6] = 1.0f;
        for (uint32_t b = 0; b < kVrHandBoneCount; ++b) {
            s.controllers[i].bones[b].quat[3] = 1.0f;
        }
    }
    for (uint32_t t = 0; t < kVrMaxTrackers; ++t) {
        s.trackers[t].pose[6] = 1.0f;
    }
    s.sessionFlags.targetFps = spec.fps;
    s.sessionFlags.vrLuminance = 1.0f;
    s.sessionFlags.qualityTier = static_cast<uint32_t>(spec.tier);
    s.sessionFlags.cutoutMode = 0u;
    s.sessionFlags.eyeWidth = spec.eyeWidth;
    s.sessionFlags.eyeHeight = spec.eyeHeight;
    s.sessionFlags.vrFocused = 1u;
    s.sessionFlags.micMuted = 0u;
    return s;
}

inline VrBonePose vr_sanitize_bone_pose(const VrBonePose& b) noexcept {
    VrBonePose out{};
    const bool posFinite = std::isfinite(b.pos[0]) && std::isfinite(b.pos[1]) && std::isfinite(b.pos[2]);
    if (posFinite) {
        out.pos[0] = std::clamp(b.pos[0], -2.0f, 2.0f);
        out.pos[1] = std::clamp(b.pos[1], -2.0f, 2.0f);
        out.pos[2] = std::clamp(b.pos[2], -2.0f, 2.0f);
    }
    const bool qFinite = std::isfinite(b.quat[0]) && std::isfinite(b.quat[1]) &&
                         std::isfinite(b.quat[2]) && std::isfinite(b.quat[3]);
    const VrQuat q = qFinite ? vr_quat_normalize({ b.quat[0], b.quat[1], b.quat[2], b.quat[3] })
                             : VrQuat{ 0.0f, 0.0f, 0.0f, 1.0f };
    out.quat[0] = q.x;
    out.quat[1] = q.y;
    out.quat[2] = q.z;
    out.quat[3] = q.w;
    return out;
}

// Maps OpenXR 26-joint hand array in wrist-local space
// (0=Palm, 1=Wrist, 2..5=Thumb, 6..10=Index, 11..15=Middle, 16..20=Ring, 21..25=Little)
// to OpenVR 31-bone parent-local skeleton layout
// (0=Root, 1=Wrist, 2..5=Thumb, 6..10=Index, 11..15=Middle, 16..20=Ring, 21..25=Pinky,
// 26..30=AuxThumb..AuxPinky) with exact OpenXR -> OpenVR bone-axis basis conversion.
// wristInRawQuat places OpenVR Wrist (bone 1) inside controller /pose/raw (bone 0).
inline void vr_map_26_to_31_skeleton(
    const VrBonePose in26[kVrHandBoneCount],
    bool isRight,
    VrBonePose out31[kVrOpenVrBoneCount],
    VrQuat wristInRawQuat = { 0.0f, 0.0f, 0.0f, 1.0f }) noexcept {
    const VrBonePose identity{ { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } };
    for (uint32_t i = 0; i < kVrOpenVrBoneCount; ++i) {
        out31[i] = identity;
    }
    if (!in26) return;

    const VrQuat qWConv = isRight ? kVrOxrToOvrWristRight : kVrOxrToOvrWristLeft;
    const VrQuat qFConv = isRight ? kVrOvrBoneFromOxrRight : kVrOvrBoneFromOxrLeft;
    const VrQuat wInRaw = vr_quat_normalize(wristInRawQuat);

    VrVec3 posOvr[kVrHandBoneCount]{};
    VrQuat rotOvr[kVrHandBoneCount]{};
    for (uint32_t i = 0; i < kVrHandBoneCount; ++i) {
        const VrBonePose s = vr_sanitize_bone_pose(in26[i]);
        posOvr[i] = vr_quat_rotate(qWConv, { s.pos[0], s.pos[1], s.pos[2] });
        const VrQuat sQuat{ s.quat[0], s.quat[1], s.quat[2], s.quat[3] };
        rotOvr[i] = vr_quat_normalize(vr_quat_mul(qWConv, vr_quat_mul(sQuat, qFConv)));
    }

    // 0: Root anchored at controller /pose/raw; 1: Wrist offset inside /pose/raw.
    out31[0] = identity;
    out31[1].pos[0] = 0.0f; out31[1].pos[1] = 0.0f; out31[1].pos[2] = 0.0f;
    out31[1].quat[0] = wInRaw.x;
    out31[1].quat[1] = wInRaw.y;
    out31[1].quat[2] = wInRaw.z;
    out31[1].quat[3] = wInRaw.w;

    // Parent indices in wrist-local array for OpenVR finger bones 2..25.
    static constexpr uint32_t kParentIdx[kVrHandBoneCount] = {
        0,  // 0: Palm (unused)
        0,  // 1: Wrist (root)
        1, 2, 3, 4,          // 2..5: Thumb
        1, 6, 7, 8, 9,       // 6..10: Index
        1, 11, 12, 13, 14,   // 11..15: Middle
        1, 16, 17, 18, 19,   // 16..20: Ring
        1, 21, 22, 23, 24,   // 21..25: Pinky
    };

    for (uint32_t i = 2; i < kVrHandBoneCount; ++i) {
        if (kParentIdx[i] == 1u) {
            out31[i].pos[0] = posOvr[i].x;
            out31[i].pos[1] = posOvr[i].y;
            out31[i].pos[2] = posOvr[i].z;
            out31[i].quat[0] = rotOvr[i].x;
            out31[i].quat[1] = rotOvr[i].y;
            out31[i].quat[2] = rotOvr[i].z;
            out31[i].quat[3] = rotOvr[i].w;
        } else {
            const uint32_t p = kParentIdx[i];
            const VrQuat pInv = vr_quat_conj(rotOvr[p]);
            const VrVec3 diff{
                posOvr[i].x - posOvr[p].x,
                posOvr[i].y - posOvr[p].y,
                posOvr[i].z - posOvr[p].z,
            };
            const VrVec3 localPos = vr_quat_rotate(pInv, diff);
            const VrQuat localQuat = vr_quat_normalize(vr_quat_mul(pInv, rotOvr[i]));
            out31[i].pos[0] = localPos.x;
            out31[i].pos[1] = localPos.y;
            out31[i].pos[2] = localPos.z;
            out31[i].quat[0] = localQuat.x;
            out31[i].quat[1] = localQuat.y;
            out31[i].quat[2] = localQuat.z;
            out31[i].quat[3] = localQuat.w;
        }
    }

    // 26..30: Aux distal bones (parented to Root in OpenVR) transformed from wrist space to /pose/raw space.
    static constexpr uint32_t kAuxTipIdx[5] = { 5u, 10u, 15u, 20u, 25u };
    for (uint32_t f = 0; f < 5u; ++f) {
        const uint32_t tipIdx = kAuxTipIdx[f];
        const VrVec3 ap = vr_quat_rotate(wInRaw, posOvr[tipIdx]);
        const VrQuat aq = vr_quat_normalize(vr_quat_mul(wInRaw, rotOvr[tipIdx]));
        out31[26u + f].pos[0] = ap.x;
        out31[26u + f].pos[1] = ap.y;
        out31[26u + f].pos[2] = ap.z;
        out31[26u + f].quat[0] = aq.x;
        out31[26u + f].quat[1] = aq.y;
        out31[26u + f].quat[2] = aq.z;
        out31[26u + f].quat[3] = aq.w;
    }
}

#pragma pack(push, 1)
// Compact wire bone (12 bytes): position in millimeters (int16 x3) + quaternion (int16 x3 xyz * 32767, w>=0 reconstructed).
struct VrCompactBone {
    int16_t posMm[3];
    int16_t quatXyz[3];
};
static_assert(sizeof(VrCompactBone) == 12, "VrCompactBone must be 12 bytes");

struct VrHandSkeletonWirePayload {
    uint8_t       side;           // 0=left, 1=right
    uint8_t       valid;          // 1 if tracking valid
    uint16_t      flags;          // bit0 = bones valid, bit1 = system ray active, bit2 = aimPose is final /pose/raw, bit3 = finger angles packed in bones[0..3]
    float         aimPose[7];     // pos3 + quat4(x,y,z,w)
    float         gripPose[7];    // pos3 + quat4(x,y,z,w)
    float         triggerVal;
    float         gripVal;
    float         thumbstick[2];
    uint32_t      buttonsMask;
    float         handConfidence;
    VrCompactBone bones[kVrHandBoneCount]; // 312 bytes
};
static_assert(sizeof(VrHandSkeletonWirePayload) == 396, "VrHandSkeletonWirePayload must be 396 bytes");

struct VrKeyEventWirePayload {
    uint16_t vk;
    uint8_t  down;
    uint8_t  flags; // reserved (0)
};
static_assert(sizeof(VrKeyEventWirePayload) == 4, "VrKeyEventWirePayload must be 4 bytes");

struct VrTurnImpulseWirePayload {
    uint16_t magic; // kVrTurnImpulseMagic (0x5452)
    int16_t  dx;    // horizontal mouse delta
    int16_t  dy;    // vertical mouse delta (reserved)
    uint16_t flags; // reserved (0)
};
static_assert(sizeof(VrTurnImpulseWirePayload) == 8, "VrTurnImpulseWirePayload must be 8 bytes");
#pragma pack(pop)

inline void vr_pack_compact_bone(const VrBonePose& src, VrCompactBone& dst) noexcept {
    const VrBonePose s = vr_sanitize_bone_pose(src);
    for (int i = 0; i < 3; ++i) {
        dst.posMm[i] = static_cast<int16_t>(std::clamp(std::lround(s.pos[i] * 1000.0f), -32767L, 32767L));
    }
    const float sign = (s.quat[3] < 0.0f) ? -1.0f : 1.0f;
    for (int i = 0; i < 3; ++i) {
        dst.quatXyz[i] = static_cast<int16_t>(std::clamp(std::lround(s.quat[i] * sign * 32767.0f), -32767L, 32767L));
    }
}

inline void vr_unpack_compact_bone(const VrCompactBone& src, VrBonePose& dst) noexcept {
    for (int i = 0; i < 3; ++i) {
        dst.pos[i] = static_cast<float>(src.posMm[i]) / 1000.0f;
    }
    const float x = static_cast<float>(src.quatXyz[0]) / 32767.0f;
    const float y = static_cast<float>(src.quatXyz[1]) / 32767.0f;
    const float z = static_cast<float>(src.quatXyz[2]) / 32767.0f;
    const float wSq = std::max(0.0f, 1.0f - (x * x + y * y + z * z));
    const VrQuat q = vr_quat_normalize({ x, y, z, std::sqrt(wSq) });
    dst.quat[0] = q.x;
    dst.quat[1] = q.y;
    dst.quat[2] = q.z;
    dst.quat[3] = q.w;
}

inline void vr_pack_finger_angles(const VrHandFingerAngles& a, VrCompactBone out4[4]) noexcept {
    auto enc = [](float deg) noexcept -> int16_t {
        if (!std::isfinite(deg)) return 0;
        return static_cast<int16_t>(std::clamp(std::lround(deg * 10.0f), -32767L, 32767L));
    };
    std::memset(out4, 0, sizeof(VrCompactBone) * 4u);
    out4[0].posMm[0]   = enc(a.thumbTuckDeg);
    out4[0].posMm[1]   = enc(a.thumbOpposeDeg);
    out4[0].posMm[2]   = enc(a.thumbCurl1Deg);
    out4[0].quatXyz[0] = enc(a.thumbCurl2Deg);
    out4[0].quatXyz[1] = enc(a.splayDeg[0]);
    out4[0].quatXyz[2] = enc(a.splayDeg[1]);
    for (int j = 0; j < 3; ++j) {
        out4[1].posMm[j]   = enc(a.curlDeg[0][j]);
        out4[1].quatXyz[j] = enc(a.curlDeg[1][j]);
        out4[2].posMm[j]   = enc(a.curlDeg[2][j]);
        out4[2].quatXyz[j] = enc(a.curlDeg[3][j]);
    }
    out4[3].posMm[0] = enc(a.splayDeg[2]);
    out4[3].posMm[1] = enc(a.splayDeg[3]);
}

inline void vr_unpack_finger_angles(const VrCompactBone in4[4], VrHandFingerAngles& out) noexcept {
    auto dec = [](int16_t v, float lo, float hi) noexcept -> float {
        return std::clamp(static_cast<float>(v) * 0.1f, lo, hi);
    };
    out = {};
    out.thumbTuckDeg   = dec(in4[0].posMm[0], -20.0f, 55.0f);
    out.thumbOpposeDeg = dec(in4[0].posMm[1], -20.0f, 55.0f);
    out.thumbCurl1Deg  = dec(in4[0].posMm[2], -15.0f, 75.0f);
    out.thumbCurl2Deg  = dec(in4[0].quatXyz[0], -15.0f, 85.0f);
    out.splayDeg[0]    = dec(in4[0].quatXyz[1], -25.0f, 25.0f);
    out.splayDeg[1]    = dec(in4[0].quatXyz[2], -25.0f, 25.0f);
    out.curlDeg[0][0]  = dec(in4[1].posMm[0], -15.0f, 95.0f);
    out.curlDeg[0][1]  = dec(in4[1].posMm[1],   0.0f, 105.0f);
    out.curlDeg[0][2]  = dec(in4[1].posMm[2],   0.0f, 85.0f);
    out.curlDeg[1][0]  = dec(in4[1].quatXyz[0], -15.0f, 95.0f);
    out.curlDeg[1][1]  = dec(in4[1].quatXyz[1],   0.0f, 105.0f);
    out.curlDeg[1][2]  = dec(in4[1].quatXyz[2],   0.0f, 85.0f);
    out.curlDeg[2][0]  = dec(in4[2].posMm[0], -15.0f, 95.0f);
    out.curlDeg[2][1]  = dec(in4[2].posMm[1],   0.0f, 105.0f);
    out.curlDeg[2][2]  = dec(in4[2].posMm[2],   0.0f, 85.0f);
    out.curlDeg[3][0]  = dec(in4[2].quatXyz[0], -15.0f, 95.0f);
    out.curlDeg[3][1]  = dec(in4[2].quatXyz[1],   0.0f, 105.0f);
    out.curlDeg[3][2]  = dec(in4[2].quatXyz[2],   0.0f, 85.0f);
    out.splayDeg[2]    = dec(in4[3].posMm[0], -25.0f, 25.0f);
    out.splayDeg[3]    = dec(in4[3].posMm[1], -25.0f, 25.0f);
}

inline VrHandFingerAngles vr_make_neutral_finger_angles() noexcept {
    VrHandFingerAngles a{};
    a.thumbTuckDeg = 5.0f;
    a.thumbOpposeDeg = 8.0f;
    a.thumbCurl1Deg = 12.0f;
    a.thumbCurl2Deg = 8.0f;
    for (int f = 0; f < 4; ++f) {
        a.curlDeg[f][0] = 20.0f;
        a.curlDeg[f][1] = 15.0f;
        a.curlDeg[f][2] = 10.0f;
        a.splayDeg[f] = 0.0f;
    }
    return a;
}

// Reconstructs a 31-bone OpenVR parent-local hand skeleton from 20 anatomical flexion/splay angles
// using the exact standard reference rest hierarchy (zero quaternion-twist artifacts).
inline void vr_build_31_skeleton_from_angles(
    const VrHandFingerAngles& a,
    bool isRight,
    VrBonePose out31[kVrOpenVrBoneCount]) noexcept {
    if (!out31) return;
    auto setBone = [&](uint32_t idx, float px, float py, float pz, VrQuat q) noexcept {
        const VrQuat nq = vr_quat_normalize(q);
        out31[idx].pos[0] = px;
        out31[idx].pos[1] = py;
        out31[idx].pos[2] = pz;
        out31[idx].quat[0] = nq.x;
        out31[idx].quat[1] = nq.y;
        out31[idx].quat[2] = nq.z;
        out31[idx].quat[3] = nq.w;
    };

    const float sx = isRight ? -1.0f : 1.0f;
    const VrQuat id{ 0.0f, 0.0f, 0.0f, 1.0f };

    // 0: Root (identity at /pose/raw)
    setBone(0u, 0.0f, 0.0f, 0.0f, id);

    // 1: Wrist offset in /pose/raw (qHandInRaw(-53 deg X, +-5 deg Y) * RotY(180 deg))
    const VrQuat wristQ = isRight
        ? VrQuat{ -0.019463f, 0.894083f, -0.445773f, -0.039036f }
        : VrQuat{  0.019463f, 0.894083f, -0.445773f,  0.039036f };
    setBone(1u, isRight ? 0.0412f : -0.0412f, 0.0412f, 0.1580f, wristQ);

    // 2..5: Thumb chain
    const VrQuat thumbRestQ = isRight
        ? VrQuat{ -0.276387f, 0.773036f, -0.182029f, 0.541194f }
        : VrQuat{  0.541194f, 0.182029f,  0.773036f, 0.276387f };
    const float thTuck = std::clamp(a.thumbTuckDeg, -20.0f, 55.0f);
    const float thOpp  = std::clamp(a.thumbOpposeDeg, -20.0f, 55.0f);
    const float thC1   = std::clamp(a.thumbCurl1Deg, -15.0f, 75.0f);
    const float thC2   = std::clamp(a.thumbCurl2Deg, -15.0f, 85.0f);
    const VrQuat th0Q = vr_quat_mul(
        thumbRestQ,
        vr_quat_mul(
            vr_quat_from_axis_angle_deg(0.0f, 1.0f, 0.0f, thOpp),
            vr_quat_from_axis_angle_deg(0.0f, 0.0f, 1.0f, thTuck)));
    setBone(2u, isRight ? 0.017914f : -0.017914f, 0.029178f, 0.025298f, th0Q);
    setBone(3u, sx * 0.040406f, 0.0f, 0.0f, vr_quat_from_axis_angle_deg(0.0f, 0.0f, 1.0f, thC1));
    setBone(4u, sx * 0.032517f, 0.0f, 0.0f, vr_quat_from_axis_angle_deg(0.0f, 0.0f, 1.0f, thC2));
    setBone(5u, sx * 0.030464f, 0.0f, 0.0f, id);

    // 6..25: Index, Middle, Ring, Pinky chains (meta, _0 MCP, _1 PIP, _2 DIP, _end)
    static constexpr float kMetaPosL[4][3] = {
        { -0.001557f,  0.021073f, 0.014787f },
        {  0.002177f,  0.007120f, 0.016319f },
        {  0.000513f, -0.006545f, 0.016348f },
        { -0.002478f, -0.018981f, 0.015214f },
    };
    static constexpr VrQuat kMetaQuatL[4] = {
        {  0.531056f, -0.351434f,  0.539578f,  0.550753f },
        {  0.561750f, -0.419737f,  0.472988f,  0.533423f },
        {  0.550143f, -0.495548f,  0.429888f,  0.516692f },
        { -0.515327f,  0.615016f, -0.346746f, -0.485758f },
    };
    static constexpr VrQuat kMetaQuatR[4] = {
        { -0.550753f, 0.539578f, 0.351434f, 0.531056f },
        { -0.533423f, 0.472988f, 0.419737f, 0.561750f },
        { -0.516692f, 0.429888f, 0.495548f, 0.550143f },
        { -0.485758f, 0.346746f, 0.615016f, 0.515327f },
    };
    static constexpr float kPhalanxLen[4][4] = {
        { 0.073798f, 0.043287f, 0.028275f, 0.022822f },
        { 0.070886f, 0.043109f, 0.033266f, 0.025892f },
        { 0.065975f, 0.040331f, 0.028489f, 0.022430f },
        { 0.062856f, 0.029874f, 0.017979f, 0.018018f },
    };

    for (uint32_t f = 0; f < 4u; ++f) {
        const uint32_t b = 6u + 5u * f;
        const float mx = isRight ? -kMetaPosL[f][0] : kMetaPosL[f][0];
        const VrQuat mq = isRight ? kMetaQuatR[f] : kMetaQuatL[f];
        const float c0 = std::clamp(a.curlDeg[f][0], -15.0f, 95.0f);
        const float c1 = std::clamp(a.curlDeg[f][1],   0.0f, 105.0f);
        const float c2 = std::clamp(a.curlDeg[f][2],   0.0f, 85.0f);
        const float sp = std::clamp(a.splayDeg[f],   -25.0f, 25.0f);
        const VrQuat mcpQ = vr_quat_mul(
            vr_quat_from_axis_angle_deg(0.0f, 1.0f, 0.0f, sp),
            vr_quat_from_axis_angle_deg(0.0f, 0.0f, 1.0f, c0));
        setBone(b + 0u, mx, kMetaPosL[f][1], kMetaPosL[f][2], mq);
        setBone(b + 1u, sx * kPhalanxLen[f][0], 0.0f, 0.0f, mcpQ);
        setBone(b + 2u, sx * kPhalanxLen[f][1], 0.0f, 0.0f, vr_quat_from_axis_angle_deg(0.0f, 0.0f, 1.0f, c1));
        setBone(b + 3u, sx * kPhalanxLen[f][2], 0.0f, 0.0f, vr_quat_from_axis_angle_deg(0.0f, 0.0f, 1.0f, c2));
        setBone(b + 4u, sx * kPhalanxLen[f][3], 0.0f, 0.0f, id);
    }

    // Compute exact root-space forward kinematics for bones 0..25 to populate DIP-matched aux[26..30].
    static constexpr uint32_t kParentIdx[26] = {
        0u, 0u,
        1u, 2u, 3u, 4u,
        1u, 6u, 7u, 8u, 9u,
        1u, 11u, 12u, 13u, 14u,
        1u, 16u, 17u, 18u, 19u,
        1u, 21u, 22u, 23u, 24u
    };
    VrVec3 wPos[26]{};
    VrQuat wQuat[26]{};
    wPos[0] = { 0.0f, 0.0f, 0.0f };
    wQuat[0] = id;
    for (uint32_t i = 1u; i < 26u; ++i) {
        const uint32_t p = kParentIdx[i];
        const VrVec3 lp{ out31[i].pos[0], out31[i].pos[1], out31[i].pos[2] };
        const VrQuat lq{ out31[i].quat[0], out31[i].quat[1], out31[i].quat[2], out31[i].quat[3] };
        const VrVec3 rp = vr_quat_rotate(wQuat[p], lp);
        wPos[i] = { wPos[p].x + rp.x, wPos[p].y + rp.y, wPos[p].z + rp.z };
        wQuat[i] = vr_quat_normalize(vr_quat_mul(wQuat[p], lq));
    }
    static constexpr uint32_t kAuxDipIdx[5] = { 4u, 9u, 14u, 19u, 24u };
    for (uint32_t f = 0; f < 5u; ++f) {
        const uint32_t d = kAuxDipIdx[f];
        setBone(26u + f, wPos[d].x, wPos[d].y, wPos[d].z, wQuat[d]);
    }
}

// Trailing-window linear/angular velocity estimator with duplicate-pose filtering,
// optical bare-hand grab-release peak hold, and pre-release inertial follow-through.
class VrControllerVelocityEstimator {
public:
    static constexpr size_t kCapacity = 32u;
    static constexpr uint64_t kMinWindowNs = 16000000ULL;       // 16 ms
    static constexpr uint64_t kMaxWindowNs = 48000000ULL;       // 48 ms
    static constexpr uint64_t kMinFallbackNs = 4000000ULL;      // 4 ms
    static constexpr uint64_t kStaticDecayStartNs = 55000000ULL;// 55 ms
    static constexpr uint64_t kStaticZeroNs = 120000000ULL;     // 120 ms
    static constexpr uint64_t kResetGapNs = 260000000ULL;       // 260 ms
    static constexpr uint64_t kPeakFreshNs = 240000000ULL;      // 240 ms (optical hand-release latency)
    static constexpr uint64_t kFollowThroughNs = 52000000ULL;   // 52 ms (~3.7 frames @ 72Hz)
    static constexpr uint64_t kReleaseHoldNs = 75000000ULL;     // 75 ms post-drop velocity hold
    static constexpr uint64_t kRecoverBlendNs = 110000000ULL;   // 110 ms smoothstep return to live rawPos
    static constexpr float kPosMoveEps = 1e-4f;                 // 0.1 mm
    static constexpr float kQuatDotEps = 0.999995f;
    static constexpr float kTeleportDistM = 0.60f;
    static constexpr float kThrowMinSpeed = 0.70f;
    static constexpr float kThrowRampFullSpeed = 1.35f;
    static constexpr float kReleaseBoostMin = 1.25f;
    static constexpr float kReleaseBoostMax = 2.10f;
    static constexpr float kMaxThrowSpeed = 11.0f;
    static constexpr float kMaxLinearSpeed = 12.0f;
    static constexpr float kMaxAngularSpeed = 25.0f;

    struct ThrowAssistOutput {
        float    outPos[3]{ 0.0f, 0.0f, 0.0f };
        float    outLinVel[3]{ 0.0f, 0.0f, 0.0f };
        float    outAngVel[3]{ 0.0f, 0.0f, 0.0f };
        bool     holdGripDuringFollowThrough = false;
        bool     assistActive = false;
        bool     justTriggeredRelease = false;
        float    diagCurSpeed = 0.0f;
        float    diagPeakSpeed = 0.0f;
        uint32_t diagPeakAgeMs = 0u;
        float    diagOutSpeed = 0.0f;
        uint32_t diagFollowMs = 0u;
    };

    void reset() noexcept {
        m_count = 0u;
        m_head = 0u;
        m_lastMovedNs = 0ULL;
        m_lastClockNs = 0ULL;
        m_prevGripHeld = false;
        m_releaseHoldUntilNs = 0ULL;
        m_followActive = false;
        m_followStartNs = 0ULL;
        m_followEndNs = 0ULL;
        m_recoverActive = false;
        m_recoverStartNs = 0ULL;
        m_recoverEndNs = 0ULL;
        for (int i = 0; i < 3; ++i) {
            m_followAnchorPos[i] = 0.0f;
            m_recoverStartPos[i] = 0.0f;
            m_releaseVel[i] = 0.0f;
            m_lastLinVel[i] = 0.0f;
            m_lastAngVel[i] = 0.0f;
        }
    }

    bool has_active_assist() const noexcept {
        return m_followActive || m_recoverActive || m_releaseHoldUntilNs != 0ULL;
    }

    void step_with_throw_assist(
        uint64_t sampleTsNs,
        uint64_t clockNs,
        const float rawPos[3],
        const VrQuat& rawQuat,
        bool gripHeld,
        ThrowAssistOutput& out) noexcept {
        out = ThrowAssistOutput{};
        if (rawPos) {
            out.outPos[0] = rawPos[0];
            out.outPos[1] = rawPos[1];
            out.outPos[2] = rawPos[2];
        }
        if (!rawPos ||
            !std::isfinite(rawPos[0]) || !std::isfinite(rawPos[1]) || !std::isfinite(rawPos[2]) ||
            !std::isfinite(rawQuat.x) || !std::isfinite(rawQuat.y) || !std::isfinite(rawQuat.z) || !std::isfinite(rawQuat.w)) {
            reset();
            return;
        }

        const uint64_t rawClock = (clockNs != 0ULL) ? clockNs : sampleTsNs;
        const uint64_t nowNs = std::max(rawClock, m_lastClockNs);
        m_lastClockNs = nowNs;

        const VrQuat normQ = vr_quat_normalize(rawQuat);
        bool poseChanged = true;
        bool tsRewound = false;
        float posDelta = 0.0f;
        if (m_count > 0u) {
            const Sample& prev = m_samples[(m_head + kCapacity - 1u) % kCapacity];
            if (sampleTsNs <= prev.tsNs) {
                tsRewound = true;
                poseChanged = false;
            } else {
                const float dx = rawPos[0] - prev.pos[0];
                const float dy = rawPos[1] - prev.pos[1];
                const float dz = rawPos[2] - prev.pos[2];
                posDelta = std::sqrt(dx * dx + dy * dy + dz * dz);
                const float rotDot = std::fabs(
                    normQ.x * prev.quat.x +
                    normQ.y * prev.quat.y +
                    normQ.z * prev.quat.z +
                    normQ.w * prev.quat.w);
                poseChanged = (posDelta >= kPosMoveEps) || (rotDot < kQuatDotEps);
                if (poseChanged && ((sampleTsNs - prev.tsNs) > kResetGapNs || posDelta > kTeleportDistM)) {
                    reset();
                    m_lastClockNs = nowNs;
                }
            }
        }

        float linVel[3]{ 0.0f, 0.0f, 0.0f };
        float angVel[3]{ 0.0f, 0.0f, 0.0f };
        if (poseChanged) {
            const size_t newIdx = m_head;
            m_samples[newIdx].tsNs = sampleTsNs;
            m_samples[newIdx].pos[0] = rawPos[0];
            m_samples[newIdx].pos[1] = rawPos[1];
            m_samples[newIdx].pos[2] = rawPos[2];
            m_samples[newIdx].quat = normQ;
            m_samples[newIdx].gripHeld = gripHeld;
            m_samples[newIdx].linVel[0] = 0.0f;
            m_samples[newIdx].linVel[1] = 0.0f;
            m_samples[newIdx].linVel[2] = 0.0f;
            m_samples[newIdx].speed = 0.0f;
            m_head = (m_head + 1u) % kCapacity;
            if (m_count < kCapacity) {
                ++m_count;
            }
            m_lastMovedNs = sampleTsNs;

            if (m_count >= 2u) {
                const Sample* ref = nullptr;
                const Sample* fallbackRef = nullptr;
                // Walk from oldest to newest so the first match in [16ms..48ms] is the longest smooth span.
                for (size_t off = 0; off + 1u < m_count; ++off) {
                    const size_t idx = (m_head + kCapacity - m_count + off) % kCapacity;
                    const Sample& s = m_samples[idx];
                    if (sampleTsNs <= s.tsNs) continue;
                    const uint64_t dtNs = sampleTsNs - s.tsNs;
                    if (dtNs <= kMaxWindowNs && dtNs >= kMinWindowNs) {
                        ref = &s;
                        break;
                    }
                    if (!fallbackRef && dtNs >= kMinFallbackNs && dtNs <= kResetGapNs) {
                        fallbackRef = &s;
                    }
                }
                if (!ref) {
                    ref = fallbackRef;
                }
                if (ref && sampleTsNs > ref->tsNs) {
                    const float dtSec = static_cast<float>(sampleTsNs - ref->tsNs) * 1e-9f;
                    if (dtSec > 1e-4f) {
                        linVel[0] = (rawPos[0] - ref->pos[0]) / dtSec;
                        linVel[1] = (rawPos[1] - ref->pos[1]) / dtSec;
                        linVel[2] = (rawPos[2] - ref->pos[2]) / dtSec;

                        VrQuat dq = vr_quat_normalize(vr_quat_mul(normQ, vr_quat_conj(ref->quat)));
                        if (dq.w < 0.0f) {
                            dq.x = -dq.x; dq.y = -dq.y; dq.z = -dq.z; dq.w = -dq.w;
                        }
                        const float sinHalf = std::sqrt(dq.x * dq.x + dq.y * dq.y + dq.z * dq.z);
                        if (sinHalf > 1e-5f) {
                            const float angle = 2.0f * std::atan2(sinHalf, dq.w);
                            const float scale = (angle / dtSec) / sinHalf;
                            angVel[0] = dq.x * scale;
                            angVel[1] = dq.y * scale;
                            angVel[2] = dq.z * scale;
                        }
                    }
                }
            }
            for (int i = 0; i < 3; ++i) {
                m_samples[newIdx].linVel[i] = linVel[i];
            }
            m_samples[newIdx].speed = vec3_len(linVel);
            for (int i = 0; i < 3; ++i) {
                m_lastLinVel[i] = linVel[i];
                m_lastAngVel[i] = angVel[i];
            }
        } else {
            // Duplicate controller pose (HMD/other-hand SHM update or assist timer tick):
            // do not push into ring buffer; reuse or linearly decay raw velocity.
            const uint64_t staleNs = (!tsRewound && sampleTsNs > m_lastMovedNs) ? (sampleTsNs - m_lastMovedNs) : 0ULL;
            if (staleNs <= kStaticDecayStartNs) {
                for (int i = 0; i < 3; ++i) {
                    linVel[i] = m_lastLinVel[i];
                    angVel[i] = m_lastAngVel[i];
                }
            } else if (staleNs < kStaticZeroNs) {
                const float frac = 1.0f - (static_cast<float>(staleNs - kStaticDecayStartNs) /
                                           static_cast<float>(kStaticZeroNs - kStaticDecayStartNs));
                for (int i = 0; i < 3; ++i) {
                    linVel[i] = m_lastLinVel[i] * frac;
                    angVel[i] = m_lastAngVel[i] * frac;
                }
            }
        }

        const float curSpeed = vec3_len(linVel);
        if (gripHeld) {
            m_followActive = false;
            m_recoverActive = false;
            m_releaseHoldUntilNs = 0ULL;
        } else if (m_prevGripHeld && !gripHeld) {
            out.justTriggeredRelease = true;
            float bestSpeed = curSpeed;
            float bestVel[3]{ linVel[0], linVel[1], linVel[2] };
            uint64_t bestAgeNs = 0ULL;
            for (size_t off = 0; off < m_count; ++off) {
                const size_t idx = (m_head + kCapacity - m_count + off) % kCapacity;
                const Sample& s = m_samples[idx];
                if (!s.gripHeld) continue;
                if (sampleTsNs < s.tsNs) continue;
                const uint64_t ageNs = sampleTsNs - s.tsNs;
                if (ageNs > kPeakFreshNs) continue;
                if (s.speed > bestSpeed) {
                    bestSpeed = s.speed;
                    bestAgeNs = ageNs;
                    for (int i = 0; i < 3; ++i) bestVel[i] = s.linVel[i];
                }
            }
            out.diagCurSpeed = curSpeed;
            out.diagPeakSpeed = bestSpeed;
            out.diagPeakAgeMs = static_cast<uint32_t>(bestAgeNs / 1000000ULL);
            if (bestSpeed >= kThrowMinSpeed) {
                const float ramp = std::clamp(
                    (bestSpeed - kThrowMinSpeed) / (kThrowRampFullSpeed - kThrowMinSpeed),
                    0.0f, 1.0f);
                const float boost = kReleaseBoostMin + (kReleaseBoostMax - kReleaseBoostMin) * ramp;
                for (int i = 0; i < 3; ++i) m_releaseVel[i] = bestVel[i] * boost;
                clamp_vec3(m_releaseVel, kMaxThrowSpeed);
                m_followActive = true;
                m_followStartNs = nowNs;
                m_followEndNs = nowNs + kFollowThroughNs;
                for (int i = 0; i < 3; ++i) m_followAnchorPos[i] = rawPos[i];
                m_recoverActive = false;
                m_releaseHoldUntilNs = m_followEndNs + kReleaseHoldNs;
                out.diagOutSpeed = vec3_len(m_releaseVel);
                out.diagFollowMs = static_cast<uint32_t>(kFollowThroughNs / 1000000ULL);
            } else {
                for (int i = 0; i < 3; ++i) m_releaseVel[i] = 0.0f;
                m_followActive = false;
                m_recoverActive = false;
                m_releaseHoldUntilNs = 0ULL;
                out.diagOutSpeed = curSpeed;
                out.diagFollowMs = 0u;
            }
        }
        m_prevGripHeld = gripHeld;

        if (m_followActive) {
            if (nowNs < m_followEndNs) {
                const float elapsedSec = static_cast<float>(nowNs - m_followStartNs) * 1e-9f;
                for (int i = 0; i < 3; ++i) {
                    out.outPos[i] = m_followAnchorPos[i] + m_releaseVel[i] * elapsedSec;
                    linVel[i] = m_releaseVel[i];
                }
                out.holdGripDuringFollowThrough = true;
                out.assistActive = true;
            } else {
                const float fullFollowSec = static_cast<float>(kFollowThroughNs) * 1e-9f;
                for (int i = 0; i < 3; ++i) {
                    m_recoverStartPos[i] = m_followAnchorPos[i] + m_releaseVel[i] * fullFollowSec;
                }
                m_followActive = false;
                m_recoverActive = true;
                m_recoverStartNs = m_followEndNs;
                m_recoverEndNs = m_followEndNs + kRecoverBlendNs;
                out.holdGripDuringFollowThrough = false;
            }
        }

        if (m_recoverActive) {
            if (nowNs < m_recoverEndNs) {
                const float u = std::clamp(
                    static_cast<float>(nowNs - m_recoverStartNs) / static_cast<float>(kRecoverBlendNs),
                    0.0f, 1.0f);
                const float s = u * u * (3.0f - 2.0f * u);
                for (int i = 0; i < 3; ++i) {
                    out.outPos[i] = m_recoverStartPos[i] + (rawPos[i] - m_recoverStartPos[i]) * s;
                }
                out.assistActive = true;
            } else {
                m_recoverActive = false;
            }
        }

        if (!gripHeld && !m_followActive && m_releaseHoldUntilNs != 0ULL) {
            if (nowNs <= m_releaseHoldUntilNs) {
                if (vec3_len(m_releaseVel) > vec3_len(linVel)) {
                    for (int i = 0; i < 3; ++i) linVel[i] = m_releaseVel[i];
                }
                out.assistActive = true;
            } else {
                m_releaseHoldUntilNs = 0ULL;
            }
        }

        clamp_vec3(linVel, kMaxLinearSpeed);
        clamp_vec3(angVel, kMaxAngularSpeed);
        for (int i = 0; i < 3; ++i) {
            out.outLinVel[i] = linVel[i];
            out.outAngVel[i] = angVel[i];
        }
    }

    void push_and_estimate(
        uint64_t tsNs,
        const float pos[3],
        const VrQuat& quat,
        bool gripHeld,
        float outLinVel[3],
        float outAngVel[3]) noexcept {
        ThrowAssistOutput out{};
        step_with_throw_assist(tsNs, tsNs, pos, quat, gripHeld, out);
        for (int i = 0; i < 3; ++i) {
            outLinVel[i] = out.outLinVel[i];
            outAngVel[i] = out.outAngVel[i];
        }
    }

private:
    struct Sample {
        uint64_t tsNs = 0ULL;
        float    pos[3]{ 0.0f, 0.0f, 0.0f };
        VrQuat   quat{ 0.0f, 0.0f, 0.0f, 1.0f };
        bool     gripHeld = false;
        float    linVel[3]{ 0.0f, 0.0f, 0.0f };
        float    speed = 0.0f;
    };

    static float vec3_len(const float v[3]) noexcept {
        return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    }

    static void clamp_vec3(float v[3], float maxMag) noexcept {
        const float m = vec3_len(v);
        if (!std::isfinite(m)) {
            v[0] = v[1] = v[2] = 0.0f;
            return;
        }
        if (m > maxMag && m > 1e-6f) {
            const float s = maxMag / m;
            v[0] *= s; v[1] *= s; v[2] *= s;
        }
    }

    Sample   m_samples[kCapacity]{};
    size_t   m_count = 0u;
    size_t   m_head = 0u;
    uint64_t m_lastMovedNs = 0ULL;
    uint64_t m_lastClockNs = 0ULL;
    bool     m_prevGripHeld = false;
    uint64_t m_releaseHoldUntilNs = 0ULL;
    bool     m_followActive = false;
    uint64_t m_followStartNs = 0ULL;
    uint64_t m_followEndNs = 0ULL;
    float    m_followAnchorPos[3]{ 0.0f, 0.0f, 0.0f };
    bool     m_recoverActive = false;
    uint64_t m_recoverStartNs = 0ULL;
    uint64_t m_recoverEndNs = 0ULL;
    float    m_recoverStartPos[3]{ 0.0f, 0.0f, 0.0f };
    float    m_releaseVel[3]{ 0.0f, 0.0f, 0.0f };
    float    m_lastLinVel[3]{ 0.0f, 0.0f, 0.0f };
    float    m_lastAngVel[3]{ 0.0f, 0.0f, 0.0f };
};

enum class VrChatHandGesture : uint8_t {
    None = 0,
    Fist = 1,
    OpenHand = 2,
    Point = 3,
    Victory = 4,
    RockNRoll = 5,
    Handgun = 6,
    ThumbsUp = 7,
};

inline VrHandFingerAngles vr_make_chat_gesture_finger_angles(VrChatHandGesture g) noexcept {
    VrHandFingerAngles a = vr_make_neutral_finger_angles();
    auto setFinger = [&](int f, float c0, float c1, float c2, float sp = 0.0f) noexcept {
        a.curlDeg[f][0] = c0;
        a.curlDeg[f][1] = c1;
        a.curlDeg[f][2] = c2;
        a.splayDeg[f] = sp;
    };
    auto curlClosed = [&](int f) noexcept { setFinger(f, 82.0f, 92.0f, 68.0f, 0.0f); };
    auto extendOpen = [&](int f, float sp = 0.0f) noexcept { setFinger(f, 0.0f, 2.0f, 2.0f, sp); };
    auto curlThumbClosed = [&]() noexcept {
        a.thumbTuckDeg = 32.0f;
        a.thumbOpposeDeg = 34.0f;
        a.thumbCurl1Deg = 42.0f;
        a.thumbCurl2Deg = 48.0f;
    };
    auto extendThumbOpen = [&]() noexcept {
        a.thumbTuckDeg = -8.0f;
        a.thumbOpposeDeg = -5.0f;
        a.thumbCurl1Deg = 0.0f;
        a.thumbCurl2Deg = 0.0f;
    };

    switch (g) {
    case VrChatHandGesture::Fist:
        curlThumbClosed();
        for (int f = 0; f < 4; ++f) curlClosed(f);
        break;
    case VrChatHandGesture::OpenHand:
        extendThumbOpen();
        extendOpen(0, 10.0f);
        extendOpen(1, 3.0f);
        extendOpen(2, -3.0f);
        extendOpen(3, -10.0f);
        break;
    case VrChatHandGesture::Point:
        curlThumbClosed();
        extendOpen(0);
        curlClosed(1);
        curlClosed(2);
        curlClosed(3);
        break;
    case VrChatHandGesture::Victory:
        curlThumbClosed();
        extendOpen(0, 12.0f);
        extendOpen(1, -10.0f);
        curlClosed(2);
        curlClosed(3);
        break;
    case VrChatHandGesture::RockNRoll:
        curlThumbClosed();
        extendOpen(0, 6.0f);
        curlClosed(1);
        curlClosed(2);
        extendOpen(3, -6.0f);
        break;
    case VrChatHandGesture::Handgun:
        extendThumbOpen();
        extendOpen(0);
        curlClosed(1);
        curlClosed(2);
        curlClosed(3);
        break;
    case VrChatHandGesture::ThumbsUp:
        extendThumbOpen();
        for (int f = 0; f < 4; ++f) curlClosed(f);
        break;
    case VrChatHandGesture::None:
    default:
        break;
    }
    return a;
}

inline void vr_apply_chat_gesture_to_controller(VrControllerState& ctrl, VrChatHandGesture g) noexcept {
    if (g == VrChatHandGesture::None) return;
    ctrl.fingerAngles = vr_make_chat_gesture_finger_angles(g);
    ctrl.bonesValid |= kVrBoneFlagFingerAngles;
    ctrl.buttonsMask |= kVrBtnTouchValid;
    // Capacitive touch + light analog curl hints (never force Click bits so pickups/menus are not hijacked).
    switch (g) {
    case VrChatHandGesture::Fist:
        ctrl.buttonsMask |= (kVrBtnThumbTouch | kVrBtnTriggerTouch | kVrBtnGripTouch);
        ctrl.triggerVal = std::max(ctrl.triggerVal, 0.78f);
        ctrl.gripVal = std::max(ctrl.gripVal, 0.65f);
        break;
    case VrChatHandGesture::OpenHand:
        ctrl.buttonsMask &= ~(kVrBtnThumbTouch | kVrBtnTriggerTouch | kVrBtnGripTouch);
        break;
    case VrChatHandGesture::Point:
        ctrl.buttonsMask |= (kVrBtnThumbTouch | kVrBtnGripTouch);
        ctrl.buttonsMask &= ~kVrBtnTriggerTouch;
        ctrl.gripVal = std::max(ctrl.gripVal, 0.62f);
        break;
    case VrChatHandGesture::Victory:
        ctrl.buttonsMask |= kVrBtnThumbTouch;
        ctrl.buttonsMask &= ~(kVrBtnTriggerTouch | kVrBtnGripTouch);
        break;
    case VrChatHandGesture::RockNRoll:
        ctrl.buttonsMask |= (kVrBtnThumbTouch | kVrBtnGripTouch);
        ctrl.buttonsMask &= ~kVrBtnTriggerTouch;
        ctrl.gripVal = std::max(ctrl.gripVal, 0.45f);
        break;
    case VrChatHandGesture::Handgun:
        ctrl.buttonsMask |= kVrBtnGripTouch;
        ctrl.buttonsMask &= ~(kVrBtnThumbTouch | kVrBtnTriggerTouch);
        ctrl.gripVal = std::max(ctrl.gripVal, 0.62f);
        break;
    case VrChatHandGesture::ThumbsUp:
        ctrl.buttonsMask |= (kVrBtnTriggerTouch | kVrBtnGripTouch);
        ctrl.buttonsMask &= ~kVrBtnThumbTouch;
        ctrl.triggerVal = std::max(ctrl.triggerVal, 0.65f);
        ctrl.gripVal = std::max(ctrl.gripVal, 0.62f);
        break;
    case VrChatHandGesture::None:
    default:
        break;
    }
}

inline std::string vr_utf8_truncate_chatbox(
    const std::string& utf8,
    size_t maxChars = 144u,
    size_t maxLines = 9u) {
    if (utf8.empty() || maxChars == 0u || maxLines == 0u) return {};
    std::string out;
    out.reserve(std::min(utf8.size(), maxChars * 4u));
    size_t chars = 0u;
    size_t lines = 1u;
    size_t i = 0u;
    while (i < utf8.size() && chars < maxChars) {
        const unsigned char b = static_cast<unsigned char>(utf8[i]);
        size_t cpLen = 1u;
        if ((b & 0x80u) == 0x00u) cpLen = 1u;
        else if ((b & 0xE0u) == 0xC0u) cpLen = 2u;
        else if ((b & 0xF0u) == 0xE0u) cpLen = 3u;
        else if ((b & 0xF8u) == 0xF0u) cpLen = 4u;
        if (i + cpLen > utf8.size()) break;
        if (b == '\r') {
            ++i;
            continue;
        }
        if (b == '\n') {
            if (lines >= maxLines) break;
            ++lines;
        }
        out.append(utf8, i, cpLen);
        i += cpLen;
        ++chars;
    }
    return out;
}

inline void vr_osc_append_padded_string(std::vector<uint8_t>& buf, const std::string& s) {
    buf.insert(buf.end(), s.begin(), s.end());
    buf.push_back(0u);
    while ((buf.size() & 3u) != 0u) {
        buf.push_back(0u);
    }
}

inline std::vector<uint8_t> vr_build_osc_chatbox_input_packet(
    const std::string& text,
    bool immediate,
    bool notifySound = true) {
    const std::string safeText = vr_utf8_truncate_chatbox(text, 144u, 9u);
    std::vector<uint8_t> pkt;
    pkt.reserve(32u + safeText.size());
    vr_osc_append_padded_string(pkt, "/chatbox/input");
    std::string tags = ",s";
    tags.push_back(immediate ? 'T' : 'F');
    tags.push_back(notifySound ? 'T' : 'F');
    vr_osc_append_padded_string(pkt, tags);
    vr_osc_append_padded_string(pkt, safeText);
    return pkt;
}

inline std::vector<uint8_t> vr_build_osc_chatbox_typing_packet(bool typing) {
    std::vector<uint8_t> pkt;
    pkt.reserve(24u);
    vr_osc_append_padded_string(pkt, "/chatbox/typing");
    vr_osc_append_padded_string(pkt, typing ? ",T" : ",F");
    return pkt;
}

class VrShmWriter {
public:
    ~VrShmWriter() { close(); }

    bool open(const wchar_t* name = kVrStateShmLocalName) {
        close();
        if (!name || !name[0]) return false;
        const DWORD sizeLo = static_cast<DWORD>(sizeof(Desk2XRVrStateShmLayout) & 0xFFFFFFFFULL);
        const DWORD sizeHi = static_cast<DWORD>((static_cast<uint64_t>(sizeof(Desk2XRVrStateShmLayout)) >> 32) & 0xFFFFFFFFULL);
        VrScopedIpcSecurity sec;
        HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, sec.valid ? &sec.sa : nullptr, PAGE_READWRITE, sizeHi, sizeLo, name);
        if (!h && sec.valid) {
            h = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, sizeHi, sizeLo, name);
        }
        if (!h) return false;
        void* view = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Desk2XRVrStateShmLayout));
        if (!view) {
            CloseHandle(h);
            return false;
        }
        auto* layout = static_cast<Desk2XRVrStateShmLayout*>(view);
        if (layout->header.magic != kVrStateShmMagic ||
            layout->header.version != kVrStateShmVersion ||
            layout->header.structSize != sizeof(Desk2XRVrStateShmLayout)) {
            std::memset(layout, 0, sizeof(*layout));
            layout->header.magic = kVrStateShmMagic;
            layout->header.version = kVrStateShmVersion;
            layout->header.structSize = sizeof(Desk2XRVrStateShmLayout);
            layout->header.seq.store(0u, std::memory_order_relaxed);
            layout->header.activeSlot.store(0u, std::memory_order_relaxed);
            layout->header.lastWriteNs.store(0ULL, std::memory_order_relaxed);
            const VrStateSlot initSlot = vr_make_default_state_slot();
            layout->slots[0] = initSlot;
            layout->slots[1] = initSlot;
        }
        layout->header.hostPid = GetCurrentProcessId();
        m_handle = h;
        m_layout = layout;
        return true;
    }

    void close() {
        if (m_layout) {
            UnmapViewOfFile(m_layout);
            m_layout = nullptr;
        }
        if (m_handle) {
            CloseHandle(m_handle);
            m_handle = nullptr;
        }
    }

    bool is_open() const noexcept { return m_layout != nullptr; }

    void write_state(const VrStateSlot& state, const VrShmOpticsSnapshot* optSnap = nullptr) noexcept {
        if (!m_layout) return;
        const uint32_t curSlot = m_layout->header.activeSlot.load(std::memory_order_relaxed) & 1u;
        const uint32_t nextSlot = curSlot ^ 1u;
        const uint64_t nowNs = state.hostMonotonicNs != 0ULL ? state.hostMonotonicNs : vr_monotonic_now_ns();

        // Enter odd sequence (writer active) before mutating the inactive slot.
        uint32_t s = m_layout->header.seq.load(std::memory_order_relaxed);
        if ((s & 1u) != 0u) {
            s += 1u;
            m_layout->header.seq.store(s, std::memory_order_release);
        }
        m_layout->header.seq.store(s + 1u, std::memory_order_release);
        std::atomic_thread_fence(std::memory_order_release);

        std::memcpy(&m_layout->slots[nextSlot], &state, sizeof(VrStateSlot));
        m_layout->slots[nextSlot].hostMonotonicNs = nowNs;
        if (optSnap != nullptr) {
            m_layout->header.reserved[0] = optSnap->opticsGen;
            m_layout->header.reserved[1] = vr_float_to_u32(optSnap->projTanHalfH);
            m_layout->header.reserved[2] = vr_float_to_u32(optSnap->projTanUp);
            m_layout->header.reserved[3] = vr_float_to_u32(optSnap->projTanDown);
            m_layout->header.reserved[4] = vr_float_to_u32(optSnap->ipdMeters);
        }
        m_layout->header.activeSlot.store(nextSlot, std::memory_order_release);
        m_layout->header.lastWriteNs.store(nowNs, std::memory_order_release);

        // Publish even sequence (stable snapshot ready).
        std::atomic_thread_fence(std::memory_order_release);
        m_layout->header.seq.store(s + 2u, std::memory_order_release);
    }

private:
    HANDLE m_handle = nullptr;
    Desk2XRVrStateShmLayout* m_layout = nullptr;
};

class VrShmReader {
public:
    ~VrShmReader() { close(); }

    bool open(const wchar_t* name = kVrStateShmLocalName) {
        if (m_layout) return true;
        if (!name || !name[0]) return false;
        HANDLE h = OpenFileMappingW(FILE_MAP_READ, FALSE, name);
        if (!h) return false;
        const void* view = MapViewOfFile(h, FILE_MAP_READ, 0, 0, sizeof(Desk2XRVrStateShmLayout));
        if (!view) {
            CloseHandle(h);
            return false;
        }
        const auto* layout = static_cast<const Desk2XRVrStateShmLayout*>(view);
        if (layout->header.magic != kVrStateShmMagic ||
            layout->header.version != kVrStateShmVersion ||
            layout->header.structSize != sizeof(Desk2XRVrStateShmLayout)) {
            UnmapViewOfFile(view);
            CloseHandle(h);
            return false;
        }
        m_handle = h;
        m_layout = layout;
        return true;
    }

    void close() {
        if (m_layout) {
            UnmapViewOfFile(m_layout);
            m_layout = nullptr;
        }
        if (m_handle) {
            CloseHandle(m_handle);
            m_handle = nullptr;
        }
    }

    bool is_open() const noexcept { return m_layout != nullptr; }

    bool read_latest(
        VrStateSlot& out,
        uint32_t* outSeq = nullptr,
        const wchar_t* name = kVrStateShmLocalName,
        VrShmOpticsSnapshot* outOptics = nullptr) {
        if (!m_layout && !open(name)) return false;
        for (int attempt = 0; attempt < 8; ++attempt) {
            const uint32_t s1 = m_layout->header.seq.load(std::memory_order_acquire);
            if ((s1 & 1u) != 0u) {
                YieldProcessor();
                continue;
            }
            const uint32_t slot = m_layout->header.activeSlot.load(std::memory_order_acquire) & 1u;
            std::memcpy(&out, &m_layout->slots[slot], sizeof(VrStateSlot));
            VrShmOpticsSnapshot opt{};
            if (outOptics != nullptr) {
                opt.opticsGen = m_layout->header.reserved[0];
                opt.projTanHalfH = vr_u32_to_float(m_layout->header.reserved[1]);
                opt.projTanUp = vr_u32_to_float(m_layout->header.reserved[2]);
                opt.projTanDown = vr_u32_to_float(m_layout->header.reserved[3]);
                opt.ipdMeters = vr_u32_to_float(m_layout->header.reserved[4]);
            }
            std::atomic_thread_fence(std::memory_order_acquire);
            const uint32_t s2 = m_layout->header.seq.load(std::memory_order_acquire);
            if (s1 == s2) {
                if (outSeq) *outSeq = s2;
                if (outOptics) *outOptics = opt;
                return true;
            }
        }
        return false;
    }

private:
    HANDLE m_handle = nullptr;
    const Desk2XRVrStateShmLayout* m_layout = nullptr;
};

#pragma pack(push, 1)
enum class VrIpcMsgType : uint16_t {
    Hello            = 1,
    SessionConfig    = 2,
    SwapSetCreated   = 3,
    SwapSetDestroyed = 4,
    PresentFrame     = 5,
    Ack              = 6,
    Shutdown         = 7,
    SceneAppChanged  = 8,
    ControllerStatus = 9,
};

struct VrIpcHeader {
    uint32_t magic;      // kVrIpcMagic ("D2VI")
    uint16_t version;    // kVrIpcVersion (1)
    uint16_t type;       // VrIpcMsgType
    uint32_t payloadLen;
    uint32_t seq;
};
static_assert(sizeof(VrIpcHeader) == 16, "VrIpcHeader must be 16 bytes");

struct VrIpcHelloPayload {
    uint32_t driverPid;
    uint32_t protocolVersion;
    uint32_t reserved[2];
};
static_assert(sizeof(VrIpcHelloPayload) == 16, "VrIpcHelloPayload must be 16 bytes");

struct VrIpcSwapSetPayload {
    uint32_t ownerPid;
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t sampleCount;
    uint32_t textureFlags;
    uint64_t handles[3];
};
static_assert(sizeof(VrIpcSwapSetPayload) == 48, "VrIpcSwapSetPayload must be 48 bytes");

struct VrIpcSwapSetDestroyedPayload {
    uint64_t handle;
    uint32_t ownerPid;
    uint32_t allForPid; // 1 when DestroyAllSwapTextureSets(ownerPid) was called
};
static_assert(sizeof(VrIpcSwapSetDestroyedPayload) == 16, "VrIpcSwapSetDestroyedPayload must be 16 bytes");

struct VrIpcSceneAppPayload {
    uint32_t scenePid;
    uint32_t reserved;
};
static_assert(sizeof(VrIpcSceneAppPayload) == 8, "VrIpcSceneAppPayload must be 8 bytes");

struct VrIpcControllerStatusPayload {
    uint32_t externalControllerCount;
    uint32_t virtualControllersActive; // 1 = active, 0 = yielded/disabled
};
static_assert(sizeof(VrIpcControllerStatusPayload) == 8, "VrIpcControllerStatusPayload must be 8 bytes");

struct VrIpcLayerPair {
    uint64_t leftHandle;
    uint64_t rightHandle;
    float    leftBounds[4];  // uMin, uMax, vMin, vMax
    float    rightBounds[4]; // uMin, uMax, vMin, vMax
};
static_assert(sizeof(VrIpcLayerPair) == 48, "VrIpcLayerPair must be 48 bytes");

struct VrIpcPresentPayload {
    uint64_t       leftHandle;
    uint64_t       rightHandle;
    uint64_t       syncHandle;
    uint32_t       poseSeq;
    uint32_t       frameIndex;
    float          hmdPoseMat34[12];
    float          predictionSec;
    uint32_t       layerCount;
    VrIpcLayerPair layers[kVrMaxSubmitLayers];
};
static_assert(sizeof(VrIpcPresentPayload) == 88 + 48 * kVrMaxSubmitLayers, "VrIpcPresentPayload size mismatch");
#pragma pack(pop)

} // namespace desk2xr
