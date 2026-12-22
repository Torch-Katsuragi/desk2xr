#include "xr_media_hub_linux.hpp"
#include "config.hpp"
#include "watchdog.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
#include <jpeglib.h>
#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>
#include <spa/pod/builder.h>
#ifdef HAVE_PULSE
#include <pulse/simple.h>
#include <pulse/error.h>
#endif
}

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <sstream>

namespace d2x {

namespace {

constexpr uint32_t kKdv1Magic = 0x4B445631u;
constexpr uint16_t kKdvFlagKeyframe = 0x0001u;
constexpr uint16_t kKdvFlagStop = 0x0010u;
constexpr uint16_t kKdvFlagXrViewAudioPcm = 0x0400u;
constexpr uint16_t kKdvFlagXrViewLangUtf8 = 0x0800u;

#pragma pack(push, 1)
struct Kdv1WireHeader {
    uint32_t magic;
    uint16_t flags;
    uint16_t width;
    uint16_t height;
    uint16_t reserved;
    uint64_t ptsUs;
    uint32_t payloadLen;
};
#pragma pack(pop)
static_assert(sizeof(Kdv1WireHeader) == 24, "Kdv1WireHeader must be 24 bytes");

std::string toLowerCopy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimCopy(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string urlDecode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            unsigned int v = 0;
            std::sscanf(s.c_str() + i + 1, "%2x", &v);
            out.push_back(static_cast<char>(v));
            i += 2;
        } else if (s[i] == '+') {
            out.push_back(' ');
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

std::string getQueryParam(const std::string& target, const std::string& key) {
    size_t q = target.find('?');
    if (q == std::string::npos) return "";
    std::string qs = target.substr(q + 1);
    size_t start = 0;
    while (start < qs.size()) {
        size_t amp = qs.find('&', start);
        std::string pair = qs.substr(start, amp == std::string::npos ? std::string::npos : (amp - start));
        size_t eq = pair.find('=');
        if (eq != std::string::npos && pair.substr(0, eq) == key) {
            return urlDecode(pair.substr(eq + 1));
        }
        if (amp == std::string::npos) break;
        start = amp + 1;
    }
    return "";
}

std::string getHeaderVal(const std::string& hdrBlock, const std::string& keyLower) {
    size_t pos = 0;
    while (pos < hdrBlock.size()) {
        size_t end = hdrBlock.find("\r\n", pos);
        if (end == std::string::npos) end = hdrBlock.size();
        std::string line = hdrBlock.substr(pos, end - pos);
        size_t col = line.find(':');
        if (col != std::string::npos && toLowerCopy(trimCopy(line.substr(0, col))) == keyLower) {
            return trimCopy(line.substr(col + 1));
        }
        pos = end + 2;
    }
    return "";
}

std::string jsonEscapeLocal(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c >= 0x20) out.push_back(static_cast<char>(c));
    }
    return out;
}

int jsonGetIntLocal(const std::string& obj, const char* key, int defVal) {
    std::string needle = std::string("\"") + key + "\"";
    size_t p = obj.find(needle);
    if (p == std::string::npos) return defVal;
    p = obj.find(':', p + needle.size());
    if (p == std::string::npos) return defVal;
    ++p;
    while (p < obj.size() && std::isspace(static_cast<unsigned char>(obj[p]))) ++p;
    char* endp = nullptr;
    long v = std::strtol(obj.c_str() + p, &endp, 10);
    return (endp == obj.c_str() + p) ? defVal : static_cast<int>(v);
}

int jsonGetBoolLocal(const std::string& obj, const char* key, int defVal) {
    std::string needle = std::string("\"") + key + "\"";
    size_t p = obj.find(needle);
    if (p == std::string::npos) return defVal;
    p = obj.find(':', p + needle.size());
    if (p == std::string::npos) return defVal;
    ++p;
    while (p < obj.size() && std::isspace(static_cast<unsigned char>(obj[p]))) ++p;
    if (obj.compare(p, 4, "true") == 0) return 1;
    if (obj.compare(p, 5, "false") == 0) return 0;
    return defVal;
}

bool sendAllBytes(int fd, const void* data, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = ::send(fd, p + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool recvExactStopAware(int fd, void* outBuf, size_t len,
                        const std::atomic<bool>& stopA,
                        std::chrono::steady_clock::time_point& lastRx,
                        int idleTimeoutMs) {
    uint8_t* p = static_cast<uint8_t*>(outBuf);
    size_t got = 0;
    while (got < len) {
        if (stopA.load()) return false;
        if (idleTimeoutMs > 0) {
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - lastRx).count();
            if (elapsed >= idleTimeoutMs) return false;
        }
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        struct timeval tv{0, 150000};
        int rc = ::select(fd + 1, &rfds, nullptr, nullptr, &tv);
        if (rc == 0) continue;
        if (rc < 0) return false;
        ssize_t n = ::recv(fd, p + got, len - got, 0);
        if (n <= 0) return false;
        lastRx = std::chrono::steady_clock::now();
        got += static_cast<size_t>(n);
    }
    return true;
}

void sendHttpJson(int fd, int status, const char* reason, const std::string& json) {
    std::string hdr = "HTTP/1.1 " + std::to_string(status) + " " + reason + "\r\n"
                      "Content-Type: application/json; charset=utf-8\r\n"
                      "Content-Length: " + std::to_string(json.size()) + "\r\n"
                      "Connection: close\r\n\r\n";
    sendAllBytes(fd, hdr.data(), hdr.size());
    sendAllBytes(fd, json.data(), json.size());
}

void sendHttpBinary(int fd, const char* contentType, const void* data, size_t len) {
    std::string hdr = std::string("HTTP/1.1 200 OK\r\nContent-Type: ") + contentType + "\r\n"
                      "Content-Length: " + std::to_string(len) + "\r\n"
                      "Cache-Control: no-cache\r\nConnection: close\r\n\r\n";
    sendAllBytes(fd, hdr.data(), hdr.size());
    sendAllBytes(fd, data, len);
}

std::string runPactlCapture(const std::vector<std::string>& args, int* outRc = nullptr) {
    int pipefd[2]{-1, -1};
    if (::pipe(pipefd) != 0) {
        if (outRc) *outRc = -1;
        return "";
    }
    pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pipefd[0]);
        ::close(pipefd[1]);
        if (outRc) *outRc = -1;
        return "";
    }
    if (pid == 0) {
        ::close(pipefd[0]);
        ::dup2(pipefd[1], STDOUT_FILENO);
        ::close(pipefd[1]);
        int devNull = ::open("/dev/null", O_WRONLY);
        if (devNull >= 0) {
            ::dup2(devNull, STDERR_FILENO);
            if (devNull > 2) ::close(devNull);
        }
        std::vector<char*> argv;
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        ::execvp(argv[0], argv.data());
        _exit(127);
    }
    ::close(pipefd[1]);
    std::string out;
    char buf[256];
    ssize_t n;
    while ((n = ::read(pipefd[0], buf, sizeof(buf))) > 0) out.append(buf, static_cast<size_t>(n));
    ::close(pipefd[0]);
    int st = 0;
    ::waitpid(pid, &st, 0);
    if (outRc) *outRc = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) out.pop_back();
    return out;
}

// Lazy FFmpeg H.264 Annex-B decoder -> tightly packed NV12
class LinuxH264Decoder {
public:
    ~LinuxH264Decoder() { shutdown(); }

    bool init() {
        shutdown();
        const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_H264);
        if (!codec) return false;
        ctx_ = avcodec_alloc_context3(codec);
        if (!ctx_) return false;
        ctx_->thread_count = 2;
        ctx_->flags |= AV_CODEC_FLAG_LOW_DELAY;
        if (avcodec_open2(ctx_, codec, nullptr) < 0) {
            shutdown();
            return false;
        }
        pkt_ = av_packet_alloc();
        frame_ = av_frame_alloc();
        return (pkt_ && frame_);
    }

    void shutdown() {
        if (sws_) { sws_freeContext(sws_); sws_ = nullptr; }
        swsW_ = swsH_ = 0;
        swsFmt_ = AV_PIX_FMT_NONE;
        if (frame_) { av_frame_free(&frame_); frame_ = nullptr; }
        if (pkt_) { av_packet_free(&pkt_); pkt_ = nullptr; }
        if (ctx_) { avcodec_free_context(&ctx_); ctx_ = nullptr; }
    }

    bool isReady() const { return ctx_ != nullptr; }

    template <typename OnFrameFn>
    void decodeAu(const uint8_t* data, size_t len, OnFrameFn&& onFrame) {
        if (!ctx_ || !pkt_ || !frame_ || !data || len == 0) return;
        av_packet_unref(pkt_);
        if (av_new_packet(pkt_, static_cast<int>(len)) < 0) return;
        std::memcpy(pkt_->data, data, len);
        if (avcodec_send_packet(ctx_, pkt_) < 0) return;
        while (avcodec_receive_frame(ctx_, frame_) == 0) {
            const int w = frame_->width;
            const int h = frame_->height;
            if (w <= 0 || h <= 0) continue;
            desk2xr::Nv12Frame out;
            out.width = static_cast<uint32_t>(w);
            out.height = static_cast<uint32_t>(h);
            out.data.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 3u / 2u);
            if (!sws_ || swsW_ != w || swsH_ != h || swsFmt_ != static_cast<AVPixelFormat>(frame_->format)) {
                if (sws_) sws_freeContext(sws_);
                sws_ = sws_getContext(w, h, static_cast<AVPixelFormat>(frame_->format),
                                      w, h, AV_PIX_FMT_NV12, SWS_BILINEAR, nullptr, nullptr, nullptr);
                swsW_ = w;
                swsH_ = h;
                swsFmt_ = static_cast<AVPixelFormat>(frame_->format);
            }
            if (!sws_) continue;
            uint8_t* dst[4] = { out.data.data(), out.data.data() + static_cast<size_t>(w) * static_cast<size_t>(h), nullptr, nullptr };
            int dstStride[4] = { w, w, 0, 0 };
            sws_scale(sws_, frame_->data, frame_->linesize, 0, h, dst, dstStride);
            onFrame(out);
        }
    }

