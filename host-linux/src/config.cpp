#include "config.hpp"
#include <openssl/rand.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <unistd.h>
#include <sys/stat.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>
#include <regex>

namespace d2x {

uint64_t monotonicNs() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ULL + static_cast<uint64_t>(ts.tv_nsec);
}

uint64_t monotonicUs() {
    return monotonicNs() / 1000ULL;
}

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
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

std::string urlEncodeQueryValue(const std::string& s) {
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            char buf[4];
            std::snprintf(buf, sizeof(buf), "%%%02X", c);
            out += buf;
        }
    }
    return out;
}

static int ipv4Priority(const std::string& ip) {
    if (ip.rfind("192.168.", 0) == 0) return 0;
    if (ip.rfind("10.", 0) == 0) return 1;
    if (ip.rfind("172.", 0) == 0) {
        int second = std::atoi(ip.c_str() + 4);
        if (second >= 16 && second <= 31) return 2;
    }
    if (ip.rfind("100.", 0) == 0) return 3;
    return 4;
}

std::vector<std::string> getLocalIPv4Addresses() {
    std::vector<std::string> result;
    struct ifaddrs* ifaddr = nullptr;
    if (getifaddrs(&ifaddr) != 0 || !ifaddr) return result;

    for (struct ifaddrs* cur = ifaddr; cur != nullptr; cur = cur->ifa_next) {
        if (!cur->ifa_addr || cur->ifa_addr->sa_family != AF_INET) continue;
        unsigned int flags = cur->ifa_flags;
        if (!(flags & IFF_UP) || (flags & IFF_LOOPBACK)) continue;

        auto* sin = reinterpret_cast<struct sockaddr_in*>(cur->ifa_addr);
        char buf[INET_ADDRSTRLEN]{};
        if (inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf))) {
            std::string ip(buf);
            if (ip.rfind("127.", 0) != 0 && ip.rfind("169.254.", 0) != 0) {
                if (std::find(result.begin(), result.end(), ip) == result.end()) {
                    result.push_back(ip);
                }
            }
        }
    }
    freeifaddrs(ifaddr);
    std::sort(result.begin(), result.end(), [](const std::string& a, const std::string& b) {
        return ipv4Priority(a) < ipv4Priority(b);
    });
    return result;
}

std::string ipv4ListToJson(const std::vector<std::string>& ips) {
    std::string out = "[";
    for (size_t i = 0; i < ips.size(); ++i) {
        if (i > 0) out += ",";
        out += "\"" + jsonEscape(ips[i]) + "\"";
    }
    out += "]";
    return out;
}

static size_t findJsonKeyValuePos(const std::string& json, const std::string& key) {
    std::string pat = "\"" + key + "\"";
    size_t pos = 0;
    while ((pos = json.find(pat, pos)) != std::string::npos) {
        size_t after = pos + pat.size();
        while (after < json.size() && (json[after] == ' ' || json[after] == '\t' || json[after] == '\r' || json[after] == '\n')) ++after;
        if (after < json.size() && json[after] == ':') {
            ++after;
            while (after < json.size() && (json[after] == ' ' || json[after] == '\t' || json[after] == '\r' || json[after] == '\n')) ++after;
            return after;
        }
        pos += pat.size();
    }
    return std::string::npos;
}

