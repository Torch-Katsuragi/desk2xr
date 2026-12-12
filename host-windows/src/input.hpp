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
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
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
constexpr uint16_t KDI_CMD_TOUCH_DOWN   = 10;
constexpr uint16_t KDI_CMD_TOUCH_MOVE   = 11;
constexpr uint16_t KDI_CMD_TOUCH_UP     = 12;
constexpr uint16_t KDI_CMD_TOUCH_CANCEL = 13;
constexpr uint16_t KDI_CMD_MOUSE_REL_MOVE = 14;
constexpr uint16_t KDI_CMD_MOUSE_REL_BUTTON = 15;
constexpr uint16_t KDI_CMD_MOUSE_REL_WHEEL = 16;
constexpr uint16_t KDI_TOUCH_FLAG_FLUSH = 0x0100u;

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

inline bool open_clipboard_retry() {
    for (int i = 0; i < 5; ++i) {
        if (OpenClipboard(nullptr)) return true;
        Sleep(10);
    }
    return false;
}

inline bool get_clipboard_utf8(std::string& outText) {
    outText.clear();
    if (!open_clipboard_retry()) return false;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const wchar_t* ws = static_cast<const wchar_t*>(GlobalLock(hData));
        if (ws) {
            int wlen = static_cast<int>(std::wcslen(ws));
            if (wlen > 0) {
                int ulen = WideCharToMultiByte(CP_UTF8, 0, ws, wlen, nullptr, 0, nullptr, nullptr);
                if (ulen > 0) {
                    outText.resize(static_cast<size_t>(ulen));
                    WideCharToMultiByte(CP_UTF8, 0, ws, wlen, outText.data(), ulen, nullptr, nullptr);
                }
            }
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    return true;
}

inline bool set_clipboard_utf8(const std::string& utf8Text, bool sendCtrlV, bool preservePrevious = false) {
    std::string prevText;
    bool hadPrev = false;
    if (sendCtrlV && preservePrevious) {
        hadPrev = get_clipboard_utf8(prevText);
    }

    int wlen = utf8Text.empty() ? 0 : MultiByteToWideChar(CP_UTF8, 0, utf8Text.data(), static_cast<int>(utf8Text.size()), nullptr, 0);
    if (!utf8Text.empty() && wlen <= 0) return false;

    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, static_cast<SIZE_T>(wlen + 1) * sizeof(wchar_t));
    if (!hMem) return false;
    wchar_t* dst = static_cast<wchar_t*>(GlobalLock(hMem));
    if (!dst) {
        GlobalFree(hMem);
        return false;
    }
    if (wlen > 0) {
        MultiByteToWideChar(CP_UTF8, 0, utf8Text.data(), static_cast<int>(utf8Text.size()), dst, wlen);
    }
    dst[wlen] = L'\0';
    GlobalUnlock(hMem);

    if (!open_clipboard_retry()) {
        GlobalFree(hMem);
        return false;
    }
    EmptyClipboard();
    if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
        CloseClipboard();
        GlobalFree(hMem);
        return false;
    }
    CloseClipboard();

    if (sendCtrlV) {
        Sleep(15);
        INPUT inps[4]{};
        inps[0].type = INPUT_KEYBOARD;
        inps[0].ki.wVk = VK_LCONTROL;
        inps[0].ki.wScan = static_cast<WORD>(MapVirtualKeyW(VK_LCONTROL, MAPVK_VK_TO_VSC));

        inps[1].type = INPUT_KEYBOARD;
        inps[1].ki.wVk = 'V';
        inps[1].ki.wScan = static_cast<WORD>(MapVirtualKeyW('V', MAPVK_VK_TO_VSC));

        inps[2] = inps[1];
        inps[2].ki.dwFlags = KEYEVENTF_KEYUP;

        inps[3] = inps[0];
        inps[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, inps, sizeof(INPUT));

        if (preservePrevious && hadPrev && !prevText.empty()) {
            std::thread([prev = std::move(prevText)]() {
                Sleep(65);
                set_clipboard_utf8(prev, false, false);
            }).detach();
        }
    }
    return true;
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

