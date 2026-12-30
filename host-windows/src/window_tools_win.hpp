#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <propsys.h>
#include <shobjidl.h>
#include <UIAutomation.h>
#include <winrt/base.h>

#include "clipboard_win.hpp"
#include "text_json_win.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cwctype>
#include <functional>
#include <list>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace desk2xr {

namespace window_tools_detail {

inline std::wstring to_lower_wide(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return s;
}

inline std::wstring query_process_image_path_w(DWORD pid) {
    if (pid == 0) return {};
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return {};
    wchar_t buf[MAX_PATH * 2]{};
    DWORD size = static_cast<DWORD>(sizeof(buf) / sizeof(buf[0]));
    std::wstring full;
    if (QueryFullProcessImageNameW(hProc, 0, buf, &size)) {
        full.assign(buf, size);
    }
    CloseHandle(hProc);
    return full;
}

inline std::wstring wide_basename(const std::wstring& full) {
    size_t pos = full.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? full : full.substr(pos + 1);
}

inline std::wstring resolve_window_exe_path_w(HWND hwnd, DWORD& outEffectivePid) {
    DWORD ownerPid = 0;
    GetWindowThreadProcessId(hwnd, &ownerPid);
    outEffectivePid = ownerPid;
    std::wstring exePath = query_process_image_path_w(ownerPid);
    if (to_lower_wide(wide_basename(exePath)) == L"applicationframehost.exe") {
        struct ChildSearchCtx {
            DWORD hostPid = 0;
            DWORD foundPid = 0;
            std::wstring foundPath;
        } ctx{ ownerPid, 0, {} };
        EnumChildWindows(hwnd, [](HWND child, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<ChildSearchCtx*>(lp);
            DWORD cpid = 0;
            GetWindowThreadProcessId(child, &cpid);
            if (cpid != 0 && cpid != c->hostPid) {
                std::wstring p = query_process_image_path_w(cpid);
                if (!p.empty() && to_lower_wide(wide_basename(p)) != L"applicationframehost.exe") {
                    c->foundPid = cpid;
                    c->foundPath = std::move(p);
                    return FALSE;
                }
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));
        if (!ctx.foundPath.empty()) {
            outEffectivePid = ctx.foundPid;
            exePath = std::move(ctx.foundPath);
        }
    }
    return exePath;
}

inline std::wstring query_hwnd_aumid_prop_w(HWND hwnd) {
    if (!hwnd) return {};
    using FnSHGetPropertyStoreForWindow = HRESULT(WINAPI*)(HWND, REFIID, void**);
    static FnSHGetPropertyStoreForWindow fn = reinterpret_cast<FnSHGetPropertyStoreForWindow>(
        GetProcAddress(GetModuleHandleW(L"shell32.dll"), "SHGetPropertyStoreForWindow"));
    if (!fn) return {};
    winrt::com_ptr<IPropertyStore> pps;
    if (FAILED(fn(hwnd, IID_PPV_ARGS(pps.put()))) || !pps) return {};
    static const PROPERTYKEY kPkeyAppUserModelId = {
        {0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}},
        5
    };
    PROPVARIANT pv{};
    PropVariantInit(&pv);
    std::wstring out;
    if (SUCCEEDED(pps->GetValue(kPkeyAppUserModelId, &pv))) {
        if ((pv.vt == VT_LPWSTR || pv.vt == VT_BSTR) && pv.pwszVal && pv.pwszVal[0] != L'\0') {
            out = pv.pwszVal;
        }
    }
    PropVariantClear(&pv);
    return out;
}

inline std::wstring query_process_aumid_w(DWORD pid) {
    if (pid == 0) return {};
    using FnGetApplicationUserModelId = LONG(WINAPI*)(HANDLE, UINT32*, PWSTR);
    static FnGetApplicationUserModelId fn = reinterpret_cast<FnGetApplicationUserModelId>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetApplicationUserModelId"));
    if (!fn) return {};
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return {};
    UINT32 len = 0;
    LONG rc = fn(hProc, &len, nullptr);
    std::wstring out;
    if (rc == ERROR_INSUFFICIENT_BUFFER && len > 1 && len <= 1024) {
        std::wstring buf(len, L'\0');
        if (fn(hProc, &len, buf.data()) == ERROR_SUCCESS) {
            size_t nul = buf.find(L'\0');
            if (nul != std::wstring::npos) buf.resize(nul);
            out = std::move(buf);
        }
    }
    CloseHandle(hProc);
    return out;
}

inline std::wstring resolve_window_aumid_w(HWND hwnd, DWORD effectivePid) {
    std::wstring aumid = query_hwnd_aumid_prop_w(hwnd);
    if (!aumid.empty()) return aumid;

    struct ChildAumidCtx {
        std::wstring found;
    } ctx{};
    EnumChildWindows(hwnd, [](HWND child, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<ChildAumidCtx*>(lp);
        std::wstring a = query_hwnd_aumid_prop_w(child);
        if (!a.empty()) {
            c->found = std::move(a);
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    if (!ctx.found.empty()) return ctx.found;

    if (effectivePid != 0) {
        aumid = query_process_aumid_w(effectivePid);
        if (!aumid.empty()) return aumid;
    }
    DWORD ownerPid = 0;
    GetWindowThreadProcessId(hwnd, &ownerPid);
    if (ownerPid != 0 && ownerPid != effectivePid) {
        aumid = query_process_aumid_w(ownerPid);
        if (!aumid.empty()) return aumid;
    }
    return {};
}

inline bool render_hbitmap_to_topdown_bgra(HBITMAP hbm, int targetPx, std::vector<uint8_t>& outBgra) {
    outBgra.clear();
    if (!hbm || targetPx <= 0) return false;
    BITMAP bm{};
    if (GetObjectW(hbm, sizeof(bm), &bm) <= 0 || bm.bmWidth <= 0 || bm.bmHeight <= 0) {
        return false;
    }
    const int srcW = static_cast<int>(bm.bmWidth);
    const int srcH = static_cast<int>(std::abs(bm.bmHeight));
    if (srcW <= 0 || srcH <= 0 || srcW > 4096 || srcH > 4096) return false;

    HDC screenDc = GetDC(nullptr);
    if (!screenDc) return false;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = srcW;
    bmi.bmiHeader.biHeight = -srcH; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    const size_t srcBytes = static_cast<size_t>(srcW) * static_cast<size_t>(srcH) * 4u;
    std::vector<uint8_t> srcBgra(srcBytes, 0u);
    int lines = GetDIBits(screenDc, hbm, 0, static_cast<UINT>(srcH), srcBgra.data(), &bmi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, screenDc);
    if (lines != srcH) return false;

    bool anyAlpha = false;
    bool anyRgb = false;
    for (size_t i = 0; i < srcBytes; i += 4u) {
        if (srcBgra[i + 3] != 0) {
            anyAlpha = true;
            break;
        }
        if (srcBgra[i] != 0 || srcBgra[i + 1] != 0 || srcBgra[i + 2] != 0) {
            anyRgb = true;
        }
    }
    if (!anyAlpha) {
        if (!anyRgb) return false;
        for (size_t i = 0; i < srcBytes; i += 4u) {
            if (srcBgra[i] != 0 || srcBgra[i + 1] != 0 || srcBgra[i + 2] != 0) {
                srcBgra[i + 3] = 255u;
            }
        }
    }

    if (srcW == targetPx && srcH == targetPx) {
        outBgra = std::move(srcBgra);
        return true;
    }

    const size_t dstBytes = static_cast<size_t>(targetPx) * static_cast<size_t>(targetPx) * 4u;
    outBgra.assign(dstBytes, 0u);
    Gdiplus::Bitmap srcBmp(srcW, srcH, srcW * 4, PixelFormat32bppARGB, srcBgra.data());
    Gdiplus::Bitmap dstBmp(targetPx, targetPx, targetPx * 4, PixelFormat32bppARGB, outBgra.data());
    if (srcBmp.GetLastStatus() != Gdiplus::Ok || dstBmp.GetLastStatus() != Gdiplus::Ok) {
        outBgra.clear();
        return false;
    }
    Gdiplus::Graphics g(&dstBmp);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));
    const double scale = std::min(
        static_cast<double>(targetPx) / static_cast<double>(srcW),
        static_cast<double>(targetPx) / static_cast<double>(srcH));
    const int drawW = std::max(1, static_cast<int>(std::lround(static_cast<double>(srcW) * scale)));
    const int drawH = std::max(1, static_cast<int>(std::lround(static_cast<double>(srcH) * scale)));
    const int drawX = (targetPx - drawW) / 2;
    const int drawY = (targetPx - drawH) / 2;
    g.DrawImage(&srcBmp, drawX, drawY, drawW, drawH);

    bool ok = false;
    for (size_t i = 0; i < dstBytes; i += 4u) {
        if (outBgra[i + 3] != 0) {
            ok = true;
            break;
        }
    }
    if (!ok) outBgra.clear();
    return ok;
}

inline bool extract_shell_parsing_name_icon_png(
    const std::wstring& parsingName,
    int targetPx,
    std::vector<uint8_t>& outPng
) {
    outPng.clear();
    if (parsingName.empty() || targetPx <= 0) return false;

    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool needUninit = (hrCo == S_OK || hrCo == S_FALSE);
    struct CoGuard {
        bool active;
        ~CoGuard() {
            if (active) CoUninitialize();
        }
    } guard{ needUninit };

    winrt::com_ptr<IShellItemImageFactory> factory;
    if (FAILED(SHCreateItemFromParsingName(parsingName.c_str(), nullptr, IID_PPV_ARGS(factory.put()))) || !factory) {
        return false;
    }

    HBITMAP hbm = nullptr;
    SIZE sz{ targetPx, targetPx };
    HRESULT hr = factory->GetImage(sz, SIIGBF_RESIZETOFIT | SIIGBF_ICONONLY, &hbm);
    if (FAILED(hr) || !hbm) {
        hbm = nullptr;
        hr = factory->GetImage(sz, SIIGBF_BIGGERSIZEOK | SIIGBF_ICONONLY, &hbm);
    }
    if (FAILED(hr) || !hbm) {
        if (hbm) DeleteObject(hbm);
        return false;
    }

    std::vector<uint8_t> bgra;
    bool bgraOk = render_hbitmap_to_topdown_bgra(hbm, targetPx, bgra);
    DeleteObject(hbm);
    if (!bgraOk) return false;
    return encode_bgra_to_png_bytes(targetPx, targetPx, bgra.data(), true, outPng);
}

inline bool render_hicon_to_topdown_bgra(HICON hIcon, int targetPx, std::vector<uint8_t>& outBgra) {
    outBgra.clear();
    if (!hIcon || targetPx <= 0) return false;

    HDC screenDc = GetDC(nullptr);
    if (!screenDc) return false;
    HDC memDc = CreateCompatibleDC(screenDc);
    if (!memDc) {
        ReleaseDC(nullptr, screenDc);
        return false;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = targetPx;
    bmi.bmiHeader.biHeight = -targetPx; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hDib = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hDib || !bits) {
        if (hDib) DeleteObject(hDib);
        DeleteDC(memDc);
        ReleaseDC(nullptr, screenDc);
        return false;
    }

    const size_t totalBytes = static_cast<size_t>(targetPx) * static_cast<size_t>(targetPx) * 4u;
    std::memset(bits, 0, totalBytes);
    HGDIOBJ oldObj = SelectObject(memDc, hDib);
    BOOL drawn = DrawIconEx(memDc, 0, 0, hIcon, targetPx, targetPx, 0, nullptr, DI_NORMAL);
    GdiFlush();

    bool ok = false;
    if (drawn) {
        outBgra.resize(totalBytes);
        std::memcpy(outBgra.data(), bits, totalBytes);

        bool anyAlpha = false;
        bool anyRgb = false;
        for (size_t i = 0; i < totalBytes; i += 4u) {
            if (outBgra[i + 3] != 0) {
                anyAlpha = true;
                break;
            }
            if (outBgra[i] != 0 || outBgra[i + 1] != 0 || outBgra[i + 2] != 0) {
                anyRgb = true;
            }
        }
        if (!anyAlpha && anyRgb) {
            ICONINFO ii{};
            bool maskApplied = false;
            if (GetIconInfo(hIcon, &ii)) {
                if (ii.hbmMask) {
                    BITMAP bmMask{};
                    if (GetObjectW(ii.hbmMask, sizeof(bmMask), &bmMask) > 0 && bmMask.bmWidth > 0 && bmMask.bmHeight > 0) {
                        const int mW = targetPx;
                        const int mH = targetPx;
                        HDC maskDc = CreateCompatibleDC(screenDc);
                        if (maskDc) {
                            void* maskBits = nullptr;
                            HBITMAP hMaskDib = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &maskBits, nullptr, 0);
                            if (hMaskDib && maskBits) {
                                std::memset(maskBits, 0xFF, totalBytes);
                                HGDIOBJ oldMask = SelectObject(maskDc, hMaskDib);
                                if (DrawIconEx(maskDc, 0, 0, hIcon, mW, mH, 0, nullptr, DI_MASK)) {
                                    GdiFlush();
                                    const auto* mpx = static_cast<const uint8_t*>(maskBits);
                                    for (size_t i = 0; i < totalBytes; i += 4u) {
                                        const bool transparent = (mpx[i] != 0 && mpx[i + 1] != 0 && mpx[i + 2] != 0);
                                        outBgra[i + 3] = transparent ? 0u : 255u;
                                    }
                                    maskApplied = true;
                                }
                                SelectObject(maskDc, oldMask);
                                DeleteObject(hMaskDib);
                            }
                            DeleteDC(maskDc);
                        }
                    }
                }
                if (ii.hbmColor) DeleteObject(ii.hbmColor);
                if (ii.hbmMask) DeleteObject(ii.hbmMask);
            }
            if (!maskApplied) {
                for (size_t i = 0; i < totalBytes; i += 4u) {
                    if (outBgra[i] != 0 || outBgra[i + 1] != 0 || outBgra[i + 2] != 0) {
                        outBgra[i + 3] = 255u;
                    }
                }
            }
        }
        for (size_t i = 0; i < totalBytes; i += 4u) {
            if (outBgra[i + 3] != 0) {
                ok = true;
                break;
            }
        }
    }

    SelectObject(memDc, oldObj);
    DeleteObject(hDib);
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
    if (!ok) outBgra.clear();
    return ok;
}

class WindowIconPngCache {
public:
    static constexpr size_t kMaxEntries = 128u;

    bool get(const std::string& key, std::vector<uint8_t>& outPng) {
        std::lock_guard<std::mutex> lock(m_mtx);
        auto it = m_map.find(key);
        if (it == m_map.end()) return false;
        m_lru.splice(m_lru.begin(), m_lru, it->second.lruIt);
        outPng = it->second.png;
        return !outPng.empty();
    }

    void put(const std::string& key, const std::vector<uint8_t>& png) {
        if (key.empty() || png.empty()) return;
        std::lock_guard<std::mutex> lock(m_mtx);
        auto it = m_map.find(key);
        if (it != m_map.end()) {
            it->second.png = png;
            m_lru.splice(m_lru.begin(), m_lru, it->second.lruIt);
            return;
        }
        if (m_lru.size() >= kMaxEntries) {
            const std::string evictKey = m_lru.back();
            m_lru.pop_back();
            m_map.erase(evictKey);
        }
        m_lru.push_front(key);
        m_map.emplace(key, Entry{ png, m_lru.begin() });
    }

private:
    struct Entry {
        std::vector<uint8_t> png;
        std::list<std::string>::iterator lruIt;
    };
    std::mutex m_mtx;
    std::list<std::string> m_lru;
    std::unordered_map<std::string, Entry> m_map;
};

inline WindowIconPngCache& icon_png_cache() {
    static WindowIconPngCache cache;
    return cache;
}

inline RECT query_visible_window_rect(HWND hwnd) {
    RECT rc{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)))) {
        GetWindowRect(hwnd, &rc);
    }
    return rc;
}