static std::string parseJsonStringAt(const std::string& json, size_t pos, size_t* endOut = nullptr) {
    if (pos >= json.size() || json[pos] != '"') return "";
    ++pos;
    std::string out;
    while (pos < json.size()) {
        char c = json[pos++];
        if (c == '"') {
            if (endOut) *endOut = pos;
            return out;
        }
        if (c == '\\' && pos < json.size()) {
            char esc = json[pos++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                default: out.push_back(esc); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string jsonGetString(const std::string& json, const std::string& key, const std::string& defVal) {
    size_t pos = findJsonKeyValuePos(json, key);
    if (pos == std::string::npos || pos >= json.size() || json[pos] != '"') return defVal;
    return parseJsonStringAt(json, pos);
}

int jsonGetInt(const std::string& json, const std::string& key, int defVal) {
    size_t pos = findJsonKeyValuePos(json, key);
    if (pos == std::string::npos || pos >= json.size()) return defVal;
    if (json[pos] != '-' && (json[pos] < '0' || json[pos] > '9')) return defVal;
    return std::atoi(json.c_str() + pos);
}

bool jsonGetBool(const std::string& json, const std::string& key, bool defVal) {
    size_t pos = findJsonKeyValuePos(json, key);
    if (pos == std::string::npos || pos >= json.size()) return defVal;
    if (json.compare(pos, 4, "true") == 0) return true;
    if (json.compare(pos, 5, "false") == 0) return false;
    return defVal;
}

std::vector<std::string> jsonGetStringArray(const std::string& json, const std::string& key) {
    std::vector<std::string> out;
    size_t pos = findJsonKeyValuePos(json, key);
    if (pos == std::string::npos || pos >= json.size() || json[pos] != '[') return out;
    ++pos;
    while (pos < json.size()) {
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n' || json[pos] == ',')) ++pos;
        if (pos >= json.size() || json[pos] == ']') break;
        if (json[pos] == '"') {
            size_t nextPos = pos;
            out.push_back(parseJsonStringAt(json, pos, &nextPos));
            pos = nextPos;
        } else {
            ++pos;
        }
    }
    return out;
}

std::vector<LayoutEntry> jsonParseMonitorLayout(const std::string& json) {
    std::vector<LayoutEntry> entries;
    size_t pos = findJsonKeyValuePos(json, "monitors");
    if (pos == std::string::npos || pos >= json.size() || json[pos] != '[') return entries;
    size_t endArr = json.find(']', pos);
    std::string arr = json.substr(pos, endArr == std::string::npos ? std::string::npos : (endArr - pos + 1));
    size_t objStart = 0;
    while ((objStart = arr.find('{', objStart)) != std::string::npos) {
        size_t objEnd = arr.find('}', objStart);
        if (objEnd == std::string::npos) break;
        std::string obj = arr.substr(objStart, objEnd - objStart + 1);
        LayoutEntry e;
        e.id = jsonGetString(obj, "id", "");
        e.x = jsonGetInt(obj, "x", 0);
        e.y = jsonGetInt(obj, "y", 0);
        if (!e.id.empty()) entries.push_back(e);
        objStart = objEnd + 1;
    }
    return entries;
}

static std::filesystem::path homeDir() {
    if (const char* h = std::getenv("HOME"); h && *h) return std::filesystem::path(h);
    return std::filesystem::temp_directory_path();
}

HostLogger& HostLogger::shared() {
    static HostLogger inst;
    return inst;
}

HostLogger::HostLogger() {
    std::filesystem::path stateDir = homeDir() / ".local/state/Desk2XRHost";
    std::error_code ec;
    std::filesystem::create_directories(stateDir, ec);
    logPath_ = stateDir / "Desk2XRHost.log";
    fp_ = std::fopen(logPath_.c_str(), "a");
}

void HostLogger::log(const char* level, const std::string& msg) {
    std::lock_guard<std::mutex> lk(mu_);
    struct timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tmLocal{};
    localtime_r(&ts.tv_sec, &tmLocal);
    char timeBuf[96];
    std::snprintf(timeBuf, sizeof(timeBuf), "%04d-%02d-%02d %02d:%02d:%02d.%03ld",
                  tmLocal.tm_year + 1900, tmLocal.tm_mon + 1, tmLocal.tm_mday,
                  tmLocal.tm_hour, tmLocal.tm_min, tmLocal.tm_sec, ts.tv_nsec / 1000000L);
    std::string line = std::string("[") + timeBuf + "] [" + level + "] " + msg + "\n";
    std::fputs(line.c_str(), stdout);
    std::fflush(stdout);
    if (fp_) {
        std::fputs(line.c_str(), fp_);
        std::fflush(fp_);
    }
}

std::string HostLogger::readTailRedacted(int maxLines, const std::vector<std::string>& secrets) {
    std::lock_guard<std::mutex> lk(mu_);
    std::ifstream ifs(logPath_);
    std::vector<std::string> lines;
    std::string l;
    while (std::getline(ifs, l)) lines.push_back(l);
    int keep = std::clamp(maxLines, 10, 1000);
    size_t startIdx = lines.size() > static_cast<size_t>(keep) ? (lines.size() - static_cast<size_t>(keep)) : 0;
    std::string out = "=== Desk2XRHost.log ===\n";
    for (size_t i = startIdx; i < lines.size(); ++i) {
        out += lines[i] + "\n";
    }
    for (const auto& sec : secrets) {
        if (sec.size() < 4) continue;
        size_t p = 0;
        while ((p = out.find(sec, p)) != std::string::npos) {
            out.replace(p, sec.size(), "[REDACTED]");
            p += 10;
        }
    }
    return out;
}

ConfigStore& ConfigStore::shared() {
    static ConfigStore inst;
    return inst;
}

std::string ConfigStore::randomHex(size_t numBytes) {
    std::vector<uint8_t> buf(numBytes);
    RAND_bytes(buf.data(), static_cast<int>(numBytes));
    std::string out;
    out.reserve(numBytes * 2);
    for (uint8_t b : buf) {
        char h[3];
        std::snprintf(h, sizeof(h), "%02x", b);
        out += h;
    }
    return out;
}

std::string ConfigStore::randomPin6() {
    uint32_t val = 0;
    RAND_bytes(reinterpret_cast<uint8_t*>(&val), sizeof(val));
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%06u", val % 1000000U);
    return buf;
}

bool ConfigStore::constantTimeEquals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    uint8_t diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<uint8_t>(a[i]) ^ static_cast<uint8_t>(b[i]);
    }
    return diff == 0;
}

ConfigStore::ConfigStore() {
    std::filesystem::path cfgDir = homeDir() / ".config/Desk2XRHost";
    std::error_code ec;
    std::filesystem::create_directories(cfgDir, ec);
    configPath_ = cfgDir / "config.json";

    bool loadedOk = false;
    if (std::filesystem::exists(configPath_)) {
        std::ifstream ifs(configPath_);
        std::stringstream ss;
        ss << ifs.rdbuf();
        std::string raw = ss.str();
        config_.host_id = jsonGetString(raw, "host_id");
        config_.server_name = jsonGetString(raw, "server_name");
        config_.pairing_pin = jsonGetString(raw, "pairing_pin");
        config_.paired_tokens = jsonGetStringArray(raw, "paired_tokens");
        loadedOk = !config_.host_id.empty() && !config_.pairing_pin.empty();
    }

    if (!loadedOk) {
        char hname[256]{};
        gethostname(hname, sizeof(hname) - 1);
        std::string clean(hname);
        if (clean.empty()) clean = "Ubuntu";
        config_.host_id = randomHex(8);
        config_.server_name = clean;
        config_.pairing_pin = randomPin6();
        config_.paired_tokens.clear();
        saveLocked();
    }
    oneTimeKey_ = randomHex(6);
}

void ConfigStore::saveLocked() {
    std::filesystem::path tmp = configPath_;
    tmp += ".tmp";
    std::ofstream ofs(tmp, std::ios::trunc);
    ofs << "{\n"
        << "  \"host_id\": \"" << jsonEscape(config_.host_id) << "\",\n"
        << "  \"pairing_pin\": \"" << jsonEscape(config_.pairing_pin) << "\",\n"
        << "  \"server_name\": \"" << jsonEscape(config_.server_name) << "\",\n"
        << "  \"paired_tokens\": [";
    for (size_t i = 0; i < config_.paired_tokens.size(); ++i) {
        if (i > 0) ofs << ", ";
        ofs << "\"" << jsonEscape(config_.paired_tokens[i]) << "\"";
    }
    ofs << "]\n}\n";
    ofs.close();
    chmod(tmp.c_str(), 0600);
    std::error_code ec;
    std::filesystem::rename(tmp, configPath_, ec);
}

ConfigStore::Snapshot ConfigStore::snapshot() {
    std::lock_guard<std::mutex> lk(mu_);
    return Snapshot{config_, oneTimeKey_};
}

void ConfigStore::setOverrides(const std::string& nameOverride, const std::string& pinOverride) {
    std::lock_guard<std::mutex> lk(mu_);
    bool changed = false;
    if (!nameOverride.empty() && config_.server_name != nameOverride) {
        config_.server_name = nameOverride;
        changed = true;
    }
    if (pinOverride.size() == 6 && config_.pairing_pin != pinOverride) {
        config_.pairing_pin = pinOverride;
        changed = true;
    }
    if (changed) saveLocked();
}

bool ConfigStore::isAuthorized(const std::string& token) {
    if (token.empty()) return false;
    std::lock_guard<std::mutex> lk(mu_);
    for (const auto& t : config_.paired_tokens) {
        if (constantTimeEquals(t, token)) return true;
    }
    return false;
}

ConfigStore::PairResult ConfigStore::attemptPair(const std::string& pin, const std::string& otk, const std::string& devName) {
    std::lock_guard<std::mutex> lk(mu_);
    auto now = std::chrono::steady_clock::now();
    if (now < lockoutUntil_) {
        return {PairStatus::LockedOut, "", "", ""};
    }
    bool otkValid = !otk.empty() && constantTimeEquals(otk, oneTimeKey_);
    bool pinValid = !pin.empty() && constantTimeEquals(pin, config_.pairing_pin);
    if (!otkValid && !pinValid) {
        pairFailCount_ += 1;
        if (pairFailCount_ >= 5) {
            lockoutUntil_ = now + std::chrono::seconds(60);
            pairFailCount_ = 0;
            oneTimeKey_ = randomHex(6);
        }
        return {PairStatus::InvalidPin, "", "", ""};
    }
    pairFailCount_ = 0;
    if (otkValid) {
        oneTimeKey_ = randomHex(6);
    }
    std::string tok = randomHex(24);
    config_.paired_tokens.push_back(tok);
    saveLocked();
    return {PairStatus::Success, tok, config_.host_id, config_.server_name};
}

} // namespace d2x
