#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "media_core.hpp"
#include "wire_packets.hpp"
#include "net_http_io.hpp"
#include "audio.hpp"
#include "xr_audio_aac_win.hpp"
#include "xr_broadcast_audio_win.hpp"
#include "xr_jpeg_spout_win.hpp"
#include "xr_view_win.hpp"
#include "vcam_shared_win.hpp"
#include "vcam_host_win.hpp"
#include "logger_win.hpp"
#include "text_json_win.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

// Unified PC-side media hub for AURA -> PC reverse streaming:
//   - Windows 11 Virtual Camera ("Desk2XR AURA Camera") via Global\Desk2XRVcamShm_v1
//   - Dedicated Broadcast Virtual Microphone ("Desk2XR Broadcast Audio"), separate from Steam Streaming Microphone
//   - Auto-enabled Spout2 DX11 shared texture ("Desk2XR AURA View")
//   - Optional PC Speaker Monitor (for Discord/OBS window screen-share audio)
//   - Preview window decouple + 2-track H.264/AAC MP4 recorder
//   - Silent background localhost API (127.0.0.1:49164) for AI agents/scripts (token-free, Host/Origin guarded)
class XrMediaHubController {
public:
    static constexpr size_t kMaxTsClients = 4u;
    static constexpr size_t kMaxMjpegClients = 2u;
    static constexpr size_t kMaxWavClients = 2u;

    struct HubCallbacks {
        std::function<std::string()> getMediaToken;
        std::function<std::string()> rotateMediaToken;
        std::function<bool(const std::string& tok)> isPairedToken;
        std::function<void(const HostConfig& patch)> saveMediaPrefs;
        std::function<HostConfig()> getConfigSnapshot;
    };

    XrMediaHubController() = default;
    ~XrMediaHubController() {
        stop_all();
        stop_media_http_server();
    }

    void configure_callbacks(HubCallbacks cbs) {
        std::lock_guard<std::mutex> lk(m_cbMtx);
        m_cbs = std::move(cbs);
        auto cfg = m_cbs.getConfigSnapshot ? m_cbs.getConfigSnapshot() : HostConfig{};
        m_mixer.set_channel_volume(kAudioChAuraApp, cfg.xr_vol_aura_app);
        m_mixer.set_channel_volume(kAudioChAuraMic, cfg.xr_vol_aura_mic);
        m_mixer.set_channel_volume(kAudioChPcAudio, cfg.xr_vol_pc_audio);
        m_mixer.set_channel_muted(kAudioChAuraApp, cfg.xr_mute_aura_app);
        m_mixer.set_channel_muted(kAudioChAuraMic, cfg.xr_mute_aura_mic);
        m_mixer.set_channel_muted(kAudioChPcAudio, cfg.xr_mute_pc_audio);
        m_mixer.set_av_offset_ms(cfg.xr_av_offset_ms);
        m_mixerOpen.store(cfg.xr_mixer_open, std::memory_order_relaxed);
        set_current_ui_lang(resolve_host_lang(cfg.ui_lang));
    }

