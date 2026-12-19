#pragma once
#include "discovery.hpp"
#include "kb_bridge.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

namespace d2x {

class Desk2XRHttpServer {
public:
    Desk2XRHttpServer() = default;
    ~Desk2XRHttpServer();

    bool start(uint16_t preferredPort = 49152);
    void stop();

    uint16_t tcpPort() const { return tcpPort_; }
    size_t activeSessionCount();

private:
    void acceptLoop();
    void usbBridgeLoop();
    void handleClient(int fd, std::string clientIp);
    void handleAudioSession(int fd, const std::string& target, const std::string& clientIp);
    void handleInputSession(
        int fd,
        const std::string& target,
        const std::string& clientIp,
        const std::string& authToken,
        bool reqAesGcm,
        bool reqProtoV2
    );
    void handleStreamSession(
        int fd,
        const std::string& target,
        const std::string& clientIp,
        const std::string& authToken,
        bool reqAesGcm,
        bool reqProtoV2
    );
    void stopAllStreams();
    void broadcastClipboardChanged(const std::string& kind, const std::string& hash);
    bool shouldLog401(const std::string& clientIp, const std::string& path);

    uint16_t tcpPort_ = 49152;
    uint16_t udpPort_ = 49153;
    int listenFd_ = -1;
    std::atomic<bool> running_{false};
    std::thread acceptThread_;
    std::thread usbThread_;
    std::unique_ptr<DiscoveryService> discovery_;

    std::mutex sessionsMu_;
    uint64_t nextSessionId_ = 1;
    std::unordered_map<uint64_t, std::function<void()>> activeStops_;
    std::unordered_map<uint64_t, std::shared_ptr<KbBridgeSession>> activeKbSessions_;

    std::mutex warnMu_;
    std::unordered_map<std::string, std::chrono::steady_clock::time_point> last401Log_;
};

std::string makePairingQrUrl(uint16_t port);
void printAnsiQrToTerminal(const std::string& text);

} // namespace d2x
