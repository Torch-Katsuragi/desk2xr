#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wtsapi32.h>
#include <tlhelp32.h>
#include <shlobj.h>
#include <shldisp.h>
#include <exdisp.h>

#pragma comment(lib, "wtsapi32.lib")

#include "display_ctrl.hpp"
#include "blackout_cursor_win.hpp"
#include "ost_shader_win.hpp"
#include "audio.hpp"
#include "sys_bridge_win.hpp"
#include "updater_win.hpp"
#include "logger_win.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

inline constexpr const wchar_t* HOST_SINGLETON_MUTEX_NAME = L"Local\\Desk2XRHostSingleton";

struct ScopedThreadImpersonation {
    bool active = false;
    explicit ScopedThreadImpersonation(HANDLE hTok) {
        if (hTok) {
            active = (ImpersonateLoggedOnUser(hTok) != FALSE);
        }
    }
    void revert() {
        if (active) {
            RevertToSelf();
            active = false;
        }
    }
    ~ScopedThreadImpersonation() {
        revert();
    }
    ScopedThreadImpersonation(const ScopedThreadImpersonation&) = delete;
    ScopedThreadImpersonation& operator=(const ScopedThreadImpersonation&) = delete;
};

inline bool attach_thread_to_default_desktop() {
    HDESK hd = OpenDesktopW(L"Default", 0, FALSE, GENERIC_ALL);
    if (!hd) return false;
    BOOL ok = SetThreadDesktop(hd);
    CloseDesktop(hd);
    return ok != FALSE;
}

inline bool is_host_singleton_alive() {
    HANDLE h = OpenMutexW(SYNCHRONIZE, FALSE, HOST_SINGLETON_MUTEX_NAME);
    if (h) {
        CloseHandle(h);
        return true;
    }
    return GetLastError() == ERROR_ACCESS_DENIED;
}

inline bool is_setup_installer_running() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsnicmp(pe.szExeFile, L"Desk2XR-Host-Setup", 18) == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

inline void enable_process_privilege(const wchar_t* privName) {
    HANDLE hTok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hTok)) {
        return;
    }
    LUID luid{};
    if (LookupPrivilegeValueW(nullptr, privName, &luid)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(hTok, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    }
    CloseHandle(hTok);
}

inline HANDLE query_active_console_user_token() {
    enable_process_privilege(L"SeTcbPrivilege");
    DWORD sid = WTSGetActiveConsoleSessionId();
    if (sid == 0 || sid == 0xFFFFFFFFu) return nullptr;
    HANDLE hUserTok = nullptr;
    if (!WTSQueryUserToken(sid, &hUserTok)) {
        return nullptr;
    }
    return hUserTok;
}

inline std::string resolve_local_appdata_desk2xr_for_token(HANDLE hTok) {
    wchar_t* p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, hTok, &p)) && p) {
        std::wstring dir = std::wstring(p) + L"\\Desk2XRHost";
        CoTaskMemFree(p);
        return wide_to_utf8(dir);
    }
    return {};
}

