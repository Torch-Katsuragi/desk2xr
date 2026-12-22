#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000006
#endif

#include <winsock2.h>
#include <windows.h>
#include <unknwn.h>
#include <winrt/base.h>

#include "sources.hpp"
#include "text_json_win.hpp"
#include "wire_packets.hpp"
#include "stream_abr.hpp"
#include "net_http_io.hpp"
#include "secure_desktop_win.hpp"
#include "capture.hpp"
#include "encoder_nvenc.hpp"
#include "discovery.hpp"
#include "display_ctrl.hpp"
#include "vdd_config_win.hpp"
#include "clipboard_win.hpp"
#include "cursor_vis_win.hpp"
#include "audio.hpp"
#include "kb_bridge_win.hpp"
#include "xr_media_hub_win.hpp"
#include "usb_bridge.hpp"
#include "qos_win.hpp"
#include "updater_win.hpp"
#include "logger_win.hpp"
#include "qr_encode.hpp"
#include "i18n_win.hpp"
#include "input.hpp"
#include "input_crypto_win.hpp"
#include "gamepad_vigem_win.hpp"
#include "ost_shader_win.hpp"
#include "screen_tools_win.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace desk2xr {

inline int run_self_test() {
    std::printf("=== Desk2XR Host Self-Test ===\n");

    // String/UTF-8/JSON helper characterization before GPU/capture checks
    {
        if (utf8_to_wide("Desk2XR") != L"Desk2XR" ||
            wide_to_utf8(L"Desk2XR") != "Desk2XR" ||
            ascii_lower_copy("HeVc10") != "hevc10") {
            std::fprintf(stderr, "FAIL [TextJsonCharacterization]: basic string conversion failed\n");
            return 39;
        }
        // Strict converter must reject invalid UTF-8 sequences (e.g. overlong 0xC0 0xAF slash).
        if (!utf8_to_wide_strict("\xC0\xAF").empty() || utf8_to_wide_strict("ok/file.txt") != L"ok/file.txt") {
            std::fprintf(stderr, "FAIL [TextJsonCharacterization]: utf8_to_wide_strict failed\n");
            return 39;
        }
        if (json_escape("a\"b\\c\n\t") != "a\\\"b\\\\c\\n\\t") {
            std::fprintf(stderr, "FAIL [TextJsonCharacterization]: json_escape mismatch\n");
            return 39;
        }
        std::string sample = "{\"raw\":\"C:\\\\Path\\\\File\",\"n\":-42,\"u\":\"123456\",\"b\":true}";
        if (extract_json_string(sample, "raw") != "C:\\\\Path\\\\File" ||
            extract_json_str_val(sample, "raw") != "C:\\Path\\File" ||
            extract_json_int(sample, "n", 0) != -42 ||
            extract_json_u64(sample, "u", 0) != 123456ULL ||
            !extract_json_bool(sample, "b", false)) {
            std::fprintf(stderr, "FAIL [TextJsonCharacterization]: JSON extractor mismatch\n");
            return 39;
        }
        std::printf("PASS [TextJsonCharacterization]: strict/relaxed UTF-8, json_escape, and JSON extractors verified\n");
    }

    if (!test_secure_desktop_transition_self_test()) {
        std::fprintf(stderr, "FAIL [SecureDesktopStateMachine]: post-unlock state machine check failed\n");
        return 40;
    }
    std::printf("PASS [SecureDesktopStateMachine]: Winlogon settle, bounce guard, and fresh-D3D escalation verified\n");

    D3DContext d3d;
    if (!create_d3d_context(d3d)) {
        std::fprintf(stderr, "FAIL: create_d3d_context failed\n");
        return 1;
    }
    std::printf("D3D11 Adapter: %s\n", d3d.adapterName.c_str());

    auto mons = enumerate_monitors();
    auto wins = enumerate_windows();
    std::printf("Monitors found: %zu | Windows found: %zu\n", mons.size(), wins.size());
    for (const auto& m : mons) {
        std::printf("  [Monitor %s] %s (%dx%d)%s\n",
                    m.id.c_str(), m.friendly_name.c_str(), m.width, m.height, m.is_primary ? " [PRIMARY]" : "");
    }
    for (size_t i = 0; i < wins.size() && i < 8; ++i) {
        std::printf("  [Window %s] %s (%s, %dx%d)\n",
                    wins[i].id.c_str(), wins[i].title.c_str(), wins[i].process_name.c_str(),
                    wins[i].width, wins[i].height);
    }

    if (mons.empty()) {
        std::fprintf(stderr, "FAIL: no monitors enumerated\n");
        return 2;
    }

    auto test_target = [&](const char* label, bool isWin, HMONITOR hmon, HWND hwnd) -> bool {
        WgcCapture cap;
        bool ok = isWin ? cap.start_window(d3d, hwnd) : cap.start_monitor(d3d, hmon);
        if (!ok || !cap.wait_first_frame(3000)) {
            std::fprintf(stderr, "FAIL [%s]: capture failed\n", label);
            return false;
        }
        winrt::com_ptr<ID3D11Texture2D> tex;
        uint32_t w = 0, h = 0;
        uint64_t seq = 0;
        if (!cap.copy_latest_frame(d3d.device.get(), d3d.context.get(), tex, w, h, seq)) {
            std::fprintf(stderr, "FAIL [%s]: copy_latest_frame failed\n", label);
            return false;
        }

        VideoEncoder enc;
        if (!enc.init(d3d.device.get(), d3d.context.get(), w, h, 60, 80000000,
                      d3d.hasAdapterLuid ? &d3d.adapterLuid : nullptr, true, true)) {
            std::fprintf(stderr, "FAIL [%s]: VideoEncoder init failed (%ux%u)\n", label, w, h);
            return false;
        }

        int keyCount = 0;
        int totalFrames = 0;
        int directFrames = 0;
        double totalMs = 0.0;
        for (int i = 0; i < 20; ++i) {
            ID3D11Texture2D* directTex = (i % 2 == 0) ? enc.direct_bgra_input_texture(w, h) : nullptr;
            bool usedDirect = false;
            cap.copy_latest_frame(d3d.device.get(), d3d.context.get(), tex, w, h, seq,
                                  directTex, w, h, &usedDirect);
            auto t0 = std::chrono::steady_clock::now();
            EncodedFrame ef;
            bool okEnc = usedDirect
                ? enc.encode_precopied_input(static_cast<uint64_t>(i) * 16666ULL, ef)
                : enc.encode_bgra(tex.get(), w, h, static_cast<uint64_t>(i) * 16666ULL, ef);
            if (okEnc) {
                double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                totalMs += ms;
                totalFrames++;
                if (usedDirect) directFrames++;
                if (ef.is_keyframe) keyCount++;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }

        std::printf("PASS [%s]: %ux%u -> enc %ux%u | codec=%s | encoder=%s | hw=%s | frames=%d/20 (direct=%d) | keyframes=%d | avg=%.2f ms/frame\n",
                    label, w, h, enc.enc_width(), enc.enc_height(),
                    enc.is_av1() ? "AV1" : (enc.is_10bit() ? "HEVC10" : (enc.is_hevc() ? "HEVC" : "H264")),
                    enc.encoder_name().c_str(),
                    enc.is_hardware() ? "true" : "false",
                    totalFrames, directFrames, keyCount, totalFrames > 0 ? totalMs / totalFrames : 0.0);
        return totalFrames >= 10 && keyCount >= 1;
    };

    if (!test_target("PrimaryMonitor", false, mons[0].hmon, nullptr)) return 3;

    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = 640;
        td.Height = 360;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        std::vector<uint32_t> bgraPx(640u * 360u, 0xFF204060u);
        D3D11_SUBRESOURCE_DATA initData{ bgraPx.data(), 640u * 4u, 0u };
        winrt::com_ptr<ID3D11Texture2D> probeTex;
        VideoEncoder av1Probe;
        if (FAILED(d3d.device->CreateTexture2D(&td, &initData, probeTex.put())) ||
            !av1Probe.init(d3d.device.get(), d3d.context.get(), 640, 360, 60, 15000000,
                           VideoCodecPref::AV1_8,
                           d3d.hasAdapterLuid ? &d3d.adapterLuid : nullptr)) {
            std::fprintf(stderr, "FAIL [AV1FallbackProbe]: VideoEncoder AV1_8 init failed\n");
            return 35;
        }
        std::string lowerEnc = ascii_lower_copy(av1Probe.encoder_name());
        if (!av1Probe.is_hardware() || lowerEnc.find("hybrid") != std::string::npos) {
            std::fprintf(stderr, "FAIL [AV1FallbackProbe]: unexpected encoder=%s (hw=%d)\n",
                         av1Probe.encoder_name().c_str(), av1Probe.is_hardware() ? 1 : 0);
            return 36;
        }
        EncodedFrame probeFrame;
        if (!av1Probe.encode_bgra(probeTex.get(), 640, 360, 16666ULL, probeFrame)) {
            std::fprintf(stderr, "FAIL [AV1FallbackProbe]: encode_bgra failed for %s\n",
                         av1Probe.encoder_name().c_str());
            return 37;
        }
        const char* actualCodec = av1Probe.is_av1() ? "AV1" :
                                  (av1Probe.is_10bit() ? "HEVC10" : (av1Probe.is_hevc() ? "HEVC" : "H264"));
        std::printf("PASS [AV1FallbackProbe]: requested=AV1 -> actual=%s encoder=%s\n",
                    actualCodec, av1Probe.encoder_name().c_str());
    }

    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = 640;
        td.Height = 360;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        std::vector<uint32_t> blackPx(640u * 360u, 0xFF000000u);
        std::vector<uint32_t> twoLitPx(640u * 360u, 0xFF000000u);
        twoLitPx[(360u - 20u) * 640u + (640u - 16u) / 2u] = 0xFF305070u;
        twoLitPx[(360u - 20u) * 640u + (640u - 16u) / 2u + 1u] = 0xFF305070u;
        std::vector<uint32_t> taskbarLitPx(640u * 360u, 0xFF000000u);
        for (uint32_t dx = 0; dx < 4u; ++dx) {
            taskbarLitPx[(360u - 20u) * 640u + (640u - 16u) / 2u + dx] = 0xFF305070u;
        }
        std::vector<uint32_t> litPx(640u * 360u, 0xFF204060u);
        D3D11_SUBRESOURCE_DATA blackData{ blackPx.data(), 640u * 4u, 0u };
        D3D11_SUBRESOURCE_DATA twoLitData{ twoLitPx.data(), 640u * 4u, 0u };
        D3D11_SUBRESOURCE_DATA taskbarData{ taskbarLitPx.data(), 640u * 4u, 0u };
        D3D11_SUBRESOURCE_DATA litData{ litPx.data(), 640u * 4u, 0u };
        winrt::com_ptr<ID3D11Texture2D> blackTex;
        winrt::com_ptr<ID3D11Texture2D> twoLitTex;
        winrt::com_ptr<ID3D11Texture2D> taskbarTex;
        winrt::com_ptr<ID3D11Texture2D> litTex;
        GpuNonBlackProbe probe;
        if (FAILED(d3d.device->CreateTexture2D(&td, &blackData, blackTex.put())) ||
            FAILED(d3d.device->CreateTexture2D(&td, &twoLitData, twoLitTex.put())) ||
            FAILED(d3d.device->CreateTexture2D(&td, &taskbarData, taskbarTex.put())) ||
            FAILED(d3d.device->CreateTexture2D(&td, &litData, litTex.put())) ||
            probe.has_visible_content(d3d.device.get(), d3d.context.get(), blackTex.get()) ||
            probe.has_visible_content(d3d.device.get(), d3d.context.get(), twoLitTex.get()) ||
            !probe.has_visible_content(d3d.device.get(), d3d.context.get(), taskbarTex.get()) ||
            !probe.has_visible_content(d3d.device.get(), d3d.context.get(), litTex.get())) {
            std::fprintf(stderr, "FAIL [GpuNonBlackProbe]: unexpected non-black detection result\n");
            return 38;
        }
        std::printf("PASS [GpuNonBlackProbe]: black=0 twoPx=0 taskbar=1 nonblack=1\n");
    }

    if (!wins.empty()) {
        if (!test_target("AppWindow", true, nullptr, wins[0].hwnd)) return 4;
    } else {
        std::printf("WARN: no eligible app windows visible for window test\n");
    }

    QrMatrix qr;
    std::string sampleUri = "desk2xr://pair?v=1&id=0123456789abcdef0123456789abcdef&n=TestPC&p=49152&ip=192.0.2.10&otk=0123456789abcdef&c=hevc10&vdd=1";
    if (!encode_qr_byte_mode(sampleUri, qr) || qr.size < 21 || !qr.get(0, 0) || !qr.get(qr.size - 1, 0) || !qr.get(0, qr.size - 1)) {
        std::fprintf(stderr, "FAIL: QR encoder self-test failed\n");
        return 5;
    }
    std::printf("PASS [QR]: encoded %zu bytes into %dx%d matrix\n", sampleUri.size(), qr.size, qr.size);

    const auto& langs = supported_host_languages();
    for (const auto& opt : langs) {
        const HostStrings& hs = get_host_strings(opt.code);
        if (!hs.qrScanGuide || !hs.btnExit || !hs.trayLanguage) {
            std::fprintf(stderr, "FAIL [i18n]: null string for %s\n", opt.code);
            return 6;
        }
    }
    std::string autoLang = resolve_host_lang("auto");
    std::printf("PASS [i18n]: %zu languages verified, auto='%s'\n", langs.size(), autoLang.c_str());

    // Layout solver self-tests
    {
        auto findId = [](const std::vector<SolvedMonitorRect>& v, const std::string& id) -> const SolvedMonitorRect* {
            for (const auto& m : v) if (m.id == id) return &m;
            return nullptr;
        };
        auto checkNoOverlap = [](const std::vector<SolvedMonitorRect>& v) -> bool {
            for (size_t i = 0; i < v.size(); ++i) {
                for (size_t j = i + 1; j < v.size(); ++j) {
                    if (detail::rects_overlap(v[i].x, v[i].y, v[i].width, v[i].height,
                                              v[j].x, v[j].y, v[j].width, v[j].height)) {
                        return false;
                    }
                }
            }
            return true;
        };

        std::vector<SolvedMonitorRect> c1 = {
            {"DISPLAY1", "", 0, 0, 1920, 1080, true, false},
            {"VIRTUAL1", "", 0, -1080, 1920, 1080, false, true},
        };
        auto r1 = solve_connected_monitor_layout(c1);
        if (!checkNoOverlap(r1) ||
            findId(r1, "DISPLAY1")->x != 0 || findId(r1, "DISPLAY1")->y != 0 ||
            findId(r1, "VIRTUAL1")->x != 0 || findId(r1, "VIRTUAL1")->y != -1080) {
            std::fprintf(stderr, "FAIL [layout]: Case 1 vertical stack failed\n");
            return 7;
        }

        std::vector<SolvedMonitorRect> c2 = {
            {"DISPLAY1", "", 0, 0, 1920, 1080, true, false},
            {"VIRTUAL1", "", 1920, 0, 1920, 1080, false, true},
            {"VIRTUAL2", "", 0, 1080, 1920, 1080, false, true},
            {"VIRTUAL3", "", 1920, 1080, 1920, 1080, false, true},
        };
        auto r2 = solve_connected_monitor_layout(c2);
        if (!checkNoOverlap(r2) ||
            findId(r2, "VIRTUAL3")->x != 1920 || findId(r2, "VIRTUAL3")->y != 1080) {
            std::fprintf(stderr, "FAIL [layout]: Case 2 2x2 grid failed\n");
            return 7;
        }

        std::vector<SolvedMonitorRect> c3 = {
            {"DISPLAY1", "", 0, 0, 1920, 1080, true, false},
            {"VIRTUAL1", "", 1920, 0, 1920, 1080, false, true},
            {"VIRTUAL2", "", 0, -1080, 1920, 1080, false, true},
            {"VIRTUAL3", "", 5760, 0, 1920, 1080, false, true},
        };
        auto r3 = solve_connected_monitor_layout(c3);
        if (!checkNoOverlap(r3) ||
            findId(r3, "VIRTUAL3")->x != 3840 || findId(r3, "VIRTUAL3")->y != 0) {
            std::fprintf(stderr, "FAIL [layout]: Case 3 gap compaction failed (VIRTUAL3=%d,%d)\n",
                         findId(r3, "VIRTUAL3")->x, findId(r3, "VIRTUAL3")->y);
            return 7;
        }

        std::vector<SolvedMonitorRect> c4 = {
            {"DISPLAY1", "", 3840, 0, 1920, 1080, true, false},
            {"VIRTUAL1", "", 1920, 0, 1920, 1080, false, true},
        };
        auto r4 = solve_connected_monitor_layout(c4);
        if (!checkNoOverlap(r4) ||
            findId(r4, "DISPLAY1")->x != 0 || findId(r4, "DISPLAY1")->y != 0 ||
            findId(r4, "VIRTUAL1")->x != -1920 || findId(r4, "VIRTUAL1")->y != 0) {
            std::fprintf(stderr, "FAIL [layout]: Case 4 primary normalization failed\n");
            return 7;
        }
        std::printf("PASS [layout]: 4 topology solver test cases passed\n");
    }

    // TouchInjector device coverage self-test
    {
        TouchInjector ti;
        RECT virtRc{};
        RECT devDispRc{};
        bool coversVirt = false;
        if (!ti.verify_device_coverage(1, virtRc, devDispRc, coversVirt)) {
            std::fprintf(stderr, "FAIL [touch]: TouchInjector device creation failed\n");
            return 8;
        }
        std::printf("PASS [touch]: virt=(%ld,%ld,%ld,%ld) devDisp=(%ld,%ld,%ld,%ld) coversVirtual=%s\n",
                    virtRc.left, virtRc.top, virtRc.right, virtRc.bottom,
                    devDispRc.left, devDispRc.top, devDispRc.right, devDispRc.bottom,
                    coversVirt ? "true" : "false");
        if (!coversVirt) {
            std::fprintf(stderr, "FAIL [touch]: synthetic touch device displayRect does not match virtual desktop\n");
            return 8;
        }
        ti.set_force_no_feedback(true);
        if (!ti.verify_device_coverage(2, virtRc, devDispRc, coversVirt) || !coversVirt) {
            std::fprintf(stderr, "FAIL [touch]: POINTER_FEEDBACK_NONE device recreation failed\n");
            return 8;
        }
        ti.set_force_no_feedback(false);
    }

    if (!test_kdk_protocol_roundtrip() || !test_vk_to_hid_mapping() || !test_cross_monitor_mouse_projection()) {
        std::fprintf(stderr, "FAIL [kb_bridge]: KDK1/UHID/mouse-projection self-test failed\n");
        return 9;
    }
    {
        int voiceCbHits = 0;
        PcKeyboardBridgeSession::set_global_win_h_intercept(true, [&]() { ++voiceCbHits; });
        if (!PcKeyboardBridgeSession::is_global_win_h_intercept_enabled()) {
            PcKeyboardBridgeSession::shutdown_global_win_h_watcher();
            std::fprintf(stderr, "FAIL [kb_bridge]: global Win+H intercept did not enable\n");
            return 9;
        }
        PcKeyboardBridgeSession::dispatch_global_win_h_triggered();
        PcKeyboardBridgeSession::set_global_win_h_intercept(false);
        if (voiceCbHits != 1 || PcKeyboardBridgeSession::is_global_win_h_intercept_enabled()) {
            std::fprintf(stderr, "FAIL [kb_bridge]: global Win+H intercept callback/teardown failed\n");
            return 9;
        }
    }
    std::printf("PASS [kb_bridge]: KDK1, UHID HID mapping, and global Win+H intercept verified\n");

    if (!UhidAdbBridge::run_self_tests()) {
        std::fprintf(stderr, "FAIL [adb]: ADB discovery / XR serial filter / pair validation self-test failed\n");
        return 9;
    }
    std::printf("PASS [adb]: ADB discovery, XR serial filter, and pair validation verified\n");

    // Aspect-ratio adaptation & density-tier preservation self-tests
    {
        std::vector<DisplayTopologyManager::AspectCandidateMode> modes = {
            { 1280,  720, 72, DMDO_DEFAULT },
            { 1920, 1080, 72, DMDO_DEFAULT },
            { 2560, 1440, 72, DMDO_DEFAULT },
            { 1920, 1200, 72, DMDO_DEFAULT },
            { 2560, 1600, 72, DMDO_DEFAULT },
            { 1080, 1920, 72, DMDO_90 },
            { 1440, 2560, 72, DMDO_90 },
            { 1600, 1200, 72, DMDO_DEFAULT },
            { 2560, 1080, 72, DMDO_DEFAULT },
            { 3440, 1440, 72, DMDO_DEFAULT },
            { 2560,  720, 72, DMDO_DEFAULT },
            { 3200,  900, 72, DMDO_DEFAULT },
            { 3840, 1080, 72, DMDO_DEFAULT },
            { 4096, 1152, 72, DMDO_DEFAULT },
            { 3840, 2160, 72, DMDO_DEFAULT },
            { 3840, 2400, 72, DMDO_DEFAULT },
            { 2880, 2160, 72, DMDO_DEFAULT },
            { 4096, 1728, 72, DMDO_DEFAULT },
            { 2160, 3840, 72, DMDO_90 },
        };
        DisplayTopologyManager::AspectCandidateMode picked{};
        if (!DisplayTopologyManager::pick_best_aspect_mode(modes, 9.0 / 16.0, 1920LL * 1080LL, 72, picked) ||
            picked.width != 1080 || picked.height != 1920) {
            std::fprintf(stderr, "FAIL [aspect]: portrait standard tier picked %dx%d\n", picked.width, picked.height);
            return 10;
        }
        if (!DisplayTopologyManager::pick_best_aspect_mode(modes, 43.0 / 18.0, 2560LL * 1440LL, 72, picked) ||
            picked.width != 3440 || picked.height != 1440) {
            std::fprintf(stderr, "FAIL [aspect]: ultrawide QHD tier picked %dx%d\n", picked.width, picked.height);
            return 10;
        }
        if (!DisplayTopologyManager::pick_best_aspect_mode(modes, 32.0 / 9.0, 1920LL * 1080LL, 72, picked) ||
            picked.width != 2560 || picked.height != 720) {
            std::fprintf(stderr, "FAIL [aspect]: 32:9 FHD tier picked %dx%d\n", picked.width, picked.height);
            return 10;
        }
        if (!DisplayTopologyManager::pick_best_aspect_mode(modes, 32.0 / 9.0, 2560LL * 1440LL, 72, picked) ||
            picked.width != 3840 || picked.height != 1080) {
            std::fprintf(stderr, "FAIL [aspect]: 32:9 QHD tier picked %dx%d\n", picked.width, picked.height);
            return 10;
        }
        if (!DisplayTopologyManager::pick_best_aspect_mode(modes, 32.0 / 9.0, 4800000LL, 72, picked) ||
            picked.width != 4096 || picked.height != 1152) {
            std::fprintf(stderr, "FAIL [aspect]: 32:9 high tier picked %dx%d\n", picked.width, picked.height);
            return 10;
        }
        if (!DisplayTopologyManager::pick_best_aspect_mode(modes, 4096.0 / 1728.0, 3840LL * 2160LL, 72, picked) ||
            picked.width != 4096 || picked.height != 1728) {
            std::fprintf(stderr, "FAIL [aspect]: 21:9 4K tier picked %dx%d\n", picked.width, picked.height);
            return 10;
        }
        if (!DisplayTopologyManager::pick_best_aspect_mode(modes, 9.0 / 16.0, 3840LL * 2160LL, 72, picked) ||
            picked.width != 2160 || picked.height != 3840) {
            std::fprintf(stderr, "FAIL [aspect]: portrait 4K tier picked %dx%d\n", picked.width, picked.height);
            return 10;
        }
        std::printf("PASS [aspect]: density-preserving aspect mode selection verified\n");
    }

    if (!test_ccd_timing_guard_self_test()) {
        std::fprintf(stderr, "FAIL [ccd_timing_guard]: degraded refresh detector self-test failed\n");
        return 10;
    }
    std::printf("PASS [ccd_timing_guard]: degraded refresh detector verified\n");

    if (!test_jis_shift_and_toggle_guard_self_test()) {
        std::fprintf(stderr, "FAIL [jis_shift_guard]: JIS Kana Shift & toggle normalization self-test failed\n");
        return 10;
    }
    std::printf("PASS [jis_shift_guard]: JIS Kana Shift & toggle normalization verified\n");

    {
        std::vector<uint8_t> src(1600u * 1200u * 4u, 0x7Fu);
        std::vector<uint8_t> dst(1920u * 1080u * 4u, 0u);
        RECT vp{}, cap{ 0, 0, 1600, 1200 };
        if (!letterbox_bgra_frame(src.data(), 1600, 1200, 1600 * 4, dst.data(), 1920, 1080, vp) ||
            vp.left != 240 || vp.top != 0 || vp.right != 1680 || vp.bottom != 1080) {
            std::fprintf(stderr, "FAIL [sys_bridge]: letterbox viewport=(%ld,%ld,%ld,%ld)\n",
                         vp.left, vp.top, vp.right, vp.bottom);
            return 11;
        }
        float nx = 0.0f, ny = 0.0f;
        map_norm_through_letterbox_to_rect(0.5f, 0.5f, 1920, 1080, vp, cap, nx, ny);
        if (std::abs(nx - 0.5f) > 0.01f || std::abs(ny - 0.5f) > 0.01f) {
            std::fprintf(stderr, "FAIL [sys_bridge]: center mapping (%f,%f)\n", nx, ny);
            return 11;
        }
        std::printf("PASS [sys_bridge]: letterbox & reverse click mapping verified\n");
    }

    if (!test_qos_helpers()) {
        std::fprintf(stderr, "FAIL [qos]: process/thread QoS self-test failed\n");
        return 12;
    }
    std::printf("PASS [qos]: process priority & EcoQoS opt-out verified\n");

    if (!test_audio_loopback_init()) {
        std::fprintf(stderr, "FAIL [audio]: process loopback init failed\n");
        return 13;
    }
    std::printf("PASS [audio]: process loopback 48kHz stereo capture verified\n");

    if (!test_updater_self_tests()) {
        std::fprintf(stderr, "FAIL [updater]: semver/SHA-256/JSON parser self-test failed\n");
        return 14;
    }
    std::printf("PASS [updater]: semver, SHA-256, and GitHub release JSON parser verified\n");

    if (!test_logger_self_test()) {
        std::fprintf(stderr, "FAIL [logger]: logger arch detection / rotation self-test failed\n");
        return 15;
    }
    std::printf("PASS [logger]: host diagnostic logger verified (%s)\n",
                HostLogger::detect_arch_summary().c_str());

    {
        uint32_t sw = 0, sh = 0;
        compute_scaled_encode_size(3840, 2160, 2560, sw, sh);
        if (sw != 2560 || sh != 1440) {
            std::fprintf(stderr, "FAIL [scale]: 3840x2160@2560 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(1440, 2560, 2560, sw, sh);
        if (sw != 1440 || sh != 2560) {
            std::fprintf(stderr, "FAIL [scale]: 1440x2560@2560 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(2196, 1464, 2560, sw, sh);
        if (sw != 2196 || sh != 1464) {
            std::fprintf(stderr, "FAIL [scale]: 2196x1464@2560 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(4096, 1152, 2560, sw, sh);
        if (sw != 4096 || sh != 1152) {
            std::fprintf(stderr, "FAIL [scale]: 4096x1152@2560 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(3840, 1080, 2560, sw, sh);
        if (sw != 3840 || sh != 1080) {
            std::fprintf(stderr, "FAIL [scale]: 3840x1080@2560 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(3440, 1440, 2560, sw, sh);
        if (sw != 3440 || sh != 1440) {
            std::fprintf(stderr, "FAIL [scale]: 3440x1440@2560 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(5120, 1440, 2560, sw, sh);
        if (sw != 4096 || sh != 1152) {
            std::fprintf(stderr, "FAIL [scale]: 5120x1440@2560 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(3840, 2160, 4096, sw, sh);
        if (sw != 3840 || sh != 2160) {
            std::fprintf(stderr, "FAIL [scale]: 3840x2160@4096 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(3840, 2400, 4096, sw, sh);
        if (sw != 3840 || sh != 2400) {
            std::fprintf(stderr, "FAIL [scale]: 3840x2400@4096 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(4096, 1728, 4096, sw, sh);
        if (sw != 4096 || sh != 1728) {
            std::fprintf(stderr, "FAIL [scale]: 4096x1728@4096 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(5120, 1440, 4096, sw, sh);
        if (sw != 4096 || sh != 1152) {
            std::fprintf(stderr, "FAIL [scale]: 5120x1440@4096 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(1921, 1081, 0, sw, sh);
        if ((sw & 1u) != 0 || (sh & 1u) != 0) {
            std::fprintf(stderr, "FAIL [scale]: odd align %ux%u\n", sw, sh);
            return 16;
        }
        if (sizeof(KuiPacket) != 32) {
            std::fprintf(stderr, "FAIL [udp_input]: KuiPacket size %zu\n", sizeof(KuiPacket));
            return 16;
        }
        std::printf("PASS [scale+udp_input]: max_edge downscaling & KUI1 packet verified\n");
    }

    if (!test_clipboard_png_dib_roundtrip()) {
        std::fprintf(stderr, "FAIL [clipboard]: PNG <-> 32-bit DIB roundtrip or SHA-256 failed\n");
        return 17;
    }
    std::printf("PASS [clipboard]: PNG <-> 32-bit DIB roundtrip & SHA-256 verified\n");

    if (!test_touch_cursor_visibility()) {
        std::fprintf(stderr, "FAIL [cursor_vis]: TouchCursorVisibility self-test failed\n");
        return 18;
    }
    std::printf("PASS [TouchCursorVisibility]: touch cursor suppression verified\n");

    {
        std::array<uint8_t, 32> key{};
        if (!derive_input_aes256_key("test-token-123", "00112233445566778899aabbccddeeff", key)) {
            std::fprintf(stderr, "FAIL [InputCrypto]: derive_input_aes256_key failed\n");
            return 19;
        }
        InputAesGcmCipher tcpEnc, tcpDec, udpEnc, udpDec;
        if (!tcpEnc.init(key) || !tcpDec.init(key) || !udpEnc.init(key) || !udpDec.init(key)) {
            std::fprintf(stderr, "FAIL [InputCrypto]: cipher init failed\n");
            return 19;
        }
        uint8_t plain[12]{};
        uint16_t cmd = KDI_CMD_MOUSE_DOWN;
        int16_t btn = 1;
        float nx = 0.25f, ny = 0.75f;
        std::memcpy(plain + 0, &cmd, 2);
        std::memcpy(plain + 2, &btn, 2);
        std::memcpy(plain + 4, &nx, 4);
        std::memcpy(plain + 8, &ny, 4);

        KdePacket kde{};
        uint8_t decPlain[12]{};
        if (!tcpEnc.encrypt_kde(1, plain, kde) || !tcpDec.decrypt_kde(kde, decPlain) ||
            std::memcmp(plain, decPlain, 12) != 0) {
            std::fprintf(stderr, "FAIL [InputCrypto]: KDE1 round-trip failed\n");
            return 19;
        }
        if (tcpDec.decrypt_kde(kde, decPlain)) {
            std::fprintf(stderr, "FAIL [InputCrypto]: KDE1 replay accepted\n");
            return 19;
        }
        KdePacket tampered = kde;
        tampered.seq = 2;
        tampered.ciphertext[0] ^= 0x55;
        if (tcpDec.decrypt_kde(tampered, decPlain)) {
            std::fprintf(stderr, "FAIL [InputCrypto]: KDE1 tamper accepted\n");
            return 19;
        }

        KuePacket kue{};
        if (!udpEnc.encrypt_kue(0x1122334455667788ULL, 1, plain, kue) ||
            !udpDec.decrypt_kue(kue, decPlain) ||
            std::memcmp(plain, decPlain, 12) != 0) {
            std::fprintf(stderr, "FAIL [InputCrypto]: KUE1 round-trip failed\n");
            return 19;
        }
        if (udpDec.decrypt_kue(kue, decPlain)) {
            std::fprintf(stderr, "FAIL [InputCrypto]: KUE1 replay accepted\n");
            return 19;
        }
        if (!constant_time_equals("abcdef", "abcdef") ||
            constant_time_equals("abcdef", "abcdeg") ||
            constant_time_equals("abc", "abcd")) {
            std::fprintf(stderr, "FAIL [PairGuard]: constant_time_equals failed\n");
            return 19;
        }
        std::printf("PASS [InputCrypto]: KDE1 (%zuB) + KUE1 (%zuB) AES-256-GCM + replay/tamper/const-time verified | vec_kde_ct=%02x%02x%02x%02x\n",
                    sizeof(KdePacket), sizeof(KuePacket),
                    kde.ciphertext[0], kde.ciphertext[1], kde.tag[0], kde.tag[1]);

        std::array<uint8_t, 32> v2KeyFb{}, v2KeyIn{};
        if (!derive_v2_channel_aes256_key("test_token_123", "000102030405060708090a0b0c0d0e0f",
                                          D2X_DIR_C2H, D2X_CHAN_FEEDBACK, v2KeyFb) ||
            !derive_v2_channel_aes256_key("test_token_123", "000102030405060708090a0b0c0d0e0f",
                                          D2X_DIR_C2H, D2X_CHAN_INPUT, v2KeyIn) ||
            v2KeyFb == v2KeyIn) {
            std::fprintf(stderr, "FAIL [InputCryptoV2]: HKDF channel key separation failed\n");
            return 19;
        }
        V2SessionCiphers v2Enc, v2Dec;
        if (!v2Enc.init("test_token_123", "000102030405060708090a0b0c0d0e0f", D2X_DIR_C2H) ||
            !v2Dec.init("test_token_123", "000102030405060708090a0b0c0d0e0f", D2X_DIR_C2H)) {
            std::fprintf(stderr, "FAIL [InputCryptoV2]: V2SessionCiphers init failed\n");
            return 19;
        }
        D2xFeedbackPayload fbIn{ 42u, 150000u, 30u, 220u, -1500, 1u, 0u, 120u };
        std::vector<uint8_t> kde2Frame, kue2Frame, decOut;
        auto* encFb = v2Enc.channel(D2X_CHAN_FEEDBACK);
        auto* decFb = v2Dec.channel(D2X_CHAN_FEEDBACK);
        if (!encFb || !decFb ||
            !encFb->encrypt_kde2(D2X_TYPE_FEEDBACK_METRICS, 0, 1,
                                 reinterpret_cast<const uint8_t*>(&fbIn), sizeof(fbIn), kde2Frame)) {
            std::fprintf(stderr, "FAIL [InputCryptoV2]: encrypt_kde2 failed\n");
            return 19;
        }
        Kde2Header k2h{};
        std::memcpy(&k2h, kde2Frame.data(), sizeof(k2h));
        if (!decFb->decrypt_kde2(k2h, kde2Frame.data() + sizeof(k2h),
                                 kde2Frame.data() + sizeof(k2h) + k2h.payload_len, decOut) ||
            decOut.size() != sizeof(fbIn) || std::memcmp(decOut.data(), &fbIn, sizeof(fbIn)) != 0 ||
            decFb->decrypt_kde2(k2h, kde2Frame.data() + sizeof(k2h),
                                kde2Frame.data() + sizeof(k2h) + k2h.payload_len, decOut)) {
            std::fprintf(stderr, "FAIL [InputCryptoV2]: KDE2 decrypt or replay guard failed\n");
            return 19;
        }
        auto testUdpSeq = [&](uint32_t seq, bool expectOk) -> bool {
            if (!encFb->encrypt_kue2(0x9988776655443322ULL, D2X_TYPE_FEEDBACK_METRICS, 0,
                                     seq, reinterpret_cast<const uint8_t*>(&fbIn), sizeof(fbIn), kue2Frame)) {
                return false;
            }
            Kue2Header u2h{};
            std::memcpy(&u2h, kue2Frame.data(), sizeof(u2h));
            bool ok = decFb->decrypt_kue2(u2h, kue2Frame.data() + sizeof(u2h),
                                          kue2Frame.data() + sizeof(u2h) + u2h.payload_len, decOut);
            return ok == expectOk;
        };
        if (!testUdpSeq(5, true) || !testUdpSeq(1050, true) || !testUdpSeq(1048, true) ||
            !testUdpSeq(1048, false) || !testUdpSeq(26, false) || !testUdpSeq(27, true)) {
            std::fprintf(stderr, "FAIL [InputCryptoV2]: KUE2 1024-bit sliding replay window failed\n");
            return 19;
        }
        std::printf("PASS [InputCryptoV2]: HKDF-SHA256 + KDE2/KUE2 + 1024-bit replay verified | hkdf_fb=%02x%02x%02x%02x\n",
                    v2KeyFb[0], v2KeyFb[1], v2KeyFb[2], v2KeyFb[3]);
    }

    // Quick Deck modifier latch, sticky lock, Alt+Tab, & 2.5s watchdog verification
    {
        std::vector<std::pair<uint16_t, bool>> events;
        DeckModifierController deck([&](uint16_t vk, bool down) {
            events.emplace_back(vk, down);
        });
        auto t0 = std::chrono::steady_clock::now();
        deck.apply_state(D2X_MOD_CTRL, 0, t0);
        deck.on_user_input_completed();
        if (deck.held_mask() != 0 || events.size() != 2 ||
            events[0] != std::make_pair<uint16_t, bool>(VK_LCONTROL, true) ||
            events[1] != std::make_pair<uint16_t, bool>(VK_LCONTROL, false)) {
            std::fprintf(stderr, "FAIL [QuickDeckWatchdog]: 1-shot latch release failed\n");
            return 20;
        }
        events.clear();
        deck.apply_state(D2X_MOD_SHIFT, D2X_MOD_SHIFT, t0);
        deck.on_user_input_completed();
        if (deck.held_mask() != D2X_MOD_SHIFT) {
            std::fprintf(stderr, "FAIL [QuickDeckWatchdog]: sticky lock dropped early\n");
            return 20;
        }
        deck.tick_watchdog(t0 + std::chrono::milliseconds(2000));
        if (deck.held_mask() != D2X_MOD_SHIFT) {
            std::fprintf(stderr, "FAIL [QuickDeckWatchdog]: watchdog fired prematurely\n");
            return 20;
        }
        deck.tick_watchdog(t0 + std::chrono::milliseconds(2600));
        if (deck.held_mask() != 0 || events.size() != 2 ||
            events[0] != std::make_pair<uint16_t, bool>(VK_LSHIFT, true) ||
            events[1] != std::make_pair<uint16_t, bool>(VK_LSHIFT, false)) {
            std::fprintf(stderr, "FAIL [QuickDeckWatchdog]: sticky watchdog force-release failed\n");
            return 20;
        }
        events.clear();
        deck.execute_action(D2X_ACT_ALT_TAB_STEP, 0, 0, t0);
        if (!deck.is_alt_tab_held()) {
            std::fprintf(stderr, "FAIL [QuickDeckWatchdog]: Alt+Tab did not hold Alt\n");
            return 20;
        }
        deck.tick_watchdog(t0 + std::chrono::milliseconds(2450));
        if (deck.is_alt_tab_held() || events.back() != std::make_pair<uint16_t, bool>(VK_LMENU, false)) {
            std::fprintf(stderr, "FAIL [QuickDeckWatchdog]: Alt+Tab watchdog failed to release Alt\n");
            return 20;
        }
        std::printf("PASS [QuickDeckWatchdog]: 1-shot release, sticky lock, Alt+Tab, & 2.5s watchdog verified\n");
    }

    {
        int w = 0, h = 0;
        bool nonBlack = false;
        bool timeoutCachedOk = false;
        long hr = 0;
        bool ok = test_winlogon_capturer_dxgi_once(w, h, nonBlack, timeoutCachedOk, hr);
        if (!ok) {
            std::fprintf(stderr, "FAIL [WinlogonDXGI]: w=%d h=%d nonBlack=%d timeoutCachedOk=%d hr=0x%08lX\n",
                         w, h, nonBlack ? 1 : 0, timeoutCachedOk ? 1 : 0, hr);
            return 20;
        }
        std::printf("PASS [WinlogonDXGI]: DXGI captured %dx%d nonBlack=true timeoutCached=true\n", w, h);
    }

    if (!test_d2xf_bundle_and_security_self_test()) {
        std::fprintf(stderr, "FAIL [D2XF]: file clipboard bundle roundtrip or security guard failed\n");
        return 23;
    }
    std::printf("PASS [D2XF]: file clipboard D2XF staging roundtrip & path-traversal guards verified\n");

    if (!test_blackout_cursor_and_band_self_test(d3d.device.get(), d3d.context.get())) {
        std::fprintf(stderr, "FAIL [blackout]: GPU cursor composition or Band-16 WDA_EXCLUDEFROMCAPTURE failed\n");
        return 24;
    }
    std::printf("PASS [blackout]: dual-bg alpha/XOR cursor GPU composition & Band-16 WDA_EXCLUDEFROMCAPTURE verified\n");

    {
        auto xmlPaths = collect_vdd_settings_xml_paths();
        if (gdi_display_has_landscape_mode(L"\\\\.\\DISPLAY99", 99999, 99999)) {
            std::fprintf(stderr, "FAIL [vdd-xml]: bogus display returned true\n");
            return 25;
        }
        std::printf("PASS [vdd-xml]: xml_paths=%zu gdi_mode_guard verified\n", xmlPaths.size());
    }

    {
        std::wstring hidCap = find_hidden_mmdevice_endpoint_id(eCapture, L"Steam Streaming Microphone");
        std::wstring hidRen = find_hidden_mmdevice_endpoint_id(eRender, L"Steam Streaming Microphone");
        std::printf("PASS [audio-hidden]: hidden Steam mic probe cap=%s ren=%s\n",
                    hidCap.empty() ? "none" : "found",
                    hidRen.empty() ? "none" : "found");
    }

    if (!test_phase3_ost_shader_and_av1_self_test()) {
        std::fprintf(stderr, "FAIL [OstShader+AV1Parser]: GPU shader or AV1 OBU parser self-test failed\n");
        return 26;
    }

    if (!test_gamepad_watchdog_and_vigem_self_test()) {
        std::fprintf(stderr, "FAIL [GamepadViGEm]: gamepad ViGEmBus or 200ms watchdog self-test failed\n");
        return 27;
    }
    std::printf("PASS [GamepadViGEm]: Xbox 360 ViGEmBus protocol, 200ms neutral watchdog, rumble, & H2C KDE2 verified\n");

    // Tailscale CGNAT detection, WAN/Relay tier escalation, BDP gating, and full >25Mbps AIMD recovery test
    {
        if (!is_tailscale_cgnat_ip("100.64.0.1") ||
            !is_tailscale_cgnat_ip("100.100.50.25") ||
            !is_tailscale_cgnat_ip("100.127.255.254") ||
            is_tailscale_cgnat_ip("100.63.255.255") ||
            is_tailscale_cgnat_ip("100.128.0.1") ||
            is_tailscale_cgnat_ip("192.0.2.10") ||
            is_tailscale_cgnat_ip("127.0.0.1")) {
            std::fprintf(stderr, "FAIL [TailscaleABR]: is_tailscale_cgnat_ip boundary check failed\n");
            return 28;
        }

        auto simNow = std::chrono::steady_clock::now();
        StreamAbrController tsAbr(false, 45000000u, 50000000u, StreamAbrController::TIER_TAILSCALE_DIRECT, true);
        uint32_t outBr = 0;

        SocketTcpSnapshot tsLowRtt{ true, 4000u, 3500u, 65536u, 10u };
        tsAbr.evaluate_bitrate(simNow, tsLowRtt, 2.0, true, 50000000u, outBr);
        if (tsAbr.current_tier() != StreamAbrController::TIER_TAILSCALE_DIRECT || tsAbr.current_bitrate() > 45000000u) {
            std::fprintf(stderr, "FAIL [TailscaleABR]: low-RTT Tailscale tier/cap mismatch (tier=%u br=%u)\n",
                         tsAbr.current_tier(), tsAbr.current_bitrate());
            return 29;
        }

        simNow += std::chrono::milliseconds(600);
        SocketTcpSnapshot tsRelayTcp{ true, 65000u, 45000u, 65536u, 10u };
        bool relayReconf = tsAbr.evaluate_bitrate(simNow, tsRelayTcp, 2.0, true, 50000000u, outBr);
        if (!relayReconf || tsAbr.current_tier() != StreamAbrController::TIER_WAN_RELAY || tsAbr.current_bitrate() > 18000000u) {
            std::fprintf(stderr, "FAIL [TailscaleABR]: relay escalation failed (reconf=%d tier=%u br=%u)\n",
                         relayReconf ? 1 : 0, tsAbr.current_tier(), tsAbr.current_bitrate());
            return 30;
        }
        simNow += std::chrono::milliseconds(1600);
        tsAbr.evaluate_bitrate(simNow, tsLowRtt, 2.0, true, 50000000u, outBr);
        if (tsAbr.current_tier() != StreamAbrController::TIER_TAILSCALE_DIRECT) {
            std::fprintf(stderr, "FAIL [TailscaleABR]: relay -> Tailscale direct recovery failed (tier=%u)\n",
                         tsAbr.current_tier());
            return 31;
        }

        SocketTcpSnapshot bloatedTcp{ true, 10000u, 10000u, 2000000u, 10u };
        SocketTcpSnapshot clearTcp{ true, 10000u, 10000u, 32768u, 10u };
        if (!tsAbr.should_gate_pre_encode(bloatedTcp, false) ||
            tsAbr.should_gate_pre_encode(bloatedTcp, true) ||
            tsAbr.should_gate_pre_encode(clearTcp, false)) {
            std::fprintf(stderr, "FAIL [TailscaleABR]: pre-encode BDP gating check failed\n");
            return 32;
        }

        StreamAbrController lanAbr(false, 50000000u, 50000000u, StreamAbrController::TIER_LAN, false);
        SocketTcpSnapshot lanCleanTcp{ true, 3000u, 2500u, 32768u, 10u };
        D2xFeedbackPayload congFb{};
        congFb.interval_ms = 200u;
        congFb.rx_bytes_delta = 450000u;
        congFb.owd_slope_us_per_s = 60000;
        congFb.decode_queue_depth = 5u;
        for (int i = 0; i < 6; ++i) {
            simNow += std::chrono::milliseconds(600);
            lanAbr.on_client_feedback(congFb, simNow);
            lanAbr.evaluate_bitrate(simNow, lanCleanTcp, 4.0, true, 50000000u, outBr);
        }
        if (lanAbr.current_bitrate() >= 24000000u) {
            std::fprintf(stderr, "FAIL [TailscaleABR]: congestion cut insufficient (br=%u)\n", lanAbr.current_bitrate());
            return 33;
        }

        D2xFeedbackPayload cleanFb{};
        cleanFb.interval_ms = 200u;
        cleanFb.rx_bytes_delta = 1250000u;
        cleanFb.owd_slope_us_per_s = 0;
        cleanFb.decode_queue_depth = 1u;
        for (int i = 0; i < 25; ++i) {
            simNow += std::chrono::milliseconds(400);
            lanAbr.on_client_feedback(cleanFb, simNow);
            lanAbr.evaluate_bitrate(simNow, lanCleanTcp, 2.0, true, 50000000u, outBr);
        }
        if (lanAbr.current_bitrate() != 50000000u) {
            std::fprintf(stderr, "FAIL [TailscaleABR]: AIMD failed to recover to 50Mbps ceiling (br=%u)\n",
                         lanAbr.current_bitrate());
            return 34;
        }
        StreamAbrController staticLanAbr(false, 50000000u, 50000000u, StreamAbrController::TIER_LAN, false);
        SocketTcpSnapshot staticCleanTcp{ true, 5500u, 4500u, 0u, 10u };
        staticLanAbr.evaluate_bitrate(simNow, staticCleanTcp, 1.0, true, 50000000u, outBr);
        simNow += std::chrono::milliseconds(600);
        D2xFeedbackPayload staticFb{};
        staticFb.interval_ms = 200u;
        staticFb.rx_bytes_delta = 60000u;
        staticFb.owd_slope_us_per_s = 40000;
        staticFb.decode_queue_depth = 4u;
        staticLanAbr.on_client_feedback(staticFb, simNow);
        staticLanAbr.evaluate_bitrate(simNow, staticCleanTcp, 1.0, true, 50000000u, outBr);
        if (staticLanAbr.current_bitrate() < 38000000u) {
            std::fprintf(stderr, "FAIL [TailscaleABR]: static-desktop LAN ABR cliff cut bitrate to %u bps\n",
                         staticLanAbr.current_bitrate());
            return 41;
        }

        // Empty-pipe Wi-Fi radio scan jitter (rtt=31ms, inFlight=0..1.2KB, decode_queue_depth=1) must NOT collapse LAN 50Mbps
        StreamAbrController jitterLanAbr(false, 50000000u, 50000000u, StreamAbrController::TIER_LAN, false);
        SocketTcpSnapshot baseLanTcp{ true, 3100u, 2800u, 0u, 10u };
        jitterLanAbr.evaluate_bitrate(simNow, baseLanTcp, 0.06, true, 50000000u, outBr);
        D2xFeedbackPayload jitterFb{};
        jitterFb.interval_ms = 120u;
        jitterFb.rx_bytes_delta = 120000u;
        jitterFb.owd_slope_us_per_s = 45000;
        jitterFb.decode_queue_depth = 1u;
        for (int i = 0; i < 4; ++i) {
            simNow += std::chrono::milliseconds(550);
            SocketTcpSnapshot wifiScanTcp{ true, 31647u, 2800u, 1200u, 10u };
            jitterLanAbr.on_client_feedback(jitterFb, simNow);
            jitterLanAbr.evaluate_bitrate(simNow, wifiScanTcp, 0.07, true, 50000000u, outBr);
        }
        if (jitterLanAbr.current_bitrate() != 50000000u) {
            std::fprintf(stderr, "FAIL [TailscaleABR]: empty-pipe Wi-Fi jitter falsely cut LAN bitrate to %u bps\n",
                         jitterLanAbr.current_bitrate());
            return 41;
        }
        std::printf("PASS [TailscaleABR]: CGNAT detection, tier escalation, BDP gating, full 50Mbps AIMD recovery, static-desktop & Wi-Fi jitter guards verified\n");
    }

    // XrView reverse streaming components self-test
    {
        // Validate H.264 Annex-B SPS/PPS/IDR extractor (both 3-byte and 4-byte start codes)
        static constexpr uint8_t kSyntheticAu[] = {
            0x00, 0x00, 0x01, 0x67, 0x42, 0x00, 0x1F,
            0x00, 0x00, 0x00, 0x01, 0x68, 0xCE, 0x3C, 0x80,
            0x00, 0x00, 0x01, 0x65, 0x88, 0x84
        };
        std::vector<uint8_t> exSps, exPps;
        bool exIdr = false;
        extract_h264_nal_info(kSyntheticAu, sizeof(kSyntheticAu), exSps, exPps, exIdr);
        if (exSps.size() != 8u || exSps[3] != 0x01 || exSps[4] != 0x67 ||
            exPps.size() != 8u || exPps[3] != 0x01 || exPps[4] != 0x68 ||
            !exIdr) {
            std::fprintf(stderr, "FAIL [XrView]: H.264 SPS/PPS/IDR extractor failed\n");
            return 42;
        }

        // Encode synthetic BGRA frame via H.264 VideoEncoderMF -> split Annex-B -> decode via XrViewH264Decoder (NV12)
        VideoEncoderMF testEnc;
        const uint32_t vw = 640u, vh = 400u;
        if (!testEnc.init(d3d.device.get(), d3d.context.get(), vw, vh, 60u, 4000000u,
                          VideoCodecPref::H264,
                          d3d.hasAdapterLuid ? &d3d.adapterLuid : nullptr)) {
            std::fprintf(stderr, "FAIL [XrView]: H.264 VideoEncoderMF init failed\n");
            return 44;
        }
        D3D11_TEXTURE2D_DESC vtd{};
        vtd.Width = vw;
        vtd.Height = vh;
        vtd.MipLevels = 1;
        vtd.ArraySize = 1;
        vtd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        vtd.SampleDesc.Count = 1;
        vtd.Usage = D3D11_USAGE_DEFAULT;
        vtd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        std::vector<uint32_t> srcBgra(vw * vh, 0xFF000000u);
        for (uint32_t y = 80; y < 320; ++y) {
            for (uint32_t x = 160; x < 480; ++x) {
                srcBgra[y * vw + x] = 0xFF28A0E8u;
            }
        }
        D3D11_SUBRESOURCE_DATA vsub{ srcBgra.data(), vw * 4u, 0u };
        winrt::com_ptr<ID3D11Texture2D> vtex;
        if (FAILED(d3d.device->CreateTexture2D(&vtd, &vsub, vtex.put()))) {
            std::fprintf(stderr, "FAIL [XrView]: CreateTexture2D failed\n");
            return 45;
        }

        std::vector<uint8_t> encodedStream;
        for (int f = 0; f < 20; ++f) {
            if (f == 0) testEnc.force_keyframe();
            EncodedFrame ef;
            if (testEnc.encode_bgra(vtex.get(), vw, vh, static_cast<uint64_t>(f) * 16667ULL, ef) && !ef.data.empty()) {
                encodedStream.insert(encodedStream.end(), ef.data.begin(), ef.data.end());
            }
            if (encodedStream.size() > 256 && f >= 2) break;
        }
        if (encodedStream.empty()) {
            std::fprintf(stderr, "FAIL [XrView]: H.264 encoder produced 0 bytes\n");
            return 46;
        }

        XrViewAnnexBSplitter splitter;
        XrViewH264Decoder decoder;
        if (!decoder.init(vw, vh)) {
            std::fprintf(stderr, "FAIL [XrView]: H.264 MFT decoder init failed\n");
            return 47;
        }

        // Verify zero-transcode MP4 recorder end-to-end using a temp file
        wchar_t tmpDirW[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmpDirW);
        std::wstring mp4PathW = std::wstring(tmpDirW) + L"desk2xr_xrview_selftest_" +
                                std::to_wstring(GetCurrentProcessId()) + L".mp4";
        DeleteFileW(mp4PathW.c_str());
        XrViewMp4Recorder recorder;
        recorder.configure(vw, vh, 60u, 4000000u);
        recorder.start_recording(mp4PathW);

        bool decodedOk = false;
        Nv12Frame decNv12;
        uint64_t recPtsUs = 0;
        auto onAu = [&](const uint8_t* au, size_t auLen) {
            recorder.on_access_unit(au, auLen, recPtsUs, false);
            decoder.decode_access_unit(au, auLen, recPtsUs, [&](Nv12Frame& frame) {
                if (!frame.data.empty() && frame.width == vw && frame.height == vh) {
                    decodedOk = true;
                    decNv12.width = frame.width;
                    decNv12.height = frame.height;
                    decNv12.data = frame.data;
                }
            });
            recPtsUs += 16667ULL;
        };
        size_t splitAt = std::min<size_t>(encodedStream.size() / 2u, 300u);
        for (size_t off = 0; off < splitAt; off += 137u) {
            size_t chunk = std::min<size_t>(137u, splitAt - off);
            splitter.push_bytes(encodedStream.data() + off, chunk, onAu);
        }
        splitter.flush_idle(onAu, true);
        for (size_t off = splitAt; off < encodedStream.size(); off += 137u) {
            size_t chunk = std::min<size_t>(137u, encodedStream.size() - off);
            splitter.push_bytes(encodedStream.data() + off, chunk, onAu);
        }
        static constexpr uint8_t kAudTail[6] = { 0x00, 0x00, 0x00, 0x01, 0x09, 0xF0 };
        splitter.push_bytes(kAudTail, sizeof(kAudTail), onAu);
        splitter.flush_idle(onAu, true);
        recorder.stop_recording();

        // Check MP4 container header ('ftyp') and non-trivial file size
        bool mp4Ok = false;
        if (FILE* f = _wfopen(mp4PathW.c_str(), L"rb")) {
            uint8_t hdr[16]{};
            size_t rd = std::fread(hdr, 1, sizeof(hdr), f);
            std::fseek(f, 0, SEEK_END);
            long fsz = std::ftell(f);
            std::fclose(f);
            mp4Ok = (rd >= 12u && fsz > 256L && std::memcmp(hdr + 4, "ftyp", 4) == 0);
        }
        DeleteFileW(mp4PathW.c_str());
        if (!mp4Ok) {
            std::fprintf(stderr, "FAIL [XrView]: MP4 passthrough recorder output invalid\n");
            return 43;
        }

        if (!decodedOk) {
            decoder.flush_decoder([&](Nv12Frame& frame) {
                if (!frame.data.empty() && frame.width == vw && frame.height == vh) {
                    decodedOk = true;
                    decNv12.width = frame.width;
                    decNv12.height = frame.height;
                    decNv12.data = frame.data;
                }
            });
        }
        if (!decodedOk || decNv12.data.size() < static_cast<size_t>(vw) * vh + static_cast<size_t>(vw) * (vh / 2u)) {
            std::fprintf(stderr, "FAIL [XrView]: H.264 NV12 roundtrip decode failed\n");
            return 48;
        }
        std::vector<uint8_t> decBgra;
        convert_nv12_to_bgra_bt709(decNv12.data.data(), decNv12.width, decNv12.height, decBgra);
        const size_t centerOff = (static_cast<size_t>(200) * decNv12.width + 320u) * 4u;
        if (decBgra[centerOff] < 180u || decBgra[centerOff + 1u] < 120u || decBgra[centerOff + 2u] > 90u ||
            decBgra[0] > 32u || decBgra[1] > 32u || decBgra[2] > 32u) {
            std::fprintf(stderr, "FAIL [XrView]: decoded pixel mismatch center=(B=%u G=%u R=%u) corner=(B=%u G=%u R=%u)\n",
                         decBgra[centerOff], decBgra[centerOff + 1u], decBgra[centerOff + 2u],
                         decBgra[0], decBgra[1], decBgra[2]);
            return 49;
        }

        // Preview window title formatting (including [REC MM:SS]) & hidden window affinity/child verification
        const std::wstring tEmpty = format_xr_view_window_title("", 1920u, 1200u, 60u);
        const std::wstring tSingle = format_xr_view_window_title("single_app", 1920u, 1200u, 60u);
        const std::wstring tMrRec = format_xr_view_window_title("full_mr_os", 1920u, 1200u, 59u, true, 5u);
        if (tEmpty.find(L"Desk2XR - AURA Home Space") != 0 ||
            tEmpty.find(L"1920\u00D71200") == std::wstring::npos ||
            tSingle.find(L"Desk2XR - AURA Home Space") != 0 ||
            tSingle.find(L"Single App") == std::wstring::npos ||
            tSingle.find(L"1920\u00D71200") == std::wstring::npos ||
            tMrRec.find(L"[REC 00:05] ") != 0 ||
            tMrRec.find(L"3D MR") == std::wstring::npos ||
            tMrRec.find(L"59 fps") == std::wstring::npos) {
            std::fprintf(stderr, "FAIL [XrView]: format_xr_view_window_title mismatch\n");
            return 52;
        }

        // Verify dynamic AURA-to-Host UI language normalization and localized strings
        if (normalize_xr_view_lang("en-US", "ja") != "en" ||
            normalize_xr_view_lang("ja-JP", "en") != "ja" ||
            normalize_xr_view_lang("zh-Hant-TW", "en") != "zh-TW" ||
            normalize_xr_view_lang("ko-KR", "ja") != "ko" ||
            normalize_xr_view_lang("", "en") != "en" ||
            std::wcscmp(get_xr_view_ui_strings("en").recStart, L"Record (F9)") != 0 ||
            std::wcscmp(get_xr_view_ui_strings("ja").chAuraApp, L"AURA \u30A2\u30D7\u30EA\u97F3") != 0) {
            std::fprintf(stderr, "FAIL [XrView]: language normalization or string table mismatch\n");
            return 53;
        }

        XrViewWindow testWin;
        if (!testWin.start([]() {}, false, "", true, true, false, nullptr, nullptr, {}, "en")) {
            std::fprintf(stderr, "FAIL [XrView]: XrViewWindow hidden creation failed\n");
            return 50;
        }
        const bool langInitOk = (testWin.ui_language() == "en");
        testWin.set_ui_language("ja-JP");
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        const bool langSwitchOk = (testWin.ui_language() == "ja");
        const bool hasChild = testWin.has_video_child();
        const DWORD affInit = testWin.current_affinity();
        const bool initTopmost = testWin.is_always_on_top();
        const bool initFull = testWin.is_fullscreen();
        testWin.set_exclude_from_capture(false);
        testWin.present_nv12_frame(decNv12);
        testWin.stop();
        if (!hasChild || affInit == XrViewWindow::kWdaNone || !initTopmost || initFull || !langInitOk || !langSwitchOk) {
            std::fprintf(stderr, "FAIL [XrView]: unexpected window state (child=%d aff=0x%lX top=%d full=%d langInit=%d langSwitch=%d)\n",
                         hasChild ? 1 : 0, static_cast<unsigned long>(affInit), initTopmost ? 1 : 0, initFull ? 1 : 0,
                         langInitOk ? 1 : 0, langSwitchOk ? 1 : 0);
            return 51;
        }

        std::printf("PASS [XrView]: SPS/PPS/IDR parser, NV12 H.264 decode (%ux%u, hw=%d), MP4 passthrough recorder, and preview window verified\n",
                    decNv12.width, decNv12.height, decoder.is_hardware() ? 1 : 0);
    }

    // XrMediaHub (P0..P5) comprehensive verification:
    //   ClockMapper, GopCache, SinkRunner overflow IDR recovery, AudioMixerCore,
    //   MpegTsMuxer (188B/AUD/CRC/ADTS), MF AAC + 2-track MP4 readback,
    //   Loopback Media Hub HTTP security + endpoints, WIC JPEG, Spout2 cross-device handle,
    //   DPAPI round-trip, and RTMP 1.0 publisher against an embedded mock ingest server.
    {
        // 1. ClockMapper jitter rejection + monotonic output
        ClockMapper cm;
        const int64_t t0 = cm.map_video_pts(100000ULL, 5000000LL);
        const int64_t t1 = cm.map_video_pts(116667ULL, 5080000LL); // +63ms Wi-Fi spike
        if (t1 <= t0 || (t1 - t0) > 25000LL) {
            std::fprintf(stderr, "FAIL [XrMediaHub]: ClockMapper failed to reject arrival jitter (dt=%lld)\n",
                         static_cast<long long>(t1 - t0));
            return 60;
        }

        // 2. AudioMixerCore: 20ms gapless output, 3-channel separation, per-channel gain/mute, meters & mic suppression
        AudioMixerCore mixer;
        if (!mixer.channel_muted(kAudioChPcAudio) || mixer.channel_muted(kAudioChAuraApp) || mixer.channel_muted(kAudioChAuraMic)) {
            std::fprintf(stderr, "FAIL [XrMediaHub]: AudioMixerCore default mute flags not echo-safe\n");
            return 61;
        }
        mixer.set_av_offset_ms(0);
        std::vector<int16_t> tone(960u, 8000);
        for (int i = 0; i < 4; ++i) {
            mixer.push_legacy_mic_mono(tone.data(), tone.size(), 1000000LL + i * 20000LL);
        }
        AudioBlock blkLegacy{};
        mixer.pop_mixed_20ms(1080000LL, blkLegacy);
        if (!blkLegacy.has_signal) {
            std::fprintf(stderr, "FAIL [XrMediaHub]: AudioMixerCore did not output legacy mic signal\n");
            return 61;
        }
        // Push unified audio with mic bit (0x0002) -> legacy mic must be suppressed
        std::vector<int16_t> silenceStereo(960u * 2u, 0);
        mixer.push_aura_unified_pcm(silenceStereo.data(), 960u, 2u, 0x0003u, 1100000LL);
        if (!mixer.unified_has_recent_mic(1150000LL)) {
            std::fprintf(stderr, "FAIL [XrMediaHub]: AudioMixerCore failed to track unified mic suppression\n");
            return 62;
        }
        // True 3-channel separation: App(0x0001 stereo), Mic(0x0002 mono), PC loopback(stereo, muted by default)
        {
            AudioMixerCore m3;
            m3.set_av_offset_ms(0);
            std::vector<int16_t> appTone(960u * 2u, 6000);
            std::vector<int16_t> micTone(960u, 4000);
            std::vector<int16_t> pcTone(960u * 2u, 10000);
            for (int i = 0; i < 5; ++i) {
                const int64_t ts = 2000000LL + i * 20000LL;
                m3.push_aura_unified_pcm(appTone.data(), 960u, 2u, 0x0001u, ts);
                m3.push_aura_unified_pcm(micTone.data(), 960u, 1u, 0x0002u, ts);
                m3.push_pc_loopback_stereo(pcTone.data(), 960u, ts);
            }
            AudioBlock bOut{};
            m3.pop_mixed_20ms(2100000LL, bOut); // PC muted by default -> ~6000+4000 = ~10000
            auto snap1 = m3.snapshot();
            const int peakDefault = std::abs(static_cast<int>(bOut.pcm[100]));
            if (peakDefault < 9000 || peakDefault > 11000 ||
                snap1.ch[kAudioChAuraApp].meter <= 0.4f ||
                snap1.ch[kAudioChAuraMic].meter <= 0.4f ||
                snap1.ch[kAudioChPcAudio].meter <= 0.4f ||
                !snap1.ch[kAudioChPcAudio].muted) {
                std::fprintf(stderr, "FAIL [XrMediaHub]: 3-ch default mix/meter mismatch (peak=%d mApp=%.2f mMic=%.2f mPc=%.2f)\n",
                             peakDefault, snap1.ch[kAudioChAuraApp].meter,
                             snap1.ch[kAudioChAuraMic].meter, snap1.ch[kAudioChPcAudio].meter);
                return 62;
            }
            // Scale App to 200%, mute Mic -> ~12000
            m3.set_channel_volume(kAudioChAuraApp, 200);
            m3.set_channel_muted(kAudioChAuraMic, true);
            m3.pop_mixed_20ms(2120000LL, bOut);
            const int peakBoost = std::abs(static_cast<int>(bOut.pcm[100]));
            if (peakBoost < 11000 || peakBoost > 13000) {
                std::fprintf(stderr, "FAIL [XrMediaHub]: 3-ch 200%% boost mismatch (peak=%d)\n", peakBoost);
                return 62;
            }
            // Zero App -> silence (PC still muted, Mic muted)
            m3.set_channel_volume(kAudioChAuraApp, 0);
            m3.pop_mixed_20ms(2140000LL, bOut);
            if (std::abs(static_cast<int>(bOut.pcm[100])) > 10) {
                std::fprintf(stderr, "FAIL [XrMediaHub]: 3-ch 0%% silence failed (val=%d)\n", static_cast<int>(bOut.pcm[100]));
                return 62;
            }
        }

        // 3. MpegTsMuxer: 188B sync byte 0x47, AUD NAL, PAT/PMT, ADTS AAC
        MpegTsMuxer mux;
        std::vector<uint8_t> tsOut;
        static constexpr uint8_t kSpsSample[] = { 0x00, 0x00, 0x00, 0x01, 0x67, 0x64, 0x00, 0x32 };
        static constexpr uint8_t kPpsSample[] = { 0x00, 0x00, 0x00, 0x01, 0x68, 0xEE, 0x3C, 0x80 };
        static constexpr uint8_t kIdrSample[] = { 0x00, 0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x21, 0xA0 };
        std::vector<uint8_t> spsV(kSpsSample, kSpsSample + sizeof(kSpsSample));
        std::vector<uint8_t> ppsV(kPpsSample, kPpsSample + sizeof(kPpsSample));
        mux.mux_video_au(kIdrSample, sizeof(kIdrSample), spsV, ppsV, 1000000LL, true, tsOut);
        AacFrame dummyAac;
        dummyAac.raw_block = std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{ 0x21, 0x10, 0x04, 0x60 });
        dummyAac.asc = { 0x11, 0x90 };
        dummyAac.host_us = 1000000LL;
        mux.mux_aac_frame(dummyAac, tsOut);
        if (tsOut.empty() || (tsOut.size() % 188u) != 0u || tsOut[0] != 0x47u || tsOut[188] != 0x47u) {
            std::fprintf(stderr, "FAIL [XrMediaHub]: MpegTsMuxer framing invalid (size=%zu)\n", tsOut.size());
            return 63;
        }
        bool foundAud = false;
        for (size_t i = 0; i + 6u <= tsOut.size(); ++i) {
            if (tsOut[i] == 0x00 && tsOut[i + 1] == 0x00 && tsOut[i + 2] == 0x00 &&
                tsOut[i + 3] == 0x01 && tsOut[i + 4] == 0x09 && tsOut[i + 5] == 0xF0) {
                foundAud = true;
                break;
            }
        }
        if (!foundAud) {
            std::fprintf(stderr, "FAIL [XrMediaHub]: MpegTsMuxer did not insert H.264 AUD NAL\n");
            return 64;
        }

        // 4. SinkRunner overflow IDR recovery & NextIdr start policy
        {
            struct CountingSink : public IMediaSink {
                std::atomic<int> keys{ 0 };
                std::atomic<int> deltas{ 0 };
                uint8_t needs() const override { return IMediaSink::Encoded; }
                StartPolicy start_policy() const override { return StartPolicy::NextIdr; }
                void on_reset(const StreamParams&) override {}
                void on_video(const EncodedVideo& au) override {
                    if (au.is_key) ++keys; else ++deltas;
                }
            };
            XrMediaHubCore hub;
            auto cs = std::make_shared<CountingSink>();
            auto h = hub.attach(cs, SinkQueuePolicy{ 4u, 2u, 8u });
            EncodedVideo pAu;
            pAu.annexb = std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{ 0, 0, 0, 1, 0x41, 0x9A });
            pAu.is_key = false;
            pAu.gen = 1u;
            hub.publish_video(pAu); // Must be dropped (NextIdr)
            EncodedVideo kAu = pAu;
            kAu.is_key = true;
            hub.publish_video(kAu); // Must be accepted
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            h.reset();
            if (cs->keys.load() != 1 || cs->deltas.load() != 0) {
                std::fprintf(stderr, "FAIL [XrMediaHub]: NextIdr policy mismatch (keys=%d deltas=%d)\n",
                             cs->keys.load(), cs->deltas.load());
                return 65;
            }
        }

        // 5. MF AAC encoder + 2-track MP4 readback check
        {
            XrMfAacEncoder aacEnc;
            if (!aacEnc.init(48000u, 2u, 160000u)) {
                std::fprintf(stderr, "FAIL [XrMediaHub]: XrMfAacEncoder init failed\n");
                return 66;
            }
            std::vector<AacFrame> aacFrames;
            for (int b = 0; b < 8; ++b) {
                AudioBlock ab;
                ab.host_us = b * 20000LL;
                for (size_t i = 0; i < AudioBlock::kFramesPerBlock; ++i) {
                    const int16_t s = static_cast<int16_t>(std::sin((b * 960 + i) * 0.05) * 8000.0);
                    ab.pcm[i * 2u] = s;
                    ab.pcm[i * 2u + 1u] = s;
                }
                aacEnc.encode_block(ab, [&](const AacFrame& af) { aacFrames.push_back(af); });
            }
            if (aacFrames.empty() || aacEnc.user_data_blob().empty()) {
                std::fprintf(stderr, "FAIL [XrMediaHub]: XrMfAacEncoder produced no frames or user data\n");
                return 67;
            }

            // Produce tiny H.264 stream (reuse VideoEncoderMF software H.264)
            static constexpr uint32_t mw = 320u, mh = 240u;
            std::vector<uint8_t> synthBgra(static_cast<size_t>(mw) * mh * 4u, 40u);
            D3D11_TEXTURE2D_DESC td{};
            td.Width = mw; td.Height = mh; td.MipLevels = 1; td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA sd{ synthBgra.data(), mw * 4u, 0 };
            winrt::com_ptr<ID3D11Device> d3d;
            winrt::com_ptr<ID3D11DeviceContext> ctx;
            D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
            if (SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                            D3D11_CREATE_DEVICE_BGRA_SUPPORT, &fl, 1, D3D11_SDK_VERSION,
                                            d3d.put(), nullptr, ctx.put())) && d3d && ctx) {
                winrt::com_ptr<ID3D11Texture2D> tex;
                VideoEncoderMF enc;
                if (SUCCEEDED(d3d->CreateTexture2D(&td, &sd, tex.put())) &&
                    enc.init(d3d.get(), ctx.get(), mw, mh, 30u, 1500000u, VideoCodecPref::H264, nullptr, 0, true)) {
                    wchar_t tdW[MAX_PATH]{};
                    GetTempPathW(MAX_PATH, tdW);
                    std::wstring avMp4 = std::wstring(tdW) + L"desk2xr_av_selftest_" +
                                         std::to_wstring(GetCurrentProcessId()) + L".mp4";
                    DeleteFileW(avMp4.c_str());
                    std::vector<EncodedFrame> encFrames;
                    for (int fi = 0; fi < 12; ++fi) {
                        EncodedFrame ef;
                        if (enc.encode_bgra(tex.get(), mw, mh, static_cast<uint64_t>(fi) * 33333ULL, ef)) {
                            encFrames.push_back(std::move(ef));
                        }
                    }
                    // Ensure at least two IDR keyframes exist so Fmp4Muxer flushes a completed GOP fragment
                    // before simulate_crash_close_for_test().
                    if (!encFrames.empty() && encFrames.front().is_keyframe) {
                        int keyCnt = 0;
                        for (const auto& ef : encFrames) if (ef.is_keyframe) ++keyCnt;
                        if (keyCnt < 2) {
                            EncodedFrame dupKey = encFrames.front();
                            dupKey.pts_us = static_cast<uint64_t>(encFrames.size()) * 33333ULL;
                            encFrames.push_back(dupKey);
                            EncodedFrame tailP = encFrames.back();
                            tailP.pts_us += 33333ULL;
                            encFrames.push_back(tailP);
                        }
                    }

                    auto checkMp4 = [](const std::wstring& pathW, bool& outVid, bool& outAud, int& outVidSamples) {
                        outVid = false;
                        outAud = false;
                        outVidSamples = 0;
                        winrt::com_ptr<IMFSourceReader> sr;
                        if (SUCCEEDED(MFCreateSourceReaderFromURL(pathW.c_str(), nullptr, sr.put())) && sr) {
                            DWORD vidIdx = 0xFFFFFFFFu;
                            for (DWORD si = 0; si < 4; ++si) {
                                winrt::com_ptr<IMFMediaType> mt;
                                if (FAILED(sr->GetNativeMediaType(si, 0, mt.put())) || !mt) break;
                                GUID maj{};
                                if (SUCCEEDED(mt->GetGUID(MF_MT_MAJOR_TYPE, &maj))) {
                                    if (maj == MFMediaType_Video) {
                                        outVid = true;
                                        if (vidIdx == 0xFFFFFFFFu) vidIdx = si;
                                    }
                                    if (maj == MFMediaType_Audio) outAud = true;
                                }
                            }
                            if (vidIdx != 0xFFFFFFFFu) {
                                for (int s = 0; s < 4; ++s) {
                                    DWORD flags = 0;
                                    LONGLONG ts = 0;
                                    winrt::com_ptr<IMFSample> samp;
                                    if (FAILED(sr->ReadSample(vidIdx, 0, nullptr, &flags, &ts, samp.put()))) break;
                                    if (samp) ++outVidSamples;
                                    if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0) break;
                                }
                            }
                        }
                    };

                    // 5a. Normal Finalize() 2-track fMP4 verification
                    XrViewMp4Recorder rec;
                    rec.configure(mw, mh, 30u, 1500000u);
                    rec.set_aac_user_data(aacEnc.user_data_blob(), 48000u, 2u, aacEnc.bitrate_bps());
                    rec.start_recording(avMp4);
                    for (const auto& ef : encFrames) {
                        rec.on_access_unit(ef.data.data(), ef.data.size(), ef.pts_us, ef.is_keyframe);
                    }
                    for (const auto& af : aacFrames) {
                        rec.on_aac_frame(af);
                    }
                    const bool isFmp4 = rec.using_fragmented_mp4();
                    rec.stop_recording();

                    bool hasVid = false, hasAud = false;
                    int vidSamples = 0;
                    checkMp4(avMp4, hasVid, hasAud, vidSamples);
                    DeleteFileW(avMp4.c_str());
                    if (!hasVid || !hasAud || vidSamples < 1) {
                        std::fprintf(stderr, "FAIL [XrMediaHub]: 2-track MP4 check failed (fmp4=%d vid=%d aud=%d samples=%d)\n",
                                     isFmp4 ? 1 : 0, hasVid ? 1 : 0, hasAud ? 1 : 0, vidSamples);
                        return 68;
                    }

                    // 5b. Crash-resilient fMP4 verification (no Finalize())
                    if (isFmp4) {
                        std::wstring crashMp4 = std::wstring(tdW) + L"desk2xr_av_crash_selftest_" +
                                                std::to_wstring(GetCurrentProcessId()) + L".mp4";
                        DeleteFileW(crashMp4.c_str());
                        XrViewMp4Recorder crashRec;
                        crashRec.configure(mw, mh, 30u, 1500000u);
                        crashRec.set_aac_user_data(aacEnc.user_data_blob(), 48000u, 2u, aacEnc.bitrate_bps());
                        crashRec.start_recording(crashMp4);
                        for (size_t i = 0; i < encFrames.size(); ++i) {
                            const auto& ef = encFrames[i];
                            crashRec.on_access_unit(ef.data.data(), ef.data.size(), ef.pts_us, ef.is_keyframe);
                            if (i < aacFrames.size()) crashRec.on_aac_frame(aacFrames[i]);
                        }
                        crashRec.simulate_crash_close_for_test();

                        bool cVid = false, cAud = false;
                        int cSamples = 0;
                        checkMp4(crashMp4, cVid, cAud, cSamples);
                        DeleteFileW(crashMp4.c_str());
                        if (!cVid || !cAud || cSamples < 1) {
                            std::fprintf(stderr, "FAIL [XrMediaHub]: crash-simulated fMP4 unplayable (vid=%d aud=%d samples=%d)\n",
                                         cVid ? 1 : 0, cAud ? 1 : 0, cSamples);
                            return 68;
                        }
                    }
                }
            }
            aacEnc.shutdown();
        }

        // 6. WIC JPEG encoding check
        {
            Nv12Frame nf;
            nf.width = 160u; nf.height = 120u;
            nf.data.assign(160u * 120u * 3u / 2u, 128u);
            std::vector<uint8_t> jpg;
            if (!encode_nv12_to_jpeg_wic(nf, 128u, 80, jpg) || jpg.size() < 128u ||
                jpg[0] != 0xFFu || jpg[1] != 0xD8u || jpg[jpg.size() - 2] != 0xFFu || jpg.back() != 0xD9u) {
                std::fprintf(stderr, "FAIL [XrMediaHub]: WIC JPEG encode failed (sz=%zu)\n", jpg.size());
                return 69;
            }
        }

        // 7. Loopback Media Hub HTTP security (401 / 421 / 403 / 200 status + WAV)
        {
            XrMediaHubController hubCtrl;
            XrMediaHubController::HubCallbacks cbs;
            cbs.getMediaToken = []() { return std::string("mediatesttok123456"); };
            cbs.isPairedToken = [](const std::string& t) { return t == "pairedtok999999"; };
            hubCtrl.configure_callbacks(std::move(cbs));
            if (!hubCtrl.start_media_http_server(0u, false)) {
                std::fprintf(stderr, "FAIL [XrMediaHub]: failed to bind ephemeral loopback port\n");
                return 70;
            }
            const uint16_t mport = hubCtrl.media_port();
            auto httpGet = [&](const std::string& reqStr, bool readMore = false) -> std::string {
                SOCKET cs = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
                if (cs == INVALID_SOCKET) return {};
                sockaddr_in sa{};
                sa.sin_family = AF_INET;
                sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                sa.sin_port = htons(mport);
                if (connect(cs, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) != 0) {
                    closesocket(cs);
                    return {};
                }
                send_all(cs, reqStr.data(), reqStr.size());
                char buf[4096]{};
                std::string resp;
                DWORD rto = 500u;
                setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&rto), sizeof(rto));
                for (int tries = 0; tries < (readMore ? 6 : 2); ++tries) {
                    int n = recv(cs, buf, sizeof(buf), 0);
                    if (n <= 0) break;
                    resp.append(buf, static_cast<size_t>(n));
                    if (!readMore && resp.find("\r\n\r\n") != std::string::npos) break;
                    if (readMore && resp.find("RIFF") != std::string::npos) break;
                }
                closesocket(cs);
                return resp;
            };
            const std::string hostH = "127.0.0.1:" + std::to_string(mport);
            const std::string r421 = httpGet("GET /api/xr_view/status HTTP/1.1\r\nHost: evil.example\r\n\r\n");
            const std::string r403 = httpGet("GET /api/xr_view/status HTTP/1.1\r\nHost: " + hostH + "\r\nOrigin: https://evil.example\r\n\r\n");
            const std::string r403s = httpGet("GET /api/xr_view/status HTTP/1.1\r\nHost: " + hostH + "\r\nSec-Fetch-Site: cross-site\r\n\r\n");
            const std::string r200 = httpGet("GET /api/xr_view/status HTTP/1.1\r\nHost: " + hostH + "\r\n\r\n", true);
            const std::string rWav = httpGet("GET /api/xr_view/audio.wav?rate=16000 HTTP/1.1\r\nHost: " + hostH + "\r\n\r\n", true);

            // 7b. Built-in MCP server E2E check against ephemeral loopback hub
            desk2xr_mcp::McpServer mcp(DESK2XR_HOST_VERSION, mport);
            const std::string mInit = mcp.handle_message("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2024-11-05\"}}");
            const std::string mList = mcp.handle_message("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}");
            const std::string mStatus = mcp.handle_message("{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"desk2xr_xr_view_status\",\"arguments\":{}}}");
            const std::string mAudio = mcp.handle_message("{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"desk2xr_xr_view_audio_clip\",\"arguments\":{\"duration_ms\":500,\"sample_rate\":16000}}}");
            // Cleanup temp wav emitted by MCP audio_clip self-test
            {
                size_t wp = mAudio.find("Desk2XR_mcp_clip_");
                if (wp != std::string::npos) {
                    size_t we = mAudio.find(".wav", wp);
                    if (we != std::string::npos) {
                        std::string fname = mAudio.substr(wp, (we + 4) - wp);
                        wchar_t tdW[MAX_PATH]{};
                        GetTempPathW(MAX_PATH, tdW);
                        DeleteFileW((std::wstring(tdW) + utf8_to_wide(fname)).c_str());
                    }
                }
            }
            const bool mcpInitOk = (mInit.find("desk2xr-xr-view") != std::string::npos);
            const bool mcpListOk = (mList.find("desk2xr_xr_view_snapshot") != std::string::npos);
            const bool mcpStatusOk = (mStatus.find("\\\"media_port\\\"") != std::string::npos);
            const bool mcpAudioOk = (mAudio.find("\"mimeType\":\"audio/wav\"") != std::string::npos);
            const bool mcpOk = mcpInitOk && mcpListOk && mcpStatusOk && mcpAudioOk;

            hubCtrl.stop_media_http_server();
            if (!mcpOk ||
                r421.find("421 ") == std::string::npos ||
                r403.find("403 ") == std::string::npos ||
                r403s.find("403 ") == std::string::npos ||
                r200.find("200 OK") == std::string::npos ||
                r200.find("\"vcam_active\":") == std::string::npos ||
                r200.find("\"ui_lang\":") == std::string::npos ||
                r200.find("\"media_port\":") == std::string::npos ||
                rWav.find("200 OK") == std::string::npos ||
                rWav.find("RIFF") == std::string::npos) {
                std::fprintf(stderr, "FAIL [XrMediaHub]: HTTP/MCP check failed (mcp=%d[i=%d l=%d s=%d a=%d] 421=%d 403=%d 403s=%d 200=%d wav=%d)\n",
                             mcpOk ? 1 : 0, mcpInitOk ? 1 : 0, mcpListOk ? 1 : 0, mcpStatusOk ? 1 : 0, mcpAudioOk ? 1 : 0,
                             r421.find("421 ") != std::string::npos ? 1 : 0,
                             r403.find("403 ") != std::string::npos ? 1 : 0,
                             r403s.find("403 ") != std::string::npos ? 1 : 0,
                             (r200.find("200 OK") != std::string::npos && r200.find("\"media_port\":") != std::string::npos) ? 1 : 0,
                             (rWav.find("200 OK") != std::string::npos && rWav.find("RIFF") != std::string::npos) ? 1 : 0);
                return 71;
            }
        }

        // 8. Spout2 DX11 shared texture cross-device OpenSharedResource test
        {
            Spout2SenderWin spout;
            if (spout.start("Desk2XR SelfTest Spout")) {
                Nv12Frame nf;
                nf.width = 160u; nf.height = 120u;
                nf.data.assign(160u * 120u * 3u / 2u, 128u);
                const bool sentOk = spout.send_nv12(nf);
                HANDLE sh = spout.current_share_handle();
                bool openedOk = false;
                if (sentOk && sh) {
                    winrt::com_ptr<ID3D11Device> dev2;
                    winrt::com_ptr<ID3D11DeviceContext> ctx2;
                    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
                    if (SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                                    D3D11_CREATE_DEVICE_BGRA_SUPPORT, &fl, 1, D3D11_SDK_VERSION,
                                                    dev2.put(), nullptr, ctx2.put())) && dev2) {
                        winrt::com_ptr<ID3D11Texture2D> sharedTex2;
                        if (SUCCEEDED(dev2->OpenSharedResource(sh, IID_PPV_ARGS(sharedTex2.put()))) && sharedTex2) {
                            D3D11_TEXTURE2D_DESC d2{};
                            sharedTex2->GetDesc(&d2);
                            openedOk = (d2.Width == 160u && d2.Height == 120u &&
                                        d2.Format == DXGI_FORMAT_B8G8R8A8_UNORM);
                        }
                    }
                }
                spout.stop();
                if (!sentOk || !openedOk) {
                    std::fprintf(stderr, "FAIL [XrMediaHub]: Spout2 cross-device shared texture check failed\n");
                    return 72;
                }
            }
        }

        // 9. Virtual Camera SHM writer + desk2xr-vcam.dll COM MediaSource ReadSample verification
        {
            wchar_t exeBuf[MAX_PATH]{};
            DWORD en = GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
            std::wstring dllPath(exeBuf, en);
            const size_t sl = dllPath.find_last_of(L"\\/");
            dllPath = (sl != std::wstring::npos ? dllPath.substr(0, sl + 1) : L"") + L"desk2xr-vcam.dll";

            bool globalAlreadyLive = false;
            if (HANDLE hg = OpenFileMappingW(FILE_MAP_READ, FALSE, kVcamShmGlobalName)) {
                if (const auto* lh = static_cast<const Desk2XRVcamShmLayout*>(MapViewOfFile(hg, FILE_MAP_READ, 0, 0, sizeof(Desk2XRVcamShmHeader)))) {
                    const int64_t ageMs = vcam_now_ms() - (lh->header.lastWriteQpcUs / 1000LL);
                    globalAlreadyLive = (lh->header.active != 0 && ageMs >= -3000 && ageMs <= 2000);
                    UnmapViewOfFile(lh);
                }
                CloseHandle(hg);
            }

            VcamShmWriter writer;
            std::vector<uint8_t> src1200;
            if (!globalAlreadyLive) {
                if (!writer.open(true)) {
                    std::fprintf(stderr, "FAIL [XrMediaHub]: VcamShmWriter open failed\n");
                    return 73;
                }
                // Write a bright 1920x1200 (16:10) NV12 frame -> must letterbox to 1920x1080 with Y=16 side bars
                src1200.assign(1920u * 1200u * 3u / 2u, 128u);
                std::memset(src1200.data(), 200, 1920u * 1200u);
                writer.set_active(false);
            }

            HMODULE hVcam = LoadLibraryW(dllPath.c_str());
            if (!hVcam) {
                std::fprintf(stderr, "FAIL [XrMediaHub]: LoadLibraryW(%ls) failed err=%lu\n", dllPath.c_str(), GetLastError());
                return 74;
            }
            using DllGetClassObjectFn = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**);
            auto pGetCls = reinterpret_cast<DllGetClassObjectFn>(GetProcAddress(hVcam, "DllGetClassObject"));
            winrt::com_ptr<IClassFactory> factory;
            winrt::com_ptr<IMFActivate> act;
            winrt::com_ptr<IMFMediaSource> src;
            winrt::com_ptr<IMFSourceReader> sr;
            bool vcamOk = false;
            int standbyY = -1, liveCenterY = -1, liveBarY = -1;
            if (pGetCls &&
                SUCCEEDED(pGetCls(kDesk2XRVcamClsid, IID_PPV_ARGS(factory.put()))) && factory &&
                SUCCEEDED(factory->CreateInstance(nullptr, IID_PPV_ARGS(act.put()))) && act &&
                SUCCEEDED(act->ActivateObject(IID_PPV_ARGS(src.put()))) && src &&
                SUCCEEDED(MFCreateSourceReaderFromMediaSource(src.get(), nullptr, sr.put())) && sr) {
                auto sampleCenterAndBar = [&](int& outCenterY, int& outLeftBarY) -> bool {
                    DWORD streamIdx = 0, flags = 0;
                    LONGLONG ts = 0;
                    winrt::com_ptr<IMFSample> samp;
                    if (FAILED(sr->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &streamIdx, &flags, &ts, samp.put())) || !samp) {
                        return false;
                    }
                    winrt::com_ptr<IMFMediaBuffer> buf;
                    if (FAILED(samp->ConvertToContiguousBuffer(buf.put())) || !buf) return false;
                    BYTE* p = nullptr;
                    DWORD cur = 0;
                    if (FAILED(buf->Lock(&p, nullptr, &cur)) || !p || cur < 1920u * 1080u) {
                        if (p) buf->Unlock();
                        return false;
                    }
                    outCenterY = p[540u * 1920u + 960u];
                    outLeftBarY = p[540u * 1920u + 16u];
                    buf->Unlock();
                    return true;
                };
                int dummyBar = 0;
                const bool s1 = sampleCenterAndBar(standbyY, dummyBar);
                if (globalAlreadyLive) {
                    // Don't overwrite the user's live AURA stream; just verify real frame readback succeeded
                    vcamOk = s1 && standbyY >= 0;
                } else {
                    writer.write_nv12_letterboxed(src1200.data(), 1920u, 1200u);
                    const bool s2 = sampleCenterAndBar(liveCenterY, liveBarY);
                    vcamOk = s1 && s2 && liveCenterY >= 190 && liveBarY <= 24;
                }
            }
            sr = nullptr;
            if (src) src->Shutdown();
            src = nullptr;
            if (act) act->ShutdownObject();
            act = nullptr;
            factory = nullptr;
            FreeLibrary(hVcam);
            writer.close();
            if (!vcamOk) {
                std::fprintf(stderr, "FAIL [XrMediaHub]: virtual camera COM DLL readback failed (standbyY=%d liveCenterY=%d liveBarY=%d)\n",
                             standbyY, liveCenterY, liveBarY);
                return 74;
            }
        }

        std::printf("PASS [XrMediaHub]: ClockMapper, AudioMixer (echo-safe default), MPEG-TS, NextIdr, 2-track MP4, WIC JPEG, token-free Loopback HTTP (421/403/200), Spout2, and VirtualCamera COM DLL verified\n");
    }

    // Display visibility safety failsafe state machine verification
    {
        DisplayVisibilitySafetyEvaluator ev;
        DisplayStreamHealthSnapshot idleSnap{};
        // 1. Initial AR-Only connect grace (18s): must not trip at 17.9s, must trip at 18.0s if no stream ever displayed
        if (ev.evaluate(true, idleSnap, 1000) != nullptr ||
            ev.evaluate(true, idleSnap, 18900) != nullptr) {
            std::fprintf(stderr, "FAIL [DisplaySafetyWatchdog]: premature trip during initial grace\n");
            return 53;
        }
        const char* rInit = ev.evaluate(true, idleSnap, 19000);
        if (!rInit || std::strcmp(rInit, "initial_monitor_stream_timeout") != 0) {
            std::fprintf(stderr, "FAIL [DisplaySafetyWatchdog]: expected initial_monitor_stream_timeout\n");
            return 54;
        }

        // 2. Healthy monitor stream keeps AR-Only alive; topology transition grace suppresses temporary 0-stream rebind;
        //    subsequent unexpected 12s stream stall/loss triggers fallback.
        ev.reset();
        DisplayStreamHealthSnapshot okSnap{};
        okSnap.healthy_monitor_streams = 1;
        if (ev.evaluate(true, okSnap, 1000) != nullptr ||
            ev.evaluate(true, okSnap, 40000) != nullptr) {
            std::fprintf(stderr, "FAIL [DisplaySafetyWatchdog]: false trip while healthy monitor stream active\n");
            return 55;
        }
        ev.notify_transition_grace(40000, 12000); // grace until 52000
        if (ev.evaluate(true, idleSnap, 51500) != nullptr) {
            std::fprintf(stderr, "FAIL [DisplaySafetyWatchdog]: tripped inside topology transition grace\n");
            return 56;
        }
        const char* rLost = ev.evaluate(true, idleSnap, 52500);
        if (!rLost || std::strcmp(rLost, "monitor_stream_lost_or_stalled") != 0) {
            std::fprintf(stderr, "FAIL [DisplaySafetyWatchdog]: expected monitor_stream_lost_or_stalled\n");
            return 57;
        }

        // 3. Uncontrollable UAC / Secure Desktop rescues user in 1.2s even inside initial connect grace
        ev.reset();
        ev.evaluate(true, okSnap, 1000);
        DisplayStreamHealthSnapshot secBroken{};
        secBroken.raw_secure_desktop = true;
        secBroken.secure_control_operational = false;
        if (ev.evaluate(true, secBroken, 2000) != nullptr ||
            ev.evaluate(true, secBroken, 3100) != nullptr) {
            std::fprintf(stderr, "FAIL [DisplaySafetyWatchdog]: premature secure desktop trip (<1.2s)\n");
            return 58;
        }
        const char* rSecUnctrl = ev.evaluate(true, secBroken, 3200);
        if (!rSecUnctrl || std::strcmp(rSecUnctrl, "secure_desktop_uncontrollable_in_xr") != 0) {
            std::fprintf(stderr, "FAIL [DisplaySafetyWatchdog]: expected secure_desktop_uncontrollable_in_xr\n");
            return 59;
        }

        // 4. Operational SysBridge streaming non-black UAC stays alive; stalled SysBridge rescues in 3.5s
        ev.reset();
        DisplayStreamHealthSnapshot secHealthy{};
        secHealthy.healthy_monitor_streams = 1;
        secHealthy.healthy_secure_monitor_streams = 1;
        secHealthy.raw_secure_desktop = true;
        secHealthy.secure_control_operational = true;
        if (ev.evaluate(true, secHealthy, 1000) != nullptr ||
            ev.evaluate(true, secHealthy, 20000) != nullptr) {
            std::fprintf(stderr, "FAIL [DisplaySafetyWatchdog]: false trip on healthy XR secure desktop\n");
            return 60;
        }
        DisplayStreamHealthSnapshot secStalled = secHealthy;
        secStalled.healthy_secure_monitor_streams = 0;
        if (ev.evaluate(true, secStalled, 21000) != nullptr ||
            ev.evaluate(true, secStalled, 24400) != nullptr) {
            std::fprintf(stderr, "FAIL [DisplaySafetyWatchdog]: premature trip on stalled secure stream (<3.5s)\n");
            return 61;
        }
        const char* rSecStall = ev.evaluate(true, secStalled, 24500);
        if (!rSecStall || std::strcmp(rSecStall, "secure_desktop_stream_stalled") != 0) {
            std::fprintf(stderr, "FAIL [DisplaySafetyWatchdog]: expected secure_desktop_stream_stalled\n");
            return 62;
        }
        std::printf("PASS [DisplaySafetyWatchdog]: client-ack monitor liveness, transition grace, and UAC physical rescue verified\n");
    }

    // Out-of-process Crash Recovery & Display/Audio Fail-Safe invariants
    {
        // 1. ScopedDisplayRestoreLock creates a non-inheritable cross-IL mutex
        {
            ScopedDisplayRestoreLock lk(2000);
            if (!lk.owned()) {
                std::fprintf(stderr, "FAIL [CrashRecoveryFailSafe]: ScopedDisplayRestoreLock acquisition failed\n");
                return 63;
            }
            HANDLE hOpen = OpenMutexW(SYNCHRONIZE, FALSE, DISPLAY_RESTORE_MUTEX_NAME);
            if (!hOpen) {
                std::fprintf(stderr, "FAIL [CrashRecoveryFailSafe]: OpenMutexW on DISPLAY_RESTORE_MUTEX_NAME failed\n");
                return 64;
            }
            DWORD flags = 0;
            bool gotInfo = (GetHandleInformation(hOpen, &flags) != FALSE);
            CloseHandle(hOpen);
            if (!gotInfo || (flags & HANDLE_FLAG_INHERIT) != 0) {
                std::fprintf(stderr, "FAIL [CrashRecoveryFailSafe]: mutex handle must not be inheritable\n");
                return 65;
            }
        }

        // 2. System-agent orphan recovery hook registration
        register_system_agent_orphan_recovery_hook();
        if (g_systemAgentOrphanHook.load(std::memory_order_acquire) != &system_agent_orphan_recovery_hook) {
            std::fprintf(stderr, "FAIL [CrashRecoveryFailSafe]: orphan recovery hook not registered\n");
            return 66;
        }

        // 3. Clean-stop event handshake for portable --crash-guard
        {
            DWORD selfPid = GetCurrentProcessId();
            ScopedSddlSecurity sec;
            HANDLE hStop = CreateEventW(sec.valid ? &sec.sa : nullptr, TRUE, TRUE, CrashGuardManager::stop_event_name(selfPid).c_str());
            HANDLE hReady = CreateEventW(sec.valid ? &sec.sa : nullptr, TRUE, FALSE, CrashGuardManager::ready_event_name(selfPid).c_str());
            if (!hStop || !hReady) {
                if (hStop) CloseHandle(hStop);
                if (hReady) CloseHandle(hReady);
                std::fprintf(stderr, "FAIL [CrashRecoveryFailSafe]: failed to create crash guard events\n");
                return 67;
            }
            int grc = run_crash_guard(selfPid, "");
            bool readySignaled = (WaitForSingleObject(hReady, 0) == WAIT_OBJECT_0);
            CloseHandle(hReady);
            CloseHandle(hStop);
            if (grc != 0 || !readySignaled) {
                std::fprintf(stderr, "FAIL [CrashRecoveryFailSafe]: run_crash_guard clean-stop handshake failed (rc=%d ready=%d)\n",
                             grc, readySignaled ? 1 : 0);
                return 68;
            }
        }

        std::printf("PASS [CrashRecoveryFailSafe]: non-inheritable SDDL restore lock, system-agent hook, and crash-guard handshake verified\n");
    }

    // Zero-toggle FPS relative mouse, KVM raw 1:1 sensor scaling, HWND elevation cache, MMCSS, and WSASend scatter-gather self-tests
    {
        // 1. evaluate_stream_cursor_locked truth table
        if (!evaluate_stream_cursor_locked(true, false, false, true, 0, true, true, false) ||
            !evaluate_stream_cursor_locked(true, false, false, true, CURSOR_SHOWING, false, true, false) ||
            evaluate_stream_cursor_locked(true, false, false, true, CURSOR_SHOWING, true, true, false) ||
            evaluate_stream_cursor_locked(false, false, false, true, 0, true, true, false) ||
            evaluate_stream_cursor_locked(true, true, false, true, 0, true, true, false) ||
            evaluate_stream_cursor_locked(true, false, true, true, 0, true, true, false) ||
            evaluate_stream_cursor_locked(true, false, false, false, 0, false, true, false) ||
            evaluate_stream_cursor_locked(true, false, false, true, CURSOR_SUPPRESSED, true, true, false) ||
            evaluate_stream_cursor_locked(true, false, false, true, 0, true, false, false) ||
            evaluate_stream_cursor_locked(true, false, false, true, 0, true, true, true)) {
            std::fprintf(stderr, "FAIL [FpsRelativeMouse]: evaluate_stream_cursor_locked truth table mismatch\n");
            return 69;
        }

        // 2. build_relative_mouse_inputs (no MOUSEEVENTF_ABSOLUTE, 5-button transitions, wheel/hwheel)
        uint8_t heldMask = 0;
        INPUT inps[8]{};
        UINT n = build_relative_mouse_inputs(
            pack_relative_mouse_param(0x1B, true, -2, false), // L + R + X1 + X2 + wheel -2
            -37.0f, 19.0f, heldMask, inps);
        if (n != 6 || heldMask != 0x1Bu ||
            (inps[0].mi.dwFlags & MOUSEEVENTF_ABSOLUTE) != 0 ||
            inps[0].mi.dwFlags != MOUSEEVENTF_MOVE ||
            inps[0].mi.dx != -37 || inps[0].mi.dy != 19 ||
            inps[1].mi.dwFlags != MOUSEEVENTF_LEFTDOWN ||
            inps[2].mi.dwFlags != MOUSEEVENTF_RIGHTDOWN ||
            inps[3].mi.dwFlags != MOUSEEVENTF_XDOWN || inps[3].mi.mouseData != XBUTTON1 ||
            inps[4].mi.dwFlags != MOUSEEVENTF_XDOWN || inps[4].mi.mouseData != XBUTTON2 ||
            inps[5].mi.dwFlags != MOUSEEVENTF_WHEEL ||
            static_cast<int32_t>(inps[5].mi.mouseData) != -2 * WHEEL_DELTA) {
            std::fprintf(stderr, "FAIL [FpsRelativeMouse]: build_relative_mouse_inputs press/move/wheel mismatch (n=%u)\n", n);
            return 70;
        }
        // Motion-only packet without HAS_BTN_MASK must preserve heldMask untouched
        UINT nMoveOnly = build_relative_mouse_inputs(pack_relative_mouse_param(0, false, 0, false), 12.0f, -5.0f, heldMask, inps);
        if (nMoveOnly != 1 || heldMask != 0x1Bu || inps[0].mi.dx != 12 || inps[0].mi.dy != -5) {
            std::fprintf(stderr, "FAIL [FpsRelativeMouse]: motion-only packet corrupted heldMask\n");
            return 71;
        }
        // Release all buttons + horizontal wheel +1
        UINT nRel = build_relative_mouse_inputs(pack_relative_mouse_param(0, true, 1, true), 0.0f, 0.0f, heldMask, inps);
        if (nRel != 5 || heldMask != 0 ||
            inps[0].mi.dwFlags != MOUSEEVENTF_LEFTUP ||
            inps[1].mi.dwFlags != MOUSEEVENTF_RIGHTUP ||
            inps[2].mi.dwFlags != MOUSEEVENTF_XUP || inps[2].mi.mouseData != XBUTTON1 ||
            inps[3].mi.dwFlags != MOUSEEVENTF_XUP || inps[3].mi.mouseData != XBUTTON2 ||
            inps[4].mi.dwFlags != MOUSEEVENTF_HWHEEL ||
            static_cast<int32_t>(inps[4].mi.mouseData) != WHEEL_DELTA) {
            std::fprintf(stderr, "FAIL [FpsRelativeMouse]: button release / hwheel mismatch (n=%u mask=0x%X)\n", nRel, heldMask);
            return 72;
        }

        // 3. KDK_CMD_REMOTE_MOUSE_REL roundtrip & 1:1 raw FPS sensor scaling (no 1.5x UHID boost)
        double rRemX = 0.0, rRemY = 0.0;
        int rDx = 0, rDy = 0;
        scale_raw_fps_mouse_delta(23, -11, 100, rRemX, rRemY, rDx, rDy);
        if (rDx != 23 || rDy != -11) {
            std::fprintf(stderr, "FAIL [FpsRelativeMouse]: 100%% raw FPS mouse delta not 1:1 (%d,%d)\n", rDx, rDy);
            return 73;
        }
        scale_raw_fps_mouse_delta(1, 0, 50, rRemX, rRemY, rDx, rDy);
        int rDx2 = 0, rDy2 = 0;
        scale_raw_fps_mouse_delta(1, 0, 50, rRemX, rRemY, rDx2, rDy2);
        if (rDx != 0 || rDx2 != 1) {
            std::fprintf(stderr, "FAIL [FpsRelativeMouse]: 50%% sub-pixel remainder mismatch (%d, %d)\n", rDx, rDx2);
            return 74;
        }
        std::string relPayload = encode_kdk_remote_mouse_rel_payload(-345, 678, -2, 1);
        auto relKdk = serialize_kdk_packet(
            KDK_CMD_REMOTE_MOUSE_REL,
            static_cast<uint16_t>(KDI_REL_MOUSE_HAS_BTN_MASK | 0x03u),
            relPayload);
        KdkHeader relHdr{};
        int16_t decDx = 0, decDy = 0;
        int8_t decW = 0, decHw = 0;
        if (!parse_kdk_header(relKdk.data(), relKdk.size(), relHdr) ||
            relHdr.cmd != KDK_CMD_REMOTE_MOUSE_REL ||
            relHdr.arg1 != (KDI_REL_MOUSE_HAS_BTN_MASK | 0x03u) ||
            !decode_kdk_remote_mouse_rel_payload(
                std::string(reinterpret_cast<const char*>(relKdk.data() + sizeof(KdkHeader)), relHdr.payloadLen),
                decDx, decDy, decW, decHw) ||
            decDx != -345 || decDy != 678 || decW != -2 || decHw != 1) {
            std::fprintf(stderr, "FAIL [FpsRelativeMouse]: KDK_CMD_REMOTE_MOUSE_REL roundtrip failed\n");
            return 75;
        }

        // 4. HwndElevationCache TTL verification (using Desktop HWND which belongs to another process)
        static int s_elevResolveCalls = 0;
        s_elevResolveCalls = 0;
        auto fakeResolver = [](HWND, DWORD) -> bool {
            ++s_elevResolveCalls;
            return true;
        };
        HWND deskHw = GetShellWindow();
        if (!deskHw) deskHw = GetDesktopWindow();
        if (deskHw && IsWindow(deskHw)) {
            DWORD deskPid = 0;
            GetWindowThreadProcessId(deskHw, &deskPid);
            if (deskPid != 0 && deskPid != GetCurrentProcessId()) {
                HwndElevationCache cache;
                bool r1 = cache.query(deskHw, 1000, fakeResolver);
                bool r2 = cache.query(deskHw, 1200, fakeResolver);
                bool r3 = cache.query(deskHw, 1300, fakeResolver); // >250ms from 1000 -> refresh
                if (!r1 || !r2 || !r3 || s_elevResolveCalls != 2) {
                    std::fprintf(stderr, "FAIL [HwndElevationCache]: expected 2 resolver calls, got %d\n", s_elevResolveCalls);
                    return 76;
                }
            }
        }

        // 5. MMCSS "Games" QoS & WSASend send_two_buffers loopback verification
        {
            ScopedMmcssThreadQoS mmcss(L"Games");
            SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (ls == INVALID_SOCKET) {
                std::fprintf(stderr, "FAIL [ScatterGatherSend]: socket creation failed\n");
                return 77;
            }
            sockaddr_in bindAddr{};
            bindAddr.sin_family = AF_INET;
            bindAddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            bindAddr.sin_port = 0;
            int addrLen = sizeof(bindAddr);
            if (bind(ls, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) == SOCKET_ERROR ||
                listen(ls, 1) == SOCKET_ERROR ||
                getsockname(ls, reinterpret_cast<sockaddr*>(&bindAddr), &addrLen) == SOCKET_ERROR) {
                closesocket(ls);
                std::fprintf(stderr, "FAIL [ScatterGatherSend]: loopback bind/listen failed\n");
                return 77;
            }
            SOCKET cs = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (cs == INVALID_SOCKET || connect(cs, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) == SOCKET_ERROR) {
                if (cs != INVALID_SOCKET) closesocket(cs);
                closesocket(ls);
                std::fprintf(stderr, "FAIL [ScatterGatherSend]: loopback connect failed\n");
                return 77;
            }
            SOCKET as = accept(ls, nullptr, nullptr);
            closesocket(ls);
            if (as == INVALID_SOCKET) {
                closesocket(cs);
                std::fprintf(stderr, "FAIL [ScatterGatherSend]: loopback accept failed\n");
                return 77;
            }
            Kdv2Header testHdr{};
            testHdr.magic = KDV2_MAGIC;
            testHdr.flags = KDV_FLAG_CURSOR_LOCKED | 1u;
            testHdr.width = 2560;
            testHdr.height = 1440;
            testHdr.payload_len = 1024;
            std::vector<uint8_t> testPayload(1024, 0xA5u);
            testPayload[0] = 0x3Cu;
            testPayload[1023] = 0xC3u;
            bool sentOk = send_two_buffers(cs, &testHdr, sizeof(testHdr), testPayload.data(), testPayload.size());
            Kdv2Header rxHdr{};
            std::vector<uint8_t> rxPayload(1024, 0u);
            bool rxOk = sentOk &&
                        recv_exact(as, &rxHdr, sizeof(rxHdr)) &&
                        recv_exact(as, rxPayload.data(), rxPayload.size());
            closesocket(cs);
            closesocket(as);
            if (!rxOk || rxHdr.magic != KDV2_MAGIC || rxHdr.flags != (KDV_FLAG_CURSOR_LOCKED | 1u) ||
                rxPayload != testPayload) {
                std::fprintf(stderr, "FAIL [ScatterGatherSend]: WSASend header+payload verification failed\n");
                return 78;
            }
            std::printf("PASS [FpsLowLatencyPath]: auto-cursor-lock, KDI_CMD_MOUSE_REL, KDK 1:1 raw mickeys, HWND cache, MMCSS=%d, and WSASend verified\n",
                        mmcss.is_active() ? 1 : 0);
        }
    }

    // AsyncKdkPacketSender loopback non-blocking batch test + StreamAbrController instant FG recovery
    {
        SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (ls == INVALID_SOCKET) {
            std::fprintf(stderr, "FAIL [AsyncKdkPacketSender]: socket creation failed\n");
            return 79;
        }
        sockaddr_in bindAddr{};
        bindAddr.sin_family = AF_INET;
        bindAddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bindAddr.sin_port = 0;
        int addrLen = sizeof(bindAddr);
        if (bind(ls, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) == SOCKET_ERROR ||
            listen(ls, 1) == SOCKET_ERROR ||
            getsockname(ls, reinterpret_cast<sockaddr*>(&bindAddr), &addrLen) == SOCKET_ERROR) {
            closesocket(ls);
            std::fprintf(stderr, "FAIL [AsyncKdkPacketSender]: loopback bind/listen failed\n");
            return 79;
        }
        SOCKET cs = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (cs == INVALID_SOCKET || connect(cs, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) == SOCKET_ERROR) {
            if (cs != INVALID_SOCKET) closesocket(cs);
            closesocket(ls);
            std::fprintf(stderr, "FAIL [AsyncKdkPacketSender]: loopback connect failed\n");
            return 79;
        }
        SOCKET as = accept(ls, nullptr, nullptr);
        closesocket(ls);
        if (as == INVALID_SOCKET) {
            closesocket(cs);
            std::fprintf(stderr, "FAIL [AsyncKdkPacketSender]: loopback accept failed\n");
            return 79;
        }
        std::atomic<bool> alive{ true };
        AsyncKdkPacketSender sender;
        sender.start(cs, alive);
        const std::string p1 = "hello-async";
        const std::string p2 = "second-packet";
        bool okEnq = sender.enqueue(KDK_CMD_COMMIT_TEXT, 7, p1) &&
                     sender.enqueue(KDK_CMD_RAW_KEY, 0x0141u, p2) &&
                     sender.enqueue(KDK_CMD_HOST_STOPPED, 0, "");
        sender.flush_short(500);
        auto rxCheck = [&](uint16_t expCmd, uint16_t expArg, const std::string& expPayload) -> bool {
            uint8_t hdrBuf[sizeof(KdkHeader)]{};
            if (!recv_exact(as, hdrBuf, sizeof(hdrBuf))) return false;
            KdkHeader h{};
            if (!parse_kdk_header(hdrBuf, sizeof(hdrBuf), h)) return false;
            if (h.cmd != expCmd || h.arg1 != expArg || h.payloadLen != expPayload.size()) return false;
            if (!expPayload.empty()) {
                std::string got(h.payloadLen, '\0');
                if (!recv_exact(as, got.data(), got.size())) return false;
                if (got != expPayload) return false;
            }
            return true;
        };
        bool rxOk = okEnq &&
                    rxCheck(KDK_CMD_COMMIT_TEXT, 7, p1) &&
                    rxCheck(KDK_CMD_RAW_KEY, 0x0141u, p2) &&
                    rxCheck(KDK_CMD_HOST_STOPPED, 0, "");
        shutdown(cs, SD_BOTH);
        sender.stop();
        closesocket(cs);
        closesocket(as);
        if (!rxOk || !alive.load()) {
            std::fprintf(stderr, "FAIL [AsyncKdkPacketSender]: loopback ordered packet delivery failed\n");
            return 80;
        }
        std::printf("PASS [AsyncKdkPacketSender]: non-blocking batched KDK loopback delivery verified\n");
    }

    {
        StreamAbrController abr(false, 50000000u, 50000000u, StreamAbrController::TIER_LAN, false);
        auto t0 = std::chrono::steady_clock::now();
        SocketTcpSnapshot idleTcp{};
        idleTcp.valid = true;
        idleTcp.rttUs = 3000u;
        idleTcp.minRttUs = 2500u;
        idleTcp.bytesInFlight = 0u;
        uint32_t outBr = 0;
        bool bgChanged = abr.evaluate_bitrate(t0, idleTcp, 1.0, false, 12000000u, outBr);
        if (!bgChanged || outBr != 12000000u) {
            std::fprintf(stderr, "FAIL [AbrInstantRecovery]: expected BG throttle to 12000000, got changed=%d br=%u\n",
                         bgChanged ? 1 : 0, outBr);
            return 81;
        }
        // Refocus only 10ms later (well inside 500ms cooldown) must snap straight back to 50Mbps
        bool fgChanged = abr.evaluate_bitrate(t0 + std::chrono::milliseconds(10), idleTcp, 1.0, true, 50000000u, outBr);
        if (!fgChanged || outBr != 50000000u) {
            std::fprintf(stderr, "FAIL [AbrInstantRecovery]: expected instant FG recovery to 50000000, got changed=%d br=%u\n",
                         fgChanged ? 1 : 0, outBr);
            return 82;
        }
        std::printf("PASS [AbrInstantRecovery]: FG 50Mbps -> BG 12Mbps -> instant FG 50Mbps recovery verified\n");
    }

    {
        auto picked = pick_pairing_qr_ips({ "10.0.0.10", "10.0.1.20", "100.90.1.2" });
        if (picked.size() != 2 || picked[0] != "10.0.0.10" || picked[1] != "100.90.1.2") {
            std::fprintf(stderr, "FAIL [PairingQrIps]: pick_pairing_qr_ips must keep top LAN + Tailscale IP\n");
            return 87;
        }
        std::printf("PASS [PairingQrIps]: QR LAN+Tailscale IP selection verified\n");
    }

    std::printf("ALL SELF-TESTS PASSED\n");
    return 0;
}

} // namespace desk2xr