private:
    AVCodecContext* ctx_ = nullptr;
    AVPacket* pkt_ = nullptr;
    AVFrame* frame_ = nullptr;
    SwsContext* sws_ = nullptr;
    int swsW_ = 0;
    int swsH_ = 0;
    AVPixelFormat swsFmt_ = AV_PIX_FMT_NONE;
};

// Lazy FFmpeg AAC-LC encoder (48kHz stereo 160kbps -> raw AAC frames)
class LinuxAacEncoder {
public:
    ~LinuxAacEncoder() { shutdown(); }

    bool init(uint32_t sampleRate = 48000u, uint16_t channels = 2u, uint32_t bitrate = 160000u) {
        shutdown();
        const AVCodec* codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
        if (!codec) return false;
        ctx_ = avcodec_alloc_context3(codec);
        if (!ctx_) return false;
        ctx_->sample_rate = static_cast<int>(sampleRate);
        av_channel_layout_default(&ctx_->ch_layout, channels);
        ctx_->bit_rate = static_cast<int64_t>(bitrate);
        ctx_->sample_fmt = AV_SAMPLE_FMT_FLTP;
        ctx_->strict_std_compliance = FF_COMPLIANCE_EXPERIMENTAL;
        if (avcodec_open2(ctx_, codec, nullptr) < 0) {
            shutdown();
            return false;
        }
        frame_ = av_frame_alloc();
        pkt_ = av_packet_alloc();
        if (!frame_ || !pkt_) { shutdown(); return false; }
        frame_->nb_samples = ctx_->frame_size > 0 ? ctx_->frame_size : 1024;
        frame_->format = ctx_->sample_fmt;
        av_channel_layout_copy(&frame_->ch_layout, &ctx_->ch_layout);
        if (av_frame_get_buffer(frame_, 0) < 0) { shutdown(); return false; }

        sampleRate_ = sampleRate;
        channels_ = channels;
        if (ctx_->extradata && ctx_->extradata_size >= 2) {
            asc_.assign(ctx_->extradata, ctx_->extradata + ctx_->extradata_size);
        } else {
            asc_ = desk2xr_fmp4::Fmp4Muxer::buildDefaultAacLcAsc(sampleRate_, channels_);
        }
        pcmAccum_.clear();
        hasPts_ = false;
        return true;
    }

    void shutdown() {
        if (frame_) { av_frame_free(&frame_); frame_ = nullptr; }
        if (pkt_) { av_packet_free(&pkt_); pkt_ = nullptr; }
        if (ctx_) { avcodec_free_context(&ctx_); ctx_ = nullptr; }
        pcmAccum_.clear();
        hasPts_ = false;
    }

    bool isInitialized() const { return ctx_ != nullptr; }
    const std::vector<uint8_t>& asc() const { return asc_; }

    template <typename OnAacFn>
    void encodeBlock(const desk2xr::AudioBlock& block, OnAacFn&& onAac) {
        if (!ctx_ || !frame_ || !pkt_) return;
        if (!hasPts_) { accumPtsUs_ = block.host_us; hasPts_ = true; }
        pcmAccum_.insert(pcmAccum_.end(), block.pcm.begin(), block.pcm.end());
        const size_t nSamp = static_cast<size_t>(frame_->nb_samples);
        const size_t need = nSamp * channels_;
        const int64_t durUs = static_cast<int64_t>((nSamp * 1000000ULL) / sampleRate_);
        while (pcmAccum_.size() >= need) {
            if (av_frame_make_writable(frame_) < 0) break;
            float* l = reinterpret_cast<float*>(frame_->data[0]);
            float* r = (channels_ >= 2 && frame_->data[1]) ? reinterpret_cast<float*>(frame_->data[1]) : l;
            for (size_t i = 0; i < nSamp; ++i) {
                l[i] = static_cast<float>(pcmAccum_[i * channels_]) / 32768.0f;
                if (channels_ >= 2 && r != l) {
                    r[i] = static_cast<float>(pcmAccum_[i * channels_ + 1u]) / 32768.0f;
                }
            }
            frame_->pts = accumPtsUs_;
            if (avcodec_send_frame(ctx_, frame_) >= 0) {
                while (avcodec_receive_packet(ctx_, pkt_) == 0) {
                    desk2xr::AacFrame af;
                    af.raw_block = std::make_shared<const std::vector<uint8_t>>(pkt_->data, pkt_->data + pkt_->size);
                    af.asc = asc_;
                    af.host_us = accumPtsUs_;
                    af.sample_rate = sampleRate_;
                    af.channels = static_cast<uint8_t>(channels_);
                    av_packet_unref(pkt_);
                    onAac(af);
                }
            }
            pcmAccum_.erase(pcmAccum_.begin(), pcmAccum_.begin() + static_cast<std::ptrdiff_t>(need));
            accumPtsUs_ += durUs;
        }
    }

private:
    AVCodecContext* ctx_ = nullptr;
    AVFrame* frame_ = nullptr;
    AVPacket* pkt_ = nullptr;
    uint32_t sampleRate_ = 48000u;
    uint16_t channels_ = 2u;
    std::vector<uint8_t> asc_;
    std::vector<int16_t> pcmAccum_;
    bool hasPts_ = false;
    int64_t accumPtsUs_ = 0;
};

// Dedicated Broadcast Virtual Mic (separate from desk2xr_mic_bus; never changes OS defaults)
class BroadcastVirtualMicLinux {
public:
    ~BroadcastVirtualMicLinux() { shutdown(); }

    bool init() {
#ifdef HAVE_PULSE
        std::lock_guard<std::mutex> lk(mu_);
        if (ready_.load()) return true;
        std::string prevSink = runPactlCapture({"pactl", "get-default-sink"});
        std::string prevSrc = runPactlCapture({"pactl", "get-default-source"});

        int rc1 = 0;
        std::string busStr = runPactlCapture({
            "pactl", "load-module", "module-null-sink",
            "sink_name=desk2xr_broadcast_bus",
            "rate=48000", "channels=2",
            "sink_properties=device.description=Desk2XR_Broadcast_Bus"
        }, &rc1);
        busModId_ = (rc1 == 0) ? std::atoi(busStr.c_str()) : -1;
        if (busModId_ <= 0) return false;
        WatchdogClient::shared().addPulseModule(busModId_);

        if (!prevSink.empty() && prevSink != "desk2xr_broadcast_bus") {
            if (runPactlCapture({"pactl", "get-default-sink"}) == "desk2xr_broadcast_bus") {
                runPactlCapture({"pactl", "set-default-sink", prevSink});
            }
        }

        int rc2 = 0;
        std::string remapStr = runPactlCapture({
            "pactl", "load-module", "module-remap-source",
            "master=desk2xr_broadcast_bus.monitor",
            "source_name=desk2xr_broadcast_mic",
            "rate=48000", "channels=2",
            "source_properties=device.description=Desk2XR_Broadcast_Mic"
        }, &rc2);
        remapModId_ = (rc2 == 0) ? std::atoi(remapStr.c_str()) : -1;
        if (remapModId_ > 0) {
            WatchdogClient::shared().addPulseModule(remapModId_);
        }
        if (!prevSrc.empty() && prevSrc != "desk2xr_broadcast_mic") {
            if (runPactlCapture({"pactl", "get-default-source"}) == "desk2xr_broadcast_mic") {
                runPactlCapture({"pactl", "set-default-source", prevSrc});
            }
        }

        pa_sample_spec ss{};
        ss.format = PA_SAMPLE_S16LE;
        ss.rate = 48000;
        ss.channels = 2;
        pa_buffer_attr ba{};
        ba.maxlength = static_cast<uint32_t>(-1);
        ba.tlength = 7680;
        ba.prebuf = static_cast<uint32_t>(-1);
        ba.minreq = static_cast<uint32_t>(-1);
        int err = 0;
        pa_ = pa_simple_new(nullptr, "Desk2XRBroadcastMic", PA_STREAM_PLAYBACK,
                            "desk2xr_broadcast_bus", "Desk2XR Broadcast Mic",
                            &ss, nullptr, &ba, &err);
        if (!pa_) {
            unloadLocked();
            return false;
        }
        ready_.store(true);
        HostLogger::shared().info("[xr_hub] Dedicated Broadcast Mic 'desk2xr_broadcast_mic' ready");
        return true;
#else
        return false;
#endif
    }

    void writeBlock(const desk2xr::AudioBlock& blk) {
#ifdef HAVE_PULSE
        if (!ready_.load()) return;
        std::lock_guard<std::mutex> lk(mu_);
        if (!pa_) return;
        int err = 0;
        pa_simple_write(pa_, blk.pcm.data(), blk.pcm.size() * sizeof(int16_t), &err);
#else
        (void)blk;
#endif
    }

    void shutdown() {
        std::lock_guard<std::mutex> lk(mu_);
        ready_.store(false);
#ifdef HAVE_PULSE
        if (pa_) { pa_simple_free(pa_); pa_ = nullptr; }
#endif
        unloadLocked();
    }

    bool isReady() const { return ready_.load(); }

private:
    void unloadLocked() {
        if (remapModId_ > 0) {
            runPactlCapture({"pactl", "unload-module", std::to_string(remapModId_)});
            WatchdogClient::shared().removePulseModule(remapModId_);
            remapModId_ = -1;
        }
        if (busModId_ > 0) {
            runPactlCapture({"pactl", "unload-module", std::to_string(busModId_)});
            WatchdogClient::shared().removePulseModule(busModId_);
            busModId_ = -1;
        }
    }

