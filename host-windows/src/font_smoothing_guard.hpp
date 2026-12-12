#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

namespace kokage {

class FontSmoothingGuard {
public:
    FontSmoothingGuard(std::string exeDir, std::function<size_t()> activeVideoStreamsFn, bool initialEnabled = true)
        : m_backupPath(exeDir + "\\font_smoothing_backup.json"),
          m_activeStreamsFn(std::move(activeVideoStreamsFn)),
          m_enabled(initialEnabled) {}

    ~FontSmoothingGuard() { stop(); }

    void start() {
        m_stop.store(false);
        recover_stale_backup();
        m_worker = std::thread(&FontSmoothingGuard::loop, this);
    }

    void stop() {
        if (m_stop.exchange(true)) return;
        if (m_worker.joinable()) {
            m_worker.join();
        }
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_overridden) {
            restore_locked();
        }
    }

    bool is_enabled() const { return m_enabled.load(); }

    bool is_active() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_overridden;
    }

    void set_enabled(bool en) {
        m_enabled.store(en);
        if (!en) {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (m_overridden) {
                restore_locked();
            }
        }
    }

private:
    static bool query_system_smoothing(BOOL& outEnabled, UINT& outType) {
        outEnabled = TRUE;
        outType = FE_FONTSMOOTHINGCLEARTYPE;
        BOOL ok1 = SystemParametersInfoW(SPI_GETFONTSMOOTHING, 0, &outEnabled, 0);
        BOOL ok2 = SystemParametersInfoW(SPI_GETFONTSMOOTHINGTYPE, 0, &outType, 0);
        return ok1 && ok2;
    }

    static bool apply_system_smoothing(BOOL enabled, UINT type) {
        BOOL ok1 = SystemParametersInfoW(
            SPI_SETFONTSMOOTHING,
            enabled ? TRUE : FALSE,
            nullptr,
            SPIF_UPDATEINIFILE
        );
        BOOL ok2 = SystemParametersInfoW(
            SPI_SETFONTSMOOTHINGTYPE,
            0,
            reinterpret_cast<PVOID>(static_cast<UINT_PTR>(type)),
            SPIF_UPDATEINIFILE
        );
        DWORD_PTR res = 0;
        SendMessageTimeoutW(
            HWND_BROADCAST,
            WM_SETTINGCHANGE,
            SPI_SETFONTSMOOTHINGTYPE,
            reinterpret_cast<LPARAM>(L"WindowMetrics"),
            SMTO_ABORTIFHUNG | SMTO_NORMAL,
            100,
            &res
        );
        return ok1 && ok2;
    }

    static int parse_int_field(const std::string& json, const char* key, int defVal) {
        std::string pat = std::string("\"") + key + "\"";
        size_t pos = json.find(pat);
        if (pos == std::string::npos) return defVal;
        pos = json.find(':', pos + pat.size());
        if (pos == std::string::npos) return defVal;
        pos++;
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '"')) pos++;
        if (pos >= json.size()) return defVal;
        char* endPtr = nullptr;
        long v = std::strtol(json.c_str() + pos, &endPtr, 10);
        if (endPtr == json.c_str() + pos) return defVal;
        return static_cast<int>(v);
    }

    void recover_stale_backup() {
        std::ifstream ifs(m_backupPath, std::ios::binary);
        if (!ifs) return;
        std::ostringstream ss;
        ss << ifs.rdbuf();
        ifs.close();
        std::string content = ss.str();
        int origSmooth = parse_int_field(content, "orig_smoothing", 1);
        int origType = parse_int_field(content, "orig_type", FE_FONTSMOOTHINGCLEARTYPE);
        if (origType != FE_FONTSMOOTHINGSTANDARD && origType != FE_FONTSMOOTHINGCLEARTYPE) {
            origType = FE_FONTSMOOTHINGCLEARTYPE;
        }
        apply_system_smoothing(origSmooth != 0 ? TRUE : FALSE, static_cast<UINT>(origType));
        DeleteFileA(m_backupPath.c_str());
        std::printf("[cleartype] Recovered stale font smoothing backup (enabled=%d type=%d)\n", origSmooth, origType);
        std::fflush(stdout);
    }

    void save_backup(BOOL origEnabled, UINT origType) {
        std::ofstream ofs(m_backupPath, std::ios::trunc | std::ios::binary);
        if (!ofs) return;
        ofs << "{\"orig_smoothing\":" << (origEnabled ? 1 : 0)
            << ",\"orig_type\":" << origType << "}\n";
    }

    void restore_locked() {
        apply_system_smoothing(m_origEnabled, m_origType);
        DeleteFileA(m_backupPath.c_str());
        m_overridden = false;
        std::printf("[cleartype] Restored original Windows font smoothing (enabled=%d type=%u)\n",
                    m_origEnabled ? 1 : 0, m_origType);
        std::fflush(stdout);
    }

    void loop() {
        auto zeroSince = std::chrono::steady_clock::now();
        bool countingZero = false;

        while (!m_stop.load()) {
            for (int i = 0; i < 5 && !m_stop.load(); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            if (m_stop.load()) break;

            bool en = m_enabled.load();
            size_t active = m_activeStreamsFn ? m_activeStreamsFn() : 0;

            std::lock_guard<std::mutex> lk(m_mtx);
            if (en && active > 0) {
                countingZero = false;
                if (!m_overridden) {
                    BOOL origEn = TRUE;
                    UINT origType = FE_FONTSMOOTHINGCLEARTYPE;
                    query_system_smoothing(origEn, origType);
                    m_origEnabled = origEn;
                    m_origType = origType;
                    save_backup(origEn, origType);
                    if (!origEn || origType != FE_FONTSMOOTHINGSTANDARD) {
                        apply_system_smoothing(TRUE, FE_FONTSMOOTHINGSTANDARD);
                    }
                    m_overridden = true;
                    std::printf("[cleartype] Switched font smoothing to Grayscale for crisp 4:2:0 AR text\n");
                    std::fflush(stdout);
                }
            } else if (m_overridden) {
                if (!en) {
                    countingZero = false;
                    restore_locked();
                } else {
                    auto now = std::chrono::steady_clock::now();
                    if (!countingZero) {
                        countingZero = true;
                        zeroSince = now;
                    } else if (now - zeroSince >= std::chrono::milliseconds(3000)) {
                        countingZero = false;
                        restore_locked();
                    }
                }
            } else {
                countingZero = false;
            }
        }
    }

    std::string m_backupPath;
    std::function<size_t()> m_activeStreamsFn;
    std::atomic<bool> m_enabled{ true };
    std::atomic<bool> m_stop{ false };
    mutable std::mutex m_mtx;
    bool m_overridden = false;
    BOOL m_origEnabled = TRUE;
    UINT m_origType = FE_FONTSMOOTHINGCLEARTYPE;
    std::thread m_worker;
};

} // namespace kokage
