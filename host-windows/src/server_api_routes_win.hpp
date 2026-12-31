#pragma once

namespace desk2xr {

inline bool Desk2XRHostServer::handle_host_admin_route(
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
        const bool secureActive = SysBridgeClient::instance().is_raw_secure_desktop_active() ||
                                  is_input_desktop_or_lock_cover_active();
        std::ostringstream oss;
        oss << "{\"ok\":true,\"ar_only_mode\":"
            << (m_displayMgr.is_ar_only_mode() ? "true," : "false,")
            << "\"physical_blackout\":"
            << (ScreenToolsManager::instance().is_blackout_enabled() ? "true," : "false,")
            << "\"secure_desktop_active\":"
            << (secureActive ? "true," : "false,")
            << "\"windows_epoch\":"
            << poll_top_level_windows_epoch_cached(250) << ","
            << upd.to_json_fields()
            << ",\"clip_seq\":" << clip.seq
            << ",\"clip_kind\":\"" << json_escape(clip.kind) << "\""
            << ",\"clip_hash\":\"" << json_escape(clip.hash) << "\""
            << ",\"clip_files_bytes\":" << clip.files_total_bytes
            << ",\"clip_files_count\":" << clip.files_count
            << ",\"notif_seq\":" << NotificationWatcher::instance().latest_seq()
            << ",\"host_name\":\"" << json_escape(server_name()) << "\"}";
        send_http_json(s, 200, "OK", oss.str());
        return true;
    }

    if (method == "GET" && path == "/api/notifications/poll") {
        uint64_t sinceSeq = std::strtoull(get_query_param(target, "since").c_str(), nullptr, 10);
        uint64_t latestSeq = 0;
        auto items = NotificationWatcher::instance().poll_since(sinceSeq, latestSeq);
        std::ostringstream oss;
        oss << "{\"ok\":true,\"host_name\":\"" << json_escape(server_name())
            << "\",\"latest_seq\":" << latestSeq << ",\"items\":[";
        for (size_t i = 0; i < items.size(); ++i) {
            if (i > 0) oss << ",";
            const auto& it = items[i];
            oss << "{\"seq\":" << it.seq
                << ",\"id\":" << it.id
                << ",\"app\":\"" << json_escape(it.app) << "\""
                << ",\"title\":\"" << json_escape(it.title) << "\""
                << ",\"body\":\"" << json_escape(it.body) << "\""
                << ",\"tag\":\"" << json_escape(it.tag) << "\""
                << ",\"group\":\"" << json_escape(it.group) << "\""
                << ",\"ts_ms\":" << it.ts_ms << "}";
        }
        oss << "]}";
        send_http_json(s, 200, "OK", oss.str());
        return true;
    }

