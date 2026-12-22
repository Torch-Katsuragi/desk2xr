#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dwmapi.h>
#include <winrt/base.h>

#include "logger_win.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace desk2xr {

struct ExtractedCursorSprite {
    int w = 0;
    int h = 0;
    int hotX = 0;
    int hotY = 0;
    bool hasXor = false;
    bool hasVisiblePixels = false;
    std::vector<uint8_t> alphaBgra;
    std::vector<uint8_t> xorBgra;
};

inline void query_monitor_dpi_x_y(HMONITOR hmon, UINT& outDpiX, UINT& outDpiY) {
    outDpiX = 96;
    outDpiY = 96;

    using PFN_GetDpiForSystem = UINT(WINAPI*)();
    static auto pGetDpiForSystem = reinterpret_cast<PFN_GetDpiForSystem>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForSystem")
    );
    UINT sysDpi = pGetDpiForSystem ? pGetDpiForSystem() : 96u;
    if (sysDpi < 48 || sysDpi > 576) sysDpi = 96;
    outDpiX = sysDpi;
    outDpiY = sysDpi;

    if (!hmon) return;
    static HMODULE shcore = LoadLibraryW(L"Shcore.dll");
    using PFN_GetDpiForMonitor = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static auto pGetDpiForMonitor = shcore
        ? reinterpret_cast<PFN_GetDpiForMonitor>(GetProcAddress(shcore, "GetDpiForMonitor"))
        : nullptr;
    if (pGetDpiForMonitor) {
        UINT dx = 0, dy = 0;
        if (SUCCEEDED(pGetDpiForMonitor(hmon, 0 /*MDT_EFFECTIVE_DPI*/, &dx, &dy)) && dx >= 48 && dy >= 48) {
            outDpiX = dx;
            outDpiY = dy;
        }
    }
}

inline int query_user_cursor_base_size() {
    DWORD val = 32;
    DWORD sz = sizeof(val);
    DWORD type = 0;
    if (RegGetValueW(
            HKEY_CURRENT_USER,
            L"Control Panel\\Cursors",
            L"CursorBaseSize",
            RRF_RT_REG_DWORD,
            &type,
            &val,
            &sz) == ERROR_SUCCESS) {
        return std::clamp<int>(static_cast<int>(val), 16, 256);
    }
    return 32;
}

