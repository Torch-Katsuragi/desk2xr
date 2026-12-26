#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "logger_win.hpp"
#include "text_json_win.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

struct HostToastNotification {
    uint64_t seq = 0;
    int64_t id = 0;
    std::string app;
    std::string title;
    std::string body;
    std::string tag;
    std::string group;
    int64_t ts_ms = 0;
};

namespace notif_detail {

inline std::string truncate_utf8_safe(const std::string& s, size_t maxBytes) {
    if (s.size() <= maxBytes) return s;
    size_t n = maxBytes;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0u) == 0x80u) {
        --n;
    }
    return s.substr(0, n);
}

inline void append_utf8_codepoint(std::string& out, uint32_t cp) {
    if (cp == 0 || cp > 0x10FFFFu) return;
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

inline std::string decode_xml_entities_and_cdata(const std::string& raw) {
    std::string s;
    s.reserve(raw.size());
    size_t pos = 0;
    while (pos < raw.size()) {
        if (raw.compare(pos, 9, "<![CDATA[") == 0) {
            size_t end = raw.find("]]>", pos + 9);
            if (end == std::string::npos) {
                s.append(raw, pos + 9, raw.size() - (pos + 9));
                break;
            }
            s.append(raw, pos + 9, end - (pos + 9));
            pos = end + 3;
            continue;
        }
        if (raw[pos] == '&') {
            size_t semi = raw.find(';', pos + 1);
            if (semi != std::string::npos && semi - pos <= 12) {
                std::string ent = raw.substr(pos + 1, semi - pos - 1);
                if (ent == "amp") { s.push_back('&'); pos = semi + 1; continue; }
                if (ent == "lt") { s.push_back('<'); pos = semi + 1; continue; }
                if (ent == "gt") { s.push_back('>'); pos = semi + 1; continue; }
                if (ent == "quot") { s.push_back('"'); pos = semi + 1; continue; }
                if (ent == "apos") { s.push_back('\''); pos = semi + 1; continue; }
                if (ent.size() >= 2 && ent[0] == '#') {
                    uint32_t cp = 0;
                    bool ok = false;
                    if (ent[1] == 'x' || ent[1] == 'X') {
                        ok = ent.size() >= 3;
                        for (size_t i = 2; ok && i < ent.size(); ++i) {
                            char c = ent[i];
                            if (c >= '0' && c <= '9') cp = (cp << 4) | static_cast<uint32_t>(c - '0');
                            else if (c >= 'a' && c <= 'f') cp = (cp << 4) | static_cast<uint32_t>(c - 'a' + 10);
                            else if (c >= 'A' && c <= 'F') cp = (cp << 4) | static_cast<uint32_t>(c - 'A' + 10);
                            else ok = false;
                        }
                    } else {
                        ok = true;
                        for (size_t i = 1; ok && i < ent.size(); ++i) {
                            char c = ent[i];
                            if (c >= '0' && c <= '9') cp = cp * 10u + static_cast<uint32_t>(c - '0');
                            else ok = false;
                        }
                    }
                    if (ok && cp > 0 && cp <= 0x10FFFFu) {
                        append_utf8_codepoint(s, cp);
                        pos = semi + 1;
                        continue;
                    }
                }
            }
        }
        s.push_back(raw[pos++]);
    }
    return s;
}

inline std::string trim_ascii_ws(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

inline bool is_attribution_attr(const std::string& attrsLower) {
    return attrsLower.find("placement=\"attribution\"") != std::string::npos ||
           attrsLower.find("placement='attribution'") != std::string::npos;
}

inline bool is_tag_name_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == ':';
}

inline int64_t filetime_to_unix_ms(int64_t ft) {
    // Windows FILETIME (100ns ticks since 1601-01-01) -> Unix ms.
    constexpr int64_t kEpochDiff100ns = 116444736000000000LL;
    if (ft <= kEpochDiff100ns) {
        auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        return static_cast<int64_t>(nowMs);
    }
    return (ft - kEpochDiff100ns) / 10000LL;
}

} // namespace notif_detail

