#include "self_test.hpp"
#include "clipboard_sync.hpp"
#include "config.hpp"
#include "fmp4_muxer.hpp"
#include "gamepad_uinput.hpp"
#include "input_crypto.hpp"
#include "kb_bridge.hpp"
#include "mcp_core.hpp"
#include "mutter_backend.hpp"
#include "updater.hpp"
#include "video_encoder.hpp"
#include "vk_keymap.hpp"
#include "wire_protocol.hpp"
#include "xr_media_hub_linux.hpp"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include <libavutil/opt.h>
}
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

namespace d2x {

int runSelfTest() {
    std::printf("[self-test] Desk2XR Linux Host v%s\n", DESK2XR_HOST_VERSION);

    // 1. Wire sizes (v1 + v2 + deck + gamepad)
    KdvHeader h1{KdvFlag::KEYFRAME | KdvFlag::HEVC, 1920, 1080, 123456, 4096};
    auto e1 = h1.encode();
    auto e2 = encodeKdv2Header(KdvFlag::KEYFRAME, 1920, 1080, 1, 1, 1, 100, 200, 4096);
    if (e1.size() != 24 || e2.size() != 36 || KdiPacket::BYTE_SIZE != 16 || KuiPacket::BYTE_SIZE != 32) {
        std::fprintf(stderr, "FAIL [wire]: header size mismatch (%zu / %zu)\n", e1.size(), e2.size());
        return 1;
    }
    D2xGamepadPayload gp{};
    gp.slot = 1;
    gp.active = 1;
    gp.buttons = 0x1005;
    gp.leftTrigger = 128;
    gp.rightTrigger = 255;
    gp.thumbLx = -12345;
    gp.thumbLy = 23456;
    auto gpEnc = gp.encode();
    auto gpDec = D2xGamepadPayload::parse(gpEnc.data(), gpEnc.size());
    if (!gpDec || gpDec->slot != 1 || gpDec->active != 1 || gpDec->buttons != 0x1005 ||
        gpDec->leftTrigger != 128 || gpDec->rightTrigger != 255 ||
        gpDec->thumbLx != -12345 || gpDec->thumbLy != 23456) {
        std::fprintf(stderr, "FAIL [wire]: D2xGamepadPayload roundtrip failed\n");
        return 1;
    }
    auto fbBytes = D2xGamepadFeedbackPayload{1, 0, 200, 50, 1}.encode();
    if (fbBytes.size() != 8 || fbBytes[2] != 200 || fbBytes[3] != 50) {
        std::fprintf(stderr, "FAIL [wire]: D2xGamepadFeedbackPayload encode failed\n");
        return 1;
    }
    std::printf("PASS [wire] KDV1=24B KDV2=36B KDI1=16B KUI1=32B Gamepad=16B/8B\n");

    // 2. VK / Numpad / JIS -> evdev mapping + reverse HID map
    if (MutterDisplayManager::mapWindowsVkToEvdev(0x41) != KEY_A ||
        MutterDisplayManager::mapWindowsVkToEvdev(0x0D) != KEY_ENTER ||
        MutterDisplayManager::mapWindowsVkToEvdev(0x5B) != KEY_LEFTMETA ||
        MutterDisplayManager::mapWindowsVkToEvdev(0x60) != KEY_KP0 ||
        MutterDisplayManager::mapWindowsVkToEvdev(0xE2) != KEY_RO ||
        MutterDisplayManager::mapWindowsVkToEvdev(0xDC, 0x7D) != KEY_YEN ||
        mapLinuxKeyToHidUsage(KEY_A) != 0x04 ||
        mapLinuxKeyToHidModifier(KEY_LEFTCTRL) != 0x01) {
        std::fprintf(stderr, "FAIL [input]: Windows VK / Numpad / JIS -> Linux evdev/HID mapping failed\n");
        return 1;
    }
    std::printf("PASS [input] Windows VK / Numpad / JIS -> evdev + HID keymap\n");

    // 3. HiDPI midpoint tie-break (150% among [1.0, 2.0, 3.0] -> 2.0x)
    double pickedScale = MutterDisplayManager::pickBestSupportedScale(150, {1.0, 2.0, 3.0});
    if (std::fabs(pickedScale - 2.0) > 1e-6) {
        std::fprintf(stderr, "FAIL [dpi]: pickBestSupportedScale(150, {1,2,3}) returned %.2f (expected 2.0)\n", pickedScale);
        return 1;
    }
    std::printf("PASS [dpi] pickBestSupportedScale(150, {1,2,3}) -> %.1fx\n", pickedScale);

    // 4. Semver comparison for GitHub updater
    if (!HostUpdater::isNewerSemver("v0.3.20", "0.3.19") ||
        !HostUpdater::isNewerSemver("1.0.0", "0.99.99") ||
        HostUpdater::isNewerSemver("0.3.19", "0.3.19") ||
        HostUpdater::isNewerSemver("0.3.18", "0.3.19")) {
        std::fprintf(stderr, "FAIL [updater]: semver comparison failed\n");
        return 1;
    }
    std::printf("PASS [updater] semver comparison\n");

    // 5. Proto v1 & v2 AES-256-GCM + ReplayWindow1024
    const std::string tok = "0123456789abcdef0123456789abcdef";
    const std::string nonce = generateNonceHex();
    auto c1Enc = InputAesGcmCipher::create(tok, nonce);
    auto c1Dec = InputAesGcmCipher::create(tok, nonce);
    auto v2Enc = V2SessionCiphers::create(tok, nonce, ProtoV2::DIR_C2H);
    auto v2Dec = V2SessionCiphers::create(tok, nonce, ProtoV2::DIR_C2H);
    if (!c1Enc || !c1Dec || !v2Enc || !v2Dec) {
        std::fprintf(stderr, "FAIL [crypto]: cipher init failed\n");
        return 1;
    }
    const uint8_t sample12[12] = {1, 0, 0, 0, 0, 0, 0x80, 0x3f, 0, 0, 0x00, 0x3f};
    auto kde1 = c1Enc->encryptKde1(1, sample12);
    auto dec1 = kde1 ? c1Dec->decryptKde1(kde1->data(), kde1->size()) : std::nullopt;
    if (!dec1 || std::memcmp(dec1->data(), sample12, 12) != 0 || c1Dec->decryptKde1(kde1->data(), kde1->size()).has_value()) {
        std::fprintf(stderr, "FAIL [crypto]: KDE1 roundtrip/replay failed\n");
        return 1;
    }
    auto kue1 = c1Enc->encryptKue1(0x1122334455667788ULL, 7, sample12);
    auto udec1 = kue1 ? c1Dec->decryptKue1(kue1->data(), kue1->size()) : std::nullopt;
    if (!udec1 || udec1->sessionKey != 0x1122334455667788ULL || std::memcmp(udec1->plain12.data(), sample12, 12) != 0) {
        std::fprintf(stderr, "FAIL [crypto]: KUE1 roundtrip failed\n");
        return 1;
    }

    std::vector<uint8_t> vec12(sample12, sample12 + 12);
    auto* chEnc = v2Enc->channel(ProtoV2::CHAN_INPUT);
    auto* chDec = v2Dec->channel(ProtoV2::CHAN_INPUT);
    auto kde2 = chEnc->encryptKde2(0, 0, 1, vec12);
    auto k2h = kde2 ? Kde2Header::parse(kde2->data(), kde2->size()) : std::nullopt;
    auto dec2 = (kde2 && k2h) ? chDec->decryptKde2(*k2h, kde2->data(), kde2->data() + 20, 12, kde2->data() + 32) : std::nullopt;
    if (!dec2 || *dec2 != vec12 || chDec->decryptKde2(*k2h, kde2->data(), kde2->data() + 20, 12, kde2->data() + 32).has_value()) {
        std::fprintf(stderr, "FAIL [crypto]: KDE2 roundtrip/replay failed\n");
        return 1;
    }
    auto kue2 = chEnc->encryptKue2(0xCAFEBABE12345678ULL, 0, 0, 9, vec12);
    auto u2h = kue2 ? Kue2Header::parse(kue2->data(), kue2->size()) : std::nullopt;
    auto udec2 = (kue2 && u2h) ? chDec->decryptKue2(*u2h, kue2->data(), kue2->data() + 24, 12, kue2->data() + 36) : std::nullopt;
    if (!udec2 || *udec2 != vec12 || chDec->decryptKue2(*u2h, kue2->data(), kue2->data() + 24, 12, kue2->data() + 36).has_value()) {
        std::fprintf(stderr, "FAIL [crypto]: KUE2 roundtrip/replay failed\n");
        return 1;
    }
    std::printf("PASS [crypto] Proto v1/v2 AES-256-GCM (KDE1/KUE1/KDE2/KUE2 + replay guard)\n");

    // 6. KDK1 & D2XF file bundle security + roundtrip
    auto kdkPkt = KdkWire::encodePacket(KdkWire::CMD_COMMIT_TEXT, 0, {'h', 'i'});
    auto kdkHdr = KdkWire::parseHeader(kdkPkt.data(), kdkPkt.size());
    if (!kdkHdr || kdkHdr->cmd != KdkWire::CMD_COMMIT_TEXT || kdkHdr->payloadLen != 2) {
        std::fprintf(stderr, "FAIL [kdk1]: packet header roundtrip failed\n");
        return 1;
    }
    if (D2xfWire::isSafeRelPath("../etc/passwd") || D2xfWire::isSafeRelPath("/abs/path") || !D2xfWire::isSafeRelPath("dir/hello.txt")) {
        std::fprintf(stderr, "FAIL [d2xf]: path traversal check failed\n");
        return 1;
    }
    if (D2xfWire::urlEncodePath("/tmp/a b(2).png") != "/tmp/a%20b%282%29.png") {
        std::fprintf(stderr, "FAIL [d2xf]: urlEncodePath failed\n");
        return 1;
    }
    auto tmpFile = std::filesystem::temp_directory_path() / "d2x selftest (2).txt";
    {
        std::ofstream ofs(tmpFile);
        ofs << "Desk2XR Linux D2XF test";
    }
    auto bundle = D2xfWire::encodeBundle({tmpFile});
    std::filesystem::remove(tmpFile);
    if (!bundle || bundle->count != 1) {
        std::fprintf(stderr, "FAIL [d2xf]: bundle encode failed\n");
        return 1;
    }
    auto staged = D2xfWire::decodeAndStage(bundle->data.data(), bundle->data.size());
    if (!staged || staged->topPaths.size() != 1 || !std::filesystem::exists(staged->topPaths.front()) ||
        staged->hash != bundle->hash || staged->totalBytes != bundle->totalBytes) {
        std::fprintf(stderr, "FAIL [d2xf]: bundle decode/hash parity failed\n");
        return 1;
    }
    std::error_code ec;
    std::filesystem::remove_all(staged->topPaths.front().parent_path(), ec);
    std::printf("PASS [d2xf & kdk1] D2XF bundle roundtrip + canonical hash + URL encode + KDK1 wire\n");

    // 7. uinput availability (informational in headless CI)
    if (LinuxGamepadController::testUinputAvailable()) {
        std::printf("PASS [gamepad] /dev/uinput writable\n");
    } else {
        std::printf("SKIP [gamepad] /dev/uinput not writable by current user (install udev rule / join input group)\n");
    }

    // 8. FFmpeg H.264 & HEVC low-latency Annex-B encoders
    std::string h264Name, hevcName;
    if (!VideoStreamPipeline::selfTestEncode(false, &h264Name)) {
        std::fprintf(stderr, "FAIL [encoder]: H.264 encode failed\n");
        return 1;
    }
    if (!VideoStreamPipeline::selfTestEncode(true, &hevcName)) {
        std::fprintf(stderr, "FAIL [encoder]: HEVC encode failed\n");
        return 1;
    }
    std::printf("PASS [encoder] H.264 (%s) & HEVC (%s) low-latency Annex-B encode\n", h264Name.c_str(), hevcName.c_str());

    // 9. GNOME Mutter DisplayConfig + PipeWire live capture + Virtual Display + HiDPI pointer calibration
    if (MutterDisplayManager::shared().init()) {
        auto mons = MutterDisplayManager::shared().enumerateMonitors();
        if (mons.empty()) {
            std::fprintf(stderr, "FAIL [display]: no monitors enumerated in Mutter\n");
            return 1;
        }
        const LinuxMonitorInfo* activeMon = nullptr;
        for (const auto& m : mons) {
            if (m.isActive) {
                activeMon = &m;
                break;
            }
        }
        if (activeMon) {
            auto jpg = MutterDisplayManager::shared().captureThumbnailJpeg(activeMon->id, 320);
            if (jpg.size() < 100 || jpg[0] != 0xFF || jpg[1] != 0xD8) {
                std::fprintf(stderr, "FAIL [display]: PipeWire primary monitor capture/JPEG thumbnail failed (size=%zu)\n", jpg.size());
                return 1;
            }
            std::printf("PASS [display] Mutter primary capture + JPEG thumbnail (%zu bytes on %s %dx%d)\n",
                        jpg.size(), activeMon->connector.c_str(), activeMon->width, activeMon->height);
        } else {
            std::printf("SKIP [display] No active physical monitor (host may be in AR-Only mode)\n");
        }

        auto [vid, verr] = MutterDisplayManager::shared().addVirtualMonitor(2560, 1600, 60, 150);
        if (vid.empty()) {
            std::fprintf(stderr, "FAIL [vdd]: Mutter RecordVirtual failed (%s)\n", verr.c_str());
            return 1;
        }
        auto vjpg = MutterDisplayManager::shared().captureThumbnailJpeg(vid, 320);
        std::string ptrErr;
        bool ptrOk = MutterDisplayManager::shared().probePointerMotionSync(vid, 0.95f, 0.95f, &ptrErr);
        auto adapt = MutterDisplayManager::shared().adaptAspect(vid, 2333, 2074); // ~21:9
        bool removed = MutterDisplayManager::shared().removeVirtualMonitor(vid);
        MutterDisplayManager::shared().shutdown();
        if (vjpg.size() < 100 || !ptrOk || !adapt.ok || !removed) {
            std::fprintf(stderr, "FAIL [vdd]: virtual display capture/ptr/adapt/remove failed (jpg=%zu ptr=%d(%s) adapt=%d rm=%d)\n",
                         vjpg.size(), ptrOk ? 1 : 0, ptrErr.c_str(), adapt.ok ? 1 : 0, removed ? 1 : 0);
            return 1;
        }
        std::printf("PASS [vdd] Mutter virtual display 2560x1600@dpi150 capture/ptr(0.95,0.95)/adapt(%dx%d)/destroy (%s)\n",
                    adapt.w, adapt.h, vid.c_str());
    } else {
        std::printf("SKIP [display] No active GNOME Mutter session (headless CI environment)\n");
    }

    // 10. XrMediaHub P6 (Fmp4Muxer + libjpeg + loopback 421/403/200 + WAV + MCP)
    {
        // 10a. Fmp4Muxer normal + crash-simulated close
        std::vector<uint8_t> sps = {0x00, 0x00, 0x00, 0x01, 0x67, 0x64, 0x00, 0x28, 0xAC, 0xD9, 0x40, 0x78, 0x02, 0x27, 0xE5};
        std::vector<uint8_t> pps = {0x00, 0x00, 0x00, 0x01, 0x68, 0xEB, 0xE3, 0xCB, 0x22, 0xC0};
        std::vector<uint8_t> idr = sps;
        idr.insert(idr.end(), pps.begin(), pps.end());
        idr.insert(idr.end(), {0x00, 0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x00, 0x33});
        std::vector<uint8_t> pfrm = {0x00, 0x00, 0x00, 0x01, 0x41, 0x9A, 0x24, 0x01, 0x02};
        std::vector<uint8_t> asc = desk2xr_fmp4::Fmp4Muxer::buildDefaultAacLcAsc(48000u, 2u);
        std::vector<uint8_t> aacDummy(32, 0x21);

        const std::string fmp4Path = "/tmp/desk2xr_selftest_fmp4.mp4";
        desk2xr_fmp4::Fmp4Muxer mux;
        bool openOk = mux.open(fmp4Path, 320, 240, 30, sps, pps, true, 48000, 2, asc);
        mux.writeVideoAnnexB(idr.data(), idr.size(), 0, true);
        mux.writeAudioRawAac(aacDummy.data(), aacDummy.size(), 0);
        mux.writeVideoAnnexB(pfrm.data(), pfrm.size(), 33333, false);
        mux.writeVideoAnnexB(idr.data(), idr.size(), 66666, true); // flushes fragment #1
        mux.simulateCrashClose();
        std::string fmp4Bytes;
        {
            std::ifstream ifs(fmp4Path, std::ios::binary);
            fmp4Bytes.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        }
        std::remove(fmp4Path.c_str());
        bool hasBoxes = openOk &&
            fmp4Bytes.find("ftyp") != std::string::npos &&
            fmp4Bytes.find("moov") != std::string::npos &&
            fmp4Bytes.find("mvex") != std::string::npos &&
            fmp4Bytes.find("moof") != std::string::npos &&
            fmp4Bytes.find("mdat") != std::string::npos &&
            mux.fragmentsWritten() >= 1u;
        if (!hasBoxes) {
            std::fprintf(stderr, "FAIL [XrMediaHub]: Fmp4Muxer crash-close check failed (sz=%zu frags=%u)\n",
                         fmp4Bytes.size(), mux.fragmentsWritten());
            return 1;
        }

        // 10b. libjpeg NV12 snapshot encode
        desk2xr::Nv12Frame nf;
        nf.width = 160; nf.height = 120;
        nf.data.assign(160 * 120 * 3 / 2, 128);
        std::vector<uint8_t> jpg;
        if (!XrMediaHubLinux::encodeNv12ToJpegLibjpeg(nf, 128, 80, jpg) ||
            jpg.size() < 128 || jpg[0] != 0xFF || jpg[1] != 0xD8 || jpg.back() != 0xD9) {
            std::fprintf(stderr, "FAIL [XrMediaHub]: libjpeg NV12 encode failed (sz=%zu)\n", jpg.size());
            return 1;
        }

        // 10c. Loopback HTTP security (421/403/200/WAV) + built-in MCP server E2E
        XrMediaHubLinux hub;
        if (!hub.startMediaHttpServer(0, false, false)) {
            std::fprintf(stderr, "FAIL [XrMediaHub]: failed to bind ephemeral loopback port\n");
            return 1;
        }
        uint16_t mport = hub.mediaPort();
        auto rawGet = [&](const std::string& req, bool readMore = false) -> std::string {
            int s = ::socket(AF_INET, SOCK_STREAM, 0);
            if (s < 0) return "";
            sockaddr_in sa{};
            sa.sin_family = AF_INET;
            sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            sa.sin_port = htons(mport);
            if (::connect(s, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) != 0) { ::close(s); return ""; }
            ::send(s, req.data(), req.size(), MSG_NOSIGNAL);
            struct timeval tv{0, 500000};
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            std::string resp;
            char buf[2048];
            for (int i = 0; i < (readMore ? 4 : 2); ++i) {
                ssize_t n = ::recv(s, buf, sizeof(buf), 0);
                if (n <= 0) break;
                resp.append(buf, static_cast<size_t>(n));
                if (!readMore && resp.find("\r\n\r\n") != std::string::npos) break;
                if (readMore && resp.find("RIFF") != std::string::npos) break;
            }
            ::close(s);
            return resp;
        };
        std::string hh = "127.0.0.1:" + std::to_string(mport);
        std::string r421 = rawGet("GET /api/xr_view/status HTTP/1.1\r\nHost: evil.example\r\n\r\n");
        std::string r403 = rawGet("GET /api/xr_view/status HTTP/1.1\r\nHost: " + hh + "\r\nOrigin: https://evil.example\r\n\r\n");
        std::string r403s = rawGet("GET /api/xr_view/status HTTP/1.1\r\nHost: " + hh + "\r\nSec-Fetch-Site: cross-site\r\n\r\n");
        std::string r200 = rawGet("GET /api/xr_view/status HTTP/1.1\r\nHost: " + hh + "\r\n\r\n", true);
        std::string rWav = rawGet("GET /api/xr_view/audio.wav?rate=16000 HTTP/1.1\r\nHost: " + hh + "\r\n\r\n", true);

        desk2xr_mcp::McpServer mcp(DESK2XR_HOST_VERSION, mport);
        std::string mInit = mcp.handle_message("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2024-11-05\"}}");
        std::string mList = mcp.handle_message("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{}}");
        std::string mStatus = mcp.handle_message("{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"desk2xr_xr_view_status\",\"arguments\":{}}}");
        std::string mAudio = mcp.handle_message("{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"desk2xr_xr_view_audio_clip\",\"arguments\":{\"duration_ms\":500,\"sample_rate\":16000}}}");
        size_t wp = mAudio.find("/tmp/Desk2XR_mcp_clip_");
        if (wp != std::string::npos) {
            size_t we = mAudio.find(".wav", wp);
            if (we != std::string::npos) std::remove(mAudio.substr(wp, (we + 4) - wp).c_str());
        }
        hub.stopMediaHttpServer();

        bool mcpOk = (mInit.find("desk2xr-xr-view") != std::string::npos) &&
                     (mList.find("desk2xr_xr_view_snapshot") != std::string::npos) &&
                     (mStatus.find("\\\"media_port\\\"") != std::string::npos) &&
                     (mAudio.find("\"mimeType\":\"audio/wav\"") != std::string::npos);
        if (!mcpOk ||
            r421.find("421 ") == std::string::npos ||
            r403.find("403 ") == std::string::npos ||
            r403s.find("403 ") == std::string::npos ||
            r200.find("200 OK") == std::string::npos ||
            rWav.find("RIFF") == std::string::npos) {
            std::fprintf(stderr, "FAIL [XrMediaHub]: loopback/MCP check failed (mcp=%d 421=%d 403=%d 403s=%d 200=%d wav=%d)\n",
                         mcpOk ? 1 : 0,
                         r421.find("421 ") != std::string::npos ? 1 : 0,
                         r403.find("403 ") != std::string::npos ? 1 : 0,
                         r403s.find("403 ") != std::string::npos ? 1 : 0,
                         r200.find("200 OK") != std::string::npos ? 1 : 0,
                         rWav.find("RIFF") != std::string::npos ? 1 : 0);
            return 1;
        }
        std::printf("PASS [XrMediaHub] Fmp4Muxer, libjpeg, loopback HTTP (421/403/200/WAV), and --mcp verified\n");
    }

    std::printf("ALL SELF-TESTS PASSED\n");
    return 0;
}

int runE2eTest() {
    std::printf("[e2e-test] Desk2XR Linux Host Live Socket E2E\n");

    // 1. Pre-encode real 320x240 H.264 Annex-B AUs via FFmpeg libx264
    const int vw = 320, vh = 240, vfps = 30;
    const AVCodec* codec = avcodec_find_encoder(AV_CODEC_ID_H264);
    if (!codec) {
        std::fprintf(stderr, "FAIL [E2ELiveHarness]: H.264 encoder not found\n");
        return 1;
    }
    AVCodecContext* ctx = avcodec_alloc_context3(codec);
    if (!ctx) return 1;
    ctx->width = vw;
    ctx->height = vh;
    ctx->time_base = {1, vfps};
    ctx->framerate = {vfps, 1};
    ctx->pix_fmt = AV_PIX_FMT_YUV420P;
    ctx->gop_size = 15;
    ctx->max_b_frames = 0;
    ctx->bit_rate = 1000000;
    av_opt_set(ctx->priv_data, "preset", "ultrafast", 0);
    av_opt_set(ctx->priv_data, "tune", "zerolatency", 0);
    av_opt_set(ctx->priv_data, "repeat-headers", "1", 0);
    if (avcodec_open2(ctx, codec, nullptr) < 0) {
        avcodec_free_context(&ctx);
        std::fprintf(stderr, "FAIL [E2ELiveHarness]: avcodec_open2 failed\n");
        return 1;
    }
    AVFrame* frm = av_frame_alloc();
    frm->format = AV_PIX_FMT_YUV420P;
    frm->width = vw;
    frm->height = vh;
    av_frame_get_buffer(frm, 0);
    AVPacket* pkt = av_packet_alloc();

    struct EncAu {
        std::vector<uint8_t> data;
        bool isKey = false;
    };
    std::vector<EncAu> aus;
    for (int i = 0; i < 45; ++i) {
        av_frame_make_writable(frm);
        for (int y = 0; y < vh; ++y) {
            for (int x = 0; x < vw; ++x) {
                bool box = (y >= 40 && y < 200 && x >= 60 && x < 260);
                frm->data[0][y * frm->linesize[0] + x] = box ? 140 : 28;
            }
        }
        for (int y = 0; y < vh / 2; ++y) {
            for (int x = 0; x < vw / 2; ++x) {
                bool box = (y >= 20 && y < 100 && x >= 30 && x < 130);
                frm->data[1][y * frm->linesize[1] + x] = box ? 200 : 128;
                frm->data[2][y * frm->linesize[2] + x] = box ? 70 : 128;
            }
        }
        frm->pts = i;
        frm->pict_type = (i % 15 == 0) ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
        if (avcodec_send_frame(ctx, frm) >= 0) {
            while (avcodec_receive_packet(ctx, pkt) >= 0) {
                EncAu au;
                au.data.assign(pkt->data, pkt->data + pkt->size);
                au.isKey = (pkt->flags & AV_PKT_FLAG_KEY) != 0;
                aus.push_back(std::move(au));
                av_packet_unref(pkt);
            }
        }
    }
    avcodec_send_frame(ctx, nullptr);
    while (avcodec_receive_packet(ctx, pkt) >= 0) {
        EncAu au;
        au.data.assign(pkt->data, pkt->data + pkt->size);
        au.isKey = (pkt->flags & AV_PKT_FLAG_KEY) != 0;
        aus.push_back(std::move(au));
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
    av_frame_free(&frm);
    avcodec_free_context(&ctx);
    if (aus.size() < 4u || !aus[0].isKey) {
        std::fprintf(stderr, "FAIL [E2ELiveHarness]: insufficient H.264 AUs (%zu)\n", aus.size());
        return 1;
    }

    // 2. Start XrMediaHubLinux on ephemeral loopback port + ephemeral /xr_view TCP listener
    XrMediaHubLinux hub;
    if (!hub.startMediaHttpServer(0, false, false)) {
        std::fprintf(stderr, "FAIL [E2ELiveHarness]: loopback hub bind failed\n");
        return 1;
    }
    const uint16_t mPort = hub.mediaPort();

    int ls = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = 0;
    socklen_t slen = sizeof(sa);
    if (ls < 0 || ::bind(ls, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) != 0 ||
        ::listen(ls, 4) != 0 ||
        ::getsockname(ls, reinterpret_cast<sockaddr*>(&sa), &slen) != 0) {
        if (ls >= 0) ::close(ls);
        hub.stopMediaHttpServer();
        return 1;
    }
    const uint16_t pPort = ntohs(sa.sin_port);

    std::thread pushSrvThread([&]() {
        int cs = ::accept(ls, nullptr, nullptr);
        if (cs < 0) return;
        std::string req;
        char buf[2048];
        size_t hdrEnd = std::string::npos;
        while (req.size() < 8192u) {
            ssize_t n = ::recv(cs, buf, sizeof(buf), 0);
            if (n <= 0) break;
            req.append(buf, static_cast<size_t>(n));
            hdrEnd = req.find("\r\n\r\n");
            if (hdrEnd != std::string::npos) break;
        }
        if (hdrEnd != std::string::npos) {
            std::string hb = req.substr(0, hdrEnd);
            size_t flEnd = hb.find("\r\n");
            std::string fl = (flEnd == std::string::npos) ? hb : hb.substr(0, flEnd);
            std::istringstream iss(fl);
            std::string method, target;
            iss >> method >> target;
            hub.handlePushSession(cs, target, hb, "127.0.0.1");
        }
        ::close(cs);
    });

    auto connectPort = [](uint16_t port, int timeoutMs = 2500) -> int {
        int s = ::socket(AF_INET, SOCK_STREAM, 0);
        if (s < 0) return -1;
        struct timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(port);
        if (::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            ::close(s);
            return -1;
        }
        return s;
    };

    auto httpCall = [&](const std::string& method, const std::string& path, const std::string& body,
                        size_t maxBodyRead, int timeoutMs = 3000,
                        const std::string& contentType = "application/json") -> std::pair<int, std::vector<uint8_t>> {
        int s = connectPort(mPort, timeoutMs);
        if (s < 0) return {0, {}};
        std::ostringstream req;
        req << method << " " << path << " HTTP/1.1\r\n"
            << "Host: 127.0.0.1:" << mPort << "\r\n";
        if (!body.empty()) {
            req << "Content-Type: " << contentType << "\r\n"
                << "Content-Length: " << body.size() << "\r\n";
        }
        req << "Connection: close\r\n\r\n" << body;
        std::string rstr = req.str();
        ::send(s, rstr.data(), rstr.size(), MSG_NOSIGNAL);
        std::vector<uint8_t> raw;
        char buf[4096];
        const std::string sep = "\r\n\r\n";
        while (raw.size() < maxBodyRead + 2048u) {
            ssize_t n = ::recv(s, buf, sizeof(buf), 0);
            if (n <= 0) break;
            raw.insert(raw.end(), reinterpret_cast<const uint8_t*>(buf), reinterpret_cast<const uint8_t*>(buf) + n);
            auto it = std::search(raw.begin(), raw.end(), sep.begin(), sep.end());
            if (it != raw.end()) {
                size_t bodyLen = raw.size() - static_cast<size_t>((it + 4) - raw.begin());
                if (bodyLen >= maxBodyRead) break;
            }
        }
        ::close(s);
        auto it = std::search(raw.begin(), raw.end(), sep.begin(), sep.end());
        if (it == raw.end()) return {0, {}};
        std::string hdr(raw.begin(), it);
        int code = 0;
        size_t sp = hdr.find(' ');
        if (sp != std::string::npos) code = std::atoi(hdr.c_str() + sp + 1);
        return {code, std::vector<uint8_t>(it + 4, raw.end())};
    };

    int pushSock = connectPort(pPort, 3000);
    if (pushSock < 0) {
        ::close(ls);
        pushSrvThread.join();
        hub.stopMediaHttpServer();
        std::fprintf(stderr, "FAIL [E2ELiveHarness]: push client connect failed\n");
        return 1;
    }
    const std::string pushReq =
        "GET /xr_view?mode=push&w=320&h=240&fps=30&lang=en&headless=1 HTTP/1.1\r\n"
        "Host: 127.0.0.1:" + std::to_string(pPort) + "\r\n"
        "X-Desk2XR-XrView-Client-Caps: audio1,stat1,idr1,lang1\r\n"
        "Connection: keep-alive\r\n\r\n";
    ::send(pushSock, pushReq.data(), pushReq.size(), MSG_NOSIGNAL);

    std::string respHdr;
    char chBuf[512];
    while (respHdr.find("\r\n\r\n") == std::string::npos && respHdr.size() < 4096u) {
        ssize_t n = ::recv(pushSock, chBuf, sizeof(chBuf), 0);
        if (n <= 0) break;
        respHdr.append(chBuf, static_cast<size_t>(n));
    }
    if (respHdr.find(" 200 ") == std::string::npos ||
        respHdr.find("X-Desk2XR-XrView-Mode: push") == std::string::npos) {
        std::fprintf(stderr, "FAIL [E2ELiveHarness]: bad /xr_view response headers\n");
        ::close(pushSock);
        ::close(ls);
        pushSrvThread.join();
        hub.stopMediaHttpServer();
        return 1;
    }

    std::atomic<bool> clientDone{false};
    std::atomic<bool> gotCtrlLine{false};
    std::mutex txMu;
    std::thread rxCtrlThread([&]() {
        std::string acc;
        char rb[256];
        while (!clientDone.load()) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(pushSock, &rfds);
            struct timeval tv{0, 100000};
            if (::select(pushSock + 1, &rfds, nullptr, nullptr, &tv) > 0) {
                ssize_t n = ::recv(pushSock, rb, sizeof(rb), 0);
                if (n <= 0) break;
                acc.append(rb, static_cast<size_t>(n));
                if (acc.find("STAT") != std::string::npos || acc.find("IDR") != std::string::npos) {
                    gotCtrlLine.store(true);
                }
            }
        }
    });

    #pragma pack(push, 1)
    struct WireKdv1 {
        uint32_t magic;
        uint16_t flags;
        uint16_t width;
        uint16_t height;
        uint16_t reserved;
        uint64_t ptsUs;
        uint32_t payloadLen;
    };
    #pragma pack(pop)
    auto sendKdv1 = [&](uint16_t flags, uint16_t w, uint16_t h, uint16_t reserved, uint64_t ptsUs, const void* data, uint32_t len) {
        WireKdv1 kh{0x4B445631u, flags, w, h, reserved, ptsUs, len};
        std::lock_guard<std::mutex> lk(txMu);
        ::send(pushSock, &kh, sizeof(kh), MSG_NOSIGNAL);
        if (len > 0 && data) {
            size_t sent = 0;
            const uint8_t* p = static_cast<const uint8_t*>(data);
            while (sent < len) {
                ssize_t n = ::send(pushSock, p + sent, len - sent, MSG_NOSIGNAL);
                if (n <= 0) break;
                sent += static_cast<size_t>(n);
            }
        }
    };

    const char langJa[2] = {'j', 'a'};
    sendKdv1(0x0800u, 0, 0, 0, 0, langJa, 2);

    std::atomic<bool> pumpStop{false};
    std::thread pumpThread([&]() {
        uint64_t ptsUs = 100000ULL;
        size_t auIdx = 0;
        uint64_t audioFramePos = 0;
        int tick = 0;
        const double kTwoPi = 6.283185307179586;
        while (!pumpStop.load()) {
            std::vector<int16_t> appStereo(960u * 2u);
            std::vector<int16_t> micMono(960u);
            for (size_t i = 0; i < 960u; ++i) {
                double t = static_cast<double>(audioFramePos + i) / 48000.0;
                int16_t sa = static_cast<int16_t>(10000.0 * std::sin(kTwoPi * 440.0 * t));
                int16_t sm = static_cast<int16_t>(6000.0 * std::sin(kTwoPi * 880.0 * t));
                appStereo[i * 2u] = sa;
                appStereo[i * 2u + 1u] = sa;
                micMono[i] = sm;
            }
            audioFramePos += 960u;
            sendKdv1(0x0400u, 48000u, 2u, 0x0001u, ptsUs,
                     appStereo.data(), static_cast<uint32_t>(appStereo.size() * sizeof(int16_t)));
            sendKdv1(0x0400u, 48000u, 1u, 0x0002u, ptsUs,
                     micMono.data(), static_cast<uint32_t>(micMono.size() * sizeof(int16_t)));
            if (tick % 2 == 0) {
                const auto& au = aus[auIdx % aus.size()];
                sendKdv1(au.isKey ? 0x0001u : 0x0000u, static_cast<uint16_t>(vw), static_cast<uint16_t>(vh),
                         0, ptsUs, au.data.data(), static_cast<uint32_t>(au.data.size()));
                ++auIdx;
            }
            ptsUs += 20000ULL;
            ++tick;
            std::this_thread::sleep_for(std::chrono::milliseconds(18));
        }
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    auto [c415, b415] = httpCall("POST", "/api/xr_view/mixer", "vol_aura_app=50", 64, 3000, "text/plain");
    std::string mixerBody = "{\"vol_aura_app\":125,\"vol_aura_mic\":85,\"av_offset_ms\":20,\"recording\":true}";
    auto [cMix, bMix] = httpCall("POST", "/api/xr_view/mixer", mixerBody, 64);
    auto [cStat, bStat] = httpCall("GET", "/api/xr_view/status", "", 64);
    std::string sStat(bStat.begin(), bStat.end());
    bool mixOk = (c415 == 415 && cMix == 200 && cStat == 200 &&
                  sStat.find("\"active\":true") != std::string::npos &&
                  sStat.find("\"ui_lang\":\"ja\"") != std::string::npos &&
                  sStat.find("\"vol_aura_app\":125") != std::string::npos &&
                  sStat.find("\"vol_aura_mic\":85") != std::string::npos &&
                  sStat.find("\"recording\":true") != std::string::npos);

    std::pair<int, std::vector<uint8_t>> jpgRes{0, {}};
    for (int attempt = 0; attempt < 6; ++attempt) {
        jpgRes = httpCall("GET", "/api/xr_view/frame.jpg?max_edge=320&quality=80", "", 500000, 2000);
        if (jpgRes.first == 200 && jpgRes.second.size() > 400 &&
            jpgRes.second[0] == 0xFF && jpgRes.second[1] == 0xD8 && jpgRes.second.back() == 0xD9) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }
    bool jpgOk = (jpgRes.first == 200 && jpgRes.second.size() > 400 &&
                  jpgRes.second[0] == 0xFF && jpgRes.second[1] == 0xD8 && jpgRes.second.back() == 0xD9);

    auto [cTs, bTs] = httpCall("GET", "/api/xr_view/stream.ts", "", 564, 3000);
    bool tsOk = (cTs == 200 && bTs.size() >= 564 &&
                 bTs[0] == 0x47 && bTs[188] == 0x47 && bTs[376] == 0x47);

    auto [cWav, bWav] = httpCall("GET", "/api/xr_view/audio.wav?rate=16000", "", 3244, 3000);
    int maxAbsPcm = 0;
    if (cWav == 200 && bWav.size() >= 3244) {
        const int16_t* pcm = reinterpret_cast<const int16_t*>(bWav.data() + 44);
        size_t ns = (bWav.size() - 44) / 2;
        for (size_t i = 0; i < ns; ++i) {
            maxAbsPcm = std::max(maxAbsPcm, std::abs(static_cast<int>(pcm[i])));
        }
    }
    bool wavOk = (cWav == 200 && bWav.size() >= 3244 && maxAbsPcm > 1000);

    desk2xr_mcp::McpServer mcp(DESK2XR_HOST_VERSION, mPort);
    std::string mStat = mcp.handle_message("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"desk2xr_xr_view_status\",\"arguments\":{}}}");
    std::string mSnap = mcp.handle_message("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"desk2xr_xr_view_snapshot\",\"arguments\":{\"max_edge\":320,\"quality\":80}}}");
    std::string mAud = mcp.handle_message("{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"desk2xr_xr_view_audio_clip\",\"arguments\":{\"duration_ms\":500,\"sample_rate\":16000}}}");
    double mcpRms = -120.0;
    {
        size_t p = mAud.find("rms_dbfs");
        if (p != std::string::npos) {
            p = mAud.find(':', p);
            if (p != std::string::npos) mcpRms = std::atof(mAud.c_str() + p + 1);
        }
    }
    bool mcpOk = (mStat.find("\\\"active\\\":true") != std::string::npos) &&
                 (mSnap.find("\"type\":\"image\"") != std::string::npos) &&
                 (mSnap.find("\"mimeType\":\"image/jpeg\"") != std::string::npos) &&
                 (mAud.find("\"type\":\"audio\"") != std::string::npos) &&
                 (mcpRms > -45.0);
    size_t wp = mAud.find("/tmp/Desk2XR_mcp_clip_");
    if (wp != std::string::npos) {
        size_t we = mAud.find(".wav", wp);
        if (we != std::string::npos) std::remove(mAud.substr(wp, (we + 4) - wp).c_str());
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    httpCall("POST", "/api/xr_view/mixer", "{\"recording\":false}", 64);
    auto [cEndStat, bEndStat] = httpCall("GET", "/api/xr_view/status", "", 64);
    std::string sEndStat(bEndStat.begin(), bEndStat.end());
    std::string mp4Path;
    {
        const std::string key = "\"last_saved_path\":\"";
        size_t p = sEndStat.find(key);
        if (p != std::string::npos) {
            p += key.size();
            while (p < sEndStat.size() && sEndStat[p] != '"') {
                if (sEndStat[p] == '\\' && p + 1 < sEndStat.size()) { ++p; mp4Path.push_back(sEndStat[p]); }
                else mp4Path.push_back(sEndStat[p]);
                ++p;
            }
        }
    }
    pumpStop.store(true);
    if (pumpThread.joinable()) pumpThread.join();
    sendKdv1(0x0010u, 0, 0, 0, 0, nullptr, 0);
    clientDone.store(true);
    ::shutdown(pushSock, SHUT_RDWR);
    ::close(pushSock);
    if (rxCtrlThread.joinable()) rxCtrlThread.join();
    ::close(ls);
    if (pushSrvThread.joinable()) pushSrvThread.join();
    hub.stopMediaHttpServer();

    std::string mp4Bytes;
    if (!mp4Path.empty()) {
        std::ifstream ifs(mp4Path, std::ios::binary);
        mp4Bytes.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        std::remove(mp4Path.c_str());
    }
    bool mp4Ok = mp4Bytes.size() > 1024u &&
                 mp4Bytes.find("ftyp") != std::string::npos &&
                 mp4Bytes.find("moov") != std::string::npos &&
                 mp4Bytes.find("moof") != std::string::npos;

    if (!mixOk || !jpgOk || !tsOk || !wavOk || !mcpOk || !mp4Ok || !gotCtrlLine.load()) {
        std::fprintf(stderr,
            "FAIL [E2ELiveHarness]: mix=%d jpg=%d(%zu) ts=%d(%zu) wav=%d(peak=%d) mcp=%d(rms=%.1f) mp4=%d(%zu) ctrl=%d\n",
            mixOk ? 1 : 0,
            jpgOk ? 1 : 0, jpgRes.second.size(),
            tsOk ? 1 : 0, bTs.size(),
            wavOk ? 1 : 0, maxAbsPcm,
            mcpOk ? 1 : 0, mcpRms,
            mp4Ok ? 1 : 0, mp4Bytes.size(),
            gotCtrlLine.load() ? 1 : 0);
        return 1;
    }

    std::printf("PASS [E2ELiveHarness]: /xr_view push (H.264+lang+stereo+mic), POST /mixer, JPEG(%zuB), MPEG-TS, WAV(peak=%d), live MCP(rms=%.1fdBFS), reverse STAT/IDR, and 2-track fMP4(%zuB) verified\n",
                jpgRes.second.size(), maxAbsPcm, mcpRms, mp4Bytes.size());
    return 0;
}

} // namespace d2x
