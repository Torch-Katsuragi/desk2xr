#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <objbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <winrt/base.h>

#include "vcam_shared_win.hpp"
#include "logger_win.hpp"

#include <string>

namespace desk2xr {

// Minimal ABI definitions matching Windows SDK 10.0.22000+ mfvirtualcamera.h so
// desk2xr-host.exe keeps compiling with NTDDI_VERSION=0x0A000006.
namespace vcam_abi {
enum VCamType : int { Type_SoftwareCameraSource = 0 };
enum VCamLifetime : int { Lifetime_Session = 0, Lifetime_System = 1 };
enum VCamAccess : int { Access_CurrentUser = 0, Access_AllUsers = 1 };

struct __declspec(uuid("1C08A864-EF6C-4C75-84CD-5F4A4081B81F")) IVCam : public IMFAttributes {
    virtual HRESULT STDMETHODCALLTYPE AddDeviceSourceInfo(LPCWSTR DeviceSourceInfo) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddProperty(const void* pKey, ULONG Type, const BYTE* pbData, ULONG cbData) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddRegistryEntry(LPCWSTR EntryName, LPCWSTR SubkeyPath, DWORD dwRegType, const BYTE* pbData, ULONG cbData) = 0;
    virtual HRESULT STDMETHODCALLTYPE Start(IUnknown* pCallback) = 0;
    virtual HRESULT STDMETHODCALLTYPE Stop() = 0;
    virtual HRESULT STDMETHODCALLTYPE Remove() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMediaSource(IMFMediaSource** ppMediaSource) = 0;
    virtual HRESULT STDMETHODCALLTYPE SendCameraProperty(REFGUID propertySet, ULONG propertyId, ULONG controlFlags, LPVOID property, ULONG propertyLength, LPVOID data, ULONG dataLength, ULONG* bytesWritten) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateSyncEvent(REFGUID kseventSet, ULONG kseventId, ULONG kseventFlags, HANDLE eventHandle, void** cameraSyncObject) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateSyncSemaphore(REFGUID kseventSet, ULONG kseventId, ULONG kseventFlags, HANDLE semaphoreHandle, LONG semaphoreAdjustment, void** cameraSyncObject) = 0;
    virtual HRESULT STDMETHODCALLTYPE Shutdown() = 0;
};

using MFCreateVirtualCameraFn = HRESULT(STDAPICALLTYPE*)(
    int type, int lifetime, int access,
    LPCWSTR friendlyName, LPCWSTR sourceId,
    const GUID* categories, ULONG categoryCount,
    IVCam** virtualCamera);
} // namespace vcam_abi

inline bool register_vcam_com_server_hklm(const std::wstring& dllPath) {
    if (dllPath.empty() || GetFileAttributesW(dllPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    const std::wstring keyPath = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + kDesk2XRVcamClsidStr;
    const std::wstring inprocPath = keyPath + L"\\InprocServer32";

    HKEY hClsid = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, keyPath.c_str(), 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &hClsid, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    const DWORD descCb = static_cast<DWORD>((std::wcslen(kDesk2XRVcamFriendlyName) + 1u) * sizeof(wchar_t));
    RegSetValueExW(hClsid, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(kDesk2XRVcamFriendlyName), descCb);
    RegCloseKey(hClsid);

    HKEY hInproc = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, inprocPath.c_str(), 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &hInproc, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    const DWORD dllCb = static_cast<DWORD>((dllPath.size() + 1u) * sizeof(wchar_t));
    const LSTATUS st1 = RegSetValueExW(hInproc, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(dllPath.c_str()), dllCb);
    const wchar_t threading[] = L"Both";
    const LSTATUS st2 = RegSetValueExW(hInproc, L"ThreadingModel", 0, REG_SZ,
                                       reinterpret_cast<const BYTE*>(threading), sizeof(threading));
    RegCloseKey(hInproc);
    return (st1 == ERROR_SUCCESS && st2 == ERROR_SUCCESS);
}

inline void unregister_vcam_com_server_hklm() {
    const std::wstring keyPath = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + kDesk2XRVcamClsidStr;
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, keyPath.c_str());
}

// Owns the session-scoped Windows 11 Virtual Camera ("Desk2XR AURA Camera") and its SHM writer.
class Desk2XRVirtualCameraHost {
public:
    ~Desk2XRVirtualCameraHost() { stop(); }

    bool start() {
        stop();
        m_writer.open(/*allowLocalFallback=*/true);

        HMODULE hMod = LoadLibraryW(L"mfsensorgroup.dll");
        if (!hMod) {
            DESK2XR_LOG_INFO("[vcam] mfsensorgroup.dll unavailable (requires Windows 11)");
            return false;
        }
        auto pCreate = reinterpret_cast<vcam_abi::MFCreateVirtualCameraFn>(
            GetProcAddress(hMod, "MFCreateVirtualCamera"));
        if (!pCreate) {
            DESK2XR_LOG_WARN("[vcam] MFCreateVirtualCamera export not found");
            return false;
        }

        winrt::com_ptr<vcam_abi::IVCam> cam;
        HRESULT hr = pCreate(
            vcam_abi::Type_SoftwareCameraSource,
            vcam_abi::Lifetime_Session,
            vcam_abi::Access_CurrentUser,
            kDesk2XRVcamFriendlyName,
            kDesk2XRVcamClsidStr,
            nullptr, 0,
            cam.put());
        if (FAILED(hr) || !cam) {
            DESK2XR_LOG_WARN("[vcam] MFCreateVirtualCamera failed hr=0x%08X", static_cast<unsigned>(hr));
            return false;
        }
        hr = cam->Start(nullptr);
        if (FAILED(hr)) {
            DESK2XR_LOG_WARN("[vcam] IMFVirtualCamera::Start failed hr=0x%08X (is desk2xr-vcam.dll registered in HKLM?)",
                             static_cast<unsigned>(hr));
            cam->Shutdown();
            return false;
        }
        m_vcam = std::move(cam);
        m_active.store(true);
        DESK2XR_LOG_INFO("[vcam] Virtual camera active: \"Desk2XR AURA Camera\" (shm=%s)",
                         m_writer.is_global() ? "Global" : "Local");
        return true;
    }

    void stop() {
        m_active.store(false);
        m_writer.set_active(false);
        if (m_vcam) {
            m_vcam->Stop();
            m_vcam->Remove();
            m_vcam->Shutdown();
            m_vcam = nullptr;
        }
        m_writer.close();
    }

    bool is_active() const { return m_active.load(); }

    void set_streaming(bool streaming) {
        m_writer.set_active(streaming);
    }

    bool publish_nv12(const uint8_t* srcNv12, uint32_t w, uint32_t h) {
        return m_writer.write_nv12_letterboxed(srcNv12, w, h);
    }

private:
    winrt::com_ptr<vcam_abi::IVCam> m_vcam;
    VcamShmWriter m_writer;
    std::atomic<bool> m_active{ false };
};

} // namespace desk2xr
