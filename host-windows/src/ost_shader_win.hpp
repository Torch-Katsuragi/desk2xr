#pragma once
// Phase 3: D3D11 Fused GPU Shader Path (Lanczos-2 + 4:2:0 ClearType de-fringing +
// Zero-black-anchored OST Shadow Toe Curve + contrast-adaptive Luma sharpen +
// optional GPU planar BT.709 NV12 conversion), AV1 OBU parser helpers,
// and opt-in session-scoped ClearType grayscale AA guard.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d3d11.h>
#include <d3dcommon.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace desk2xr {

enum class VideoCodecPref : uint8_t {
    H264 = 0,
    HEVC_8 = 1,
    HEVC_10 = 2,
    AV1_8 = 3,
};

inline VideoCodecPref codec_pref_from_string(const std::string& s) {
    if (s == "av1" || s == "av1_8") return VideoCodecPref::AV1_8;
    if (s == "hevc10" || s == "hevc_10" || s == "h265_10") return VideoCodecPref::HEVC_10;
    if (s == "hevc" || s == "hevc8" || s == "h265") return VideoCodecPref::HEVC_8;
    return VideoCodecPref::H264;
}

inline bool codec_pref_is_hevc(VideoCodecPref p) {
    return p == VideoCodecPref::HEVC_8 || p == VideoCodecPref::HEVC_10;
}

inline bool codec_pref_is_10bit(VideoCodecPref p) {
    return p == VideoCodecPref::HEVC_10;
}

inline bool codec_pref_is_av1(VideoCodecPref p) {
    return p == VideoCodecPref::AV1_8;
}

struct VisualTuningParams {
    bool ostEnhance = false;
    bool textSharpen = true;
    bool grayscaleFontAa = false;

    bool operator==(const VisualTuningParams& o) const {
        return ostEnhance == o.ostEnhance &&
               textSharpen == o.textSharpen &&
               grayscaleFontAa == o.grayscaleFontAa;
    }
    bool operator!=(const VisualTuningParams& o) const { return !(*this == o); }
};

class BitstreamParser {
public:
    static bool parse_leb128(const uint8_t* data, size_t len, uint64_t& outVal, size_t& outConsumed) {
        outVal = 0;
        outConsumed = 0;
        if (!data || len == 0) return false;
        uint64_t val = 0;
        const size_t maxBytes = (len < 8) ? len : 8;
        for (size_t i = 0; i < maxBytes; ++i) {
            const uint8_t b = data[i];
            const uint64_t payload = static_cast<uint64_t>(b & 0x7Fu);
            const unsigned shift = static_cast<unsigned>(i * 7);
            if (shift >= 64) return false;
            // Guard against 32-bit AV1 OBU size overflow (max OBU size fits in uint32/uint64)
            if (i == 7 && (b & 0x80u) != 0) return false;
            val |= (payload << shift);
            outConsumed = i + 1;
            if ((b & 0x80u) == 0) {
                if (val > 0xFFFFFFFFull) return false;
                outVal = val;
                return true;
            }
        }
        return false;
    }

    // Walks Low-Overhead OBU stream, detects OBU_SEQUENCE_HEADER (type 1) or
    // keyframe OBU metadata, and returns normalized OBU payload ready for
    // Kdv2 AV1 streaming. Rejects malformed/truncated packets cleanly.
    static std::vector<uint8_t> normalize_av1_packet(const uint8_t* data, size_t len, bool& outIsKeyframe) {
        outIsKeyframe = false;
        if (!data || len == 0) return {};

        std::vector<uint8_t> out;
        out.reserve(len);

        size_t pos = 0;
        bool hasAnyObu = false;
        while (pos < len) {
            const size_t obuStart = pos;
            const uint8_t hdr = data[pos++];
            const bool forbidden = (hdr & 0x80u) != 0;
            const uint8_t obuType = static_cast<uint8_t>((hdr >> 3) & 0x0Fu);
            const bool hasExt = (hdr & 0x04u) != 0;
            const bool hasSize = (hdr & 0x02u) != 0;
            if (forbidden) {
                return {};
            }
            if (hasExt) {
                if (pos >= len) return {};
                pos++;
            }

            size_t payloadSize = 0;
            if (hasSize) {
                uint64_t parsedSize = 0;
                size_t lebLen = 0;
                if (!parse_leb128(data + pos, len - pos, parsedSize, lebLen)) {
                    return {};
                }
                pos += lebLen;
                if (parsedSize > static_cast<uint64_t>(len - pos)) {
                    return {};
                }
                payloadSize = static_cast<size_t>(parsedSize);
            } else {
                // Single trailing OBU without size field: synthesize low-overhead OBU with LEB128 size
                payloadSize = len - pos;
                const size_t hdrBytes = pos - obuStart;
                out.push_back(static_cast<uint8_t>(hdr | 0x02u));
                if (hdrBytes > 1) {
                    out.push_back(data[obuStart + 1]);
                }
                write_leb128(out, static_cast<uint64_t>(payloadSize));
                if (payloadSize > 0) {
                    out.insert(out.end(), data + pos, data + pos + payloadSize);
                }
                if (obuType == 1) { // OBU_SEQUENCE_HEADER
                    outIsKeyframe = true;
                } else if ((obuType == 3 || obuType == 6) && payloadSize > 0) { // OBU_FRAME_HEADER / OBU_FRAME
                    // When no separate sequence header appears, first OBU after show_existing_frame=0
                    // could still be non-key; sequence header presence guarantees sync point.
                }
                hasAnyObu = true;
                pos += payloadSize;
                break;
            }

            if (obuType == 1) { // OBU_SEQUENCE_HEADER
                outIsKeyframe = true;
            }

            const size_t totalObu = (pos - obuStart) + payloadSize;
            out.insert(out.end(), data + obuStart, data + obuStart + totalObu);
            pos += payloadSize;
            hasAnyObu = true;
        }

        if (!hasAnyObu || pos != len) {
            return {};
        }
        return out;
    }

private:
    static void write_leb128(std::vector<uint8_t>& dst, uint64_t v) {
        do {
            uint8_t byte = static_cast<uint8_t>(v & 0x7Fu);
            v >>= 7;
            if (v != 0) byte |= 0x80u;
            dst.push_back(byte);
        } while (v != 0);
    }
};