inline bool parse_wpn_toast_xml(const std::string& xml, std::string& outTitle, std::string& outBody) {
    outTitle.clear();
    outBody.clear();
    if (xml.empty()) return false;

    std::string searchScope = xml;
    std::string xmlLower = ascii_lower_copy(xml);
    size_t bindOpen = xmlLower.find("<binding");
    if (bindOpen != std::string::npos) {
        size_t bindClose = xmlLower.find("</binding>", bindOpen);
        if (bindClose != std::string::npos) {
            searchScope = xml.substr(bindOpen, bindClose - bindOpen);
            xmlLower = xmlLower.substr(bindOpen, bindClose - bindOpen);
        }
    }

    std::vector<std::string> lines;
    std::string attributionFallback;
    size_t pos = 0;
    while (pos < searchScope.size()) {
        size_t lt = xmlLower.find("<text", pos);
        if (lt == std::string::npos) break;
        size_t afterName = lt + 5;
        if (afterName < searchScope.size() && notif_detail::is_tag_name_char(searchScope[afterName])) {
            pos = afterName;
            continue;
        }
        size_t gt = searchScope.find('>', afterName);
        if (gt == std::string::npos) break;
        // Skip self-closing <text .../>.
        size_t prev = gt;
        while (prev > afterName && (searchScope[prev - 1] == ' ' || searchScope[prev - 1] == '\t')) --prev;
        if (prev > afterName && searchScope[prev - 1] == '/') {
            pos = gt + 1;
            continue;
        }
        std::string attrsLower = ascii_lower_copy(searchScope.substr(afterName, gt - afterName));
        size_t closeTag = xmlLower.find("</text>", gt + 1);
        if (closeTag == std::string::npos) break;

        std::string innerRaw = searchScope.substr(gt + 1, closeTag - (gt + 1));
        std::string decoded = notif_detail::trim_ascii_ws(notif_detail::decode_xml_entities_and_cdata(innerRaw));
        if (!decoded.empty()) {
            if (notif_detail::is_attribution_attr(attrsLower)) {
                if (attributionFallback.empty()) attributionFallback = decoded;
            } else {
                lines.push_back(decoded);
            }
        }
        pos = closeTag + 7;
    }

    if (lines.empty() && !attributionFallback.empty()) {
        lines.push_back(attributionFallback);
    }
    if (lines.empty()) return false;

    outTitle = notif_detail::truncate_utf8_safe(lines[0], 160u);
    if (lines.size() > 1) {
        std::string joined;
        for (size_t i = 1; i < lines.size(); ++i) {
            if (i > 1) joined.push_back('\n');
            joined += lines[i];
        }
        outBody = notif_detail::truncate_utf8_safe(joined, 600u);
    } else if (!attributionFallback.empty() && lines[0] != attributionFallback) {
        outBody = notif_detail::truncate_utf8_safe(attributionFallback, 160u);
    }
    return !outTitle.empty() || !outBody.empty();
}