    std::mutex mu_;
    std::atomic<bool> ready_{false};
    int busModId_ = -1;
    int remapModId_ = -1;
#ifdef HAVE_PULSE
    pa_simple* pa_ = nullptr;
#endif
};

// Optional PC Speaker monitor playback for screen-share audio
class PcSpeakerMonitorLinux {
public:
    ~PcSpeakerMonitorLinux() { setEnabled(false); }

    void setEnabled(bool en) {
        std::lock_guard<std::mutex> lk(mu_);
        if (en == enabled_.load()) return;
#ifdef HAVE_PULSE
        if (en) {
            pa_sample_spec ss{};
            ss.format = PA_SAMPLE_S16LE;
            ss.rate = 48000;
            ss.channels = 2;
            int err = 0;
            pa_ = pa_simple_new(nullptr, "Desk2XRXrViewMonitor", PA_STREAM_PLAYBACK,
                                nullptr, "AURA View Audio Monitor", &ss, nullptr, nullptr, &err);
            enabled_.store(pa_ != nullptr);
        } else {
            enabled_.store(false);
            if (pa_) { pa_simple_free(pa_); pa_ = nullptr; }
        }
#else
        enabled_.store(false);
#endif
    }

    void writeBlock(const desk2xr::AudioBlock& blk) {
#ifdef HAVE_PULSE
        if (!enabled_.load()) return;
        std::lock_guard<std::mutex> lk(mu_);
        if (!pa_) return;
        int err = 0;
        pa_simple_write(pa_, blk.pcm.data(), blk.pcm.size() * sizeof(int16_t), &err);
#else
        (void)blk;
#endif
    }

    bool isEnabled() const { return enabled_.load(); }

private:
    std::mutex mu_;
    std::atomic<bool> enabled_{false};
#ifdef HAVE_PULSE
    pa_simple* pa_ = nullptr;
#endif
};

// Rootless PipeWire Virtual Camera source ("Desk2XR AURA Camera", 1920x1080 RGBx letterboxed).
// Fails open safely when no PipeWire daemon is running (e.g., headless CI).
class PipeWireVirtualCamera {
public:
    static constexpr uint32_t kCamW = 1920u;
    static constexpr uint32_t kCamH = 1080u;

    ~PipeWireVirtualCamera() { stop(); }

    bool start() {
        std::lock_guard<std::mutex> lk(mu_);
        if (active_.load()) return true;
        if (!std::getenv("PIPEWIRE_REMOTE") && !std::getenv("XDG_RUNTIME_DIR")) {
            return false;
        }
        pw_init(nullptr, nullptr);
        loop_ = pw_thread_loop_new("desk2xr_vcam", nullptr);
        if (!loop_) return false;

        pw_thread_loop_lock(loop_);
        struct pw_properties* props = pw_properties_new(
            PW_KEY_MEDIA_TYPE, "Video",
            PW_KEY_MEDIA_CATEGORY, "Source",
            PW_KEY_MEDIA_ROLE, "Camera",
            PW_KEY_NODE_NAME, "desk2xr_aura_camera",
            PW_KEY_NODE_DESCRIPTION, "Desk2XR AURA Camera",
            nullptr
        );
        stream_ = pw_stream_new_simple(
            pw_thread_loop_get_loop(loop_),
            "Desk2XR AURA Camera",
            props,
            &kStreamEvents,
            this
        );
        if (!stream_) {
            pw_thread_loop_unlock(loop_);
            pw_thread_loop_destroy(loop_);
            loop_ = nullptr;
            return false;
        }

        uint8_t podBuf[512];
        struct spa_pod_builder b = SPA_POD_BUILDER_INIT(podBuf, sizeof(podBuf));
        struct spa_rectangle defSize = SPA_RECTANGLE(kCamW, kCamH);
        struct spa_fraction defRate = SPA_FRACTION(30, 1);
        const struct spa_pod* params[1];
        params[0] = static_cast<const struct spa_pod*>(spa_pod_builder_add_object(
            &b,
            SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat,
            SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
            SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
            SPA_FORMAT_VIDEO_format, SPA_POD_Id(SPA_VIDEO_FORMAT_RGBx),
            SPA_FORMAT_VIDEO_size, SPA_POD_Rectangle(&defSize),
            SPA_FORMAT_VIDEO_framerate, SPA_POD_Fraction(&defRate)
        ));

        int rc = pw_stream_connect(
            stream_,
            PW_DIRECTION_OUTPUT,
            PW_ID_ANY,
            static_cast<enum pw_stream_flags>(PW_STREAM_FLAG_DRIVER | PW_STREAM_FLAG_MAP_BUFFERS),
            params,
            1
        );
        if (rc < 0) {
            pw_stream_destroy(stream_);
            stream_ = nullptr;
            pw_thread_loop_unlock(loop_);
            pw_thread_loop_destroy(loop_);
            loop_ = nullptr;
            return false;
        }
        rgbxBuf_.assign(static_cast<size_t>(kCamW) * kCamH * 4u, 16u);
        if (pw_thread_loop_start(loop_) != 0) {
            pw_stream_destroy(stream_);
            stream_ = nullptr;
            pw_thread_loop_unlock(loop_);
            pw_thread_loop_destroy(loop_);
            loop_ = nullptr;
            return false;
        }
        pw_thread_loop_unlock(loop_);
        active_.store(true);
        HostLogger::shared().info("[xr_hub] PipeWire virtual camera 'Desk2XR AURA Camera' active (1920x1080 RGBx)");
        return true;
    }

    void publishNv12(const desk2xr::Nv12Frame& frame) {
        if (!active_.load() || frame.data.empty() || frame.width == 0 || frame.height == 0) return;
        std::lock_guard<std::mutex> fLk(frameMu_);
        if (rgbxBuf_.size() != static_cast<size_t>(kCamW) * kCamH * 4u) {
            rgbxBuf_.assign(static_cast<size_t>(kCamW) * kCamH * 4u, 16u);
        } else {
            std::memset(rgbxBuf_.data(), 16, rgbxBuf_.size());
        }
        const double sx = static_cast<double>(kCamW) / static_cast<double>(frame.width);
        const double sy = static_cast<double>(kCamH) / static_cast<double>(frame.height);
        const double sc = std::min(sx, sy);
        const int dw = std::max(2, static_cast<int>(frame.width * sc) & ~1);
        const int dh = std::max(2, static_cast<int>(frame.height * sc) & ~1);
        const int ox = (static_cast<int>(kCamW) - dw) / 2;
        const int oy = (static_cast<int>(kCamH) - dh) / 2;

        if (!sws_ || swsInW_ != static_cast<int>(frame.width) || swsInH_ != static_cast<int>(frame.height) ||
            swsOutW_ != dw || swsOutH_ != dh) {
            if (sws_) sws_freeContext(sws_);
            sws_ = sws_getContext(static_cast<int>(frame.width), static_cast<int>(frame.height), AV_PIX_FMT_NV12,
                                  dw, dh, AV_PIX_FMT_RGB0, SWS_BILINEAR, nullptr, nullptr, nullptr);
            swsInW_ = static_cast<int>(frame.width);
            swsInH_ = static_cast<int>(frame.height);
            swsOutW_ = dw;
            swsOutH_ = dh;
        }
        if (!sws_) return;
        const uint8_t* src[4] = {
            frame.data.data(),
            frame.data.data() + static_cast<size_t>(frame.width) * frame.height,
            nullptr, nullptr
        };
        int srcStride[4] = { static_cast<int>(frame.width), static_cast<int>(frame.width), 0, 0 };
        uint8_t* dst[4] = {
            rgbxBuf_.data() + (static_cast<size_t>(oy) * kCamW + ox) * 4u,
            nullptr, nullptr, nullptr
        };
        int dstStride[4] = { static_cast<int>(kCamW * 4u), 0, 0, 0 };
        sws_scale(sws_, src, srcStride, 0, static_cast<int>(frame.height), dst, dstStride);
    }

    void stop() {
        std::lock_guard<std::mutex> lk(mu_);
        active_.store(false);
        if (loop_) {
            pw_thread_loop_stop(loop_);
            if (stream_) { pw_stream_destroy(stream_); stream_ = nullptr; }
            pw_thread_loop_destroy(loop_);
            loop_ = nullptr;
        }
        std::lock_guard<std::mutex> fLk(frameMu_);
        if (sws_) { sws_freeContext(sws_); sws_ = nullptr; }
        swsInW_ = swsInH_ = swsOutW_ = swsOutH_ = 0;
    }

    bool isActive() const { return active_.load(); }

private:
    static void onProcess(void* userdata) {
        auto* self = static_cast<PipeWireVirtualCamera*>(userdata);
        if (!self->stream_) return;
        struct pw_buffer* b = pw_stream_dequeue_buffer(self->stream_);
        if (!b) return;
        struct spa_data* d = &b->buffer->datas[0];
        if (d->data && d->maxsize >= kCamW * kCamH * 4u) {
            std::lock_guard<std::mutex> fLk(self->frameMu_);
            const size_t bytes = static_cast<size_t>(kCamW) * kCamH * 4u;
            if (self->rgbxBuf_.size() == bytes) {
                std::memcpy(d->data, self->rgbxBuf_.data(), bytes);
            }
            d->chunk->offset = 0;
            d->chunk->stride = static_cast<int32_t>(kCamW * 4u);
            d->chunk->size = static_cast<uint32_t>(bytes);
        }
        pw_stream_queue_buffer(self->stream_, b);
    }

    static constexpr struct pw_stream_events kStreamEvents = {
        PW_VERSION_STREAM_EVENTS,
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
        onProcess,
        nullptr, nullptr, nullptr
    };

