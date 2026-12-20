#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#include <objbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <winrt/base.h>

#include "media_core.hpp"
#include "audio.hpp"
#include "logger_win.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace desk2xr {

// Windows Media Foundation AAC-LC encoder (48kHz Stereo, 160kbps, Raw AAC payloadType=0).
// Caches both the 2-byte AudioSpecificConfig (for RTMP/FLV) and full MF_MT_USER_DATA (for MP4).
class XrMfAacEncoder {
public:
    static constexpr uint32_t kSampleRate = 48000u;
    static constexpr uint16_t kChannels = 2u;
    static constexpr uint32_t kBitrateBps = 160000u;
    static constexpr size_t kAacFrameSamples = 1024u;

    ~XrMfAacEncoder() { shutdown(); }

    bool init(uint32_t sampleRate = kSampleRate, uint16_t channels = kChannels, uint32_t bitrateBps = kBitrateBps) {
        shutdown();
        m_sampleRate = sampleRate;
        m_channels = channels;
        m_bitrateBps = bitrateBps;

        const HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (coHr == S_OK) m_comOwned = true;
        if (FAILED(MFStartup(MF_VERSION))) {
            shutdown();
            return false;
        }
        m_mfStarted = true;

        MFT_REGISTER_TYPE_INFO inInfo{ MFMediaType_Audio, MFAudioFormat_PCM };
        MFT_REGISTER_TYPE_INFO outInfo{ MFMediaType_Audio, MFAudioFormat_AAC };
        IMFActivate** activates = nullptr;
        UINT32 count = 0;
        HRESULT hr = MFTEnumEx(
            MFT_CATEGORY_AUDIO_ENCODER,
            MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER,
            &inInfo, &outInfo, &activates, &count);
        if (FAILED(hr) || count == 0 || !activates) {
            DESK2XR_LOG_WARN("[xr_aac] No MF AAC encoder found (hr=0x%08X)", static_cast<unsigned>(hr));
            shutdown();
            return false;
        }
        hr = activates[0]->ActivateObject(IID_PPV_ARGS(m_mft.put()));
        for (UINT32 i = 0; i < count; ++i) activates[i]->Release();
        CoTaskMemFree(activates);
        if (FAILED(hr) || !m_mft) {
            DESK2XR_LOG_WARN("[xr_aac] ActivateObject failed (hr=0x%08X)", static_cast<unsigned>(hr));
            shutdown();
            return false;
        }

        winrt::com_ptr<IMFMediaType> inMt;
        if (FAILED(MFCreateMediaType(inMt.put()))) {
            shutdown();
            return false;
        }
        inMt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        inMt->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        inMt->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16u);
        inMt->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, m_sampleRate);
        inMt->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, m_channels);
        inMt->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, m_channels * 2u);
        inMt->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, m_sampleRate * m_channels * 2u);
        hr = m_mft->SetInputType(0, inMt.get(), 0);
        if (FAILED(hr)) {
            DESK2XR_LOG_WARN("[xr_aac] SetInputType failed (hr=0x%08X)", static_cast<unsigned>(hr));
            shutdown();
            return false;
        }

        winrt::com_ptr<IMFMediaType> outMt;
        if (FAILED(MFCreateMediaType(outMt.put()))) {
            shutdown();
            return false;
        }
        outMt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        outMt->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
        outMt->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16u);
        outMt->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, m_sampleRate);
        outMt->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, m_channels);
        outMt->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, m_bitrateBps / 8u);
        outMt->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, 0u); // Raw AAC (no ADTS)
        outMt->SetUINT32(MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION, 0x29u); // AAC-LC Level 4
        hr = m_mft->SetOutputType(0, outMt.get(), 0);
        if (FAILED(hr)) {
            // Retry with 128kbps fallback
            outMt->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 16000u);
            hr = m_mft->SetOutputType(0, outMt.get(), 0);
            if (FAILED(hr)) {
                DESK2XR_LOG_WARN("[xr_aac] SetOutputType failed (hr=0x%08X)", static_cast<unsigned>(hr));
                shutdown();
                return false;
            }
            m_bitrateBps = 128000u;
        }

        winrt::com_ptr<IMFMediaType> actualOut;
        if (SUCCEEDED(m_mft->GetOutputCurrentType(0, actualOut.put())) && actualOut) {
            UINT32 udLen = 0;
            if (SUCCEEDED(actualOut->GetBlobSize(MF_MT_USER_DATA, &udLen)) && udLen > 0) {
                m_userDataBlob.resize(udLen);
                if (SUCCEEDED(actualOut->GetBlob(MF_MT_USER_DATA, m_userDataBlob.data(), udLen, &udLen))) {
                    m_userDataBlob.resize(udLen);
                    // Windows HEAACWAVEINFO header is 12 bytes followed by AudioSpecificConfig
                    if (m_userDataBlob.size() >= 14u) {
                        m_asc.assign(m_userDataBlob.begin() + 12, m_userDataBlob.begin() + 14);
                    }
                } else {
                    m_userDataBlob.clear();
                }
            }
        }
        if (m_asc.size() < 2u) {
            m_asc = build_default_asc(m_sampleRate, m_channels);
        }

        m_mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        m_mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        m_pcmAccum.clear();
        m_hasAccumPts = false;
        m_initialized = true;
        return true;
    }

    void shutdown() {
        if (m_mft) {
            m_mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
            m_mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        }
        m_mft = nullptr;
        m_initialized = false;
        m_pcmAccum.clear();
        m_hasAccumPts = false;
        if (m_mfStarted) {
            MFShutdown();
            m_mfStarted = false;
        }
        if (m_comOwned) {
            CoUninitialize();
            m_comOwned = false;
        }
    }

    bool is_initialized() const { return m_initialized; }
    uint32_t sample_rate() const { return m_sampleRate; }
    uint16_t channels() const { return m_channels; }
    uint32_t bitrate_bps() const { return m_bitrateBps; }
    const std::vector<uint8_t>& asc() const { return m_asc; }
    const std::vector<uint8_t>& user_data_blob() const { return m_userDataBlob; }

    template <typename OnAacFn>
    void encode_block(const AudioBlock& block, OnAacFn&& onAac) {
        if (!m_initialized || !m_mft) return;
        if (!m_hasAccumPts) {
            m_accumPtsUs = block.host_us;
            m_hasAccumPts = true;
        }
        m_pcmAccum.insert(m_pcmAccum.end(), block.pcm.begin(), block.pcm.end());

        const size_t samplesPerFrame = kAacFrameSamples * m_channels;
        const int64_t frameDurUs = static_cast<int64_t>((kAacFrameSamples * 1000000ULL) / m_sampleRate);

        while (m_pcmAccum.size() >= samplesPerFrame) {
            const DWORD bytes = static_cast<DWORD>(samplesPerFrame * sizeof(int16_t));
            winrt::com_ptr<IMFMediaBuffer> buf;
            if (FAILED(MFCreateMemoryBuffer(bytes, buf.put())) || !buf) break;
            BYTE* dst = nullptr;
            if (FAILED(buf->Lock(&dst, nullptr, nullptr)) || !dst) break;
            std::memcpy(dst, m_pcmAccum.data(), bytes);
            buf->Unlock();
            buf->SetCurrentLength(bytes);

            winrt::com_ptr<IMFSample> inSample;
            if (FAILED(MFCreateSample(inSample.put())) || !inSample) break;
            inSample->AddBuffer(buf.get());
            inSample->SetSampleTime(static_cast<LONGLONG>(m_accumPtsUs * 10LL));
            inSample->SetSampleDuration(static_cast<LONGLONG>(frameDurUs * 10LL));

            HRESULT hr = m_mft->ProcessInput(0, inSample.get(), 0);
            if (hr == MF_E_NOTACCEPTING) {
                drain_output(std::forward<OnAacFn>(onAac));
                hr = m_mft->ProcessInput(0, inSample.get(), 0);
            }
            if (FAILED(hr)) {
                break;
            }
            m_pcmAccum.erase(m_pcmAccum.begin(), m_pcmAccum.begin() + static_cast<std::ptrdiff_t>(samplesPerFrame));
            m_accumPtsUs += frameDurUs;
            drain_output(std::forward<OnAacFn>(onAac));
        }
    }

    static std::vector<uint8_t> build_default_asc(uint32_t sampleRate, uint16_t channels) {
        const uint8_t objType = 2u; // AAC-LC
        const uint8_t freqIdx = static_cast<uint8_t>(AacFrame::sample_rate_index(sampleRate));
        const uint8_t chanCfg = static_cast<uint8_t>(std::clamp<int>(channels, 1, 7));
        const uint8_t b0 = static_cast<uint8_t>((objType << 3) | ((freqIdx >> 1) & 0x07u));
        const uint8_t b1 = static_cast<uint8_t>(((freqIdx & 0x01u) << 7) | ((chanCfg & 0x0Fu) << 3));
        return { b0, b1 };
    }

