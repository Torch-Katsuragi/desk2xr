#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <winrt/base.h>

#include "nvEncodeAPI.h"
#include "encoder_mf.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace desk2xr {

class VideoEncoderNVENC {
public:
    ~VideoEncoderNVENC() { shutdown(); }

    bool init(ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext,
              uint32_t srcW, uint32_t srcH, uint32_t fps, uint32_t bitrate,
              bool preferHevc = true, bool prefer10Bit = false, uint32_t maxEdge = 0) {
        VideoCodecPref pref = VideoCodecPref::H264;
        if (preferHevc && prefer10Bit) pref = VideoCodecPref::HEVC_10;
        else if (preferHevc) pref = VideoCodecPref::HEVC_8;
        return init(d3dDevice, d3dContext, srcW, srcH, fps, bitrate, pref, maxEdge);
    }

    bool init(ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext,
              uint32_t srcW, uint32_t srcH, uint32_t fps, uint32_t bitrate,
              VideoCodecPref codecPref,
              uint32_t maxEdge = 0,
              bool broadcastCbrClosedGop = false) {
        shutdown();
        if (!d3dDevice || !d3dContext) return false;
        m_broadcastMode = broadcastCbrClosedGop;

        m_dll = LoadLibraryW(L"nvEncodeAPI64.dll");
        if (!m_dll) return false;

        using PFN_GetMaxVer = NVENCSTATUS(NVENCAPI*)(uint32_t*);
        using PFN_CreateInst = NVENCSTATUS(NVENCAPI*)(NV_ENCODE_API_FUNCTION_LIST*);

        auto pGetMaxVer = reinterpret_cast<PFN_GetMaxVer>(GetProcAddress(m_dll, "NvEncodeAPIGetMaxSupportedVersion"));
        auto pCreateInst = reinterpret_cast<PFN_CreateInst>(GetProcAddress(m_dll, "NvEncodeAPICreateInstance"));
        if (!pGetMaxVer || !pCreateInst) {
            shutdown();
            return false;
        }

        uint32_t maxVer = 0;
        if (pGetMaxVer(&maxVer) != NV_ENC_SUCCESS) {
            shutdown();
            return false;
        }
        uint32_t reqVer = (NVENCAPI_MAJOR_VERSION << 4) | NVENCAPI_MINOR_VERSION;
        if (maxVer < reqVer) {
            shutdown();
            return false;
        }

        std::memset(&m_fn, 0, sizeof(m_fn));
        m_fn.version = NV_ENCODE_API_FUNCTION_LIST_VER;
        if (pCreateInst(&m_fn) != NV_ENC_SUCCESS || !m_fn.nvEncOpenEncodeSessionEx) {
            shutdown();
            return false;
        }

        m_device.copy_from(d3dDevice);
        m_context.copy_from(d3dContext);
        m_srcW = srcW;
        m_srcH = srcH;
        compute_scaled_encode_size(srcW, srcH, maxEdge, m_encW, m_encH);
        m_fps = std::max<uint32_t>(1, fps);
        m_bitrate = std::max<uint32_t>(1000000, bitrate);

        if (!m_ostProc.init(m_device.get(), m_context.get())) {
            DESK2XR_LOG_WARN("[nvenc] OstFusedGpuProcessor init failed; using direct copy / VideoProcessorBlt");
        }

        if (!open_nvenc_session()) {
            shutdown();
            return false;
        }

        const bool wantAv1 = codec_pref_is_av1(codecPref);
        const bool wantHevc10 = (codecPref == VideoCodecPref::HEVC_10);
        const bool wantHevc = wantAv1 || codec_pref_is_hevc(codecPref);

        if (wantAv1) {
            if (try_init_codec(VideoCodecPref::AV1_8, false)) {
                m_isAv1 = true;
                m_isHevc = false;
                m_is10Bit = false;
                m_name = "NVENC Direct D3D11 AV1";
                return true;
            }
            DESK2XR_LOG_WARN("[nvenc] AV1 encoder init unsupported/failed; falling back to HEVC");
            if (!reopen_nvenc_session()) {
                shutdown();
                return false;
            }
        }

        if (wantHevc10) {
            if (try_init_codec(VideoCodecPref::HEVC_10, false)) {
                m_isAv1 = false;
                m_isHevc = true;
                m_is10Bit = true;
                m_name = "NVENC Direct D3D11 10-bit";
                return true;
            }
            if (reopen_nvenc_session() && try_init_codec(VideoCodecPref::HEVC_10, true)) {
                m_isAv1 = false;
                m_isHevc = true;
                m_is10Bit = true;
                m_name = "NVENC Direct D3D11 10-bit";
                return true;
            }
            if (!reopen_nvenc_session()) {
                shutdown();
                return false;
            }
        }
        if (wantHevc) {
            if (try_init_codec(VideoCodecPref::HEVC_8, false)) {
                m_isAv1 = false;
                m_isHevc = true;
                m_is10Bit = false;
                m_name = "NVENC Direct D3D11";
                return true;
            }
            if (!reopen_nvenc_session()) {
                shutdown();
                return false;
            }
        }
        if (try_init_codec(VideoCodecPref::H264, false)) {
            m_isAv1 = false;
            m_isHevc = false;
            m_is10Bit = false;
            m_name = "NVENC Direct D3D11";
            return true;
        }

        shutdown();
        return false;
    }

