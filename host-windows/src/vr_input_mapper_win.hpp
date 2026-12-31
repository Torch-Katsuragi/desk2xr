#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "vr_shared_win.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_set>

namespace desk2xr {

// Stateful WASD + turn/jump/menu mapper with strict focus-loss and dance-lock zero-reset guards.
// Converts desktop keyboard events into virtual Valve Index-compatible controller axes/buttons
// strictly while PCVR holds focus and dance lock is OFF.
class VrWasdController {
public:
    void reset_all() noexcept {
        m_pressedVks.clear();
        m_leftStickX = 0.0f;
        m_leftStickY = 0.0f;
        m_rightStickX = 0.0f;
        m_mouseTurnX = 0.0f;
        m_mouseTurnExpireMs = 0ULL;
        m_mouseScrollY = 0.0f;
        m_mouseScrollExpireMs = 0ULL;
        m_mouseLeftDown = false;
        m_mouseRightDown = false;
        m_mouseGripHeld = false;
        m_mouseThrowStartMs = 0ULL;
        m_kbGesture[0] = VrChatHandGesture::None;
        m_kbGesture[1] = VrChatHandGesture::None;
        m_kbMouseSuppressUntilMs[0] = 0ULL;
        m_kbMouseSuppressUntilMs[1] = 0ULL;
        m_leftBPulseUntilMs = 0ULL;
        m_leftBDoubleTapStartMs = 0ULL;
        m_leftBDoubleTapPhase = 0u;
        m_leftAPulseUntilMs = 0ULL;
        m_leftTrigPulseUntilMs = 0ULL;
        m_leftButtons = 0u;
        m_rightButtons = 0u;
    }

    void reset_posture() noexcept {
        m_postureOffsetM = 0.0f;
    }

    float posture_offset_m() const noexcept { return m_postureOffsetM; }

    void set_vr_focused(bool focused) noexcept {
        m_vrFocused = focused;
        if (!m_vrFocused) {
            reset_all();
        }
    }

    void set_dance_lock(bool locked) noexcept {
        m_danceLock = locked;
        if (m_danceLock) {
            reset_all();
        }
    }

    bool is_vr_focused() const noexcept { return m_vrFocused; }
    bool is_dance_locked() const noexcept { return m_danceLock; }
    bool is_generic_profile() const noexcept { return m_genericProfile; }

    void set_generic_profile(bool generic) noexcept {
        if (m_genericProfile == generic) return;
        const bool switchingToGeneric = generic && !m_genericProfile;
        m_genericProfile = generic;
        if (switchingToGeneric) {
            m_postureOffsetM = 0.0f;
            m_leftBDoubleTapStartMs = 0ULL;
            m_leftBDoubleTapPhase = 0u;
            m_leftAPulseUntilMs = 0ULL;
            m_leftTrigPulseUntilMs = 0ULL;
            m_mouseLeftDown = false;
            m_mouseRightDown = false;
            m_mouseGripHeld = false;
            m_mouseThrowStartMs = 0ULL;
            m_kbGesture[0] = VrChatHandGesture::None;
            m_kbGesture[1] = VrChatHandGesture::None;
            m_pressedVks.erase('R');
            m_pressedVks.erase('C');
            m_pressedVks.erase('Z');
            m_pressedVks.erase(0x09);
            m_pressedVks.erase(0x0D);
            recompute_outputs();
        }
    }

    float left_stick_x() const noexcept { return m_leftStickX; }
    float left_stick_y() const noexcept { return m_leftStickY; }
    float right_stick_x() const noexcept { return m_rightStickX; }
    float mouse_turn_x() const noexcept { return m_mouseTurnX; }
    uint32_t left_buttons() const noexcept { return m_leftButtons; }
    uint32_t right_buttons() const noexcept { return m_rightButtons; }

