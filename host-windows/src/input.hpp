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
#include <windows.h>
#include <dwmapi.h>
#include "sys_bridge_win.hpp"
#include "cursor_vis_win.hpp"
#include "blackout_cursor_win.hpp"
#include "input_crypto_win.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

inline bool is_jis_toggle_tap_vk(uint32_t vk) {
    switch (vk) {
        case 0x15: // VK_KANA / VK_HANGUL
        case 0x16: // VK_IME_ON
        case 0x19: // VK_KANJI
        case 0x1A: // VK_IME_OFF
        case 0xF0: // VK_DBE_ALPHANUMERIC (Eisu)
        case 0xF1: // VK_DBE_KATAKANA
        case 0xF2: // VK_DBE_HIRAGANA
        case 0xF3: // VK_OEM_AUTO / VK_DBE_SBCSCHAR (Hankaku/Zenkaku)
        case 0xF4: // VK_OEM_ENLW / VK_DBE_DBCSCHAR (Hankaku/Zenkaku)
        case 0xF5: // VK_DBE_ROMAN
        case 0xF6: // VK_DBE_NOROMAN
            return true;
        default:
            return false;
    }
}

inline bool is_jis_106_keyboard_driver() {
    return GetKeyboardType(0) == 7 && GetKeyboardType(1) >= 1;
}

inline bool is_jis_nls_nonbreak_key(uint32_t vk, uint32_t scanCode, bool isJis106Driver) {
    if (is_jis_toggle_tap_vk(vk)) return true;
    if (isJis106Driver && (scanCode == 0x29u || scanCode == 0x3Au || scanCode == 0x70u)) {
        return true;
    }
    return false;
}

// In KEYEVENTF_SCANCODE mode, PS/2 Set 1 Left Shift (0x2A) and Right Shift (0x36)
// are non-extended; E0 2A / E0 36 are PS/2 Fake Shifts that win32k maps to VK_NONE.
inline bool normalize_ps2_scancode_extended(uint16_t vk, uint16_t rawScanCode, bool isExtended) {
    if (rawScanCode == 0x2Au || rawScanCode == 0x36u ||
        vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_SHIFT) {
        return false;
    }
    return isExtended;
}

// In non-KEYEVENTF_SCANCODE (wVk) mode, Windows kbd tables define VK_RSHIFT,
// VK_LWIN, and VK_RWIN with KBDEXT.
inline bool normalize_vk_mode_extended(uint16_t vk, bool isExtended) {
    if (vk == VK_RSHIFT || vk == VK_LWIN || vk == VK_RWIN) return true;
    if (vk == VK_LSHIFT || vk == VK_SHIFT) return false;
    return isExtended;
}

constexpr uint16_t KDI_CMD_REQUEST_IDR  = 1;
constexpr uint16_t KDI_CMD_MOUSE_MOVE   = 2;
constexpr uint16_t KDI_CMD_MOUSE_DOWN   = 3;
constexpr uint16_t KDI_CMD_MOUSE_UP     = 4;
constexpr uint16_t KDI_CMD_MOUSE_WHEEL  = 5;
constexpr uint16_t KDI_CMD_WINDOW_FOCUS = 6;
constexpr uint16_t KDI_CMD_KEY_EVENT    = 7;
constexpr uint16_t KDI_CMD_UNICODE_CHAR = 8;
constexpr uint16_t KDI_CMD_MOUSE_HWHEEL = 9;
constexpr uint16_t KDI_CMD_TOUCH_DOWN   = 10;
constexpr uint16_t KDI_CMD_TOUCH_MOVE   = 11;
constexpr uint16_t KDI_CMD_TOUCH_UP     = 12;
constexpr uint16_t KDI_CMD_TOUCH_CANCEL = 13;
constexpr uint16_t KDI_CMD_MOUSE_REL    = 14;
constexpr uint16_t KDI_TOUCH_FLAG_FLUSH = 0x0100u;

constexpr uint16_t KDI_REL_MOUSE_BTN_MASK     = 0x001Fu;
constexpr uint16_t KDI_REL_MOUSE_HAS_BTN_MASK = 0x0020u;
constexpr uint16_t KDI_REL_MOUSE_HWHEEL_FLAG  = 0x0040u;

class HeldKeysTracker {
public:
    struct Entry {
        uint32_t id;
        uint16_t vk;
        uint16_t scanCode;
        bool extended;
        bool useScanCode;
        bool autoReleaseOnNextKey;
        bool sentViaSys;
    };

    static uint32_t make_id(uint16_t vk, bool isExtended, uint16_t scanCode, bool useScanCode) {
        return useScanCode
            ? (0x10000u | (static_cast<uint32_t>(scanCode) & 0xFFu) | (isExtended ? 0x100u : 0u))
            : static_cast<uint32_t>(vk);
    }

    static INPUT make_keyup_input(const Entry& e) {
        INPUT inp{};
        inp.type = INPUT_KEYBOARD;
        if (e.useScanCode && e.scanCode > 0) {
            inp.ki.wVk = 0;
            inp.ki.wScan = e.scanCode;
            inp.ki.dwFlags = KEYEVENTF_SCANCODE | KEYEVENTF_KEYUP | (e.extended ? KEYEVENTF_EXTENDEDKEY : 0);
        } else {
            inp.ki.wVk = e.vk;
            inp.ki.wScan = e.scanCode > 0 ? e.scanCode : static_cast<WORD>(MapVirtualKeyW(e.vk, MAPVK_VK_TO_VSC));
            inp.ki.dwFlags = KEYEVENTF_KEYUP | (e.extended ? KEYEVENTF_EXTENDEDKEY : 0);
        }
        return inp;
    }

    void set_key(
        uint16_t vk,
        bool isDown,
        bool isExtended,
        uint16_t scanCode = 0,
        bool useScanCode = false,
        bool autoReleaseOnNextKey = false,
        bool sentViaSys = false
    ) {
        uint32_t id = make_id(vk, isExtended, scanCode, useScanCode);
        std::lock_guard<std::mutex> lk(m_mtx);
        auto it = std::find_if(m_held.begin(), m_held.end(), [id](const Entry& e) { return e.id == id; });
        if (isDown) {
            if (it == m_held.end()) {
                m_held.push_back({ id, vk, scanCode, isExtended, useScanCode, autoReleaseOnNextKey, sentViaSys });
            } else {
                it->vk = vk;
                it->scanCode = scanCode;
                it->extended = isExtended;
                it->useScanCode = useScanCode;
                it->autoReleaseOnNextKey = autoReleaseOnNextKey;
                it->sentViaSys = sentViaSys;
            }
        } else if (it != m_held.end()) {
            m_held.erase(it);
        }
    }

    bool is_held_id(uint32_t id) {
        std::lock_guard<std::mutex> lk(m_mtx);
        return std::any_of(m_held.begin(), m_held.end(), [id](const Entry& e) { return e.id == id; });
    }

    bool is_win_held() {
        std::lock_guard<std::mutex> lk(m_mtx);
        return std::any_of(m_held.begin(), m_held.end(), [](const Entry& e) {
            return e.vk == VK_LWIN || e.vk == VK_RWIN ||
                   (e.useScanCode && e.extended && (e.scanCode == 0x5Bu || e.scanCode == 0x5Cu));
        });
    }

    bool is_ctrl_held() {
        std::lock_guard<std::mutex> lk(m_mtx);
        return std::any_of(m_held.begin(), m_held.end(), [](const Entry& e) {
            return e.vk == VK_CONTROL || e.vk == VK_LCONTROL || e.vk == VK_RCONTROL ||
                   (e.useScanCode && e.scanCode == 0x1Du);
        });
    }

    bool is_alt_held() {
        std::lock_guard<std::mutex> lk(m_mtx);
        return std::any_of(m_held.begin(), m_held.end(), [](const Entry& e) {
            return e.vk == VK_MENU || e.vk == VK_LMENU || e.vk == VK_RMENU ||
                   (e.useScanCode && e.scanCode == 0x38u);
        });
    }

    bool is_shift_held() {
        std::lock_guard<std::mutex> lk(m_mtx);
        return std::any_of(m_held.begin(), m_held.end(), [](const Entry& e) {
            return e.vk == VK_SHIFT || e.vk == VK_LSHIFT || e.vk == VK_RSHIFT ||
                   (e.useScanCode && (e.scanCode == 0x2Au || e.scanCode == 0x36u));
        });
    }

    bool pop_key_id(uint32_t id, bool& outSentViaSys) {
        std::lock_guard<std::mutex> lk(m_mtx);
        auto it = std::find_if(m_held.begin(), m_held.end(), [id](const Entry& e) { return e.id == id; });
        if (it == m_held.end()) {
            outSentViaSys = false;
            return false;
        }
        outSentViaSys = it->sentViaSys;
        m_held.erase(it);
        return true;
    }