inline bool extract_cursor_sprite(HCURSOR hCur, int targetW, int targetH, ExtractedCursorSprite& out) {
    out = ExtractedCursorSprite{};
    if (!hCur) return false;

    ICONINFO ii{};
    if (!GetIconInfo(hCur, &ii)) return false;

    struct IconBitmapGuard {
        HBITMAP mask = nullptr;
        HBITMAP color = nullptr;
        ~IconBitmapGuard() {
            if (mask) DeleteObject(mask);
            if (color) DeleteObject(color);
        }
    } bmpGuard{ ii.hbmMask, ii.hbmColor };

    BITMAP bm{};
    HBITMAP refBmp = ii.hbmColor ? ii.hbmColor : ii.hbmMask;
    int gotBm = refBmp ? GetObjectW(refBmp, sizeof(bm), &bm) : 0;
    int srcW = (gotBm > 0 && bm.bmWidth > 0) ? bm.bmWidth : 32;
    int srcH = (gotBm > 0 && bm.bmHeight > 0) ? (ii.hbmColor ? bm.bmHeight : (bm.bmHeight / 2)) : 32;
    if (srcH <= 0) srcH = srcW;

    if (targetW <= 0 || targetH <= 0) {
        targetW = srcW;
        targetH = srcH;
    }
    targetW = std::clamp(targetW, 16, 256);
    targetH = std::clamp(targetH, 16, 256);

    out.w = targetW;
    out.h = targetH;
    out.hotX = MulDiv(static_cast<int>(ii.xHotspot), targetW, std::max(1, srcW));
    out.hotY = MulDiv(static_cast<int>(ii.yHotspot), targetH, std::max(1, srcH));

    auto run_dual_bg_draw = [&](int drawW, int drawH,
                                std::vector<uint8_t>& dstAlpha,
                                std::vector<uint8_t>& dstXor,
                                bool& dstHasXor,
                                bool& dstHasVisible) -> bool {
        HDC scrDc = GetDC(nullptr);
        if (!scrDc) return false;
        HDC memDc = CreateCompatibleDC(scrDc);
        if (!memDc) {
            ReleaseDC(nullptr, scrDc);
            return false;
        }

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = drawW;
        bmi.bmiHeader.biHeight = -drawH;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* dibBits = nullptr;
        HBITMAP hDib = CreateDIBSection(memDc, &bmi, DIB_RGB_COLORS, &dibBits, nullptr, 0);
        ReleaseDC(nullptr, scrDc);
        if (!hDib || !dibBits) {
            if (hDib) DeleteObject(hDib);
            DeleteDC(memDc);
            return false;
        }

        HGDIOBJ oldObj = SelectObject(memDc, hDib);
        const size_t pxCount = static_cast<size_t>(drawW) * static_cast<size_t>(drawH);
        const size_t byteCount = pxCount * 4ull;

        std::vector<uint32_t> p0(pxCount, 0x00000000u);
        std::vector<uint32_t> p1(pxCount, 0x00FFFFFFu);

        std::fill_n(reinterpret_cast<uint32_t*>(dibBits), pxCount, 0x00000000u);
        BOOL ok0 = DrawIconEx(memDc, 0, 0, hCur, drawW, drawH, 0, nullptr, DI_NORMAL);
        GdiFlush();
        std::memcpy(p0.data(), dibBits, byteCount);

        std::fill_n(reinterpret_cast<uint32_t*>(dibBits), pxCount, 0x00FFFFFFu);
        BOOL ok1 = DrawIconEx(memDc, 0, 0, hCur, drawW, drawH, 0, nullptr, DI_NORMAL);
        GdiFlush();
        std::memcpy(p1.data(), dibBits, byteCount);

        SelectObject(memDc, oldObj);
        DeleteObject(hDib);
        DeleteDC(memDc);

        dstAlpha.resize(byteCount);
        dstXor.resize(byteCount);
        dstHasXor = false;
        dstHasVisible = false;

        for (size_t i = 0; i < pxCount; ++i) {
            uint32_t c0 = p0[i];
            uint32_t c1 = p1[i];
            int b0 = static_cast<int>(c0 & 0xFFu);
            int g0 = static_cast<int>((c0 >> 8) & 0xFFu);
            int r0 = static_cast<int>((c0 >> 16) & 0xFFu);

            int b1 = static_cast<int>(c1 & 0xFFu);
            int g1 = static_cast<int>((c1 >> 8) & 0xFFu);
            int r1 = static_cast<int>((c1 >> 16) & 0xFFu);

            uint8_t* aDst = &dstAlpha[i * 4];
            uint8_t* xDst = &dstXor[i * 4];

            if ((r0 - r1) > 128 || (g0 - g1) > 128 || (b0 - b1) > 128) {
                aDst[0] = aDst[1] = aDst[2] = aDst[3] = 0;
                xDst[0] = xDst[1] = xDst[2] = xDst[3] = 255;
                dstHasXor = true;
                dstHasVisible = true;
            } else {
                int diff = ((r1 - r0) + (g1 - g0) + (b1 - b0)) / 3;
                int a = std::clamp(255 - diff, 0, 255);
                if (a == 0 && (r0 > 0 || g0 > 0 || b0 > 0)) {
                    a = std::max({ r0, g0, b0 });
                }
                uint8_t pb = static_cast<uint8_t>(std::clamp(b0, 0, 255));
                uint8_t pg = static_cast<uint8_t>(std::clamp(g0, 0, 255));
                uint8_t pr = static_cast<uint8_t>(std::clamp(r0, 0, 255));
                uint8_t pa = static_cast<uint8_t>(std::clamp(a, 0, 255));
                aDst[0] = pb;
                aDst[1] = pg;
                aDst[2] = pr;
                aDst[3] = pa;
                xDst[0] = xDst[1] = xDst[2] = xDst[3] = 0;
                if (pa > 0) dstHasVisible = true;
            }
        }
        return (ok0 != FALSE && ok1 != FALSE);
    };

    auto scale_nearest_bgra = [&](const std::vector<uint8_t>& srcAlpha,
                                  const std::vector<uint8_t>& srcXor,
                                  int sW, int sH) {
        const size_t dstPx = static_cast<size_t>(targetW) * static_cast<size_t>(targetH);
        out.alphaBgra.assign(dstPx * 4ull, 0);
        out.xorBgra.assign(dstPx * 4ull, 0);
        out.hasXor = false;
        out.hasVisiblePixels = false;
        if (sW <= 0 || sH <= 0) return;
        for (int y = 0; y < targetH; ++y) {
            int sy = std::clamp(MulDiv(y, sH, targetH), 0, sH - 1);
            for (int x = 0; x < targetW; ++x) {
                int sx = std::clamp(MulDiv(x, sW, targetW), 0, sW - 1);
                size_t si = (static_cast<size_t>(sy) * static_cast<size_t>(sW) + static_cast<size_t>(sx)) * 4ull;
                size_t di = (static_cast<size_t>(y) * static_cast<size_t>(targetW) + static_cast<size_t>(x)) * 4ull;
                if (si + 4ull <= srcAlpha.size()) {
                    std::memcpy(&out.alphaBgra[di], &srcAlpha[si], 4);
                    if (out.alphaBgra[di + 3] > 0) out.hasVisiblePixels = true;
                }
                if (si + 4ull <= srcXor.size()) {
                    std::memcpy(&out.xorBgra[di], &srcXor[si], 4);
                    if (out.xorBgra[di + 3] > 0) {
                        out.hasXor = true;
                        out.hasVisiblePixels = true;
                    }
                }
            }
        }
    };

    bool drawOk = run_dual_bg_draw(targetW, targetH, out.alphaBgra, out.xorBgra, out.hasXor, out.hasVisiblePixels);

    if ((!drawOk || !out.hasVisiblePixels) && (srcW != targetW || srcH != targetH) &&
        srcW > 0 && srcH > 0 && srcW <= 512 && srcH <= 512) {
        std::vector<uint8_t> natAlpha, natXor;
        bool natHasXor = false, natHasVis = false;
        bool natOk = run_dual_bg_draw(srcW, srcH, natAlpha, natXor, natHasXor, natHasVis);
        if (natOk && natHasVis) {
            scale_nearest_bgra(natAlpha, natXor, srcW, srcH);
            drawOk = true;
        }
    }

    // Fallback: direct GetDIBits extraction from hbmColor / hbmMask when DrawIconEx yields no visible pixels.
    if (!out.hasVisiblePixels && srcW > 0 && srcH > 0 && srcW <= 512 && srcH <= 512) {
        auto read_bitmap_bgra = [](HBITMAP hbm, int w, int h, std::vector<uint32_t>& outPx) -> bool {
            if (!hbm || w <= 0 || h <= 0) return false;
            HDC scrDc = GetDC(nullptr);
            if (!scrDc) return false;
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = w;
            bmi.bmiHeader.biHeight = -h;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            outPx.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
            int lines = GetDIBits(scrDc, hbm, 0, static_cast<UINT>(h), outPx.data(), &bmi, DIB_RGB_COLORS);
            ReleaseDC(nullptr, scrDc);
            return lines == h;
        };

        const size_t srcPxCount = static_cast<size_t>(srcW) * static_cast<size_t>(srcH);
        std::vector<uint8_t> natAlpha(srcPxCount * 4ull, 0);
        std::vector<uint8_t> natXor(srcPxCount * 4ull, 0);
        bool natHasVis = false;
        bool extracted = false;

        if (ii.hbmColor) {
            std::vector<uint32_t> colorPx;
            if (read_bitmap_bgra(ii.hbmColor, srcW, srcH, colorPx)) {
                bool hasAlpha = false;
                for (uint32_t c : colorPx) {
                    if (((c >> 24) & 0xFFu) != 0) {
                        hasAlpha = true;
                        break;
                    }
                }
                if (hasAlpha) {
                    for (size_t i = 0; i < srcPxCount; ++i) {
                        uint32_t c = colorPx[i];
                        uint8_t b = static_cast<uint8_t>(c & 0xFFu);
                        uint8_t g = static_cast<uint8_t>((c >> 8) & 0xFFu);
                        uint8_t r = static_cast<uint8_t>((c >> 16) & 0xFFu);
                        uint8_t a = static_cast<uint8_t>((c >> 24) & 0xFFu);
                        if (r > a || g > a || b > a) {
                            b = static_cast<uint8_t>((static_cast<uint32_t>(b) * a + 127u) / 255u);
                            g = static_cast<uint8_t>((static_cast<uint32_t>(g) * a + 127u) / 255u);
                            r = static_cast<uint8_t>((static_cast<uint32_t>(r) * a + 127u) / 255u);
                        }
                        uint8_t* aDst = &natAlpha[i * 4ull];
                        aDst[0] = b;
                        aDst[1] = g;
                        aDst[2] = r;
                        aDst[3] = a;
                        if (a > 0) natHasVis = true;
                    }
                    extracted = true;
                } else if (ii.hbmMask) {
                    BITMAP maskBm{};
                    int maskH = srcH;
                    if (GetObjectW(ii.hbmMask, sizeof(maskBm), &maskBm) > 0 && maskBm.bmHeight >= srcH) {
                        maskH = maskBm.bmHeight;
                    }
                    std::vector<uint32_t> maskPx;
                    if (maskBm.bmWidth == srcW && read_bitmap_bgra(ii.hbmMask, srcW, maskH, maskPx)) {
                        for (size_t i = 0; i < srcPxCount; ++i) {
                            uint32_t c = colorPx[i];
                            uint32_t rgb = c & 0x00FFFFFFu;
                            bool andBit = (maskPx[i] & 0x00FFFFFFu) != 0;
                            if (!andBit) {
                                uint8_t* aDst = &natAlpha[i * 4ull];
                                aDst[0] = static_cast<uint8_t>(c & 0xFFu);
                                aDst[1] = static_cast<uint8_t>((c >> 8) & 0xFFu);
                                aDst[2] = static_cast<uint8_t>((c >> 16) & 0xFFu);
                                aDst[3] = 255;
                                natHasVis = true;
                            } else if (rgb != 0) {
                                uint8_t* xDst = &natXor[i * 4ull];
                                xDst[0] = xDst[1] = xDst[2] = xDst[3] = 255;
                                natHasVis = true;
                            }
                        }
                        extracted = true;
                    }
                }
            }
        } else if (ii.hbmMask) {
            BITMAP maskBm{};
            if (GetObjectW(ii.hbmMask, sizeof(maskBm), &maskBm) > 0 &&
                maskBm.bmWidth == srcW && maskBm.bmHeight >= srcH * 2) {
                std::vector<uint32_t> monoPx;
                if (read_bitmap_bgra(ii.hbmMask, srcW, srcH * 2, monoPx)) {
                    for (size_t i = 0; i < srcPxCount; ++i) {
                        bool andBit = (monoPx[i] & 0x00FFFFFFu) != 0;
                        bool xorBit = (monoPx[i + srcPxCount] & 0x00FFFFFFu) != 0;
                        if (!andBit && !xorBit) {
                            uint8_t* aDst = &natAlpha[i * 4ull];
                            aDst[0] = 0; aDst[1] = 0; aDst[2] = 0; aDst[3] = 255;
                            natHasVis = true;
                        } else if (!andBit && xorBit) {
                            uint8_t* aDst = &natAlpha[i * 4ull];
                            aDst[0] = 255; aDst[1] = 255; aDst[2] = 255; aDst[3] = 255;
                            natHasVis = true;
                        } else if (andBit && xorBit) {
                            uint8_t* xDst = &natXor[i * 4ull];
                            xDst[0] = xDst[1] = xDst[2] = xDst[3] = 255;
                            natHasVis = true;
                        }
                    }
                    extracted = true;
                }
            }
        }

        if (extracted && natHasVis) {
            scale_nearest_bgra(natAlpha, natXor, srcW, srcH);
            drawOk = true;
        }
    }

    return drawOk || out.hasVisiblePixels;
}

