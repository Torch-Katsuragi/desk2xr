#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include "cursor_vis_win.hpp"
#include "blackout_cursor_win.hpp"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include <algorithm>
#include <mutex>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <string>

namespace desk2xr {

struct D3DContext {
    winrt::com_ptr<ID3D11Device> device;
    winrt::com_ptr<ID3D11DeviceContext> context;
    winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice winrtDevice{ nullptr };
    std::string adapterName;
    LUID adapterLuid{};
    bool hasAdapterLuid = false;
};

inline bool create_d3d_context(D3DContext& out, HMONITOR targetHmon = nullptr) {
    winrt::com_ptr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.put())))) return false;

    winrt::com_ptr<IDXGIAdapter1> matchedAdapter;
    LUID matchedLuid{};
    std::wstring matchedDescW;

    winrt::com_ptr<IDXGIAdapter1> bestAdapter;
    SIZE_T bestVram = 0;
    bool bestIsNvidia = false;
    std::wstring bestDescW;
    LUID bestLuid{};
    bool hasBestLuid = false;

    for (UINT i = 0; ; ++i) {
        winrt::com_ptr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(i, adapter.put()) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc))) continue;
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;

        if (targetHmon && !matchedAdapter) {
            for (UINT j = 0; ; ++j) {
                winrt::com_ptr<IDXGIOutput> output;
                if (adapter->EnumOutputs(j, output.put()) == DXGI_ERROR_NOT_FOUND) break;
                DXGI_OUTPUT_DESC od{};
                if (SUCCEEDED(output->GetDesc(&od)) && od.Monitor == targetHmon) {
                    matchedAdapter = adapter;
                    matchedLuid = desc.AdapterLuid;
                    matchedDescW = desc.Description;
                    break;
                }
            }
        }

        bool isNvidia = (desc.VendorId == 0x10DE);
        if (!bestAdapter || (isNvidia && !bestIsNvidia) || (isNvidia == bestIsNvidia && desc.DedicatedVideoMemory > bestVram)) {
            bestAdapter = adapter;
            bestVram = desc.DedicatedVideoMemory;
            bestIsNvidia = isNvidia;
            bestDescW = desc.Description;
            bestLuid = desc.AdapterLuid;
            hasBestLuid = true;
        }
    }

    winrt::com_ptr<IDXGIAdapter1> chosenAdapter = matchedAdapter ? matchedAdapter : bestAdapter;
    if (matchedAdapter) {
        out.adapterLuid = matchedLuid;
        out.hasAdapterLuid = true;
        bestDescW = matchedDescW;
    } else {
        out.adapterLuid = bestLuid;
        out.hasAdapterLuid = hasBestLuid;
    }

    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    D3D_FEATURE_LEVEL chosenLevel{};

    HRESULT hr = D3D11CreateDevice(
        chosenAdapter.get(),
        chosenAdapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        flags,
        levels,
        ARRAYSIZE(levels),
        D3D11_SDK_VERSION,
        out.device.put(),
        &chosenLevel,
        out.context.put()
    );
    if (FAILED(hr)) {
        // Fallback without VIDEO_SUPPORT flag if needed
        hr = D3D11CreateDevice(
            chosenAdapter.get(),
            chosenAdapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            levels,
            ARRAYSIZE(levels),
            D3D11_SDK_VERSION,
            out.device.put(),
            &chosenLevel,
            out.context.put()
        );
        if (FAILED(hr)) return false;
    }

    winrt::com_ptr<ID3D10Multithread> mt;
    if (SUCCEEDED(out.device->QueryInterface(IID_PPV_ARGS(mt.put())))) {
        mt->SetMultithreadProtected(TRUE);
    }

    winrt::com_ptr<IDXGIDevice> dxgiDevice;
    if (FAILED(out.device->QueryInterface(IID_PPV_ARGS(dxgiDevice.put())))) return false;
    dxgiDevice->SetGPUThreadPriority(7);

    winrt::com_ptr<IInspectable> insp;
    if (FAILED(CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.get(), insp.put()))) return false;
    out.winrtDevice = insp.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();

    if (!bestDescW.empty()) {
        int len = WideCharToMultiByte(CP_UTF8, 0, bestDescW.data(), (int)bestDescW.size(), nullptr, 0, nullptr, nullptr);
        if (len > 0) {
            out.adapterName.resize(len);
            WideCharToMultiByte(CP_UTF8, 0, bestDescW.data(), (int)bestDescW.size(), out.adapterName.data(), len, nullptr, nullptr);
        }
    }
    return true;
}

