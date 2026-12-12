#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "sources.hpp"
#include "display_ctrl.hpp"
#include "font_smoothing_guard.hpp"
#include "capture.hpp"
#include "encoder_nvenc.hpp"
#include "input.hpp"
#include "audio.hpp"
#include "thumbnail.hpp"
#include "discovery.hpp"
#include "usb_bridge.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include <algorithm>

namespace kokage {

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

struct KdiPacket {
    uint32_t magic;       // 0x4B444931 ("KDI1")
    uint16_t cmd;
    int16_t button_or_delta;
    float norm_x;
    float norm_y;
};
static_assert(sizeof(KdiPacket) == 16, "KdiPacket must be 16 bytes");
#pragma pack(pop)

constexpr uint32_t KDV1_MAGIC = 0x4B445631u;
constexpr uint32_t KDI1_MAGIC = 0x4B444931u;

struct HostConfig {
    std::string host_id;
    std::string server_name;
    std::string pairing_pin;
    std::vector<std::string> paired_tokens;
    bool clear_text_mode = true;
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
    return "KokageDeskHost";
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

inline void save_host_config(const HostConfig& cfg) {
    std::ofstream ofs(cfg.config_path, std::ios::trunc | std::ios::binary);
    if (!ofs) return;
    ofs << "{\n"
        << "  \"host_id\": \"" << json_escape(cfg.host_id) << "\",\n"
        << "  \"server_name\": \"" << json_escape(cfg.server_name) << "\",\n"
        << "  \"pairing_pin\": \"" << json_escape(cfg.pairing_pin) << "\",\n"
        << "  \"clear_text_mode\": " << (cfg.clear_text_mode ? "true" : "false") << ",\n"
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
        cfg.clear_text_mode = extract_json_bool(content, "clear_text_mode", true);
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

class KokageHostServer {
public:
    KokageHostServer(HostConfig cfg, std::string exeDir, uint16_t tcpPort = 49152, uint16_t udpPort = 49153)
        : m_cfg(std::move(cfg)),
          m_tcpPort(tcpPort),
          m_udpPort(udpPort),
          m_displayMgr(exeDir, [this]() -> size_t {
              std::lock_guard<std::mutex> l(m_sessionsMutex);
              return m_activeStreams.size();
          }),
          m_fontGuard(exeDir, [this]() -> size_t {
              std::lock_guard<std::mutex> l(m_sessionsMutex);
              size_t cnt = 0;
              for (const auto& a : m_activeStreams) {
                  if (a.isVideo && a.alive && a.alive->load()) cnt++;
              }
              return cnt;
          }, m_cfg.clear_text_mode) {}

    ~KokageHostServer() { stop(); }

    void stop() {
        m_stop.store(true);
        m_usbBridge.stop();
        m_mdns.stop();
        m_thumbMgr.stop();
        m_fontGuard.stop();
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
        m_displayMgr.start();
        m_fontGuard.start();
        m_mdns.start(m_cfg.server_name, m_cfg.host_id, m_tcpPort);
        m_usbBridge.start(m_tcpPort);
        m_udpThread = std::thread(&KokageHostServer::udp_discovery_loop, this);

        m_listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (m_listenSock == INVALID_SOCKET) return false;

        int yes = 1;
        setsockopt(m_listenSock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = INADDR_ANY;
        addr.sin_port = htons(m_tcpPort);

        if (bind(m_listenSock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
            std::fprintf(stderr, "[server] TCP bind port %u failed (err=%d)\n", m_tcpPort, WSAGetLastError());
            return false;
        }
        if (listen(m_listenSock, SOMAXCONN) == SOCKET_ERROR) return false;

        std::printf("[kokage-desk-host] Listening TCP %u / UDP %u | Name=%s | PIN=%s\n",
                    m_tcpPort, m_udpPort, m_cfg.server_name.c_str(), m_cfg.pairing_pin.c_str());
        std::fflush(stdout);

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
            std::thread(&KokageHostServer::handle_client, this, clientSock, std::move(clientIp)).detach();
        }
        return true;
    }

private:
    void udp_discovery_loop() {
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
            std::fprintf(stderr, "[udp] bind port %u failed\n", m_udpPort);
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
            buf[n] = '\0';
            if (std::string(buf).find("KOKAGE_DESK_DISCOVER") != std::string::npos) {
                auto addrs = get_local_ipv4_addresses();
                std::ostringstream oss;
                oss << "{\"id\":\"" << json_escape(m_cfg.host_id) << "\","
                    << "\"name\":\"" << json_escape(m_cfg.server_name) << "\","
                    << "\"port\":" << m_tcpPort << ","
                    << "\"version\":\"0.1.0\","
                    << "\"addresses\":" << ipv4_list_to_json(addrs) << "}";
                std::string reply = oss.str();
                sendto(m_udpSock, reply.data(), static_cast<int>(reply.size()), 0, reinterpret_cast<sockaddr*>(&from), fromLen);
            }
        }
    }

    bool is_authorized(const std::string& headers, const std::string& target) {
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
        return std::find(m_cfg.paired_tokens.begin(), m_cfg.paired_tokens.end(), tok) != m_cfg.paired_tokens.end();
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

    void send_http_binary(SOCKET s, const char* contentType, const void* data, size_t len) {
        std::ostringstream oss;
        oss << "HTTP/1.1 200 OK\r\n"
            << "Content-Type: " << contentType << "\r\n"
            << "Content-Length: " << len << "\r\n"
            << "Cache-Control: no-cache\r\n"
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
        std::string body = req.substr(headerEnd + 4);

        size_t firstLineEnd = headerBlock.find("\r\n");
        std::string firstLine = (firstLineEnd == std::string::npos) ? headerBlock : headerBlock.substr(0, firstLineEnd);
        std::istringstream lineIss(firstLine);
        std::string method, target;
        lineIss >> method >> target;

        size_t clPos = headerBlock.find("Content-Length:");
        if (clPos == std::string::npos) clPos = headerBlock.find("content-length:");
        if (clPos != std::string::npos) {
            size_t eol = headerBlock.find("\r\n", clPos);
            int contentLen = std::atoi(headerBlock.substr(clPos + 15, eol - (clPos + 15)).c_str());
            while (static_cast<int>(body.size()) < contentLen && body.size() < 65536) {
                int n = recv(s, chBuf, sizeof(chBuf), 0);
                if (n <= 0) break;
                body.append(chBuf, n);
            }
        }

        std::string path = target;
        size_t qPos = path.find('?');
        if (qPos != std::string::npos) path = path.substr(0, qPos);

        if (method == "GET" && path == "/api/info") {
            auto addrs = get_local_ipv4_addresses();
            bool usbWired = is_wired_usb_client_ip(clientIp);
            std::ostringstream oss;
            oss << "{\"id\":\"" << json_escape(m_cfg.host_id) << "\","
                << "\"name\":\"" << json_escape(m_cfg.server_name) << "\","
                << "\"version\":\"0.1.0\","
                << "\"port\":" << m_tcpPort << ","
                << "\"usb_wired\":" << (usbWired ? "true" : "false") << ","
                << "\"addresses\":" << ipv4_list_to_json(addrs) << ","
                << "\"requires_pair\":true}";
            send_http_json(s, 200, "OK", oss.str());
            return;
        }

        if (method == "POST" && path == "/api/pair") {
            std::string pin = extract_json_string(body, "pin");
            std::lock_guard<std::mutex> lock(m_cfgMutex);
            if (pin != m_cfg.pairing_pin) {
                send_http_json(s, 403, "Forbidden", "{\"ok\":false,\"error\":\"invalid_pin\"}");
                return;
            }
            std::string token = random_hex(24);
            m_cfg.paired_tokens.push_back(token);
            save_host_config(m_cfg);
            auto addrs = get_local_ipv4_addresses();
            bool usbWired = is_wired_usb_client_ip(clientIp);
            std::ostringstream oss;
            oss << "{\"ok\":true,"
                << "\"token\":\"" << token << "\","
                << "\"id\":\"" << json_escape(m_cfg.host_id) << "\","
                << "\"name\":\"" << json_escape(m_cfg.server_name) << "\","
                << "\"usb_wired\":" << (usbWired ? "true" : "false") << ","
                << "\"addresses\":" << ipv4_list_to_json(addrs) << "}";
            send_http_json(s, 200, "OK", oss.str());
            return;
        }

        if (!is_authorized(headerBlock, target)) {
            send_http_json(s, 401, "Unauthorized", "{\"ok\":false,\"error\":\"unauthorized\"}");
            return;
        }
        m_displayMgr.touch_activity();

        if (method == "GET" && path == "/api/ping") {
            std::string json = std::string("{\"ok\":true,\"ar_only_mode\":") +
                (m_displayMgr.is_ar_only_mode() ? "true}" : "false}");
            send_http_json(s, 200, "OK", json);
            return;
        }

        if (method == "GET" && path == "/api/display/state") {
            send_http_json(s, 200, "OK", build_display_state_json());
            return;
        }

        if (method == "POST" && path == "/api/display/mode") {
            bool arOnly = extract_json_bool(body, "ar_only", false);
            int virtCount = extract_json_int(body, "virtual_count", 1);
            std::string err;
            if (!m_displayMgr.set_ar_only_mode(arOnly, virtCount, err)) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                send_http_json(s, 200, "OK", build_display_state_json());
            }
            return;
        }

        if (method == "POST" && path == "/api/display/virtual_count") {
            int count = extract_json_int(body, "count", 1);
            std::string err;
            if (!m_displayMgr.set_virtual_count(count, err)) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                send_http_json(s, 200, "OK", build_display_state_json());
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
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                send_http_json(s, 200, "OK", build_display_state_json());
            }
            return;
        }

        if (method == "POST" && path == "/api/display/cleartype") {
            bool en = extract_json_bool(body, "enabled", true);
            m_fontGuard.set_enabled(en);
            {
                std::lock_guard<std::mutex> lock(m_cfgMutex);
                m_cfg.clear_text_mode = en;
                save_host_config(m_cfg);
            }
            send_http_json(s, 200, "OK", build_display_state_json());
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

        if (method == "GET" && path == "/api/clipboard") {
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
            if (!set_clipboard_utf8(body, doPaste, preserve)) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"clipboard_set_failed\"}");
            } else {
                send_http_json(s, 200, "OK", "{\"ok\":true}");
            }
            return;
        }

        if (method == "GET" && path == "/stream") {
            handle_stream_session(s, target, clientIp);
            return;
        }

        if (method == "GET" && path == "/audio") {
            handle_audio_session(s, target, clientIp);
            return;
        }

        send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"not_found\"}");
        } catch (...) {
        }
    }

    void handle_stream_session(SOCKET s, const std::string& target, const std::string& clientIp) {
        std::string type = get_query_param(target, "type");
        std::string id = get_query_param(target, "id");
        std::string codecReq = get_query_param(target, "codec");
        bool prefer10Bit = (codecReq == "hevc10");
        bool preferHevc = prefer10Bit || (codecReq == "hevc");
        int fpsReq = std::atoi(get_query_param(target, "fps").c_str());
        int brReq = std::atoi(get_query_param(target, "bitrate").c_str());
        uint32_t fps = (fpsReq == 72) ? 72u : 60u;
        uint32_t bitrate = (brReq >= 2000000 && brReq <= 250000000) ? static_cast<uint32_t>(brReq) : 50000000u;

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

        WgcCapture cap;
        bool started = isWindow ? cap.start_window(d3d, targetHwnd) : cap.start_monitor(d3d, targetHmon);
        if (!started || !cap.wait_first_frame(3000)) {
            send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"capture_start_failed\"}");
            return;
        }

        bool isWiredUsb = is_wired_usb_client_ip(clientIp);
        uint32_t effectiveBitrate = (!isWiredUsb && enumerate_monitors_cached(m_displayMgr.topology_epoch(), 1000).size() >= 2 && bitrate == 50000000u) ? 30000000u : bitrate;
        VideoEncoder enc;
        winrt::com_ptr<ID3D11Texture2D> frameCopy;
        uint32_t curW = 0, curH = 0;
        uint64_t initSeq = 0;
        if (!cap.copy_latest_frame(d3d.device.get(), d3d.context.get(), frameCopy, curW, curH, initSeq) ||
            !enc.init(d3d.device.get(), d3d.context.get(), curW, curH, fps, effectiveBitrate,
                      d3d.hasAdapterLuid ? &d3d.adapterLuid : nullptr, preferHevc, prefer10Bit)) {
            send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"encoder_init_failed\"}");
            return;
        }
        enc.force_keyframe();
        std::printf("[stream] %s:%s (%s) transport=%s codec=%s hw=%d encoder=%s %ux%u @ %u bps\n",
                    type.c_str(), id.c_str(), clientIp.c_str(),
                    isWiredUsb ? "USB" : "LAN",
                    enc.is_10bit() ? "HEVC10" : (enc.is_hevc() ? "HEVC" : "H264"),
                    enc.is_hardware() ? 1 : 0,
                    enc.encoder_name().c_str(),
                    enc.enc_width(), enc.enc_height(), effectiveBitrate);
        std::fflush(stdout);

        int sndBuf = 524288;
        setsockopt(s, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&sndBuf), sizeof(sndBuf));

        const char* okHdr = "HTTP/1.1 200 OK\r\nContent-Type: application/x-kokage-h264\r\nCache-Control: no-cache\r\n\r\n";
        if (!send_all(s, okHdr, std::strlen(okHdr))) return;

        std::atomic<bool> sessionAlive{ true };
        std::atomic<bool> forceIdrFlag{ false };
        std::mutex rectMutex;
        auto getLiveRect = [&]() -> RECT {
            std::lock_guard<std::mutex> lk(rectMutex);
            return targetRect;
        };
        auto setLiveRect = [&](const RECT& r) {
            std::lock_guard<std::mutex> lk(rectMutex);
            targetRect = r;
        };

        std::string streamKey = clientIp + "|" + type + "|" + id;
        auto now_steady_ms = []() -> int64_t {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()
            ).count();
        };
        std::atomic<bool> clientWindowFocused{ true };
        std::atomic<int64_t> lastStreamInputMs{ now_steady_ms() };
        HeldKeysTracker heldKeys;
        TouchInjector touchInjector;
        RelativeMouseTracker relMouse;

        struct StreamSessionGuard {
            std::mutex& mtx;
            std::vector<ActiveStream>& list;
            std::atomic<bool>& alive;
            SOCKET sock;
            HeldKeysTracker& keys;
            TouchInjector& touch;
            std::thread readerThread;
            bool registered = false;
            ~StreamSessionGuard() {
                alive.store(false);
                if (registered) {
                    std::lock_guard<std::mutex> lock(mtx);
                    list.erase(
                        std::remove_if(list.begin(), list.end(),
                                       [&](const ActiveStream& a) { return a.alive == &alive; }),
                        list.end()
                    );
                }
                shutdown(sock, SD_BOTH);
                if (readerThread.joinable()) {
                    readerThread.join();
                }
                keys.release_all();
                touch.cancel_all();
            }
        } sessionGuard{ m_sessionsMutex, m_activeStreams, sessionAlive, s, heldKeys, touchInjector };
        {
            std::lock_guard<std::mutex> lock(m_sessionsMutex);
            for (auto& existing : m_activeStreams) {
                if (existing.key == streamKey) {
                    existing.alive->store(false);
                    shutdown(existing.sock, SD_BOTH);
                }
            }
            m_activeStreams.push_back({ streamKey, &sessionAlive, s, true, &clientWindowFocused });
            sessionGuard.registered = true;
        }

        sessionGuard.readerThread = std::thread([&]() {
            KdiPacket pkt{};
            while (sessionAlive.load()) {
                if (!recv_exact(s, &pkt, sizeof(pkt))) {
                    sessionAlive.store(false);
                    break;
                }
                if (pkt.magic != KDI1_MAGIC) continue;
                if (pkt.cmd == KDI_CMD_REQUEST_IDR) {
                    forceIdrFlag.store(true);
                } else if (pkt.cmd == KDI_CMD_WINDOW_FOCUS) {
                    bool focusedNow = (pkt.button_or_delta != 0);
                    clientWindowFocused.store(focusedNow);
                    if (focusedNow) {
                        lastStreamInputMs.store(now_steady_ms());
                        std::lock_guard<std::mutex> lock(m_sessionsMutex);
                        std::string prefix = clientIp + "|";
                        for (auto& other : m_activeStreams) {
                            if (other.isVideo && other.isFocused && other.alive != &sessionAlive &&
                                other.key.rfind(prefix, 0) == 0) {
                                other.isFocused->store(false);
                            }
                        }
                    }
                } else if (pkt.cmd >= KDI_CMD_MOUSE_MOVE) {
                    lastStreamInputMs.store(now_steady_ms());
                    clientWindowFocused.store(true);
                    if (pkt.cmd <= KDI_CMD_MOUSE_WHEEL || pkt.cmd == KDI_CMD_MOUSE_HWHEEL) {
                        RECT liveRect = getLiveRect();
                        if (isWindow && IsWindow(targetHwnd)) {
                            if (pkt.cmd == KDI_CMD_MOUSE_DOWN) {
                                if (IsIconic(targetHwnd)) ShowWindow(targetHwnd, SW_RESTORE);
                                if (GetForegroundWindow() != targetHwnd) SetForegroundWindow(targetHwnd);
                            }
                            if (FAILED(DwmGetWindowAttribute(targetHwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &liveRect, sizeof(liveRect)))) {
                                GetWindowRect(targetHwnd, &liveRect);
                            }
                        }
                        inject_mouse_for_rect(pkt.cmd, pkt.button_or_delta, pkt.norm_x, pkt.norm_y, liveRect);
                    } else if (pkt.cmd >= KDI_CMD_TOUCH_DOWN && pkt.cmd <= KDI_CMD_TOUCH_CANCEL) {
                        RECT liveRect = getLiveRect();
                        if (isWindow && IsWindow(targetHwnd)) {
                            if (pkt.cmd == KDI_CMD_TOUCH_DOWN) {
                                if (IsIconic(targetHwnd)) ShowWindow(targetHwnd, SW_RESTORE);
                                if (GetForegroundWindow() != targetHwnd) SetForegroundWindow(targetHwnd);
                            }
                            if (FAILED(DwmGetWindowAttribute(targetHwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &liveRect, sizeof(liveRect)))) {
                                GetWindowRect(targetHwnd, &liveRect);
                            }
                        }
                        touchInjector.handle_packet(pkt.cmd, pkt.button_or_delta, pkt.norm_x, pkt.norm_y, liveRect);
                    } else if (pkt.cmd == KDI_CMD_KEY_EVENT) {
                        uint16_t raw = static_cast<uint16_t>(pkt.button_or_delta);
                        uint16_t vk = raw & 0xFFu;
                        bool isDown = (raw & 0x0100u) != 0;
                        bool isExt = (raw & 0x0200u) != 0;
                        inject_key_event(vk, isDown, isExt, heldKeys);
                    } else if (pkt.cmd == KDI_CMD_UNICODE_CHAR) {
                        inject_unicode_unit(static_cast<uint16_t>(pkt.button_or_delta));
                    } else if (pkt.cmd == KDI_CMD_MOUSE_REL_MOVE) {
                        RECT liveRect = getLiveRect();
                        if (isWindow && IsWindow(targetHwnd)) {
                            if (FAILED(DwmGetWindowAttribute(targetHwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &liveRect, sizeof(liveRect)))) {
                                GetWindowRect(targetHwnd, &liveRect);
                            }
                        }
                        relMouse.move(pkt.norm_x, pkt.norm_y, pkt.button_or_delta != 0, liveRect);
                    } else if (pkt.cmd == KDI_CMD_MOUSE_REL_BUTTON) {
                        if (isWindow && IsWindow(targetHwnd) && pkt.button_or_delta > 0) {
                            if (IsIconic(targetHwnd)) ShowWindow(targetHwnd, SW_RESTORE);
                            if (GetForegroundWindow() != targetHwnd) SetForegroundWindow(targetHwnd);
                        }
                        RelativeMouseTracker::button(pkt.button_or_delta);
                    } else if (pkt.cmd == KDI_CMD_MOUSE_REL_WHEEL) {
                        RelativeMouseTracker::wheel(
                            static_cast<int16_t>(pkt.norm_y),
                            static_cast<int16_t>(pkt.norm_x)
                        );
                    }
                }
            }
        });

        uint64_t lastSeq = 0;
        bool encoderReady = true;
        uint64_t framesSent = 0;
        uint64_t seenEpoch = m_displayMgr.topology_epoch();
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

        while (sessionAlive.load() && !m_stop.load()) {
            uint64_t curEpoch = m_displayMgr.topology_epoch();
            bool epochChanged = (!isWindow && curEpoch != seenEpoch);
            bool needRebind = false;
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
                            bool ok = cap.start_monitor(d3d, newHmon);
                            if (ok) {
                                InvalidateRect(nullptr, nullptr, FALSE);
                                ok = cap.wait_first_frame(1500);
                            }
                            if (!ok) {
                                D3DContext freshD3d;
                                if (create_d3d_context(freshD3d, newHmon)) {
                                    enc.shutdown();
                                    frameCopy = nullptr;
                                    d3d = std::move(freshD3d);
                                    encoderReady = false;
                                    ok = cap.start_monitor(d3d, newHmon);
                                    if (ok) {
                                        InvalidateRect(nullptr, nullptr, FALSE);
                                        ok = cap.wait_first_frame(1500);
                                    }
                                }
                            }
                            if (ok) {
                                targetHmon = newHmon;
                                setLiveRect(foundRect);
                                targetDeviceName = newDev;
                                seenEpoch = attemptEpoch;
                                lastTopologyProbe = std::chrono::steady_clock::now();
                                lastSeq = 0;
                                enc.force_keyframe();
                                forceIdrFlag.store(true);
                                std::printf("[stream] monitor:%s rebound after topology change (%ldx%ld at %ld,%ld)\n",
                                            targetLogicalId.c_str(),
                                            foundRect.right - foundRect.left,
                                            foundRect.bottom - foundRect.top,
                                            foundRect.left, foundRect.top);
                                std::fflush(stdout);
                                reconnected = true;
                                break;
                            }
                        }
                        std::this_thread::sleep_for(std::chrono::milliseconds(150));
                    }
                    if (reconnected) continue;
                }
                break;
            }
            uint64_t curSeq = cap.latest_seq();
            auto now = std::chrono::steady_clock::now();
            if ((now - lastTierEval) >= std::chrono::milliseconds(500)) {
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
                    int64_t inputAgeMs = now_steady_ms() - lastStreamInputMs.load();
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
                uint32_t desiredBr = (videoStreams <= 1) ? bitrate
                    : std::clamp<uint32_t>(
                        static_cast<uint32_t>(static_cast<uint64_t>(pool) * (isFg ? 2ULL : 1ULL) /
                            std::max<size_t>(2, fgStreams * 2 + (videoStreams - fgStreams))),
                        8000000u, bitrate);
                if (encoderReady && (isFg != curIsFg ||
                    std::abs(static_cast<int64_t>(desiredBr) - static_cast<int64_t>(effectiveBitrate)) >
                        static_cast<int64_t>(effectiveBitrate / 7))) {
                    enc.reconfigure_bitrate_fps(desiredBr, isFg ? fps : 30u);
                    effectiveBitrate = desiredBr;
                }
                curIsFg = isFg;
            }

            bool needInitialBurst = (framesSent < 3);
            bool seqAdvanced = (curSeq != lastSeq);
            bool hasNewFrame = seqAdvanced && ((now - lastEncode) >= curMinInterval);
            bool needStaticFrame = (!seqAdvanced && (now - lastEncode) >= curStaticInterval);

            if (!needInitialBurst && !hasNewFrame && !needStaticFrame) {
                cap.wait_for_frame(lastSeq, 16);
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
                effectiveBitrate = (!isWiredUsb && enumerate_monitors_cached(m_displayMgr.topology_epoch(), 1000).size() >= 2 && bitrate == 50000000u) ? 30000000u : bitrate;
                if (!enc.init(d3d.device.get(), d3d.context.get(), w, h, fps, effectiveBitrate,
                              d3d.hasAdapterLuid ? &d3d.adapterLuid : nullptr, preferHevc, prefer10Bit)) {
                    break;
                }
                std::printf("[stream] %s:%s reinit transport=%s codec=%s hw=%d encoder=%s %ux%u @ %u bps\n",
                            type.c_str(), id.c_str(),
                            isWiredUsb ? "USB" : "LAN",
                            enc.is_10bit() ? "HEVC10" : (enc.is_hevc() ? "HEVC" : "H264"),
                            enc.is_hardware() ? 1 : 0,
                            enc.encoder_name().c_str(),
                            enc.enc_width(), enc.enc_height(), effectiveBitrate);
                std::fflush(stdout);
                resChanged = encoderReady;
                encoderReady = true;
                curW = w;
                curH = h;
                enc.force_keyframe();
            }

            if (forceIdrFlag.exchange(false)) {
                enc.force_keyframe();
            }

            uint64_t ptsUs = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(now - tStart).count()
            );

            EncodedFrame ef;
            auto tEnc0 = std::chrono::steady_clock::now();
            if (enc.encode_bgra(frameCopy.get(), w, h, ptsUs, ef)) {
                auto tEnc1 = std::chrono::steady_clock::now();
                KdvHeader hdr{};
                hdr.magic = KDV1_MAGIC;
                hdr.flags = static_cast<uint16_t>((ef.is_keyframe ? 1 : 0) | (resChanged ? 2 : 0) | (ef.is_hevc ? 4 : 0) | (ef.is_10bit ? 8 : 0));
                hdr.width = ef.width;
                hdr.height = ef.height;
                hdr.reserved = 0;
                hdr.pts_us = ef.pts_us;
                hdr.payload_len = static_cast<uint32_t>(ef.data.size());

                auto tSend0 = std::chrono::steady_clock::now();
                if (!send_all(s, &hdr, sizeof(hdr)) || !send_all(s, ef.data.data(), ef.data.size())) {
                    sessionAlive.store(false);
                    break;
                }
                auto tSend1 = std::chrono::steady_clock::now();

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
                    std::printf("[perf] %s:%s (%s) tier=%s target_mbps=%.1f enc_fps=%.1f wgc_fps=%.1f avg_enc_ms=%.2f avg_send_ms=%.2f\n",
                                type.c_str(), id.c_str(),
                                enc.encoder_name().c_str(),
                                curIsFg ? "FG" : "BG",
                                effectiveBitrate / 1000000.0,
                                encFps, wgcFps, avgEncMs, avgSendMs);
                    std::fflush(stdout);
                    perfWinStart = tSend1;
                    perfLastSeq = seq;
                    perfFrames = 0;
                    perfEncUs = 0;
                    perfSendUs = 0;
                }
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }

        sessionAlive.store(false);
        cap.stop();
        enc.shutdown();
    }

    void handle_audio_session(SOCKET s, const std::string& target, const std::string& clientIp) {
        bool enableSpk = (get_query_param(target, "spk") != "0");
        bool enableMic = (get_query_param(target, "mic") == "1");
        bool mutePc = (get_query_param(target, "mute_pc") != "0");

        const char* okHdr = "HTTP/1.1 200 OK\r\nContent-Type: application/x-kokage-audio\r\nCache-Control: no-cache\r\n\r\n";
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
                    std::lock_guard<std::mutex> lock(mtx);
                    list.erase(
                        std::remove_if(list.begin(), list.end(),
                                       [&](const ActiveStream& a) { return a.alive == &alive; }),
                        list.end()
                    );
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

        std::printf("[audio] Session started (%s) spk=%d mic=%d mute_pc=%d\n",
                    clientIp.c_str(), enableSpk ? 1 : 0, enableMic ? 1 : 0, mutePc ? 1 : 0);
        std::fflush(stdout);

        AudioSessionHandler::run(s, enableSpk, enableMic, mutePc, sessionAlive, m_stop);

        std::printf("[audio] Session ended (%s)\n", clientIp.c_str());
        std::fflush(stdout);
    }

    std::string build_display_state_json() {
        std::string s = m_displayMgr.get_state_json();
        if (!s.empty() && s.back() == '}') {
            s.pop_back();
            s += ",\"clear_text_mode\":";
            s += (m_fontGuard.is_enabled() ? "true" : "false");
            s += ",\"clear_text_active\":";
            s += (m_fontGuard.is_active() ? "true" : "false");
            s += "}";
        }
        return s;
    }

    HostConfig m_cfg;
    std::mutex m_cfgMutex;
    struct ActiveStream {
        std::string key;
        std::atomic<bool>* alive;
        SOCKET sock;
        bool isVideo = false;
        std::atomic<bool>* isFocused = nullptr;
    };
    std::mutex m_sessionsMutex;
    std::vector<ActiveStream> m_activeStreams;
    uint16_t m_tcpPort;
    uint16_t m_udpPort;
    DisplayTopologyManager m_displayMgr;
    FontSmoothingGuard m_fontGuard;
    MdnsAdvertiser m_mdns;
    UsbBridgeWatcher m_usbBridge;
    WgcThumbnailManager m_thumbMgr;
    SOCKET m_listenSock = INVALID_SOCKET;
    SOCKET m_udpSock = INVALID_SOCKET;
    std::thread m_udpThread;
    std::atomic<bool> m_stop{ false };
};

} // namespace kokage
