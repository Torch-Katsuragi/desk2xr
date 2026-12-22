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
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <winrt/base.h>

#include "capture.hpp"
#include "encoder_nvenc.hpp"
#include "mcp_core.hpp"
#include "wire_packets.hpp"
#include "xr_media_hub_win.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

inline int run_e2e_test() {
    std::printf("[e2e-test] Desk2XR Windows Host Live Socket E2E\n");

    D3DContext d3d;
    if (!create_d3d_context(d3d)) {
        std::fprintf(stderr, "FAIL [E2ELiveHarness]: create_d3d_context failed\n");
        return 1;
    }

    // 1. Pre-encode real 320x240 H.264 Annex-B frames (IDR + P-frames) using VideoEncoderMF
    const uint32_t vw = 320u, vh = 240u, vfps = 30u;
    VideoEncoderMF enc;
    if (!enc.init(d3d.device.get(), d3d.context.get(), vw, vh, vfps, 1500000u,
                  VideoCodecPref::H264,
                  d3d.hasAdapterLuid ? &d3d.adapterLuid : nullptr)) {
        std::fprintf(stderr, "FAIL [E2ELiveHarness]: H.264 encoder init failed\n");
        return 1;
    }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = vw;
    td.Height = vh;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    std::vector<uint32_t> px(vw * vh, 0xFF102030u);
    for (uint32_t y = 40; y < 200; ++y) {
        for (uint32_t x = 60; x < 260; ++x) {
            px[y * vw + x] = 0xFF28A0E8u;
        }
    }
    D3D11_SUBRESOURCE_DATA sd{ px.data(), vw * 4u, 0u };
    winrt::com_ptr<ID3D11Texture2D> tex;
    if (FAILED(d3d.device->CreateTexture2D(&td, &sd, tex.put()))) {
        std::fprintf(stderr, "FAIL [E2ELiveHarness]: CreateTexture2D failed\n");
        return 1;
    }
    struct EncAu {
        std::vector<uint8_t> data;
        bool isKey = false;
    };
    std::vector<EncAu> aus;
    for (int i = 0; i < 45; ++i) {
        if (i == 0 || i == 15 || i == 30) enc.force_keyframe();
        EncodedFrame ef;
        if (enc.encode_bgra(tex.get(), vw, vh, static_cast<uint64_t>(i) * 33333ULL, ef) && !ef.data.empty()) {
            bool hasIdr = false;
            std::vector<uint8_t> sps, pps;
            extract_h264_nal_info(ef.data.data(), ef.data.size(), sps, pps, hasIdr);
            aus.push_back(EncAu{ std::move(ef.data), ef.is_keyframe || hasIdr });
        }
    }
    if (aus.size() < 4u || !aus[0].isKey) {
        std::fprintf(stderr, "FAIL [E2ELiveHarness]: insufficient H.264 AUs (%zu)\n", aus.size());
        return 1;
    }

    // 2. Start XrMediaHubController on ephemeral loopback port + ephemeral /xr_view TCP listener
    XrMediaHubController hub;
    XrMediaHubController::HubCallbacks cbs;
    cbs.getConfigSnapshot = []() {
        HostConfig c;
        c.ui_lang = "en";
        return c;
    };
    hub.configure_callbacks(std::move(cbs));
    if (!hub.start_media_http_server(0u, false)) {
        std::fprintf(stderr, "FAIL [E2ELiveHarness]: loopback media hub bind failed\n");
        return 1;
    }
    const uint16_t mPort = hub.media_port();

    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == INVALID_SOCKET) {
        hub.stop_media_http_server();
        return 1;
    }
    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = 0;
    int slen = sizeof(sa);
    if (::bind(ls, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) != 0 ||
        ::listen(ls, 4) != 0 ||
        getsockname(ls, reinterpret_cast<sockaddr*>(&sa), &slen) != 0) {
        closesocket(ls);
        hub.stop_media_http_server();
        return 1;
    }
    const uint16_t pPort = ntohs(sa.sin_port);

    std::atomic<bool> serverStop{ false };
    std::atomic<bool> clientDone{ false };
    std::thread pushSrvThread([&]() {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        SOCKET cs = ::accept(ls, nullptr, nullptr);
        if (cs == INVALID_SOCKET) return;
        std::string req;
        char buf[2048];
        size_t hdrEnd = std::string::npos;
        while (req.size() < 8192u) {
            int n = recv(cs, buf, sizeof(buf), 0);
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
            hub.handle_http_session(cs, target, hb, "127.0.0.1", serverStop);
        }
        closesocket(cs);
    });

    auto connectPort = [](uint16_t port, int timeoutMs = 2500) -> SOCKET {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return INVALID_SOCKET;
        DWORD tv = static_cast<DWORD>(timeoutMs);
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(port);
        if (::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            closesocket(s);
            return INVALID_SOCKET;
        }
        return s;
    };

    auto httpCall = [&](const std::string& method, const std::string& path, const std::string& body,
                        size_t maxBodyRead, bool returnHeaders, int timeoutMs = 3000,
                        const std::string& contentType = "application/json") -> std::pair<int, std::vector<uint8_t>> {
        SOCKET s = connectPort(mPort, timeoutMs);
        if (s == INVALID_SOCKET) return { 0, {} };
        std::ostringstream req;
        req << method << " " << path << " HTTP/1.1\r\n"
            << "Host: 127.0.0.1:" << mPort << "\r\n";
        if (!body.empty()) {
            req << "Content-Type: " << contentType << "\r\n"
                << "Content-Length: " << body.size() << "\r\n";
        }
        req << "Connection: close\r\n\r\n" << body;
        std::string rstr = req.str();
        send(s, rstr.data(), static_cast<int>(rstr.size()), 0);
        std::vector<uint8_t> raw;
        char buf[4096];
        while (raw.size() < maxBodyRead + 2048u) {
            int n = recv(s, buf, sizeof(buf), 0);
            if (n <= 0) break;
            raw.insert(raw.end(), reinterpret_cast<const uint8_t*>(buf), reinterpret_cast<const uint8_t*>(buf) + n);
            const std::string sep = "\r\n\r\n";
            auto it = std::search(raw.begin(), raw.end(), sep.begin(), sep.end());
            if (it != raw.end()) {
                size_t bodyLen = raw.size() - static_cast<size_t>((it + 4) - raw.begin());
                if (bodyLen >= maxBodyRead) break;
            }
        }
        closesocket(s);
        const std::string sep = "\r\n\r\n";
        auto it = std::search(raw.begin(), raw.end(), sep.begin(), sep.end());
        if (it == raw.end()) return { 0, {} };
        std::string hdr(raw.begin(), it);
        int code = 0;
        size_t sp = hdr.find(' ');
        if (sp != std::string::npos) code = std::atoi(hdr.c_str() + sp + 1);
        if (returnHeaders) return { code, raw };
        return { code, std::vector<uint8_t>(it + 4, raw.end()) };
    };

    // 3. Connect synthetic Android XR /xr_view push client
    SOCKET pushSock = connectPort(pPort, 3000);
    if (pushSock == INVALID_SOCKET) {
        serverStop.store(true);
        closesocket(ls);
        pushSrvThread.join();
        hub.stop_media_http_server();
        std::fprintf(stderr, "FAIL [E2ELiveHarness]: push client connect failed\n");
        return 1;
    }
    const std::string pushReq =
        "GET /xr_view?mode=push&w=320&h=240&fps=30&lang=en&headless=1 HTTP/1.1\r\n"
        "Host: 127.0.0.1:" + std::to_string(pPort) + "\r\n"
        "X-Desk2XR-XrView-Client-Caps: audio1,stat1,idr1,lang1\r\n"
        "Connection: keep-alive\r\n\r\n";
    send(pushSock, pushReq.data(), static_cast<int>(pushReq.size()), 0);

    std::string respHdr;
    char chBuf[512];
    while (respHdr.find("\r\n\r\n") == std::string::npos && respHdr.size() < 4096u) {
        int n = recv(pushSock, chBuf, sizeof(chBuf), 0);
        if (n <= 0) break;
        respHdr.append(chBuf, static_cast<size_t>(n));
    }
    std::string respLow = ascii_lower_copy(respHdr);
    if (respHdr.find(" 200 ") == std::string::npos ||
        respLow.find("x-desk2xr-xrview-mode: push") == std::string::npos ||
        respLow.find("audio1") == std::string::npos) {
        std::fprintf(stderr, "FAIL [E2ELiveHarness]: bad /xr_view response headers: %s\n", respHdr.c_str());
        closesocket(pushSock);
        serverStop.store(true);
        closesocket(ls);
        pushSrvThread.join();
        hub.stop_media_http_server();
        return 1;
    }

    // Reverse control reader thread (verifies host sends STAT / IDR)
    std::atomic<bool> gotCtrlLine{ false };
    std::mutex txMtx;
    std::thread rxCtrlThread([&]() {
        std::string acc;
        char rb[256];
        while (!clientDone.load()) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(pushSock, &rfds);
            TIMEVAL tv{ 0, 100000 };
            int rc = select(0, &rfds, nullptr, nullptr, &tv);
            if (rc > 0) {
                int n = recv(pushSock, rb, sizeof(rb), 0);
                if (n <= 0) break;
                acc.append(rb, static_cast<size_t>(n));
                if (acc.find("STAT") != std::string::npos || acc.find("IDR") != std::string::npos) {
                    gotCtrlLine.store(true);
                }
            }
        }
    });

    auto sendKdv1 = [&](uint16_t flags, uint16_t w, uint16_t h, uint16_t reserved, uint64_t ptsUs, const void* data, uint32_t len) {
        KdvHeader kh{};
        kh.magic = KDV1_MAGIC;
        kh.flags = flags;
        kh.width = w;
        kh.height = h;
        kh.reserved = reserved;
        kh.pts_us = ptsUs;
        kh.payload_len = len;
        std::lock_guard<std::mutex> lk(txMtx);
        send(pushSock, reinterpret_cast<const char*>(&kh), sizeof(kh), 0);
        if (len > 0 && data) {
            size_t sent = 0;
            const char* p = static_cast<const char*>(data);
            while (sent < len) {
                int n = send(pushSock, p + sent, static_cast<int>(len - sent), 0);
                if (n <= 0) break;
                sent += static_cast<size_t>(n);
            }
        }
    };

    // Send dynamic language switch packet ("ja")
    const char langJa[2] = { 'j', 'a' };
    sendKdv1(KDV_FLAG_XRVIEW_LANG_UTF8, 0, 0, 0, 0, langJa, 2);

    // Background synthetic A/V pump (30fps H.264 + 20ms stereo 440Hz + mono 880Hz sine waves)
    std::atomic<bool> pumpStop{ false };
    std::thread pumpThread([&]() {
        uint64_t ptsUs = 100000ULL;
        size_t auIdx = 0;
        uint64_t audioFramePos = 0;
        int tick = 0;
        const double kTwoPi = 6.283185307179586;
        while (!pumpStop.load()) {
            // Audio every 20ms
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
            sendKdv1(KDV_FLAG_XRVIEW_AUDIO_PCM, 48000u, 2u, 0x0001u, ptsUs,
                     appStereo.data(), static_cast<uint32_t>(appStereo.size() * sizeof(int16_t)));
            sendKdv1(KDV_FLAG_XRVIEW_AUDIO_PCM, 48000u, 1u, 0x0002u, ptsUs,
                     micMono.data(), static_cast<uint32_t>(micMono.size() * sizeof(int16_t)));

            // Video every ~33ms (alternating ticks)
            if (tick % 2 == 0) {
                const auto& au = aus[auIdx % aus.size()];
                sendKdv1(au.isKey ? 0x0001u : 0x0000u, vw, vh, 0, ptsUs,
                         au.data.data(), static_cast<uint32_t>(au.data.size()));
                ++auIdx;
            }
            ptsUs += 20000ULL;
            ++tick;
            std::this_thread::sleep_for(std::chrono::milliseconds(18));
        }
    });

    // Give the pipeline a moment to ingest IDR + audio jitter cushion
    std::this_thread::sleep_for(std::chrono::milliseconds(300));

    // 4. Verify Content-Type: application/json guard (415) then POST /api/xr_view/mixer
    auto [c415, b415] = httpCall("POST", "/api/xr_view/mixer", "vol_aura_app=50", 64, false, 3000, "text/plain");
    std::string mixerBody = "{\"vol_aura_app\":125,\"vol_aura_mic\":85,\"av_offset_ms\":20,\"recording\":true}";
    auto [cMix, bMix] = httpCall("POST", "/api/xr_view/mixer", mixerBody, 64, false);
    auto [cStat, bStat] = httpCall("GET", "/api/xr_view/status", "", 64, false);
    std::string sStat(bStat.begin(), bStat.end());
    bool mixOk = (c415 == 415 && cMix == 200 && cStat == 200 &&
                  sStat.find("\"active\":true") != std::string::npos &&
                  sStat.find("\"ui_lang\":\"ja\"") != std::string::npos &&
                  sStat.find("\"vol_aura_app\":125") != std::string::npos &&
                  sStat.find("\"vol_aura_mic\":85") != std::string::npos &&
                  sStat.find("\"recording\":true") != std::string::npos);

    // 5. GET /api/xr_view/frame.jpg
    std::pair<int, std::vector<uint8_t>> jpgRes{ 0, {} };
    for (int attempt = 0; attempt < 5; ++attempt) {
        jpgRes = httpCall("GET", "/api/xr_view/frame.jpg?max_edge=320&quality=80", "", 500000, false, 2000);
        if (jpgRes.first == 200 && jpgRes.second.size() > 400 &&
            jpgRes.second[0] == 0xFF && jpgRes.second[1] == 0xD8 && jpgRes.second.back() == 0xD9) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }
    bool jpgOk = (jpgRes.first == 200 && jpgRes.second.size() > 400 &&
                  jpgRes.second[0] == 0xFF && jpgRes.second[1] == 0xD8 && jpgRes.second.back() == 0xD9);

    // 6. GET /api/xr_view/stream.ts (check 0x47 sync bytes at 0, 188, 376)
    auto [cTs, bTs] = httpCall("GET", "/api/xr_view/stream.ts", "", 564, false, 3000);
    bool tsOk = (cTs == 200 && bTs.size() >= 564 &&
                 bTs[0] == 0x47 && bTs[188] == 0x47 && bTs[376] == 0x47);

    // 7. GET /api/xr_view/audio.wav?rate=16000 (verify non-silent PCM16)
    auto [cWav, bWav] = httpCall("GET", "/api/xr_view/audio.wav?rate=16000", "", 3244, false, 3000);
    int maxAbsPcm = 0;
    if (cWav == 200 && bWav.size() >= 3244) {
        const int16_t* pcm = reinterpret_cast<const int16_t*>(bWav.data() + 44);
        size_t ns = (bWav.size() - 44) / 2;
        for (size_t i = 0; i < ns; ++i) {
            maxAbsPcm = std::max(maxAbsPcm, std::abs(static_cast<int>(pcm[i])));
        }
    }
    bool wavOk = (cWav == 200 && bWav.size() >= 3244 && maxAbsPcm > 1000);

    // 8. Live MCP tool calls (status + snapshot + non-silent audio_clip)
    desk2xr_mcp::McpServer mcp(DESK2XR_HOST_VERSION, mPort);
    std::string mStat = mcp.handle_message("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"desk2xr_xr_view_status\",\"arguments\":{}}}");
    std::string mSnap = mcp.handle_message("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"desk2xr_xr_view_snapshot\",\"arguments\":{\"max_edge\":320,\"quality\":80}}}");
    std::string mAud = mcp.handle_message("{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"desk2xr_xr_view_audio_clip\",\"arguments\":{\"duration_ms\":500,\"sample_rate\":16000}}}");
    auto parseRmsDb = [](const std::string& json) -> double {
        size_t p = json.find("rms_dbfs");
        if (p == std::string::npos) return -120.0;
        p = json.find(':', p);
        if (p == std::string::npos) return -120.0;
        return std::atof(json.c_str() + p + 1);
    };
    double mcpRms = parseRmsDb(mAud);
    bool mcpOk = (mStat.find("\\\"active\\\":true") != std::string::npos) &&
                 (mSnap.find("\"type\":\"image\"") != std::string::npos) &&
                 (mSnap.find("\"mimeType\":\"image/jpeg\"") != std::string::npos) &&
                 (mAud.find("\"type\":\"audio\"") != std::string::npos) &&
                 (mcpRms > -45.0);
    // Clean up MCP temp wav file if present
    {
        size_t wp = mAud.find("Desk2XR_mcp_clip_");
        if (wp != std::string::npos) {
            size_t start = mAud.rfind('"', wp);
            size_t we = mAud.find(".wav", wp);
            if (start != std::string::npos && we != std::string::npos) {
                std::string rawPath = mAud.substr(start + 1, (we + 4) - (start + 1));
                std::string unesc;
                for (size_t i = 0; i < rawPath.size(); ++i) {
                    if (rawPath[i] == '\\' && i + 1 < rawPath.size()) { unesc.push_back(rawPath[++i]); }
                    else unesc.push_back(rawPath[i]);
                }
                DeleteFileW(utf8_to_wide(unesc).c_str());
            }
        }
    }

    // Stop recording cleanly while frames are still pumping, fetch last_saved_path, then stop synthetic stream
    std::this_thread::sleep_for(std::chrono::milliseconds(550));
    httpCall("POST", "/api/xr_view/mixer", "{\"recording\":false}", 64, false);
    auto [cEndStat, bEndStat] = httpCall("GET", "/api/xr_view/status", "", 64, false);
    std::string sEndStat(bEndStat.begin(), bEndStat.end());
    std::wstring mp4PathW;
    {
        const std::string key = "\"last_saved_path\":\"";
        size_t p = sEndStat.find(key);
        if (p != std::string::npos) {
            p += key.size();
            std::string unesc;
            while (p < sEndStat.size() && sEndStat[p] != '"') {
                if (sEndStat[p] == '\\' && p + 1 < sEndStat.size()) {
                    ++p;
                    unesc.push_back(sEndStat[p]);
                } else {
                    unesc.push_back(sEndStat[p]);
                }
                ++p;
            }
            mp4PathW = utf8_to_wide(unesc);
        }
    }
    pumpStop.store(true);
    if (pumpThread.joinable()) pumpThread.join();
    sendKdv1(KDV_FLAG_HOST_SHUTDOWN, 0, 0, 0, 0, nullptr, 0);
    clientDone.store(true);
    shutdown(pushSock, SD_BOTH);
    closesocket(pushSock);
    if (rxCtrlThread.joinable()) rxCtrlThread.join();
    closesocket(ls);
    if (pushSrvThread.joinable()) pushSrvThread.join();
    hub.stop_media_http_server();

    // 9. Verify recorded fMP4 file has ftyp/moov/moof and playable video+audio via Media Foundation
    bool mp4Ok = false;
    size_t mp4Size = 0;
    if (!mp4PathW.empty()) {
        std::ifstream ifs(mp4PathW.c_str(), std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        mp4Size = bytes.size();
        if (mp4Size > 1024u &&
            bytes.find("ftyp") != std::string::npos &&
            bytes.find("moov") != std::string::npos &&
            bytes.find("moof") != std::string::npos) {
            winrt::com_ptr<IMFSourceReader> sr;
            if (SUCCEEDED(MFCreateSourceReaderFromURL(mp4PathW.c_str(), nullptr, sr.put())) && sr) {
                winrt::com_ptr<IMFMediaType> vt, at;
                bool hasV = SUCCEEDED(sr->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, vt.put()));
                bool hasA = SUCCEEDED(sr->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, at.put()));
                mp4Ok = hasV && hasA;
            }
        }
        DeleteFileW(mp4PathW.c_str());
    }

    if (!mixOk || !jpgOk || !tsOk || !wavOk || !mcpOk || !mp4Ok || !gotCtrlLine.load()) {
        std::fprintf(stderr,
            "FAIL [E2ELiveHarness]: mix=%d jpg=%d(%zu) ts=%d(%zu) wav=%d(peak=%d) mcp=%d(rms=%.1f) mp4=%d(%zu) ctrl=%d\n",
            mixOk ? 1 : 0,
            jpgOk ? 1 : 0, jpgRes.second.size(),
            tsOk ? 1 : 0, bTs.size(),
            wavOk ? 1 : 0, maxAbsPcm,
            mcpOk ? 1 : 0, mcpRms,
            mp4Ok ? 1 : 0, mp4Size,
            gotCtrlLine.load() ? 1 : 0);
        return 1;
    }

    std::printf("PASS [E2ELiveHarness]: /xr_view push (H.264+lang+stereo+mic), POST /mixer, JPEG(%zuB), MPEG-TS, WAV(peak=%d), live MCP(rms=%.1fdBFS), reverse STAT/IDR, and 2-track fMP4(%zuB) verified\n",
                jpgRes.second.size(), maxAbsPcm, mcpRms, mp4Size);
    return 0;
}

} // namespace desk2xr
