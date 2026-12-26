#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "qos_win.hpp"
#include "logger_win.hpp"
#include "input.hpp"

namespace desk2xr {

inline void queue_uhid_wheel_delta(int& pending, int delta) {
    if (delta == 0) return;
    if ((delta > 0 && pending < 0) || (delta < 0 && pending > 0)) {
        pending = 0;
    }
    pending = std::clamp(pending + delta, -5, 5);
}

inline bool step_uhid_wheel_pacer(
    int& pendingWheel,
    int& pendingHwheel,
    uint64_t nowTickMs,
    uint64_t& lastSendTickMs,
    int& outW,
    int& outHw,
    uint64_t intervalMs = 45u
) {
    outW = 0;
    outHw = 0;
    if (pendingWheel == 0 && pendingHwheel == 0) return false;
    if (lastSendTickMs != 0 && (nowTickMs - lastSendTickMs) < intervalMs) return false;
    outW = (pendingWheel > 0) ? 1 : ((pendingWheel < 0) ? -1 : 0);
    outHw = (pendingHwheel > 0) ? 1 : ((pendingHwheel < 0) ? -1 : 0);
    pendingWheel -= outW;
    pendingHwheel -= outHw;
    lastSendTickMs = nowTickMs;
    return true;
}

inline uint8_t vk_to_hid_modifier(uint32_t vk) {
    switch (vk) {
        case VK_LCONTROL: return 0x01;
        case VK_LSHIFT:   return 0x02;
        case VK_LMENU:    return 0x04;
        case VK_LWIN:     return 0x08;
        case VK_RCONTROL: return 0x10;
        case VK_RSHIFT:   return 0x20;
        case VK_RMENU:    return 0x40;
        case VK_RWIN:     return 0x80;
        default:          return 0x00;
    }
}

inline uint8_t vk_to_hid_usage(uint32_t vk, uint32_t scanCode = 0) {
    if (vk >= 'A' && vk <= 'Z') {
        return static_cast<uint8_t>(0x04 + (vk - 'A'));
    }
    if (vk >= '1' && vk <= '9') {
        return static_cast<uint8_t>(0x1E + (vk - '1'));
    }
    if (vk == '0') return 0x27;
    if (vk >= VK_F1 && vk <= VK_F12) {
        return static_cast<uint8_t>(0x3A + (vk - VK_F1));
    }
    if (vk >= VK_NUMPAD1 && vk <= VK_NUMPAD9) {
        return static_cast<uint8_t>(0x59 + (vk - VK_NUMPAD1));
    }
    switch (vk) {
        case VK_RETURN:    return 0x28;
        case VK_ESCAPE:    return 0x29;
        case VK_BACK:      return 0x2A;
        case VK_TAB:       return 0x2B;
        case VK_SPACE:     return 0x2C;
        case VK_OEM_MINUS: return 0x2D;
        case VK_OEM_PLUS:  return 0x2E;
        case VK_OEM_4:     return 0x2F; // [
        case VK_OEM_6:     return 0x30; // ]
        case VK_OEM_5:     return (scanCode == 0x7Du) ? 0x89 : 0x31; // JIS Yen/Pipe vs US Backslash
        case VK_OEM_1:     return 0x33; // ; / JIS :
        case VK_OEM_7:     return 0x34; // ' / JIS ^
        case VK_OEM_3:     return (scanCode == 0x1Au) ? 0x67 : 0x35; // JIS @/` via Keypad= vs US Grave
        case VK_OEM_COMMA: return 0x36;
        case VK_OEM_PERIOD:return 0x37;
        case VK_OEM_2:     return 0x38; // /
        case VK_CAPITAL:   return 0x39;
        case VK_SNAPSHOT:  return 0x46;
        case VK_SCROLL:    return 0x47;
        case VK_PAUSE:     return 0x48;
        case VK_INSERT:    return 0x49;
        case VK_HOME:      return 0x4A;
        case VK_PRIOR:     return 0x4B; // PageUp
        case VK_DELETE:    return 0x4C;
        case VK_END:       return 0x4D;
        case VK_NEXT:      return 0x4E; // PageDown
        case VK_RIGHT:     return 0x4F;
        case VK_LEFT:      return 0x50;
        case VK_DOWN:      return 0x51;
        case VK_UP:        return 0x52;
        case VK_NUMLOCK:   return 0x53;
        case VK_DIVIDE:    return 0x54;
        case VK_MULTIPLY:  return 0x55;
        case VK_SUBTRACT:  return 0x56;
        case VK_ADD:       return 0x57;
        case VK_NUMPAD0:   return 0x62;
        case VK_DECIMAL:   return 0x63;
        case VK_APPS:      return 0x65;
        case VK_OEM_102:   return 0x87; // JIS Ro (backslash / underscore)
        case 0x15:         // VK_KANA
        case 0x16:         // VK_IME_ON
        case 0xF1:         // VK_DBE_KATAKANA
        case 0xF2:         return 0xB7; // Safe XR tunnel via KEYCODE_NUMPAD_RIGHT_PAREN (IME ON)
        case 0x1C:         return 0x8A; // VK_CONVERT (Henkan)
        case 0x1D:         return 0x8B; // VK_NONCONVERT (Muhenkan)
        case 0xF0:         // VK_DBE_ALPHANUMERIC (Eisu)
        case 0x1A:         return 0x85; // Safe XR tunnel via KEYCODE_NUMPAD_COMMA (IME OFF)
        case 0x19:         // VK_KANJI
        case 0xF3:         // VK_OEM_AUTO
        case 0xF4:         return 0xB6; // Safe XR tunnel via KEYCODE_NUMPAD_LEFT_PAREN (Hankaku/Zenkaku)
        default:           return 0x00;
    }
}

inline bool test_vk_to_hid_mapping() {
    if (vk_to_hid_usage('A') != 0x04 || vk_to_hid_usage('Z') != 0x1D) return false;
    if (vk_to_hid_usage('1') != 0x1E || vk_to_hid_usage('0') != 0x27) return false;
    if (vk_to_hid_usage(VK_RETURN) != 0x28 || vk_to_hid_usage(VK_SPACE) != 0x2C) return false;
    if (vk_to_hid_usage(VK_LEFT) != 0x50 || vk_to_hid_usage(VK_UP) != 0x52) return false;
    if (vk_to_hid_usage(VK_F1) != 0x3A || vk_to_hid_usage(VK_F12) != 0x45) return false;
    if (vk_to_hid_modifier(VK_LCONTROL) != 0x01 || vk_to_hid_modifier(VK_RSHIFT) != 0x20) return false;
    if (vk_to_hid_usage(0xF3) != 0xB6 || vk_to_hid_usage(0xF4) != 0xB6) return false;
    if (vk_to_hid_usage(0xF0) != 0x85 || vk_to_hid_usage(0x16) != 0xB7) return false;
    if (vk_to_hid_usage(VK_OEM_102) != 0x87) return false;
    if (vk_to_hid_usage(VK_OEM_3, 0x1A) != 0x67 || vk_to_hid_usage(VK_OEM_3, 0x29) != 0x35) return false;
    if (vk_to_hid_usage(VK_NUMPAD0) != 0x62 || vk_to_hid_usage(VK_NUMPAD9) != 0x61) return false;
    return true;
}

class UhidAdbBridge {
public:
    UhidAdbBridge() = default;
    ~UhidAdbBridge() { stop(); }

    UhidAdbBridge(const UhidAdbBridge&) = delete;
    UhidAdbBridge& operator=(const UhidAdbBridge&) = delete;

    bool start(const std::string& clientIp, const std::string& adbPathHint, int clientAdbPort = 0) {
        stop();
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_clientIp = clientIp;
            m_clientAdbPort = clientAdbPort;
            m_adbPath = adbPathHint.empty() ? find_adb_exe() : adbPathHint;
            m_pendingDx = 0;
            m_pendingDy = 0;
            m_pendingWheel = 0;
            m_pendingHwheel = 0;
            m_mouseButtons = 0;
            m_lastSentMouseButtons = 0;
            m_kbModifiers = 0;
            m_kbKeys.fill(0);
            m_mouseDirty = false;
            m_kbQueue.clear();
            m_lastSerial.clear();
            m_prevDefaultIme.clear();
            m_lastJisToggleTapMs = 0;
        }

