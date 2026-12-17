#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <windows.h>

#include "sources.hpp"
#include "display_ctrl.hpp"
#include "capture.hpp"
#include "encoder_nvenc.hpp"
#include "input.hpp"
#include "input_crypto_win.hpp"
#include "gamepad_vigem_win.hpp"
#include "cursor_vis_win.hpp"
#include "audio.hpp"
#include "kb_bridge_win.hpp"
#include "thumbnail.hpp"
#include "discovery.hpp"
#include "usb_bridge.hpp"
#include "qos_win.hpp"
#include "updater_win.hpp"
#include "logger_win.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

#pragma pack(push, 1)
struct KdvHeader {
    uint32_t magic;       // 0x4B445631 ("KDV1")
    uint16_t flags;       // bit0: keyframe, bit1: resolution changed
    uint16_t width;
    uint16_t height;
    uint16_t reserved;
    uint64_t pts_us;
    uint32_t payload_len;
};
static_assert(sizeof(KdvHeader) == 24, "KdvHeader must be 24 bytes");

struct Kdv2Header {
    uint32_t magic;            // 0x4B445632 ("KDV2")
    uint16_t flags;            // bit0..5 same as KdvHeader; bit8: av1
    uint16_t width;
    uint16_t height;
    uint8_t  codec_id;         // 0=h264, 1=hevc, 2=hevc10, 3=av1
    uint8_t  abr_tier;         // 0=USB, 1=LAN, 2=Tailscale/Direct, 3=WAN/Relay
    uint32_t frame_id;         // monotonic >= 1
    uint64_t pts_us;           // capture/encode timestamp
    uint64_t host_send_ts_us;  // steady clock microseconds before send
    uint32_t payload_len;
};
static_assert(sizeof(Kdv2Header) == 36, "Kdv2Header must be 36 bytes");
static constexpr uint16_t KDV_FLAG_AV1 = 256;

struct SocketTcpSnapshot {
    bool valid = false;
    uint32_t rttUs = 0;
    uint32_t minRttUs = 0;
    uint32_t bytesInFlight = 0;
    uint32_t cwnd = 0;
};

inline SocketTcpSnapshot query_socket_tcp_info(SOCKET s) {
    SocketTcpSnapshot snap;
#if defined(SIO_TCP_INFO) && (NTDDI_VERSION >= NTDDI_WIN10_RS2)
    if (s == INVALID_SOCKET) return snap;
    DWORD infoVer = 0;
    TCP_INFO_v0 info{};
    DWORD bytesReturned = 0;
    if (WSAIoctl(s, SIO_TCP_INFO, &infoVer, sizeof(infoVer),
                 &info, sizeof(info), &bytesReturned, nullptr, nullptr) == 0 &&
        bytesReturned >= sizeof(TCP_INFO_v0)) {
        snap.valid = true;
        snap.rttUs = info.RttUs;
        snap.minRttUs = info.MinRttUs;
        snap.bytesInFlight = info.BytesInFlight;
        snap.cwnd = info.Cwnd;
    }
#else
    (void)s;
#endif
    return snap;
}

class StreamAbrController {
public:
    enum Tier : uint8_t {
        TIER_USB = 0,
        TIER_LAN = 1,
        TIER_TAILSCALE_DIRECT = 2,
        TIER_WAN_RELAY = 3,
    };

    StreamAbrController(bool isUsb, uint32_t initBitrate, uint32_t userCeiling, uint8_t initTier)
        : m_isUsb(isUsb),
          m_currentBitrate(initBitrate),
          m_userCeiling(userCeiling),
          m_tier(initTier),
          m_tierAtomic(initTier),
          m_bitrateAtomic(initBitrate) {
        auto now = std::chrono::steady_clock::now();
        m_lastReconfigAt = now - std::chrono::seconds(1);
        m_lastOveruseAt = now - std::chrono::seconds(2);
    }

    uint8_t current_tier() const { return m_tierAtomic.load(std::memory_order_relaxed); }
    uint32_t current_bitrate() const { return m_bitrateAtomic.load(std::memory_order_relaxed); }

    void on_client_feedback(const D2xFeedbackPayload& fb) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_lastFb = fb;
        m_hasFb = true;
        m_lastFbAt = std::chrono::steady_clock::now();
    }

    bool should_gate_pre_encode(const SocketTcpSnapshot& tcp, bool forceKeyOrInitial) const {
        if (forceKeyOrInitial || !tcp.valid) return false;
        uint32_t br = m_bitrateAtomic.load(std::memory_order_relaxed);
        uint64_t bdpMs = std::clamp<uint64_t>(static_cast<uint64_t>(tcp.rttUs / 1000u) + 28ULL, 28ULL, 180ULL);
        uint32_t maxInFlight = static_cast<uint32_t>(std::max<uint64_t>(
            131072ULL, (static_cast<uint64_t>(br) / 8ULL) * bdpMs / 1000ULL));
        return tcp.bytesInFlight > maxInFlight;
    }

    bool evaluate_bitrate(
        std::chrono::steady_clock::time_point now,
        const SocketTcpSnapshot& tcp,
        double lastSendMs,
        bool isFg,
        uint32_t multiStreamCapBps,
        uint32_t& outNewBitrate
    ) {
        std::lock_guard<std::mutex> lk(m_mtx);
        uint32_t effectiveCap = std::min(m_userCeiling, multiStreamCapBps);

        if (m_isUsb) {
            m_tier = TIER_USB;
        } else if (tcp.valid && tcp.rttUs > 0) {
            uint32_t baseRtt = (tcp.minRttUs > 0) ? tcp.minRttUs : tcp.rttUs;
            if (m_minRttObservedUs == 0 || baseRtt < m_minRttObservedUs) {
                m_minRttObservedUs = baseRtt;
            }
            if (tcp.rttUs >= 45000u && baseRtt >= 35000u) {
                m_tier = TIER_WAN_RELAY;
                m_lastRelayAt = now;
            } else if (tcp.rttUs < 20000u && (m_tier != TIER_WAN_RELAY || (now - m_lastRelayAt) >= std::chrono::milliseconds(1500))) {
                m_tier = (m_minRttObservedUs >= 12000u) ? TIER_TAILSCALE_DIRECT : TIER_LAN;
            } else if (m_tier == TIER_LAN && m_minRttObservedUs >= 12000u) {
                m_tier = TIER_TAILSCALE_DIRECT;
            }
        }
        m_tierAtomic.store(m_tier, std::memory_order_relaxed);

        uint32_t tierCeiling = effectiveCap;
        if (m_tier == TIER_WAN_RELAY) {
            tierCeiling = std::min<uint32_t>(effectiveCap, 18000000u);
        } else if (m_tier == TIER_TAILSCALE_DIRECT) {
            tierCeiling = std::min<uint32_t>(effectiveCap, 45000000u);
        }

        if (m_isUsb) {
            outNewBitrate = effectiveCap;
            bool diffBig = std::abs(static_cast<int64_t>(outNewBitrate) - static_cast<int64_t>(m_currentBitrate)) >
                           static_cast<int64_t>(m_currentBitrate / 10);
            if (!diffBig) return false;
            m_currentBitrate = outNewBitrate;
            m_bitrateAtomic.store(m_currentBitrate, std::memory_order_relaxed);
            m_lastReconfigAt = now;
            return true;
        }

        bool fbFresh = m_hasFb && (now - m_lastFbAt) < std::chrono::milliseconds(600);
        uint32_t minRtt = (tcp.valid && tcp.minRttUs > 0) ? tcp.minRttUs : m_minRttObservedUs;
        bool tcpBloat = tcp.valid && minRtt > 0 &&
                        tcp.rttUs > minRtt + std::max<uint32_t>(20000u, minRtt / 2u);
        bool fbOveruse = fbFresh && (m_lastFb.owd_slope_us_per_s > 25000 ||
                                     (m_lastFb.client_flags & 2u) != 0 ||
                                     m_lastFb.decode_queue_depth >= 4u);
        bool sendSlow = lastSendMs > 30.0;

        uint32_t target = m_currentBitrate;
        if (tcpBloat || fbOveruse || sendSlow) {
            m_lastOveruseAt = now;
            uint32_t measuredBps = 0;
            if (fbFresh && m_lastFb.interval_ms >= 50u && m_lastFb.rx_bytes_delta > 0u) {
                measuredBps = static_cast<uint32_t>(
                    (static_cast<uint64_t>(m_lastFb.rx_bytes_delta) * 8000ULL) / m_lastFb.interval_ms);
            }
            uint32_t aimdCut = static_cast<uint32_t>(static_cast<uint64_t>(m_currentBitrate) * 82ULL / 100ULL);
            if (measuredBps > 1500000u) {
                uint32_t rxCut = static_cast<uint32_t>(static_cast<uint64_t>(measuredBps) * 85ULL / 100ULL);
                target = std::min(aimdCut, rxCut);
            } else {
                target = aimdCut;
            }
            target = std::clamp<uint32_t>(target, 3000000u, tierCeiling);
        } else {
            if (m_currentBitrate > tierCeiling) {
                target = tierCeiling;
            } else if ((now - m_lastOveruseAt) >= std::chrono::milliseconds(900) && isFg) {
                target = std::min<uint32_t>(
                    tierCeiling,
                    static_cast<uint32_t>(static_cast<uint64_t>(m_currentBitrate) * 108ULL / 100ULL + 500000ULL)
                );
            }
        }

        if ((now - m_lastReconfigAt) < std::chrono::milliseconds(500)) {
            return false;
        }
        bool bigChange = std::abs(static_cast<int64_t>(target) - static_cast<int64_t>(m_currentBitrate)) >=
                         static_cast<int64_t>(std::max<uint32_t>(500000u, m_currentBitrate / 10u));
        if (!bigChange) return false;

        m_currentBitrate = target;
        m_bitrateAtomic.store(target, std::memory_order_relaxed);
        m_lastReconfigAt = now;
        outNewBitrate = target;
        return true;
    }

private:
    bool m_isUsb = false;
    std::mutex m_mtx;
    uint32_t m_currentBitrate = 50000000u;
    uint32_t m_userCeiling = 50000000u;
    uint8_t m_tier = TIER_LAN;
    uint32_t m_minRttObservedUs = 0;
    D2xFeedbackPayload m_lastFb{};
    bool m_hasFb = false;
    std::chrono::steady_clock::time_point m_lastFbAt{};
    std::chrono::steady_clock::time_point m_lastReconfigAt{};
    std::chrono::steady_clock::time_point m_lastOveruseAt{};
    std::chrono::steady_clock::time_point m_lastRelayAt{};
    std::atomic<uint8_t> m_tierAtomic{ TIER_LAN };
    std::atomic<uint32_t> m_bitrateAtomic{ 50000000u };
};

struct KdiPacket {
    uint32_t magic;       // 0x4B444931 ("KDI1")
    uint16_t cmd;
    int16_t button_or_delta;
    float norm_x;
    float norm_y;
};
static_assert(sizeof(KdiPacket) == 16, "KdiPacket must be 16 bytes");

struct KuiPacket {
    uint32_t magic;       // 0x4B554931 ("KUI1")
    uint64_t session_key;
    uint32_t seq;
    KdiPacket kdi;
};
static_assert(sizeof(KuiPacket) == 32, "KuiPacket must be 32 bytes");
#pragma pack(pop)

constexpr uint32_t KDV1_MAGIC = 0x4B445631u;
constexpr uint32_t KDV2_MAGIC = 0x4B445632u;
constexpr uint32_t KDI1_MAGIC = 0x4B444931u;
constexpr uint32_t KUI1_MAGIC = 0x4B554931u;
constexpr uint16_t KDV_FLAG_HOST_SHUTDOWN           = 0x0010u;
constexpr uint16_t KDV_FLAG_HOST_SHUTDOWN_CANCELLED = 0x0020u;

struct HostConfig {
    std::string host_id;
    std::string server_name;
    std::string pairing_pin;
    std::string ui_lang = "auto";
    bool allow_lock_screen_input = true;
    std::vector<std::string> paired_tokens;
    std::string config_path;
};

inline std::string random_hex(size_t bytes) {
    static std::random_device rd;
    static std::mt19937_64 gen(rd());
    std::ostringstream oss;
    for (size_t i = 0; i < bytes; ++i) {
        uint8_t b = static_cast<uint8_t>(gen() & 0xFF);
        oss << std::hex << std::setw(2) << std::setfill('0') << (int)b;
    }
    return oss.str();
}

inline std::string random_pin_6() {
    static std::random_device rd;
    static std::mt19937 gen(rd());
    std::uniform_int_distribution<int> dist(100000, 999999);
    return std::to_string(dist(gen));
}