    std::vector<Entry> take_auto_release_entries() {
        std::vector<Entry> extracted;
        std::lock_guard<std::mutex> lk(m_mtx);
        for (auto it = m_held.begin(); it != m_held.end(); ) {
            if (it->autoReleaseOnNextKey) {
                extracted.push_back(*it);
                it = m_held.erase(it);
            } else {
                ++it;
            }
        }
        return extracted;
    }

    size_t held_count() {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_held.size();
    }

    void release_all() {
        std::vector<Entry> toRelease;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            toRelease.swap(m_held);
        }
        bool useSys = SysBridgeClient::instance().is_secure_desktop_active() ||
                      is_hwnd_elevated_cached(GetForegroundWindow());
        for (const auto& e : toRelease) {
            INPUT inp = make_keyup_input(e);
            if (!(e.sentViaSys || useSys) || !SysBridgeClient::instance().send_inputs(&inp, 1)) {
                SendInput(1, &inp, sizeof(INPUT));
            }
        }
    }

private:
    std::mutex m_mtx;
    std::vector<Entry> m_held;
};

inline void send_inputs_smart(const INPUT* inps, UINT count, bool forceSys = false, bool* outUsedSys = nullptr) {
    if (outUsedSys) *outUsedSys = false;
    if (!inps || count == 0) return;
    if (forceSys ||
        SysBridgeClient::instance().is_secure_desktop_active() ||
        is_hwnd_elevated_cached(GetForegroundWindow())) {
        if (SysBridgeClient::instance().send_inputs(inps, count)) {
            if (outUsedSys) *outUsedSys = true;
            return;
        }
    }
    SendInput(count, const_cast<LPINPUT>(inps), sizeof(INPUT));
}

class DeckModifierController {
public:
    using KeyEmitter = std::function<void(uint16_t vk, bool isDown)>;

    explicit DeckModifierController(KeyEmitter customEmitter = nullptr)
        : m_emitter(std::move(customEmitter)) {
        auto now = std::chrono::steady_clock::now();
        m_lastHeartbeatAt = now;
        m_lastAltTabAt = now;
    }

    ~DeckModifierController() { release_all(); }

    DeckModifierController(const DeckModifierController&) = delete;
    DeckModifierController& operator=(const DeckModifierController&) = delete;

    void apply_state(uint8_t latched, uint8_t locked, std::chrono::steady_clock::time_point now) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_lastHeartbeatAt = now;
        latched &= 0x0Fu;
        locked &= latched;
        sync_target_mods_locked(latched, m_altTabHeld);
        m_lockedMask = locked;
    }

    void execute_action(uint8_t actionId, uint8_t latched, uint8_t locked, std::chrono::steady_clock::time_point now) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_lastHeartbeatAt = now;
        latched &= 0x0Fu;
        locked &= latched;
        sync_target_mods_locked(latched, m_altTabHeld);
        m_lockedMask = locked;

        if (actionId == D2X_ACT_ALT_TAB_STEP) {
            if (!m_altTabHeld) {
                sync_target_mods_locked(m_heldMask, true);
            }
            m_lastAltTabAt = now;
            tap_vk_locked(VK_TAB);
            return;
        }
        if (actionId == D2X_ACT_ALT_TAB_DONE) {
            if (m_altTabHeld) {
                sync_target_mods_locked(m_heldMask, false);
            }
            return;
        }
        if (m_altTabHeld && (actionId == D2X_ACT_ENTER || actionId == D2X_ACT_ESC)) {
            tap_vk_locked(actionId == D2X_ACT_ENTER ? VK_RETURN : VK_ESCAPE);
            sync_target_mods_locked(m_heldMask, false);
            return;
        }

        if (actionId == D2X_ACT_LOCK_PC) {
            sync_target_mods_locked(0, false);
            m_heldMask = 0;
            m_lockedMask = 0;
            lock_local_workstation("quick_deck_lock_action");
            return;
        }

        uint8_t chordMods = 0;
        uint16_t primVk = 0;
        switch (actionId) {
            case D2X_ACT_ESC:        primVk = VK_ESCAPE; break;
            case D2X_ACT_TAB:        primVk = VK_TAB; break;
            case D2X_ACT_ENTER:      primVk = VK_RETURN; break;
            case D2X_ACT_BACKSPACE:  primVk = VK_BACK; break;
            case D2X_ACT_COPY:       chordMods = D2X_MOD_CTRL; primVk = 'C'; break;
            case D2X_ACT_PASTE:      chordMods = D2X_MOD_CTRL; primVk = 'V'; break;
            case D2X_ACT_CUT:        chordMods = D2X_MOD_CTRL; primVk = 'X'; break;
            case D2X_ACT_UNDO:       chordMods = D2X_MOD_CTRL; primVk = 'Z'; break;
            case D2X_ACT_REDO:       chordMods = D2X_MOD_CTRL; primVk = 'Y'; break;
            case D2X_ACT_SELECT_ALL: chordMods = D2X_MOD_CTRL; primVk = 'A'; break;
            case D2X_ACT_SNIP:         chordMods = static_cast<uint8_t>(D2X_MOD_WIN | D2X_MOD_SHIFT); primVk = 'S'; break;
            case D2X_ACT_TASK_VIEW:    chordMods = D2X_MOD_WIN; primVk = VK_TAB; break;
            case D2X_ACT_VOICE_TYPING: chordMods = D2X_MOD_WIN; primVk = 'H'; break;
            default: return;
        }

        uint8_t savedHeld = m_heldMask;
        bool savedAltTab = m_altTabHeld;
        if (chordMods != 0) {
            sync_target_mods_locked(static_cast<uint8_t>(savedHeld | chordMods), savedAltTab);
        }
        tap_vk_locked(primVk);
        if (chordMods != 0) {
            sync_target_mods_locked(savedHeld, savedAltTab);
        }
        consume_oneshot_locked();
    }

    void on_user_input_completed() {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_altTabHeld) {
            sync_target_mods_locked(m_heldMask, false);
        }
        consume_oneshot_locked();
    }

    void tick_watchdog(std::chrono::steady_clock::time_point now) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_altTabHeld && (now - m_lastAltTabAt) > std::chrono::milliseconds(2400)) {
            sync_target_mods_locked(m_heldMask, false);
        }
        if ((m_heldMask != 0 || m_altTabHeld) && (now - m_lastHeartbeatAt) > std::chrono::milliseconds(2500)) {
            m_lockedMask = 0;
            sync_target_mods_locked(0, false);
        }
    }

    void release_all() {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_lockedMask = 0;
        sync_target_mods_locked(0, false);
    }

    uint8_t held_mask() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_heldMask;
    }

    bool is_alt_tab_held() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_altTabHeld;
    }

private:
    static bool bit_physically_down(uint8_t mask, bool altTab, uint8_t bit) {
        if (bit == D2X_MOD_ALT && altTab) return true;
        return (mask & bit) != 0;
    }

    void emit_vk_locked(uint16_t vk, bool isDown) {
        if (m_emitter) {
            m_emitter(vk, isDown);
            return;
        }
        INPUT inp{};
        inp.type = INPUT_KEYBOARD;
        inp.ki.wVk = vk;
        inp.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
        const bool isExtVk = (vk == VK_RMENU || vk == VK_RCONTROL || vk == VK_LWIN || vk == VK_RWIN);
        inp.ki.dwFlags = (isDown ? 0 : KEYEVENTF_KEYUP) | (isExtVk ? KEYEVENTF_EXTENDEDKEY : 0);
        send_inputs_smart(&inp, 1);
    }

    void tap_vk_locked(uint16_t vk) {
        emit_vk_locked(vk, true);
        emit_vk_locked(vk, false);
    }

    void sync_target_mods_locked(uint8_t nextHeld, bool nextAltTab) {
        struct ModMap { uint8_t bit; uint16_t vk; };
        static constexpr ModMap kMods[4] = {
            { D2X_MOD_CTRL,  VK_LCONTROL },
            { D2X_MOD_SHIFT, VK_LSHIFT },
            { D2X_MOD_ALT,   VK_LMENU },
            { D2X_MOD_WIN,   VK_LWIN },
        };
        for (const auto& mm : kMods) {
            bool wasDown = bit_physically_down(m_heldMask, m_altTabHeld, mm.bit);
            bool nowDown = bit_physically_down(nextHeld, nextAltTab, mm.bit);
            if (wasDown != nowDown) {
                emit_vk_locked(mm.vk, nowDown);
            }
        }
        m_heldMask = nextHeld;
        m_altTabHeld = nextAltTab;
    }

    void consume_oneshot_locked() {
        uint8_t next = static_cast<uint8_t>(m_heldMask & m_lockedMask);
        if (next != m_heldMask) {
            sync_target_mods_locked(next, m_altTabHeld);
        }
    }

    mutable std::mutex m_mtx;
    KeyEmitter m_emitter;
    uint8_t m_heldMask = 0;
    uint8_t m_lockedMask = 0;
    bool m_altTabHeld = false;
    std::chrono::steady_clock::time_point m_lastHeartbeatAt{};
    std::chrono::steady_clock::time_point m_lastAltTabAt{};
};

