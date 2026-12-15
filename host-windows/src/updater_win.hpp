#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <shlobj.h>

#include "logger_win.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

inline constexpr const char* DESK2XR_HOST_VERSION = "0.3.10";
inline constexpr const wchar_t* DESK2XR_HOST_VERSION_W = L"0.3.10";

inline constexpr const char* DESK2XR_RELEASES_API_URL =
    "https://api.github.com/repos/Torch-Katsuragi/desk2xr/releases/latest";
inline constexpr const char* DESK2XR_TRUSTED_DL_PREFIX =
    "https://github.com/Torch-Katsuragi/desk2xr/releases/download/";

enum class HostUpdatePhase {
    Idle = 0,
    Checking = 1,
    Available = 2,
    Downloading = 3,
    Verifying = 4,
    Installing = 5,
    Error = 6,
};

inline const char* host_update_phase_str(HostUpdatePhase p) {
    switch (p) {
        case HostUpdatePhase::Idle:        return "idle";
        case HostUpdatePhase::Checking:    return "checking";
        case HostUpdatePhase::Available:   return "available";
        case HostUpdatePhase::Downloading: return "downloading";
        case HostUpdatePhase::Verifying:   return "verifying";
        case HostUpdatePhase::Installing:  return "installing";
        case HostUpdatePhase::Error:       return "error";
    }
    return "idle";
}

inline std::wstring utf8_to_wide_upd(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

inline std::string upd_json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

struct HostUpdateSnapshot {
    HostUpdatePhase phase = HostUpdatePhase::Idle;
    bool update_available = false;
    std::string current_version = DESK2XR_HOST_VERSION;
    std::string latest_version;
    std::string asset_name;
    std::string download_url;
    std::string expected_sha256;
    uint64_t expected_size = 0;
    int progress_pct = 0;
    std::string last_error;

    std::string to_json_fields() const {
        std::ostringstream oss;
        oss << "\"version\":\"" << upd_json_escape(current_version) << "\","
            << "\"update_available\":" << (update_available ? "true" : "false") << ","
            << "\"latest_version\":\"" << upd_json_escape(latest_version) << "\","
            << "\"update_state\":\"" << host_update_phase_str(phase) << "\","
            << "\"update_progress\":" << progress_pct << ","
            << "\"update_error\":\"" << upd_json_escape(last_error) << "\"";
        return oss.str();
    }
};

inline std::string strip_version_prefix(const std::string& raw) {
    std::string s = raw;
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) {
        s.erase(s.begin());
    }
    return s;
}

inline std::vector<int> parse_semver_parts(const std::string& raw) {
    std::string s = strip_version_prefix(raw);
    std::vector<int> parts;
    size_t i = 0;
    while (i < s.size()) {
        if (!std::isdigit(static_cast<unsigned char>(s[i]))) break;
        int val = 0;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
            val = val * 10 + (s[i] - '0');
            ++i;
        }
        parts.push_back(val);
        if (i < s.size() && s[i] == '.') {
            ++i;
        } else {
            break;
        }
    }
    return parts;
}

inline bool is_newer_version(const std::string& currentVer, const std::string& candidateTag) {
    auto cur = parse_semver_parts(currentVer);
    auto cand = parse_semver_parts(candidateTag);
    if (cand.empty()) return false;
    size_t n = std::max(cur.size(), cand.size());
    for (size_t i = 0; i < n; ++i) {
        int a = (i < cur.size()) ? cur[i] : 0;
        int b = (i < cand.size()) ? cand[i] : 0;
        if (b > a) return true;
        if (b < a) return false;
    }
    return false;
}

inline std::string bytes_to_lower_hex(const uint8_t* data, size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(kHex[(data[i] >> 4) & 0xF]);
        out.push_back(kHex[data[i] & 0xF]);
    }
    return out;
}