    bool on_mouse_turn_delta(int16_t dx, uint64_t nowMs) noexcept {
        if (!m_vrFocused || m_danceLock) {
            return false;
        }
        const float target = std::clamp(static_cast<float>(dx) / 18.0f, -1.0f, 1.0f);
        m_mouseTurnX = (std::fabs(target) > 1e-4f)
            ? std::clamp(0.70f * target + 0.30f * m_mouseTurnX, -1.0f, 1.0f)
            : 0.0f;
        m_mouseTurnExpireMs = (std::fabs(m_mouseTurnX) > 1e-4f) ? (nowMs + 65ULL) : 0ULL;
        if (dx != 0) {
            m_kbMouseSuppressUntilMs[1] = nowMs + kKbMouseSuppressCooldownMs;
        }
        return true;
    }

    bool on_mouse_wheel(int16_t wheelSteps, uint64_t nowMs) noexcept {
        if (!m_vrFocused || m_danceLock || wheelSteps == 0) {
            return false;
        }
        m_mouseScrollY = std::clamp(static_cast<float>(wheelSteps) * 0.85f, -1.0f, 1.0f);
        m_mouseScrollExpireMs = nowMs + 110ULL;
        return true;
    }

    bool on_mouse_buttons(uint8_t btnMask, uint64_t nowMs, bool shiftHeld = false) noexcept {
        if (!m_vrFocused || m_danceLock || m_genericProfile) {
            m_mouseLeftDown = false;
            m_mouseRightDown = false;
            m_mouseGripHeld = false;
            m_mouseThrowStartMs = 0ULL;
            return false;
        }
        const bool nextLeft = (btnMask & 0x01u) != 0u;
        const bool nextRight = (btnMask & 0x02u) != 0u;
        if (nextRight && !m_mouseRightDown) {
            if (m_mouseGripHeld && (shiftHeld || is_shift_held()) && nowMs > 0ULL) {
                // Keep grip active briefly while advancing synthetic right hand forward for velocity-based throw.
                m_mouseThrowStartMs = nowMs;
            } else {
                m_mouseThrowStartMs = 0ULL;
                m_mouseGripHeld = !m_mouseGripHeld;
            }
        }
        m_mouseRightDown = nextRight;
        m_mouseLeftDown = nextLeft;
        return true;
    }

    bool is_mouse_right_hand_active() const noexcept {
        return m_vrFocused && !m_danceLock && !m_genericProfile &&
               (m_mouseGripHeld || m_mouseLeftDown || m_mouseThrowStartMs != 0ULL);
    }

    bool is_mouse_grip_held() const noexcept { return m_mouseGripHeld; }
    bool is_mouse_left_down() const noexcept { return m_mouseLeftDown; }
    bool is_mouse_throwing() const noexcept { return m_mouseThrowStartMs != 0ULL; }

    bool is_shift_held() const noexcept {
        return m_pressedVks.count(0x10) != 0u ||
               m_pressedVks.count(0xA0) != 0u ||
               m_pressedVks.count(0xA1) != 0u;
    }

    void set_kb_gesture(int side, VrChatHandGesture g) noexcept {
        if (side == 0 || side == 1) {
            m_kbGesture[side] = g;
        }
    }

    VrChatHandGesture toggle_kb_gesture(int side, VrChatHandGesture g) noexcept {
        if (side != 0 && side != 1) return VrChatHandGesture::None;
        if (g == VrChatHandGesture::None || m_kbGesture[side] == g) {
            m_kbGesture[side] = VrChatHandGesture::None;
        } else {
            m_kbGesture[side] = g;
        }
        return m_kbGesture[side];
    }

    VrChatHandGesture kb_gesture(int side) const noexcept {
        return (side == 0 || side == 1) ? m_kbGesture[side] : VrChatHandGesture::None;
    }

