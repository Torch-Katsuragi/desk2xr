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
#include <setupapi.h>
#include <cfgmgr32.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propkey.h>
#include <mmreg.h>
#include <winrt/base.h>

#include "media_core.hpp"
#include "audio.hpp"
#include "logger_win.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

static constexpr const wchar_t* kBroadcastAudioFriendlyName = L"Desk2XR Broadcast Audio";
static constexpr const wchar_t* kBroadcastAudioRegKey       = L"SOFTWARE\\Desk2XR";
static constexpr const wchar_t* kBroadcastAudioInstValName  = L"BroadcastAudioInstanceId";

namespace broadcast_audio_detail {

// Finds an installed WHQL OEM INF matching a driver marker substring (case-insensitive).
inline std::wstring find_oem_inf_matching(const wchar_t* marker) {
    if (!marker || !*marker) return {};
    wchar_t winDir[MAX_PATH]{};
    if (GetWindowsDirectoryW(winDir, MAX_PATH) == 0) return {};
    const std::wstring infDir = std::wstring(winDir) + L"\\INF\\";
    const std::wstring pattern = infDir + L"oem*.inf";

    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return {};

    std::wstring found;
    do {
        const std::wstring full = infDir + fd.cFileName;
        HANDLE hf = CreateFileW(full.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hf == INVALID_HANDLE_VALUE) continue;
        LARGE_INTEGER li{};
        if (GetFileSizeEx(hf, &li) && li.QuadPart > 0 && li.QuadPart < 262144) {
            std::string raw(static_cast<size_t>(li.QuadPart), '\0');
            DWORD br = 0;
            if (ReadFile(hf, raw.data(), static_cast<DWORD>(raw.size()), &br, nullptr) && br > 0) {
                raw.resize(br);
                std::wstring wide;
                if (raw.size() >= 2 && static_cast<uint8_t>(raw[0]) == 0xFF && static_cast<uint8_t>(raw[1]) == 0xFE) {
                    const size_t nChars = (raw.size() - 2) / 2;
                    wide.resize(nChars);
                    std::memcpy(wide.data(), raw.data() + 2, nChars * 2);
                } else {
                    wide.assign(raw.begin(), raw.end());
                }
                if (icontains_wide(wide, marker)) {
                    found = full;
                }
            }
        }
        CloseHandle(hf);
        if (!found.empty()) break;
    } while (FindNextFileW(hFind, &fd));

    FindClose(hFind);
    return found;
}

inline std::wstring read_hklm_str(const wchar_t* subKey, const wchar_t* valName) {
    DWORD type = 0, cb = 0;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, subKey, valName, RRF_RT_REG_SZ, &type, nullptr, &cb) != ERROR_SUCCESS ||
        cb < sizeof(wchar_t)) {
        return {};
    }
    std::wstring buf(cb / sizeof(wchar_t), L'\0');
    if (RegGetValueW(HKEY_LOCAL_MACHINE, subKey, valName, RRF_RT_REG_SZ, &type, buf.data(), &cb) != ERROR_SUCCESS) {
        return {};
    }
    while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    return buf;
}

inline void write_hklm_str(const wchar_t* subKey, const wchar_t* valName, const std::wstring& val) {
    HKEY hk = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, subKey, 0, nullptr, REG_OPTION_NON_VOLATILE,
                        KEY_SET_VALUE, nullptr, &hk, nullptr) == ERROR_SUCCESS && hk) {
        const DWORD cb = static_cast<DWORD>((val.size() + 1u) * sizeof(wchar_t));
        RegSetValueExW(hk, valName, 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()), cb);
        RegCloseKey(hk);
    }
}

inline void delete_hklm_val(const wchar_t* subKey, const wchar_t* valName) {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, subKey, 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS && hk) {
        RegDeleteValueW(hk, valName);
        RegCloseKey(hk);
    }
}

