#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000006
#endif
#include <winsock2.h>
#include <windows.h>
#include <mmsystem.h>
#include <mfapi.h>
#include <winrt/base.h>

#include "sources.hpp"
#include "capture.hpp"
#include "encoder_nvenc.hpp"
#include "server.hpp"
#include "thumbnail.hpp"
#include "qr_encode.hpp"
#include "gui_win.hpp"
#include "sys_bridge_win.hpp"
#include "qos_win.hpp"
#include "logger_win.hpp"

#include <chrono>
#include <cctype>
#include <cstdio>
#include <string>
#include <thread>

namespace {

desk2xr::Desk2XRHostServer* g_server = nullptr;

BOOL WINAPI console_ctrl_handler(DWORD ctrlType) {
    DESK2XR_LOG_INFO("[power] console_ctrl_handler ctrlType=%lu", static_cast<unsigned long>(ctrlType));
    if (g_server) {
        if (ctrlType == CTRL_SHUTDOWN_EVENT || ctrlType == CTRL_LOGOFF_EVENT) {
            g_server->notify_system_session_ending(false, true);
        }
        g_server->stop();
    }
    return TRUE;
}

int run_self_test() {
    using namespace desk2xr;
    std::printf("=== Desk2XR Host Self-Test ===\n");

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
        double totalMs = 0.0;
        for (int i = 0; i < 20; ++i) {
            cap.copy_latest_frame(d3d.device.get(), d3d.context.get(), tex, w, h, seq);
            auto t0 = std::chrono::steady_clock::now();
            EncodedFrame ef;
            if (enc.encode_bgra(tex.get(), w, h, static_cast<uint64_t>(i) * 16666ULL, ef)) {
                double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                totalMs += ms;
                totalFrames++;
                if (ef.is_keyframe) keyCount++;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }

        std::printf("PASS [%s]: %ux%u -> enc %ux%u | codec=%s | encoder=%s | hw=%s | frames=%d/20 | keyframes=%d | avg=%.2f ms/frame\n",
                    label, w, h, enc.enc_width(), enc.enc_height(),
                    enc.is_av1() ? "AV1" : (enc.is_10bit() ? "HEVC10" : (enc.is_hevc() ? "HEVC" : "H264")),
                    enc.encoder_name().c_str(),
                    enc.is_hardware() ? "true" : "false",
                    totalFrames, keyCount, totalFrames > 0 ? totalMs / totalFrames : 0.0);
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
        std::string lowerEnc = detail::ascii_lower_copy(av1Probe.encoder_name());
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
        auto checkNoOverlapAndConnected = [](const std::vector<SolvedMonitorRect>& v) -> bool {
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

        // Case 1: Vertical stack (VIRTUAL1 above DISPLAY1)
        std::vector<SolvedMonitorRect> c1 = {
            {"DISPLAY1", "", 0, 0, 1920, 1080, true, false},
            {"VIRTUAL1", "", 0, -1080, 1920, 1080, false, true},
        };
        auto r1 = solve_connected_monitor_layout(c1);
        if (!checkNoOverlapAndConnected(r1) ||
            findId(r1, "DISPLAY1")->x != 0 || findId(r1, "DISPLAY1")->y != 0 ||
            findId(r1, "VIRTUAL1")->x != 0 || findId(r1, "VIRTUAL1")->y != -1080) {
            std::fprintf(stderr, "FAIL [layout]: Case 1 vertical stack failed\n");
            return 7;
        }

        // Case 2: 2x2 grid
        std::vector<SolvedMonitorRect> c2 = {
            {"DISPLAY1", "", 0, 0, 1920, 1080, true, false},
            {"VIRTUAL1", "", 1920, 0, 1920, 1080, false, true},
            {"VIRTUAL2", "", 0, 1080, 1920, 1080, false, true},
            {"VIRTUAL3", "", 1920, 1080, 1920, 1080, false, true},
        };
        auto r2 = solve_connected_monitor_layout(c2);
        if (!checkNoOverlapAndConnected(r2) ||
            findId(r2, "VIRTUAL3")->x != 1920 || findId(r2, "VIRTUAL3")->y != 1080) {
            std::fprintf(stderr, "FAIL [layout]: Case 2 2x2 grid failed\n");
            return 7;
        }

        // Case 3: Pull middle monitor [3] out of 1-2-3-4 row -> [4] compacts to (3840, 0)
        std::vector<SolvedMonitorRect> c3 = {
            {"DISPLAY1", "", 0, 0, 1920, 1080, true, false},
            {"VIRTUAL1", "", 1920, 0, 1920, 1080, false, true},
            {"VIRTUAL2", "", 0, -1080, 1920, 1080, false, true},
            {"VIRTUAL3", "", 5760, 0, 1920, 1080, false, true},
        };
        auto r3 = solve_connected_monitor_layout(c3);
        if (!checkNoOverlapAndConnected(r3) ||
            findId(r3, "VIRTUAL3")->x != 3840 || findId(r3, "VIRTUAL3")->y != 0) {
            std::fprintf(stderr, "FAIL [layout]: Case 3 gap compaction failed (VIRTUAL3=%d,%d)\n",
                         findId(r3, "VIRTUAL3")->x, findId(r3, "VIRTUAL3")->y);
            return 7;
        }

        // Case 4: Move primary [1] to right of [2] -> primary normalizes to (0,0), [2] becomes (-1920,0)
        std::vector<SolvedMonitorRect> c4 = {
            {"DISPLAY1", "", 3840, 0, 1920, 1080, true, false},
            {"VIRTUAL1", "", 1920, 0, 1920, 1080, false, true},
        };
        auto r4 = solve_connected_monitor_layout(c4);
        if (!checkNoOverlapAndConnected(r4) ||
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

    // KDK1 keyboard bridge protocol & cross-monitor projection self-tests
    {
        if (!test_kdk_protocol_roundtrip() || !test_vk_to_hid_mapping() || !test_cross_monitor_mouse_projection()) {
            std::fprintf(stderr, "FAIL [kb_bridge]: KDK1/UHID/mouse-projection self-test failed\n");
            return 9;
        }
        std::printf("PASS [kb_bridge]: KDK1 & UHID HID mapping verified\n");
    }

    if (!desk2xr::UhidAdbBridge::run_self_tests()) {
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
        // Portrait drag at Standard FHD tier (~2.07M px) -> must pick 1080x1920, NOT 1440x2560
        if (!DisplayTopologyManager::pick_best_aspect_mode(modes, 9.0 / 16.0, 1920LL * 1080LL, 72, picked) ||
            picked.width != 1080 || picked.height != 1920) {
            std::fprintf(stderr, "FAIL [aspect]: portrait standard tier picked %dx%d\n", picked.width, picked.height);
            return 10;
        }
        // Ultrawide drag at QHD tier (~3.68M px) -> must pick 3440x1440 (43:18)
        if (!DisplayTopologyManager::pick_best_aspect_mode(modes, 43.0 / 18.0, 2560LL * 1440LL, 72, picked) ||
            picked.width != 3440 || picked.height != 1440) {
            std::fprintf(stderr, "FAIL [aspect]: ultrawide QHD tier picked %dx%d\n", picked.width, picked.height);
            return 10;
        }
        // 32:9 Super-Ultrawide drag: FHD tier -> 2560x720, QHD tier -> 3840x1080, Max tier -> 4096x1152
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

    if (!desk2xr::test_ccd_timing_guard_self_test()) {
        std::fprintf(stderr, "FAIL [ccd_timing_guard]: degraded refresh detector self-test failed\n");
        return 10;
    }
    std::printf("PASS [ccd_timing_guard]: degraded refresh detector verified\n");

    if (!desk2xr::test_jis_shift_and_toggle_guard_self_test()) {
        std::fprintf(stderr, "FAIL [jis_shift_guard]: JIS Kana Shift & toggle normalization self-test failed\n");
        return 10;
    }
    std::printf("PASS [jis_shift_guard]: JIS Kana Shift & toggle normalization verified\n");

    // SysBridge letterbox + reverse coordinate mapping self-test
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

    if (!desk2xr::test_audio_loopback_init()) {
        std::fprintf(stderr, "FAIL [audio]: process loopback init failed\n");
        return 13;
    }
    std::printf("PASS [audio]: process loopback 48kHz stereo capture verified\n");

    if (!desk2xr::test_updater_self_tests()) {
        std::fprintf(stderr, "FAIL [updater]: semver/SHA-256/JSON parser self-test failed\n");
        return 14;
    }
    std::printf("PASS [updater]: semver, SHA-256, and GitHub release JSON parser verified\n");

    if (!desk2xr::test_logger_self_test()) {
        std::fprintf(stderr, "FAIL [logger]: logger arch detection / rotation self-test failed\n");
        return 15;
    }
    std::printf("PASS [logger]: host diagnostic logger verified (%s)\n",
                desk2xr::HostLogger::detect_arch_summary().c_str());

    {
        uint32_t sw = 0, sh = 0;
        desk2xr::compute_scaled_encode_size(3840, 2160, 2560, sw, sh);
        if (sw != 2560 || sh != 1440) {
            std::fprintf(stderr, "FAIL [scale]: 3840x2160@2560 -> %ux%u\n", sw, sh);
            return 16;
        }
        desk2xr::compute_scaled_encode_size(1440, 2560, 2560, sw, sh);
        if (sw != 1440 || sh != 2560) {
            std::fprintf(stderr, "FAIL [scale]: 1440x2560@2560 -> %ux%u\n", sw, sh);
            return 16;
        }
        desk2xr::compute_scaled_encode_size(2196, 1464, 2560, sw, sh);
        if (sw != 2196 || sh != 1464) {
            std::fprintf(stderr, "FAIL [scale]: 2196x1464@2560 -> %ux%u\n", sw, sh);
            return 16;
        }
        desk2xr::compute_scaled_encode_size(4096, 1152, 2560, sw, sh);
        if (sw != 4096 || sh != 1152) {
            std::fprintf(stderr, "FAIL [scale]: 4096x1152@2560 -> %ux%u\n", sw, sh);
            return 16;
        }
        desk2xr::compute_scaled_encode_size(3840, 1080, 2560, sw, sh);
        if (sw != 3840 || sh != 1080) {
            std::fprintf(stderr, "FAIL [scale]: 3840x1080@2560 -> %ux%u\n", sw, sh);
            return 16;
        }
        desk2xr::compute_scaled_encode_size(3440, 1440, 2560, sw, sh);
        if (sw != 3440 || sh != 1440) {
            std::fprintf(stderr, "FAIL [scale]: 3440x1440@2560 -> %ux%u\n", sw, sh);
            return 16;
        }
        desk2xr::compute_scaled_encode_size(5120, 1440, 2560, sw, sh);
        if (sw != 4096 || sh != 1152) {
            std::fprintf(stderr, "FAIL [scale]: 5120x1440@2560 -> %ux%u\n", sw, sh);
            return 16;
        }
        desk2xr::compute_scaled_encode_size(3840, 2160, 4096, sw, sh);
        if (sw != 3840 || sh != 2160) {
            std::fprintf(stderr, "FAIL [scale]: 3840x2160@4096 -> %ux%u\n", sw, sh);
            return 16;
        }
        desk2xr::compute_scaled_encode_size(3840, 2400, 4096, sw, sh);
        if (sw != 3840 || sh != 2400) {
            std::fprintf(stderr, "FAIL [scale]: 3840x2400@4096 -> %ux%u\n", sw, sh);
            return 16;
        }
        desk2xr::compute_scaled_encode_size(4096, 1728, 4096, sw, sh);
        if (sw != 4096 || sh != 1728) {
            std::fprintf(stderr, "FAIL [scale]: 4096x1728@4096 -> %ux%u\n", sw, sh);
            return 16;
        }
        desk2xr::compute_scaled_encode_size(5120, 1440, 4096, sw, sh);
        if (sw != 4096 || sh != 1152) {
            std::fprintf(stderr, "FAIL [scale]: 5120x1440@4096 -> %ux%u\n", sw, sh);
            return 16;
        }
        desk2xr::compute_scaled_encode_size(1921, 1081, 0, sw, sh);
        if ((sw & 1u) != 0 || (sh & 1u) != 0) {
            std::fprintf(stderr, "FAIL [scale]: odd align %ux%u\n", sw, sh);
            return 16;
        }
        if (sizeof(desk2xr::KuiPacket) != 32) {
            std::fprintf(stderr, "FAIL [udp_input]: KuiPacket size %zu\n", sizeof(desk2xr::KuiPacket));
            return 16;
        }
        std::printf("PASS [scale+udp_input]: max_edge downscaling & KUI1 packet verified\n");
    }

    if (!desk2xr::test_clipboard_png_dib_roundtrip()) {
        std::fprintf(stderr, "FAIL [clipboard]: PNG <-> 32-bit DIB roundtrip or SHA-256 failed\n");
        return 17;
    }
    std::printf("PASS [clipboard]: PNG <-> 32-bit DIB roundtrip & SHA-256 verified\n");

    if (!desk2xr::test_touch_cursor_visibility()) {
        std::fprintf(stderr, "FAIL [cursor_vis]: TouchCursorVisibility self-test failed\n");
        return 18;
    }
    std::printf("PASS [TouchCursorVisibility]: touch cursor suppression verified\n");

    // AES-256-GCM input packet encryption + replay/tamper rejection + deterministic vector test
    {
        std::array<uint8_t, 32> key{};
        if (!desk2xr::derive_input_aes256_key("test-token-123", "00112233445566778899aabbccddeeff", key)) {
            std::fprintf(stderr, "FAIL [InputCrypto]: derive_input_aes256_key failed\n");
            return 19;
        }
        desk2xr::InputAesGcmCipher tcpEnc, tcpDec, udpEnc, udpDec;
        if (!tcpEnc.init(key) || !tcpDec.init(key) || !udpEnc.init(key) || !udpDec.init(key)) {
            std::fprintf(stderr, "FAIL [InputCrypto]: cipher init failed\n");
            return 19;
        }
        uint8_t plain[12]{};
        uint16_t cmd = desk2xr::KDI_CMD_MOUSE_DOWN;
        int16_t btn = 1;
        float nx = 0.25f, ny = 0.75f;
        std::memcpy(plain + 0, &cmd, 2);
        std::memcpy(plain + 2, &btn, 2);
        std::memcpy(plain + 4, &nx, 4);
        std::memcpy(plain + 8, &ny, 4);

        desk2xr::KdePacket kde{};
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
        desk2xr::KdePacket tampered = kde;
        tampered.seq = 2;
        tampered.ciphertext[0] ^= 0x55;
        if (tcpDec.decrypt_kde(tampered, decPlain)) {
            std::fprintf(stderr, "FAIL [InputCrypto]: KDE1 tamper accepted\n");
            return 19;
        }

        desk2xr::KuePacket kue{};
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
        if (!desk2xr::constant_time_equals("abcdef", "abcdef") ||
            desk2xr::constant_time_equals("abcdef", "abcdeg") ||
            desk2xr::constant_time_equals("abc", "abcd")) {
            std::fprintf(stderr, "FAIL [PairGuard]: constant_time_equals failed\n");
            return 19;
        }
        std::printf("PASS [InputCrypto]: KDE1 (%zuB) + KUE1 (%zuB) AES-256-GCM + replay/tamper/const-time verified | vec_kde_ct=%02x%02x%02x%02x\n",
                    sizeof(desk2xr::KdePacket), sizeof(desk2xr::KuePacket),
                    kde.ciphertext[0], kde.ciphertext[1], kde.tag[0], kde.tag[1]);

        // v2 HKDF channel separation + KDE2/KUE2 + 1024-bit UDP replay window
        std::array<uint8_t, 32> v2KeyFb{}, v2KeyIn{};
        if (!desk2xr::derive_v2_channel_aes256_key("test_token_123", "000102030405060708090a0b0c0d0e0f",
                                                   desk2xr::D2X_DIR_C2H, desk2xr::D2X_CHAN_FEEDBACK, v2KeyFb) ||
            !desk2xr::derive_v2_channel_aes256_key("test_token_123", "000102030405060708090a0b0c0d0e0f",
                                                   desk2xr::D2X_DIR_C2H, desk2xr::D2X_CHAN_INPUT, v2KeyIn) ||
            v2KeyFb == v2KeyIn) {
            std::fprintf(stderr, "FAIL [InputCryptoV2]: HKDF channel key separation failed\n");
            return 19;
        }
        desk2xr::V2SessionCiphers v2Enc, v2Dec;
        if (!v2Enc.init("test_token_123", "000102030405060708090a0b0c0d0e0f", desk2xr::D2X_DIR_C2H) ||
            !v2Dec.init("test_token_123", "000102030405060708090a0b0c0d0e0f", desk2xr::D2X_DIR_C2H)) {
            std::fprintf(stderr, "FAIL [InputCryptoV2]: V2SessionCiphers init failed\n");
            return 19;
        }
        desk2xr::D2xFeedbackPayload fbIn{ 42u, 150000u, 30u, 220u, -1500, 1u, 0u, 120u };
        std::vector<uint8_t> kde2Frame, kue2Frame, decOut;
        auto* encFb = v2Enc.channel(desk2xr::D2X_CHAN_FEEDBACK);
        auto* decFb = v2Dec.channel(desk2xr::D2X_CHAN_FEEDBACK);
        if (!encFb || !decFb ||
            !encFb->encrypt_kde2(desk2xr::D2X_TYPE_FEEDBACK_METRICS, 0, 1,
                                 reinterpret_cast<const uint8_t*>(&fbIn), sizeof(fbIn), kde2Frame)) {
            std::fprintf(stderr, "FAIL [InputCryptoV2]: encrypt_kde2 failed\n");
            return 19;
        }
        desk2xr::Kde2Header k2h{};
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
            if (!encFb->encrypt_kue2(0x9988776655443322ULL, desk2xr::D2X_TYPE_FEEDBACK_METRICS, 0,
                                     seq, reinterpret_cast<const uint8_t*>(&fbIn), sizeof(fbIn), kue2Frame)) {
                return false;
            }
            desk2xr::Kue2Header u2h{};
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
        desk2xr::DeckModifierController deck([&](uint16_t vk, bool down) {
            events.emplace_back(vk, down);
        });
        auto t0 = std::chrono::steady_clock::now();
        // 1-shot Ctrl latch auto-releases after input completion
        deck.apply_state(desk2xr::D2X_MOD_CTRL, 0, t0);
        deck.on_user_input_completed();
        if (deck.held_mask() != 0 || events.size() != 2 ||
            events[0] != std::make_pair<uint16_t, bool>(VK_LCONTROL, true) ||
            events[1] != std::make_pair<uint16_t, bool>(VK_LCONTROL, false)) {
            std::fprintf(stderr, "FAIL [QuickDeckWatchdog]: 1-shot latch release failed\n");
            return 20;
        }
        // Sticky-locked Shift survives input completion, then releases cleanly after 2.5s timeout
        events.clear();
        deck.apply_state(desk2xr::D2X_MOD_SHIFT, desk2xr::D2X_MOD_SHIFT, t0);
        deck.on_user_input_completed();
        if (deck.held_mask() != desk2xr::D2X_MOD_SHIFT) {
            std::fprintf(stderr, "FAIL [QuickDeckWatchdog]: sticky lock dropped early\n");
            return 20;
        }
        deck.tick_watchdog(t0 + std::chrono::milliseconds(2000));
        if (deck.held_mask() != desk2xr::D2X_MOD_SHIFT) {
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
        // Alt+Tab session auto-releases Alt after 2.4s timeout
        events.clear();
        deck.execute_action(desk2xr::D2X_ACT_ALT_TAB_STEP, 0, 0, t0);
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

    // WinlogonCapturer DXGI OutputDuplication + non-black WAIT_TIMEOUT cache verification
    {
        int w = 0, h = 0;
        bool nonBlack = false;
        bool timeoutCachedOk = false;
        long hr = 0;
        bool ok = desk2xr::test_winlogon_capturer_dxgi_once(w, h, nonBlack, timeoutCachedOk, hr);
        if (!ok) {
            std::fprintf(stderr, "FAIL [WinlogonDXGI]: w=%d h=%d nonBlack=%d timeoutCachedOk=%d hr=0x%08lX\n",
                         w, h, nonBlack ? 1 : 0, timeoutCachedOk ? 1 : 0, hr);
            return 20;
        }
        std::printf("PASS [WinlogonDXGI]: DXGI captured %dx%d nonBlack=true timeoutCached=true\n", w, h);
    }

    if (!desk2xr::test_d2xf_bundle_and_security_self_test()) {
        std::fprintf(stderr, "FAIL [D2XF]: file clipboard bundle roundtrip or security guard failed\n");
        return 23;
    }
    std::printf("PASS [D2XF]: file clipboard D2XF staging roundtrip & path-traversal guards verified\n");

    if (!desk2xr::test_blackout_cursor_and_band_self_test(d3d.device.get(), d3d.context.get())) {
        std::fprintf(stderr, "FAIL [blackout]: GPU cursor composition or Band-16 WDA_EXCLUDEFROMCAPTURE failed\n");
        return 24;
    }
    std::printf("PASS [blackout]: dual-bg alpha/XOR cursor GPU composition & Band-16 WDA_EXCLUDEFROMCAPTURE verified\n");

    {
        auto xmlPaths = desk2xr::collect_vdd_settings_xml_paths();
        if (desk2xr::gdi_display_has_landscape_mode(L"\\\\.\\DISPLAY99", 99999, 99999)) {
            std::fprintf(stderr, "FAIL [vdd-xml]: bogus display returned true\n");
            return 25;
        }
        std::printf("PASS [vdd-xml]: xml_paths=%zu gdi_mode_guard verified\n", xmlPaths.size());
    }

    {
        std::wstring hidCap = desk2xr::find_hidden_mmdevice_endpoint_id(eCapture, L"Steam Streaming Microphone");
        std::wstring hidRen = desk2xr::find_hidden_mmdevice_endpoint_id(eRender, L"Steam Streaming Microphone");
        std::printf("PASS [audio-hidden]: hidden Steam mic probe cap=%s ren=%s\n",
                    hidCap.empty() ? "none" : "found",
                    hidRen.empty() ? "none" : "found");
    }

    if (!desk2xr::test_phase3_ost_shader_and_av1_self_test()) {
        std::fprintf(stderr, "FAIL [OstShader+AV1Parser]: GPU shader or AV1 OBU parser self-test failed\n");
        return 26;
    }

    if (!desk2xr::test_gamepad_watchdog_and_vigem_self_test()) {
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

        // Low-RTT Tailscale session must keep TIER_TAILSCALE_DIRECT (2) and <=45Mbps cap
        SocketTcpSnapshot tsLowRtt{ true, 4000u, 3500u, 65536u, 10u };
        tsAbr.evaluate_bitrate(simNow, tsLowRtt, 2.0, true, 50000000u, outBr);
        if (tsAbr.current_tier() != StreamAbrController::TIER_TAILSCALE_DIRECT || tsAbr.current_bitrate() > 45000000u) {
            std::fprintf(stderr, "FAIL [TailscaleABR]: low-RTT Tailscale tier/cap mismatch (tier=%u br=%u)\n",
                         tsAbr.current_tier(), tsAbr.current_bitrate());
            return 29;
        }

        // High RTT escalation to TIER_WAN_RELAY (3) clamping to <=18Mbps, then recovery back to Tailscale Direct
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

        // Pre-encode BDP gating checks
        SocketTcpSnapshot bloatedTcp{ true, 10000u, 10000u, 2000000u, 10u };
        SocketTcpSnapshot clearTcp{ true, 10000u, 10000u, 32768u, 10u };
        if (!tsAbr.should_gate_pre_encode(bloatedTcp, false) ||
            tsAbr.should_gate_pre_encode(bloatedTcp, true) ||
            tsAbr.should_gate_pre_encode(clearTcp, false)) {
            std::fprintf(stderr, "FAIL [TailscaleABR]: pre-encode BDP gating check failed\n");
            return 32;
        }

        // Congestion cut & full recovery back to 50Mbps user ceiling (verifying fix for >25Mbps plateau bug)
        StreamAbrController lanAbr(false, 50000000u, 50000000u, StreamAbrController::TIER_LAN, false);
        SocketTcpSnapshot lanCleanTcp{ true, 3000u, 2500u, 32768u, 10u };
        D2xFeedbackPayload congFb{};
        congFb.interval_ms = 200u;
        congFb.rx_bytes_delta = 450000u; // ~18 Mbps observed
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
            return 38;
        }
        std::printf("PASS [TailscaleABR]: CGNAT detection, tier escalation, BDP gating, full 50Mbps AIMD recovery, and static-desktop guard verified\n");
    }

    std::printf("ALL SELF-TESTS PASSED\n");
    return 0;
}

std::string get_exe_dir() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring w(buf, n);
    size_t pos = w.find_last_of(L"\\/");
    if (pos != std::wstring::npos) w.resize(pos);
    return desk2xr::wide_to_utf8(w);
}

std::string get_writable_data_dir(const std::string& exeDir) {
    std::string localCfg = exeDir + "\\host_config.json";
    if (FILE* f = std::fopen(localCfg.c_str(), "r+b")) {
        std::fclose(f);
        return exeDir;
    }
    std::wstring dataDirW = desk2xr::get_local_appdata_install_dir();
    if (!dataDirW.empty()) {
        CreateDirectoryW(dataDirW.c_str(), nullptr);
        return desk2xr::wide_to_utf8(dataDirW);
    }
    return exeDir;
}

} // namespace

int main(int argc, char** argv) {
    SetDllDirectoryW(L"");
    AttachConsole(ATTACH_PARENT_PROCESS);
    timeBeginPeriod(1);
    desk2xr::harden_realtime_process_qos();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetConsoleOutputCP(CP_UTF8);

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--cursor-guard" && i + 1 < argc) {
            DWORD hostPid = static_cast<DWORD>(std::strtoul(argv[++i], nullptr, 10));
            int savedTrails = (i + 1 < argc) ? std::atoi(argv[++i]) : 0;
            int grc = desk2xr::run_cursor_guard(hostPid, savedTrails);
            timeEndPeriod(1);
            return grc;
        }
        if (arg == "--uiaccess-blackout" && i + 1 < argc) {
            DWORD hostPid = static_cast<DWORD>(std::strtoul(argv[++i], nullptr, 10));
            int brc = desk2xr::run_uiaccess_blackout_helper(hostPid);
            timeEndPeriod(1);
            return brc;
        }
    }

    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::fprintf(stderr, "WSAStartup failed\n");
        return 1;
    }
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    if (FAILED(MFStartup(MF_VERSION))) {
        std::fprintf(stderr, "MFStartup failed\n");
        return 1;
    }
    Gdiplus::GdiplusStartupInput gdiplusStartupInput;
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr);

