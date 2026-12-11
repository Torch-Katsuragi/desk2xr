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

namespace kokage {

class VideoEncoderNVENC {
public:
    ~VideoEncoderNVENC() { shutdown(); }

    bool init(ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext,
              uint32_t srcW, uint32_t srcH, uint32_t fps, uint32_t bitrate,
              bool preferHevc = true) {
        shutdown();
        if (!d3dDevice || !d3dContext) return false;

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
        m_encW = std::max<uint32_t>(256, srcW & ~1u);
        m_encH = std::max<uint32_t>(256, srcH & ~1u);
        m_fps = std::max<uint32_t>(1, fps);
        m_bitrate = std::max<uint32_t>(1000000, bitrate);

        NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS sessionParams{};
        sessionParams.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
        sessionParams.deviceType = NV_ENC_DEVICE_TYPE_DIRECTX;
        sessionParams.device = m_device.get();
        sessionParams.apiVersion = NVENCAPI_VERSION;
        if (m_fn.nvEncOpenEncodeSessionEx(&sessionParams, &m_enc) != NV_ENC_SUCCESS || !m_enc) {
            shutdown();
            return false;
        }

        if (preferHevc && try_init_codec(true)) {
            m_isHevc = true;
            return true;
        }
        if (try_init_codec(false)) {
            m_isHevc = false;
            return true;
        }

        shutdown();
        return false;
    }

    void shutdown() {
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
        m_context = nullptr;
        m_device = nullptr;
        if (m_dll) {
            FreeLibrary(m_dll);
            m_dll = nullptr;
        }
        std::memset(&m_fn, 0, sizeof(m_fn));
        m_isHevc = false;
        m_firstFrame = true;
        m_forceIdr.store(false);
    }

    bool is_hardware() const { return m_enc != nullptr; }
    bool is_hevc() const { return m_isHevc; }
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

        apply_rc_params(m_encodeConfig, m_bitrate, m_fps, m_isHevc);
        m_initParams.frameRateNum = m_fps;
        m_initParams.frameRateDen = 1;

        NV_ENC_RECONFIGURE_PARAMS reconf{};
        reconf.version = NV_ENC_RECONFIGURE_PARAMS_VER;
        reconf.reInitEncodeParams = m_initParams;
        reconf.resetEncoder = 0;
        reconf.forceIDR = 0;
        return m_fn.nvEncReconfigureEncoder(m_enc, &reconf) == NV_ENC_SUCCESS;
    }

    bool encode_bgra(ID3D11Texture2D* bgraTex, uint32_t texW, uint32_t texH,
                     uint64_t ptsUs, EncodedFrame& outFrame) {
        if (!m_enc || !m_inputTex || !m_registeredRes || !m_bitstreamBuf || !bgraTex) return false;

        uint32_t copyW = std::min(texW, m_encW);
        uint32_t copyH = std::min(texH, m_encH);
        if (copyW == 0 || copyH == 0) return false;

        D3D11_BOX box{ 0, 0, 0, copyW, copyH, 1 };
        m_context->CopySubresourceRegion(m_inputTex.get(), 0, 0, 0, 0, bgraTex, 0, &box);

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

        m_firstFrame = false;
        outFrame.width = static_cast<uint16_t>(m_encW);
        outFrame.height = static_cast<uint16_t>(m_encH);
        outFrame.pts_us = ptsUs;
        outFrame.is_keyframe = isKey;
        outFrame.is_hevc = m_isHevc;
        return !outFrame.data.empty();
    }

private:
    static void apply_rc_params(NV_ENC_CONFIG& cfg, uint32_t bitrate, uint32_t fps, bool isHevc) {
        cfg.rcParams.rateControlMode = NV_ENC_PARAMS_RC_VBR;
        cfg.rcParams.averageBitRate = std::max<uint32_t>(1000000u, static_cast<uint32_t>(static_cast<uint64_t>(bitrate) * 3ULL / 4ULL));
        cfg.rcParams.maxBitRate = bitrate;
        uint32_t vbv = std::max<uint32_t>(static_cast<uint32_t>(static_cast<uint64_t>(bitrate) * 2ULL / std::max<uint32_t>(1u, fps)), 250000u);
        cfg.rcParams.vbvBufferSize = vbv;
        cfg.rcParams.vbvInitialDelay = vbv;
        cfg.rcParams.zeroReorderDelay = 1;
        cfg.rcParams.enableMinQP = 1;
        cfg.rcParams.minQP = isHevc ? NV_ENC_QP{ 22, 22, 22 } : NV_ENC_QP{ 18, 18, 18 };
        cfg.rcParams.enableAQ = 1;
    }