    static VrChatHandGesture vrchat_gesture_for_fk(uint16_t vk) noexcept {
        switch (vk) {
        case 0x70: return VrChatHandGesture::None;      // F1
        case 0x71: return VrChatHandGesture::Fist;      // F2
        case 0x72: return VrChatHandGesture::OpenHand;  // F3
        case 0x73: return VrChatHandGesture::Point;     // F4
        case 0x74: return VrChatHandGesture::Victory;   // F5
        case 0x75: return VrChatHandGesture::RockNRoll; // F6
        case 0x76: return VrChatHandGesture::Handgun;   // F7
        case 0x77: return VrChatHandGesture::ThumbsUp;  // F8
        default:   return VrChatHandGesture::None;
        }
    }

    static bool is_vrchat_system_hotkey(uint16_t vk, bool ctrl, bool shift, bool alt) noexcept {
        if (alt) return false;
        if (vk == 0x23 && !ctrl) return true; // End (AFK toggle)
        if (vk == 0x7B) return true;          // F12 / Ctrl+F12 (screenshots)
        if (ctrl && (vk == 'H' || vk == 'N' || vk == 0xDC /* VK_OEM_5 */ || vk == 0xE2 /* VK_OEM_102 */)) {
            return true;                      // Ctrl+H (HUD), Ctrl+N (nametags), Ctrl+\ (reset avatar)
        }
        if (shift && !ctrl && vk == 0x7A) {
            return true;                      // Shift+F11 (Safe Mode)
        }
        return false;
    }

    bool is_kb_mouse_hand_suppressed_side(int side, uint64_t nowMs) const noexcept {
        if (side != 0 && side != 1) return false;
        for (uint16_t vk : m_pressedVks) {
            if (is_hand_suppress_vk_for_side(vk, side, m_genericProfile)) return true;
        }
        return (m_kbMouseSuppressUntilMs[side] != 0ULL && nowMs > 0ULL && nowMs < m_kbMouseSuppressUntilMs[side]);
    }

    bool is_kb_mouse_hand_suppressed(uint64_t nowMs) const noexcept {
        return is_kb_mouse_hand_suppressed_side(0, nowMs) || is_kb_mouse_hand_suppressed_side(1, nowMs);
    }

    bool expire_mouse_turn(uint64_t nowMs) noexcept {
        if (m_mouseTurnExpireMs != 0ULL && nowMs >= m_mouseTurnExpireMs) {
            m_mouseTurnX = 0.0f;
            m_mouseTurnExpireMs = 0ULL;
            return true;
        }
        return false;
    }

    bool tick_timers(uint64_t nowMs) const noexcept {
        bool expired = false;
        if (m_mouseTurnExpireMs != 0ULL && nowMs >= m_mouseTurnExpireMs) {
            m_mouseTurnX = 0.0f;
            m_mouseTurnExpireMs = 0ULL;
            expired = true;
        }
        if (m_mouseScrollExpireMs != 0ULL && nowMs >= m_mouseScrollExpireMs) {
            m_mouseScrollY = 0.0f;
            m_mouseScrollExpireMs = 0ULL;
            expired = true;
        }
        for (int s = 0; s < 2; ++s) {
            if (m_kbMouseSuppressUntilMs[s] != 0ULL && nowMs >= m_kbMouseSuppressUntilMs[s]) {
                m_kbMouseSuppressUntilMs[s] = 0ULL;
                expired = true;
            }
        }
        if (m_leftBPulseUntilMs != 0ULL && nowMs >= m_leftBPulseUntilMs) {
            m_leftBPulseUntilMs = 0ULL;
            expired = true;
        }
        if (m_leftBDoubleTapStartMs != 0ULL) {
            const uint64_t dt = (nowMs >= m_leftBDoubleTapStartMs) ? (nowMs - m_leftBDoubleTapStartMs) : 0ULL;
            const uint8_t newPhase = (dt < 85ULL) ? 1u : (dt < 170ULL) ? 2u : (dt < 255ULL) ? 3u : 0u;
            if (newPhase != m_leftBDoubleTapPhase) {
                m_leftBDoubleTapPhase = newPhase;
                if (newPhase == 0u) {
                    m_leftBDoubleTapStartMs = 0ULL;
                }
                expired = true;
            }
        }
        if (m_leftAPulseUntilMs != 0ULL && nowMs >= m_leftAPulseUntilMs) {
            m_leftAPulseUntilMs = 0ULL;
            expired = true;
        }
        if (m_leftTrigPulseUntilMs != 0ULL && nowMs >= m_leftTrigPulseUntilMs) {
            m_leftTrigPulseUntilMs = 0ULL;
            expired = true;
        }
        if (m_mouseThrowStartMs != 0ULL && nowMs >= m_mouseThrowStartMs) {
            const uint64_t dt = nowMs - m_mouseThrowStartMs;
            if (dt >= 36ULL && m_mouseGripHeld) {
                m_mouseGripHeld = false;
                expired = true;
            }
            if (dt >= 150ULL) {
                m_mouseThrowStartMs = 0ULL;
                expired = true;
            }
        }
        return expired;
    }