inline std::string format_wpn_primary_id_display_name(const std::string& primaryId, bool* outIsSelf = nullptr) {
    if (outIsSelf) *outIsSelf = false;
    std::string trimmed = notif_detail::trim_ascii_ws(primaryId);
    if (trimmed.empty()) return {};

    std::string lower = ascii_lower_copy(trimmed);
    if (lower.find("desk2xr") != std::string::npos) {
        if (outIsSelf) *outIsSelf = true;
        return "Desk2XR";
    }
    if (lower.rfind("windows.systemtoast.", 0) == 0 || lower.rfind("windows.immersivecontrolpanel", 0) == 0) {
        return "Windows";
    }

    // Squirrel style: com.squirrel.Discord.Discord -> Discord
    if (lower.rfind("com.squirrel.", 0) == 0) {
        size_t lastDot = trimmed.rfind('.');
        if (lastDot != std::string::npos && lastDot + 1 < trimmed.size()) {
            return trimmed.substr(lastDot + 1);
        }
    }

    // Win32 exe path: C:\...\Slack.exe -> Slack
    if (trimmed.find('\\') != std::string::npos || trimmed.find('/') != std::string::npos) {
        size_t sl = trimmed.find_last_of("\\/");
        std::string base = (sl != std::string::npos) ? trimmed.substr(sl + 1) : trimmed;
        std::string baseLow = ascii_lower_copy(base);
        if (baseLow.size() > 4 && baseLow.substr(baseLow.size() - 4) == ".exe") {
            base.resize(base.size() - 4);
        }
        return base;
    }

    // UWP AUMID: Microsoft.WindowsTerminal_8wekyb3d8bbwe!App -> Windows Terminal
    std::string s = trimmed;
    size_t bang = s.find('!');
    if (bang != std::string::npos) s = s.substr(0, bang);
    size_t us = s.rfind('_');
    if (us != std::string::npos && s.size() - us - 1 >= 10 && s.size() - us - 1 <= 15) {
        bool allAlnum = true;
        for (size_t i = us + 1; i < s.size(); ++i) {
            if (!std::isalnum(static_cast<unsigned char>(s[i]))) { allAlnum = false; break; }
        }
        if (allAlnum) s = s.substr(0, us);
    }
    size_t dot = s.rfind('.');
    if (dot != std::string::npos && dot + 1 < s.size()) {
        std::string tail = s.substr(dot + 1);
        if (ascii_lower_copy(tail) == "app" && dot > 0) {
            size_t prevDot = s.rfind('.', dot - 1);
            tail = (prevDot != std::string::npos) ? s.substr(prevDot + 1, dot - prevDot - 1) : s.substr(0, dot);
        }
        s = tail;
    }
    // Insert space between lower->Upper transitions (e.g. WindowsTerminal -> Windows Terminal).
    std::string pretty;
    pretty.reserve(s.size() + 6);
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (i > 0 && std::isupper(static_cast<unsigned char>(c)) &&
            std::islower(static_cast<unsigned char>(s[i - 1]))) {
            pretty.push_back(' ');
        }
        pretty.push_back(c);
    }
    return pretty;
}

class NotificationRingBuffer {
public:
    static constexpr size_t kMaxItems = 64u;

    uint64_t push(HostToastNotification item) {
        std::lock_guard<std::mutex> lk(m_mtx);
        item.seq = ++m_nextSeq;
        if (m_items.size() >= kMaxItems) {
            m_items.pop_front();
        }
        m_items.push_back(std::move(item));
        return m_nextSeq;
    }

    uint64_t latest_seq() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_nextSeq;
    }

    std::vector<HostToastNotification> poll_since(uint64_t sinceSeq, uint64_t& outLatestSeq) const {
        std::lock_guard<std::mutex> lk(m_mtx);
        outLatestSeq = m_nextSeq;
        std::vector<HostToastNotification> out;
        for (const auto& it : m_items) {
            if (it.seq > sinceSeq) {
                out.push_back(it);
            }
        }
        return out;
    }

    void clear() {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_items.clear();
        m_nextSeq = 0;
    }

private:
    mutable std::mutex m_mtx;
    std::deque<HostToastNotification> m_items;
    uint64_t m_nextSeq = 0;
};

class NotificationWatcher {
public:
    static NotificationWatcher& instance() {
        static NotificationWatcher s_inst;
        return s_inst;
    }

    ~NotificationWatcher() { stop(); }

    void set_enabled(bool enabled) {
        bool prev = m_enabled.exchange(enabled, std::memory_order_acq_rel);
        if (enabled && !prev) {
            // Re-seed baseline so notifications received while disabled are skipped.
            m_reseedRequested.store(true, std::memory_order_release);
            if (m_wakeEvent) SetEvent(m_wakeEvent);
        }
    }

    bool is_enabled() const { return m_enabled.load(std::memory_order_acquire); }

    uint64_t latest_seq() const {
        if (!m_enabled.load(std::memory_order_acquire)) return 0;
        return m_ring.latest_seq();
    }