    bool selfTest = false;
    bool restoreDisplays = false;
    bool installFlag = false;
    bool uninstallFlag = false;
    bool headlessFlag = false;
    bool minimizedFlag = false;
    bool showUiFlag = false;
    bool serviceFlag = false;
    bool systemAgentFlag = false;
    bool installServiceFlag = false;
    bool uninstallServiceFlag = false;
    bool openLogFlag = false;
    std::string pinOverride;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--self-test") {
            selfTest = true;
        } else if (arg == "--restore-displays") {
            restoreDisplays = true;
        } else if (arg == "--install") {
            installFlag = true;
        } else if (arg == "--uninstall") {
            uninstallFlag = true;
        } else if (arg == "--headless") {
            headlessFlag = true;
        } else if (arg == "--minimized") {
            minimizedFlag = true;
        } else if (arg == "--show-ui") {
            showUiFlag = true;
        } else if (arg == "--service") {
            serviceFlag = true;
        } else if (arg == "--system-agent") {
            systemAgentFlag = true;
        } else if (arg == "--install-service") {
            installServiceFlag = true;
        } else if (arg == "--uninstall-service") {
            uninstallServiceFlag = true;
        } else if (arg == "--open-log") {
            openLogFlag = true;
        } else if (arg == "--pin" && i + 1 < argc) {
            pinOverride = argv[++i];
        }
    }

    int rc = 0;
    if (serviceFlag) {
        desk2xr::HostLogger::instance().init(desk2xr::get_programdata_desk2xr_dir(), L"desk2xr-service");
        rc = desk2xr::run_system_service();
    } else if (systemAgentFlag) {
        desk2xr::HostLogger::instance().init(desk2xr::get_programdata_desk2xr_dir(), L"desk2xr-sysbridge");
        rc = desk2xr::run_system_agent();
    } else if (installServiceFlag) {
        bool ok = desk2xr::install_system_service();
        std::printf("Install service: %s\n", ok ? "OK" : "FAILED");
        rc = ok ? 0 : 1;
    } else if (uninstallServiceFlag) {
        bool ok = desk2xr::uninstall_system_service();
        std::printf("Uninstall service: %s\n", ok ? "OK" : "FAILED");
        rc = ok ? 0 : 1;
    } else if (installFlag) {
        std::wstring msg;
        bool ok = desk2xr::install_host_to_local_appdata(true, msg);
        std::printf("Install: %s\n", ok ? "OK" : "FAILED");
        rc = ok ? 0 : 1;
    } else if (uninstallFlag) {
        desk2xr::uninstall_host_from_local_appdata();
        std::printf("Uninstall: OK\n");
        rc = 0;
    } else if (restoreDisplays) {
        desk2xr::ensure_vdd_extra_resolutions_xml(true);
        std::string dataDir = get_writable_data_dir(get_exe_dir());
        desk2xr::DisplayTopologyManager mgr(dataDir, nullptr);
        std::string err;
        bool ok = mgr.set_ar_only_mode(false, 0, err);
        std::printf("Restore displays: %s (%s)\n", ok ? "OK" : "FAILED", err.c_str());
        rc = ok ? 0 : 1;
    } else if (openLogFlag) {
        std::string dataDir = get_writable_data_dir(get_exe_dir());
        desk2xr::HostLogger::instance().init(dataDir);
        std::wstring logPath = desk2xr::HostLogger::instance().log_path_w();
        std::wstring quoted = L"\"" + logPath + L"\"";
        ShellExecuteW(nullptr, L"open", L"notepad.exe", quoted.c_str(), nullptr, SW_SHOWNORMAL);
        rc = 0;
    } else if (selfTest) {
        rc = run_self_test();
    } else {
        HANDLE singletonMutex = CreateMutexW(nullptr, FALSE, L"Local\\Desk2XRHostSingleton");
        if (singletonMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
            if (!minimizedFlag && !headlessFlag) {
                HWND existing = FindWindowW(desk2xr::DESK2XR_GUI_WND_CLASS, nullptr);
                if (existing) {
                    PostMessageW(existing, desk2xr::WM_DESK2XR_SHOW_EXIST, 0, 0);
                }
            }
            std::printf("[desk2xr-host] Already running; exiting duplicate instance.\n");
            CloseHandle(singletonMutex);
            rc = 0;
        } else {
            desk2xr::BlackoutCursorManager::recover_stale_blank_on_boot();
            desk2xr::ClearTypeGrayscaleGuard::recover_stale_on_boot();
            std::atexit([]() {
                desk2xr::BlackoutCursorManager::instance().set_physical_blackout_active(false);
                desk2xr::BlackoutCursorManager::instance().set_blanked(false);
                desk2xr::ClearTypeGrayscaleGuard::recover_stale_on_boot();
            });
            desk2xr::ensure_vdd_extra_resolutions_xml(true);
            std::string dataDir = get_writable_data_dir(get_exe_dir());
            desk2xr::HostLogger::instance().init(dataDir);
            DESK2XR_LOG_INFO("============================================================");
            DESK2XR_LOG_INFO("[boot] Desk2XR Host v%s starting | %s",
                             desk2xr::DESK2XR_HOST_VERSION,
                             desk2xr::HostLogger::detect_arch_summary().c_str());
            DESK2XR_LOG_INFO("[boot] data_dir=%s | headless=%d | minimized=%d",
                             dataDir.c_str(), headlessFlag ? 1 : 0, minimizedFlag ? 1 : 0);
            {
                auto sh = desk2xr::query_system_service_health();
                DESK2XR_LOG_INFO("[boot] exe=%s | sys_service(installed=%d running=%d path_match=%d)",
                                 sh.current_exe_utf8.c_str(),
                                 sh.installed ? 1 : 0,
                                 sh.running ? 1 : 0,
                                 sh.binary_matches_current_exe ? 1 : 0);
                if (!sh.installed || !sh.running || !sh.binary_matches_current_exe) {
                    DESK2XR_LOG_WARN("[boot] sys_service mismatch or not running (service_bin=%s)",
                                     sh.service_bin_utf8.c_str());
                }
            }
            std::string cfgPath = dataDir + "\\host_config.json";
            desk2xr::HostConfig cfg = desk2xr::load_or_init_config(cfgPath, pinOverride);
            bool startMin = minimizedFlag && !showUiFlag && !cfg.paired_tokens.empty();
            desk2xr::Desk2XRHostServer srv(cfg, dataDir, 49152, 49153);
            g_server = &srv;
            SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
            if (headlessFlag) {
                if (!srv.run()) rc = 1;
            } else {
                desk2xr::Desk2XRHostGui gui(srv, startMin);
                rc = gui.run();
            }
            g_server = nullptr;
            if (singletonMutex) CloseHandle(singletonMutex);
        }
    }

    desk2xr::HostLogger::instance().shutdown();
    Gdiplus::GdiplusShutdown(gdiplusToken);
    MFShutdown();
    WSACleanup();
    timeEndPeriod(1);
    return rc;
}
