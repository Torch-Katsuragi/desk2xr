#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmreg.h>
#include <winrt/base.h>

#include "logger_win.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

// Allows XrMediaHub to tap incoming AURA microphone PCM (KDA1 type=2) even when no
// virtual microphone driver (Steam Streaming Microphone / VB-Cable) is installed.
class XrAudioTapRegistry {
public:
    using LegacyMicCb = std::function<void(const int16_t* monoSamples, size_t sampleCount)>;

    static void set_legacy_mic_callback(LegacyMicCb cb) {
        std::lock_guard<std::mutex> lk(mutex());
        callback() = std::move(cb);
    }

    static void notify_legacy_mic_pcm16_mono(const int16_t* monoSamples, size_t sampleCount) {
        if (!monoSamples || sampleCount == 0) return;
        LegacyMicCb cb;
        {
            std::lock_guard<std::mutex> lk(mutex());
            cb = callback();
        }
        if (cb) cb(monoSamples, sampleCount);
    }

    static void set_vr_mic_muted(bool muted) noexcept {
        vr_mic_muted_flag().store(muted, std::memory_order_release);
    }

    static bool is_vr_mic_muted() noexcept {
        return vr_mic_muted_flag().load(std::memory_order_acquire);
    }

private:
    static std::atomic<bool>& vr_mic_muted_flag() noexcept {
        static std::atomic<bool> f{ false };
        return f;
    }
    static std::mutex& mutex() {
        static std::mutex m;
        return m;
    }
    static LegacyMicCb& callback() {
        static LegacyMicCb c;
        return c;
    }
};

#pragma pack(push, 1)
struct KdaHeader {
    uint32_t magic;       // 0x4B444131 ("KDA1")
    uint16_t type;        // 0 = Heartbeat, 1 = Speaker PCM16 48kHz Stereo, 2 = Mic PCM16 48kHz Mono, 3 = Speaker Float32 48kHz Stereo, 4 = RouteControl JSON (C2H), 5 = RouteMap JSON (H2C)
    uint16_t payload_len; // bytes following header
};
static_assert(sizeof(KdaHeader) == 8, "KdaHeader must be 8 bytes");

struct Kda2Header {
    uint32_t magic;       // 0x4B444132 ("KDA2")
    uint16_t type;        // 1 = PCM16 48kHz Stereo, 3 = Float32 48kHz Stereo, 6 = Route Silent/DTX (payload_len=0)
    uint16_t payload_len; // bytes following header
    uint32_t route_id;    // 0 = residual mix, 1..N = per-app route ID
};
static_assert(sizeof(Kda2Header) == 12, "Kda2Header must be 12 bytes");
#pragma pack(pop)

constexpr uint32_t KDA1_MAGIC = 0x4B444131u;
constexpr uint32_t KDA2_MAGIC = 0x4B444132u;
constexpr uint16_t KDA_TYPE_HEARTBEAT = 0u;
constexpr uint16_t KDA_TYPE_SPEAKER_PCM16 = 1u;
constexpr uint16_t KDA_TYPE_MIC_PCM16 = 2u;
constexpr uint16_t KDA_TYPE_SPEAKER_F32 = 3u;
constexpr uint16_t KDA_TYPE_ROUTE_CONTROL = 4u;
constexpr uint16_t KDA_TYPE_ROUTE_MAP = 5u;
constexpr uint16_t KDA_TYPE_ROUTE_SILENT = 6u;

inline float sanitize_audio_float(float v) {
    return std::isfinite(v) ? std::clamp(v, -4.0f, 4.0f) : 0.0f;
}

inline float catmull_rom_audio(float p0, float p1, float p2, float p3, float t) {
    float c0 = p1;
    float c1 = 0.5f * (p2 - p0);
    float c2 = p0 - 2.5f * p1 + 2.0f * p2 - 0.5f * p3;
    float c3 = 0.5f * (p3 - p0) + 1.5f * (p1 - p2);
    return sanitize_audio_float(((c3 * t + c2) * t + c1) * t + c0);
}

inline int16_t float_to_pcm16_soft(float v) {
    float x = sanitize_audio_float(v);
    float ax = std::fabs(x);
    if (ax > 0.96f) {
        float sgn = (x >= 0.0f) ? 1.0f : -1.0f;
        x = sgn * (0.96f + 0.0399f * std::tanh((ax - 0.96f) / 0.0399f));
    }
    long s = std::lrintf(x * 32767.0f);
    if (s > 32767L) s = 32767L;
    if (s < -32768L) s = -32768L;
    return static_cast<int16_t>(s);
}

inline void append_float32_frames(
    const BYTE* pData, UINT32 numFrames, bool silent,
    uint32_t srcRate, uint16_t srcCh, bool isFloat,
    std::vector<float>& outFloat
) {
    if (numFrames == 0) return;
    if (silent || !pData || srcCh == 0) {
        uint32_t outCount = (srcRate == 48000 || srcRate == 0)
            ? numFrames
            : static_cast<uint32_t>((static_cast<uint64_t>(numFrames) * 48000ULL) / srcRate);
        outFloat.insert(outFloat.end(), static_cast<size_t>(outCount) * 2u, 0.0f);
        return;
    }

    auto readSample = [&](UINT32 idx, uint16_t ch) -> float {
        UINT32 cIdx = std::min<UINT32>(idx, numFrames - 1);
        uint16_t useCh = (ch < srcCh) ? ch : 0;
        if (isFloat) {
            const float* fp = reinterpret_cast<const float*>(pData) + static_cast<size_t>(cIdx) * srcCh;
            return sanitize_audio_float(fp[useCh]);
        } else {
            const int16_t* ip = reinterpret_cast<const int16_t*>(pData) + static_cast<size_t>(cIdx) * srcCh;
            return static_cast<float>(ip[useCh]) / 32768.0f;
        }
    };

    if (srcRate == 48000 || srcRate == 0) {
        outFloat.reserve(outFloat.size() + static_cast<size_t>(numFrames) * 2u);
        for (UINT32 i = 0; i < numFrames; ++i) {
            float l = readSample(i, 0);
            float r = (srcCh > 1) ? readSample(i, 1) : l;
            outFloat.push_back(l);
            outFloat.push_back(r);
        }
    } else {
        uint32_t outCount = static_cast<uint32_t>((static_cast<uint64_t>(numFrames) * 48000ULL) / srcRate);
        outFloat.reserve(outFloat.size() + static_cast<size_t>(outCount) * 2u);
        double ratio = static_cast<double>(srcRate) / 48000.0;
        for (uint32_t j = 0; j < outCount; ++j) {
            double pos = static_cast<double>(j) * ratio;
            UINT32 i0 = std::min<UINT32>(numFrames - 1, static_cast<UINT32>(pos));
            float t = static_cast<float>(pos - static_cast<double>(i0));
            UINT32 im1 = (i0 > 0) ? (i0 - 1) : 0;
            UINT32 i1 = std::min<UINT32>(numFrames - 1, i0 + 1);
            UINT32 i2 = std::min<UINT32>(numFrames - 1, i0 + 2);
            float l = catmull_rom_audio(readSample(im1, 0), readSample(i0, 0), readSample(i1, 0), readSample(i2, 0), t);
            float r = (srcCh > 1)
                ? catmull_rom_audio(readSample(im1, 1), readSample(i0, 1), readSample(i1, 1), readSample(i2, 1), t)
                : l;
            outFloat.push_back(l);
            outFloat.push_back(r);
        }
    }
}

inline void append_pcm16_frames_cubic(
    const BYTE* pData, UINT32 numFrames, bool silent,
    uint32_t srcRate, uint16_t srcCh, bool isFloat,
    std::vector<int16_t>& outPcm
) {
    if (numFrames == 0) return;
    if (silent || !pData || srcCh == 0) {
        uint32_t outCount = (srcRate == 48000 || srcRate == 0)
            ? numFrames
            : static_cast<uint32_t>((static_cast<uint64_t>(numFrames) * 48000ULL) / srcRate);
        outPcm.insert(outPcm.end(), static_cast<size_t>(outCount) * 2u, static_cast<int16_t>(0));
        return;
    }
    if (srcRate == 48000 || srcRate == 0) {
        outPcm.reserve(outPcm.size() + static_cast<size_t>(numFrames) * 2u);
        for (UINT32 i = 0; i < numFrames; ++i) {
            int16_t l = 0, r = 0;
            if (isFloat) {
                const float* fp = reinterpret_cast<const float*>(pData) + static_cast<size_t>(i) * srcCh;
                l = float_to_pcm16_soft(fp[0]);
                r = float_to_pcm16_soft(srcCh > 1 ? fp[1] : fp[0]);
            } else {
                const int16_t* ip = reinterpret_cast<const int16_t*>(pData) + static_cast<size_t>(i) * srcCh;
                l = ip[0];
                r = (srcCh > 1) ? ip[1] : ip[0];
            }
            outPcm.push_back(l);
            outPcm.push_back(r);
        }
    } else {
        std::vector<float> tmp;
        append_float32_frames(pData, numFrames, false, srcRate, srcCh, isFloat, tmp);
        outPcm.reserve(outPcm.size() + tmp.size());
        for (float v : tmp) {
            outPcm.push_back(float_to_pcm16_soft(v));
        }
    }
}

inline bool test_audio_float32_pipeline() {
    // 1) 48kHz stereo float32 passthrough preserves true peaks (>1.0f) and sanitizes NaN/Inf
    const float src48[8] = {
        1.12f, -1.08f,
        std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
        0.5f, -0.5f,
        -std::numeric_limits<float>::infinity(), 0.25f
    };
    std::vector<float> out48;
    append_float32_frames(reinterpret_cast<const BYTE*>(src48), 4, false, 48000, 2, true, out48);
    if (out48.size() != 8) return false;
    if (std::fabs(out48[0] - 1.12f) > 1e-6f || std::fabs(out48[1] + 1.08f) > 1e-6f) return false;
    if (out48[2] != 0.0f || out48[3] != 0.0f || out48[6] != 0.0f) return false;
    if (std::fabs(out48[4] - 0.5f) > 1e-6f || std::fabs(out48[7] - 0.25f) > 1e-6f) return false;

    // 2) 44.1kHz -> 48kHz Catmull-Rom cubic resampling check on 1kHz stereo sine
    std::vector<float> src44(441 * 2);
    for (int i = 0; i < 441; ++i) {
        float s = static_cast<float>(std::sin(2.0 * 3.14159265358979323846 * 1000.0 * i / 44100.0) * 0.8);
        src44[i * 2] = s;
        src44[i * 2 + 1] = -s;
    }
    std::vector<float> out48r;
    append_float32_frames(reinterpret_cast<const BYTE*>(src44.data()), 441, false, 44100, 2, true, out48r);
    if (out48r.size() != 480 * 2) return false;
    float maxStep = 0.0f;
    float prev = out48r[0];
    for (size_t i = 0; i < out48r.size(); i += 2) {
        if (!std::isfinite(out48r[i]) || !std::isfinite(out48r[i + 1])) return false;
        maxStep = std::max(maxStep, std::fabs(out48r[i] - prev));
        prev = out48r[i];
    }
    if (maxStep > 0.20f) return false;

    // 3) Legacy PCM16 soft-knee check: linear at 0.5f, soft-limited (no wrap) at +1.15f
    int16_t sLin = float_to_pcm16_soft(0.5f);
    int16_t sOver = float_to_pcm16_soft(1.15f);
    int16_t sNegOver = float_to_pcm16_soft(-1.15f);
    if (std::abs(static_cast<int>(sLin) - 16384) > 2) return false;
    if (sOver < 31400 || sOver > 32767) return false;
    if (sNegOver > -31400 || sNegOver < -32768) return false;
    return true;
}

#ifndef VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK
#define VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK L"VAD\\Process_Loopback"
#endif

// Local ABI-identical definitions so process loopback builds regardless of NTDDI_VERSION.
enum D2XR_PROCESS_LOOPBACK_MODE {
    D2XR_PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE = 0,
    D2XR_PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE = 1
};
struct D2XR_AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS {
    DWORD TargetProcessId;
    D2XR_PROCESS_LOOPBACK_MODE ProcessLoopbackMode;
};
enum D2XR_AUDIOCLIENT_ACTIVATION_TYPE {
    D2XR_AUDIOCLIENT_ACTIVATION_TYPE_DEFAULT = 0,
    D2XR_AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK = 1
};
struct D2XR_AUDIOCLIENT_ACTIVATION_PARAMS {
    D2XR_AUDIOCLIENT_ACTIVATION_TYPE ActivationType;
    union {
        D2XR_AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS ProcessLoopbackParams;
    };
};

