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
#include <wincodec.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <winrt/base.h>

#include "media_core.hpp"
#include "logger_win.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace desk2xr {

// Encodes an NV12 frame into an in-memory JPEG using Windows Imaging Component (zero external DLLs).
inline bool encode_nv12_to_jpeg_wic(
    const Nv12Frame& frame,
    uint32_t maxEdge,
    int qualityPct,
    std::vector<uint8_t>& outJpeg
) {
    outJpeg.clear();
    uint32_t dstW = 0, dstH = 0;
    std::vector<uint8_t> bgra;
    convert_nv12_to_bgra_bt709_scaled(frame, maxEdge, dstW, dstH, bgra);
    if (dstW == 0 || dstH == 0 || bgra.empty()) return false;

    const HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comOwned = (coHr == S_OK);
    struct CoGuard {
        bool owned;
        ~CoGuard() { if (owned) CoUninitialize(); }
    } coGuard{ comOwned };

    winrt::com_ptr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(factory.put()))) || !factory) {
        return false;
    }

    winrt::com_ptr<IStream> memStream;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, memStream.put())) || !memStream) {
        return false;
    }

    winrt::com_ptr<IWICBitmapEncoder> encoder;
    if (FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, encoder.put())) || !encoder) {
        return false;
    }
    if (FAILED(encoder->Initialize(memStream.get(), WICBitmapEncoderNoCache))) {
        return false;
    }

    winrt::com_ptr<IWICBitmapFrameEncode> wicFrame;
    winrt::com_ptr<IPropertyBag2> props;
    if (FAILED(encoder->CreateNewFrame(wicFrame.put(), props.put())) || !wicFrame) {
        return false;
    }
    if (props) {
        PROPBAG2 opt{};
        opt.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT val{};
        VariantInit(&val);
        val.vt = VT_R4;
        val.fltVal = std::clamp(static_cast<float>(qualityPct) / 100.0f, 0.1f, 1.0f);
        props->Write(1, &opt, &val);
        VariantClear(&val);
    }
    if (FAILED(wicFrame->Initialize(props.get()))) {
        return false;
    }
    if (FAILED(wicFrame->SetSize(dstW, dstH))) {
        return false;
    }
    WICPixelFormatGUID pixFmt = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(wicFrame->SetPixelFormat(&pixFmt))) {
        return false;
    }
    const UINT stride = dstW * 4u;
    const UINT bufSize = stride * dstH;
    if (pixFmt == GUID_WICPixelFormat32bppBGRA) {
        if (FAILED(wicFrame->WritePixels(dstH, stride, bufSize, bgra.data()))) {
            return false;
        }
    } else {
        winrt::com_ptr<IWICBitmap> bmp;
        if (FAILED(factory->CreateBitmapFromMemory(dstW, dstH, GUID_WICPixelFormat32bppBGRA,
                                                   stride, bufSize, bgra.data(), bmp.put())) || !bmp) {
            return false;
        }
        winrt::com_ptr<IWICFormatConverter> conv;
        if (FAILED(factory->CreateFormatConverter(conv.put())) || !conv) {
            return false;
        }
        if (FAILED(conv->Initialize(bmp.get(), pixFmt, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
            return false;
        }
        if (FAILED(wicFrame->WriteSource(conv.get(), nullptr))) {
            return false;
        }
    }
    if (FAILED(wicFrame->Commit()) || FAILED(encoder->Commit())) {
        return false;
    }

    HGLOBAL hGlobal = nullptr;
    if (FAILED(GetHGlobalFromStream(memStream.get(), &hGlobal)) || !hGlobal) {
        return false;
    }
    const SIZE_T sz = GlobalSize(hGlobal);
    if (sz == 0) return false;
    const void* locked = GlobalLock(hGlobal);
    if (!locked) return false;
    outJpeg.assign(static_cast<const uint8_t*>(locked), static_cast<const uint8_t*>(locked) + sz);
    GlobalUnlock(hGlobal);
    return outJpeg.size() >= 4u && outJpeg[0] == 0xFFu && outJpeg[1] == 0xD8u;
}

// Clean-room Spout2 (BSD-2-Clause protocol) DirectX 11 shared texture sender.
// Publishes an NV12 stream as a BGRA32 shared texture named "Desk2XR AURA View" for OBS / VJ tools.
class Spout2SenderWin {
public:
    static constexpr const char* kDefaultSenderName = "Desk2XR AURA View";
    static constexpr size_t kNameLen = 256u;
    static constexpr int kMaxSenders = 64;

#pragma pack(push, 1)
    struct SharedTextureInfo {
        uint32_t shareHandle = 0;
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t format = 0; // DXGI_FORMAT_B8G8R8A8_UNORM = 87
        uint32_t usage = 0;
        wchar_t description[128]{};
        uint32_t partnerId = 0;
    };
#pragma pack(pop)
    static_assert(sizeof(SharedTextureInfo) == 280u, "Spout2 SharedTextureInfo must be 280 bytes");

    ~Spout2SenderWin() { stop(); }

    bool start(const std::string& senderName = kDefaultSenderName) {
        std::lock_guard<std::mutex> lk(m_mtx);
        stop_locked();
        m_senderName = senderName.empty() ? std::string(kDefaultSenderName) : senderName;
        if (!init_d3d_locked()) {
            stop_locked();
            return false;
        }
        m_active.store(true);
        return true;
    }

    void stop() {
        std::lock_guard<std::mutex> lk(m_mtx);
        stop_locked();
    }

    bool is_active() const { return m_active.load(std::memory_order_relaxed); }
    HANDLE current_share_handle() const { return m_shareHandle; }
    std::string sender_name() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_senderName;
    }

    bool send_nv12(const Nv12Frame& frame) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_active.load() || !m_d3dDev || !m_d3dCtx || !m_videoDev || !m_videoCtx) return false;
        if (frame.width == 0 || frame.height < 2u || frame.data.empty()) return false;
        const uint32_t fw = frame.width & ~1u;
        const uint32_t fh = frame.height & ~1u;

        if (!ensure_shared_texture_locked(fw, fh)) {
            return false;
        }
        if (!ensure_video_processor_locked(fw, fh)) {
            return false;
        }

        if (m_srcIsNv12) {
            m_d3dCtx->UpdateSubresource(m_srcTex.get(), 0, nullptr, frame.data.data(), fw, 0);
        } else {
            convert_nv12_to_bgra_bt709(frame.data.data(), fw, fh, m_bgraScratch);
            m_d3dCtx->UpdateSubresource(m_srcTex.get(), 0, nullptr, m_bgraScratch.data(), fw * 4u, 0);
        }

        winrt::com_ptr<ID3D11VideoContext1> vc1;
        if (SUCCEEDED(m_videoCtx->QueryInterface(IID_PPV_ARGS(vc1.put()))) && vc1) {
            vc1->VideoProcessorSetStreamColorSpace1(
                m_vp.get(), 0,
                m_srcIsNv12 ? DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709 : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
            vc1->VideoProcessorSetOutputColorSpace1(m_vp.get(), DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
        }

        RECT rc{ 0, 0, static_cast<LONG>(fw), static_cast<LONG>(fh) };
        m_videoCtx->VideoProcessorSetStreamFrameFormat(m_vp.get(), 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        m_videoCtx->VideoProcessorSetStreamSourceRect(m_vp.get(), 0, TRUE, &rc);
        m_videoCtx->VideoProcessorSetStreamDestRect(m_vp.get(), 0, TRUE, &rc);
        m_videoCtx->VideoProcessorSetOutputTargetRect(m_vp.get(), TRUE, &rc);

        D3D11_VIDEO_PROCESSOR_STREAM st{};
        st.Enable = TRUE;
        st.pInputSurface = m_inView.get();
        if (FAILED(m_videoCtx->VideoProcessorBlt(m_vp.get(), m_outView.get(), 0, 1, &st))) {
            if (m_srcIsNv12) {
                m_srcIsNv12 = false;
                m_inView = nullptr;
                m_srcTex = nullptr;
                return false;
            }
            return false;
        }
        m_d3dCtx->Flush();
        return true;
    }

private:
    bool init_d3d_locked() {
        static constexpr D3D_FEATURE_LEVEL kLevels[] = {
            D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0
        };
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                                       kLevels, ARRAYSIZE(kLevels), D3D11_SDK_VERSION,
                                       m_d3dDev.put(), nullptr, m_d3dCtx.put());
        if (FAILED(hr) || !m_d3dDev || !m_d3dCtx) {
            return false;
        }
        if (FAILED(m_d3dDev->QueryInterface(IID_PPV_ARGS(m_videoDev.put()))) || !m_videoDev ||
            FAILED(m_d3dCtx->QueryInterface(IID_PPV_ARGS(m_videoCtx.put()))) || !m_videoCtx) {
            return false;
        }
        return true;
    }

    bool ensure_shared_texture_locked(uint32_t w, uint32_t h) {
        if (m_sharedTex && m_outView && m_texW == w && m_texH == h) {
            return true;
        }
        m_outView = nullptr;
        m_sharedTex = nullptr;
        m_shareHandle = nullptr;
        m_vp = nullptr;
        m_vpEnum = nullptr;
        m_inView = nullptr;
        m_srcTex = nullptr;

        D3D11_TEXTURE2D_DESC td{};
        td.Width = w;
        td.Height = h;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;

        if (FAILED(m_d3dDev->CreateTexture2D(&td, nullptr, m_sharedTex.put())) || !m_sharedTex) {
            return false;
        }
        winrt::com_ptr<IDXGIResource> dxgiRes;
        if (FAILED(m_sharedTex->QueryInterface(IID_PPV_ARGS(dxgiRes.put()))) || !dxgiRes ||
            FAILED(dxgiRes->GetSharedHandle(&m_shareHandle)) || !m_shareHandle) {
            m_sharedTex = nullptr;
            return false;
        }
        m_texW = w;
        m_texH = h;
        publish_spout_metadata_locked(w, h);
        return true;
    }

    bool ensure_video_processor_locked(uint32_t w, uint32_t h) {
        if (!m_vp || !m_vpEnum || !m_outView) {
            D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{};
            cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
            cd.InputWidth = w;
            cd.InputHeight = h;
            cd.OutputWidth = w;
            cd.OutputHeight = h;
            cd.Usage = D3D11_VIDEO_USAGE_OPTIMAL_SPEED;
            if (FAILED(m_videoDev->CreateVideoProcessorEnumerator(&cd, m_vpEnum.put())) || !m_vpEnum ||
                FAILED(m_videoDev->CreateVideoProcessor(m_vpEnum.get(), 0, m_vp.put())) || !m_vp) {
                return false;
            }
            D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd{};
            ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
            ovd.Texture2D.MipSlice = 0;
            if (FAILED(m_videoDev->CreateVideoProcessorOutputView(m_sharedTex.get(), m_vpEnum.get(), &ovd, m_outView.put())) || !m_outView) {
                return false;
            }
        }
        if (!m_srcTex || !m_inView) {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = w;
            td.Height = h;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = m_srcIsNv12 ? DXGI_FORMAT_NV12 : DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = m_srcIsNv12 ? 0u : D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(m_d3dDev->CreateTexture2D(&td, nullptr, m_srcTex.put())) || !m_srcTex) {
                if (m_srcIsNv12) {
                    m_srcIsNv12 = false;
                    return ensure_video_processor_locked(w, h);
                }
                return false;
            }
            D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd{};
            ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
            if (FAILED(m_videoDev->CreateVideoProcessorInputView(m_srcTex.get(), m_vpEnum.get(), &ivd, m_inView.put())) || !m_inView) {
                m_srcTex = nullptr;
                if (m_srcIsNv12) {
                    m_srcIsNv12 = false;
                    return ensure_video_processor_locked(w, h);
                }
                return false;
            }
        }
        return true;
    }

    void publish_spout_metadata_locked(uint32_t w, uint32_t h) {
        // 1. Per-sender shared memory (280 bytes)
        if (!m_hSenderInfoMap) {
            m_hSenderInfoMap = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                                  0, sizeof(SharedTextureInfo), m_senderName.c_str());
        }
        if (m_hSenderInfoMap) {
            if (auto* info = static_cast<SharedTextureInfo*>(
                    MapViewOfFile(m_hSenderInfoMap, FILE_MAP_WRITE, 0, 0, sizeof(SharedTextureInfo)))) {
                std::memset(info, 0, sizeof(*info));
                info->shareHandle = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(m_shareHandle) & 0xFFFFFFFFULL);
                info->width = w;
                info->height = h;
                info->format = static_cast<uint32_t>(DXGI_FORMAT_B8G8R8A8_UNORM);
                info->usage = 0u;
                info->partnerId = 0u;
                UnmapViewOfFile(info);
            }
        }

        // 2. Register in global SpoutSenderNames table
        if (!m_hNamesMap) {
            m_hNamesMap = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                             0, static_cast<DWORD>(kNameLen * kMaxSenders), "SpoutSenderNames");
        }
        if (m_hNamesMap) {
            if (auto* table = static_cast<char*>(
                    MapViewOfFile(m_hNamesMap, FILE_MAP_ALL_ACCESS, 0, 0, kNameLen * kMaxSenders))) {
                bool exists = false;
                int emptySlot = -1;
                for (int i = 0; i < kMaxSenders; ++i) {
                    char* slot = table + i * kNameLen;
                    if (slot[0] == '\0') {
                        if (emptySlot < 0) emptySlot = i;
                    } else if (std::strncmp(slot, m_senderName.c_str(), kNameLen - 1) == 0) {
                        exists = true;
                        break;
                    }
                }
                if (!exists && emptySlot >= 0) {
                    char* slot = table + emptySlot * kNameLen;
                    std::memset(slot, 0, kNameLen);
                    std::strncpy(slot, m_senderName.c_str(), kNameLen - 1);
                }
                UnmapViewOfFile(table);
            }
        }

        // 3. Active sender name
        if (!m_hActiveMap) {
            m_hActiveMap = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                              0, static_cast<DWORD>(kNameLen), "ActiveSenderName");
        }
        if (m_hActiveMap) {
            if (auto* active = static_cast<char*>(
                    MapViewOfFile(m_hActiveMap, FILE_MAP_WRITE, 0, 0, kNameLen))) {
                std::memset(active, 0, kNameLen);
                std::strncpy(active, m_senderName.c_str(), kNameLen - 1);
                UnmapViewOfFile(active);
            }
        }
    }

    void unregister_spout_metadata_locked() {
        if (m_hNamesMap) {
            if (auto* table = static_cast<char*>(
                    MapViewOfFile(m_hNamesMap, FILE_MAP_ALL_ACCESS, 0, 0, kNameLen * kMaxSenders))) {
                for (int i = 0; i < kMaxSenders; ++i) {
                    char* slot = table + i * kNameLen;
                    if (std::strncmp(slot, m_senderName.c_str(), kNameLen - 1) == 0) {
                        std::memset(slot, 0, kNameLen);
                    }
                }
                UnmapViewOfFile(table);
            }
            CloseHandle(m_hNamesMap);
            m_hNamesMap = nullptr;
        }
        if (m_hActiveMap) {
            if (auto* active = static_cast<char*>(
                    MapViewOfFile(m_hActiveMap, FILE_MAP_ALL_ACCESS, 0, 0, kNameLen))) {
                if (std::strncmp(active, m_senderName.c_str(), kNameLen - 1) == 0) {
                    std::memset(active, 0, kNameLen);
                }
                UnmapViewOfFile(active);
            }
            CloseHandle(m_hActiveMap);
            m_hActiveMap = nullptr;
        }
        if (m_hSenderInfoMap) {
            CloseHandle(m_hSenderInfoMap);
            m_hSenderInfoMap = nullptr;
        }
    }

    void stop_locked() {
        m_active.store(false);
        unregister_spout_metadata_locked();
        m_inView = nullptr;
        m_outView = nullptr;
        m_srcTex = nullptr;
        m_sharedTex = nullptr;
        m_shareHandle = nullptr;
        m_vp = nullptr;
        m_vpEnum = nullptr;
        m_videoCtx = nullptr;
        m_videoDev = nullptr;
        m_d3dCtx = nullptr;
        m_d3dDev = nullptr;
        m_texW = 0;
        m_texH = 0;
        m_srcIsNv12 = true;
    }

    mutable std::mutex m_mtx;
    std::atomic<bool> m_active{ false };
    std::string m_senderName{ kDefaultSenderName };
    uint32_t m_texW = 0;
    uint32_t m_texH = 0;
    bool m_srcIsNv12 = true;
    HANDLE m_shareHandle = nullptr;
    HANDLE m_hSenderInfoMap = nullptr;
    HANDLE m_hNamesMap = nullptr;
    HANDLE m_hActiveMap = nullptr;
    std::vector<uint8_t> m_bgraScratch;
    winrt::com_ptr<ID3D11Device> m_d3dDev;
    winrt::com_ptr<ID3D11DeviceContext> m_d3dCtx;
    winrt::com_ptr<ID3D11VideoDevice> m_videoDev;
    winrt::com_ptr<ID3D11VideoContext> m_videoCtx;
    winrt::com_ptr<ID3D11VideoProcessorEnumerator> m_vpEnum;
    winrt::com_ptr<ID3D11VideoProcessor> m_vp;
    winrt::com_ptr<ID3D11Texture2D> m_srcTex;
    winrt::com_ptr<ID3D11VideoProcessorInputView> m_inView;
    winrt::com_ptr<ID3D11Texture2D> m_sharedTex;
    winrt::com_ptr<ID3D11VideoProcessorOutputView> m_outView;
};

} // namespace desk2xr
