#pragma once
#include "wire_protocol.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>

namespace d2x {

class LinuxGamepadController {
public:
    static LinuxGamepadController& shared();

    void applySnapshot(const D2xGamepadPayload& gp);
    void tickWatchdog();
    void unplugAll();
    bool pollFeedback(uint64_t& lastSeenSeq, D2xGamepadFeedbackPayload& outFb);
    uint64_t currentFeedbackSeq() const;

    static bool testUinputAvailable();

private:
    LinuxGamepadController() = default;
    ~LinuxGamepadController() { unplugAll(); }

    struct Slot {
        int fd = -1;
        bool active = false;
        std::atomic<bool> stopReader{false};
        std::thread reader;
        std::chrono::steady_clock::time_point lastUpdate{};
        D2xGamepadPayload lastState{};
        bool neutralSent = false;
    };

    bool plugSlotLocked(uint8_t slotIdx);
    void unplugSlotLocked(uint8_t slotIdx);
    void emitState(int fd, const D2xGamepadPayload& gp);
    void pushFeedback(const D2xGamepadFeedbackPayload& fb);
    void ffReaderLoop(uint8_t slotIdx, int fd, std::atomic<bool>* stopFlag);

    std::mutex mu_;
    std::array<Slot, 4> slots_{};
    bool hasMissingCooldown_ = false;
    std::chrono::steady_clock::time_point lastMissingReport_{};

    mutable std::mutex fbMu_;
    std::deque<std::pair<uint64_t, D2xGamepadFeedbackPayload>> fbQueue_;
    uint64_t fbSeq_ = 0;
};

} // namespace d2x