    // Returns true if the key event was consumed by the PCVR mapper.
    bool on_key_event(uint16_t vk, bool down, bool* outMicMuteToggled = nullptr, uint64_t nowMs = 0ULL) {
        if (outMicMuteToggled) *outMicMuteToggled = false;
        if (!m_vrFocused || m_danceLock) {
            return false;
        }
        if (!is_mapped_vk_for_profile(vk, m_genericProfile)) {
            return false;
        }
        const bool wasDown = (m_pressedVks.count(vk) != 0u);
        const uint64_t baseMs = (nowMs > 0ULL) ? nowMs : 1ULL;
        if (down) {
            m_pressedVks.insert(vk);
            const int supSide = hand_suppress_side_for_profile(vk, m_genericProfile);
            if (supSide >= 0) {
                if (nowMs > 0ULL) {
                    m_kbMouseSuppressUntilMs[supSide] = nowMs + kKbMouseSuppressCooldownMs;
                }
            } else if (vk == 0x1B || vk == 0x09 || vk == 'R') {
                bool anyLeftHeld = false;
                for (uint16_t heldVk : m_pressedVks) {
                    if (is_hand_suppress_vk_for_side(heldVk, 0, m_genericProfile)) { anyLeftHeld = true; break; }
                }
                if (!anyLeftHeld) {
                    m_kbMouseSuppressUntilMs[0] = 0ULL;
                }
            }
            if (!wasDown) {
                if (vk == 0x1B) {
                    // Crisp menu tap (Left B/Y press)
                    m_leftBDoubleTapStartMs = 0ULL;
                    m_leftBDoubleTapPhase = 0u;
                    m_leftBPulseUntilMs = baseMs + 120ULL;
                } else if (!m_genericProfile && vk == 0x09) {
                    // Direct front-floating Main Menu double-tap (Left B/Y double-tap)
                    m_leftBPulseUntilMs = 0ULL;
                    m_leftBDoubleTapStartMs = baseMs;
                    m_leftBDoubleTapPhase = 1u;
                } else if (!m_genericProfile && vk == 'R') {
                    // Action Menu long-press (sustained Left B/Y press)
                    m_leftBDoubleTapStartMs = 0ULL;
                    m_leftBDoubleTapPhase = 0u;
                    m_leftBPulseUntilMs = baseMs + 650ULL;
                } else if (!m_genericProfile && vk == 0x0D) {
                    // Action Menu select / confirm (Left Trigger pull + click)
                    m_leftTrigPulseUntilMs = baseMs + 150ULL;
                } else if (vk == 'M' || vk == 'V') {
                    // VRChat profile: Left A tap only so Desk2XR host mic mute does not phase-invert VRChat's mute state.
                    // Generic PCVR profile: toggle Desk2XR host VR mic mute callback.
                    if (!m_genericProfile) {
                        m_leftAPulseUntilMs = baseMs + 150ULL;
                    } else if (outMicMuteToggled) {
                        *outMicMuteToggled = true;
                    }
                } else if (!m_genericProfile && vk == 'C') {
                    m_postureOffsetM = (std::fabs(m_postureOffsetM + 0.45f) < 0.05f) ? 0.0f : -0.45f;
                } else if (!m_genericProfile && vk == 'Z') {
                    m_postureOffsetM = (std::fabs(m_postureOffsetM + 0.92f) < 0.05f) ? 0.0f : -0.92f;
                } else if (vk == 0x20) {
                    // Jumping stands up cleanly from crouch/prone.
                    m_postureOffsetM = 0.0f;
                }
            }
        } else {
            m_pressedVks.erase(vk);
            const int supSide = hand_suppress_side_for_profile(vk, m_genericProfile);
            if (supSide >= 0 && nowMs > 0ULL) {
                m_kbMouseSuppressUntilMs[supSide] = nowMs + kKbMouseSuppressCooldownMs;
            }
        }
        recompute_outputs();
        return true;
    }