// Removes a specific PnP root device instance ID via SetupAPI.
inline bool remove_pnp_instance(const std::wstring& instanceId) {
    if (instanceId.empty()) return false;
    DEVINST devInst = 0;
    if (CM_Locate_DevNodeW(&devInst, const_cast<DEVINSTID_W>(instanceId.c_str()), CM_LOCATE_DEVNODE_PHANTOM) != CR_SUCCESS) {
        return true; // Already gone
    }
    HDEVINFO hInfo = SetupDiCreateDeviceInfoList(nullptr, nullptr);
    if (hInfo == INVALID_HANDLE_VALUE) return false;
    SP_DEVINFO_DATA did{};
    did.cbSize = sizeof(did);
    bool ok = false;
    if (SetupDiOpenDeviceInfoW(hInfo, instanceId.c_str(), nullptr, 0, &did)) {
        SP_REMOVEDEVICE_PARAMS rdp{};
        rdp.ClassInstallHeader.cbSize = sizeof(SP_CLASSINSTALL_HEADER);
        rdp.ClassInstallHeader.InstallFunction = DIF_REMOVE;
        rdp.Scope = DI_REMOVEDEVICE_GLOBAL;
        rdp.HwProfile = 0;
        if (SetupDiSetClassInstallParamsW(hInfo, &did, &rdp.ClassInstallHeader, sizeof(rdp)) &&
            SetupDiCallClassInstaller(DIF_REMOVE, hInfo, &did)) {
            ok = true;
        }
    }
    SetupDiDestroyDeviceInfoList(hInfo);
    return ok;
}

inline bool is_pnp_instance_present(const std::wstring& instanceId) {
    if (instanceId.empty()) return false;
    DEVINST devInst = 0;
    return CM_Locate_DevNodeW(&devInst, const_cast<DEVINSTID_W>(instanceId.c_str()), CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS;
}

inline bool matches_pnp_instance_in_mmdevice_props(HKEY hProps, const std::wstring& targetInstanceId) {
    if (!hProps || targetInstanceId.empty()) return false;
    std::wstring instHash = targetInstanceId;
    for (wchar_t& c : instHash) {
        if (c == L'\\') c = L'#';
    }
    auto checkKey = [&](const wchar_t* valName, const std::wstring& needle) -> bool {
        wchar_t buf[512]{};
        DWORD t = 0, cb = sizeof(buf);
        if (RegQueryValueExW(hProps, valName, nullptr, &t, reinterpret_cast<LPBYTE>(buf), &cb) == ERROR_SUCCESS &&
            (t == REG_SZ || t == REG_EXPAND_SZ) && buf[0] != L'\0') {
            return icontains_wide(buf, needle);
        }
        return false;
    };
    return checkKey(L"{b3f8fa53-0004-438e-9003-51a46e139bfc},2", targetInstanceId) ||
           checkKey(L"{233164c8-1b2c-4c7d-bc68-b671687a2567},1", instHash);
}

// Sets PKEY_Device_DeviceDesc and PKEY_DeviceInterface_FriendlyName on active/hidden MMDevice endpoints
// belonging strictly to targetInstanceId (e.g. ROOT\MEDIA\0000).
// NEVER touches endpoints belonging to Valve's original \0000 instances.
inline int label_endpoints_for_instance(const std::wstring& targetInstanceId, const std::wstring& adapterName) {
    if (targetInstanceId.empty()) return 0;

    int updated = 0;
    struct FlowSpec {
        const wchar_t* path;
        const wchar_t* deviceDesc;
    };
    const FlowSpec kFlows[2] = {
        { L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Render",  L"Desk2XR Broadcast Bus" },
        { L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Capture", L"Desk2XR Broadcast Mic" },
    };
    static constexpr const wchar_t* kPropDeviceDesc = L"{a45c254e-df1c-4efd-8020-67d146a850e0},2";
    static constexpr const wchar_t* kPropFriendly   = L"{b3f8fa53-0004-438e-9003-51a46e139bfc},6";

    for (const auto& flow : kFlows) {
        HKEY hFlow = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, flow.path, 0, KEY_READ, &hFlow) != ERROR_SUCCESS || !hFlow) continue;
        for (DWORD i = 0;; ++i) {
            wchar_t guidName[128]{};
            DWORD gLen = ARRAYSIZE(guidName);
            if (RegEnumKeyExW(hFlow, i, guidName, &gLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            const std::wstring epPath = std::wstring(flow.path) + L"\\" + guidName;
            HKEY hEp = nullptr;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, epPath.c_str(), 0, KEY_READ, &hEp) != ERROR_SUCCESS || !hEp) continue;
            DWORD devState = 0, dsType = 0, dsCb = sizeof(devState);
            const bool activeOrHidden =
                (RegQueryValueExW(hEp, L"DeviceState", nullptr, &dsType, reinterpret_cast<LPBYTE>(&devState), &dsCb) == ERROR_SUCCESS) &&
                (dsType == REG_DWORD) &&
                ((devState & 0x0Fu) == DEVICE_STATE_ACTIVE);
            RegCloseKey(hEp);
            if (!activeOrHidden) continue;

            const std::wstring propsPath = epPath + L"\\Properties";
            HKEY hProps = nullptr;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, propsPath.c_str(), 0, KEY_READ | KEY_SET_VALUE, &hProps) != ERROR_SUCCESS || !hProps) {
                continue;
            }
            if (matches_pnp_instance_in_mmdevice_props(hProps, targetInstanceId)) {
                const DWORD descCb = static_cast<DWORD>((std::wcslen(flow.deviceDesc) + 1u) * sizeof(wchar_t));
                const DWORD adpCb = static_cast<DWORD>((adapterName.size() + 1u) * sizeof(wchar_t));
                const LSTATUS s1 = RegSetValueExW(hProps, kPropDeviceDesc, 0, REG_SZ,
                                                  reinterpret_cast<const BYTE*>(flow.deviceDesc), descCb);
                RegSetValueExW(hProps, kPropFriendly, 0, REG_SZ,
                               reinterpret_cast<const BYTE*>(adapterName.c_str()), adpCb);
                if (s1 == ERROR_SUCCESS) {
                    ++updated;
                }
            }
            RegCloseKey(hProps);
        }
        RegCloseKey(hFlow);
    }
    return updated;
}

