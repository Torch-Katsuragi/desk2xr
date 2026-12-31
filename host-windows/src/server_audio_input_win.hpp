#pragma once

namespace desk2xr {

inline void Desk2XRHostServer::udp_discovery_loop() {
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

    char buf[1500];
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
                            if (u2h.chan == D2X_CHAN_CONTROL &&
                                u2h.type == D2X_TYPE_CTRL_VR_HMD_HAND_POSE &&
                                plain.size() == sizeof(D2xVrHmdPosePayload)) {
                                if (pcvr_experimental_enabled()) {
                                    D2xVrHmdPosePayload vp{};
                                    std::memcpy(&vp, plain.data(), sizeof(vp));
                                    m_vrHost.update_hmd_pose(
                                        vp.pose_seq, vp.hmd_pos, vp.hmd_quat, vp.hmd_ang_vel, vp.hmd_lin_vel);
                                }
                            } else if (u2h.chan == D2X_CHAN_CONTROL &&
                                       u2h.type == D2X_TYPE_CTRL_VR_INPUT_STATE) {
                                if (pcvr_experimental_enabled()) {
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
                                }
                            } else if (u2h.chan == D2X_CHAN_FEEDBACK &&
                                u2h.type == D2X_TYPE_FEEDBACK_METRICS &&
                                plain.size() == sizeof(D2xFeedbackPayload)) {
                                D2xFeedbackPayload fb{};
                                std::memcpy(&fb, plain.data(), sizeof(fb));
                                if (is_feedback_liveness_ack(fb)) {
                                    int64_t ackNowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                        std::chrono::steady_clock::now().time_since_epoch()).count();
                                    target->lastClientFrameAckMs.store(ackNowMs, std::memory_order_relaxed);
                                }
                                if (fb.rx_frames_delta > 0u && target->abr) {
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
                        if (!secNow &&
                            (target->isWindowStream.load(std::memory_order_relaxed) ||
                             target->isShellTaskbarStream.load(std::memory_order_relaxed)) &&
                            SysBridgeClient::instance().is_raw_secure_desktop_active()) {
                            continue;
                        }
                        if (secNow && !SysBridgeClient::instance().is_secure_desktop_control_allowed()) {
                            continue;
                        }
                        int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now().time_since_epoch()
                        ).count();
                        target->lastInputMs.store(nowMs, std::memory_order_relaxed);
                        note_pointer_stream_activity(target->streamSessionId, nowMs);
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
                        if (!secNow &&
                            (target->isWindowStream.load(std::memory_order_relaxed) ||
                             target->isShellTaskbarStream.load(std::memory_order_relaxed)) &&
                            SysBridgeClient::instance().is_raw_secure_desktop_active()) {
                            continue;
                        }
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
                        bool allowOut = !secNow && !target->isWindowStream.load(std::memory_order_relaxed) &&
                                        !target->isShellTaskbarStream.load(std::memory_order_relaxed);
                        if (target->isShellTaskbarStream.load(std::memory_order_relaxed)) {
                            RECT trayCopy{};
                            std::vector<RECT> flyoutsCopy;
                            {
                                std::lock_guard<std::mutex> rlk(target->rectMtx);
                                trayCopy = target->shellTrayRect;
                                flyoutsCopy = target->shellFlyoutRects;
                            }
                            if (!hit_test_shell_taskbar_point(inNx, inNy, liveRect, trayCopy, flyoutsCopy)) {
                                continue;
                            }
                        }
                        note_pointer_stream_activity(target->streamSessionId, nowMs);
                        if (!secNow && target->isWindowStream.load(std::memory_order_relaxed)) {
                            int hPx = 0, hPy = 0;
                            if (compute_mouse_desktop_pixel(inNx, inNy, liveRect, false, hPx, hPy)) {
                                target->lastUdpHoverPx.store(hPx, std::memory_order_relaxed);
                                target->lastUdpHoverPy.store(hPy, std::memory_order_relaxed);
                                target->lastUdpHoverMs.store(nowMs, std::memory_order_relaxed);
                            }
                        }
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
            auto addrs = merge_effective_host_ips(get_cached_disc_addrs(), m_tsBridge.active_tailscale_ip());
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

inline void Desk2XRHostServer::handle_audio_session(SOCKET s, const std::string& target, const std::string& clientIp) {
    bool enableSpk = (get_query_param(target, "spk") != "0");
    bool enableMic = (get_query_param(target, "mic") == "1");
    bool mutePc = (get_query_param(target, "mute_pc") != "0");
    bool preferFloat = (get_query_param(target, "fmt") == "f32");
    bool reqMux = (get_query_param(target, "mux") == "1");
    bool enableMux = reqMux && enableSpk && is_process_loopback_supported_cached();

    std::string okHdr = "HTTP/1.1 200 OK\r\nContent-Type: application/x-desk2xr-audio\r\nCache-Control: no-cache\r\n";
    if (enableMux) {
        okHdr += "X-Desk2XR-Audio-Mux: 1\r\n";
    }
    okHdr += "\r\n";
    if (!send_all(s, okHdr.data(), okHdr.size())) return;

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
            DESK2XR_LOG_INFO("[audio] Session started (%s) spk=%d mic=%d mute_pc=%d fmt=%s mux=%d",
                             clientIp.c_str(), enableSpk ? 1 : 0, enableMic ? 1 : 0, mutePc ? 1 : 0,
                             preferFloat ? "f32" : "s16", enableMux ? 1 : 0);

            ScopedThreadQoS audioQos(THREAD_PRIORITY_HIGHEST);
            AudioSessionHandler::run(s, enableSpk, enableMic, mutePc, sessionAlive, m_stop, preferFloat, enableMux);

            DESK2XR_LOG_INFO("[audio] Session ended (%s)", clientIp.c_str());
        }
    }
}

inline void Desk2XRHostServer::handle_input_session(SOCKET s, const std::string& target, const std::string& clientIp,
                          const std::string& authToken, bool reqAesGcm, bool reqProtoV2) {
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

inline void Desk2XRHostServer::handle_kb_bridge_session(SOCKET s, const std::string& clientIp, int adbPort,
                              int mousePct, int wheelPct) {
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

inline void Desk2XRHostServer::handle_xr_view_session(SOCKET s, const std::string& target, const std::string& headerBlock, const std::string& clientIp) {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    m_xrViewCtrl.handle_http_session(s, target, headerBlock, clientIp, m_stop);
}

} // namespace desk2xr
