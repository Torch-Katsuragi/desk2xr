#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <d3d11.h>
#include <d3dcommon.h>
#include <wrl/client.h>

#include "vr_shared_win.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace desk2xr {

struct VrSbsLayerInput {
    ID3D11Texture2D* leftTex = nullptr;
    ID3D11Texture2D* rightTex = nullptr;
    float leftBounds[4] = { 0.0f, 1.0f, 0.0f, 1.0f };  // uMin, uMax, vMin, vMax
    float rightBounds[4] = { 0.0f, 1.0f, 0.0f, 1.0f }; // uMin, uMax, vMin, vMax
};

// D3D11 GPU Side-by-Side compositor with optical see-through luminance control
// and optional lower-edge desk/floor cutout masking. Zero sharpening or shadow
// lift is applied so black pixels stay pure transparent black on additive displays.
class VrSbsGpuProcessor {
public:
    VrSbsGpuProcessor() = default;
    ~VrSbsGpuProcessor() { shutdown(); }

    VrSbsGpuProcessor(const VrSbsGpuProcessor&) = delete;
    VrSbsGpuProcessor& operator=(const VrSbsGpuProcessor&) = delete;

    bool init(ID3D11Device* device, ID3D11DeviceContext* context) {
        if (!device || !context) return false;
        shutdown();
        m_device = device;
        m_context = context;

        if (!ensure_d3d_compiler()) {
            return false;
        }
        if (!compile_shaders()) {
            shutdown();
            return false;
        }

        D3D11_BUFFER_DESC cbDesc{};
        cbDesc.ByteWidth = sizeof(VrSbsConstants);
        cbDesc.Usage = D3D11_USAGE_DYNAMIC;
        cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(m_device->CreateBuffer(&cbDesc, nullptr, m_cb.GetAddressOf()))) {
            shutdown();
            return false;
        }

