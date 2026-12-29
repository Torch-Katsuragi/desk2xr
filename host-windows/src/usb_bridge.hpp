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
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "logger_win.hpp"

#pragma comment(lib, "ws2_32.lib")

namespace desk2xr {

struct UsbBridgeStatus {
    bool adb_found = false;
    bool usb_connected = false;
    bool reverse_active = false;
    std::string device_serial;
    std::string adb_path;
    std::string last_error;
};

class UsbBridgeWatcher {
public:
    UsbBridgeWatcher() = default;
    ~UsbBridgeWatcher() { stop(); }

    void start(int tcpPort = 49152) {
        if (running_.exchange(true)) return;
        port_ = tcpPort;
        {
            std::lock_guard<std::mutex> lk(mu_);
            status_.adb_path = find_adb_path();
            status_.adb_found = !status_.adb_path.empty();
        }
        worker_ = std::thread([this]() { run_loop(); });
    }

    void stop() {
        if (!running_.exchange(false)) return;
        cv_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    UsbBridgeStatus status() const {
        std::lock_guard<std::mutex> lk(mu_);
        return status_;
    }

    void trigger_now() {
        forcePoll_.store(true);
        cv_.notify_all();
    }

    static bool is_adb_available() {
        return !find_adb_path().empty();
    }

private:
    std::atomic<bool> running_{ false };
    std::atomic<bool> forcePoll_{ false };
    int port_ = 49152;
    int hungStreak_ = 0;
    int offlineStreak_ = 0;
    std::thread worker_;
    mutable std::mutex mu_;
    std::condition_variable cv_;
    UsbBridgeStatus status_;

    static std::string find_adb_path() {
        char exeBuf[MAX_PATH] = {};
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
        char buf[MAX_PATH] = {};
        if (SearchPathA(nullptr, "adb.exe", nullptr, MAX_PATH, buf, nullptr) > 0) {
            return std::string(buf);
        }
        const char* candidates[] = {
            "C:\\Android\\Sdk\\platform-tools\\adb.exe",
            "C:\\Program Files (x86)\\Android\\android-sdk\\platform-tools\\adb.exe",
        };
        for (const char* p : candidates) {
            if (GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES) {
                return std::string(p);
            }
        }
        char localApp[MAX_PATH] = {};
        if (GetEnvironmentVariableA("LOCALAPPDATA", localApp, MAX_PATH) > 0) {
            std::string p = std::string(localApp) + "\\Android\\Sdk\\platform-tools\\adb.exe";
            if (GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES) {
                return p;
            }
        }
        return "";
    }

    static bool is_usb_serial(const std::string& serial) {
        if (serial.empty()) return false;
        if (serial.find(':') != std::string::npos) return false;
        if (serial.find("_adb-tls-") != std::string::npos) return false;
        if (serial.find("._tcp") != std::string::npos) return false;
        if (serial.rfind("emulator-", 0) == 0) return false;
        if (serial.find("no serial") != std::string::npos) return false;
        return true;
    }

    static void kill_all_adb_processes() {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) return;
        PROCESSENTRY32 pe{};
        pe.dwSize = sizeof(pe);
        if (Process32First(snap, &pe)) {
            do {
                if (_stricmp(pe.szExeFile, "adb.exe") == 0) {
                    HANDLE hProc = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
                    if (hProc) {
                        TerminateProcess(hProc, 1);
                        CloseHandle(hProc);
                    }
                }
            } while (Process32Next(snap, &pe));
        }
        CloseHandle(snap);
    }

    static int run_process_silent(const std::string& cmdLine, std::string& outText, DWORD timeoutMs = 2000) {
        outText.clear();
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
        si.hStdInput = nullptr;

        PROCESS_INFORMATION pi{};
        std::vector<char> cmdBuf(cmdLine.begin(), cmdLine.end());
        cmdBuf.push_back('\0');

        BOOL ok = CreateProcessA(
            nullptr,
            cmdBuf.data(),
            nullptr,
            nullptr,
            TRUE,
            CREATE_NO_WINDOW,
            nullptr,
            nullptr,
            &si,
            &pi);
        CloseHandle(hWrite);

        if (!ok) {
            CloseHandle(hRead);
            return -1;
        }

        DWORD waitRes = WaitForSingleObject(pi.hProcess, timeoutMs);
        if (waitRes == WAIT_TIMEOUT) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 500);
            CloseHandle(hRead);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
            return -1;
        }

