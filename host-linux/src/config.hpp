#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <mutex>
#include <chrono>
#include <filesystem>

namespace d2x {

inline constexpr const char* DESK2XR_HOST_VERSION = "0.5.0";
inline constexpr uint16_t DESK2XR_DEFAULT_TCP_PORT = 49152;
inline constexpr uint16_t DESK2XR_DEFAULT_UDP_PORT = 49153;

uint64_t monotonicUs();
uint64_t monotonicNs();

std::string jsonEscape(const std::string& s);
std::string urlEncodeQueryValue(const std::string& s);
std::vector<std::string> getLocalIPv4Addresses();
bool isTailscaleCgnatIp(const std::string& ip);
std::vector<std::string> getOsTailscaleIPv4Addresses();
std::vector<std::string> mergeEffectiveHostIps(const std::vector<std::string>& localIps, const std::string& embeddedTsIp);
std::vector<std::string> pickPairingQrIps(const std::vector<std::string>& ips);
std::string ipv4ListToJson(const std::vector<std::string>& ips);

// Lightweight JSON value lookup for flat/simple request bodies
std::string jsonGetString(const std::string& json, const std::string& key, const std::string& defVal = "");
int jsonGetInt(const std::string& json, const std::string& key, int defVal = 0);
bool jsonGetBool(const std::string& json, const std::string& key, bool defVal = false);
std::vector<std::string> jsonGetStringArray(const std::string& json, const std::string& key);

struct LayoutEntry {
    std::string id;
    int x = 0;
    int y = 0;
};
std::vector<LayoutEntry> jsonParseMonitorLayout(const std::string& json);

class HostLogger {
public:
    static HostLogger& shared();
    void log(const char* level, const std::string& msg);
    void info(const std::string& msg) { log("INFO", msg); }
    void warn(const std::string& msg) { log("WARN", msg); }
    void err(const std::string& msg)  { log("ERR", msg); }
    std::filesystem::path logFilePath() const { return logPath_; }
    std::string readTailRedacted(int maxLines, const std::vector<std::string>& secrets);

private:
    HostLogger();
    std::mutex mu_;
    std::filesystem::path logPath_;
    FILE* fp_ = nullptr;
};

struct HostConfig {
    std::string host_id;
    std::string server_name;
    std::string pairing_pin;
    std::vector<std::string> paired_tokens;
    bool tailscale_enabled = false;
};

class ConfigStore {
public:
    static ConfigStore& shared();

    struct Snapshot {
        HostConfig config;
        std::string otk;
    };

    enum class PairStatus {
        Success,
        InvalidPin,
        LockedOut
    };

    struct PairResult {
        PairStatus status;
        std::string token;
        std::string hostId;
        std::string name;
    };

    Snapshot snapshot();
    void setOverrides(const std::string& nameOverride, const std::string& pinOverride);
    bool isTailscaleEnabled();
    void setTailscaleEnabled(bool enabled);
    bool isAuthorized(const std::string& token);
    PairResult attemptPair(const std::string& pin, const std::string& otk, const std::string& devName);

    static std::string randomHex(size_t numBytes);
    static std::string randomPin6();
    static bool constantTimeEquals(const std::string& a, const std::string& b);

private:
    ConfigStore();
    void saveLocked();

    std::mutex mu_;
    HostConfig config_;
    std::string oneTimeKey_;
    int pairFailCount_ = 0;
    std::chrono::steady_clock::time_point lockoutUntil_{};
    std::filesystem::path configPath_;
};

} // namespace d2x
