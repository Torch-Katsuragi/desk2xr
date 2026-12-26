#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <codecapi.h>
#include <strmif.h>
#include <winrt/base.h>

#include "logger_win.hpp"
#include "text_json_win.hpp"
#include "ost_shader_win.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

inline void compute_scaled_encode_size(uint32_t srcW, uint32_t srcH, uint32_t maxEdge,
                                       uint32_t& outW, uint32_t& outH) {
    uint32_t w = std::max<uint32_t>(256u, srcW);
    uint32_t h = std::max<uint32_t>(256u, srcH);
    if (maxEdge >= 512u) {
        const uint32_t longEdge = std::max<uint32_t>(w, h);
        const uint32_t shortEdge = std::min<uint32_t>(w, h);
        const bool isUltrawide = (longEdge >= shortEdge * 2u);
        const uint32_t limitLong = isUltrawide ? std::max<uint32_t>(maxEdge, 4096u) : maxEdge;
        const uint32_t limitShort = isUltrawide
            ? std::max<uint32_t>(512u, static_cast<uint32_t>((static_cast<uint64_t>(maxEdge) * 9ULL) / 16ULL))
            : maxEdge;
        if (longEdge > limitLong || shortEdge > limitShort) {
            const double scale = std::min(
                static_cast<double>(limitLong) / static_cast<double>(longEdge),
                static_cast<double>(limitShort) / static_cast<double>(shortEdge));
            w = static_cast<uint32_t>(std::lround(static_cast<double>(w) * scale));
            h = static_cast<uint32_t>(std::lround(static_cast<double>(h) * scale));
        }
    }
    outW = std::max<uint32_t>(256u, w & ~1u);
    outH = std::max<uint32_t>(256u, h & ~1u);
}

struct EncodedFrame {
    std::vector<uint8_t> data;
    uint16_t width = 0;
    uint16_t height = 0;
    uint64_t pts_us = 0;
    bool is_keyframe = false;
    bool resolution_changed = false;
    bool is_hevc = false;
    bool is_10bit = false;
    bool is_av1 = false;
};

namespace detail {
// MFVideoFormat_AV1 ('AV01') defined explicitly so older Windows SDKs build cleanly.
inline constexpr GUID kMFVideoFormat_AV1 = {
    0x31305641u, 0x0000u, 0x0010u, { 0x80u, 0x00u, 0x00u, 0xAAu, 0x00u, 0x38u, 0x9Bu, 0x71u }
};

// Intel registers mfx_mft_av1hve_64.dll under CLSID {62C053CE-5357-4794-8C5A-FBEFFEFFB82D}
// with MFT_ENUM_FLAG_HARDWARE and the friendly name "Intel Hardware Accelerated AV1 Encoder MFT"
// even on 11th-13th Gen Iris Xe iGPUs that lack fixed-function AV1 encode silicon.
inline constexpr GUID kClsidIntelHybridAv1Mft = {
    0x62C053CEu, 0x5357u, 0x4794u, { 0x8Cu, 0x5Au, 0xFBu, 0xEFu, 0xFEu, 0xFFu, 0xB8u, 0x2Du }
};

inline bool is_hybrid_av1_module_for_object(IUnknown* obj, std::string& outModulePath) {
    outModulePath.clear();
    if (!obj) return false;
    void* const* vtbl = *reinterpret_cast<void* const* const*>(obj);
    LPCWSTR addr = vtbl ? reinterpret_cast<LPCWSTR>(vtbl) : reinterpret_cast<LPCWSTR>(obj);
    HMODULE hMod = nullptr;
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            addr, &hMod) || !hMod) {
        return false;
    }
    wchar_t modPathW[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(hMod, modPathW, MAX_PATH);
    if (n == 0) return false;
    std::string raw = desk2xr::wide_to_utf8(std::wstring(modPathW, n));
    if (raw.empty()) return false;
    outModulePath = desk2xr::ascii_lower_copy(raw);
    return outModulePath.find("av1hve") != std::string::npos ||
           outModulePath.find("av1e_gacc") != std::string::npos ||
           outModulePath.find("hybrid") != std::string::npos;
}
} // namespace detail

class VideoEncoderMF {
public:
    ~VideoEncoderMF() { shutdown(); }

    bool init(ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext,
              uint32_t srcW, uint32_t srcH, uint32_t fps, uint32_t bitrate,
              const LUID* adapterLuid = nullptr, bool preferHevc = true,
              uint32_t maxEdge = 0) {
        return init(d3dDevice, d3dContext, srcW, srcH, fps, bitrate,
                    preferHevc ? VideoCodecPref::HEVC_8 : VideoCodecPref::H264,
                    adapterLuid, maxEdge);
    }