// Helper to find MMDevice endpoint ID belonging to a specific PnP instanceId (or friendly name fallback).
inline std::wstring find_endpoint_id_for_instance_or_name(
    EDataFlow flow,
    const std::wstring& instanceId,
    const wchar_t* nameSubstr
) {
    const wchar_t* subPath = (flow == eRender)
        ? L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Render"
        : L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Capture";
    const std::wstring prefix = (flow == eRender) ? L"{0.0.0.00000000}." : L"{0.0.1.00000000}.";

    HKEY hRoot = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, subPath, 0, KEY_READ, &hRoot) != ERROR_SUCCESS || !hRoot) {
        return {};
    }

    std::wstring found;
    for (DWORD idx = 0;; ++idx) {
        wchar_t guidName[128]{};
        DWORD gLen = ARRAYSIZE(guidName);
        if (RegEnumKeyExW(hRoot, idx, guidName, &gLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        HKEY hEp = nullptr;
        if (RegOpenKeyExW(hRoot, guidName, 0, KEY_READ, &hEp) != ERROR_SUCCESS || !hEp) continue;
        DWORD devState = 0, dsType = 0, dsCb = sizeof(devState);
        const bool activeOrHidden =
            (RegQueryValueExW(hEp, L"DeviceState", nullptr, &dsType, reinterpret_cast<LPBYTE>(&devState), &dsCb) == ERROR_SUCCESS) &&
            (dsType == REG_DWORD) &&
            ((devState & 0x0Fu) == DEVICE_STATE_ACTIVE);
        if (activeOrHidden) {
            HKEY hProps = nullptr;
            if (RegOpenKeyExW(hEp, L"Properties", 0, KEY_READ, &hProps) == ERROR_SUCCESS && hProps) {
                bool match = false;
                if (!instanceId.empty()) {
                    match = matches_pnp_instance_in_mmdevice_props(hProps, instanceId);
                }
                if (!match && nameSubstr && *nameSubstr) {
                    static constexpr const wchar_t* kNameKeys[] = {
                        L"{b3f8fa53-0004-438e-9003-51a46e139bfc},6",
                        L"{a45c254e-df1c-4efd-8020-67d146a850e0},2"
                    };
                    for (const wchar_t* k : kNameKeys) {
                        wchar_t buf[512]{};
                        DWORD t = 0, cb = sizeof(buf);
                        if (RegQueryValueExW(hProps, k, nullptr, &t, reinterpret_cast<LPBYTE>(buf), &cb) == ERROR_SUCCESS &&
                            (t == REG_SZ || t == REG_EXPAND_SZ) && icontains_wide(buf, nameSubstr)) {
                            match = true;
                            break;
                        }
                    }
                }
                if (match) {
                    found = prefix + guidName;
                }
                RegCloseKey(hProps);
            }
        }
        RegCloseKey(hEp);
        if (!found.empty()) break;
    }
    RegCloseKey(hRoot);
    return found;
}

inline bool create_root_audio_node_from_inf(
    const wchar_t* hwid,
    const std::wstring& infPath,
    std::wstring& outInstanceId
) {
    outInstanceId.clear();
    if (!hwid || infPath.empty()) return false;

    using UpdateDriverFn = BOOL(WINAPI*)(HWND, LPCWSTR, LPCWSTR, DWORD, PBOOL);
    HMODULE hNewDev = LoadLibraryW(L"newdev.dll");
    auto pUpdate = hNewDev ? reinterpret_cast<UpdateDriverFn>(GetProcAddress(hNewDev, "UpdateDriverForPlugAndPlayDevicesW")) : nullptr;
    if (!pUpdate) {
        if (hNewDev) FreeLibrary(hNewDev);
        return false;
    }

    // Media class GUID {4d36e96c-e325-11ce-bfc1-08002be10318}
    static constexpr GUID kMediaClassGuid = {
        0x4d36e96cu, 0xe325u, 0x11ceu, { 0xbfu, 0xc1u, 0x08u, 0x00u, 0x2bu, 0xe1u, 0x03u, 0x18u }
    };

    HDEVINFO hInfo = SetupDiCreateDeviceInfoList(&kMediaClassGuid, nullptr);
    if (hInfo == INVALID_HANDLE_VALUE) {
        FreeLibrary(hNewDev);
        return false;
    }

    SP_DEVINFO_DATA did{};
    did.cbSize = sizeof(did);
    BOOL ok = SetupDiCreateDeviceInfoW(
        hInfo, L"MEDIA", &kMediaClassGuid, kBroadcastAudioFriendlyName,
        nullptr, DICD_GENERATE_ID, &did);
    if (ok) {
        std::wstring hwidMulti(hwid);
        hwidMulti.push_back(L'\0');
        hwidMulti.push_back(L'\0');
        ok = SetupDiSetDeviceRegistryPropertyW(
            hInfo, &did, SPDRP_HARDWAREID,
            reinterpret_cast<const BYTE*>(hwidMulti.data()),
            static_cast<DWORD>(hwidMulti.size() * sizeof(wchar_t)));
    }
    if (ok) {
        ok = SetupDiCallClassInstaller(DIF_REGISTERDEVICE, hInfo, &did);
    }
    if (ok) {
        wchar_t instBuf[MAX_DEVICE_ID_LEN]{};
        if (SetupDiGetDeviceInstanceIdW(hInfo, &did, instBuf, MAX_DEVICE_ID_LEN, nullptr)) {
            outInstanceId = instBuf;
        }
    }
    SetupDiDestroyDeviceInfoList(hInfo);

    if (!ok || outInstanceId.empty()) {
        FreeLibrary(hNewDev);
        return false;
    }

    BOOL reboot = FALSE;
    // INSTALLFLAG_FORCE (0x1) binds only matching hardware ID with the specified WHQL INF
    BOOL drvOk = pUpdate(nullptr, hwid, infPath.c_str(), 0x00000001u, &reboot);
    FreeLibrary(hNewDev);
    if (!drvOk) {
        DESK2XR_LOG_WARN("[broadcast_audio] UpdateDriverForPlugAndPlayDevicesW failed err=%lu (hwid=%ls inf=%ls)",
                         GetLastError(), hwid, infPath.c_str());
        remove_pnp_instance(outInstanceId);
        outInstanceId.clear();
        return false;
    }
    return true;
}

// Writes stereo float/int16 samples into an open WASAPI render client converting from 48kHz stereo PCM16.
inline void write_48k_stereo_pcm16_to_render_client(
    IAudioRenderClient* renderService,
    UINT32 bufFrames,
    IAudioClient* renderClient,
    uint32_t dstRate,
    uint16_t dstCh,
    bool isFloat,
    const int16_t* stereo48k,
    size_t inFrames
) {
    if (!renderService || !renderClient || !stereo48k || inFrames == 0) return;
    UINT32 pad = 0;
    if (FAILED(renderClient->GetCurrentPadding(&pad)) || bufFrames <= pad) return;
    const UINT32 avail = bufFrames - pad;

    const double ratio = static_cast<double>(dstRate) / 48000.0;
    const UINT32 wantOut = static_cast<UINT32>(std::min<double>(avail, std::ceil(static_cast<double>(inFrames) * ratio)));
    if (wantOut == 0) return;

    BYTE* dst = nullptr;
    if (FAILED(renderService->GetBuffer(wantOut, &dst)) || !dst) return;

    const double invRatio = 48000.0 / static_cast<double>(dstRate);
    for (UINT32 i = 0; i < wantOut; ++i) {
        const size_t si = std::min<size_t>(inFrames - 1u, static_cast<size_t>(static_cast<double>(i) * invRatio));
        const int16_t sL = stereo48k[si * 2u];
        const int16_t sR = stereo48k[si * 2u + 1u];
        if (isFloat) {
            float* f = reinterpret_cast<float*>(dst) + static_cast<size_t>(i) * dstCh;
            const float fL = static_cast<float>(sL) / 32768.0f;
            const float fR = static_cast<float>(sR) / 32768.0f;
            if (dstCh == 1u) {
                f[0] = (fL + fR) * 0.5f;
            } else {
                f[0] = fL;
                f[1] = fR;
                for (uint16_t c = 2u; c < dstCh; ++c) f[c] = 0.0f;
            }
        } else {
            int16_t* p = reinterpret_cast<int16_t*>(dst) + static_cast<size_t>(i) * dstCh;
            if (dstCh == 1u) {
                p[0] = static_cast<int16_t>((static_cast<int32_t>(sL) + static_cast<int32_t>(sR)) / 2);
            } else {
                p[0] = sL;
                p[1] = sR;
                for (uint16_t c = 2u; c < dstCh; ++c) p[c] = 0;
            }
        }
    }
    renderService->ReleaseBuffer(wantOut, 0);
}

} // namespace broadcast_audio_detail

