#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace kokage {

class UsbBridgeWatcher {
public:
    UsbBridgeWatcher() = default;
    ~UsbBridgeWatcher() { stop(); }

    void start(uint16_t tcpPort) {
        stop();
        m_tcpPort = tcpPort;
        m_stop.store(false);
        m_adbPath = resolve_adb_path();
        m_thread = std::thread(&UsbBridgeWatcher::loop, this);
    }

    void stop() {
        m_stop.store(true);
        if (m_thread.joinable()) {
            m_thread.join();
        }
        m_wiredSerials.clear();
    }

private:
    static std::wstring resolve_adb_path() {
        const wchar_t* fixed = L"C:\\Android\\Sdk\\platform-tools\\adb.exe";
        if (GetFileAttributesW(fixed) != INVALID_FILE_ATTRIBUTES) {
            return fixed;
        }
        wchar_t localApp[MAX_PATH]{};
        DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            std::wstring p = std::wstring(localApp) + L"\\Android\\Sdk\\platform-tools\\adb.exe";
            if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) {
                return p;
            }
        }
        return L"adb.exe";
    }

    static bool run_process_silent(const std::wstring& cmdLine, std::string& stdOut, DWORD timeoutMs = 3000) {
        stdOut.clear();
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;

        HANDLE hRead = nullptr, hWrite = nullptr;
        if (!CreatePipe(&hRead, &hWrite, &sa, 0)) {
            return false;
        }
        SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.hStdOutput = hWrite;
        si.hStdError = hWrite;
        si.wShowWindow = SW_HIDE;

        PROCESS_INFORMATION pi{};
        std::wstring mutableCmd = cmdLine;
        BOOL ok = CreateProcessW(
            nullptr,
            mutableCmd.data(),
            nullptr,
            nullptr,
            TRUE,
            CREATE_NO_WINDOW,
            nullptr,
            nullptr,
            &si,
            &pi
        );
        CloseHandle(hWrite);

        if (!ok) {
            CloseHandle(hRead);
            return false;
        }

        WaitForSingleObject(pi.hProcess, timeoutMs);
        DWORD exitCode = 1;
        GetExitCodeProcess(pi.hProcess, &exitCode);

        char buf[1024];
        DWORD avail = 0;
        while (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            DWORD bytesRead = 0;
            if (!ReadFile(hRead, buf, sizeof(buf) - 1, &bytesRead, nullptr) || bytesRead == 0) break;
            stdOut.append(buf, bytesRead);
        }

        CloseHandle(hRead);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return exitCode == 0;
    }

    static std::wstring utf8_to_wide_usb(const std::string& s) {
        if (s.empty()) return {};
        int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        if (len <= 0) return {};
        std::wstring out(len, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
        return out;
    }

    static bool is_physical_usb_serial(const std::string& serial) {
        if (serial.empty()) return false;
        if (serial.find(':') != std::string::npos) return false;
        if (serial.find("._adb-") != std::string::npos) return false;
        if (serial.rfind("emulator-", 0) == 0) return false;
        return true;
    }

    void loop() {
        int tick = 0;
        std::wstring portStr = std::to_wstring(m_tcpPort);
        std::string portMarker = "tcp:" + std::to_string(m_tcpPort);

        while (!m_stop.load()) {
            std::string out;
            std::wstring devCmd = L"\"" + m_adbPath + L"\" devices";
            if (run_process_silent(devCmd, out, 2500)) {
                std::set<std::string> currentUsb;
                std::istringstream iss(out);
                std::string line;
                while (std::getline(iss, line)) {
                    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
                        line.pop_back();
                    }
                    size_t tab = line.find('\t');
                    if (tab == std::string::npos) continue;
                    std::string serial = line.substr(0, tab);
                    std::string state = line.substr(tab + 1);
                    if (state == "device" && is_physical_usb_serial(serial)) {
                        currentUsb.insert(serial);
                    }
                }

                for (const auto& s : currentUsb) {
                    bool isNew = (m_wiredSerials.find(s) == m_wiredSerials.end());
                    bool needVerify = isNew || ((tick % 4) == 0);
                    if (!needVerify) continue;

                    std::wstring serW = utf8_to_wide_usb(s);
                    bool alreadyReversed = false;
                    if (!isNew) {
                        std::string revList;
                        std::wstring listCmd = L"\"" + m_adbPath + L"\" -s \"" + serW + L"\" reverse --list";
                        if (run_process_silent(listCmd, revList, 2000) &&
                            revList.find(portMarker) != std::string::npos) {
                            alreadyReversed = true;
                        }
                    }

                    if (!alreadyReversed) {
                        std::string revOut;
                        std::wstring revCmd = L"\"" + m_adbPath + L"\" -s \"" + serW +
                                              L"\" reverse tcp:" + portStr + L" tcp:" + portStr;
                        if (run_process_silent(revCmd, revOut, 2500)) {
                            if (isNew) {
                                std::printf("[usb] Wired USB device connected (%s) -> adb reverse tcp:%u active\n",
                                            s.c_str(), m_tcpPort);
                                std::fflush(stdout);
                            }
                        }
                    }
                }

                for (const auto& prev : m_wiredSerials) {
                    if (currentUsb.find(prev) == currentUsb.end()) {
                        std::printf("[usb] Wired USB device disconnected (%s)\n", prev.c_str());
                        std::fflush(stdout);
                    }
                }
                m_wiredSerials = std::move(currentUsb);
            }

            tick++;
            for (int i = 0; i < 25 && !m_stop.load(); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    }

    uint16_t m_tcpPort = 49152;
    std::wstring m_adbPath;
    std::atomic<bool> m_stop{ false };
    std::thread m_thread;
    std::set<std::string> m_wiredSerials;
};

} // namespace kokage