struct RelativeMouseTracker {
    float remX = 0.0f;
    float remY = 0.0f;

    void move(float dx, float dy, bool ensureInRect, const RECT& targetRect) {
        if (ensureInRect) {
            POINT pt{};
            if (GetCursorPos(&pt) && !PtInRect(&targetRect, pt)) {
                inject_mouse_for_rect(KDI_CMD_MOUSE_MOVE, 0, 0.5f, 0.5f, targetRect);
                remX = 0.0f;
                remY = 0.0f;
            }
        }
        remX += dx;
        remY += dy;
        int ix = static_cast<int>(remX);
        int iy = static_cast<int>(remY);
        remX -= static_cast<float>(ix);
        remY -= static_cast<float>(iy);
        if (ix != 0 || iy != 0) {
            INPUT inp{};
            inp.type = INPUT_MOUSE;
            inp.mi.dx = ix;
            inp.mi.dy = iy;
            inp.mi.dwFlags = MOUSEEVENTF_MOVE;
            SendInput(1, &inp, sizeof(INPUT));
        }
    }

    static void button(int16_t actionCode) {
        DWORD flags = 0;
        switch (actionCode) {
        case 1:  flags = MOUSEEVENTF_LEFTDOWN; break;
        case -1: flags = MOUSEEVENTF_LEFTUP; break;
        case 2:  flags = MOUSEEVENTF_RIGHTDOWN; break;
        case -2: flags = MOUSEEVENTF_RIGHTUP; break;
        case 3:  flags = MOUSEEVENTF_MIDDLEDOWN; break;
        case -3: flags = MOUSEEVENTF_MIDDLEUP; break;
        default: return;
        }
        INPUT inp{};
        inp.type = INPUT_MOUSE;
        inp.mi.dwFlags = flags;
        SendInput(1, &inp, sizeof(INPUT));
    }

    static void wheel(int16_t vDelta, int16_t hDelta) {
        if (vDelta != 0) {
            INPUT inp{};
            inp.type = INPUT_MOUSE;
            inp.mi.dwFlags = MOUSEEVENTF_WHEEL;
            inp.mi.mouseData = static_cast<DWORD>(static_cast<int32_t>(vDelta));
            SendInput(1, &inp, sizeof(INPUT));
        }
        if (hDelta != 0) {
            INPUT inp{};
            inp.type = INPUT_MOUSE;
            inp.mi.dwFlags = MOUSEEVENTF_HWHEEL;
            inp.mi.mouseData = static_cast<DWORD>(static_cast<int32_t>(hDelta));
            SendInput(1, &inp, sizeof(INPUT));
        }
    }
};

class TouchInjector {
public:
    static constexpr int MAX_SLOTS = 10;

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

    void cancel_all() {
        std::lock_guard<std::mutex> lk(m_mtx);
        cancel_all_locked();
    }

