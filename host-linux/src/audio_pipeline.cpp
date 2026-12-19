#include "audio_pipeline.hpp"
#include "config.hpp"
#include "watchdog.hpp"
#ifdef HAVE_PULSE
#include <pulse/simple.h>
#include <pulse/error.h>
#endif
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <chrono>
#include <cstdlib>
#include <sstream>

namespace d2x {

namespace {

std::string runExecCapture(const std::vector<std::string>& args, int* exitOut = nullptr) {
    if (args.empty()) return "";
    int pipefd[2]{-1, -1};
    if (::pipe2(pipefd, O_CLOEXEC) != 0) return "";
    pid_t pid = ::fork();
    if (pid == 0) {
        ::close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2) ::close(devnull);
        }
        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        ::execvp(argv[0], argv.data());
        _exit(127);
    }
    ::close(pipefd[1]);
    std::string out;
    if (pid > 0) {
        char buf[512];
        ssize_t n;
        while ((n = ::read(pipefd[0], buf, sizeof(buf))) > 0) out.append(buf, static_cast<size_t>(n));
        int status = 0;
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
        if (exitOut) *exitOut = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    } else if (exitOut) {
        *exitOut = -1;
    }
    ::close(pipefd[0]);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) out.pop_back();
    return out;
}

bool isVirtualOrNullSink(const std::string& name) {
    return name.empty() || name == "auto_null" || name.rfind("desk2xr_", 0) == 0;
}

void moveSinkInputsTo(const std::string& targetSink) {
    int rc = 0;
    std::string list = runExecCapture({"pactl", "list", "short", "sink-inputs"}, &rc);
    if (rc != 0 || list.empty()) return;
    std::istringstream iss(list);
    std::string line;
    while (std::getline(iss, line)) {
        std::istringstream ls(line);
        std::string idx;
        if (ls >> idx && !idx.empty()) {
            runExecCapture({"pactl", "move-sink-input", idx, targetSink});
        }
    }
}

} // namespace

std::string SystemAudioRedirectGuard::acquire(bool mutePc) {
    std::lock_guard<std::mutex> lk(mu_);
    std::string defSink = runExecCapture({"pactl", "get-default-sink"});
    active_ = true;

    if (!mutePc || isVirtualOrNullSink(defSink)) {
        return defSink.empty() ? "@DEFAULT_MONITOR@" : (defSink + ".monitor");
    }

    // Create a dedicated null sink so apps keep rendering unmuted audio into
    // desk2xr_audio_capture.monitor while the physical sink stays muted.
    int rc = 0;
    std::string modStr = runExecCapture({
        "pactl", "load-module", "module-null-sink",
        "sink_name=desk2xr_audio_capture",
        "sink_properties=device.description=Desk2XR_Audio_Redirect"
    }, &rc);
    int modId = (rc == 0) ? std::atoi(modStr.c_str()) : -1;
    if (modId > 0) {
        nullSinkModuleId_ = modId;
        savedDefaultSink_ = defSink;
        mutedPhysSink_ = defSink;
        didRedirect_ = true;
        WatchdogClient::shared().addPulseModule(modId);
        WatchdogClient::shared().setSavedDefaultSink(defSink);

        runExecCapture({"pactl", "set-default-sink", "desk2xr_audio_capture"});
        moveSinkInputsTo("desk2xr_audio_capture");

        std::string curMute = runExecCapture({"pactl", "get-sink-mute", defSink});
        if (curMute.find("no") != std::string::npos) {
            int mrc = 0;
            runExecCapture({"pactl", "set-sink-mute", defSink, "1"}, &mrc);
            if (mrc == 0) {
                didMutePhys_ = true;
                WatchdogClient::shared().setMutedSink(defSink);
            }
        }
        HostLogger::shared().info("[audio] Redirected default sink '" + defSink + "' -> desk2xr_audio_capture (pre-mute loopback)");
        return "desk2xr_audio_capture.monitor";
    }

    // Fallback: mute physical sink directly if module-null-sink failed
    std::string curMute = runExecCapture({"pactl", "get-sink-mute", defSink});
    if (curMute.find("no") != std::string::npos) {
        int mrc = 0;
        runExecCapture({"pactl", "set-sink-mute", defSink, "1"}, &mrc);
        if (mrc == 0) {
            didMutePhys_ = true;
            mutedPhysSink_ = defSink;
            WatchdogClient::shared().setMutedSink(defSink);
        }
    }
    return defSink + ".monitor";
}

void SystemAudioRedirectGuard::restore() {
    std::lock_guard<std::mutex> lk(mu_);
    if (!active_) return;
    active_ = false;

    if (didRedirect_ && !savedDefaultSink_.empty()) {
        runExecCapture({"pactl", "set-default-sink", savedDefaultSink_});
        moveSinkInputsTo(savedDefaultSink_);
        WatchdogClient::shared().setSavedDefaultSink("");
    }
    if (didMutePhys_ && !mutedPhysSink_.empty()) {
        runExecCapture({"pactl", "set-sink-mute", mutedPhysSink_, "0"});
        WatchdogClient::shared().setMutedSink("");
    }
    if (nullSinkModuleId_ > 0) {
        runExecCapture({"pactl", "unload-module", std::to_string(nullSinkModuleId_)});
        WatchdogClient::shared().removePulseModule(nullSinkModuleId_);
    }
    didRedirect_ = false;
    didMutePhys_ = false;
    nullSinkModuleId_ = -1;
    savedDefaultSink_.clear();
    mutedPhysSink_.clear();
}