    if (method == "GET" && path == "/api/input/editable_focus") {
        std::string reason;
        long ctrlType = 0;
        const bool editable = detect_focused_editable_text_box(&reason, &ctrlType);
        std::ostringstream oss;
        oss << "{\"ok\":true,\"editable\":" << (editable ? "true" : "false")
            << ",\"control_type\":" << ctrlType
            << ",\"reason\":\"" << json_escape(reason) << "\"}";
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

    if (method == "GET" && path == "/api/tailscale/status") {
        send_http_json(s, 200, "OK", m_tsBridge.status_json());
        return true;
    }

    if (method == "POST" && path == "/api/tailscale/config") {
        if (body.find("\"enabled\"") != std::string::npos) {
            bool en = extract_json_bool(body, "enabled", tailscale_enabled());
            set_tailscale_enabled(en);
        }
        std::string action = extract_json_string(body, "action");
        std::string err;
        std::string authUrl;
        if (action == "login") {
            if (!trigger_tailscale_login(authUrl, err)) {
                send_http_json(s, 500, "Internal Server Error",
                               "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
                return true;
            }
        } else if (action == "logout") {
            if (!trigger_tailscale_logout(err)) {
                send_http_json(s, 400, "Bad Request",
                               "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
                return true;
            }
        }
        send_http_json(s, 200, "OK", m_tsBridge.status_json());
        return true;
    }

    if (method == "GET" && path == "/api/vr/status") {
        send_http_json(s, 200, "OK", m_vrHost.status_json());
        return true;
    }

    if (method == "POST" && path == "/api/vr/config") {
        if (body.find("\"enabled\"") != std::string::npos) {
            bool en = extract_json_bool(body, "enabled", pcvr_experimental_enabled());
            set_pcvr_experimental_enabled(en);
        }
        auto rcfg = m_vrHost.runtime_config();
        bool changed = false;
        if (body.find("\"quality_tier\"") != std::string::npos) {
            rcfg.qualityTier = vr_quality_tier_from_u32(
                static_cast<uint32_t>(std::clamp(extract_json_int(body, "quality_tier", static_cast<int>(rcfg.qualityTier)), 0, 3)));
            changed = true;
        }
        if (body.find("\"vr_luminance\"") != std::string::npos) {
            std::string lumStr = extract_json_string(body, "vr_luminance");
            if (lumStr.empty()) {
                size_t p = body.find("\"vr_luminance\"");
                if (p != std::string::npos) {
                    size_t col = body.find(':', p);
                    if (col != std::string::npos) {
                        rcfg.vrLuminance = std::clamp(std::strtof(body.c_str() + col + 1, nullptr), 0.05f, 1.00f);
                        changed = true;
                    }
                }
            } else {
                rcfg.vrLuminance = std::clamp(std::strtof(lumStr.c_str(), nullptr), 0.05f, 1.00f);
                changed = true;
            }
        }
        if (body.find("\"cutout_mode\"") != std::string::npos) {
            rcfg.cutoutMode = static_cast<uint32_t>(
                std::clamp(extract_json_int(body, "cutout_mode", static_cast<int>(rcfg.cutoutMode)), 0, 2));
            changed = true;
        }
        if (body.find("\"test_pattern\"") != std::string::npos) {
            rcfg.testPattern = extract_json_bool(body, "test_pattern", rcfg.testPattern);
            changed = true;
        }
        if (body.find("\"dance_lock\"") != std::string::npos) {
            rcfg.danceLock = extract_json_bool(body, "dance_lock", rcfg.danceLock);
            changed = true;
        }
        if (body.find("\"virtual_ctrl_mode\"") != std::string::npos) {
            rcfg.virtualCtrlMode = vr_virtual_ctrl_mode_from_u32(
                static_cast<uint32_t>(std::clamp(extract_json_int(body, "virtual_ctrl_mode", static_cast<int>(rcfg.virtualCtrlMode)), 0, 2)));
            changed = true;
        }
        if (body.find("\"input_profile\"") != std::string::npos) {
            rcfg.inputProfile = vr_input_profile_from_u32(
                static_cast<uint32_t>(std::clamp(extract_json_int(body, "input_profile", static_cast<int>(rcfg.inputProfile)), 0, 2)));
            changed = true;
        }
        if (body.find("\"right_turn_mode\"") != std::string::npos) {
            rcfg.rightTurnMode = vr_right_turn_mode_from_u32(
                static_cast<uint32_t>(std::clamp(extract_json_int(body, "right_turn_mode", static_cast<int>(rcfg.rightTurnMode)), 0, 2)));
            changed = true;
        }
        auto parseJsonFloat = [&](const char* key, float& outVal) -> bool {
            std::string quoted = std::string("\"") + key + "\"";
            std::string s = extract_json_string(body, key);
            if (!s.empty()) {
                char* endp = nullptr;
                const float v = std::strtof(s.c_str(), &endp);
                if (endp != s.c_str() && std::isfinite(v)) {
                    outVal = v;
                    return true;
                }
            }
            size_t p = body.find(quoted);
            if (p == std::string::npos) return false;
            size_t col = body.find(':', p + quoted.size());
            if (col == std::string::npos) return false;
            const char* start = body.c_str() + col + 1;
            while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') ++start;
            char* endp = nullptr;
            const float v = std::strtof(start, &endp);
            if (endp == start || !std::isfinite(v)) return false;
            outVal = v;
            return true;
        };
        float tanH = 0.0f, tanU = 0.0f, tanD = 0.0f;
        const bool hasTanH = parseJsonFloat("optics_tan_h", tanH);
        const bool hasTanU = parseJsonFloat("optics_tan_u", tanU);
        const bool hasTanD = parseJsonFloat("optics_tan_d", tanD);
        if (hasTanH && hasTanU && hasTanD && tanH > 0.10f && tanU > 0.10f && tanD > 0.10f) {
            rcfg.optics.valid = true;
            rcfg.optics.tanHalfH = tanH;
            rcfg.optics.tanUp = tanU;
            rcfg.optics.tanDown = tanD;
            changed = true;
        }
        float optIpd = 0.0f;
        if (parseJsonFloat("optics_ipd", optIpd)) {
            rcfg.optics.ipdMeters = optIpd;
            changed = true;
        }
        float optOverscan = 0.0f;
        if (parseJsonFloat("optics_overscan", optOverscan)) {
            rcfg.optics.overscanScale = optOverscan;
            changed = true;
        }
        float optFovZoom = 0.0f;
        if (parseJsonFloat("fov_zoom", optFovZoom)) {
            rcfg.optics.hudFitScale = optFovZoom;
            changed = true;
        }
        if (changed) {
            m_vrHost.update_runtime_config(rcfg);
        }
        if (body.find("\"vr_focused\"") != std::string::npos) {
            m_vrHost.set_vr_focused(extract_json_bool(body, "vr_focused", true));
        }
        if (body.find("\"mic_muted\"") != std::string::npos) {
            m_vrHost.set_mic_muted(extract_json_bool(body, "mic_muted", true));
        }
        if (body.find("\"vr_text_mode\"") != std::string::npos) {
            m_vrHost.set_vr_text_mode(extract_json_bool(body, "vr_text_mode", false));
        }
        if (body.find("\"app_audio_muted\"") != std::string::npos) {
            m_vrHost.set_app_audio_muted(extract_json_bool(body, "app_audio_muted", false));
        }
        send_http_json(s, 200, "OK", m_vrHost.status_json());
        return true;
    }

    if (method == "POST" && path == "/api/vr/launch") {
        bool regDrv = extract_json_bool(body, "register_driver", true);
        bool launchSteamVr = extract_json_bool(body, "launch_steamvr", true);
        bool launchVrChat = extract_json_bool(body, "launch_vrchat", false);
        std::string err;
        bool ok = m_vrHost.launch_steamvr_and_app(regDrv, launchSteamVr, launchVrChat, err);
        std::ostringstream oss;
        oss << "{\"ok\":" << (ok ? "true" : "false")
            << ",\"error\":\"" << json_escape(err) << "\","
            << "\"mic_muted\":" << (m_vrHost.is_mic_muted() ? "true" : "false") << "}";
        send_http_json(s, ok ? 200 : 400, ok ? "OK" : "Bad Request", oss.str());
        return true;
    }

    if (method == "POST" && path == "/api/vr/chatbox") {
        if (body.find("\"text\"") != std::string::npos || body.find("\"typing\"") == std::string::npos) {
            const std::string text = extract_json_string(body, "text");
            const bool immediate = extract_json_bool(body, "immediate", true);
            const bool notify = extract_json_bool(body, "notify", true);
            const bool ok = m_vrHost.send_vr_chatbox_osc(text, immediate, notify);
            send_http_json(s, ok ? 200 : 500, ok ? "OK" : "Internal Server Error",
                           ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"osc_send_failed\"}");
        } else {
            const bool typing = extract_json_bool(body, "typing", false);
            const bool ok = m_vrHost.set_vr_chatbox_typing_osc(typing);
            send_http_json(s, ok ? 200 : 500, ok ? "OK" : "Internal Server Error",
                           ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"osc_send_failed\"}");
        }
        return true;
    }

    if (method == "POST" && path == "/api/vr/type_text") {
        const std::string text = extract_json_string(body, "text");
        const bool pressEnter = extract_json_bool(body, "press_enter", false);
        const bool ok = m_vrHost.inject_vr_app_unicode_text(text, pressEnter);
        send_http_json(s, ok ? 200 : 400, ok ? "OK" : "Bad Request",
                       ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"no_vr_window\"}");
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
        const std::string stagingId = m_displayMgr.staging_monitor_id();
        if (!stagingId.empty()) {
            mons.erase(
                std::remove_if(mons.begin(), mons.end(),
                               [&](const MonitorSource& m) { return m.is_virtual && m.id == stagingId; }),
                mons.end()
            );
        }
        auto wins = enumerate_windows();
        observe_enumerated_windows_for_epoch(wins);
        const bool secureActive = SysBridgeClient::instance().is_raw_secure_desktop_active() ||
                                  is_input_desktop_or_lock_cover_active();
        send_http_json(s, 200, "OK", sources_to_json(mons, wins, build_shell_taskbar_json_fields(mons, wins, secureActive)));
        return true;
    }

    if (method == "GET" && path == "/api/shell/taskbar/icon") {
        std::string appId = url_decode_query_value(get_query_param(target, "app_id"));
        std::string appName = url_decode_query_value(get_query_param(target, "name"));
        int reqSz = std::atoi(get_query_param(target, "size").c_str());
        std::vector<uint8_t> png;
        if (!extract_taskbar_app_icon_png(appId, appName, reqSz > 0 ? reqSz : 64, png) || png.empty()) {
            send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"icon_unavailable\"}");
            return true;
        }
        send_http_binary(s, "image/png", png.data(), png.size());
        return true;
    }

    auto resolve_app_window_hwnd = [&](const std::string& winId) -> HWND {
        if (winId.empty()) return nullptr;
        auto wins = enumerate_windows();
        for (const auto& w : wins) {
            if (w.id == winId) return w.hwnd;
        }
        if (winId.size() > 2 && winId[0] == '0' && (winId[1] == 'x' || winId[1] == 'X')) {
            char* endp = nullptr;
            unsigned long long raw = std::strtoull(winId.c_str(), &endp, 16);
            if (endp && *endp == '\0' && raw != 0) {
                HWND cand = reinterpret_cast<HWND>(static_cast<uintptr_t>(raw));
                if (IsWindow(cand)) {
                    DWORD pid = 0;
                    GetWindowThreadProcessId(cand, &pid);
                    if (pid != 0 && (pid != GetCurrentProcessId() || is_streamable_self_window_hwnd(cand))) return cand;
                }
            }
        }
        return nullptr;
    };

    if (method == "POST" && path == "/api/shell/taskbar/action") {
        std::string kind = extract_json_string(body, "kind");
        std::string appId = extract_json_string(body, "app_id");
        std::string windowId = extract_json_string(body, "window_id");
        std::string btnStr = ascii_lower_copy(extract_json_string(body, "button"));
        int cx = extract_json_int(body, "cx", 0);
        int cy = extract_json_int(body, "cy", 0);
        int16_t btn = (btnStr == "right") ? static_cast<int16_t>(2) : static_cast<int16_t>(1);
        HWND targetWinHwnd = resolve_app_window_hwnd(windowId);

        auto mons = enumerate_monitors();
        MonitorSource shellMon{};
        RECT trayRc{};
        if (!find_shell_taskbar_monitor_and_tray(mons, shellMon, trayRc, m_displayMgr.staging_monitor_id())) {
            send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"shell_taskbar_not_found\"}");
            return true;
        }

        if (kind == "dismiss") {
            shell_taskbar_detail::invalidate_shell_uia_bounds_cache();
            shell_taskbar_detail::arm_shell_flyout_fast_poll_window(400);
            dismiss_active_shell_flyouts(shellMon, trayRc, [&]() {
                HeldKeysTracker dummyHeld;
                inject_key_event(VK_ESCAPE, true, false, dummyHeld);
                inject_key_event(VK_ESCAPE, false, false, dummyHeld);
            });
            wake_all_shell_taskbar_streams();
            send_http_json(s, 200, "OK", "{\"ok\":true}");
            return true;
        }

        shell_taskbar_detail::clear_shell_flyout_dismiss_suppression();
        shell_taskbar_detail::invalidate_shell_uia_bounds_cache();
        shell_taskbar_detail::arm_shell_flyout_fast_poll_window(650);
        if (kind == "start" && btn == 1) {
            HeldKeysTracker dummyHeld;
            inject_key_event(VK_LWIN, true, true, dummyHeld);
            inject_key_event(VK_LWIN, false, true, dummyHeld);
        } else if (kind == "start" && btn == 2) {
            HeldKeysTracker dummyHeld;
            inject_key_event(VK_LWIN, true, true, dummyHeld);
            inject_key_event('X', true, false, dummyHeld);
            inject_key_event('X', false, false, dummyHeld);
            inject_key_event(VK_LWIN, false, true, dummyHeld);
        } else if (kind == "search" && btn == 1) {
            HeldKeysTracker dummyHeld;
            inject_key_event(VK_LWIN, true, true, dummyHeld);
            inject_key_event('S', true, false, dummyHeld);
            inject_key_event('S', false, false, dummyHeld);
            inject_key_event(VK_LWIN, false, true, dummyHeld);
        } else {
            POINT pt{};
            bool havePt = resolve_shell_taskbar_action_point(shellMon, trayRc, kind, appId, cx, cy, pt, targetWinHwnd);
            if (havePt && shellMon.width > 0 && shellMon.height > 0) {
                if (HWND trayHwnd = FindWindowW(L"Shell_TrayWnd", nullptr)) {
                    HWND hit = WindowFromPoint(pt);
                    if (hit != trayHwnd && !IsChild(trayHwnd, hit)) {
                        SetWindowPos(trayHwnd, HWND_TOPMOST, 0, 0, 0, 0,
                                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                    }
                }
                float nx = std::clamp(static_cast<float>(pt.x - shellMon.rect.left) / static_cast<float>(shellMon.width), 0.0f, 1.0f);
                float ny = std::clamp(static_cast<float>(pt.y - shellMon.rect.top) / static_cast<float>(shellMon.height), 0.0f, 1.0f);
                TouchCursorVisibility::instance().on_explicit_mouse_input();
                inject_mouse_for_rect(KDI_CMD_MOUSE_MOVE, 0, nx, ny, shellMon.rect, false);
                Sleep(2);
                inject_mouse_for_rect(KDI_CMD_MOUSE_DOWN, btn, nx, ny, shellMon.rect, false);
                Sleep(6);
                inject_mouse_for_rect(KDI_CMD_MOUSE_UP, btn, nx, ny, shellMon.rect, false);
                if (btn == 2) {
                    invalidate_shell_taskbar_items_cache();
                }
            } else if (kind == "start") {
                HeldKeysTracker dummyHeld;
                inject_key_event(VK_LWIN, true, true, dummyHeld);
                inject_key_event(VK_LWIN, false, true, dummyHeld);
            } else if (kind == "search") {
                HeldKeysTracker dummyHeld;
                inject_key_event(VK_LWIN, true, true, dummyHeld);
                inject_key_event('S', true, false, dummyHeld);
                inject_key_event('S', false, false, dummyHeld);
                inject_key_event(VK_LWIN, false, true, dummyHeld);
            } else {
                send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"taskbar_item_not_found\"}");
                return true;
            }
        }

        wake_all_shell_taskbar_streams();
        send_http_json(s, 200, "OK", "{\"ok\":true}");
        return true;
    }

    if (method == "GET" && path == "/api/shell/taskbar/menu") {
        std::string appId = url_decode_query_value(get_query_param(target, "app_id"));
        std::string winId = url_decode_query_value(get_query_param(target, "window_id"));
        std::string appName = url_decode_query_value(get_query_param(target, "name"));
        HWND hw = resolve_app_window_hwnd(winId);
        auto wins = enumerate_windows();
        bool isPinned = false;
        std::vector<std::string> matchedWinIds;
        if (!appId.empty()) {
            for (const auto& w : wins) {
                if (does_window_match_taskbar_appid(w.hwnd, w.process_name, appId)) {
                    matchedWinIds.push_back(w.id);
                }
            }
            const bool isRunning = !matchedWinIds.empty() || (hw != nullptr);
            isPinned = shell_taskbar_detail::is_taskbar_appid_pinned_cached(appId, appName, isRunning);
        } else if (hw != nullptr) {
            matchedWinIds.push_back(format_hwnd_hex_id(hw));
        }
        std::string menuJson = build_shell_taskbar_menu_json(appId, appName, hw, wins, isPinned, matchedWinIds);
        send_http_json(s, 200, "OK", menuJson);
        return true;
    }

    if (method == "POST" && path == "/api/shell/taskbar/menu/invoke") {
        std::string action = extract_json_string(body, "action");
        std::string appId = extract_json_string(body, "app_id");
        std::string winId = extract_json_string(body, "window_id");
        std::string appName = extract_json_string(body, "name");
        std::string itemToken = extract_json_string(body, "token");
        int cx = extract_json_int(body, "cx", 0);
        int cy = extract_json_int(body, "cy", 0);
        HWND hw = resolve_app_window_hwnd(winId);

        bool ok = false;
        if (action == "jumplist_item") {
            ok = invoke_jumplist_token(itemToken);
            invalidate_top_level_windows_epoch_cache();
        } else if (action == "launch_app") {
            ok = launch_new_taskbar_app_instance(appId, appName, hw);
            invalidate_top_level_windows_epoch_cache();
        } else if (action == "close_window") {
            if (hw && close_app_window_hwnd(hw)) {
                m_thumbMgr.invalidate("win:" + winId);
                ok = true;
            }
        } else if (action == "close_all") {
            auto wins = enumerate_windows();
            int closedCnt = 0;
            for (const auto& w : wins) {
                bool match = (!appId.empty() && does_window_match_taskbar_appid(w.hwnd, w.process_name, appId)) ||
                             (hw && w.hwnd == hw);
                if (match && close_app_window_hwnd(w.hwnd)) {
                    m_thumbMgr.invalidate("win:" + w.id);
                    closedCnt++;
                }
            }
            if (closedCnt == 0 && hw && close_app_window_hwnd(hw)) {
                m_thumbMgr.invalidate("win:" + winId);
                closedCnt++;
            }
            ok = (closedCnt > 0);
        } else if (action == "toggle_pin") {
            auto mons = enumerate_monitors();
            MonitorSource shellMon{};
            RECT trayRc{};
            if (find_shell_taskbar_monitor_and_tray(mons, shellMon, trayRc, m_displayMgr.staging_monitor_id())) {
                POINT pt{};
                if (resolve_shell_taskbar_action_point(shellMon, trayRc, "app", appId, cx, cy, pt, hw) &&
                    shellMon.width > 0 && shellMon.height > 0) {
                    shell_taskbar_detail::arm_shell_flyout_dismiss_suppression(1800);
                    float nx = std::clamp(static_cast<float>(pt.x - shellMon.rect.left) / static_cast<float>(shellMon.width), 0.0f, 1.0f);
                    float ny = std::clamp(static_cast<float>(pt.y - shellMon.rect.top) / static_cast<float>(shellMon.height), 0.0f, 1.0f);
                    TouchCursorVisibility::instance().on_explicit_mouse_input();
                    inject_mouse_for_rect(KDI_CMD_MOUSE_MOVE, 0, nx, ny, shellMon.rect, false);
                    Sleep(2);
                    inject_mouse_for_rect(KDI_CMD_MOUSE_DOWN, 2, nx, ny, shellMon.rect, false);
                    Sleep(6);
                    inject_mouse_for_rect(KDI_CMD_MOUSE_UP, 2, nx, ny, shellMon.rect, false);

                    ok = click_uia_taskbar_pin_menu_item([&](int sx, int sy) {
                        float mx = std::clamp(static_cast<float>(sx - shellMon.rect.left) / static_cast<float>(shellMon.width), 0.0f, 1.0f);
                        float my = std::clamp(static_cast<float>(sy - shellMon.rect.top) / static_cast<float>(shellMon.height), 0.0f, 1.0f);
                        inject_mouse_for_rect(KDI_CMD_MOUSE_MOVE, 0, mx, my, shellMon.rect, false);
                        Sleep(4);
                        inject_mouse_for_rect(KDI_CMD_MOUSE_DOWN, 1, mx, my, shellMon.rect, false);
                        Sleep(8);
                        inject_mouse_for_rect(KDI_CMD_MOUSE_UP, 1, mx, my, shellMon.rect, false);
                    }, 650);

                    Sleep(40);
                    dismiss_active_shell_flyouts(shellMon, trayRc, [&]() {
                        HeldKeysTracker dummyHeld;
                        inject_key_event(VK_ESCAPE, true, false, dummyHeld);
                        inject_key_event(VK_ESCAPE, false, false, dummyHeld);
                    });
                    invalidate_shell_taskbar_items_cache();
                    shell_taskbar_detail::invalidate_taskbar_pinned_cache();
                }
            }
        }
        invalidate_shell_taskbar_items_cache();
        wake_all_shell_taskbar_streams();
        send_http_json(s, ok ? 200 : 400, ok ? "OK" : "Bad Request",
                       ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"menu_action_failed\"}");
        return true;
    }

    if (method == "POST" && path == "/api/window/close") {
        std::vector<std::string> ids;
        std::string singleId = extract_json_string(body, "id");
        if (!singleId.empty()) {
            ids.push_back(singleId);
        }
        size_t arrPos = body.find("\"ids\"");
        if (arrPos != std::string::npos) {
            size_t lb = body.find('[', arrPos);
            size_t rb = (lb != std::string::npos) ? body.find(']', lb) : std::string::npos;
            if (lb != std::string::npos && rb != std::string::npos && rb > lb) {
                size_t cur = lb + 1;
                while (cur < rb) {
                    size_t q1 = body.find('"', cur);
                    if (q1 == std::string::npos || q1 >= rb) break;
                    size_t q2 = body.find('"', q1 + 1);
                    if (q2 == std::string::npos || q2 > rb) break;
                    std::string item = body.substr(q1 + 1, q2 - q1 - 1);
                    if (!item.empty()) ids.push_back(item);
                    cur = q2 + 1;
                }
            }
        }
        int closed = 0;
        for (const auto& wid : ids) {
            HWND hw = resolve_app_window_hwnd(wid);
            if (hw && close_app_window_hwnd(hw)) {
                m_thumbMgr.invalidate("win:" + wid);
                closed++;
            }
        }
        invalidate_shell_taskbar_items_cache();
        invalidate_top_level_windows_epoch_cache();
        wake_all_shell_taskbar_streams();
        std::ostringstream oss;
        oss << "{\"ok\":" << (closed > 0 ? "true" : "false") << ",\"closed\":" << closed << "}";
        send_http_json(s, 200, "OK", oss.str());
        return true;
    }

    if (method == "GET" && path == "/api/window/icon") {
        std::string winId = url_decode_query_value(get_query_param(target, "id"));
        int reqSz = std::atoi(get_query_param(target, "size").c_str());
        HWND hw = resolve_app_window_hwnd(winId);
        if (!hw) {
            send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"window_not_found\"}");
            return true;
        }
        std::vector<uint8_t> png;
        if (!extract_window_icon_png(hw, reqSz > 0 ? reqSz : 64, png) || png.empty()) {
            send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"icon_unavailable\"}");
            return true;
        }
        send_http_binary(s, "image/png", png.data(), png.size());
        return true;
    }

    if (method == "POST" && path == "/api/window/resize") {
        std::string winId = extract_json_string(body, "id");
        int reqW = extract_json_int(body, "width", 0);
        int reqH = extract_json_int(body, "height", 0);
        HWND hw = resolve_app_window_hwnd(winId);
        if (!hw) {
            send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"window_not_found\"}");
            return true;
        }
        int appW = 0, appH = 0;
        bool changed = false, resizable = false;
        std::string err;
        auto sysSwpFn = [](HWND h, int x, int y, int cx, int cy, UINT fl) {
            return SysBridgeClient::instance().set_window_pos(h, x, y, cx, cy, fl);
        };
        if (!resize_app_window(hw, reqW, reqH, appW, appH, changed, resizable, err, true, sysSwpFn)) {
            send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
            return true;
        }
        if (changed) {
            WindowStagingManager::instance().notify_window_resized(hw);
            m_workspaceMgr.notify_user_resized(hw);
        }
        std::ostringstream os;
        os << "{\"ok\":true"
           << ",\"applied_width\":" << appW
           << ",\"applied_height\":" << appH
           << ",\"changed\":" << (changed ? "true" : "false")
           << ",\"resizable\":" << (resizable ? "true" : "false")
           << "}";
        send_http_json(s, 200, "OK", os.str());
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

    if (method == "GET" && path == "/api/window/thumbnail") {
        std::string id = url_decode_query_value(get_query_param(target, "id"));
        HWND hwnd = resolve_app_window_hwnd(id);
        if (!hwnd) {
            send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"window_not_found\"}");
            return true;
        }
        std::vector<uint8_t> jpeg;
        if (!m_thumbMgr.get_window_thumbnail_jpeg(id, hwnd, 68, jpeg) || jpeg.empty()) {
            send_http_json(s, 404, "Not Found", "{\"ok\":false,\"error\":\"window_thumbnail_unavailable\"}");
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

    if (method == "POST" && path == "/api/adb/bt_grab") {
        bool wantGrab = extract_json_bool(body, "grab", false);
        int adbPort = extract_json_int(body, "adb_port", 0);
        if (!wantGrab) {
            stop_bt_evdev_grab();
            send_http_json(s, 200, "OK", "{\"ok\":true,\"grabbing\":false}");
            return true;
        }
        bool ok = start_bt_evdev_grab(clientIp, adbPort);
        std::ostringstream oss;
        oss << "{\"ok\":" << (ok ? "true" : "false")
            << ",\"grabbing\":" << (m_btEvdevGrab.is_running() ? "true" : "false") << "}";
        send_http_json(s, 200, "OK", oss.str());
        return true;
    }

    return false;
}