inline std::string sha256_bytes_hex(const void* data, size_t len) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        return {};
    }
    DWORD objSize = 0, cbData = 0, hashLen = 0;
    std::string hexOut;
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objSize), sizeof(objSize), &cbData, 0) == 0 &&
        BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashLen), sizeof(hashLen), &cbData, 0) == 0 &&
        objSize > 0 && hashLen == 32) {
        std::vector<uint8_t> hashObj(objSize);
        if (BCryptCreateHash(hAlg, &hHash, hashObj.data(), objSize, nullptr, 0, 0) == 0) {
            bool ok = true;
            if (len > 0 && data) {
                ok = (BCryptHashData(hHash, reinterpret_cast<PUCHAR>(const_cast<void*>(data)), static_cast<ULONG>(len), 0) == 0);
            }
            if (ok) {
                uint8_t digest[32]{};
                if (BCryptFinishHash(hHash, digest, sizeof(digest), 0) == 0) {
                    hexOut = bytes_to_lower_hex(digest, sizeof(digest));
                }
            }
            BCryptDestroyHash(hHash);
        }
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return hexOut;
}

inline std::string sha256_file_hex(const std::wstring& filePath) {
    HANDLE hFile = CreateFileW(filePath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return {};

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        CloseHandle(hFile);
        return {};
    }

    DWORD objSize = 0, cbData = 0, hashLen = 0;
    std::string hexOut;
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objSize), sizeof(objSize), &cbData, 0) == 0 &&
        BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashLen), sizeof(hashLen), &cbData, 0) == 0 &&
        objSize > 0 && hashLen == 32) {
        std::vector<uint8_t> hashObj(objSize);
        if (BCryptCreateHash(hAlg, &hHash, hashObj.data(), objSize, nullptr, 0, 0) == 0) {
            std::vector<uint8_t> buf(65536);
            DWORD rd = 0;
            bool ok = true;
            while (ReadFile(hFile, buf.data(), static_cast<DWORD>(buf.size()), &rd, nullptr) && rd > 0) {
                if (BCryptHashData(hHash, buf.data(), rd, 0) != 0) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                uint8_t digest[32]{};
                if (BCryptFinishHash(hHash, digest, sizeof(digest), 0) == 0) {
                    hexOut = bytes_to_lower_hex(digest, sizeof(digest));
                }
            }
            BCryptDestroyHash(hHash);
        }
    }

    BCryptCloseAlgorithmProvider(hAlg, 0);
    CloseHandle(hFile);
    return hexOut;
}

