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
#include <d3d11.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <codecapi.h>
#include <strmif.h>
#include <winrt/base.h>

#include "wire_packets.hpp"
#include "net_http_io.hpp"
#include "text_json_win.hpp"
#include "logger_win.hpp"
#include "uhid_adb_win.hpp"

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
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

inline bool is_valid_xr_view_nonce(const std::string& nonce) {
    if (nonce.size() != 32) return false;
    for (unsigned char c : nonce) {
        bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!ok) return false;
    }
    return true;
}

inline std::string parse_xr_surfaceflinger_display_id(const std::string& sfOut) {
    std::istringstream iss(sfOut);
    std::string line;
    std::string firstId;
    std::string primaryId;
    std::string externalId;

    while (std::getline(iss, line)) {
        size_t pos = line.find("Display ");
        if (pos == std::string::npos) continue;
        size_t digitStart = pos + 8;
        while (digitStart < line.size() && line[digitStart] == ' ') digitStart++;
        size_t digitEnd = digitStart;
        while (digitEnd < line.size() && std::isdigit(static_cast<unsigned char>(line[digitEnd]))) {
            digitEnd++;
        }
        if (digitEnd <= digitStart) continue;
        std::string id = line.substr(digitStart, digitEnd - digitStart);
        if (firstId.empty()) firstId = id;

        std::string lower = ascii_lower_copy(line);
        if (lower.find("hwc display 1") != std::string::npos ||
            lower.find("hdmi") != std::string::npos ||
            lower.find("xreal") != std::string::npos ||
            lower.find("external") != std::string::npos) {
            if (externalId.empty()) externalId = id;
        } else if (lower.find("hwc display 0") != std::string::npos) {
            if (primaryId.empty()) primaryId = id;
        }
    }

    if (!externalId.empty()) return externalId;
    if (!primaryId.empty()) return primaryId;
    return firstId;
}

// Reassembles raw Annex-B H.264 byte chunks into individual Access Units (frame-delimited NAL groups).
// Only NALs bounded by two start codes are consumed from m_buf, so TCP stalls mid-IDR never corrupt m_buf.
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

    // Emits completed accumulated AU safely; if a static frame's trailing slice sits in m_buf
    // long after the encoder stopped sending, peeks a snapshot WITHOUT discarding m_buf bytes.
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
                // first_mb_in_slice == 0 begins with Exp-Golomb bit '1' (MSB 0x80)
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

// Low-latency synchronous Media Foundation H.264 decoder producing top-down BGRA32 frames.
class XrViewH264Decoder {
public:
    ~XrViewH264Decoder() { shutdown(); }

    bool init(uint32_t initialW = 1920u, uint32_t initialH = 1200u) {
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

        MFT_REGISTER_TYPE_INFO inType{ MFMediaType_Video, MFVideoFormat_H264 };
        MFT_REGISTER_TYPE_INFO outType{ MFMediaType_Video, MFVideoFormat_NV12 };
        IMFActivate** activates = nullptr;
        UINT32 count = 0;
        HRESULT hr = MFTEnumEx(
            MFT_CATEGORY_VIDEO_DECODER,
            MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER,
            &inType,
            &outType,
            &activates,
            &count
        );
        if (FAILED(hr) || count == 0 || !activates) {
            DESK2XR_LOG_WARN("[xr_view] MFTEnumEx found no synchronous H.264 decoder (hr=0x%08X)", static_cast<unsigned>(hr));
            shutdown();
            return false;
        }

        hr = activates[0]->ActivateObject(IID_PPV_ARGS(m_mft.put()));
        for (UINT32 i = 0; i < count; ++i) {
            activates[i]->Release();
        }
        CoTaskMemFree(activates);
        if (FAILED(hr) || !m_mft) {
            DESK2XR_LOG_WARN("[xr_view] ActivateObject H.264 MFT failed (hr=0x%08X)", static_cast<unsigned>(hr));
            shutdown();
            return false;
        }

        winrt::com_ptr<IMFAttributes> mftAttrs;
        if (SUCCEEDED(m_mft->GetAttributes(mftAttrs.put())) && mftAttrs) {
            mftAttrs->SetUINT32(CODECAPI_AVLowLatencyMode, 1u);
        }
        winrt::com_ptr<ICodecAPI> codecApi;
        if (SUCCEEDED(m_mft->QueryInterface(IID_PPV_ARGS(codecApi.put()))) && codecApi) {
            VARIANT v{};
            VariantInit(&v);
            v.vt = VT_BOOL;
            v.boolVal = VARIANT_TRUE;
            codecApi->SetValue(&CODECAPI_AVLowLatencyMode, &v);
            VariantClear(&v);
        }

        winrt::com_ptr<IMFMediaType> inMt;
        if (FAILED(MFCreateMediaType(inMt.put()))) {
            shutdown();
            return false;
        }
        inMt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        inMt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        inMt->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize(inMt.get(), MF_MT_FRAME_SIZE, std::max(64u, initialW), std::max(64u, initialH));
        hr = m_mft->SetInputType(0, inMt.get(), 0);
        if (FAILED(hr)) {
            DESK2XR_LOG_WARN("[xr_view] MFT SetInputType H264 failed (hr=0x%08X)", static_cast<unsigned>(hr));
            shutdown();
            return false;
        }

        if (!select_nv12_output_type()) {
            DESK2XR_LOG_WARN("[xr_view] MFT failed to select NV12 output type");
            shutdown();
            return false;
        }

        m_mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        m_mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        m_initialized = true;
        return true;
    }