    bool start_media_http_server(uint16_t preferredPort = 49164u, bool allowFallback = true) {
        stop_media_http_server();

        // Start session virtual camera & dedicated broadcast virtual microphone (only on real server port, not ephemeral self-test port=0)
        if (preferredPort != 0u) {
            m_vcam.start();
            m_broadcastAudio.init_and_open();
        }

        SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (ls == INVALID_SOCKET) return false;
        int reuse = 1;
        setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

        uint16_t boundPort = 0;
        if (preferredPort == 0u) {
            sockaddr_in sa{};
            sa.sin_family = AF_INET;
            sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            sa.sin_port = 0;
            if (::bind(ls, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) == 0 && ::listen(ls, 16) == 0) {
                int len = sizeof(sa);
                if (getsockname(ls, reinterpret_cast<sockaddr*>(&sa), &len) == 0) {
                    boundPort = ntohs(sa.sin_port);
                }
            }
        } else {
            const uint16_t maxPort = allowFallback ? static_cast<uint16_t>(preferredPort + 6u) : preferredPort;
            for (uint16_t p = preferredPort; p <= maxPort; ++p) {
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
            closesocket(ls);
            DESK2XR_LOG_WARN("[xr_hub] Failed to bind loopback media HTTP listener");
            return false;
        }
        m_mediaSock.store(ls);
        m_mediaPort.store(boundPort);
        m_httpStop.store(false);
        m_httpThread = std::thread([this, ls]() { media_http_accept_loop(ls); });
        DESK2XR_LOG_INFO("[xr_hub] Loopback media hub listening on http://127.0.0.1:%u", boundPort);
        return true;
    }

    void stop_media_http_server() {
        m_httpStop.store(true);
        SOCKET ls = m_mediaSock.exchange(INVALID_SOCKET);
        if (ls != INVALID_SOCKET) {
            shutdown(ls, SD_BOTH);
            closesocket(ls);
        }
        if (m_httpThread.joinable()) {
            m_httpThread.join();
        }
        m_mediaPort.store(0u);
        m_pcMonitor.set_enabled(false);
        m_broadcastAudio.shutdown();
        m_vcam.stop();
    }

    uint16_t media_port() const { return m_mediaPort.load(); }
    bool is_stream_active() const { return m_streamActive.load(); }
    bool is_vcam_active() const { return m_vcam.is_active(); }
    bool is_broadcast_mic_ready() const { return m_broadcastAudio.is_ready(); }
    bool is_spout_active() const { return m_spout.is_active(); }
    bool is_recording() const { return m_recorder && m_recorder->is_active(); }

    std::string current_last_saved_path() const {
        std::lock_guard<std::mutex> lk(m_recPathMtx);
        return m_lastSavedPathUtf8;
    }

    void set_last_saved_path(const std::string& p) {
        std::lock_guard<std::mutex> lk(m_recPathMtx);
        m_lastSavedPathUtf8 = p;
    }

    void handle_mixer_post(SOCKET s, const std::string& body) {
        auto extractInt = [&](const char* key, bool& found) -> int {
            found = false;
            std::string needle = std::string("\"") + key + "\"";
            size_t p = body.find(needle);
            if (p == std::string::npos) return 0;
            p = body.find(':', p + needle.size());
            if (p == std::string::npos) return 0;
            ++p;
            while (p < body.size() && (body[p] == ' ' || body[p] == '\t' || body[p] == '\r' || body[p] == '\n')) ++p;
            char* endp = nullptr;
            long v = std::strtol(body.c_str() + p, &endp, 10);
            if (endp == body.c_str() + p) return 0;
            found = true;
            return static_cast<int>(v);
        };
        auto extractBool = [&](const char* key, bool& found) -> bool {
            found = false;
            std::string needle = std::string("\"") + key + "\"";
            size_t p = body.find(needle);
            if (p == std::string::npos) return false;
            p = body.find(':', p + needle.size());
            if (p == std::string::npos) return false;
            ++p;
            while (p < body.size() && (body[p] == ' ' || body[p] == '\t' || body[p] == '\r' || body[p] == '\n')) ++p;
            if (body.compare(p, 4, "true") == 0) { found = true; return true; }
            if (body.compare(p, 5, "false") == 0) { found = true; return false; }
            return false;
        };

        bool f = false;
        int v = extractInt("vol_aura_app", f);
        if (f) m_mixer.set_channel_volume(kAudioChAuraApp, std::clamp(v, 0, 200));
        v = extractInt("vol_aura_mic", f);
        if (f) m_mixer.set_channel_volume(kAudioChAuraMic, std::clamp(v, 0, 200));
        v = extractInt("vol_pc_audio", f);
        if (f) m_mixer.set_channel_volume(kAudioChPcAudio, std::clamp(v, 0, 200));

        bool b = extractBool("mute_aura_app", f);
        if (f) m_mixer.set_channel_muted(kAudioChAuraApp, b);
        b = extractBool("mute_aura_mic", f);
        if (f) m_mixer.set_channel_muted(kAudioChAuraMic, b);
        b = extractBool("mute_pc_audio", f);
        if (f) m_mixer.set_channel_muted(kAudioChPcAudio, b);

        v = extractInt("av_offset_ms", f);
        if (f) m_mixer.set_av_offset_ms(std::clamp(v, -100, 200));

        b = extractBool("pc_monitor", f);
        if (f) m_pcMonitor.set_enabled(b);

        bool recFlag = extractBool("recording", f);
        if (f) {
            std::lock_guard<std::mutex> lk(m_ctrlMtx);
            if (m_recorder) {
                if (recFlag) {
                    if (m_recorder->start_recording()) {
                        set_last_saved_path(wide_to_utf8(m_recorder->last_saved_path()));
                    }
                } else {
                    m_recorder->stop_recording();
                    set_last_saved_path(wide_to_utf8(m_recorder->last_saved_path()));
                }
                notify_stat_changed();
            }
        }
        send_http_json(s, 200, "OK", build_status_json());
    }

    std::string current_ui_lang() const {
        std::lock_guard<std::mutex> lk(m_langMtx);
        return m_streamUiLang;
    }

    void set_current_ui_lang(const std::string& lang) {
        std::lock_guard<std::mutex> lk(m_langMtx);
        m_streamUiLang = lang.empty() ? "en" : lang;
    }

    void show_preview_window() {
        std::lock_guard<std::mutex> lk(m_previewMtx);
        if (m_previewWin) {
            m_previewWin->show_window();
            sync_preview_sink_lease_locked();
        }
    }

    void stop_all() {
        {
            std::lock_guard<std::mutex> lk(m_ctrlMtx);
            if (m_activeStopFlag) {
                m_activeStopFlag->store(true);
            }
            if (m_activeLeaseSock != INVALID_SOCKET) {
                shutdown(m_activeLeaseSock, SD_BOTH);
            }
        }
        stop_vcam_sink();
        stop_spout();
        m_vcam.set_streaming(false);
    }

    // Direct accessors for unit tests
    XrMediaHubCore& hub_core() { return m_hub; }
    AudioMixerCore& mixer_core() { return m_mixer; }

    void set_channel_volume(size_t ch, int pct, bool persist) {
        if (ch >= kAudioChannelCount) return;
        const int clamped = std::clamp(pct, 0, 200);
        m_mixer.set_channel_volume(ch, clamped);
        if (persist) {
            save_pref_patch([ch, clamped](HostConfig& c) {
                if (ch == kAudioChAuraApp) c.xr_vol_aura_app = clamped;
                else if (ch == kAudioChAuraMic) c.xr_vol_aura_mic = clamped;
                else if (ch == kAudioChPcAudio) c.xr_vol_pc_audio = clamped;
            });
        }
    }

    void set_channel_muted(size_t ch, bool muted, bool persist = true) {
        if (ch >= kAudioChannelCount) return;
        m_mixer.set_channel_muted(ch, muted);
        const int legacyMode = m_mixer.mix_mode();
        if (persist) {
            save_pref_patch([ch, muted, legacyMode](HostConfig& c) {
                if (ch == kAudioChAuraApp) c.xr_mute_aura_app = muted;
                else if (ch == kAudioChAuraMic) c.xr_mute_aura_mic = muted;
                else if (ch == kAudioChPcAudio) c.xr_mute_pc_audio = muted;
                c.xr_audio_mix_mode = legacyMode;
            });
        }
    }

    void set_mixer_open(bool open) {
        m_mixerOpen.store(open, std::memory_order_relaxed);
        save_pref_patch([open](HostConfig& c) { c.xr_mixer_open = open; });
    }

    void set_audio_mix_mode(int mode) {
        m_mixer.set_mix_mode(mode);
        const bool mApp = m_mixer.channel_muted(kAudioChAuraApp);
        const bool mMic = m_mixer.channel_muted(kAudioChAuraMic);
        const bool mPc  = m_mixer.channel_muted(kAudioChPcAudio);
        save_pref_patch([mode, mApp, mMic, mPc](HostConfig& c) {
            c.xr_audio_mix_mode = std::clamp(mode, 0, 4);
            c.xr_mute_aura_app = mApp;
            c.xr_mute_aura_mic = mMic;
            c.xr_mute_pc_audio = mPc;
        });
    }

    void set_av_offset_ms(int ms) {
        m_mixer.set_av_offset_ms(ms);
        save_pref_patch([ms](HostConfig& c) { c.xr_av_offset_ms = std::clamp(ms, -100, 200); });
    }

    bool start_spout() {
        if (m_spout.is_active()) return true;
        if (!m_spout.start(Spout2SenderWin::kDefaultSenderName)) return false;
        auto sink = std::make_shared<SpoutSink>(&m_spout);
        m_spoutSinkHandle = m_hub.attach(sink);
        notify_stat_changed();
        return true;
    }

    void stop_spout() {
        m_spoutSinkHandle.reset();
        m_spout.stop();
        notify_stat_changed();
    }

    void start_vcam_sink() {
        if (!m_vcamSinkHandle) {
            m_vcamSinkHandle = m_hub.attach(std::make_shared<VcamSink>(&m_vcam));
        }
        m_vcam.set_streaming(true);
    }

    void stop_vcam_sink() {
        m_vcam.set_streaming(false);
        m_vcamSinkHandle.reset();
    }

    void handle_http_session(
        SOCKET clientSock,
        const std::string& target,
        const std::string& headerBlock,
        const std::string& clientIp,
        std::atomic<bool>& serverStop
    ) {
        const std::string mode = ascii_lower_copy(get_query_param(target, "mode"));
        const std::string capTag = ascii_lower_copy(get_query_param(target, "cap"));
        const std::string winStyle = ascii_lower_copy(get_query_param(target, "win"));
        const std::string reqLang = get_query_param(target, "lang");
        const std::string hostUiPref = [this]() {
            std::lock_guard<std::mutex> lk(m_cbMtx);
            return m_cbs.getConfigSnapshot ? m_cbs.getConfigSnapshot().ui_lang : std::string("auto");
        }();
        const std::string initialUiLang = normalize_xr_view_lang(reqLang, hostUiPref);
        const std::string wStr = get_query_param(target, "w");
        const std::string hStr = get_query_param(target, "h");
        const int rawW = wStr.empty() ? 1920 : std::atoi(wStr.c_str());
        const int rawH = hStr.empty() ? 1200 : std::atoi(hStr.c_str());
        const uint32_t width = static_cast<uint32_t>(std::clamp(rawW > 0 ? rawW : 1920, 640, 3840) & ~1);
        const uint32_t height = static_cast<uint32_t>(std::clamp(rawH > 0 ? rawH : 1200, 360, 2400) & ~1);
        const int fpsRaw = std::atoi(get_query_param(target, "fps").c_str());
        const uint32_t fps = (fpsRaw >= 15 && fpsRaw <= 72) ? static_cast<uint32_t>(fpsRaw) : 60u;
        const int brRaw = std::atoi(get_query_param(target, "bitrate").c_str());
        const uint32_t bitrate = (brRaw >= 2000000 && brRaw <= 40000000) ? static_cast<uint32_t>(brRaw) : 16000000u;
        const bool initialExcl = (get_query_param(target, "excl") == "1");
        const bool initialTopmost = (winStyle == "topmost");
        const bool initialFullscreen = (winStyle == "fullscreen");
        const bool headless = (get_query_param(target, "headless") == "1") &&
                              (clientIp == "127.0.0.1" || clientIp == "::1");

        const std::string clientCaps = ascii_lower_copy(extract_header_value(headerBlock, "x-desk2xr-xrview-client-caps"));
        const bool peerHasStat = (clientCaps.find("stat1") != std::string::npos);
        const bool peerHasIdr = (clientCaps.find("idr1") != std::string::npos);

        if (serverStop.load()) {
            send_http_json(clientSock, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"server_stopping\"}");
            return;
        }
        if (mode == "push") {
            set_current_ui_lang(initialUiLang);
            run_push_mode(clientSock, clientIp, width, height, fps, bitrate, capTag,
                          initialExcl, initialTopmost, initialFullscreen,
                          peerHasStat, peerHasIdr, initialUiLang, serverStop, headless);
            return;
        }
        send_http_json(clientSock, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_mode\"}");
    }

    // Security guard for background localhost AI/script endpoints:
    //   - Strictly checks Host header (DNS rebinding guard -> 421)
    //   - Strictly blocks cross-site browser requests (Origin / Sec-Fetch-Site -> 403)
    //   - Token-free for local tools (OBS/VLC/FFmpeg/Python/MCP) and direct localhost browser tab
    bool verify_media_request_security(
        const std::string& headerBlock,
        const std::string& /*target*/,
        uint16_t boundPort,
        int& outHttpCode,
        std::string& outErr
    ) const {
        std::string hostHdr = ascii_lower_copy(extract_header_value(headerBlock, "host"));
        const std::string expected1 = "127.0.0.1:" + std::to_string(boundPort);
        const std::string expected2 = "localhost:" + std::to_string(boundPort);
        if (hostHdr != expected1 && hostHdr != expected2) {
            outHttpCode = 421;
            outErr = "invalid_host";
            return false;
        }
        std::string originHdr = ascii_lower_copy(extract_header_value(headerBlock, "origin"));
        if (!originHdr.empty()) {
            const std::string o1 = "http://127.0.0.1:" + std::to_string(boundPort);
            const std::string o2 = "http://localhost:" + std::to_string(boundPort);
            if (originHdr != o1 && originHdr != o2) {
                outHttpCode = 403;
                outErr = "browser_origin_forbidden";
                return false;
            }
        }
        std::string secFetch = ascii_lower_copy(extract_header_value(headerBlock, "sec-fetch-site"));
        if (secFetch == "cross-site" || secFetch == "same-site") {
            outHttpCode = 403;
            outErr = "browser_origin_forbidden";
            return false;
        }
        outHttpCode = 200;
        return true;
    }

    std::string build_status_json() const {
        const auto sp = m_hub.stream_params();
        std::ostringstream oss;
        oss << "{\"ok\":true,"
            << "\"active\":" << (m_streamActive.load() ? "true" : "false") << ","
            << "\"gen\":" << sp.gen << ","
            << "\"width\":" << sp.width << ","
            << "\"height\":" << sp.height << ","
            << "\"fps\":" << m_measuredFps.load() << ","
            << "\"recording\":" << (is_recording() ? "true" : "false") << ","
            << "\"last_saved_path\":\"" << json_escape(current_last_saved_path()) << "\","
            << "\"vcam_active\":" << (m_vcam.is_active() ? "true" : "false") << ","
            << "\"broadcast_mic_ready\":" << (m_broadcastAudio.is_ready() ? "true" : "false") << ","
            << "\"broadcast_mic_name\":\"" << json_escape(wide_to_utf8(m_broadcastAudio.endpoint_label())) << "\","
            << "\"pc_monitor\":" << (m_pcMonitor.is_enabled() ? "true" : "false") << ","
            << "\"spout_active\":" << (m_spout.is_active() ? "true" : "false") << ","
            << "\"ts_clients\":" << m_tsClients.load() << ","
            << "\"mjpeg_clients\":" << m_mjpegClients.load() << ","
            << "\"wav_clients\":" << m_wavClients.load() << ","
            << "\"raw_consumers\":" << m_hub.raw_video_consumers() << ","
            << "\"aac_consumers\":" << m_hub.aac_consumers() << ","
            << "\"audio_mix_mode\":" << m_mixer.mix_mode() << ","
            << "\"vol_aura_app\":" << m_mixer.channel_volume(kAudioChAuraApp) << ","
            << "\"vol_aura_mic\":" << m_mixer.channel_volume(kAudioChAuraMic) << ","
            << "\"vol_pc_audio\":" << m_mixer.channel_volume(kAudioChPcAudio) << ","
            << "\"mute_aura_app\":" << (m_mixer.channel_muted(kAudioChAuraApp) ? "true" : "false") << ","
            << "\"mute_aura_mic\":" << (m_mixer.channel_muted(kAudioChAuraMic) ? "true" : "false") << ","
            << "\"mute_pc_audio\":" << (m_mixer.channel_muted(kAudioChPcAudio) ? "true" : "false") << ","
            << "\"av_offset_ms\":" << m_mixer.av_offset_ms() << ","
            << "\"ui_lang\":\"" << json_escape(current_ui_lang()) << "\","
            << "\"media_port\":" << m_mediaPort.load() << "}";
        return oss.str();
    }

private:
    class PreviewSink : public IMediaSink {
    public:
        explicit PreviewSink(XrViewWindow* win) : m_win(win) {}
        uint8_t needs() const override { return IMediaSink::RawVideo; }
        StartPolicy start_policy() const override { return StartPolicy::FromCachedGop; }
        void on_reset(const StreamParams&) override {}
        void on_raw(const Nv12Frame& frame, int64_t, uint32_t) override {
            if (!m_win) return;
            Nv12Frame copy = frame;
            m_win->present_nv12_frame(copy);
        }
    private:
        XrViewWindow* m_win = nullptr;
    };

    class VcamSink : public IMediaSink {
    public:
        explicit VcamSink(Desk2XRVirtualCameraHost* vcam) : m_vcam(vcam) {}
        uint8_t needs() const override { return IMediaSink::RawVideo; }
        StartPolicy start_policy() const override { return StartPolicy::FromCachedGop; }
        void on_reset(const StreamParams&) override {}
        void on_raw(const Nv12Frame& frame, int64_t, uint32_t) override {
            if (m_vcam && !frame.data.empty() && frame.width > 0 && frame.height > 0) {
                m_vcam->publish_nv12(frame.data.data(), frame.width, frame.height);
            }
        }
    private:
        Desk2XRVirtualCameraHost* m_vcam = nullptr;
    };

    class SpoutSink : public IMediaSink {
    public:
        explicit SpoutSink(Spout2SenderWin* sender) : m_sender(sender) {}
        uint8_t needs() const override { return IMediaSink::RawVideo; }
        StartPolicy start_policy() const override { return StartPolicy::FromCachedGop; }
        void on_reset(const StreamParams&) override {}
        void on_raw(const Nv12Frame& frame, int64_t, uint32_t) override {
            if (m_sender) m_sender->send_nv12(frame);
        }
    private:
        Spout2SenderWin* m_sender = nullptr;
    };

    class Mp4RecorderSink : public IMediaSink {
    public:
        explicit Mp4RecorderSink(XrViewMp4Recorder* rec) : m_rec(rec) {}
        uint8_t needs() const override { return IMediaSink::Encoded | IMediaSink::Aac; }
        StartPolicy start_policy() const override { return StartPolicy::FromCachedGop; }
        void on_reset(const StreamParams& params) override {
            if (m_rec) {
                m_rec->on_stream_reset(params.width, params.height, params.fps, params.bitrate,
                                       params.sps, params.pps);
            }
        }
        void on_video(const EncodedVideo& au) override {
            if (m_rec && au.annexb && !au.annexb->empty()) {
                m_rec->on_access_unit(au.annexb->data(), au.annexb->size(),
                                      static_cast<uint64_t>(std::max<int64_t>(0, au.host_us)), au.is_key);
            }
        }
        void on_aac(const AacFrame& af) override {
            if (m_rec) m_rec->on_aac_frame(af);
        }
    private:
        XrViewMp4Recorder* m_rec = nullptr;
    };

    class SnapshotCacheSink : public IMediaSink {
    public:
        uint8_t needs() const override { return IMediaSink::RawVideo; }
        StartPolicy start_policy() const override { return StartPolicy::FromCachedGop; }
        void on_reset(const StreamParams&) override {}
        void on_raw(const Nv12Frame& frame, int64_t hostUs, uint32_t) override {
            std::lock_guard<std::mutex> lk(mtx);
            latest = std::make_shared<Nv12Frame>(frame);
            latestHostUs = hostUs;
            ++seq;
            cv.notify_all();
        }
        std::shared_ptr<Nv12Frame> wait_for_frame(uint64_t minSeq, int timeoutMs) {
            std::unique_lock<std::mutex> lk(mtx);
            cv.wait_for(lk, std::chrono::milliseconds(timeoutMs), [&]() {
                return seq >= minSeq && latest != nullptr;
            });
            return latest;
        }
        std::shared_ptr<Nv12Frame> get_latest(uint64_t* outSeq = nullptr) {
            std::lock_guard<std::mutex> lk(mtx);
            if (outSeq) *outSeq = seq;
            return latest;
        }
        std::mutex mtx;
        std::condition_variable cv;
        std::shared_ptr<Nv12Frame> latest;
        int64_t latestHostUs = 0;
        uint64_t seq = 0;
    };

    class TsHttpSink : public IMediaSink {
    public:
        TsHttpSink(SOCKET sock, std::function<void()> onDisconnected)
            : m_sock(sock), m_onDisconnected(std::move(onDisconnected)) {}
        uint8_t needs() const override { return IMediaSink::Encoded | IMediaSink::Aac; }
        StartPolicy start_policy() const override { return StartPolicy::NextIdr; }
        void on_reset(const StreamParams& params) override {
            m_sps = params.sps;
            m_pps = params.pps;
            m_mux.emit_discontinuity();
        }
        void on_video(const EncodedVideo& au) override {
            if (m_dead.load() || !au.annexb || au.annexb->empty()) return;
            std::vector<uint8_t> sps, pps;
            bool hasIdr = false;
            if (au.is_key) {
                extract_h264_nal_info(au.annexb->data(), au.annexb->size(), sps, pps, hasIdr);
                if (!sps.empty()) m_sps = sps;
                if (!pps.empty()) m_pps = pps;
            }
            m_tsBuf.clear();
            m_mux.mux_video_au(au.annexb->data(), au.annexb->size(), m_sps, m_pps, au.host_us, au.is_key, m_tsBuf);
            if (!m_tsBuf.empty() && !send_all(m_sock, m_tsBuf.data(), m_tsBuf.size())) {
                m_dead.store(true);
                if (m_onDisconnected) m_onDisconnected();
            }
        }
        void on_aac(const AacFrame& af) override {
            if (m_dead.load()) return;
            m_tsBuf.clear();
            m_mux.mux_aac_frame(af, m_tsBuf);
            if (!m_tsBuf.empty() && !send_all(m_sock, m_tsBuf.data(), m_tsBuf.size())) {
                m_dead.store(true);
                if (m_onDisconnected) m_onDisconnected();
            }
        }
        bool is_dead() const { return m_dead.load(); }
    private:
        SOCKET m_sock = INVALID_SOCKET;
        std::function<void()> m_onDisconnected;
        MpegTsMuxer m_mux;
        std::vector<uint8_t> m_sps;
        std::vector<uint8_t> m_pps;
        std::vector<uint8_t> m_tsBuf;
        std::atomic<bool> m_dead{ false };
    };

    class WavHttpSink : public IMediaSink {
    public:
        WavHttpSink(SOCKET sock, uint32_t rate, std::function<void()> onDisconnected)
            : m_sock(sock), m_rate(rate), m_onDisconnected(std::move(onDisconnected)) {}
        uint8_t needs() const override { return IMediaSink::Pcm; }
        StartPolicy start_policy() const override { return StartPolicy::FromCachedGop; }
        void on_reset(const StreamParams&) override {}
        void on_audio(const AudioBlock& block) override {
            if (m_dead.load()) return;
            bool ok = false;
            if (m_rate == 16000u) {
                int16_t mono[320]{};
                AudioMixerCore::downsample_48k_stereo_to_16k_mono(block, mono);
                ok = send_all(m_sock, mono, sizeof(mono));
            } else {
                ok = send_all(m_sock, block.pcm.data(), block.pcm.size() * sizeof(int16_t));
            }
            if (!ok) {
                m_dead.store(true);
                if (m_onDisconnected) m_onDisconnected();
            }
        }
        bool is_dead() const { return m_dead.load(); }
    private:
        SOCKET m_sock = INVALID_SOCKET;
        uint32_t m_rate = 48000u;
        std::function<void()> m_onDisconnected;
        std::atomic<bool> m_dead{ false };
    };

    static bool recv_exact_stop_aware(
        SOCKET s,
        void* outBuf,
        size_t len,
        const std::atomic<bool>& stopA,
        const std::atomic<bool>& stopB,
        std::chrono::steady_clock::time_point& lastRx,
        int idleTimeoutMs
    ) {
        char* p = static_cast<char*>(outBuf);
        size_t got = 0;
        while (got < len) {
            if (stopA.load() || stopB.load()) return false;
            if (idleTimeoutMs > 0) {
                const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - lastRx).count();
                if (elapsedMs >= idleTimeoutMs) return false;
            }
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(s, &rfds);
            TIMEVAL tv{ 0, 150000 };
            int rc = select(0, &rfds, nullptr, nullptr, &tv);
            if (rc == 0) continue;
            if (rc < 0) return false;
            int n = recv(s, p + got, static_cast<int>(len - got), 0);
            if (n <= 0) return false;
            lastRx = std::chrono::steady_clock::now();
            got += static_cast<size_t>(n);
        }
        return true;
    }

