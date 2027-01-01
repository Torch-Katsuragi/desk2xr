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
#include "text_json_win.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cwctype>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

inline constexpr const char* DESK2XR_HOST_VERSION = "0.5.2";
inline constexpr const wchar_t* DESK2XR_HOST_VERSION_W = L"0.5.2";
inline constexpr const char* DESK2XR_RECOMMENDED_VDD_VERSION = "26.12.3";

inline constexpr const char* DESK2XR_RELEASES_API_URL =
    "https://api.github.com/repos/Torch-Katsuragi/desk2xr/releases/latest";
inline constexpr const char* DESK2XR_RELEASES_HTML_URL =
    "https://github.com/Torch-Katsuragi/desk2xr/releases/latest";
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

struct HostSetupDiagnostics {
    std::string setup_issue;
    std::string vdd_version;
    std::string required_vdd_version = DESK2XR_RECOMMENDED_VDD_VERSION;
    std::string host_arch;
};

struct HostUpdateSnapshot {
    HostUpdatePhase phase = HostUpdatePhase::Idle;
    bool update_available = false;
    bool manual_update_required = false;
    std::string current_version = DESK2XR_HOST_VERSION;
    std::string latest_version;
    std::string min_vdd_version;
    std::string asset_name;
    std::string download_url;
    std::string expected_sha256;
    uint64_t expected_size = 0;
    int progress_pct = 0;
    std::string last_error;
    std::string setup_issue;
    std::string vdd_version;
    std::string required_vdd_version = DESK2XR_RECOMMENDED_VDD_VERSION;
    std::string host_arch;

