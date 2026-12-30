#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <propsys.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <UIAutomation.h>
#include <winrt/base.h>

#include "sources.hpp"
#include "window_tools_win.hpp"
#include "text_json_win.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cwctype>
#include <fstream>
#include <functional>
#include <iomanip>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

namespace desk2xr {

struct JumpListMenuItem {
    std::string title;
    std::string token; // "cd:<hash>:<offset>" or "ad:<hash>:<stmHex>"
};

struct JumpListMenuSection {
    std::string kind;  // "pinned" | "recent" | "custom" | "tasks"
    std::string title;
    std::vector<JumpListMenuItem> items;
};

namespace jumplist_detail {

inline bool is_lower_hex_string(const std::string& s, size_t minLen = 1, size_t maxLen = 32) {
    if (s.size() < minLen || s.size() > maxLen) return false;
    for (char ch : s) {
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) return false;
    }
    return true;
}

inline bool is_digits_string(const std::string& s, size_t minLen = 1, size_t maxLen = 16) {
    if (s.size() < minLen || s.size() > maxLen) return false;
    for (char ch : s) {
        if (ch < '0' || ch > '9') return false;
    }
    return true;
}

inline uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8u);
}

inline uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

inline int32_t read_i32_le(const uint8_t* p) {
    return static_cast<int32_t>(read_u32_le(p));
}

inline std::wstring resolve_indirect_string_w(const std::wstring& input) {
    if (input.empty() || input[0] != L'@') return input;
    wchar_t buf[1024]{};
    if (SUCCEEDED(SHLoadIndirectString(input.c_str(), buf, static_cast<UINT>(ARRAYSIZE(buf)), nullptr))) {
        return std::wstring(buf);
    }
    return input;
}

inline std::wstring trim_wide(std::wstring s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == L' ' || s[b] == L'\t' || s[b] == L'\r' || s[b] == L'\n')) ++b;
    size_t e = s.size();
    while (e > b && (s[e - 1] == L' ' || s[e - 1] == L'\t' || s[e - 1] == L'\r' || s[e - 1] == L'\n')) --e;
    return s.substr(b, e - b);
}

inline std::wstring strip_jumplist_mnemonic_w(std::wstring title) {
    title = trim_wide(title);
    if (title.size() >= 4 && title.back() == L')') {
        const size_t openPos = title.size() - 4;
        if (title[openPos] == L'(' && title[openPos + 1] == L'&' &&
            std::iswalpha(title[openPos + 2]) && title[openPos + 2] < 0x80) {
            return trim_wide(title.substr(0, openPos));
        }
    }
    if (title.size() >= 4 && title.back() == L')') {
        const size_t openPos = title.size() - 3;
        if (title[openPos] == L'(' &&
            title[openPos + 1] >= L'A' && title[openPos + 1] <= L'Z') {
            bool hasNonAsciiBefore = false;
            for (size_t i = 0; i < openPos; ++i) {
                if (title[i] >= 0x80) {
                    hasNonAsciiBefore = true;
                    break;
                }
            }
            if (hasNonAsciiBefore) {
                return trim_wide(title.substr(0, openPos));
            }
        }
    }
    return title;
}

inline std::string get_recent_subdir_path_w_to_str(const wchar_t* subdir, const std::string& filename, std::wstring& outFullPath) {
    outFullPath.clear();
    PWSTR roaming = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming)) || !roaming) {
        return {};
    }
    std::wstring p(roaming);
    CoTaskMemFree(roaming);
    p += L"\\Microsoft\\Windows\\Recent\\";
    p += subdir;
    p += L"\\";
    p += window_tools_detail::utf8_to_wide_local(filename);
    outFullPath = p;
    return wide_to_utf8(p);
}

inline bool read_file_bytes_limited(const std::wstring& path, size_t maxBytes, std::vector<uint8_t>& outBytes) {
    outBytes.clear();
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER li{};
    if (!GetFileSizeEx(hf, &li) || li.QuadPart <= 0 || static_cast<uint64_t>(li.QuadPart) > maxBytes) {
        CloseHandle(hf);
        return false;
    }
    const size_t sz = static_cast<size_t>(li.QuadPart);
    outBytes.resize(sz);
    size_t got = 0;
    while (got < sz) {
        DWORD rd = 0;
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(sz - got, 65536u));
        if (!ReadFile(hf, outBytes.data() + got, chunk, &rd, nullptr) || rd == 0) {
            break;
        }
        got += rd;
    }
    CloseHandle(hf);
    if (got != sz) {
        outBytes.clear();
        return false;
    }
    return true;
}