// Provisions a dedicated second virtual audio loopback device ("Desk2XR Broadcast Audio")
// separate from Valve's Steam Streaming Microphone (\0000) used for physical mic forwarding.
// Called elevated during --install-service.
inline bool install_broadcast_virtual_audio_device() {
    using namespace broadcast_audio_detail;

    const std::wstring existingInst = read_hklm_str(kBroadcastAudioRegKey, kBroadcastAudioInstValName);
    if (!existingInst.empty() && is_pnp_instance_present(existingInst)) {
        label_endpoints_for_instance(existingInst, kBroadcastAudioFriendlyName);
        DESK2XR_LOG_INFO("[broadcast_audio] Existing dedicated device present: %ls", existingInst.c_str());
        return true;
    }

    // Prefer SteamStreamingSpeakers.inf first ONLY if we want guaranteed separate kernel module (.sys)
    // from SteamStreamingMicrophone.sys! Let's check: both INF files exist on Steam-installed machines,
    // and SteamStreamingSpeakers.sys is a completely separate kernel driver image from
    // SteamStreamingMicrophone.sys — zero static .data crosstalk by construction!
    // Wait: Valve's SteamStreamingSpeakers exposes both render+capture wave pins (see INF oem193.inf).
    // Still, try creating a dedicated root node on SteamStreamingSpeakers.inf first so it cannot share
    // static globals with ROOT\STEAMSTREAMINGMICROPHONE\0000.
    // Even better: if SteamStreamingSpeakers.inf is not installed, fall back to SteamStreamingMicrophone.inf.
    const std::wstring spkInf = find_oem_inf_matching(L"SteamStreamingSpeakers.sys");
    const std::wstring micInf = find_oem_inf_matching(L"SteamStreamingMicrophone.sys");

    std::wstring createdInst;
    if (!spkInf.empty()) {
        if (create_root_audio_node_from_inf(L"ROOT\\SteamStreamingSpeakers", spkInf, createdInst)) {
            int labeled = 0;
            for (int tries = 0; tries < 15 && labeled < 2; ++tries) {
                Sleep(100);
                labeled = label_endpoints_for_instance(createdInst, kBroadcastAudioFriendlyName);
            }
            write_hklm_str(kBroadcastAudioRegKey, kBroadcastAudioInstValName, createdInst);
            DESK2XR_LOG_INFO("[broadcast_audio] Provisioned dedicated broadcast node via SteamStreamingSpeakers.sys: %ls (labeled=%d)",
                             createdInst.c_str(), labeled);
            return true;
        }
    }
    if (!micInf.empty()) {
        if (create_root_audio_node_from_inf(L"ROOT\\SteamStreamingMicrophone", micInf, createdInst)) {
            int labeled = 0;
            for (int tries = 0; tries < 15 && labeled < 2; ++tries) {
                Sleep(100);
                labeled = label_endpoints_for_instance(createdInst, kBroadcastAudioFriendlyName);
            }
            write_hklm_str(kBroadcastAudioRegKey, kBroadcastAudioInstValName, createdInst);
            DESK2XR_LOG_INFO("[broadcast_audio] Provisioned dedicated broadcast node via SteamStreamingMicrophone.sys: %ls (labeled=%d)",
                             createdInst.c_str(), labeled);
            return true;
        }
    }

    DESK2XR_LOG_WARN("[broadcast_audio] No WHQL loopback audio INF available to create dedicated broadcast mic");
    return false;
}

