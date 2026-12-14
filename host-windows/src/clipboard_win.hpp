#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000006
#endif

#include <winsock2.h>
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <bcrypt.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

inline constexpr size_t MAX_CLIPBOARD_SYNC_BYTES = 10u * 1024u * 1024u;
inline constexpr size_t MAX_CLIPBOARD_HTTP_BODY  = 12u * 1024u * 1024u;

inline std::string clipboard_sha256_hex16(const char* prefix2, const void* data, size_t len) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    std::string hex;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        return hex;
    }
    DWORD objLen = 0, cbData = 0;
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &cbData, 0) == 0 && objLen > 0) {
        std::vector<UCHAR> hashObj(objLen);
        if (BCryptCreateHash(hAlg, &hHash, hashObj.data(), objLen, nullptr, 0, 0) == 0) {
            bool ok = true;
            if (prefix2 && prefix2[0] != '\0') {
                size_t plen = std::strlen(prefix2);
                ok = (BCryptHashData(hHash, reinterpret_cast<PUCHAR>(const_cast<char*>(prefix2)),
                                     static_cast<ULONG>(plen), 0) == 0);
            }
            if (ok && data && len > 0) {
                ok = (BCryptHashData(hHash, static_cast<PUCHAR>(const_cast<void*>(data)),
                                     static_cast<ULONG>(len), 0) == 0);
            }
            UCHAR digest[32]{};
            if (ok && BCryptFinishHash(hHash, digest, sizeof(digest), 0) == 0) {
                char buf[17]{};
                for (int i = 0; i < 8; ++i) {
                    std::snprintf(buf + i * 2, 3, "%02x", static_cast<unsigned>(digest[i]));
                }
                hex.assign(buf, 16);
            }
            BCryptDestroyHash(hHash);
        }
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return hex;
}

inline bool find_png_encoder_clsid(CLSID& outClsid) {
    static std::mutex s_mtx;
    static bool s_cached = false;
    static CLSID s_clsid{};
    std::lock_guard<std::mutex> lk(s_mtx);
    if (s_cached) {
        outClsid = s_clsid;
        return true;
    }
    UINT num = 0, bytes = 0;
    if (Gdiplus::GetImageEncodersSize(&num, &bytes) != Gdiplus::Ok || num == 0 || bytes == 0) {
        return false;
    }
    std::vector<uint8_t> buf(bytes);
    auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    if (Gdiplus::GetImageEncoders(num, bytes, encoders) != Gdiplus::Ok) {
        return false;
    }
    for (UINT i = 0; i < num; ++i) {
        if (encoders[i].MimeType && std::wcscmp(encoders[i].MimeType, L"image/png") == 0) {
            s_clsid = encoders[i].Clsid;
            s_cached = true;
            outClsid = s_clsid;
            return true;
        }
    }
    return false;
}

inline bool is_png_signature(const uint8_t* bytes, size_t len) {
    static constexpr uint8_t kSig[8] = { 0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au };
    return bytes && len >= 8 && std::memcmp(bytes, kSig, 8) == 0;
}

inline size_t trim_png_exact_size(const uint8_t* bytes, size_t maxLen) {
    if (!is_png_signature(bytes, maxLen)) return 0;
    size_t pos = 8;
    while (pos + 12 <= maxLen) {
        uint32_t chunkLen = (static_cast<uint32_t>(bytes[pos]) << 24) |
                            (static_cast<uint32_t>(bytes[pos + 1]) << 16) |
                            (static_cast<uint32_t>(bytes[pos + 2]) << 8) |
                            static_cast<uint32_t>(bytes[pos + 3]);
        if (chunkLen > maxLen - (pos + 12)) {
            return maxLen;
        }
        bool isIend = (bytes[pos + 4] == 'I' && bytes[pos + 5] == 'E' &&
                       bytes[pos + 6] == 'N' && bytes[pos + 7] == 'D');
        pos += 12 + static_cast<size_t>(chunkLen);
        if (isIend) {
            return pos;
        }
    }
    return maxLen;
}