    void shutdown() {
        if (m_mft) {
            m_mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
            m_mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        }
        m_outBuf = nullptr;
        m_outSample = nullptr;
        m_mft = nullptr;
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
        drain_output(std::forward<OnFrameFn>(onFrame));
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
                                m_cropX = ox;
                                m_cropY = oy;
                                m_cropW = static_cast<uint32_t>(area.Area.cx);
                                m_cropH = static_cast<uint32_t>(area.Area.cy);
                            }
                        }
                    }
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
                convert_nv12_sample_and_emit(outSamp, std::forward<OnFrameFn>(onFrame));
            }
            if (odb.pEvents) odb.pEvents->Release();
            if (mftProvides && odb.pSample) odb.pSample->Release();
        }
    }

    template <typename OnFrameFn>
    void convert_nv12_sample_and_emit(IMFSample* sample, OnFrameFn&& onFrame) {
        if (!sample || m_cropW == 0 || m_cropH == 0 || m_frameW == 0 || m_frameH == 0) return;

        winrt::com_ptr<IMFMediaBuffer> buf;
        if (FAILED(sample->ConvertToContiguousBuffer(buf.put())) || !buf) return;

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

        m_bgraScratch.resize(static_cast<size_t>(m_cropW) * m_cropH * 4u);
        for (uint32_t row = 0; row < m_cropH; ++row) {
            const uint32_t sy = m_cropY + row;
            const uint8_t* yRow = yBase + static_cast<size_t>(sy) * static_cast<size_t>(pitch);
            const uint8_t* uvRow = uvBase + static_cast<size_t>(sy >> 1u) * static_cast<size_t>(pitch);
            uint8_t* dstRow = m_bgraScratch.data() + static_cast<size_t>(row) * m_cropW * 4u;

            for (uint32_t col = 0; col < m_cropW; ++col) {
                const uint32_t sx = m_cropX + col;
                const uint32_t uvOff = (sx & ~1u);
                int y = static_cast<int>(yRow[sx]) - 16;
                if (y < 0) y = 0;
                const int u = static_cast<int>(uvRow[uvOff]) - 128;
                const int v = static_cast<int>(uvRow[uvOff + 1u]) - 128;
                const int c = 298 * y;
                const int r = std::clamp((c + 459 * v + 128) >> 8, 0, 255);
                const int g = std::clamp((c - 55 * u - 136 * v + 128) >> 8, 0, 255);
                const int b = std::clamp((c + 541 * u + 128) >> 8, 0, 255);
                uint8_t* px = dstRow + static_cast<size_t>(col) * 4u;
                px[0] = static_cast<uint8_t>(b);
                px[1] = static_cast<uint8_t>(g);
                px[2] = static_cast<uint8_t>(r);
                px[3] = 255u;
            }
        }

        if (locked2d) {
            buf2d->Unlock2D();
        } else {
            buf->Unlock();
        }

        onFrame(m_bgraScratch, m_cropW, m_cropH);
    }

    bool m_comOwned = false;
    bool m_mfStarted = false;
    bool m_initialized = false;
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
    std::vector<uint8_t> m_bgraScratch;
};