inline void uninstall_broadcast_virtual_audio_device() {
    using namespace broadcast_audio_detail;
    const std::wstring existingInst = read_hklm_str(kBroadcastAudioRegKey, kBroadcastAudioInstValName);
    if (!existingInst.empty()) {
        remove_pnp_instance(existingInst);
        delete_hklm_val(kBroadcastAudioRegKey, kBroadcastAudioInstValName);
        DESK2XR_LOG_INFO("[broadcast_audio] Removed dedicated broadcast node: %ls", existingInst.c_str());
    }
}

// Manages the dedicated Broadcast Virtual Microphone output endpoint ("Desk2XR Broadcast Audio").
// Keeps the Capture endpoint visible while desk2xr-host runs (so Discord/YouTube Studio/OBS see it
// continuously), and never changes OS default speaker or default microphone!
class XrBroadcastAudioOutput {
public:
    ~XrBroadcastAudioOutput() { shutdown(); }

    bool init_and_open() {
        shutdown();
        winrt::com_ptr<IMMDeviceEnumerator> en;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.put()))) || !en) {
            return false;
        }

        const std::wstring instId = broadcast_audio_detail::read_hklm_str(
            kBroadcastAudioRegKey, kBroadcastAudioInstValName);

        std::wstring capId, renId;
        std::wstring label;

        // 1. Preferred: dedicated Desk2XR Broadcast Audio node
        if (!instId.empty()) {
            broadcast_audio_detail::label_endpoints_for_instance(instId, kBroadcastAudioFriendlyName);
            capId = broadcast_audio_detail::find_endpoint_id_for_instance_or_name(
                eCapture, instId, nullptr);
            renId = broadcast_audio_detail::find_endpoint_id_for_instance_or_name(
                eRender, instId, nullptr);
            if (!capId.empty() && !renId.empty()) {
                label = kBroadcastAudioFriendlyName;
            }
        }
        // 2. Fallback by friendly name "Desk2XR Broadcast"
        if (capId.empty() || renId.empty()) {
            capId = broadcast_audio_detail::find_endpoint_id_for_instance_or_name(
                eCapture, L"", L"Desk2XR Broadcast");
            renId = broadcast_audio_detail::find_endpoint_id_for_instance_or_name(
                eRender, L"", L"Desk2XR Broadcast");
            if (!capId.empty() && !renId.empty()) {
                label = kBroadcastAudioFriendlyName;
            }
        }
        // 3. Fallback: VB-CABLE (only if installed)
        if (capId.empty() || renId.empty()) {
            capId = find_hidden_mmdevice_endpoint_id(eCapture, L"CABLE Output");
            if (capId.empty()) capId = find_audio_endpoint_id(en.get(), eCapture, L"CABLE Output");
            renId = find_hidden_mmdevice_endpoint_id(eRender, L"CABLE Input");
            if (renId.empty()) renId = find_audio_endpoint_id(en.get(), eRender, L"CABLE Input");
            if (!capId.empty() && !renId.empty()) {
                label = L"CABLE Output";
            }
        }

        if (capId.empty() || renId.empty()) {
            DESK2XR_LOG_INFO("[broadcast_audio] No dedicated broadcast virtual mic endpoint found");
            return false;
        }

        // Guard OS defaults against PnP auto-promotion when unhiding the virtual render endpoint
        const std::wstring prevDefaultSpk = get_default_endpoint_id(en.get(), eRender);
        const std::wstring prevDefaultMic = get_default_endpoint_id(en.get(), eCapture);

        set_endpoint_visibility_policy(capId, true);
        set_endpoint_visibility_policy(renId, true);
        Sleep(80);

        if (!prevDefaultSpk.empty() && get_default_endpoint_id(en.get(), eRender) == renId) {
            set_default_endpoint_all_roles(prevDefaultSpk);
        }
        if (!prevDefaultMic.empty() && get_default_endpoint_id(en.get(), eCapture) == capId) {
            set_default_endpoint_all_roles(prevDefaultMic);
        }

        winrt::com_ptr<IMMDevice> dev;
        if (FAILED(en->GetDevice(renId.c_str(), dev.put())) || !dev) return false;
        winrt::com_ptr<IAudioClient> client;
        if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.put_void())) || !client) return false;

        WAVEFORMATEX* wf = nullptr;
        if (FAILED(client->GetMixFormat(&wf)) || !wf) return false;
        HRESULT hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 1000000 /*100ms*/, 0, wf, nullptr);
        if (SUCCEEDED(hr)) {
            m_dstRate = wf->nSamplesPerSec;
            m_dstCh = wf->nChannels;
            m_isFloat = (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
                        (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->wBitsPerSample == 32);
        }
        CoTaskMemFree(wf);
        if (FAILED(hr)) return false;

        winrt::com_ptr<IAudioRenderClient> svc;
        if (FAILED(client->GetService(IID_PPV_ARGS(svc.put()))) || !svc) return false;
        UINT32 bufFrames = 0;
        client->GetBufferSize(&bufFrames);
        if (FAILED(client->Start())) return false;

        m_client = std::move(client);
        m_renderSvc = std::move(svc);
        m_bufFrames = bufFrames;
        m_captureId = capId;
        m_renderId = renId;
        m_label = label;
        m_ready.store(true);
        DESK2XR_LOG_INFO("[broadcast_audio] Broadcast virtual mic ready: %ls (%u Hz, %u ch, float=%d)",
                         m_label.c_str(), m_dstRate, static_cast<unsigned>(m_dstCh), m_isFloat ? 1 : 0);
        return true;
    }

    void shutdown() {
        m_ready.store(false);
        if (m_client) {
            m_client->Stop();
        }
        m_renderSvc = nullptr;
        m_client = nullptr;
        m_bufFrames = 0;
    }

    bool is_ready() const { return m_ready.load(); }
    std::wstring endpoint_label() const { return m_label; }
    std::wstring capture_id() const { return m_captureId; }
    std::wstring render_id() const { return m_renderId; }

    void write_20ms_block(const AudioBlock& block) {
        if (!m_ready.load() || !m_client || !m_renderSvc) return;
        broadcast_audio_detail::write_48k_stereo_pcm16_to_render_client(
            m_renderSvc.get(), m_bufFrames, m_client.get(),
            m_dstRate, m_dstCh, m_isFloat,
            block.pcm.data(), AudioBlock::kFramesPerBlock);
    }