inline bool encode_bgra_to_png_bytes(
    int w,
    int h,
    const uint8_t* topDownBgra,
    bool hasAlpha,
    std::vector<uint8_t>& outPng
) {
    outPng.clear();
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384 || !topDownBgra) return false;
    CLSID pngClsid{};
    if (!find_png_encoder_clsid(pngClsid)) return false;

    Gdiplus::PixelFormat fmt = hasAlpha ? PixelFormat32bppARGB : PixelFormat32bppRGB;
    std::unique_ptr<Gdiplus::Bitmap> bmp(new Gdiplus::Bitmap(w, h, w * 4, fmt, const_cast<BYTE*>(topDownBgra)));
    if (!bmp || bmp->GetLastStatus() != Gdiplus::Ok) return false;

    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) || !stream) return false;

    bool ok = false;
    if (bmp->Save(stream, &pngClsid, nullptr) == Gdiplus::Ok) {
        LARGE_INTEGER zero{};
        ULARGE_INTEGER endPos{};
        if (SUCCEEDED(stream->Seek(zero, STREAM_SEEK_CUR, &endPos)) &&
            endPos.QuadPart >= 8ULL &&
            endPos.QuadPart <= static_cast<ULONGLONG>(MAX_CLIPBOARD_SYNC_BYTES)) {
            HGLOBAL hMem = nullptr;
            if (SUCCEEDED(GetHGlobalFromStream(stream, &hMem)) && hMem) {
                const void* p = GlobalLock(hMem);
                if (p) {
                    outPng.resize(static_cast<size_t>(endPos.QuadPart));
                    std::memcpy(outPng.data(), p, outPng.size());
                    GlobalUnlock(hMem);
                    ok = is_png_signature(outPng.data(), outPng.size());
                }
            }
        }
    }
    bmp.reset();
    stream->Release();
    if (!ok) outPng.clear();
    return ok;
}

inline bool decode_png_to_bottom_up_dib32(
    const void* pngData,
    size_t pngLen,
    std::vector<uint8_t>& outDib,
    int& outW,
    int& outH
) {
    outDib.clear();
    outW = 0;
    outH = 0;
    if (!pngData || pngLen < 8 || pngLen > MAX_CLIPBOARD_SYNC_BYTES) return false;
    if (!is_png_signature(static_cast<const uint8_t*>(pngData), pngLen)) return false;

    HGLOBAL hIn = GlobalAlloc(GMEM_MOVEABLE, pngLen);
    if (!hIn) return false;
    void* dstIn = GlobalLock(hIn);
    if (!dstIn) {
        GlobalFree(hIn);
        return false;
    }
    std::memcpy(dstIn, pngData, pngLen);
    GlobalUnlock(hIn);

    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(hIn, TRUE, &stream)) || !stream) {
        GlobalFree(hIn);
        return false;
    }

    bool ok = false;
    {
        std::unique_ptr<Gdiplus::Bitmap> bmp(Gdiplus::Bitmap::FromStream(stream));
        if (bmp && bmp->GetLastStatus() == Gdiplus::Ok) {
            UINT w = bmp->GetWidth();
            UINT h = bmp->GetHeight();
            if (w >= 1 && w <= 16384 && h >= 1 && h <= 16384 &&
                static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 4ULL <= 128ULL * 1024ULL * 1024ULL) {
                Gdiplus::Rect rc(0, 0, static_cast<INT>(w), static_cast<INT>(h));
                Gdiplus::BitmapData bd{};
                if (bmp->LockBits(&rc, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &bd) == Gdiplus::Ok) {
                    const size_t rowBytes = static_cast<size_t>(w) * 4u;
                    const size_t imgBytes = rowBytes * static_cast<size_t>(h);
                    outDib.resize(sizeof(BITMAPINFOHEADER) + imgBytes);
                    BITMAPINFOHEADER bih{};
                    bih.biSize = sizeof(BITMAPINFOHEADER);
                    bih.biWidth = static_cast<LONG>(w);
                    bih.biHeight = static_cast<LONG>(h); // positive = bottom-up DIB
                    bih.biPlanes = 1;
                    bih.biBitCount = 32;
                    bih.biCompression = BI_RGB;
                    bih.biSizeImage = static_cast<DWORD>(imgBytes);
                    std::memcpy(outDib.data(), &bih, sizeof(BITMAPINFOHEADER));

                    const auto* srcBase = static_cast<const uint8_t*>(bd.Scan0);
                    uint8_t* dstBase = outDib.data() + sizeof(BITMAPINFOHEADER);
                    for (UINT y = 0; y < h; ++y) {
                        const uint8_t* srcRow = srcBase + static_cast<ptrdiff_t>(h - 1 - y) * static_cast<ptrdiff_t>(bd.Stride);
                        std::memcpy(dstBase + static_cast<size_t>(y) * rowBytes, srcRow, rowBytes);
                    }
                    bmp->UnlockBits(&bd);
                    outW = static_cast<int>(w);
                    outH = static_cast<int>(h);
                    ok = true;
                }
            }
        }
    }
    stream->Release();
    if (!ok) {
        outDib.clear();
        outW = 0;
        outH = 0;
    }
    return ok;
}