inline std::wstring format_xr_view_window_title(
    const std::string& capTag,
    uint32_t w,
    uint32_t h,
    uint32_t fps
) {
    std::wstring base = L"Desk2XR - AURA Home Space";
    if (w == 0 || h == 0) return base;

    std::string low = ascii_lower_copy(capTag);
    std::wstring modeLabel;
    if (low == "single_app") {
        modeLabel = L"Single App";
    } else if (low == "full_mr_os" || low == "full_mr_adb") {
        modeLabel = L"3D MR";
    }

    std::wstring out = base + L"  [";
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

// Dedicated resizable Win32 preview window (visible to XR virtual displays, OBS, and screen sharing).
class XrViewWindow {
public:
    static constexpr DWORD kWdaNone = 0x00000000u;

    ~XrViewWindow() { stop(); }

    bool start(std::function<void()> onUserClosed, bool showWindow = true, const std::string& capTag = "") {
        stop();
        m_closedByUser.store(false);
        m_programmaticClose.store(false);
        m_paintQueued.store(false);
        m_affinityActive.store(0u);
        m_alwaysOnTop.store(false);
        m_isFullscreen.store(false);
        m_onUserClosed = std::move(onUserClosed);
        m_showWindow = showWindow;
        m_capTag = capTag;

        {
            std::lock_guard<std::mutex> lk(m_frameMtx);
            m_frameW = 0;
            m_frameH = 0;
            m_paintW = 0;
            m_paintH = 0;
            m_hasNewFrame = false;
            m_frameBgra.clear();
            m_paintBgra.clear();
            m_titleW = 0;
            m_titleH = 0;
            m_titleFps = 0;
            m_fpsWindowFrames = 0;
            m_hasTitleUpdate = false;
            m_fpsWindowStart = std::chrono::steady_clock::now();
        }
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
            m_hwnd = nullptr;
        }
    }

    // Swaps frame data without duplicating the 9MB BGRA buffer under lock.
    void present_frame(std::vector<uint8_t>& bgra, uint32_t w, uint32_t h) {
        if (w == 0 || h == 0 || bgra.size() < static_cast<size_t>(w) * h * 4u) return;
        bool postTitleUpdate = false;
        {
            std::lock_guard<std::mutex> lk(m_frameMtx);
            m_frameW = w;
            m_frameH = h;
            m_frameBgra.swap(bgra);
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
        {
            std::lock_guard<std::mutex> lk(m_initMtx);
            hwnd = m_hwnd;
        }
        if (hwnd && IsWindow(hwnd)) {
            if (postTitleUpdate) {
                PostMessageW(hwnd, WM_APP_UPDATE_TITLE, 0, 0);
            }
            if (!m_paintQueued.exchange(true)) {
                InvalidateRect(hwnd, nullptr, FALSE);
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

private:
    static constexpr UINT WM_APP_CLOSE_SELF   = WM_APP + 10;
    static constexpr UINT WM_APP_UPDATE_TITLE = WM_APP + 11;
    static constexpr UINT IDM_XRVIEW_FULLSCREEN = 41001;
    static constexpr UINT IDM_XRVIEW_TOPMOST    = 41002;
    static constexpr const wchar_t* kWindowClassName = L"Desk2XR_XrViewWindowClass";

    static void register_class_once(HINSTANCE hInst) {
        static std::once_flag flag;
        std::call_once(flag, [hInst]() {
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
            wc.lpfnWndProc = &XrViewWindow::wnd_proc;
            wc.hInstance = hInst;
            wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
            wc.hbrBackground = reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
            wc.lpszClassName = kWindowClassName;
            RegisterClassExW(&wc);
        });
    }

    void ui_thread_main() {
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        register_class_once(hInst);

        RECT wr{ 0, 0, 1280, 800 };
        DWORD style = WS_OVERLAPPEDWINDOW;
        AdjustWindowRectEx(&wr, style, FALSE, 0);

        HWND hwnd = CreateWindowExW(
            0,
            kWindowClassName,
            L"Desk2XR - AURA Home Space",
            style,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            wr.right - wr.left,
            wr.bottom - wr.top,
            nullptr,
            nullptr,
            hInst,
            this
        );

        {
            std::lock_guard<std::mutex> lk(m_initMtx);
            m_hwnd = hwnd;
            m_initOk = (hwnd != nullptr);
            m_initDone = true;
        }
        if (!hwnd) {
            m_initCv.notify_all();
            return;
        }

        BOOL darkMode = TRUE;
        DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkMode, sizeof(darkMode));
        DWORD actualAffinity = kWdaNone;
        if (GetWindowDisplayAffinity(hwnd, &actualAffinity)) {
            m_affinityActive.store(actualAffinity);
        } else {
            m_affinityActive.store(kWdaNone);
        }

        if (m_showWindow) {
            init_d3d11(hwnd);
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            UpdateWindow(hwnd);
        }
        m_initCv.notify_all();

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        release_d3d11();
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
                mmi->ptMinTrackSize.x = 480;
                mmi->ptMinTrackSize.y = 320;
                return 0;
            }
            case WM_SIZE:
                if (wp != SIZE_MINIMIZED) {
                    const int cw = static_cast<int>(LOWORD(lp));
                    const int ch = static_cast<int>(HIWORD(lp));
                    self->on_resize_d3d11(cw, ch);
                }
                return 0;
            case WM_LBUTTONDBLCLK:
                self->toggle_fullscreen(hwnd);
                return 0;
            case WM_KEYDOWN:
                if (wp == VK_F11) {
                    self->toggle_fullscreen(hwnd);
                    return 0;
                }
                if (wp == VK_ESCAPE && self->m_isFullscreen.load()) {
                    self->toggle_fullscreen(hwnd);
                    return 0;
                }
                break;
            case WM_RBUTTONUP: {
                POINT pt{};
                GetCursorPos(&pt);
                if (HMENU pop = CreatePopupMenu()) {
                    AppendMenuW(pop, MF_STRING | (self->m_isFullscreen.load() ? MF_CHECKED : 0),
                                IDM_XRVIEW_FULLSCREEN, L"Full Screen (Double-Click / F11)");
                    AppendMenuW(pop, MF_STRING | (self->m_alwaysOnTop.load() ? MF_CHECKED : 0),
                                IDM_XRVIEW_TOPMOST, L"Always on Top");
                    AppendMenuW(pop, MF_SEPARATOR, 0, nullptr);
                    AppendMenuW(pop, MF_STRING, SC_CLOSE, L"Stop AURA View && Close");
                    SetForegroundWindow(hwnd);
                    UINT cmd = TrackPopupMenu(pop, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
                    DestroyMenu(pop);
                    if (cmd == IDM_XRVIEW_FULLSCREEN) {
                        self->toggle_fullscreen(hwnd);
                    } else if (cmd == IDM_XRVIEW_TOPMOST) {
                        self->toggle_always_on_top(hwnd);
                    } else if (cmd == SC_CLOSE) {
                        PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    }
                }
                return 0;
            }
            case WM_APP_UPDATE_TITLE:
                self->refresh_window_title(hwnd);
                return 0;
            case WM_APP_CLOSE_SELF:
                DestroyWindow(hwnd);
                return 0;
            case WM_CLOSE:
                if (!self->m_programmaticClose.load()) {
                    self->m_closedByUser.store(true);
                    if (self->m_onUserClosed) {
                        self->m_onUserClosed();
                    }
                }
                DestroyWindow(hwnd);
                return 0;
            case WM_DESTROY: {
                self->release_d3d11();
                {
                    std::lock_guard<std::mutex> lk(self->m_initMtx);
                    self->m_hwnd = nullptr;
                }
                PostQuitMessage(0);
                return 0;
            }
            case WM_PAINT:
                self->on_paint(hwnd);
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
                SetWindowLongPtrW(hwnd, GWL_STYLE, (m_savedStyle & ~WS_OVERLAPPEDWINDOW) | WS_POPUP | WS_VISIBLE);
                SetWindowPos(
                    hwnd,
                    m_alwaysOnTop.load() ? HWND_TOPMOST : HWND_NOTOPMOST,
                    mi.rcMonitor.left,
                    mi.rcMonitor.top,
                    mi.rcMonitor.right - mi.rcMonitor.left,
                    mi.rcMonitor.bottom - mi.rcMonitor.top,
                    SWP_FRAMECHANGED | SWP_NOOWNERZORDER
                );
            }
        } else {
            m_isFullscreen.store(false);
            LONG_PTR restoreStyle = (m_savedStyle != 0)
                ? m_savedStyle
                : static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW | WS_VISIBLE);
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
        std::wstring title = format_xr_view_window_title(m_capTag, w, h, fps);
        SetWindowTextW(hwnd, title.c_str());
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

        D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{};
        cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        cd.InputWidth = 1920u;
        cd.InputHeight = 1200u;
        cd.OutputWidth = static_cast<UINT>(cw);
        cd.OutputHeight = static_cast<UINT>(ch);
        cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        if (FAILED(m_videoDev->CreateVideoProcessorEnumerator(&cd, m_videoEnum.put())) || !m_videoEnum ||
            FAILED(m_videoDev->CreateVideoProcessor(m_videoEnum.get(), 0, m_videoProc.put())) || !m_videoProc) {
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

    bool render_d3d11(uint32_t fw, uint32_t fh, int cw, int ch) {
        if (!m_d3dReady || !m_swapChain || !m_videoDev || !m_videoCtx || !m_videoEnum || !m_videoProc) {
            return false;
        }
        if (cw <= 0 || ch <= 0 || fw == 0 || fh == 0) return false;
        if (cw != m_scW || ch != m_scH) {
            on_resize_d3d11(cw, ch);
            if (!m_d3dReady) return false;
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
        if (!m_srcTex || fw != m_srcTexW || fh != m_srcTexH) {
            m_inputView = nullptr;
            m_srcTex = nullptr;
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
                release_d3d11();
                return false;
            }
            D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd{};
            ivd.FourCC = 0;
            ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
            ivd.Texture2D.MipSlice = 0;
            ivd.Texture2D.ArraySlice = 0;
            if (FAILED(m_videoDev->CreateVideoProcessorInputView(m_srcTex.get(), m_videoEnum.get(), &ivd,
                                                                m_inputView.put())) || !m_inputView) {
                release_d3d11();
                return false;
            }
            m_srcTexW = fw;
            m_srcTexH = fh;
        }

        m_d3dCtx->UpdateSubresource(m_srcTex.get(), 0, nullptr, m_paintBgra.data(), fw * 4u, 0);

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

    void on_paint(HWND hwnd) {
        m_paintQueued.store(false);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        const int cw = std::max<int>(1, rc.right - rc.left);
        const int ch = std::max<int>(1, rc.bottom - rc.top);

        {
            std::lock_guard<std::mutex> lk(m_frameMtx);
            if (m_hasNewFrame) {
                m_paintBgra.swap(m_frameBgra);
                m_paintW = m_frameW;
                m_paintH = m_frameH;
                m_hasNewFrame = false;
            }
        }
        const uint32_t fw = m_paintW;
        const uint32_t fh = m_paintH;

        if (fw > 0 && fh > 0 && m_paintBgra.size() >= static_cast<size_t>(fw) * fh * 4u && m_d3dReady) {
            if (render_d3d11(fw, fh, cw, ch)) {
                ValidateRect(hwnd, nullptr);
                return;
            }
        }

        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);

        if (fw == 0 || fh == 0 || m_paintBgra.size() < static_cast<size_t>(fw) * fh * 4u) {
            FillRect(hdc, &rc, reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, RGB(195, 200, 210));
            RECT txtRc = rc;
            DrawTextW(hdc, L"Waiting for AURA Home Space stream...", -1, &txtRc,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            EndPaint(hwnd, &ps);
            return;
        }

        // Aspect-preserving letterbox/pillarbox on #000000 background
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
        bmi.bmiHeader.biHeight = -static_cast<LONG>(fh); // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        SetStretchBltMode(hdc, HALFTONE);
        SetBrushOrgEx(hdc, 0, 0, nullptr);
        StretchDIBits(
            hdc,
            dx, dy, dw, dh,
            0, 0, static_cast<int>(fw), static_cast<int>(fh),
            m_paintBgra.data(),
            &bmi,
            DIB_RGB_COLORS,
            SRCCOPY
        );

        EndPaint(hwnd, &ps);
    }

    std::function<void()> m_onUserClosed;
    bool m_showWindow = true;
    std::string m_capTag;
    std::atomic<DWORD> m_affinityActive{ 0u };
    std::atomic<bool> m_alwaysOnTop{ false };
    std::atomic<bool> m_isFullscreen{ false };
    WINDOWPLACEMENT m_savedPlacement{};
    LONG_PTR m_savedStyle = 0;
    std::atomic<bool> m_closedByUser{ false };
    std::atomic<bool> m_programmaticClose{ false };
    std::atomic<bool> m_paintQueued{ false };

    bool m_d3dReady = false;
    int m_scW = 0;
    int m_scH = 0;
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

    std::mutex m_initMtx;
    std::condition_variable m_initCv;
    bool m_initDone = false;
    bool m_initOk = false;
    HWND m_hwnd = nullptr;
    std::thread m_uiThread;

    std::mutex m_frameMtx;
    uint32_t m_frameW = 0;
    uint32_t m_frameH = 0;
    uint32_t m_paintW = 0;
    uint32_t m_paintH = 0;
    bool m_hasNewFrame = false;
    uint32_t m_titleW = 0;
    uint32_t m_titleH = 0;
    uint32_t m_titleFps = 0;
    uint32_t m_fpsWindowFrames = 0;
    bool m_hasTitleUpdate = false;
    std::chrono::steady_clock::time_point m_fpsWindowStart{};
    std::vector<uint8_t> m_frameBgra;
    std::vector<uint8_t> m_paintBgra;
};

// Manages the single active AURA -> PC reverse stream session. Strictly initiated by paired AURA client.
class XrViewSessionController {
public:
    void stop_all() {
        std::lock_guard<std::mutex> lk(m_ctrlMtx);
        if (m_activeStopFlag) {
            m_activeStopFlag->store(true);
        }
        if (m_activeLeaseSock != INVALID_SOCKET) {
            shutdown(m_activeLeaseSock, SD_BOTH);
        }
        if (m_activeAdbSock != INVALID_SOCKET) {
            shutdown(m_activeAdbSock, SD_BOTH);
        }
    }

    void handle_http_session(
        SOCKET clientSock,
        const std::string& target,
        const std::string& clientIp,
        const std::string& adbPathHint,
        std::atomic<bool>& serverStop
    ) {
        const std::string mode = ascii_lower_copy(get_query_param(target, "mode"));
        const std::string capTag = ascii_lower_copy(get_query_param(target, "cap"));
        const std::string wStr = get_query_param(target, "w");
        const std::string hStr = get_query_param(target, "h");
        const int rawW = wStr.empty() ? 1920 : std::atoi(wStr.c_str());
        const int rawH = hStr.empty() ? 1200 : std::atoi(hStr.c_str());
        const uint32_t width = static_cast<uint32_t>(std::clamp(rawW > 0 ? rawW : 1920, 640, 3840) & ~1);
        const uint32_t height = static_cast<uint32_t>(std::clamp(rawH > 0 ? rawH : 1200, 360, 2400) & ~1);
        const int brRaw = std::atoi(get_query_param(target, "bitrate").c_str());
        const uint32_t bitrate = (brRaw >= 2000000 && brRaw <= 40000000) ? static_cast<uint32_t>(brRaw) : 12000000u;

        if (serverStop.load()) {
            send_http_json(clientSock, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"server_stopping\"}");
            return;
        }

        if (mode == "adb") {
            run_adb_mode(clientSock, target, clientIp, adbPathHint, width, height, bitrate, capTag, serverStop);
            return;
        }
        if (mode == "push") {
            run_push_mode(clientSock, clientIp, width, height, capTag, serverStop);
            return;
        }

        send_http_json(clientSock, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_mode\"}");
    }

private:
    static bool contains_annexb_start_code(const uint8_t* data, size_t len) {
        if (!data || len < 4) return false;
        for (size_t i = 0; i + 3 < len; ++i) {
            if (data[i] == 0x00 && data[i + 1] == 0x00 &&
                (data[i + 2] == 0x01 || (i + 3 < len && data[i + 2] == 0x00 && data[i + 3] == 0x01))) {
                return true;
            }
        }
        return false;
    }

    static bool contains_stop_token(std::string& tail, const char* data, size_t len) {
        tail.append(data, len);
        const bool found = (tail.find("STOP") != std::string::npos);
        if (tail.size() > 3u) {
            tail.erase(0, tail.size() - 3u);
        }
        return found;
    }

    static bool recv_exact_stop_aware(
        SOCKET s,
        void* outBuf,
        size_t len,
        const std::atomic<bool>& stopA,
        const std::atomic<bool>& stopB,
        std::chrono::steady_clock::time_point& lastRx,
        int idleTimeoutMs
    ) {
        char* p = static_cast<char*>(outBuf);
        size_t got = 0;
        while (got < len) {
            if (stopA.load() || stopB.load()) return false;
            if (idleTimeoutMs > 0) {
                const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - lastRx).count();
                if (elapsedMs >= idleTimeoutMs) return false;
            }
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(s, &rfds);
            TIMEVAL tv{ 0, 150000 };
            int rc = select(0, &rfds, nullptr, nullptr, &tv);
            if (rc == 0) continue;
            if (rc < 0) return false;
            int n = recv(s, p + got, static_cast<int>(len - got), 0);
            if (n <= 0) return false;
            lastRx = std::chrono::steady_clock::now();
            got += static_cast<size_t>(n);
        }
        return true;
    }

    static SOCKET try_open_screenrecord(
        const std::string& serial,
        const std::string& dispArg,
        uint32_t width,
        uint32_t height,
        uint32_t bitrate,
        const std::atomic<bool>& serverStop,
        std::vector<uint8_t>& firstChunk
    ) {
        firstChunk.clear();
        std::ostringstream cmd;
        cmd << "screenrecord --output-format=h264 --time-limit 0 --bit-rate " << bitrate
            << " --size " << width << "x" << height;
        if (!dispArg.empty()) {
            cmd << " --display-id " << dispArg;
        }
        cmd << " -";
        SOCKET adbSock = UhidAdbBridge::open_xr_exec_stream(serial, cmd.str(), 3000);
        if (adbSock == INVALID_SOCKET) return INVALID_SOCKET;

        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1800);
        uint8_t tmp[4096];
        while (std::chrono::steady_clock::now() < deadline && !serverStop.load()) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(adbSock, &rfds);
            TIMEVAL tv{ 0, 100000 };
            int rc = select(0, &rfds, nullptr, nullptr, &tv);
            if (rc > 0) {
                int n = recv(adbSock, reinterpret_cast<char*>(tmp), sizeof(tmp), 0);
                if (n <= 0) break;
                firstChunk.insert(firstChunk.end(), tmp, tmp + n);
                if (contains_annexb_start_code(firstChunk.data(), firstChunk.size())) {
                    return adbSock;
                }
                if (firstChunk.size() > 65536) break;
            } else if (rc < 0) {
                break;
            }
        }
        closesocket(adbSock);
        return INVALID_SOCKET;
    }

    void run_adb_mode(
        SOCKET clientSock,
        const std::string& target,
        const std::string& clientIp,
        const std::string& adbPathHint,
        uint32_t width,
        uint32_t height,
        uint32_t bitrate,
        const std::string& capTag,
        std::atomic<bool>& serverStop
    ) {
        // Validate & establish prerequisites BEFORE touching any currently running session
        const std::string nonce = get_query_param(target, "nonce");
        if (!is_valid_xr_view_nonce(nonce)) {
            send_http_json(clientSock, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid_nonce\"}");
            return;
        }

        XrViewH264Decoder decoder;
        if (!decoder.init(width, height)) {
            send_http_json(clientSock, 409, "Conflict", "{\"ok\":false,\"error\":\"decoder_unavailable\"}");
            return;
        }

        const int adbPort = std::atoi(get_query_param(target, "adb_port").c_str());
        const std::string serial = UhidAdbBridge::resolve_xr_serial_for_client(clientIp, adbPathHint, adbPort);
        if (serial.empty()) {
            DESK2XR_LOG_INFO("[xr_view] adb mode unavailable (no XR ADB serial for %s)", clientIp.c_str());
            send_http_json(clientSock, 409, "Conflict", "{\"ok\":false,\"error\":\"adb_unavailable\"}");
            return;
        }

        const std::string leaseCmd =
            "cat /sdcard/Android/data/com.k_root.desk2xr/files/xr_view_lease_" + nonce + ".txt 2>/dev/null";
        std::string leaseRaw;
        if (!UhidAdbBridge::run_xr_shell_text(serial, leaseCmd, leaseRaw, 2000)) {
            send_http_json(clientSock, 409, "Conflict", "{\"ok\":false,\"error\":\"adb_unavailable\"}");
            return;
        }
        while (!leaseRaw.empty() && (leaseRaw.back() == '\r' || leaseRaw.back() == '\n' || leaseRaw.back() == ' ')) {
            leaseRaw.pop_back();
        }
        if (!constant_time_equals(leaseRaw, nonce)) {
            DESK2XR_LOG_WARN("[xr_view] lease nonce mismatch from %s", clientIp.c_str());
            send_http_json(clientSock, 403, "Forbidden", "{\"ok\":false,\"error\":\"lease_mismatch\"}");
            return;
        }

        std::string sfOut;
        UhidAdbBridge::run_xr_shell_text(serial, "dumpsys SurfaceFlinger --display-id 2>/dev/null", sfOut, 2500);
        std::string activeDispId = parse_xr_surfaceflinger_display_id(sfOut);

        std::vector<uint8_t> initChunk;
        SOCKET adbSock = try_open_screenrecord(serial, activeDispId, width, height, bitrate, serverStop, initChunk);
        if (adbSock == INVALID_SOCKET && !activeDispId.empty()) {
            activeDispId.clear();
            adbSock = try_open_screenrecord(serial, "", width, height, bitrate, serverStop, initChunk);
        }
        if (adbSock == INVALID_SOCKET) {
            DESK2XR_LOG_WARN("[xr_view] screenrecord stream failed to produce H.264 on %s", serial.c_str());
            send_http_json(clientSock, 409, "Conflict", "{\"ok\":false,\"error\":\"capture_unavailable\"}");
            return;
        }

        // Everything verified: preempt any existing viewer session now
        stop_all();
        std::lock_guard<std::mutex> sessionGuard(m_sessionExecMtx);
        if (serverStop.load()) {
            closesocket(adbSock);
            send_http_json(clientSock, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"server_stopping\"}");
            return;
        }

        std::atomic<bool> localStop{ false };
        {
            std::lock_guard<std::mutex> lk(m_ctrlMtx);
            m_activeStopFlag = &localStop;
            m_activeLeaseSock = clientSock;
            m_activeAdbSock = adbSock;
        }

        XrViewWindow window;
        if (!window.start([&]() {
                localStop.store(true);
                std::lock_guard<std::mutex> lk(m_ctrlMtx);
                if (m_activeAdbSock != INVALID_SOCKET) {
                    shutdown(m_activeAdbSock, SD_BOTH);
                }
            }, true, capTag.empty() ? std::string("full_mr_adb") : capTag)) {
            {
                std::lock_guard<std::mutex> lk(m_ctrlMtx);
                m_activeStopFlag = nullptr;
                m_activeLeaseSock = INVALID_SOCKET;
                m_activeAdbSock = INVALID_SOCKET;
            }
            closesocket(adbSock);
            send_http_json(clientSock, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"window_failed\"}");
            return;
        }

        const std::string okHdr =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: application/octet-stream\r\n"
            "Cache-Control: no-cache\r\n"
            "X-Desk2XR-XrView-Mode: adb\r\n\r\n";
        if (!send_all(clientSock, okHdr.data(), okHdr.size())) {
            localStop.store(true);
            window.stop();
            {
                std::lock_guard<std::mutex> lk(m_ctrlMtx);
                m_activeStopFlag = nullptr;
                m_activeLeaseSock = INVALID_SOCKET;
                m_activeAdbSock = INVALID_SOCKET;
            }
            closesocket(adbSock);
            return;
        }

        DESK2XR_LOG_INFO("[xr_view] START adb mode client=%s display=%s %ux%u @ %u bps",
                         clientIp.c_str(), activeDispId.empty() ? "default" : activeDispId.c_str(), width, height, bitrate);

        // Bidirectional heartbeat & PC-stop monitor on AURA's TCP lease socket
        std::thread leaseWatch([&]() {
            char buf[64];
            std::string stopTail;
            auto lastPingSent = std::chrono::steady_clock::now();
            auto lastClientRx = std::chrono::steady_clock::now();
            while (!localStop.load() && !serverStop.load()) {
                fd_set rfds;
                FD_ZERO(&rfds);
                FD_SET(clientSock, &rfds);
                TIMEVAL tv{ 0, 200000 };
                int rc = select(0, &rfds, nullptr, nullptr, &tv);
                const auto now = std::chrono::steady_clock::now();
                if (rc > 0) {
                    int n = recv(clientSock, buf, sizeof(buf), 0);
                    if (n <= 0 || contains_stop_token(stopTail, buf, static_cast<size_t>(n))) {
                        localStop.store(true);
                        break;
                    }
                    lastClientRx = now;
                } else if (rc < 0) {
                    localStop.store(true);
                    break;
                } else if (now - lastClientRx >= std::chrono::milliseconds(3500)) {
                    DESK2XR_LOG_INFO("[xr_view] AURA lease heartbeat timeout -> stopping ADB capture");
                    localStop.store(true);
                    break;
                }
                if (now - lastPingSent >= std::chrono::seconds(1)) {
                    lastPingSent = now;
                    const char hb = 0x01;
                    if (!send_all(clientSock, &hb, 1)) {
                        localStop.store(true);
                        break;
                    }
                }
            }
            std::lock_guard<std::mutex> lk(m_ctrlMtx);
            if (m_activeAdbSock != INVALID_SOCKET) {
                shutdown(m_activeAdbSock, SD_BOTH);
            }
        });

        XrViewAnnexBSplitter splitter;
        uint64_t ptsUs = 0;
        auto onAccessUnit = [&](const uint8_t* au, size_t auLen) {
            ptsUs += 16667ULL;
            decoder.decode_access_unit(au, auLen, ptsUs, [&](std::vector<uint8_t>& bgra, uint32_t w, uint32_t h) {
                window.present_frame(bgra, w, h);
            });
        };

        splitter.push_bytes(initChunk.data(), initChunk.size(), onAccessUnit);
        std::vector<uint8_t> rxBuf(65536);
        auto lastAdbRx = std::chrono::steady_clock::now();

        while (!localStop.load() && !serverStop.load() && !window.is_closed_by_user()) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(adbSock, &rfds);
            TIMEVAL tv{ 0, 15000 };
            int rc = select(0, &rfds, nullptr, nullptr, &tv);
            if (rc == 0) {
                const auto idleMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - lastAdbRx).count();
                splitter.flush_idle(onAccessUnit, idleMs >= 45);
                continue;
            }
            if (rc < 0) break;
            int n = recv(adbSock, reinterpret_cast<char*>(rxBuf.data()), static_cast<int>(rxBuf.size()), 0);
            if (n <= 0) {
                // Re-arm once cleanly if a device build enforces a 180s screenrecord time cap while lease lives
                if (localStop.load() || serverStop.load() || window.is_closed_by_user()) break;
                splitter.flush_idle(onAccessUnit, true);
                splitter.reset();
                closesocket(adbSock);
                adbSock = INVALID_SOCKET;
                {
                    std::lock_guard<std::mutex> lk(m_ctrlMtx);
                    m_activeAdbSock = INVALID_SOCKET;
                }
                std::vector<uint8_t> restartChunk;
                SOCKET nextSock = try_open_screenrecord(serial, activeDispId, width, height, bitrate, serverStop, restartChunk);
                if (nextSock == INVALID_SOCKET || localStop.load() || serverStop.load()) {
                    if (nextSock != INVALID_SOCKET) closesocket(nextSock);
                    break;
                }
                adbSock = nextSock;
                {
                    std::lock_guard<std::mutex> lk(m_ctrlMtx);
                    m_activeAdbSock = adbSock;
                }
                lastAdbRx = std::chrono::steady_clock::now();
                splitter.push_bytes(restartChunk.data(), restartChunk.size(), onAccessUnit);
                continue;
            }
            lastAdbRx = std::chrono::steady_clock::now();
            splitter.push_bytes(rxBuf.data(), static_cast<size_t>(n), onAccessUnit);
        }

        localStop.store(true);
        // Stop UI thread first so onUserClosed never touches closed sockets
        window.stop();

        {
            std::lock_guard<std::mutex> lk(m_ctrlMtx);
            if (m_activeAdbSock != INVALID_SOCKET) {
                shutdown(m_activeAdbSock, SD_BOTH);
            }
        }
        if (leaseWatch.joinable()) leaseWatch.join();

        if (window.is_closed_by_user()) {
            DWORD sndTv = 400u;
            setsockopt(clientSock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&sndTv), sizeof(sndTv));
            const char stopMsg[4] = { 'S', 'T', 'O', 'P' };
            send_all(clientSock, stopMsg, 4);
        }
        shutdown(clientSock, SD_BOTH);

        {
            std::lock_guard<std::mutex> lk(m_ctrlMtx);
            m_activeStopFlag = nullptr;
            m_activeLeaseSock = INVALID_SOCKET;
            m_activeAdbSock = INVALID_SOCKET;
        }
        if (adbSock != INVALID_SOCKET) {
            closesocket(adbSock);
        }
        DESK2XR_LOG_INFO("[xr_view] STOP adb mode client=%s", clientIp.c_str());
    }

    void run_push_mode(
        SOCKET clientSock,
        const std::string& clientIp,
        uint32_t width,
        uint32_t height,
        const std::string& capTag,
        std::atomic<bool>& serverStop
    ) {
        XrViewH264Decoder decoder;
        if (!decoder.init(width, height)) {
            send_http_json(clientSock, 409, "Conflict", "{\"ok\":false,\"error\":\"decoder_unavailable\"}");
            return;
        }

        stop_all();
        std::lock_guard<std::mutex> sessionGuard(m_sessionExecMtx);
        if (serverStop.load()) {
            send_http_json(clientSock, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"server_stopping\"}");
            return;
        }

        std::atomic<bool> localStop{ false };
        {
            std::lock_guard<std::mutex> lk(m_ctrlMtx);
            m_activeStopFlag = &localStop;
            m_activeLeaseSock = clientSock;
            m_activeAdbSock = INVALID_SOCKET;
        }

        XrViewWindow window;
        if (!window.start([&]() {
                localStop.store(true);
                shutdown(clientSock, SD_RECEIVE);
            }, true, capTag)) {
            {
                std::lock_guard<std::mutex> lk(m_ctrlMtx);
                m_activeStopFlag = nullptr;
                m_activeLeaseSock = INVALID_SOCKET;
            }
            send_http_json(clientSock, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"window_failed\"}");
            return;
        }

        const std::string okHdr =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: application/octet-stream\r\n"
            "Cache-Control: no-cache\r\n"
            "X-Desk2XR-XrView-Mode: push\r\n\r\n";
        if (!send_all(clientSock, okHdr.data(), okHdr.size())) {
            localStop.store(true);
            window.stop();
            {
                std::lock_guard<std::mutex> lk(m_ctrlMtx);
                m_activeStopFlag = nullptr;
                m_activeLeaseSock = INVALID_SOCKET;
            }
            return;
        }

        DESK2XR_LOG_INFO("[xr_view] START push mode client=%s %ux%u", clientIp.c_str(), width, height);

        std::vector<uint8_t> payload;
        auto lastRx = std::chrono::steady_clock::now();
        while (!localStop.load() && !serverStop.load() && !window.is_closed_by_user()) {
            KdvHeader hdr{};
            if (!recv_exact_stop_aware(clientSock, &hdr, sizeof(hdr), localStop, serverStop, lastRx, 4500)) break;
            if (hdr.magic != KDV1_MAGIC) {
                DESK2XR_LOG_WARN("[xr_view] invalid KDV1 header magic=0x%08X", hdr.magic);
                break;
            }
            if ((hdr.flags & KDV_FLAG_HOST_SHUTDOWN) != 0 && hdr.payload_len == 0) {
                break;
            }
            if (hdr.payload_len == 0) {
                // Keepalive header from AURA
                continue;
            }
            if (hdr.payload_len > 4u * 1024u * 1024u) {
                DESK2XR_LOG_WARN("[xr_view] oversize KDV1 frame=%u", hdr.payload_len);
                break;
            }
            payload.resize(hdr.payload_len);
            if (!recv_exact_stop_aware(clientSock, payload.data(), payload.size(), localStop, serverStop, lastRx, 4500)) break;

            decoder.decode_access_unit(payload.data(), payload.size(), hdr.pts_us,
                                       [&](std::vector<uint8_t>& bgra, uint32_t w, uint32_t h) {
                                           window.present_frame(bgra, w, h);
                                       });
        }

        localStop.store(true);
        window.stop();
        if (window.is_closed_by_user()) {
            DWORD sndTv = 400u;
            setsockopt(clientSock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&sndTv), sizeof(sndTv));
            const char stopMsg[4] = { 'S', 'T', 'O', 'P' };
            send_all(clientSock, stopMsg, 4);
        }
        shutdown(clientSock, SD_BOTH);

        {
            std::lock_guard<std::mutex> lk(m_ctrlMtx);
            m_activeStopFlag = nullptr;
            m_activeLeaseSock = INVALID_SOCKET;
            m_activeAdbSock = INVALID_SOCKET;
        }
        DESK2XR_LOG_INFO("[xr_view] STOP push mode client=%s", clientIp.c_str());
    }

    std::mutex m_sessionExecMtx;
    std::mutex m_ctrlMtx;
    std::atomic<bool>* m_activeStopFlag = nullptr;
    SOCKET m_activeLeaseSock = INVALID_SOCKET;
    SOCKET m_activeAdbSock = INVALID_SOCKET;
};

} // namespace desk2xr