namespace detail {

inline size_t skip_ws(const std::string& s, size_t i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
    return i;
}

inline bool read_json_string_at(const std::string& s, size_t quotePos, std::string& out, size_t* outEndPos = nullptr) {
    if (quotePos >= s.size() || s[quotePos] != '"') return false;
    out.clear();
    size_t i = quotePos + 1;
    while (i < s.size()) {
        char c = s[i++];
        if (c == '"') {
            if (outEndPos) *outEndPos = i;
            return true;
        }
        if (c == '\\' && i < s.size()) {
            char esc = s[i++];
            switch (esc) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                default:   out.push_back(esc); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

inline size_t find_json_value_start(const std::string& obj, const std::string& key, int targetDepth = -1) {
    int depth = 0;
    bool inStr = false;
    for (size_t i = 0; i < obj.size(); ++i) {
        char c = obj[i];
        if (inStr) {
            if (c == '\\' && i + 1 < obj.size()) {
                ++i;
            } else if (c == '"') {
                inStr = false;
            }
            continue;
        }
        if (c == '{' || c == '[') {
            ++depth;
        } else if (c == '}' || c == ']') {
            --depth;
        } else if (c == '"') {
            std::string k;
            size_t endPos = 0;
            if (read_json_string_at(obj, i, k, &endPos)) {
                size_t p = skip_ws(obj, endPos);
                if (p < obj.size() && obj[p] == ':' && k == key && (targetDepth < 0 || depth == targetDepth)) {
                    return skip_ws(obj, p + 1);
                }
                i = endPos - 1;
            } else {
                inStr = true;
            }
        }
    }
    return std::string::npos;
}

inline std::string extract_json_string_field(const std::string& obj, const std::string& key, int targetDepth = -1) {
    size_t v = find_json_value_start(obj, key, targetDepth);
    if (v == std::string::npos || v >= obj.size() || obj[v] != '"') return {};
    std::string out;
    read_json_string_at(obj, v, out);
    return out;
}

inline uint64_t extract_json_uint64_field(const std::string& obj, const std::string& key, int targetDepth = -1) {
    size_t v = find_json_value_start(obj, key, targetDepth);
    if (v == std::string::npos) return 0;
    uint64_t num = 0;
    while (v < obj.size() && std::isdigit(static_cast<unsigned char>(obj[v]))) {
        num = num * 10 + static_cast<uint64_t>(obj[v] - '0');
        ++v;
    }
    return num;
}

inline std::string normalize_sha256_digest(const std::string& rawDigest) {
    std::string d = rawDigest;
    if (d.rfind("sha256:", 0) == 0 || d.rfind("SHA256:", 0) == 0) {
        d.erase(0, 7);
    }
    if (d.size() != 64) return {};
    for (char& ch : d) {
        if (!std::isxdigit(static_cast<unsigned char>(ch))) return {};
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return d;
}

inline bool is_setup_installer_asset_name(const std::string& name) {
    const std::string prefix = "Desk2XR-Host-Setup-v";
    const std::string suffix = ".exe";
    if (name.size() <= prefix.size() + suffix.size()) return false;
    if (name.rfind(prefix, 0) != 0) return false;
    return name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
}

} // namespace detail

inline bool parse_github_release_json(const std::string& json, const std::string& curVer, HostUpdateSnapshot& outSnap) {
    outSnap = HostUpdateSnapshot{};
    outSnap.current_version = curVer;

    std::string tag = detail::extract_json_string_field(json, "tag_name", 1);
    if (tag.empty()) {
        tag = detail::extract_json_string_field(json, "tag_name", -1);
    }
    if (tag.empty()) {
        outSnap.phase = HostUpdatePhase::Error;
        outSnap.last_error = "missing_tag_name";
        return false;
    }

    std::string verNorm = strip_version_prefix(tag);
    outSnap.latest_version = verNorm;

    size_t assetsVal = detail::find_json_value_start(json, "assets", 1);
    if (assetsVal == std::string::npos) {
        assetsVal = detail::find_json_value_start(json, "assets", -1);
    }
    if (assetsVal != std::string::npos && assetsVal < json.size() && json[assetsVal] == '[') {
        int arrDepth = 0;
        bool inStr = false;
        size_t objStart = std::string::npos;
        int braceDepth = 0;
        for (size_t i = assetsVal; i < json.size(); ++i) {
            char c = json[i];
            if (inStr) {
                if (c == '\\' && i + 1 < json.size()) {
                    ++i;
                } else if (c == '"') {
                    inStr = false;
                }
                continue;
            }
            if (c == '"') {
                inStr = true;
                continue;
            }
            if (c == '[') {
                ++arrDepth;
            } else if (c == ']') {
                --arrDepth;
                if (arrDepth <= 0) break;
            } else if (c == '{' && arrDepth == 1) {
                if (braceDepth == 0) objStart = i;
                ++braceDepth;
            } else if (c == '}' && arrDepth == 1 && braceDepth > 0) {
                --braceDepth;
                if (braceDepth == 0 && objStart != std::string::npos) {
                    std::string assetObj = json.substr(objStart, i - objStart + 1);
                    std::string name = detail::extract_json_string_field(assetObj, "name", 1);
                    std::string url = detail::extract_json_string_field(assetObj, "browser_download_url", 1);
                    if (detail::is_setup_installer_asset_name(name) &&
                        url.rfind(DESK2XR_TRUSTED_DL_PREFIX, 0) == 0) {
                        outSnap.asset_name = name;
                        outSnap.download_url = url;
                        outSnap.expected_sha256 = detail::normalize_sha256_digest(
                            detail::extract_json_string_field(assetObj, "digest", 1)
                        );
                        outSnap.expected_size = detail::extract_json_uint64_field(assetObj, "size", 1);
                        break;
                    }
                    objStart = std::string::npos;
                }
            }
        }
    }

    if (is_newer_version(curVer, tag)) {
        if (outSnap.download_url.empty()) {
            outSnap.update_available = false;
            outSnap.phase = HostUpdatePhase::Idle;
            return true;
        }
        outSnap.update_available = true;
        outSnap.phase = HostUpdatePhase::Available;
    } else {
        outSnap.update_available = false;
        outSnap.phase = HostUpdatePhase::Idle;
    }
    return true;
}

inline bool winhttp_fetch(
    const std::wstring& url,
    bool githubApiHeaders,
    std::string* outBody,
    const std::wstring* outFilePath,
    uint64_t expectedSizeHint,
    std::string& outErr,
    const std::function<void(uint64_t downloaded, uint64_t total)>& onProgress = nullptr,
    const std::atomic<bool>* stopFlag = nullptr
) {
    outErr.clear();
    if (outBody) outBody->clear();

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t scheme[16]{};
    wchar_t host[256]{};
    wchar_t path[2048]{};
    uc.lpszScheme = scheme;
    uc.dwSchemeLength = 16;
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2048;

    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &uc) ||
        uc.nScheme != INTERNET_SCHEME_HTTPS) {
        outErr = "invalid_https_url";
        return false;
    }

    std::wstring ua = std::wstring(L"Desk2XR-Host/") + DESK2XR_HOST_VERSION_W;
    HINTERNET hSession = WinHttpOpen(
        ua.c_str(),
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    if (!hSession) {
        outErr = "winhttp_open_failed";
        return false;
    }

    DWORD recvTimeout = outFilePath ? 30000 : 10000;
    WinHttpSetTimeouts(hSession, 8000, 8000, 8000, static_cast<int>(recvTimeout));

    HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        outErr = "winhttp_connect_failed";
        return false;
    }

    HINTERNET hReq = WinHttpOpenRequest(
        hConnect,
        L"GET",
        path,
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE
    );
    if (!hReq) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outErr = "winhttp_open_request_failed";
        return false;
    }

    DWORD redirPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redirPolicy, sizeof(redirPolicy));