    void shutdown() {
        close_nvenc_session();
        m_ostProc.shutdown();
        m_vpInView = nullptr;
        m_vpOutView = nullptr;
        m_vp = nullptr;
        m_vpEnum = nullptr;
        m_videoCtx = nullptr;
        m_videoDev = nullptr;
        m_lastVpInTex = nullptr;
        m_lastVpW = 0;
        m_lastVpH = 0;
        m_use10BitSurface = false;
        m_useVp = false;
        m_isAv1 = false;
        m_inputTex = nullptr;
        m_context = nullptr;
        m_device = nullptr;
        if (m_dll) {
            FreeLibrary(m_dll);
            m_dll = nullptr;
        }
        std::memset(&m_fn, 0, sizeof(m_fn));
        m_isHevc = false;
        m_is10Bit = false;
        m_firstFrame = true;
        m_inPolishMode = false;
        m_forceIdr.store(false);
    }

    bool is_hardware() const { return m_enc != nullptr; }
    bool is_hevc() const { return m_isHevc; }
    bool is_10bit() const { return m_is10Bit; }
    bool is_av1() const { return m_isAv1; }
    const std::string& encoder_name() const { return m_name; }
    uint32_t enc_width() const { return m_encW; }
    uint32_t enc_height() const { return m_encH; }
    uint32_t src_width() const { return m_srcW; }
    uint32_t src_height() const { return m_srcH; }

    void force_keyframe() { m_forceIdr.store(true); }

    bool reconfigure_bitrate_fps(uint32_t newBitrate, uint32_t newFps) {
        if (!m_enc || !m_fn.nvEncReconfigureEncoder) return false;
        m_bitrate = std::max<uint32_t>(1000000, newBitrate);
        m_fps = std::max<uint32_t>(1, newFps);
        m_inPolishMode = false;

        apply_rc_params(m_encodeConfig, m_bitrate, m_fps, m_isHevc, m_broadcastMode);
        m_initParams.frameRateNum = m_fps;
        m_initParams.frameRateDen = 1;

        NV_ENC_RECONFIGURE_PARAMS reconf{};
        reconf.version = NV_ENC_RECONFIGURE_PARAMS_VER;
        reconf.reInitEncodeParams = m_initParams;
        reconf.resetEncoder = 0;
        reconf.forceIDR = 0;
        return m_fn.nvEncReconfigureEncoder(m_enc, &reconf) == NV_ENC_SUCCESS;
    }

    bool set_polish_mode(bool polish) {
        if (!m_enc || !m_fn.nvEncReconfigureEncoder || m_broadcastMode) return false;
        if (polish == m_inPolishMode) return true;
        if (polish) {
            NV_ENC_CONFIG polishCfg = m_encodeConfig;
            NV_ENC_INITIALIZE_PARAMS polishInit = m_initParams;
            polishInit.encodeConfig = &polishCfg;
            uint32_t polishBr = std::clamp<uint32_t>(m_bitrate * 2u, 24000000u, 140000000u);
            apply_rc_params(polishCfg, polishBr, 5u, m_isHevc || m_isAv1, false);
            polishCfg.rcParams.enableMinQP = 1;
            polishCfg.rcParams.minQP = NV_ENC_QP{ 12, 12, 12 };
            polishCfg.rcParams.enableMaxQP = 1;
            polishCfg.rcParams.maxQP = (m_isHevc || m_isAv1)
                ? NV_ENC_QP{ 18, 18, 18 }
                : NV_ENC_QP{ 17, 17, 17 };
            polishInit.frameRateNum = 5u;
            polishInit.frameRateDen = 1u;

            NV_ENC_RECONFIGURE_PARAMS reconf{};
            reconf.version = NV_ENC_RECONFIGURE_PARAMS_VER;
            reconf.reInitEncodeParams = polishInit;
            reconf.resetEncoder = 0;
            reconf.forceIDR = 0;
            if (m_fn.nvEncReconfigureEncoder(m_enc, &reconf) != NV_ENC_SUCCESS) {
                polishCfg.rcParams.enableMaxQP = 0;
                reconf.reInitEncodeParams = polishInit;
                if (m_fn.nvEncReconfigureEncoder(m_enc, &reconf) != NV_ENC_SUCCESS) {
                    return false;
                }
            }
            m_inPolishMode = true;
            return true;
        }
        apply_rc_params(m_encodeConfig, m_bitrate, m_fps, m_isHevc || m_isAv1, m_broadcastMode);
        m_initParams.encodeConfig = &m_encodeConfig;
        m_initParams.frameRateNum = m_fps;
        m_initParams.frameRateDen = 1u;
        NV_ENC_RECONFIGURE_PARAMS reconf{};
        reconf.version = NV_ENC_RECONFIGURE_PARAMS_VER;
        reconf.reInitEncodeParams = m_initParams;
        reconf.resetEncoder = 0;
        reconf.forceIDR = 0;
        bool ok = (m_fn.nvEncReconfigureEncoder(m_enc, &reconf) == NV_ENC_SUCCESS);
        m_inPolishMode = false;
        return ok;
    }

