#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000006
#endif

#include <windows.h>

#include "logger_win.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace desk2xr {

inline bool has_vdd_target_available_ccd() {
    UINT32 numPaths = 0, numModes = 0;
    if (GetDisplayConfigBufferSizes(QDC_ALL_PATHS, &numPaths, &numModes) != ERROR_SUCCESS || numPaths == 0) {
        return false;
    }
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
    if (QueryDisplayConfig(QDC_ALL_PATHS, &numPaths, paths.data(), &numModes, modes.data(), nullptr) != ERROR_SUCCESS) {
        return false;
    }
    paths.resize(numPaths);
    for (const auto& p : paths) {
        if (!p.targetInfo.targetAvailable) continue;
        DISPLAYCONFIG_TARGET_DEVICE_NAME tname{};
        tname.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        tname.header.size = sizeof(tname);
        tname.header.adapterId = p.targetInfo.adapterId;
        tname.header.id = p.targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&tname.header) == ERROR_SUCCESS) {
            if (wcsstr(tname.monitorDevicePath, L"MTT1337") != nullptr ||
                wcsstr(tname.monitorFriendlyDeviceName, L"VDD") != nullptr) {
                return true;
            }
        }
    }
    return false;
}

inline bool is_vdd_display_device_win(const DISPLAY_DEVICEW& dd) {
    return wcsstr(dd.DeviceID, L"MttVDD") != nullptr ||
           wcsstr(dd.DeviceString, L"Virtual Display Driver") != nullptr;
}

inline std::vector<std::wstring> collect_vdd_settings_xml_paths() {
    std::vector<std::wstring> candidates;
    auto pushUniqueExisting = [&](const std::wstring& rawPath) {
        if (rawPath.empty()) return;
        std::wstring p = rawPath;
        DWORD attr = GetFileAttributesW(p.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            return;
        }
        for (const auto& ex : candidates) {
            if (_wcsicmp(ex.c_str(), p.c_str()) == 0) return;
        }
        candidates.push_back(std::move(p));
    };

    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\MikeTheTech\\VirtualDisplayDriver", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        wchar_t buf[MAX_PATH]{};
        DWORD type = 0;
        DWORD cb = sizeof(buf);
        if (RegQueryValueExW(hKey, L"SettingsPath", nullptr, &type, reinterpret_cast<LPBYTE>(buf), &cb) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ) && buf[0] != L'\0') {
            std::wstring sp(buf);
            while (!sp.empty() && (sp.back() == L'\\' || sp.back() == L'/')) sp.pop_back();
            bool endsWithXml = sp.size() >= 4 && _wcsicmp(sp.c_str() + sp.size() - 4, L".xml") == 0;
            if (!endsWithXml) {
                sp += L"\\vdd_settings.xml";
            }
            pushUniqueExisting(sp);
        }
        RegCloseKey(hKey);
    }

    pushUniqueExisting(L"C:\\VirtualDisplayDriver\\vdd_settings.xml");
    return candidates;
}

inline bool gdi_display_has_landscape_mode(const wchar_t* gdiDevName, int reqW, int reqH) {
    if (!gdiDevName || !*gdiDevName || reqW <= 0 || reqH <= 0) return false;
    const DWORD landW = static_cast<DWORD>(std::max(reqW, reqH));
    const DWORD landH = static_cast<DWORD>(std::min(reqW, reqH));
    auto scanFlags = [&](DWORD flags) -> bool {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        for (DWORD i = 0; EnumDisplaySettingsExW(gdiDevName, i, &dm, flags); ++i) {
            if ((dm.dmPelsWidth == landW && dm.dmPelsHeight == landH) ||
                (dm.dmPelsWidth == landH && dm.dmPelsHeight == landW)) {
                return true;
            }
            ZeroMemory(&dm, sizeof(dm));
            dm.dmSize = sizeof(dm);
        }
        return false;
    };
    return scanFlags(EDS_ROTATEDMODE) || scanFlags(0);
}

inline bool any_active_vdd_missing_mode(int reqW, int reqH) {
    if (reqW <= 0 || reqH <= 0) return false;
    for (DWORD i = 0;; ++i) {
        DISPLAY_DEVICEW dd{};
        dd.cb = sizeof(dd);
        if (!EnumDisplayDevicesW(nullptr, i, &dd, 0)) break;
        if ((dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) == 0) continue;
        if (!is_vdd_display_device_win(dd)) continue;
        if (!gdi_display_has_landscape_mode(dd.DeviceName, reqW, reqH)) {
            return true;
        }
    }
    return false;
}

