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
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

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
        bool useSys = SysBridgeClient::instance().is_secure_desktop_active() ||
                      is_hwnd_elevated(GetForegroundWindow());
        for (const auto& e : toRelease) {
            INPUT inp{};
            inp.type = INPUT_KEYBOARD;
            inp.ki.wVk = e.vk;
            inp.ki.wScan = static_cast<WORD>(MapVirtualKeyW(e.vk, MAPVK_VK_TO_VSC));
            inp.ki.dwFlags = KEYEVENTF_KEYUP | (e.extended ? KEYEVENTF_EXTENDEDKEY : 0);
            if (!useSys || !SysBridgeClient::instance().send_inputs(&inp, 1)) {
                SendInput(1, &inp, sizeof(INPUT));
            }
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

inline void send_inputs_smart(const INPUT* inps, UINT count) {
    if (!inps || count == 0) return;
    if (SysBridgeClient::instance().is_secure_desktop_active() ||
        is_hwnd_elevated(GetForegroundWindow())) {
        if (SysBridgeClient::instance().send_inputs(inps, count)) return;
    }
    SendInput(count, const_cast<LPINPUT>(inps), sizeof(INPUT));
}

inline void inject_key_event(uint16_t vk, bool isDown, bool isExtended, HeldKeysTracker& tracker) {
    if (vk == 0 || vk > 255) return;
    tracker.set_key(vk, isDown, isExtended);
    INPUT inp{};
    inp.type = INPUT_KEYBOARD;
    inp.ki.wVk = vk;
    inp.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
    inp.ki.dwFlags = (isDown ? 0 : KEYEVENTF_KEYUP) | (isExtended ? KEYEVENTF_EXTENDEDKEY : 0);
    send_inputs_smart(&inp, 1);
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
    send_inputs_smart(inps, 2);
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
        send_inputs_smart(inps, 4);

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

    if (SysBridgeClient::instance().is_point_or_fg_elevated(px, py)) {
        if (SysBridgeClient::instance().send_inputs(&inp, 1)) return;
    }
    SendInput(1, &inp, sizeof(INPUT));
}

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
                return;
            }
            int clientSlot = static_cast<uint16_t>(rawParam) & 0xFFu;
            int idx = find_slot_locked(sessionId, clientSlot);
            if (idx >= 0) {
                release_slot_locked(idx, true);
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

            bool hasNegativeVirtualOrigin = (m_virtualRect.left < 0 || m_virtualRect.top < 0);
            bool insideDeviceRect = !m_hasDeviceRect ||
                (px >= m_deviceDisplayRect.left && px < m_deviceDisplayRect.right &&
                 py >= m_deviceDisplayRect.top && py < m_deviceDisplayRect.bottom);
            bool forceMouse = !m_device || !insideDeviceRect || hasNegativeVirtualOrigin ||
                (m_forceMouseOnNegativeCoords && (px < 0 || py < 0)) ||
                (m_forceMouseOnNonPrimary && !is_point_on_primary(px, py)) ||
                (SysBridgeClient::instance().is_available() &&
                 SysBridgeClient::instance().is_point_or_fg_elevated(px, py));

            if (forceMouse && count_active_touch_slots_locked() == 0 && count_active_mouse_fallback_slots_locked() == 0) {
                m_slots[idx] = { true, true, sessionId, clientSlot, px, py, normX, normY, targetRect };
                inject_mouse_for_rect(KDI_CMD_MOUSE_DOWN, 1, normX, normY, targetRect);
                return;
            }

            if (!m_device) return;

            m_slots[idx] = { true, false, sessionId, clientSlot, px, py, normX, normY, targetRect };
            if (!inject_batch_locked(idx, POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT)) {
                m_slots[idx].active = false;
                if (count_active_touch_slots_locked() == 0 && count_active_mouse_fallback_slots_locked() == 0) {
                    m_slots[idx] = { true, true, sessionId, clientSlot, px, py, normX, normY, targetRect };
                    inject_mouse_for_rect(KDI_CMD_MOUSE_DOWN, 1, normX, normY, targetRect);
                }
            }
        } else if (cmd == KDI_CMD_TOUCH_MOVE) {
            int idx = find_slot_locked(sessionId, clientSlot);
            if (idx < 0) return;
            m_slots[idx].px = px;
            m_slots[idx].py = py;
            m_slots[idx].normX = normX;
            m_slots[idx].normY = normY;
            m_slots[idx].targetRect = targetRect;

            if (m_slots[idx].mouseFallback) {
                inject_mouse_for_rect(KDI_CMD_MOUSE_MOVE, 0, normX, normY, targetRect);
                return;
            }

            int actTouchCnt = count_active_touch_slots_locked();
            if (flush || actTouchCnt <= 1) {
                inject_batch_locked(-1, 0);
            }
        } else if (cmd == KDI_CMD_TOUCH_UP) {
            int idx = find_slot_locked(sessionId, clientSlot);
            if (idx < 0) return;
            m_slots[idx].px = px;
            m_slots[idx].py = py;
            m_slots[idx].normX = normX;
            m_slots[idx].normY = normY;
            m_slots[idx].targetRect = targetRect;
            release_slot_locked(idx, false);
        }
    }

private:
    struct Slot {
        bool active = false;
        bool mouseFallback = false;
        uint64_t sessionId = 0;
        int clientSlot = -1;
        int px = 0;
        int py = 0;
        float normX = 0.0f;
        float normY = 0.0f;
        RECT targetRect{};
    };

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

    bool ensure_device_locked(uint64_t topologyEpoch) {
        RECT curVirt = query_virtual_desktop_rect();
        int actTouch = count_active_touch_slots_locked();

        if (m_device && (!EqualRect(&curVirt, &m_virtualRect) || topologyEpoch != m_topologyEpoch) && actTouch == 0) {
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
            HSYNTHETICPOINTERDEVICE cand = CreateSyntheticPointerDevice(PT_TOUCH, MAX_SLOTS, POINTER_FEEDBACK_DEFAULT);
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
            inject_mouse_for_rect(KDI_CMD_MOUSE_UP, 1, m_slots[idx].normX, m_slots[idx].normY, m_slots[idx].targetRect);
            m_slots[idx].active = false;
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
                inject_mouse_for_rect(KDI_CMD_MOUSE_UP, 1, m_slots[i].normX, m_slots[i].normY, m_slots[i].targetRect);
                m_slots[i].active = false;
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
                inject_mouse_for_rect(KDI_CMD_MOUSE_UP, 1, m_slots[i].normX, m_slots[i].normY, m_slots[i].targetRect);
                m_slots[i].active = false;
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
    Slot m_slots[MAX_SLOTS]{};
};

} // namespace desk2xr
