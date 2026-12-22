#pragma once

#include "media_core.hpp"
#include "fmp4_muxer.hpp"
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace d2x {

class XrMediaHubLinux {
public:
    static XrMediaHubLinux& shared();

    XrMediaHubLinux() = default;
    ~XrMediaHubLinux();

    bool startMediaHttpServer(uint16_t preferredPort = 49164u, bool allowFallback = true, bool enableDevices = true);
    void stopMediaHttpServer();

    void handlePushSession(int fd, const std::string& target, const std::string& headerBlock, const std::string& clientIp);
    void pushLegacyMicPcm16(const uint8_t* monoPcm16, size_t len);
    void stopActiveStream();

    uint16_t mediaPort() const { return mediaPort_.load(); }
    bool isStreamActive() const { return streamActive_.load(); }
    bool isRecording() const { return recordingActive_.load(); }
    bool isVcamActive() const { return vcamActive_.load(); }
    bool isBroadcastMicReady() const { return broadcastMicReady_.load(); }

    std::string buildStatusJson() const;

    // Test / helper accessors
    static bool encodeNv12ToJpegLibjpeg(const desk2xr::Nv12Frame& frame, uint32_t maxEdge, int quality, std::vector<uint8_t>& outJpeg);
    static bool verifyRequestSecurity(const std::string& headerBlock, uint16_t boundPort, int& outCode, std::string& outErr);
    static std::string makeDefaultRecordingPath();

private:
    void acceptLoop(int listenFd);
    void handleMediaClient(int fd);
    void handleMixerPost(int fd, const std::string& body);
    void notifyStatChanged();
    void maybeSendStatLine(int fd, bool peerHasStat, std::mutex& sendMu, std::string& lastLine);
    void acquireSnapshotLease();
    void maybeReleaseExpiredSnapshotLease();
    void startRecordingInternal();
    void stopRecordingInternal(bool finalize = true);
    void launchGtkPreviewIfAvailable();
    void stopGtkPreview();

    std::atomic<uint16_t> mediaPort_{0};
    std::atomic<int> listenFd_{-1};
    std::atomic<bool> httpStop_{true};
    std::atomic<int> activeHttpClients_{0};
    std::thread httpThread_;

    std::atomic<bool> streamActive_{false};
    std::atomic<bool> recordingActive_{false};
    std::atomic<bool> vcamActive_{false};
    std::atomic<bool> broadcastMicReady_{false};
    std::atomic<bool> pcMonitorEnabled_{false};
    std::atomic<bool> mixerOpen_{false};
    std::atomic<uint32_t> measuredFps_{0};
    std::atomic<uint32_t> tsClients_{0};
    std::atomic<uint32_t> mjpegClients_{0};
    std::atomic<uint32_t> wavClients_{0};
    std::atomic<uint32_t> genSeq_{0};
    std::atomic<int64_t> snapshotLeaseUntilUs_{0};
    std::atomic<bool> statDirty_{false};
    std::atomic<bool> activeStreamStop_{false};

    mutable std::mutex stateMu_;
    std::string uiLang_ = "en";
    std::string lastSavedPath_;
    std::string broadcastMicName_ = "Desk2XR Broadcast Mic";
    int activeLeaseFd_ = -1;
    pid_t previewPid_ = -1;

    desk2xr::ClockMapper clockMapper_;
    desk2xr::AudioMixerCore mixer_;
    desk2xr::XrMediaHubCore hub_;

    std::mutex snapMu_;
    std::shared_ptr<void> snapSinkImpl_;
    desk2xr::XrMediaHubCore::SinkHandle snapSinkHandle_;

    std::mutex recMu_;
    std::unique_ptr<desk2xr_fmp4::Fmp4Muxer> muxer_;
    std::vector<uint8_t> recSps_;
    std::vector<uint8_t> recPps_;
    std::vector<uint8_t> recAsc_;
    uint32_t recW_ = 1920;
    uint32_t recH_ = 1200;
    uint32_t recFps_ = 60;
    uint64_t recFirstPtsUs_ = 0;
    bool recArmed_ = false;
    bool recWriting_ = false;
    bool recHasFirstPts_ = false;
    std::chrono::steady_clock::time_point recStartTp_{};
};

} // namespace d2x