    // Merges WASD axes/buttons into the controller state array.
    // Under dance lock, zeroes ALL buttons/axes/triggers/grips while preserving poses and 26-joint bones.
    void apply_to_controllers(VrControllerState ctrls[2], bool danceLock, uint64_t nowMs = 0ULL, const float* hmdPose7 = nullptr) const noexcept {
        if (!ctrls) return;
        if (nowMs > 0ULL) {
            tick_timers(nowMs);
        }
        if (danceLock || m_danceLock) {
            for (int i = 0; i < 2; ++i) {
                ctrls[i].triggerVal = 0.0f;
                ctrls[i].gripVal = 0.0f;
                ctrls[i].thumbstick[0] = 0.0f;
                ctrls[i].thumbstick[1] = 0.0f;
                ctrls[i].buttonsMask = 0u;
            }
            m_appliedLeftStick = false;
            m_appliedRightStick = false;
            m_appliedRightStickY = false;
            m_appliedLeftButtons = 0u;
            m_appliedRightButtons = 0u;
            m_appliedLeftTrig = false;
            m_appliedMouseRightTrig = false;
            m_appliedMouseRightGrip = false;
            return;
        }
        if (!m_vrFocused) {
            return;
        }
        const bool mouseRightActive = is_mouse_right_hand_active();
        for (int i = 0; i < 2; ++i) {
            if (!is_kb_mouse_hand_suppressed_side(i, nowMs)) {
                continue;
            }
            const bool handHoldingGrip = (ctrls[i].valid != 0u) &&
                (((ctrls[i].buttonsMask & kVrBtnGripClick) != 0u) || ctrls[i].gripVal >= 0.75f);
            if (handHoldingGrip || (i == 1 && mouseRightActive)) {
                continue;
            }
            ctrls[i].valid = 0u;
            ctrls[i].handConfidence = 0.0f;
            ctrls[i].bonesValid &= ~kVrBoneFlagFingerAngles;
            ctrls[i].triggerVal = 0.0f;
            ctrls[i].gripVal = 0.0f;
            ctrls[i].buttonsMask =
                (ctrls[i].buttonsMask & (kVrBtnA | kVrBtnB | kVrBtnThumbstickClick | kVrBtnSystem | kVrBtnMenu)) |
                kVrBtnTouchValid | kVrBtnThumbTouch;
        }
        const bool leftActive = (std::fabs(m_leftStickX) > 1e-4f || std::fabs(m_leftStickY) > 1e-4f);
        if (leftActive) {
            ctrls[0].thumbstick[0] = std::clamp(m_leftStickX, -1.0f, 1.0f);
            ctrls[0].thumbstick[1] = std::clamp(m_leftStickY, -1.0f, 1.0f);
            m_appliedLeftStick = true;
        } else if (m_appliedLeftStick) {
            ctrls[0].thumbstick[0] = 0.0f;
            ctrls[0].thumbstick[1] = 0.0f;
            m_appliedLeftStick = false;
        }

        const float effectiveRightX = (std::fabs(m_rightStickX) > 1e-4f) ? m_rightStickX : m_mouseTurnX;
        const bool rightActive = (std::fabs(effectiveRightX) > 1e-4f);
        if (rightActive) {
            ctrls[1].thumbstick[0] = std::clamp(effectiveRightX, -1.0f, 1.0f);
            m_appliedRightStick = true;
        } else if (m_appliedRightStick) {
            ctrls[1].thumbstick[0] = 0.0f;
            m_appliedRightStick = false;
        }

        if (std::fabs(m_mouseScrollY) > 1e-4f) {
            ctrls[1].thumbstick[1] = std::clamp(m_mouseScrollY, -1.0f, 1.0f);
            m_appliedRightStickY = true;
        } else if (m_appliedRightStickY) {
            ctrls[1].thumbstick[1] = 0.0f;
            m_appliedRightStickY = false;
        }

        uint32_t effLeftButtons = m_leftButtons;
        if (m_leftBPulseUntilMs != 0ULL || m_leftBDoubleTapPhase == 1u || m_leftBDoubleTapPhase == 3u) {
            effLeftButtons |= kVrBtnB;
        }
        if (m_leftAPulseUntilMs != 0ULL) effLeftButtons |= kVrBtnA;
        if (m_leftTrigPulseUntilMs != 0ULL) {
            effLeftButtons |= kVrBtnTriggerClick;
            ctrls[0].triggerVal = 1.0f;
            m_appliedLeftTrig = true;
        } else if (m_appliedLeftTrig) {
            ctrls[0].triggerVal = 0.0f;
            m_appliedLeftTrig = false;
        }

        ctrls[0].buttonsMask = (ctrls[0].buttonsMask & ~m_appliedLeftButtons) | effLeftButtons;
        ctrls[1].buttonsMask = (ctrls[1].buttonsMask & ~m_appliedRightButtons) | m_rightButtons;
        m_appliedLeftButtons = effLeftButtons;
        m_appliedRightButtons = m_rightButtons;

        // VRChat desktop-style mouse Grab/Use/Drop overlay on right controller (after suppression guard).
        if (!m_genericProfile) {
            if (m_mouseGripHeld) {
                ctrls[1].gripVal = std::max(ctrls[1].gripVal, 1.0f);
                ctrls[1].buttonsMask |= (kVrBtnGripClick | kVrBtnGripTouch | kVrBtnTouchValid);
                m_appliedMouseRightGrip = true;
            } else if (m_appliedMouseRightGrip) {
                if (ctrls[1].valid == 0u) {
                    ctrls[1].gripVal = 0.0f;
                    ctrls[1].buttonsMask &= ~(kVrBtnGripClick | kVrBtnGripTouch);
                }
                m_appliedMouseRightGrip = false;
            }
            if (m_mouseLeftDown) {
                ctrls[1].triggerVal = std::max(ctrls[1].triggerVal, 1.0f);
                ctrls[1].buttonsMask |= (kVrBtnTriggerClick | kVrBtnTriggerTouch | kVrBtnTouchValid);
                m_appliedMouseRightTrig = true;
            } else if (m_appliedMouseRightTrig) {
                if (ctrls[1].valid == 0u) {
                    ctrls[1].triggerVal = 0.0f;
                    ctrls[1].buttonsMask &= ~(kVrBtnTriggerClick | kVrBtnTriggerTouch);
                }
                m_appliedMouseRightTrig = false;
            }
            if (mouseRightActive && ctrls[1].valid == 0u && hmdPose7 != nullptr) {
                const VrVec3 hmdPos{ hmdPose7[0], hmdPose7[1], hmdPose7[2] };
                const VrQuat hmdQuat = vr_quat_normalize({ hmdPose7[3], hmdPose7[4], hmdPose7[5], hmdPose7[6] });
                const VrVec3 fwd = vr_quat_rotate(hmdQuat, { 0.0f, 0.0f, -1.0f });
                const VrVec3 right = vr_quat_rotate(hmdQuat, { 1.0f, 0.0f, 0.0f });
                const VrVec3 up = vr_quat_rotate(hmdQuat, { 0.0f, 1.0f, 0.0f });
                float throwDist = 0.0f;
                if (m_mouseThrowStartMs != 0ULL && nowMs >= m_mouseThrowStartMs) {
                    const float tSec = std::min(0.052f, static_cast<float>(nowMs - m_mouseThrowStartMs) * 0.001f);
                    throwDist = 5.5f * tSec;
                }
                const VrVec3 pos{
                    hmdPos.x + fwd.x * (0.42f + throwDist) + right.x * 0.10f - up.x * (0.14f - 0.25f * throwDist),
                    std::max(0.08f, hmdPos.y + fwd.y * (0.42f + throwDist) + right.y * 0.10f - up.y * (0.14f - 0.25f * throwDist)),
                    hmdPos.z + fwd.z * (0.42f + throwDist) + right.z * 0.10f - up.z * (0.14f - 0.25f * throwDist)
                };
                const VrQuat rawQuat = vr_quat_normalize(vr_quat_mul(hmdQuat, vr_quat_conj(vr_touch_tip_offset())));
                ctrls[1].aimPose[0] = pos.x; ctrls[1].aimPose[1] = pos.y; ctrls[1].aimPose[2] = pos.z;
                ctrls[1].aimPose[3] = rawQuat.x; ctrls[1].aimPose[4] = rawQuat.y; ctrls[1].aimPose[5] = rawQuat.z; ctrls[1].aimPose[6] = rawQuat.w;
                ctrls[1].gripPose[0] = pos.x; ctrls[1].gripPose[1] = pos.y; ctrls[1].gripPose[2] = pos.z;
                ctrls[1].gripPose[3] = rawQuat.x; ctrls[1].gripPose[4] = rawQuat.y; ctrls[1].gripPose[5] = rawQuat.z; ctrls[1].gripPose[6] = rawQuat.w;
                ctrls[1].valid = 1u;
                ctrls[1].handConfidence = 0.85f;
                ctrls[1].bonesValid |= kVrBoneFlagRawPose;
            }
            for (int i = 0; i < 2; ++i) {
                if (m_kbGesture[i] != VrChatHandGesture::None) {
                    vr_apply_chat_gesture_to_controller(ctrls[i], m_kbGesture[i]);
                }
            }
        }
    }

private:
    static constexpr uint64_t kKbMouseSuppressCooldownMs = 120ULL;