inline DWORD query_parent_pid_cached(DWORD pid) {
    if (pid == 0) return 0;
    const uint64_t nowMs = GetTickCount64();
    static std::mutex s_mtx;
    static std::unordered_map<DWORD, std::pair<DWORD, uint64_t>> s_cache;
    {
        std::lock_guard<std::mutex> lk(s_mtx);
        auto it = s_cache.find(pid);
        if (it != s_cache.end() && (nowMs - it->second.second) < 5000ULL) {
            return it->second.first;
        }
    }
    struct ProcBasicInfo {
        PVOID Reserved1;
        PVOID PebBaseAddress;
        PVOID Reserved2[2];
        ULONG_PTR UniqueProcessId;
        ULONG_PTR InheritedFromUniqueProcessId;
    };
    using NtQueryInfoProcFn = LONG(NTAPI*)(HANDLE, UINT, PVOID, ULONG, PULONG);
    static NtQueryInfoProcFn s_ntQuery = reinterpret_cast<NtQueryInfoProcFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess")
    );
    DWORD parentPid = 0;
    if (s_ntQuery) {
        HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (hProc) {
            ProcBasicInfo pbi{};
            ULONG retLen = 0;
            if (s_ntQuery(hProc, 0u, &pbi, sizeof(pbi), &retLen) >= 0) {
                parentPid = static_cast<DWORD>(pbi.InheritedFromUniqueProcessId);
            }
            CloseHandle(hProc);
        }
    }
    {
        std::lock_guard<std::mutex> lk(s_mtx);
        if (s_cache.size() > 512) s_cache.clear();
        s_cache[pid] = { parentPid, nowMs };
    }
    return parentPid;
}

inline bool has_same_pid_main_window_between(HWND topPopup, HWND targetHwnd, DWORD targetPid) {
    if (!topPopup || !targetHwnd || targetPid == 0) return false;
    int steps = 0;
    for (HWND cur = GetWindow(topPopup, GW_HWNDNEXT);
         cur && cur != targetHwnd && steps < 160;
         cur = GetWindow(cur, GW_HWNDNEXT), ++steps) {
        if (!IsWindowVisible(cur) || IsIconic(cur)) continue;
        DWORD clk = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(cur, DWMWA_CLOAKED, &clk, sizeof(clk))) && clk != 0) continue;
        DWORD pid = 0;
        GetWindowThreadProcessId(cur, &pid);
        if (pid != targetPid) continue;
        if (GetWindow(cur, GW_OWNER) != nullptr) continue;
        const LONG_PTR st = GetWindowLongPtrW(cur, GWL_STYLE);
        const LONG_PTR ex = GetWindowLongPtrW(cur, GWL_EXSTYLE);
        if (((ex & WS_EX_APPWINDOW) != 0) || ((st & WS_CAPTION) == WS_CAPTION)) {
            return true;
        }
    }
    return false;
}

} // namespace window_tools_detail

inline bool extract_window_icon_png(HWND hwnd, int targetPx, std::vector<uint8_t>& outPng) {
    outPng.clear();
    if (!hwnd || !IsWindow(hwnd)) return false;
    targetPx = std::clamp(targetPx, 32, 128);

    DWORD effectivePid = 0;
    const std::wstring exePathW = window_tools_detail::resolve_window_exe_path_w(hwnd, effectivePid);
    const std::wstring aumidW = window_tools_detail::resolve_window_aumid_w(hwnd, effectivePid);

    HICON hPerWindowIcon = nullptr;
    DWORD_PTR msgRes = 0;
    if (SendMessageTimeoutW(hwnd, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 35, &msgRes) && msgRes != 0) {
        hPerWindowIcon = reinterpret_cast<HICON>(msgRes);
    }

    std::string cacheKey;
    if (hPerWindowIcon) {
        cacheKey = "hicon:" + std::to_string(reinterpret_cast<uintptr_t>(hPerWindowIcon)) +
                   "|" + std::to_string(targetPx);
    } else if (!aumidW.empty()) {
        cacheKey = "aumid:" + wide_to_utf8(window_tools_detail::to_lower_wide(aumidW)) +
                   "|" + std::to_string(targetPx);
    } else if (!exePathW.empty()) {
        cacheKey = "exe:" + wide_to_utf8(window_tools_detail::to_lower_wide(exePathW)) +
                   "|" + std::to_string(targetPx);
    }
    if (!cacheKey.empty() && window_tools_detail::icon_png_cache().get(cacheKey, outPng)) {
        return true;
    }

    auto tryRender = [&](HICON hIcon, bool ownsIcon) -> bool {
        if (!hIcon) return false;
        std::vector<uint8_t> bgra;
        bool ok = window_tools_detail::render_hicon_to_topdown_bgra(hIcon, targetPx, bgra);
        if (ownsIcon) DestroyIcon(hIcon);
        if (!ok) return false;
        return encode_bgra_to_png_bytes(targetPx, targetPx, bgra.data(), true, outPng);
    };

    bool ok = false;
    // 1. Per-window ICON_BIG
    if (hPerWindowIcon) {
        ok = tryRender(hPerWindowIcon, false);
    }
    // 2. UWP / MSIX / Store app high-res icon via shell:AppsFolder\<AUMID>
    if (!ok && !aumidW.empty()) {
        ok = window_tools_detail::extract_shell_parsing_name_icon_png(
            L"shell:AppsFolder\\" + aumidW, targetPx, outPng);
    }
    // 3. Native targetPx icon from EXE resources (crisp 64x64+)
    if (!ok && !exePathW.empty()) {
        HICON hExtracted = nullptr;
        UINT iconId = 0;
        UINT extracted = PrivateExtractIconsW(exePathW.c_str(), 0, targetPx, targetPx, &hExtracted, &iconId, 1, LR_DEFAULTCOLOR);
        if (extracted >= 1 && hExtracted) {
            ok = tryRender(hExtracted, true);
        }
    }
    // 4. Window class large icon
    if (!ok) {
        HICON hCls = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICON));
        if (hCls) ok = tryRender(hCls, false);
    }
    // 5. Shell item / file icon fallback
    if (!ok && !exePathW.empty()) {
        ok = window_tools_detail::extract_shell_parsing_name_icon_png(exePathW, targetPx, outPng);
    }
    if (!ok && !exePathW.empty()) {
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(exePathW.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon) {
            ok = tryRender(sfi.hIcon, true);
        }
    }
    // 6. Small icon fallbacks
    if (!ok) {
        DWORD_PTR smRes = 0;
        if (SendMessageTimeoutW(hwnd, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 35, &smRes) && smRes != 0) {
            ok = tryRender(reinterpret_cast<HICON>(smRes), false);
        }
    }
    if (!ok) {
        DWORD_PTR smRes = 0;
        if (SendMessageTimeoutW(hwnd, WM_GETICON, ICON_SMALL, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 35, &smRes) && smRes != 0) {
            ok = tryRender(reinterpret_cast<HICON>(smRes), false);
        }
    }
    if (!ok) {
        HICON hClsSm = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICONSM));
        if (hClsSm) ok = tryRender(hClsSm, false);
    }

    if (ok && !cacheKey.empty()) {
        window_tools_detail::icon_png_cache().put(cacheKey, outPng);
    }
    return ok;
}

namespace window_tools_detail {

inline std::wstring utf8_to_wide_local(const std::string& s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

inline std::wstring strip_pinned_and_running_suffix_w(std::wstring raw) {
    while (!raw.empty() && (raw.back() == L' ' || raw.back() == L'\t' || raw.back() == L'\r' || raw.back() == L'\n')) {
        raw.pop_back();
    }
    static const wchar_t* kTrailingTokens[] = {
        L" 固定済み",
        L" - 固定済み",
        L", 固定済み",
        L" - Pinned",
        L", Pinned",
        L", pinned",
        L" - pinned",
        L" Pinned"
    };
    for (const wchar_t* tok : kTrailingTokens) {
        std::wstring t(tok);
        if (raw.size() > t.size() && raw.compare(raw.size() - t.size(), t.size(), t) == 0) {
            raw.resize(raw.size() - t.size());
            break;
        }
    }
    size_t dashPos = raw.find(L" - ");
    if (dashPos != std::wstring::npos && dashPos > 0) {
        raw.resize(dashPos);
    }
    while (!raw.empty() && (raw.back() == L' ' || raw.back() == L'\t')) {
        raw.pop_back();
    }
    return raw;
}

inline std::wstring resolve_taskbar_appid_exe_or_target_w(const std::wstring& appIdW) {
    if (appIdW.empty()) return {};
    if (appIdW.size() >= 38 && appIdW[0] == L'{') {
        size_t closeBrace = appIdW.find(L'}');
        if (closeBrace == 37) {
            std::wstring guidStr = appIdW.substr(0, 38);
            KNOWNFOLDERID kfid{};
            if (SUCCEEDED(IIDFromString(guidStr.c_str(), &kfid))) {
                PWSTR baseDir = nullptr;
                if (SUCCEEDED(SHGetKnownFolderPath(kfid, 0, nullptr, &baseDir)) && baseDir) {
                    std::wstring full(baseDir);
                    CoTaskMemFree(baseDir);
                    if (closeBrace + 1 < appIdW.size()) {
                        std::wstring rest = appIdW.substr(closeBrace + 1);
                        if (!full.empty() && full.back() != L'\\' && !rest.empty() && rest[0] != L'\\') {
                            full.push_back(L'\\');
                        }
                        full += rest;
                    }
                    if (GetFileAttributesW(full.c_str()) != INVALID_FILE_ATTRIBUTES) {
                        return full;
                    }
                }
            }
        }
    }
    if (appIdW.size() >= 3 && std::iswalpha(appIdW[0]) && appIdW[1] == L':' && (appIdW[2] == L'\\' || appIdW[2] == L'/')) {
        if (GetFileAttributesW(appIdW.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return appIdW;
        }
    }
    return {};
}

inline std::wstring query_parsing_name_aumid_w(const std::wstring& parsingPathW) {
    if (parsingPathW.empty()) return {};
    winrt::com_ptr<IPropertyStore> pps;
    if (FAILED(SHGetPropertyStoreFromParsingName(parsingPathW.c_str(), nullptr, GPS_DEFAULT, IID_PPV_ARGS(pps.put()))) || !pps) {
        return {};
    }
    static const PROPERTYKEY kPkeyAppUserModelId = {
        {0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}},
        5
    };
    PROPVARIANT pv{};
    PropVariantInit(&pv);
    std::wstring out;
    if (SUCCEEDED(pps->GetValue(kPkeyAppUserModelId, &pv))) {
        if ((pv.vt == VT_LPWSTR || pv.vt == VT_BSTR) && pv.pwszVal && pv.pwszVal[0] != L'\0') {
            out = pv.pwszVal;
        }
    }
    PropVariantClear(&pv);
    return out;
}

inline std::wstring find_pinned_taskbar_lnk_for_app_w(
    const std::wstring& appIdW,
    const std::wstring& fallbackNameW,
    std::wstring& outStemName
) {
    outStemName.clear();
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool needUninit = (hrCo == S_OK || hrCo == S_FALSE);
    struct CoGuard {
        bool active;
        ~CoGuard() { if (active) CoUninitialize(); }
    } guard{ needUninit };

    PWSTR roaming = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming)) || !roaming) {
        return {};
    }
    std::wstring dir(roaming);
    CoTaskMemFree(roaming);
    dir += L"\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar";

    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileW((dir + L"\\*.lnk").c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return {};

    const std::wstring targetAppLower = to_lower_wide(appIdW);
    const std::wstring cleanNameLower = to_lower_wide(strip_pinned_and_running_suffix_w(fallbackNameW));
    std::wstring fallbackMatchPath;
    std::wstring fallbackMatchStem;
    std::wstring exactMatchPath;
    std::wstring exactMatchStem;

    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring fname(fd.cFileName);
        if (fname.size() <= 4) continue;
        std::wstring stem = fname.substr(0, fname.size() - 4);
        std::wstring fullPath = dir + L"\\" + fname;

        if (!targetAppLower.empty()) {
            std::wstring lnkAumid = to_lower_wide(query_parsing_name_aumid_w(fullPath));
            if (!lnkAumid.empty() && lnkAumid == targetAppLower) {
                exactMatchPath = fullPath;
                exactMatchStem = stem;
                break;
            }
        }
        std::wstring stemLower = to_lower_wide(stem);
        if (fallbackMatchPath.empty() && !cleanNameLower.empty() &&
            (stemLower == cleanNameLower ||
             (cleanNameLower.size() >= 3 && stemLower.find(cleanNameLower) != std::wstring::npos) ||
             (stemLower.size() >= 3 && cleanNameLower.find(stemLower) != std::wstring::npos))) {
            fallbackMatchPath = fullPath;
            fallbackMatchStem = stem;
        }
    } while (FindNextFileW(hFind, &fd));

    FindClose(hFind);
    if (!exactMatchPath.empty()) {
        outStemName = exactMatchStem;
        return exactMatchPath;
    }
    if (!fallbackMatchPath.empty()) {
        outStemName = fallbackMatchStem;
        return fallbackMatchPath;
    }
    return {};
}

inline std::wstring query_shell_display_name_w(const std::wstring& parsingNameW) {
    if (parsingNameW.empty()) return {};
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool needUninit = (hrCo == S_OK || hrCo == S_FALSE);
    struct CoGuard {
        bool active;
        ~CoGuard() { if (active) CoUninitialize(); }
    } guard{ needUninit };

    winrt::com_ptr<IShellItem> item;
    if (FAILED(SHCreateItemFromParsingName(parsingNameW.c_str(), nullptr, IID_PPV_ARGS(item.put()))) || !item) {
        return {};
    }
    PWSTR name = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) || !name) {
        return {};
    }
    std::wstring out(name);
    CoTaskMemFree(name);
    return out;
}

inline std::wstring normalize_alnum_lower_w(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        if (std::iswalnum(ch)) {
            out.push_back(static_cast<wchar_t>(std::towlower(ch)));
        }
    }
    return out;
}

struct AppsFolderTargetInfo {
    std::wstring targetExePathLower;
    std::wstring targetExeBaseLower;
    std::wstring processStartBaseLower;
    std::wstring packageInstallDirLower;
};

inline std::wstring extract_squirrel_process_start_exe_lower(const std::wstring& argsW) {
    if (argsW.empty()) return {};
    const std::wstring lower = to_lower_wide(argsW);
    const std::wstring flag = L"--processstart";
    size_t searchFrom = 0;
    while (searchFrom < lower.size()) {
        size_t pos = lower.find(flag, searchFrom);
        if (pos == std::wstring::npos) return {};
        const bool startOk = (pos == 0) || std::iswspace(lower[pos - 1]);
        size_t after = pos + flag.size();
        const bool endOk = (after >= lower.size()) || std::iswspace(lower[after]) || lower[after] == L'=';
        if (!startOk || !endOk) {
            searchFrom = pos + flag.size();
            continue;
        }
        while (after < lower.size() && (lower[after] == L' ' || lower[after] == L'\t' || lower[after] == L'=')) {
            ++after;
        }
        if (after >= lower.size()) return {};
        std::wstring token;
        if (lower[after] == L'"') {
            ++after;
            size_t close = lower.find(L'"', after);
            token = (close == std::wstring::npos) ? lower.substr(after) : lower.substr(after, close - after);
        } else {
            size_t end = after;
            while (end < lower.size() && !std::iswspace(lower[end])) ++end;
            token = lower.substr(after, end - after);
        }
        std::wstring base = wide_basename(token);
        if (base.empty()) return {};
        if (base.find(L'.') == std::wstring::npos) {
            base += L".exe";
        }
        return base;
    }
    return {};
}