inline void flush_auto_release_entries(HeldKeysTracker& tracker) {
    auto stale = tracker.take_auto_release_entries();
    for (const auto& e : stale) {
        INPUT upInp = HeldKeysTracker::make_keyup_input(e);
        send_inputs_smart(&upInp, 1, e.sentViaSys);
    }
}

inline void inject_key_event(uint16_t vk, bool isDown, bool isExtended, HeldKeysTracker& tracker, uint16_t rawScanCode = 0) {
    if ((vk == 0 || vk > 255) && (rawScanCode == 0 || rawScanCode > 0xFF)) return;

    // Hardware ScanCode-first injection: lets the target OS keyboard layout driver
    // (JIS, US, Korean, European ISO/Dead-Keys/AltGr, etc.) process the physical key natively.
    // Exclude VK_PAUSE (0x13) and VK_NUMLOCK (0x90) which share PS/2 Set 1 scanCode 0x45.
    // Also route Win (VK_LWIN/VK_RWIN) and Win-chorded keys through VK mode so Windows shell
    // RegisterHotKey shortcuts (e.g. Win+H Voice Typing) fire reliably.
    bool winChordActive = (vk == VK_LWIN || vk == VK_RWIN || tracker.is_win_held() ||
                           (((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) != 0));
    bool useHardwareScan = (rawScanCode > 0 && rawScanCode <= 0xFF &&
                            vk != VK_PAUSE && vk != VK_NUMLOCK &&
                            !(winChordActive && vk >= 1 && vk <= 254));
    if (useHardwareScan && !isDown && vk >= 1 && vk <= 254) {
        bool hwExtCheck = normalize_ps2_scancode_extended(vk, rawScanCode, isExtended);
        uint32_t scanIdCheck = HeldKeysTracker::make_id(vk, hwExtCheck, rawScanCode, true);
        if (!tracker.is_held_id(scanIdCheck)) {
            bool vkExtCheck = normalize_vk_mode_extended(vk, isExtended);
            HWND fgCheck = GetForegroundWindow();
            DWORD fgTidCheck = fgCheck ? GetWindowThreadProcessId(fgCheck, nullptr) : 0;
            HKL fgHklCheck = GetKeyboardLayout(fgTidCheck);
            WORD vkScanCheck = static_cast<WORD>(
                fgHklCheck ? MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, fgHklCheck)
                           : MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)
            );
            if (tracker.is_held_id(HeldKeysTracker::make_id(vk, vkExtCheck, vkScanCheck, false))) {
                useHardwareScan = false;
            }
        }
    }
    bool isJisToggle = is_jis_toggle_tap_vk(vk);
    if (useHardwareScan) {
        bool hwExtended = normalize_ps2_scancode_extended(vk, rawScanCode, isExtended);
        uint32_t keyId = HeldKeysTracker::make_id(vk, hwExtended, rawScanCode, true);
        if (isDown) {
            flush_auto_release_entries(tracker);
            bool prevSys = false;
            if (isJisToggle && tracker.pop_key_id(keyId, prevSys)) {
                INPUT preUp{};
                preUp.type = INPUT_KEYBOARD;
                preUp.ki.wVk = 0;
                preUp.ki.wScan = static_cast<WORD>(rawScanCode);
                preUp.ki.dwFlags = KEYEVENTF_SCANCODE | KEYEVENTF_KEYUP |
                                   (hwExtended ? KEYEVENTF_EXTENDEDKEY : 0);
                send_inputs_smart(&preUp, 1, prevSys);
            }
            INPUT inp{};
            inp.type = INPUT_KEYBOARD;
            inp.ki.wVk = 0;
            inp.ki.wScan = static_cast<WORD>(rawScanCode);
            inp.ki.dwFlags = KEYEVENTF_SCANCODE | (hwExtended ? KEYEVENTF_EXTENDEDKEY : 0);
            bool usedSys = false;
            send_inputs_smart(&inp, 1, false, &usedSys);
            tracker.set_key(vk, true, hwExtended, rawScanCode, true, isJisToggle, usedSys);
        } else {
            bool prevSys = false;
            bool wasHeld = tracker.pop_key_id(keyId, prevSys);
            if (isJisToggle && !wasHeld) {
                return;
            }
            INPUT inp{};
            inp.type = INPUT_KEYBOARD;
            inp.ki.wVk = 0;
            inp.ki.wScan = static_cast<WORD>(rawScanCode);
            inp.ki.dwFlags = KEYEVENTF_SCANCODE | KEYEVENTF_KEYUP |
                               (hwExtended ? KEYEVENTF_EXTENDEDKEY : 0);
            send_inputs_smart(&inp, 1, prevSys);
        }
        return;
    }

    if (vk == 0 || vk > 255) return;
    bool vkExtended = normalize_vk_mode_extended(vk, isExtended);
    HWND fg = GetForegroundWindow();
    DWORD fgTid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    HKL fgHkl = GetKeyboardLayout(fgTid);
    WORD scan = static_cast<WORD>(
        fgHkl ? MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, fgHkl)
              : MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)
    );

    uint32_t keyId = HeldKeysTracker::make_id(vk, vkExtended, scan, false);
    if (isDown) {
        flush_auto_release_entries(tracker);
        bool prevSys = false;
        if (isJisToggle && tracker.pop_key_id(keyId, prevSys)) {
            INPUT preUp{};
            preUp.type = INPUT_KEYBOARD;
            preUp.ki.wVk = vk;
            preUp.ki.wScan = scan;
            preUp.ki.dwFlags = KEYEVENTF_KEYUP | (vkExtended ? KEYEVENTF_EXTENDEDKEY : 0);
            send_inputs_smart(&preUp, 1, prevSys);
        }
        INPUT inp{};
        inp.type = INPUT_KEYBOARD;
        inp.ki.wVk = vk;
        inp.ki.wScan = scan;
        inp.ki.dwFlags = (vkExtended ? KEYEVENTF_EXTENDEDKEY : 0);
        bool usedSys = false;
        send_inputs_smart(&inp, 1, false, &usedSys);
        tracker.set_key(vk, true, vkExtended, scan, false, isJisToggle, usedSys);
    } else {
        bool prevSys = false;
        bool wasHeld = tracker.pop_key_id(keyId, prevSys);
        if (isJisToggle && !wasHeld) {
            return;
        }
        INPUT inp{};
        inp.type = INPUT_KEYBOARD;
        inp.ki.wVk = vk;
        inp.ki.wScan = scan;
        inp.ki.dwFlags = KEYEVENTF_KEYUP | (vkExtended ? KEYEVENTF_EXTENDEDKEY : 0);
        send_inputs_smart(&inp, 1, prevSys);
    }
}