inline std::wstring read_shell_link_title_w(IShellLinkW* sl) {
    if (!sl) return {};
    static const PROPERTYKEY kPkeyTitle = {
        {0xF29F85E0, 0x4FF9, 0x1068, {0xAB, 0x91, 0x08, 0x00, 0x2B, 0x27, 0xB3, 0xD9}},
        2
    };
    winrt::com_ptr<IPropertyStore> ps;
    if (SUCCEEDED(sl->QueryInterface(IID_PPV_ARGS(ps.put()))) && ps) {
        PROPVARIANT pv{};
        PropVariantInit(&pv);
        std::wstring title;
        if (SUCCEEDED(ps->GetValue(kPkeyTitle, &pv))) {
            if ((pv.vt == VT_LPWSTR || pv.vt == VT_BSTR) && pv.pwszVal && pv.pwszVal[0] != L'\0') {
                title = pv.pwszVal;
            }
        }
        PropVariantClear(&pv);
        if (!title.empty()) {
            return strip_jumplist_mnemonic_w(resolve_indirect_string_w(title));
        }
    }
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (SUCCEEDED(sl->GetIDList(&pidl)) && pidl) {
        PWSTR disp = nullptr;
        std::wstring name;
        if (SUCCEEDED(SHGetNameFromIDList(pidl, SIGDN_NORMALDISPLAY, &disp)) && disp) {
            name = disp;
            CoTaskMemFree(disp);
        }
        CoTaskMemFree(pidl);
        if (!name.empty()) return trim_wide(name);
    }
    wchar_t desc[512]{};
    if (SUCCEEDED(sl->GetDescription(desc, ARRAYSIZE(desc))) && desc[0] != L'\0') {
        return strip_jumplist_mnemonic_w(resolve_indirect_string_w(desc));
    }
    wchar_t pathBuf[MAX_PATH * 2]{};
    if (SUCCEEDED(sl->GetPath(pathBuf, ARRAYSIZE(pathBuf), nullptr, 0)) && pathBuf[0] != L'\0') {
        std::wstring base = window_tools_detail::wide_basename(pathBuf);
        if (!base.empty()) return base;
    }
    return {};
}

inline bool is_shell_link_separator(IShellLinkW* sl) {
    if (!sl) return false;
    static const PROPERTYKEY kPkeySep = {
        {0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}},
        6
    };
    winrt::com_ptr<IPropertyStore> ps;
    if (FAILED(sl->QueryInterface(IID_PPV_ARGS(ps.put()))) || !ps) return false;
    PROPVARIANT pv{};
    PropVariantInit(&pv);
    bool isSep = false;
    if (SUCCEEDED(ps->GetValue(kPkeySep, &pv))) {
        if (pv.vt == VT_BOOL && pv.boolVal != VARIANT_FALSE) {
            isSep = true;
        }
    }
    PropVariantClear(&pv);
    return isSep;
}

inline bool execute_loaded_shell_link(IShellLinkW* sl) {
    if (!sl) return false;
    wchar_t pathBuf[MAX_PATH * 2]{};
    wchar_t argsBuf[2048]{};
    wchar_t dirBuf[MAX_PATH * 2]{};
    int showCmd = SW_SHOWNORMAL;
    sl->GetPath(pathBuf, ARRAYSIZE(pathBuf), nullptr, 0);
    sl->GetArguments(argsBuf, ARRAYSIZE(argsBuf));
    sl->GetWorkingDirectory(dirBuf, ARRAYSIZE(dirBuf));
    sl->GetShowCmd(&showCmd);
    if (showCmd <= 0) showCmd = SW_SHOWNORMAL;

    if (pathBuf[0] != L'\0') {
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_FLAG_NO_UI;
        sei.lpVerb = L"open";
        sei.lpFile = pathBuf;
        sei.lpParameters = (argsBuf[0] != L'\0') ? argsBuf : nullptr;
        sei.lpDirectory = (dirBuf[0] != L'\0') ? dirBuf : nullptr;
        sei.nShow = showCmd;
        if (ShellExecuteExW(&sei)) {
            return true;
        }
    }

    PIDLIST_ABSOLUTE pidl = nullptr;
    if (SUCCEEDED(sl->GetIDList(&pidl)) && pidl) {
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_IDLIST | SEE_MASK_FLAG_NO_UI;
        sei.lpVerb = L"open";
        sei.lpIDList = pidl;
        sei.lpParameters = (argsBuf[0] != L'\0') ? argsBuf : nullptr;
        sei.lpDirectory = (dirBuf[0] != L'\0') ? dirBuf : nullptr;
        sei.nShow = showCmd;
        const BOOL ok = ShellExecuteExW(&sei);
        CoTaskMemFree(pidl);
        if (ok) return true;
    }
    return false;
}

