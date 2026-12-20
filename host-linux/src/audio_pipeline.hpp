#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace d2x {

// Redirects system audio to a pre-mute null sink when mute_pc=1 so PipeWire
// captures full-volume stereo PCM16 while physical speakers stay silent.
class SystemAudioRedirectGuard {
public:
    SystemAudioRedirectGuard() = default;
    ~SystemAudioRedirectGuard() { restore(); }

    std::string acquire(bool mutePc);
    void restore();

private:
    std::mutex mu_;
    bool active_ = false;
    bool didRedirect_ = false;
    bool didMutePhys_ = false;
    int nullSinkModuleId_ = -1;
    std::string savedDefaultSink_;
    std::string mutedPhysSink_;
};

class AudioStreamPipeline {
public:
    using OnPcmChunkFn = std::function<void(const uint8_t*, size_t)>;
    using OnErrorFn = std::function<void(const std::string&)>;

    AudioStreamPipeline(std::string monitorSource, OnPcmChunkFn onPcm, OnErrorFn onError);
    ~AudioStreamPipeline();

    bool start();
    void stop();

private:
    void captureLoop();

    std::string monitorSource_;
    OnPcmChunkFn onPcm_;
    OnErrorFn onError_;
    std::atomic<bool> running_{false};
    std::thread thread_;
};

class VirtualMicPipeline {
public:
    VirtualMicPipeline() = default;
    ~VirtualMicPipeline() { stop(); }

    bool start();
    void writePcm(const uint8_t* monoPcm16, size_t len);
    void stop();
    bool isRunning() const { return running_.load(); }

private:
    std::mutex mu_;
    std::atomic<bool> running_{false};
    int busModuleId_ = -1;
    int remapModuleId_ = -1;
    std::string savedDefaultSource_;
    void* paHandle_ = nullptr; // pa_simple*
};

} // namespace d2x
