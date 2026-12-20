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
#include <objbase.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mftransform.h>
#include <mferror.h>
#include <codecapi.h>
#include <strmif.h>
#include <winrt/base.h>

#include "media_core.hpp"
#include "wire_packets.hpp"
#include "net_http_io.hpp"
#include "text_json_win.hpp"
#include "i18n_win.hpp"
#include "logger_win.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

// Reassembles raw Annex-B H.264 byte chunks into individual Access Units (kept for unit testing).
class XrViewAnnexBSplitter {
public:
    template <typename Callback>
    void push_bytes(const uint8_t* data, size_t len, Callback&& onAccessUnit) {
        if (!data || len == 0) return;
        if (m_buf.size() + len > kMaxBufferBytes) {
            reset();
            return;
        }
        m_buf.insert(m_buf.end(), data, data + len);
        m_peekedAtSize = 0;
        drain_complete_nals(std::forward<Callback>(onAccessUnit));
    }

    template <typename Callback>
    void flush_idle(Callback&& onAccessUnit, bool allowTrailingPeek = true) {
        drain_complete_nals(std::forward<Callback>(onAccessUnit));
        if (m_curHasVcl && !m_curAu.empty()) {
            onAccessUnit(m_curAu.data(), m_curAu.size());
            m_curAu.clear();
            m_curHasVcl = false;
        }
        if (!allowTrailingPeek || m_buf.empty() || m_buf.size() == m_peekedAtSize) {
            return;
        }
        size_t scPos = 0, scLen = 0;
        if (find_start_code(0, scPos, scLen) && scPos == 0 && scLen + 1 < m_buf.size()) {
            const uint8_t nalType = m_buf[scLen] & 0x1Fu;
            if (nalType >= 1u && nalType <= 5u) {
                std::vector<uint8_t> peekAu = m_curAu;
                static constexpr uint8_t kStartCode4[4] = { 0x00, 0x00, 0x00, 0x01 };
                peekAu.insert(peekAu.end(), kStartCode4, kStartCode4 + 4);
                peekAu.insert(peekAu.end(), m_buf.begin() + static_cast<std::ptrdiff_t>(scLen), m_buf.end());
                m_peekedAtSize = m_buf.size();
                onAccessUnit(peekAu.data(), peekAu.size());
            }
        }
    }

    void reset() {
        m_buf.clear();
        m_curAu.clear();
        m_curHasVcl = false;
        m_peekedAtSize = 0;
    }

private:
    static constexpr size_t kMaxBufferBytes = 4u * 1024u * 1024u;

    bool find_start_code(size_t from, size_t& outPos, size_t& outLen) const {
        if (m_buf.size() < from + 3u) return false;
        const size_t n = m_buf.size();
        for (size_t i = from; i + 2u < n; ++i) {
            if (m_buf[i] == 0x00 && m_buf[i + 1] == 0x00) {
                if (m_buf[i + 2] == 0x01) {
                    outPos = i;
                    outLen = 3u;
                    return true;
                }
                if (i + 3u < n && m_buf[i + 2] == 0x00 && m_buf[i + 3] == 0x01) {
                    outPos = i;
                    outLen = 4u;
                    return true;
                }
            }
        }
        return false;
    }

    template <typename Callback>
    void drain_complete_nals(Callback&& onAccessUnit) {
        size_t sc0 = 0, sc0Len = 0;
        if (!find_start_code(0, sc0, sc0Len)) {
            if (m_buf.size() > 3u) {
                m_buf.erase(m_buf.begin(), m_buf.end() - 3u);
            }
            return;
        }
        if (sc0 > 0) {
            m_buf.erase(m_buf.begin(), m_buf.begin() + static_cast<std::ptrdiff_t>(sc0));
        }

        size_t offset = 0;
        while (true) {
            size_t curPos = 0, curLen = 0;
            if (!find_start_code(offset, curPos, curLen)) break;
            size_t nextPos = 0, nextLen = 0;
            if (!find_start_code(curPos + curLen, nextPos, nextLen)) {
                offset = curPos;
                break;
            }
            const size_t nalOff = curPos + curLen;
            const size_t nalEnd = nextPos;
            if (nalEnd > nalOff) {
                process_nal(m_buf.data() + nalOff, nalEnd - nalOff, std::forward<Callback>(onAccessUnit));
            }
            offset = nextPos;
        }

        if (offset > 0) {
            m_buf.erase(m_buf.begin(), m_buf.begin() + static_cast<std::ptrdiff_t>(offset));
        }
    }

    template <typename Callback>
    void process_nal(const uint8_t* nal, size_t len, Callback&& onAccessUnit) {
        if (!nal || len == 0) return;
        const uint8_t nalType = nal[0] & 0x1Fu;
        const bool isVcl = (nalType >= 1u && nalType <= 5u);

        bool startsNewAu = false;
        if (m_curHasVcl) {
            if (nalType == 9u || nalType == 7u || nalType == 8u || nalType == 6u) {
                startsNewAu = true;
            } else if (isVcl && len >= 2u && (nal[1] & 0x80u) != 0u) {
                startsNewAu = true;
            }
        }
        if (startsNewAu && !m_curAu.empty()) {
            onAccessUnit(m_curAu.data(), m_curAu.size());
            m_curAu.clear();
            m_curHasVcl = false;
        }

        static constexpr uint8_t kStartCode4[4] = { 0x00, 0x00, 0x00, 0x01 };
        m_curAu.insert(m_curAu.end(), kStartCode4, kStartCode4 + 4);
        m_curAu.insert(m_curAu.end(), nal, nal + len);
        if (isVcl) {
            m_curHasVcl = true;
        }
    }

    std::vector<uint8_t> m_buf;
    std::vector<uint8_t> m_curAu;
    bool m_curHasVcl = false;
    size_t m_peekedAtSize = 0;
};

// Low-latency Media Foundation H.264 decoder (prefers D3D11 hardware MFT, falls back to sync SW MFT).
class XrViewH264Decoder {
public:
    ~XrViewH264Decoder() { shutdown(); }

    bool is_hardware() const { return m_isHardware; }

    bool init(uint32_t initialW = 1920u, uint32_t initialH = 1200u, bool preferHardware = true) {
        shutdown();

        const HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (coHr == S_OK) {
            m_comOwned = true;
        }

        if (FAILED(MFStartup(MF_VERSION))) {
            DESK2XR_LOG_WARN("[xr_view] MFStartup failed");
            shutdown();
            return false;
        }
        m_mfStarted = true;

        if (preferHardware && try_init_mft(initialW, initialH, true)) {
            DESK2XR_LOG_INFO("[xr_view] H.264 decoder initialized (hardware D3D11 MFT, async=%d)", m_isAsync ? 1 : 0);
            m_initialized = true;
            return true;
        }
        release_mft_only();
        if (try_init_mft(initialW, initialH, false)) {
            DESK2XR_LOG_INFO("[xr_view] H.264 decoder initialized (software sync MFT)");
            m_initialized = true;
            return true;
        }
        DESK2XR_LOG_WARN("[xr_view] No usable H.264 decoder MFT found");
        shutdown();
        return false;
    }

    void shutdown() {
        release_mft_only();
        m_initialized = false;
        if (m_mfStarted) {
            MFShutdown();
            m_mfStarted = false;
        }
        if (m_comOwned) {
            CoUninitialize();
            m_comOwned = false;
        }
    }

    template <typename OnFrameFn>
    bool decode_access_unit(const uint8_t* data, size_t len, uint64_t ptsUs, OnFrameFn&& onFrame) {
        if (!m_initialized || !m_mft || !data || len == 0) return false;

        winrt::com_ptr<IMFMediaBuffer> inBuf;
        if (FAILED(MFCreateMemoryBuffer(static_cast<DWORD>(len), inBuf.put()))) return false;
        BYTE* dst = nullptr;
        if (FAILED(inBuf->Lock(&dst, nullptr, nullptr))) return false;
        std::memcpy(dst, data, len);
        inBuf->Unlock();
        inBuf->SetCurrentLength(static_cast<DWORD>(len));

        winrt::com_ptr<IMFSample> inSample;
        if (FAILED(MFCreateSample(inSample.put()))) return false;
        inSample->AddBuffer(inBuf.get());
        inSample->SetSampleTime(static_cast<LONGLONG>(ptsUs * 10ULL));

        if (m_isAsync) {
            if (!wait_async_need_input(std::forward<OnFrameFn>(onFrame))) {
                return false;
            }
            HRESULT hr = m_mft->ProcessInput(0, inSample.get(), 0);
            if (FAILED(hr)) {
                return false;
            }
            drain_async_available(std::forward<OnFrameFn>(onFrame));
            return true;
        }

        HRESULT hr = m_mft->ProcessInput(0, inSample.get(), 0);
        if (hr == MF_E_NOTACCEPTING) {
            drain_output(std::forward<OnFrameFn>(onFrame));
            hr = m_mft->ProcessInput(0, inSample.get(), 0);
        }
        if (FAILED(hr)) {
            return false;
        }
        drain_output(std::forward<OnFrameFn>(onFrame));
        return true;
    }

    template <typename OnFrameFn>
    void flush_decoder(OnFrameFn&& onFrame) {
        if (!m_initialized || !m_mft) return;
        m_mft->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
        if (m_isAsync) {
            drain_async_available(std::forward<OnFrameFn>(onFrame), 8);
        } else {
            drain_output(std::forward<OnFrameFn>(onFrame));
        }
    }

private:
    void release_mft_only() {
        if (m_mft) {
            m_mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
            m_mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
            if (m_useD3dMgr) {
                m_mft->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, 0);
            }
        }
        m_eventGen = nullptr;
        m_outBuf = nullptr;
        m_outSample = nullptr;
        m_stagingNv12 = nullptr;
        m_mft = nullptr;
        m_dxgiMgr = nullptr;
        m_d3dCtx = nullptr;
        m_d3dDev = nullptr;
        m_useD3dMgr = false;
        m_isAsync = false;
        m_isHardware = false;
        m_pendingNeedInput = 0;
    }

    bool try_init_mft(uint32_t initialW, uint32_t initialH, bool hardware) {
        MFT_REGISTER_TYPE_INFO inType{ MFMediaType_Video, MFVideoFormat_H264 };
        MFT_REGISTER_TYPE_INFO outType{ MFMediaType_Video, MFVideoFormat_NV12 };
        const UINT32 flags = hardware
            ? (MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_ASYNCMFT | MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER)
            : (MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER);
        IMFActivate** activates = nullptr;
        UINT32 count = 0;
        HRESULT hr = MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, flags, &inType, &outType, &activates, &count);
        if (FAILED(hr) || count == 0 || !activates) {
            return false;
        }
        for (UINT32 i = 0; i < count; ++i) {
            winrt::com_ptr<IMFTransform> cand;
            if (SUCCEEDED(activates[i]->ActivateObject(IID_PPV_ARGS(cand.put()))) && cand) {
                if (configure_candidate(cand.get(), initialW, initialH, hardware)) {
                    m_mft = cand;
                    for (UINT32 j = 0; j < count; ++j) activates[j]->Release();
                    CoTaskMemFree(activates);
                    return true;
                }
                activates[i]->ShutdownObject();
            }
        }
        for (UINT32 j = 0; j < count; ++j) activates[j]->Release();
        CoTaskMemFree(activates);
        return false;
    }

    bool configure_candidate(IMFTransform* mft, uint32_t initialW, uint32_t initialH, bool hardware) {
        m_isAsync = false;
        m_useD3dMgr = false;
        m_isHardware = false;
        m_eventGen = nullptr;
        m_pendingNeedInput = 0;

        winrt::com_ptr<IMFAttributes> mftAttrs;
        if (SUCCEEDED(mft->GetAttributes(mftAttrs.put())) && mftAttrs) {
            UINT32 asyncVal = 0;
            if (SUCCEEDED(mftAttrs->GetUINT32(MF_TRANSFORM_ASYNC, &asyncVal)) && asyncVal == 1u) {
                if (!hardware) return false;
                if (FAILED(mftAttrs->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, 1u))) return false;
                if (FAILED(mft->QueryInterface(IID_PPV_ARGS(m_eventGen.put()))) || !m_eventGen) return false;
                m_isAsync = true;
            }
            mftAttrs->SetUINT32(CODECAPI_AVLowLatencyMode, 1u);
        }

        if (hardware) {
            static constexpr D3D_FEATURE_LEVEL kLevels[] = {
                D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0
            };
            UINT d3dFlags = D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT;
            if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, d3dFlags,
                                         kLevels, ARRAYSIZE(kLevels), D3D11_SDK_VERSION,
                                         m_d3dDev.put(), nullptr, m_d3dCtx.put())) || !m_d3dDev || !m_d3dCtx) {
                return false;
            }
            winrt::com_ptr<ID3D10Multithread> mt;
            if (SUCCEEDED(m_d3dDev->QueryInterface(IID_PPV_ARGS(mt.put()))) && mt) {
                mt->SetMultithreadProtected(TRUE);
            }
            UINT resetToken = 0;
            if (FAILED(MFCreateDXGIDeviceManager(&resetToken, m_dxgiMgr.put())) ||
                FAILED(m_dxgiMgr->ResetDevice(m_d3dDev.get(), resetToken)) ||
                FAILED(mft->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, reinterpret_cast<ULONG_PTR>(m_dxgiMgr.get())))) {
                return false;
            }
            m_useD3dMgr = true;
            m_isHardware = true;
        }

        winrt::com_ptr<ICodecAPI> codecApi;
        if (SUCCEEDED(mft->QueryInterface(IID_PPV_ARGS(codecApi.put()))) && codecApi) {
            VARIANT v{};
            VariantInit(&v);
            v.vt = VT_BOOL;
            v.boolVal = VARIANT_TRUE;
            codecApi->SetValue(&CODECAPI_AVLowLatencyMode, &v);
            VariantClear(&v);
        }

        winrt::com_ptr<IMFMediaType> inMt;
        if (FAILED(MFCreateMediaType(inMt.put()))) return false;
        inMt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        inMt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        inMt->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize(inMt.get(), MF_MT_FRAME_SIZE, std::max(64u, initialW), std::max(64u, initialH));
        if (FAILED(mft->SetInputType(0, inMt.get(), 0))) return false;

        m_mft.copy_from(mft);
        if (!select_nv12_output_type()) {
            m_mft = nullptr;
            return false;
        }
        m_mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        m_mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        return true;
    }

    template <typename OnFrameFn>
    bool wait_async_need_input(OnFrameFn&& onFrame) {
        if (m_pendingNeedInput > 0) {
            --m_pendingNeedInput;
            return true;
        }
        if (!m_eventGen) return false;
        for (int tries = 0; tries < 32; ++tries) {
            winrt::com_ptr<IMFMediaEvent> ev;
            if (FAILED(m_eventGen->GetEvent(0, ev.put())) || !ev) return false;
            MediaEventType met = MEUnknown;
            ev->GetType(&met);
            if (met == METransformNeedInput) {
                return true;
            }
            if (met == METransformHaveOutput) {
                process_one_output(std::forward<OnFrameFn>(onFrame));
            }
        }
        return false;
    }

    template <typename OnFrameFn>
    void drain_async_available(OnFrameFn&& onFrame, int maxPolls = 16) {
        if (!m_eventGen) return;
        for (int i = 0; i < maxPolls; ++i) {
            winrt::com_ptr<IMFMediaEvent> ev;
            HRESULT hr = m_eventGen->GetEvent(MF_EVENT_FLAG_NO_WAIT, ev.put());
            if (hr == MF_E_NO_EVENTS_AVAILABLE || FAILED(hr) || !ev) break;
            MediaEventType met = MEUnknown;
            ev->GetType(&met);
            if (met == METransformNeedInput) {
                ++m_pendingNeedInput;
            } else if (met == METransformHaveOutput) {
                process_one_output(std::forward<OnFrameFn>(onFrame));
            }
        }
    }

    template <typename OnFrameFn>
    void process_one_output(OnFrameFn&& onFrame) {
        MFT_OUTPUT_STREAM_INFO osi{};
        if (FAILED(m_mft->GetOutputStreamInfo(0, &osi))) return;
        const bool mftProvides = ((osi.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) != 0) ||
                                 ((osi.dwFlags & MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES) != 0);
        MFT_OUTPUT_DATA_BUFFER odb{};
        odb.dwStreamID = 0;
        if (!mftProvides) {
            if (!ensure_output_sample(osi.cbSize)) return;
            odb.pSample = m_outSample.get();
        }
        DWORD status = 0;
        HRESULT hr = m_mft->ProcessOutput(0, 1, &odb, &status);
        if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
            if (odb.pEvents) odb.pEvents->Release();
            if (mftProvides && odb.pSample) odb.pSample->Release();
            select_nv12_output_type();
            return;
        }
        if (SUCCEEDED(hr)) {
            IMFSample* outSamp = odb.pSample ? odb.pSample : m_outSample.get();
            if (outSamp) emit_nv12_sample(outSamp, std::forward<OnFrameFn>(onFrame));
        }
        if (odb.pEvents) odb.pEvents->Release();
        if (mftProvides && odb.pSample) odb.pSample->Release();
    }