// Dynamic Magnification.dll wrapper for DWM-level global system cursor hiding (including custom app HCURSORs).
class MagApiCursorHider {
public:
    static bool is_supported() {
        HMODULE mod = load_mag_module();
        return mod &&
               GetProcAddress(mod, "MagInitialize") != nullptr &&
               GetProcAddress(mod, "MagUninitialize") != nullptr &&
               GetProcAddress(mod, "MagShowSystemCursor") != nullptr;
    }

    bool hide_cursor() {
        ensure_procs();
        if (!m_pInit || !m_pShow) return false;
        if (!m_magInitialized) {
            m_magInitialized = (m_pInit() != FALSE);
        }
        return m_pShow(FALSE) != FALSE;
    }

    void show_and_uninit() {
        ensure_procs();
        if (!m_pShow) return;
        if (!m_magInitialized && m_pInit) {
            m_magInitialized = (m_pInit() != FALSE);
        }
        m_pShow(TRUE);
        if (m_magInitialized && m_pUninit) {
            m_pUninit();
            m_magInitialized = false;
        }
    }

    static void force_show_os() {
        HMODULE mod = load_mag_module();
        if (!mod) return;
        auto pInit = reinterpret_cast<PFN_MagInitialize>(GetProcAddress(mod, "MagInitialize"));
        auto pUninit = reinterpret_cast<PFN_MagUninitialize>(GetProcAddress(mod, "MagUninitialize"));
        auto pShow = reinterpret_cast<PFN_MagShowSystemCursor>(GetProcAddress(mod, "MagShowSystemCursor"));
        if (!pShow) return;
        BOOL inited = pInit ? pInit() : FALSE;
        pShow(TRUE);
        if (inited && pUninit) {
            pUninit();
        }
    }

private:
    using PFN_MagInitialize = BOOL(WINAPI*)();
    using PFN_MagUninitialize = BOOL(WINAPI*)();
    using PFN_MagShowSystemCursor = BOOL(WINAPI*)(BOOL);

    static HMODULE load_mag_module() {
        static HMODULE s_mod = LoadLibraryW(L"Magnification.dll");
        return s_mod;
    }

    void ensure_procs() {
        if (m_resolved) return;
        m_resolved = true;
        HMODULE mod = load_mag_module();
        if (!mod) return;
        m_pInit = reinterpret_cast<PFN_MagInitialize>(GetProcAddress(mod, "MagInitialize"));
        m_pUninit = reinterpret_cast<PFN_MagUninitialize>(GetProcAddress(mod, "MagUninitialize"));
        m_pShow = reinterpret_cast<PFN_MagShowSystemCursor>(GetProcAddress(mod, "MagShowSystemCursor"));
    }

    bool m_resolved = false;
    bool m_magInitialized = false;
    PFN_MagInitialize m_pInit = nullptr;
    PFN_MagUninitialize m_pUninit = nullptr;
    PFN_MagShowSystemCursor m_pShow = nullptr;
};