struct ProcessLoopbackActivationHandler
    : winrt::implements<ProcessLoopbackActivationHandler, IActivateAudioInterfaceCompletionHandler> {
    HANDLE doneEvent = nullptr;
    HRESULT activateHr = E_FAIL;
    winrt::com_ptr<IAudioClient> client;

    explicit ProcessLoopbackActivationHandler(HANDLE ev) : doneEvent(ev) {}

    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) noexcept override {
        if (op) {
            HRESULT hrAct = E_FAIL;
            winrt::com_ptr<IUnknown> unk;
            if (SUCCEEDED(op->GetActivateResult(&hrAct, unk.put())) && SUCCEEDED(hrAct) && unk) {
                unk.as(__uuidof(IAudioClient), client.put_void());
                activateHr = client ? S_OK : E_NOINTERFACE;
            } else {
                activateHr = FAILED(hrAct) ? hrAct : E_FAIL;
            }
        }
        if (doneEvent) {
            SetEvent(doneEvent);
        }
        return S_OK;
    }
};

// Opens pre-volume/pre-mute Windows 10/11 process loopback (48 kHz stereo float32).
inline bool try_open_process_loopback(
    winrt::com_ptr<IAudioClient>& outClient,
    winrt::com_ptr<IAudioCaptureClient>& outCap,
    HANDLE& outSampleEvent,
    DWORD targetPid = GetCurrentProcessId(),
    D2XR_PROCESS_LOOPBACK_MODE mode = D2XR_PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE
) {
    outClient = nullptr;
    outCap = nullptr;
    outSampleEvent = nullptr;

    using ActivateAudioInterfaceAsyncFn = HRESULT(STDAPICALLTYPE*)(
        LPCWSTR,
        REFIID,
        PROPVARIANT*,
        IActivateAudioInterfaceCompletionHandler*,
        IActivateAudioInterfaceAsyncOperation**
    );
    static ActivateAudioInterfaceAsyncFn fn = []() -> ActivateAudioInterfaceAsyncFn {
        HMODULE hMod = LoadLibraryW(L"Mmdevapi.dll");
        return hMod
            ? reinterpret_cast<ActivateAudioInterfaceAsyncFn>(GetProcAddress(hMod, "ActivateAudioInterfaceAsync"))
            : nullptr;
    }();
    if (!fn) return false;

    D2XR_AUDIOCLIENT_ACTIVATION_PARAMS params{};
    params.ActivationType = D2XR_AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.TargetProcessId = targetPid;
    params.ProcessLoopbackParams.ProcessLoopbackMode = mode;

    PROPVARIANT pv{};
    PropVariantInit(&pv);
    pv.vt = VT_BLOB;
    pv.blob.cbSize = sizeof(params);
    pv.blob.pBlobData = reinterpret_cast<BYTE*>(&params);

    HANDLE doneEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!doneEv) return false;

    auto handler = winrt::make_self<ProcessLoopbackActivationHandler>(doneEv);
    winrt::com_ptr<IActivateAudioInterfaceAsyncOperation> asyncOp;
    HRESULT hr = fn(
        VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK,
        __uuidof(IAudioClient),
        &pv,
        handler.get(),
        asyncOp.put()
    );
    if (FAILED(hr)) {
        CloseHandle(doneEv);
        return false;
    }

    DWORD waitRc = WaitForSingleObject(doneEv, 2000);
    CloseHandle(doneEv);
    if (waitRc != WAIT_OBJECT_0 || FAILED(handler->activateHr) || !handler->client) {
        return false;
    }

    HANDLE sampleEv = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!sampleEv) return false;

    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    wfx.nChannels = 2;
    wfx.nSamplesPerSec = 48000;
    wfx.wBitsPerSample = 32;
    wfx.nBlockAlign = 8;
    wfx.nAvgBytesPerSec = 48000 * 8;
    wfx.cbSize = 0;

    DWORD baseFlags = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
    HRESULT hrInit = handler->client->Initialize(
        AUDCLNT_SHAREMODE_SHARED,
        baseFlags | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
        200000,
        0,
        &wfx,
        nullptr
    );
    if (FAILED(hrInit)) {
        hrInit = handler->client->Initialize(
            AUDCLNT_SHAREMODE_SHARED,
            baseFlags,
            200000,
            0,
            &wfx,
            nullptr
        );
    }
    if (FAILED(hrInit)) {
        CloseHandle(sampleEv);
        return false;
    }

    if (FAILED(handler->client->SetEventHandle(sampleEv))) {
        CloseHandle(sampleEv);
        return false;
    }

    winrt::com_ptr<IAudioCaptureClient> cap;
    if (FAILED(handler->client->GetService(IID_PPV_ARGS(cap.put()))) || !cap) {
        CloseHandle(sampleEv);
        return false;
    }

    outClient = handler->client;
    outCap = cap;
    outSampleEvent = sampleEv;
    return true;
}

inline bool test_audio_loopback_init() {
    winrt::com_ptr<IAudioClient> c;
    winrt::com_ptr<IAudioCaptureClient> cap;
    HANDLE ev = nullptr;
    if (!try_open_process_loopback(c, cap, ev)) {
        return false;
    }
    HRESULT hrStart = c->Start();
    c->Stop();
    if (ev) CloseHandle(ev);
    return SUCCEEDED(hrStart);
}

inline bool is_process_loopback_supported_cached() {
    static std::atomic<int> s_state{ 0 }; // 0=unknown, 1=supported, -1=unsupported
    int st = s_state.load(std::memory_order_acquire);
    if (st != 0) return st > 0;
    winrt::com_ptr<IAudioClient> c;
    winrt::com_ptr<IAudioCaptureClient> cap;
    HANDLE ev = nullptr;
    bool ok = try_open_process_loopback(c, cap, ev);
    if (ev) CloseHandle(ev);
    s_state.store(ok ? 1 : -1, std::memory_order_release);
    return ok;
}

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

static const GUID kWaveSubFormatPcm = {
    0x00000001u, 0x0000u, 0x0010u, { 0x80u, 0x00u, 0x00u, 0xaau, 0x00u, 0x38u, 0x9bu, 0x71u }
};

static const GUID kWaveSubFormatIeeeFloat = {
    0x00000003u, 0x0000u, 0x0010u, { 0x80u, 0x00u, 0x00u, 0xaau, 0x00u, 0x38u, 0x9bu, 0x71u }
};

inline bool is_waveformat_ieee_float(const WAVEFORMATEX* wf) noexcept {
    if (!wf) return false;
    if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22u) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
        return std::memcmp(&ext->SubFormat, &kWaveSubFormatIeeeFloat, sizeof(GUID)) == 0;
    }
    return false;
}

inline void build_48k_stereo_pcm16_and_float_formats(
    WAVEFORMATEXTENSIBLE& outDevPcm16,
    WAVEFORMATEXTENSIBLE& outMixFloat
) noexcept {
    std::memset(&outDevPcm16, 0, sizeof(outDevPcm16));
    outDevPcm16.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    outDevPcm16.Format.nChannels = 2;
    outDevPcm16.Format.nSamplesPerSec = 48000;
    outDevPcm16.Format.wBitsPerSample = 16;
    outDevPcm16.Format.nBlockAlign = 4;
    outDevPcm16.Format.nAvgBytesPerSec = 48000 * 4;
    outDevPcm16.Format.cbSize = 22;
    outDevPcm16.Samples.wValidBitsPerSample = 16;
    outDevPcm16.dwChannelMask = 0x3; // SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT
    outDevPcm16.SubFormat = kWaveSubFormatPcm;

    std::memset(&outMixFloat, 0, sizeof(outMixFloat));
    outMixFloat.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    outMixFloat.Format.nChannels = 2;
    outMixFloat.Format.nSamplesPerSec = 48000;
    outMixFloat.Format.wBitsPerSample = 32;
    outMixFloat.Format.nBlockAlign = 8;
    outMixFloat.Format.nAvgBytesPerSec = 48000 * 8;
    outMixFloat.Format.cbSize = 22;
    outMixFloat.Samples.wValidBitsPerSample = 32;
    outMixFloat.dwChannelMask = 0x3;
    outMixFloat.SubFormat = kWaveSubFormatIeeeFloat;
}

// Aligns a raw WaveRT loopback virtual microphone's Render and Capture formats so Windows
// does not expose e.g. 48kHz stereo on Render while reading 44.1kHz mono on Capture.
inline bool align_virtual_mic_endpoint_formats(
    const std::wstring& renId,
    const std::wstring& capId,
    const char* logTag = "audio"
) {
    if (renId.empty() || capId.empty()) return false;
    winrt::com_ptr<IPolicyConfig> pc;
    if (FAILED(CoCreateInstance(CLSID_PolicyConfigClient, nullptr, CLSCTX_ALL, __uuidof(IPolicyConfig), pc.put_void())) || !pc) {
        return false;
    }

    WAVEFORMATEX* renDev = nullptr;
    WAVEFORMATEX* renMix = nullptr;
    WAVEFORMATEX* capDev = nullptr;
    WAVEFORMATEX* capMix = nullptr;
    struct WaveFmtGuard {
        WAVEFORMATEX** p;
        ~WaveFmtGuard() { if (p && *p) { CoTaskMemFree(*p); *p = nullptr; } }
    } g1{ &renDev }, g2{ &renMix }, g3{ &capDev }, g4{ &capMix };

    if (FAILED(pc->GetDeviceFormat(renId.c_str(), 0, &renDev)) || !renDev ||
        FAILED(pc->GetMixFormat(renId.c_str(), &renMix)) || !renMix ||
        FAILED(pc->GetDeviceFormat(capId.c_str(), 0, &capDev)) || !capDev ||
        FAILED(pc->GetMixFormat(capId.c_str(), &capMix)) || !capMix) {
        return false;
    }

    auto sameFmt = [](const WAVEFORMATEX* a, const WAVEFORMATEX* b) noexcept -> bool {
        return a->nChannels == b->nChannels &&
               a->nSamplesPerSec == b->nSamplesPerSec &&
               a->wBitsPerSample == b->wBitsPerSample;
    };
    if (sameFmt(renMix, capMix) && sameFmt(renDev, capDev)) {
        return false;
    }

    const uint32_t oldRenHz = renMix->nSamplesPerSec;
    const uint16_t oldRenCh = renMix->nChannels;
    const uint32_t oldCapHz = capMix->nSamplesPerSec;
    const uint16_t oldCapCh = capMix->nChannels;

    // 1. Prefer aligning Capture to match Render (e.g. 48kHz 2ch).
    HRESULT hrCap = pc->SetDeviceFormat(capId.c_str(), renDev, renMix);
    if (SUCCEEDED(hrCap)) {
        DESK2XR_LOG_INFO("[%s] Aligned virtual mic format (cap->ren): ren=%uHz/%uch cap=%uHz/%uch -> %uHz/%uch",
                         logTag, oldRenHz, oldRenCh, oldCapHz, oldCapCh, oldRenHz, oldRenCh);
        Sleep(60);
        return true;
    }

    // 2. Fallback: force canonical 48kHz 2ch PCM16/Float32 on both sides.
    WAVEFORMATEXTENSIBLE canonDev{};
    WAVEFORMATEXTENSIBLE canonMix{};
    build_48k_stereo_pcm16_and_float_formats(canonDev, canonMix);
    HRESULT hrCanonCap = pc->SetDeviceFormat(capId.c_str(), &canonDev.Format, &canonMix.Format);
    HRESULT hrCanonRen = pc->SetDeviceFormat(renId.c_str(), &canonDev.Format, &canonMix.Format);
    if (SUCCEEDED(hrCanonCap) && SUCCEEDED(hrCanonRen)) {
        DESK2XR_LOG_INFO("[%s] Aligned virtual mic format (canonical 48k/2ch): was ren=%uHz/%uch cap=%uHz/%uch",
                         logTag, oldRenHz, oldRenCh, oldCapHz, oldCapCh);
        Sleep(60);
        return true;
    }

    // 3. Fallback: align Render to match Capture (resampling handled on our host).
    HRESULT hrRen = pc->SetDeviceFormat(renId.c_str(), capDev, capMix);
    if (SUCCEEDED(hrRen)) {
        DESK2XR_LOG_INFO("[%s] Aligned virtual mic format (ren->cap): ren=%uHz/%uch cap=%uHz/%uch -> %uHz/%uch",
                         logTag, oldRenHz, oldRenCh, oldCapHz, oldCapCh, oldCapHz, oldCapCh);
        Sleep(60);
        return true;
    }

    DESK2XR_LOG_WARN("[%s] Failed to align virtual mic format (ren=%uHz/%uch cap=%uHz/%uch hrCap=0x%08lX hrCanon=0x%08lX/0x%08lX hrRen=0x%08lX)",
                     logTag, oldRenHz, oldRenCh, oldCapHz, oldCapCh,
                     static_cast<unsigned long>(hrCap),
                     static_cast<unsigned long>(hrCanonCap),
                     static_cast<unsigned long>(hrCanonRen),
                     static_cast<unsigned long>(hrRen));
    return false;
}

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