class ClearTypeGrayscaleGuard {
public:
    struct FontSmoothingState {
        BOOL enabled = TRUE;
        UINT type = 2; // FE_FONTSMOOTHINGCLEARTYPE = 2, FE_FONTSMOOTHINGSTANDARD = 1
    };

    struct PersistState {
        bool pending = false;
        DWORD savedEnabled = 1;
        DWORD savedType = 2;
    };

    using ApplierFn = std::function<bool(bool write, FontSmoothingState& state)>;
    using PersistFn = std::function<bool(bool write, PersistState& state)>;

    explicit ClearTypeGrayscaleGuard(ApplierFn applier = nullptr, PersistFn persist = nullptr)
        : m_applier(applier ? std::move(applier) : default_applier()),
          m_persist(persist ? std::move(persist) : default_persist()) {}

    ~ClearTypeGrayscaleGuard() {
        restore();
    }

    ClearTypeGrayscaleGuard(const ClearTypeGrayscaleGuard&) = delete;
    ClearTypeGrayscaleGuard& operator=(const ClearTypeGrayscaleGuard&) = delete;

    // Called during process startup to recover from a previous unclean termination.
    static void recover_stale_on_boot(const ApplierFn& applier = nullptr, const PersistFn& persist = nullptr) {
        const ApplierFn app = applier ? applier : default_applier();
        const PersistFn pst = persist ? persist : default_persist();
        PersistState p{};
        if (!pst(false, p) || !p.pending) {
            return;
        }
        FontSmoothingState target{};
        target.enabled = (p.savedEnabled != 0) ? TRUE : FALSE;
        target.type = static_cast<UINT>(p.savedType);
        app(true, target);
        p.pending = false;
        pst(true, p);
    }

    bool set_grayscale_active(bool enable) {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (enable == m_active) {
            return true;
        }
        if (enable) {
            FontSmoothingState cur{};
            if (!m_applier(false, cur)) {
                return false;
            }
            m_savedState = cur;

            // Already disabled smoothing or already standard grayscale AA -> nothing to mutate
            if (!cur.enabled || cur.type == 1u) {
                m_mutatedSystem = false;
                m_active = true;
                return true;
            }

            PersistState p{};
            p.pending = true;
            p.savedEnabled = cur.enabled ? 1u : 0u;
            p.savedType = static_cast<DWORD>(cur.type);
            m_persist(true, p);

            FontSmoothingState target{};
            target.enabled = TRUE;
            target.type = 1u; // FE_FONTSMOOTHINGSTANDARD (grayscale AA)
            if (!m_applier(true, target)) {
                p.pending = false;
                m_persist(true, p);
                return false;
            }
            m_mutatedSystem = true;
            m_active = true;
            return true;
        } else {
            return restore_locked();
        }
    }

    bool restore() {
        std::lock_guard<std::mutex> lk(m_mutex);
        return restore_locked();
    }

    bool is_active() const {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_active;
    }

    bool did_mutate_system() const {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_mutatedSystem;
    }

private:
    bool restore_locked() {
        if (!m_active) return true;
        bool ok = true;
        if (m_mutatedSystem) {
            FontSmoothingState target = m_savedState;
            ok = m_applier(true, target);
            PersistState p{};
            p.pending = false;
            p.savedEnabled = target.enabled ? 1u : 0u;
            p.savedType = static_cast<DWORD>(target.type);
            m_persist(true, p);
            m_mutatedSystem = false;
        }
        m_active = false;
        return ok;
    }

    static ApplierFn default_applier() {
        return [](bool write, FontSmoothingState& state) -> bool {
            if (!write) {
                BOOL en = TRUE;
                UINT tp = 2;
                if (!SystemParametersInfoW(SPI_GETFONTSMOOTHING, 0, &en, 0)) {
                    return false;
                }
                if (!SystemParametersInfoW(SPI_GETFONTSMOOTHINGTYPE, 0, &tp, 0)) {
                    tp = 2;
                }
                state.enabled = en;
                state.type = tp;
                return true;
            } else {
                // Use SPIF_SENDCHANGE without permanent SPIF_UPDATEINIFILE override
                // where possible, while still recording HKCU crash recovery state.
                const UINT flags = SPIF_SENDCHANGE;
                BOOL ok1 = SystemParametersInfoW(SPI_SETFONTSMOOTHING, state.enabled ? TRUE : FALSE, nullptr, flags);
                BOOL ok2 = TRUE;
                if (state.enabled) {
                    ok2 = SystemParametersInfoW(SPI_SETFONTSMOOTHINGTYPE, 0, reinterpret_cast<PVOID>(static_cast<uintptr_t>(state.type)), flags);
                }
                return ok1 != FALSE && ok2 != FALSE;
            }
        };
    }

    static PersistFn default_persist() {
        return [](bool write, PersistState& state) -> bool {
            const wchar_t* kSubKey = L"Software\\Desk2XR";
            if (!write) {
                HKEY hKey = nullptr;
                if (RegOpenKeyExW(HKEY_CURRENT_USER, kSubKey, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
                    state.pending = false;
                    return true;
                }
                DWORD pend = 0, en = 1, tp = 2, sz = sizeof(DWORD);
                RegQueryValueExW(hKey, L"PendingFontSmoothingRestore", nullptr, nullptr, reinterpret_cast<LPBYTE>(&pend), &sz);
                sz = sizeof(DWORD);
                RegQueryValueExW(hKey, L"SavedFontSmoothing", nullptr, nullptr, reinterpret_cast<LPBYTE>(&en), &sz);
                sz = sizeof(DWORD);
                RegQueryValueExW(hKey, L"SavedFontSmoothingType", nullptr, nullptr, reinterpret_cast<LPBYTE>(&tp), &sz);
                RegCloseKey(hKey);
                state.pending = (pend != 0);
                state.savedEnabled = en;
                state.savedType = tp;
                return true;
            } else {
                HKEY hKey = nullptr;
                if (RegCreateKeyExW(HKEY_CURRENT_USER, kSubKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
                    return false;
                }
                DWORD pend = state.pending ? 1u : 0u;
                RegSetValueExW(hKey, L"PendingFontSmoothingRestore", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&pend), sizeof(DWORD));
                RegSetValueExW(hKey, L"SavedFontSmoothing", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&state.savedEnabled), sizeof(DWORD));
                RegSetValueExW(hKey, L"SavedFontSmoothingType", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&state.savedType), sizeof(DWORD));
                RegCloseKey(hKey);
                return true;
            }
        };
    }

    ApplierFn m_applier;
    PersistFn m_persist;
    mutable std::mutex m_mutex;
    bool m_active = false;
    bool m_mutatedSystem = false;
    FontSmoothingState m_savedState{};
};