    if (githubApiHeaders) {
        const wchar_t* hdrs = L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
        WinHttpAddRequestHeaders(hReq, hdrs, static_cast<DWORD>(-1), WINHTTP_ADDREQ_FLAG_ADD);
    }

    bool ok = false;
    HANDLE hOutFile = INVALID_HANDLE_VALUE;
    if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD statusCode = 0;
        DWORD scSize = sizeof(statusCode);
        WinHttpQueryHeaders(
            hReq,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &statusCode,
            &scSize,
            WINHTTP_NO_HEADER_INDEX
        );
        if (statusCode < 200 || statusCode >= 300) {
            outErr = "http_" + std::to_string(statusCode);
        } else {
            uint64_t totalLen = expectedSizeHint;
            wchar_t clBuf[64]{};
            DWORD clSize = sizeof(clBuf);
            if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, clBuf, &clSize, WINHTTP_NO_HEADER_INDEX)) {
                uint64_t parsed = _wcstoui64(clBuf, nullptr, 10);
                if (parsed > 0) totalLen = parsed;
            }

            if (outFilePath) {
                hOutFile = CreateFileW(
                    outFilePath->c_str(),
                    GENERIC_WRITE,
                    0,
                    nullptr,
                    CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL,
                    nullptr
                );
                if (hOutFile == INVALID_HANDLE_VALUE) {
                    outErr = "create_temp_file_failed";
                }
            }

            if (outErr.empty()) {
                uint64_t totalRead = 0;
                std::vector<uint8_t> chunk(32768);
                bool readOk = true;
                while (true) {
                    if (stopFlag && stopFlag->load()) {
                        outErr = "cancelled";
                        readOk = false;
                        break;
                    }
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(hReq, &avail)) {
                        outErr = "winhttp_query_data_failed";
                        readOk = false;
                        break;
                    }
                    if (avail == 0) break;
                    DWORD toRead = std::min<DWORD>(avail, static_cast<DWORD>(chunk.size()));
                    DWORD got = 0;
                    if (!WinHttpReadData(hReq, chunk.data(), toRead, &got)) {
                        outErr = "winhttp_read_failed";
                        readOk = false;
                        break;
                    }
                    if (got == 0) break;
                    totalRead += got;
                    if (outBody) {
                        if (totalRead > 2 * 1024 * 1024) {
                            outErr = "response_too_large";
                            readOk = false;
                            break;
                        }
                        outBody->append(reinterpret_cast<const char*>(chunk.data()), got);
                    }
                    if (hOutFile != INVALID_HANDLE_VALUE) {
                        DWORD written = 0;
                        if (!WriteFile(hOutFile, chunk.data(), got, &written, nullptr) || written != got) {
                            outErr = "write_file_failed";
                            readOk = false;
                            break;
                        }
                    }
                    if (onProgress) onProgress(totalRead, totalLen);
                }
                ok = readOk;
            }
        }
    } else {
        outErr = "winhttp_request_failed";
    }

    if (hOutFile != INVALID_HANDLE_VALUE) {
        CloseHandle(hOutFile);
    }
    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