    ID3D11Texture2D* direct_bgra_input_texture(uint32_t expectedW, uint32_t expectedH) const {
        if (!m_enc || !m_inputTex || !m_registeredRes || !m_bitstreamBuf) return nullptr;
        if (m_use10BitSurface || m_useVp) return nullptr;
        if (expectedW == 0 || expectedH == 0 || expectedW != m_encW || expectedH != m_encH) return nullptr;
        if (expectedW != m_srcW || expectedH != m_srcH) return nullptr;
        return m_inputTex.get();
    }

    bool encode_precopied_input(uint64_t ptsUs, EncodedFrame& outFrame) {
        if (!m_enc || !m_inputTex || !m_registeredRes || !m_bitstreamBuf) return false;
        return submit_registered_input(ptsUs, outFrame);
    }

    bool encode_bgra(ID3D11Texture2D* bgraTex, uint32_t texW, uint32_t texH,
                     uint64_t ptsUs, EncodedFrame& outFrame) {
        if (!m_enc || !m_inputTex || !m_registeredRes || !m_bitstreamBuf || !bgraTex) return false;
        if (texW == 0 || texH == 0) return false;

        if (bgraTex != m_inputTex.get()) {
            ID3D11Texture2D* srcForInput = bgraTex;
            uint32_t srcW = texW;
            uint32_t srcH = texH;
            if (m_ostProc.is_initialized() && (texW != m_encW || texH != m_encH)) {
                if (ID3D11Texture2D* gpuOut = m_ostProc.render_to_rgb(bgraTex, texW, texH, m_encW, m_encH)) {
                    srcForInput = gpuOut;
                    srcW = m_encW;
                    srcH = m_encH;
                }
            }

            if (m_use10BitSurface || srcW != m_encW || srcH != m_encH) {
                if (!convert_bgra_with_vp(srcForInput, srcW, srcH)) {
                    return false;
                }
            } else {
                uint32_t copyW = std::min(srcW, m_encW);
                uint32_t copyH = std::min(srcH, m_encH);
                if (copyW == 0 || copyH == 0) return false;
                D3D11_BOX box{ 0, 0, 0, copyW, copyH, 1 };
                m_context->CopySubresourceRegion(m_inputTex.get(), 0, 0, 0, 0, srcForInput, 0, &box);
            }
        }
        return submit_registered_input(ptsUs, outFrame);
    }

private:
    bool submit_registered_input(uint64_t ptsUs, EncodedFrame& outFrame) {
        NV_ENC_MAP_INPUT_RESOURCE mapRes{};
        mapRes.version = NV_ENC_MAP_INPUT_RESOURCE_VER;
        mapRes.registeredResource = m_registeredRes;
        if (m_fn.nvEncMapInputResource(m_enc, &mapRes) != NV_ENC_SUCCESS) {
            return false;
        }

        struct AutoUnmap {
            NV_ENCODE_API_FUNCTION_LIST& fn;
            void* enc;
            NV_ENC_INPUT_PTR ptr;
            ~AutoUnmap() {
                if (ptr && fn.nvEncUnmapInputResource) fn.nvEncUnmapInputResource(enc, ptr);
            }
        } unmapGuard{ m_fn, m_enc, mapRes.mappedResource };

        bool idr = m_firstFrame || m_forceIdr.exchange(false);
        NV_ENC_PIC_PARAMS pic{};
        pic.version = NV_ENC_PIC_PARAMS_VER;
        pic.inputWidth = m_encW;
        pic.inputHeight = m_encH;
        pic.inputPitch = 0;
        pic.inputBuffer = mapRes.mappedResource;
        pic.outputBitstream = m_bitstreamBuf;
        pic.bufferFmt = mapRes.mappedBufferFmt;
        pic.pictureStruct = NV_ENC_PIC_STRUCT_FRAME;
        pic.inputTimeStamp = ptsUs;
        if (idr) {
            pic.encodePicFlags = NV_ENC_PIC_FLAG_FORCEIDR | NV_ENC_PIC_FLAG_OUTPUT_SPSPPS;
        }

        NVENCSTATUS st = m_fn.nvEncEncodePicture(m_enc, &pic);
        if (st != NV_ENC_SUCCESS) {
            return false;
        }

        NV_ENC_LOCK_BITSTREAM lockBs{};
        lockBs.version = NV_ENC_LOCK_BITSTREAM_VER;
        lockBs.outputBitstream = m_bitstreamBuf;
        if (m_fn.nvEncLockBitstream(m_enc, &lockBs) != NV_ENC_SUCCESS) {
            return false;
        }

        outFrame.data.resize(lockBs.bitstreamSizeInBytes);
        if (lockBs.bitstreamSizeInBytes > 0 && lockBs.bitstreamBufferPtr) {
            std::memcpy(outFrame.data.data(), lockBs.bitstreamBufferPtr, lockBs.bitstreamSizeInBytes);
        }
        bool isKey = (lockBs.pictureType == NV_ENC_PIC_TYPE_IDR || lockBs.pictureType == NV_ENC_PIC_TYPE_I);
        m_fn.nvEncUnlockBitstream(m_enc, m_bitstreamBuf);

        if (m_isAv1 && !outFrame.data.empty()) {
            bool av1Key = false;
            auto norm = BitstreamParser::normalize_av1_packet(outFrame.data.data(), outFrame.data.size(), av1Key);
            if (!norm.empty()) {
                outFrame.data = std::move(norm);
                isKey = isKey || av1Key;
            }
        }

        m_firstFrame = false;
        outFrame.width = static_cast<uint16_t>(m_encW);
        outFrame.height = static_cast<uint16_t>(m_encH);
        outFrame.pts_us = ptsUs;
        outFrame.is_keyframe = isKey;
        outFrame.is_hevc = m_isHevc;
        outFrame.is_10bit = m_is10Bit;
        outFrame.is_av1 = m_isAv1;
        return !outFrame.data.empty();
    }
    bool open_nvenc_session() {
        if (!m_fn.nvEncOpenEncodeSessionEx || !m_device) return false;
        NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS sessionParams{};
        sessionParams.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
        sessionParams.deviceType = NV_ENC_DEVICE_TYPE_DIRECTX;
        sessionParams.device = m_device.get();
        sessionParams.apiVersion = NVENCAPI_VERSION;
        return m_fn.nvEncOpenEncodeSessionEx(&sessionParams, &m_enc) == NV_ENC_SUCCESS && m_enc != nullptr;
    }