private:
    bool ensure_output_sample(DWORD minBytes) {
        DWORD maxLen = 0;
        if (m_outSample && m_outBuf && SUCCEEDED(m_outBuf->GetMaxLength(&maxLen)) && maxLen >= minBytes) {
            m_outBuf->SetCurrentLength(0);
            return true;
        }
        m_outSample = nullptr;
        m_outBuf = nullptr;
        if (FAILED(MFCreateMemoryBuffer(std::max<DWORD>(minBytes, 1024u), m_outBuf.put()))) return false;
        if (FAILED(MFCreateSample(m_outSample.put()))) {
            m_outBuf = nullptr;
            return false;
        }
        m_outSample->AddBuffer(m_outBuf.get());
        return true;
    }

    bool select_nv12_output_type() {
        if (!m_mft) return false;
        for (DWORD idx = 0; idx < 32; ++idx) {
            winrt::com_ptr<IMFMediaType> avail;
            HRESULT hr = m_mft->GetOutputAvailableType(0, idx, avail.put());
            if (FAILED(hr)) break;
            GUID sub{};
            if (SUCCEEDED(avail->GetGUID(MF_MT_SUBTYPE, &sub)) && sub == MFVideoFormat_NV12) {
                if (SUCCEEDED(m_mft->SetOutputType(0, avail.get(), 0))) {
                    UINT32 w = 0, h = 0;
                    if (SUCCEEDED(MFGetAttributeSize(avail.get(), MF_MT_FRAME_SIZE, &w, &h)) && w > 0 && h > 0) {
                        m_frameW = w;
                        m_frameH = h;
                    }
                    UINT32 rawStride = 0;
                    if (SUCCEEDED(avail->GetUINT32(MF_MT_DEFAULT_STRIDE, &rawStride))) {
                        const INT32 sStride = static_cast<INT32>(rawStride);
                        m_stride = (sStride > 0) ? sStride : static_cast<INT32>(m_frameW);
                    } else {
                        m_stride = static_cast<INT32>(m_frameW);
                    }
                    m_cropX = 0;
                    m_cropY = 0;
                    m_cropW = m_frameW;
                    m_cropH = m_frameH;
                    MFVideoArea area{};
                    UINT32 areaSize = sizeof(area);
                    if (SUCCEEDED(avail->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&area), sizeof(area), &areaSize)) ||
                        SUCCEEDED(avail->GetBlob(MF_MT_GEOMETRIC_APERTURE, reinterpret_cast<UINT8*>(&area), sizeof(area), &areaSize))) {
                        if (area.Area.cx > 0 && area.Area.cy > 0) {
                            const uint32_t ox = (area.OffsetX.value > 0) ? static_cast<uint32_t>(area.OffsetX.value) : 0u;
                            const uint32_t oy = (area.OffsetY.value > 0) ? static_cast<uint32_t>(area.OffsetY.value) : 0u;
                            if (ox + static_cast<uint32_t>(area.Area.cx) <= m_frameW &&
                                oy + static_cast<uint32_t>(area.Area.cy) <= m_frameH) {
                                m_cropX = ox & ~1u;
                                m_cropY = oy & ~1u;
                                m_cropW = static_cast<uint32_t>(area.Area.cx) & ~1u;
                                m_cropH = static_cast<uint32_t>(area.Area.cy) & ~1u;
                            }
                        }
                    }
                    m_cropW = std::max<uint32_t>(2u, m_cropW & ~1u);
                    m_cropH = std::max<uint32_t>(2u, m_cropH & ~1u);
                    return true;
                }
            }
        }
        return false;
    }

    template <typename OnFrameFn>
    void drain_output(OnFrameFn&& onFrame) {
        if (!m_mft) return;
        for (;;) {
            MFT_OUTPUT_STREAM_INFO osi{};
            if (FAILED(m_mft->GetOutputStreamInfo(0, &osi))) break;
            const bool mftProvides = ((osi.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) != 0) ||
                                     ((osi.dwFlags & MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES) != 0);

            MFT_OUTPUT_DATA_BUFFER odb{};
            odb.dwStreamID = 0;
            if (!mftProvides) {
                if (!ensure_output_sample(osi.cbSize)) break;
                odb.pSample = m_outSample.get();
            }

            DWORD status = 0;
            HRESULT hr = m_mft->ProcessOutput(0, 1, &odb, &status);
            if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
                if (odb.pEvents) odb.pEvents->Release();
                if (mftProvides && odb.pSample) odb.pSample->Release();
                if (!select_nv12_output_type()) break;
                continue;
            }
            if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT || FAILED(hr)) {
                if (odb.pEvents) odb.pEvents->Release();
                if (mftProvides && odb.pSample) odb.pSample->Release();
                break;
            }

            IMFSample* outSamp = odb.pSample ? odb.pSample : m_outSample.get();
            if (outSamp) {
                emit_nv12_sample(outSamp, std::forward<OnFrameFn>(onFrame));
            }
            if (odb.pEvents) odb.pEvents->Release();
            if (mftProvides && odb.pSample) odb.pSample->Release();
        }
    }

    template <typename OnFrameFn>
    void emit_nv12_sample(IMFSample* sample, OnFrameFn&& onFrame) {
        if (!sample || m_cropW == 0 || m_cropH == 0 || m_frameW == 0 || m_frameH == 0) return;

        winrt::com_ptr<IMFMediaBuffer> buf;
        if (FAILED(sample->GetBufferByIndex(0, buf.put())) || !buf) {
            if (FAILED(sample->ConvertToContiguousBuffer(buf.put())) || !buf) return;
        }

        // Hardware D3D11 DXGI surface readback path
        winrt::com_ptr<IMFDXGIBuffer> dxgiBuf;
        if (m_d3dDev && m_d3dCtx && SUCCEEDED(buf->QueryInterface(IID_PPV_ARGS(dxgiBuf.put()))) && dxgiBuf) {
            winrt::com_ptr<ID3D11Texture2D> gpuTex;
            UINT subRes = 0;
            if (SUCCEEDED(dxgiBuf->GetResource(IID_PPV_ARGS(gpuTex.put()))) && gpuTex &&
                SUCCEEDED(dxgiBuf->GetSubresourceIndex(&subRes))) {
                D3D11_TEXTURE2D_DESC td{};
                gpuTex->GetDesc(&td);
                if (td.Format == DXGI_FORMAT_NV12) {
                    D3D11_TEXTURE2D_DESC sd{};
                    if (m_stagingNv12) m_stagingNv12->GetDesc(&sd);
                    if (!m_stagingNv12 || sd.Width != td.Width || sd.Height != td.Height) {
                        m_stagingNv12 = nullptr;
                        sd = td;
                        sd.Usage = D3D11_USAGE_STAGING;
                        sd.BindFlags = 0;
                        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                        sd.MiscFlags = 0;
                        sd.ArraySize = 1;
                        sd.MipLevels = 1;
                        m_d3dDev->CreateTexture2D(&sd, nullptr, m_stagingNv12.put());
                    }
                    if (m_stagingNv12) {
                        m_d3dCtx->CopySubresourceRegion(m_stagingNv12.get(), 0, 0, 0, 0, gpuTex.get(), subRes, nullptr);
                        D3D11_MAPPED_SUBRESOURCE map{};
                        if (SUCCEEDED(m_d3dCtx->Map(m_stagingNv12.get(), 0, D3D11_MAP_READ, 0, &map)) && map.pData) {
                            const uint32_t outW = m_cropW;
                            const uint32_t outH = m_cropH;
                            const size_t yBytes = static_cast<size_t>(outW) * outH;
                            const size_t uvBytes = static_cast<size_t>(outW) * (outH >> 1u);
                            m_nv12Scratch.width = outW;
                            m_nv12Scratch.height = outH;
                            m_nv12Scratch.data.resize(yBytes + uvBytes);
                            const uint8_t* yBaseG = static_cast<const uint8_t*>(map.pData);
                            const uint8_t* uvBaseG = yBaseG + static_cast<size_t>(map.RowPitch) * td.Height;
                            uint8_t* dstY = m_nv12Scratch.data.data();
                            for (uint32_t row = 0; row < outH; ++row) {
                                std::memcpy(dstY + static_cast<size_t>(row) * outW,
                                            yBaseG + static_cast<size_t>(m_cropY + row) * map.RowPitch + m_cropX, outW);
                            }
                            uint8_t* dstUv = m_nv12Scratch.data.data() + yBytes;
                            for (uint32_t row = 0; row < (outH >> 1u); ++row) {
                                std::memcpy(dstUv + static_cast<size_t>(row) * outW,
                                            uvBaseG + static_cast<size_t>((m_cropY >> 1u) + row) * map.RowPitch + m_cropX, outW);
                            }
                            m_d3dCtx->Unmap(m_stagingNv12.get(), 0);
                            onFrame(m_nv12Scratch);
                            return;
                        }
                    }
                }
            }
        }

        winrt::com_ptr<IMFMediaBuffer> contig;
        if (FAILED(sample->ConvertToContiguousBuffer(contig.put())) || !contig) return;
        buf = contig;

        const uint8_t* yBase = nullptr;
        const uint8_t* uvBase = nullptr;
        LONG pitch = (m_stride > 0) ? m_stride : static_cast<LONG>(m_frameW);
        bool locked2d = false;
        winrt::com_ptr<IMF2DBuffer> buf2d;
        BYTE* rawPtr = nullptr;
        DWORD curLen = 0;

        if (SUCCEEDED(buf->QueryInterface(IID_PPV_ARGS(buf2d.put()))) && buf2d) {
            BYTE* scan0 = nullptr;
            if (SUCCEEDED(buf2d->Lock2D(&scan0, &pitch))) {
                if (scan0 && pitch > 0) {
                    locked2d = true;
                    yBase = scan0;
                    uvBase = scan0 + static_cast<size_t>(pitch) * m_frameH;
                } else {
                    buf2d->Unlock2D();
                    buf2d = nullptr;
                    pitch = (m_stride > 0) ? m_stride : static_cast<LONG>(m_frameW);
                }
            } else {
                buf2d = nullptr;
            }
        }
        if (!locked2d) {
            if (FAILED(buf->Lock(&rawPtr, nullptr, &curLen)) || !rawPtr) return;
            const size_t minNeeded = static_cast<size_t>(pitch) * (m_frameH + (m_frameH + 1u) / 2u);
            if (curLen < minNeeded) {
                buf->Unlock();
                return;
            }
            yBase = rawPtr;
            uvBase = rawPtr + static_cast<size_t>(pitch) * m_frameH;
        }

        const uint32_t outW = m_cropW;
        const uint32_t outH = m_cropH;
        const size_t yBytes = static_cast<size_t>(outW) * outH;
        const size_t uvBytes = static_cast<size_t>(outW) * (outH >> 1u);
        m_nv12Scratch.width = outW;
        m_nv12Scratch.height = outH;
        m_nv12Scratch.data.resize(yBytes + uvBytes);

        if (m_cropX == 0u && m_cropY == 0u &&
            outW == m_frameW && outH == m_frameH &&
            static_cast<uint32_t>(pitch) == outW) {
            std::memcpy(m_nv12Scratch.data.data(), yBase, yBytes + uvBytes);
        } else {
            uint8_t* dstY = m_nv12Scratch.data.data();
            for (uint32_t row = 0; row < outH; ++row) {
                const uint8_t* src = yBase + static_cast<size_t>(m_cropY + row) * static_cast<size_t>(pitch) + m_cropX;
                std::memcpy(dstY + static_cast<size_t>(row) * outW, src, outW);
            }
            uint8_t* dstUv = m_nv12Scratch.data.data() + yBytes;
            const uint32_t uvRows = outH >> 1u;
            const uint32_t uvSrcRowStart = m_cropY >> 1u;
            for (uint32_t row = 0; row < uvRows; ++row) {
                const uint8_t* src = uvBase + static_cast<size_t>(uvSrcRowStart + row) * static_cast<size_t>(pitch) + m_cropX;
                std::memcpy(dstUv + static_cast<size_t>(row) * outW, src, outW);
            }
        }

        if (locked2d) {
            buf2d->Unlock2D();
        } else {
            buf->Unlock();
        }

        onFrame(m_nv12Scratch);
    }

    bool m_comOwned = false;
    bool m_mfStarted = false;
    bool m_initialized = false;
    bool m_isHardware = false;
    bool m_isAsync = false;
    bool m_useD3dMgr = false;
    int m_pendingNeedInput = 0;
    winrt::com_ptr<ID3D11Device> m_d3dDev;
    winrt::com_ptr<ID3D11DeviceContext> m_d3dCtx;
    winrt::com_ptr<ID3D11Texture2D> m_stagingNv12;
    winrt::com_ptr<IMFDXGIDeviceManager> m_dxgiMgr;
    winrt::com_ptr<IMFMediaEventGenerator> m_eventGen;
    winrt::com_ptr<IMFTransform> m_mft;
    winrt::com_ptr<IMFSample> m_outSample;
    winrt::com_ptr<IMFMediaBuffer> m_outBuf;
    uint32_t m_frameW = 1920u;
    uint32_t m_frameH = 1200u;
    INT32 m_stride = 1920;
    uint32_t m_cropX = 0u;
    uint32_t m_cropY = 0u;
    uint32_t m_cropW = 1920u;
    uint32_t m_cropH = 1200u;
    Nv12Frame m_nv12Scratch;
};

// Zero-transcode H.264 -> MP4 recorder backed by Windows Media Foundation IMFSinkWriter.
// Starts cleanly on the first IDR frame with valid SPS/PPS sequence headers.
class XrViewMp4Recorder {
public:
    ~XrViewMp4Recorder() { stop_recording(); }

    static std::wstring default_recordings_dir_w() {
        std::wstring baseW;
        wchar_t* p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &p)) && p) {
            baseW = p;
            CoTaskMemFree(p);
        } else {
            wchar_t tmp[MAX_PATH]{};
            DWORD n = GetTempPathW(MAX_PATH, tmp);
            baseW.assign(tmp, n);
        }
        while (!baseW.empty() && (baseW.back() == L'\\' || baseW.back() == L'/')) {
            baseW.pop_back();
        }
        std::wstring dirW = baseW + L"\\Desk2XR";
        CreateDirectoryW(dirW.c_str(), nullptr);
        return dirW;
    }

    static std::wstring make_default_output_path_w() {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t name[96]{};
        std::swprintf(name, 96, L"\\Desk2XR_AURA_%04u%02u%02u_%02u%02u%02u.mp4",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        return default_recordings_dir_w() + name;
    }

    void configure(uint32_t w, uint32_t h, uint32_t fps, uint32_t bitrateBps) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_width = std::max<uint32_t>(64u, w & ~1u);
        m_height = std::max<uint32_t>(64u, h & ~1u);
        m_fps = std::clamp<uint32_t>(fps, 15u, 120u);
        m_bitrate = std::clamp<uint32_t>(bitrateBps, 2000000u, 40000000u);
    }

    void set_aac_user_data(const std::vector<uint8_t>& blob, uint32_t sampleRate = 48000u,
                           uint16_t channels = 2u, uint32_t bitrateBps = 160000u) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_aacUserData = blob;
        m_aacSampleRate = sampleRate;
        m_aacChannels = channels;
        m_aacBitrate = bitrateBps;
    }

    void on_stream_reset(uint32_t w, uint32_t h, uint32_t fps, uint32_t bitrateBps,
                         const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) {
        std::lock_guard<std::mutex> lk(m_mtx);
        const bool dimChanged = (m_writing && (w != m_width || h != m_height));
        m_width = std::max<uint32_t>(64u, w & ~1u);
        m_height = std::max<uint32_t>(64u, h & ~1u);
        m_fps = std::clamp<uint32_t>(fps, 15u, 120u);
        m_bitrate = std::clamp<uint32_t>(bitrateBps, 2000000u, 40000000u);
        if (!sps.empty()) m_sps = sps;
        if (!pps.empty()) m_pps = pps;
        if (dimChanged) {
            stop_locked(true);
            m_targetPathW = make_default_output_path_w();
            m_armed = true;
            m_writing = false;
            m_hasFirstPts = false;
            m_firstPtsUs = 0;
            m_lastSampleTime100ns = -1;
            m_lastAudioTime100ns = -1;
            m_frameCount = 0;
            DESK2XR_LOG_INFO("[xr_view_rec] Stream reset (%ux%u) -> rotating segment %s",
                             m_width, m_height, wide_to_utf8(m_targetPathW).c_str());
        }
    }

    void on_aac_frame(const AacFrame& af) {
        if (!af.raw_block || af.raw_block->empty()) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_writing || !m_hasAudioStream || !m_writer) return;
        const LONGLONG dur100ns = static_cast<LONGLONG>((1024ULL * 10000000ULL) / std::max<uint32_t>(1u, af.sample_rate));
        LONGLONG sampleTime = 0;
        if (m_hasFirstPts && static_cast<uint64_t>(af.host_us) >= m_firstPtsUs) {
            sampleTime = static_cast<LONGLONG>((static_cast<uint64_t>(af.host_us) - m_firstPtsUs) * 10ULL);
        } else {
            sampleTime = (m_lastAudioTime100ns >= 0) ? (m_lastAudioTime100ns + dur100ns) : 0;
        }
        if (m_lastAudioTime100ns >= 0 && sampleTime <= m_lastAudioTime100ns) {
            sampleTime = m_lastAudioTime100ns + dur100ns;
        }
        winrt::com_ptr<IMFMediaBuffer> buf;
        const DWORD len = static_cast<DWORD>(af.raw_block->size());
        if (FAILED(MFCreateMemoryBuffer(len, buf.put())) || !buf) return;
        BYTE* dst = nullptr;
        if (FAILED(buf->Lock(&dst, nullptr, nullptr)) || !dst) return;
        std::memcpy(dst, af.raw_block->data(), len);
        buf->Unlock();
        buf->SetCurrentLength(len);
        winrt::com_ptr<IMFSample> samp;
        if (FAILED(MFCreateSample(samp.put())) || !samp) return;
        samp->AddBuffer(buf.get());
        samp->SetSampleTime(sampleTime);
        samp->SetSampleDuration(dur100ns);
        if (SUCCEEDED(m_writer->WriteSample(m_audioStreamIdx, samp.get()))) {
            m_lastAudioTime100ns = sampleTime;
            ++m_audioFrameCount;
        }
    }

    uint64_t audio_frame_count() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_audioFrameCount;
    }

    bool start_recording(const std::wstring& customPathW = L"") {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_armed || m_writing) return true;
        m_targetPathW = customPathW.empty() ? make_default_output_path_w() : customPathW;
        m_armed = true;
        m_writing = false;
        m_hasFirstPts = false;
        m_firstPtsUs = 0;
        m_lastSampleTime100ns = -1;
        m_frameCount = 0;
        m_recStart = std::chrono::steady_clock::now();
        DESK2XR_LOG_INFO("[xr_view_rec] Recording armed -> %s", wide_to_utf8(m_targetPathW).c_str());
        return true;
    }

    void stop_recording() {
        std::lock_guard<std::mutex> lk(m_mtx);
        stop_locked(true);
    }

    bool toggle_recording() {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_armed || m_writing) {
            stop_locked(true);
            return false;
        }
        m_targetPathW = make_default_output_path_w();
        m_armed = true;
        m_writing = false;
        m_hasFirstPts = false;
        m_firstPtsUs = 0;
        m_lastSampleTime100ns = -1;
        m_frameCount = 0;
        m_recStart = std::chrono::steady_clock::now();
        DESK2XR_LOG_INFO("[xr_view_rec] Recording armed -> %s", wide_to_utf8(m_targetPathW).c_str());
        return true;
    }

    void on_access_unit(const uint8_t* data, size_t len, uint64_t ptsUs, bool hintKeyframe) {
        if (!data || len == 0) return;
        std::lock_guard<std::mutex> lk(m_mtx);

        std::vector<uint8_t> sps, pps;
        bool hasIdr = false;
        extract_h264_nal_info(data, len, sps, pps, hasIdr);
        if (!sps.empty()) m_sps = std::move(sps);
        if (!pps.empty()) m_pps = std::move(pps);

        if (!m_armed) return;
        const bool isKey = hintKeyframe || hasIdr;

        if (!m_writing) {
            if (!isKey || m_sps.empty() || m_pps.empty()) {
                return;
            }
            if (!open_writer_locked()) {
                DESK2XR_LOG_WARN("[xr_view_rec] Failed to open IMFSinkWriter for %s",
                                 wide_to_utf8(m_targetPathW).c_str());
                stop_locked(false);
                return;
            }
            m_recStart = std::chrono::steady_clock::now();
            m_hasFirstPts = true;
            m_firstPtsUs = ptsUs;
            m_lastSampleTime100ns = -1;
        }

        const LONGLONG defaultStep = static_cast<LONGLONG>(10000000ULL / std::max<uint32_t>(1u, m_fps));
        LONGLONG sampleTime = 0;
        if (m_hasFirstPts && ptsUs >= m_firstPtsUs) {
            sampleTime = static_cast<LONGLONG>((ptsUs - m_firstPtsUs) * 10ULL);
        } else {
            sampleTime = (m_lastSampleTime100ns >= 0) ? (m_lastSampleTime100ns + defaultStep) : 0;
        }
        if (m_lastSampleTime100ns >= 0 && sampleTime <= m_lastSampleTime100ns) {
            sampleTime = m_lastSampleTime100ns + defaultStep;
        }
        const LONGLONG sampleDur = (m_lastSampleTime100ns >= 0)
            ? std::clamp<LONGLONG>(sampleTime - m_lastSampleTime100ns, 10000LL, 2000000LL)
            : defaultStep;

        winrt::com_ptr<IMFMediaBuffer> buf;
        if (FAILED(MFCreateMemoryBuffer(static_cast<DWORD>(len), buf.put())) || !buf) return;
        BYTE* dst = nullptr;
        if (FAILED(buf->Lock(&dst, nullptr, nullptr)) || !dst) return;
        std::memcpy(dst, data, len);
        buf->Unlock();
        buf->SetCurrentLength(static_cast<DWORD>(len));

        winrt::com_ptr<IMFSample> sample;
        if (FAILED(MFCreateSample(sample.put())) || !sample) return;
        sample->AddBuffer(buf.get());
        sample->SetSampleTime(sampleTime);
        sample->SetSampleDuration(sampleDur);
        if (isKey) {
            sample->SetUINT32(MFSampleExtension_CleanPoint, 1u);
        }

        HRESULT hr = m_writer->WriteSample(m_streamIdx, sample.get());
        if (FAILED(hr)) {
            DESK2XR_LOG_WARN("[xr_view_rec] WriteSample failed (hr=0x%08X), finalizing", static_cast<unsigned>(hr));
            stop_locked(true);
            return;
        }
        m_lastSampleTime100ns = sampleTime;
        ++m_frameCount;
    }

    bool is_active() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_armed || m_writing;
    }

    bool is_recording() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_writing;
    }

    uint32_t elapsed_seconds() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_writing) return 0u;
        auto sec = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - m_recStart).count();
        return (sec > 0) ? static_cast<uint32_t>(sec) : 0u;
    }

    uint64_t frame_count() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_frameCount;
    }

    std::wstring last_saved_path() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_lastSavedPathW;
    }