    bool init(ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext,
              uint32_t srcW, uint32_t srcH, uint32_t fps, uint32_t bitrate,
              VideoCodecPref codecPref,
              const LUID* adapterLuid = nullptr, uint32_t maxEdge = 0,
              bool broadcastCbrClosedGop = false) {
        shutdown();

        m_device.copy_from(d3dDevice);
        m_context.copy_from(d3dContext);
        m_srcW = srcW;
        m_srcH = srcH;
        compute_scaled_encode_size(srcW, srcH, maxEdge, m_encW, m_encH);
        m_fps = std::max<uint32_t>(1, fps);
        m_bitrate = std::max<uint32_t>(1000000, bitrate);
        m_broadcastMode = broadcastCbrClosedGop;
        m_framesSinceKey = 0;
        m_gpuNv12Allowed = true;
        if (adapterLuid) {
            m_adapterLuid = *adapterLuid;
            m_hasAdapterLuid = true;
        } else {
            m_adapterLuid = LUID{};
            m_hasAdapterLuid = false;
        }

        if (!m_ostProc.init(m_device.get(), m_context.get())) {
            DESK2XR_LOG_WARN("[encoder] OstFusedGpuProcessor init failed; using VideoProcessorBlt fallback");
        }

        if (!init_video_processor()) {
            DESK2XR_LOG_ERR("[encoder] init_video_processor failed");
            return false;
        }

        const bool wantAv1 = codec_pref_is_av1(codecPref);
        const bool wantHevc = wantAv1 || codec_pref_is_hevc(codecPref);

        for (int attempt = 0; attempt < 4; ++attempt) {
            if (wantAv1 && init_mft(true, VideoCodecPref::AV1_8)) {
                m_isHardware = true;
                m_isHevc = false;
                m_isAv1 = true;
                return true;
            }
            if (wantAv1) {
                shutdown_mft();
            }

            if (wantHevc && init_mft(true, VideoCodecPref::HEVC_8)) {
                m_isHardware = true;
                m_isHevc = true;
                m_isAv1 = false;
                return true;
            }
            if (wantHevc) {
                shutdown_mft();
            }

            if (init_mft(true, VideoCodecPref::H264)) {
                m_isHardware = true;
                m_isHevc = false;
                m_isAv1 = false;
                return true;
            }
            shutdown_mft();
            if (attempt < 3) {
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
            }
        }
        DESK2XR_LOG_WARN("[encoder] Hardware MFT failed after retries, falling back to software H.264 MFT");

        if (init_mft(false, VideoCodecPref::H264)) {
            m_isHardware = false;
            m_isHevc = false;
            m_isAv1 = false;
            return true;
        }
        DESK2XR_LOG_ERR("[encoder] Software MFT also failed");
        shutdown();
        return false;
    }

    void shutdown() {
        shutdown_mft();
        m_ostProc.shutdown();
        m_vpOutView = nullptr;
        m_vpInView = nullptr;
        m_vp = nullptr;
        m_vpEnum = nullptr;
        m_lastInTex = nullptr;
        m_lastInW = 0;
        m_lastInH = 0;
        if (m_context) m_context->Flush();
        m_videoCtx = nullptr;
        m_videoDev = nullptr;
        m_nv12Tex = nullptr;
        m_stagingNv12 = nullptr;
        m_context = nullptr;
        m_device = nullptr;
        m_vps.clear();
        m_sps.clear();
        m_pps.clear();
        m_encoderName.clear();
        m_isHardware = false;
        m_isHevc = false;
        m_isAv1 = false;
        m_inPolishMode = false;
    }

    bool is_hardware() const { return m_isHardware; }
    bool is_hevc() const { return m_isHevc; }
    bool is_av1() const { return m_isAv1; }
    const std::string& encoder_name() const { return m_encoderName; }
    uint32_t enc_width() const { return m_encW; }
    uint32_t enc_height() const { return m_encH; }
    uint32_t src_width() const { return m_srcW; }
    uint32_t src_height() const { return m_srcH; }

    void force_keyframe() {
        if (!m_codecApi) return;
        VARIANT v{};
        VariantInit(&v);
        v.vt = VT_UI4;
        v.ulVal = 1;
        m_codecApi->SetValue(&CODECAPI_AVEncVideoForceKeyFrame, &v);
    }

    bool reconfigure_bitrate_fps(uint32_t newBitrate, uint32_t newFps) {
        m_bitrate = std::max<uint32_t>(1000000u, newBitrate);
        m_fps = std::max<uint32_t>(1u, newFps);
        m_inPolishMode = false;
        if (!m_codecApi) return false;
        VARIANT v{};
        VariantInit(&v);
        v.vt = VT_UI4;
        v.ulVal = static_cast<ULONG>(std::max<uint64_t>(1000000ULL, static_cast<uint64_t>(m_bitrate) * 3ULL / 4ULL));
        m_codecApi->SetValue(&CODECAPI_AVEncCommonMeanBitRate, &v);
        VariantInit(&v);
        v.vt = VT_UI4;
        v.ulVal = m_bitrate;
        return SUCCEEDED(m_codecApi->SetValue(&CODECAPI_AVEncCommonMaxBitRate, &v));
    }

    bool set_polish_mode(bool /*polish*/) {
        // Intel QSV / Media Foundation dynamic bitrate mutations destabilize RC/chroma QP
        // during blinking-cursor stillness; keep encoder RC steady and rely on 0 Mbps idle stop.
        m_inPolishMode = false;
        return false;
    }