AudioStreamPipeline::AudioStreamPipeline(std::string monitorSource, OnPcmChunkFn onPcm, OnErrorFn onError)
    : monitorSource_(std::move(monitorSource)), onPcm_(std::move(onPcm)), onError_(std::move(onError)) {}

AudioStreamPipeline::~AudioStreamPipeline() { stop(); }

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
    if (was && thread_.joinable()) thread_.join();
}

void AudioStreamPipeline::captureLoop() {
#ifdef HAVE_PULSE
    std::string monitorDev = monitorSource_.empty() ? "@DEFAULT_MONITOR@" : monitorSource_;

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
        while (running_.load()) std::this_thread::sleep_for(std::chrono::milliseconds(200));
        return;
    }

    std::vector<uint8_t> pcm(1920);
    while (running_.load()) {
        if (pa_simple_read(pa, pcm.data(), pcm.size(), &err) < 0) break;
        if (running_.load() && onPcm_) onPcm_(pcm.data(), pcm.size());
    }
    pa_simple_free(pa);
#endif
}

bool VirtualMicPipeline::start() {
#ifdef HAVE_PULSE
    std::lock_guard<std::mutex> lk(mu_);
    if (running_.load()) return true;

    int rc1 = 0;
    std::string busStr = runExecCapture({
        "pactl", "load-module", "module-null-sink",
        "sink_name=desk2xr_mic_bus",
        "rate=48000",
        "channels=1",
        "sink_properties=device.description=Desk2XR_Mic_Bus"
    }, &rc1);
    busModuleId_ = (rc1 == 0) ? std::atoi(busStr.c_str()) : -1;
    if (busModuleId_ <= 0) {
        HostLogger::shared().warn("[mic] Failed to load desk2xr_mic_bus null sink");
        return false;
    }
    WatchdogClient::shared().addPulseModule(busModuleId_);

    int rc2 = 0;
    std::string remapStr = runExecCapture({
        "pactl", "load-module", "module-remap-source",
        "master=desk2xr_mic_bus.monitor",
        "source_name=desk2xr_virtual_mic",
        "rate=48000",
        "channels=1",
        "source_properties=device.description=Desk2XR_Microphone"
    }, &rc2);
    remapModuleId_ = (rc2 == 0) ? std::atoi(remapStr.c_str()) : -1;
    if (remapModuleId_ > 0) {
        WatchdogClient::shared().addPulseModule(remapModuleId_);
    } else {
        HostLogger::shared().warn("[mic] module-remap-source failed; virtual mic bus monitor still usable");
    }

    pa_sample_spec ss{};
    ss.format = PA_SAMPLE_S16LE;
    ss.rate = 48000;
    ss.channels = 1;

    pa_buffer_attr ba{};
    ba.maxlength = static_cast<uint32_t>(-1);
    ba.tlength = 3840; // 40ms @ 48kHz mono S16LE
    ba.prebuf = static_cast<uint32_t>(-1);
    ba.minreq = static_cast<uint32_t>(-1);

    int err = 0;
    pa_simple* pa = pa_simple_new(
        nullptr, "Desk2XRHost", PA_STREAM_PLAYBACK,
        "desk2xr_mic_bus", "Desk2XR XR Microphone",
        &ss, nullptr, &ba, &err
    );
    if (!pa) {
        HostLogger::shared().warn(std::string("[mic] pa_simple_new playback failed: ") + pa_strerror(err));
        if (remapModuleId_ > 0) {
            runExecCapture({"pactl", "unload-module", std::to_string(remapModuleId_)});
            WatchdogClient::shared().removePulseModule(remapModuleId_);
            remapModuleId_ = -1;
        }
        runExecCapture({"pactl", "unload-module", std::to_string(busModuleId_)});
        WatchdogClient::shared().removePulseModule(busModuleId_);
        busModuleId_ = -1;
        return false;
    }

    paHandle_ = pa;
    running_.store(true);
    HostLogger::shared().info("[mic] Virtual microphone 'desk2xr_virtual_mic' active (48kHz mono S16LE)");
    return true;
#else
    return false;
#endif
}

void VirtualMicPipeline::writePcm(const uint8_t* monoPcm16, size_t len) {
#ifdef HAVE_PULSE
    if (!running_.load() || !monoPcm16 || len == 0) return;
    std::lock_guard<std::mutex> lk(mu_);
    if (!paHandle_) return;
    int err = 0;
    pa_simple_write(static_cast<pa_simple*>(paHandle_), monoPcm16, len, &err);
#endif
}

void VirtualMicPipeline::stop() {
    std::lock_guard<std::mutex> lk(mu_);
    bool was = running_.exchange(false);
#ifdef HAVE_PULSE
    if (paHandle_) {
        pa_simple_free(static_cast<pa_simple*>(paHandle_));
        paHandle_ = nullptr;
    }
#endif
    if (remapModuleId_ > 0) {
        runExecCapture({"pactl", "unload-module", std::to_string(remapModuleId_)});
        WatchdogClient::shared().removePulseModule(remapModuleId_);
        remapModuleId_ = -1;
    }
    if (busModuleId_ > 0) {
        runExecCapture({"pactl", "unload-module", std::to_string(busModuleId_)});
        WatchdogClient::shared().removePulseModule(busModuleId_);
        busModuleId_ = -1;
    }
    if (was) {
        HostLogger::shared().info("[mic] Virtual microphone stopped and unloaded");
    }
}

} // namespace d2x