private:
    template <typename OnAacFn>
    void drain_output(OnAacFn&& onAac) {
        for (;;) {
            MFT_OUTPUT_STREAM_INFO osi{};
            if (FAILED(m_mft->GetOutputStreamInfo(0, &osi))) break;
            const bool mftProvides = ((osi.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) != 0) ||
                                     ((osi.dwFlags & MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES) != 0);
            winrt::com_ptr<IMFSample> localSample;
            MFT_OUTPUT_DATA_BUFFER odb{};
            odb.dwStreamID = 0;
            if (!mftProvides) {
                winrt::com_ptr<IMFMediaBuffer> outBuf;
                if (FAILED(MFCreateMemoryBuffer(std::max<DWORD>(osi.cbSize, 4096u), outBuf.put()))) break;
                if (FAILED(MFCreateSample(localSample.put()))) break;
                localSample->AddBuffer(outBuf.get());
                odb.pSample = localSample.get();
            }
            DWORD status = 0;
            HRESULT hr = m_mft->ProcessOutput(0, 1, &odb, &status);
            if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT || FAILED(hr)) {
                if (odb.pEvents) odb.pEvents->Release();
                if (mftProvides && odb.pSample) odb.pSample->Release();
                break;
            }
            IMFSample* outSamp = odb.pSample ? odb.pSample : localSample.get();
            if (outSamp) {
                winrt::com_ptr<IMFMediaBuffer> buf;
                if (SUCCEEDED(outSamp->ConvertToContiguousBuffer(buf.put())) && buf) {
                    BYTE* p = nullptr;
                    DWORD curLen = 0;
                    if (SUCCEEDED(buf->Lock(&p, nullptr, &curLen)) && p && curLen > 0) {
                        LONGLONG st = 0;
                        outSamp->GetSampleTime(&st);
                        AacFrame af;
                        af.raw_block = std::make_shared<const std::vector<uint8_t>>(p, p + curLen);
                        af.asc = m_asc;
                        af.host_us = static_cast<int64_t>(st / 10LL);
                        af.sample_rate = m_sampleRate;
                        af.channels = static_cast<uint8_t>(m_channels);
                        buf->Unlock();
                        onAac(af);
                    } else if (p) {
                        buf->Unlock();
                    }
                }
            }
            if (odb.pEvents) odb.pEvents->Release();
            if (mftProvides && odb.pSample) odb.pSample->Release();
        }
    }

    bool m_comOwned = false;
    bool m_mfStarted = false;
    bool m_initialized = false;
    uint32_t m_sampleRate = kSampleRate;
    uint16_t m_channels = kChannels;
    uint32_t m_bitrateBps = kBitrateBps;
    winrt::com_ptr<IMFTransform> m_mft;
    std::vector<uint8_t> m_asc;
    std::vector<uint8_t> m_userDataBlob;
    std::vector<int16_t> m_pcmAccum;
    bool m_hasAccumPts = false;
    int64_t m_accumPtsUs = 0;
};