    bool encode_bgra(ID3D11Texture2D* bgraTex, uint32_t texW, uint32_t texH,
                     uint64_t ptsUs, EncodedFrame& outFrame) {
        if (!m_mft || !bgraTex) return false;

        if (!convert_bgra_to_nv12(bgraTex, texW, texH)) {
            return false;
        }

        winrt::com_ptr<IMFSample> inSample;
        if (FAILED(MFCreateSample(inSample.put()))) return false;

        if (m_useD3DManager) {
            winrt::com_ptr<IMFMediaBuffer> buf;
            if (FAILED(MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D), m_nv12Tex.get(), 0, FALSE, buf.put()))) {
                return false;
            }
            DWORD maxLen = 0;
            if (SUCCEEDED(buf->GetMaxLength(&maxLen)) && maxLen > 0) {
                buf->SetCurrentLength(maxLen);
            }
            inSample->AddBuffer(buf.get());
        } else {
            // CPU fallback readback
            if (!m_stagingNv12) {
                D3D11_TEXTURE2D_DESC sd{};
                m_nv12Tex->GetDesc(&sd);
                sd.Usage = D3D11_USAGE_STAGING;
                sd.BindFlags = 0;
                sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                sd.MiscFlags = 0;
                if (FAILED(m_device->CreateTexture2D(&sd, nullptr, m_stagingNv12.put()))) return false;
            }
            m_context->CopyResource(m_stagingNv12.get(), m_nv12Tex.get());
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (FAILED(m_context->Map(m_stagingNv12.get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;
            DWORD nv12Size = m_encW * m_encH * 3 / 2;
            winrt::com_ptr<IMFMediaBuffer> buf;
            HRESULT hrBuf = MFCreateMemoryBuffer(nv12Size, buf.put());
            if (SUCCEEDED(hrBuf)) {
                BYTE* dst = nullptr;
                if (SUCCEEDED(buf->Lock(&dst, nullptr, nullptr))) {
                    const BYTE* src = static_cast<const BYTE*>(mapped.pData);
                    for (uint32_t y = 0; y < m_encH; ++y) {
                        std::memcpy(dst + y * m_encW, src + y * mapped.RowPitch, m_encW);
                    }
                    const BYTE* srcUV = src + m_encH * mapped.RowPitch;
                    BYTE* dstUV = dst + m_encW * m_encH;
                    for (uint32_t y = 0; y < m_encH / 2; ++y) {
                        std::memcpy(dstUV + y * m_encW, srcUV + y * mapped.RowPitch, m_encW);
                    }
                    buf->Unlock();
                    buf->SetCurrentLength(nv12Size);
                }
                inSample->AddBuffer(buf.get());
            }
            m_context->Unmap(m_stagingNv12.get(), 0);
            if (FAILED(hrBuf)) return false;
        }

        LONGLONG mfPts = static_cast<LONGLONG>(ptsUs) * 10LL;
        LONGLONG mfDur = 10000000LL / static_cast<LONGLONG>(m_fps);
        inSample->SetSampleTime(mfPts);
        inSample->SetSampleDuration(mfDur);

        if (m_broadcastMode && m_framesSinceKey >= m_fps * 2u) {
            force_keyframe();
            m_framesSinceKey = 0;
        }
        if (m_isAsync) {
            if (!wait_for_need_input()) return false;
        }

        HRESULT hr = m_mft->ProcessInput(0, inSample.get(), 0);
        if (FAILED(hr)) {
            return false;
        }

        std::vector<uint8_t> rawAnnexB;
        if (m_isAsync) {
            if (!drain_async_output(rawAnnexB)) return false;
        } else {
            drain_sync_output(rawAnnexB);
        }

        if (rawAnnexB.empty()) return false;

        if (m_isAv1) {
            bool isKey = false;
            auto norm = BitstreamParser::normalize_av1_packet(rawAnnexB.data(), rawAnnexB.size(), isKey);
            if (!norm.empty()) {
                outFrame.data = std::move(norm);
                outFrame.is_keyframe = isKey;
            } else {
                outFrame.data = std::move(rawAnnexB);
                outFrame.is_keyframe = false;
            }
        } else {
            process_annexb_nals(rawAnnexB, outFrame);
        }
        if (outFrame.is_keyframe) {
            m_framesSinceKey = 0;
        } else {
            ++m_framesSinceKey;
        }
        outFrame.width = static_cast<uint16_t>(m_encW);
        outFrame.height = static_cast<uint16_t>(m_encH);
        outFrame.pts_us = ptsUs;
        outFrame.is_hevc = m_isHevc;
        outFrame.is_av1 = m_isAv1;
        return !outFrame.data.empty();
    }

private:
    void shutdown_mft() {
        if (m_mft) {
            try { m_mft->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0); } catch (...) {}
            try { m_mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0); } catch (...) {}
            try { m_mft->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, 0); } catch (...) {}
            try { MFShutdownObject(m_mft.get()); } catch (...) {}
        }
        m_eventGen = nullptr;
        m_codecApi = nullptr;
        m_mft = nullptr;
        m_dxgiMgr = nullptr;
        m_reusableOutSample = nullptr;
        m_reusableOutBuf = nullptr;
        m_reusableOutCap = 0;
        m_useD3DManager = false;
        m_isAsync = false;
        m_pendingNeedInput = 0;
        m_vps.clear();
        m_sps.clear();
        m_pps.clear();
        m_stashedOutput.clear();
    }

    bool init_video_processor() {
        if (FAILED(m_device->QueryInterface(IID_PPV_ARGS(m_videoDev.put())))) return false;
        if (FAILED(m_context->QueryInterface(IID_PPV_ARGS(m_videoCtx.put())))) return false;

        D3D11_VIDEO_PROCESSOR_CONTENT_DESC desc{};
        desc.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        desc.InputWidth = m_srcW;
        desc.InputHeight = m_srcH;
        desc.OutputWidth = m_encW;
        desc.OutputHeight = m_encH;
        desc.Usage = D3D11_VIDEO_USAGE_OPTIMAL_SPEED;

        if (FAILED(m_videoDev->CreateVideoProcessorEnumerator(&desc, m_vpEnum.put()))) return false;
        if (FAILED(m_videoDev->CreateVideoProcessor(m_vpEnum.get(), 0, m_vp.put()))) return false;

        winrt::com_ptr<ID3D11VideoContext1> vc1;
        if (SUCCEEDED(m_videoCtx->QueryInterface(IID_PPV_ARGS(vc1.put()))) && vc1) {
            vc1->VideoProcessorSetStreamColorSpace1(m_vp.get(), 0, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
            vc1->VideoProcessorSetOutputColorSpace1(m_vp.get(), DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709);
        }

        D3D11_TEXTURE2D_DESC td{};
        td.Width = m_encW;
        td.Height = m_encH;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_NV12;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_nv12Tex.put()))) return false;

        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovDesc{};
        ovDesc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        ovDesc.Texture2D.MipSlice = 0;
        if (FAILED(m_videoDev->CreateVideoProcessorOutputView(m_nv12Tex.get(), m_vpEnum.get(), &ovDesc, m_vpOutView.put()))) {
            return false;
        }
        return true;
    }

    bool convert_bgra_to_nv12(ID3D11Texture2D* bgraTex, uint32_t texW, uint32_t texH) {
        ID3D11Texture2D* vpSrcTex = bgraTex;
        uint32_t vpSrcW = texW;
        uint32_t vpSrcH = texH;

        if (m_ostProc.is_initialized() && (texW != m_encW || texH != m_encH)) {
            ID3D11Texture2D* interm = nullptr;
            if (m_gpuNv12Allowed && m_ostProc.render_to_nv12(
                    bgraTex, texW, texH, m_encW, m_encH, m_nv12Tex.get(), interm)) {
                return true;
            }
            if (m_gpuNv12Allowed && interm) {
                DESK2XR_LOG_WARN("[encoder] Planar NV12 RTV unsupported on adapter; falling back to VideoProcessorBlt after Lanczos scaler");
                m_gpuNv12Allowed = false;
            }
            if (interm) {
                vpSrcTex = interm;
                vpSrcW = m_encW;
                vpSrcH = m_encH;
            }
        }

        if (vpSrcTex != m_lastInTex || vpSrcW != m_lastInW || vpSrcH != m_lastInH || !m_vpInView) {
            m_vpInView = nullptr;
            D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivDesc{};
            ivDesc.FourCC = 0;
            ivDesc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
            ivDesc.Texture2D.MipSlice = 0;
            ivDesc.Texture2D.ArraySlice = 0;
            if (FAILED(m_videoDev->CreateVideoProcessorInputView(vpSrcTex, m_vpEnum.get(), &ivDesc, m_vpInView.put()))) {
                m_lastInTex = nullptr;
                m_lastInW = 0;
                m_lastInH = 0;
                return false;
            }
            m_lastInTex = vpSrcTex;
            m_lastInW = vpSrcW;
            m_lastInH = vpSrcH;
        }

        RECT srcRect{ 0, 0, static_cast<LONG>(vpSrcW), static_cast<LONG>(vpSrcH) };
        RECT dstRect{ 0, 0, static_cast<LONG>(m_encW), static_cast<LONG>(m_encH) };
        m_videoCtx->VideoProcessorSetStreamSourceRect(m_vp.get(), 0, TRUE, &srcRect);
        m_videoCtx->VideoProcessorSetStreamDestRect(m_vp.get(), 0, TRUE, &dstRect);

        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable = TRUE;
        stream.pInputSurface = m_vpInView.get();
        HRESULT hr = m_videoCtx->VideoProcessorBlt(m_vp.get(), m_vpOutView.get(), 0, 1, &stream);
        return SUCCEEDED(hr);
    }

    static std::string wstr_to_utf8(const wchar_t* ws) {
        if (!ws || !*ws) return {};
        int len = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
        if (len <= 1) return {};
        std::string out(static_cast<size_t>(len - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), len - 1, nullptr, nullptr);
        return out;
    }

    void apply_codec_tuning() {
        if (!m_codecApi) return;
        VARIANT v{};

        VariantInit(&v);
        v.vt = VT_BOOL;
        v.boolVal = VARIANT_TRUE;
        m_codecApi->SetValue(&CODECAPI_AVLowLatencyMode, &v);

        VariantInit(&v);
        v.vt = VT_UI4;
        v.ulVal = 0;
        m_codecApi->SetValue(&CODECAPI_AVEncMPVDefaultBPictureCount, &v);

        VariantInit(&v);
        v.vt = VT_UI4;
        v.ulVal = m_broadcastMode ? (m_fps * 2u) : (m_fps * 4u);
        m_codecApi->SetValue(&CODECAPI_AVEncMPVGOPSize, &v);

        VariantInit(&v);
        v.vt = VT_UI4;
        v.ulVal = 1;
        m_codecApi->SetValue(&CODECAPI_AVEncVideoMaxNumRefFrame, &v);

        VariantInit(&v);
        v.vt = VT_UI4;
        v.ulVal = 0;
        m_codecApi->SetValue(&CODECAPI_AVEncCommonQualityVsSpeed, &v);

        if (m_broadcastMode) {
            VariantInit(&v);
            v.vt = VT_UI4;
            v.ulVal = eAVEncCommonRateControlMode_CBR;
            m_codecApi->SetValue(&CODECAPI_AVEncCommonRateControlMode, &v);

            VariantInit(&v);
            v.vt = VT_UI4;
            v.ulVal = m_bitrate;
            m_codecApi->SetValue(&CODECAPI_AVEncCommonMeanBitRate, &v);

            VariantInit(&v);
            v.vt = VT_UI4;
            v.ulVal = m_bitrate;
            m_codecApi->SetValue(&CODECAPI_AVEncCommonMaxBitRate, &v);
        } else {
            VariantInit(&v);
            v.vt = VT_UI4;
            v.ulVal = eAVEncCommonRateControlMode_PeakConstrainedVBR;
            if (FAILED(m_codecApi->SetValue(&CODECAPI_AVEncCommonRateControlMode, &v))) {
                VariantInit(&v);
                v.vt = VT_UI4;
                v.ulVal = eAVEncCommonRateControlMode_CBR;
                m_codecApi->SetValue(&CODECAPI_AVEncCommonRateControlMode, &v);
            }

            VariantInit(&v);
            v.vt = VT_UI4;
            v.ulVal = static_cast<ULONG>(std::max<uint64_t>(1000000ULL, static_cast<uint64_t>(m_bitrate) * 3ULL / 4ULL));
            m_codecApi->SetValue(&CODECAPI_AVEncCommonMeanBitRate, &v);

            VariantInit(&v);
            v.vt = VT_UI4;
            v.ulVal = m_bitrate;
            m_codecApi->SetValue(&CODECAPI_AVEncCommonMaxBitRate, &v);
        }
    }

    void cache_sequence_header_from_type(IMFMediaType* mt, bool isHevc) {
        if (!mt) return;
        UINT32 blobSize = 0;
        if (FAILED(mt->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER, &blobSize)) || blobSize == 0) return;
        std::vector<uint8_t> seq(blobSize);
        if (SUCCEEDED(mt->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER, seq.data(), blobSize, &blobSize))) {
            seq.resize(blobSize);
            cache_parameter_sets(seq, isHevc);
        }
    }

    bool init_mft(bool tryHardware, VideoCodecPref codec) {
        const bool isAv1 = codec_pref_is_av1(codec);
        const bool isHevc = codec_pref_is_hevc(codec);
        GUID subType = MFVideoFormat_H264;
        if (isAv1) subType = detail::kMFVideoFormat_AV1;
        else if (isHevc) subType = MFVideoFormat_HEVC;
        MFT_REGISTER_TYPE_INFO outInfo{ MFMediaType_Video, subType };
        UINT32 flags = tryHardware
            ? (MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_ASYNCMFT | MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER)
            : (MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_ASYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER);

        IMFActivate** activates = nullptr;
        UINT32 count = 0;
        HRESULT hr = E_FAIL;
        if (tryHardware && m_hasAdapterLuid) {
            winrt::com_ptr<IMFAttributes> enumAttrs;
            if (SUCCEEDED(MFCreateAttributes(enumAttrs.put(), 1))) {
                enumAttrs->SetBlob(MFT_ENUM_ADAPTER_LUID, reinterpret_cast<const UINT8*>(&m_adapterLuid), sizeof(LUID));
                hr = MFTEnum2(MFT_CATEGORY_VIDEO_ENCODER, flags, nullptr, &outInfo, enumAttrs.get(), &activates, &count);
            }
        }
        if (FAILED(hr) || count == 0) {
            if (activates) {
                for (UINT32 i = 0; i < count; ++i) activates[i]->Release();
                CoTaskMemFree(activates);
                activates = nullptr;
                count = 0;
            }
            hr = MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, flags, nullptr, &outInfo, &activates, &count);
        }
        if (FAILED(hr) || count == 0) {
            if (activates) CoTaskMemFree(activates);
            return false;
        }

        struct Cand {
            UINT32 index;
            int priority;
            std::string name;
        };
        std::vector<Cand> cands;
        cands.reserve(count);
        for (UINT32 i = 0; i < count; ++i) {
            std::string candName;
            wchar_t* nameW = nullptr;
            UINT32 nameLen = 0;
            if (SUCCEEDED(activates[i]->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute, &nameW, &nameLen)) && nameW) {
                candName = wstr_to_utf8(nameW);
                CoTaskMemFree(nameW);
            }
            if (tryHardware && isAv1) {
                GUID clsid{};
                bool skipNonFixedAv1 = false;
                if (SUCCEEDED(activates[i]->GetGUID(MFT_TRANSFORM_CLSID_Attribute, &clsid)) &&
                    clsid == detail::kClsidIntelHybridAv1Mft) {
                    skipNonFixedAv1 = true;
                } else {
                    std::string lowerName = desk2xr::ascii_lower_copy(candName);
                    if (lowerName.find("hybrid") != std::string::npos ||
                        lowerName.find("software") != std::string::npos) {
                        skipNonFixedAv1 = true;
                    }
                }
                if (skipNonFixedAv1) {
                    DESK2XR_LOG_INFO("[encoder] Skipping non-fixed-function AV1 MFT candidate: %s",
                                     candName.empty() ? "<unnamed>" : candName.c_str());
                    continue;
                }
            }
            int prio = 2;
            if (candName.find("NVIDIA") != std::string::npos ||
                candName.find("Intel") != std::string::npos ||
                candName.find("AMD") != std::string::npos) prio = 0;
            else if (candName.find("DX12") != std::string::npos) prio = 1;
            cands.push_back({ i, prio, std::move(candName) });
        }
        std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
            return a.priority < b.priority;
        });

        bool ok = false;
        for (const auto& c : cands) {
            IMFActivate* act = activates[c.index];
            winrt::com_ptr<IMFTransform> candidate;
            if (SUCCEEDED(act->ActivateObject(IID_PPV_ARGS(candidate.put()))) && candidate) {
                if (tryHardware && isAv1) {
                    std::string modPath;
                    if (detail::is_hybrid_av1_module_for_object(candidate.get(), modPath)) {
                        DESK2XR_LOG_INFO("[encoder] Rejecting hybrid AV1 MFT module: %s (%s)",
                                         c.name.empty() ? "<unnamed>" : c.name.c_str(),
                                         modPath.c_str());
                        candidate = nullptr;
                        act->ShutdownObject();
                        continue;
                    }
                }
                bool isNvidiaLegacyMft = (c.name.find("NVIDIA") != std::string::npos);
                if (configure_mft(candidate.get(), tryHardware, codec, isNvidiaLegacyMft)) {
                    m_mft = candidate;
                    m_encoderName = c.name.empty() ? (tryHardware ? "HardwareMFT" : "SoftwareMFT") : c.name;
                    ok = true;
                    break;
                }
            }
            act->ShutdownObject();
        }

        for (UINT32 i = 0; i < count; ++i) {
            activates[i]->Release();
        }
        CoTaskMemFree(activates);
        return ok;
    }

    bool configure_mft(IMFTransform* mft, bool tryHardware, VideoCodecPref codec, bool isNvidiaLegacyMft = false) {
        const bool isAv1 = codec_pref_is_av1(codec);
        const bool isHevc = codec_pref_is_hevc(codec);
        m_isHevc = isHevc;
        m_isAv1 = isAv1;
        m_useD3DManager = false;
        m_isAsync = false;
        m_eventGen = nullptr;
        m_codecApi = nullptr;
        m_dxgiMgr = nullptr;

        winrt::com_ptr<IMFAttributes> attrs;
        if (SUCCEEDED(mft->GetAttributes(attrs.put()))) {
            attrs->SetUINT32(MF_LOW_LATENCY, 1);
            UINT32 asyncVal = 0;
            if (SUCCEEDED(attrs->GetUINT32(MF_TRANSFORM_ASYNC, &asyncVal)) && asyncVal == 1) {
                attrs->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, 1);
                m_isAsync = true;
                mft->QueryInterface(IID_PPV_ARGS(m_eventGen.put()));
            }
            if (tryHardware && m_hasAdapterLuid) {
                attrs->SetBlob(MFT_ENUM_ADAPTER_LUID, reinterpret_cast<const UINT8*>(&m_adapterLuid), sizeof(LUID));
            }
        }

        if (tryHardware) {
            UINT resetToken = 0;
            if (SUCCEEDED(MFCreateDXGIDeviceManager(&resetToken, m_dxgiMgr.put()))) {
                if (SUCCEEDED(m_dxgiMgr->ResetDevice(m_device.get(), resetToken))) {
                    if (SUCCEEDED(mft->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, reinterpret_cast<ULONG_PTR>(m_dxgiMgr.get())))) {
                        m_useD3DManager = true;
                    }
                }
            }
            if (!m_useD3DManager) return false;
        }

        mft->QueryInterface(IID_PPV_ARGS(m_codecApi.put()));
        apply_codec_tuning();

        // Set Output Type FIRST
        winrt::com_ptr<IMFMediaType> outType;
        if (FAILED(MFCreateMediaType(outType.put()))) return false;
        outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        outType->SetGUID(MF_MT_SUBTYPE, isAv1 ? detail::kMFVideoFormat_AV1 : (isHevc ? MFVideoFormat_HEVC : MFVideoFormat_H264));
        outType->SetUINT32(MF_MT_AVG_BITRATE, m_bitrate);
        MFSetAttributeSize(outType.get(), MF_MT_FRAME_SIZE, m_encW, m_encH);
        MFSetAttributeRatio(outType.get(), MF_MT_FRAME_RATE, m_fps, 1);
        outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);

        bool outSet = false;
        if (isAv1) {
            if (SUCCEEDED(mft->SetOutputType(0, outType.get(), 0))) {
                outSet = true;
            }
        } else if (isHevc) {
            outType->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH265VProfile_Main_420_8);
            if (SUCCEEDED(mft->SetOutputType(0, outType.get(), 0))) {
                outSet = true;
            } else {
                outType->DeleteItem(MF_MT_MPEG2_PROFILE);
                if (SUCCEEDED(mft->SetOutputType(0, outType.get(), 0))) {
                    outSet = true;
                }
            }
        } else {
            const UINT32 dx12Profiles[] = { eAVEncH264VProfile_High, eAVEncH264VProfile_Main, eAVEncH264VProfile_Base };
            const UINT32 nvProfiles[] = { eAVEncH264VProfile_Base, eAVEncH264VProfile_Main, eAVEncH264VProfile_High };
            const UINT32* profiles = isNvidiaLegacyMft ? nvProfiles : dx12Profiles;
            for (int pi = 0; pi < 3; ++pi) {
                outType->SetUINT32(MF_MT_MPEG2_PROFILE, profiles[pi]);
                if (SUCCEEDED(mft->SetOutputType(0, outType.get(), 0))) {
                    outSet = true;
                    break;
                }
            }
        }
        if (!outSet) return false;

        // Re-apply tuning after SetOutputType in case driver resets defaults
        apply_codec_tuning();

        winrt::com_ptr<IMFMediaType> curOutType;
        if (!isAv1 && SUCCEEDED(mft->GetOutputCurrentType(0, curOutType.put())) && curOutType) {
            cache_sequence_header_from_type(curOutType.get(), isHevc);
        }

        // Set Input Type SECOND
        bool inputSet = false;
        for (DWORD idx = 0; ; ++idx) {
            winrt::com_ptr<IMFMediaType> avail;
            if (FAILED(mft->GetInputAvailableType(0, idx, avail.put()))) break;
            GUID sub{};
            if (SUCCEEDED(avail->GetGUID(MF_MT_SUBTYPE, &sub)) && sub == MFVideoFormat_NV12) {
                MFSetAttributeSize(avail.get(), MF_MT_FRAME_SIZE, m_encW, m_encH);
                MFSetAttributeRatio(avail.get(), MF_MT_FRAME_RATE, m_fps, 1);
                avail->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
                if (SUCCEEDED(mft->SetInputType(0, avail.get(), 0))) {
                    inputSet = true;
                    break;
                }
            }
        }
        if (!inputSet) {
            winrt::com_ptr<IMFMediaType> inType;
            if (FAILED(MFCreateMediaType(inType.put()))) return false;
            inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
            MFSetAttributeSize(inType.get(), MF_MT_FRAME_SIZE, m_encW, m_encH);
            MFSetAttributeRatio(inType.get(), MF_MT_FRAME_RATE, m_fps, 1);
            inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            if (FAILED(mft->SetInputType(0, inType.get(), 0))) return false;
        }

        // Re-apply codec tuning after input/output types are locked in (vendor MFTs may reset on SetInputType).
        apply_codec_tuning();

        MFT_OUTPUT_STREAM_INFO osi{};
        if (SUCCEEDED(mft->GetOutputStreamInfo(0, &osi))) {
            m_mftProvidesOutput = (osi.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) != 0;
            m_outBufMinSize = std::max<DWORD>(65536, osi.cbSize);
        }

        if (FAILED(mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0))) return false;
        if (FAILED(mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0))) return false;
        m_pendingNeedInput = 0;
        return true;
    }

    bool wait_for_need_input() {
        if (m_pendingNeedInput > 0) {
            m_pendingNeedInput--;
            return true;
        }
        if (!m_eventGen) return false;
        int noEventWaits = 0;
        for (int tries = 0; tries < 320; ++tries) {
            winrt::com_ptr<IMFMediaEvent> ev;
            HRESULT hr = m_eventGen->GetEvent(MF_EVENT_FLAG_NO_WAIT, ev.put());
            if (hr == MF_E_NO_EVENTS_AVAILABLE) {
                if (noEventWaits >= 250) return false;
                noEventWaits++;
                if (noEventWaits <= 3) {
                    SwitchToThread();
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                continue;
            }
            if (FAILED(hr) || !ev) return false;
            MediaEventType met = MEUnknown;
            ev->GetType(&met);
            if (met == METransformNeedInput) {
                return true;
            }
            if (met == METransformHaveOutput) {
                if (!m_stashedOutput.empty()) {
                    force_keyframe();
                    m_stashedOutput.clear();
                }
                pull_one_output(m_stashedOutput);
            }
        }
        return false;
    }

    bool drain_async_output(std::vector<uint8_t>& out) {
        if (!m_stashedOutput.empty()) {
            out.insert(out.end(), m_stashedOutput.begin(), m_stashedOutput.end());
            m_stashedOutput.clear();
            return true;
        }
        if (!m_eventGen) return false;
        int noEventWaits = 0;
        for (int tries = 0; tries < 96; ++tries) {
            winrt::com_ptr<IMFMediaEvent> ev;
            HRESULT hr = m_eventGen->GetEvent(MF_EVENT_FLAG_NO_WAIT, ev.put());
            if (hr == MF_E_NO_EVENTS_AVAILABLE) {
                if (noEventWaits >= 45) break;
                noEventWaits++;
                if (noEventWaits <= 3) {
                    SwitchToThread();
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                continue;
            }
            if (FAILED(hr) || !ev) break;

            MediaEventType met = MEUnknown;
            ev->GetType(&met);
            if (met == METransformNeedInput) {
                m_pendingNeedInput++;
            } else if (met == METransformHaveOutput) {
                pull_one_output(out);
                if (!out.empty()) return true;
            }
        }
        return !out.empty();
    }

    void drain_sync_output(std::vector<uint8_t>& out) {
        while (pull_one_output(out)) {}
    }

    bool pull_one_output(std::vector<uint8_t>& out) {
        MFT_OUTPUT_DATA_BUFFER odb{};
        if (!m_mftProvidesOutput) {
            if (!m_reusableOutSample || !m_reusableOutBuf || m_reusableOutCap < m_outBufMinSize) {
                m_reusableOutSample = nullptr;
                m_reusableOutBuf = nullptr;
                m_reusableOutCap = 0;
                if (FAILED(MFCreateSample(m_reusableOutSample.put()))) return false;
                if (FAILED(MFCreateMemoryBuffer(m_outBufMinSize, m_reusableOutBuf.put()))) {
                    m_reusableOutSample = nullptr;
                    return false;
                }
                m_reusableOutSample->AddBuffer(m_reusableOutBuf.get());
                m_reusableOutCap = m_outBufMinSize;
            }
            m_reusableOutBuf->SetCurrentLength(0);
            odb.pSample = m_reusableOutSample.get();
        }
        DWORD status = 0;
        HRESULT hr = m_mft->ProcessOutput(0, 1, &odb, &status);
        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
            if (odb.pEvents) odb.pEvents->Release();
            return false;
        }
        if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
            if (m_mftProvidesOutput && odb.pSample) odb.pSample->Release();
            winrt::com_ptr<IMFMediaType> newType;
            if (SUCCEEDED(m_mft->GetOutputAvailableType(0, 0, newType.put())) && newType) {
                if (SUCCEEDED(m_mft->SetOutputType(0, newType.get(), 0))) {
                    if (!m_isAv1) cache_sequence_header_from_type(newType.get(), m_isHevc);
                    MFT_OUTPUT_STREAM_INFO osi{};
                    if (SUCCEEDED(m_mft->GetOutputStreamInfo(0, &osi))) {
                        m_mftProvidesOutput = (osi.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) != 0;
                        m_outBufMinSize = std::max<DWORD>(65536, osi.cbSize);
                    }
                }
            }
            if (odb.pEvents) odb.pEvents->Release();
            return true;
        }
        if (FAILED(hr)) {
            if (m_mftProvidesOutput && odb.pSample) odb.pSample->Release();
            if (odb.pEvents) odb.pEvents->Release();
            return false;
        }

        IMFSample* sample = odb.pSample;
        if (sample) {
            winrt::com_ptr<IMFMediaBuffer> flat;
            if (SUCCEEDED(sample->ConvertToContiguousBuffer(flat.put())) && flat) {
                BYTE* ptr = nullptr;
                DWORD len = 0;
                if (SUCCEEDED(flat->Lock(&ptr, nullptr, &len)) && ptr && len > 0) {
                    out.insert(out.end(), ptr, ptr + len);
                    flat->Unlock();
                }
            }
            if (m_mftProvidesOutput) {
                sample->Release();
            }
        }
        if (odb.pEvents) odb.pEvents->Release();
        return true;
    }

    static std::vector<size_t> find_start_codes(const std::vector<uint8_t>& raw) {
        std::vector<size_t> starts;
        for (size_t i = 0; i + 3 < raw.size(); ) {
            if (raw[i] == 0 && raw[i + 1] == 0) {
                if (raw[i + 2] == 1) {
                    starts.push_back(i);
                    i += 3;
                    continue;
                } else if (i + 3 < raw.size() && raw[i + 2] == 0 && raw[i + 3] == 1) {
                    starts.push_back(i);
                    i += 4;
                    continue;
                }
            }
            ++i;
        }
        return starts;
    }

    void cache_parameter_sets(const std::vector<uint8_t>& raw, bool isHevc) {
        auto starts = find_start_codes(raw);
        for (size_t idx = 0; idx < starts.size(); ++idx) {
            size_t s = starts[idx];
            size_t scLen = (raw[s + 2] == 1) ? 3 : 4;
            size_t e = (idx + 1 < starts.size()) ? starts[idx + 1] : raw.size();
            if (s + scLen >= e) continue;
            if (isHevc) {
                uint8_t nalType = (raw[s + scLen] >> 1) & 0x3F;
                if (nalType == 32) m_vps.assign(raw.begin() + s, raw.begin() + e);
                else if (nalType == 33) m_sps.assign(raw.begin() + s, raw.begin() + e);
                else if (nalType == 34) m_pps.assign(raw.begin() + s, raw.begin() + e);
            } else {
                uint8_t nalType = raw[s + scLen] & 0x1F;
                if (nalType == 7) m_sps.assign(raw.begin() + s, raw.begin() + e);
                else if (nalType == 8) m_pps.assign(raw.begin() + s, raw.begin() + e);
            }
        }
    }

    void process_annexb_nals(const std::vector<uint8_t>& raw, EncodedFrame& outFrame) {
        outFrame.data.clear();
        outFrame.is_keyframe = false;

        auto starts = find_start_codes(raw);
        bool hasVps = false;
        bool hasSps = false;
        bool hasPps = false;
        bool hasIdr = false;

        for (size_t idx = 0; idx < starts.size(); ++idx) {
            size_t s = starts[idx];
            size_t scLen = (raw[s + 2] == 1) ? 3 : 4;
            size_t e = (idx + 1 < starts.size()) ? starts[idx + 1] : raw.size();
            if (s + scLen >= e) continue;

            if (m_isHevc) {
                uint8_t nalType = (raw[s + scLen] >> 1) & 0x3F;
                if (nalType == 32) {
                    m_vps.assign(raw.begin() + s, raw.begin() + e);
                    hasVps = true;
                } else if (nalType == 33) {
                    m_sps.assign(raw.begin() + s, raw.begin() + e);
                    hasSps = true;
                } else if (nalType == 34) {
                    m_pps.assign(raw.begin() + s, raw.begin() + e);
                    hasPps = true;
                } else if (nalType >= 16 && nalType <= 21) {
                    hasIdr = true;
                }
            } else {
                uint8_t nalType = raw[s + scLen] & 0x1F;
                if (nalType == 7) {
                    m_sps.assign(raw.begin() + s, raw.begin() + e);
                    hasSps = true;
                } else if (nalType == 8) {
                    m_pps.assign(raw.begin() + s, raw.begin() + e);
                    hasPps = true;
                } else if (nalType == 5) {
                    hasIdr = true;
                }
            }
        }

        if (hasIdr) {
            outFrame.is_keyframe = true;
            if (m_isHevc && !hasVps && !m_vps.empty()) {
                outFrame.data.insert(outFrame.data.end(), m_vps.begin(), m_vps.end());
            }
            if (!hasSps && !m_sps.empty()) {
                outFrame.data.insert(outFrame.data.end(), m_sps.begin(), m_sps.end());
            }
            if (!hasPps && !m_pps.empty()) {
                outFrame.data.insert(outFrame.data.end(), m_pps.begin(), m_pps.end());
            }
        }
        outFrame.data.insert(outFrame.data.end(), raw.begin(), raw.end());
    }

    winrt::com_ptr<ID3D11Device> m_device;
    winrt::com_ptr<ID3D11DeviceContext> m_context;
    winrt::com_ptr<ID3D11VideoDevice> m_videoDev;
    winrt::com_ptr<ID3D11VideoContext> m_videoCtx;
    winrt::com_ptr<ID3D11VideoProcessorEnumerator> m_vpEnum;
    winrt::com_ptr<ID3D11VideoProcessor> m_vp;
    winrt::com_ptr<ID3D11VideoProcessorOutputView> m_vpOutView;
    winrt::com_ptr<ID3D11VideoProcessorInputView> m_vpInView;
    winrt::com_ptr<ID3D11Texture2D> m_nv12Tex;
    winrt::com_ptr<ID3D11Texture2D> m_stagingNv12;

    winrt::com_ptr<IMFDXGIDeviceManager> m_dxgiMgr;
    winrt::com_ptr<IMFTransform> m_mft;
    winrt::com_ptr<ICodecAPI> m_codecApi;
    winrt::com_ptr<IMFMediaEventGenerator> m_eventGen;
    winrt::com_ptr<IMFSample> m_reusableOutSample;
    winrt::com_ptr<IMFMediaBuffer> m_reusableOutBuf;
    DWORD m_reusableOutCap = 0;

    ID3D11Texture2D* m_lastInTex = nullptr;

    LUID m_adapterLuid{};
    bool m_hasAdapterLuid = false;
    std::string m_encoderName;

    uint32_t m_srcW = 0, m_srcH = 0;
    uint32_t m_encW = 0, m_encH = 0;
    uint32_t m_lastInW = 0, m_lastInH = 0;
    uint32_t m_fps = 60;
    uint32_t m_bitrate = 80000000;
    bool m_isHardware = false;
    bool m_isHevc = false;
    bool m_isAv1 = false;
    bool m_broadcastMode = false;
    bool m_inPolishMode = false;
    uint32_t m_framesSinceKey = 0;
    bool m_gpuNv12Allowed = true;
    OstFusedGpuProcessor m_ostProc;
    bool m_useD3DManager = false;
    bool m_isAsync = false;
    bool m_mftProvidesOutput = false;
    DWORD m_outBufMinSize = 262144;
    int m_pendingNeedInput = 0;

    std::vector<uint8_t> m_vps;
    std::vector<uint8_t> m_sps;
    std::vector<uint8_t> m_pps;
    std::vector<uint8_t> m_stashedOutput;
};

} // namespace desk2xr