    std::mutex mu_;
    std::mutex frameMu_;
    std::atomic<bool> active_{false};
    struct pw_thread_loop* loop_ = nullptr;
    struct pw_stream* stream_ = nullptr;
    SwsContext* sws_ = nullptr;
    int swsInW_ = 0, swsInH_ = 0, swsOutW_ = 0, swsOutH_ = 0;
    std::vector<uint8_t> rgbxBuf_;
};

// Sink implementations
class SnapshotCacheSink : public desk2xr::IMediaSink {
public:
    uint8_t needs() const override { return desk2xr::IMediaSink::RawVideo; }
    desk2xr::IMediaSink::StartPolicy start_policy() const override { return desk2xr::IMediaSink::StartPolicy::FromCachedGop; }
    void on_reset(const desk2xr::StreamParams&) override {}
    void on_raw(const desk2xr::Nv12Frame& frame, int64_t, uint32_t) override {
        std::lock_guard<std::mutex> lk(mu_);
        latest_ = std::make_shared<desk2xr::Nv12Frame>(frame);
        ++seq_;
        cv_.notify_all();
    }
    std::shared_ptr<desk2xr::Nv12Frame> getLatest() {
        std::lock_guard<std::mutex> lk(mu_);
        return latest_;
    }
    std::shared_ptr<desk2xr::Nv12Frame> waitForFrame(uint64_t afterSeq, int timeoutMs) {
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait_for(lk, std::chrono::milliseconds(timeoutMs), [&]() { return seq_ > afterSeq && latest_; });
        return latest_;
    }
    uint64_t seq() {
        std::lock_guard<std::mutex> lk(mu_);
        return seq_;
    }
private:
    std::mutex mu_;
    std::condition_variable cv_;
    std::shared_ptr<desk2xr::Nv12Frame> latest_;
    uint64_t seq_ = 0;
};

class PipeWireVcamSink : public desk2xr::IMediaSink {
public:
    explicit PipeWireVcamSink(PipeWireVirtualCamera* cam) : cam_(cam) {}
    uint8_t needs() const override { return desk2xr::IMediaSink::RawVideo; }
    desk2xr::IMediaSink::StartPolicy start_policy() const override { return desk2xr::IMediaSink::StartPolicy::FromCachedGop; }
    void on_reset(const desk2xr::StreamParams&) override {}
    void on_raw(const desk2xr::Nv12Frame& frame, int64_t, uint32_t) override {
        if (cam_) cam_->publishNv12(frame);
    }
private:
    PipeWireVirtualCamera* cam_ = nullptr;
};

class MpegTsHttpSink : public desk2xr::IMediaSink {
public:
    MpegTsHttpSink(int fd, std::function<void()> onDead) : fd_(fd), onDead_(std::move(onDead)) {}
    uint8_t needs() const override { return desk2xr::IMediaSink::Encoded | desk2xr::IMediaSink::Aac; }
    desk2xr::IMediaSink::StartPolicy start_policy() const override { return desk2xr::IMediaSink::StartPolicy::NextIdr; }
    void on_reset(const desk2xr::StreamParams& sp) override {
        sps_ = sp.sps;
        pps_ = sp.pps;
    }
    void on_video(const desk2xr::EncodedVideo& ev) override {
        if (dead_.load() || !ev.annexb || ev.annexb->empty()) return;
        std::vector<uint8_t> sps, pps;
        bool hasIdr = false;
        desk2xr::extract_h264_nal_info(ev.annexb->data(), ev.annexb->size(), sps, pps, hasIdr);
        if (!sps.empty()) sps_ = std::move(sps);
        if (!pps.empty()) pps_ = std::move(pps);
        buf_.clear();
        mux_.mux_video_au(ev.annexb->data(), ev.annexb->size(), sps_, pps_, ev.host_us, ev.is_key || hasIdr, buf_);
        if (!buf_.empty() && !sendAllBytes(fd_, buf_.data(), buf_.size())) {
            dead_.store(true);
            if (onDead_) onDead_();
        }
    }
    void on_aac(const desk2xr::AacFrame& af) override {
        if (dead_.load()) return;
        buf_.clear();
        mux_.mux_aac_frame(af, buf_);
        if (!buf_.empty() && !sendAllBytes(fd_, buf_.data(), buf_.size())) {
            dead_.store(true);
            if (onDead_) onDead_();
        }
    }
private:
    int fd_ = -1;
    std::function<void()> onDead_;
    desk2xr::MpegTsMuxer mux_;
    std::vector<uint8_t> sps_;
    std::vector<uint8_t> pps_;
    std::vector<uint8_t> buf_;
    std::atomic<bool> dead_{false};
};

class WavHttpSink : public desk2xr::IMediaSink {
public:
    WavHttpSink(int fd, uint32_t rate, std::function<void()> onDead)
        : fd_(fd), rate_(rate), onDead_(std::move(onDead)) {}
    uint8_t needs() const override { return desk2xr::IMediaSink::Pcm; }
    desk2xr::IMediaSink::StartPolicy start_policy() const override { return desk2xr::IMediaSink::StartPolicy::FromCachedGop; }
    void on_reset(const desk2xr::StreamParams&) override {}
    void on_audio(const desk2xr::AudioBlock& blk) override {
        if (dead_.load()) return;
        bool ok = false;
        if (rate_ == 16000u) {
            int16_t mono[320]{};
            desk2xr::AudioMixerCore::downsample_48k_stereo_to_16k_mono(blk, mono);
            ok = sendAllBytes(fd_, mono, sizeof(mono));
        } else {
            ok = sendAllBytes(fd_, blk.pcm.data(), blk.pcm.size() * sizeof(int16_t));
        }
        if (!ok) {
            dead_.store(true);
            if (onDead_) onDead_();
        }
    }
private:
    int fd_ = -1;
    uint32_t rate_ = 48000u;
    std::function<void()> onDead_;
    std::atomic<bool> dead_{false};
};

PipeWireVirtualCamera gPipeWireCam;
BroadcastVirtualMicLinux gBroadcastMic;
PcSpeakerMonitorLinux gPcMonitor;

} // namespace

XrMediaHubLinux& XrMediaHubLinux::shared() {
    static XrMediaHubLinux inst;
    return inst;
}

XrMediaHubLinux::~XrMediaHubLinux() {
    stopActiveStream();
    stopMediaHttpServer();
}

std::string XrMediaHubLinux::makeDefaultRecordingPath() {
    const char* home = std::getenv("HOME");
    std::filesystem::path dir = (home && home[0]) ? (std::filesystem::path(home) / "Videos" / "Desk2XR")
                                                  : std::filesystem::path("/tmp/Desk2XR");
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::time_t now = std::time(nullptr);
    struct tm tmBuf{};
    localtime_r(&now, &tmBuf);
    char name[96];
    std::snprintf(name, sizeof(name), "Desk2XR_AURA_%04d%02d%02d_%02d%02d%02d.mp4",
                  tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
                  tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
    return (dir / name).string();
}

bool XrMediaHubLinux::verifyRequestSecurity(const std::string& headerBlock, uint16_t boundPort,
                                            int& outCode, std::string& outErr) {
    std::string hostHdr = toLowerCopy(getHeaderVal(headerBlock, "host"));
    std::string e1 = "127.0.0.1:" + std::to_string(boundPort);
    std::string e2 = "localhost:" + std::to_string(boundPort);
    if (hostHdr != e1 && hostHdr != e2) {
        outCode = 421;
        outErr = "invalid_host";
        return false;
    }
    std::string origin = toLowerCopy(getHeaderVal(headerBlock, "origin"));
    if (!origin.empty()) {
        std::string o1 = "http://127.0.0.1:" + std::to_string(boundPort);
        std::string o2 = "http://localhost:" + std::to_string(boundPort);
        if (origin != o1 && origin != o2) {
            outCode = 403;
            outErr = "browser_origin_forbidden";
            return false;
        }
    }
    std::string secFetch = toLowerCopy(getHeaderVal(headerBlock, "sec-fetch-site"));
    if (secFetch == "cross-site" || secFetch == "same-site") {
        outCode = 403;
        outErr = "browser_origin_forbidden";
        return false;
    }
    outCode = 200;
    return true;
}

bool XrMediaHubLinux::encodeNv12ToJpegLibjpeg(const desk2xr::Nv12Frame& frame, uint32_t maxEdge,
                                              int quality, std::vector<uint8_t>& outJpeg) {
    outJpeg.clear();
    if (frame.width < 2 || frame.height < 2 || frame.data.size() < static_cast<size_t>(frame.width) * frame.height * 3u / 2u) {
        return false;
    }
    uint32_t outW = frame.width;
    uint32_t outH = frame.height;
    const uint32_t longest = std::max(outW, outH);
    if (maxEdge >= 64 && longest > maxEdge) {
        double scale = static_cast<double>(maxEdge) / static_cast<double>(longest);
        outW = std::max<uint32_t>(16u, static_cast<uint32_t>(outW * scale) & ~1u);
        outH = std::max<uint32_t>(16u, static_cast<uint32_t>(outH * scale) & ~1u);
    }

    SwsContext* sws = sws_getContext(
        static_cast<int>(frame.width), static_cast<int>(frame.height), AV_PIX_FMT_NV12,
        static_cast<int>(outW), static_cast<int>(outH), AV_PIX_FMT_RGB24,
        SWS_BILINEAR, nullptr, nullptr, nullptr
    );
    if (!sws) return false;
    std::vector<uint8_t> rgb(static_cast<size_t>(outW) * outH * 3u);
    const uint8_t* src[4] = {
        frame.data.data(),
        frame.data.data() + static_cast<size_t>(frame.width) * frame.height,
        nullptr, nullptr
    };
    int srcStride[4] = { static_cast<int>(frame.width), static_cast<int>(frame.width), 0, 0 };
    uint8_t* dst[4] = { rgb.data(), nullptr, nullptr, nullptr };
    int dstStride[4] = { static_cast<int>(outW * 3u), 0, 0, 0 };
    sws_scale(sws, src, srcStride, 0, static_cast<int>(frame.height), dst, dstStride);
    sws_freeContext(sws);

    struct jpeg_compress_struct cinfo{};
    struct jpeg_error_mgr jerr{};
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);
    unsigned char* memBuf = nullptr;
    unsigned long memSize = 0;
    jpeg_mem_dest(&cinfo, &memBuf, &memSize);
    cinfo.image_width = outW;
    cinfo.image_height = outH;
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, std::clamp(quality, 20, 100), TRUE);
    jpeg_start_compress(&cinfo, TRUE);
    while (cinfo.next_scanline < cinfo.image_height) {
        JSAMPROW row = rgb.data() + static_cast<size_t>(cinfo.next_scanline) * outW * 3u;
        jpeg_write_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_compress(&cinfo);
    if (memBuf && memSize > 0) {
        outJpeg.assign(memBuf, memBuf + memSize);
    }
    if (memBuf) std::free(memBuf);
    jpeg_destroy_compress(&cinfo);
    return !outJpeg.empty();
}