inline std::vector<std::wstring> collect_jumplist_candidate_ids(
    const std::string& appIdUtf8,
    HWND targetHwnd
) {
    std::vector<std::wstring> out;
    auto pushUnique = [&](const std::wstring& s) {
        if (s.empty()) return;
        std::wstring lower = window_tools_detail::to_lower_wide(s);
        for (const auto& ex : out) {
            if (window_tools_detail::to_lower_wide(ex) == lower) return;
        }
        out.push_back(s);
    };

    const std::wstring appIdW = window_tools_detail::utf8_to_wide_local(appIdUtf8);
    pushUnique(appIdW);
    if (targetHwnd && IsWindow(targetHwnd)) {
        DWORD effPid = 0;
        const std::wstring exePath = window_tools_detail::resolve_window_exe_path_w(targetHwnd, effPid);
        pushUnique(window_tools_detail::resolve_window_aumid_w(targetHwnd, effPid));
        pushUnique(exePath);
    }
    if (!appIdW.empty()) {
        pushUnique(window_tools_detail::resolve_taskbar_appid_exe_or_target_w(appIdW));
    }
    return out;
}

inline bool is_clsid_shell_link_at(const uint8_t* p) {
    static const uint8_t kClsidShellLink[16] = {
        0x01, 0x14, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46
    };
    return std::memcmp(p, kClsidShellLink, 16) == 0;
}

inline bool file_exists_w(const std::wstring& p) {
    DWORD attr = GetFileAttributesW(p.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

inline bool contains_ci_utf8(const std::string& hay, const std::string& needle) {
    if (needle.empty() || hay.empty()) return false;
    return ascii_lower_copy(hay).find(ascii_lower_copy(needle)) != std::string::npos;
}

} // namespace jumplist_detail

inline std::string compute_jumplist_appid_crc64_hex(const std::wstring& appIdW) {
    if (appIdW.empty()) return {};
    std::wstring upper = appIdW;
    CharUpperBuffW(upper.data(), static_cast<DWORD>(upper.size()));
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(upper.data());
    const size_t nBytes = upper.size() * sizeof(wchar_t);
    static constexpr uint64_t kPoly = 0x92C64265D32139A4ULL;
    uint64_t crc = 0xFFFFFFFFFFFFFFFFULL;
    for (size_t i = 0; i < nBytes; ++i) {
        crc ^= static_cast<uint64_t>(bytes[i]);
        for (int b = 0; b < 8; ++b) {
            if ((crc & 1ULL) != 0ULL) {
                crc = (crc >> 1u) ^ kPoly;
            } else {
                crc >>= 1u;
            }
        }
    }
    std::ostringstream oss;
    oss << std::hex << crc;
    return oss.str();
}

inline bool close_app_window_hwnd(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || (pid == GetCurrentProcessId() && !is_streamable_self_window_hwnd(hwnd))) return false;
    BOOL ok = PostMessageW(hwnd, WM_CLOSE, 0, 0);
    if (!ok) {
        ok = PostMessageW(hwnd, WM_SYSCOMMAND, SC_CLOSE, 0);
    }
    invalidate_top_level_windows_epoch_cache();
    return ok != FALSE;
}

