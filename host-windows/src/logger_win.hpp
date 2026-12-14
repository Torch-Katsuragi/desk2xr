#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace desk2xr {

inline std::wstring utf8_to_wide_log(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

inline std::string wide_to_utf8_log(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

class HostLogger {
public:
    static HostLogger& instance() {
        static HostLogger inst;
        return inst;
    }

    void init(const std::string& dataDirUtf8) {
        std::lock_guard<std::mutex> lk(mu_);
        close_unlocked();

        std::wstring baseW = utf8_to_wide_log(dataDirUtf8);
        if (baseW.empty()) {
            wchar_t tmp[MAX_PATH]{};
            DWORD n = GetTempPathW(MAX_PATH, tmp);
            baseW.assign(tmp, n);
            while (!baseW.empty() && (baseW.back() == L'\\' || baseW.back() == L'/')) {
                baseW.pop_back();
            }
        }
        while (!baseW.empty() && (baseW.back() == L'\\' || baseW.back() == L'/')) {
            baseW.pop_back();
        }
        CreateDirectoryW(baseW.c_str(), nullptr);

        std::wstring logsDirW = baseW + L"\\logs";
        CreateDirectoryW(logsDirW.c_str(), nullptr);

        logDirW_ = logsDirW;
        logPathW_ = logsDirW + L"\\desk2xr-host.log";
        prevLogPathW_ = logsDirW + L"\\desk2xr-host.prev.log";

        rotate_if_needed_unlocked();
        file_ = _wfopen(logPathW_.c_str(), L"ab");
        initialized_ = true;
    }

    void shutdown() {
        std::lock_guard<std::mutex> lk(mu_);
        close_unlocked();
        initialized_ = false;
    }

    std::wstring log_path_w() const {
        std::lock_guard<std::mutex> lk(mu_);
        return logPathW_;
    }

    std::string log_path_utf8() const {
        return wide_to_utf8_log(log_path_w());
    }

    static const char* machine_arch_name(USHORT machine) {
        switch (machine) {
            case IMAGE_FILE_MACHINE_AMD64: return "x64";
            case IMAGE_FILE_MACHINE_ARM64: return "ARM64";
            case IMAGE_FILE_MACHINE_I386: return "x86";
            case IMAGE_FILE_MACHINE_ARMNT: return "ARM32";
            case IMAGE_FILE_MACHINE_UNKNOWN: return "Native";
            default: return "Other";
        }
    }

    static std::string detect_arch_summary() {
        DWORD major = 0, minor = 0, build = 0;
        HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
        if (hNtdll) {
            using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOEXW*);
            auto pRtlGetVersion = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(hNtdll, "RtlGetVersion"));
            if (pRtlGetVersion) {
                OSVERSIONINFOEXW ovi{};
                ovi.dwOSVersionInfoSize = sizeof(ovi);
                if (pRtlGetVersion(&ovi) == 0) {
                    major = ovi.dwMajorVersion;
                    minor = ovi.dwMinorVersion;
                    build = ovi.dwBuildNumber;
                }
            }
        }

        const char* procArch =
#if defined(_M_ARM64) || defined(__aarch64__)
            "ARM64";
#elif defined(_M_AMD64) || defined(__x86_64__)
            "x64";
#else
            "x86";
#endif

        std::string nativeArch = procArch;
        bool emulated = false;

        HMODULE hKernel = GetModuleHandleW(L"kernel32.dll");
        if (hKernel) {
            using IsWow64Process2Fn = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
            auto pIsWow64Process2 = reinterpret_cast<IsWow64Process2Fn>(GetProcAddress(hKernel, "IsWow64Process2"));
            if (pIsWow64Process2) {
                USHORT procMachine = IMAGE_FILE_MACHINE_UNKNOWN;
                USHORT nativeMachine = IMAGE_FILE_MACHINE_UNKNOWN;
                if (pIsWow64Process2(GetCurrentProcess(), &procMachine, &nativeMachine)) {
                    if (nativeMachine != IMAGE_FILE_MACHINE_UNKNOWN) {
                        nativeArch = machine_arch_name(nativeMachine);
                    }
                    if (procMachine != IMAGE_FILE_MACHINE_UNKNOWN) {
                        procArch = machine_arch_name(procMachine);
                    }
                    if (nativeArch != procArch) {
                        emulated = true;
                    }
                }
            } else {
                SYSTEM_INFO si{};
                GetNativeSystemInfo(&si);
                if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64) nativeArch = "ARM64";
                else if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64) nativeArch = "x64";
                else if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_INTEL) nativeArch = "x86";
                if (nativeArch != procArch) {
                    emulated = true;
                }
            }
        }

        char buf[160]{};
        if (major > 0) {
            std::snprintf(buf, sizeof(buf), "Win %lu.%lu.%lu | Process=%s Native=%s%s",
                          static_cast<unsigned long>(major),
                          static_cast<unsigned long>(minor),
                          static_cast<unsigned long>(build),
                          procArch,
                          nativeArch.c_str(),
                          emulated ? " (Emulated)" : "");
        } else {
            std::snprintf(buf, sizeof(buf), "Windows | Process=%s Native=%s%s",
                          procArch,
                          nativeArch.c_str(),
                          emulated ? " (Emulated)" : "");
        }
        return std::string(buf);
    }

    bool should_log_throttled(const std::string& throttleKey, int intervalMs) {
        auto now = std::chrono::steady_clock::now();
        std::lock_guard<std::mutex> lk(mu_);
        auto it = throttleLast_.find(throttleKey);
        if (it != throttleLast_.end()) {
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second).count();
            if (elapsed < intervalMs) {
                return false;
            }
        }
        if (throttleLast_.size() > 256) {
            throttleLast_.clear();
        }
        throttleLast_[throttleKey] = now;
        return true;
    }

    void write(const char* level, const char* fmt, ...) {
        va_list args;
        va_start(args, fmt);
        write_v(level, fmt, args);
        va_end(args);
    }

    void write_v(const char* level, const char* fmt, va_list args) {
        std::vector<char> msgBuf(1024);
        va_list copy;
        va_copy(copy, args);
        int needed = std::vsnprintf(msgBuf.data(), msgBuf.size(), fmt, copy);
        va_end(copy);
        if (needed < 0) {
            msgBuf[0] = '\0';
        } else if (static_cast<size_t>(needed) >= msgBuf.size()) {
            msgBuf.resize(static_cast<size_t>(needed) + 1);
            std::vsnprintf(msgBuf.data(), msgBuf.size(), fmt, args);
        }

        SYSTEMTIME st{};
        GetLocalTime(&st);
        char linePrefix[64]{};
        std::snprintf(linePrefix, sizeof(linePrefix), "[%04u-%02u-%02u %02u:%02u:%02u.%03u] [%s] ",
                      st.wYear, st.wMonth, st.wDay,
                      st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                      level ? level : "INFO");

        std::string fullLine = std::string(linePrefix) + msgBuf.data() + "\n";

        std::lock_guard<std::mutex> lk(mu_);
        if (initialized_ && !file_ && !logPathW_.empty()) {
            file_ = _wfopen(logPathW_.c_str(), L"ab");
        }
        if (file_) {
            if (bytesWrittenSinceCheck_ >= 65536) {
                bytesWrittenSinceCheck_ = 0;
                rotate_if_needed_unlocked();
                if (!file_) {
                    file_ = _wfopen(logPathW_.c_str(), L"ab");
                }
            }
            if (file_) {
                std::fwrite(fullLine.data(), 1, fullLine.size(), file_);
                std::fflush(file_);
                bytesWrittenSinceCheck_ += fullLine.size();
            }
        }

        bool isWarnOrErr = level && (level[0] == 'W' || level[0] == 'E');
        FILE* consoleOut = isWarnOrErr ? stderr : stdout;
        std::fwrite(fullLine.data(), 1, fullLine.size(), consoleOut);
        std::fflush(consoleOut);
    }

