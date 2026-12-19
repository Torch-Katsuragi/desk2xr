#include "video_encoder.hpp"
#include "config.hpp"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/log.h>
#include <libavutil/opt.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}
#include <algorithm>
#include <cmath>

namespace d2x {

namespace {
struct FfmpegEncoderState {
    const AVCodec* codec = nullptr;
    AVCodecContext* ctx = nullptr;
    SwsContext* sws = nullptr;
    AVFrame* yuvFrame = nullptr;
    AVPacket* pkt = nullptr;
    int srcW = 0;
    int srcH = 0;
    bool srcRgb = false;
    int dstW = 0;
    int dstH = 0;
    int64_t frameIdx = 0;

    ~FfmpegEncoderState() {
        reset();
    }

    void reset() {
        if (sws) { sws_freeContext(sws); sws = nullptr; }
        if (pkt) { av_packet_free(&pkt); pkt = nullptr; }
        if (yuvFrame) { av_frame_free(&yuvFrame); yuvFrame = nullptr; }
        if (ctx) { avcodec_free_context(&ctx); ctx = nullptr; }
        codec = nullptr;
    }

    bool open(bool useHevc, int dstWidth, int dstHeight, int fps, int bitrate) {
        reset();
        av_log_set_level(AV_LOG_FATAL);
        dstW = std::max(64, dstWidth & ~1);
        dstH = std::max(64, dstHeight & ~1);

        std::vector<const char*> candidates;
        if (useHevc) {
            candidates = {"hevc_nvenc", "libx265"};
        } else {
            candidates = {"h264_nvenc", "libx264"};
        }

        for (const char* name : candidates) {
            const AVCodec* c = avcodec_find_encoder_by_name(name);
            if (!c) continue;
            AVCodecContext* cctx = avcodec_alloc_context3(c);
            if (!cctx) continue;

            cctx->width = dstW;
            cctx->height = dstH;
            cctx->time_base = AVRational{1, std::max(15, fps)};
            cctx->framerate = AVRational{std::max(15, fps), 1};
            cctx->pix_fmt = AV_PIX_FMT_YUV420P;
            cctx->gop_size = std::max(15, fps) * 2;
            cctx->max_b_frames = 0;
            cctx->bit_rate = bitrate;
            cctx->rc_max_rate = bitrate;
            cctx->rc_buffer_size = std::max(500000, bitrate / 2);
            cctx->thread_count = std::clamp<int>(static_cast<int>(std::thread::hardware_concurrency()), 2, 4);
            cctx->thread_type = FF_THREAD_SLICE;

            std::string cname(name);
            if (cname == "libx264") {
                av_opt_set(cctx->priv_data, "preset", "ultrafast", 0);
                av_opt_set(cctx->priv_data, "tune", "zerolatency", 0);
                std::string params = "bframes=0:repeat-headers=1:annexb=1:scenecut=0:rc-lookahead=0:keyint=" + std::to_string(cctx->gop_size);
                av_opt_set(cctx->priv_data, "x264-params", params.c_str(), 0);
            } else if (cname == "libx265") {
                av_opt_set(cctx->priv_data, "preset", "ultrafast", 0);
                av_opt_set(cctx->priv_data, "tune", "zerolatency", 0);
                std::string params = "frame-threads=1:bframes=0:repeat-headers=1:scenecut=0:rc-lookahead=0:log-level=error:keyint=" + std::to_string(cctx->gop_size);
                av_opt_set(cctx->priv_data, "x265-params", params.c_str(), 0);
            } else if (cname.find("nvenc") != std::string::npos) {
                av_opt_set(cctx->priv_data, "preset", "p2", 0);
                av_opt_set(cctx->priv_data, "tune", "ull", 0);
                av_opt_set(cctx->priv_data, "zerolatency", "1", 0);
            }

            if (avcodec_open2(cctx, c, nullptr) >= 0) {
                codec = c;
                ctx = cctx;
                break;
            }
            avcodec_free_context(&cctx);
        }

        if (!ctx) return false;

        yuvFrame = av_frame_alloc();
        yuvFrame->format = AV_PIX_FMT_YUV420P;
        yuvFrame->width = dstW;
        yuvFrame->height = dstH;
        if (av_frame_get_buffer(yuvFrame, 32) < 0) {
            reset();
            return false;
        }
        pkt = av_packet_alloc();
        frameIdx = 0;
        return pkt != nullptr;
    }