    std::vector<HostToastNotification> poll_since(uint64_t sinceSeq, uint64_t& outLatestSeq) const {
        if (!m_enabled.load(std::memory_order_acquire)) {
            outLatestSeq = 0;
            return {};
        }
        return m_ring.poll_since(sinceSeq, outLatestSeq);
    }

    void start() {
        std::lock_guard<std::mutex> lk(m_lifeMtx);
        if (m_running.load()) return;
        if (!ensure_winsqlite_loaded()) {
            DESK2XR_LOG_WARN("[notif] winsqlite3.dll unavailable; Windows notification relay disabled");
            return;
        }
        wchar_t localApp[MAX_PATH]{};
        DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) {
            DESK2XR_LOG_WARN("[notif] LOCALAPPDATA unavailable; Windows notification relay disabled");
            return;
        }
        m_notifDirW = std::wstring(localApp, n) + L"\\Microsoft\\Windows\\Notifications";
        m_dbPathW = m_notifDirW + L"\\wpndatabase.db";
        m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        m_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!m_stopEvent || !m_wakeEvent) {
            if (m_stopEvent) { CloseHandle(m_stopEvent); m_stopEvent = nullptr; }
            if (m_wakeEvent) { CloseHandle(m_wakeEvent); m_wakeEvent = nullptr; }
            return;
        }
        m_running.store(true);
        m_thread = std::thread([this]() { watch_loop(); });
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lk(m_lifeMtx);
            if (!m_running.load()) return;
            m_running.store(false);
            if (m_stopEvent) SetEvent(m_stopEvent);
        }
        if (m_thread.joinable()) m_thread.join();
        std::lock_guard<std::mutex> lk(m_lifeMtx);
        if (m_stopEvent) { CloseHandle(m_stopEvent); m_stopEvent = nullptr; }
        if (m_wakeEvent) { CloseHandle(m_wakeEvent); m_wakeEvent = nullptr; }
    }