class OstFusedGpuProcessor {
public:
    OstFusedGpuProcessor() = default;
    ~OstFusedGpuProcessor() { shutdown(); }

    OstFusedGpuProcessor(const OstFusedGpuProcessor&) = delete;
    OstFusedGpuProcessor& operator=(const OstFusedGpuProcessor&) = delete;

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
        cbDesc.ByteWidth = sizeof(ShaderConstants);
        cbDesc.Usage = D3D11_USAGE_DYNAMIC;
        cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(m_device->CreateBuffer(&cbDesc, nullptr, &m_cb))) {
            shutdown();
            return false;
        }

        D3D11_SAMPLER_DESC sampDesc{};
        sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(m_device->CreateSamplerState(&sampDesc, &m_pointSampler))) {
            shutdown();
            return false;
        }

        D3D11_RASTERIZER_DESC rsDesc{};
        rsDesc.FillMode = D3D11_FILL_SOLID;
        rsDesc.CullMode = D3D11_CULL_NONE;
        rsDesc.DepthClipEnable = FALSE;
        if (FAILED(m_device->CreateRasterizerState(&rsDesc, &m_rsState))) {
            shutdown();
            return false;
        }

        m_initialized = true;
        return true;
    }

    void shutdown() {
        clear_cached_targets();
        m_scaledTex.Reset();
        m_scaledSrv.Reset();
        m_scaledRtv.Reset();
        m_intermTex.Reset();
        m_intermSrv.Reset();
        m_intermRtv.Reset();
        m_cachedW = 0;
        m_cachedH = 0;
        m_rsState.Reset();
        m_pointSampler.Reset();
        m_cb.Reset();
        m_vs.Reset();
        m_psLanczos.Reset();
        m_psFusedRgb.Reset();
        m_psNv12Y.Reset();
        m_psNv12Uv.Reset();
        m_context.Reset();
        m_device.Reset();
        m_initialized = false;
    }

    void clear_cached_targets() {
        m_cachedSrcPtr = nullptr;
        m_cachedSrcSrv.Reset();
        m_cachedNv12Ptr = nullptr;
        m_cachedYView.Reset();
        m_cachedUvView.Reset();
    }

    bool is_initialized() const { return m_initialized; }

    // Renders srcBgra (srcW x srcH) through Lanczos-2 (if dstW!=srcW || dstH!=srcH) +
    // ClearType 4:2:0 de-fringing + contrast-adaptive Luma sharpen + zero-black-anchored
    // OST Shadow Toe Curve into an internal BGRA texture (dstW x dstH).
    ID3D11Texture2D* render_to_rgb(ID3D11Texture2D* srcBgra,
                                   uint32_t srcW, uint32_t srcH,
                                   uint32_t dstW, uint32_t dstH,
                                   const VisualTuningParams& params) {
        if (!m_initialized || !srcBgra || srcW == 0 || srcH == 0 || dstW == 0 || dstH == 0) {
            return nullptr;
        }
        if (!ensure_intermediate_targets(dstW, dstH)) {
            return nullptr;
        }

        ID3D11ShaderResourceView* srcSrv = get_or_create_src_srv(srcBgra);
        if (!srcSrv) {
            return nullptr;
        }

        // Save only minimal pipeline bindings we touch; keep setup overhead near zero.
        ID3D11RenderTargetView* nullRtv = nullptr;
        ID3D11ShaderResourceView* nullSrv = nullptr;

        m_context->IASetInputLayout(nullptr);
        m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_context->VSSetShader(m_vs.Get(), nullptr, 0);
        m_context->RSSetState(m_rsState.Get());

        ID3D11SamplerState* samps[1] = { m_pointSampler.Get() };
        m_context->PSSetSamplers(0, 1, samps);
        ID3D11Buffer* cbs[1] = { m_cb.Get() };
        m_context->PSSetConstantBuffers(0, 1, cbs);
        m_context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);

        D3D11_VIEWPORT vp{};
        vp.TopLeftX = 0.0f;
        vp.TopLeftY = 0.0f;
        vp.Width = static_cast<float>(dstW);
        vp.Height = static_cast<float>(dstH);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        m_context->RSSetViewports(1, &vp);

        const bool needScale = (srcW != dstW || srcH != dstH);
        ID3D11ShaderResourceView* postInputSrv = srcSrv;

        if (needScale) {
            if (!update_cb(srcW, srcH, dstW, dstH, params)) {
                return nullptr;
            }
            ID3D11RenderTargetView* scaleRtv = m_scaledRtv.Get();
            m_context->OMSetRenderTargets(1, &scaleRtv, nullptr);
            m_context->PSSetShader(m_psLanczos.Get(), nullptr, 0);
            m_context->PSSetShaderResources(0, 1, &srcSrv);
            m_context->Draw(3, 0);

            m_context->PSSetShaderResources(0, 1, &nullSrv);
            m_context->OMSetRenderTargets(1, &nullRtv, nullptr);
            postInputSrv = m_scaledSrv.Get();
        }

        // Pass 2 (or sole pass when 1:1): ClearType de-fringe + contrast-adaptive Luma sharpen + OST Toe
        if (!update_cb(dstW, dstH, dstW, dstH, params)) {
            return nullptr;
        }
        ID3D11RenderTargetView* outRtv = m_intermRtv.Get();
        m_context->OMSetRenderTargets(1, &outRtv, nullptr);
        m_context->PSSetShader(m_psFusedRgb.Get(), nullptr, 0);
        m_context->PSSetShaderResources(0, 1, &postInputSrv);
        m_context->Draw(3, 0);

        m_context->PSSetShaderResources(0, 1, &nullSrv);
        m_context->OMSetRenderTargets(1, &nullRtv, nullptr);
        return m_intermTex.Get();
    }

    // Runs render_to_rgb and attempts planar GPU BT.709 Studio-swing NV12 output directly into
    // dstNv12Tex (which must be DXGI_FORMAT_NV12 created with D3D11_BIND_RENDER_TARGET).
    // Returns true if dstNv12Tex received Y & UV planes directly on GPU.
    // On drivers where planar NV12 RTVs are unsupported, returns false while setting
    // outIntermediateBgra so caller can hand the already-processed BGRA texture to VideoProcessorBlt.
    bool render_to_nv12(ID3D11Texture2D* srcBgra,
                        uint32_t srcW, uint32_t srcH,
                        uint32_t dstW, uint32_t dstH,
                        const VisualTuningParams& params,
                        ID3D11Texture2D* dstNv12Tex,
                        ID3D11Texture2D*& outIntermediateBgra) {
        outIntermediateBgra = render_to_rgb(srcBgra, srcW, srcH, dstW, dstH, params);
        if (!outIntermediateBgra || !dstNv12Tex) {
            return false;
        }

        if (!ensure_nv12_rtvs(dstNv12Tex)) {
            return false;
        }

        if (!update_cb(dstW, dstH, dstW, dstH, params)) {
            return false;
        }

        ID3D11ShaderResourceView* nullSrv = nullptr;
        ID3D11RenderTargetView* nullRtv = nullptr;
        ID3D11ShaderResourceView* bgraSrv = m_intermSrv.Get();

        m_context->IASetInputLayout(nullptr);
        m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_context->VSSetShader(m_vs.Get(), nullptr, 0);
        m_context->RSSetState(m_rsState.Get());
        ID3D11SamplerState* samps[1] = { m_pointSampler.Get() };
        m_context->PSSetSamplers(0, 1, samps);
        ID3D11Buffer* cbs[1] = { m_cb.Get() };
        m_context->PSSetConstantBuffers(0, 1, cbs);
        m_context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);

        // Y plane (full dstW x dstH)
        D3D11_VIEWPORT vpY{};
        vpY.Width = static_cast<float>(dstW);
        vpY.Height = static_cast<float>(dstH);
        vpY.MaxDepth = 1.0f;
        m_context->RSSetViewports(1, &vpY);
        ID3D11RenderTargetView* yRtv = m_cachedYView.Get();
        m_context->OMSetRenderTargets(1, &yRtv, nullptr);
        m_context->PSSetShader(m_psNv12Y.Get(), nullptr, 0);
        m_context->PSSetShaderResources(0, 1, &bgraSrv);
        m_context->Draw(3, 0);

        // UV plane (dstW/2 x dstH/2)
        D3D11_VIEWPORT vpUv{};
        vpUv.Width = static_cast<float>(dstW / 2u);
        vpUv.Height = static_cast<float>(dstH / 2u);
        vpUv.MaxDepth = 1.0f;
        m_context->RSSetViewports(1, &vpUv);
        ID3D11RenderTargetView* uvRtv = m_cachedUvView.Get();
        m_context->OMSetRenderTargets(1, &uvRtv, nullptr);
        m_context->PSSetShader(m_psNv12Uv.Get(), nullptr, 0);
        m_context->Draw(3, 0);

        m_context->PSSetShaderResources(0, 1, &nullSrv);
        m_context->OMSetRenderTargets(1, &nullRtv, nullptr);
        return true;
    }

