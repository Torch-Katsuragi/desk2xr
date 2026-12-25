#pragma once

// Portable stdio MCP (Model Context Protocol) JSON-RPC 2.0 server core for Desk2XR.
// Connects strictly to localhost media hub (127.0.0.1:49164..49170) with Host header guard.
// Zero third-party dependencies. Compatible with MSVC (Windows) and GCC/Clang (Linux).

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <windows.h>
#  include <io.h>
#  include <fcntl.h>
#  include <process.h>
#else
#  include <arpa/inet.h>
#  include <fcntl.h>
#  include <netinet/in.h>
#  include <sys/socket.h>
#  include <sys/stat.h>
#  include <sys/time.h>
#  include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr_mcp {

#if defined(_WIN32)
using SocketHandle = SOCKET;
static constexpr SocketHandle kInvalidSock = INVALID_SOCKET;
inline void close_sock(SocketHandle s) { if (s != INVALID_SOCKET) closesocket(s); }
inline uint32_t current_pid() { return static_cast<uint32_t>(GetCurrentProcessId()); }
#else
using SocketHandle = int;
static constexpr SocketHandle kInvalidSock = -1;
inline void close_sock(SocketHandle s) { if (s >= 0) ::close(s); }
inline uint32_t current_pid() { return static_cast<uint32_t>(::getpid()); }
#endif

inline std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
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

inline std::string base64_encode(const uint8_t* data, size_t len) {
    static constexpr char kTbl[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
        out.push_back(kTbl[(v >> 18) & 0x3Fu]);
        out.push_back(kTbl[(v >> 12) & 0x3Fu]);
        out.push_back((i + 1 < len) ? kTbl[(v >> 6) & 0x3Fu] : '=');
        out.push_back((i + 2 < len) ? kTbl[v & 0x3Fu] : '=');
    }
    return out;
}

// Minimal JSON reader helpers (handles strings with escapes, integers, raw values, and nested objects).
inline void skip_ws(const std::string& s, size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
}