private:
    struct SqliteApi {
        using sqlite3 = void;
        using sqlite3_stmt = void;
        static constexpr int SQLITE_OK = 0;
        static constexpr int SQLITE_BUSY = 5;
        static constexpr int SQLITE_LOCKED = 6;
        static constexpr int SQLITE_ROW = 100;
        static constexpr int SQLITE_DONE = 101;
        static constexpr int SQLITE_OPEN_READONLY = 0x00000001;

        HMODULE hMod = nullptr;
        int (*open_v2)(const char*, sqlite3**, int, const char*) = nullptr;
        int (*close)(sqlite3*) = nullptr;
        int (*busy_timeout)(sqlite3*, int) = nullptr;
        int (*prepare_v2)(sqlite3*, const char*, int, sqlite3_stmt**, const char**) = nullptr;
        int (*step)(sqlite3_stmt*) = nullptr;
        int (*bind_int64)(sqlite3_stmt*, int, int64_t) = nullptr;
        int64_t (*column_int64)(sqlite3_stmt*, int) = nullptr;
        const unsigned char* (*column_text)(sqlite3_stmt*, int) = nullptr;
        const void* (*column_blob)(sqlite3_stmt*, int) = nullptr;
        int (*column_bytes)(sqlite3_stmt*, int) = nullptr;
        int (*finalize)(sqlite3_stmt*) = nullptr;
    };

    bool ensure_winsqlite_loaded() {
        if (m_sql.hMod) return true;
        HMODULE mod = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!mod) return false;
        m_sql.open_v2 = reinterpret_cast<decltype(m_sql.open_v2)>(GetProcAddress(mod, "sqlite3_open_v2"));
        m_sql.close = reinterpret_cast<decltype(m_sql.close)>(GetProcAddress(mod, "sqlite3_close"));
        m_sql.busy_timeout = reinterpret_cast<decltype(m_sql.busy_timeout)>(GetProcAddress(mod, "sqlite3_busy_timeout"));
        m_sql.prepare_v2 = reinterpret_cast<decltype(m_sql.prepare_v2)>(GetProcAddress(mod, "sqlite3_prepare_v2"));
        m_sql.step = reinterpret_cast<decltype(m_sql.step)>(GetProcAddress(mod, "sqlite3_step"));
        m_sql.bind_int64 = reinterpret_cast<decltype(m_sql.bind_int64)>(GetProcAddress(mod, "sqlite3_bind_int64"));
        m_sql.column_int64 = reinterpret_cast<decltype(m_sql.column_int64)>(GetProcAddress(mod, "sqlite3_column_int64"));
        m_sql.column_text = reinterpret_cast<decltype(m_sql.column_text)>(GetProcAddress(mod, "sqlite3_column_text"));
        m_sql.column_blob = reinterpret_cast<decltype(m_sql.column_blob)>(GetProcAddress(mod, "sqlite3_column_blob"));
        m_sql.column_bytes = reinterpret_cast<decltype(m_sql.column_bytes)>(GetProcAddress(mod, "sqlite3_column_bytes"));
        m_sql.finalize = reinterpret_cast<decltype(m_sql.finalize)>(GetProcAddress(mod, "sqlite3_finalize"));
        if (!m_sql.open_v2 || !m_sql.close || !m_sql.prepare_v2 || !m_sql.step ||
            !m_sql.bind_int64 || !m_sql.column_int64 || !m_sql.column_text ||
            !m_sql.column_blob || !m_sql.column_bytes || !m_sql.finalize) {
            FreeLibrary(mod);
            m_sql = SqliteApi{};
            return false;
        }
        m_sql.hMod = mod;
        return true;
    }

    int64_t query_max_order(const std::wstring& dbPathW, bool& outBusy) {
        outBusy = false;
        std::string dbUtf8 = wide_to_utf8(dbPathW);
        SqliteApi::sqlite3* db = nullptr;
        int rc = m_sql.open_v2(dbUtf8.c_str(), &db, SqliteApi::SQLITE_OPEN_READONLY, nullptr);
        if (rc != SqliteApi::SQLITE_OK || !db) {
            if (rc == SqliteApi::SQLITE_BUSY || rc == SqliteApi::SQLITE_LOCKED) outBusy = true;
            if (db) m_sql.close(db);
            return -1;
        }
        if (m_sql.busy_timeout) m_sql.busy_timeout(db, 200);
        SqliteApi::sqlite3_stmt* stmt = nullptr;
        int64_t maxOrder = -1;
        rc = m_sql.prepare_v2(db, "SELECT COALESCE(MAX(\"Order\"), 0) FROM Notification;", -1, &stmt, nullptr);
        if (rc == SqliteApi::SQLITE_OK && stmt) {
            int s = m_sql.step(stmt);
            if (s == SqliteApi::SQLITE_ROW) {
                maxOrder = m_sql.column_int64(stmt, 0);
            } else if (s == SqliteApi::SQLITE_BUSY || s == SqliteApi::SQLITE_LOCKED) {
                outBusy = true;
            }
            m_sql.finalize(stmt);
        } else if (rc == SqliteApi::SQLITE_BUSY || rc == SqliteApi::SQLITE_LOCKED) {
            outBusy = true;
        }
        m_sql.close(db);
        return maxOrder;
    }

    bool poll_db_new_toasts(const std::wstring& dbPathW, int64_t& ioLastOrder, bool& outBusy,
                            std::vector<HostToastNotification>& outItems) {
        outBusy = false;
        outItems.clear();
        std::string dbUtf8 = wide_to_utf8(dbPathW);
        SqliteApi::sqlite3* db = nullptr;
        int rc = m_sql.open_v2(dbUtf8.c_str(), &db, SqliteApi::SQLITE_OPEN_READONLY, nullptr);
        if (rc != SqliteApi::SQLITE_OK || !db) {
            if (rc == SqliteApi::SQLITE_BUSY || rc == SqliteApi::SQLITE_LOCKED) outBusy = true;
            if (db) m_sql.close(db);
            return false;
        }
        if (m_sql.busy_timeout) m_sql.busy_timeout(db, 200);
        static constexpr const char* kSql =
            "SELECT N.\"Order\", N.Id, N.Payload, COALESCE(N.Tag, ''), COALESCE(N.\"Group\", ''), "
            "N.ArrivalTime, COALESCE(H.PrimaryId, '') "
            "FROM Notification N "
            "LEFT JOIN NotificationHandler H ON N.HandlerId = H.RecordId "
            "WHERE N.\"Order\" > ?1 AND N.Type = 'toast' "
            "ORDER BY N.\"Order\" ASC LIMIT 32;";
        SqliteApi::sqlite3_stmt* stmt = nullptr;
        rc = m_sql.prepare_v2(db, kSql, -1, &stmt, nullptr);
        if (rc != SqliteApi::SQLITE_OK || !stmt) {
            if (rc == SqliteApi::SQLITE_BUSY || rc == SqliteApi::SQLITE_LOCKED) outBusy = true;
            m_sql.close(db);
            return false;
        }
        m_sql.bind_int64(stmt, 1, ioLastOrder);
        int64_t newMaxOrder = ioLastOrder;
        bool ok = true;
        while (true) {
            int s = m_sql.step(stmt);
            if (s == SqliteApi::SQLITE_DONE) break;
            if (s == SqliteApi::SQLITE_BUSY || s == SqliteApi::SQLITE_LOCKED) {
                outBusy = true;
                ok = false;
                break;
            }
            if (s != SqliteApi::SQLITE_ROW) {
                ok = false;
                break;
            }
            int64_t ord = m_sql.column_int64(stmt, 0);
            if (ord > newMaxOrder) newMaxOrder = ord;
            int64_t id = m_sql.column_int64(stmt, 1);
            const void* pBlob = m_sql.column_blob(stmt, 2);
            int pBytes = m_sql.column_bytes(stmt, 2);
            std::string xml = (pBlob && pBytes > 0)
                ? std::string(static_cast<const char*>(pBlob), static_cast<size_t>(pBytes))
                : std::string();
            const unsigned char* tagP = m_sql.column_text(stmt, 3);
            const unsigned char* grpP = m_sql.column_text(stmt, 4);
            int64_t arrivalFt = m_sql.column_int64(stmt, 5);
            const unsigned char* primP = m_sql.column_text(stmt, 6);
            std::string primaryId = primP ? reinterpret_cast<const char*>(primP) : std::string();
            bool isSelf = false;
            std::string appName = format_wpn_primary_id_display_name(primaryId, &isSelf);
            if (isSelf) continue;
            std::string title, body;
            if (!parse_wpn_toast_xml(xml, title, body)) continue;
            HostToastNotification item;
            item.id = id;
            item.app = std::move(appName);
            item.title = std::move(title);
            item.body = std::move(body);
            item.tag = tagP ? reinterpret_cast<const char*>(tagP) : std::string();
            item.group = grpP ? reinterpret_cast<const char*>(grpP) : std::string();
            item.ts_ms = notif_detail::filetime_to_unix_ms(arrivalFt);
            outItems.push_back(std::move(item));
        }
        m_sql.finalize(stmt);
        m_sql.close(db);
        if (ok && newMaxOrder > ioLastOrder) {
            ioLastOrder = newMaxOrder;
        }
        return ok;
    }

    std::wstring copy_db_snapshot_temp(std::wstring& outDirW) {
        wchar_t tmpRoot[MAX_PATH]{};
        DWORD n = GetTempPathW(MAX_PATH, tmpRoot);
        if (n == 0 || n >= MAX_PATH) return {};
        outDirW = std::wstring(tmpRoot, n) + L"desk2xr_wpn_snap_" + std::to_wstring(GetCurrentProcessId());
        CreateDirectoryW(outDirW.c_str(), nullptr);
        std::wstring dstDb = outDirW + L"\\wpn.db";
        if (!CopyFileW(m_dbPathW.c_str(), dstDb.c_str(), FALSE)) {
            RemoveDirectoryW(outDirW.c_str());
            outDirW.clear();
            return {};
        }
        CopyFileW((m_dbPathW + L"-wal").c_str(), (dstDb + L"-wal").c_str(), FALSE);
        CopyFileW((m_dbPathW + L"-shm").c_str(), (dstDb + L"-shm").c_str(), FALSE);
        return dstDb;
    }

    static void cleanup_db_snapshot_temp(const std::wstring& dirW) {
        if (dirW.empty()) return;
        std::wstring dstDb = dirW + L"\\wpn.db";
        DeleteFileW(dstDb.c_str());
        DeleteFileW((dstDb + L"-wal").c_str());
        DeleteFileW((dstDb + L"-shm").c_str());
        RemoveDirectoryW(dirW.c_str());
    }

    void reseed_baseline() {
        if (GetFileAttributesW(m_dbPathW.c_str()) == INVALID_FILE_ATTRIBUTES) return;
        bool busy = false;
        int64_t ord = query_max_order(m_dbPathW, busy);
        if (busy || ord < 0) {
            std::wstring snapDir;
            std::wstring snapDb = copy_db_snapshot_temp(snapDir);
            if (!snapDb.empty()) {
                bool snapBusy = false;
                ord = query_max_order(snapDb, snapBusy);
                cleanup_db_snapshot_temp(snapDir);
            }
        }
        if (ord >= 0) {
            m_lastOrder = ord;
            m_baselineSeeded = true;
        }
    }

    void poll_once() {
        if (!m_enabled.load(std::memory_order_acquire)) return;
        if (m_reseedRequested.exchange(false, std::memory_order_acq_rel) || !m_baselineSeeded) {
            reseed_baseline();
            return;
        }
        if (GetFileAttributesW(m_dbPathW.c_str()) == INVALID_FILE_ATTRIBUTES) return;
        bool busy = false;
        std::vector<HostToastNotification> items;
        bool ok = poll_db_new_toasts(m_dbPathW, m_lastOrder, busy, items);
        if (!ok && busy) {
            std::wstring snapDir;
            std::wstring snapDb = copy_db_snapshot_temp(snapDir);
            if (!snapDb.empty()) {
                bool snapBusy = false;
                ok = poll_db_new_toasts(snapDb, m_lastOrder, snapBusy, items);
                cleanup_db_snapshot_temp(snapDir);
            }
        }
        if (ok) {
            for (auto& it : items) {
                m_ring.push(std::move(it));
            }
        }
    }

    void watch_loop() {
        reseed_baseline();
        HANDLE hDirChange = FindFirstChangeNotificationW(
            m_notifDirW.c_str(),
            FALSE,
            FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE
        );
        while (m_running.load()) {
            HANDLE waits[3]{ m_stopEvent, m_wakeEvent, hDirChange };
            DWORD waitCount = (hDirChange && hDirChange != INVALID_HANDLE_VALUE) ? 3u : 2u;
            DWORD timeoutMs = (waitCount == 3u) ? 5000u : 2000u;
            DWORD wr = WaitForMultipleObjects(waitCount, waits, FALSE, timeoutMs);
            if (wr == WAIT_OBJECT_0 || !m_running.load()) break;
            if (wr == WAIT_OBJECT_0 + 2 && hDirChange && hDirChange != INVALID_HANDLE_VALUE) {
                FindNextChangeNotification(hDirChange);
                // Debounce 150ms so WAL commits finish before reading.
                if (WaitForSingleObject(m_stopEvent, 150) == WAIT_OBJECT_0 || !m_running.load()) break;
            }
            poll_once();
        }
        if (hDirChange && hDirChange != INVALID_HANDLE_VALUE) {
            FindCloseChangeNotification(hDirChange);
        }
    }

    std::mutex m_lifeMtx;
    std::atomic<bool> m_running{ false };
    std::atomic<bool> m_enabled{ true };
    std::atomic<bool> m_reseedRequested{ false };
    HANDLE m_stopEvent = nullptr;
    HANDLE m_wakeEvent = nullptr;
    std::thread m_thread;
    std::wstring m_notifDirW;
    std::wstring m_dbPathW;
    int64_t m_lastOrder = 0;
    bool m_baselineSeeded = false;
    SqliteApi m_sql;
    NotificationRingBuffer m_ring;
};

} // namespace desk2xr