inline bool test_clipboard_png_dib_roundtrip() {
    constexpr int W = 16;
    constexpr int H = 16;
    std::vector<uint8_t> bgra(static_cast<size_t>(W) * H * 4u, 0);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            size_t idx = (static_cast<size_t>(y) * W + static_cast<size_t>(x)) * 4u;
            bgra[idx + 0] = static_cast<uint8_t>(x * 16); // B
            bgra[idx + 1] = static_cast<uint8_t>(y * 16); // G
            bgra[idx + 2] = 0xE0u;                         // R
            bgra[idx + 3] = 0xFFu;                         // A
        }
    }
    std::vector<uint8_t> png;
    if (!encode_bgra_to_png_bytes(W, H, bgra.data(), true, png)) return false;
    if (!is_png_signature(png.data(), png.size())) return false;
    if (trim_png_exact_size(png.data(), png.size()) != png.size()) return false;

    std::string hex = clipboard_sha256_hex16("I:", png.data(), png.size());
    if (hex.size() != 16) return false;

    std::vector<uint8_t> dib;
    int decW = 0, decH = 0;
    if (!decode_png_to_bottom_up_dib32(png.data(), png.size(), dib, decW, decH)) return false;
    if (decW != W || decH != H) return false;
    if (dib.size() != sizeof(BITMAPINFOHEADER) + static_cast<size_t>(W) * H * 4u) return false;
    // Bottom-up row 0 corresponds to top-down y = H - 1 (x = 0 -> B=0, G=240, R=224)
    const uint8_t* p0 = dib.data() + sizeof(BITMAPINFOHEADER);
    return p0[0] <= 4 && p0[1] >= 236 && p0[2] >= 220 && p0[3] == 0xFFu;
}

inline bool open_clipboard_retry() {
    for (int i = 0; i < 6; ++i) {
        if (OpenClipboard(nullptr)) return true;
        Sleep(10);
    }
    return false;
}