private:
    HostLogger() = default;
    ~HostLogger() { shutdown(); }

    void close_unlocked() {
        if (file_) {
            std::fclose(file_);
            file_ = nullptr;
        }
    }

    void rotate_if_needed_unlocked() {
        if (logPathW_.empty() || prevLogPathW_.empty()) return;
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (!GetFileAttributesExW(logPathW_.c_str(), GetFileExInfoStandard, &fad)) {
            return;
        }
        ULONGLONG sz = (static_cast<ULONGLONG>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        constexpr ULONGLONG kMaxLogBytes = 2ULL * 1024ULL * 1024ULL;
        if (sz < kMaxLogBytes) return;
        close_unlocked();
        MoveFileExW(logPathW_.c_str(), prevLogPathW_.c_str(), MOVEFILE_REPLACE_EXISTING);
    }

    mutable std::mutex mu_;
    FILE* file_ = nullptr;
    bool initialized_ = false;
    size_t bytesWrittenSinceCheck_ = 0;
    std::wstring logDirW_;
    std::wstring logPathW_;
    std::wstring prevLogPathW_;
    std::unordered_map<std::string, std::chrono::steady_clock::time_point> throttleLast_;
};

inline bool test_logger_self_test() {
    std::string arch = HostLogger::detect_arch_summary();
    if (arch.empty() || arch.find("Process=") == std::string::npos || arch.find("Native=") == std::string::npos) {
        return false;
    }

    wchar_t tmpBase[MAX_PATH]{};
    DWORD n = GetTempPathW(MAX_PATH, tmpBase);
    if (n == 0 || n >= MAX_PATH) return false;
    std::wstring testDirW = std::wstring(tmpBase, n) + L"desk2xr_logger_selftest_" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(testDirW.c_str(), nullptr);

    HostLogger::instance().init(wide_to_utf8_log(testDirW));
    HostLogger::instance().write("INFO", "self-test logger probe: %s", arch.c_str());
    std::wstring logFile = HostLogger::instance().log_path_w();
    HostLogger::instance().shutdown();

    bool ok = false;
    FILE* f = _wfopen(logFile.c_str(), L"rb");
    if (f) {
        char buf[512]{};
        size_t got = std::fread(buf, 1, sizeof(buf) - 1, f);
        std::fclose(f);
        std::string content(buf, got);
        ok = (content.find("self-test logger probe") != std::string::npos) &&
             (content.find("[INFO]") != std::string::npos);
    }

    std::wstring logsSubW = testDirW + L"\\logs";
    DeleteFileW(logFile.c_str());
    DeleteFileW((logsSubW + L"\\desk2xr-host.prev.log").c_str());
    RemoveDirectoryW(logsSubW.c_str());
    RemoveDirectoryW(testDirW.c_str());
    return ok;
}

} // namespace desk2xr

#define DESK2XR_LOG_INFO(fmt, ...) ::desk2xr::HostLogger::instance().write("INFO", fmt, ##__VA_ARGS__)
#define DESK2XR_LOG_WARN(fmt, ...) ::desk2xr::HostLogger::instance().write("WARN", fmt, ##__VA_ARGS__)
#define DESK2XR_LOG_ERR(fmt, ...)  ::desk2xr::HostLogger::instance().write("ERROR", fmt, ##__VA_ARGS__)
