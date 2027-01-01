#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <windows.h>

#include "sources.hpp"
#include "text_json_win.hpp"
#include "wire_packets.hpp"
#include "stream_abr.hpp"
#include "net_http_io.hpp"
#include "secure_desktop_win.hpp"
#include "display_ctrl.hpp"
#include "capture.hpp"
#include "encoder_nvenc.hpp"
#include "input.hpp"
#include "input_crypto_win.hpp"
#include "gamepad_vigem_win.hpp"
#include "cursor_vis_win.hpp"
#include "audio.hpp"
#include "kb_bridge_win.hpp"
#include "xr_media_hub_win.hpp"
#include "clipboard_win.hpp"
#include "notification_watch_win.hpp"
#include "window_tools_win.hpp"
#include "window_anti_occlusion_win.hpp"
#include "window_staging_win.hpp"
#include "window_workspace_win.hpp"
#include "shell_taskbar_win.hpp"
#include "thumbnail.hpp"
#include "discovery.hpp"
#include "tsbridge_win.hpp"
#include "usb_bridge.hpp"
#include "vr_host_win.hpp"
#include "vr_shader_win.hpp"
#include "stereo_detector_win.hpp"
#include "qos_win.hpp"
#include "updater_win.hpp"
#include "logger_win.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace desk2xr {

struct VrCoexist2dPolicy {
    uint32_t maxFps = 60u;
    int64_t  minIntervalUs = 15466;
    uint32_t maxBitrateBps = 50000000u;
    uint32_t wgcMinIntervalMs = 1u;
};

inline VrCoexist2dPolicy compute_vr_coexist_2d_policy(
    bool vrCoexist,
    bool isFg,
    bool isWiredUsb,
    uint32_t baseFps,
    uint32_t baseBitrateBps) noexcept {
    VrCoexist2dPolicy p{};
    const uint32_t safeBaseFps = std::max<uint32_t>(1u, baseFps);
    if (!vrCoexist) {
        p.maxFps = isFg ? safeBaseFps : std::min<uint32_t>(safeBaseFps, 30u);
        p.minIntervalUs = isFg
            ? (static_cast<int64_t>(1000000u / safeBaseFps) - 1200)
            : 33000;
        p.maxBitrateBps = baseBitrateBps;
        p.wgcMinIntervalMs = isFg ? 1u : 28u;
        return p;
    }
    p.maxFps = isFg ? std::min<uint32_t>(safeBaseFps, 30u) : std::min<uint32_t>(safeBaseFps, 20u);
    p.minIntervalUs = static_cast<int64_t>(1000000u / std::max<uint32_t>(1u, p.maxFps)) - 1200;
    p.maxBitrateBps = isFg
        ? std::min<uint32_t>(baseBitrateBps, isWiredUsb ? 25000000u : 20000000u)
        : std::min<uint32_t>(baseBitrateBps, 10000000u);
    p.wgcMinIntervalMs = isFg ? 28u : 45u;
    return p;
}

class Desk2XRHostServer {
public:
    Desk2XRHostServer(HostConfig cfg, std::string exeDir, uint16_t tcpPort = 49152, uint16_t udpPort = 49153)
        : m_cfg(std::move(cfg)),
          m_dataDir(exeDir),
          m_oneTimeKey(random_hex(6)),
          m_tcpPort(tcpPort),
          m_udpPort(udpPort),
          m_displayMgr(exeDir, [this]() -> size_t {
              std::lock_guard<std::mutex> l(m_sessionsMutex);
              return m_activeStreams.size();
          }) {
        ScreenToolsManager::instance().set_data_dir(exeDir);
        m_recommendedCodec = detect_recommended_codec();
        std::string vrDriverRoot = exeDir;
        if (SteamVrPathHelper::resolve_driver_dir(vrDriverRoot).empty()) {
            const std::string procExeDir = SteamVrPathHelper::current_exe_dir();
            if (!procExeDir.empty() && !SteamVrPathHelper::resolve_driver_dir(procExeDir).empty()) {
                vrDriverRoot = procExeDir;
            }
        }
        m_vrHost.configure(vrDriverRoot, m_cfg.pcvr_experimental_enabled);
        m_vrHost.set_mic_mute_sink([](bool muted) {
            XrAudioTapRegistry::set_vr_mic_muted(muted);
        });
        SysBridgeClient::instance().set_secure_desktop_control_allowed(m_cfg.allow_lock_screen_input);
        m_displayMgr.set_on_system_shutdown_callback([this](bool queryPhase, bool confirmedEnd) {
            notify_system_session_ending(queryPhase, confirmedEnd);
        });
        m_displayMgr.set_stream_health_callbacks(
            [this]() { return probe_display_stream_health(); },
            [this](const char* reason) { disconnect_xr_on_safety_fallback(reason); }
        );
        HostUpdater::instance().set_setup_diag_provider([this](const std::string& reqVddMin) {
            return compute_setup_diagnostics_cached(reqVddMin);
        });
        XrMediaHubController::HubCallbacks hubCbs;
        hubCbs.getMediaToken = [this]() {
            std::lock_guard<std::mutex> lock(m_cfgMutex);
            return m_cfg.media_hub_token;
        };
        hubCbs.rotateMediaToken = [this]() {
            std::lock_guard<std::mutex> lock(m_cfgMutex);
            m_cfg.media_hub_token = random_hex(16);
            save_host_config(m_cfg);
            return m_cfg.media_hub_token;
        };
        hubCbs.isPairedToken = [this](const std::string& tok) {
            std::lock_guard<std::mutex> lock(m_cfgMutex);
            for (const auto& t : m_cfg.paired_tokens) {
                if (constant_time_equals(t, tok)) return true;
            }
            return false;
        };
        hubCbs.getConfigSnapshot = [this]() {
            std::lock_guard<std::mutex> lock(m_cfgMutex);
            return m_cfg;
        };
        hubCbs.saveMediaPrefs = [this](const HostConfig& patch) {
            std::lock_guard<std::mutex> lock(m_cfgMutex);
            m_cfg.xr_audio_mix_mode = patch.xr_audio_mix_mode;
            m_cfg.xr_av_offset_ms = patch.xr_av_offset_ms;
            m_cfg.xr_vol_aura_app = patch.xr_vol_aura_app;
            m_cfg.xr_vol_aura_mic = patch.xr_vol_aura_mic;
            m_cfg.xr_vol_pc_audio = patch.xr_vol_pc_audio;
            m_cfg.xr_mute_aura_app = patch.xr_mute_aura_app;
            m_cfg.xr_mute_aura_mic = patch.xr_mute_aura_mic;
            m_cfg.xr_mute_pc_audio = patch.xr_mute_pc_audio;
            m_cfg.xr_mixer_open = patch.xr_mixer_open;
            save_host_config(m_cfg);
        };
        m_xrViewCtrl.configure_callbacks(std::move(hubCbs));
    }

    ~Desk2XRHostServer() {
        HostUpdater::instance().set_setup_diag_provider(nullptr);
        stop();
    }

    void notify_system_session_ending(bool queryPhase, bool confirmedEnd) {
        if (queryPhase) {
            m_hostShutdownAnnounced.store(true, std::memory_order_release);
            DESK2XR_LOG_INFO("[power] WM_QUERYENDSESSION -> announcing host shutdown to active streams");
        } else if (!confirmedEnd) {
            m_hostShutdownAnnounced.store(false, std::memory_order_release);
            m_hostShutdownConfirmed.store(false, std::memory_order_release);
            DESK2XR_LOG_INFO("[power] WM_ENDSESSION(cancelled) -> clearing shutdown state");
        } else {
            m_hostShutdownAnnounced.store(true, std::memory_order_release);
            m_hostShutdownConfirmed.store(true, std::memory_order_release);
            WindowStagingManager::instance().restore_all();
            WindowAntiOcclusionManager::instance().restore_all();
            DESK2XR_LOG_INFO("[power] WM_ENDSESSION(confirmed) -> ending active streams");
        }
    }

    void set_on_paired_callback(std::function<void(const std::string&)> cb) {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        m_onPairedCallback = std::move(cb);
    }

    std::string server_name() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        return m_cfg.server_name;
    }

    std::string pairing_pin() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        return m_cfg.pairing_pin;
    }

    std::string ui_lang() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        return m_cfg.ui_lang.empty() ? "auto" : m_cfg.ui_lang;
    }

    void set_ui_lang(const std::string& lang) {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        m_cfg.ui_lang = lang.empty() ? "auto" : lang;
        save_host_config(m_cfg);
    }

    bool allow_lock_screen_input() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        return m_cfg.allow_lock_screen_input;
    }

    void set_allow_lock_screen_input(bool v) {
        {
            std::lock_guard<std::mutex> lock(m_cfgMutex);
            m_cfg.allow_lock_screen_input = v;
            save_host_config(m_cfg);
        }
        SysBridgeClient::instance().set_secure_desktop_control_allowed(v);
    }

    bool relay_notifications() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        return m_cfg.relay_notifications;
    }

    void set_relay_notifications(bool v) {
        {
            std::lock_guard<std::mutex> lock(m_cfgMutex);
            m_cfg.relay_notifications = v;
            save_host_config(m_cfg);
        }
        NotificationWatcher::instance().set_enabled(v);
    }

    uint16_t tcp_port() const { return m_tcpPort; }

    bool has_paired_clients() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        return !m_cfg.paired_tokens.empty();
    }

    std::string last_paired_device() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        return m_lastPairedDevice;
    }

    size_t active_stream_count() {
        std::lock_guard<std::mutex> lock(m_sessionsMutex);
        return m_activeStreams.size();
    }

    bool is_ar_only() const { return m_displayMgr.is_ar_only_mode(); }
    bool is_vdd_installed() const { return m_displayMgr.is_vdd_available(); }
    bool is_xr_view_active() const { return m_xrViewCtrl.is_stream_active(); }
    bool has_lingering_client_threads() const { return m_activeClientThreads.load(std::memory_order_acquire) > 0; }
    void show_xr_view_preview() { m_xrViewCtrl.show_preview_window(); }
    void stop_xr_view_stream() { m_xrViewCtrl.stop_all(); }

    void force_restore_displays() {
        ScreenToolsManager::instance().clear_blackout();
        std::string err;
        m_displayMgr.set_ar_only_mode(false, 0, err);
    }

    std::string regenerate_one_time_key() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        m_oneTimeKey = random_hex(6);
        return m_oneTimeKey;
    }

    std::vector<std::string> get_effective_ipv4_addresses() {
        return merge_effective_host_ips(get_local_ipv4_addresses(), m_tsBridge.active_tailscale_ip());
    }

    TsBridgeStatus tailscale_status() {
        return m_tsBridge.snapshot();
    }

    bool tailscale_enabled() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        return m_cfg.tailscale_enabled;
    }

    void set_tailscale_enabled(bool enabled) {
        {
            std::lock_guard<std::mutex> lock(m_cfgMutex);
            m_cfg.tailscale_enabled = enabled;
            save_host_config(m_cfg);
        }
        m_tsBridge.set_enabled(enabled);
    }

    bool trigger_tailscale_login(std::string& outAuthUrl, std::string& outErr) {
        {
            std::lock_guard<std::mutex> lock(m_cfgMutex);
            if (!m_cfg.tailscale_enabled) {
                m_cfg.tailscale_enabled = true;
                save_host_config(m_cfg);
            }
        }
        return m_tsBridge.trigger_login(outAuthUrl, outErr);
    }

    bool trigger_tailscale_logout(std::string& outErr) {
        return m_tsBridge.trigger_logout(outErr);
    }

    bool pcvr_experimental_enabled() {
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        return m_cfg.pcvr_experimental_enabled;
    }

    void set_pcvr_experimental_enabled(bool enabled) {
        {
            std::lock_guard<std::mutex> lock(m_cfgMutex);
            m_cfg.pcvr_experimental_enabled = enabled;
            save_host_config(m_cfg);
        }
        m_vrHost.set_experimental_enabled(enabled);
    }

    std::string build_pairing_qr_uri() {
        std::string otk;
        {
            std::lock_guard<std::mutex> lock(m_cfgMutex);
            otk = m_oneTimeKey;
        }
        auto addrs = pick_pairing_qr_ips(get_effective_ipv4_addresses());
        std::string ipCsv;
        for (size_t i = 0; i < addrs.size(); ++i) {
            if (i > 0) ipCsv.push_back(',');
            ipCsv += addrs[i];
        }
        std::ostringstream oss;
        oss << "desk2xr://pair?ip=" << url_encode_utf8(ipCsv)
            << "&id=" << url_encode_utf8(m_cfg.host_id)
            << "&k=" << url_encode_utf8(otk);
        if (m_tcpPort != 49152) {
            oss << "&p=" << m_tcpPort;
        }
        DESK2XR_LOG_INFO("[qr] generated pairing QR (id_prefix=%.8s, ips=%s, port=%u)",
                         m_cfg.host_id.c_str(), ipCsv.c_str(), m_tcpPort);
        return oss.str();
    }

    void stop() {
        m_stop.store(true);
        if (m_listenSock != INVALID_SOCKET) {
            shutdown(m_listenSock, SD_BOTH);
            closesocket(m_listenSock);
            m_listenSock = INVALID_SOCKET;
        }
        if (m_udpSock != INVALID_SOCKET) {
            shutdown(m_udpSock, SD_BOTH);
            closesocket(m_udpSock);
            m_udpSock = INVALID_SOCKET;
        }
        {
            std::lock_guard<std::mutex> lock(m_sessionsMutex);
            for (auto& st : m_activeStreams) {
                if (st.alive) st.alive->store(false);
                if (st.sock != INVALID_SOCKET) shutdown(st.sock, SD_BOTH);
            }
        }
        {
            std::lock_guard<std::mutex> lk(m_clientExitMutex);
            for (SOCKET cs : m_liveClientSocks) {
                if (cs != INVALID_SOCKET) shutdown(cs, SD_BOTH);
            }
        }
        if (m_udpThread.joinable()) m_udpThread.join();
        PcKeyboardBridgeSession::set_local_win_key_callback(nullptr);
        shell_taskbar_detail::ShellFlyoutWinEventWatcher::instance().stop();
        PcKeyboardBridgeSession::shutdown_global_win_h_watcher();
        m_xrViewCtrl.stop_all();
        m_xrViewCtrl.stop_media_http_server();
        m_gamepadCtrl.unplug_all();
        NotificationWatcher::instance().stop();
        ClipboardWatcher::instance().stop();
        stop_bt_evdev_grab();
        ScreenToolsManager::instance().stop();
        HostUpdater::instance().stop();
        m_vrHost.stop_session();
        m_tsBridge.stop();
        m_usbBridge.stop();
        m_mdns.stop();
        {
            std::unique_lock<std::mutex> lk(m_clientExitMutex);
            m_clientExitCv.wait_for(lk, std::chrono::milliseconds(3000), [this]() {
                return m_activeClientThreads.load(std::memory_order_acquire) == 0;
            });
        }
        if (!has_lingering_client_threads()) {
            m_thumbMgr.stop();
        }
        DeferredVirtualMicLease::instance().flush_restore_now();
        m_workspaceMgr.stop();
        m_displayMgr.stop();
        WindowStagingManager::instance().restore_all();
        WindowAntiOcclusionManager::instance().restore_all();
        if (m_workspaceMgr.active_workspace() == "apps" && m_workspaceMgr.has_snapshot("monitors")) {
            m_workspaceMgr.restore_workspace("monitors", /*minimizeUnseen=*/false, /*scheduleSettle=*/false);
        }
    }

    bool run() {
        HostUpdater::instance().start_background_checker();
        ScreenToolsManager::instance().start();
        ClipboardWatcher::instance().start([](const ClipboardSnapshot&) {
            PcKeyboardBridgeSession::notify_local_clipboard_changed();
        });
        NotificationWatcher::instance().set_enabled(m_cfg.relay_notifications);
        NotificationWatcher::instance().start();
        m_displayMgr.set_on_staging_releasing_callback([]() {
            WindowStagingManager::instance().restore_all();
        });
        m_displayMgr.start();
        m_xrViewCtrl.start_media_http_server(m_cfg.media_hub_port);

        m_listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (m_listenSock == INVALID_SOCKET) return false;

        int yes = 1;
        setsockopt(m_listenSock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));

        const uint16_t kPortCandidates[] = {
            m_tcpPort, 49154, 49155, 49156, 49157, 49158, 49159, 49160, 49161, 49162
        };
        bool bound = false;
        uint16_t initialPort = m_tcpPort;
        for (uint16_t cand : kPortCandidates) {
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = INADDR_ANY;
            addr.sin_port = htons(cand);
            if (bind(m_listenSock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != SOCKET_ERROR) {
                m_tcpPort = cand;
                bound = true;
                if (cand != initialPort) {
                    DESK2XR_LOG_WARN("[server] Default TCP port %u busy; bound fallback TCP port %u", initialPort, m_tcpPort);
                }
                break;
            }
        }
        if (!bound) {
            DESK2XR_LOG_ERR("[server] TCP bind failed on %u and all fallback ports (err=%d)", initialPort, WSAGetLastError());
            return false;
        }
        if (listen(m_listenSock, SOMAXCONN) == SOCKET_ERROR) {
            DESK2XR_LOG_ERR("[server] TCP listen port %u failed (err=%d)", m_tcpPort, WSAGetLastError());
            return false;
        }

        m_mdns.start(m_cfg.server_name, m_cfg.host_id, m_tcpPort);
        m_usbBridge.start(m_tcpPort);
        m_tsBridge.start(m_dataDir, m_cfg.server_name, m_tcpPort, m_udpPort, m_cfg.tailscale_enabled);
        m_udpThread = std::thread(&Desk2XRHostServer::udp_discovery_loop, this);

        auto localAddrs = get_local_ipv4_addresses();
        std::string addrList;
        for (size_t i = 0; i < localAddrs.size(); ++i) {
            if (i > 0) addrList += ", ";
            addrList += localAddrs[i];
        }
        DESK2XR_LOG_INFO("[server] Listening TCP %u / UDP %u | IPs=[%s] | vdd=%d | codec=%s",
                         m_tcpPort, m_udpPort, addrList.c_str(),
                         m_displayMgr.is_vdd_available() ? 1 : 0,
                         m_recommendedCodec.c_str());

        while (!m_stop.load()) {
            sockaddr_in clientAddr{};
            int addrLen = sizeof(clientAddr);
            SOCKET clientSock = accept(m_listenSock, reinterpret_cast<sockaddr*>(&clientAddr), &addrLen);
            if (clientSock == INVALID_SOCKET) {
                if (m_stop.load()) break;
                continue;
            }
            char ipBuf[INET_ADDRSTRLEN]{};
            inet_ntop(AF_INET, &clientAddr.sin_addr, ipBuf, sizeof(ipBuf));
            std::string clientIp(ipBuf[0] ? ipBuf : "unknown");
            {
                std::lock_guard<std::mutex> lk(m_clientExitMutex);
                if (m_stop.load()) {
                    closesocket(clientSock);
                    break;
                }
                m_activeClientThreads.fetch_add(1, std::memory_order_acq_rel);
                m_liveClientSocks.insert(clientSock);
            }
            try {
                std::thread(&Desk2XRHostServer::handle_client, this, clientSock, std::move(clientIp)).detach();
            } catch (...) {
                {
                    std::lock_guard<std::mutex> lk(m_clientExitMutex);
                    m_liveClientSocks.erase(clientSock);
                    m_activeClientThreads.fetch_sub(1, std::memory_order_acq_rel);
                }
                closesocket(clientSock);
                m_clientExitCv.notify_all();
            }
        }
        return true;
    }