// Creates a modern 32x32 32-bpp alpha-zero transparent cursor for x64 and ARM64 WDDM drivers.
inline HCURSOR create_transparent_argb_cursor() {
    static const std::array<uint8_t, 128> kAndMask = []() {
        std::array<uint8_t, 128> a{};
        a.fill(0xFFu);
        return a;
    }();
    static const std::array<uint8_t, 128> kXorMask{};

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = 32;
    bmi.bmiHeader.biHeight = -32;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC scrDc = GetDC(nullptr);
    HBITMAP hColor = scrDc ? CreateDIBSection(scrDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (scrDc) ReleaseDC(nullptr, scrDc);
    HBITMAP hMask = CreateBitmap(32, 32, 1, 1, kAndMask.data());

    HCURSOR hCur = nullptr;
    if (hColor && bits && hMask) {
        std::memset(bits, 0, 32u * 32u * 4u);
        ICONINFO ii{};
        ii.fIcon = FALSE;
        ii.xHotspot = 0;
        ii.yHotspot = 0;
        ii.hbmMask = hMask;
        ii.hbmColor = hColor;
        hCur = reinterpret_cast<HCURSOR>(CreateIconIndirect(&ii));
    }
    if (hColor) DeleteObject(hColor);
    if (hMask) DeleteObject(hMask);

    if (!hCur) {
        hCur = CreateCursor(GetModuleHandleW(nullptr), 0, 0, 32, 32, kAndMask.data(), kXorMask.data());
    }
    return hCur;
}

class BlackoutCursorManager {
public:
    static BlackoutCursorManager& instance() {
        static BlackoutCursorManager mgr;
        return mgr;
    }

    ~BlackoutCursorManager() {
        set_blanked(false);
    }

    bool is_physical_blackout_active() const {
        return m_physicalBlackoutActive.load(std::memory_order_acquire);
    }

    void set_physical_blackout_active(bool v) {
        m_physicalBlackoutActive.store(v, std::memory_order_release);
    }

    bool is_cursor_blanked() const {
        return m_blanked.load(std::memory_order_acquire);
    }

    uint64_t blank_epoch() const {
        return m_epoch.load(std::memory_order_acquire);
    }

    static std::wstring guard_stop_event_name(DWORD pid) {
        return L"Local\\Desk2XRCursorGuardStop_" + std::to_wstring(pid);
    }

    static void force_restore_system_cursors_os(int savedTrails = -1) {
        MagApiCursorHider::force_show_os();
        SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
        if (savedTrails > 1) {
            SystemParametersInfoW(SPI_SETMOUSETRAILS, static_cast<UINT>(savedTrails), nullptr, 0);
        }
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Desk2XR", 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
            DWORD zero = 0;
            RegSetValueExW(hKey, L"CursorBlanked", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&zero), sizeof(zero));
            RegSetValueExW(hKey, L"SavedMouseTrails", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&zero), sizeof(zero));
            RegCloseKey(hKey);
        }
    }

    static bool are_os_core_cursors_visible() {
        for (UINT id : kCoreSystemCursorIds) {
            HCURSOR h = LoadCursorW(nullptr, MAKEINTRESOURCEW(id));
            if (!h) continue;
            ExtractedCursorSprite probe;
            if (!extract_cursor_sprite(h, 32, 32, probe) || !probe.hasVisiblePixels) {
                return false;
            }
        }
        return true;
    }

    static void recover_stale_blank_on_boot() {
        DWORD blanked = 0;
        DWORD sz = sizeof(blanked);
        DWORD type = 0;
        if (RegGetValueW(
                HKEY_CURRENT_USER,
                L"Software\\Desk2XR",
                L"CursorBlanked",
                RRF_RT_REG_DWORD,
                &type,
                &blanked,
                &sz) == ERROR_SUCCESS && blanked != 0) {
            DWORD savedTrails = 0;
            sz = sizeof(savedTrails);
            RegGetValueW(
                HKEY_CURRENT_USER,
                L"Software\\Desk2XR",
                L"SavedMouseTrails",
                RRF_RT_REG_DWORD,
                &type,
                &savedTrails,
                &sz);
            DESK2XR_LOG_WARN("[blackout] Stale CursorBlanked detected on startup -> restoring system cursors (trails=%lu)",
                             static_cast<unsigned long>(savedTrails));
            force_restore_system_cursors_os(static_cast<int>(savedTrails));
        } else if (!are_os_core_cursors_visible()) {
            DESK2XR_LOG_WARN("[blackout] Partial/stale blanked system cursors detected on startup -> restoring via SPI_SETCURSORS");
            force_restore_system_cursors_os(-1);
        }
    }

    void set_blanked(bool blank) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (blank) {
            if (m_blanked.load(std::memory_order_acquire)) return;
            recover_stale_blank_on_boot();

            if (!clone_all_system_cursors_locked()) {
                destroy_saved_cursors_locked();
                return;
            }

            {
                bool allCoreOk = true;
                for (UINT cid : kCoreSystemCursorIds) {
                    HCURSOR hSys = LoadCursorW(nullptr, MAKEINTRESOURCEW(cid));
                    if (!hSys) continue;
                    auto it = m_savedCursors.find(reinterpret_cast<uintptr_t>(hSys));
                    if (it == m_savedCursors.end() || !it->second) {
                        allCoreOk = false;
                        break;
                    }
                    ExtractedCursorSprite probe;
                    if (!extract_cursor_sprite(it->second, 32, 32, probe) || !probe.hasVisiblePixels) {
                        allCoreOk = false;
                        break;
                    }
                }
                if (!allCoreOk) {
                    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
                    destroy_saved_cursors_locked();
                    if (!clone_all_system_cursors_locked()) {
                        destroy_saved_cursors_locked();
                        return;
                    }
                }
            }

            int trails = 0;
            SystemParametersInfoW(SPI_GETMOUSETRAILS, 0, &trails, 0);
            m_savedMouseTrails = trails;

            write_blank_reg_state(1, m_savedMouseTrails > 1 ? m_savedMouseTrails : 0);
            spawn_cursor_guard_locked();

            if (m_savedMouseTrails > 1) {
                SystemParametersInfoW(SPI_SETMOUSETRAILS, 0, nullptr, 0);
            }

            bool magOk = m_magHider.hide_cursor();
            apply_blank_system_cursors_locked();

            m_spriteCache.clear();
            m_reassertTick = 0;
            m_epoch.fetch_add(1, std::memory_order_acq_rel);
            m_blanked.store(true, std::memory_order_release);
            DESK2XR_LOG_INFO("[blackout] System cursors blanked (mag=%d saved=%zu trails=%d)",
                             magOk ? 1 : 0, m_savedCursors.size(), m_savedMouseTrails);
        } else {
            bool hadState = m_blanked.load(std::memory_order_acquire) || !m_savedCursors.empty() || m_guardStopEv != nullptr;
            if (!hadState) return;

            m_blanked.store(false, std::memory_order_release);
            m_magHider.show_and_uninit();
            force_restore_system_cursors_os(m_savedMouseTrails);
            m_savedMouseTrails = 0;

            if (m_guardStopEv) {
                SetEvent(m_guardStopEv);
                CloseHandle(m_guardStopEv);
                m_guardStopEv = nullptr;
            }
            destroy_saved_cursors_locked();
            m_spriteCache.clear();
            m_epoch.fetch_add(1, std::memory_order_acq_rel);
            DESK2XR_LOG_INFO("[blackout] System cursors restored");
        }
    }

    void reassert_blanked_if_active(bool forceProbe = false) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_blanked.load(std::memory_order_acquire)) return;
        m_magHider.hide_cursor();
        m_reassertTick++;
        if (forceProbe || (m_reassertTick % 5u) == 0u) {
            bool anyReset = false;
            for (UINT cid : kCoreSystemCursorIds) {
                HCURSOR hCur = LoadCursorW(nullptr, MAKEINTRESOURCEW(cid));
                if (!hCur) continue;
                ExtractedCursorSprite probe;
                if (extract_cursor_sprite(hCur, 32, 32, probe) && probe.hasVisiblePixels) {
                    anyReset = true;
                    break;
                }
            }
            if (anyReset) {
                // Non-destructive update: only overwrite saved clones for cursors that are currently visible.
                for (UINT id : kSystemCursorIds) {
                    HCURSOR hShared = LoadCursorW(nullptr, MAKEINTRESOURCEW(id));
                    if (!hShared) continue;
                    ExtractedCursorSprite probe;
                    if (!extract_cursor_sprite(hShared, 32, 32, probe) || !probe.hasVisiblePixels) {
                        continue;
                    }
                    HCURSOR hClone = reinterpret_cast<HCURSOR>(CopyImage(hShared, IMAGE_CURSOR, 0, 0, 0));
                    if (!hClone) hClone = CopyIcon(hShared);
                    if (hClone) {
                        auto key = reinterpret_cast<uintptr_t>(hShared);
                        auto itOld = m_savedCursors.find(key);
                        if (itOld != m_savedCursors.end() && itOld->second) {
                            DestroyCursor(itOld->second);
                        }
                        m_savedCursors[key] = hClone;
                    }
                }
                apply_blank_system_cursors_locked();
                m_spriteCache.clear();
                m_epoch.fetch_add(1, std::memory_order_acq_rel);
                DESK2XR_LOG_INFO("[blackout] System cursors reset by OS -> re-blanked");
            }
        }
    }

    bool resolve_cursor_sprite(HCURSOR hLiveCursor, HMONITOR hmon, ExtractedCursorSprite& outSprite) {
        if (!hLiveCursor) return false;
        std::lock_guard<std::mutex> lk(m_mtx);

        HCURSOR srcCursor = hLiveCursor;
        bool isSystem = false;
        UINT matchedSysId = 0;
        for (UINT sysId : kSystemCursorIds) {
            if (LoadCursorW(nullptr, MAKEINTRESOURCEW(sysId)) == hLiveCursor) {
                isSystem = true;
                matchedSysId = sysId;
                break;
            }
        }
        auto itSys = m_savedCursors.find(reinterpret_cast<uintptr_t>(hLiveCursor));
        if (itSys != m_savedCursors.end() && itSys->second) {
            srcCursor = itSys->second;
            isSystem = true;
        }

        UINT dpiX = 96, dpiY = 96;
        query_monitor_dpi_x_y(hmon, dpiX, dpiY);

        int targetW = 32;
        int targetH = 32;
        if (isSystem) {
            int baseSz = query_user_cursor_base_size();
            targetW = std::clamp(MulDiv(baseSz, static_cast<int>(dpiX), 96), 16, 256);
            targetH = targetW;

            ICONINFO ii{};
            if (GetIconInfo(srcCursor, &ii)) {
                BITMAP bm{};
                HBITMAP refBmp = ii.hbmColor ? ii.hbmColor : ii.hbmMask;
                if (refBmp && GetObjectW(refBmp, sizeof(bm), &bm) > 0 && bm.bmWidth > 0) {
                    int nh = ii.hbmColor ? bm.bmHeight : (bm.bmHeight / 2);
                    if (nh > 0) {
                        targetH = std::clamp(MulDiv(targetW, nh, bm.bmWidth), 16, 256);
                    }
                }
                if (ii.hbmMask) DeleteObject(ii.hbmMask);
                if (ii.hbmColor) DeleteObject(ii.hbmColor);
            }
        } else {
            ICONINFO ii{};
            int srcW = 32, srcH = 32;
            if (GetIconInfo(srcCursor, &ii)) {
                BITMAP bm{};
                HBITMAP refBmp = ii.hbmColor ? ii.hbmColor : ii.hbmMask;
                if (refBmp && GetObjectW(refBmp, sizeof(bm), &bm) > 0 && bm.bmWidth > 0) {
                    srcW = bm.bmWidth;
                    srcH = ii.hbmColor ? bm.bmHeight : (bm.bmHeight / 2);
                    if (srcH <= 0) srcH = srcW;
                }
                if (ii.hbmMask) DeleteObject(ii.hbmMask);
                if (ii.hbmColor) DeleteObject(ii.hbmColor);
            }
            UINT sysDpi = 96, sysDpiY = 96;
            query_monitor_dpi_x_y(nullptr, sysDpi, sysDpiY);
            targetW = std::clamp(MulDiv(srcW, static_cast<int>(dpiX), static_cast<int>(sysDpi)), 16, 256);
            targetH = std::clamp(MulDiv(srcH, static_cast<int>(dpiY), static_cast<int>(sysDpiY)), 16, 256);
        }

        SpriteCacheKey key{ reinterpret_cast<uintptr_t>(hLiveCursor), targetW, targetH };
        auto itCache = m_spriteCache.find(key);
        if (itCache != m_spriteCache.end() && itCache->second.hasVisiblePixels) {
            outSprite = itCache->second;
            return true;
        }

        ExtractedCursorSprite spr;
        bool extractOk = extract_cursor_sprite(srcCursor, targetW, targetH, spr);

        if (!m_blanked.load(std::memory_order_acquire) && isSystem && (!extractOk || !spr.hasVisiblePixels)) {
            uint64_t nowMs = GetTickCount64();
            if (nowMs - m_lastAutoHealTickMs >= 5000ULL) {
                m_lastAutoHealTickMs = nowMs;
                DESK2XR_LOG_WARN("[blackout] System cursor id=%u extracted blank -> self-healing via SPI_SETCURSORS",
                                 matchedSysId);
                SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
                m_spriteCache.clear();
                srcCursor = matchedSysId ? LoadCursorW(nullptr, MAKEINTRESOURCEW(matchedSysId)) : hLiveCursor;
                extractOk = extract_cursor_sprite(srcCursor, targetW, targetH, spr);
            }
        }

        if (extractOk && spr.hasVisiblePixels) {
            if (m_spriteCache.size() > 48) {
                m_spriteCache.clear();
            }
            m_spriteCache.emplace(key, spr);
            outSprite = std::move(spr);
            return true;
        }

        // Fallback to IDC_ARROW (32512) so hover/text cursor changes never turn completely invisible.
        HCURSOR arrowLive = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        if (arrowLive && (arrowLive != hLiveCursor || srcCursor != arrowLive)) {
            HCURSOR arrowSrc = arrowLive;
            auto itArrowSaved = m_savedCursors.find(reinterpret_cast<uintptr_t>(arrowLive));
            if (itArrowSaved != m_savedCursors.end() && itArrowSaved->second) {
                arrowSrc = itArrowSaved->second;
            }
            int arrowSz = std::clamp(MulDiv(query_user_cursor_base_size(), static_cast<int>(dpiX), 96), 16, 256);
            SpriteCacheKey arrowKey{ reinterpret_cast<uintptr_t>(arrowLive), arrowSz, arrowSz };
            auto itArrowCache = m_spriteCache.find(arrowKey);
            if (itArrowCache != m_spriteCache.end() && itArrowCache->second.hasVisiblePixels) {
                outSprite = itArrowCache->second;
                return true;
            }
            ExtractedCursorSprite arrowSpr;
            if (extract_cursor_sprite(arrowSrc, arrowSz, arrowSz, arrowSpr) && arrowSpr.hasVisiblePixels) {
                if (m_spriteCache.size() > 48) {
                    m_spriteCache.clear();
                }
                m_spriteCache.emplace(arrowKey, arrowSpr);
                outSprite = std::move(arrowSpr);
                return true;
            }
        }
        return false;
    }