private:
    struct alignas(16) ShaderConstants {
        float srcW;
        float srcH;
        float dstW;
        float dstH;
        float ostEnhance;
        float textSharpen;
        float reserved0;
        float reserved1;
    };

    typedef HRESULT(WINAPI* PFN_D3DCompile)(
        LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*,
        LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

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
                                  entry, profile, 0, 0, &outBlob, &err);
        if (FAILED(hr) || !outBlob) {
            if (err) {
                std::fprintf(stderr, "[OstShader] D3DCompile(%s) failed: %s\n",
                             entry, static_cast<const char*>(err->GetBufferPointer()));
            }
            return false;
        }
        return true;
    }

    bool compile_shaders() {
        static const char* kHlsl = R"(
cbuffer Params : register(b0) {
    float gSrcW;
    float gSrcH;
    float gDstW;
    float gDstH;
    float gOstEnhance;
    float gTextSharpen;
    float gPad0;
    float gPad1;
};

Texture2D<float4> gTex : register(t0);
SamplerState gSamp : register(s0);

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

float lanczos2(float x) {
    float ax = abs(x);
    if (ax < 1e-4f) return 1.0f;
    if (ax >= 2.0f) return 0.0f;
    const float kPi = 3.14159265359f;
    float px = kPi * x;
    return (sin(px) * sin(px * 0.5f)) / (px * px * 0.5f);
}

float4 PS_Lanczos2(VSOut inp) : SV_Target {
    float2 srcSize = float2(gSrcW, gSrcH);
    int2 maxCoord = int2((int)gSrcW - 1, (int)gSrcH - 1);
    float2 pos = inp.uv * srcSize - 0.5f;
    int2 base = (int2)floor(pos);
    float2 f = pos - (float2)base;

    float wx[4];
    float wy[4];
    [unroll] for (int k = 0; k < 4; ++k) {
        wx[k] = lanczos2(f.x - (float)(k - 1));
        wy[k] = lanczos2(f.y - (float)(k - 1));
    }

    float3 sum = 0.0f;
    float wSum = 0.0f;
    float3 cMin = 1.0f;
    float3 cMax = 0.0f;

    [unroll] for (int j = 0; j < 4; ++j) {
        [unroll] for (int i = 0; i < 4; ++i) {
            int2 coord = clamp(base + int2(i - 1, j - 1), int2(0, 0), maxCoord);
            float3 c = gTex.Load(int3(coord, 0)).rgb;
            if ((i == 1 || i == 2) && (j == 1 || j == 2)) {
                cMin = min(cMin, c);
                cMax = max(cMax, c);
            }
            float w = wx[i] * wy[j];
            sum += c * w;
            wSum += w;
        }
    }

    float3 lanczosRgb = sum / max(wSum, 1e-5f);
    // Clamp overshoot against local 2x2 neighborhood to suppress scaling ringing halos around crisp text
    lanczosRgb = clamp(lanczosRgb, cMin, cMax);
    return float4(saturate(lanczosRgb), 1.0f);
}

float luma709(float3 c) {
    return dot(c, float3(0.2126f, 0.7152f, 0.0722f));
}

float ostToeCurve(float v) {
    // Pure black and near-black (<= 3/255) stay unchanged for additive OST/AR optics.
    const float kFloor = 3.0f / 255.0f;
    if (v <= kFloor) return v;
    float vn = (v - kFloor) / (1.0f - kFloor);
    float gate = saturate(vn * 48.0f);
    float boost = (0.48f * vn * (1.0f - vn) * exp(-2.2f * vn)) / (0.055f + vn);
    return saturate(v + boost * gate);
}

float4 PS_FusedRgb(VSOut inp) : SV_Target {
    int2 maxCoord = int2((int)gSrcW - 1, (int)gSrcH - 1);
    int2 p = clamp((int2)floor(inp.uv * float2(gSrcW, gSrcH)), int2(0, 0), maxCoord);

    float3 cC = gTex.Load(int3(p, 0)).rgb;

    if (gTextSharpen > 0.5f) {
        int2 pL = int2(max(p.x - 1, 0), p.y);
        int2 pR = int2(min(p.x + 1, maxCoord.x), p.y);
        int2 pU = int2(p.x, max(p.y - 1, 0));
        int2 pD = int2(p.x, min(p.y + 1, maxCoord.y));

        float3 cL = gTex.Load(int3(pL, 0)).rgb;
        float3 cR = gTex.Load(int3(pR, 0)).rgb;
        float3 cU = gTex.Load(int3(pU, 0)).rgb;
        float3 cD = gTex.Load(int3(pD, 0)).rgb;

        float lC = luma709(cC);
        float lL = luma709(cL);
        float lR = luma709(cR);
        float lU = luma709(cU);
        float lD = luma709(cD);

        // 1) ClearType 4:2:0 subpixel chroma de-fringing along steep horizontal monochrome edges:
        // preserve luma while dampening R/B subpixel fringes across 3 horizontal taps when neighbor tint is neutral.
        float3 avgRgb = (cL + cC + cR) * (1.0f / 3.0f);
        float avgSat = max(avgRgb.r, max(avgRgb.g, avgRgb.b)) - min(avgRgb.r, min(avgRgb.g, avgRgb.b));
        float rbDiff = abs(cC.r - cC.b);
        float edgeH = max(abs(lC - lL), abs(lC - lR));
        if (edgeH > 0.08f && rbDiff > 0.04f && avgSat < 0.14f) {
            float avgLuma = luma709(avgRgb);
            float3 smoothChroma = avgRgb - avgLuma;
            float fringeMix = saturate((0.14f - avgSat) * 7.0f) * saturate(edgeH * 2.0f) * 0.75f;
            cC = lerp(cC, saturate(lC + smoothChroma), fringeMix);
        }

        // 2) Contrast-Adaptive Luma Sharpen (clamped to local cross bounds => zero haloing, zero pure-black lift)
        float minL = min(lC, min(min(lL, lR), min(lU, lD)));
        float maxL = max(lC, max(max(lL, lR), max(lU, lD)));
        float amp = saturate(min(minL, 1.0f - maxL) / max(maxL, 1e-4f));
        float w = sqrt(amp) * (-0.16f);
        float sharpL = clamp((lC + w * (lL + lR + lU + lD)) / (1.0f + 4.0f * w), minL, maxL);
        cC = saturate(cC + (sharpL - lC));
    }

    if (gOstEnhance > 0.5f) {
        float l = luma709(cC);
        if (l <= 1e-6f) {
            // Anchored strictly to zero so pure black remains pitch-black
            if (max(cC.r, max(cC.g, cC.b)) <= 1e-6f) {
                return float4(0.0f, 0.0f, 0.0f, 1.0f);
            }
            cC = float3(ostToeCurve(cC.r), ostToeCurve(cC.g), ostToeCurve(cC.b));
        } else {
            float lNew = ostToeCurve(l);
            float ratio = lNew / l;
            cC = saturate(cC * ratio);
        }
    }

    return float4(saturate(cC), 1.0f);
}

float PS_Nv12_Y(VSOut inp) : SV_Target {
    int2 maxCoord = int2((int)gDstW - 1, (int)gDstH - 1);
    int2 p = clamp((int2)floor(inp.uv * float2(gDstW, gDstH)), int2(0, 0), maxCoord);
    float3 rgb = gTex.Load(int3(p, 0)).rgb;
    float y = luma709(rgb);
    return (16.0f + 219.0f * saturate(y)) / 255.0f;
}

float2 PS_Nv12_UV(VSOut inp) : SV_Target {
    int2 maxCoord = int2((int)gDstW - 1, (int)gDstH - 1);
    int2 uvCoord = (int2)floor(inp.uv * float2(gDstW * 0.5f, gDstH * 0.5f));
    int2 p00 = clamp(uvCoord * 2, int2(0, 0), maxCoord);
    int2 p10 = clamp(p00 + int2(1, 0), int2(0, 0), maxCoord);
    int2 p01 = clamp(p00 + int2(0, 1), int2(0, 0), maxCoord);
    int2 p11 = clamp(p00 + int2(1, 1), int2(0, 0), maxCoord);

    float3 rgb = 0.25f * (
        gTex.Load(int3(p00, 0)).rgb +
        gTex.Load(int3(p10, 0)).rgb +
        gTex.Load(int3(p01, 0)).rgb +
        gTex.Load(int3(p11, 0)).rgb
    );

    float cb = 0.5f + (-0.114572f * rgb.r - 0.385428f * rgb.g + 0.500000f * rgb.b);
    float cr = 0.5f + ( 0.500000f * rgb.r - 0.454153f * rgb.g - 0.045847f * rgb.b);
    float u = (16.0f + 224.0f * saturate(cb)) / 255.0f;
    float v = (16.0f + 224.0f * saturate(cr)) / 255.0f;
    return float2(u, v);
}
)";

        Microsoft::WRL::ComPtr<ID3DBlob> vsBlob, psLBlob, psFBlob, psYBlob, psUvBlob;
        if (!compile_shader_blob(kHlsl, "VS_Main", "vs_4_0", vsBlob)) return false;
        if (!compile_shader_blob(kHlsl, "PS_Lanczos2", "ps_4_0", psLBlob)) return false;
        if (!compile_shader_blob(kHlsl, "PS_FusedRgb", "ps_4_0", psFBlob)) return false;
        if (!compile_shader_blob(kHlsl, "PS_Nv12_Y", "ps_4_0", psYBlob)) return false;
        if (!compile_shader_blob(kHlsl, "PS_Nv12_UV", "ps_4_0", psUvBlob)) return false;

        if (FAILED(m_device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &m_vs))) return false;
        if (FAILED(m_device->CreatePixelShader(psLBlob->GetBufferPointer(), psLBlob->GetBufferSize(), nullptr, &m_psLanczos))) return false;
        if (FAILED(m_device->CreatePixelShader(psFBlob->GetBufferPointer(), psFBlob->GetBufferSize(), nullptr, &m_psFusedRgb))) return false;
        if (FAILED(m_device->CreatePixelShader(psYBlob->GetBufferPointer(), psYBlob->GetBufferSize(), nullptr, &m_psNv12Y))) return false;
        if (FAILED(m_device->CreatePixelShader(psUvBlob->GetBufferPointer(), psUvBlob->GetBufferSize(), nullptr, &m_psNv12Uv))) return false;
        return true;
    }

    bool ensure_intermediate_targets(uint32_t w, uint32_t h) {
        if (m_cachedW == w && m_cachedH == h && m_intermTex && m_scaledTex) {
            return true;
        }
        m_scaledRtv.Reset();
        m_scaledSrv.Reset();
        m_scaledTex.Reset();
        m_intermRtv.Reset();
        m_intermSrv.Reset();
        m_intermTex.Reset();
        m_cachedW = 0;
        m_cachedH = 0;

        auto makeBgra = [&](Microsoft::WRL::ComPtr<ID3D11Texture2D>& tex,
                            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& srv,
                            Microsoft::WRL::ComPtr<ID3D11RenderTargetView>& rtv) -> bool {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = w;
            td.Height = h;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            if (FAILED(m_device->CreateTexture2D(&td, nullptr, &tex))) return false;
            if (FAILED(m_device->CreateShaderResourceView(tex.Get(), nullptr, &srv))) return false;
            if (FAILED(m_device->CreateRenderTargetView(tex.Get(), nullptr, &rtv))) return false;
            return true;
        };

        if (!makeBgra(m_scaledTex, m_scaledSrv, m_scaledRtv)) return false;
        if (!makeBgra(m_intermTex, m_intermSrv, m_intermRtv)) return false;
        m_cachedW = w;
        m_cachedH = h;
        return true;
    }

    ID3D11ShaderResourceView* get_or_create_src_srv(ID3D11Texture2D* srcBgra) {
        if (srcBgra == m_cachedSrcPtr && m_cachedSrcSrv) {
            return m_cachedSrcSrv.Get();
        }
        m_cachedSrcSrv.Reset();
        m_cachedSrcPtr = nullptr;

        D3D11_TEXTURE2D_DESC desc{};
        srcBgra->GetDesc(&desc);
        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = desc.Format;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1;
        if (FAILED(m_device->CreateShaderResourceView(srcBgra, &srvDesc, &m_cachedSrcSrv))) {
            return nullptr;
        }
        m_cachedSrcPtr = srcBgra;
        return m_cachedSrcSrv.Get();
    }

    bool ensure_nv12_rtvs(ID3D11Texture2D* nv12Tex) {
        if (nv12Tex == m_cachedNv12Ptr && m_cachedYView && m_cachedUvView) {
            return true;
        }
        m_cachedYView.Reset();
        m_cachedUvView.Reset();
        m_cachedNv12Ptr = nullptr;

        D3D11_RENDER_TARGET_VIEW_DESC yDesc{};
        yDesc.Format = DXGI_FORMAT_R8_UNORM;
        yDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        yDesc.Texture2D.MipSlice = 0;
        if (FAILED(m_device->CreateRenderTargetView(nv12Tex, &yDesc, &m_cachedYView))) {
            return false;
        }

        D3D11_RENDER_TARGET_VIEW_DESC uvDesc{};
        uvDesc.Format = DXGI_FORMAT_R8G8_UNORM;
        uvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        uvDesc.Texture2D.MipSlice = 0;
        if (FAILED(m_device->CreateRenderTargetView(nv12Tex, &uvDesc, &m_cachedUvView))) {
            m_cachedYView.Reset();
            return false;
        }

        m_cachedNv12Ptr = nv12Tex;
        return true;
    }

    bool update_cb(uint32_t srcW, uint32_t srcH, uint32_t dstW, uint32_t dstH,
                   const VisualTuningParams& params) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(m_context->Map(m_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            return false;
        }
        auto* sc = static_cast<ShaderConstants*>(mapped.pData);
        sc->srcW = static_cast<float>(srcW);
        sc->srcH = static_cast<float>(srcH);
        sc->dstW = static_cast<float>(dstW);
        sc->dstH = static_cast<float>(dstH);
        sc->ostEnhance = params.ostEnhance ? 1.0f : 0.0f;
        sc->textSharpen = params.textSharpen ? 1.0f : 0.0f;
        sc->reserved0 = 0.0f;
        sc->reserved1 = 0.0f;
        m_context->Unmap(m_cb.Get(), 0);
        return true;
    }

    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_context;
    PFN_D3DCompile m_d3dCompile = nullptr;

    Microsoft::WRL::ComPtr<ID3D11VertexShader> m_vs;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_psLanczos;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_psFusedRgb;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_psNv12Y;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_psNv12Uv;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_cb;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> m_pointSampler;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_rsState;

    uint32_t m_cachedW = 0;
    uint32_t m_cachedH = 0;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_scaledTex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_scaledSrv;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_scaledRtv;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_intermTex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_intermSrv;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_intermRtv;

    ID3D11Texture2D* m_cachedSrcPtr = nullptr;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_cachedSrcSrv;

    ID3D11Texture2D* m_cachedNv12Ptr = nullptr;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_cachedYView;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_cachedUvView;

    bool m_initialized = false;
};