class HostUpdater {
public:
    static HostUpdater& instance() {
        static HostUpdater inst;
        return inst;
    }

    void set_gui_notify_window(HWND hwnd, UINT msgId) {
        std::lock_guard<std::mutex> lk(m_guiMu);
        m_guiHwnd = hwnd;
        m_guiMsg = msgId;
    }

    void start_background_checker() {
        if (m_running.exchange(true)) return;
        m_bgThread = std::thread([this]() { background_loop(); });
    }

    void stop() {
        if (!m_running.exchange(false)) return;
        m_bgCv.notify_all();
        if (m_bgThread.joinable()) m_bgThread.join();
        std::thread apThread;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            if (m_applyThread.joinable()) apThread = std::move(m_applyThread);
        }
        if (apThread.joinable()) apThread.join();
    }

    HostUpdateSnapshot snapshot() const {
        std::lock_guard<std::mutex> lk(m_mu);
        return m_snap;
    }

    HostUpdateSnapshot check_now_blocking(DWORD maxWaitMs = 4500) {
        {
            std::lock_guard<std::mutex> lk(m_mu);
            if (m_snap.phase == HostUpdatePhase::Downloading ||
                m_snap.phase == HostUpdatePhase::Verifying ||
                m_snap.phase == HostUpdatePhase::Installing) {
                return m_snap;
            }
        }
        std::atomic<bool> done{ false };
        std::thread([this, &done]() {
            perform_check_once();
            done.store(true);
        }).detach();

        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(maxWaitMs);
        while (!done.load() && std::chrono::steady_clock::now() < deadline && m_running.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        return snapshot();
    }

    bool start_apply_update_async() {
        std::lock_guard<std::mutex> lk(m_mu);
        if (m_snap.phase == HostUpdatePhase::Downloading ||
            m_snap.phase == HostUpdatePhase::Verifying ||
            m_snap.phase == HostUpdatePhase::Installing) {
            return true;
        }
        if (!m_snap.update_available || m_snap.download_url.empty()) {
            return false;
        }
        if (m_applyThread.joinable()) {
            m_applyThread.join();
        }
        m_snap.phase = HostUpdatePhase::Downloading;
        m_snap.progress_pct = 0;
        m_snap.last_error.clear();
        HostUpdateSnapshot jobSnap = m_snap;
        notify_gui();
        m_applyThread = std::thread([this, jobSnap]() {
            run_download_and_install(jobSnap);
        });
        return true;
    }

private:
    HostUpdater() = default;
    ~HostUpdater() { stop(); }

    void notify_gui() {
        HWND hw = nullptr;
        UINT msg = 0;
        {
            std::lock_guard<std::mutex> lk(m_guiMu);
            hw = m_guiHwnd;
            msg = m_guiMsg;
        }
        if (hw && msg && IsWindow(hw)) {
            PostMessageW(hw, msg, 0, 0);
        }
    }

    void background_loop() {
        {
            std::unique_lock<std::mutex> lk(m_bgMu);
            m_bgCv.wait_for(lk, std::chrono::seconds(3), [this]() { return !m_running.load(); });
        }
        while (m_running.load()) {
            perform_check_once();
            std::unique_lock<std::mutex> lk(m_bgMu);
            m_bgCv.wait_for(lk, std::chrono::hours(6), [this]() { return !m_running.load(); });
        }
    }

    void perform_check_once() {
        if (m_checkInFlight.exchange(true)) return;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            if (m_snap.phase == HostUpdatePhase::Downloading ||
                m_snap.phase == HostUpdatePhase::Verifying ||
                m_snap.phase == HostUpdatePhase::Installing) {
                m_checkInFlight.store(false);
                return;
            }
            m_snap.phase = HostUpdatePhase::Checking;
            m_snap.last_error.clear();
        }
        notify_gui();

        std::string body, err;
        bool fetched = winhttp_fetch(
            utf8_to_wide_upd(DESK2XR_RELEASES_API_URL),
            true,
            &body,
            nullptr,
            0,
            err,
            nullptr,
            nullptr
        );

        {
            std::lock_guard<std::mutex> lk(m_mu);
            if (m_snap.phase != HostUpdatePhase::Downloading &&
                m_snap.phase != HostUpdatePhase::Verifying &&
                m_snap.phase != HostUpdatePhase::Installing) {
                if (fetched) {
                    HostUpdateSnapshot parsed;
                    if (parse_github_release_json(body, DESK2XR_HOST_VERSION, parsed)) {
                        m_snap = parsed;
                    } else {
                        m_snap.phase = HostUpdatePhase::Error;
                        m_snap.last_error = parsed.last_error;
                    }
                } else {
                    m_snap.phase = HostUpdatePhase::Error;
                    m_snap.last_error = err;
                }
            }
        }
        m_checkInFlight.store(false);
        notify_gui();
    }

    static bool is_current_exe_user_localappdata() {
        wchar_t curBuf[MAX_PATH]{};
        DWORD n = GetModuleFileNameW(nullptr, curBuf, MAX_PATH);
        std::wstring cur(curBuf, n);
        wchar_t* p = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) || !p) return false;
        std::wstring localApp = std::wstring(p) + L"\\Desk2XRHost";
        CoTaskMemFree(p);
        if (cur.size() <= localApp.size() || _wcsnicmp(cur.c_str(), localApp.c_str(), localApp.size()) != 0) {
            return false;
        }
        // Only skip UAC when no Program Files service install exists
        if (GetFileAttributesW(L"C:\\Program Files\\Desk2XR Host\\desk2xr-host.exe") != INVALID_FILE_ATTRIBUTES) {
            return false;
        }
        return true;
    }

    static std::wstring preserve_topology_flag_path_w() {
        wchar_t* p = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) || !p) {
            return {};
        }
        std::wstring dir = std::wstring(p) + L"\\Desk2XRHost";
        CoTaskMemFree(p);
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\self_update_preserve_topology.flag";
    }

    static void write_preserve_topology_flag() {
        std::wstring p = preserve_topology_flag_path_w();
        if (p.empty()) return;
        HANDLE hf = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hf == INVALID_HANDLE_VALUE) return;
        std::string ts = std::to_string(static_cast<long long>(std::time(nullptr)));
        DWORD bw = 0;
        WriteFile(hf, ts.data(), static_cast<DWORD>(ts.size()), &bw, nullptr);
        CloseHandle(hf);
    }

    static void clear_preserve_topology_flag() {
        std::wstring p = preserve_topology_flag_path_w();
        if (!p.empty()) {
            DeleteFileW(p.c_str());
        }
    }

    static std::wstring expected_post_install_exe_path(bool userOnly) {
        if (userOnly) {
            wchar_t* p = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p) {
                std::wstring path = std::wstring(p) + L"\\Desk2XRHost\\desk2xr-host.exe";
                CoTaskMemFree(p);
                return path;
            }
        }
        return L"C:\\Program Files\\Desk2XR Host\\desk2xr-host.exe";
    }

    static void spawn_relaunch_watchdog(DWORD setupPid, const std::wstring& targetExe) {
        std::wstring escaped = targetExe;
        std::wstring cmd =
            L"powershell.exe -NoProfile -WindowStyle Hidden -Command \""
            L"if (" + std::to_wstring(setupPid) + L" -gt 0) { Wait-Process -Id " + std::to_wstring(setupPid) + L" -ErrorAction SilentlyContinue }; "
            L"while (Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -like 'Desk2XR-Host-Setup*' }) { Start-Sleep -Milliseconds 300 }; "
            L"Start-Sleep -Milliseconds 800; "
            L"$running = Get-CimInstance Win32_Process -Filter \\\"Name='desk2xr-host.exe'\\\" -ErrorAction SilentlyContinue | Where-Object { $_.CommandLine -match '--minimized|--show-ui' }; "
            L"if (-not $running -and (Test-Path '" + escaped + L"')) { Start-Process -FilePath '" + escaped + L"' -ArgumentList '--minimized' }\"";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back(L'\0');
        if (CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }

    void run_download_and_install(HostUpdateSnapshot job) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

        wchar_t tempDir[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempDir);
        std::wstring fileName = utf8_to_wide_upd(job.asset_name.empty() ? ("Desk2XR-Host-Setup-v" + job.latest_version + ".exe") : job.asset_name);
        std::wstring partPath = std::wstring(tempDir) + fileName + L".part";
        std::wstring finalPath = std::wstring(tempDir) + fileName;

        std::string dlErr;
        bool dlOk = winhttp_fetch(
            utf8_to_wide_upd(job.download_url),
            false,
            nullptr,
            &partPath,
            job.expected_size,
            dlErr,
            [this](uint64_t downloaded, uint64_t total) {
                if (total > 0) {
                    int pct = static_cast<int>(std::min<uint64_t>(99, (downloaded * 100ULL) / total));
                    std::lock_guard<std::mutex> lk(m_mu);
                    if (pct != m_snap.progress_pct) {
                        m_snap.progress_pct = pct;
                        notify_gui();
                    }
                }
            },
            nullptr
        );

        if (!dlOk) {
            DeleteFileW(partPath.c_str());
            {
                std::lock_guard<std::mutex> lk(m_mu);
                m_snap.phase = HostUpdatePhase::Error;
                m_snap.last_error = dlErr.empty() ? "download_failed" : dlErr;
            }
            notify_gui();
            CoUninitialize();
            return;
        }

        {
            std::lock_guard<std::mutex> lk(m_mu);
            m_snap.phase = HostUpdatePhase::Verifying;
            m_snap.progress_pct = 100;
        }
        notify_gui();

        // Check MZ header and minimum size (100 KB)
        bool validPe = false;
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(partPath.c_str(), GetFileExInfoStandard, &fad)) {
            uint64_t fsize = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
            if (fsize >= 102400) {
                HANDLE hf = CreateFileW(partPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (hf != INVALID_HANDLE_VALUE) {
                    uint8_t mz[2]{};
                    DWORD rd = 0;
                    if (ReadFile(hf, mz, 2, &rd, nullptr) && rd == 2 && mz[0] == 'M' && mz[1] == 'Z') {
                        validPe = true;
                    }
                    CloseHandle(hf);
                }
            }
        }
        if (!validPe) {
            DeleteFileW(partPath.c_str());
            {
                std::lock_guard<std::mutex> lk(m_mu);
                m_snap.phase = HostUpdatePhase::Error;
                m_snap.last_error = "invalid_installer_binary";
            }
            notify_gui();
            CoUninitialize();
            return;
        }

        if (!job.expected_sha256.empty()) {
            std::string actualHex = sha256_file_hex(partPath);
            if (actualHex.empty() || actualHex != job.expected_sha256) {
                DeleteFileW(partPath.c_str());
                {
                    std::lock_guard<std::mutex> lk(m_mu);
                    m_snap.phase = HostUpdatePhase::Error;
                    m_snap.last_error = "sha256_mismatch";
                }
                notify_gui();
                CoUninitialize();
                return;
            }
        }

        if (!MoveFileExW(partPath.c_str(), finalPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            DeleteFileW(partPath.c_str());
            {
                std::lock_guard<std::mutex> lk(m_mu);
                m_snap.phase = HostUpdatePhase::Error;
                m_snap.last_error = "move_installer_failed";
            }
            notify_gui();
            CoUninitialize();
            return;
        }

        {
            std::lock_guard<std::mutex> lk(m_mu);
            m_snap.phase = HostUpdatePhase::Installing;
        }
        notify_gui();

        // Always perform an admin install so Desk2XRHostService is registered and binary-matched.
        bool userOnly = false;
        write_preserve_topology_flag();
        std::wstring args = L"/SILENT /NORESTART";
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = L"open";
        sei.lpFile = finalPath.c_str();
        sei.lpParameters = args.c_str();
        sei.lpDirectory = tempDir;
        sei.nShow = SW_SHOWNORMAL;

        if (!ShellExecuteExW(&sei)) {
            DWORD err = GetLastError();
            clear_preserve_topology_flag();
            {
                std::lock_guard<std::mutex> lk(m_mu);
                if (err == ERROR_CANCELLED) {
                    m_snap.phase = HostUpdatePhase::Available;
                    m_snap.last_error = "uac_cancelled";
                } else {
                    m_snap.phase = HostUpdatePhase::Error;
                    m_snap.last_error = "launch_installer_failed_" + std::to_string(err);
                }
            }
            notify_gui();
            CoUninitialize();
            return;
        }

        DWORD setupPid = 0;
        if (sei.hProcess) {
            setupPid = GetProcessId(sei.hProcess);
            CloseHandle(sei.hProcess);
        }
        spawn_relaunch_watchdog(setupPid, expected_post_install_exe_path(false));
        DESK2XR_LOG_INFO("[updater] Installer v%s launched (userOnly=%d pid=%lu)",
                         job.latest_version.c_str(), userOnly ? 1 : 0, static_cast<unsigned long>(setupPid));
        CoUninitialize();
    }

    mutable std::mutex m_mu;
    HostUpdateSnapshot m_snap;
    std::atomic<bool> m_running{ false };
    std::atomic<bool> m_checkInFlight{ false };
    std::mutex m_bgMu;
    std::condition_variable m_bgCv;
    std::thread m_bgThread;
    std::thread m_applyThread;
    std::mutex m_guiMu;
    HWND m_guiHwnd = nullptr;
    UINT m_guiMsg = 0;
};