inline bool parse_json_string(const std::string& s, size_t& i, std::string& out) {
    skip_ws(s, i);
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        char c = s[i++];
        if (c == '"') return true;
        if (c == '\\' && i < s.size()) {
            char e = s[i++];
            switch (e) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u':
                    if (i + 4 <= s.size()) {
                        unsigned int cp = 0;
                        std::sscanf(s.c_str() + i, "%4x", &cp);
                        i += 4;
                        if (cp < 0x80u) out.push_back(static_cast<char>(cp));
                        else if (cp < 0x800u) {
                            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
                            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                        } else {
                            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
                            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                        }
                    }
                    break;
                default: out.push_back(e); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

inline size_t skip_json_value(const std::string& s, size_t i) {
    skip_ws(s, i);
    if (i >= s.size()) return i;
    if (s[i] == '"') {
        std::string tmp;
        parse_json_string(s, i, tmp);
        return i;
    }
    if (s[i] == '{' || s[i] == '[') {
        char open = s[i], close = (open == '{') ? '}' : ']';
        int depth = 0;
        bool inStr = false;
        while (i < s.size()) {
            char c = s[i++];
            if (inStr) {
                if (c == '\\' && i < s.size()) ++i;
                else if (c == '"') inStr = false;
            } else {
                if (c == '"') inStr = true;
                else if (c == open) ++depth;
                else if (c == close) {
                    --depth;
                    if (depth == 0) return i;
                }
            }
        }
        return i;
    }
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' &&
           s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n') {
        ++i;
    }
    return i;
}

inline bool find_top_level_key(const std::string& obj, const std::string& key, std::string& outRaw) {
    size_t i = 0;
    skip_ws(obj, i);
    if (i >= obj.size() || obj[i] != '{') return false;
    ++i;
    while (i < obj.size()) {
        skip_ws(obj, i);
        if (i >= obj.size() || obj[i] == '}') return false;
        if (obj[i] == ',') { ++i; continue; }
        std::string k;
        if (!parse_json_string(obj, i, k)) return false;
        skip_ws(obj, i);
        if (i >= obj.size() || obj[i] != ':') return false;
        ++i;
        skip_ws(obj, i);
        size_t valStart = i;
        size_t valEnd = skip_json_value(obj, i);
        if (k == key) {
            outRaw = obj.substr(valStart, valEnd - valStart);
            return true;
        }
        i = valEnd;
    }
    return false;
}

inline std::string json_get_string(const std::string& obj, const std::string& key, const std::string& def = "") {
    std::string raw;
    if (!find_top_level_key(obj, key, raw)) return def;
    size_t i = 0;
    std::string out;
    if (parse_json_string(raw, i, out)) return out;
    return def;
}

inline int json_get_int(const std::string& obj, const std::string& key, int def = 0) {
    std::string raw;
    if (!find_top_level_key(obj, key, raw) || raw.empty()) return def;
    char* endp = nullptr;
    long v = std::strtol(raw.c_str(), &endp, 10);
    if (endp == raw.c_str()) return def;
    return static_cast<int>(v);
}

inline std::string json_get_object(const std::string& obj, const std::string& key) {
    std::string raw;
    if (!find_top_level_key(obj, key, raw) || raw.empty() || raw[0] != '{') return "{}";
    return raw;
}

inline std::string temp_dir_path() {
#if defined(_WIN32)
    char buf[MAX_PATH]{};
    DWORD n = GetTempPathA(MAX_PATH, buf);
    if (n > 0 && n < MAX_PATH) {
        std::string p(buf, n);
        while (!p.empty() && (p.back() == '\\' || p.back() == '/')) p.pop_back();
        return p;
    }
    return ".";
#else
    const char* t = std::getenv("TMPDIR");
    if (t && t[0]) {
        std::string p(t);
        while (!p.empty() && p.back() == '/') p.pop_back();
        return p;
    }
    return "/tmp";
#endif
}

struct HttpResponse {
    bool connected = false;
    int status = 0;
    std::string contentType;
    std::vector<uint8_t> body;
};

inline void set_sock_timeout_ms(SocketHandle s, int ms) {
#if defined(_WIN32)
    DWORD tv = static_cast<DWORD>(std::max(100, ms));
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
#else
    struct timeval tv{};
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
}

inline SocketHandle connect_loopback(uint16_t port, int timeoutMs = 2000) {
    SocketHandle s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kInvalidSock) return kInvalidSock;
    set_sock_timeout_ms(s, timeoutMs);
    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = htons(port);
    if (::connect(s, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) != 0) {
        close_sock(s);
        return kInvalidSock;
    }
    return s;
}