inline bool parse_custom_destinations_file(
    const std::wstring& filePath,
    const std::string& hashHex,
    std::vector<JumpListMenuSection>& outSections
) {
    std::vector<uint8_t> data;
    if (!jumplist_detail::read_file_bytes_limited(filePath, 2u * 1024u * 1024u, data)) return false;
    if (data.size() < 16u) return false;

    const uint32_t catCount = jumplist_detail::read_u32_le(data.data() + 4);
    if (catCount == 0u || catCount > 16u) return false;

    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool needUninit = (hrCo == S_OK || hrCo == S_FALSE);
    struct CoGuard { bool a; ~CoGuard() { if (a) CoUninitialize(); } } guard{ needUninit };

    size_t pos = 12u;
    bool parsedAny = false;
    for (uint32_t c = 0; c < catCount && pos + 4u <= data.size(); ++c) {
        const uint32_t catType = jumplist_detail::read_u32_le(data.data() + pos);
        pos += 4u;

        std::string kind;
        std::string catTitle;
        uint32_t itemCount = 0u;
        if (catType == 0u) {
            if (pos + 2u > data.size()) break;
            const uint16_t cch = jumplist_detail::read_u16_le(data.data() + pos);
            pos += 2u;
            if (pos + static_cast<size_t>(cch) * 2u + 4u > data.size()) break;
            std::wstring titleW(reinterpret_cast<const wchar_t*>(data.data() + pos), cch);
            pos += static_cast<size_t>(cch) * 2u;
            titleW = jumplist_detail::trim_wide(jumplist_detail::resolve_indirect_string_w(titleW));
            catTitle = wide_to_utf8(titleW);
            itemCount = jumplist_detail::read_u32_le(data.data() + pos);
            pos += 4u;
            kind = "custom";
        } else if (catType == 1u) {
            if (pos + 4u > data.size()) break;
            pos += 4u; // known category id (1=Frequent, 2=Recent)
            itemCount = 0u;
        } else if (catType == 2u) {
            if (pos + 4u > data.size()) break;
            itemCount = jumplist_detail::read_u32_le(data.data() + pos);
            pos += 4u;
            kind = "tasks";
            catTitle = "Tasks";
        } else {
            break;
        }

        if (itemCount > 64u) break;
        JumpListMenuSection sec;
        sec.kind = kind;
        sec.title = catTitle;

        for (uint32_t i = 0; i < itemCount && pos + 16u <= data.size(); ++i) {
            const size_t linkOffset = pos;
            if (!jumplist_detail::is_clsid_shell_link_at(data.data() + pos)) {
                return parsedAny;
            }
            pos += 16u;
            const size_t rem = data.size() - pos;
            if (rem == 0u) return parsedAny;

            winrt::com_ptr<IStream> stm;
            stm.attach(SHCreateMemStream(data.data() + pos, static_cast<UINT>(rem)));
            if (!stm) return parsedAny;

            winrt::com_ptr<IShellLinkW> sl;
            winrt::com_ptr<IPersistStream> ps;
            if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(sl.put()))) ||
                !sl || FAILED(sl->QueryInterface(IID_PPV_ARGS(ps.put()))) || !ps) {
                return parsedAny;
            }
            if (FAILED(ps->Load(stm.get()))) {
                return parsedAny;
            }
            LARGE_INTEGER zero{};
            ULARGE_INTEGER curPos{};
            if (FAILED(stm->Seek(zero, STREAM_SEEK_CUR, &curPos)) || curPos.QuadPart > rem) {
                return parsedAny;
            }
            pos += static_cast<size_t>(curPos.QuadPart);

            if (!kind.empty() && sec.items.size() < 12u && !jumplist_detail::is_shell_link_separator(sl.get())) {
                std::wstring titleW = jumplist_detail::read_shell_link_title_w(sl.get());
                std::string title = wide_to_utf8(titleW);
                if (!title.empty()) {
                    sec.items.push_back({ std::move(title), "cd:" + hashHex + ":" + std::to_string(linkOffset) });
                }
            }
        }

        if (!sec.items.empty()) {
            outSections.push_back(std::move(sec));
            parsedAny = true;
        }
        if (pos + 4u <= data.size() &&
            data[pos] == 0xAB && data[pos + 1] == 0xFB && data[pos + 2] == 0xBF && data[pos + 3] == 0xBA) {
            pos += 4u;
        }
    }
    return parsedAny;
}

