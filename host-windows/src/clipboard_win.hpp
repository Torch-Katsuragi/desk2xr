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
#include <shellapi.h>
#include <shlobj.h>
#include <objidl.h>
#include <gdiplus.h>
#include <bcrypt.h>

#include "sources.hpp"
#include "logger_win.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

inline constexpr size_t MAX_CLIPBOARD_SYNC_BYTES      = 10u * 1024u * 1024u;
inline constexpr size_t MAX_CLIPBOARD_HTTP_BODY       = 12u * 1024u * 1024u;
inline constexpr size_t MAX_FILE_CLIPBOARD_SYNC_BYTES = 64u * 1024u * 1024u;
inline constexpr size_t MAX_FILE_CLIPBOARD_ENTRIES    = 256u;
inline constexpr int    MAX_FILE_CLIPBOARD_DEPTH      = 16;
inline constexpr uint32_t D2XF_MAGIC                  = 0x46583244u; // "D2XF"
inline constexpr uint32_t D2XF_END_MAGIC              = 0x46444E45u; // "ENDF"
inline constexpr DWORD kFileAttrRecallOnOpen          = 0x00040000u;
inline constexpr DWORD kFileAttrRecallOnDataAccess    = 0x00400000u;

inline UINT cf_desk2xr_clip_origin() {
    static UINT fmt = RegisterClipboardFormatW(L"Desk2XR.ClipOrigin");
    return fmt;
}

inline std::wstring utf8_to_wide_clip(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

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
    bool hasImage = false;
    bool hasText = false;
    while ((fmt = EnumClipboardFormats(fmt)) != 0) {
        if (fmt == CF_HDROP) {
            return "files";
        }
        if (fmt == fmtPng || fmt == fmtMimePng || fmt == CF_DIB || fmt == CF_DIBV5 || fmt == CF_BITMAP) {
            hasImage = true;
        } else if (fmt == CF_UNICODETEXT || fmt == CF_TEXT || fmt == CF_OEMTEXT) {
            hasText = true;
        }
    }
    if (hasImage) return "image";
    if (hasText) return "text";
    return "none";
}

#pragma pack(push, 1)
struct D2xfWireHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t entry_count;
    uint32_t reserved;
};
struct D2xfEntryHeader {
    uint8_t  type;        // 0 = file, 1 = dir
    uint8_t  flags;       // bit0 = Zone.Identifier MOTW
    uint16_t path_len;    // UTF-8 byte length (1..240)
    uint64_t mtime_ticks; // FILETIME ticks
    uint64_t data_len;    // payload bytes (0 for dir)
};
#pragma pack(pop)
static_assert(sizeof(D2xfWireHeader) == 16, "D2xfWireHeader must be 16 bytes");
static_assert(sizeof(D2xfEntryHeader) == 20, "D2xfEntryHeader must be 20 bytes");

inline bool is_windows_reserved_stem(const std::string& seg) {
    size_t dot = seg.find('.');
    std::string stem = (dot == std::string::npos) ? seg : seg.substr(0, dot);
    std::string up;
    up.reserve(stem.size());
    for (unsigned char c : stem) {
        up.push_back(static_cast<char>(std::toupper(c)));
    }
    if (up == "CON" || up == "PRN" || up == "AUX" || up == "NUL") return true;
    if (up.size() == 4 && (up.rfind("COM", 0) == 0 || up.rfind("LPT", 0) == 0) &&
        up[3] >= '1' && up[3] <= '9') {
        return true;
    }
    return false;
}

inline bool is_safe_d2xf_rel_path(const std::string& rel) {
    if (rel.empty() || rel.size() > 240u) return false;
    if (rel.front() == '/' || rel.back() == '/') return false;
    for (unsigned char c : rel) {
        if (c < 0x20u || c == '\\' || c == ':' || c == '<' || c == '>' ||
            c == '"' || c == '|' || c == '?' || c == '*') {
            return false;
        }
    }
    if (utf8_to_wide_clip(rel).empty()) return false;
    size_t pos = 0;
    while (pos < rel.size()) {
        size_t sl = rel.find('/', pos);
        if (sl == std::string::npos) sl = rel.size();
        std::string seg = rel.substr(pos, sl - pos);
        if (seg.empty() || seg == "." || seg == "..") return false;
        if (seg.back() == '.' || seg.back() == ' ') return false;
        if (is_windows_reserved_stem(seg)) return false;
        pos = sl + 1;
    }
    return true;
}

inline bool has_blocked_file_attributes(DWORD attrs) {
    if (attrs == INVALID_FILE_ATTRIBUTES) return true;
    if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) return true;
    if ((attrs & FILE_ATTRIBUTE_OFFLINE) != 0) return true;
    if ((attrs & (kFileAttrRecallOnOpen | kFileAttrRecallOnDataAccess)) != 0) return true;
    return false;
}

inline std::wstring to_long_win_path(const std::wstring& absPath) {
    if (absPath.rfind(L"\\\\?\\", 0) == 0) return absPath;
    if (absPath.rfind(L"\\\\", 0) == 0) {
        return L"\\\\?\\UNC\\" + absPath.substr(2);
    }
    return L"\\\\?\\" + absPath;
}

struct D2xfManifestEntry {
    bool is_dir = false;
    bool has_motw = false;
    std::string rel_path;
    std::wstring full_path;
    uint64_t size = 0;
    uint64_t mtime_ticks = 0;
};

struct D2xfManifest {
    std::vector<D2xfManifestEntry> entries;
    uint64_t total_bytes = 0;
    std::string hash;
};