inline bool test_jis_shift_and_toggle_guard_self_test() {
    // 1. Right/Left Shift PS/2 Set 1 must NEVER carry E0 in hardware scancode mode
    if (normalize_ps2_scancode_extended(VK_RSHIFT, 0x36, true)) return false;
    if (normalize_ps2_scancode_extended(VK_LSHIFT, 0x2A, true)) return false;
    if (normalize_ps2_scancode_extended(VK_RSHIFT, 0x00, true)) return false;
    if (!normalize_ps2_scancode_extended(VK_RCONTROL, 0x1D, true)) return false;
    if (!normalize_ps2_scancode_extended(VK_RIGHT, 0x4D, true)) return false;

    // 2. Non-scancode VK mode must set KBDEXT for VK_RSHIFT and clear it for VK_LSHIFT
    if (!normalize_vk_mode_extended(VK_RSHIFT, false)) return false;
    if (normalize_vk_mode_extended(VK_LSHIFT, true)) return false;

    // 3. JIS NLS non-break keys: scanCodes 0x29, 0x3A, 0x70 trigger only on JIS 106/109
    if (!is_jis_nls_nonbreak_key(VK_CAPITAL, 0x3A, true)) return false;
    if (is_jis_nls_nonbreak_key(VK_CAPITAL, 0x3A, false)) return false; // US CapsLock stays holdable
    if (!is_jis_nls_nonbreak_key(0xF0, 0x3A, false)) return false;
    if (!is_jis_nls_nonbreak_key(0xF2, 0x70, true)) return false;
    if (!is_jis_nls_nonbreak_key(0xF3, 0x29, true)) return false;
    if (is_jis_nls_nonbreak_key(0x41, 0x1E, true)) return false;

    // 4. HeldKeysTracker auto-release extraction & sentViaSys tracking without SendInput
    HeldKeysTracker trk;
    trk.set_key(VK_LSHIFT, true, false, 0x2A, true, false, true);
    trk.set_key(0xF0, true, false, 0x3A, true, true, false);
    if (trk.held_count() != 2) return false;
    uint32_t f0Id = HeldKeysTracker::make_id(0xF0, false, 0x3A, true);
    if (!trk.is_held_id(f0Id)) return false;
    auto stale = trk.take_auto_release_entries();
    if (stale.size() != 1 || stale[0].scanCode != 0x3A || stale[0].sentViaSys) return false;
    if (trk.held_count() != 1 || trk.is_held_id(f0Id)) return false;
    bool shiftSys = false;
    uint32_t shiftId = HeldKeysTracker::make_id(VK_LSHIFT, false, 0x2A, true);
    if (!trk.pop_key_id(shiftId, shiftSys) || !shiftSys || trk.held_count() != 0) return false;

    // 5. Win (VK_LWIN / VK_RWIN) extended-key normalization, is_win_held, and D2X_ACT_VOICE_TYPING chord
    if (!normalize_vk_mode_extended(VK_LWIN, false) || !normalize_vk_mode_extended(VK_RWIN, false)) return false;
    trk.set_key(VK_LWIN, true, true, 0x5B, false, false, false);
    if (!trk.is_win_held()) return false;
    bool dummySys = false;
    trk.pop_key_id(HeldKeysTracker::make_id(VK_LWIN, true, 0x5B, false), dummySys);
    if (trk.is_win_held()) return false;
    trk.set_key(0, true, true, 0x5B, true, false, false);
    if (!trk.is_win_held()) return false;
    trk.pop_key_id(HeldKeysTracker::make_id(0, true, 0x5B, true), dummySys);
    if (trk.is_win_held()) return false;

    std::vector<std::pair<uint16_t, bool>> emitted;
    DeckModifierController deck([&](uint16_t vk, bool down) {
        emitted.emplace_back(vk, down);
    });
    deck.execute_action(D2X_ACT_VOICE_TYPING, 0, 0, std::chrono::steady_clock::now());
    if (emitted.size() != 4 ||
        emitted[0] != std::make_pair<uint16_t, bool>(VK_LWIN, true) ||
        emitted[1] != std::make_pair<uint16_t, bool>('H', true) ||
        emitted[2] != std::make_pair<uint16_t, bool>('H', false) ||
        emitted[3] != std::make_pair<uint16_t, bool>(VK_LWIN, false) ||
        deck.held_mask() != 0) {
        return false;
    }
    return true;
}

inline void inject_unicode_unit(uint16_t utf16Unit) {
    if (utf16Unit == 0) return;
    if (SysBridgeClient::instance().is_secure_desktop_active() &&
        utf16Unit >= 0x20 && utf16Unit <= 0x7E) {
        SHORT vks = VkKeyScanW(static_cast<WCHAR>(utf16Unit));
        if (vks != -1 && ((vks >> 8) & 0x06) == 0) {
            UINT vk = static_cast<UINT>(vks & 0xFF);
            WORD scan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
            if (scan != 0) {
                bool needShift = ((vks >> 8) & 0x01) != 0;
                WORD shiftScan = needShift ? static_cast<WORD>(MapVirtualKeyW(VK_LSHIFT, MAPVK_VK_TO_VSC)) : 0;
                INPUT inps[4]{};
                UINT n = 0;
                if (needShift && shiftScan != 0) {
                    inps[n].type = INPUT_KEYBOARD;
                    inps[n].ki.wScan = shiftScan;
                    inps[n].ki.dwFlags = KEYEVENTF_SCANCODE;
                    ++n;
                }
                inps[n].type = INPUT_KEYBOARD;
                inps[n].ki.wScan = scan;
                inps[n].ki.dwFlags = KEYEVENTF_SCANCODE;
                ++n;

                inps[n].type = INPUT_KEYBOARD;
                inps[n].ki.wScan = scan;
                inps[n].ki.dwFlags = KEYEVENTF_SCANCODE | KEYEVENTF_KEYUP;
                ++n;

                if (needShift && shiftScan != 0) {
                    inps[n].type = INPUT_KEYBOARD;
                    inps[n].ki.wScan = shiftScan;
                    inps[n].ki.dwFlags = KEYEVENTF_SCANCODE | KEYEVENTF_KEYUP;
                    ++n;
                }
                send_inputs_smart(inps, n);
                return;
            }
        }
    }
    INPUT inps[2]{};
    inps[0].type = INPUT_KEYBOARD;
    inps[0].ki.wScan = utf16Unit;
    inps[0].ki.dwFlags = KEYEVENTF_UNICODE;

    inps[1].type = INPUT_KEYBOARD;
    inps[1].ki.wScan = utf16Unit;
    inps[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
    send_inputs_smart(inps, 2);
}

} // namespace desk2xr

#include "clipboard_win.hpp"

namespace desk2xr {

inline bool compute_mouse_desktop_pixel(
    float normX,
    float normY,
    const RECT& targetRect,
    bool allowOutOfRect,
    int& outPx,
    int& outPy
) {
    if (!std::isfinite(normX) || !std::isfinite(normY)) return false;
    float cx = allowOutOfRect ? std::clamp(normX, -8.0f, 9.0f) : std::clamp(normX, 0.0f, 1.0f);
    float cy = allowOutOfRect ? std::clamp(normY, -8.0f, 9.0f) : std::clamp(normY, 0.0f, 1.0f);
    int rw = std::max<int>(1, targetRect.right - targetRect.left);
    int rh = std::max<int>(1, targetRect.bottom - targetRect.top);
    outPx = targetRect.left + static_cast<int>(std::lround(static_cast<double>(cx) * static_cast<double>(rw - 1)));
    outPy = targetRect.top + static_cast<int>(std::lround(static_cast<double>(cy) * static_cast<double>(rh - 1)));
    return true;
}

inline bool test_cross_monitor_mouse_projection() {
    RECT r1{ 0, 0, 2560, 1600 };
    int px = 0, py = 0;
    if (!compute_mouse_desktop_pixel(1.5f, -0.5f, r1, false, px, py)) return false;
    if (px != 2559 || py != 0) return false;
    if (!compute_mouse_desktop_pixel(1.5f, 0.5f, r1, true, px, py)) return false;
    if (px < 3838 || px > 3840 || py < 799 || py > 801) return false;
    if (!compute_mouse_desktop_pixel(-0.5f, 0.25f, r1, true, px, py)) return false;
    if (px > -1279 || px < -1281) return false;
    if (compute_mouse_desktop_pixel(std::numeric_limits<float>::quiet_NaN(), 0.5f, r1, true, px, py)) return false;
    return true;
}

inline std::atomic<bool> g_unprivileged_uhid_hook_active{ false };

inline void inject_mouse_for_rect(
    uint16_t cmd,
    int16_t btnOrDelta,
    float normX,
    float normY,
    const RECT& targetRect,
    bool allowOutOfRect = false
) {
    int px = 0, py = 0;
    if (!compute_mouse_desktop_pixel(normX, normY, targetRect, allowOutOfRect, px, py)) return;

    if (allowOutOfRect && (normX < 0.0f || normX > 1.0f || normY < 0.0f || normY > 1.0f)) {
        HMONITOR hmNear = MonitorFromPoint(POINT{ px, py }, MONITOR_DEFAULTTONEAREST);
        if (hmNear) {
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(hmNear, &mi) &&
                mi.rcMonitor.right > mi.rcMonitor.left &&
                mi.rcMonitor.bottom > mi.rcMonitor.top) {
                px = std::clamp<int>(px, mi.rcMonitor.left, mi.rcMonitor.right - 1);
                py = std::clamp<int>(py, mi.rcMonitor.top, mi.rcMonitor.bottom - 1);
            }
        }
    }

    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vw = std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN));
    int vh = std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));

    LONG absX = static_cast<LONG>(((static_cast<double>(px - vx) + 0.5) * 65535.0) / static_cast<double>(vw));
    LONG absY = static_cast<LONG>(((static_cast<double>(py - vy) + 0.5) * 65535.0) / static_cast<double>(vh));
    absX = std::clamp<LONG>(absX, 0, 65535);
    absY = std::clamp<LONG>(absY, 0, 65535);

    INPUT inp{};
    inp.type = INPUT_MOUSE;
    inp.mi.dx = absX;
    inp.mi.dy = absY;
    inp.mi.dwFlags = MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK | MOUSEEVENTF_MOVE;

    if (cmd == KDI_CMD_MOUSE_DOWN) {
        if (btnOrDelta == 2) inp.mi.dwFlags |= MOUSEEVENTF_RIGHTDOWN;
        else if (btnOrDelta == 3) inp.mi.dwFlags |= MOUSEEVENTF_MIDDLEDOWN;
        else inp.mi.dwFlags |= MOUSEEVENTF_LEFTDOWN;
    } else if (cmd == KDI_CMD_MOUSE_UP) {
        if (btnOrDelta == 2) inp.mi.dwFlags |= MOUSEEVENTF_RIGHTUP;
        else if (btnOrDelta == 3) inp.mi.dwFlags |= MOUSEEVENTF_MIDDLEUP;
        else inp.mi.dwFlags |= MOUSEEVENTF_LEFTUP;
    } else if (cmd == KDI_CMD_MOUSE_WHEEL) {
        inp.mi.dwFlags |= MOUSEEVENTF_WHEEL;
        inp.mi.mouseData = static_cast<DWORD>(static_cast<int32_t>(btnOrDelta));
    } else if (cmd == KDI_CMD_MOUSE_HWHEEL) {
        inp.mi.dwFlags |= MOUSEEVENTF_HWHEEL;
        inp.mi.mouseData = static_cast<DWORD>(static_cast<int32_t>(btnOrDelta));
    }

    if (SysBridgeClient::instance().is_point_or_fg_elevated(px, py)) {
        if (SysBridgeClient::instance().send_inputs(&inp, 1)) return;
        // Layer-3 failsafe: if SysBridge is unavailable while KVM runs with an unprivileged
        // local hook, do not warp the OS cursor onto a UIPI-protected window on bare hover
        // because WH_MOUSE_LL would immediately be bypassed and trap the user's mouse.
        if (cmd == KDI_CMD_MOUSE_MOVE && g_unprivileged_uhid_hook_active.load(std::memory_order_relaxed)) {
            return;
        }
    }
    SendInput(1, &inp, sizeof(INPUT));
}