inline bool parse_automatic_destinations_file(
    const std::wstring& filePath,
    const std::string& hashHex,
    bool includeRecent,
    std::vector<JumpListMenuSection>& outSections
) {
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool needUninit = (hrCo == S_OK || hrCo == S_FALSE);
    struct CoGuard { bool a; ~CoGuard() { if (a) CoUninitialize(); } } guard{ needUninit };

    winrt::com_ptr<IStorage> stg;
    if (FAILED(StgOpenStorage(filePath.c_str(), nullptr, STGM_READ | STGM_SHARE_DENY_WRITE, nullptr, 0, stg.put())) || !stg) {
        return false;
    }
    winrt::com_ptr<IStream> dl;
    if (FAILED(stg->OpenStream(L"DestList", nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, dl.put())) || !dl) {
        return false;
    }

    std::vector<uint8_t> buf;
    buf.reserve(16384u);
    uint8_t chunk[4096]{};
    while (buf.size() < 512u * 1024u) {
        ULONG rd = 0;
        HRESULT hr = dl->Read(chunk, sizeof(chunk), &rd);
        if (rd > 0) buf.insert(buf.end(), chunk, chunk + rd);
        if (FAILED(hr) || rd < sizeof(chunk)) break;
    }
    if (buf.size() < 32u) return false;

    const int32_t ver = jumplist_detail::read_i32_le(buf.data());
    if (ver < 3 || ver > 8) return false;

    struct RawDestEntry {
        uint32_t entryId = 0;
        int32_t pinIdx = -1;
        std::wstring rawStr;
    };
    std::vector<RawDestEntry> pinnedEntries;
    std::vector<RawDestEntry> recentEntries;

    const size_t trailerBytes = (ver >= 4) ? 4u : 0u;
    const size_t hdrSize = (ver >= 3) ? 128u : 112u;
    size_t off = 32u;
    int guardCount = 0;
    while (off + hdrSize + 2u <= buf.size() && guardCount++ < 512) {
        const uint32_t entryId = jumplist_detail::read_u32_le(buf.data() + off + 88u);
        const int32_t pinIdx = jumplist_detail::read_i32_le(buf.data() + off + 108u);
        const uint16_t strChars = jumplist_detail::read_u16_le(buf.data() + off + hdrSize);
        const size_t strBytes = static_cast<size_t>(strChars) * 2u;
        if (off + hdrSize + 2u + strBytes + trailerBytes > buf.size()) break;
        std::wstring rawStr(reinterpret_cast<const wchar_t*>(buf.data() + off + hdrSize + 2u), strChars);
        off += hdrSize + 2u + strBytes + trailerBytes;

        if (entryId == 0u) continue;
        if (pinIdx >= 0) {
            pinnedEntries.push_back({ entryId, pinIdx, std::move(rawStr) });
        } else if (includeRecent && recentEntries.size() < 8u) {
            recentEntries.push_back({ entryId, pinIdx, std::move(rawStr) });
        }
    }

    std::sort(pinnedEntries.begin(), pinnedEntries.end(), [](const RawDestEntry& a, const RawDestEntry& b) {
        return a.pinIdx < b.pinIdx;
    });
    if (pinnedEntries.size() > 6u) pinnedEntries.resize(6u);

    auto loadEntryTitle = [&](const RawDestEntry& e, std::string& outTitle, std::string& outStmHex) -> bool {
        std::ostringstream oss;
        oss << std::hex << e.entryId;
        outStmHex = oss.str();
        std::wstring stmNameW = window_tools_detail::utf8_to_wide_local(outStmHex);
        winrt::com_ptr<IStream> stm;
        if (SUCCEEDED(stg->OpenStream(stmNameW.c_str(), nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, stm.put())) && stm) {
            winrt::com_ptr<IShellLinkW> sl;
            winrt::com_ptr<IPersistStream> ps;
            if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(sl.put()))) &&
                sl && SUCCEEDED(sl->QueryInterface(IID_PPV_ARGS(ps.put()))) && ps &&
                SUCCEEDED(ps->Load(stm.get()))) {
                std::wstring t = jumplist_detail::read_shell_link_title_w(sl.get());
                if (!t.empty()) {
                    outTitle = wide_to_utf8(t);
                    return true;
                }
            }
        }
        return false;
    };

    bool any = false;
    JumpListMenuSection pinnedSec;
    pinnedSec.kind = "pinned";
    pinnedSec.title = "Pinned";
    for (const auto& e : pinnedEntries) {
        std::string title, stmHex;
        if (loadEntryTitle(e, title, stmHex) && !title.empty()) {
            pinnedSec.items.push_back({ std::move(title), "ad:" + hashHex + ":" + stmHex });
        }
    }
    if (!pinnedSec.items.empty()) {
        outSections.push_back(std::move(pinnedSec));
        any = true;
    }

    if (includeRecent) {
        JumpListMenuSection recentSec;
        recentSec.kind = "recent";
        recentSec.title = "Recent";
        for (const auto& e : recentEntries) {
            if (recentSec.items.size() >= 5u) break;
            std::string title, stmHex;
            if (loadEntryTitle(e, title, stmHex) && !title.empty()) {
                recentSec.items.push_back({ std::move(title), "ad:" + hashHex + ":" + stmHex });
            }
        }
        if (!recentSec.items.empty()) {
            outSections.push_back(std::move(recentSec));
            any = true;
        }
    }
    return any;
}