bool XrMediaHubLinux::startMediaHttpServer(uint16_t preferredPort, bool allowFallback, bool enableDevices) {
    stopMediaHttpServer();
    if (enableDevices && preferredPort != 0u) {
        vcamActive_.store(gPipeWireCam.start());
        broadcastMicReady_.store(gBroadcastMic.init());
    }

    int ls = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls < 0) return false;
    int reuse = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    uint16_t boundPort = 0;
    if (preferredPort == 0u) {
        sockaddr_in sa{};
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        sa.sin_port = 0;
        if (::bind(ls, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) == 0 && ::listen(ls, 16) == 0) {
            socklen_t len = sizeof(sa);
            if (::getsockname(ls, reinterpret_cast<sockaddr*>(&sa), &len) == 0) boundPort = ntohs(sa.sin_port);
        }
    } else {
        uint16_t maxP = allowFallback ? static_cast<uint16_t>(preferredPort + 6u) : preferredPort;
        for (uint16_t p = preferredPort; p <= maxP; ++p) {
            sockaddr_in sa{};
            sa.sin_family = AF_INET;
            sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            sa.sin_port = htons(p);
            if (::bind(ls, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) == 0 && ::listen(ls, 16) == 0) {
                boundPort = p;
                break;
            }
        }
    }
    if (boundPort == 0u) {
        ::close(ls);
        HostLogger::shared().warn("[xr_hub] Failed to bind loopback media HTTP port");
        return false;
    }
    listenFd_.store(ls);
    mediaPort_.store(boundPort);
    httpStop_.store(false);
    httpThread_ = std::thread([this, ls]() { acceptLoop(ls); });
    HostLogger::shared().info("[xr_hub] Loopback media hub listening on http://127.0.0.1:" + std::to_string(boundPort));
    return true;
}