private:
    BlackoutCursorManager() = default;

    static constexpr std::array<UINT, 5> kCoreSystemCursorIds = {
        32512u, 32513u, 32649u, 32644u, 32645u
    };

    static constexpr std::array<UINT, 16> kSystemCursorIds = {
        32512u, 32513u, 32514u, 32515u,
        32516u, 32631u, 32642u, 32643u,
        32644u, 32645u, 32646u, 32648u,
        32649u, 32650u, 32651u, 32671u
    };

    struct SpriteCacheKey {
        uintptr_t handle = 0;
        int w = 0;
        int h = 0;
        bool operator==(const SpriteCacheKey& o) const {
            return handle == o.handle && w == o.w && h == o.h;
        }
    };

    struct SpriteCacheHash {
        size_t operator()(const SpriteCacheKey& k) const {
            size_t h1 = std::hash<uintptr_t>{}(k.handle);
            size_t h2 = std::hash<int>{}(k.w);
            size_t h3 = std::hash<int>{}(k.h);
            return h1 ^ (h2 << 1) ^ (h3 << 2);
        }
    };

    bool clone_all_system_cursors_locked() {
        destroy_saved_cursors_locked();
        for (UINT id : kSystemCursorIds) {
            HCURSOR hShared = LoadCursorW(nullptr, MAKEINTRESOURCEW(id));
            if (!hShared) continue;
            HCURSOR hClone = reinterpret_cast<HCURSOR>(CopyImage(hShared, IMAGE_CURSOR, 0, 0, 0));
            if (!hClone) hClone = CopyIcon(hShared);
            if (hClone) {
                m_savedCursors[reinterpret_cast<uintptr_t>(hShared)] = hClone;
            }
        }
        return !m_savedCursors.empty();
    }

    void destroy_saved_cursors_locked() {
        for (auto& kv : m_savedCursors) {
            if (kv.second) DestroyCursor(kv.second);
        }
        m_savedCursors.clear();
    }

    static void write_blank_reg_state(DWORD blanked, int trails) {
        HKEY hKey = nullptr;
        if (RegCreateKeyExW(
                HKEY_CURRENT_USER,
                L"Software\\Desk2XR",
                0,
                nullptr,
                REG_OPTION_NON_VOLATILE,
                KEY_SET_VALUE,
                nullptr,
                &hKey,
                nullptr) == ERROR_SUCCESS) {
            DWORD t = static_cast<DWORD>(std::max(0, trails));
            RegSetValueExW(hKey, L"CursorBlanked", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&blanked), sizeof(blanked));
            RegSetValueExW(hKey, L"SavedMouseTrails", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&t), sizeof(t));
            RegCloseKey(hKey);
        }
    }

    void spawn_cursor_guard_locked() {
        // Unified crash recovery is handled by Desk2XRHostService (--system-agent) or CrashGuardManager (--crash-guard)
        // whenever the main host singleton is active. Only spawn standalone --cursor-guard if running outside the host.
        HANDLE hSingleton = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\Desk2XRHostSingleton");
        if (hSingleton) {
            CloseHandle(hSingleton);
            return;
        }
        if (m_guardStopEv) {
            SetEvent(m_guardStopEv);
            CloseHandle(m_guardStopEv);
            m_guardStopEv = nullptr;
        }
        DWORD pid = GetCurrentProcessId();
        std::wstring evName = guard_stop_event_name(pid);
        m_guardStopEv = CreateEventW(nullptr, TRUE, FALSE, evName.c_str());
        if (m_guardStopEv) ResetEvent(m_guardStopEv);

        wchar_t exePath[MAX_PATH * 2]{};
        DWORD n = GetModuleFileNameW(nullptr, exePath, ARRAYSIZE(exePath));
        if (n == 0 || n >= ARRAYSIZE(exePath)) return;

        std::wstring cmd = L"\"" + std::wstring(exePath, n) + L"\" --cursor-guard " +
                           std::to_wstring(pid) + L" " + std::to_wstring(std::max(0, m_savedMouseTrails));
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        BOOL ok = CreateProcessW(
            exePath, cmd.data(), nullptr, nullptr, FALSE,
            CREATE_BREAKAWAY_FROM_JOB | CREATE_NO_WINDOW | DETACHED_PROCESS,
            nullptr, nullptr, &si, &pi
        );
        if (!ok) {
            std::wstring cmd2 = L"\"" + std::wstring(exePath, n) + L"\" --cursor-guard " +
                                std::to_wstring(pid) + L" " + std::to_wstring(std::max(0, m_savedMouseTrails));
            ok = CreateProcessW(
                exePath, cmd2.data(), nullptr, nullptr, FALSE,
                CREATE_NO_WINDOW | DETACHED_PROCESS,
                nullptr, nullptr, &si, &pi
            );
        }
        if (ok) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }

    void apply_blank_system_cursors_locked() {
        for (UINT id : kSystemCursorIds) {
            HCURSOR hShared = LoadCursorW(nullptr, MAKEINTRESOURCEW(id));
            if (!hShared) continue;
            HCURSOR hBlank = create_transparent_argb_cursor();
            if (!hBlank) continue;
            if (!SetSystemCursor(hBlank, id)) {
                DestroyCursor(hBlank);
            }
        }
    }

    std::atomic<bool> m_physicalBlackoutActive{ false };
    std::atomic<bool> m_blanked{ false };
    std::atomic<uint64_t> m_epoch{ 1 };
    std::mutex m_mtx;
    MagApiCursorHider m_magHider;
    uint32_t m_reassertTick = 0;
    uint64_t m_lastAutoHealTickMs = 0;
    int m_savedMouseTrails = 0;
    HANDLE m_guardStopEv = nullptr;
    std::unordered_map<uintptr_t, HCURSOR> m_savedCursors;
    std::unordered_map<SpriteCacheKey, ExtractedCursorSprite, SpriteCacheHash> m_spriteCache;
};

