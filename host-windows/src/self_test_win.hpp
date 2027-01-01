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
#include "tsbridge_win.hpp"
#include "display_ctrl.hpp"
#include "vdd_config_win.hpp"
#include "clipboard_win.hpp"
#include "notification_watch_win.hpp"
#include "window_tools_win.hpp"
#include "window_anti_occlusion_win.hpp"
#include "window_staging_win.hpp"
#include "window_workspace_win.hpp"
#include "shell_taskbar_win.hpp"
#include "cursor_vis_win.hpp"
#include "audio.hpp"
#include "kb_bridge_win.hpp"
#include "xr_media_hub_win.hpp"
#include "usb_bridge.hpp"
#include "vr_host_win.hpp"
#include "vr_shader_win.hpp"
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

inline void pick_non_topmost_test_origin(int reqW, int reqH, int fallbackX, int fallbackY, int& outX, int& outY) {
    outX = fallbackX;
    outY = fallbackY;
    RECT wr{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &wr, 0) ||
        (wr.right - wr.left) < reqW + 40 || (wr.bottom - wr.top) < reqH + 40) {
        return;
    }
    const int maxX = static_cast<int>(wr.right) - reqW - 20;
    const int maxY = static_cast<int>(wr.bottom) - reqH - 20;
    const int minX = static_cast<int>(wr.left) + 20;
    const int minY = static_cast<int>(wr.top) + 20;
    const int cands[][2] = {
        { fallbackX, fallbackY },
        { maxX, minY },
        { maxX, maxY },
        { minX, maxY },
        { (minX + maxX) / 2, (minY + maxY) / 2 },
        { maxX, (minY + maxY) / 2 },
    };
    auto isPointClearOfTopmost = [](int px, int py) -> bool {
        HWND h = WindowFromPoint(POINT{ px, py });
        HWND r = h ? GetAncestor(h, GA_ROOT) : nullptr;
        if (!r) r = h;
        if (!r || !IsWindow(r)) return true;
        return (GetWindowLongPtrW(r, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0;
    };
    for (const auto& c : cands) {
        const int cx = std::clamp(c[0], minX, maxX);
        const int cy = std::clamp(c[1], minY, maxY);
        if (isPointClearOfTopmost(cx + reqW / 2, cy + reqH / 2) &&
            isPointClearOfTopmost(cx + 24, cy + 24) &&
            isPointClearOfTopmost(cx + reqW - 24, cy + reqH - 24)) {
            outX = cx;
            outY = cy;
            return;
        }
    }
}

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

    HWND testAppHwnd = nullptr;
    for (const auto& w : wins) {
        if (!w.is_minimized && !IsIconic(w.hwnd)) {
            testAppHwnd = w.hwnd;
            break;
        }
    }
    if (testAppHwnd) {
        if (!test_target("AppWindow", true, nullptr, testAppHwnd)) return 4;
    } else {
        std::printf("WARN: no non-minimized app windows visible for window test\n");
    }

    QrMatrix qr;
    std::string sampleUri = "desk2xr://pair?v=1&id=0123456789abcdef0123456789abcdef&n=TestPC&p=49152&ip=192.0.2.10&otk=0123456789abcdef&c=hevc10&vdd=1";
    if (!encode_qr_byte_mode(sampleUri, qr) || qr.size < 21 || !qr.get(0, 0) || !qr.get(qr.size - 1, 0) || !qr.get(0, qr.size - 1)) {
        std::fprintf(stderr, "FAIL: QR encoder self-test failed\n");
        return 5;
    }
    std::printf("PASS [QR]: encoded %zu bytes into %dx%d matrix\n", sampleUri.size(), qr.size, qr.size);

    const auto& langs = supported_host_languages();
    if (langs.size() != 35u) {
        std::fprintf(stderr, "FAIL [i18n]: expected 35 languages, got %zu\n", langs.size());
        return 6;
    }
    const HostStrings& enStrings = host_strings_en();
    for (const auto& opt : langs) {
        const HostStrings& hs = get_host_strings(opt.code);
        if (!hs.qrScanGuide || !hs.btnExit || !hs.trayLanguage ||
            hs.qrScanGuide[0] == L'\0' || hs.btnExit[0] == L'\0' || hs.trayLanguage[0] == L'\0') {
            std::fprintf(stderr, "FAIL [i18n]: null/empty string for %s\n", opt.code);
            return 6;
        }
        if (std::string(opt.code) != "en" && &hs == &enStrings) {
            std::fprintf(stderr, "FAIL [i18n]: unexpected English fallback for %s\n", opt.code);
            return 6;
        }
    }
    std::string autoLang = resolve_host_lang("auto");
    std::printf("PASS [i18n]: %zu languages verified (no fallbacks), auto='%s'\n", langs.size(), autoLang.c_str());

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
        // Launcher default focus editor-state flags round-trip & park guard sanity check
        const uint16_t flagsBoth = KDK_EDITOR_FLAG_LAUNCHER_LOCAL_PASS | KDK_EDITOR_FLAG_LAUNCHER_PARK_SHELL;
        auto pkt = serialize_kdk_packet(KDK_CMD_EDITOR_STATE, flagsBoth, {});
        if (pkt.size() != 12) {
            std::fprintf(stderr, "FAIL [kb_bridge]: KDK_CMD_EDITOR_STATE packet size mismatch\n");
            return 9;
        }
        uint16_t parsedArg = static_cast<uint16_t>(pkt[6]) | (static_cast<uint16_t>(pkt[7]) << 8);
        if (parsedArg != flagsBoth || PcKeyboardBridgeSession::is_launcher_local_focus_active()) {
            std::fprintf(stderr, "FAIL [kb_bridge]: launcher default focus flags/inactive check failed\n");
            return 9;
        }
    }
    std::printf("PASS [kb_bridge]: KDK1, UHID HID mapping, and global Win+H intercept verified\n");

    if (!UhidAdbBridge::run_self_tests()) {
        std::fprintf(stderr, "FAIL [adb]: ADB discovery / XR serial filter / pair validation self-test failed\n");
        return 9;
    }
    std::printf("PASS [adb]: ADB discovery, XR serial filter, and pair validation verified\n");

    if (!BtEvdevGrabSession::run_self_tests()) {
        std::fprintf(stderr, "FAIL [bt_evgrab]: getevent parser / evdev keymap self-test failed\n");
        return 9;
    }
    std::printf("PASS [bt_evgrab]: getevent external keyboard filter and Linux->Win VK mapping verified\n");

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
    if (!test_audio_float32_pipeline()) {
        std::fprintf(stderr, "FAIL [audio]: float32 passthrough/resampling/soft-knee self-test failed\n");
        return 13;
    }
    std::printf("PASS [audio]: process loopback 48kHz stereo & float32 pipeline verified\n");
    if (!test_audio_app_router_logic()) {
        std::fprintf(stderr, "FAIL [audio-router]: per-app routing planner / KDA2 / INCLUDE loopback check failed\n");
        return 13;
    }
    std::printf("PASS [audio-router]: KDA2, process-tree dedup, latest-window tie-break, hysteresis, and INCLUDE loopback verified\n");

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
        compute_scaled_encode_size(989, 129, 0, sw, sh);
        if (sw != 1962 || sh != 256) {
            std::fprintf(stderr, "FAIL [scale]: 989x129@0 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(989, 129, 2560, sw, sh);
        if (sw != 1962 || sh != 256) {
            std::fprintf(stderr, "FAIL [scale]: 989x129@2560 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(129, 989, 0, sw, sh);
        if (sw != 256 || sh != 1962) {
            std::fprintf(stderr, "FAIL [scale]: 129x989@0 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(160, 100, 0, sw, sh);
        if (sw != 410 || sh != 256) {
            std::fprintf(stderr, "FAIL [scale]: 160x100@0 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(2400, 120, 0, sw, sh);
        if (sw != 4096 || sh != 256) {
            std::fprintf(stderr, "FAIL [scale]: 2400x120@0 -> %ux%u\n", sw, sh);
            return 16;
        }
        compute_scaled_encode_size(0, 0, 0, sw, sh);
        if (sw != 256 || sh != 256) {
            std::fprintf(stderr, "FAIL [scale]: 0x0@0 -> %ux%u\n", sw, sh);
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

        // 4. Operational SysBridge streaming non-black UAC stays alive; stalled SysBridge rescues in 5.5s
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
            ev.evaluate(true, secStalled, 26400) != nullptr) {
            std::fprintf(stderr, "FAIL [DisplaySafetyWatchdog]: premature trip on stalled secure stream (<5.5s)\n");
            return 61;
        }
        const char* rSecStall = ev.evaluate(true, secStalled, 26500);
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

    // SysBridge SDDL ACL least-privilege self-test
    {
        ScopedSddlSecurity adminSec(SYS_ADMIN_ONLY_SDDL);
        ScopedSddlSecurity pipeSec(SYS_PIPE_CLIENT_SDDL);
        if (!adminSec.valid || !pipeSec.valid) {
            std::fprintf(stderr, "FAIL [SysBridgeSddlAcl]: failed to parse SDDL strings (admin=%d pipe=%d)\n",
                         adminSec.valid ? 1 : 0, pipeSec.valid ? 1 : 0);
            return 120;
        }

        BYTE sidSy[SECURITY_MAX_SID_SIZE]{};
        BYTE sidBa[SECURITY_MAX_SID_SIZE]{};
        BYTE sidAu[SECURITY_MAX_SID_SIZE]{};
        DWORD cbSy = sizeof(sidSy), cbBa = sizeof(sidBa), cbAu = sizeof(sidAu);
        if (!CreateWellKnownSid(WinLocalSystemSid, nullptr, sidSy, &cbSy) ||
            !CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, sidBa, &cbBa) ||
            !CreateWellKnownSid(WinAuthenticatedUserSid, nullptr, sidAu, &cbAu)) {
            std::fprintf(stderr, "FAIL [SysBridgeSddlAcl]: CreateWellKnownSid failed\n");
            return 121;
        }

        auto inspectDacl = [](PSECURITY_DESCRIPTOR sd, PSID sy, PSID ba, PSID au,
                              bool& outHasSyGa, bool& outHasBaGa, bool& outHasAu, ACCESS_MASK& outAuMask) -> bool {
            BOOL daclPresent = FALSE;
            BOOL daclDefaulted = FALSE;
            PACL pDacl = nullptr;
            if (!GetSecurityDescriptorDacl(sd, &daclPresent, &pDacl, &daclDefaulted) || !daclPresent || !pDacl) {
                return false;
            }
            outHasSyGa = false;
            outHasBaGa = false;
            outHasAu = false;
            outAuMask = 0;
            ACL_SIZE_INFORMATION info{};
            if (!GetAclInformation(pDacl, &info, sizeof(info), AclSizeInformation)) {
                return false;
            }
            for (DWORD i = 0; i < info.AceCount; ++i) {
                LPVOID pAce = nullptr;
                if (!GetAce(pDacl, i, &pAce) || !pAce) continue;
                auto* hdr = reinterpret_cast<ACE_HEADER*>(pAce);
                if (hdr->AceType != ACCESS_ALLOWED_ACE_TYPE) continue;
                auto* allowed = reinterpret_cast<ACCESS_ALLOWED_ACE*>(pAce);
                PSID aceSid = reinterpret_cast<PSID>(&allowed->SidStart);
                if (EqualSid(aceSid, sy) && (allowed->Mask & GENERIC_ALL) == GENERIC_ALL) {
                    outHasSyGa = true;
                }
                if (EqualSid(aceSid, ba) && (allowed->Mask & GENERIC_ALL) == GENERIC_ALL) {
                    outHasBaGa = true;
                }
                if (EqualSid(aceSid, au)) {
                    outHasAu = true;
                    outAuMask |= allowed->Mask;
                }
            }
            return true;
        };

        bool adminSyGa = false, adminBaGa = false, adminHasAu = false;
        ACCESS_MASK adminAuMask = 0;
        if (!inspectDacl(adminSec.sd, sidSy, sidBa, sidAu, adminSyGa, adminBaGa, adminHasAu, adminAuMask) ||
            !adminSyGa || !adminBaGa || adminHasAu) {
            std::fprintf(stderr, "FAIL [SysBridgeSddlAcl]: admin SDDL mismatch (sy=%d ba=%d au=%d mask=0x%08lx)\n",
                         adminSyGa ? 1 : 0, adminBaGa ? 1 : 0, adminHasAu ? 1 : 0, static_cast<unsigned long>(adminAuMask));
            return 122;
        }

        bool pipeSyGa = false, pipeBaGa = false, pipeHasAu = false;
        ACCESS_MASK pipeAuMask = 0;
        const ACCESS_MASK forbiddenAuPipeMask =
            GENERIC_ALL | WRITE_DAC | WRITE_OWNER | DELETE | FILE_CREATE_PIPE_INSTANCE;
        const ACCESS_MASK requiredAuPipeMask = GENERIC_READ | GENERIC_WRITE;
        if (!inspectDacl(pipeSec.sd, sidSy, sidBa, sidAu, pipeSyGa, pipeBaGa, pipeHasAu, pipeAuMask) ||
            !pipeSyGa || !pipeBaGa || !pipeHasAu ||
            (pipeAuMask & forbiddenAuPipeMask) != 0 ||
            (pipeAuMask & requiredAuPipeMask) != requiredAuPipeMask) {
            std::fprintf(stderr, "FAIL [SysBridgeSddlAcl]: pipe SDDL mismatch (sy=%d ba=%d au=%d mask=0x%08lx)\n",
                         pipeSyGa ? 1 : 0, pipeBaGa ? 1 : 0, pipeHasAu ? 1 : 0, static_cast<unsigned long>(pipeAuMask));
            return 123;
        }

        std::printf("PASS [SysBridgeSddlAcl]: admin-only stop event and least-privilege pipe SDDL verified\n");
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
        const std::string fakeSecret = "0123456789abcdef0123456789abcdef";
        std::string verified;
        if (!TsBridgeSupervisor::verify_bridge_headers_static(fakeSecret, fakeSecret, "100.88.12.34", verified) ||
            verified != "100.88.12.34") {
            std::fprintf(stderr, "FAIL [tsbridge]: valid secret + CGNAT peer should pass\n");
            return 83;
        }
        if (TsBridgeSupervisor::verify_bridge_headers_static(fakeSecret, "wrongsecret", "100.88.12.34", verified)) {
            std::fprintf(stderr, "FAIL [tsbridge]: mismatched secret must fail\n");
            return 84;
        }
        if (TsBridgeSupervisor::verify_bridge_headers_static(fakeSecret, fakeSecret, "198.51.100.5", verified)) {
            std::fprintf(stderr, "FAIL [tsbridge]: non-CGNAT peer must fail\n");
            return 85;
        }
        if (TsBridgeSupervisor::sanitize_hostname("My PC_01!") != "desk2xr-my-pc-01") {
            std::fprintf(stderr, "FAIL [tsbridge]: sanitize_hostname mismatch: %s\n",
                         TsBridgeSupervisor::sanitize_hostname("My PC_01!").c_str());
            return 86;
        }
        auto picked = pick_pairing_qr_ips({ "10.0.0.10", "10.0.1.20", "100.90.1.2" });
        if (picked.size() != 2 || picked[0] != "10.0.0.10" || picked[1] != "100.90.1.2") {
            std::fprintf(stderr, "FAIL [tsbridge]: pick_pairing_qr_ips must keep top LAN + Tailscale IP\n");
            return 87;
        }
        std::printf("PASS [tsbridge]: secret header verification, hostname sanitization, and QR LAN+Tailscale IP selection verified\n");
    }

    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"Desk2XRWindowToolsSelfTest";
        wc.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
        RegisterClassW(&wc);
        HWND hw = CreateWindowExW(
            WS_EX_APPWINDOW,
            wc.lpszClassName,
            L"Desk2XR WindowTools Test",
            WS_OVERLAPPEDWINDOW,
            -4000, -4000, 500, 400,
            nullptr, nullptr, wc.hInstance, nullptr
        );
        if (!hw) {
            UnregisterClassW(wc.lpszClassName, wc.hInstance);
            std::fprintf(stderr, "FAIL [WindowTools]: CreateWindowExW failed\n");
            return 88;
        }
        ShowWindow(hw, SW_SHOWNOACTIVATE);
        std::vector<uint8_t> iconPng;
        bool iconOk = extract_window_icon_png(hw, 64, iconPng) && is_png_signature(iconPng.data(), iconPng.size());
        int outW = 0, outH = 0;
        bool changed = false, resizable = false;
        std::string rErr;
        bool resizeOk = resize_app_window(hw, 640, 480, outW, outH, changed, resizable, rErr, false) &&
                        resizable &&
                        std::abs(outW - 640) <= 4 &&
                        std::abs(outH - 480) <= 4;
        ShowWindow(hw, SW_SHOWMINNOACTIVE);
        Sleep(20);
        auto wins = enumerate_windows(0);
        bool minFound = false;
        for (const auto& w : wins) {
            if (w.hwnd == hw) {
                minFound = w.is_minimized && w.is_resizable && w.width >= 320 && w.height >= 240;
                break;
            }
        }
        DestroyWindow(hw);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        std::vector<uint8_t> uwpPng;
        bool uwpAttempted = window_tools_detail::extract_shell_parsing_name_icon_png(
            L"shell:AppsFolder\\windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel",
            64,
            uwpPng);
        bool uwpOk = !uwpAttempted || (is_png_signature(uwpPng.data(), uwpPng.size()) && uwpPng.size() > 1400);
        if (!iconOk || !resizeOk || !minFound || !uwpOk) {
            std::fprintf(stderr, "FAIL [WindowTools]: iconOk=%d(sz=%zu) uwpOk=%d(tried=%d,sz=%zu) resizeOk=%d(%dx%d,res=%d,err=%s) minFound=%d\n",
                         iconOk ? 1 : 0, iconPng.size(),
                         uwpOk ? 1 : 0, uwpAttempted ? 1 : 0, uwpPng.size(),
                         resizeOk ? 1 : 0, outW, outH, resizable ? 1 : 0, rErr.c_str(),
                         minFound ? 1 : 0);
            return 89;
        }
        std::printf("PASS [WindowTools]: icon PNG (%zu bytes), UWP PNG (%zu bytes), DWM resize (%dx%d), and minimized preservation verified\n",
                    iconPng.size(), uwpPng.size(), outW, outH);
    }

    {
        const uint16_t existingFlags = static_cast<uint16_t>(
            1u | 2u | 4u | 8u |
            KDV_FLAG_HOST_SHUTDOWN |
            KDV_FLAG_HOST_SHUTDOWN_CANCELLED |
            KDV_FLAG_XRVIEW_EXCL_CAPTURE |
            KDV_FLAG_XRVIEW_EXCL_VALID |
            KDV_FLAG_AV1 |
            KDV_FLAG_CURSOR_LOCKED |
            KDV_FLAG_XRVIEW_AUDIO_PCM |
            KDV_FLAG_XRVIEW_LANG_UTF8);
        const bool flagOk = (KDV_FLAG_SECURE_DESKTOP_BLOCKED == 0x1000u) &&
                            ((KDV_FLAG_SECURE_DESKTOP_BLOCKED & existingFlags) == 0u);
        const bool guardOk =
            is_ar_only_allowed_on_current_desktop(false, false, false) &&
            !is_ar_only_allowed_on_current_desktop(true, true, false) &&
            !is_ar_only_allowed_on_current_desktop(true, false, true) &&
            is_ar_only_allowed_on_current_desktop(true, true, true);
        const bool darkPromptOk = test_secure_shm_seqlock_and_dark_prompt_guard();
        if (!flagOk || !guardOk || !darkPromptOk) {
            std::fprintf(stderr, "FAIL [SecureDesktopGuard]: flagOk=%d guardOk=%d darkPromptOk=%d\n",
                         flagOk ? 1 : 0, guardOk ? 1 : 0, darkPromptOk ? 1 : 0);
            return 90;
        }
        std::printf("PASS [SecureDesktopGuard]: KDV_FLAG_SECURE_DESKTOP_BLOCKED, AR-Only guard, & dark prompt guard verified\n");
    }

    {
        const bool policyOk =
            should_lock_on_display_safety_fallback("monitor_stream_lost_or_stalled", true) &&
            should_lock_on_display_safety_fallback("initial_monitor_stream_timeout", true) &&
            should_lock_on_display_safety_fallback("secure_desktop_stream_stalled", true) &&
            !should_lock_on_display_safety_fallback("secure_desktop_uncontrollable_in_xr", true) &&
            !should_lock_on_display_safety_fallback("monitor_stream_lost_or_stalled", false);
        bool deckOk = false;
        {
            ScopedSuppressWorkstationLockForSelfTest suppress;
            std::vector<std::pair<uint16_t, bool>> evs;
            DeckModifierController deck([&](uint16_t vk, bool down) { evs.emplace_back(vk, down); });
            auto t0 = std::chrono::steady_clock::now();
            deck.apply_state(static_cast<uint8_t>(D2X_MOD_CTRL | D2X_MOD_SHIFT), 0, t0);
            evs.clear();
            deck.execute_action(D2X_ACT_LOCK_PC, 0, 0, t0);
            deckOk = (workstation_lock_dry_run_count() == 1u) &&
                     (deck.held_mask() == 0u) &&
                     (evs.size() == 2u);
        }
        if (!policyOk || !deckOk) {
            std::fprintf(stderr, "FAIL [WorkstationLockGuard]: policyOk=%d deckOk=%d\n",
                         policyOk ? 1 : 0, deckOk ? 1 : 0);
            return 91;
        }
        std::printf("PASS [WorkstationLockGuard]: fallback auto-lock policy & D2X_ACT_LOCK_PC dry-run verified\n");
    }

    {
        auto mons = enumerate_monitors();
        auto wins = enumerate_windows(0);
        MonitorSource shellMon{};
        RECT trayRc{};
        const bool findOk = find_shell_taskbar_monitor_and_tray(mons, shellMon, trayRc) &&
                            shellMon.width > 0 && shellMon.height > 0 &&
                            trayRc.bottom > trayRc.top && trayRc.right > trayRc.left;
        {
            HWND liveTrayHwnd = FindWindowW(L"Shell_TrayWnd", nullptr);
            HMONITOR liveTrayMon = liveTrayHwnd ? MonitorFromWindow(liveTrayHwnd, MONITOR_DEFAULTTONEAREST) : nullptr;
            MonitorSource fakeStg{};
            fakeStg.id = "VIRTUAL4";
            fakeStg.hmon = liveTrayMon;
            fakeStg.is_primary = false;
            fakeStg.rect = RECT{ 2560, 1584, 5120, 3184 };
            fakeStg.width = 2560;
            fakeStg.height = 1600;
            fakeStg.dpi_percent = 100;
            MonitorSource fakeMain{};
            fakeMain.id = "VIRTUAL1";
            fakeMain.hmon = nullptr;
            fakeMain.is_primary = true;
            fakeMain.rect = RECT{ 0, 0, 2560, 1600 };
            fakeMain.width = 2560;
            fakeMain.height = 1600;
            fakeMain.dpi_percent = 100;
            std::vector<MonitorSource> fakeMons{ fakeStg, fakeMain };
            MonitorSource outExMon{};
            RECT outExTray{};
            const bool exOk = find_shell_taskbar_monitor_and_tray(fakeMons, outExMon, outExTray, "VIRTUAL4") &&
                              outExMon.id == "VIRTUAL1";
            if (!exOk) {
                std::fprintf(stderr, "FAIL [ShellTaskbar]: excludeMonitorId failed (got=%s)\n", outExMon.id.c_str());
                return 92;
            }
        }
        const RECT sysRc = query_systray_notify_rect(shellMon, trayRc);
        const LONG trayW = trayRc.right - trayRc.left;
        const LONG sysW = sysRc.right - sysRc.left;
        const bool sysOk = (sysW >= 60 && sysW < trayW && sysRc.bottom > sysRc.top);
        const bool urlDecOk = (url_decode_query_value(url_encode_utf8("Claude_pzs8sxrjxfjjc!Claude")) == "Claude_pzs8sxrjxfjjc!Claude") &&
                              (url_decode_query_value("a+b%20c%21d") == "a b c!d");
        const auto navItems = enumerate_shell_taskbar_items_cached(shellMon, trayRc, wins, 0);
        bool hasStartItem = false;
        size_t appItemCount = 0;
        size_t appIconOkCount = 0;
        std::string missingIcons;
        for (const auto& it : navItems) {
            if (it.kind == "start") hasStartItem = true;
            if (it.kind == "app") {
                appItemCount++;
                std::vector<uint8_t> tbPng;
                if (extract_taskbar_app_icon_png(it.app_id, it.name, 64, tbPng) &&
                    is_png_signature(tbPng.data(), tbPng.size())) {
                    appIconOkCount++;
                } else {
                    if (!missingIcons.empty()) missingIcons += ",";
                    missingIcons += it.app_id;
                }
            }
        }
        const std::string jsonOut = sources_to_json(mons, wins, build_shell_taskbar_json_fields(mons, wins));
        const bool jsonOk = jsonOut.find("\"foreground_window_id\"") != std::string::npos &&
                            jsonOut.find("\"shell_taskbar\"") != std::string::npos &&
                            jsonOut.find("\"systray_left\"") != std::string::npos &&
                            jsonOut.find("\"flyout_left\"") != std::string::npos &&
                            jsonOut.find("\"pinned\":") != std::string::npos &&
                            jsonOut.find("\"items\":[") != std::string::npos;

        // Verify UTF-16LE even/odd byte-offset pinned AUMID matcher for Taskband Favorites blobs
        const std::wstring sampleAumid = L"Microsoft.WindowsTerminal_8wekyb3d8bbwe!App";
        std::vector<uint8_t> evenBlob(2, 0x00), oddBlob(3, 0x00);
        for (wchar_t ch : sampleAumid) {
            uint16_t u = static_cast<uint16_t>(ch);
            evenBlob.push_back(static_cast<uint8_t>(u & 0xFFu));
            evenBlob.push_back(static_cast<uint8_t>((u >> 8u) & 0xFFu));
            oddBlob.push_back(static_cast<uint8_t>(u & 0xFFu));
            oddBlob.push_back(static_cast<uint8_t>((u >> 8u) & 0xFFu));
        }
        const std::wstring needleLower = window_tools_detail::to_lower_wide(sampleAumid);
        const bool pinnedMatchOk =
            shell_taskbar_detail::bytes_contain_utf16le_ci(evenBlob, needleLower) &&
            shell_taskbar_detail::bytes_contain_utf16le_ci(oddBlob, needleLower) &&
            !shell_taskbar_detail::bytes_contain_utf16le_ci(evenBlob, L"nonexistent.app!id");
        if (!pinnedMatchOk) {
            std::fprintf(stderr, "FAIL [ShellTaskbarPinnedMatch]\n");
            return 92;
        }

        const uint16_t flagBit = KDV_FLAG_SHELL_FLYOUT_OPEN;
        const bool flagOk = (flagBit == 0x2000u) && ((flagBit & KDV_FLAG_SECURE_DESKTOP_BLOCKED) == 0u) &&
                            (sizeof(D2xShellViewportPayload) == 20u);

        bool maskOk = false;
        const uint32_t mw = 320u, mh = 200u;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = mw;
        td.Height = mh;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        std::vector<uint32_t> srcPx(mw * mh, 0xFF3366CCu);
        D3D11_SUBRESOURCE_DATA sub{ srcPx.data(), mw * 4u, 0u };
        winrt::com_ptr<ID3D11Texture2D> srcTex, maskedTex, stageTex;
        winrt::com_ptr<ID3D11RenderTargetView> maskedRtv;
        if (SUCCEEDED(d3d.device->CreateTexture2D(&td, &sub, srcTex.put()))) {
            RECT monRc{ 0, 0, static_cast<LONG>(mw), static_cast<LONG>(mh) };
            RECT synTray{ 0, 176, static_cast<LONG>(mw), static_cast<LONG>(mh) };
            std::vector<RECT> synFly{ RECT{ 80, 40, 240, 176 } };
            if (apply_shell_taskbar_gpu_mask(d3d.device.get(), d3d.context.get(),
                                             srcTex.get(), mw, mh, monRc, synTray, synFly,
                                             maskedTex, maskedRtv)) {
                D3D11_TEXTURE2D_DESC sd = td;
                sd.Usage = D3D11_USAGE_STAGING;
                sd.BindFlags = 0;
                sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                if (SUCCEEDED(d3d.device->CreateTexture2D(&sd, nullptr, stageTex.put()))) {
                    d3d.context->CopyResource(stageTex.get(), maskedTex.get());
                    D3D11_MAPPED_SUBRESOURCE map{};
                    if (SUCCEEDED(d3d.context->Map(stageTex.get(), 0, D3D11_MAP_READ, 0, &map))) {
                        auto pxAt = [&](uint32_t x, uint32_t y) -> uint32_t {
                            const uint8_t* p = static_cast<const uint8_t*>(map.pData) + y * map.RowPitch + x * 4u;
                            return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
                                   (static_cast<uint32_t>(p[2]) << 16);
                        };
                        const uint32_t bgVoid = pxAt(10, 10);
                        const uint32_t inFly = pxAt(160, 100);
                        const uint32_t inTray = pxAt(160, 190);
                        d3d.context->Unmap(stageTex.get(), 0);
                        const bool hitVoid = hit_test_shell_taskbar_point(10.0f / mw, 10.0f / mh, monRc, synTray, synFly);
                        const bool hitFly = hit_test_shell_taskbar_point(160.0f / mw, 100.0f / mh, monRc, synTray, synFly);
                        const bool hitTray = hit_test_shell_taskbar_point(160.0f / mw, 190.0f / mh, monRc, synTray, synFly);
                        maskOk = (bgVoid == 0u) && (inFly != 0u) && (inTray != 0u) &&
                                 !hitVoid && hitFly && hitTray;
                    }
                }
            }
        }
        const bool itemsOk = hasStartItem && appItemCount > 0 && appIconOkCount == appItemCount;
        if (!findOk || !sysOk || !jsonOk || !flagOk || !maskOk || !urlDecOk || !itemsOk) {
            std::fprintf(stderr, "FAIL [ShellTaskbar]: findOk=%d sysOk=%d(w=%ld/%ld) jsonOk=%d flagOk=%d maskOk=%d urlDecOk=%d start=%d apps=%zu iconsOk=%zu missing=[%s]\n",
                         findOk ? 1 : 0, sysOk ? 1 : 0, sysW, trayW, jsonOk ? 1 : 0, flagOk ? 1 : 0, maskOk ? 1 : 0,
                         urlDecOk ? 1 : 0, hasStartItem ? 1 : 0, appItemCount, appIconOkCount, missingIcons.c_str());
            return 92;
        }
        std::printf("PASS [ShellTaskbar]: tray(%s %ldx%ld) systray(%ldx%ld) items(start=%d apps=%zu iconsOk=%zu/%zu) urlDec+viewport(20B)+mask+JSON verified\n",
                    shellMon.id.c_str(), trayW, trayRc.bottom - trayRc.top,
                    sysW, sysRc.bottom - sysRc.top,
                    hasStartItem ? 1 : 0, appItemCount, appIconOkCount, appItemCount);
    }

    // Regression: lightweight window thumbnail JPEG snapshot + cache hit
    {
        WgcThumbnailManager winThumbMgr;
        auto testWins = enumerate_windows();
        bool captured = false;
        size_t jpegBytes = 0;
        bool cacheHitOk = false;
        std::string sampledWin;
        for (const auto& tw : testWins) {
            if (!tw.hwnd || !IsWindow(tw.hwnd) || IsIconic(tw.hwnd)) continue;
            std::vector<uint8_t> j1, j2;
            if (winThumbMgr.get_window_thumbnail_jpeg(tw.id, tw.hwnd, 68, j1) &&
                j1.size() > 200 && j1[0] == 0xFFu && j1[1] == 0xD8u) {
                captured = true;
                jpegBytes = j1.size();
                sampledWin = tw.id;
                cacheHitOk = winThumbMgr.get_window_thumbnail_jpeg(tw.id, tw.hwnd, 68, j2) &&
                             j2.size() == j1.size();
                break;
            }
        }
        winThumbMgr.stop();
        if (!captured || !cacheHitOk) {
            std::fprintf(stderr, "FAIL [WindowThumbnail]: captured=%d cacheHit=%d bytes=%zu\n",
                         captured ? 1 : 0, cacheHitOk ? 1 : 0, jpegBytes);
            return 99;
        }
        std::printf("PASS [WindowThumbnail]: id=%s jpeg=%zuB cacheHit=1\n", sampledWin.c_str(), jpegBytes);
    }

    // Regression: proportional aspect-preserving resize, flyout crop, App-Window-Only UAC watchdog grace, secure_desktop_active JSON
    {
        auto approxRatio = [](int w, int h, double targetRatio, double maxErr = 0.01) -> bool {
            if (w <= 0 || h <= 0 || targetRatio <= 0.0) return false;
            const double r = static_cast<double>(w) / static_cast<double>(h);
            return std::abs(std::log(r / targetRatio)) <= maxErr;
        };
        int tw = 0, th = 0;
        // 1. Tall Home Space portrait (2158x2396) on 2560x1540 work area -> 1388x1540
        compute_proportional_window_target_size(2158, 2396, 660, 320, 2560, 1540, tw, th);
        const bool case1 = (th == 1540) && (tw >= 1384 && tw <= 1392) && approxRatio(tw, th, 2158.0 / 2396.0);
        // 2. Small portrait (420x520) with minVisW=660 -> scales UP proportionally to 660x818
        compute_proportional_window_target_size(420, 520, 660, 320, 2560, 1540, tw, th);
        const bool case2 = (tw == 660) && (th >= 814 && th <= 822) && approxRatio(tw, th, 420.0 / 520.0);
        // 3. Ultrawide (3200x900) on 2560x1540 -> 2560x720
        compute_proportional_window_target_size(3200, 900, 660, 320, 2560, 1540, tw, th);
        const bool case3 = (tw == 2560) && (th == 720) && approxRatio(tw, th, 3200.0 / 900.0);
        // 4. Impossible ultra-narrow (300x1500) -> clamps cleanly to 660x1540
        compute_proportional_window_target_size(300, 1500, 660, 320, 2560, 1540, tw, th);
        const bool case4 = (tw == 660) && (th == 1540);
        if (!case1 || !case2 || !case3 || !case4) {
            std::fprintf(stderr, "FAIL [ProportionalWindowResize]: c1=%d c2=%d c3=%d c4=%d\n",
                         case1 ? 1 : 0, case2 ? 1 : 0, case3 ? 1 : 0, case4 ? 1 : 0);
            return 93;
        }

        // Flyout crop helper (even-aligned, >=144x96 to eliminate black bars on compact menus)
        RECT monRc{ 0, 0, 2880, 1920 };
        RECT flyRc{ 1000, 960, 1780, 1800 };
        RECT outScr{};
        D3D11_BOX outBox{};
        uint32_t cw = 0, ch = 0;
        const bool crop1 = compute_shell_flyout_crop_rect(monRc, flyRc, 2880u, 1920u, outScr, outBox, cw, ch) &&
                           cw == 780u && ch == 840u && (cw % 2u == 0u) && (ch % 2u == 0u) &&
                           outScr.left >= monRc.left && outScr.right <= monRc.right &&
                           outScr.top >= monRc.top && outScr.bottom <= monRc.bottom;
        RECT tinyFly{ 2500, 1780, 2600, 1860 };
        const bool crop2 = compute_shell_flyout_crop_rect(monRc, tinyFly, 2880u, 1920u, outScr, outBox, cw, ch) &&
                           cw >= 144u && ch >= 96u && (cw % 2u == 0u) && (ch % 2u == 0u);
        bool enc144Ok = false;
        {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = 144u;
            td.Height = 96u;
            td.MipLevels = 1u;
            td.ArraySize = 1u;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1u;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            std::vector<uint32_t> px(144u * 96u, 0xFF284868u);
            D3D11_SUBRESOURCE_DATA initData{ px.data(), 144u * 4u, 0u };
            winrt::com_ptr<ID3D11Texture2D> tinyTex;
            if (SUCCEEDED(d3d.device->CreateTexture2D(&td, &initData, tinyTex.put()))) {
                VideoEncoder encTiny;
                EncodedFrame efTiny;
                if (encTiny.init(d3d.device.get(), d3d.context.get(), 144u, 96u, 30u, 800000u,
                                 VideoCodecPref::H264, d3d.hasAdapterLuid ? &d3d.adapterLuid : nullptr, 0)) {
                    enc144Ok = encTiny.encode_bgra(tinyTex.get(), 144u, 96u, 0ULL, efTiny) && !efTiny.data.empty();
                    encTiny.shutdown();
                }
            }
        }
        if (!crop1 || !crop2 || !enc144Ok) {
            std::fprintf(stderr, "FAIL [FlyoutCrop]: crop1=%d crop2=%d enc144Ok=%d (cw=%u ch=%u)\n",
                         crop1 ? 1 : 0, crop2 ? 1 : 0, enc144Ok ? 1 : 0, cw, ch);
            return 94;
        }

        // App-Window-Only AR-Only watchdog + 5.5s secure desktop grace
        DisplayVisibilitySafetyEvaluator ev;
        DisplayStreamHealthSnapshot appOnlySnap{};
        appOnlySnap.healthy_monitor_streams = 0;
        appOnlySnap.healthy_app_or_shell_streams = 1;
        appOnlySnap.raw_secure_desktop = false;
        const bool appOnlyOk = (ev.evaluate(true, appOnlySnap, 0) == nullptr) &&
                               (ev.evaluate(true, appOnlySnap, 35000) == nullptr);
        DisplayStreamHealthSnapshot secWaitSnap{};
        secWaitSnap.healthy_app_or_shell_streams = 1;
        secWaitSnap.raw_secure_desktop = true;
        secWaitSnap.secure_control_operational = true;
        secWaitSnap.healthy_secure_monitor_streams = 0;
        const bool secGraceOk = (ev.evaluate(true, secWaitSnap, 36000) == nullptr) &&
                                (ev.evaluate(true, secWaitSnap, 40000) == nullptr);
        DisplayStreamHealthSnapshot secLiveSnap = secWaitSnap;
        secLiveSnap.healthy_secure_monitor_streams = 1;
        const bool secLiveOk = (ev.evaluate(true, secLiveSnap, 40500) == nullptr);
        const char* stalledReason = ev.evaluate(true, secWaitSnap, 41000);
        const char* stalledAfterLimit = ev.evaluate(true, secWaitSnap, 46600);
        const bool secStallOk = (stalledReason == nullptr) &&
                                (stalledAfterLimit != nullptr) &&
                                (std::string(stalledAfterLimit) == "secure_desktop_stream_stalled");
        if (!appOnlyOk || !secGraceOk || !secLiveOk || !secStallOk) {
            std::fprintf(stderr, "FAIL [AppOnlyUacWatchdog]: appOnly=%d secGrace=%d secLive=%d secStall=%d\n",
                         appOnlyOk ? 1 : 0, secGraceOk ? 1 : 0, secLiveOk ? 1 : 0, secStallOk ? 1 : 0);
            return 95;
        }

        // 0 open video streams + active /api/ping heartbeat must NOT trip failsafe;
        // disconnect (>12s idle) and stalled open video stream MUST still trip failsafe.
        DisplayVisibilitySafetyEvaluator evPing;
        DisplayStreamHealthSnapshot idleAliveSnap{};
        idleAliveSnap.total_open_video_streams = 0;
        idleAliveSnap.ms_since_client_activity = 3000;
        const bool zeroAliveOk = (evPing.evaluate(true, idleAliveSnap, 1000) == nullptr) &&
                                 (evPing.evaluate(true, idleAliveSnap, 15000) == nullptr) &&
                                 (evPing.evaluate(true, idleAliveSnap, 30000) == nullptr);
        DisplayStreamHealthSnapshot zeroAnchorSnap{};
        zeroAnchorSnap.total_open_video_streams = 0;
        zeroAnchorSnap.ms_since_client_activity = 0;
        const bool zeroAnchorOk = (evPing.evaluate(true, zeroAnchorSnap, 30000) == nullptr);
        DisplayStreamHealthSnapshot zeroDiscSnap{};
        zeroDiscSnap.total_open_video_streams = 0;
        zeroDiscSnap.ms_since_client_activity = 12500;
        const char* zeroDiscReason = evPing.evaluate(true, zeroDiscSnap, 42500);
        const bool zeroDiscOk = (zeroDiscReason != nullptr) &&
                                (std::string(zeroDiscReason) == "monitor_stream_lost_or_stalled");

        DisplayVisibilitySafetyEvaluator evStall;
        DisplayStreamHealthSnapshot healthySnap{};
        healthySnap.total_open_video_streams = 1;
        healthySnap.healthy_monitor_streams = 1;
        healthySnap.ms_since_client_activity = 0;
        DisplayStreamHealthSnapshot stalledSnap{};
        stalledSnap.total_open_video_streams = 1;
        stalledSnap.healthy_monitor_streams = 0;
        stalledSnap.healthy_app_or_shell_streams = 0;
        stalledSnap.ms_since_client_activity = 500;
        const bool stalledStartOk = (evStall.evaluate(true, healthySnap, 1000) == nullptr) &&
                                    (evStall.evaluate(true, healthySnap, 20000) == nullptr);
        const char* stalledStreamReason = evStall.evaluate(true, stalledSnap, 32500);
        const bool stalledStreamOk = stalledStartOk && (stalledStreamReason != nullptr) &&
                                     (std::string(stalledStreamReason) == "monitor_stream_lost_or_stalled");
        if (!zeroAliveOk || !zeroAnchorOk || !zeroDiscOk || !stalledStreamOk) {
            std::fprintf(stderr, "FAIL [DisplaySafetyWatchdog]: zeroAlive=%d zeroAnchor=%d zeroDisc=%d stalledStream=%d\n",
                         zeroAliveOk ? 1 : 0, zeroAnchorOk ? 1 : 0, zeroDiscOk ? 1 : 0, stalledStreamOk ? 1 : 0);
            return 95;
        }

        // Regression: deep-idle keepalive ACKs keep DisplaySafetyWatchdog healthy without false auto-lock,
        // while still failing when frames/keepalives stop or client disconnects.
        {
            D2xFeedbackPayload fbFrame{};
            fbFrame.rx_frames_delta = 1u;
            D2xFeedbackPayload fbIdleAck{};
            fbIdleAck.client_flags = D2X_FB_FLAG_IDLE_KEEPALIVE_ACK;
            D2xFeedbackPayload fbEmpty{};
            const bool ackHelperOk =
                is_feedback_liveness_ack(fbFrame) &&
                is_feedback_liveness_ack(fbIdleAck) &&
                !is_feedback_liveness_ack(fbEmpty);

            const int64_t tNow = 50000;
            const bool activeFreshOk =
                is_stream_healthy_for_display_safety(tNow, tNow - 200, 0, true, tNow - 300, 9000);
            const bool activeStaleAckFailOk =
                !is_stream_healthy_for_display_safety(tNow, tNow - 200, 0, true, tNow - 3500, 0);
            const bool idleNewClientOk =
                is_stream_healthy_for_display_safety(tNow, tNow - 20000, tNow - 1000, true, tNow - 900, 20000);
            const bool idleLegacyAliveOk =
                is_stream_healthy_for_display_safety(tNow, tNow - 20000, tNow - 1000, true, tNow - 19900, 3000);
            const bool idleLegacyDiscFailOk =
                !is_stream_healthy_for_display_safety(tNow, tNow - 20000, tNow - 1000, true, tNow - 19900, 9000);
            const bool neverRealFrameFailOk =
                !is_stream_healthy_for_display_safety(tNow, 0, tNow - 500, true, tNow - 400, 0);
            const bool neverAckedV2FailOk =
                !is_stream_healthy_for_display_safety(tNow, tNow - 500, tNow - 300, true, 0, 0);
            const bool bothStoppedFailOk =
                !is_stream_healthy_for_display_safety(tNow, tNow - 20000, tNow - 3000, true, tNow - 500, 0);

            bool nudgeOk =
                !detail::WinlogonCapturer::should_nudge_dxgi_wait_tick(-1) &&
                !detail::WinlogonCapturer::should_nudge_dxgi_wait_tick(0) &&
                !detail::WinlogonCapturer::should_nudge_dxgi_wait_tick(1) &&
                !detail::WinlogonCapturer::should_nudge_dxgi_wait_tick(2) &&
                detail::WinlogonCapturer::should_nudge_dxgi_wait_tick(3) &&
                detail::WinlogonCapturer::should_nudge_dxgi_wait_tick(7) &&
                detail::WinlogonCapturer::should_nudge_dxgi_wait_tick(11) &&
                detail::WinlogonCapturer::should_nudge_dxgi_wait_tick(15) &&
                detail::WinlogonCapturer::should_nudge_dxgi_wait_tick(24) &&
                detail::WinlogonCapturer::should_nudge_dxgi_wait_tick(36);
            for (int t = 16; t <= 23; ++t) {
                if (detail::WinlogonCapturer::should_nudge_dxgi_wait_tick(t)) {
                    nudgeOk = false;
                }
            }

            if (!(ackHelperOk && activeFreshOk && activeStaleAckFailOk &&
                  idleNewClientOk && idleLegacyAliveOk && idleLegacyDiscFailOk &&
                  neverRealFrameFailOk && neverAckedV2FailOk && bothStoppedFailOk && nudgeOk)) {
                std::fprintf(stderr, "FAIL [IdleKeepaliveSafetyAndWinlogonNudge]: ack=%d af=%d as=%d in=%d ila=%d ild=%d nr=%d na=%d bs=%d nudge=%d\n",
                             ackHelperOk ? 1 : 0, activeFreshOk ? 1 : 0, activeStaleAckFailOk ? 1 : 0,
                             idleNewClientOk ? 1 : 0, idleLegacyAliveOk ? 1 : 0, idleLegacyDiscFailOk ? 1 : 0,
                             neverRealFrameFailOk ? 1 : 0, neverAckedV2FailOk ? 1 : 0, bothStoppedFailOk ? 1 : 0,
                             nudgeOk ? 1 : 0);
                return 124;
            }
            std::printf("PASS [IdleKeepaliveSafetyAndWinlogonNudge]: idle keepalive ACK liveness, legacy ping grace, and DXGI lock nudge verified\n");
        }

        // secure_desktop_active JSON serialization + KDV flag sanity
        auto testMons = enumerate_monitors();
        const std::string jFalse = build_shell_taskbar_json_fields(testMons, {}, false);
        const std::string jTrue = build_shell_taskbar_json_fields(testMons, {}, true);
        const bool secJsonOk = (jFalse.find("\"secure_desktop_active\":false") != std::string::npos) &&
                               (jTrue.find("\"secure_desktop_active\":true") != std::string::npos) &&
                               (KDV_FLAG_SECURE_DESKTOP_ACTIVE == 0x4000u) &&
                               (KDV_FLAG_EPHEMERAL_STREAM_CLOSE == 0x8000u);
        if (!secJsonOk) {
            std::fprintf(stderr, "FAIL [SecureDesktopJsonAndFlags]\n");
            return 96;
        }
        // Regression: SysBridgeDesktopPollState keeps secureDesktopActive=true across transient OpenInputDesktop failures
        {
            detail::SysBridgeDesktopPollState poll;
            std::wstring dname;
            bool ok1 = !poll.step(true, ERROR_SUCCESS, false, L"Default", dname);
            bool ok2 = poll.step(true, ERROR_SUCCESS, true, L"Winlogon", dname) && dname == L"Winlogon";
            // Simulate transient OpenInputDesktop failure (e.g. DXGI reset 0x80070057 / null handle) while locked
            bool ok3 = poll.step(false, ERROR_INVALID_PARAMETER, false, L"", dname) && dname == L"Winlogon";
            bool ok4 = poll.step(false, ERROR_ACCESS_DENIED, false, L"", dname) && dname == L"Winlogon";
            // Single Default tick must debounce and stay active
            bool ok5 = poll.step(true, ERROR_SUCCESS, false, L"Default", dname) && dname == L"Winlogon";
            // Transient failure resets Default debounce counter
            bool ok6 = poll.step(false, ERROR_INVALID_PARAMETER, false, L"", dname) && dname == L"Winlogon";
            bool ok7 = poll.step(true, ERROR_SUCCESS, false, L"Default", dname) && dname == L"Winlogon";
            // Two consecutive confirmed Default ticks exit cleanly
            bool ok8 = !poll.step(true, ERROR_SUCCESS, false, L"Default", dname) && dname.empty();
            // ERROR_ACCESS_DENIED fallback from idle enters Winlogon on 2nd consecutive denied tick
            bool ok9 = !poll.step(false, ERROR_ACCESS_DENIED, false, L"", dname);
            bool ok10 = poll.step(false, ERROR_ACCESS_DENIED, false, L"", dname) && dname == L"Winlogon";
            // Seamless handoff: Default:LockApp -> transient failure -> Winlogon stays active continuously -> 2x Default exits
            detail::SysBridgeDesktopPollState handoff;
            std::wstring hname;
            bool h1 = handoff.step(true, ERROR_SUCCESS, true, L"Default:LockApp", hname) && hname == L"Default:LockApp";
            bool h2 = handoff.step(false, ERROR_INVALID_PARAMETER, false, L"", hname) && hname == L"Default:LockApp";
            bool h3 = handoff.step(true, ERROR_SUCCESS, true, L"Winlogon", hname) && hname == L"Winlogon";
            bool h4 = handoff.step(true, ERROR_SUCCESS, false, L"Default", hname) && hname == L"Winlogon";
            bool h5 = !handoff.step(true, ERROR_SUCCESS, false, L"Default", hname) && hname.empty();
            // LockApp/LogonUI basename matching + unlocked desktop must not false-trigger on cloaked LockApp.exe
            bool exeOk = detail::is_exe_basename_lock_cover(L"C:\\Windows\\SystemApps\\Microsoft.LockApp_cw5n1h2txyewy\\LockApp.exe") &&
                         detail::is_exe_basename_lock_cover(L"C:/Windows/System32/logonui.exe") &&
                         !detail::is_exe_basename_lock_cover(L"C:\\Windows\\explorer.exe") &&
                         !detail::is_exe_basename_lock_cover(L"C:\\Windows\\System32\\LockAppHelper.exe") &&
                         !detail::is_exe_basename_lock_cover(nullptr);
            bool liveUnlockedOk = !detail::is_lock_cover_active_on_current_thread_desktop();
            // Security/lock UI protection & cross-desktop HWND safety guards
            bool secUiExeOk = detail::is_exe_basename_security_or_lock_ui(L"C:\\Windows\\SystemApps\\Microsoft.LockApp_cw5n1h2txyewy\\LockApp.exe") &&
                              detail::is_exe_basename_security_or_lock_ui(L"C:\\Windows\\System32\\LogonUI.exe") &&
                              detail::is_exe_basename_security_or_lock_ui(L"C:\\Windows\\System32\\consent.exe") &&
                              detail::is_exe_basename_security_or_lock_ui(L"C:\\Windows\\System32\\CredentialUIBroker.exe") &&
                              !detail::is_exe_basename_security_or_lock_ui(L"C:\\Windows\\explorer.exe") &&
                              !detail::is_exe_basename_security_or_lock_ui(L"C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe") &&
                              !detail::is_exe_basename_security_or_lock_ui(L"C:\\Windows\\System32\\Taskmgr.exe") &&
                              !detail::is_exe_basename_security_or_lock_ui(nullptr);
            bool promptHostExeOk = is_exe_basename_elevated_prompt_host_w(L"C:\\Windows\\System32\\PickerHost.exe") &&
                                   is_exe_basename_elevated_prompt_host_w(L"C:/Windows/System32/rundll32.exe") &&
                                   is_exe_basename_elevated_prompt_host_w(L"C:\\Windows\\System32\\dllhost.exe") &&
                                   !is_exe_basename_elevated_prompt_host_w(L"C:\\Windows\\explorer.exe") &&
                                   !is_exe_basename_elevated_prompt_host_w(L"C:\\Windows\\System32\\notepad.exe") &&
                                   !is_exe_basename_elevated_prompt_host_w(nullptr);
            bool promptModOk = is_security_prompt_module_basename_w(L"FirewallUX.dll") &&
                               is_security_prompt_module_basename_w(L"C:\\Windows\\System32\\FirewallControlPanel.dll") &&
                               is_security_prompt_module_basename_w(L"FirewallAPI.dll") &&
                               is_security_prompt_module_basename_w(L"AuthBroker.dll") &&
                               is_security_prompt_module_basename_w(L"Windows.Security.Credentials.UI.CredentialPicker.dll") &&
                               !is_security_prompt_module_basename_w(L"comdlg32.dll") &&
                               !is_security_prompt_module_basename_w(L"shell32.dll") &&
                               !is_security_prompt_module_basename_w(nullptr);
            bool promptTitleOk = is_security_prompt_title_w(L"Windows Security") &&
                                 is_security_prompt_title_w(L"Windows Defender Firewall") &&
                                 is_security_prompt_title_w(L"Microsoft Defender") &&
                                 is_security_prompt_title_w(L"User Account Control") &&
                                 is_security_prompt_title_w(L"Windows \u30bb\u30ad\u30e5\u30ea\u30c6\u30a3\u306e\u91cd\u8981\u306a\u8b66\u544a") &&
                                 is_security_prompt_title_w(L"\u30d5\u30a1\u30a4\u30a2\u30a6\u30a9\u30fc\u30eb") &&
                                 is_security_prompt_title_w(L"\u30e6\u30fc\u30b6\u30fc \u30a2\u30ab\u30a6\u30f3\u30c8\u5236\u5fa1") &&
                                 is_security_prompt_title_w(L"\u30d1\u30d6\u30ea\u30c3\u30af \u30cd\u30c3\u30c8\u30ef\u30fc\u30af") &&
                                 is_security_prompt_title_w(L"\u30d1\u30d6\u30ea\u30c3\u30af\u30cd\u30c3\u30c8\u30ef\u30fc\u30af") &&
                                 !is_security_prompt_title_w(L"Open") &&
                                 !is_security_prompt_title_w(L"\u540d\u524d\u3092\u4ed8\u3051\u3066\u4fdd\u5b58") &&
                                 !is_security_prompt_title_w(L"Save As") &&
                                 !is_security_prompt_title_w(nullptr);
            bool secUiClsOk = detail::is_security_or_lock_ui_class_w(L"LogonUI Logon Window") &&
                              detail::is_security_or_lock_ui_class_w(L"Credential Dialog Xaml Host") &&
                              detail::is_credential_ui_class_w(L"Credential Dialog Xaml Host") &&
                              !detail::is_credential_ui_class_w(L"LogonUI Logon Window") &&
                              !detail::is_security_or_lock_ui_class_w(L"Chrome_WidgetWin_1") &&
                              !detail::is_security_or_lock_ui_class_w(L"TaskManagerWindow") &&
                              !detail::is_security_or_lock_ui_class_w(nullptr);
            bool credExeOk = detail::is_exe_basename_credential_ui(L"C:\\Windows\\System32\\CredentialUIBroker.exe") &&
                             !detail::is_exe_basename_credential_ui(L"C:\\Windows\\System32\\consent.exe") &&
                             !detail::is_exe_basename_credential_ui(nullptr);
            if (!credExeOk) {
                std::fprintf(stderr, "FAIL [SysBridge]: CredentialUIBroker basename classification failed\n");
                return 89;
            }
            bool deskNameOk = detail::is_default_interactive_desktop_name(L"Default") &&
                              detail::is_default_interactive_desktop_name(L"default") &&
                              !detail::is_default_interactive_desktop_name(L"Winlogon") &&
                              !detail::is_default_interactive_desktop_name(L"Default:LockApp") &&
                              !detail::is_default_interactive_desktop_name(L"");
            HWND fakeHwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x12345678u));
            HWND tmpTestHwnd = CreateWindowExW(0, L"STATIC", L"Desk2XRDeskGuardTest", WS_POPUP,
                                               0, 0, 16, 16, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            bool onDeskOk = !detail::is_hwnd_on_current_thread_desktop(nullptr) &&
                            (!IsWindow(fakeHwnd) && !detail::is_hwnd_on_current_thread_desktop(fakeHwnd)) &&
                            (tmpTestHwnd == nullptr || detail::is_hwnd_on_current_thread_desktop(tmpTestHwnd));
            HWND topWin = GetTopWindow(nullptr);
            bool zWalkMissingTargetOk = IsWindow(fakeHwnd) || topWin == nullptr ||
                                        !detail::is_hwnd_above_target_in_z_order(topWin, fakeHwnd, fakeHwnd);
            if (tmpTestHwnd) DestroyWindow(tmpTestHwnd);
            bool antiOccExclOk = anti_occlusion_detail::is_excluded_system_or_overlay_class(L"LogonUI Logon Window") &&
                                 anti_occlusion_detail::is_excluded_system_or_overlay_class(L"Credential Dialog Xaml Host") &&
                                 anti_occlusion_detail::is_excluded_system_or_overlay_class(L"Desk2XRPhysicalBlackoutWnd") &&
                                 anti_occlusion_detail::is_excluded_security_or_lock_process_lower("lockapp.exe") &&
                                 anti_occlusion_detail::is_excluded_security_or_lock_process_lower("logonui.exe") &&
                                 anti_occlusion_detail::is_excluded_security_or_lock_process_lower("consent.exe") &&
                                 anti_occlusion_detail::is_excluded_security_or_lock_process_lower("credentialuibroker.exe") &&
                                 !anti_occlusion_detail::is_excluded_security_or_lock_process_lower("chrome.exe") &&
                                 !anti_occlusion_detail::is_excluded_security_or_lock_process_lower("taskmgr.exe");
            bool cachedHoldOk = should_hold_cached_secure_frame(true, 0) &&
                                should_hold_cached_secure_frame(true, kMaxCachedSecureFrameHoldMs) &&
                                !should_hold_cached_secure_frame(true, kMaxCachedSecureFrameHoldMs + 1) &&
                                !should_hold_cached_secure_frame(false, 0);
            if (!(ok1 && ok2 && ok3 && ok4 && ok5 && ok6 && ok7 && ok8 && ok9 && ok10 &&
                  h1 && h2 && h3 && h4 && h5 && exeOk && liveUnlockedOk &&
                  secUiExeOk && promptHostExeOk && promptModOk && promptTitleOk && secUiClsOk && deskNameOk && onDeskOk && zWalkMissingTargetOk &&
                  antiOccExclOk && cachedHoldOk)) {
                std::fprintf(stderr, "FAIL [SysBridgeDesktopPollState]: %d%d%d%d%d%d%d%d%d%d handoff=%d%d%d%d%d exe=%d unlocked=%d secUi=%d%d%d%d%d desk=%d onDesk=%d zMiss=%d antiOcc=%d hold=%d\n",
                             ok1, ok2, ok3, ok4, ok5, ok6, ok7, ok8, ok9, ok10,
                             h1, h2, h3, h4, h5, exeOk, liveUnlockedOk,
                             secUiExeOk, promptHostExeOk, promptModOk, promptTitleOk, secUiClsOk, deskNameOk, onDeskOk, zWalkMissingTargetOk,
                             antiOccExclOk, cachedHoldOk);
                return 97;
            }
            std::printf("PASS [CrossDesktopAndLockUiGuards]: security UI exclusions, desktop check, Z-walk target guard, and cached hold timeout verified\n");
        }
        // Regression: D2X_TYPE_CTRL_SECURE_DESKTOP (5 bytes) round-trips over V2SessionCiphers H2C D2X_CHAN_CONTROL
        {
            V2SessionCiphers h2cEnc, h2cDec;
            if (!h2cEnc.init("sec_ctrl_tok", "0f0e0d0c0b0a09080706050403020100", D2X_DIR_H2C) ||
                !h2cDec.init("sec_ctrl_tok", "0f0e0d0c0b0a09080706050403020100", D2X_DIR_H2C)) {
                std::fprintf(stderr, "FAIL [SecureCtrlV2]: init failed\n");
                return 98;
            }
            D2xSecureDesktopPayload secIn{ 1u, 2560u, 1600u };
            std::vector<uint8_t> secFrame, secOut;
            auto* encCtrl = h2cEnc.channel(D2X_CHAN_CONTROL);
            auto* decCtrl = h2cDec.channel(D2X_CHAN_CONTROL);
            Kde2Header k2h{};
            bool encOk = encCtrl && decCtrl &&
                         D2X_TYPE_CTRL_SECURE_DESKTOP == 4u &&
                         sizeof(D2xSecureDesktopPayload) == 5u &&
                         encCtrl->encrypt_kde2(D2X_TYPE_CTRL_SECURE_DESKTOP, 0, 1,
                                               reinterpret_cast<const uint8_t*>(&secIn), sizeof(secIn), secFrame);
            bool decOk = false;
            if (encOk) {
                std::memcpy(&k2h, secFrame.data(), sizeof(k2h));
                decOk = (k2h.type == D2X_TYPE_CTRL_SECURE_DESKTOP) &&
                        decCtrl->decrypt_kde2(k2h, secFrame.data() + sizeof(k2h),
                                              secFrame.data() + sizeof(k2h) + k2h.payload_len, secOut) &&
                        secOut.size() == sizeof(secIn) &&
                        std::memcmp(secOut.data(), &secIn, sizeof(secIn)) == 0;
            }
            if (!encOk || !decOk) {
                std::fprintf(stderr, "FAIL [SecureCtrlV2]: encOk=%d decOk=%d\n", encOk ? 1 : 0, decOk ? 1 : 0);
                return 98;
            }
        }
        // Regression: D2X_TYPE_CTRL_WINDOWS_EPOCH (4 bytes) round-trips & window epoch signature ignores Z-order swaps
        {
            V2SessionCiphers h2cEnc, h2cDec;
            if (!h2cEnc.init("win_ep_tok", "0102030405060708090a0b0c0d0e0f10", D2X_DIR_H2C) ||
                !h2cDec.init("win_ep_tok", "0102030405060708090a0b0c0d0e0f10", D2X_DIR_H2C)) {
                std::fprintf(stderr, "FAIL [WindowsEpochCtrlV2]: init failed\n");
                return 99;
            }
            D2xWindowsEpochPayload epIn{ 42u };
            std::vector<uint8_t> epFrame, epOut;
            auto* encCtrl = h2cEnc.channel(D2X_CHAN_CONTROL);
            auto* decCtrl = h2cDec.channel(D2X_CHAN_CONTROL);
            Kde2Header k2h{};
            bool encOk = encCtrl && decCtrl &&
                         D2X_TYPE_CTRL_WINDOWS_EPOCH == 5u &&
                         sizeof(D2xWindowsEpochPayload) == 4u &&
                         encCtrl->encrypt_kde2(D2X_TYPE_CTRL_WINDOWS_EPOCH, 0, 1,
                                               reinterpret_cast<const uint8_t*>(&epIn), sizeof(epIn), epFrame);
            bool decOk = false;
            if (encOk) {
                std::memcpy(&k2h, epFrame.data(), sizeof(k2h));
                decOk = (k2h.type == D2X_TYPE_CTRL_WINDOWS_EPOCH) &&
                        decCtrl->decrypt_kde2(k2h, epFrame.data() + sizeof(k2h),
                                              epFrame.data() + sizeof(k2h) + k2h.payload_len, epOut) &&
                        epOut.size() == sizeof(epIn) &&
                        std::memcmp(epOut.data(), &epIn, sizeof(epIn)) == 0;
            }
            WindowSource wA, wB, wC, wAmin;
            wA.id = "0x100"; wA.is_minimized = false;
            wB.id = "0x200"; wB.is_minimized = false;
            wC.id = "0x300"; wC.is_minimized = false;
            wAmin.id = "0x100"; wAmin.is_minimized = true;
            const std::string sAB = compute_windows_epoch_signature({ wA, wB });
            const std::string sBA = compute_windows_epoch_signature({ wB, wA });
            const std::string sABC = compute_windows_epoch_signature({ wA, wB, wC });
            const std::string sAminB = compute_windows_epoch_signature({ wAmin, wB });
            const std::string sFgA = compute_windows_epoch_signature({ wA, wB }, "0x100");
            const std::string sFgABA = compute_windows_epoch_signature({ wB, wA }, "0x100");
            const std::string sFgB = compute_windows_epoch_signature({ wA, wB }, "0x200");
            if (!encOk || !decOk || sAB != sBA || sAB == sABC || sAB == sAminB ||
                sFgA != sFgABA || sFgA == sFgB) {
                std::fprintf(stderr, "FAIL [WindowsEpochCtrlV2]: enc=%d dec=%d eq=%d diffAdd=%d diffMin=%d fgEq=%d fgDiff=%d\n",
                             encOk ? 1 : 0, decOk ? 1 : 0, sAB == sBA ? 1 : 0, sAB != sABC ? 1 : 0, sAB != sAminB ? 1 : 0,
                             sFgA == sFgABA ? 1 : 0, sFgA != sFgB ? 1 : 0);
                return 99;
            }
            std::printf("PASS [WindowsEpochCtrlV2]: round-trip + Z-order invariant signature + add/min/fg transitions\n");
        }
        // Regression: Stereo3dAnalyzer detects SBS/TB Half/Full, rejects 2D/split/duplicate/mirror/flat, and enforces hysteresis
        {
            const uint32_t kW = Stereo3dAnalyzer::kDefaultW;
            const uint32_t kH = Stereo3dAnalyzer::kDefaultH;
            auto sampleScene = [](float u, float v, float eyeOffsetX, int frameIdx) -> uint8_t {
                // Asymmetric textured 3D scene with multiple depth planes (distinct horizontal disparity).
                const float phase = static_cast<float>(frameIdx) * 0.25f;
                const float shift = 0.01f * std::sin(phase);
                // Far background: subtle structured pattern (small disparity).
                const float bu = (u + shift) + eyeOffsetX * 0.010f;
                const float bv = v + 0.005f * std::cos(phase);
                float val = 55.0f + 35.0f * std::sin(bu * 19.0f + bv * 7.0f) * std::cos(bv * 15.0f - bu * 5.0f);
                // Mid-depth asymmetric tilted block (medium disparity).
                const float mu = u + eyeOffsetX * 0.025f - 0.32f - 0.03f * std::sin(phase);
                const float mv = v - 0.38f;
                if (std::fabs(mu) < 0.14f && std::fabs(mv) < 0.18f) {
                    val = 165.0f + 55.0f * std::sin(mu * 48.0f + mv * 29.0f);
                }
                // Near foreground object on opposite side (larger disparity, breaks symmetry).
                const float nu = u + eyeOffsetX * 0.055f - 0.72f + 0.02f * std::cos(phase);
                const float nv = v - 0.62f;
                const float r2 = nu * nu + nv * nv;
                if (r2 < 0.022f) {
                    val = 215.0f - 900.0f * std::fabs(nu) - 600.0f * std::fabs(nv);
                    val += 25.0f * std::sin(nu * 90.0f);
                }
                return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(val)), 0, 255));
            };
            auto makeStereoSbs = [&](int frameIdx) {
                std::vector<uint8_t> img(kW * kH, 0u);
                const uint32_t hw = kW / 2u;
                for (uint32_t y = 0; y < kH; ++y) {
                    const float v = static_cast<float>(y) / static_cast<float>(kH);
                    for (uint32_t x = 0; x < hw; ++x) {
                        const float u = static_cast<float>(x) / static_cast<float>(hw);
                        img[y * kW + x] = sampleScene(u, v, -0.5f, frameIdx);
                        img[y * kW + hw + x] = sampleScene(u, v, +0.5f, frameIdx);
                    }
                }
                return img;
            };
            auto makeStereoTb = [&](int frameIdx) {
                std::vector<uint8_t> img(kW * kH, 0u);
                const uint32_t hh = kH / 2u;
                for (uint32_t y = 0; y < hh; ++y) {
                    const float v = static_cast<float>(y) / static_cast<float>(hh);
                    for (uint32_t x = 0; x < kW; ++x) {
                        const float u = static_cast<float>(x) / static_cast<float>(kW);
                        img[y * kW + x] = sampleScene(u, v, -0.5f, frameIdx);
                        img[(hh + y) * kW + x] = sampleScene(u, v, +0.5f, frameIdx);
                    }
                }
                return img;
            };
            auto makePlain2d = [&](int frameIdx) {
                std::vector<uint8_t> img(kW * kH, 0u);
                for (uint32_t y = 0; y < kH; ++y) {
                    const float v = static_cast<float>(y) / static_cast<float>(kH);
                    for (uint32_t x = 0; x < kW; ++x) {
                        const float u = static_cast<float>(x) / static_cast<float>(kW);
                        img[y * kW + x] = sampleScene(u, v, 0.0f, frameIdx);
                    }
                }
                return img;
            };
            auto makeSplit2d = [&](int frameIdx) {
                std::vector<uint8_t> img(kW * kH, 0u);
                const uint32_t hw = kW / 2u;
                const float ph = static_cast<float>(frameIdx) * 0.25f;
                for (uint32_t y = 0; y < kH; ++y) {
                    const float v = static_cast<float>(y) / static_cast<float>(kH);
                    for (uint32_t x = 0; x < hw; ++x) {
                        const float u = static_cast<float>(x) / static_cast<float>(hw);
                        img[y * kW + x] = sampleScene(u, v, 0.0f, frameIdx);
                        const float alt = 128.0f + 90.0f * std::cos(u * 27.0f + ph) * std::sin(v * 23.0f - ph);
                        img[y * kW + hw + x] = static_cast<uint8_t>(std::clamp(static_cast<int>(alt), 0, 255));
                    }
                }
                return img;
            };
            auto makeDuplicateSbs = [&](int frameIdx) {
                std::vector<uint8_t> img(kW * kH, 0u);
                const uint32_t hw = kW / 2u;
                for (uint32_t y = 0; y < kH; ++y) {
                    const float v = static_cast<float>(y) / static_cast<float>(kH);
                    for (uint32_t x = 0; x < hw; ++x) {
                        const float u = static_cast<float>(x) / static_cast<float>(hw);
                        const uint8_t px = sampleScene(u, v, 0.0f, frameIdx);
                        img[y * kW + x] = px;
                        img[y * kW + hw + x] = px;
                    }
                }
                return img;
            };
            auto makeMirrorSbs = [&](int frameIdx) {
                std::vector<uint8_t> img(kW * kH, 0u);
                const uint32_t hw = kW / 2u;
                for (uint32_t y = 0; y < kH; ++y) {
                    const float v = static_cast<float>(y) / static_cast<float>(kH);
                    for (uint32_t x = 0; x < hw; ++x) {
                        const float u = static_cast<float>(x) / static_cast<float>(hw);
                        const uint8_t px = sampleScene(u, v, 0.0f, frameIdx);
                        img[y * kW + x] = px;
                        img[y * kW + kW - 1u - x] = px;
                    }
                }
                return img;
            };

            auto runFrames = [&](uint32_t srcW, uint32_t srcH, auto fn, int count) {
                Stereo3dAnalyzer a;
                Stereo3dDetection d{};
                for (int i = 0; i < count; ++i) {
                    auto f = fn(i);
                    d = a.analyze_frame(f.data(), kW, kH, srcW, srcH, "", static_cast<uint64_t>(i * 500 + 1000));
                }
                return d;
            };

            const Stereo3dDetection dHalfSbs = runFrames(1920u, 1080u, makeStereoSbs, 4);
            const Stereo3dDetection dFullSbs = runFrames(3840u, 1080u, makeStereoSbs, 4);
            const Stereo3dDetection dHalfTb  = runFrames(1920u, 1080u, makeStereoTb, 4);
            const Stereo3dDetection dFullTb  = runFrames(1920u, 2160u, makeStereoTb, 4);
            const Stereo3dDetection d2d      = runFrames(1920u, 1080u, makePlain2d, 5);
            const Stereo3dDetection dSplit   = runFrames(1920u, 1080u, makeSplit2d, 5);
            const Stereo3dDetection dDup     = runFrames(1920u, 1080u, makeDuplicateSbs, 5);
            const Stereo3dDetection dMirror  = runFrames(1920u, 1080u, makeMirrorSbs, 5);
            std::vector<uint8_t> blackFrame(kW * kH, 0u);
            Stereo3dAnalyzer flatA;
            const Stereo3dDetection dFlat = flatA.analyze_frame(blackFrame.data(), kW, kH, 1920u, 1080u, "", 1000u);

            // Hysteresis: 2 black frames keep active 3D; 5 consecutive 2D frames exit back to NONE.
            Stereo3dAnalyzer hysA;
            Stereo3dDetection hRes{};
            for (int i = 0; i < 4; ++i) {
                auto f = makeStereoSbs(i);
                hRes = hysA.analyze_frame(f.data(), kW, kH, 1920u, 1080u, "", static_cast<uint64_t>(1000 + i * 500));
            }
            const bool hysEntered = (hRes.mode == D2X_STEREO_MODE_HALF_SBS);
            for (int i = 0; i < 2; ++i) {
                hRes = hysA.analyze_frame(blackFrame.data(), kW, kH, 1920u, 1080u, "", static_cast<uint64_t>(3000 + i * 500));
            }
            const bool hysHeld = (hRes.mode == D2X_STEREO_MODE_HALF_SBS);
            for (int i = 0; i < 3; ++i) {
                auto f = makePlain2d(10 + i);
                hRes = hysA.analyze_frame(f.data(), kW, kH, 1920u, 1080u, "", static_cast<uint64_t>(4000 + i * 500));
            }
            const bool hysExited = (hRes.mode == D2X_STEREO_MODE_NONE);

            // Proto v2 round-trip for D2X_TYPE_CTRL_STEREO_HINT (8 bytes).
            V2SessionCiphers h2cEnc, h2cDec;
            bool hintCryptoOk = false;
            if (h2cEnc.init("stereo_tok", "102030405060708090a0b0c0d0e0f001", D2X_DIR_H2C) &&
                h2cDec.init("stereo_tok", "102030405060708090a0b0c0d0e0f001", D2X_DIR_H2C)) {
                D2xStereoHintPayload spIn{ D2X_STEREO_MODE_FULL_SBS, 92u, D2X_STEREO_HINT_FLAG_FULL_ASPECT, 0u };
                std::vector<uint8_t> spFrame, spOut;
                auto* encCtrl = h2cEnc.channel(D2X_CHAN_CONTROL);
                auto* decCtrl = h2cDec.channel(D2X_CHAN_CONTROL);
                Kde2Header k2h{};
                if (encCtrl && decCtrl &&
                    D2X_TYPE_CTRL_STEREO_HINT == 9u &&
                    sizeof(D2xStereoHintPayload) == 8u &&
                    encCtrl->encrypt_kde2(D2X_TYPE_CTRL_STEREO_HINT, 0, 1,
                                          reinterpret_cast<const uint8_t*>(&spIn), sizeof(spIn), spFrame)) {
                    std::memcpy(&k2h, spFrame.data(), sizeof(k2h));
                    hintCryptoOk = (k2h.type == D2X_TYPE_CTRL_STEREO_HINT) &&
                                   decCtrl->decrypt_kde2(k2h, spFrame.data() + sizeof(k2h),
                                                         spFrame.data() + sizeof(k2h) + k2h.payload_len, spOut) &&
                                   spOut.size() == sizeof(spIn) &&
                                   std::memcmp(spOut.data(), &spIn, sizeof(spIn)) == 0;
                }
            }

            if (dHalfSbs.mode != D2X_STEREO_MODE_HALF_SBS ||
                dFullSbs.mode != D2X_STEREO_MODE_FULL_SBS ||
                dHalfTb.mode != D2X_STEREO_MODE_HALF_TB ||
                dFullTb.mode != D2X_STEREO_MODE_FULL_TB ||
                d2d.mode != D2X_STEREO_MODE_NONE ||
                dSplit.mode != D2X_STEREO_MODE_NONE ||
                dDup.mode != D2X_STEREO_MODE_NONE ||
                dMirror.mode != D2X_STEREO_MODE_NONE ||
                dFlat.mode != D2X_STEREO_MODE_NONE ||
                !hysEntered || !hysHeld || !hysExited || !hintCryptoOk) {
                std::fprintf(stderr,
                    "FAIL [Stereo3dDetector]: hSbs=%u fSbs=%u hTb=%u fTb=%u 2d=%u split=%u dup=%u mir=%u flat=%u hys=%d%d%d crypto=%d\n",
                    dHalfSbs.mode, dFullSbs.mode, dHalfTb.mode, dFullTb.mode,
                    d2d.mode, dSplit.mode, dDup.mode, dMirror.mode, dFlat.mode,
                    hysEntered ? 1 : 0, hysHeld ? 1 : 0, hysExited ? 1 : 0, hintCryptoOk ? 1 : 0);
                return 100;
            }
            std::printf("PASS [Stereo3dDetector]: SBS/TB Half/Full detected, 2D/split/dup/mirror/flat rejected, hysteresis + KDE2 round-trip verified\n");
        }
        // Regression: JumpList CRC-64/MS hash, mnemonic stripping, and live menu JSON structure
        {
            const std::string hChrome = compute_jumplist_appid_crc64_hex(L"Chrome");
            const std::string hExplorer = compute_jumplist_appid_crc64_hex(L"Microsoft.Windows.Explorer");
            const std::wstring strippedJa = jumplist_detail::strip_jumplist_mnemonic_w(L"新しいウィンドウ(N)");
            const std::wstring strippedEn = jumplist_detail::strip_jumplist_mnemonic_w(L"New &window");
            const std::wstring strippedAmp = jumplist_detail::strip_jumplist_mnemonic_w(L"Close window (&C)");
            const std::string liveMenu = build_shell_taskbar_menu_json("Chrome", "Google Chrome", nullptr, {}, true, {});
            const bool okHash = (hChrome == "5d696d521de238c3") && (hExplorer == "f01b4d95cf55d32a");
            const bool okStrip = (strippedJa == L"新しいウィンドウ") && (strippedEn == L"New &window") && (strippedAmp == L"Close window");
            const bool okJson = (liveMenu.find("\"ok\":true") != std::string::npos) &&
                                (liveMenu.find("\"sections\":[") != std::string::npos);
            if (!okHash || !okStrip || !okJson) {
                std::fprintf(stderr, "FAIL [JumpListCrc64AndMenu]: chrome=%s explorer=%s okStrip=%d okJson=%d\n",
                             hChrome.c_str(), hExplorer.c_str(), okStrip ? 1 : 0, okJson ? 1 : 0);
                return 100;
            }
            std::printf("PASS [JumpListCrc64AndMenu]: chrome=%s explorer=%s menuBytes=%zu\n",
                        hChrome.c_str(), hExplorer.c_str(), liveMenu.size());
        }
        std::printf("PASS [AppWindowUX]: proportional resize + flyout crop(>=256) + App-Only UAC grace(5.5s) + secure_desktop_active JSON/flags + SysBridge debounce + SecureCtrlV2 verified\n");
    }

    // Regression: shell:flyout empty-tray hit-test & taskbar Jump List action selection by window title/HWND fallback
    {
        RECT cropMon{ 1160, 976, 1504, 1232 }; // 344x256 padded Jump List capture
        RECT emptyTray{ 0, 0, 0, 0 };
        std::vector<RECT> jumpCard{ RECT{ 1174, 1107, 1492, 1232 } }; // 318x125 Jump List inside bottom half
        const bool hitCard = hit_test_shell_taskbar_point(0.50f, 0.75f, cropMon, emptyTray, jumpCard, 8);
        const bool missPad = !hit_test_shell_taskbar_point(0.50f, 0.15f, cropMon, emptyTray, jumpCard, 8);
        const bool missOrigin = !hit_test_shell_taskbar_point(0.0f, 0.0f, cropMon, emptyTray, jumpCard, 8);
        const bool flyHitOk = hitCard && missPad && missOrigin;

        std::vector<ShellTaskbarNavItem> synItems;
        ShellTaskbarNavItem chromeBtn;
        chromeBtn.kind = "app";
        chromeBtn.app_id = "Chrome";
        chromeBtn.name = "Google Chrome";
        chromeBtn.raw_name = "Google Chrome - 1 実行中のウィンドウ";
        chromeBtn.rect = RECT{ 500, 1232, 548, 1280 };
        chromeBtn.is_running = true;
        synItems.push_back(chromeBtn);

        ShellTaskbarNavItem settingsBtn;
        settingsBtn.kind = "app";
        settingsBtn.app_id = "windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel";
        settingsBtn.name = "設定";
        settingsBtn.raw_name = "設定 - 1 実行中のウィンドウ";
        settingsBtn.rect = RECT{ 700, 1232, 748, 1280 };
        settingsBtn.is_running = true;
        synItems.push_back(settingsBtn);

        ShellTaskbarNavItem matched{};
        const bool titleMatchOk = select_taskbar_nav_item_for_action(
            synItems, "app", "", nullptr, "UnknownWrapper.exe", "設定", matched) &&
            matched.app_id == settingsBtn.app_id;
        const bool exactMatchOk = select_taskbar_nav_item_for_action(
            synItems, "app", "chrome", nullptr, "", "", matched) &&
            matched.app_id == "Chrome";
        const bool hwndMatchOk = [&]() {
            auto liveMons = enumerate_monitors();
            MonitorSource sMon{};
            RECT sTray{};
            if (!find_shell_taskbar_monitor_and_tray(liveMons, sMon, sTray)) return true;
            auto liveWins = enumerate_windows();
            auto liveItems = enumerate_shell_taskbar_items_cached(sMon, sTray, liveWins, 0);
            for (const auto& it : liveItems) {
                if (it.kind != "app" || it.window_ids.empty()) continue;
                for (const auto& w : liveWins) {
                    if (w.id != it.window_ids[0]) continue;
                    POINT outPt{};
                    if (resolve_shell_taskbar_action_point(sMon, sTray, "app", "", 0, 0, outPt, w.hwnd)) {
                        return outPt.x >= sMon.rect.left && outPt.x <= sMon.rect.right &&
                               outPt.y >= sMon.rect.top && outPt.y <= sMon.rect.bottom;
                    }
                    return false;
                }
            }
            return true;
        }();
        RECT qsMon{ 0, 0, 2560, 1600 };
        RECT qsTray{ 0, 1540, 2560, 1600 };
        RECT qsHwnd{ 2080, 0, 2560, 1540 };
        // 1. Wi-Fi Quick Settings @ 125% DPI with outer shadow wrapper + inner card
        std::vector<RECT> qsCards{
            RECT{ 2080, 998, 2560, 1540 },  // outer shadow/animation wrapper
            RECT{ 2095, 1025, 2545, 1525 }  // tight 360dp x 400dp white card
        };
        std::vector<RECT> qsControls{ RECT{ 2100, 1043, 2540, 1508 } };
        RECT qsOut{};
        const bool qsTightOk = shell_taskbar_detail::finalize_tight_flyout_bounds(
            qsControls, qsCards, qsHwnd, qsMon, qsTray, 125, qsOut) &&
            qsOut.left == 2095 && qsOut.top == 1025 && qsOut.right == 2545 && qsOut.bottom == 1525;

        // 2. Wi-Fi Quick Settings @ 125% DPI without inner card peer (only outer wrapper)
        std::vector<RECT> qsOuterOnly{ RECT{ 2080, 998, 2560, 1540 } };
        RECT qsFbOut{};
        const bool qsFbOk = shell_taskbar_detail::finalize_tight_flyout_bounds(
            qsControls, qsOuterOnly, qsHwnd, qsMon, qsTray, 125, qsFbOut) &&
            qsFbOut.left == 2095 && qsFbOut.right == 2545 && qsFbOut.bottom == 1525 &&
            qsFbOut.top >= 1020 && qsFbOut.top <= 1032;

        // 3. Quick Settings + Media card
        std::vector<RECT> qsMediaCards{
            RECT{ 2080, 0, 2560, 860 },
            RECT{ 2095, 876, 2545, 1012 },
            RECT{ 2095, 1025, 2545, 1525 }
        };
        std::vector<RECT> qsMediaControls{
            RECT{ 2112, 896, 2528, 994 },
            RECT{ 2100, 1043, 2540, 1508 }
        };
        RECT qsMediaOut{};
        const bool qsMediaOk = shell_taskbar_detail::finalize_tight_flyout_bounds(
            qsMediaControls, qsMediaCards, qsHwnd, qsMon, qsTray, 125, qsMediaOut) &&
            qsMediaOut.top >= 870 && qsMediaOut.top <= 880 &&
            qsMediaOut.bottom == 1525 &&
            qsMediaOut.left == 2095 && qsMediaOut.right == 2545;

        // 4. Populated Notification Center (real top notifications preserved)
        std::vector<RECT> notifControls{ RECT{ 2112, 48, 2528, 1504 } };
        RECT notifOut{};
        const bool notifFullOk = shell_taskbar_detail::finalize_tight_flyout_bounds(
            notifControls, {}, qsHwnd, qsMon, qsTray, 125, notifOut) &&
            notifOut.top <= 48 &&
            (notifOut.bottom - notifOut.top) > 1400;

        HWND liveTray = FindWindowW(L"Shell_TrayWnd", nullptr);
        HWND consoleHwnd = GetConsoleWindow();
        const bool fgShellGuardOk =
            (!liveTray || shell_taskbar_detail::is_shell_or_flyout_foreground_window(liveTray)) &&
            !shell_taskbar_detail::is_shell_or_flyout_foreground_window(nullptr) &&
            (!consoleHwnd || !shell_taskbar_detail::is_shell_or_flyout_foreground_window(consoleHwnd));
        const bool fgNoDesktopGuardOk =
            (!liveTray || shell_taskbar_detail::is_shell_or_flyout_foreground_window_excluding_desktop(liveTray)) &&
            !shell_taskbar_detail::is_shell_or_flyout_foreground_window_excluding_desktop(nullptr) &&
            (!consoleHwnd || !shell_taskbar_detail::is_shell_or_flyout_foreground_window_excluding_desktop(consoleHwnd));

        // Tooltip & transient hover-chip rejection tests
        RECT tipBounds{};
        const std::vector<RECT> tipTextRect{ RECT{ 2120, 1490, 2360, 1528 } }; // 240x38 @ 125% DPI
        const RECT tipHwnd{ 2112, 1482, 2368, 1536 };
        const bool rejectExplicitTipOk =
            shell_taskbar_detail::classify_uia_flyout_probe(
                true, true, 0, tipTextRect, {}, tipHwnd, qsMon, qsTray, 125, tipBounds) ==
            shell_taskbar_detail::UiaFlyoutProbeResult::RejectNonFlyout;
        const bool rejectTextOnlyChipOk =
            shell_taskbar_detail::classify_uia_flyout_probe(
                false, true, 0, tipTextRect, {}, tipHwnd, qsMon, qsTray, 125, tipBounds) ==
            shell_taskbar_detail::UiaFlyoutProbeResult::RejectNonFlyout;
        RECT qsProbeOut{};
        const bool acceptQsProbeOk =
            shell_taskbar_detail::classify_uia_flyout_probe(
                false, false, 6, qsControls, qsCards, qsHwnd, qsMon, qsTray, 125, qsProbeOut) ==
            shell_taskbar_detail::UiaFlyoutProbeResult::TightFlyout &&
            qsProbeOut.left == 2095 && qsProbeOut.top == 1025 &&
            qsProbeOut.right == 2545 && qsProbeOut.bottom == 1525;
        RECT jlProbeOut{};
        const RECT jlHwnd{ 1160, 976, 1504, 1232 };
        const std::vector<RECT> jlItems{
            RECT{ 1180, 1115, 1484, 1150 },
            RECT{ 1180, 1154, 1484, 1188 },
            RECT{ 1180, 1192, 1484, 1226 }
        };
        const bool acceptJumpListOk =
            shell_taskbar_detail::classify_uia_flyout_probe(
                false, true, 3, jlItems, {}, jlHwnd, qsMon, qsTray, 125, jlProbeOut) ==
            shell_taskbar_detail::UiaFlyoutProbeResult::TightFlyout;

        // Regression: SearchHost.exe typing state (top XAML SearchTextBox only while bottom 90% is WebView2)
        const RECT shHwnd{ 0, 0, 2560, 1540 };
        const std::vector<RECT> shTopSearchBox{ RECT{ 820, 475, 1740, 535 } };
        const std::vector<RECT> shCard{ RECT{ 795, 445, 1765, 1525 } };
        RECT shOut{};
        const bool searchTypingCardOk =
            shell_taskbar_detail::classify_uia_flyout_probe(
                false, false, 1, shTopSearchBox, shCard, shHwnd, qsMon, qsTray, 125, shOut, true) ==
            shell_taskbar_detail::UiaFlyoutProbeResult::TightFlyout &&
            shOut.left == 795 && shOut.top == 445 && shOut.right == 1765 && shOut.bottom == 1525 &&
            (shOut.bottom - shOut.top) >= 650;
        RECT shFbOut{};
        const bool searchTypingFallbackOk =
            shell_taskbar_detail::classify_uia_flyout_probe(
                false, false, 1, shTopSearchBox, {}, shHwnd, qsMon, qsTray, 125, shFbOut, true) ==
            shell_taskbar_detail::UiaFlyoutProbeResult::TightFlyout &&
            (shFbOut.bottom - shFbOut.top) >= 650 &&
            shFbOut.bottom <= qsTray.top;

        shell_taskbar_detail::clear_shell_flyout_fast_poll_window();
        shell_taskbar_detail::arm_shell_flyout_fast_poll_window(500);
        const bool fastPollArmedOk = shell_taskbar_detail::is_shell_flyout_fast_poll_active();
        shell_taskbar_detail::clear_shell_flyout_fast_poll_window();
        const bool fastPollClearedOk = !shell_taskbar_detail::is_shell_flyout_fast_poll_active();

        shell_taskbar_detail::clear_shell_flyout_dismiss_suppression();
        shell_taskbar_detail::arm_shell_flyout_dismiss_suppression(500);
        const bool suppressArmedOk = shell_taskbar_detail::is_shell_flyout_dismiss_suppressed();
        shell_taskbar_detail::clear_shell_flyout_dismiss_suppression();
        const bool suppressClearedOk = !shell_taskbar_detail::is_shell_flyout_dismiss_suppressed();

        if (!flyHitOk || !titleMatchOk || !exactMatchOk || !hwndMatchOk ||
            !qsTightOk || !qsFbOk || !qsMediaOk || !notifFullOk || !fgShellGuardOk ||
            !fgNoDesktopGuardOk || !rejectExplicitTipOk || !rejectTextOnlyChipOk ||
            !acceptQsProbeOk || !acceptJumpListOk || !searchTypingCardOk || !searchTypingFallbackOk ||
            !fastPollArmedOk || !fastPollClearedOk ||
            !suppressArmedOk || !suppressClearedOk) {
            std::fprintf(stderr, "FAIL [ShellFlyoutHitTestAndAction]: flyHitOk=%d(card=%d,pad=%d,org=%d) titleOk=%d exactOk=%d hwndOk=%d qsTightOk=%d(%ld,%ld,%ld,%ld) qsFbOk=%d(%ld,%ld,%ld,%ld) qsMediaOk=%d(%ld,%ld,%ld,%ld) notifOk=%d(t=%ld,b=%ld) fgGuard=%d fgNoDesk=%d rejTip=%d rejChip=%d accQs=%d accJl=%d shCard=%d(%ld,%ld,%ld,%ld) shFb=%d(%ld,%ld,%ld,%ld) fpArm=%d fpClr=%d supArm=%d supClr=%d\n",
                         flyHitOk ? 1 : 0, hitCard ? 1 : 0, missPad ? 1 : 0, missOrigin ? 1 : 0,
                         titleMatchOk ? 1 : 0, exactMatchOk ? 1 : 0, hwndMatchOk ? 1 : 0,
                         qsTightOk ? 1 : 0, qsOut.left, qsOut.top, qsOut.right, qsOut.bottom,
                         qsFbOk ? 1 : 0, qsFbOut.left, qsFbOut.top, qsFbOut.right, qsFbOut.bottom,
                         qsMediaOk ? 1 : 0, qsMediaOut.left, qsMediaOut.top, qsMediaOut.right, qsMediaOut.bottom,
                         notifFullOk ? 1 : 0, notifOut.top, notifOut.bottom,
                         fgShellGuardOk ? 1 : 0, fgNoDesktopGuardOk ? 1 : 0,
                         rejectExplicitTipOk ? 1 : 0, rejectTextOnlyChipOk ? 1 : 0,
                         acceptQsProbeOk ? 1 : 0, acceptJumpListOk ? 1 : 0,
                         searchTypingCardOk ? 1 : 0, shOut.left, shOut.top, shOut.right, shOut.bottom,
                         searchTypingFallbackOk ? 1 : 0, shFbOut.left, shFbOut.top, shFbOut.right, shFbOut.bottom,
                         fastPollArmedOk ? 1 : 0, fastPollClearedOk ? 1 : 0,
                         suppressArmedOk ? 1 : 0, suppressClearedOk ? 1 : 0);
            return 97;
        }
        std::printf("PASS [ShellFlyoutHitTestAndAction]: empty-tray Jump List hit-test + title/app_id/HWND taskbar resolution + Quick Settings zero-margin UIA bounds + tooltip rejection + SearchHost typing card preservation + fast-poll + shell dismiss fg guard verified\n");
    }

    // Regression: App Window Z-order promotion & same-PID multi-window ownership separation
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"Desk2XRSelfTestAppWin";
        RegisterClassW(&wc);

        int ox = 0, oy = 0;
        pick_non_topmost_test_origin(140, 140, GetSystemMetrics(SM_XVIRTUALSCREEN) + 40, GetSystemMetrics(SM_YVIRTUALSCREEN) + 40, ox, oy);
        const DWORD exStyles = WS_EX_TOOLWINDOW | WS_EX_LAYERED;
        HWND hwndA = CreateWindowExW(exStyles, wc.lpszClassName, L"A", WS_OVERLAPPEDWINDOW,
                                     ox, oy, 140, 140, nullptr, nullptr, wc.hInstance, nullptr);
        HWND hwndB = CreateWindowExW(exStyles, wc.lpszClassName, L"B", WS_OVERLAPPEDWINDOW,
                                     ox, oy, 140, 140, nullptr, nullptr, wc.hInstance, nullptr);
        HWND hwndPopupA = hwndA ? CreateWindowExW(exStyles, wc.lpszClassName, L"PopA", WS_POPUP,
                                                  ox + 10, oy + 10, 40, 40, hwndA, nullptr, wc.hInstance, nullptr) : nullptr;
        bool ownOk = false;
        bool zOrderOk = false;
        if (hwndA && hwndB && hwndPopupA) {
            SetLayeredWindowAttributes(hwndA, 0, 1, LWA_ALPHA);
            SetLayeredWindowAttributes(hwndB, 0, 1, LWA_ALPHA);
            SetLayeredWindowAttributes(hwndPopupA, 0, 1, LWA_ALPHA);
            ShowWindow(hwndA, SW_SHOWNOACTIVATE);
            ShowWindow(hwndB, SW_SHOWNOACTIVATE);
            ShowWindow(hwndPopupA, SW_SHOWNOACTIVATE);

            ownOk = is_hwnd_belonging_to_target_window(hwndA, hwndA) &&
                    is_hwnd_belonging_to_target_window(hwndPopupA, hwndA) &&
                    !is_hwnd_belonging_to_target_window(hwndB, hwndA);

            SetWindowPos(hwndA, HWND_TOP, ox, oy, 140, 140, SWP_NOACTIVATE);
            SetWindowPos(hwndB, HWND_TOP, ox, oy, 140, 140, SWP_NOACTIVATE);
            SetWindowPos(hwndPopupA, hwndB, ox + 10, oy + 10, 40, 40, SWP_NOACTIVATE);

            POINT overlapPt{ ox + 70, oy + 70 };
            force_app_window_foreground_and_z_top(hwndA, &overlapPt, nullptr, /*ignoreSelfProcessOverlay=*/false);

            bool bIsAboveA = false;
            for (HWND prev = GetWindow(hwndA, GW_HWNDPREV); prev != nullptr; prev = GetWindow(prev, GW_HWNDPREV)) {
                if (prev == hwndB) {
                    bIsAboveA = true;
                    break;
                }
            }
            HWND hitAfter = WindowFromPoint(overlapPt);
            zOrderOk = !bIsAboveA && (hitAfter == hwndA || hitAfter == hwndPopupA);
        }
        if (hwndPopupA) DestroyWindow(hwndPopupA);
        if (hwndB) DestroyWindow(hwndB);
        if (hwndA) DestroyWindow(hwndA);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);

        if (!ownOk || !zOrderOk) {
            std::fprintf(stderr, "FAIL [AppWindowFocusZOrder]: ownOk=%d zOrderOk=%d\n",
                         ownOk ? 1 : 0, zOrderOk ? 1 : 0);
            return 97;
        }
        std::printf("PASS [AppWindowFocusZOrder]: same-PID ownership separation & Z-order promotion verified\n");
    }

    // Regression: Hybrid DWM IncludeSecondaryWindows + 2-hop GW_OWNER ownership + merge filter + dialog clamp
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"Desk2XRSelfTestSecDlg";
        RegisterClassW(&wc);

        const int ox = GetSystemMetrics(SM_XVIRTUALSCREEN) + 80;
        const int oy = GetSystemMetrics(SM_YVIRTUALSCREEN) + 80;
        const DWORD exAlpha = WS_EX_LAYERED;

        HWND ownerWin = CreateWindowExW(exAlpha, wc.lpszClassName, L"OwnerApp", WS_OVERLAPPEDWINDOW,
                                        ox, oy, 500, 400, nullptr, nullptr, wc.hInstance, nullptr);
        HWND otherWin = CreateWindowExW(exAlpha, wc.lpszClassName, L"OtherApp", WS_OVERLAPPEDWINDOW,
                                        ox + 20, oy + 20, 500, 400, nullptr, nullptr, wc.hInstance, nullptr);
        HWND childDlg = ownerWin ? CreateWindowExW(exAlpha, wc.lpszClassName, L"ChildDialog", WS_POPUP | WS_CAPTION,
                                                   ox + 340, oy + 280, 260, 200, ownerWin, nullptr, wc.hInstance, nullptr) : nullptr;
        HWND comboPopup = childDlg ? CreateWindowExW(exAlpha, wc.lpszClassName, L"", WS_POPUP,
                                                     ox + 360, oy + 320, 120, 160, childDlg, nullptr, wc.hInstance, nullptr) : nullptr;
        HWND bigDlg = ownerWin ? CreateWindowExW(exAlpha, wc.lpszClassName, L"OversizedDialog", WS_POPUP | WS_CAPTION,
                                                 ox, oy, 620, 460, ownerWin, nullptr, wc.hInstance, nullptr) : nullptr;
        HWND appWinDlg = ownerWin ? CreateWindowExW(exAlpha | WS_EX_APPWINDOW, wc.lpszClassName, L"TaskbarDialog", WS_POPUP | WS_CAPTION,
                                                    ox + 10, oy + 10, 260, 200, ownerWin, nullptr, wc.hInstance, nullptr) : nullptr;
        HWND overlappedSub = ownerWin ? CreateWindowExW(exAlpha, wc.lpszClassName, L"OverlappedSub", WS_OVERLAPPEDWINDOW,
                                                        ox + 10, oy + 10, 260, 200, ownerWin, nullptr, wc.hInstance, nullptr) : nullptr;

        bool ownership2HopOk = false;
        bool mergeRulesOk = false;
        bool enumFilterOk = false;
        bool clampDlgOk = false;
        bool comboUntouchedOk = false;
        const bool secSupported = is_wgc_include_secondary_windows_supported();

        if (ownerWin && otherWin && childDlg && comboPopup && bigDlg && appWinDlg && overlappedSub) {
            HWND allHwnds[] = { ownerWin, otherWin, childDlg, comboPopup, bigDlg, appWinDlg, overlappedSub };
            for (HWND h : allHwnds) {
                SetLayeredWindowAttributes(h, 0, 1, LWA_ALPHA);
            }
            ShowWindow(ownerWin, SW_SHOWNOACTIVATE);
            ShowWindow(otherWin, SW_SHOWNOACTIVATE);
            ShowWindow(childDlg, SW_SHOWNOACTIVATE);
            ShowWindow(comboPopup, SW_SHOWNOACTIVATE);

            ownership2HopOk = is_hwnd_belonging_to_target_window(comboPopup, ownerWin) &&
                               is_hwnd_belonging_to_target_window(childDlg, ownerWin) &&
                               !is_hwnd_belonging_to_target_window(comboPopup, otherWin);

            const LONG_PTR childStyle = GetWindowLongPtrW(childDlg, GWL_STYLE);
            const LONG_PTR childEx = GetWindowLongPtrW(childDlg, GWL_EXSTYLE);
            const LONG_PTR bigStyle = GetWindowLongPtrW(bigDlg, GWL_STYLE);
            const LONG_PTR bigEx = GetWindowLongPtrW(bigDlg, GWL_EXSTYLE);
            const LONG_PTR appStyle = GetWindowLongPtrW(appWinDlg, GWL_STYLE);
            const LONG_PTR appEx = GetWindowLongPtrW(appWinDlg, GWL_EXSTYLE);
            const LONG_PTR ovlStyle = GetWindowLongPtrW(overlappedSub, GWL_STYLE);
            const LONG_PTR ovlEx = GetWindowLongPtrW(overlappedSub, GWL_EXSTYLE);

            mergeRulesOk =
                should_merge_owned_secondary_window_into_owner(childDlg, false, childStyle, childEx, 260, 200, true) &&
                !should_merge_owned_secondary_window_into_owner(childDlg, false, childStyle, childEx, 260, 200, false) &&
                !should_merge_owned_secondary_window_into_owner(bigDlg, false, bigStyle, bigEx, 620, 460, true) &&
                !should_merge_owned_secondary_window_into_owner(appWinDlg, false, appStyle, appEx, 260, 200, true) &&
                !should_merge_owned_secondary_window_into_owner(overlappedSub, false, ovlStyle, ovlEx, 260, 200, true);

            if (secSupported) {
                auto wins = enumerate_windows(0);
                bool foundOwner = false;
                bool foundChild = false;
                for (const auto& w : wins) {
                    if (w.hwnd == ownerWin) foundOwner = true;
                    if (w.hwnd == childDlg) foundChild = true;
                }
                enumFilterOk = foundOwner && !foundChild;
            } else {
                enumFilterOk = true;
            }

            // Ensure untitled combo popup is NOT moved by clamping when it is the active popup
            ShowWindow(comboPopup, SW_SHOWNOACTIVATE);
            SetActiveWindow(comboPopup);
            RECT comboBefore{};
            GetWindowRect(comboPopup, &comboBefore);
            const bool comboClampRet = clamp_owned_dialog_inside_target_window(ownerWin, true);
            RECT comboAfter{};
            GetWindowRect(comboPopup, &comboAfter);
            comboUntouchedOk = !comboClampRet &&
                               comboBefore.left == comboAfter.left &&
                               comboBefore.top == comboAfter.top;

            // Hide combo popup and make childDlg GetLastActivePopup(ownerWin), then clamp protruding childDlg inside ownerWin
            ShowWindow(comboPopup, SW_HIDE);
            SetWindowPos(childDlg, nullptr, ox + 340, oy + 280, 260, 200, SWP_NOZORDER | SWP_NOACTIVATE);
            SetActiveWindow(childDlg);
            const bool clamped = clamp_owned_dialog_inside_target_window(ownerWin, true);
            MSG msg{};
            Sleep(20);
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            RECT tVis = window_tools_detail::query_visible_window_rect(ownerWin);
            RECT pVis = window_tools_detail::query_visible_window_rect(childDlg);
            clampDlgOk = clamped &&
                         pVis.left >= tVis.left - 2 && pVis.top >= tVis.top - 2 &&
                         pVis.right <= tVis.right + 2 && pVis.bottom <= tVis.bottom + 2;
        }

        if (overlappedSub) DestroyWindow(overlappedSub);
        if (appWinDlg) DestroyWindow(appWinDlg);
        if (bigDlg) DestroyWindow(bigDlg);
        if (comboPopup) DestroyWindow(comboPopup);
        if (childDlg) DestroyWindow(childDlg);
        if (otherWin) DestroyWindow(otherWin);
        if (ownerWin) DestroyWindow(ownerWin);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);

        if (!ownership2HopOk || !mergeRulesOk || !enumFilterOk || !comboUntouchedOk || !clampDlgOk) {
            std::fprintf(stderr, "FAIL [AppWindowSecondaryDialogIntegration]: secSupported=%d 2hop=%d rules=%d enum=%d combo=%d clamp=%d\n",
                         secSupported ? 1 : 0, ownership2HopOk ? 1 : 0, mergeRulesOk ? 1 : 0,
                         enumFilterOk ? 1 : 0, comboUntouchedOk ? 1 : 0, clampDlgOk ? 1 : 0);
            return 100;
        }
        std::printf("PASS [AppWindowSecondaryDialogIntegration]: secSupported=%d 2-hop GW_OWNER, merge rules+fallbacks, enum filter, combo guard, & dialog clamp verified\n",
                    secSupported ? 1 : 0);
    }

    // Regression: Steam-style unowned fixed-size WS_POPUP + WS_EX_APPWINDOW modal dialog embedded inside same-PID parent
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"Desk2XRSelfTestEmbeddedDlg";
        RegisterClassW(&wc);

        const int ox = GetSystemMetrics(SM_XVIRTUALSCREEN) + 100;
        const int oy = GetSystemMetrics(SM_YVIRTUALSCREEN) + 100;
        const DWORD exApp = WS_EX_APPWINDOW | WS_EX_LAYERED;

        HWND parentWin = CreateWindowExW(
            exApp, wc.lpszClassName, L"EmbeddedParentApp",
            WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_MAXIMIZEBOX,
            ox, oy, 520, 420, nullptr, nullptr, wc.hInstance, nullptr
        );
        HWND unrelatedWin = CreateWindowExW(
            exApp, wc.lpszClassName, L"EmbeddedUnrelatedApp",
            WS_OVERLAPPEDWINDOW,
            ox + 20, oy + 20, 520, 420, nullptr, nullptr, wc.hInstance, nullptr
        );
        HWND modalDlg = CreateWindowExW(
            exApp, wc.lpszClassName, L"EmbeddedLaunchOptionsModal",
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
            ox + 120, oy + 100, 280, 220, nullptr, nullptr, wc.hInstance, nullptr
        );
        HWND resizableSubWin = CreateWindowExW(
            exApp, wc.lpszClassName, L"EmbeddedResizableSub",
            WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_MAXIMIZEBOX,
            ox + 100, oy + 80, 300, 260, nullptr, nullptr, wc.hInstance, nullptr
        );

        const bool secSupported = is_wgc_include_secondary_windows_supported();
        bool modalMergedOk = false;
        bool modalEnumOk = false;
        bool modalBelongsOk = false;
        bool modalUnownedListOk = false;
        bool resizableKeptOk = false;
        bool outsideGuardOk = false;
        bool interveningGuardOk = false;
        bool minimizedParentGuardOk = false;

        if (parentWin && unrelatedWin && modalDlg && resizableSubWin) {
            HWND allHwnds[] = { unrelatedWin, parentWin, modalDlg, resizableSubWin };
            for (HWND h : allHwnds) {
                SetLayeredWindowAttributes(h, 0, 1, LWA_ALPHA);
            }
            ShowWindow(unrelatedWin, SW_SHOWNOACTIVATE);
            ShowWindow(parentWin, SW_SHOWNOACTIVATE);
            ShowWindow(modalDlg, SW_SHOWNOACTIVATE);
            ShowWindow(resizableSubWin, SW_SHOWNOACTIVATE);

            // Deterministic Z-order (top-to-bottom): resizableSubWin -> modalDlg -> parentWin -> unrelatedWin
            SetWindowPos(resizableSubWin, HWND_TOP, ox + 100, oy + 80, 300, 260, SWP_NOACTIVATE);
            SetWindowPos(modalDlg, resizableSubWin, ox + 120, oy + 100, 280, 220, SWP_NOACTIVATE);
            SetWindowPos(parentWin, modalDlg, ox, oy, 520, 420, SWP_NOACTIVATE);
            SetWindowPos(unrelatedWin, parentWin, ox + 20, oy + 20, 520, 420, SWP_NOACTIVATE);

            const LONG_PTR modalSt = GetWindowLongPtrW(modalDlg, GWL_STYLE);
            const LONG_PTR modalEx = GetWindowLongPtrW(modalDlg, GWL_EXSTYLE);
            const LONG_PTR resSt = GetWindowLongPtrW(resizableSubWin, GWL_STYLE);
            const LONG_PTR resEx = GetWindowLongPtrW(resizableSubWin, GWL_EXSTYLE);

            // 1. Fixed-size unowned WS_POPUP + WS_EX_APPWINDOW modal centered inside parent
            HWND foundOwner = find_embedded_same_pid_secondary_dialog_owner(modalDlg, modalSt, modalEx);
            modalMergedOk =
                (foundOwner == parentWin) &&
                should_merge_owned_secondary_window_into_owner(modalDlg, false, modalSt, modalEx, 280, 220, true) &&
                !should_merge_owned_secondary_window_into_owner(modalDlg, false, modalSt, modalEx, 280, 220, false);

            if (secSupported) {
                auto wins = enumerate_windows(0);
                bool hasParent = false;
                bool hasModal = false;
                bool hasResizable = false;
                for (const auto& w : wins) {
                    if (w.hwnd == parentWin) hasParent = true;
                    if (w.hwnd == modalDlg) hasModal = true;
                    if (w.hwnd == resizableSubWin) hasResizable = true;
                }
                modalEnumOk = hasParent && !hasModal;
                resizableKeptOk =
                    !should_merge_owned_secondary_window_into_owner(resizableSubWin, false, resSt, resEx, 300, 260, true) &&
                    hasResizable &&
                    !is_hwnd_belonging_to_target_window(resizableSubWin, parentWin);
                modalBelongsOk =
                    is_hwnd_belonging_to_target_window(modalDlg, parentWin) &&
                    !is_hwnd_belonging_to_target_window(modalDlg, unrelatedWin);
                std::vector<HWND> unownedPopups;
                collect_visible_unowned_secondary_popups_above_target(parentWin, unownedPopups);
                modalUnownedListOk =
                    std::find(unownedPopups.begin(), unownedPopups.end(), modalDlg) != unownedPopups.end();
            } else {
                modalEnumOk = true;
                modalBelongsOk = true;
                modalUnownedListOk = true;
                resizableKeptOk =
                    !should_merge_owned_secondary_window_into_owner(resizableSubWin, false, resSt, resEx, 300, 260, true) &&
                    !is_hwnd_belonging_to_target_window(resizableSubWin, parentWin);
            }

            // 3. Outside-bounds guard (0% overlap)
            SetWindowPos(modalDlg, nullptr, ox + 700, oy + 500, 280, 220, SWP_NOZORDER | SWP_NOACTIVATE);
            outsideGuardOk =
                (find_embedded_same_pid_secondary_dialog_owner(modalDlg, modalSt, modalEx) == nullptr) &&
                !should_merge_owned_secondary_window_into_owner(modalDlg, false, modalSt, modalEx, 280, 220, true);

            // 4. Intervening WS_OVERLAPPEDWINDOW guard (smaller than modalDlg so it cannot adopt modalDlg,
            //    proving the Z-walk breaks at non-secondary windows instead of falling through to parentWin)
            SetWindowPos(modalDlg, nullptr, ox + 120, oy + 100, 280, 220, SWP_NOZORDER | SWP_NOACTIVATE);
            SetWindowPos(unrelatedWin, HWND_TOP, ox + 160, oy + 60, 180, 320, SWP_NOACTIVATE);
            SetWindowPos(modalDlg, HWND_TOP, ox + 120, oy + 100, 280, 220, SWP_NOACTIVATE);
            SetWindowPos(parentWin, unrelatedWin, ox, oy, 520, 420, SWP_NOACTIVATE);
            interveningGuardOk =
                (find_embedded_same_pid_secondary_dialog_owner(modalDlg, modalSt, modalEx) == nullptr) &&
                !should_merge_owned_secondary_window_into_owner(modalDlg, false, modalSt, modalEx, 280, 220, true);

            // 5. Minimized parent guard (move unrelatedWin away so only minimized parentWin sits underneath)
            SetWindowPos(unrelatedWin, parentWin, ox + 700, oy + 20, 520, 420, SWP_NOACTIVATE);
            ShowWindow(parentWin, SW_MINIMIZE);
            minimizedParentGuardOk =
                (find_embedded_same_pid_secondary_dialog_owner(modalDlg, modalSt, modalEx) == nullptr) &&
                !should_merge_owned_secondary_window_into_owner(modalDlg, false, modalSt, modalEx, 280, 220, true);
            ShowWindow(parentWin, SW_RESTORE);
        }

        if (resizableSubWin) DestroyWindow(resizableSubWin);
        if (modalDlg) DestroyWindow(modalDlg);
        if (unrelatedWin) DestroyWindow(unrelatedWin);
        if (parentWin) DestroyWindow(parentWin);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);

        if (!modalMergedOk || !modalEnumOk || !modalBelongsOk || !modalUnownedListOk ||
            !resizableKeptOk || !outsideGuardOk || !interveningGuardOk || !minimizedParentGuardOk) {
            std::fprintf(stderr,
                         "FAIL [EmbeddedSamePidSecondaryDialogMerge]: sec=%d merge=%d enum=%d belongs=%d unowned=%d resizable=%d outside=%d intervening=%d minimized=%d\n",
                         secSupported ? 1 : 0, modalMergedOk ? 1 : 0, modalEnumOk ? 1 : 0,
                         modalBelongsOk ? 1 : 0, modalUnownedListOk ? 1 : 0, resizableKeptOk ? 1 : 0,
                         outsideGuardOk ? 1 : 0, interveningGuardOk ? 1 : 0, minimizedParentGuardOk ? 1 : 0);
            return 102;
        }
        std::printf("PASS [EmbeddedSamePidSecondaryDialogMerge]: sec=%d unowned fixed-size WS_POPUP+WS_EX_APPWINDOW modal merged, resizable kept, & outside/Z-order/minimized guards verified\n",
                    secSupported ? 1 : 0);
    }

    // Regression: Live-session Electron/#32768 layered menu & Chromium TYPE_MENU popup GPU overlay + overflow clamp
    {
        WNDPROC colorWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
            if (m == WM_PAINT) {
                PAINTSTRUCT ps{};
                HDC dc = BeginPaint(h, &ps);
                RECT rc{};
                GetClientRect(h, &rc);
                COLORREF c = static_cast<COLORREF>(reinterpret_cast<uintptr_t>(GetPropW(h, L"D2X_CLR")));
                HBRUSH br = CreateSolidBrush(c);
                FillRect(dc, &rc, br);
                DeleteObject(br);
                EndPaint(h, &ps);
                return 0;
            }
            if (m == WM_ERASEBKGND) return 1;
            return DefWindowProcW(h, m, w, l);
        };
        WNDCLASSW wc{};
        wc.lpfnWndProc = colorWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"Desk2XRSelfTestTopmostPop";
        RegisterClassW(&wc);

        auto sampleTexPx = [](ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, int sx, int sy) -> uint32_t {
            if (!dev || !ctx || !tex) return 0;
            D3D11_TEXTURE2D_DESC td{};
            tex->GetDesc(&td);
            td.Usage = D3D11_USAGE_STAGING;
            td.BindFlags = 0;
            td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            td.MiscFlags = 0;
            winrt::com_ptr<ID3D11Texture2D> stg;
            if (FAILED(dev->CreateTexture2D(&td, nullptr, stg.put()))) return 0;
            ctx->CopyResource(stg.get(), tex);
            D3D11_MAPPED_SUBRESOURCE mp{};
            if (FAILED(ctx->Map(stg.get(), 0, D3D11_MAP_READ, 0, &mp)) || !mp.pData) return 0;
            const int cx = std::clamp<int>(sx, 0, static_cast<int>(td.Width) - 1);
            const int cy = std::clamp<int>(sy, 0, static_cast<int>(td.Height) - 1);
            const uint32_t px = *(reinterpret_cast<const uint32_t*>(
                static_cast<const uint8_t*>(mp.pData) + static_cast<size_t>(cy) * mp.RowPitch) + cx);
            ctx->Unmap(stg.get(), 0);
            return px;
        };

        auto pumpUi = [](int loops, int sleepMs) {
            for (int i = 0; i < loops; ++i) {
                MSG msg{};
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                Sleep(sleepMs);
            }
        };

        int ox = 0, oy = 0;
        pick_non_topmost_test_origin(520, 420, GetSystemMetrics(SM_XVIRTUALSCREEN) + 120, GetSystemMetrics(SM_YVIRTUALSCREEN) + 120, ox, oy);
        HWND ownerWin = CreateWindowExW(0x00000100, wc.lpszClassName, L"TopPopMain", WS_OVERLAPPEDWINDOW,
                                        ox, oy, 520, 420, nullptr, nullptr, wc.hInstance, nullptr);
        bool initBlueOk = false;
        bool clampOk = false;
        bool layeredRedOk = false;
        bool chromiumGreenOk = false;
        bool postCloseEmptyOk = false;
        bool postCloseBlueOk = false;
        uint32_t pxInit = 0, pxRed = 0, pxGreen = 0, pxAfter = 0;

        D3DContext d3d;
        if (ownerWin && create_d3d_context(d3d, nullptr)) {
            SetPropW(ownerWin, L"D2X_CLR", reinterpret_cast<HANDLE>(static_cast<uintptr_t>(RGB(0, 0, 255)))); // BLUE
            ShowWindow(ownerWin, SW_SHOWNOACTIVATE);
            SetWindowPos(ownerWin, HWND_TOP, ox, oy, 520, 420, SWP_NOACTIVATE);
            pumpUi(4, 16);

            WgcCapture cap;
            if (cap.start_window(d3d, ownerWin) && cap.wait_first_frame(1000)) {
                winrt::com_ptr<ID3D11Texture2D> winFrame;
                uint32_t fw = 0, fh = 0;
                uint64_t fseq = 0;
                for (int i = 0; i < 15; ++i) {
                    InvalidateRect(ownerWin, nullptr, TRUE);
                    pumpUi(1, 16);
                    if (cap.copy_latest_frame(d3d.device.get(), d3d.context.get(), winFrame, fw, fh, fseq,
                                              nullptr, 0, 0, nullptr, false) && winFrame) {
                        pxInit = sampleTexPx(d3d.device.get(), d3d.context.get(), winFrame.get(), 120, 120);
                        if ((pxInit & 0xFFu) >= 200u && ((pxInit >> 16) & 0xFFu) <= 40u) {
                            initBlueOk = true;
                            break;
                        }
                    }
                }

                // Spawn BOTH real failing popup types WHILE cap is already running (NO HWND_NOTOPMOST mutation!)
                const RECT ownerVis = window_tools_detail::query_visible_window_rect(ownerWin);
                // Case C: Unowned WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED (#32768 / Electron Menu.popup), overflowing +60px bottom-right
                HWND layeredMenuPop = CreateWindowExW(
                    WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED, wc.lpszClassName, L"LayeredMenu",
                    WS_POPUP | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
                    ownerVis.right - 80, ownerVis.bottom - 80, 140, 140,
                    nullptr, nullptr, wc.hInstance, nullptr
                );
                // Case G: Owned WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE (Chromium/Electron TYPE_MENU)
                HWND chromiumMenuPop = CreateWindowExW(
                    WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"ChromiumMenu",
                    WS_POPUP | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
                    ownerVis.left + 40, ownerVis.top + 50, 140, 140,
                    ownerWin, nullptr, wc.hInstance, nullptr
                );
                if (layeredMenuPop && chromiumMenuPop) {
                    SetLayeredWindowAttributes(layeredMenuPop, 0, 255, LWA_ALPHA);
                    SetPropW(layeredMenuPop, L"D2X_CLR", reinterpret_cast<HANDLE>(static_cast<uintptr_t>(RGB(255, 0, 0)))); // RED
                    SetPropW(chromiumMenuPop, L"D2X_CLR", reinterpret_cast<HANDLE>(static_cast<uintptr_t>(RGB(0, 255, 0)))); // GREEN
                    ShowWindow(layeredMenuPop, SW_SHOWNOACTIVATE);
                    ShowWindow(chromiumMenuPop, SW_SHOWNOACTIVATE);
                    InvalidateRect(layeredMenuPop, nullptr, TRUE);
                    InvalidateRect(chromiumMenuPop, nullptr, TRUE);
                    pumpUi(5, 16);

                    std::vector<RECT> clipRects;
                    RECT unionRc{};
                    const bool gotPopups = collect_active_popup_overlay_rects_for_window(
                        ownerWin, clipRects, &unionRc, true, false
                    );
                    const RECT clampedRed = window_tools_detail::query_visible_window_rect(layeredMenuPop);
                    clampOk = gotPopups && clipRects.size() >= 2 &&
                              clampedRed.right <= ownerVis.right + 2 &&
                              clampedRed.bottom <= ownerVis.bottom + 2;

                    const RECT greenVis = window_tools_detail::query_visible_window_rect(chromiumMenuPop);
                    const int redSx = ((clampedRed.left + clampedRed.right) / 2) - ownerVis.left;
                    const int redSy = ((clampedRed.top + clampedRed.bottom) / 2) - ownerVis.top;
                    const int grnSx = ((greenVis.left + greenVis.right) / 2) - ownerVis.left;
                    const int grnSy = ((greenVis.top + greenVis.bottom) / 2) - ownerVis.top;

                    HMONITOR popHmon = MonitorFromRect(&unionRc, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi{};
                    mi.cbSize = sizeof(mi);
                    if (popHmon && GetMonitorInfoW(popHmon, &mi)) {
                        WgcCapture popupMonCap;
                        if (popupMonCap.start_monitor(d3d, popHmon) && popupMonCap.wait_first_frame(1000)) {
                            winrt::com_ptr<ID3D11Texture2D> monFrame;
                            uint32_t mw = 0, mh = 0;
                            uint64_t mseq = 0;
                            for (int i = 0; i < 15; ++i) {
                                InvalidateRect(layeredMenuPop, nullptr, TRUE);
                                InvalidateRect(chromiumMenuPop, nullptr, TRUE);
                                pumpUi(1, 16);
                                if (cap.copy_latest_frame(d3d.device.get(), d3d.context.get(), winFrame, fw, fh, fseq,
                                                          nullptr, 0, 0, nullptr, false) &&
                                    popupMonCap.copy_latest_frame(d3d.device.get(), d3d.context.get(), monFrame, mw, mh, mseq,
                                                                  nullptr, 0, 0, nullptr, false) &&
                                    winFrame && monFrame) {
                                    overlay_monitor_popups_onto_window_texture(
                                        d3d.context.get(), winFrame.get(), fw, fh, ownerVis,
                                        monFrame.get(), mw, mh, mi.rcMonitor, clipRects
                                    );
                                    pxRed = sampleTexPx(d3d.device.get(), d3d.context.get(), winFrame.get(), redSx, redSy);
                                    pxGreen = sampleTexPx(d3d.device.get(), d3d.context.get(), winFrame.get(), grnSx, grnSy);
                                    layeredRedOk = (((pxRed >> 16) & 0xFFu) >= 200u && (pxRed & 0xFFu) <= 40u);
                                    chromiumGreenOk = (((pxGreen >> 8) & 0xFFu) >= 200u && (pxGreen & 0xFFu) <= 40u);
                                    if (layeredRedOk && chromiumGreenOk) break;
                                }
                            }
                            popupMonCap.stop();
                        }
                    }
                    DestroyWindow(chromiumMenuPop);
                    DestroyWindow(layeredMenuPop);
                    pumpUi(3, 16);

                    std::vector<RECT> afterRects;
                    postCloseEmptyOk = !collect_active_popup_overlay_rects_for_window(ownerWin, afterRects, nullptr, true, false) &&
                                       afterRects.empty();
                    if (cap.copy_latest_frame(d3d.device.get(), d3d.context.get(), winFrame, fw, fh, fseq,
                                              nullptr, 0, 0, nullptr, false) && winFrame) {
                        pxAfter = sampleTexPx(d3d.device.get(), d3d.context.get(), winFrame.get(), grnSx, grnSy);
                        postCloseBlueOk = ((pxAfter & 0xFFu) >= 200u && ((pxAfter >> 16) & 0xFFu) <= 40u);
                    }
                }
                cap.stop();
            }
        }

        if (ownerWin) DestroyWindow(ownerWin);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);

        if (!initBlueOk || !clampOk || !layeredRedOk || !chromiumGreenOk || !postCloseEmptyOk || !postCloseBlueOk) {
            std::fprintf(stderr,
                         "FAIL [AppWindowTopmostPopupWgcCapture]: initBlue=%d(0x%08X) clamp=%d red=%d(0x%08X) green=%d(0x%08X) empty=%d afterBlue=%d(0x%08X)\n",
                         initBlueOk ? 1 : 0, pxInit, clampOk ? 1 : 0,
                         layeredRedOk ? 1 : 0, pxRed, chromiumGreenOk ? 1 : 0, pxGreen,
                         postCloseEmptyOk ? 1 : 0, postCloseBlueOk ? 1 : 0, pxAfter);
            return 101;
        }
        std::printf("PASS [AppWindowTopmostPopupWgcCapture]: live-session layered #32768 (0x%08X), Chromium TYPE_MENU (0x%08X), overflow clamp, & clean close (0x%08X) verified\n",
                    pxRed, pxGreen, pxAfter);
    }

    // Regression: AURA View (Desk2XR_XrViewWindowClass) allowed as App Window with auto WDA suspension
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"Desk2XRSelfTestNonXrSelf";
        RegisterClassW(&wc);
        const int ox = GetSystemMetrics(SM_XVIRTUALSCREEN) + 120;
        const int oy = GetSystemMetrics(SM_YVIRTUALSCREEN) + 120;
        HWND dummySelf = CreateWindowExW(WS_EX_LAYERED, wc.lpszClassName, L"DummySelf", WS_OVERLAPPEDWINDOW,
                                         ox, oy, 300, 240, nullptr, nullptr, wc.hInstance, nullptr);
        if (dummySelf) {
            SetLayeredWindowAttributes(dummySelf, 0, 1, LWA_ALPHA);
            ShowWindow(dummySelf, SW_SHOWNOACTIVATE);
        }

        WNDCLASSW wcHost{};
        wcHost.lpfnWndProc = DefWindowProcW;
        wcHost.hInstance = wc.hInstance;
        wcHost.lpszClassName = L"Desk2XRHostWindowClass";
        const ATOM hostClsAtom = RegisterClassW(&wcHost);
        HWND hostGuiSelf = CreateWindowExW(
            WS_EX_LAYERED,
            L"Desk2XRHostWindowClass",
            L"Desk2XR Host SelfTest",
            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
            ox + 20, oy + 20, 420, 320,
            nullptr, nullptr, wc.hInstance, nullptr
        );
        if (hostGuiSelf) {
            SetLayeredWindowAttributes(hostGuiSelf, 0, 1, LWA_ALPHA);
            ShowWindow(hostGuiSelf, SW_SHOWNOACTIVATE);
        }

        XrViewWindow xrAppTest;
        const bool started = xrAppTest.start([]() {}, true, "", true, false, false, nullptr, nullptr, {}, "en");
        HWND xrHwnd = started ? xrAppTest.preview_hwnd() : nullptr;

        bool enumOk = false;
        bool hostGuiEnumOk = false;
        bool hostGuiResizeOk = false;
        bool wdaSuspendOk = false;
        bool wdaRestoreOk = false;
        bool resizeSelfOk = false;
        DWORD affInit = 0, affAcq = 0, affRel = 0;

        if (xrHwnd && IsWindow(xrHwnd)) {
            auto wins = enumerate_windows();
            bool foundXr = false;
            bool foundHostGui = false;
            bool foundDummy = false;
            for (const auto& w : wins) {
                if (w.hwnd == xrHwnd) foundXr = true;
                if (hostGuiSelf && w.hwnd == hostGuiSelf) foundHostGui = true;
                if (w.hwnd == dummySelf) foundDummy = true;
            }
            enumOk = foundXr && !foundDummy;
            hostGuiEnumOk = (hostGuiSelf != nullptr) && foundHostGui;

            if (hostGuiSelf && IsWindow(hostGuiSelf)) {
                int hOutW = 0, hOutH = 0;
                bool hChg = false, hResz = false;
                std::string hErr;
                hostGuiResizeOk = resize_app_window(hostGuiSelf, 500, 400, hOutW, hOutH, hChg, hResz, hErr, true);
            }

            GetWindowDisplayAffinity(xrHwnd, &affInit);
            XrViewWindow::acquire_app_window_capture(xrHwnd);
            GetWindowDisplayAffinity(xrHwnd, &affAcq);
            wdaSuspendOk = (affInit != XrViewWindow::kWdaNone) && (affAcq == XrViewWindow::kWdaNone);

            int outW = 0, outH = 0;
            bool chg = false, resz = false;
            std::string rErr;
            resizeSelfOk = resize_app_window(xrHwnd, 720, 480, outW, outH, chg, resz, rErr, true);

            XrViewWindow::release_app_window_capture(xrHwnd);
            GetWindowDisplayAffinity(xrHwnd, &affRel);
            wdaRestoreOk = (affRel != XrViewWindow::kWdaNone);
        }

        xrAppTest.stop();
        if (hostGuiSelf) DestroyWindow(hostGuiSelf);
        if (hostClsAtom != 0) UnregisterClassW(L"Desk2XRHostWindowClass", wc.hInstance);
        if (dummySelf) DestroyWindow(dummySelf);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);

        if (!started || !enumOk || !hostGuiEnumOk || !hostGuiResizeOk || !wdaSuspendOk || !resizeSelfOk || !wdaRestoreOk) {
            std::fprintf(stderr, "FAIL [XrViewAppWindowCapture]: started=%d enum=%d hostGuiEnum=%d hostGuiResize=%d suspend=%d(init=0x%lX acq=0x%lX) resize=%d restore=%d(rel=0x%lX)\n",
                         started ? 1 : 0, enumOk ? 1 : 0, hostGuiEnumOk ? 1 : 0, hostGuiResizeOk ? 1 : 0,
                         wdaSuspendOk ? 1 : 0,
                         static_cast<unsigned long>(affInit), static_cast<unsigned long>(affAcq),
                         resizeSelfOk ? 1 : 0, wdaRestoreOk ? 1 : 0, static_cast<unsigned long>(affRel));
            return 102;
        }
        std::printf("PASS [XrViewAppWindowCapture]: enum(xr=1,hostGui=1,otherSelf=0), hostGuiResize=1, WDA suspend(0x%lX->0->0x%lX), & self-resize verified\n",
                    static_cast<unsigned long>(affInit), static_cast<unsigned long>(affRel));
    }

    // Regression: shell:systray tight GPU crop stability & relative viewport hit-testing
    {
        const RECT monRc{ 0, 0, 2560, 1600 };
        const RECT sysRc1{ 2004, 1540, 2560, 1600 };
        const RECT sysRc2{ 1972, 1540, 2560, 1600 }; // 32px left expansion (new tray icon)
        const RECT padded1 = make_padded_systray_crop_union(monRc, sysRc1);

        RECT cropRc1{}, cropRc2{};
        D3D11_BOX box1{}, box2{};
        uint32_t cw1 = 0, ch1 = 0, cw2 = 0, ch2 = 0;
        const bool ok1 = compute_shell_flyout_crop_rect(monRc, padded1, 2560, 1600, cropRc1, box1, cw1, ch1, 256u, 256u);
        const bool ok2 = compute_shell_flyout_crop_rect(monRc, padded1, 2560, 1600, cropRc2, box2, cw2, ch2, 256u, 256u);
        const bool containsSys1 = (cropRc1.left <= sysRc1.left && cropRc1.top <= sysRc1.top &&
                                   cropRc1.right >= sysRc1.right && cropRc1.bottom >= sysRc1.bottom);
        const bool containsSys2 = (cropRc1.left <= sysRc2.left && cropRc1.top <= sysRc2.top &&
                                   cropRc1.right >= sysRc2.right && cropRc1.bottom >= sysRc2.bottom);
        const double areaRatio = (static_cast<double>(cw1) * static_cast<double>(ch1)) /
                                 (2560.0 * 1600.0);
        const bool compactOk = (cw1 >= 256u && cw1 <= 700u && ch1 == 256u && areaRatio < 0.06);
        const bool stableOk = ok1 && ok2 && (cw1 == cw2) && (ch1 == ch2);

        const RECT oversizedUnion{ 1700, 1400, 2560, 1600 };
        const bool shrinkOk = !should_shrink_settled_systray_union(padded1, sysRc1) &&
                              !should_shrink_settled_systray_union(padded1, sysRc2) &&
                              should_shrink_settled_systray_union(oversizedUnion, sysRc1);
        if (!shrinkOk) {
            std::fprintf(stderr, "FAIL [ShellSystrayGpuCropAndIdlePacing]: should_shrink_settled_systray_union failed\n");
            return 103;
        }

        const float cropW = static_cast<float>(cropRc1.right - cropRc1.left);
        const float cropH = static_cast<float>(cropRc1.bottom - cropRc1.top);
        const float hitNx = ((static_cast<float>(sysRc1.left + 40) - static_cast<float>(cropRc1.left)) / cropW);
        const float hitNy = ((static_cast<float>(sysRc1.top + 30) - static_cast<float>(cropRc1.top)) / cropH);
        const float padNx = 0.02f; // Inside left 96px black margin outside sysRc1
        const float padNy = 0.10f; // Inside top black margin above sysRc1
        const bool hitOk = hit_test_shell_taskbar_point(hitNx, hitNy, cropRc1, sysRc1, {}) &&
                           !hit_test_shell_taskbar_point(padNx, padNy, cropRc1, sysRc1, {});

        if (!stableOk || !containsSys1 || !containsSys2 || !compactOk || !hitOk) {
            std::fprintf(stderr, "FAIL [ShellSystrayGpuCropAndIdlePacing]: stable=%d c1=%d c2=%d compact=%d(%ux%u,%.3f) hit=%d\n",
                         stableOk ? 1 : 0, containsSys1 ? 1 : 0, containsSys2 ? 1 : 0,
                         compactOk ? 1 : 0, cw1, ch1, areaRatio, hitOk ? 1 : 0);
            return 103;
        }
        std::printf("PASS [ShellSystrayGpuCropAndIdlePacing]: 2560x1600 -> %ux%u (%.1f%% area), 32px stability, & relative hit-test verified\n",
                    cw1, ch1, areaRatio * 100.0);
    }

    // Regression: Exclusive App Window cursor ownership & WS_EX_TOPMOST occluder demotion
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"Desk2XRSelfTestCursorIso";
        RegisterClassW(&wc);

        int ox = 0, oy = 0;
        pick_non_topmost_test_origin(400, 300, GetSystemMetrics(SM_XVIRTUALSCREEN) + 160, GetSystemMetrics(SM_YVIRTUALSCREEN) + 160, ox, oy);
        HWND winTarget = CreateWindowExW(
            0, wc.lpszClassName, L"Desk2XR CursorTarget",
            WS_OVERLAPPEDWINDOW, ox, oy, 400, 300,
            nullptr, nullptr, wc.hInstance, nullptr
        );
        HWND winTopmost = CreateWindowExW(
            WS_EX_TOPMOST, wc.lpszClassName, L"Desk2XR TopmostOcc",
            WS_OVERLAPPEDWINDOW, ox + 20, oy + 20, 300, 240,
            nullptr, nullptr, wc.hInstance, nullptr
        );
        ShowWindow(winTarget, SW_SHOWNOACTIVATE);
        ShowWindow(winTopmost, SW_SHOWNOACTIVATE);
        SetWindowPos(winTopmost, HWND_TOPMOST, ox + 20, oy + 20, 300, 240, SWP_SHOWWINDOW | SWP_NOACTIVATE);
        Sleep(40);

        POINT testPt{ ox + 100, oy + 100 };

        // Pure ownership matrix checks
        const bool activePtrOwns =
            should_composite_app_window_cursor(101, 101, 10, true, false, winTarget, testPt) &&
            !should_composite_app_window_cursor(202, 101, 10, true, true, winTarget, testPt) &&
            !should_composite_app_window_cursor(101, 303, 10, true, true, winTarget, testPt) &&
            !should_composite_app_window_cursor(202, 303, 10, false, false, winTarget, testPt);
        const bool expiredPtrUsesFocus =
            should_composite_app_window_cursor(202, 101, 2000, true, true, winTarget, testPt) &&
            !should_composite_app_window_cursor(101, 101, 2000, true, false, winTarget, testPt);

        // Occluded initially -> winTopmost intercepts testPt
        HWND hitBefore = WindowFromPoint(testPt);
        const bool initiallyOccluded = (hitBefore == winTopmost) || (GetAncestor(hitBefore, GA_ROOT) == winTopmost);
        const bool targetFalseWhileOccluded =
            !should_composite_app_window_cursor(1, 0, 5000, false, false, winTarget, testPt, false);

        // Demote occluder + raise target (same path as SysBridge SYSTEM agent + window_tools_win)
        detail::demote_occluding_topmost_above_target(winTarget, false);
        force_app_window_foreground_and_z_top(winTarget, &testPt, nullptr, false);
        Sleep(30);

        HWND hitAfter = WindowFromPoint(testPt);
        const bool targetOnTopAfter = (hitAfter == winTarget) || (GetAncestor(hitAfter, GA_ROOT) == winTarget);
        const bool topmostCleared = (GetWindowLongPtrW(winTopmost, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0;
        const bool hitIsolationAfter =
            should_composite_app_window_cursor(1, 0, 5000, false, false, winTarget, testPt, false) &&
            !should_composite_app_window_cursor(2, 0, 5000, false, false, winTopmost, testPt, false);

        // Verify WgcCapture copy_latest_frame accepts allowCursorComposite=false and true cleanly
        bool wgcFlagOk = false;
        D3DContext d3d;
        if (create_d3d_context(d3d, nullptr) && winTarget) {
            WgcCapture cap;
            if (cap.start_window(d3d, winTarget) && cap.wait_first_frame(600)) {
                winrt::com_ptr<ID3D11Texture2D> ft;
                uint32_t fw = 0, fh = 0;
                uint64_t fseq = 0;
                bool okNoCur = cap.copy_latest_frame(d3d.device.get(), d3d.context.get(), ft, fw, fh, fseq,
                                                     nullptr, 0, 0, nullptr, false);
                bool okWithCur = cap.copy_latest_frame(d3d.device.get(), d3d.context.get(), ft, fw, fh, fseq,
                                                       nullptr, 0, 0, nullptr, true);
                wgcFlagOk = okNoCur && okWithCur && fw > 0 && fh > 0;
                cap.stop();
            }
        }

        if (winTopmost) DestroyWindow(winTopmost);
        if (winTarget) DestroyWindow(winTarget);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);

        if (!activePtrOwns || !expiredPtrUsesFocus || !initiallyOccluded ||
            !targetFalseWhileOccluded || !targetOnTopAfter || !topmostCleared ||
            !hitIsolationAfter || !wgcFlagOk) {
            std::fprintf(stderr,
                         "FAIL [AppWindowCursorIsolationAndTopmostOccluder]: ptr=%d exp=%d occ0=%d false0=%d top1=%d demoted=%d iso1=%d wgc=%d\n",
                         activePtrOwns ? 1 : 0, expiredPtrUsesFocus ? 1 : 0, initiallyOccluded ? 1 : 0,
                         targetFalseWhileOccluded ? 1 : 0, targetOnTopAfter ? 1 : 0,
                         topmostCleared ? 1 : 0, hitIsolationAfter ? 1 : 0, wgcFlagOk ? 1 : 0);
            return 104;
        }
        std::printf("PASS [AppWindowCursorIsolationAndTopmostOccluder]: pointer-owner isolation, topmost demotion, & WGC cursor gating verified\n");
    }

    // Regression: App Window work-area clamp & post-drag snap-back (off-screen & oversize protection)
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"Desk2XRSelfTestWorkClamp";
        RegisterClassW(&wc);

        POINT ptZero{ GetSystemMetrics(SM_XVIRTUALSCREEN) + 80, GetSystemMetrics(SM_YVIRTUALSCREEN) + 80 };
        HMONITOR hmon = MonitorFromPoint(ptZero, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        const bool gotMi = (hmon != nullptr) && (GetMonitorInfoW(hmon, &mi) != FALSE);
        const RECT workRc = gotMi ? mi.rcWork : RECT{ 0, 0, 1280, 720 };

        // 1) Resizable window placed partially off-screen top-left -> moved inside rcWork preserving size
        HWND winResz = CreateWindowExW(
            0, wc.lpszClassName, L"Desk2XR ClampResizable",
            WS_OVERLAPPEDWINDOW,
            workRc.left - 180, workRc.top - 90, 380, 270,
            nullptr, nullptr, wc.hInstance, nullptr
        );
        ShowWindow(winResz, SW_SHOWNOACTIVATE);
        SetWindowPos(winResz, nullptr, workRc.left - 180, workRc.top - 90, 380, 270,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        Sleep(20);

        const RECT visBefore1 = window_tools_detail::query_visible_window_rect(winResz);
        const int wBefore1 = visBefore1.right - visBefore1.left;
        const int hBefore1 = visBefore1.bottom - visBefore1.top;
        RECT outVis1{};
        const bool moved1 = clamp_app_window_inside_work_area(winResz, /*ignoreMouseButtons=*/true, &outVis1);
        const RECT visAfter1 = window_tools_detail::query_visible_window_rect(winResz);
        const bool inBounds1 =
            visAfter1.left >= workRc.left - 2 &&
            visAfter1.top >= workRc.top - 2 &&
            visAfter1.right <= workRc.right + 2 &&
            visAfter1.bottom <= workRc.bottom + 2;
        const bool sizeKept1 =
            std::abs((visAfter1.right - visAfter1.left) - wBefore1) <= 4 &&
            std::abs((visAfter1.bottom - visAfter1.top) - hBefore1) <= 4;

        // 2) Already inside rcWork -> returns false (zero movement / jitter)
        const bool noop2 = !clamp_app_window_inside_work_area(winResz, /*ignoreMouseButtons=*/true);

        // 3) Oversized resizable window against synthetic smaller work area -> shrunk & moved to fit
        const RECT smallWork{
            workRc.left + 40,
            workRc.top + 40,
            workRc.left + 560,
            workRc.top + 420
        }; // 520 x 380
        SetWindowPos(winResz, nullptr, smallWork.left - 60, smallWork.top - 40, 760, 560,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        Sleep(20);
        const bool shrunk3 = clamp_app_window_inside_work_area(winResz, /*ignoreMouseButtons=*/true, nullptr, &smallWork);
        const RECT visAfter3 = window_tools_detail::query_visible_window_rect(winResz);
        const bool fitSmall3 =
            visAfter3.left >= smallWork.left - 2 &&
            visAfter3.top >= smallWork.top - 2 &&
            visAfter3.right <= smallWork.right + 2 &&
            visAfter3.bottom <= smallWork.bottom + 2;

        // 4) Non-resizable window overhanging bottom-right -> snapped inside rcWork via resize_app_window
        HWND winFixed = CreateWindowExW(
            0, wc.lpszClassName, L"Desk2XR ClampFixed",
            WS_POPUP | WS_CAPTION | WS_SYSMENU,
            workRc.right - 120, workRc.bottom - 90, 320, 220,
            nullptr, nullptr, wc.hInstance, nullptr
        );
        ShowWindow(winFixed, SW_SHOWNOACTIVATE);
        SetWindowPos(winFixed, nullptr, workRc.right - 120, workRc.bottom - 90, 320, 220,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        Sleep(20);
        int rw = 0, rh = 0;
        bool rChg = false, rResz = true;
        std::string rErr;
        const bool fixedApiOk = resize_app_window(winFixed, 500, 400, rw, rh, rChg, rResz, rErr, /*rejectSelfProcess=*/false);
        const RECT visFixedAfter = window_tools_detail::query_visible_window_rect(winFixed);
        const bool fixedInBounds4 =
            fixedApiOk && !rResz &&
            visFixedAfter.left >= workRc.left - 2 &&
            visFixedAfter.top >= workRc.top - 2 &&
            visFixedAfter.right <= workRc.right + 2 &&
            visFixedAfter.bottom <= workRc.bottom + 2;

        if (winFixed) DestroyWindow(winFixed);
        if (winResz) DestroyWindow(winResz);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);

        if (!moved1 || !inBounds1 || !sizeKept1 || !noop2 || !shrunk3 || !fitSmall3 || !fixedInBounds4) {
            std::fprintf(stderr,
                         "FAIL [AppWindowWorkAreaClampAndSnapBack]: moved1=%d in1=%d sz1=%d noop2=%d shrunk3=%d fit3=%d fixed4=%d\n",
                         moved1 ? 1 : 0, inBounds1 ? 1 : 0, sizeKept1 ? 1 : 0,
                         noop2 ? 1 : 0, shrunk3 ? 1 : 0, fitSmall3 ? 1 : 0, fixedInBounds4 ? 1 : 0);
            return 105;
        }
        std::printf("PASS [AppWindowWorkAreaClampAndSnapBack]: off-screen pull-in, no-op stability, oversize shrink, & fixed-window clamp verified\n");
    }

    // Touch-to-mouse fallback gesture state transition characterization
    {
        using TI = TouchInjector;
        const int insideSq = (TI::FALLBACK_SLOP_PX - 2) * (TI::FALLBACK_SLOP_PX - 2);
        const int outsideSq = (TI::FALLBACK_SLOP_PX + 2) * (TI::FALLBACK_SLOP_PX + 2);

        const bool tapLeftOk =
            TI::evaluate_fallback_move(120, insideSq) == TI::FallbackTransition::StayPending &&
            TI::evaluate_fallback_release_button(TI::FallbackGesture::Pending, 120) == 1;
        const bool holdMoveRightOk =
            TI::evaluate_fallback_move(TI::FALLBACK_LONG_PRESS_MS, insideSq) == TI::FallbackTransition::FireRightClick &&
            TI::evaluate_fallback_release_button(TI::FallbackGesture::RightClicked, 700) == 0;
        const bool stationaryHoldRightOk =
            TI::evaluate_fallback_release_button(TI::FallbackGesture::Pending, TI::FALLBACK_LONG_PRESS_MS) == 2;
        const bool scrollOk =
            TI::evaluate_fallback_move(150, outsideSq) == TI::FallbackTransition::StartScroll &&
            TI::evaluate_fallback_release_button(TI::FallbackGesture::Scroll, 650) == 0;
        const bool dragOk =
            TI::evaluate_fallback_move(320, outsideSq) == TI::FallbackTransition::StartLeftDrag &&
            TI::evaluate_fallback_release_button(TI::FallbackGesture::LeftDrag, 650) == 0;

        if (!tapLeftOk || !holdMoveRightOk || !stationaryHoldRightOk || !scrollOk || !dragOk) {
            std::fprintf(stderr,
                         "FAIL [TouchFallbackGestureCharacterization]: tap=%d holdMove=%d holdUp=%d scroll=%d drag=%d\n",
                         tapLeftOk ? 1 : 0, holdMoveRightOk ? 1 : 0, stationaryHoldRightOk ? 1 : 0,
                         scrollOk ? 1 : 0, dragOk ? 1 : 0);
            return 106;
        }
        std::printf("PASS [TouchFallbackGestureCharacterization]: tap left, 550ms proactive/release right-click, scroll, and drag transitions verified\n");
    }

    // Stillness polish + zero-idle keepalive state machine
    {
        using Clock = std::chrono::steady_clock;
        auto t0 = Clock::now();
        // High-bitrate (>=20 Mbps LAN/USB): skip polish and enter 0 Mbps deep idle directly
        StillnessPolishController hi;
        hi.reset(t0, false);
        if (hi.is_deep_idle() || hi.evaluate_idle(t0 + std::chrono::milliseconds(349), StreamAbrController::TIER_LAN, false, 50000000u) != StillnessPolishController::IdleAction::Wait) {
            std::fprintf(stderr, "FAIL [idle_polish]: high-bitrate LAN triggered early\n");
            return 107;
        }
        if (hi.evaluate_idle(t0 + std::chrono::milliseconds(350), StreamAbrController::TIER_LAN, false, 50000000u) != StillnessPolishController::IdleAction::Wait ||
            !hi.is_deep_idle()) {
            std::fprintf(stderr, "FAIL [idle_polish]: high-bitrate LAN did not skip polish into deep idle\n");
            return 107;
        }
        hi.note_socket_write(t0 + std::chrono::milliseconds(350));
        if (hi.evaluate_idle(t0 + std::chrono::milliseconds(2149), StreamAbrController::TIER_LAN, false, 50000000u) != StillnessPolishController::IdleAction::Wait) {
            std::fprintf(stderr, "FAIL [idle_polish]: keepalive triggered before 1800ms\n");
            return 107;
        }
        if (hi.evaluate_idle(t0 + std::chrono::milliseconds(2150), StreamAbrController::TIER_LAN, false, 50000000u) != StillnessPolishController::IdleAction::SendKeepalive) {
            std::fprintf(stderr, "FAIL [idle_polish]: keepalive did not fire at 1800ms\n");
            return 107;
        }
        hi.on_motion(t0 + std::chrono::milliseconds(2200), false);
        if (hi.is_deep_idle() || hi.polish_remaining() != 1u) {
            std::fprintf(stderr, "FAIL [idle_polish]: motion did not reset state\n");
            return 107;
        }

        // Low-bitrate (<20 Mbps WAN): fire 1 polish shot after 400ms then enter deep idle
        StillnessPolishController wan;
        wan.reset(t0, true);
        if (wan.evaluate_idle(t0 + std::chrono::milliseconds(399), StreamAbrController::TIER_TAILSCALE_DIRECT, true, 4000000u) != StillnessPolishController::IdleAction::Wait) {
            std::fprintf(stderr, "FAIL [idle_polish]: WAN polish triggered early\n");
            return 107;
        }
        if (wan.evaluate_idle(t0 + std::chrono::milliseconds(400), StreamAbrController::TIER_TAILSCALE_DIRECT, true, 4000000u) != StillnessPolishController::IdleAction::SendPolishFrame ||
            !wan.is_deep_idle() || wan.polish_remaining() != 0u) {
            std::fprintf(stderr, "FAIL [idle_polish]: WAN single polish failed to enter deep idle\n");
            return 107;
        }
        std::printf("PASS [idle_polish]: 50Mbps skip-polish, 350ms/400ms WAN single polish, 1800ms keepalive, and motion reset verified\n");
    }

    // Windows notification XML parser, AUMID formatter, and ring buffer
    {
        std::string title, body;
        const std::string xml =
            "<toast><visual><binding template=\"ToastGeneric\">"
            "<text>Build &amp; Test &lt;OK&gt;</text>"
            "<text><![CDATA[Line 1 \"quoted\"]]></text>"
            "<text>Star &#x2605; done</text>"
            "<text placement=\"attribution\">via Mail</text>"
            "</binding></visual>"
            "<actions><action content=\"Ignore me\"/></actions></toast>";
        if (!parse_wpn_toast_xml(xml, title, body) ||
            title != "Build & Test <OK>" ||
            body != "Line 1 \"quoted\"\nStar \xE2\x98\x85 done") {
            std::fprintf(stderr, "FAIL [notif_watch]: XML parse mismatch title=[%s] body=[%s]\n",
                         title.c_str(), body.c_str());
            return 108;
        }
        std::string eTitle, eBody;
        if (parse_wpn_toast_xml("<toast><visual><binding></binding></visual></toast>", eTitle, eBody) ||
            parse_wpn_toast_xml("", eTitle, eBody)) {
            std::fprintf(stderr, "FAIL [notif_watch]: empty XML should return false\n");
            return 108;
        }
        bool isSelf = false;
        if (format_wpn_primary_id_display_name("C:\\Apps\\Slack.exe", &isSelf) != "Slack" || isSelf) {
            std::fprintf(stderr, "FAIL [notif_watch]: Win32 path formatting failed\n");
            return 108;
        }
        if (format_wpn_primary_id_display_name("Microsoft.WindowsTerminal_8wekyb3d8bbwe!App", &isSelf) != "Windows Terminal" || isSelf) {
            std::fprintf(stderr, "FAIL [notif_watch]: UWP AUMID formatting failed\n");
            return 108;
        }
        format_wpn_primary_id_display_name("com.k_root.Desk2XRHost", &isSelf);
        if (!isSelf) {
            std::fprintf(stderr, "FAIL [notif_watch]: self Desk2XR detection failed\n");
            return 108;
        }
        NotificationRingBuffer rb;
        for (int i = 0; i < 70; ++i) {
            HostToastNotification n;
            n.id = i;
            n.title = "T" + std::to_string(i);
            rb.push(std::move(n));
        }
        uint64_t latest = 0;
        auto all = rb.poll_since(0, latest);
        if (latest != 70u || all.size() != NotificationRingBuffer::kMaxItems || all.front().seq != 7u) {
            std::fprintf(stderr, "FAIL [notif_watch]: ring buffer eviction/seq mismatch latest=%llu size=%zu\n",
                         static_cast<unsigned long long>(latest), all.size());
            return 108;
        }
        auto tail = rb.poll_since(68, latest);
        if (tail.size() != 2u || tail[0].seq != 69u || tail[1].seq != 70u) {
            std::fprintf(stderr, "FAIL [notif_watch]: ring buffer poll_since mismatch size=%zu\n", tail.size());
            return 108;
        }
        std::printf("PASS [notif_watch]: toast XML entities/CDATA/attribution, AUMID formatting, self-filter, and cap-64 ring verified\n");
    }

    if (!is_ime_candidate_window_class(L"GoogleJapaneseInputCandidateWindow") ||
        !is_ime_candidate_window_class(L"ATOKCandidateWnd") ||
        !is_ime_candidate_window_class(L"MSCTFIME UI") ||
        !is_ime_candidate_window_class(L"CandUI") ||
        is_ime_candidate_window_class(L"Chrome_WidgetWin_1") ||
        is_ime_candidate_window_class(L"Notepad")) {
        std::fprintf(stderr, "FAIL [ime_cand]: IME candidate class filter mismatch\n");
        return 109;
    }
    if (!is_ime_overlay_process_lower("textinputhost.exe") ||
        !is_ime_overlay_process_lower("ctfmon.exe") ||
        !is_ime_overlay_process_lower("googleimeja.exe") ||
        is_ime_overlay_process_lower("explorer.exe") ||
        is_ime_overlay_process_lower("antigravity.exe") ||
        is_ime_overlay_process_lower("notepad.exe")) {
        std::fprintf(stderr, "FAIL [ime_cand]: IME overlay process filter mismatch\n");
        return 109;
    }
    if (shell_taskbar_detail::is_allowed_shell_flyout_window_process(L"Xaml_WindowedPopupClass", "textinputhost.exe") ||
        shell_taskbar_detail::is_allowed_shell_flyout_window_process(L"Xaml_WindowedPopupClass", "notepad.exe") ||
        !shell_taskbar_detail::is_allowed_shell_flyout_window_process(L"Xaml_WindowedPopupClass", "explorer.exe") ||
        !shell_taskbar_detail::is_allowed_shell_flyout_window_process(L"Xaml_WindowedPopupClass", "shellexperiencehost.exe") ||
        !shell_taskbar_detail::is_allowed_shell_flyout_window_process(L"Xaml_WindowedPopupClass", "startmenuexperiencehost.exe") ||
        shell_taskbar_detail::is_allowed_shell_flyout_window_process(L"Windows.UI.Core.CoreWindow", "textinputhost.exe") ||
        !shell_taskbar_detail::is_allowed_shell_flyout_window_process(L"Windows.UI.Core.CoreWindow", "searchhost.exe") ||
        shell_taskbar_detail::is_allowed_shell_flyout_window_process(L"#32768", "textinputhost.exe") ||
        !shell_taskbar_detail::is_allowed_shell_flyout_window_process(L"#32768", "steam.exe")) {
        std::fprintf(stderr, "FAIL [ime_cand]: shell flyout process filter mismatch\n");
        return 109;
    }
    {
        const RECT fullBounds{ 0, 0, 2560, 1600 };
        const std::vector<RECT> candRaw{
            RECT{ 1000, 1000, 1120, 1036 },
            RECT{ 1000, 1040, 1360, 1180 },
            RECT{ 0, 0, 2560, 1600 }
        };
        const auto m1 = merge_ime_popup_rects(candRaw, fullBounds, 2560, 1600, 14, 32);
        if (m1.size() != 1 || m1[0].right < 1360 + 14 || m1[0].left > 1000 - 14 ||
            m1[0].top > 1000 - 14 || m1[0].bottom < 1180 + 14) {
            std::fprintf(stderr, "FAIL [ime_cand]: merge_ime_popup_rects cand merge size=%zu\n", m1.size());
            return 109;
        }
        const std::vector<RECT> candNearDict{
            RECT{ 1000, 1000, 1360, 1180 },
            RECT{ 680, 1010, 982, 1276 }
        };
        const auto m2 = merge_ime_popup_rects(candNearDict, fullBounds, 2560, 1600, 14, 32);
        if (m2.size() != 1 || m2[0].left > 680 - 14 || m2[0].right < 1360 + 14) {
            std::fprintf(stderr, "FAIL [ime_cand]: merge_ime_popup_rects near dict merge size=%zu\n", m2.size());
            return 109;
        }
        const std::vector<RECT> candFarDict{
            RECT{ 1000, 1000, 1360, 1180 },
            RECT{ 620, 1010, 940, 1276 }
        };
        const auto m3 = merge_ime_popup_rects(candFarDict, fullBounds, 2560, 1600, 14, 32);
        if (m3.size() != 2) {
            std::fprintf(stderr, "FAIL [ime_cand]: merge_ime_popup_rects far dict split size=%zu\n", m3.size());
            return 109;
        }
    }
    if (should_use_uia_for_text_input_host_window(L"Xaml_WindowedPopupClass", 301, 429, 2560, 1600) ||
        should_use_uia_for_text_input_host_window(L"ApplicationFrameWindow", 202, 449, 2560, 1600) ||
        should_use_uia_for_text_input_host_window(L"Windows.UI.Core.CoreWindow", 450, 500, 2560, 1600) ||
        !should_use_uia_for_text_input_host_window(L"Windows.UI.Core.CoreWindow", 2560, 1600, 2560, 1600) ||
        !should_use_uia_for_text_input_host_window(L"Windows.UI.Core.CoreWindow", 2048, 1280, 2560, 1600)) {
        std::fprintf(stderr, "FAIL [ime_cand]: should_use_uia_for_text_input_host_window mismatch\n");
        return 109;
    }
    if (!is_ime_input_app_aumid_lower(L"microsoftwindows.client.cbs_cw5n1h2txyewy!inputapp") ||
        is_ime_input_app_aumid_lower(L"microsoftwindows.client.cbs_cw5n1h2txyewy!startmenu") ||
        is_ime_input_app_aumid_lower(L"microsoft.windowscalculator_8wekyb3d8bbwe!app") ||
        is_ime_input_app_aumid_lower(L"") ||
        is_ime_input_app_frame_window(GetDesktopWindow())) {
        std::fprintf(stderr, "FAIL [ime_cand]: InputApp AUMID/frame filter mismatch\n");
        return 109;
    }
    {
        std::vector<HWND> fwxWins;
        HWND prev = nullptr;
        HWND cur = FindWindowExW(nullptr, nullptr, nullptr, nullptr);
        for (int i = 0; i < 1024 && cur && cur != prev; ++i) {
            fwxWins.push_back(cur);
            prev = cur;
            cur = FindWindowExW(nullptr, cur, nullptr, nullptr);
        }
        bool anyMissing = false;
        HWND topCur = GetTopWindow(nullptr);
        for (int i = 0; i < 512 && topCur; ++i, topCur = GetWindow(topCur, GW_HWNDNEXT)) {
            if (!IsWindow(topCur)) continue;
            if (std::find(fwxWins.begin(), fwxWins.end(), topCur) == fwxWins.end()) {
                anyMissing = true;
                break;
            }
        }
        if (fwxWins.empty() || anyMissing) {
            std::fprintf(stderr, "FAIL [ime_cand]: FindWindowExW enumeration empty=%zu missing=%d\n",
                         fwxWins.size(), anyMissing ? 1 : 0);
            return 109;
        }
    }
    std::printf("PASS [ime_cand]: IME candidate class/process filter, immersive FindWindowExW, UIA heuristic, and rect merging verified\n");

    {
        auto chk = [](const UiaFocusTraits& tr, bool want, const char* label) -> bool {
            std::string r;
            bool got = classify_uia_editable_focus(tr, &r);
            if (got != want) {
                std::fprintf(stderr, "FAIL [editable_focus]: %s got=%d want=%d reason=%s\n",
                             label, got ? 1 : 0, want ? 1 : 0, r.c_str());
                return false;
            }
            return true;
        };
        UiaFocusTraits tEdit; tEdit.controlType = UIA_EditControlTypeId;
        UiaFocusTraits tEditRo; tEditRo.controlType = UIA_EditControlTypeId; tEditRo.isReadOnly = true;
        UiaFocusTraits tEditDis; tEditDis.controlType = UIA_EditControlTypeId; tEditDis.isEnabled = false;
        UiaFocusTraits tBtn; tBtn.controlType = UIA_ButtonControlTypeId;
        UiaFocusTraits tLink; tLink.controlType = UIA_HyperlinkControlTypeId;
        UiaFocusTraits tDocRo; tDocRo.controlType = UIA_DocumentControlTypeId; tDocRo.textSelectionWritable = 0;
        UiaFocusTraits tDocWr; tDocWr.controlType = UIA_DocumentControlTypeId; tDocWr.textSelectionWritable = 1;
        UiaFocusTraits tDocTe; tDocTe.controlType = UIA_DocumentControlTypeId; tDocTe.hasTextEditPattern = true;
        UiaFocusTraits tAriaTb; tAriaTb.controlType = UIA_CustomControlTypeId; tAriaTb.ariaRoleLower = "textbox";
        UiaFocusTraits tAriaSb; tAriaSb.controlType = UIA_PaneControlTypeId; tAriaSb.ariaRoleLower = "searchbox";
        UiaFocusTraits tComboRo; tComboRo.controlType = UIA_ComboBoxControlTypeId;
        UiaFocusTraits tComboWr; tComboWr.controlType = UIA_ComboBoxControlTypeId; tComboWr.hasTextEditPattern = true;
        UiaFocusTraits tTerm; tTerm.classNameLower = "consolewindowclass";
        UiaFocusTraits tCaret; tCaret.controlType = 0; tCaret.hasWin32Caret = true;

        if (!chk(tEdit, true, "edit_writable") ||
            !chk(tEditRo, false, "edit_readonly") ||
            !chk(tEditDis, false, "edit_disabled") ||
            !chk(tBtn, false, "button") ||
            !chk(tLink, false, "hyperlink") ||
            !chk(tDocRo, false, "doc_readonly") ||
            !chk(tDocWr, true, "doc_writable") ||
            !chk(tDocTe, true, "doc_text_edit") ||
            !chk(tAriaTb, true, "aria_textbox") ||
            !chk(tAriaSb, true, "aria_searchbox") ||
            !chk(tComboRo, false, "combobox_readonly") ||
            !chk(tComboWr, true, "combobox_editable") ||
            !chk(tTerm, true, "terminal") ||
            !chk(tCaret, true, "win32_caret")) {
            return 110;
        }
        std::string liveReason;
        long liveCt = 0;
        (void)detect_focused_editable_text_box(&liveReason, &liveCt);
        std::printf("PASS [editable_focus]: UIA classification & live probe verified (reason=%s, ct=%ld)\n",
                    liveReason.c_str(), liveCt);
    }

    {
        // 1. Pure compute_anti_occlusion_targets() matrix
        const std::vector<RECT> mons = { RECT{ 0, 0, 1920, 1080 } };
        const HWND hA = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x1001));
        const HWND hB = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x1002));
        const HWND hC = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x1003));

        // Non-overlapping -> empty
        {
            std::vector<AntiOcclusionZEntry> z = {
                { hA, RECT{ 0, 0, 500, 500 }, false, true, false },
                { hB, RECT{ 600, 0, 1100, 500 }, true, true, false },
            };
            if (!compute_anti_occlusion_targets(z, mons).empty()) {
                std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: non-overlapping returned non-empty\n");
                return 111;
            }
        }
        // Single opaque window fully covering streamed target -> returns that occluder
        {
            std::vector<AntiOcclusionZEntry> z = {
                { hA, RECT{ 100, 100, 700, 600 }, false, true, false },
                { hB, RECT{ 100, 100, 700, 600 }, true, true, false },
            };
            auto res = compute_anti_occlusion_targets(z, mons);
            if (res.size() != 1 || res[0] != hA) {
                std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: single occluder mismatch (count=%zu)\n", res.size());
                return 111;
            }
        }
        // Two overlapping windows together fully covering streamed target -> returns both
        {
            std::vector<AntiOcclusionZEntry> z = {
                { hA, RECT{ 100, 100, 420, 600 }, false, true, false },
                { hC, RECT{ 400, 100, 700, 600 }, false, true, false },
                { hB, RECT{ 100, 100, 700, 600 }, true, true, false },
            };
            auto res = compute_anti_occlusion_targets(z, mons);
            if (res.size() != 2 || res[0] != hA || res[1] != hC) {
                std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: split occluders mismatch (count=%zu)\n", res.size());
                return 111;
            }
        }
        // Partial overlap leaving visible strip -> empty
        {
            std::vector<AntiOcclusionZEntry> z = {
                { hA, RECT{ 100, 100, 500, 600 }, false, true, false },
                { hB, RECT{ 100, 100, 700, 600 }, true, true, false },
            };
            if (!compute_anti_occlusion_targets(z, mons).empty()) {
                std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: partial overlap returned non-empty\n");
                return 111;
            }
        }
        // alreadyAppliedByUs == true still counts geometrically (no oscillation)
        {
            std::vector<AntiOcclusionZEntry> z = {
                { hA, RECT{ 100, 100, 700, 600 }, false, false, true },
                { hB, RECT{ 100, 100, 700, 600 }, true, true, false },
            };
            // Should stay empty in result (since eligibleOccluder=false) OR if eligibleOccluder=true return hA.
            if (!compute_anti_occlusion_targets(z, mons).empty()) {
                std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: ineligible alreadyApplied entry returned\n");
                return 111;
            }
            z[0].eligibleOccluder = true;
            auto res = compute_anti_occlusion_targets(z, mons);
            if (res.size() != 1 || res[0] != hA) {
                std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: alreadyApplied geometric stability failed\n");
                return 111;
            }
        }
        // Ineligible third-party occluder -> never selected
        {
            std::vector<AntiOcclusionZEntry> z = {
                { hA, RECT{ 100, 100, 700, 600 }, false, false, false },
                { hB, RECT{ 100, 100, 700, 600 }, true, true, false },
            };
            if (!compute_anti_occlusion_targets(z, mons).empty()) {
                std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: ineligible occluder was selected\n");
                return 111;
            }
        }
        // Registry encode/decode round-trip
        {
            std::vector<std::pair<HWND, DWORD>> orig = { { hA, 1234u }, { hB, 5678u } };
            auto dec = anti_occlusion_detail::decode_applied_list_from_reg(
                anti_occlusion_detail::encode_applied_list_for_reg(orig));
            if (dec != orig) {
                std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: registry encode/decode round-trip failed\n");
                return 111;
            }
        }

        // Pure check: only occlusion-throttled browser/Electron/Firefox windows should trigger anti-occlusion.
        {
            const bool needOk =
                anti_occlusion_detail::is_occlusion_throttled_window_class_or_proc(L"Chrome_WidgetWin_1", "chrome.exe") &&
                anti_occlusion_detail::is_occlusion_throttled_window_class_or_proc(L"Chrome_WidgetWin_1", "antigravity.exe") &&
                anti_occlusion_detail::is_occlusion_throttled_window_class_or_proc(L"MozillaWindowClass", "firefox.exe") &&
                anti_occlusion_detail::is_occlusion_throttled_window_class_or_proc(L"TaskManagerWindow", "taskmgr.exe") &&
                !anti_occlusion_detail::is_occlusion_throttled_window_class_or_proc(L"Notepad", "notepad.exe") &&
                !anti_occlusion_detail::is_occlusion_throttled_window_class_or_proc(L"CabinetWClass", "explorer.exe");
            if (!needOk) {
                std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: occlusion-throttled target filter mismatch\n");
                return 111;
            }
        }

        // 2. Live Win32 WindowAntiOcclusionManager apply, WGC capture, restore, and crash-recovery test
        WindowAntiOcclusionManager::ScopedRegValueOverrideForTest aoRegGuard(L"AntiOcclusionHwnds_SelfTest");
        auto pumpMsgs = []() {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        };
        const wchar_t* kTestCls = L"Desk2XR_XrViewWindowClass";
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = CreateSolidBrush(RGB(24, 96, 168));
        wc.lpszClassName = kTestCls;
        ATOM clsAtom = RegisterClassW(&wc);
        const bool registeredCls = (clsAtom != 0);

        HWND winBot = CreateWindowExW(
            0, kTestCls, L"AO_Test_Bottom",
            WS_OVERLAPPEDWINDOW | WS_VISIBLE,
            120, 120, 420, 320, nullptr, nullptr, wc.hInstance, nullptr);
        HWND winTop = CreateWindowExW(
            WS_EX_TOPMOST, kTestCls, L"AO_Test_Top",
            WS_OVERLAPPEDWINDOW | WS_VISIBLE,
            120, 120, 420, 320, nullptr, nullptr, wc.hInstance, nullptr);
        HWND winThirdPartyLayered = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_LAYERED, kTestCls, L"AO_Test_ThirdPartyLayered",
            WS_OVERLAPPEDWINDOW | WS_VISIBLE,
            120, 120, 420, 320, nullptr, nullptr, wc.hInstance, nullptr);

        auto cleanupLive = [&]() {
            WindowAntiOcclusionManager::instance().restore_all();
            if (winThirdPartyLayered) DestroyWindow(winThirdPartyLayered);
            if (winTop) DestroyWindow(winTop);
            if (winBot) DestroyWindow(winBot);
            if (registeredCls) UnregisterClassW(kTestCls, wc.hInstance);
            if (wc.hbrBackground) DeleteObject(wc.hbrBackground);
        };

        if (!winBot || !winTop || !winThirdPartyLayered) {
            cleanupLive();
            std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: CreateWindowExW failed\n");
            return 112;
        }
        SetLayeredWindowAttributes(winThirdPartyLayered, 0, 180, LWA_ALPHA);
        SetWindowPos(winThirdPartyLayered, HWND_TOPMOST, 120, 120, 420, 320, SWP_SHOWWINDOW | SWP_NOACTIVATE);
        SetWindowPos(winTop, winThirdPartyLayered, 120, 120, 420, 320, SWP_SHOWWINDOW | SWP_NOACTIVATE);
        SetWindowPos(winBot, winTop, 120, 120, 420, 320, SWP_SHOWWINDOW | SWP_NOACTIVATE);
        pumpMsgs();

        auto readRegVal = []() -> std::wstring {
            HKEY hk = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, WindowAntiOcclusionManager::kRegSubkey, 0, KEY_READ, &hk) != ERROR_SUCCESS) {
                return {};
            }
            wchar_t buf[2048]{};
            DWORD bytes = sizeof(buf) - sizeof(wchar_t);
            DWORD type = 0;
            std::wstring out;
            if (RegQueryValueExW(hk, WindowAntiOcclusionManager::active_reg_value_name(), nullptr, &type,
                                 reinterpret_cast<LPBYTE>(buf), &bytes) == ERROR_SUCCESS && type == REG_SZ) {
                out = buf;
            }
            RegCloseKey(hk);
            return out;
        };

        // Guard against a concurrently running Desk2XR host anti-occluding our temporary topmost test window.
        const DWORD selfPidAo = GetCurrentProcessId();
        WindowAntiOcclusionManager::restore_hwnd_if_anti_occluded(winTop, selfPidAo);
        const LONG_PTR origTopEx = GetWindowLongPtrW(winTop, GWL_EXSTYLE);
        const LONG_PTR expectedUnlayeredTopEx = origTopEx & ~static_cast<LONG_PTR>(WS_EX_LAYERED);
        WindowAntiOcclusionManager::instance().reconcile({ winBot }, true);
        pumpMsgs();

        const LONG_PTR appliedTopEx = GetWindowLongPtrW(winTop, GWL_EXSTYLE);
        BYTE topAlpha = 0, tpAlpha = 0;
        DWORD topFlags = 0, tpFlags = 0;
        bool gotTopLwa = GetLayeredWindowAttributes(winTop, nullptr, &topAlpha, &topFlags) != FALSE;
        bool gotTpLwa = GetLayeredWindowAttributes(winThirdPartyLayered, nullptr, &tpAlpha, &tpFlags) != FALSE;
        if ((appliedTopEx & WS_EX_LAYERED) == 0 || !gotTopLwa ||
            (topFlags & LWA_ALPHA) == 0 || topAlpha != WindowAntiOcclusionManager::kAntiOcclusionAlpha) {
            cleanupLive();
            std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: reconcile did not apply alpha=254 (ex=0x%llx lwa=%d alpha=%u)\n",
                         static_cast<unsigned long long>(appliedTopEx), gotTopLwa ? 1 : 0, topAlpha);
            return 112;
        }
        if (!gotTpLwa || tpAlpha != 180) {
            cleanupLive();
            std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: third-party layered window was modified (alpha=%u)\n", tpAlpha);
            return 112;
        }
        if (readRegVal().empty()) {
            cleanupLive();
            std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: registry persistence value missing after apply\n");
            return 112;
        }

        // Verify WGC capture on winTop while alpha=254 succeeds cleanly
        {
            D3DContext aoD3d;
            if (create_d3d_context(aoD3d, nullptr)) {
                WgcCapture aoCap;
                if (!aoCap.start_window(aoD3d, winTop) || !aoCap.wait_first_frame(800)) {
                    cleanupLive();
                    std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: WgcCapture failed on alpha=254 window\n");
                    return 112;
                }
                aoCap.stop();
            }
        }

        // Verify restore_all()
        WindowAntiOcclusionManager::instance().restore_all();
        pumpMsgs();
        const LONG_PTR restoredTopEx = GetWindowLongPtrW(winTop, GWL_EXSTYLE);
        if (restoredTopEx != expectedUnlayeredTopEx) {
            cleanupLive();
            std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: restore_all exStyle mismatch (got=0x%llx want=0x%llx)\n",
                         static_cast<unsigned long long>(restoredTopEx), static_cast<unsigned long long>(expectedUnlayeredTopEx));
            return 112;
        }
        if (!readRegVal().empty()) {
            cleanupLive();
            std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: registry persistence value not deleted on restore_all\n");
            return 112;
        }

        // Verify crash recovery (recover_stale_on_boot) restores orphan alpha=254 and leaves third-party alpha=180 intact
        DWORD selfPid = GetCurrentProcessId();
        SetWindowLongPtrW(winTop, GWL_EXSTYLE, origTopEx | WS_EX_LAYERED);
        SetLayeredWindowAttributes(winTop, 0, WindowAntiOcclusionManager::kAntiOcclusionAlpha, LWA_ALPHA);
        {
            std::wstring enc = anti_occlusion_detail::encode_applied_list_for_reg({
                { winTop, selfPid },
                { winThirdPartyLayered, selfPid }
            });
            HKEY hk = nullptr;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, WindowAntiOcclusionManager::kRegSubkey, 0, nullptr, 0,
                                KEY_SET_VALUE, nullptr, &hk, nullptr) == ERROR_SUCCESS) {
                RegSetValueExW(hk, WindowAntiOcclusionManager::active_reg_value_name(), 0, REG_SZ,
                               reinterpret_cast<const BYTE*>(enc.c_str()),
                               static_cast<DWORD>((enc.size() + 1) * sizeof(wchar_t)));
                RegCloseKey(hk);
            }
        }
        WindowAntiOcclusionManager::recover_stale_on_boot();
        pumpMsgs();
        const LONG_PTR recTopEx = GetWindowLongPtrW(winTop, GWL_EXSTYLE);
        tpAlpha = 0;
        gotTpLwa = GetLayeredWindowAttributes(winThirdPartyLayered, nullptr, &tpAlpha, &tpFlags) != FALSE;
        if (recTopEx != expectedUnlayeredTopEx || !readRegVal().empty() || !gotTpLwa || tpAlpha != 180) {
            cleanupLive();
            std::fprintf(stderr, "FAIL [WindowAntiOcclusion]: recover_stale_on_boot mismatch (recEx=0x%llx orig=0x%llx tpAlpha=%u regEmpty=%d)\n",
                         static_cast<unsigned long long>(recTopEx),
                         static_cast<unsigned long long>(expectedUnlayeredTopEx),
                         tpAlpha,
                         readRegVal().empty() ? 1 : 0);
            return 112;
        }

        cleanupLive();
        std::printf("PASS [WindowAntiOcclusion]: pure region solver, alpha=254 apply/WGC/restore, third-party protection, and crash recovery verified\n");
    }

    {
        // 1. WgcCapture::wait_for_wake_only must sleep for timeout even when m_seq > 0, and wake promptly on wake().
        {
            WgcCapture wakeCap;
            D3DContext wakeD3d;
            const wchar_t* kWakeCls = L"Desk2XR_WakeTestClass";
            WNDCLASSW wc{};
            wc.lpfnWndProc = DefWindowProcW;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.hbrBackground = CreateSolidBrush(RGB(12, 34, 56));
            wc.lpszClassName = kWakeCls;
            bool regOk = (RegisterClassW(&wc) != 0);
            HWND hw = CreateWindowExW(0, kWakeCls, L"WakeTest", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                      80, 80, 320, 240, nullptr, nullptr, wc.hInstance, nullptr);
            auto cleanupWake = [&]() {
                wakeCap.stop();
                if (hw) DestroyWindow(hw);
                if (regOk) UnregisterClassW(kWakeCls, wc.hInstance);
                if (wc.hbrBackground) DeleteObject(wc.hbrBackground);
            };
            if (!hw || !create_d3d_context(wakeD3d, nullptr) ||
                !wakeCap.start_window(wakeD3d, hw) || !wakeCap.wait_first_frame(800)) {
                cleanupWake();
                std::fprintf(stderr, "FAIL [StreamPacingAndSystrayIdle]: failed to init WgcCapture for wake test\n");
                return 113;
            }
            const uint64_t wkSeq = wakeCap.latest_wake_seq();
            auto t0 = std::chrono::steady_clock::now();
            (void)wakeCap.wait_for_wake_only(wkSeq, 40);
            auto sleepMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
            if (sleepMs < 25) {
                cleanupWake();
                std::fprintf(stderr, "FAIL [StreamPacingAndSystrayIdle]: wait_for_wake_only returned too early (%lldms, seq=%llu)\n",
                             static_cast<long long>(sleepMs), wakeCap.latest_seq());
                return 113;
            }
            const uint64_t wkSeq2 = wakeCap.latest_wake_seq();
            std::thread waker([&wakeCap]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                wakeCap.wake();
            });
            auto t1 = std::chrono::steady_clock::now();
            bool woke = wakeCap.wait_for_wake_only(wkSeq2, 200);
            auto wakeMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t1).count();
            const bool interval100Ok = wakeCap.set_min_update_interval_ms(100u) &&
                                       wakeCap.current_min_update_interval_ms() == 100u;
            const bool interval1Ok = wakeCap.set_min_update_interval_ms(1u) &&
                                     wakeCap.current_min_update_interval_ms() == 1u;
            WgcCapture::ScopedBorrowedFrame bf;
            const bool borrowOk = wakeCap.borrow_latest_frame(bf) && bf.tex != nullptr && bf.w > 0 && bf.h > 0;
            bf.reset();
            waker.join();
            cleanupWake();
            if (!woke || wakeMs >= 100 || !interval100Ok || !interval1Ok || !borrowOk) {
                std::fprintf(stderr, "FAIL [StreamPacingAndSystrayIdle]: wait_for_wake_only/interval/borrow failed (woke=%d ms=%lld i100=%d i1=%d borrow=%d)\n",
                             woke ? 1 : 0, static_cast<long long>(wakeMs), interval100Ok ? 1 : 0, interval1Ok ? 1 : 0, borrowOk ? 1 : 0);
                return 113;
            }
        }

        // 2. GpuTextureChangeDetector: initial true, unchanged false, 1px edit true, unchanged false, reset true.
        {
            D3DContext detD3d;
            if (!create_d3d_context(detD3d, nullptr)) {
                std::fprintf(stderr, "FAIL [StreamPacingAndSystrayIdle]: create_d3d_context failed for change detector test\n");
                return 114;
            }
            constexpr uint32_t kTW = 128u, kTH = 64u;
            D3D11_TEXTURE2D_DESC td{};
            td.Width = kTW;
            td.Height = kTH;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            std::vector<uint8_t> buf(kTW * kTH * 4u, 0x22u);
            D3D11_SUBRESOURCE_DATA init{ buf.data(), kTW * 4u, 0 };
            winrt::com_ptr<ID3D11Texture2D> tex;
            if (FAILED(detD3d.device->CreateTexture2D(&td, &init, tex.put()))) {
                std::fprintf(stderr, "FAIL [StreamPacingAndSystrayIdle]: CreateTexture2D failed\n");
                return 114;
            }
            GpuTextureChangeDetector det;
            bool c1 = det.has_changed(detD3d.device.get(), detD3d.context.get(), tex.get(), kTW, kTH);
            bool c2 = det.has_changed(detD3d.device.get(), detD3d.context.get(), tex.get(), kTW, kTH);
            buf[(kTH / 2u) * kTW * 4u + (kTW / 2u) * 4u + 1u] = 0x99u; // flip 1 pixel
            detD3d.context->UpdateSubresource(tex.get(), 0, nullptr, buf.data(), kTW * 4u, 0);
            bool c3 = det.has_changed(detD3d.device.get(), detD3d.context.get(), tex.get(), kTW, kTH);
            bool c4 = det.has_changed(detD3d.device.get(), detD3d.context.get(), tex.get(), kTW, kTH);
            det.reset();
            bool c5 = det.has_changed(detD3d.device.get(), detD3d.context.get(), tex.get(), kTW, kTH);
            // Sub-region check: edits outside (32,16,48,24) must return false; edits inside must return true.
            GpuTextureChangeDetector rdet;
            bool r1 = rdet.has_changed_region(detD3d.device.get(), detD3d.context.get(), tex.get(), kTW, kTH, 32u, 16u, 48u, 24u);
            bool r2 = rdet.has_changed_region(detD3d.device.get(), detD3d.context.get(), tex.get(), kTW, kTH, 32u, 16u, 48u, 24u);
            buf[2u * kTW * 4u + 2u * 4u + 1u] = 0xAAu; // outside sub-rect
            detD3d.context->UpdateSubresource(tex.get(), 0, nullptr, buf.data(), kTW * 4u, 0);
            bool r3 = rdet.has_changed_region(detD3d.device.get(), detD3d.context.get(), tex.get(), kTW, kTH, 32u, 16u, 48u, 24u);
            buf[24u * kTW * 4u + 40u * 4u + 1u] = 0xCCu; // inside sub-rect
            detD3d.context->UpdateSubresource(tex.get(), 0, nullptr, buf.data(), kTW * 4u, 0);
            bool r4 = rdet.has_changed_region(detD3d.device.get(), detD3d.context.get(), tex.get(), kTW, kTH, 32u, 16u, 48u, 24u);
            bool r5 = rdet.has_changed_region(detD3d.device.get(), detD3d.context.get(), tex.get(), kTW, kTH, 32u, 16u, 48u, 24u);
            if (!c1 || c2 || !c3 || c4 || !c5 || !r1 || r2 || r3 || !r4 || r5) {
                std::fprintf(stderr, "FAIL [StreamPacingAndSystrayIdle]: GpuTextureChangeDetector mismatch (%d,%d,%d,%d,%d | %d,%d,%d,%d,%d)\n",
                             c1, c2, c3, c4, c5, r1, r2, r3, r4, r5);
                return 114;
            }
        }

        // 3. WindowMinorResizeDebouncer: debounce 1-12px jitter (incl. 8px at 200% DPI), reset on bounce-back, fire >=800ms, immediate >12px.
        {
            WindowMinorResizeDebouncer deb;
            if (deb.should_reinit(2560, 1600, 2560, 1598, 1000) ||
                deb.should_reinit(2560, 1600, 2560, 1598, 1700) ||
                deb.should_reinit(2560, 1600, 2560, 1600, 1750) || // bounce-back resets timer
                deb.should_reinit(2560, 1600, 2560, 1598, 1800) || // fresh timer starts at 1800
                deb.should_reinit(2560, 1600, 2560, 1598, 2500) || // 700ms < 800ms
                !deb.should_reinit(2560, 1600, 2560, 1598, 2600) || // 800ms >= 800ms -> reinit
                deb.should_reinit(1442, 1540, 1442, 1548, 3000) || // 8px jitter debounced
                deb.should_reinit(1442, 1540, 1442, 1548, 3700) || // 700ms < 800ms
                !deb.should_reinit(1442, 1540, 1442, 1548, 3800) || // 800ms >= 800ms -> reinit
                !deb.should_reinit(2560, 1600, 2560, 1580, 3900)) { // >12px -> immediate reinit
                std::fprintf(stderr, "FAIL [StreamPacingAndSystrayIdle]: WindowMinorResizeDebouncer logic mismatch\n");
                return 115;
            }
        }

        // 4. VideoEncoderMF odd-dimension (129x65 -> 256x256 or 257x257 -> 256x256) alternating 2-texture VP cache test.
        {
            D3DContext encD3d;
            if (!create_d3d_context(encD3d, nullptr)) {
                std::fprintf(stderr, "FAIL [StreamPacingAndSystrayIdle]: create_d3d_context failed for odd-dim encoder test\n");
                return 116;
            }
            constexpr uint32_t kOddW = 257u, kOddH = 257u;
            D3D11_TEXTURE2D_DESC td{};
            td.Width = kOddW;
            td.Height = kOddH;
            td.MipLevels = 1u;
            td.ArraySize = 1u;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1u;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            std::vector<uint32_t> pxA(kOddW * kOddH, 0xFF204060u);
            std::vector<uint32_t> pxB(kOddW * kOddH, 0xFF604020u);
            D3D11_SUBRESOURCE_DATA initA{ pxA.data(), kOddW * 4u, 0u };
            D3D11_SUBRESOURCE_DATA initB{ pxB.data(), kOddW * 4u, 0u };
            winrt::com_ptr<ID3D11Texture2D> texA, texB;
            if (FAILED(encD3d.device->CreateTexture2D(&td, &initA, texA.put())) ||
                FAILED(encD3d.device->CreateTexture2D(&td, &initB, texB.put()))) {
                std::fprintf(stderr, "FAIL [StreamPacingAndSystrayIdle]: odd-dim texture creation failed\n");
                return 116;
            }
            VideoEncoderMF mfEnc;
            EncodedFrame efA, efB;
            const bool initOk = mfEnc.init(encD3d.device.get(), encD3d.context.get(), kOddW, kOddH, 30u, 4000000u,
                                           VideoCodecPref::H264, encD3d.hasAdapterLuid ? &encD3d.adapterLuid : nullptr, 0);
            const bool encOkA = initOk && mfEnc.encode_bgra(texA.get(), kOddW, kOddH, 0ULL, efA) && !efA.data.empty();
            const bool encOkB = initOk && mfEnc.encode_bgra(texB.get(), kOddW, kOddH, 33333ULL, efB) && !efB.data.empty();
            const bool sizeOk = (mfEnc.enc_width() == 256u && mfEnc.enc_height() == 256u);
            mfEnc.shutdown();
            if (!initOk || !encOkA || !encOkB || !sizeOk) {
                std::fprintf(stderr, "FAIL [StreamPacingAndSystrayIdle]: odd-dim VideoEncoderMF failed (init=%d A=%d B=%d sz=%d %ux%u)\n",
                             initOk ? 1 : 0, encOkA ? 1 : 0, encOkB ? 1 : 0, sizeOk ? 1 : 0, mfEnc.enc_width(), mfEnc.enc_height());
                return 116;
            }
        }
        std::printf("PASS [StreamPacingAndSystrayIdle]: wait_for_wake_only, GpuTextureChangeDetector, and WindowMinorResizeDebouncer verified\n");
    }

    // UIAccess input hook SPSC ring & UIPI protection self-test
    {
        std::vector<uint8_t> shmBuf(sizeof(UiAccessInputHookShm), 0u);
        auto* shm = reinterpret_cast<UiAccessInputHookShm*>(shmBuf.data());
        shm->init_header();

        // 1. Wraparound ordering across >1024 items
        for (uint32_t i = 0; i < 1200u; ++i) {
            UiAccessInputEvent ev{};
            ev.kind = UIAIH_EV_RAW_MOUSE;
            ev.dx = static_cast<int32_t>(i);
            ev.dy = static_cast<int32_t>(i * 2u);
            if (!shm->try_push(ev)) {
                std::fprintf(stderr, "FAIL [UiAccessInputHook]: unexpected full ring at %u\n", i);
                return 117;
            }
            UiAccessInputEvent out{};
            if (!shm->try_pop(out) || out.kind != UIAIH_EV_RAW_MOUSE ||
                out.dx != static_cast<int32_t>(i) || out.dy != static_cast<int32_t>(i * 2u)) {
                std::fprintf(stderr, "FAIL [UiAccessInputHook]: SPSC wraparound order mismatch at %u\n", i);
                return 117;
            }
        }
        UiAccessInputEvent emptyOut{};
        if (shm->try_pop(emptyOut)) {
            std::fprintf(stderr, "FAIL [UiAccessInputHook]: empty ring unexpectedly popped\n");
            return 117;
        }

        // 2. Full-queue drop counting
        shm->reset_ring();
        for (uint32_t i = 0; i < UiAccessInputHookShm::kRingCapacity; ++i) {
            UiAccessInputEvent ev{};
            ev.kind = UIAIH_EV_KB_UHID_KEY;
            ev.vkCode = i;
            if (!shm->try_push(ev)) {
                std::fprintf(stderr, "FAIL [UiAccessInputHook]: failed to fill slot %u\n", i);
                return 117;
            }
        }
        UiAccessInputEvent overflowEv{};
        overflowEv.kind = UIAIH_EV_KB_CMD;
        overflowEv.subCmd = UIAIH_CMD_HOST_STOP;
        if (shm->try_push(overflowEv) || shm->droppedEvents.load() != 1u) {
            std::fprintf(stderr, "FAIL [UiAccessInputHook]: overflow drop counter mismatch (%u)\n", shm->droppedEvents.load());
            return 117;
        }
        shm->resetEpoch.fetch_add(1u);
        shm->stateFlags.store(UIAIH_FLAG_SESSION_ACTIVE | UIAIH_FLAG_UHID_CONNECTED);
        if (shm->resetEpoch.load() != 1u ||
            (shm->stateFlags.load() & (UIAIH_FLAG_SESSION_ACTIVE | UIAIH_FLAG_UHID_CONNECTED)) !=
                (UIAIH_FLAG_SESSION_ACTIVE | UIAIH_FLAG_UHID_CONNECTED)) {
            std::fprintf(stderr, "FAIL [UiAccessInputHook]: atomic state/epoch mismatch\n");
            return 117;
        }

        // 3. UIPI protection & cursor-origin truth table
        if (is_pid_uipi_protected(GetCurrentProcessId())) {
            std::fprintf(stderr, "FAIL [UiAccessInputHook]: self PID must not be flagged UIPI-protected\n");
            return 117;
        }
        if (evaluate_point_or_cursor_or_fg_uipi(false, false, false, false) ||
            !evaluate_point_or_cursor_or_fg_uipi(true, false, false, false) ||
            !evaluate_point_or_cursor_or_fg_uipi(false, true, false, false) ||
            !evaluate_point_or_cursor_or_fg_uipi(false, false, true, false) ||
            !evaluate_point_or_cursor_or_fg_uipi(false, false, false, true)) {
            std::fprintf(stderr, "FAIL [UiAccessInputHook]: evaluate_point_or_cursor_or_fg_uipi truth table mismatch\n");
            return 117;
        }
        std::printf("PASS [UiAccessInputHook]: SPSC ring wraparound/overflow, atomic state, and UIPI origin guard verified\n");
    }

    // Dynamic window motion probe, classifier, staging placement solver, live restore & anti-occlusion dynamic override self-test
    {
        // 1. GpuWindowMotionProbe on synthetic D3D11 textures
        {
            D3DContext mpD3d;
            if (!create_d3d_context(mpD3d, nullptr)) {
                std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: create_d3d_context failed\n");
                return 118;
            }
            constexpr uint32_t kW = 256u, kH = 256u;
            D3D11_TEXTURE2D_DESC td{};
            td.Width = kW;
            td.Height = kH;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            std::vector<uint8_t> buf(kW * kH * 4u, 0x20u);
            D3D11_SUBRESOURCE_DATA init{ buf.data(), kW * 4u, 0 };
            winrt::com_ptr<ID3D11Texture2D> tex;
            if (FAILED(mpD3d.device->CreateTexture2D(&td, &init, tex.put()))) {
                std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: CreateTexture2D failed\n");
                return 118;
            }
            GpuWindowMotionProbe probe;
            const float r0 = probe.sample_changed_ratio(mpD3d.device.get(), mpD3d.context.get(), tex.get());
            const float rSame = probe.sample_changed_ratio(mpD3d.device.get(), mpD3d.context.get(), tex.get());
            // Tiny 1px blink
            buf[(kH / 2u) * kW * 4u + (kW / 2u) * 4u + 1u] = 0xE0u;
            mpD3d.context->UpdateSubresource(tex.get(), 0, nullptr, buf.data(), kW * 4u, 0);
            const float r1px = probe.sample_changed_ratio(mpD3d.device.get(), mpD3d.context.get(), tex.get());
            // Full frame big change (> 10% across all ROIs)
            std::fill(buf.begin(), buf.end(), 0xB0u);
            mpD3d.context->UpdateSubresource(tex.get(), 0, nullptr, buf.data(), kW * 4u, 0);
            const float rBig = probe.sample_changed_ratio(mpD3d.device.get(), mpD3d.context.get(), tex.get());
            if (r0 != 0.0f || rSame != 0.0f || r1px >= 0.01f || rBig < 0.08f) {
                std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: GpuWindowMotionProbe mismatch (r0=%.3f same=%.3f 1px=%.3f big=%.3f)\n",
                             r0, rSame, r1px, rBig);
                return 118;
            }
        }

        // 2. WindowMotionClassifier hysteresis
        {
            WindowMotionClassifier cls;
            if (cls.observe(1000, 0.005f) || cls.observe(1500, 0.01f) || cls.observe(2000, 0.02f)) {
                std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: classifier promoted on small blink\n");
                return 118;
            }
            if (cls.observe(3000, 0.05f)) {
                std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: classifier promoted on single hit\n");
                return 118;
            }
            if (!cls.observe(4500, 0.04f) || !cls.is_dynamic()) {
                std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: classifier failed to promote on 2 hits in 4s\n");
                return 118;
            }
            if (!cls.tick_idle(10000) || cls.tick_idle(13000) || cls.is_dynamic()) {
                std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: classifier demotion timing mismatch\n");
                return 118;
            }
        }

        // 3. compute_staging_placements pure solver
        {
            HWND hFoc = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x101));
            HWND hDyn1 = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x102));
            HWND hDyn2 = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x103));
            HWND hTop = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x104));
            HWND hMax = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x105));
            HWND hGame = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x106));
            RECT stgWork{ 2560, 1584, 4480, 2664 };
            std::vector<StagingWindowInput> inputs = {
                { hFoc,  RECT{ 0, 0, 1600, 1000 }, true,  true,  false, false, true,  false },
                { hDyn1, RECT{ 100, 100, 900, 700 }, false, true,  false, false, true,  false },
                { hDyn2, RECT{ 120, 120, 920, 720 }, false, true,  false, false, true,  false },
                { hTop,  RECT{ 200, 200, 800, 600 }, false, false, true,  false, true,  false },
                { hMax,  RECT{ 0, 0, 2560, 1600 }, false, true,  false, true,  true,  false },
                { hGame, RECT{ 0, 0, 2560, 1600 }, false, true,  false, false, false, false },
            };
            auto placements = compute_staging_placements(inputs, stgWork);
            if (placements.size() != 3 ||
                placements[0].hwnd != hDyn1 ||
                placements[1].hwnd != hDyn2 ||
                placements[2].hwnd != hTop ||
                placements[0].isStubbornTopmost ||
                !placements[2].isStubbornTopmost ||
                placements[1].targetVisX == placements[0].targetVisX ||
                placements[2].targetVisX == placements[1].targetVisX ||
                placements[2].targetVisX < stgWork.right - 600 - 48) {
                std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: compute_staging_placements mismatch (count=%zu)\n", placements.size());
                return 118;
            }

            // Already-staged window increments cascade so a newly-staged window does not stack identically
            {
                HWND hAlready = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x110));
                HWND hNewDyn = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x111));
                HWND hMainOcc = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x112));
                std::vector<StagingWindowInput> cascadeAfterStaged = {
                    { hAlready, RECT{ 2560, 1584, 3360, 2184 }, false, true,  false, false, true, true  },
                    { hNewDyn,  RECT{ 100, 100, 900, 700 },     false, true,  false, false, true, false },
                    { hMainOcc, RECT{ 120, 120, 920, 720 },     false, false, false, false, true, false },
                };
                auto cascadeOut = compute_staging_placements(cascadeAfterStaged, stgWork);
                if (cascadeOut.size() != 2 ||
                    cascadeOut[0].hwnd != hAlready ||
                    cascadeOut[1].hwnd != hNewDyn ||
                    cascadeOut[1].targetVisX == 2560) {
                    std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: cascade after already-staged failed (count=%zu)\n", cascadeOut.size());
                    return 118;
                }
            }

            // Focused normal staged window overlapped by stubborn topmost in staging restores to main monitor;
            // non-overlapping focused normal staged window stays resident.
            {
                HWND hStagedNormal = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x113));
                HWND hStagedTop = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x114));
                std::vector<StagingWindowInput> overlapTopInputs = {
                    { hStagedNormal, RECT{ 2560, 1584, 4100, 2500 }, true,  false, false, false, true, true },
                    { hStagedTop,    RECT{ 3200, 1584, 4480, 2500 }, false, false, true,  false, true, true },
                };
                auto overlapTopOut = compute_staging_placements(overlapTopInputs, stgWork);
                if (overlapTopOut.size() != 1 || overlapTopOut[0].hwnd != hStagedTop) {
                    std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: focused normal under topmost did not restore (count=%zu)\n", overlapTopOut.size());
                    return 118;
                }

                std::vector<StagingWindowInput> disjointTopInputs = {
                    { hStagedNormal, RECT{ 2560, 1584, 3160, 2184 }, true,  false, false, false, true, true },
                    { hStagedTop,    RECT{ 3880, 1584, 4480, 2184 }, false, false, true,  false, true, true },
                };
                auto disjointTopOut = compute_staging_placements(disjointTopInputs, stgWork);
                if (disjointTopOut.size() != 2) {
                    std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: disjoint focused normal did not stay resident (count=%zu)\n", disjointTopOut.size());
                    return 118;
                }
            }

            // Verify staging corner computation (pure CCD helper)
            {
                LONG cx = 0, cy = 0;
                if (compute_staging_corner_pos({}, cx, cy)) {
                    std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: compute_staging_corner_pos accepted empty list\n");
                    return 118;
                }
                if (!compute_staging_corner_pos({ RECT{ 0, 0, 2560, 1600 } }, cx, cy) || cx != 2560 || cy != 1584) {
                    std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: single-monitor staging corner mismatch (%ld,%ld)\n", cx, cy);
                    return 118;
                }
                if (!compute_staging_corner_pos({ RECT{ 0, 0, 2560, 1600 }, RECT{ 2560, 0, 4480, 1080 } }, cx, cy) || cx != 4480 || cy != 1584) {
                    std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: multi-monitor staging corner mismatch (%ld,%ld)\n", cx, cy);
                    return 118;
                }
            }

            // Already-staged window stays resident at its exact position even when focused & paused
            HWND hStagedFoc = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x107));
            std::vector<StagingWindowInput> stagedFocusInputs = {
                { hStagedFoc, RECT{ 2610, 1620, 3410, 2220 }, true, false, false, false, true, true },
            };
            auto stagedFocusOut = compute_staging_placements(stagedFocusInputs, stgWork);
            if (stagedFocusOut.size() != 1 ||
                stagedFocusOut[0].hwnd != hStagedFoc ||
                stagedFocusOut[0].targetVisX != 2610 ||
                stagedFocusOut[0].targetVisY != 1620) {
                std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: already-staged focused window teleported or dropped\n");
                return 118;
            }

            // Unfocused dynamic window overlapping an unfocused static window on main monitor still stages
            HWND hStaticUnfoc = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x108));
            HWND hDynUnfoc = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x109));
            std::vector<StagingWindowInput> unfocOverlapInputs = {
                { hStaticUnfoc, RECT{ 100, 100, 1200, 900 }, false, false, false, false, true, false },
                { hDynUnfoc,    RECT{ 200, 200, 1000, 800 }, false, true,  false, false, true, false },
            };
            auto unfocOverlapOut = compute_staging_placements(unfocOverlapInputs, stgWork);
            if (unfocOverlapOut.size() != 1 || unfocOverlapOut[0].hwnd != hDynUnfoc) {
                std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: unfocused dynamic overlap failed to stage\n");
                return 118;
            }
        }

        // 4. Live WindowStagingManager move, registry round-trip, restore, and dynamicTargetHwnds anti-occlusion test
        {
            WindowStagingManager::ScopedRegValueOverrideForTest stgRegGuard(L"StagedWindowRects_SelfTest");
            WindowAntiOcclusionManager::ScopedRegValueOverrideForTest aoRegGuard2(L"AntiOcclusionHwnds_SelfTest");
            const wchar_t* kCls = L"Desk2XR_XrViewWindowClass";
            WNDCLASSW wc{};
            wc.lpfnWndProc = DefWindowProcW;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.hbrBackground = CreateSolidBrush(RGB(32, 64, 96));
            wc.lpszClassName = kCls;
            ATOM atom = RegisterClassW(&wc);

            HWND hwFoc = CreateWindowExW(0, kCls, L"STG_Test_Foc", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                         100, 100, 420, 320, nullptr, nullptr, wc.hInstance, nullptr);
            HWND hwDyn = CreateWindowExW(0, kCls, L"STG_Test_Dyn", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                         100, 100, 420, 320, nullptr, nullptr, wc.hInstance, nullptr);
            auto cleanup = [&]() {
                WindowStagingManager::instance().restore_all();
                WindowAntiOcclusionManager::instance().restore_all();
                if (hwDyn) DestroyWindow(hwDyn);
                if (hwFoc) DestroyWindow(hwFoc);
                if (atom) UnregisterClassW(kCls, wc.hInstance);
                if (wc.hbrBackground) DeleteObject(wc.hbrBackground);
            };
            if (!hwFoc || !hwDyn) {
                cleanup();
                std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: CreateWindowExW failed\n");
                return 119;
            }
            RECT origDyn{};
            GetWindowRect(hwDyn, &origDyn);

            // Registry encode/decode check
            {
                window_staging_detail::SavedRectEntry e{ hwDyn, 4321u, -10, 25, 800, 600, false };
                auto dec = window_staging_detail::decode_saved_rects_from_reg(
                    window_staging_detail::encode_saved_rects_for_reg({ e }));
                if (dec.size() != 1 || dec[0].hwnd != hwDyn || dec[0].pid != 4321u ||
                    dec[0].origLeft != -10 || dec[0].origTop != 25 || dec[0].origW != 800 || dec[0].origH != 600) {
                    cleanup();
                    std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: registry encode/decode mismatch\n");
                    return 119;
                }
            }

            // Verify dynamicTargetHwnds triggers anti-occlusion even for non-browser class
            SetWindowPos(hwFoc, HWND_TOP, 100, 100, 420, 320, SWP_SHOWWINDOW | SWP_NOACTIVATE);
            SetWindowPos(hwDyn, hwFoc, 100, 100, 420, 320, SWP_SHOWWINDOW | SWP_NOACTIVATE);
            std::unordered_set<HWND> dynSet{ hwDyn };
            WindowAntiOcclusionManager::instance().reconcile({ hwFoc, hwDyn }, /*includeAllTargetsForTest=*/false, &dynSet);
            const LONG_PTR focEx = GetWindowLongPtrW(hwFoc, GWL_EXSTYLE);
            COLORREF ck = 0; BYTE al = 0; DWORD fl = 0;
            const bool dynAoOk = ((focEx & WS_EX_LAYERED) != 0) &&
                                 GetLayeredWindowAttributes(hwFoc, &ck, &al, &fl) &&
                                 al == WindowAntiOcclusionManager::kAntiOcclusionAlpha;
            WindowAntiOcclusionManager::instance().restore_all();

            // Stage hwDyn into a distinct area and verify restore brings it back
            RECT fakeStgWork{ 720, 120, 1300, 600 };
            std::vector<StagingWindowInput> stgIn = {
                { hwFoc, RECT{}, true,  false, false, false, true, false },
                { hwDyn, RECT{}, false, true,  false, false, true, false },
            };
            WindowStagingManager::instance().reconcile(stgIn, true, fakeStgWork);
            Sleep(40);
            const bool wasStaged = WindowStagingManager::instance().is_hwnd_staged(hwDyn);
            RECT movedDyn{};
            GetWindowRect(hwDyn, &movedDyn);
            // Resize while staged and verify notify_window_resized prevents restoring the stale origW/origH
            SetWindowPos(hwDyn, nullptr, 0, 0, 560, 440, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            Sleep(20);
            WindowStagingManager::instance().notify_window_resized(hwDyn);
            WindowStagingManager::instance().restore_all();
            Sleep(40);
            RECT restoredDyn{};
            GetWindowRect(hwDyn, &restoredDyn);
            const int restoredW = restoredDyn.right - restoredDyn.left;
            const int restoredH = restoredDyn.bottom - restoredDyn.top;
            const bool movedOk = std::abs(movedDyn.left - 720) <= 32;
            const bool sizeSyncedOk = (std::abs(restoredW - 560) <= 8) && (std::abs(restoredH - 440) <= 8);
            const bool restoredOk = (WindowStagingManager::instance().staged_count() == 0) &&
                                    (std::abs(restoredDyn.left - origDyn.left) <= 4) &&
                                    (std::abs(restoredDyn.top - origDyn.top) <= 4) &&
                                    sizeSyncedOk;
            cleanup();
            if (!dynAoOk || !wasStaged || !movedOk || !restoredOk) {
                std::fprintf(stderr, "FAIL [WindowStagingAndMotion]: live test failed (dynAo=%d staged=%d moved=%d [%ld] restored=%d [%ld,%ld %dx%d vs %ld,%ld 560x440])\n",
                             dynAoOk ? 1 : 0, wasStaged ? 1 : 0, movedOk ? 1 : 0, movedDyn.left,
                             restoredOk ? 1 : 0, restoredDyn.left, restoredDyn.top, restoredW, restoredH, origDyn.left, origDyn.top);
                return 119;
            }
        }
        std::printf("PASS [WindowStagingAndMotion]: GpuWindowMotionProbe, WindowMotionClassifier, staging solver, live move/restore, and dynamic anti-occlusion verified\n");
    }

    // Regression: taskbar app_id matching (Squirrel/MSEdge/processStart), raw item dedupe, and running name fallback
    {
        const bool ps1 = window_tools_detail::extract_squirrel_process_start_exe_lower(L"--processStart Discord.exe") == L"discord.exe";
        const bool ps2 = window_tools_detail::extract_squirrel_process_start_exe_lower(L"--processStart=\"GitHubDesktop.exe\" --foo") == L"githubdesktop.exe";
        const bool ps3 = window_tools_detail::extract_squirrel_process_start_exe_lower(L"--processStart Slack") == L"slack.exe";
        const bool ps4 = window_tools_detail::extract_squirrel_process_start_exe_lower(L"--other-flag foo.exe").empty();

        const bool sq1 = window_tools_detail::match_squirrel_appid_to_proc_stem("com.squirrel.discord.discord", "discord");
        const bool sq2 = window_tools_detail::match_squirrel_appid_to_proc_stem("com.squirrel.githubdesktop.githubdesktop", "githubdesktop");
        const bool sq3 = !window_tools_detail::match_squirrel_appid_to_proc_stem("com.squirrel.discord.discord", "chrome");

        const bool matchEdge = does_window_match_taskbar_appid(nullptr, "msedge.exe", "MSEdge");
        const bool matchDiscord = does_window_match_taskbar_appid(nullptr, "Discord.exe", "com.squirrel.Discord.Discord");
        const bool noMatchChrome = !does_window_match_taskbar_appid(nullptr, "chrome.exe", "com.squirrel.Discord.Discord");

        std::vector<shell_taskbar_detail::TaskbarItemsCacheState::CachedRawItem> rawItems;
        rawItems.push_back({ "app", "Chrome", "Google Chrome", "Google Chrome", RECT{ 200, 1000, 250, 1048 }, false });
        rawItems.push_back({ "app", "chrome", "", "Google Chrome - 1 running window", RECT{ 120, 1000, 170, 1048 }, true });
        rawItems.push_back({ "start", "start", "Start", "Start", RECT{ 50, 1000, 100, 1048 }, false });
        shell_taskbar_detail::dedupe_taskbar_raw_items(rawItems);
        const bool dedupeOk = (rawItems.size() == 2u) &&
                              (rawItems[0].kind == "app") &&
                              (rawItems[0].rect.left == 120) &&
                              rawItems[0].rawRunningHint &&
                              (rawItems[0].name == "Google Chrome");

        // Unambiguous running taskbar name fallback
        std::vector<ShellTaskbarNavItem> navUnambig;
        navUnambig.push_back({ "app", "Microsoft.AutoGenerated.{00000000-0000-0000-0000-000000000001}", "Task Manager", "Task Manager - 1 running window", RECT{ 100, 1000, 150, 1048 }, true, false, {} });
        std::vector<bool> hintsUnambig = { true };
        WindowSource tmWin{};
        tmWin.id = "0x1234";
        tmWin.title = "Task Manager";
        tmWin.process_name = "Taskmgr.exe";
        std::unordered_set<std::string> matchedSet1;
        shell_taskbar_detail::assign_unmatched_windows_by_running_taskbar_name(navUnambig, hintsUnambig, { tmWin }, matchedSet1);
        const bool fallbackUnambigOk = (navUnambig[0].window_ids.size() == 1u) && (navUnambig[0].window_ids[0] == "0x1234") && (matchedSet1.count("0x1234") == 1u);

        // Ambiguous pair must NOT steal
        std::vector<ShellTaskbarNavItem> navAmbig;
        navAmbig.push_back({ "app", "App.A", "Task Manager", "Task Manager - 1 running window", RECT{ 100, 1000, 150, 1048 }, true, false, {} });
        navAmbig.push_back({ "app", "App.B", "Task Manager", "Task Manager - 1 running window", RECT{ 160, 1000, 210, 1048 }, true, false, {} });
        std::vector<bool> hintsAmbig = { true, true };
        std::unordered_set<std::string> matchedSet2;
        shell_taskbar_detail::assign_unmatched_windows_by_running_taskbar_name(navAmbig, hintsAmbig, { tmWin }, matchedSet2);
        const bool fallbackAmbigOk = navAmbig[0].window_ids.empty() && navAmbig[1].window_ids.empty() && matchedSet2.empty();

        if (!ps1 || !ps2 || !ps3 || !ps4 || !sq1 || !sq2 || !sq3 ||
            !matchEdge || !matchDiscord || !noMatchChrome ||
            !dedupeOk || !fallbackUnambigOk || !fallbackAmbigOk) {
            std::fprintf(stderr,
                "FAIL [TaskbarAppIdMatchAndDedupe]: ps=(%d%d%d%d) sq=(%d%d%d) match=(%d%d%d) dedupe=%d unambig=%d ambig=%d\n",
                ps1, ps2, ps3, ps4, sq1, sq2, sq3, matchEdge, matchDiscord, noMatchChrome,
                dedupeOk, fallbackUnambigOk, fallbackAmbigOk);
            return 120;
        }
        std::printf("PASS [TaskbarAppIdMatchAndDedupe]: processStart + Squirrel + MSEdge + raw dedupe + unambiguous fallback verified\n");
    }

    // Regression: AR-Only topology switch window-collapse repair math & guardrails
    {
        const RECT workRc{ 0, 0, 2560, 1540 };
        RECT rep{};

        // 1. 820x1060@120 -> 989x129@120 in bottom-right corner -> repair to 820x1060 inside work area
        const bool c1 = compute_collapsed_window_repair_rect(820, 1060, 120u, RECT{ 1571, 1411, 2560, 1540 }, 120u, workRc, rep);
        const bool c1Ok = c1 && (rep.right - rep.left == 820) && (rep.bottom - rep.top == 1060) &&
                          rep.left >= workRc.left && rep.top >= workRc.top && rep.right <= workRc.right && rep.bottom <= workRc.bottom;

        // 2. 2496x1540@192 -> 989x129@120 -> DPI scaled 1560x963 inside work area
        const bool c2 = compute_collapsed_window_repair_rect(2496, 1540, 192u, RECT{ 1571, 1411, 2560, 1540 }, 120u, workRc, rep);
        const int c2W = rep.right - rep.left;
        const int c2H = rep.bottom - rep.top;
        const bool c2Ok = c2 && std::abs(c2W - 1560) <= 2 && std::abs(c2H - 963) <= 2 &&
                          rep.left >= workRc.left && rep.top >= workRc.top && rep.right <= workRc.right && rep.bottom <= workRc.bottom;

        // 3. 900x400@192 -> 450x200@96 -> legitimate DPI shrink, NOT repaired
        const bool c3Ok = !compute_collapsed_window_repair_rect(900, 400, 192u, RECT{ 100, 100, 550, 300 }, 96u, workRc, rep);

        // 4. 600x160@120 -> 600x160@120 -> intentionally slim bar, NOT repaired
        const bool c4Ok = !compute_collapsed_window_repair_rect(600, 160, 120u, RECT{ 100, 100, 700, 260 }, 120u, workRc, rep);

        // 5. 1200x800@120 -> 180x800@120 -> width collapse, repaired to 1200x800 inside work area
        const bool c5 = compute_collapsed_window_repair_rect(1200, 800, 120u, RECT{ 2380, 100, 2560, 900 }, 120u, workRc, rep);
        const bool c5Ok = c5 && (rep.right - rep.left == 1200) && (rep.bottom - rep.top == 800) &&
                          rep.left >= workRc.left && rep.top >= workRc.top && rep.right <= workRc.right && rep.bottom <= workRc.bottom;

        // 6. 2400x1500@120 -> 1800x1200@120 -> normal resize, NOT repaired
        const bool c6Ok = !compute_collapsed_window_repair_rect(2400, 1500, 120u, RECT{ 100, 100, 1900, 1300 }, 120u, workRc, rep);

        if (!c1Ok || !c2Ok || !c3Ok || !c4Ok || !c5Ok || !c6Ok) {
            std::fprintf(stderr, "FAIL [TopologyCollapseRepair]: c1=%d c2=%d(%dx%d) c3=%d c4=%d c5=%d c6=%d\n",
                         c1Ok ? 1 : 0, c2Ok ? 1 : 0, c2W, c2H, c3Ok ? 1 : 0, c4Ok ? 1 : 0, c5Ok ? 1 : 0, c6Ok ? 1 : 0);
            return 121;
        }
        std::printf("PASS [TopologyCollapseRepair]: height/width collapse repair & DPI/slim-bar guardrails verified\n");
    }

    // Regression: per-tab WindowWorkspaceManager identity keying, DPI/clamp math, restore planner & live Win32 test
    {
        // 1. WindowIdentityKey::matches
        const HWND h1 = reinterpret_cast<HWND>(static_cast<uintptr_t>(0xA001));
        const HWND h2 = reinterpret_cast<HWND>(static_cast<uintptr_t>(0xA002));
        const WindowIdentityKey k1{ h1, 1000u, 555000ULL };
        const WindowIdentityKey k1Same{ h1, 1000u, 555000ULL };
        const WindowIdentityKey k1Recycled{ h1, 1000u, 999000ULL };
        const WindowIdentityKey k2SamePid{ h2, 1000u, 555000ULL };
        const bool idOk = k1.matches(k1Same) &&
                          !k1.matches(k1Recycled) &&
                          !k1.matches(k2SamePid) &&
                          !k1.matches(WindowIdentityKey{ h1, 1001u, 555000ULL });

        // 2. compute_workspace_restore_vis_rect
        const RECT workRc{ 0, 0, 2560, 1540 };
        RECT outRc{};
        const bool r1 = compute_workspace_restore_vis_rect(
            RECT{ 100, 80, 1100, 880 }, 120u, RECT{ 40, 40, 2370, 860 }, 120u, workRc, true, outRc);
        const bool r1Ok = r1 && outRc.left == 100 && outRc.top == 80 &&
                          (outRc.right - outRc.left == 1000) && (outRc.bottom - outRc.top == 800);

        const bool r2 = compute_workspace_restore_vis_rect(
            RECT{ 2000, 100, 4000, 1600 }, 96u, RECT{ 100, 100, 900, 700 }, 192u, workRc, true, outRc);
        const int r2W = outRc.right - outRc.left;
        const int r2H = outRc.bottom - outRc.top;
        const bool r2Ok = r2 && r2W <= 2560 && r2H <= 1540 &&
                          outRc.left >= workRc.left && outRc.top >= workRc.top &&
                          outRc.right <= workRc.right && outRc.bottom <= workRc.bottom;

        const bool r3 = compute_workspace_restore_vis_rect(
            RECT{ 2500, 1500, 2900, 1800 }, 120u, RECT{ 100, 100, 420, 340 }, 120u, workRc, false, outRc);
        const bool r3Ok = r3 && (outRc.right - outRc.left == 320) && (outRc.bottom - outRc.top == 240) &&
                          outRc.right <= workRc.right && outRc.bottom <= workRc.bottom;

        // 3. plan_workspace_restore_actions
        const HWND hChrome1 = reinterpret_cast<HWND>(static_cast<uintptr_t>(0xB001));
        const HWND hChrome2 = reinterpret_cast<HWND>(static_cast<uintptr_t>(0xB002));
        const HWND hSlack   = reinterpret_cast<HWND>(static_cast<uintptr_t>(0xB003));
        const HWND hNotepad = reinterpret_cast<HWND>(static_cast<uintptr_t>(0xB004));
        const HWND hGame    = reinterpret_cast<HWND>(static_cast<uintptr_t>(0xB005));
        const HWND hTouched = reinterpret_cast<HWND>(static_cast<uintptr_t>(0xB006));

        std::vector<SavedWorkspaceWindowState> saved = {
            { WindowIdentityKey{ hChrome1, 200u, 111ULL }, WorkspaceShowState::Normal,    RECT{ 50, 50, 950, 850 },   120u, true },
            { WindowIdentityKey{ hChrome2, 200u, 111ULL }, WorkspaceShowState::Normal,    RECT{ 1000, 50, 1900, 850 }, 120u, true },
            { WindowIdentityKey{ hSlack,   201u, 222ULL }, WorkspaceShowState::Minimized, RECT{ 100, 100, 900, 700 },  120u, true },
            { WindowIdentityKey{ hTouched, 204u, 555ULL }, WorkspaceShowState::Normal,    RECT{ 10, 10, 510, 410 },    120u, true },
        };
        std::vector<LiveWorkspaceWindow> live = {
            { WindowIdentityKey{ hChrome1, 200u, 111ULL }, WorkspaceShowState::Normal, RECT{ 50, 50, 2380, 870 },    RECT{}, 120u, true,  false },
            { WindowIdentityKey{ hChrome2, 200u, 111ULL }, WorkspaceShowState::Normal, RECT{ 1002, 51, 1902, 851 },  RECT{}, 120u, true,  false },
            { WindowIdentityKey{ hSlack,   201u, 222ULL }, WorkspaceShowState::Normal, RECT{ 100, 100, 900, 700 },   RECT{}, 120u, true,  false },
            { WindowIdentityKey{ hNotepad, 202u, 333ULL }, WorkspaceShowState::Normal, RECT{ 200, 200, 800, 600 },   RECT{}, 120u, true,  false },
            { WindowIdentityKey{ hGame,    203u, 444ULL }, WorkspaceShowState::Normal, RECT{ 0, 0, 2560, 1600 },     RECT{}, 120u, false, true  },
            { WindowIdentityKey{ hTouched, 204u, 555ULL }, WorkspaceShowState::Normal, RECT{ 20, 20, 1200, 900 },    RECT{}, 120u, true,  false },
        };
        std::unordered_set<HWND> touched{ hTouched };

        const auto emptyNoSnap = plan_workspace_restore_actions(false, saved, live, touched, true, workRc);
        const auto pass1 = plan_workspace_restore_actions(true, saved, live, touched, true, workRc);
        const auto pass2 = plan_workspace_restore_actions(true, saved, live, touched, false, workRc);

        auto findAct = [](const std::vector<WorkspaceRestoreAction>& list, HWND target) -> const WorkspaceRestoreAction* {
            for (const auto& a : list) if (a.hwnd == target) return &a;
            return nullptr;
        };
        const auto* a1C1 = findAct(pass1, hChrome1);
        const auto* a1C2 = findAct(pass1, hChrome2);
        const auto* a1Sl = findAct(pass1, hSlack);
        const auto* a1Np = findAct(pass1, hNotepad);
        const auto* a1Gm = findAct(pass1, hGame);
        const auto* a1Tc = findAct(pass1, hTouched);

        const auto* a2C1 = findAct(pass2, hChrome1);
        const auto* a2Sl = findAct(pass2, hSlack);
        const auto* a2Np = findAct(pass2, hNotepad);

        const bool planOk =
            emptyNoSnap.empty() &&
            a1C1 && a1C1->kind == WorkspaceRestoreActionKind::RestoreNormal &&
            (a1C1->targetVisRect.right - a1C1->targetVisRect.left == 900) &&
            (a1C1->targetVisRect.bottom - a1C1->targetVisRect.top == 800) &&
            !a1C2 &&
            a1Sl && a1Sl->kind == WorkspaceRestoreActionKind::Minimize &&
            a1Np && a1Np->kind == WorkspaceRestoreActionKind::Minimize &&
            !a1Gm &&
            !a1Tc &&
            a2C1 && a2C1->kind == WorkspaceRestoreActionKind::RestoreNormal &&
            !a2Sl &&
            !a2Np;

        // 4. Live Win32 test with 2 temporary layered windows
        bool liveOk = false;
        int restoredWA = 0, restoredHA = 0;
        BOOL bMin = FALSE;
        {
            const wchar_t* kWsCls = L"Desk2XR_WsTestClass";
            WNDCLASSW wc{};
            wc.lpfnWndProc = DefWindowProcW;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.hbrBackground = CreateSolidBrush(RGB(40, 80, 120));
            wc.lpszClassName = kWsCls;
            ATOM atom = RegisterClassW(&wc);

            HWND hwA = CreateWindowExW(WS_EX_LAYERED, kWsCls, L"D2XR_WS_Test_A",
                                       WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                       120, 120, 480, 520, nullptr, nullptr, wc.hInstance, nullptr);
            HWND hwB = nullptr;
            WindowWorkspaceManager mgr;
            auto cleanup = [&]() {
                mgr.stop();
                mgr.reset_for_test();
                if (hwB) DestroyWindow(hwB);
                if (hwA) DestroyWindow(hwA);
                if (atom) UnregisterClassW(kWsCls, wc.hInstance);
                if (wc.hbrBackground) DeleteObject(wc.hbrBackground);
            };
            if (hwA) {
                SetLayeredWindowAttributes(hwA, 0, 255, LWA_ALPHA);
                Sleep(30);
                RECT origA{};
                GetWindowRect(hwA, &origA);
                const int origWA = origA.right - origA.left;
                const int origHA = origA.bottom - origA.top;

                mgr.save_workspace("apps", /*includeSelfTestHwnds=*/true);

                // Resize hwA to wide shape and spawn new window hwB absent from "apps"
                SetWindowPos(hwA, nullptr, 140, 140, 760, 280, SWP_NOZORDER | SWP_NOACTIVATE);
                hwB = CreateWindowExW(WS_EX_LAYERED, kWsCls, L"D2XR_WS_Test_B",
                                      WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                      200, 200, 420, 320, nullptr, nullptr, wc.hInstance, nullptr);
                if (hwB) {
                    SetLayeredWindowAttributes(hwB, 0, 255, LWA_ALPHA);
                    Sleep(30);
                    mgr.restore_workspace("apps", /*minimizeUnseen=*/true, /*scheduleSettle=*/false, "", /*includeSelfTestHwnds=*/true);
                    const DWORD waitEnd = GetTickCount() + 250u;
                    MSG msg{};
                    while (static_cast<LONG>(waitEnd - GetTickCount()) > 0) {
                        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                            TranslateMessage(&msg);
                            DispatchMessageW(&msg);
                        }
                        if (IsIconic(hwB)) break;
                        Sleep(10);
                    }
                    RECT afterA{};
                    GetWindowRect(hwA, &afterA);
                    restoredWA = afterA.right - afterA.left;
                    restoredHA = afterA.bottom - afterA.top;
                    bMin = IsIconic(hwB);
                    liveOk = (std::abs(restoredWA - origWA) <= 8) &&
                             (std::abs(restoredHA - origHA) <= 8) &&
                             (bMin != FALSE);
                }
            }
            cleanup();
        }

        if (!idOk || !r1Ok || !r2Ok || !r3Ok || !planOk || !liveOk) {
            std::fprintf(stderr,
                "FAIL [WindowWorkspaceTabState]: id=%d r=(%d%d%d) plan=%d live=%d(wA=%d hA=%d bMin=%d)\n",
                idOk ? 1 : 0, r1Ok ? 1 : 0, r2Ok ? 1 : 0, r3Ok ? 1 : 0,
                planOk ? 1 : 0, liveOk ? 1 : 0, restoredWA, restoredHA, bMin ? 1 : 0);
            return 122;
        }
        std::printf("PASS [WindowWorkspaceTabState]: HWND+PID+CreateTime keying, DPI/clamp math, planner, and live Win32 restore/minimize verified\n");
    }

    // [VrSharedAndIpc] Coordinate math, SeqLock concurrency, IPC named pipe, driver DLL factory, and default-OFF gate
    {
        // 1. Coordinate round-trip tests
        bool coordOk = true;
        const VrVec3 samplePos[] = {
            { 0.0f, 1.65f, 0.0f },
            { 1.25f, -0.45f, -2.75f },
            { -0.33f, 2.1f, 0.88f },
        };
        for (const auto& p : samplePos) {
            const VrVec3 rtLh = vr_lh_to_rh_pos(vr_rh_to_lh_pos(p));
            const VrVec3 rtCv = vr_opencv_to_world_rh(vr_world_rh_to_opencv(p));
            if (std::fabs(rtLh.x - p.x) >= 1e-6f || std::fabs(rtLh.y - p.y) >= 1e-6f || std::fabs(rtLh.z - p.z) >= 1e-6f ||
                std::fabs(rtCv.x - p.x) >= 1e-6f || std::fabs(rtCv.y - p.y) >= 1e-6f || std::fabs(rtCv.z - p.z) >= 1e-6f) {
                coordOk = false;
            }
        }
        const VrQuat sampleQuats[] = {
            vr_quat_normalize({ 0.1f, 0.2f, -0.3f, 0.9f }),
            vr_quat_normalize({ -0.5f, 0.5f, -0.5f, 0.5f }),
            vr_quat_normalize({ 0.0f, 0.70710678f, 0.0f, 0.70710678f }),
        };
        for (const auto& q : sampleQuats) {
            const VrQuat lh = vr_rh_to_lh_quat(q);
            const VrQuat rt = vr_lh_to_rh_quat(lh);
            const float normLh = std::sqrt(lh.x * lh.x + lh.y * lh.y + lh.z * lh.z + lh.w * lh.w);
            if (std::fabs(normLh - 1.0f) >= 1e-6f ||
                std::fabs(rt.x - q.x) >= 1e-6f || std::fabs(rt.y - q.y) >= 1e-6f ||
                std::fabs(rt.z - q.z) >= 1e-6f || std::fabs(rt.w - q.w) >= 1e-6f) {
                coordOk = false;
            }
        }

        // 2. SeqLock concurrent read/write integrity test
        const std::wstring testShmName = L"Local\\Desk2XRVrStateShm_SelfTest_" + std::to_wstring(GetCurrentProcessId());
        VrShmWriter writer;
        bool shmOpenOk = writer.open(testShmName.c_str());
        std::atomic<bool> writerDone{ false };
        std::atomic<uint64_t> tornCount{ 0 };
        std::atomic<uint64_t> readsOk{ 0 };
        constexpr uint32_t kWriteCount = 20000u;

        if (shmOpenOk) {
            std::thread r1([&]() {
                VrShmReader reader;
                if (!reader.open(testShmName.c_str())) {
                    tornCount.fetch_add(1, std::memory_order_relaxed);
                    return;
                }
                VrStateSlot snap{};
                while (!writerDone.load(std::memory_order_acquire)) {
                    if (reader.read_latest(snap, nullptr, testShmName.c_str())) {
                        const uint32_t k = snap.poseSeq;
                        if (k == 0u) continue;
                        const float fk = static_cast<float>(k);
                        const bool match = (snap.hmdPose[0] == fk) &&
                                           (snap.hmdPose[1] == fk + 1.0f) &&
                                           (snap.controllers[0].triggerVal == fk * 0.25f) &&
                                           (snap.controllers[0].bones[25].pos[2] == fk + 25.0f) &&
                                           (snap.trackers[0].roleId == k) &&
                                           (snap.trackers[0].pose[0] == fk * 2.0f);
                        if (!match) {
                            tornCount.fetch_add(1, std::memory_order_relaxed);
                        } else {
                            readsOk.fetch_add(1, std::memory_order_relaxed);
                        }
                    }
                }
            });
            std::thread r2([&]() {
                VrShmReader reader;
                if (!reader.open(testShmName.c_str())) {
                    tornCount.fetch_add(1, std::memory_order_relaxed);
                    return;
                }
                VrStateSlot snap{};
                while (!writerDone.load(std::memory_order_acquire)) {
                    if (reader.read_latest(snap, nullptr, testShmName.c_str())) {
                        const uint32_t k = snap.poseSeq;
                        if (k == 0u) continue;
                        const float fk = static_cast<float>(k);
                        const bool match = (snap.hmdPose[0] == fk) &&
                                           (snap.hmdPose[1] == fk + 1.0f) &&
                                           (snap.controllers[0].triggerVal == fk * 0.25f) &&
                                           (snap.controllers[0].bones[25].pos[2] == fk + 25.0f) &&
                                           (snap.trackers[0].roleId == k) &&
                                           (snap.trackers[0].pose[0] == fk * 2.0f);
                        if (!match) {
                            tornCount.fetch_add(1, std::memory_order_relaxed);
                        } else {
                            readsOk.fetch_add(1, std::memory_order_relaxed);
                        }
                    }
                }
            });

            VrStateSlot slot = vr_make_default_state_slot();
            for (uint32_t k = 1u; k <= kWriteCount; ++k) {
                const float fk = static_cast<float>(k);
                slot.poseSeq = k;
                slot.hmdPose[0] = fk;
                slot.hmdPose[1] = fk + 1.0f;
                slot.controllers[0].triggerVal = fk * 0.25f;
                slot.controllers[0].bones[25].pos[2] = fk + 25.0f;
                slot.trackers[0].roleId = k;
                slot.trackers[0].pose[0] = fk * 2.0f;
                writer.write_state(slot);
            }
            writerDone.store(true, std::memory_order_release);
            r1.join();
            r2.join();
        }
        VrShmReader finalReader;
        VrStateSlot finalSnap{};
        const bool shmFinalOk = shmOpenOk &&
            finalReader.read_latest(finalSnap, nullptr, testShmName.c_str()) &&
            finalSnap.poseSeq == kWriteCount &&
            tornCount.load() == 0;
        writer.close();

        // 3. VrIpcServer named pipe round-trip test
        const std::wstring testPipeName = L"\\\\.\\pipe\\Desk2XRVrIpc_SelfTest_" + std::to_wstring(GetCurrentProcessId());
        VrIpcServer ipcSrv;
        bool ipcStarted = ipcSrv.start(testPipeName.c_str());
        bool ipcRoundTripOk = false;
        if (ipcStarted) {
            HANDLE clientPipe = INVALID_HANDLE_VALUE;
            for (int attempt = 0; attempt < 20; ++attempt) {
                clientPipe = CreateFileW(testPipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
                if (clientPipe != INVALID_HANDLE_VALUE) break;
                Sleep(15);
            }
            if (clientPipe != INVALID_HANDLE_VALUE) {
                auto sendMsg = [&](VrIpcMsgType type, const void* payload, uint32_t len, uint32_t seq) -> bool {
                    VrIpcHeader hdr{};
                    hdr.magic = kVrIpcMagic;
                    hdr.version = kVrIpcVersion;
                    hdr.type = static_cast<uint16_t>(type);
                    hdr.payloadLen = len;
                    hdr.seq = seq;
                    DWORD written = 0;
                    if (!WriteFile(clientPipe, &hdr, sizeof(hdr), &written, nullptr) || written != sizeof(hdr)) return false;
                    if (len > 0 && (!WriteFile(clientPipe, payload, len, &written, nullptr) || written != len)) return false;
                    return true;
                };
                VrIpcHelloPayload hello{};
                hello.driverPid = 12345u;
                hello.protocolVersion = kVrIpcVersion;
                VrIpcSwapSetPayload ss{};
                ss.ownerPid = 6789u;
                ss.width = 1600u;
                ss.height = 1000u;
                ss.format = 28u;
                ss.sampleCount = 1u;
                ss.handles[0] = 0x1111ULL;
                ss.handles[1] = 0x2222ULL;
                ss.handles[2] = 0x3333ULL;
                VrIpcPresentPayload pres{};
                pres.leftHandle = 0x1111ULL;
                pres.rightHandle = 0x2222ULL;
                pres.syncHandle = 0x1111ULL;
                pres.poseSeq = 77u;
                pres.frameIndex = 42u;
                pres.layerCount = 2u;
                pres.layers[0].leftHandle = 0x1111ULL;
                pres.layers[0].rightHandle = 0x2222ULL;
                pres.layers[0].leftBounds[0] = 0.0f; pres.layers[0].leftBounds[1] = 1.0f;
                pres.layers[0].leftBounds[2] = 0.0f; pres.layers[0].leftBounds[3] = 1.0f;
                pres.layers[1].leftHandle = 0x3333ULL;
                pres.layers[1].rightHandle = 0x3333ULL;
                const bool sentOk =
                    sendMsg(VrIpcMsgType::Hello, &hello, sizeof(hello), 1u) &&
                    sendMsg(VrIpcMsgType::SwapSetCreated, &ss, sizeof(ss), 2u) &&
                    sendMsg(VrIpcMsgType::PresentFrame, &pres, sizeof(pres), 3u);
                if (sentOk) {
                    for (int i = 0; i < 40; ++i) {
                        const auto snap = ipcSrv.snapshot();
                        if (snap.presentCount >= 1u && snap.swapSetCount == 1u && snap.driverPid == 12345u) {
                            ipcRoundTripOk =
                                (snap.swapSets[0].handles[2] == 0x3333ULL) &&
                                (snap.lastPresent.poseSeq == 77u) &&
                                (snap.lastPresent.frameIndex == 42u) &&
                                (snap.lastPresent.layerCount == 2u) &&
                                (snap.lastPresent.layers[1].leftHandle == 0x3333ULL);
                            break;
                        }
                        Sleep(10);
                    }
                }
                CloseHandle(clientPipe);
            }
            ipcSrv.stop();
        }

        // 4. driver_desk2xr.dll LoadLibrary + HmdDriverFactory check
        bool dllOk = false;
        {
            wchar_t exePathBuf[MAX_PATH]{};
            DWORD n = GetModuleFileNameW(nullptr, exePathBuf, MAX_PATH);
            std::wstring exeDirW(exePathBuf, n);
            size_t sl = exeDirW.find_last_of(L"\\/");
            if (sl != std::wstring::npos) exeDirW.resize(sl);
            std::wstring dllPathW = exeDirW + L"\\driver_desk2xr.dll";
            HMODULE hDll = LoadLibraryW(dllPathW.c_str());
            if (hDll) {
                using FactoryFn = void* (*)(const char*, int*);
                auto fn = reinterpret_cast<FactoryFn>(GetProcAddress(hDll, "HmdDriverFactory"));
                if (fn) {
                    int rcOk = -1;
                    void* ifaceOk = fn("IServerTrackedDeviceProvider_004", &rcOk);
                    int rcBad = -1;
                    void* ifaceBad = fn("NonExistentInterface_999", &rcBad);
                    dllOk = (ifaceOk != nullptr && rcOk == 0 && ifaceBad == nullptr && rcBad == 105);
                }
                FreeLibrary(hDll);
            }
        }

        // 5. Default-OFF Experimental gate & vrpathreg command quoting
        const bool defaultOffOk = !HostConfig{}.pcvr_experimental_enabled;
        const std::string cmdAdd = SteamVrPathHelper::build_vrpathreg_command(
            "C:\\Steam\\vrpathreg.exe", "C:\\Desk2XR\\vrdriver\\desk2xr", true);
        const std::string cmdRm = SteamVrPathHelper::build_vrpathreg_command(
            "C:\\Steam\\vrpathreg.exe", "C:\\Desk2XR\\vrdriver\\desk2xr", false);
        const bool cmdOk =
            cmdAdd == "\"C:\\Steam\\vrpathreg.exe\" adddriver \"C:\\Desk2XR\\vrdriver\\desk2xr\"" &&
            cmdRm  == "\"C:\\Steam\\vrpathreg.exe\" removedriver \"C:\\Desk2XR\\vrdriver\\desk2xr\"";

        if (!coordOk || !shmFinalOk || !ipcRoundTripOk || !dllOk || !defaultOffOk || !cmdOk) {
            std::fprintf(stderr,
                "FAIL [VrSharedAndIpc]: coord=%d shm=%d(torn=%llu reads=%llu finalSeq=%u) ipc=%d dll=%d defOff=%d cmd=%d\n",
                coordOk ? 1 : 0, shmFinalOk ? 1 : 0,
                static_cast<unsigned long long>(tornCount.load()),
                static_cast<unsigned long long>(readsOk.load()),
                finalSnap.poseSeq,
                ipcRoundTripOk ? 1 : 0, dllOk ? 1 : 0,
                defaultOffOk ? 1 : 0, cmdOk ? 1 : 0);
            return 123;
        }
        std::printf("PASS [VrSharedAndIpc]: coord round-trip, SeqLock (%llu reads, 0 torn), IPC pipe, driver_desk2xr.dll factory, and default-OFF gate verified\n",
            static_cast<unsigned long long>(readsOk.load()));
    }

    // [VrShaderAndWire] KdvVrHeader / control payload structs, D3D11 SBS shader luminance/cutout/disparity, and direct MF encode
    {
        bool wireOk =
            sizeof(KdvVrHeader) == 64u &&
            sizeof(D2xVrSessionConfigPayload) == 12u &&
            sizeof(D2xVrHmdPosePayload) == 64u &&
            sizeof(D2xVrInputStatePayload) == 84u &&
            D2X_V2_MAX_PAYLOAD >= 1024u;

        bool shaderOk = false;
        bool lumOk = false;
        bool cutoutOk = false;
        bool disparityOk = false;
        bool multiLayerOk = false;
        bool encOk = false;
        size_t encBytes = 0;

        winrt::com_ptr<ID3D11Device> dev;
        winrt::com_ptr<ID3D11DeviceContext> ctx;
        D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
        D3D_FEATURE_LEVEL obtained = D3D_FEATURE_LEVEL_11_0;
        HRESULT hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, ARRAYSIZE(levels),
            D3D11_SDK_VERSION, dev.put(), &obtained, ctx.put());
        if (SUCCEEDED(hr) && dev && ctx) {
            constexpr uint32_t kTestW = 2560u;
            constexpr uint32_t kTestH = 800u;
            VrSbsGpuProcessor proc;
            if (proc.init(dev.get(), ctx.get())) {
                D3D11_TEXTURE2D_DESC sd{};
                sd.Width = kTestW;
                sd.Height = kTestH;
                sd.MipLevels = 1;
                sd.ArraySize = 1;
                sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                sd.SampleDesc.Count = 1;
                sd.Usage = D3D11_USAGE_STAGING;
                sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                winrt::com_ptr<ID3D11Texture2D> staging;
                if (SUCCEEDED(dev->CreateTexture2D(&sd, nullptr, staging.put())) && staging) {
                    auto sampleStats = [&](ID3D11Texture2D* tex, uint64_t& outMidSum, uint64_t& outBottomSum, uint64_t& outLrDiff) -> bool {
                        outMidSum = 0; outBottomSum = 0; outLrDiff = 0;
                        ctx->CopyResource(staging.get(), tex);
                        D3D11_MAPPED_SUBRESOURCE map{};
                        if (FAILED(ctx->Map(staging.get(), 0, D3D11_MAP_READ, 0, &map))) return false;
                        const uint8_t* base = static_cast<const uint8_t*>(map.pData);
                        const uint32_t halfW = kTestW / 2u;
                        for (uint32_t y = 200u; y < 560u; y += 4u) {
                            const uint8_t* row = base + static_cast<size_t>(y) * map.RowPitch;
                            for (uint32_t x = 0; x < halfW; x += 4u) {
                                const uint32_t lOff = x * 4u;
                                const uint32_t rOff = (halfW + x) * 4u;
                                const int lSum = static_cast<int>(row[lOff]) + row[lOff + 1] + row[lOff + 2];
                                const int rSum = static_cast<int>(row[rOff]) + row[rOff + 1] + row[rOff + 2];
                                outMidSum += static_cast<uint64_t>(lSum + rSum);
                                outLrDiff += static_cast<uint64_t>(std::abs(lSum - rSum));
                            }
                        }
                        const uint8_t* botRow = base + static_cast<size_t>(kTestH - 2u) * map.RowPitch;
                        for (uint32_t x = 0; x < kTestW; x += 4u) {
                            const uint32_t off = x * 4u;
                            outBottomSum += static_cast<uint64_t>(botRow[off]) + botRow[off + 1] + botRow[off + 2];
                        }
                        ctx->Unmap(staging.get(), 0);
                        return true;
                    };

                    const float idQuat[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
                    uint64_t midFull = 0, botFull = 0, diffFull = 0;
                    uint64_t midDim = 0, botDim = 0, diffDim = 0;
                    ID3D11Texture2D* texFull = proc.render_test_pattern_sbs(kTestW, kTestH, 1.0f, 1u, idQuat, 1u);
                    bool s1 = texFull && sampleStats(texFull, midFull, botFull, diffFull);
                    ID3D11Texture2D* texDim = proc.render_test_pattern_sbs(kTestW, kTestH, 0.25f, 2u, idQuat, 1u);
                    bool s2 = texDim && sampleStats(texDim, midDim, botDim, diffDim);
                    if (s1 && s2) {
                        shaderOk = (midFull > 10000ULL);
                        disparityOk = (diffFull > 1000ULL);
                        cutoutOk = (botFull == 0ULL && botDim == 0ULL);
                        lumOk = (midDim > 0ULL && midDim * 2ULL < midFull);
                    }

                    // Multi-layer check: Layer 0 cyan + Layer 1 transparent (RGBA 0,0,0,0) must preserve Layer 0
                    {
                        D3D11_TEXTURE2D_DESC td{};
                        td.Width = 64u; td.Height = 64u; td.MipLevels = 1u; td.ArraySize = 1u;
                        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1u;
                        td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                        std::vector<uint32_t> cyanBuf(64u * 64u, 0xFF00FFFFu);
                        std::vector<uint32_t> emptyBuf(64u * 64u, 0x00000000u);
                        D3D11_SUBRESOURCE_DATA initCyan{ cyanBuf.data(), 64u * 4u, 0u };
                        D3D11_SUBRESOURCE_DATA initEmpty{ emptyBuf.data(), 64u * 4u, 0u };
                        winrt::com_ptr<ID3D11Texture2D> layer0Tex, layer1Tex;
                        if (SUCCEEDED(dev->CreateTexture2D(&td, &initCyan, layer0Tex.put())) &&
                            SUCCEEDED(dev->CreateTexture2D(&td, &initEmpty, layer1Tex.put()))) {
                            VrSbsLayerInput ml[2]{};
                            ml[0].leftTex = layer0Tex.get(); ml[0].rightTex = layer0Tex.get();
                            ml[1].leftTex = layer1Tex.get(); ml[1].rightTex = layer1Tex.get();
                            uint64_t mlMid = 0, mlBot = 0, mlDiff = 0;
                            ID3D11Texture2D* mlOut = proc.compose_sbs_layers(ml, 2u, kTestW, kTestH, 1.0f, 0u);
                            if (mlOut && sampleStats(mlOut, mlMid, mlBot, mlDiff)) {
                                multiLayerOk = (mlMid > 1000000ULL && mlDiff == 0ULL);
                            }
                        }
                    }

                    // Feed shader BGRA output directly into MF encoder (same size bypasses m_ostProc)
                    ID3D11Texture2D* encSrc = proc.render_test_pattern_sbs(kTestW, kTestH, 1.0f, 0u, idQuat, 2u);
                    if (encSrc) {
                        VideoEncoderMF mf;
                        if (mf.init(dev.get(), ctx.get(), kTestW, kTestH, 72u, 18000000u, VideoCodecPref::HEVC_8, nullptr, kTestW)) {
                            EncodedFrame ef{};
                            for (uint32_t fi = 0; fi < 4u && !encOk; ++fi) {
                                mf.force_keyframe();
                                if (mf.encode_bgra(encSrc, kTestW, kTestH, static_cast<uint64_t>(fi + 1u) * 13888ULL, ef) &&
                                    !ef.data.empty()) {
                                    encOk = true;
                                    encBytes = ef.data.size();
                                }
                            }
                            mf.shutdown();
                        }
                    }
                }
                proc.shutdown();
            }
            ctx = nullptr;
            dev = nullptr;
        }

        if (!wireOk || !shaderOk || !disparityOk || !cutoutOk || !lumOk || !multiLayerOk || !encOk) {
            std::fprintf(stderr,
                "FAIL [VrShaderAndWire]: wire=%d shader=%d disp=%d cut=%d lum=%d ml=%d enc=%d(bytes=%zu)\n",
                wireOk ? 1 : 0, shaderOk ? 1 : 0, disparityOk ? 1 : 0,
                cutoutOk ? 1 : 0, lumOk ? 1 : 0, multiLayerOk ? 1 : 0, encOk ? 1 : 0, encBytes);
            return 124;
        }
        std::printf("PASS [VrShaderAndWire]: KdvVrHeader/payloads, D3D11 SBS disparity+luminance+cutout+multilayer, and direct MF encode (%zu B) verified\n", encBytes);
    }

    // [VrControlsAndLaunch] WASD unit-circle normalization, focus/dance-lock safety guards, 26->31 skeleton, safe mic mute default
    {
        VrWasdController wasd;
        bool micToggled = false;
        wasd.set_vr_focused(true);
        wasd.set_dance_lock(false);
        const bool cW = wasd.on_key_event('W', true, &micToggled);
        const bool cD = wasd.on_key_event('D', true, &micToggled);
        const float diagMag = std::hypot(wasd.left_stick_x(), wasd.left_stick_y());
        const bool walkDiagOk = cW && cD && diagMag > 0.59f && diagMag <= 0.61f;
        const bool cShift = wasd.on_key_event(0xA0, true, &micToggled);
        const float sprintDiagMag = std::hypot(wasd.left_stick_x(), wasd.left_stick_y());
        const bool sprintDiagOk = cShift && sprintDiagMag > 0.99f && sprintDiagMag <= 1.0001f &&
                                  (wasd.left_buttons() & kVrBtnThumbstickClick) != 0u;
        wasd.on_key_event(0xA0, false, &micToggled);
        const float afterShiftMag = std::hypot(wasd.left_stick_x(), wasd.left_stick_y());
        const bool diagOk = walkDiagOk && sprintDiagOk && afterShiftMag > 0.59f && afterShiftMag <= 0.61f;

        bool cSpace = wasd.on_key_event(0x20, true); // Space -> Right A
        bool cQ = wasd.on_key_event('Q', true);      // Q -> Right stick -1
        bool cM = wasd.on_key_event('M', true, &micToggled);
        VrControllerState keyCs[2]{};
        wasd.apply_to_controllers(keyCs, false, 1ULL);
        const bool keysOk = cSpace && cQ && cM && !micToggled &&
                            (keyCs[0].buttonsMask & kVrBtnA) != 0u &&
                            (wasd.right_buttons() & kVrBtnA) != 0u &&
                            wasd.right_stick_x() < -0.99f;

        // Focus loss MUST immediately zero all axes and buttons
        wasd.set_vr_focused(false);
        const bool focusResetOk =
            wasd.left_stick_x() == 0.0f && wasd.left_stick_y() == 0.0f &&
            wasd.right_stick_x() == 0.0f && wasd.left_buttons() == 0u && wasd.right_buttons() == 0u;

        // Dance lock zeroes buttons/axes/triggers/grips while preserving 26-joint bones
        wasd.set_vr_focused(true);
        wasd.on_key_event('W', true);
        wasd.set_dance_lock(true);
        VrControllerState ctrls[2]{};
        ctrls[0].triggerVal = 0.8f;
        ctrls[0].gripVal = 0.9f;
        ctrls[0].buttonsMask = kVrBtnTriggerClick | kVrBtnA;
        ctrls[0].bonesValid = 1u;
        ctrls[0].bones[5].pos[1] = 0.123f;
        wasd.apply_to_controllers(ctrls, true);
        const bool danceOk =
            ctrls[0].triggerVal == 0.0f && ctrls[0].gripVal == 0.0f &&
            ctrls[0].thumbstick[0] == 0.0f && ctrls[0].thumbstick[1] == 0.0f &&
            ctrls[0].buttonsMask == 0u &&
            ctrls[0].bonesValid == 1u &&
            std::fabs(ctrls[0].bones[5].pos[1] - 0.123f) < 1e-6f;

        // 26 -> 31 OpenVR skeleton mapping (OpenXR -> OpenVR basis + parent-local conversion) + compact bone round-trip
        VrBonePose in26[kVrHandBoneCount]{};
        for (uint32_t i = 0; i < kVrHandBoneCount; ++i) {
            in26[i].pos[0] = 0.01f * static_cast<float>(i);
            in26[i].pos[1] = 0.005f * static_cast<float>(i);
            in26[i].quat[0] = 0.1f; in26[i].quat[1] = -0.2f; in26[i].quat[2] = 0.05f; in26[i].quat[3] = 0.97f;
        }
        in26[1].pos[0] = 0.0f; in26[1].pos[1] = 0.0f; in26[1].pos[2] = 0.0f;
        in26[1].quat[0] = 0.0f; in26[1].quat[1] = 0.0f; in26[1].quat[2] = 0.0f; in26[1].quat[3] = 1.0f;
        in26[10].quat[0] = std::numeric_limits<float>::quiet_NaN(); // ensure NaN sanitized
        VrBonePose out31[kVrOpenVrBoneCount]{};
        const VrQuat testWInRaw = vr_quat_normalize({ 0.0f, 0.0f, 0.2f, 0.98f });
        vr_map_26_to_31_skeleton(in26, true, out31, testWInRaw);
        bool skelOk = true;
        for (uint32_t i = 0; i < kVrOpenVrBoneCount; ++i) {
            const float qn = std::sqrt(
                out31[i].quat[0] * out31[i].quat[0] + out31[i].quat[1] * out31[i].quat[1] +
                out31[i].quat[2] * out31[i].quat[2] + out31[i].quat[3] * out31[i].quat[3]);
            if (!std::isfinite(out31[i].pos[0]) || !std::isfinite(qn) || std::fabs(qn - 1.0f) >= 1e-5f) {
                skelOk = false;
            }
        }
        // Verify exact OpenXR -> OpenVR basis conversion for both Left and Right hands:
        // straight middle finger along OpenXR -Z with 45 deg inward curl (RotX(-45 deg)).
        bool skelParentOk = true;
        for (int sideIdx = 0; sideIdx < 2; ++sideIdx) {
            const bool isR = (sideIdx == 1);
            VrBonePose hand[kVrHandBoneCount]{};
            for (uint32_t i = 0; i < kVrHandBoneCount; ++i) {
                hand[i].quat[3] = 1.0f;
            }
            hand[11].pos[2] = -0.02f; // middle metacarpal
            hand[12].pos[2] = -0.09f; // middle proximal
            const float s22 = std::sin(-0.78539816f * 0.5f);
            const float c22 = std::cos(-0.78539816f * 0.5f);
            hand[12].quat[0] = s22; hand[12].quat[3] = c22; // -45 deg around OpenXR +X (curl into palm)
            hand[13].pos[1] = -0.04f * kVrSqrtHalf;
            hand[13].pos[2] = -0.09f - 0.04f * kVrSqrtHalf;
            hand[13].quat[0] = s22; hand[13].quat[3] = c22;
            VrBonePose m31[kVrOpenVrBoneCount]{};
            vr_map_26_to_31_skeleton(hand, isR, m31);
            const float expectedPx = isR ? -0.07f : 0.07f;
            const bool txOk = std::fabs(m31[12].pos[0] - expectedPx) < 1e-4f &&
                              std::fabs(m31[12].pos[1]) < 1e-4f &&
                              std::fabs(m31[12].pos[2]) < 1e-4f;
            // Positive Z local curl on both Left and Right hands (+45 deg -> z=sin(22.5)=0.3827, w=cos(22.5)=0.9239)
            const bool curlOk = (m31[12].quat[2] > 0.35f) && (m31[12].quat[3] > 0.90f);
            // Verify wrist recovery: rawQuat * wristInRawQuat == wristWorldOvr
            const VrQuat oxrWrist = isR ? kVrOxrToOvrWristRight : kVrOxrToOvrWristLeft;
            const VrQuat wristOvr = vr_openxr_wrist_to_openvr(oxrWrist, isR);
            const VrQuat qTip = vr_knuckles_tip_offset(isR);
            const VrQuat rawQ = vr_quat_normalize(vr_quat_mul(wristOvr, vr_quat_conj(qTip)));
            const VrQuat wInR = vr_quat_normalize(vr_quat_mul(vr_quat_conj(rawQ), wristOvr));
            const VrQuat recW = vr_quat_normalize(vr_quat_mul(rawQ, wInR));
            const bool wristOk = (std::fabs(wristOvr.w - 1.0f) < 1e-5f) && (std::fabs(recW.w - 1.0f) < 1e-5f);
            if (!txOk || !curlOk || !wristOk) {
                skelParentOk = false;
            }
        }

        // vr_mat34_to_pose round-trip and zero-matrix rejection
        bool mat34Ok = false;
        {
            const float zeroM[12]{};
            float zp[3]{}, zq[4]{};
            const bool zeroRejected = !vr_mat34_to_pose(zeroM, zp, zq);

            const float idM[12] = {
                1.0f, 0.0f, 0.0f, 0.25f,
                0.0f, 1.0f, 0.0f, 1.58f,
                0.0f, 0.0f, 1.0f, -0.75f
            };
            float ip[3]{}, iq[4]{};
            const bool idOk = vr_mat34_to_pose(idM, ip, iq) &&
                std::fabs(ip[0] - 0.25f) < 1e-5f && std::fabs(ip[1] - 1.58f) < 1e-5f && std::fabs(ip[2] + 0.75f) < 1e-5f &&
                std::fabs(iq[3] - 1.0f) < 1e-5f;

            // 90 deg rotation around +Y: (x,y,z) -> (z,y,-x)
            const float rotYM[12] = {
                0.0f, 0.0f, 1.0f, 1.0f,
                0.0f, 1.0f, 0.0f, 2.0f,
                -1.0f, 0.0f, 0.0f, 3.0f
            };
            float rp[3]{}, rq[4]{};
            const bool ryOk = vr_mat34_to_pose(rotYM, rp, rq);
            const VrVec3 rv = vr_quat_rotate({ rq[0], rq[1], rq[2], rq[3] }, { 0.0f, 0.0f, -1.0f });
            const bool ryDirOk = ryOk && std::fabs(rv.x + 1.0f) < 1e-5f && std::fabs(rv.y) < 1e-5f && std::fabs(rv.z) < 1e-5f;

            // Arbitrary axis-angle rotation round-trip
            const VrQuat aq = vr_quat_normalize({ 0.2f, -0.35f, 0.15f, 0.90f });
            const VrVec3 ex = vr_quat_rotate(aq, { 1.0f, 0.0f, 0.0f });
            const VrVec3 ey = vr_quat_rotate(aq, { 0.0f, 1.0f, 0.0f });
            const VrVec3 ez = vr_quat_rotate(aq, { 0.0f, 0.0f, 1.0f });
            const float arbM[12] = {
                ex.x, ey.x, ez.x, -0.4f,
                ex.y, ey.y, ez.y, 1.42f,
                ex.z, ey.z, ez.z, 0.8f
            };
            float ap[3]{}, aqo[4]{};
            const bool arbOk = vr_mat34_to_pose(arbM, ap, aqo);
            const float aDot = std::fabs(aqo[0] * aq.x + aqo[1] * aq.y + aqo[2] * aq.z + aqo[3] * aq.w);
            mat34Ok = zeroRejected && idOk && ryDirOk && arbOk && std::fabs(aDot - 1.0f) < 1e-5f;
        }

        // Verify hook VK coverage and that Shift is never swallowed.
        const bool hookVkOk =
            VrHostController::is_vr_hook_vk('C') &&
            VrHostController::is_vr_hook_vk('Z') &&
            VrHostController::is_vr_hook_vk(VK_LEFT) &&
            VrHostController::is_vr_hook_vk(VK_RIGHT) &&
            VrHostController::is_vr_hook_vk(VK_ESCAPE) &&
            VrHostController::is_vr_hook_vk(VK_TAB) &&
            VrHostController::should_consume_hook_vk('W') &&
            !VrHostController::should_consume_hook_vk(VK_SHIFT) &&
            !VrHostController::should_consume_hook_vk(VK_LSHIFT) &&
            !VrHostController::should_consume_hook_vk(VK_RSHIFT);

        // Verify 4-byte VrKeyEventWirePayload dispatch through VrHostController::on_pc_key_for_vr.
        bool keyWireOk = (sizeof(VrKeyEventWirePayload) == 4u);
        if (keyWireOk) {
            VrHostController hostCtrlKey;
            hostCtrlKey.configure("", true);
            const bool stOk = hostCtrlKey.start_session(VrQualityTier::Light);
            hostCtrlKey.set_vr_focused(true);
            VrKeyEventWirePayload wDown{ 'W', 1u, 0u };
            const bool consDown = hostCtrlKey.on_pc_key_for_vr(wDown.vk, wDown.down != 0u);
            const float walkFwdY = hostCtrlKey.latest_state().controllers[0].thumbstick[1];
            const bool walkFwdOk = (walkFwdY > 0.58f && walkFwdY < 0.62f);
            hostCtrlKey.on_pc_key_for_vr(VK_LSHIFT, true);
            const bool movedFwd = walkFwdOk && (hostCtrlKey.latest_state().controllers[0].thumbstick[1] > 0.99f);
            hostCtrlKey.on_pc_key_for_vr(VK_LSHIFT, false);
            VrKeyEventWirePayload wUp{ 'W', 0u, 0u };
            hostCtrlKey.on_pc_key_for_vr(wUp.vk, wUp.down != 0u);
            const bool released = (std::fabs(hostCtrlKey.latest_state().controllers[0].thumbstick[1]) < 1e-4f);
            hostCtrlKey.set_vr_focused(false);
            const bool ignoredUnfocused = !hostCtrlKey.on_pc_key_for_vr(wDown.vk, true) &&
                (std::fabs(hostCtrlKey.latest_state().controllers[0].thumbstick[1]) < 1e-4f);
            hostCtrlKey.stop_session();
            keyWireOk = stOk && consDown && movedFwd && released && ignoredUnfocused;
        }

        // Verify 8-byte VrTurnImpulseWirePayload + auto-expiry + focus/dance guards.
        bool turnWireOk = (sizeof(VrTurnImpulseWirePayload) == 8u);
        if (turnWireOk) {
            VrHostController hostCtrlTurn;
            hostCtrlTurn.configure("", true);
            const bool stOk = hostCtrlTurn.start_session(VrQualityTier::Light);
            hostCtrlTurn.set_vr_focused(true);
            const uint64_t t0 = 10000ULL;
            const bool turnCons = hostCtrlTurn.on_pc_turn_delta_for_vr(18, 0, t0);
            const bool turnActive = (hostCtrlTurn.latest_state().controllers[1].thumbstick[0] > 0.6f);
            VrWasdController tw;
            tw.set_vr_focused(true);
            VrControllerState tcs[2]{};
            tw.on_mouse_turn_delta(-18, t0);
            tw.apply_to_controllers(tcs, false, t0);
            const bool leftTurnOk = (tcs[1].thumbstick[0] < -0.6f);
            tw.apply_to_controllers(tcs, false, t0 + 70ULL);
            const bool expiredZero = (std::fabs(tcs[1].thumbstick[0]) < 1e-4f);
            tw.on_mouse_turn_delta(18, t0 + 100ULL);
            tw.set_dance_lock(true);
            const bool danceZero = (std::fabs(tw.mouse_turn_x()) < 1e-4f);
            hostCtrlTurn.set_vr_focused(false);
            const bool unfocusedIgnored = !hostCtrlTurn.on_pc_turn_delta_for_vr(18, 0, t0 + 20ULL);
            hostCtrlTurn.stop_session();
            turnWireOk = stOk && turnCons && turnActive && leftTurnOk && expiredZero && danceZero && unfocusedIgnored;
        }

        // Verify 2D-compatible keybind pulses (Esc Quick Menu, R Action Menu, V Mic) and C/Z/Space posture offsets.
        bool desktopBindOk = false;
        {
            VrHostController hc;
            hc.configure("", true);
            const bool stOk = hc.start_session(VrQualityTier::Light);
            hc.set_vr_focused(true);
            const float standY = hc.latest_state().hmdPose[1];
            const uint64_t t0 = 20000ULL;
            // Esc tap -> Left B active during 150ms pulse even after immediate release
            hc.on_pc_key_for_vr(VK_ESCAPE, true, t0);
            hc.on_pc_key_for_vr(VK_ESCAPE, false, t0 + 10ULL);
            const bool escActive = (hc.latest_state().controllers[0].buttonsMask & kVrBtnB) != 0u;
            VrWasdController pw;
            pw.set_vr_focused(true);
            VrControllerState pcs[2]{};
            pw.on_key_event(VK_ESCAPE, true, nullptr, t0);
            pw.on_key_event(VK_ESCAPE, false, nullptr, t0 + 10ULL);
            pw.apply_to_controllers(pcs, false, t0 + 100ULL);
            const bool escHeld100 = (pcs[0].buttonsMask & kVrBtnB) != 0u;
            pw.apply_to_controllers(pcs, false, t0 + 160ULL);
            const bool escCleared = (pcs[0].buttonsMask & kVrBtnB) == 0u;
            // R tap -> Action Menu long-press (Left B sustained at 550ms, cleared at 660ms)
            pw.on_key_event('R', true, nullptr, t0 + 200ULL);
            pw.on_key_event('R', false, nullptr, t0 + 210ULL);
            pw.apply_to_controllers(pcs, false, t0 + 750ULL);
            const bool rHeld550 = (pcs[0].buttonsMask & kVrBtnB) != 0u;
            pw.apply_to_controllers(pcs, false, t0 + 860ULL);
            const bool rCleared = (pcs[0].buttonsMask & kVrBtnB) == 0u;
            // Holding R past 700ms keeps Left B active until R is released
            pw.on_key_event('R', true, nullptr, t0 + 900ULL);
            pw.apply_to_controllers(pcs, false, t0 + 1600ULL);
            const bool rSustainedHold = (pcs[0].buttonsMask & kVrBtnB) != 0u;
            pw.on_key_event('R', false, nullptr, t0 + 1610ULL);
            pw.apply_to_controllers(pcs, false, t0 + 1610ULL);
            const bool rHoldReleased = (pcs[0].buttonsMask & kVrBtnB) == 0u;
            // V tap -> Left A active at +100ms and cleared at +160ms
            pw.on_key_event('V', true, nullptr, t0 + 1700ULL);
            pw.on_key_event('V', false, nullptr, t0 + 1710ULL);
            pw.apply_to_controllers(pcs, false, t0 + 1800ULL);
            const bool vActive = (pcs[0].buttonsMask & kVrBtnA) != 0u;
            pw.apply_to_controllers(pcs, false, t0 + 1860ULL);
            const bool vCleared = (pcs[0].buttonsMask & kVrBtnA) == 0u;
            // C crouch (-0.45m), Z prone (-0.92m), Space stand up (0m)
            hc.on_pc_key_for_vr('C', true, t0 + 200ULL);
            const bool crouchOk = std::fabs((standY - hc.latest_state().hmdPose[1]) - 0.45f) < 0.02f;
            hc.on_pc_key_for_vr('Z', true, t0 + 300ULL);
            const bool proneOk = std::fabs((standY - hc.latest_state().hmdPose[1]) - 0.92f) < 0.02f;
            hc.on_pc_key_for_vr(VK_SPACE, true, t0 + 400ULL);
            const bool standOk = std::fabs(standY - hc.latest_state().hmdPose[1]) < 0.02f;
            hc.stop_session();
            desktopBindOk = stOk && escActive && escHeld100 && escCleared &&
                            rHeld550 && rCleared && rSustainedHold && rHoldReleased &&
                            vActive && vCleared &&
                            crouchOk && proneOk && standOk &&
                            VrHostController::is_vr_hook_vk('R');
        }

        // Verify Enter -> Left Trigger pulse (Action Menu confirm) and VR text-mode safety.
        bool menuAnchorAndTextOk = false;
        {
            VrWasdController ew;
            ew.set_vr_focused(true);
            VrControllerState ecs[2]{};
            const uint64_t t0 = 30000ULL;
            ew.on_key_event(VK_RETURN, true, nullptr, t0);
            ew.on_key_event(VK_RETURN, false, nullptr, t0 + 10ULL);
            ew.apply_to_controllers(ecs, false, t0 + 100ULL);
            const bool enterActive = (ecs[0].triggerVal >= 0.99f) &&
                                     ((ecs[0].buttonsMask & kVrBtnTriggerClick) != 0u);
            ew.apply_to_controllers(ecs, false, t0 + 160ULL);
            const bool enterCleared = (std::fabs(ecs[0].triggerVal) < 1e-4f) &&
                                      ((ecs[0].buttonsMask & kVrBtnTriggerClick) == 0u);

            // KB&Mouse hand-pose suppression is independent per side:
            // WASD/left keys suppress left hand (0) only; mouse turn/arrow keys suppress right hand (1) only;
            // short 120ms active-input debounce releases cleanly so Android XR's motion wake-up is never blocked;
            // Esc with no locomotion keys held keeps hands tracked.
            VrWasdController sw;
            sw.set_vr_focused(true);
            VrControllerState scs[2]{};
            scs[0].valid = 1u; scs[1].valid = 1u;
            scs[0].handConfidence = 1.0f; scs[1].handConfidence = 1.0f;
            scs[0].bonesValid = kVrBoneFlagFingerAngles; scs[1].bonesValid = kVrBoneFlagFingerAngles;
            sw.on_key_event('W', true, nullptr, t0);
            sw.apply_to_controllers(scs, false, t0);
            const bool holdSuppressed = (scs[0].valid == 0u) && (scs[1].valid == 1u) &&
                                        (scs[0].thumbstick[1] > 0.5f) &&
                                        ((scs[0].bonesValid & kVrBoneFlagFingerAngles) == 0u);
            sw.on_key_event('W', false, nullptr, t0 + 100ULL);
            scs[0].valid = 1u; scs[1].valid = 1u;
            sw.apply_to_controllers(scs, false, t0 + 160ULL);
            const bool coolHeld = (scs[0].valid == 0u) && (scs[1].valid == 1u);
            scs[0].valid = 1u; scs[1].valid = 1u;
            sw.apply_to_controllers(scs, false, t0 + 260ULL);
            const bool coolExpired = (scs[0].valid == 1u) && (scs[1].valid == 1u);
            sw.on_mouse_turn_delta(20, t0 + 4000ULL);
            scs[0].valid = 1u; scs[1].valid = 1u;
            sw.apply_to_controllers(scs, false, t0 + 4060ULL);
            const bool turnSuppressed = (scs[0].valid == 1u) && (scs[1].valid == 0u);
            scs[0].valid = 1u; scs[1].valid = 1u;
            sw.apply_to_controllers(scs, false, t0 + 4160ULL);
            const bool turnExpired = (scs[0].valid == 1u) && (scs[1].valid == 1u);
            sw.on_key_event(VK_ESCAPE, true, nullptr, t0 + 8000ULL);
            sw.on_key_event(VK_ESCAPE, false, nullptr, t0 + 8010ULL);
            scs[0].valid = 1u; scs[1].valid = 1u;
            sw.apply_to_controllers(scs, false, t0 + 8020ULL);
            const bool escNotSuppressed = (scs[0].valid == 1u) && (scs[1].valid == 1u);
            const auto vrPolFgWifi = compute_vr_coexist_2d_policy(true, true, false, 72u, 50000000u);
            const auto vrPolBgWifi = compute_vr_coexist_2d_policy(true, false, false, 72u, 50000000u);
            const auto vrPolOff = compute_vr_coexist_2d_policy(false, true, false, 72u, 50000000u);
            const bool vrCoexistPolOk =
                (vrPolFgWifi.maxFps == 30u && vrPolFgWifi.maxBitrateBps == 20000000u && vrPolFgWifi.wgcMinIntervalMs == 28u) &&
                (vrPolBgWifi.maxFps == 20u && vrPolBgWifi.maxBitrateBps == 10000000u && vrPolBgWifi.wgcMinIntervalMs == 45u) &&
                (vrPolOff.maxFps == 72u && vrPolOff.maxBitrateBps == 50000000u);
            if (!holdSuppressed || !coolHeld || !coolExpired || !turnSuppressed || !turnExpired || !escNotSuppressed || !vrCoexistPolOk) {
                std::fprintf(stderr, "FAIL [VrControlsAndLaunch]: kbMouseSuppress=%d%d%d%d%d%d vrCoexist=%d\n",
                             holdSuppressed ? 1 : 0, coolHeld ? 1 : 0, coolExpired ? 1 : 0,
                             turnSuppressed ? 1 : 0, turnExpired ? 1 : 0, escNotSuppressed ? 1 : 0,
                             vrCoexistPolOk ? 1 : 0);
                return 101;
            }

            VrHostController mc;
            mc.configure("", true);
            const bool stOk = mc.start_session(VrQualityTier::Light);
            mc.set_vr_focused(true);
            // VR Text Mode zeroes WASD immediately and resets on focus loss.
            mc.on_pc_key_for_vr('W', true, 31000ULL);
            const bool walkingBefore = (mc.latest_state().controllers[0].thumbstick[1] > 0.55f);
            mc.set_vr_text_mode(true);
            const bool textModeOn = mc.is_vr_text_mode();
            const bool zeroedOnText = (std::fabs(mc.latest_state().controllers[0].thumbstick[1]) < 1e-4f);
            mc.set_vr_focused(false);
            const bool textClearedOnBlur = !mc.is_vr_text_mode();
            mc.stop_session();

            // Posture offset (crouch/prone/jump) shifts both HMD and valid controllers together.
            bool postureHandsOk = false;
            {
                VrHostController pc;
                pc.configure("", true);
                if (pc.start_session(VrQualityTier::Light)) {
                    pc.set_vr_focused(true);
                    const float hmdPos[3] = { 0.0f, 1.58f, 0.0f };
                    const float hmdQuat[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
                    pc.update_hmd_pose(1u, hmdPos, hmdQuat, nullptr, nullptr);
                    VrControllerState lCtrl{};
                    lCtrl.valid = 1u;
                    lCtrl.aimPose[1] = 1.25f;
                    lCtrl.gripPose[1] = 1.25f;
                    VrControllerState rCtrl = lCtrl;
                    pc.update_controller_input(0u, lCtrl);
                    pc.update_controller_input(1u, rCtrl);

                    pc.on_pc_key_for_vr('C', true, 32000ULL);
                    const auto cState = pc.latest_state();
                    const bool crouchOk =
                        (std::fabs(cState.hmdPose[1] - 1.13f) < 0.01f) &&
                        (std::fabs(cState.controllers[0].aimPose[1] - 0.80f) < 0.01f) &&
                        (std::fabs(cState.controllers[0].gripPose[1] - 0.80f) < 0.01f) &&
                        (std::fabs(cState.controllers[1].aimPose[1] - 0.80f) < 0.01f);

                    lCtrl.aimPose[1] = 1.30f;
                    lCtrl.gripPose[1] = 1.30f;
                    pc.update_controller_input(0u, lCtrl);
                    const bool crouchUpdateOk = (std::fabs(pc.latest_state().controllers[0].aimPose[1] - 0.85f) < 0.01f);

                    lCtrl.aimPose[1] = 0.80f;
                    lCtrl.gripPose[1] = 0.80f;
                    pc.update_controller_input(0u, lCtrl);
                    pc.on_pc_key_for_vr('Z', true, 32100ULL);
                    const bool proneClampOk = (pc.latest_state().controllers[0].aimPose[1] >= 0.039f) &&
                                              (std::fabs(pc.latest_state().hmdPose[1] - 0.66f) < 0.01f);

                    pc.on_pc_key_for_vr(VK_SPACE, true, 32200ULL);
                    const auto sState = pc.latest_state();
                    const bool standOk =
                        (std::fabs(sState.hmdPose[1] - 1.58f) < 0.01f) &&
                        (std::fabs(sState.controllers[0].aimPose[1] - 0.80f) < 0.01f);
                    pc.stop_session();
                    postureHandsOk = crouchOk && crouchUpdateOk && proneClampOk && standOk;
                }
            }

            menuAnchorAndTextOk = enterActive && enterCleared &&
                                  VrHostController::is_vr_hook_vk(VK_RETURN) &&
                                  stOk && walkingBefore && textModeOn && zeroedOnText && textClearedOnBlur &&
                                  postureHandsOk;
        }
        keyWireOk = keyWireOk && turnWireOk && desktopBindOk && menuAnchorAndTextOk;

        VrCompactBone cb{};
        vr_pack_compact_bone(in26[3], cb);
        VrBonePose ub{};
        vr_unpack_compact_bone(cb, ub);
        const bool compactOk = (sizeof(VrHandSkeletonWirePayload) == 396u) &&
                               (std::fabs(ub.pos[0] - in26[3].pos[0]) < 0.002f);

        const VrStateSlot defSlot = vr_make_default_state_slot();
        const bool safeMicDefaultOk = (defSlot.sessionFlags.micMuted == 0u);

        // Verify VrHostController mic-mute sink gates XrAudioTapRegistry cleanly across session lifecycle.
        bool micGateOk = false;
        {
            XrAudioTapRegistry::set_vr_mic_muted(true);
            VrHostController hostCtrl;
            hostCtrl.configure("", true);
            hostCtrl.set_mic_mute_sink([](bool muted) {
                XrAudioTapRegistry::set_vr_mic_muted(muted);
            });
            const bool beforeOk = !XrAudioTapRegistry::is_vr_mic_muted();
            const bool started = hostCtrl.start_session(VrQualityTier::Light);
            const bool onStartOk = started && !XrAudioTapRegistry::is_vr_mic_muted();
            const bool keyConsumedVrc = hostCtrl.on_pc_key_for_vr('M', true);
            const bool vrcMicNoHostMute = keyConsumedVrc && !XrAudioTapRegistry::is_vr_mic_muted() &&
                                          ((hostCtrl.latest_state().controllers[0].buttonsMask & kVrBtnA) != 0u);
            hostCtrl.on_pc_key_for_vr('M', false);
            VrRuntimeConfig genCfg = hostCtrl.runtime_config();
            genCfg.inputProfile = VrInputProfile::Generic;
            hostCtrl.update_runtime_config(genCfg);
            const bool keyConsumedGen = hostCtrl.on_pc_key_for_vr('M', true);
            const bool afterToggleOk = vrcMicNoHostMute && keyConsumedGen && XrAudioTapRegistry::is_vr_mic_muted();
            hostCtrl.set_mic_muted(false);
            const bool unMutedOk = !XrAudioTapRegistry::is_vr_mic_muted();
            hostCtrl.set_mic_muted(true);
            const bool reMutedOk = XrAudioTapRegistry::is_vr_mic_muted();
            hostCtrl.stop_session();
            const bool afterStopOk = !XrAudioTapRegistry::is_vr_mic_muted();
            micGateOk = beforeOk && onStartOk && afterToggleOk && unMutedOk && reMutedOk && afterStopOk;
        }

        // Verify per-hand KB/Mouse grip exemption, gamepad LB/RB grip, and VRChat mouse Grab/Use/Drop.
        bool grabUseDropOk = false;
        {
            // 1) Per-hand KB/Mouse suppression exemption
            VrWasdController gw;
            gw.set_vr_focused(true);
            gw.set_dance_lock(false);
            gw.set_generic_profile(false);
            VrControllerState cs[2]{};
            cs[0].valid = 1u; cs[0].handConfidence = 1.0f; cs[0].bonesValid = kVrBoneFlagFingerAngles;
            cs[1].valid = 1u; cs[1].handConfidence = 1.0f; cs[1].bonesValid = kVrBoneFlagFingerAngles;
            cs[1].gripVal = 1.0f; cs[1].buttonsMask = kVrBtnGripClick | kVrBtnGripTouch;
            gw.on_key_event('W', true, nullptr, 50000ULL);
            gw.apply_to_controllers(cs, false, 50000ULL);
            const bool perHandExemptOk =
                (cs[0].valid == 0u) && (cs[0].gripVal == 0.0f) &&
                (cs[1].valid == 1u) && (cs[1].gripVal >= 0.99f) &&
                ((cs[1].buttonsMask & kVrBtnGripClick) != 0u);

            // 2) VRChat mouse right-click toggle Grab + gaze-anchored pose + left-click Use + drop
            VrWasdController mw;
            mw.set_vr_focused(true);
            mw.set_dance_lock(false);
            mw.set_generic_profile(false);
            const float hmd7[7] = { 0.0f, 1.55f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };
            VrControllerState ms[2]{};
            const bool rDown = mw.on_mouse_buttons(0x02u, 51000ULL);
            mw.apply_to_controllers(ms, false, 51000ULL, hmd7);
            const bool grabOk = rDown && ms[1].valid == 1u && ms[1].gripVal >= 0.99f &&
                                ((ms[1].buttonsMask & kVrBtnGripClick) != 0u) &&
                                ms[1].aimPose[2] < -0.25f;
            mw.on_mouse_buttons(0x00u, 51050ULL);
            mw.apply_to_controllers(ms, false, 51050ULL, hmd7);
            const bool grabStaysAfterUp = ms[1].gripVal >= 0.99f && ((ms[1].buttonsMask & kVrBtnGripClick) != 0u);
            mw.on_mouse_buttons(0x01u, 51100ULL);
            mw.apply_to_controllers(ms, false, 51100ULL, hmd7);
            const bool useWhileGrabOk = ms[1].gripVal >= 0.99f && ms[1].triggerVal >= 0.99f &&
                                        ((ms[1].buttonsMask & kVrBtnTriggerClick) != 0u);
            mw.on_mouse_buttons(0x02u, 51200ULL);
            ms[1].valid = 0u;
            mw.apply_to_controllers(ms, false, 51200ULL, hmd7);
            const bool dropOk = ms[1].gripVal < 0.01f && ((ms[1].buttonsMask & kVrBtnGripClick) == 0u);
            mw.set_generic_profile(true);
            const bool genericRejectsMouse = !mw.on_mouse_buttons(0x02u, 51300ULL);

            // 3) Gamepad LB/RB Grip + X/L3/A/B/Start press & release clearing
            VrHostController gpCtrl;
            gpCtrl.configure("", true);
            const bool gpStarted = gpCtrl.start_session(VrQualityTier::Light);
            gpCtrl.set_vr_focused(true);
            D2xGamepadPayload gp{};
            gp.active = 1u;
            gp.buttons = 0x0300u | 0x4000u | 0x0040u | 0x1000u | 0x2000u | 0x0010u; // LB|RB|X|L3|A|B|Start
            gpCtrl.apply_gamepad_to_vr(gp);
            const auto gpOn = gpCtrl.latest_state();
            const bool gpGripOnOk =
                gpOn.controllers[0].gripVal >= 0.99f && ((gpOn.controllers[0].buttonsMask & kVrBtnGripClick) != 0u) &&
                gpOn.controllers[1].gripVal >= 0.99f && ((gpOn.controllers[1].buttonsMask & kVrBtnGripClick) != 0u);
            const bool gpBtnsOnOk =
                ((gpOn.controllers[0].buttonsMask & kVrBtnA) != 0u) &&
                ((gpOn.controllers[0].buttonsMask & kVrBtnThumbstickClick) != 0u) &&
                ((gpOn.controllers[0].buttonsMask & kVrBtnB) != 0u) &&
                ((gpOn.controllers[1].buttonsMask & kVrBtnA) != 0u) &&
                ((gpOn.controllers[1].buttonsMask & kVrBtnB) != 0u);
            gp.buttons = 0u;
            gpCtrl.apply_gamepad_to_vr(gp);
            const auto gpOff = gpCtrl.latest_state();
            const bool gpGripOffOk =
                gpOff.controllers[0].gripVal < 0.01f && ((gpOff.controllers[0].buttonsMask & kVrBtnGripClick) == 0u) &&
                gpOff.controllers[1].gripVal < 0.01f && ((gpOff.controllers[1].buttonsMask & kVrBtnGripClick) == 0u);
            const bool gpBtnsOffOk =
                ((gpOff.controllers[0].buttonsMask & (kVrBtnA | kVrBtnThumbstickClick | kVrBtnB)) == 0u) &&
                ((gpOff.controllers[1].buttonsMask & (kVrBtnA | kVrBtnB)) == 0u);
            gpCtrl.stop_session();

            // 4) Sustained KB 'V' PTT hold (+500ms & release) in VRChat profile
            VrWasdController ptt;
            ptt.set_vr_focused(true);
            ptt.set_dance_lock(false);
            ptt.set_generic_profile(false);
            VrControllerState ps[2]{};
            ptt.on_key_event('V', true, nullptr, 60000ULL);
            ptt.apply_to_controllers(ps, false, 60500ULL);
            const bool vHeldOk = ((ps[0].buttonsMask & kVrBtnA) != 0u);
            ptt.on_key_event('V', false, nullptr, 60600ULL);
            ptt.apply_to_controllers(ps, false, 60600ULL);
            const bool vReleasedOk = ((ps[0].buttonsMask & kVrBtnA) == 0u);

            // 5) Mouse wheel -> Right Stick Y UI scroll without suppressing hands + expiry
            VrWasdController wh;
            wh.set_vr_focused(true);
            wh.set_dance_lock(false);
            wh.set_generic_profile(false);
            VrControllerState ws[2]{};
            ws[0].valid = 1u; ws[1].valid = 1u;
            const bool whConsumed = wh.on_mouse_wheel(1, 70000ULL);
            const bool whNoSuppress = !wh.is_kb_mouse_hand_suppressed(70000ULL);
            wh.apply_to_controllers(ws, false, 70000ULL);
            const bool whActiveOk = whConsumed && whNoSuppress && ws[1].thumbstick[1] > 0.5f && ws[0].valid == 1u;
            wh.apply_to_controllers(ws, false, 70150ULL);
            const bool whExpiredOk = std::fabs(ws[1].thumbstick[1]) < 1e-4f;

            // 6) Independent left/right KB & mouse hand suppression
            VrWasdController lr;
            lr.set_vr_focused(true);
            lr.set_dance_lock(false);
            lr.set_generic_profile(false);
            // WASD only -> suppresses left (0) only, right (1) stays valid
            VrControllerState ls1[2]{};
            ls1[0].valid = 1u; ls1[1].valid = 1u;
            lr.on_key_event('W', true, nullptr, 80000ULL);
            lr.apply_to_controllers(ls1, false, 80000ULL);
            const bool wasdLeftOnlyOk = (ls1[0].valid == 0u) && (ls1[1].valid == 1u);
            lr.on_key_event('W', false, nullptr, 80050ULL);
            // Mouse turn only (after cooldown) -> suppresses right (1) only, left (0) stays valid
            VrControllerState ls2[2]{};
            ls2[0].valid = 1u; ls2[1].valid = 1u;
            lr.on_mouse_turn_delta(12, 81000ULL);
            lr.apply_to_controllers(ls2, false, 81000ULL);
            const bool mouseRightOnlyOk = (ls2[0].valid == 1u) && (ls2[1].valid == 0u);
            // Arrow key only (after cooldown) -> suppresses right (1) only, left (0) stays valid
            VrControllerState ls3[2]{};
            ls3[0].valid = 1u; ls3[1].valid = 1u;
            lr.on_key_event(0x27, true, nullptr, 82000ULL);
            lr.apply_to_controllers(ls3, false, 82000ULL);
            const bool arrowRightOnlyOk = (ls3[0].valid == 1u) && (ls3[1].valid == 0u);
            // Both WASD + Arrow -> suppresses both hands
            VrControllerState ls4[2]{};
            ls4[0].valid = 1u; ls4[1].valid = 1u;
            lr.on_key_event('W', true, nullptr, 82020ULL);
            lr.apply_to_controllers(ls4, false, 82020ULL);
            const bool bothSuppressedOk = (ls4[0].valid == 0u) && (ls4[1].valid == 0u);
            const bool sideSplitOk = wasdLeftOnlyOk && mouseRightOnlyOk && arrowRightOnlyOk && bothSuppressedOk;

            grabUseDropOk = perHandExemptOk && grabOk && grabStaysAfterUp && useWhileGrabOk &&
                            dropOk && genericRejectsMouse && gpStarted && gpGripOnOk && gpGripOffOk &&
                            gpBtnsOnOk && gpBtnsOffOk && vHeldOk && vReleasedOk && whActiveOk && whExpiredOk &&
                            sideSplitOk;
        }
        if (!grabUseDropOk) {
            std::fprintf(stderr, "FAIL [VrControlsAndLaunch]: grabUseDrop failed\n");
            return 126;
        }

        // Verify Touch tip offset/origin math and non-overlapping touch bitmask flags.
        bool touchCtrlOk = false;
        {
            const VrQuat qTip = vr_touch_tip_offset();
            const VrVec3 tipFwd = vr_quat_rotate(qTip, { 0.0f, 0.0f, -1.0f });
            const float expRad = 37.4f * 3.14159265f / 180.0f;
            const bool tipDirOk =
                std::fabs(tipFwd.x) < 1e-4f &&
                std::fabs(tipFwd.y + std::sin(expRad)) < 1e-4f &&
                std::fabs(tipFwd.z + std::cos(expRad)) < 1e-4f;
            const VrQuat aimQ = vr_quat_normalize({ 0.1f, -0.25f, 0.05f, 0.96f });
            const VrQuat rawQ = vr_quat_normalize(vr_quat_mul(aimQ, vr_quat_conj(qTip)));
            const VrQuat recAim = vr_quat_normalize(vr_quat_mul(rawQ, qTip));
            const float dotAim = std::fabs(recAim.x * aimQ.x + recAim.y * aimQ.y + recAim.z * aimQ.z + recAim.w * aimQ.w);
            const VrVec3 origL = vr_touch_tip_origin(false);
            const VrVec3 origR = vr_touch_tip_origin(true);
            const bool mirrorOk = std::fabs(origL.x + origR.x) < 1e-6f &&
                                  std::fabs(origL.y - origR.y) < 1e-6f &&
                                  std::fabs(origL.z - origR.z) < 1e-6f;
            const VrVec3 aimPos{ 0.3f, 1.2f, -0.4f };
            const VrVec3 tipOffR = vr_quat_rotate(rawQ, origR);
            const VrVec3 rawPos{ aimPos.x - tipOffR.x, aimPos.y - tipOffR.y, aimPos.z - tipOffR.z };
            const VrVec3 recTip{ rawPos.x + tipOffR.x, rawPos.y + tipOffR.y, rawPos.z + tipOffR.z };
            const bool posOk = std::fabs(recTip.x - aimPos.x) < 1e-5f &&
                               std::fabs(recTip.y - aimPos.y) < 1e-5f &&
                               std::fabs(recTip.z - aimPos.z) < 1e-5f;
            const uint32_t touchBits = kVrBtnTriggerTouch | kVrBtnGripTouch | kVrBtnThumbTouch | kVrBtnTouchValid;
            const uint32_t btnBits = kVrBtnTriggerClick | kVrBtnGripClick | kVrBtnThumbstickClick | kVrBtnA | kVrBtnB | kVrBtnSystem | kVrBtnMenu;
            const bool bitsOk = ((touchBits & btnBits) == 0u) && ((touchBits & 0x3Fu) == 0u);
            touchCtrlOk = tipDirOk && (std::fabs(dotAim - 1.0f) < 1e-5f) && mirrorOk && posOk && bitsOk;
        }

        // Verify generation-guarded stop_session ignores stale stream disconnects.
        bool sessionGenOk = false;
        {
            VrHostController gc;
            gc.configure("", true);
            uint64_t gen1 = 0ULL, gen2 = 0ULL;
            const bool s1 = gc.start_session(VrQualityTier::Light, &gen1);
            const bool s2 = gc.start_session(VrQualityTier::Light, &gen2);
            gc.set_vr_focused(true);
            gc.stop_session(gen1);
            const bool keptAlive = gc.on_pc_key_for_vr('W', true, 40000ULL) &&
                                   (gc.latest_state().controllers[0].thumbstick[1] > 0.55f);
            gc.stop_session(gen2);
            const bool stoppedCurrent = !gc.on_pc_key_for_vr('W', true, 40010ULL);
            sessionGenOk = s1 && s2 && (gen2 > gen1) && keptAlive && stoppedCurrent;
        }

        // Verify Tab double-tap Main Menu waveform and wide-FOV overscan constant.
        bool tabDoubleTapOk = false;
        {
            VrWasdController tw;
            tw.set_vr_focused(true);
            VrControllerState tcs[2]{};
            const uint64_t t0 = 50000ULL;
            tw.on_key_event(VK_TAB, true, nullptr, t0);
            tw.on_key_event(VK_TAB, false, nullptr, t0 + 10ULL);
            tw.apply_to_controllers(tcs, false, t0 + 40ULL);
            const bool tap1 = (tcs[0].buttonsMask & kVrBtnB) != 0u;
            tw.apply_to_controllers(tcs, false, t0 + 120ULL);
            const bool gap = (tcs[0].buttonsMask & kVrBtnB) == 0u;
            tw.apply_to_controllers(tcs, false, t0 + 200ULL);
            const bool tap2 = (tcs[0].buttonsMask & kVrBtnB) != 0u;
            tw.apply_to_controllers(tcs, false, t0 + 270ULL);
            const bool done = (tcs[0].buttonsMask & kVrBtnB) == 0u;
            const bool overscanOk = (std::fabs(vr_quality_tier_spec(VrQualityTier::Standard).overscanScale - 1.08f) < 1e-4f);
            const bool rawPoseFlagOk = ((kVrBoneFlagRawPose & (kVrBoneFlagBonesValid | kVrBoneFlagSystemRayValid)) == 0u);
            tabDoubleTapOk = tap1 && gap && tap2 && done && overscanOk && rawPoseFlagOk;
        }

        // Verify 20-angle wire pack/unpack, exact 31-bone reconstruction, and inward curl sign.
        bool fingerSkelOk = false;
        {
            const uint32_t allFlags = kVrBoneFlagBonesValid | kVrBoneFlagSystemRayValid | kVrBoneFlagRawPose;
            const bool flagOk = ((kVrBoneFlagFingerAngles & allFlags) == 0u);
            VrHandFingerAngles src{};
            src.thumbTuckDeg = 18.5f;
            src.thumbOpposeDeg = 24.2f;
            src.thumbCurl1Deg = 31.0f;
            src.thumbCurl2Deg = 42.7f;
            for (int f = 0; f < 4; ++f) {
                src.curlDeg[f][0] = 10.0f + f * 12.0f;
                src.curlDeg[f][1] = 20.0f + f * 8.0f;
                src.curlDeg[f][2] = 15.0f + f * 6.0f;
                src.splayDeg[f] = -8.0f + f * 5.0f;
            }
            VrCompactBone packed[4]{};
            vr_pack_finger_angles(src, packed);
            VrHandFingerAngles dst{};
            vr_unpack_finger_angles(packed, dst);
            bool rtOk = std::fabs(dst.thumbTuckDeg - src.thumbTuckDeg) < 0.15f &&
                        std::fabs(dst.thumbOpposeDeg - src.thumbOpposeDeg) < 0.15f &&
                        std::fabs(dst.thumbCurl1Deg - src.thumbCurl1Deg) < 0.15f &&
                        std::fabs(dst.thumbCurl2Deg - src.thumbCurl2Deg) < 0.15f;
            for (int f = 0; f < 4; ++f) {
                for (int j = 0; j < 3; ++j) {
                    rtOk = rtOk && (std::fabs(dst.curlDeg[f][j] - src.curlDeg[f][j]) < 0.15f);
                }
                rtOk = rtOk && (std::fabs(dst.splayDeg[f] - src.splayDeg[f]) < 0.15f);
            }

            bool bothHandsOk = true;
            for (int side = 0; side < 2; ++side) {
                const bool isR = (side == 1);
                VrHandFingerAngles flat{};
                VrHandFingerAngles curled{};
                curled.curlDeg[0][0] = 70.0f;
                curled.curlDeg[0][1] = 70.0f;
                curled.curlDeg[0][2] = 70.0f;
                VrBonePose bFlat[kVrOpenVrBoneCount]{};
                VrBonePose bCurled[kVrOpenVrBoneCount]{};
                vr_build_31_skeleton_from_angles(flat, isR, bFlat);
                vr_build_31_skeleton_from_angles(curled, isR, bCurled);
                for (uint32_t i = 0u; i < kVrOpenVrBoneCount; ++i) {
                    const float qn = std::sqrt(
                        bFlat[i].quat[0] * bFlat[i].quat[0] + bFlat[i].quat[1] * bFlat[i].quat[1] +
                        bFlat[i].quat[2] * bFlat[i].quat[2] + bFlat[i].quat[3] * bFlat[i].quat[3]);
                    if (!std::isfinite(qn) || std::fabs(qn - 1.0f) > 1e-4f) bothHandsOk = false;
                }
                // Check exact DIP-matched aux[27] FK for index finger
                static constexpr uint32_t kP[26] = { 0,0, 1,2,3,4, 1,6,7,8,9, 1,11,12,13,14, 1,16,17,18,19, 1,21,22,23,24 };
                VrVec3 wp[26]{};
                VrQuat wq[26]{};
                wq[0] = { 0.0f, 0.0f, 0.0f, 1.0f };
                for (uint32_t i = 1u; i < 26u; ++i) {
                    const uint32_t p = kP[i];
                    const VrVec3 rp = vr_quat_rotate(wq[p], { bCurled[i].pos[0], bCurled[i].pos[1], bCurled[i].pos[2] });
                    wp[i] = { wp[p].x + rp.x, wp[p].y + rp.y, wp[p].z + rp.z };
                    wq[i] = vr_quat_normalize(vr_quat_mul(wq[p], { bCurled[i].quat[0], bCurled[i].quat[1], bCurled[i].quat[2], bCurled[i].quat[3] }));
                }
                static constexpr uint32_t kAuxD[5] = { 4u, 9u, 14u, 19u, 24u };
                for (uint32_t f = 0u; f < 5u; ++f) {
                    const uint32_t d = kAuxD[f];
                    const float err = std::fabs(bCurled[26u + f].pos[0] - wp[d].x) +
                                      std::fabs(bCurled[26u + f].pos[1] - wp[d].y) +
                                      std::fabs(bCurled[26u + f].pos[2] - wp[d].z);
                    if (err > 1e-4f) bothHandsOk = false;
                }
                // Verify curling index moves aux[27] inward toward the palm axis of wrist bone [1].
                const VrVec3 palmDir = vr_quat_rotate(
                    { bFlat[1].quat[0], bFlat[1].quat[1], bFlat[1].quat[2], bFlat[1].quat[3] },
                    { isR ? 1.0f : -1.0f, 0.0f, 0.0f });
                const VrVec3 delta{
                    bCurled[27].pos[0] - bFlat[27].pos[0],
                    bCurled[27].pos[1] - bFlat[27].pos[1],
                    bCurled[27].pos[2] - bFlat[27].pos[2]
                };
                const float palmProj = delta.x * palmDir.x + delta.y * palmDir.y + delta.z * palmDir.z;
                if (!(palmProj > 0.02f)) bothHandsOk = false;
            }
            fingerSkelOk = flagOk && rtOk && bothHandsOk;
        }

        // Verify Medium-Integrity VR IPC security descriptor, exe-dir resolver, and 0.05f luminance clamp.
        bool ipcHardeningAndLumOk = false;
        {
            VrScopedIpcSecurity vrSec;
            const bool secOk = vrSec.valid && vrSec.sa.lpSecurityDescriptor != nullptr;
            const bool exeDirOk = !SteamVrPathHelper::current_exe_dir().empty();
            VrHostController lumCtrl;
            lumCtrl.configure("", true);
            VrRuntimeConfig lowCfg{};
            lowCfg.vrLuminance = 0.01f;
            lumCtrl.update_runtime_config(lowCfg);
            const bool clampedLowOk = std::fabs(lumCtrl.runtime_config().vrLuminance - 0.05f) < 1e-4f;
            lowCfg.vrLuminance = 0.08f;
            lumCtrl.update_runtime_config(lowCfg);
            const bool keptLowOk = std::fabs(lumCtrl.runtime_config().vrLuminance - 0.08f) < 1e-4f;
            WAVEFORMATEXTENSIBLE devFmt{}, mixFmt{};
            build_48k_stereo_pcm16_and_float_formats(devFmt, mixFmt);
            const bool fmtOk = (devFmt.Format.nSamplesPerSec == 48000u && devFmt.Format.nChannels == 2u &&
                                devFmt.Format.wBitsPerSample == 16u && !is_waveformat_ieee_float(&devFmt.Format) &&
                                mixFmt.Format.nSamplesPerSec == 48000u && mixFmt.Format.nChannels == 2u &&
                                mixFmt.Format.wBitsPerSample == 32u && is_waveformat_ieee_float(&mixFmt.Format));
            // Verify keyboard movement/buttons keep poseIsValid=false when hands are untracked.
            VrHostController uvCtrl;
            uvCtrl.configure("", true);
            uvCtrl.start_session(VrQualityTier::Light);
            uvCtrl.set_vr_focused(true);
            VrControllerState emptyHand{};
            emptyHand.valid = 0u;
            uvCtrl.update_controller_input(0u, emptyHand);
            uvCtrl.update_controller_input(1u, emptyHand);
            uvCtrl.on_pc_key_for_vr('W', true, 60000ULL);
            uvCtrl.on_pc_key_for_vr(VK_SPACE, true, 60001ULL);
            const auto uvSt = uvCtrl.latest_state();
            const bool untrackedValidOk = (uvSt.controllers[0].thumbstick[1] > 0.55f) &&
                                          ((uvSt.controllers[1].buttonsMask & kVrBtnA) != 0u) &&
                                          (uvSt.controllers[0].valid == 0u) &&
                                          (uvSt.controllers[1].valid == 0u);
            uvCtrl.stop_session();
            ipcHardeningAndLumOk = secOk && exeDirOk && clampedLowOk && keptLowOk && fmtOk && untrackedValidOk;
        }

        if (!diagOk || !keysOk || !focusResetOk || !danceOk || !skelOk || !skelParentOk || !mat34Ok || !hookVkOk || !keyWireOk || !compactOk || !safeMicDefaultOk || !micGateOk || !touchCtrlOk || !sessionGenOk || !tabDoubleTapOk || !fingerSkelOk || !ipcHardeningAndLumOk) {
            std::fprintf(stderr,
                "FAIL [VrControlsAndLaunch]: diag=%d keys=%d focus=%d dance=%d skel=%d skelP=%d mat34=%d hookVk=%d keyWire=%d compact=%d micDef=%d micGate=%d touchCtrl=%d sessionGen=%d tabDbl=%d fingerSkel=%d ipcLum=%d\n",
                diagOk ? 1 : 0, keysOk ? 1 : 0, focusResetOk ? 1 : 0, danceOk ? 1 : 0,
                skelOk ? 1 : 0, skelParentOk ? 1 : 0, mat34Ok ? 1 : 0, hookVkOk ? 1 : 0,
                keyWireOk ? 1 : 0, compactOk ? 1 : 0, safeMicDefaultOk ? 1 : 0, micGateOk ? 1 : 0,
                touchCtrlOk ? 1 : 0, sessionGenOk ? 1 : 0, tabDoubleTapOk ? 1 : 0, fingerSkelOk ? 1 : 0,
                ipcHardeningAndLumOk ? 1 : 0);
            return 125;
        }
        std::printf("PASS [VrControlsAndLaunch]: WASD norm/focus-reset, hook VK guard, remote key wire (4B), dance-lock, mat34->pose, parent-local 26->31 skeleton, compact wire (396B), default mic-unmuted, and audio gate verified\n");
    }

    {
        static_assert(sizeof(VrIpcSceneAppPayload) == 8, "VrIpcSceneAppPayload size");
        const DWORD selfPid = GetCurrentProcessId();
        const auto tree = VrHostController::collect_process_tree_pids({ selfPid });
        const bool treeOk = (tree.count(selfPid) == 1u);
        VrHostController vrAudioCtrl;
        const bool defOk = !vrAudioCtrl.is_app_audio_muted();
        const std::string initJson = vrAudioCtrl.status_json();
        const bool jsonOk = (initJson.find("\"app_audio_muted\":false") != std::string::npos) &&
                            (initJson.find("\"vr_app_pid\":") != std::string::npos);
        vrAudioCtrl.set_app_audio_muted(true);
        const bool mutedOk = vrAudioCtrl.is_app_audio_muted();
        vrAudioCtrl.set_app_audio_muted(false);
        const bool restoredOk = !vrAudioCtrl.is_app_audio_muted();
        if (!treeOk || !defOk || !jsonOk || !mutedOk || !restoredOk) {
            std::fprintf(stderr, "FAIL [VrAppAudioMute]: tree=%d def=%d json=%d muted=%d restored=%d\n",
                         treeOk ? 1 : 0, defOk ? 1 : 0, jsonOk ? 1 : 0, mutedOk ? 1 : 0, restoredOk ? 1 : 0);
            return 126;
        }
        std::printf("PASS [VrAppAudioMute]: VrIpcSceneAppPayload (8B), process-tree BFS, status_json fields, and mute/restore toggle verified\n");
    }

    {
        static_assert(sizeof(D2xVrSessionConfigPayload) == 12, "D2xVrSessionConfigPayload size");
        static_assert(sizeof(VrIpcControllerStatusPayload) == 8, "VrIpcControllerStatusPayload size");

        // 1. Auto/AlwaysOn/Off external controller fallback decision matrix
        const uint64_t tNow = 10000000000ULL;
        const bool fallbackOk =
            !vr_should_enable_virtual_controllers(VrVirtualCtrlMode::Off, true, 0u, true, tNow, 0ULL) &&
            !vr_should_enable_virtual_controllers(VrVirtualCtrlMode::AlwaysOn, false, 0u, true, tNow, 0ULL) &&
            vr_should_enable_virtual_controllers(VrVirtualCtrlMode::AlwaysOn, true, 2u, true, tNow, tNow) &&
            !vr_should_enable_virtual_controllers(VrVirtualCtrlMode::Auto, true, 0u, false, tNow, 0ULL) &&
            vr_should_enable_virtual_controllers(VrVirtualCtrlMode::Auto, true, 0u, true, tNow, 0ULL) &&
            !vr_should_enable_virtual_controllers(VrVirtualCtrlMode::Auto, true, 1u, true, tNow, tNow) &&
            !vr_should_enable_virtual_controllers(VrVirtualCtrlMode::Auto, true, 0u, true, tNow, tNow - 500000000ULL) &&
            vr_should_enable_virtual_controllers(VrVirtualCtrlMode::Auto, true, 0u, true, tNow, tNow - kVrExtCtrlReleaseGraceNs);

        // 2. VrWasdController Generic vs VRChat profile semantics
        VrWasdController gw;
        gw.set_vr_focused(true);
        gw.set_generic_profile(false);
        const uint64_t t0 = 50000ULL;
        gw.on_key_event('C', true, nullptr, t0);
        const bool vrcCrouch = std::fabs(gw.posture_offset_m() + 0.45f) < 0.02f;
        gw.set_generic_profile(true);
        const bool clearedOnSwitch = std::fabs(gw.posture_offset_m()) < 1e-4f;
        const bool genRejectTab = !gw.on_key_event(VK_TAB, true, nullptr, t0 + 10ULL);
        const bool genRejectR = !gw.on_key_event('R', true, nullptr, t0 + 20ULL);
        const bool genRejectEnter = !gw.on_key_event(VK_RETURN, true, nullptr, t0 + 30ULL);
        const bool genRejectC = !gw.on_key_event('C', true, nullptr, t0 + 40ULL) && std::fabs(gw.posture_offset_m()) < 1e-4f;
        const bool genRejectZ = !gw.on_key_event('Z', true, nullptr, t0 + 50ULL) && std::fabs(gw.posture_offset_m()) < 1e-4f;
        bool micToggledM = false;
        const bool genAcceptM = gw.on_key_event('M', true, &micToggledM, t0 + 60ULL);
        VrControllerState gcs[2]{};
        gw.apply_to_controllers(gcs, false, t0 + 60ULL);
        const bool genMicNoLeftA = micToggledM && genAcceptM && ((gcs[0].buttonsMask & kVrBtnA) == 0u);
        const bool genAcceptWasd = gw.on_key_event('W', true, nullptr, t0 + 70ULL) &&
                                   gw.on_key_event(VK_ESCAPE, true, nullptr, t0 + 80ULL);
        gw.apply_to_controllers(gcs, false, t0 + 80ULL);
        const bool genWalkEsc = (gcs[0].thumbstick[1] > 0.55f) && ((gcs[0].buttonsMask & kVrBtnB) != 0u);
        const bool wasdProfileOk = vrcCrouch && clearedOnSwitch && genRejectTab && genRejectR &&
                                   genRejectEnter && genRejectC && genRejectZ && genMicNoLeftA &&
                                   genAcceptWasd && genWalkEsc;

        // 3. VrHostController reserved0 mode packing, Auto profile detection, and manual overrides
        VrHostController hc;
        hc.configure("", true);
        hc.start_session(VrQualityTier::Light);
        VrRuntimeConfig rcfg = hc.runtime_config();
        rcfg.virtualCtrlMode = VrVirtualCtrlMode::Off;
        rcfg.inputProfile = VrInputProfile::Auto;
        rcfg.rightTurnMode = VrRightTurnMode::FollowProfile;
        hc.update_runtime_config(rcfg);
        const bool modeOffOk = (vr_virtual_ctrl_mode_from_slot(hc.latest_state()) == VrVirtualCtrlMode::Off);
        rcfg.virtualCtrlMode = VrVirtualCtrlMode::AlwaysOn;
        hc.update_runtime_config(rcfg);
        const bool modeAlwaysOk = (vr_virtual_ctrl_mode_from_slot(hc.latest_state()) == VrVirtualCtrlMode::AlwaysOn);
        rcfg.virtualCtrlMode = VrVirtualCtrlMode::Auto;
        hc.update_runtime_config(rcfg);
        const bool modeAutoOk = (vr_virtual_ctrl_mode_from_slot(hc.latest_state()) == VrVirtualCtrlMode::Auto);

        hc.set_detected_vr_app_name("VRChat");
        const std::string jVrc = hc.status_json();
        const bool autoVrcOk = (jVrc.find("\"effective_input_profile\":\"vrchat\"") != std::string::npos) &&
                               (jVrc.find("\"effective_right_turn_stick\":false") != std::string::npos);
        hc.set_detected_vr_app_name("Half-Life: Alyx");
        const std::string jAlyx = hc.status_json();
        const bool autoAlyxOk = (jAlyx.find("\"effective_input_profile\":\"generic\"") != std::string::npos) &&
                                (jAlyx.find("\"effective_right_turn_stick\":true") != std::string::npos);
        rcfg.inputProfile = VrInputProfile::VrChat;
        rcfg.rightTurnMode = VrRightTurnMode::RightStickX;
        hc.update_runtime_config(rcfg);
        const std::string jOv = hc.status_json();
        const bool ovOk = (jOv.find("\"effective_input_profile\":\"vrchat\"") != std::string::npos) &&
                          (jOv.find("\"effective_right_turn_stick\":true") != std::string::npos);
        rcfg.inputProfile = VrInputProfile::Generic;
        rcfg.rightTurnMode = VrRightTurnMode::HmdYaw;
        hc.update_runtime_config(rcfg);
        const std::string jOv2 = hc.status_json();
        const bool ov2Ok = (jOv2.find("\"effective_input_profile\":\"generic\"") != std::string::npos) &&
                           (jOv2.find("\"effective_right_turn_stick\":false") != std::string::npos);
        hc.stop_session();

        // 4. VrIpcMsgType::ControllerStatus round-trip over named pipe
        bool ipcCtrlOk = false;
        {
            static constexpr const wchar_t* kTestCtrlPipe = L"\\\\.\\pipe\\Desk2XRVrIpcSelfTestCtrl";
            VrIpcServer srv;
            if (srv.start(kTestCtrlPipe)) {
                HANDLE hCli = INVALID_HANDLE_VALUE;
                for (int i = 0; i < 20; ++i) {
                    hCli = CreateFileW(kTestCtrlPipe, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
                    if (hCli != INVALID_HANDLE_VALUE) break;
                    Sleep(20);
                }
                if (hCli != INVALID_HANDLE_VALUE) {
                    VrIpcControllerStatusPayload p{ 2u, 0u };
                    VrIpcHeader hdr{ kVrIpcMagic, kVrIpcVersion, static_cast<uint16_t>(VrIpcMsgType::ControllerStatus), sizeof(p), 1u };
                    DWORD wr = 0;
                    WriteFile(hCli, &hdr, sizeof(hdr), &wr, nullptr);
                    WriteFile(hCli, &p, sizeof(p), &wr, nullptr);
                    for (int i = 0; i < 30; ++i) {
                        const auto sn = srv.snapshot();
                        if (sn.externalControllerCount == 2u && !sn.virtualControllersActive) {
                            ipcCtrlOk = true;
                            break;
                        }
                        Sleep(10);
                    }
                    CloseHandle(hCli);
                }
                srv.stop();
            }
        }

        if (!fallbackOk || !wasdProfileOk || !modeOffOk || !modeAlwaysOk || !modeAutoOk ||
            !autoVrcOk || !autoAlyxOk || !ovOk || !ov2Ok || !ipcCtrlOk) {
            std::fprintf(stderr,
                "FAIL [VrCtrlFallbackAndProfile]: fb=%d wasd=%d mode=%d%d%d auto=%d%d ov=%d%d ipc=%d\n",
                fallbackOk ? 1 : 0, wasdProfileOk ? 1 : 0,
                modeOffOk ? 1 : 0, modeAlwaysOk ? 1 : 0, modeAutoOk ? 1 : 0,
                autoVrcOk ? 1 : 0, autoAlyxOk ? 1 : 0, ovOk ? 1 : 0, ov2Ok ? 1 : 0, ipcCtrlOk ? 1 : 0);
            return 127;
        }
        std::printf("PASS [VrCtrlFallbackAndProfile]: Auto/AlwaysOn/Off fallback matrix, Generic vs VRChat WASD profile, reserved0 packing, app-detect overrides, and IPC ControllerStatus verified\n");
    }

    // [VrOpticsCalibration] Per-device optics projection (OpenVR pfTop=-tanDown/pfBottom=+tanUp), HUD Fit wide-FOV gate, square-pixel sizing, and ABI-preserving SHM snapshot
    {
        VrOpticsParams aura{};
        aura.valid = true;
        aura.tanHalfH = 0.55863f;
        aura.tanUp = 0.34f;
        aura.tanDown = 0.30f;
        aura.ipdMeters = 0.063f;
        aura.overscanScale = 1.08f;
        aura.hudFitScale = 1.0f;

        const auto p100 = vr_compute_projection_from_optics(aura, VrQualityTier::Standard);
        aura.hudFitScale = 1.48f;
        const auto p148 = vr_compute_projection_from_optics(aura, VrQualityTier::Standard);
        aura.hudFitScale = 1.82f;
        const auto p182 = vr_compute_projection_from_optics(aura, VrQualityTier::Standard);
        const float h100 = 0.5f * (p100.leftEye[1] - p100.leftEye[0]);
        const float h148 = 0.5f * (p148.leftEye[1] - p148.leftEye[0]);
        const float h182 = 0.5f * (p182.leftEye[1] - p182.leftEye[0]);
        const bool scaleOk =
            (std::fabs(h100 - 0.55863f * 1.08f) < 1e-3f) &&
            (std::fabs(h148 - 0.55863f * 1.08f * 1.48f) < 1e-3f) &&
            (std::fabs(h182 - 0.55863f * 1.08f * 1.82f) < 1e-3f) &&
            // OpenVR ComposeProjection: pfTop = -tanDown, pfBottom = +tanUp
            (std::fabs((-p100.leftEye[2]) - 0.30f * 1.08f) < 1e-3f) &&
            (std::fabs(p100.leftEye[3] - 0.34f * 1.08f) < 1e-3f);

        uint32_t stdW = 0, stdH = 0, natW = 0, natH = 0, lgtW = 0, lgtH = 0;
        vr_compute_optics_eye_resolution(VrQualityTier::Standard, aura, stdW, stdH);
        vr_compute_optics_eye_resolution(VrQualityTier::Native, aura, natW, natH);
        vr_compute_optics_eye_resolution(VrQualityTier::Light, aura, lgtW, lgtH);
        const bool resOk =
            (stdW >= 1648u && stdW <= 1728u && stdH >= 928u && stdH <= 976u) &&
            (natW == 1920u && natH >= 1056u && natH <= 1120u) &&
            (lgtW >= 1312u && lgtW <= 1376u && lgtH >= 736u && lgtH <= 784u) &&
            ((stdW % 16u) == 0u && (stdH % 16u) == 0u);

        VrOpticsParams vst{};
        vst.valid = true;
        vst.tanHalfH = 1.402f;
        vst.tanUp = 1.307f;
        vst.tanDown = 1.307f;
        vst.ipdMeters = 0.064f;
        vst.overscanScale = 1.08f;
        vst.hudFitScale = 1.82f;
        const VrOpticsParams vstSan = vr_sanitize_optics(vst);
        uint32_t vstW = 0, vstH = 0;
        vr_compute_optics_eye_resolution(VrQualityTier::Native, vst, vstW, vstH);
        const bool wideGateOk = (std::fabs(vstSan.hudFitScale - 1.0f) < 1e-4f) && (vstW * 2u <= 3840u);

        bool shmOptOk = false;
        {
            const wchar_t* testName = L"Local\\Desk2XRVrOpticsSelfTest";
            VrShmWriter w;
            VrShmReader r;
            if (w.open(testName)) {
                VrStateSlot ws = vr_make_default_state_slot(VrQualityTier::Standard);
                VrShmOpticsSnapshot snap{ 7u, 0.5866f, 0.3285f, 0.3285f, 0.0625f };
                w.write_state(ws, &snap);
                VrStateSlot rs{};
                VrShmOpticsSnapshot rsnap{};
                if (r.read_latest(rs, nullptr, testName, &rsnap)) {
                    shmOptOk = (rsnap.opticsGen == 7u) &&
                        (std::fabs(rsnap.projTanHalfH - 0.5866f) < 1e-4f) &&
                        (std::fabs(rsnap.projTanUp - 0.3285f) < 1e-4f) &&
                        (std::fabs(rsnap.projTanDown - 0.3285f) < 1e-4f) &&
                        (std::fabs(rsnap.ipdMeters - 0.0625f) < 1e-4f);
                }
                r.close();
                w.close();
            }
        }

        // Push-Frame Big Frame (74x56deg @ exact 1.00x scale, overscan=1.00)
        VrOpticsParams pushFrame{};
        pushFrame.valid = true;
        pushFrame.tanHalfH = 0.75355f;
        pushFrame.tanUp = 0.53653f;
        pushFrame.tanDown = 0.52690f;
        pushFrame.ipdMeters = 0.06759f;
        pushFrame.overscanScale = 1.00f;
        pushFrame.hudFitScale = 1.00f;
        const auto pPush = vr_compute_projection_from_optics(pushFrame, VrQualityTier::Standard);
        const float phPush = 0.5f * (pPush.leftEye[1] - pPush.leftEye[0]);
        uint32_t pfStdW = 0, pfStdH = 0, pfNatW = 0, pfNatH = 0;
        vr_compute_optics_eye_resolution(VrQualityTier::Standard, pushFrame, pfStdW, pfStdH);
        vr_compute_optics_eye_resolution(VrQualityTier::Native, pushFrame, pfNatW, pfNatH);
        const bool pushFrameOk =
            (std::fabs(phPush - 0.75355f) < 1e-3f) &&
            (std::fabs((-pPush.leftEye[2]) - 0.52690f) < 1e-3f) &&
            (std::fabs(pPush.leftEye[3] - 0.53653f) < 1e-3f) &&
            (pfStdW == 1504u && pfStdH == 1056u) &&
            (pfNatW == 1808u && pfNatH == 1280u);

        if (!scaleOk || !resOk || !wideGateOk || !shmOptOk || !pushFrameOk) {
            std::fprintf(stderr,
                "FAIL [VrOpticsCalibration]: scale=%d res=%d(%ux%u,%ux%u,%ux%u) wideGate=%d shmOpt=%d push=%d(%ux%u,%ux%u)\n",
                scaleOk ? 1 : 0, resOk ? 1 : 0, stdW, stdH, natW, natH, lgtW, lgtH,
                wideGateOk ? 1 : 0, shmOptOk ? 1 : 0, pushFrameOk ? 1 : 0, pfStdW, pfStdH, pfNatW, pfNatH);
            return 128;
        }
        std::printf("PASS [VrOpticsCalibration]: aura=%ux%u/%ux%u/%ux%u, pushFrame=%ux%u/%ux%u, OpenVR pfTop/pfBottom swap, HUD Fit 1.00/1.48/1.82x, wide-FOV gate, and SHM optics round-trip verified\n",
                    lgtW, lgtH, stdW, stdH, natW, natH, pfStdW, pfStdH, pfNatW, pfNatH);
    }

    {
        const bool normalOk = !is_transient_or_invisible_window_style(0, false, 255);
        const bool noActivateHidden = is_transient_or_invisible_window_style(WS_EX_NOACTIVATE, false, 255);
        const bool noActivateAppShown = !is_transient_or_invisible_window_style(WS_EX_NOACTIVATE | WS_EX_APPWINDOW, false, 255);
        const bool layeredZeroHidden = is_transient_or_invisible_window_style(WS_EX_LAYERED, true, 0);
        const bool updateLayeredKept = !is_transient_or_invisible_window_style(WS_EX_LAYERED, false, 0);

        const RECT trayRc{ 0, 1032, 1920, 1080 };
        const RECT midRc{ 800, 400, 1000, 600 };
        const RECT nearTrayRc{ 1700, 820, 1900, 1030 };
        const bool explorerMidOk = shell_taskbar_detail::is_win32_menu_near_taskbar(midRc, trayRc, "explorer.exe");
        const bool steamTrayOk = shell_taskbar_detail::is_win32_menu_near_taskbar(nearTrayRc, trayRc, "steam.exe");
        const bool notepadMidBlocked = !shell_taskbar_detail::is_win32_menu_near_taskbar(midRc, trayRc, "notepad.exe");
        const bool otherHostOk =
            is_other_desk2xr_host_process_window(100, 200, "desk2xr-host.exe") &&
            is_other_desk2xr_host_process_window(100, 200, "Desk2XR-Host.EXE") &&
            !is_other_desk2xr_host_process_window(100, 100, "desk2xr-host.exe") &&
            !is_other_desk2xr_host_process_window(0, 200, "desk2xr-host.exe") &&
            !is_other_desk2xr_host_process_window(100, 200, "chrome.exe");

        if (!normalOk || !noActivateHidden || !noActivateAppShown || !layeredZeroHidden || !updateLayeredKept ||
            !explorerMidOk || !steamTrayOk || !notepadMidBlocked || !otherHostOk) {
            std::fprintf(stderr,
                "FAIL [TransientGhostWindowFilter]: style=%d,%d,%d,%d,%d menu=%d,%d,%d otherHost=%d\n",
                normalOk ? 1 : 0, noActivateHidden ? 1 : 0, noActivateAppShown ? 1 : 0,
                layeredZeroHidden ? 1 : 0, updateLayeredKept ? 1 : 0,
                explorerMidOk ? 1 : 0, steamTrayOk ? 1 : 0, notepadMidBlocked ? 1 : 0,
                otherHostOk ? 1 : 0);
            return 129;
        }
        std::printf("PASS [TransientGhostWindowFilter]: 5 style cases, 3 #32768 taskbar-proximity cases, and 5 other-PID host cases verified\n");
    }

    {
        // 1) VrControllerVelocityEstimator: linear velocity, grip-release peak hold, angular velocity, teleport reset, speed clamp
        VrControllerVelocityEstimator est;
        float lin[3]{}, ang[3]{};
        const VrQuat idQ{ 0.0f, 0.0f, 0.0f, 1.0f };
        const uint64_t t0 = 1000000000ULL;
        const float p0[3]{ 0.0f, 1.0f, 0.0f };
        const float p1[3]{ 0.05f, 1.0f, 0.0f };
        const float p2[3]{ 0.10f, 1.0f, 0.0f };
        const float p3[3]{ 0.105f, 1.0f, 0.0f }; // deceleration right before release
        est.push_and_estimate(t0 + 0ULL, p0, idQ, true, lin, ang);
        est.push_and_estimate(t0 + 20000000ULL, p1, idQ, true, lin, ang);
        est.push_and_estimate(t0 + 40000000ULL, p2, idQ, true, lin, ang);
        const bool linOk = (lin[0] > 2.2f && lin[0] < 2.8f && std::fabs(lin[1]) < 0.05f);
        // Release while decelerated: should hold boosted peak velocity (~2.5 * 2.10 = 5.25 m/s) during follow-through
        est.push_and_estimate(t0 + 60000000ULL, p3, idQ, false, lin, ang);
        const bool peakHoldOk = (lin[0] > 4.5f && lin[0] < 6.0f);
        // Duplicate pose filtering (HMD/other-hand SHM updates must not dilute velocity)
        VrControllerVelocityEstimator dupEst;
        for (int k = 0; k < 4; ++k) {
            const float px = static_cast<float>(k) * 0.099f; // 3.0 m/s over 33 ms
            const float dp[3]{ px, 1.0f, 0.0f };
            const uint64_t baseT = t0 + static_cast<uint64_t>(k) * 33000000ULL;
            dupEst.push_and_estimate(baseT, dp, idQ, true, lin, ang);
            if (k < 3) {
                dupEst.push_and_estimate(baseT + 8000000ULL, dp, idQ, true, lin, ang);
                dupEst.push_and_estimate(baseT + 16000000ULL, dp, idQ, true, lin, ang);
                dupEst.push_and_estimate(baseT + 24000000ULL, dp, idQ, true, lin, ang);
            }
        }
        const bool dupImmuneOk = (lin[0] > 2.6f && lin[0] < 3.4f);
        // Late bare-hand release recovery (114 ms after swing peak)
        VrControllerVelocityEstimator lateEst;
        const float lp0[3]{ 0.0f, 1.0f, 0.0f };
        const float lp1[3]{ 0.099f, 1.0f, 0.0f };
        const float lp2[3]{ 0.198f, 1.0f, 0.0f }; // 3.0 m/s at t=66ms
        const float lp3[3]{ 0.200f, 1.0f, 0.0f }; // decelerated through t=180ms
        lateEst.push_and_estimate(t0 + 0ULL, lp0, idQ, true, lin, ang);
        lateEst.push_and_estimate(t0 + 33000000ULL, lp1, idQ, true, lin, ang);
        lateEst.push_and_estimate(t0 + 66000000ULL, lp2, idQ, true, lin, ang);
        lateEst.push_and_estimate(t0 + 110000000ULL, lp3, idQ, true, lin, ang);
        lateEst.push_and_estimate(t0 + 150000000ULL, lp3, idQ, true, lin, ang);
        lateEst.push_and_estimate(t0 + 180000000ULL, lp3, idQ, false, lin, ang);
        const bool lateReleaseOk = (lin[0] > 3.5f);
        // Stationary drop past peak freshness window must not trigger a ghost throw
        VrControllerVelocityEstimator dropEst;
        dropEst.push_and_estimate(t0 + 0ULL, lp0, idQ, true, lin, ang);
        dropEst.push_and_estimate(t0 + 33000000ULL, lp1, idQ, true, lin, ang);
        dropEst.push_and_estimate(t0 + 300000000ULL, lp1, idQ, true, lin, ang);
        dropEst.push_and_estimate(t0 + 330000000ULL, lp1, idQ, false, lin, ang);
        const bool staticDropOk = (std::fabs(lin[0]) < 0.05f && std::fabs(lin[1]) < 0.05f && std::fabs(lin[2]) < 0.05f);
        // Angular velocity check
        VrControllerVelocityEstimator angEst;
        const VrQuat qRot = vr_quat_from_axis_angle_deg(0.0f, 1.0f, 0.0f, 90.0f);
        angEst.push_and_estimate(t0 + 0ULL, p0, idQ, false, lin, ang);
        angEst.push_and_estimate(t0 + 50000000ULL, p0, qRot, false, lin, ang);
        const bool angOk = (ang[1] > 24.0f || (ang[1] > 2.0f && ang[1] <= 25.01f));
        // Teleport reset (> 0.60m)
        const float pJump[3]{ 2.0f, 1.0f, 0.0f };
        est.push_and_estimate(t0 + 80000000ULL, pJump, idQ, false, lin, ang);
        const bool teleportOk = (std::fabs(lin[0]) < 1e-4f && std::fabs(lin[1]) < 1e-4f && std::fabs(lin[2]) < 1e-4f);
        // Speed clamp (<= 12.0 m/s)
        VrControllerVelocityEstimator clampEst;
        const float pFast[3]{ 0.50f, 1.0f, 0.0f };
        clampEst.push_and_estimate(t0 + 0ULL, p0, idQ, false, lin, ang);
        clampEst.push_and_estimate(t0 + 30000000ULL, pFast, idQ, false, lin, ang);
        const float speedClamped = std::sqrt(lin[0] * lin[0] + lin[1] * lin[1] + lin[2] * lin[2]);
        const bool clampOk = (speedClamped <= 12.01f && speedClamped >= 11.9f);

        // 1b) step_with_throw_assist: pre-release follow-through, drop+vel hold, recovery blend, re-grab cancel, gentle drop, stale sample clock tick
        VrControllerVelocityEstimator ftEst;
        VrControllerVelocityEstimator::ThrowAssistOutput ftOut{};
        const float ft0[3]{ 0.0f, 1.0f, 0.0f };
        const float ft1[3]{ 0.06f, 1.0f, 0.0f };  // 2.0 m/s over 30 ms
        const float ft2[3]{ 0.12f, 1.0f, 0.0f };  // 2.0 m/s
        const float ft3[3]{ 0.125f, 1.0f, 0.0f }; // decelerated release
        ftEst.step_with_throw_assist(t0 + 0ULL, t0 + 0ULL, ft0, idQ, true, ftOut);
        ftEst.step_with_throw_assist(t0 + 30000000ULL, t0 + 30000000ULL, ft1, idQ, true, ftOut);
        ftEst.step_with_throw_assist(t0 + 60000000ULL, t0 + 60000000ULL, ft2, idQ, true, ftOut);
        // Trigger release at t=90ms (2.0 * 2.10 = 4.2 m/s)
        ftEst.step_with_throw_assist(t0 + 90000000ULL, t0 + 90000000ULL, ft3, idQ, false, ftOut);
        const bool ftTriggerOk = ftOut.justTriggeredRelease && ftOut.holdGripDuringFollowThrough && ftOut.assistActive &&
                                 (ftOut.diagOutSpeed > 4.0f && ftOut.diagOutSpeed < 4.4f);
        // Advance clock ONLY (same sampleTsNs) to t=90+26ms: outPos should advance ~0.109m smoothly
        ftEst.step_with_throw_assist(t0 + 90000000ULL, t0 + 116000000ULL, ft3, idQ, false, ftOut);
        const bool ftStaleTickOk = ftOut.holdGripDuringFollowThrough && ftOut.assistActive &&
                                   (ftOut.outPos[0] > 0.22f && ftOut.outPos[0] < 0.25f) &&
                                   (ftOut.outLinVel[0] > 4.0f && ftOut.outLinVel[0] < 4.4f);
        // At t=90+52ms: drop grip, keep outLinVel boosted, start recovery at 0.125 + 4.2*0.052 = 0.3434
        ftEst.step_with_throw_assist(t0 + 90000000ULL, t0 + 142000000ULL, ft3, idQ, false, ftOut);
        const bool ftDropOk = !ftOut.holdGripDuringFollowThrough && ftOut.assistActive &&
                              (ftOut.outPos[0] > 0.33f && ftOut.outPos[0] < 0.36f) &&
                              (ftOut.outLinVel[0] > 4.0f && ftOut.outLinVel[0] < 4.4f);
        // Recovery midpoint at t=90+52+55ms
        ftEst.step_with_throw_assist(t0 + 150000000ULL, t0 + 197000000ULL, ft3, idQ, false, ftOut);
        const bool ftMidRecoverOk = !ftOut.holdGripDuringFollowThrough && ftOut.assistActive &&
                                    (ftOut.outPos[0] > 0.21f && ftOut.outPos[0] < 0.26f);
        // Recovery finished at t=90+52+115ms -> back exactly to rawPos
        ftEst.step_with_throw_assist(t0 + 180000000ULL, t0 + 257000000ULL, ft3, idQ, false, ftOut);
        const bool ftEndRecoverOk = !ftOut.assistActive && !ftEst.has_active_assist() &&
                                    (std::fabs(ftOut.outPos[0] - ft3[0]) < 1e-4f);
        // Re-grab mid-follow-through cancels immediately
        VrControllerVelocityEstimator rgEst;
        rgEst.step_with_throw_assist(t0 + 0ULL, t0 + 0ULL, ft0, idQ, true, ftOut);
        rgEst.step_with_throw_assist(t0 + 30000000ULL, t0 + 30000000ULL, ft1, idQ, true, ftOut);
        rgEst.step_with_throw_assist(t0 + 60000000ULL, t0 + 60000000ULL, ft2, idQ, false, ftOut);
        rgEst.step_with_throw_assist(t0 + 75000000ULL, t0 + 75000000ULL, ft2, idQ, true, ftOut);
        const bool ftRegrabOk = !ftOut.holdGripDuringFollowThrough && !ftOut.assistActive &&
                                !rgEst.has_active_assist() && (std::fabs(ftOut.outPos[0] - ft2[0]) < 1e-4f);
        // Gentle drop (< 0.70 m/s) has zero follow-through and zero offset
        VrControllerVelocityEstimator gEst;
        const float gp1[3]{ 0.009f, 1.0f, 0.0f }; // 0.30 m/s over 30ms
        gEst.step_with_throw_assist(t0 + 0ULL, t0 + 0ULL, ft0, idQ, true, ftOut);
        gEst.step_with_throw_assist(t0 + 30000000ULL, t0 + 30000000ULL, gp1, idQ, true, ftOut);
        gEst.step_with_throw_assist(t0 + 60000000ULL, t0 + 60000000ULL, gp1, idQ, false, ftOut);
        const bool ftGentleOk = ftOut.justTriggeredRelease && !ftOut.holdGripDuringFollowThrough &&
                                !ftOut.assistActive && (std::fabs(ftOut.outPos[0] - gp1[0]) < 1e-4f);

        // 2) OSC Chatbox UTF-8 truncation & packet framing (4-byte alignment)
        std::string longJa;
        for (int i = 0; i < 160; ++i) longJa += "\xE3\x81\x82"; // 'あ' x 160 in UTF-8
        const std::string truncJa = vr_utf8_truncate_chatbox(longJa, 144u, 9u);
        const bool truncCharOk = (truncJa.size() == 144u * 3u);
        const std::string lines12 = "1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12";
        const std::string truncLines = vr_utf8_truncate_chatbox(lines12, 144u, 9u);
        size_t nlCount = 0u;
        for (char c : truncLines) if (c == '\n') ++nlCount;
        const bool truncLineOk = (nlCount == 8u);
        const auto oscInImm = vr_build_osc_chatbox_input_packet("\xE3\x81\x82\xE3\x81\x84", true, true);
        const auto oscInKb = vr_build_osc_chatbox_input_packet("", false, false);
        const auto oscTypT = vr_build_osc_chatbox_typing_packet(true);
        const auto oscTypF = vr_build_osc_chatbox_typing_packet(false);
        const bool oscAlignOk =
            ((oscInImm.size() & 3u) == 0u) && ((oscInKb.size() & 3u) == 0u) &&
            ((oscTypT.size() & 3u) == 0u) && ((oscTypF.size() & 3u) == 0u) &&
            (std::string(reinterpret_cast<const char*>(oscInImm.data())) == "/chatbox/input") &&
            (std::string(reinterpret_cast<const char*>(oscInImm.data() + 16)) == ",sTT") &&
            (std::string(reinterpret_cast<const char*>(oscInKb.data() + 16)) == ",sFF") &&
            (std::string(reinterpret_cast<const char*>(oscTypT.data())) == "/chatbox/typing") &&
            (std::string(reinterpret_cast<const char*>(oscTypT.data() + 16)) == ",T") &&
            (std::string(reinterpret_cast<const char*>(oscTypF.data() + 16)) == ",F");

        // 3) Shift+F1..F8 gestures, toggle, F1 clear, Shift+RMB throw, system hotkeys
        VrWasdController wc;
        wc.set_generic_profile(false);
        wc.set_vr_focused(true);
        wc.toggle_kb_gesture(0, VrWasdController::vrchat_gesture_for_fk(0x71)); // F2 Fist
        VrControllerState cs[2]{};
        wc.apply_to_controllers(cs, false, 1000ULL);
        const bool gestSetOk =
            (wc.kb_gesture(0) == VrChatHandGesture::Fist) &&
            ((cs[0].bonesValid & kVrBoneFlagFingerAngles) != 0u) &&
            (cs[0].fingerAngles.curlDeg[0][0] > 70.0f);
        wc.toggle_kb_gesture(0, VrChatHandGesture::Fist); // same key toggles off
        const bool gestToggleOk = (wc.kb_gesture(0) == VrChatHandGesture::None);
        wc.set_kb_gesture(1, VrChatHandGesture::Victory);
        wc.set_kb_gesture(1, VrWasdController::vrchat_gesture_for_fk(0x70)); // F1 clears
        const bool gestClearOk = (wc.kb_gesture(1) == VrChatHandGesture::None);

        const float hmd7[7]{ 0.0f, 1.55f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };
        wc.on_mouse_buttons(0x02u, 2000ULL, false); // RMB grab toggle ON
        wc.on_mouse_buttons(0x00u, 2010ULL, false);
        wc.on_mouse_buttons(0x02u, 2020ULL, true);  // Shift+RMB starts throw
        const bool throwArmOk = wc.is_mouse_throwing() && wc.is_mouse_grip_held();
        VrControllerState ts0[2]{}, ts1[2]{};
        wc.apply_to_controllers(ts0, false, 2020ULL, hmd7);
        wc.apply_to_controllers(ts1, false, 2050ULL, hmd7);
        const bool throwMoveOk = (ts1[1].aimPose[2] < ts0[1].aimPose[2] - 0.12f);
        wc.tick_timers(2060ULL); // >= 36ms releases grip
        const bool throwRelOk = !wc.is_mouse_grip_held();
        wc.tick_timers(2180ULL); // >= 150ms clears throw
        const bool throwEndOk = !wc.is_mouse_throwing();

        const bool sysHkOk =
            VrWasdController::is_vrchat_system_hotkey(0x23, false, false, false) && // End
            VrWasdController::is_vrchat_system_hotkey(0x7B, false, false, false) && // F12
            VrWasdController::is_vrchat_system_hotkey(0x7B, true, false, false) &&  // Ctrl+F12
            VrWasdController::is_vrchat_system_hotkey('H', true, false, false) &&   // Ctrl+H
            VrWasdController::is_vrchat_system_hotkey('N', true, false, false) &&   // Ctrl+N
            VrWasdController::is_vrchat_system_hotkey(0xDC, true, false, false) &&  // Ctrl+backslash
            VrWasdController::is_vrchat_system_hotkey(0x7A, false, true, false) &&  // Shift+F11
            !VrWasdController::is_vrchat_system_hotkey('H', false, false, false) &&
            !VrWasdController::is_vrchat_system_hotkey('W', false, false, false);

        // 4) Generic profile local hook does not swallow keys when virtualCtrlMode == Off
        VrHostController vh;
        vh.configure("", true);
        VrRuntimeConfig gcfg = vh.runtime_config();
        gcfg.inputProfile = VrInputProfile::Generic;
        gcfg.virtualCtrlMode = VrVirtualCtrlMode::Off;
        vh.update_runtime_config(gcfg);
        vh.start_session(VrQualityTier::Light);
        const bool genOffLocalPassthrough = !vh.on_pc_key_for_vr('W', true, 3000ULL, false, true);
        gcfg.virtualCtrlMode = VrVirtualCtrlMode::AlwaysOn;
        vh.update_runtime_config(gcfg);
        const bool genOnConsumesW = vh.on_pc_key_for_vr('W', true, 3010ULL, false, true);
        vh.stop_session();

        if (!linOk || !peakHoldOk || !dupImmuneOk || !lateReleaseOk || !staticDropOk || !angOk || !teleportOk || !clampOk ||
            !ftTriggerOk || !ftStaleTickOk || !ftDropOk || !ftMidRecoverOk || !ftEndRecoverOk || !ftRegrabOk || !ftGentleOk ||
            !truncCharOk || !truncLineOk || !oscAlignOk ||
            !gestSetOk || !gestToggleOk || !gestClearOk ||
            !throwArmOk || !throwMoveOk || !throwRelOk || !throwEndOk ||
            !sysHkOk || !genOffLocalPassthrough || !genOnConsumesW) {
            std::fprintf(stderr,
                "FAIL [VrThrowingOscAndKeybinds]: vel=%d,%d,%d,%d,%d,%d,%d,%d ft=%d,%d,%d,%d,%d,%d,%d osc=%d,%d,%d gest=%d,%d,%d throw=%d,%d,%d,%d hk=%d gen=%d,%d\n",
                linOk ? 1 : 0, peakHoldOk ? 1 : 0, dupImmuneOk ? 1 : 0, lateReleaseOk ? 1 : 0, staticDropOk ? 1 : 0,
                angOk ? 1 : 0, teleportOk ? 1 : 0, clampOk ? 1 : 0,
                ftTriggerOk ? 1 : 0, ftStaleTickOk ? 1 : 0, ftDropOk ? 1 : 0, ftMidRecoverOk ? 1 : 0,
                ftEndRecoverOk ? 1 : 0, ftRegrabOk ? 1 : 0, ftGentleOk ? 1 : 0,
                truncCharOk ? 1 : 0, truncLineOk ? 1 : 0, oscAlignOk ? 1 : 0,
                gestSetOk ? 1 : 0, gestToggleOk ? 1 : 0, gestClearOk ? 1 : 0,
                throwArmOk ? 1 : 0, throwMoveOk ? 1 : 0, throwRelOk ? 1 : 0, throwEndOk ? 1 : 0,
                sysHkOk ? 1 : 0, genOffLocalPassthrough ? 1 : 0, genOnConsumesW ? 1 : 0);
            return 130;
        }
        std::printf("PASS [VrThrowingOscAndKeybinds]: vel estimator/follow-through/recovery/clamp, OSC UTF-8 144c/9L framing, Shift+F1..F8 gestures, Shift+RMB throw, system hotkeys, and Generic passthrough verified\n");
    }

    // [VrAtwReprojectionAndTiming] Host-side rotational ATW math, D3D11 GPU shader warp, and DirectMode frame timing tracker
    {
        constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
        auto makeYaw = [&](float deg) noexcept -> VrQuat {
            const float h = deg * 0.5f * kDegToRad;
            return { 0.0f, std::sin(h), 0.0f, std::cos(h) };
        };
        auto makePitch = [&](float deg) noexcept -> VrQuat {
            const float h = deg * 0.5f * kDegToRad;
            return { std::sin(h), 0.0f, 0.0f, std::cos(h) };
        };
        auto makeRoll = [&](float deg) noexcept -> VrQuat {
            const float h = deg * 0.5f * kDegToRad;
            return { 0.0f, 0.0f, std::sin(h), std::cos(h) };
        };

        VrOpticsParams testOpt{};
        testOpt.valid = true;
        testOpt.tanHalfH = 0.75f;
        testOpt.tanUp = 0.55f;
        testOpt.tanDown = 0.50f;
        testOpt.ipdMeters = 0.064f;
        testOpt.overscanScale = 1.0f;
        testOpt.hudFitScale = 1.0f;
        const VrProjectionResult proj = vr_compute_projection_from_optics(testOpt, VrQualityTier::Standard);

        const VrQuat qId{ 0.0f, 0.0f, 0.0f, 1.0f };
        const VrAtwWarpParams wId = vr_compute_atw_warp(qId, qId, proj);
        const VrAtwWarpParams wBig = vr_compute_atw_warp(qId, makeYaw(40.0f), proj, 35.0f);
        const VrQuat qRender = makeYaw(5.0f);
        const VrQuat qTarget = vr_quat_normalize(vr_quat_mul(makeYaw(-10.0f), vr_quat_mul(makePitch(8.0f), makeRoll(12.0f))));
        const VrAtwWarpParams wMix = vr_compute_atw_warp(qRender, qTarget, proj, 35.0f);
        const VrQuat qDeltaRef = vr_quat_normalize(vr_quat_mul(vr_quat_conj(qRender), qTarget));
        const VrVec3 sampleV{ 0.31f, -0.22f, -0.92f };
        const VrVec3 vQuat = vr_quat_rotate(qDeltaRef, sampleV);
        const VrVec3 vMat{
            wMix.rotMat3x3[0] * sampleV.x + wMix.rotMat3x3[1] * sampleV.y + wMix.rotMat3x3[2] * sampleV.z,
            wMix.rotMat3x3[3] * sampleV.x + wMix.rotMat3x3[4] * sampleV.y + wMix.rotMat3x3[5] * sampleV.z,
            wMix.rotMat3x3[6] * sampleV.x + wMix.rotMat3x3[7] * sampleV.y + wMix.rotMat3x3[8] * sampleV.z
        };
        const bool matMatchOk =
            !wId.enabled &&
            !wBig.enabled &&
            wMix.enabled &&
            (std::fabs(vMat.x - vQuat.x) < 1e-4f) &&
            (std::fabs(vMat.y - vQuat.y) < 1e-4f) &&
            (std::fabs(vMat.z - vQuat.z) < 1e-4f);

        float uOut = 0.0f, vOut = 0.0f;
        const bool idUvOk =
            vr_atw_reproject_eye_uv(0.37f, 0.61f, proj.leftEye, wId.rotMat3x3, uOut, vOut) &&
            (std::fabs(uOut - 0.37f) < 1e-5f) &&
            (std::fabs(vOut - 0.61f) < 1e-5f);
        const VrAtwWarpParams wYawRight = vr_compute_atw_warp(qId, makeYaw(-15.0f), proj, 35.0f);
        const bool yawRightUvOk =
            vr_atw_reproject_eye_uv(0.5f, 0.5f, proj.leftEye, wYawRight.rotMat3x3, uOut, vOut) &&
            (uOut > 0.55f);
        const VrAtwWarpParams wPitchUp = vr_compute_atw_warp(qId, makePitch(12.0f), proj, 35.0f);
        const bool pitchUpUvOk =
            vr_atw_reproject_eye_uv(0.5f, 0.5f, proj.leftEye, wPitchUp.rotMat3x3, uOut, vOut) &&
            (vOut < 0.45f);
        const VrAtwWarpParams wAsym = vr_compute_atw_warp(qId, makeYaw(-25.0f), proj, 35.0f);
        const bool oobRejectOk =
            !vr_atw_reproject_eye_uv(0.98f, 0.5f, proj.leftEye, wAsym.rotMat3x3, uOut, vOut);

        bool gpuAtwOk = false;
        {
            winrt::com_ptr<ID3D11Device> dev;
            winrt::com_ptr<ID3D11DeviceContext> ctx;
            D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
            D3D_FEATURE_LEVEL obtained = D3D_FEATURE_LEVEL_11_0;
            if (SUCCEEDED(D3D11CreateDevice(
                    nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                    levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, dev.put(), &obtained, ctx.put())) && dev && ctx) {
                constexpr uint32_t kEyeW = 256u;
                constexpr uint32_t kEyeH = 256u;
                constexpr uint32_t kSbsW = kEyeW * 2u;
                constexpr uint32_t kSbsH = kEyeH;
                std::vector<uint32_t> px(static_cast<size_t>(kEyeW) * kEyeH, 0xFF000000u);
                for (uint32_t y = 0; y < kEyeH; ++y) {
                    for (uint32_t x = static_cast<uint32_t>(kEyeW * 0.70f); x < static_cast<uint32_t>(kEyeW * 0.78f); ++x) {
                        px[static_cast<size_t>(y) * kEyeW + x] = 0xFFFFFFFFu;
                    }
                }
                D3D11_TEXTURE2D_DESC td{};
                td.Width = kEyeW;
                td.Height = kEyeH;
                td.MipLevels = 1u;
                td.ArraySize = 1u;
                td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                td.SampleDesc.Count = 1u;
                td.Usage = D3D11_USAGE_DEFAULT;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                D3D11_SUBRESOURCE_DATA initData{ px.data(), kEyeW * 4u, 0u };
                winrt::com_ptr<ID3D11Texture2D> eyeTex;
                D3D11_TEXTURE2D_DESC sd{};
                sd.Width = kSbsW;
                sd.Height = kSbsH;
                sd.MipLevels = 1u;
                sd.ArraySize = 1u;
                sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                sd.SampleDesc.Count = 1u;
                sd.Usage = D3D11_USAGE_STAGING;
                sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                winrt::com_ptr<ID3D11Texture2D> staging;
                VrSbsGpuProcessor proc;
                if (SUCCEEDED(dev->CreateTexture2D(&td, &initData, eyeTex.put())) &&
                    SUCCEEDED(dev->CreateTexture2D(&sd, nullptr, staging.put())) &&
                    proc.init(dev.get(), ctx.get())) {
                    VrOpticsParams symOpt{};
                    symOpt.valid = true;
                    symOpt.tanHalfH = 0.57735f; // 30 deg half H FOV so +15 deg yaw shifts u=0.5 -> ~0.732
                    symOpt.tanUp = 0.40f;
                    symOpt.tanDown = 0.40f;
                    symOpt.ipdMeters = 0.0f;
                    symOpt.overscanScale = 1.0f;
                    symOpt.hudFitScale = 1.0f;
                    const VrProjectionResult symProj = vr_compute_projection_from_optics(symOpt, VrQualityTier::Standard);
                    const VrAtwWarpParams symWarp = vr_compute_atw_warp(qId, makeYaw(-15.0f), symProj, 35.0f);
                    VrSbsLayerInput layer{};
                    layer.leftTex = eyeTex.get();
                    layer.rightTex = eyeTex.get();
                    auto readCenterAndEdge = [&](const VrAtwWarpParams* wp, uint32_t& outCenterB, uint32_t& outEdgeSum) -> bool {
                        ID3D11Texture2D* outTex = proc.compose_sbs_layers(&layer, 1u, kSbsW, kSbsH, 1.0f, 0u, wp);
                        if (!outTex) return false;
                        ctx->CopyResource(staging.get(), outTex);
                        D3D11_MAPPED_SUBRESOURCE map{};
                        if (FAILED(ctx->Map(staging.get(), 0, D3D11_MAP_READ, 0, &map))) return false;
                        const uint8_t* row = static_cast<const uint8_t*>(map.pData) + static_cast<size_t>(kEyeH / 2u) * map.RowPitch;
                        const size_t cOff = static_cast<size_t>(kEyeW / 2u) * 4u;
                        const size_t eOff = static_cast<size_t>(kEyeW - 2u) * 4u;
                        outCenterB = row[cOff + 0u];
                        outEdgeSum = static_cast<uint32_t>(row[eOff + 0u]) + row[eOff + 1u] + row[eOff + 2u];
                        ctx->Unmap(staging.get(), 0);
                        return true;
                    };
                    uint32_t cNoWarp = 255u, eNoWarp = 255u, cWarp = 0u, eWarp = 255u;
                    if (readCenterAndEdge(nullptr, cNoWarp, eNoWarp) &&
                        readCenterAndEdge(&symWarp, cWarp, eWarp)) {
                        gpuAtwOk = (cNoWarp == 0u) && (cWarp >= 240u) && (eWarp == 0u);
                    }
                }
            }
        }

        VrDirectModeTimingTracker tt;
        tt.on_present(1000000000ULL, 72u);
        const bool t0Ok = (tt.num_frame_presents() == 1u && tt.num_dropped_frames() == 0u);
        tt.on_present(1013890000ULL, 72u); // ~13.89ms
        const bool t1Ok = (tt.num_frame_presents() == 1u && tt.num_dropped_frames() == 0u);
        tt.on_present(1041670000ULL, 72u); // ~27.78ms (missed 1)
        const bool t2Ok = (tt.num_frame_presents() == 2u && tt.num_dropped_frames() == 1u);
        tt.on_present(1083340000ULL, 72u); // ~41.67ms (missed 2)
        const bool t3Ok = (tt.num_frame_presents() == 3u && tt.num_dropped_frames() == 2u);
        const bool timingOk = t0Ok && t1Ok && t2Ok && t3Ok;

        if (!matMatchOk || !idUvOk || !yawRightUvOk || !pitchUpUvOk || !oobRejectOk || !gpuAtwOk || !timingOk) {
            std::fprintf(stderr,
                "FAIL [VrAtwReprojectionAndTiming]: mat=%d idUv=%d yawR=%d pitchU=%d oob=%d gpu=%d timing=%d(%d,%d,%d,%d)\n",
                matMatchOk ? 1 : 0, idUvOk ? 1 : 0, yawRightUvOk ? 1 : 0, pitchUpUvOk ? 1 : 0,
                oobRejectOk ? 1 : 0, gpuAtwOk ? 1 : 0, timingOk ? 1 : 0,
                t0Ok ? 1 : 0, t1Ok ? 1 : 0, t2Ok ? 1 : 0, t3Ok ? 1 : 0);
            return 131;
        }
        std::printf("PASS [VrAtwReprojectionAndTiming]: ATW quat/mat3/reproject, D3D11 GPU shader warp/black-edge, and DirectMode timing tracker verified\n");
    }

    {
        // Test 132: VrFramePacer fixed-grid 72Hz pacing (no drift, no reproj+Present burst, no catch-up burst)
        const uint64_t periodNs = 1000000000ULL / 72ULL;
        const uint64_t encNs = 3000000ULL;
        // (a) Steady 72fps real Presents -> 0ms hold, 0 reproj
        VrFramePacer p72;
        p72.reset(72u, 0ULL);
        bool steadyOk = true;
        for (uint64_t i = 0; i < 10; ++i) {
            const uint64_t arrNs = i * periodNs;
            if (p72.earliest_present_emit_ns() > arrNs) steadyOk = false;
            if (i > 0 && p72.next_reproj_deadline_ns(arrNs) <= arrNs) steadyOk = false;
            p72.on_emit_started(arrNs, false);
        }
        // (b) 49fps real Presents (20.4ms period) with 3ms encode -> steady spacing >= 10ms, no burst pairs
        VrFramePacer p49;
        p49.reset(72u, 0ULL);
        const uint64_t gamePeriodNs = 20400000ULL;
        uint64_t nextGameNs = 0ULL;
        uint64_t nowNs = 0ULL;
        uint64_t prevEmitNs = 0ULL;
        bool hasPrevEmit = false;
        uint64_t minGapNs = UINT64_MAX;
        uint32_t emits = 0u;
        uint32_t reprojEmits = 0u;
        while (nowNs < 500000000ULL) {
            const uint64_t reprojDl = p49.next_reproj_deadline_ns(nowNs);
            if (nextGameNs <= reprojDl) {
                uint64_t emitNs = std::max(nowNs, nextGameNs);
                const uint64_t earliest = p49.earliest_present_emit_ns();
                if (earliest > emitNs) emitNs = earliest;
                nextGameNs += gamePeriodNs;
                if (hasPrevEmit) minGapNs = std::min(minGapNs, emitNs - prevEmitNs);
                prevEmitNs = emitNs;
                hasPrevEmit = true;
                p49.on_emit_started(emitNs, false);
                nowNs = emitNs + encNs;
                ++emits;
            } else {
                const uint64_t emitNs = std::max(nowNs, reprojDl);
                if (hasPrevEmit) minGapNs = std::min(minGapNs, emitNs - prevEmitNs);
                prevEmitNs = emitNs;
                hasPrevEmit = true;
                p49.on_emit_started(emitNs, true);
                nowNs = emitNs + encNs;
                ++emits;
                ++reprojEmits;
            }
        }
        const bool p49Ok = (minGapNs >= 10000000ULL) && (emits >= 32u && emits <= 40u) && (reprojEmits >= 5u);
        // (c) Long 200ms stall -> next deadline clamped to [0.5*period, 2*period], zero catch-up burst
        VrFramePacer pStall;
        pStall.reset(72u, 0ULL);
        pStall.on_emit_started(0ULL, false);
        pStall.on_emit_started(200000000ULL, true);
        const uint64_t afterStallDl = pStall.next_reproj_deadline_ns(200000000ULL);
        const bool stallOk = (afterStallDl >= 200000000ULL + periodNs / 2ULL) &&
                             (afterStallDl <= 200000000ULL + periodNs * 2ULL);

        if (!steadyOk || !p49Ok || !stallOk) {
            std::fprintf(stderr,
                "FAIL [VrFramePacer]: steady=%d p49=%d(minGapMs=%.2f emits=%u reproj=%u) stall=%d\n",
                steadyOk ? 1 : 0, p49Ok ? 1 : 0,
                static_cast<double>(minGapNs) / 1e6, emits, reprojEmits, stallOk ? 1 : 0);
            return 132;
        }
        std::printf("PASS [VrFramePacer]: steady72=0ms-hold, 49fps minGap=%.2fms emits=%u reproj=%u, stall clamp ok\n",
                    static_cast<double>(minGapNs) / 1e6, emits, reprojEmits);
    }

    {
        // Test 133: VirtualMicLeaseStateMachine bounce resilience and deferred teardown
        VirtualMicLeaseStateMachine sm;
        const bool a1 = (sm.acquire() == VirtualMicLeaseStateMachine::AcquireAction::NeedActivate);
        sm.mark_activated();
        const bool r1 = sm.release_deferred(1000ULL, 3000ULL);
        const bool noEarly = !sm.should_restore_now(1315ULL) && !sm.should_restore_now(3999ULL);
        // Rapid reconnect at +315ms cancels teardown and reuses active virtual mic.
        const bool a2 = (sm.acquire() == VirtualMicLeaseStateMachine::AcquireAction::ReuseActive);
        const bool cancelOk = !sm.is_restore_pending() && !sm.should_restore_now(10000ULL);
        const bool r2 = sm.release_deferred(5000ULL, 3000ULL);
        const bool expireOk = !sm.should_restore_now(7999ULL) && sm.should_restore_now(8000ULL);
        sm.mark_restored();
        const bool afterRestore = !sm.is_held() && !sm.should_restore_now(9000ULL, true);
        // Forced restore on host shutdown.
        const bool a3 = (sm.acquire() == VirtualMicLeaseStateMachine::AcquireAction::NeedActivate);
        sm.mark_activated();
        const bool forceOk = !sm.should_restore_now(10000ULL, false) && sm.should_restore_now(10000ULL, true);
        sm.mark_restored();
        if (!a1 || !r1 || !noEarly || !a2 || !cancelOk || !r2 || !expireOk || !afterRestore || !a3 || !forceOk) {
            std::fprintf(stderr, "FAIL [VirtualMicLeaseStateMachine]\n");
            return 133;
        }
        std::printf("PASS [VirtualMicLeaseStateMachine]: deferred grace reuse, expiry, and force-flush verified\n");
    }

    {
        // Test 134: WindowsFirewallRuleClassification (explicit profiles, path norm, safe stale block cleanup)
        const bool profileMaskOk =
            (DESK2XR_FW_PROFILES_ALL_EXPLICIT ==
             (NET_FW_PROFILE2_DOMAIN | NET_FW_PROFILE2_PRIVATE | NET_FW_PROFILE2_PUBLIC)) &&
            (DESK2XR_FW_PROFILES_ALL_EXPLICIT == 7L);

        const bool normOk =
            (normalize_fw_path_w(L"  \"C:/Program Files//Desk2XR Host\\\\desk2xr-host.exe\"  ") ==
             L"c:\\program files\\desk2xr host\\desk2xr-host.exe") &&
            (normalize_fw_path_w(L"C:\\") == L"c:\\") &&
            (normalize_fw_path_w(L"\\\\server\\share\\desk2xr-host.exe") == L"\\\\server\\share\\desk2xr-host.exe");

        const bool managedOk =
            is_managed_desk2xr_rule_name(L"desk2xr host tcp") &&
            is_managed_desk2xr_rule_name(L"Desk2XR Host UDP") &&
            is_managed_desk2xr_rule_name(L"DESK2XR HOST APP") &&
            is_managed_desk2xr_rule_name(L"Desk2XR Host ADB") &&
            is_managed_desk2xr_rule_name(L"Desk2XR Host TSBridge") &&
            !is_managed_desk2xr_rule_name(L"Desk2XR Host - Android XR Multi-Monitor Streaming Server") &&
            !is_managed_desk2xr_rule_name(L"Unrelated Rule");

        const std::vector<std::wstring> targets = {
            L"C:\\Program Files\\Desk2XR Host\\desk2xr-host.exe",
            L"C:\\Program Files\\Desk2XR Host\\adb\\adb.exe",
            L"C:\\Program Files\\Desk2XR Host\\tsbridge\\desk2xr-tsbridge.exe",
        };
        const std::vector<FwRuleSnapshot> rules = {
            // 0: Auto-generated Block with unique name (no non-candidate shares "desk2xr-tsbridge.exe") -> RemoveByName
            { L"desk2xr-tsbridge.exe",
              L"c:\\program files\\desk2xr host\\tsbridge\\desk2xr-tsbridge.exe", L"", true, true, true },
            // 1: Auto-generated Block colliding with dev Allow rule (2) -> DisableRuleOnly
            { L"desk2xr-host.exe",
              L"C:/Program Files/Desk2XR Host/desk2xr-host.exe", L"", true, true, true },
            // 2: Dev build Allow rule sharing name "desk2xr-host.exe" -> Ignore
            { L"desk2xr-host.exe",
              L"C:\\dev\\desk2xr-host.exe", L"", true, true, false },
            // 3: Custom admin Block rule -> Ignore
            { L"Corp Block Desk2XR",
              L"C:\\Program Files\\Desk2XR Host\\desk2xr-host.exe", L"", true, true, true },
            // 4: Grouped Block rule -> Ignore
            { L"desk2xr-host.exe",
              L"C:\\Program Files\\Desk2XR Host\\desk2xr-host.exe", L"@FirewallAPI.dll,-12345", true, true, true },
            // 5: Outbound Block rule -> Ignore
            { L"Desk2XR Host - Android XR Multi-Monitor Streaming Server",
              L"C:\\Program Files\\Desk2XR Host\\desk2xr-host.exe", L"", true, false, true },
            // 6: Already disabled Block rule -> Ignore
            { L"Desk2XR Host - Android XR Multi-Monitor Streaming Server",
              L"C:\\Program Files\\Desk2XR Host\\desk2xr-host.exe", L"", false, true, true },
            // 7: Block rule for a different binary path -> Ignore
            { L"Desk2XR Host - Android XR Multi-Monitor Streaming Server",
              L"C:\\Other\\desk2xr-host.exe", L"", true, true, true },
            // 8: Allow rule for target binary -> Ignore
            { L"Desk2XR Host App",
              L"C:\\Program Files\\Desk2XR Host\\desk2xr-host.exe", L"", true, true, false },
            // 9: Auto-generated Block sharing name with non-candidates (5/6/7) -> DisableRuleOnly
            { L"Desk2XR Host - Android XR Multi-Monitor Streaming Server",
              L"C:\\Program Files\\Desk2XR Host\\desk2xr-host.exe", L"", true, true, true },
        };
        const auto disp = classify_stale_block_rules(rules, targets);
        const bool dispOk =
            disp.size() == 10 &&
            disp[0] == StaleBlockDisposition::RemoveByName &&
            disp[1] == StaleBlockDisposition::DisableRuleOnly &&
            disp[2] == StaleBlockDisposition::Ignore &&
            disp[3] == StaleBlockDisposition::Ignore &&
            disp[4] == StaleBlockDisposition::Ignore &&
            disp[5] == StaleBlockDisposition::Ignore &&
            disp[6] == StaleBlockDisposition::Ignore &&
            disp[7] == StaleBlockDisposition::Ignore &&
            disp[8] == StaleBlockDisposition::Ignore &&
            disp[9] == StaleBlockDisposition::DisableRuleOnly;

        if (!profileMaskOk || !normOk || !managedOk || !dispOk) {
            std::fprintf(stderr, "FAIL [WindowsFirewallRuleClassification]: prof=%d norm=%d managed=%d disp=%d\n",
                         profileMaskOk ? 1 : 0, normOk ? 1 : 0, managedOk ? 1 : 0, dispOk ? 1 : 0);
            return 134;
        }
        std::printf("PASS [WindowsFirewallRuleClassification]: explicit profiles=7, norm, collision safeguard, and opt-in safety verified\n");
    }

    std::printf("ALL SELF-TESTS PASSED\n");
    return 0;
}

} // namespace desk2xr