void XrMediaHubLinux::stopMediaHttpServer() {
    httpStop_.store(true);
    int ls = listenFd_.exchange(-1);
    if (ls >= 0) {
        ::shutdown(ls, SHUT_RDWR);
        ::close(ls);
    }
    if (httpThread_.joinable()) httpThread_.join();
    // Drain detached media HTTP clients (e.g. /audio.wav, /stream.ts) before destruction
    for (int i = 0; i < 250 && activeHttpClients_.load() > 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    mediaPort_.store(0u);
    stopGtkPreview();
    gPcMonitor.setEnabled(false);
    pcMonitorEnabled_.store(false);
    gBroadcastMic.shutdown();
    broadcastMicReady_.store(false);
    gPipeWireCam.stop();
    vcamActive_.store(false);
}

void XrMediaHubLinux::acceptLoop(int ls) {
    while (!httpStop_.load()) {
        sockaddr_in from{};
        socklen_t flen = sizeof(from);
        int cs = ::accept(ls, reinterpret_cast<sockaddr*>(&from), &flen);
        if (cs < 0) {
            if (httpStop_.load()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        activeHttpClients_.fetch_add(1);
        std::thread([this, cs]() {
            struct ClientCounterGuard {
                std::atomic<int>& c;
                ~ClientCounterGuard() { c.fetch_sub(1); }
            } guard{activeHttpClients_};
            handleMediaClient(cs);
        }).detach();
    }
}

void XrMediaHubLinux::acquireSnapshotLease() {
    snapshotLeaseUntilUs_.store(desk2xr::steady_now_us() + 3000000LL);
    std::lock_guard<std::mutex> lk(snapMu_);
    if (!snapSinkImpl_) {
        snapSinkImpl_ = std::make_shared<SnapshotCacheSink>();
    }
    if (!snapSinkHandle_) {
        snapSinkHandle_ = hub_.attach(std::static_pointer_cast<SnapshotCacheSink>(snapSinkImpl_));
    }
    notifyStatChanged();
}

void XrMediaHubLinux::maybeReleaseExpiredSnapshotLease() {
    int64_t until = snapshotLeaseUntilUs_.load();
    if (until > 0 && desk2xr::steady_now_us() > until && mjpegClients_.load() == 0) {
        std::lock_guard<std::mutex> lk(snapMu_);
        if (snapSinkHandle_) {
            snapSinkHandle_.reset();
            snapshotLeaseUntilUs_.store(0);
            notifyStatChanged();
        }
    }
}

void XrMediaHubLinux::notifyStatChanged() {
    statDirty_.store(true);
}

void XrMediaHubLinux::maybeSendStatLine(int fd, bool peerHasStat, std::mutex& sendMu, std::string& lastLine) {
    if (!peerHasStat || !statDirty_.exchange(false)) return;
    int rec = isRecording() ? 1 : 0;
    int live = (vcamActive_.load() || tsClients_.load() > 0) ? 1 : 0;
    int ai = (mjpegClients_.load() > 0 || wavClients_.load() > 0 ||
              snapshotLeaseUntilUs_.load() > desk2xr::steady_now_us()) ? 1 : 0;
    char buf[64];
    std::snprintf(buf, sizeof(buf), "STAT REC=%d LIVE=%d AI=%d BG=0\n", rec, live, ai);
    if (lastLine != buf) {
        lastLine = buf;
        std::lock_guard<std::mutex> lk(sendMu);
        sendAllBytes(fd, buf, std::strlen(buf));
    }
}

void XrMediaHubLinux::startRecordingInternal() {
    std::lock_guard<std::mutex> lk(recMu_);
    if (recArmed_ || recWriting_) return;
    recArmed_ = true;
    recWriting_ = false;
    recHasFirstPts_ = false;
    recStartTp_ = std::chrono::steady_clock::now();
    muxer_ = std::make_unique<desk2xr_fmp4::Fmp4Muxer>();
    recordingActive_.store(true);
    notifyStatChanged();
}

void XrMediaHubLinux::stopRecordingInternal(bool finalize) {
    std::lock_guard<std::mutex> lk(recMu_);
    if (muxer_) {
        std::string p = muxer_->path();
        uint64_t frames = muxer_->videoFrameCount();
        muxer_->close(finalize);
        if (finalize && frames > 0) {
            std::lock_guard<std::mutex> slk(stateMu_);
            lastSavedPath_ = p;
        }
        muxer_.reset();
    }
    recArmed_ = false;
    recWriting_ = false;
    recHasFirstPts_ = false;
    recordingActive_.store(false);
    notifyStatChanged();
}

std::string XrMediaHubLinux::buildStatusJson() const {
    auto sp = hub_.stream_params();
    std::string lang, micName, lastSaved;
    {
        std::lock_guard<std::mutex> lk(stateMu_);
        lang = uiLang_;
        micName = broadcastMicName_;
        lastSaved = lastSavedPath_;
    }
    std::ostringstream oss;
    oss << "{\"ok\":true,"
        << "\"active\":" << (streamActive_.load() ? "true" : "false") << ","
        << "\"gen\":" << sp.gen << ","
        << "\"width\":" << sp.width << ","
        << "\"height\":" << sp.height << ","
        << "\"fps\":" << measuredFps_.load() << ","
        << "\"recording\":" << (recordingActive_.load() ? "true" : "false") << ","
        << "\"last_saved_path\":\"" << jsonEscapeLocal(lastSaved) << "\","
        << "\"vcam_active\":" << (vcamActive_.load() ? "true" : "false") << ","
        << "\"broadcast_mic_ready\":" << (broadcastMicReady_.load() ? "true" : "false") << ","
        << "\"broadcast_mic_name\":\"" << jsonEscapeLocal(micName) << "\","
        << "\"pc_monitor\":" << (pcMonitorEnabled_.load() ? "true" : "false") << ","
        << "\"spout_active\":false,"
        << "\"ts_clients\":" << tsClients_.load() << ","
        << "\"mjpeg_clients\":" << mjpegClients_.load() << ","
        << "\"wav_clients\":" << wavClients_.load() << ","
        << "\"raw_consumers\":" << hub_.raw_video_consumers() << ","
        << "\"aac_consumers\":" << hub_.aac_consumers() << ","
        << "\"audio_mix_mode\":" << mixer_.mix_mode() << ","
        << "\"vol_aura_app\":" << mixer_.channel_volume(desk2xr::kAudioChAuraApp) << ","
        << "\"vol_aura_mic\":" << mixer_.channel_volume(desk2xr::kAudioChAuraMic) << ","
        << "\"vol_pc_audio\":" << mixer_.channel_volume(desk2xr::kAudioChPcAudio) << ","
        << "\"mute_aura_app\":" << (mixer_.channel_muted(desk2xr::kAudioChAuraApp) ? "true" : "false") << ","
        << "\"mute_aura_mic\":" << (mixer_.channel_muted(desk2xr::kAudioChAuraMic) ? "true" : "false") << ","
        << "\"mute_pc_audio\":" << (mixer_.channel_muted(desk2xr::kAudioChPcAudio) ? "true" : "false") << ","
        << "\"av_offset_ms\":" << mixer_.av_offset_ms() << ","
        << "\"ui_lang\":\"" << jsonEscapeLocal(lang) << "\","
        << "\"media_port\":" << mediaPort_.load() << "}";
    return oss.str();
}

void XrMediaHubLinux::handleMixerPost(int fd, const std::string& body) {
    int v = jsonGetIntLocal(body, "vol_aura_app", -1);
    if (v >= 0) mixer_.set_channel_volume(desk2xr::kAudioChAuraApp, std::clamp(v, 0, 200));
    v = jsonGetIntLocal(body, "vol_aura_mic", -1);
    if (v >= 0) mixer_.set_channel_volume(desk2xr::kAudioChAuraMic, std::clamp(v, 0, 200));
    v = jsonGetIntLocal(body, "vol_pc_audio", -1);
    if (v >= 0) mixer_.set_channel_volume(desk2xr::kAudioChPcAudio, std::clamp(v, 0, 200));

    int b = jsonGetBoolLocal(body, "mute_aura_app", -1);
    if (b >= 0) mixer_.set_channel_muted(desk2xr::kAudioChAuraApp, b == 1);
    b = jsonGetBoolLocal(body, "mute_aura_mic", -1);
    if (b >= 0) mixer_.set_channel_muted(desk2xr::kAudioChAuraMic, b == 1);
    b = jsonGetBoolLocal(body, "mute_pc_audio", -1);
    if (b >= 0) mixer_.set_channel_muted(desk2xr::kAudioChPcAudio, b == 1);

    if (body.find("\"av_offset_ms\"") != std::string::npos) {
        mixer_.set_av_offset_ms(std::clamp(jsonGetIntLocal(body, "av_offset_ms", 0), -500, 500));
    }
    b = jsonGetBoolLocal(body, "pc_monitor", -1);
    if (b >= 0) {
        gPcMonitor.setEnabled(b == 1);
        pcMonitorEnabled_.store(gPcMonitor.isEnabled());
    }
    int recFlag = jsonGetBoolLocal(body, "recording", -1);
    if (recFlag == 1) {
        startRecordingInternal();
    } else if (recFlag == 0) {
        stopRecordingInternal(true);
    }
    if (jsonGetBoolLocal(body, "record_toggle", 0) == 1) {
        if (isRecording()) stopRecordingInternal(true);
        else startRecordingInternal();
    }
    if (jsonGetBoolLocal(body, "stop", 0) == 1) {
        stopActiveStream();
    }
    sendHttpJson(fd, 200, "OK", buildStatusJson());
}

void XrMediaHubLinux::handleMediaClient(int fd) {
    struct Guard {
        int f;
        ~Guard() { if (f >= 0) ::close(f); }
    } g{fd};
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

    std::string raw;
    char buf[2048];
    size_t hdrEnd = std::string::npos;
    while (raw.size() < 16384u) {
        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) return;
        raw.append(buf, static_cast<size_t>(n));
        hdrEnd = raw.find("\r\n\r\n");
        if (hdrEnd != std::string::npos) break;
    }
    if (hdrEnd == std::string::npos) return;
    std::string hdrBlock = raw.substr(0, hdrEnd);
    std::string body = raw.substr(hdrEnd + 4);
    size_t firstEnd = hdrBlock.find("\r\n");
    std::istringstream iss(firstEnd == std::string::npos ? hdrBlock : hdrBlock.substr(0, firstEnd));
    std::string method, target;
    iss >> method >> target;

    int secCode = 200;
    std::string secErr;
    if (!verifyRequestSecurity(hdrBlock, mediaPort_.load(), secCode, secErr)) {
        sendHttpJson(fd, secCode, secCode == 421 ? "Misdirected Request" : "Forbidden",
                     "{\"ok\":false,\"error\":\"" + jsonEscapeLocal(secErr) + "\"}");
        return;
    }

    std::string path = target;
    size_t qp = path.find('?');
    if (qp != std::string::npos) path.resize(qp);

    if (method == "POST" && path == "/api/xr_view/mixer") {
        std::string ctLow = toLowerCopy(getHeaderVal(hdrBlock, "content-type"));
        if (ctLow.find("application/json") == std::string::npos) {
            sendHttpJson(fd, 415, "Unsupported Media Type", "{\"ok\":false,\"error\":\"json_content_type_required\"}");
            return;
        }
        int cl = std::atoi(getHeaderVal(hdrBlock, "content-length").c_str());
        if (cl > 0 && cl <= 16384) {
            while (static_cast<int>(body.size()) < cl) {
                ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
                if (n <= 0) break;
                body.append(buf, static_cast<size_t>(n));
            }
        }
        handleMixerPost(fd, body);
        return;
    }

    if (method != "GET") {
        sendHttpJson(fd, 405, "Method Not Allowed", "{\"ok\":false,\"error\":\"method_not_allowed\"}");
        return;
    }

    if (path == "/api/xr_view/status") {
        sendHttpJson(fd, 200, "OK", buildStatusJson());
        return;
    }

    if (path == "/api/xr_view/frame.jpg") {
        if (!streamActive_.load()) {
            sendHttpJson(fd, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"stream_inactive\"}");
            return;
        }
        uint32_t maxEdge = static_cast<uint32_t>(std::clamp(std::atoi(getQueryParam(target, "max_edge").c_str()), 0, 3840));
        if (maxEdge < 128) maxEdge = 1024;
        std::string qStr = getQueryParam(target, "q");
        if (qStr.empty()) qStr = getQueryParam(target, "quality");
        int quality = std::clamp(std::atoi(qStr.c_str()), 0, 100);
        if (quality < 20) quality = 80;
        acquireSnapshotLease();
        std::shared_ptr<SnapshotCacheSink> snap;
        {
            std::lock_guard<std::mutex> lk(snapMu_);
            snap = std::static_pointer_cast<SnapshotCacheSink>(snapSinkImpl_);
        }
        auto frame = snap ? snap->getLatest() : nullptr;
        if (!frame && snap) frame = snap->waitForFrame(0, 650);
        if (!frame) {
            sendHttpJson(fd, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"no_frame_yet\"}");
            return;
        }
        std::vector<uint8_t> jpg;
        if (!encodeNv12ToJpegLibjpeg(*frame, maxEdge, quality, jpg)) {
            sendHttpJson(fd, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"jpeg_encode_failed\"}");
            return;
        }
        sendHttpBinary(fd, "image/jpeg", jpg.data(), jpg.size());
        return;
    }

    if (path == "/api/xr_view/mjpeg") {
        if (mjpegClients_.load() >= 2u) {
            sendHttpJson(fd, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"too_many_clients\"}");
            return;
        }
        int fps = std::clamp(std::atoi(getQueryParam(target, "fps").c_str()), 1, 15);
        uint32_t maxEdge = static_cast<uint32_t>(std::clamp(std::atoi(getQueryParam(target, "max_edge").c_str()), 0, 1920));
        if (maxEdge < 128) maxEdge = 1024;
        std::string qStr = getQueryParam(target, "q");
        if (qStr.empty()) qStr = getQueryParam(target, "quality");
        int quality = std::clamp(std::atoi(qStr.c_str()), 0, 100);
        if (quality < 20) quality = 75;
        ++mjpegClients_;
        acquireSnapshotLease();
        const std::string hdr = "HTTP/1.1 200 OK\r\nContent-Type: multipart/x-mixed-replace; boundary=frame\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n";
        if (sendAllBytes(fd, hdr.data(), hdr.size())) {
            uint64_t lastSeq = 0;
            while (!httpStop_.load()) {
                std::shared_ptr<SnapshotCacheSink> snap;
                {
                    std::lock_guard<std::mutex> lk(snapMu_);
                    snap = std::static_pointer_cast<SnapshotCacheSink>(snapSinkImpl_);
                }
                auto frame = snap ? snap->waitForFrame(lastSeq, 1000) : nullptr;
                if (frame && snap) {
                    lastSeq = snap->seq();
                    std::vector<uint8_t> jpg;
                    if (encodeNv12ToJpegLibjpeg(*frame, maxEdge, quality, jpg)) {
                        std::string part = "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: " +
                                           std::to_string(jpg.size()) + "\r\n\r\n";
                        if (!sendAllBytes(fd, part.data(), part.size()) ||
                            !sendAllBytes(fd, jpg.data(), jpg.size()) ||
                            !sendAllBytes(fd, "\r\n", 2)) break;
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1000 / fps));
            }
        }
        --mjpegClients_;
        notifyStatChanged();
        return;
    }

    if (path == "/api/xr_view/audio.wav") {
        if (wavClients_.load() >= 2u) {
            sendHttpJson(fd, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"too_many_clients\"}");
            return;
        }
        uint32_t rate = (std::atoi(getQueryParam(target, "rate").c_str()) == 16000) ? 16000u : 48000u;
        uint16_t ch = (rate == 16000u) ? 1u : 2u;
        uint8_t wavHdr[44];
        desk2xr::AudioMixerCore::build_streaming_wav_header(rate, ch, wavHdr);
        const std::string httpHdr = "HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n";
        if (!sendAllBytes(fd, httpHdr.data(), httpHdr.size()) || !sendAllBytes(fd, wavHdr, sizeof(wavHdr))) return;
        ++wavClients_;
        notifyStatChanged();
        std::atomic<bool> dead{false};
        auto sink = std::make_shared<WavHttpSink>(fd, rate, [&]() { dead.store(true); });
        auto handle = hub_.attach(sink);
        // Pump silence ticks while stream is inactive so MCP audio_clip never stalls
        auto nextTick = std::chrono::steady_clock::now();
        std::vector<int16_t> silent(rate == 16000u ? 320u : 1920u, 0);
        while (!dead.load() && !httpStop_.load()) {
            nextTick += std::chrono::milliseconds(20);
            if (!streamActive_.load()) {
                if (!sendAllBytes(fd, silent.data(), silent.size() * sizeof(int16_t))) break;
            }
            auto now = std::chrono::steady_clock::now();
            if (nextTick > now) std::this_thread::sleep_until(nextTick);
            else nextTick = now;
        }
        handle.reset();
        --wavClients_;
        notifyStatChanged();
        return;
    }

    if (path == "/api/xr_view/stream.ts") {
        if (tsClients_.load() >= 4u) {
            sendHttpJson(fd, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"too_many_clients\"}");
            return;
        }
        const std::string hdr = "HTTP/1.1 200 OK\r\nContent-Type: video/mp2t\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n";
        if (!sendAllBytes(fd, hdr.data(), hdr.size())) return;
        ++tsClients_;
        notifyStatChanged();
        std::atomic<bool> dead{false};
        auto sink = std::make_shared<MpegTsHttpSink>(fd, [&]() { dead.store(true); });
        auto handle = hub_.attach(sink);
        while (!dead.load() && !httpStop_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        handle.reset();
        --tsClients_;
        notifyStatChanged();
        return;
    }

    sendHttpJson(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"not_found\"}");
}

void XrMediaHubLinux::pushLegacyMicPcm16(const uint8_t* monoPcm16, size_t len) {
    if (!streamActive_.load() || !monoPcm16 || len < 2) return;
    mixer_.push_legacy_mic_mono(reinterpret_cast<const int16_t*>(monoPcm16), len / 2u, desk2xr::steady_now_us());
}

void XrMediaHubLinux::stopActiveStream() {
    activeStreamStop_.store(true);
    std::lock_guard<std::mutex> lk(stateMu_);
    if (activeLeaseFd_ >= 0) {
        const char stopLine[] = "STOP\n";
        sendAllBytes(activeLeaseFd_, stopLine, sizeof(stopLine) - 1);
        ::shutdown(activeLeaseFd_, SHUT_RDWR);
    }
}

void XrMediaHubLinux::launchGtkPreviewIfAvailable() {
    if (!std::getenv("DISPLAY") && !std::getenv("WAYLAND_DISPLAY")) return;
    if (previewPid_ > 0) return;
    const uint16_t port = mediaPort_.load();
    if (port == 0) return;

    std::string py = R"PY(
import sys, json, urllib.request, threading
try:
    import gi
    gi.require_version('Gtk', '4.0')
    from gi.repository import Gtk, GLib, Gdk
except Exception:
    sys.exit(0)

PORT = int(sys.argv[1])
BASE = f"http://127.0.0.1:{PORT}"

def get_status():
    try:
        with urllib.request.urlopen(BASE + "/api/xr_view/status", timeout=0.6) as r:
            return json.loads(r.read().decode())
    except Exception:
        return None

def post_mixer(payload):
    try:
        req = urllib.request.Request(BASE + "/api/xr_view/mixer",
            data=json.dumps(payload).encode(),
            headers={"Content-Type": "application/json"}, method="POST")
        with urllib.request.urlopen(req, timeout=0.8) as r:
            return json.loads(r.read().decode())
    except Exception:
        return None

class PreviewApp(Gtk.Application):
    def __init__(self):
        super().__init__(application_id="com.k_root.desk2xr.xrview")
        self.win = None
        self.pic = None
        self.rec_btn = None
        self.mixer_box = None
        self.running = True

    def do_activate(self):
        self.win = Gtk.ApplicationWindow(application=self)
        self.win.set_title("Desk2XR AURA View")
        self.win.set_default_size(960, 620)
        root = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=4)
        self.win.set_child(root)

        bar = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=6)
        bar.set_margin_start(6); bar.set_margin_end(6); bar.set_margin_top(4)
        self.rec_btn = Gtk.Button(label="Record (F9)")
        self.rec_btn.connect("clicked", lambda *_: post_mixer({"record_toggle": True}))
        mix_btn = Gtk.Button(label="Audio Mixer")
        mix_btn.connect("clicked", lambda *_: self.mixer_box.set_visible(not self.mixer_box.get_visible()))
        hide_btn = Gtk.Button(label="Hide Preview")
        hide_btn.connect("clicked", lambda *_: self.win.close())
        stop_btn = Gtk.Button(label="Stop")
        stop_btn.connect("clicked", lambda *_: (post_mixer({"stop": True}), self.win.close()))
        for b in (self.rec_btn, mix_btn, hide_btn, stop_btn):
            bar.append(b)
        root.append(bar)

        self.mixer_box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=4)
        self.mixer_box.set_margin_start(8); self.mixer_box.set_margin_end(8)
        for label, vkey, mkey, mdef in [
            ("AURA App", "vol_aura_app", "mute_aura_app", False),
            ("AURA Mic", "vol_aura_mic", "mute_aura_mic", False),
            ("PC Sound", "vol_pc_audio", "mute_pc_audio", True),
        ]:
            row = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=8)
            chk = Gtk.CheckButton(label=label)
            chk.set_active(not mdef)
            sc = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, 0, 200, 5)
            sc.set_value(100); sc.set_hexpand(True)
            chk.connect("toggled", lambda w, k=mkey: post_mixer({k: not w.get_active()}))
            sc.connect("value-changed", lambda w, k=vkey: post_mixer({k: int(w.get_value())}))
            row.append(chk); row.append(sc)
            self.mixer_box.append(row)
        self.mixer_box.set_visible(False)
        root.append(self.mixer_box)

        self.pic = Gtk.Picture()
        self.pic.set_vexpand(True); self.pic.set_hexpand(True)
        root.append(self.pic)

        key_ctl = Gtk.EventControllerKey()
        def on_key(_c, kv, _kc, _st):
            if kv == Gdk.KEY_F9:
                post_mixer({"record_toggle": True}); return True
            if kv == Gdk.KEY_F11:
                if self.win.is_fullscreen(): self.win.unfullscreen()
                else: self.win.fullscreen()
                return True
            return False
        key_ctl.connect("key-pressed", on_key)
        self.win.add_controller(key_ctl)
        self.win.connect("close-request", lambda *_: setattr(self, "running", False) or False)
        self.win.present()

        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        import time
        while self.running:
            st = get_status()
            if not st or not st.get("active"):
                GLib.idle_add(self.quit)
                break
            GLib.idle_add(self.rec_btn.set_label, "Stop Rec (F9)" if st.get("recording") else "Record (F9)")
            try:
                with urllib.request.urlopen(BASE + "/api/xr_view/frame.jpg?max_edge=960&q=75", timeout=0.8) as r:
                    jpg = r.read()
                def apply_img(data=jpg):
                    try:
                        b = GLib.Bytes.new(data)
                        tex = Gdk.Texture.new_from_bytes(b)
                        self.pic.set_paintable(tex)
                    except Exception:
                        pass
                    return False
                GLib.idle_add(apply_img)
            except Exception:
                pass
            time.sleep(0.08)