inline int run_cursor_guard(DWORD hostPid, int savedTrails) {
    if (hostPid == 0) {
        BlackoutCursorManager::force_restore_system_cursors_os(savedTrails);
        return 0;
    }
    HANDLE hHost = OpenProcess(SYNCHRONIZE, FALSE, hostPid);
    if (!hHost) {
        BlackoutCursorManager::force_restore_system_cursors_os(savedTrails);
        return 0;
    }
    std::wstring evName = BlackoutCursorManager::guard_stop_event_name(hostPid);
    HANDLE hStop = OpenEventW(SYNCHRONIZE, FALSE, evName.c_str());

    DWORD waitRes = WAIT_FAILED;
    if (hStop) {
        HANDLE handles[2] = { hHost, hStop };
        waitRes = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
    } else {
        waitRes = WaitForSingleObject(hHost, INFINITE);
    }

    if (hStop && waitRes == WAIT_OBJECT_0 + 1) {
        CloseHandle(hStop);
        CloseHandle(hHost);
        return 0;
    }

    BlackoutCursorManager::force_restore_system_cursors_os(savedTrails);
    if (hStop) CloseHandle(hStop);
    CloseHandle(hHost);
    return 0;
}

class GpuCursorCompositor {
public:
    ~GpuCursorCompositor() { reset(); }

    void reset() {
        m_alphaSrv = nullptr;
        m_alphaTex = nullptr;
        m_xorSrv = nullptr;
        m_xorTex = nullptr;
        m_cachedRtv = nullptr;
        m_cachedRtvTex = nullptr;
        m_cb = nullptr;
        m_linearSmp = nullptr;
        m_noCullRs = nullptr;
        m_xorBlend = nullptr;
        m_alphaBlend = nullptr;
        m_ps = nullptr;
        m_vs = nullptr;
        m_device = nullptr;
        m_cachedKey = nullptr;
        m_cachedW = 0;
        m_cachedH = 0;
        m_cachedEpoch = 0;
        m_cachedHasXor = false;
        m_initFailed = false;
    }