inline bool Desk2XRHostServer::handle_display_route(
    SOCKET s,
    const std::string& method,
    const std::string& path,
    const std::string& body
) {
    if (method == "GET" && path == "/api/display/state") {
        send_http_json(s, 200, "OK", m_displayMgr.get_state_json());
        return true;
    }

    if (method == "POST" && path == "/api/workspace/save") {
        std::string ws = ascii_lower_copy(extract_json_string(body, "workspace"));
        if (ws != "monitors" && ws != "apps") {
            send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_workspace\"}");
            return true;
        }
        m_workspaceMgr.save_workspace(ws);
        std::ostringstream os;
        os << "{\"ok\":true,\"workspace\":\"" << json_escape(ws)
           << "\",\"has_snapshot\":" << (m_workspaceMgr.has_snapshot(ws) ? "true" : "false") << "}";
        send_http_json(s, 200, "OK", os.str());
        return true;
    }

    if (method == "POST" && path == "/api/workspace/restore") {
        std::string ws = ascii_lower_copy(extract_json_string(body, "workspace"));
        if (ws != "monitors" && ws != "apps") {
            send_http_json(s, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_workspace\"}");
            return true;
        }
        bool minimizeUnseen = extract_json_bool(body, "minimize_unseen", false);
        std::string fallbackFrom = ascii_lower_copy(extract_json_string(body, "fallback_from"));
        const bool hadSnap = m_workspaceMgr.has_snapshot(ws);
        const int applied = m_workspaceMgr.restore_workspace(
            ws, minimizeUnseen, /*scheduleSettle=*/true, fallbackFrom
        );
        std::ostringstream os;
        os << "{\"ok\":true,\"workspace\":\"" << json_escape(ws)
           << "\",\"had_snapshot\":" << (hadSnap ? "true" : "false")
           << ",\"applied\":" << applied << "}";
        send_http_json(s, 200, "OK", os.str());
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

    if (method == "POST" && path == "/api/system/lock") {
        clear_all_video_stream_focus();
        m_deckCtrl.release_all();
        bool ok = lock_local_workstation("http_api_system_lock");
        send_http_json(s, 200, "OK", ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"lock_failed\"}");
        return true;
    }

    return false;
}

inline bool Desk2XRHostServer::handle_clipboard_route(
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

} // namespace desk2xr