inline bool icontains_wide(const std::wstring& hay, const std::wstring& needle) {
    if (needle.empty()) return true;
    if (hay.size() < needle.size()) return false;
    auto toLow = [](wchar_t c) -> wchar_t {
        return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c + (L'a' - L'A')) : c;
    };
    for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (toLow(hay[i + j]) != toLow(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

inline std::wstring find_audio_endpoint_id(IMMDeviceEnumerator* en, EDataFlow flow, const wchar_t* nameSubstr) {
    if (!en || !nameSubstr) return {};
    winrt::com_ptr<IMMDeviceCollection> col;
    if (FAILED(en->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, col.put())) || !col) return {};
    UINT cnt = 0;
    col->GetCount(&cnt);
    std::wstring needle(nameSubstr);
    for (UINT i = 0; i < cnt; ++i) {
        winrt::com_ptr<IMMDevice> d;
        if (FAILED(col->Item(i, d.put())) || !d) continue;
        std::wstring fname = get_endpoint_friendly_name(d.get());
        if (icontains_wide(fname, needle)) {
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

inline bool set_endpoint_visibility_policy(const std::wstring& devId, bool visible) {
    if (devId.empty()) return false;
    winrt::com_ptr<IPolicyConfig> pc;
    if (FAILED(CoCreateInstance(CLSID_PolicyConfigClient, nullptr, CLSCTX_ALL, __uuidof(IPolicyConfig), pc.put_void())) || !pc) {
        return false;
    }
    return SUCCEEDED(pc->SetEndpointVisibility(devId.c_str(), visible ? 1 : 0));
}

inline std::wstring find_hidden_mmdevice_endpoint_id(EDataFlow flow, const wchar_t* nameSubstr) {
    if (!nameSubstr || !*nameSubstr) return {};
    const wchar_t* subPath = (flow == eRender)
        ? L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Render"
        : L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Capture";
    const std::wstring prefix = (flow == eRender) ? L"{0.0.0.00000000}." : L"{0.0.1.00000000}.";

    HKEY hRoot = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, subPath, 0, KEY_READ, &hRoot) != ERROR_SUCCESS || !hRoot) {
        return {};
    }

    std::wstring needle(nameSubstr);
    static const wchar_t* kPropNames[] = {
        L"{b3f8fa53-0004-438e-9003-51a46e139bfc},6",
        L"{a45c254e-df1c-4efd-8020-67d146a850e0},2",
        L"{a45c254e-df1c-4efd-8020-67d146a850e0},14"
    };

    std::wstring foundId;
    for (DWORD idx = 0;; ++idx) {
        wchar_t guidName[128]{};
        DWORD guidLen = ARRAYSIZE(guidName);
        if (RegEnumKeyExW(hRoot, idx, guidName, &guidLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            break;
        }
        HKEY hEp = nullptr;
        if (RegOpenKeyExW(hRoot, guidName, 0, KEY_READ, &hEp) != ERROR_SUCCESS || !hEp) {
            continue;
        }
        DWORD devState = 0;
        DWORD dsType = 0;
        DWORD dsCb = sizeof(devState);
        bool stateOk = (RegQueryValueExW(hEp, L"DeviceState", nullptr, &dsType, reinterpret_cast<LPBYTE>(&devState), &dsCb) == ERROR_SUCCESS) &&
                       (dsType == REG_DWORD) &&
                       ((devState & 0x0Fu) == DEVICE_STATE_ACTIVE);
        if (stateOk) {
            HKEY hProps = nullptr;
            if (RegOpenKeyExW(hEp, L"Properties", 0, KEY_READ, &hProps) == ERROR_SUCCESS && hProps) {
                for (const wchar_t* propName : kPropNames) {
                    wchar_t valBuf[512]{};
                    DWORD valType = 0;
                    DWORD valCb = sizeof(valBuf);
                    if (RegQueryValueExW(hProps, propName, nullptr, &valType, reinterpret_cast<LPBYTE>(valBuf), &valCb) == ERROR_SUCCESS &&
                        (valType == REG_SZ || valType == REG_EXPAND_SZ) && valBuf[0] != L'\0') {
                        if (icontains_wide(std::wstring(valBuf), needle)) {
                            foundId = prefix + guidName;
                            break;
                        }
                    }
                }
                RegCloseKey(hProps);
            }
        }
        RegCloseKey(hEp);
        if (!foundId.empty()) break;
    }

    RegCloseKey(hRoot);
    return foundId;
}

inline std::wstring find_or_unhide_audio_endpoint_id(
    IMMDeviceEnumerator* en,
    EDataFlow flow,
    const wchar_t* nameSubstr,
    std::vector<std::wstring>* outUnhiddenIds
) {
    std::wstring activeId = find_audio_endpoint_id(en, flow, nameSubstr);
    if (!activeId.empty()) return activeId;

    std::wstring hiddenId = find_hidden_mmdevice_endpoint_id(flow, nameSubstr);
    if (hiddenId.empty()) return {};

    if (!set_endpoint_visibility_policy(hiddenId, true)) {
        DESK2XR_LOG_WARN("[audio] Failed to unhide virtual audio endpoint");
        return {};
    }

    if (outUnhiddenIds) {
        if (std::find(outUnhiddenIds->begin(), outUnhiddenIds->end(), hiddenId) == outUnhiddenIds->end()) {
            outUnhiddenIds->push_back(hiddenId);
        }
    }

    for (int i = 0; i < 4; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        std::wstring check = find_audio_endpoint_id(en, flow, nameSubstr);
        if (!check.empty()) return check;
    }
    return hiddenId;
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

inline bool is_steam_virtual_endpoint_name(const std::wstring& fname) {
    return icontains_wide(fname, L"Steam Streaming Speakers") ||
           icontains_wide(fname, L"Steam Streaming Microphone");
}

inline bool is_any_virtual_audio_endpoint_name(const std::wstring& fname) {
    return is_steam_virtual_endpoint_name(fname) ||
           icontains_wide(fname, L"Desk2XR Broadcast") ||
           icontains_wide(fname, L"CABLE Input") ||
           icontains_wide(fname, L"CABLE Output");
}

inline bool is_steam_virtual_endpoint_id(IMMDeviceEnumerator* en, const std::wstring& devId) {
    if (!en || devId.empty()) return false;
    winrt::com_ptr<IMMDevice> dev;
    if (FAILED(en->GetDevice(devId.c_str(), dev.put())) || !dev) return false;
    return is_steam_virtual_endpoint_name(get_endpoint_friendly_name(dev.get()));
}

inline std::wstring find_first_physical_endpoint_id(IMMDeviceEnumerator* en, EDataFlow flow) {
    if (!en) return {};
    winrt::com_ptr<IMMDeviceCollection> col;
    if (FAILED(en->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, col.put())) || !col) return {};
    UINT cnt = 0;
    col->GetCount(&cnt);
    for (UINT i = 0; i < cnt; ++i) {
        winrt::com_ptr<IMMDevice> d;
        if (FAILED(col->Item(i, d.put())) || !d) continue;
        std::wstring fname = get_endpoint_friendly_name(d.get());
        if (is_any_virtual_audio_endpoint_name(fname)) continue;
        LPWSTR id = nullptr;
        if (SUCCEEDED(d->GetId(&id)) && id) {
            std::wstring res(id);
            CoTaskMemFree(id);
            return res;
        }
    }
    return {};
}

// Pure state machine for debouncing virtual-microphone endpoint activation/teardown across
// rapid audio session bounces (e.g. mic=1 -> mic=0 -> mic=1 within a few hundred ms).
class VirtualMicLeaseStateMachine {
public:
    enum class AcquireAction { ReuseActive, NeedActivate };

    AcquireAction acquire() noexcept {
        ++m_activeCount;
        m_restorePending = false;
        m_restoreDeadlineMs = 0ULL;
        return m_held ? AcquireAction::ReuseActive : AcquireAction::NeedActivate;
    }

    void mark_activated() noexcept {
        m_held = true;
    }

    void rollback_failed_acquire() noexcept {
        if (m_activeCount > 0u) {
            --m_activeCount;
        }
    }

    bool release_deferred(uint64_t nowMs, uint64_t graceMs) noexcept {
        if (m_activeCount > 0u) {
            --m_activeCount;
        }
        if (m_activeCount == 0u && m_held) {
            m_restorePending = true;
            m_restoreDeadlineMs = nowMs + graceMs;
            return true;
        }
        return false;
    }

    bool should_restore_now(uint64_t nowMs, bool force = false) const noexcept {
        if (!m_held) return false;
        if (force) return true;
        return m_restorePending && m_activeCount == 0u && nowMs >= m_restoreDeadlineMs;
    }

    void mark_restored() noexcept {
        m_held = false;
        m_restorePending = false;
        m_restoreDeadlineMs = 0ULL;
    }

    bool is_held() const noexcept { return m_held; }
    uint32_t active_count() const noexcept { return m_activeCount; }
    bool is_restore_pending() const noexcept { return m_restorePending; }
    uint64_t restore_deadline_ms() const noexcept { return m_restoreDeadlineMs; }

private:
    bool m_held = false;
    uint32_t m_activeCount = 0u;
    bool m_restorePending = false;
    uint64_t m_restoreDeadlineMs = 0ULL;
};

class DeferredVirtualMicLease {
public:
    static constexpr uint32_t kDefaultGraceMs = 3000u;

    static DeferredVirtualMicLease& instance() {
        static DeferredVirtualMicLease s;
        return s;
    }

    bool is_held() const {
        std::lock_guard<std::mutex> lk(m_mu);
        return m_sm.is_held();
    }

    void get_reg_snapshot(std::wstring& outOrigCaptureId, std::vector<std::wstring>& outUnhiddenIds) const {
        std::lock_guard<std::mutex> lk(m_mu);
        if (m_sm.is_held()) {
            outOrigCaptureId = m_origCaptureId;
            outUnhiddenIds = m_unhiddenEndpointIds;
        } else {
            outOrigCaptureId.clear();
            outUnhiddenIds.clear();
        }
    }

    bool acquire(IMMDeviceEnumerator* en, std::wstring& outMicInjectRenderId) {
        outMicInjectRenderId.clear();
        std::lock_guard<std::mutex> lk(m_mu);
        const auto action = m_sm.acquire();
        if (action == VirtualMicLeaseStateMachine::AcquireAction::ReuseActive) {
            m_cv.notify_all();
            outMicInjectRenderId = m_micInjectRenderId;
            DESK2XR_LOG_INFO("[audio] Reused active virtual mic lease (deferred restore cancelled)");
            return true;
        }
        if (!en) {
            m_sm.rollback_failed_acquire();
            return false;
        }

        const std::wstring renderDefaultBeforeMic = get_default_endpoint_id(en, eRender);
        std::vector<std::wstring> unhiddenIds;
        std::wstring micCapId = find_or_unhide_audio_endpoint_id(
            en, eCapture, L"Steam Streaming Microphone", &unhiddenIds
        );
        std::wstring micRenId = find_or_unhide_audio_endpoint_id(
            en, eRender, L"Steam Streaming Microphone", &unhiddenIds
        );
        if (!micCapId.empty() && !micRenId.empty()) {
            if (std::find(unhiddenIds.begin(), unhiddenIds.end(), micCapId) == unhiddenIds.end()) {
                unhiddenIds.push_back(micCapId);
            }
            if (std::find(unhiddenIds.begin(), unhiddenIds.end(), micRenId) == unhiddenIds.end()) {
                unhiddenIds.push_back(micRenId);
            }
        } else {
            std::wstring vbCap = find_or_unhide_audio_endpoint_id(
                en, eCapture, L"CABLE Output", &unhiddenIds
            );
            std::wstring vbRen = find_or_unhide_audio_endpoint_id(
                en, eRender, L"CABLE Input", &unhiddenIds
            );
            if (!vbCap.empty() && !vbRen.empty()) {
                micCapId = vbCap;
                micRenId = vbRen;
            }
        }
        // Prevent Windows PnP from auto-promoting newly unhidden Steam Streaming Microphone (Render) to default speaker.
        if (!renderDefaultBeforeMic.empty() && !micRenId.empty()) {
            std::wstring renderDefaultAfterMic = get_default_endpoint_id(en, eRender);
            if (renderDefaultAfterMic != renderDefaultBeforeMic &&
                (renderDefaultAfterMic == micRenId || is_steam_virtual_endpoint_id(en, renderDefaultAfterMic))) {
                set_default_endpoint_all_roles(renderDefaultBeforeMic);
            }
        }
        if (!micRenId.empty() && !micCapId.empty()) {
            align_virtual_mic_endpoint_formats(micRenId, micCapId, "audio");
        }
        std::wstring origCapId;
        if (!micCapId.empty()) {
            std::wstring curMic = get_default_endpoint_id(en, eCapture);
            if (curMic == micCapId || is_steam_virtual_endpoint_id(en, curMic)) {
                std::wstring physMic = find_first_physical_endpoint_id(en, eCapture);
                if (!physMic.empty()) {
                    origCapId = physMic;
                }
            } else if (curMic != micCapId) {
                if (set_default_endpoint_all_roles(micCapId)) {
                    origCapId = curMic;
                }
            }
            DESK2XR_LOG_INFO("[audio] Activated virtual mic capture endpoint (tracked=%zu)",
                             unhiddenIds.size());
        }
        if (micCapId.empty() || micRenId.empty()) {
            DESK2XR_LOG_WARN("[audio] WARN: No virtual microphone driver (Steam Streaming Microphone / VB-Cable) available on this PC");
        }
        if (micCapId.empty() && micRenId.empty() && origCapId.empty() && unhiddenIds.empty()) {
            m_sm.rollback_failed_acquire();
            return false;
        }
        m_origCaptureId = std::move(origCapId);
        m_micInjectRenderId = micRenId;
        m_unhiddenEndpointIds = std::move(unhiddenIds);
        m_sm.mark_activated();
        outMicInjectRenderId = m_micInjectRenderId;
        return true;
    }

    void release_deferred(uint32_t graceMs = kDefaultGraceMs) {
        std::lock_guard<std::mutex> lk(m_mu);
        const uint64_t nowMs = GetTickCount64();
        if (m_sm.release_deferred(nowMs, graceMs)) {
            if (!m_reaperRunning) {
                if (m_reaper.joinable()) {
                    m_reaper.join();
                }
                m_reaperRunning = true;
                m_forceRestore = false;
                m_reaper = std::thread([this]() { reaper_loop(); });
            } else {
                m_cv.notify_all();
            }
        }
    }

    void flush_restore_now() {
        std::thread toJoin;
        std::wstring origCap;
        std::vector<std::wstring> unhidden;
        bool needSyncRestore = false;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            m_forceRestore = true;
            m_cv.notify_all();
            if (m_reaperRunning && m_reaper.joinable()) {
                toJoin = std::move(m_reaper);
            } else if (m_sm.should_restore_now(GetTickCount64(), /*force=*/true)) {
                origCap = std::move(m_origCaptureId);
                unhidden = std::move(m_unhiddenEndpointIds);
                m_micInjectRenderId.clear();
                m_sm.mark_restored();
                needSyncRestore = true;
            }
        }
        if (toJoin.joinable()) {
            toJoin.join();
        }
        if (needSyncRestore) {
            restore_endpoints_com(origCap, unhidden);
        }
    }

private:
    DeferredVirtualMicLease() = default;
    ~DeferredVirtualMicLease() {
        // Avoid spawning/joining threads or calling COM during static teardown / loader lock.
        std::lock_guard<std::mutex> lk(m_mu);
        m_forceRestore = true;
        m_cv.notify_all();
        if (m_reaper.joinable()) {
            m_reaper.detach();
        }
    }

    static void restore_endpoints_com(const std::wstring& origCapId, const std::vector<std::wstring>& unhiddenIds) {
        HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool didInit = (coHr == S_OK || coHr == S_FALSE);
        {
            winrt::com_ptr<IMMDeviceEnumerator> en;
            CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.put()));
            if (!origCapId.empty()) {
                set_default_endpoint_all_roles(origCapId);
                DESK2XR_LOG_INFO("[audio] Restored original PC mic endpoint");
            } else if (en && is_steam_virtual_endpoint_id(en.get(), get_default_endpoint_id(en.get(), eCapture))) {
                std::wstring physMic = find_first_physical_endpoint_id(en.get(), eCapture);
                if (!physMic.empty() && set_default_endpoint_all_roles(physMic)) {
                    DESK2XR_LOG_INFO("[audio] Restored physical PC mic endpoint fallback");
                }
            }
            if (!unhiddenIds.empty()) {
                const size_t restoredCnt = unhiddenIds.size();
                for (auto it = unhiddenIds.rbegin(); it != unhiddenIds.rend(); ++it) {
                    set_endpoint_visibility_policy(*it, false);
                }
                DESK2XR_LOG_INFO("[audio] Restored hidden visibility for %zu virtual audio endpoint(s)", restoredCnt);
            }
            clear_mic_reg_if_speaker_clean();
        }
        if (didInit) {
            CoUninitialize();
        }
    }

    static void clear_mic_reg_if_speaker_clean() {
        HKEY hk = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Desk2XR", 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &hk, nullptr) == ERROR_SUCCESS) {
            RegDeleteValueW(hk, L"AudioOrigCaptureId");
            RegDeleteValueW(hk, L"AudioUnhiddenIds");
            DWORD type = 0, cb = 0;
            const bool hasMuted = (RegQueryValueExW(hk, L"AudioMutedRenderId", nullptr, &type, nullptr, &cb) == ERROR_SUCCESS && cb > sizeof(wchar_t));
            const bool hasOrigRen = (RegQueryValueExW(hk, L"AudioOrigRenderId", nullptr, &type, nullptr, &cb) == ERROR_SUCCESS && cb > sizeof(wchar_t));
            if (!hasMuted && !hasOrigRen) {
                DWORD zero = 0;
                RegSetValueExW(hk, L"AudioDirty", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&zero), sizeof(zero));
            }
            RegCloseKey(hk);
        }
    }

    void reaper_loop() {
        while (true) {
            std::wstring origCap;
            std::vector<std::wstring> unhidden;
            bool doRestore = false;
            {
                std::unique_lock<std::mutex> lk(m_mu);
                while (true) {
                    const uint64_t nowMs = GetTickCount64();
                    if (m_sm.should_restore_now(nowMs, m_forceRestore)) {
                        origCap = std::move(m_origCaptureId);
                        unhidden = std::move(m_unhiddenEndpointIds);
                        m_micInjectRenderId.clear();
                        m_sm.mark_restored();
                        doRestore = true;
                        m_reaperRunning = false;
                        m_forceRestore = false;
                        break;
                    }
                    if (!m_sm.is_restore_pending()) {
                        m_reaperRunning = false;
                        m_forceRestore = false;
                        return;
                    }
                    const uint64_t deadlineMs = m_sm.restore_deadline_ms();
                    const uint64_t waitMs = (deadlineMs > nowMs) ? (deadlineMs - nowMs) : 0ULL;
                    m_cv.wait_for(lk, std::chrono::milliseconds(waitMs));
                }
            }
            if (doRestore) {
                restore_endpoints_com(origCap, unhidden);
                return;
            }
        }
    }

    mutable std::mutex m_mu;
    std::condition_variable m_cv;
    VirtualMicLeaseStateMachine m_sm;
    std::wstring m_origCaptureId;
    std::wstring m_micInjectRenderId;
    std::vector<std::wstring> m_unhiddenEndpointIds;
    std::thread m_reaper;
    bool m_reaperRunning = false;
    bool m_forceRestore = false;
};