    std::string to_json_fields() const {
        std::ostringstream oss;
        oss << "\"version\":\"" << json_escape(current_version) << "\","
            << "\"update_available\":" << (update_available ? "true" : "false") << ","
            << "\"manual_update_required\":" << (manual_update_required ? "true" : "false") << ","
            << "\"latest_version\":\"" << json_escape(latest_version) << "\","
            << "\"min_vdd_version\":\"" << json_escape(min_vdd_version) << "\","
            << "\"update_state\":\"" << host_update_phase_str(phase) << "\","
            << "\"update_progress\":" << progress_pct << ","
            << "\"update_error\":\"" << json_escape(last_error) << "\","
            << "\"setup_issue\":\"" << json_escape(setup_issue) << "\","
            << "\"vdd_version\":\"" << json_escape(vdd_version) << "\","
            << "\"required_vdd_version\":\"" << json_escape(required_vdd_version) << "\","
            << "\"host_arch\":\"" << json_escape(host_arch) << "\"";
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

inline std::wstring build_self_update_installer_args() {
    return L"/SILENT /SUPPRESSMSGBOXES /NORESTART /DESK2XR_SELF_UPDATE=1";
}

inline int compare_semver_n(const std::string& a, const std::string& b, size_t maxParts = 0) {
    auto va = parse_semver_parts(a);
    auto vb = parse_semver_parts(b);
    size_t n = std::max(va.size(), vb.size());
    if (maxParts > 0) n = std::min(n, maxParts);
    for (size_t i = 0; i < n; ++i) {
        int pa = (i < va.size()) ? va[i] : 0;
        int pb = (i < vb.size()) ? vb[i] : 0;
        if (pa < pb) return -1;
        if (pa > pb) return 1;
    }
    return 0;
}

inline std::string effective_required_vdd_version(const std::string& releaseMinVdd) {
    if (parse_semver_parts(releaseMinVdd).empty()) {
        return DESK2XR_RECOMMENDED_VDD_VERSION;
    }
    if (compare_semver_n(releaseMinVdd, DESK2XR_RECOMMENDED_VDD_VERSION, 3) > 0) {
        return strip_version_prefix(releaseMinVdd);
    }
    return DESK2XR_RECOMMENDED_VDD_VERSION;
}

inline bool is_newer_version(const std::string& currentVer, const std::string& candidateTag) {
    auto cand = parse_semver_parts(candidateTag);
    if (cand.empty()) return false;
    return compare_semver_n(currentVer, candidateTag) < 0;
}

inline bool is_native_os_arm64() {
#if defined(_M_ARM64) || defined(__aarch64__)
    return true;
#else
    HMODULE hK32 = GetModuleHandleW(L"kernel32.dll");
    if (!hK32) return false;
    auto pFn = reinterpret_cast<BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*)>(
        GetProcAddress(hK32, "IsWow64Process2"));
    if (!pFn) return false;
    USHORT procMach = 0;
    USHORT nativeMach = 0;
    if (!pFn(GetCurrentProcess(), &procMach, &nativeMach)) return false;
    (void)procMach;
    // IMAGE_FILE_MACHINE_ARM64 == 0xAA64
    return nativeMach == 0xAA64;
#endif
}

inline bool is_current_process_emulated_on_arm64() {
#if defined(_M_ARM64) || defined(__aarch64__)
    return false;
#else
    return is_native_os_arm64();
#endif
}

struct InstalledVddInfo {
    bool installed = false;
    std::string version;
};

inline InstalledVddInfo query_installed_mttvdd_info() {
    InstalledVddInfo info;
    static const wchar_t* kDisplayClassKey =
        L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
    HKEY hClass = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kDisplayClassKey, 0, KEY_READ | KEY_WOW64_64KEY, &hClass) != ERROR_SUCCESS) {
        return info;
    }

    auto readRegSz = [](HKEY hk, const wchar_t* valName) -> std::wstring {
        DWORD type = 0;
        DWORD bytes = 0;
        if (RegQueryValueExW(hk, valName, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS ||
            (type != REG_SZ && type != REG_EXPAND_SZ) || bytes < sizeof(wchar_t)) {
            return {};
        }
        std::wstring buf(bytes / sizeof(wchar_t) + 1, L'\0');
        DWORD actual = static_cast<DWORD>(buf.size() * sizeof(wchar_t));
        if (RegQueryValueExW(hk, valName, nullptr, &type, reinterpret_cast<LPBYTE>(&buf[0]), &actual) != ERROR_SUCCESS) {
            return {};
        }
        size_t nul = buf.find(L'\0');
        if (nul != std::wstring::npos) buf.resize(nul);
        return buf;
    };

    for (DWORD idx = 0;; ++idx) {
        wchar_t subName[64]{};
        DWORD subLen = static_cast<DWORD>(std::size(subName));
        LONG er = RegEnumKeyExW(hClass, idx, subName, &subLen, nullptr, nullptr, nullptr, nullptr);
        if (er == ERROR_NO_MORE_ITEMS) break;
        if (er != ERROR_SUCCESS) continue;
        HKEY hSub = nullptr;
        if (RegOpenKeyExW(hClass, subName, 0, KEY_READ | KEY_WOW64_64KEY, &hSub) != ERROR_SUCCESS) {
            continue;
        }
        std::wstring matchId = readRegSz(hSub, L"MatchingDeviceId");
        for (auto& ch : matchId) ch = static_cast<wchar_t>(std::towlower(ch));
        if (matchId.find(L"mttvdd") != std::wstring::npos) {
            info.installed = true;
            std::wstring verW = readRegSz(hSub, L"DriverVersion");
            if (!verW.empty()) {
                int n = WideCharToMultiByte(CP_UTF8, 0, verW.c_str(), -1, nullptr, 0, nullptr, nullptr);
                if (n > 1) {
                    std::string verUtf8(n - 1, '\0');
                    WideCharToMultiByte(CP_UTF8, 0, verW.c_str(), -1, &verUtf8[0], n, nullptr, nullptr);
                    if (info.version.empty() || compare_semver_n(verUtf8, info.version) > 0) {
                        info.version = verUtf8;
                    }
                }
            }
        }
        RegCloseKey(hSub);
    }
    RegCloseKey(hClass);
    return info;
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

    std::string bodyText = detail::extract_json_string_field(json, "body", 1);
    if (bodyText.empty()) {
        bodyText = detail::extract_json_string_field(json, "body", -1);
    }
    bool manualMarker = false;
    std::string minVddParsed;
    if (!bodyText.empty()) {
        std::string lowerBody = bodyText;
        for (char& ch : lowerBody) {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        if (lowerBody.find("desk2xr-manual-update-only") != std::string::npos ||
            lowerBody.find("desk2xr-requires-full-setup") != std::string::npos) {
            manualMarker = true;
        }
        size_t pos = lowerBody.find("desk2xr-min-vdd:");
        if (pos != std::string::npos) {
            pos += std::strlen("desk2xr-min-vdd:");
            while (pos < bodyText.size() && (bodyText[pos] == ' ' || bodyText[pos] == '\t')) ++pos;
            if (pos < bodyText.size() && (bodyText[pos] == 'v' || bodyText[pos] == 'V')) ++pos;
            size_t start = pos;
            while (pos < bodyText.size() &&
                   (std::isdigit(static_cast<unsigned char>(bodyText[pos])) || bodyText[pos] == '.')) {
                ++pos;
            }
            std::string cand = bodyText.substr(start, pos - start);
            while (!cand.empty() && cand.back() == '.') cand.pop_back();
            if (!parse_semver_parts(cand).empty()) {
                minVddParsed = cand;
            }
        }
    }
    outSnap.min_vdd_version = minVddParsed;
    outSnap.required_vdd_version = effective_required_vdd_version(minVddParsed);

    if (is_newer_version(curVer, tag)) {
        outSnap.manual_update_required = manualMarker;
        if (manualMarker) {
            outSnap.update_available = true;
            outSnap.phase = HostUpdatePhase::Available;
            return true;
        }
        if (outSnap.download_url.empty()) {
            outSnap.update_available = false;
            outSnap.phase = HostUpdatePhase::Idle;
            return true;
        }
        outSnap.update_available = true;
        outSnap.phase = HostUpdatePhase::Available;
    } else {
        outSnap.manual_update_required = false;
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
        const bool wasRunning = m_running.exchange(false);
        if (wasRunning) {
            m_bgCv.notify_all();
        }
        if (m_bgThread.joinable()) m_bgThread.join();
        std::thread apThread;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            if (m_applyThread.joinable()) apThread = std::move(m_applyThread);
        }
        if (apThread.joinable()) apThread.join();
    }

    using SetupDiagProvider = std::function<HostSetupDiagnostics(const std::string& requiredVddMin)>;

    void set_setup_diag_provider(SetupDiagProvider provider) {
        std::lock_guard<std::mutex> lk(m_diagMu);
        m_setupDiagProvider = std::move(provider);
    }

    HostUpdateSnapshot snapshot() const {
        HostUpdateSnapshot snap;
        SetupDiagProvider provider;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            snap = m_snap;
        }
        {
            std::lock_guard<std::mutex> lk(m_diagMu);
            provider = m_setupDiagProvider;
        }
        std::string reqVdd = effective_required_vdd_version(snap.min_vdd_version);
        snap.required_vdd_version = reqVdd;
        snap.host_arch = is_native_os_arm64() ? "arm64" : "x64";
        if (provider) {
            HostSetupDiagnostics d = provider(reqVdd);
            snap.setup_issue = d.setup_issue;
            snap.vdd_version = d.vdd_version;
            if (!d.required_vdd_version.empty()) {
                snap.required_vdd_version = d.required_vdd_version;
            }
            if (!d.host_arch.empty()) {
                snap.host_arch = d.host_arch;
            }
        }
        return snap;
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
            perform_check_once(false);
            done.store(true);
        }).detach();

        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(maxWaitMs);
        while (!done.load() && std::chrono::steady_clock::now() < deadline && m_running.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        return snapshot();
    }

    bool start_apply_update_async() {
        HostUpdateSnapshot jobSnap;
        bool needsFreshFetch = false;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            if (m_snap.phase == HostUpdatePhase::Downloading ||
                m_snap.phase == HostUpdatePhase::Verifying ||
                m_snap.phase == HostUpdatePhase::Installing) {
                return true;
            }
            if (m_snap.manual_update_required) {
                m_snap.last_error = "manual_update_required";
                return false;
            }
            if (m_applyThread.joinable()) {
                m_applyThread.join();
            }
            needsFreshFetch = (!m_snap.update_available || m_snap.download_url.empty() ||
                               m_snap.phase == HostUpdatePhase::Checking ||
                               m_snap.phase == HostUpdatePhase::Error);
            m_snap.phase = HostUpdatePhase::Downloading;
            m_snap.progress_pct = 0;
            m_snap.last_error.clear();
            jobSnap = m_snap;
        }
        notify_gui();
        m_applyThread = std::thread([this, jobSnap, needsFreshFetch]() mutable {
            if (needsFreshFetch) {
                std::string relBody, relErr;
                if (!winhttp_fetch(utf8_to_wide(DESK2XR_RELEASES_API_URL), true, &relBody, nullptr, 0, relErr, nullptr, nullptr)) {
                    std::lock_guard<std::mutex> lk(m_mu);
                    m_snap.phase = HostUpdatePhase::Error;
                    m_snap.last_error = relErr.empty() ? "release_check_failed" : relErr;
                    notify_gui();
                    return;
                }
                HostUpdateSnapshot parsed;
                if (!parse_github_release_json(relBody, DESK2XR_HOST_VERSION, parsed)) {
                    std::lock_guard<std::mutex> lk(m_mu);
                    m_snap.phase = HostUpdatePhase::Error;
                    m_snap.last_error = parsed.last_error.empty() ? "release_parse_failed" : parsed.last_error;
                    notify_gui();
                    return;
                }
                {
                    std::lock_guard<std::mutex> lk(m_mu);
                    m_snap = parsed;
                    if (parsed.manual_update_required) {
                        m_snap.last_error = "manual_update_required";
                        notify_gui();
                        return;
                    }
                    if (!parsed.update_available || parsed.download_url.empty()) {
                        m_snap.phase = HostUpdatePhase::Idle;
                        m_snap.update_available = false;
                        notify_gui();
                        return;
                    }
                    m_snap.phase = HostUpdatePhase::Downloading;
                    m_snap.progress_pct = 0;
                    m_snap.last_error.clear();
                    jobSnap = m_snap;
                }
                notify_gui();
            }
            run_download_and_install(jobSnap);
        });
        return true;
    }

    bool start_force_reinstall_latest_async() {
        HostUpdateSnapshot jobSnap;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            if (m_snap.phase == HostUpdatePhase::Downloading ||
                m_snap.phase == HostUpdatePhase::Verifying ||
                m_snap.phase == HostUpdatePhase::Installing) {
                return true;
            }
            if (m_applyThread.joinable()) {
                m_applyThread.join();
            }
            m_snap.phase = HostUpdatePhase::Downloading;
            m_snap.progress_pct = 0;
            m_snap.last_error.clear();
            jobSnap = m_snap;
        }
        notify_gui();
        m_applyThread = std::thread([this, jobSnap]() mutable {
            if (jobSnap.download_url.empty()) {
                std::string relBody, relErr;
                if (winhttp_fetch(utf8_to_wide(DESK2XR_RELEASES_API_URL), true, &relBody, nullptr, 0, relErr, nullptr, nullptr)) {
                    HostUpdateSnapshot parsed;
                    if (parse_github_release_json(relBody, DESK2XR_HOST_VERSION, parsed) && !parsed.download_url.empty()) {
                        jobSnap.latest_version = parsed.latest_version;
                        jobSnap.asset_name = parsed.asset_name;
                        jobSnap.download_url = parsed.download_url;
                        jobSnap.expected_sha256 = parsed.expected_sha256;
                        jobSnap.expected_size = parsed.expected_size;
                    }
                }
                if (jobSnap.download_url.empty()) {
                    std::lock_guard<std::mutex> lk(m_mu);
                    m_snap.phase = HostUpdatePhase::Error;
                    m_snap.last_error = "no_installer_asset";
                    notify_gui();
                    return;
                }
            }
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
            perform_check_once(true);
            std::unique_lock<std::mutex> lk(m_bgMu);
            m_bgCv.wait_for(lk, std::chrono::hours(6), [this]() { return !m_running.load(); });
        }
    }

    void perform_check_once(bool isBackground = false) {
        if (m_checkInFlight.exchange(true)) return;
        HostUpdateSnapshot prevSnap;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            if (m_snap.phase == HostUpdatePhase::Downloading ||
                m_snap.phase == HostUpdatePhase::Verifying ||
                m_snap.phase == HostUpdatePhase::Installing) {
                m_checkInFlight.store(false);
                return;
            }
            prevSnap = m_snap;
            if (!isBackground) {
                m_snap.phase = HostUpdatePhase::Checking;
                m_snap.last_error.clear();
            }
        }
        if (!isBackground) {
            notify_gui();
        }

        std::string body, err;
        bool fetched = winhttp_fetch(
            utf8_to_wide(DESK2XR_RELEASES_API_URL),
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
                    } else if (isBackground) {
                        DESK2XR_LOG_WARN("[updater] Background release parse failed: %s", parsed.last_error.c_str());
                        m_snap = prevSnap;
                    } else {
                        m_snap.phase = HostUpdatePhase::Error;
                        m_snap.last_error = parsed.last_error;
                    }
                } else if (isBackground) {
                    DESK2XR_LOG_WARN("[updater] Background release check failed: %s", err.c_str());
                    m_snap = prevSnap;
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
        const uint64_t untilUnix = static_cast<uint64_t>(std::time(nullptr)) + 300ULL;
        HKEY hk = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Desk2XR", 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &hk, nullptr) == ERROR_SUCCESS) {
            RegSetValueExW(hk, L"SelfUpdatePreserveUntilUnix", 0, REG_QWORD,
                           reinterpret_cast<const BYTE*>(&untilUnix), sizeof(untilUnix));
            RegCloseKey(hk);
        }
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
        HKEY hk = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Desk2XR", 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS) {
            RegDeleteValueW(hk, L"SelfUpdatePreserveUntilUnix");
            RegCloseKey(hk);
        }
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
        DWORD origHostPid = GetCurrentProcessId();
        std::wstring escaped = targetExe;
        std::wstring cmd =
            L"powershell.exe -NoProfile -WindowStyle Hidden -Command \""
            L"if (" + std::to_wstring(setupPid) + L" -gt 0) { Wait-Process -Id " + std::to_wstring(setupPid) + L" -ErrorAction SilentlyContinue }; "
            L"while (Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -like 'Desk2XR-Host-Setup*' }) { Start-Sleep -Milliseconds 300 }; "
            L"Start-Sleep -Milliseconds 800; "
            L"if (Get-Process -Id " + std::to_wstring(origHostPid) + L" -ErrorAction SilentlyContinue) { "
            L"  Remove-ItemProperty -Path 'HKCU:\\Software\\Desk2XR' -Name 'SelfUpdatePreserveUntilUnix' -ErrorAction SilentlyContinue; "
            L"  Remove-Item -Path (Join-Path $env:LOCALAPPDATA 'Desk2XRHost\\self_update_preserve_topology.flag') -Force -ErrorAction SilentlyContinue; "
            L"  exit 0 "
            L"}; "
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
        std::wstring fileName = utf8_to_wide(job.asset_name.empty() ? ("Desk2XR-Host-Setup-v" + job.latest_version + ".exe") : job.asset_name);
        std::wstring partPath = std::wstring(tempDir) + fileName + L".part";
        std::wstring finalPath = std::wstring(tempDir) + fileName;

        std::string dlErr;
        bool dlOk = winhttp_fetch(
            utf8_to_wide(job.download_url),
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
                bool recoveredDigest = false;
                std::string freshBody, freshErr;
                if (winhttp_fetch(utf8_to_wide(DESK2XR_RELEASES_API_URL), true, &freshBody, nullptr, 0, freshErr, nullptr, nullptr)) {
                    HostUpdateSnapshot freshSnap;
                    if (parse_github_release_json(freshBody, DESK2XR_HOST_VERSION, freshSnap) &&
                        !freshSnap.download_url.empty() && !freshSnap.expected_sha256.empty()) {
                        if (!actualHex.empty() && actualHex == freshSnap.expected_sha256) {
                            DESK2XR_LOG_INFO("[updater] SHA-256 matched refreshed release digest");
                            job.expected_sha256 = freshSnap.expected_sha256;
                            recoveredDigest = true;
                        } else if (freshSnap.expected_sha256 != job.expected_sha256) {
                            std::string retryErr;
                            if (winhttp_fetch(utf8_to_wide(freshSnap.download_url), false, nullptr, &partPath,
                                              freshSnap.expected_size, retryErr, nullptr, nullptr)) {
                                std::string retryHex = sha256_file_hex(partPath);
                                if (!retryHex.empty() && retryHex == freshSnap.expected_sha256) {
                                    DESK2XR_LOG_INFO("[updater] SHA-256 matched re-downloaded release asset");
                                    job = freshSnap;
                                    recoveredDigest = true;
                                }
                            }
                        }
                    }
                }
                if (!recoveredDigest) {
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
        std::wstring args = build_self_update_installer_args();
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
            if (err == ERROR_ELEVATION_REQUIRED) {
                sei.lpVerb = L"runas";
                if (ShellExecuteExW(&sei)) {
                    err = 0;
                } else {
                    err = GetLastError();
                }
            }
            if (err != 0) {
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
    mutable std::mutex m_diagMu;
    SetupDiagProvider m_setupDiagProvider;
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

    // Semver 3-part comparison and release metadata markers
    if (compare_semver_n("26.12.3.103", "26.12.3", 3) != 0 ||
        compare_semver_n("26.12.2.999", "26.12.3", 3) >= 0 ||
        compare_semver_n("25.9.1.0", "26.12.3", 3) >= 0) {
        return false;
    }

    std::string manualJson = R"JSON({
      "tag_name": "v0.4.0",
      "body": "Major installer update.\n<!-- desk2xr-manual-update-only -->\n<!-- desk2xr-min-vdd: 27.1.0 -->",
      "assets": [
        {
          "name": "Desk2XR-Host-Setup-v0.4.0.exe",
          "size": 3000000,
          "browser_download_url": "https://github.com/Torch-Katsuragi/desk2xr/releases/download/v0.4.0/Desk2XR-Host-Setup-v0.4.0.exe"
        }
      ]
    })JSON";
    HostUpdateSnapshot s4;
    if (!parse_github_release_json(manualJson, "0.3.12", s4) ||
        !s4.update_available ||
        !s4.manual_update_required ||
        s4.min_vdd_version != "27.1.0" ||
        s4.required_vdd_version != "27.1.0") {
        return false;
    }

    HostUpdateSnapshot s5;
    if (!parse_github_release_json(manualJson, "0.4.0", s5) ||
        s5.update_available ||
        s5.manual_update_required ||
        s5.min_vdd_version != "27.1.0") {
        return false;
    }

    s5.host_arch = "arm64";
    if (s5.to_json_fields().find("\"host_arch\":\"arm64\"") == std::string::npos) {
        return false;
    }

    const std::wstring instArgs = build_self_update_installer_args();
    if (instArgs.find(L"/SILENT") == std::wstring::npos ||
        instArgs.find(L"/SUPPRESSMSGBOXES") == std::wstring::npos ||
        instArgs.find(L"/NORESTART") == std::wstring::npos ||
        instArgs.find(L"/DESK2XR_SELF_UPDATE=1") == std::wstring::npos) {
        return false;
    }

    return true;
}

} // namespace desk2xr
