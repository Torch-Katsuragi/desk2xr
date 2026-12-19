#pragma once
#include "wire_protocol.hpp"
#include "uhid_adb.hpp"
#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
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
    constexpr uint16_t CMD_RAW_KEY          = 10;
    constexpr uint16_t CMD_RAW_MOUSE_DELTA  = 11;
    constexpr uint16_t CMD_CLIPBOARD_CHANGED = 12;
    constexpr uint16_t CMD_SUMMON_LAUNCHER  = 13;
    constexpr uint16_t CMD_SET_SENSITIVITY  = 14;
    constexpr uint16_t CMD_OPEN_AURA_VOICE  = 15;
    constexpr uint16_t CMD_SET_WIN_H_HOOK   = 16;
    constexpr uint16_t CMD_REMOTE_MOUSE_REL = 17;

    constexpr uint16_t EDITOR_FLAG_ACTIVE        = 0x0001;
    constexpr uint16_t EDITOR_FLAG_EXTERNAL_WIN  = 0x0002;
    constexpr uint16_t EDITOR_FLAG_REMOTE_STREAM = 0x0004;
    constexpr uint16_t EDITOR_FLAG_REMOTE_LOCKED = 0x0008;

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
    KbBridgeSession(int fd, std::string clientIp, int adbPort = 0, int mousePct = 100, int wheelPct = 100);
    void run();
    void stop();
    void notifyClipboardChanged(const std::string& kind, const std::string& hash);

private:
    bool sendAll(const uint8_t* data, size_t len);
    bool sendPacket(uint16_t cmd, uint16_t arg1 = 0, const std::vector<uint8_t>& payload = {});
    bool recvExact(uint8_t* buf, size_t len);
    void evdevLoop();

    int fd_;
    std::string clientIp_;
    int adbPort_;
    std::atomic<int> mousePct_;
    std::atomic<int> wheelPct_;
    std::atomic<uint16_t> editorFlags_{0};
    std::mutex sendMu_;
    std::atomic<bool> alive_{true};
    UhidAdbInjector uhid_;
    std::thread evdevThread_;
};

} // namespace d2x