inline bool get_clipboard_utf8(std::string& outText) {
    outText.clear();
    if (!open_clipboard_retry()) return false;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const wchar_t* ws = static_cast<const wchar_t*>(GlobalLock(hData));
        if (ws) {
            int wlen = static_cast<int>(std::wcslen(ws));
            if (wlen > 0) {
                int ulen = WideCharToMultiByte(CP_UTF8, 0, ws, wlen, nullptr, 0, nullptr, nullptr);
                if (ulen > 0) {
                    outText.resize(static_cast<size_t>(ulen));
                    WideCharToMultiByte(CP_UTF8, 0, ws, wlen, outText.data(), ulen, nullptr, nullptr);
                }
            }
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    return true;
}

inline std::string detect_primary_clipboard_kind_locked() {
    static const UINT fmtPng = RegisterClipboardFormatW(L"PNG");
    static const UINT fmtMimePng = RegisterClipboardFormatW(L"image/png");
    UINT fmt = 0;
    while ((fmt = EnumClipboardFormats(fmt)) != 0) {
        if (fmt == fmtPng || fmt == fmtMimePng || fmt == CF_DIB || fmt == CF_DIBV5 || fmt == CF_BITMAP) {
            return "image";
        }
        if (fmt == CF_UNICODETEXT || fmt == CF_TEXT || fmt == CF_OEMTEXT) {
            return "text";
        }
    }
    return "none";
}

inline bool get_clipboard_png(std::vector<uint8_t>& outPng) {
    outPng.clear();
    static const UINT fmtPng = RegisterClipboardFormatW(L"PNG");
    static const UINT fmtMimePng = RegisterClipboardFormatW(L"image/png");

    if (!open_clipboard_retry()) return false;

    for (UINT f : { fmtPng, fmtMimePng }) {
        if (f != 0 && IsClipboardFormatAvailable(f)) {
            HANDLE hData = GetClipboardData(f);
            if (hData) {
                SIZE_T rawSz = GlobalSize(hData);
                const uint8_t* ptr = static_cast<const uint8_t*>(GlobalLock(hData));
                if (ptr && rawSz >= 8) {
                    size_t trimmed = trim_png_exact_size(ptr, static_cast<size_t>(rawSz));
                    if (trimmed >= 8 && trimmed <= MAX_CLIPBOARD_SYNC_BYTES) {
                        outPng.assign(ptr, ptr + trimmed);
                    }
                    GlobalUnlock(hData);
                    if (!outPng.empty()) {
                        CloseClipboard();
                        return true;
                    }
                } else if (ptr) {
                    GlobalUnlock(hData);
                }
            }
        }
    }

    std::vector<uint8_t> topDownBgra;
    int width = 0;
    int height = 0;
    bool hasAlpha = false;

    if (IsClipboardFormatAvailable(CF_DIB)) {
        HANDLE hDib = GetClipboardData(CF_DIB);
        if (hDib) {
            SIZE_T dibSize = GlobalSize(hDib);
            const uint8_t* ptr = static_cast<const uint8_t*>(GlobalLock(hDib));
            if (ptr && dibSize >= sizeof(BITMAPINFOHEADER)) {
                BITMAPINFOHEADER bih{};
                std::memcpy(&bih, ptr, sizeof(BITMAPINFOHEADER));
                int w = static_cast<int>(bih.biWidth);
                int rawH = static_cast<int>(bih.biHeight);
                int h = (rawH < 0) ? -rawH : rawH;
                bool topDownSrc = (rawH < 0);
                if (bih.biSize >= sizeof(BITMAPINFOHEADER) && bih.biSize < dibSize &&
                    w >= 1 && w <= 16384 && h >= 1 && h <= 16384 &&
                    static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 4ULL <= 128ULL * 1024ULL * 1024ULL) {
                    size_t colorTableBytes = 0;
                    if (bih.biCompression == BI_BITFIELDS) {
                        colorTableBytes = (bih.biSize == sizeof(BITMAPINFOHEADER)) ? 12u : 0u;
                    } else if (bih.biBitCount <= 8) {
                        DWORD clr = (bih.biClrUsed != 0) ? bih.biClrUsed : (1u << bih.biBitCount);
                        colorTableBytes = static_cast<size_t>(clr) * sizeof(RGBQUAD);
                    }
                    if (bih.biSize + colorTableBytes < dibSize) {
                        const uint8_t* bits = ptr + bih.biSize + colorTableBytes;
                        const size_t rowBytes = static_cast<size_t>(w) * 4u;
                        const size_t totalBytes = rowBytes * static_cast<size_t>(h);
                        if (bih.biBitCount == 32 && bih.biCompression == BI_RGB &&
                            bih.biSize + colorTableBytes + totalBytes <= dibSize) {
                            topDownBgra.resize(totalBytes);
                            bool anyAlpha = false;
                            for (int y = 0; y < h; ++y) {
                                int sy = topDownSrc ? y : (h - 1 - y);
                                const uint8_t* sRow = bits + static_cast<size_t>(sy) * rowBytes;
                                uint8_t* dRow = topDownBgra.data() + static_cast<size_t>(y) * rowBytes;
                                std::memcpy(dRow, sRow, rowBytes);
                                if (!anyAlpha) {
                                    for (int x = 0; x < w; ++x) {
                                        if (dRow[x * 4 + 3] != 0) {
                                            anyAlpha = true;
                                            break;
                                        }
                                    }
                                }
                            }
                            if (!anyAlpha) {
                                for (size_t i = 3; i < totalBytes; i += 4) {
                                    topDownBgra[i] = 0xFFu;
                                }
                            }
                            hasAlpha = anyAlpha;
                            width = w;
                            height = h;
                        } else {
                            HDC hdcScreen = GetDC(nullptr);
                            HDC hdcMem = hdcScreen ? CreateCompatibleDC(hdcScreen) : nullptr;
                            if (hdcMem) {
                                BITMAPINFO outBmi{};
                                outBmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                                outBmi.bmiHeader.biWidth = w;
                                outBmi.bmiHeader.biHeight = -h; // top-down
                                outBmi.bmiHeader.biPlanes = 1;
                                outBmi.bmiHeader.biBitCount = 32;
                                outBmi.bmiHeader.biCompression = BI_RGB;
                                void* dibBits = nullptr;
                                HBITMAP hTmp = CreateDIBSection(hdcMem, &outBmi, DIB_RGB_COLORS, &dibBits, nullptr, 0);
                                if (hTmp && dibBits) {
                                    HGDIOBJ oldObj = SelectObject(hdcMem, hTmp);
                                    int drawn = StretchDIBits(
                                        hdcMem, 0, 0, w, h, 0, 0, w, h,
                                        bits, reinterpret_cast<const BITMAPINFO*>(ptr),
                                        DIB_RGB_COLORS, SRCCOPY
                                    );
                                    GdiFlush();
                                    if (drawn > 0) {
                                        topDownBgra.resize(totalBytes);
                                        std::memcpy(topDownBgra.data(), dibBits, totalBytes);
                                        for (size_t i = 3; i < totalBytes; i += 4) {
                                            topDownBgra[i] = 0xFFu;
                                        }
                                        hasAlpha = false;
                                        width = w;
                                        height = h;
                                    }
                                    SelectObject(hdcMem, oldObj);
                                    DeleteObject(hTmp);
                                }
                                DeleteDC(hdcMem);
                            }
                            if (hdcScreen) ReleaseDC(nullptr, hdcScreen);
                        }
                    }
                }
            }
            if (ptr) GlobalUnlock(hDib);
        }
    } else if (IsClipboardFormatAvailable(CF_BITMAP)) {
        HBITMAP hBmp = static_cast<HBITMAP>(GetClipboardData(CF_BITMAP));
        BITMAP bm{};
        if (hBmp && GetObjectW(hBmp, sizeof(bm), &bm) == sizeof(bm) &&
            bm.bmWidth >= 1 && bm.bmWidth <= 16384 && bm.bmHeight >= 1 && bm.bmHeight <= 16384 &&
            static_cast<uint64_t>(bm.bmWidth) * static_cast<uint64_t>(bm.bmHeight) * 4ULL <= 128ULL * 1024ULL * 1024ULL) {
            HDC hdcScreen = GetDC(nullptr);
            HDC hdcMem = hdcScreen ? CreateCompatibleDC(hdcScreen) : nullptr;
            if (hdcMem) {
                BITMAPINFO bmi{};
                bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bmi.bmiHeader.biWidth = bm.bmWidth;
                bmi.bmiHeader.biHeight = -bm.bmHeight;
                bmi.bmiHeader.biPlanes = 1;
                bmi.bmiHeader.biBitCount = 32;
                bmi.bmiHeader.biCompression = BI_RGB;
                const size_t totalBytes = static_cast<size_t>(bm.bmWidth) * static_cast<size_t>(bm.bmHeight) * 4u;
                topDownBgra.resize(totalBytes);
                if (GetDIBits(hdcMem, hBmp, 0, static_cast<UINT>(bm.bmHeight), topDownBgra.data(), &bmi, DIB_RGB_COLORS) > 0) {
                    for (size_t i = 3; i < totalBytes; i += 4) {
                        topDownBgra[i] = 0xFFu;
                    }
                    hasAlpha = false;
                    width = bm.bmWidth;
                    height = bm.bmHeight;
                } else {
                    topDownBgra.clear();
                }
                DeleteDC(hdcMem);
            }
            if (hdcScreen) ReleaseDC(nullptr, hdcScreen);
        }
    }

    CloseClipboard();
    if (width <= 0 || height <= 0 || topDownBgra.empty()) return false;
    return encode_bgra_to_png_bytes(width, height, topDownBgra.data(), hasAlpha, outPng);
}

struct ClipboardSnapshot {
    uint64_t seq = 0;
    std::string kind = "none";
    std::string hash;
};

class ClipboardWatcher {
public:
    static ClipboardWatcher& instance() {
        static ClipboardWatcher w;
        return w;
    }

    void start(std::function<void(const ClipboardSnapshot&)> onLocalChange) {
        std::lock_guard<std::mutex> lk(m_lifecycleMtx);
        if (m_running.load()) return;
        {
            std::lock_guard<std::mutex> dlk(m_dataMtx);
            m_onLocalChange = std::move(onLocalChange);
        }
        m_running.store(true);
        m_thread = std::thread(&ClipboardWatcher::thread_proc, this);
    }

    void stop() {
        std::lock_guard<std::mutex> lk(m_lifecycleMtx);
        if (!m_running.load()) return;
        m_running.store(false);
        HWND hw = nullptr;
        {
            std::lock_guard<std::mutex> dlk(m_dataMtx);
            hw = m_hwnd;
        }
        if (hw && IsWindow(hw)) {
            PostMessageW(hw, WM_CLOSE, 0, 0);
        }
        if (m_thread.joinable()) {
            m_thread.join();
        }
        std::lock_guard<std::mutex> dlk(m_dataMtx);
        m_hwnd = nullptr;
        m_onLocalChange = nullptr;
    }

    ClipboardSnapshot snapshot() const {
        std::lock_guard<std::mutex> lk(m_dataMtx);
        return m_snap;
    }

    void record_injected_pre(const std::string& kind, const std::string& hash) {
        std::lock_guard<std::mutex> lk(m_dataMtx);
        m_lastInjectedHash = hash;
        m_pendingInjectedUntilTick = GetTickCount64() + 1500ULL;
        if (!hash.empty() && kind != "none") {
            m_snap.kind = kind;
            m_snap.hash = hash;
        }
    }

    void record_injected_post(
        const std::string& kind,
        const std::string& hash,
        DWORD osSeq,
        std::string cachedMime,
        std::vector<uint8_t> cachedBytes
    ) {
        std::lock_guard<std::mutex> lk(m_dataMtx);
        m_lastInjectedOsSeq = osSeq;
        m_lastObservedOsSeq = osSeq;
        m_lastInjectedHash = hash;
        m_pendingInjectedUntilTick = GetTickCount64() + 500ULL;
        m_snap.kind = kind;
        m_snap.hash = hash;
        if (cachedBytes.size() <= MAX_CLIPBOARD_SYNC_BYTES) {
            m_cachedMime = std::move(cachedMime);
            m_cachedBytes = std::move(cachedBytes);
        } else {
            m_cachedMime.clear();
            m_cachedBytes.clear();
        }
    }

    bool fetch_current_payload(std::string& outMime, std::vector<uint8_t>& outBytes, std::string& outHash) {
        outMime.clear();
        outBytes.clear();
        outHash.clear();

        DWORD osSeq = GetClipboardSequenceNumber();
        {
            std::lock_guard<std::mutex> lk(m_dataMtx);
            if (osSeq == m_lastObservedOsSeq && !m_cachedMime.empty() && !m_cachedBytes.empty()) {
                outMime = m_cachedMime;
                outBytes = m_cachedBytes;
                outHash = m_snap.hash;
                return true;
            }
        }

        std::string kind = "none";
        if (open_clipboard_retry()) {
            kind = detect_primary_clipboard_kind_locked();
            CloseClipboard();
        }

        if (kind == "image") {
            std::vector<uint8_t> png;
            if (get_clipboard_png(png) && !png.empty() && png.size() <= MAX_CLIPBOARD_SYNC_BYTES) {
                std::string hash = clipboard_sha256_hex16("I:", png.data(), png.size());
                outMime = "image/png";
                outBytes = std::move(png);
                outHash = hash;
                std::lock_guard<std::mutex> lk(m_dataMtx);
                m_lastObservedOsSeq = GetClipboardSequenceNumber();
                m_snap.kind = "image";
                m_snap.hash = hash;
                m_cachedMime = outMime;
                m_cachedBytes = outBytes;
                return true;
            }
        }

        std::string txt;
        if (!get_clipboard_utf8(txt)) {
            return false;
        }
        if (txt.size() > MAX_CLIPBOARD_SYNC_BYTES) {
            txt.clear();
        }
        outMime = "text/plain; charset=utf-8";
        outBytes.assign(txt.begin(), txt.end());
        outHash = txt.empty() ? "" : clipboard_sha256_hex16("T:", outBytes.data(), outBytes.size());
        {
            std::lock_guard<std::mutex> lk(m_dataMtx);
            m_lastObservedOsSeq = GetClipboardSequenceNumber();
            m_snap.kind = txt.empty() ? "none" : "text";
            m_snap.hash = outHash;
            m_cachedMime = outMime;
            m_cachedBytes = outBytes;
        }
        return true;
    }

private:
    static constexpr UINT_PTR TIMER_DEBOUNCE = 1;

    static LRESULT CALLBACK WndProc(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hw, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return DefWindowProcW(hw, msg, wp, lp);
        }
        auto* self = reinterpret_cast<ClipboardWatcher*>(GetWindowLongPtrW(hw, GWLP_USERDATA));
        if (!self) return DefWindowProcW(hw, msg, wp, lp);

        switch (msg) {
            case WM_CREATE:
                AddClipboardFormatListener(hw);
                SetTimer(hw, TIMER_DEBOUNCE, 60, nullptr);
                return 0;
            case WM_CLIPBOARDUPDATE:
                SetTimer(hw, TIMER_DEBOUNCE, 40, nullptr);
                return 0;
            case WM_TIMER:
                if (wp == TIMER_DEBOUNCE) {
                    KillTimer(hw, TIMER_DEBOUNCE);
                    self->inspect_clipboard_change(false);
                }
                return 0;
            case WM_CLOSE:
                DestroyWindow(hw);
                return 0;
            case WM_DESTROY:
                KillTimer(hw, TIMER_DEBOUNCE);
                RemoveClipboardFormatListener(hw);
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(hw, msg, wp, lp);
    }

    void thread_proc() {
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        const wchar_t* clsName = L"Desk2XRClipboardWatcherWnd";
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = WndProc;
        wc.hInstance = hInst;
        wc.lpszClassName = clsName;
        RegisterClassExW(&wc);

        HWND hw = CreateWindowExW(
            0, clsName, L"Desk2XRClipWatcher", 0,
            0, 0, 0, 0, HWND_MESSAGE, nullptr, hInst, this
        );
        {
            std::lock_guard<std::mutex> lk(m_dataMtx);
            m_hwnd = hw;
        }
        if (!hw) return;

        MSG msg{};
        while (m_running.load() && GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        std::lock_guard<std::mutex> lk(m_dataMtx);
        m_hwnd = nullptr;
    }

    void inspect_clipboard_change(bool silentBaseline) {
        DWORD osSeq = GetClipboardSequenceNumber();
        {
            std::lock_guard<std::mutex> lk(m_dataMtx);
            if (osSeq != 0 && osSeq == m_lastInjectedOsSeq) {
                return;
            }
        }

        std::string kind = "none";
        if (open_clipboard_retry()) {
            kind = detect_primary_clipboard_kind_locked();
            CloseClipboard();
        } else {
            return;
        }

        std::string mime;
        std::vector<uint8_t> bytes;
        std::string hash;

        if (kind == "image") {
            if (!get_clipboard_png(bytes) || bytes.empty() || bytes.size() > MAX_CLIPBOARD_SYNC_BYTES) {
                kind = "none";
                bytes.clear();
            } else {
                mime = "image/png";
                hash = clipboard_sha256_hex16("I:", bytes.data(), bytes.size());
            }
        } else if (kind == "text") {
            std::string txt;
            if (get_clipboard_utf8(txt) && !txt.empty() && txt.size() <= MAX_CLIPBOARD_SYNC_BYTES) {
                mime = "text/plain; charset=utf-8";
                bytes.assign(txt.begin(), txt.end());
                hash = clipboard_sha256_hex16("T:", bytes.data(), bytes.size());
            } else {
                kind = "none";
            }
        }

        std::function<void(const ClipboardSnapshot&)> cbCopy;
        ClipboardSnapshot snapCopy;
        bool shouldNotify = false;
        {
            std::lock_guard<std::mutex> lk(m_dataMtx);
            m_lastObservedOsSeq = GetClipboardSequenceNumber();
            bool isInjectedEcho = !hash.empty() &&
                                  hash == m_lastInjectedHash &&
                                  GetTickCount64() <= m_pendingInjectedUntilTick + 10000ULL;
            if (!hash.empty() && !isInjectedEcho && hash != m_snap.hash) {
                m_snap.seq++;
                m_snap.kind = kind;
                m_snap.hash = hash;
                m_cachedMime = std::move(mime);
                m_cachedBytes = std::move(bytes);
                if (!silentBaseline && m_initializedBaseline) {
                    shouldNotify = true;
                    cbCopy = m_onLocalChange;
                    snapCopy = m_snap;
                }
            } else if (hash.empty()) {
                m_snap.kind = "none";
                m_snap.hash.clear();
                m_cachedMime.clear();
                m_cachedBytes.clear();
            }
            m_initializedBaseline = true;
        }
        if (shouldNotify && cbCopy) {
            cbCopy(snapCopy);
        }
    }

    std::mutex m_lifecycleMtx;
    mutable std::mutex m_dataMtx;
    std::atomic<bool> m_running{ false };
    std::thread m_thread;
    HWND m_hwnd = nullptr;
    ClipboardSnapshot m_snap{};
    std::string m_cachedMime;
    std::vector<uint8_t> m_cachedBytes;
    DWORD m_lastObservedOsSeq = 0;
    DWORD m_lastInjectedOsSeq = 0;
    std::string m_lastInjectedHash;
    uint64_t m_pendingInjectedUntilTick = 0;
    bool m_initializedBaseline = false;
    std::function<void(const ClipboardSnapshot&)> m_onLocalChange;
};

inline bool set_clipboard_png(const void* pngData, size_t pngLen, bool sendCtrlV) {
    if (!pngData || pngLen < 8 || pngLen > MAX_CLIPBOARD_SYNC_BYTES) return false;
    std::vector<uint8_t> dibBytes;
    int w = 0, h = 0;
    if (!decode_png_to_bottom_up_dib32(pngData, pngLen, dibBytes, w, h) || dibBytes.empty()) {
        return false;
    }

    HGLOBAL hDib = GlobalAlloc(GMEM_MOVEABLE, dibBytes.size());
    if (!hDib) return false;
    void* pDib = GlobalLock(hDib);
    if (!pDib) {
        GlobalFree(hDib);
        return false;
    }
    std::memcpy(pDib, dibBytes.data(), dibBytes.size());
    GlobalUnlock(hDib);

    HGLOBAL hPng = GlobalAlloc(GMEM_MOVEABLE, pngLen);
    if (!hPng) {
        GlobalFree(hDib);
        return false;
    }
    void* pPng = GlobalLock(hPng);
    if (!pPng) {
        GlobalFree(hPng);
        GlobalFree(hDib);
        return false;
    }
    std::memcpy(pPng, pngData, pngLen);
    GlobalUnlock(hPng);

    std::string hash = clipboard_sha256_hex16("I:", pngData, pngLen);
    ClipboardWatcher::instance().record_injected_pre("image", hash);

    if (!open_clipboard_retry()) {
        GlobalFree(hPng);
        GlobalFree(hDib);
        return false;
    }
    EmptyClipboard();

    static const UINT fmtPng = RegisterClipboardFormatW(L"PNG");
    bool anySet = false;
    if (fmtPng != 0 && SetClipboardData(fmtPng, hPng)) {
        anySet = true;
    } else {
        GlobalFree(hPng);
    }
    if (SetClipboardData(CF_DIB, hDib)) {
        anySet = true;
    } else {
        GlobalFree(hDib);
    }
    DWORD osSeq = GetClipboardSequenceNumber();
    CloseClipboard();

    if (!anySet) return false;

    const auto* bytePtr = static_cast<const uint8_t*>(pngData);
    ClipboardWatcher::instance().record_injected_post(
        "image", hash, osSeq, "image/png", std::vector<uint8_t>(bytePtr, bytePtr + pngLen)
    );

    if (sendCtrlV) {
        Sleep(15);
        INPUT inps[4]{};
        inps[0].type = INPUT_KEYBOARD;
        inps[0].ki.wVk = VK_LCONTROL;
        inps[0].ki.wScan = static_cast<WORD>(MapVirtualKeyW(VK_LCONTROL, MAPVK_VK_TO_VSC));
        inps[1].type = INPUT_KEYBOARD;
        inps[1].ki.wVk = 'V';
        inps[1].ki.wScan = static_cast<WORD>(MapVirtualKeyW('V', MAPVK_VK_TO_VSC));
        inps[2] = inps[1];
        inps[2].ki.dwFlags = KEYEVENTF_KEYUP;
        inps[3] = inps[0];
        inps[3].ki.dwFlags = KEYEVENTF_KEYUP;
        send_inputs_smart(inps, 4);
    }
    return true;
}

inline bool set_clipboard_utf8(const std::string& utf8Text, bool sendCtrlV, bool preservePrevious = false) {
    std::string prevKind = "none";
    std::string prevText;
    std::vector<uint8_t> prevPng;
    if (sendCtrlV && preservePrevious) {
        if (open_clipboard_retry()) {
            prevKind = detect_primary_clipboard_kind_locked();
            CloseClipboard();
        }
        if (prevKind == "image") {
            if (!get_clipboard_png(prevPng) || prevPng.empty()) {
                prevKind = "none";
            }
        } else if (prevKind == "text") {
            if (!get_clipboard_utf8(prevText) || prevText.empty()) {
                prevKind = "none";
            }
        }
    }

    int wlen = utf8Text.empty() ? 0 : MultiByteToWideChar(CP_UTF8, 0, utf8Text.data(), static_cast<int>(utf8Text.size()), nullptr, 0);
    if (!utf8Text.empty() && wlen <= 0) return false;

    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, static_cast<SIZE_T>(wlen + 1) * sizeof(wchar_t));
    if (!hMem) return false;
    wchar_t* dst = static_cast<wchar_t*>(GlobalLock(hMem));
    if (!dst) {
        GlobalFree(hMem);
        return false;
    }
    if (wlen > 0) {
        MultiByteToWideChar(CP_UTF8, 0, utf8Text.data(), static_cast<int>(utf8Text.size()), dst, wlen);
    }
    dst[wlen] = L'\0';
    GlobalUnlock(hMem);

    std::string hash = utf8Text.empty() ? "" : clipboard_sha256_hex16("T:", utf8Text.data(), utf8Text.size());
    ClipboardWatcher::instance().record_injected_pre(utf8Text.empty() ? "none" : "text", hash);

    if (!open_clipboard_retry()) {
        GlobalFree(hMem);
        return false;
    }
    EmptyClipboard();
    if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
        CloseClipboard();
        GlobalFree(hMem);
        return false;
    }
    DWORD osSeq = GetClipboardSequenceNumber();
    CloseClipboard();

    std::vector<uint8_t> cached(utf8Text.begin(), utf8Text.end());
    ClipboardWatcher::instance().record_injected_post(
        utf8Text.empty() ? "none" : "text", hash, osSeq, "text/plain; charset=utf-8", std::move(cached)
    );

    if (sendCtrlV) {
        Sleep(15);
        INPUT inps[4]{};
        inps[0].type = INPUT_KEYBOARD;
        inps[0].ki.wVk = VK_LCONTROL;
        inps[0].ki.wScan = static_cast<WORD>(MapVirtualKeyW(VK_LCONTROL, MAPVK_VK_TO_VSC));

        inps[1].type = INPUT_KEYBOARD;
        inps[1].ki.wVk = 'V';
        inps[1].ki.wScan = static_cast<WORD>(MapVirtualKeyW('V', MAPVK_VK_TO_VSC));

        inps[2] = inps[1];
        inps[2].ki.dwFlags = KEYEVENTF_KEYUP;

        inps[3] = inps[0];
        inps[3].ki.dwFlags = KEYEVENTF_KEYUP;
        send_inputs_smart(inps, 4);

        if (preservePrevious && prevKind == "image" && !prevPng.empty()) {
            std::thread([png = std::move(prevPng)]() {
                Sleep(65);
                set_clipboard_png(png.data(), png.size(), false);
            }).detach();
        } else if (preservePrevious && prevKind == "text" && !prevText.empty()) {
            std::thread([prev = std::move(prevText)]() {
                Sleep(65);
                set_clipboard_utf8(prev, false, false);
            }).detach();
        }
    }
    return true;
}

} // namespace desk2xr
