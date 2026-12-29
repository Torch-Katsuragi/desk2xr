#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000006
#endif

#include <winsock2.h>
#include <windows.h>
#include <bcrypt.h>
#include <dxgi1_2.h>
#include <winrt/base.h>

#include "text_json_win.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace desk2xr {

struct HostConfig {
    std::string host_id;
    std::string server_name;
    std::string pairing_pin;
    std::string ui_lang = "auto";
    bool allow_lock_screen_input = true;
    bool relay_notifications = true;
    bool tailscale_enabled = false;
    bool pcvr_experimental_enabled = false;
    std::vector<std::string> paired_tokens;
    std::string media_hub_token;
    uint16_t media_hub_port = 49164u;
    int xr_audio_mix_mode = 0;   // legacy compatibility: 0=App+Mic, 1=App, 2=Mic, 3=App+Mic+PC, 4=Mute
    int xr_av_offset_ms = 40;    // -100..200 ms fine-tune offset for legacy mic
    int xr_vol_aura_app = 100;   // 0..200%
    int xr_vol_aura_mic = 100;   // 0..200%
    int xr_vol_pc_audio = 100;   // 0..200%
    bool xr_mute_aura_app = false;
    bool xr_mute_aura_mic = false;
    bool xr_mute_pc_audio = true;
    bool xr_mixer_open = true;
    std::string config_path;
};