    bool try_init_codec(bool useHevc) {
        GUID codecGuid = useHevc ? NV_ENC_CODEC_HEVC_GUID : NV_ENC_CODEC_H264_GUID;
        GUID presetGuid = NV_ENC_PRESET_P2_GUID;

        NV_ENC_PRESET_CONFIG presetCfg{};
        presetCfg.version = NV_ENC_PRESET_CONFIG_VER;
        presetCfg.presetCfg.version = NV_ENC_CONFIG_VER;
        if (m_fn.nvEncGetEncodePresetConfigEx(
                m_enc, codecGuid, presetGuid, NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY, &presetCfg) != NV_ENC_SUCCESS) {
            return false;
        }

        m_encodeConfig = presetCfg.presetCfg;
        m_encodeConfig.version = NV_ENC_CONFIG_VER;
        m_encodeConfig.frameIntervalP = 1;
        m_encodeConfig.gopLength = NVENC_INFINITE_GOPLENGTH;
        apply_rc_params(m_encodeConfig, m_bitrate, m_fps, useHevc);

        if (useHevc) {
            auto& hevc = m_encodeConfig.encodeCodecConfig.hevcConfig;
            hevc.idrPeriod = NVENC_INFINITE_GOPLENGTH;
            hevc.repeatSPSPPS = 1;
            hevc.sliceMode = 3;
            hevc.sliceModeData = 4;
            hevc.chromaFormatIDC = 1;
            hevc.maxNumRefFramesInDPB = 2;
            hevc.hevcVUIParameters.videoSignalTypePresentFlag = 1;
            hevc.hevcVUIParameters.colourDescriptionPresentFlag = 1;
            hevc.hevcVUIParameters.colourPrimaries = NV_ENC_VUI_COLOR_PRIMARIES_BT709;
            hevc.hevcVUIParameters.transferCharacteristics = NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709;
            hevc.hevcVUIParameters.colourMatrix = NV_ENC_VUI_MATRIX_COEFFS_BT709;
        } else {
            m_encodeConfig.profileGUID = NV_ENC_H264_PROFILE_HIGH_GUID;
            auto& h264 = m_encodeConfig.encodeCodecConfig.h264Config;
            h264.idrPeriod = NVENC_INFINITE_GOPLENGTH;
            h264.repeatSPSPPS = 1;
            h264.sliceMode = 3;
            h264.sliceModeData = 4;
            h264.chromaFormatIDC = 1;
            h264.maxNumRefFrames = 1;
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

        D3D11_TEXTURE2D_DESC td{};
        td.Width = m_encW;
        td.Height = m_encH;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_inputTex.put()))) {
            return false;
        }

        NV_ENC_REGISTER_RESOURCE reg{};
        reg.version = NV_ENC_REGISTER_RESOURCE_VER;
        reg.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
        reg.width = m_encW;
        reg.height = m_encH;
        reg.pitch = 0;
        reg.resourceToRegister = m_inputTex.get();
        reg.bufferFormat = NV_ENC_BUFFER_FORMAT_ARGB;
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
    bool m_firstFrame = true;
    std::atomic<bool> m_forceIdr{ false };
};

class VideoEncoder {
public:
    bool init(ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext,
              uint32_t srcW, uint32_t srcH, uint32_t fps, uint32_t bitrate,
              const LUID* adapterLuid = nullptr, bool preferHevc = true) {
        shutdown();
        if (m_nvenc.init(d3dDevice, d3dContext, srcW, srcH, fps, bitrate, preferHevc)) {
            m_useNvenc = true;
            return true;
        }
        m_nvenc.shutdown();
        if (m_mf.init(d3dDevice, d3dContext, srcW, srcH, fps, bitrate, adapterLuid, preferHevc)) {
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

    bool is_hardware() const { return m_useNvenc ? m_nvenc.is_hardware() : m_mf.is_hardware(); }
    bool is_hevc() const { return m_useNvenc ? m_nvenc.is_hevc() : m_mf.is_hevc(); }
    const std::string& encoder_name() const { return m_useNvenc ? m_nvenc.encoder_name() : m_mf.encoder_name(); }
    uint32_t enc_width() const { return m_useNvenc ? m_nvenc.enc_width() : m_mf.enc_width(); }
    uint32_t enc_height() const { return m_useNvenc ? m_nvenc.enc_height() : m_mf.enc_height(); }
    uint32_t src_width() const { return m_useNvenc ? m_nvenc.src_width() : m_mf.src_width(); }
    uint32_t src_height() const { return m_useNvenc ? m_nvenc.src_height() : m_mf.src_height(); }

    void force_keyframe() {
        if (m_useNvenc) m_nvenc.force_keyframe();
        else m_mf.force_keyframe();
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

private:
    VideoEncoderNVENC m_nvenc;
    VideoEncoderMF m_mf;
    bool m_useNvenc = false;
};

} // namespace kokage