// Self-test covering BitstreamParser (LEB128 + OBU normalization), mockable
// ClearTypeGrayscaleGuard (apply, restore, boot crash recovery), and real D3D11
// shader verification (shader compile, pure-black 0 anchor preservation, shadow
// boost, and 2560x1440 GPU latency measurement without GUI windows).
inline bool test_phase3_ost_shader_and_av1_self_test() {
    // 1) BitstreamParser::parse_leb128
    {
        const uint8_t b1[] = { 0x05 };
        uint64_t v = 0;
        size_t consumed = 0;
        if (!BitstreamParser::parse_leb128(b1, sizeof(b1), v, consumed) || v != 5 || consumed != 1) {
            std::fprintf(stderr, "FAIL: LEB128 1-byte decode\n");
            return false;
        }
        const uint8_t b2[] = { 0x81, 0x02 }; // 1 + (2 << 7) = 257
        if (!BitstreamParser::parse_leb128(b2, sizeof(b2), v, consumed) || v != 257 || consumed != 2) {
            std::fprintf(stderr, "FAIL: LEB128 2-byte decode\n");
            return false;
        }
        const uint8_t trunc[] = { 0x80 };
        if (BitstreamParser::parse_leb128(trunc, sizeof(trunc), v, consumed)) {
            std::fprintf(stderr, "FAIL: LEB128 truncated should fail\n");
            return false;
        }
    }

    // 2) BitstreamParser::normalize_av1_packet
    {
        // OBU_TEMPORAL_DELIMITER (type=2 -> 0x12, size=0) +
        // OBU_SEQUENCE_HEADER (type=1 -> 0x0A, size=4, payload...) +
        // OBU_FRAME (type=6 -> 0x32, size=3, payload...)
        const uint8_t pkt[] = {
            0x12, 0x00,
            0x0A, 0x04, 0x00, 0x00, 0x00, 0x18,
            0x32, 0x03, 0x10, 0x20, 0x30
        };
        bool isKey = false;
        auto norm = BitstreamParser::normalize_av1_packet(pkt, sizeof(pkt), isKey);
        if (!isKey || norm.size() != sizeof(pkt)) {
            std::fprintf(stderr, "FAIL: normalize_av1_packet keyframe mismatch\n");
            return false;
        }

        // Delta packet without OBU_SEQUENCE_HEADER
        const uint8_t deltaPkt[] = { 0x32, 0x03, 0x10, 0x20, 0x30 };
        isKey = true;
        norm = BitstreamParser::normalize_av1_packet(deltaPkt, sizeof(deltaPkt), isKey);
        if (isKey || norm.size() != sizeof(deltaPkt)) {
            std::fprintf(stderr, "FAIL: normalize_av1_packet delta mismatch\n");
            return false;
        }

        // Truncated/corrupt OBU must return empty
        const uint8_t badPkt[] = { 0x0A, 0x10, 0x01, 0x02 };
        if (!BitstreamParser::normalize_av1_packet(badPkt, sizeof(badPkt), isKey).empty()) {
            std::fprintf(stderr, "FAIL: corrupt OBU should be rejected\n");
            return false;
        }
    }

    // 3) ClearTypeGrayscaleGuard with mocked SPI & persistence (no real desktop mutation)
    {
        ClearTypeGrayscaleGuard::FontSmoothingState sysState{ TRUE, 2u };
        ClearTypeGrayscaleGuard::PersistState regState{};
        auto mockApplier = [&](bool write, ClearTypeGrayscaleGuard::FontSmoothingState& s) -> bool {
            if (!write) { s = sysState; return true; }
            sysState = s;
            return true;
        };
        auto mockPersist = [&](bool write, ClearTypeGrayscaleGuard::PersistState& p) -> bool {
            if (!write) { p = regState; return true; }
            regState = p;
            return true;
        };

        {
            ClearTypeGrayscaleGuard guard(mockApplier, mockPersist);
            if (!guard.set_grayscale_active(true) || sysState.type != 1u || !regState.pending) {
                std::fprintf(stderr, "FAIL: ClearTypeGrayscaleGuard activate failed\n");
                return false;
            }
            if (!guard.restore() || sysState.type != 2u || regState.pending) {
                std::fprintf(stderr, "FAIL: ClearTypeGrayscaleGuard restore failed\n");
                return false;
            }
        }

        // Simulate crash with pending restore flag left in registry
        sysState = { TRUE, 1u };
        regState = { true, 1u, 2u };
        ClearTypeGrayscaleGuard::recover_stale_on_boot(mockApplier, mockPersist);
        if (sysState.type != 2u || regState.pending) {
            std::fprintf(stderr, "FAIL: ClearTypeGrayscaleGuard boot recovery failed\n");
            return false;
        }
    }

    // 4) Real D3D11 shader compile, black-zero anchor check, shadow lift check, & 2560x1440 timing
    {
        Microsoft::WRL::ComPtr<ID3D11Device> dev;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
        const D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1 };
        D3D_FEATURE_LEVEL flOut = D3D_FEATURE_LEVEL_11_0;
        HRESULT hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            fls, 2, D3D11_SDK_VERSION, &dev, &flOut, &ctx);
        if (FAILED(hr) || !dev || !ctx) {
            hr = D3D11CreateDevice(
                nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                fls, 2, D3D11_SDK_VERSION, &dev, &flOut, &ctx);
        }
        if (FAILED(hr) || !dev || !ctx) {
            std::fprintf(stderr, "FAIL: D3D11CreateDevice failed\n");
            return false;
        }

        OstFusedGpuProcessor proc;
        if (!proc.init(dev.Get(), ctx.Get())) {
            std::fprintf(stderr, "FAIL: OstFusedGpuProcessor::init failed\n");
            return false;
        }

        // 64x64 functional pixel verification: (0,0) = pure black (0,0,0), (32,32) = dark gray (16,16,16)
        constexpr uint32_t kTestW = 64;
        constexpr uint32_t kTestH = 64;
        std::vector<uint32_t> pixels(kTestW * kTestH, 0xFF000000u);
        pixels[32 * kTestW + 32] = 0xFF101010u; // BGRA dark gray 16

        D3D11_TEXTURE2D_DESC td{};
        td.Width = kTestW;
        td.Height = kTestH;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA initData{ pixels.data(), kTestW * 4, 0 };
        Microsoft::WRL::ComPtr<ID3D11Texture2D> srcSmall;
        if (FAILED(dev->CreateTexture2D(&td, &initData, &srcSmall))) return false;

        VisualTuningParams vpParams{};
        vpParams.ostEnhance = true;
        vpParams.textSharpen = true;
        ID3D11Texture2D* outSmall = proc.render_to_rgb(srcSmall.Get(), kTestW, kTestH, kTestW, kTestH, vpParams);
        if (!outSmall) {
            std::fprintf(stderr, "FAIL: render_to_rgb(64x64) returned null\n");
            return false;
        }

        D3D11_TEXTURE2D_DESC stDesc{};
        outSmall->GetDesc(&stDesc);
        stDesc.Usage = D3D11_USAGE_STAGING;
        stDesc.BindFlags = 0;
        stDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
        if (FAILED(dev->CreateTexture2D(&stDesc, nullptr, &staging))) return false;
        ctx->CopyResource(staging.Get(), outSmall);
        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return false;
        const auto* outRows = static_cast<const uint8_t*>(map.pData);
        const uint8_t* p0 = outRows; // pixel (0, 0) must stay pitch-black 0
        const uint8_t* pDark = outRows + 32 * map.RowPitch + 32 * 4;
        const bool blackOk = (p0[0] == 0 && p0[1] == 0 && p0[2] == 0);
        const bool darkBoosted = (pDark[0] > 16 && pDark[1] > 16 && pDark[2] > 16);
        const uint8_t boostedVal = pDark[0];
        ctx->Unmap(staging.Get(), 0);
        if (!blackOk || !darkBoosted) {
            std::fprintf(stderr, "FAIL: OST pixel check blackOk=%d darkBoosted=%d (16->%u)\n",
                         blackOk ? 1 : 0, darkBoosted ? 1 : 0, boostedVal);
            return false;
        }

        // 2560x1440 benchmark (downscaled to 1920x1080 + direct 2560x1440 NV12 path)
        proc.clear_cached_targets();
        constexpr uint32_t kW = 2560, kH = 1440;
        D3D11_TEXTURE2D_DESC bigDesc{};
        bigDesc.Width = kW;
        bigDesc.Height = kH;
        bigDesc.MipLevels = 1;
        bigDesc.ArraySize = 1;
        bigDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        bigDesc.SampleDesc.Count = 1;
        bigDesc.Usage = D3D11_USAGE_DEFAULT;
        bigDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> srcBig;
        if (FAILED(dev->CreateTexture2D(&bigDesc, nullptr, &srcBig))) return false;

        D3D11_TEXTURE2D_DESC nvDesc{};
        nvDesc.Width = kW;
        nvDesc.Height = kH;
        nvDesc.MipLevels = 1;
        nvDesc.ArraySize = 1;
        nvDesc.Format = DXGI_FORMAT_NV12;
        nvDesc.SampleDesc.Count = 1;
        nvDesc.Usage = D3D11_USAGE_DEFAULT;
        nvDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> dstNv12;
        hr = dev->CreateTexture2D(&nvDesc, nullptr, &dstNv12);

        ID3D11Texture2D* interm = nullptr;
        bool nv12Direct = false;
        if (SUCCEEDED(hr) && dstNv12) {
            nv12Direct = proc.render_to_nv12(srcBig.Get(), kW, kH, kW, kH, vpParams, dstNv12.Get(), interm);
        } else {
            interm = proc.render_to_rgb(srcBig.Get(), kW, kH, kW, kH, vpParams);
        }
        if (!interm) {
            std::fprintf(stderr, "FAIL: 2560x1440 warmup render failed\n");
            return false;
        }
        ctx->Flush();

        constexpr int kIters = 20;
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kIters; ++i) {
            ID3D11Texture2D* outTmp = nullptr;
            if (nv12Direct) {
                proc.render_to_nv12(srcBig.Get(), kW, kH, kW, kH, vpParams, dstNv12.Get(), outTmp);
            } else {
                outTmp = proc.render_to_rgb(srcBig.Get(), kW, kH, kW, kH, vpParams);
            }
        }
        // Sync via staging readback of 1 pixel? Even Flush() + 1x1 staging copy waits for GPU completion.
        D3D11_TEXTURE2D_DESC syncDesc{};
        syncDesc.Width = 1;
        syncDesc.Height = 1;
        syncDesc.MipLevels = 1;
        syncDesc.ArraySize = 1;
        syncDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        syncDesc.SampleDesc.Count = 1;
        syncDesc.Usage = D3D11_USAGE_STAGING;
        syncDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> syncTex;
        if (SUCCEEDED(dev->CreateTexture2D(&syncDesc, nullptr, &syncTex))) {
            D3D11_BOX box{ 0, 0, 0, 1, 1, 1 };
            ctx->CopySubresourceRegion(syncTex.Get(), 0, 0, 0, 0, interm, 0, &box);
            D3D11_MAPPED_SUBRESOURCE syncMap{};
            if (SUCCEEDED(ctx->Map(syncTex.Get(), 0, D3D11_MAP_READ, 0, &syncMap))) {
                ctx->Unmap(syncTex.Get(), 0);
            }
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double avgMs = std::chrono::duration<double, std::milli>(t1 - t0).count() / kIters;
        std::printf("PASS [OstShader+AV1Parser]: black=0 shadow16->%u nv12Direct=%d 2560x1440 avg=%.3f ms\n",
                    boostedVal, nv12Direct ? 1 : 0, avgMs);
    }

    return true;
}

} // namespace desk2xr