inline bool collect_hdrop_manifest(const std::vector<std::wstring>& roots, D2xfManifest& out) {
    out = D2xfManifest{};
    if (roots.empty() || roots.size() > MAX_FILE_CLIPBOARD_ENTRIES) return false;

    std::function<bool(const std::wstring&, const std::string&, int)> walk =
        [&](const std::wstring& fullW, const std::string& rel, int depth) -> bool {
        if (depth > MAX_FILE_CLIPBOARD_DEPTH) return false;
        if (!is_safe_d2xf_rel_path(rel)) return false;
        if (out.entries.size() >= MAX_FILE_CLIPBOARD_ENTRIES) return false;

        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (!GetFileAttributesExW(to_long_win_path(fullW).c_str(), GetFileExInfoStandard, &fad)) {
            return true; // skip unreadable item cleanly
        }
        if (has_blocked_file_attributes(fad.dwFileAttributes)) {
            return true; // skip reparse/offline/cloud placeholder
        }

        uint64_t mt = (static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32) |
                      static_cast<uint64_t>(fad.ftLastWriteTime.dwLowDateTime);
        if ((fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            out.entries.push_back({ true, false, rel, fullW, 0ULL, mt });
            std::wstring pattern = to_long_win_path(fullW + L"\\*");
            WIN32_FIND_DATAW wfd{};
            HANDLE hFind = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &wfd,
                                            FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
            if (hFind == INVALID_HANDLE_VALUE) return true;
            bool ok = true;
            do {
                if (std::wcscmp(wfd.cFileName, L".") == 0 || std::wcscmp(wfd.cFileName, L"..") == 0) {
                    continue;
                }
                std::string childUtf8 = wide_to_utf8(wfd.cFileName);
                if (childUtf8.empty()) continue;
                if (!walk(fullW + L"\\" + wfd.cFileName, rel + "/" + childUtf8, depth + 1)) {
                    ok = false;
                    break;
                }
            } while (FindNextFileW(hFind, &wfd));
            FindClose(hFind);
            return ok;
        } else {
            uint64_t sz = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) |
                          static_cast<uint64_t>(fad.nFileSizeLow);
            if (sz > MAX_FILE_CLIPBOARD_SYNC_BYTES ||
                out.total_bytes + sz > MAX_FILE_CLIPBOARD_SYNC_BYTES) {
                return false;
            }
            DWORD motwAttr = GetFileAttributesW(to_long_win_path(fullW + L":Zone.Identifier").c_str());
            bool hasMotw = (motwAttr != INVALID_FILE_ATTRIBUTES);
            out.total_bytes += sz;
            out.entries.push_back({ false, hasMotw, rel, fullW, sz, mt });
            return true;
        }
    };

    for (const auto& root : roots) {
        if (root.empty()) continue;
        size_t pos = root.find_last_of(L"\\/");
        std::wstring baseW = (pos == std::wstring::npos) ? root : root.substr(pos + 1);
        std::string baseUtf8 = wide_to_utf8(baseW);
        if (baseUtf8.empty()) continue;
        if (!walk(root, baseUtf8, 0)) {
            out = D2xfManifest{};
            return false;
        }
    }

    if (out.entries.empty()) return false;
    std::sort(out.entries.begin(), out.entries.end(), [](const D2xfManifestEntry& a, const D2xfManifestEntry& b) {
        return a.rel_path < b.rel_path;
    });

    std::string digestInput;
    digestInput.reserve(out.entries.size() * 48u);
    for (const auto& e : out.entries) {
        digestInput.push_back(e.is_dir ? 'D' : 'F');
        digestInput.append(e.rel_path);
        digestInput.push_back('\0');
        digestInput.append(reinterpret_cast<const char*>(&e.size), sizeof(e.size));
    }
    out.hash = clipboard_sha256_hex16("F:", digestInput.data(), digestInput.size());
    return !out.hash.empty();
}

inline std::vector<std::wstring> read_hdrop_paths_locked() {
    std::vector<std::wstring> paths;
    HDROP hDrop = static_cast<HDROP>(GetClipboardData(CF_HDROP));
    if (!hDrop) return paths;
    UINT count = DragQueryFileW(hDrop, 0xFFFFFFFFu, nullptr, 0);
    if (count == 0 || count > MAX_FILE_CLIPBOARD_ENTRIES) return paths;
    paths.reserve(count);
    for (UINT i = 0; i < count; ++i) {
        UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
        if (len == 0 || len > 32767u) continue;
        std::wstring p(len + 1, L'\0');
        UINT copied = DragQueryFileW(hDrop, i, p.data(), len + 1);
        if (copied > 0) {
            p.resize(copied);
            paths.push_back(std::move(p));
        }
    }
    return paths;
}

inline std::string read_clip_origin_locked() {
    UINT fmt = cf_desk2xr_clip_origin();
    if (!fmt || !IsClipboardFormatAvailable(fmt)) return {};
    HANDLE hData = GetClipboardData(fmt);
    if (!hData) return {};
    SIZE_T sz = GlobalSize(hData);
    const char* ptr = static_cast<const char*>(GlobalLock(hData));
    std::string out;
    if (ptr && sz > 0) {
        size_t len = strnlen(ptr, std::min<size_t>(sz, 128u));
        out.assign(ptr, len);
        GlobalUnlock(hData);
    }
    return out;
}

