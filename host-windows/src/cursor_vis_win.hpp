#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>

namespace desk2xr {

// Suppresses capturing a phantom OS mouse cursor during active XR touch input
// (e.g. Windows touch-to-mouse promotion or elevated mouseFallback) while
// allowing physical mouse movement or explicit remote mouse events to restore it.
class TouchCursorVisibility {
public:
    static TouchCursorVisibility& instance() {
        static TouchCursorVisibility inst;
        return inst;
    }

    void on_touch_event(int px, int py, int activeSlotsAfter, uint64_t nowTickMs = GetTickCount64()) {
        m_lastTouchPx.store(px, std::memory_order_relaxed);
        m_lastTouchPy.store(py, std::memory_order_relaxed);
        m_activeSlots.store(activeSlotsAfter, std::memory_order_relaxed);
        m_lastTouchTickMs.store(nowTickMs, std::memory_order_relaxed);
        m_suppressed.store(true, std::memory_order_release);
    }

    void on_touch_cancel_all(uint64_t nowTickMs = GetTickCount64()) {
        m_activeSlots.store(0, std::memory_order_relaxed);
        m_lastTouchTickMs.store(nowTickMs, std::memory_order_relaxed);
    }

    void on_explicit_mouse_input() {
        m_activeSlots.store(0, std::memory_order_relaxed);
        m_suppressed.store(false, std::memory_order_release);
    }

    bool is_suppressed() const {
        return m_suppressed.load(std::memory_order_acquire);
    }

    bool should_capture_cursor(DWORD cursorFlags, POINT cursorPos, uint64_t nowTickMs = GetTickCount64()) {
        if ((cursorFlags & CURSOR_SHOWING) == 0) {
            return false;
        }
        if (!m_suppressed.load(std::memory_order_acquire)) {
            return true;
        }
        if (m_activeSlots.load(std::memory_order_relaxed) <= 0) {
            uint64_t elapsed = nowTickMs - m_lastTouchTickMs.load(std::memory_order_relaxed);
            if (elapsed >= 120) {
                int dx = std::abs(static_cast<int>(cursorPos.x) - m_lastTouchPx.load(std::memory_order_relaxed));
                int dy = std::abs(static_cast<int>(cursorPos.y) - m_lastTouchPy.load(std::memory_order_relaxed));
                if (dx > 6 || dy > 6) {
                    m_suppressed.store(false, std::memory_order_release);
                    return true;
                }
            }
        }
        return false;
    }

private:
    std::atomic<bool> m_suppressed{ false };
    std::atomic<int> m_activeSlots{ 0 };
    std::atomic<int> m_lastTouchPx{ 0 };
    std::atomic<int> m_lastTouchPy{ 0 };
    std::atomic<uint64_t> m_lastTouchTickMs{ 0 };
};

inline bool test_touch_cursor_visibility() {
    TouchCursorVisibility vis;
    if (!vis.should_capture_cursor(CURSOR_SHOWING, POINT{ 100, 100 }, 500)) return false;
    if (vis.should_capture_cursor(CURSOR_SUPPRESSED, POINT{ 100, 100 }, 500)) return false;
    if (vis.should_capture_cursor(0, POINT{ 100, 100 }, 500)) return false;

    vis.on_touch_event(500, 400, 1, 1000);
    if (vis.should_capture_cursor(CURSOR_SHOWING, POINT{ 500, 400 }, 1016)) return false;

    vis.on_touch_event(500, 400, 0, 1050);
    if (vis.should_capture_cursor(CURSOR_SHOWING, POINT{ 503, 402 }, 1300)) return false;
    if (!vis.should_capture_cursor(CURSOR_SHOWING, POINT{ 530, 420 }, 1300)) return false;

    vis.on_touch_event(500, 400, 1, 2000);
    vis.on_explicit_mouse_input();
    if (!vis.should_capture_cursor(CURSOR_SHOWING, POINT{ 500, 400 }, 2010)) return false;
    return true;
}

} // namespace desk2xr