        if (!open_hid_stream()) {
            return false;
        }

        m_running.store(true);
        m_connected.store(true);
        m_worker = std::thread([this]() { worker_loop(); });
        return true;
    }

    void stop() {
        m_running.store(false);
        m_cv.notify_all();
        if (m_worker.joinable()) {
            m_worker.join();
        }
        close_hid_stream_with_release();
        m_connected.store(false);
    }

    bool is_connected() const {
        return m_connected.load();
    }

    void push_mouse_delta(int dx, int dy, int wheelSteps, int hwheelSteps) {
        if (!m_running.load()) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        bool pointerOrBtn = false;
        if (dx != 0 || dy != 0) {
            m_pendingDx = std::clamp(m_pendingDx + dx, -32767, 32767);
            m_pendingDy = std::clamp(m_pendingDy + dy, -32767, 32767);
            pointerOrBtn = true;
        }
        queue_uhid_wheel_delta(m_pendingWheel, wheelSteps);
        queue_uhid_wheel_delta(m_pendingHwheel, hwheelSteps);
        if (pointerOrBtn) {
            m_mouseDirty = true;
        }
        if (pointerOrBtn || wheelSteps != 0 || hwheelSteps != 0) {
            m_cv.notify_one();
        }
    }

    void set_mouse_buttons(uint8_t buttonsMask) {
        if (!m_running.load()) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_mouseButtons != buttonsMask) {
            m_mouseButtons = buttonsMask;
            m_mouseDirty = true;
            m_cv.notify_one();
        }
    }

    void set_keyboard_key(uint32_t vkCode, bool isDown, uint32_t scanCode = 0) {
        if (!m_running.load()) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        bool notify = false;

        if (vkCode == VK_SHIFT) vkCode = VK_LSHIFT;
        else if (vkCode == VK_CONTROL) vkCode = VK_LCONTROL;
        else if (vkCode == VK_MENU) vkCode = VK_LMENU;

        uint8_t mod = vk_to_hid_modifier(vkCode);
        if (mod != 0) {
            uint8_t nextMod = isDown ? static_cast<uint8_t>(m_kbModifiers | mod) : static_cast<uint8_t>(m_kbModifiers & ~mod);
            if (nextMod != m_kbModifiers) {
                m_kbModifiers = nextMod;
                enqueue_kb_state_locked(m_kbModifiers, m_kbKeys);
                notify = true;
            }
        } else {
            uint8_t usage = vk_to_hid_usage(vkCode, scanCode);
            if (usage != 0) {
                if (is_jis_toggle_tap_vk(vkCode)) {
                    for (size_t i = 0; i < m_kbKeys.size(); ++i) {
                        if (m_kbKeys[i] == usage) {
                            m_kbKeys[i] = 0;
                        }
                    }
                    uint64_t nowMs = GetTickCount64();
                    if (nowMs - m_lastJisToggleTapMs >= 150u) {
                        m_lastJisToggleTapMs = nowMs;
                        std::array<uint8_t, 6> tapKeys = m_kbKeys;
                        for (size_t i = 0; i < tapKeys.size(); ++i) {
                            if (tapKeys[i] == 0) {
                                tapKeys[i] = usage;
                                break;
                            }
                        }
                        enqueue_kb_state_locked(m_kbModifiers, tapKeys);
                        enqueue_kb_state_locked(m_kbModifiers, m_kbKeys);
                        notify = true;
                    }
                } else {
                    bool changed = false;
                    if (isDown) {
                        bool exists = false;
                        for (uint8_t k : m_kbKeys) {
                            if (k == usage) { exists = true; break; }
                        }
                        if (!exists) {
                            for (size_t i = 0; i < m_kbKeys.size(); ++i) {
                                if (m_kbKeys[i] == 0) {
                                    m_kbKeys[i] = usage;
                                    changed = true;
                                    break;
                                }
                            }
                        }
                    } else {
                        for (size_t i = 0; i < m_kbKeys.size(); ++i) {
                            if (m_kbKeys[i] == usage) {
                                m_kbKeys[i] = 0;
                                changed = true;
                            }
                        }
                    }
                    if (changed) {
                        enqueue_kb_state_locked(m_kbModifiers, m_kbKeys);
                        notify = true;
                    }
                }
            }
        }
        if (notify) {
            m_cv.notify_one();
        }
    }

    void release_keyboard() {
        if (!m_running.load()) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        bool anyHeld = (m_kbModifiers != 0) || !m_kbQueue.empty();
        for (uint8_t k : m_kbKeys) {
            if (k != 0) { anyHeld = true; break; }
        }
        if (anyHeld) {
            m_kbQueue.clear();
            m_kbModifiers = 0;
            m_kbKeys.fill(0);
            enqueue_kb_state_locked(0, m_kbKeys);
            m_cv.notify_one();
        }
    }

    void release_all_inputs() {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_pendingDx = 0;
        m_pendingDy = 0;
        m_pendingWheel = 0;
        m_pendingHwheel = 0;
        m_mouseButtons = 0;
        m_kbQueue.clear();
        m_kbModifiers = 0;
        m_kbKeys.fill(0);
        m_mouseDirty = true;
        enqueue_kb_state_locked(0, m_kbKeys);
        m_cv.notify_one();
    }

    void activate_desk2xr_ime(const std::string& clientIp, const std::string& adbPathHint) {
        std::string serial;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (m_clientIp.empty()) m_clientIp = clientIp;
            if (m_adbPath.empty()) m_adbPath = adbPathHint.empty() ? find_adb_exe() : adbPathHint;
            serial = m_lastSerial;
        }
        if (serial.empty()) {
            serial = resolve_adb_serial();
            if (!serial.empty()) {
                std::lock_guard<std::mutex> lk(m_mtx);
                m_lastSerial = serial;
            }
        }
        if (serial.empty()) return;

        std::string curOut;
        if (!exec_adb_shell_5037(
                serial,
                "pm grant com.k_root.desk2xr android.permission.WRITE_SECURE_SETTINGS >/dev/null 2>&1; "
                "settings get secure default_input_method",
                curOut,
                3000)) {
            return;
        }
        while (!curOut.empty() && (curOut.back() == '\r' || curOut.back() == '\n' || curOut.back() == ' ' || curOut.back() == '\t')) {
            curOut.pop_back();
        }
        size_t lead = 0;
        while (lead < curOut.size() && (curOut[lead] == '\r' || curOut[lead] == '\n' || curOut[lead] == ' ' || curOut[lead] == '\t')) {
            ++lead;
        }
        if (lead > 0) curOut.erase(0, lead);

        if (is_safe_ime_id(curOut) && curOut.rfind("com.k_root.desk2xr/", 0) != 0) {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_prevDefaultIme = curOut;
        }
        if (curOut.rfind("com.k_root.desk2xr/", 0) != 0) {
            std::string dummyOut;
            exec_adb_shell_5037(
                serial,
                "ime enable com.k_root.desk2xr/.PcKeyboardImeService >/dev/null 2>&1; "
                "ime set com.k_root.desk2xr/.PcKeyboardImeService >/dev/null 2>&1",
                dummyOut,
                2500);
        }
    }

    void restore_previous_ime() {
        std::string serial;
        std::string prevIme;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            serial = m_lastSerial;
            prevIme = m_prevDefaultIme;
            m_prevDefaultIme.clear();
        }
        if (serial.empty() || !is_safe_ime_id(prevIme)) return;
        std::string dummyOut;
        exec_adb_shell_5037(
            serial,
            "cur=$(settings get secure default_input_method 2>/dev/null); "
            "case \"$cur\" in com.k_root.desk2xr/*) ime set " + prevIme + " >/dev/null 2>&1 ;; esac",
            dummyOut,
            2500);
    }

