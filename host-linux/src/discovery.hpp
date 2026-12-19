#pragma once
#include "input_crypto.hpp"
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <sys/types.h>

namespace d2x {

class UdpSessionTarget {
public:
    uint64_t key = 0;
    std::shared_ptr<InputAesGcmCipher> v1Cipher;
    std::shared_ptr<V2SessionCiphers> v2Ciphers;
    std::function<void(const KdiPacket&)> onInputPacket;
    std::function<void(const D2xFeedbackPayload&)> onFeedback;
    std::function<void(uint8_t)> onDeckAction;
    std::function<void()> onForceKeyframe;

    explicit UdpSessionTarget(uint64_t k) : key(k) {}

    void markDead() { alive_.store(false); }
    bool isAlive() const { return alive_.load(); }

    void handleUnencryptedMouseMove(uint32_t seq, float normX, float normY);
    void handlePlainKdi12(const uint8_t plain12[12]);

private:
    std::atomic<bool> alive_{true};
    std::mutex seqMu_;
    uint32_t lastSeq_ = 0;
};

class DiscoveryService {
public:
    DiscoveryService(uint16_t tcpPort, uint16_t udpPort);
    ~DiscoveryService();

    void start();
    void stop();

    void registerUdpTarget(const std::shared_ptr<UdpSessionTarget>& target);
    void unregisterUdpTarget(uint64_t key);

private:
    void startAvahi();
    void stopAvahi();
    void udpLoop();

    uint16_t tcpPort_;
    uint16_t udpPort_;
    int udpFd_ = -1;
    pid_t avahiPid_ = -1;
    std::atomic<bool> running_{false};
    std::thread udpThread_;
    std::mutex mu_;
    std::unordered_map<uint64_t, std::shared_ptr<UdpSessionTarget>> targets_;
};

} // namespace d2x
