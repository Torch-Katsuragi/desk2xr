#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <winrt/base.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

#pragma pack(push, 1)
struct KdaHeader {
    uint32_t magic;       // 0x4B444131 ("KDA1")
    uint16_t type;        // 1 = Speaker PCM16 48kHz Stereo (PC->AURA), 2 = Mic PCM16 48kHz Mono (AURA->PC)
    uint16_t payload_len; // bytes following header
};
static_assert(sizeof(KdaHeader) == 8, "KdaHeader must be 8 bytes");
#pragma pack(pop)

constexpr uint32_t KDA1_MAGIC = 0x4B444131u;

// Undocumented Windows IPolicyConfig interface for switching default audio endpoints
struct DECLSPEC_UUID("f8679f50-850a-41cf-9c72-430f290290c8") IPolicyConfig : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, WAVEFORMATEX*, WAVEFORMATEX*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, struct DeviceShareMode*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, struct DeviceShareMode*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR wszDeviceId, ERole role) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};

static const CLSID CLSID_PolicyConfigClient = {
    0x870af99c, 0x171d, 0x4f9e, { 0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9 }
};

inline std::wstring get_endpoint_friendly_name(IMMDevice* dev) {
    if (!dev) return {};
    winrt::com_ptr<IPropertyStore> ps;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, ps.put())) || !ps) return {};
    PROPVARIANT pv{};
    PropVariantInit(&pv);
    std::wstring out;
    if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) {
        out = pv.pwszVal;
    }
    PropVariantClear(&pv);
    return out;
}

inline std::wstring find_audio_endpoint_id(IMMDeviceEnumerator* en, EDataFlow flow, const wchar_t* nameSubstr) {
    if (!en || !nameSubstr) return {};
    winrt::com_ptr<IMMDeviceCollection> col;
    if (FAILED(en->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, col.put())) || !col) return {};
    UINT cnt = 0;
    col->GetCount(&cnt);
    for (UINT i = 0; i < cnt; ++i) {
        winrt::com_ptr<IMMDevice> d;
        if (FAILED(col->Item(i, d.put())) || !d) continue;
        std::wstring fname = get_endpoint_friendly_name(d.get());
        if (fname.find(nameSubstr) != std::wstring::npos) {
            LPWSTR id = nullptr;
            if (SUCCEEDED(d->GetId(&id)) && id) {
                std::wstring res(id);
                CoTaskMemFree(id);
                return res;
            }
        }
    }
    return {};
}

inline std::wstring get_default_endpoint_id(IMMDeviceEnumerator* en, EDataFlow flow) {
    if (!en) return {};
    winrt::com_ptr<IMMDevice> d;
    if (FAILED(en->GetDefaultAudioEndpoint(flow, eConsole, d.put())) || !d) return {};
    LPWSTR id = nullptr;
    std::wstring res;
    if (SUCCEEDED(d->GetId(&id)) && id) {
        res = id;
        CoTaskMemFree(id);
    }
    return res;
}

inline bool set_default_endpoint_all_roles(const std::wstring& devId) {
    if (devId.empty()) return false;
    winrt::com_ptr<IPolicyConfig> pc;
    if (FAILED(CoCreateInstance(CLSID_PolicyConfigClient, nullptr, CLSCTX_ALL, __uuidof(IPolicyConfig), pc.put_void())) || !pc) {
        return false;
    }
    HRESULT hr1 = pc->SetDefaultEndpoint(devId.c_str(), eConsole);
    pc->SetDefaultEndpoint(devId.c_str(), eMultimedia);
    pc->SetDefaultEndpoint(devId.c_str(), eCommunications);
    return SUCCEEDED(hr1);
}

class ScopedAudioEndpointSwitch {
public:
    ScopedAudioEndpointSwitch(bool mutePc, bool enableMic) {
        winrt::com_ptr<IMMDeviceEnumerator> en;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.put()))) || !en) {
            return;
        }
        if (mutePc) {
            std::wstring steamSpk = find_audio_endpoint_id(en.get(), eRender, L"Steam Streaming Speakers");
            if (!steamSpk.empty()) {
                std::wstring curSpk = get_default_endpoint_id(en.get(), eRender);
                if (!curSpk.empty() && curSpk != steamSpk) {
                    if (set_default_endpoint_all_roles(steamSpk)) {
                        m_origRenderId = curSpk;
                        std::printf("[audio] Switched default speaker to Steam Streaming Speakers (PC muted)\n");
                    }
                }
            }
        }
        if (enableMic) {
            std::wstring steamMic = find_audio_endpoint_id(en.get(), eCapture, L"Steam Streaming Microphone");
            if (!steamMic.empty()) {
                std::wstring curMic = get_default_endpoint_id(en.get(), eCapture);
                if (!curMic.empty() && curMic != steamMic) {
                    if (set_default_endpoint_all_roles(steamMic)) {
                        m_origCaptureId = curMic;
                        std::printf("[audio] Switched default mic to Steam Streaming Microphone\n");
                    }
                }
            }
        }
        std::fflush(stdout);
    }

    ~ScopedAudioEndpointSwitch() { restore_all(); }

    void restore_all() {
        if (!m_origRenderId.empty()) {
            set_default_endpoint_all_roles(m_origRenderId);
            std::printf("[audio] Restored original PC speaker endpoint\n");
            m_origRenderId.clear();
        }
        if (!m_origCaptureId.empty()) {
            set_default_endpoint_all_roles(m_origCaptureId);
            std::printf("[audio] Restored original PC mic endpoint\n");
            m_origCaptureId.clear();
        }
        std::fflush(stdout);
    }

