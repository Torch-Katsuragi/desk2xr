#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include "sources.hpp"
#include "capture.hpp"
#include "sys_bridge_win.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace desk2xr {

inline bool get_jpeg_clsid(CLSID& outClsid) {
    static std::once_flag once;
    static CLSID cached{};
    static bool ok = false;
    std::call_once(once, []() {
        UINT num = 0, size = 0;
        if (Gdiplus::GetImageEncodersSize(&num, &size) != Gdiplus::Ok || size == 0) {
            return;
        }
        std::vector<uint8_t> buf(size);
        auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
        if (Gdiplus::GetImageEncoders(num, size, encoders) != Gdiplus::Ok) {
            return;
        }
        for (UINT i = 0; i < num; ++i) {
            if (encoders[i].MimeType && std::wcscmp(encoders[i].MimeType, L"image/jpeg") == 0) {
                cached = encoders[i].Clsid;
                ok = true;
                break;
            }
        }
    });
    if (ok) outClsid = cached;
    return ok;
}

inline bool encode_bgra_buffer_to_jpeg(const uint8_t* bgraData, int width, int height, int rowPitch,
                                       ULONG quality, std::vector<uint8_t>& outJpeg) {
    outJpeg.clear();
    if (!bgraData || width <= 0 || height <= 0 || rowPitch <= 0) return false;

    CLSID jpegClsid{};
    if (!get_jpeg_clsid(jpegClsid)) return false;

    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) || !stream) {
        return false;
    }

    bool ok = false;
    {
        Gdiplus::Bitmap bmp(width, height, rowPitch, PixelFormat32bppRGB, const_cast<BYTE*>(bgraData));
        Gdiplus::EncoderParameters ep{};
        ep.Count = 1;
        ep.Parameter[0].Guid = Gdiplus::EncoderQuality;
        ep.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
        ep.Parameter[0].NumberOfValues = 1;
        ep.Parameter[0].Value = &quality;

        if (bmp.Save(stream, &jpegClsid, &ep) == Gdiplus::Ok) {
            HGLOBAL hMemGlobal = nullptr;
            if (SUCCEEDED(GetHGlobalFromStream(stream, &hMemGlobal)) && hMemGlobal) {
                SIZE_T sz = GlobalSize(hMemGlobal);
                void* ptr = GlobalLock(hMemGlobal);
                if (ptr && sz > 0) {
                    outJpeg.resize(sz);
                    std::memcpy(outJpeg.data(), ptr, sz);
                    GlobalUnlock(hMemGlobal);
                    ok = true;
                }
            }
        }
    }

    stream->Release();
    return ok && !outJpeg.empty();
}

struct GpuThumbResources {
    uint32_t srcW = 0;
    uint32_t srcH = 0;
    uint32_t dstW = 0;
    uint32_t dstH = 0;
    UINT mipLevel = 3;
    winrt::com_ptr<ID3D11Texture2D> mipTex;
    winrt::com_ptr<ID3D11ShaderResourceView> mipSrv;
    winrt::com_ptr<ID3D11Texture2D> stagingTex;

    void reset() {
        stagingTex = nullptr;
        mipSrv = nullptr;
        mipTex = nullptr;
        srcW = srcH = dstW = dstH = 0;
    }
};

inline bool downscale_texture_to_jpeg(ID3D11Device* dev, ID3D11DeviceContext* ctx,
                                      ID3D11Texture2D* srcTex, uint32_t srcW, uint32_t srcH,
                                      GpuThumbResources& res, ULONG quality, std::vector<uint8_t>& outJpeg) {
    if (!dev || !ctx || !srcTex || srcW == 0 || srcH == 0) return false;

    UINT mipLevel = (srcW >= 1280) ? 3u : 2u;
    uint32_t dstW = std::max(1u, srcW >> mipLevel);
    uint32_t dstH = std::max(1u, srcH >> mipLevel);

    if (!res.mipTex || !res.mipSrv || !res.stagingTex ||
        res.srcW != srcW || res.srcH != srcH || res.mipLevel != mipLevel) {
        res.reset();

        D3D11_TEXTURE2D_DESC td{};
        td.Width = srcW;
        td.Height = srcH;
        td.MipLevels = mipLevel + 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, res.mipTex.put()))) {
            res.reset();
            return false;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MostDetailedMip = 0;
        srvDesc.Texture2D.MipLevels = mipLevel + 1;
        if (FAILED(dev->CreateShaderResourceView(res.mipTex.get(), &srvDesc, res.mipSrv.put()))) {
            res.reset();
            return false;
        }

        D3D11_TEXTURE2D_DESC sd{};
        sd.Width = dstW;
        sd.Height = dstH;
        sd.MipLevels = 1;
        sd.ArraySize = 1;
        sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.SampleDesc.Count = 1;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(dev->CreateTexture2D(&sd, nullptr, res.stagingTex.put()))) {
            res.reset();
            return false;
        }

        res.srcW = srcW;
        res.srcH = srcH;
        res.dstW = dstW;
        res.dstH = dstH;
        res.mipLevel = mipLevel;
    }

    D3D11_BOX box{ 0, 0, 0, srcW, srcH, 1 };
    ctx->CopySubresourceRegion(res.mipTex.get(), 0, 0, 0, 0, srcTex, 0, &box);
    ctx->GenerateMips(res.mipSrv.get());
    ctx->CopySubresourceRegion(res.stagingTex.get(), 0, 0, 0, 0, res.mipTex.get(), mipLevel, nullptr);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(res.stagingTex.get(), 0, D3D11_MAP_READ, 0, &mapped))) {
        return false;
    }
    bool ok = encode_bgra_buffer_to_jpeg(
        static_cast<const uint8_t*>(mapped.pData),
        static_cast<int>(res.dstW),
        static_cast<int>(res.dstH),
        static_cast<int>(mapped.RowPitch),
        quality,
        outJpeg
    );
    ctx->Unmap(res.stagingTex.get(), 0);
    return ok;
}