class GpuNonBlackProbe {
public:
    void reset() {
        m_staging = nullptr;
        m_fmt = DXGI_FORMAT_UNKNOWN;
    }

    // True if >=3 sampled pixels across the 12 desktop/taskbar ROIs rise above DWM pure-black masking.
    bool has_visible_content(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* tex) {
        if (!dev || !ctx || !tex) return false;
        D3D11_TEXTURE2D_DESC desc{};
        tex->GetDesc(&desc);
        if (desc.SampleDesc.Count != 1 || desc.Width < 16 || desc.Height < 16) {
            return true;
        }
        if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM &&
            desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM_SRGB &&
            desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM &&
            desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) {
            return true;
        }
        if (!m_staging || m_fmt != desc.Format) {
            m_staging = nullptr;
            m_fmt = DXGI_FORMAT_UNKNOWN;
            D3D11_TEXTURE2D_DESC sd{};
            sd.Width = 16;
            sd.Height = 24;
            sd.MipLevels = 1;
            sd.ArraySize = 1;
            sd.Format = desc.Format;
            sd.SampleDesc.Count = 1;
            sd.Usage = D3D11_USAGE_STAGING;
            sd.BindFlags = 0;
            sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(dev->CreateTexture2D(&sd, nullptr, m_staging.put()))) {
                return true;
            }
            m_fmt = desc.Format;
        }

        const uint32_t marginX = std::min<uint32_t>(desc.Width / 12, desc.Width - 16);
        const uint32_t xs[3] = {
            marginX,
            (desc.Width - 16) / 2,
            desc.Width - 16 - marginX
        };
        const uint32_t ys[4] = {
            std::min<uint32_t>(desc.Height / 8, desc.Height - 2),
            (desc.Height - 2) / 2,
            std::min<uint32_t>((desc.Height * 3) / 4, desc.Height - 2),
            (desc.Height >= 24) ? (desc.Height - 20) : (desc.Height - 2)
        };

        UINT boxIdx = 0;
        for (int ry = 0; ry < 4; ++ry) {
            for (int rx = 0; rx < 3; ++rx) {
                D3D11_BOX box{ xs[rx], ys[ry], 0, xs[rx] + 16, ys[ry] + 2, 1 };
                ctx->CopySubresourceRegion(m_staging.get(), 0, 0, boxIdx * 2, 0, tex, 0, &box);
                ++boxIdx;
            }
        }

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(m_staging.get(), 0, D3D11_MAP_READ, 0, &mapped))) {
            return true;
        }
        int litCount = 0;
        const uint8_t* base = static_cast<const uint8_t*>(mapped.pData);
        for (int row = 0; row < 24; ++row) {
            const uint8_t* rowPtr = base + static_cast<size_t>(row) * mapped.RowPitch;
            for (int col = 0; col < 16; ++col) {
                const uint8_t* px = rowPtr + static_cast<size_t>(col) * 4u;
                if (px[0] > 6 || px[1] > 6 || px[2] > 6) {
                    if (++litCount >= 3) {
                        ctx->Unmap(m_staging.get(), 0);
                        return true;
                    }
                }
            }
        }
        ctx->Unmap(m_staging.get(), 0);
        return litCount >= 3;
    }

private:
    winrt::com_ptr<ID3D11Texture2D> m_staging;
    DXGI_FORMAT m_fmt = DXGI_FORMAT_UNKNOWN;
};

class WgcCapture {
public:
    ~WgcCapture() { stop(); }