inline std::string build_shell_taskbar_menu_json(
    const std::string& appIdUtf8,
    const std::string& fallbackNameUtf8,
    HWND targetHwnd,
    const std::vector<WindowSource>& wins,
    bool isPinnedKnown,
    const std::vector<std::string>& matchedWinIds
) {
    std::string effectiveAppId = appIdUtf8;
    if (effectiveAppId.empty() && targetHwnd && IsWindow(targetHwnd)) {
        DWORD effPid = 0;
        window_tools_detail::resolve_window_exe_path_w(targetHwnd, effPid);
        effectiveAppId = wide_to_utf8(window_tools_detail::resolve_window_aumid_w(targetHwnd, effPid));
    }

    const std::string cleanName = resolve_clean_taskbar_app_name(
        effectiveAppId,
        fallbackNameUtf8.empty() && targetHwnd && IsWindow(targetHwnd)
            ? wide_to_utf8(window_tools_detail::wide_basename(
                [&]() { DWORD ep = 0; return window_tools_detail::resolve_window_exe_path_w(targetHwnd, ep); }()))
            : fallbackNameUtf8
    );

    std::vector<JumpListMenuSection> sections;
    const auto candIds = jumplist_detail::collect_jumplist_candidate_ids(effectiveAppId, targetHwnd);
    bool haveCustom = false;
    bool haveAuto = false;
    std::string customHashFound;
    std::string autoHashFound;
    std::wstring customPathFound;
    std::wstring autoPathFound;

    for (const auto& cid : candIds) {
        const std::string h = compute_jumplist_appid_crc64_hex(cid);
        if (h.empty()) continue;
        if (!haveCustom) {
            std::wstring p;
            jumplist_detail::get_recent_subdir_path_w_to_str(L"CustomDestinations", h + ".customDestinations-ms", p);
            if (jumplist_detail::file_exists_w(p)) {
                haveCustom = true;
                customHashFound = h;
                customPathFound = std::move(p);
            }
        }
        if (!haveAuto) {
            std::wstring p;
            jumplist_detail::get_recent_subdir_path_w_to_str(L"AutomaticDestinations", h + ".automaticDestinations-ms", p);
            if (jumplist_detail::file_exists_w(p)) {
                haveAuto = true;
                autoHashFound = h;
                autoPathFound = std::move(p);
            }
        }
        if (haveCustom && haveAuto) break;
    }

    if (haveCustom) {
        parse_custom_destinations_file(customPathFound, customHashFound, sections);
    }
    bool customHasNonTasks = false;
    for (const auto& s : sections) {
        if (s.kind == "custom") {
            customHasNonTasks = true;
            break;
        }
    }
    if (haveAuto) {
        std::vector<JumpListMenuSection> autoSecs;
        parse_automatic_destinations_file(autoPathFound, autoHashFound, !customHasNonTasks, autoSecs);
        // Put auto pinned/recent sections BEFORE Tasks so Tasks sit right above system actions like Windows 11
        auto tasksIt = std::find_if(sections.begin(), sections.end(), [](const JumpListMenuSection& s) {
            return s.kind == "tasks";
        });
        if (tasksIt != sections.end()) {
            sections.insert(tasksIt, autoSecs.begin(), autoSecs.end());
        } else {
            sections.insert(sections.end(), autoSecs.begin(), autoSecs.end());
        }
    }

    std::vector<std::string> winIds = matchedWinIds;
    if (winIds.empty() && targetHwnd && IsWindow(targetHwnd)) {
        winIds.push_back(format_hwnd_hex_id(targetHwnd));
    }
    if (winIds.empty() && !effectiveAppId.empty()) {
        for (const auto& w : wins) {
            if (does_window_match_taskbar_appid(w.hwnd, w.process_name, effectiveAppId)) {
                winIds.push_back(w.id);
            }
        }
    }

    std::ostringstream oss;
    oss << "{\"ok\":true"
        << ",\"app_id\":\"" << json_escape(effectiveAppId) << "\""
        << ",\"app_name\":\"" << json_escape(cleanName) << "\""
        << ",\"pinned\":" << (isPinnedKnown ? "true" : "false")
        << ",\"can_pin\":" << ((!effectiveAppId.empty() || targetHwnd != nullptr) ? "true" : "false")
        << ",\"window_ids\":[";
    for (size_t i = 0; i < winIds.size(); ++i) {
        if (i > 0) oss << ",";
        oss << "\"" << json_escape(winIds[i]) << "\"";
    }
    oss << "],\"sections\":[";
    for (size_t i = 0; i < sections.size(); ++i) {
        const auto& sec = sections[i];
        if (i > 0) oss << ",";
        oss << "{\"kind\":\"" << json_escape(sec.kind) << "\""
            << ",\"title\":\"" << json_escape(sec.title) << "\""
            << ",\"items\":[";
        for (size_t j = 0; j < sec.items.size(); ++j) {
            if (j > 0) oss << ",";
            oss << "{\"title\":\"" << json_escape(sec.items[j].title) << "\""
                << ",\"token\":\"" << json_escape(sec.items[j].token) << "\"}";
        }
        oss << "]}";
    }
    oss << "]}";
    return oss.str();
}

