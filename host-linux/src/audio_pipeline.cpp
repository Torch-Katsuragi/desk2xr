#include "audio_pipeline.hpp"
#include "config.hpp"
#ifdef HAVE_PULSE
#include <pulse/simple.h>
#include <pulse/error.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <chrono>

namespace d2x {

static std::string runShellCapture(const char* cmd) {
    FILE* pipe = ::popen(cmd, "r");
    if (!pipe) return "";
    char buf[256];
    std::string out;
    while (std::fgets(buf, sizeof(buf), pipe)) out += buf;
    ::pclose(pipe);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) out.pop_back();
    return out;
}

void SystemMuteGuard::muteIfNeeded() {
    std::string cur = runShellCapture("pactl get-sink-mute @DEFAULT_SINK@ 2>/dev/null");
    if (cur.find("no") != std::string::npos) {
        if (std::system("pactl set-sink-mute @DEFAULT_SINK@ 1 >/dev/null 2>&1") == 0) {
            didMute_ = true;
        }
    }
}

void SystemMuteGuard::restore() {
    if (didMute_) {
        int rc = std::system("pactl set-sink-mute @DEFAULT_SINK@ 0 >/dev/null 2>&1");
        (void)rc;
        didMute_ = false;
    }
}

AudioStreamPipeline::AudioStreamPipeline(OnPcmChunkFn onPcm, OnErrorFn onError)
    : onPcm_(std::move(onPcm)), onError_(std::move(onError)) {}

AudioStreamPipeline::~AudioStreamPipeline() {
    stop();
}

bool AudioStreamPipeline::start() {
#ifdef HAVE_PULSE
    if (running_.load()) return true;
    running_.store(true);
    thread_ = std::thread(&AudioStreamPipeline::captureLoop, this);
    return true;
#else
    return false;
#endif
}

void AudioStreamPipeline::stop() {
    bool was = running_.exchange(false);
    if (was && thread_.joinable()) {
        thread_.join();
    }
}

void AudioStreamPipeline::captureLoop() {
#ifdef HAVE_PULSE
    std::string defSink = runShellCapture("pactl get-default-sink 2>/dev/null");
    std::string monitorDev = defSink.empty() ? "@DEFAULT_MONITOR@" : (defSink + ".monitor");

    pa_sample_spec ss{};
    ss.format = PA_SAMPLE_S16LE;
    ss.rate = 48000;
    ss.channels = 2;

    pa_buffer_attr ba{};
    ba.maxlength = static_cast<uint32_t>(-1);
    ba.fragsize = 1920; // 10ms @ 48kHz stereo S16LE

    int err = 0;
    pa_simple* pa = pa_simple_new(
        nullptr, "Desk2XRHost", PA_STREAM_RECORD,
        monitorDev.c_str(), "System Audio Loopback",
        &ss, nullptr, &ba, &err
    );
    if (!pa) {
        pa = pa_simple_new(
            nullptr, "Desk2XRHost", PA_STREAM_RECORD,
            nullptr, "Audio Capture",
            &ss, nullptr, &ba, &err
        );
    }
    if (!pa) {
        HostLogger::shared().warn(std::string("[audio] PulseAudio monitor open failed: ") + pa_strerror(err));
        while (running_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        return;
    }

    std::vector<uint8_t> pcm(1920);
    while (running_.load()) {
        if (pa_simple_read(pa, pcm.data(), pcm.size(), &err) < 0) {
            break;
        }
        if (running_.load() && onPcm_) {
            onPcm_(pcm.data(), pcm.size());
        }
    }
    pa_simple_free(pa);
#endif
}

} // namespace d2x