inline void inject_mouse_button_up_in_place(int16_t btnOrDelta) {
    INPUT inp{};
    inp.type = INPUT_MOUSE;
    if (btnOrDelta == 2) inp.mi.dwFlags = MOUSEEVENTF_RIGHTUP;
    else if (btnOrDelta == 3) inp.mi.dwFlags = MOUSEEVENTF_MIDDLEUP;
    else inp.mi.dwFlags = MOUSEEVENTF_LEFTUP;

    if (SysBridgeClient::instance().is_fg_or_secure_elevated()) {
        if (SysBridgeClient::instance().send_inputs(&inp, 1)) return;
    }
    SendInput(1, &inp, sizeof(INPUT));
}

inline bool evaluate_stream_cursor_locked(
    bool streamFocused,
    bool showingSecureDesktop,
    bool touchSuppressing,
    bool gotCursorInfo,
    DWORD cursorFlags,
    bool hasCursorHandle,
    bool foregroundMatchesTarget,
    bool winKeyHeld
) {
    if (!streamFocused || showingSecureDesktop || touchSuppressing ||
        !gotCursorInfo || !foregroundMatchesTarget || winKeyHeld) {
        return false;
    }
    if ((cursorFlags & CURSOR_SUPPRESSED) != 0) {
        return false;
    }
    return ((cursorFlags & CURSOR_SHOWING) == 0) || !hasCursorHandle;
}

inline bool is_foreground_on_stream_target(bool isWindow, HMONITOR targetHmon, HWND targetHwnd) {
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindow(fg)) return false;
    DWORD fgPid = 0;
    GetWindowThreadProcessId(fg, &fgPid);
    HWND fgRootForSelf = GetAncestor(fg, GA_ROOT);
    if (!fgRootForSelf) fgRootForSelf = fg;
    if (fgPid == 0 || (fgPid == GetCurrentProcessId() && !is_streamable_self_window_hwnd(fgRootForSelf))) return false;
    wchar_t cls[64]{};
    if (GetClassNameW(fg, cls, ARRAYSIZE(cls)) > 0) {
        if (_wcsicmp(cls, L"Shell_TrayWnd") == 0 ||
            _wcsicmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
            _wcsicmp(cls, L"Progman") == 0 ||
            _wcsicmp(cls, L"WorkerW") == 0) {
            return false;
        }
    }
    if (isWindow) {
        if (!targetHwnd || !IsWindow(targetHwnd)) return false;
        HWND fgRoot = GetAncestor(fg, GA_ROOT);
        return (fg == targetHwnd || fgRoot == targetHwnd);
    }
    if (!targetHmon) return false;
    return MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST) == targetHmon;
}

inline int16_t pack_relative_mouse_param(
    uint8_t btnMask,
    bool hasBtnMask,
    int wheelSteps = 0,
    bool isHorizontalWheel = false
) {
    uint16_t low = hasBtnMask
        ? static_cast<uint16_t>(KDI_REL_MOUSE_HAS_BTN_MASK | (btnMask & KDI_REL_MOUSE_BTN_MASK))
        : 0u;
    if (isHorizontalWheel && wheelSteps != 0) {
        low |= KDI_REL_MOUSE_HWHEEL_FLAG;
    }
    int clampedSteps = std::clamp(wheelSteps, -120, 120);
    uint16_t high = static_cast<uint16_t>(static_cast<uint8_t>(static_cast<int8_t>(clampedSteps))) << 8;
    return static_cast<int16_t>(low | high);
}

inline UINT build_relative_mouse_inputs(
    int16_t btnAndWheel,
    float dxF,
    float dyF,
    uint8_t& ioHeldBtnMask,
    INPUT (&outInputs)[8]
) {
    if (!std::isfinite(dxF) || !std::isfinite(dyF)) return 0;
    LONG dx = static_cast<LONG>(std::clamp<long>(std::lround(static_cast<double>(dxF)), -16384L, 16384L));
    LONG dy = static_cast<LONG>(std::clamp<long>(std::lround(static_cast<double>(dyF)), -16384L, 16384L));
    uint16_t raw = static_cast<uint16_t>(btnAndWheel);
    UINT count = 0;

    if (dx != 0 || dy != 0) {
        INPUT& m = outInputs[count++];
        m = {};
        m.type = INPUT_MOUSE;
        m.mi.dx = dx;
        m.mi.dy = dy;
        m.mi.dwFlags = MOUSEEVENTF_MOVE;
    }

    if ((raw & KDI_REL_MOUSE_HAS_BTN_MASK) != 0) {
        uint8_t nextMask = static_cast<uint8_t>(raw & KDI_REL_MOUSE_BTN_MASK);
        uint8_t diff = static_cast<uint8_t>(ioHeldBtnMask ^ nextMask);
        struct BtnSpec {
            uint8_t bit;
            DWORD downFlag;
            DWORD upFlag;
            DWORD mouseData;
        };
        static constexpr BtnSpec kSpecs[5] = {
            { 0x01u, MOUSEEVENTF_LEFTDOWN,   MOUSEEVENTF_LEFTUP,   0 },
            { 0x02u, MOUSEEVENTF_RIGHTDOWN,  MOUSEEVENTF_RIGHTUP,  0 },
            { 0x04u, MOUSEEVENTF_MIDDLEDOWN, MOUSEEVENTF_MIDDLEUP, 0 },
            { 0x08u, MOUSEEVENTF_XDOWN,      MOUSEEVENTF_XUP,      XBUTTON1 },
            { 0x10u, MOUSEEVENTF_XDOWN,      MOUSEEVENTF_XUP,      XBUTTON2 },
        };
        for (const auto& s : kSpecs) {
            if ((diff & s.bit) == 0 || count >= 7) continue;
            bool nowDown = (nextMask & s.bit) != 0;
            INPUT& b = outInputs[count++];
            b = {};
            b.type = INPUT_MOUSE;
            b.mi.dwFlags = nowDown ? s.downFlag : s.upFlag;
            b.mi.mouseData = s.mouseData;
        }
        ioHeldBtnMask = nextMask;
    }

    int8_t wheelSteps = static_cast<int8_t>((raw >> 8) & 0xFFu);
    if (wheelSteps != 0 && count < 8) {
        bool isHWheel = (raw & KDI_REL_MOUSE_HWHEEL_FLAG) != 0;
        INPUT& w = outInputs[count++];
        w = {};
        w.type = INPUT_MOUSE;
        w.mi.dwFlags = isHWheel ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL;
        w.mi.mouseData = static_cast<DWORD>(static_cast<int32_t>(wheelSteps) * WHEEL_DELTA);
    }
    return count;
}

class RelativeMouseTracker {
public:
    void inject(int16_t btnAndWheel, float dxF, float dyF) {
        INPUT inps[8]{};
        UINT count = 0;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            count = build_relative_mouse_inputs(btnAndWheel, dxF, dyF, m_heldMask, inps);
        }
        if (count == 0) return;
        if (SysBridgeClient::instance().is_fg_or_secure_elevated()) {
            if (SysBridgeClient::instance().send_inputs(inps, count)) return;
        }
        SendInput(count, inps, sizeof(INPUT));
    }

    void release_all() {
        INPUT inps[8]{};
        UINT count = 0;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (m_heldMask == 0) return;
            count = build_relative_mouse_inputs(
                pack_relative_mouse_param(0, true), 0.0f, 0.0f, m_heldMask, inps);
        }
        if (count == 0) return;
        if (SysBridgeClient::instance().is_fg_or_secure_elevated()) {
            if (SysBridgeClient::instance().send_inputs(inps, count)) return;
        }
        SendInput(count, inps, sizeof(INPUT));
    }

    uint8_t held_mask() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_heldMask;
    }