class WgcThumbnailManager {
public:
    ~WgcThumbnailManager() { stop(); }

    void stop() {
        std::lock_guard<std::mutex> lock(m_samplerMutex);
        m_d3dPhys = D3DContext{};
        m_d3dVirt = D3DContext{};
        m_physReady = false;
        m_virtReady = false;
        m_physGpuRes.reset();
        m_virtGpuRes.reset();
        m_physFrameCopy = nullptr;
        m_virtFrameCopy = nullptr;
    }

    bool recently_requested() const {
        int64_t lastMs = m_lastClientThumbReqMs.load();
        if (lastMs == 0) return false;
        int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()
        ).count();
        return (nowMs - lastMs) < 6000;
    }

    void update_from_stream(const std::string& monId, ID3D11Device* dev, ID3D11DeviceContext* ctx,
                            ID3D11Texture2D* frameTex, uint32_t w, uint32_t h,
                            GpuThumbResources& streamThumbRes) {
        if (monId.empty() || !recently_requested()) return;

        auto now = std::chrono::steady_clock::now();
        {
            std::lock_guard<std::mutex> lock(m_cacheMutex);
            auto it = m_cache.find(monId);
            if (it != m_cache.end() && !it->second.jpeg.empty() &&
                (now - it->second.updatedAt) < std::chrono::milliseconds(3500)) {
                return;
            }
        }

        std::vector<uint8_t> jpeg;
        if (!downscale_texture_to_jpeg(dev, ctx, frameTex, w, h, streamThumbRes, 60, jpeg)) {
            return;
        }

        {
            std::lock_guard<std::mutex> lock(m_cacheMutex);
            auto& entry = m_cache[monId];
            entry.jpeg = std::move(jpeg);
            entry.updatedAt = std::chrono::steady_clock::now();
        }
    }

    void invalidate(const std::string& monId) {
        if (monId.empty()) return;
        std::lock_guard<std::mutex> lock(m_cacheMutex);
        m_cache.erase(monId);
    }

    bool get_thumbnail_jpeg(const MonitorSource& mon, ULONG quality, std::vector<uint8_t>& outJpeg) {
        outJpeg.clear();
        if (mon.id.empty() || !mon.hmon || mon.width <= 0 || mon.height <= 0) return false;

        auto now = std::chrono::steady_clock::now();
        m_lastClientThumbReqMs.store(
            std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count()
        );

        {
            std::lock_guard<std::mutex> lock(m_cacheMutex);
            auto it = m_cache.find(mon.id);
            if (it != m_cache.end() && !it->second.jpeg.empty() &&
                (now - it->second.updatedAt) < std::chrono::milliseconds(3500)) {
                outJpeg = it->second.jpeg;
                return true;
            }
        }

        std::lock_guard<std::mutex> lock(m_samplerMutex);
        D3DContext& d3d = mon.is_virtual ? m_virtD3d(mon.hmon) : m_physD3d(mon.hmon);
        if (!d3d.device) return false;

        winrt::com_ptr<ID3D11Texture2D>& frameCopy = mon.is_virtual ? m_virtFrameCopy : m_physFrameCopy;
        GpuThumbResources& gpuRes = mon.is_virtual ? m_virtGpuRes : m_physGpuRes;

        if (SysBridgeClient::instance().is_secure_desktop_active()) {
            std::vector<uint8_t> secBgra;
            uint64_t shmSeq = 0;
            RECT vp{}, capRc{};
            int sw = std::clamp(mon.width, 64, 4096);
            int sh = std::clamp(mon.height, 64, 4096);
            if (static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4ull <= SYS_MAX_FRAME_BYTES &&
                SysBridgeClient::instance().copy_secure_letterboxed(sw, sh, secBgra, shmSeq, vp, capRc) &&
                detail::WinlogonCapturer::is_bgra_mostly_nonblack(
                    secBgra.data(), sw, sh, static_cast<size_t>(sw) * 4u) &&
                encode_bgra_buffer_to_jpeg(secBgra.data(), sw, sh, sw * 4, quality, outJpeg)) {
                // Downscale by sampling via existing GpuThumbResources if texture upload is cheap,
                // or upload to GPU mip chain to keep launcher thumbnail small and fast.
                if (frameCopy) {
                    D3D11_TEXTURE2D_DESC fd{};
                    frameCopy->GetDesc(&fd);
                    if (static_cast<int>(fd.Width) != sw || static_cast<int>(fd.Height) != sh) {
                        frameCopy = nullptr;
                    }
                }
                if (!frameCopy) {
                    D3D11_TEXTURE2D_DESC td{};
                    td.Width = static_cast<UINT>(sw);
                    td.Height = static_cast<UINT>(sh);
                    td.MipLevels = 1;
                    td.ArraySize = 1;
                    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                    td.SampleDesc.Count = 1;
                    td.Usage = D3D11_USAGE_DEFAULT;
                    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                    d3d.device->CreateTexture2D(&td, nullptr, frameCopy.put());
                }
                if (frameCopy) {
                    std::vector<uint8_t> scaledJpeg;
                    d3d.context->UpdateSubresource(frameCopy.get(), 0, nullptr, secBgra.data(), static_cast<UINT>(sw * 4), 0);
                    if (downscale_texture_to_jpeg(d3d.device.get(), d3d.context.get(), frameCopy.get(),
                                                  static_cast<uint32_t>(sw), static_cast<uint32_t>(sh),
                                                  gpuRes, quality, scaledJpeg)) {
                        outJpeg = std::move(scaledJpeg);
                    }
                }
                std::lock_guard<std::mutex> cLock(m_cacheMutex);
                auto& entry = m_cache[mon.id];
                entry.jpeg = outJpeg;
                entry.updatedAt = std::chrono::steady_clock::now();
                return true;
            }
        }

        WgcCapture cap;
        if (!cap.start_monitor(d3d, mon.hmon) || !cap.wait_first_frame(300)) {
            cap.stop();
            return false;
        }

        uint32_t w = 0, h = 0;
        uint64_t seq = 0;
        bool copied = cap.copy_latest_frame(d3d.device.get(), d3d.context.get(), frameCopy, w, h, seq);
        cap.stop();
        if (!copied) return false;

        if (!downscale_texture_to_jpeg(d3d.device.get(), d3d.context.get(),
                                       frameCopy.get(), w, h, gpuRes, quality, outJpeg)) {
            return false;
        }

        {
            std::lock_guard<std::mutex> cLock(m_cacheMutex);
            auto& entry = m_cache[mon.id];
            entry.jpeg = outJpeg;
            entry.updatedAt = std::chrono::steady_clock::now();
        }
        return true;
    }

private:
    struct CachedEntry {
        std::vector<uint8_t> jpeg;
        std::chrono::steady_clock::time_point updatedAt{};
    };

    D3DContext& m_virtD3d(HMONITOR hmon) {
        if (!m_virtReady) {
            m_virtReady = create_d3d_context(m_d3dVirt, hmon);
        }
        return m_d3dVirt;
    }

    D3DContext& m_physD3d(HMONITOR hmon) {
        if (!m_physReady) {
            m_physReady = create_d3d_context(m_d3dPhys, hmon);
        }
        return m_d3dPhys;
    }

    std::mutex m_cacheMutex;
    std::unordered_map<std::string, CachedEntry> m_cache;

    std::mutex m_samplerMutex;
    D3DContext m_d3dPhys;
    D3DContext m_d3dVirt;
    bool m_physReady = false;
    bool m_virtReady = false;
    winrt::com_ptr<ID3D11Texture2D> m_physFrameCopy;
    winrt::com_ptr<ID3D11Texture2D> m_virtFrameCopy;
    GpuThumbResources m_physGpuRes;
    GpuThumbResources m_virtGpuRes;

    std::atomic<int64_t> m_lastClientThumbReqMs{ 0 };
};

} // namespace desk2xr