inline bool match_squirrel_appid_to_proc_stem(
    const std::string& appIdLowerUtf8,
    const std::string& procStemLower
) {
    if (procStemLower.empty()) return false;
    const std::string prefix = "com.squirrel.";
    if (appIdLowerUtf8.rfind(prefix, 0) != 0) return false;
    const std::string rest = appIdLowerUtf8.substr(prefix.size());
    if (rest.empty()) return false;
    const size_t lastDot = rest.find_last_of('.');
    const std::string lastTok = (lastDot == std::string::npos) ? rest : rest.substr(lastDot + 1);
    if (!lastTok.empty() && lastTok == procStemLower) return true;
    const size_t firstDot = rest.find('.');
    const std::string firstTok = (firstDot == std::string::npos) ? rest : rest.substr(0, firstDot);
    if (!firstTok.empty() && firstTok == procStemLower) return true;
    return false;
}

inline std::wstring query_propstore_string_w(IPropertyStore* pps, const PROPERTYKEY& key) {
    if (!pps) return {};
    PROPVARIANT pv{};
    PropVariantInit(&pv);
    std::wstring out;
    if (SUCCEEDED(pps->GetValue(key, &pv))) {
        if ((pv.vt == VT_LPWSTR || pv.vt == VT_BSTR) && pv.pwszVal && pv.pwszVal[0] != L'\0') {
            out = pv.pwszVal;
        }
    }
    PropVariantClear(&pv);
    return out;
}

inline AppsFolderTargetInfo resolve_taskbar_appid_appsfolder_info_cached_w(const std::wstring& appIdW) {
    if (appIdW.empty()) return {};
    const std::wstring cacheKey = to_lower_wide(appIdW);
    static std::mutex s_mtx;
    static std::unordered_map<std::wstring, AppsFolderTargetInfo> s_cache;
    {
        std::lock_guard<std::mutex> lock(s_mtx);
        auto it = s_cache.find(cacheKey);
        if (it != s_cache.end()) {
            return it->second;
        }
    }

    AppsFolderTargetInfo info{};
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool needUninit = (hrCo == S_OK || hrCo == S_FALSE);
    struct CoGuard {
        bool active;
        ~CoGuard() { if (active) CoUninitialize(); }
    } guard{ needUninit };

    const std::wstring parsingPath = L"shell:AppsFolder\\" + appIdW;
    winrt::com_ptr<IPropertyStore> pps;
    if (SUCCEEDED(SHGetPropertyStoreFromParsingName(parsingPath.c_str(), nullptr, GPS_DEFAULT, IID_PPV_ARGS(pps.put()))) && pps) {
        static const PROPERTYKEY kPkeyLinkTargetParsingPath = {
            {0xB9B4B3FC, 0x2B51, 0x4A42, {0xB5, 0xD8, 0x32, 0x41, 0x46, 0xAF, 0xCF, 0x25}},
            2
        };
        static const PROPERTYKEY kPkeyLinkArguments = {
            {0x436F2667, 0x14E2, 0x4FEB, {0xB3, 0x0A, 0x14, 0x6C, 0x53, 0xB5, 0xB6, 0x74}},
            100
        };
        static const PROPERTYKEY kPkeyAppUserModelPackageInstallPath = {
            {0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}},
            15
        };

        std::wstring targetPath = query_propstore_string_w(pps.get(), kPkeyLinkTargetParsingPath);
        if (!targetPath.empty()) {
            info.targetExePathLower = to_lower_wide(targetPath);
            info.targetExeBaseLower = wide_basename(info.targetExePathLower);
        }
        std::wstring argsW = query_propstore_string_w(pps.get(), kPkeyLinkArguments);
        if (!argsW.empty()) {
            info.processStartBaseLower = extract_squirrel_process_start_exe_lower(argsW);
        }
        std::wstring pkgDir = query_propstore_string_w(pps.get(), kPkeyAppUserModelPackageInstallPath);
        if (!pkgDir.empty()) {
            std::wstring pkgLower = to_lower_wide(pkgDir);
            while (!pkgLower.empty() && (pkgLower.back() == L'\\' || pkgLower.back() == L'/')) {
                pkgLower.pop_back();
            }
            info.packageInstallDirLower = std::move(pkgLower);
        }
    }

    {
        std::lock_guard<std::mutex> lock(s_mtx);
        if (s_cache.size() >= 256u) {
            s_cache.clear();
        }
        s_cache[cacheKey] = info;
    }
    return info;
}

} // namespace window_tools_detail

inline bool does_window_match_taskbar_appid(
    HWND hwnd,
    const std::string& winProcName,
    const std::string& appIdUtf8
) {
    if (appIdUtf8.empty()) return false;
    const std::wstring appIdW = window_tools_detail::utf8_to_wide_local(appIdUtf8);
    const std::wstring appIdLower = window_tools_detail::to_lower_wide(appIdW);
    const std::string procLower = ascii_lower_copy(winProcName);
    std::wstring exePathW;
    std::wstring exePathLowerW;

    if (hwnd && IsWindow(hwnd)) {
        DWORD effPid = 0;
        exePathW = window_tools_detail::resolve_window_exe_path_w(hwnd, effPid);
        exePathLowerW = window_tools_detail::to_lower_wide(exePathW);
        std::wstring winAumid = window_tools_detail::to_lower_wide(
            window_tools_detail::resolve_window_aumid_w(hwnd, effPid));
        if (!winAumid.empty() && winAumid == appIdLower) {
            return true;
        }
        if (appIdLower == L"microsoft.windows.explorer") {
            wchar_t cls[64]{};
            GetClassNameW(hwnd, cls, 64);
            if (_wcsicmp(cls, L"CabinetWClass") == 0 && procLower == "explorer.exe") {
                return true;
            }
            return false;
        }
    }

    std::string effProcLower = procLower;
    if (!exePathLowerW.empty() && (procLower.empty() || procLower == "applicationframehost.exe")) {
        effProcLower = ascii_lower_copy(wide_to_utf8(window_tools_detail::wide_basename(exePathW)));
    }
    if (effProcLower.empty()) return false;
    std::string effProcStem = effProcLower;
    if (effProcStem.size() > 4 && effProcStem.compare(effProcStem.size() - 4, 4, ".exe") == 0) {
        effProcStem.resize(effProcStem.size() - 4);
    }
    const std::wstring effProcLowerW = window_tools_detail::utf8_to_wide_local(effProcLower);

    std::wstring expanded = window_tools_detail::resolve_taskbar_appid_exe_or_target_w(appIdW);
    if (!expanded.empty()) {
        std::string expBase = ascii_lower_copy(wide_to_utf8(window_tools_detail::wide_basename(expanded)));
        if (expBase == effProcLower) return true;
    }

    // Check common appId shapes: "Chrome", "electron.app.Obsidian", "com.squirrel.Discord.Discord", "...\Foo.exe"
    std::string appIdLowerUtf8 = ascii_lower_copy(appIdUtf8);
    if (appIdLowerUtf8 == effProcStem || appIdLowerUtf8 == effProcLower) return true;
    if (appIdLowerUtf8 == "chrome" && effProcLower == "chrome.exe") return true;
    if ((appIdLowerUtf8 == "msedge" || appIdLowerUtf8 == "mse") && effProcLower == "msedge.exe") return true;
    size_t lastSlash = appIdLowerUtf8.find_last_of("\\/");
    if (lastSlash != std::string::npos && appIdLowerUtf8.substr(lastSlash + 1) == effProcLower) {
        return true;
    }
    const std::string electronPrefix = "electron.app.";
    if (appIdLowerUtf8.rfind(electronPrefix, 0) == 0) {
        std::string tail = appIdLowerUtf8.substr(electronPrefix.size());
        if (tail == effProcStem) return true;
    }
    if (window_tools_detail::match_squirrel_appid_to_proc_stem(appIdLowerUtf8, effProcStem)) {
        return true;
    }

    // Resolve Microsoft.AutoGenerated.{GUID}, Squirrel, and packaged apps via shell:AppsFolder metadata.
    const auto afInfo = window_tools_detail::resolve_taskbar_appid_appsfolder_info_cached_w(appIdW);
    if (!afInfo.processStartBaseLower.empty() && afInfo.processStartBaseLower == effProcLowerW) {
        return true;
    }
    if (!afInfo.targetExeBaseLower.empty() && afInfo.targetExeBaseLower != L"update.exe" &&
        afInfo.targetExeBaseLower == effProcLowerW) {
        return true;
    }
    if (afInfo.packageInstallDirLower.size() >= 12u && !exePathLowerW.empty() &&
        exePathLowerW.size() > afInfo.packageInstallDirLower.size() &&
        exePathLowerW.compare(0, afInfo.packageInstallDirLower.size(), afInfo.packageInstallDirLower) == 0) {
        const wchar_t sep = exePathLowerW[afInfo.packageInstallDirLower.size()];
        if (sep == L'\\' || sep == L'/') {
            return true;
        }
    }
    return false;
}

inline std::string resolve_clean_taskbar_app_name(
    const std::string& appIdUtf8,
    const std::string& rawUiaNameUtf8
) {
    static std::mutex cacheMtx;
    static std::unordered_map<std::string, std::string> nameCache;
    const std::string cacheKey = appIdUtf8 + "\x1f" + rawUiaNameUtf8;
    {
        std::lock_guard<std::mutex> lock(cacheMtx);
        auto it = nameCache.find(cacheKey);
        if (it != nameCache.end()) return it->second;
    }

    const std::wstring appIdW = window_tools_detail::utf8_to_wide_local(appIdUtf8);
    const std::wstring rawNameW = window_tools_detail::utf8_to_wide_local(rawUiaNameUtf8);
    std::wstring resolvedW;

    if (!appIdW.empty()) {
        resolvedW = window_tools_detail::query_shell_display_name_w(L"shell:AppsFolder\\" + appIdW);
        if (resolvedW.empty()) {
            std::wstring exePath = window_tools_detail::resolve_taskbar_appid_exe_or_target_w(appIdW);
            if (!exePath.empty()) {
                std::wstring base = window_tools_detail::wide_basename(exePath);
                if (base.size() > 4 && _wcsicmp(base.c_str() + base.size() - 4, L".exe") == 0) {
                    base.resize(base.size() - 4);
                }
                resolvedW = base;
            }
        }
    }
    if (resolvedW.empty()) {
        std::wstring lnkStem;
        if (!window_tools_detail::find_pinned_taskbar_lnk_for_app_w(appIdW, rawNameW, lnkStem).empty() && !lnkStem.empty()) {
            resolvedW = lnkStem;
        }
    }
    if (resolvedW.empty()) {
        resolvedW = window_tools_detail::strip_pinned_and_running_suffix_w(rawNameW);
    }
    if (resolvedW.empty()) {
        resolvedW = rawNameW;
    }

    std::string result = wide_to_utf8(resolvedW);
    if (!result.empty()) {
        std::lock_guard<std::mutex> lock(cacheMtx);
        if (nameCache.size() >= 128u) nameCache.clear();
        nameCache[cacheKey] = result;
    }
    return result;
}

inline bool extract_taskbar_app_icon_png(
    const std::string& appIdUtf8,
    const std::string& fallbackNameUtf8,
    int targetPx,
    std::vector<uint8_t>& outPng
) {
    outPng.clear();
    if (appIdUtf8.empty() && fallbackNameUtf8.empty()) return false;
    targetPx = std::clamp(targetPx, 24, 128);

    const std::string cacheKey = "taskbar:" + ascii_lower_copy(appIdUtf8) + ":" + std::to_string(targetPx);
    if (window_tools_detail::icon_png_cache().get(cacheKey, outPng)) {
        return true;
    }

    const std::wstring appIdW = window_tools_detail::utf8_to_wide_local(appIdUtf8);
    const std::wstring fallbackNameW = window_tools_detail::utf8_to_wide_local(fallbackNameUtf8);
    bool ok = false;

    // 1. shell:AppsFolder\<app_id>
    if (!ok && !appIdW.empty()) {
        ok = window_tools_detail::extract_shell_parsing_name_icon_png(L"shell:AppsFolder\\" + appIdW, targetPx, outPng);
    }

    // 2. Expanded {KNOWNFOLDER_GUID}\subpath or direct file path
    if (!ok && !appIdW.empty()) {
        std::wstring expanded = window_tools_detail::resolve_taskbar_appid_exe_or_target_w(appIdW);
        if (!expanded.empty()) {
            HICON hExtracted = nullptr;
            UINT iconId = 0;
            if (PrivateExtractIconsW(expanded.c_str(), 0, targetPx, targetPx, &hExtracted, &iconId, 1, LR_DEFAULTCOLOR) >= 1 && hExtracted) {
                std::vector<uint8_t> bgra;
                if (window_tools_detail::render_hicon_to_topdown_bgra(hExtracted, targetPx, bgra)) {
                    ok = encode_bgra_to_png_bytes(targetPx, targetPx, bgra.data(), true, outPng);
                }
                DestroyIcon(hExtracted);
            }
            if (!ok) {
                ok = window_tools_detail::extract_shell_parsing_name_icon_png(expanded, targetPx, outPng);
            }
        }
    }

    // 3. User Pinned TaskBar *.lnk matched by PKEY_AppUserModel_ID or filename stem
    if (!ok) {
        std::wstring lnkStem;
        std::wstring lnkPath = window_tools_detail::find_pinned_taskbar_lnk_for_app_w(appIdW, fallbackNameW, lnkStem);
        if (!lnkPath.empty()) {
            ok = window_tools_detail::extract_shell_parsing_name_icon_png(lnkPath, targetPx, outPng);
            if (!ok) {
                SHFILEINFOW sfi{};
                if (SHGetFileInfoW(lnkPath.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon) {
                    std::vector<uint8_t> bgra;
                    if (window_tools_detail::render_hicon_to_topdown_bgra(sfi.hIcon, targetPx, bgra)) {
                        ok = encode_bgra_to_png_bytes(targetPx, targetPx, bgra.data(), true, outPng);
                    }
                    DestroyIcon(sfi.hIcon);
                }
            }
        }
    }

    // 4. Running top-level window matching app_id
    if (!ok && !appIdUtf8.empty()) {
        struct MatchCtx {
            std::string appId;
            HWND found = nullptr;
        } ctx{ appIdUtf8, nullptr };
        EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<MatchCtx*>(lp);
            if (!IsWindowVisible(hwnd)) return TRUE;
            std::string proc = get_process_basename(hwnd);
            if (does_window_match_taskbar_appid(hwnd, proc, c->appId)) {
                c->found = hwnd;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));
        if (ctx.found) {
            ok = extract_window_icon_png(ctx.found, targetPx, outPng);
        }
    }

    if (ok && !outPng.empty()) {
        window_tools_detail::icon_png_cache().put(cacheKey, outPng);
    }
    return ok;
}