inline bool wide_file_exists(const std::wstring& pathW) {
    DWORD attr = GetFileAttributesW(pathW.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

inline bool is_self_update_preserve_active_for_dirs(const std::vector<std::string>& dirs) {
    if (peek_self_update_preserve_reg()) return true;
    const long long nowTs = static_cast<long long>(std::time(nullptr));
    for (const auto& d : dirs) {
        if (d.empty()) continue;
        std::wstring fpW = utf8_to_wide(d) + L"\\self_update_preserve_topology.flag";
        std::ifstream ifs(std::filesystem::path(fpW), std::ios::binary);
        if (ifs.good()) {
            long long ts = 0;
            ifs >> ts;
            if (ts > 0 && std::abs(nowTs - ts) <= 300) {
                return true;
            }
        }
    }
    return false;
}

inline bool is_self_update_preserve_active_from_system_agent() {
    RegDisablePredefinedCacheEx();
    bool active = false;
    HANDLE hUserTok = query_active_console_user_token();
    if (hUserTok) {
        {
            ScopedThreadImpersonation imp(hUserTok);
            if (imp.active) {
                std::vector<std::string> dirs;
                std::string regDir = read_active_data_dir_reg();
                if (!regDir.empty()) dirs.push_back(regDir);
                std::string appDir = resolve_local_appdata_desk2xr_for_token(hUserTok);
                if (!appDir.empty()) dirs.push_back(appDir);
                active = is_self_update_preserve_active_for_dirs(dirs);
            }
        }
        CloseHandle(hUserTok);
    }
    return active;
}

inline void release_stuck_os_modifiers_safely() {
    struct ModVk { WORD vk; bool ext; bool isWin; };
    static constexpr ModVk kMods[] = {
        { VK_LSHIFT,   false, false },
        { VK_RSHIFT,   true,  false },
        { VK_LCONTROL, false, false },
        { VK_RCONTROL, true,  false },
        { VK_LMENU,    false, false },
        { VK_RMENU,    true,  false },
        { VK_LWIN,     true,  true  },
        { VK_RWIN,     true,  true  },
    };
    bool anyWin = false;
    std::vector<ModVk> stuck;
    for (const auto& m : kMods) {
        if ((GetAsyncKeyState(m.vk) & 0x8000) != 0) {
            stuck.push_back(m);
            if (m.isWin) anyWin = true;
        }
    }
    if (stuck.empty()) return;

    std::vector<INPUT> seq;
    seq.reserve(stuck.size() + 1);
    if (anyWin) {
        INPUT dummy{};
        dummy.type = INPUT_KEYBOARD;
        dummy.ki.wVk = 0xFF;
        dummy.ki.dwFlags = KEYEVENTF_KEYUP;
        seq.push_back(dummy);
    }
    for (const auto& m : stuck) {
        INPUT in{};
        in.type = INPUT_KEYBOARD;
        in.ki.wVk = m.vk;
        in.ki.wScan = static_cast<WORD>(MapVirtualKeyW(m.vk, MAPVK_VK_TO_VSC));
        in.ki.dwFlags = KEYEVENTF_KEYUP | (m.ext ? KEYEVENTF_EXTENDEDKEY : 0u);
        seq.push_back(in);
    }
    SendInput(static_cast<UINT>(seq.size()), seq.data(), sizeof(INPUT));
}

// Idempotent, race-safe OS state recovery (CCD physical monitors, system cursors, ClearType, CoreAudio mute/endpoints, stuck modifiers).
inline bool recover_orphaned_host_os_state(
    const std::string& preferredDataDir,
    bool fromSystemAgent,
    bool ignoreRunningSingleton = false,
    bool lockIfPhysicalWasHidden = false
) {
    bool overallOk = false;
    auto workerFn = [&]() {
        HRESULT hrCom = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool needComUninit = SUCCEEDED(hrCom);
        auto uninitComGuard = [&]() { if (needComUninit) CoUninitialize(); };

        if (fromSystemAgent) {
            RegDisablePredefinedCacheEx();
            if (!attach_thread_to_default_desktop()) {
                detail::attach_thread_to_input_desktop();
            }
        }

        ScopedDisplayRestoreLock restoreLock(10000);
        if (!ignoreRunningSingleton && is_host_singleton_alive()) {
            DESK2XR_LOG_INFO("[recovery] Host singleton became active before recovery -> skipping");
            overallOk = true;
            uninitComGuard();
            return;
        }

        HANDLE hUserTok = fromSystemAgent ? query_active_console_user_token() : nullptr;

        std::vector<std::string> candidateDirs;
        auto addDir = [&](const std::string& d) {
            if (d.empty()) return;
            for (const auto& existing : candidateDirs) {
                if (_stricmp(existing.c_str(), d.c_str()) == 0) return;
            }
            candidateDirs.push_back(d);
        };

        // Restore user-profile OS states while impersonating the console user (prevents .DEFAULT cursor corruption).
        {
            ScopedThreadImpersonation imp(hUserTok);
            if (!preferredDataDir.empty()) addDir(preferredDataDir);
            if (!fromSystemAgent || imp.active) {
                addDir(read_active_data_dir_reg());
            }
            addDir(resolve_local_appdata_desk2xr_for_token(imp.active ? hUserTok : nullptr));

            if (!fromSystemAgent || imp.active) {
                BlackoutCursorManager::recover_stale_blank_on_boot();
                ClearTypeGrayscaleGuard::recover_stale_on_boot();
                ScopedAudioEndpointSwitch::recover_stale_on_boot();
                consume_self_update_preserve_reg();
            }
        } // RevertToSelf() guaranteed here so SendInput & SetDisplayConfig run with full caller/SYSTEM privileges

        std::string chosenDir;
        bool hadHiddenPhysicalOnDisk = false;
        {
            ScopedThreadImpersonation imp(hUserTok);
            for (const auto& d : candidateDirs) {
                std::wstring baseW = utf8_to_wide(d);
                if (wide_file_exists(baseW + L"\\ar_only_active.json")) {
                    if (chosenDir.empty()) chosenDir = d;
                    if (!wide_file_exists(baseW + L"\\self_update_preserve_topology.flag")) {
                        hadHiddenPhysicalOnDisk = true;
                    }
                }
                if (wide_file_exists(baseW + L"\\blackout_active.flag") &&
                    !wide_file_exists(baseW + L"\\self_update_preserve_topology.flag")) {
                    hadHiddenPhysicalOnDisk = true;
                }
            }
        }
        if (chosenDir.empty() && !candidateDirs.empty()) {
            chosenDir = candidateDirs.front();
        }

        if (fromSystemAgent) {
            detail::attach_thread_to_input_desktop();
        }
        MagApiCursorHider::force_show_os();
        release_stuck_os_modifiers_safely();

        // Restore physical displays via CCD (retry up to 6 times x 500ms in case Winlogon/Default desktop is mid-switch).
        bool dispOk = false;
        bool yieldedToSingleton = false;
        std::string lastErr;
        for (int attempt = 0; attempt < 6; ++attempt) {
            if (!ignoreRunningSingleton && attempt > 0 && is_host_singleton_alive()) {
                yieldedToSingleton = true;
                break;
            }
            if (fromSystemAgent) {
                detail::attach_thread_to_input_desktop();
            }
            DisplayTopologyManager mgr(chosenDir, nullptr);
            lastErr.clear();
            if (mgr.emergency_restore_from_disk(lastErr)) {
                dispOk = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }

        // Only delete ar_only_active.json across candidate directories if THIS recovery actually restored displays.
        // If yieldedToSingleton is true, preserve state files on disk so the newly started host waiting on restoreLock can read them.
        if (dispOk && !yieldedToSingleton) {
            if (lockIfPhysicalWasHidden && hadHiddenPhysicalOnDisk) {
                if (fromSystemAgent) {
                    detail::attach_thread_to_input_desktop();
                }
                lock_local_workstation("orphan_crash_recovery", hUserTok);
            }
            ScopedThreadImpersonation imp(hUserTok);
            for (const auto& d : candidateDirs) {
                std::wstring baseW = utf8_to_wide(d);
                DeleteFileW((baseW + L"\\ar_only_active.json").c_str());
                DeleteFileW((baseW + L"\\blackout_active.flag").c_str());
                DeleteFileW((baseW + L"\\self_update_preserve_topology.flag").c_str());
            }
        }

        if (hUserTok) {
            CloseHandle(hUserTok);
        }

        DESK2XR_LOG_INFO("[recovery] recover_orphaned_host_os_state finished (fromAgent=%d dispOk=%d yielded=%d dir=%s err=%s)",
                         fromSystemAgent ? 1 : 0, dispOk ? 1 : 0, yieldedToSingleton ? 1 : 0, chosenDir.c_str(), lastErr.c_str());
        overallOk = dispOk || yieldedToSingleton;
        uninitComGuard();
    };

    if (fromSystemAgent) {
        std::thread worker(workerFn);
        worker.join();
    } else {
        workerFn();
    }
    return overallOk;
}

inline bool wait_debounce_before_orphan_recovery(
    bool preserveFlagActive,
    HANDLE cancelEv = nullptr
) {
    auto sleepSlice = [&](DWORD ms) -> bool {
        if (cancelEv) {
            return WaitForSingleObject(cancelEv, ms) == WAIT_OBJECT_0;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        return false;
    };

    if (preserveFlagActive || is_setup_installer_running()) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(180);
        const auto setupAppearDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        bool sawSetup = is_setup_installer_running();
        while (std::chrono::steady_clock::now() < deadline) {
            if (is_host_singleton_alive()) return false;
            bool runningNow = is_setup_installer_running();
            if (runningNow) sawSetup = true;
            if (!runningNow) {
                if (sawSetup || std::chrono::steady_clock::now() >= setupAppearDeadline) {
                    break;
                }
            }
            if (sleepSlice(300)) return false;
        }
        for (int i = 0; i < 32; ++i) {
            if (is_host_singleton_alive()) return false;
            if (sleepSlice(250)) return false;
        }
        return !is_host_singleton_alive();
    }

    for (int i = 0; i < 10; ++i) {
        if (is_host_singleton_alive()) return false;
        if (sleepSlice(200)) return false;
    }
    return !is_host_singleton_alive();
}

// ============================================================================
// Portable Mode Crash Guard (--crash-guard <hostPid> [dataDir])
// Only spawned when Desk2XRHostService / --system-agent is NOT active.
// Escapes parent Job Objects via CREATE_BREAKAWAY_FROM_JOB or Explorer Shell COM delegation.
// ============================================================================
class CrashGuardManager {
public:
    static CrashGuardManager& instance() {
        static CrashGuardManager inst;
        return inst;
    }

    static std::wstring ready_event_name(DWORD pid) {
        return L"Local\\Desk2XRCrashGuardReady_" + std::to_wstring(pid);
    }
    static std::wstring stop_event_name(DWORD pid) {
        return L"Local\\Desk2XRCrashGuardStop_" + std::to_wstring(pid);
    }

    void start_if_service_absent(const std::string& dataDir) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_started) return;

        if (SysBridgeClient::instance().is_available()) {
            DESK2XR_LOG_INFO("[crash_guard] System agent is active -> using service-backed display/audio watchdog");
            m_started = true;
            return;
        }

        DWORD pid = GetCurrentProcessId();
        ScopedSddlSecurity sec;
        m_stopEv = CreateEventW(sec.valid ? &sec.sa : nullptr, TRUE, FALSE, stop_event_name(pid).c_str());
        if (m_stopEv) ResetEvent(m_stopEv);
        HANDLE hReady = CreateEventW(sec.valid ? &sec.sa : nullptr, TRUE, FALSE, ready_event_name(pid).c_str());
        if (hReady) ResetEvent(hReady);

        wchar_t exePath[MAX_PATH * 2]{};
        DWORD n = GetModuleFileNameW(nullptr, exePath, ARRAYSIZE(exePath));
        if (n == 0 || n >= ARRAYSIZE(exePath)) {
            if (hReady) CloseHandle(hReady);
            if (m_stopEv) {
                CloseHandle(m_stopEv);
                m_stopEv = nullptr;
            }
            return;
        }

        std::wstring exeW(exePath, n);
        std::wstring argsW = L"--crash-guard " + std::to_wstring(pid) + L" \"" + utf8_to_wide(dataDir) + L"\"";
        std::wstring fullCmd = L"\"" + exeW + L"\" " + argsW;

        bool launched = false;
        const char* method = "none";

        // 1) Try CREATE_BREAKAWAY_FROM_JOB first.
        {
            std::vector<wchar_t> cmdBuf(fullCmd.begin(), fullCmd.end());
            cmdBuf.push_back(L'\0');
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (CreateProcessW(exePath, cmdBuf.data(), nullptr, nullptr, FALSE,
                               CREATE_BREAKAWAY_FROM_JOB | CREATE_NO_WINDOW | DETACHED_PROCESS,
                               nullptr, nullptr, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                launched = true;
                method = "breakaway";
            }
        }

        // 2) If blocked by a non-breakaway Job Object, delegate spawn to desktop explorer.exe on a dedicated STA thread.
        if (!launched && launch_via_explorer_shell_com_sta(exeW, argsW)) {
            if (hReady && WaitForSingleObject(hReady, 1500) == WAIT_OBJECT_0) {
                launched = true;
                method = "explorer_com";
            }
        }

        // 3) Fallback to regular detached child process.
        if (!launched) {
            std::vector<wchar_t> cmdBuf(fullCmd.begin(), fullCmd.end());
            cmdBuf.push_back(L'\0');
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (CreateProcessW(exePath, cmdBuf.data(), nullptr, nullptr, FALSE,
                               CREATE_NO_WINDOW | DETACHED_PROCESS,
                               nullptr, nullptr, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                launched = true;
                method = "detached_fallback";
            }
        }

        if (hReady) CloseHandle(hReady);
        if (!launched && m_stopEv) {
            CloseHandle(m_stopEv);
            m_stopEv = nullptr;
        }
        m_started = launched;
        DESK2XR_LOG_INFO("[crash_guard] Portable crash guard started=%d method=%s", launched ? 1 : 0, method);
    }

    void signal_clean_shutdown() {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_stopEv) {
            SetEvent(m_stopEv);
            CloseHandle(m_stopEv);
            m_stopEv = nullptr;
        }
        m_started = false;
    }

    ~CrashGuardManager() {
        signal_clean_shutdown();
    }

private:
    static bool launch_via_explorer_shell_com_sta(const std::wstring& exeW, const std::wstring& argsW) {
        bool ok = false;
        std::thread staWorker([&]() {
            HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            const bool needUninit = SUCCEEDED(hrInit);

            IShellWindows* psw = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&psw))) && psw) {
                VARIANT vEmpty{};
                VariantInit(&vEmpty);
                long hwndDesktop = 0;
                IDispatch* pdisp = nullptr;
                if (psw->FindWindowSW(&vEmpty, &vEmpty, SWC_DESKTOP, &hwndDesktop, SWFO_NEEDDISPATCH, &pdisp) == S_OK && pdisp) {
                    IServiceProvider* psp = nullptr;
                    if (SUCCEEDED(pdisp->QueryInterface(IID_PPV_ARGS(&psp))) && psp) {
                        IShellBrowser* psb = nullptr;
                        if (SUCCEEDED(psp->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&psb))) && psb) {
                            IShellView* psv = nullptr;
                            if (SUCCEEDED(psb->QueryActiveShellView(&psv)) && psv) {
                                IDispatch* pdispView = nullptr;
                                if (SUCCEEDED(psv->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&pdispView))) && pdispView) {
                                    IShellFolderViewDual* psfvd = nullptr;
                                    if (SUCCEEDED(pdispView->QueryInterface(IID_PPV_ARGS(&psfvd))) && psfvd) {
                                        IDispatch* pdispApp = nullptr;
                                        if (SUCCEEDED(psfvd->get_Application(&pdispApp)) && pdispApp) {
                                            IShellDispatch2* psd2 = nullptr;
                                            if (SUCCEEDED(pdispApp->QueryInterface(IID_PPV_ARGS(&psd2))) && psd2) {
                                                BSTR bFile = SysAllocString(exeW.c_str());
                                                VARIANT vArgs{};
                                                vArgs.vt = VT_BSTR;
                                                vArgs.bstrVal = SysAllocString(argsW.c_str());
                                                VARIANT vDir{};
                                                VariantInit(&vDir);
                                                VARIANT vOp{};
                                                vOp.vt = VT_BSTR;
                                                vOp.bstrVal = SysAllocString(L"open");
                                                VARIANT vShow{};
                                                vShow.vt = VT_I4;
                                                vShow.lVal = SW_HIDE;

                                                if (bFile && vArgs.bstrVal && vOp.bstrVal) {
#pragma push_macro("ShellExecute")
#undef ShellExecute
                                                    ok = SUCCEEDED(psd2->ShellExecute(bFile, vArgs, vDir, vOp, vShow));
#pragma pop_macro("ShellExecute")
                                                }
                                                if (bFile) SysFreeString(bFile);
                                                VariantClear(&vArgs);
                                                VariantClear(&vOp);
                                                psd2->Release();
                                            }
                                            pdispApp->Release();
                                        }
                                        psfvd->Release();
                                    }
                                    pdispView->Release();
                                }
                                psv->Release();
                            }
                            psb->Release();
                        }
                        psp->Release();
                    }
                    pdisp->Release();
                }
                psw->Release();
            }

            if (needUninit) CoUninitialize();
        });
        staWorker.join();
        return ok;
    }

    std::mutex m_mtx;
    HANDLE m_stopEv = nullptr;
    bool m_started = false;
};