private:
    static bool is_usb_serial(const std::string& serial) {
        if (serial.empty()) return false;
        if (serial.find(':') != std::string::npos) return false;
        if (serial.find("_adb-tls-") != std::string::npos) return false;
        if (serial.find("._tcp") != std::string::npos) return false;
        if (serial.rfind("emulator-", 0) == 0) return false;
        if (serial.find("no serial") != std::string::npos) return false;
        return true;
    }

    static std::string find_adb_exe() {
        char exeBuf[MAX_PATH]{};
        DWORD exeLen = GetModuleFileNameA(nullptr, exeBuf, MAX_PATH);
        if (exeLen > 0 && exeLen < MAX_PATH) {
            std::string exeStr(exeBuf, exeLen);
            size_t slash = exeStr.find_last_of("\\/");
            if (slash != std::string::npos) {
                std::string exeDir = exeStr.substr(0, slash);
                std::string bundledSub = exeDir + "\\adb\\adb.exe";
                if (GetFileAttributesA(bundledSub.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    return bundledSub;
                }
                std::string bundledSame = exeDir + "\\adb.exe";
                if (GetFileAttributesA(bundledSame.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    return bundledSame;
                }
            }
        }
        char buf[MAX_PATH]{};
        if (SearchPathA(nullptr, "adb.exe", nullptr, MAX_PATH, buf, nullptr) > 0) {
            return std::string(buf);
        }
        const char* cands[] = {
            "C:\\Android\\Sdk\\platform-tools\\adb.exe",
            "C:\\Program Files (x86)\\Android\\android-sdk\\platform-tools\\adb.exe",
        };
        for (const char* p : cands) {
            if (GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES) return std::string(p);
        }
        char localApp[MAX_PATH]{};
        if (GetEnvironmentVariableA("LOCALAPPDATA", localApp, MAX_PATH) > 0) {
            std::string p = std::string(localApp) + "\\Android\\Sdk\\platform-tools\\adb.exe";
            if (GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES) return p;
        }
        return {};
    }

    static int run_adb_cli(const std::string& adbPath, const std::string& args, std::string& outText, DWORD timeoutMs) {
        outText.clear();
        if (adbPath.empty()) return -1;
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        HANDLE hRead = nullptr, hWrite = nullptr;
        if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return -1;
        SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

        STARTUPINFOA si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
        si.wShowWindow = SW_HIDE;
        si.hStdOutput = hWrite;
        si.hStdError = hWrite;

        std::string cmd = "\"" + adbPath + "\" " + args;
        std::vector<char> buf(cmd.begin(), cmd.end());
        buf.push_back('\0');

        PROCESS_INFORMATION pi{};
        BOOL ok = CreateProcessA(nullptr, buf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
        CloseHandle(hWrite);
        if (!ok) {
            CloseHandle(hRead);
            return -1;
        }
        DWORD w = WaitForSingleObject(pi.hProcess, timeoutMs);
        if (w == WAIT_TIMEOUT) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 300);
            CloseHandle(hRead);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
            return -1;
        }
        DWORD avail = 0;
        while (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            char tmp[1024];
            DWORD got = 0;
            if (!ReadFile(hRead, tmp, sizeof(tmp), &got, nullptr) || got == 0) break;
            outText.append(tmp, got);
        }
        DWORD exitCode = 1;
        GetExitCodeProcess(pi.hProcess, &exitCode);
        CloseHandle(hRead);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        return static_cast<int>(exitCode);
    }

    static SOCKET connect_5037(int timeoutMs, bool& outConnRefused) {
        outConnRefused = false;
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return INVALID_SOCKET;

        int noDelay = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(5037);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

        if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
            outConnRefused = (WSAGetLastError() == WSAECONNREFUSED);
            closesocket(s);
            return INVALID_SOCKET;
        }
        DWORD tv = static_cast<DWORD>(timeoutMs);
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        return s;
    }

    static bool send_all_raw(SOCKET s, const char* data, size_t len) {
        size_t off = 0;
        while (off < len) {
            int n = send(s, data + off, static_cast<int>(len - off), 0);
            if (n <= 0) return false;
            off += static_cast<size_t>(n);
        }
        return true;
    }

    static bool recv_exact_raw(SOCKET s, char* buf, size_t len) {
        size_t off = 0;
        while (off < len) {
            int n = recv(s, buf + off, static_cast<int>(len - off), 0);
            if (n <= 0) return false;
            off += static_cast<size_t>(n);
        }
        return true;
    }

    static bool send_adb_cmd(SOCKET s, const std::string& cmd) {
        char hdr[8];
        std::snprintf(hdr, sizeof(hdr), "%04X", static_cast<unsigned>(cmd.size()));
        std::string pkt = std::string(hdr, 4) + cmd;
        return send_all_raw(s, pkt.data(), pkt.size());
    }

    static bool read_adb_status(SOCKET s, std::string& payloadOut, bool expectPayload) {
        payloadOut.clear();
        char status[5]{};
        if (!recv_exact_raw(s, status, 4)) return false;
        if (std::memcmp(status, "OKAY", 4) != 0) return false;
        if (!expectPayload) return true;
        char lenHex[5]{};
        if (!recv_exact_raw(s, lenHex, 4)) return false;
        unsigned int plen = 0;
        if (std::sscanf(lenHex, "%4x", &plen) != 1) return false;
        if (plen > 0) {
            if (plen > 262144) plen = 262144;
            payloadOut.resize(plen);
            if (!recv_exact_raw(s, payloadOut.data(), plen)) return false;
        }
        return true;
    }

    static bool is_safe_ime_id(const std::string& s) {
        if (s.empty() || s == "null" || s.size() >= 160) return false;
        for (unsigned char uc : s) {
            char c = static_cast<char>(uc);
            bool ok = (c >= 'a' && c <= 'z') ||
                      (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') ||
                      c == '.' || c == '_' || c == '/' || c == '$' || c == ':' || c == '-';
            if (!ok) return false;
        }
        return true;
    }

    static bool exec_adb_shell_5037(const std::string& serial, const std::string& shellCmd, std::string& outText, int timeoutMs = 2500) {
        outText.clear();
        if (serial.empty()) return false;
        bool connRefused = false;
        SOCKET s = connect_5037(timeoutMs, connRefused);
        if (s == INVALID_SOCKET) return false;
        std::string dummy;
        if (!send_adb_cmd(s, "host:transport:" + serial) ||
            !read_adb_status(s, dummy, false) ||
            !send_adb_cmd(s, "shell:" + shellCmd) ||
            !read_adb_status(s, dummy, false)) {
            closesocket(s);
            return false;
        }
        char buf[1024];
        while (outText.size() < 32768) {
            int n = recv(s, buf, sizeof(buf), 0);
            if (n <= 0) break;
            size_t cap = 32768 - outText.size();
            outText.append(buf, std::min(static_cast<size_t>(n), cap));
        }
        closesocket(s);
        return true;
    }

    static std::string query_devices_list(const std::string& adbPath) {
        bool connRefused = false;
        SOCKET s = connect_5037(2000, connRefused);
        if (s == INVALID_SOCKET && connRefused && !adbPath.empty()) {
            std::string tmp;
            run_adb_cli(adbPath, "start-server", tmp, 4000);
            s = connect_5037(2000, connRefused);
        }
        if (s == INVALID_SOCKET) return {};
        std::string out;
        if (!send_adb_cmd(s, "host:devices") || !read_adb_status(s, out, true)) {
            out.clear();
        }
        closesocket(s);
        return out;
    }

    static bool is_valid_ipv4_non_loopback(const std::string& ip) {
        if (ip.empty() || ip == "127.0.0.1") return false;
        int dots = 0;
        int seg = -1;
        for (unsigned char uc : ip) {
            char c = static_cast<char>(uc);
            if (c == '.') {
                if (seg < 0 || seg > 255) return false;
                dots++;
                seg = -1;
            } else if (c >= '0' && c <= '9') {
                seg = (seg < 0) ? (c - '0') : (seg * 10 + (c - '0'));
                if (seg > 255) return false;
            } else {
                return false;
            }
        }
        return dots == 3 && seg >= 0 && seg <= 255;
    }

    static bool is_xr_device_serial_live(const std::string& serial) {
        if (serial.empty()) return false;
        static std::mutex cacheMtx;
        static std::unordered_map<std::string, bool> cache;
        {
            std::lock_guard<std::mutex> lk(cacheMtx);
            auto it = cache.find(serial);
            if (it != cache.end()) return it->second;
        }
        std::string out;
        if (!exec_adb_shell_5037(
                serial,
                "if [ -e /system_ext/framework/com.android.extensions.xr.jar ] || [ \"$(getprop ro.product.brand)\" = \"androidxr\" ]; then echo XR_OK; fi",
                out,
                1800)) {
            return false;
        }
        bool isXr = (out.find("XR_OK") != std::string::npos);
        {
            std::lock_guard<std::mutex> lk(cacheMtx);
            cache[serial] = isXr;
        }
        return isXr;
    }

    static std::string pick_best_serial(
        const std::string& devOut,
        const std::string& clientIp,
        const std::function<bool(const std::string&)>& xrFilter = is_xr_device_serial_live
    ) {
        std::string usbSerial;
        std::string ipMatchSerial;

        std::istringstream iss(devOut);
        std::string line;
        while (std::getline(iss, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) {
                line.pop_back();
            }
            auto tab = line.find('\t');
            if (tab == std::string::npos) continue;
            std::string serial = line.substr(0, tab);
            std::string state = line.substr(tab + 1);
            if (state != "device") continue;
            if (is_usb_serial(serial)) {
                if (usbSerial.empty() && (!xrFilter || xrFilter(serial))) {
                    usbSerial = serial;
                }
            } else if (!clientIp.empty() && clientIp != "127.0.0.1" && serial.rfind(clientIp + ":", 0) == 0) {
                if (ipMatchSerial.empty() && (!xrFilter || xrFilter(serial))) {
                    ipMatchSerial = serial;
                }
            }
        }
        if (clientIp == "127.0.0.1") {
            return usbSerial;
        }
        if (!ipMatchSerial.empty()) return ipMatchSerial;
        return usbSerial;
    }

    static std::string resolve_adb_serial_for(const std::string& clientIp, const std::string& adbPath, int clientAdbPort) {
        if (!clientIp.empty() && clientIp != "127.0.0.1" &&
            clientAdbPort >= 1024 && clientAdbPort <= 65535 && !adbPath.empty()) {
            std::string connOut;
            run_adb_cli(adbPath, "connect " + clientIp + ":" + std::to_string(clientAdbPort), connOut, 2500);
        }
        std::string devs = query_devices_list(adbPath);
        std::string serial = pick_best_serial(devs, clientIp);
        if (!serial.empty()) return serial;

        if (!adbPath.empty() && is_valid_ipv4_non_loopback(clientIp)) {
            std::string mdnsOut;
            if (run_adb_cli(adbPath, "mdns services", mdnsOut, 1500) == 0) {
                std::istringstream iss(mdnsOut);
                std::string line;
                const std::string ipPrefix = clientIp + ":";
                while (std::getline(iss, line)) {
                    if (line.find("_adb-tls-connect._tcp") == std::string::npos) continue;
                    std::istringstream ls(line);
                    std::string svc, typ, addr;
                    ls >> svc >> typ >> addr;
                    if (addr.rfind(ipPrefix, 0) == 0) {
                        std::string connOut;
                        run_adb_cli(adbPath, "connect " + addr, connOut, 2500);
                    }
                }
                devs = query_devices_list(adbPath);
                serial = pick_best_serial(devs, clientIp);
            }
        }
        return serial;
    }

    std::string resolve_adb_serial() {
        return resolve_adb_serial_for(m_clientIp, m_adbPath, m_clientAdbPort);
    }

public:
    static std::string resolve_xr_serial_for_client(const std::string& clientIp, const std::string& adbPathHint, int clientAdbPort = 0) {
        std::string adbPath = adbPathHint.empty() ? find_adb_exe() : adbPathHint;
        return resolve_adb_serial_for(clientIp, adbPath, clientAdbPort);
    }

    static bool run_xr_shell_text(const std::string& serial, const std::string& shellCmd, std::string& outText, int timeoutMs = 2500) {
        return exec_adb_shell_5037(serial, shellCmd, outText, timeoutMs);
    }

    // Opens a raw binary ADB `exec:` stream (no PTY CRLF translation) over 127.0.0.1:5037.
    static SOCKET open_xr_exec_stream(const std::string& serial, const std::string& execCmd, int timeoutMs = 3000) {
        if (serial.empty() || execCmd.empty()) return INVALID_SOCKET;
        bool connRefused = false;
        SOCKET s = connect_5037(timeoutMs, connRefused);
        if (s == INVALID_SOCKET) return INVALID_SOCKET;
        std::string dummy;
        if (!send_adb_cmd(s, "host:transport:" + serial) ||
            !read_adb_status(s, dummy, false) ||
            !send_adb_cmd(s, "exec:" + execCmd) ||
            !read_adb_status(s, dummy, false)) {
            closesocket(s);
            return INVALID_SOCKET;
        }
        DWORD zeroTv = 0u;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&zeroTv), sizeof(zeroTv));
        return s;
    }
    static bool pair_wireless_adb(
        const std::string& adbPathHint,
        const std::string& clientIp,
        int pairPort,
        const std::string& sixDigitCode,
        int connectPort,
        bool& outConnected,
        std::string& outDetail
    ) {
        outConnected = false;
        outDetail.clear();
        if (!is_valid_ipv4_non_loopback(clientIp)) {
            outDetail = "invalid_client_ip";
            return false;
        }
        if (pairPort < 1024 || pairPort > 65535) {
            outDetail = "invalid_pair_port";
            return false;
        }
        if (sixDigitCode.size() != 6 ||
            !std::all_of(sixDigitCode.begin(), sixDigitCode.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
            outDetail = "invalid_pairing_code";
            return false;
        }
        std::string adbPath = adbPathHint.empty() ? find_adb_exe() : adbPathHint;
        if (adbPath.empty()) {
            outDetail = "adb_not_found";
            return false;
        }

        query_devices_list(adbPath);
        std::string pairOut;
        int rc = run_adb_cli(
            adbPath,
            "pair " + clientIp + ":" + std::to_string(pairPort) + " " + sixDigitCode,
            pairOut,
            8000
        );
        while (!pairOut.empty() && (pairOut.back() == '\r' || pairOut.back() == '\n' || pairOut.back() == ' ')) {
            pairOut.pop_back();
        }
        bool ok = (rc == 0) &&
            (pairOut.find("Successfully paired") != std::string::npos || pairOut.find("paired to") != std::string::npos);
        if (!ok) {
            outDetail = pairOut.empty() ? "adb_pair_failed" : pairOut;
            return false;
        }

        if (connectPort >= 1024 && connectPort <= 65535) {
            std::string connOut;
            run_adb_cli(adbPath, "connect " + clientIp + ":" + std::to_string(connectPort), connOut, 2500);
        } else {
            std::string mdnsOut;
            if (run_adb_cli(adbPath, "mdns services", mdnsOut, 1500) == 0) {
                std::istringstream iss(mdnsOut);
                std::string line;
                const std::string ipPrefix = clientIp + ":";
                while (std::getline(iss, line)) {
                    if (line.find("_adb-tls-connect._tcp") == std::string::npos) continue;
                    std::istringstream ls(line);
                    std::string svc, typ, addr;
                    ls >> svc >> typ >> addr;
                    if (addr.rfind(ipPrefix, 0) == 0) {
                        std::string connOut;
                        run_adb_cli(adbPath, "connect " + addr, connOut, 2500);
                    }
                }
            }
        }
        std::string devs = query_devices_list(adbPath);
        const std::string ipPrefix = clientIp + ":";
        std::istringstream diss(devs);
        std::string dline;
        while (std::getline(diss, dline)) {
            while (!dline.empty() && (dline.back() == '\r' || dline.back() == '\n' || dline.back() == ' ')) {
                dline.pop_back();
            }
            auto tab = dline.find('\t');
            if (tab == std::string::npos) continue;
            std::string ser = dline.substr(0, tab);
            std::string st = dline.substr(tab + 1);
            if (st == "device" && ser.rfind(ipPrefix, 0) == 0) {
                outConnected = true;
                break;
            }
        }
        outDetail = pairOut;
        return true;
    }

    static bool run_self_tests() {
        const std::string fakeDevs =
            "USB_XR_001\tdevice\n"
            "USB_PHONE_002\tdevice\n"
            "adb-OTHERPHONE._adb-tls-connect._tcp\tdevice\n"
            "198.51.100.42:39999\tdevice\n"
            "192.0.2.50:41234\tdevice\n";
        auto allowAllXr = [](const std::string&) { return true; };
        auto strictXr = [](const std::string& ser) {
            return ser == "USB_XR_001" || ser == "192.0.2.50:41234";
        };

        // Never pick phone wireless or mismatched IP when targeting 192.0.2.99
        const std::string onlyPhoneDevs =
            "adb-OTHERPHONE._adb-tls-connect._tcp\tdevice\n"
            "198.51.100.42:39999\tdevice\n";
        if (!pick_best_serial(onlyPhoneDevs, "192.0.2.99", allowAllXr).empty()) {
            return false;
        }
        // Wired 127.0.0.1 only picks USB XR serial
        if (pick_best_serial(fakeDevs, "127.0.0.1", strictXr) != "USB_XR_001") {
            return false;
        }
        // Wi-Fi 192.0.2.50 picks exact matching IP XR serial
        if (pick_best_serial(fakeDevs, "192.0.2.50", strictXr) != "192.0.2.50:41234") {
            return false;
        }
        // Non-XR USB device must be filtered out even on 127.0.0.1
        if (!pick_best_serial("USB_PHONE_002\tdevice\n", "127.0.0.1", strictXr).empty()) {
            return false;
        }

        // Validation guards in pair_wireless_adb
        bool conn = false;
        std::string detail;
        if (pair_wireless_adb("", "127.0.0.1", 37000, "123456", 0, conn, detail)) return false;
        if (pair_wireless_adb("", "192.0.2.50", 0, "123456", 0, conn, detail)) return false;
        if (pair_wireless_adb("", "192.0.2.50", 37000, "12345", 0, conn, detail)) return false;
        if (pair_wireless_adb("", "192.0.2.50", 37000, "12345a", 0, conn, detail)) return false;
        if (pair_wireless_adb("", "192.0.2.50;calc", 37000, "123456", 0, conn, detail)) return false;
        return !find_adb_exe().empty();
    }

private:

    bool open_hid_stream() {
        std::string serial = resolve_adb_serial();
        if (serial.empty()) return false;

        bool connRefused = false;
        SOCKET s = connect_5037(2500, connRefused);
        if (s == INVALID_SOCKET) return false;

        std::string dummy;
        if (!send_adb_cmd(s, "host:transport:" + serial) || !read_adb_status(s, dummy, false) ||
            !send_adb_cmd(s, "shell:hid -") || !read_adb_status(s, dummy, false)) {
            closesocket(s);
            return false;
        }

        const char* regJson =
            "{\"id\":1,\"command\":\"register\",\"name\":\"Desk2XR Spatial Mouse\",\"vid\":6353,\"pid\":20479,\"bus\":\"usb\","
            "\"descriptor\":[5,1,9,2,161,1,9,1,161,0,5,9,25,1,41,5,21,0,37,1,149,5,117,1,129,2,149,1,117,3,129,1,"
            "5,1,9,48,9,49,22,1,128,38,255,127,117,16,149,2,129,6,9,56,21,129,37,127,117,8,149,1,129,6,"
            "5,12,10,56,2,21,129,37,127,117,8,149,1,129,6,192,192]}\n"
            "{\"id\":2,\"command\":\"register\",\"name\":\"Desk2XR Spatial Keyboard\",\"vid\":6353,\"pid\":20480,\"bus\":\"usb\","
            "\"descriptor\":[5,1,9,6,161,1,5,7,25,224,41,231,21,0,37,1,117,1,149,8,129,2,149,1,117,8,129,1,"
            "149,6,117,8,21,0,38,255,0,5,7,25,0,42,255,0,129,0,192]}\n";

        if (!send_all_raw(s, regJson, std::strlen(regJson))) {
            closesocket(s);
            return false;
        }

        {
            std::lock_guard<std::mutex> lk(m_sockMtx);
            if (m_hidSock != INVALID_SOCKET) {
                closesocket(m_hidSock);
            }
            m_hidSock = s;
        }
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_lastSerial = serial;
        }
        DESK2XR_LOG_INFO("[uhid] Spatial Mouse + Keyboard registered via ADB (%s)", serial.c_str());
        return true;
    }

    void close_hid_stream_with_release() {
        std::lock_guard<std::mutex> lk(m_sockMtx);
        if (m_hidSock != INVALID_SOCKET) {
            const char* rel =
                "{\"id\":1,\"command\":\"report\",\"report\":[0,0,0,0,0,0,0]}\n"
                "{\"id\":2,\"command\":\"report\",\"report\":[0,0,0,0,0,0,0,0]}\n";
            send_all_raw(m_hidSock, rel, std::strlen(rel));
            shutdown(m_hidSock, SD_BOTH);
            closesocket(m_hidSock);
            m_hidSock = INVALID_SOCKET;
        }
    }

    bool send_hid_lines(const std::string& lines) {
        if (lines.empty()) return true;
        std::lock_guard<std::mutex> lk(m_sockMtx);
        if (m_hidSock == INVALID_SOCKET) return false;
        if (send_all_raw(m_hidSock, lines.data(), lines.size())) return true;
        closesocket(m_hidSock);
        m_hidSock = INVALID_SOCKET;
        return false;
    }

    struct KbReportState {
        uint8_t mods = 0;
        std::array<uint8_t, 6> keys{};
    };

    void enqueue_kb_state_locked(uint8_t mods, const std::array<uint8_t, 6>& keys) {
        if (m_kbQueue.size() >= 64) {
            m_kbQueue.pop_front();
        }
        m_kbQueue.push_back({ mods, keys });
    }

    static uint64_t qpc_now_us() {
        LARGE_INTEGER c{}, f{};
        if (QueryPerformanceCounter(&c) && QueryPerformanceFrequency(&f) && f.QuadPart > 0) {
            return static_cast<uint64_t>((static_cast<uint64_t>(c.QuadPart) * 1000000ULL) /
                                         static_cast<uint64_t>(f.QuadPart));
        }
        return GetTickCount64() * 1000ULL;
    }

    void worker_loop() {
        ScopedThreadQoS workerQos(THREAD_PRIORITY_HIGHEST);
        ScopedTimerResolution timerRes(1u);
        static constexpr uint64_t kWheelPaceIntervalMs = 45u;
        static constexpr uint64_t kKbPaceIntervalMs = 6u;
        static constexpr uint64_t kMouseCoalesceUs = 4000u; // 250 Hz (3.5x 72Hz XR refresh; avoids Java Hid GC jitter)
        uint64_t lastWheelSendTickMs = 0;
        uint64_t lastKbSendTickMs = 0;
        uint64_t lastMouseSendUs = 0;
        while (m_running.load()) {
            int dx = 0, dy = 0, w = 0, hw = 0;
            uint8_t btns = 0;
            bool sendMouse = false;
            uint8_t mods = 0;
            std::array<uint8_t, 6> keys{};
            bool sendKb = false;

            {
                std::unique_lock<std::mutex> lk(m_mtx);
                auto isReady = [&]() -> bool {
                    if (!m_running.load()) return true;
                    uint64_t tMs = GetTickCount64();
                    uint64_t tUs = qpc_now_us();
                    if (m_mouseDirty) {
                        if (m_mouseButtons != m_lastSentMouseButtons) return true;
                        if (lastMouseSendUs == 0 || (tUs - lastMouseSendUs) >= kMouseCoalesceUs) return true;
                    }
                    if ((m_pendingWheel != 0 || m_pendingHwheel != 0) &&
                        (lastWheelSendTickMs == 0 || (tMs - lastWheelSendTickMs) >= kWheelPaceIntervalMs)) {
                        return true;
                    }
                    if (!m_kbQueue.empty() &&
                        (lastKbSendTickMs == 0 || (tMs - lastKbSendTickMs) >= kKbPaceIntervalMs)) {
                        return true;
                    }
                    return false;
                };

                if (!isReady()) {
                    uint64_t nowTickWait = GetTickCount64();
                    uint64_t waitMs = 50u;
                    if (m_mouseDirty) {
                        waitMs = 1u;
                    }
                    if (!m_kbQueue.empty()) {
                        uint64_t elapsed = (nowTickWait >= lastKbSendTickMs) ? (nowTickWait - lastKbSendTickMs) : 0u;
                        uint64_t rem = (elapsed < kKbPaceIntervalMs) ? (kKbPaceIntervalMs - elapsed) : 1u;
                        waitMs = std::min<uint64_t>(waitMs, std::max<uint64_t>(1u, rem));
                    }
                    if (m_pendingWheel != 0 || m_pendingHwheel != 0) {
                        uint64_t elapsed = (nowTickWait >= lastWheelSendTickMs) ? (nowTickWait - lastWheelSendTickMs) : 0u;
                        uint64_t rem = (elapsed < kWheelPaceIntervalMs) ? (kWheelPaceIntervalMs - elapsed) : 1u;
                        waitMs = std::min<uint64_t>(waitMs, std::max<uint64_t>(1u, rem));
                    }
                    m_cv.wait_for(lk, std::chrono::milliseconds(waitMs), isReady);
                }
                if (!m_running.load()) break;

                uint64_t nowTick = GetTickCount64();
                uint64_t nowUs = qpc_now_us();
                bool mouseDue = m_mouseDirty &&
                    ((m_mouseButtons != m_lastSentMouseButtons) ||
                     lastMouseSendUs == 0 ||
                     (nowUs - lastMouseSendUs) >= kMouseCoalesceUs);
                bool wheelDue = ((m_pendingWheel != 0 || m_pendingHwheel != 0) &&
                                 (lastWheelSendTickMs == 0 || (nowTick - lastWheelSendTickMs) >= kWheelPaceIntervalMs));
                if (mouseDue || wheelDue) {
                    if (m_mouseDirty) {
                        dx = m_pendingDx;
                        dy = m_pendingDy;
                        btns = m_mouseButtons;
                        m_pendingDx = 0;
                        m_pendingDy = 0;
                        m_lastSentMouseButtons = btns;
                        m_mouseDirty = false;
                        lastMouseSendUs = nowUs;
                    } else {
                        btns = m_mouseButtons;
                    }
                    if (wheelDue) {
                        step_uhid_wheel_pacer(m_pendingWheel, m_pendingHwheel, nowTick, lastWheelSendTickMs, w, hw,
                                              kWheelPaceIntervalMs);
                    }
                    sendMouse = true;
                }
                if (!m_kbQueue.empty() &&
                    (lastKbSendTickMs == 0 || (nowTick - lastKbSendTickMs) >= kKbPaceIntervalMs)) {
                    const KbReportState& front = m_kbQueue.front();
                    mods = front.mods;
                    keys = front.keys;
                    m_kbQueue.pop_front();
                    lastKbSendTickMs = nowTick;
                    sendKb = true;
                }
            }

            if (!sendMouse && !sendKb) continue;

            std::string batch;
            if (sendMouse) {
                int16_t sdx = static_cast<int16_t>(std::clamp(dx, -32767, 32767));
                int16_t sdy = static_cast<int16_t>(std::clamp(dy, -32767, 32767));
                uint8_t dxLo = static_cast<uint8_t>(static_cast<uint16_t>(sdx) & 0xFFu);
                uint8_t dxHi = static_cast<uint8_t>((static_cast<uint16_t>(sdx) >> 8) & 0xFFu);
                uint8_t dyLo = static_cast<uint8_t>(static_cast<uint16_t>(sdy) & 0xFFu);
                uint8_t dyHi = static_cast<uint8_t>((static_cast<uint16_t>(sdy) >> 8) & 0xFFu);
                uint8_t wb = static_cast<uint8_t>(static_cast<int8_t>(std::clamp(w, -127, 127)));
                uint8_t hwb = static_cast<uint8_t>(static_cast<int8_t>(std::clamp(hw, -127, 127)));
                char line[128];
                std::snprintf(line, sizeof(line),
                              "{\"id\":1,\"command\":\"report\",\"report\":[%u,%u,%u,%u,%u,%u,%u]}\n",
                              btns, dxLo, dxHi, dyLo, dyHi, wb, hwb);
                batch += line;
            }
            if (sendKb) {
                char line[128];
                std::snprintf(line, sizeof(line),
                              "{\"id\":2,\"command\":\"report\",\"report\":[%u,0,%u,%u,%u,%u,%u,%u]}\n",
                              mods, keys[0], keys[1], keys[2], keys[3], keys[4], keys[5]);
                batch += line;
            }

            if (!send_hid_lines(batch)) {
                m_connected.store(false);
                if (m_running.load() && open_hid_stream()) {
                    m_connected.store(true);
                    send_hid_lines(batch);
                } else {
                    break;
                }
            }
        }
    }

    std::string m_clientIp;
    int m_clientAdbPort = 0;
    std::string m_adbPath;
    std::string m_lastSerial;
    std::string m_prevDefaultIme;
    std::atomic<bool> m_running{ false };
    std::atomic<bool> m_connected{ false };
    std::thread m_worker;
    std::mutex m_sockMtx;
    SOCKET m_hidSock = INVALID_SOCKET;

    std::mutex m_mtx;
    std::condition_variable m_cv;
    int m_pendingDx = 0;
    int m_pendingDy = 0;
    int m_pendingWheel = 0;
    int m_pendingHwheel = 0;
    uint8_t m_mouseButtons = 0;
    uint8_t m_lastSentMouseButtons = 0;
    bool m_mouseDirty = false;
    uint8_t m_kbModifiers = 0;
    std::array<uint8_t, 6> m_kbKeys{};
    std::deque<KbReportState> m_kbQueue;
    uint64_t m_lastJisToggleTapMs = 0;
};