    void close_nvenc_session() {
        if (m_enc && m_fn.nvEncDestroyEncoder) {
            if (m_bitstreamBuf && m_fn.nvEncDestroyBitstreamBuffer) {
                m_fn.nvEncDestroyBitstreamBuffer(m_enc, m_bitstreamBuf);
                m_bitstreamBuf = nullptr;
            }
            if (m_registeredRes && m_fn.nvEncUnregisterResource) {
                m_fn.nvEncUnregisterResource(m_enc, m_registeredRes);
                m_registeredRes = nullptr;
            }
            m_fn.nvEncDestroyEncoder(m_enc);
            m_enc = nullptr;
        }
        m_inputTex = nullptr;
        m_vpInView = nullptr;
        m_vpOutView = nullptr;
        m_vp = nullptr;
        m_vpEnum = nullptr;
        m_videoCtx = nullptr;
        m_videoDev = nullptr;
        m_lastVpInTex = nullptr;
        m_lastVpW = 0;
        m_lastVpH = 0;
    }

    bool reopen_nvenc_session() {
        close_nvenc_session();
        return open_nvenc_session();
    }

    bool supports_10bit_hevc() {
        if (!m_enc || !m_fn.nvEncGetEncodeCaps) return false;
        NV_ENC_CAPS_PARAM capsParam{};
        capsParam.version = NV_ENC_CAPS_PARAM_VER;
        capsParam.capsToQuery = NV_ENC_CAPS_SUPPORT_10BIT_ENCODE;
        int val = 0;
        if (m_fn.nvEncGetEncodeCaps(m_enc, NV_ENC_CODEC_HEVC_GUID, &capsParam, &val) != NV_ENC_SUCCESS) {
            return false;
        }
        return val > 0;
    }

