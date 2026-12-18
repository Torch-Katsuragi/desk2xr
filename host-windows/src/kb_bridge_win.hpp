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

#include <winsock2.h>
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <imm.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "input.hpp"
#include "i18n_win.hpp"
#include "logger_win.hpp"
#include "uhid_adb_win.hpp"
#include "qos_win.hpp"

namespace desk2xr {

constexpr uint32_t KDK1_MAGIC = 0x4B444B31u; // 'KDK1'
constexpr uint16_t KDK_CMD_HEARTBEAT        = 1;
constexpr uint16_t KDK_CMD_COMMIT_TEXT      = 2;
constexpr uint16_t KDK_CMD_COMPOSING_TEXT   = 3;
constexpr uint16_t KDK_CMD_KEY_ACTION       = 4;
constexpr uint16_t KDK_CMD_HOST_STOPPED     = 5;
constexpr uint16_t KDK_CMD_CLIENT_STOP      = 6;
constexpr uint16_t KDK_CMD_SET_PC_CLIPBOARD = 7;
constexpr uint16_t KDK_CMD_EDITOR_STATE     = 8;
constexpr uint16_t KDK_CMD_BRIDGE_CAPS      = 9;
constexpr uint16_t KDK_CMD_RAW_KEY           = 10;
constexpr uint16_t KDK_CMD_RAW_MOUSE_DELTA   = 11;
constexpr uint16_t KDK_CMD_CLIPBOARD_CHANGED = 12;
constexpr uint16_t KDK_CMD_SUMMON_LAUNCHER   = 13;

constexpr uint16_t KDK_EDITOR_FLAG_ACTIVE          = 0x0001u;
constexpr uint16_t KDK_EDITOR_FLAG_EXTERNAL_WINDOW = 0x0002u;
constexpr uint16_t KDK_EDITOR_FLAG_REMOTE_STREAM   = 0x0004u;

constexpr uint16_t KDK_MOD_SHIFT = 0x0100u;
constexpr uint16_t KDK_MOD_CTRL  = 0x0200u;
constexpr uint16_t KDK_MOD_ALT   = 0x0400u;

constexpr uint16_t KDK_ACT_BACKSPACE  = 1;
constexpr uint16_t KDK_ACT_DELETE     = 2;
constexpr uint16_t KDK_ACT_ENTER      = 3;
constexpr uint16_t KDK_ACT_TAB        = 4;
constexpr uint16_t KDK_ACT_ESCAPE     = 5;
constexpr uint16_t KDK_ACT_LEFT       = 6;
constexpr uint16_t KDK_ACT_RIGHT      = 7;
constexpr uint16_t KDK_ACT_UP         = 8;
constexpr uint16_t KDK_ACT_DOWN       = 9;
constexpr uint16_t KDK_ACT_HOME       = 10;
constexpr uint16_t KDK_ACT_END        = 11;
constexpr uint16_t KDK_ACT_PAGE_UP    = 12;
constexpr uint16_t KDK_ACT_PAGE_DOWN  = 13;
constexpr uint16_t KDK_ACT_SELECT_ALL = 20;
constexpr uint16_t KDK_ACT_CUT        = 21;
constexpr uint16_t KDK_ACT_COPY       = 22;
constexpr uint16_t KDK_ACT_PASTE      = 23;
constexpr uint16_t KDK_ACT_UNDO       = 24;
constexpr uint16_t KDK_ACT_REDO       = 25;

#pragma pack(push, 1)
struct KdkHeader {
    uint32_t magic;
    uint16_t cmd;
    uint16_t arg1;
    uint32_t payloadLen;
};
#pragma pack(pop)

static_assert(sizeof(KdkHeader) == 12, "KdkHeader must be 12 bytes");

inline std::vector<uint8_t> serialize_kdk_packet(uint16_t cmd, uint16_t arg1, const std::string& payload) {
    KdkHeader hdr{};
    hdr.magic = KDK1_MAGIC;
    hdr.cmd = cmd;
    hdr.arg1 = arg1;
    hdr.payloadLen = static_cast<uint32_t>(std::min<size_t>(payload.size(), 65536));
    std::vector<uint8_t> buf(sizeof(KdkHeader) + hdr.payloadLen);
    std::memcpy(buf.data(), &hdr, sizeof(KdkHeader));
    if (hdr.payloadLen > 0) {
        std::memcpy(buf.data() + sizeof(KdkHeader), payload.data(), hdr.payloadLen);
    }
    return buf;
}

inline bool parse_kdk_header(const uint8_t* bytes, size_t len, KdkHeader& outHdr) {
    if (!bytes || len < sizeof(KdkHeader)) return false;
    std::memcpy(&outHdr, bytes, sizeof(KdkHeader));
    if (outHdr.magic != KDK1_MAGIC) return false;
    if (outHdr.payloadLen > 65536u) return false;
    return true;
}

inline bool test_kdk_protocol_roundtrip() {
    const std::string sample = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9EIME\xF0\x9F\x8E\xAE";
    auto pkt = serialize_kdk_packet(KDK_CMD_COMMIT_TEXT, KDK_ACT_PASTE | KDK_MOD_CTRL, sample);
    if (pkt.size() != sizeof(KdkHeader) + sample.size()) return false;
    KdkHeader hdr{};
    if (!parse_kdk_header(pkt.data(), pkt.size(), hdr)) return false;
    if (hdr.magic != KDK1_MAGIC || hdr.cmd != KDK_CMD_COMMIT_TEXT) return false;
    if (hdr.arg1 != (KDK_ACT_PASTE | KDK_MOD_CTRL) || hdr.payloadLen != sample.size()) return false;
    std::string decoded(reinterpret_cast<const char*>(pkt.data() + sizeof(KdkHeader)), hdr.payloadLen);
    if (decoded != sample) return false;

    auto edPkt = serialize_kdk_packet(KDK_CMD_EDITOR_STATE, KDK_EDITOR_FLAG_ACTIVE | KDK_EDITOR_FLAG_EXTERNAL_WINDOW | KDK_EDITOR_FLAG_REMOTE_STREAM, "");
    if (edPkt.size() != sizeof(KdkHeader)) return false;
    KdkHeader edHdr{};
    if (!parse_kdk_header(edPkt.data(), edPkt.size(), edHdr)) return false;
    if (edHdr.cmd != KDK_CMD_EDITOR_STATE ||
        edHdr.arg1 != (KDK_EDITOR_FLAG_ACTIVE | KDK_EDITOR_FLAG_EXTERNAL_WINDOW | KDK_EDITOR_FLAG_REMOTE_STREAM) ||
        edHdr.payloadLen != 0) {
        return false;
    }
    const std::string rawSc("\x1A\x00", 2);
    auto rkPkt = serialize_kdk_packet(KDK_CMD_RAW_KEY, 0x01C0u, rawSc);
    KdkHeader rkHdr{};
    if (!parse_kdk_header(rkPkt.data(), rkPkt.size(), rkHdr)) return false;
    if (rkHdr.cmd != KDK_CMD_RAW_KEY || rkHdr.arg1 != 0x01C0u || rkHdr.payloadLen != 2 ||
        static_cast<uint8_t>(rkPkt[sizeof(KdkHeader)]) != 0x1Au) {
        return false;
    }
    auto ccPkt = serialize_kdk_packet(KDK_CMD_CLIPBOARD_CHANGED, 0, "image:0123456789abcdef");
    KdkHeader ccHdr{};
    if (!parse_kdk_header(ccPkt.data(), ccPkt.size(), ccHdr)) return false;
    if (ccHdr.cmd != KDK_CMD_CLIPBOARD_CHANGED || ccHdr.payloadLen != 22) return false;
    auto sumPkt = serialize_kdk_packet(KDK_CMD_SUMMON_LAUNCHER, 0, "");
    KdkHeader sumHdr{};
    if (!parse_kdk_header(sumPkt.data(), sumPkt.size(), sumHdr)) return false;
    return sumHdr.cmd == KDK_CMD_SUMMON_LAUNCHER && sumHdr.payloadLen == 0;
}

class PcKeyboardBridgeSession {
public:
    static constexpr UINT WM_BRIDGE_HOST_STOP      = WM_APP + 1;
    static constexpr UINT WM_BRIDGE_EDITOR_CHANGED = WM_APP + 3;
    static constexpr UINT WM_BRIDGE_CLIP_CHANGED   = WM_APP + 6;