private:
    std::atomic<bool> m_ready{ false };
    winrt::com_ptr<IAudioClient> m_client;
    winrt::com_ptr<IAudioRenderClient> m_renderSvc;
    UINT32 m_bufFrames = 0;
    uint32_t m_dstRate = 48000u;
    uint16_t m_dstCh = 2u;
    bool m_isFloat = true;
    std::wstring m_captureId;
    std::wstring m_renderId;
    std::wstring m_label;
};

// Optional local PC speaker monitor (so Discord Screen Share / OBS App Audio Capture can also
// grab Desk2XR preview audio directly if desired). Default OFF.
class XrPcSpeakerMonitor {
public:
    ~XrPcSpeakerMonitor() { set_enabled(false); }

    bool is_enabled() const { return m_enabled.load(); }

    bool set_enabled(bool enable) {
        if (!enable) {
            m_enabled.store(false);
            if (m_client) m_client->Stop();
            m_renderSvc = nullptr;
            m_client = nullptr;
            m_bufFrames = 0;
            return true;
        }
        if (m_enabled.load()) return true;

        winrt::com_ptr<IMMDeviceEnumerator> en;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(en.put()))) || !en) {
            return false;
        }
        winrt::com_ptr<IMMDevice> dev;
        if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, dev.put())) || !dev) return false;
        winrt::com_ptr<IAudioClient> client;
        if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.put_void())) || !client) return false;

        WAVEFORMATEX* wf = nullptr;
        if (FAILED(client->GetMixFormat(&wf)) || !wf) return false;
        HRESULT hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, wf, nullptr);
        if (SUCCEEDED(hr)) {
            m_dstRate = wf->nSamplesPerSec;
            m_dstCh = wf->nChannels;
            m_isFloat = (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
                        (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->wBitsPerSample == 32);
        }
        CoTaskMemFree(wf);
        if (FAILED(hr)) return false;

        winrt::com_ptr<IAudioRenderClient> svc;
        if (FAILED(client->GetService(IID_PPV_ARGS(svc.put()))) || !svc) return false;
        UINT32 bufFrames = 0;
        client->GetBufferSize(&bufFrames);
        if (FAILED(client->Start())) return false;

        m_client = std::move(client);
        m_renderSvc = std::move(svc);
        m_bufFrames = bufFrames;
        m_enabled.store(true);
        return true;
    }

    void write_20ms_block(const AudioBlock& block) {
        if (!m_enabled.load() || !m_client || !m_renderSvc) return;
        broadcast_audio_detail::write_48k_stereo_pcm16_to_render_client(
            m_renderSvc.get(), m_bufFrames, m_client.get(),
            m_dstRate, m_dstCh, m_isFloat,
            block.pcm.data(), AudioBlock::kFramesPerBlock);
    }

private:
    std::atomic<bool> m_enabled{ false };
    winrt::com_ptr<IAudioClient> m_client;
    winrt::com_ptr<IAudioRenderClient> m_renderSvc;
    UINT32 m_bufFrames = 0;
    uint32_t m_dstRate = 48000u;
    uint16_t m_dstCh = 2u;
    bool m_isFloat = true;
};

} // namespace desk2xr
