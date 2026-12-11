#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include "sources.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace kokage {

inline bool find_jpeg_clsid(CLSID& outClsid) {
    UINT num = 0, size = 0;
    if (Gdiplus::GetImageEncodersSize(&num, &size) != Gdiplus::Ok || size == 0) {
        return false;
    }
    std::vector<uint8_t> buf(size);
    auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    if (Gdiplus::GetImageEncoders(num, size, encoders) != Gdiplus::Ok) {
        return false;
    }
    for (UINT i = 0; i < num; ++i) {
        if (encoders[i].MimeType && std::wcscmp(encoders[i].MimeType, L"image/jpeg") == 0) {
            outClsid = encoders[i].Clsid;
            return true;
        }
    }
    return false;
}

inline bool capture_monitor_jpeg(const MonitorSource& mon, int maxWidth, ULONG quality, std::vector<uint8_t>& outJpeg) {
    outJpeg.clear();
    if (mon.width <= 0 || mon.height <= 0) return false;

    int thumbW = std::max(160, std::min(640, maxWidth));
    int thumbH = std::max(90, (mon.height * thumbW) / std::max(1, mon.width));

    HDC hScreen = GetDC(nullptr);
    if (!hScreen) return false;
    HDC hMem = CreateCompatibleDC(hScreen);
    if (!hMem) {
        ReleaseDC(nullptr, hScreen);
        return false;
    }
    HBITMAP hBmp = CreateCompatibleBitmap(hScreen, thumbW, thumbH);
    if (!hBmp) {
        DeleteDC(hMem);
        ReleaseDC(nullptr, hScreen);
        return false;
    }

    HGDIOBJ oldObj = SelectObject(hMem, hBmp);
    SetStretchBltMode(hMem, HALFTONE);
    SetBrushOrgEx(hMem, 0, 0, nullptr);
    BOOL bltOk = StretchBlt(
        hMem, 0, 0, thumbW, thumbH,
        hScreen, mon.rect.left, mon.rect.top, mon.width, mon.height,
        SRCCOPY
    );
    SelectObject(hMem, oldObj);
    DeleteDC(hMem);
    ReleaseDC(nullptr, hScreen);

    if (!bltOk) {
        DeleteObject(hBmp);
        return false;
    }

    CLSID jpegClsid{};
    if (!find_jpeg_clsid(jpegClsid)) {
        DeleteObject(hBmp);
        return false;
    }

    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) || !stream) {
        DeleteObject(hBmp);
        return false;
    }

    bool ok = false;
    {
        Gdiplus::Bitmap bmp(hBmp, nullptr);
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
    DeleteObject(hBmp);
    return ok && !outJpeg.empty();
}

} // namespace kokage