inline int run_crash_guard(DWORD hostPid, const std::string& dataDir) {
    if (hostPid == 0) {
        recover_orphaned_host_os_state(dataDir, /*fromSystemAgent=*/false, /*ignoreRunningSingleton=*/false, /*lockIfPhysicalWasHidden=*/true);
        return 0;
    }

    HANDLE hReady = OpenEventW(EVENT_MODIFY_STATE, FALSE, CrashGuardManager::ready_event_name(hostPid).c_str());
    if (hReady) {
        SetEvent(hReady);
        CloseHandle(hReady);
    }

    HANDLE hHost = OpenProcess(SYNCHRONIZE, FALSE, hostPid);
    if (!hHost) {
        if (!is_host_singleton_alive()) {
            recover_orphaned_host_os_state(dataDir, /*fromSystemAgent=*/false, /*ignoreRunningSingleton=*/false, /*lockIfPhysicalWasHidden=*/true);
        }
        return 0;
    }

    HANDLE hStop = OpenEventW(SYNCHRONIZE, FALSE, CrashGuardManager::stop_event_name(hostPid).c_str());
    DWORD waitRes = WAIT_FAILED;
    if (hStop) {
        HANDLE handles[2] = { hHost, hStop };
        waitRes = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
    } else {
        waitRes = WaitForSingleObject(hHost, INFINITE);
    }

    const bool cleanStop = (hStop && waitRes == WAIT_OBJECT_0 + 1);
    if (hStop) CloseHandle(hStop);
    CloseHandle(hHost);

    if (cleanStop) {
        return 0;
    }

    std::vector<std::string> dirs;
    if (!dataDir.empty()) dirs.push_back(dataDir);
    std::string regDir = read_active_data_dir_reg();
    if (!regDir.empty()) dirs.push_back(regDir);
    std::string appDir = resolve_local_appdata_desk2xr_for_token(nullptr);
    if (!appDir.empty()) dirs.push_back(appDir);

    bool preserve = is_self_update_preserve_active_for_dirs(dirs);
    if (wait_debounce_before_orphan_recovery(preserve)) {
        recover_orphaned_host_os_state(dataDir, /*fromSystemAgent=*/false, /*ignoreRunningSingleton=*/false, /*lockIfPhysicalWasHidden=*/!preserve);
    }
    return 0;
}