    bool start_monitor(const D3DContext& d3d, HMONITOR hmon) {
        try {
            auto interop = winrt::get_activation_factory<winrt::Windows::Graphics::Capture::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
            winrt::Windows::Graphics::Capture::GraphicsCaptureItem item{ nullptr };
            HRESULT hr = interop->CreateForMonitor(hmon, winrt::guid_of<winrt::Windows::Graphics::Capture::GraphicsCaptureItem>(), winrt::put_abi(item));
            if (FAILED(hr) || !item) return false;
            m_isMonitor = true;
            m_hmon = hmon;
            m_hwnd = nullptr;
            return start_item(d3d, item);
        } catch (...) {
            return false;
        }
    }

    bool start_window(const D3DContext& d3d, HWND hwnd) {
        try {
            auto interop = winrt::get_activation_factory<winrt::Windows::Graphics::Capture::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
            winrt::Windows::Graphics::Capture::GraphicsCaptureItem item{ nullptr };
            HRESULT hr = interop->CreateForWindow(hwnd, winrt::guid_of<winrt::Windows::Graphics::Capture::GraphicsCaptureItem>(), winrt::put_abi(item));
            if (FAILED(hr) || !item) return false;
            m_isMonitor = false;
            m_hmon = nullptr;
            m_hwnd = hwnd;
            return start_item(d3d, item);
        } catch (...) {
            return false;
        }
    }

    void stop() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stopped = true;
        if (m_session) {
            try { m_session.Close(); } catch (...) {}
            m_session = nullptr;
        }
        if (m_framePool) {
            try { m_framePool.FrameArrived(m_token); } catch (...) {}
            try { m_framePool.Close(); } catch (...) {}
            m_framePool = nullptr;
        }
        m_cursorComp.reset();
        m_item = nullptr;
        m_latestTex = nullptr;
        if (m_d3d.context) m_d3d.context->Flush();
        m_cv.notify_all();
    }

    bool wait_first_frame(uint32_t timeoutMs) {
        std::unique_lock<std::mutex> lock(m_mutex);
        return m_cv.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&]() {
            return m_seq > 0 || m_stopped || m_closed;
        }) && m_seq > 0;
    }

    bool wait_for_frame(uint64_t lastSeq, uint32_t timeoutMs) {
        std::unique_lock<std::mutex> lock(m_mutex);
        return m_cv.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&]() {
            return m_seq != lastSeq || m_stopped || m_closed;
        });
    }

    bool wait_for_frame_or_wake(uint64_t lastSeq, uint64_t lastWakeSeq, uint32_t timeoutMs) {
        std::unique_lock<std::mutex> lock(m_mutex);
        return m_cv.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&]() {
            return m_seq != lastSeq || m_wakeSeq != lastWakeSeq || m_stopped || m_closed;
        });
    }

    void wake() {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_wakeSeq++;
        }
        m_cv.notify_all();
    }

    uint64_t latest_wake_seq() {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_wakeSeq;
    }

    // Copies the latest captured GPU texture into dstTex (recreating dstTex if size differs),
    // or directly into directDstTex when provided and dimensions/format match 1:1 BGRA8.
    bool copy_latest_frame(ID3D11Device* device, ID3D11DeviceContext* ctx,
                           winrt::com_ptr<ID3D11Texture2D>& dstTex,
                           uint32_t& outW, uint32_t& outH, uint64_t& outSeq,
                           ID3D11Texture2D* directDstTex = nullptr,
                           uint32_t directW = 0, uint32_t directH = 0,
                           bool* outUsedDirect = nullptr,
                           bool allowCursorComposite = true) {
        if (outUsedDirect) *outUsedDirect = false;
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_latestTex || m_width == 0 || m_height == 0) return false;

        D3D11_TEXTURE2D_DESC latestDesc{};
        m_latestTex->GetDesc(&latestDesc);
        ID3D11Texture2D* targetTex = nullptr;
        if (directDstTex && m_width == directW && m_height == directH &&
            latestDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM) {
            targetTex = directDstTex;
            if (outUsedDirect) *outUsedDirect = true;
        } else {
            constexpr UINT kReqBind = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            bool needAlloc = true;
            if (dstTex) {
                D3D11_TEXTURE2D_DESC dstDesc{};
                dstTex->GetDesc(&dstDesc);
                if (dstDesc.Width == m_width && dstDesc.Height == m_height &&
                    dstDesc.Format == latestDesc.Format &&
                    (dstDesc.BindFlags & kReqBind) == kReqBind) {
                    needAlloc = false;
                    m_dstW = m_width;
                    m_dstH = m_height;
                }
            }
            if (needAlloc) {
                D3D11_TEXTURE2D_DESC desc = latestDesc;
                desc.BindFlags = kReqBind;
                desc.MiscFlags = 0;
                desc.Usage = D3D11_USAGE_DEFAULT;
                desc.CPUAccessFlags = 0;
                dstTex = nullptr;
                if (FAILED(device->CreateTexture2D(&desc, nullptr, dstTex.put()))) return false;
                m_dstW = m_width;
                m_dstH = m_height;
            }
            targetTex = dstTex.get();
        }
        ctx->CopyResource(targetTex, m_latestTex.get());
        outW = m_width;
        outH = m_height;
        outSeq = m_seq;

        // Always composite the live OS cursor on the GPU at full stream frame rate (72/60 fps) instead of
        // relying on WGC's baked-in cursor, because IddCx virtual displays (MttVDD) throttle cursor-only
        // WGC FrameArrived callbacks to ~18-24 fps when underlying desktop pixels are static.
        if (allowCursorComposite) {
            composite_cursor_locked(device, ctx, targetTex, outW, outH);
        }
        return true;
    }

    void composite_cursor_on_texture(ID3D11Device* device, ID3D11DeviceContext* ctx,
                                     ID3D11Texture2D* targetTex, uint32_t outW, uint32_t outH) {
        std::lock_guard<std::mutex> lock(m_mutex);
        composite_cursor_locked(device, ctx, targetTex, outW, outH);
    }

    uint64_t latest_seq() {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_seq;
    }

    bool is_closed() {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_closed;
    }