    static int hand_suppress_side_for_profile(uint16_t vk, bool generic) noexcept {
        switch (vk) {
        case 'W': case 'A': case 'S': case 'D':
        case 'Q': case 'E':
        case 'M': case 'V':
        case 0x10: // VK_SHIFT
        case 0xA0: // VK_LSHIFT
        case 0xA1: // VK_RSHIFT
        case 0x20: // VK_SPACE
            return 0;
        case 'C': case 'Z':
            return generic ? -1 : 0;
        case 0x25: // VK_LEFT
        case 0x27: // VK_RIGHT
            return 1;
        default:
            return -1;
        }
    }

    static bool is_hand_suppress_vk_for_side(uint16_t vk, int side, bool generic) noexcept {
        return hand_suppress_side_for_profile(vk, generic) == side;
    }

    static bool is_hand_suppress_vk_for_profile(uint16_t vk, bool generic) noexcept {
        return hand_suppress_side_for_profile(vk, generic) >= 0;
    }

    static bool is_mapped_vk_for_profile(uint16_t vk, bool generic) noexcept {
        switch (vk) {
        case 'W': case 'A': case 'S': case 'D':
        case 'Q': case 'E':
        case 'M': case 'V':
        case 0x10: // VK_SHIFT
        case 0xA0: // VK_LSHIFT
        case 0xA1: // VK_RSHIFT
        case 0x20: // VK_SPACE
        case 0x25: // VK_LEFT
        case 0x27: // VK_RIGHT
        case 0x1B: // VK_ESCAPE
            return true;
        case 'R':
        case 'C': case 'Z':
        case 0x09: // VK_TAB
        case 0x0D: // VK_RETURN
            return !generic;
        default:
            return false;
        }
    }