    bool init_video_processor_for_input() {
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

        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovDesc{};
        ovDesc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        ovDesc.Texture2D.MipSlice = 0;
        if (FAILED(m_videoDev->CreateVideoProcessorOutputView(m_inputTex.get(), m_vpEnum.get(), &ovDesc, m_vpOutView.put()))) {
            return false;
        }
        return true;
    }

    bool convert_bgra_with_vp(ID3D11Texture2D* bgraTex, uint32_t texW, uint32_t texH) {
        if (!m_videoDev || !m_videoCtx || !m_vp || !m_vpEnum || !m_vpOutView) return false;
        if (bgraTex != m_lastVpInTex || texW != m_lastVpW || texH != m_lastVpH || !m_vpInView) {
            m_vpInView = nullptr;
            D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivDesc{};
            ivDesc.FourCC = 0;
            ivDesc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
            ivDesc.Texture2D.MipSlice = 0;
            if (FAILED(m_videoDev->CreateVideoProcessorInputView(bgraTex, m_vpEnum.get(), &ivDesc, m_vpInView.put()))) {
                m_lastVpInTex = nullptr;
                return false;
            }
            m_lastVpInTex = bgraTex;
            m_lastVpW = texW;
            m_lastVpH = texH;
        }
        RECT srcRect{ 0, 0, static_cast<LONG>(texW), static_cast<LONG>(texH) };
        RECT dstRect{ 0, 0, static_cast<LONG>(m_encW), static_cast<LONG>(m_encH) };
        m_videoCtx->VideoProcessorSetStreamSourceRect(m_vp.get(), 0, TRUE, &srcRect);
        m_videoCtx->VideoProcessorSetStreamDestRect(m_vp.get(), 0, TRUE, &dstRect);

        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable = TRUE;
        stream.pInputSurface = m_vpInView.get();
        return SUCCEEDED(m_videoCtx->VideoProcessorBlt(m_vp.get(), m_vpOutView.get(), 0, 1, &stream));
    }

    static void apply_rc_params(NV_ENC_CONFIG& cfg, uint32_t bitrate, uint32_t fps, bool isHevc, bool broadcastMode = false) {
        if (broadcastMode) {
            cfg.rcParams.rateControlMode = NV_ENC_PARAMS_RC_CBR;
            cfg.rcParams.averageBitRate = bitrate;
            cfg.rcParams.maxBitRate = bitrate;
            cfg.rcParams.vbvBufferSize = bitrate * 2u;
            cfg.rcParams.vbvInitialDelay = bitrate;
            cfg.rcParams.zeroReorderDelay = 1;
            cfg.rcParams.multiPass = NV_ENC_MULTI_PASS_DISABLED;
            cfg.rcParams.enableMinQP = 0;
            cfg.rcParams.enableAQ = 1;
            return;
        }
        cfg.rcParams.rateControlMode = NV_ENC_PARAMS_RC_VBR;
        cfg.rcParams.averageBitRate = std::max<uint32_t>(1000000u, static_cast<uint32_t>(static_cast<uint64_t>(bitrate) * 3ULL / 4ULL));
        cfg.rcParams.maxBitRate = bitrate;
        uint32_t vbv = std::max<uint32_t>(static_cast<uint32_t>(static_cast<uint64_t>(bitrate) * 5ULL / (4ULL * std::max<uint32_t>(1u, fps))), 250000u);
        cfg.rcParams.vbvBufferSize = vbv;
        cfg.rcParams.vbvInitialDelay = vbv;
        cfg.rcParams.zeroReorderDelay = 1;
        cfg.rcParams.multiPass = NV_ENC_MULTI_PASS_DISABLED;
        cfg.rcParams.enableMinQP = 1;
        cfg.rcParams.minQP = isHevc ? NV_ENC_QP{ 19, 19, 19 } : NV_ENC_QP{ 18, 18, 18 };
        cfg.rcParams.enableAQ = 1;
    }