    static void set_host_gui_window(HWND guiHwnd, HWND stopBtnHwnd, UINT notifyMsg) {
        host_gui_hwnd().store(guiHwnd, std::memory_order_relaxed);
        host_gui_stop_btn().store(stopBtnHwnd, std::memory_order_relaxed);
        std::lock_guard<std::mutex> lk(active_mutex());
        host_gui_notify_msg() = notifyMsg;
    }

    static void notify_host_gui() {
        HWND guiHw = host_gui_hwnd().load(std::memory_order_relaxed);
        UINT msg = 0;
        {
            std::lock_guard<std::mutex> lk(active_mutex());
            msg = host_gui_notify_msg();
        }
        if (guiHw && msg != 0 && IsWindow(guiHw)) {
            PostMessageW(guiHw, msg, 0, 0);
        }
    }

    static bool is_session_active(bool* outUhidActive = nullptr) {
        std::lock_guard<std::mutex> lk(active_mutex());
        std::atomic<bool>* p = active_alive_ptr();
        bool active = (p != nullptr && p->load());
        if (outUhidActive) {
            *outUhidActive = active && active_uhid_flag().load();
        }
        return active;
    }

    static void request_stop_from_host() {
        HWND hw = nullptr;
        {
            std::lock_guard<std::mutex> lk(active_mutex());
            hw = active_hwnd();
        }
        if (hw && IsWindow(hw)) {
            PostMessageW(hw, WM_BRIDGE_HOST_STOP, 0, 0);
        }
    }

    static void get_relay_labels(const std::string& lang, bool uhidOn, const wchar_t*& outLabel, const wchar_t*& outStopBtn) {
        bool isJa = (lang == "ja");
        outLabel = uhidOn
            ? (isJa
                ? L"XR \u3078\u30DE\u30A6\u30B9\u30FB\u30AD\u30FC\u8EE2\u9001\u4E2D (Ctrl+Alt+K \u3067\u7D42\u4E86)"
                : L"Mouse & KB -> XR Active (Ctrl+Alt+K to stop)")
            : (isJa
                ? L"XR \u3078\u30AD\u30FC\u30DC\u30FC\u30C9\u5165\u529B\u4E2D (Ctrl+Alt+K \u3067\u7D42\u4E86)"
                : L"Typing to XR (Ctrl+Alt+K to stop)");
        outStopBtn = isJa ? L"\u505C\u6B62" : L"Stop";
    }

    static void notify_stream_focus_changed() {
        std::lock_guard<std::mutex> lk(active_mutex());
        HWND hw = active_hwnd();
        if (hw && IsWindow(hw)) {
            PostMessageW(hw, WM_BRIDGE_EDITOR_CHANGED, 0, 0);
        }
    }

    static void notify_local_clipboard_changed() {
        std::lock_guard<std::mutex> lk(active_mutex());
        HWND hw = active_hwnd();
        if (hw && IsWindow(hw)) {
            PostMessageW(hw, WM_BRIDGE_CLIP_CHANGED, 0, 0);
        }
    }

    static void run(
        SOCKET s,
        const std::string& clientIp,
        const std::string& uiLang,
        std::atomic<bool>& serverStop,
        std::function<bool()> isStreamFocusedFn = nullptr,
        const std::string& adbPath = "",
        std::function<void()> onExternalXrFocusFn = nullptr,
        int clientAdbPort = 0
    ) {
        std::atomic<bool> sessionAlive{ true };
        {
            std::lock_guard<std::mutex> lk(active_mutex());
            if (active_alive_ptr()) {
                active_alive_ptr()->store(false);
            }
            if (active_hwnd()) {
                PostMessageW(active_hwnd(), WM_CLOSE, 0, 0);
            }
            active_alive_ptr() = &sessionAlive;
        }

        int noDelay = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));

