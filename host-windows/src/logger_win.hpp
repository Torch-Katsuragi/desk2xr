#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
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

inline std::string get_programdata_desk2xr_dir() {
    std::wstring baseW;
    wchar_t* p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramData, 0, nullptr, &p)) && p) {
        baseW = p;
        CoTaskMemFree(p);
    } else {
        baseW = L"C:\\ProgramData";
    }
    while (!baseW.empty() && (baseW.back() == L'\\' || baseW.back() == L'/')) {
        baseW.pop_back();
    }
    std::wstring dirW = baseW + L"\\Desk2XRHost";
    CreateDirectoryW(dirW.c_str(), nullptr);
    return wide_to_utf8_log(dirW);
}

inline std::string read_log_file_tail_utf8(const std::wstring& pathW, size_t maxLines = 200, size_t maxBytes = 65536) {
    if (pathW.empty() || maxLines == 0 || maxBytes == 0) return {};
    HANDLE hFile = CreateFileW(
        pathW.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (hFile == INVALID_HANDLE_VALUE) return {};

    LARGE_INTEGER fileSize{};
    if (!GetFileSizeEx(hFile, &fileSize) || fileSize.QuadPart <= 0) {
        CloseHandle(hFile);
        return {};
    }
    LONGLONG startOff = 0;
    if (fileSize.QuadPart > static_cast<LONGLONG>(maxBytes)) {
        startOff = fileSize.QuadPart - static_cast<LONGLONG>(maxBytes);
    }
    LARGE_INTEGER liPos{};
    liPos.QuadPart = startOff;
    SetFilePointerEx(hFile, liPos, nullptr, FILE_BEGIN);

    DWORD toRead = static_cast<DWORD>(std::min<LONGLONG>(fileSize.QuadPart - startOff, static_cast<LONGLONG>(maxBytes)));
    std::string buf(toRead, '\0');
    DWORD got = 0;
    if (!ReadFile(hFile, buf.data(), toRead, &got, nullptr)) {
        CloseHandle(hFile);
        return {};
    }
    CloseHandle(hFile);
    buf.resize(got);
    if (buf.empty()) return {};

    if (startOff > 0) {
        size_t firstNl = buf.find('\n');
        if (firstNl != std::string::npos && firstNl + 1 < buf.size()) {
            buf.erase(0, firstNl + 1);
        }
    }

    size_t lines = 0;
    size_t cutPos = 0;
    for (size_t i = buf.size(); i > 0; --i) {
        if (buf[i - 1] == '\n') {
            if (i < buf.size()) {
                ++lines;
                if (lines >= maxLines) {
                    cutPos = i;
                    break;
                }
            }
        }
    }
    if (cutPos > 0) {
        buf.erase(0, cutPos);
    }
    return buf;
}

class HostLogger {
public:
    static HostLogger& instance() {
        static HostLogger inst;
        return inst;
    }

    void init(const std::string& dataDirUtf8, const wchar_t* baseNameW = L"desk2xr-host") {
        shutdown();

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

        std::wstring logName = (baseNameW && *baseNameW) ? baseNameW : L"desk2xr-host";
        {
            std::lock_guard<std::mutex> flk(fileMu_);
            logDirW_ = logsDirW;
            logPathW_ = logsDirW + L"\\" + logName + L".log";
            prevLogPathW_ = logsDirW + L"\\" + logName + L".prev.log";
            bytesWrittenSinceCheck_ = 0;
            rotate_if_needed_unlocked();
            file_ = _wfopen(logPathW_.c_str(), L"ab");
        }
        {
            std::lock_guard<std::mutex> qlk(queueMu_);
            cachedLogPathW_ = logPathW_;
            queue_.clear();
            droppedLines_ = 0;
            enqueuedSeq_ = 0;
            flushedSeq_ = 0;
            stopWriter_ = false;
            initialized_ = true;
            writerThread_ = std::thread([this]() { writer_loop(); });
        }
    }

    void flush(int timeoutMs = 50) {
        std::unique_lock<std::mutex> qlk(queueMu_);
        if (!initialized_) return;
        uint64_t targetSeq = enqueuedSeq_;
        if (flushedSeq_ >= targetSeq) return;
        flushCv_.wait_for(qlk, std::chrono::milliseconds(std::max(1, timeoutMs)), [this, targetSeq]() {
            return flushedSeq_ >= targetSeq || !initialized_ || stopWriter_;
        });
    }

    void shutdown() {
        std::thread toJoin;
        {
            std::lock_guard<std::mutex> qlk(queueMu_);
            stopWriter_ = true;
            initialized_ = false;
            if (writerThread_.joinable()) {
                toJoin = std::move(writerThread_);
            }
        }
        cv_.notify_all();
        flushCv_.notify_all();
        if (toJoin.joinable()) {
            toJoin.join();
        }
        std::lock_guard<std::mutex> flk(fileMu_);
        close_unlocked();
    }

    std::wstring log_path_w() const {
        std::lock_guard<std::mutex> qlk(queueMu_);
        return cachedLogPathW_;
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
        std::lock_guard<std::mutex> lk(throttleMu_);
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

        const bool isWarnOrErr = level && (level[0] == 'W' || level[0] == 'E');
        std::string fullLine;
        bool queued = false;
        {
            std::unique_lock<std::mutex> qlk(queueMu_);
            SYSTEMTIME st{};
            GetLocalTime(&st);
            char linePrefix[64]{};
            std::snprintf(linePrefix, sizeof(linePrefix), "[%04u-%02u-%02u %02u:%02u:%02u.%03u] [%s] ",
                          st.wYear, st.wMonth, st.wDay,
                          st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                          level ? level : "INFO");
            fullLine.reserve(std::strlen(linePrefix) + std::strlen(msgBuf.data()) + 2u);
            fullLine.append(linePrefix);
            fullLine.append(msgBuf.data());
            fullLine.push_back('\n');

            if (initialized_ && !stopWriter_) {
                if (queue_.size() >= kMaxQueuedLines) {
                    queue_.pop_front();
                    ++droppedLines_;
                }
                const uint64_t seq = ++enqueuedSeq_;
                queue_.push_back(LogEntry{ std::move(fullLine), isWarnOrErr, seq });
                queued = true;
            }
        }
        if (queued) {
            cv_.notify_one();
            return;
        }

        FILE* consoleOut = isWarnOrErr ? stderr : stdout;
        std::fwrite(fullLine.data(), 1, fullLine.size(), consoleOut);
        std::fflush(consoleOut);
    }

private:
    struct LogEntry {
        std::string line;
        bool isWarnOrErr = false;
        uint64_t seq = 0;
    };
    static constexpr size_t kMaxQueuedLines = 4096;

    HostLogger() = default;
    ~HostLogger() { shutdown(); }

    void writer_loop() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        std::vector<LogEntry> batch;
        batch.reserve(64);
        for (;;) {
            batch.clear();
            size_t dropped = 0;
            {
                std::unique_lock<std::mutex> qlk(queueMu_);
                cv_.wait(qlk, [this]() { return stopWriter_ || !queue_.empty(); });
                if (queue_.empty() && stopWriter_) {
                    break;
                }
                while (!queue_.empty()) {
                    batch.push_back(std::move(queue_.front()));
                    queue_.pop_front();
                }
                dropped = droppedLines_;
                droppedLines_ = 0;
            }
            if (batch.empty()) continue;

            {
                std::lock_guard<std::mutex> flk(fileMu_);
                if (!file_ && !logPathW_.empty()) {
                    file_ = _wfopen(logPathW_.c_str(), L"ab");
                }
                if (file_ && dropped > 0) {
                    char dropNotice[96]{};
                    std::snprintf(dropNotice, sizeof(dropNotice),
                                  "[WARN] [logger] dropped %zu lines during disk stall\n", dropped);
                    std::fwrite(dropNotice, 1, std::strlen(dropNotice), file_);
                }
                for (const auto& item : batch) {
                    if (file_) {
                        if (bytesWrittenSinceCheck_ >= 65536) {
                            bytesWrittenSinceCheck_ = 0;
                            rotate_if_needed_unlocked();
                            if (!file_) {
                                file_ = _wfopen(logPathW_.c_str(), L"ab");
                            }
                        }
                        if (file_) {
                            std::fwrite(item.line.data(), 1, item.line.size(), file_);
                            bytesWrittenSinceCheck_ += item.line.size();
                        }
                    }
                    FILE* consoleOut = item.isWarnOrErr ? stderr : stdout;
                    std::fwrite(item.line.data(), 1, item.line.size(), consoleOut);
                }
                if (file_) {
                    std::fflush(file_);
                }
                std::fflush(stdout);
                std::fflush(stderr);
            }

            {
                std::lock_guard<std::mutex> qlk(queueMu_);
                if (batch.back().seq > flushedSeq_) {
                    flushedSeq_ = batch.back().seq;
                }
            }
            flushCv_.notify_all();
        }
    }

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

    mutable std::mutex queueMu_;
    std::condition_variable cv_;
    std::condition_variable flushCv_;
    std::deque<LogEntry> queue_;
    size_t droppedLines_ = 0;
    uint64_t enqueuedSeq_ = 0;
    uint64_t flushedSeq_ = 0;
    bool initialized_ = false;
    bool stopWriter_ = false;
    std::thread writerThread_;
    std::wstring cachedLogPathW_;

    std::mutex fileMu_;
    FILE* file_ = nullptr;
    size_t bytesWrittenSinceCheck_ = 0;
    std::wstring logDirW_;
    std::wstring logPathW_;
    std::wstring prevLogPathW_;

    std::mutex throttleMu_;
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

    HostLogger::instance().init(wide_to_utf8_log(testDirW), L"desk2xr-selftest");
    HostLogger::instance().write("INFO", "self-test logger probe: %s", arch.c_str());
    {
        std::vector<std::thread> workers;
        for (int t = 0; t < 4; ++t) {
            workers.emplace_back([t]() {
                for (int i = 0; i < 25; ++i) {
                    HostLogger::instance().write("INFO", "async-burst t=%d i=%d", t, i);
                }
            });
        }
        for (auto& w : workers) w.join();
    }
    HostLogger::instance().flush(1000);
    HostLogger::instance().write("INFO", "self-test tail line 2");
    std::wstring logFile = HostLogger::instance().log_path_w();
    HostLogger::instance().shutdown();

    bool ok = false;
    std::string content = read_log_file_tail_utf8(logFile, 120, 16384);
    std::string tail1 = read_log_file_tail_utf8(logFile, 1, 4096);
    ok = (content.find("self-test logger probe") != std::string::npos) &&
         (content.find("async-burst t=3 i=24") != std::string::npos) &&
         (content.find("[INFO]") != std::string::npos) &&
         (tail1.find("self-test tail line 2") != std::string::npos) &&
         (tail1.find("self-test logger probe") == std::string::npos);

    std::wstring logsSubW = testDirW + L"\\logs";
    DeleteFileW(logFile.c_str());
    DeleteFileW((logsSubW + L"\\desk2xr-selftest.prev.log").c_str());
    RemoveDirectoryW(logsSubW.c_str());
    RemoveDirectoryW(testDirW.c_str());
    return ok;
}

} // namespace desk2xr

#define DESK2XR_LOG_INFO(fmt, ...) ::desk2xr::HostLogger::instance().write("INFO", fmt, ##__VA_ARGS__)
#define DESK2XR_LOG_WARN(fmt, ...) ::desk2xr::HostLogger::instance().write("WARN", fmt, ##__VA_ARGS__)
#define DESK2XR_LOG_ERR(fmt, ...)  ::desk2xr::HostLogger::instance().write("ERROR", fmt, ##__VA_ARGS__)