    bool try_init_codec(VideoCodecPref codec, bool use10BitSurface) {
        const bool useAv1 = codec_pref_is_av1(codec);
        const bool useHevc = codec_pref_is_hevc(codec);
        const bool use10Bit = codec_pref_is_10bit(codec);
        if (useHevc && use10Bit && !supports_10bit_hevc()) {
            return false;
        }
        GUID codecGuid = useAv1 ? NV_ENC_CODEC_AV1_GUID : (useHevc ? NV_ENC_CODEC_HEVC_GUID : NV_ENC_CODEC_H264_GUID);
        GUID presetGuid = NV_ENC_PRESET_P1_GUID;

        NV_ENC_PRESET_CONFIG presetCfg{};
        presetCfg.version = NV_ENC_PRESET_CONFIG_VER;
        presetCfg.presetCfg.version = NV_ENC_CONFIG_VER;
        if (m_fn.nvEncGetEncodePresetConfigEx(
                m_enc, codecGuid, presetGuid, NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY, &presetCfg) != NV_ENC_SUCCESS) {
            presetGuid = NV_ENC_PRESET_P2_GUID;
            std::memset(&presetCfg, 0, sizeof(presetCfg));
            presetCfg.version = NV_ENC_PRESET_CONFIG_VER;
            presetCfg.presetCfg.version = NV_ENC_CONFIG_VER;
            if (m_fn.nvEncGetEncodePresetConfigEx(
                    m_enc, codecGuid, presetGuid, NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY, &presetCfg) != NV_ENC_SUCCESS) {
                return false;
            }
        }

        m_encodeConfig = presetCfg.presetCfg;
        m_encodeConfig.version = NV_ENC_CONFIG_VER;
        m_encodeConfig.frameIntervalP = 1;
        m_encodeConfig.gopLength = m_broadcastMode ? (m_fps * 2u) : NVENC_INFINITE_GOPLENGTH;
        apply_rc_params(m_encodeConfig, m_bitrate, m_fps, useHevc || useAv1, m_broadcastMode);

        if (useAv1) {
            m_encodeConfig.profileGUID = NV_ENC_AV1_PROFILE_MAIN_GUID;
            auto& av1 = m_encodeConfig.encodeCodecConfig.av1Config;
            av1.level = NV_ENC_LEVEL_AV1_AUTOSELECT;
            av1.tier = NV_ENC_TIER_AV1_0;
            av1.outputAnnexBFormat = 0;
            av1.disableSeqHdr = 0;
            av1.repeatSeqHdr = 1;
            av1.chromaFormatIDC = 1;
            av1.idrPeriod = NVENC_INFINITE_GOPLENGTH;
            av1.maxNumRefFramesInDPB = 2;
            av1.numFwdRefs = static_cast<NV_ENC_NUM_REF_FRAMES>(1);
            av1.inputBitDepth = NV_ENC_BIT_DEPTH_8;
            av1.outputBitDepth = NV_ENC_BIT_DEPTH_8;
            av1.colorPrimaries = NV_ENC_VUI_COLOR_PRIMARIES_BT709;
            av1.transferCharacteristics = NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709;
            av1.matrixCoefficients = NV_ENC_VUI_MATRIX_COEFFS_BT709;
            av1.colorRange = 0;
            av1.chromaSamplePosition = 0;
        } else if (useHevc) {
            m_encodeConfig.profileGUID = use10Bit ? NV_ENC_HEVC_PROFILE_MAIN10_GUID : NV_ENC_HEVC_PROFILE_MAIN_GUID;
            auto& hevc = m_encodeConfig.encodeCodecConfig.hevcConfig;
            hevc.idrPeriod = NVENC_INFINITE_GOPLENGTH;
            hevc.repeatSPSPPS = 1;
            hevc.sliceMode = 3;
            hevc.sliceModeData = 4;
            hevc.chromaFormatIDC = 1;
            hevc.maxNumRefFramesInDPB = 2;
            hevc.outputBitDepth = use10Bit ? NV_ENC_BIT_DEPTH_10 : NV_ENC_BIT_DEPTH_8;
            hevc.inputBitDepth = (use10Bit && use10BitSurface) ? NV_ENC_BIT_DEPTH_10 : NV_ENC_BIT_DEPTH_8;
            hevc.hevcVUIParameters.videoSignalTypePresentFlag = 1;
            hevc.hevcVUIParameters.colourDescriptionPresentFlag = 1;
            hevc.hevcVUIParameters.colourPrimaries = NV_ENC_VUI_COLOR_PRIMARIES_BT709;
            hevc.hevcVUIParameters.transferCharacteristics = NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709;
            hevc.hevcVUIParameters.colourMatrix = NV_ENC_VUI_MATRIX_COEFFS_BT709;
        } else {
            m_encodeConfig.profileGUID = NV_ENC_H264_PROFILE_HIGH_GUID;
            auto& h264 = m_encodeConfig.encodeCodecConfig.h264Config;
            h264.idrPeriod = m_broadcastMode ? (m_fps * 2u) : NVENC_INFINITE_GOPLENGTH;
            h264.repeatSPSPPS = 1;
            h264.sliceMode = m_broadcastMode ? 0 : 3;
            h264.sliceModeData = m_broadcastMode ? 0 : 4;
            h264.chromaFormatIDC = 1;
            h264.maxNumRefFrames = m_broadcastMode ? 2 : 1;
            h264.h264VUIParameters.videoSignalTypePresentFlag = 1;
            h264.h264VUIParameters.colourDescriptionPresentFlag = 1;
            h264.h264VUIParameters.colourPrimaries = NV_ENC_VUI_COLOR_PRIMARIES_BT709;
            h264.h264VUIParameters.transferCharacteristics = NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709;
            h264.h264VUIParameters.colourMatrix = NV_ENC_VUI_MATRIX_COEFFS_BT709;
        }

        std::memset(&m_initParams, 0, sizeof(m_initParams));
        m_initParams.version = NV_ENC_INITIALIZE_PARAMS_VER;
        m_initParams.encodeGUID = codecGuid;
        m_initParams.presetGUID = presetGuid;
        m_initParams.tuningInfo = NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY;
        m_initParams.encodeWidth = m_encW;
        m_initParams.encodeHeight = m_encH;
        m_initParams.darWidth = m_encW;
        m_initParams.darHeight = m_encH;
        m_initParams.frameRateNum = m_fps;
        m_initParams.frameRateDen = 1;
        m_initParams.enablePTD = 1;
        m_initParams.encodeConfig = &m_encodeConfig;
        m_initParams.maxEncodeWidth = m_encW;
        m_initParams.maxEncodeHeight = m_encH;

        if (m_fn.nvEncInitializeEncoder(m_enc, &m_initParams) != NV_ENC_SUCCESS) {
            return false;
        }

        m_use10BitSurface = (useHevc && use10Bit && use10BitSurface);
        m_useVp = m_use10BitSurface || (m_encW != m_srcW) || (m_encH != m_srcH);
        D3D11_TEXTURE2D_DESC td{};
        td.Width = m_encW;
        td.Height = m_encH;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = m_use10BitSurface ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_inputTex.put()))) {
            return false;
        }

        if (m_useVp && !init_video_processor_for_input()) {
            return false;
        }

        NV_ENC_REGISTER_RESOURCE reg{};
        reg.version = NV_ENC_REGISTER_RESOURCE_VER;
        reg.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
        reg.width = m_encW;
        reg.height = m_encH;
        reg.pitch = 0;
        reg.resourceToRegister = m_inputTex.get();
        reg.bufferFormat = m_use10BitSurface ? NV_ENC_BUFFER_FORMAT_ABGR10 : NV_ENC_BUFFER_FORMAT_ARGB;
        reg.bufferUsage = NV_ENC_INPUT_IMAGE;
        if (m_fn.nvEncRegisterResource(m_enc, &reg) != NV_ENC_SUCCESS) {
            return false;
        }
        m_registeredRes = reg.registeredResource;

        NV_ENC_CREATE_BITSTREAM_BUFFER bs{};
        bs.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
        if (m_fn.nvEncCreateBitstreamBuffer(m_enc, &bs) != NV_ENC_SUCCESS) {
            return false;
        }
        m_bitstreamBuf = bs.bitstreamBuffer;
        m_firstFrame = true;
        return true;
    }

    HMODULE m_dll = nullptr;
    NV_ENCODE_API_FUNCTION_LIST m_fn{};
    void* m_enc = nullptr;
    winrt::com_ptr<ID3D11Device> m_device;
    winrt::com_ptr<ID3D11DeviceContext> m_context;
    winrt::com_ptr<ID3D11Texture2D> m_inputTex;
    winrt::com_ptr<ID3D11VideoDevice> m_videoDev;
    winrt::com_ptr<ID3D11VideoContext> m_videoCtx;
    winrt::com_ptr<ID3D11VideoProcessorEnumerator> m_vpEnum;
    winrt::com_ptr<ID3D11VideoProcessor> m_vp;
    winrt::com_ptr<ID3D11VideoProcessorInputView> m_vpInView;
    winrt::com_ptr<ID3D11VideoProcessorOutputView> m_vpOutView;
    ID3D11Texture2D* m_lastVpInTex = nullptr;
    uint32_t m_lastVpW = 0, m_lastVpH = 0;
    NV_ENC_REGISTERED_PTR m_registeredRes = nullptr;
    NV_ENC_OUTPUT_PTR m_bitstreamBuf = nullptr;

    NV_ENC_CONFIG m_encodeConfig{};
    NV_ENC_INITIALIZE_PARAMS m_initParams{};

    std::string m_name = "NVENC Direct D3D11";
    uint32_t m_srcW = 0, m_srcH = 0;
    uint32_t m_encW = 0, m_encH = 0;
    uint32_t m_fps = 60;
    uint32_t m_bitrate = 50000000;
    bool m_isHevc = false;
    bool m_inPolishMode = false;
    bool m_is10Bit = false;
    bool m_isAv1 = false;
    OstFusedGpuProcessor m_ostProc;
    bool m_use10BitSurface = false;
    bool m_useVp = false;
    bool m_firstFrame = true;
    bool m_broadcastMode = false;
    std::atomic<bool> m_forceIdr{ false };
};