private:
    void udp_discovery_loop();

    bool is_authorized(const std::string& headers, const std::string& target, std::string* outMatchedToken = nullptr) {
        std::string tok = get_query_param(target, "token");
        if (tok.empty()) {
            size_t pos = headers.find("Authorization:");
            if (pos == std::string::npos) pos = headers.find("authorization:");
            if (pos != std::string::npos) {
                size_t b = headers.find("Bearer ", pos);
                if (b != std::string::npos) {
                    size_t e = headers.find_first_of("\r\n", b + 7);
                    tok = headers.substr(b + 7, e - (b + 7));
                }
            }
        }
        if (tok.empty()) return false;
        std::lock_guard<std::mutex> lock(m_cfgMutex);
        for (const auto& t : m_cfg.paired_tokens) {
            if (constant_time_equals(t, tok)) {
                if (outMatchedToken) *outMatchedToken = tok;
                return true;
            }
        }
        return false;
    }

    bool handle_host_admin_route(
        SOCKET s,
        const std::string& method,
        const std::string& path,
        const std::string& target,
        const std::string& body,
        const std::string& clientIp
    );

    bool handle_display_route(
        SOCKET s,
        const std::string& method,
        const std::string& path,
        const std::string& body
    );

    bool handle_clipboard_route(
        SOCKET s,
        const std::string& method,
        const std::string& path,
        const std::string& target,
        const std::string& headerBlock,
        const std::string& body
    );

    void handle_client(SOCKET s, std::string clientIp) {
        struct ClientThreadExitGuard {
            Desk2XRHostServer* self;
            ~ClientThreadExitGuard() {
                {
                    std::lock_guard<std::mutex> lk(self->m_clientExitMutex);
                    self->m_activeClientThreads.fetch_sub(1, std::memory_order_acq_rel);
                }
                self->m_clientExitCv.notify_all();
            }
        } threadGuard{ this };
        struct SocketAutoClose {
            Desk2XRHostServer* self;
            SOCKET sock;
            ~SocketAutoClose() {
                if (sock != INVALID_SOCKET) {
                    {
                        std::lock_guard<std::mutex> lk(self->m_clientExitMutex);
                        self->m_liveClientSocks.erase(sock);
                    }
                    closesocket(sock);
                    sock = INVALID_SOCKET;
                }
            }
        } sockGuard{ this, s };

        try {
        int nodelay = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));

        std::string req;
        char chBuf[2048];
        size_t headerEnd = std::string::npos;
        while (req.size() < 32768) {
            int n = recv(s, chBuf, sizeof(chBuf), 0);
            if (n <= 0) {
                return;
            }
            req.append(chBuf, n);
            headerEnd = req.find("\r\n\r\n");
            if (headerEnd != std::string::npos) break;
        }
        if (headerEnd == std::string::npos) {
            return;
        }

        std::string headerBlock = req.substr(0, headerEnd);
        std::string preBody = req.substr(headerEnd + 4);

        if (clientIp == "127.0.0.1") {
            std::string tsSecret = extract_header_value(headerBlock, "x-desk2xr-tsbridge-secret");
            std::string tsPeer = extract_header_value(headerBlock, "x-desk2xr-tsbridge-peer");
            std::string verifiedPeer;
            if (!tsSecret.empty() && m_tsBridge.verify_bridge_headers(tsSecret, tsPeer, verifiedPeer)) {
                clientIp = verifiedPeer;
            }
        }

        size_t firstLineEnd = headerBlock.find("\r\n");
        std::string firstLine = (firstLineEnd == std::string::npos) ? headerBlock : headerBlock.substr(0, firstLineEnd);
        std::istringstream lineIss(firstLine);
        std::string method, target;
        lineIss >> method >> target;

        std::string path = target;
        size_t qPos = path.find('?');
        if (qPos != std::string::npos) path = path.substr(0, qPos);

        auto parseContentLength = [&]() -> long long {
            std::string clVal = extract_header_value(headerBlock, "content-length");
            if (clVal.empty()) return 0LL;
            return std::atoll(clVal.c_str());
        };
        auto readFullBody = [&](size_t maxBodyBytes, std::string& outBody) -> bool {
            outBody = preBody;
            long long cl = parseContentLength();
            if (cl < 0 || cl > static_cast<long long>(maxBodyBytes)) {
                send_http_json(s, 413, "Payload Too Large", "{\"ok\":false,\"error\":\"payload_too_large\"}");
                return false;
            }
            if (cl > 0) {
                size_t want = static_cast<size_t>(cl);
                outBody.reserve(want);
                std::vector<char> bodyBuf(32768);
                while (outBody.size() < want) {
                    size_t rem = want - outBody.size();
                    int toRead = static_cast<int>(std::min<size_t>(rem, bodyBuf.size()));
                    int n = recv(s, bodyBuf.data(), toRead, 0);
                    if (n <= 0) break;
                    outBody.append(bodyBuf.data(), static_cast<size_t>(n));
                }
            }
            return true;
        };

        if (method == "GET" && path == "/api/info") {
            auto addrs = get_effective_ipv4_addresses();
            bool usbWired = is_client_wired_usb(clientIp);
            auto upd = HostUpdater::instance().snapshot();
            const bool vrExp = pcvr_experimental_enabled();
            const bool vrStreaming = vrExp && m_vrHost.is_vr_streaming_active();
            const std::string vrAppName = vrStreaming ? m_vrHost.detect_active_vr_app_name() : std::string();
            std::ostringstream oss;
            oss << "{\"id\":\"" << json_escape(m_cfg.host_id) << "\","
                << "\"name\":\"" << json_escape(m_cfg.server_name) << "\","
                << upd.to_json_fields() << ","
                << "\"port\":" << m_tcpPort << ","
                << "\"recommended_codec\":\"" << json_escape(m_recommendedCodec) << "\","
                << "\"pcvr_experimental\":" << (vrExp ? "true" : "false") << ","
                << "\"vr_streaming\":" << (vrStreaming ? "true" : "false") << ","
                << "\"vr_app_name\":\"" << json_escape(vrAppName) << "\","
                << "\"vr_session_active\":" << (m_vrHost.is_session_active() ? "true" : "false") << ","
                << "\"usb_wired\":" << (usbWired ? "true" : "false") << ","
                << "\"addresses\":" << ipv4_list_to_json(addrs) << ","
                << "\"requires_pair\":true}";
            send_http_json(s, 200, "OK", oss.str());
            if (HostLogger::instance().should_log_throttled(
                    std::string("info:") + clientIp + (usbWired ? ":usb" : ":lan"), 10000)) {
                DESK2XR_LOG_INFO("[http] GET /api/info from=%s usb_wired=%d", clientIp.c_str(), usbWired ? 1 : 0);
            }
            return;
        }

        if (method == "POST" && path == "/api/pair") {
            if (is_host_currently_locked()) {
                DESK2XR_LOG_WARN("[pair] from=%s -> REJECTED 403 host_locked", clientIp.c_str());
                send_http_json(s, 403, "Forbidden", "{\"ok\":false,\"error\":\"host_locked\"}");
                return;
            }
            std::string body;
            if (!readFullBody(4096u, body)) return;
            std::string pin = extract_json_string(body, "pin");
            std::string otk = extract_json_string(body, "otk");
            std::string devName = extract_json_string(body, "device_name");
            std::function<void(const std::string&)> onPairedCb;
            std::string respJson;
            bool pairedOk = false;
            bool usedOtk = false;
            bool vddSnap = false;
            std::string codecSnap;
            {
                std::lock_guard<std::mutex> lock(m_cfgMutex);
                auto nowTP = std::chrono::steady_clock::now();
                if (nowTP < m_pairLockoutUntil) {
                    DESK2XR_LOG_WARN("[pair] from=%s -> REJECTED 429 too_many_attempts", clientIp.c_str());
                    send_http_json(s, 429, "Too Many Requests", "{\"ok\":false,\"error\":\"too_many_attempts\"}");
                    return;
                }
                bool otkValid = (!otk.empty() && constant_time_equals(otk, m_oneTimeKey));
                bool pinValid = (!pin.empty() && constant_time_equals(pin, m_cfg.pairing_pin));
                if (!otkValid && !pinValid) {
                    m_pairFailCount++;
                    if (m_pairFailCount >= 5) {
                        m_pairLockoutUntil = nowTP + std::chrono::seconds(60);
                        m_pairFailCount = 0;
                        m_oneTimeKey = random_hex(6);
                    }
                    DESK2XR_LOG_WARN("[pair] from=%s device=\"%s\" -> REJECTED 403 invalid_pin (otk_provided=%d, pin_provided=%d)",
                                     clientIp.c_str(), devName.empty() ? "Android XR" : devName.c_str(),
                                     !otk.empty() ? 1 : 0, !pin.empty() ? 1 : 0);
                    send_http_json(s, 403, "Forbidden", "{\"ok\":false,\"error\":\"invalid_pin\"}");
                    return;
                }
                m_pairFailCount = 0;
                usedOtk = otkValid;
                if (otkValid) {
                    m_oneTimeKey = random_hex(6);
                }
                std::string token = random_hex(24);
                m_cfg.paired_tokens.push_back(token);
                save_host_config(m_cfg);
                m_lastPairedDevice = devName.empty() ? "Android XR" : devName;
                onPairedCb = m_onPairedCallback;

                auto addrs = get_effective_ipv4_addresses();
                bool usbWired = is_client_wired_usb(clientIp);
                bool vdd = m_displayMgr.is_vdd_available();
                std::string codec = m_recommendedCodec.empty() ? detect_recommended_codec() : m_recommendedCodec;
                vddSnap = vdd;
                codecSnap = codec;
                pairedOk = true;
                std::ostringstream oss;
                oss << "{\"ok\":true,"
                    << "\"token\":\"" << token << "\","
                    << "\"id\":\"" << json_escape(m_cfg.host_id) << "\","
                    << "\"name\":\"" << json_escape(m_cfg.server_name) << "\","
                    << "\"usb_wired\":" << (usbWired ? "true" : "false") << ","
                    << "\"vdd_available\":" << (vdd ? "true" : "false") << ","
                    << "\"recommended_codec\":\"" << codec << "\","
                    << "\"addresses\":" << ipv4_list_to_json(addrs) << "}";
                respJson = oss.str();
            }
            if (pairedOk) {
                DESK2XR_LOG_INFO("[pair] from=%s device=\"%s\" method=%s -> SUCCESS (vdd=%d, codec=%s)",
                                 clientIp.c_str(),
                                 devName.empty() ? "Android XR" : devName.c_str(),
                                 usedOtk ? "otk" : "pin",
                                 vddSnap ? 1 : 0,
                                 codecSnap.c_str());
            }
            send_http_json(s, 200, "OK", respJson);
            if (onPairedCb) {
                onPairedCb(devName.empty() ? "Android XR" : devName);
            }
            return;
        }

        // Authenticate BEFORE reading any remaining request body to prevent pre-auth memory DoS
        std::string authToken;
        if (!is_authorized(headerBlock, target, &authToken)) {
            DESK2XR_LOG_WARN("[http] 401 Unauthorized %s %s from=%s", method.c_str(), path.c_str(), clientIp.c_str());
            send_http_json(s, 401, "Unauthorized", "{\"ok\":false,\"error\":\"unauthorized\"}");
            return;
        }
        m_displayMgr.touch_activity();

        if (method == "POST" && path == "/api/clipboard/files") {
            long long cl = parseContentLength();
            if (cl <= 0 || cl > static_cast<long long>(MAX_FILE_CLIPBOARD_SYNC_BYTES + 262144u)) {
                send_http_json(s, 413, "Payload Too Large", "{\"ok\":false,\"error\":\"payload_too_large\"}");
                return;
            }
            bool doPaste = (get_query_param(target, "paste") == "1");
            std::string err;
            if (!receive_and_set_clipboard_files_d2xf(s, preBody, static_cast<uint64_t>(cl), doPaste, err)) {
                send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                send_http_json(s, 200, "OK", "{\"ok\":true}");
            }
            return;
        }

        std::string body;
        {
            const size_t maxBodyBytes = (path == "/api/clipboard") ? MAX_CLIPBOARD_HTTP_BODY : 65536u;
            if (!readFullBody(maxBodyBytes, body)) return;
        }

        if (handle_host_admin_route(s, method, path, target, body, clientIp)) return;
        if (handle_display_route(s, method, path, body)) return;
        if (handle_clipboard_route(s, method, path, target, headerBlock, body)) return;

        if (method == "GET" && path == "/stream") {
            std::string encHdr = ascii_lower_copy(extract_header_value(headerBlock, "x-desk2xr-input-enc"));
            bool reqAesGcm = (encHdr.find("aes256gcm") != std::string::npos);
            std::string protoHdr = extract_header_value(headerBlock, "x-desk2xr-proto");
            bool reqProtoV2 = (!protoHdr.empty() && std::atoi(protoHdr.c_str()) >= 2);
            handle_stream_session(s, target, clientIp, authToken, reqAesGcm, reqProtoV2);
            return;
        }

        if (method == "GET" && path == "/input") {
            std::string encHdr = ascii_lower_copy(extract_header_value(headerBlock, "x-desk2xr-input-enc"));
            bool reqAesGcm = (encHdr.find("aes256gcm") != std::string::npos);
            std::string protoHdr = extract_header_value(headerBlock, "x-desk2xr-proto");
            bool reqProtoV2 = (!protoHdr.empty() && std::atoi(protoHdr.c_str()) >= 2);
            handle_input_session(s, target, clientIp, authToken, reqAesGcm, reqProtoV2);
            return;
        }

        if (method == "GET" && path == "/audio") {
            handle_audio_session(s, target, clientIp);
            return;
        }

        if (method == "GET" && path == "/kb_bridge") {
            int adbPort = std::atoi(get_query_param(target, "adb_port").c_str());
            int mousePct = std::atoi(get_query_param(target, "mouse_pct").c_str());
            int wheelPct = std::atoi(get_query_param(target, "wheel_pct").c_str());
            handle_kb_bridge_session(
                s, clientIp, adbPort,
                mousePct > 0 ? mousePct : 100,
                wheelPct > 0 ? wheelPct : 100
            );
            return;
        }

        if (method == "GET" && path == "/xr_view") {
            handle_xr_view_session(s, target, headerBlock, clientIp);
            return;
        }

        send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"not_found\"}");
        } catch (...) {
        }
    }

    void handle_vr_stream_session(SOCKET s, const std::string& target, const std::string& clientIp,
                                  const std::string& authToken, bool reqAesGcm, bool reqProtoV2) {
        if (!pcvr_experimental_enabled()) {
            send_http_json(s, 403, "Forbidden", "{\"ok\":false,\"error\":\"pcvr_experimental_disabled\"}");
            return;
        }

        const int tierReq = std::clamp(std::atoi(get_query_param(target, "tier").c_str()), 0, 3);
        const std::string lumStr = get_query_param(target, "luminance");
        const float lumReq = lumStr.empty() ? 1.0f : std::clamp(std::strtof(lumStr.c_str(), nullptr), 0.05f, 1.00f);
        const int cutoutReq = std::clamp(std::atoi(get_query_param(target, "cutout").c_str()), 0, 2);
        const bool testPatternReq = (get_query_param(target, "test_pattern") == "1" ||
                                     ascii_lower_copy(get_query_param(target, "test_pattern")) == "true");
        const std::string codecReq = get_query_param(target, "codec");
        VideoCodecPref codecPref = codecReq.empty() ? VideoCodecPref::HEVC_10 : codec_pref_from_string(codecReq);
        const int brReq = std::atoi(get_query_param(target, "bitrate").c_str());
        const uint32_t bitrate = (brReq >= 4000000 && brReq <= 120000000) ? static_cast<uint32_t>(brReq) : 36000000u;

        VrRuntimeConfig initCfg = m_vrHost.runtime_config();
        initCfg.qualityTier = vr_quality_tier_from_u32(static_cast<uint32_t>(tierReq));
        initCfg.vrLuminance = lumReq;
        initCfg.cutoutMode = static_cast<uint32_t>(cutoutReq);
        initCfg.testPattern = testPatternReq;
        {
            const std::string qTanH = get_query_param(target, "tan_h");
            const std::string qTanU = get_query_param(target, "tan_u");
            const std::string qTanD = get_query_param(target, "tan_d");
            const std::string qIpd = get_query_param(target, "ipd");
            const std::string qOverscan = get_query_param(target, "overscan");
            const std::string qFovZoom = get_query_param(target, "fov_zoom");
            if (!qTanH.empty() && !qTanU.empty() && !qTanD.empty()) {
                const float th = std::strtof(qTanH.c_str(), nullptr);
                const float tu = std::strtof(qTanU.c_str(), nullptr);
                const float td = std::strtof(qTanD.c_str(), nullptr);
                if (std::isfinite(th) && std::isfinite(tu) && std::isfinite(td) &&
                    th > 0.10f && tu > 0.10f && td > 0.10f) {
                    initCfg.optics.valid = true;
                    initCfg.optics.tanHalfH = th;
                    initCfg.optics.tanUp = tu;
                    initCfg.optics.tanDown = td;
                }
            }
            if (!qIpd.empty()) {
                const float v = std::strtof(qIpd.c_str(), nullptr);
                if (std::isfinite(v)) initCfg.optics.ipdMeters = v;
            }
            if (!qOverscan.empty()) {
                const float v = std::strtof(qOverscan.c_str(), nullptr);
                if (std::isfinite(v)) initCfg.optics.overscanScale = v;
            }
            if (!qFovZoom.empty()) {
                const float v = std::strtof(qFovZoom.c_str(), nullptr);
                if (std::isfinite(v)) initCfg.optics.hudFitScale = v;
            }
            initCfg.optics = vr_sanitize_optics(initCfg.optics);
        }
        m_vrHost.update_runtime_config(initCfg);
        uint64_t vrSessionGen = 0ULL;
        if (!m_vrHost.start_session(initCfg.qualityTier, &vrSessionGen)) {
            send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"vr_session_start_failed\"}");
            return;
        }

        struct VrSessionStopGuard {
            VrHostController* host;
            uint64_t sessionGen;
            ~VrSessionStopGuard() {
                if (host) {
                    host->stop_session(sessionGen);
                }
            }
        } vrStopGuard{ &m_vrHost, vrSessionGen };
        m_vrHost.start_pc_keyboard_hook();

        uint64_t udpKey = 0;
        fill_crypto_random(&udpKey, sizeof(udpKey));
        if (udpKey == 0) udpKey = 0x565244324B5831ULL;

        std::string encNonceHex;
        std::array<uint8_t, 32> aesKey{};
        bool encEnabled = false;
        bool useProtoV2 = false;
        V2SessionCiphers tcpV2;
        if (reqAesGcm && !authToken.empty()) {
            encNonceHex = random_hex(16);
            if (derive_input_aes256_key(authToken, encNonceHex, aesKey)) {
                encEnabled = true;
                if (reqProtoV2 && tcpV2.init(authToken, encNonceHex, D2X_DIR_C2H)) {
                    useProtoV2 = true;
                }
            }
        }

        std::ostringstream okHdrOss;
        okHdrOss << "HTTP/1.1 200 OK\r\n"
                 << "Content-Type: application/x-desk2xr-vr\r\n"
                 << "Cache-Control: no-cache\r\n"
                 << "X-Desk2XR-Tcp-Input: 1\r\n"
                 << "X-Desk2XR-Udp-Input: " << m_udpPort << ","
                 << std::hex << std::setw(16) << std::setfill('0') << udpKey << std::dec << "\r\n"
                 << "X-Desk2XR-Vr-Stream: 1\r\n";
        if (encEnabled) {
            okHdrOss << "X-Desk2XR-Input-Nonce: " << encNonceHex << "\r\n";
        }
        if (useProtoV2) {
            okHdrOss << "X-Desk2XR-Proto: 2\r\n";
        }
        okHdrOss << "\r\n";
        const std::string okHdrStr = okHdrOss.str();
        if (!send_all(s, okHdrStr.data(), okHdrStr.size())) {
            std::fill(aesKey.begin(), aesKey.end(), 0);
            return;
        }

        int nodelay = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));
        DWORD sndTimeout = 4000;
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&sndTimeout), sizeof(sndTimeout));

        std::atomic<bool> sessionAlive{ true };
        std::atomic<bool> forceIdr{ true };
        std::atomic<bool> clientFocused{ true };
        std::atomic<bool> cursorLocked{ false };
        std::atomic<bool> dynamicContent{ true };
        auto udpTarget = std::make_shared<UdpStreamTarget>();
        udpTarget->key = udpKey;
        udpTarget->authToken = authToken;
        udpTarget->useProtoV2.store(useProtoV2, std::memory_order_relaxed);
        udpTarget->streamSessionId = m_nextStreamSessionId.fetch_add(1, std::memory_order_relaxed);
        if (encEnabled) {
            std::lock_guard<std::mutex> clk(udpTarget->udpCryptoMtx);
            if (udpTarget->udpCipher.init(aesKey)) {
                udpTarget->encEnabled = true;
            }
            if (useProtoV2) {
                udpTarget->udpV2.init(authToken, encNonceHex, D2X_DIR_C2H);
            }
        }
        std::fill(aesKey.begin(), aesKey.end(), 0);

        const std::string streamKey = clientIp + "|vr|main";
        {
            std::lock_guard<std::mutex> lk(m_sessionsMutex);
            m_activeStreams.push_back({ streamKey, &sessionAlive, s, true, &clientFocused, &cursorLocked, udpTarget, nullptr, &dynamicContent });
        }
        struct ActiveStreamGuard {
            Desk2XRHostServer* self;
            std::string key;
            std::atomic<bool>* alive;
            ~ActiveStreamGuard() {
                if (!self) return;
                std::lock_guard<std::mutex> lk(self->m_sessionsMutex);
                self->m_activeStreams.erase(
                    std::remove_if(self->m_activeStreams.begin(), self->m_activeStreams.end(),
                        [&](const ActiveStream& a) { return a.key == key && a.alive == alive; }),
                    self->m_activeStreams.end());
            }
        } activeGuard{ this, streamKey, &sessionAlive };

        std::thread ctrlThread([&]() {
            DWORD rcvTimeout = 200;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&rcvTimeout), sizeof(rcvTimeout));
            while (sessionAlive.load(std::memory_order_acquire) && !m_stop.load(std::memory_order_acquire)) {
                uint32_t magic = 0;
                int n = recv(s, reinterpret_cast<char*>(&magic), sizeof(magic), 0);
                if (n == SOCKET_ERROR) {
                    int err = WSAGetLastError();
                    if (err == WSAETIMEDOUT) continue;
                    sessionAlive.store(false, std::memory_order_release);
                    break;
                }
                if (n <= 0) {
                    sessionAlive.store(false, std::memory_order_release);
                    break;
                }
                if (n < static_cast<int>(sizeof(magic))) {
                    if (!recv_exact(s, reinterpret_cast<uint8_t*>(&magic) + n, sizeof(magic) - static_cast<size_t>(n))) {
                        sessionAlive.store(false, std::memory_order_release);
                        break;
                    }
                }
                if (magic == KDE2_MAGIC && useProtoV2) {
                    Kde2Header k2h{};
                    k2h.magic = magic;
                    if (!recv_exact(s, reinterpret_cast<uint8_t*>(&k2h) + sizeof(magic), sizeof(Kde2Header) - sizeof(magic))) {
                        sessionAlive.store(false, std::memory_order_release);
                        break;
                    }
                    if (k2h.ver != D2X_PROTO_VER_2 || k2h.payload_len > D2X_V2_MAX_PAYLOAD) {
                        sessionAlive.store(false, std::memory_order_release);
                        break;
                    }
                    std::vector<uint8_t> ctAndTag(static_cast<size_t>(k2h.payload_len) + 16u);
                    if (!recv_exact(s, ctAndTag.data(), ctAndTag.size())) {
                        sessionAlive.store(false, std::memory_order_release);
                        break;
                    }
                    if (auto* ch = tcpV2.channel(k2h.chan)) {
                        std::vector<uint8_t> plain;
                        if (ch->decrypt_kde2(k2h, ctAndTag.data(), ctAndTag.data() + k2h.payload_len, plain)) {
                            if (k2h.chan == D2X_CHAN_CONTROL &&
                                k2h.type == D2X_TYPE_CTRL_VR_HMD_HAND_POSE &&
                                plain.size() == sizeof(D2xVrHmdPosePayload)) {
                                D2xVrHmdPosePayload vp{};
                                std::memcpy(&vp, plain.data(), sizeof(vp));
                                m_vrHost.update_hmd_pose(
                                    vp.pose_seq, vp.hmd_pos, vp.hmd_quat, vp.hmd_ang_vel, vp.hmd_lin_vel);
                            } else if (k2h.chan == D2X_CHAN_CONTROL &&
                                       k2h.type == D2X_TYPE_CTRL_VR_INPUT_STATE) {
                                if (plain.size() == sizeof(VrHandSkeletonWirePayload)) {
                                    VrHandSkeletonWirePayload wp{};
                                    std::memcpy(&wp, plain.data(), sizeof(wp));
                                    VrControllerState cs{};
                                    cs.valid = wp.valid ? 1u : 0u;
                                    std::memcpy(cs.aimPose, wp.aimPose, sizeof(cs.aimPose));
                                    std::memcpy(cs.gripPose, wp.gripPose, sizeof(cs.gripPose));
                                    cs.triggerVal = wp.triggerVal;
                                    cs.gripVal = wp.gripVal;
                                    cs.thumbstick[0] = wp.thumbstick[0];
                                    cs.thumbstick[1] = wp.thumbstick[1];
                                    cs.buttonsMask = wp.buttonsMask;
                                    cs.handConfidence = wp.handConfidence;
                                    cs.bonesValid = static_cast<uint32_t>(wp.flags & (kVrBoneFlagBonesValid | kVrBoneFlagSystemRayValid | kVrBoneFlagRawPose | kVrBoneFlagFingerAngles));
                                    if ((cs.bonesValid & kVrBoneFlagFingerAngles) != 0u) {
                                        vr_unpack_finger_angles(wp.bones, cs.fingerAngles);
                                    } else if ((cs.bonesValid & kVrBoneFlagBonesValid) != 0u) {
                                        for (uint32_t bi = 0; bi < kVrHandBoneCount; ++bi) {
                                            vr_unpack_compact_bone(wp.bones[bi], cs.bones[bi]);
                                        }
                                    }
                                    m_vrHost.update_controller_input(wp.side, cs);
                                } else if (plain.size() == sizeof(D2xVrInputStatePayload)) {
                                    D2xVrInputStatePayload ip{};
                                    std::memcpy(&ip, plain.data(), sizeof(ip));
                                    VrControllerState cs{};
                                    cs.valid = 1u;
                                    std::memcpy(cs.aimPose, ip.aim_pose, sizeof(cs.aimPose));
                                    std::memcpy(cs.gripPose, ip.grip_pose, sizeof(cs.gripPose));
                                    cs.triggerVal = ip.trigger_val;
                                    cs.gripVal = ip.grip_val;
                                    cs.thumbstick[0] = ip.thumbstick[0];
                                    cs.thumbstick[1] = ip.thumbstick[1];
                                    cs.buttonsMask = ip.buttons_mask;
                                    cs.handConfidence = ip.hand_confidence;
                                    m_vrHost.update_controller_input(ip.side, cs);
                                } else if (plain.size() == sizeof(VrKeyEventWirePayload)) {
                                    VrKeyEventWirePayload kp{};
                                    std::memcpy(&kp, plain.data(), sizeof(kp));
                                    m_vrHost.on_pc_key_for_vr(kp.vk, kp.down != 0u, 0ULL, (kp.flags & kVrKeyFlagExtended) != 0u);
                                } else if (plain.size() == sizeof(VrTurnImpulseWirePayload)) {
                                    VrTurnImpulseWirePayload tp{};
                                    std::memcpy(&tp, plain.data(), sizeof(tp));
                                    if (tp.magic == kVrTurnImpulseMagic) {
                                        if ((tp.flags & kVrMouseFlagHasButtons) != 0u) {
                                            const uint8_t bm = static_cast<uint8_t>((tp.flags >> 1) & 0x07u);
                                            m_vrHost.on_pc_mouse_buttons_for_vr(bm);
                                        }
                                        if ((tp.flags & kVrMouseFlagHasWheel) != 0u) {
                                            if (tp.dy != 0) {
                                                m_vrHost.on_pc_mouse_wheel_for_vr(tp.dy);
                                            }
                                            if (tp.dx != 0) {
                                                m_vrHost.on_pc_turn_delta_for_vr(tp.dx, 0);
                                            }
                                        } else if (tp.dx != 0 || tp.dy != 0) {
                                            m_vrHost.on_pc_turn_delta_for_vr(tp.dx, tp.dy);
                                        }
                                    }
                                }
                            } else if (k2h.chan == D2X_CHAN_CONTROL &&
                                       k2h.type == D2X_TYPE_CTRL_VR_SESSION_CONFIG &&
                                       plain.size() == sizeof(D2xVrSessionConfigPayload)) {
                                D2xVrSessionConfigPayload vc{};
                                std::memcpy(&vc, plain.data(), sizeof(vc));
                                VrRuntimeConfig nextCfg = m_vrHost.runtime_config();
                                nextCfg.qualityTier = vr_quality_tier_from_u32(vc.quality_tier);
                                nextCfg.cutoutMode = std::min<uint32_t>(vc.cutout_mode, 2u);
                                nextCfg.testPattern = (vc.test_pattern != 0u);
                                nextCfg.danceLock = (vc.dance_lock != 0u);
                                nextCfg.vrLuminance = std::clamp(vc.vr_luminance, 0.05f, 1.00f);
                                if ((vc.reserved & kVrCfgFlagCtrlModeValid) != 0u) {
                                    nextCfg.virtualCtrlMode = vr_virtual_ctrl_mode_from_u32(
                                        (static_cast<uint32_t>(vc.reserved) >> kVrCfgCtrlModeShift) & 0x3u);
                                }
                                if ((vc.reserved & kVrCfgFlagInputProfileValid) != 0u) {
                                    nextCfg.inputProfile = vr_input_profile_from_u32(
                                        (static_cast<uint32_t>(vc.reserved) >> kVrCfgInputProfileShift) & 0x3u);
                                }
                                if ((vc.reserved & kVrCfgFlagRightTurnValid) != 0u) {
                                    nextCfg.rightTurnMode = vr_right_turn_mode_from_u32(
                                        (static_cast<uint32_t>(vc.reserved) >> kVrCfgRightTurnShift) & 0x3u);
                                }
                                m_vrHost.update_runtime_config(nextCfg);
                                if ((vc.reserved & kVrCfgFlagFocusedValid) != 0u) {
                                    m_vrHost.set_vr_focused((vc.reserved & kVrCfgFlagFocusedValue) != 0u);
                                }
                                if ((vc.reserved & kVrCfgFlagMicMutedValid) != 0u) {
                                    m_vrHost.set_mic_muted((vc.reserved & kVrCfgFlagMicMutedValue) != 0u);
                                }
                                if ((vc.reserved & kVrCfgFlagTextModeValid) != 0u) {
                                    m_vrHost.set_vr_text_mode((vc.reserved & kVrCfgFlagTextModeValue) != 0u);
                                }
                                forceIdr.store(true, std::memory_order_release);
                            }
                        }
                    }
                    continue;
                }
                if (magic == KDI1_MAGIC) {
                    KdiPacket pkt{};
                    pkt.magic = magic;
                    if (!recv_exact(s, reinterpret_cast<uint8_t*>(&pkt) + sizeof(magic), sizeof(KdiPacket) - sizeof(magic))) {
                        sessionAlive.store(false, std::memory_order_release);
                        break;
                    }
                    if (pkt.cmd == KDI_CMD_REQUEST_IDR) {
                        forceIdr.store(true, std::memory_order_release);
                    }
                    continue;
                }
                sessionAlive.store(false, std::memory_order_release);
                break;
            }
        });

        struct SharedTexEntry {
            winrt::com_ptr<ID3D11Texture2D> tex;
        };

        winrt::com_ptr<ID3D11Device> d3dDev;
        winrt::com_ptr<ID3D11DeviceContext> d3dCtx;
        UINT d3dFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
        D3D_FEATURE_LEVEL obtained = D3D_FEATURE_LEVEL_11_0;
        HRESULT hrD3d = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, d3dFlags,
            levels, ARRAYSIZE(levels), D3D11_SDK_VERSION,
            d3dDev.put(), &obtained, d3dCtx.put());

        VrSbsGpuProcessor sbsProc;
        std::unordered_map<uint64_t, SharedTexEntry> sharedTexCache;
        VideoEncoderNVENC nvenc;
        VideoEncoderMF mfenc;
        bool useNvenc = false;

        auto openCachedShared = [&](uint64_t hVal) -> SharedTexEntry* {
            if (hVal == 0 || !d3dDev) return nullptr;
            auto it = sharedTexCache.find(hVal);
            if (it != sharedTexCache.end()) return &it->second;
            SharedTexEntry entry;
            HANDLE rawH = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(hVal));
            HRESULT hr = d3dDev->OpenSharedResource(rawH, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(entry.tex.put()));
            if (FAILED(hr) || !entry.tex) return nullptr;
            if (sharedTexCache.size() > 24) {
                sbsProc.clear_srv_cache();
                sharedTexCache.clear();
            }
            auto [insIt, ok] = sharedTexCache.emplace(hVal, std::move(entry));
            return ok ? &insIt->second : nullptr;
        };

        auto initVrEncoder = [&](const VrQualityTierSpec& spec) -> bool {
            nvenc.shutdown();
            mfenc.shutdown();
            useNvenc = false;
            if (!d3dDev || !d3dCtx) return false;
            if (nvenc.init(d3dDev.get(), d3dCtx.get(), spec.sbsWidth, spec.sbsHeight, spec.fps, bitrate, codecPref, spec.sbsWidth)) {
                useNvenc = true;
                DESK2XR_LOG_INFO("[vr] Encoder initialized: %s (%ux%u @ %ufps)",
                                 nvenc.encoder_name().c_str(), spec.sbsWidth, spec.sbsHeight, spec.fps);
                return true;
            }
            if (mfenc.init(d3dDev.get(), d3dCtx.get(), spec.sbsWidth, spec.sbsHeight, spec.fps, bitrate, codecPref, nullptr, spec.sbsWidth)) {
                useNvenc = false;
                DESK2XR_LOG_INFO("[vr] Encoder initialized: %s (%ux%u @ %ufps)",
                                 mfenc.encoder_name().c_str(), spec.sbsWidth, spec.sbsHeight, spec.fps);
                return true;
            }
            return false;
        };

        auto resolveActiveVrSpec = [](const VrRuntimeConfig& cfg) -> VrQualityTierSpec {
            VrQualityTierSpec s = vr_quality_tier_spec(cfg.qualityTier);
            uint32_t ew = s.eyeWidth;
            uint32_t eh = s.eyeHeight;
            vr_compute_optics_eye_resolution(cfg.qualityTier, cfg.optics, ew, eh);
            s.eyeWidth = ew;
            s.eyeHeight = eh;
            s.sbsWidth = ew * 2u;
            s.sbsHeight = eh;
            return s;
        };

        VrRuntimeConfig activeCfg = m_vrHost.runtime_config();
        VrQualityTierSpec activeSpec = resolveActiveVrSpec(activeCfg);
        bool pipelineReady = SUCCEEDED(hrD3d) && d3dDev && d3dCtx &&
                             sbsProc.init(d3dDev.get(), d3dCtx.get()) &&
                             initVrEncoder(activeSpec);
        if (!pipelineReady) {
            DESK2XR_LOG_ERR("[vr] Failed to initialize D3D11/VrSbsGpuProcessor/encoder (hr=0x%08lX)",
                            static_cast<unsigned long>(hrD3d));
            sessionAlive.store(false, std::memory_order_release);
        }

        uint32_t frameId = 0;
        uint64_t lastPresentSeq = 0;
        bool pendingResChanged = true;
        bool loggedFirstSteamVrFrame = false;
        VrIpcPresentPayload lastValidPresent{};
        bool hasValidPresent = false;
        std::chrono::steady_clock::time_point lastValidPresentAt{};
        bool hasLastSentQuat = false;
        VrQuat lastSentQuat{ 0.0f, 0.0f, 0.0f, 1.0f };
        VrFramePacer framePacer;
        framePacer.reset(std::clamp<uint32_t>(activeSpec.fps, 30u, 120u), vr_monotonic_now_ns());
        auto lastPerfLogAt = std::chrono::steady_clock::now();
        uint32_t perfFrames = 0;
        uint32_t perfReprojFrames = 0;
        float perfMaxAtwDeg = 0.0f;
        uint64_t perfBytes = 0;
        uint32_t lastComposedLayers = 0;
        const std::string codecLogName = codecReq.empty() ? "hevc10" : codecReq;
        try {
        while (pipelineReady && sessionAlive.load(std::memory_order_acquire) && !m_stop.load(std::memory_order_acquire)) {
            VrRuntimeConfig curCfg = m_vrHost.runtime_config();
            const VrQualityTierSpec nextSpec = resolveActiveVrSpec(curCfg);
            if (curCfg.qualityTier != activeCfg.qualityTier ||
                nextSpec.sbsWidth != activeSpec.sbsWidth ||
                nextSpec.sbsHeight != activeSpec.sbsHeight ||
                nextSpec.fps != activeSpec.fps) {
                activeCfg.qualityTier = curCfg.qualityTier;
                activeSpec = nextSpec;
                if (!initVrEncoder(activeSpec)) {
                    break;
                }
                framePacer.reset(std::clamp<uint32_t>(activeSpec.fps, 30u, 120u), vr_monotonic_now_ns());
                pendingResChanged = true;
                forceIdr.store(true, std::memory_order_release);
            }
            activeCfg = curCfg;

            const uint32_t targetFps = std::clamp<uint32_t>(activeSpec.fps, 30u, 120u);
            const uint32_t frameBudgetMs = std::max<uint32_t>(8u, 1000u / targetFps);
            const auto nowBeforeWait = std::chrono::steady_clock::now();
            const uint64_t nowBeforeWaitNs = vr_monotonic_now_ns();
            const bool canReproj = !activeCfg.testPattern &&
                                   hasValidPresent &&
                                   ((nowBeforeWait - lastValidPresentAt) <= std::chrono::milliseconds(250));
            auto nsToSteadyDeadline = [](uint64_t targetNs, uint64_t baseNowNs) {
                const uint64_t deltaNs = (targetNs > baseNowNs) ? (targetNs - baseNowNs) : 0ULL;
                return std::chrono::steady_clock::now() + std::chrono::nanoseconds(deltaNs);
            };
            VrIpcPresentPayload present{};
            uint64_t newPresentSeq = lastPresentSeq;
            bool gotPresent = false;
            if (!activeCfg.testPattern) {
                if (canReproj) {
                    const uint64_t reprojDeadlineNs = framePacer.next_reproj_deadline_ns(nowBeforeWaitNs);
                    gotPresent = m_vrHost.wait_for_present_until(
                        lastPresentSeq, nsToSteadyDeadline(reprojDeadlineNs, nowBeforeWaitNs), present, newPresentSeq);
                } else {
                    gotPresent = m_vrHost.wait_for_present(lastPresentSeq, 100u, present, newPresentSeq);
                }
            }
            if (gotPresent) {
                lastPresentSeq = newPresentSeq;
                if (present.layerCount > 0u || (present.leftHandle != 0 && present.rightHandle != 0)) {
                    lastValidPresent = present;
                    hasValidPresent = true;
                    lastValidPresentAt = std::chrono::steady_clock::now();
                    // Pace early real Presents (e.g., arriving right after a synthesized reproj)
                    // into the next display slot while picking up any even fresher Present.
                    const uint64_t earliestEmitNs = framePacer.earliest_present_emit_ns();
                    uint64_t paceNowNs = vr_monotonic_now_ns();
                    if (earliestEmitNs > paceNowNs) {
                        VrIpcPresentPayload newerPresent{};
                        uint64_t newerSeq = lastPresentSeq;
                        if (m_vrHost.wait_for_present_until(
                                lastPresentSeq, nsToSteadyDeadline(earliestEmitNs, paceNowNs), newerPresent, newerSeq)) {
                            lastPresentSeq = newerSeq;
                            if (newerPresent.layerCount > 0u || (newerPresent.leftHandle != 0 && newerPresent.rightHandle != 0)) {
                                present = newerPresent;
                                lastValidPresent = newerPresent;
                                lastValidPresentAt = std::chrono::steady_clock::now();
                            }
                        }
                    }
                }
            }

            const VrStateSlot st = m_vrHost.latest_state();
            const VrQuat targetQuat = vr_quat_normalize({ st.hmdPose[3], st.hmdPose[4], st.hmdPose[5], st.hmdPose[6] });
            VrIpcPresentPayload usePresent{};
            bool haveUsePresent = false;
            bool isSynthesizedReproj = false;
            if (gotPresent && (present.layerCount > 0u || (present.leftHandle != 0 && present.rightHandle != 0))) {
                usePresent = present;
                haveUsePresent = true;
            } else if (canReproj) {
                const bool poseMoved = !hasLastSentQuat || (vr_quat_angle_rad(lastSentQuat, targetQuat) >= 0.0005f);
                if (!poseMoved) {
                    framePacer.on_idle_skip(vr_monotonic_now_ns());
                    continue;
                }
                usePresent = lastValidPresent;
                haveUsePresent = true;
                isSynthesizedReproj = true;
            }
            const uint64_t emitStartNs = vr_monotonic_now_ns();

            ID3D11Texture2D* sbsTex = nullptr;
            bool usedTestPattern = false;
            uint32_t composeLayerCount = 0;
            ID3D11Texture2D* firstLayerSrcTex = nullptr;
            bool hasRenderedPose = false;
            float renderedPos[3]{};
            float renderedQuatArr[4]{};
            VrAtwWarpParams atwWarp{};

            if (activeCfg.testPattern) {
                usedTestPattern = true;
                lastComposedLayers = 0u;
                sbsTex = sbsProc.render_test_pattern_sbs(
                    activeSpec.sbsWidth, activeSpec.sbsHeight,
                    activeCfg.vrLuminance, activeCfg.cutoutMode,
                    &st.hmdPose[3], frameId);
                std::this_thread::sleep_for(std::chrono::milliseconds(frameBudgetMs));
            } else if (haveUsePresent) {
                // Swap textures are D3D11_RESOURCE_MISC_SHARED (no keyed mutex); vr_driver_dll.cpp owns syncTexture synchronization.
                VrSbsLayerInput layerInputs[kVrMaxSubmitLayers]{};
                if (usePresent.layerCount > 0u) {
                    const uint32_t n = std::min<uint32_t>(usePresent.layerCount, kVrMaxSubmitLayers);
                    for (uint32_t i = 0; i < n; ++i) {
                        const auto& lp = usePresent.layers[i];
                        if (lp.leftHandle == 0 || lp.rightHandle == 0) continue;
                        SharedTexEntry* le = openCachedShared(lp.leftHandle);
                        SharedTexEntry* re = openCachedShared(lp.rightHandle);
                        if (le && re && le->tex && re->tex) {
                            auto& dst = layerInputs[composeLayerCount++];
                            dst.leftTex = le->tex.get();
                            dst.rightTex = re->tex.get();
                            std::memcpy(dst.leftBounds, lp.leftBounds, sizeof(dst.leftBounds));
                            std::memcpy(dst.rightBounds, lp.rightBounds, sizeof(dst.rightBounds));
                        }
                    }
                } else {
                    SharedTexEntry* le = openCachedShared(usePresent.leftHandle);
                    SharedTexEntry* re = openCachedShared(usePresent.rightHandle);
                    if (le && re && le->tex && re->tex) {
                        auto& dst = layerInputs[composeLayerCount++];
                        dst.leftTex = le->tex.get();
                        dst.rightTex = re->tex.get();
                    }
                }
                if (composeLayerCount == 0u && isSynthesizedReproj) {
                    hasValidPresent = false;
                    continue;
                }
                if (composeLayerCount > 0u) {
                    hasRenderedPose = vr_mat34_to_pose(usePresent.hmdPoseMat34, renderedPos, renderedQuatArr);
                    if (hasRenderedPose) {
                        const VrProjectionResult proj = vr_compute_projection_from_optics(activeCfg.optics, activeSpec.tier);
                        atwWarp = vr_compute_atw_warp(
                            { renderedQuatArr[0], renderedQuatArr[1], renderedQuatArr[2], renderedQuatArr[3] },
                            targetQuat,
                            proj,
                            35.0f);
                    }
                    firstLayerSrcTex = layerInputs[0].leftTex;
                    sbsTex = sbsProc.compose_sbs_layers(
                        layerInputs, composeLayerCount,
                        activeSpec.sbsWidth, activeSpec.sbsHeight,
                        activeCfg.vrLuminance, activeCfg.cutoutMode,
                        &atwWarp);
                    lastComposedLayers = composeLayerCount;
                    if (sbsTex && !loggedFirstSteamVrFrame) {
                        loggedFirstSteamVrFrame = true;
                        D3D11_TEXTURE2D_DESC srcDesc{};
                        if (firstLayerSrcTex) firstLayerSrcTex->GetDesc(&srcDesc);
                        unsigned avgR = 0, avgG = 0, avgB = 0;
                        D3D11_TEXTURE2D_DESC stDesc{};
                        stDesc.Width = 16u;
                        stDesc.Height = 16u;
                        stDesc.MipLevels = 1u;
                        stDesc.ArraySize = 1u;
                        stDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                        stDesc.SampleDesc.Count = 1u;
                        stDesc.Usage = D3D11_USAGE_STAGING;
                        stDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                        winrt::com_ptr<ID3D11Texture2D> sampleTex;
                        if (SUCCEEDED(d3dDev->CreateTexture2D(&stDesc, nullptr, sampleTex.put())) && sampleTex) {
                            const UINT sx = (activeSpec.sbsWidth >= 64u) ? (activeSpec.sbsWidth / 4u - 8u) : 0u;
                            const UINT sy = (activeSpec.sbsHeight >= 32u) ? (activeSpec.sbsHeight / 2u - 8u) : 0u;
                            D3D11_BOX box{ sx, sy, 0u, sx + 16u, sy + 16u, 1u };
                            d3dCtx->CopySubresourceRegion(sampleTex.get(), 0u, 0u, 0u, 0u, sbsTex, 0u, &box);
                            D3D11_MAPPED_SUBRESOURCE map{};
                            if (SUCCEEDED(d3dCtx->Map(sampleTex.get(), 0u, D3D11_MAP_READ, 0u, &map))) {
                                uint64_t sumR = 0, sumG = 0, sumB = 0;
                                const uint8_t* base = static_cast<const uint8_t*>(map.pData);
                                for (UINT y = 0; y < 16u; ++y) {
                                    const uint8_t* row = base + static_cast<size_t>(y) * map.RowPitch;
                                    for (UINT x = 0; x < 16u; ++x) {
                                        sumB += row[x * 4u + 0u];
                                        sumG += row[x * 4u + 1u];
                                        sumR += row[x * 4u + 2u];
                                    }
                                }
                                d3dCtx->Unmap(sampleTex.get(), 0u);
                                avgR = static_cast<unsigned>(sumR / 256u);
                                avgG = static_cast<unsigned>(sumG / 256u);
                                avgB = static_cast<unsigned>(sumB / 256u);
                            }
                        }
                        DESK2XR_LOG_INFO("[vr] First live SteamVR frame received (tier=%u, %ux%u, layers=%u, src=%ux%u fmt=%u, sample_rgb=%u,%u,%u, codec=%s)",
                                         static_cast<unsigned>(activeSpec.tier),
                                         activeSpec.sbsWidth, activeSpec.sbsHeight,
                                         static_cast<unsigned>(composeLayerCount),
                                         srcDesc.Width, srcDesc.Height,
                                         static_cast<unsigned>(srcDesc.Format),
                                         avgR, avgG, avgB,
                                         codecLogName.c_str());
                    }
                }
            } else {
                // Idle SteamVR: send lightweight keepalive header instead of strobing the test pattern.
                KdvVrHeader ka{};
                ka.magic = KDVR_MAGIC;
                ka.flags = KDVR_FLAG_IDLE_KEEPALIVE;
                ka.quality_tier = static_cast<uint8_t>(activeSpec.tier);
                ka.pose_seq = st.poseSeq;
                ka.pts_us = vr_monotonic_now_ns() / 1000ULL;
                if (!send_all(s, &ka, sizeof(ka))) {
                    sessionAlive.store(false, std::memory_order_release);
                    break;
                }
                framePacer.reset(targetFps, vr_monotonic_now_ns());
                continue;
            }

            if (sbsTex) {
                if (forceIdr.exchange(false, std::memory_order_acq_rel)) {
                    if (useNvenc) nvenc.force_keyframe();
                    else mfenc.force_keyframe();
                }
                const uint64_t ptsUs = vr_monotonic_now_ns() / 1000ULL;
                EncodedFrame ef{};
                const bool encOk = useNvenc
                    ? nvenc.encode_bgra(sbsTex, activeSpec.sbsWidth, activeSpec.sbsHeight, ptsUs, ef)
                    : mfenc.encode_bgra(sbsTex, activeSpec.sbsWidth, activeSpec.sbsHeight, ptsUs, ef);

                if (encOk && !ef.data.empty()) {
                    uint8_t codecId = 0u;
                    if (ef.is_av1) codecId = 3u;
                    else if (ef.is_hevc && ef.is_10bit) codecId = 2u;
                    else if (ef.is_hevc) codecId = 1u;

                    uint16_t flags = 0u;
                    if (ef.is_keyframe) flags |= KDVR_FLAG_KEYFRAME;
                    if (pendingResChanged) {
                        flags |= KDVR_FLAG_RES_CHANGED;
                        pendingResChanged = false;
                    }
                    if (usedTestPattern) flags |= KDVR_FLAG_TEST_PATTERN;

                    KdvVrHeader hdr{};
                    hdr.magic = KDVR_MAGIC;
                    hdr.flags = flags;
                    hdr.width = ef.width;
                    hdr.height = ef.height;
                    hdr.codec_id = codecId;
                    hdr.quality_tier = static_cast<uint8_t>(activeSpec.tier);
                    hdr.frame_id = ++frameId;
                    if (atwWarp.enabled) {
                        hdr.pose_seq = st.poseSeq;
                        hdr.hmd_pos[0] = st.hmdPose[0];
                        hdr.hmd_pos[1] = st.hmdPose[1];
                        hdr.hmd_pos[2] = st.hmdPose[2];
                        hdr.hmd_quat[0] = targetQuat.x;
                        hdr.hmd_quat[1] = targetQuat.y;
                        hdr.hmd_quat[2] = targetQuat.z;
                        hdr.hmd_quat[3] = targetQuat.w;
                        lastSentQuat = targetQuat;
                        hasLastSentQuat = true;
                        perfMaxAtwDeg = std::max(perfMaxAtwDeg, atwWarp.deltaAngleDeg);
                    } else if (hasRenderedPose) {
                        hdr.pose_seq = usePresent.poseSeq;
                        hdr.hmd_pos[0] = renderedPos[0];
                        hdr.hmd_pos[1] = renderedPos[1];
                        hdr.hmd_pos[2] = renderedPos[2];
                        hdr.hmd_quat[0] = renderedQuatArr[0];
                        hdr.hmd_quat[1] = renderedQuatArr[1];
                        hdr.hmd_quat[2] = renderedQuatArr[2];
                        hdr.hmd_quat[3] = renderedQuatArr[3];
                        lastSentQuat = { renderedQuatArr[0], renderedQuatArr[1], renderedQuatArr[2], renderedQuatArr[3] };
                        hasLastSentQuat = true;
                    } else {
                        hdr.pose_seq = haveUsePresent ? usePresent.poseSeq : st.poseSeq;
                        hdr.hmd_quat[0] = st.hmdPose[3];
                        hdr.hmd_quat[1] = st.hmdPose[4];
                        hdr.hmd_quat[2] = st.hmdPose[5];
                        hdr.hmd_quat[3] = st.hmdPose[6];
                        hdr.hmd_pos[0] = st.hmdPose[0];
                        hdr.hmd_pos[1] = st.hmdPose[1];
                        hdr.hmd_pos[2] = st.hmdPose[2];
                        lastSentQuat = targetQuat;
                        hasLastSentQuat = true;
                    }
                    hdr.pts_us = ptsUs;
                    hdr.payload_len = static_cast<uint32_t>(ef.data.size());

                    if (!send_two_buffers(s, &hdr, sizeof(hdr), ef.data.data(), ef.data.size())) {
                        sessionAlive.store(false, std::memory_order_release);
                        break;
                    }
                    if (!usedTestPattern) {
                        framePacer.on_emit_started(emitStartNs, isSynthesizedReproj);
                    }
                    ++perfFrames;
                    if (isSynthesizedReproj) {
                        ++perfReprojFrames;
                    }
                    perfBytes += sizeof(hdr) + ef.data.size();
                    const auto nowPerf = std::chrono::steady_clock::now();
                    const double elapsedSec = std::chrono::duration<double>(nowPerf - lastPerfLogAt).count();
                    if (elapsedSec >= 5.0) {
                        const double fps = static_cast<double>(perfFrames) / elapsedSec;
                        const double reprojFps = static_cast<double>(perfReprojFrames) / elapsedSec;
                        const double mbps = (static_cast<double>(perfBytes) * 8.0) / (elapsedSec * 1000000.0);
                        DESK2XR_LOG_INFO("[vr] perf fps=%.1f reproj=%.1f max_atw_deg=%.2f mbps=%.2f layers=%u test_pattern=%u",
                                         fps, reprojFps, perfMaxAtwDeg, mbps, static_cast<unsigned>(lastComposedLayers),
                                         usedTestPattern ? 1u : 0u);
                        lastPerfLogAt = nowPerf;
                        perfFrames = 0;
                        perfReprojFrames = 0;
                        perfMaxAtwDeg = 0.0f;
                        perfBytes = 0;
                    }
                }
            }
        }
        } catch (const winrt::hresult_error& e) {
            DESK2XR_LOG_ERR("[vr] stream hresult exception: hr=0x%08lX %s",
                            static_cast<unsigned long>(e.code()),
                            wide_to_utf8(e.message().c_str()).c_str());
        } catch (const std::exception& e) {
            DESK2XR_LOG_ERR("[vr] stream exception: %s", e.what());
        } catch (...) {
            DESK2XR_LOG_ERR("[vr] stream unknown exception");
        }

        sessionAlive.store(false, std::memory_order_release);
        if (ctrlThread.joinable()) ctrlThread.join();

        // Explicit teardown order: shared handles & GPU shader -> encoders -> D3D11 device.
        sbsProc.shutdown();
        sharedTexCache.clear();
        nvenc.shutdown();
        mfenc.shutdown();
        d3dCtx = nullptr;
        d3dDev = nullptr;
    }

    void handle_stream_session(SOCKET s, const std::string& target, const std::string& clientIp,
                               const std::string& authToken = "", bool reqAesGcm = false, bool reqProtoV2 = false) {
        std::string type = get_query_param(target, "type");
        if (type == "vr") {
            handle_vr_stream_session(s, target, clientIp, authToken, reqAesGcm, reqProtoV2);
            return;
        }
        std::string id = url_decode_query_value(get_query_param(target, "id"));
        std::string shellMode = ascii_lower_copy(url_decode_query_value(get_query_param(target, "mode")));
        std::string codecReq = get_query_param(target, "codec");
        VideoCodecPref codecPref = codec_pref_from_string(codecReq);
        if (get_query_param(target, "av1") == "1") {
            codecPref = VideoCodecPref::AV1_8;
        }
        int fpsReq = std::atoi(get_query_param(target, "fps").c_str());
        int brReq = std::atoi(get_query_param(target, "bitrate").c_str());
        int maxEdgeReq = std::atoi(get_query_param(target, "max_edge").c_str());
        uint32_t fps = (fpsReq == 72) ? 72u : 60u;
        uint32_t bitrate = (brReq >= 2000000 && brReq <= 250000000) ? static_cast<uint32_t>(brReq) : 50000000u;
        uint32_t maxEdge = (maxEdgeReq >= 512 && maxEdgeReq <= 8192) ? static_cast<uint32_t>(maxEdgeReq) : 0u;

        const bool isWindow = (type == "window");
        const bool isTemporarySecureStream = (type == "secure");
        const bool isShellTaskbar = (type == "shell");
        const bool isShellFlyoutOnly = isShellTaskbar && (id == "flyout" || shellMode == "flyout");
        const bool isShellSystrayOnly = isShellTaskbar && !isShellFlyoutOnly && (shellMode == "systray");
        if (isShellTaskbar && id.empty()) {
            id = "taskbar";
        }
        if (isTemporarySecureStream && id.empty()) {
            id = "desktop";
        }
        HMONITOR targetHmon = nullptr;
        HWND targetHwnd = nullptr;
        RECT targetRect{};
        RECT shellMonRect{};
        RECT initialShellTrayRect{};
        std::string targetDeviceName;
        std::string targetLogicalId;
        int targetRefreshHz = 60;
        int targetDpiPercent = 100;

        if (isShellTaskbar) {
            if (isShellFlyoutOnly) {
                // Fast hardware H.264 init (~25ms) instead of heavier HEVC10 MFT init (~130ms).
                codecPref = VideoCodecPref::H264;
            }
            shell_taskbar_detail::ShellFlyoutWinEventWatcher::instance().ensure_started([this]() {
                wake_all_shell_taskbar_streams();
            });
            PcKeyboardBridgeSession::set_local_win_key_callback([this]() {
                on_win_key_shell_trigger();
            });
            auto mons = enumerate_monitors();
            MonitorSource shellMon{};
            if (!find_shell_taskbar_monitor_and_tray(mons, shellMon, initialShellTrayRect, m_displayMgr.staging_monitor_id())) {
                send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"shell_taskbar_not_found\"}");
                return;
            }
            targetHmon = shellMon.hmon;
            targetRect = shellMon.rect;
            shellMonRect = shellMon.rect;
            targetDeviceName = shellMon.device_name;
            targetLogicalId = shellMon.id;
            targetRefreshHz = shellMon.refresh_hz;
            targetDpiPercent = shellMon.dpi_percent;
        } else if (isTemporarySecureStream) {
            auto mons = enumerate_monitors();
            if (mons.empty()) {
                send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"monitor_not_found\"}");
                return;
            }
            const MonitorSource* prim = &mons[0];
            for (const auto& m : mons) {
                if (m.is_primary) {
                    prim = &m;
                    break;
                }
            }
            targetHmon = prim->hmon;
            targetRect = prim->rect;
            targetDeviceName = prim->device_name;
            targetLogicalId = prim->id;
            targetRefreshHz = prim->refresh_hz;
            targetDpiPercent = prim->dpi_percent;
        } else if (!isWindow) {
            auto mons = enumerate_monitors();
            for (const auto& m : mons) {
                if (m.id == id || m.device_name == id) {
                    targetHmon = m.hmon;
                    targetRect = m.rect;
                    targetDeviceName = m.device_name;
                    targetLogicalId = m.id;
                    targetRefreshHz = m.refresh_hz;
                    targetDpiPercent = m.dpi_percent;
                    break;
                }
            }
            if (!targetHmon && !id.empty() && std::isdigit(static_cast<unsigned char>(id[0]))) {
                size_t idx = static_cast<size_t>(std::atoi(id.c_str()));
                if (idx < mons.size()) {
                    targetHmon = mons[idx].hmon;
                    targetRect = mons[idx].rect;
                    targetDeviceName = mons[idx].device_name;
                    targetLogicalId = mons[idx].id;
                    targetRefreshHz = mons[idx].refresh_hz;
                    targetDpiPercent = mons[idx].dpi_percent;
                }
            }
            if (!targetHmon) {
                send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"monitor_not_found\"}");
                return;
            }
        } else {
            auto wins = enumerate_windows();
            for (const auto& w : wins) {
                if (w.id == id) {
                    targetHwnd = w.hwnd;
                    targetRect = w.rect;
                    break;
                }
            }
            if (!targetHwnd) {
                DESK2XR_LOG_INFO("[stream] 404 window_not_found id=%s (%s)", id.c_str(), clientIp.c_str());
                send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"window_not_found\"}");
                return;
            }
            const bool hostLockedAtStart = is_host_currently_locked();
            if (!hostLockedAtStart) {
                if (IsIconic(targetHwnd)) {
                    ShowWindow(targetHwnd, SW_RESTORE);
                    Sleep(30);
                    if (FAILED(DwmGetWindowAttribute(targetHwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &targetRect, sizeof(targetRect)))) {
                        GetWindowRect(targetHwnd, &targetRect);
                    }
                }
                m_workspaceMgr.ensure_window_settled_before_stream(targetHwnd, &targetRect);
                auto protectedStreamHwnds = collect_active_streamed_window_hwnds();
                force_app_window_foreground_and_z_top(
                    targetHwnd,
                    nullptr,
                    [&protectedStreamHwnds](HWND hw) {
                        return SysBridgeClient::instance().focus_window(hw, protectedStreamHwnds);
                    }
                );
                if (clamp_app_window_inside_work_area(
                        targetHwnd,
                        /*ignoreMouseButtons=*/true,
                        nullptr,
                        nullptr,
                        [](HWND hw, int x, int y, int cx, int cy, UINT fl) {
                            return SysBridgeClient::instance().set_window_pos(hw, x, y, cx, cy, fl);
                        })) {
                    Sleep(20);
                    if (FAILED(DwmGetWindowAttribute(targetHwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &targetRect, sizeof(targetRect)))) {
                        GetWindowRect(targetHwnd, &targetRect);
                    }
                }
            }
        }

        StreamGpuResources gpu;
        if (!create_d3d_context(gpu.d3d, isWindow ? nullptr : targetHmon)) {
            send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"d3d_init_failed\"}");
            return;
        }

        struct XrViewAppCaptureGuard {
            HWND hwnd = nullptr;
            explicit XrViewAppCaptureGuard(HWND h) {
                if (h && is_xr_view_preview_hwnd(h)) {
                    hwnd = h;
                    XrViewWindow::acquire_app_window_capture(h);
                }
            }
            ~XrViewAppCaptureGuard() {
                if (hwnd) {
                    XrViewWindow::release_app_window_capture(hwnd);
                }
            }
        } xrViewCapGuard{ isWindow ? targetHwnd : nullptr };

        bool initialRawSecure = !isWindow &&
            (isTemporarySecureStream || SysBridgeClient::instance().is_raw_secure_desktop_active() || is_input_desktop_or_lock_cover_active());

        WgcCapture cap;
        WgcCapture popupMonCap;
        HMONITOR popupMonHmon = nullptr;
        RECT popupMonRect{};
        winrt::com_ptr<ID3D11Texture2D> popupMonFrameCopy;
        uint64_t lastPopupMonSeq = 0;
        bool popupMonActive = false;
        bool hadActivePopupsLastIter = false;
        auto popupsEmptySinceTp = std::chrono::steady_clock::now();
        std::vector<RECT> activePopupClipRects;
        std::vector<RECT> lastCompositedPopupClipRects;
        RECT activePopupUnionRect{};
        size_t lastLoggedPopupRectCount = 0;
        auto resetPopupMonOverlay = [&]() {
            popupMonCap.stop();
            popupMonFrameCopy = nullptr;
            popupMonActive = false;
            popupMonHmon = nullptr;
            lastPopupMonSeq = 0;
            activePopupUnionRect = RECT{};
            lastCompositedPopupClipRects.clear();
            gpu.popupChangeDet.reset();
        };
        bool started = false;
        bool gotWgcFrame = false;
        if (!initialRawSecure && !isTemporarySecureStream) {
            started = isWindow ? cap.start_window(gpu.d3d, targetHwnd) : cap.start_monitor(gpu.d3d, targetHmon);
            gotWgcFrame = started && cap.wait_first_frame(3000);
        }
        bool wgcNeedsInitialBind = false;

        bool isWiredUsb = is_client_wired_usb(clientIp);
        bool isTailscaleIp = !isWiredUsb && is_tailscale_cgnat_ip(clientIp);
        SocketTcpSnapshot initTcp = query_socket_tcp_info(s);
        uint32_t multiMonDefaultBr = (!isWiredUsb && enumerate_monitors_cached(m_displayMgr.topology_epoch(), 1000).size() >= 2 && bitrate == 50000000u)
            ? 30000000u : bitrate;
        uint8_t initTier = isWiredUsb ? StreamAbrController::TIER_USB : StreamAbrController::TIER_LAN;
        uint32_t effectiveBitrate = multiMonDefaultBr;
        if (!isWiredUsb && initTcp.valid && initTcp.rttUs >= 45000u) {
            initTier = StreamAbrController::TIER_WAN_RELAY;
            effectiveBitrate = std::min(multiMonDefaultBr, 6000000u);
        } else if (!isWiredUsb && initTcp.valid && initTcp.rttUs >= 12000u) {
            initTier = StreamAbrController::TIER_TAILSCALE_DIRECT;
            effectiveBitrate = std::min(multiMonDefaultBr, 30000000u);
        } else if (isTailscaleIp) {
            initTier = StreamAbrController::TIER_TAILSCALE_DIRECT;
            effectiveBitrate = std::min(multiMonDefaultBr, 45000000u);
        }
        auto abr = std::make_shared<StreamAbrController>(isWiredUsb, effectiveBitrate, bitrate, initTier, isTailscaleIp);
        VideoEncoder enc;
        uint32_t curW = 0, curH = 0;
        uint64_t initSeq = 0;
        auto clearFrameCopyBlack = [&]() {
            if (!gpu.frameCopy || !gpu.d3d.device || !gpu.d3d.context) return;
            winrt::com_ptr<ID3D11RenderTargetView> rtv;
            if (SUCCEEDED(gpu.d3d.device->CreateRenderTargetView(gpu.frameCopy.get(), nullptr, rtv.put()))) {
                const float blackRgba[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
                gpu.d3d.context->ClearRenderTargetView(rtv.get(), blackRgba);
            }
        };
        ShellTaskbarRegionState shellState{};
        RECT lastFlyoutUnionRect{};
        RECT settledFlyoutUnionRect{};
        std::vector<RECT> lastFlyoutRects;
        uint32_t flyoutEncW = 0, flyoutEncH = 0;
        uint32_t pendingFlyoutW = 0, pendingFlyoutH = 0;
        std::chrono::steady_clock::time_point pendingFlyoutSinceTp{};
        const bool useSystrayGpuCrop = isShellSystrayOnly && reqAesGcm && reqProtoV2 && !authToken.empty();
        RECT settledSystrayUnionRect{ 0, 0, 0, 0 };
        RECT systrayCropScreenRect{ 0, 0, 0, 0 };
        RECT lastEncodedSystrayRect{ 0, 0, 0, 0 };
        RECT lastSentSystrayOriginRc{ 0, 0, 0, 0 };
        bool hasPendingSystrayShrink = false;
        std::chrono::steady_clock::time_point pendingSystrayShrinkSinceTp{};
        bool systrayPostRebindWgcCheckPending = false;
        bool systrayPostRebindForcedFresh = false;
        uint64_t systrayPostRebindBaselineSeq = 0;
        std::chrono::steady_clock::time_point systrayPostRebindAtTp{};
        uint32_t systrayEncW = 0, systrayEncH = 0;
        bool systrayCropActive = false;
        WindowMinorResizeDebouncer winResizeDebouncer;
        bool hasFlyoutClosedSince = false;
        std::chrono::steady_clock::time_point flyoutClosedSinceTp{};
        bool flyoutHadShellForeground = false;
        bool lastShellFlyoutOpen = false;
        bool hasSentShellViewport = false;
        D2xShellViewportPayload lastSentShellViewport{};
        auto lastShellPollTp = std::chrono::steady_clock::now() - std::chrono::seconds(1);
        auto refreshShellState = [&](const RECT& curMonRect, HMONITOR curHmon) {
            if (!isShellTaskbar) return;
            MonitorSource sm{};
            sm.hmon = curHmon;
            sm.rect = curMonRect;
            sm.width = curMonRect.right - curMonRect.left;
            sm.height = curMonRect.bottom - curMonRect.top;
            sm.dpi_percent = targetDpiPercent;
            RECT trayRc = initialShellTrayRect;
            HWND trayHwnd = FindWindowW(L"Shell_TrayWnd", nullptr);
            if (trayHwnd) {
                RECT rawTray{};
                if (GetWindowRect(trayHwnd, &rawTray)) {
                    RECT clipped{};
                    if (shell_taskbar_detail::intersect_rect_nonempty(rawTray, curMonRect, clipped) &&
                        (clipped.bottom - clipped.top) >= 20 && (clipped.right - clipped.left) >= 120) {
                        trayRc = clipped;
                    }
                }
            }
            RECT clippedTray{};
            if (!shell_taskbar_detail::intersect_rect_nonempty(trayRc, curMonRect, clippedTray)) {
                const int dpi = std::max(100, targetDpiPercent);
                const LONG stripH = std::max<LONG>(40, (48L * dpi) / 100L);
                clippedTray = RECT{
                    curMonRect.left,
                    std::max<LONG>(curMonRect.top, curMonRect.bottom - stripH),
                    curMonRect.right,
                    curMonRect.bottom
                };
            }
            shellState = collect_shell_taskbar_regions(sm, clippedTray);
        };
        uint32_t initEncW = 0, initEncH = 0;
        if (gotWgcFrame && cap.copy_latest_frame(gpu.d3d.device.get(), gpu.d3d.context.get(), gpu.frameCopy, curW, curH, initSeq)) {
            initEncW = curW;
            initEncH = curH;
            if (isShellTaskbar) {
                refreshShellState(shellMonRect, targetHmon);
                if (isShellFlyoutOnly) {
                    for (int waitIdx = 0; waitIdx < 20 && !shellState.hasActiveFlyout && !m_stop.load(); ++waitIdx) {
                        Sleep(10);
                        refreshShellState(shellMonRect, targetHmon);
                    }
                    if (!shellState.hasActiveFlyout) {
                        DESK2XR_LOG_INFO("[stream] 404 flyout_not_open (%s)", clientIp.c_str());
                        send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"flyout_not_open\"}");
                        return;
                    }
                    RECT cropScreenRc{};
                    uint32_t cropW = 0, cropH = 0;
                    if (!crop_shell_flyout_gpu_texture(
                            gpu.d3d.device.get(), gpu.d3d.context.get(),
                            gpu.frameCopy.get(), curW, curH,
                            shellMonRect, shellState.flyoutUnionRect, shellState.flyoutRects,
                            gpu.shellMaskedTex, gpu.shellMaskedRtv,
                            cropScreenRc, cropW, cropH)) {
                        send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"flyout_crop_failed\"}");
                        return;
                    }
                    targetRect = cropScreenRc;
                    lastFlyoutUnionRect = shellState.flyoutUnionRect;
                    settledFlyoutUnionRect = shellState.flyoutUnionRect;
                    lastFlyoutRects = shellState.flyoutRects;
                    flyoutEncW = cropW;
                    flyoutEncH = cropH;
                    pendingFlyoutW = 0;
                    pendingFlyoutH = 0;
                    initEncW = cropW;
                    initEncH = cropH;
                    lastShellFlyoutOpen = true;
                    lastShellPollTp = std::chrono::steady_clock::now();
                } else {
                    lastShellFlyoutOpen = shellState.hasActiveFlyout;
                    lastShellPollTp = std::chrono::steady_clock::now();
                    if (useSystrayGpuCrop && shellState.systrayRect.right > shellState.systrayRect.left &&
                        shellState.systrayRect.bottom > shellState.systrayRect.top) {
                        settledSystrayUnionRect = make_padded_systray_crop_union(shellMonRect, shellState.systrayRect);
                        const std::vector<RECT> trayOnlyRects{ shellState.systrayRect };
                        if (crop_shell_flyout_gpu_texture(
                                gpu.d3d.device.get(), gpu.d3d.context.get(),
                                gpu.frameCopy.get(), curW, curH,
                                shellMonRect, settledSystrayUnionRect, trayOnlyRects,
                                gpu.shellMaskedTex, gpu.shellMaskedRtv,
                                systrayCropScreenRect, systrayEncW, systrayEncH,
                                256u, 256u)) {
                            systrayCropActive = true;
                            targetRect = systrayCropScreenRect;
                            initEncW = systrayEncW;
                            initEncH = systrayEncH;
                        }
                    }
                    if (!systrayCropActive) {
                        const RECT baseMaskRect = isShellSystrayOnly
                            ? shellState.systrayRect
                            : shellState.trayRect;
                        const std::vector<RECT> emptyFlyouts;
                        apply_shell_taskbar_gpu_mask(
                            gpu.d3d.device.get(), gpu.d3d.context.get(),
                            gpu.frameCopy.get(), curW, curH,
                            shellMonRect, baseMaskRect,
                            isShellSystrayOnly ? emptyFlyouts : shellState.flyoutRects,
                            gpu.shellMaskedTex, gpu.shellMaskedRtv
                        );
                    }
                }
            }
        } else if (initialRawSecure) {
            if (isShellTaskbar && useSystrayGpuCrop) {
                curW = 640u;
                curH = 256u;
            } else {
                curW = static_cast<uint32_t>(std::max<LONG>(64, targetRect.right - targetRect.left));
                curH = static_cast<uint32_t>(std::max<LONG>(64, targetRect.bottom - targetRect.top));
            }
            initEncW = curW;
            initEncH = curH;
            D3D11_TEXTURE2D_DESC td{};
            td.Width = curW;
            td.Height = curH;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            if (FAILED(gpu.d3d.device->CreateTexture2D(&td, nullptr, gpu.frameCopy.put()))) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"d3d_init_failed\"}");
                return;
            }
            clearFrameCopyBlack();
            wgcNeedsInitialBind = !isTemporarySecureStream;
        } else {
            send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"capture_start_failed\"}");
            return;
        }
        if (!enc.init(gpu.d3d.device.get(), gpu.d3d.context.get(), initEncW, initEncH, fps, effectiveBitrate,
                      codecPref, gpu.d3d.hasAdapterLuid ? &gpu.d3d.adapterLuid : nullptr, maxEdge)) {
            send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"encoder_init_failed\"}");
            return;
        }
        enc.force_keyframe();
        DESK2XR_LOG_INFO("[stream] START %s:%s (%s) transport=%s codec=%s hw=%d encoder=%s %ux%u @ %u bps (max_edge=%u)",
                         type.c_str(), id.c_str(), clientIp.c_str(),
                         isWiredUsb ? "USB" : "LAN",
                         enc.is_av1() ? "AV1" : (enc.is_10bit() ? "HEVC10" : (enc.is_hevc() ? "HEVC" : "H264")),
                         enc.is_hardware() ? 1 : 0,
                         enc.encoder_name().c_str(),
                         enc.enc_width(), enc.enc_height(), effectiveBitrate, maxEdge);

        int sndBuf = isWiredUsb ? 524288 : 131072;
        setsockopt(s, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&sndBuf), sizeof(sndBuf));

        uint64_t udpKey = 0;
        try {
            udpKey = std::stoull(random_hex(8), nullptr, 16);
        } catch (...) {}
        if (udpKey == 0) udpKey = 1;

        bool encEnabled = false;
        bool useProtoV2 = false;
        std::string encNonceHex;
        std::array<uint8_t, 32> aesKey{};
        InputAesGcmCipher tcpCipher;
        V2SessionCiphers tcpV2;
        V2SessionCiphers tcpH2C;
        if (reqAesGcm && !authToken.empty() && generate_random_nonce_hex(encNonceHex) &&
            derive_input_aes256_key(authToken, encNonceHex, aesKey) && tcpCipher.init(aesKey)) {
            encEnabled = true;
            if (reqProtoV2 && tcpV2.init(authToken, encNonceHex, D2X_DIR_C2H)) {
                useProtoV2 = true;
                tcpH2C.init(authToken, encNonceHex, D2X_DIR_H2C);
            }
        }

        std::ostringstream okHdrOss;
        okHdrOss << "HTTP/1.1 200 OK\r\n"
                 << "Content-Type: application/x-desk2xr-h264\r\n"
                 << "Cache-Control: no-cache\r\n"
                 << "X-Desk2XR-Tcp-Input: 1\r\n"
                 << "X-Desk2XR-Udp-Input: " << m_udpPort << ","
                 << std::hex << std::setw(16) << std::setfill('0') << udpKey << std::dec << "\r\n";
        if (encEnabled) {
            okHdrOss << "X-Desk2XR-Input-Nonce: " << encNonceHex << "\r\n";
        }
        if (useProtoV2) {
            okHdrOss << "X-Desk2XR-Proto: 2\r\n";
        }
        okHdrOss << "\r\n";
        std::string okHdrStr = okHdrOss.str();

        std::atomic<bool> sessionAlive{ true };
        std::atomic<bool> forceIdrFlag{ false };
        std::atomic<uint16_t> clientFpsCap{ 0 };
        auto now_steady_ms = []() -> int64_t {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()
            ).count();
        };
        auto udpTarget = std::make_shared<UdpStreamTarget>();
        udpTarget->key = udpKey;
        udpTarget->authToken = authToken;
        udpTarget->abr = abr;
        udpTarget->isWindowStream.store(isWindow, std::memory_order_relaxed);
        udpTarget->isShellTaskbarStream.store(isShellTaskbar, std::memory_order_relaxed);
        udpTarget->useProtoV2.store(useProtoV2, std::memory_order_relaxed);
        udpTarget->lastInputMs.store(now_steady_ms());
        udpTarget->set_capture_wake_fn([&cap]() { cap.wake(); });
        if (encEnabled) {
            std::lock_guard<std::mutex> clk(udpTarget->udpCryptoMtx);
            if (udpTarget->udpCipher.init(aesKey)) {
                udpTarget->encEnabled = true;
            }
            if (useProtoV2) {
                udpTarget->udpV2.init(authToken, encNonceHex, D2X_DIR_C2H);
            }
        }
        std::fill(aesKey.begin(), aesKey.end(), 0);
        {
            std::lock_guard<std::mutex> ulk(udpTarget->rectMtx);
            udpTarget->liveRect = targetRect;
            if (isShellTaskbar) {
                udpTarget->shellTrayRect = isShellFlyoutOnly
                    ? RECT{ 0, 0, 0, 0 }
                    : (shellState.available
                        ? (isShellSystrayOnly
                            ? (shellState.hasActiveFlyout ? RECT{ 0, 0, 0, 0 } : shellState.systrayRect)
                            : shellState.trayRect)
                        : initialShellTrayRect);
                udpTarget->shellFlyoutRects = shellState.flyoutRects;
            }
        }
        std::mutex rectMutex;
        auto getLiveRect = [&]() -> RECT {
            std::lock_guard<std::mutex> lk(rectMutex);
            return targetRect;
        };
        auto setLiveRect = [&](const RECT& r) {
            {
                std::lock_guard<std::mutex> lk(rectMutex);
                targetRect = r;
            }
            std::lock_guard<std::mutex> ulk(udpTarget->rectMtx);
            udpTarget->liveRect = r;
        };

        std::string streamKey = clientIp + "|" + type + "|" + id;
        std::atomic<bool> clientWindowFocused{ false };
        std::atomic<bool> streamCursorLocked{ false };
        std::atomic<int64_t> lastStreamInputMs{ now_steady_ms() };
        std::atomic<int64_t> unfocusedSinceMs{ 0 };
        std::atomic<bool> streamDynamicContent{ false };
        GpuWindowMotionProbe motionProbe;
        WindowMotionClassifier motionClassifier;
        uint64_t lastMotionProbeSeq = 0;
        int64_t lastMotionProbeMs = 0;
        HeldKeysTracker heldKeys;
        const uint64_t streamSessionId = m_nextStreamSessionId.fetch_add(1);
        udpTarget->streamSessionId = streamSessionId;
        std::atomic<HMONITOR> liveHmon{ targetHmon };
        std::atomic<bool> streamShowingSecure{ false };
        std::mutex secureGeomMtx;
        RECT secureViewport{ 0, 0, 0, 0 };
        RECT secureCapRect{ 0, 0, 0, 0 };
        std::atomic<uint32_t> secureStreamW{ curW };
        std::atomic<uint32_t> secureStreamH{ curH };

        auto resolveRealtimeTargetRect = [&](bool allowEnumFallback) -> RECT {
            if (isShellFlyoutOnly || systrayCropActive) {
                return getLiveRect();
            }
            if (isWindow) {
                RECT wr = getLiveRect();
                if (IsWindow(targetHwnd)) {
                    if (FAILED(DwmGetWindowAttribute(targetHwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &wr, sizeof(wr)))) {
                        GetWindowRect(targetHwnd, &wr);
                    }
                    setLiveRect(wr);
                }
                return wr;
            }
            HMONITOR hm = liveHmon.load();
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (hm && GetMonitorInfoW(hm, &mi)) {
                setLiveRect(mi.rcMonitor);
                return mi.rcMonitor;
            }
            if (allowEnumFallback && (!targetLogicalId.empty() || !targetDeviceName.empty())) {
                auto mons = enumerate_monitors();
                for (const auto& m : mons) {
                    bool match = !targetLogicalId.empty()
                        ? (m.id == targetLogicalId)
                        : (!targetDeviceName.empty() && m.device_name == targetDeviceName);
                    if (match) {
                        liveHmon.store(m.hmon);
                        setLiveRect(m.rect);
                        return m.rect;
                    }
                }
            }
            return getLiveRect();
        };

        struct StreamSessionGuard {
            std::mutex& mtx;
            std::vector<ActiveStream>& list;
            std::atomic<bool>& anyFocusedFlag;
            std::atomic<bool>& anyFocusedCursorLockedFlag;
            std::atomic<uint64_t>& activePointerStreamId;
            std::atomic<bool>& alive;
            SOCKET sock;
            HeldKeysTracker& keys;
            TouchInjector& touch;
            uint64_t touchSessionId;
            DeckModifierController& deckCtrl;
            GamepadController& gamepadCtrl;
            std::shared_ptr<UdpStreamTarget> udpTarget;
            std::thread readerThread;
            bool registered = false;
            ~StreamSessionGuard() {
                alive.store(false);
                {
                    uint64_t expSid = touchSessionId;
                    activePointerStreamId.compare_exchange_strong(expSid, 0, std::memory_order_relaxed);
                }
                if (udpTarget) {
                    udpTarget->alive.store(false);
                    udpTarget->clear_capture_wake_fn();
                    udpTarget->clear_input_dispatchers_and_close_aux();
                    udpTarget->relMouse.release_all();
                }
                bool anyVideoLeft = false;
                std::vector<HWND> remainingWindowHwnds;
                if (registered) {
                    {
                        std::lock_guard<std::mutex> lock(mtx);
                        list.erase(
                            std::remove_if(list.begin(), list.end(),
                                           [&](const ActiveStream& a) { return a.alive == &alive; }),
                            list.end()
                        );
                        bool any = false;
                        bool anyLocked = false;
                        for (const auto& a : list) {
                            if (a.isVideo && a.alive && a.alive->load()) {
                                anyVideoLeft = true;
                                if (a.windowHwnd) remainingWindowHwnds.push_back(a.windowHwnd);
                                if (a.isFocused && a.isFocused->load()) {
                                    any = true;
                                    if (a.isCursorLocked && a.isCursorLocked->load()) {
                                        anyLocked = true;
                                    }
                                }
                            }
                        }
                        anyFocusedFlag.store(any, std::memory_order_relaxed);
                        anyFocusedCursorLockedFlag.store(anyLocked, std::memory_order_relaxed);
                    }
                    if (onSyncOverlaysFn) {
                        onSyncOverlaysFn();
                    } else {
                        WindowAntiOcclusionManager::instance().reconcile(remainingWindowHwnds);
                    }
                    PcKeyboardBridgeSession::notify_stream_focus_changed();
                }
                shutdown(sock, SD_BOTH);
                if (readerThread.joinable()) {
                    readerThread.join();
                }
                if (!anyVideoLeft) {
                    deckCtrl.release_all();
                    gamepadCtrl.unplug_all();
                    PcKeyboardBridgeSession::set_global_win_h_intercept(false);
                }
                keys.release_all();
                touch.cancel_session(touchSessionId);
            }
            std::function<void()> onSyncOverlaysFn;
        } sessionGuard{ m_sessionsMutex, m_activeStreams, m_anyVideoStreamFocused, m_anyFocusedVideoStreamCursorLocked, m_activePointerStreamId, sessionAlive, s, heldKeys, m_touchInjector, streamSessionId, m_deckCtrl, m_gamepadCtrl, udpTarget };
        sessionGuard.onSyncOverlaysFn = [this]() { sync_app_window_anti_occlusion(true); };
        {
            std::lock_guard<std::mutex> lock(m_sessionsMutex);
            for (auto& existing : m_activeStreams) {
                if (existing.key == streamKey) {
                    existing.alive->store(false);
                    shutdown(existing.sock, SD_BOTH);
                }
            }
            m_activeStreams.push_back({ streamKey, &sessionAlive, s, true, &clientWindowFocused, &streamCursorLocked, udpTarget, isWindow ? targetHwnd : nullptr, &streamDynamicContent });
            refresh_any_video_stream_focused_locked();
            sessionGuard.registered = true;
        }
        if (isWindow) {
            sync_app_window_anti_occlusion(true);
        }

        std::atomic<int64_t> lastHoverZCheckMs{ 0 };
        std::atomic<int64_t> pendingPostDragClampAtMs{ 0 };
        auto sysSwpFn = [](HWND hw, int x, int y, int cx, int cy, UINT fl) {
            return SysBridgeClient::instance().set_window_pos(hw, x, y, cx, cy, fl);
        };
        auto clampTargetWindowInWorkArea = [&](bool ignoreButtons) -> bool {
            if (!isWindow || !targetHwnd || !IsWindow(targetHwnd)) return false;
            if (is_host_currently_locked()) return false;
            if (WindowStagingManager::instance().is_hwnd_staged(targetHwnd)) return false;
            if (clamp_app_window_inside_work_area(targetHwnd, ignoreButtons, nullptr, nullptr, sysSwpFn)) {
                resolveRealtimeTargetRect(false);
                return true;
            }
            return false;
        };
        auto schedulePostDragClampIfWindow = [&]() {
            if (!isWindow) return;
            pendingPostDragClampAtMs.store(now_steady_ms() + 35, std::memory_order_relaxed);
            cap.wake();
        };
        auto ensureTargetWindowForeground = [&](const POINT* optHitPt = nullptr) {
            if (!isWindow || !targetHwnd || !IsWindow(targetHwnd)) return;
            if (is_host_currently_locked()) return;
            RECT rectBefore{};
            const bool hadRectBefore = (GetWindowRect(targetHwnd, &rectBefore) != FALSE);
            sync_app_window_anti_occlusion(true, targetHwnd);
            POINT adjustedPt{};
            const POINT* effectiveHitPt = optHitPt;
            if (optHitPt && hadRectBefore) {
                RECT rectAfter{};
                if (GetWindowRect(targetHwnd, &rectAfter) &&
                    (rectAfter.left != rectBefore.left || rectAfter.top != rectBefore.top)) {
                    adjustedPt.x = optHitPt->x + (rectAfter.left - rectBefore.left);
                    adjustedPt.y = optHitPt->y + (rectAfter.top - rectBefore.top);
                    effectiveHitPt = &adjustedPt;
                }
            }
            auto protectedHwnds = collect_active_streamed_window_hwnds();
            force_app_window_foreground_and_z_top(
                targetHwnd,
                effectiveHitPt,
                [&protectedHwnds](HWND hw) {
                    return SysBridgeClient::instance().focus_window(hw, protectedHwnds);
                }
            );
            sync_app_window_anti_occlusion(true, targetHwnd);
        };

        auto isNonSecureStreamInputBlockedByLock = [&]() -> bool {
            return (isWindow || isShellTaskbar) &&
                   !streamShowingSecure.load(std::memory_order_relaxed) &&
                   is_host_currently_locked();
        };

        auto processStreamV2Message = [&](uint8_t chan, uint16_t msgType, const std::vector<uint8_t>& plain) {
            if (chan == D2X_CHAN_FEEDBACK &&
                msgType == D2X_TYPE_FEEDBACK_METRICS &&
                plain.size() == sizeof(D2xFeedbackPayload)) {
                D2xFeedbackPayload fb{};
                std::memcpy(&fb, plain.data(), sizeof(fb));
                if (is_feedback_liveness_ack(fb)) {
                    udpTarget->lastClientFrameAckMs.store(now_steady_ms(), std::memory_order_relaxed);
                }
                if (fb.rx_frames_delta > 0u) {
                    abr->on_client_feedback(fb);
                }
            } else if (chan == D2X_CHAN_DECK &&
                       plain.size() == sizeof(D2xDeckPayload)) {
                if (isNonSecureStreamInputBlockedByLock()) {
                    m_deckCtrl.release_all();
                    return;
                }
                D2xDeckPayload dk{};
                std::memcpy(&dk, plain.data(), sizeof(dk));
                auto nowTp = std::chrono::steady_clock::now();
                if (msgType == D2X_TYPE_DECK_ACTION) {
                    ensureTargetWindowForeground();
                    m_deckCtrl.execute_action(dk.action_id, dk.latched_mods, dk.locked_mods, nowTp);
                } else {
                    if (dk.latched_mods != 0 || dk.locked_mods != 0) {
                        ensureTargetWindowForeground();
                    }
                    m_deckCtrl.apply_state(dk.latched_mods, dk.locked_mods, nowTp);
                }
            } else if (chan == D2X_CHAN_GAMEPAD &&
                       msgType == D2X_TYPE_GAMEPAD_STATE &&
                       plain.size() == sizeof(D2xGamepadPayload)) {
                D2xGamepadPayload gp{};
                std::memcpy(&gp, plain.data(), sizeof(gp));
                m_lastGamepadStreamId.store(streamSessionId, std::memory_order_relaxed);
                m_gamepadCtrl.apply_snapshot(gp, std::chrono::steady_clock::now());
                if (m_vrHost.is_session_active()) {
                    m_vrHost.apply_gamepad_to_vr(gp);
                }
            } else if (chan == D2X_CHAN_CONTROL &&
                       msgType == D2X_TYPE_CTRL_SET_WIN_H_HOOK &&
                       !plain.empty()) {
                bool en = (plain[0] != 0);
                m_auraWinHVoiceEnabled.store(en, std::memory_order_relaxed);
                m_lastControlStreamId.store(streamSessionId, std::memory_order_relaxed);
                if (en) {
                    PcKeyboardBridgeSession::set_global_win_h_intercept(true, [this]() {
                        m_auraVoiceTriggerSeq.fetch_add(1, std::memory_order_acq_rel);
                    });
                } else {
                    PcKeyboardBridgeSession::set_global_win_h_intercept(false);
                }
            } else if (chan == D2X_CHAN_CONTROL &&
                       msgType == D2X_TYPE_CTRL_STREAM_FPS_CAP &&
                       plain.size() >= 2) {
                uint16_t rawCap = 0u;
                std::memcpy(&rawCap, plain.data(), sizeof(rawCap));
                uint16_t normCap = (rawCap == 0u) ? 0u : std::clamp<uint16_t>(rawCap, 5u, 120u);
                uint16_t prevCap = clientFpsCap.exchange(normCap, std::memory_order_relaxed);
                if (prevCap != normCap && (normCap == 0u || (prevCap > 0u && normCap > prevCap))) {
                    cap.wake();
                }
            }
        };

        auto processStreamKdiPacket = [&](const KdiPacket& pkt) {
            if (pkt.cmd == KDI_CMD_REQUEST_IDR) {
                forceIdrFlag.store(true);
            } else if (pkt.cmd == KDI_CMD_WINDOW_FOCUS) {
                bool focusedNow = (pkt.button_or_delta != 0);
                bool lockCleared = false;
                if (!focusedNow) {
                    unfocusedSinceMs.store(now_steady_ms(), std::memory_order_relaxed);
                    m_touchInjector.cancel_session(streamSessionId);
                    udpTarget->relMouse.release_all();
                    lockCleared = streamCursorLocked.exchange(false, std::memory_order_acq_rel);
                } else if (m_vrHost.is_session_active()) {
                    // Focusing a desktop monitor/window immediately zeroes PCVR WASD inputs.
                    m_vrHost.set_vr_focused(false);
                }
                bool prevFocused = false;
                {
                    std::lock_guard<std::mutex> lock(m_sessionsMutex);
                    prevFocused = clientWindowFocused.exchange(focusedNow);
                    if (focusedNow) {
                        lastStreamInputMs.store(now_steady_ms());
                        std::string prefix = clientIp + "|";
                        for (auto& other : m_activeStreams) {
                            if (other.isVideo && other.isFocused && other.alive != &sessionAlive &&
                                other.key.rfind(prefix, 0) == 0) {
                                other.isFocused->store(false);
                                if (other.isCursorLocked) {
                                    other.isCursorLocked->store(false, std::memory_order_relaxed);
                                }
                                if (other.udpTarget) {
                                    other.udpTarget->relMouse.release_all();
                                }
                            }
                        }
                    }
                    refresh_any_video_stream_focused_locked();
                }
                if (focusedNow) {
                    unfocusedSinceMs.store(0, std::memory_order_relaxed);
                    note_pointer_stream_activity(streamSessionId, now_steady_ms());
                    ensureTargetWindowForeground();
                    clampTargetWindowInWorkArea(false);
                }
                if (prevFocused != focusedNow || lockCleared) {
                    PcKeyboardBridgeSession::notify_stream_focus_changed();
                }
            } else if (pkt.cmd == KDI_CMD_MOUSE_REL) {
                const int64_t relMs = now_steady_ms();
                lastStreamInputMs.store(relMs);
                if (isNonSecureStreamInputBlockedByLock()) {
                    return;
                }
                if (streamShowingSecure.load(std::memory_order_relaxed) &&
                    !SysBridgeClient::instance().is_secure_desktop_control_allowed()) {
                    return;
                }
                note_pointer_stream_activity(streamSessionId, relMs);
                TouchCursorVisibility::instance().on_explicit_mouse_input();
                int16_t relParam = pkt.button_or_delta;
                if (isWindow &&
                    ((static_cast<uint16_t>(relParam) & KDI_REL_MOUSE_HAS_BTN_MASK) != 0) &&
                    ((static_cast<uint16_t>(relParam) & KDI_REL_MOUSE_BTN_MASK) != 0)) {
                    ensureTargetWindowForeground(nullptr);
                }
                if (!streamCursorLocked.load(std::memory_order_acquire)) {
                    uint16_t rawRel = static_cast<uint16_t>(relParam);
                    if ((rawRel & KDI_REL_MOUSE_HAS_BTN_MASK) != 0 &&
                        (rawRel & KDI_REL_MOUSE_BTN_MASK) != 0) {
                        relParam = static_cast<int16_t>(rawRel & ~static_cast<uint16_t>(KDI_REL_MOUSE_BTN_MASK));
                    }
                }
                uint8_t prevHeld = udpTarget->relMouse.held_mask();
                udpTarget->relMouse.inject(relParam, pkt.norm_x, pkt.norm_y);
                if (prevHeld != 0 && udpTarget->relMouse.held_mask() == 0) {
                    m_deckCtrl.on_user_input_completed();
                    schedulePostDragClampIfWindow();
                }
            } else if (pkt.cmd >= KDI_CMD_MOUSE_MOVE) {
                lastStreamInputMs.store(now_steady_ms());
                if (pkt.cmd <= KDI_CMD_MOUSE_WHEEL || pkt.cmd == KDI_CMD_MOUSE_HWHEEL) {
                    if (isNonSecureStreamInputBlockedByLock()) {
                        return;
                    }
                    if (pkt.cmd == KDI_CMD_MOUSE_UP &&
                        streamCursorLocked.load(std::memory_order_acquire) &&
                        !streamShowingSecure.load(std::memory_order_relaxed)) {
                        TouchCursorVisibility::instance().on_explicit_mouse_input();
                        inject_mouse_button_up_in_place(pkt.button_or_delta);
                        m_deckCtrl.on_user_input_completed();
                        schedulePostDragClampIfWindow();
                        return;
                    }
                    bool allowEnumFallback = (pkt.cmd == KDI_CMD_MOUSE_DOWN || pkt.cmd == KDI_CMD_MOUSE_WHEEL || pkt.cmd == KDI_CMD_MOUSE_HWHEEL);
                    float inNx = pkt.norm_x;
                    float inNy = pkt.norm_y;
                    if (isWindow && allowEnumFallback && IsIconic(targetHwnd)) {
                        ensureTargetWindowForeground(nullptr);
                    }
                    RECT liveRect = resolveRealtimeTargetRect(allowEnumFallback);
                    if (streamShowingSecure.load()) {
                        std::lock_guard<std::mutex> lk(secureGeomMtx);
                        map_norm_through_letterbox_to_rect(
                            pkt.norm_x, pkt.norm_y,
                            static_cast<int>(secureStreamW.load()), static_cast<int>(secureStreamH.load()),
                            secureViewport, secureCapRect, inNx, inNy
                        );
                        liveRect = secureCapRect;
                    } else if (isWindow) {
                        bool invokedEnsureFg = false;
                        int hitPx = 0, hitPy = 0;
                        if (compute_mouse_desktop_pixel(inNx, inNy, liveRect, false, hitPx, hitPy)) {
                            POINT hitPt{ hitPx, hitPy };
                            if (pkt.cmd == KDI_CMD_MOUSE_DOWN || pkt.cmd == KDI_CMD_MOUSE_WHEEL || pkt.cmd == KDI_CMD_MOUSE_HWHEEL) {
                                ensureTargetWindowForeground(&hitPt);
                                invokedEnsureFg = true;
                            } else if (pkt.cmd == KDI_CMD_MOUSE_MOVE && clientWindowFocused.load(std::memory_order_relaxed)) {
                                const int64_t nowMs = now_steady_ms();
                                const int64_t prevMs = lastHoverZCheckMs.load(std::memory_order_relaxed);
                                if ((nowMs - prevMs) >= 120 &&
                                    lastHoverZCheckMs.compare_exchange_weak(const_cast<int64_t&>(prevMs), nowMs, std::memory_order_relaxed)) {
                                    ensureTargetWindowForeground(&hitPt);
                                    invokedEnsureFg = true;
                                }
                            }
                        } else if (pkt.cmd == KDI_CMD_MOUSE_DOWN || pkt.cmd == KDI_CMD_MOUSE_WHEEL || pkt.cmd == KDI_CMD_MOUSE_HWHEEL) {
                            ensureTargetWindowForeground(nullptr);
                            invokedEnsureFg = true;
                        }
                        if (invokedEnsureFg) {
                            liveRect = resolveRealtimeTargetRect(false);
                        }
                    } else if (isShellTaskbar) {
                        RECT trayCopy{};
                        std::vector<RECT> flyoutsCopy;
                        {
                            std::lock_guard<std::mutex> rlk(udpTarget->rectMtx);
                            trayCopy = isShellFlyoutOnly ? RECT{ 0, 0, 0, 0 } : udpTarget->shellTrayRect;
                            flyoutsCopy = udpTarget->shellFlyoutRects;
                        }
                        if (!hit_test_shell_taskbar_point(inNx, inNy, liveRect, trayCopy, flyoutsCopy)) {
                            if (pkt.cmd == KDI_CMD_MOUSE_DOWN && !flyoutsCopy.empty()) {
                                inject_key_event(VK_ESCAPE, true, false, heldKeys);
                                inject_key_event(VK_ESCAPE, false, false, heldKeys);
                                cap.wake();
                            }
                            return;
                        }
                        if (!isShellFlyoutOnly && pkt.cmd == KDI_CMD_MOUSE_DOWN &&
                            hit_test_shell_taskbar_point(inNx, inNy, liveRect, trayCopy, {})) {
                            shell_taskbar_detail::clear_shell_flyout_dismiss_suppression();
                        }
                        if (pkt.cmd == KDI_CMD_MOUSE_DOWN || pkt.cmd == KDI_CMD_MOUSE_UP) {
                            shell_taskbar_detail::arm_shell_flyout_fast_poll_window(600);
                        }
                    }
                    bool allowOut = !isWindow && !isShellTaskbar &&
                                    !streamShowingSecure.load(std::memory_order_relaxed) &&
                                    (pkt.cmd == KDI_CMD_MOUSE_MOVE || pkt.cmd == KDI_CMD_MOUSE_UP);
                    note_pointer_stream_activity(streamSessionId, now_steady_ms());
                    TouchCursorVisibility::instance().on_explicit_mouse_input();
                    inject_mouse_for_rect(pkt.cmd, pkt.button_or_delta, inNx, inNy, liveRect, allowOut);
                    cap.wake();
                    if (pkt.cmd == KDI_CMD_MOUSE_UP) {
                        m_deckCtrl.on_user_input_completed();
                        schedulePostDragClampIfWindow();
                    }
                } else if (pkt.cmd >= KDI_CMD_TOUCH_DOWN && pkt.cmd <= KDI_CMD_TOUCH_CANCEL) {
                    if (isNonSecureStreamInputBlockedByLock()) {
                        m_touchInjector.cancel_session(streamSessionId);
                        return;
                    }
                    if (streamShowingSecure.load()) {
                        int slotIdx = static_cast<int>(pkt.button_or_delta & 0xFF);
                        if (slotIdx == 0 && SysBridgeClient::instance().is_secure_desktop_control_allowed()) {
                            float inNx = pkt.norm_x;
                            float inNy = pkt.norm_y;
                            RECT capRectCopy{};
                            {
                                std::lock_guard<std::mutex> lk(secureGeomMtx);
                                map_norm_through_letterbox_to_rect(
                                    pkt.norm_x, pkt.norm_y,
                                    static_cast<int>(secureStreamW.load()), static_cast<int>(secureStreamH.load()),
                                    secureViewport, secureCapRect, inNx, inNy
                                );
                                capRectCopy = secureCapRect;
                            }
                            uint16_t mouseCmd = KDI_CMD_MOUSE_MOVE;
                            int16_t btn = 0;
                            if (pkt.cmd == KDI_CMD_TOUCH_DOWN) { mouseCmd = KDI_CMD_MOUSE_DOWN; btn = 1; }
                            else if (pkt.cmd == KDI_CMD_TOUCH_UP || pkt.cmd == KDI_CMD_TOUCH_CANCEL) { mouseCmd = KDI_CMD_MOUSE_UP; btn = 1; }
                            TouchCursorVisibility::instance().on_explicit_mouse_input();
                            inject_mouse_for_rect(mouseCmd, btn, inNx, inNy, capRectCopy, false);
                            if (pkt.cmd == KDI_CMD_TOUCH_UP || pkt.cmd == KDI_CMD_TOUCH_CANCEL) {
                                m_deckCtrl.on_user_input_completed();
                            }
                        }
                        return;
                    }
                    bool allowEnumFallback = (pkt.cmd == KDI_CMD_TOUCH_DOWN);
                    float inNx = pkt.norm_x;
                    float inNy = pkt.norm_y;
                    if (isWindow && pkt.cmd == KDI_CMD_TOUCH_DOWN && IsIconic(targetHwnd)) {
                        ensureTargetWindowForeground(nullptr);
                    }
                    RECT liveRect = resolveRealtimeTargetRect(allowEnumFallback);
                    if (streamShowingSecure.load()) {
                        std::lock_guard<std::mutex> lk(secureGeomMtx);
                        map_norm_through_letterbox_to_rect(
                            pkt.norm_x, pkt.norm_y,
                            static_cast<int>(secureStreamW.load()), static_cast<int>(secureStreamH.load()),
                            secureViewport, secureCapRect, inNx, inNy
                        );
                        liveRect = secureCapRect;
                    } else if (isWindow && pkt.cmd == KDI_CMD_TOUCH_DOWN) {
                        int hitPx = 0, hitPy = 0;
                        if (compute_mouse_desktop_pixel(inNx, inNy, liveRect, false, hitPx, hitPy)) {
                            POINT hitPt{ hitPx, hitPy };
                            ensureTargetWindowForeground(&hitPt);
                        } else {
                            ensureTargetWindowForeground(nullptr);
                        }
                        liveRect = resolveRealtimeTargetRect(false);
                    } else if (isShellTaskbar) {
                        RECT trayCopy{};
                        std::vector<RECT> flyoutsCopy;
                        {
                            std::lock_guard<std::mutex> rlk(udpTarget->rectMtx);
                            trayCopy = isShellFlyoutOnly ? RECT{ 0, 0, 0, 0 } : udpTarget->shellTrayRect;
                            flyoutsCopy = udpTarget->shellFlyoutRects;
                        }
                        if (!hit_test_shell_taskbar_point(inNx, inNy, liveRect, trayCopy, flyoutsCopy)) {
                            if (pkt.cmd == KDI_CMD_TOUCH_DOWN && !flyoutsCopy.empty()) {
                                inject_key_event(VK_ESCAPE, true, false, heldKeys);
                                inject_key_event(VK_ESCAPE, false, false, heldKeys);
                                cap.wake();
                            }
                            return;
                        }
                        if (!isShellFlyoutOnly && pkt.cmd == KDI_CMD_TOUCH_DOWN &&
                            hit_test_shell_taskbar_point(inNx, inNy, liveRect, trayCopy, {})) {
                            shell_taskbar_detail::clear_shell_flyout_dismiss_suppression();
                        }
                        if (pkt.cmd == KDI_CMD_TOUCH_DOWN || pkt.cmd == KDI_CMD_TOUCH_UP) {
                            shell_taskbar_detail::arm_shell_flyout_fast_poll_window(600);
                            cap.wake();
                        }
                    }
                    if (pkt.cmd >= KDI_CMD_TOUCH_DOWN && pkt.cmd <= KDI_CMD_TOUCH_MOVE) {
                        note_pointer_stream_activity(streamSessionId, now_steady_ms());
                    }
                    m_touchInjector.handle_packet(streamSessionId, pkt.cmd, pkt.button_or_delta,
                                                  inNx, inNy, liveRect, m_displayMgr.topology_epoch());
                    if (pkt.cmd == KDI_CMD_TOUCH_UP || pkt.cmd == KDI_CMD_TOUCH_CANCEL) {
                        m_deckCtrl.on_user_input_completed();
                        schedulePostDragClampIfWindow();
                    }
                } else if (pkt.cmd == KDI_CMD_KEY_EVENT) {
                    uint16_t raw = static_cast<uint16_t>(pkt.button_or_delta);
                    uint16_t vk = raw & 0xFFu;
                    bool isDown = (raw & 0x0100u) != 0;
                    bool isExt = (raw & 0x0200u) != 0;
                    if (isNonSecureStreamInputBlockedByLock()) {
                        if (!isDown && heldKeys.held_count() > 0) {
                            heldKeys.release_all();
                        }
                        return;
                    }
                    if (isDown && vk == 'L') {
                        const uint8_t deckMods = m_deckCtrl.held_mask();
                        const bool winMod = heldKeys.is_win_held() || ((deckMods & D2X_MOD_WIN) != 0);
                        const bool ctrlMod = heldKeys.is_ctrl_held() || ((deckMods & D2X_MOD_CTRL) != 0);
                        const bool altMod = heldKeys.is_alt_held() || ((deckMods & D2X_MOD_ALT) != 0);
                        const bool shiftMod = heldKeys.is_shift_held() || ((deckMods & D2X_MOD_SHIFT) != 0);
                        if ((winMod && !ctrlMod && !altMod && !shiftMod) ||
                            (ctrlMod && altMod && shiftMod && !winMod)) {
                            heldKeys.release_all();
                            m_deckCtrl.release_all();
                            lock_local_workstation("remote_key_chord_lock");
                            return;
                        }
                    }
                    const bool isWinVk = (vk == VK_LWIN || vk == VK_RWIN);
                    if (isWinVk) {
                        on_win_key_shell_trigger();
                    } else if (isDown) {
                        if (isShellTaskbar && !isShellFlyoutOnly && !shellState.hasActiveFlyout) {
                            HWND fg = GetForegroundWindow();
                            wchar_t fgCls[32]{};
                            const bool isDialog = (fg && GetClassNameW(fg, fgCls, ARRAYSIZE(fgCls)) > 0 && _wcsicmp(fgCls, L"#32770") == 0);
                            if (fg && !isDialog &&
                                !shell_taskbar_detail::is_shell_or_flyout_foreground_window_excluding_desktop(fg) &&
                                !detail::is_hwnd_security_or_lock_ui(fg)) {
                                HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
                                if (tray && IsWindow(tray)) {
                                    DWORD fgTid = GetWindowThreadProcessId(fg, nullptr);
                                    DWORD trayTid = GetWindowThreadProcessId(tray, nullptr);
                                    HKL fgHkl = (fgTid != 0) ? GetKeyboardLayout(fgTid) : nullptr;
                                    if (fgHkl != nullptr && trayTid != 0 && GetKeyboardLayout(trayTid) != fgHkl) {
                                        PostMessageW(tray, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(fgHkl));
                                    }
                                    SetForegroundWindow(tray);
                                }
                            }
                        } else {
                            ensureTargetWindowForeground();
                        }
                    }
                    uint16_t rawScan = (pkt.norm_x > 0.5f && pkt.norm_x < 256.0f)
                        ? static_cast<uint16_t>(pkt.norm_x + 0.5f)
                        : 0u;
                    inject_key_event(vk, isDown, isExt, heldKeys, rawScan);
                    if (isWinVk) {
                        on_win_key_shell_trigger();
                    }
                    bool isModVk = (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
                                    vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
                                    vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
                                    vk == VK_LWIN || vk == VK_RWIN);
                    if (!isDown && !isModVk) {
                        m_deckCtrl.on_user_input_completed();
                    }
                } else if (pkt.cmd == KDI_CMD_UNICODE_CHAR) {
                    ensureTargetWindowForeground();
                    inject_unicode_unit(static_cast<uint16_t>(pkt.button_or_delta));
                    m_deckCtrl.on_user_input_completed();
                }
            }
        };
        udpTarget->set_input_dispatchers(processStreamKdiPacket, processStreamV2Message);
        if (!send_all(s, okHdrStr.data(), okHdrStr.size())) return;

        ScopedThreadQoS streamQos(THREAD_PRIORITY_ABOVE_NORMAL);
        ScopedMmcssThreadQoS streamMmcss(L"Games");
        sessionGuard.readerThread = std::thread([&]() {
            ScopedThreadQoS inputReaderQos(THREAD_PRIORITY_HIGHEST);
            KdiPacket pkt{};
            while (sessionAlive.load()) {
                if (encEnabled) {
                    uint32_t magic = 0;
                    if (!recv_exact(s, &magic, sizeof(magic))) {
                        sessionAlive.store(false);
                        break;
                    }
                    if (magic == KDE2_MAGIC && useProtoV2) {
                        Kde2Header k2h{};
                        k2h.magic = magic;
                        if (!recv_exact(s, reinterpret_cast<uint8_t*>(&k2h) + sizeof(magic), sizeof(Kde2Header) - sizeof(magic))) {
                            sessionAlive.store(false);
                            break;
                        }
                        if (k2h.ver != D2X_PROTO_VER_2 || k2h.payload_len > D2X_V2_MAX_PAYLOAD) {
                            sessionAlive.store(false);
                            break;
                        }
                        std::vector<uint8_t> ctAndTag(static_cast<size_t>(k2h.payload_len) + 16u);
                        if (!recv_exact(s, ctAndTag.data(), ctAndTag.size())) {
                            sessionAlive.store(false);
                            break;
                        }
                        if (auto* ch = tcpV2.channel(k2h.chan)) {
                            std::vector<uint8_t> plain;
                            if (ch->decrypt_kde2(k2h, ctAndTag.data(), ctAndTag.data() + k2h.payload_len, plain)) {
                                udpTarget->dispatch_v2(k2h.chan, k2h.type, plain);
                            }
                        }
                        continue;
                    }
                    if (magic != KDE1_MAGIC) {
                        sessionAlive.store(false);
                        break;
                    }
                    KdePacket encPkt{};
                    encPkt.magic = magic;
                    if (!recv_exact(s, reinterpret_cast<uint8_t*>(&encPkt) + sizeof(magic), sizeof(KdePacket) - sizeof(magic))) {
                        sessionAlive.store(false);
                        break;
                    }
                    uint8_t plain12[12]{};
                    if (!tcpCipher.decrypt_kde(encPkt, plain12)) {
                        continue;
                    }
                    pkt.magic = KDI1_MAGIC;
                    std::memcpy(&pkt.cmd, plain12, 12);
                } else {
                    if (!recv_exact(s, &pkt, sizeof(pkt))) {
                        sessionAlive.store(false);
                        break;
                    }
                    if (pkt.magic != KDI1_MAGIC) continue;
                }
                udpTarget->dispatch_kdi(pkt);
            }
        });

        uint64_t lastSeq = 0;
        uint64_t lastWakeSeq = cap.latest_wake_seq();
        POINT lastEncCursorPt{ -999999, -999999 };
        HCURSOR lastEncCursorH = nullptr;
        bool lastEncCursorVis = false;
        bool lastEncCursorLocked = false;
        SocketTcpSnapshot cachedPreTcp{};
        bool encoderReady = true;
        int consecutiveEncFailures = 0;
        uint64_t framesSent = 0;
        uint64_t seenEpoch = m_displayMgr.topology_epoch();
        auto lastTopologyProbe = std::chrono::steady_clock::now();
        auto lastThumbPush = std::chrono::steady_clock::now() - std::chrono::seconds(5);

        auto tStart = std::chrono::steady_clock::now();
        auto lastEncode = tStart - std::chrono::seconds(1);
        auto lastMotionTp = tStart;
        auto lastTierEval = tStart - std::chrono::seconds(1);
        StillnessPolishController idlePolish;
        idlePolish.reset(tStart, enc.is_nvenc());
        const auto minInterval = std::chrono::microseconds(1000000 / fps - 1200);
        auto curMinInterval = minInterval;
        auto curStaticInterval = std::chrono::milliseconds(33);
        bool curIsFg = true;
        bool curVrCoexistThrottle = false;

        auto perfWinStart = tStart;
        uint64_t perfLastSeq = 0;
        uint32_t perfFrames = 0;
        uint64_t perfEncUs = 0;
        uint64_t perfSendUs = 0;

        SecureDesktopTransition secTrans;
        secTrans.reset(initialRawSecure, tStart);
        auto rawSecureEnteredAt = tStart;
        bool sentPlaceholderSinceSecureEnter = false;
        bool sawLiveSecureVideoSinceEnter = false;
        auto lastLiveSecureVideoAt = tStart;
        std::vector<uint8_t> secureBgra;
        uint64_t lastSecureShmSeq = 0;

        double lastSendMsSample = 0.0;
        uint32_t nextFrameId = 1u;
        auto sendVideoPacket = [&](uint16_t flags, uint16_t wOut, uint16_t hOut, uint64_t ptsUs,
                                   const uint8_t* data, uint32_t dataLen, uint8_t codecId) -> bool {
            if (useProtoV2) {
                Kdv2Header hdr{};
                hdr.magic = KDV2_MAGIC;
                hdr.flags = flags;
                hdr.width = wOut;
                hdr.height = hOut;
                hdr.codec_id = codecId;
                hdr.abr_tier = abr->current_tier();
                hdr.frame_id = (dataLen > 0) ? nextFrameId++ : 0u;
                hdr.pts_us = ptsUs;
                hdr.host_send_ts_us = static_cast<uint64_t>(
                    std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now() - tStart).count());
                hdr.payload_len = dataLen;
                return send_two_buffers(s, &hdr, sizeof(hdr), data, dataLen);
            }
            KdvHeader hdr{};
            hdr.magic = KDV1_MAGIC;
            hdr.flags = flags;
            hdr.width = wOut;
            hdr.height = hOut;
            hdr.reserved = 0;
            hdr.pts_us = ptsUs;
            hdr.payload_len = dataLen;
            return send_two_buffers(s, &hdr, sizeof(hdr), data, dataLen);
        };

        bool sentShutdownFlag = false;
        bool sawRawSecureActive = (isTemporarySecureStream && (SysBridgeClient::instance().is_raw_secure_desktop_active() || is_input_desktop_or_lock_cover_active()));
        bool hasNonSecureSince = false;
        std::chrono::steady_clock::time_point nonSecureSinceTp{};
        auto sendEphemeralClosePacket = [&]() {
            sendVideoPacket(KDV_FLAG_EPHEMERAL_STREAM_CLOSE, 0, 0, 0, nullptr, 0, 0);
        };
        uint64_t h2cGamepadSeq = 1;
        uint64_t h2cControlSeq = 1;
        auto sendIdleKeepalivePacket = [&]() -> bool {
            bool ok = false;
            if (useProtoV2 && tcpH2C.is_ready()) {
                if (auto* ctrlCh = tcpH2C.channel(D2X_CHAN_CONTROL)) {
                    uint8_t zero = 0u;
                    std::vector<uint8_t> kaFrame;
                    if (ctrlCh->encrypt_kde2(D2X_TYPE_CTRL_IDLE_KEEPALIVE, 0, h2cControlSeq++,
                                             &zero, 1u, kaFrame)) {
                        ok = send_all(s, kaFrame.data(), kaFrame.size());
                        if (ok && udpTarget->lastVideoFrameSentMs.load(std::memory_order_relaxed) > 0) {
                            udpTarget->lastIdleKeepaliveSentMs.store(now_steady_ms(), std::memory_order_relaxed);
                        }
                        return ok;
                    }
                }
            }
            ok = sendVideoPacket(KDV_FLAG_IDLE_KEEPALIVE, 0, 0, 0, nullptr, 0, 0);
            if (ok && udpTarget->lastVideoFrameSentMs.load(std::memory_order_relaxed) > 0) {
                udpTarget->lastIdleKeepaliveSentMs.store(now_steady_ms(), std::memory_order_relaxed);
            }
            return ok;
        };
        bool hasSentSecureCtrl = false;
        bool lastSentSecureCtrl = false;
        uint8_t lastSentStereoMode = D2X_STEREO_MODE_NONE;
        auto pushStereoHintIfChanged = [&](const Stereo3dDetection& det) -> bool {
            if (isShellTaskbar || isTemporarySecureStream || !useProtoV2 || !tcpH2C.is_ready()) {
                return true;
            }
            if (det.mode == lastSentStereoMode) {
                return true;
            }
            if (auto* ctrlCh = tcpH2C.channel(D2X_CHAN_CONTROL)) {
                D2xStereoHintPayload sp{};
                sp.mode = det.mode;
                sp.confidence = det.confidence;
                sp.flags = det.flags;
                sp.reserved = 0u;
                std::vector<uint8_t> frame;
                if (ctrlCh->encrypt_kde2(D2X_TYPE_CTRL_STEREO_HINT, 0, h2cControlSeq++,
                                         reinterpret_cast<const uint8_t*>(&sp), sizeof(sp), frame)) {
                    if (!send_all(s, frame.data(), frame.size())) {
                        return false;
                    }
                    lastSentStereoMode = det.mode;
                    idlePolish.note_socket_write(std::chrono::steady_clock::now());
                    DESK2XR_LOG_INFO("[stream] %s:%s stereo hint mode=%u conf=%u flags=0x%x",
                                     type.c_str(), id.c_str(),
                                     static_cast<unsigned>(det.mode),
                                     static_cast<unsigned>(det.confidence),
                                     static_cast<unsigned>(det.flags));
                }
            }
            return true;
        };
        uint32_t lastSentWinEpoch = poll_top_level_windows_epoch_cached(160);
        auto lastWinEpochPollTp = tStart;
        auto lastPopupZSyncTp = tStart;
        uint64_t lastPopupZSyncWakeSeq = 0;
        SecureDesktopTransition::HostSecureProbeCache hostSecProbeCache;
        auto pushWindowsEpochIfChanged = [&](uint32_t curEpoch) -> bool {
            if (isTemporarySecureStream || isShellFlyoutOnly || !useProtoV2 || !tcpH2C.is_ready()) {
                return true;
            }
            if (curEpoch == 0u || curEpoch == lastSentWinEpoch) {
                return true;
            }
            if (auto* ctrlCh = tcpH2C.channel(D2X_CHAN_CONTROL)) {
                D2xWindowsEpochPayload ep{ curEpoch };
                std::vector<uint8_t> epFrame;
                if (ctrlCh->encrypt_kde2(D2X_TYPE_CTRL_WINDOWS_EPOCH, 0, h2cControlSeq++,
                                         reinterpret_cast<const uint8_t*>(&ep), sizeof(ep), epFrame)) {
                    if (!send_all(s, epFrame.data(), epFrame.size())) {
                        return false;
                    }
                    lastSentWinEpoch = curEpoch;
                    idlePolish.note_socket_write(std::chrono::steady_clock::now());
                }
            }
            return true;
        };
        auto pushSecureDesktopIfChanged = [&](bool activeNow) -> bool {
            if (isTemporarySecureStream || !useProtoV2 || !tcpH2C.is_ready()) {
                return true;
            }
            if (!activeNow && !hasSentSecureCtrl) {
                return true;
            }
            if (hasSentSecureCtrl && activeNow == lastSentSecureCtrl) {
                return true;
            }
            if (auto* ctrlCh = tcpH2C.channel(D2X_CHAN_CONTROL)) {
                int rawW = (shellMonRect.right > shellMonRect.left)
                    ? static_cast<int>(shellMonRect.right - shellMonRect.left)
                    : GetSystemMetrics(SM_CXSCREEN);
                int rawH = (shellMonRect.bottom > shellMonRect.top)
                    ? static_cast<int>(shellMonRect.bottom - shellMonRect.top)
                    : GetSystemMetrics(SM_CYSCREEN);
                D2xSecureDesktopPayload secPkt{};
                secPkt.active = activeNow ? 1u : 0u;
                secPkt.primary_w = static_cast<uint16_t>(std::clamp(rawW > 0 ? rawW : 1920, 1024, 3840));
                secPkt.primary_h = static_cast<uint16_t>(std::clamp(rawH > 0 ? rawH : 1080, 640, 2160));
                std::vector<uint8_t> secFrame;
                if (ctrlCh->encrypt_kde2(D2X_TYPE_CTRL_SECURE_DESKTOP, 0, h2cControlSeq++,
                                         reinterpret_cast<const uint8_t*>(&secPkt), sizeof(secPkt), secFrame)) {
                    if (!send_all(s, secFrame.data(), secFrame.size())) {
                        return false;
                    }
                    hasSentSecureCtrl = true;
                    lastSentSecureCtrl = activeNow;
                    idlePolish.note_socket_write(std::chrono::steady_clock::now());
                }
            }
            return true;
        };
        auto pushShellViewportIfChanged = [&](bool allowSystrayRectUpdate = true) -> bool {
            if (!isShellTaskbar || isShellFlyoutOnly || !useProtoV2 || !tcpH2C.is_ready()) {
                return true;
            }
            auto relU16 = [&](LONG v, LONG origin, int maxV) -> uint16_t {
                return static_cast<uint16_t>(std::clamp<LONG>(v - origin, 0, maxV));
            };
            D2xShellViewportPayload vp{};
            RECT originRc{};
            if (useSystrayGpuCrop && !allowSystrayRectUpdate) {
                if (!hasSentShellViewport || !systrayCropActive) {
                    return true;
                }
                vp = lastSentShellViewport;
                originRc = lastSentSystrayOriginRc;
                const int monW = std::max<int>(1, static_cast<int>(vp.mon_w));
                const int monH = std::max<int>(1, static_cast<int>(vp.mon_h));
                if (shellState.hasActiveFlyout) {
                    vp.flyout_l = relU16(shellState.flyoutUnionRect.left, originRc.left, monW);
                    vp.flyout_t = relU16(shellState.flyoutUnionRect.top, originRc.top, monH);
                    vp.flyout_r = relU16(shellState.flyoutUnionRect.right, originRc.left, monW);
                    vp.flyout_b = relU16(shellState.flyoutUnionRect.bottom, originRc.top, monH);
                } else {
                    vp.flyout_l = 0;
                    vp.flyout_t = 0;
                    vp.flyout_r = 0;
                    vp.flyout_b = 0;
                }
            } else {
                const RECT liveMonRc = (systrayCropActive && systrayCropScreenRect.right > systrayCropScreenRect.left)
                    ? systrayCropScreenRect
                    : shellMonRect;
                originRc = liveMonRc;
                const int monW = std::max<int>(1, liveMonRc.right - liveMonRc.left);
                const int monH = std::max<int>(1, liveMonRc.bottom - liveMonRc.top);
                vp.mon_w = static_cast<uint16_t>(std::min(monW, 65535));
                vp.mon_h = static_cast<uint16_t>(std::min(monH, 65535));
                vp.systray_l = relU16(shellState.systrayRect.left, liveMonRc.left, monW);
                vp.systray_t = relU16(shellState.systrayRect.top, liveMonRc.top, monH);
                vp.systray_r = relU16(shellState.systrayRect.right, liveMonRc.left, monW);
                vp.systray_b = relU16(shellState.systrayRect.bottom, liveMonRc.top, monH);
                if (shellState.hasActiveFlyout) {
                    vp.flyout_l = relU16(shellState.flyoutUnionRect.left, liveMonRc.left, monW);
                    vp.flyout_t = relU16(shellState.flyoutUnionRect.top, liveMonRc.top, monH);
                    vp.flyout_r = relU16(shellState.flyoutUnionRect.right, liveMonRc.left, monW);
                    vp.flyout_b = relU16(shellState.flyoutUnionRect.bottom, liveMonRc.top, monH);
                }
            }
            if (!hasSentShellViewport || std::memcmp(&vp, &lastSentShellViewport, sizeof(vp)) != 0) {
                if (auto* ctrlCh = tcpH2C.channel(D2X_CHAN_CONTROL)) {
                    std::vector<uint8_t> vpFrame;
                    if (ctrlCh->encrypt_kde2(D2X_TYPE_CTRL_SHELL_VIEWPORT, 0, h2cControlSeq++,
                                             reinterpret_cast<const uint8_t*>(&vp), sizeof(vp), vpFrame)) {
                        if (!send_all(s, vpFrame.data(), vpFrame.size())) {
                            return false;
                        }
                        lastSentShellViewport = vp;
                        lastSentSystrayOriginRc = originRc;
                        hasSentShellViewport = true;
                        idlePolish.note_socket_write(std::chrono::steady_clock::now());
                    }
                }
            }
            return true;
        };
        uint64_t seenGamepadFbSeq = m_gamepadCtrl.current_feedback_seq();
        uint64_t seenVoiceTrigSeq = m_auraVoiceTriggerSeq.load(std::memory_order_acquire);
        if (m_auraWinHVoiceEnabled.load(std::memory_order_relaxed)) {
            PcKeyboardBridgeSession::set_global_win_h_intercept(true, [this]() {
                m_auraVoiceTriggerSeq.fetch_add(1, std::memory_order_acq_rel);
            });
        }
        while (sessionAlive.load() && !m_stop.load()) {
            const auto loopNowTp = std::chrono::steady_clock::now();
            m_deckCtrl.tick_watchdog(loopNowTp);
            m_gamepadCtrl.tick_watchdog(loopNowTp);
            if (useProtoV2 && tcpH2C.is_ready()) {
                uint64_t curVoiceSeq = m_auraVoiceTriggerSeq.load(std::memory_order_acquire);
                if (curVoiceSeq != seenVoiceTrigSeq) {
                    seenVoiceTrigSeq = curVoiceSeq;
                    uint64_t ctrlSid = m_lastControlStreamId.load(std::memory_order_relaxed);
                    bool isVoiceCarrier = clientWindowFocused.load(std::memory_order_relaxed) ||
                        (!m_anyVideoStreamFocused.load(std::memory_order_relaxed) &&
                         (ctrlSid == streamSessionId || ctrlSid == 0));
                    if (isVoiceCarrier) {
                        if (auto* ctrlCh = tcpH2C.channel(D2X_CHAN_CONTROL)) {
                            uint8_t one = 1u;
                            std::vector<uint8_t> frame;
                            if (ctrlCh->encrypt_kde2(D2X_TYPE_CTRL_OPEN_AURA_VOICE, 0, h2cControlSeq++,
                                                     &one, 1u, frame)) {
                                if (!send_all(s, frame.data(), frame.size())) {
                                    sessionAlive.store(false);
                                    break;
                                }
                            }
                        }
                    }
                }
                uint64_t gpSid = m_lastGamepadStreamId.load(std::memory_order_relaxed);
                bool isCarrier = (gpSid == streamSessionId) ||
                                 (gpSid == 0 && clientWindowFocused.load(std::memory_order_relaxed));
                if (isCarrier) {
                    D2xGamepadFeedbackPayload gpFb{};
                    while (m_gamepadCtrl.poll_feedback(seenGamepadFbSeq, gpFb)) {
                        if (auto* gpCh = tcpH2C.channel(D2X_CHAN_GAMEPAD)) {
                            std::vector<uint8_t> frame;
                            if (gpCh->encrypt_kde2(D2X_TYPE_GAMEPAD_FEEDBACK, 0, h2cGamepadSeq++,
                                                   reinterpret_cast<const uint8_t*>(&gpFb), sizeof(gpFb), frame)) {
                                if (!send_all(s, frame.data(), frame.size())) {
                                    sessionAlive.store(false);
                                    break;
                                }
                            }
                        }
                    }
                    if (!sessionAlive.load()) break;
                } else {
                    seenGamepadFbSeq = m_gamepadCtrl.current_feedback_seq();
                }
            }
            if (!clientWindowFocused.load(std::memory_order_relaxed) &&
                !m_anyVideoStreamFocused.load(std::memory_order_relaxed) &&
                heldKeys.held_count() > 0) {
                int64_t refMs = std::max(unfocusedSinceMs.load(std::memory_order_relaxed),
                                         lastStreamInputMs.load(std::memory_order_relaxed));
                if (now_steady_ms() - refMs >= 350) {
                    heldKeys.release_all();
                }
            }
            if (m_hostShutdownAnnounced.load(std::memory_order_acquire) && !sentShutdownFlag) {
                if (!sendVideoPacket(KDV_FLAG_HOST_SHUTDOWN, 0, 0, 0, nullptr, 0, 0)) {
                    sessionAlive.store(false);
                    break;
                }
                sentShutdownFlag = true;
            } else if (!m_hostShutdownAnnounced.load(std::memory_order_acquire) && sentShutdownFlag) {
                if (!sendVideoPacket(KDV_FLAG_HOST_SHUTDOWN_CANCELLED, 0, 0, 0, nullptr, 0, 0)) {
                    sessionAlive.store(false);
                    break;
                }
                sentShutdownFlag = false;
            }
            if (m_hostShutdownConfirmed.load(std::memory_order_acquire)) {
                shutdown(s, SD_BOTH);
                sessionAlive.store(false);
                break;
            }

            bool needRebind = false;
            bool rawSecureActive = secTrans.poll_is_secure(
                isWindow,
                SysBridgeClient::instance().is_raw_secure_desktop_active(),
                loopNowTp,
                is_input_desktop_or_lock_cover_active
            );

            if (isShellFlyoutOnly && rawSecureActive) {
                sendEphemeralClosePacket();
                sessionAlive.store(false);
                break;
            }
            if (isTemporarySecureStream) {
                if (rawSecureActive) {
                    sawRawSecureActive = true;
                    hasNonSecureSince = false;
                } else {
                    if (!hasNonSecureSince) {
                        hasNonSecureSince = true;
                        nonSecureSinceTp = loopNowTp;
                    }
                    const auto exitGrace = sawRawSecureActive
                        ? std::chrono::milliseconds(220)
                        : std::chrono::milliseconds(1000);
                    if ((loopNowTp - nonSecureSinceTp) >= exitGrace) {
                        DESK2XR_LOG_INFO("[stream] secure:%s exited secure desktop -> closing temporary stream (saw=%d)",
                                         id.c_str(), sawRawSecureActive ? 1 : 0);
                        sendEphemeralClosePacket();
                        sessionAlive.store(false);
                        break;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(25));
                    continue;
                }
            } else {
                const bool hostSecureAnyStreamNow = hostSecProbeCache.poll(
                    SysBridgeClient::instance().is_raw_secure_desktop_active(),
                    loopNowTp,
                    is_input_desktop_or_lock_cover_active
                );
                if (!pushSecureDesktopIfChanged(hostSecureAnyStreamNow)) {
                    sessionAlive.store(false);
                    break;
                }
                const int64_t clampDueMs = isWindow ? pendingPostDragClampAtMs.load(std::memory_order_relaxed) : 0;
                const bool postDragClampDue = (clampDueMs > 0 && now_steady_ms() >= clampDueMs);
                const bool epochPollDue = (loopNowTp - lastWinEpochPollTp) >= std::chrono::milliseconds(150);
                if (!hostSecureAnyStreamNow &&
                    (isShellTaskbar || isWindow) &&
                    (postDragClampDue || epochPollDue)) {
                    if (postDragClampDue) {
                        pendingPostDragClampAtMs.store(0, std::memory_order_relaxed);
                    }
                    if (isWindow && targetHwnd && IsWindow(targetHwnd)) {
                        if (clampTargetWindowInWorkArea(false)) {
                            pendingPostDragClampAtMs.store(now_steady_ms() + 35, std::memory_order_relaxed);
                            cap.wake();
                        }
                        resolveRealtimeTargetRect(false);
                    }
                    if (epochPollDue) {
                        lastWinEpochPollTp = loopNowTp;
                        if (isWindow && targetHwnd && IsWindow(targetHwnd) && is_wgc_include_secondary_windows_supported()) {
                            if (clamp_owned_dialog_inside_target_window(targetHwnd)) {
                                cap.wake();
                            }
                        }
                        const uint32_t curWinEpoch = poll_top_level_windows_epoch_cached(150);
                        if (!pushWindowsEpochIfChanged(curWinEpoch)) {
                            sessionAlive.store(false);
                            break;
                        }
                    }
                }
            }

            if (!isWindow && rawSecureActive) {
                auto secNow = std::chrono::steady_clock::now();
                if (!secTrans.wasRawSecure) {
                    secTrans.on_enter_secure();
                    rawSecureEnteredAt = secNow;
                    sentPlaceholderSinceSecureEnter = false;
                    sawLiveSecureVideoSinceEnter = false;
                    lastLiveSecureVideoAt = secNow;
                    cap.stop();
                    wgcNeedsInitialBind = true;
                    forceIdrFlag.store(true);
                    lastSecureShmSeq = 0;
                    if (streamCursorLocked.exchange(false, std::memory_order_acq_rel)) {
                        udpTarget->relMouse.release_all();
                        {
                            std::lock_guard<std::mutex> lock(m_sessionsMutex);
                            refresh_any_video_stream_focused_locked();
                        }
                        PcKeyboardBridgeSession::notify_stream_focus_changed();
                    }
                    lastEncCursorLocked = false;
                }
                bool canShowSecure = SysBridgeClient::instance().is_secure_desktop_control_allowed();
                bool sysBridgeAvail = SysBridgeClient::instance().is_available();
                bool sysOperational = !isShellTaskbar && canShowSecure && sysBridgeAvail;
                streamShowingSecure.store(sysOperational);
                udpTarget->showingSecure.store(sysOperational);
                bool haveLiveSecureVideo = false;
                if (!isShellTaskbar && canShowSecure && encoderReady && curW > 0 && curH > 0) {
                    uint64_t shmSeq = 0;
                    RECT vp{}, capRc{};
                    bool gotSys = SysBridgeClient::instance().copy_secure_letterboxed(
                        static_cast<int>(curW), static_cast<int>(curH),
                        secureBgra, shmSeq, vp, capRc);
                    bool nonBlackSys = gotSys && detail::WinlogonCapturer::is_bgra_mostly_nonblack(
                        secureBgra.data(), static_cast<int>(curW), static_cast<int>(curH),
                        static_cast<size_t>(curW) * 4u);
                    if (nonBlackSys) {
                        bool needAllocSecCopy = !gpu.frameCopy;
                        if (gpu.frameCopy) {
                            D3D11_TEXTURE2D_DESC fd{};
                            gpu.frameCopy->GetDesc(&fd);
                            if (fd.Width != curW || fd.Height != curH) {
                                needAllocSecCopy = true;
                            }
                        }
                        if (needAllocSecCopy) {
                            gpu.frameCopy = nullptr;
                            D3D11_TEXTURE2D_DESC td{};
                            td.Width = curW;
                            td.Height = curH;
                            td.MipLevels = 1;
                            td.ArraySize = 1;
                            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                            td.SampleDesc.Count = 1;
                            td.Usage = D3D11_USAGE_DEFAULT;
                            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
                            gpu.d3d.device->CreateTexture2D(&td, nullptr, gpu.frameCopy.put());
                        }
                    }
                    if (nonBlackSys && gpu.frameCopy) {
                        haveLiveSecureVideo = true;
                        sawLiveSecureVideoSinceEnter = true;
                        lastLiveSecureVideoAt = secNow;
                        sentPlaceholderSinceSecureEnter = false;
                        {
                            std::lock_guard<std::mutex> lk(secureGeomMtx);
                            secureViewport = vp;
                            secureCapRect = capRc;
                            secureStreamW.store(curW);
                            secureStreamH.store(curH);
                        }
                        {
                            std::lock_guard<std::mutex> ulk(udpTarget->rectMtx);
                            udpTarget->secureViewport = vp;
                            udpTarget->secureCapRect = capRc;
                            udpTarget->secureStreamW = curW;
                            udpTarget->secureStreamH = curH;
                        }
                        const bool newShmFrame = (shmSeq != lastSecureShmSeq || lastSecureShmSeq == 0);
                        const bool wantIdr = forceIdrFlag.load(std::memory_order_relaxed);
                        const auto sinceLastEnc = secNow - lastEncode;
                        if (((newShmFrame || wantIdr) && sinceLastEnc >= std::chrono::milliseconds(16)) ||
                            sinceLastEnc >= std::chrono::milliseconds(250)) {
                            if (newShmFrame) {
                                gpu.d3d.context->UpdateSubresource(gpu.frameCopy.get(), 0, nullptr, secureBgra.data(), curW * 4, 0);
                                if (!isWindow && !targetLogicalId.empty() && (secNow - lastThumbPush) >= std::chrono::milliseconds(1600)) {
                                    lastThumbPush = secNow;
                                    m_thumbMgr.update_from_stream(targetLogicalId, gpu.d3d.device.get(), gpu.d3d.context.get(),
                                                                  gpu.frameCopy.get(), curW, curH, gpu.streamThumbRes);
                                }
                            }
                            if (forceIdrFlag.exchange(false)) {
                                enc.force_keyframe();
                                idlePolish.on_motion(std::chrono::steady_clock::now(), enc.is_nvenc());
                            }
                            uint64_t ptsUs = static_cast<uint64_t>(
                                std::chrono::duration_cast<std::chrono::microseconds>(secNow - tStart).count()
                            );
                            EncodedFrame ef;
                            if (enc.encode_bgra(gpu.frameCopy.get(), curW, curH, ptsUs, ef)) {
                                uint16_t fl = static_cast<uint16_t>(
                                    (ef.is_keyframe ? 1 : 0) |
                                    (ef.is_hevc ? 4 : 0) |
                                    (ef.is_10bit ? 8 : 0) |
                                    (ef.is_av1 ? KDV_FLAG_AV1 : 0) |
                                    KDV_FLAG_SECURE_DESKTOP_ACTIVE);
                                uint8_t cid = ef.is_av1 ? 3u : (ef.is_hevc ? (ef.is_10bit ? 2u : 1u) : 0u);
                                if (!sendVideoPacket(fl, ef.width, ef.height, ef.pts_us,
                                                     ef.data.data(), static_cast<uint32_t>(ef.data.size()), cid)) {
                                    sessionAlive.store(false);
                                    break;
                                }
                                framesSent++;
                                lastEncode = secNow;
                                int64_t secSentMs = now_steady_ms();
                                udpTarget->lastVideoFrameSentMs.store(secSentMs, std::memory_order_relaxed);
                                udpTarget->lastSecureFrameSentMs.store(secSentMs, std::memory_order_relaxed);
                            }
                            lastSecureShmSeq = shmSeq;
                        }
                    }
                }
                if (!haveLiveSecureVideo && encoderReady && curW > 0 && curH > 0) {
                    const int64_t msSinceLive = std::chrono::duration_cast<std::chrono::milliseconds>(
                        secNow - lastLiveSecureVideoAt).count();
                    const bool holdCachedLive = !isShellTaskbar && sysOperational && gpu.frameCopy &&
                                                should_hold_cached_secure_frame(sawLiveSecureVideoSinceEnter, msSinceLive);
                    if (holdCachedLive) {
                        const bool wantKeepaliveIdr = forceIdrFlag.load(std::memory_order_relaxed);
                        if (wantKeepaliveIdr || (secNow - lastEncode) >= std::chrono::milliseconds(250)) {
                            if (forceIdrFlag.exchange(false)) {
                                enc.force_keyframe();
                                idlePolish.on_motion(std::chrono::steady_clock::now(), enc.is_nvenc());
                            }
                            uint64_t ptsUs = static_cast<uint64_t>(
                                std::chrono::duration_cast<std::chrono::microseconds>(secNow - tStart).count()
                            );
                            EncodedFrame ef;
                            if (enc.encode_bgra(gpu.frameCopy.get(), curW, curH, ptsUs, ef)) {
                                uint16_t fl = static_cast<uint16_t>(
                                    (ef.is_keyframe ? 1 : 0) |
                                    (ef.is_hevc ? 4 : 0) |
                                    (ef.is_10bit ? 8 : 0) |
                                    (ef.is_av1 ? KDV_FLAG_AV1 : 0) |
                                    KDV_FLAG_SECURE_DESKTOP_ACTIVE);
                                uint8_t cid = ef.is_av1 ? 3u : (ef.is_hevc ? (ef.is_10bit ? 2u : 1u) : 0u);
                                if (!sendVideoPacket(fl, ef.width, ef.height, ef.pts_us,
                                                     ef.data.data(), static_cast<uint32_t>(ef.data.size()), cid)) {
                                    sessionAlive.store(false);
                                    break;
                                }
                                framesSent++;
                                lastEncode = secNow;
                                int64_t secSentMs = now_steady_ms();
                                udpTarget->lastVideoFrameSentMs.store(secSentMs, std::memory_order_relaxed);
                                udpTarget->lastSecureFrameSentMs.store(secSentMs, std::memory_order_relaxed);
                            }
                        }
                    } else {
                        if (sawLiveSecureVideoSinceEnter) {
                            sawLiveSecureVideoSinceEnter = false;
                            sentPlaceholderSinceSecureEnter = false;
                        }
                        const bool dueNow = (framesSent == 0) ||
                                            !sentPlaceholderSinceSecureEnter ||
                                            ((secNow - lastEncode) >= std::chrono::milliseconds(350));
                        if (dueNow) {
                            bool needAllocPlaceholder = !gpu.frameCopy;
                            if (gpu.frameCopy) {
                                D3D11_TEXTURE2D_DESC fd{};
                                gpu.frameCopy->GetDesc(&fd);
                                if (fd.Width != curW || fd.Height != curH) {
                                    needAllocPlaceholder = true;
                                }
                            }
                            if (needAllocPlaceholder) {
                                gpu.frameCopy = nullptr;
                                D3D11_TEXTURE2D_DESC td{};
                                td.Width = curW;
                                td.Height = curH;
                                td.MipLevels = 1;
                                td.ArraySize = 1;
                                td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                                td.SampleDesc.Count = 1;
                                td.Usage = D3D11_USAGE_DEFAULT;
                                td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
                                gpu.d3d.device->CreateTexture2D(&td, nullptr, gpu.frameCopy.put());
                            }
                            if (gpu.frameCopy) {
                                clearFrameCopyBlack();
                                if (!sentPlaceholderSinceSecureEnter || forceIdrFlag.exchange(false)) {
                                    enc.force_keyframe();
                                    idlePolish.on_motion(std::chrono::steady_clock::now(), enc.is_nvenc());
                                }
                                const bool reportBlocked = !isShellTaskbar && (!sysOperational ||
                                    ((secNow - rawSecureEnteredAt) >= std::chrono::milliseconds(1200)));
                                uint64_t ptsUs = static_cast<uint64_t>(
                                    std::chrono::duration_cast<std::chrono::microseconds>(secNow - tStart).count()
                                );
                                EncodedFrame ef;
                                if (enc.encode_bgra(gpu.frameCopy.get(), curW, curH, ptsUs, ef)) {
                                    uint16_t fl = static_cast<uint16_t>(
                                        (ef.is_keyframe ? 1 : 0) |
                                        (ef.is_hevc ? 4 : 0) |
                                        (ef.is_10bit ? 8 : 0) |
                                        (ef.is_av1 ? KDV_FLAG_AV1 : 0) |
                                        KDV_FLAG_SECURE_DESKTOP_ACTIVE |
                                        (reportBlocked ? KDV_FLAG_SECURE_DESKTOP_BLOCKED : 0));
                                    uint8_t cid = ef.is_av1 ? 3u : (ef.is_hevc ? (ef.is_10bit ? 2u : 1u) : 0u);
                                    if (!sendVideoPacket(fl, ef.width, ef.height, ef.pts_us,
                                                         ef.data.data(), static_cast<uint32_t>(ef.data.size()), cid)) {
                                        sessionAlive.store(false);
                                        break;
                                    }
                                    sentPlaceholderSinceSecureEnter = true;
                                    framesSent++;
                                    lastEncode = secNow;
                                    // Update lastVideoFrameSentMs to keep stream alive,
                                    // but intentionally do NOT update lastSecureFrameSentMs
                                    // so DisplaySafetyWatchdog still detects uncontrollable secure desktop!
                                    udpTarget->lastVideoFrameSentMs.store(now_steady_ms(), std::memory_order_relaxed);
                                }
                            }
                        }
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
                continue;
            } else if (secTrans.wasRawSecure) {
                streamShowingSecure.store(false);
                udpTarget->showingSecure.store(false);
                lastSeq = 0;
                forceIdrFlag.store(true);
                secTrans.on_exit_secure(std::chrono::steady_clock::now());
                DESK2XR_LOG_INFO("[stream] %s:%s secure desktop exited -> scheduling Default desktop WGC rebind",
                                 type.c_str(), id.c_str());
            }

            {
                auto exitAct = secTrans.check_exit_rebind(
                    std::chrono::steady_clock::now(), is_input_desktop_or_lock_cover_active, wgcNeedsInitialBind);
                if (exitAct == SecureDesktopTransition::ExitAction::WaitSettle ||
                    exitAct == SecureDesktopTransition::ExitAction::ReturnedToSecure) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(16));
                    continue;
                }
                if (exitAct == SecureDesktopTransition::ExitAction::ReadyToRebind) {
                    needRebind = true;
                } else if (wgcNeedsInitialBind) {
                    if (!isWindow && is_input_desktop_or_lock_cover_active()) {
                        secTrans.cachedFallbackNonDefaultDesk = true;
                        std::this_thread::sleep_for(std::chrono::milliseconds(16));
                        continue;
                    }
                    needRebind = true;
                    wgcNeedsInitialBind = false;
                }
            }

            uint64_t curEpoch = m_displayMgr.topology_epoch();
            bool epochChanged = (!isWindow && curEpoch != seenEpoch);
            auto probeNow = std::chrono::steady_clock::now();
            if (!isWindow && !epochChanged && (probeNow - lastTopologyProbe) >= std::chrono::milliseconds(1000)) {
                lastTopologyProbe = probeNow;
                MONITORINFO mi{};
                mi.cbSize = sizeof(mi);
                RECT curRect = isShellTaskbar ? shellMonRect : getLiveRect();
                if (!GetMonitorInfoW(targetHmon, &mi)) {
                    needRebind = true;
                } else if (!EqualRect(&mi.rcMonitor, &curRect)) {
                    if (isShellTaskbar) {
                        shellMonRect = mi.rcMonitor;
                        if (!isShellFlyoutOnly && !systrayCropActive) setLiveRect(mi.rcMonitor);
                        if (isShellSystrayOnly) needRebind = true;
                    } else {
                        setLiveRect(mi.rcMonitor);
                    }
                    if ((mi.rcMonitor.right - mi.rcMonitor.left) != (curRect.right - curRect.left) ||
                        (mi.rcMonitor.bottom - mi.rcMonitor.top) != (curRect.bottom - curRect.top)) {
                        needRebind = true;
                    }
                }
            }

            if (systrayPostRebindWgcCheckPending && isShellSystrayOnly) {
                if (cap.latest_seq() > systrayPostRebindBaselineSeq) {
                    systrayPostRebindWgcCheckPending = false;
                    systrayPostRebindForcedFresh = false;
                } else if ((probeNow - systrayPostRebindAtTp) >= std::chrono::milliseconds(1800)) {
                    systrayPostRebindWgcCheckPending = false;
                    if (!systrayPostRebindForcedFresh) {
                        systrayPostRebindForcedFresh = true;
                        DESK2XR_LOG_WARN("[stream] shell:%s WGC stalled 1800ms after rebind -> forcing fresh D3D rebind", id.c_str());
                        secTrans.forceFreshD3dOnRebind = true;
                    }
                }
            }

            bool deviceLost = (!gpu.d3d.device || gpu.d3d.device->GetDeviceRemovedReason() != S_OK);
            if (secTrans.forceFreshD3dOnRebind) {
                deviceLost = true;
                secTrans.forceFreshD3dOnRebind = false;
            }
            if (deviceLost) {
                needRebind = true;
            }

            if (cap.is_closed() || epochChanged || needRebind) {
                if (!isWindow && (!targetLogicalId.empty() || !targetDeviceName.empty())) {
                    if (m_displayMgr.is_ar_only_mode() && targetLogicalId.rfind("PHYSICAL", 0) == 0) {
                        break;
                    }
                    if (epochChanged) {
                        systrayPostRebindForcedFresh = false;
                        std::this_thread::sleep_for(std::chrono::milliseconds(120));
                    }
                    bool reconnected = false;
                    for (int retry = 0; retry < 16 && sessionAlive.load() && !m_stop.load(); ++retry) {
                        if (is_input_desktop_or_lock_cover_active()) {
                            secTrans.cachedFallbackNonDefaultDesk = true;
                            wgcNeedsInitialBind = true;
                            reconnected = true;
                            break;
                        }
                        uint64_t attemptEpoch = m_displayMgr.topology_epoch();
                        HMONITOR newHmon = nullptr;
                        RECT foundRect{};
                        std::string newDev;
                        int foundHz = targetRefreshHz;
                        auto mons = enumerate_monitors();
                        if (isShellTaskbar) {
                            MonitorSource shellMon{};
                            RECT nextTray{};
                            if (find_shell_taskbar_monitor_and_tray(mons, shellMon, nextTray, m_displayMgr.staging_monitor_id())) {
                                newHmon = shellMon.hmon;
                                foundRect = shellMon.rect;
                                newDev = shellMon.device_name;
                                foundHz = shellMon.refresh_hz;
                                targetLogicalId = shellMon.id;
                                targetDpiPercent = shellMon.dpi_percent;
                                initialShellTrayRect = nextTray;
                            }
                        } else {
                            for (const auto& m : mons) {
                                bool match = !targetLogicalId.empty()
                                    ? (m.id == targetLogicalId)
                                    : (!targetDeviceName.empty() && m.device_name == targetDeviceName);
                                if (match) {
                                    newHmon = m.hmon;
                                    foundRect = m.rect;
                                    newDev = m.device_name;
                                    foundHz = m.refresh_hz;
                                    break;
                                }
                            }
                        }
                        if (newHmon) {
                            cap.stop();
                            bool ok = false;
                            if (!deviceLost) {
                                ok = cap.start_monitor(gpu.d3d, newHmon);
                                if (ok) {
                                    InvalidateRect(nullptr, nullptr, FALSE);
                                    RedrawWindow(GetDesktopWindow(), nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
                                    ok = cap.wait_first_frame(1500);
                                }
                            }
                            if (!ok) {
                                D3DContext freshD3d;
                                if (create_d3d_context(freshD3d, newHmon)) {
                                    resetPopupMonOverlay();
                                    gpu.adopt_fresh_device(std::move(freshD3d), enc);
                                    winResizeDebouncer.reset();
                                    encoderReady = false;
                                    deviceLost = false;
                                    ok = cap.start_monitor(gpu.d3d, newHmon);
                                    if (ok) {
                                        InvalidateRect(nullptr, nullptr, FALSE);
                                        RedrawWindow(GetDesktopWindow(), nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
                                        ok = cap.wait_first_frame(1500);
                                    }
                                }
                            }
                            if (ok) {
                                targetHmon = newHmon;
                                liveHmon.store(newHmon);
                                if (isShellTaskbar) {
                                    shellMonRect = foundRect;
                                    if (isShellSystrayOnly) {
                                        settledSystrayUnionRect = RECT{ 0, 0, 0, 0 };
                                        systrayCropScreenRect = RECT{ 0, 0, 0, 0 };
                                        systrayCropActive = false;
                                        systrayEncW = 0;
                                        systrayEncH = 0;
                                        lastEncodedSystrayRect = RECT{ 0, 0, 0, 0 };
                                        hasPendingSystrayShrink = false;
                                        hasSentShellViewport = false;
                                        gpu.systrayChangeDet.reset();
                                        if (!systrayPostRebindForcedFresh) {
                                            systrayPostRebindWgcCheckPending = true;
                                            systrayPostRebindBaselineSeq = cap.latest_seq();
                                            systrayPostRebindAtTp = std::chrono::steady_clock::now();
                                        }
                                    }
                                    if (!isShellFlyoutOnly && !systrayCropActive) setLiveRect(foundRect);
                                } else {
                                    setLiveRect(foundRect);
                                }
                                targetDeviceName = newDev;
                                targetRefreshHz = foundHz;
                                seenEpoch = attemptEpoch;
                                lastTopologyProbe = std::chrono::steady_clock::now();
                                lastSeq = 0;
                                consecutiveEncFailures = 0;
                                secTrans.on_rebind_completed(lastTopologyProbe);
                                enc.force_keyframe();
                                idlePolish.on_motion(std::chrono::steady_clock::now(), enc.is_nvenc());
                                forceIdrFlag.store(true);
                                DESK2XR_LOG_INFO("[stream] monitor:%s rebound after topology/device change (%ldx%ld at %ld,%ld)",
                                                 targetLogicalId.c_str(),
                                                 foundRect.right - foundRect.left,
                                                 foundRect.bottom - foundRect.top,
                                                 foundRect.left, foundRect.top);
                                reconnected = true;
                                break;
                            }
                        }
                        std::this_thread::sleep_for(std::chrono::milliseconds(150));
                    }
                    if (reconnected) continue;
                } else if (isWindow && IsWindow(targetHwnd)) {
                    if (SysBridgeClient::instance().is_raw_secure_desktop_active() || is_input_desktop_or_lock_cover_active()) {
                        auto winSecNow = std::chrono::steady_clock::now();
                        if (encoderReady && gpu.frameCopy && curW > 0 && curH > 0 &&
                            (winSecNow - lastEncode) >= std::chrono::milliseconds(350)) {
                            uint64_t ptsUs = static_cast<uint64_t>(
                                std::chrono::duration_cast<std::chrono::microseconds>(winSecNow - tStart).count()
                            );
                            EncodedFrame ef;
                            if (enc.encode_bgra(gpu.frameCopy.get(), curW, curH, ptsUs, ef)) {
                                uint16_t fl = static_cast<uint16_t>(
                                    (ef.is_keyframe ? 1 : 0) |
                                    (ef.is_hevc ? 4 : 0) |
                                    (ef.is_10bit ? 8 : 0) |
                                    (ef.is_av1 ? KDV_FLAG_AV1 : 0) |
                                    KDV_FLAG_SECURE_DESKTOP_ACTIVE |
                                    KDV_FLAG_SECURE_DESKTOP_BLOCKED);
                                uint8_t cid = ef.is_av1 ? 3u : (ef.is_hevc ? (ef.is_10bit ? 2u : 1u) : 0u);
                                if (!sendVideoPacket(fl, ef.width, ef.height, ef.pts_us,
                                                     ef.data.data(), static_cast<uint32_t>(ef.data.size()), cid)) {
                                    sessionAlive.store(false);
                                    break;
                                }
                                framesSent++;
                                lastEncode = winSecNow;
                                udpTarget->lastVideoFrameSentMs.store(now_steady_ms(), std::memory_order_relaxed);
                            }
                        }
                        wgcNeedsInitialBind = true;
                        std::this_thread::sleep_for(std::chrono::milliseconds(80));
                        continue;
                    }
                    cap.stop();
                    bool ok = false;
                    if (!deviceLost) {
                        ok = cap.start_window(gpu.d3d, targetHwnd) && cap.wait_first_frame(1500);
                    }
                    if (!ok) {
                        D3DContext freshD3d;
                        if (create_d3d_context(freshD3d, nullptr)) {
                            resetPopupMonOverlay();
                            gpu.adopt_fresh_device(std::move(freshD3d), enc);
                            winResizeDebouncer.reset();
                            encoderReady = false;
                            ok = cap.start_window(gpu.d3d, targetHwnd) && cap.wait_first_frame(1500);
                        }
                    }
                    if (ok) {
                        lastSeq = 0;
                        consecutiveEncFailures = 0;
                        secTrans.on_rebind_completed(std::chrono::steady_clock::now());
                        enc.force_keyframe();
                        idlePolish.on_motion(std::chrono::steady_clock::now(), enc.is_nvenc());
                        forceIdrFlag.store(true);
                        DESK2XR_LOG_INFO("[stream] window:%s rebound after capture/device reset", id.c_str());
                        continue;
                    }
                }
                break;
            }
            uint64_t curSeq = cap.latest_seq();
            uint64_t curWakeSeq = cap.latest_wake_seq();
            auto now = std::chrono::steady_clock::now();
            if (isWindow && targetHwnd && IsWindow(targetHwnd) &&
                ((now - lastPopupZSyncTp) >= std::chrono::milliseconds(16) || curWakeSeq != lastPopupZSyncWakeSeq)) {
                lastPopupZSyncTp = now;
                lastPopupZSyncWakeSeq = curWakeSeq;
                RECT popupUnionRc{};
                collect_active_popup_overlay_rects_for_window(targetHwnd, activePopupClipRects, &popupUnionRc);
                activePopupUnionRect = activePopupClipRects.empty() ? RECT{} : popupUnionRc;
                if (activePopupClipRects.size() != lastLoggedPopupRectCount) {
                    lastLoggedPopupRectCount = activePopupClipRects.size();
                    if (!activePopupClipRects.empty()) {
                        DESK2XR_LOG_INFO("[stream] window:%s popup_overlay rects=%zu union=(%ld,%ld)-(%ld,%ld)",
                                         id.c_str(), activePopupClipRects.size(),
                                         popupUnionRc.left, popupUnionRc.top,
                                         popupUnionRc.right, popupUnionRc.bottom);
                    } else {
                        DESK2XR_LOG_INFO("[stream] window:%s popup_overlay cleared", id.c_str());
                    }
                }
                if (!activePopupClipRects.empty()) {
                    HMONITOR wantHmon = MonitorFromRect(&popupUnionRc, MONITOR_DEFAULTTONEAREST);
                    if (!popupMonActive || wantHmon != popupMonHmon || popupMonCap.is_closed()) {
                        resetPopupMonOverlay();
                        MONITORINFO mi{};
                        mi.cbSize = sizeof(mi);
                        if (wantHmon && GetMonitorInfoW(wantHmon, &mi) && popupMonCap.start_monitor(gpu.d3d, wantHmon)) {
                            popupMonCap.set_min_update_interval_ms(curIsFg ? 16u : 33u);
                            gpu.popupChangeDet.reset();
                            popupMonCap.wait_first_frame(45);
                            popupMonActive = true;
                            popupMonHmon = wantHmon;
                            popupMonRect = mi.rcMonitor;
                            lastPopupMonSeq = 0;
                        }
                    }
                } else if (popupMonActive && !hadActivePopupsLastIter &&
                           (now - popupsEmptySinceTp) >= std::chrono::milliseconds(1500)) {
                    resetPopupMonOverlay();
                }
            }
            const bool hasActiveWindowPopups = isWindow && popupMonActive && !activePopupClipRects.empty();
            if (popupMonActive) {
                popupMonCap.set_min_update_interval_ms(curIsFg ? 16u : 33u);
            }
            if (!hasActiveWindowPopups) {
                gpu.popupChangeDet.reset();
            }
            const uint64_t curPopupMonSeq = hasActiveWindowPopups ? popupMonCap.latest_seq() : 0;
            bool popupRectsChanged = false;
            if (hasActiveWindowPopups) {
                if (activePopupClipRects.size() != lastCompositedPopupClipRects.size()) {
                    popupRectsChanged = true;
                } else {
                    for (size_t pi = 0; pi < activePopupClipRects.size(); ++pi) {
                        if (!EqualRect(&activePopupClipRects[pi], &lastCompositedPopupClipRects[pi])) {
                            popupRectsChanged = true;
                            break;
                        }
                    }
                }
            } else if (!lastCompositedPopupClipRects.empty()) {
                lastCompositedPopupClipRects.clear();
            }
            bool popupMonChanged = false;
            if (hasActiveWindowPopups && curPopupMonSeq != 0 && curPopupMonSeq != lastPopupMonSeq) {
                if ((curSeq != lastSeq) || popupRectsChanged || (hadActivePopupsLastIter != hasActiveWindowPopups)) {
                    popupMonChanged = true;
                } else {
                    uint64_t checkedPopupSeq = 0;
                    popupMonChanged = popupMonCap.has_region_changed(
                        gpu.d3d.device.get(), gpu.d3d.context.get(), gpu.popupChangeDet,
                        static_cast<int>(activePopupUnionRect.left - popupMonRect.left),
                        static_cast<int>(activePopupUnionRect.top - popupMonRect.top),
                        static_cast<int>(activePopupUnionRect.right - popupMonRect.left),
                        static_cast<int>(activePopupUnionRect.bottom - popupMonRect.top),
                        checkedPopupSeq);
                    if (!popupMonChanged && checkedPopupSeq != 0) {
                        lastPopupMonSeq = checkedPopupSeq;
                    }
                }
            }
            const bool popupOverlayDirty =
                popupMonChanged ||
                (hasActiveWindowPopups && popupRectsChanged) ||
                (isWindow && (hadActivePopupsLastIter != hasActiveWindowPopups));
            if ((now - lastTierEval) >= std::chrono::milliseconds(250)) {
                lastTierEval = now;
                if (isWindow) {
                    sync_app_window_anti_occlusion(false);
                }
                size_t videoStreams = 0;
                size_t fgStreams = 0;
                {
                    std::lock_guard<std::mutex> lock(m_sessionsMutex);
                    for (const auto& a : m_activeStreams) {
                        if (a.isVideo && a.alive && a.alive->load()) {
                            videoStreams++;
                            if (a.isFocused && a.isFocused->load()) fgStreams++;
                        }
                    }
                }
                bool isFg = true;
                int64_t lastInp = std::max(lastStreamInputMs.load(), udpTarget->lastInputMs.load(std::memory_order_relaxed));
                int64_t inputAgeMs = now_steady_ms() - lastInp;
                if (videoStreams >= 2) {
                    POINT pt{};
                    RECT curLiveRect = getLiveRect();
                    if (isWindow && IsWindow(targetHwnd)) {
                        if (FAILED(DwmGetWindowAttribute(targetHwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &curLiveRect, sizeof(curLiveRect)))) {
                            GetWindowRect(targetHwnd, &curLiveRect);
                        }
                    }
                    bool cursorHit = GetCursorPos(&pt) && PtInRect(&curLiveRect, pt) &&
                        (!isWindow || is_hwnd_belonging_to_target_window(GetForegroundWindow(), targetHwnd));
                    isFg = clientWindowFocused.load() || (inputAgeMs < 3000) || cursorHit || (fgStreams == 0);
                } else {
                    int64_t unfocusAt = unfocusedSinceMs.load(std::memory_order_relaxed);
                    if (!clientWindowFocused.load(std::memory_order_relaxed) &&
                        unfocusAt > 0 &&
                        (now_steady_ms() - unfocusAt) >= 1500 &&
                        inputAgeMs >= 3000) {
                        isFg = false;
                    }
                }
                const bool vrCoexist = m_vrHost.is_session_active() && m_vrHost.is_vr_streaming_active();
                const auto vrPol = compute_vr_coexist_2d_policy(vrCoexist, isFg, isWiredUsb, fps, bitrate);
                if (vrCoexist != curVrCoexistThrottle) {
                    DESK2XR_LOG_INFO("[stream] %s:%s vr_coexist_throttle=%d (max_fps=%u cap_mbps=%.1f)",
                                     type.c_str(), id.c_str(),
                                     vrCoexist ? 1 : 0,
                                     vrPol.maxFps,
                                     static_cast<double>(vrPol.maxBitrateBps) / 1000000.0);
                }
                if (vrCoexist) {
                    curMinInterval = std::chrono::microseconds(std::max<int64_t>(1000, vrPol.minIntervalUs));
                    curStaticInterval = std::chrono::milliseconds(isFg ? 50 : 66);
                } else if (isFg) {
                    curMinInterval = minInterval;
                    curStaticInterval = std::chrono::milliseconds(33);
                } else {
                    curMinInterval = std::chrono::milliseconds(33);
                    curStaticInterval = std::chrono::milliseconds(66);
                }
                uint32_t pool = std::max<uint32_t>(bitrate, isWiredUsb ? 220000000u : 90000000u);
                uint32_t multiStreamCap = (videoStreams <= 1)
                    ? (isFg ? bitrate : std::min<uint32_t>(bitrate, isWiredUsb ? 25000000u : 12000000u))
                    : std::clamp<uint32_t>(
                        static_cast<uint32_t>(static_cast<uint64_t>(pool) * (isFg ? 2ULL : 1ULL) /
                            std::max<size_t>(2, fgStreams * 2 + (videoStreams - fgStreams))),
                        8000000u, bitrate);
                if (vrCoexist) {
                    multiStreamCap = std::min<uint32_t>(multiStreamCap, vrPol.maxBitrateBps);
                }
                const uint32_t targetEncFps = vrPol.maxFps;
                const bool modeChanged = (isFg != curIsFg) || (vrCoexist != curVrCoexistThrottle);
                SocketTcpSnapshot evalTcp = query_socket_tcp_info(s);
                if (idlePolish.is_deep_idle()) {
                    lastSendMsSample = 0.0;
                    if (encoderReady && modeChanged) {
                        uint32_t applyBr = vrCoexist
                            ? std::min<uint32_t>(abr->current_bitrate(), vrPol.maxBitrateBps)
                            : abr->current_bitrate();
                        enc.reconfigure_bitrate_fps(applyBr, targetEncFps);
                        effectiveBitrate = applyBr;
                    }
                } else {
                    uint32_t nextAbrBitrate = effectiveBitrate;
                    bool abrReconf = abr->evaluate_bitrate(now, evalTcp, lastSendMsSample, isFg, multiStreamCap, nextAbrBitrate);
                    if (encoderReady && (abrReconf || modeChanged)) {
                        uint32_t prevBr = effectiveBitrate;
                        uint32_t applyBr = abrReconf ? nextAbrBitrate : abr->current_bitrate();
                        if (vrCoexist) {
                            applyBr = std::min<uint32_t>(applyBr, vrPol.maxBitrateBps);
                        }
                        enc.reconfigure_bitrate_fps(applyBr, targetEncFps);
                        effectiveBitrate = applyBr;
                        if (abrReconf && HostLogger::instance().should_log_throttled("abr:" + streamKey, 400)) {
                            DESK2XR_LOG_INFO("[abr] %s:%s tier=%u bitrate=%u -> %u bps (rtt=%uus inFlight=%u)",
                                             type.c_str(), id.c_str(),
                                             static_cast<unsigned>(abr->current_tier()),
                                             prevBr, applyBr,
                                             evalTcp.valid ? evalTcp.rttUs : 0u,
                                             evalTcp.valid ? evalTcp.bytesInFlight : 0u);
                        }
                    }
                }
                curIsFg = isFg;
                curVrCoexistThrottle = vrCoexist;
            }

            CURSORINFO curCi{};
            curCi.cbSize = sizeof(CURSORINFO);
            BOOL gotCurInfo = GetCursorInfo(&curCi);
            DWORD curCFlags = gotCurInfo ? curCi.flags : CURSOR_SHOWING;
            bool touchSupNow = TouchCursorVisibility::instance().is_suppressed();
            bool streamFocusedNow = clientWindowFocused.load(std::memory_order_relaxed);
            bool showingSecureNow = streamShowingSecure.load(std::memory_order_relaxed);
            bool cursorPotentiallyHiddenByApp =
                streamFocusedNow && !showingSecureNow && !touchSupNow && gotCurInfo &&
                ((curCFlags & CURSOR_SUPPRESSED) == 0) &&
                (((curCFlags & CURSOR_SHOWING) == 0) || curCi.hCursor == nullptr);
            bool fgMatchesTarget = false;
            bool winHeldNow = false;
            if (cursorPotentiallyHiddenByApp) {
                winHeldNow = heldKeys.is_win_held() ||
                             (((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) != 0);
                if (!winHeldNow) {
                    fgMatchesTarget = is_foreground_on_stream_target(
                        isWindow, liveHmon.load(std::memory_order_relaxed), targetHwnd);
                }
            }
            bool nowCursorLocked = evaluate_stream_cursor_locked(
                streamFocusedNow,
                showingSecureNow,
                touchSupNow,
                gotCurInfo != FALSE,
                curCFlags,
                curCi.hCursor != nullptr,
                fgMatchesTarget,
                winHeldNow
            );
            bool prevStreamCursorLocked = streamCursorLocked.exchange(nowCursorLocked, std::memory_order_acq_rel);
            if (nowCursorLocked != prevStreamCursorLocked) {
                if (!nowCursorLocked) {
                    udpTarget->relMouse.release_all();
                }
                {
                    std::lock_guard<std::mutex> lock(m_sessionsMutex);
                    refresh_any_video_stream_focused_locked();
                }
                PcKeyboardBridgeSession::notify_stream_focus_changed();
            }

            bool rawCurVis = (gotCurInfo != FALSE) && (curCi.hCursor != nullptr) &&
                             TouchCursorVisibility::instance().should_capture_cursor(curCFlags, curCi.ptScreenPos);
            bool curInView = false;
            if (rawCurVis) {
                RECT viewRc = getLiveRect();
                if (isWindow && IsWindow(targetHwnd)) {
                    if (FAILED(DwmGetWindowAttribute(targetHwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &viewRc, sizeof(viewRc)))) {
                        GetWindowRect(targetHwnd, &viewRc);
                    }
                }
                constexpr LONG kPad = 64;
                curInView = (curCi.ptScreenPos.x >= viewRc.left - kPad &&
                             curCi.ptScreenPos.x <= viewRc.right + kPad &&
                             curCi.ptScreenPos.y >= viewRc.top - kPad &&
                             curCi.ptScreenPos.y <= viewRc.bottom + kPad);
            }
            if (isWindow && streamFocusedNow && !showingSecureNow && IsWindow(targetHwnd)) {
                const int64_t hoverNowMs = now_steady_ms();
                const int64_t hoverAgeMs = hoverNowMs - udpTarget->lastUdpHoverMs.load(std::memory_order_relaxed);
                const int64_t prevZMs = lastHoverZCheckMs.load(std::memory_order_relaxed);
                if (hoverAgeMs >= 0 && hoverAgeMs <= 250 && (hoverNowMs - prevZMs) >= 120) {
                    lastHoverZCheckMs.store(hoverNowMs, std::memory_order_relaxed);
                    const int32_t hx = udpTarget->lastUdpHoverPx.load(std::memory_order_relaxed);
                    const int32_t hy = udpTarget->lastUdpHoverPy.load(std::memory_order_relaxed);
                    if (hx > (INT32_MIN / 2) && hy > (INT32_MIN / 2)) {
                        POINT hPt{ hx, hy };
                        HWND fgCheck = GetForegroundWindow();
                        HWND hitCheck = WindowFromPoint(hPt);
                        HWND hitRootCheck = hitCheck ? GetAncestor(hitCheck, GA_ROOT) : nullptr;
                        if (!hitRootCheck) hitRootCheck = hitCheck;
                        const bool fgMismatch = !is_hwnd_belonging_to_target_window(fgCheck, targetHwnd);
                        const bool zOccluded = hitRootCheck &&
                                               !is_hwnd_belonging_to_target_window(hitCheck, targetHwnd) &&
                                               !is_benign_nonblocking_system_overlay(hitRootCheck);
                        if (fgMismatch || zOccluded) {
                            ensureTargetWindowForeground(&hPt);
                        }
                    }
                }
            }

            bool cursorOwnedByWindow = true;
            if (isWindow) {
                const uint64_t ptrSid = m_activePointerStreamId.load(std::memory_order_relaxed);
                const int64_t ptrMs = m_activePointerStreamMs.load(std::memory_order_relaxed);
                const int64_t ptrAge = (ptrMs > 0) ? (now_steady_ms() - ptrMs) : INT64_MAX;
                cursorOwnedByWindow = should_composite_app_window_cursor(
                    streamSessionId,
                    ptrSid,
                    ptrAge,
                    m_anyVideoStreamFocused.load(std::memory_order_relaxed),
                    streamFocusedNow,
                    targetHwnd,
                    curCi.ptScreenPos
                );
            }
            bool effCurVis = rawCurVis && curInView && (!isWindow || cursorOwnedByWindow);
            bool cursorChanged = (effCurVis != lastEncCursorVis) ||
                                 (effCurVis && (curCi.ptScreenPos.x != lastEncCursorPt.x ||
                                                curCi.ptScreenPos.y != lastEncCursorPt.y ||
                                                curCi.hCursor != lastEncCursorH));
            bool cursorLockChanged = (nowCursorLocked != lastEncCursorLocked);

            const bool fastShellPoll = isShellTaskbar && shell_taskbar_detail::is_shell_flyout_fast_poll_active();
            const auto shellPollInterval = fastShellPoll
                ? std::chrono::milliseconds(8)
                : (isShellFlyoutOnly ? std::chrono::milliseconds(20) : std::chrono::milliseconds(24));
            if (isShellTaskbar &&
                ((now - lastShellPollTp) >= shellPollInterval || curWakeSeq != lastWakeSeq)) {
                lastShellPollTp = now;
                refreshShellState(shellMonRect, liveHmon.load(std::memory_order_relaxed));
                if (isShellFlyoutOnly) {
                    if (shellState.hasActiveFlyout) {
                        HWND fg = GetForegroundWindow();
                        const bool fgIsShell = shell_taskbar_detail::is_shell_or_flyout_foreground_window_excluding_desktop(fg);
                        if (fgIsShell) {
                            flyoutHadShellForeground = true;
                        } else if (flyoutHadShellForeground && fg != nullptr && !shellState.hasWin32PopupMenu) {
                            DESK2XR_LOG_INFO("[stream] shell:%s fg left shell -> immediate close", id.c_str());
                            shell_taskbar_detail::arm_shell_flyout_dismiss_suppression(380);
                            shell_taskbar_detail::invalidate_shell_uia_bounds_cache();
                            sendEphemeralClosePacket();
                            sessionAlive.store(false);
                            break;
                        }
                        hasFlyoutClosedSince = false;
                        lastFlyoutUnionRect = shellState.flyoutUnionRect;
                        lastFlyoutRects = shellState.flyoutRects;
                        std::lock_guard<std::mutex> ulk(udpTarget->rectMtx);
                        udpTarget->shellTrayRect = RECT{ 0, 0, 0, 0 };
                        udpTarget->shellFlyoutRects = shellState.flyoutRects;
                    } else {
                        if (shell_taskbar_detail::is_shell_flyout_dismiss_suppressed()) {
                            DESK2XR_LOG_INFO("[stream] shell:%s dismissed (suppressed) -> immediate close", id.c_str());
                            sendEphemeralClosePacket();
                            sessionAlive.store(false);
                            break;
                        }
                        if (!hasFlyoutClosedSince) {
                            hasFlyoutClosedSince = true;
                            flyoutClosedSinceTp = now;
                        } else if ((now - flyoutClosedSinceTp) >= std::chrono::milliseconds(32)) {
                            DESK2XR_LOG_INFO("[stream] shell:%s flyout dismissed -> closing ephemeral window", id.c_str());
                            sendEphemeralClosePacket();
                            sessionAlive.store(false);
                            break;
                        }
                    }
                } else {
                    {
                        std::lock_guard<std::mutex> ulk(udpTarget->rectMtx);
                        udpTarget->shellTrayRect = isShellSystrayOnly
                            ? shellState.systrayRect
                            : shellState.trayRect;
                        if (isShellSystrayOnly) {
                            udpTarget->shellFlyoutRects.clear();
                        } else {
                            udpTarget->shellFlyoutRects = shellState.flyoutRects;
                        }
                    }
                    // Push flyout open/close + tight bounds immediately over control channel without waiting for video encode.
                    if (!pushShellViewportIfChanged(false)) {
                        sessionAlive.store(false);
                        break;
                    }
                }
            }
            if (isShellFlyoutOnly && !shellState.hasActiveFlyout) {
                // Freeze last valid menu frame during short dismiss grace; never encode exposed background.
                cap.wait_for_frame_or_wake(curSeq, curWakeSeq, 8);
                continue;
            }
            const bool flyoutChanged = isShellTaskbar && (shellState.hasActiveFlyout != lastShellFlyoutOpen);
            const bool systrayRectChanged = useSystrayGpuCrop &&
                !EqualRect(&shellState.systrayRect, &lastEncodedSystrayRect);

            bool needInitialBurst = (framesSent < 3);
            bool seqAdvanced = (curSeq != lastSeq) || popupOverlayDirty;
            bool vsyncNativeRate = curIsFg && !curVrCoexistThrottle && !isWindow && targetRefreshHz > 0 &&
                                   static_cast<uint32_t>(targetRefreshHz) <= fps;
            const bool wantIdrNow = forceIdrFlag.load(std::memory_order_relaxed);
            const int64_t recentWinInputAgeMs = isWindow
                ? (now_steady_ms() - std::max(lastStreamInputMs.load(std::memory_order_relaxed),
                                              udpTarget->lastInputMs.load(std::memory_order_relaxed)))
                : INT64_MAX;
            const bool recentWinInputKeepWarm = isWindow && (hasActiveWindowPopups || (recentWinInputAgeMs >= 0 && recentWinInputAgeMs < 500));
            const bool systrayIdleCheckMode =
                isShellSystrayOnly && !curIsFg && !effCurVis && !fastShellPoll && !shellState.hasActiveFlyout;
            if (needInitialBurst ||
                (seqAdvanced && !(useSystrayGpuCrop && systrayCropActive)) ||
                cursorChanged || cursorLockChanged || flyoutChanged || systrayRectChanged || wantIdrNow || recentWinInputKeepWarm) {
                lastMotionTp = now;
                idlePolish.on_motion(now, enc.is_nvenc());
            }
            const uint16_t capFpsNow = clientFpsCap.load(std::memory_order_relaxed);
            const bool fpsCappedBelowTarget = (capFpsNow > 0u && capFpsNow < static_cast<uint16_t>(fps));
            uint32_t desiredWgcIntervalMs = 1u;
            if (systrayIdleCheckMode) {
                desiredWgcIntervalMs = 100u;
            } else if (fpsCappedBelowTarget && capFpsNow > 0u) {
                const uint32_t rawMs = 1000u / static_cast<uint32_t>(capFpsNow);
                desiredWgcIntervalMs = std::clamp<uint32_t>(rawMs > 4u ? (rawMs - 4u) : 1u, 1u, 120u);
            } else if (!curIsFg) {
                desiredWgcIntervalMs = 28u;
            }
            if (curVrCoexistThrottle) {
                desiredWgcIntervalMs = std::max<uint32_t>(desiredWgcIntervalMs, curIsFg ? 28u : 45u);
            }
            cap.set_min_update_interval_ms(desiredWgcIntervalMs);
            const auto effMinInterval = fpsCappedBelowTarget
                ? std::chrono::microseconds(1000000 / capFpsNow - 1200)
                : (systrayIdleCheckMode ? std::chrono::microseconds(100000) : curMinInterval);
            bool hasNewFrame = flyoutChanged || systrayRectChanged ||
                               (seqAdvanced && ((vsyncNativeRate && !fpsCappedBelowTarget && !systrayIdleCheckMode) || (now - lastEncode) >= effMinInterval)) ||
                               (cursorChanged && (now - lastEncode) >= effMinInterval) ||
                               cursorLockChanged;
            const uint32_t idlePolishBr = (useProtoV2 && udpTarget->lastClientFrameAckMs.load(std::memory_order_relaxed) == 0)
                ? 0u
                : effectiveBitrate;
            StillnessPolishController::IdleAction idleAct =
                (!needInitialBurst && !hasNewFrame)
                    ? idlePolish.evaluate_idle(now, abr->current_tier(), enc.is_nvenc(), idlePolishBr)
                    : StillnessPolishController::IdleAction::Wait;
            if (idleAct == StillnessPolishController::IdleAction::SendKeepalive) {
                if (!sendIdleKeepalivePacket()) {
                    sessionAlive.store(false);
                    break;
                }
                idlePolish.note_socket_write(now);
                cap.wait_for_frame_or_wake(curSeq, curWakeSeq, curIsFg ? 24u : 45u);
                continue;
            }
            const bool wantPolishFrame = (idleAct == StillnessPolishController::IdleAction::SendPolishFrame);

            if (!needInitialBurst && !hasNewFrame && !wantPolishFrame) {
                uint32_t waitMs = idlePolish.is_deep_idle()
                    ? (curIsFg ? 24u : 45u)
                    : (curIsFg ? 6u : 16u);
                if (seqAdvanced || cursorChanged) {
                    auto elapsedUs = std::chrono::duration_cast<std::chrono::microseconds>(now - lastEncode).count();
                    auto targetUs = effMinInterval.count();
                    if (targetUs > elapsedUs) {
                        uint32_t remMs = static_cast<uint32_t>((targetUs - elapsedUs + 999) / 1000);
                        uint32_t maxWaitMs = (fpsCappedBelowTarget || systrayIdleCheckMode) ? 100u : 33u;
                        waitMs = std::clamp<uint32_t>(remMs, 1u, maxWaitMs);
                    } else {
                        waitMs = 1u;
                    }
                }
                if (fastShellPoll) {
                    waitMs = std::min<uint32_t>(waitMs, 6u);
                }
                if (seqAdvanced || cursorChanged) {
                    cap.wait_for_wake_only(curWakeSeq, waitMs);
                } else {
                    cap.wait_for_frame_or_wake(curSeq, curWakeSeq, waitMs);
                }
                continue;
            }

            if (!isWiredUsb) {
                if ((framesSent & 3ULL) == 0 || !cachedPreTcp.valid) {
                    cachedPreTcp = query_socket_tcp_info(s);
                }
                if (abr->should_gate_pre_encode(cachedPreTcp, needInitialBurst || forceIdrFlag.load())) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(3));
                    continue;
                }
            }

            const bool pendingUnlockVerify = (!isWindow && secTrans.has_pending_post_unlock_verify());
            const bool allowCursorComposite = (!hasActiveWindowPopups && (!isWindow || effCurVis));
            ID3D11Texture2D* directEncTex = (!pendingUnlockVerify && !isShellTaskbar && !hasActiveWindowPopups && encoderReady)
                ? enc.direct_bgra_input_texture(curW, curH)
                : nullptr;
            bool usedDirectEncTex = false;
            const bool canZeroCopyBorrow = (!directEncTex && !allowCursorComposite && !hasActiveWindowPopups &&
                                            !isShellTaskbar && !pendingUnlockVerify);
            WgcCapture::ScopedBorrowedFrame borrowedFrame;
            ID3D11Texture2D* activeFrameTex = nullptr;
            uint32_t w = 0, h = 0;
            uint64_t seq = 0;
            if (canZeroCopyBorrow) {
                if (!cap.borrow_latest_frame(borrowedFrame)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    continue;
                }
                activeFrameTex = borrowedFrame.tex;
                w = borrowedFrame.w;
                h = borrowedFrame.h;
                seq = borrowedFrame.seq;
            } else {
                if (!cap.copy_latest_frame(gpu.d3d.device.get(), gpu.d3d.context.get(), gpu.frameCopy, w, h, seq,
                                           directEncTex, curW, curH, &usedDirectEncTex, allowCursorComposite)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    continue;
                }
                activeFrameTex = usedDirectEncTex ? directEncTex : gpu.frameCopy.get();
            }
            if (hasActiveWindowPopups) {
                uint32_t pmW = 0, pmH = 0;
                uint64_t pmSeq = 0;
                if (popupMonCap.copy_latest_frame(gpu.d3d.device.get(), gpu.d3d.context.get(),
                                                  popupMonFrameCopy, pmW, pmH, pmSeq,
                                                  nullptr, 0, 0, nullptr, false) &&
                    popupMonFrameCopy) {
                    const RECT winVisRc = window_tools_detail::query_visible_window_rect(targetHwnd);
                    overlay_monitor_popups_onto_window_texture(
                        gpu.d3d.context.get(), gpu.frameCopy.get(), w, h, winVisRc,
                        popupMonFrameCopy.get(), pmW, pmH, popupMonRect, activePopupClipRects
                    );
                    const int px0 = std::max<int>(0, static_cast<int>(activePopupUnionRect.left - popupMonRect.left));
                    const int py0 = std::max<int>(0, static_cast<int>(activePopupUnionRect.top - popupMonRect.top));
                    const int px1 = std::min<int>(static_cast<int>(pmW), static_cast<int>(activePopupUnionRect.right - popupMonRect.left));
                    const int py1 = std::min<int>(static_cast<int>(pmH), static_cast<int>(activePopupUnionRect.bottom - popupMonRect.top));
                    if (px1 > px0 && py1 > py0) {
                        (void)gpu.popupChangeDet.has_changed_region(
                            gpu.d3d.device.get(), gpu.d3d.context.get(), popupMonFrameCopy.get(),
                            pmW, pmH,
                            static_cast<uint32_t>(px0), static_cast<uint32_t>(py0),
                            static_cast<uint32_t>(px1 - px0), static_cast<uint32_t>(py1 - py0));
                    }
                    lastPopupMonSeq = pmSeq;
                    lastCompositedPopupClipRects = activePopupClipRects;
                }
                if (effCurVis) {
                    cap.composite_cursor_on_texture(gpu.d3d.device.get(), gpu.d3d.context.get(), gpu.frameCopy.get(), w, h);
                }
            }
            if (hadActivePopupsLastIter && !hasActiveWindowPopups) {
                popupsEmptySinceTp = now;
            }
            hadActivePopupsLastIter = hasActiveWindowPopups;
            lastWakeSeq = curWakeSeq;
            lastEncCursorVis = effCurVis;
            if (effCurVis) {
                lastEncCursorPt = curCi.ptScreenPos;
                lastEncCursorH = curCi.hCursor;
            }
            if (pendingUnlockVerify) {
                int retriesBefore = secTrans.postSecureVerifyRetriesLeft;
                auto vr = secTrans.verify_post_unlock_frame(now, seq, [&]() {
                    return gpu.nonBlackProbe.has_visible_content(
                        gpu.d3d.device.get(), gpu.d3d.context.get(), gpu.frameCopy.get());
                });
                if (vr == SecureDesktopTransition::VerifyResult::ConfirmedNonBlack) {
                    DESK2XR_LOG_INFO("[stream] %s:%s post-unlock capture verified non-black (retries_left=%d)",
                                     type.c_str(), id.c_str(), retriesBefore);
                } else if (vr == SecureDesktopTransition::VerifyResult::WaitNextProbe) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(16));
                    continue;
                } else if (vr == SecureDesktopTransition::VerifyResult::RebindAgain) {
                    wgcNeedsInitialBind = true;
                    DESK2XR_LOG_WARN("[stream] %s:%s post-unlock frame still black -> rebinding WGC (fresh_d3d=%d retries_left=%d)",
                                     type.c_str(), id.c_str(), secTrans.forceFreshD3dOnRebind ? 1 : 0, secTrans.postSecureVerifyRetriesLeft);
                    continue;
                } else if (vr == SecureDesktopTransition::VerifyResult::Exhausted) {
                    DESK2XR_LOG_WARN("[stream] %s:%s post-unlock frame remained dark after retries; proceeding normally",
                                     type.c_str(), id.c_str());
                }
            }
            if (isWindow && activeFrameTex) {
                const int64_t motionNowMs = now_steady_ms();
                if ((motionNowMs - lastMotionProbeMs) >= 500) {
                    lastMotionProbeMs = motionNowMs;
                    const bool prevDyn = streamDynamicContent.load(std::memory_order_relaxed);
                    bool nowDyn = prevDyn;
                    if (seq != lastMotionProbeSeq) {
                        lastMotionProbeSeq = seq;
                        const float ratio = motionProbe.sample_changed_ratio(
                            gpu.d3d.device.get(), gpu.d3d.context.get(), activeFrameTex);
                        nowDyn = motionClassifier.observe(motionNowMs, ratio);
                    } else {
                        nowDyn = motionClassifier.tick_idle(motionNowMs);
                    }
                    if (nowDyn != prevDyn) {
                        streamDynamicContent.store(nowDyn, std::memory_order_relaxed);
                        DESK2XR_LOG_INFO("[staging] window:%s dynamic_content=%d", id.c_str(), nowDyn ? 1 : 0);
                        sync_app_window_anti_occlusion(false);
                    }
                }
            }
            const std::string streamThumbKey = isWindow
                ? (id.empty() ? std::string() : ("win:" + id))
                : (!isShellTaskbar ? targetLogicalId : std::string());
            if (!streamThumbKey.empty()) {
                if (gpu.streamThumbRes.readbackPending) {
                    m_thumbMgr.poll_pending_readback_only(gpu.d3d.context.get(), gpu.streamThumbRes);
                } else if ((now - lastThumbPush) >= std::chrono::milliseconds(1600)) {
                    lastThumbPush = now;
                    ID3D11Texture2D* thumbSrcTex = activeFrameTex;
                    m_thumbMgr.update_from_stream(streamThumbKey, gpu.d3d.device.get(), gpu.d3d.context.get(),
                                                  thumbSrcTex, w, h, gpu.streamThumbRes);
                }
            }

            bool resChanged = false;
            ID3D11Texture2D* encSrcTex = activeFrameTex;
            uint32_t encSrcW = w;
            uint32_t encSrcH = h;
            bool allowFlyoutReinit = true;
            if (isShellFlyoutOnly) {
                const RECT rawUseUnion = shellState.hasActiveFlyout ? shellState.flyoutUnionRect : lastFlyoutUnionRect;
                const auto& useRects = shellState.hasActiveFlyout ? shellState.flyoutRects : lastFlyoutRects;
                RECT cropUnion = rawUseUnion;
                const bool settledValid =
                    (settledFlyoutUnionRect.right - settledFlyoutUnionRect.left) >= 500 &&
                    (settledFlyoutUnionRect.bottom - settledFlyoutUnionRect.top) >= 500;
                const bool rawLargeCard =
                    (rawUseUnion.right - rawUseUnion.left) >= 500 &&
                    (rawUseUnion.bottom - rawUseUnion.top) >= 500;
                const bool minorStartSearchJitter =
                    settledValid && rawLargeCard &&
                    std::abs(rawUseUnion.left - settledFlyoutUnionRect.left) <= 48 &&
                    std::abs(rawUseUnion.top - settledFlyoutUnionRect.top) <= 48 &&
                    std::abs(rawUseUnion.right - settledFlyoutUnionRect.right) <= 48 &&
                    std::abs(rawUseUnion.bottom - settledFlyoutUnionRect.bottom) <= 48;
                if (minorStartSearchJitter) {
                    // Absorb minor StartMenu <-> SearchHost card height/edge jitter without resizing XR window.
                    cropUnion = settledFlyoutUnionRect;
                    pendingFlyoutW = 0;
                    pendingFlyoutH = 0;
                    allowFlyoutReinit = false;
                } else if (encoderReady && flyoutEncW >= 2u && flyoutEncH >= 2u) {
                    RECT desiredScr{};
                    D3D11_BOX desiredBox{};
                    uint32_t desiredW = 0, desiredH = 0;
                    if (compute_shell_flyout_crop_rect(shellMonRect, rawUseUnion, w, h,
                                                       desiredScr, desiredBox, desiredW, desiredH)) {
                        const bool sizeDiffers =
                            std::abs(static_cast<int>(desiredW) - static_cast<int>(flyoutEncW)) >= 4 ||
                            std::abs(static_cast<int>(desiredH) - static_cast<int>(flyoutEncH)) >= 4;
                        if (sizeDiffers) {
                            const bool matchesPending =
                                pendingFlyoutW > 0 && pendingFlyoutH > 0 &&
                                std::abs(static_cast<int>(desiredW) - static_cast<int>(pendingFlyoutW)) <= 4 &&
                                std::abs(static_cast<int>(desiredH) - static_cast<int>(pendingFlyoutH)) <= 4;
                            if (!matchesPending) {
                                pendingFlyoutW = desiredW;
                                pendingFlyoutH = desiredH;
                                pendingFlyoutSinceTp = now;
                            }
                            if ((now - pendingFlyoutSinceTp) >= std::chrono::milliseconds(160)) {
                                // New flyout size has stayed stable >=160ms; commit resize.
                                settledFlyoutUnionRect = rawUseUnion;
                                pendingFlyoutW = 0;
                                pendingFlyoutH = 0;
                                allowFlyoutReinit = true;
                            } else {
                                // Debounce mid-animation XAML open/close slide resizes.
                                if (settledFlyoutUnionRect.right > settledFlyoutUnionRect.left &&
                                    settledFlyoutUnionRect.bottom > settledFlyoutUnionRect.top) {
                                    cropUnion = settledFlyoutUnionRect;
                                }
                                allowFlyoutReinit = false;
                            }
                        } else {
                            pendingFlyoutW = 0;
                            pendingFlyoutH = 0;
                            settledFlyoutUnionRect = rawUseUnion;
                        }
                    }
                }
                RECT nextScreenCrop{};
                uint32_t nextCropW = 0, nextCropH = 0;
                if (crop_shell_flyout_gpu_texture(
                        gpu.d3d.device.get(), gpu.d3d.context.get(),
                        gpu.frameCopy.get(), w, h,
                        shellMonRect, cropUnion, useRects,
                        gpu.shellMaskedTex, gpu.shellMaskedRtv,
                        nextScreenCrop, nextCropW, nextCropH) &&
                    gpu.shellMaskedTex) {
                    setLiveRect(nextScreenCrop);
                    encSrcTex = gpu.shellMaskedTex.get();
                    encSrcW = nextCropW;
                    encSrcH = nextCropH;
                }
                usedDirectEncTex = false;
            } else if (useSystrayGpuCrop &&
                       shellState.systrayRect.right > shellState.systrayRect.left &&
                       shellState.systrayRect.bottom > shellState.systrayRect.top) {
                const bool needExpandOrClampSystray =
                    (settledSystrayUnionRect.right <= settledSystrayUnionRect.left) ||
                    (settledSystrayUnionRect.bottom <= settledSystrayUnionRect.top) ||
                    (shellState.systrayRect.left < settledSystrayUnionRect.left) ||
                    (shellState.systrayRect.top < settledSystrayUnionRect.top) ||
                    (shellState.systrayRect.right > settledSystrayUnionRect.right) ||
                    (shellState.systrayRect.bottom > settledSystrayUnionRect.bottom) ||
                    (settledSystrayUnionRect.left < shellMonRect.left) ||
                    (settledSystrayUnionRect.top < shellMonRect.top) ||
                    (settledSystrayUnionRect.right > shellMonRect.right) ||
                    (settledSystrayUnionRect.bottom > shellMonRect.bottom);
                bool needResetSystrayUnion = needExpandOrClampSystray;
                if (needExpandOrClampSystray) {
                    hasPendingSystrayShrink = false;
                } else if (should_shrink_settled_systray_union(settledSystrayUnionRect, shellState.systrayRect)) {
                    if (!hasPendingSystrayShrink) {
                        hasPendingSystrayShrink = true;
                        pendingSystrayShrinkSinceTp = now;
                    } else if ((now - pendingSystrayShrinkSinceTp) >= std::chrono::milliseconds(1200)) {
                        needResetSystrayUnion = true;
                        hasPendingSystrayShrink = false;
                    }
                } else {
                    hasPendingSystrayShrink = false;
                }
                if (needResetSystrayUnion) {
                    settledSystrayUnionRect = make_padded_systray_crop_union(shellMonRect, shellState.systrayRect);
                }
                RECT nextScreenCrop{};
                uint32_t nextCropW = 0, nextCropH = 0;
                const std::vector<RECT> trayOnlyRects{ shellState.systrayRect };
                if (crop_shell_flyout_gpu_texture(
                        gpu.d3d.device.get(), gpu.d3d.context.get(),
                        gpu.frameCopy.get(), w, h,
                        shellMonRect, settledSystrayUnionRect, trayOnlyRects,
                        gpu.shellMaskedTex, gpu.shellMaskedRtv,
                        nextScreenCrop, nextCropW, nextCropH,
                        256u, 256u) &&
                    gpu.shellMaskedTex) {
                    systrayCropActive = true;
                    systrayCropScreenRect = nextScreenCrop;
                    setLiveRect(nextScreenCrop);
                    encSrcTex = gpu.shellMaskedTex.get();
                    encSrcW = nextCropW;
                    encSrcH = nextCropH;
                    usedDirectEncTex = false;
                }
            }

            const bool systrayCropSizeChanged =
                systrayCropActive && (encSrcW != systrayEncW || encSrcH != systrayEncH);
            if (useSystrayGpuCrop && systrayCropActive && gpu.shellMaskedTex) {
                const bool systrayPixelsChanged = gpu.systrayChangeDet.has_changed(
                    gpu.d3d.device.get(), gpu.d3d.context.get(),
                    gpu.shellMaskedTex.get(), encSrcW, encSrcH
                );
                if (encoderReady && !needInitialBurst && !wantPolishFrame &&
                    !systrayCropSizeChanged && !systrayRectChanged && !wantIdrNow && !flyoutChanged &&
                    !cursorChanged && !cursorLockChanged && !systrayPixelsChanged) {
                    lastSeq = seq;
                    lastEncode = now;
                    const uint32_t idlePolishBr = (useProtoV2 && udpTarget->lastClientFrameAckMs.load(std::memory_order_relaxed) == 0)
                        ? 0u
                        : effectiveBitrate;
                    if (idlePolish.evaluate_idle(now, abr->current_tier(), enc.is_nvenc(), idlePolishBr) ==
                        StillnessPolishController::IdleAction::SendKeepalive) {
                        if (!sendIdleKeepalivePacket()) {
                            sessionAlive.store(false);
                            break;
                        }
                        idlePolish.note_socket_write(now);
                    }
                    continue;
                }
                if (systrayPixelsChanged) {
                    lastMotionTp = now;
                    idlePolish.on_motion(now, enc.is_nvenc());
                }
            }
            const bool rawResChanged = (!isShellFlyoutOnly && !systrayCropActive && (w != curW || h != curH));
            const bool wantResReinit = rawResChanged && (
                !isWindow || !encoderReady ||
                winResizeDebouncer.should_reinit(curW, curH, w, h, now_steady_ms())
            );
            if (!rawResChanged && isWindow) {
                winResizeDebouncer.reset();
            }
            if (rawResChanged && !wantResReinit) {
                usedDirectEncTex = false;
            }
            if (!encoderReady ||
                wantResReinit ||
                systrayCropSizeChanged ||
                (isShellFlyoutOnly && allowFlyoutReinit &&
                 (std::abs(static_cast<int>(encSrcW) - static_cast<int>(flyoutEncW)) >= 4 ||
                  std::abs(static_cast<int>(encSrcH) - static_cast<int>(flyoutEncH)) >= 4))) {
                usedDirectEncTex = false;
                effectiveBitrate = abr->current_bitrate();
                if (!enc.init(gpu.d3d.device.get(), gpu.d3d.context.get(), encSrcW, encSrcH, fps, effectiveBitrate,
                              codecPref, gpu.d3d.hasAdapterLuid ? &gpu.d3d.adapterLuid : nullptr, maxEdge)) {
                    if (++consecutiveEncFailures <= 6 && sessionAlive.load() && !m_stop.load()) {
                        DESK2XR_LOG_WARN("[stream] %s:%s enc.init failed (%d/6); rebuilding D3D context...",
                                         type.c_str(), id.c_str(), consecutiveEncFailures);
                        encoderReady = false;
                        gpu.d3d.device = nullptr; // Trigger deviceLost recovery on next loop iteration
                        std::this_thread::sleep_for(std::chrono::milliseconds(150));
                        continue;
                    }
                    break;
                }
                DESK2XR_LOG_INFO("[stream] %s:%s reinit transport=%s codec=%s hw=%d encoder=%s %ux%u @ %u bps",
                                 type.c_str(), id.c_str(),
                                 isWiredUsb ? "USB" : (isTailscaleIp ? "Tailscale" : "LAN"),
                                 enc.is_av1() ? "AV1" : (enc.is_10bit() ? "HEVC10" : (enc.is_hevc() ? "HEVC" : "H264")),
                                 enc.is_hardware() ? 1 : 0,
                                 enc.encoder_name().c_str(),
                                 enc.enc_width(), enc.enc_height(), effectiveBitrate);
                resChanged = encoderReady;
                encoderReady = true;
                curW = w;
                curH = h;
                winResizeDebouncer.reset();
                gpu.systrayChangeDet.reset();
                if (isShellFlyoutOnly) {
                    flyoutEncW = encSrcW;
                    flyoutEncH = encSrcH;
                    if (settledFlyoutUnionRect.right <= settledFlyoutUnionRect.left ||
                        settledFlyoutUnionRect.bottom <= settledFlyoutUnionRect.top) {
                        settledFlyoutUnionRect = shellState.hasActiveFlyout ? shellState.flyoutUnionRect : lastFlyoutUnionRect;
                    }
                } else if (systrayCropActive) {
                    systrayEncW = encSrcW;
                    systrayEncH = encSrcH;
                }
                enc.force_keyframe();
                idlePolish.on_motion(now, enc.is_nvenc());
            } else if (isShellFlyoutOnly) {
                curW = w;
                curH = h;
                if (encSrcW != flyoutEncW || encSrcH != flyoutEncH) {
                    encSrcW = flyoutEncW;
                    encSrcH = flyoutEncH;
                }
            } else if (systrayCropActive) {
                curW = w;
                curH = h;
            }

            if (forceIdrFlag.exchange(false)) {
                enc.force_keyframe();
                gpu.systrayChangeDet.reset();
                idlePolish.on_motion(now, enc.is_nvenc());
            }

            if (isShellTaskbar && !isShellFlyoutOnly && !systrayCropActive) {
                const RECT baseMaskRect = isShellSystrayOnly
                    ? shellState.systrayRect
                    : shellState.trayRect;
                const std::vector<RECT> emptyFlyouts;
                if (apply_shell_taskbar_gpu_mask(
                        gpu.d3d.device.get(), gpu.d3d.context.get(),
                        gpu.frameCopy.get(), w, h,
                        shellMonRect, baseMaskRect,
                        isShellSystrayOnly ? emptyFlyouts : shellState.flyoutRects,
                        gpu.shellMaskedTex, gpu.shellMaskedRtv) &&
                    gpu.shellMaskedTex) {
                    encSrcTex = gpu.shellMaskedTex.get();
                }
                usedDirectEncTex = false;
            }

            uint64_t ptsUs = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(now - tStart).count()
            );

            EncodedFrame ef;
            auto tEnc0 = std::chrono::steady_clock::now();
            struct PolishGuard {
                VideoEncoder& e;
                bool active = false;
                ~PolishGuard() {
                    if (active) e.set_polish_mode(false);
                }
            } polishGuard{ enc, false };
            if (wantPolishFrame && encoderReady) {
                polishGuard.active = enc.set_polish_mode(true);
            }
            bool encOk = usedDirectEncTex
                ? enc.encode_precopied_input(ptsUs, ef)
                : enc.encode_bgra(encSrcTex, encSrcW, encSrcH, ptsUs, ef);
            if (encOk && !isShellTaskbar && !isTemporarySecureStream && useProtoV2 && tcpH2C.is_ready()) {
                const uint64_t stereoNowMs = static_cast<uint64_t>(now_steady_ms());
                ID3D11Texture2D* stereoSrcTex = usedDirectEncTex ? activeFrameTex : encSrcTex;
                const uint32_t stereoSrcW = usedDirectEncTex ? w : encSrcW;
                const uint32_t stereoSrcH = usedDirectEncTex ? h : encSrcH;
                if (stereoSrcTex && gpu.stereoDetector.should_probe_now(stereoNowMs)) {
                    std::string titleHint;
                    HWND titleHwnd = nullptr;
                    if (isWindow && targetHwnd && IsWindow(targetHwnd)) {
                        titleHwnd = targetHwnd;
                    } else if (!isWindow) {
                        HWND fg = GetForegroundWindow();
                        if (fg && MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST) == targetHmon) {
                            titleHwnd = fg;
                        }
                    }
                    if (titleHwnd) {
                        wchar_t wbuf[256]{};
                        const int wlen = GetWindowTextW(titleHwnd, wbuf, 255);
                        if (wlen > 0) {
                            titleHint = wide_to_utf8(wbuf);
                        }
                    }
                    const Stereo3dDetection det = gpu.stereoDetector.probe(
                        gpu.d3d.device.get(), gpu.d3d.context.get(),
                        stereoSrcTex, stereoSrcW, stereoSrcH, titleHint, stereoNowMs);
                    if (!pushStereoHintIfChanged(det)) {
                        borrowedFrame.reset();
                        sessionAlive.store(false);
                        break;
                    }
                }
            }
            borrowedFrame.reset();
            if (polishGuard.active) {
                enc.set_polish_mode(false);
                polishGuard.active = false;
            }
            if (encOk) {
                consecutiveEncFailures = 0;
                auto tEnc1 = std::chrono::steady_clock::now();
                auto tSend0 = std::chrono::steady_clock::now();
                const bool winSecureNow = (isWindow || isShellTaskbar) &&
                    (SysBridgeClient::instance().is_raw_secure_desktop_active() || is_input_desktop_or_lock_cover_active());
                uint16_t fl = static_cast<uint16_t>(
                    (ef.is_keyframe ? 1 : 0) |
                    (resChanged ? 2 : 0) |
                    (ef.is_hevc ? 4 : 0) |
                    (ef.is_10bit ? 8 : 0) |
                    (ef.is_av1 ? KDV_FLAG_AV1 : 0) |
                    (nowCursorLocked ? KDV_FLAG_CURSOR_LOCKED : 0) |
                    ((isShellTaskbar && shellState.hasActiveFlyout) ? KDV_FLAG_SHELL_FLYOUT_OPEN : 0) |
                    (winSecureNow ? KDV_FLAG_SECURE_DESKTOP_ACTIVE : 0));
                if (isShellTaskbar && !isShellFlyoutOnly) {
                    if (!pushShellViewportIfChanged(true)) {
                        sessionAlive.store(false);
                        break;
                    }
                    lastShellFlyoutOpen = shellState.hasActiveFlyout;
                }
                uint8_t cid = ef.is_av1 ? 3u : (ef.is_hevc ? (ef.is_10bit ? 2u : 1u) : 0u);
                if (!sendVideoPacket(fl, ef.width, ef.height, ef.pts_us,
                                     ef.data.data(), static_cast<uint32_t>(ef.data.size()), cid)) {
                    sessionAlive.store(false);
                    break;
                }
                if (useSystrayGpuCrop && systrayCropActive) {
                    lastEncodedSystrayRect = shellState.systrayRect;
                }
                lastEncCursorLocked = nowCursorLocked;
                auto tSend1 = std::chrono::steady_clock::now();
                lastSendMsSample = std::chrono::duration_cast<std::chrono::microseconds>(tSend1 - tSend0).count() / 1000.0;

                framesSent++;
                lastSeq = seq;
                lastEncode = now;
                idlePolish.note_socket_write(tSend1);
                udpTarget->lastVideoFrameSentMs.store(now_steady_ms(), std::memory_order_relaxed);

                perfFrames++;
                perfEncUs += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(tEnc1 - tEnc0).count());
                perfSendUs += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(tSend1 - tSend0).count());
                auto perfDtMs = std::chrono::duration_cast<std::chrono::milliseconds>(tSend1 - perfWinStart).count();
                if (perfDtMs >= 3000) {
                    double sec = perfDtMs / 1000.0;
                    double encFps = perfFrames / sec;
                    double wgcFps = (seq >= perfLastSeq) ? ((seq - perfLastSeq) / sec) : 0.0;
                    double avgEncMs = perfFrames ? (perfEncUs / 1000.0 / perfFrames) : 0.0;
                    double avgSendMs = perfFrames ? (perfSendUs / 1000.0 / perfFrames) : 0.0;
                    if (HostLogger::instance().should_log_throttled("perf:" + streamKey, 15000)) {
                        DESK2XR_LOG_INFO("[perf] %s:%s (%s) tier=%s target_mbps=%.1f enc_fps=%.1f wgc_fps=%.1f avg_enc_ms=%.2f avg_send_ms=%.2f",
                                         type.c_str(), id.c_str(),
                                         enc.encoder_name().c_str(),
                                         curIsFg ? "FG" : "BG",
                                         effectiveBitrate / 1000000.0,
                                         encFps, wgcFps, avgEncMs, avgSendMs);
                    }
                    perfWinStart = tSend1;
                    perfLastSeq = seq;
                    perfFrames = 0;
                    perfEncUs = 0;
                    perfSendUs = 0;
                }
            } else {
                bool removed = (gpu.d3d.device && gpu.d3d.device->GetDeviceRemovedReason() != S_OK);
                if (removed || ++consecutiveEncFailures >= 6) {
                    DESK2XR_LOG_WARN("[stream] %s:%s encode failure (removed=%d streak=%d) -> forcing recovery",
                                     type.c_str(), id.c_str(), removed ? 1 : 0, consecutiveEncFailures);
                    encoderReady = false;
                    gpu.d3d.device = nullptr;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(removed ? 50 : 2));
            }
        }

        sessionAlive.store(false);
        cap.stop();
        enc.shutdown();
        DESK2XR_LOG_INFO("[stream] END %s:%s (%s) frames=%llu",
                         type.c_str(), id.c_str(), clientIp.c_str(),
                         static_cast<unsigned long long>(framesSent));
    }

    void handle_audio_session(SOCKET s, const std::string& target, const std::string& clientIp);

    void handle_input_session(SOCKET s, const std::string& target, const std::string& clientIp,
                              const std::string& authToken = "", bool reqAesGcm = false, bool reqProtoV2 = false);

    void refresh_any_video_stream_focused_locked() {
        bool any = false;
        bool anyLocked = false;
        for (const auto& st : m_activeStreams) {
            if (st.isVideo && st.alive && st.alive->load() && st.isFocused && st.isFocused->load()) {
                any = true;
                if (st.isCursorLocked && st.isCursorLocked->load(std::memory_order_relaxed)) {
                    anyLocked = true;
                }
            }
        }
        m_anyVideoStreamFocused.store(any, std::memory_order_relaxed);
        m_anyFocusedVideoStreamCursorLocked.store(anyLocked, std::memory_order_relaxed);
        if (!any && m_btEvdevGrab.is_running()) {
            m_btEvdevGrab.request_stop_nonblocking();
        }
    }

    bool is_any_keyboard_focus_active() const {
        return is_any_video_stream_focused() || PcKeyboardBridgeSession::is_launcher_local_focus_active();
    }

    bool start_bt_evdev_grab(const std::string& clientIp, int adbPort) {
        std::lock_guard<std::mutex> lcLk(m_btGrabLifecycleMtx);
        if (!is_any_keyboard_focus_active()) {
            return false;
        }
        std::string adbPath = m_usbBridge.status().adb_path;
        return m_btEvdevGrab.start(
            clientIp,
            adbPath,
            adbPort,
            [this](uint16_t vk, bool isDown, bool isExt) {
                std::lock_guard<std::mutex> lk(m_btGrabMtx);
                inject_key_event(vk, isDown, isExt, m_btGrabHeldKeys);
            },
            [this]() {
                return is_any_keyboard_focus_active();
            },
            [this]() {
                std::lock_guard<std::mutex> lk(m_btGrabMtx);
                m_btGrabHeldKeys.release_all();
            }
        );
    }

    void stop_bt_evdev_grab() {
        std::lock_guard<std::mutex> lcLk(m_btGrabLifecycleMtx);
        m_btEvdevGrab.stop();
        std::lock_guard<std::mutex> lk(m_btGrabMtx);
        m_btGrabHeldKeys.release_all();
    }

    bool is_any_video_stream_focused() const {
        return m_anyVideoStreamFocused.load(std::memory_order_relaxed);
    }

    bool is_any_focused_video_stream_cursor_locked() const {
        return m_anyFocusedVideoStreamCursorLocked.load(std::memory_order_relaxed);
    }

    void clear_all_video_stream_focus() {
        bool anyCleared = false;
        {
            std::lock_guard<std::mutex> lock(m_sessionsMutex);
            for (auto& st : m_activeStreams) {
                if (st.isVideo) {
                    if (st.isFocused && st.isFocused->exchange(false)) {
                        anyCleared = true;
                    }
                    if (st.isCursorLocked && st.isCursorLocked->exchange(false)) {
                        anyCleared = true;
                    }
                    if (st.udpTarget) {
                        st.udpTarget->relMouse.release_all();
                    }
                }
            }
            m_anyVideoStreamFocused.store(false, std::memory_order_relaxed);
            m_anyFocusedVideoStreamCursorLocked.store(false, std::memory_order_relaxed);
        }
        if (m_btEvdevGrab.is_running()) {
            stop_bt_evdev_grab();
        }
        if (anyCleared) {
            PcKeyboardBridgeSession::notify_stream_focus_changed();
        }
    }

    void handle_kb_bridge_session(SOCKET s, const std::string& clientIp, int adbPort = 0,
                                  int mousePct = 100, int wheelPct = 100);

    void handle_xr_view_session(SOCKET s, const std::string& target, const std::string& headerBlock, const std::string& clientIp);

    void on_win_key_shell_trigger() {
        shell_taskbar_detail::clear_shell_flyout_dismiss_suppression();
        shell_taskbar_detail::invalidate_shell_uia_bounds_cache();
        shell_taskbar_detail::arm_shell_flyout_fast_poll_window(750);
        wake_all_shell_taskbar_streams();
    }

    void wake_all_shell_taskbar_streams() {
        std::vector<std::shared_ptr<UdpStreamTarget>> targets;
        {
            std::lock_guard<std::mutex> lock(m_sessionsMutex);
            for (const auto& st : m_activeStreams) {
                if (st.isVideo && st.udpTarget && st.alive &&
                    st.alive->load(std::memory_order_relaxed) &&
                    st.udpTarget->isShellTaskbarStream.load(std::memory_order_relaxed)) {
                    targets.push_back(st.udpTarget);
                }
            }
        }
        for (const auto& t : targets) {
            t->notify_capture_wake();
        }
    }

    DisplayStreamHealthSnapshot probe_display_stream_health() {
        DisplayStreamHealthSnapshot snap{};
        const int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()
        ).count();
        snap.raw_secure_desktop = SysBridgeClient::instance().is_raw_secure_desktop_active() ||
                                  is_input_desktop_or_lock_cover_active();
        snap.secure_control_operational = SysBridgeClient::instance().is_secure_desktop_control_allowed() &&
                                          SysBridgeClient::instance().is_available();

        std::lock_guard<std::mutex> lock(m_sessionsMutex);
        snap.ms_since_client_activity = m_displayMgr.ms_since_last_activity();
        for (const auto& st : m_activeStreams) {
            if (!st.isVideo || !st.alive || !st.alive->load(std::memory_order_relaxed) || !st.udpTarget) continue;
            snap.total_open_video_streams++;
            if (st.udpTarget->isWindowStream.load(std::memory_order_relaxed) ||
                st.udpTarget->isShellTaskbarStream.load(std::memory_order_relaxed)) {
                const int64_t lastSent = st.udpTarget->lastVideoFrameSentMs.load(std::memory_order_relaxed);
                const int64_t lastKa = st.udpTarget->lastIdleKeepaliveSentMs.load(std::memory_order_relaxed);
                const bool isV2 = st.udpTarget->useProtoV2.load(std::memory_order_relaxed);
                const int64_t lastAck = st.udpTarget->lastClientFrameAckMs.load(std::memory_order_relaxed);
                if (!is_stream_healthy_for_display_safety(
                        nowMs, lastSent, lastKa, isV2, lastAck, snap.ms_since_client_activity)) {
                    continue;
                }
                snap.healthy_app_or_shell_streams++;
                continue;
            }
            const int64_t lastSent = st.udpTarget->lastVideoFrameSentMs.load(std::memory_order_relaxed);
            const int64_t lastKa = st.udpTarget->lastIdleKeepaliveSentMs.load(std::memory_order_relaxed);
            const bool isV2 = st.udpTarget->useProtoV2.load(std::memory_order_relaxed);
            const int64_t lastAck = st.udpTarget->lastClientFrameAckMs.load(std::memory_order_relaxed);
            if (!is_stream_healthy_for_display_safety(
                    nowMs, lastSent, lastKa, isV2, lastAck, snap.ms_since_client_activity)) {
                continue;
            }
            snap.healthy_monitor_streams++;
            const int64_t lastSecSent = st.udpTarget->lastSecureFrameSentMs.load(std::memory_order_relaxed);
            if (lastSecSent > 0 && (nowMs - lastSecSent) <= 2500) {
                snap.healthy_secure_monitor_streams++;
            }
        }
        return snap;
    }

    void disconnect_xr_on_safety_fallback(const char* reason) {
        PcKeyboardBridgeSession::request_stop_from_host();
        {
            std::lock_guard<std::mutex> lock(m_sessionsMutex);
            for (auto& st : m_activeStreams) {
                if (st.isVideo && st.alive) {
                    st.alive->store(false);
                    shutdown(st.sock, SD_BOTH);
                }
            }
            refresh_any_video_stream_focused_locked();
        }
        PcKeyboardBridgeSession::notify_stream_focus_changed();
        DESK2XR_LOG_INFO("[server] Disconnected active video streams & released input hooks on safety fallback (%s)",
                         reason ? reason : "unknown");
    }

    void ensure_physical_display_before_uac_if_needed(const char* actionName, bool forceAlways) {
        const bool hiddenPhys = m_displayMgr.is_ar_only_mode() || ScreenToolsManager::instance().is_blackout_enabled();
        if (!hiddenPhys) return;
        const bool secReady = !forceAlways &&
                              SysBridgeClient::instance().is_secure_desktop_control_allowed() &&
                              SysBridgeClient::instance().is_available();
        if (!secReady) {
            DESK2XR_LOG_WARN("[setup] Pre-emptively restoring physical display before UAC action '%s' (secure_xr_ready=%d)",
                             actionName ? actionName : "", secReady ? 1 : 0);
            std::string err;
            m_displayMgr.disconnect_to_normal_physical(err);
            disconnect_xr_on_safety_fallback(actionName);
        }
    }

    struct UdpStreamTarget {
        uint64_t key = 0;
        uint64_t streamSessionId = 0;
        std::string authToken;
        std::atomic<bool> alive{ true };
        std::atomic<uint32_t> lastSeq{ 0 };
        std::array<std::atomic<uint32_t>, 4> lastGamepadUdpSeq{};
        std::atomic<int64_t> lastInputMs{ 0 };
        std::atomic<int32_t> lastUdpHoverPx{ INT32_MIN };
        std::atomic<int32_t> lastUdpHoverPy{ INT32_MIN };
        std::atomic<int64_t> lastUdpHoverMs{ 0 };
        std::atomic<bool> showingSecure{ false };
        std::atomic<bool> isWindowStream{ false };
        std::atomic<bool> isShellTaskbarStream{ false };
        std::atomic<bool> useProtoV2{ false };
        std::atomic<int64_t> lastVideoFrameSentMs{ 0 };
        std::atomic<int64_t> lastIdleKeepaliveSentMs{ 0 };
        std::atomic<int64_t> lastSecureFrameSentMs{ 0 };
        std::atomic<int64_t> lastClientFrameAckMs{ 0 };
        bool encEnabled = false;
        std::mutex udpCryptoMtx;
        InputAesGcmCipher udpCipher;
        V2SessionCiphers udpV2;
        RelativeMouseTracker relMouse;
        std::shared_ptr<StreamAbrController> abr;
        std::mutex rectMtx;
        RECT liveRect{};
        RECT shellTrayRect{};
        std::vector<RECT> shellFlyoutRects;
        RECT secureViewport{};
        RECT secureCapRect{};
        uint32_t secureStreamW = 0;
        uint32_t secureStreamH = 0;
        std::mutex wakeMtx;
        std::function<void()> wakeCaptureFn;
        std::mutex dispatchMtx;
        std::function<void(const KdiPacket&)> kdiDispatchFn;
        std::function<void(uint8_t, uint16_t, const std::vector<uint8_t>&)> v2DispatchFn;
        SOCKET auxInputSock = INVALID_SOCKET;

        void set_capture_wake_fn(std::function<void()> fn) {
            std::lock_guard<std::mutex> lk(wakeMtx);
            wakeCaptureFn = std::move(fn);
        }
        void clear_capture_wake_fn() {
            std::lock_guard<std::mutex> lk(wakeMtx);
            wakeCaptureFn = nullptr;
        }
        void notify_capture_wake() {
            std::function<void()> fn;
            {
                std::lock_guard<std::mutex> lk(wakeMtx);
                fn = wakeCaptureFn;
            }
            if (fn) fn();
        }
        void set_input_dispatchers(
            std::function<void(const KdiPacket&)> kdiFn,
            std::function<void(uint8_t, uint16_t, const std::vector<uint8_t>&)> v2Fn
        ) {
            std::lock_guard<std::mutex> lk(dispatchMtx);
            kdiDispatchFn = std::move(kdiFn);
            v2DispatchFn = std::move(v2Fn);
        }
        void dispatch_kdi(const KdiPacket& pkt) {
            std::lock_guard<std::mutex> lk(dispatchMtx);
            if (alive.load(std::memory_order_relaxed) && kdiDispatchFn) {
                kdiDispatchFn(pkt);
            }
        }
        void dispatch_v2(uint8_t chan, uint16_t msgType, const std::vector<uint8_t>& plain) {
            std::lock_guard<std::mutex> lk(dispatchMtx);
            if (alive.load(std::memory_order_relaxed) && v2DispatchFn) {
                v2DispatchFn(chan, msgType, plain);
            }
        }
        void attach_aux_input_socket(SOCKET s) {
            std::lock_guard<std::mutex> lk(dispatchMtx);
            if (auxInputSock != INVALID_SOCKET && auxInputSock != s) {
                shutdown(auxInputSock, SD_BOTH);
            }
            auxInputSock = s;
        }
        void detach_aux_input_socket(SOCKET s) {
            std::lock_guard<std::mutex> lk(dispatchMtx);
            if (auxInputSock == s) {
                auxInputSock = INVALID_SOCKET;
            }
        }
        void clear_input_dispatchers_and_close_aux() {
            std::lock_guard<std::mutex> lk(dispatchMtx);
            kdiDispatchFn = nullptr;
            v2DispatchFn = nullptr;
            if (auxInputSock != INVALID_SOCKET) {
                shutdown(auxInputSock, SD_BOTH);
                auxInputSock = INVALID_SOCKET;
            }
        }
    };

    HostConfig m_cfg;
    std::string m_oneTimeKey;
    std::string m_lastPairedDevice;
    int m_pairFailCount = 0;
    std::chrono::steady_clock::time_point m_pairLockoutUntil{};
    std::function<void(const std::string&)> m_onPairedCallback;
    std::mutex m_cfgMutex;
    struct ActiveStream {
        std::string key;
        std::atomic<bool>* alive;
        SOCKET sock;
        bool isVideo = false;
        std::atomic<bool>* isFocused = nullptr;
        std::atomic<bool>* isCursorLocked = nullptr;
        std::shared_ptr<UdpStreamTarget> udpTarget;
        HWND windowHwnd = nullptr;
        std::atomic<bool>* isDynamicContent = nullptr;
    };
    std::vector<HWND> collect_active_streamed_window_hwnds() {
        std::vector<HWND> hwnds;
        std::lock_guard<std::mutex> lock(m_sessionsMutex);
        for (const auto& a : m_activeStreams) {
            if (a.isVideo && a.alive && a.alive->load() && a.windowHwnd) {
                hwnds.push_back(a.windowHwnd);
            }
        }
        return hwnds;
    }
    std::atomic<int64_t> m_lastAntiOcclusionSyncMs{ 0 };
    void sync_app_window_anti_occlusion(bool forceImmediate = false, HWND focusHintHwnd = nullptr) {
        if (is_host_currently_locked()) return;
        const int64_t nowMs = anti_occlusion_detail::steady_now_ms();
        if (!forceImmediate) {
            const int64_t prevMs = m_lastAntiOcclusionSyncMs.load(std::memory_order_relaxed);
            if ((nowMs - prevMs) < 200) return;
        }
        m_lastAntiOcclusionSyncMs.store(nowMs, std::memory_order_relaxed);
        std::vector<HWND> windowHwnds;
        std::vector<StagingWindowInput> stagingInputs;
        std::unordered_set<HWND> dynamicHwnds;
        {
            std::lock_guard<std::mutex> lock(m_sessionsMutex);
            for (const auto& a : m_activeStreams) {
                if (a.isVideo && a.alive && a.alive->load() && a.windowHwnd) {
                    windowHwnds.push_back(a.windowHwnd);
                    const bool isFoc = focusHintHwnd
                        ? (a.windowHwnd == focusHintHwnd)
                        : (a.isFocused && a.isFocused->load(std::memory_order_relaxed));
                    const bool isDyn = a.isDynamicContent && a.isDynamicContent->load(std::memory_order_relaxed);
                    if (isDyn) dynamicHwnds.insert(a.windowHwnd);
                    StagingWindowInput si;
                    si.hwnd = a.windowHwnd;
                    si.isFocused = isFoc;
                    si.isDynamic = isDyn;
                    stagingInputs.push_back(si);
                }
            }
        }
        RECT stagingMonRc{};
        RECT stagingWorkRc{};
        const bool hasStagingMon = m_displayMgr.query_staging_monitor_rect(stagingMonRc, stagingWorkRc);
        WindowStagingManager::instance().reconcile(stagingInputs, hasStagingMon, stagingWorkRc);
        WindowAntiOcclusionManager::instance().reconcile(windowHwnds, false, &dynamicHwnds);
    }
    std::mutex m_sessionsMutex;
    std::mutex m_audioExecMutex;
    mutable std::mutex m_clientExitMutex;
    std::condition_variable m_clientExitCv;
    std::atomic<int> m_activeClientThreads{ 0 };
    std::unordered_set<SOCKET> m_liveClientSocks;
    std::vector<ActiveStream> m_activeStreams;
    std::atomic<bool> m_anyVideoStreamFocused{ false };
    std::atomic<bool> m_anyFocusedVideoStreamCursorLocked{ false };
    std::atomic<uint64_t> m_activePointerStreamId{ 0 };
    std::atomic<int64_t> m_activePointerStreamMs{ 0 };
    void note_pointer_stream_activity(uint64_t sid, int64_t nowMs) {
        if (sid == 0) return;
        m_activePointerStreamId.store(sid, std::memory_order_relaxed);
        m_activePointerStreamMs.store(nowMs, std::memory_order_relaxed);
    }
    uint16_t m_tcpPort;
    uint16_t m_udpPort;
    DisplayTopologyManager m_displayMgr;
    WindowWorkspaceManager m_workspaceMgr;
    MdnsAdvertiser m_mdns;
    UsbBridgeWatcher m_usbBridge;
    TsBridgeSupervisor m_tsBridge;
    VrHostController m_vrHost;
    WgcThumbnailManager m_thumbMgr;
    TouchInjector m_touchInjector;
    DeckModifierController m_deckCtrl;
    GamepadController m_gamepadCtrl;
    XrMediaHubController m_xrViewCtrl;
    std::atomic<uint64_t> m_lastGamepadStreamId{ 0 };
    std::atomic<uint64_t> m_lastControlStreamId{ 0 };
    std::atomic<uint64_t> m_auraVoiceTriggerSeq{ 0 };
    std::atomic<bool> m_auraWinHVoiceEnabled{ false };
    std::atomic<uint64_t> m_nextStreamSessionId{ 1 };
    SOCKET m_listenSock = INVALID_SOCKET;
    SOCKET m_udpSock = INVALID_SOCKET;
    std::thread m_udpThread;
    std::atomic<bool> m_stop{ false };

    HostSetupDiagnostics compute_setup_diagnostics_cached(const std::string& reqVddMin) {
        std::lock_guard<std::mutex> lk(m_diagCacheMutex);
        auto now = std::chrono::steady_clock::now();
        std::string reqEff = reqVddMin.empty() ? std::string(DESK2XR_RECOMMENDED_VDD_VERSION) : reqVddMin;
        if (m_diagCacheValid && m_diagCacheReqVdd == reqEff && (now - m_diagCacheAt) < std::chrono::seconds(6)) {
            return m_diagCache;
        }

        HostSetupDiagnostics diag;
        diag.required_vdd_version = reqEff;

        bool nativeArm64 = is_native_os_arm64();
        bool emulatedArm64 = is_current_process_emulated_on_arm64();
        diag.host_arch = nativeArm64 ? "arm64" : "x64";
        auto vddReg = query_installed_mttvdd_info();
        bool vddAvail = m_displayMgr.is_vdd_available();
        diag.vdd_version = vddReg.version;

        auto svc = query_system_service_health();
        auto usbSt = m_usbBridge.status();
        bool adbOk = usbSt.adb_found || !usbSt.adb_path.empty() || UsbBridgeWatcher::is_adb_available();

        if (emulatedArm64) {
            diag.setup_issue = "arm64_emulated";
        } else if (!vddAvail && !nativeArm64) {
            diag.setup_issue = "vdd_missing";
        } else if (vddAvail && vddReg.installed && !vddReg.version.empty() &&
                   !parse_semver_parts(vddReg.version).empty() &&
                   compare_semver_n(vddReg.version, reqEff, 3) < 0) {
            diag.setup_issue = "vdd_outdated";
        } else if (!svc.installed || !svc.running || !svc.binary_matches_current_exe) {
            diag.setup_issue = "sys_service_mismatch";
        } else if (!adbOk) {
            diag.setup_issue = "adb_missing";
        }

        m_diagCache = diag;
        m_diagCacheReqVdd = reqEff;
        m_diagCacheAt = now;
        m_diagCacheValid = true;
        return diag;
    }

    void invalidate_setup_diag_cache() {
        std::lock_guard<std::mutex> lk(m_diagCacheMutex);
        m_diagCacheValid = false;
    }

    bool is_client_wired_usb(const std::string& clientIp) const {
        if (clientIp == "127.0.0.1") {
            return m_usbBridge.status().usb_connected;
        }
        return is_wired_usb_client_ip(clientIp);
    }

    std::mutex m_diagCacheMutex;
    std::string m_dataDir;
    std::string m_recommendedCodec;
    HostSetupDiagnostics m_diagCache;
    std::string m_diagCacheReqVdd;
    std::chrono::steady_clock::time_point m_diagCacheAt{};
    bool m_diagCacheValid = false;
    std::atomic<bool> m_hostShutdownAnnounced{ false };
    std::atomic<bool> m_hostShutdownConfirmed{ false };
    std::mutex m_btGrabLifecycleMtx;
    std::mutex m_btGrabMtx;
    HeldKeysTracker m_btGrabHeldKeys;
    BtEvdevGrabSession m_btEvdevGrab;
};

} // namespace desk2xr

#include "server_api_routes_win.hpp"
#include "server_audio_input_win.hpp"