    bool should_hide_on_close() const {
        return is_recording() || m_vcam.is_active() || m_spout.is_active() ||
               m_tsClients.load() > 0 || m_mjpegClients.load() > 0 || m_wavClients.load() > 0;
    }

    void save_pref_patch(const std::function<void(HostConfig&)>& fn) {
        HostConfig cfg;
        std::function<void(const HostConfig&)> saveFn;
        {
            std::lock_guard<std::mutex> lk(m_cbMtx);
            if (m_cbs.getConfigSnapshot) cfg = m_cbs.getConfigSnapshot();
            saveFn = m_cbs.saveMediaPrefs;
        }
        fn(cfg);
        if (saveFn) saveFn(cfg);
    }

    void sync_preview_sink_lease_locked() {
        if (!m_previewWin) {
            m_previewSinkHandle.reset();
            return;
        }
        const bool vis = m_previewWin->is_visible_for_render();
        if (vis && !m_previewSinkHandle) {
            m_previewSinkHandle = m_hub.attach(std::make_shared<PreviewSink>(m_previewWin));
        } else if (!vis && m_previewSinkHandle) {
            m_previewSinkHandle.reset();
        }
    }

    void acquire_snapshot_lease() {
        m_snapshotLeaseUntilUs.store(steady_now_us() + 3000000LL, std::memory_order_relaxed);
        std::lock_guard<std::mutex> lk(m_snapMtx);
        if (!m_snapSink) {
            m_snapSink = std::make_shared<SnapshotCacheSink>();
        }
        if (!m_snapSinkHandle) {
            m_snapSinkHandle = m_hub.attach(m_snapSink);
        }
        notify_stat_changed();
    }