class ScopedAudioEndpointSwitch {
public:
    ScopedAudioEndpointSwitch(bool mutePc, bool enableMic) {
        winrt::com_ptr<IMMDeviceEnumerator> en;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.put()))) || !en) {
            return;
        }
        const bool canInPlaceMute = is_process_loopback_supported_cached();
        std::wstring curSpk = get_default_endpoint_id(en.get(), eRender);
        if (is_steam_virtual_endpoint_id(en.get(), curSpk)) {
            std::wstring phys = find_first_physical_endpoint_id(en.get(), eRender);
            if (!phys.empty() && (!mutePc || canInPlaceMute)) {
                if (set_default_endpoint_all_roles(phys)) {
                    set_endpoint_visibility_policy(curSpk, false);
                    curSpk = phys;
                    DESK2XR_LOG_INFO("[audio] Recovered leaked default virtual speaker back to physical speaker");
                }
            }
        }
        if (mutePc) {
            // When Windows Process Loopback (pre-mute) is available and a physical render endpoint
            // is active, mute the existing default endpoint in-place instead of switching the OS
            // default audio device to Steam Streaming Speakers. This keeps legacy XAudio2 2.7 games
            // (which lack dynamic endpoint-migration callbacks) from losing audio across speaker toggles.
            if (canInPlaceMute && !curSpk.empty() && !is_steam_virtual_endpoint_id(en.get(), curSpk)) {
                m_observedDefaultRenderId = curSpk;
                if (set_endpoint_mute(en.get(), curSpk, TRUE, /*onlyIfCurrentlyUnmuted=*/true)) {
                    m_mutedRenderId = curSpk;
                    m_didMuteEndpoint = true;
                    DESK2XR_LOG_INFO("[audio] Muted physical PC speaker in-place (default endpoint preserved)");
                }
            } else {
                activate_virtual_speaker_locked(en.get());
            }
        }
        if (enableMic) {
            m_acquiredMicLease = DeferredVirtualMicLease::instance().acquire(en.get(), m_micInjectRenderId);
        }
        if (m_usedVirtualSpeaker || m_didMuteEndpoint ||
            !m_origRenderId.empty() || m_acquiredMicLease || !m_unhiddenEndpointIds.empty()) {
            persist_audio_reg_state_locked(true);
        }
    }

    std::wstring mic_inject_render_id() const {
        return m_micInjectRenderId;
    }

    ~ScopedAudioEndpointSwitch() { restore_all(); }

    void activate_virtual_speaker_fallback() {
        std::lock_guard<std::mutex> lk(m_mu);
        if (m_usedVirtualSpeaker) return;
        winrt::com_ptr<IMMDeviceEnumerator> en;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.put()))) || !en) {
            return;
        }
        if (m_didMuteEndpoint && !m_mutedRenderId.empty()) {
            set_endpoint_mute(en.get(), m_mutedRenderId, FALSE, /*onlyIfCurrentlyUnmuted=*/false);
            m_mutedRenderId.clear();
            m_didMuteEndpoint = false;
        }
        activate_virtual_speaker_locked(en.get());
        persist_audio_reg_state_locked(
            m_usedVirtualSpeaker || m_didMuteEndpoint ||
            !m_origRenderId.empty() || !m_origCaptureId.empty() || !m_unhiddenEndpointIds.empty()
        );
    }

    void enable_endpoint_mute_fallback() {
        std::lock_guard<std::mutex> lk(m_mu);
        if (m_usedVirtualSpeaker || m_didMuteEndpoint) return;
        winrt::com_ptr<IMMDeviceEnumerator> en;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.put()))) || !en) {
            return;
        }
        std::wstring curId = get_default_endpoint_id(en.get(), eRender);
        if (curId.empty()) {
            activate_virtual_speaker_locked(en.get());
            persist_audio_reg_state_locked(
                m_usedVirtualSpeaker || m_didMuteEndpoint ||
                !m_origRenderId.empty() || !m_origCaptureId.empty() || !m_unhiddenEndpointIds.empty()
            );
            return;
        }
        m_observedDefaultRenderId = curId;
        if (set_endpoint_mute(en.get(), curId, TRUE, /*onlyIfCurrentlyUnmuted=*/true)) {
            m_mutedRenderId = curId;
            m_didMuteEndpoint = true;
            persist_audio_reg_state_locked(true);
            DESK2XR_LOG_INFO("[audio] Muted physical PC speaker endpoint while streaming");
        }
    }

    void refresh_endpoint_mute_if_default_changed() {
        std::lock_guard<std::mutex> lk(m_mu);
        if (m_usedVirtualSpeaker) return;
        winrt::com_ptr<IMMDeviceEnumerator> en;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.put()))) || !en) {
            return;
        }
        std::wstring curId = get_default_endpoint_id(en.get(), eRender);
        if (curId.empty()) {
            m_observedDefaultRenderId.clear();
            if (m_didMuteEndpoint && !m_mutedRenderId.empty()) {
                m_mutedRenderId.clear();
                m_didMuteEndpoint = false;
            }
            activate_virtual_speaker_locked(en.get());
            persist_audio_reg_state_locked(
                m_usedVirtualSpeaker || m_didMuteEndpoint ||
                !m_origRenderId.empty() || !m_origCaptureId.empty() || !m_unhiddenEndpointIds.empty()
            );
            return;
        }
        if (curId == m_observedDefaultRenderId) return;
        m_observedDefaultRenderId = curId;
        if (m_didMuteEndpoint && !m_mutedRenderId.empty()) {
            set_endpoint_mute(en.get(), m_mutedRenderId, FALSE, /*onlyIfCurrentlyUnmuted=*/false);
            m_mutedRenderId.clear();
            m_didMuteEndpoint = false;
        }
        if (set_endpoint_mute(en.get(), curId, TRUE, /*onlyIfCurrentlyUnmuted=*/true)) {
            m_mutedRenderId = curId;
            m_didMuteEndpoint = true;
            DESK2XR_LOG_INFO("[audio] Muted newly selected physical PC speaker endpoint");
        }
        persist_audio_reg_state_locked(
            m_usedVirtualSpeaker || m_didMuteEndpoint ||
            !m_origRenderId.empty() || !m_origCaptureId.empty() || !m_unhiddenEndpointIds.empty()
        );
    }

    void restore_all() {
        std::lock_guard<std::mutex> lk(m_mu);
        winrt::com_ptr<IMMDeviceEnumerator> en;
        CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.put()));

        if (m_didMuteEndpoint && !m_mutedRenderId.empty()) {
            if (en) {
                set_endpoint_mute(en.get(), m_mutedRenderId, FALSE, /*onlyIfCurrentlyUnmuted=*/false);
                DESK2XR_LOG_INFO("[audio] Unmuted original PC speaker endpoint");
            }
            m_mutedRenderId.clear();
            m_didMuteEndpoint = false;
        }
        if (!m_origRenderId.empty()) {
            set_default_endpoint_all_roles(m_origRenderId);
            DESK2XR_LOG_INFO("[audio] Restored original PC speaker endpoint");
            m_origRenderId.clear();
        } else if (en && is_steam_virtual_endpoint_id(en.get(), get_default_endpoint_id(en.get(), eRender))) {
            std::wstring phys = find_first_physical_endpoint_id(en.get(), eRender);
            if (!phys.empty() && set_default_endpoint_all_roles(phys)) {
                DESK2XR_LOG_INFO("[audio] Restored physical PC speaker endpoint fallback");
            }
        }
        if (m_acquiredMicLease) {
            DeferredVirtualMicLease::instance().release_deferred(DeferredVirtualMicLease::kDefaultGraceMs);
            m_acquiredMicLease = false;
        }
        if (!m_unhiddenEndpointIds.empty()) {
            const size_t restoredCnt = m_unhiddenEndpointIds.size();
            for (auto it = m_unhiddenEndpointIds.rbegin(); it != m_unhiddenEndpointIds.rend(); ++it) {
                set_endpoint_visibility_policy(*it, false);
            }
            DESK2XR_LOG_INFO("[audio] Restored hidden visibility for %zu virtual audio endpoint(s)", restoredCnt);
            m_unhiddenEndpointIds.clear();
        }
        m_micInjectRenderId.clear();
        m_usedVirtualSpeaker = false;
        persist_audio_reg_state_locked(DeferredVirtualMicLease::instance().is_held());
    }

    static void recover_stale_on_boot() {
        auto readRegStr = [](HKEY hk, const wchar_t* name) -> std::wstring {
            DWORD type = 0, cb = 0;
            if (RegQueryValueExW(hk, name, nullptr, &type, nullptr, &cb) != ERROR_SUCCESS ||
                type != REG_SZ || cb < sizeof(wchar_t)) {
                return {};
            }
            std::wstring buf(cb / sizeof(wchar_t), L'\0');
            if (RegQueryValueExW(hk, name, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &cb) != ERROR_SUCCESS) {
                return {};
            }
            while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
            return buf;
        };

        DWORD dirty = 0, sz = sizeof(dirty), type = 0;
        bool hadDirty = (RegGetValueW(
            HKEY_CURRENT_USER, L"Software\\Desk2XR", L"AudioDirty",
            RRF_RT_REG_DWORD, &type, &dirty, &sz) == ERROR_SUCCESS && dirty != 0);

        std::wstring mutedId, origRen, origCap, unhiddenRaw;
        if (hadDirty) {
            HKEY hk = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Desk2XR", 0, KEY_READ, &hk) == ERROR_SUCCESS) {
                mutedId = readRegStr(hk, L"AudioMutedRenderId");
                origRen = readRegStr(hk, L"AudioOrigRenderId");
                origCap = readRegStr(hk, L"AudioOrigCaptureId");
                unhiddenRaw = readRegStr(hk, L"AudioUnhiddenIds");
                RegCloseKey(hk);
            }
        }

        winrt::com_ptr<IMMDeviceEnumerator> en;
        CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.put()));

        if (hadDirty) {
            DESK2XR_LOG_WARN("[audio] Stale AudioDirty detected -> restoring PC audio mute/default endpoints");
            if (en && !mutedId.empty()) {
                set_endpoint_mute(en.get(), mutedId, FALSE, /*onlyIfCurrentlyUnmuted=*/false);
            }
            if (!origRen.empty()) {
                set_default_endpoint_all_roles(origRen);
            }
            if (!origCap.empty()) {
                set_default_endpoint_all_roles(origCap);
            }
            if (!unhiddenRaw.empty()) {
                size_t start = 0;
                while (start < unhiddenRaw.size()) {
                    size_t nl = unhiddenRaw.find(L'\n', start);
                    std::wstring id = (nl == std::wstring::npos)
                        ? unhiddenRaw.substr(start)
                        : unhiddenRaw.substr(start, nl - start);
                    if (!id.empty()) {
                        set_endpoint_visibility_policy(id, false);
                    }
                    if (nl == std::wstring::npos) break;
                    start = nl + 1;
                }
            }
        }

        if (en) {
            std::wstring curSpk = get_default_endpoint_id(en.get(), eRender);
            if (is_steam_virtual_endpoint_id(en.get(), curSpk)) {
                std::wstring phys = find_first_physical_endpoint_id(en.get(), eRender);
                if (!phys.empty() && set_default_endpoint_all_roles(phys)) {
                    set_endpoint_visibility_policy(curSpk, false);
                    DESK2XR_LOG_INFO("[audio] Recovered leaked default virtual speaker to physical speaker");
                }
            }
            std::wstring curMic = get_default_endpoint_id(en.get(), eCapture);
            if (is_steam_virtual_endpoint_id(en.get(), curMic)) {
                std::wstring physMic = find_first_physical_endpoint_id(en.get(), eCapture);
                if (!physMic.empty() && set_default_endpoint_all_roles(physMic)) {
                    set_endpoint_visibility_policy(curMic, false);
                    DESK2XR_LOG_INFO("[audio] Recovered leaked default virtual mic to physical mic");
                }
            }
        }

        if (hadDirty) {
            HKEY hk = nullptr;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Desk2XR", 0, nullptr,
                                REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &hk, nullptr) == ERROR_SUCCESS) {
                DWORD zero = 0;
                RegSetValueExW(hk, L"AudioDirty", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&zero), sizeof(zero));
                RegDeleteValueW(hk, L"AudioMutedRenderId");
                RegDeleteValueW(hk, L"AudioOrigRenderId");
                RegDeleteValueW(hk, L"AudioOrigCaptureId");
                RegDeleteValueW(hk, L"AudioUnhiddenIds");
                RegCloseKey(hk);
            }
        }
    }

