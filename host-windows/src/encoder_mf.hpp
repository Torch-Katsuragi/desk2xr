#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <codecapi.h>
#include <strmif.h>
#include <winrt/base.h>

#include <vector>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <cstdio>

namespace kokage {

struct EncodedFrame {
    std::vector<uint8_t> data;
    uint16_t width = 0;
    uint16_t height = 0;
    uint64_t pts_us = 0;
    bool is_keyframe = false;
    bool resolution_changed = false;
};

class VideoEncoderMF {
public:
    ~VideoEncoderMF() { shutdown(); }

    bool init(ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext,
              uint32_t srcW, uint32_t srcH, uint32_t fps, uint32_t bitrate) {
        shutdown();

        m_device.copy_from(d3dDevice);
        m_context.copy_from(d3dContext);
        m_srcW = srcW;
        m_srcH = srcH;
        m_encW = std::max<uint32_t>(256, srcW & ~1u);
        m_encH = std::max<uint32_t>(256, srcH & ~1u);
        m_fps = std::max<uint32_t>(1, fps);
        m_bitrate = std::max<uint32_t>(1000000, bitrate);

        if (!init_video_processor()) {
            std::fprintf(stderr, "[encoder] init_video_processor failed\n");
            return false;
        }

        if (init_mft(true)) {
            m_isHardware = true;
            return true;
        }
        std::fprintf(stderr, "[encoder] Hardware MFT failed, falling back to software MFT\n");
        shutdown_mft();
        if (init_mft(false)) {
            m_isHardware = false;
            return true;
        }
        std::fprintf(stderr, "[encoder] Software MFT also failed\n");
        shutdown();
        return false;
    }

    void shutdown() {
        shutdown_mft();
        m_vpOutView = nullptr;
        m_vpInView = nullptr;
        m_vp = nullptr;
        m_vpEnum = nullptr;
        m_videoCtx = nullptr;
        m_videoDev = nullptr;
        m_nv12Tex = nullptr;
        m_stagingNv12 = nullptr;
        m_context = nullptr;
        m_device = nullptr;
        m_sps.clear();
        m_pps.clear();
    }

    bool is_hardware() const { return m_isHardware; }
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