    bool held(uint16_t vk) const noexcept {
        return m_pressedVks.count(vk) != 0u;
    }

    void recompute_outputs() noexcept {
        const bool sprinting = held(0x10) || held(0xA0) || held(0xA1);
        float lx = 0.0f;
        float ly = 0.0f;
        if (held('W')) ly += 1.0f;
        if (held('S')) ly -= 1.0f;
        if (held('D')) lx += 1.0f;
        if (held('A')) lx -= 1.0f;
        const float mag = std::hypot(lx, ly);
        if (mag > 1.0f) {
            lx /= mag;
            ly /= mag;
        }
        const float moveScale = sprinting ? 1.0f : 0.60f;
        m_leftStickX = lx * moveScale;
        m_leftStickY = ly * moveScale;

        float rx = 0.0f;
        if (held('E') || held(0x27)) rx += 1.0f; // E or Right Arrow
        if (held('Q') || held(0x25)) rx -= 1.0f; // Q or Left Arrow
        m_rightStickX = rx;

        uint32_t lb = 0u;
        uint32_t rb = 0u;
        if (sprinting)                                  lb |= kVrBtnThumbstickClick; // Shift = sprint (for titles binding L3)
        if (!m_genericProfile && held('R'))             lb |= kVrBtnB;               // R held = keep Left B held past 650ms pulse
        if (!m_genericProfile && (held('V') || held('M'))) lb |= kVrBtnA;            // V/M held = sustained PTT in VRChat profile
        if (held(0x20))                                 rb |= kVrBtnA;               // Space = jump
        m_leftButtons = lb;
        m_rightButtons = rb;
    }