inline HGLOBAL build_cf_hdrop_hglobal(const std::vector<std::wstring>& paths) {
    if (paths.empty()) return nullptr;
    size_t chars = 1; // trailing double-NUL
    for (const auto& p : paths) {
        chars += p.size() + 1u;
    }
    SIZE_T totalBytes = sizeof(DROPFILES) + chars * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, totalBytes);
    if (!hMem) return nullptr;
    uint8_t* base = static_cast<uint8_t*>(GlobalLock(hMem));
    if (!base) {
        GlobalFree(hMem);
        return nullptr;
    }
    auto* df = reinterpret_cast<DROPFILES*>(base);
    df->pFiles = sizeof(DROPFILES);
    df->fWide = TRUE;
    wchar_t* dst = reinterpret_cast<wchar_t*>(base + sizeof(DROPFILES));
    size_t off = 0;
    for (const auto& p : paths) {
        std::memcpy(dst + off, p.data(), p.size() * sizeof(wchar_t));
        off += p.size();
        dst[off++] = L'\0';
    }
    dst[off] = L'\0';
    GlobalUnlock(hMem);
    return hMem;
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
    uint64_t files_total_bytes = 0;
    uint32_t files_count = 0;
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
        std::vector<uint8_t> cachedBytes,
        uint64_t filesBytes = 0,
        uint32_t filesCount = 0
    ) {
        std::lock_guard<std::mutex> lk(m_dataMtx);
        m_lastInjectedOsSeq = osSeq;
        m_lastObservedOsSeq = osSeq;
        m_lastInjectedHash = hash;
        m_pendingInjectedUntilTick = GetTickCount64() + 500ULL;
        m_snap.kind = kind;
        m_snap.hash = hash;
        m_snap.files_total_bytes = filesBytes;
        m_snap.files_count = filesCount;
        if (cachedBytes.size() <= MAX_CLIPBOARD_SYNC_BYTES) {
            m_cachedMime = std::move(cachedMime);
            m_cachedBytes = std::move(cachedBytes);
        } else {
            m_cachedMime.clear();
            m_cachedBytes.clear();
        }
    }

    bool fetch_current_payload(
        std::string& outMime,
        std::vector<uint8_t>& outBytes,
        std::string& outHash,
        bool* outIsFiles = nullptr
    ) {
        outMime.clear();
        outBytes.clear();
        outHash.clear();
        if (outIsFiles) *outIsFiles = false;

        std::string kind = "none";
        if (open_clipboard_retry()) {
            kind = detect_primary_clipboard_kind_locked();
            CloseClipboard();
        }
        if (kind == "files") {
            if (outIsFiles) *outIsFiles = true;
            return false;
        }

        DWORD osSeq = GetClipboardSequenceNumber();
        {
            std::lock_guard<std::mutex> lk(m_dataMtx);
            if (osSeq == m_lastObservedOsSeq && m_snap.kind != "files" &&
                !m_cachedMime.empty() && !m_cachedBytes.empty()) {
                outMime = m_cachedMime;
                outBytes = m_cachedBytes;
                outHash = m_snap.hash;
                return true;
            }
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
                m_snap.files_total_bytes = 0;
                m_snap.files_count = 0;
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
            m_snap.files_total_bytes = 0;
            m_snap.files_count = 0;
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
        std::vector<std::wstring> hdropRoots;
        std::string clipOrigin;
        if (open_clipboard_retry()) {
            kind = detect_primary_clipboard_kind_locked();
            if (kind == "files") {
                clipOrigin = read_clip_origin_locked();
                if (clipOrigin.empty()) {
                    hdropRoots = read_hdrop_paths_locked();
                }
            }
            CloseClipboard();
        } else {
            return;
        }

        std::string mime;
        std::vector<uint8_t> bytes;
        std::string hash;
        uint64_t filesBytes = 0;
        uint32_t filesCount = 0;
        bool hasOriginEcho = false;

        if (kind == "files") {
            if (clipOrigin.rfind("F:", 0) == 0 && clipOrigin.size() == 18u) {
                hash = clipOrigin;
                hasOriginEcho = true;
            } else {
                D2xfManifest manifest;
                if (collect_hdrop_manifest(hdropRoots, manifest)) {
                    hash = std::move(manifest.hash);
                    filesBytes = manifest.total_bytes;
                    filesCount = static_cast<uint32_t>(manifest.entries.size());
                } else {
                    kind = "none";
                }
            }
        } else if (kind == "image") {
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
            bool isInjectedEcho = hasOriginEcho ||
                                  (!hash.empty() &&
                                   hash == m_lastInjectedHash &&
                                   GetTickCount64() <= m_pendingInjectedUntilTick + 10000ULL);
            if (!hash.empty() && !isInjectedEcho && hash != m_snap.hash) {
                m_snap.seq++;
                m_snap.kind = kind;
                m_snap.hash = hash;
                m_snap.files_total_bytes = filesBytes;
                m_snap.files_count = filesCount;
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
                m_snap.files_total_bytes = 0;
                m_snap.files_count = 0;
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

inline std::wstring get_clip_files_staging_root_w() {
    std::wstring base;
    wchar_t* p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p) {
        base.assign(p);
        CoTaskMemFree(p);
        base += L"\\Desk2XRHost";
        CreateDirectoryW(base.c_str(), nullptr);
        base += L"\\ClipFiles";
        CreateDirectoryW(base.c_str(), nullptr);
    }
    if (base.empty()) {
        wchar_t tmp[MAX_PATH]{};
        DWORD n = GetTempPathW(MAX_PATH, tmp);
        if (n > 0) {
            base.assign(tmp, n);
            if (base.back() == L'\\') base.pop_back();
            base += L"\\Desk2XRClipFiles";
            CreateDirectoryW(base.c_str(), nullptr);
        }
    }
    if (!base.empty()) {
        DWORD attrs = GetFileAttributesW(base.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES ||
            (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
            (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            return {};
        }
    }
    return base;
}

inline void remove_directory_recursive_safe_w(const std::wstring& dir) {
    if (dir.empty()) return;
    DWORD attrs = GetFileAttributesW(to_long_win_path(dir).c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return;
    if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        RemoveDirectoryW(to_long_win_path(dir).c_str());
        return;
    }
    WIN32_FIND_DATAW wfd{};
    HANDLE hFind = FindFirstFileW(to_long_win_path(dir + L"\\*").c_str(), &wfd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (std::wcscmp(wfd.cFileName, L".") == 0 || std::wcscmp(wfd.cFileName, L"..") == 0) continue;
            std::wstring child = dir + L"\\" + wfd.cFileName;
            if ((wfd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
                if ((wfd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                    RemoveDirectoryW(to_long_win_path(child).c_str());
                } else {
                    DeleteFileW(to_long_win_path(child).c_str());
                }
            } else if ((wfd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                remove_directory_recursive_safe_w(child);
            } else {
                SetFileAttributesW(to_long_win_path(child).c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(to_long_win_path(child).c_str());
            }
        } while (FindNextFileW(hFind, &wfd));
        FindClose(hFind);
    }
    SetFileAttributesW(to_long_win_path(dir).c_str(), FILE_ATTRIBUTE_NORMAL);
    RemoveDirectoryW(to_long_win_path(dir).c_str());
}

inline void prune_old_clip_staging_dirs(const std::wstring& stagingRoot) {
    if (stagingRoot.empty()) return;
    struct DirAge {
        std::wstring path;
        uint64_t mtime;
    };
    std::vector<DirAge> dirs;
    WIN32_FIND_DATAW wfd{};
    HANDLE hFind = FindFirstFileW(to_long_win_path(stagingRoot + L"\\set_*").c_str(), &wfd);
    if (hFind == INVALID_HANDLE_VALUE) return;
    do {
        if ((wfd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            uint64_t mt = (static_cast<uint64_t>(wfd.ftLastWriteTime.dwHighDateTime) << 32) |
                          static_cast<uint64_t>(wfd.ftLastWriteTime.dwLowDateTime);
            dirs.push_back({ stagingRoot + L"\\" + wfd.cFileName, mt });
        }
    } while (FindNextFileW(hFind, &wfd));
    FindClose(hFind);

    if (dirs.size() <= 5u) return;
    FILETIME ftNow{};
    GetSystemTimeAsFileTime(&ftNow);
    uint64_t nowTicks = (static_cast<uint64_t>(ftNow.dwHighDateTime) << 32) |
                        static_cast<uint64_t>(ftNow.dwLowDateTime);
    constexpr uint64_t k12HoursTicks = 12ULL * 3600ULL * 10000000ULL;

    std::sort(dirs.begin(), dirs.end(), [](const DirAge& a, const DirAge& b) {
        return a.mtime > b.mtime; // newest first
    });
    for (size_t i = 5; i < dirs.size(); ++i) {
        if (nowTicks > dirs[i].mtime && (nowTicks - dirs[i].mtime) > k12HoursTicks) {
            remove_directory_recursive_safe_w(dirs[i].path);
        }
    }
}

inline bool sock_send_all_clip(SOCKET s, const void* data, size_t len) {
    const char* p = static_cast<const char*>(data);
    size_t sent = 0;
    while (sent < len) {
        int n = send(s, p + sent, static_cast<int>(std::min<size_t>(len - sent, 65536u)), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

inline bool stream_clipboard_files_d2xf(SOCKET s, bool& outNoFiles) {
    outNoFiles = false;
    std::vector<std::wstring> roots;
    if (!open_clipboard_retry()) return false;
    bool hasHdrop = (IsClipboardFormatAvailable(CF_HDROP) != FALSE);
    if (hasHdrop) {
        roots = read_hdrop_paths_locked();
    }
    CloseClipboard();

    if (!hasHdrop || roots.empty()) {
        outNoFiles = true;
        return false;
    }

    D2xfManifest manifest;
    if (!collect_hdrop_manifest(roots, manifest) || manifest.entries.empty()) {
        outNoFiles = true;
        return false;
    }

    struct LockedEntry {
        D2xfManifestEntry meta;
        HANDLE hFile = INVALID_HANDLE_VALUE;
        uint64_t lockedSize = 0;
        ~LockedEntry() {
            if (hFile != INVALID_HANDLE_VALUE) {
                CloseHandle(hFile);
                hFile = INVALID_HANDLE_VALUE;
            }
        }
        LockedEntry() = default;
        LockedEntry(const LockedEntry&) = delete;
        LockedEntry& operator=(const LockedEntry&) = delete;
        LockedEntry(LockedEntry&& o) noexcept
            : meta(std::move(o.meta)), hFile(o.hFile), lockedSize(o.lockedSize) {
            o.hFile = INVALID_HANDLE_VALUE;
        }
        LockedEntry& operator=(LockedEntry&& o) noexcept {
            if (this != &o) {
                if (hFile != INVALID_HANDLE_VALUE) CloseHandle(hFile);
                meta = std::move(o.meta);
                hFile = o.hFile;
                lockedSize = o.lockedSize;
                o.hFile = INVALID_HANDLE_VALUE;
            }
            return *this;
        }
    };

    std::vector<LockedEntry> locked;
    locked.reserve(manifest.entries.size());
    uint64_t totalDataBytes = 0;
    uint64_t totalWireLen = sizeof(D2xfWireHeader);

    for (const auto& e : manifest.entries) {
        if (e.is_dir) {
            LockedEntry le;
            le.meta = e;
            le.lockedSize = 0;
            totalWireLen += sizeof(D2xfEntryHeader) + e.rel_path.size() + sizeof(uint32_t);
            locked.push_back(std::move(le));
            continue;
        }
        HANDLE h = CreateFileW(
            to_long_win_path(e.full_path).c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN,
            nullptr
        );
        if (h == INVALID_HANDLE_VALUE) continue;
        BY_HANDLE_FILE_INFORMATION bhfi{};
        if (!GetFileInformationByHandle(h, &bhfi) ||
            has_blocked_file_attributes(bhfi.dwFileAttributes) ||
            (bhfi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            CloseHandle(h);
            continue;
        }
        uint64_t sz = (static_cast<uint64_t>(bhfi.nFileSizeHigh) << 32) |
                      static_cast<uint64_t>(bhfi.nFileSizeLow);
        if (sz > MAX_FILE_CLIPBOARD_SYNC_BYTES || totalDataBytes + sz > MAX_FILE_CLIPBOARD_SYNC_BYTES) {
            CloseHandle(h);
            continue;
        }
        totalDataBytes += sz;
        LockedEntry le;
        le.meta = e;
        le.meta.mtime_ticks = (static_cast<uint64_t>(bhfi.ftLastWriteTime.dwHighDateTime) << 32) |
                              static_cast<uint64_t>(bhfi.ftLastWriteTime.dwLowDateTime);
        le.hFile = h;
        le.lockedSize = sz;
        totalWireLen += sizeof(D2xfEntryHeader) + e.rel_path.size() + sz + sizeof(uint32_t);
        locked.push_back(std::move(le));
    }

    if (locked.empty()) {
        outNoFiles = true;
        return false;
    }

    // Recompute canonical hash over actual locked entries
    std::string digestInput;
    for (const auto& le : locked) {
        digestInput.push_back(le.meta.is_dir ? 'D' : 'F');
        digestInput.append(le.meta.rel_path);
        digestInput.push_back('\0');
        digestInput.append(reinterpret_cast<const char*>(&le.lockedSize), sizeof(le.lockedSize));
    }
    std::string finalHash = clipboard_sha256_hex16("F:", digestInput.data(), digestInput.size());

    std::string hdr =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/x-desk2xr-files\r\n"
        "Content-Length: " + std::to_string(totalWireLen) + "\r\n"
        "Cache-Control: no-cache\r\n"
        "X-Desk2XR-Clip-Hash: " + finalHash + "\r\n"
        "Connection: close\r\n\r\n";
    if (!sock_send_all_clip(s, hdr.data(), hdr.size())) return false;

    D2xfWireHeader wh{};
    wh.magic = D2XF_MAGIC;
    wh.version = 1u;
    wh.entry_count = static_cast<uint32_t>(locked.size());
    wh.reserved = 0u;
    if (!sock_send_all_clip(s, &wh, sizeof(wh))) return false;

    std::vector<uint8_t> ioBuf(65536u);
    const uint32_t endMagic = D2XF_END_MAGIC;
    for (auto& le : locked) {
        D2xfEntryHeader eh{};
        eh.type = le.meta.is_dir ? 1u : 0u;
        eh.flags = le.meta.has_motw ? 1u : 0u;
        eh.path_len = static_cast<uint16_t>(le.meta.rel_path.size());
        eh.mtime_ticks = le.meta.mtime_ticks;
        eh.data_len = le.lockedSize;
        if (!sock_send_all_clip(s, &eh, sizeof(eh))) return false;
        if (!sock_send_all_clip(s, le.meta.rel_path.data(), le.meta.rel_path.size())) return false;

        if (!le.meta.is_dir && le.lockedSize > 0) {
            uint64_t remaining = le.lockedSize;
            while (remaining > 0) {
                DWORD want = static_cast<DWORD>(std::min<uint64_t>(remaining, ioBuf.size()));
                DWORD got = 0;
                if (!ReadFile(le.hFile, ioBuf.data(), want, &got, nullptr) || got == 0) {
                    // Concurrent file truncation guard: zero-pad remaining to honor Content-Length & ENDF framing
                    std::fill(ioBuf.begin(), ioBuf.begin() + want, 0);
                    if (!sock_send_all_clip(s, ioBuf.data(), want)) return false;
                    remaining -= want;
                } else {
                    if (!sock_send_all_clip(s, ioBuf.data(), got)) return false;
                    remaining -= got;
                }
            }
        }
        if (le.hFile != INVALID_HANDLE_VALUE) {
            CloseHandle(le.hFile);
            le.hFile = INVALID_HANDLE_VALUE;
        }
        if (!sock_send_all_clip(s, &endMagic, sizeof(endMagic))) return false;
    }

    DESK2XR_LOG_INFO("[clipboard] Streamed D2XF files bundle: entries=%zu bytes=%llu hash=%s",
                     locked.size(), static_cast<unsigned long long>(totalDataBytes), finalHash.c_str());
    return true;
}

inline bool ensure_safe_parent_dirs_w(const std::wstring& rootDir, const std::vector<std::wstring>& segs, size_t countToCreate) {
    std::wstring cur = rootDir;
    for (size_t i = 0; i < countToCreate; ++i) {
        cur += L"\\";
        cur += segs[i];
        std::wstring longCur = to_long_win_path(cur);
        DWORD attr = GetFileAttributesW(longCur.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES) {
            if (!CreateDirectoryW(longCur.c_str(), nullptr)) {
                DWORD err = GetLastError();
                if (err != ERROR_ALREADY_EXISTS) return false;
                attr = GetFileAttributesW(longCur.c_str());
                if (attr == INVALID_FILE_ATTRIBUTES ||
                    (attr & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
                    (attr & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
                    return false;
                }
            }
        } else {
            if ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
                (attr & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
                return false;
            }
        }
    }
    return true;
}

struct UnpackedD2xfResult {
    std::wstring final_dir;
    std::vector<std::wstring> top_level_paths;
    std::string hash;
    uint64_t total_bytes = 0;
    uint32_t entry_count = 0;
};

template <typename ReadFn>
inline bool unpack_d2xf_stream_to_staging(
    const std::wstring& stagingRoot,
    ReadFn&& readExactFn,
    UnpackedD2xfResult& outRes,
    std::string& errOut
) {
    outRes = UnpackedD2xfResult{};
    errOut.clear();
    if (stagingRoot.empty()) {
        errOut = "staging_root_unavailable";
        return false;
    }

    D2xfWireHeader wh{};
    if (!readExactFn(&wh, sizeof(wh))) {
        errOut = "d2xf_header_truncated";
        return false;
    }
    if (wh.magic != D2XF_MAGIC || wh.version != 1u ||
        wh.entry_count == 0u || wh.entry_count > MAX_FILE_CLIPBOARD_ENTRIES) {
        errOut = "d2xf_header_invalid";
        return false;
    }

    wchar_t canonBaseBuf[4096]{};
    DWORD canonLen = GetFullPathNameW(stagingRoot.c_str(), ARRAYSIZE(canonBaseBuf), canonBaseBuf, nullptr);
    if (canonLen == 0 || canonLen >= ARRAYSIZE(canonBaseBuf)) {
        errOut = "staging_root_canon_failed";
        return false;
    }
    std::wstring canonBase(canonBaseBuf, canonLen);
    if (!canonBase.empty() && canonBase.back() == L'\\') canonBase.pop_back();

    ULONGLONG tick = GetTickCount64();
    DWORD pid = GetCurrentProcessId();
    std::wstring tmpDir = canonBase + L"\\stage_" + std::to_wstring(pid) + L"_" + std::to_wstring(tick) + L".tmp";
    if (!CreateDirectoryW(to_long_win_path(tmpDir).c_str(), nullptr)) {
        errOut = "staging_tmp_create_failed";
        return false;
    }

    auto cleanupOnFail = [&]() {
        remove_directory_recursive_safe_w(tmpDir);
    };

    struct CanonicalDigestItem {
        bool is_dir;
        std::string rel_path;
        uint64_t size;
    };
    std::vector<CanonicalDigestItem> digestItems;
    std::vector<std::wstring> topRelWideNames;
    std::vector<uint8_t> ioBuf(65536u);
    uint64_t accumData = 0;

    for (uint32_t idx = 0; idx < wh.entry_count; ++idx) {
        D2xfEntryHeader eh{};
        if (!readExactFn(&eh, sizeof(eh))) {
            cleanupOnFail();
            errOut = "d2xf_entry_header_truncated";
            return false;
        }
        if ((eh.type != 0u && eh.type != 1u) || eh.path_len == 0u || eh.path_len > 240u ||
            eh.data_len > MAX_FILE_CLIPBOARD_SYNC_BYTES ||
            (eh.type == 1u && eh.data_len != 0ULL) ||
            accumData + eh.data_len > MAX_FILE_CLIPBOARD_SYNC_BYTES) {
            cleanupOnFail();
            errOut = "d2xf_entry_header_invalid";
            return false;
        }
        accumData += eh.data_len;

        std::string relUtf8(eh.path_len, '\0');
        if (!readExactFn(relUtf8.data(), eh.path_len)) {
            cleanupOnFail();
            errOut = "d2xf_path_truncated";
            return false;
        }
        if (!is_safe_d2xf_rel_path(relUtf8)) {
            cleanupOnFail();
            errOut = "unsafe_relative_path";
            return false;
        }

        std::vector<std::wstring> segsW;
        size_t pos = 0;
        while (pos < relUtf8.size()) {
            size_t sl = relUtf8.find('/', pos);
            if (sl == std::string::npos) sl = relUtf8.size();
            std::wstring segW = utf8_to_wide_clip(relUtf8.substr(pos, sl - pos));
            if (segW.empty()) {
                cleanupOnFail();
                errOut = "invalid_utf8_segment";
                return false;
            }
            segsW.push_back(std::move(segW));
            pos = sl + 1;
        }
        if (segsW.empty() || static_cast<int>(segsW.size()) > MAX_FILE_CLIPBOARD_DEPTH + 2) {
            cleanupOnFail();
            errOut = "path_depth_invalid";
            return false;
        }

        if (segsW.size() == 1) {
            if (std::find(topRelWideNames.begin(), topRelWideNames.end(), segsW[0]) == topRelWideNames.end()) {
                topRelWideNames.push_back(segsW[0]);
            }
        } else {
            if (std::find(topRelWideNames.begin(), topRelWideNames.end(), segsW[0]) == topRelWideNames.end()) {
                topRelWideNames.push_back(segsW[0]);
            }
        }

        std::wstring targetAbs = tmpDir;
        for (const auto& sw : segsW) {
            targetAbs += L"\\";
            targetAbs += sw;
        }
        wchar_t targetCanonBuf[4096]{};
        DWORD tcLen = GetFullPathNameW(targetAbs.c_str(), ARRAYSIZE(targetCanonBuf), targetCanonBuf, nullptr);
        std::wstring tmpPrefix = tmpDir + L"\\";
        if (tcLen == 0 || tcLen >= ARRAYSIZE(targetCanonBuf)) {
            cleanupOnFail();
            errOut = "path_canon_failed";
            return false;
        }
        std::wstring targetCanon(targetCanonBuf, tcLen);
        if (targetCanon.size() <= tmpPrefix.size() ||
            _wcsnicmp(targetCanon.c_str(), tmpPrefix.c_str(), tmpPrefix.size()) != 0) {
            cleanupOnFail();
            errOut = "path_escape_blocked";
            return false;
        }

        if (!ensure_safe_parent_dirs_w(tmpDir, segsW, segsW.size() - 1u)) {
            cleanupOnFail();
            errOut = "parent_dir_create_failed";
            return false;
        }

        if (eh.type == 1u) {
            if (!ensure_safe_parent_dirs_w(tmpDir, segsW, segsW.size())) {
                cleanupOnFail();
                errOut = "dir_create_failed";
                return false;
            }
        } else {
            HANDLE hOut = CreateFileW(
                to_long_win_path(targetCanon).c_str(),
                GENERIC_WRITE,
                0,
                nullptr,
                CREATE_NEW,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
                nullptr
            );
            if (hOut == INVALID_HANDLE_VALUE) {
                cleanupOnFail();
                errOut = "file_create_failed";
                return false;
            }
            uint64_t rem = eh.data_len;
            bool writeOk = true;
            while (rem > 0) {
                size_t want = static_cast<size_t>(std::min<uint64_t>(rem, ioBuf.size()));
                if (!readExactFn(ioBuf.data(), want)) {
                    writeOk = false;
                    errOut = "file_payload_truncated";
                    break;
                }
                DWORD written = 0;
                if (!WriteFile(hOut, ioBuf.data(), static_cast<DWORD>(want), &written, nullptr) || written != want) {
                    writeOk = false;
                    errOut = "file_write_failed";
                    break;
                }
                rem -= want;
            }
            if (writeOk && eh.mtime_ticks != 0ULL) {
                FILETIME ft{};
                ft.dwLowDateTime = static_cast<DWORD>(eh.mtime_ticks & 0xFFFFFFFFULL);
                ft.dwHighDateTime = static_cast<DWORD>((eh.mtime_ticks >> 32) & 0xFFFFFFFFULL);
                SetFileTime(hOut, nullptr, nullptr, &ft);
            }
            CloseHandle(hOut);
            if (!writeOk) {
                cleanupOnFail();
                return false;
            }

            if ((eh.flags & 1u) != 0) {
                HANDLE hMotw = CreateFileW(
                    to_long_win_path(targetCanon + L":Zone.Identifier").c_str(),
                    GENERIC_WRITE,
                    0,
                    nullptr,
                    CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL,
                    nullptr
                );
                if (hMotw != INVALID_HANDLE_VALUE) {
                    static constexpr char kMotw[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
                    DWORD mw = 0;
                    WriteFile(hMotw, kMotw, static_cast<DWORD>(sizeof(kMotw) - 1), &mw, nullptr);
                    CloseHandle(hMotw);
                }
            }
        }

        uint32_t tailMagic = 0;
        if (!readExactFn(&tailMagic, sizeof(tailMagic)) || tailMagic != D2XF_END_MAGIC) {
            cleanupOnFail();
            errOut = "d2xf_entry_tail_invalid";
            return false;
        }

        digestItems.push_back({ eh.type == 1u, relUtf8, eh.data_len });
    }

    std::sort(digestItems.begin(), digestItems.end(), [](const CanonicalDigestItem& a, const CanonicalDigestItem& b) {
        return a.rel_path < b.rel_path;
    });
    std::string digestInput;
    for (const auto& di : digestItems) {
        digestInput.push_back(di.is_dir ? 'D' : 'F');
        digestInput.append(di.rel_path);
        digestInput.push_back('\0');
        digestInput.append(reinterpret_cast<const char*>(&di.size), sizeof(di.size));
    }
    std::string hash = clipboard_sha256_hex16("F:", digestInput.data(), digestInput.size());
    std::wstring hashW(hash.begin(), hash.end());
    std::wstring finalDir = canonBase + L"\\set_" + hashW + L"_" + std::to_wstring(tick);

    if (!MoveFileW(to_long_win_path(tmpDir).c_str(), to_long_win_path(finalDir).c_str())) {
        finalDir = tmpDir;
    }

    outRes.final_dir = finalDir;
    outRes.hash = hash;
    outRes.total_bytes = accumData;
    outRes.entry_count = wh.entry_count;
    for (const auto& tw : topRelWideNames) {
        outRes.top_level_paths.push_back(finalDir + L"\\" + tw);
    }
    return true;
}

inline bool set_clipboard_hdrop_paths(
    const std::vector<std::wstring>& paths,
    const std::string& hash,
    uint64_t totalBytes,
    uint32_t entryCount,
    bool sendCtrlV
) {
    HGLOBAL hDrop = build_cf_hdrop_hglobal(paths);
    if (!hDrop) return false;

    HGLOBAL hOrigin = GlobalAlloc(GMEM_MOVEABLE, hash.size() + 3u);
    if (hOrigin) {
        std::string originVal = "F:" + hash;
        char* dst = static_cast<char*>(GlobalLock(hOrigin));
        if (dst) {
            std::memcpy(dst, originVal.data(), originVal.size());
            dst[originVal.size()] = '\0';
            GlobalUnlock(hOrigin);
        } else {
            GlobalFree(hOrigin);
            hOrigin = nullptr;
        }
    }

    ClipboardWatcher::instance().record_injected_pre("files", hash);
    if (!open_clipboard_retry()) {
        GlobalFree(hDrop);
        if (hOrigin) GlobalFree(hOrigin);
        return false;
    }
    EmptyClipboard();
    bool setOk = (SetClipboardData(CF_HDROP, hDrop) != nullptr);
    if (!setOk) {
        GlobalFree(hDrop);
    }
    UINT fmtOrigin = cf_desk2xr_clip_origin();
    if (setOk && hOrigin && fmtOrigin) {
        if (!SetClipboardData(fmtOrigin, hOrigin)) {
            GlobalFree(hOrigin);
        }
    } else if (hOrigin) {
        GlobalFree(hOrigin);
    }
    DWORD osSeq = GetClipboardSequenceNumber();
    CloseClipboard();

    if (!setOk) return false;

    ClipboardWatcher::instance().record_injected_post(
        "files", hash, osSeq, "", {}, totalBytes, entryCount
    );

    if (sendCtrlV) {
        Sleep(20);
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

inline bool receive_and_set_clipboard_files_d2xf(
    SOCKET s,
    const std::string& preRead,
    uint64_t contentLen,
    bool doPaste,
    std::string& errOut
) {
    if (contentLen == 0 || contentLen > MAX_FILE_CLIPBOARD_SYNC_BYTES + 262144u) {
        errOut = "payload_too_large";
        return false;
    }
    size_t preOff = 0;
    uint64_t totalRead = preRead.size();
    auto readExactFn = [&](void* dst, size_t n) -> bool {
        uint8_t* p = static_cast<uint8_t*>(dst);
        size_t got = 0;
        if (preOff < preRead.size()) {
            size_t avail = preRead.size() - preOff;
            size_t take = std::min(avail, n);
            std::memcpy(p, preRead.data() + preOff, take);
            preOff += take;
            got += take;
        }
        while (got < n) {
            if (totalRead >= contentLen) return false;
            uint64_t remStream = contentLen - totalRead;
            int want = static_cast<int>(std::min<uint64_t>(n - got, std::min<uint64_t>(remStream, 65536u)));
            int r = recv(s, reinterpret_cast<char*>(p + got), want, 0);
            if (r <= 0) return false;
            got += static_cast<size_t>(r);
            totalRead += static_cast<uint64_t>(r);
        }
        return true;
    };

    std::wstring stagingRoot = get_clip_files_staging_root_w();
    UnpackedD2xfResult unpacked;
    if (!unpack_d2xf_stream_to_staging(stagingRoot, readExactFn, unpacked, errOut)) {
        return false;
    }
    if (!set_clipboard_hdrop_paths(unpacked.top_level_paths, unpacked.hash,
                                   unpacked.total_bytes, unpacked.entry_count, doPaste)) {
        errOut = "clipboard_hdrop_set_failed";
        return false;
    }
    prune_old_clip_staging_dirs(stagingRoot);
    DESK2XR_LOG_INFO("[clipboard] Received D2XF files bundle -> CF_HDROP ready: entries=%u bytes=%llu hash=%s",
                     unpacked.entry_count, static_cast<unsigned long long>(unpacked.total_bytes), unpacked.hash.c_str());
    return true;
}

inline bool test_d2xf_bundle_and_security_self_test() {
    // 1. Path traversal / ADS / reserved device name checks
    if (is_safe_d2xf_rel_path("../pwn.txt") ||
        is_safe_d2xf_rel_path("folder/../pwn.txt") ||
        is_safe_d2xf_rel_path("C:/pwn.txt") ||
        is_safe_d2xf_rel_path("foo:Zone.Identifier") ||
        is_safe_d2xf_rel_path("CON.txt") ||
        is_safe_d2xf_rel_path("sub/LPT1") ||
        is_safe_d2xf_rel_path("/abs.txt") ||
        !is_safe_d2xf_rel_path("folder/sub/hello world.txt")) {
        return false;
    }

    // 2. Temp staging roundtrip without mutating live clipboard
    wchar_t tmpRoot[MAX_PATH]{};
    DWORD n = GetTempPathW(MAX_PATH, tmpRoot);
    if (n == 0) return false;
    std::wstring testBase = std::wstring(tmpRoot, n) + L"Desk2XRD2xfTest_" + std::to_wstring(GetCurrentProcessId());
    remove_directory_recursive_safe_w(testBase);
    if (!CreateDirectoryW(testBase.c_str(), nullptr)) return false;

    auto appendPod = [](std::vector<uint8_t>& buf, const auto& val) {
        const auto* p = reinterpret_cast<const uint8_t*>(&val);
        buf.insert(buf.end(), p, p + sizeof(val));
    };

    std::vector<uint8_t> wire;
    D2xfWireHeader wh{ D2XF_MAGIC, 1u, 3u, 0u };
    appendPod(wire, wh);

    const std::string dirRel = "proj";
    const uint32_t endM = D2XF_END_MAGIC;
    D2xfEntryHeader eDir{ 1u, 0u, static_cast<uint16_t>(dirRel.size()), 0ULL, 0ULL };
    appendPod(wire, eDir);
    wire.insert(wire.end(), dirRel.begin(), dirRel.end());
    appendPod(wire, endM);

    const std::string f1Rel = "proj/readme.txt";
    const std::string f1Data = "Hello Desk2XR Files!";
    D2xfEntryHeader eF1{ 0u, 1u, static_cast<uint16_t>(f1Rel.size()), 0ULL, f1Data.size() };
    appendPod(wire, eF1);
    wire.insert(wire.end(), f1Rel.begin(), f1Rel.end());
    wire.insert(wire.end(), f1Data.begin(), f1Data.end());
    appendPod(wire, endM);

    const std::string f2Rel = "solo.bin";
    const std::string f2Data = "\x01\x02\x03\x04";
    D2xfEntryHeader eF2{ 0u, 0u, static_cast<uint16_t>(f2Rel.size()), 0ULL, f2Data.size() };
    appendPod(wire, eF2);
    wire.insert(wire.end(), f2Rel.begin(), f2Rel.end());
    wire.insert(wire.end(), f2Data.begin(), f2Data.end());
    appendPod(wire, endM);

    size_t off = 0;
    auto memReader = [&](void* dst, size_t want) -> bool {
        if (off + want > wire.size()) return false;
        std::memcpy(dst, wire.data() + off, want);
        off += want;
        return true;
    };

    UnpackedD2xfResult res;
    std::string err;
    if (!unpack_d2xf_stream_to_staging(testBase, memReader, res, err) ||
        res.entry_count != 3u || res.total_bytes != f1Data.size() + f2Data.size() ||
        res.top_level_paths.size() != 2u || res.hash.size() != 16u) {
        remove_directory_recursive_safe_w(testBase);
        return false;
    }

    // Verify reverse manifest scan produces the exact same canonical hash (echo-proof)
    D2xfManifest reverseManifest;
    if (!collect_hdrop_manifest(res.top_level_paths, reverseManifest) ||
        reverseManifest.hash != res.hash ||
        reverseManifest.total_bytes != res.total_bytes) {
        remove_directory_recursive_safe_w(testBase);
        return false;
    }

    HGLOBAL hDrop = build_cf_hdrop_hglobal(res.top_level_paths);
    if (!hDrop) {
        remove_directory_recursive_safe_w(testBase);
        return false;
    }
    auto* df = static_cast<const DROPFILES*>(GlobalLock(hDrop));
    bool hdropOk = (df && df->pFiles == sizeof(DROPFILES) && df->fWide == TRUE);
    GlobalUnlock(hDrop);
    GlobalFree(hDrop);

    // 3. Reject corrupted ENDF canary
    std::vector<uint8_t> badWire = wire;
    badWire[badWire.size() - 1] ^= 0xFFu;
    size_t badOff = 0;
    auto badReader = [&](void* dst, size_t want) -> bool {
        if (badOff + want > badWire.size()) return false;
        std::memcpy(dst, badWire.data() + badOff, want);
        badOff += want;
        return true;
    };
    UnpackedD2xfResult badRes;
    std::string badErr;
    bool rejectedBad = !unpack_d2xf_stream_to_staging(testBase, badReader, badRes, badErr);

    remove_directory_recursive_safe_w(testBase);
    return hdropOk && rejectedBad;
}

} // namespace desk2xr