struct EvdevKeyboardInfo {
    std::string path;
    std::string name;
};

inline std::vector<EvdevKeyboardInfo> parse_getevent_external_keyboards(const std::string& raw) {
    static const char* kExcluded[] = {
        "desk2xr spatial",
        "gpio-keys",
        "pmic_pwrkey",
        "pmic_resin",
        "gf-keys",
        "iqs9150",
        "uinput",
        "frames-virtual-keyboard",
        "xreal",
        "qcom-hv-haptics",
        "headset",
        "avr",
    };
    std::vector<EvdevKeyboardInfo> out;
    std::string curPath;
    std::string curName;
    std::string curCaps;
    auto hasToken = [](const std::string& caps, const char* sym, const char* hex) {
        if (caps.find(sym) != std::string::npos) return true;
        std::size_t pos = 0;
        const std::size_t hlen = std::strlen(hex);
        while ((pos = caps.find(hex, pos)) != std::string::npos) {
            bool leftOk = (pos == 0) || !std::isxdigit(static_cast<unsigned char>(caps[pos - 1]));
            bool rightOk = (pos + hlen >= caps.size()) || !std::isxdigit(static_cast<unsigned char>(caps[pos + hlen]));
            if (leftOk && rightOk) return true;
            pos += hlen;
        }
        return false;
    };
    auto flush = [&]() {
        if (curPath.empty()) return;
        std::string lower = curName;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        bool excluded = false;
        for (const char* ex : kExcluded) {
            if (lower.find(ex) != std::string::npos) {
                excluded = true;
                break;
            }
        }
        if (!excluded &&
            hasToken(curCaps, "KEY_A", "001e") &&
            hasToken(curCaps, "KEY_Z", "002c") &&
            hasToken(curCaps, "KEY_ENTER", "001c") &&
            hasToken(curCaps, "KEY_SPACE", "0039")) {
            out.push_back({ curPath, curName });
        }
        curPath.clear();
        curName.clear();
        curCaps.clear();
    };
    std::istringstream iss(raw);
    std::string line;
    while (std::getline(iss, line)) {
        auto start = line.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) continue;
        std::string trimmed = line.substr(start);
        if (trimmed.rfind("add device ", 0) == 0) {
            flush();
            auto colon = trimmed.find(':');
            if (colon != std::string::npos) {
                auto pstart = trimmed.find_first_not_of(" \t", colon + 1);
                if (pstart != std::string::npos) {
                    curPath = trimmed.substr(pstart);
                    while (!curPath.empty() && (curPath.back() == '\r' || curPath.back() == '\n' || curPath.back() == ' ')) {
                        curPath.pop_back();
                    }
                }
            }
        } else if (trimmed.rfind("name:", 0) == 0) {
            auto q1 = trimmed.find('"');
            auto q2 = trimmed.rfind('"');
            if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1) {
                curName = trimmed.substr(q1 + 1, q2 - q1 - 1);
            }
        } else if (!curPath.empty()) {
            curCaps.push_back(' ');
            curCaps += trimmed;
        }
    }
    flush();
    return out;
}