private:
    bool open_writer_locked() {
        const HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (coHr == S_OK) {
            m_comOwned = true;
        }
        if (FAILED(MFStartup(MF_VERSION))) {
            if (m_comOwned) {
                CoUninitialize();
                m_comOwned = false;
            }
            return false;
        }
        m_mfStarted = true;

        winrt::com_ptr<IMFAttributes> sinkAttrs;
        if (SUCCEEDED(MFCreateAttributes(sinkAttrs.put(), 2)) && sinkAttrs) {
            sinkAttrs->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
            sinkAttrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, FALSE);
        }

        HRESULT hr = MFCreateSinkWriterFromURL(m_targetPathW.c_str(), nullptr, sinkAttrs.get(), m_writer.put());
        if (FAILED(hr) || !m_writer) {
            release_mf_locked();
            return false;
        }

        std::vector<uint8_t> seqHdr;
        seqHdr.reserve(m_sps.size() + m_pps.size());
        seqHdr.insert(seqHdr.end(), m_sps.begin(), m_sps.end());
        seqHdr.insert(seqHdr.end(), m_pps.begin(), m_pps.end());

        winrt::com_ptr<IMFMediaType> outMt;
        if (FAILED(MFCreateMediaType(outMt.put())) || !outMt) {
            release_mf_locked();
            return false;
        }
        outMt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        outMt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        outMt->SetUINT32(MF_MT_AVG_BITRATE, m_bitrate);
        outMt->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize(outMt.get(), MF_MT_FRAME_SIZE, m_width, m_height);
        MFSetAttributeRatio(outMt.get(), MF_MT_FRAME_RATE, m_fps, 1u);
        MFSetAttributeRatio(outMt.get(), MF_MT_PIXEL_ASPECT_RATIO, 1u, 1u);
        outMt->SetBlob(MF_MT_MPEG_SEQUENCE_HEADER, seqHdr.data(), static_cast<UINT32>(seqHdr.size()));

        hr = m_writer->AddStream(outMt.get(), &m_streamIdx);
        if (FAILED(hr)) {
            DESK2XR_LOG_WARN("[xr_view_rec] AddStream failed (hr=0x%08X)", static_cast<unsigned>(hr));
            release_mf_locked();
            return false;
        }

        winrt::com_ptr<IMFMediaType> inMt;
        if (FAILED(MFCreateMediaType(inMt.put())) || !inMt || FAILED(outMt->CopyAllItems(inMt.get()))) {
            release_mf_locked();
            return false;
        }
        hr = m_writer->SetInputMediaType(m_streamIdx, inMt.get(), nullptr);
        if (FAILED(hr)) {
            DESK2XR_LOG_WARN("[xr_view_rec] SetInputMediaType H264 passthrough failed (hr=0x%08X)", static_cast<unsigned>(hr));
            release_mf_locked();
            return false;
        }

        // Optional Track 2: AAC-LC passthrough (Raw AAC payloadType=0)
        m_hasAudioStream = false;
        if (!m_aacUserData.empty()) {
            winrt::com_ptr<IMFMediaType> aOut;
            if (SUCCEEDED(MFCreateMediaType(aOut.put())) && aOut) {
                aOut->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
                aOut->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
                aOut->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16u);
                aOut->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, m_aacSampleRate);
                aOut->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, m_aacChannels);
                aOut->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, m_aacBitrate / 8u);
                aOut->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, 0u);
                aOut->SetUINT32(MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION, 0x29u);
                aOut->SetBlob(MF_MT_USER_DATA, m_aacUserData.data(), static_cast<UINT32>(m_aacUserData.size()));
                if (SUCCEEDED(m_writer->AddStream(aOut.get(), &m_audioStreamIdx))) {
                    winrt::com_ptr<IMFMediaType> aIn;
                    if (SUCCEEDED(MFCreateMediaType(aIn.put())) && aIn && SUCCEEDED(aOut->CopyAllItems(aIn.get())) &&
                        SUCCEEDED(m_writer->SetInputMediaType(m_audioStreamIdx, aIn.get(), nullptr))) {
                        m_hasAudioStream = true;
                    }
                }
            }
        }

        hr = m_writer->BeginWriting();
        if (FAILED(hr)) {
            DESK2XR_LOG_WARN("[xr_view_rec] BeginWriting failed (hr=0x%08X)", static_cast<unsigned>(hr));
            release_mf_locked();
            return false;
        }

        m_writing = true;
        DESK2XR_LOG_INFO("[xr_view_rec] START %ux%u @ %ufps -> %s",
                         m_width, m_height, m_fps, wide_to_utf8(m_targetPathW).c_str());
        return true;
    }

    void stop_locked(bool finalize) {
        if (!m_armed && !m_writing) return;
        const bool wasWriting = m_writing;
        const uint64_t frames = m_frameCount;
        const std::wstring savedPath = m_targetPathW;

        if (m_writer && wasWriting && finalize) {
            HRESULT hr = m_writer->Finalize();
            if (FAILED(hr)) {
                DESK2XR_LOG_WARN("[xr_view_rec] Finalize failed (hr=0x%08X)", static_cast<unsigned>(hr));
            } else if (frames > 0) {
                m_lastSavedPathW = savedPath;
                DESK2XR_LOG_INFO("[xr_view_rec] SAVED %llu frames -> %s",
                                 static_cast<unsigned long long>(frames), wide_to_utf8(savedPath).c_str());
            }
        }
        release_mf_locked();
        m_armed = false;
        m_writing = false;
        m_hasFirstPts = false;
        m_lastSampleTime100ns = -1;
        m_lastAudioTime100ns = -1;
        m_hasAudioStream = false;
    }

    void release_mf_locked() {
        m_writer = nullptr;
        if (m_mfStarted) {
            MFShutdown();
            m_mfStarted = false;
        }
        if (m_comOwned) {
            CoUninitialize();
            m_comOwned = false;
        }
    }

    mutable std::mutex m_mtx;
    uint32_t m_width = 1920u;
    uint32_t m_height = 1200u;
    uint32_t m_fps = 60u;
    uint32_t m_bitrate = 12000000u;
    std::vector<uint8_t> m_sps;
    std::vector<uint8_t> m_pps;
    std::wstring m_targetPathW;
    std::wstring m_lastSavedPathW;
    bool m_armed = false;
    bool m_writing = false;
    bool m_hasFirstPts = false;
    uint64_t m_firstPtsUs = 0;
    LONGLONG m_lastSampleTime100ns = -1;
    LONGLONG m_lastAudioTime100ns = -1;
    uint64_t m_frameCount = 0;
    uint64_t m_audioFrameCount = 0;
    std::vector<uint8_t> m_aacUserData;
    uint32_t m_aacSampleRate = 48000u;
    uint16_t m_aacChannels = 2u;
    uint32_t m_aacBitrate = 160000u;
    bool m_hasAudioStream = false;
    DWORD m_audioStreamIdx = 0;
    std::chrono::steady_clock::time_point m_recStart{};
    bool m_comOwned = false;
    bool m_mfStarted = false;
    DWORD m_streamIdx = 0;
    winrt::com_ptr<IMFSinkWriter> m_writer;
};