private:
    mutable std::mutex m_mtx;
    uint8_t m_heldMask = 0;
};

class TouchInjector {
public:
    static constexpr int MAX_SLOTS = 16;

    TouchInjector() = default;
    ~TouchInjector() {
        std::lock_guard<std::mutex> lk(m_mtx);
        cancel_all_locked();
        if (m_device) {
            DestroySyntheticPointerDevice(m_device);
            m_device = nullptr;
        }
    }

    TouchInjector(const TouchInjector&) = delete;
    TouchInjector& operator=(const TouchInjector&) = delete;

    void set_force_mouse_on_negative_coords(bool enable) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_forceMouseOnNegativeCoords = enable;
    }

    void set_force_mouse_on_non_primary(bool enable) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_forceMouseOnNonPrimary = enable;
    }

    void set_force_no_feedback(bool v) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_forceNoFeedback = v;
    }

    bool verify_device_coverage(uint64_t topologyEpoch, RECT& outVirtualRect, RECT& outDeviceDisplayRect, bool& outCoversVirtual) {
        std::lock_guard<std::mutex> lk(m_mtx);
        bool ok = ensure_device_locked(topologyEpoch);
        outVirtualRect = m_virtualRect;
        outDeviceDisplayRect = m_deviceDisplayRect;
        outCoversVirtual = m_coversVirtual;
        return ok;
    }

    void cancel_all() {
        std::lock_guard<std::mutex> lk(m_mtx);
        cancel_all_locked();
    }

    void cancel_session(uint64_t sessionId) {
        std::lock_guard<std::mutex> lk(m_mtx);
        cancel_session_locked(sessionId);
    }

    void handle_packet(uint64_t sessionId, uint16_t cmd, int16_t rawParam, float normX, float normY,
                       const RECT& targetRect, uint64_t topologyEpoch) {
        std::lock_guard<std::mutex> lk(m_mtx);

        if (cmd == KDI_CMD_TOUCH_CANCEL) {
            if (rawParam < 0) {
                cancel_session_locked(sessionId);
                if (count_active_touch_slots_locked() == 0 && m_device && want_no_feedback_locked() != m_noFeedback) {
                    DestroySyntheticPointerDevice(m_device);
                    m_device = nullptr;
                }
                if (total_active_slots_locked() == 0) {
                    TouchCursorVisibility::instance().on_touch_cancel_all();
                }
                return;
            }
            int clientSlot = static_cast<uint16_t>(rawParam) & 0xFFu;
            int idx = find_slot_locked(sessionId, clientSlot);
            if (idx >= 0) {
                release_slot_locked(idx, true);
            }
            if (count_active_touch_slots_locked() == 0 && m_device && want_no_feedback_locked() != m_noFeedback) {
                DestroySyntheticPointerDevice(m_device);
                m_device = nullptr;
            }
            if (total_active_slots_locked() == 0) {
                TouchCursorVisibility::instance().on_touch_cancel_all();
            }
            return;
        }

        int clientSlot = static_cast<uint16_t>(rawParam) & 0xFFu;
        bool flush = (static_cast<uint16_t>(rawParam) & KDI_TOUCH_FLAG_FLUSH) != 0;

        int px = 0, py = 0;
        map_norm_to_pixel(normX, normY, targetRect, px, py);

        if (cmd == KDI_CMD_TOUCH_DOWN) {
            int existingIdx = find_slot_locked(sessionId, clientSlot);
            if (existingIdx >= 0) {
                release_slot_locked(existingIdx, true);
            }

            ensure_device_locked(topologyEpoch);

            int idx = alloc_slot_locked();
            if (idx < 0) return;

            bool insideDeviceRect = !m_hasDeviceRect ||
                (px >= m_deviceDisplayRect.left && px < m_deviceDisplayRect.right &&
                 py >= m_deviceDisplayRect.top && py < m_deviceDisplayRect.bottom);
            bool forceMouse = !m_device || !insideDeviceRect ||
                (m_forceMouseOnNegativeCoords && (px < 0 || py < 0)) ||
                (m_forceMouseOnNonPrimary && !is_point_on_primary(px, py)) ||
                (SysBridgeClient::instance().is_available() &&
                 SysBridgeClient::instance().is_point_or_fg_elevated(px, py));

            if (forceMouse && count_active_touch_slots_locked() == 0 && count_active_mouse_fallback_slots_locked() == 0) {
                init_mouse_fallback_slot_locked(idx, sessionId, clientSlot, px, py, normX, normY, targetRect);
                TouchCursorVisibility::instance().on_touch_event(px, py, total_active_slots_locked());
                return;
            }

            if (!m_device) return;

            m_slots[idx] = {};
            m_slots[idx].active = true;
            m_slots[idx].mouseFallback = false;
            m_slots[idx].sessionId = sessionId;
            m_slots[idx].clientSlot = clientSlot;
            m_slots[idx].px = px;
            m_slots[idx].py = py;
            m_slots[idx].normX = normX;
            m_slots[idx].normY = normY;
            m_slots[idx].targetRect = targetRect;
            if (!inject_batch_locked(idx, POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT)) {
                m_slots[idx].active = false;
                if (count_active_touch_slots_locked() == 0 && count_active_mouse_fallback_slots_locked() == 0) {
                    init_mouse_fallback_slot_locked(idx, sessionId, clientSlot, px, py, normX, normY, targetRect);
                }
            }
            TouchCursorVisibility::instance().on_touch_event(px, py, total_active_slots_locked());
        } else if (cmd == KDI_CMD_TOUCH_MOVE) {
            int idx = find_slot_locked(sessionId, clientSlot);
            if (idx < 0) return;
            int prevPx = m_slots[idx].px;
            int prevPy = m_slots[idx].py;
            m_slots[idx].px = px;
            m_slots[idx].py = py;
            m_slots[idx].normX = normX;
            m_slots[idx].normY = normY;
            m_slots[idx].targetRect = targetRect;

            if (m_slots[idx].mouseFallback) {
                int totalDx = px - m_slots[idx].startPx;
                int totalDy = py - m_slots[idx].startPy;
                int distSq = totalDx * totalDx + totalDy * totalDy;
                uint64_t elapsedMs = GetTickCount64() - m_slots[idx].downTickMs;
                if (m_slots[idx].gesture == FallbackGesture::Pending) {
                    const FallbackTransition tr = evaluate_fallback_move(elapsedMs, distSq);
                    if (tr == FallbackTransition::FireRightClick) {
                        m_slots[idx].gesture = FallbackGesture::RightClicked;
                        inject_mouse_for_rect(KDI_CMD_MOUSE_DOWN, 2, m_slots[idx].startNormX, m_slots[idx].startNormY, targetRect);
                        inject_mouse_for_rect(KDI_CMD_MOUSE_UP, 2, m_slots[idx].startNormX, m_slots[idx].startNormY, targetRect);
                    } else if (tr == FallbackTransition::StartLeftDrag) {
                        m_slots[idx].gesture = FallbackGesture::LeftDrag;
                        m_slots[idx].leftDownSent = true;
                        inject_mouse_for_rect(KDI_CMD_MOUSE_DOWN, 1, m_slots[idx].startNormX, m_slots[idx].startNormY, targetRect);
                    } else if (tr == FallbackTransition::StartScroll) {
                        m_slots[idx].gesture = FallbackGesture::Scroll;
                    }
                }
                if (m_slots[idx].gesture == FallbackGesture::LeftDrag) {
                    inject_mouse_for_rect(KDI_CMD_MOUSE_MOVE, 0, normX, normY, targetRect);
                } else if (m_slots[idx].gesture == FallbackGesture::Scroll) {
                    int stepDx = px - prevPx;
                    int stepDy = py - prevPy;
                    m_slots[idx].wheelRemY += static_cast<float>(stepDy) * FALLBACK_WHEEL_PER_PX;
                    m_slots[idx].wheelRemX += static_cast<float>(-stepDx) * FALLBACK_WHEEL_PER_PX;
                    int wy = static_cast<int>(m_slots[idx].wheelRemY);
                    int wx = static_cast<int>(m_slots[idx].wheelRemX);
                    if (wy != 0) {
                        m_slots[idx].wheelRemY -= static_cast<float>(wy);
                        wy = std::clamp(wy, -3600, 3600);
                        inject_mouse_for_rect(KDI_CMD_MOUSE_WHEEL, static_cast<int16_t>(wy), m_slots[idx].startNormX, m_slots[idx].startNormY, targetRect);
                    }
                    if (wx != 0) {
                        m_slots[idx].wheelRemX -= static_cast<float>(wx);
                        wx = std::clamp(wx, -3600, 3600);
                        inject_mouse_for_rect(KDI_CMD_MOUSE_HWHEEL, static_cast<int16_t>(wx), m_slots[idx].startNormX, m_slots[idx].startNormY, targetRect);
                    }
                }
            } else {
                int actTouchCnt = count_active_touch_slots_locked();
                if (flush || actTouchCnt <= 1) {
                    inject_batch_locked(-1, 0);
                }
            }
            bool useStartForVis = (m_slots[idx].mouseFallback && m_slots[idx].gesture != FallbackGesture::LeftDrag);
            int effPx = useStartForVis ? m_slots[idx].startPx : px;
            int effPy = useStartForVis ? m_slots[idx].startPy : py;
            TouchCursorVisibility::instance().on_touch_event(effPx, effPy, total_active_slots_locked());
        } else if (cmd == KDI_CMD_TOUCH_UP) {
            int idx = find_slot_locked(sessionId, clientSlot);
            if (idx < 0) return;
            bool movedBeforeUp = (px != m_slots[idx].px || py != m_slots[idx].py);
            bool useStartForVis = (m_slots[idx].mouseFallback && m_slots[idx].gesture != FallbackGesture::LeftDrag);
            int effPx = useStartForVis ? m_slots[idx].startPx : px;
            int effPy = useStartForVis ? m_slots[idx].startPy : py;
            m_slots[idx].px = px;
            m_slots[idx].py = py;
            m_slots[idx].normX = normX;
            m_slots[idx].normY = normY;
            m_slots[idx].targetRect = targetRect;
            if (!m_slots[idx].mouseFallback && movedBeforeUp) {
                inject_batch_locked(-1, 0);
            }
            release_slot_locked(idx, false);
            if (count_active_touch_slots_locked() == 0 && m_device && want_no_feedback_locked() != m_noFeedback) {
                DestroySyntheticPointerDevice(m_device);
                m_device = nullptr;
            }
            TouchCursorVisibility::instance().on_touch_event(effPx, effPy, total_active_slots_locked());
        }
    }