inline void compute_proportional_window_target_size(
    int reqW,
    int reqH,
    int minVisW,
    int minVisH,
    int maxVisW,
    int maxVisH,
    int& outTargetW,
    int& outTargetH
) {
    const int safeMinW = std::clamp(minVisW, 160, 3840);
    const int safeMinH = std::clamp(minVisH, 120, 2160);
    const int safeMaxW = std::max(safeMinW, std::min(maxVisW, 3840));
    const int safeMaxH = std::max(safeMinH, std::min(maxVisH, 2160));

    double w = static_cast<double>(std::max(1, reqW));
    double h = static_cast<double>(std::max(1, reqH));

    // 1. Scale down proportionally when exceeding monitor/MAXTRACK bounds.
    if (w > safeMaxW || h > safeMaxH) {
        const double down = std::min(static_cast<double>(safeMaxW) / w, static_cast<double>(safeMaxH) / h);
        w *= down;
        h *= down;
    }
    // 2. Scale up proportionally when below MINTRACK bounds (preserving user aspect ratio if it fits).
    if (w < safeMinW || h < safeMinH) {
        const double up = std::max(static_cast<double>(safeMinW) / w, static_cast<double>(safeMinH) / h);
        if (w * up <= safeMaxW + 0.5 && h * up <= safeMaxH + 0.5) {
            w *= up;
            h *= up;
        } else {
            const double partialUp = std::max(1.0, std::min(static_cast<double>(safeMaxW) / w, static_cast<double>(safeMaxH) / h));
            w = std::clamp(w * partialUp, static_cast<double>(safeMinW), static_cast<double>(safeMaxW));
            h = std::clamp(h * partialUp, static_cast<double>(safeMinH), static_cast<double>(safeMaxH));
        }
    }

    int rw = (static_cast<int>(std::lround(w)) + 1) & ~1;
    int rh = (static_cast<int>(std::lround(h)) + 1) & ~1;
    const int evenMinW = (safeMinW + 1) & ~1;
    const int evenMinH = (safeMinH + 1) & ~1;
    const int evenMaxW = std::max(evenMinW, safeMaxW & ~1);
    const int evenMaxH = std::max(evenMinH, safeMaxH & ~1);
    outTargetW = std::clamp(rw, evenMinW, evenMaxW);
    outTargetH = std::clamp(rh, evenMinH, evenMaxH);
}

using SysBridgeSetWindowPosFn = std::function<bool(HWND, int, int, int, int, UINT)>;

inline bool clamp_app_window_inside_work_area(
    HWND hwnd,
    bool ignoreMouseButtons = false,
    RECT* outVisRect = nullptr,
    const RECT* overrideWorkRect = nullptr,
    const SysBridgeSetWindowPosFn& sysBridgeSwpFn = nullptr
) {
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd)) {
        return false;
    }
    if (!ignoreMouseButtons) {
        if (((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0) {
            return false;
        }
        const DWORD targetTid = GetWindowThreadProcessId(hwnd, nullptr);
        GUITHREADINFO gti{};
        gti.cbSize = sizeof(gti);
        if (targetTid != 0 && GetGUIThreadInfo(targetTid, &gti) && (gti.flags & GUI_INMOVESIZE) != 0) {
            return false;
        }
    }

    RECT workRc{};
    RECT monRc{};
    bool haveMon = false;
    if (overrideWorkRect) {
        workRc = *overrideWorkRect;
        monRc = workRc;
        haveMon = (workRc.right > workRc.left) && (workRc.bottom > workRc.top);
    } else {
        HMONITOR hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        haveMon = (hmon != nullptr) && GetMonitorInfoW(hmon, &mi) &&
                  (mi.rcWork.right > mi.rcWork.left) && (mi.rcWork.bottom > mi.rcWork.top);
        if (haveMon) {
            workRc = mi.rcWork;
            monRc = mi.rcMonitor;
        }
    }
    if (!haveMon) {
        return false;
    }

    RECT outerRc{};
    if (!GetWindowRect(hwnd, &outerRc)) {
        return false;
    }
    const RECT visRc = window_tools_detail::query_visible_window_rect(hwnd);
    const int curVisW = visRc.right - visRc.left;
    const int curVisH = visRc.bottom - visRc.top;
    if (curVisW <= 4 || curVisH <= 4) {
        return false;
    }

    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if (!overrideWorkRect) {
        if (IsZoomed(hwnd) &&
            visRc.left >= monRc.left - 4 &&
            visRc.top >= monRc.top - 4 &&
            visRc.right <= monRc.right + 4 &&
            visRc.bottom <= monRc.bottom + 4) {
            if (outVisRect) *outVisRect = visRc;
            return false;
        }
        if ((style & WS_CAPTION) != WS_CAPTION &&
            std::abs(visRc.left - monRc.left) <= 2 &&
            std::abs(visRc.top - monRc.top) <= 2 &&
            std::abs(visRc.right - monRc.right) <= 2 &&
            std::abs(visRc.bottom - monRc.bottom) <= 2) {
            if (outVisRect) *outVisRect = visRc;
            return false;
        }
    }

    if (visRc.left >= workRc.left - 2 &&
        visRc.top >= workRc.top - 2 &&
        visRc.right <= workRc.right + 2 &&
        visRc.bottom <= workRc.bottom + 2) {
        if (outVisRect) *outVisRect = visRc;
        return false;
    }

    const int workW = workRc.right - workRc.left;
    const int workH = workRc.bottom - workRc.top;
    const int padW = std::clamp<int>(static_cast<int>((outerRc.right - outerRc.left) - curVisW), 0, 64);
    const int padH = std::clamp<int>(static_cast<int>((outerRc.bottom - outerRc.top) - curVisH), 0, 64);
    const int dxLeft = static_cast<int>(outerRc.left - visRc.left);
    const int dyTop = static_cast<int>(outerRc.top - visRc.top);
    const bool resizable = (style & WS_THICKFRAME) != 0;

    int targetVisW = curVisW;
    int targetVisH = curVisH;
    if (resizable && (curVisW > workW + 2 || curVisH > workH + 2)) {
        MINMAXINFO mmi{};
        mmi.ptMinTrackSize.x = std::max<LONG>(160, GetSystemMetrics(SM_CXMINTRACK));
        mmi.ptMinTrackSize.y = std::max<LONG>(120, GetSystemMetrics(SM_CYMINTRACK));
        mmi.ptMaxTrackSize.x = std::max<LONG>(workW + padW, GetSystemMetrics(SM_CXMAXTRACK));
        mmi.ptMaxTrackSize.y = std::max<LONG>(workH + padH, GetSystemMetrics(SM_CYMAXTRACK));
        DWORD_PTR mmiResult = 0;
        SendMessageTimeoutW(
            hwnd,
            WM_GETMINMAXINFO,
            0,
            reinterpret_cast<LPARAM>(&mmi),
            SMTO_ABORTIFHUNG | SMTO_NORMAL,
            60,
            &mmiResult
        );
        const int minVisW = std::clamp<int>(static_cast<int>(mmi.ptMinTrackSize.x) - padW, 160, std::max(160, workW));
        const int minVisH = std::clamp<int>(static_cast<int>(mmi.ptMinTrackSize.y) - padH, 120, std::max(120, workH));
        targetVisW = std::min<int>(curVisW, std::max<int>(minVisW, workW));
        targetVisH = std::min<int>(curVisH, std::max<int>(minVisH, workH));
    }

    const bool needResize = resizable && (std::abs(targetVisW - curVisW) > 2 || std::abs(targetVisH - curVisH) > 2);
    if (!needResize) {
        targetVisW = curVisW;
        targetVisH = curVisH;
    }

    const int newVisX = (targetVisW <= workW)
        ? std::clamp<int>(static_cast<int>(visRc.left), static_cast<int>(workRc.left), static_cast<int>(workRc.right) - targetVisW)
        : static_cast<int>(workRc.left);
    const int newVisY = (targetVisH <= workH)
        ? std::clamp<int>(static_cast<int>(visRc.top), static_cast<int>(workRc.top), static_cast<int>(workRc.bottom) - targetVisH)
        : static_cast<int>(workRc.top);

    const int newOuterX = newVisX + dxLeft;
    const int newOuterY = newVisY + dyTop;
    const int newOuterW = targetVisW + padW;
    const int newOuterH = targetVisH + padH;
    const bool needMove = (std::abs(newOuterX - static_cast<int>(outerRc.left)) > 1 ||
                           std::abs(newOuterY - static_cast<int>(outerRc.top)) > 1);
    if (!needMove && !needResize) {
        if (outVisRect) *outVisRect = visRc;
        return false;
    }

    const bool sameThread = (GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId());
    UINT swpFlags = SWP_NOZORDER | SWP_NOACTIVATE | (sameThread ? 0u : SWP_ASYNCWINDOWPOS);
    if (!needResize) swpFlags |= SWP_NOSIZE;
    if (!needMove) swpFlags |= SWP_NOMOVE;

    SetLastError(0);
    BOOL swpOk = SetWindowPos(hwnd, nullptr, newOuterX, newOuterY, newOuterW, newOuterH, swpFlags);
    if (!swpOk && GetLastError() == ERROR_ACCESS_DENIED && sysBridgeSwpFn) {
        swpOk = sysBridgeSwpFn(hwnd, newOuterX, newOuterY, newOuterW, newOuterH, swpFlags) ? TRUE : FALSE;
    }
    if (!swpOk) {
        return false;
    }
    if (outVisRect) {
        *outVisRect = RECT{ newVisX, newVisY, newVisX + targetVisW, newVisY + targetVisH };
    }
    return true;
}

inline bool resize_app_window(
    HWND hwnd,
    int reqW,
    int reqH,
    int& outW,
    int& outH,
    bool& outChanged,
    bool& outResizable,
    std::string& outErr,
    bool rejectSelfProcess = true,
    const SysBridgeSetWindowPosFn& sysBridgeSwpFn = nullptr
) {
    outW = 0;
    outH = 0;
    outChanged = false;
    outResizable = false;
    outErr.clear();

    if (!hwnd || !IsWindow(hwnd)) {
        outErr = "invalid_window";
        return false;
    }
    if (rejectSelfProcess) {
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == GetCurrentProcessId() && !is_streamable_self_window_hwnd(hwnd)) {
            outErr = "invalid_window";
            return false;
        }
    }

    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    outResizable = (style & WS_THICKFRAME) != 0;

    RECT visBefore = window_tools_detail::query_visible_window_rect(hwnd);
    const int beforeW = visBefore.right - visBefore.left;
    const int beforeH = visBefore.bottom - visBefore.top;
    if (!outResizable) {
        clamp_app_window_inside_work_area(hwnd, /*ignoreMouseButtons=*/true, nullptr, nullptr, sysBridgeSwpFn);
        outW = beforeW;
        outH = beforeH;
        outChanged = false;
        return true;
    }

    if (IsIconic(hwnd) || IsZoomed(hwnd)) {
        ShowWindow(hwnd, SW_RESTORE);
        Sleep(15);
        visBefore = window_tools_detail::query_visible_window_rect(hwnd);
    }

    RECT outerRc{};
    GetWindowRect(hwnd, &outerRc);
    RECT visRc = window_tools_detail::query_visible_window_rect(hwnd);
    const int curVisW = visRc.right - visRc.left;
    const int curVisH = visRc.bottom - visRc.top;
    const int padW = std::clamp<int>((outerRc.right - outerRc.left) - curVisW, 0, 64);
    const int padH = std::clamp<int>((outerRc.bottom - outerRc.top) - curVisH, 0, 64);

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    HMONITOR hmon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    const bool haveMonInfo = (hmon != nullptr) && GetMonitorInfoW(hmon, &mi) &&
        (mi.rcWork.right > mi.rcWork.left) && (mi.rcWork.bottom > mi.rcWork.top);
    const int workW = haveMonInfo ? static_cast<int>(mi.rcWork.right - mi.rcWork.left) : 3840;
    const int workH = haveMonInfo ? static_cast<int>(mi.rcWork.bottom - mi.rcWork.top) : 2160;

    MINMAXINFO mmi{};
    mmi.ptMinTrackSize.x = std::max<LONG>(240, GetSystemMetrics(SM_CXMINTRACK));
    mmi.ptMinTrackSize.y = std::max<LONG>(180, GetSystemMetrics(SM_CYMINTRACK));
    mmi.ptMaxTrackSize.x = std::max<LONG>(workW + padW, GetSystemMetrics(SM_CXMAXTRACK));
    mmi.ptMaxTrackSize.y = std::max<LONG>(workH + padH, GetSystemMetrics(SM_CYMAXTRACK));
    DWORD_PTR mmiResult = 0;
    SendMessageTimeoutW(
        hwnd,
        WM_GETMINMAXINFO,
        0,
        reinterpret_cast<LPARAM>(&mmi),
        SMTO_ABORTIFHUNG | SMTO_NORMAL,
        80,
        &mmiResult
    );

    const int minVisW = std::clamp<int>(static_cast<int>(mmi.ptMinTrackSize.x) - padW, 240, std::max(240, workW));
    const int minVisH = std::clamp<int>(static_cast<int>(mmi.ptMinTrackSize.y) - padH, 180, std::max(180, workH));
    const int maxVisW = std::clamp<int>(std::min<int>(static_cast<int>(mmi.ptMaxTrackSize.x) - padW, workW), minVisW, 3840);
    const int maxVisH = std::clamp<int>(std::min<int>(static_cast<int>(mmi.ptMaxTrackSize.y) - padH, workH), minVisH, 2160);

    int targetW = 0;
    int targetH = 0;
    compute_proportional_window_target_size(reqW, reqH, minVisW, minVisH, maxVisW, maxVisH, targetW, targetH);

    bool needMove = false;
    int newOuterX = outerRc.left;
    int newOuterY = outerRc.top;
    if (haveMonInfo &&
        (visRc.left < mi.rcWork.left ||
         visRc.top < mi.rcWork.top ||
         visRc.left + targetW > mi.rcWork.right ||
         visRc.top + targetH > mi.rcWork.bottom)) {
        const int maxVisX = std::max<int>(static_cast<int>(mi.rcWork.left), static_cast<int>(mi.rcWork.right) - targetW);
        const int maxVisY = std::max<int>(static_cast<int>(mi.rcWork.top), static_cast<int>(mi.rcWork.bottom) - targetH);
        const int newVisX = std::clamp<int>(static_cast<int>(visRc.left), static_cast<int>(mi.rcWork.left), maxVisX);
        const int newVisY = std::clamp<int>(static_cast<int>(visRc.top), static_cast<int>(mi.rcWork.top), maxVisY);
        const int dxLeft = outerRc.left - visRc.left;
        const int dyTop = outerRc.top - visRc.top;
        newOuterX = newVisX + dxLeft;
        newOuterY = newVisY + dyTop;
        needMove = (newOuterX != outerRc.left || newOuterY != outerRc.top);
    }

    if (!needMove && std::abs(curVisW - targetW) <= 4 && std::abs(curVisH - targetH) <= 4) {
        outW = curVisW;
        outH = curVisH;
        outChanged = false;
        return true;
    }

    const bool sameThread = (GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId());
    UINT swpFlags = SWP_NOZORDER | SWP_NOACTIVATE | (sameThread ? 0u : SWP_ASYNCWINDOWPOS);
    if (!needMove) {
        swpFlags |= SWP_NOMOVE;
    }
    SetLastError(0);
    BOOL swpOk = SetWindowPos(
        hwnd,
        nullptr,
        needMove ? newOuterX : 0,
        needMove ? newOuterY : 0,
        targetW + padW,
        targetH + padH,
        swpFlags
    );
    if (!swpOk && GetLastError() == ERROR_ACCESS_DENIED && sysBridgeSwpFn) {
        swpOk = sysBridgeSwpFn(
            hwnd,
            needMove ? newOuterX : 0,
            needMove ? newOuterY : 0,
            targetW + padW,
            targetH + padH,
            swpFlags
        ) ? TRUE : FALSE;
    }
    if (!swpOk) {
        outErr = "set_window_pos_failed";
        return false;
    }

    RECT visAfter = visRc;
    int prevAw = curVisW;
    int prevAh = curVisH;
    int stableAfterChangeCount = 0;
    for (int i = 0; i < 10; ++i) {
        Sleep(15);
        visAfter = window_tools_detail::query_visible_window_rect(hwnd);
        const int aw = visAfter.right - visAfter.left;
        const int ah = visAfter.bottom - visAfter.top;
        if (std::abs(aw - targetW) <= 4 && std::abs(ah - targetH) <= 4) break;
        if (aw != curVisW || ah != curVisH) {
            if (aw == prevAw && ah == prevAh) {
                if (++stableAfterChangeCount >= 1) break;
            } else {
                stableAfterChangeCount = 0;
            }
        }
        prevAw = aw;
        prevAh = ah;
    }
    outW = visAfter.right - visAfter.left;
    outH = visAfter.bottom - visAfter.top;
    outChanged = (outW != beforeW || outH != beforeH);
    return true;
}

