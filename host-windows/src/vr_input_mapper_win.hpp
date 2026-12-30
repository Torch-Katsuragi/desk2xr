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
        m_kbMouseSuppressUntilMs = 0ULL;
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
            m_kbMouseSuppressUntilMs = nowMs + kKbMouseSuppressCooldownMs;
        }
        return true;
    }

    bool is_kb_mouse_hand_suppressed(uint64_t nowMs) const noexcept {
        for (uint16_t vk : m_pressedVks) {
            if (is_hand_suppress_vk_for_profile(vk, m_genericProfile)) return true;
        }
        return (m_kbMouseSuppressUntilMs != 0ULL && nowMs > 0ULL && nowMs < m_kbMouseSuppressUntilMs);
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
        if (m_kbMouseSuppressUntilMs != 0ULL && nowMs >= m_kbMouseSuppressUntilMs) {
            m_kbMouseSuppressUntilMs = 0ULL;
            expired = true;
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
            if (is_hand_suppress_vk_for_profile(vk, m_genericProfile)) {
                if (nowMs > 0ULL) {
                    m_kbMouseSuppressUntilMs = nowMs + kKbMouseSuppressCooldownMs;
                }
            } else if (vk == 0x1B || vk == 0x09 || vk == 'R') {
                bool anyHeld = false;
                for (uint16_t heldVk : m_pressedVks) {
                    if (is_hand_suppress_vk_for_profile(heldVk, m_genericProfile)) { anyHeld = true; break; }
                }
                if (!anyHeld) {
                    m_kbMouseSuppressUntilMs = 0ULL;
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
                    // Host mic mute toggle callback; Left A pulse only in VRChat profile.
                    if (!m_genericProfile) {
                        m_leftAPulseUntilMs = baseMs + 150ULL;
                    }
                    if (outMicMuteToggled) *outMicMuteToggled = true;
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
            if (is_hand_suppress_vk_for_profile(vk, m_genericProfile) && nowMs > 0ULL) {
                m_kbMouseSuppressUntilMs = nowMs + kKbMouseSuppressCooldownMs;
            }
        }
        recompute_outputs();
        return true;
    }

    // Merges WASD axes/buttons into the controller state array.
    // Under dance lock, zeroes ALL buttons/axes/triggers/grips while preserving poses and 26-joint bones.
    void apply_to_controllers(VrControllerState ctrls[2], bool danceLock, uint64_t nowMs = 0ULL) const noexcept {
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
            m_appliedLeftButtons = 0u;
            m_appliedRightButtons = 0u;
            m_appliedLeftTrig = false;
            return;
        }
        if (!m_vrFocused) {
            return;
        }
        if (is_kb_mouse_hand_suppressed(nowMs)) {
            for (int i = 0; i < 2; ++i) {
                ctrls[i].valid = 0u;
                ctrls[i].handConfidence = 0.0f;
                ctrls[i].bonesValid &= ~kVrBoneFlagFingerAngles;
                ctrls[i].triggerVal = 0.0f;
                ctrls[i].gripVal = 0.0f;
                ctrls[i].buttonsMask =
                    (ctrls[i].buttonsMask & (kVrBtnA | kVrBtnB | kVrBtnThumbstickClick | kVrBtnSystem | kVrBtnMenu)) |
                    kVrBtnTouchValid | kVrBtnThumbTouch;
            }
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
    }

private:
    static constexpr uint64_t kKbMouseSuppressCooldownMs = 120ULL;

    static bool is_hand_suppress_vk_for_profile(uint16_t vk, bool generic) noexcept {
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
            return true;
        case 'C': case 'Z':
            return !generic;
        default:
            return false;
        }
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
        if (sprinting)                    lb |= kVrBtnThumbstickClick; // Shift = sprint (for titles binding L3)
        if (!m_genericProfile && held('R')) lb |= kVrBtnB;             // R held = keep Left B held past 650ms pulse
        if (held(0x20))                   rb |= kVrBtnA;               // Space = jump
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
    mutable uint64_t m_kbMouseSuppressUntilMs = 0ULL;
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
    mutable bool m_appliedLeftTrig = false;
    mutable uint32_t m_appliedLeftButtons = 0u;
    mutable uint32_t m_appliedRightButtons = 0u;
};

} // namespace desk2xr
