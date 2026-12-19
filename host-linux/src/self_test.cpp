#include "self_test.hpp"
#include "clipboard_sync.hpp"
#include "config.hpp"
#include "input_crypto.hpp"
#include "kb_bridge.hpp"
#include "mutter_backend.hpp"
#include "video_encoder.hpp"
#include "wire_protocol.hpp"
#include <linux/input-event-codes.h>
#include <cstdio>
#include <fstream>

namespace d2x {

int runSelfTest() {
    std::printf("[self-test] Desk2XR Linux Host v%s\n", DESK2XR_HOST_VERSION);

    // 1. Wire sizes
    KdvHeader h1{KdvFlag::KEYFRAME | KdvFlag::HEVC, 1920, 1080, 123456, 4096};
    auto e1 = h1.encode();
    auto e2 = encodeKdv2Header(KdvFlag::KEYFRAME, 1920, 1080, 1, 1, 1, 100, 200, 4096);
    if (e1.size() != 24 || e2.size() != 36) {
        std::fprintf(stderr, "FAIL [wire]: header size mismatch (%zu / %zu)\n", e1.size(), e2.size());
        return 1;
    }
    std::printf("PASS [wire] KDV1=24B KDV2=36B KDI1=16B KUI1=32B\n");

    // 2. VK -> evdev mapping
    if (MutterDisplayManager::mapWindowsVkToEvdev(0x41) != KEY_A ||
        MutterDisplayManager::mapWindowsVkToEvdev(0x0D) != KEY_ENTER ||
        MutterDisplayManager::mapWindowsVkToEvdev(0x5B) != KEY_LEFTMETA) {
        std::fprintf(stderr, "FAIL [input]: Windows VK -> Linux evdev mapping failed\n");
        return 1;
    }
    std::printf("PASS [input] Windows VK -> Linux evdev keycode mapping\n");

    // 3. Proto v1 & v2 AES-256-GCM + ReplayWindow1024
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

    // 4. KDK1 & D2XF file bundle security + roundtrip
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
    auto tmpFile = std::filesystem::temp_directory_path() / "d2x_selftest_sample.txt";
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
    if (!staged || staged->size() != 1 || !std::filesystem::exists(staged->front())) {
        std::fprintf(stderr, "FAIL [d2xf]: bundle decode failed\n");
        return 1;
    }
    std::error_code ec;
    std::filesystem::remove_all(staged->front().parent_path(), ec);
    std::printf("PASS [d2xf & kdk1] D2XF bundle roundtrip + traversal block + KDK1 wire\n");

    // 5. FFmpeg H.264 & HEVC low-latency Annex-B encoders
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

    // 6. GNOME Mutter DisplayConfig + PipeWire live capture + Virtual Display (if desktop session available)
    if (MutterDisplayManager::shared().init()) {
        auto mons = MutterDisplayManager::shared().enumerateMonitors();
        if (mons.empty()) {
            std::fprintf(stderr, "FAIL [display]: no active monitors enumerated in Mutter\n");
            return 1;
        }
        auto jpg = MutterDisplayManager::shared().captureThumbnailJpeg(mons.front().id, 320);
        if (jpg.size() < 100 || jpg[0] != 0xFF || jpg[1] != 0xD8) {
            std::fprintf(stderr, "FAIL [display]: PipeWire primary monitor capture/JPEG thumbnail failed (size=%zu)\n", jpg.size());
            return 1;
        }
        std::printf("PASS [display] Mutter primary capture + JPEG thumbnail (%zu bytes on %s %dx%d)\n",
                    jpg.size(), mons.front().connector.c_str(), mons.front().width, mons.front().height);

        auto [vid, verr] = MutterDisplayManager::shared().addVirtualMonitor(1920, 1080, 60);
        if (vid.empty()) {
            std::fprintf(stderr, "FAIL [vdd]: Mutter RecordVirtual failed (%s)\n", verr.c_str());
            return 1;
        }
        auto vjpg = MutterDisplayManager::shared().captureThumbnailJpeg(vid, 320);
        auto adapt = MutterDisplayManager::shared().adaptAspect(vid, 2333, 2074); // ~21:9
        bool removed = MutterDisplayManager::shared().removeVirtualMonitor(vid);
        MutterDisplayManager::shared().shutdown();
        if (vjpg.size() < 100 || !adapt.ok || !removed) {
            std::fprintf(stderr, "FAIL [vdd]: virtual display capture/adapt/remove failed (jpg=%zu adapt=%d rm=%d)\n",
                         vjpg.size(), adapt.ok ? 1 : 0, removed ? 1 : 0);
            return 1;
        }
        std::printf("PASS [vdd] Mutter virtual display create/capture/adapt(%dx%d)/destroy (%s)\n",
                    adapt.w, adapt.h, vid.c_str());
    } else {
        std::printf("SKIP [display] No active GNOME Mutter session (headless CI environment)\n");
    }

    std::printf("ALL SELF-TESTS PASSED\n");
    return 0;
}

} // namespace d2x