inline std::string get_computer_name_utf8() {
    wchar_t buf[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD sz = MAX_COMPUTERNAME_LENGTH + 1;
    if (GetComputerNameW(buf, &sz)) {
        return wide_to_utf8(std::wstring(buf, sz));
    }
    return "Desk2XRHost";
}

inline std::string extract_json_string(const std::string& json, const std::string& key) {
    std::string pat = "\"" + key + "\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return {};
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return {};
    pos = json.find('"', pos + 1);
    if (pos == std::string::npos) return {};
    size_t end = json.find('"', pos + 1);
    if (end == std::string::npos) return {};
    return json.substr(pos + 1, end - pos - 1);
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
    std::string lower = headers;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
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

inline bool is_host_currently_locked() {
    if (SysBridgeClient::instance().is_raw_secure_desktop_active()) return true;
    HDESK hd = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (hd) {
        wchar_t deskName[128]{};
        DWORD needed = 0;
        bool nonDefault = GetUserObjectInformationW(hd, UOI_NAME, deskName, sizeof(deskName), &needed) &&
                          (_wcsicmp(deskName, L"Default") != 0);
        CloseDesktop(hd);
        if (nonDefault) return true;
    } else if (GetLastError() == ERROR_ACCESS_DENIED) {
        return true;
    }
    HWND fg = GetForegroundWindow();
    if (fg) {
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        if (pid != 0) {
            HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (hProc) {
                wchar_t exePath[MAX_PATH * 2]{};
                DWORD cch = ARRAYSIZE(exePath);
                bool lockProc = false;
                if (QueryFullProcessImageNameW(hProc, 0, exePath, &cch)) {
                    const wchar_t* base = std::wcsrchr(exePath, L'\\');
                    base = base ? (base + 1) : exePath;
                    lockProc = (_wcsicmp(base, L"LockApp.exe") == 0 ||
                                _wcsicmp(base, L"LogonUI.exe") == 0);
                }
                CloseHandle(hProc);
                if (lockProc) return true;
            }
        }
    }
    return false;
}

inline void save_host_config(const HostConfig& cfg) {
    std::ofstream ofs(cfg.config_path, std::ios::trunc | std::ios::binary);
    if (!ofs) return;
    ofs << "{\n"
        << "  \"host_id\": \"" << json_escape(cfg.host_id) << "\",\n"
        << "  \"server_name\": \"" << json_escape(cfg.server_name) << "\",\n"
        << "  \"pairing_pin\": \"" << json_escape(cfg.pairing_pin) << "\",\n"
        << "  \"ui_lang\": \"" << json_escape(cfg.ui_lang.empty() ? "auto" : cfg.ui_lang) << "\",\n"
        << "  \"allow_lock_screen_input\": " << (cfg.allow_lock_screen_input ? "true" : "false") << ",\n"
        << "  \"paired_tokens\": [";
    for (size_t i = 0; i < cfg.paired_tokens.size(); ++i) {
        if (i > 0) ofs << ", ";
        ofs << "\"" << json_escape(cfg.paired_tokens[i]) << "\"";
    }
    ofs << "]\n}\n";
}

inline HostConfig load_or_init_config(const std::string& path, const std::string& pinOverride) {
    HostConfig cfg;
    cfg.config_path = path;
    cfg.host_id = random_hex(16);
    cfg.server_name = get_computer_name_utf8();
    cfg.pairing_pin = pinOverride.empty() ? random_pin_6() : pinOverride;

    std::ifstream ifs(path, std::ios::binary);
    if (ifs) {
        std::ostringstream ss;
        ss << ifs.rdbuf();
        std::string content = ss.str();
        std::string hid = extract_json_string(content, "host_id");
        if (!hid.empty()) cfg.host_id = hid;
        std::string name = extract_json_string(content, "server_name");
        if (!name.empty()) cfg.server_name = name;
        std::string lang = extract_json_string(content, "ui_lang");
        if (!lang.empty()) cfg.ui_lang = lang;
        {
            std::string pat = "\"allow_lock_screen_input\"";
            size_t bPos = content.find(pat);
            if (bPos != std::string::npos) {
                size_t col = content.find(':', bPos + pat.size());
                if (col != std::string::npos) {
                    size_t valPos = content.find_first_not_of(" \t\r\n", col + 1);
                    if (valPos != std::string::npos) {
                        if (content.compare(valPos, 5, "false") == 0) cfg.allow_lock_screen_input = false;
                        else if (content.compare(valPos, 4, "true") == 0) cfg.allow_lock_screen_input = true;
                    }
                }
            }
        }
        if (pinOverride.empty()) {
            std::string pin = extract_json_string(content, "pairing_pin");
            if (pin.size() == 6) cfg.pairing_pin = pin;
        }
        size_t arrPos = content.find("\"paired_tokens\"");
        if (arrPos != std::string::npos) {
            size_t lb = content.find('[', arrPos);
            size_t rb = content.find(']', lb == std::string::npos ? arrPos : lb);
            if (lb != std::string::npos && rb != std::string::npos) {
                std::string arr = content.substr(lb + 1, rb - lb - 1);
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
    save_host_config(cfg);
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

class Desk2XRHostServer {
public:
    Desk2XRHostServer(HostConfig cfg, std::string exeDir, uint16_t tcpPort = 49152, uint16_t udpPort = 49153)
        : m_cfg(std::move(cfg)),
          m_oneTimeKey(random_hex(6)),
          m_tcpPort(tcpPort),
          m_udpPort(udpPort),
          m_displayMgr(std::move(exeDir), [this]() -> size_t {
              std::lock_guard<std::mutex> l(m_sessionsMutex);
              return m_activeStreams.size();
          }) {
        SysBridgeClient::instance().set_secure_desktop_control_allowed(m_cfg.allow_lock_screen_input);
        m_displayMgr.set_on_system_shutdown_callback([this](bool queryPhase, bool confirmedEnd) {
            notify_system_session_ending(queryPhase, confirmedEnd);
        });
        HostUpdater::instance().set_setup_diag_provider([this](const std::string& reqVddMin) {
            return compute_setup_diagnostics_cached(reqVddMin);
        });
    }

    ~Desk2XRHostServer() {
        HostUpdater::instance().set_setup_diag_provider(nullptr);
        stop();
    }

    void notify_system_session_ending(bool queryPhase, bool confirmedEnd) {
        if (queryPhase) {
            m_hostShutdownAnnounced.store(true, std::memory_order_release);
            DESK2XR_LOG_INFO("[power] WM_QUERYENDSESSION -> announcing host shutdown to active streams");
        } else if (!confirmedEnd) {
            m_hostShutdownAnnounced.store(false, std::memory_order_release);
            m_hostShutdownConfirmed.store(false, std::memory_order_release);
            DESK2XR_LOG_INFO("[power] WM_ENDSESSION(cancelled) -> clearing shutdown state");
        } else {
            m_hostShutdownAnnounced.store(true, std::memory_order_release);
            m_hostShutdownConfirmed.store(true, std::memory_order_release);
            DESK2XR_LOG_INFO("[power] WM_ENDSESSION(confirmed) -> ending active streams");
        }
    }

    void set_on_paired_callback(std::function<void(const std::string&)> cb) {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        m_onPairedCallback = std::move(cb);
    }

    std::string server_name() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        return m_cfg.server_name;
    }

    std::string pairing_pin() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        return m_cfg.pairing_pin;
    }

    std::string ui_lang() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        return m_cfg.ui_lang.empty() ? "auto" : m_cfg.ui_lang;
    }

    void set_ui_lang(const std::string& lang) {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        m_cfg.ui_lang = lang.empty() ? "auto" : lang;
        save_host_config(m_cfg);
    }

    bool allow_lock_screen_input() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        return m_cfg.allow_lock_screen_input;
    }

    void set_allow_lock_screen_input(bool v) {
        {
            std::lock_guard<std::mutex> lock(m_cfgMutex);
            m_cfg.allow_lock_screen_input = v;
            save_host_config(m_cfg);
        }
        SysBridgeClient::instance().set_secure_desktop_control_allowed(v);
    }

    uint16_t tcp_port() const { return m_tcpPort; }

    bool has_paired_clients() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        return !m_cfg.paired_tokens.empty();
    }

    std::string last_paired_device() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        return m_lastPairedDevice;
    }

    size_t active_stream_count() {
        std::lock_guard<std::mutex> lock(m_sessionsMutex);
        return m_activeStreams.size();
    }

    bool is_ar_only() const { return m_displayMgr.is_ar_only_mode(); }
    bool is_vdd_installed() const { return m_displayMgr.is_vdd_available(); }

    void force_restore_displays() {
        m_clearTypeGuard.restore();
        ScreenToolsManager::instance().clear_blackout();
        std::string err;
        m_displayMgr.set_ar_only_mode(false, 0, err);
    }

    std::string regenerate_one_time_key() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        m_oneTimeKey = random_hex(6);
        return m_oneTimeKey;
    }

    std::string build_pairing_qr_uri() {
        std::string otk;
        {
            std::lock_guard<std::mutex> lock(m_cfgMutex);
            otk = m_oneTimeKey;
        }
        auto addrs = get_local_ipv4_addresses();
        std::string ipCsv;
        size_t maxIps = std::min<size_t>(2, addrs.size());
        for (size_t i = 0; i < maxIps; ++i) {
            if (i > 0) ipCsv.push_back(',');
            ipCsv += addrs[i];
        }
        std::ostringstream oss;
        oss << "desk2xr://pair?ip=" << url_encode_utf8(ipCsv)
            << "&id=" << url_encode_utf8(m_cfg.host_id)
            << "&k=" << url_encode_utf8(otk);
        if (m_tcpPort != 49152) {
            oss << "&p=" << m_tcpPort;
        }
        DESK2XR_LOG_INFO("[qr] generated pairing QR (id_prefix=%.8s, ips=%s, port=%u)",
                         m_cfg.host_id.c_str(), ipCsv.c_str(), m_tcpPort);
        return oss.str();
    }

    void stop() {
        m_stop.store(true);
        m_gamepadCtrl.unplug_all();
        m_clearTypeGuard.restore();
        ClipboardWatcher::instance().stop();
        ScreenToolsManager::instance().stop();
        HostUpdater::instance().stop();
        m_usbBridge.stop();
        m_mdns.stop();
        m_thumbMgr.stop();
        m_displayMgr.stop();
        if (m_listenSock != INVALID_SOCKET) {
            closesocket(m_listenSock);
            m_listenSock = INVALID_SOCKET;
        }
        if (m_udpSock != INVALID_SOCKET) {
            closesocket(m_udpSock);
            m_udpSock = INVALID_SOCKET;
        }
        if (m_udpThread.joinable()) m_udpThread.join();
    }

    bool run() {
        HostUpdater::instance().start_background_checker();
        ScreenToolsManager::instance().start();
        ClipboardWatcher::instance().start([](const ClipboardSnapshot&) {
            PcKeyboardBridgeSession::notify_local_clipboard_changed();
        });
        m_displayMgr.start();

        m_listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (m_listenSock == INVALID_SOCKET) return false;

        int yes = 1;
        setsockopt(m_listenSock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));

        const uint16_t kPortCandidates[] = {
            m_tcpPort, 49154, 49155, 49156, 49157, 49158, 49159, 49160, 49161, 49162
        };
        bool bound = false;
        uint16_t initialPort = m_tcpPort;
        for (uint16_t cand : kPortCandidates) {
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = INADDR_ANY;
            addr.sin_port = htons(cand);
            if (bind(m_listenSock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != SOCKET_ERROR) {
                m_tcpPort = cand;
                bound = true;
                if (cand != initialPort) {
                    DESK2XR_LOG_WARN("[server] Default TCP port %u busy; bound fallback TCP port %u", initialPort, m_tcpPort);
                }
                break;
            }
        }
        if (!bound) {
            DESK2XR_LOG_ERR("[server] TCP bind failed on %u and all fallback ports (err=%d)", initialPort, WSAGetLastError());
            return false;
        }
        if (listen(m_listenSock, SOMAXCONN) == SOCKET_ERROR) {
            DESK2XR_LOG_ERR("[server] TCP listen port %u failed (err=%d)", m_tcpPort, WSAGetLastError());
            return false;
        }

        m_mdns.start(m_cfg.server_name, m_cfg.host_id, m_tcpPort);
        m_usbBridge.start(m_tcpPort);
        m_udpThread = std::thread(&Desk2XRHostServer::udp_discovery_loop, this);

        auto localAddrs = get_local_ipv4_addresses();
        std::string addrList;
        for (size_t i = 0; i < localAddrs.size(); ++i) {
            if (i > 0) addrList += ", ";
            addrList += localAddrs[i];
        }
        DESK2XR_LOG_INFO("[server] Listening TCP %u / UDP %u | IPs=[%s] | vdd=%d | codec=%s",
                         m_tcpPort, m_udpPort, addrList.c_str(),
                         m_displayMgr.is_vdd_available() ? 1 : 0,
                         detect_recommended_codec().c_str());

        while (!m_stop.load()) {
            sockaddr_in clientAddr{};
            int addrLen = sizeof(clientAddr);
            SOCKET clientSock = accept(m_listenSock, reinterpret_cast<sockaddr*>(&clientAddr), &addrLen);
            if (clientSock == INVALID_SOCKET) {
                if (m_stop.load()) break;
                continue;
            }
            char ipBuf[INET_ADDRSTRLEN]{};
            inet_ntop(AF_INET, &clientAddr.sin_addr, ipBuf, sizeof(ipBuf));
            std::string clientIp(ipBuf[0] ? ipBuf : "unknown");
            std::thread(&Desk2XRHostServer::handle_client, this, clientSock, std::move(clientIp)).detach();
        }
        return true;
    }