inline bool is_hwnd_belonging_to_target_window(HWND cand, HWND targetHwnd) {
    if (!cand || !targetHwnd || !IsWindow(cand) || !IsWindow(targetHwnd)) return false;
    if (cand == targetHwnd) return true;

    HWND candRoot = GetAncestor(cand, GA_ROOT);
    if (!candRoot) candRoot = cand;
    if (candRoot == targetHwnd) return true;

    HWND cur = candRoot;
    HWND ultimateOwner = nullptr;
    for (int d = 0; d < 8 && cur; ++d) {
        HWND owner = GetWindow(cur, GW_OWNER);
        if (!owner) break;
        HWND ownerRoot = GetAncestor(owner, GA_ROOT);
        if (!ownerRoot) ownerRoot = owner;
        if (owner == targetHwnd || ownerRoot == targetHwnd) return true;
        ultimateOwner = ownerRoot;
        cur = ownerRoot;
    }
    if (ultimateOwner && ultimateOwner != targetHwnd) {
        return false;
    }

    if (GetAncestor(candRoot, GA_ROOTOWNER) == targetHwnd) return true;

    DWORD candPid = 0;
    DWORD targetPid = 0;
    GetWindowThreadProcessId(candRoot, &candPid);
    GetWindowThreadProcessId(targetHwnd, &targetPid);
    wchar_t clsBuf[96]{};
    const int clsLen = GetClassNameW(candRoot, clsBuf, ARRAYSIZE(clsBuf));
    const bool isKnownPopupCls = (clsLen > 0) && (
        _wcsicmp(clsBuf, L"#32768") == 0 ||
        _wcsicmp(clsBuf, L"ComboLBox") == 0 ||
        _wcsicmp(clsBuf, L"Auto-Suggest Dropdown") == 0 ||
        _wcsicmp(clsBuf, L"tooltips_class32") == 0 ||
        _wcsicmp(clsBuf, L"Xaml_WindowedPopupClass") == 0 ||
        _wcsicmp(clsBuf, L"PopupHost") == 0 ||
        _wcsicmp(clsBuf, L"Microsoft.UI.Content.PopupWindowSiteBridge") == 0
    );
    const LONG_PTR style = GetWindowLongPtrW(candRoot, GWL_STYLE);
    const LONG_PTR exStyle = GetWindowLongPtrW(candRoot, GWL_EXSTYLE);
    if (candPid != 0 && candPid == targetPid &&
        is_wgc_include_secondary_windows_supported() &&
        find_embedded_same_pid_secondary_dialog_owner(candRoot, style, exStyle) == targetHwnd) {
        return true;
    }
    const bool isTransientStyle =
        ((exStyle & WS_EX_APPWINDOW) == 0) &&
        ((style & WS_CAPTION) != WS_CAPTION) &&
        (((style & WS_POPUP) != 0) ||
         ((exStyle & WS_EX_TOOLWINDOW) != 0) ||
         ((exStyle & WS_EX_NOACTIVATE) != 0));
    if (!isKnownPopupCls && !isTransientStyle) {
        return false;
    }
    const bool sameOrChildProc =
        (candPid != 0 && targetPid != 0) &&
        (candPid == targetPid || window_tools_detail::query_parent_pid_cached(candPid) == targetPid);
    HWND fg = GetForegroundWindow();
    HWND fgRoot = fg ? GetAncestor(fg, GA_ROOT) : nullptr;
    const bool foreignWin32MenuForTarget =
        (clsLen > 0 && _wcsicmp(clsBuf, L"#32768") == 0) &&
        (fg == targetHwnd || fgRoot == targetHwnd || fg == candRoot);
    if (sameOrChildProc || foreignWin32MenuForTarget) {
        if (!window_tools_detail::has_same_pid_main_window_between(candRoot, targetHwnd, targetPid)) {
            return true;
        }
    }
    return false;
}

inline bool is_windows_shell_surface_window(HWND hw);

inline bool is_ime_candidate_window_class(const wchar_t* clsName) {
    if (!clsName || clsName[0] == L'\0') return false;
    std::wstring low = window_tools_detail::to_lower_wide(clsName);
    if (low == L"msctfime ui" || low == L"candui") return true;
    if (low.find(L"candidate") != std::wstring::npos) return true;
    if (low.find(L"googlejapaneseinput") != std::wstring::npos) return true;
    if (low.find(L"atok") != std::wstring::npos) return true;
    if (low.find(L"imeui") != std::wstring::npos) return true;
    return false;
}

inline bool is_ime_overlay_process_lower(const std::string& lowerProc) {
    return lowerProc == "textinputhost.exe" ||
           lowerProc == "ctfmon.exe" ||
           lowerProc == "chsime.exe" ||
           lowerProc == "chtime.exe" ||
           lowerProc == "imjpuex.exe" ||
           lowerProc == "imjpmig.exe" ||
           lowerProc.rfind("googleimeja", 0) == 0 ||
           lowerProc.rfind("atok", 0) == 0;
}

inline std::string get_hwnd_process_basename_lower_cached(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) return {};

    struct ProcCacheEntry {
        std::string lowerName;
        ULONGLONG fetchedAtMs = 0;
    };
    thread_local std::unordered_map<DWORD, ProcCacheEntry> cache;
    const ULONGLONG nowMs = GetTickCount64();
    auto it = cache.find(pid);
    if (it != cache.end() && (nowMs - it->second.fetchedAtMs) < 5000ULL) {
        return it->second.lowerName;
    }
    if (cache.size() > 128) {
        cache.clear();
    }
    const std::wstring full = window_tools_detail::query_process_image_path_w(pid);
    const std::string lower = ascii_lower_copy(wide_to_utf8(window_tools_detail::wide_basename(full)));
    cache[pid] = { lower, nowMs };
    return lower;
}

inline bool is_ime_input_app_aumid_lower(const std::wstring& lowerAumid) {
    if (lowerAumid.empty()) return false;
    return lowerAumid.find(L"!inputapp") != std::wstring::npos ||
           lowerAumid.find(L"textinputhost") != std::wstring::npos;
}

inline bool is_ime_input_app_frame_window(HWND hwnd, const wchar_t* optClsName = nullptr) {
    if (!hwnd || !IsWindow(hwnd)) return false;
    wchar_t clsBuf[64]{};
    const wchar_t* cls = optClsName;
    if (!cls || cls[0] == L'\0') {
        if (GetClassNameW(hwnd, clsBuf, ARRAYSIZE(clsBuf)) <= 0) return false;
        cls = clsBuf;
    }
    if (_wcsicmp(cls, L"ApplicationFrameWindow") != 0) return false;

    // Fast path: read the PKEY_AppUserModel_ID global atom property directly (microseconds, zero COM).
    static const wchar_t* kAumidPropName = L"{9F4C2855-9F79-4B39-A8D0-E1D42DE1D5F3} 5";
    HANDLE hProp = GetPropW(hwnd, kAumidPropName);
    if (hProp) {
        const uintptr_t raw = reinterpret_cast<uintptr_t>(hProp);
        if (raw > 0 && raw <= 0xFFFFu) {
            wchar_t atomBuf[256]{};
            if (GlobalGetAtomNameW(static_cast<ATOM>(raw), atomBuf, ARRAYSIZE(atomBuf)) > 0) {
                return is_ime_input_app_aumid_lower(window_tools_detail::to_lower_wide(atomBuf));
            }
        }
    }
    // Fallback if a future Windows build does not store PKEY_AppUserModel_ID as an atom property.
    std::wstring aumid = window_tools_detail::query_hwnd_aumid_prop_w(hwnd);
    return is_ime_input_app_aumid_lower(window_tools_detail::to_lower_wide(aumid));
}

inline bool is_ime_overlay_window(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return false;
    if (is_ime_overlay_process_lower(get_hwnd_process_basename_lower_cached(hwnd))) {
        return true;
    }
    wchar_t clsBuf[96]{};
    if (GetClassNameW(hwnd, clsBuf, ARRAYSIZE(clsBuf)) > 0) {
        return is_ime_candidate_window_class(clsBuf) ||
               is_ime_input_app_frame_window(hwnd, clsBuf);
    }
    return false;
}

inline bool should_use_uia_for_text_input_host_window(
    const wchar_t* clsName,
    int winW,
    int winH,
    int monW,
    int monH
) {
    const int safeMonW = std::max(1, monW);
    const int safeMonH = std::max(1, monH);
    const bool isCoreWin = clsName && (_wcsicmp(clsName, L"Windows.UI.Core.CoreWindow") == 0);
    const bool isLargeSpan = (winW >= (safeMonW * 70) / 100 && winH >= (safeMonH * 70) / 100);
    const bool isWideOrTallCore = isCoreWin && (winW >= (safeMonW * 70) / 100 || winH >= (safeMonH * 70) / 100);
    return isLargeSpan || isWideOrTallCore || winW > 900 || winH > 700;
}

inline std::vector<RECT> merge_ime_popup_rects(
    const std::vector<RECT>& rawRects,
    const RECT& boundsClampRc,
    int rootW,
    int rootH,
    int padPx = 14,
    int mergeGapPx = 32
) {
    const int safeRootW = std::max(1, rootW);
    const int safeRootH = std::max(1, rootH);
    const bool hasBoundsClamp = (boundsClampRc.right > boundsClampRc.left &&
                                 boundsClampRc.bottom > boundsClampRc.top);

    std::vector<RECT> clusters;
    clusters.reserve(rawRects.size());
    for (const RECT& r : rawRects) {
        const int w = static_cast<int>(r.right - r.left);
        const int h = static_cast<int>(r.bottom - r.top);
        if (w < 6 || h < 6) continue;
        if (w >= (safeRootW * 85) / 100 && h >= (safeRootH * 85) / 100) continue;
        clusters.push_back(r);
    }

    bool mergedAny = true;
    while (mergedAny) {
        mergedAny = false;
        for (size_t i = 0; i < clusters.size(); ++i) {
            for (size_t j = i + 1; j < clusters.size(); ) {
                const RECT& a = clusters[i];
                const RECT& b = clusters[j];
                const bool nearOrOverlap =
                    (static_cast<LONG>(a.left) - mergeGapPx <= b.right) &&
                    (static_cast<LONG>(b.left) - mergeGapPx <= a.right) &&
                    (static_cast<LONG>(a.top) - mergeGapPx <= b.bottom) &&
                    (static_cast<LONG>(b.top) - mergeGapPx <= a.bottom);
                if (nearOrOverlap) {
                    clusters[i].left = std::min(a.left, b.left);
                    clusters[i].top = std::min(a.top, b.top);
                    clusters[i].right = std::max(a.right, b.right);
                    clusters[i].bottom = std::max(a.bottom, b.bottom);
                    clusters.erase(clusters.begin() + static_cast<std::ptrdiff_t>(j));
                    mergedAny = true;
                } else {
                    ++j;
                }
            }
        }
    }

    std::vector<RECT> out;
    out.reserve(clusters.size());
    for (RECT rc : clusters) {
        rc.left -= padPx;
        rc.top -= padPx;
        rc.right += padPx;
        rc.bottom += padPx;
        if (hasBoundsClamp) {
            RECT clamped{};
            if (!IntersectRect(&clamped, &rc, &boundsClampRc)) continue;
            rc = clamped;
        }
        const int w = static_cast<int>(rc.right - rc.left);
        const int h = static_cast<int>(rc.bottom - rc.top);
        if (w < 24 || h < 16) continue;
        if (w >= (safeRootW * 85) / 100 && h >= (safeRootH * 85) / 100) continue;
        out.push_back(rc);
    }
    return out;
}

inline void collect_uia_ime_popup_rects_for_hwnd(
    IUIAutomation* uia,
    HWND hw,
    const RECT& clampBoundsRc,
    std::vector<RECT>& outRects
) {
    if (!uia || !hw || !IsWindow(hw)) return;
    const int rootW = std::max<int>(1, static_cast<int>(clampBoundsRc.right - clampBoundsRc.left));
    const int rootH = std::max<int>(1, static_cast<int>(clampBoundsRc.bottom - clampBoundsRc.top));

    winrt::com_ptr<IUIAutomationElement> rootEl;
    if (FAILED(uia->ElementFromHandle(hw, rootEl.put())) || !rootEl) return;

    std::vector<RECT> rawRects;

    // Fast targeted lookup for well-known Windows 11 MS-IME AutomationIds before walking the tree.
    static const wchar_t* kImeAutomationIds[] = {
        L"IME_Candidate_Window",
        L"IME_Prediction_Window",
        L"Windows.Shell.InputApp.CandidateWindow.CandidatePanel"
    };
    for (const wchar_t* aid : kImeAutomationIds) {
        VARIANT var;
        VariantInit(&var);
        var.vt = VT_BSTR;
        var.bstrVal = SysAllocString(aid);
        if (!var.bstrVal) continue;
        winrt::com_ptr<IUIAutomationCondition> cond;
        if (SUCCEEDED(uia->CreatePropertyCondition(UIA_AutomationIdPropertyId, var, cond.put())) && cond) {
            winrt::com_ptr<IUIAutomationElement> match;
            if (SUCCEEDED(rootEl->FindFirst(TreeScope_Descendants, cond.get(), match.put())) && match) {
                BOOL offscreen = TRUE;
                RECT rc{};
                if (SUCCEEDED(match->get_CurrentIsOffscreen(&offscreen)) && !offscreen &&
                    SUCCEEDED(match->get_CurrentBoundingRectangle(&rc))) {
                    RECT clipped{};
                    if (IntersectRect(&clipped, &rc, &clampBoundsRc)) {
                        const int w = static_cast<int>(clipped.right - clipped.left);
                        const int h = static_cast<int>(clipped.bottom - clipped.top);
                        const bool nearFullW = (w >= (rootW * 85) / 100);
                        const bool nearFullH = (h >= (rootH * 85) / 100);
                        if (w >= 24 && h >= 16 && !(nearFullW && nearFullH)) {
                            rawRects.push_back(clipped);
                        }
                    }
                }
            }
        }
        VariantClear(&var);
    }

    winrt::com_ptr<IUIAutomationTreeWalker> walker;
    if (FAILED(uia->get_ControlViewWalker(walker.put())) || !walker) {
        walker = nullptr;
        if (FAILED(uia->get_RawViewWalker(walker.put())) || !walker) {
            std::vector<RECT> merged = merge_ime_popup_rects(rawRects, clampBoundsRc, rootW, rootH, 14, 32);
            outRects.insert(outRects.end(), merged.begin(), merged.end());
            return;
        }
    }

    auto isConcreteImeContent = [](CONTROLTYPEID ct) -> bool {
        switch (ct) {
            case UIA_TextControlTypeId:
            case UIA_ListItemControlTypeId:
            case UIA_ButtonControlTypeId:
            case UIA_ImageControlTypeId:
            case UIA_DataItemControlTypeId:
            case UIA_MenuItemControlTypeId:
            case UIA_TabItemControlTypeId:
            case UIA_EditControlTypeId:
            case UIA_DocumentControlTypeId:
            case UIA_HyperlinkControlTypeId:
            case UIA_ScrollBarControlTypeId:
            case UIA_CheckBoxControlTypeId:
            case UIA_RadioButtonControlTypeId:
            case UIA_ComboBoxControlTypeId:
            case UIA_ToolTipControlTypeId:
                return true;
            default:
                return false;
        }
    };
    auto isCompactImeContainer = [](CONTROLTYPEID ct) -> bool {
        switch (ct) {
            case UIA_WindowControlTypeId:
            case UIA_PaneControlTypeId:
            case UIA_ListControlTypeId:
            case UIA_GroupControlTypeId:
            case UIA_CustomControlTypeId:
            case UIA_MenuControlTypeId:
                return true;
            default:
                return false;
        }
    };
    auto isAtomicLeaf = [](CONTROLTYPEID ct) -> bool {
        switch (ct) {
            case UIA_TextControlTypeId:
            case UIA_ImageControlTypeId:
            case UIA_ScrollBarControlTypeId:
            case UIA_SeparatorControlTypeId:
            case UIA_ProgressBarControlTypeId:
                return true;
            default:
                return false;
        }
    };

    int visited = 0;
    auto walk = [&](auto& self, IUIAutomationElement* el, int depth) -> void {
        if (!el || depth > 16 || visited >= 480) return;
        ++visited;

        CONTROLTYPEID ct = 0;
        el->get_CurrentControlType(&ct);

        if (depth > 0) {
            BOOL offscreen = TRUE;
            RECT rc{};
            if (SUCCEEDED(el->get_CurrentIsOffscreen(&offscreen)) && !offscreen &&
                SUCCEEDED(el->get_CurrentBoundingRectangle(&rc))) {
                RECT clipped{};
                if (IntersectRect(&clipped, &rc, &clampBoundsRc)) {
                    const int w = static_cast<int>(clipped.right - clipped.left);
                    const int h = static_cast<int>(clipped.bottom - clipped.top);
                    const bool nearFullW = (w >= (rootW * 80) / 100);
                    const bool nearFullH = (h >= (rootH * 80) / 100);
                    if (isConcreteImeContent(ct)) {
                        if (w >= 6 && h >= 6 && w <= 1450 && h <= 950 && !(nearFullW && nearFullH)) {
                            rawRects.push_back(clipped);
                        }
                    } else if (isCompactImeContainer(ct)) {
                        if (w >= 32 && h >= 20 && w <= 1250 && h <= 880 && !nearFullW && !nearFullH) {
                            rawRects.push_back(clipped);
                        }
                    }
                }
            }
        }

        if (depth >= 16 || isAtomicLeaf(ct)) return;
        winrt::com_ptr<IUIAutomationElement> child;
        if (SUCCEEDED(walker->GetFirstChildElement(el, child.put()))) {
            int sibs = 0;
            while (child && sibs++ < 64 && visited < 480) {
                self(self, child.get(), depth + 1);
                winrt::com_ptr<IUIAutomationElement> next;
                if (FAILED(walker->GetNextSiblingElement(child.get(), next.put()))) break;
                child = std::move(next);
            }
        }
    };
    walk(walk, rootEl.get(), 0);

    std::vector<RECT> merged = merge_ime_popup_rects(rawRects, clampBoundsRc, rootW, rootH, 14, 32);
    outRects.insert(outRects.end(), merged.begin(), merged.end());
}