inline bool send_all_bytes(SocketHandle s, const void* data, size_t len) {
    const char* p = static_cast<const char*>(data);
    size_t sent = 0;
    while (sent < len) {
#if defined(_WIN32)
        int n = ::send(s, p + sent, static_cast<int>(len - sent), 0);
#else
        ssize_t n = ::send(s, p + sent, len - sent, MSG_NOSIGNAL);
#endif
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

inline std::string ascii_lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline HttpResponse http_get_loopback(uint16_t port, const std::string& path, int timeoutMs = 2500) {
    HttpResponse res;
    SocketHandle s = connect_loopback(port, timeoutMs);
    if (s == kInvalidSock) return res;
    res.connected = true;

    std::string req = "GET " + path + " HTTP/1.1\r\n"
                      "Host: 127.0.0.1:" + std::to_string(port) + "\r\n"
                      "Connection: close\r\n\r\n";
    if (!send_all_bytes(s, req.data(), req.size())) {
        close_sock(s);
        return res;
    }

    std::vector<uint8_t> raw;
    char buf[8192];
    for (;;) {
        int n = static_cast<int>(::recv(s, buf, sizeof(buf), 0));
        if (n <= 0) break;
        raw.insert(raw.end(), reinterpret_cast<const uint8_t*>(buf),
                   reinterpret_cast<const uint8_t*>(buf) + n);
        if (raw.size() > 32u * 1024u * 1024u) break;
    }
    close_sock(s);

    const std::string sep = "\r\n\r\n";
    auto it = std::search(raw.begin(), raw.end(), sep.begin(), sep.end());
    if (it == raw.end()) return res;

    std::string hdr(reinterpret_cast<const char*>(raw.data()), static_cast<size_t>(it - raw.begin()));
    res.body.assign(it + 4, raw.end());

    size_t sp1 = hdr.find(' ');
    if (sp1 != std::string::npos) {
        res.status = std::atoi(hdr.c_str() + sp1 + 1);
    }
    size_t lineStart = 0;
    while (lineStart < hdr.size()) {
        size_t lineEnd = hdr.find("\r\n", lineStart);
        if (lineEnd == std::string::npos) lineEnd = hdr.size();
        std::string line = hdr.substr(lineStart, lineEnd - lineStart);
        std::string low = ascii_lower(line);
        if (low.rfind("content-type:", 0) == 0) {
            std::string v = line.substr(13);
            size_t a = v.find_first_not_of(" \t");
            res.contentType = (a == std::string::npos) ? "" : v.substr(a);
        }
        lineStart = lineEnd + 2;
    }
    return res;
}

inline uint16_t discover_media_port(uint16_t preferredPort, std::string* outStatusJson = nullptr) {
    std::vector<uint16_t> candidates;
    if (preferredPort > 0) {
        candidates.push_back(preferredPort);
    } else {
        for (uint16_t p = 49164u; p <= 49170u; ++p) candidates.push_back(p);
    }
    for (uint16_t p : candidates) {
        HttpResponse r = http_get_loopback(p, "/api/xr_view/status", 600);
        if (r.connected && r.status == 200 && !r.body.empty()) {
            std::string body(reinterpret_cast<const char*>(r.body.data()), r.body.size());
            if (body.find("\"media_port\"") != std::string::npos) {
                if (outStatusJson) *outStatusJson = std::move(body);
                return p;
            }
        }
    }
    return 0;
}

inline uint16_t read_le16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t read_le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline void write_le16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

inline void write_le32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline std::vector<uint8_t> build_wav_bytes(uint32_t sampleRate, uint16_t channels, const std::vector<uint8_t>& pcm) {
    const uint32_t dataBytes = static_cast<uint32_t>(pcm.size());
    const uint32_t byteRate = sampleRate * channels * 2u;
    const uint16_t blockAlign = static_cast<uint16_t>(channels * 2u);
    std::vector<uint8_t> out(44u + dataBytes);
    std::memcpy(out.data() + 0,  "RIFF", 4);
    write_le32(out.data() + 4,  36u + dataBytes);
    std::memcpy(out.data() + 8,  "WAVE", 4);
    std::memcpy(out.data() + 12, "fmt ", 4);
    write_le32(out.data() + 16, 16u);
    write_le16(out.data() + 20, 1u); // PCM
    write_le16(out.data() + 22, channels);
    write_le32(out.data() + 24, sampleRate);
    write_le32(out.data() + 28, byteRate);
    write_le16(out.data() + 32, blockAlign);
    write_le16(out.data() + 34, 16u);
    std::memcpy(out.data() + 36, "data", 4);
    write_le32(out.data() + 40, dataBytes);
    if (!pcm.empty()) std::memcpy(out.data() + 44, pcm.data(), dataBytes);
    return out;
}

class McpServer {
public:
    explicit McpServer(std::string version, uint16_t preferredMediaPort = 0)
        : m_version(std::move(version)), m_preferredPort(preferredMediaPort) {}

    std::string handle_message(const std::string& msg) {
        const std::string method = json_get_string(msg, "method");
        std::string idRaw;
        const bool hasId = find_top_level_key(msg, "id", idRaw);

        if (!hasId || method.rfind("notifications/", 0) == 0) {
            return "";
        }

        if (method == "initialize") {
            const std::string params = json_get_object(msg, "params");
            std::string clientProto = json_get_string(params, "protocolVersion", "2024-11-05");
            std::string proto = (clientProto == "2025-03-26" || clientProto == "2024-11-05")
                                ? clientProto : "2024-11-05";
            std::string res = "{\"protocolVersion\":\"" + json_escape(proto) + "\","
                              "\"capabilities\":{\"tools\":{}},"
                              "\"serverInfo\":{\"name\":\"desk2xr-xr-view\",\"version\":\"" + json_escape(m_version) + "\"}}";
            return make_result(idRaw, res);
        }

        if (method == "ping") {
            return make_result(idRaw, "{}");
        }

        if (method == "tools/list") {
            const std::string res =
                "{\"tools\":["
                "{\"name\":\"desk2xr_xr_view_status\","
                "\"description\":\"Check Desk2XR AURA View reverse stream status, resolution, FPS, recording state, and audio mixer levels on localhost.\","
                "\"inputSchema\":{\"type\":\"object\",\"properties\":{},\"additionalProperties\":false}},"
                "{\"name\":\"desk2xr_xr_view_snapshot\","
                "\"description\":\"Capture the latest JPEG frame from the active Desk2XR AURA View reverse stream.\","
                "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
                "\"max_edge\":{\"type\":\"integer\",\"minimum\":256,\"maximum\":1920,\"default\":1280,\"description\":\"Maximum edge length in pixels.\"},"
                "\"quality\":{\"type\":\"integer\",\"minimum\":30,\"maximum\":95,\"default\":80,\"description\":\"JPEG quality (30-95).\"}"
                "},\"additionalProperties\":false}},"
                "{\"name\":\"desk2xr_xr_view_audio_clip\","
                "\"description\":\"Record a short PCM16 WAV clip from the Desk2XR AURA View loopback audio stream and return base64 audio plus level stats.\","
                "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
                "\"duration_ms\":{\"type\":\"integer\",\"minimum\":500,\"maximum\":15000,\"default\":3000,\"description\":\"Clip duration in milliseconds.\"},"
                "\"sample_rate\":{\"type\":\"integer\",\"enum\":[16000,48000],\"default\":16000,\"description\":\"16000 (mono) or 48000 (stereo).\"}"
                "},\"additionalProperties\":false}}"
                "]}";
            return make_result(idRaw, res);
        }

        if (method == "tools/call") {
            const std::string params = json_get_object(msg, "params");
            const std::string toolName = json_get_string(params, "name");
            const std::string args = json_get_object(params, "arguments");
            if (toolName == "desk2xr_xr_view_status") {
                return make_result(idRaw, tool_status());
            }
            if (toolName == "desk2xr_xr_view_snapshot") {
                int maxEdge = std::clamp(json_get_int(args, "max_edge", 1280), 256, 1920);
                int quality = std::clamp(json_get_int(args, "quality", 80), 30, 95);
                return make_result(idRaw, tool_snapshot(maxEdge, quality));
            }
            if (toolName == "desk2xr_xr_view_audio_clip") {
                int durationMs = std::clamp(json_get_int(args, "duration_ms", 3000), 500, 15000);
                int rate = (json_get_int(args, "sample_rate", 16000) == 48000) ? 48000 : 16000;
                return make_result(idRaw, tool_audio_clip(durationMs, rate));
            }
            return make_error(idRaw, -32602, "Unknown tool: " + toolName);
        }

        return make_error(idRaw, -32601, "Method not found: " + method);
    }

    int run_stdio() {
#if defined(_WIN32)
        _setmode(_fileno(stdin), _O_BINARY);
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        std::string line;
        while (read_line_binary(line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
            if (line.empty()) continue;

            bool lspFramed = false;
            std::string body;
            std::string low = ascii_lower(line);
            if (low.rfind("content-length:", 0) == 0) {
                lspFramed = true;
                size_t contentLen = static_cast<size_t>(std::strtoul(line.c_str() + 15, nullptr, 10));
                std::string hdrLine;
                while (read_line_binary(hdrLine)) {
                    while (!hdrLine.empty() && (hdrLine.back() == '\r' || hdrLine.back() == '\n')) hdrLine.pop_back();
                    if (hdrLine.empty()) break;
                    std::string hl = ascii_lower(hdrLine);
                    if (hl.rfind("content-length:", 0) == 0) {
                        contentLen = static_cast<size_t>(std::strtoul(hdrLine.c_str() + 15, nullptr, 10));
                    }
                }
                if (contentLen == 0 || contentLen > 16u * 1024u * 1024u) continue;
                body.resize(contentLen);
                size_t got = std::fread(&body[0], 1, contentLen, stdin);
                if (got != contentLen) break;
            } else {
                body = std::move(line);
            }

            std::string reply = handle_message(body);
            if (reply.empty()) continue;
            if (lspFramed) {
                std::string hdr = "Content-Length: " + std::to_string(reply.size()) + "\r\n\r\n";
                std::fwrite(hdr.data(), 1, hdr.size(), stdout);
                std::fwrite(reply.data(), 1, reply.size(), stdout);
            } else {
                std::fwrite(reply.data(), 1, reply.size(), stdout);
                std::fputc('\n', stdout);
            }
            std::fflush(stdout);
        }
        return 0;
    }

private:
    static bool read_line_binary(std::string& out) {
        out.clear();
        int ch;
        while ((ch = std::fgetc(stdin)) != EOF) {
            out.push_back(static_cast<char>(ch));
            if (ch == '\n') return true;
            if (out.size() > 16u * 1024u * 1024u) return false;
        }
        return !out.empty();
    }

    static std::string make_result(const std::string& idRaw, const std::string& resultJson) {
        return "{\"jsonrpc\":\"2.0\",\"id\":" + idRaw + ",\"result\":" + resultJson + "}";
    }

    static std::string make_error(const std::string& idRaw, int code, const std::string& msg) {
        return "{\"jsonrpc\":\"2.0\",\"id\":" + idRaw +
               ",\"error\":{\"code\":" + std::to_string(code) +
               ",\"message\":\"" + json_escape(msg) + "\"}}";
    }

    static std::string make_tool_text(const std::string& text, bool isError) {
        return std::string("{\"content\":[{\"type\":\"text\",\"text\":\"") + json_escape(text) +
               "\"}],\"isError\":" + (isError ? "true" : "false") + "}";
    }

    std::string tool_status() {
        std::string statusJson;
        uint16_t port = discover_media_port(m_preferredPort, &statusJson);
        if (port == 0) {
            return make_tool_text(
                "{\"ok\":true,\"host_reachable\":false,\"active\":false,\"message\":\"Desk2XR Host localhost media hub not reachable on 127.0.0.1:49164-49170.\"}",
                false);
        }
        return make_tool_text(statusJson, false);
    }

    std::string tool_snapshot(int maxEdge, int quality) {
        uint16_t port = discover_media_port(m_preferredPort);
        if (port == 0) {
            return make_tool_text("Desk2XR Host is not running or media hub (127.0.0.1:49164-49170) is unreachable.", true);
        }
        std::string path = "/api/xr_view/frame.jpg?max_edge=" + std::to_string(maxEdge) +
                           "&q=" + std::to_string(quality);
        HttpResponse r = http_get_loopback(port, path, 3500);
        if (r.status != 200 || r.body.size() < 4 || r.body[0] != 0xFFu || r.body[1] != 0xD8u) {
            return make_tool_text(
                "No active AURA View frame available (HTTP " + std::to_string(r.status) +
                "). Start AURA View streaming from the headset first.", true);
        }
        std::string b64 = base64_encode(r.body.data(), r.body.size());
        std::string meta = "{\"ok\":true,\"media_port\":" + std::to_string(port) +
                           ",\"bytes\":" + std::to_string(r.body.size()) +
                           ",\"max_edge\":" + std::to_string(maxEdge) +
                           ",\"quality\":" + std::to_string(quality) + "}";
        return "{\"content\":[{\"type\":\"image\",\"data\":\"" + b64 +
               "\",\"mimeType\":\"image/jpeg\"},{\"type\":\"text\",\"text\":\"" +
               json_escape(meta) + "\"}],\"isError\":false}";
    }

    std::string tool_audio_clip(int durationMs, int sampleRate) {
        uint16_t port = discover_media_port(m_preferredPort);
        if (port == 0) {
            return make_tool_text("Desk2XR Host is not running or media hub (127.0.0.1:49164-49170) is unreachable.", true);
        }
        SocketHandle s = connect_loopback(port, durationMs + 3000);
        if (s == kInvalidSock) {
            return make_tool_text("Failed to connect to localhost media hub audio endpoint.", true);
        }
        std::string path = "/api/xr_view/audio.wav?rate=" + std::to_string(sampleRate);
        std::string req = "GET " + path + " HTTP/1.1\r\n"
                          "Host: 127.0.0.1:" + std::to_string(port) + "\r\n"
                          "Connection: close\r\n\r\n";
        if (!send_all_bytes(s, req.data(), req.size())) {
            close_sock(s);
            return make_tool_text("Failed to send audio.wav request.", true);
        }

        // Read HTTP header + 44-byte streaming WAV header
        std::vector<uint8_t> buf;
        buf.reserve(65536);
        char tmp[4096];
        size_t hdrEndPos = std::string::npos;
        const std::string sep = "\r\n\r\n";
        while (hdrEndPos == std::string::npos && buf.size() < 32768u) {
            int n = static_cast<int>(::recv(s, tmp, sizeof(tmp), 0));
            if (n <= 0) break;
            buf.insert(buf.end(), reinterpret_cast<const uint8_t*>(tmp),
                       reinterpret_cast<const uint8_t*>(tmp) + n);
            auto it = std::search(buf.begin(), buf.end(), sep.begin(), sep.end());
            if (it != buf.end()) {
                hdrEndPos = static_cast<size_t>(it - buf.begin());
            }
        }
        if (hdrEndPos == std::string::npos) {
            close_sock(s);
            return make_tool_text("Invalid HTTP response from /api/xr_view/audio.wav.", true);
        }
        std::string httpHdr(reinterpret_cast<const char*>(buf.data()), hdrEndPos);
        size_t sp = httpHdr.find(' ');
        int httpCode = (sp != std::string::npos) ? std::atoi(httpHdr.c_str() + sp + 1) : 0;
        if (httpCode != 200) {
            close_sock(s);
            return make_tool_text("Audio stream unavailable (HTTP " + std::to_string(httpCode) + ").", true);
        }

        std::vector<uint8_t> streamData(buf.begin() + static_cast<std::ptrdiff_t>(hdrEndPos + 4u), buf.end());
        while (streamData.size() < 44u) {
            int n = static_cast<int>(::recv(s, tmp, sizeof(tmp), 0));
            if (n <= 0) break;
            streamData.insert(streamData.end(), reinterpret_cast<const uint8_t*>(tmp),
                              reinterpret_cast<const uint8_t*>(tmp) + n);
        }
        if (streamData.size() < 44u || std::memcmp(streamData.data(), "RIFF", 4) != 0) {
            close_sock(s);
            return make_tool_text("Invalid WAV header from media hub.", true);
        }

        uint16_t channels = read_le16(streamData.data() + 22u);
        uint32_t actualRate = read_le32(streamData.data() + 24u);
        if (channels == 0 || channels > 2) channels = (sampleRate == 48000) ? 2u : 1u;
        if (actualRate < 8000u || actualRate > 96000u) actualRate = static_cast<uint32_t>(sampleRate);

        const size_t targetPcmBytes = (static_cast<size_t>(actualRate) * channels * 2u * static_cast<size_t>(durationMs)) / 1000u;
        std::vector<uint8_t> pcm(streamData.begin() + 44u, streamData.end());
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(durationMs + 2000);
        while (pcm.size() < targetPcmBytes && std::chrono::steady_clock::now() < deadline) {
            size_t want = std::min<size_t>(sizeof(tmp), targetPcmBytes - pcm.size());
            int n = static_cast<int>(::recv(s, tmp, static_cast<int>(want), 0));
            if (n <= 0) break;
            pcm.insert(pcm.end(), reinterpret_cast<const uint8_t*>(tmp),
                       reinterpret_cast<const uint8_t*>(tmp) + n);
        }
        close_sock(s);
        if (pcm.size() > targetPcmBytes) pcm.resize(targetPcmBytes);
        pcm.resize(pcm.size() & ~static_cast<size_t>(1u)); // align to int16

        if (pcm.empty()) {
            return make_tool_text("No PCM audio bytes received from media hub.", true);
        }

        // Peak & RMS dBFS
        const size_t samples = pcm.size() / 2u;
        double sumSq = 0.0;
        double peak = 0.0;
        const int16_t* sp16 = reinterpret_cast<const int16_t*>(pcm.data());
        for (size_t i = 0; i < samples; ++i) {
            double v = std::abs(static_cast<double>(sp16[i])) / 32768.0;
            sumSq += v * v;
            if (v > peak) peak = v;
        }
        double rms = std::sqrt(sumSq / static_cast<double>(std::max<size_t>(1u, samples)));
        double rmsDb = (rms > 1e-6) ? (20.0 * std::log10(rms)) : -120.0;
        double peakDb = (peak > 1e-6) ? (20.0 * std::log10(peak)) : -120.0;

        std::vector<uint8_t> wav = build_wav_bytes(actualRate, channels, pcm);
        static std::atomic<uint32_t> sClipSeq{ 0u };
        const uint32_t seq = ++sClipSeq;
#if defined(_WIN32)
        const std::string sepChar = "\\";
#else
        const std::string sepChar = "/";
#endif
        std::string wavPath = temp_dir_path() + sepChar + "Desk2XR_mcp_clip_" +
                              std::to_string(current_pid()) + "_" + std::to_string(seq) + ".wav";
#if defined(_WIN32)
        {
            std::ofstream ofs(wavPath, std::ios::binary | std::ios::trunc);
            if (ofs.is_open()) {
                ofs.write(reinterpret_cast<const char*>(wav.data()), static_cast<std::streamsize>(wav.size()));
            }
        }
#else
        {
            ::unlink(wavPath.c_str());
            int wfd = ::open(wavPath.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
            if (wfd >= 0) {
                size_t written = 0;
                while (written < wav.size()) {
                    ssize_t n = ::write(wfd, wav.data() + written, wav.size() - written);
                    if (n <= 0) break;
                    written += static_cast<size_t>(n);
                }
                ::close(wfd);
            }
        }
#endif

        const int actualMs = static_cast<int>((pcm.size() * 1000ULL) /
                                              std::max<size_t>(1u, static_cast<size_t>(actualRate) * channels * 2u));
        std::string b64 = base64_encode(wav.data(), wav.size());
        char statsBuf[512];
        std::snprintf(statsBuf, sizeof(statsBuf),
                      "{\"ok\":true,\"wav_path\":\"%s\",\"duration_ms\":%d,\"sample_rate\":%u,"
                      "\"channels\":%u,\"bytes\":%zu,\"rms_dbfs\":%.1f,\"peak_dbfs\":%.1f}",
                      json_escape(wavPath).c_str(), actualMs, actualRate,
                      static_cast<unsigned>(channels), wav.size(), rmsDb, peakDb);
        return "{\"content\":[{\"type\":\"audio\",\"data\":\"" + b64 +
               "\",\"mimeType\":\"audio/wav\"},{\"type\":\"text\",\"text\":\"" +
               json_escape(statsBuf) + "\"}],\"isError\":false}";
    }

    std::string m_version;
    uint16_t m_preferredPort = 0;
};

} // namespace desk2xr_mcp