private:
    std::wstring m_origRenderId;
    std::wstring m_origCaptureId;
};

inline bool send_all_audio(SOCKET s, const void* data, size_t len) {
    const char* p = static_cast<const char*>(data);
    size_t sent = 0;
    while (sent < len) {
        int n = send(s, p + sent, static_cast<int>(len - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

inline bool recv_exact_audio(SOCKET s, void* dst, size_t len) {
    char* p = static_cast<char*>(dst);
    size_t got = 0;
    while (got < len) {
        int n = recv(s, p + got, static_cast<int>(len - got), 0);
        if (n <= 0) return false;
        got += static_cast<size_t>(n);
    }
    return true;
}

class AudioSessionHandler {
public:
    static void run(SOCKET s, bool enableSpk, bool enableMic, bool mutePc,
                    std::atomic<bool>& sessionAlive, std::atomic<bool>& serverStop) {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            ScopedAudioEndpointSwitch epSwitch(mutePc && enableSpk, enableMic);

            std::thread spkThread;
            std::thread micThread;

            if (enableSpk) {
                spkThread = std::thread([&]() {
                    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                    speaker_loopback_loop(s, sessionAlive, serverStop);
                    CoUninitialize();
                });
            }

            if (enableMic) {
                micThread = std::thread([&]() {
                    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                    mic_inject_loop(s, sessionAlive, serverStop);
                    CoUninitialize();
                });
            }

            // If mic isn't enabled, wait for socket close on recv
            if (!enableMic) {
                char tmp[64];
                while (sessionAlive.load() && !serverStop.load()) {
                    int n = recv(s, tmp, sizeof(tmp), 0);
                    if (n <= 0) break;
                }
                sessionAlive.store(false);
            }

            if (micThread.joinable()) micThread.join();
            sessionAlive.store(false);
            if (spkThread.joinable()) spkThread.join();
        }
        CoUninitialize();
    }

private:
    static int16_t float_to_pcm16(float v) {
        float clamped = std::max(-1.0f, std::min(1.0f, v));
        return static_cast<int16_t>(std::lrintf(clamped * 32767.0f));
    }

    static void speaker_loopback_loop(SOCKET s, std::atomic<bool>& sessionAlive, std::atomic<bool>& serverStop) {
        winrt::com_ptr<IMMDeviceEnumerator> en;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.put()))) || !en) {
            return;
        }

        while (sessionAlive.load() && !serverStop.load()) {
            winrt::com_ptr<IMMDevice> dev;
            if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, dev.put())) || !dev) {
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                continue;
            }
            LPWSTR devIdW = nullptr;
            std::wstring curDevId;
            if (SUCCEEDED(dev->GetId(&devIdW)) && devIdW) {
                curDevId = devIdW;
                CoTaskMemFree(devIdW);
            }

            // 1. Silent keepalive render client so WASAPI loopback keeps clocking
            winrt::com_ptr<IAudioClient> silenceClient;
            winrt::com_ptr<IAudioRenderClient> silenceRender;
            WAVEFORMATEX* silWf = nullptr;
            if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, silenceClient.put_void())) && silenceClient) {
                if (SUCCEEDED(silenceClient->GetMixFormat(&silWf)) && silWf) {
                    if (SUCCEEDED(silenceClient->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, silWf, nullptr))) {
                        silenceClient->GetService(IID_PPV_ARGS(silenceRender.put()));
                        UINT32 bufFrames = 0;
                        silenceClient->GetBufferSize(&bufFrames);
                        BYTE* pData = nullptr;
                        if (silenceRender && bufFrames > 0 && SUCCEEDED(silenceRender->GetBuffer(bufFrames, &pData))) {
                            silenceRender->ReleaseBuffer(bufFrames, AUDCLNT_BUFFERFLAGS_SILENT);
                        }
                        silenceClient->Start();
                    }
                    CoTaskMemFree(silWf);
                }
            }

            // 2. Loopback capture client
            winrt::com_ptr<IAudioClient> capClient;
            winrt::com_ptr<IAudioCaptureClient> capService;
            WAVEFORMATEX* wf = nullptr;
            if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, capClient.put_void())) || !capClient) {
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                continue;
            }
            if (FAILED(capClient->GetMixFormat(&wf)) || !wf) {
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                continue;
            }
            HRESULT hrInit = capClient->Initialize(
                AUDCLNT_SHAREMODE_SHARED,
                AUDCLNT_STREAMFLAGS_LOOPBACK,
                400000, // 40ms
                0,
                wf,
                nullptr
            );
            if (FAILED(hrInit) || FAILED(capClient->GetService(IID_PPV_ARGS(capService.put()))) || !capService) {
                CoTaskMemFree(wf);
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                continue;
            }

            uint32_t srcRate = wf->nSamplesPerSec;
            uint16_t srcCh = wf->nChannels;
            bool isFloat = (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
                (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->wBitsPerSample == 32);
            CoTaskMemFree(wf);

            capClient->Start();

            std::vector<int16_t> outPcm;
            outPcm.reserve(960 * 2); // 20ms @ 48kHz stereo
            auto lastEpCheck = std::chrono::steady_clock::now();

            while (sessionAlive.load() && !serverStop.load()) {
                if (silenceClient && silenceRender) {
                    UINT32 pad = 0, tot = 0;
                    if (SUCCEEDED(silenceClient->GetBufferSize(&tot)) && SUCCEEDED(silenceClient->GetCurrentPadding(&pad))) {
                        UINT32 avail = (tot > pad) ? (tot - pad) : 0;
                        if (avail > 0) {
                            BYTE* sp = nullptr;
                            if (SUCCEEDED(silenceRender->GetBuffer(avail, &sp))) {
                                silenceRender->ReleaseBuffer(avail, AUDCLNT_BUFFERFLAGS_SILENT);
                            }
                        }
                    }
                }

                UINT32 pktFrames = 0;
                if (FAILED(capService->GetNextPacketSize(&pktFrames))) break;
                if (pktFrames == 0) {
                    auto now = std::chrono::steady_clock::now();
                    if ((now - lastEpCheck) > std::chrono::seconds(1)) {
                        lastEpCheck = now;
                        if (get_default_endpoint_id(en.get(), eRender) != curDevId) {
                            break; // Default speaker changed; reopen seamlessly
                        }
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    continue;
                }

                while (pktFrames > 0 && sessionAlive.load() && !serverStop.load()) {
                    BYTE* pData = nullptr;
                    UINT32 numFrames = 0;
                    DWORD flags = 0;
                    if (FAILED(capService->GetBuffer(&pData, &numFrames, &flags, nullptr, nullptr))) {
                        pktFrames = 0;
                        break;
                    }

                    bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !pData;
                    if (srcRate == 48000) {
                        for (UINT32 i = 0; i < numFrames; ++i) {
                            int16_t l = 0, r = 0;
                            if (!silent) {
                                if (isFloat) {
                                    const float* fp = reinterpret_cast<const float*>(pData) + i * srcCh;
                                    l = float_to_pcm16(fp[0]);
                                    r = float_to_pcm16(srcCh > 1 ? fp[1] : fp[0]);
                                } else {
                                    const int16_t* ip = reinterpret_cast<const int16_t*>(pData) + i * srcCh;
                                    l = ip[0];
                                    r = (srcCh > 1) ? ip[1] : ip[0];
                                }
                            }
                            outPcm.push_back(l);
                            outPcm.push_back(r);
                        }
                    } else {
                        uint32_t outCount = static_cast<uint32_t>((static_cast<uint64_t>(numFrames) * 48000ULL) / srcRate);
                        for (uint32_t j = 0; j < outCount; ++j) {
                            uint32_t si = std::min<uint32_t>(numFrames - 1, static_cast<uint32_t>((static_cast<uint64_t>(j) * srcRate) / 48000ULL));
                            int16_t l = 0, r = 0;
                            if (!silent) {
                                if (isFloat) {
                                    const float* fp = reinterpret_cast<const float*>(pData) + si * srcCh;
                                    l = float_to_pcm16(fp[0]);
                                    r = float_to_pcm16(srcCh > 1 ? fp[1] : fp[0]);
                                } else {
                                    const int16_t* ip = reinterpret_cast<const int16_t*>(pData) + si * srcCh;
                                    l = ip[0];
                                    r = (srcCh > 1) ? ip[1] : ip[0];
                                }
                            }
                            outPcm.push_back(l);
                            outPcm.push_back(r);
                        }
                    }

                    capService->ReleaseBuffer(numFrames);

                    while (outPcm.size() >= 960 * 2) {
                        const size_t chunkSamples = 960 * 2;
                        const uint16_t chunkBytes = static_cast<uint16_t>(chunkSamples * sizeof(int16_t));
                        KdaHeader hdr{ KDA1_MAGIC, 1, chunkBytes };
                        if (!send_all_audio(s, &hdr, sizeof(hdr)) || !send_all_audio(s, outPcm.data(), chunkBytes)) {
                            sessionAlive.store(false);
                            break;
                        }
                        outPcm.erase(outPcm.begin(), outPcm.begin() + chunkSamples);
                    }
                    if (!sessionAlive.load()) break;
                    if (FAILED(capService->GetNextPacketSize(&pktFrames))) break;
                }
            }

            capClient->Stop();
            if (silenceClient) silenceClient->Stop();
        }
    }

    static void mic_inject_loop(SOCKET s, std::atomic<bool>& sessionAlive, std::atomic<bool>& serverStop) {
        winrt::com_ptr<IMMDeviceEnumerator> en;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.put()))) || !en) {
            return;
        }
        std::wstring steamMicRenderId = find_audio_endpoint_id(en.get(), eRender, L"Steam Streaming Microphone");
        winrt::com_ptr<IMMDevice> dev;
        winrt::com_ptr<IAudioClient> renderClient;
        winrt::com_ptr<IAudioRenderClient> renderService;
        uint32_t dstRate = 48000;
        uint16_t dstCh = 2;
        bool isFloat = true;
        UINT32 bufFrames = 0;

        if (!steamMicRenderId.empty() && SUCCEEDED(en->GetDevice(steamMicRenderId.c_str(), dev.put())) && dev) {
            if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, renderClient.put_void())) && renderClient) {
                WAVEFORMATEX* wf = nullptr;
                if (SUCCEEDED(renderClient->GetMixFormat(&wf)) && wf) {
                    if (SUCCEEDED(renderClient->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 500000, 0, wf, nullptr))) {
                        if (SUCCEEDED(renderClient->GetService(IID_PPV_ARGS(renderService.put()))) && renderService) {
                            renderClient->GetBufferSize(&bufFrames);
                            dstRate = wf->nSamplesPerSec;
                            dstCh = wf->nChannels;
                            isFloat = (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
                                (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->wBitsPerSample == 32);
                            renderClient->Start();
                        }
                    }
                    CoTaskMemFree(wf);
                }
            }
        }

        std::vector<uint8_t> payload;
        while (sessionAlive.load() && !serverStop.load()) {
            KdaHeader hdr{};
            if (!recv_exact_audio(s, &hdr, sizeof(hdr))) {
                sessionAlive.store(false);
                break;
            }
            if (hdr.magic != KDA1_MAGIC || hdr.payload_len > 32768) {
                sessionAlive.store(false);
                break;
            }
            payload.resize(hdr.payload_len);
            if (hdr.payload_len > 0 && !recv_exact_audio(s, payload.data(), hdr.payload_len)) {
                sessionAlive.store(false);
                break;
            }
            if (hdr.type != 2 || !renderClient || !renderService || hdr.payload_len < 2) continue;

            const int16_t* monoIn = reinterpret_cast<const int16_t*>(payload.data());
            uint32_t inSamples = hdr.payload_len / sizeof(int16_t);
            uint32_t outFrames = (dstRate == 48000)
                ? inSamples
                : static_cast<uint32_t>((static_cast<uint64_t>(inSamples) * dstRate) / 48000ULL);
            if (outFrames == 0) continue;

            UINT32 pad = 0;
            if (FAILED(renderClient->GetCurrentPadding(&pad))) continue;
            UINT32 avail = (bufFrames > pad) ? (bufFrames - pad) : 0;
            UINT32 writeFrames = std::min(avail, outFrames);
            if (writeFrames == 0) continue;

            BYTE* pOut = nullptr;
            if (SUCCEEDED(renderService->GetBuffer(writeFrames, &pOut)) && pOut) {
                for (UINT32 i = 0; i < writeFrames; ++i) {
                    uint32_t si = (dstRate == 48000)
                        ? i
                        : std::min<uint32_t>(inSamples - 1, static_cast<uint32_t>((static_cast<uint64_t>(i) * 48000ULL) / dstRate));
                    int16_t s16 = monoIn[si];
                    float sf = static_cast<float>(s16) / 32768.0f;
                    if (isFloat) {
                        float* fp = reinterpret_cast<float*>(pOut) + i * dstCh;
                        for (uint16_t c = 0; c < dstCh; ++c) fp[c] = sf;
                    } else {
                        int16_t* ip = reinterpret_cast<int16_t*>(pOut) + i * dstCh;
                        for (uint16_t c = 0; c < dstCh; ++c) ip[c] = s16;
                    }
                }
                renderService->ReleaseBuffer(writeFrames, 0);
            }
        }

        if (renderClient) renderClient->Stop();
    }
};

} // namespace desk2xr