        const char* okHdr = "HTTP/1.1 200 OK\r\nContent-Type: application/x-desk2xr-kb\r\nCache-Control: no-cache\r\n\r\n";
        int hdrLen = static_cast<int>(std::strlen(okHdr));
        int sent = 0;
        while (sent < hdrLen) {
            int n = send(s, okHdr + sent, hdrLen - sent, 0);
            if (n <= 0) {
                clear_active_if(&sessionAlive);
                return;
            }
            sent += n;
        }

        DESK2XR_LOG_INFO("[kb_bridge] Session started (%s)", clientIp.c_str());

        SessionCtx ctx(s, clientIp, uiLang, sessionAlive, serverStop, std::move(isStreamFocusedFn), adbPath, std::move(onExternalXrFocusFn), clientAdbPort);
        ctx.run_loop();

        clear_active_if(&sessionAlive);
        DESK2XR_LOG_INFO("[kb_bridge] Session ended (%s)", clientIp.c_str());
    }

private:
    static std::mutex& active_mutex() {
        static std::mutex m;
        return m;
    }
    static std::atomic<bool>*& active_alive_ptr() {
        static std::atomic<bool>* p = nullptr;
        return p;
    }
    static HWND& active_hwnd() {
        static HWND hw = nullptr;
        return hw;
    }
    static std::atomic<bool>& active_uhid_flag() {
        static std::atomic<bool> f{ false };
        return f;
    }
    static std::atomic<HWND>& host_gui_hwnd() {
        static std::atomic<HWND> hw{ nullptr };
        return hw;
    }
    static std::atomic<HWND>& host_gui_stop_btn() {
        static std::atomic<HWND> hw{ nullptr };
        return hw;
    }
    static UINT& host_gui_notify_msg() {
        static UINT msg = 0;
        return msg;
    }
    static void clear_active_if(std::atomic<bool>* ptr) {
        HWND guiHw = host_gui_hwnd().load(std::memory_order_relaxed);
        UINT msg = 0;
        bool cleared = false;
        {
            std::lock_guard<std::mutex> lk(active_mutex());
            if (active_alive_ptr() == ptr) {
                active_alive_ptr() = nullptr;
                active_hwnd() = nullptr;
                active_uhid_flag().store(false);
                cleared = true;
            }
            msg = host_gui_notify_msg();
        }
        if (cleared && guiHw && msg != 0 && IsWindow(guiHw)) {
            PostMessageW(guiHw, msg, 0, 0);
        }
    }

    struct SessionCtx {
        SOCKET sock;
        std::string clientIp;
        std::string lang;
        std::atomic<bool>& alive;
        std::atomic<bool>& serverStop;
        std::function<bool()> isStreamFocusedFn;
        std::string adbPath;
        std::function<void()> onExternalXrFocusFn;
        int clientAdbPort = 0;
        std::mutex sendMtx;
        std::atomic<int64_t> lastClientActivityMs{ now_ms() };
        std::atomic<bool> xrEditorActive{ false };
        std::atomic<bool> xrRemoteStreamFocused{ false };
        std::atomic<uint8_t> hookModMask{ 0 };
        HWND hwnd = nullptr;
        HWND prevFg = nullptr;
        HWND prevNonSelfFg = nullptr;
        HHOOK hook = nullptr;
        HHOOK mouseHook = nullptr;
        bool rawMouseRegistered = false;
        bool isImeComposing = false;
        bool hadCompStr = false;
        wchar_t pendingHighSurrogate = 0;
        uint8_t mouseButtonsMask = 0;
        int wheelAccum = 0;
        int hwheelAccum = 0;
        int dragDeltaDx = 0;
        int dragDeltaDy = 0;
        int64_t lastDragDeltaMs = 0;
        UhidAdbBridge uhid;
        bool uhidActive = false;
        bool isJis106Keyboard = is_jis_106_keyboard_driver();
        std::array<int64_t, 256> lastRawTapMsByScan{};
        std::thread readerThread;

        static constexpr UINT WM_HOST_STOP       = WM_BRIDGE_HOST_STOP;
        static constexpr UINT WM_RECLAIM_FOCUS   = WM_APP + 2;
        static constexpr UINT WM_EDITOR_CHANGED  = WM_BRIDGE_EDITOR_CHANGED;
        static constexpr UINT WM_SEND_RAW_KEY    = WM_APP + 4;
        static constexpr UINT WM_SUMMON_LAUNCHER = WM_APP + 5;
        static constexpr WPARAM RAW_KEY_DOWN_FLAG = 0x10000u;
        static constexpr WPARAM RAW_KEY_EXT_FLAG  = 0x20000u;
        static constexpr WPARAM RAW_KEY_TAP_FLAG  = 0x40000u;
        static constexpr UINT_PTR TIMER_ID       = 101;

        SessionCtx(
            SOCKET s,
            const std::string& ip,
            const std::string& l,
            std::atomic<bool>& a,
            std::atomic<bool>& ss,
            std::function<bool()> focusFn,
            const std::string& adb,
            std::function<void()> extFocusFn = nullptr,
            int adbPort = 0
        ) : sock(s), clientIp(ip), lang(l), alive(a), serverStop(ss),
            isStreamFocusedFn(std::move(focusFn)), adbPath(adb),
            onExternalXrFocusFn(std::move(extFocusFn)), clientAdbPort(adbPort) {}

        static int64_t now_ms() {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()
            ).count();
        }

        static SessionCtx*& hook_ctx() {
            static SessionCtx* c = nullptr;
            return c;
        }

        static std::string utf16_to_utf8(const wchar_t* ws, int wlen) {
            if (!ws || wlen <= 0) return {};
            int ulen = WideCharToMultiByte(CP_UTF8, 0, ws, wlen, nullptr, 0, nullptr, nullptr);
            if (ulen <= 0) return {};
            std::string out(static_cast<size_t>(ulen), '\0');
            WideCharToMultiByte(CP_UTF8, 0, ws, wlen, out.data(), ulen, nullptr, nullptr);
            return out;
        }

        static bool is_modifier_vk(DWORD vk) {
            return vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
                   vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
                   vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
                   vk == VK_LWIN || vk == VK_RWIN || vk == VK_CAPITAL ||
                   vk == VK_NUMLOCK || vk == VK_SCROLL;
        }

        static uint16_t current_mod_flags() {
            uint16_t m = 0;
            if (GetKeyState(VK_SHIFT) & 0x8000) m |= KDK_MOD_SHIFT;
            if (GetKeyState(VK_CONTROL) & 0x8000) m |= KDK_MOD_CTRL;
            if (GetKeyState(VK_MENU) & 0x8000) m |= KDK_MOD_ALT;
            return m;
        }

        static uint16_t map_nav_vk(WPARAM vk) {
            switch (vk) {
                case VK_BACK:   return KDK_ACT_BACKSPACE;
                case VK_DELETE: return KDK_ACT_DELETE;
                case VK_RETURN: return KDK_ACT_ENTER;
                case VK_TAB:    return KDK_ACT_TAB;
                case VK_ESCAPE: return KDK_ACT_ESCAPE;
                case VK_LEFT:   return KDK_ACT_LEFT;
                case VK_RIGHT:  return KDK_ACT_RIGHT;
                case VK_UP:     return KDK_ACT_UP;
                case VK_DOWN:   return KDK_ACT_DOWN;
                case VK_HOME:   return KDK_ACT_HOME;
                case VK_END:    return KDK_ACT_END;
                case VK_PRIOR:  return KDK_ACT_PAGE_UP;
                case VK_NEXT:   return KDK_ACT_PAGE_DOWN;
                default:        return 0;
            }
        }

        bool send_packet(uint16_t cmd, uint16_t arg1 = 0, const std::string& payload = {}) {
            auto pkt = serialize_kdk_packet(cmd, arg1, payload);
            std::lock_guard<std::mutex> lk(sendMtx);
            size_t off = 0;
            while (off < pkt.size()) {
                int n = send(sock, reinterpret_cast<const char*>(pkt.data() + off),
                             static_cast<int>(pkt.size() - off), 0);
                if (n <= 0) {
                    alive.store(false);
                    return false;
                }
                off += static_cast<size_t>(n);
            }
            return true;
        }

        void flush_drag_delta(uint8_t btnMask) {
            if (dragDeltaDx == 0 && dragDeltaDy == 0) return;
            int16_t sdx = static_cast<int16_t>(std::clamp(dragDeltaDx, -32767, 32767));
            int16_t sdy = static_cast<int16_t>(std::clamp(dragDeltaDy, -32767, 32767));
            dragDeltaDx = 0;
            dragDeltaDy = 0;
            lastDragDeltaMs = now_ms();
            char dbuf[4] = {
                static_cast<char>(static_cast<uint16_t>(sdx) & 0xFFu),
                static_cast<char>((static_cast<uint16_t>(sdx) >> 8) & 0xFFu),
                static_cast<char>(static_cast<uint16_t>(sdy) & 0xFFu),
                static_cast<char>((static_cast<uint16_t>(sdy) >> 8) & 0xFFu)
            };
            send_packet(KDK_CMD_RAW_MOUSE_DELTA, btnMask, std::string(dbuf, 4));
        }

        static bool recv_exact_sock(SOCKET s, void* buf, size_t len) {
            uint8_t* p = static_cast<uint8_t*>(buf);
            size_t off = 0;
            while (off < len) {
                int n = recv(s, reinterpret_cast<char*>(p + off), static_cast<int>(len - off), 0);
                if (n <= 0) return false;
                off += static_cast<size_t>(n);
            }
            return true;
        }

        static LRESULT CALLBACK LowLevelKbProc(int nCode, WPARAM wp, LPARAM lp) {
            SessionCtx* ctx = hook_ctx();
            if (nCode == HC_ACTION && ctx && ctx->alive.load()) {
                const KBDLLHOOKSTRUCT* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
                if ((kb->flags & LLKHF_INJECTED) != 0) {
                    return CallNextHookEx(nullptr, nCode, wp, lp);
                }
                bool isDown = (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN);
                bool isUp = (wp == WM_KEYUP || wp == WM_SYSKEYUP);
                if (isDown || isUp) {
                    uint8_t bit = 0;
                    if (kb->vkCode == VK_LSHIFT) bit = 0x01;
                    else if (kb->vkCode == VK_RSHIFT) bit = 0x02;
                    else if (kb->vkCode == VK_SHIFT) bit = 0x03;
                    else if (kb->vkCode == VK_LCONTROL) bit = 0x04;
                    else if (kb->vkCode == VK_RCONTROL) bit = 0x08;
                    else if (kb->vkCode == VK_CONTROL) bit = 0x0C;
                    else if (kb->vkCode == VK_LMENU) bit = 0x10;
                    else if (kb->vkCode == VK_RMENU) bit = 0x20;
                    else if (kb->vkCode == VK_MENU) bit = 0x30;
                    if (bit != 0) {
                        uint8_t cur = ctx->hookModMask.load(std::memory_order_relaxed);
                        uint8_t next = isDown ? static_cast<uint8_t>(cur | bit) : static_cast<uint8_t>(cur & ~bit);
                        ctx->hookModMask.store(next, std::memory_order_relaxed);
                    }
                }
                if (isDown) {
                    uint8_t mods = ctx->hookModMask.load(std::memory_order_relaxed);
                    bool ctrl = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) || ((mods & 0x0Cu) != 0);
                    bool alt = ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) || ((mods & 0x30u) != 0);
                    bool shift = ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) || ((mods & 0x03u) != 0);
                    if (kb->vkCode == 'K' && ctrl && alt) {
                        if (ctx->hwnd) PostMessageW(ctx->hwnd, WM_HOST_STOP, 0, 0);
                        return 1;
                    }
                    if (kb->vkCode == VK_HOME && ctrl && alt && shift) {
                        if (ctx->hwnd) PostMessageW(ctx->hwnd, WM_SUMMON_LAUNCHER, 0, 0);
                        return 1;
                    }
                }

                bool streamFocused = (ctx->isStreamFocusedFn && ctx->isStreamFocusedFn());
                if (streamFocused) {
                    return CallNextHookEx(nullptr, nCode, wp, lp);
                }

                if (ctx->xrRemoteStreamFocused.load()) {
                    if (isDown || isUp) {
                        uint32_t vk = kb->vkCode & 0xFFu;
                        uint32_t sc = kb->scanCode & 0xFFu;
                        bool ext = normalize_ps2_scancode_extended(
                            static_cast<uint16_t>(vk),
                            static_cast<uint16_t>(sc),
                            (kb->flags & LLKHF_EXTENDED) != 0
                        );
                        if (is_jis_nls_nonbreak_key(vk, sc, ctx->isJis106Keyboard)) {
                            if (isUp) {
                                return 1;
                            }
                            WPARAM packedTap = static_cast<WPARAM>(
                                vk | (sc << 8) | RAW_KEY_DOWN_FLAG | RAW_KEY_TAP_FLAG | (ext ? RAW_KEY_EXT_FLAG : 0u)
                            );
                            if (ctx->hwnd) {
                                PostMessageW(ctx->hwnd, WM_SEND_RAW_KEY, packedTap, 0);
                            }
                            return 1;
                        }
                        WPARAM packed = static_cast<WPARAM>(
                            vk | (sc << 8) | (isDown ? RAW_KEY_DOWN_FLAG : 0u) | (ext ? RAW_KEY_EXT_FLAG : 0u)
                        );
                        if (ctx->hwnd) {
                            PostMessageW(ctx->hwnd, WM_SEND_RAW_KEY, packed, 0);
                        }
                        return 1;
                    }
                }

                bool editorActive = ctx->xrEditorActive.load();
                bool uhidOn = ctx->uhid.is_connected();
                if (editorActive || !uhidOn) {
                    if (isDown && ctx->hwnd && GetForegroundWindow() != ctx->hwnd && !is_modifier_vk(kb->vkCode)) {
                        PostMessageW(ctx->hwnd, WM_RECLAIM_FOCUS, static_cast<WPARAM>(kb->vkCode), 0);
                        return 1;
                    }
                    return CallNextHookEx(nullptr, nCode, wp, lp);
                }

                if (isDown || isUp) {
                    ctx->uhid.set_keyboard_key(kb->vkCode, isDown, kb->scanCode);
                    return 1;
                }
            }
            return CallNextHookEx(nullptr, nCode, wp, lp);
        }

        static LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wp, LPARAM lp) {
            SessionCtx* ctx = hook_ctx();
            if (nCode == HC_ACTION && ctx && ctx->alive.load() && ctx->uhid.is_connected()) {
                const MSLLHOOKSTRUCT* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
                if ((ms->flags & (LLMHF_INJECTED | LLMHF_LOWER_IL_INJECTED)) != 0) {
                    return CallNextHookEx(nullptr, nCode, wp, lp);
                }
                if (wp == WM_LBUTTONDOWN || wp == WM_LBUTTONUP) {
                    HWND stopBtn = host_gui_stop_btn().load(std::memory_order_relaxed);
                    HWND guiWnd = host_gui_hwnd().load(std::memory_order_relaxed);
                    if (stopBtn && IsWindow(stopBtn) && IsWindowVisible(stopBtn) &&
                        (!guiWnd || !IsIconic(guiWnd))) {
                        RECT sr{};
                        if (GetWindowRect(stopBtn, &sr) && PtInRect(&sr, ms->pt)) {
                            return CallNextHookEx(nullptr, nCode, wp, lp);
                        }
                    }
                }
                return 1;
            }
            return CallNextHookEx(nullptr, nCode, wp, lp);
        }

        void claim_foreground_focus() {
            if (!hwnd || !IsWindow(hwnd)) return;
            INPUT inp{};
            inp.type = INPUT_KEYBOARD;
            inp.ki.wVk = 0xFC;
            inp.ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput(1, &inp, sizeof(INPUT));
            SetForegroundWindow(hwnd);
            SetFocus(hwnd);
        }

        void handle_ime_composition(LPARAM lParam) {
            HIMC hImc = ImmGetContext(hwnd);
            if (!hImc) return;
            if (lParam & GCS_RESULTSTR) {
                LONG bytes = ImmGetCompositionStringW(hImc, GCS_RESULTSTR, nullptr, 0);
                if (bytes > 0) {
                    std::wstring ws(static_cast<size_t>(bytes) / sizeof(wchar_t), L'\0');
                    LONG copied = ImmGetCompositionStringW(hImc, GCS_RESULTSTR, ws.data(), bytes);
                    if (copied > 0) {
                        int wcharCount = static_cast<int>(copied / sizeof(wchar_t));
                        std::string utf8 = utf16_to_utf8(ws.data(), wcharCount);
                        if (!utf8.empty()) {
                            send_packet(KDK_CMD_COMMIT_TEXT, 0, utf8);
                            hadCompStr = false;
                        }
                    }
                }
            }
            if (lParam & GCS_COMPSTR) {
                LONG bytes = ImmGetCompositionStringW(hImc, GCS_COMPSTR, nullptr, 0);
                std::string utf8;
                if (bytes > 0) {
                    std::wstring ws(static_cast<size_t>(bytes) / sizeof(wchar_t), L'\0');
                    LONG copied = ImmGetCompositionStringW(hImc, GCS_COMPSTR, ws.data(), bytes);
                    if (copied > 0) {
                        int wcharCount = static_cast<int>(copied / sizeof(wchar_t));
                        utf8 = utf16_to_utf8(ws.data(), wcharCount);
                    }
                }
                if (!utf8.empty()) {
                    send_packet(KDK_CMD_COMPOSING_TEXT, 0, utf8);
                    hadCompStr = true;
                } else if (hadCompStr) {
                    send_packet(KDK_CMD_COMPOSING_TEXT, 0, "");
                    hadCompStr = false;
                }
            }
            ImmReleaseContext(hwnd, hImc);
        }

        static LRESULT CALLBACK CaptureWndProc(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
            if (msg == WM_NCCREATE) {
                auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
                SetWindowLongPtrW(hw, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
                return DefWindowProcW(hw, msg, wp, lp);
            }
            auto* self = reinterpret_cast<SessionCtx*>(GetWindowLongPtrW(hw, GWLP_USERDATA));
            if (!self) return DefWindowProcW(hw, msg, wp, lp);

            switch (msg) {
                case WM_ERASEBKGND:
                    return 1;

                case WM_PAINT: {
                    PAINTSTRUCT ps{};
                    BeginPaint(hw, &ps);
                    EndPaint(hw, &ps);
                    return 0;
                }

                case WM_HOST_STOP:
                    self->uhid.release_keyboard();
                    self->send_packet(KDK_CMD_HOST_STOPPED);
                    self->alive.store(false);
                    DestroyWindow(hw);
                    return 0;

                case WM_INPUT: {
                    if (!self->uhid.is_connected()) return 0;
                    UINT sz = 0;
                    GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, nullptr, &sz, sizeof(RAWINPUTHEADER));
                    if (sz == 0 || sz > 4096) return 0;
                    std::vector<uint8_t> buf(sz);
                    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, buf.data(), &sz, sizeof(RAWINPUTHEADER)) != sz) {
                        return 0;
                    }
                    const RAWINPUT* raw = reinterpret_cast<const RAWINPUT*>(buf.data());
                    if (raw->header.dwType != RIM_TYPEMOUSE || raw->header.hDevice == nullptr) {
                        return 0;
                    }
                    const RAWMOUSE& rm = raw->data.mouse;
                    USHORT bf = rm.usButtonFlags;
                    uint8_t prevMask = self->mouseButtonsMask;
                    uint8_t mask = prevMask;
                    if (bf & RI_MOUSE_LEFT_BUTTON_DOWN)   mask |= 0x01;
                    if (bf & RI_MOUSE_LEFT_BUTTON_UP)     mask &= static_cast<uint8_t>(~0x01);
                    if (bf & RI_MOUSE_RIGHT_BUTTON_DOWN)  mask |= 0x02;
                    if (bf & RI_MOUSE_RIGHT_BUTTON_UP)    mask &= static_cast<uint8_t>(~0x02);
                    if (bf & RI_MOUSE_MIDDLE_BUTTON_DOWN) mask |= 0x04;
                    if (bf & RI_MOUSE_MIDDLE_BUTTON_UP)   mask &= static_cast<uint8_t>(~0x04);
                    if (bf & RI_MOUSE_BUTTON_4_DOWN)      mask |= 0x08;
                    if (bf & RI_MOUSE_BUTTON_4_UP)        mask &= static_cast<uint8_t>(~0x08);
                    if (bf & RI_MOUSE_BUTTON_5_DOWN)      mask |= 0x10;
                    if (bf & RI_MOUSE_BUTTON_5_UP)        mask &= static_cast<uint8_t>(~0x10);
                    if (mask != self->mouseButtonsMask) {
                        self->mouseButtonsMask = mask;
                        self->uhid.set_mouse_buttons(mask);
                    }
                    int dx = 0, dy = 0;
                    if ((rm.usFlags & MOUSE_MOVE_ABSOLUTE) == 0) {
                        dx = static_cast<int>(rm.lLastX);
                        dy = static_cast<int>(rm.lLastY);
                    }
                    int wSteps = 0, hwSteps = 0;
                    if (bf & RI_MOUSE_WHEEL) {
                        self->wheelAccum += static_cast<SHORT>(rm.usButtonData);
                        wSteps = self->wheelAccum / 120;
                        self->wheelAccum %= 120;
                    }
                    if (bf & RI_MOUSE_HWHEEL) {
                        self->hwheelAccum += static_cast<SHORT>(rm.usButtonData);
                        hwSteps = self->hwheelAccum / 120;
                        self->hwheelAccum %= 120;
                    }
                    if (dx != 0 || dy != 0 || wSteps != 0 || hwSteps != 0) {
                        self->uhid.push_mouse_delta(dx, dy, wSteps, hwSteps);
                    }
                    if ((mask & 0x07u) != 0) {
                        if (dx != 0 || dy != 0) {
                            self->dragDeltaDx += dx;
                            self->dragDeltaDy += dy;
                            if (now_ms() - self->lastDragDeltaMs >= 8) {
                                self->flush_drag_delta(mask);
                            }
                        }
                    } else if ((prevMask & 0x07u) != 0) {
                        self->flush_drag_delta(prevMask);
                        self->dragDeltaDx = 0;
                        self->dragDeltaDy = 0;
                    }
                    return 0;
                }

                case WM_SEND_RAW_KEY: {
                    uint16_t vk = static_cast<uint16_t>(wp & 0xFFu);
                    uint16_t sc = static_cast<uint16_t>((wp >> 8) & 0xFFu);
                    bool isDown = (wp & RAW_KEY_DOWN_FLAG) != 0;
                    bool isExt = (wp & RAW_KEY_EXT_FLAG) != 0;
                    bool isTap = (wp & RAW_KEY_TAP_FLAG) != 0;
                    char scBuf[2] = { static_cast<char>(sc & 0xFFu), static_cast<char>((sc >> 8) & 0xFFu) };
                    if (isTap) {
                        int64_t nowMs = now_ms();
                        int64_t& lastTap = self->lastRawTapMsByScan[sc & 0xFFu];
                        if (lastTap > 0 && (nowMs - lastTap) < 120) {
                            return 0;
                        }
                        lastTap = nowMs;
                        if (HostLogger::instance().should_log_throttled("kb_raw_ime", 1000)) {
                            DESK2XR_LOG_INFO("[kb] raw ime tap vk=0x%02X sc=0x%02X", vk, sc);
                        }
                        uint16_t argDown = static_cast<uint16_t>(vk | 0x0100u | (isExt ? 0x0200u : 0u));
                        uint16_t argUp   = static_cast<uint16_t>(vk | (isExt ? 0x0200u : 0u));
                        self->send_packet(KDK_CMD_RAW_KEY, argDown, std::string(scBuf, 2));
                        self->send_packet(KDK_CMD_RAW_KEY, argUp, std::string(scBuf, 2));
                        return 0;
                    }
                    if (is_jis_toggle_tap_vk(vk) || vk == VK_CAPITAL) {
                        if (HostLogger::instance().should_log_throttled("kb_raw_ime", 1000)) {
                            DESK2XR_LOG_INFO("[kb] raw ime key vk=0x%02X sc=0x%02X down=%d", vk, sc, isDown ? 1 : 0);
                        }
                    }
                    uint16_t arg1 = static_cast<uint16_t>(vk | (isDown ? 0x0100u : 0u) | (isExt ? 0x0200u : 0u));
                    self->send_packet(KDK_CMD_RAW_KEY, arg1, std::string(scBuf, 2));
                    return 0;
                }

                case WM_SUMMON_LAUNCHER: {
                    self->uhid.release_keyboard();
                    self->send_packet(KDK_CMD_SUMMON_LAUNCHER);
                    return 0;
                }

                case WM_RECLAIM_FOCUS:
                    self->claim_foreground_focus();
                    if (uint16_t act = map_nav_vk(wp)) {
                        self->send_packet(KDK_CMD_KEY_ACTION, act | current_mod_flags());
                    }
                    return 0;

                case WM_EDITOR_CHANGED: {
                    bool streamFocused = (self->isStreamFocusedFn && self->isStreamFocusedFn());
                    if (self->xrRemoteStreamFocused.load()) {
                        self->uhid.release_keyboard();
                        if (GetForegroundWindow() == hw && self->prevNonSelfFg && IsWindow(self->prevNonSelfFg)) {
                            SetForegroundWindow(self->prevNonSelfFg);
                        }
                    } else if (!streamFocused && (self->xrEditorActive.load() || !self->uhid.is_connected())) {
                        self->uhid.release_keyboard();
                        self->claim_foreground_focus();
                    } else if (GetForegroundWindow() == hw && self->prevNonSelfFg && IsWindow(self->prevNonSelfFg)) {
                        SetForegroundWindow(self->prevNonSelfFg);
                    }
                    return 0;
                }

                case WM_BRIDGE_CLIP_CHANGED: {
                    auto snap = ClipboardWatcher::instance().snapshot();
                    if (!snap.hash.empty() && snap.kind != "none") {
                        self->send_packet(KDK_CMD_CLIPBOARD_CHANGED, 0, snap.kind + ":" + snap.hash);
                    }
                    return 0;
                }

                case WM_IME_STARTCOMPOSITION:
                    self->isImeComposing = true;
                    return 0;

                case WM_IME_COMPOSITION:
                    self->handle_ime_composition(lp);
                    return 0;

                case WM_IME_ENDCOMPOSITION:
                    self->isImeComposing = false;
                    if (self->hadCompStr) {
                        self->send_packet(KDK_CMD_COMPOSING_TEXT, 0, "");
                        self->hadCompStr = false;
                    }
                    return 0;

                case WM_IME_CHAR:
                    return 0;

                case WM_KEYDOWN:
                case WM_SYSKEYDOWN: {
                    if (wp == VK_PROCESSKEY || self->isImeComposing) {
                        return DefWindowProcW(hw, msg, wp, lp);
                    }
                    uint16_t mods = current_mod_flags();
                    bool ctrl = (mods & KDK_MOD_CTRL) != 0;
                    bool alt = (mods & KDK_MOD_ALT) != 0;
                    bool shift = (mods & KDK_MOD_SHIFT) != 0;
                    if (ctrl && !alt) {
                        if (wp == 'A') { self->send_packet(KDK_CMD_KEY_ACTION, KDK_ACT_SELECT_ALL | mods); return 0; }
                        if (wp == 'C') { self->send_packet(KDK_CMD_KEY_ACTION, KDK_ACT_COPY | mods); return 0; }
                        if (wp == 'X') { self->send_packet(KDK_CMD_KEY_ACTION, KDK_ACT_CUT | mods); return 0; }
                        if (wp == 'V') {
                            std::string clipText;
                            get_clipboard_utf8(clipText);
                            self->send_packet(KDK_CMD_KEY_ACTION, KDK_ACT_PASTE | mods, clipText);
                            return 0;
                        }
                        if (wp == 'Z') {
                            self->send_packet(KDK_CMD_KEY_ACTION, (shift ? KDK_ACT_REDO : KDK_ACT_UNDO) | mods);
                            return 0;
                        }
                        if (wp == 'Y') { self->send_packet(KDK_CMD_KEY_ACTION, KDK_ACT_REDO | mods); return 0; }
                    }
                    if (uint16_t act = map_nav_vk(wp)) {
                        self->send_packet(KDK_CMD_KEY_ACTION, act | mods);
                        return 0;
                    }
                    return DefWindowProcW(hw, msg, wp, lp);
                }

                case WM_CHAR: {
                    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                    bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
                    if (ctrl && !alt) return 0;
                    wchar_t ch = static_cast<wchar_t>(wp);
                    if (ch < 0x20 || ch == 0x7F) return 0;
                    if (IS_HIGH_SURROGATE(ch)) {
                        self->pendingHighSurrogate = ch;
                        return 0;
                    }
                    if (IS_LOW_SURROGATE(ch) && self->pendingHighSurrogate != 0) {
                        wchar_t pair[2] = { self->pendingHighSurrogate, ch };
                        self->pendingHighSurrogate = 0;
                        std::string utf8 = utf16_to_utf8(pair, 2);
                        if (!utf8.empty()) self->send_packet(KDK_CMD_COMMIT_TEXT, 0, utf8);
                        return 0;
                    }
                    self->pendingHighSurrogate = 0;
                    std::string utf8 = utf16_to_utf8(&ch, 1);
                    if (!utf8.empty()) self->send_packet(KDK_CMD_COMMIT_TEXT, 0, utf8);
                    return 0;
                }

                case WM_TIMER: {
                    if (wp == TIMER_ID) {
                        static thread_local int tick = 0;
                        tick++;
                        if (tick % 2 == 0) {
                            self->send_packet(KDK_CMD_HEARTBEAT);
                        }
                        HWND curFg = GetForegroundWindow();
                        if (curFg && curFg != hw && IsWindow(curFg)) {
                            self->prevNonSelfFg = curFg;
                        }
                        if (self->isStreamFocusedFn && self->isStreamFocusedFn()) {
                            self->uhid.release_keyboard();
                            if (curFg == hw && self->prevNonSelfFg && IsWindow(self->prevNonSelfFg)) {
                                SetForegroundWindow(self->prevNonSelfFg);
                            }
                        }
                        int64_t age = now_ms() - self->lastClientActivityMs.load();
                        if (!self->alive.load() || self->serverStop.load() || age > 6000) {
                            DestroyWindow(hw);
                        }
                    }
                    return 0;
                }

                case WM_CLOSE:
                    DestroyWindow(hw);
                    return 0;

                case WM_DESTROY:
                    KillTimer(hw, TIMER_ID);
                    PostQuitMessage(0);
                    return 0;
            }
            return DefWindowProcW(hw, msg, wp, lp);
        }

        void run_loop() {
            ScopedThreadQoS hookThreadQos(THREAD_PRIORITY_TIME_CRITICAL);
            readerThread = std::thread([this]() {
                uint8_t hdrBytes[sizeof(KdkHeader)]{};
                std::string payload;
                while (alive.load() && !serverStop.load()) {
                    if (!recv_exact_sock(sock, hdrBytes, sizeof(KdkHeader))) {
                        alive.store(false);
                        break;
                    }
                    KdkHeader hdr{};
                    if (!parse_kdk_header(hdrBytes, sizeof(KdkHeader), hdr)) {
                        alive.store(false);
                        break;
                    }
                    payload.clear();
                    if (hdr.payloadLen > 0) {
                        payload.resize(hdr.payloadLen);
                        if (!recv_exact_sock(sock, payload.data(), hdr.payloadLen)) {
                            alive.store(false);
                            break;
                        }
                    }
                    lastClientActivityMs.store(now_ms());
                    if (hdr.cmd == KDK_CMD_CLIENT_STOP) {
                        alive.store(false);
                        if (hwnd) PostMessageW(hwnd, WM_CLOSE, 0, 0);
                        break;
                    } else if (hdr.cmd == KDK_CMD_SET_PC_CLIPBOARD) {
                        if (!payload.empty()) {
                            set_clipboard_utf8(payload, false, false);
                        }
                    } else if (hdr.cmd == KDK_CMD_EDITOR_STATE) {
                        bool externalWin = (hdr.arg1 & KDK_EDITOR_FLAG_EXTERNAL_WINDOW) != 0;
                        bool remoteStream = (hdr.arg1 & KDK_EDITOR_FLAG_REMOTE_STREAM) != 0;
                        if (externalWin && onExternalXrFocusFn) {
                            onExternalXrFocusFn();
                        }
                        bool ed = (hdr.arg1 & KDK_EDITOR_FLAG_ACTIVE) != 0;
                        bool prev = xrEditorActive.exchange(ed);
                        bool prevRemote = xrRemoteStreamFocused.exchange(remoteStream);
                        if ((ed != prev || remoteStream != prevRemote || externalWin) && hwnd) {
                            PostMessageW(hwnd, WM_EDITOR_CHANGED, ed ? 1 : 0, 0);
                        }
                    }
                }
                if (hwnd) PostMessageW(hwnd, WM_CLOSE, 0, 0);
            });

            HINSTANCE hInst = GetModuleHandleW(nullptr);
            const wchar_t* clsName = L"Desk2XRImeCaptureWnd";
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = CaptureWndProc;
            wc.hInstance = hInst;
            wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
            wc.lpszClassName = clsName;
            RegisterClassExW(&wc);

            uhidActive = uhid.start(clientIp, adbPath, clientAdbPort);
            active_uhid_flag().store(uhidActive);
            std::thread imeInitThread([this]() {
                if (uhidActive) {
                    uhid.activate_desk2xr_ime(clientIp, adbPath);
                }
            });
            send_packet(KDK_CMD_BRIDGE_CAPS, static_cast<uint16_t>(0x01u | (uhidActive ? 0x02u : 0x00u)));

            prevFg = GetForegroundWindow();
            prevNonSelfFg = prevFg;
            hwnd = CreateWindowExW(
                WS_EX_TOOLWINDOW | WS_EX_LAYERED,
                clsName,
                L"Desk2XR PC Keyboard Bridge",
                WS_POPUP | WS_VISIBLE,
                0, 0, 1, 1,
                nullptr, nullptr, hInst, this
            );

            if (hwnd) {
                SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA);
                SetWindowDisplayAffinity(hwnd, 0x00000011 /* WDA_EXCLUDEFROMCAPTURE */);
                {
                    std::lock_guard<std::mutex> lk(active_mutex());
                    if (active_alive_ptr() == &alive) {
                        active_hwnd() = hwnd;
                    }
                }
                notify_host_gui();
                ImmAssociateContextEx(hwnd, nullptr, IACE_DEFAULT);
                if (!uhidActive) {
                    claim_foreground_focus();
                }
                hook_ctx() = this;
                hook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKbProc, hInst, 0);
                if (uhidActive) {
                    RAWINPUTDEVICE rid{};
                    rid.usUsagePage = 0x01;
                    rid.usUsage = 0x02;
                    rid.dwFlags = RIDEV_INPUTSINK;
                    rid.hwndTarget = hwnd;
                    rawMouseRegistered = (RegisterRawInputDevices(&rid, 1, sizeof(rid)) != FALSE);
                    mouseHook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, hInst, 0);
                }
                SetTimer(hwnd, TIMER_ID, 500, nullptr);

                MSG msg{};
                while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            }

            alive.store(false);
            if (mouseHook) {
                UnhookWindowsHookEx(mouseHook);
                mouseHook = nullptr;
            }
            if (rawMouseRegistered) {
                RAWINPUTDEVICE rid{};
                rid.usUsagePage = 0x01;
                rid.usUsage = 0x02;
                rid.dwFlags = RIDEV_REMOVE;
                rid.hwndTarget = nullptr;
                RegisterRawInputDevices(&rid, 1, sizeof(rid));
                rawMouseRegistered = false;
            }
            uhid.stop();
            if (imeInitThread.joinable()) {
                imeInitThread.join();
            }
            uhid.restore_previous_ime();
            if (hook) {
                UnhookWindowsHookEx(hook);
                hook = nullptr;
            }
            if (hook_ctx() == this) {
                hook_ctx() = nullptr;
            }
            if (hwnd && IsWindow(hwnd)) {
                DestroyWindow(hwnd);
            }
            hwnd = nullptr;
            shutdown(sock, SD_BOTH);
            if (readerThread.joinable()) {
                readerThread.join();
            }
            if (prevFg && IsWindow(prevFg)) {
                SetForegroundWindow(prevFg);
            }
        }
    };
};

} // namespace desk2xr