inline bool trigger_vdd_driver_reload_pipe() {
    if (!WaitNamedPipeW(L"\\\\.\\pipe\\MTTVirtualDisplayPipe", 500)) {
        return false;
    }
    HANDLE hPipe = CreateFileW(
        L"\\\\.\\pipe\\MTTVirtualDisplayPipe",
        GENERIC_READ | GENERIC_WRITE,
        0, nullptr, OPEN_EXISTING, 0, nullptr
    );
    if (hPipe == INVALID_HANDLE_VALUE) {
        DESK2XR_LOG_WARN("[display] Failed to open MTTVirtualDisplayPipe for RELOAD_DRIVER (err=%lu)", GetLastError());
        return false;
    }
    const wchar_t* cmd = L"RELOAD_DRIVER";
    DWORD bytesToWrite = static_cast<DWORD>((std::wcslen(cmd) + 1) * sizeof(wchar_t));
    DWORD bw = 0;
    BOOL wrote = WriteFile(hPipe, cmd, bytesToWrite, &bw, nullptr);
    if (wrote) FlushFileBuffers(hPipe);
    CloseHandle(hPipe);
    if (!wrote || bw != bytesToWrite) {
        DESK2XR_LOG_WARN("[display] Write RELOAD_DRIVER to MTTVirtualDisplayPipe failed (err=%lu)", GetLastError());
        return false;
    }
    DESK2XR_LOG_INFO("[display] Reloaded MttVDD driver via pipe to apply updated resolution table");
    Sleep(2500);
    for (int i = 0; i < 25; ++i) {
        if (WaitNamedPipeW(L"\\\\.\\pipe\\MTTVirtualDisplayPipe", 200) && has_vdd_target_available_ccd()) {
            Sleep(250);
            break;
        }
        Sleep(250);
    }
    return true;
}