        DWORD avail = 0;
        while (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            char tmp[1024];
            DWORD readBytes = 0;
            if (!ReadFile(hRead, tmp, sizeof(tmp) - 1, &readBytes, nullptr) || readBytes == 0) break;
            outText.append(tmp, readBytes);
        }

        DWORD exitCode = 1;
        GetExitCodeProcess(pi.hProcess, &exitCode);
        CloseHandle(hRead);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        return static_cast<int>(exitCode);
    }

    static SOCKET adb_connect_5037(int timeoutMs, bool& outTimedOut, bool& outConnRefused) {
        outTimedOut = false;
        outConnRefused = false;
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return INVALID_SOCKET;

        u_long nonBlocking = 1;
        ioctlsocket(s, FIONBIO, &nonBlocking);

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(5037);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

        int rc = connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        if (rc == SOCKET_ERROR) {
            int err = WSAGetLastError();
            if (err != WSAEWOULDBLOCK && err != WSAEINPROGRESS) {
                outConnRefused = (err == WSAECONNREFUSED);
                closesocket(s);
                return INVALID_SOCKET;
            }
            fd_set wfds, efds;
            FD_ZERO(&wfds);
            FD_ZERO(&efds);
            FD_SET(s, &wfds);
            FD_SET(s, &efds);
            int connWaitMs = (timeoutMs < 2500) ? 2500 : timeoutMs;
            timeval tv{};
            tv.tv_sec = connWaitMs / 1000;
            tv.tv_usec = (connWaitMs % 1000) * 1000;
            int sel = select(0, nullptr, &wfds, &efds, &tv);
            if (sel <= 0) {
                outTimedOut = (sel == 0);
                closesocket(s);
                return INVALID_SOCKET;
            }
            if (FD_ISSET(s, &efds)) {
                int soErr = 0;
                int soLen = sizeof(soErr);
                getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soErr), &soLen);
                outConnRefused = (soErr == WSAECONNREFUSED);
                closesocket(s);
                return INVALID_SOCKET;
            }
        }

        u_long blocking = 0;
        ioctlsocket(s, FIONBIO, &blocking);
        DWORD tvMs = static_cast<DWORD>(timeoutMs);
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tvMs), sizeof(tvMs));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tvMs), sizeof(tvMs));
        return s;
    }

    static bool adb_send_all(SOCKET s, const char* data, int len, bool& outTimedOut) {
        int sent = 0;
        while (sent < len) {
            int n = send(s, data + sent, len - sent, 0);
            if (n <= 0) {
                outTimedOut = (WSAGetLastError() == WSAETIMEDOUT);
                return false;
            }
            sent += n;
        }
        return true;
    }

    static bool adb_recv_exact(SOCKET s, char* buf, int len, bool& outTimedOut) {
        int got = 0;
        while (got < len) {
            int n = recv(s, buf + got, len - got, 0);
            if (n <= 0) {
                outTimedOut = (WSAGetLastError() == WSAETIMEDOUT);
                return false;
            }
            got += n;
        }
        return true;
    }

    static bool adb_send_cmd(SOCKET s, const std::string& cmd, bool& outTimedOut) {
        char hdr[8];
        std::snprintf(hdr, sizeof(hdr), "%04X", static_cast<unsigned>(cmd.size()));
        std::string packet = std::string(hdr, 4) + cmd;
        return adb_send_all(s, packet.data(), static_cast<int>(packet.size()), outTimedOut);
    }

    static bool adb_read_reply(SOCKET s, std::string& outPayload, std::string& outErr, bool hasPayload, bool& outTimedOut) {
        outPayload.clear();
        outErr.clear();
        char status[5] = {};
        if (!adb_recv_exact(s, status, 4, outTimedOut)) {
            if (outErr.empty()) outErr = outTimedOut ? "adb recv timeout" : "adb recv failed";
            return false;
        }
        if (std::memcmp(status, "OKAY", 4) == 0) {
            if (!hasPayload) return true;
            char lenHex[5] = {};
            if (!adb_recv_exact(s, lenHex, 4, outTimedOut)) {
                outErr = "adb payload length timeout";
                return false;
            }
            unsigned int payLen = 0;
            if (std::sscanf(lenHex, "%4x", &payLen) != 1) {
                outErr = "adb invalid payload length";
                return false;
            }
            if (payLen > 0) {
                if (payLen > 1024 * 1024) payLen = 1024 * 1024;
                outPayload.resize(payLen);
                if (!adb_recv_exact(s, &outPayload[0], static_cast<int>(payLen), outTimedOut)) {
                    outErr = "adb payload recv timeout";
                    return false;
                }
            }
            return true;
        }
        if (std::memcmp(status, "FAIL", 4) == 0) {
            char lenHex[5] = {};
            if (adb_recv_exact(s, lenHex, 4, outTimedOut)) {
                unsigned int errLen = 0;
                if (std::sscanf(lenHex, "%4x", &errLen) == 1 && errLen > 0 && errLen < 4096) {
                    outErr.resize(errLen);
                    adb_recv_exact(s, &outErr[0], static_cast<int>(errLen), outTimedOut);
                }
            }
            if (outErr.empty()) outErr = "adb command failed";
            return false;
        }
        outErr = std::string("unexpected adb status: ") + std::string(status, 4);
        return false;
    }

    static bool adb_query(const std::string& cmd, std::string& outPayload, std::string& outErr, bool hasPayload, bool& outTimedOut, bool& outConnRefused, int timeoutMs = 1200) {
        outTimedOut = false;
        outConnRefused = false;
        SOCKET s = adb_connect_5037(timeoutMs, outTimedOut, outConnRefused);
        if (s == INVALID_SOCKET) {
            outErr = outConnRefused ? "adb daemon not running" : (outTimedOut ? "adb connect timeout" : "adb connect failed");
            return false;
        }
        bool ok = adb_send_cmd(s, cmd, outTimedOut) && adb_read_reply(s, outPayload, outErr, hasPayload, outTimedOut);
        closesocket(s);
        return ok;
    }

    static bool adb_transport_query(const std::string& serial, const std::string& cmd, std::string& outPayload, std::string& outErr, bool hasPayload, bool& outTimedOut, int timeoutMs = 1200) {
        outTimedOut = false;
        bool connRefused = false;
        SOCKET s = adb_connect_5037(timeoutMs, outTimedOut, connRefused);
        if (s == INVALID_SOCKET) {
            outErr = outTimedOut ? "adb connect timeout" : "adb connect failed";
            return false;
        }
        std::string dummy;
        bool ok = adb_send_cmd(s, "host:transport:" + serial, outTimedOut) &&
                  adb_read_reply(s, dummy, outErr, false, outTimedOut) &&
                  adb_send_cmd(s, cmd, outTimedOut) &&
                  adb_read_reply(s, outPayload, outErr, hasPayload, outTimedOut);
        closesocket(s);
        return ok;
    }

    static void adb_reconnect_offline() {
        bool timedOut = false;
        bool connRefused = false;
        SOCKET s = adb_connect_5037(1000, timedOut, connRefused);
        if (s == INVALID_SOCKET) return;
        if (adb_send_cmd(s, "host:reconnect-offline", timedOut)) {
            char buf[4] = {};
            recv(s, buf, sizeof(buf), 0);
        }
        closesocket(s);
    }

    static bool exec_adb_shell_5037(const std::string& serial, const std::string& shellCmd, std::string& outText, int timeoutMs = 1800) {
        outText.clear();
        if (serial.empty()) return false;
        bool timedOut = false;
        bool connRefused = false;
        SOCKET s = adb_connect_5037(timeoutMs, timedOut, connRefused);
        if (s == INVALID_SOCKET) return false;
        std::string dummy, err;
        if (!adb_send_cmd(s, "host:transport:" + serial, timedOut) ||
            !adb_read_reply(s, dummy, err, false, timedOut) ||
            !adb_send_cmd(s, "shell:" + shellCmd, timedOut) ||
            !adb_read_reply(s, dummy, err, false, timedOut)) {
            closesocket(s);
            return false;
        }
        char buf[1024];
        while (outText.size() < 8192) {
            int n = recv(s, buf, sizeof(buf), 0);
            if (n <= 0) break;
            size_t cap = 8192 - outText.size();
            outText.append(buf, std::min(static_cast<size_t>(n), cap));
        }
        closesocket(s);
        return true;
    }

    bool is_xr_usb_serial(const std::string& serial) {
        {
            std::lock_guard<std::mutex> lk(xrCacheMu_);
            auto it = xrCache_.find(serial);
            if (it != xrCache_.end()) {
                return it->second;
            }
        }
        std::string out;
        bool ok = exec_adb_shell_5037(
            serial,
            "if [ -e /system_ext/framework/com.android.extensions.xr.jar ] || [ \"$(getprop ro.product.brand)\" = \"androidxr\" ]; then echo XR_OK; fi",
            out,
            1800
        );
        if (!ok) {
            return false;
        }
        bool isXr = (out.find("XR_OK") != std::string::npos);
        {
            std::lock_guard<std::mutex> lk(xrCacheMu_);
            xrCache_[serial] = isXr;
        }
        if (!isXr) {
            DESK2XR_LOG_INFO("[usb] Skipping non-XR USB ADB device (%s)", serial.c_str());
        }
        return isXr;
    }

    static void adb_grant_write_secure_settings(const std::string& serial) {
        if (serial.empty()) return;
        bool timedOut = false;
        bool connRefused = false;
        SOCKET s = adb_connect_5037(2000, timedOut, connRefused);
        if (s == INVALID_SOCKET) return;
        std::string dummy, err;
        bool ok = adb_send_cmd(s, "host:transport:" + serial, timedOut) &&
                  adb_read_reply(s, dummy, err, false, timedOut) &&
                  adb_send_cmd(s, "shell:pm grant com.k_root.desk2xr android.permission.WRITE_SECURE_SETTINGS >/dev/null 2>&1", timedOut) &&
                  adb_read_reply(s, dummy, err, false, timedOut);
        if (ok) {
            char sink[256];
            while (recv(s, sink, sizeof(sink), 0) > 0) {}
        }
        closesocket(s);
    }

    void restart_adb_server(const std::string& adbPath) {
        if (adbPath.empty()) return;
        std::string cmdLine = "\"" + adbPath + "\" start-server";
        std::vector<char> cmdBuf(cmdLine.begin(), cmdLine.end());
        cmdBuf.push_back('\0');
        STARTUPINFOA si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        if (CreateProcessA(
                nullptr,
                cmdBuf.data(),
                nullptr,
                nullptr,
                FALSE,
                CREATE_NO_WINDOW,
                nullptr,
                nullptr,
                &si,
                &pi)) {
            if (WaitForSingleObject(pi.hProcess, 8000) == WAIT_TIMEOUT) {
                TerminateProcess(pi.hProcess, 1);
            }
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    }

    void poll_once() {
        std::string adbPath;
        bool logMissingAdb = false;
        std::string foundAdbNow;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (status_.adb_path.empty()) {
                status_.adb_path = find_adb_path();
                status_.adb_found = !status_.adb_path.empty();
                if (!status_.adb_found && !loggedMissingAdb_) {
                    loggedMissingAdb_ = true;
                    logMissingAdb = true;
                } else if (status_.adb_found && !loggedFoundAdb_) {
                    loggedFoundAdb_ = true;
                    foundAdbNow = status_.adb_path;
                }
            }
            adbPath = status_.adb_path;
        }
        if (logMissingAdb) {
            DESK2XR_LOG_INFO("[usb] adb.exe not found; USB wired ADB bridge disabled until platform-tools is available");
        } else if (!foundAdbNow.empty()) {
            DESK2XR_LOG_INFO("[usb] adb.exe found: %s", foundAdbNow.c_str());
        }
        if (adbPath.empty()) return;

        std::string devOut, err;
        bool timedOut = false;
        bool connRefused = false;
        if (!adb_query("host:devices", devOut, err, true, timedOut, connRefused, 4000)) {
            if (timedOut) {
                hungStreak_++;
                if (hungStreak_ >= 4) {
                    DESK2XR_LOG_WARN("[usb] ADB server hung (%d), killing adb.exe and restarting...", hungStreak_);
                    kill_all_adb_processes();
                    hungStreak_ = 0;
                    restart_adb_server(adbPath);
                }
            } else if (connRefused) {
                restart_adb_server(adbPath);
                adb_query("host:devices", devOut, err, true, timedOut, connRefused, 4000);
            }
        } else {
            hungStreak_ = 0;
        }

        std::string foundSerial;
        std::vector<std::string> wirelessSerials;
        bool sawOffline = false;
        if (!devOut.empty()) {
            std::istringstream iss(devOut);
            std::string line;
            while (std::getline(iss, line)) {
                while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) {
                    line.pop_back();
                }
                if (line.empty()) continue;
                auto tab = line.find('\t');
                if (tab == std::string::npos) continue;
                std::string serial = line.substr(0, tab);
                std::string state = line.substr(tab + 1);
                if (state == "device" && is_usb_serial(serial)) {
                    if (foundSerial.empty() && is_xr_usb_serial(serial)) {
                        foundSerial = serial;
                    }
                    continue;
                }
                if (state == "device" && !is_usb_serial(serial)) {
                    wirelessSerials.push_back(serial);
                    continue;
                }
                if (state == "offline" && (is_usb_serial(serial) || serial.find("no serial") != std::string::npos)) {
                    sawOffline = true;
                }
            }
        }

        if (foundSerial.empty() && sawOffline) {
            offlineStreak_++;
            if (offlineStreak_ >= 2) {
                adb_reconnect_offline();
            }
            if (offlineStreak_ == 8) {
                DESK2XR_LOG_WARN("[usb] USB device stuck offline, restarting adb server...");
                kill_all_adb_processes();
                restart_adb_server(adbPath);
            }
        } else {
            offlineStreak_ = 0;
        }

        bool reverseActive = false;
        std::string lastErr = err;

        if (!foundSerial.empty()) {
            cleanedWirelessReverse_ = false;
            constexpr int kDefaultPort = 49152;
            const std::string localSpec = "tcp:" + std::to_string(port_);
            std::vector<std::string> remoteSpecs;
            remoteSpecs.push_back(localSpec);
            if (port_ != kDefaultPort) {
                remoteSpecs.push_back("tcp:" + std::to_string(kDefaultPort));
            }
            const bool newlyAttached = (activeUsbSerial_ != foundSerial);
            std::string revList;
            bool revTimedOut = false;
            bool haveRevList = false;
            if (!newlyAttached) {
                haveRevList = adb_transport_query(foundSerial, "reverse:list-forward", revList, lastErr, true, revTimedOut, 3000);
            }
            if (!revTimedOut) {
                bool realPortOk = false;
                for (size_t i = 0; i < remoteSpecs.size(); ++i) {
                    const std::string& remoteSpec = remoteSpecs[i];
                    const std::string exactEntry = remoteSpec + " " + localSpec;
                    bool portOk = haveRevList && (revList.find(exactEntry) != std::string::npos);
                    if (!portOk && !revTimedOut) {
                        std::string revOut;
                        std::string fwdCmd = "reverse:forward:" + remoteSpec + ";" + localSpec;
                        std::string portErr;
                        if (adb_transport_query(foundSerial, fwdCmd, revOut, portErr, false, revTimedOut, 3000)) {
                            portOk = true;
                            if (i == 0) {
                                lastErr.clear();
                            }
                        } else if (i == 0) {
                            lastErr = portErr;
                        } else {
                            DESK2XR_LOG_WARN("[usb] Fallback adb reverse %s -> %s failed: %s", remoteSpec.c_str(), localSpec.c_str(), portErr.c_str());
                        }
                    }
                    if (i == 0) {
                        realPortOk = portOk;
                        if (!realPortOk) {
                            break;
                        }
                    }
                }
                reverseActive = realPortOk;
            }
            if (reverseActive) {
                activeUsbSerial_ = foundSerial;
            }
            if (revTimedOut) {
                hungStreak_++;
            }
        } else {
            if ((!activeUsbSerial_.empty() || !cleanedWirelessReverse_) && !wirelessSerials.empty()) {
                constexpr int kDefaultPort = 49152;
                std::vector<std::string> cleanupSpecs;
                cleanupSpecs.push_back("tcp:" + std::to_string(kDefaultPort));
                if (port_ != kDefaultPort) {
                    cleanupSpecs.push_back("tcp:" + std::to_string(port_));
                }
                for (const auto& ws : wirelessSerials) {
                    std::string revList, kErr;
                    bool kTo = false;
                    if (adb_transport_query(ws, "reverse:list-forward", revList, kErr, true, kTo, 1500)) {
                        for (const auto& spec : cleanupSpecs) {
                            if (revList.find(spec) != std::string::npos) {
                                std::string kOut;
                                if (adb_transport_query(ws, "reverse:killforward:" + spec, kOut, kErr, false, kTo, 1500)) {
                                    DESK2XR_LOG_INFO("[usb] Removed stale reverse %s from wireless ADB transport (%s)", spec.c_str(), ws.c_str());
                                }
                            }
                        }
                    }
                }
                cleanedWirelessReverse_ = true;
            }
            activeUsbSerial_.clear();
            if (devOut.empty() && lastErr.empty()) {
                lastErr = "no usb device";
            }
        }

        bool changed = false;
        bool errChanged = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (status_.usb_connected != (!foundSerial.empty()) ||
                status_.reverse_active != reverseActive ||
                status_.device_serial != foundSerial) {
                changed = true;
            }
            if (!lastErr.empty() && lastErr != "no usb device" && status_.last_error != lastErr) {
                errChanged = true;
            }
            status_.usb_connected = !foundSerial.empty();
            status_.reverse_active = reverseActive;
            status_.device_serial = foundSerial;
            status_.last_error = lastErr;
        }

        if (changed) {
            if (!foundSerial.empty() && reverseActive) {
                DESK2XR_LOG_INFO("[usb] Wired USB device connected -> adb reverse tcp:%d active", port_);
                adb_grant_write_secure_settings(foundSerial);
            } else if (!foundSerial.empty()) {
                DESK2XR_LOG_WARN("[usb] Wired USB device reverse failed: %s", lastErr.c_str());
            } else {
                DESK2XR_LOG_INFO("[usb] Wired USB device disconnected");
            }
        } else if (errChanged) {
            DESK2XR_LOG_WARN("[usb] bridge status: %s", lastErr.c_str());
        }
    }

    bool loggedMissingAdb_ = false;
    bool loggedFoundAdb_ = false;
    std::string activeUsbSerial_;
    bool cleanedWirelessReverse_ = false;
    std::mutex xrCacheMu_;
    std::unordered_map<std::string, bool> xrCache_;

    void run_loop() {
        while (running_.load()) {
            poll_once();
            if (!running_.load()) break;
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait_for(lk, std::chrono::seconds(2), [this]() {
                return !running_.load() || forcePoll_.exchange(false);
            });
        }
    }
};

} // namespace desk2xr