public:
    static constexpr int FALLBACK_SLOP_PX = 14;
    static constexpr uint64_t FALLBACK_HOLD_DRAG_MS = 280;
    static constexpr uint64_t FALLBACK_LONG_PRESS_MS = 550;
    static constexpr float FALLBACK_WHEEL_PER_PX = 2.5f;

    enum class FallbackGesture : uint8_t {
        Pending = 0,
        Scroll = 1,
        LeftDrag = 2,
        RightClicked = 3,
    };

    enum class FallbackTransition : uint8_t {
        StayPending = 0,
        StartScroll = 1,
        StartLeftDrag = 2,
        FireRightClick = 3,
    };

    static FallbackTransition evaluate_fallback_move(uint64_t elapsedMs, int distSq) {
        const int slopSq = FALLBACK_SLOP_PX * FALLBACK_SLOP_PX;
        if (elapsedMs >= FALLBACK_LONG_PRESS_MS && distSq <= slopSq) {
            return FallbackTransition::FireRightClick;
        }
        if (distSq > slopSq) {
            return (elapsedMs >= FALLBACK_HOLD_DRAG_MS)
                ? FallbackTransition::StartLeftDrag
                : FallbackTransition::StartScroll;
        }
        return FallbackTransition::StayPending;
    }

    static int16_t evaluate_fallback_release_button(FallbackGesture state, uint64_t elapsedMs) {
        if (state != FallbackGesture::Pending) {
            return 0;
        }
        return (elapsedMs >= FALLBACK_LONG_PRESS_MS) ? 2 : 1;
    }