inline bool ensure_vdd_extra_resolutions_xml(bool reloadPipeIfChanged = true, int customW = 0, int customH = 0, int customHz = 72) {
    auto xmlPaths = collect_vdd_settings_xml_paths();
    if (xmlPaths.empty()) return false;

    struct ExtraRes { int w; int h; int hz; };
    static constexpr ExtraRes kBaseResolutions[] = {
        // 720p tier
        { 1280,  720, 72 },
        { 1280,  800, 72 },
        { 1024,  768, 72 },
        { 1720,  720, 72 },
        // 900p tier
        { 1600,  900, 72 },
        { 1600, 1000, 72 },
        { 1280,  960, 72 },
        { 2160,  900, 72 },
        // 1080p tier
        { 1920, 1080, 72 },
        { 1920, 1200, 72 },
        { 1440, 1080, 72 },
        { 2560, 1080, 72 },
        // 1440p tier
        { 2560, 1440, 72 },
        { 2560, 1600, 72 },
        { 1920, 1440, 72 },
        { 3440, 1440, 72 },
        // 32:9 Super-Ultrawide tier (width <= 4096 for H.264/HEVC HW encoder compatibility)
        { 2560,  720, 72 },
        { 3200,  900, 72 },
        { 3840, 1080, 72 },
        { 4096, 1152, 72 },
        // 2160p (4K) tier (long edge <= 4096 for universal HW codec compatibility)
        { 3840, 2160, 72 },
        { 3840, 2400, 72 },
        { 2880, 2160, 72 },
        { 4096, 1728, 72 },
        // Extra ratios for dynamic window aspect adaptation (3:2 & 1:1)
        { 2880, 1920, 60 },
        { 1600, 1600, 72 },
    };

    const int landW = std::max(customW, customH);
    const int landH = std::min(customW, customH);
    const char* kMarker = "<!-- desk2xr-vdd-modes-v5 -->";

    auto raiseXmlIntTagIfBelow = [](std::string& doc, const char* openTag, const char* closeTag, int minVal, int targetVal) -> bool {
        size_t o = doc.find(openTag);
        if (o == std::string::npos) return false;
        size_t valStart = o + std::strlen(openTag);
        size_t c = doc.find(closeTag, valStart);
        if (c == std::string::npos) return false;
        std::string inner = doc.substr(valStart, c - valStart);
        int cur = std::atoi(inner.c_str());
        if (cur > 0 && cur < minVal) {
            doc.replace(valStart, c - valStart, std::to_string(targetVal));
            return true;
        }
        return false;
    };

    bool anyXmlModified = false;
    bool allXmlOk = true;

    for (const auto& xmlPathW : xmlPaths) {
        FILE* f = _wfopen(xmlPathW.c_str(), L"rb");
        if (!f) {
            allXmlOk = false;
            continue;
        }
        std::fseek(f, 0, SEEK_END);
        long sz = std::ftell(f);
        if (sz <= 0 || sz > 2 * 1024 * 1024) {
            std::fclose(f);
            allXmlOk = false;
            continue;
        }
        std::fseek(f, 0, SEEK_SET);
        std::string xml(static_cast<size_t>(sz), '\0');
        size_t readN = std::fread(xml.data(), 1, static_cast<size_t>(sz), f);
        std::fclose(f);
        xml.resize(readN);

        if (xml.find("<global>") == std::string::npos || xml.find("</global>") == std::string::npos ||
            xml.find("<resolutions>") == std::string::npos || xml.find("</resolutions>") == std::string::npos) {
            allXmlOk = false;
            continue;
        }

        std::string customNeedle;
        bool inBaseResolutions = false;
        bool needCustom = false;
        if (landW >= 640 && landH >= 480) {
            customNeedle = "<width>" + std::to_string(landW) + "</width><height>" + std::to_string(landH) + "</height>";
            for (const auto& r : kBaseResolutions) {
                if (r.w == landW && r.h == landH) {
                    inBaseResolutions = true;
                    break;
                }
            }
            if (!inBaseResolutions && xml.find(customNeedle) == std::string::npos) {
                needCustom = true;
            }
        }

        const bool hasGlobalRates =
            xml.find("<g_refresh_rate>60</g_refresh_rate>") != std::string::npos &&
            xml.find("<g_refresh_rate>72</g_refresh_rate>") != std::string::npos &&
            xml.find("<g_refresh_rate>90</g_refresh_rate>") == std::string::npos &&
            xml.find("<g_refresh_rate>120</g_refresh_rate>") == std::string::npos &&
            xml.find("<g_refresh_rate>144</g_refresh_rate>") == std::string::npos &&
            xml.find("<g_refresh_rate>165</g_refresh_rate>") == std::string::npos &&
            xml.find("<g_refresh_rate>240</g_refresh_rate>") == std::string::npos;

        bool maxResUpdated = false;
        maxResUpdated |= raiseXmlIntTagIfBelow(xml, "<max_resolution_width>", "</max_resolution_width>", 4096, 7680);
        maxResUpdated |= raiseXmlIntTagIfBelow(xml, "<max_resolution_height>", "</max_resolution_height>", 2160, 4320);

        if (hasGlobalRates && xml.find(kMarker) != std::string::npos && !needCustom && !maxResUpdated) {
            continue;
        }

        // Rewrite <global>...</global> with 2 refresh rates (60, 72)
        // so 26 base resolutions generate 52 modes (< 64 IddCx mode buffer limit).
        size_t gOpen = xml.find("<global>");
        size_t gClose = xml.find("</global>", gOpen);
        if (gOpen == std::string::npos || gClose == std::string::npos) {
            allXmlOk = false;
            continue;
        }
        std::string newGlobal =
            "<global>\r\n"
            "        <g_refresh_rate>60</g_refresh_rate>\r\n"
            "        <g_refresh_rate>72</g_refresh_rate>\r\n"
            "    </global>";
        xml.replace(gOpen, (gClose + std::strlen("</global>")) - gOpen, newGlobal);

        // Rewrite <resolutions>...</resolutions> with curated resolutions
        size_t rOpen = xml.find("<resolutions>");
        size_t rClose = xml.find("</resolutions>", rOpen);
        if (rOpen == std::string::npos || rClose == std::string::npos) {
            allXmlOk = false;
            continue;
        }
        std::string newRes = "<resolutions>\r\n        " + std::string(kMarker) + "\r\n";
        for (const auto& er : kBaseResolutions) {
            newRes += "        <resolution><width>" + std::to_string(er.w) +
                      "</width><height>" + std::to_string(er.h) +
                      "</height><refresh_rate>" + std::to_string(er.hz) +
                      "</refresh_rate></resolution>\r\n";
        }
        if (landW >= 640 && landH >= 480 && !inBaseResolutions) {
            int safeHz = (customHz >= 30 && customHz <= 240) ? customHz : 72;
            newRes += "        <resolution><width>" + std::to_string(landW) +
                      "</width><height>" + std::to_string(landH) +
                      "</height><refresh_rate>" + std::to_string(safeHz) +
                      "</refresh_rate></resolution>\r\n";
        }
        newRes += "    </resolutions>";
        xml.replace(rOpen, (rClose + std::strlen("</resolutions>")) - rOpen, newRes);

        FILE* fw = _wfopen(xmlPathW.c_str(), L"wb");
        if (!fw) {
            allXmlOk = false;
            continue;
        }
        size_t written = std::fwrite(xml.data(), 1, xml.size(), fw);
        std::fclose(fw);
        if (written != xml.size()) {
            allXmlOk = false;
            continue;
        }
        anyXmlModified = true;
    }

    if (reloadPipeIfChanged) {
        int checkW = (landW >= 640 && landH >= 480) ? landW : 3840;
        int checkH = (landW >= 640 && landH >= 480) ? landH : 2160;
        if (anyXmlModified || any_active_vdd_missing_mode(checkW, checkH)) {
            trigger_vdd_driver_reload_pipe();
        }
    }
    return allXmlOk;
}

} // namespace desk2xr