    bool composite(
        ID3D11Device* dev,
        ID3D11DeviceContext* ctx,
        ID3D11Texture2D* dstTex,
        uint32_t texW,
        uint32_t texH,
        int drawX,
        int drawY,
        HCURSOR cacheKey,
        uint64_t epoch,
        const ExtractedCursorSprite& sprite
    ) {
        if (!dev || !ctx || !dstTex || texW == 0 || texH == 0 || !sprite.hasVisiblePixels ||
            sprite.w <= 0 || sprite.h <= 0) {
            return false;
        }
        if (drawX + sprite.w <= 0 || drawY + sprite.h <= 0 ||
            drawX >= static_cast<int>(texW) || drawY >= static_cast<int>(texH)) {
            return true;
        }

        if (!ensure_pipeline(dev)) return false;
        if (!ensure_sprite_textures(dev, cacheKey, epoch, sprite)) return false;

        if (m_cachedRtvTex != dstTex || !m_cachedRtv) {
            m_cachedRtv = nullptr;
            if (FAILED(dev->CreateRenderTargetView(dstTex, nullptr, m_cachedRtv.put()))) {
                m_cachedRtvTex = nullptr;
                return false;
            }
            m_cachedRtvTex = dstTex;
        }

        const float x0 = (2.0f * static_cast<float>(drawX) / static_cast<float>(texW)) - 1.0f;
        const float x1 = (2.0f * static_cast<float>(drawX + sprite.w) / static_cast<float>(texW)) - 1.0f;
        const float yTop = 1.0f - (2.0f * static_cast<float>(drawY) / static_cast<float>(texH));
        const float yBot = 1.0f - (2.0f * static_cast<float>(drawY + sprite.h) / static_cast<float>(texH));

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(ctx->Map(m_cb.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            auto* f = reinterpret_cast<float*>(mapped.pData);
            f[0] = x0;
            f[1] = yTop;
            f[2] = x1;
            f[3] = yBot;
            ctx->Unmap(m_cb.get(), 0);
        }

        D3D11_VIEWPORT vp{};
        vp.TopLeftX = 0.0f;
        vp.TopLeftY = 0.0f;
        vp.Width = static_cast<float>(texW);
        vp.Height = static_cast<float>(texH);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;

        ID3D11RenderTargetView* rtv = m_cachedRtv.get();
        ID3D11Buffer* cb = m_cb.get();
        ID3D11SamplerState* smp = m_linearSmp.get();

        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        ctx->VSSetShader(m_vs.get(), nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, &cb);
        ctx->PSSetShader(m_ps.get(), nullptr, 0);
        ctx->PSSetSamplers(0, 1, &smp);
        ctx->RSSetState(m_noCullRs.get());
        ctx->RSSetViewports(1, &vp);
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ctx->OMSetDepthStencilState(nullptr, 0);

        const float blendFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        ID3D11ShaderResourceView* aSrv = m_alphaSrv.get();
        ctx->OMSetBlendState(m_alphaBlend.get(), blendFactor, 0xFFFFFFFFu);
        ctx->PSSetShaderResources(0, 1, &aSrv);
        ctx->Draw(4, 0);

        if (m_cachedHasXor && m_xorSrv) {
            ID3D11ShaderResourceView* xSrv = m_xorSrv.get();
            ctx->OMSetBlendState(m_xorBlend.get(), blendFactor, 0xFFFFFFFFu);
            ctx->PSSetShaderResources(0, 1, &xSrv);
            ctx->Draw(4, 0);
        }

        ID3D11ShaderResourceView* nullSrv = nullptr;
        ID3D11RenderTargetView* nullRtv = nullptr;
        ctx->PSSetShaderResources(0, 1, &nullSrv);
        ctx->OMSetRenderTargets(1, &nullRtv, nullptr);
        ctx->OMSetBlendState(nullptr, blendFactor, 0xFFFFFFFFu);
        return true;
    }

private:
    bool ensure_pipeline(ID3D11Device* dev) {
        if (m_device == dev && m_vs && m_ps && m_alphaBlend && m_xorBlend && m_cb && m_noCullRs && m_linearSmp) {
            return true;
        }
        if (m_device != dev) {
            reset();
            m_device = dev;
        } else if (m_initFailed) {
            return false;
        }

        static HMODULE d3dComp = LoadLibraryW(L"d3dcompiler_47.dll");
        using PFN_D3DCompile = HRESULT(WINAPI*)(
            LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*,
            LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**
        );
        static auto pD3DCompile = d3dComp
            ? reinterpret_cast<PFN_D3DCompile>(GetProcAddress(d3dComp, "D3DCompile"))
            : nullptr;
        if (!pD3DCompile) {
            m_initFailed = true;
            return false;
        }

        static const char kVsSrc[] =
            "cbuffer CursorCB : register(b0) { float4 ndcRect; };\n"
            "struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
            "VSOut main(uint id : SV_VertexID) {\n"
            "    float2 uvs[4] = { float2(0,0), float2(1,0), float2(0,1), float2(1,1) };\n"
            "    float2 uv = uvs[id & 3];\n"
            "    float x = lerp(ndcRect.x, ndcRect.z, uv.x);\n"
            "    float y = lerp(ndcRect.y, ndcRect.w, uv.y);\n"
            "    VSOut o;\n"
            "    o.pos = float4(x, y, 0.0f, 1.0f);\n"
            "    o.uv = uv;\n"
            "    return o;\n"
            "}\n";
        static const char kPsSrc[] =
            "Texture2D curTex : register(t0);\n"
            "SamplerState curSmp : register(s0);\n"
            "float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {\n"
            "    return curTex.Sample(curSmp, uv);\n"
            "}\n";

        winrt::com_ptr<ID3DBlob> vsBlob, psBlob, errBlob;
        if (FAILED(pD3DCompile(kVsSrc, sizeof(kVsSrc) - 1, nullptr, nullptr, nullptr, "main", "vs_4_0", 0, 0, vsBlob.put(), errBlob.put())) ||
            FAILED(pD3DCompile(kPsSrc, sizeof(kPsSrc) - 1, nullptr, nullptr, nullptr, "main", "ps_4_0", 0, 0, psBlob.put(), errBlob.put()))) {
            m_initFailed = true;
            return false;
        }
        if (FAILED(dev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, m_vs.put())) ||
            FAILED(dev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, m_ps.put()))) {
            m_initFailed = true;
            return false;
        }

        D3D11_BLEND_DESC abd{};
        abd.RenderTarget[0].BlendEnable = TRUE;
        abd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        abd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        abd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        abd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        abd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        abd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        abd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(dev->CreateBlendState(&abd, m_alphaBlend.put()))) {
            m_initFailed = true;
            return false;
        }

        D3D11_BLEND_DESC xbd{};
        xbd.RenderTarget[0].BlendEnable = TRUE;
        xbd.RenderTarget[0].SrcBlend = D3D11_BLEND_INV_DEST_COLOR;
        xbd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_COLOR;
        xbd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        xbd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
        xbd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        xbd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        xbd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
        if (FAILED(dev->CreateBlendState(&xbd, m_xorBlend.put()))) {
            m_initFailed = true;
            return false;
        }

        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        if (FAILED(dev->CreateRasterizerState(&rd, m_noCullRs.put()))) {
            m_initFailed = true;
            return false;
        }

        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(dev->CreateSamplerState(&sd, m_linearSmp.put()))) {
            m_initFailed = true;
            return false;
        }

        D3D11_BUFFER_DESC cbd{};
        cbd.ByteWidth = 16;
        cbd.Usage = D3D11_USAGE_DYNAMIC;
        cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(dev->CreateBuffer(&cbd, nullptr, m_cb.put()))) {
            m_initFailed = true;
            return false;
        }
        return true;
    }

    bool ensure_sprite_textures(ID3D11Device* dev, HCURSOR cacheKey, uint64_t epoch, const ExtractedCursorSprite& spr) {
        if (m_alphaSrv && m_cachedKey == cacheKey && m_cachedW == spr.w && m_cachedH == spr.h &&
            m_cachedEpoch == epoch && m_cachedHasXor == spr.hasXor) {
            return true;
        }
        m_alphaSrv = nullptr;
        m_alphaTex = nullptr;
        m_xorSrv = nullptr;
        m_xorTex = nullptr;

        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(spr.w);
        td.Height = static_cast<UINT>(spr.h);
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA initAlpha{};
        initAlpha.pSysMem = spr.alphaBgra.data();
        initAlpha.SysMemPitch = static_cast<UINT>(spr.w * 4);
        if (FAILED(dev->CreateTexture2D(&td, &initAlpha, m_alphaTex.put())) ||
            FAILED(dev->CreateShaderResourceView(m_alphaTex.get(), nullptr, m_alphaSrv.put()))) {
            m_alphaSrv = nullptr;
            m_alphaTex = nullptr;
            return false;
        }

        if (spr.hasXor && !spr.xorBgra.empty()) {
            D3D11_SUBRESOURCE_DATA initXor{};
            initXor.pSysMem = spr.xorBgra.data();
            initXor.SysMemPitch = static_cast<UINT>(spr.w * 4);
            if (FAILED(dev->CreateTexture2D(&td, &initXor, m_xorTex.put())) ||
                FAILED(dev->CreateShaderResourceView(m_xorTex.get(), nullptr, m_xorSrv.put()))) {
                m_xorSrv = nullptr;
                m_xorTex = nullptr;
                return false;
            }
        }

        m_cachedKey = cacheKey;
        m_cachedW = spr.w;
        m_cachedH = spr.h;
        m_cachedEpoch = epoch;
        m_cachedHasXor = spr.hasXor;
        return true;
    }

    ID3D11Device* m_device = nullptr;
    bool m_initFailed = false;
    winrt::com_ptr<ID3D11VertexShader> m_vs;
    winrt::com_ptr<ID3D11PixelShader> m_ps;
    winrt::com_ptr<ID3D11BlendState> m_alphaBlend;
    winrt::com_ptr<ID3D11BlendState> m_xorBlend;
    winrt::com_ptr<ID3D11RasterizerState> m_noCullRs;
    winrt::com_ptr<ID3D11SamplerState> m_linearSmp;
    winrt::com_ptr<ID3D11Buffer> m_cb;

    ID3D11Texture2D* m_cachedRtvTex = nullptr;
    winrt::com_ptr<ID3D11RenderTargetView> m_cachedRtv;

    HCURSOR m_cachedKey = nullptr;
    int m_cachedW = 0;
    int m_cachedH = 0;
    uint64_t m_cachedEpoch = 0;
    bool m_cachedHasXor = false;
    winrt::com_ptr<ID3D11Texture2D> m_alphaTex;
    winrt::com_ptr<ID3D11ShaderResourceView> m_alphaSrv;
    winrt::com_ptr<ID3D11Texture2D> m_xorTex;
    winrt::com_ptr<ID3D11ShaderResourceView> m_xorSrv;
};