inline void collect_active_ime_candidate_rects_for_target(
    HWND targetHwnd,
    const RECT& targetVisRc,
    std::vector<RECT>& outClipRects
) {
    if (!targetHwnd || !IsWindow(targetHwnd)) return;
    HWND fg = GetForegroundWindow();
    if (!fg || (!is_hwnd_belonging_to_target_window(fg, targetHwnd) && !is_ime_overlay_window(fg))) {
        return;
    }

    const ULONGLONG nowMs = GetTickCount64();
    struct ImeRectCache {
        HWND target = nullptr;
        ULONGLONG lastScanMs = 0;
        std::vector<RECT> rects;
    };
    thread_local ImeRectCache cache;
    if (cache.target == targetHwnd && (nowMs - cache.lastScanMs) < 20ULL) {
        for (const RECT& rc : cache.rects) {
            RECT clip{};
            if (IntersectRect(&clip, &rc, &targetVisRc)) {
                outClipRects.push_back(clip);
            }
        }
        return;
    }
    cache.target = targetHwnd;
    cache.lastScanMs = nowMs;
    cache.rects.clear();

    thread_local bool coInitTried = false;
    thread_local winrt::com_ptr<IUIAutomation> uia;
    thread_local ULONGLONG nextUiaRetryMs = 0;
    auto ensureUia = [&]() -> IUIAutomation* {
        if (!uia && nowMs >= nextUiaRetryMs) {
            if (!coInitTried) {
                coInitTried = true;
                HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                (void)hrCo;
            }
            winrt::com_ptr<IUIAutomation> created;
            if (SUCCEEDED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                           __uuidof(IUIAutomation), created.put_void()))) {
                uia = std::move(created);
            } else {
                nextUiaRetryMs = nowMs + 2000ULL;
            }
        }
        return uia.get();
    };

    std::vector<RECT> foundRects;
    HWND prevCur = nullptr;
    HWND cur = FindWindowExW(nullptr, nullptr, nullptr, nullptr);
    for (int z = 0; z < 1024 && cur && cur != prevCur; ++z) {
        if (IsWindowVisible(cur) && !IsIconic(cur)) {
            DWORD cloaked = 0;
            const bool isCloaked = SUCCEEDED(DwmGetWindowAttribute(cur, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0;
            if (!isCloaked) {
                wchar_t clsBuf[96]{};
                if (GetClassNameW(cur, clsBuf, ARRAYSIZE(clsBuf)) > 0 &&
                    _wcsicmp(clsBuf, L"IME") != 0 &&
                    _wcsicmp(clsBuf, L"CicLoaderWndClass") != 0) {
                    const std::string procLow = get_hwnd_process_basename_lower_cached(cur);
                    const bool isInputAppFrame = is_ime_input_app_frame_window(cur, clsBuf);
                    const bool isTextInputHost = (procLow == "textinputhost.exe") || isInputAppFrame;
                    const bool isOtherImeProc = !isTextInputHost && is_ime_overlay_process_lower(procLow);
                    const bool isImeCls = is_ime_candidate_window_class(clsBuf);
                    if (isTextInputHost || isOtherImeProc || isImeCls) {
                        RECT rc = window_tools_detail::query_visible_window_rect(cur);
                        const int w = static_cast<int>(rc.right - rc.left);
                        const int h = static_cast<int>(rc.bottom - rc.top);
                        if (w >= 20 && h >= 16) {
                            RECT monRc = targetVisRc;
                            MONITORINFO mi{};
                            mi.cbSize = sizeof(mi);
                            HMONITOR hm = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
                            if (!hm) hm = MonitorFromWindow(targetHwnd, MONITOR_DEFAULTTONEAREST);
                            if (hm && GetMonitorInfoW(hm, &mi)) {
                                monRc = mi.rcMonitor;
                            }
                            const int monW = std::max<int>(1, static_cast<int>(monRc.right - monRc.left));
                            const int monH = std::max<int>(1, static_cast<int>(monRc.bottom - monRc.top));

                            if (isTextInputHost) {
                                if (should_use_uia_for_text_input_host_window(clsBuf, w, h, monW, monH)) {
                                    const size_t before = foundRects.size();
                                    collect_uia_ime_popup_rects_for_hwnd(ensureUia(), cur, monRc, foundRects);
                                    const bool isFullSpan = (w >= (monW * 70) / 100 && h >= (monH * 70) / 100);
                                    if (foundRects.size() == before && !isFullSpan && w <= 1500 && h <= 1050) {
                                        RECT padded{ rc.left - 12, rc.top - 12, rc.right + 12, rc.bottom + 12 };
                                        RECT clamped{};
                                        if (IntersectRect(&clamped, &padded, &monRc)) {
                                            foundRects.push_back(clamped);
                                        }
                                    }
                                } else if (w >= 24 && h >= 20 && w <= 1500 && h <= 1050) {
                                    RECT padded{ rc.left - 12, rc.top - 12, rc.right + 12, rc.bottom + 12 };
                                    RECT clamped{};
                                    if (IntersectRect(&clamped, &padded, &monRc)) {
                                        foundRects.push_back(clamped);
                                    }
                                }
                            } else {
                                if (w >= 40 && h >= 20 && w <= 1250 && h <= 920 &&
                                    !(w >= (monW * 80) / 100 && h >= (monH * 80) / 100)) {
                                    RECT padded{ rc.left - 8, rc.top - 8, rc.right + 8, rc.bottom + 8 };
                                    RECT clamped{};
                                    if (IntersectRect(&clamped, &padded, &monRc)) {
                                        foundRects.push_back(clamped);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        prevCur = cur;
        cur = FindWindowExW(nullptr, cur, nullptr, nullptr);
    }

    cache.rects = std::move(foundRects);
    for (const RECT& rc : cache.rects) {
        RECT clip{};
        if (IntersectRect(&clip, &rc, &targetVisRc)) {
            outClipRects.push_back(clip);
        }
    }
}

inline bool collect_active_popup_overlay_rects_for_window(
    HWND targetHwnd,
    std::vector<RECT>& outBottomToTopClipRects,
    RECT* outPopupUnionRect = nullptr,
    bool clampOverflowInsideTarget = true,
    bool ignoreSelfProcessOverlay = true
) {
    outBottomToTopClipRects.clear();
    if (outPopupUnionRect) *outPopupUnionRect = RECT{ 0, 0, 0, 0 };
    if (!targetHwnd || !IsWindow(targetHwnd) || !IsWindowVisible(targetHwnd) || IsIconic(targetHwnd)) {
        return false;
    }

    const RECT targetVisRc = window_tools_detail::query_visible_window_rect(targetHwnd);
    const int tw = targetVisRc.right - targetVisRc.left;
    const int th = targetVisRc.bottom - targetVisRc.top;
    if (tw < 60 || th < 60) {
        return false;
    }

    std::vector<RECT> foreignOccluderRects;
    std::vector<RECT> topToBottom;
    const DWORD selfPid = GetCurrentProcessId();
    const DWORD selfTid = GetCurrentThreadId();
    HWND cur = GetTopWindow(nullptr);
    for (int z = 0; z < 160 && cur && cur != targetHwnd; ++z, cur = GetWindow(cur, GW_HWNDNEXT)) {
        if (!IsWindowVisible(cur) || IsIconic(cur)) continue;
        const LONG_PTR ex = GetWindowLongPtrW(cur, GWL_EXSTYLE);
        if ((ex & (WS_EX_LAYERED | WS_EX_TRANSPARENT)) == (WS_EX_LAYERED | WS_EX_TRANSPARENT)) {
            continue;
        }
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(cur, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
            continue;
        }
        if (is_windows_shell_surface_window(cur)) continue;
        if (is_ime_overlay_window(cur)) continue;
        if (ignoreSelfProcessOverlay) {
            DWORD cPid = 0;
            GetWindowThreadProcessId(cur, &cPid);
            if (cPid == selfPid && !is_streamable_self_window_hwnd(cur) &&
                !(is_streamable_self_window_hwnd(targetHwnd) && is_hwnd_belonging_to_target_window(cur, targetHwnd))) continue;
        }
        wchar_t clsBuf[64]{};
        if (GetClassNameW(cur, clsBuf, ARRAYSIZE(clsBuf)) > 0) {
            if (_wcsicmp(clsBuf, L"IME") == 0 ||
                _wcsicmp(clsBuf, L"MSCTFIME UI") == 0 ||
                _wcsicmp(clsBuf, L"CursorWindow") == 0) {
                continue;
            }
        }

        RECT curVis = window_tools_detail::query_visible_window_rect(cur);
        const int pw = curVis.right - curVis.left;
        const int ph = curVis.bottom - curVis.top;
        if (pw <= 2 || ph <= 2) continue;

        if (!is_hwnd_belonging_to_target_window(cur, targetHwnd)) {
            foreignOccluderRects.push_back(curVis);
            continue;
        }

        const LONG_PTR st = GetWindowLongPtrW(cur, GWL_STYLE);
        if ((ex & WS_EX_APPWINDOW) != 0) continue;

        const bool needsPopupOverlay =
            ((ex & WS_EX_TOPMOST) != 0) ||
            ((ex & WS_EX_NOACTIVATE) != 0) ||
            ((ex & WS_EX_LAYERED) != 0) ||
            ((st & WS_CAPTION) != WS_CAPTION) ||
            (GetWindow(cur, GW_OWNER) == nullptr);
        if (!needsPopupOverlay) continue;

        if (clampOverflowInsideTarget && pw <= tw && ph <= th) {
            const bool overflows =
                curVis.left < targetVisRc.left - 2 ||
                curVis.top < targetVisRc.top - 2 ||
                curVis.right > targetVisRc.right + 2 ||
                curVis.bottom > targetVisRc.bottom + 2;
            RECT nearRc{
                targetVisRc.left - 240,
                targetVisRc.top - 240,
                targetVisRc.right + 240,
                targetVisRc.bottom + 240
            };
            RECT nearInter{};
            if (overflows && IntersectRect(&nearInter, &curVis, &nearRc)) {
                RECT rawRc{};
                if (GetWindowRect(cur, &rawRc)) {
                    const int newVisX = std::clamp<int>(static_cast<int>(curVis.left),
                                                        static_cast<int>(targetVisRc.left),
                                                        static_cast<int>(targetVisRc.right) - pw);
                    const int newVisY = std::clamp<int>(static_cast<int>(curVis.top),
                                                        static_cast<int>(targetVisRc.top),
                                                        static_cast<int>(targetVisRc.bottom) - ph);
                    const int newRawX = newVisX + static_cast<int>(rawRc.left - curVis.left);
                    const int newRawY = newVisY + static_cast<int>(rawRc.top - curVis.top);
                    const UINT asyncFlag = (GetWindowThreadProcessId(cur, nullptr) == selfTid) ? 0u : SWP_ASYNCWINDOWPOS;
                    SetWindowPos(cur, nullptr, newRawX, newRawY, 0, 0,
                                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | asyncFlag);
                    curVis = window_tools_detail::query_visible_window_rect(cur);
                }
            }
        }

        RECT clipRc{};
        if (!IntersectRect(&clipRc, &curVis, &targetVisRc)) continue;

        bool occludedByForeign = false;
        for (const RECT& fRc : foreignOccluderRects) {
            RECT occInter{};
            if (IntersectRect(&occInter, &fRc, &clipRc)) {
                occludedByForeign = true;
                break;
            }
        }
        if (occludedByForeign) continue;

        topToBottom.push_back(clipRc);
    }

    // Include Windows 11 TextInputHost / 3rd-party IME predictive conversion candidate popups
    // on top of app popups so typing Japanese in App Window streams displays conversion candidates live.
    std::vector<RECT> imeClipRects;
    collect_active_ime_candidate_rects_for_target(targetHwnd, targetVisRc, imeClipRects);

    if (topToBottom.empty() && imeClipRects.empty()) return false;
    outBottomToTopClipRects.reserve(topToBottom.size() + imeClipRects.size());
    for (auto it = topToBottom.rbegin(); it != topToBottom.rend(); ++it) {
        outBottomToTopClipRects.push_back(*it);
    }
    for (const RECT& imeRc : imeClipRects) {
        outBottomToTopClipRects.push_back(imeRc);
    }
    RECT uRc = outBottomToTopClipRects.front();
    for (size_t i = 1; i < outBottomToTopClipRects.size(); ++i) {
        RECT nextU{};
        UnionRect(&nextU, &uRc, &outBottomToTopClipRects[i]);
        uRc = nextU;
    }
    if (outPopupUnionRect) *outPopupUnionRect = uRc;
    return true;
}

inline bool is_benign_nonblocking_system_overlay(HWND candRoot) {
    if (!candRoot || !IsWindow(candRoot)) return false;
    if (is_ime_overlay_window(candRoot)) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(candRoot, &pid);
    if (pid == GetCurrentProcessId() && !is_streamable_self_window_hwnd(candRoot)) return true;
    wchar_t clsBuf[64]{};
    if (GetClassNameW(candRoot, clsBuf, ARRAYSIZE(clsBuf)) > 0) {
        if (_wcsicmp(clsBuf, L"IME") == 0 ||
            _wcsicmp(clsBuf, L"MSCTFIME UI") == 0 ||
            _wcsicmp(clsBuf, L"tooltips_class32") == 0 ||
            _wcsicmp(clsBuf, L"CursorWindow") == 0) {
            return true;
        }
    }
    return false;
}

inline bool is_windows_shell_surface_window(HWND hw) {
    if (!hw || !IsWindow(hw)) return false;
    wchar_t clsBuf[96]{};
    if (GetClassNameW(hw, clsBuf, ARRAYSIZE(clsBuf)) > 0) {
        if (_wcsicmp(clsBuf, L"Shell_TrayWnd") == 0 ||
            _wcsicmp(clsBuf, L"Shell_SecondaryTrayWnd") == 0 ||
            _wcsicmp(clsBuf, L"Progman") == 0 ||
            _wcsicmp(clsBuf, L"WorkerW") == 0 ||
            _wcsicmp(clsBuf, L"Windows.UI.Core.CoreWindow") == 0 ||
            _wcsicmp(clsBuf, L"XamlExplorerHostIslandWindow") == 0 ||
            _wcsicmp(clsBuf, L"LogonUI Logon Window") == 0 ||
            _wcsicmp(clsBuf, L"Credential Dialog Xaml Host") == 0 ||
            _wcsicmp(clsBuf, L"Desk2XRPhysicalBlackoutWnd") == 0) {
            return true;
        }
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hw, &pid);
    if (pid != 0) {
        std::wstring img = window_tools_detail::query_process_image_path_w(pid);
        if (!img.empty()) {
            const wchar_t* base = img.c_str();
            for (const wchar_t* p = img.c_str(); *p; ++p) {
                if (*p == L'\\' || *p == L'/') base = p + 1;
            }
            if (_wcsicmp(base, L"LockApp.exe") == 0 ||
                _wcsicmp(base, L"LogonUI.exe") == 0 ||
                _wcsicmp(base, L"consent.exe") == 0 ||
                _wcsicmp(base, L"CredentialUIBroker.exe") == 0) {
                return true;
            }
        }
    }
    if (is_hwnd_default_desktop_security_prompt(hw, true)) {
        return true;
    }
    return false;
}

inline void collect_visible_unowned_secondary_popups_above_target(
    HWND targetHwnd,
    std::vector<HWND>& outTopToBottom
) {
    outTopToBottom.clear();
    if (!targetHwnd || !IsWindow(targetHwnd)) return;
    HWND cur = GetTopWindow(nullptr);
    for (int z = 0; z < 160 && cur && cur != targetHwnd; ++z, cur = GetWindow(cur, GW_HWNDNEXT)) {
        if (!IsWindowVisible(cur) || IsIconic(cur)) continue;
        if (GetWindow(cur, GW_OWNER) != nullptr) continue;
        const LONG_PTR ex = GetWindowLongPtrW(cur, GWL_EXSTYLE);
        const LONG_PTR st = GetWindowLongPtrW(cur, GWL_STYLE);
        const bool isEmbeddedSamePidDialog =
            ((ex & WS_EX_APPWINDOW) != 0) &&
            is_wgc_include_secondary_windows_supported() &&
            (find_embedded_same_pid_secondary_dialog_owner(cur, st, ex) == targetHwnd);
        if ((ex & WS_EX_APPWINDOW) != 0 && !isEmbeddedSamePidDialog) continue;
        if ((st & WS_POPUP) == 0 && (ex & WS_EX_TOOLWINDOW) == 0) continue;
        if (is_windows_shell_surface_window(cur)) continue;
        if (!is_hwnd_belonging_to_target_window(cur, targetHwnd)) continue;
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(cur, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
            continue;
        }
        outTopToBottom.push_back(cur);
    }
}

inline bool sync_secondary_popups_z_order_for_wgc(HWND targetHwnd, bool requireTargetForeground = true) {
    if (!targetHwnd || !IsWindow(targetHwnd) || !IsWindowVisible(targetHwnd) || IsIconic(targetHwnd)) {
        return false;
    }
    if ((GetWindowLongPtrW(targetHwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0) {
        return false;
    }
    if (requireTargetForeground) {
        HWND fg = GetForegroundWindow();
        if (!fg || !is_hwnd_belonging_to_target_window(fg, targetHwnd)) {
            return false;
        }
    }

    const RECT targetVisRc = window_tools_detail::query_visible_window_rect(targetHwnd);
    if ((targetVisRc.right - targetVisRc.left) < 80 || (targetVisRc.bottom - targetVisRc.top) < 60) {
        return false;
    }

    std::vector<HWND> topmostPopups; // top-to-bottom order (e.g. [QtPopup, SysShadow])
    HWND firstNonTopmost = nullptr;
    HWND cur = GetTopWindow(nullptr);
    for (int z = 0; z < 160 && cur; ++z, cur = GetWindow(cur, GW_HWNDNEXT)) {
        const LONG_PTR ex = GetWindowLongPtrW(cur, GWL_EXSTYLE);
        if ((ex & WS_EX_TOPMOST) == 0) {
            firstNonTopmost = cur;
            break;
        }
        if (cur == targetHwnd || !IsWindowVisible(cur) || IsIconic(cur)) continue;
        if ((ex & WS_EX_APPWINDOW) != 0) continue;
        const LONG_PTR st = GetWindowLongPtrW(cur, GWL_STYLE);
        if ((st & WS_POPUP) == 0 && (ex & WS_EX_TOOLWINDOW) == 0) continue;
        if (is_windows_shell_surface_window(cur)) continue;
        if (!is_hwnd_belonging_to_target_window(cur, targetHwnd)) continue;
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(cur, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
            continue;
        }
        RECT popRc{};
        if (!GetWindowRect(cur, &popRc)) continue;
        if ((popRc.right - popRc.left) <= 2 || (popRc.bottom - popRc.top) <= 2) continue;
        RECT inter{};
        if (!IntersectRect(&inter, &popRc, &targetVisRc)) continue;
        topmostPopups.push_back(cur);
    }
    if (topmostPopups.empty()) {
        return false;
    }

    bool foreignAboveTarget = false;
    for (int z = 0; z < 64 && firstNonTopmost && firstNonTopmost != targetHwnd;
         ++z, firstNonTopmost = GetWindow(firstNonTopmost, GW_HWNDNEXT)) {
        if (!IsWindowVisible(firstNonTopmost) || IsIconic(firstNonTopmost)) continue;
        DWORD clk = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(firstNonTopmost, DWMWA_CLOAKED, &clk, sizeof(clk))) && clk != 0) {
            continue;
        }
        const LONG_PTR fSt = GetWindowLongPtrW(firstNonTopmost, GWL_STYLE);
        const LONG_PTR fEx = GetWindowLongPtrW(firstNonTopmost, GWL_EXSTYLE);
        const bool fQualifies = ((fSt & WS_POPUP) != 0 || (fEx & WS_EX_TOOLWINDOW) != 0) &&
                                ((fEx & WS_EX_APPWINDOW) == 0) &&
                                is_hwnd_belonging_to_target_window(firstNonTopmost, targetHwnd);
        if (!fQualifies) {
            foreignAboveTarget = true;
            break;
        }
    }

    const DWORD selfTid = GetCurrentThreadId();
    auto swpAsyncFlag = [selfTid](HWND h) -> UINT {
        return (GetWindowThreadProcessId(h, nullptr) == selfTid) ? 0u : SWP_ASYNCWINDOWPOS;
    };

    if (foreignAboveTarget) {
        SetWindowPos(targetHwnd, HWND_TOP, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | swpAsyncFlag(targetHwnd));
        HWND ownedPop = GetLastActivePopup(targetHwnd);
        if (ownedPop && ownedPop != targetHwnd && IsWindow(ownedPop) &&
            IsWindowVisible(ownedPop) && !IsIconic(ownedPop) &&
            is_hwnd_belonging_to_target_window(ownedPop, targetHwnd)) {
            SetWindowPos(ownedPop, HWND_TOP, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | swpAsyncFlag(ownedPop));
        }
    }

    bool anyChanged = false;
    for (auto it = topmostPopups.rbegin(); it != topmostPopups.rend(); ++it) {
        HWND p = *it;
        if (SetWindowPos(p, HWND_NOTOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | swpAsyncFlag(p))) {
            anyChanged = true;
        }
    }
    return anyChanged;
}

inline bool should_composite_app_window_cursor(
    uint64_t selfStreamSessionId,
    uint64_t activePointerStreamId,
    int64_t activePointerAgeMs,
    bool anyVideoStreamFocused,
    bool selfStreamFocused,
    HWND targetHwnd,
    POINT cursorScreenPt,
    bool ignoreSelfProcessOverlay = true
) {
    if (activePointerStreamId != 0 && activePointerAgeMs >= 0 && activePointerAgeMs <= 1500) {
        return activePointerStreamId == selfStreamSessionId;
    }
    if (anyVideoStreamFocused) {
        return selfStreamFocused;
    }
    if (!targetHwnd || !IsWindow(targetHwnd)) return false;
    HWND hit = WindowFromPoint(cursorScreenPt);
    HWND hitRoot = hit ? GetAncestor(hit, GA_ROOT) : nullptr;
    if (!hitRoot) hitRoot = hit;
    const bool benign = hitRoot && ignoreSelfProcessOverlay && is_benign_nonblocking_system_overlay(hitRoot);
    return (!hitRoot) ||
           is_hwnd_belonging_to_target_window(hit, targetHwnd) ||
           benign;
}

inline bool force_app_window_foreground_and_z_top(
    HWND targetHwnd,
    const POINT* optHitPt,
    const std::function<bool(HWND)>& sysBridgeFocusFn,
    bool ignoreSelfProcessOverlay = true
) {
    if (!targetHwnd || !IsWindow(targetHwnd)) return false;
    if (IsIconic(targetHwnd)) {
        ShowWindow(targetHwnd, SW_RESTORE);
        if (IsIconic(targetHwnd) && sysBridgeFocusFn) {
            sysBridgeFocusFn(targetHwnd);
        }
    }

    POINT testPt{};
    if (optHitPt) {
        testPt = *optHitPt;
    } else {
        RECT visRc = window_tools_detail::query_visible_window_rect(targetHwnd);
        testPt.x = (visRc.left + visRc.right) / 2;
        testPt.y = (visRc.top + visRc.bottom) / 2;
    }

    auto checkTopAndFg = [&](bool& outFgOk, bool& outZOk, HWND& outHitRoot) -> bool {
        HWND fg = GetForegroundWindow();
        outFgOk = is_hwnd_belonging_to_target_window(fg, targetHwnd);
        HWND hit = WindowFromPoint(testPt);
        outHitRoot = hit ? GetAncestor(hit, GA_ROOT) : nullptr;
        if (!outHitRoot) outHitRoot = hit;
        const bool benign = outHitRoot && (
            ignoreSelfProcessOverlay
                ? is_benign_nonblocking_system_overlay(outHitRoot)
                : false
        );
        outZOk = (!outHitRoot) || is_hwnd_belonging_to_target_window(hit, targetHwnd) || benign;
        return outFgOk && outZOk;
    };

    bool fgOk = false;
    bool zOk = false;
    HWND hitRoot = nullptr;
    if (checkTopAndFg(fgOk, zOk, hitRoot)) {
        return true;
    }

    auto resolveActiveOwnedPopup = [&]() -> HWND {
        HWND p = GetLastActivePopup(targetHwnd);
        if (p && p != targetHwnd && IsWindow(p) && IsWindowVisible(p) && !IsIconic(p) &&
            is_hwnd_belonging_to_target_window(p, targetHwnd)) {
            return p;
        }
        return nullptr;
    };

    std::vector<HWND> openUnownedPopups;
    if ((GetWindowLongPtrW(targetHwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0) {
        collect_visible_unowned_secondary_popups_above_target(targetHwnd, openUnownedPopups);
    }
    auto resolveActiveUnownedEmbeddedDialog = [&]() -> HWND {
        if (!is_wgc_include_secondary_windows_supported()) return nullptr;
        for (HWND p : openUnownedPopups) {
            if (!p || !IsWindow(p) || !IsWindowVisible(p) || IsIconic(p) || !IsWindowEnabled(p)) continue;
            const LONG_PTR st = GetWindowLongPtrW(p, GWL_STYLE);
            const LONG_PTR ex = GetWindowLongPtrW(p, GWL_EXSTYLE);
            if ((ex & WS_EX_NOACTIVATE) != 0) continue;
            if (find_embedded_same_pid_secondary_dialog_owner(p, st, ex) == targetHwnd) {
                return p;
            }
        }
        return nullptr;
    };
    auto restoreOpenUnownedPopups = [&]() {
        for (auto it = openUnownedPopups.rbegin(); it != openUnownedPopups.rend(); ++it) {
            if (IsWindow(*it) && IsWindowVisible(*it)) {
                SetWindowPos(*it, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
        }
    };

    // Step A: Local Win32 promotion (fast path when ForegroundLock / UIPI allows it)
    HWND activePopup = resolveActiveOwnedPopup();
    HWND unownedEmbeddedDlg = activePopup ? nullptr : resolveActiveUnownedEmbeddedDialog();
    HWND focusHwnd = activePopup ? activePopup : (unownedEmbeddedDlg ? unownedEmbeddedDlg : targetHwnd);
    BringWindowToTop(targetHwnd);
    SetWindowPos(targetHwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    if (activePopup) {
        BringWindowToTop(activePopup);
        SetWindowPos(activePopup, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    }
    restoreOpenUnownedPopups();
    SetForegroundWindow(focusHwnd);
    restoreOpenUnownedPopups();
    if (!checkTopAndFg(fgOk, zOk, hitRoot)) {
        HWND fg = GetForegroundWindow();
        const DWORD curTid = GetCurrentThreadId();
        const DWORD fgTid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
        const DWORD targetTid = GetWindowThreadProcessId(focusHwnd, nullptr);
        const bool attFg = (fgTid != 0 && fgTid != curTid) && (AttachThreadInput(curTid, fgTid, TRUE) != FALSE);
        const bool attTarget = (targetTid != 0 && targetTid != curTid && targetTid != fgTid) &&
                               (AttachThreadInput(curTid, targetTid, TRUE) != FALSE);
        BringWindowToTop(targetHwnd);
        SetWindowPos(targetHwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        if (activePopup) {
            BringWindowToTop(activePopup);
            SetWindowPos(activePopup, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        }
        restoreOpenUnownedPopups();
        SetForegroundWindow(focusHwnd);
        SetActiveWindow(focusHwnd);
        restoreOpenUnownedPopups();
        if (attTarget) AttachThreadInput(curTid, targetTid, FALSE);
        if (attFg) AttachThreadInput(curTid, fgTid, FALSE);
    }

    // Step B: SysBridge Session-1 SYSTEM fallback for ANY window (elevated or non-elevated)
    if (!checkTopAndFg(fgOk, zOk, hitRoot) && sysBridgeFocusFn) {
        activePopup = resolveActiveOwnedPopup();
        unownedEmbeddedDlg = activePopup ? nullptr : resolveActiveUnownedEmbeddedDialog();
        focusHwnd = activePopup ? activePopup : (unownedEmbeddedDlg ? unownedEmbeddedDlg : targetHwnd);
        sysBridgeFocusFn(focusHwnd);
        restoreOpenUnownedPopups();
    }

    // Step C: If a non-shell overlapping app window still occludes testPt, demote topmost (and fall back to SysBridge SYSTEM agent for elevated/UIAccess occluders)
    if (!checkTopAndFg(fgOk, zOk, hitRoot) && !zOk && hitRoot && IsWindow(hitRoot) &&
        !is_hwnd_belonging_to_target_window(hitRoot, targetHwnd) &&
        !(ignoreSelfProcessOverlay && is_benign_nonblocking_system_overlay(hitRoot)) &&
        !is_windows_shell_surface_window(hitRoot)) {
        const LONG_PTR hitEx = GetWindowLongPtrW(hitRoot, GWL_EXSTYLE);
        const LONG_PTR tgtEx = GetWindowLongPtrW(targetHwnd, GWL_EXSTYLE);
        if ((hitEx & WS_EX_TOPMOST) != 0 && (tgtEx & WS_EX_TOPMOST) == 0) {
            SetWindowPos(hitRoot, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            SetWindowPos(targetHwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
            activePopup = resolveActiveOwnedPopup();
            unownedEmbeddedDlg = activePopup ? nullptr : resolveActiveUnownedEmbeddedDialog();
            focusHwnd = activePopup ? activePopup : (unownedEmbeddedDlg ? unownedEmbeddedDlg : targetHwnd);
            if (activePopup) {
                SetWindowPos(activePopup, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
            }
            restoreOpenUnownedPopups();
        }
        if (!checkTopAndFg(fgOk, zOk, hitRoot) && sysBridgeFocusFn) {
            activePopup = resolveActiveOwnedPopup();
            unownedEmbeddedDlg = activePopup ? nullptr : resolveActiveUnownedEmbeddedDialog();
            focusHwnd = activePopup ? activePopup : (unownedEmbeddedDlg ? unownedEmbeddedDlg : targetHwnd);
            sysBridgeFocusFn(focusHwnd);
            restoreOpenUnownedPopups();
        }
    }

    return checkTopAndFg(fgOk, zOk, hitRoot) || fgOk;
}

inline bool clamp_owned_dialog_inside_target_window(HWND targetHwnd, bool ignoreMouseButtons = false) {
    if (!targetHwnd || !IsWindow(targetHwnd) || !IsWindowVisible(targetHwnd) || IsIconic(targetHwnd)) {
        return false;
    }
    if (!ignoreMouseButtons) {
        if (((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0) {
            return false;
        }
    }

    HWND popup = GetLastActivePopup(targetHwnd);
    if (!popup || popup == targetHwnd || !IsWindow(popup) || !IsWindowVisible(popup) ||
        IsIconic(popup) || IsZoomed(popup)) {
        return false;
    }
    if (!GetWindow(popup, GW_OWNER) || !is_hwnd_belonging_to_target_window(popup, targetHwnd)) {
        return false;
    }

    const LONG_PTR style = GetWindowLongPtrW(popup, GWL_STYLE);
    const LONG_PTR exStyle = GetWindowLongPtrW(popup, GWL_EXSTYLE);
    if ((exStyle & WS_EX_APPWINDOW) != 0) return false;
    if ((style & WS_POPUP) == 0 && (exStyle & WS_EX_TOOLWINDOW) == 0) return false;

    wchar_t clsBuf[96]{};
    const int clsLen = GetClassNameW(popup, clsBuf, ARRAYSIZE(clsBuf));
    const bool isStdDialogCls = (clsLen > 0) && (_wcsicmp(clsBuf, L"#32770") == 0);
    if (clsLen > 0) {
        if (_wcsicmp(clsBuf, L"#32768") == 0 ||
            _wcsicmp(clsBuf, L"ComboLBox") == 0 ||
            _wcsicmp(clsBuf, L"Auto-Suggest Dropdown") == 0 ||
            _wcsicmp(clsBuf, L"tooltips_class32") == 0 ||
            _wcsicmp(clsBuf, L"Xaml_WindowedPopupClass") == 0 ||
            _wcsicmp(clsBuf, L"PopupHost") == 0 ||
            _wcsicmp(clsBuf, L"Microsoft.UI.Content.PopupWindowSiteBridge") == 0) {
            return false;
        }
    }
    const bool isTitledDialog = isStdDialogCls ||
                                ((style & WS_CAPTION) == WS_CAPTION) ||
                                ((exStyle & WS_EX_DLGMODALFRAME) != 0);
    if (!isTitledDialog) return false;
    if (!isStdDialogCls && GetWindowTextLengthW(popup) <= 0) return false;

    const RECT tVis = window_tools_detail::query_visible_window_rect(targetHwnd);
    const RECT pVis = window_tools_detail::query_visible_window_rect(popup);
    RECT pRaw{};
    if (!GetWindowRect(popup, &pRaw)) return false;

    const int tw = tVis.right - tVis.left;
    const int th = tVis.bottom - tVis.top;
    const int pw = pVis.right - pVis.left;
    const int ph = pVis.bottom - pVis.top;
    if (tw < 120 || th < 80 || pw < 80 || ph < 60 || pw > tw || ph > th) {
        return false;
    }

    if (pVis.left >= tVis.left - 2 && pVis.top >= tVis.top - 2 &&
        pVis.right <= tVis.right + 2 && pVis.bottom <= tVis.bottom + 2) {
        return false;
    }

    const int newVisX = std::clamp<int>(static_cast<int>(pVis.left), static_cast<int>(tVis.left), static_cast<int>(tVis.right) - pw);
    const int newVisY = std::clamp<int>(static_cast<int>(pVis.top), static_cast<int>(tVis.top), static_cast<int>(tVis.bottom) - ph);
    const int newRawX = newVisX + static_cast<int>(pRaw.left - pVis.left);
    const int newRawY = newVisY + static_cast<int>(pRaw.top - pVis.top);

    const UINT asyncFlag = (GetWindowThreadProcessId(popup, nullptr) == GetCurrentThreadId())
                               ? 0u
                               : SWP_ASYNCWINDOWPOS;
    return SetWindowPos(popup, nullptr, newRawX, newRawY, 0, 0,
                        SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | asyncFlag) != FALSE;
}

struct UiaFocusTraits {
    long controlType = 0;           // UIA_*ControlTypeId
    bool isEnabled = true;
    bool isPassword = false;
    bool isReadOnly = false;
    bool hasValuePattern = false;
    bool hasTextEditPattern = false;
    int textSelectionWritable = -1; // -1 unknown, 0 read-only, 1 writable
    std::string ariaRoleLower;
    std::string classNameLower;
    bool hasWin32Caret = false;
    bool isWin32EditableClass = false;
};

inline bool classify_uia_editable_focus(const UiaFocusTraits& t, std::string* outReason = nullptr) {
    auto ret = [&](bool editable, const char* reason) -> bool {
        if (outReason) *outReason = reason;
        return editable;
    };
    if (!t.isEnabled) return ret(false, "disabled");
    if (t.isPassword) return ret(true, "uia_password");
    if (t.controlType == UIA_EditControlTypeId) {
        return t.isReadOnly ? ret(false, "edit_readonly") : ret(true, "uia_edit");
    }
    if (t.controlType == UIA_ComboBoxControlTypeId) {
        return (!t.isReadOnly && (t.hasTextEditPattern || t.hasWin32Caret || t.isWin32EditableClass))
                   ? ret(true, "uia_combobox_editable")
                   : ret(false, "combobox_readonly");
    }
    switch (t.controlType) {
        case UIA_ButtonControlTypeId:
        case UIA_CheckBoxControlTypeId:
        case UIA_RadioButtonControlTypeId:
        case UIA_HyperlinkControlTypeId:
        case UIA_TabItemControlTypeId:
        case UIA_TabControlTypeId:
        case UIA_MenuItemControlTypeId:
        case UIA_MenuControlTypeId:
        case UIA_MenuBarControlTypeId:
        case UIA_ListItemControlTypeId:
        case UIA_ListControlTypeId:
        case UIA_TreeItemControlTypeId:
        case UIA_TreeControlTypeId:
        case UIA_DataItemControlTypeId:
        case UIA_ImageControlTypeId:
        case UIA_ScrollBarControlTypeId:
        case UIA_SliderControlTypeId:
        case UIA_TitleBarControlTypeId:
        case UIA_ToolBarControlTypeId:
        case UIA_HeaderControlTypeId:
        case UIA_HeaderItemControlTypeId:
        case UIA_StatusBarControlTypeId:
        case UIA_ThumbControlTypeId:
        case UIA_SplitButtonControlTypeId:
        case UIA_CalendarControlTypeId:
        case UIA_WindowControlTypeId:
            return ret(false, "uia_non_text");
        default:
            break;
    }
    if (!t.isReadOnly && (t.ariaRoleLower == "textbox" || t.ariaRoleLower == "searchbox")) {
        return ret(true, "uia_aria_textbox");
    }
    if (t.classNameLower == "consolewindowclass" ||
        t.classNameLower == "cascadia_hosting_window_class" ||
        t.classNameLower == "termcontrol") {
        return ret(true, "terminal");
    }
    if (t.controlType == UIA_DocumentControlTypeId ||
        t.controlType == UIA_CustomControlTypeId ||
        t.controlType == UIA_PaneControlTypeId ||
        t.controlType == UIA_GroupControlTypeId ||
        t.controlType == 0) {
        if (t.isReadOnly) return ret(false, "doc_readonly");
        if (t.textSelectionWritable == 1) return ret(true, "uia_text_selection_writable");
        if (t.textSelectionWritable == 0) return ret(false, "uia_text_selection_readonly");
        if (t.hasTextEditPattern) return ret(true, "uia_text_edit_pattern");
        if (t.controlType == UIA_DocumentControlTypeId && t.hasValuePattern) {
            return ret(true, "uia_doc_value_writable");
        }
        if (t.hasWin32Caret) return ret(true, "win32_caret");
        if (t.isWin32EditableClass) return ret(true, "win32_edit_class");
    }
    return ret(false, "not_editable");
}

inline bool detect_focused_editable_text_box(std::string* outReason = nullptr, long* outControlType = nullptr) {
    if (outReason) *outReason = "init";
    if (outControlType) *outControlType = 0;

    UiaFocusTraits traits;

    HWND fg = GetForegroundWindow();
    if (fg && IsWindow(fg)) {
        wchar_t fgCls[128]{};
        if (GetClassNameW(fg, fgCls, ARRAYSIZE(fgCls)) > 0) {
            std::string clsLower = ascii_lower_copy(wide_to_utf8(fgCls));
            if (clsLower == "consolewindowclass" || clsLower == "cascadia_hosting_window_class") {
                traits.classNameLower = clsLower;
            }
        }
        DWORD fgTid = GetWindowThreadProcessId(fg, nullptr);
        if (fgTid != 0) {
            GUITHREADINFO gti{};
            gti.cbSize = sizeof(gti);
            if (GetGUIThreadInfo(fgTid, &gti)) {
                if (gti.hwndCaret && IsWindow(gti.hwndCaret) && gti.rcCaret.bottom > gti.rcCaret.top) {
                    traits.hasWin32Caret = true;
                }
                if (gti.hwndFocus && IsWindow(gti.hwndFocus)) {
                    wchar_t focCls[128]{};
                    if (GetClassNameW(gti.hwndFocus, focCls, ARRAYSIZE(focCls)) > 0) {
                        std::string focLower = ascii_lower_copy(wide_to_utf8(focCls));
                        if (focLower == "edit" || focLower.find("richedit") != std::string::npos) {
                            LONG_PTR st = GetWindowLongPtrW(gti.hwndFocus, GWL_STYLE);
                            if ((st & ES_READONLY) == 0) {
                                traits.isWin32EditableClass = true;
                            } else {
                                traits.isReadOnly = true;
                            }
                        } else if (focLower == "consolewindowclass" ||
                                   focLower == "cascadia_hosting_window_class" ||
                                   focLower == "termcontrol") {
                            traits.classNameLower = focLower;
                        }
                    }
                }
            }
        }
    }

    struct ComInitGuard {
        bool shouldUninit = false;
        explicit ComInitGuard() {
            HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            shouldUninit = SUCCEEDED(hr);
        }
        ~ComInitGuard() {
            if (shouldUninit) CoUninitialize();
        }
    } comGuard;

    try {
        winrt::com_ptr<IUIAutomation> uia;
        HRESULT hr = CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                      __uuidof(IUIAutomation), uia.put_void());
        if (SUCCEEDED(hr) && uia) {
            winrt::com_ptr<IUIAutomationElement> elem;
            if (SUCCEEDED(uia->GetFocusedElement(elem.put())) && elem) {
                CONTROLTYPEID ct = 0;
                if (SUCCEEDED(elem->get_CurrentControlType(&ct))) {
                    traits.controlType = static_cast<long>(ct);
                    if (outControlType) *outControlType = traits.controlType;
                }
                BOOL bEnabled = TRUE;
                if (SUCCEEDED(elem->get_CurrentIsEnabled(&bEnabled))) {
                    traits.isEnabled = (bEnabled != FALSE);
                }
                BOOL bPwd = FALSE;
                if (SUCCEEDED(elem->get_CurrentIsPassword(&bPwd))) {
                    traits.isPassword = (bPwd != FALSE);
                }
                auto readBoolProp = [&](PROPERTYID pid, bool& dst) {
                    VARIANT v{};
                    VariantInit(&v);
                    if (SUCCEEDED(elem->GetCurrentPropertyValue(pid, &v))) {
                        if (v.vt == VT_BOOL) {
                            dst = (v.boolVal == VARIANT_TRUE);
                        }
                    }
                    VariantClear(&v);
                };
                readBoolProp(UIA_ValueIsReadOnlyPropertyId, traits.isReadOnly);
                readBoolProp(UIA_IsValuePatternAvailablePropertyId, traits.hasValuePattern);
                readBoolProp(UIA_IsTextEditPatternAvailablePropertyId, traits.hasTextEditPattern);
                bool hasTextPattern = false;
                readBoolProp(UIA_IsTextPatternAvailablePropertyId, hasTextPattern);

                VARIANT vRole{};
                VariantInit(&vRole);
                if (SUCCEEDED(elem->GetCurrentPropertyValue(UIA_AriaRolePropertyId, &vRole))) {
                    if (vRole.vt == VT_BSTR && vRole.bstrVal) {
                        traits.ariaRoleLower = ascii_lower_copy(wide_to_utf8(vRole.bstrVal));
                    }
                }
                VariantClear(&vRole);

                BSTR bCls = nullptr;
                if (SUCCEEDED(elem->get_CurrentClassName(&bCls)) && bCls) {
                    std::string uiaCls = ascii_lower_copy(wide_to_utf8(bCls));
                    if (!uiaCls.empty() && traits.classNameLower.empty()) {
                        traits.classNameLower = uiaCls;
                    }
                    SysFreeString(bCls);
                }

                if ((traits.controlType == UIA_DocumentControlTypeId ||
                     traits.controlType == UIA_CustomControlTypeId ||
                     traits.controlType == UIA_PaneControlTypeId ||
                     traits.controlType == UIA_GroupControlTypeId) &&
                    hasTextPattern) {
                    winrt::com_ptr<IUIAutomationTextPattern> tp;
                    if (SUCCEEDED(elem->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(tp.put()))) && tp) {
                        winrt::com_ptr<IUIAutomationTextRangeArray> ranges;
                        if (SUCCEEDED(tp->GetSelection(ranges.put())) && ranges) {
                            int len = 0;
                            if (SUCCEEDED(ranges->get_Length(&len)) && len > 0) {
                                winrt::com_ptr<IUIAutomationTextRange> range;
                                if (SUCCEEDED(ranges->GetElement(0, range.put())) && range) {
                                    VARIANT roVar{};
                                    VariantInit(&roVar);
                                    if (SUCCEEDED(range->GetAttributeValue(UIA_IsReadOnlyAttributeId, &roVar))) {
                                        if (roVar.vt == VT_BOOL) {
                                            traits.textSelectionWritable = (roVar.boolVal == VARIANT_FALSE) ? 1 : 0;
                                        }
                                    }
                                    VariantClear(&roVar);
                                }
                            }
                        }
                    }
                }
            }
        }
    } catch (...) {
        // Never allow UIA/COM errors to propagate out of HTTP handler.
    }

    return classify_uia_editable_focus(traits, outReason);
}

} // namespace desk2xr