        D3D11_SAMPLER_DESC sampDesc{};
        sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(m_device->CreateSamplerState(&sampDesc, m_linearSampler.GetAddressOf()))) {
            shutdown();
            return false;
        }

        D3D11_RASTERIZER_DESC rsDesc{};
        rsDesc.FillMode = D3D11_FILL_SOLID;
        rsDesc.CullMode = D3D11_CULL_NONE;
        rsDesc.DepthClipEnable = FALSE;
        if (FAILED(m_device->CreateRasterizerState(&rsDesc, m_rsState.GetAddressOf()))) {
            shutdown();
            return false;
        }

        D3D11_BLEND_DESC blendDesc{};
        blendDesc.RenderTarget[0].BlendEnable = TRUE;
        blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
        blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(m_device->CreateBlendState(&blendDesc, m_overlayBlendState.GetAddressOf()))) {
            shutdown();
            return false;
        }

        m_initialized = true;
        return true;
    }

    void shutdown() {
        m_srvCache.clear();
        m_outRtv.Reset();
        m_outTex.Reset();
        m_outW = 0;
        m_outH = 0;
        m_overlayBlendState.Reset();
        m_rsState.Reset();
        m_linearSampler.Reset();
        m_cb.Reset();
        m_psTestPattern.Reset();
        m_psComposeOverlay.Reset();
        m_psCompose.Reset();
        m_vs.Reset();
        m_context = nullptr;
        m_device = nullptr;
        m_initialized = false;
    }

    bool is_initialized() const noexcept { return m_initialized; }

    void clear_srv_cache() {
        m_srvCache.clear();
    }

    ID3D11Texture2D* compose_sbs_layers(
        const VrSbsLayerInput* layers,
        uint32_t layerCount,
        uint32_t outW,
        uint32_t outH,
        float vrLuminance,
        uint32_t cutoutMode,
        const VrAtwWarpParams* atwWarp = nullptr) {
        if (!m_initialized || !layers || layerCount == 0u || outW < 4u || outH < 2u) return nullptr;
        if (!ensure_output_target(outW, outH)) return nullptr;

        auto sanitizeBounds = [](const float inB[4], float outB[4]) {
            const bool validU = std::isfinite(inB[0]) && std::isfinite(inB[1]) && std::fabs(inB[1] - inB[0]) >= 1e-4f;
            const bool validV = std::isfinite(inB[2]) && std::isfinite(inB[3]) && std::fabs(inB[3] - inB[2]) >= 1e-4f;
            outB[0] = validU ? inB[0] : 0.0f;
            outB[1] = validU ? inB[1] : 1.0f;
            outB[2] = validV ? inB[2] : 0.0f;
            outB[3] = validV ? inB[3] : 1.0f;
        };

        bool drewBase = false;
        for (uint32_t i = 0; i < layerCount; ++i) {
            if (!layers[i].leftTex || !layers[i].rightTex) continue;
            bool leftNeedsSrgb = false;
            bool rightNeedsSrgb = false;
            ID3D11ShaderResourceView* leftSrv = get_or_create_srv(layers[i].leftTex, &leftNeedsSrgb);
            ID3D11ShaderResourceView* rightSrv = get_or_create_srv(layers[i].rightTex, &rightNeedsSrgb);
            if (!leftSrv || !rightSrv) continue;

            VrSbsConstants cb{};
            cb.vrLuminance = std::clamp(vrLuminance, 0.05f, 1.00f);
            cb.cutoutMode = std::min<uint32_t>(cutoutMode, 2u);
            cb.outW = static_cast<float>(outW);
            cb.outH = static_cast<float>(outH);
            sanitizeBounds(layers[i].leftBounds, cb.leftBounds);
            sanitizeBounds(layers[i].rightBounds, cb.rightBounds);
            cb.applySrgbEncode = (leftNeedsSrgb || rightNeedsSrgb) ? 1u : 0u;
            fill_atw_constants(cb, atwWarp);
            if (!upload_constants(cb)) continue;

            if (!drewBase) {
                bind_common_pipeline(outW, outH, m_psCompose.Get(), /*clearTarget=*/true, nullptr);
                drewBase = true;
            } else {
                bind_common_pipeline(outW, outH, m_psComposeOverlay.Get(), /*clearTarget=*/false, m_overlayBlendState.Get());
            }
            ID3D11ShaderResourceView* srvs[2] = { leftSrv, rightSrv };
            m_context->PSSetShaderResources(0, 2, srvs);
            m_context->Draw(3, 0);

            ID3D11ShaderResourceView* nullSrvs[2] = { nullptr, nullptr };
            m_context->PSSetShaderResources(0, 2, nullSrvs);
        }
        ID3D11RenderTargetView* nullRtv = nullptr;
        m_context->OMSetRenderTargets(1, &nullRtv, nullptr);
        m_context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
        return drewBase ? m_outTex.Get() : nullptr;
    }

    ID3D11Texture2D* compose_sbs(
        ID3D11Texture2D* leftTex,
        ID3D11Texture2D* rightTex,
        uint32_t outW,
        uint32_t outH,
        float vrLuminance,
        uint32_t cutoutMode,
        const VrAtwWarpParams* atwWarp = nullptr) {
        VrSbsLayerInput layer{};
        layer.leftTex = leftTex;
        layer.rightTex = rightTex;
        return compose_sbs_layers(&layer, 1u, outW, outH, vrLuminance, cutoutMode, atwWarp);
    }

    ID3D11Texture2D* render_test_pattern_sbs(
        uint32_t outW,
        uint32_t outH,
        float vrLuminance,
        uint32_t cutoutMode,
        const float hmdQuat[4],
        uint32_t frameIdx) {
        if (!m_initialized || outW < 4u || outH < 2u) return nullptr;
        if (!ensure_output_target(outW, outH)) return nullptr;

        float yaw = 0.0f, pitch = 0.0f, roll = 0.0f;
        if (hmdQuat) {
            quat_to_euler_yxz(hmdQuat, yaw, pitch, roll);
        }

        VrSbsConstants cb{};
        cb.vrLuminance = std::clamp(vrLuminance, 0.05f, 1.00f);
        cb.cutoutMode = std::min<uint32_t>(cutoutMode, 2u);
        cb.outW = static_cast<float>(outW);
        cb.outH = static_cast<float>(outH);
        cb.yawRad = yaw;
        cb.pitchRad = pitch;
        cb.rollRad = roll;
        cb.frameIdx = frameIdx;
        fill_atw_constants(cb, nullptr);
        if (!upload_constants(cb)) return nullptr;

        bind_common_pipeline(outW, outH, m_psTestPattern.Get());
        m_context->Draw(3, 0);

        ID3D11RenderTargetView* nullRtv = nullptr;
        m_context->OMSetRenderTargets(1, &nullRtv, nullptr);
        return m_outTex.Get();
    }