inline bool test_blackout_cursor_and_band_self_test(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    if (!dev || !ctx) return false;

    HCURSOR hArrow = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    HCURSOR hIbeam = LoadCursorW(nullptr, MAKEINTRESOURCEW(32513));
    HCURSOR hHand = LoadCursorW(nullptr, MAKEINTRESOURCEW(32649));
    if (!hArrow || !hIbeam || !hHand) return false;

    ExtractedCursorSprite arrowSpr, ibeamSpr, handSpr;
    if (!extract_cursor_sprite(hArrow, 32, 32, arrowSpr) || !arrowSpr.hasVisiblePixels) {
        std::fprintf(stderr, "FAIL [blackout]: IDC_ARROW extract failed\n");
        return false;
    }
    if (!extract_cursor_sprite(hIbeam, 32, 32, ibeamSpr) || !ibeamSpr.hasXor) {
        std::fprintf(stderr, "FAIL [blackout]: IDC_IBEAM XOR extract failed (hasXor=%d)\n", ibeamSpr.hasXor ? 1 : 0);
        return false;
    }
    if (!extract_cursor_sprite(hHand, 32, 32, handSpr) || !handSpr.hasVisiblePixels) {
        std::fprintf(stderr, "FAIL [blackout]: IDC_HAND extract failed\n");
        return false;
    }

    const uint32_t kW = 128, kH = 128;
    std::vector<uint32_t> bg(static_cast<size_t>(kW) * kH, 0xFFE0E0E0u);
    D3D11_TEXTURE2D_DESC td{};
    td.Width = kW;
    td.Height = kH;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;

    D3D11_SUBRESOURCE_DATA initBg{};
    initBg.pSysMem = bg.data();
    initBg.SysMemPitch = kW * 4;

    winrt::com_ptr<ID3D11Texture2D> rtTex;
    if (FAILED(dev->CreateTexture2D(&td, &initBg, rtTex.put()))) return false;

    GpuCursorCompositor comp;
    if (!comp.composite(dev, ctx, rtTex.get(), kW, kH, 16, 16, hArrow, 1, arrowSpr) ||
        !comp.composite(dev, ctx, rtTex.get(), kW, kH, 80, 16, hIbeam, 1, ibeamSpr)) {
        std::fprintf(stderr, "FAIL [blackout]: GpuCursorCompositor composite failed\n");
        return false;
    }

    D3D11_TEXTURE2D_DESC sd = td;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    winrt::com_ptr<ID3D11Texture2D> stgTex;
    if (FAILED(dev->CreateTexture2D(&sd, nullptr, stgTex.put()))) return false;
    ctx->CopyResource(stgTex.get(), rtTex.get());

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(stgTex.get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;
    auto readPx = [&](uint32_t x, uint32_t y) -> uint32_t {
        const auto* row = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(mapped.pData) + y * mapped.RowPitch);
        return row[x];
    };

    bool cornerOk = (readPx(2, 2) == 0xFFE0E0E0u);
    bool arrowChanged = false;
    for (uint32_t y = 16; y < 48 && !arrowChanged; ++y) {
        for (uint32_t x = 16; x < 48; ++x) {
            if (readPx(x, y) != 0xFFE0E0E0u) {
                arrowChanged = true;
                break;
            }
        }
    }
    bool xorInverted = false;
    for (uint32_t y = 16; y < 48 && !xorInverted; ++y) {
        for (uint32_t x = 80; x < 112; ++x) {
            if (readPx(x, y) == 0xFF1F1F1Fu) {
                xorInverted = true;
                break;
            }
        }
    }
    ctx->Unmap(stgTex.get(), 0);
    if (!cornerOk || !arrowChanged || !xorInverted) {
        std::fprintf(stderr, "FAIL [blackout]: GPU cursor readback corner=%d arrow=%d xor=%d\n",
                     cornerOk ? 1 : 0, arrowChanged ? 1 : 0, xorInverted ? 1 : 0);
        return false;
    }

    using PFN_CreateWindowInBand = HWND(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID, DWORD);
    using PFN_GetWindowBand = BOOL(WINAPI*)(HWND, DWORD*);
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    auto pCreateBand = reinterpret_cast<PFN_CreateWindowInBand>(GetProcAddress(u32, "CreateWindowInBand"));
    auto pGetBand = reinterpret_cast<PFN_GetWindowBand>(GetProcAddress(u32, "GetWindowBand"));
    if (!pCreateBand || !pGetBand) {
        std::fprintf(stderr, "FAIL [blackout]: CreateWindowInBand / GetWindowBand missing\n");
        return false;
    }
    HWND hw = pCreateBand(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
        L"Static", L"", WS_POPUP, -32000, -32000, 4, 4,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr, 16u
    );
    if (!hw) {
        std::fprintf(stderr, "FAIL [blackout]: CreateWindowInBand(Band=16) err=%lu\n", GetLastError());
        return false;
    }
    SetLayeredWindowAttributes(hw, 0, 255, LWA_ALPHA);
    DWORD band = 0;
    pGetBand(hw, &band);
    BOOL wdaOk = SetWindowDisplayAffinity(hw, 0x00000011u);
    DWORD actualAff = 0;
    BOOL getWdaOk = GetWindowDisplayAffinity(hw, &actualAff);
    DestroyWindow(hw);

    if (band != 16u || !wdaOk || !getWdaOk || actualAff != 0x00000011u) {
        std::fprintf(stderr, "FAIL [blackout]: Band16=%lu wdaOk=%d aff=0x%lX\n", band, wdaOk ? 1 : 0, actualAff);
        return false;
    }

    if (!MagApiCursorHider::is_supported()) {
        std::fprintf(stderr, "FAIL [blackout]: Magnification.dll MagShowSystemCursor unavailable\n");
        return false;
    }
    HCURSOR hBlankTest = create_transparent_argb_cursor();
    if (!hBlankTest) {
        std::fprintf(stderr, "FAIL [blackout]: create_transparent_argb_cursor failed\n");
        return false;
    }
    ExtractedCursorSprite blankSpr;
    bool blankOk = extract_cursor_sprite(hBlankTest, 32, 32, blankSpr) && !blankSpr.hasVisiblePixels;
    ExtractedCursorSprite fallbackSpr;
    bool fallbackOk = BlackoutCursorManager::instance().resolve_cursor_sprite(hBlankTest, nullptr, fallbackSpr) &&
                      fallbackSpr.hasVisiblePixels;
    DestroyCursor(hBlankTest);
    if (!blankOk) {
        std::fprintf(stderr, "FAIL [blackout]: blank ARGB cursor sprite was not transparent\n");
        return false;
    }
    if (!fallbackOk) {
        std::fprintf(stderr, "FAIL [blackout]: blank cursor did not fall back to IDC_ARROW\n");
        return false;
    }
    return true;
}

} // namespace desk2xr