private:
    void activate_virtual_speaker_locked(IMMDeviceEnumerator* en) {
        if (!en || m_usedVirtualSpeaker) return;
        std::wstring steamSpk = find_or_unhide_audio_endpoint_id(
            en, eRender, L"Steam Streaming Speakers", &m_unhiddenEndpointIds
        );
        if (steamSpk.empty()) return;
        track_steam_rehide_id(steamSpk);
        std::wstring curSpk = get_default_endpoint_id(en, eRender);
        if (curSpk == steamSpk || is_steam_virtual_endpoint_id(en, curSpk)) {
            m_usedVirtualSpeaker = true;
            std::wstring phys = find_first_physical_endpoint_id(en, eRender);
            if (!phys.empty()) {
                m_origRenderId = phys;
            }
            DESK2XR_LOG_INFO("[audio] Reusing active Steam Streaming Speakers (PC muted)");
        } else if (set_default_endpoint_all_roles(steamSpk)) {
            if (!curSpk.empty()) {
                m_origRenderId = curSpk;
            }
            m_usedVirtualSpeaker = true;
            DESK2XR_LOG_INFO("[audio] Switched default speaker to Steam Streaming Speakers (headless/fallback)");
        }
    }

    void track_steam_rehide_id(const std::wstring& devId) {
        if (devId.empty()) return;
        if (std::find(m_unhiddenEndpointIds.begin(), m_unhiddenEndpointIds.end(), devId) == m_unhiddenEndpointIds.end()) {
            m_unhiddenEndpointIds.push_back(devId);
        }
    }
    static bool set_endpoint_mute(IMMDeviceEnumerator* en, const std::wstring& devId, BOOL muteVal, bool onlyIfCurrentlyUnmuted) {
        if (!en || devId.empty()) return false;
        winrt::com_ptr<IMMDevice> dev;
        if (FAILED(en->GetDevice(devId.c_str(), dev.put())) || !dev) return false;
        winrt::com_ptr<IAudioEndpointVolume> epVol;
        if (FAILED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, epVol.put_void())) || !epVol) {
            return false;
        }
        if (onlyIfCurrentlyUnmuted) {
            BOOL curMute = FALSE;
            if (SUCCEEDED(epVol->GetMute(&curMute)) && curMute) {
                return false;
            }
        }
        return SUCCEEDED(epVol->SetMute(muteVal, nullptr));
    }

    void persist_audio_reg_state_locked(bool dirty) {
        HKEY hk = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Desk2XR", 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &hk, nullptr) != ERROR_SUCCESS) {
            return;
        }
        auto setStr = [&](const wchar_t* name, const std::wstring& val) {
            if (val.empty()) {
                RegDeleteValueW(hk, name);
            } else {
                DWORD cb = static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t));
                RegSetValueExW(hk, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()), cb);
            }
        };
        if (dirty) {
            std::wstring leaseOrigCap;
            std::vector<std::wstring> leaseUnhidden;
            DeferredVirtualMicLease::instance().get_reg_snapshot(leaseOrigCap, leaseUnhidden);
            std::vector<std::wstring> allUnhidden = m_unhiddenEndpointIds;
            for (const auto& id : leaseUnhidden) {
                if (std::find(allUnhidden.begin(), allUnhidden.end(), id) == allUnhidden.end()) {
                    allUnhidden.push_back(id);
                }
            }
            std::wstring joined;
            for (size_t i = 0; i < allUnhidden.size(); ++i) {
                if (i > 0) joined.push_back(L'\n');
                joined += allUnhidden[i];
            }
            setStr(L"AudioMutedRenderId", m_didMuteEndpoint ? m_mutedRenderId : std::wstring());
            setStr(L"AudioOrigRenderId", m_origRenderId);
            setStr(L"AudioOrigCaptureId", !leaseOrigCap.empty() ? leaseOrigCap : m_origCaptureId);
            setStr(L"AudioUnhiddenIds", joined);
            DWORD one = 1;
            RegSetValueExW(hk, L"AudioDirty", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&one), sizeof(one));
        } else {
            DWORD zero = 0;
            RegSetValueExW(hk, L"AudioDirty", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&zero), sizeof(zero));
            RegDeleteValueW(hk, L"AudioMutedRenderId");
            RegDeleteValueW(hk, L"AudioOrigRenderId");
            RegDeleteValueW(hk, L"AudioOrigCaptureId");
            RegDeleteValueW(hk, L"AudioUnhiddenIds");
        }
        RegCloseKey(hk);
    }

    std::mutex m_mu;
    std::wstring m_origRenderId;
    std::wstring m_origCaptureId;
    std::wstring m_mutedRenderId;
    std::wstring m_observedDefaultRenderId;
    std::wstring m_micInjectRenderId;
    std::vector<std::wstring> m_unhiddenEndpointIds;
    bool m_usedVirtualSpeaker = false;
    bool m_didMuteEndpoint = false;
    bool m_acquiredMicLease = false;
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