inline bool fill_crypto_random(void* dst, size_t len) {
    if (len == 0) return true;
    return BCryptGenRandom(nullptr, static_cast<PUCHAR>(dst), static_cast<ULONG>(len),
                           BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

inline std::string random_hex(size_t bytes) {
    if (bytes == 0) return {};
    std::vector<uint8_t> buf(bytes);
    if (!fill_crypto_random(buf.data(), buf.size())) {
        std::random_device rd;
        for (size_t i = 0; i < buf.size(); ++i) {
            buf[i] = static_cast<uint8_t>(rd() & 0xFFu);
        }
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes * 2);
    for (uint8_t b : buf) {
        out.push_back(kHex[(b >> 4) & 0x0Fu]);
        out.push_back(kHex[b & 0x0Fu]);
    }
    return out;
}

inline std::string random_pin_6() {
    constexpr uint32_t kRange = 900000u;
    constexpr uint32_t kLimit = (UINT32_MAX / kRange) * kRange;
    for (int attempt = 0; attempt < 32; ++attempt) {
        uint32_t val = 0;
        if (!fill_crypto_random(&val, sizeof(val))) break;
        if (val < kLimit) {
            return std::to_string(100000u + (val % kRange));
        }
    }
    std::random_device rd;
    return std::to_string(100000u + (static_cast<uint32_t>(rd()) % kRange));
}

inline std::string get_computer_name_utf8() {
    wchar_t buf[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD sz = MAX_COMPUTERNAME_LENGTH + 1;
    if (GetComputerNameW(buf, &sz)) {
        return wide_to_utf8(std::wstring(buf, sz));
    }
    return "Desk2XRHost";
}

inline bool constant_time_equals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    uint8_t diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

inline std::string extract_header_value(const std::string& headers, const std::string& headerNameLower) {
    std::string lower = ascii_lower_copy(headers);
    std::string needle = "\n" + headerNameLower + ":";
    size_t pos = lower.find(needle);
    size_t valStart = 0;
    if (pos != std::string::npos) {
        valStart = pos + needle.size();
    } else if (lower.rfind(headerNameLower + ":", 0) == 0) {
        valStart = headerNameLower.size() + 1;
    } else {
        return {};
    }
    size_t eol = headers.find("\r\n", valStart);
    if (eol == std::string::npos) eol = headers.size();
    std::string val = headers.substr(valStart, eol - valStart);
    size_t first = val.find_first_not_of(" \t");
    if (first == std::string::npos) return {};
    size_t last = val.find_last_not_of(" \t");
    return val.substr(first, last - first + 1);
}

inline std::string format_host_config_json(const HostConfig& cfg) {
    std::ostringstream oss;
    oss << "{\n"
        << "  \"host_id\": \"" << json_escape(cfg.host_id) << "\",\n"
        << "  \"server_name\": \"" << json_escape(cfg.server_name) << "\",\n"
        << "  \"pairing_pin\": \"" << json_escape(cfg.pairing_pin) << "\",\n"
        << "  \"ui_lang\": \"" << json_escape(cfg.ui_lang.empty() ? "auto" : cfg.ui_lang) << "\",\n"
        << "  \"allow_lock_screen_input\": " << (cfg.allow_lock_screen_input ? "true" : "false") << ",\n"
        << "  \"relay_notifications\": " << (cfg.relay_notifications ? "true" : "false") << ",\n"
        << "  \"tailscale_enabled\": " << (cfg.tailscale_enabled ? "true" : "false") << ",\n"
        << "  \"pcvr_experimental_enabled\": " << (cfg.pcvr_experimental_enabled ? "true" : "false") << ",\n"
        << "  \"paired_tokens\": [";
    for (size_t i = 0; i < cfg.paired_tokens.size(); ++i) {
        if (i > 0) oss << ", ";
        oss << "\"" << json_escape(cfg.paired_tokens[i]) << "\"";
    }
    oss << "],\n"
        << "  \"media_hub_token\": \"" << json_escape(cfg.media_hub_token) << "\",\n"
        << "  \"media_hub_port\": " << cfg.media_hub_port << ",\n"
        << "  \"xr_audio_mix_mode\": " << cfg.xr_audio_mix_mode << ",\n"
        << "  \"xr_av_offset_ms\": " << cfg.xr_av_offset_ms << ",\n"
        << "  \"xr_vol_aura_app\": " << cfg.xr_vol_aura_app << ",\n"
        << "  \"xr_vol_aura_mic\": " << cfg.xr_vol_aura_mic << ",\n"
        << "  \"xr_vol_pc_audio\": " << cfg.xr_vol_pc_audio << ",\n"
        << "  \"xr_mute_aura_app\": " << (cfg.xr_mute_aura_app ? "true" : "false") << ",\n"
        << "  \"xr_mute_aura_mic\": " << (cfg.xr_mute_aura_mic ? "true" : "false") << ",\n"
        << "  \"xr_mute_pc_audio\": " << (cfg.xr_mute_pc_audio ? "true" : "false") << ",\n"
        << "  \"xr_mixer_open\": " << (cfg.xr_mixer_open ? "true" : "false") << "\n}\n";
    return oss.str();
}

inline void save_host_config(const HostConfig& cfg) {
    if (cfg.config_path.empty()) return;
    std::string body = format_host_config_json(cfg);
    std::wstring dstW = utf8_to_wide(cfg.config_path);
    std::string tmpPath = cfg.config_path + ".tmp";
    std::wstring tmpW = utf8_to_wide(tmpPath);
    if (dstW.empty() || tmpW.empty()) {
        std::ofstream ofs(cfg.config_path, std::ios::trunc | std::ios::binary);
        if (ofs) ofs.write(body.data(), static_cast<std::streamsize>(body.size()));
        return;
    }
    {
        FILE* f = _wfopen(tmpW.c_str(), L"wb");
        if (!f) return;
        size_t written = std::fwrite(body.data(), 1, body.size(), f);
        std::fflush(f);
        std::fclose(f);
        if (written != body.size()) {
            DeleteFileW(tmpW.c_str());
            return;
        }
    }
    if (!MoveFileExW(tmpW.c_str(), dstW.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmpW.c_str());
        FILE* f = _wfopen(dstW.c_str(), L"wb");
        if (f) {
            std::fwrite(body.data(), 1, body.size(), f);
            std::fclose(f);
        }
    }
}

inline HostConfig load_or_init_config(const std::string& path, const std::string& pinOverride) {
    HostConfig cfg;
    cfg.config_path = path;
    cfg.host_id = random_hex(16);
    cfg.server_name = get_computer_name_utf8();
    cfg.pairing_pin = pinOverride.empty() ? random_pin_6() : pinOverride;
    cfg.media_hub_token = random_hex(16);

    std::string existingContent;
    bool loadedExisting = false;
    std::wstring pathW = utf8_to_wide(path);
    std::ifstream ifs = pathW.empty() ? std::ifstream(path, std::ios::binary) : std::ifstream(pathW.c_str(), std::ios::binary);
    if (ifs) {
        loadedExisting = true;
        std::ostringstream ss;
        ss << ifs.rdbuf();
        existingContent = ss.str();
        std::string hid = extract_json_str_val(existingContent, "host_id");
        if (!hid.empty()) cfg.host_id = hid;
        std::string name = extract_json_str_val(existingContent, "server_name");
        if (!name.empty()) cfg.server_name = name;
        std::string lang = extract_json_str_val(existingContent, "ui_lang");
        if (!lang.empty()) cfg.ui_lang = lang;
        cfg.allow_lock_screen_input = extract_json_bool(existingContent, "allow_lock_screen_input", true);
        cfg.relay_notifications = extract_json_bool(existingContent, "relay_notifications", true);
        cfg.tailscale_enabled = extract_json_bool(existingContent, "tailscale_enabled", false);
        cfg.pcvr_experimental_enabled = extract_json_bool(existingContent, "pcvr_experimental_enabled", false);
        std::string mtok = extract_json_str_val(existingContent, "media_hub_token");
        if (mtok.size() >= 16) cfg.media_hub_token = mtok;
        int mport = extract_json_int(existingContent, "media_hub_port", 49164);
        if (mport >= 1024 && mport <= 65535) cfg.media_hub_port = static_cast<uint16_t>(mport);
        cfg.xr_audio_mix_mode = std::clamp(extract_json_int(existingContent, "xr_audio_mix_mode", 0), 0, 4);
        cfg.xr_av_offset_ms = std::clamp(extract_json_int(existingContent, "xr_av_offset_ms", 40), -100, 200);
        if (existingContent.find("\"xr_vol_aura_app\"") == std::string::npos) {
            cfg.xr_mute_aura_app = (cfg.xr_audio_mix_mode == 2 || cfg.xr_audio_mix_mode == 4);
            cfg.xr_mute_aura_mic = (cfg.xr_audio_mix_mode == 1 || cfg.xr_audio_mix_mode == 4);
            cfg.xr_mute_pc_audio = (cfg.xr_audio_mix_mode != 3);
        } else {
            cfg.xr_vol_aura_app = std::clamp(extract_json_int(existingContent, "xr_vol_aura_app", 100), 0, 200);
            cfg.xr_vol_aura_mic = std::clamp(extract_json_int(existingContent, "xr_vol_aura_mic", 100), 0, 200);
            cfg.xr_vol_pc_audio = std::clamp(extract_json_int(existingContent, "xr_vol_pc_audio", 100), 0, 200);
            cfg.xr_mute_aura_app = extract_json_bool(existingContent, "xr_mute_aura_app", false);
            cfg.xr_mute_aura_mic = extract_json_bool(existingContent, "xr_mute_aura_mic", false);
            cfg.xr_mute_pc_audio = extract_json_bool(existingContent, "xr_mute_pc_audio", true);
            cfg.xr_mixer_open = extract_json_bool(existingContent, "xr_mixer_open", true);
        }
        if (pinOverride.empty()) {
            std::string pin = extract_json_str_val(existingContent, "pairing_pin");
            if (pin.size() == 6) cfg.pairing_pin = pin;
        }
        size_t arrPos = existingContent.find("\"paired_tokens\"");
        if (arrPos != std::string::npos) {
            size_t lb = existingContent.find('[', arrPos);
            size_t rb = existingContent.find(']', lb == std::string::npos ? arrPos : lb);
            if (lb != std::string::npos && rb != std::string::npos) {
                std::string arr = existingContent.substr(lb + 1, rb - lb - 1);
                size_t p = 0;
                while (true) {
                    size_t q1 = arr.find('"', p);
                    if (q1 == std::string::npos) break;
                    size_t q2 = arr.find('"', q1 + 1);
                    if (q2 == std::string::npos) break;
                    std::string tok = arr.substr(q1 + 1, q2 - q1 - 1);
                    if (!tok.empty()) cfg.paired_tokens.push_back(tok);
                    p = q2 + 1;
                }
            }
        }
    }
    if (!loadedExisting || format_host_config_json(cfg) != existingContent) {
        save_host_config(cfg);
    }
    return cfg;
}

inline bool send_all(SOCKET s, const void* data, size_t len) {
    const char* p = static_cast<const char*>(data);
    size_t sent = 0;
    while (sent < len) {
        int n = send(s, p + sent, static_cast<int>(len - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

inline bool send_two_buffers(SOCKET s, const void* buf0, size_t len0, const void* buf1, size_t len1) {
    if (len1 == 0 || !buf1) {
        return send_all(s, buf0, len0);
    }
    if (len0 == 0 || !buf0) {
        return send_all(s, buf1, len1);
    }
    const char* p0 = static_cast<const char*>(buf0);
    const char* p1 = static_cast<const char*>(buf1);
    size_t rem0 = len0;
    size_t rem1 = len1;
    while (rem0 > 0 || rem1 > 0) {
        WSABUF bufs[2]{};
        DWORD bufCount = 0;
        if (rem0 > 0) {
            bufs[bufCount].buf = const_cast<char*>(p0);
            bufs[bufCount].len = static_cast<ULONG>(std::min<size_t>(rem0, 64u * 1024u * 1024u));
            ++bufCount;
        }
        if (rem1 > 0) {
            bufs[bufCount].buf = const_cast<char*>(p1);
            bufs[bufCount].len = static_cast<ULONG>(std::min<size_t>(rem1, 64u * 1024u * 1024u));
            ++bufCount;
        }
        DWORD bytesSent = 0;
        if (WSASend(s, bufs, bufCount, &bytesSent, 0, nullptr, nullptr) == SOCKET_ERROR || bytesSent == 0) {
            return false;
        }
        size_t adv = static_cast<size_t>(bytesSent);
        if (rem0 > 0) {
            size_t take0 = std::min(rem0, adv);
            p0 += take0;
            rem0 -= take0;
            adv -= take0;
        }
        if (adv > 0 && rem1 > 0) {
            size_t take1 = std::min(rem1, adv);
            p1 += take1;
            rem1 -= take1;
        }
    }
    return true;
}

inline bool recv_exact(SOCKET s, void* dst, size_t len) {
    char* p = static_cast<char*>(dst);
    size_t got = 0;
    while (got < len) {
        int n = recv(s, p + got, static_cast<int>(len - got), 0);
        if (n <= 0) return false;
        got += static_cast<size_t>(n);
    }
    return true;
}

inline void send_http_json(SOCKET s, int code, const std::string& status, const std::string& json) {
    std::ostringstream oss;
    oss << "HTTP/1.1 " << code << " " << status << "\r\n"
        << "Content-Type: application/json; charset=utf-8\r\n"
        << "Content-Length: " << json.size() << "\r\n"
        << "Connection: close\r\n\r\n"
        << json;
    std::string resp = oss.str();
    send_all(s, resp.data(), resp.size());
}

inline void send_http_binary(
    SOCKET s,
    const char* contentType,
    const void* data,
    size_t len,
    const std::string& extraHeaderLines = ""
) {
    std::ostringstream oss;
    oss << "HTTP/1.1 200 OK\r\n"
        << "Content-Type: " << contentType << "\r\n"
        << "Content-Length: " << len << "\r\n"
        << "Cache-Control: no-cache\r\n"
        << extraHeaderLines
        << "Connection: close\r\n\r\n";
    std::string hdr = oss.str();
    if (send_all(s, hdr.data(), hdr.size()) && len > 0) {
        send_all(s, data, len);
    }
}

inline std::string get_query_param(const std::string& target, const std::string& key) {
    size_t q = target.find('?');
    if (q == std::string::npos) return {};
    std::string qs = target.substr(q + 1);
    std::istringstream iss(qs);
    std::string kv;
    while (std::getline(iss, kv, '&')) {
        size_t eq = kv.find('=');
        if (eq != std::string::npos) {
            if (kv.substr(0, eq) == key) {
                return kv.substr(eq + 1);
            }
        }
    }
    return {};
}

inline std::string url_decode_query_value(const std::string& s) {
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        return -1;
    };
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '+') {
            out.push_back(' ');
        } else if (s[i] == '%' && i + 2 < s.size()) {
            int hi = hexVal(s[i + 1]);
            int lo = hexVal(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
            } else {
                out.push_back(s[i]);
            }
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

inline std::string url_encode_utf8(const std::string& s) {
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 3);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[(c >> 4) & 0xF]);
            out.push_back(hex[c & 0xF]);
        }
    }
    return out;
}

inline std::string detect_recommended_codec() {
    winrt::com_ptr<IDXGIFactory1> factory;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), factory.put_void())) && factory) {
        for (UINT i = 0;; ++i) {
            winrt::com_ptr<IDXGIAdapter1> adapter;
            if (factory->EnumAdapters1(i, adapter.put()) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(adapter->GetDesc1(&desc))) {
                if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0 && desc.VendorId == 0x10DE) {
                    return "hevc10";
                }
            }
        }
    }
    return "hevc";
}

} // namespace desk2xr
