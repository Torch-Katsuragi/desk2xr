#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <algorithm>
#include <cstdint>
#include <mutex>
#include <vector>

namespace kokage {

constexpr uint16_t KDI_CMD_REQUEST_IDR  = 1;
constexpr uint16_t KDI_CMD_MOUSE_MOVE   = 2;
constexpr uint16_t KDI_CMD_MOUSE_DOWN   = 3;
constexpr uint16_t KDI_CMD_MOUSE_UP     = 4;
constexpr uint16_t KDI_CMD_MOUSE_WHEEL  = 5;
constexpr uint16_t KDI_CMD_WINDOW_FOCUS = 6;
constexpr uint16_t KDI_CMD_KEY_EVENT    = 7;
constexpr uint16_t KDI_CMD_UNICODE_CHAR = 8;
constexpr uint16_t KDI_CMD_MOUSE_HWHEEL = 9;

class HeldKeysTracker {
public:
    void set_key(uint16_t vk, bool isDown, bool isExtended) {
        std::lock_guard<std::mutex> lk(m_mtx);
        auto it = std::find_if(m_held.begin(), m_held.end(), [vk](const Entry& e) { return e.vk == vk; });
        if (isDown) {
            if (it == m_held.end()) m_held.push_back({ vk, isExtended });
        } else if (it != m_held.end()) {
            m_held.erase(it);
        }
    }

    void release_all() {
        std::vector<Entry> toRelease;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            toRelease.swap(m_held);
        }
        for (const auto& e : toRelease) {
            INPUT inp{};
            inp.type = INPUT_KEYBOARD;
            inp.ki.wVk = e.vk;
            inp.ki.wScan = static_cast<WORD>(MapVirtualKeyW(e.vk, MAPVK_VK_TO_VSC));
            inp.ki.dwFlags = KEYEVENTF_KEYUP | (e.extended ? KEYEVENTF_EXTENDEDKEY : 0);
            SendInput(1, &inp, sizeof(INPUT));
        }
    }

private:
    struct Entry {
        uint16_t vk;
        bool extended;
    };
    std::mutex m_mtx;
    std::vector<Entry> m_held;
};

inline void inject_key_event(uint16_t vk, bool isDown, bool isExtended, HeldKeysTracker& tracker) {
    if (vk == 0 || vk > 255) return;
    tracker.set_key(vk, isDown, isExtended);
    INPUT inp{};
    inp.type = INPUT_KEYBOARD;
    inp.ki.wVk = vk;
    inp.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
    inp.ki.dwFlags = (isDown ? 0 : KEYEVENTF_KEYUP) | (isExtended ? KEYEVENTF_EXTENDEDKEY : 0);
    SendInput(1, &inp, sizeof(INPUT));
}

inline void inject_unicode_unit(uint16_t utf16Unit) {
    if (utf16Unit == 0) return;
    INPUT inps[2]{};
    inps[0].type = INPUT_KEYBOARD;
    inps[0].ki.wScan = utf16Unit;
    inps[0].ki.dwFlags = KEYEVENTF_UNICODE;

    inps[1].type = INPUT_KEYBOARD;
    inps[1].ki.wScan = utf16Unit;
    inps[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
    SendInput(2, inps, sizeof(INPUT));
}

inline void inject_mouse_for_rect(uint16_t cmd, int16_t btnOrDelta, float normX, float normY, const RECT& targetRect) {
    float cx = std::clamp(normX, 0.0f, 1.0f);
    float cy = std::clamp(normY, 0.0f, 1.0f);

    int rw = std::max<int>(1, targetRect.right - targetRect.left);
    int rh = std::max<int>(1, targetRect.bottom - targetRect.top);
    int px = targetRect.left + static_cast<int>(cx * static_cast<float>(rw - 1));
    int py = targetRect.top + static_cast<int>(cy * static_cast<float>(rh - 1));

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

    SendInput(1, &inp, sizeof(INPUT));
}

} // namespace kokage