private:

    struct Slot {
        bool active = false;
        bool mouseFallback = false;
        FallbackGesture gesture = FallbackGesture::Pending;
        bool leftDownSent = false;
        uint64_t sessionId = 0;
        int clientSlot = -1;
        int px = 0;
        int py = 0;
        int startPx = 0;
        int startPy = 0;
        float normX = 0.0f;
        float normY = 0.0f;
        float startNormX = 0.0f;
        float startNormY = 0.0f;
        float wheelRemX = 0.0f;
        float wheelRemY = 0.0f;
        uint64_t downTickMs = 0;
        RECT targetRect{};
    };

    void init_mouse_fallback_slot_locked(int idx, uint64_t sessionId, int clientSlot,
                                         int px, int py, float normX, float normY, const RECT& targetRect) {
        m_slots[idx] = {};
        m_slots[idx].active = true;
        m_slots[idx].mouseFallback = true;
        m_slots[idx].gesture = FallbackGesture::Pending;
        m_slots[idx].leftDownSent = false;
        m_slots[idx].sessionId = sessionId;
        m_slots[idx].clientSlot = clientSlot;
        m_slots[idx].px = px;
        m_slots[idx].py = py;
        m_slots[idx].startPx = px;
        m_slots[idx].startPy = py;
        m_slots[idx].normX = normX;
        m_slots[idx].normY = normY;
        m_slots[idx].startNormX = normX;
        m_slots[idx].startNormY = normY;
        m_slots[idx].wheelRemX = 0.0f;
        m_slots[idx].wheelRemY = 0.0f;
        m_slots[idx].downTickMs = GetTickCount64();
        m_slots[idx].targetRect = targetRect;
        inject_mouse_for_rect(KDI_CMD_MOUSE_MOVE, 0, normX, normY, targetRect);
    }

    static RECT query_virtual_desktop_rect() {
        int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        int vw = std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN));
        int vh = std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));
        return { vx, vy, vx + vw, vy + vh };
    }

    static bool is_point_on_primary(int px, int py) {
        POINT pt{ px, py };
        HMONITOR hm = MonitorFromPoint(pt, MONITOR_DEFAULTTONULL);
        if (!hm) return false;
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(hm, &mi)) return false;
        return (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    }

    static std::vector<HANDLE> snapshot_pointer_handles() {
        std::vector<HANDLE> handles;
        UINT32 cnt = 0;
        if (!GetPointerDevices(&cnt, nullptr) || cnt == 0) return handles;
        std::vector<POINTER_DEVICE_INFO> devs(cnt);
        if (!GetPointerDevices(&cnt, devs.data())) return handles;
        handles.reserve(cnt);
        for (UINT32 i = 0; i < cnt; ++i) {
            handles.push_back(devs[i].device);
        }
        return handles;
    }

    bool want_no_feedback_locked() const {
        return m_forceNoFeedback || BlackoutCursorManager::instance().is_physical_blackout_active();
    }

    bool ensure_device_locked(uint64_t topologyEpoch) {
        RECT curVirt = query_virtual_desktop_rect();
        int actTouch = count_active_touch_slots_locked();
        bool wantNoFeedback = want_no_feedback_locked();

        if (m_device && (!EqualRect(&curVirt, &m_virtualRect) || topologyEpoch != m_topologyEpoch ||
                         wantNoFeedback != m_noFeedback) && actTouch == 0) {
            DestroySyntheticPointerDevice(m_device);
            m_device = nullptr;
            m_deviceDisplayRect = {};
            m_hasDeviceRect = false;
            m_coversVirtual = false;
        }

        if (m_device) {
            return true;
        }

        std::vector<HSYNTHETICPOINTERDEVICE> rejected;
        HSYNTHETICPOINTERDEVICE chosen = nullptr;
        RECT chosenDispRc{};
        bool chosenHasRect = false;
        bool chosenCoversVirtual = false;

        for (int attempt = 0; attempt < 4; ++attempt) {
            auto beforeHandles = snapshot_pointer_handles();
            HSYNTHETICPOINTERDEVICE cand = CreateSyntheticPointerDevice(
                PT_TOUCH,
                MAX_SLOTS,
                wantNoFeedback ? POINTER_FEEDBACK_NONE : POINTER_FEEDBACK_DEFAULT
            );
            if (!cand) break;

            RECT devRc{};
            RECT dispRc{};
            bool hasRect = false;
            bool coversVirtual = false;

            UINT32 cnt = 0;
            if (GetPointerDevices(&cnt, nullptr) && cnt > 0) {
                std::vector<POINTER_DEVICE_INFO> devs(cnt);
                if (GetPointerDevices(&cnt, devs.data())) {
                    for (UINT32 i = 0; i < cnt; ++i) {
                        if (devs[i].pointerDeviceType != POINTER_DEVICE_TYPE_TOUCH) continue;
                        bool existed = std::find(beforeHandles.begin(), beforeHandles.end(), devs[i].device) != beforeHandles.end();
                        if (!existed) {
                            if (GetPointerDeviceRects(devs[i].device, &devRc, &dispRc)) {
                                hasRect = true;
                                coversVirtual = EqualRect(&dispRc, &curVirt) != FALSE;
                            }
                            break;
                        }
                    }
                }
            }

            if (coversVirtual || attempt == 3) {
                chosen = cand;
                chosenDispRc = dispRc;
                chosenHasRect = hasRect;
                chosenCoversVirtual = coversVirtual;
                break;
            }
            rejected.push_back(cand);
        }

        for (HSYNTHETICPOINTERDEVICE r : rejected) {
            DestroySyntheticPointerDevice(r);
        }

        m_device = chosen;
        m_noFeedback = wantNoFeedback;
        m_deviceDisplayRect = chosenDispRc;
        m_hasDeviceRect = chosenHasRect;
        m_coversVirtual = chosenCoversVirtual;
        m_virtualRect = curVirt;
        m_topologyEpoch = topologyEpoch;
        return m_device != nullptr;
    }

    int count_active_touch_slots_locked() const {
        int cnt = 0;
        for (int i = 0; i < MAX_SLOTS; ++i) {
            if (m_slots[i].active && !m_slots[i].mouseFallback) cnt++;
        }
        return cnt;
    }

    int count_active_mouse_fallback_slots_locked() const {
        int cnt = 0;
        for (int i = 0; i < MAX_SLOTS; ++i) {
            if (m_slots[i].active && m_slots[i].mouseFallback) cnt++;
        }
        return cnt;
    }

    int total_active_slots_locked() const {
        return count_active_touch_slots_locked() + count_active_mouse_fallback_slots_locked();
    }

    int find_slot_locked(uint64_t sessionId, int clientSlot) const {
        for (int i = 0; i < MAX_SLOTS; ++i) {
            if (m_slots[i].active && m_slots[i].sessionId == sessionId && m_slots[i].clientSlot == clientSlot) {
                return i;
            }
        }
        return -1;
    }

    int alloc_slot_locked() const {
        for (int i = 0; i < MAX_SLOTS; ++i) {
            if (!m_slots[i].active) return i;
        }
        return -1;
    }

    void release_slot_locked(int idx, bool canceled) {
        if (idx < 0 || idx >= MAX_SLOTS || !m_slots[idx].active) return;
        if (m_slots[idx].mouseFallback) {
            if (canceled) {
                if (m_slots[idx].leftDownSent) {
                    inject_mouse_for_rect(KDI_CMD_MOUSE_UP, 1, m_slots[idx].normX, m_slots[idx].normY, m_slots[idx].targetRect);
                }
            } else if (m_slots[idx].gesture == FallbackGesture::Pending) {
                uint64_t elapsedMs = GetTickCount64() - m_slots[idx].downTickMs;
                int16_t btn = evaluate_fallback_release_button(m_slots[idx].gesture, elapsedMs);
                if (btn != 0) {
                    inject_mouse_for_rect(KDI_CMD_MOUSE_DOWN, btn, m_slots[idx].startNormX, m_slots[idx].startNormY, m_slots[idx].targetRect);
                    inject_mouse_for_rect(KDI_CMD_MOUSE_UP, btn, m_slots[idx].startNormX, m_slots[idx].startNormY, m_slots[idx].targetRect);
                }
            } else if (m_slots[idx].leftDownSent) {
                inject_mouse_for_rect(KDI_CMD_MOUSE_UP, 1, m_slots[idx].normX, m_slots[idx].normY, m_slots[idx].targetRect);
            }
            m_slots[idx].active = false;
            m_slots[idx].leftDownSent = false;
            return;
        }
        POINTER_FLAGS flags = POINTER_FLAG_UP | (canceled ? POINTER_FLAG_CANCELED : 0);
        inject_batch_locked(idx, flags);
        m_slots[idx].active = false;
    }

    static void map_norm_to_pixel(float normX, float normY, const RECT& targetRect, int& outPx, int& outPy) {
        float cx = std::clamp(normX, 0.0f, 1.0f);
        float cy = std::clamp(normY, 0.0f, 1.0f);
        int rw = std::max<int>(1, targetRect.right - targetRect.left);
        int rh = std::max<int>(1, targetRect.bottom - targetRect.top);
        outPx = targetRect.left + static_cast<int>(cx * static_cast<float>(rw - 1));
        outPy = targetRect.top + static_cast<int>(cy * static_cast<float>(rh - 1));
    }

    static void fill_touch_info(POINTER_TYPE_INFO& info, UINT32 slotId, int px, int py, POINTER_FLAGS flags) {
        info = {};
        info.type = PT_TOUCH;
        info.touchInfo.pointerInfo.pointerType = PT_TOUCH;
        info.touchInfo.pointerInfo.pointerId = slotId;
        info.touchInfo.pointerInfo.ptPixelLocation = { px, py };
        info.touchInfo.pointerInfo.ptPixelLocationRaw = { px, py };
        info.touchInfo.pointerInfo.pointerFlags = flags;
        info.touchInfo.touchFlags = TOUCH_FLAG_NONE;
        info.touchInfo.touchMask = TOUCH_MASK_CONTACTAREA | TOUCH_MASK_ORIENTATION | TOUCH_MASK_PRESSURE;
        info.touchInfo.rcContact = { px - 2, py - 2, px + 2, py + 2 };
        info.touchInfo.orientation = 90;
        info.touchInfo.pressure = 512;
    }

    bool inject_batch_locked(int targetSlot, POINTER_FLAGS targetFlags) {
        if (!m_device) return false;
        std::vector<POINTER_TYPE_INFO> batch;
        batch.reserve(MAX_SLOTS);
        for (int i = 0; i < MAX_SLOTS; ++i) {
            if (!m_slots[i].active || m_slots[i].mouseFallback) continue;
            POINTER_FLAGS f = (i == targetSlot)
                ? targetFlags
                : (POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT);
            POINTER_TYPE_INFO pti{};
            fill_touch_info(pti, static_cast<UINT32>(i), m_slots[i].px, m_slots[i].py, f);
            batch.push_back(pti);
        }
        if (batch.empty()) return true;
        return InjectSyntheticPointerInput(m_device, batch.data(), static_cast<UINT32>(batch.size())) != FALSE;
    }

    void cancel_session_locked(uint64_t sessionId) {
        std::vector<POINTER_TYPE_INFO> batch;
        batch.reserve(MAX_SLOTS);
        for (int i = 0; i < MAX_SLOTS; ++i) {
            if (!m_slots[i].active || m_slots[i].sessionId != sessionId) continue;
            if (m_slots[i].mouseFallback) {
                if (m_slots[i].leftDownSent) {
                    inject_mouse_for_rect(KDI_CMD_MOUSE_UP, 1, m_slots[i].normX, m_slots[i].normY, m_slots[i].targetRect);
                }
                m_slots[i].active = false;
                m_slots[i].leftDownSent = false;
                continue;
            }
            if (m_device) {
                POINTER_TYPE_INFO pti{};
                fill_touch_info(pti, static_cast<UINT32>(i), m_slots[i].px, m_slots[i].py,
                                POINTER_FLAG_UP | POINTER_FLAG_CANCELED);
                batch.push_back(pti);
            }
            m_slots[i].active = false;
        }
        if (!batch.empty() && m_device) {
            InjectSyntheticPointerInput(m_device, batch.data(), static_cast<UINT32>(batch.size()));
        }
    }

    void cancel_all_locked() {
        std::vector<POINTER_TYPE_INFO> batch;
        batch.reserve(MAX_SLOTS);
        for (int i = 0; i < MAX_SLOTS; ++i) {
            if (!m_slots[i].active) continue;
            if (m_slots[i].mouseFallback) {
                if (m_slots[i].leftDownSent) {
                    inject_mouse_for_rect(KDI_CMD_MOUSE_UP, 1, m_slots[i].normX, m_slots[i].normY, m_slots[i].targetRect);
                }
                m_slots[i].active = false;
                m_slots[i].leftDownSent = false;
                continue;
            }
            if (m_device) {
                POINTER_TYPE_INFO pti{};
                fill_touch_info(pti, static_cast<UINT32>(i), m_slots[i].px, m_slots[i].py,
                                POINTER_FLAG_UP | POINTER_FLAG_CANCELED);
                batch.push_back(pti);
            }
            m_slots[i].active = false;
        }
        if (!batch.empty() && m_device) {
            InjectSyntheticPointerInput(m_device, batch.data(), static_cast<UINT32>(batch.size()));
        }
    }

    std::mutex m_mtx;
    HSYNTHETICPOINTERDEVICE m_device = nullptr;
    RECT m_virtualRect{};
    RECT m_deviceDisplayRect{};
    bool m_hasDeviceRect = false;
    bool m_coversVirtual = false;
    uint64_t m_topologyEpoch = 0;
    bool m_forceMouseOnNegativeCoords = false;
    bool m_forceMouseOnNonPrimary = false;
    bool m_noFeedback = false;
    bool m_forceNoFeedback = false;
    Slot m_slots[MAX_SLOTS]{};
};

} // namespace desk2xr