private:
    void composite_cursor_locked(ID3D11Device* device, ID3D11DeviceContext* ctx,
                                 ID3D11Texture2D* targetTex, uint32_t outW, uint32_t outH) {
        CURSORINFO ci{};
        ci.cbSize = sizeof(CURSORINFO);
        DWORD cFlags = GetCursorInfo(&ci) ? ci.flags : 0;
        if (ci.hCursor && TouchCursorVisibility::instance().should_capture_cursor(cFlags, ci.ptScreenPos)) {
            RECT capRc{};
            HMONITOR effHmon = m_hmon;
            if (m_isMonitor && m_hmon) {
                MONITORINFO mi{};
                mi.cbSize = sizeof(mi);
                if (GetMonitorInfoW(m_hmon, &mi)) capRc = mi.rcMonitor;
            } else if (!m_isMonitor && m_hwnd && IsWindow(m_hwnd)) {
                if (FAILED(DwmGetWindowAttribute(m_hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &capRc, sizeof(capRc)))) {
                    GetWindowRect(m_hwnd, &capRc);
                }
                effHmon = MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST);
            }
            int rw = capRc.right - capRc.left;
            int rh = capRc.bottom - capRc.top;
            if (rw > 0 && rh > 0) {
                ExtractedCursorSprite spr;
                if (BlackoutCursorManager::instance().resolve_cursor_sprite(ci.hCursor, effHmon, spr)) {
                    int cx = MulDiv(ci.ptScreenPos.x - capRc.left, static_cast<int>(outW), rw) - spr.hotX;
                    int cy = MulDiv(ci.ptScreenPos.y - capRc.top, static_cast<int>(outH), rh) - spr.hotY;
                    if (cx + spr.w > 0 && cy + spr.h > 0 &&
                        cx < static_cast<int>(outW) && cy < static_cast<int>(outH)) {
                        m_cursorComp.composite(
                            device, ctx, targetTex, outW, outH, cx, cy,
                            ci.hCursor, BlackoutCursorManager::instance().blank_epoch(), spr
                        );
                    }
                }
            }
        }
    }
    bool start_item(const D3DContext& d3d, const winrt::Windows::Graphics::Capture::GraphicsCaptureItem& item) {
        try {
            stop();
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_stopped = false;
                m_closed = false;
                m_seq = 0;
                m_width = 0;
                m_height = 0;
                m_dstW = 0;
                m_dstH = 0;
                m_latestTex = nullptr;
            }
            m_d3d = d3d;
            m_item = item;
            auto size = item.Size();
            if (size.Width <= 0 || size.Height <= 0) return false;
            m_poolW = static_cast<uint32_t>(size.Width);
            m_poolH = static_cast<uint32_t>(size.Height);

            m_item.Closed([this](auto&&, auto&&) {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_closed = true;
                m_cv.notify_all();
            });

            m_framePool = winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(
                m_d3d.winrtDevice,
                winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                2,
                size
            );
            m_token = m_framePool.FrameArrived({ this, &WgcCapture::on_frame_arrived });
            m_session = m_framePool.CreateCaptureSession(m_item);
            m_cursorCaptureEnabled = false;
            try { m_session.IsCursorCaptureEnabled(false); } catch (...) {}
            try { m_session.IsBorderRequired(false); } catch (...) {}
            if (!m_isMonitor) {
                try { m_session.IncludeSecondaryWindows(true); } catch (...) {}
            }
            // Windows 11 24H2+ defaults MinUpdateInterval to ~16.67ms (60Hz), which skips every
            // odd VSync on 72Hz virtual displays and halves capture to 36.0 fps. Request 1ms
            // (10,000 100ns ticks) when supported so WGC delivers every native VSync frame.
            try { m_session.MinUpdateInterval(winrt::Windows::Foundation::TimeSpan{ 10000 }); } catch (...) {}
            m_session.StartCapture();
            return true;
        } catch (...) {
            stop();
            return false;
        }
    }

    void on_frame_arrived(winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool const& sender,
                          winrt::Windows::Foundation::IInspectable const&) {
        try {
            auto frame = sender.TryGetNextFrame();
            if (!frame) return;

            auto contentSize = frame.ContentSize();
            if (contentSize.Width <= 0 || contentSize.Height <= 0) return;

            auto access = frame.Surface().as<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
            winrt::com_ptr<ID3D11Texture2D> frameTex;
            if (FAILED(access->GetInterface(IID_PPV_ARGS(frameTex.put())))) return;

            uint32_t cw = static_cast<uint32_t>(contentSize.Width);
            uint32_t ch = static_cast<uint32_t>(contentSize.Height);

            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stopped) return;

            if (!m_latestTex || m_width != cw || m_height != ch) {
                D3D11_TEXTURE2D_DESC desc{};
                frameTex->GetDesc(&desc);
                desc.Width = cw;
                desc.Height = ch;
                desc.MipLevels = 1;
                desc.ArraySize = 1;
                desc.SampleDesc.Count = 1;
                desc.SampleDesc.Quality = 0;
                desc.Usage = D3D11_USAGE_DEFAULT;
                desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
                desc.CPUAccessFlags = 0;
                desc.MiscFlags = 0;
                m_latestTex = nullptr;
                if (FAILED(m_d3d.device->CreateTexture2D(&desc, nullptr, m_latestTex.put()))) return;
                m_width = cw;
                m_height = ch;
            }

            D3D11_BOX box{ 0, 0, 0, cw, ch, 1 };
            m_d3d.context->CopySubresourceRegion(m_latestTex.get(), 0, 0, 0, 0, frameTex.get(), 0, &box);
            m_seq++;
            m_cv.notify_all();

            if (cw != m_poolW || ch != m_poolH) {
                m_poolW = cw;
                m_poolH = ch;
                try {
                    sender.Recreate(
                        m_d3d.winrtDevice,
                        winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                        2,
                        contentSize
                    );
                } catch (...) {}
            }
        } catch (...) {}
    }

    D3DContext m_d3d;
    bool m_isMonitor = false;
    HMONITOR m_hmon = nullptr;
    HWND m_hwnd = nullptr;
    GpuCursorCompositor m_cursorComp;
    winrt::Windows::Graphics::Capture::GraphicsCaptureItem m_item{ nullptr };
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool m_framePool{ nullptr };
    winrt::Windows::Graphics::Capture::GraphicsCaptureSession m_session{ nullptr };
    winrt::event_token m_token{};

    std::mutex m_mutex;
    std::condition_variable m_cv;
    winrt::com_ptr<ID3D11Texture2D> m_latestTex;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    uint32_t m_poolW = 0;
    uint32_t m_poolH = 0;
    uint32_t m_dstW = 0;
    uint32_t m_dstH = 0;
    uint64_t m_seq = 0;
    uint64_t m_wakeSeq = 0;
    bool m_cursorCaptureEnabled = false;
    bool m_stopped = false;
    bool m_closed = false;
};