class VideoEncoder {
public:
    bool init(ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext,
              uint32_t srcW, uint32_t srcH, uint32_t fps, uint32_t bitrate,
              const LUID* adapterLuid = nullptr, bool preferHevc = true,
              bool prefer10Bit = false, uint32_t maxEdge = 0) {
        VideoCodecPref pref = VideoCodecPref::H264;
        if (preferHevc && prefer10Bit) pref = VideoCodecPref::HEVC_10;
        else if (preferHevc) pref = VideoCodecPref::HEVC_8;
        return init(d3dDevice, d3dContext, srcW, srcH, fps, bitrate, pref, adapterLuid, maxEdge);
    }

    bool init(ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext,
              uint32_t srcW, uint32_t srcH, uint32_t fps, uint32_t bitrate,
              VideoCodecPref codecPref,
              const LUID* adapterLuid = nullptr, uint32_t maxEdge = 0,
              bool broadcastCbrClosedGop = false) {
        shutdown();
        if (m_nvenc.init(d3dDevice, d3dContext, srcW, srcH, fps, bitrate, codecPref, maxEdge, broadcastCbrClosedGop)) {
            m_useNvenc = true;
            return true;
        }
        m_nvenc.shutdown();
        if (m_mf.init(d3dDevice, d3dContext, srcW, srcH, fps, bitrate, codecPref, adapterLuid, maxEdge, broadcastCbrClosedGop)) {
            m_useNvenc = false;
            return true;
        }
        return false;
    }