private:
    void udp_discovery_loop() {
        ScopedThreadQoS udpQos(THREAD_PRIORITY_HIGHEST);
        m_udpSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (m_udpSock == INVALID_SOCKET) return;

        int yes = 1;
        setsockopt(m_udpSock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
        setsockopt(m_udpSock, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&yes), sizeof(yes));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = INADDR_ANY;
        addr.sin_port = htons(m_udpPort);

        if (bind(m_udpSock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
            DESK2XR_LOG_ERR("[udp] bind port %u failed (err=%d)", m_udpPort, WSAGetLastError());
            return;
        }

        DWORD rcvTimeoutMs = 3000;
        setsockopt(m_udpSock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&rcvTimeoutMs), sizeof(rcvTimeoutMs));

        std::vector<std::string> joinedIfIps;
        auto join_multicast_interfaces = [&]() {
            ip_mreq mreqAny{};
            inet_pton(AF_INET, "239.255.75.68", &mreqAny.imr_multiaddr);
            mreqAny.imr_interface.s_addr = INADDR_ANY;
            setsockopt(m_udpSock, IPPROTO_IP, IP_ADD_MEMBERSHIP, reinterpret_cast<const char*>(&mreqAny), sizeof(mreqAny));
            for (const auto& localIp : get_local_ipv4_addresses()) {
                if (std::find(joinedIfIps.begin(), joinedIfIps.end(), localIp) != joinedIfIps.end()) continue;
                ip_mreq mreqIf{};
                inet_pton(AF_INET, "239.255.75.68", &mreqIf.imr_multiaddr);
                if (inet_pton(AF_INET, localIp.c_str(), &mreqIf.imr_interface) == 1) {
                    setsockopt(m_udpSock, IPPROTO_IP, IP_ADD_MEMBERSHIP, reinterpret_cast<const char*>(&mreqIf), sizeof(mreqIf));
                    joinedIfIps.push_back(localIp);
                }
            }
        };
        join_multicast_interfaces();

        char buf[512];
        while (!m_stop.load()) {
            sockaddr_in from{};
            int fromLen = sizeof(from);
            int n = recvfrom(m_udpSock, buf, sizeof(buf) - 1, 0, reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (n <= 0) {
                if (m_stop.load()) break;
                if (WSAGetLastError() == WSAETIMEDOUT) {
                    join_multicast_interfaces();
                }
                continue;
            }
            if (n >= static_cast<int>(sizeof(Kue2Header) + 16u)) {
                Kue2Header u2h{};
                std::memcpy(&u2h, buf, sizeof(u2h));
                if (u2h.magic == KUE2_MAGIC && u2h.ver == D2X_PROTO_VER_2 &&
                    u2h.session_key != 0 && u2h.seq != 0 &&
                    u2h.payload_len <= D2X_V2_MAX_PAYLOAD &&
                    n == static_cast<int>(sizeof(Kue2Header) + u2h.payload_len + 16u)) {
                    std::shared_ptr<UdpStreamTarget> target;
                    {
                        std::lock_guard<std::mutex> lock(m_sessionsMutex);
                        for (const auto& st : m_activeStreams) {
                            if (st.isVideo && st.udpTarget && st.udpTarget->key == u2h.session_key &&
                                st.alive && st.alive->load(std::memory_order_relaxed)) {
                                target = st.udpTarget;
                                break;
                            }
                        }
                    }
                    if (target && target->alive.load(std::memory_order_relaxed) && target->encEnabled) {
                        if (auto* ch = target->udpV2.channel(u2h.chan)) {
                            const uint8_t* ct = reinterpret_cast<const uint8_t*>(buf) + sizeof(Kue2Header);
                            const uint8_t* tag = ct + u2h.payload_len;
                            std::vector<uint8_t> plain;
                            if (ch->decrypt_kue2(u2h, ct, tag, plain)) {
                                if (u2h.chan == D2X_CHAN_FEEDBACK &&
                                    u2h.type == D2X_TYPE_FEEDBACK_METRICS &&
                                    plain.size() == sizeof(D2xFeedbackPayload)) {
                                    D2xFeedbackPayload fb{};
                                    std::memcpy(&fb, plain.data(), sizeof(fb));
                                    if (target->abr) {
                                        target->abr->on_client_feedback(fb);
                                    }
                                } else if (u2h.chan == D2X_CHAN_DECK &&
                                           plain.size() == sizeof(D2xDeckPayload)) {
                                    D2xDeckPayload dk{};
                                    std::memcpy(&dk, plain.data(), sizeof(dk));
                                    auto nowTp = std::chrono::steady_clock::now();
                                    if (u2h.type == D2X_TYPE_DECK_ACTION) {
                                        m_deckCtrl.execute_action(dk.action_id, dk.latched_mods, dk.locked_mods, nowTp);
                                    } else {
                                        m_deckCtrl.apply_state(dk.latched_mods, dk.locked_mods, nowTp);
                                    }
                                } else if (u2h.chan == D2X_CHAN_GAMEPAD &&
                                           u2h.type == D2X_TYPE_GAMEPAD_STATE &&
                                           plain.size() == sizeof(D2xGamepadPayload)) {
                                    D2xGamepadPayload gp{};
                                    std::memcpy(&gp, plain.data(), sizeof(gp));
                                    if (target->streamSessionId != 0) {
                                        m_lastGamepadStreamId.store(target->streamSessionId, std::memory_order_relaxed);
                                    }
                                    m_gamepadCtrl.apply_snapshot(gp, std::chrono::steady_clock::now());
                                }
                            }
                        }
                    }
                    continue;
                }
            }
            if (n == static_cast<int>(sizeof(KuePacket)) || n == static_cast<int>(sizeof(KuiPacket))) {
                KdiPacket kdi{};
                uint64_t sessKey = 0;
                uint32_t pktSeq = 0;
                bool isEncrypted = (n == static_cast<int>(sizeof(KuePacket)));
                KuePacket kue{};
                if (isEncrypted) {
                    std::memcpy(&kue, buf, sizeof(kue));
                    if (kue.magic != KUE1_MAGIC || kue.session_key == 0 || kue.seq == 0) {
                        continue;
                    }
                    sessKey = kue.session_key;
                    pktSeq = kue.seq;
                } else {
                    KuiPacket kui{};
                    std::memcpy(&kui, buf, sizeof(kui));
                    if (kui.magic != KUI1_MAGIC || kui.session_key == 0 || kui.kdi.magic != KDI1_MAGIC ||
                        (kui.kdi.cmd != 0 && kui.kdi.cmd != KDI_CMD_MOUSE_MOVE)) {
                        continue;
                    }
                    sessKey = kui.session_key;
                    pktSeq = kui.seq;
                    kdi = kui.kdi;
                }

                std::shared_ptr<UdpStreamTarget> target;
                {
                    std::lock_guard<std::mutex> lock(m_sessionsMutex);
                    for (const auto& st : m_activeStreams) {
                        if (st.isVideo && st.udpTarget && st.udpTarget->key == sessKey &&
                            st.alive && st.alive->load(std::memory_order_relaxed)) {
                            target = st.udpTarget;
                            break;
                        }
                    }
                }
                if (target && target->alive.load(std::memory_order_relaxed)) {
                    if (target->encEnabled) {
                        if (!isEncrypted) {
                            // Anti-downgrade: drop plaintext KUI1 once AES-256-GCM was negotiated
                            continue;
                        }
                        uint8_t plain12[12]{};
                        {
                            std::lock_guard<std::mutex> clk(target->udpCryptoMtx);
                            if (!target->udpCipher.decrypt_kue(kue, plain12)) {
                                continue;
                            }
                        }
                        kdi.magic = KDI1_MAGIC;
                        std::memcpy(&kdi.cmd, plain12, 12);
                        if (kdi.cmd != 0 && kdi.cmd != KDI_CMD_MOUSE_MOVE) {
                            continue;
                        }
                    } else if (isEncrypted) {
                        continue;
                    }

                    if (kdi.cmd == 0) {
                        static const char kAck[] = "KUI1OK";
                        sendto(m_udpSock, kAck, 6, 0, reinterpret_cast<sockaddr*>(&from), fromLen);
                    } else {
                        uint32_t prev = target->lastSeq.load(std::memory_order_relaxed);
                        if (isEncrypted || prev == 0 || static_cast<int32_t>(pktSeq - prev) > 0) {
                            target->lastSeq.store(pktSeq, std::memory_order_relaxed);
                            bool secNow = target->showingSecure.load(std::memory_order_relaxed);
                            if (secNow && !SysBridgeClient::instance().is_secure_desktop_control_allowed()) {
                                continue;
                            }
                            RECT liveRect{};
                            float inNx = kdi.norm_x;
                            float inNy = kdi.norm_y;
                            {
                                std::lock_guard<std::mutex> rlk(target->rectMtx);
                                liveRect = target->liveRect;
                                if (secNow && target->secureCapRect.right > target->secureCapRect.left &&
                                    target->secureStreamW > 0 && target->secureStreamH > 0) {
                                    map_norm_through_letterbox_to_rect(
                                        kdi.norm_x, kdi.norm_y,
                                        static_cast<int>(target->secureStreamW),
                                        static_cast<int>(target->secureStreamH),
                                        target->secureViewport, target->secureCapRect, inNx, inNy
                                    );
                                    liveRect = target->secureCapRect;
                                }
                            }
                            int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now().time_since_epoch()
                            ).count();
                            target->lastInputMs.store(nowMs, std::memory_order_relaxed);
                            bool allowOut = !secNow && !target->isWindowStream.load(std::memory_order_relaxed);
                            TouchCursorVisibility::instance().on_explicit_mouse_input();
                            inject_mouse_for_rect(KDI_CMD_MOUSE_MOVE, 0, inNx, inNy, liveRect, allowOut);
                        }
                    }
                }
                continue;
            }
            buf[n] = '\0';
            if (std::string(buf).find("DESK2XR_DISCOVER") != std::string::npos) {
                auto addrs = get_local_ipv4_addresses();
                std::ostringstream oss;
                oss << "{\"id\":\"" << json_escape(m_cfg.host_id) << "\","
                    << "\"name\":\"" << json_escape(m_cfg.server_name) << "\","
                    << "\"port\":" << m_tcpPort << ","
                    << "\"version\":\"" << DESK2XR_HOST_VERSION << "\","
                    << "\"addresses\":" << ipv4_list_to_json(addrs) << "}";
                std::string reply = oss.str();
                sendto(m_udpSock, reply.data(), static_cast<int>(reply.size()), 0, reinterpret_cast<sockaddr*>(&from), fromLen);
                char fromIpBuf[INET_ADDRSTRLEN]{};
                inet_ntop(AF_INET, &from.sin_addr, fromIpBuf, sizeof(fromIpBuf));
                if (HostLogger::instance().should_log_throttled(std::string("udp_disc:") + fromIpBuf, 5000)) {
                    DESK2XR_LOG_INFO("[udp] DESK2XR_DISCOVER answered to %s", fromIpBuf);
                }
            }
        }
    }

    bool is_authorized(const std::string& headers, const std::string& target, std::string* outMatchedToken = nullptr) {
        std::string tok = get_query_param(target, "token");
        if (tok.empty()) {
            size_t pos = headers.find("Authorization:");
            if (pos == std::string::npos) pos = headers.find("authorization:");
            if (pos != std::string::npos) {
                size_t b = headers.find("Bearer ", pos);
                if (b != std::string::npos) {
                    size_t e = headers.find_first_of("\r\n", b + 7);
                    tok = headers.substr(b + 7, e - (b + 7));
                }
            }
        }
        if (tok.empty()) return false;
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        for (const auto& t : m_cfg.paired_tokens) {
            if (constant_time_equals(t, tok)) {
                if (outMatchedToken) *outMatchedToken = tok;
                return true;
            }
        }
        return false;
    }

    void send_http_json(SOCKET s, int code, const std::string& status, const std::string& json) {
        std::ostringstream oss;
        oss << "HTTP/1.1 " << code << " " << status << "\r\n"
            << "Content-Type: application/json; charset=utf-8\r\n"
            << "Content-Length: " << json.size() << "\r\n"
            << "Connection: close\r\n\r\n"
            << json;
        std::string resp = oss.str();
        send_all(s, resp.data(), resp.size());
    }

    void send_http_binary(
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

    void handle_client(SOCKET s, std::string clientIp) {
        struct SocketAutoClose {
            SOCKET sock;
            ~SocketAutoClose() {
                if (sock != INVALID_SOCKET) {
                    closesocket(sock);
                    sock = INVALID_SOCKET;
                }
            }
        } sockGuard{ s };

        try {
        int nodelay = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));

        std::string req;
        char chBuf[2048];
        size_t headerEnd = std::string::npos;
        while (req.size() < 32768) {
            int n = recv(s, chBuf, sizeof(chBuf), 0);
            if (n <= 0) {
                return;
            }
            req.append(chBuf, n);
            headerEnd = req.find("\r\n\r\n");
            if (headerEnd != std::string::npos) break;
        }
        if (headerEnd == std::string::npos) {
            return;
        }

        std::string headerBlock = req.substr(0, headerEnd);
        std::string preBody = req.substr(headerEnd + 4);

        size_t firstLineEnd = headerBlock.find("\r\n");
        std::string firstLine = (firstLineEnd == std::string::npos) ? headerBlock : headerBlock.substr(0, firstLineEnd);
        std::istringstream lineIss(firstLine);
        std::string method, target;
        lineIss >> method >> target;

        std::string path = target;
        size_t qPos = path.find('?');
        if (qPos != std::string::npos) path = path.substr(0, qPos);

        auto parseContentLength = [&]() -> long long {
            std::string clVal = extract_header_value(headerBlock, "content-length");
            if (clVal.empty()) return 0LL;
            return std::atoll(clVal.c_str());
        };
        auto readFullBody = [&](size_t maxBodyBytes, std::string& outBody) -> bool {
            outBody = preBody;
            long long cl = parseContentLength();
            if (cl < 0 || cl > static_cast<long long>(maxBodyBytes)) {
                send_http_json(s, 413, "Payload Too Large", "{\"ok\":false,\"error\":\"payload_too_large\"}");
                return false;
            }
            if (cl > 0) {
                size_t want = static_cast<size_t>(cl);
                outBody.reserve(want);
                std::vector<char> bodyBuf(32768);
                while (outBody.size() < want) {
                    size_t rem = want - outBody.size();
                    int toRead = static_cast<int>(std::min<size_t>(rem, bodyBuf.size()));
                    int n = recv(s, bodyBuf.data(), toRead, 0);
                    if (n <= 0) break;
                    outBody.append(bodyBuf.data(), static_cast<size_t>(n));
                }
            }
            return true;
        };

        if (method == "GET" && path == "/api/info") {
            auto addrs = get_local_ipv4_addresses();
            bool usbWired = is_client_wired_usb(clientIp);
            auto upd = HostUpdater::instance().snapshot();
            std::ostringstream oss;
            oss << "{\"id\":\"" << json_escape(m_cfg.host_id) << "\","
                << "\"name\":\"" << json_escape(m_cfg.server_name) << "\","
                << upd.to_json_fields() << ","
                << "\"port\":" << m_tcpPort << ","
                << "\"usb_wired\":" << (usbWired ? "true" : "false") << ","
                << "\"addresses\":" << ipv4_list_to_json(addrs) << ","
                << "\"requires_pair\":true}";
            send_http_json(s, 200, "OK", oss.str());
            if (HostLogger::instance().should_log_throttled(
                    std::string("info:") + clientIp + (usbWired ? ":usb" : ":lan"), 10000)) {
                DESK2XR_LOG_INFO("[http] GET /api/info from=%s usb_wired=%d", clientIp.c_str(), usbWired ? 1 : 0);
            }
            return;
        }

        if (method == "POST" && path == "/api/pair") {
            if (is_host_currently_locked()) {
                DESK2XR_LOG_WARN("[pair] from=%s -> REJECTED 403 host_locked", clientIp.c_str());
                send_http_json(s, 403, "Forbidden", "{\"ok\":false,\"error\":\"host_locked\"}");
                return;
            }
            std::string body;
            if (!readFullBody(4096u, body)) return;
            std::string pin = extract_json_string(body, "pin");
            std::string otk = extract_json_string(body, "otk");
            std::string devName = extract_json_string(body, "device_name");
            std::function<void(const std::string&)> onPairedCb;
            std::string respJson;
            bool pairedOk = false;
            bool usedOtk = false;
            bool vddSnap = false;
            std::string codecSnap;
            {
                std::lock_guard<std::mutex> lock(m_cfgMutex);
                auto nowTP = std::chrono::steady_clock::now();
                if (nowTP < m_pairLockoutUntil) {
                    DESK2XR_LOG_WARN("[pair] from=%s -> REJECTED 429 too_many_attempts", clientIp.c_str());
                    send_http_json(s, 429, "Too Many Requests", "{\"ok\":false,\"error\":\"too_many_attempts\"}");
                    return;
                }
                bool otkValid = (!otk.empty() && constant_time_equals(otk, m_oneTimeKey));
                bool pinValid = (!pin.empty() && constant_time_equals(pin, m_cfg.pairing_pin));
                if (!otkValid && !pinValid) {
                    m_pairFailCount++;
                    if (m_pairFailCount >= 5) {
                        m_pairLockoutUntil = nowTP + std::chrono::seconds(60);
                        m_pairFailCount = 0;
                        m_oneTimeKey = random_hex(6);
                    }
                    DESK2XR_LOG_WARN("[pair] from=%s device=\"%s\" -> REJECTED 403 invalid_pin (otk_provided=%d, pin_provided=%d)",
                                     clientIp.c_str(), devName.empty() ? "Android XR" : devName.c_str(),
                                     !otk.empty() ? 1 : 0, !pin.empty() ? 1 : 0);
                    send_http_json(s, 403, "Forbidden", "{\"ok\":false,\"error\":\"invalid_pin\"}");
                    return;
                }
                m_pairFailCount = 0;
                usedOtk = otkValid;
                if (otkValid) {
                    m_oneTimeKey = random_hex(6);
                }
                std::string token = random_hex(24);
                m_cfg.paired_tokens.push_back(token);
                save_host_config(m_cfg);
                m_lastPairedDevice = devName.empty() ? "Android XR" : devName;
                onPairedCb = m_onPairedCallback;

                auto addrs = get_local_ipv4_addresses();
                bool usbWired = is_client_wired_usb(clientIp);
                bool vdd = m_displayMgr.is_vdd_available();
                std::string codec = detect_recommended_codec();
                vddSnap = vdd;
                codecSnap = codec;
                pairedOk = true;
                std::ostringstream oss;
                oss << "{\"ok\":true,"
                    << "\"token\":\"" << token << "\","
                    << "\"id\":\"" << json_escape(m_cfg.host_id) << "\","
                    << "\"name\":\"" << json_escape(m_cfg.server_name) << "\","
                    << "\"usb_wired\":" << (usbWired ? "true" : "false") << ","
                    << "\"vdd_available\":" << (vdd ? "true" : "false") << ","
                    << "\"recommended_codec\":\"" << codec << "\","
                    << "\"addresses\":" << ipv4_list_to_json(addrs) << "}";
                respJson = oss.str();
            }
            if (pairedOk) {
                DESK2XR_LOG_INFO("[pair] from=%s device=\"%s\" method=%s -> SUCCESS (vdd=%d, codec=%s)",
                                 clientIp.c_str(),
                                 devName.empty() ? "Android XR" : devName.c_str(),
                                 usedOtk ? "otk" : "pin",
                                 vddSnap ? 1 : 0,
                                 codecSnap.c_str());
            }
            send_http_json(s, 200, "OK", respJson);
            if (onPairedCb) {
                onPairedCb(devName.empty() ? "Android XR" : devName);
            }
            return;
        }

        // Authenticate BEFORE reading any remaining request body to prevent pre-auth memory DoS
        std::string authToken;
        if (!is_authorized(headerBlock, target, &authToken)) {
            DESK2XR_LOG_WARN("[http] 401 Unauthorized %s %s from=%s", method.c_str(), path.c_str(), clientIp.c_str());
            send_http_json(s, 401, "Unauthorized", "{\"ok\":false,\"error\":\"unauthorized\"}");
            return;
        }
        m_displayMgr.touch_activity();

        if (method == "POST" && path == "/api/clipboard/files") {
            long long cl = parseContentLength();
            if (cl <= 0 || cl > static_cast<long long>(MAX_FILE_CLIPBOARD_SYNC_BYTES + 262144u)) {
                send_http_json(s, 413, "Payload Too Large", "{\"ok\":false,\"error\":\"payload_too_large\"}");
                return;
            }
            bool doPaste = (get_query_param(target, "paste") == "1");
            std::string err;
            if (!receive_and_set_clipboard_files_d2xf(s, preBody, static_cast<uint64_t>(cl), doPaste, err)) {
                send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                send_http_json(s, 200, "OK", "{\"ok\":true}");
            }
            return;
        }

        std::string body;
        {
            const size_t maxBodyBytes = (path == "/api/clipboard") ? MAX_CLIPBOARD_HTTP_BODY : 65536u;
            if (!readFullBody(maxBodyBytes, body)) return;
        }

        if (method == "GET" && path == "/api/ping") {
            auto upd = HostUpdater::instance().snapshot();
            auto clip = ClipboardWatcher::instance().snapshot();
            std::ostringstream oss;
            oss << "{\"ok\":true,\"ar_only_mode\":"
                << (m_displayMgr.is_ar_only_mode() ? "true," : "false,")
                << "\"physical_blackout\":"
                << (ScreenToolsManager::instance().is_blackout_enabled() ? "true," : "false,")
                << upd.to_json_fields()
                << ",\"clip_seq\":" << clip.seq
                << ",\"clip_kind\":\"" << json_escape(clip.kind) << "\""
                << ",\"clip_hash\":\"" << json_escape(clip.hash) << "\""
                << ",\"clip_files_bytes\":" << clip.files_total_bytes
                << ",\"clip_files_count\":" << clip.files_count << "}";
            send_http_json(s, 200, "OK", oss.str());
            return;
        }

        if (method == "POST" && path == "/api/host/update/check") {
            auto upd = HostUpdater::instance().check_now_blocking(4500);
            send_http_json(s, 200, "OK", std::string("{\"ok\":true,") + upd.to_json_fields() + "}");
            return;
        }

        if (method == "POST" && path == "/api/host/update/apply") {
            bool started = HostUpdater::instance().start_apply_update_async();
            auto upd = HostUpdater::instance().snapshot();
            send_http_json(
                s,
                started ? 200 : 400,
                started ? "OK" : "Bad Request",
                std::string("{\"ok\":") + (started ? "true," : "false,") + upd.to_json_fields() + "}"
            );
            return;
        }

        if (method == "POST" && path == "/api/host/setup/action") {
            std::string body;
            if (!readFullBody(4096u, body)) return;
            std::string action = extract_json_string(body, "action");
            if (action == "reinstall_setup") {
                bool started = HostUpdater::instance().start_force_reinstall_latest_async();
                auto upd = HostUpdater::instance().snapshot();
                send_http_json(
                    s,
                    started ? 200 : 400,
                    started ? "OK" : "Bad Request",
                    std::string("{\"ok\":") + (started ? "true,\"action\":\"reinstall_setup\"," : "false,\"action\":\"reinstall_setup\",")
                        + upd.to_json_fields() + "}"
                );
                return;
            }
            if (action == "install_vdd") {
                if (is_native_os_arm64() && !m_displayMgr.is_vdd_available()) {
                    send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"arm64_vdd_whql_unsupported\"}");
                    return;
                }
                wchar_t curExe[MAX_PATH]{};
                DWORD n = GetModuleFileNameW(nullptr, curExe, MAX_PATH);
                std::wstring curW = (n > 0 && n < MAX_PATH) ? std::wstring(curExe, n) : std::wstring();
                size_t sl = curW.find_last_of(L"\\/");
                std::wstring dirW = (sl != std::wstring::npos) ? curW.substr(0, sl) : L".";
                std::wstring ps1 = dirW + L"\\Update-VirtualDisplayDriver.ps1";
                if (GetFileAttributesW(ps1.c_str()) == INVALID_FILE_ATTRIBUTES) {
                    std::wstring ps2 = dirW + L"\\..\\..\\scripts\\Update-VirtualDisplayDriver.ps1";
                    if (GetFileAttributesW(ps2.c_str()) != INVALID_FILE_ATTRIBUTES) {
                        ps1 = ps2;
                    } else {
                        ps1.clear();
                    }
                }
                const char* mode = "release_page";
                if (!ps1.empty()) {
                    std::wstring args = L"-NoProfile -ExecutionPolicy Bypass -File \"" + ps1 + L"\"";
                    ShellExecuteW(nullptr, L"open", L"powershell.exe", args.c_str(), dirW.c_str(), SW_SHOWNORMAL);
                    mode = "script";
                } else {
                    ShellExecuteW(
                        nullptr,
                        L"open",
                        L"https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest",
                        nullptr,
                        nullptr,
                        SW_SHOWNORMAL
                    );
                }
                invalidate_setup_diag_cache();
                DESK2XR_LOG_INFO("[setup] Triggered install_vdd from remote action (%s)", mode);
                send_http_json(s, 200, "OK", std::string("{\"ok\":true,\"action\":\"install_vdd\",\"launched\":\"") + mode + "\"}");
                return;
            }
            if (action == "install_vigem") {
                wchar_t curExe[MAX_PATH]{};
                DWORD n = GetModuleFileNameW(nullptr, curExe, MAX_PATH);
                std::wstring curW = (n > 0 && n < MAX_PATH) ? std::wstring(curExe, n) : std::wstring();
                size_t sl = curW.find_last_of(L"\\/");
                std::wstring dirW = (sl != std::wstring::npos) ? curW.substr(0, sl) : L".";
                std::wstring ps1 = dirW + L"\\Install-ViGEmBusDriver.ps1";
                if (GetFileAttributesW(ps1.c_str()) == INVALID_FILE_ATTRIBUTES) {
                    std::wstring ps2 = dirW + L"\\..\\..\\scripts\\Install-ViGEmBusDriver.ps1";
                    if (GetFileAttributesW(ps2.c_str()) != INVALID_FILE_ATTRIBUTES) {
                        ps1 = ps2;
                    } else {
                        ps1.clear();
                    }
                }
                const char* mode = "release_page";
                if (!ps1.empty()) {
                    std::wstring args = L"-NoProfile -ExecutionPolicy Bypass -File \"" + ps1 + L"\"";
                    ShellExecuteW(nullptr, L"open", L"powershell.exe", args.c_str(), dirW.c_str(), SW_SHOWNORMAL);
                    mode = "script";
                } else {
                    ShellExecuteW(
                        nullptr,
                        L"open",
                        L"https://github.com/nefarius/ViGEmBus/releases/tag/v1.22.0",
                        nullptr,
                        nullptr,
                        SW_SHOWNORMAL
                    );
                }
                m_gamepadCtrl.reset_missing_state();
                invalidate_setup_diag_cache();
                DESK2XR_LOG_INFO("[setup] Triggered install_vigem from remote action (%s)", mode);
                send_http_json(s, 200, "OK", std::string("{\"ok\":true,\"action\":\"install_vigem\",\"launched\":\"") + mode + "\"}");
                return;
            }
            if (action == "repair_service") {
                wchar_t curExe[MAX_PATH]{};
                DWORD n = GetModuleFileNameW(nullptr, curExe, MAX_PATH);
                std::wstring curW = (n > 0 && n < MAX_PATH) ? std::wstring(curExe, n) : std::wstring();
                if (curW.empty()) {
                    send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"exe_path_unavailable\"}");
                    return;
                }
                size_t sl = curW.find_last_of(L"\\/");
                std::wstring dirW = (sl != std::wstring::npos) ? curW.substr(0, sl) : L".";
                SHELLEXECUTEINFOW sei{};
                sei.cbSize = sizeof(sei);
                sei.lpVerb = L"runas";
                sei.lpFile = curW.c_str();
                sei.lpParameters = L"--install-service";
                sei.lpDirectory = dirW.c_str();
                sei.nShow = SW_SHOWNORMAL;
                if (!ShellExecuteExW(&sei)) {
                    DWORD err = GetLastError();
                    if (err == ERROR_CANCELLED) {
                        send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"uac_cancelled\"}");
                    } else {
                        send_http_json(
                            s,
                            500,
                            "Internal Server Error",
                            "{\"ok\":false,\"error\":\"repair_launch_failed_" + std::to_string(err) + "\"}"
                        );
                    }
                    return;
                }
                invalidate_setup_diag_cache();
                DESK2XR_LOG_INFO("[setup] Triggered repair_service (--install-service)");
                send_http_json(s, 200, "OK", "{\"ok\":true,\"action\":\"repair_service\"}");
                return;
            }
            if (action == "open_release_page") {
                std::wstring urlW = utf8_to_wide_upd(DESK2XR_RELEASES_HTML_URL);
                ShellExecuteW(nullptr, L"open", urlW.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                DESK2XR_LOG_INFO("[setup] Opened release page on host browser");
                send_http_json(s, 200, "OK", "{\"ok\":true,\"action\":\"open_release_page\"}");
                return;
            }
            send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"unknown_action\"}");
            return;
        }

        if (method == "GET" && path == "/api/display/state") {
            send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            return;
        }

        if (method == "POST" && path == "/api/display/mode") {
            bool arOnly = extract_json_bool(body, "ar_only", false);
            int virtCount = extract_json_int(body, "virtual_count", 1);
            int reqW = extract_json_int(body, "width", 0);
            int reqH = extract_json_int(body, "height", 0);
            int reqHz = extract_json_int(body, "hz", 0);
            int reqDpi = extract_json_int(body, "dpi", 0);
            std::string err;
            if (!m_displayMgr.set_ar_only_mode(arOnly, virtCount, err, reqW, reqH, reqHz, reqDpi)) {
                DESK2XR_LOG_WARN("[display] mode ar_only=%d virt=%d failed: %s", arOnly ? 1 : 0, virtCount, err.c_str());
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                DESK2XR_LOG_INFO("[display] mode ar_only=%d virt=%d OK", arOnly ? 1 : 0, virtCount);
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return;
        }

        if (method == "POST" && path == "/api/display/virtual_count") {
            int count = extract_json_int(body, "count", 1);
            int reqW = extract_json_int(body, "width", 0);
            int reqH = extract_json_int(body, "height", 0);
            int reqHz = extract_json_int(body, "hz", 0);
            int reqDpi = extract_json_int(body, "dpi", 0);
            std::string err;
            if (!m_displayMgr.set_virtual_count(count, err, reqW, reqH, reqHz, reqDpi)) {
                DESK2XR_LOG_WARN("[display] virtual_count=%d failed: %s", count, err.c_str());
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                DESK2XR_LOG_INFO("[display] virtual_count=%d OK", count);
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return;
        }

        if (method == "POST" && path == "/api/display/add_virtual") {
            int reqW = extract_json_int(body, "width", 0);
            int reqH = extract_json_int(body, "height", 0);
            int reqHz = extract_json_int(body, "hz", 0);
            int reqDpi = extract_json_int(body, "dpi", 0);
            std::string addedId;
            std::string err;
            if (!m_displayMgr.add_virtual_monitor(addedId, err, reqW, reqH, reqHz, reqDpi)) {
                int code = (err == "max_virtual_monitors_reached" || err == "vdd_targets_unavailable") ? 400 : 500;
                const char* statusText = (code == 400) ? "Bad Request" : "Internal Server Error";
                send_http_json(s, code, statusText, "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                m_thumbMgr.invalidate(addedId);
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return;
        }

        if (method == "POST" && path == "/api/display/remove_virtual") {
            std::string id = extract_json_string(body, "id");
            std::string err;
            if (id.empty()) {
                send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"missing_id\"}");
            } else if (!m_displayMgr.remove_virtual_monitor(id, err)) {
                int code = 500;
                const char* statusText = "Internal Server Error";
                if (err == "monitor_not_found") {
                    code = 404;
                    statusText = "Not Found";
                } else if (err == "not_virtual_monitor" || err == "cannot_remove_last_in_ar_only" || err == "cannot_remove_last_headless_display") {
                    code = 400;
                    statusText = "Bad Request";
                }
                send_http_json(s, code, statusText, "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                m_thumbMgr.invalidate(id);
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return;
        }

        if (method == "POST" && path == "/api/display/resolution") {
            std::string id = extract_json_string(body, "id");
            int w = extract_json_int(body, "width", 1920);
            int h = extract_json_int(body, "height", 1080);
            int hz = extract_json_int(body, "hz", 60);
            int dpi = extract_json_int(body, "dpi", 0);
            std::string err;
            if (!m_displayMgr.set_monitor_resolution(id, w, h, hz, err, dpi)) {
                DESK2XR_LOG_WARN("[display] resolution %s %dx%d@%d failed: %s", id.c_str(), w, h, hz, err.c_str());
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                DESK2XR_LOG_INFO("[display] resolution %s %dx%d@%d dpi=%d OK", id.c_str(), w, h, hz, dpi);
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return;
        }

        if (method == "POST" && path == "/api/display/adapt_aspect") {
            std::string id = extract_json_string(body, "id");
            int ratioMilli = extract_json_int(body, "ratio_milli", 1778);
            int areaKpix = extract_json_int(body, "area_kpix", 2074);
            int appW = 0, appH = 0, appHz = 60;
            bool changed = false;
            std::string err;
            if (!m_displayMgr.adapt_monitor_aspect(
                    id, static_cast<double>(ratioMilli) / 1000.0,
                    static_cast<int64_t>(areaKpix) * 1000LL,
                    appW, appH, appHz, changed, err)) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                std::ostringstream os;
                os << "{\"ok\":true"
                   << ",\"applied_width\":" << appW
                   << ",\"applied_height\":" << appH
                   << ",\"applied_hz\":" << appHz
                   << ",\"changed\":" << (changed ? "true" : "false")
                   << ",\"state\":" << m_displayMgr.get_state_json()
                   << "}";
                send_http_json(s, 200, "OK", os.str());
            }
            return;
        }

        if (method == "POST" && path == "/api/display/dpi") {
            std::string id = extract_json_string(body, "id");
            int dpi = extract_json_int(body, "dpi", 100);
            std::string err;
            if (!m_displayMgr.set_monitor_dpi(id, dpi, err)) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return;
        }

        if (method == "POST" && path == "/api/display/layout") {
            std::vector<MonitorLayoutEntry> entries;
            size_t arrPos = body.find("\"monitors\"");
            if (arrPos != std::string::npos) {
                size_t lb = body.find('[', arrPos);
                size_t rb = (lb != std::string::npos) ? body.find(']', lb) : std::string::npos;
                if (lb != std::string::npos && rb != std::string::npos && rb > lb) {
                    size_t p = lb + 1;
                    while (p < rb) {
                        size_t ob = body.find('{', p);
                        if (ob == std::string::npos || ob >= rb) break;
                        size_t cb = body.find('}', ob);
                        if (cb == std::string::npos || cb > rb) break;
                        std::string obj = body.substr(ob, cb - ob + 1);
                        MonitorLayoutEntry e;
                        e.id = extract_json_string(obj, "id");
                        e.x = extract_json_int(obj, "x", 0);
                        e.y = extract_json_int(obj, "y", 0);
                        if (!e.id.empty()) {
                            entries.push_back(std::move(e));
                        }
                        p = cb + 1;
                    }
                }
            }
            if (entries.empty()) {
                send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"empty_layout\"}");
                return;
            }
            std::string err;
            if (!m_displayMgr.set_monitor_layout(entries, err)) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return;
        }

        if (method == "POST" && path == "/api/display/blackout") {
            bool enabled = extract_json_bool(body, "enabled", true);
            std::string err;
            if (!ScreenToolsManager::instance().set_blackout(enabled, err)) {
                int code = (err == "os_build_below_19041" || err == "no_physical_monitors") ? 400 : 500;
                const char* statusText = (code == 400) ? "Bad Request" : "Internal Server Error";
                send_http_json(s, code, statusText, "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return;
        }

        if (method == "POST" && path == "/api/display/fit_window") {
            std::string id = extract_json_string(body, "id");
            auto fit = m_displayMgr.fit_overflowing_windows(id);
            if (!fit.ok) {
                int status = (fit.error == "monitor_not_found") ? 404 : 500;
                const char* statusText = (status == 404) ? "Not Found" : "Internal Server Error";
                send_http_json(s, status, statusText, "{\"ok\":false,\"error\":\"" + json_escape(fit.error) + "\"}");
            } else {
                std::ostringstream oss;
                oss << "{\"ok\":true,\"fitted_count\":" << fit.fitted_count << ",\"titles\":[";
                for (size_t i = 0; i < fit.titles.size(); ++i) {
                    if (i > 0) oss << ",";
                    oss << "\"" << json_escape(fit.titles[i]) << "\"";
                }
                oss << "]}";
                send_http_json(s, 200, "OK", oss.str());
            }
            return;
        }

        if (method == "POST" && path == "/api/display/visual_tuning") {
            if (body.find("\"ost_enhance\"") != std::string::npos) {
                m_ostEnhanceEnabled.store(extract_json_bool(body, "ost_enhance", false), std::memory_order_relaxed);
            }
            if (body.find("\"text_sharpen\"") != std::string::npos) {
                m_textSharpenEnabled.store(extract_json_bool(body, "text_sharpen", true), std::memory_order_relaxed);
            }
            if (body.find("\"grayscale_aa\"") != std::string::npos) {
                m_grayscaleAaRequested.store(extract_json_bool(body, "grayscale_aa", false), std::memory_order_relaxed);
            }
            refresh_grayscale_aa_state();
            m_visualTuningEpoch.fetch_add(1, std::memory_order_release);
            std::ostringstream oss;
            oss << "{\"ok\":true,"
                << "\"ost_enhance\":" << (m_ostEnhanceEnabled.load(std::memory_order_relaxed) ? "true" : "false") << ","
                << "\"text_sharpen\":" << (m_textSharpenEnabled.load(std::memory_order_relaxed) ? "true" : "false") << ","
                << "\"grayscale_aa\":" << (m_grayscaleAaRequested.load(std::memory_order_relaxed) ? "true" : "false") << ","
                << "\"grayscale_aa_active\":" << (m_clearTypeGuard.is_active() ? "true" : "false") << "}";
            send_http_json(s, 200, "OK", oss.str());
            return;
        }

        if (method == "POST" && path == "/api/session/disconnect") {
            clear_all_video_stream_focus();
            m_gamepadCtrl.unplug_all();
            m_grayscaleAaRequested.store(false, std::memory_order_relaxed);
            m_clearTypeGuard.restore();
            PcKeyboardBridgeSession::request_stop_from_host();
            std::string err;
            m_displayMgr.disconnect_to_normal_physical(err);
            send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            return;
        }

        if (method == "GET" && path == "/api/host/logs") {
            int maxLines = std::atoi(get_query_param(target, "lines").c_str());
            if (maxLines <= 0) maxLines = 200;
            maxLines = std::clamp(maxLines, 10, 1000);

            std::string pdDir = get_programdata_desk2xr_dir();
            std::wstring pdDirW = utf8_to_wide_log(pdDir);
            std::string hostTail = read_log_file_tail_utf8(HostLogger::instance().log_path_w(), static_cast<size_t>(maxLines));
            std::string sysTail = pdDirW.empty() ? std::string()
                : read_log_file_tail_utf8(pdDirW + L"\\logs\\desk2xr-sysbridge.log", static_cast<size_t>(maxLines));
            std::string svcTail = pdDirW.empty() ? std::string()
                : read_log_file_tail_utf8(pdDirW + L"\\logs\\desk2xr-service.log", static_cast<size_t>(maxLines));

            std::ostringstream oss;
            oss << "=== desk2xr-host.log ===\n" << (hostTail.empty() ? "(empty)\n" : hostTail)
                << "\n=== desk2xr-sysbridge.log ===\n" << (sysTail.empty() ? "(empty)\n" : sysTail)
                << "\n=== desk2xr-service.log ===\n" << (svcTail.empty() ? "(empty)\n" : svcTail);
            std::string combined = oss.str();

            std::vector<std::string> secrets;
            {
                std::lock_guard<std::mutex> lock(m_cfgMutex);
                if (m_cfg.pairing_pin.size() >= 4) secrets.push_back(m_cfg.pairing_pin);
                if (m_oneTimeKey.size() >= 4) secrets.push_back(m_oneTimeKey);
                for (const auto& tok : m_cfg.paired_tokens) {
                    if (tok.size() >= 4) secrets.push_back(tok);
                }
            }
            for (const auto& sec : secrets) {
                size_t p = 0;
                while ((p = combined.find(sec, p)) != std::string::npos) {
                    combined.replace(p, sec.size(), "[REDACTED]");
                    p += 10;
                }
            }
            send_http_binary(s, "text/plain; charset=utf-8", combined.data(), combined.size());
            return;
        }

        if (method == "GET" && path == "/api/sources") {
            auto mons = enumerate_monitors_cached(m_displayMgr.topology_epoch(), 300);
            auto wins = enumerate_windows();
            send_http_json(s, 200, "OK", sources_to_json(mons, wins));
            return;
        }

        if (method == "GET" && path == "/api/thumbnail") {
            std::string id = get_query_param(target, "id");
            int reqW = std::atoi(get_query_param(target, "w").c_str());
            if (reqW <= 0) reqW = 256;
            auto mons = enumerate_monitors_cached(m_displayMgr.topology_epoch(), 1000);
            const MonitorSource* found = nullptr;
            for (const auto& m : mons) {
                if (m.id == id || m.device_name == id) {
                    found = &m;
                    break;
                }
            }
            if (!found) {
                send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"monitor_not_found\"}");
                return;
            }
            std::vector<uint8_t> jpeg;
            if (!m_thumbMgr.get_thumbnail_jpeg(*found, 60, jpeg)) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"thumbnail_capture_failed\"}");
                return;
            }
            send_http_binary(s, "image/jpeg", jpeg.data(), jpeg.size());
            return;
        }

        if (method == "GET" && path == "/api/clipboard/files") {
            bool noFiles = false;
            if (!stream_clipboard_files_d2xf(s, noFiles)) {
                if (noFiles) {
                    static const char kNoContent[] = "HTTP/1.1 204 No Content\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n";
                    send_all(s, kNoContent, sizeof(kNoContent) - 1);
                } else {
                    send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"clipboard_files_failed\"}");
                }
            }
            return;
        }

        if (method == "GET" && path == "/api/clipboard") {
            if (get_query_param(target, "accept") == "any") {
                std::string mime;
                std::vector<uint8_t> bytes;
                std::string hash;
                bool isFiles = false;
                if (!ClipboardWatcher::instance().fetch_current_payload(mime, bytes, hash, &isFiles)) {
                    if (isFiles) {
                        static const char kNoContent[] = "HTTP/1.1 204 No Content\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n";
                        send_all(s, kNoContent, sizeof(kNoContent) - 1);
                    } else {
                        send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"clipboard_open_failed\"}");
                    }
                } else {
                    std::string extraHdr = hash.empty() ? "" : ("X-Desk2XR-Clip-Hash: " + hash + "\r\n");
                    send_http_binary(s, mime.empty() ? "text/plain; charset=utf-8" : mime.c_str(),
                                     bytes.data(), bytes.size(), extraHdr);
                }
                return;
            }
            std::string txt;
            if (!get_clipboard_utf8(txt)) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"clipboard_open_failed\"}");
            } else {
                send_http_binary(s, "text/plain; charset=utf-8", txt.data(), txt.size());
            }
            return;
        }

        if (method == "POST" && path == "/api/clipboard") {
            bool doPaste = (get_query_param(target, "paste") == "1");
            bool preserve = (get_query_param(target, "preserve") == "1");
            std::string ctLower;
            {
                std::string hdrLower = headerBlock;
                std::transform(hdrLower.begin(), hdrLower.end(), hdrLower.begin(), [](unsigned char c) {
                    return static_cast<char>(std::tolower(c));
                });
                size_t ctPos = hdrLower.find("content-type:");
                if (ctPos != std::string::npos) {
                    size_t ctEol = hdrLower.find("\r\n", ctPos);
                    ctLower = hdrLower.substr(ctPos + 13, ctEol - (ctPos + 13));
                }
            }
            bool ok = false;
            if (ctLower.find("image/png") != std::string::npos) {
                ok = set_clipboard_png(body.data(), body.size(), doPaste);
            } else {
                ok = set_clipboard_utf8(body, doPaste, preserve);
            }
            if (!ok) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"clipboard_set_failed\"}");
            } else {
                send_http_json(s, 200, "OK", "{\"ok\":true}");
            }
            return;
        }

        if (method == "GET" && path == "/stream") {
            std::string encHdr = extract_header_value(headerBlock, "x-desk2xr-input-enc");
            std::transform(encHdr.begin(), encHdr.end(), encHdr.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            bool reqAesGcm = (encHdr.find("aes256gcm") != std::string::npos);
            std::string protoHdr = extract_header_value(headerBlock, "x-desk2xr-proto");
            bool reqProtoV2 = (!protoHdr.empty() && std::atoi(protoHdr.c_str()) >= 2);
            handle_stream_session(s, target, clientIp, authToken, reqAesGcm, reqProtoV2);
            return;
        }

        if (method == "GET" && path == "/audio") {
            handle_audio_session(s, target, clientIp);
            return;
        }

        if (method == "GET" && path == "/kb_bridge") {
            int adbPort = std::atoi(get_query_param(target, "adb_port").c_str());
            handle_kb_bridge_session(s, clientIp, adbPort);
            return;
        }

        if (method == "POST" && path == "/api/adb/pair") {
            int pairPort = extract_json_int(body, "pair_port", 0);
            int connectPort = extract_json_int(body, "connect_port", 0);
            std::string code = extract_json_string(body, "code");
            bool connected = false;
            std::string detail;
            bool ok = UhidAdbBridge::pair_wireless_adb(
                m_usbBridge.status().adb_path,
                clientIp,
                pairPort,
                code,
                connectPort,
                connected,
                detail
            );
            if (ok) {
                m_usbBridge.trigger_now();
                DESK2XR_LOG_INFO("[adb] Paired wireless debugging with %s:%d (connected=%d)",
                                 clientIp.c_str(), pairPort, connected ? 1 : 0);
                std::ostringstream oss;
                oss << "{\"ok\":true,\"connected\":" << (connected ? "true" : "false")
                    << ",\"detail\":\"" << json_escape(detail) << "\"}";
                send_http_json(s, 200, "OK", oss.str());
            } else {
                DESK2XR_LOG_WARN("[adb] Wireless debugging pair failed for %s:%d -> %s",
                                 clientIp.c_str(), pairPort, detail.c_str());
                std::ostringstream oss;
                oss << "{\"ok\":false,\"error\":\"pair_failed\",\"detail\":\"" << json_escape(detail) << "\"}";
                send_http_json(s, 400, "Bad Request", oss.str());
            }
            return;
        }

        send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"not_found\"}");
        } catch (...) {
        }
    }

    void handle_stream_session(SOCKET s, const std::string& target, const std::string& clientIp,
                               const std::string& authToken = "", bool reqAesGcm = false, bool reqProtoV2 = false) {
        std::string type = get_query_param(target, "type");
        std::string id = get_query_param(target, "id");
        std::string codecReq = get_query_param(target, "codec");
        VideoCodecPref codecPref = codec_pref_from_string(codecReq);
        if (get_query_param(target, "av1") == "1") {
            codecPref = VideoCodecPref::AV1_8;
        }
        std::string ostQ = get_query_param(target, "ost");
        if (!ostQ.empty()) {
            m_ostEnhanceEnabled.store(ostQ != "0" && ostQ != "false", std::memory_order_relaxed);
        }
        std::string sharpQ = get_query_param(target, "sharp");
        if (!sharpQ.empty()) {
            m_textSharpenEnabled.store(sharpQ != "0" && sharpQ != "false", std::memory_order_relaxed);
        }
        std::string grayQ = get_query_param(target, "grayscale_aa");
        if (!grayQ.empty()) {
            m_grayscaleAaRequested.store(grayQ == "1" || grayQ == "true", std::memory_order_relaxed);
        }
        VisualTuningParams appliedVp = current_visual_tuning();
        int fpsReq = std::atoi(get_query_param(target, "fps").c_str());
        int brReq = std::atoi(get_query_param(target, "bitrate").c_str());
        int maxEdgeReq = std::atoi(get_query_param(target, "max_edge").c_str());
        uint32_t fps = (fpsReq == 72) ? 72u : 60u;
        uint32_t bitrate = (brReq >= 2000000 && brReq <= 250000000) ? static_cast<uint32_t>(brReq) : 50000000u;
        uint32_t maxEdge = (maxEdgeReq >= 512 && maxEdgeReq <= 8192) ? static_cast<uint32_t>(maxEdgeReq) : 0u;

        bool isWindow = (type == "window");
        HMONITOR targetHmon = nullptr;
        HWND targetHwnd = nullptr;
        RECT targetRect{};
        std::string targetDeviceName;
        std::string targetLogicalId;

        if (!isWindow) {
            auto mons = enumerate_monitors();
            for (const auto& m : mons) {
                if (m.id == id || m.device_name == id) {
                    targetHmon = m.hmon;
                    targetRect = m.rect;
                    targetDeviceName = m.device_name;
                    targetLogicalId = m.id;
                    break;
                }
            }
            if (!targetHmon && !id.empty() && std::isdigit(static_cast<unsigned char>(id[0]))) {
                size_t idx = static_cast<size_t>(std::atoi(id.c_str()));
                if (idx < mons.size()) {
                    targetHmon = mons[idx].hmon;
                    targetRect = mons[idx].rect;
                    targetDeviceName = mons[idx].device_name;
                    targetLogicalId = mons[idx].id;
                }
            }
            if (!targetHmon) {
                send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"monitor_not_found\"}");
                return;
            }
        } else {
            auto wins = enumerate_windows();
            for (const auto& w : wins) {
                if (w.id == id) {
                    targetHwnd = w.hwnd;
                    targetRect = w.rect;
                    break;
                }
            }
            if (!targetHwnd) {
                send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"window_not_found\"}");
                return;
            }
        }

        D3DContext d3d;
        if (!create_d3d_context(d3d, isWindow ? nullptr : targetHmon)) {
            send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"d3d_init_failed\"}");
            return;
        }

        bool secureCapReady = !isWindow &&
            SysBridgeClient::instance().is_secure_desktop_control_allowed() &&
            SysBridgeClient::instance().is_secure_desktop_active();

        WgcCapture cap;
        bool started = isWindow ? cap.start_window(d3d, targetHwnd) : cap.start_monitor(d3d, targetHmon);
        bool gotWgcFrame = started && cap.wait_first_frame(secureCapReady ? 700 : 3000);
        bool wgcNeedsInitialBind = false;

        bool isWiredUsb = is_client_wired_usb(clientIp);
        SocketTcpSnapshot initTcp = query_socket_tcp_info(s);
        uint32_t multiMonDefaultBr = (!isWiredUsb && enumerate_monitors_cached(m_displayMgr.topology_epoch(), 1000).size() >= 2 && bitrate == 50000000u)
            ? 30000000u : bitrate;
        uint8_t initTier = isWiredUsb ? StreamAbrController::TIER_USB : StreamAbrController::TIER_LAN;
        uint32_t effectiveBitrate = multiMonDefaultBr;
        if (!isWiredUsb && initTcp.valid && initTcp.rttUs >= 45000u) {
            initTier = StreamAbrController::TIER_WAN_RELAY;
            effectiveBitrate = std::min(multiMonDefaultBr, 6000000u);
        } else if (!isWiredUsb && initTcp.valid && initTcp.rttUs >= 12000u) {
            initTier = StreamAbrController::TIER_TAILSCALE_DIRECT;
            effectiveBitrate = std::min(multiMonDefaultBr, 30000000u);
        }
        auto abr = std::make_shared<StreamAbrController>(isWiredUsb, effectiveBitrate, bitrate, initTier);
        VideoEncoder enc;
        winrt::com_ptr<ID3D11Texture2D> frameCopy;
        uint32_t curW = 0, curH = 0;
        uint64_t initSeq = 0;
        if (gotWgcFrame && cap.copy_latest_frame(d3d.device.get(), d3d.context.get(), frameCopy, curW, curH, initSeq)) {
            // WGC frame ready
        } else if (secureCapReady) {
            curW = static_cast<uint32_t>(std::max<LONG>(64, targetRect.right - targetRect.left));
            curH = static_cast<uint32_t>(std::max<LONG>(64, targetRect.bottom - targetRect.top));
            D3D11_TEXTURE2D_DESC td{};
            td.Width = curW;
            td.Height = curH;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(d3d.device->CreateTexture2D(&td, nullptr, frameCopy.put()))) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"d3d_init_failed\"}");
                return;
            }
            wgcNeedsInitialBind = true;
        } else {
            send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"capture_start_failed\"}");
            return;
        }
        if (!enc.init(d3d.device.get(), d3d.context.get(), curW, curH, fps, effectiveBitrate,
                      codecPref, appliedVp, d3d.hasAdapterLuid ? &d3d.adapterLuid : nullptr, maxEdge)) {
            send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"encoder_init_failed\"}");
            return;
        }
        enc.force_keyframe();
        DESK2XR_LOG_INFO("[stream] START %s:%s (%s) transport=%s codec=%s hw=%d encoder=%s %ux%u @ %u bps (max_edge=%u ost=%d sharp=%d)",
                         type.c_str(), id.c_str(), clientIp.c_str(),
                         isWiredUsb ? "USB" : "LAN",
                         enc.is_av1() ? "AV1" : (enc.is_10bit() ? "HEVC10" : (enc.is_hevc() ? "HEVC" : "H264")),
                         enc.is_hardware() ? 1 : 0,
                         enc.encoder_name().c_str(),
                         enc.enc_width(), enc.enc_height(), effectiveBitrate, maxEdge,
                         appliedVp.ostEnhance ? 1 : 0, appliedVp.textSharpen ? 1 : 0);

        int sndBuf = isWiredUsb ? 524288 : 131072;
        setsockopt(s, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&sndBuf), sizeof(sndBuf));

        uint64_t udpKey = 0;
        try {
            udpKey = std::stoull(random_hex(8), nullptr, 16);
        } catch (...) {}
        if (udpKey == 0) udpKey = 1;

        bool encEnabled = false;
        bool useProtoV2 = false;
        std::string encNonceHex;
        std::array<uint8_t, 32> aesKey{};
        InputAesGcmCipher tcpCipher;
        V2SessionCiphers tcpV2;
        V2SessionCiphers tcpH2C;
        if (reqAesGcm && !authToken.empty() && generate_random_nonce_hex(encNonceHex) &&
            derive_input_aes256_key(authToken, encNonceHex, aesKey) && tcpCipher.init(aesKey)) {
            encEnabled = true;
            if (reqProtoV2 && tcpV2.init(authToken, encNonceHex, D2X_DIR_C2H)) {
                useProtoV2 = true;
                tcpH2C.init(authToken, encNonceHex, D2X_DIR_H2C);
            }
        }

        std::ostringstream okHdrOss;
        okHdrOss << "HTTP/1.1 200 OK\r\n"
                 << "Content-Type: application/x-desk2xr-h264\r\n"
                 << "Cache-Control: no-cache\r\n"
                 << "X-Desk2XR-Udp-Input: " << m_udpPort << ","
                 << std::hex << std::setw(16) << std::setfill('0') << udpKey << std::dec << "\r\n";
        if (encEnabled) {
            okHdrOss << "X-Desk2XR-Input-Nonce: " << encNonceHex << "\r\n";
        }
        if (useProtoV2) {
            okHdrOss << "X-Desk2XR-Proto: 2\r\n";
        }
        okHdrOss << "\r\n";
        std::string okHdrStr = okHdrOss.str();
        if (!send_all(s, okHdrStr.data(), okHdrStr.size())) return;

        std::atomic<bool> sessionAlive{ true };
        std::atomic<bool> forceIdrFlag{ false };
        auto now_steady_ms = []() -> int64_t {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()
            ).count();
        };
        auto udpTarget = std::make_shared<UdpStreamTarget>();
        udpTarget->key = udpKey;
        udpTarget->abr = abr;
        udpTarget->isWindowStream.store(isWindow, std::memory_order_relaxed);
        udpTarget->lastInputMs.store(now_steady_ms());
        if (encEnabled) {
            std::lock_guard<std::mutex> clk(udpTarget->udpCryptoMtx);
            if (udpTarget->udpCipher.init(aesKey)) {
                udpTarget->encEnabled = true;
            }
            if (useProtoV2) {
                udpTarget->udpV2.init(authToken, encNonceHex, D2X_DIR_C2H);
            }
        }
        std::fill(aesKey.begin(), aesKey.end(), 0);
        {
            std::lock_guard<std::mutex> ulk(udpTarget->rectMtx);
            udpTarget->liveRect = targetRect;
        }
        std::mutex rectMutex;
        auto getLiveRect = [&]() -> RECT {
            std::lock_guard<std::mutex> lk(rectMutex);
            return targetRect;
        };
        auto setLiveRect = [&](const RECT& r) {
            {
                std::lock_guard<std::mutex> lk(rectMutex);
                targetRect = r;
            }
            std::lock_guard<std::mutex> ulk(udpTarget->rectMtx);
            udpTarget->liveRect = r;
        };

        std::string streamKey = clientIp + "|" + type + "|" + id;
        std::atomic<bool> clientWindowFocused{ false };
        std::atomic<int64_t> lastStreamInputMs{ now_steady_ms() };
        std::atomic<int64_t> unfocusedSinceMs{ 0 };
        HeldKeysTracker heldKeys;
        const uint64_t streamSessionId = m_nextStreamSessionId.fetch_add(1);
        udpTarget->streamSessionId = streamSessionId;
        std::atomic<HMONITOR> liveHmon{ targetHmon };
        std::atomic<bool> streamShowingSecure{ false };
        std::mutex secureGeomMtx;
        RECT secureViewport{ 0, 0, 0, 0 };
        RECT secureCapRect{ 0, 0, 0, 0 };
        std::atomic<uint32_t> secureStreamW{ curW };
        std::atomic<uint32_t> secureStreamH{ curH };

        auto resolveRealtimeTargetRect = [&](bool allowEnumFallback) -> RECT {
            if (isWindow) {
                RECT wr = getLiveRect();
                if (IsWindow(targetHwnd)) {
                    if (FAILED(DwmGetWindowAttribute(targetHwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &wr, sizeof(wr)))) {
                        GetWindowRect(targetHwnd, &wr);
                    }
                    setLiveRect(wr);
                }
                return wr;
            }
            HMONITOR hm = liveHmon.load();
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (hm && GetMonitorInfoW(hm, &mi)) {
                setLiveRect(mi.rcMonitor);
                return mi.rcMonitor;
            }
            if (allowEnumFallback && (!targetLogicalId.empty() || !targetDeviceName.empty())) {
                auto mons = enumerate_monitors();
                for (const auto& m : mons) {
                    bool match = !targetLogicalId.empty()
                        ? (m.id == targetLogicalId)
                        : (!targetDeviceName.empty() && m.device_name == targetDeviceName);
                    if (match) {
                        liveHmon.store(m.hmon);
                        setLiveRect(m.rect);
                        return m.rect;
                    }
                }
            }
            return getLiveRect();
        };

        struct StreamSessionGuard {
            std::mutex& mtx;
            std::vector<ActiveStream>& list;
            std::atomic<bool>& anyFocusedFlag;
            std::atomic<bool>& alive;
            SOCKET sock;
            HeldKeysTracker& keys;
            TouchInjector& touch;
            uint64_t touchSessionId;
            DeckModifierController& deckCtrl;
            GamepadController& gamepadCtrl;
            ClearTypeGrayscaleGuard& clearTypeGuard;
            std::shared_ptr<UdpStreamTarget> udpTarget;
            std::thread readerThread;
            bool registered = false;
            ~StreamSessionGuard() {
                alive.store(false);
                if (udpTarget) udpTarget->alive.store(false);
                bool anyVideoLeft = false;
                if (registered) {
                    {
                        std::lock_guard<std::mutex> lock(mtx);
                        list.erase(
                            std::remove_if(list.begin(), list.end(),
                                           [&](const ActiveStream& a) { return a.alive == &alive; }),
                            list.end()
                        );
                        bool any = false;
                        for (const auto& a : list) {
                            if (a.isVideo && a.alive && a.alive->load()) {
                                anyVideoLeft = true;
                                if (a.isFocused && a.isFocused->load()) {
                                    any = true;
                                }
                            }
                        }
                        anyFocusedFlag.store(any, std::memory_order_relaxed);
                    }
                    PcKeyboardBridgeSession::notify_stream_focus_changed();
                }
                shutdown(sock, SD_BOTH);
                if (readerThread.joinable()) {
                    readerThread.join();
                }
                if (!anyVideoLeft) {
                    deckCtrl.release_all();
                    gamepadCtrl.unplug_all();
                    clearTypeGuard.restore();
                }
                keys.release_all();
                touch.cancel_session(touchSessionId);
            }
        } sessionGuard{ m_sessionsMutex, m_activeStreams, m_anyVideoStreamFocused, sessionAlive, s, heldKeys, m_touchInjector, streamSessionId, m_deckCtrl, m_gamepadCtrl, m_clearTypeGuard, udpTarget };
        {
            std::lock_guard<std::mutex> lock(m_sessionsMutex);
            for (auto& existing : m_activeStreams) {
                if (existing.key == streamKey) {
                    existing.alive->store(false);
                    shutdown(existing.sock, SD_BOTH);
                }
            }
            m_activeStreams.push_back({ streamKey, &sessionAlive, s, true, &clientWindowFocused, udpTarget });
            refresh_any_video_stream_focused_locked();
            sessionGuard.registered = true;
        }
        refresh_grayscale_aa_state();

        ScopedThreadQoS streamQos(THREAD_PRIORITY_ABOVE_NORMAL);
        sessionGuard.readerThread = std::thread([&]() {
            ScopedThreadQoS inputReaderQos(THREAD_PRIORITY_HIGHEST);
            KdiPacket pkt{};
            while (sessionAlive.load()) {
                if (encEnabled) {
                    uint32_t magic = 0;
                    if (!recv_exact(s, &magic, sizeof(magic))) {
                        sessionAlive.store(false);
                        break;
                    }
                    if (magic == KDE2_MAGIC && useProtoV2) {
                        Kde2Header k2h{};
                        k2h.magic = magic;
                        if (!recv_exact(s, reinterpret_cast<uint8_t*>(&k2h) + sizeof(magic), sizeof(Kde2Header) - sizeof(magic))) {
                            sessionAlive.store(false);
                            break;
                        }
                        if (k2h.ver != D2X_PROTO_VER_2 || k2h.payload_len > D2X_V2_MAX_PAYLOAD) {
                            sessionAlive.store(false);
                            break;
                        }
                        std::vector<uint8_t> ctAndTag(static_cast<size_t>(k2h.payload_len) + 16u);
                        if (!recv_exact(s, ctAndTag.data(), ctAndTag.size())) {
                            sessionAlive.store(false);
                            break;
                        }
                        if (auto* ch = tcpV2.channel(k2h.chan)) {
                            std::vector<uint8_t> plain;
                            if (ch->decrypt_kde2(k2h, ctAndTag.data(), ctAndTag.data() + k2h.payload_len, plain)) {
                                if (k2h.chan == D2X_CHAN_FEEDBACK &&
                                    k2h.type == D2X_TYPE_FEEDBACK_METRICS &&
                                    plain.size() == sizeof(D2xFeedbackPayload)) {
                                    D2xFeedbackPayload fb{};
                                    std::memcpy(&fb, plain.data(), sizeof(fb));
                                    abr->on_client_feedback(fb);
                                } else if (k2h.chan == D2X_CHAN_DECK &&
                                           plain.size() == sizeof(D2xDeckPayload)) {
                                    D2xDeckPayload dk{};
                                    std::memcpy(&dk, plain.data(), sizeof(dk));
                                    auto nowTp = std::chrono::steady_clock::now();
                                    if (k2h.type == D2X_TYPE_DECK_ACTION) {
                                        m_deckCtrl.execute_action(dk.action_id, dk.latched_mods, dk.locked_mods, nowTp);
                                    } else {
                                        m_deckCtrl.apply_state(dk.latched_mods, dk.locked_mods, nowTp);
                                    }
                                } else if (k2h.chan == D2X_CHAN_GAMEPAD &&
                                           k2h.type == D2X_TYPE_GAMEPAD_STATE &&
                                           plain.size() == sizeof(D2xGamepadPayload)) {
                                    D2xGamepadPayload gp{};
                                    std::memcpy(&gp, plain.data(), sizeof(gp));
                                    m_lastGamepadStreamId.store(streamSessionId, std::memory_order_relaxed);
                                    m_gamepadCtrl.apply_snapshot(gp, std::chrono::steady_clock::now());
                                }
                            }
                        }
                        continue;
                    }
                    if (magic != KDE1_MAGIC) {
                        sessionAlive.store(false);
                        break;
                    }
                    KdePacket encPkt{};
                    encPkt.magic = magic;
                    if (!recv_exact(s, reinterpret_cast<uint8_t*>(&encPkt) + sizeof(magic), sizeof(KdePacket) - sizeof(magic))) {
                        sessionAlive.store(false);
                        break;
                    }
                    uint8_t plain12[12]{};
                    if (!tcpCipher.decrypt_kde(encPkt, plain12)) {
                        continue;
                    }
                    pkt.magic = KDI1_MAGIC;
                    std::memcpy(&pkt.cmd, plain12, 12);
                } else {
                    if (!recv_exact(s, &pkt, sizeof(pkt))) {
                        sessionAlive.store(false);
                        break;
                    }
                    if (pkt.magic != KDI1_MAGIC) continue;
                }
                if (pkt.cmd == KDI_CMD_REQUEST_IDR) {
                    forceIdrFlag.store(true);
                } else if (pkt.cmd == KDI_CMD_WINDOW_FOCUS) {
                    bool focusedNow = (pkt.button_or_delta != 0);
                    if (focusedNow) {
                        unfocusedSinceMs.store(0, std::memory_order_relaxed);
                    } else {
                        unfocusedSinceMs.store(now_steady_ms(), std::memory_order_relaxed);
                        m_touchInjector.cancel_session(streamSessionId);
                    }
                    bool prevFocused = false;
                    {
                        std::lock_guard<std::mutex> lock(m_sessionsMutex);
                        prevFocused = clientWindowFocused.exchange(focusedNow);
                        if (focusedNow) {
                            lastStreamInputMs.store(now_steady_ms());
                            std::string prefix = clientIp + "|";
                            for (auto& other : m_activeStreams) {
                                if (other.isVideo && other.isFocused && other.alive != &sessionAlive &&
                                    other.key.rfind(prefix, 0) == 0) {
                                    other.isFocused->store(false);
                                }
                            }
                        }
                        refresh_any_video_stream_focused_locked();
                    }
                    if (prevFocused != focusedNow) {
                        PcKeyboardBridgeSession::notify_stream_focus_changed();
                    }
                } else if (pkt.cmd >= KDI_CMD_MOUSE_MOVE) {
                    lastStreamInputMs.store(now_steady_ms());
                    if (pkt.cmd <= KDI_CMD_MOUSE_WHEEL || pkt.cmd == KDI_CMD_MOUSE_HWHEEL) {
                        bool allowEnumFallback = (pkt.cmd == KDI_CMD_MOUSE_DOWN || pkt.cmd == KDI_CMD_MOUSE_WHEEL || pkt.cmd == KDI_CMD_MOUSE_HWHEEL);
                        float inNx = pkt.norm_x;
                        float inNy = pkt.norm_y;
                        RECT liveRect = resolveRealtimeTargetRect(allowEnumFallback);
                        if (streamShowingSecure.load()) {
                            std::lock_guard<std::mutex> lk(secureGeomMtx);
                            map_norm_through_letterbox_to_rect(
                                pkt.norm_x, pkt.norm_y,
                                static_cast<int>(secureStreamW.load()), static_cast<int>(secureStreamH.load()),
                                secureViewport, secureCapRect, inNx, inNy
                            );
                            liveRect = secureCapRect;
                        } else if (isWindow && IsWindow(targetHwnd) && pkt.cmd == KDI_CMD_MOUSE_DOWN) {
                            if (IsIconic(targetHwnd)) ShowWindow(targetHwnd, SW_RESTORE);
                            if (GetForegroundWindow() != targetHwnd) {
                                if (!SetForegroundWindow(targetHwnd) && is_hwnd_elevated(targetHwnd)) {
                                    SysBridgeClient::instance().focus_window(targetHwnd);
                                }
                            }
                        }
                        bool allowOut = !isWindow && !streamShowingSecure.load(std::memory_order_relaxed) &&
                                        (pkt.cmd == KDI_CMD_MOUSE_MOVE || pkt.cmd == KDI_CMD_MOUSE_UP);
                        TouchCursorVisibility::instance().on_explicit_mouse_input();
                        inject_mouse_for_rect(pkt.cmd, pkt.button_or_delta, inNx, inNy, liveRect, allowOut);
                        if (pkt.cmd == KDI_CMD_MOUSE_UP) {
                            m_deckCtrl.on_user_input_completed();
                        }
                    } else if (pkt.cmd >= KDI_CMD_TOUCH_DOWN && pkt.cmd <= KDI_CMD_TOUCH_CANCEL) {
                        if (streamShowingSecure.load()) {
                            int slotIdx = static_cast<int>(pkt.button_or_delta & 0xFF);
                            if (slotIdx == 0 && SysBridgeClient::instance().is_secure_desktop_control_allowed()) {
                                float inNx = pkt.norm_x;
                                float inNy = pkt.norm_y;
                                RECT capRectCopy{};
                                {
                                    std::lock_guard<std::mutex> lk(secureGeomMtx);
                                    map_norm_through_letterbox_to_rect(
                                        pkt.norm_x, pkt.norm_y,
                                        static_cast<int>(secureStreamW.load()), static_cast<int>(secureStreamH.load()),
                                        secureViewport, secureCapRect, inNx, inNy
                                    );
                                    capRectCopy = secureCapRect;
                                }
                                uint16_t mouseCmd = KDI_CMD_MOUSE_MOVE;
                                int16_t btn = 0;
                                if (pkt.cmd == KDI_CMD_TOUCH_DOWN) { mouseCmd = KDI_CMD_MOUSE_DOWN; btn = 1; }
                                else if (pkt.cmd == KDI_CMD_TOUCH_UP || pkt.cmd == KDI_CMD_TOUCH_CANCEL) { mouseCmd = KDI_CMD_MOUSE_UP; btn = 1; }
                                TouchCursorVisibility::instance().on_explicit_mouse_input();
                                inject_mouse_for_rect(mouseCmd, btn, inNx, inNy, capRectCopy, false);
                                if (pkt.cmd == KDI_CMD_TOUCH_UP || pkt.cmd == KDI_CMD_TOUCH_CANCEL) {
                                    m_deckCtrl.on_user_input_completed();
                                }
                            }
                            continue;
                        }
                        bool allowEnumFallback = (pkt.cmd == KDI_CMD_TOUCH_DOWN);
                        float inNx = pkt.norm_x;
                        float inNy = pkt.norm_y;
                        RECT liveRect = resolveRealtimeTargetRect(allowEnumFallback);
                        if (streamShowingSecure.load()) {
                            std::lock_guard<std::mutex> lk(secureGeomMtx);
                            map_norm_through_letterbox_to_rect(
                                pkt.norm_x, pkt.norm_y,
                                static_cast<int>(secureStreamW.load()), static_cast<int>(secureStreamH.load()),
                                secureViewport, secureCapRect, inNx, inNy
                            );
                            liveRect = secureCapRect;
                        } else if (isWindow && IsWindow(targetHwnd) && pkt.cmd == KDI_CMD_TOUCH_DOWN) {
                            if (IsIconic(targetHwnd)) ShowWindow(targetHwnd, SW_RESTORE);
                            if (GetForegroundWindow() != targetHwnd) {
                                if (!SetForegroundWindow(targetHwnd) && is_hwnd_elevated(targetHwnd)) {
                                    SysBridgeClient::instance().focus_window(targetHwnd);
                                }
                            }
                        }
                        m_touchInjector.handle_packet(streamSessionId, pkt.cmd, pkt.button_or_delta,
                                                      inNx, inNy, liveRect, m_displayMgr.topology_epoch());
                        if (pkt.cmd == KDI_CMD_TOUCH_UP || pkt.cmd == KDI_CMD_TOUCH_CANCEL) {
                            m_deckCtrl.on_user_input_completed();
                        }
                    } else if (pkt.cmd == KDI_CMD_KEY_EVENT) {
                        uint16_t raw = static_cast<uint16_t>(pkt.button_or_delta);
                        uint16_t vk = raw & 0xFFu;
                        bool isDown = (raw & 0x0100u) != 0;
                        bool isExt = (raw & 0x0200u) != 0;
                        uint16_t rawScan = (pkt.norm_x > 0.5f && pkt.norm_x < 256.0f)
                            ? static_cast<uint16_t>(pkt.norm_x + 0.5f)
                            : 0u;
                        inject_key_event(vk, isDown, isExt, heldKeys, rawScan);
                        bool isModVk = (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
                                        vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
                                        vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
                                        vk == VK_LWIN || vk == VK_RWIN);
                        if (!isDown && !isModVk) {
                            m_deckCtrl.on_user_input_completed();
                        }
                    } else if (pkt.cmd == KDI_CMD_UNICODE_CHAR) {
                        inject_unicode_unit(static_cast<uint16_t>(pkt.button_or_delta));
                        m_deckCtrl.on_user_input_completed();
                    }
                }
            }
        });

        uint64_t lastSeq = 0;
        bool encoderReady = true;
        int consecutiveEncFailures = 0;
        uint64_t framesSent = 0;
        uint64_t seenEpoch = m_displayMgr.topology_epoch();
        uint64_t seenVisualEpoch = m_visualTuningEpoch.load(std::memory_order_acquire);
        auto lastTopologyProbe = std::chrono::steady_clock::now();
        GpuThumbResources streamThumbRes;
        auto lastThumbPush = std::chrono::steady_clock::now() - std::chrono::seconds(5);

        auto tStart = std::chrono::steady_clock::now();
        auto lastEncode = tStart - std::chrono::seconds(1);
        auto lastTierEval = tStart - std::chrono::seconds(1);
        const auto minInterval = std::chrono::microseconds(1000000 / fps - 1200);
        auto curMinInterval = minInterval;
        auto curStaticInterval = std::chrono::milliseconds(33);
        bool curIsFg = true;

        auto perfWinStart = tStart;
        uint64_t perfLastSeq = 0;
        uint32_t perfFrames = 0;
        uint64_t perfEncUs = 0;
        uint64_t perfSendUs = 0;

        bool wasSecure = false;
        bool reboundWgcForSecure = false;
        bool checkSecureRebind = false;
        auto secureExitTime = tStart;
        uint64_t secureExitSeq = 0;
        std::vector<uint8_t> secureBgra;
        uint64_t lastSecureShmSeq = 0;

        double lastSendMsSample = 0.0;
        uint32_t nextFrameId = 1u;
        auto sendVideoPacket = [&](uint16_t flags, uint16_t wOut, uint16_t hOut, uint64_t ptsUs,
                                   const uint8_t* data, uint32_t dataLen, uint8_t codecId) -> bool {
            if (useProtoV2) {
                Kdv2Header hdr{};
                hdr.magic = KDV2_MAGIC;
                hdr.flags = flags;
                hdr.width = wOut;
                hdr.height = hOut;
                hdr.codec_id = codecId;
                hdr.abr_tier = abr->current_tier();
                hdr.frame_id = (dataLen > 0) ? nextFrameId++ : 0u;
                hdr.pts_us = ptsUs;
                hdr.host_send_ts_us = static_cast<uint64_t>(
                    std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now() - tStart).count());
                hdr.payload_len = dataLen;
                if (!send_all(s, &hdr, sizeof(hdr))) return false;
                return (dataLen == 0) || send_all(s, data, dataLen);
            }
            KdvHeader hdr{};
            hdr.magic = KDV1_MAGIC;
            hdr.flags = flags;
            hdr.width = wOut;
            hdr.height = hOut;
            hdr.reserved = 0;
            hdr.pts_us = ptsUs;
            hdr.payload_len = dataLen;
            if (!send_all(s, &hdr, sizeof(hdr))) return false;
            return (dataLen == 0) || send_all(s, data, dataLen);
        };

        bool sentShutdownFlag = false;
        uint64_t h2cGamepadSeq = 1;
        uint64_t seenGamepadFbSeq = m_gamepadCtrl.current_feedback_seq();
        while (sessionAlive.load() && !m_stop.load()) {
            const auto loopNowTp = std::chrono::steady_clock::now();
            m_deckCtrl.tick_watchdog(loopNowTp);
            m_gamepadCtrl.tick_watchdog(loopNowTp);
            if (useProtoV2 && tcpH2C.is_ready()) {
                uint64_t gpSid = m_lastGamepadStreamId.load(std::memory_order_relaxed);
                bool isCarrier = (gpSid == streamSessionId) ||
                                 (gpSid == 0 && clientWindowFocused.load(std::memory_order_relaxed));
                if (isCarrier) {
                    D2xGamepadFeedbackPayload gpFb{};
                    while (m_gamepadCtrl.poll_feedback(seenGamepadFbSeq, gpFb)) {
                        if (auto* gpCh = tcpH2C.channel(D2X_CHAN_GAMEPAD)) {
                            std::vector<uint8_t> frame;
                            if (gpCh->encrypt_kde2(D2X_TYPE_GAMEPAD_FEEDBACK, 0, h2cGamepadSeq++,
                                                   reinterpret_cast<const uint8_t*>(&gpFb), sizeof(gpFb), frame)) {
                                if (!send_all(s, frame.data(), frame.size())) {
                                    sessionAlive.store(false);
                                    break;
                                }
                            }
                        }
                    }
                    if (!sessionAlive.load()) break;
                } else {
                    seenGamepadFbSeq = m_gamepadCtrl.current_feedback_seq();
                }
            }
            if (!clientWindowFocused.load(std::memory_order_relaxed) &&
                !m_anyVideoStreamFocused.load(std::memory_order_relaxed) &&
                heldKeys.held_count() > 0) {
                int64_t refMs = std::max(unfocusedSinceMs.load(std::memory_order_relaxed),
                                         lastStreamInputMs.load(std::memory_order_relaxed));
                if (now_steady_ms() - refMs >= 350) {
                    heldKeys.release_all();
                }
            }
            if (m_hostShutdownAnnounced.load(std::memory_order_acquire) && !sentShutdownFlag) {
                if (!sendVideoPacket(KDV_FLAG_HOST_SHUTDOWN, 0, 0, 0, nullptr, 0, 0)) {
                    sessionAlive.store(false);
                    break;
                }
                sentShutdownFlag = true;
            } else if (!m_hostShutdownAnnounced.load(std::memory_order_acquire) && sentShutdownFlag) {
                if (!sendVideoPacket(KDV_FLAG_HOST_SHUTDOWN_CANCELLED, 0, 0, 0, nullptr, 0, 0)) {
                    sessionAlive.store(false);
                    break;
                }
                sentShutdownFlag = false;
            }
            if (m_hostShutdownConfirmed.load(std::memory_order_acquire)) {
                shutdown(s, SD_BOTH);
                sessionAlive.store(false);
                break;
            }

            bool needRebind = false;
            bool fallThroughToWgc = false;
            if (!isWindow && SysBridgeClient::instance().is_secure_desktop_active()) {
                auto secNow = std::chrono::steady_clock::now();
                if (!wasSecure) {
                    wasSecure = true;
                    reboundWgcForSecure = false;
                    checkSecureRebind = false;
                    streamShowingSecure.store(true);
                    udpTarget->showingSecure.store(true);
                    forceIdrFlag.store(true);
                    lastSecureShmSeq = 0;
                }
                if (encoderReady && curW > 0 && curH > 0) {
                    uint64_t shmSeq = 0;
                    RECT vp{}, capRc{};
                    bool gotSys = SysBridgeClient::instance().copy_secure_letterboxed(
                        static_cast<int>(curW), static_cast<int>(curH),
                        secureBgra, shmSeq, vp, capRc);
                    bool nonBlackSys = gotSys && detail::WinlogonCapturer::is_bgra_mostly_nonblack(
                        secureBgra.data(), static_cast<int>(curW), static_cast<int>(curH),
                        static_cast<size_t>(curW) * 4u);
                    if (nonBlackSys && frameCopy) {
                        {
                            std::lock_guard<std::mutex> lk(secureGeomMtx);
                            secureViewport = vp;
                            secureCapRect = capRc;
                            secureStreamW.store(curW);
                            secureStreamH.store(curH);
                        }
                        {
                            std::lock_guard<std::mutex> ulk(udpTarget->rectMtx);
                            udpTarget->secureViewport = vp;
                            udpTarget->secureCapRect = capRc;
                            udpTarget->secureStreamW = curW;
                            udpTarget->secureStreamH = curH;
                        }
                        if ((secNow - lastEncode) >= std::chrono::milliseconds(16)) {
                            d3d.context->UpdateSubresource(frameCopy.get(), 0, nullptr, secureBgra.data(), curW * 4, 0);
                            if (!isWindow && !targetLogicalId.empty() && (secNow - lastThumbPush) >= std::chrono::milliseconds(1600)) {
                                lastThumbPush = secNow;
                                m_thumbMgr.update_from_stream(targetLogicalId, d3d.device.get(), d3d.context.get(),
                                                              frameCopy.get(), curW, curH, streamThumbRes);
                            }
                            if (forceIdrFlag.exchange(false)) {
                                enc.force_keyframe();
                            }
                            uint64_t ptsUs = static_cast<uint64_t>(
                                std::chrono::duration_cast<std::chrono::microseconds>(secNow - tStart).count()
                            );
                            EncodedFrame ef;
                            if (enc.encode_bgra(frameCopy.get(), curW, curH, ptsUs, ef)) {
                                uint16_t fl = static_cast<uint16_t>(
                                    (ef.is_keyframe ? 1 : 0) |
                                    (ef.is_hevc ? 4 : 0) |
                                    (ef.is_10bit ? 8 : 0) |
                                    (ef.is_av1 ? KDV_FLAG_AV1 : 0));
                                uint8_t cid = ef.is_av1 ? 3u : (ef.is_hevc ? (ef.is_10bit ? 2u : 1u) : 0u);
                                if (!sendVideoPacket(fl, ef.width, ef.height, ef.pts_us,
                                                     ef.data.data(), static_cast<uint32_t>(ef.data.size()), cid)) {
                                    sessionAlive.store(false);
                                    break;
                                }
                                framesSent++;
                                lastEncode = secNow;
                            }
                            lastSecureShmSeq = shmSeq;
                        }
                        std::this_thread::sleep_for(std::chrono::milliseconds(16));
                        continue;
                    }
                    if (!wgcNeedsInitialBind) {
                        RECT monRc = resolveRealtimeTargetRect(false);
                        RECT fullVp{ 0, 0, static_cast<LONG>(curW), static_cast<LONG>(curH) };
                        {
                            std::lock_guard<std::mutex> lk(secureGeomMtx);
                            secureViewport = fullVp;
                            secureCapRect = monRc;
                            secureStreamW.store(curW);
                            secureStreamH.store(curH);
                        }
                        {
                            std::lock_guard<std::mutex> ulk(udpTarget->rectMtx);
                            udpTarget->secureViewport = fullVp;
                            udpTarget->secureCapRect = monRc;
                            udpTarget->secureStreamW = curW;
                            udpTarget->secureStreamH = curH;
                        }
                        fallThroughToWgc = true;
                        if (!reboundWgcForSecure) {
                            reboundWgcForSecure = true;
                            needRebind = true;
                        }
                    }
                }
                if (!fallThroughToWgc) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(16));
                    continue;
                }
            } else if (wasSecure) {
                wasSecure = false;
                reboundWgcForSecure = false;
                streamShowingSecure.store(false);
                udpTarget->showingSecure.store(false);
                lastSeq = 0;
                forceIdrFlag.store(true);
                checkSecureRebind = !wgcNeedsInitialBind;
                if (wgcNeedsInitialBind) {
                    needRebind = true;
                    wgcNeedsInitialBind = false;
                }
                secureExitTime = std::chrono::steady_clock::now();
                secureExitSeq = cap.latest_seq();
            } else if (wgcNeedsInitialBind) {
                needRebind = true;
                wgcNeedsInitialBind = false;
            }

            uint64_t curEpoch = m_displayMgr.topology_epoch();
            bool epochChanged = (!isWindow && curEpoch != seenEpoch);
            if (checkSecureRebind) {
                if (cap.latest_seq() != secureExitSeq) {
                    checkSecureRebind = false;
                } else if ((std::chrono::steady_clock::now() - secureExitTime) >= std::chrono::milliseconds(450)) {
                    checkSecureRebind = false;
                    needRebind = true;
                }
            }
            auto probeNow = std::chrono::steady_clock::now();
            if (!isWindow && !epochChanged && (probeNow - lastTopologyProbe) >= std::chrono::milliseconds(1000)) {
                lastTopologyProbe = probeNow;
                MONITORINFO mi{};
                mi.cbSize = sizeof(mi);
                RECT curRect = getLiveRect();
                if (!GetMonitorInfoW(targetHmon, &mi)) {
                    needRebind = true;
                } else if (!EqualRect(&mi.rcMonitor, &curRect)) {
                    setLiveRect(mi.rcMonitor);
                    if ((mi.rcMonitor.right - mi.rcMonitor.left) != (curRect.right - curRect.left) ||
                        (mi.rcMonitor.bottom - mi.rcMonitor.top) != (curRect.bottom - curRect.top)) {
                        needRebind = true;
                    }
                }
            }

            bool deviceLost = (!d3d.device || d3d.device->GetDeviceRemovedReason() != S_OK);
            if (deviceLost) {
                needRebind = true;
            }

            if (cap.is_closed() || epochChanged || needRebind) {
                if (!isWindow && (!targetLogicalId.empty() || !targetDeviceName.empty())) {
                    if (m_displayMgr.is_ar_only_mode() && targetLogicalId.rfind("PHYSICAL", 0) == 0) {
                        break;
                    }
                    if (epochChanged) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(120));
                    }
                    bool reconnected = false;
                    for (int retry = 0; retry < 16 && sessionAlive.load() && !m_stop.load(); ++retry) {
                        uint64_t attemptEpoch = m_displayMgr.topology_epoch();
                        HMONITOR newHmon = nullptr;
                        RECT foundRect{};
                        std::string newDev;
                        auto mons = enumerate_monitors();
                        for (const auto& m : mons) {
                            bool match = !targetLogicalId.empty()
                                ? (m.id == targetLogicalId)
                                : (!targetDeviceName.empty() && m.device_name == targetDeviceName);
                            if (match) {
                                newHmon = m.hmon;
                                foundRect = m.rect;
                                newDev = m.device_name;
                                break;
                            }
                        }
                        if (newHmon) {
                            cap.stop();
                            bool ok = false;
                            if (!deviceLost) {
                                ok = cap.start_monitor(d3d, newHmon);
                                if (ok) {
                                    InvalidateRect(nullptr, nullptr, FALSE);
                                    ok = cap.wait_first_frame(1500);
                                }
                            }
                            if (!ok) {
                                D3DContext freshD3d;
                                if (create_d3d_context(freshD3d, newHmon)) {
                                    enc.shutdown();
                                    frameCopy = nullptr;
                                    streamThumbRes.reset();
                                    d3d = std::move(freshD3d);
                                    encoderReady = false;
                                    deviceLost = false;
                                    ok = cap.start_monitor(d3d, newHmon);
                                    if (ok) {
                                        InvalidateRect(nullptr, nullptr, FALSE);
                                        ok = cap.wait_first_frame(1500);
                                    }
                                }
                            }
                            if (ok) {
                                targetHmon = newHmon;
                                liveHmon.store(newHmon);
                                setLiveRect(foundRect);
                                targetDeviceName = newDev;
                                seenEpoch = attemptEpoch;
                                lastTopologyProbe = std::chrono::steady_clock::now();
                                lastSeq = 0;
                                consecutiveEncFailures = 0;
                                enc.force_keyframe();
                                forceIdrFlag.store(true);
                                DESK2XR_LOG_INFO("[stream] monitor:%s rebound after topology/device change (%ldx%ld at %ld,%ld)",
                                                 targetLogicalId.c_str(),
                                                 foundRect.right - foundRect.left,
                                                 foundRect.bottom - foundRect.top,
                                                 foundRect.left, foundRect.top);
                                reconnected = true;
                                break;
                            }
                        }
                        std::this_thread::sleep_for(std::chrono::milliseconds(150));
                    }
                    if (reconnected) continue;
                } else if (isWindow && IsWindow(targetHwnd)) {
                    cap.stop();
                    bool ok = false;
                    if (!deviceLost) {
                        ok = cap.start_window(d3d, targetHwnd) && cap.wait_first_frame(1500);
                    }
                    if (!ok) {
                        D3DContext freshD3d;
                        if (create_d3d_context(freshD3d, nullptr)) {
                            enc.shutdown();
                            frameCopy = nullptr;
                            streamThumbRes.reset();
                            d3d = std::move(freshD3d);
                            encoderReady = false;
                            ok = cap.start_window(d3d, targetHwnd) && cap.wait_first_frame(1500);
                        }
                    }
                    if (ok) {
                        lastSeq = 0;
                        consecutiveEncFailures = 0;
                        enc.force_keyframe();
                        forceIdrFlag.store(true);
                        DESK2XR_LOG_INFO("[stream] window:%s rebound after capture/device reset", id.c_str());
                        continue;
                    }
                }
                break;
            }
            uint64_t curSeq = cap.latest_seq();
            auto now = std::chrono::steady_clock::now();
            if ((now - lastTierEval) >= std::chrono::milliseconds(250)) {
                lastTierEval = now;
                size_t videoStreams = 0;
                size_t fgStreams = 0;
                {
                    std::lock_guard<std::mutex> lock(m_sessionsMutex);
                    for (const auto& a : m_activeStreams) {
                        if (a.isVideo && a.alive && a.alive->load()) {
                            videoStreams++;
                            if (a.isFocused && a.isFocused->load()) fgStreams++;
                        }
                    }
                }
                bool isFg = true;
                if (videoStreams >= 2) {
                    POINT pt{};
                    RECT curLiveRect = getLiveRect();
                    if (isWindow && IsWindow(targetHwnd)) {
                        if (FAILED(DwmGetWindowAttribute(targetHwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &curLiveRect, sizeof(curLiveRect)))) {
                            GetWindowRect(targetHwnd, &curLiveRect);
                        }
                    }
                    bool cursorHit = GetCursorPos(&pt) && PtInRect(&curLiveRect, pt) &&
                        (!isWindow || GetForegroundWindow() == targetHwnd);
                    int64_t lastInp = std::max(lastStreamInputMs.load(), udpTarget->lastInputMs.load(std::memory_order_relaxed));
                    int64_t inputAgeMs = now_steady_ms() - lastInp;
                    isFg = clientWindowFocused.load() || (inputAgeMs < 3000) || cursorHit || (fgStreams == 0);
                }
                if (isFg) {
                    curMinInterval = minInterval;
                    curStaticInterval = std::chrono::milliseconds(33);
                } else {
                    curMinInterval = std::chrono::milliseconds(33);
                    curStaticInterval = std::chrono::milliseconds(50);
                }
                uint32_t pool = std::max<uint32_t>(bitrate, isWiredUsb ? 220000000u : 90000000u);
                uint32_t multiStreamCap = (videoStreams <= 1) ? bitrate
                    : std::clamp<uint32_t>(
                        static_cast<uint32_t>(static_cast<uint64_t>(pool) * (isFg ? 2ULL : 1ULL) /
                            std::max<size_t>(2, fgStreams * 2 + (videoStreams - fgStreams))),
                        8000000u, bitrate);
                SocketTcpSnapshot evalTcp = query_socket_tcp_info(s);
                uint32_t nextAbrBitrate = effectiveBitrate;
                bool abrReconf = abr->evaluate_bitrate(now, evalTcp, lastSendMsSample, isFg, multiStreamCap, nextAbrBitrate);
                if (encoderReady && (abrReconf || isFg != curIsFg)) {
                    uint32_t applyBr = abrReconf ? nextAbrBitrate : abr->current_bitrate();
                    enc.reconfigure_bitrate_fps(applyBr, isFg ? fps : 30u);
                    effectiveBitrate = applyBr;
                }
                curIsFg = isFg;
            }

            uint64_t curVisEpoch = m_visualTuningEpoch.load(std::memory_order_acquire);
            bool visualTuningChanged = (curVisEpoch != seenVisualEpoch);

            bool needInitialBurst = (framesSent < 3);
            bool seqAdvanced = (curSeq != lastSeq);
            bool hasNewFrame = seqAdvanced && ((now - lastEncode) >= curMinInterval);
            bool needStaticFrame = (!seqAdvanced && (now - lastEncode) >= curStaticInterval);

            if (!needInitialBurst && !hasNewFrame && !needStaticFrame && !visualTuningChanged) {
                cap.wait_for_frame(lastSeq, 16);
                continue;
            }

            SocketTcpSnapshot preTcp = query_socket_tcp_info(s);
            if (abr->should_gate_pre_encode(preTcp, needInitialBurst || forceIdrFlag.load())) {
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
                continue;
            }

            uint32_t w = 0, h = 0;
            uint64_t seq = 0;
            if (!cap.copy_latest_frame(d3d.device.get(), d3d.context.get(), frameCopy, w, h, seq)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
            if (!isWindow && !targetLogicalId.empty() && (now - lastThumbPush) >= std::chrono::milliseconds(1600)) {
                lastThumbPush = now;
                m_thumbMgr.update_from_stream(targetLogicalId, d3d.device.get(), d3d.context.get(),
                                              frameCopy.get(), w, h, streamThumbRes);
            }

            bool resChanged = false;
            if (!encoderReady || w != curW || h != curH) {
                effectiveBitrate = abr->current_bitrate();
                appliedVp = current_visual_tuning();
                if (!enc.init(d3d.device.get(), d3d.context.get(), w, h, fps, effectiveBitrate,
                              codecPref, appliedVp, d3d.hasAdapterLuid ? &d3d.adapterLuid : nullptr, maxEdge)) {
                    if (++consecutiveEncFailures <= 6 && sessionAlive.load() && !m_stop.load()) {
                        DESK2XR_LOG_WARN("[stream] %s:%s enc.init failed (%d/6); rebuilding D3D context...",
                                         type.c_str(), id.c_str(), consecutiveEncFailures);
                        encoderReady = false;
                        d3d.device = nullptr; // Trigger deviceLost recovery on next loop iteration
                        std::this_thread::sleep_for(std::chrono::milliseconds(150));
                        continue;
                    }
                    break;
                }
                DESK2XR_LOG_INFO("[stream] %s:%s reinit transport=%s codec=%s hw=%d encoder=%s %ux%u @ %u bps",
                                 type.c_str(), id.c_str(),
                                 isWiredUsb ? "USB" : "LAN",
                                 enc.is_av1() ? "AV1" : (enc.is_10bit() ? "HEVC10" : (enc.is_hevc() ? "HEVC" : "H264")),
                                 enc.is_hardware() ? 1 : 0,
                                 enc.encoder_name().c_str(),
                                 enc.enc_width(), enc.enc_height(), effectiveBitrate);
                resChanged = encoderReady;
                encoderReady = true;
                curW = w;
                curH = h;
                enc.force_keyframe();
            }

            if (forceIdrFlag.exchange(false)) {
                enc.force_keyframe();
            }

            {
                VisualTuningParams liveVp = current_visual_tuning();
                if (visualTuningChanged || liveVp != appliedVp) {
                    enc.set_visual_tuning(liveVp);
                    appliedVp = liveVp;
                    seenVisualEpoch = curVisEpoch;
                    enc.force_keyframe();
                }
            }

            uint64_t ptsUs = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(now - tStart).count()
            );

            EncodedFrame ef;
            auto tEnc0 = std::chrono::steady_clock::now();
            if (enc.encode_bgra(frameCopy.get(), w, h, ptsUs, ef)) {
                consecutiveEncFailures = 0;
                auto tEnc1 = std::chrono::steady_clock::now();
                auto tSend0 = std::chrono::steady_clock::now();
                uint16_t fl = static_cast<uint16_t>(
                    (ef.is_keyframe ? 1 : 0) |
                    (resChanged ? 2 : 0) |
                    (ef.is_hevc ? 4 : 0) |
                    (ef.is_10bit ? 8 : 0) |
                    (ef.is_av1 ? KDV_FLAG_AV1 : 0));
                uint8_t cid = ef.is_av1 ? 3u : (ef.is_hevc ? (ef.is_10bit ? 2u : 1u) : 0u);
                if (!sendVideoPacket(fl, ef.width, ef.height, ef.pts_us,
                                     ef.data.data(), static_cast<uint32_t>(ef.data.size()), cid)) {
                    sessionAlive.store(false);
                    break;
                }
                auto tSend1 = std::chrono::steady_clock::now();
                lastSendMsSample = std::chrono::duration_cast<std::chrono::microseconds>(tSend1 - tSend0).count() / 1000.0;

                framesSent++;
                lastSeq = seq;
                lastEncode = now;

                perfFrames++;
                perfEncUs += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(tEnc1 - tEnc0).count());
                perfSendUs += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(tSend1 - tSend0).count());
                auto perfDtMs = std::chrono::duration_cast<std::chrono::milliseconds>(tSend1 - perfWinStart).count();
                if (perfDtMs >= 3000) {
                    double sec = perfDtMs / 1000.0;
                    double encFps = perfFrames / sec;
                    double wgcFps = (seq >= perfLastSeq) ? ((seq - perfLastSeq) / sec) : 0.0;
                    double avgEncMs = perfFrames ? (perfEncUs / 1000.0 / perfFrames) : 0.0;
                    double avgSendMs = perfFrames ? (perfSendUs / 1000.0 / perfFrames) : 0.0;
                    if (HostLogger::instance().should_log_throttled("perf:" + streamKey, 15000)) {
                        DESK2XR_LOG_INFO("[perf] %s:%s (%s) tier=%s target_mbps=%.1f enc_fps=%.1f wgc_fps=%.1f avg_enc_ms=%.2f avg_send_ms=%.2f",
                                         type.c_str(), id.c_str(),
                                         enc.encoder_name().c_str(),
                                         curIsFg ? "FG" : "BG",
                                         effectiveBitrate / 1000000.0,
                                         encFps, wgcFps, avgEncMs, avgSendMs);
                    }
                    perfWinStart = tSend1;
                    perfLastSeq = seq;
                    perfFrames = 0;
                    perfEncUs = 0;
                    perfSendUs = 0;
                }
            } else {
                bool removed = (d3d.device && d3d.device->GetDeviceRemovedReason() != S_OK);
                if (removed || ++consecutiveEncFailures >= 6) {
                    DESK2XR_LOG_WARN("[stream] %s:%s encode failure (removed=%d streak=%d) -> forcing recovery",
                                     type.c_str(), id.c_str(), removed ? 1 : 0, consecutiveEncFailures);
                    encoderReady = false;
                    d3d.device = nullptr;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(removed ? 50 : 2));
            }
        }

        sessionAlive.store(false);
        cap.stop();
        enc.shutdown();
        DESK2XR_LOG_INFO("[stream] END %s:%s (%s) frames=%llu",
                         type.c_str(), id.c_str(), clientIp.c_str(),
                         static_cast<unsigned long long>(framesSent));
    }

    void handle_audio_session(SOCKET s, const std::string& target, const std::string& clientIp) {
        bool enableSpk = (get_query_param(target, "spk") != "0");
        bool enableMic = (get_query_param(target, "mic") == "1");
        bool mutePc = (get_query_param(target, "mute_pc") != "0");

        const char* okHdr = "HTTP/1.1 200 OK\r\nContent-Type: application/x-desk2xr-audio\r\nCache-Control: no-cache\r\n\r\n";
        if (!send_all(s, okHdr, std::strlen(okHdr))) return;

        std::atomic<bool> sessionAlive{ true };
        std::string audioKey = clientIp + "|audio";
        struct AudioSessionGuard {
            std::mutex& mtx;
            std::vector<ActiveStream>& list;
            std::atomic<bool>& alive;
            SOCKET sock;
            bool registered = false;
            ~AudioSessionGuard() {
                alive.store(false);
                if (registered) {
                    {
                        std::lock_guard<std::mutex> lock(mtx);
                        list.erase(
                            std::remove_if(list.begin(), list.end(),
                                           [&](const ActiveStream& a) { return a.alive == &alive; }),
                            list.end()
                        );
                    }
                    PcKeyboardBridgeSession::notify_stream_focus_changed();
                }
                shutdown(sock, SD_BOTH);
            }
        } audioGuard{ m_sessionsMutex, m_activeStreams, sessionAlive, s };
        {
            std::lock_guard<std::mutex> lock(m_sessionsMutex);
            for (auto& existing : m_activeStreams) {
                if (existing.key == audioKey) {
                    existing.alive->store(false);
                    shutdown(existing.sock, SD_BOTH);
                }
            }
            m_activeStreams.push_back({ audioKey, &sessionAlive, s, false, nullptr });
            audioGuard.registered = true;
        }

        DESK2XR_LOG_INFO("[audio] Session started (%s) spk=%d mic=%d mute_pc=%d",
                         clientIp.c_str(), enableSpk ? 1 : 0, enableMic ? 1 : 0, mutePc ? 1 : 0);

        ScopedThreadQoS audioQos(THREAD_PRIORITY_HIGHEST);
        AudioSessionHandler::run(s, enableSpk, enableMic, mutePc, sessionAlive, m_stop);

        DESK2XR_LOG_INFO("[audio] Session ended (%s)", clientIp.c_str());
    }

    void refresh_any_video_stream_focused_locked() {
        bool any = false;
        for (const auto& st : m_activeStreams) {
            if (st.isVideo && st.alive && st.alive->load() && st.isFocused && st.isFocused->load()) {
                any = true;
                break;
            }
        }
        m_anyVideoStreamFocused.store(any, std::memory_order_relaxed);
    }

    bool is_any_video_stream_focused() const {
        return m_anyVideoStreamFocused.load(std::memory_order_relaxed);
    }

    void clear_all_video_stream_focus() {
        bool anyCleared = false;
        {
            std::lock_guard<std::mutex> lock(m_sessionsMutex);
            for (auto& st : m_activeStreams) {
                if (st.isVideo && st.isFocused && st.isFocused->exchange(false)) {
                    anyCleared = true;
                }
            }
            m_anyVideoStreamFocused.store(false, std::memory_order_relaxed);
        }
        if (anyCleared) {
            PcKeyboardBridgeSession::notify_stream_focus_changed();
        }
    }

    void handle_kb_bridge_session(SOCKET s, const std::string& clientIp, int adbPort = 0) {
        std::string resolvedLang = resolve_host_lang(ui_lang());
        std::string adbPath = m_usbBridge.status().adb_path;
        PcKeyboardBridgeSession::run(
            s,
            clientIp,
            resolvedLang,
            m_stop,
            [this]() { return is_any_video_stream_focused(); },
            adbPath,
            [this]() { clear_all_video_stream_focus(); },
            adbPort
        );
    }

    struct UdpStreamTarget {
        uint64_t key = 0;
        uint64_t streamSessionId = 0;
        std::atomic<bool> alive{ true };
        std::atomic<uint32_t> lastSeq{ 0 };
        std::atomic<int64_t> lastInputMs{ 0 };
        std::atomic<bool> showingSecure{ false };
        std::atomic<bool> isWindowStream{ false };
        bool encEnabled = false;
        std::mutex udpCryptoMtx;
        InputAesGcmCipher udpCipher;
        V2SessionCiphers udpV2;
        std::shared_ptr<StreamAbrController> abr;
        std::mutex rectMtx;
        RECT liveRect{};
        RECT secureViewport{};
        RECT secureCapRect{};
        uint32_t secureStreamW = 0;
        uint32_t secureStreamH = 0;
    };

    HostConfig m_cfg;
    std::string m_oneTimeKey;
    std::string m_lastPairedDevice;
    int m_pairFailCount = 0;
    std::chrono::steady_clock::time_point m_pairLockoutUntil{};
    std::function<void(const std::string&)> m_onPairedCallback;
    std::mutex m_cfgMutex;
    struct ActiveStream {
        std::string key;
        std::atomic<bool>* alive;
        SOCKET sock;
        bool isVideo = false;
        std::atomic<bool>* isFocused = nullptr;
        std::shared_ptr<UdpStreamTarget> udpTarget;
    };
    std::mutex m_sessionsMutex;
    std::vector<ActiveStream> m_activeStreams;
    std::atomic<bool> m_anyVideoStreamFocused{ false };
    uint16_t m_tcpPort;
    uint16_t m_udpPort;
    DisplayTopologyManager m_displayMgr;
    MdnsAdvertiser m_mdns;
    UsbBridgeWatcher m_usbBridge;
    WgcThumbnailManager m_thumbMgr;
    TouchInjector m_touchInjector;
    DeckModifierController m_deckCtrl;
    GamepadController m_gamepadCtrl;
    std::atomic<uint64_t> m_lastGamepadStreamId{ 0 };
    std::atomic<uint64_t> m_nextStreamSessionId{ 1 };
    SOCKET m_listenSock = INVALID_SOCKET;
    SOCKET m_udpSock = INVALID_SOCKET;
    std::thread m_udpThread;
    std::atomic<bool> m_stop{ false };

    HostSetupDiagnostics compute_setup_diagnostics_cached(const std::string& reqVddMin) {
        std::lock_guard<std::mutex> lk(m_diagCacheMutex);
        auto now = std::chrono::steady_clock::now();
        std::string reqEff = reqVddMin.empty() ? std::string(DESK2XR_RECOMMENDED_VDD_VERSION) : reqVddMin;
        if (m_diagCacheValid && m_diagCacheReqVdd == reqEff && (now - m_diagCacheAt) < std::chrono::seconds(6)) {
            return m_diagCache;
        }

        HostSetupDiagnostics diag;
        diag.required_vdd_version = reqEff;

        bool nativeArm64 = is_native_os_arm64();
        bool emulatedArm64 = is_current_process_emulated_on_arm64();
        diag.host_arch = nativeArm64 ? "arm64" : "x64";
        auto vddReg = query_installed_mttvdd_info();
        bool vddAvail = m_displayMgr.is_vdd_available();
        diag.vdd_version = vddReg.version;

        auto svc = query_system_service_health();
        auto usbSt = m_usbBridge.status();
        bool adbOk = usbSt.adb_found || !usbSt.adb_path.empty() || UsbBridgeWatcher::is_adb_available();

        if (emulatedArm64) {
            diag.setup_issue = "arm64_emulated";
        } else if (!vddAvail && !nativeArm64) {
            diag.setup_issue = "vdd_missing";
        } else if (vddAvail && vddReg.installed && !vddReg.version.empty() &&
                   !parse_semver_parts(vddReg.version).empty() &&
                   compare_semver_n(vddReg.version, reqEff, 3) < 0) {
            diag.setup_issue = "vdd_outdated";
        } else if (!svc.installed || !svc.running || !svc.binary_matches_current_exe) {
            diag.setup_issue = "sys_service_mismatch";
        } else if (!adbOk) {
            diag.setup_issue = "adb_missing";
        }

        m_diagCache = diag;
        m_diagCacheReqVdd = reqEff;
        m_diagCacheAt = now;
        m_diagCacheValid = true;
        return diag;
    }

    void invalidate_setup_diag_cache() {
        std::lock_guard<std::mutex> lk(m_diagCacheMutex);
        m_diagCacheValid = false;
    }

    bool is_client_wired_usb(const std::string& clientIp) const {
        if (clientIp == "127.0.0.1") {
            return m_usbBridge.status().usb_connected;
        }
        return is_wired_usb_client_ip(clientIp);
    }

    std::mutex m_diagCacheMutex;
    HostSetupDiagnostics m_diagCache;
    std::string m_diagCacheReqVdd;
    std::chrono::steady_clock::time_point m_diagCacheAt{};
    bool m_diagCacheValid = false;
    VisualTuningParams current_visual_tuning() const {
        return {
            m_ostEnhanceEnabled.load(std::memory_order_relaxed),
            m_textSharpenEnabled.load(std::memory_order_relaxed),
            m_grayscaleAaRequested.load(std::memory_order_relaxed)
        };
    }

    void refresh_grayscale_aa_state() {
        bool anyVideo = false;
        {
            std::lock_guard<std::mutex> lock(m_sessionsMutex);
            for (const auto& a : m_activeStreams) {
                if (a.isVideo && a.alive && a.alive->load()) {
                    anyVideo = true;
                    break;
                }
            }
        }
        const bool want = anyVideo && m_grayscaleAaRequested.load(std::memory_order_relaxed);
        m_clearTypeGuard.set_grayscale_active(want);
    }

    std::atomic<bool> m_ostEnhanceEnabled{ false };
    std::atomic<uint64_t> m_visualTuningEpoch{ 1 };
    std::atomic<bool> m_textSharpenEnabled{ true };
    std::atomic<bool> m_grayscaleAaRequested{ false };
    ClearTypeGrayscaleGuard m_clearTypeGuard;
    std::atomic<bool> m_hostShutdownAnnounced{ false };
    std::atomic<bool> m_hostShutdownConfirmed{ false };
};

} // namespace desk2xr
