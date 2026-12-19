#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace d2x {

class SystemMuteGuard {
public:
    SystemMuteGuard() = default;
    ~SystemMuteGuard() { restore(); }
    void muteIfNeeded();
    void restore();
private:
    bool didMute_ = false;
};

class AudioStreamPipeline {
public:
    using OnPcmChunkFn = std::function<void(const uint8_t*, size_t)>;
    using OnErrorFn = std::function<void(const std::string&)>;

    AudioStreamPipeline(OnPcmChunkFn onPcm, OnErrorFn onError);
    ~AudioStreamPipeline();

    bool start();
    void stop();

private:
    void captureLoop();

    OnPcmChunkFn onPcm_;
    OnErrorFn onError_;
    std::atomic<bool> running_{false};
    std::thread thread_;
};

} // namespace d2x
