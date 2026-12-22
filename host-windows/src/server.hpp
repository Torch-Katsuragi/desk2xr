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
#include "thumbnail.hpp"
#include "discovery.hpp"
#include "usb_bridge.hpp"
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

class Desk2XRHostServer {
public:
    Desk2XRHostServer(HostConfig cfg, std::string exeDir, uint16_t tcpPort = 49152, uint16_t udpPort = 49153)
        : m_cfg(std::move(cfg)),
          m_oneTimeKey(random_hex(6)),
          m_tcpPort(tcpPort),
          m_udpPort(udpPort),
          m_displayMgr(std::move(exeDir), [this]() -> size_t {
              std::lock_guard<std::mutex> l(m_sessionsMutex);
              return m_activeStreams.size();
          }) {
        m_recommendedCodec = detect_recommended_codec();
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

    std::string build_pairing_qr_uri() {
        std::string otk;
        {
            std::lock_guard<std::mutex> lock(m_cfgMutex);
            otk = m_oneTimeKey;
        }
        auto addrs = pick_pairing_qr_ips(get_local_ipv4_addresses());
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
        PcKeyboardBridgeSession::shutdown_global_win_h_watcher();
        m_xrViewCtrl.stop_all();
        m_xrViewCtrl.stop_media_http_server();
        m_gamepadCtrl.unplug_all();
        ClipboardWatcher::instance().stop();
        ScreenToolsManager::instance().stop();
        HostUpdater::instance().stop();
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
        m_displayMgr.stop();
    }

    bool run() {
        HostUpdater::instance().start_background_checker();
        ScreenToolsManager::instance().start();
        ClipboardWatcher::instance().start([](const ClipboardSnapshot&) {
            PcKeyboardBridgeSession::notify_local_clipboard_changed();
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
    void udp_discovery_loop() {
        ScopedThreadQoS udpQos(THREAD_PRIORITY_HIGHEST);
        m_udpSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (m_udpSock == INVALID_SOCKET) return;

        int yes = 1;
        setsockopt(m_udpSock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
        setsockopt(m_udpSock, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&yes), sizeof(yes));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = INADDR_ANY;
        addr.sin_port = htons(m_udpPort);

        if (bind(m_udpSock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
            DESK2XR_LOG_ERR("[udp] bind port %u failed (err=%d)", m_udpPort, WSAGetLastError());
            return;
        }

        DWORD rcvTimeoutMs = 3000;
        setsockopt(m_udpSock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&rcvTimeoutMs), sizeof(rcvTimeoutMs));

        std::vector<std::string> joinedIfIps;
        auto join_multicast_interfaces = [&]() {
            ip_mreq mreqAny{};
            inet_pton(AF_INET, "239.255.75.68", &mreqAny.imr_multiaddr);
            mreqAny.imr_interface.s_addr = INADDR_ANY;
            setsockopt(m_udpSock, IPPROTO_IP, IP_ADD_MEMBERSHIP, reinterpret_cast<const char*>(&mreqAny), sizeof(mreqAny));
            for (const auto& localIp : get_local_ipv4_addresses()) {
                if (std::find(joinedIfIps.begin(), joinedIfIps.end(), localIp) != joinedIfIps.end()) continue;
                ip_mreq mreqIf{};
                inet_pton(AF_INET, "239.255.75.68", &mreqIf.imr_multiaddr);
                if (inet_pton(AF_INET, localIp.c_str(), &mreqIf.imr_interface) == 1) {
                    setsockopt(m_udpSock, IPPROTO_IP, IP_ADD_MEMBERSHIP, reinterpret_cast<const char*>(&mreqIf), sizeof(mreqIf));
                    joinedIfIps.push_back(localIp);
                }
            }
        };
        join_multicast_interfaces();

        std::vector<std::string> cachedDiscAddrs;
        auto lastDiscAddrTp = std::chrono::steady_clock::now() - std::chrono::seconds(10);
        auto get_cached_disc_addrs = [&]() -> const std::vector<std::string>& {
            auto nowTp = std::chrono::steady_clock::now();
            if (cachedDiscAddrs.empty() || (nowTp - lastDiscAddrTp) >= std::chrono::milliseconds(3000)) {
                cachedDiscAddrs = get_local_ipv4_addresses();
                lastDiscAddrTp = nowTp;
            }
            return cachedDiscAddrs;
        };

        char buf[512];
        while (!m_stop.load()) {
            sockaddr_in from{};
            int fromLen = sizeof(from);
            int n = recvfrom(m_udpSock, buf, sizeof(buf) - 1, 0, reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (n <= 0) {
                if (m_stop.load()) break;
                if (WSAGetLastError() == WSAETIMEDOUT) {
                    join_multicast_interfaces();
                }
                continue;
            }
            if (n >= static_cast<int>(sizeof(Kue2Header) + 16u)) {
                Kue2Header u2h{};
                std::memcpy(&u2h, buf, sizeof(u2h));
                if (u2h.magic == KUE2_MAGIC && u2h.ver == D2X_PROTO_VER_2 &&
                    u2h.session_key != 0 && u2h.seq != 0 &&
                    u2h.payload_len <= D2X_V2_MAX_PAYLOAD &&
                    n == static_cast<int>(sizeof(Kue2Header) + u2h.payload_len + 16u)) {
                    std::shared_ptr<UdpStreamTarget> target;
                    {
                        std::lock_guard<std::mutex> lock(m_sessionsMutex);
                        for (const auto& st : m_activeStreams) {
                            if (st.isVideo && st.udpTarget && st.udpTarget->key == u2h.session_key &&
                                st.alive && st.alive->load(std::memory_order_relaxed)) {
                                target = st.udpTarget;
                                break;
                            }
                        }
                    }
                    if (target && target->alive.load(std::memory_order_relaxed) && target->encEnabled) {
                        if (auto* ch = target->udpV2.channel(u2h.chan)) {
                            const uint8_t* ct = reinterpret_cast<const uint8_t*>(buf) + sizeof(Kue2Header);
                            const uint8_t* tag = ct + u2h.payload_len;
                            std::vector<uint8_t> plain;
                            if (ch->decrypt_kue2(u2h, ct, tag, plain)) {
                                if (u2h.chan == D2X_CHAN_FEEDBACK &&
                                    u2h.type == D2X_TYPE_FEEDBACK_METRICS &&
                                    plain.size() == sizeof(D2xFeedbackPayload)) {
                                    D2xFeedbackPayload fb{};
                                    std::memcpy(&fb, plain.data(), sizeof(fb));
                                    if (fb.rx_frames_delta > 0) {
                                        int64_t ackNowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                            std::chrono::steady_clock::now().time_since_epoch()).count();
                                        target->lastClientFrameAckMs.store(ackNowMs, std::memory_order_relaxed);
                                    }
                                    if (target->abr) {
                                        target->abr->on_client_feedback(fb);
                                    }
                                } else if (u2h.chan == D2X_CHAN_DECK &&
                                           plain.size() == sizeof(D2xDeckPayload)) {
                                    D2xDeckPayload dk{};
                                    std::memcpy(&dk, plain.data(), sizeof(dk));
                                    auto nowTp = std::chrono::steady_clock::now();
                                    if (u2h.type == D2X_TYPE_DECK_ACTION) {
                                        m_deckCtrl.execute_action(dk.action_id, dk.latched_mods, dk.locked_mods, nowTp);
                                    } else {
                                        m_deckCtrl.apply_state(dk.latched_mods, dk.locked_mods, nowTp);
                                    }
                                } else if (u2h.chan == D2X_CHAN_GAMEPAD &&
                                           u2h.type == D2X_TYPE_GAMEPAD_STATE &&
                                           plain.size() == sizeof(D2xGamepadPayload)) {
                                    D2xGamepadPayload gp{};
                                    std::memcpy(&gp, plain.data(), sizeof(gp));
                                    uint8_t gpSlot = gp.slot & 3u;
                                    uint32_t prevGpSeq = target->lastGamepadUdpSeq[gpSlot].load(std::memory_order_relaxed);
                                    if (prevGpSeq != 0 && static_cast<int32_t>(u2h.seq - prevGpSeq) <= 0) {
                                        continue;
                                    }
                                    target->lastGamepadUdpSeq[gpSlot].store(u2h.seq, std::memory_order_relaxed);
                                    if (target->streamSessionId != 0) {
                                        m_lastGamepadStreamId.store(target->streamSessionId, std::memory_order_relaxed);
                                    }
                                    m_gamepadCtrl.apply_snapshot(gp, std::chrono::steady_clock::now());
                                }
                            }
                        }
                    }
                    continue;
                }
            }
            if (n == static_cast<int>(sizeof(KuePacket)) || n == static_cast<int>(sizeof(KuiPacket))) {
                KdiPacket kdi{};
                uint64_t sessKey = 0;
                uint32_t pktSeq = 0;
                bool isEncrypted = (n == static_cast<int>(sizeof(KuePacket)));
                KuePacket kue{};
                if (isEncrypted) {
                    std::memcpy(&kue, buf, sizeof(kue));
                    if (kue.magic != KUE1_MAGIC || kue.session_key == 0 || kue.seq == 0) {
                        continue;
                    }
                    sessKey = kue.session_key;
                    pktSeq = kue.seq;
                } else {
                    KuiPacket kui{};
                    std::memcpy(&kui, buf, sizeof(kui));
                    if (kui.magic != KUI1_MAGIC || kui.session_key == 0 || kui.kdi.magic != KDI1_MAGIC ||
                        (kui.kdi.cmd != 0 && kui.kdi.cmd != KDI_CMD_MOUSE_MOVE && kui.kdi.cmd != KDI_CMD_MOUSE_REL)) {
                        continue;
                    }
                    sessKey = kui.session_key;
                    pktSeq = kui.seq;
                    kdi = kui.kdi;
                }

                std::shared_ptr<UdpStreamTarget> target;
                {
                    std::lock_guard<std::mutex> lock(m_sessionsMutex);
                    for (const auto& st : m_activeStreams) {
                        if (st.isVideo && st.udpTarget && st.udpTarget->key == sessKey &&
                            st.alive && st.alive->load(std::memory_order_relaxed)) {
                            target = st.udpTarget;
                            break;
                        }
                    }
                }
                if (target && target->alive.load(std::memory_order_relaxed)) {
                    if (target->encEnabled) {
                        if (!isEncrypted) {
                            // Anti-downgrade: drop plaintext KUI1 once AES-256-GCM was negotiated
                            continue;
                        }
                        uint8_t plain12[12]{};
                        {
                            std::lock_guard<std::mutex> clk(target->udpCryptoMtx);
                            if (!target->udpCipher.decrypt_kue(kue, plain12)) {
                                continue;
                            }
                        }
                        kdi.magic = KDI1_MAGIC;
                        std::memcpy(&kdi.cmd, plain12, 12);
                        if (kdi.cmd != 0 && kdi.cmd != KDI_CMD_MOUSE_MOVE && kdi.cmd != KDI_CMD_MOUSE_REL) {
                            continue;
                        }
                    } else if (isEncrypted) {
                        continue;
                    }

                    if (kdi.cmd == 0) {
                        static const char kAck[] = "KUI1OK";
                        sendto(m_udpSock, kAck, 6, 0, reinterpret_cast<sockaddr*>(&from), fromLen);
                    } else if (kdi.cmd == KDI_CMD_MOUSE_REL) {
                        uint32_t prev = target->lastSeq.load(std::memory_order_relaxed);
                        if (isEncrypted || prev == 0 || static_cast<int32_t>(pktSeq - prev) > 0) {
                            target->lastSeq.store(pktSeq, std::memory_order_relaxed);
                            bool secNow = target->showingSecure.load(std::memory_order_relaxed);
                            if (secNow && !SysBridgeClient::instance().is_secure_desktop_control_allowed()) {
                                continue;
                            }
                            int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now().time_since_epoch()
                            ).count();
                            target->lastInputMs.store(nowMs, std::memory_order_relaxed);
                            TouchCursorVisibility::instance().on_explicit_mouse_input();
                            // Strip button-state bits on unreliable UDP so reordered UDP motion
                            // packets can never overwrite ordered TCP button press/release state.
                            int16_t motionOnlyParam = static_cast<int16_t>(
                                static_cast<uint16_t>(kdi.button_or_delta) &
                                ~static_cast<uint16_t>(KDI_REL_MOUSE_HAS_BTN_MASK | KDI_REL_MOUSE_BTN_MASK)
                            );
                            target->relMouse.inject(motionOnlyParam, kdi.norm_x, kdi.norm_y);
                        }
                    } else {
                        uint32_t prev = target->lastSeq.load(std::memory_order_relaxed);
                        if (isEncrypted || prev == 0 || static_cast<int32_t>(pktSeq - prev) > 0) {
                            target->lastSeq.store(pktSeq, std::memory_order_relaxed);
                            bool secNow = target->showingSecure.load(std::memory_order_relaxed);
                            if (secNow && !SysBridgeClient::instance().is_secure_desktop_control_allowed()) {
                                continue;
                            }
                            RECT liveRect{};
                            float inNx = kdi.norm_x;
                            float inNy = kdi.norm_y;
                            {
                                std::lock_guard<std::mutex> rlk(target->rectMtx);
                                liveRect = target->liveRect;
                                if (secNow && target->secureCapRect.right > target->secureCapRect.left &&
                                    target->secureStreamW > 0 && target->secureStreamH > 0) {
                                    map_norm_through_letterbox_to_rect(
                                        kdi.norm_x, kdi.norm_y,
                                        static_cast<int>(target->secureStreamW),
                                        static_cast<int>(target->secureStreamH),
                                        target->secureViewport, target->secureCapRect, inNx, inNy
                                    );
                                    liveRect = target->secureCapRect;
                                }
                            }
                            int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now().time_since_epoch()
                            ).count();
                            target->lastInputMs.store(nowMs, std::memory_order_relaxed);
                            bool allowOut = !secNow && !target->isWindowStream.load(std::memory_order_relaxed);
                            TouchCursorVisibility::instance().on_explicit_mouse_input();
                            inject_mouse_for_rect(KDI_CMD_MOUSE_MOVE, 0, inNx, inNy, liveRect, allowOut);
                            target->notify_capture_wake();
                        }
                    }
                }
                continue;
            }
            buf[n] = '\0';
            if (std::string(buf).find("DESK2XR_DISCOVER") != std::string::npos) {
                const auto& addrs = get_cached_disc_addrs();
                std::ostringstream oss;
                oss << "{\"id\":\"" << json_escape(m_cfg.host_id) << "\","
                    << "\"name\":\"" << json_escape(m_cfg.server_name) << "\","
                    << "\"port\":" << m_tcpPort << ","
                    << "\"version\":\"" << DESK2XR_HOST_VERSION << "\","
                    << "\"addresses\":" << ipv4_list_to_json(addrs) << "}";
                std::string reply = oss.str();
                sendto(m_udpSock, reply.data(), static_cast<int>(reply.size()), 0, reinterpret_cast<sockaddr*>(&from), fromLen);
                char fromIpBuf[INET_ADDRSTRLEN]{};
                inet_ntop(AF_INET, &from.sin_addr, fromIpBuf, sizeof(fromIpBuf));
                if (HostLogger::instance().should_log_throttled(std::string("udp_disc:") + fromIpBuf, 5000)) {
                    DESK2XR_LOG_INFO("[udp] DESK2XR_DISCOVER answered to %s", fromIpBuf);
                }
            }
        }
    }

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
    ) {
        if (method == "GET" && path == "/api/ping") {
            auto upd = HostUpdater::instance().snapshot();
            auto clip = ClipboardWatcher::instance().snapshot();
            std::ostringstream oss;
            oss << "{\"ok\":true,\"ar_only_mode\":"
                << (m_displayMgr.is_ar_only_mode() ? "true," : "false,")
                << "\"physical_blackout\":"
                << (ScreenToolsManager::instance().is_blackout_enabled() ? "true," : "false,")
                << upd.to_json_fields()
                << ",\"clip_seq\":" << clip.seq
                << ",\"clip_kind\":\"" << json_escape(clip.kind) << "\""
                << ",\"clip_hash\":\"" << json_escape(clip.hash) << "\""
                << ",\"clip_files_bytes\":" << clip.files_total_bytes
                << ",\"clip_files_count\":" << clip.files_count << "}";
            send_http_json(s, 200, "OK", oss.str());
            return true;
        }

        if (method == "POST" && path == "/api/host/update/check") {
            auto upd = HostUpdater::instance().check_now_blocking(4500);
            send_http_json(s, 200, "OK", std::string("{\"ok\":true,") + upd.to_json_fields() + "}");
            return true;
        }

        if (method == "POST" && path == "/api/host/update/apply") {
            ensure_physical_display_before_uac_if_needed("host_update_apply", false);
            bool started = HostUpdater::instance().start_apply_update_async();
            auto upd = HostUpdater::instance().snapshot();
            send_http_json(
                s,
                started ? 200 : 400,
                started ? "OK" : "Bad Request",
                std::string("{\"ok\":") + (started ? "true," : "false,") + upd.to_json_fields() + "}"
            );
            return true;
        }

        if (method == "POST" && path == "/api/host/setup/action") {
            std::string action = extract_json_string(body, "action");
            if (action == "reinstall_setup") {
                ensure_physical_display_before_uac_if_needed("reinstall_setup", false);
                bool started = HostUpdater::instance().start_force_reinstall_latest_async();
                auto upd = HostUpdater::instance().snapshot();
                send_http_json(
                    s,
                    started ? 200 : 400,
                    started ? "OK" : "Bad Request",
                    std::string("{\"ok\":") + (started ? "true,\"action\":\"reinstall_setup\"," : "false,\"action\":\"reinstall_setup\",")
                        + upd.to_json_fields() + "}"
                );
                return true;
            }
            if (action == "install_vdd") {
                if (is_native_os_arm64() && !m_displayMgr.is_vdd_available()) {
                    send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"arm64_vdd_whql_unsupported\"}");
                    return true;
                }
                wchar_t curExe[MAX_PATH]{};
                DWORD n = GetModuleFileNameW(nullptr, curExe, MAX_PATH);
                std::wstring curW = (n > 0 && n < MAX_PATH) ? std::wstring(curExe, n) : std::wstring();
                size_t sl = curW.find_last_of(L"\\/");
                std::wstring dirW = (sl != std::wstring::npos) ? curW.substr(0, sl) : L".";
                std::wstring ps1 = dirW + L"\\Update-VirtualDisplayDriver.ps1";
                if (GetFileAttributesW(ps1.c_str()) == INVALID_FILE_ATTRIBUTES) {
                    std::wstring ps2 = dirW + L"\\..\\..\\scripts\\Update-VirtualDisplayDriver.ps1";
                    if (GetFileAttributesW(ps2.c_str()) != INVALID_FILE_ATTRIBUTES) {
                        ps1 = ps2;
                    } else {
                        ps1.clear();
                    }
                }
                const char* mode = "release_page";
                if (!ps1.empty()) {
                    ensure_physical_display_before_uac_if_needed("install_vdd", false);
                    std::wstring args = L"-NoProfile -ExecutionPolicy Bypass -File \"" + ps1 + L"\"";
                    ShellExecuteW(nullptr, L"open", L"powershell.exe", args.c_str(), dirW.c_str(), SW_SHOWNORMAL);
                    mode = "script";
                } else {
                    ShellExecuteW(
                        nullptr,
                        L"open",
                        L"https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/latest",
                        nullptr,
                        nullptr,
                        SW_SHOWNORMAL
                    );
                }
                invalidate_setup_diag_cache();
                DESK2XR_LOG_INFO("[setup] Triggered install_vdd from remote action (%s)", mode);
                send_http_json(s, 200, "OK", std::string("{\"ok\":true,\"action\":\"install_vdd\",\"launched\":\"") + mode + "\"}");
                return true;
            }
            if (action == "install_vigem") {
                wchar_t curExe[MAX_PATH]{};
                DWORD n = GetModuleFileNameW(nullptr, curExe, MAX_PATH);
                std::wstring curW = (n > 0 && n < MAX_PATH) ? std::wstring(curExe, n) : std::wstring();
                size_t sl = curW.find_last_of(L"\\/");
                std::wstring dirW = (sl != std::wstring::npos) ? curW.substr(0, sl) : L".";
                std::wstring ps1 = dirW + L"\\Install-ViGEmBusDriver.ps1";
                if (GetFileAttributesW(ps1.c_str()) == INVALID_FILE_ATTRIBUTES) {
                    std::wstring ps2 = dirW + L"\\..\\..\\scripts\\Install-ViGEmBusDriver.ps1";
                    if (GetFileAttributesW(ps2.c_str()) != INVALID_FILE_ATTRIBUTES) {
                        ps1 = ps2;
                    } else {
                        ps1.clear();
                    }
                }
                const char* mode = "release_page";
                if (!ps1.empty()) {
                    ensure_physical_display_before_uac_if_needed("install_vigem", false);
                    std::wstring args = L"-NoProfile -ExecutionPolicy Bypass -File \"" + ps1 + L"\"";
                    ShellExecuteW(nullptr, L"open", L"powershell.exe", args.c_str(), dirW.c_str(), SW_SHOWNORMAL);
                    mode = "script";
                } else {
                    ShellExecuteW(
                        nullptr,
                        L"open",
                        L"https://github.com/nefarius/ViGEmBus/releases/tag/v1.22.0",
                        nullptr,
                        nullptr,
                        SW_SHOWNORMAL
                    );
                }
                m_gamepadCtrl.reset_missing_state();
                invalidate_setup_diag_cache();
                DESK2XR_LOG_INFO("[setup] Triggered install_vigem from remote action (%s)", mode);
                send_http_json(s, 200, "OK", std::string("{\"ok\":true,\"action\":\"install_vigem\",\"launched\":\"") + mode + "\"}");
                return true;
            }
            if (action == "repair_service") {
                wchar_t curExe[MAX_PATH]{};
                DWORD n = GetModuleFileNameW(nullptr, curExe, MAX_PATH);
                std::wstring curW = (n > 0 && n < MAX_PATH) ? std::wstring(curExe, n) : std::wstring();
                if (curW.empty()) {
                    send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"exe_path_unavailable\"}");
                    return true;
                }
                // Service repair is invoked specifically when SysBridge is broken/mismatched, meaning UAC cannot
                // be streamed or clicked in XR. Always restore physical monitor visibility BEFORE popping UAC.
                ensure_physical_display_before_uac_if_needed("repair_service", true);
                size_t sl = curW.find_last_of(L"\\/");
                std::wstring dirW = (sl != std::wstring::npos) ? curW.substr(0, sl) : L".";
                SHELLEXECUTEINFOW sei{};
                sei.cbSize = sizeof(sei);
                sei.lpVerb = L"runas";
                sei.lpFile = curW.c_str();
                sei.lpParameters = L"--install-service";
                sei.lpDirectory = dirW.c_str();
                sei.nShow = SW_SHOWNORMAL;
                if (!ShellExecuteExW(&sei)) {
                    DWORD err = GetLastError();
                    if (err == ERROR_CANCELLED) {
                        send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"uac_cancelled\"}");
                    } else {
                        send_http_json(
                            s,
                            500,
                            "Internal Server Error",
                            "{\"ok\":false,\"error\":\"repair_launch_failed_" + std::to_string(err) + "\"}"
                        );
                    }
                    return true;
                }
                invalidate_setup_diag_cache();
                DESK2XR_LOG_INFO("[setup] Triggered repair_service (--install-service)");
                send_http_json(s, 200, "OK", "{\"ok\":true,\"action\":\"repair_service\"}");
                return true;
            }
            if (action == "open_release_page") {
                std::wstring urlW = utf8_to_wide(DESK2XR_RELEASES_HTML_URL);
                ShellExecuteW(nullptr, L"open", urlW.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                DESK2XR_LOG_INFO("[setup] Opened release page on host browser");
                send_http_json(s, 200, "OK", "{\"ok\":true,\"action\":\"open_release_page\"}");
                return true;
            }
            send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"unknown_action\"}");
            return true;
        }

        if (method == "GET" && path == "/api/host/logs") {
            int maxLines = std::atoi(get_query_param(target, "lines").c_str());
            if (maxLines <= 0) maxLines = 200;
            maxLines = std::clamp(maxLines, 10, 1000);

            HostLogger::instance().flush(40);
            std::string pdDir = get_programdata_desk2xr_dir();
            std::wstring pdDirW = utf8_to_wide(pdDir);
            std::string hostTail = read_log_file_tail_utf8(HostLogger::instance().log_path_w(), static_cast<size_t>(maxLines));
            std::string sysTail = pdDirW.empty() ? std::string()
                : read_log_file_tail_utf8(pdDirW + L"\\logs\\desk2xr-sysbridge.log", static_cast<size_t>(maxLines));
            std::string svcTail = pdDirW.empty() ? std::string()
                : read_log_file_tail_utf8(pdDirW + L"\\logs\\desk2xr-service.log", static_cast<size_t>(maxLines));

            std::ostringstream oss;
            oss << "=== desk2xr-host.log ===\n" << (hostTail.empty() ? "(empty)\n" : hostTail)
                << "\n=== desk2xr-sysbridge.log ===\n" << (sysTail.empty() ? "(empty)\n" : sysTail)
                << "\n=== desk2xr-service.log ===\n" << (svcTail.empty() ? "(empty)\n" : svcTail);
            std::string combined = oss.str();

            std::vector<std::string> secrets;
            {
                std::lock_guard<std::mutex> lock(m_cfgMutex);
                if (m_cfg.pairing_pin.size() >= 4) secrets.push_back(m_cfg.pairing_pin);
                if (m_oneTimeKey.size() >= 4) secrets.push_back(m_oneTimeKey);
                for (const auto& tok : m_cfg.paired_tokens) {
                    if (tok.size() >= 4) secrets.push_back(tok);
                }
            }
            for (const auto& sec : secrets) {
                size_t p = 0;
                while ((p = combined.find(sec, p)) != std::string::npos) {
                    combined.replace(p, sec.size(), "[REDACTED]");
                    p += 10;
                }
            }
            send_http_binary(s, "text/plain; charset=utf-8", combined.data(), combined.size());
            return true;
        }

        if (method == "GET" && path == "/api/sources") {
            auto mons = enumerate_monitors_cached(m_displayMgr.topology_epoch(), 300);
            auto wins = enumerate_windows();
            send_http_json(s, 200, "OK", sources_to_json(mons, wins));
            return true;
        }

        if (method == "GET" && path == "/api/thumbnail") {
            std::string id = get_query_param(target, "id");
            int reqW = std::atoi(get_query_param(target, "w").c_str());
            if (reqW <= 0) reqW = 256;
            auto mons = enumerate_monitors_cached(m_displayMgr.topology_epoch(), 1000);
            const MonitorSource* found = nullptr;
            for (const auto& m : mons) {
                if (m.id == id || m.device_name == id) {
                    found = &m;
                    break;
                }
            }
            if (!found) {
                send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"monitor_not_found\"}");
                return true;
            }
            std::vector<uint8_t> jpeg;
            if (!m_thumbMgr.get_thumbnail_jpeg(*found, 60, jpeg)) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"thumbnail_capture_failed\"}");
                return true;
            }
            send_http_binary(s, "image/jpeg", jpeg.data(), jpeg.size());
            return true;
        }

        if (method == "POST" && path == "/api/adb/pair") {
            int pairPort = extract_json_int(body, "pair_port", 0);
            int connectPort = extract_json_int(body, "connect_port", 0);
            std::string code = extract_json_string(body, "code");
            bool connected = false;
            std::string detail;
            bool ok = UhidAdbBridge::pair_wireless_adb(
                m_usbBridge.status().adb_path,
                clientIp,
                pairPort,
                code,
                connectPort,
                connected,
                detail
            );
            if (ok) {
                m_usbBridge.trigger_now();
                DESK2XR_LOG_INFO("[adb] Paired wireless debugging with %s:%d (connected=%d)",
                                 clientIp.c_str(), pairPort, connected ? 1 : 0);
                std::ostringstream oss;
                oss << "{\"ok\":true,\"connected\":" << (connected ? "true" : "false")
                    << ",\"detail\":\"" << json_escape(detail) << "\"}";
                send_http_json(s, 200, "OK", oss.str());
            } else {
                DESK2XR_LOG_WARN("[adb] Wireless debugging pair failed for %s:%d -> %s",
                                 clientIp.c_str(), pairPort, detail.c_str());
                std::ostringstream oss;
                oss << "{\"ok\":false,\"error\":\"pair_failed\",\"detail\":\"" << json_escape(detail) << "\"}";
                send_http_json(s, 400, "Bad Request", oss.str());
            }
            return true;
        }

        return false;
    }

    bool handle_display_route(
        SOCKET s,
        const std::string& method,
        const std::string& path,
        const std::string& body
    ) {
        if (method == "GET" && path == "/api/display/state") {
            send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            return true;
        }

        if (method == "POST" && path == "/api/display/mode") {
            bool arOnly = extract_json_bool(body, "ar_only", false);
            int virtCount = extract_json_int(body, "virtual_count", 1);
            int reqW = extract_json_int(body, "width", 0);
            int reqH = extract_json_int(body, "height", 0);
            int reqHz = extract_json_int(body, "hz", 0);
            int reqDpi = extract_json_int(body, "dpi", 0);
            std::string err;
            if (!m_displayMgr.set_ar_only_mode(arOnly, virtCount, err, reqW, reqH, reqHz, reqDpi)) {
                DESK2XR_LOG_WARN("[display] mode ar_only=%d virt=%d failed: %s", arOnly ? 1 : 0, virtCount, err.c_str());
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                DESK2XR_LOG_INFO("[display] mode ar_only=%d virt=%d OK", arOnly ? 1 : 0, virtCount);
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return true;
        }

        if (method == "POST" && path == "/api/display/virtual_count") {
            int count = extract_json_int(body, "count", 1);
            int reqW = extract_json_int(body, "width", 0);
            int reqH = extract_json_int(body, "height", 0);
            int reqHz = extract_json_int(body, "hz", 0);
            int reqDpi = extract_json_int(body, "dpi", 0);
            std::string err;
            if (!m_displayMgr.set_virtual_count(count, err, reqW, reqH, reqHz, reqDpi)) {
                DESK2XR_LOG_WARN("[display] virtual_count=%d failed: %s", count, err.c_str());
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                DESK2XR_LOG_INFO("[display] virtual_count=%d OK", count);
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return true;
        }

        if (method == "POST" && path == "/api/display/add_virtual") {
            int reqW = extract_json_int(body, "width", 0);
            int reqH = extract_json_int(body, "height", 0);
            int reqHz = extract_json_int(body, "hz", 0);
            int reqDpi = extract_json_int(body, "dpi", 0);
            std::string addedId;
            std::string err;
            if (!m_displayMgr.add_virtual_monitor(addedId, err, reqW, reqH, reqHz, reqDpi)) {
                int code = (err == "max_virtual_monitors_reached" || err == "vdd_targets_unavailable") ? 400 : 500;
                const char* statusText = (code == 400) ? "Bad Request" : "Internal Server Error";
                send_http_json(s, code, statusText, "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                m_thumbMgr.invalidate(addedId);
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return true;
        }

        if (method == "POST" && path == "/api/display/remove_virtual") {
            std::string id = extract_json_string(body, "id");
            std::string err;
            if (id.empty()) {
                send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"missing_id\"}");
            } else if (!m_displayMgr.remove_virtual_monitor(id, err)) {
                int code = 500;
                const char* statusText = "Internal Server Error";
                if (err == "monitor_not_found") {
                    code = 404;
                    statusText = "Not Found";
                } else if (err == "not_virtual_monitor" || err == "cannot_remove_last_in_ar_only" || err == "cannot_remove_last_headless_display") {
                    code = 400;
                    statusText = "Bad Request";
                }
                send_http_json(s, code, statusText, "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                m_thumbMgr.invalidate(id);
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return true;
        }

        if (method == "POST" && path == "/api/display/resolution") {
            std::string id = extract_json_string(body, "id");
            int w = extract_json_int(body, "width", 1920);
            int h = extract_json_int(body, "height", 1080);
            int hz = extract_json_int(body, "hz", 60);
            int dpi = extract_json_int(body, "dpi", 0);
            std::string err;
            if (!m_displayMgr.set_monitor_resolution(id, w, h, hz, err, dpi)) {
                DESK2XR_LOG_WARN("[display] resolution %s %dx%d@%d failed: %s", id.c_str(), w, h, hz, err.c_str());
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                DESK2XR_LOG_INFO("[display] resolution %s %dx%d@%d dpi=%d OK", id.c_str(), w, h, hz, dpi);
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return true;
        }

        if (method == "POST" && path == "/api/display/adapt_aspect") {
            std::string id = extract_json_string(body, "id");
            int ratioMilli = extract_json_int(body, "ratio_milli", 1778);
            int areaKpix = extract_json_int(body, "area_kpix", 2074);
            int appW = 0, appH = 0, appHz = 60;
            bool changed = false;
            std::string err;
            if (!m_displayMgr.adapt_monitor_aspect(
                    id, static_cast<double>(ratioMilli) / 1000.0,
                    static_cast<int64_t>(areaKpix) * 1000LL,
                    appW, appH, appHz, changed, err)) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                std::ostringstream os;
                os << "{\"ok\":true"
                   << ",\"applied_width\":" << appW
                   << ",\"applied_height\":" << appH
                   << ",\"applied_hz\":" << appHz
                   << ",\"changed\":" << (changed ? "true" : "false")
                   << ",\"state\":" << m_displayMgr.get_state_json()
                   << "}";
                send_http_json(s, 200, "OK", os.str());
            }
            return true;
        }

        if (method == "POST" && path == "/api/display/dpi") {
            std::string id = extract_json_string(body, "id");
            int dpi = extract_json_int(body, "dpi", 100);
            std::string err;
            if (!m_displayMgr.set_monitor_dpi(id, dpi, err)) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return true;
        }

        if (method == "POST" && path == "/api/display/layout") {
            std::vector<MonitorLayoutEntry> entries;
            size_t arrPos = body.find("\"monitors\"");
            if (arrPos != std::string::npos) {
                size_t lb = body.find('[', arrPos);
                size_t rb = (lb != std::string::npos) ? body.find(']', lb) : std::string::npos;
                if (lb != std::string::npos && rb != std::string::npos && rb > lb) {
                    size_t p = lb + 1;
                    while (p < rb) {
                        size_t ob = body.find('{', p);
                        if (ob == std::string::npos || ob >= rb) break;
                        size_t cb = body.find('}', ob);
                        if (cb == std::string::npos || cb > rb) break;
                        std::string obj = body.substr(ob, cb - ob + 1);
                        MonitorLayoutEntry e;
                        e.id = extract_json_string(obj, "id");
                        e.x = extract_json_int(obj, "x", 0);
                        e.y = extract_json_int(obj, "y", 0);
                        if (!e.id.empty()) {
                            entries.push_back(std::move(e));
                        }
                        p = cb + 1;
                    }
                }
            }
            if (entries.empty()) {
                send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"empty_layout\"}");
                return true;
            }
            std::string err;
            if (!m_displayMgr.set_monitor_layout(entries, err)) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return true;
        }

        if (method == "POST" && path == "/api/display/blackout") {
            bool enabled = extract_json_bool(body, "enabled", true);
            std::string err;
            if (!ScreenToolsManager::instance().set_blackout(enabled, err)) {
                int code = (err == "os_build_below_19041" || err == "no_physical_monitors") ? 400 : 500;
                const char* statusText = (code == 400) ? "Bad Request" : "Internal Server Error";
                send_http_json(s, code, statusText, "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            } else {
                send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            }
            return true;
        }

        if (method == "POST" && path == "/api/display/fit_window") {
            std::string id = extract_json_string(body, "id");
            auto fit = m_displayMgr.fit_overflowing_windows(id);
            if (!fit.ok) {
                int status = (fit.error == "monitor_not_found") ? 404 : 500;
                const char* statusText = (status == 404) ? "Not Found" : "Internal Server Error";
                send_http_json(s, status, statusText, "{\"ok\":false,\"error\":\"" + json_escape(fit.error) + "\"}");
            } else {
                std::ostringstream oss;
                oss << "{\"ok\":true,\"fitted_count\":" << fit.fitted_count << ",\"titles\":[";
                for (size_t i = 0; i < fit.titles.size(); ++i) {
                    if (i > 0) oss << ",";
                    oss << "\"" << json_escape(fit.titles[i]) << "\"";
                }
                oss << "]}";
                send_http_json(s, 200, "OK", oss.str());
            }
            return true;
        }

        if (method == "POST" && path == "/api/session/disconnect") {
            clear_all_video_stream_focus();
            m_gamepadCtrl.unplug_all();
            m_auraWinHVoiceEnabled.store(false, std::memory_order_relaxed);
            PcKeyboardBridgeSession::set_global_win_h_intercept(false);
            PcKeyboardBridgeSession::request_stop_from_host();
            std::string err;
            m_displayMgr.disconnect_to_normal_physical(err);
            send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
            return true;
        }

        return false;
    }

    bool handle_clipboard_route(
        SOCKET s,
        const std::string& method,
        const std::string& path,
        const std::string& target,
        const std::string& headerBlock,
        const std::string& body
    ) {
        if (method == "GET" && path == "/api/clipboard/files") {
            bool noFiles = false;
            if (!stream_clipboard_files_d2xf(s, noFiles)) {
                if (noFiles) {
                    static const char kNoContent[] = "HTTP/1.1 204 No Content\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n";
                    send_all(s, kNoContent, sizeof(kNoContent) - 1);
                } else {
                    send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"clipboard_files_failed\"}");
                }
            }
            return true;
        }

        if (method == "GET" && path == "/api/clipboard") {
            if (get_query_param(target, "accept") == "any") {
                std::string mime;
                std::vector<uint8_t> bytes;
                std::string hash;
                bool isFiles = false;
                if (!ClipboardWatcher::instance().fetch_current_payload(mime, bytes, hash, &isFiles)) {
                    if (isFiles) {
                        static const char kNoContent[] = "HTTP/1.1 204 No Content\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n";
                        send_all(s, kNoContent, sizeof(kNoContent) - 1);
                    } else {
                        send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"clipboard_open_failed\"}");
                    }
                } else {
                    std::string extraHdr = hash.empty() ? "" : ("X-Desk2XR-Clip-Hash: " + hash + "\r\n");
                    send_http_binary(s, mime.empty() ? "text/plain; charset=utf-8" : mime.c_str(),
                                     bytes.data(), bytes.size(), extraHdr);
                }
                return true;
            }
            std::string txt;
            if (!get_clipboard_utf8(txt)) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"clipboard_open_failed\"}");
            } else {
                send_http_binary(s, "text/plain; charset=utf-8", txt.data(), txt.size());
            }
            return true;
        }

        if (method == "POST" && path == "/api/clipboard") {
            bool doPaste = (get_query_param(target, "paste") == "1");
            bool preserve = (get_query_param(target, "preserve") == "1");
            std::string ctLower = ascii_lower_copy(extract_header_value(headerBlock, "content-type"));
            bool ok = false;
            if (ctLower.find("image/png") != std::string::npos) {
                ok = set_clipboard_png(body.data(), body.size(), doPaste);
            } else {
                ok = set_clipboard_utf8(body, doPaste, preserve);
            }
            if (!ok) {
                send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"clipboard_set_failed\"}");
            } else {
                send_http_json(s, 200, "OK", "{\"ok\":true}");
            }
            return true;
        }

        return false;
    }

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
            auto addrs = get_local_ipv4_addresses();
            bool usbWired = is_client_wired_usb(clientIp);
            auto upd = HostUpdater::instance().snapshot();
            std::ostringstream oss;
            oss << "{\"id\":\"" << json_escape(m_cfg.host_id) << "\","
                << "\"name\":\"" << json_escape(m_cfg.server_name) << "\","
                << upd.to_json_fields() << ","
                << "\"port\":" << m_tcpPort << ","
                << "\"recommended_codec\":\"" << json_escape(m_recommendedCodec) << "\","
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

                auto addrs = get_local_ipv4_addresses();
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

    void handle_stream_session(SOCKET s, const std::string& target, const std::string& clientIp,
                               const std::string& authToken = "", bool reqAesGcm = false, bool reqProtoV2 = false) {
        std::string type = get_query_param(target, "type");
        std::string id = get_query_param(target, "id");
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

        bool isWindow = (type == "window");
        HMONITOR targetHmon = nullptr;
        HWND targetHwnd = nullptr;
        RECT targetRect{};
        std::string targetDeviceName;
        std::string targetLogicalId;
        int targetRefreshHz = 60;

        if (!isWindow) {
            auto mons = enumerate_monitors();
            for (const auto& m : mons) {
                if (m.id == id || m.device_name == id) {
                    targetHmon = m.hmon;
                    targetRect = m.rect;
                    targetDeviceName = m.device_name;
                    targetLogicalId = m.id;
                    targetRefreshHz = m.refresh_hz;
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
                send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"window_not_found\"}");
                return;
            }
        }

        StreamGpuResources gpu;
        if (!create_d3d_context(gpu.d3d, isWindow ? nullptr : targetHmon)) {
            send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"d3d_init_failed\"}");
            return;
        }

        bool initialRawSecure = !isWindow &&
            (SysBridgeClient::instance().is_raw_secure_desktop_active() || is_input_desktop_non_default());

        WgcCapture cap;
        bool started = false;
        bool gotWgcFrame = false;
        if (!initialRawSecure) {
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
        if (gotWgcFrame && cap.copy_latest_frame(gpu.d3d.device.get(), gpu.d3d.context.get(), gpu.frameCopy, curW, curH, initSeq)) {
            // WGC frame ready
        } else if (initialRawSecure) {
            curW = static_cast<uint32_t>(std::max<LONG>(64, targetRect.right - targetRect.left));
            curH = static_cast<uint32_t>(std::max<LONG>(64, targetRect.bottom - targetRect.top));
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
            wgcNeedsInitialBind = true;
        } else {
            send_http_json(s, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"capture_start_failed\"}");
            return;
        }
        if (!enc.init(gpu.d3d.device.get(), gpu.d3d.context.get(), curW, curH, fps, effectiveBitrate,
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
                if (udpTarget) {
                    udpTarget->alive.store(false);
                    udpTarget->clear_capture_wake_fn();
                    udpTarget->clear_input_dispatchers_and_close_aux();
                    udpTarget->relMouse.release_all();
                }
                bool anyVideoLeft = false;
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
        } sessionGuard{ m_sessionsMutex, m_activeStreams, m_anyVideoStreamFocused, m_anyFocusedVideoStreamCursorLocked, sessionAlive, s, heldKeys, m_touchInjector, streamSessionId, m_deckCtrl, m_gamepadCtrl, udpTarget };
        {
            std::lock_guard<std::mutex> lock(m_sessionsMutex);
            for (auto& existing : m_activeStreams) {
                if (existing.key == streamKey) {
                    existing.alive->store(false);
                    shutdown(existing.sock, SD_BOTH);
                }
            }
            m_activeStreams.push_back({ streamKey, &sessionAlive, s, true, &clientWindowFocused, &streamCursorLocked, udpTarget });
            refresh_any_video_stream_focused_locked();
            sessionGuard.registered = true;
        }

        auto processStreamV2Message = [&](uint8_t chan, uint16_t msgType, const std::vector<uint8_t>& plain) {
            if (chan == D2X_CHAN_FEEDBACK &&
                msgType == D2X_TYPE_FEEDBACK_METRICS &&
                plain.size() == sizeof(D2xFeedbackPayload)) {
                D2xFeedbackPayload fb{};
                std::memcpy(&fb, plain.data(), sizeof(fb));
                if (fb.rx_frames_delta > 0) {
                    udpTarget->lastClientFrameAckMs.store(now_steady_ms(), std::memory_order_relaxed);
                }
                abr->on_client_feedback(fb);
            } else if (chan == D2X_CHAN_DECK &&
                       plain.size() == sizeof(D2xDeckPayload)) {
                D2xDeckPayload dk{};
                std::memcpy(&dk, plain.data(), sizeof(dk));
                auto nowTp = std::chrono::steady_clock::now();
                if (msgType == D2X_TYPE_DECK_ACTION) {
                    m_deckCtrl.execute_action(dk.action_id, dk.latched_mods, dk.locked_mods, nowTp);
                } else {
                    m_deckCtrl.apply_state(dk.latched_mods, dk.locked_mods, nowTp);
                }
            } else if (chan == D2X_CHAN_GAMEPAD &&
                       msgType == D2X_TYPE_GAMEPAD_STATE &&
                       plain.size() == sizeof(D2xGamepadPayload)) {
                D2xGamepadPayload gp{};
                std::memcpy(&gp, plain.data(), sizeof(gp));
                m_lastGamepadStreamId.store(streamSessionId, std::memory_order_relaxed);
                m_gamepadCtrl.apply_snapshot(gp, std::chrono::steady_clock::now());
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
            }
        };

        auto processStreamKdiPacket = [&](const KdiPacket& pkt) {
            if (pkt.cmd == KDI_CMD_REQUEST_IDR) {
                forceIdrFlag.store(true);
            } else if (pkt.cmd == KDI_CMD_WINDOW_FOCUS) {
                bool focusedNow = (pkt.button_or_delta != 0);
                bool lockCleared = false;
                if (focusedNow) {
                    unfocusedSinceMs.store(0, std::memory_order_relaxed);
                } else {
                    unfocusedSinceMs.store(now_steady_ms(), std::memory_order_relaxed);
                    m_touchInjector.cancel_session(streamSessionId);
                    udpTarget->relMouse.release_all();
                    lockCleared = streamCursorLocked.exchange(false, std::memory_order_acq_rel);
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
                if (prevFocused != focusedNow || lockCleared) {
                    PcKeyboardBridgeSession::notify_stream_focus_changed();
                }
            } else if (pkt.cmd == KDI_CMD_MOUSE_REL) {
                lastStreamInputMs.store(now_steady_ms());
                if (streamShowingSecure.load(std::memory_order_relaxed) &&
                    !SysBridgeClient::instance().is_secure_desktop_control_allowed()) {
                    return;
                }
                TouchCursorVisibility::instance().on_explicit_mouse_input();
                int16_t relParam = pkt.button_or_delta;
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
                }
            } else if (pkt.cmd >= KDI_CMD_MOUSE_MOVE) {
                lastStreamInputMs.store(now_steady_ms());
                if (pkt.cmd <= KDI_CMD_MOUSE_WHEEL || pkt.cmd == KDI_CMD_MOUSE_HWHEEL) {
                    if (pkt.cmd == KDI_CMD_MOUSE_UP &&
                        streamCursorLocked.load(std::memory_order_acquire) &&
                        !streamShowingSecure.load(std::memory_order_relaxed)) {
                        TouchCursorVisibility::instance().on_explicit_mouse_input();
                        inject_mouse_button_up_in_place(pkt.button_or_delta);
                        m_deckCtrl.on_user_input_completed();
                        return;
                    }
                    bool allowEnumFallback = (pkt.cmd == KDI_CMD_MOUSE_DOWN || pkt.cmd == KDI_CMD_MOUSE_WHEEL || pkt.cmd == KDI_CMD_MOUSE_HWHEEL);
                    float inNx = pkt.norm_x;
                    float inNy = pkt.norm_y;
                    RECT liveRect = resolveRealtimeTargetRect(allowEnumFallback);
                    if (streamShowingSecure.load()) {
                        std::lock_guard<std::mutex> lk(secureGeomMtx);
                        map_norm_through_letterbox_to_rect(
                            pkt.norm_x, pkt.norm_y,
                            static_cast<int>(secureStreamW.load()), static_cast<int>(secureStreamH.load()),
                            secureViewport, secureCapRect, inNx, inNy
                        );
                        liveRect = secureCapRect;
                    } else if (isWindow && IsWindow(targetHwnd) && pkt.cmd == KDI_CMD_MOUSE_DOWN) {
                        if (IsIconic(targetHwnd)) ShowWindow(targetHwnd, SW_RESTORE);
                        if (GetForegroundWindow() != targetHwnd) {
                            if (!SetForegroundWindow(targetHwnd) && is_hwnd_elevated_cached(targetHwnd)) {
                                SysBridgeClient::instance().focus_window(targetHwnd);
                            }
                        }
                    }
                    bool allowOut = !isWindow && !streamShowingSecure.load(std::memory_order_relaxed) &&
                                    (pkt.cmd == KDI_CMD_MOUSE_MOVE || pkt.cmd == KDI_CMD_MOUSE_UP);
                    TouchCursorVisibility::instance().on_explicit_mouse_input();
                    inject_mouse_for_rect(pkt.cmd, pkt.button_or_delta, inNx, inNy, liveRect, allowOut);
                    cap.wake();
                    if (pkt.cmd == KDI_CMD_MOUSE_UP) {
                        m_deckCtrl.on_user_input_completed();
                    }
                } else if (pkt.cmd >= KDI_CMD_TOUCH_DOWN && pkt.cmd <= KDI_CMD_TOUCH_CANCEL) {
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
                    RECT liveRect = resolveRealtimeTargetRect(allowEnumFallback);
                    if (streamShowingSecure.load()) {
                        std::lock_guard<std::mutex> lk(secureGeomMtx);
                        map_norm_through_letterbox_to_rect(
                            pkt.norm_x, pkt.norm_y,
                            static_cast<int>(secureStreamW.load()), static_cast<int>(secureStreamH.load()),
                            secureViewport, secureCapRect, inNx, inNy
                        );
                        liveRect = secureCapRect;
                    } else if (isWindow && IsWindow(targetHwnd) && pkt.cmd == KDI_CMD_TOUCH_DOWN) {
                        if (IsIconic(targetHwnd)) ShowWindow(targetHwnd, SW_RESTORE);
                        if (GetForegroundWindow() != targetHwnd) {
                            if (!SetForegroundWindow(targetHwnd) && is_hwnd_elevated_cached(targetHwnd)) {
                                SysBridgeClient::instance().focus_window(targetHwnd);
                            }
                        }
                    }
                    m_touchInjector.handle_packet(streamSessionId, pkt.cmd, pkt.button_or_delta,
                                                  inNx, inNy, liveRect, m_displayMgr.topology_epoch());
                    if (pkt.cmd == KDI_CMD_TOUCH_UP || pkt.cmd == KDI_CMD_TOUCH_CANCEL) {
                        m_deckCtrl.on_user_input_completed();
                    }
                } else if (pkt.cmd == KDI_CMD_KEY_EVENT) {
                    uint16_t raw = static_cast<uint16_t>(pkt.button_or_delta);
                    uint16_t vk = raw & 0xFFu;
                    bool isDown = (raw & 0x0100u) != 0;
                    bool isExt = (raw & 0x0200u) != 0;
                    uint16_t rawScan = (pkt.norm_x > 0.5f && pkt.norm_x < 256.0f)
                        ? static_cast<uint16_t>(pkt.norm_x + 0.5f)
                        : 0u;
                    inject_key_event(vk, isDown, isExt, heldKeys, rawScan);
                    bool isModVk = (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
                                    vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
                                    vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
                                    vk == VK_LWIN || vk == VK_RWIN);
                    if (!isDown && !isModVk) {
                        m_deckCtrl.on_user_input_completed();
                    }
                } else if (pkt.cmd == KDI_CMD_UNICODE_CHAR) {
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
        auto lastTierEval = tStart - std::chrono::seconds(1);
        const auto minInterval = std::chrono::microseconds(1000000 / fps - 1200);
        auto curMinInterval = minInterval;
        auto curStaticInterval = std::chrono::milliseconds(33);
        bool curIsFg = true;

        auto perfWinStart = tStart;
        uint64_t perfLastSeq = 0;
        uint32_t perfFrames = 0;
        uint64_t perfEncUs = 0;
        uint64_t perfSendUs = 0;

        SecureDesktopTransition secTrans;
        secTrans.reset(initialRawSecure, tStart);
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
        uint64_t h2cGamepadSeq = 1;
        uint64_t h2cControlSeq = 1;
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
                is_input_desktop_non_default
            );

            if (!isWindow && rawSecureActive) {
                auto secNow = std::chrono::steady_clock::now();
                if (!secTrans.wasRawSecure) {
                    secTrans.on_enter_secure();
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
                streamShowingSecure.store(canShowSecure);
                udpTarget->showingSecure.store(canShowSecure);
                if (canShowSecure && encoderReady && curW > 0 && curH > 0) {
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
                        if ((secNow - lastEncode) >= std::chrono::milliseconds(16)) {
                            gpu.d3d.context->UpdateSubresource(gpu.frameCopy.get(), 0, nullptr, secureBgra.data(), curW * 4, 0);
                            if (!isWindow && !targetLogicalId.empty() && (secNow - lastThumbPush) >= std::chrono::milliseconds(1600)) {
                                lastThumbPush = secNow;
                                m_thumbMgr.update_from_stream(targetLogicalId, gpu.d3d.device.get(), gpu.d3d.context.get(),
                                                              gpu.frameCopy.get(), curW, curH, gpu.streamThumbRes);
                            }
                            if (forceIdrFlag.exchange(false)) {
                                enc.force_keyframe();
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
                                    (ef.is_av1 ? KDV_FLAG_AV1 : 0));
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
                    std::chrono::steady_clock::now(), is_input_desktop_non_default, wgcNeedsInitialBind);
                if (exitAct == SecureDesktopTransition::ExitAction::WaitSettle ||
                    exitAct == SecureDesktopTransition::ExitAction::ReturnedToSecure) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(16));
                    continue;
                }
                if (exitAct == SecureDesktopTransition::ExitAction::ReadyToRebind) {
                    needRebind = true;
                } else if (wgcNeedsInitialBind) {
                    if (!isWindow && is_input_desktop_non_default()) {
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
                RECT curRect = getLiveRect();
                if (!GetMonitorInfoW(targetHmon, &mi)) {
                    needRebind = true;
                } else if (!EqualRect(&mi.rcMonitor, &curRect)) {
                    setLiveRect(mi.rcMonitor);
                    if ((mi.rcMonitor.right - mi.rcMonitor.left) != (curRect.right - curRect.left) ||
                        (mi.rcMonitor.bottom - mi.rcMonitor.top) != (curRect.bottom - curRect.top)) {
                        needRebind = true;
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
                        std::this_thread::sleep_for(std::chrono::milliseconds(120));
                    }
                    bool reconnected = false;
                    for (int retry = 0; retry < 16 && sessionAlive.load() && !m_stop.load(); ++retry) {
                        if (is_input_desktop_non_default()) {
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
                                    gpu.adopt_fresh_device(std::move(freshD3d), enc);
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
                                setLiveRect(foundRect);
                                targetDeviceName = newDev;
                                targetRefreshHz = foundHz;
                                seenEpoch = attemptEpoch;
                                lastTopologyProbe = std::chrono::steady_clock::now();
                                lastSeq = 0;
                                consecutiveEncFailures = 0;
                                secTrans.on_rebind_completed(lastTopologyProbe);
                                enc.force_keyframe();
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
                    cap.stop();
                    bool ok = false;
                    if (!deviceLost) {
                        ok = cap.start_window(gpu.d3d, targetHwnd) && cap.wait_first_frame(1500);
                    }
                    if (!ok) {
                        D3DContext freshD3d;
                        if (create_d3d_context(freshD3d, nullptr)) {
                            gpu.adopt_fresh_device(std::move(freshD3d), enc);
                            encoderReady = false;
                            ok = cap.start_window(gpu.d3d, targetHwnd) && cap.wait_first_frame(1500);
                        }
                    }
                    if (ok) {
                        lastSeq = 0;
                        consecutiveEncFailures = 0;
                        secTrans.on_rebind_completed(std::chrono::steady_clock::now());
                        enc.force_keyframe();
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
            if ((now - lastTierEval) >= std::chrono::milliseconds(250)) {
                lastTierEval = now;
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
                        (!isWindow || GetForegroundWindow() == targetHwnd);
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
                if (isFg) {
                    curMinInterval = minInterval;
                    curStaticInterval = std::chrono::milliseconds(33);
                } else {
                    curMinInterval = std::chrono::milliseconds(33);
                    curStaticInterval = std::chrono::milliseconds(50);
                }
                uint32_t pool = std::max<uint32_t>(bitrate, isWiredUsb ? 220000000u : 90000000u);
                uint32_t multiStreamCap = (videoStreams <= 1)
                    ? (isFg ? bitrate : std::min<uint32_t>(bitrate, isWiredUsb ? 25000000u : 12000000u))
                    : std::clamp<uint32_t>(
                        static_cast<uint32_t>(static_cast<uint64_t>(pool) * (isFg ? 2ULL : 1ULL) /
                            std::max<size_t>(2, fgStreams * 2 + (videoStreams - fgStreams))),
                        8000000u, bitrate);
                SocketTcpSnapshot evalTcp = query_socket_tcp_info(s);
                uint32_t nextAbrBitrate = effectiveBitrate;
                bool abrReconf = abr->evaluate_bitrate(now, evalTcp, lastSendMsSample, isFg, multiStreamCap, nextAbrBitrate);
                if (encoderReady && (abrReconf || isFg != curIsFg)) {
                    uint32_t prevBr = effectiveBitrate;
                    uint32_t applyBr = abrReconf ? nextAbrBitrate : abr->current_bitrate();
                    enc.reconfigure_bitrate_fps(applyBr, isFg ? fps : 30u);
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
                curIsFg = isFg;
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
            bool effCurVis = rawCurVis && curInView;
            bool cursorChanged = (effCurVis != lastEncCursorVis) ||
                                 (effCurVis && (curCi.ptScreenPos.x != lastEncCursorPt.x ||
                                                curCi.ptScreenPos.y != lastEncCursorPt.y ||
                                                curCi.hCursor != lastEncCursorH));
            bool cursorLockChanged = (nowCursorLocked != lastEncCursorLocked);

            bool needInitialBurst = (framesSent < 3);
            bool seqAdvanced = (curSeq != lastSeq);
            bool vsyncNativeRate = curIsFg && !isWindow && targetRefreshHz > 0 &&
                                   static_cast<uint32_t>(targetRefreshHz) <= fps;
            bool hasNewFrame = (seqAdvanced && (vsyncNativeRate || (now - lastEncode) >= curMinInterval)) ||
                               (cursorChanged && (now - lastEncode) >= curMinInterval) ||
                               cursorLockChanged;
            bool needStaticFrame = (!seqAdvanced && !cursorChanged && !cursorLockChanged &&
                                    (now - lastEncode) >= curStaticInterval);

            if (!needInitialBurst && !hasNewFrame && !needStaticFrame) {
                uint32_t waitMs = curIsFg ? 6u : 16u;
                if (seqAdvanced || cursorChanged) {
                    auto elapsedUs = std::chrono::duration_cast<std::chrono::microseconds>(now - lastEncode).count();
                    auto targetUs = curMinInterval.count();
                    if (targetUs > elapsedUs) {
                        uint32_t remMs = static_cast<uint32_t>((targetUs - elapsedUs + 999) / 1000);
                        waitMs = std::clamp<uint32_t>(remMs, 1u, 16u);
                    } else {
                        waitMs = 1u;
                    }
                }
                cap.wait_for_frame_or_wake(lastSeq, curWakeSeq, waitMs);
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
            ID3D11Texture2D* directEncTex = (!pendingUnlockVerify && encoderReady)
                ? enc.direct_bgra_input_texture(curW, curH)
                : nullptr;
            bool usedDirectEncTex = false;
            uint32_t w = 0, h = 0;
            uint64_t seq = 0;
            if (!cap.copy_latest_frame(gpu.d3d.device.get(), gpu.d3d.context.get(), gpu.frameCopy, w, h, seq,
                                       directEncTex, curW, curH, &usedDirectEncTex)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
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
            if (!isWindow && !targetLogicalId.empty()) {
                if (gpu.streamThumbRes.readbackPending) {
                    m_thumbMgr.poll_pending_readback_only(gpu.d3d.context.get(), gpu.streamThumbRes);
                } else if ((now - lastThumbPush) >= std::chrono::milliseconds(1600)) {
                    lastThumbPush = now;
                    ID3D11Texture2D* thumbSrcTex = usedDirectEncTex ? directEncTex : gpu.frameCopy.get();
                    m_thumbMgr.update_from_stream(targetLogicalId, gpu.d3d.device.get(), gpu.d3d.context.get(),
                                                  thumbSrcTex, w, h, gpu.streamThumbRes);
                }
            }

            bool resChanged = false;
            if (!encoderReady || w != curW || h != curH) {
                usedDirectEncTex = false;
                effectiveBitrate = abr->current_bitrate();
                if (!enc.init(gpu.d3d.device.get(), gpu.d3d.context.get(), w, h, fps, effectiveBitrate,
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
                enc.force_keyframe();
            }

            if (forceIdrFlag.exchange(false)) {
                enc.force_keyframe();
            }

            uint64_t ptsUs = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(now - tStart).count()
            );

            EncodedFrame ef;
            auto tEnc0 = std::chrono::steady_clock::now();
            bool encOk = usedDirectEncTex
                ? enc.encode_precopied_input(ptsUs, ef)
                : enc.encode_bgra(gpu.frameCopy.get(), w, h, ptsUs, ef);
            if (encOk) {
                consecutiveEncFailures = 0;
                auto tEnc1 = std::chrono::steady_clock::now();
                auto tSend0 = std::chrono::steady_clock::now();
                uint16_t fl = static_cast<uint16_t>(
                    (ef.is_keyframe ? 1 : 0) |
                    (resChanged ? 2 : 0) |
                    (ef.is_hevc ? 4 : 0) |
                    (ef.is_10bit ? 8 : 0) |
                    (ef.is_av1 ? KDV_FLAG_AV1 : 0) |
                    (nowCursorLocked ? KDV_FLAG_CURSOR_LOCKED : 0));
                uint8_t cid = ef.is_av1 ? 3u : (ef.is_hevc ? (ef.is_10bit ? 2u : 1u) : 0u);
                if (!sendVideoPacket(fl, ef.width, ef.height, ef.pts_us,
                                     ef.data.data(), static_cast<uint32_t>(ef.data.size()), cid)) {
                    sessionAlive.store(false);
                    break;
                }
                lastEncCursorLocked = nowCursorLocked;
                auto tSend1 = std::chrono::steady_clock::now();
                lastSendMsSample = std::chrono::duration_cast<std::chrono::microseconds>(tSend1 - tSend0).count() / 1000.0;

                framesSent++;
                lastSeq = seq;
                lastEncode = now;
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

    void handle_audio_session(SOCKET s, const std::string& target, const std::string& clientIp) {
        bool enableSpk = (get_query_param(target, "spk") != "0");
        bool enableMic = (get_query_param(target, "mic") == "1");
        bool mutePc = (get_query_param(target, "mute_pc") != "0");

        const char* okHdr = "HTTP/1.1 200 OK\r\nContent-Type: application/x-desk2xr-audio\r\nCache-Control: no-cache\r\n\r\n";
        if (!send_all(s, okHdr, std::strlen(okHdr))) return;

        std::atomic<bool> sessionAlive{ true };
        std::string audioKey = clientIp + "|audio";
        auto endsWithAudio = [](const std::string& k) {
            return k.size() >= 6 && k.compare(k.size() - 6, 6, "|audio") == 0;
        };
        struct AudioSessionGuard {
            std::mutex& mtx;
            std::vector<ActiveStream>& list;
            std::atomic<bool>& alive;
            SOCKET sock;
            bool registered = false;
            ~AudioSessionGuard() {
                alive.store(false);
                if (registered) {
                    {
                        std::lock_guard<std::mutex> lock(mtx);
                        list.erase(
                            std::remove_if(list.begin(), list.end(),
                                           [&](const ActiveStream& a) { return a.alive == &alive; }),
                            list.end()
                        );
                    }
                    PcKeyboardBridgeSession::notify_stream_focus_changed();
                }
                shutdown(sock, SD_BOTH);
            }
        } audioGuard{ m_sessionsMutex, m_activeStreams, sessionAlive, s };
        {
            std::lock_guard<std::mutex> lock(m_sessionsMutex);
            for (auto& existing : m_activeStreams) {
                if (existing.key == audioKey || endsWithAudio(existing.key)) {
                    existing.alive->store(false);
                    shutdown(existing.sock, SD_BOTH);
                }
            }
            m_activeStreams.push_back({ audioKey, &sessionAlive, s, false, nullptr });
            audioGuard.registered = true;
        }

        // Serialize Windows audio endpoint switching/restoration across rapid reconnects so the
        // outgoing session's ~ScopedAudioEndpointSwitch::restore_all() finishes before the next opens.
        {
            std::unique_lock<std::mutex> audioExecLock(m_audioExecMutex);
            if (sessionAlive.load() && !m_stop.load()) {
                DESK2XR_LOG_INFO("[audio] Session started (%s) spk=%d mic=%d mute_pc=%d",
                                 clientIp.c_str(), enableSpk ? 1 : 0, enableMic ? 1 : 0, mutePc ? 1 : 0);

                ScopedThreadQoS audioQos(THREAD_PRIORITY_HIGHEST);
                AudioSessionHandler::run(s, enableSpk, enableMic, mutePc, sessionAlive, m_stop);

                DESK2XR_LOG_INFO("[audio] Session ended (%s)", clientIp.c_str());
            }
        }
    }

    void handle_input_session(SOCKET s, const std::string& target, const std::string& clientIp,
                              const std::string& authToken = "", bool reqAesGcm = false, bool reqProtoV2 = false) {
        std::string keyHex = get_query_param(target, "key");
        if (keyHex.empty() || keyHex.size() > 16) {
            send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_key\"}");
            return;
        }
        uint64_t sessKey = 0;
        try {
            sessKey = std::stoull(keyHex, nullptr, 16);
        } catch (...) {
            sessKey = 0;
        }
        if (sessKey == 0) {
            send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_key\"}");
            return;
        }

        std::shared_ptr<UdpStreamTarget> streamTarget;
        {
            std::lock_guard<std::mutex> lock(m_sessionsMutex);
            for (const auto& st : m_activeStreams) {
                if (st.isVideo && st.udpTarget && st.udpTarget->key == sessKey &&
                    st.alive && st.alive->load(std::memory_order_relaxed)) {
                    streamTarget = st.udpTarget;
                    break;
                }
            }
        }
        if (!streamTarget || !streamTarget->alive.load(std::memory_order_relaxed) ||
            (!streamTarget->authToken.empty() && !constant_time_equals(streamTarget->authToken, authToken))) {
            send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"stream_not_found\"}");
            return;
        }

        bool encEnabled = false;
        bool useProtoV2 = false;
        std::string encNonceHex;
        std::array<uint8_t, 32> aesKey{};
        InputAesGcmCipher auxCipher;
        V2SessionCiphers auxV2;
        if (reqAesGcm && !authToken.empty() && generate_random_nonce_hex(encNonceHex) &&
            derive_input_aes256_key(authToken, encNonceHex, aesKey) && auxCipher.init(aesKey)) {
            encEnabled = true;
            if (reqProtoV2 && auxV2.init(authToken, encNonceHex, D2X_DIR_C2H)) {
                useProtoV2 = true;
            }
        }
        std::fill(aesKey.begin(), aesKey.end(), 0);
        if (streamTarget->encEnabled && !encEnabled) {
            send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"encryption_required\"}");
            return;
        }

        int sndBuf = 32768;
        setsockopt(s, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&sndBuf), sizeof(sndBuf));

        std::ostringstream okHdrOss;
        okHdrOss << "HTTP/1.1 200 OK\r\n"
                 << "Content-Type: application/x-desk2xr-input\r\n"
                 << "Cache-Control: no-cache\r\n";
        if (encEnabled) {
            okHdrOss << "X-Desk2XR-Input-Nonce: " << encNonceHex << "\r\n";
        }
        if (useProtoV2) {
            okHdrOss << "X-Desk2XR-Proto: 2\r\n";
        }
        okHdrOss << "\r\n";
        std::string okHdrStr = okHdrOss.str();
        if (!send_all(s, okHdrStr.data(), okHdrStr.size())) return;

        streamTarget->attach_aux_input_socket(s);
        struct AuxSockDetachGuard {
            std::shared_ptr<UdpStreamTarget> t;
            SOCKET sock;
            ~AuxSockDetachGuard() {
                if (t) t->detach_aux_input_socket(sock);
            }
        } auxGuard{ streamTarget, s };

        DESK2XR_LOG_INFO("[input] Dedicated TCP input lane attached (%s)", clientIp.c_str());
        ScopedThreadQoS inputQos(THREAD_PRIORITY_TIME_CRITICAL);

        KdiPacket pkt{};
        while (streamTarget->alive.load(std::memory_order_relaxed) && !m_stop.load()) {
            if (encEnabled) {
                uint32_t magic = 0;
                if (!recv_exact(s, &magic, sizeof(magic))) break;
                if (magic == KDE2_MAGIC && useProtoV2) {
                    Kde2Header k2h{};
                    k2h.magic = magic;
                    if (!recv_exact(s, reinterpret_cast<uint8_t*>(&k2h) + sizeof(magic), sizeof(Kde2Header) - sizeof(magic))) {
                        break;
                    }
                    if (k2h.ver != D2X_PROTO_VER_2 || k2h.payload_len > D2X_V2_MAX_PAYLOAD) {
                        break;
                    }
                    std::vector<uint8_t> ctAndTag(static_cast<size_t>(k2h.payload_len) + 16u);
                    if (!recv_exact(s, ctAndTag.data(), ctAndTag.size())) {
                        break;
                    }
                    if (auto* ch = auxV2.channel(k2h.chan)) {
                        std::vector<uint8_t> plain;
                        if (ch->decrypt_kde2(k2h, ctAndTag.data(), ctAndTag.data() + k2h.payload_len, plain)) {
                            streamTarget->dispatch_v2(k2h.chan, k2h.type, plain);
                        }
                    }
                    continue;
                }
                if (magic != KDE1_MAGIC) break;
                KdePacket encPkt{};
                encPkt.magic = magic;
                if (!recv_exact(s, reinterpret_cast<uint8_t*>(&encPkt) + sizeof(magic), sizeof(KdePacket) - sizeof(magic))) {
                    break;
                }
                uint8_t plain12[12]{};
                if (!auxCipher.decrypt_kde(encPkt, plain12)) {
                    continue;
                }
                pkt.magic = KDI1_MAGIC;
                std::memcpy(&pkt.cmd, plain12, 12);
            } else {
                if (!recv_exact(s, &pkt, sizeof(pkt))) break;
                if (pkt.magic != KDI1_MAGIC) continue;
            }
            streamTarget->dispatch_kdi(pkt);
        }
    }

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
        if (anyCleared) {
            PcKeyboardBridgeSession::notify_stream_focus_changed();
        }
    }

    void handle_kb_bridge_session(SOCKET s, const std::string& clientIp, int adbPort = 0,
                                  int mousePct = 100, int wheelPct = 100) {
        std::string resolvedLang = resolve_host_lang(ui_lang());
        std::string adbPath = m_usbBridge.status().adb_path;
        PcKeyboardBridgeSession::run(
            s,
            clientIp,
            resolvedLang,
            m_stop,
            [this]() { return is_any_video_stream_focused(); },
            adbPath,
            [this]() { clear_all_video_stream_focus(); },
            adbPort,
            mousePct,
            wheelPct,
            [this]() { return is_any_focused_video_stream_cursor_locked(); }
        );
    }

    void handle_xr_view_session(SOCKET s, const std::string& target, const std::string& headerBlock, const std::string& clientIp) {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        m_xrViewCtrl.handle_http_session(s, target, headerBlock, clientIp, m_stop);
    }

    DisplayStreamHealthSnapshot probe_display_stream_health() {
        DisplayStreamHealthSnapshot snap{};
        const int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()
        ).count();
        snap.raw_secure_desktop = SysBridgeClient::instance().is_raw_secure_desktop_active() ||
                                  is_input_desktop_non_default();
        snap.secure_control_operational = SysBridgeClient::instance().is_secure_desktop_control_allowed() &&
                                          SysBridgeClient::instance().is_available();

        std::lock_guard<std::mutex> lock(m_sessionsMutex);
        for (const auto& st : m_activeStreams) {
            if (!st.isVideo || !st.alive || !st.alive->load(std::memory_order_relaxed) || !st.udpTarget) continue;
            if (st.udpTarget->isWindowStream.load(std::memory_order_relaxed)) continue;
            const int64_t lastSent = st.udpTarget->lastVideoFrameSentMs.load(std::memory_order_relaxed);
            if (lastSent <= 0 || (nowMs - lastSent) > 2500) continue;
            if (st.udpTarget->useProtoV2.load(std::memory_order_relaxed)) {
                const int64_t lastAck = st.udpTarget->lastClientFrameAckMs.load(std::memory_order_relaxed);
                if (lastAck <= 0 || (nowMs - lastAck) > 3000) continue;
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
        std::atomic<bool> showingSecure{ false };
        std::atomic<bool> isWindowStream{ false };
        std::atomic<bool> useProtoV2{ false };
        std::atomic<int64_t> lastVideoFrameSentMs{ 0 };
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
    };
    std::mutex m_sessionsMutex;
    std::mutex m_audioExecMutex;
    mutable std::mutex m_clientExitMutex;
    std::condition_variable m_clientExitCv;
    std::atomic<int> m_activeClientThreads{ 0 };
    std::unordered_set<SOCKET> m_liveClientSocks;
    std::vector<ActiveStream> m_activeStreams;
    std::atomic<bool> m_anyVideoStreamFocused{ false };
    std::atomic<bool> m_anyFocusedVideoStreamCursorLocked{ false };
    uint16_t m_tcpPort;
    uint16_t m_udpPort;
    DisplayTopologyManager m_displayMgr;
    MdnsAdvertiser m_mdns;
    UsbBridgeWatcher m_usbBridge;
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
    std::string m_recommendedCodec;
    HostSetupDiagnostics m_diagCache;
    std::string m_diagCacheReqVdd;
    std::chrono::steady_clock::time_point m_diagCacheAt{};
    bool m_diagCacheValid = false;
    std::atomic<bool> m_hostShutdownAnnounced{ false };
    std::atomic<bool> m_hostShutdownConfirmed{ false };
};

} // namespace desk2xr
