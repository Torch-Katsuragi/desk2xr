#pragma once
#include "mutter_backend.hpp"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace d2x {

struct EncodedVideoFrame {
    std::vector<uint8_t> data;
    int width = 0;
    int height = 0;
    uint64_t ptsUs = 0;
    bool isKeyframe = false;
    bool isHevc = false;
};

class VideoStreamPipeline {
public:
    using OnFrameFn = std::function<void(const EncodedVideoFrame&)>;
    using OnErrorFn = std::function<void(const std::string&)>;

    VideoStreamPipeline(
        std::string monitorId,
        int fps,
        int bitrate,
        bool useHevc,
        int maxEdge,
        OnFrameFn onFrame,
        OnErrorFn onError
    );
    ~VideoStreamPipeline();

    bool start(int* outWidth = nullptr, int* outHeight = nullptr);
    void stop();
    void forceKeyframe();
    void updateBitrate(int bps);
    void setWindowFocused(bool focused);
    void noteUserInput();

    static bool selfTestEncode(bool hevc, std::string* encoderNameOut = nullptr);
    static const char* recommendedCodec();

private:
    void workerLoop();

    std::string monitorId_;
    int targetFps_;
    std::atomic<int> targetBitrate_;
    std::atomic<bool> isFocused_{true};
    std::atomic<uint64_t> unfocusedSinceUs_{0};
    std::atomic<uint64_t> lastUserInputUs_{0};
    std::atomic<bool> bgThrottled_{false};
    bool useHevc_;
    int maxEdge_;
    OnFrameFn onFrame_;
    OnErrorFn onError_;

    uint64_t subId_ = 0;
    std::atomic<bool> running_{false};
    std::atomic<bool> needKeyframe_{true};
    std::thread workerThread_;

    std::mutex frameMu_;
    std::condition_variable frameCv_;
    RawFrame pendingFrame_;
    bool hasNewFrame_ = false;
    int initWidth_ = 1920;
    int initHeight_ = 1080;
};

} // namespace d2x