        process_annexb_nals(rawAnnexB, outFrame);
        outFrame.width = static_cast<uint16_t>(m_encW);
        outFrame.height = static_cast<uint16_t>(m_encH);
        outFrame.pts_us = ptsUs;
        return !outFrame.data.empty();
    }

private:
    void shutdown_mft() {
        if (m_mft) {
            try { m_mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0); } catch (...) {}
            try { m_mft->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0); } catch (...) {}
        }
        m_eventGen = nullptr;
        m_codecApi = nullptr;
        m_mft = nullptr;
        m_dxgiMgr = nullptr;
        m_useD3DManager = false;
        m_isAsync = false;
        m_pendingNeedInput = 0;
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
        desc.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;

        if (FAILED(m_videoDev->CreateVideoProcessorEnumerator(&desc, m_vpEnum.put()))) return false;
        if (FAILED(m_videoDev->CreateVideoProcessor(m_vpEnum.get(), 0, m_vp.put()))) return false;

        D3D11_TEXTURE2D_DESC td{};
        td.Width = m_encW;
        td.Height = m_encH;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_NV12;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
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
        if (texW != m_lastInW || texH != m_lastInH || !m_vpInView) {
            m_vpInView = nullptr;
            m_lastInW = texW;
            m_lastInH = texH;
        }
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivDesc{};
        ivDesc.FourCC = 0;
        ivDesc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        ivDesc.Texture2D.MipSlice = 0;
        ivDesc.Texture2D.ArraySlice = 0;
        winrt::com_ptr<ID3D11VideoProcessorInputView> inView;
        if (FAILED(m_videoDev->CreateVideoProcessorInputView(bgraTex, m_vpEnum.get(), &ivDesc, inView.put()))) {
            return false;
        }

        RECT srcRect{ 0, 0, static_cast<LONG>(texW), static_cast<LONG>(texH) };
        RECT dstRect{ 0, 0, static_cast<LONG>(m_encW), static_cast<LONG>(m_encH) };
        m_videoCtx->VideoProcessorSetStreamSourceRect(m_vp.get(), 0, TRUE, &srcRect);
        m_videoCtx->VideoProcessorSetStreamDestRect(m_vp.get(), 0, TRUE, &dstRect);

        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable = TRUE;
        stream.pInputSurface = inView.get();
        HRESULT hr = m_videoCtx->VideoProcessorBlt(m_vp.get(), m_vpOutView.get(), 0, 1, &stream);
        return SUCCEEDED(hr);
    }

    bool init_mft(bool tryHardware) {
        MFT_REGISTER_TYPE_INFO outInfo{ MFMediaType_Video, MFVideoFormat_H264 };
        UINT32 flags = tryHardware
            ? (MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER)
            : (MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_ASYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER);

        IMFActivate** activates = nullptr;
        UINT32 count = 0;
        HRESULT hr = MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, flags, nullptr, &outInfo, &activates, &count);
        if (FAILED(hr) || count == 0) {
            if (activates) CoTaskMemFree(activates);
            return false;
        }

        bool ok = false;
        for (UINT32 i = 0; i < count; ++i) {
            winrt::com_ptr<IMFTransform> candidate;
            if (SUCCEEDED(activates[i]->ActivateObject(IID_PPV_ARGS(candidate.put()))) && candidate) {
                if (configure_mft(candidate.get(), tryHardware)) {
                    m_mft = candidate;
                    ok = true;
                    break;
                }
            }
            activates[i]->ShutdownObject();
        }

        for (UINT32 i = 0; i < count; ++i) {
            activates[i]->Release();
        }
        CoTaskMemFree(activates);
        return ok;
    }

    bool configure_mft(IMFTransform* mft, bool tryHardware) {
        winrt::com_ptr<IMFAttributes> attrs;
        if (SUCCEEDED(mft->GetAttributes(attrs.put()))) {
            UINT32 asyncVal = 0;
            if (SUCCEEDED(attrs->GetUINT32(MF_TRANSFORM_ASYNC, &asyncVal)) && asyncVal == 1) {
                attrs->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, 1);
                m_isAsync = true;
                mft->QueryInterface(IID_PPV_ARGS(m_eventGen.put()));
            } else {
                m_isAsync = false;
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
        if (m_codecApi) {
            VARIANT v{};
            VariantInit(&v);
            v.vt = VT_BOOL;
            v.boolVal = VARIANT_TRUE;
            m_codecApi->SetValue(&CODECAPI_AVLowLatencyMode, &v);

            VariantInit(&v);
            v.vt = VT_UI4;
            v.ulVal = m_fps;
            m_codecApi->SetValue(&CODECAPI_AVEncMPVGOPSize, &v);

            VariantInit(&v);
            v.vt = VT_UI4;
            v.ulVal = eAVEncCommonRateControlMode_CBR;
            m_codecApi->SetValue(&CODECAPI_AVEncCommonRateControlMode, &v);

            VariantInit(&v);
            v.vt = VT_UI4;
            v.ulVal = m_bitrate;
            m_codecApi->SetValue(&CODECAPI_AVEncCommonMeanBitRate, &v);
        }

        // Set Output Type FIRST
        winrt::com_ptr<IMFMediaType> outType;
        if (FAILED(MFCreateMediaType(outType.put()))) return false;
        outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        outType->SetUINT32(MF_MT_AVG_BITRATE, m_bitrate);
        MFSetAttributeSize(outType.get(), MF_MT_FRAME_SIZE, m_encW, m_encH);
        MFSetAttributeRatio(outType.get(), MF_MT_FRAME_RATE, m_fps, 1);
        outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        outType->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);

        if (FAILED(mft->SetOutputType(0, outType.get(), 0))) {
            outType->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Base);
            if (FAILED(mft->SetOutputType(0, outType.get(), 0))) return false;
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
        for (int tries = 0; tries < 64; ++tries) {
            winrt::com_ptr<IMFMediaEvent> ev;
            if (FAILED(m_eventGen->GetEvent(0, ev.put()))) return false;
            MediaEventType met = MEUnknown;
            ev->GetType(&met);
            if (met == METransformNeedInput) {
                return true;
            }
            if (met == METransformHaveOutput) {
                // Drain stray output
                std::vector<uint8_t> discard;
                pull_one_output(discard);
            }
        }
        return false;
    }

    bool drain_async_output(std::vector<uint8_t>& out) {
        if (!m_eventGen) return false;
        for (int tries = 0; tries < 64; ++tries) {
            winrt::com_ptr<IMFMediaEvent> ev;
            if (FAILED(m_eventGen->GetEvent(0, ev.put()))) return false;
            MediaEventType met = MEUnknown;
            ev->GetType(&met);
            if (met == METransformNeedInput) {
                m_pendingNeedInput++;
            } else if (met == METransformHaveOutput) {
                pull_one_output(out);
                return !out.empty();
            }
        }
        return false;
    }

    void drain_sync_output(std::vector<uint8_t>& out) {
        while (pull_one_output(out)) {}
    }

    bool pull_one_output(std::vector<uint8_t>& out) {
        MFT_OUTPUT_DATA_BUFFER odb{};
        winrt::com_ptr<IMFSample> localSample;
        if (!m_mftProvidesOutput) {
            if (FAILED(MFCreateSample(localSample.put()))) return false;
            winrt::com_ptr<IMFMediaBuffer> buf;
            if (FAILED(MFCreateMemoryBuffer(m_outBufMinSize, buf.put()))) return false;
            localSample->AddBuffer(buf.get());
            odb.pSample = localSample.get();
        }
        DWORD status = 0;
        HRESULT hr = m_mft->ProcessOutput(0, 1, &odb, &status);
        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
            if (odb.pEvents) odb.pEvents->Release();
            return false;
        }
        if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
            winrt::com_ptr<IMFMediaType> newType;
            if (SUCCEEDED(m_mft->GetOutputAvailableType(0, 0, newType.put()))) {
                m_mft->SetOutputType(0, newType.get(), 0);
            }
            if (odb.pEvents) odb.pEvents->Release();
            return true;
        }
        if (FAILED(hr)) {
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

    void process_annexb_nals(const std::vector<uint8_t>& raw, EncodedFrame& outFrame) {
        outFrame.data.clear();
        outFrame.is_keyframe = false;

        // Locate Annex-B start codes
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

        bool hasSps = false;
        bool hasPps = false;
        bool hasIdr = false;

        for (size_t idx = 0; idx < starts.size(); ++idx) {
            size_t s = starts[idx];
            size_t scLen = (raw[s + 2] == 1) ? 3 : 4;
            size_t e = (idx + 1 < starts.size()) ? starts[idx + 1] : raw.size();
            if (s + scLen >= e) continue;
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

        if (hasIdr) {
            outFrame.is_keyframe = true;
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

    uint32_t m_srcW = 0, m_srcH = 0;
    uint32_t m_encW = 0, m_encH = 0;
    uint32_t m_lastInW = 0, m_lastInH = 0;
    uint32_t m_fps = 60;
    uint32_t m_bitrate = 40000000;
    bool m_isHardware = false;
    bool m_useD3DManager = false;
    bool m_isAsync = false;
    bool m_mftProvidesOutput = false;
    DWORD m_outBufMinSize = 262144;
    int m_pendingNeedInput = 0;

    std::vector<uint8_t> m_sps;
    std::vector<uint8_t> m_pps;
};

} // namespace kokage