inline bool linux_evdev_key_to_win_vk(uint16_t code, uint16_t& outVk, bool& outIsExt) {
    outVk = 0;
    outIsExt = false;
    switch (code) {
        case 1: outVk = VK_ESCAPE; return true;
        case 2: outVk = '1'; return true;
        case 3: outVk = '2'; return true;
        case 4: outVk = '3'; return true;
        case 5: outVk = '4'; return true;
        case 6: outVk = '5'; return true;
        case 7: outVk = '6'; return true;
        case 8: outVk = '7'; return true;
        case 9: outVk = '8'; return true;
        case 10: outVk = '9'; return true;
        case 11: outVk = '0'; return true;
        case 12: outVk = VK_OEM_MINUS; return true;
        case 13: outVk = VK_OEM_PLUS; return true;
        case 14: outVk = VK_BACK; return true;
        case 15: outVk = VK_TAB; return true;
        case 16: outVk = 'Q'; return true;
        case 17: outVk = 'W'; return true;
        case 18: outVk = 'E'; return true;
        case 19: outVk = 'R'; return true;
        case 20: outVk = 'T'; return true;
        case 21: outVk = 'Y'; return true;
        case 22: outVk = 'U'; return true;
        case 23: outVk = 'I'; return true;
        case 24: outVk = 'O'; return true;
        case 25: outVk = 'P'; return true;
        case 26: outVk = VK_OEM_4; return true;
        case 27: outVk = VK_OEM_6; return true;
        case 28: outVk = VK_RETURN; return true;
        case 29: outVk = VK_LCONTROL; return true;
        case 30: outVk = 'A'; return true;
        case 31: outVk = 'S'; return true;
        case 32: outVk = 'D'; return true;
        case 33: outVk = 'F'; return true;
        case 34: outVk = 'G'; return true;
        case 35: outVk = 'H'; return true;
        case 36: outVk = 'J'; return true;
        case 37: outVk = 'K'; return true;
        case 38: outVk = 'L'; return true;
        case 39: outVk = VK_OEM_1; return true;
        case 40: outVk = VK_OEM_7; return true;
        case 41: outVk = VK_OEM_3; return true;
        case 42: outVk = VK_LSHIFT; return true;
        case 43: outVk = VK_OEM_5; return true;
        case 44: outVk = 'Z'; return true;
        case 45: outVk = 'X'; return true;
        case 46: outVk = 'C'; return true;
        case 47: outVk = 'V'; return true;
        case 48: outVk = 'B'; return true;
        case 49: outVk = 'N'; return true;
        case 50: outVk = 'M'; return true;
        case 51: outVk = VK_OEM_COMMA; return true;
        case 52: outVk = VK_OEM_PERIOD; return true;
        case 53: outVk = VK_OEM_2; return true;
        case 54: outVk = VK_RSHIFT; return true;
        case 55: outVk = VK_MULTIPLY; return true;
        case 56: outVk = VK_LMENU; return true;
        case 57: outVk = VK_SPACE; return true;
        case 58: outVk = VK_CAPITAL; return true;
        case 59: outVk = VK_F1; return true;
        case 60: outVk = VK_F2; return true;
        case 61: outVk = VK_F3; return true;
        case 62: outVk = VK_F4; return true;
        case 63: outVk = VK_F5; return true;
        case 64: outVk = VK_F6; return true;
        case 65: outVk = VK_F7; return true;
        case 66: outVk = VK_F8; return true;
        case 67: outVk = VK_F9; return true;
        case 68: outVk = VK_F10; return true;
        case 69: outVk = VK_NUMLOCK; outIsExt = true; return true;
        case 70: outVk = VK_SCROLL; return true;
        case 71: outVk = VK_NUMPAD7; return true;
        case 72: outVk = VK_NUMPAD8; return true;
        case 73: outVk = VK_NUMPAD9; return true;
        case 74: outVk = VK_SUBTRACT; return true;
        case 75: outVk = VK_NUMPAD4; return true;
        case 76: outVk = VK_NUMPAD5; return true;
        case 77: outVk = VK_NUMPAD6; return true;
        case 78: outVk = VK_ADD; return true;
        case 79: outVk = VK_NUMPAD1; return true;
        case 80: outVk = VK_NUMPAD2; return true;
        case 81: outVk = VK_NUMPAD3; return true;
        case 82: outVk = VK_NUMPAD0; return true;
        case 83: outVk = VK_DECIMAL; return true;
        case 85: outVk = 0xF3; return true; // KEY_ZENKAKUHANKAKU
        case 86: outVk = VK_OEM_102; return true;
        case 87: outVk = VK_F11; return true;
        case 88: outVk = VK_F12; return true;
        case 89: outVk = VK_OEM_102; return true; // KEY_RO
        case 92: outVk = VK_CONVERT; return true; // KEY_HENKAN
        case 93: outVk = 0xF2; return true; // KEY_KATAKANAHIRAGANA
        case 94: outVk = VK_NONCONVERT; return true; // KEY_MUHENKAN
        case 96: outVk = VK_RETURN; outIsExt = true; return true;
        case 97: outVk = VK_RCONTROL; outIsExt = true; return true;
        case 98: outVk = VK_DIVIDE; outIsExt = true; return true;
        case 99: outVk = VK_SNAPSHOT; outIsExt = true; return true;
        case 100: outVk = VK_RMENU; outIsExt = true; return true;
        case 102: outVk = VK_HOME; outIsExt = true; return true;
        case 103: outVk = VK_UP; outIsExt = true; return true;
        case 104: outVk = VK_PRIOR; outIsExt = true; return true;
        case 105: outVk = VK_LEFT; outIsExt = true; return true;
        case 106: outVk = VK_RIGHT; outIsExt = true; return true;
        case 107: outVk = VK_END; outIsExt = true; return true;
        case 108: outVk = VK_DOWN; outIsExt = true; return true;
        case 109: outVk = VK_NEXT; outIsExt = true; return true;
        case 110: outVk = VK_INSERT; outIsExt = true; return true;
        case 111: outVk = VK_DELETE; outIsExt = true; return true;
        case 113: outVk = VK_VOLUME_MUTE; outIsExt = true; return true;
        case 114: outVk = VK_VOLUME_DOWN; outIsExt = true; return true;
        case 115: outVk = VK_VOLUME_UP; outIsExt = true; return true;
        case 119: outVk = VK_PAUSE; return true;
        case 124: outVk = VK_OEM_5; return true; // KEY_YEN
        case 125: outVk = VK_LWIN; outIsExt = true; return true;
        case 126: outVk = VK_RWIN; outIsExt = true; return true;
        case 127: outVk = VK_APPS; outIsExt = true; return true;
        default: return false;
    }
}

