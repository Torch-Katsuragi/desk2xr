#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <algorithm>
#include <cstdint>

namespace kokage {

constexpr uint16_t KDI_CMD_REQUEST_IDR  = 1;
constexpr uint16_t KDI_CMD_MOUSE_MOVE   = 2;
constexpr uint16_t KDI_CMD_MOUSE_DOWN   = 3;
constexpr uint16_t KDI_CMD_MOUSE_UP     = 4;
constexpr uint16_t KDI_CMD_MOUSE_WHEEL  = 5;
constexpr uint16_t KDI_CMD_WINDOW_FOCUS = 6;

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
    }

    SendInput(1, &inp, sizeof(INPUT));
}

} // namespace kokage