inline void system_agent_orphan_recovery_hook(bool initialBoot, HANDLE agentStopEv) {
    if (initialBoot) {
        if (agentStopEv && WaitForSingleObject(agentStopEv, 1500) == WAIT_OBJECT_0) return;
        if (!agentStopEv) std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        if (is_host_singleton_alive()) return;
        if (is_self_update_preserve_active_from_system_agent() || is_setup_installer_running()) {
            if (!wait_debounce_before_orphan_recovery(true, agentStopEv)) return;
        }
        recover_orphaned_host_os_state({}, /*fromSystemAgent=*/true, /*ignoreRunningSingleton=*/false, /*lockIfPhysicalWasHidden=*/!is_setup_installer_running());
        return;
    }

    bool preserve = is_self_update_preserve_active_from_system_agent();
    if (wait_debounce_before_orphan_recovery(preserve, agentStopEv)) {
        recover_orphaned_host_os_state({}, /*fromSystemAgent=*/true, /*ignoreRunningSingleton=*/false, /*lockIfPhysicalWasHidden=*/(!preserve && !is_setup_installer_running()));
    }
}

inline void register_system_agent_orphan_recovery_hook() {
    RegDisablePredefinedCacheEx();
    g_systemAgentOrphanHook.store(&system_agent_orphan_recovery_hook, std::memory_order_release);
}

} // namespace desk2xr