class BtEvdevGrabSession {
public:
    using KeyEventCallback = std::function<void(uint16_t vk, bool isDown, bool isExt)>;
    using FocusCheckCallback = std::function<bool()>;
    using StoppedCallback = std::function<void()>;

    ~BtEvdevGrabSession() {
        stop();
    }

    bool start(
        const std::string& clientIp,
        const std::string& adbPathHint,
        int adbPort,
        KeyEventCallback onKey,
        FocusCheckCallback isFocused,
        StoppedCallback onStopped = nullptr
    ) {
        stop();
        std::string serial = UhidAdbBridge::resolve_xr_serial_for_client(clientIp, adbPathHint, adbPort);
        if (serial.empty()) return false;

        std::string pmOut;
        if (!UhidAdbBridge::run_xr_shell_text(serial, "pm path com.k_root.desk2xr", pmOut, 2500)) {
            return false;
        }
        std::string apkPath;
        {
            std::istringstream iss(pmOut);
            std::string line;
            while (std::getline(iss, line)) {
                auto pos = line.find("package:");
                if (pos != std::string::npos) {
                    apkPath = line.substr(pos + 8);
                    while (!apkPath.empty() && (apkPath.back() == '\r' || apkPath.back() == '\n' || apkPath.back() == ' ')) {
                        apkPath.pop_back();
                    }
                    break;
                }
            }
        }
        if (apkPath.empty()) return false;

        std::string cmd = "CLASSPATH='" + apkPath + "' /system/bin/app_process64 /system/bin com.k_root.desk2xr.BtEvdevGrabMain";
        SOCKET s = UhidAdbBridge::open_xr_exec_stream(serial, cmd, 3000);
        if (s == INVALID_SOCKET) return false;

        const char* grabCmd = "GRAB\n";
        if (::send(s, grabCmd, static_cast<int>(std::strlen(grabCmd)), 0) <= 0) {
            closesocket(s);
            return false;
        }

        // Wait briefly for initial GRABBED response line
        DWORD tv = 2000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        std::string firstLine;
        char ch = 0;
        while (firstLine.size() < 512) {
            int r = ::recv(s, &ch, 1, 0);
            if (r <= 0) break;
            if (ch == '\n') break;
            if (ch != '\r') firstLine.push_back(ch);
        }
        DWORD zeroTv = 0;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&zeroTv), sizeof(zeroTv));

        if (firstLine.rfind("GRABBED ", 0) != 0) {
            const char* quitCmd = "QUIT\n";
            ::send(s, quitCmd, static_cast<int>(std::strlen(quitCmd)), 0);
            closesocket(s);
            return false;
        }
        int count = std::atoi(firstLine.c_str() + 8);
        if (count <= 0) {
            const char* quitCmd = "QUIT\n";
            ::send(s, quitCmd, static_cast<int>(std::strlen(quitCmd)), 0);
            closesocket(s);
            return false;
        }

        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_sock = s;
            m_running.store(true);
            m_clientIp = clientIp;
        }
        m_worker = std::thread([this, s, onKey = std::move(onKey), isFocused = std::move(isFocused), onStopped = std::move(onStopped)]() {
            std::string pending;
            char buf[1024];
            while (m_running.load()) {
                int r = ::recv(s, buf, sizeof(buf), 0);
                if (r <= 0) break;
                pending.append(buf, static_cast<std::size_t>(r));
                std::size_t nl;
                while ((nl = pending.find('\n')) != std::string::npos) {
                    std::string line = pending.substr(0, nl);
                    pending.erase(0, nl + 1);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (line == "EMERGENCY_UNGRAB") {
                        m_running.store(false);
                        break;
                    }
                    if (line.size() > 2 && line[0] == 'K' && line[1] == ' ') {
                        unsigned code = 0;
                        int val = 0;
                        if (std::sscanf(line.c_str() + 2, "%u %d", &code, &val) == 2) {
                            if (val == 0 || val == 1) {
                                uint16_t vk = 0;
                                bool isExt = false;
                                if (linux_evdev_key_to_win_vk(static_cast<uint16_t>(code), vk, isExt)) {
                                    if (val == 0 || !isFocused || isFocused()) {
                                        if (onKey) onKey(vk, val != 0, isExt);
                                    }
                                }
                            }
                        }
                    }
                }
            }
            m_running.store(false);
            {
                std::lock_guard<std::mutex> lk(m_mtx);
                if (m_sock == s) {
                    closesocket(s);
                    m_sock = INVALID_SOCKET;
                    m_clientIp.clear();
                }
            }
            if (onStopped) {
                onStopped();
            }
        });
        return true;
    }

    void request_stop_nonblocking() {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_running.store(false);
        if (m_sock != INVALID_SOCKET) {
            const char* cmd = "UNGRAB\nQUIT\n";
            ::send(m_sock, cmd, static_cast<int>(std::strlen(cmd)), 0);
            ::shutdown(m_sock, SD_BOTH);
        }
    }

    void stop() {
        SOCKET s = INVALID_SOCKET;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_running.store(false);
            s = m_sock;
            m_sock = INVALID_SOCKET;
            m_clientIp.clear();
        }
        if (s != INVALID_SOCKET) {
            const char* cmd = "UNGRAB\nQUIT\n";
            ::send(s, cmd, static_cast<int>(std::strlen(cmd)), 0);
            ::shutdown(s, SD_BOTH);
            closesocket(s);
        }
        if (m_worker.joinable()) {
            m_worker.join();
        }
    }

    bool is_running() const {
        return m_running.load();
    }

    static bool run_self_tests() {
        const std::string fakeGetevent =
            "add device 1: /dev/input/event2\n"
            "  name:     \"gpio-keys\"\n"
            "  events:\n"
            "    KEY (0001): KEY_A KEY_Z KEY_ENTER KEY_SPACE\n"
            "add device 2: /dev/input/event10\n"
            "  name:     \"Desk2XR Spatial Keyboard\"\n"
            "  events:\n"
            "    KEY (0001): KEY_A KEY_Z KEY_ENTER KEY_SPACE\n"
            "add device 3: /dev/input/event11\n"
            "  name:     \"HHKB-Hybrid_1 Keyboard\"\n"
            "  events:\n"
            "    KEY (0001): KEY_A KEY_Z KEY_ENTER KEY_SPACE KEY_LEFTMETA\n"
            "add device 4: /dev/input/event12\n"
            "  name:     \"BT Mouse\"\n"
            "  events:\n"
            "    KEY (0001): BTN_LEFT BTN_RIGHT\n";
        auto devs = parse_getevent_external_keyboards(fakeGetevent);
        if (devs.size() != 1 || devs[0].path != "/dev/input/event11") return false;

        uint16_t vk = 0;
        bool ext = false;
        if (!linux_evdev_key_to_win_vk(125, vk, ext) || vk != VK_LWIN || !ext) return false;
        if (!linux_evdev_key_to_win_vk(126, vk, ext) || vk != VK_RWIN || !ext) return false;
        if (!linux_evdev_key_to_win_vk(85, vk, ext) || vk != 0xF3) return false;
        if (!linux_evdev_key_to_win_vk(92, vk, ext) || vk != VK_CONVERT) return false;
        if (!linux_evdev_key_to_win_vk(93, vk, ext) || vk != 0xF2) return false;
        if (!linux_evdev_key_to_win_vk(94, vk, ext) || vk != VK_NONCONVERT) return false;
        if (!linux_evdev_key_to_win_vk(124, vk, ext) || vk != VK_OEM_5) return false;
        if (!linux_evdev_key_to_win_vk(15, vk, ext) || vk != VK_TAB) return false;
        if (!linux_evdev_key_to_win_vk(57, vk, ext) || vk != VK_SPACE) return false;
        return true;
    }

private:
    std::mutex m_mtx;
    SOCKET m_sock = INVALID_SOCKET;
    std::atomic<bool> m_running{ false };
    std::string m_clientIp;
    std::thread m_worker;
};

} // namespace desk2xr