    void maybe_release_expired_snapshot_lease() {
        const int64_t until = m_snapshotLeaseUntilUs.load(std::memory_order_relaxed);
        if (until > 0 && steady_now_us() > until && m_mjpegClients.load() == 0) {
            std::lock_guard<std::mutex> lk(m_snapMtx);
            if (m_snapSinkHandle) {
                m_snapSinkHandle.reset();
                m_snapshotLeaseUntilUs.store(0, std::memory_order_relaxed);
                notify_stat_changed();
            }
        }
    }

    void send_reverse_line(const std::string& line) {
        std::lock_guard<std::mutex> lk(m_ctrlMtx);
        if (m_activeLeaseSock == INVALID_SOCKET) return;
        send_all(m_activeLeaseSock, line.data(), line.size());
    }

    void notify_stat_changed() {
        m_statDirty.store(true, std::memory_order_relaxed);
    }

    void maybe_send_stat_line(bool peerHasStat) {
        if (!peerHasStat) return;
        if (!m_statDirty.exchange(false, std::memory_order_relaxed)) return;
        const int rec = is_recording() ? 1 : 0;
        const int live = (m_vcam.is_active() || m_tsClients.load() > 0 || m_spout.is_active()) ? 1 : 0;
        const int ai = (m_mjpegClients.load() > 0 || m_wavClients.load() > 0 ||
                        m_snapshotLeaseUntilUs.load(std::memory_order_relaxed) > steady_now_us()) ? 1 : 0;
        bool bg = false;
        {
            std::lock_guard<std::mutex> lk(m_previewMtx);
            bg = (m_previewWin && !m_previewWin->is_visible_for_render());
        }
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "STAT REC=%d LIVE=%d AI=%d BG=%d\n", rec, live, ai, bg ? 1 : 0);
        if (std::strcmp(buf, m_lastStatLine.c_str()) != 0) {
            m_lastStatLine = buf;
            send_reverse_line(buf);
        }
    }

    void show_output_popup_menu(HWND hwnd) {
        const bool ja = (current_ui_lang() == "ja");
        HMENU pop = CreatePopupMenu();
        HMENU mixSub = CreatePopupMenu();
        if (!pop || !mixSub) {
            if (pop) DestroyMenu(pop);
            if (mixSub) DestroyMenu(mixSub);
            return;
        }

        enum {
            CMD_STATUS_VCAM = 5201,
            CMD_STATUS_MIC,
            CMD_TOGGLE_SPOUT,
            CMD_TOGGLE_PC_MON,
            CMD_MIX_0, CMD_MIX_1, CMD_MIX_2, CMD_MIX_3, CMD_MIX_4,
            CMD_OFF_M50, CMD_OFF_0, CMD_OFF_40, CMD_OFF_80, CMD_OFF_120,
            CMD_HIDE_TRAY,
            CMD_STOP_ALL,
        };

        const bool vcamOk = m_vcam.is_active();
        AppendMenuW(pop, MF_STRING | MF_GRAYED | (vcamOk ? MF_CHECKED : 0), CMD_STATUS_VCAM,
                    ja ? (vcamOk ? L"\u4EEE\u60F3\u30AB\u30E1\u30E9: Desk2XR AURA Camera (\u51FA\u529B\u4E2D)"
                                 : L"\u4EEE\u60F3\u30AB\u30E1\u30E9: \u672A\u767B\u9332 (Windows 11)")
                       : (vcamOk ? L"Virtual Camera: Desk2XR AURA Camera (Active)"
                                 : L"Virtual Camera: Unavailable"));

        const bool bmicOk = m_broadcastAudio.is_ready();
        std::wstring micLbl = ja
            ? (bmicOk ? (L"\u914D\u4FE1\u7528\u4EEE\u60F3\u30DE\u30A4\u30AF: " + m_broadcastAudio.endpoint_label() + L" (\u51FA\u529B\u4E2D)")
                      : L"\u914D\u4FE1\u7528\u4EEE\u60F3\u30DE\u30A4\u30AF: \u672A\u691C\u51FA")
            : (bmicOk ? (L"Broadcast Mic: " + m_broadcastAudio.endpoint_label() + L" (Active)")
                      : L"Broadcast Mic: Not Found");
        AppendMenuW(pop, MF_STRING | MF_GRAYED | (bmicOk ? MF_CHECKED : 0), CMD_STATUS_MIC, micLbl.c_str());

        AppendMenuW(pop, MF_STRING | (m_spout.is_active() ? MF_CHECKED : 0), CMD_TOGGLE_SPOUT,
                    ja ? L"Spout2 GPU\u5171\u6709 (OBS\u7528)" : L"Spout2 GPU Sharing (OBS)");
        AppendMenuW(pop, MF_SEPARATOR, 0, nullptr);

        const int curMix = m_mixer.mix_mode();
        const int curOff = m_mixer.av_offset_ms();
        AppendMenuW(mixSub, MF_STRING | (curMix == 0 ? MF_CHECKED : 0), CMD_MIX_0,
                    ja ? L"AURA\u30A2\u30D7\u30EA\u97F3 + AURA\u30DE\u30A4\u30AF (\u63A8\u5968)" : L"AURA App + AURA Mic (Recommended)");
        AppendMenuW(mixSub, MF_STRING | (curMix == 1 ? MF_CHECKED : 0), CMD_MIX_1,
                    ja ? L"AURA\u30A2\u30D7\u30EA\u97F3\u306E\u307F" : L"AURA App Only");
        AppendMenuW(mixSub, MF_STRING | (curMix == 2 ? MF_CHECKED : 0), CMD_MIX_2,
                    ja ? L"AURA\u30DE\u30A4\u30AF\u306E\u307F" : L"AURA Mic Only");
        AppendMenuW(mixSub, MF_STRING | (curMix == 3 ? MF_CHECKED : 0), CMD_MIX_3,
                    ja ? L"AURA + \u30DE\u30A4\u30AF + PC\u97F3" : L"AURA + Mic + PC Audio");
        AppendMenuW(mixSub, MF_STRING | (curMix == 4 ? MF_CHECKED : 0), CMD_MIX_4,
                    ja ? L"\u30DF\u30E5\u30FC\u30C8" : L"Mute");
        AppendMenuW(mixSub, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(mixSub, MF_STRING | (curOff == -50 ? MF_CHECKED : 0), CMD_OFF_M50, L"A/V Offset: -50 ms");
        AppendMenuW(mixSub, MF_STRING | (curOff == 0 ? MF_CHECKED : 0), CMD_OFF_0, L"A/V Offset: 0 ms");
        AppendMenuW(mixSub, MF_STRING | (curOff == 40 ? MF_CHECKED : 0), CMD_OFF_40, L"A/V Offset: +40 ms");
        AppendMenuW(mixSub, MF_STRING | (curOff == 80 ? MF_CHECKED : 0), CMD_OFF_80, L"A/V Offset: +80 ms");
        AppendMenuW(mixSub, MF_STRING | (curOff == 120 ? MF_CHECKED : 0), CMD_OFF_120, L"A/V Offset: +120 ms");
        AppendMenuW(pop, MF_POPUP, reinterpret_cast<UINT_PTR>(mixSub),
                    ja ? L"\u97F3\u58F0\u30DF\u30C3\u30AF\u30B9\u30FB\u540C\u671F" : L"Audio Mix & Sync");

        AppendMenuW(pop, MF_STRING | (m_pcMonitor.is_enabled() ? MF_CHECKED : 0), CMD_TOGGLE_PC_MON,
                    ja ? L"\u30D7\u30EC\u30D3\u30E5\u30FC\u304B\u3089\u97F3\u58F0\u3092\u518D\u751F (\u753B\u9762\u5171\u6709\u7528)"
                       : L"Play Audio on PC Speakers (Screen Share)");

        AppendMenuW(pop, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(pop, MF_STRING, CMD_HIDE_TRAY, ja ? L"\u30D7\u30EC\u30D3\u30E5\u30FC\u3092\u96A0\u3059 (\u51FA\u529B\u7D99\u7D9A)" : L"Hide Preview (Keep Output Active)");
        AppendMenuW(pop, MF_STRING, CMD_STOP_ALL, ja ? L"AURA\u914D\u4FE1\u3092\u505C\u6B62" : L"Stop AURA Stream");

        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(hwnd);
        UINT cmd = TrackPopupMenu(pop, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(pop);

        auto notifyBanner = [&](const std::wstring& msg) {
            std::lock_guard<std::mutex> lk(m_previewMtx);
            if (m_previewWin) m_previewWin->show_transient_banner(msg);
        };

        switch (cmd) {
            case CMD_TOGGLE_SPOUT:
                if (m_spout.is_active()) {
                    stop_spout();
                    notifyBanner(ja ? L"Spout2 \u505C\u6B62" : L"Spout2 stopped");
                } else if (start_spout()) {
                    notifyBanner(ja ? L"Spout2 \u5171\u6709\u4E2D" : L"Spout2 active");
                } else {
                    notifyBanner(ja ? L"Spout2 \u958B\u59CB\u5931\u6557" : L"Spout2 failed");
                }
                break;
            case CMD_TOGGLE_PC_MON: {
                const bool next = !m_pcMonitor.is_enabled();
                m_pcMonitor.set_enabled(next);
                notifyBanner(next ? (ja ? L"PC\u30B9\u30D4\u30FC\u30AB\u30FC\u518D\u751F ON" : L"PC Monitor ON")
                                  : (ja ? L"PC\u30B9\u30D4\u30FC\u30AB\u30FC\u518D\u751F OFF" : L"PC Monitor OFF"));
                break;
            }
            case CMD_MIX_0: set_audio_mix_mode(0); break;
            case CMD_MIX_1: set_audio_mix_mode(1); break;
            case CMD_MIX_2: set_audio_mix_mode(2); break;
            case CMD_MIX_3: set_audio_mix_mode(3); break;
            case CMD_MIX_4: set_audio_mix_mode(4); break;
            case CMD_OFF_M50: set_av_offset_ms(-50); break;
            case CMD_OFF_0:   set_av_offset_ms(0); break;
            case CMD_OFF_40:  set_av_offset_ms(40); break;
            case CMD_OFF_80:  set_av_offset_ms(80); break;
            case CMD_OFF_120: set_av_offset_ms(120); break;
            case CMD_HIDE_TRAY: {
                std::lock_guard<std::mutex> lk(m_previewMtx);
                if (m_previewWin) m_previewWin->hide_window();
                sync_preview_sink_lease_locked();
                notify_stat_changed();
                break;
            }
            case CMD_STOP_ALL:
                stop_all();
                break;
            default:
                break;
        }
    }

    void run_push_mode(
        SOCKET clientSock,
        const std::string& clientIp,
        uint32_t width,
        uint32_t height,
        uint32_t fps,
        uint32_t bitrate,
        const std::string& capTag,
        bool initialExcl,
        bool initialTopmost,
        bool initialFullscreen,
        bool peerHasStat,
        bool peerHasIdr,
        const std::string& initialUiLang,
        std::atomic<bool>& serverStop,
        bool headless = false
    ) {
        stop_all();
        std::lock_guard<std::mutex> sessionGuard(m_sessionExecMtx);
        if (serverStop.load()) {
            send_http_json(clientSock, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"server_stopping\"}");
            return;
        }

        const uint32_t gen = m_nextGen.fetch_add(1u) + 1u;
        m_clockMapper.reset();
        m_mixer.reset_all();
        m_lastStatLine.clear();
        m_statDirty.store(false);

        std::atomic<bool> localStop{ false };
        {
            std::lock_guard<std::mutex> lk(m_ctrlMtx);
            m_activeStopFlag = &localStop;
            m_activeLeaseSock = clientSock;
        }

        m_hub.set_on_need_idr_callback([this, peerHasIdr]() {
            if (peerHasIdr) {
                send_reverse_line("IDR\n");
            }
        });

        XrAudioTapRegistry::set_legacy_mic_callback([this](const int16_t* mono, size_t n) {
            m_mixer.push_legacy_mic_mono(mono, n, steady_now_us());
        });

        // Auto-enable Virtual Camera output & Spout2 GPU sharing whenever AURA reverse stream starts
        start_vcam_sink();
        start_spout();

        XrViewMp4Recorder recorder;
        recorder.configure(width, height, fps, bitrate);
        m_recorder = &recorder;
        auto recSinkHandle = m_hub.attach(std::make_shared<Mp4RecorderSink>(&recorder));

        XrViewWindow window;
        XrViewWindow::BroadcastCallbacks bcCbs;
        bcCbs.isBroadcastActive = [this]() {
            return m_vcam.is_active() || m_spout.is_active() || m_tsClients.load() > 0;
        };
        bcCbs.shouldHideOnClose = [this]() { return should_hide_on_close(); };
        bcCbs.initialMixerOpen = m_mixerOpen.load(std::memory_order_relaxed);
        bcCbs.queryMixerState = [this]() -> XrViewWindow::MixerUiSnapshot {
            XrViewWindow::MixerUiSnapshot s;
            s.audio = m_mixer.snapshot();
            s.vcam_active = m_vcam.is_active();
            s.broadcast_mic_ready = m_broadcastAudio.is_ready();
            s.spout_active = m_spout.is_active();
            s.pc_monitor_active = m_pcMonitor.is_enabled();
            return s;
        };
        bcCbs.setChannelVolume = [this](size_t ch, int pct, bool persist) {
            set_channel_volume(ch, pct, persist);
        };
        bcCbs.setChannelMuted = [this](size_t ch, bool muted) {
            set_channel_muted(ch, muted, true);
        };
        bcCbs.setAvOffsetMs = [this](int ms) {
            set_av_offset_ms(ms);
        };
        bcCbs.toggleSpout = [this]() {
            const XrViewUiStrings& ui = get_xr_view_ui_strings(current_ui_lang());
            std::wstring msg;
            if (m_spout.is_active()) {
                stop_spout();
                msg = ui.spoutStopped;
            } else if (start_spout()) {
                msg = ui.spoutActive;
            } else {
                msg = ui.spoutFailed;
            }
            std::lock_guard<std::mutex> lk(m_previewMtx);
            if (m_previewWin) m_previewWin->show_transient_banner(msg);
        };
        bcCbs.togglePcMonitor = [this]() {
            const XrViewUiStrings& ui = get_xr_view_ui_strings(current_ui_lang());
            const bool next = !m_pcMonitor.is_enabled();
            m_pcMonitor.set_enabled(next);
            std::wstring msg = next ? ui.pcMonOn : ui.pcMonOff;
            std::lock_guard<std::mutex> lk(m_previewMtx);
            if (m_previewWin) m_previewWin->show_transient_banner(msg);
        };
        bcCbs.onMixerOpenChanged = [this](bool open) {
            set_mixer_open(open);
        };
        bcCbs.onHideToTray = [this]() {
            std::lock_guard<std::mutex> lk(m_previewMtx);
            sync_preview_sink_lease_locked();
            notify_stat_changed();
        };

        auto onToggleRec = [this, &recorder]() {
            recorder.toggle_recording();
            notify_stat_changed();
        };
        auto queryRec = [&recorder]() -> XrViewWindow::RecordState {
            return XrViewWindow::RecordState{
                recorder.is_active(),
                recorder.is_recording(),
                recorder.elapsed_seconds(),
                recorder.last_saved_path()
            };
        };

        if (!window.start([&]() {
                localStop.store(true);
                shutdown(clientSock, SD_RECEIVE);
            }, !headless, capTag, initialExcl, initialTopmost, initialFullscreen,
            onToggleRec, queryRec, bcCbs, initialUiLang)) {
            stop_vcam_sink();
            stop_spout();
            XrAudioTapRegistry::set_legacy_mic_callback(nullptr);
            m_recorder = nullptr;
            {
                std::lock_guard<std::mutex> lk(m_ctrlMtx);
                m_activeStopFlag = nullptr;
                m_activeLeaseSock = INVALID_SOCKET;
            }
            send_http_json(clientSock, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"window_failed\"}");
            return;
        }

        {
            std::lock_guard<std::mutex> lk(m_previewMtx);
            m_previewWin = &window;
            sync_preview_sink_lease_locked();
        }

        const std::string okHdr =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: application/octet-stream\r\n"
            "Cache-Control: no-cache\r\n"
            "X-Desk2XR-XrView-Mode: push\r\n"
            "X-Desk2XR-XrView-Caps: audio1,stat1,idr1,lang1\r\n\r\n";
        if (!send_all(clientSock, okHdr.data(), okHdr.size())) {
            localStop.store(true);
            {
                std::lock_guard<std::mutex> lk(m_previewMtx);
                m_previewSinkHandle.reset();
                m_previewWin = nullptr;
            }
            window.stop();
            stop_vcam_sink();
            stop_spout();
            XrAudioTapRegistry::set_legacy_mic_callback(nullptr);
            m_recorder = nullptr;
            {
                std::lock_guard<std::mutex> lk(m_ctrlMtx);
                m_activeStopFlag = nullptr;
                m_activeLeaseSock = INVALID_SOCKET;
            }
            return;
        }

        m_streamActive.store(true);
        StreamParams initParams;
        initParams.gen = gen;
        initParams.width = width;
        initParams.height = height;
        initParams.fps = fps;
        initParams.bitrate = bitrate;
        initParams.cap_tag = capTag;
        m_hub.reset_stream(initParams);

        // Start 20ms QPC master AudioMixer + Broadcast Virtual Mic + PC Monitor + on-demand MF AAC-LC
        std::atomic<bool> audioThreadStop{ false };
        XrHostLoopbackFeeder loopbackFeeder;
        loopbackFeeder.start([this](const int16_t* stereo, size_t frames, int64_t hostUs) {
            m_mixer.push_pc_loopback_stereo(stereo, frames, hostUs);
        });

        std::thread audioPump([&]() {
            XrMfAacEncoder aacEnc;
            auto nextTick = std::chrono::steady_clock::now();
            const auto period = std::chrono::milliseconds(20);
            while (!audioThreadStop.load() && !localStop.load() && !serverStop.load()) {
                nextTick += period;
                const int64_t nowUs = steady_now_us();
                const bool needBroadcastMic = m_broadcastAudio.is_ready();
                const bool needPcMon = m_pcMonitor.is_enabled();
                const bool needPcm = (m_hub.pcm_consumers() > 0u);
                const bool needAac = (m_hub.aac_consumers() > 0u) || recorder.is_active();
                // Always tick the mixer so per-channel VU meters and jitter buffers stay live
                AudioBlock blk;
                m_mixer.pop_mixed_20ms(nowUs, blk);
                if (needBroadcastMic) {
                    if (XrAudioTapRegistry::is_vr_mic_muted()) {
                        AudioBlock silentBlk{};
                        m_broadcastAudio.write_20ms_block(silentBlk);
                    } else {
                        m_broadcastAudio.write_20ms_block(blk);
                    }
                }
                if (needPcMon) {
                    m_pcMonitor.write_20ms_block(blk);
                }
                if (needPcm) {
                    m_hub.publish_audio(blk);
                }
                if (needAac) {
                    if (!aacEnc.is_initialized()) {
                        if (aacEnc.init(48000u, 2u, 160000u)) {
                            recorder.set_aac_user_data(aacEnc.user_data_blob(),
                                                       aacEnc.sample_rate(),
                                                       aacEnc.channels(),
                                                       aacEnc.bitrate_bps());
                        }
                    }
                    if (aacEnc.is_initialized()) {
                        aacEnc.encode_block(blk, [&](const AacFrame& af) {
                            m_hub.publish_aac(af);
                        });
                    }
                } else if (aacEnc.is_initialized()) {
                    aacEnc.shutdown();
                }
                const auto now = std::chrono::steady_clock::now();
                if (nextTick > now) std::this_thread::sleep_until(nextTick);
                else nextTick = now;
            }
            aacEnc.shutdown();
        });

        XrViewH264Decoder decoder;
        bool decoderReady = false;
        auto ensureDecoderForRawConsumers = [&](uint32_t w, uint32_t h) {
            maybe_release_expired_snapshot_lease();
            {
                std::lock_guard<std::mutex> lk(m_previewMtx);
                sync_preview_sink_lease_locked();
            }
            const bool wantRaw = (m_hub.raw_video_consumers() > 0u);
            if (wantRaw && !decoderReady) {
                if (decoder.init(w, h, /*preferHardware=*/true)) {
                    decoderReady = true;
                    StreamParams gp;
                    std::vector<EncodedVideo> gop;
                    m_hub.snapshot_gop(gp, gop);
                    for (const auto& gAu : gop) {
                        if (gAu.annexb && !gAu.annexb->empty()) {
                            decoder.decode_access_unit(gAu.annexb->data(), gAu.annexb->size(),
                                                       static_cast<uint64_t>(std::max<int64_t>(0, gAu.host_us)),
                                                       [&](Nv12Frame& f) {
                                                           auto shared = std::make_shared<Nv12Frame>(f);
                                                           m_hub.publish_raw(shared, gAu.host_us, gen);
                                                       });
                        }
                    }
                }
            } else if (!wantRaw && decoderReady) {
                decoder.shutdown();
                decoderReady = false;
                DESK2XR_LOG_INFO("[xr_hub] Lazy decoder paused (0 RawVideo consumers)");
            }
        };

        DESK2XR_LOG_INFO("[xr_view] START hub push client=%s gen=%u cap=%s %ux%u @ %ufps %ubps caps(stat=%d,idr=%d)",
                         clientIp.c_str(), gen, capTag.c_str(), width, height, fps, bitrate,
                         peerHasStat ? 1 : 0, peerHasIdr ? 1 : 0);

        bool lastRemoteExclInit = false;
        bool lastRemoteExclVal = initialExcl;
        std::vector<uint8_t> payload;
        auto lastRx = std::chrono::steady_clock::now();
        auto fpsWinStart = lastRx;
        uint32_t fpsFrames = 0;

        while (!localStop.load() && !serverStop.load() && !window.is_closed_by_user()) {
            maybe_send_stat_line(peerHasStat);
            KdvHeader hdr{};
            if (!recv_exact_stop_aware(clientSock, &hdr, sizeof(hdr), localStop, serverStop, lastRx, 4500)) break;
            if (hdr.magic != KDV1_MAGIC) {
                DESK2XR_LOG_WARN("[xr_view] invalid KDV1 header magic=0x%08X", hdr.magic);
                break;
            }
            if ((hdr.flags & KDV_FLAG_HOST_SHUTDOWN) != 0 && hdr.payload_len == 0) {
                break;
            }
            if ((hdr.flags & KDV_FLAG_XRVIEW_EXCL_VALID) != 0) {
                const bool remoteExcl = (hdr.flags & KDV_FLAG_XRVIEW_EXCL_CAPTURE) != 0;
                if (!lastRemoteExclInit || remoteExcl != lastRemoteExclVal) {
                    lastRemoteExclInit = true;
                    lastRemoteExclVal = remoteExcl;
                    window.set_exclude_from_capture(remoteExcl);
                }
            }
            if (hdr.payload_len == 0) {
                ensureDecoderForRawConsumers(width, height);
                continue;
            }
            if (hdr.payload_len > 4u * 1024u * 1024u) {
                DESK2XR_LOG_WARN("[xr_view] oversize KDV1 frame=%u", hdr.payload_len);
                break;
            }
            payload.resize(hdr.payload_len);
            if (!recv_exact_stop_aware(clientSock, payload.data(), payload.size(), localStop, serverStop, lastRx, 4500)) break;

            const int64_t arrivalUs = steady_now_us();

            if ((hdr.flags & KDV_FLAG_XRVIEW_LANG_UTF8) != 0u) {
                if (!payload.empty() && payload.size() <= 32u) {
                    std::string rawLang(reinterpret_cast<const char*>(payload.data()), payload.size());
                    const std::string hostPref = [this]() {
                        std::lock_guard<std::mutex> lk(m_cbMtx);
                        return m_cbs.getConfigSnapshot ? m_cbs.getConfigSnapshot().ui_lang : std::string("auto");
                    }();
                    const std::string norm = normalize_xr_view_lang(rawLang, hostPref);
                    set_current_ui_lang(norm);
                    window.set_ui_language(norm);
                }
                continue;
            }

            if ((hdr.flags & KDV_FLAG_XRVIEW_AUDIO_PCM) != 0u) {
                const uint16_t ch = (hdr.height == 1u) ? 1u : 2u;
                const size_t bytesPerFrame = ch * sizeof(int16_t);
                const size_t frames = payload.size() / bytesPerFrame;
                if (frames > 0) {
                    const int64_t aHostUs = m_clockMapper.map_same_domain_audio_pts(hdr.pts_us, arrivalUs);
                    m_mixer.push_aura_unified_pcm(
                        reinterpret_cast<const int16_t*>(payload.data()),
                        frames, ch, hdr.reserved, aHostUs);
                }
                continue;
            }

            const bool isKeyHint = (hdr.flags & 0x0001u) != 0;
            std::vector<uint8_t> sps, pps;
            bool hasIdr = false;
            extract_h264_nal_info(payload.data(), payload.size(), sps, pps, hasIdr);
            if (!sps.empty() || !pps.empty()) {
                m_hub.update_sps_pps(sps, pps);
            }
            const int64_t hostUs = m_clockMapper.map_video_pts(hdr.pts_us, arrivalUs);

            EncodedVideo au;
            au.annexb = std::make_shared<const std::vector<uint8_t>>(payload.begin(), payload.end());
            au.host_us = hostUs;
            au.raw_pts_us = hdr.pts_us;
            au.is_key = isKeyHint || hasIdr;
            au.gen = gen;
            au.width = (hdr.width > 0) ? hdr.width : width;
            au.height = (hdr.height > 0) ? hdr.height : height;
            m_hub.publish_video(au);

            ++fpsFrames;
            const auto nowTp = std::chrono::steady_clock::now();
            const auto msElapsed = std::chrono::duration_cast<std::chrono::milliseconds>(nowTp - fpsWinStart).count();
            if (msElapsed >= 1000) {
                m_measuredFps.store(static_cast<uint32_t>((fpsFrames * 1000ULL) / static_cast<uint64_t>(msElapsed)));
                fpsFrames = 0;
                fpsWinStart = nowTp;
            }

            ensureDecoderForRawConsumers(au.width, au.height);
            if (decoderReady) {
                decoder.decode_access_unit(payload.data(), payload.size(),
                                           static_cast<uint64_t>(std::max<int64_t>(0, hostUs)),
                                           [&](Nv12Frame& frame) {
                                               auto shared = std::make_shared<Nv12Frame>(frame);
                                               m_hub.publish_raw(shared, hostUs, gen);
                                           });
            }
        }

        localStop.store(true);
        audioThreadStop.store(true);
        m_streamActive.store(false);
        m_measuredFps.store(0u);
        loopbackFeeder.stop();
        if (audioPump.joinable()) audioPump.join();
        if (decoderReady) decoder.shutdown();
        m_hub.clear_stream_cache();
        m_hub.set_on_need_idr_callback(nullptr);
        XrAudioTapRegistry::set_legacy_mic_callback(nullptr);

        stop_vcam_sink();
        stop_spout();

        recSinkHandle.reset();
        recorder.stop_recording();
        set_last_saved_path(wide_to_utf8(recorder.last_saved_path()));
        {
            std::lock_guard<std::mutex> lk(m_ctrlMtx);
            m_recorder = nullptr;
        }

        {
            std::lock_guard<std::mutex> lk(m_previewMtx);
            m_previewSinkHandle.reset();
            m_previewWin = nullptr;
        }
        window.stop();

        if (window.is_closed_by_user()) {
            DWORD sndTv = 400u;
            setsockopt(clientSock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&sndTv), sizeof(sndTv));
            const char stopMsg[5] = { 'S', 'T', 'O', 'P', '\n' };
            send_all(clientSock, stopMsg, peerHasStat ? 5 : 4);
        }
        shutdown(clientSock, SD_BOTH);

        {
            std::lock_guard<std::mutex> lk(m_ctrlMtx);
            m_activeStopFlag = nullptr;
            m_activeLeaseSock = INVALID_SOCKET;
        }
        DESK2XR_LOG_INFO("[xr_view] STOP hub push client=%s gen=%u", clientIp.c_str(), gen);
    }

    void media_http_accept_loop(SOCKET ls) {
        while (!m_httpStop.load()) {
            sockaddr_in from{};
            int flen = sizeof(from);
            SOCKET cs = accept(ls, reinterpret_cast<sockaddr*>(&from), &flen);
            if (cs == INVALID_SOCKET) {
                if (m_httpStop.load()) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }
            std::thread([this, cs]() {
                handle_media_http_client(cs);
            }).detach();
        }
    }

    void handle_media_http_client(SOCKET s) {
        struct Guard {
            SOCKET sock;
            ~Guard() { if (sock != INVALID_SOCKET) closesocket(sock); }
        } guard{ s };

        int nodelay = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));

        std::string req;
        char buf[2048];
        size_t hdrEnd = std::string::npos;
        while (req.size() < 16384u) {
            int n = recv(s, buf, sizeof(buf), 0);
            if (n <= 0) return;
            req.append(buf, static_cast<size_t>(n));
            hdrEnd = req.find("\r\n\r\n");
            if (hdrEnd != std::string::npos) break;
        }
        if (hdrEnd == std::string::npos) return;

        const std::string headerBlock = req.substr(0, hdrEnd);
        const size_t firstLineEnd = headerBlock.find("\r\n");
        const std::string firstLine = (firstLineEnd == std::string::npos) ? headerBlock : headerBlock.substr(0, firstLineEnd);
        std::istringstream iss(firstLine);
        std::string method, target;
        iss >> method >> target;

        std::string path = target;
        const size_t qPos = path.find('?');
        if (qPos != std::string::npos) path = path.substr(0, qPos);

        int secCode = 200;
        std::string secErr;
        if (!verify_media_request_security(headerBlock, target, m_mediaPort.load(), secCode, secErr)) {
            const char* st = (secCode == 421) ? "Misdirected Request" : "Forbidden";
            send_http_json(s, secCode, st, "{\"ok\":false,\"error\":\"" + json_escape(secErr) + "\"}");
            return;
        }

        if (method == "POST" && path == "/api/xr_view/mixer") {
            const std::string ctLow = ascii_lower_copy(extract_header_value(headerBlock, "content-type"));
            if (ctLow.find("application/json") == std::string::npos) {
                send_http_json(s, 415, "Unsupported Media Type", "{\"ok\":false,\"error\":\"json_content_type_required\"}");
                return;
            }
            const std::string clStr = extract_header_value(headerBlock, "content-length");
            const size_t cl = std::min<size_t>(4096u, static_cast<size_t>(std::max(0, std::atoi(clStr.c_str()))));
            std::string body = (req.size() > hdrEnd + 4u) ? req.substr(hdrEnd + 4u) : std::string();
            while (body.size() < cl) {
                int n = recv(s, buf, static_cast<int>(std::min(sizeof(buf), cl - body.size())), 0);
                if (n <= 0) break;
                body.append(buf, static_cast<size_t>(n));
            }
            if (body.size() > cl) body.resize(cl);
            handle_mixer_post(s, body);
            return;
        }

        if (method != "GET") {
            send_http_json(s, 405, "Method Not Allowed", "{\"ok\":false,\"error\":\"method_not_allowed\"}");
            return;
        }

        if (path == "/api/xr_view/status") {
            send_http_json(s, 200, "OK", build_status_json());
            return;
        }

        if (path == "/api/xr_view/frame.jpg") {
            if (!m_streamActive.load()) {
                send_http_json(s, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"stream_inactive\"}");
                return;
            }
            const int maxEdgeRaw = std::atoi(get_query_param(target, "max_edge").c_str());
            const uint32_t maxEdge = (maxEdgeRaw >= 128 && maxEdgeRaw <= 3840) ? static_cast<uint32_t>(maxEdgeRaw) : 1024u;
            std::string qStr = get_query_param(target, "q");
            if (qStr.empty()) qStr = get_query_param(target, "quality");
            const int qRaw = std::atoi(qStr.c_str());
            const int quality = (qRaw >= 20 && qRaw <= 100) ? qRaw : 80;

            acquire_snapshot_lease();
            std::shared_ptr<SnapshotCacheSink> snap;
            {
                std::lock_guard<std::mutex> lk(m_snapMtx);
                snap = m_snapSink;
            }
            auto frame = snap ? snap->get_latest() : nullptr;
            if (!frame && snap) {
                frame = snap->wait_for_frame(1u, 650);
            }
            if (!frame) {
                send_http_json(s, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"no_frame_yet\"}");
                return;
            }
            std::vector<uint8_t> jpg;
            if (!encode_nv12_to_jpeg_wic(*frame, maxEdge, quality, jpg)) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"jpeg_encode_failed\"}");
                return;
            }
            send_http_binary(s, "image/jpeg", jpg.data(), jpg.size());
            return;
        }

        if (path == "/api/xr_view/mjpeg") {
            if (m_mjpegClients.fetch_add(1u) >= kMaxMjpegClients) {
                m_mjpegClients.fetch_sub(1u);
                send_http_json(s, 429, "Too Many Requests", "{\"ok\":false,\"error\":\"too_many_mjpeg_clients\"}");
                return;
            }
            struct MjpegGuard {
                XrMediaHubController* self;
                ~MjpegGuard() { self->m_mjpegClients.fetch_sub(1u); self->notify_stat_changed(); }
            } mg{ this };

            const int fpsRaw = std::atoi(get_query_param(target, "fps").c_str());
            const int fps = std::clamp(fpsRaw > 0 ? fpsRaw : 1, 1, 15);
            const int maxEdgeRaw = std::atoi(get_query_param(target, "max_edge").c_str());
            const uint32_t maxEdge = (maxEdgeRaw >= 128 && maxEdgeRaw <= 1920) ? static_cast<uint32_t>(maxEdgeRaw) : 1024u;
            std::string qStr = get_query_param(target, "q");
            if (qStr.empty()) qStr = get_query_param(target, "quality");
            const int qRaw = std::atoi(qStr.c_str());
            const int quality = (qRaw >= 20 && qRaw <= 100) ? qRaw : 80;

            acquire_snapshot_lease();
            const std::string hdr =
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: multipart/x-mixed-replace; boundary=desk2xrframe\r\n"
                "Cache-Control: no-cache\r\n"
                "Connection: close\r\n\r\n";
            if (!send_all(s, hdr.data(), hdr.size())) return;

            std::vector<uint8_t> jpg;
            const auto interval = std::chrono::milliseconds(1000 / fps);
            while (!m_httpStop.load()) {
                m_snapshotLeaseUntilUs.store(steady_now_us() + 3000000LL, std::memory_order_relaxed);
                std::shared_ptr<SnapshotCacheSink> snap;
                {
                    std::lock_guard<std::mutex> lk(m_snapMtx);
                    snap = m_snapSink;
                }
                auto frame = snap ? snap->get_latest() : nullptr;
                if (frame && encode_nv12_to_jpeg_wic(*frame, maxEdge, quality, jpg)) {
                    std::ostringstream part;
                    part << "--desk2xrframe\r\n"
                         << "Content-Type: image/jpeg\r\n"
                         << "Content-Length: " << jpg.size() << "\r\n\r\n";
                    const std::string ph = part.str();
                    if (!send_all(s, ph.data(), ph.size()) ||
                        !send_all(s, jpg.data(), jpg.size()) ||
                        !send_all(s, "\r\n", 2)) {
                        break;
                    }
                }
                std::this_thread::sleep_for(interval);
            }
            return;
        }

        if (path == "/api/xr_view/stream.ts") {
            if (m_tsClients.fetch_add(1u) >= kMaxTsClients) {
                m_tsClients.fetch_sub(1u);
                send_http_json(s, 429, "Too Many Requests", "{\"ok\":false,\"error\":\"too_many_ts_clients\"}");
                return;
            }
            struct TsGuard {
                XrMediaHubController* self;
                ~TsGuard() { self->m_tsClients.fetch_sub(1u); self->notify_stat_changed(); }
            } tg{ this };

            const std::string hdr =
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: video/mp2t\r\n"
                "Cache-Control: no-cache\r\n"
                "Connection: close\r\n\r\n";
            if (!send_all(s, hdr.data(), hdr.size())) return;

            notify_stat_changed();
            std::atomic<bool> dead{ false };
            auto sink = std::make_shared<TsHttpSink>(s, [&]() { dead.store(true); });
            auto handle = m_hub.attach(sink);
            while (!m_httpStop.load() && !dead.load() && !sink->is_dead()) {
                fd_set rfds;
                FD_ZERO(&rfds);
                FD_SET(s, &rfds);
                TIMEVAL tv{ 0, 200000 };
                int rc = select(0, &rfds, nullptr, nullptr, &tv);
                if (rc > 0) {
                    char tmp[64];
                    if (recv(s, tmp, sizeof(tmp), 0) <= 0) break;
                }
            }
            handle.reset();
            return;
        }

        if (path == "/api/xr_view/audio.wav") {
            if (m_wavClients.fetch_add(1u) >= kMaxWavClients) {
                m_wavClients.fetch_sub(1u);
                send_http_json(s, 429, "Too Many Requests", "{\"ok\":false,\"error\":\"too_many_wav_clients\"}");
                return;
            }
            struct WavGuard {
                XrMediaHubController* self;
                ~WavGuard() { self->m_wavClients.fetch_sub(1u); self->notify_stat_changed(); }
            } wg{ this };

            const int rateRaw = std::atoi(get_query_param(target, "rate").c_str());
            const uint32_t rate = (rateRaw == 16000) ? 16000u : 48000u;
            const uint16_t ch = (rate == 16000u) ? 1u : 2u;

            uint8_t wavHdr[44]{};
            AudioMixerCore::build_streaming_wav_header(rate, ch, wavHdr);
            const std::string hdr =
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: audio/wav\r\n"
                "Cache-Control: no-cache\r\n"
                "Connection: close\r\n\r\n";
            if (!send_all(s, hdr.data(), hdr.size()) || !send_all(s, wavHdr, sizeof(wavHdr))) return;

            notify_stat_changed();
            std::atomic<bool> dead{ false };
            auto sink = std::make_shared<WavHttpSink>(s, rate, [&]() { dead.store(true); });
            auto handle = m_hub.attach(sink);
            std::vector<int16_t> silent(rate == 16000u ? 320u : 1920u, 0);
            while (!m_httpStop.load() && !dead.load() && !sink->is_dead()) {
                fd_set rfds;
                FD_ZERO(&rfds);
                FD_SET(s, &rfds);
                TIMEVAL tv{ 0, 20000 };
                int rc = select(0, &rfds, nullptr, nullptr, &tv);
                if (rc > 0) {
                    char tmp[64];
                    if (recv(s, tmp, sizeof(tmp), 0) <= 0) break;
                } else if (!m_streamActive.load()) {
                    if (!send_all(s, silent.data(), silent.size() * sizeof(int16_t))) break;
                }
            }
            handle.reset();
            return;
        }

        send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"not_found\"}");
    }

    mutable std::mutex m_cbMtx;
    HubCallbacks m_cbs;

    XrMediaHubCore m_hub;
    ClockMapper m_clockMapper;
    AudioMixerCore m_mixer;
    std::atomic<bool> m_mixerOpen{ true };

    Desk2XRVirtualCameraHost m_vcam;
    XrMediaHubCore::SinkHandle m_vcamSinkHandle;

    XrBroadcastAudioOutput m_broadcastAudio;
    XrPcSpeakerMonitor m_pcMonitor;

    Spout2SenderWin m_spout;
    XrMediaHubCore::SinkHandle m_spoutSinkHandle;

    std::mutex m_previewMtx;
    XrViewWindow* m_previewWin = nullptr;
    XrMediaHubCore::SinkHandle m_previewSinkHandle;

    std::mutex m_snapMtx;
    std::shared_ptr<SnapshotCacheSink> m_snapSink;
    XrMediaHubCore::SinkHandle m_snapSinkHandle;
    std::atomic<int64_t> m_snapshotLeaseUntilUs{ 0 };

    XrViewMp4Recorder* m_recorder = nullptr;
    std::atomic<bool> m_streamActive{ false };
    std::atomic<uint32_t> m_nextGen{ 0 };
    std::atomic<uint32_t> m_measuredFps{ 0 };
    std::atomic<uint32_t> m_tsClients{ 0 };
    std::atomic<uint32_t> m_mjpegClients{ 0 };
    std::atomic<uint32_t> m_wavClients{ 0 };

    std::atomic<bool> m_statDirty{ false };
    std::string m_lastStatLine;
    mutable std::mutex m_langMtx;
    std::string m_streamUiLang = "en";
    mutable std::mutex m_recPathMtx;
    std::string m_lastSavedPathUtf8;

    std::mutex m_sessionExecMtx;
    std::mutex m_ctrlMtx;
    std::atomic<bool>* m_activeStopFlag = nullptr;
    SOCKET m_activeLeaseSock = INVALID_SOCKET;

    std::atomic<SOCKET> m_mediaSock{ INVALID_SOCKET };
    std::atomic<uint16_t> m_mediaPort{ 0u };
    std::atomic<bool> m_httpStop{ false };
    std::thread m_httpThread;
};

} // namespace desk2xr
