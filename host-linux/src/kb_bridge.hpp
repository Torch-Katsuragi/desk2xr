#pragma once
#include "wire_protocol.hpp"
#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace d2x {

namespace KdkWire {
    constexpr uint16_t CMD_HEARTBEAT        = 1;
    constexpr uint16_t CMD_COMMIT_TEXT      = 2;
    constexpr uint16_t CMD_COMPOSING_TEXT   = 3;
    constexpr uint16_t CMD_KEY_ACTION       = 4;
    constexpr uint16_t CMD_HOST_STOPPED     = 5;
    constexpr uint16_t CMD_CLIENT_STOP      = 6;
    constexpr uint16_t CMD_SET_PC_CLIPBOARD = 7;
    constexpr uint16_t CMD_EDITOR_STATE     = 8;
    constexpr uint16_t CMD_BRIDGE_CAPS      = 9;

    struct Header {
        uint16_t cmd = 0;
        uint16_t arg1 = 0;
        uint32_t payloadLen = 0;
    };

    std::vector<uint8_t> encodePacket(uint16_t cmd, uint16_t arg1 = 0, const std::vector<uint8_t>& payload = {});
    std::optional<Header> parseHeader(const uint8_t* data, size_t len);
}

class KbBridgeSession {
public:
    KbBridgeSession(int fd, std::string clientIp);
    void run();
    void stop();

private:
    bool sendAll(const uint8_t* data, size_t len);
    bool sendPacket(uint16_t cmd, uint16_t arg1 = 0, const std::vector<uint8_t>& payload = {});
    bool recvExact(uint8_t* buf, size_t len);

    int fd_;
    std::string clientIp_;
    std::mutex sendMu_;
    std::atomic<bool> alive_{true};
};

} // namespace d2x