inline std::string normalize_xr_view_lang(const std::string& rawTag, const std::string& fallbackHostPref = "auto") {
    std::string trimmed;
    for (char ch : rawTag) {
        if (!std::isspace(static_cast<unsigned char>(ch))) {
            trimmed.push_back(ch == '_' ? '-' : static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        }
    }
    if (trimmed.empty() || trimmed == "auto") {
        return resolve_host_lang(fallbackHostPref);
    }
    if (trimmed.rfind("zh", 0) == 0) {
        if (trimmed.find("hant") != std::string::npos ||
            trimmed.find("-tw") != std::string::npos ||
            trimmed.find("-hk") != std::string::npos ||
            trimmed.find("-mo") != std::string::npos) {
            return "zh-TW";
        }
        return "zh-CN";
    }
    std::string primary = trimmed;
    const size_t dash = primary.find('-');
    if (dash != std::string::npos) primary.resize(dash);
    if (primary == "in" || primary == "id") return "id";
    if (primary == "nb" || primary == "nn" || primary == "no") return "nb";
    if (is_supported_host_lang(primary)) {
        return primary;
    }
    return "en";
}

inline const wchar_t* pick_xr_view_gdi_font(const std::string& lang) {
    if (lang == "ja") return L"Yu Gothic UI";
    if (lang == "zh-CN") return L"Microsoft YaHei UI";
    if (lang == "zh-TW") return L"Microsoft JhengHei UI";
    if (lang == "ko") return L"Malgun Gothic";
    if (lang == "th") return L"Leelawadee UI";
    if (lang == "hi") return L"Nirmala UI";
    return L"Segoe UI";
}

struct XrViewUiStrings {
    const wchar_t* recStart;
    const wchar_t* recStopFmt;
    const wchar_t* openFolder;
    const wchar_t* mixerOpen;
    const wchar_t* mixerClosed;
    const wchar_t* alwaysOnTop;
    const wchar_t* hideCapture;
    const wchar_t* fullscreen;
    const wchar_t* savedPrefix;
    const wchar_t* chAuraApp;
    const wchar_t* chAuraMic;
    const wchar_t* chPcSound;
    const wchar_t* mutedBadge;
    const wchar_t* vcamOn;
    const wchar_t* vcamOff;
    const wchar_t* bmicOn;
    const wchar_t* bmicOff;
    const wchar_t* pcMonitor;
    const wchar_t* syncFmt;
    const wchar_t* hidePreview;
    const wchar_t* spoutActive;
    const wchar_t* spoutStopped;
    const wchar_t* spoutFailed;
    const wchar_t* pcMonOn;
    const wchar_t* pcMonOff;
    const wchar_t* ctxStopRec;
    const wchar_t* ctxStartRec;
    const wchar_t* ctxOpenDir;
    const wchar_t* ctxFullscreen;
    const wchar_t* ctxTopmost;
    const wchar_t* ctxExclCapture;
    const wchar_t* ctxStopClose;
    const wchar_t* waitingStream;
};

inline const XrViewUiStrings& get_xr_view_ui_strings(const std::string& lang) {
    static const XrViewUiStrings kEn = {
        L"Record (F9)", L"Stop %02u:%02u", L"Open Folder",
        L"Audio Mixer \u25B4", L"Audio Mixer \u25BE",
        L"Always on Top", L"Hide from Capture", L"Fullscreen (F11)",
        L"Saved: ",
        L"AURA App", L"AURA Mic", L"PC Sound", L"MUTE",
        L"AURA Cam", L"Cam OFF", L"Broadcast Mic", L"Mic OFF",
        L"PC Monitor", L"Sync %+dms", L"Hide Preview",
        L"Spout2 active", L"Spout2 stopped", L"Spout2 failed",
        L"PC Monitor ON", L"PC Monitor OFF",
        L"Stop MP4 Recording (F9)", L"Start MP4 Recording (F9)",
        L"Open Recordings Folder", L"Full Screen (Double-Click / F11)",
        L"Always on Top", L"Hide from PC Screen Capture",
        L"Stop AURA View && Close",
        L"Waiting for AURA Home Space stream..."
    };
    static const XrViewUiStrings kJa = {
        L"\u9332\u753B\u958B\u59CB (F9)", L"\u9332\u753B\u505C\u6B62 %02u:%02u", L"\u4FDD\u5B58\u5148\u3092\u958B\u304F",
        L"\u97F3\u91CF\u30DF\u30AD\u30B5\u30FC \u25B4", L"\u97F3\u91CF\u30DF\u30AD\u30B5\u30FC \u25BE",
        L"\u6700\u524D\u9762", L"\u30AD\u30E3\u30D7\u30C1\u30E3\u9664\u5916", L"\u5168\u753B\u9762 (F11)",
        L"\u4FDD\u5B58\u5B8C\u4E86: ",
        L"AURA \u30A2\u30D7\u30EA\u97F3", L"AURA \u30DE\u30A4\u30AF", L"PC \u30B5\u30A6\u30F3\u30C9", L"\u30DF\u30E5\u30FC\u30C8",
        L"\u4EEE\u60F3\u30AB\u30E1\u30E9", L"\u30AB\u30E1\u30E9OFF", L"\u914D\u4FE1\u30DE\u30A4\u30AF", L"\u30DE\u30A4\u30AFOFF",
        L"PC\u8A66\u8074", L"\u540C\u671F %+dms", L"\u30D7\u30EC\u30D3\u30E5\u30FC\u3092\u96A0\u3059",
        L"Spout2 \u5171\u6709\u4E2D", L"Spout2 \u505C\u6B62", L"Spout2 \u958B\u59CB\u5931\u6557",
        L"PC\u30B9\u30D4\u30FC\u30AB\u30FC\u518D\u751F ON", L"PC\u30B9\u30D4\u30FC\u30AB\u30FC\u518D\u751F OFF",
        L"\u9332\u753B\u505C\u6B62 (F9)", L"\u9332\u753B\u958B\u59CB (F9)",
        L"\u4FDD\u5B58\u5148\u3092\u958B\u304F", L"\u5168\u753B\u9762 (F11 / \u30C0\u30D6\u30EB\u30AF\u30EA\u30C3\u30AF)",
        L"\u5E38\u306B\u6700\u524D\u9762", L"PC\u753B\u9762\u30AD\u30E3\u30D7\u30C1\u30E3\u304B\u3089\u9664\u5916",
        L"AURA\u914D\u4FE1\u3092\u505C\u6B62\u3057\u3066\u9589\u3058\u308B",
        L"AURA Home Space \u306E\u6620\u50CF\u3092\u5F85\u6A5F\u4E2D..."
    };
    static const XrViewUiStrings kZhCn = {
        L"\u5F00\u59CB\u5F55\u5236 (F9)", L"\u505C\u6B62 %02u:%02u", L"\u6253\u5F00\u6587\u4EF6\u5939",
        L"\u97F3\u91CF\u6DF7\u97F3\u5668 \u25B4", L"\u97F3\u91CF\u6DF7\u97F3\u5668 \u25BE",
        L"\u7F6E\u9876", L"\u9690\u85CF\u4E8E\u6355\u83B7", L"\u5168\u5C4F (F11)",
        L"\u5DF2\u4FDD\u5B58: ",
        L"AURA \u5E94\u7528", L"AURA \u9EA6\u514B\u98CE", L"PC \u58F0\u97F3", L"\u9759\u97F3",
        L"\u865A\u62DF\u6444\u50CF\u5934", L"\u6444\u50CF\u5934\u5173", L"\u4E3B\u64AD\u9EA6\u514B\u98CE", L"\u9EA6\u514B\u98CE\u5173",
        L"PC \u76D1\u542C", L"\u540C\u6B65 %+dms", L"\u9690\u85CF\u9884\u89C8",
        L"Spout2 \u5DF2\u542F\u7528", L"Spout2 \u5DF2\u505C\u6B62", L"Spout2 \u5931\u8D25",
        L"PC \u76D1\u542C\u5DF2\u5F00\u542F", L"PC \u76D1\u542C\u5DF2\u5173\u95ED",
        L"\u505C\u6B62 MP4 \u5F55\u5236 (F9)", L"\u5F00\u59CB MP4 \u5F55\u5236 (F9)",
        L"\u6253\u5F00\u5F55\u5236\u6587\u4EF6\u5939", L"\u5168\u5C4F (\u53CC\u51FB / F11)",
        L"\u59CB\u7EC8\u7F6E\u9876", L"\u4ECE PC \u5C4F\u5E55\u6355\u83B7\u4E2D\u9690\u85CF",
        L"\u505C\u6B62 AURA \u4E32\u6D41\u5E76\u5173\u95ED",
        L"\u6B63\u5728\u7B49\u5F85 AURA Home Space \u753B\u9762..."
    };
    static const XrViewUiStrings kZhTw = {
        L"\u958B\u59CB\u9304\u88FD (F9)", L"\u505C\u6B62 %02u:%02u", L"\u958B\u555F\u8CC7\u6599\u593E",
        L"\u97F3\u91CF\u6DF7\u97F3\u5668 \u25B4", L"\u97F3\u91CF\u6DF7\u97F3\u5668 \u25BE",
        L"\u7F6E\u9802", L"\u5F9E\u64F7\u53D6\u96B1\u85CF", L"\u5168\u87A2\u5E55 (F11)",
        L"\u5DF2\u5132\u5B58: ",
        L"AURA \u61C9\u7528", L"AURA \u9EA5\u514B\u98A8", L"PC \u8072\u97F3", L"\u975C\u97F3",
        L"\u865B\u64EC\u93E1\u982D", L"\u93E1\u982D\u95DC", L"\u76F4\u64AD\u9EA5\u514B\u98A8", L"\u9EA5\u514B\u98A8\u95DC",
        L"PC \u76E3\u807D", L"\u540C\u6B65 %+dms", L"\u96B1\u85CF\u9810\u89BD",
        L"Spout2 \u5DF2\u555F\u7528", L"Spout2 \u5DF2\u505C\u6B62", L"Spout2 \u5931\u6557",
        L"PC \u76E3\u807D\u5DF2\u958B\u555F", L"PC \u76E3\u807D\u5DF2\u95DC\u9589",
        L"\u505C\u6B62 MP4 \u9304\u88FD (F9)", L"\u958B\u59CB MP4 \u9304\u88FD (F9)",
        L"\u958B\u555F\u9304\u88FD\u8CC7\u6599\u593E", L"\u5168\u87A2\u5E55 (\u96D9\u64CA / F11)",
        L"\u59CB\u7D42\u7F6E\u9802", L"\u5F9E PC \u87A2\u5E55\u64F7\u53D6\u96B1\u85CF",
        L"\u505C\u6B62 AURA \u4E32\u6D41\u4E26\u95DC\u9589",
        L"\u6B63\u5728\u7B49\u5F85 AURA Home Space \u756B\u9762..."
    };
    static const XrViewUiStrings kKo = {
        L"\uB179\uD654 (F9)", L"\uC911\uC9C0 %02u:%02u", L"\uD3F4\uB354 \uC5F4\uAE30",
        L"\uC624\uB514\uC624 \uBBF9\uC11C \u25B4", L"\uC624\uB514\uC624 \uBBF9\uC11C \u25BE",
        L"\uD56D\uC0C1 \uC704", L"\uCEA1\uCC98 \uC81C\uC678", L"\uC804\uCCB4 \uD654\uBA74 (F11)",
        L"\uC800\uC7A5\uB428: ",
        L"AURA \uC571", L"AURA \uB9C8\uC774\uD06C", L"PC \uC0AC\uC6B4\uB4DC", L"\uC74C\uC18C\uAC70",
        L"\uAC00\uC0C1 \uCE74\uBA54\uB77C", L"\uCE74\uBA54\uB77C OFF", L"\uBC29\uC1A1 \uB9C8\uC774\uD06C", L"\uB9C8\uC774\uD06C OFF",
        L"PC \uBAA8\uB2C8\uD130", L"\uB3D9\uAE30 %+dms", L"\uBBF8\uB9AC\uBCF4\uAE30 \uC228\uAE30",
        L"Spout2 \uD65C\uC131", L"Spout2 \uC911\uC9C0", L"Spout2 \uC2E4\uD328",
        L"PC \uBAA8\uB2C8\uD130 ON", L"PC \uBAA8\uB2C8\uD130 OFF",
        L"MP4 \uB179\uD654 \uC911\uC9C0 (F9)", L"MP4 \uB179\uD654 \uC2DC\uC791 (F9)",
        L"\uB179\uD654 \uD3F4\uB354 \uC5F4\uAE30", L"\uC804\uCCB4 \uD654\uBA74 (\uB354\uBE14\uD074\uB9AD / F11)",
        L"\uD56D\uC0C1 \uC704\uC5D0 \uD45C\uC2DC", L"PC \uD654\uBA74 \uCEA1\uCC98\uC5D0\uC11C \uC81C\uC678",
        L"AURA \uC2A4\uD2B8\uB9BC \uC911\uC9C0 \uBC0F \uB2EB\uAE30",
        L"AURA Home Space \uC2A4\uD2B8\uB9BC \uB300\uAE30 \uC911..."
    };
    static const XrViewUiStrings kDe = {
        L"Aufnehmen (F9)", L"Stopp %02u:%02u", L"Ordner",
        L"Audiomixer \u25B4", L"Audiomixer \u25BE",
        L"Immer oben", L"Aus Aufnahme ausbl.", L"Vollbild (F11)",
        L"Gespeichert: ",
        L"AURA-App", L"AURA-Mikro", L"PC-Audio", L"STUMM",
        L"AURA Cam", L"Cam AUS", L"Broadcast-Mikro", L"Mikro AUS",
        L"PC-Monitor", L"Sync %+dms", L"Vorschau ausbl.",
        L"Spout2 aktiv", L"Spout2 gestoppt", L"Spout2 fehlgeschl.",
        L"PC-Monitor AN", L"PC-Monitor AUS",
        L"MP4-Aufnahme stoppen (F9)", L"MP4-Aufnahme starten (F9)",
        L"Aufnahmeordner \u00F6ffnen", L"Vollbild (Doppelklick / F11)",
        L"Immer im Vordergrund", L"Aus PC-Bildschirmaufnahme ausblenden",
        L"AURA-Stream stoppen && schlie\u00DFen",
        L"Warte auf AURA Home Space Stream..."
    };
    static const XrViewUiStrings kFr = {
        L"Enregistrer (F9)", L"Arr\u00EAter %02u:%02u", L"Dossier",
        L"Mixeur audio \u25B4", L"Mixeur audio \u25BE",
        L"Toujours dessus", L"Masquer capture", L"Plein \u00E9cran (F11)",
        L"Enregistr\u00E9: ",
        L"App AURA", L"Micro AURA", L"Son PC", L"MUET",
        L"Cam AURA", L"Cam OFF", L"Micro diffusion", L"Micro OFF",
        L"\u00C9coute PC", L"Sync %+dms", L"Masquer aper\u00E7u",
        L"Spout2 actif", L"Spout2 arr\u00EAt\u00E9", L"\u00C9chec Spout2",
        L"\u00C9coute PC ON", L"\u00C9coute PC OFF",
        L"Arr\u00EAter l'enregistrement MP4 (F9)", L"D\u00E9marrer l'enregistrement MP4 (F9)",
        L"Ouvrir le dossier", L"Plein \u00E9cran (Double-clic / F11)",
        L"Toujours au premier plan", L"Masquer de la capture PC",
        L"Arr\u00EAter AURA && fermer",
        L"En attente du flux AURA Home Space..."
    };
    static const XrViewUiStrings kEs = {
        L"Grabar (F9)", L"Detener %02u:%02u", L"Carpeta",
        L"Mezclador \u25B4", L"Mezclador \u25BE",
        L"Siempre arriba", L"Ocultar captura", L"Pantalla compl. (F11)",
        L"Guardado: ",
        L"App AURA", L"Mic AURA", L"Audio PC", L"SILENCIO",
        L"C\u00E1m. AURA", L"C\u00E1m. OFF", L"Mic emisi\u00F3n", L"Mic OFF",
        L"Monitor PC", L"Sync %+dms", L"Ocultar vista",
        L"Spout2 activo", L"Spout2 detenido", L"Error Spout2",
        L"Monitor PC ON", L"Monitor PC OFF",
        L"Detener grabaci\u00F3n MP4 (F9)", L"Iniciar grabaci\u00F3n MP4 (F9)",
        L"Abrir carpeta", L"Pantalla completa (Doble clic / F11)",
        L"Siempre visible", L"Ocultar de la captura de pantalla PC",
        L"Detener AURA && cerrar",
        L"Esperando flujo de AURA Home Space..."
    };
    static const XrViewUiStrings kIt = {
        L"Registra (F9)", L"Ferma %02u:%02u", L"Cartella",
        L"Mixer audio \u25B4", L"Mixer audio \u25BE",
        L"Sempre in alto", L"Escludi cattura", L"Schermo intero (F11)",
        L"Salvato: ",
        L"App AURA", L"Mic AURA", L"Audio PC", L"MUTO",
        L"Cam AURA", L"Cam OFF", L"Mic diretta", L"Mic OFF",
        L"Monitor PC", L"Sync %+dms", L"Nascondi antepr.",
        L"Spout2 attivo", L"Spout2 fermo", L"Errore Spout2",
        L"Monitor PC ON", L"Monitor PC OFF",
        L"Ferma registrazione MP4 (F9)", L"Avvia registrazione MP4 (F9)",
        L"Apri cartella", L"Schermo intero (Doppio clic / F11)",
        L"Sempre in primo piano", L"Nascondi dalla cattura schermo PC",
        L"Ferma AURA && chiudi",
        L"In attesa del flusso AURA Home Space..."
    };
    static const XrViewUiStrings kPt = {
        L"Gravar (F9)", L"Parar %02u:%02u", L"Pasta",
        L"Mixer \u00E1udio \u25B4", L"Mixer \u00E1udio \u25BE",
        L"Sempre acima", L"Ocultar captura", L"Tela cheia (F11)",
        L"Salvo: ",
        L"App AURA", L"Mic AURA", L"Som PC", L"MUDO",
        L"C\u00E2m. AURA", L"C\u00E2m. OFF", L"Mic live", L"Mic OFF",
        L"Monitor PC", L"Sync %+dms", L"Ocultar pr\u00E9via",
        L"Spout2 ativo", L"Spout2 parado", L"Falha Spout2",
        L"Monitor PC ON", L"Monitor PC OFF",
        L"Parar grava\u00E7\u00E3o MP4 (F9)", L"Iniciar grava\u00E7\u00E3o MP4 (F9)",
        L"Abrir pasta", L"Tela cheia (Duplo clique / F11)",
        L"Sempre no topo", L"Ocultar da captura de tela PC",
        L"Parar AURA && fechar",
        L"Aguardando transmiss\u00E3o AURA Home Space..."
    };
    static const XrViewUiStrings kRu = {
        L"\u0417\u0430\u043F\u0438\u0441\u044C (F9)", L"\u0421\u0442\u043E\u043F %02u:%02u", L"\u041F\u0430\u043F\u043A\u0430",
        L"\u041C\u0438\u043A\u0448\u0435\u0440 \u25B4", L"\u041C\u0438\u043A\u0448\u0435\u0440 \u25BE",
        L"\u041F\u043E\u0432\u0435\u0440\u0445 \u043E\u043A\u043E\u043D", L"\u0421\u043A\u0440\u044B\u0442\u044C \u043E\u0442 \u0437\u0430\u0445\u0432.", L"\u041F\u043E\u043B\u043D\u044B\u0439 (F11)",
        L"\u0421\u043E\u0445\u0440\u0430\u043D\u0435\u043D\u043E: ",
        L"AURA \u041F\u0440\u0438\u043B.", L"AURA \u041C\u0438\u043A.", L"\u0417\u0432\u0443\u043A \u041F\u041A", L"\u0411\u0415\u0417 \u0417\u0412.",
        L"\u041A\u0430\u043C. AURA", L"\u041A\u0430\u043C. OFF", L"\u041C\u0438\u043A. \u044D\u0444\u0438\u0440", L"\u041C\u0438\u043A. OFF",
        L"\u041C\u043E\u043D\u0438\u0442\u043E\u0440 \u041F\u041A", L"\u0421\u0438\u043D\u0445. %+dms", L"\u0421\u043A\u0440\u044B\u0442\u044C \u043E\u043A\u043D\u043E",
        L"Spout2 \u0430\u043A\u0442\u0438\u0432\u0435\u043D", L"Spout2 \u043E\u0441\u0442.", L"\u041E\u0448\u0438\u0431\u043A\u0430 Spout2",
        L"\u041C\u043E\u043D\u0438\u0442\u043E\u0440 \u041F\u041A ON", L"\u041C\u043E\u043D\u0438\u0442\u043E\u0440 \u041F\u041A OFF",
        L"\u041E\u0441\u0442\u0430\u043D\u043E\u0432\u0438\u0442\u044C MP4 (F9)", L"\u041D\u0430\u0447\u0430\u0442\u044C MP4 (F9)",
        L"\u041E\u0442\u043A\u0440\u044B\u0442\u044C \u043F\u0430\u043F\u043A\u0443", L"\u041F\u043E\u043B\u043D\u044B\u0439 \u044D\u043A\u0440\u0430\u043D (F11)",
        L"\u041F\u043E\u0432\u0435\u0440\u0445 \u0432\u0441\u0435\u0445 \u043E\u043A\u043E\u043D", L"\u0421\u043A\u0440\u044B\u0442\u044C \u043E\u0442 \u0437\u0430\u0445\u0432\u0430\u0442\u0430 \u044D\u043A\u0440\u0430\u043D\u0430",
        L"\u041E\u0441\u0442\u0430\u043D\u043E\u0432\u0438\u0442\u044C AURA && \u0437\u0430\u043A\u0440\u044B\u0442\u044C",
        L"\u041E\u0436\u0438\u0434\u0430\u043D\u0438\u0435 \u043F\u043E\u0442\u043E\u043A\u0430 AURA Home Space..."
    };
    if (lang == "ja") return kJa;
    if (lang == "zh-CN") return kZhCn;
    if (lang == "zh-TW") return kZhTw;
    if (lang == "ko") return kKo;
    if (lang == "de") return kDe;
    if (lang == "fr") return kFr;
    if (lang == "es") return kEs;
    if (lang == "it") return kIt;
    if (lang == "pt") return kPt;
    if (lang == "ru") return kRu;
    return kEn;
}

inline std::wstring format_xr_view_window_title(
    const std::string& capTag,
    uint32_t w,
    uint32_t h,
    uint32_t fps,
    bool isRecording = false,
    uint32_t recSeconds = 0u
) {
    std::wstring out;
    if (isRecording) {
        const uint32_t mm = recSeconds / 60u;
        const uint32_t ss = recSeconds % 60u;
        wchar_t recBuf[32]{};
        std::swprintf(recBuf, 32, L"[REC %02u:%02u] ", mm, ss);
        out += recBuf;
    }
    out += L"Desk2XR - AURA Home Space";
    if (w == 0 || h == 0) return out;

    std::string low = ascii_lower_copy(capTag);
    std::wstring modeLabel;
    if (low == "single_app") {
        modeLabel = L"Single App";
    } else if (low == "full_mr_os") {
        modeLabel = L"3D MR";
    }

    out += L"  [";
    if (!modeLabel.empty()) {
        out += modeLabel + L" \u00B7 ";
    }
    out += std::to_wstring(w) + L"\u00D7" + std::to_wstring(h);
    if (fps > 0) {
        out += L" \u00B7 " + std::to_wstring(fps) + L" fps";
    }
    out += L"]";
    return out;
}

// Dedicated resizable Win32 preview window with GPU NV12 rendering, optional capture exclusion,
// placement memory, and built-in zero-transcode MP4 recording trigger (F9 / right-click menu).
class XrViewWindow {
public:
    static constexpr DWORD kWdaNone = 0x00000000u;
    static constexpr DWORD kWdaExcludeFromCapture = 0x00000011u;

    struct RecordState {
        bool active = false;
        bool writing = false;
        uint32_t seconds = 0;
        std::wstring lastSavedPath;
    };

    struct MixerUiSnapshot {
        AudioMixerSnapshot audio;
        bool vcam_active = false;
        bool broadcast_mic_ready = false;
        bool spout_active = false;
        bool pc_monitor_active = false;
    };

    struct BroadcastCallbacks {
        std::function<bool()> isBroadcastActive;
        std::function<bool()> shouldHideOnClose;
        std::function<void()> onHideToTray;
        std::function<MixerUiSnapshot()> queryMixerState;
        std::function<void(size_t ch, int pct, bool persist)> setChannelVolume;
        std::function<void(size_t ch, bool muted)> setChannelMuted;
        std::function<void(int offsetMs)> setAvOffsetMs;
        std::function<void()> toggleSpout;
        std::function<void()> togglePcMonitor;
        std::function<void(bool open)> onMixerOpenChanged;
        bool initialMixerOpen = true;
    };

    ~XrViewWindow() { stop(); }

    bool start(
        std::function<void()> onUserClosed,
        bool showWindow = true,
        const std::string& capTag = "",
        bool initialExcludeCapture = false,
        bool initialTopmost = false,
        bool initialFullscreen = false,
        std::function<void()> onToggleRecord = nullptr,
        std::function<RecordState()> queryRecordState = nullptr,
        BroadcastCallbacks broadcastCbs = {},
        const std::string& initialUiLang = ""
    ) {
        stop();
        {
            std::lock_guard<std::mutex> lk(m_langMtx);
            m_uiLang = normalize_xr_view_lang(initialUiLang, "auto");
        }
        m_closedByUser.store(false);
        m_programmaticClose.store(false);
        m_paintQueued.store(false);
        m_excludeCaptureRequested.store(initialExcludeCapture);
        m_affinityActive.store(kWdaNone);
        m_alwaysOnTop.store(initialTopmost);
        m_initialFullscreen = initialFullscreen;
        m_isFullscreen.store(false);
        m_onUserClosed = std::move(onUserClosed);
        m_onToggleRecord = std::move(onToggleRecord);
        m_queryRecordState = std::move(queryRecordState);
        m_mixerOpen = broadcastCbs.initialMixerOpen && static_cast<bool>(broadcastCbs.queryMixerState);
        m_broadcastCbs = std::move(broadcastCbs);
        m_showWindow = showWindow;
        m_capTag = capTag;

        {
            std::lock_guard<std::mutex> lk(m_frameMtx);
            m_frameNv12.width = 0;
            m_frameNv12.height = 0;
            m_frameNv12.data.clear();
            m_paintNv12.width = 0;
            m_paintNv12.height = 0;
            m_paintNv12.data.clear();
            m_paintBgraFallback.clear();
            m_hasNewFrame = false;
            m_titleW = 0;
            m_titleH = 0;
            m_titleFps = 0;
            m_fpsWindowFrames = 0;
            m_hasTitleUpdate = false;
            m_fpsWindowStart = std::chrono::steady_clock::now();
        }
        m_lastToolbarHadSavedBanner = false;
        m_lastSeenSavedPathW.clear();
        m_savedBannerPathW.clear();
        m_hoveredCmd = 0;
        m_pressedCmd = 0;
        m_draggingSliderCh = -1;
        m_hoveredSliderCh = -1;
        m_mixerBtnPulseTick = 0;
        m_trackingMouseLeave = false;
        m_toolbarBtnCount.store(0);
        m_hasVideoChild.store(false);
        {
            std::lock_guard<std::mutex> lk(m_initMtx);
            m_initDone = false;
            m_initOk = false;
        }

        m_uiThread = std::thread([this]() { ui_thread_main(); });

        std::unique_lock<std::mutex> lk(m_initMtx);
        m_initCv.wait(lk, [this]() { return m_initDone; });
        return m_initOk;
    }

    void stop() {
        HWND hwnd = nullptr;
        {
            std::lock_guard<std::mutex> lk(m_initMtx);
            hwnd = m_hwnd;
        }
        if (hwnd && IsWindow(hwnd)) {
            m_programmaticClose.store(true);
            PostMessageW(hwnd, WM_APP_CLOSE_SELF, 0, 0);
        }
        if (m_uiThread.joinable()) {
            m_uiThread.join();
        }
        {
            std::lock_guard<std::mutex> lk(m_initMtx);
            m_videoHwnd = nullptr;
            m_hwnd = nullptr;
        }
        m_hasVideoChild.store(false);
    }

    void set_exclude_from_capture(bool exclude) {
        m_excludeCaptureRequested.store(exclude);
        HWND hwnd = nullptr;
        {
            std::lock_guard<std::mutex> lk(m_initMtx);
            hwnd = m_hwnd;
        }
        if (hwnd && IsWindow(hwnd)) {
            PostMessageW(hwnd, WM_APP_SET_AFFINITY, exclude ? 1 : 0, 0);
        }
    }

    void notify_record_state_changed() {
        HWND hwnd = nullptr;
        {
            std::lock_guard<std::mutex> lk(m_initMtx);
            hwnd = m_hwnd;
        }
        if (hwnd && IsWindow(hwnd)) {
            PostMessageW(hwnd, WM_APP_UPDATE_TITLE, 0, 0);
        }
    }

    void show_window() {
        HWND hwnd = nullptr;
        {
            std::lock_guard<std::mutex> lk(m_initMtx);
            hwnd = m_hwnd;
        }
        m_hiddenByUser.store(false);
        if (hwnd && IsWindow(hwnd)) {
            PostMessageW(hwnd, WM_APP_SET_VISIBILITY, 1, 0);
        }
    }

    void hide_window() {
        HWND hwnd = nullptr;
        {
            std::lock_guard<std::mutex> lk(m_initMtx);
            hwnd = m_hwnd;
        }
        m_hiddenByUser.store(true);
        if (hwnd && IsWindow(hwnd)) {
            PostMessageW(hwnd, WM_APP_SET_VISIBILITY, 0, 0);
        }
    }

    bool is_visible_for_render() const {
        if (m_hiddenByUser.load()) return false;
        HWND hwnd = nullptr;
        {
            std::lock_guard<std::mutex> lk(m_initMtx);
            hwnd = m_hwnd;
        }
        return hwnd && IsWindow(hwnd) && IsWindowVisible(hwnd) && !IsIconic(hwnd);
    }

    void show_transient_banner(const std::wstring& msg) {
        {
            std::lock_guard<std::mutex> lk(m_bannerMtx);
            m_customBannerW = msg;
            m_customBannerUntil = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        }
        notify_record_state_changed();
    }

    std::string ui_language() const {
        std::lock_guard<std::mutex> lk(m_langMtx);
        return m_uiLang;
    }

    void set_ui_language(const std::string& lang) {
        const std::string norm = normalize_xr_view_lang(lang, "auto");
        bool changed = false;
        {
            std::lock_guard<std::mutex> lk(m_langMtx);
            if (m_uiLang != norm) {
                m_uiLang = norm;
                changed = true;
            }
        }
        if (!changed) return;
        HWND hwnd = nullptr;
        {
            std::lock_guard<std::mutex> lk(m_initMtx);
            hwnd = m_hwnd;
        }
        if (hwnd && IsWindow(hwnd)) {
            PostMessageW(hwnd, WM_APP_SET_LANG, 0, 0);
        }
    }

    void present_nv12_frame(Nv12Frame& frame) {
        const uint32_t w = frame.width;
        const uint32_t h = frame.height;
        const size_t need = static_cast<size_t>(w) * h + static_cast<size_t>(w) * (h >> 1u);
        if (w == 0 || h == 0 || frame.data.size() < need) return;
        bool postTitleUpdate = false;
        {
            std::lock_guard<std::mutex> lk(m_frameMtx);
            m_frameNv12.width = w;
            m_frameNv12.height = h;
            m_frameNv12.data.swap(frame.data);
            m_hasNewFrame = true;

            const auto now = std::chrono::steady_clock::now();
            ++m_fpsWindowFrames;
            const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                now - m_fpsWindowStart).count();
            if (!m_hasTitleUpdate || elapsedMs >= 1000 || w != m_titleW || h != m_titleH) {
                uint32_t fps = m_titleFps;
                if (elapsedMs >= 1000) {
                    fps = static_cast<uint32_t>(
                        (static_cast<uint64_t>(m_fpsWindowFrames) * 1000ULL + static_cast<uint64_t>(elapsedMs) / 2ULL) /
                        static_cast<uint64_t>(elapsedMs)
                    );
                    m_fpsWindowFrames = 0;
                    m_fpsWindowStart = now;
                }
                m_titleW = w;
                m_titleH = h;
                m_titleFps = fps;
                m_hasTitleUpdate = true;
                postTitleUpdate = true;
            }
        }
        HWND hwnd = nullptr;
        HWND videoHwnd = nullptr;
        {
            std::lock_guard<std::mutex> lk(m_initMtx);
            hwnd = m_hwnd;
            videoHwnd = m_videoHwnd;
        }
        if (hwnd && IsWindow(hwnd)) {
            if (postTitleUpdate) {
                PostMessageW(hwnd, WM_APP_UPDATE_TITLE, 0, 0);
            }
            HWND paintTarget = (videoHwnd && IsWindow(videoHwnd)) ? videoHwnd : hwnd;
            if (!m_paintQueued.exchange(true)) {
                InvalidateRect(paintTarget, nullptr, FALSE);
            }
        }
    }

    bool is_closed_by_user() const {
        return m_closedByUser.load();
    }

    DWORD current_affinity() const {
        return m_affinityActive.load();
    }

    bool is_always_on_top() const {
        return m_alwaysOnTop.load();
    }

    bool is_fullscreen() const {
        return m_isFullscreen.load();
    }

    bool is_exclude_requested() const {
        return m_excludeCaptureRequested.load();
    }

    bool has_video_child() const {
        return m_hasVideoChild.load();
    }

    size_t toolbar_button_count() const {
        return m_toolbarBtnCount.load();
    }

private:
    static constexpr UINT WM_APP_CLOSE_SELF      = WM_APP + 10;
    static constexpr UINT WM_APP_UPDATE_TITLE    = WM_APP + 11;
    static constexpr UINT WM_APP_SET_AFFINITY    = WM_APP + 12;
    static constexpr UINT WM_APP_SET_VISIBILITY  = WM_APP + 13;
    static constexpr UINT WM_APP_SET_LANG        = WM_APP + 14;
    static constexpr UINT_PTR IDT_REC_TICK       = 41099;
    static constexpr UINT_PTR IDT_MIXER_TICK     = 41100;
    static constexpr UINT IDM_XRVIEW_FULLSCREEN   = 41001;
    static constexpr UINT IDM_XRVIEW_TOPMOST      = 41002;
    static constexpr UINT IDM_XRVIEW_EXCL_CAPTURE = 41003;
    static constexpr UINT IDM_XRVIEW_TOGGLE_REC   = 41004;
    static constexpr UINT IDM_XRVIEW_OPEN_REC_DIR = 41005;
    static constexpr UINT IDM_XRVIEW_BROADCAST    = 41006;
    static constexpr UINT IDM_XRVIEW_HIDE_TRAY    = 41007;
    static constexpr UINT IDM_MIX_MUTE_0          = 41020;
    static constexpr UINT IDM_MIX_MUTE_1          = 41021;
    static constexpr UINT IDM_MIX_MUTE_2          = 41022;
    static constexpr UINT IDM_MIX_SPOUT           = 41023;
    static constexpr UINT IDM_MIX_PCMON           = 41024;
    static constexpr UINT IDM_MIX_AV_MINUS        = 41025;
    static constexpr UINT IDM_MIX_AV_RESET        = 41026;
    static constexpr UINT IDM_MIX_AV_PLUS         = 41027;
    static constexpr const wchar_t* kWindowClassName = L"Desk2XR_XrViewWindowClass";
    static constexpr const wchar_t* kVideoClassName  = L"Desk2XR_XrViewVideoChildClass";

    struct ToolbarBtn {
        UINT cmdId = 0;
        RECT rc{};
        std::wstring label;
        bool isActive = false;
        bool isRecordBtn = false;
        bool isMixerBtn = false;
    };

    struct MixerChannelLayout {
        RECT rowRc{};
        RECT muteRc{};
        RECT sliderHitRc{};
        int trackLeft = 0;
        int trackRight = 0;
        int meterTop = 0;
        int meterH = 0;
        int sliderY = 0;
        int sliderH = 0;
    };

    static int scale_dpi(HWND hwnd, int px) {
        using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
        static GetDpiForWindowFn fn = reinterpret_cast<GetDpiForWindowFn>(
            GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
        const UINT dpi = (fn && hwnd) ? fn(hwnd) : 96u;
        return MulDiv(px, static_cast<int>(dpi > 0 ? dpi : 96u), 96);
    }

    int current_toolbar_bar_height(HWND hwnd) const {
        return m_isFullscreen.load() ? 0 : scale_dpi(hwnd, 40);
    }

    int current_mixer_drawer_height(HWND hwnd) const {
        if (m_isFullscreen.load() || !m_mixerOpen || !m_broadcastCbs.queryMixerState) return 0;
        return scale_dpi(hwnd, 134);
    }

    int current_toolbar_height(HWND hwnd) const {
        return current_toolbar_bar_height(hwnd) + current_mixer_drawer_height(hwnd);
    }

    static std::wstring extract_filename_w(const std::wstring& path) {
        const size_t pos = path.find_last_of(L"\\/");
        return (pos == std::wstring::npos) ? path : path.substr(pos + 1);
    }

    static std::mutex& placement_mutex() {
        static std::mutex m;
        return m;
    }
    static bool& has_saved_rect() {
        static bool b = false;
        return b;
    }
    static RECT& saved_normal_rect() {
        static RECT r{};
        return r;
    }

    static void register_class_once(HINSTANCE hInst) {
        static std::once_flag flag;
        std::call_once(flag, [hInst]() {
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
            wc.lpfnWndProc = &XrViewWindow::wnd_proc;
            wc.hInstance = hInst;
            wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
            wc.hbrBackground = nullptr;
            wc.lpszClassName = kWindowClassName;
            RegisterClassExW(&wc);

            WNDCLASSEXW vc{};
            vc.cbSize = sizeof(vc);
            vc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
            vc.lpfnWndProc = &XrViewWindow::video_wnd_proc;
            vc.hInstance = hInst;
            vc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
            vc.hbrBackground = reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
            vc.lpszClassName = kVideoClassName;
            RegisterClassExW(&vc);
        });
    }

    void save_normal_placement(HWND hwnd) {
        if (!hwnd || !IsWindow(hwnd) || m_isFullscreen.load() || IsIconic(hwnd) || IsZoomed(hwnd)) {
            return;
        }
        RECT rc{};
        if (GetWindowRect(hwnd, &rc) && (rc.right - rc.left) >= 320 && (rc.bottom - rc.top) >= 240) {
            std::lock_guard<std::mutex> lk(placement_mutex());
            saved_normal_rect() = rc;
            has_saved_rect() = true;
        }
    }

    void apply_display_affinity(HWND hwnd, bool exclude) {
        if (!hwnd || !IsWindow(hwnd)) return;
        const DWORD target = exclude ? kWdaExcludeFromCapture : kWdaNone;
        if (!SetWindowDisplayAffinity(hwnd, target) && exclude) {
            // Fallback for older builds without WDA_EXCLUDEFROMCAPTURE
            SetWindowDisplayAffinity(hwnd, 0x00000001u /* WDA_MONITOR */);
        }
        DWORD actual = kWdaNone;
        if (GetWindowDisplayAffinity(hwnd, &actual)) {
            m_affinityActive.store(actual);
        } else {
            m_affinityActive.store(target);
        }
    }

    void invalidate_toolbar(HWND hwnd) {
        if (!hwnd || !IsWindow(hwnd)) return;
        const int tbH = current_toolbar_height(hwnd);
        if (tbH <= 0) return;
        RECT rc{};
        GetClientRect(hwnd, &rc);
        RECT tbRc{ 0, 0, rc.right, tbH };
        InvalidateRect(hwnd, &tbRc, FALSE);
    }

    void invalidate_mixer_drawer(HWND hwnd) {
        if (!hwnd || !IsWindow(hwnd)) return;
        const int barH = current_toolbar_bar_height(hwnd);
        const int mixH = current_mixer_drawer_height(hwnd);
        if (mixH <= 0) return;
        RECT rc{};
        GetClientRect(hwnd, &rc);
        RECT mRc{ 0, barH, rc.right, barH + mixH };
        InvalidateRect(hwnd, &mRc, FALSE);
    }

    void invalidate_mixer_button(HWND hwnd) {
        if (!hwnd || !IsWindow(hwnd)) return;
        for (const auto& b : m_toolbarBtns) {
            if (b.cmdId == IDM_XRVIEW_BROADCAST) {
                InvalidateRect(hwnd, &b.rc, FALSE);
                return;
            }
        }
    }

    void layout_video_child(HWND hwnd) {
        if (!hwnd || !IsWindow(hwnd)) return;
        RECT rc{};
        GetClientRect(hwnd, &rc);
        const int cw = std::max<int>(1, rc.right - rc.left);
        const int ch = std::max<int>(1, rc.bottom - rc.top);
        const int tbH = current_toolbar_height(hwnd);
        const int vh = std::max<int>(1, ch - tbH);
        HWND videoHwnd = nullptr;
        {
            std::lock_guard<std::mutex> lk(m_initMtx);
            videoHwnd = m_videoHwnd;
        }
        if (videoHwnd && IsWindow(videoHwnd)) {
            MoveWindow(videoHwnd, 0, tbH, cw, vh, TRUE);
            on_resize_d3d11(cw, vh);
        }
        if (tbH > 0) {
            RECT tbRc{ 0, 0, cw, tbH };
            InvalidateRect(hwnd, &tbRc, FALSE);
        }
    }

    void ui_thread_main() {
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        register_class_once(hInst);

        int wx = CW_USEDEFAULT;
        int wy = CW_USEDEFAULT;
        int ww = 0;
        int wh = 0;
        DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
        {
            std::lock_guard<std::mutex> lk(placement_mutex());
            if (has_saved_rect() && MonitorFromRect(&saved_normal_rect(), MONITOR_DEFAULTTONULL) != nullptr) {
                const RECT& r = saved_normal_rect();
                wx = r.left;
                wy = r.top;
                ww = r.right - r.left;
                wh = r.bottom - r.top;
            }
        }
        if (ww <= 0 || wh <= 0) {
            RECT wr{ 0, 0, 1280, 940 };
            AdjustWindowRectEx(&wr, style, FALSE, 0);
            ww = wr.right - wr.left;
            wh = wr.bottom - wr.top;
        }

        HWND hwnd = CreateWindowExW(
            0,
            kWindowClassName,
            L"Desk2XR - AURA Home Space",
            style,
            wx, wy, ww, wh,
            nullptr,
            nullptr,
            hInst,
            this
        );

        HWND videoHwnd = nullptr;
        if (hwnd) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int cw = std::max<int>(1, rc.right - rc.left);
            const int ch = std::max<int>(1, rc.bottom - rc.top);
            const int tbH = current_toolbar_height(hwnd);
            const int vh = std::max<int>(1, ch - tbH);
            videoHwnd = CreateWindowExW(
                0,
                kVideoClassName,
                nullptr,
                WS_CHILD | WS_VISIBLE,
                0, tbH, cw, vh,
                hwnd,
                nullptr,
                hInst,
                this
            );
            m_hasVideoChild.store(videoHwnd != nullptr);
            rebuild_toolbar_buttons(hwnd, cw, current_toolbar_bar_height(hwnd));
        }

        {
            std::lock_guard<std::mutex> lk(m_initMtx);
            m_hwnd = hwnd;
            m_videoHwnd = videoHwnd;
            m_initOk = (hwnd != nullptr && videoHwnd != nullptr);
            m_initDone = true;
        }
        if (!hwnd || !videoHwnd) {
            if (hwnd) DestroyWindow(hwnd);
            m_initCv.notify_all();
            return;
        }

        BOOL darkMode = TRUE;
        DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkMode, sizeof(darkMode));
        apply_display_affinity(hwnd, m_excludeCaptureRequested.load());

        if (m_showWindow) {
            init_d3d11(videoHwnd);
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            if (m_alwaysOnTop.load()) {
                SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            } else {
                SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
            if (m_initialFullscreen) {
                toggle_fullscreen(hwnd);
            }
            UpdateWindow(hwnd);
            UpdateWindow(videoHwnd);
            SetTimer(hwnd, IDT_REC_TICK, 500u, nullptr);
            if (m_broadcastCbs.queryMixerState) {
                SetTimer(hwnd, IDT_MIXER_TICK, 33u, nullptr);
            }
        }
        m_initCv.notify_all();

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        release_d3d11();
    }

    void execute_command(HWND hwnd, UINT cmd) {
        if (!hwnd || !IsWindow(hwnd)) return;
        if (cmd == IDM_XRVIEW_TOGGLE_REC && m_onToggleRecord) {
            m_onToggleRecord();
            refresh_window_title(hwnd);
            invalidate_toolbar(hwnd);
        } else if (cmd == IDM_XRVIEW_OPEN_REC_DIR) {
            std::wstring savedPath;
            if (m_queryRecordState) savedPath = m_queryRecordState().lastSavedPath;
            if (!savedPath.empty() && GetFileAttributesW(savedPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                std::wstring args = L"/select,\"" + savedPath + L"\"";
                ShellExecuteW(hwnd, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
            } else {
                std::wstring dirW = XrViewMp4Recorder::default_recordings_dir_w();
                ShellExecuteW(hwnd, L"open", dirW.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
        } else if (cmd == IDM_XRVIEW_BROADCAST && m_broadcastCbs.queryMixerState) {
            m_mixerOpen = !m_mixerOpen;
            if (m_broadcastCbs.onMixerOpenChanged) {
                m_broadcastCbs.onMixerOpenChanged(m_mixerOpen);
            }
            layout_video_child(hwnd);
            invalidate_toolbar(hwnd);
        } else if (cmd == IDM_MIX_MUTE_0 || cmd == IDM_MIX_MUTE_1 || cmd == IDM_MIX_MUTE_2) {
            const size_t ch = static_cast<size_t>(cmd - IDM_MIX_MUTE_0);
            if (m_broadcastCbs.queryMixerState && m_broadcastCbs.setChannelMuted) {
                const bool curMuted = m_broadcastCbs.queryMixerState().audio.ch[ch].muted;
                m_broadcastCbs.setChannelMuted(ch, !curMuted);
                invalidate_mixer_drawer(hwnd);
            }
        } else if (cmd == IDM_MIX_SPOUT) {
            if (m_broadcastCbs.toggleSpout) {
                m_broadcastCbs.toggleSpout();
                invalidate_mixer_drawer(hwnd);
                invalidate_toolbar(hwnd);
            }
        } else if (cmd == IDM_MIX_PCMON) {
            if (m_broadcastCbs.togglePcMonitor) {
                m_broadcastCbs.togglePcMonitor();
                invalidate_mixer_drawer(hwnd);
            }
        } else if (cmd == IDM_MIX_AV_MINUS || cmd == IDM_MIX_AV_PLUS || cmd == IDM_MIX_AV_RESET) {
            if (m_broadcastCbs.queryMixerState && m_broadcastCbs.setAvOffsetMs) {
                const int curOff = m_broadcastCbs.queryMixerState().audio.av_offset_ms;
                const int nextOff = (cmd == IDM_MIX_AV_RESET)
                    ? 40
                    : std::clamp(curOff + (cmd == IDM_MIX_AV_PLUS ? 10 : -10), -100, 200);
                m_broadcastCbs.setAvOffsetMs(nextOff);
                invalidate_mixer_drawer(hwnd);
            }
        } else if (cmd == IDM_XRVIEW_HIDE_TRAY) {
            m_hiddenByUser.store(true);
            ShowWindow(hwnd, SW_HIDE);
            if (m_broadcastCbs.onHideToTray) m_broadcastCbs.onHideToTray();
        } else if (cmd == IDM_XRVIEW_FULLSCREEN) {
            toggle_fullscreen(hwnd);
        } else if (cmd == IDM_XRVIEW_TOPMOST) {
            toggle_always_on_top(hwnd);
            invalidate_toolbar(hwnd);
        } else if (cmd == IDM_XRVIEW_EXCL_CAPTURE) {
            const bool next = !m_excludeCaptureRequested.load();
            m_excludeCaptureRequested.store(next);
            apply_display_affinity(hwnd, next);
            invalidate_toolbar(hwnd);
        } else if (cmd == SC_CLOSE) {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
    }

    void show_context_menu(HWND hwnd) {
        POINT pt{};
        GetCursorPos(&pt);
        if (HMENU pop = CreatePopupMenu()) {
            const std::string lang = ui_language();
            const XrViewUiStrings& ui = get_xr_view_ui_strings(lang);
            const bool recActive = m_queryRecordState && m_queryRecordState().active;
            if (m_onToggleRecord) {
                AppendMenuW(pop, MF_STRING | (recActive ? MF_CHECKED : 0),
                            IDM_XRVIEW_TOGGLE_REC,
                            recActive ? ui.ctxStopRec : ui.ctxStartRec);
                AppendMenuW(pop, MF_STRING, IDM_XRVIEW_OPEN_REC_DIR, ui.ctxOpenDir);
                AppendMenuW(pop, MF_SEPARATOR, 0, nullptr);
            }
            AppendMenuW(pop, MF_STRING | (m_isFullscreen.load() ? MF_CHECKED : 0),
                        IDM_XRVIEW_FULLSCREEN, ui.ctxFullscreen);
            AppendMenuW(pop, MF_STRING | (m_alwaysOnTop.load() ? MF_CHECKED : 0),
                        IDM_XRVIEW_TOPMOST, ui.ctxTopmost);
            AppendMenuW(pop, MF_STRING | (m_excludeCaptureRequested.load() ? MF_CHECKED : 0),
                        IDM_XRVIEW_EXCL_CAPTURE, ui.ctxExclCapture);
            AppendMenuW(pop, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(pop, MF_STRING, SC_CLOSE, ui.ctxStopClose);
            SetForegroundWindow(hwnd);
            UINT cmd = TrackPopupMenu(pop, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
            DestroyMenu(pop);
            if (cmd != 0) {
                execute_command(hwnd, cmd);
            }
        }
    }

    bool handle_keydown(HWND hwnd, WPARAM wp) {
        if (wp == VK_F11) {
            toggle_fullscreen(hwnd);
            return true;
        }
        if (wp == VK_F9) {
            execute_command(hwnd, IDM_XRVIEW_TOGGLE_REC);
            return true;
        }
        if (wp == VK_ESCAPE && m_isFullscreen.load()) {
            toggle_fullscreen(hwnd);
            return true;
        }
        return false;
    }

    UINT hit_test_toolbar(int x, int y) const {
        for (const auto& b : m_toolbarBtns) {
            if (x >= b.rc.left && x < b.rc.right && y >= b.rc.top && y < b.rc.bottom) {
                return b.cmdId;
            }
        }
        for (const auto& b : m_mixerBtns) {
            if (x >= b.rc.left && x < b.rc.right && y >= b.rc.top && y < b.rc.bottom) {
                return b.cmdId;
            }
        }
        return 0;
    }

    int hit_test_mixer_slider(int x, int y) const {
        if (!m_mixerOpen || m_isFullscreen.load()) return -1;
        for (size_t c = 0; c < kAudioChannelCount; ++c) {
            const RECT& r = m_mixerCh[c].sliderHitRc;
            if (r.right > r.left && x >= r.left && x < r.right && y >= r.top && y < r.bottom) {
                return static_cast<int>(c);
            }
        }
        return -1;
    }

    int hit_test_mixer_row(int y) const {
        if (!m_mixerOpen || m_isFullscreen.load()) return -1;
        for (size_t c = 0; c < kAudioChannelCount; ++c) {
            const RECT& r = m_mixerCh[c].rowRc;
            if (r.bottom > r.top && y >= r.top && y < r.bottom) {
                return static_cast<int>(c);
            }
        }
        return -1;
    }

    int slider_x_to_volume_pct(int ch, int mx, bool allowSnap) const {
        if (ch < 0 || ch >= static_cast<int>(kAudioChannelCount)) return 100;
        const int tl = m_mixerCh[ch].trackLeft;
        const int tr = m_mixerCh[ch].trackRight;
        const int tw = std::max(1, tr - tl);
        const double ratio = std::clamp(static_cast<double>(mx - tl) / static_cast<double>(tw), 0.0, 1.0);
        int pct = static_cast<int>(std::lround(ratio * 200.0));
        if (allowSnap && std::abs(pct - 100) <= 3) {
            pct = 100;
        }
        return std::clamp(pct, 0, 200);
    }

    void apply_slider_drag_at(HWND hwnd, int ch, int mx, bool persist) {
        if (ch < 0 || ch >= static_cast<int>(kAudioChannelCount) || !m_broadcastCbs.setChannelVolume) return;
        const bool snap = (GetKeyState(VK_SHIFT) >= 0);
        const int pct = slider_x_to_volume_pct(ch, mx, snap);
        m_broadcastCbs.setChannelVolume(static_cast<size_t>(ch), pct, persist);
        invalidate_mixer_drawer(hwnd);
    }

    static LRESULT CALLBACK video_wnd_proc(HWND vhwnd, UINT msg, WPARAM wp, LPARAM lp) {
        XrViewWindow* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<XrViewWindow*>(cs->lpCreateParams);
            SetWindowLongPtrW(vhwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<XrViewWindow*>(GetWindowLongPtrW(vhwnd, GWLP_USERDATA));
        }
        if (!self) return DefWindowProcW(vhwnd, msg, wp, lp);

        HWND parent = GetParent(vhwnd);
        switch (msg) {
            case WM_ERASEBKGND:
                return 1;
            case WM_LBUTTONDOWN:
                if (parent) SetFocus(parent);
                return 0;
            case WM_LBUTTONDBLCLK:
                if (parent) self->toggle_fullscreen(parent);
                return 0;
            case WM_RBUTTONUP:
                if (parent) self->show_context_menu(parent);
                return 0;
            case WM_KEYDOWN:
                if (parent && self->handle_keydown(parent, wp)) return 0;
                break;
            case WM_PAINT:
                self->on_paint_video(vhwnd);
                return 0;
            default:
                break;
        }
        return DefWindowProcW(vhwnd, msg, wp, lp);
    }

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        XrViewWindow* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<XrViewWindow*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<XrViewWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

        switch (msg) {
            case WM_ERASEBKGND:
                return 1;
            case WM_GETMINMAXINFO: {
                auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
                mmi->ptMinTrackSize.x = 620;
                mmi->ptMinTrackSize.y = 420;
                return 0;
            }
            case WM_SIZE:
                if (wp != SIZE_MINIMIZED) {
                    self->layout_video_child(hwnd);
                }
                return 0;
            case WM_DPICHANGED: {
                auto* suggested = reinterpret_cast<RECT*>(lp);
                if (suggested) {
                    SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                                 suggested->right - suggested->left,
                                 suggested->bottom - suggested->top,
                                 SWP_NOZORDER | SWP_NOACTIVATE);
                }
                self->layout_video_child(hwnd);
                self->invalidate_toolbar(hwnd);
                return 0;
            }
            case WM_TIMER:
                if (wp == IDT_REC_TICK) {
                    const RecordState rs = self->m_queryRecordState ? self->m_queryRecordState() : RecordState{};
                    self->track_saved_banner(rs);
                    const bool bannerActive = (!self->m_savedBannerPathW.empty() &&
                        std::chrono::steady_clock::now() < self->m_savedBannerUntil);
                    if (rs.active || self->m_lastTitleHadRec || bannerActive || self->m_lastToolbarHadSavedBanner) {
                        self->refresh_window_title(hwnd);
                        self->invalidate_toolbar(hwnd);
                    }
                    self->m_lastToolbarHadSavedBanner = bannerActive;
                    return 0;
                }
                if (wp == IDT_MIXER_TICK) {
                    if (self->m_broadcastCbs.queryMixerState &&
                        !self->m_isFullscreen.load() &&
                        !self->m_hiddenByUser.load() &&
                        IsWindowVisible(hwnd) && !IsIconic(hwnd)) {
                        if (self->m_mixerOpen) {
                            self->invalidate_mixer_drawer(hwnd);
                        } else if ((++self->m_mixerBtnPulseTick % 3u) == 0u) {
                            self->invalidate_mixer_button(hwnd);
                        }
                    }
                    return 0;
                }
                break;
            case WM_MOUSEMOVE: {
                const int mx = static_cast<short>(LOWORD(lp));
                const int my = static_cast<short>(HIWORD(lp));
                if (self->m_draggingSliderCh >= 0) {
                    self->apply_slider_drag_at(hwnd, self->m_draggingSliderCh, mx, false);
                    return 0;
                }
                if (!self->m_trackingMouseLeave) {
                    TRACKMOUSEEVENT tme{};
                    tme.cbSize = sizeof(tme);
                    tme.dwFlags = TME_LEAVE;
                    tme.hwndTrack = hwnd;
                    TrackMouseEvent(&tme);
                    self->m_trackingMouseLeave = true;
                }
                const bool inChrome = (my < self->current_toolbar_height(hwnd));
                const int slHit = inChrome ? self->hit_test_mixer_slider(mx, my) : -1;
                const UINT hit = (inChrome && slHit < 0) ? self->hit_test_toolbar(mx, my) : 0;
                if (hit != self->m_hoveredCmd || slHit != self->m_hoveredSliderCh) {
                    self->m_hoveredCmd = hit;
                    self->m_hoveredSliderCh = slHit;
                    self->invalidate_toolbar(hwnd);
                }
                return 0;
            }
            case WM_MOUSELEAVE:
                self->m_trackingMouseLeave = false;
                if (self->m_hoveredCmd != 0 || self->m_pressedCmd != 0 || self->m_hoveredSliderCh >= 0) {
                    self->m_hoveredCmd = 0;
                    self->m_pressedCmd = 0;
                    self->m_hoveredSliderCh = -1;
                    self->invalidate_toolbar(hwnd);
                }
                return 0;
            case WM_SETCURSOR:
                if (LOWORD(lp) == HTCLIENT && (self->m_hoveredCmd != 0 || self->m_hoveredSliderCh >= 0 || self->m_draggingSliderCh >= 0)) {
                    SetCursor(LoadCursorA(nullptr, IDC_HAND));
                    return TRUE;
                }
                break;
            case WM_LBUTTONDOWN: {
                const int mx = static_cast<short>(LOWORD(lp));
                const int my = static_cast<short>(HIWORD(lp));
                if (my < self->current_toolbar_height(hwnd)) {
                    const int slHit = self->hit_test_mixer_slider(mx, my);
                    if (slHit >= 0) {
                        self->m_draggingSliderCh = slHit;
                        self->m_hoveredSliderCh = slHit;
                        SetCapture(hwnd);
                        if (self->m_broadcastCbs.queryMixerState && self->m_broadcastCbs.setChannelMuted) {
                            if (self->m_broadcastCbs.queryMixerState().audio.ch[static_cast<size_t>(slHit)].muted) {
                                self->m_broadcastCbs.setChannelMuted(static_cast<size_t>(slHit), false);
                            }
                        }
                        self->apply_slider_drag_at(hwnd, slHit, mx, false);
                        return 0;
                    }
                    const UINT hit = self->hit_test_toolbar(mx, my);
                    if (hit != 0) {
                        self->m_pressedCmd = hit;
                        SetCapture(hwnd);
                        self->invalidate_toolbar(hwnd);
                    }
                }
                return 0;
            }
            case WM_LBUTTONUP: {
                const int mx = static_cast<short>(LOWORD(lp));
                const int my = static_cast<short>(HIWORD(lp));
                if (self->m_draggingSliderCh >= 0) {
                    const int ch = self->m_draggingSliderCh;
                    self->m_draggingSliderCh = -1;
                    ReleaseCapture();
                    self->apply_slider_drag_at(hwnd, ch, mx, true);
                    return 0;
                }
                const UINT pressed = self->m_pressedCmd;
                if (pressed != 0) {
                    ReleaseCapture();
                    self->m_pressedCmd = 0;
                    const UINT hit = (my < self->current_toolbar_height(hwnd)) ? self->hit_test_toolbar(mx, my) : 0;
                    self->invalidate_toolbar(hwnd);
                    if (hit == pressed) {
                        self->execute_command(hwnd, hit);
                    }
                }
                return 0;
            }
            case WM_CAPTURECHANGED:
                if (self->m_draggingSliderCh >= 0) {
                    self->m_draggingSliderCh = -1;
                    self->invalidate_mixer_drawer(hwnd);
                }
                if (self->m_pressedCmd != 0) {
                    self->m_pressedCmd = 0;
                    self->invalidate_toolbar(hwnd);
                }
                return 0;
            case WM_LBUTTONDBLCLK: {
                const int mx = static_cast<short>(LOWORD(lp));
                const int my = static_cast<short>(HIWORD(lp));
                const int slHit = self->hit_test_mixer_slider(mx, my);
                if (slHit >= 0) {
                    if (self->m_broadcastCbs.setChannelVolume) {
                        self->m_broadcastCbs.setChannelVolume(static_cast<size_t>(slHit), 100, true);
                        self->invalidate_mixer_drawer(hwnd);
                    }
                    return 0;
                }
                if (my >= self->current_toolbar_height(hwnd)) {
                    self->toggle_fullscreen(hwnd);
                }
                return 0;
            }
            case WM_MOUSEWHEEL: {
                POINT pt{ static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)) };
                ScreenToClient(hwnd, &pt);
                const int rowHit = self->hit_test_mixer_row(pt.y);
                if (rowHit >= 0 && self->m_broadcastCbs.queryMixerState && self->m_broadcastCbs.setChannelVolume) {
                    const int delta = GET_WHEEL_DELTA_WPARAM(wp);
                    const int step = (delta > 0) ? 5 : -5;
                    const int cur = self->m_broadcastCbs.queryMixerState().audio.ch[static_cast<size_t>(rowHit)].volume_pct;
                    const int next = std::clamp(cur + step, 0, 200);
                    self->m_broadcastCbs.setChannelVolume(static_cast<size_t>(rowHit), next, true);
                    self->invalidate_mixer_drawer(hwnd);
                    return 0;
                }
                break;
            }
            case WM_KEYDOWN:
                if (self->handle_keydown(hwnd, wp)) return 0;
                break;
            case WM_RBUTTONUP: {
                const int mx = static_cast<short>(LOWORD(lp));
                const int my = static_cast<short>(HIWORD(lp));
                const int slHit = self->hit_test_mixer_slider(mx, my);
                if (slHit >= 0) {
                    if (self->m_broadcastCbs.setChannelVolume) {
                        self->m_broadcastCbs.setChannelVolume(static_cast<size_t>(slHit), 100, true);
                        self->invalidate_mixer_drawer(hwnd);
                    }
                    return 0;
                }
                self->show_context_menu(hwnd);
                return 0;
            }
            case WM_APP_SET_AFFINITY:
                self->apply_display_affinity(hwnd, wp != 0);
                self->invalidate_toolbar(hwnd);
                return 0;
            case WM_APP_UPDATE_TITLE:
                self->refresh_window_title(hwnd);
                self->invalidate_toolbar(hwnd);
                return 0;
            case WM_APP_SET_VISIBILITY:
                if (wp != 0) {
                    self->m_hiddenByUser.store(false);
                    ShowWindow(hwnd, SW_SHOWNORMAL);
                    SetForegroundWindow(hwnd);
                    self->refresh_window_title(hwnd);
                    self->invalidate_toolbar(hwnd);
                } else {
                    self->m_hiddenByUser.store(true);
                    ShowWindow(hwnd, SW_HIDE);
                }
                return 0;
            case WM_APP_SET_LANG: {
                self->invalidate_toolbar(hwnd);
                HWND vhwnd = nullptr;
                {
                    std::lock_guard<std::mutex> lk(self->m_initMtx);
                    vhwnd = self->m_videoHwnd;
                }
                if (vhwnd && IsWindow(vhwnd) && self->m_paintNv12.data.empty()) {
                    InvalidateRect(vhwnd, nullptr, FALSE);
                }
                return 0;
            }
            case WM_APP_CLOSE_SELF:
                self->save_normal_placement(hwnd);
                DestroyWindow(hwnd);
                return 0;
            case WM_CLOSE:
                self->save_normal_placement(hwnd);
                if (!self->m_programmaticClose.load() &&
                    self->m_broadcastCbs.shouldHideOnClose &&
                    self->m_broadcastCbs.shouldHideOnClose()) {
                    self->m_hiddenByUser.store(true);
                    ShowWindow(hwnd, SW_HIDE);
                    if (self->m_broadcastCbs.onHideToTray) self->m_broadcastCbs.onHideToTray();
                    return 0;
                }
                if (!self->m_programmaticClose.load()) {
                    self->m_closedByUser.store(true);
                    if (self->m_onUserClosed) {
                        self->m_onUserClosed();
                    }
                }
                DestroyWindow(hwnd);
                return 0;
            case WM_DESTROY: {
                KillTimer(hwnd, IDT_REC_TICK);
                KillTimer(hwnd, IDT_MIXER_TICK);
                self->release_d3d11();
                {
                    std::lock_guard<std::mutex> lk(self->m_initMtx);
                    self->m_videoHwnd = nullptr;
                    self->m_hwnd = nullptr;
                }
                self->m_hasVideoChild.store(false);
                PostQuitMessage(0);
                return 0;
            }
            case WM_PAINT:
                self->on_paint_toolbar(hwnd);
                return 0;
            default:
                break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    void toggle_always_on_top(HWND hwnd) {
        if (!hwnd || !IsWindow(hwnd)) return;
        const bool next = !m_alwaysOnTop.load();
        m_alwaysOnTop.store(next);
        SetWindowPos(hwnd, next ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    }

    void toggle_fullscreen(HWND hwnd) {
        if (!hwnd || !IsWindow(hwnd)) return;
        const bool entering = !m_isFullscreen.load();
        if (entering) {
            m_savedPlacement.length = sizeof(WINDOWPLACEMENT);
            GetWindowPlacement(hwnd, &m_savedPlacement);
            m_savedStyle = GetWindowLongPtrW(hwnd, GWL_STYLE);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
                m_isFullscreen.store(true);
                SetWindowLongPtrW(hwnd, GWL_STYLE,
                                  ((m_savedStyle & ~WS_OVERLAPPEDWINDOW) | WS_POPUP | WS_CLIPCHILDREN | WS_VISIBLE));
                SetWindowPos(
                    hwnd,
                    m_alwaysOnTop.load() ? HWND_TOPMOST : HWND_NOTOPMOST,
                    mi.rcMonitor.left,
                    mi.rcMonitor.top,
                    mi.rcMonitor.right - mi.rcMonitor.left,
                    mi.rcMonitor.bottom - mi.rcMonitor.top,
                    SWP_FRAMECHANGED | SWP_NOOWNERZORDER
                );
                layout_video_child(hwnd);
            }
        } else {
            m_isFullscreen.store(false);
            LONG_PTR restoreStyle = (m_savedStyle != 0)
                ? (m_savedStyle | WS_CLIPCHILDREN)
                : static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_VISIBLE);
            SetWindowLongPtrW(hwnd, GWL_STYLE, restoreStyle);
            if (m_savedPlacement.length == sizeof(WINDOWPLACEMENT)) {
                SetWindowPlacement(hwnd, &m_savedPlacement);
            }
            SetWindowPos(
                hwnd,
                m_alwaysOnTop.load() ? HWND_TOPMOST : HWND_NOTOPMOST,
                0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED
            );
            layout_video_child(hwnd);
            invalidate_toolbar(hwnd);
        }
    }

    void track_saved_banner(const RecordState& rs) {
        if (!rs.lastSavedPath.empty() && rs.lastSavedPath != m_lastSeenSavedPathW) {
            m_lastSeenSavedPathW = rs.lastSavedPath;
            m_savedBannerPathW = rs.lastSavedPath;
            m_savedBannerUntil = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            m_lastToolbarHadSavedBanner = true;
        }
    }

    void refresh_window_title(HWND hwnd) {
        if (!hwnd || !IsWindow(hwnd)) return;
        uint32_t w = 0, h = 0, fps = 0;
        {
            std::lock_guard<std::mutex> lk(m_frameMtx);
            w = m_titleW;
            h = m_titleH;
            fps = m_titleFps;
        }
        RecordState rs{};
        if (m_queryRecordState) rs = m_queryRecordState();
        track_saved_banner(rs);
        m_lastTitleHadRec = rs.active;
        std::wstring title = format_xr_view_window_title(m_capTag, w, h, fps, rs.active, rs.seconds);
        SetWindowTextW(hwnd, title.c_str());
    }

    void rebuild_toolbar_buttons(HWND hwnd, int cw, int tbH) {
        m_toolbarBtns.clear();
        m_toolbarDividerX = -1;
        if (tbH <= 0) {
            m_toolbarBtnCount.store(0);
            return;
        }

        const std::string lang = ui_language();
        const XrViewUiStrings& ui = get_xr_view_ui_strings(lang);
        const wchar_t* fontFace = pick_xr_view_gdi_font(lang);
        RecordState rs{};
        if (m_queryRecordState) rs = m_queryRecordState();

        HDC hdc = GetDC(hwnd);
        HFONT font = CreateFontW(-scale_dpi(hwnd, 12), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH,
                                 fontFace);
        HFONT oldFont = hdc ? static_cast<HFONT>(SelectObject(hdc, font)) : nullptr;

        const int padX = scale_dpi(hwnd, 10);
        const int btnH = scale_dpi(hwnd, 26);
        const int btnY = std::max(0, (tbH - btnH) / 2);
        const int gap = scale_dpi(hwnd, 6);
        const int innerPad = scale_dpi(hwnd, 10);
        int curX = padX;

        auto measureTextW = [&](const std::wstring& txt) -> int {
            if (!hdc || txt.empty()) return scale_dpi(hwnd, 64);
            SIZE sz{};
            GetTextExtentPoint32W(hdc, txt.c_str(), static_cast<int>(txt.size()), &sz);
            return sz.cx;
        };

        auto addBtn = [&](UINT cmdId, const std::wstring& label, bool active, bool isRec, bool isMixer, int extraLeft) {
            if (curX >= cw - scale_dpi(hwnd, 8)) return;
            const int textW = measureTextW(label);
            const int bw = textW + innerPad * 2 + extraLeft;
            RECT rc{ curX, btnY, curX + bw, btnY + btnH };
            m_toolbarBtns.push_back(ToolbarBtn{ cmdId, rc, label, active, isRec, isMixer });
            curX += bw + gap;
        };

        if (m_onToggleRecord) {
            std::wstring recLabel;
            if (rs.active) {
                const uint32_t mm = rs.seconds / 60u;
                const uint32_t ss = rs.seconds % 60u;
                wchar_t buf[48]{};
                std::swprintf(buf, 48, ui.recStopFmt, mm, ss);
                recLabel = buf;
            } else {
                recLabel = ui.recStart;
            }
            addBtn(IDM_XRVIEW_TOGGLE_REC, recLabel, rs.active, true, false, scale_dpi(hwnd, 14));
            addBtn(IDM_XRVIEW_OPEN_REC_DIR, ui.openFolder, false, false, false, 0);
            if (m_broadcastCbs.queryMixerState) {
                addBtn(IDM_XRVIEW_BROADCAST,
                       m_mixerOpen ? ui.mixerOpen : ui.mixerClosed,
                       m_mixerOpen, false, true, scale_dpi(hwnd, 14));
            }

            m_toolbarDividerX = curX + scale_dpi(hwnd, 2);
            curX += scale_dpi(hwnd, 11);
        }

        addBtn(IDM_XRVIEW_TOPMOST, ui.alwaysOnTop, m_alwaysOnTop.load(), false, false, 0);
        addBtn(IDM_XRVIEW_EXCL_CAPTURE, ui.hideCapture, m_excludeCaptureRequested.load(), false, false, 0);
        addBtn(IDM_XRVIEW_FULLSCREEN, ui.fullscreen, m_isFullscreen.load(), false, false, 0);

        if (hdc && oldFont) SelectObject(hdc, oldFont);
        if (font) DeleteObject(font);
        if (hdc) ReleaseDC(hwnd, hdc);

        m_toolbarBtnCount.store(m_toolbarBtns.size());
    }

    void draw_speaker_icon(HDC hdc, int cx, int cy, int s, bool muted, COLORREF col) {
        HPEN pen = CreatePen(PS_SOLID, std::max(1, s / 7), col);
        HBRUSH br = CreateSolidBrush(col);
        HGDIOBJ oldPen = SelectObject(hdc, pen);
        HGDIOBJ oldBr = SelectObject(hdc, br);
        const int half = std::max(3, s / 2);
        const int xBody = cx - half + 1;
        POINT poly[6] = {
            { xBody, cy - half / 2 },
            { xBody + half / 2, cy - half / 2 },
            { xBody + half, cy - half + 1 },
            { xBody + half, cy + half - 1 },
            { xBody + half / 2, cy + half / 2 },
            { xBody, cy + half / 2 },
        };
        Polygon(hdc, poly, 6);
        if (muted) {
            const int x1 = cx + 1;
            const int x2 = cx + half;
            const int y1 = cy - half / 2 - 1;
            const int y2 = cy + half / 2 + 1;
            MoveToEx(hdc, x1, y1, nullptr); LineTo(hdc, x2, y2);
            MoveToEx(hdc, x2, y1, nullptr); LineTo(hdc, x1, y2);
        } else {
            MoveToEx(hdc, cx + 2, cy - 2, nullptr); LineTo(hdc, cx + 3, cy); LineTo(hdc, cx + 2, cy + 2);
            MoveToEx(hdc, cx + 4, cy - 4, nullptr); LineTo(hdc, cx + 6, cy); LineTo(hdc, cx + 4, cy + 4);
        }
        SelectObject(hdc, oldBr);
        SelectObject(hdc, oldPen);
        DeleteObject(br);
        DeleteObject(pen);
    }

    void draw_mixer_drawer(HWND hwnd, HDC memDc, int cw, int y0, int mixH, const MixerUiSnapshot& snap) {
        m_mixerBtns.clear();
        for (auto& c : m_mixerCh) c = MixerChannelLayout{};
        if (mixH <= 0) return;

        const std::string lang = ui_language();
        const XrViewUiStrings& ui = get_xr_view_ui_strings(lang);
        const wchar_t* fontFace = pick_xr_view_gdi_font(lang);
        RECT bgRc{ 0, y0, cw, y0 + mixH };
        HBRUSH bgBrush = CreateSolidBrush(RGB(15, 19, 27));
        FillRect(memDc, &bgRc, bgBrush);
        DeleteObject(bgBrush);

        RECT botLine{ 0, y0 + mixH - 1, cw, y0 + mixH };
        HBRUSH botBrush = CreateSolidBrush(RGB(45, 55, 72));
        FillRect(memDc, &botLine, botBrush);
        DeleteObject(botBrush);

        HFONT rowFont = CreateFontW(-scale_dpi(hwnd, 12), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                    CLEARTYPE_QUALITY, DEFAULT_PITCH,
                                    fontFace);
        HFONT smallFont = CreateFontW(-scale_dpi(hwnd, 11), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                      DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                      CLEARTYPE_QUALITY, DEFAULT_PITCH,
                                      fontFace);
        HFONT oldFont = static_cast<HFONT>(SelectObject(memDc, rowFont));
        SetBkMode(memDc, TRANSPARENT);

        const wchar_t* chLabels[kAudioChannelCount] = {
            ui.chAuraApp,
            ui.chAuraMic,
            ui.chPcSound,
        };
        const UINT muteIds[kAudioChannelCount] = { IDM_MIX_MUTE_0, IDM_MIX_MUTE_1, IDM_MIX_MUTE_2 };

        const int padX = scale_dpi(hwnd, 12);
        const int muteW = scale_dpi(hwnd, 26);
        const int muteH = scale_dpi(hwnd, 22);
        const int labelW = scale_dpi(hwnd, 112);
        const int pctW = scale_dpi(hwnd, 56);
        const int rowStep = scale_dpi(hwnd, 30);
        const int rowH = scale_dpi(hwnd, 26);
        const int trackLeft = padX + muteW + scale_dpi(hwnd, 8) + labelW + scale_dpi(hwnd, 8);
        const int trackRight = std::max(trackLeft + scale_dpi(hwnd, 80), cw - padX - pctW - scale_dpi(hwnd, 6));
        const int trackW = std::max(1, trackRight - trackLeft);
        const int rad = scale_dpi(hwnd, 5);

        for (size_t c = 0; c < kAudioChannelCount; ++c) {
            const AudioChannelState& st = snap.audio.ch[c];
            const int rowTop = y0 + scale_dpi(hwnd, 7) + static_cast<int>(c) * rowStep;
            const int rowBot = rowTop + rowH;
            const int muteY = rowTop + (rowH - muteH) / 2;

            MixerChannelLayout lay;
            lay.rowRc = RECT{ 0, rowTop, cw, rowBot };
            lay.muteRc = RECT{ padX, muteY, padX + muteW, muteY + muteH };
            lay.trackLeft = trackLeft;
            lay.trackRight = trackRight;
            lay.meterTop = rowTop + scale_dpi(hwnd, 3);
            lay.meterH = std::max(5, scale_dpi(hwnd, 7));
            lay.sliderY = rowTop + scale_dpi(hwnd, 16);
            lay.sliderH = std::max(4, scale_dpi(hwnd, 5));
            lay.sliderHitRc = RECT{ trackLeft - scale_dpi(hwnd, 6), rowTop, trackRight + scale_dpi(hwnd, 6), rowBot };
            m_mixerCh[c] = lay;

            // 1. Mute pill button
            m_mixerBtns.push_back(ToolbarBtn{ muteIds[c], lay.muteRc, L"", st.muted, false, false });
            const bool muteHov = (m_hoveredCmd == muteIds[c]);
            const bool mutePrs = (m_pressedCmd == muteIds[c]);
            COLORREF mFill = st.muted
                ? (mutePrs ? RGB(105, 24, 32) : (muteHov ? RGB(88, 22, 29) : RGB(69, 20, 26)))
                : (mutePrs ? RGB(42, 52, 70) : (muteHov ? RGB(36, 45, 62) : RGB(26, 33, 46)));
            COLORREF mBord = st.muted ? RGB(239, 68, 68) : (muteHov ? RGB(71, 85, 105) : RGB(44, 54, 72));
            HBRUSH mb = CreateSolidBrush(mFill);
            HPEN mp = CreatePen(PS_SOLID, 1, mBord);
            HGDIOBJ ob = SelectObject(memDc, mb);
            HGDIOBJ op = SelectObject(memDc, mp);
            RoundRect(memDc, lay.muteRc.left, lay.muteRc.top, lay.muteRc.right, lay.muteRc.bottom, rad, rad);
            SelectObject(memDc, ob);
            SelectObject(memDc, op);
            DeleteObject(mb);
            DeleteObject(mp);
            draw_speaker_icon(memDc,
                              (lay.muteRc.left + lay.muteRc.right) / 2 - 1,
                              (lay.muteRc.top + lay.muteRc.bottom) / 2,
                              scale_dpi(hwnd, 11),
                              st.muted,
                              st.muted ? RGB(248, 113, 113) : RGB(56, 189, 248));

            // 2. Activity dot + channel name
            const int dotSz = std::max(5, scale_dpi(hwnd, 6));
            const int dotX = lay.muteRc.right + scale_dpi(hwnd, 8);
            const int dotY = rowTop + (rowH - dotSz) / 2;
            COLORREF dotCol = st.active
                ? (st.muted ? RGB(100, 116, 139) : RGB(52, 211, 153))
                : RGB(48, 57, 74);
            HBRUSH db = CreateSolidBrush(dotCol);
            HPEN dp = CreatePen(PS_SOLID, 1, dotCol);
            ob = SelectObject(memDc, db);
            op = SelectObject(memDc, dp);
            Ellipse(memDc, dotX, dotY, dotX + dotSz, dotY + dotSz);
            SelectObject(memDc, ob);
            SelectObject(memDc, op);
            DeleteObject(db);
            DeleteObject(dp);

            SetTextColor(memDc, st.muted ? RGB(115, 130, 150) : RGB(226, 232, 240));
            RECT lblRc{ dotX + dotSz + scale_dpi(hwnd, 7), rowTop, trackLeft - scale_dpi(hwnd, 6), rowBot };
            DrawTextW(memDc, chLabels[c], -1, &lblRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

            // 3. Live segmented dBFS VU meter
            RECT mBg{ trackLeft, lay.meterTop, trackRight, lay.meterTop + lay.meterH };
            HBRUSH mBgBr = CreateSolidBrush(RGB(24, 30, 42));
            FillRect(memDc, &mBg, mBgBr);
            DeleteObject(mBgBr);

            const int segW = std::max(2, scale_dpi(hwnd, 3));
            const int segGap = std::max(1, scale_dpi(hwnd, 1));
            const int segStep = segW + segGap;
            const int litW = static_cast<int>(std::lround(std::clamp(st.meter, 0.0f, 1.0f) * static_cast<float>(trackW)));
            for (int sx = 0; sx < litW; sx += segStep) {
                const int wDraw = std::min(segW, litW - sx);
                const float pos = static_cast<float>(sx) / static_cast<float>(trackW);
                COLORREF sCol = st.muted
                    ? RGB(71, 85, 105)
                    : (pos >= 0.94f ? RGB(239, 68, 68)
                       : (pos >= 0.76f ? RGB(245, 158, 11) : RGB(34, 197, 94)));
                RECT segRc{ trackLeft + sx, lay.meterTop, trackLeft + sx + wDraw, lay.meterTop + lay.meterH };
                HBRUSH sb = CreateSolidBrush(sCol);
                FillRect(memDc, &segRc, sb);
                DeleteObject(sb);
            }
            if (st.peak_hold > 0.02f) {
                const int pkX = std::clamp(trackLeft + static_cast<int>(std::lround(st.peak_hold * static_cast<float>(trackW))),
                                           trackLeft, trackRight - 2);
                RECT pkRc{ pkX, lay.meterTop, pkX + 2, lay.meterTop + lay.meterH };
                HBRUSH pkb = CreateSolidBrush(st.muted ? RGB(100, 116, 139) : RGB(226, 232, 240));
                FillRect(memDc, &pkRc, pkb);
                DeleteObject(pkb);
            }

            // 4. Draggable 0%..200% volume fader bar
            RECT slBg{ trackLeft, lay.sliderY, trackRight, lay.sliderY + lay.sliderH };
            HBRUSH slBgBr = CreateSolidBrush(RGB(30, 38, 52));
            FillRect(memDc, &slBg, slBgBr);
            DeleteObject(slBgBr);

            const int unityX = trackLeft + trackW / 2;
            const int knobX = trackLeft + std::clamp((st.volume_pct * trackW) / 200, 0, trackW);
            if (knobX > trackLeft) {
                if (st.muted) {
                    RECT fRc{ trackLeft, lay.sliderY, knobX, lay.sliderY + lay.sliderH };
                    HBRUSH fb = CreateSolidBrush(RGB(51, 65, 85));
                    FillRect(memDc, &fRc, fb);
                    DeleteObject(fb);
                } else {
                    const int baseEnd = std::min(knobX, unityX);
                    RECT fRc{ trackLeft, lay.sliderY, baseEnd, lay.sliderY + lay.sliderH };
                    HBRUSH fb = CreateSolidBrush(RGB(56, 189, 248));
                    FillRect(memDc, &fRc, fb);
                    DeleteObject(fb);
                    if (knobX > unityX) {
                        RECT bRc{ unityX, lay.sliderY, knobX, lay.sliderY + lay.sliderH };
                        HBRUSH bb = CreateSolidBrush(RGB(251, 191, 36));
                        FillRect(memDc, &bRc, bb);
                        DeleteObject(bb);
                    }
                }
            }

            // 100% unity detent tick
            RECT uRc{ unityX - 1, lay.sliderY - 2, unityX + 1, lay.sliderY + lay.sliderH + 2 };
            HBRUSH ub = CreateSolidBrush(RGB(100, 116, 139));
            FillRect(memDc, &uRc, ub);
            DeleteObject(ub);

            // Thumb knob
            const bool activeKnob = (m_draggingSliderCh == static_cast<int>(c) || m_hoveredSliderCh == static_cast<int>(c));
            const int kRad = scale_dpi(hwnd, activeKnob ? 6 : 5);
            const int kCy = lay.sliderY + lay.sliderH / 2;
            HBRUSH kb = CreateSolidBrush(st.muted ? RGB(148, 163, 184) : RGB(248, 250, 252));
            HPEN kp = CreatePen(PS_SOLID, activeKnob ? 2 : 1,
                                st.muted ? RGB(100, 116, 139)
                                         : (st.volume_pct > 100 ? RGB(251, 191, 36) : RGB(56, 189, 248)));
            ob = SelectObject(memDc, kb);
            op = SelectObject(memDc, kp);
            Ellipse(memDc, knobX - kRad, kCy - kRad, knobX + kRad, kCy + kRad);
            SelectObject(memDc, ob);
            SelectObject(memDc, op);
            DeleteObject(kb);
            DeleteObject(kp);

            // 5. Right % / Mute readout
            SelectObject(memDc, smallFont);
            std::wstring valTxt;
            COLORREF valCol;
            if (st.muted && m_draggingSliderCh != static_cast<int>(c)) {
                valTxt = ui.mutedBadge;
                valCol = RGB(248, 113, 113);
            } else {
                valTxt = std::to_wstring(st.volume_pct) + L"%";
                valCol = st.muted ? RGB(148, 163, 184) : (st.volume_pct > 100 ? RGB(251, 191, 36) : RGB(203, 213, 225));
            }
            SetTextColor(memDc, valCol);
            RECT valRc{ trackRight + scale_dpi(hwnd, 4), rowTop, cw - padX, rowBot };
            DrawTextW(memDc, valTxt.c_str(), -1, &valRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(memDc, rowFont);
        }

        // Footer Output & Sync Strip
        const int footerTop = y0 + scale_dpi(hwnd, 99);
        const int footerBot = y0 + mixH - 1;
        RECT fDiv{ padX, footerTop, cw - padX, footerTop + 1 };
        HBRUSH fDivBr = CreateSolidBrush(RGB(30, 37, 50));
        FillRect(memDc, &fDiv, fDivBr);
        DeleteObject(fDivBr);

        SelectObject(memDc, smallFont);
        const int pillH = scale_dpi(hwnd, 22);
        const int pillY = footerTop + (footerBot - footerTop - pillH) / 2;
        const int pillGap = scale_dpi(hwnd, 5);

        auto measureSmallW = [&](const std::wstring& s) -> int {
            SIZE sz{};
            GetTextExtentPoint32W(memDc, s.c_str(), static_cast<int>(s.size()), &sz);
            return sz.cx;
        };

        auto drawPillBtn = [&](UINT cmdId, int x, int w, const std::wstring& label, bool active) {
            RECT r{ x, pillY, x + w, pillY + pillH };
            m_mixerBtns.push_back(ToolbarBtn{ cmdId, r, label, active, false, false });
            const bool hov = (m_hoveredCmd == cmdId);
            const bool prs = (m_pressedCmd == cmdId);
            COLORREF fc = active
                ? (prs ? RGB(15, 42, 68) : (hov ? RGB(23, 62, 97) : RGB(19, 52, 83)))
                : (prs ? RGB(42, 52, 70) : (hov ? RGB(36, 45, 62) : RGB(24, 30, 42)));
            COLORREF bc = active ? RGB(56, 189, 248) : (hov ? RGB(71, 85, 105) : RGB(44, 54, 72));
            COLORREF tc = active ? RGB(125, 211, 252) : RGB(203, 213, 225);
            HBRUSH b = CreateSolidBrush(fc);
            HPEN p = CreatePen(PS_SOLID, 1, bc);
            HGDIOBJ ob = SelectObject(memDc, b);
            HGDIOBJ op = SelectObject(memDc, p);
            RoundRect(memDc, r.left, r.top, r.right, r.bottom, rad, rad);
            SelectObject(memDc, ob);
            SelectObject(memDc, op);
            DeleteObject(b);
            DeleteObject(p);
            SetTextColor(memDc, tc);
            DrawTextW(memDc, label.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        };

        // Right-aligned Hide Preview pill
        const std::wstring hideLbl = ui.hidePreview;
        const int hideW = measureSmallW(hideLbl) + scale_dpi(hwnd, 16);
        const int hideX = cw - padX - hideW;
        drawPillBtn(IDM_XRVIEW_HIDE_TRAY, hideX, hideW, hideLbl, false);

        // Left status indicator + master mini-meter
        int curX = padX;
        const int sDotSz = std::max(5, scale_dpi(hwnd, 6));
        const int sDotY = pillY + (pillH - sDotSz) / 2;
        const bool outOk = (snap.vcam_active || snap.broadcast_mic_ready);
        COLORREF sDotCol = outOk ? RGB(52, 211, 153) : RGB(100, 116, 139);
        HBRUSH sdb = CreateSolidBrush(sDotCol);
        HPEN sdp = CreatePen(PS_SOLID, 1, sDotCol);
        HGDIOBJ ob = SelectObject(memDc, sdb);
        HGDIOBJ op = SelectObject(memDc, sdp);
        Ellipse(memDc, curX, sDotY, curX + sDotSz, sDotY + sDotSz);
        SelectObject(memDc, ob);
        SelectObject(memDc, op);
        DeleteObject(sdb);
        DeleteObject(sdp);
        curX += sDotSz + scale_dpi(hwnd, 5);

        std::wstring outStatus = std::wstring(snap.vcam_active ? ui.vcamOn : ui.vcamOff)
                               + L" \u00B7 "
                               + (snap.broadcast_mic_ready ? ui.bmicOn : ui.bmicOff);
        const int stW = measureSmallW(outStatus);
        SetTextColor(memDc, outOk ? RGB(148, 163, 184) : RGB(100, 116, 139));
        RECT stRc{ curX, pillY, curX + stW + 2, pillY + pillH };
        DrawTextW(memDc, outStatus.c_str(), -1, &stRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        curX += stW + scale_dpi(hwnd, 8);

        // Master output mini-meter
        const int mmW = scale_dpi(hwnd, 36);
        const int mmH = std::max(4, scale_dpi(hwnd, 5));
        const int mmY = pillY + (pillH - mmH) / 2;
        if (curX + mmW < hideX - scale_dpi(hwnd, 180)) {
            RECT mmBg{ curX, mmY, curX + mmW, mmY + mmH };
            HBRUSH mmBr = CreateSolidBrush(RGB(26, 33, 46));
            FillRect(memDc, &mmBg, mmBr);
            DeleteObject(mmBr);
            const int lit = static_cast<int>(std::lround(std::clamp(snap.audio.master_meter, 0.0f, 1.0f) * static_cast<float>(mmW)));
            if (lit > 0) {
                RECT mmF{ curX, mmY, curX + lit, mmY + mmH };
                HBRUSH mmFb = CreateSolidBrush(snap.audio.master_meter >= 0.94f ? RGB(239, 68, 68)
                                               : (snap.audio.master_meter >= 0.76f ? RGB(245, 158, 11) : RGB(52, 211, 153)));
                FillRect(memDc, &mmF, mmFb);
                DeleteObject(mmFb);
            }
            curX += mmW + scale_dpi(hwnd, 10);
        }

        // Compact output/sync pills
        const std::wstring spoutLbl = L"Spout2";
        const int spoutW = measureSmallW(spoutLbl) + scale_dpi(hwnd, 14);
        if (curX + spoutW < hideX - pillGap) {
            drawPillBtn(IDM_MIX_SPOUT, curX, spoutW, spoutLbl, snap.spout_active);
            curX += spoutW + pillGap;
        }
        const std::wstring pcMonLbl = ui.pcMonitor;
        const int pcMonW = measureSmallW(pcMonLbl) + scale_dpi(hwnd, 14);
        if (curX + pcMonW < hideX - pillGap) {
            drawPillBtn(IDM_MIX_PCMON, curX, pcMonW, pcMonLbl, snap.pc_monitor_active);
            curX += pcMonW + pillGap + scale_dpi(hwnd, 4);
        }

        const int stepW = scale_dpi(hwnd, 20);
        wchar_t offBuf[32]{};
        std::swprintf(offBuf, 32, ui.syncFmt, snap.audio.av_offset_ms);
        const std::wstring offLbl(offBuf);
        const int offW = measureSmallW(offLbl) + scale_dpi(hwnd, 12);
        if (curX + stepW + offW + stepW + 4 < hideX - pillGap) {
            drawPillBtn(IDM_MIX_AV_MINUS, curX, stepW, L"-", false);
            curX += stepW + 2;
            drawPillBtn(IDM_MIX_AV_RESET, curX, offW, offLbl, false);
            curX += offW + 2;
            drawPillBtn(IDM_MIX_AV_PLUS, curX, stepW, L"+", false);
        }

        SelectObject(memDc, oldFont);
        DeleteObject(rowFont);
        DeleteObject(smallFont);
    }

    void on_paint_toolbar(HWND hwnd) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        const int cw = std::max<int>(1, rc.right - rc.left);
        const int barH = current_toolbar_bar_height(hwnd);
        const int mixH = current_mixer_drawer_height(hwnd);
        const int totalH = barH + mixH;
        if (totalH <= 0) {
            EndPaint(hwnd, &ps);
            return;
        }

        MixerUiSnapshot mixSnap{};
        if (m_broadcastCbs.queryMixerState) {
            mixSnap = m_broadcastCbs.queryMixerState();
        }
        rebuild_toolbar_buttons(hwnd, cw, barH);

        HDC memDc = CreateCompatibleDC(hdc);
        HBITMAP memBmp = CreateCompatibleBitmap(hdc, cw, totalH);
        HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(memDc, memBmp));

        // Background + bottom divider line for top toolbar strip
        RECT bgRc{ 0, 0, cw, barH };
        HBRUSH bgBrush = CreateSolidBrush(RGB(20, 24, 33));
        FillRect(memDc, &bgRc, bgBrush);
        DeleteObject(bgBrush);

        RECT lineRc{ 0, barH - 1, cw, barH };
        HBRUSH lineBrush = CreateSolidBrush(RGB(40, 48, 64));
        FillRect(memDc, &lineRc, lineBrush);
        DeleteObject(lineBrush);

        const std::string lang = ui_language();
        const XrViewUiStrings& ui = get_xr_view_ui_strings(lang);
        const wchar_t* fontFace = pick_xr_view_gdi_font(lang);
        HFONT btnFont = CreateFontW(-scale_dpi(hwnd, 12), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                    CLEARTYPE_QUALITY, DEFAULT_PITCH,
                                    fontFace);
        HFONT oldFont = static_cast<HFONT>(SelectObject(memDc, btnFont));
        SetBkMode(memDc, TRANSPARENT);

        const int rad = scale_dpi(hwnd, 6);
        const int innerPad = scale_dpi(hwnd, 10);

        // Draw buttons
        for (const auto& b : m_toolbarBtns) {
            const bool hovered = (b.cmdId == m_hoveredCmd);
            const bool pressed = (b.cmdId == m_pressedCmd);

            COLORREF fillCol = RGB(30, 36, 48);
            COLORREF borderCol = RGB(48, 57, 74);
            COLORREF textCol = RGB(226, 232, 240);

            if (b.isRecordBtn && b.isActive) {
                fillCol = pressed ? RGB(153, 27, 27) : (hovered ? RGB(185, 28, 28) : RGB(220, 38, 38));
                borderCol = RGB(248, 113, 113);
                textCol = RGB(255, 255, 255);
            } else if (b.isActive) {
                fillCol = pressed ? RGB(15, 42, 68) : (hovered ? RGB(23, 62, 97) : RGB(19, 52, 83));
                borderCol = RGB(56, 189, 248);
                textCol = RGB(125, 211, 252);
            } else if (pressed) {
                fillCol = RGB(45, 55, 72);
                borderCol = RGB(82, 96, 120);
            } else if (hovered) {
                fillCol = RGB(39, 47, 62);
                borderCol = RGB(71, 85, 105);
            }

            HBRUSH bBrush = CreateSolidBrush(fillCol);
            HPEN bPen = CreatePen(PS_SOLID, 1, borderCol);
            HGDIOBJ oldBrush = SelectObject(memDc, bBrush);
            HGDIOBJ oldPen = SelectObject(memDc, bPen);
            RoundRect(memDc, b.rc.left, b.rc.top, b.rc.right, b.rc.bottom, rad, rad);
            SelectObject(memDc, oldBrush);
            SelectObject(memDc, oldPen);
            DeleteObject(bBrush);
            DeleteObject(bPen);

            int textLeft = b.rc.left + innerPad;
            if (b.isRecordBtn) {
                const int iconSz = scale_dpi(hwnd, 8);
                const int iconX = b.rc.left + innerPad;
                const int iconY = (b.rc.top + b.rc.bottom - iconSz) / 2;
                if (b.isActive) {
                    RECT sqRc{ iconX, iconY, iconX + iconSz, iconY + iconSz };
                    HBRUSH wBrush = CreateSolidBrush(RGB(255, 255, 255));
                    FillRect(memDc, &sqRc, wBrush);
                    DeleteObject(wBrush);
                } else {
                    HBRUSH rBrush = CreateSolidBrush(RGB(239, 68, 68));
                    HPEN rPen = CreatePen(PS_SOLID, 1, RGB(239, 68, 68));
                    HGDIOBJ ob = SelectObject(memDc, rBrush);
                    HGDIOBJ op = SelectObject(memDc, rPen);
                    Ellipse(memDc, iconX, iconY, iconX + iconSz, iconY + iconSz);
                    SelectObject(memDc, ob);
                    SelectObject(memDc, op);
                    DeleteObject(rBrush);
                    DeleteObject(rPen);
                }
                textLeft += scale_dpi(hwnd, 14);
            } else if (b.isMixerBtn) {
                const int eqBaseY = b.rc.bottom - scale_dpi(hwnd, 7);
                const int maxEqH = scale_dpi(hwnd, 12);
                const int barW = std::max(2, scale_dpi(hwnd, 2));
                const int barGap = std::max(1, scale_dpi(hwnd, 2));
                const int startX = b.rc.left + innerPad;
                for (size_t i = 0; i < 3; ++i) {
                    const float m = mixSnap.audio.ch[i].muted ? 0.0f : std::clamp(mixSnap.audio.ch[i].meter, 0.0f, 1.0f);
                    const int bh = std::max(scale_dpi(hwnd, 3), static_cast<int>(std::lround(m * static_cast<float>(maxEqH))));
                    const int bx = startX + static_cast<int>(i) * (barW + barGap);
                    RECT eqRc{ bx, eqBaseY - bh, bx + barW, eqBaseY };
                    COLORREF ec = (m > 0.05f) ? RGB(52, 211, 153) : (b.isActive ? RGB(125, 211, 252) : RGB(148, 163, 184));
                    HBRUSH eb = CreateSolidBrush(ec);
                    FillRect(memDc, &eqRc, eb);
                    DeleteObject(eb);
                }
                textLeft += scale_dpi(hwnd, 14);
            }

            SetTextColor(memDc, textCol);
            RECT txtRc{ textLeft, b.rc.top, b.rc.right - scale_dpi(hwnd, 4), b.rc.bottom };
            DrawTextW(memDc, b.label.c_str(), -1, &txtRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }

        // Subtle vertical divider between recording & window controls
        if (m_toolbarDividerX > 0) {
            const int divTop = scale_dpi(hwnd, 9);
            const int divBot = barH - scale_dpi(hwnd, 9);
            RECT dRc{ m_toolbarDividerX, divTop, m_toolbarDividerX + 1, divBot };
            HBRUSH dBrush = CreateSolidBrush(RGB(48, 57, 74));
            FillRect(memDc, &dRc, dBrush);
            DeleteObject(dBrush);
        }

        // Right-aligned live status or transient saved confirmation
        int minRightX = scale_dpi(hwnd, 12);
        if (!m_toolbarBtns.empty()) {
            minRightX = m_toolbarBtns.back().rc.right + scale_dpi(hwnd, 12);
        }
        const int maxRightX = cw - scale_dpi(hwnd, 12);
        if (maxRightX > minRightX + scale_dpi(hwnd, 40)) {
            std::wstring statusTxt;
            COLORREF statusCol = RGB(148, 163, 184);
            std::wstring customBanner;
            {
                std::lock_guard<std::mutex> lk(m_bannerMtx);
                if (!m_customBannerW.empty() && std::chrono::steady_clock::now() < m_customBannerUntil) {
                    customBanner = m_customBannerW;
                }
            }
            const bool bannerActive = (!m_savedBannerPathW.empty() &&
                std::chrono::steady_clock::now() < m_savedBannerUntil);
            if (!customBanner.empty()) {
                statusTxt = customBanner;
                statusCol = RGB(52, 211, 153);
            } else if (bannerActive) {
                const std::wstring fname = extract_filename_w(m_savedBannerPathW);
                statusTxt = std::wstring(ui.savedPrefix) + fname;
                statusCol = RGB(52, 211, 153);
            } else {
                uint32_t w = 0, h = 0, fps = 0;
                {
                    std::lock_guard<std::mutex> lk(m_frameMtx);
                    w = m_titleW;
                    h = m_titleH;
                    fps = m_titleFps;
                }
                if (w > 0 && h > 0) {
                    statusTxt = std::to_wstring(w) + L"\u00D7" + std::to_wstring(h);
                    if (fps > 0) {
                        statusTxt += L" \u00B7 " + std::to_wstring(fps) + L" fps";
                    }
                }
            }
            if (!statusTxt.empty()) {
                SetTextColor(memDc, statusCol);
                RECT sRc{ minRightX, 0, maxRightX, barH };
                DrawTextW(memDc, statusTxt.c_str(), -1, &sRc,
                          DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            }
        }

        SelectObject(memDc, oldFont);
        DeleteObject(btnFont);

        if (mixH > 0) {
            draw_mixer_drawer(hwnd, memDc, cw, barH, mixH, mixSnap);
        }

        BitBlt(hdc, 0, 0, cw, totalH, memDc, 0, 0, SRCCOPY);
        SelectObject(memDc, oldBmp);
        DeleteObject(memBmp);
        DeleteDC(memDc);

        EndPaint(hwnd, &ps);
    }

    static void compute_letterbox_rect(int cw, int ch, uint32_t fw, uint32_t fh,
                                       int& dx, int& dy, int& dw, int& dh) {
        const double sx = static_cast<double>(cw) / static_cast<double>(fw);
        const double sy = static_cast<double>(ch) / static_cast<double>(fh);
        const double scale = std::min(sx, sy);
        dw = std::max<int>(1, static_cast<int>(fw * scale));
        dh = std::max<int>(1, static_cast<int>(fh * scale));
        dx = (cw - dw) / 2;
        dy = (ch - dh) / 2;
    }

    bool ensure_video_processor(uint32_t inW, uint32_t inH, int cw, int ch) {
        const UINT needOutW = std::max<UINT>(static_cast<UINT>(cw), 1920u);
        const UINT needOutH = std::max<UINT>(static_cast<UINT>(ch), 1200u);
        if (m_videoEnum && m_videoProc &&
            inW == m_vpInW && inH == m_vpInH &&
            static_cast<UINT>(cw) <= m_vpOutW && static_cast<UINT>(ch) <= m_vpOutH) {
            return true;
        }
        m_outputView = nullptr;
        m_inputView = nullptr;
        m_videoProc = nullptr;
        m_videoEnum = nullptr;

        D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{};
        cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        cd.InputWidth = inW;
        cd.InputHeight = inH;
        cd.OutputWidth = needOutW;
        cd.OutputHeight = needOutH;
        cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        if (FAILED(m_videoDev->CreateVideoProcessorEnumerator(&cd, m_videoEnum.put())) || !m_videoEnum ||
            FAILED(m_videoDev->CreateVideoProcessor(m_videoEnum.get(), 0, m_videoProc.put())) || !m_videoProc) {
            m_vpInW = 0;
            m_vpInH = 0;
            m_vpOutW = 0;
            m_vpOutH = 0;
            return false;
        }
        m_vpInW = inW;
        m_vpInH = inH;
        m_vpOutW = needOutW;
        m_vpOutH = needOutH;
        return true;
    }

    bool ensure_input_texture(uint32_t fw, uint32_t fh) {
        const bool wantNv12 = m_useNv12Gpu;
        if (m_srcTex && m_inputView && fw == m_srcTexW && fh == m_srcTexH && m_srcTexIsNv12 == wantNv12) {
            return true;
        }
        m_inputView = nullptr;
        m_srcTex = nullptr;

        if (wantNv12) {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = fw;
            td.Height = fh;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_NV12;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = 0;

            HRESULT hr = m_d3dDev->CreateTexture2D(&td, nullptr, m_srcTex.put());
            if (FAILED(hr) || !m_srcTex) {
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                hr = m_d3dDev->CreateTexture2D(&td, nullptr, m_srcTex.put());
            }
            if (SUCCEEDED(hr) && m_srcTex) {
                D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd{};
                ivd.FourCC = 0;
                ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
                ivd.Texture2D.MipSlice = 0;
                ivd.Texture2D.ArraySlice = 0;
                if (SUCCEEDED(m_videoDev->CreateVideoProcessorInputView(
                        m_srcTex.get(), m_videoEnum.get(), &ivd, m_inputView.put())) && m_inputView) {
                    m_srcTexW = fw;
                    m_srcTexH = fh;
                    m_srcTexIsNv12 = true;
                    return true;
                }
            }
            DESK2XR_LOG_WARN("[xr_view] NV12 D3D11 VP input unsupported; falling back to D3D11 BGRA texture");
            m_useNv12Gpu = false;
            m_inputView = nullptr;
            m_srcTex = nullptr;
        }

        D3D11_TEXTURE2D_DESC td{};
        td.Width = fw;
        td.Height = fh;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(m_d3dDev->CreateTexture2D(&td, nullptr, m_srcTex.put())) || !m_srcTex) {
            return false;
        }
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd{};
        ivd.FourCC = 0;
        ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        ivd.Texture2D.MipSlice = 0;
        ivd.Texture2D.ArraySlice = 0;
        if (FAILED(m_videoDev->CreateVideoProcessorInputView(
                m_srcTex.get(), m_videoEnum.get(), &ivd, m_inputView.put())) || !m_inputView) {
            m_srcTex = nullptr;
            return false;
        }
        m_srcTexW = fw;
        m_srcTexH = fh;
        m_srcTexIsNv12 = false;
        return true;
    }

    void init_d3d11(HWND hwnd) {
        release_d3d11();
        if (!hwnd) return;
        RECT rc{};
        GetClientRect(hwnd, &rc);
        const int cw = std::max<int>(1, rc.right - rc.left);
        const int ch = std::max<int>(1, rc.bottom - rc.top);

        static constexpr D3D_FEATURE_LEVEL kLevels[] = {
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_0
        };
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
        HRESULT hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
            kLevels, ARRAYSIZE(kLevels), D3D11_SDK_VERSION,
            m_d3dDev.put(), nullptr, m_d3dCtx.put()
        );
        if (FAILED(hr) || !m_d3dDev || !m_d3dCtx) {
            release_d3d11();
            return;
        }

        winrt::com_ptr<IDXGIDevice> dxgiDev;
        winrt::com_ptr<IDXGIAdapter> adapter;
        winrt::com_ptr<IDXGIFactory2> factory;
        if (FAILED(m_d3dDev->QueryInterface(IID_PPV_ARGS(dxgiDev.put()))) || !dxgiDev ||
            FAILED(dxgiDev->GetAdapter(adapter.put())) || !adapter ||
            FAILED(adapter->GetParent(IID_PPV_ARGS(factory.put()))) || !factory) {
            release_d3d11();
            return;
        }

        DXGI_SWAP_CHAIN_DESC1 scd{};
        scd.Width = static_cast<UINT>(cw);
        scd.Height = static_cast<UINT>(ch);
        scd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        scd.SampleDesc.Count = 1;
        scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scd.BufferCount = 2;
        scd.Scaling = DXGI_SCALING_STRETCH;
        scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        scd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

        if (FAILED(factory->CreateSwapChainForHwnd(m_d3dDev.get(), hwnd, &scd, nullptr, nullptr, m_swapChain.put())) ||
            !m_swapChain) {
            release_d3d11();
            return;
        }
        factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
        m_scW = cw;
        m_scH = ch;

        if (FAILED(m_d3dDev->QueryInterface(IID_PPV_ARGS(m_videoDev.put()))) || !m_videoDev ||
            FAILED(m_d3dCtx->QueryInterface(IID_PPV_ARGS(m_videoCtx.put()))) || !m_videoCtx) {
            release_d3d11();
            return;
        }

        m_useNv12Gpu = true;
        if (!ensure_video_processor(1920u, 1200u, cw, ch)) {
            release_d3d11();
            return;
        }
        m_d3dReady = true;
    }

    void on_resize_d3d11(int cw, int ch) {
        if (!m_d3dReady || !m_swapChain || cw <= 0 || ch <= 0) return;
        if (cw == m_scW && ch == m_scH) return;
        m_outputView = nullptr;
        if (FAILED(m_swapChain->ResizeBuffers(0, static_cast<UINT>(cw), static_cast<UINT>(ch),
                                              DXGI_FORMAT_UNKNOWN, 0))) {
            release_d3d11();
            return;
        }
        m_scW = cw;
        m_scH = ch;
    }

    bool render_d3d11(const Nv12Frame& frame, int cw, int ch) {
        const uint32_t fw = frame.width;
        const uint32_t fh = frame.height;
        if (!m_d3dReady || !m_swapChain || !m_videoDev || !m_videoCtx) {
            return false;
        }
        if (cw <= 0 || ch <= 0 || fw == 0 || fh == 0) return false;
        if (cw != m_scW || ch != m_scH) {
            on_resize_d3d11(cw, ch);
            if (!m_d3dReady) return false;
        }
        if (!ensure_video_processor(fw, fh, cw, ch)) {
            release_d3d11();
            return false;
        }
        if (!m_outputView) {
            winrt::com_ptr<ID3D11Texture2D> backBuf;
            if (FAILED(m_swapChain->GetBuffer(0, IID_PPV_ARGS(backBuf.put()))) || !backBuf) {
                release_d3d11();
                return false;
            }
            D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd{};
            ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
            ovd.Texture2D.MipSlice = 0;
            if (FAILED(m_videoDev->CreateVideoProcessorOutputView(backBuf.get(), m_videoEnum.get(), &ovd,
                                                                 m_outputView.put())) || !m_outputView) {
                release_d3d11();
                return false;
            }
        }
        if (!ensure_input_texture(fw, fh)) {
            release_d3d11();
            return false;
        }

        if (m_srcTexIsNv12) {
            m_d3dCtx->UpdateSubresource(m_srcTex.get(), 0, nullptr, frame.data.data(), fw, 0);
        } else {
            convert_nv12_to_bgra_bt709(frame.data.data(), fw, fh, m_paintBgraFallback);
            m_d3dCtx->UpdateSubresource(m_srcTex.get(), 0, nullptr, m_paintBgraFallback.data(), fw * 4u, 0);
        }

        winrt::com_ptr<ID3D11VideoContext1> vc1;
        if (SUCCEEDED(m_videoCtx->QueryInterface(IID_PPV_ARGS(vc1.put()))) && vc1) {
            if (m_srcTexIsNv12) {
                vc1->VideoProcessorSetStreamColorSpace1(m_videoProc.get(), 0, DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709);
            } else {
                vc1->VideoProcessorSetStreamColorSpace1(m_videoProc.get(), 0, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
            }
            vc1->VideoProcessorSetOutputColorSpace1(m_videoProc.get(), DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
        }

        int dx = 0, dy = 0, dw = 1, dh = 1;
        compute_letterbox_rect(cw, ch, fw, fh, dx, dy, dw, dh);

        D3D11_VIDEO_COLOR bg{};
        bg.RGBA = { 0.0f, 0.0f, 0.0f, 1.0f };
        m_videoCtx->VideoProcessorSetOutputBackgroundColor(m_videoProc.get(), FALSE, &bg);
        m_videoCtx->VideoProcessorSetStreamFrameFormat(m_videoProc.get(), 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        RECT srcRc{ 0, 0, static_cast<LONG>(fw), static_cast<LONG>(fh) };
        RECT dstRc{ dx, dy, dx + dw, dy + dh };
        RECT outRc{ 0, 0, cw, ch };
        m_videoCtx->VideoProcessorSetStreamSourceRect(m_videoProc.get(), 0, TRUE, &srcRc);
        m_videoCtx->VideoProcessorSetStreamDestRect(m_videoProc.get(), 0, TRUE, &dstRc);
        m_videoCtx->VideoProcessorSetOutputTargetRect(m_videoProc.get(), TRUE, &outRc);

        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable = TRUE;
        stream.pInputSurface = m_inputView.get();
        if (FAILED(m_videoCtx->VideoProcessorBlt(m_videoProc.get(), m_outputView.get(), 0, 1, &stream))) {
            if (m_srcTexIsNv12) {
                m_useNv12Gpu = false;
                m_inputView = nullptr;
                m_srcTex = nullptr;
                return false;
            }
            release_d3d11();
            return false;
        }
        if (FAILED(m_swapChain->Present(0, 0))) {
            release_d3d11();
            return false;
        }
        return true;
    }

    void release_d3d11() {
        m_d3dReady = false;
        m_outputView = nullptr;
        m_inputView = nullptr;
        m_srcTex = nullptr;
        m_srcTexW = 0;
        m_srcTexH = 0;
        m_srcTexIsNv12 = false;
        m_vpInW = 0;
        m_vpInH = 0;
        m_vpOutW = 0;
        m_vpOutH = 0;
        m_scW = 0;
        m_scH = 0;
        m_videoProc = nullptr;
        m_videoEnum = nullptr;
        m_videoCtx = nullptr;
        m_videoDev = nullptr;
        m_swapChain = nullptr;
        m_d3dCtx = nullptr;
        m_d3dDev = nullptr;
    }

    void on_paint_video(HWND hwnd) {
        m_paintQueued.store(false);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        const int cw = std::max<int>(1, rc.right - rc.left);
        const int ch = std::max<int>(1, rc.bottom - rc.top);

        {
            std::lock_guard<std::mutex> lk(m_frameMtx);
            if (m_hasNewFrame) {
                m_paintNv12.width = m_frameNv12.width;
                m_paintNv12.height = m_frameNv12.height;
                m_paintNv12.data.swap(m_frameNv12.data);
                m_hasNewFrame = false;
            }
        }
        const uint32_t fw = m_paintNv12.width;
        const uint32_t fh = m_paintNv12.height;

        if (fw > 0 && fh > 0 && !m_paintNv12.data.empty()) {
            if (!m_d3dReady) {
                init_d3d11(hwnd);
            }
            if (m_d3dReady && render_d3d11(m_paintNv12, cw, ch)) {
                ValidateRect(hwnd, nullptr);
                return;
            }
            if (m_d3dReady && !m_useNv12Gpu && render_d3d11(m_paintNv12, cw, ch)) {
                ValidateRect(hwnd, nullptr);
                return;
            }
        }

        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);

        if (fw == 0 || fh == 0 || m_paintNv12.data.empty()) {
            FillRect(hdc, &rc, reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, RGB(195, 200, 210));
            const std::string lang = ui_language();
            const XrViewUiStrings& ui = get_xr_view_ui_strings(lang);
            HFONT waitFont = CreateFontW(-scale_dpi(hwnd, 15), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                         DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                         CLEARTYPE_QUALITY, DEFAULT_PITCH, pick_xr_view_gdi_font(lang));
            HFONT oldWaitFont = waitFont ? static_cast<HFONT>(SelectObject(hdc, waitFont)) : nullptr;
            RECT txtRc = rc;
            DrawTextW(hdc, ui.waitingStream, -1, &txtRc,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (oldWaitFont) SelectObject(hdc, oldWaitFont);
            if (waitFont) DeleteObject(waitFont);
            EndPaint(hwnd, &ps);
            return;
        }

        convert_nv12_to_bgra_bt709(m_paintNv12.data.data(), fw, fh, m_paintBgraFallback);

        int dx = 0, dy = 0, dw = 1, dh = 1;
        compute_letterbox_rect(cw, ch, fw, fh, dx, dy, dw, dh);

        HBRUSH blackBrush = reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        if (dx > 0) {
            RECT rLeft{ 0, 0, dx, ch };
            RECT rRight{ dx + dw, 0, cw, ch };
            FillRect(hdc, &rLeft, blackBrush);
            FillRect(hdc, &rRight, blackBrush);
        }
        if (dy > 0) {
            RECT rTop{ 0, 0, cw, dy };
            RECT rBottom{ 0, dy + dh, cw, ch };
            FillRect(hdc, &rTop, blackBrush);
            FillRect(hdc, &rBottom, blackBrush);
        }

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = static_cast<LONG>(fw);
        bmi.bmiHeader.biHeight = -static_cast<LONG>(fh);
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        SetStretchBltMode(hdc, HALFTONE);
        SetBrushOrgEx(hdc, 0, 0, nullptr);
        StretchDIBits(
            hdc,
            dx, dy, dw, dh,
            0, 0, static_cast<int>(fw), static_cast<int>(fh),
            m_paintBgraFallback.data(),
            &bmi,
            DIB_RGB_COLORS,
            SRCCOPY
        );

        EndPaint(hwnd, &ps);
    }

    std::function<void()> m_onUserClosed;
    std::function<void()> m_onToggleRecord;
    std::function<RecordState()> m_queryRecordState;
    BroadcastCallbacks m_broadcastCbs;
    std::atomic<bool> m_hiddenByUser{ false };
    std::mutex m_bannerMtx;
    std::wstring m_customBannerW;
    std::chrono::steady_clock::time_point m_customBannerUntil{};
    mutable std::mutex m_langMtx;
    std::string m_uiLang = "en";
    bool m_showWindow = true;
    bool m_initialFullscreen = false;
    bool m_lastTitleHadRec = false;
    bool m_lastToolbarHadSavedBanner = false;
    std::wstring m_lastSeenSavedPathW;
    std::wstring m_savedBannerPathW;
    std::chrono::steady_clock::time_point m_savedBannerUntil{};
    std::vector<ToolbarBtn> m_toolbarBtns;
    std::vector<ToolbarBtn> m_mixerBtns;
    std::array<MixerChannelLayout, kAudioChannelCount> m_mixerCh{};
    bool m_mixerOpen = false;
    int m_draggingSliderCh = -1;
    int m_hoveredSliderCh = -1;
    uint32_t m_mixerBtnPulseTick = 0;
    int m_toolbarDividerX = -1;
    UINT m_hoveredCmd = 0;
    UINT m_pressedCmd = 0;
    bool m_trackingMouseLeave = false;
    std::atomic<bool> m_hasVideoChild{ false };
    std::atomic<size_t> m_toolbarBtnCount{ 0 };
    std::string m_capTag;
    std::atomic<bool> m_excludeCaptureRequested{ false };
    std::atomic<DWORD> m_affinityActive{ 0u };
    std::atomic<bool> m_alwaysOnTop{ false };
    std::atomic<bool> m_isFullscreen{ false };
    WINDOWPLACEMENT m_savedPlacement{};
    LONG_PTR m_savedStyle = 0;
    std::atomic<bool> m_closedByUser{ false };
    std::atomic<bool> m_programmaticClose{ false };
    std::atomic<bool> m_paintQueued{ false };

    bool m_d3dReady = false;
    bool m_useNv12Gpu = true;
    bool m_srcTexIsNv12 = false;
    int m_scW = 0;
    int m_scH = 0;
    uint32_t m_vpInW = 0;
    uint32_t m_vpInH = 0;
    UINT m_vpOutW = 0;
    UINT m_vpOutH = 0;
    uint32_t m_srcTexW = 0;
    uint32_t m_srcTexH = 0;
    winrt::com_ptr<ID3D11Device> m_d3dDev;
    winrt::com_ptr<ID3D11DeviceContext> m_d3dCtx;
    winrt::com_ptr<IDXGISwapChain1> m_swapChain;
    winrt::com_ptr<ID3D11VideoDevice> m_videoDev;
    winrt::com_ptr<ID3D11VideoContext> m_videoCtx;
    winrt::com_ptr<ID3D11VideoProcessorEnumerator> m_videoEnum;
    winrt::com_ptr<ID3D11VideoProcessor> m_videoProc;
    winrt::com_ptr<ID3D11Texture2D> m_srcTex;
    winrt::com_ptr<ID3D11VideoProcessorInputView> m_inputView;
    winrt::com_ptr<ID3D11VideoProcessorOutputView> m_outputView;

    mutable std::mutex m_initMtx;
    std::condition_variable m_initCv;
    bool m_initDone = false;
    bool m_initOk = false;
    HWND m_hwnd = nullptr;
    HWND m_videoHwnd = nullptr;
    std::thread m_uiThread;

    std::mutex m_frameMtx;
    Nv12Frame m_frameNv12;
    Nv12Frame m_paintNv12;
    std::vector<uint8_t> m_paintBgraFallback;
    bool m_hasNewFrame = false;
    uint32_t m_titleW = 0;
    uint32_t m_titleH = 0;
    uint32_t m_titleFps = 0;
    uint32_t m_fpsWindowFrames = 0;
    bool m_hasTitleUpdate = false;
    std::chrono::steady_clock::time_point m_fpsWindowStart{};
};

} // namespace desk2xr