    bool encodeRaw(const RawFrame& raw, bool forceIdr, int curBitrate, std::vector<EncodedVideoFrame>& outFrames, bool isHevc, uint64_t ptsUs) {
        if (!ctx || !yuvFrame || !pkt || raw.width <= 0 || raw.height <= 0 || raw.pixels.empty()) return false;

        if (ctx->bit_rate != curBitrate) {
            ctx->bit_rate = curBitrate;
            ctx->rc_max_rate = curBitrate;
        }

        AVPixelFormat inFmt = raw.isRgbOrder ? AV_PIX_FMT_RGBA : AV_PIX_FMT_BGRA;
        if (!sws || srcW != raw.width || srcH != raw.height || srcRgb != raw.isRgbOrder) {
            if (sws) sws_freeContext(sws);
            sws = sws_getContext(
                raw.width, raw.height, inFmt,
                dstW, dstH, AV_PIX_FMT_YUV420P,
                SWS_FAST_BILINEAR, nullptr, nullptr, nullptr
            );
            if (!sws) return false;
            srcW = raw.width;
            srcH = raw.height;
            srcRgb = raw.isRgbOrder;
        }

        if (av_frame_make_writable(yuvFrame) < 0) return false;
        const uint8_t* srcSlice[1] = { raw.pixels.data() };
        int srcStride[1] = { raw.stride };
        sws_scale(sws, srcSlice, srcStride, 0, raw.height, yuvFrame->data, yuvFrame->linesize);

        yuvFrame->pts = frameIdx++;
        yuvFrame->pict_type = forceIdr ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
        if (forceIdr) {
            yuvFrame->flags |= AV_FRAME_FLAG_KEY;
        } else {
            yuvFrame->flags &= ~AV_FRAME_FLAG_KEY;
        }

        if (avcodec_send_frame(ctx, yuvFrame) < 0) return false;

        while (avcodec_receive_packet(ctx, pkt) == 0) {
            bool isKey = (pkt->flags & AV_PKT_FLAG_KEY) != 0;
            EncodedVideoFrame ef;
            ef.width = dstW;
            ef.height = dstH;
            ef.ptsUs = ptsUs;
            ef.isKeyframe = isKey;
            ef.isHevc = isHevc;
            if (isKey && ctx->extradata && ctx->extradata_size >= 4 &&
                ctx->extradata[0] == 0 && ctx->extradata[1] == 0 &&
                (ctx->extradata[2] == 1 || (ctx->extradata[2] == 0 && ctx->extradata[3] == 1))) {
                ef.data.insert(ef.data.end(), ctx->extradata, ctx->extradata + ctx->extradata_size);
            }
            ef.data.insert(ef.data.end(), pkt->data, pkt->data + pkt->size);
            outFrames.push_back(std::move(ef));
            av_packet_unref(pkt);
        }
        return true;
    }
};
} // namespace

VideoStreamPipeline::VideoStreamPipeline(
    std::string monitorId, int fps, int bitrate, bool useHevc, int maxEdge,
    OnFrameFn onFrame, OnErrorFn onError
)
    : monitorId_(std::move(monitorId)),
      targetFps_(std::clamp(fps, 15, 120)),
      targetBitrate_(std::clamp(bitrate, 1500000, 120000000)),
      useHevc_(useHevc),
      maxEdge_(maxEdge),
      onFrame_(std::move(onFrame)),
      onError_(std::move(onError)) {}

VideoStreamPipeline::~VideoStreamPipeline() {
    stop();
}

void VideoStreamPipeline::forceKeyframe() {
    needKeyframe_.store(true);
    frameCv_.notify_one();
}

void VideoStreamPipeline::updateBitrate(int bps) {
    targetBitrate_.store(std::clamp(bps, 1500000, 120000000));
}

static std::pair<int, int> computeScaledDims(int w, int h, int maxEdge) {
    if (maxEdge >= 512 && std::max(w, h) > maxEdge) {
        double s = static_cast<double>(maxEdge) / std::max(w, h);
        w = static_cast<int>(std::round(w * s));
        h = static_cast<int>(std::round(h * s));
    }
    w = std::max(64, w & ~1);
    h = std::max(64, h & ~1);
    return {w, h};
}

bool VideoStreamPipeline::start(int* outWidth, int* outHeight) {
    if (running_.load()) return true;

    int capW = 0, capH = 0;
    subId_ = MutterDisplayManager::shared().subscribeMonitorFrames(
        monitorId_,
        [this](const RawFrame& f) {
            {
                std::lock_guard<std::mutex> lk(frameMu_);
                pendingFrame_ = f;
                hasNewFrame_ = true;
            }
            frameCv_.notify_one();
        },
        &capW,
        &capH
    );
    if (subId_ == 0) {
        if (onError_) onError_("Failed to subscribe to monitor PipeWire stream");
        return false;
    }

    auto [ew, eh] = computeScaledDims(capW > 0 ? capW : 1920, capH > 0 ? capH : 1080, maxEdge_);
    initWidth_ = ew;
    initHeight_ = eh;
    if (outWidth) *outWidth = ew;
    if (outHeight) *outHeight = eh;

    running_.store(true);
    needKeyframe_.store(true);
    workerThread_ = std::thread(&VideoStreamPipeline::workerLoop, this);
    return true;
}

void VideoStreamPipeline::stop() {
    bool was = running_.exchange(false);
    if (subId_ != 0) {
        MutterDisplayManager::shared().unsubscribeMonitorFrames(monitorId_, subId_);
        subId_ = 0;
    }
    frameCv_.notify_all();
    if (was && workerThread_.joinable()) {
        workerThread_.join();
    }
}

void VideoStreamPipeline::workerLoop() {
    FfmpegEncoderState enc;
    RawFrame lastFrame;
    uint64_t startUs = monotonicUs();
    int curEncW = 0, curEncH = 0;
    const uint64_t minIntervalUs = 1000000ULL / static_cast<uint64_t>(std::max(15, targetFps_));
    uint64_t lastEncodeUs = 0;

    while (running_.load()) {
        RawFrame workFrame;
        bool gotFrame = false;
        {
            std::unique_lock<std::mutex> lk(frameMu_);
            frameCv_.wait_for(lk, std::chrono::milliseconds(450), [this]() {
                return !running_.load() || hasNewFrame_ || needKeyframe_.load();
            });
            if (!running_.load()) break;
            if (hasNewFrame_) {
                workFrame = std::move(pendingFrame_);
                hasNewFrame_ = false;
                lastFrame = workFrame;
                gotFrame = true;
            } else if (!lastFrame.pixels.empty()) {
                // Static-screen keepalive P-frame (or IDR if requested)
                workFrame = lastFrame;
                gotFrame = true;
            }
        }
        if (!gotFrame || workFrame.pixels.empty()) continue;

        uint64_t nowUs = monotonicUs();
        if (!needKeyframe_.load() && lastEncodeUs != 0 && (nowUs - lastEncodeUs) < (minIntervalUs * 8 / 10)) {
            continue;
        }
        lastEncodeUs = nowUs;

        auto [ew, eh] = computeScaledDims(workFrame.width, workFrame.height, maxEdge_);
        if (!enc.ctx || ew != curEncW || eh != curEncH) {
            if (!enc.open(useHevc_, ew, eh, targetFps_, targetBitrate_.load())) {
                if (onError_) onError_("FFmpeg video encoder open failed");
                break;
            }
            curEncW = ew;
            curEncH = eh;
            needKeyframe_.store(true);
            HostLogger::shared().info(std::string("[encoder] Opened ") + enc.codec->name + " " + std::to_string(ew) + "x" + std::to_string(eh));
        }

        bool forceKey = needKeyframe_.exchange(false);
        std::vector<EncodedVideoFrame> packets;
        if (enc.encodeRaw(workFrame, forceKey, targetBitrate_.load(), packets, useHevc_, nowUs - startUs)) {
            for (const auto& p : packets) {
                if (!running_.load()) break;
                if (onFrame_) onFrame_(p);
            }
        }
    }
}

bool VideoStreamPipeline::selfTestEncode(bool hevc, std::string* encoderNameOut) {
    FfmpegEncoderState enc;
    if (!enc.open(hevc, 640, 360, 60, 4000000)) return false;
    if (encoderNameOut && enc.codec) *encoderNameOut = enc.codec->name;

    RawFrame dummy;
    dummy.width = 640;
    dummy.height = 360;
    dummy.stride = 640 * 4;
    dummy.pixels.resize(640 * 360 * 4, 0x42);

    std::vector<EncodedVideoFrame> out;
    for (int i = 0; i < 4; ++i) {
        if (!enc.encodeRaw(dummy, i == 0, 4000000, out, hevc, static_cast<uint64_t>(i * 16666))) return false;
    }
    return !out.empty() && out.front().isKeyframe && out.front().data.size() > 16;
}

const char* VideoStreamPipeline::recommendedCodec() {
    static const char* cached = []() -> const char* {
        av_log_set_level(AV_LOG_FATAL);
        if (const AVCodec* c = avcodec_find_encoder_by_name("hevc_nvenc")) {
            AVCodecContext* ctx = avcodec_alloc_context3(c);
            if (ctx) {
                ctx->width = 640;
                ctx->height = 360;
                ctx->time_base = AVRational{1, 60};
                ctx->framerate = AVRational{60, 1};
                ctx->pix_fmt = AV_PIX_FMT_YUV420P;
                bool ok = (avcodec_open2(ctx, c, nullptr) >= 0);
                avcodec_free_context(&ctx);
                if (ok) return "hevc";
            }
        }
        return "h264";
    }();
    return cached;
}

} // namespace d2x