// Host-owned WASAPI Process Loopback feeder (independent of /audio session lifecycle).
class XrHostLoopbackFeeder {
public:
    using OnStereoPcmFn = std::function<void(const int16_t* stereoSamples, size_t frameCount, int64_t hostUs)>;

    ~XrHostLoopbackFeeder() { stop(); }

    void start(OnStereoPcmFn cb) {
        if (m_running.exchange(true)) return;
        m_cb = std::move(cb);
        m_thread = std::thread([this]() { loop(); });
    }

    void stop() {
        if (!m_running.exchange(false)) return;
        if (m_thread.joinable()) m_thread.join();
        m_cb = nullptr;
    }

    bool is_running() const { return m_running.load(); }

private:
    void loop() {
        const HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool comOwned = (coHr == S_OK);
        std::vector<int16_t> pcm;
        pcm.reserve(2048u * 2u);

        while (m_running.load()) {
            winrt::com_ptr<IAudioClient> client;
            winrt::com_ptr<IAudioCaptureClient> cap;
            HANDLE hEv = nullptr;
            if (!try_open_process_loopback(client, cap, hEv)) {
                // Retry calmly on older Windows builds without process loopback
                for (int i = 0; i < 20 && m_running.load(); ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
                continue;
            }
            if (FAILED(client->Start())) {
                if (hEv) CloseHandle(hEv);
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                continue;
            }

            while (m_running.load()) {
                WaitForSingleObject(hEv, 100u);
                if (!m_running.load()) break;
                UINT32 pktFrames = 0;
                if (FAILED(cap->GetNextPacketSize(&pktFrames))) break;
                while (pktFrames > 0 && m_running.load()) {
                    BYTE* pData = nullptr;
                    UINT32 numFrames = 0;
                    DWORD flags = 0;
                    if (FAILED(cap->GetBuffer(&pData, &numFrames, &flags, nullptr, nullptr))) {
                        pktFrames = 0;
                        break;
                    }
                    const bool silent = ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0) || !pData;
                    pcm.resize(static_cast<size_t>(numFrames) * 2u);
                    if (silent) {
                        std::memset(pcm.data(), 0, pcm.size() * sizeof(int16_t));
                    } else {
                        const float* fp = reinterpret_cast<const float*>(pData);
                        for (size_t i = 0; i < static_cast<size_t>(numFrames) * 2u; ++i) {
                            const float c = std::clamp(fp[i], -1.0f, 1.0f);
                            pcm[i] = static_cast<int16_t>(std::lrintf(c * 32767.0f));
                        }
                    }
                    cap->ReleaseBuffer(numFrames);
                    if (m_cb && numFrames > 0) {
                        m_cb(pcm.data(), numFrames, steady_now_us());
                    }
                    if (FAILED(cap->GetNextPacketSize(&pktFrames))) {
                        pktFrames = 0;
                        break;
                    }
                }
            }
            client->Stop();
            if (hEv) CloseHandle(hEv);
        }

        if (comOwned) CoUninitialize();
    }

    std::atomic<bool> m_running{ false };
    OnStereoPcmFn m_cb;
    std::thread m_thread;
};

} // namespace desk2xr