inline bool overlay_monitor_popups_onto_window_texture(
    ID3D11DeviceContext* ctx,
    ID3D11Texture2D* dstWinTex,
    uint32_t winTexW,
    uint32_t winTexH,
    const RECT& winVisRc,
    ID3D11Texture2D* srcMonTex,
    uint32_t monTexW,
    uint32_t monTexH,
    const RECT& monRc,
    const std::vector<RECT>& bottomToTopClipRects
) {
    if (!ctx || !dstWinTex || !srcMonTex || winTexW == 0 || winTexH == 0 ||
        monTexW == 0 || monTexH == 0 || bottomToTopClipRects.empty()) {
        return false;
    }
    D3D11_TEXTURE2D_DESC dstDesc{}, srcDesc{};
    dstWinTex->GetDesc(&dstDesc);
    srcMonTex->GetDesc(&srcDesc);
    if (dstDesc.Format != srcDesc.Format) return false;

    bool anyBlitted = false;
    for (const RECT& rc : bottomToTopClipRects) {
        int srcX = static_cast<int>(rc.left - monRc.left);
        int srcY = static_cast<int>(rc.top - monRc.top);
        int dstX = static_cast<int>(rc.left - winVisRc.left);
        int dstY = static_cast<int>(rc.top - winVisRc.top);
        int bw = static_cast<int>(rc.right - rc.left);
        int bh = static_cast<int>(rc.bottom - rc.top);
        if (srcX < 0) { dstX -= srcX; bw += srcX; srcX = 0; }
        if (srcY < 0) { dstY -= srcY; bh += srcY; srcY = 0; }
        if (dstX < 0) { srcX -= dstX; bw += dstX; dstX = 0; }
        if (dstY < 0) { srcY -= dstY; bh += dstY; dstY = 0; }
        if (srcX + bw > static_cast<int>(monTexW)) bw = static_cast<int>(monTexW) - srcX;
        if (srcY + bh > static_cast<int>(monTexH)) bh = static_cast<int>(monTexH) - srcY;
        if (dstX + bw > static_cast<int>(winTexW)) bw = static_cast<int>(winTexW) - dstX;
        if (dstY + bh > static_cast<int>(winTexH)) bh = static_cast<int>(winTexH) - dstY;
        if (bw <= 0 || bh <= 0) continue;

        D3D11_BOX box{
            static_cast<UINT>(srcX),
            static_cast<UINT>(srcY),
            0u,
            static_cast<UINT>(srcX + bw),
            static_cast<UINT>(srcY + bh),
            1u
        };
        ctx->CopySubresourceRegion(
            dstWinTex, 0,
            static_cast<UINT>(dstX), static_cast<UINT>(dstY), 0u,
            srcMonTex, 0, &box
        );
        anyBlitted = true;
    }
    return anyBlitted;
}

} // namespace desk2xr