inline bool send_two_buffers_audio(SOCKET s, const void* hdr, size_t hdrLen, const void* payload, size_t payloadLen) {
    if (payloadLen == 0 || !payload) {
        return send_all_audio(s, hdr, hdrLen);
    }
    const char* p0 = static_cast<const char*>(hdr);
    const char* p1 = static_cast<const char*>(payload);
    size_t rem0 = hdrLen;
    size_t rem1 = payloadLen;
    while (rem0 > 0 || rem1 > 0) {
        WSABUF bufs[2]{};
        DWORD cnt = 0;
        if (rem0 > 0) {
            bufs[cnt].buf = const_cast<char*>(p0);
            bufs[cnt].len = static_cast<ULONG>(rem0);
            ++cnt;
        }
        if (rem1 > 0) {
            bufs[cnt].buf = const_cast<char*>(p1);
            bufs[cnt].len = static_cast<ULONG>(rem1);
            ++cnt;
        }
        DWORD sent = 0;
        if (WSASend(s, bufs, cnt, &sent, 0, nullptr, nullptr) == SOCKET_ERROR || sent == 0) {
            return false;
        }
        size_t adv = static_cast<size_t>(sent);
        if (rem0 > 0) {
            size_t t0 = std::min(rem0, adv);
            p0 += t0;
            rem0 -= t0;
            adv -= t0;
        }
        if (adv > 0 && rem1 > 0) {
            size_t t1 = std::min(rem1, adv);
            p1 += t1;
            rem1 -= t1;
        }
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

class AudioSessionHandler;
} // namespace desk2xr

#include "audio_app_router_win.hpp"

namespace desk2xr {

struct AudioRouteSharedState {
    std::mutex mu;
    std::condition_variable cv;
    AppAudioRouteControl control;
    AppAudioRoutePlan plan;
    std::vector<DWORD> failedRoots;
    uint64_t planVersion = 0;
    bool controlDirty = false;
    bool stopMonitor = false;
};

class AudioSessionHandler {
public:
    static void run(SOCKET s, bool enableSpk, bool enableMic, bool mutePc,
                    std::atomic<bool>& sessionAlive, std::atomic<bool>& serverStop,
                    bool preferFloat = false, bool enableMux = false) {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            ScopedAudioEndpointSwitch epSwitch(mutePc && enableSpk, enableMic);
            auto routeState = std::make_shared<AudioRouteSharedState>();

            std::thread monitorThread;
            std::thread spkThread;
            std::thread c2hThread;

            if (enableSpk && enableMux) {
                monitorThread = std::thread([routeState, &sessionAlive, &serverStop]() {
                    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                    route_monitor_loop(routeState, sessionAlive, serverStop);
                    CoUninitialize();
                });
            }

            if (enableSpk) {
                spkThread = std::thread([&, preferFloat, enableMux, routeState]() {
                    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                    if (enableMux) {
                        speaker_hybrid_loop(s, epSwitch, mutePc, preferFloat, routeState, sessionAlive, serverStop);
                    } else {
                        speaker_loopback_loop(s, epSwitch, mutePc, preferFloat, sessionAlive, serverStop);
                    }
                    CoUninitialize();
                });
            }

            if (enableMic || enableMux) {
                std::wstring micRenderId = epSwitch.mic_inject_render_id();
                c2hThread = std::thread([s, micRenderId, enableMic, enableMux, routeState, &sessionAlive, &serverStop]() {
                    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                    c2h_recv_loop(s, micRenderId, enableMic, enableMux, routeState, sessionAlive, serverStop);
                    CoUninitialize();
                });
            } else {
                char tmp[64];
                while (sessionAlive.load() && !serverStop.load()) {
                    int n = recv(s, tmp, sizeof(tmp), 0);
                    if (n <= 0) break;
                }
                sessionAlive.store(false);
            }

            if (c2hThread.joinable()) c2hThread.join();
            sessionAlive.store(false);
            {
                std::lock_guard<std::mutex> lk(routeState->mu);
                routeState->stopMonitor = true;
            }
            routeState->cv.notify_all();
            if (spkThread.joinable()) spkThread.join();
            if (monitorThread.joinable()) monitorThread.join();
        }
        CoUninitialize();
    }

private:
    static int16_t float_to_pcm16(float v) {
        return float_to_pcm16_soft(v);
    }

    static void append_pcm16_frames(
        const BYTE* pData, UINT32 numFrames, bool silent,
        uint32_t srcRate, uint16_t srcCh, bool isFloat,
        std::vector<int16_t>& outPcm
    ) {
        append_pcm16_frames_cubic(pData, numFrames, silent, srcRate, srcCh, isFloat, outPcm);
    }

    static bool flush_audio_chunks(
        SOCKET s, std::vector<int16_t>& outPcm, std::atomic<bool>& sessionAlive,
        std::chrono::steady_clock::time_point& lastPacketSentTime
    ) {
        constexpr size_t kChunkSamples = 480 * 2; // 10ms stereo @ 48kHz
        size_t offset = 0;
        while (outPcm.size() - offset >= kChunkSamples) {
            const uint16_t chunkBytes = static_cast<uint16_t>(kChunkSamples * sizeof(int16_t));
            KdaHeader hdr{ KDA1_MAGIC, KDA_TYPE_SPEAKER_PCM16, chunkBytes };
            if (!send_two_buffers_audio(s, &hdr, sizeof(hdr), outPcm.data() + offset, chunkBytes)) {
                sessionAlive.store(false);
                return false;
            }
            lastPacketSentTime = std::chrono::steady_clock::now();
            offset += kChunkSamples;
        }
        if (offset > 0) {
            outPcm.erase(outPcm.begin(), outPcm.begin() + static_cast<std::ptrdiff_t>(offset));
        }
        return true;
    }

    static bool flush_audio_chunks_f32(
        SOCKET s, std::vector<float>& outFloat, std::atomic<bool>& sessionAlive,
        std::chrono::steady_clock::time_point& lastPacketSentTime
    ) {
        constexpr size_t kChunkSamples = 480 * 2; // 10ms stereo @ 48kHz float32 (3840 bytes)
        size_t offset = 0;
        while (outFloat.size() - offset >= kChunkSamples) {
            const uint16_t chunkBytes = static_cast<uint16_t>(kChunkSamples * sizeof(float));
            KdaHeader hdr{ KDA1_MAGIC, KDA_TYPE_SPEAKER_F32, chunkBytes };
            if (!send_two_buffers_audio(s, &hdr, sizeof(hdr), outFloat.data() + offset, chunkBytes)) {
                sessionAlive.store(false);
                return false;
            }
            lastPacketSentTime = std::chrono::steady_clock::now();
            offset += kChunkSamples;
        }
        if (offset > 0) {
            outFloat.erase(outFloat.begin(), outFloat.begin() + static_cast<std::ptrdiff_t>(offset));
        }
        return true;
    }

    static bool maybe_send_audio_heartbeat(
        SOCKET s, std::atomic<bool>& sessionAlive,
        std::chrono::steady_clock::time_point& lastPacketSentTime
    ) {
        auto now = std::chrono::steady_clock::now();
        if ((now - lastPacketSentTime) >= std::chrono::milliseconds(500)) {
            KdaHeader hb{ KDA1_MAGIC, KDA_TYPE_HEARTBEAT, 0 };
            if (!send_all_audio(s, &hb, sizeof(hb))) {
                sessionAlive.store(false);
                return false;
            }
            lastPacketSentTime = now;
        }
        return true;
    }

    static bool send_route_map_json(
        SOCKET s,
        const AppAudioRoutePlan& plan,
        std::string& lastSentJson,
        std::atomic<bool>& sessionAlive,
        std::chrono::steady_clock::time_point& lastPacketSentTime
    ) {
        std::string json = serialize_app_audio_route_map_json(plan);
        if (json == lastSentJson) return true;
        if (json.size() > 8192u) return true;
        KdaHeader hdr{ KDA1_MAGIC, KDA_TYPE_ROUTE_MAP, static_cast<uint16_t>(json.size()) };
        if (!send_two_buffers_audio(s, &hdr, sizeof(hdr), json.data(), json.size())) {
            sessionAlive.store(false);
            return false;
        }
        lastSentJson = std::move(json);
        lastPacketSentTime = std::chrono::steady_clock::now();
        return true;
    }

    static void route_monitor_loop(
        const std::shared_ptr<AudioRouteSharedState>& state,
        std::atomic<bool>& sessionAlive,
        std::atomic<bool>& serverStop
    ) {
        AppAudioRoutingPlanner planner;
        const DWORD selfPid = GetCurrentProcessId();
        while (sessionAlive.load() && !serverStop.load()) {
            AppAudioRouteControl ctrlCopy;
            std::vector<DWORD> failedCopy;
            {
                std::unique_lock<std::mutex> lk(state->mu);
                if (state->stopMonitor) break;
                ctrlCopy = state->control;
                failedCopy.swap(state->failedRoots);
                state->controlDirty = false;
            }
            const uint64_t nowMs = GetTickCount64();
            for (DWORD fpid : failedCopy) {
                planner.mark_root_failed(fpid, nowMs);
            }
            AppAudioRoutePlan nextPlan{};
            if (ctrlCopy.enabled && ctrlCopy.spatial && !ctrlCopy.windows.empty()) {
                populate_window_effective_pids(ctrlCopy);
                auto tree = snapshot_process_tree();
                auto sessions = collect_active_audio_sessions(selfPid);
                nextPlan = planner.compute_plan(ctrlCopy, tree, sessions, selfPid, nowMs);
            } else {
                planner.reset();
            }

            {
                std::lock_guard<std::mutex> lk(state->mu);
                state->plan = std::move(nextPlan);
                state->planVersion++;
            }

            {
                std::unique_lock<std::mutex> lk(state->mu);
                state->cv.wait_for(lk, std::chrono::milliseconds(200), [&]() {
                    return state->stopMonitor || !sessionAlive.load() || serverStop.load() ||
                           state->controlDirty || !state->failedRoots.empty();
                });
                if (state->stopMonitor) break;
            }
        }
    }

    static bool send_kda2_audio_chunk_dtx(
        SOCKET s,
        uint32_t routeId,
        bool preferFloat,
        const float* floatSamples,
        const int16_t* pcmSamples,
        int& consecutiveSilentBlocks,
        bool& dtxMuted,
        std::atomic<bool>& sessionAlive,
        std::chrono::steady_clock::time_point& lastPacketSentTime
    ) {
        constexpr size_t kChunkSamples = 480u * 2u;
        float maxPeak = 0.0f;
        if (preferFloat) {
            for (size_t i = 0; i < kChunkSamples; ++i) {
                float a = std::fabs(floatSamples[i]);
                if (a > maxPeak) maxPeak = a;
            }
        } else {
            for (size_t i = 0; i < kChunkSamples; ++i) {
                float a = std::fabs(static_cast<float>(pcmSamples[i]) / 32768.0f);
                if (a > maxPeak) maxPeak = a;
            }
        }

        if (maxPeak < kAppAudioDtxSilenceThreshold) {
            consecutiveSilentBlocks++;
            if (dtxMuted) {
                return true;
            }
            if (consecutiveSilentBlocks >= kAppAudioDtxSilenceBlocks) {
                Kda2Header silHdr{ KDA2_MAGIC, KDA_TYPE_ROUTE_SILENT, 0u, routeId };
                if (!send_all_audio(s, &silHdr, sizeof(silHdr))) {
                    sessionAlive.store(false);
                    return false;
                }
                dtxMuted = true;
                lastPacketSentTime = std::chrono::steady_clock::now();
                return true;
            }
        } else {
            consecutiveSilentBlocks = 0;
            dtxMuted = false;
        }

        if (preferFloat) {
            const uint16_t chunkBytes = static_cast<uint16_t>(kChunkSamples * sizeof(float));
            Kda2Header hdr{ KDA2_MAGIC, KDA_TYPE_SPEAKER_F32, chunkBytes, routeId };
            if (!send_two_buffers_audio(s, &hdr, sizeof(hdr), floatSamples, chunkBytes)) {
                sessionAlive.store(false);
                return false;
            }
        } else {
            const uint16_t chunkBytes = static_cast<uint16_t>(kChunkSamples * sizeof(int16_t));
            Kda2Header hdr{ KDA2_MAGIC, KDA_TYPE_SPEAKER_PCM16, chunkBytes, routeId };
            if (!send_two_buffers_audio(s, &hdr, sizeof(hdr), pcmSamples, chunkBytes)) {
                sessionAlive.store(false);
                return false;
            }
        }
        lastPacketSentTime = std::chrono::steady_clock::now();
        return true;
    }

    static void speaker_hybrid_loop(
        SOCKET s,
        ScopedAudioEndpointSwitch& epSwitch,
        bool mutePc,
        bool preferFloat,
        const std::shared_ptr<AudioRouteSharedState>& state,
        std::atomic<bool>& sessionAlive,
        std::atomic<bool>& serverStop
    ) {
        const char* wireTag = preferFloat ? "f32" : "s16";
        winrt::com_ptr<IAudioClient> globalClient;
        winrt::com_ptr<IAudioCaptureClient> globalCap;
        HANDLE globalEv = nullptr;
        std::vector<int16_t> globalPcm;
        std::vector<float> globalFloat;
        globalPcm.reserve(960 * 2);
        globalFloat.reserve(960 * 2);

        auto close_global = [&]() {
            if (globalClient) globalClient->Stop();
            globalCap = nullptr;
            globalClient = nullptr;
            if (globalEv) {
                CloseHandle(globalEv);
                globalEv = nullptr;
            }
            globalPcm.clear();
            globalFloat.clear();
        };

        auto ensure_global = [&]() -> bool {
            if (globalClient && globalCap && globalEv) return true;
            if (!try_open_process_loopback(globalClient, globalCap, globalEv)) {
                return false;
            }
            if (FAILED(globalClient->Start())) {
                close_global();
                return false;
            }
            DESK2XR_LOG_INFO("[audio] Hybrid single-stream global Process Loopback active (wire=%s)", wireTag);
            return true;
        };

        std::vector<std::unique_ptr<ProcessLoopbackTap>> appTaps;
        std::vector<std::unique_ptr<ProcessLoopbackTap>> residualTaps;
        int residualSilentBlocks = 0;
        bool residualDtxMuted = false;
        uint64_t lastResidualEmitMs = 0ULL;
        auto close_split_taps = [&]() {
            appTaps.clear();
            residualTaps.clear();
            residualSilentBlocks = 0;
            residualDtxMuted = false;
            lastResidualEmitMs = 0ULL;
        };

        auto push_failed_root = [&](DWORD rootPid) {
            if (rootPid == 0) return;
            {
                std::lock_guard<std::mutex> lk(state->mu);
                state->failedRoots.push_back(rootPid);
            }
            state->cv.notify_all();
        };

        bool inSplit = false;
        uint64_t appliedPlanVersion = 0;
        AppAudioRoutePlan activePlan{};
        std::string lastSentRouteMapJson;
        auto lastPacketSentTime = std::chrono::steady_clock::now();
        auto lastEpCheck = lastPacketSentTime;
        bool fallbackToLegacyEndpoint = false;

        if (!ensure_global()) {
            if (mutePc) epSwitch.activate_virtual_speaker_fallback();
            fallbackToLegacyEndpoint = true;
        } else {
            if (mutePc) epSwitch.enable_endpoint_mute_fallback();
        }

        while (!fallbackToLegacyEndpoint && sessionAlive.load() && !serverStop.load()) {
            // Reconcile plan changes from the background monitor thread.
            uint64_t latestVer = 0;
            AppAudioRoutePlan latestPlan{};
            bool hasNewPlan = false;
            {
                std::lock_guard<std::mutex> lk(state->mu);
                if (state->planVersion != appliedPlanVersion) {
                    latestVer = state->planVersion;
                    latestPlan = state->plan;
                    hasNewPlan = true;
                }
            }

            if (hasNewPlan) {
                appliedPlanVersion = latestVer;
                if (!latestPlan.splitMode) {
                    if (inSplit) {
                        close_split_taps();
                        inSplit = false;
                        DESK2XR_LOG_INFO("[audio] Hybrid switched split -> single");
                    }
                    activePlan = latestPlan;
                    if (!ensure_global()) {
                        fallbackToLegacyEndpoint = true;
                        break;
                    }
                    if (!send_route_map_json(s, activePlan, lastSentRouteMapJson, sessionAlive, lastPacketSentTime)) {
                        break;
                    }
                } else {
                    // Reconcile app taps (reuse matching rootPid taps to avoid glitches).
                    std::vector<std::unique_ptr<ProcessLoopbackTap>> nextAppTaps;
                    std::vector<AppAudioRouteEntry> okRoutes;
                    for (const auto& r : latestPlan.appRoutes) {
                        std::unique_ptr<ProcessLoopbackTap> found;
                        for (auto& existing : appTaps) {
                            if (existing && existing->rootPid == r.rootPid) {
                                existing->routeId = r.routeId;
                                found = std::move(existing);
                                break;
                            }
                        }
                        if (!found) {
                            auto nt = std::make_unique<ProcessLoopbackTap>();
                            if (nt->open(r.rootPid, r.routeId)) {
                                found = std::move(nt);
                            } else {
                                DESK2XR_LOG_WARN("[audio] App Process Loopback open failed for pid=%lu",
                                                 static_cast<unsigned long>(r.rootPid));
                                push_failed_root(r.rootPid);
                            }
                        }
                        if (found) {
                            nextAppTaps.push_back(std::move(found));
                            okRoutes.push_back(r);
                        }
                    }

                    // Reconcile residual taps.
                    std::vector<std::unique_ptr<ProcessLoopbackTap>> nextResTaps;
                    std::vector<DWORD> okResPids;
                    bool residualTapAdded = false;
                    for (DWORD rPid : latestPlan.residualRootPids) {
                        std::unique_ptr<ProcessLoopbackTap> found;
                        for (auto& existing : residualTaps) {
                            if (existing && existing->rootPid == rPid) {
                                found = std::move(existing);
                                break;
                            }
                        }
                        if (!found) {
                            auto nt = std::make_unique<ProcessLoopbackTap>();
                            if (nt->open(rPid, 0u)) {
                                found = std::move(nt);
                                residualTapAdded = true;
                            } else {
                                push_failed_root(rPid);
                            }
                        }
                        if (found) {
                            nextResTaps.push_back(std::move(found));
                            okResPids.push_back(rPid);
                        }
                    }

                    if (okRoutes.empty()) {
                        close_split_taps();
                        inSplit = false;
                        activePlan = AppAudioRoutePlan{};
                        if (!ensure_global()) {
                            fallbackToLegacyEndpoint = true;
                            break;
                        }
                        if (!send_route_map_json(s, activePlan, lastSentRouteMapJson, sessionAlive, lastPacketSentTime)) {
                            break;
                        }
                    } else {
                        if (residualTapAdded && nextResTaps.size() >= 2u) {
                            for (auto& rt : nextResTaps) {
                                if (rt) rt->trim_pending_to_max_chunks(preferFloat, 1u);
                            }
                        }
                        bool routesChanged = (activePlan.appRoutes.size() != okRoutes.size()) ||
                            (activePlan.residualRootPids != okResPids);
                        if (!routesChanged) {
                            for (size_t i = 0; i < okRoutes.size(); ++i) {
                                if (activePlan.appRoutes[i].rootPid != okRoutes[i].rootPid ||
                                    activePlan.appRoutes[i].routeId != okRoutes[i].routeId ||
                                    activePlan.appRoutes[i].windowId != okRoutes[i].windowId) {
                                    routesChanged = true;
                                    break;
                                }
                            }
                        }
                        if (!inSplit) {
                            close_global();
                            inSplit = true;
                            residualSilentBlocks = 0;
                            residualDtxMuted = false;
                            lastResidualEmitMs = 0ULL;
                            DESK2XR_LOG_INFO("[audio] Hybrid switched single -> split (apps=%zu res=%zu)",
                                             okRoutes.size(), okResPids.size());
                        } else if (routesChanged) {
                            DESK2XR_LOG_INFO("[audio] Hybrid split updated (apps=%zu res=%zu)",
                                             okRoutes.size(), okResPids.size());
                        }
                        appTaps = std::move(nextAppTaps);
                        residualTaps = std::move(nextResTaps);
                        activePlan.splitMode = true;
                        activePlan.singleAnchorWindowId.clear();
                        activePlan.appRoutes = std::move(okRoutes);
                        activePlan.residualRootPids = std::move(okResPids);
                        if (!send_route_map_json(s, activePlan, lastSentRouteMapJson, sessionAlive, lastPacketSentTime)) {
                            break;
                        }
                    }
                }
            }

            if (!inSplit) {
                if (!globalEv || !globalCap) {
                    if (!ensure_global()) {
                        fallbackToLegacyEndpoint = true;
                        break;
                    }
                }
                WaitForSingleObject(globalEv, 25);
                if (!sessionAlive.load() || serverStop.load()) break;

                UINT32 pktFrames = 0;
                if (FAILED(globalCap->GetNextPacketSize(&pktFrames))) {
                    close_global();
                    continue;
                }
                bool sockOk = true;
                while (pktFrames > 0 && sessionAlive.load() && !serverStop.load()) {
                    BYTE* pData = nullptr;
                    UINT32 numFrames = 0;
                    DWORD flags = 0;
                    if (FAILED(globalCap->GetBuffer(&pData, &numFrames, &flags, nullptr, nullptr))) {
                        pktFrames = 0;
                        break;
                    }
                    bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !pData;
                    if (preferFloat) {
                        append_float32_frames(pData, numFrames, silent, 48000, 2, true, globalFloat);
                        globalCap->ReleaseBuffer(numFrames);
                        sockOk = flush_audio_chunks_f32(s, globalFloat, sessionAlive, lastPacketSentTime);
                    } else {
                        append_pcm16_frames(pData, numFrames, silent, 48000, 2, true, globalPcm);
                        globalCap->ReleaseBuffer(numFrames);
                        sockOk = flush_audio_chunks(s, globalPcm, sessionAlive, lastPacketSentTime);
                    }
                    if (!sockOk || FAILED(globalCap->GetNextPacketSize(&pktFrames))) break;
                }
                if (!sockOk) break;
            } else {
                // Split mode: wait across all active ProcessLoopbackTap events.
                HANDLE waitHandles[MAXIMUM_WAIT_OBJECTS]{};
                DWORD waitCount = 0;
                for (const auto& t : appTaps) {
                    if (t && t->sampleEvent && waitCount < MAXIMUM_WAIT_OBJECTS) {
                        waitHandles[waitCount++] = t->sampleEvent;
                    }
                }
                for (const auto& t : residualTaps) {
                    if (t && t->sampleEvent && waitCount < MAXIMUM_WAIT_OBJECTS) {
                        waitHandles[waitCount++] = t->sampleEvent;
                    }
                }
                if (waitCount > 0) {
                    WaitForMultipleObjects(waitCount, waitHandles, FALSE, 15);
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
                if (!sessionAlive.load() || serverStop.load()) break;

                constexpr size_t kChunkSamples = 480u * 2u;
                bool sockOk = true;
                for (size_t i = 0; i < appTaps.size(); ++i) {
                    auto& tap = appTaps[i];
                    if (!tap) continue;
                    if (!tap->drain_into_pending(preferFloat)) {
                        push_failed_root(tap->rootPid);
                        tap.reset();
                        continue;
                    }
                    while (tap->has_chunk(preferFloat)) {
                        if (preferFloat) {
                            sockOk = send_kda2_audio_chunk_dtx(
                                s, tap->routeId, true,
                                tap->pendingFloat.data() + tap->pendingFloatOffset, nullptr,
                                tap->consecutiveSilentBlocks, tap->dtxMuted, sessionAlive, lastPacketSentTime);
                            tap->pendingFloatOffset += kChunkSamples;
                        } else {
                            sockOk = send_kda2_audio_chunk_dtx(
                                s, tap->routeId, false,
                                nullptr, tap->pendingPcm.data() + tap->pendingPcmOffset,
                                tap->consecutiveSilentBlocks, tap->dtxMuted, sessionAlive, lastPacketSentTime);
                            tap->pendingPcmOffset += kChunkSamples;
                        }
                        if (!sockOk) break;
                    }
                    tap->compact_if_needed(preferFloat);
                    if (!sockOk) break;
                }
                if (!sockOk) break;

                // Drain and mix residual taps into route_id = 0.
                if (!residualTaps.empty()) {
                    for (auto& rt : residualTaps) {
                        if (!rt) continue;
                        if (!rt->drain_into_pending(preferFloat)) {
                            push_failed_root(rt->rootPid);
                            rt.reset();
                        }
                    }
                    while (sessionAlive.load() && !serverStop.load()) {
                        const uint64_t nowTick = GetTickCount64();
                        size_t readyCount = 0u;
                        size_t liveActiveCount = 0u;
                        size_t maxPendingChunks = 0u;
                        for (const auto& rt : residualTaps) {
                            if (!rt) continue;
                            const size_t pc = rt->pending_chunks(preferFloat);
                            if (pc > maxPendingChunks) maxPendingChunks = pc;
                            const bool hasChunk = (pc >= 1u);
                            if (hasChunk) readyCount++;
                            const bool recentPkt = (rt->lastPacketTickMs != 0ULL &&
                                                    nowTick >= rt->lastPacketTickMs &&
                                                    (nowTick - rt->lastPacketTickMs) < 45ULL);
                            if (hasChunk || recentPkt) liveActiveCount++;
                        }
                        if (!should_emit_residual_mix_chunk(readyCount, liveActiveCount, maxPendingChunks, nowTick, lastResidualEmitMs)) {
                            break;
                        }
                        lastResidualEmitMs = nowTick;
                        float mixF[kChunkSamples]{};
                        for (auto& rt : residualTaps) {
                            if (!rt || !rt->has_chunk(preferFloat)) continue;
                            if (preferFloat) {
                                const float* src = rt->pendingFloat.data() + rt->pendingFloatOffset;
                                for (size_t k = 0; k < kChunkSamples; ++k) {
                                    mixF[k] += src[k];
                                }
                                rt->pendingFloatOffset += kChunkSamples;
                            } else {
                                const int16_t* src = rt->pendingPcm.data() + rt->pendingPcmOffset;
                                for (size_t k = 0; k < kChunkSamples; ++k) {
                                    mixF[k] += static_cast<float>(src[k]) / 32768.0f;
                                }
                                rt->pendingPcmOffset += kChunkSamples;
                            }
                        }
                        for (size_t k = 0; k < kChunkSamples; ++k) {
                            mixF[k] = sanitize_audio_float(mixF[k]);
                        }
                        if (preferFloat) {
                            sockOk = send_kda2_audio_chunk_dtx(
                                s, 0u, true, mixF, nullptr,
                                residualSilentBlocks, residualDtxMuted, sessionAlive, lastPacketSentTime);
                        } else {
                            int16_t mixP[kChunkSamples]{};
                            for (size_t k = 0; k < kChunkSamples; ++k) {
                                mixP[k] = float_to_pcm16_soft(mixF[k]);
                            }
                            sockOk = send_kda2_audio_chunk_dtx(
                                s, 0u, false, nullptr, mixP,
                                residualSilentBlocks, residualDtxMuted, sessionAlive, lastPacketSentTime);
                        }
                        if (!sockOk) break;
                    }
                    for (auto& rt : residualTaps) {
                        if (rt) rt->compact_if_needed(preferFloat);
                    }
                    if (!sockOk) break;
                }
            }

            if (!maybe_send_audio_heartbeat(s, sessionAlive, lastPacketSentTime)) break;
            auto now = std::chrono::steady_clock::now();
            if (mutePc && (now - lastEpCheck) >= std::chrono::seconds(1)) {
                lastEpCheck = now;
                epSwitch.refresh_endpoint_mute_if_default_changed();
            }
        }

        close_split_taps();
        close_global();

        if (fallbackToLegacyEndpoint && sessionAlive.load() && !serverStop.load()) {
            speaker_loopback_loop(s, epSwitch, mutePc, preferFloat, sessionAlive, serverStop);
        }
    }

    static void speaker_loopback_loop(
        SOCKET s, ScopedAudioEndpointSwitch& epSwitch, bool mutePc, bool preferFloat,
        std::atomic<bool>& sessionAlive, std::atomic<bool>& serverStop
    ) {
        const char* wireTag = preferFloat ? "f32" : "s16";
        // Primary path (Windows 10 20H1+ / Windows 11): pre-volume, pre-mute Process Loopback
        while (sessionAlive.load() && !serverStop.load()) {
            winrt::com_ptr<IAudioClient> procClient;
            winrt::com_ptr<IAudioCaptureClient> procCap;
            HANDLE hSampleEv = nullptr;
            if (!try_open_process_loopback(procClient, procCap, hSampleEv)) {
                if (mutePc) {
                    epSwitch.activate_virtual_speaker_fallback();
                }
                break; // Fall back to endpoint loopback on older Windows builds
            }
            DESK2XR_LOG_INFO("[audio] Using Windows Process Loopback (pre-volume/pre-mute 48kHz stereo, wire=%s)", wireTag);
            if (mutePc) {
                epSwitch.enable_endpoint_mute_fallback();
            }
            if (FAILED(procClient->Start())) {
                if (hSampleEv) CloseHandle(hSampleEv);
                break;
            }

            std::vector<int16_t> outPcm;
            std::vector<float> outFloat;
            outPcm.reserve(960 * 2);
            outFloat.reserve(960 * 2);
            auto lastPacketSentTime = std::chrono::steady_clock::now();
            auto lastEpCheck = lastPacketSentTime;
            bool shouldExit = false;

            while (sessionAlive.load() && !serverStop.load()) {
                WaitForSingleObject(hSampleEv, 100);
                if (!sessionAlive.load() || serverStop.load()) {
                    shouldExit = true;
                    break;
                }

                UINT32 pktFrames = 0;
                if (FAILED(procCap->GetNextPacketSize(&pktFrames))) {
                    break; // Reopen process loopback
                }
                while (pktFrames > 0 && sessionAlive.load() && !serverStop.load()) {
                    BYTE* pData = nullptr;
                    UINT32 numFrames = 0;
                    DWORD flags = 0;
                    if (FAILED(procCap->GetBuffer(&pData, &numFrames, &flags, nullptr, nullptr))) {
                        pktFrames = 0;
                        break;
                    }
                    bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !pData;
                    bool flushed = false;
                    if (preferFloat) {
                        append_float32_frames(pData, numFrames, silent, 48000, 2, true, outFloat);
                        procCap->ReleaseBuffer(numFrames);
                        flushed = flush_audio_chunks_f32(s, outFloat, sessionAlive, lastPacketSentTime);
                    } else {
                        append_pcm16_frames(pData, numFrames, silent, 48000, 2, true, outPcm);
                        procCap->ReleaseBuffer(numFrames);
                        flushed = flush_audio_chunks(s, outPcm, sessionAlive, lastPacketSentTime);
                    }

                    if (!flushed) {
                        shouldExit = true;
                        break;
                    }
                    if (FAILED(procCap->GetNextPacketSize(&pktFrames))) {
                        pktFrames = 0;
                        break;
                    }
                }
                if (!sessionAlive.load() || serverStop.load()) {
                    shouldExit = true;
                    break;
                }
                if (!maybe_send_audio_heartbeat(s, sessionAlive, lastPacketSentTime)) {
                    shouldExit = true;
                    break;
                }
                auto now = std::chrono::steady_clock::now();
                if (mutePc && (now - lastEpCheck) >= std::chrono::seconds(1)) {
                    lastEpCheck = now;
                    epSwitch.refresh_endpoint_mute_if_default_changed();
                }
            }

            procClient->Stop();
            if (hSampleEv) CloseHandle(hSampleEv);
            if (shouldExit || !sessionAlive.load() || serverStop.load()) {
                return;
            }
        }

        // Legacy fallback: IMMDevice default endpoint loopback capture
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
            DESK2XR_LOG_INFO("[audio] Using endpoint loopback (%u Hz, %u ch, float=%d, wire=%s)",
                             srcRate, static_cast<unsigned>(srcCh), isFloat ? 1 : 0, wireTag);

            std::vector<int16_t> outPcm;
            std::vector<float> outFloat;
            outPcm.reserve(960 * 2); // 20ms @ 48kHz stereo
            outFloat.reserve(960 * 2);
            auto lastEpCheck = std::chrono::steady_clock::now();
            auto lastPacketSentTime = lastEpCheck;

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
                    if (!maybe_send_audio_heartbeat(s, sessionAlive, lastPacketSentTime)) break;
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
                    bool flushed = false;
                    if (preferFloat) {
                        append_float32_frames(pData, numFrames, silent, srcRate, srcCh, isFloat, outFloat);
                        capService->ReleaseBuffer(numFrames);
                        flushed = flush_audio_chunks_f32(s, outFloat, sessionAlive, lastPacketSentTime);
                    } else {
                        append_pcm16_frames(pData, numFrames, silent, srcRate, srcCh, isFloat, outPcm);
                        capService->ReleaseBuffer(numFrames);
                        flushed = flush_audio_chunks(s, outPcm, sessionAlive, lastPacketSentTime);
                    }

                    if (!flushed) break;
                    if (FAILED(capService->GetNextPacketSize(&pktFrames))) break;
                }
                if (!maybe_send_audio_heartbeat(s, sessionAlive, lastPacketSentTime)) break;
            }

            capClient->Stop();
            if (silenceClient) silenceClient->Stop();
        }
    }

    static void c2h_recv_loop(
        SOCKET s,
        const std::wstring& prefRenderId,
        bool enableMic,
        bool enableMux,
        const std::shared_ptr<AudioRouteSharedState>& routeState,
        std::atomic<bool>& sessionAlive,
        std::atomic<bool>& serverStop
    ) {
        winrt::com_ptr<IMMDeviceEnumerator> en;
        winrt::com_ptr<IMMDevice> dev;
        winrt::com_ptr<IAudioClient> renderClient;
        winrt::com_ptr<IAudioRenderClient> renderService;
        uint32_t dstRate = 48000;
        uint16_t dstCh = 2;
        bool isFloat = true;
        UINT32 bufFrames = 0;

        if (enableMic) {
            if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.put()))) && en) {
                std::wstring steamMicRenderId = !prefRenderId.empty()
                    ? prefRenderId
                    : find_audio_endpoint_id(en.get(), eRender, L"Steam Streaming Microphone");
                if (!steamMicRenderId.empty() && SUCCEEDED(en->GetDevice(steamMicRenderId.c_str(), dev.put())) && dev) {
                    if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, renderClient.put_void())) && renderClient) {
                        WAVEFORMATEX* wf = nullptr;
                        if (SUCCEEDED(renderClient->GetMixFormat(&wf)) && wf) {
                            if (SUCCEEDED(renderClient->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, wf, nullptr))) {
                                if (SUCCEEDED(renderClient->GetService(IID_PPV_ARGS(renderService.put()))) && renderService) {
                                    renderClient->GetBufferSize(&bufFrames);
                                    dstRate = wf->nSamplesPerSec;
                                    dstCh = wf->nChannels;
                                    isFloat = is_waveformat_ieee_float(wf);
                                    if (SUCCEEDED(renderClient->Start())) {
                                        DESK2XR_LOG_INFO("[audio] Virtual mic render injection started (%u Hz, %u ch)",
                                                         dstRate, static_cast<unsigned>(dstCh));
                                    } else {
                                        renderClient = nullptr;
                                        renderService = nullptr;
                                    }
                                }
                            }
                            CoTaskMemFree(wf);
                        }
                    }
                }
            }
            if (!renderClient || !renderService) {
                DESK2XR_LOG_WARN("[audio] WARN: Failed to initialize virtual mic render injection client");
            }
        }

        std::vector<uint8_t> payload;
        bool needPrebuffer = true;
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
            if (hdr.type == KDA_TYPE_ROUTE_CONTROL && enableMux && hdr.payload_len > 0 && hdr.payload_len <= 8192) {
                std::string json(reinterpret_cast<const char*>(payload.data()), payload.size());
                AppAudioRouteControl parsed;
                if (parse_app_audio_route_control_json(json, parsed) && routeState) {
                    {
                        std::lock_guard<std::mutex> lk(routeState->mu);
                        routeState->control = std::move(parsed);
                        routeState->controlDirty = true;
                    }
                    routeState->cv.notify_all();
                }
                continue;
            }
            if (!enableMic) continue;
            if (hdr.type == KDA_TYPE_MIC_PCM16 && XrAudioTapRegistry::is_vr_mic_muted()) continue;
            if (hdr.type == KDA_TYPE_MIC_PCM16 && hdr.payload_len >= 2) {
                XrAudioTapRegistry::notify_legacy_mic_pcm16_mono(
                    reinterpret_cast<const int16_t*>(payload.data()),
                    static_cast<size_t>(hdr.payload_len) / sizeof(int16_t));
            }
            if (hdr.type != KDA_TYPE_MIC_PCM16 || !renderClient || !renderService || hdr.payload_len < 2) continue;

            const int16_t* monoIn = reinterpret_cast<const int16_t*>(payload.data());
            uint32_t inSamples = hdr.payload_len / sizeof(int16_t);
            uint32_t outFrames = (dstRate == 48000)
                ? inSamples
                : static_cast<uint32_t>((static_cast<uint64_t>(inSamples) * dstRate) / 48000ULL);
            if (outFrames == 0) continue;

            UINT32 pad = 0;
            if (FAILED(renderClient->GetCurrentPadding(&pad))) continue;
            if (needPrebuffer || pad == 0) {
                UINT32 preTarget = std::max<UINT32>((dstRate * 30u) / 1000u, 1u);
                UINT32 availForPre = (bufFrames > pad + outFrames) ? (bufFrames - pad - outFrames) : 0u;
                UINT32 preFrames = std::min(preTarget, availForPre);
                if (preFrames > 0) {
                    BYTE* pSil = nullptr;
                    if (SUCCEEDED(renderService->GetBuffer(preFrames, &pSil)) && pSil) {
                        renderService->ReleaseBuffer(preFrames, AUDCLNT_BUFFERFLAGS_SILENT);
                    }
                    if (FAILED(renderClient->GetCurrentPadding(&pad))) continue;
                }
                needPrebuffer = false;
            }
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