private:
    struct alignas(16) VrSbsConstants {
        float    vrLuminance;
        uint32_t cutoutMode;
        float    outW;
        float    outH;
        float    yawRad;
        float    pitchRad;
        float    rollRad;
        uint32_t frameIdx;
        float    leftBounds[4];
        float    rightBounds[4];
        uint32_t applySrgbEncode;
        uint32_t pad0;
        uint32_t pad1;
        uint32_t pad2;
        float    atwRow0[4];
        float    atwRow1[4];
        float    atwRow2[4];
        float    leftProj[4];
        float    rightProj[4];
    };
    static_assert(sizeof(VrSbsConstants) % 16 == 0, "VrSbsConstants must be 16-byte aligned");

    static void fill_atw_constants(VrSbsConstants& cb, const VrAtwWarpParams* atwWarp) noexcept {
        if (atwWarp && atwWarp->enabled) {
            cb.atwRow0[0] = atwWarp->rotMat3x3[0];
            cb.atwRow0[1] = atwWarp->rotMat3x3[1];
            cb.atwRow0[2] = atwWarp->rotMat3x3[2];
            cb.atwRow0[3] = 1.0f;
            cb.atwRow1[0] = atwWarp->rotMat3x3[3];
            cb.atwRow1[1] = atwWarp->rotMat3x3[4];
            cb.atwRow1[2] = atwWarp->rotMat3x3[5];
            cb.atwRow1[3] = 0.0f;
            cb.atwRow2[0] = atwWarp->rotMat3x3[6];
            cb.atwRow2[1] = atwWarp->rotMat3x3[7];
            cb.atwRow2[2] = atwWarp->rotMat3x3[8];
            cb.atwRow2[3] = 0.0f;
            std::memcpy(cb.leftProj, atwWarp->leftProj, sizeof(cb.leftProj));
            std::memcpy(cb.rightProj, atwWarp->rightProj, sizeof(cb.rightProj));
        } else {
            cb.atwRow0[0] = 1.0f; cb.atwRow0[1] = 0.0f; cb.atwRow0[2] = 0.0f; cb.atwRow0[3] = 0.0f;
            cb.atwRow1[0] = 0.0f; cb.atwRow1[1] = 1.0f; cb.atwRow1[2] = 0.0f; cb.atwRow1[3] = 0.0f;
            cb.atwRow2[0] = 0.0f; cb.atwRow2[1] = 0.0f; cb.atwRow2[2] = 1.0f; cb.atwRow2[3] = 0.0f;
            cb.leftProj[0] = -1.0f; cb.leftProj[1] = 1.0f; cb.leftProj[2] = -1.0f; cb.leftProj[3] = 1.0f;
            cb.rightProj[0] = -1.0f; cb.rightProj[1] = 1.0f; cb.rightProj[2] = -1.0f; cb.rightProj[3] = 1.0f;
        }
    }

    typedef HRESULT(WINAPI* PFN_D3DCompile)(
        LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*,
        LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

    static void quat_to_euler_yxz(const float q[4], float& outYaw, float& outPitch, float& outRoll) noexcept {
        // q = {x, y, z, w} right-handed (+Y up, -Z forward)
        const float x = q[0], y = q[1], z = q[2], w = q[3];
        const float sinp = 2.0f * (w * x - y * z);
        if (std::fabs(sinp) >= 1.0f) {
            outPitch = std::copysign(1.57079632679f, sinp);
        } else {
            outPitch = std::asin(sinp);
        }
        const float siny = 2.0f * (w * y + z * x);
        const float cosy = 1.0f - 2.0f * (x * x + y * y);
        outYaw = std::atan2(siny, cosy);
        const float sinr = 2.0f * (w * z + x * y);
        const float cosr = 1.0f - 2.0f * (x * x + z * z);
        outRoll = std::atan2(sinr, cosr);
    }

    bool ensure_d3d_compiler() {
        if (m_d3dCompile) return true;
        HMODULE mod = GetModuleHandleW(L"d3dcompiler_47.dll");
        if (!mod) mod = LoadLibraryW(L"d3dcompiler_47.dll");
        if (!mod) return false;
        m_d3dCompile = reinterpret_cast<PFN_D3DCompile>(GetProcAddress(mod, "D3DCompile"));
        return m_d3dCompile != nullptr;
    }

    bool compile_shader_blob(const char* src, const char* entry, const char* profile,
                             Microsoft::WRL::ComPtr<ID3DBlob>& outBlob) {
        Microsoft::WRL::ComPtr<ID3DBlob> err;
        HRESULT hr = m_d3dCompile(src, std::strlen(src), nullptr, nullptr, nullptr,
                                  entry, profile, 0, 0, outBlob.GetAddressOf(), err.GetAddressOf());
        if (FAILED(hr) || !outBlob) {
            if (err) {
                std::fprintf(stderr, "[VrSbsShader] D3DCompile(%s) failed: %s\n",
                             entry, static_cast<const char*>(err->GetBufferPointer()));
            }
            return false;
        }
        return true;
    }

    bool compile_shaders() {
        static const char* kHlsl = R"(
cbuffer VrParams : register(b0) {
    float  gVrLuminance;
    uint   gCutoutMode;
    float  gOutW;
    float  gOutH;
    float  gYawRad;
    float  gPitchRad;
    float  gRollRad;
    uint   gFrameIdx;
    float4 gLeftBounds;
    float4 gRightBounds;
    uint   gApplySrgbEncode;
    uint   gPad0;
    uint   gPad1;
    uint   gPad2;
    float4 gAtwRow0;
    float4 gAtwRow1;
    float4 gAtwRow2;
    float4 gLeftProj;
    float4 gRightProj;
};

Texture2D<float4> gLeftTex  : register(t0);
Texture2D<float4> gRightTex : register(t1);
SamplerState      gLinear   : register(s0);

struct VSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

VSOut VS_Main(uint id : SV_VertexID) {
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.0f, 1.0f);
    o.uv = uv;
    return o;
}

bool ReprojectEyeUv(float2 eyeUv, float4 proj, out float2 outUv) {
    if (gAtwRow0.w < 0.5f) {
        outUv = eyeUv;
        return true;
    }
    float L = proj.x;
    float R = proj.y;
    float tanDown = -proj.z;
    float tanUp = proj.w;
    float spanX = max(R - L, 1e-4f);
    float spanY = max(tanUp + tanDown, 1e-4f);
    float3 dT = float3(L + eyeUv.x * spanX, tanUp - eyeUv.y * spanY, -1.0f);
    float3 dR = float3(dot(gAtwRow0.xyz, dT), dot(gAtwRow1.xyz, dT), dot(gAtwRow2.xyz, dT));
    if (dR.z >= -1e-4f) {
        outUv = float2(0.0f, 0.0f);
        return false;
    }
    float invNegZ = 1.0f / (-dR.z);
    float px = dR.x * invNegZ;
    float py = dR.y * invNegZ;
    outUv = float2((px - L) / spanX, (tanUp - py) / spanY);
    return (outUv.x >= 0.0f && outUv.x <= 1.0f && outUv.y >= 0.0f && outUv.y <= 1.0f);
}

float ComputeCutoutMask(float2 eyeUv, uint mode) {
    if (mode == 1u) {
        // Desk cutout: smooth lower-edge fade to pure transparent black.
        return 1.0f - smoothstep(0.72f, 0.92f, eyeUv.y);
    }
    if (mode == 2u) {
        // Floor safety cutout: deeper lower fade plus lower corner fade.
        float baseFade = 1.0f - smoothstep(0.60f, 0.88f, eyeUv.y);
        float edgeDist = abs(eyeUv.x - 0.5f) * 2.0f;
        float cornerFade = 1.0f - smoothstep(0.55f, 1.0f, eyeUv.y) * smoothstep(0.65f, 1.0f, edgeDist);
        return saturate(baseFade * cornerFade);
    }
    return 1.0f;
}

float4 PS_ComposeSbs(VSOut inp) : SV_Target {
    bool isRight = (inp.uv.x >= 0.5f);
    float2 eyeUv = float2(isRight ? (inp.uv.x - 0.5f) * 2.0f : inp.uv.x * 2.0f, inp.uv.y);
    float2 warpedUv;
    if (!ReprojectEyeUv(eyeUv, isRight ? gRightProj : gLeftProj, warpedUv)) {
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    }
    float4 b = isRight ? gRightBounds : gLeftBounds;
    float2 sampleUv = float2(lerp(b.x, b.y, warpedUv.x), lerp(b.z, b.w, warpedUv.y));
    float4 src = isRight
        ? gRightTex.Sample(gLinear, sampleUv)
        : gLeftTex.Sample(gLinear, sampleUv);
    float3 rgb = (gApplySrgbEncode != 0u) ? pow(saturate(src.rgb), 1.0f / 2.2f) : src.rgb;
    float mask = ComputeCutoutMask(eyeUv, gCutoutMode);
    float gain = clamp(gVrLuminance, 0.05f, 1.00f) * mask;
    return float4(rgb * gain, 1.0f);
}

float4 PS_ComposeSbsOverlay(VSOut inp) : SV_Target {
    bool isRight = (inp.uv.x >= 0.5f);
    float2 eyeUv = float2(isRight ? (inp.uv.x - 0.5f) * 2.0f : inp.uv.x * 2.0f, inp.uv.y);
    float2 warpedUv;
    if (!ReprojectEyeUv(eyeUv, isRight ? gRightProj : gLeftProj, warpedUv)) {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    float4 b = isRight ? gRightBounds : gLeftBounds;
    float2 sampleUv = float2(lerp(b.x, b.y, warpedUv.x), lerp(b.z, b.w, warpedUv.y));
    float4 src = isRight
        ? gRightTex.Sample(gLinear, sampleUv)
        : gLeftTex.Sample(gLinear, sampleUv);
    float3 rgb = (gApplySrgbEncode != 0u) ? pow(saturate(src.rgb), 1.0f / 2.2f) : src.rgb;
    float mask = ComputeCutoutMask(eyeUv, gCutoutMode);
    float gain = clamp(gVrLuminance, 0.05f, 1.00f) * mask;
    return float4(rgb * gain, src.a);
}

float4 PS_TestPatternSbs(VSOut inp) : SV_Target {
    bool isRight = (inp.uv.x >= 0.5f);
    float eyeSign = isRight ? 1.0f : -1.0f;
    float2 eyeUv = float2(isRight ? (inp.uv.x - 0.5f) * 2.0f : inp.uv.x * 2.0f, inp.uv.y);

    // Subtle stereo disparity per eye for depth verification on additive optics.
    float2 p = eyeUv * 2.0f - 1.0f;
    float aspect = (gOutW * 0.5f) / max(gOutH, 1.0f);
    p.x *= aspect;

    // Rotate ray by head orientation so the virtual grid stays world-anchored.
    float sy = sin(gYawRad), cy = cos(gYawRad);
    float sp = sin(gPitchRad), cp = cos(gPitchRad);
    float2 q = p + float2(eyeSign * 0.028f, 0.0f);
    float lon = atan2(q.x, 1.45f) + gYawRad;
    float lat = atan2(q.y, 1.45f) + gPitchRad;

    float gridLon = abs(frac(lon * 3.1830989f) - 0.5f);
    float gridLat = abs(frac(lat * 3.1830989f) - 0.5f);
    float lineLon = 1.0f - smoothstep(0.014f, 0.032f, gridLon);
    float lineLat = 1.0f - smoothstep(0.014f, 0.032f, gridLat);
    float grid = max(lineLon, lineLat);

    float3 col = float3(0.0f, 0.0f, 0.0f);
    // Subtle cyan/white wireframe lines on pure black OST background.
    float3 gridCol = isRight ? float3(0.18f, 0.78f, 0.95f) : float3(0.24f, 0.88f, 0.76f);
    col += gridCol * (grid * 0.55f);

    // Horizon line accent
    float horizon = 1.0f - smoothstep(0.008f, 0.024f, abs(lat));
    col += float3(0.85f, 0.85f, 0.92f) * (horizon * 0.45f);

    // Stereo center target reticle (front anchor, deeper disparity)
    float2 rP = float2(eyeUv.x - 0.5f + eyeSign * 0.020f, eyeUv.y - 0.5f);
    rP.x *= aspect;
    float rad = length(rP);
    float ring = (1.0f - smoothstep(0.006f, 0.015f, abs(rad - 0.14f)));
    float pulse = 0.75f + 0.25f * sin((float)gFrameIdx * 0.09f);
    col += float3(0.95f, 0.95f, 1.0f) * (ring * 0.85f * pulse);

    // Outer eye frame border (helps confirm SBS left/right alignment)
    float borderX = max(1.0f - smoothstep(0.0f, 0.008f, eyeUv.x), 1.0f - smoothstep(0.992f, 1.0f, eyeUv.x));
    float borderY = max(1.0f - smoothstep(0.0f, 0.012f, eyeUv.y), 1.0f - smoothstep(0.988f, 1.0f, eyeUv.y));
    float border = max(borderX, borderY);
    col += float3(0.45f, 0.50f, 0.58f) * border * 0.65f;

    float mask = ComputeCutoutMask(eyeUv, gCutoutMode);
    float gain = clamp(gVrLuminance, 0.05f, 1.00f) * mask;
    return float4(saturate(col) * gain, 1.0f);
}
)";

        Microsoft::WRL::ComPtr<ID3DBlob> vsBlob, psCompBlob, psOvlBlob, psTestBlob;
        if (!compile_shader_blob(kHlsl, "VS_Main", "vs_5_0", vsBlob)) return false;
        if (!compile_shader_blob(kHlsl, "PS_ComposeSbs", "ps_5_0", psCompBlob)) return false;
        if (!compile_shader_blob(kHlsl, "PS_ComposeSbsOverlay", "ps_5_0", psOvlBlob)) return false;
        if (!compile_shader_blob(kHlsl, "PS_TestPatternSbs", "ps_5_0", psTestBlob)) return false;

        if (FAILED(m_device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, m_vs.GetAddressOf()))) {
            return false;
        }
        if (FAILED(m_device->CreatePixelShader(psCompBlob->GetBufferPointer(), psCompBlob->GetBufferSize(), nullptr, m_psCompose.GetAddressOf()))) {
            return false;
        }
        if (FAILED(m_device->CreatePixelShader(psOvlBlob->GetBufferPointer(), psOvlBlob->GetBufferSize(), nullptr, m_psComposeOverlay.GetAddressOf()))) {
            return false;
        }
        if (FAILED(m_device->CreatePixelShader(psTestBlob->GetBufferPointer(), psTestBlob->GetBufferSize(), nullptr, m_psTestPattern.GetAddressOf()))) {
            return false;
        }
        return true;
    }

    bool ensure_output_target(uint32_t outW, uint32_t outH) {
        if (m_outTex && m_outW == outW && m_outH == outH) return true;
        m_outRtv.Reset();
        m_outTex.Reset();
        m_outW = 0;
        m_outH = 0;

        D3D11_TEXTURE2D_DESC td{};
        td.Width = outW;
        td.Height = outH;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_outTex.GetAddressOf())) || !m_outTex) {
            return false;
        }
        if (FAILED(m_device->CreateRenderTargetView(m_outTex.Get(), nullptr, m_outRtv.GetAddressOf())) || !m_outRtv) {
            m_outTex.Reset();
            return false;
        }
        m_outW = outW;
        m_outH = outH;
        return true;
    }

    struct CachedSrvEntry {
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        bool needsSrgbEncode = false;
    };

    ID3D11ShaderResourceView* get_or_create_srv(ID3D11Texture2D* tex, bool* outNeedsSrgbEncode = nullptr) {
        if (!tex) return nullptr;
        auto it = m_srvCache.find(tex);
        if (it != m_srvCache.end()) {
            if (outNeedsSrgbEncode) *outNeedsSrgbEncode = it->second.needsSrgbEncode;
            return it->second.srv.Get();
        }
        D3D11_TEXTURE2D_DESC desc{};
        tex->GetDesc(&desc);
        DXGI_FORMAT srvFmt = desc.Format;
        bool needsSrgb = false;
        switch (desc.Format) {
        case DXGI_FORMAT_R8G8B8A8_TYPELESS:
            srvFmt = DXGI_FORMAT_R8G8B8A8_UNORM;
            break;
        case DXGI_FORMAT_B8G8R8A8_TYPELESS:
            srvFmt = DXGI_FORMAT_B8G8R8A8_UNORM;
            break;
        case DXGI_FORMAT_R16G16B16A16_TYPELESS:
            srvFmt = DXGI_FORMAT_R16G16B16A16_FLOAT;
            needsSrgb = true;
            break;
        case DXGI_FORMAT_R10G10B10A2_TYPELESS:
            srvFmt = DXGI_FORMAT_R10G10B10A2_UNORM;
            break;
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
        case DXGI_FORMAT_R32G32B32A32_FLOAT:
            needsSrgb = true;
            break;
        default:
            break;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
        sd.Format = srvFmt;
        sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sd.Texture2D.MostDetailedMip = 0;
        sd.Texture2D.MipLevels = 1;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        if (FAILED(m_device->CreateShaderResourceView(tex, &sd, srv.GetAddressOf())) || !srv) {
            return nullptr;
        }
        ID3D11ShaderResourceView* raw = srv.Get();
        if (m_srvCache.size() > 32) {
            m_srvCache.clear();
        }
        m_srvCache[tex] = CachedSrvEntry{ std::move(srv), needsSrgb };
        if (outNeedsSrgbEncode) *outNeedsSrgbEncode = needsSrgb;
        return raw;
    }

    bool upload_constants(const VrSbsConstants& cb) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(m_context->Map(m_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            return false;
        }
        std::memcpy(mapped.pData, &cb, sizeof(cb));
        m_context->Unmap(m_cb.Get(), 0);
        return true;
    }

    void bind_common_pipeline(uint32_t outW, uint32_t outH, ID3D11PixelShader* ps, bool clearTarget = true, ID3D11BlendState* blendState = nullptr) {
        if (clearTarget) {
            const float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
            m_context->ClearRenderTargetView(m_outRtv.Get(), clearColor);
        }

        D3D11_VIEWPORT vp{};
        vp.Width = static_cast<float>(outW);
        vp.Height = static_cast<float>(outH);
        vp.MaxDepth = 1.0f;

        m_context->IASetInputLayout(nullptr);
        m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_context->VSSetShader(m_vs.Get(), nullptr, 0);
        m_context->PSSetShader(ps, nullptr, 0);
        m_context->RSSetState(m_rsState.Get());
        m_context->RSSetViewports(1, &vp);
        ID3D11SamplerState* samps[1] = { m_linearSampler.Get() };
        m_context->PSSetSamplers(0, 1, samps);
        ID3D11Buffer* cbs[1] = { m_cb.Get() };
        m_context->PSSetConstantBuffers(0, 1, cbs);
        m_context->OMSetBlendState(blendState, nullptr, 0xFFFFFFFFu);
        ID3D11RenderTargetView* rtv = m_outRtv.Get();
        m_context->OMSetRenderTargets(1, &rtv, nullptr);
    }

    ID3D11Device* m_device = nullptr;
    ID3D11DeviceContext* m_context = nullptr;
    PFN_D3DCompile m_d3dCompile = nullptr;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> m_vs;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_psCompose;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_psComposeOverlay;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_psTestPattern;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_cb;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> m_linearSampler;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_rsState;
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_overlayBlendState;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_outTex;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_outRtv;
    uint32_t m_outW = 0;
    uint32_t m_outH = 0;
    std::unordered_map<ID3D11Texture2D*, CachedSrvEntry> m_srvCache;
    bool m_initialized = false;
};

} // namespace desk2xr