    void handle_packet(uint16_t cmd, int16_t rawParam, float normX, float normY, const RECT& targetRect) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!ensure_device_locked()) return;

        if (cmd == KDI_CMD_TOUCH_CANCEL) {
            if (rawParam < 0) {
                cancel_all_locked();
                return;
            }
            int slot = static_cast<uint16_t>(rawParam) & 0xFFu;
            if (slot >= 0 && slot < MAX_SLOTS && m_slots[slot].active) {
                inject_batch_locked(slot, POINTER_FLAG_UP | POINTER_FLAG_CANCELED);
                m_slots[slot].active = false;
            }
            return;
        }

        int slot = static_cast<uint16_t>(rawParam) & 0xFFu;
        if (slot < 0 || slot >= MAX_SLOTS) return;
        bool flush = (static_cast<uint16_t>(rawParam) & KDI_TOUCH_FLAG_FLUSH) != 0;

        int px = 0, py = 0;
        map_norm_to_pixel(normX, normY, targetRect, px, py);

        if (cmd == KDI_CMD_TOUCH_DOWN) {
            if (m_slots[slot].active) {
                inject_batch_locked(slot, POINTER_FLAG_UP | POINTER_FLAG_CANCELED);
                m_slots[slot].active = false;
            }
            m_slots[slot] = { true, px, py };
            inject_batch_locked(slot, POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT);
        } else if (cmd == KDI_CMD_TOUCH_MOVE) {
            if (!m_slots[slot].active) return;
            m_slots[slot].px = px;
            m_slots[slot].py = py;
            int actCnt = 0;
            for (int i = 0; i < MAX_SLOTS; ++i) {
                if (m_slots[i].active) actCnt++;
            }
            if (flush || actCnt <= 1) {
                inject_batch_locked(-1, 0);
            }
        } else if (cmd == KDI_CMD_TOUCH_UP) {
            if (!m_slots[slot].active) return;
            m_slots[slot].px = px;
            m_slots[slot].py = py;
            inject_batch_locked(slot, POINTER_FLAG_UP);
            m_slots[slot].active = false;
        }
    }

private:
    struct Slot {
        bool active = false;
        int px = 0;
        int py = 0;
    };

    bool ensure_device_locked() {
        if (!m_device) {
            m_device = CreateSyntheticPointerDevice(PT_TOUCH, MAX_SLOTS, POINTER_FEEDBACK_DEFAULT);
        }
        return m_device != nullptr;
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
        info.touchInfo.pointerInfo.pointerFlags = flags;
        info.touchInfo.touchFlags = TOUCH_FLAG_NONE;
        info.touchInfo.touchMask = TOUCH_MASK_CONTACTAREA | TOUCH_MASK_ORIENTATION | TOUCH_MASK_PRESSURE;
        info.touchInfo.rcContact = { px - 2, py - 2, px + 2, py + 2 };
        info.touchInfo.orientation = 90;
        info.touchInfo.pressure = 512;
    }

    void inject_batch_locked(int targetSlot, POINTER_FLAGS targetFlags) {
        if (!m_device) return;
        std::vector<POINTER_TYPE_INFO> batch;
        batch.reserve(MAX_SLOTS);
        for (int i = 0; i < MAX_SLOTS; ++i) {
            if (!m_slots[i].active) continue;
            POINTER_FLAGS f = (i == targetSlot)
                ? targetFlags
                : (POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT);
            POINTER_TYPE_INFO pti{};
            fill_touch_info(pti, static_cast<UINT32>(i), m_slots[i].px, m_slots[i].py, f);
            batch.push_back(pti);
        }
        if (!batch.empty()) {
            InjectSyntheticPointerInput(m_device, batch.data(), static_cast<UINT32>(batch.size()));
        }
    }

    void cancel_all_locked() {
        if (!m_device) {
            for (auto& s : m_slots) s.active = false;
            return;
        }
        std::vector<POINTER_TYPE_INFO> batch;
        batch.reserve(MAX_SLOTS);
        for (int i = 0; i < MAX_SLOTS; ++i) {
            if (!m_slots[i].active) continue;
            POINTER_TYPE_INFO pti{};
            fill_touch_info(pti, static_cast<UINT32>(i), m_slots[i].px, m_slots[i].py,
                            POINTER_FLAG_UP | POINTER_FLAG_CANCELED);
            batch.push_back(pti);
            m_slots[i].active = false;
        }
        if (!batch.empty()) {
            InjectSyntheticPointerInput(m_device, batch.data(), static_cast<UINT32>(batch.size()));
        }
    }

    std::mutex m_mtx;
    HSYNTHETICPOINTERDEVICE m_device = nullptr;
    Slot m_slots[MAX_SLOTS]{};
};

} // namespace kokage