app = PreviewApp()
app.run([])
)PY";

    pid_t pid = ::fork();
    if (pid == 0) {
        std::string portStr = std::to_string(port);
        int devNull = ::open("/dev/null", O_RDWR);
        if (devNull >= 0) {
            ::dup2(devNull, STDIN_FILENO);
            ::dup2(devNull, STDOUT_FILENO);
            ::dup2(devNull, STDERR_FILENO);
            if (devNull > 2) ::close(devNull);
        }
        const char* argv[] = {"python3", "-c", py.c_str(), portStr.c_str(), nullptr};
        ::execvp("python3", const_cast<char* const*>(argv));
        _exit(0);
    }
    if (pid > 0) previewPid_ = pid;
}

void XrMediaHubLinux::stopGtkPreview() {
    if (previewPid_ > 0) {
        ::kill(previewPid_, SIGTERM);
        int st = 0;
        ::waitpid(previewPid_, &st, WNOHANG);
        previewPid_ = -1;
    }
}

void XrMediaHubLinux::handlePushSession(int fd, const std::string& target, const std::string& headerBlock, const std::string& clientIp) {
    std::string mode = toLowerCopy(getQueryParam(target, "mode"));
    if (mode != "push") {
        sendHttpJson(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_mode\"}");
        return;
    }
    int rawW = std::atoi(getQueryParam(target, "w").c_str());
    int rawH = std::atoi(getQueryParam(target, "h").c_str());
    uint32_t width = static_cast<uint32_t>(std::clamp(rawW > 0 ? rawW : 1920, 640, 3840) & ~1);
    uint32_t height = static_cast<uint32_t>(std::clamp(rawH > 0 ? rawH : 1200, 360, 2400) & ~1);
    int fpsRaw = std::atoi(getQueryParam(target, "fps").c_str());
    uint32_t fps = (fpsRaw >= 15 && fpsRaw <= 72) ? static_cast<uint32_t>(fpsRaw) : 60u;
    std::string reqLang = getQueryParam(target, "lang");
    std::string caps = toLowerCopy(getHeaderVal(headerBlock, "x-desk2xr-xrview-client-caps"));
    bool peerHasStat = (caps.find("stat1") != std::string::npos);

    const std::string okHdr =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/octet-stream\r\n"
        "Cache-Control: no-cache\r\n"
        "X-Desk2XR-XrView-Mode: push\r\n"
        "X-Desk2XR-XrView-Caps: audio1,stat1,idr1,lang1\r\n\r\n";
    if (!sendAllBytes(fd, okHdr.data(), okHdr.size())) return;

    activeStreamStop_.store(false);
    uint32_t gen = ++genSeq_;
    {
        std::lock_guard<std::mutex> lk(stateMu_);
        activeLeaseFd_ = fd;
        if (!reqLang.empty()) uiLang_ = reqLang;
    }
    {
        std::lock_guard<std::mutex> lk(recMu_);
        recW_ = width;
        recH_ = height;
        recFps_ = fps;
    }

    desk2xr::StreamParams sp;
    sp.gen = gen;
    sp.width = width;
    sp.height = height;
    sp.fps = fps;
    hub_.reset_stream(sp);
    streamActive_.store(true);

    desk2xr::XrMediaHubCore::SinkHandle vcamHandle;
    if (gPipeWireCam.isActive()) {
        vcamHandle = hub_.attach(std::make_shared<PipeWireVcamSink>(&gPipeWireCam));
    }

    std::atomic<bool> localStop{false};
    std::mutex sendMu;
    std::string lastStat;

#ifdef HAVE_PULSE
    std::thread pcLoopbackThread([&]() {
        pa_sample_spec ss{};
        ss.format = PA_SAMPLE_S16LE;
        ss.rate = 48000;
        ss.channels = 2;
        std::string defSink = runPactlCapture({"pactl", "get-default-sink"});
        std::string monSrc = defSink.empty() ? "" : (defSink + ".monitor");
        if (monSrc.empty()) return;
        int err = 0;
        pa_simple* pa = pa_simple_new(nullptr, "Desk2XRXrViewLoopback", PA_STREAM_RECORD,
                                      monSrc.c_str(), "PC Audio Loopback", &ss, nullptr, nullptr, &err);
        if (!pa) return;
        std::vector<int16_t> buf(960 * 2);
        while (!localStop.load() && !activeStreamStop_.load()) {
            if (pa_simple_read(pa, buf.data(), buf.size() * sizeof(int16_t), &err) < 0) break;
            mixer_.push_pc_loopback_stereo(buf.data(), 960u, desk2xr::steady_now_us());
        }
        pa_simple_free(pa);
    });
#endif

    std::thread audioPump([&]() {
        LinuxAacEncoder aacEnc;
        auto nextTick = std::chrono::steady_clock::now();
        while (!localStop.load() && !activeStreamStop_.load()) {
            nextTick += std::chrono::milliseconds(20);
            int64_t nowUs = desk2xr::steady_now_us();
            desk2xr::AudioBlock blk;
            mixer_.pop_mixed_20ms(nowUs, blk);
            if (gBroadcastMic.isReady()) gBroadcastMic.writeBlock(blk);
            if (gPcMonitor.isEnabled()) gPcMonitor.writeBlock(blk);
            if (hub_.pcm_consumers() > 0u) hub_.publish_audio(blk);

            bool needAac = (hub_.aac_consumers() > 0u) || recordingActive_.load();
            if (needAac) {
                if (!aacEnc.isInitialized() && aacEnc.init(48000u, 2u, 160000u)) {
                    std::lock_guard<std::mutex> lk(recMu_);
                    recAsc_ = aacEnc.asc();
                }
                if (aacEnc.isInitialized()) {
                    aacEnc.encodeBlock(blk, [&](const desk2xr::AacFrame& af) {
                        hub_.publish_aac(af);
                        std::lock_guard<std::mutex> rlk(recMu_);
                        if (recWriting_ && muxer_ && af.raw_block) {
                            muxer_->writeAudioRawAac(af.raw_block->data(), af.raw_block->size(),
                                                     static_cast<uint64_t>(std::max<int64_t>(0, af.host_us)));
                        }
                    });
                }
            } else if (aacEnc.isInitialized()) {
                aacEnc.shutdown();
            }
            auto now = std::chrono::steady_clock::now();
            if (nextTick > now) std::this_thread::sleep_until(nextTick);
            else nextTick = now;
        }
    });

    bool headless = (getQueryParam(target, "headless") == "1") &&
                    (clientIp == "127.0.0.1" || clientIp == "::1");
    if (!headless) launchGtkPreviewIfAvailable();
    HostLogger::shared().info("[xr_view] START Linux hub push client=" + clientIp +
                              " " + std::to_string(width) + "x" + std::to_string(height));

    LinuxH264Decoder decoder;
    std::vector<uint8_t> payload;
    auto lastRx = std::chrono::steady_clock::now();
    auto fpsWin = lastRx;
    uint32_t fpsCount = 0;

    while (!localStop.load() && !activeStreamStop_.load() && !httpStop_.load()) {
        maybeSendStatLine(fd, peerHasStat, sendMu, lastStat);
        maybeReleaseExpiredSnapshotLease();
        Kdv1WireHeader hdr{};
        if (!recvExactStopAware(fd, &hdr, sizeof(hdr), activeStreamStop_, lastRx, 4500)) break;
        if (hdr.magic != kKdv1Magic) break;
        if ((hdr.flags & kKdvFlagStop) != 0 && hdr.payloadLen == 0) break;
        if (hdr.payloadLen == 0) continue;
        if (hdr.payloadLen > 4u * 1024u * 1024u) break;
        payload.resize(hdr.payloadLen);
        if (!recvExactStopAware(fd, payload.data(), payload.size(), activeStreamStop_, lastRx, 4500)) break;

        int64_t arrivalUs = desk2xr::steady_now_us();
        if ((hdr.flags & kKdvFlagXrViewLangUtf8) != 0) {
            if (!payload.empty() && payload.size() <= 32u) {
                std::lock_guard<std::mutex> lk(stateMu_);
                uiLang_.assign(reinterpret_cast<const char*>(payload.data()), payload.size());
            }
            continue;
        }
        if ((hdr.flags & kKdvFlagXrViewAudioPcm) != 0) {
            uint16_t ch = (hdr.height == 1u) ? 1u : 2u;
            size_t frames = payload.size() / (ch * sizeof(int16_t));
            if (frames > 0) {
                int64_t aUs = clockMapper_.map_same_domain_audio_pts(hdr.ptsUs, arrivalUs);
                mixer_.push_aura_unified_pcm(reinterpret_cast<const int16_t*>(payload.data()),
                                             frames, ch, hdr.reserved, aUs);
            }
            continue;
        }

        std::vector<uint8_t> sps, pps;
        bool hasIdr = false;
        desk2xr::extract_h264_nal_info(payload.data(), payload.size(), sps, pps, hasIdr);
        if (!sps.empty() || !pps.empty()) hub_.update_sps_pps(sps, pps);
        bool isKey = ((hdr.flags & kKdvFlagKeyframe) != 0) || hasIdr;
        int64_t hostUs = clockMapper_.map_video_pts(hdr.ptsUs, arrivalUs);

        desk2xr::EncodedVideo ev;
        ev.annexb = std::make_shared<const std::vector<uint8_t>>(payload.begin(), payload.end());
        ev.host_us = hostUs;
        ev.raw_pts_us = hdr.ptsUs;
        ev.is_key = isKey;
        ev.gen = gen;
        ev.width = hdr.width > 0 ? hdr.width : width;
        ev.height = hdr.height > 0 ? hdr.height : height;
        hub_.publish_video(ev);

        // Recording sink (fMP4)
        {
            std::lock_guard<std::mutex> rlk(recMu_);
            if (!sps.empty()) recSps_ = sps;
            if (!pps.empty()) recPps_ = pps;
            if (recArmed_ && !recWriting_ && isKey && !recSps_.empty() && !recPps_.empty() && muxer_) {
                std::string recPath = makeDefaultRecordingPath();
                bool wantAac = true;
                if (muxer_->open(recPath, ev.width, ev.height, recFps_, recSps_, recPps_,
                                 wantAac, 48000u, 2u, recAsc_)) {
                    recWriting_ = true;
                    recHasFirstPts_ = true;
                    recFirstPtsUs_ = hdr.ptsUs;
                    std::lock_guard<std::mutex> slk(stateMu_);
                    lastSavedPath_ = recPath;
                }
            }
            if (recWriting_ && muxer_) {
                uint64_t relPts = (recHasFirstPts_ && hdr.ptsUs >= recFirstPtsUs_) ? (hdr.ptsUs - recFirstPtsUs_) : 0;
                muxer_->writeVideoAnnexB(payload.data(), payload.size(), relPts, isKey);
            }
        }

        // Lazy H.264 decode for RawVideo consumers (snapshot/MJPEG/PipeWire vcam)
        if (hub_.raw_video_consumers() > 0u) {
            if (!decoder.isReady()) decoder.init();
            if (decoder.isReady()) {
                decoder.decodeAu(payload.data(), payload.size(), [&](const desk2xr::Nv12Frame& nf) {
                    hub_.publish_raw(std::make_shared<desk2xr::Nv12Frame>(nf), hostUs, gen);
                });
            }
        } else if (decoder.isReady()) {
            decoder.shutdown();
        }

        ++fpsCount;
        auto nowTp = std::chrono::steady_clock::now();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(nowTp - fpsWin).count();
        if (ms >= 1000) {
            measuredFps_.store(static_cast<uint32_t>((fpsCount * 1000ULL) / static_cast<uint64_t>(ms)));
            fpsCount = 0;
            fpsWin = nowTp;
        }
    }

    localStop.store(true);
    audioPump.join();
#ifdef HAVE_PULSE
    pcLoopbackThread.join();
#endif
    vcamHandle.reset();
    stopRecordingInternal(true);
    stopGtkPreview();
    streamActive_.store(false);
    measuredFps_.store(0);
    {
        std::lock_guard<std::mutex> lk(stateMu_);
        activeLeaseFd_ = -1;
    }
    HostLogger::shared().info("[xr_view] STOP Linux hub push client=" + clientIp);
}

} // namespace d2x