inline bool invoke_jumplist_token(const std::string& token) {
    // Expected: "cd:<lowerhex>:<digits>" or "ad:<lowerhex>:<lowerhex>"
    const size_t c1 = token.find(':');
    if (c1 == std::string::npos) return false;
    const size_t c2 = token.find(':', c1 + 1);
    if (c2 == std::string::npos) return false;

    const std::string kind = token.substr(0, c1);
    const std::string hashHex = token.substr(c1 + 1, c2 - c1 - 1);
    const std::string arg = token.substr(c2 + 1);
    if (!jumplist_detail::is_lower_hex_string(hashHex, 4, 20)) return false;

    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool needUninit = (hrCo == S_OK || hrCo == S_FALSE);
    struct CoGuard { bool a; ~CoGuard() { if (a) CoUninitialize(); } } guard{ needUninit };

    if (kind == "cd") {
        if (!jumplist_detail::is_digits_string(arg, 1, 10)) return false;
        const size_t linkOffset = static_cast<size_t>(std::strtoull(arg.c_str(), nullptr, 10));
        std::wstring filePath;
        jumplist_detail::get_recent_subdir_path_w_to_str(L"CustomDestinations", hashHex + ".customDestinations-ms", filePath);
        std::vector<uint8_t> data;
        if (!jumplist_detail::read_file_bytes_limited(filePath, 2u * 1024u * 1024u, data)) return false;
        if (linkOffset + 16u >= data.size() || !jumplist_detail::is_clsid_shell_link_at(data.data() + linkOffset)) {
            return false;
        }
        const size_t payloadOff = linkOffset + 16u;
        winrt::com_ptr<IStream> stm;
        stm.attach(SHCreateMemStream(data.data() + payloadOff, static_cast<UINT>(data.size() - payloadOff)));
        if (!stm) return false;
        winrt::com_ptr<IShellLinkW> sl;
        winrt::com_ptr<IPersistStream> ps;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(sl.put()))) ||
            !sl || FAILED(sl->QueryInterface(IID_PPV_ARGS(ps.put()))) || !ps ||
            FAILED(ps->Load(stm.get()))) {
            return false;
        }
        return jumplist_detail::execute_loaded_shell_link(sl.get());
    }

    if (kind == "ad") {
        if (!jumplist_detail::is_lower_hex_string(arg, 1, 12)) return false;
        std::wstring filePath;
        jumplist_detail::get_recent_subdir_path_w_to_str(L"AutomaticDestinations", hashHex + ".automaticDestinations-ms", filePath);
        winrt::com_ptr<IStorage> stg;
        if (FAILED(StgOpenStorage(filePath.c_str(), nullptr, STGM_READ | STGM_SHARE_DENY_WRITE, nullptr, 0, stg.put())) || !stg) {
            return false;
        }
        std::wstring stmNameW = window_tools_detail::utf8_to_wide_local(arg);
        winrt::com_ptr<IStream> stm;
        if (FAILED(stg->OpenStream(stmNameW.c_str(), nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, stm.put())) || !stm) {
            return false;
        }
        winrt::com_ptr<IShellLinkW> sl;
        winrt::com_ptr<IPersistStream> ps;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(sl.put()))) ||
            !sl || FAILED(sl->QueryInterface(IID_PPV_ARGS(ps.put()))) || !ps ||
            FAILED(ps->Load(stm.get()))) {
            return false;
        }
        return jumplist_detail::execute_loaded_shell_link(sl.get());
    }

    return false;
}

inline bool launch_new_taskbar_app_instance(
    const std::string& appIdUtf8,
    const std::string& appNameUtf8,
    HWND targetHwnd
) {
    const std::wstring appIdW = window_tools_detail::utf8_to_wide_local(appIdUtf8);
    const std::wstring appNameW = window_tools_detail::utf8_to_wide_local(appNameUtf8);

    // 1. Try resolved executable path from HWND or appId
    std::wstring exePath;
    if (targetHwnd && IsWindow(targetHwnd)) {
        DWORD effPid = 0;
        exePath = window_tools_detail::resolve_window_exe_path_w(targetHwnd, effPid);
    }
    if (exePath.empty() && !appIdW.empty()) {
        exePath = window_tools_detail::resolve_taskbar_appid_exe_or_target_w(appIdW);
    }
    if (!exePath.empty()) {
        const std::wstring lowerBase = window_tools_detail::to_lower_wide(window_tools_detail::wide_basename(exePath));
        if (lowerBase != L"applicationframehost.exe") {
            HINSTANCE res = ShellExecuteW(nullptr, L"open", exePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            if (reinterpret_cast<INT_PTR>(res) > 32) return true;
        }
    }

    // 2. Try pinned taskbar .lnk shortcut
    std::wstring dummyStem;
    const std::wstring lnkPath = window_tools_detail::find_pinned_taskbar_lnk_for_app_w(appIdW, appNameW, dummyStem);
    if (!lnkPath.empty()) {
        HINSTANCE res = ShellExecuteW(nullptr, L"open", lnkPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(res) > 32) return true;
    }

    // 3. Fallback to shell:AppsFolder\<AUMID> (Store / UWP / System apps)
    if (!appIdW.empty()) {
        const std::wstring target = L"shell:AppsFolder\\" + appIdW;
        HINSTANCE res = ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(res) > 32) return true;
    }
    return false;
}