    bool m_vrFocused = true;
    bool m_danceLock = false;
    bool m_genericProfile = false;
    std::unordered_set<uint16_t> m_pressedVks;
    float m_leftStickX = 0.0f;
    float m_leftStickY = 0.0f;
    float m_rightStickX = 0.0f;
    mutable float m_mouseTurnX = 0.0f;
    mutable uint64_t m_mouseTurnExpireMs = 0ULL;
    mutable float m_mouseScrollY = 0.0f;
    mutable uint64_t m_mouseScrollExpireMs = 0ULL;
    mutable uint64_t m_kbMouseSuppressUntilMs[2] = { 0ULL, 0ULL };
    mutable uint64_t m_leftBPulseUntilMs = 0ULL;
    mutable uint64_t m_leftBDoubleTapStartMs = 0ULL;
    mutable uint8_t m_leftBDoubleTapPhase = 0u;
    mutable uint64_t m_leftAPulseUntilMs = 0ULL;
    mutable uint64_t m_leftTrigPulseUntilMs = 0ULL;
    float m_postureOffsetM = 0.0f;
    uint32_t m_leftButtons = 0u;
    uint32_t m_rightButtons = 0u;
    mutable bool m_appliedLeftStick = false;
    mutable bool m_appliedRightStick = false;
    mutable bool m_appliedRightStickY = false;
    mutable bool m_appliedLeftTrig = false;
    mutable bool m_appliedMouseRightTrig = false;
    mutable bool m_appliedMouseRightGrip = false;
    bool m_mouseLeftDown = false;
    bool m_mouseRightDown = false;
    mutable bool m_mouseGripHeld = false;
    mutable uint64_t m_mouseThrowStartMs = 0ULL;
    VrChatHandGesture m_kbGesture[2] = { VrChatHandGesture::None, VrChatHandGesture::None };
    mutable uint32_t m_appliedLeftButtons = 0u;
    mutable uint32_t m_appliedRightButtons = 0u;
};

} // namespace desk2xr