inline bool test_updater_self_tests() {
    if (!is_newer_version("0.3.1", "v0.3.2") || !is_newer_version("0.3.1", "0.4.0") ||
        is_newer_version("0.3.2", "v0.3.2") || is_newer_version("0.3.2", "v0.3.1")) {
        return false;
    }

    // Known SHA-256 vector for "abc"
    const char abc[] = "abc";
    if (sha256_bytes_hex(abc, 3) != "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") {
        return false;
    }

    std::string validJson = R"JSON({
      "tag_name": "v0.3.1",
      "assets": [
        {
          "name": "Desk2XR-AndroidXR-v0.3.1.apk",
          "size": 11867231,
          "uploader": {"login": "bot", "id": 1},
          "digest": "sha256:3236c94e2bbb0cd31b91aef6c753f3c62dd04728bd5f68a211dbe60a1c885552",
          "browser_download_url": "https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.3.1/Desk2XR-AndroidXR-v0.3.1.apk"
        },
        {
          "name": "Desk2XR-Host-Setup-v0.3.1.exe",
          "size": 2984925,
          "uploader": {"login": "bot", "id": 1},
          "digest": "sha256:4445722AFDD55EF45DCA9B3F83425AB9DCDC4E4E5E26FEE2172C4817EB365DBF",
          "browser_download_url": "https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.3.1/Desk2XR-Host-Setup-v0.3.1.exe"
        }
      ]
    })JSON";

    HostUpdateSnapshot s1;
    if (!parse_github_release_json(validJson, "0.3.0", s1) ||
        !s1.update_available ||
        s1.latest_version != "0.3.1" ||
        s1.expected_size != 2984925ULL ||
        s1.expected_sha256 != "4445722afdd55ef45dca9b3f83425ab9dcdc4e4e5e26fee2172c4817eb365dbf") {
        return false;
    }

    HostUpdateSnapshot s2;
    if (!parse_github_release_json(validJson, "0.3.1", s2) || s2.update_available || s2.phase != HostUpdatePhase::Idle) {
        return false;
    }

    std::string evilJson = R"JSON({
      "tag_name": "v9.9.9",
      "assets": [
        {
          "name": "Desk2XR-Host-Setup-v9.9.9.exe",
          "size": 123456,
          "browser_download_url": "https://evil.example/Desk2XR-Host-Setup-v9.9.9.exe"
        }
      ]
    })JSON";
    HostUpdateSnapshot s3;
    if (!parse_github_release_json(evilJson, "0.3.2", s3) || s3.update_available) {
        return false;
    }
    return true;
}

} // namespace desk2xr