inline bool click_uia_taskbar_pin_menu_item(
    const std::function<void(int, int)>& leftClickScreenPt,
    int timeoutMs = 600
) {
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    (void)hrCo;
    winrt::com_ptr<IUIAutomation> uia;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                __uuidof(IUIAutomation), uia.put_void())) || !uia) {
        return false;
    }
    winrt::com_ptr<IUIAutomationTreeWalker> walker;
    if (FAILED(uia->get_ControlViewWalker(walker.put())) || !walker) {
        return false;
    }

    static const wchar_t* kPopupClasses[] = {
        L"XamlExplorerHostIslandWindow",
        L"Windows.UI.Core.CoreWindow",
        L"Xaml_WindowedPopupClass"
    };

    auto isPinMenuItem = [](const std::string& aid, const std::string& name) -> bool {
        if (jumplist_detail::contains_ci_utf8(aid, "TaskbarPin") ||
            jumplist_detail::contains_ci_utf8(aid, "PinToTaskbar") ||
            jumplist_detail::contains_ci_utf8(aid, "UnpinFromTaskbar")) {
            return true;
        }
        return jumplist_detail::contains_ci_utf8(name, "Pin to taskbar") ||
               jumplist_detail::contains_ci_utf8(name, "Unpin from taskbar") ||
               name.find("タスクバーにピン留め") != std::string::npos ||
               name.find("タスクバーからピン留めを外す") != std::string::npos ||
               name.find("タスクバーに固定") != std::string::npos ||
               name.find("固定を解除") != std::string::npos ||
               name.find("ピン留めを外す") != std::string::npos;
    };

    auto readBstrUtf8 = [](BSTR b) -> std::string {
        if (!b) return {};
        std::wstring w(b, SysStringLen(b));
        SysFreeString(b);
        return wide_to_utf8(w);
    };

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        for (const wchar_t* clsName : kPopupClasses) {
            HWND h = nullptr;
            int guard = 0;
            while ((h = FindWindowExW(nullptr, h, clsName, nullptr)) != nullptr && guard++ < 24) {
                if (!IsWindowVisible(h)) continue;
                winrt::com_ptr<IUIAutomationElement> root;
                if (FAILED(uia->ElementFromHandle(h, root.put())) || !root) continue;

                bool invoked = false;
                int visited = 0;
                auto walk = [&](auto& self, IUIAutomationElement* el, int depth) -> void {
                    if (invoked || !el || depth > 8 || visited++ > 260) return;
                    CONTROLTYPEID ct = 0;
                    el->get_CurrentControlType(&ct);
                    if (ct == UIA_MenuItemControlTypeId || ct == UIA_ListItemControlTypeId || ct == UIA_ButtonControlTypeId) {
                        BSTR bAid = nullptr, bName = nullptr;
                        el->get_CurrentAutomationId(&bAid);
                        el->get_CurrentName(&bName);
                        const std::string aid = readBstrUtf8(bAid);
                        const std::string name = readBstrUtf8(bName);
                        if (isPinMenuItem(aid, name)) {
                            winrt::com_ptr<IUIAutomationInvokePattern> invPat;
                            if (SUCCEEDED(el->GetCurrentPatternAs(UIA_InvokePatternId, IID_PPV_ARGS(invPat.put()))) && invPat) {
                                if (SUCCEEDED(invPat->Invoke())) {
                                    invoked = true;
                                    return;
                                }
                            }
                            RECT rc{};
                            if (leftClickScreenPt && SUCCEEDED(el->get_CurrentBoundingRectangle(&rc)) &&
                                rc.right > rc.left && rc.bottom > rc.top) {
                                leftClickScreenPt((rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2);
                                invoked = true;
                                return;
                            }
                        }
                    }
                    winrt::com_ptr<IUIAutomationElement> child;
                    if (SUCCEEDED(walker->GetFirstChildElement(el, child.put()))) {
                        int sib = 0;
                        while (child && sib++ < 48 && !invoked) {
                            self(self, child.get(), depth + 1);
                            winrt::com_ptr<IUIAutomationElement> next;
                            if (FAILED(walker->GetNextSiblingElement(child.get(), next.put()))) break;
                            child = std::move(next);
                        }
                    }
                };
                walk(walk, root.get(), 0);
                if (invoked) return true;
            }
        }
        Sleep(25);
    }
    return false;
}

} // namespace desk2xr