    void shutdown() {
        m_nvenc.shutdown();
        m_mf.shutdown();
        m_useNvenc = false;
    }

    bool is_nvenc() const { return m_useNvenc; }
    bool is_hardware() const { return m_useNvenc ? m_nvenc.is_hardware() : m_mf.is_hardware(); }
    bool is_hevc() const { return m_useNvenc ? m_nvenc.is_hevc() : m_mf.is_hevc(); }
    bool is_10bit() const { return m_useNvenc ? m_nvenc.is_10bit() : false; }
    bool is_av1() const { return m_useNvenc ? m_nvenc.is_av1() : m_mf.is_av1(); }
    const std::string& encoder_name() const { return m_useNvenc ? m_nvenc.encoder_name() : m_mf.encoder_name(); }
    uint32_t enc_width() const { return m_useNvenc ? m_nvenc.enc_width() : m_mf.enc_width(); }
    uint32_t enc_height() const { return m_useNvenc ? m_nvenc.enc_height() : m_mf.enc_height(); }
    uint32_t src_width() const { return m_useNvenc ? m_nvenc.src_width() : m_mf.src_width(); }
    uint32_t src_height() const { return m_useNvenc ? m_nvenc.src_height() : m_mf.src_height(); }

    void force_keyframe() {
        if (m_useNvenc) m_nvenc.force_keyframe();
        else m_mf.force_keyframe();
    }

    ID3D11Texture2D* direct_bgra_input_texture(uint32_t expectedW, uint32_t expectedH) const {
        return m_useNvenc ? m_nvenc.direct_bgra_input_texture(expectedW, expectedH) : nullptr;
    }

    bool encode_precopied_input(uint64_t ptsUs, EncodedFrame& outFrame) {
        return m_useNvenc ? m_nvenc.encode_precopied_input(ptsUs, outFrame) : false;
    }

    bool encode_bgra(ID3D11Texture2D* bgraTex, uint32_t texW, uint32_t texH,
                     uint64_t ptsUs, EncodedFrame& outFrame) {
        return m_useNvenc
            ? m_nvenc.encode_bgra(bgraTex, texW, texH, ptsUs, outFrame)
            : m_mf.encode_bgra(bgraTex, texW, texH, ptsUs, outFrame);
    }

    bool reconfigure_bitrate_fps(uint32_t newBitrate, uint32_t newFps) {
        return m_useNvenc
            ? m_nvenc.reconfigure_bitrate_fps(newBitrate, newFps)
            : m_mf.reconfigure_bitrate_fps(newBitrate, newFps);
    }

    bool set_polish_mode(bool polish) {
        return m_useNvenc
            ? m_nvenc.set_polish_mode(polish)
            : m_mf.set_polish_mode(polish);
    }

private:
    VideoEncoderNVENC m_nvenc;
    VideoEncoderMF m_mf;
    bool m_useNvenc = false;
};

} // namespace desk2xr
