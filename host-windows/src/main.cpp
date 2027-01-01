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
#include <mmsystem.h>
#include <mfapi.h>
#include <winrt/base.h>

#include "text_json_win.hpp"
#include "vdd_config_win.hpp"
#include "sources.hpp"
#include "capture.hpp"
#include "encoder_nvenc.hpp"
#include "server.hpp"
#include "thumbnail.hpp"
#include "qr_encode.hpp"
#include "gui_win.hpp"
#include "sys_bridge_win.hpp"
#include "uiaccess_input_hook_win.hpp"
#include "crash_recovery_win.hpp"
#include "qos_win.hpp"
#include "logger_win.hpp"
#include "firewall_win.hpp"
#include "mcp_core.hpp"
#include "self_test_win.hpp"
#include "e2e_test_win.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

desk2xr::Desk2XRHostServer* g_server = nullptr;

BOOL WINAPI console_ctrl_handler(DWORD ctrlType) {
    DESK2XR_LOG_INFO("[power] console_ctrl_handler ctrlType=%lu", static_cast<unsigned long>(ctrlType));
    if (g_server) {
        if (ctrlType == CTRL_SHUTDOWN_EVENT || ctrlType == CTRL_LOGOFF_EVENT) {
            g_server->notify_system_session_ending(false, true);
        }
        g_server->stop();
    }
    return TRUE;
}

std::string get_exe_dir() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring w(buf, n);
    size_t pos = w.find_last_of(L"\\/");
    if (pos != std::wstring::npos) w.resize(pos);
    return desk2xr::wide_to_utf8(w);
}

std::string get_writable_data_dir(const std::string& exeDir) {
    std::string localCfg = exeDir + "\\host_config.json";
    if (FILE* f = std::fopen(localCfg.c_str(), "r+b")) {
        std::fclose(f);
        return exeDir;
    }
    std::wstring dataDirW = desk2xr::get_local_appdata_install_dir();
    if (!dataDirW.empty()) {
        CreateDirectoryW(dataDirW.c_str(), nullptr);
        return desk2xr::wide_to_utf8(dataDirW);
    }
    return exeDir;
}

} // namespace

int main(int argc, char** argv) {
    // Handle --mcp BEFORE AttachConsole/singleton mutex so stdio pipes remain intact.
    {
        bool mcpFlag = false;
        uint16_t mcpMediaPort = 0;
        for (int i = 1; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "--mcp") {
                mcpFlag = true;
            } else if (arg == "--media-port" && i + 1 < argc) {
                mcpMediaPort = static_cast<uint16_t>(std::atoi(argv[++i]));
            }
        }
        if (mcpFlag) {
            WSADATA wsa{};
            if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;
            desk2xr_mcp::McpServer mcp(desk2xr::DESK2XR_HOST_VERSION, mcpMediaPort);
            int mrc = mcp.run_stdio();
            WSACleanup();
            return mrc;
        }
    }

    SetDllDirectoryW(L"");
    AttachConsole(ATTACH_PARENT_PROCESS);
    timeBeginPeriod(1);
    desk2xr::harden_realtime_process_qos();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetConsoleOutputCP(CP_UTF8);

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--system-agent") == 0 || std::strcmp(argv[i], "--service") == 0) {
            RegDisablePredefinedCacheEx();
            break;
        }
    }

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--crash-guard" && i + 1 < argc) {
            DWORD hostPid = static_cast<DWORD>(std::strtoul(argv[++i], nullptr, 10));
            std::string guardDir;
            int wargc = 0;
            LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
            if (wargv) {
                for (int wi = 1; wi < wargc; ++wi) {
                    if (std::wcscmp(wargv[wi], L"--crash-guard") == 0 && wi + 2 < wargc) {
                        guardDir = desk2xr::wide_to_utf8(wargv[wi + 2]);
                        break;
                    }
                }
                LocalFree(wargv);
            } else if (i + 1 < argc) {
                guardDir = std::string(argv[++i]);
            }
            int crc = desk2xr::run_crash_guard(hostPid, guardDir);
            timeEndPeriod(1);
            return crc;
        }
        if (arg == "--cursor-guard" && i + 1 < argc) {
            DWORD hostPid = static_cast<DWORD>(std::strtoul(argv[++i], nullptr, 10));
            int savedTrails = (i + 1 < argc) ? std::atoi(argv[++i]) : 0;
            int grc = desk2xr::run_cursor_guard(hostPid, savedTrails);
            timeEndPeriod(1);
            return grc;
        }
        if (arg == "--uiaccess-blackout" && i + 1 < argc) {
            DWORD hostPid = static_cast<DWORD>(std::strtoul(argv[++i], nullptr, 10));
            int brc = desk2xr::run_uiaccess_blackout_helper(hostPid);
            timeEndPeriod(1);
            return brc;
        }
        if (arg == "--uiaccess-input-hook" && i + 1 < argc) {
            DWORD hostPid = static_cast<DWORD>(std::strtoul(argv[++i], nullptr, 10));
            int ihrc = desk2xr::run_uiaccess_input_hook_helper(hostPid);
            timeEndPeriod(1);
            return ihrc;
        }
    }

    bool selfTest = false;
    bool e2eTest = false;
    bool restoreDisplays = false;
    bool installFlag = false;
    bool uninstallFlag = false;
    bool headlessFlag = false;
    bool minimizedFlag = false;
    bool showUiFlag = false;
    bool serviceFlag = false;
    bool systemAgentFlag = false;
    bool installServiceFlag = false;
    bool uninstallServiceFlag = false;
    bool stopServiceFlag = false;
    bool launchUserHostFlag = false;
    bool openLogFlag = false;
    bool unregisterVrDriverFlag = false;
    bool registerFirewallFlag = false;
    bool unregisterFirewallFlag = false;
    std::string pinOverride;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--self-test") {
            selfTest = true;
        } else if (arg == "--e2e-test") {
            e2eTest = true;
        } else if (arg == "--restore-displays") {
            restoreDisplays = true;
        } else if (arg == "--install") {
            installFlag = true;
        } else if (arg == "--uninstall") {
            uninstallFlag = true;
        } else if (arg == "--headless") {
            headlessFlag = true;
        } else if (arg == "--minimized") {
            minimizedFlag = true;
        } else if (arg == "--show-ui") {
            showUiFlag = true;
        } else if (arg == "--service") {
            serviceFlag = true;
        } else if (arg == "--system-agent") {
            systemAgentFlag = true;
        } else if (arg == "--install-service") {
            installServiceFlag = true;
        } else if (arg == "--uninstall-service") {
            uninstallServiceFlag = true;
        } else if (arg == "--stop-service") {
            stopServiceFlag = true;
        } else if (arg == "--launch-user-host") {
            launchUserHostFlag = true;
        } else if (arg == "--open-log") {
            openLogFlag = true;
        } else if (arg == "--unregister-vr-driver") {
            unregisterVrDriverFlag = true;
        } else if (arg == "--register-firewall") {
            registerFirewallFlag = true;
        } else if (arg == "--unregister-firewall") {
            unregisterFirewallFlag = true;
        } else if (arg == "--pin" && i + 1 < argc) {
            pinOverride = argv[++i];
        }
    }

    const bool isNormalHostMode = !(
        serviceFlag || systemAgentFlag || installServiceFlag || launchUserHostFlag ||
        stopServiceFlag || uninstallServiceFlag || installFlag || uninstallFlag ||
        restoreDisplays || openLogFlag || unregisterVrDriverFlag ||
        registerFirewallFlag || unregisterFirewallFlag || selfTest || e2eTest
    );
    HANDLE singletonMutex = nullptr;
    if (isNormalHostMode) {
        singletonMutex = CreateMutexW(nullptr, FALSE, L"Local\\Desk2XRHostSingleton");
        if (singletonMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
            if (!minimizedFlag && !headlessFlag) {
                HWND existing = FindWindowW(desk2xr::DESK2XR_GUI_WND_CLASS, nullptr);
                if (existing) {
                    PostMessageW(existing, desk2xr::WM_DESK2XR_SHOW_EXIST, 0, 0);
                }
            }
            std::printf("[desk2xr-host] Already running; exiting duplicate instance.\n");
            CloseHandle(singletonMutex);
            timeEndPeriod(1);
            return 0;
        }
    }

    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::fprintf(stderr, "WSAStartup failed\n");
        if (singletonMutex) CloseHandle(singletonMutex);
        timeEndPeriod(1);
        return 1;
    }
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    if (FAILED(MFStartup(MF_VERSION))) {
        std::fprintf(stderr, "MFStartup failed\n");
        if (singletonMutex) CloseHandle(singletonMutex);
        WSACleanup();
        timeEndPeriod(1);
        return 1;
    }
    Gdiplus::GdiplusStartupInput gdiplusStartupInput;
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr);

    int rc = 0;
    if (serviceFlag) {
        desk2xr::HostLogger::instance().init(desk2xr::get_programdata_desk2xr_dir(), L"desk2xr-service");
        rc = desk2xr::run_system_service();
    } else if (systemAgentFlag) {
        desk2xr::HostLogger::instance().init(desk2xr::get_programdata_desk2xr_dir(), L"desk2xr-sysbridge");
        desk2xr::register_system_agent_orphan_recovery_hook();
        rc = desk2xr::run_system_agent();
    } else if (installServiceFlag) {
        bool ok = desk2xr::install_system_service();
        if (ok && launchUserHostFlag) {
            desk2xr::request_service_launch_user_host(showUiFlag);
        }
        std::printf("Install service: %s\n", ok ? "OK" : "FAILED");
        rc = ok ? 0 : 1;
    } else if (launchUserHostFlag) {
        bool ok = desk2xr::request_service_launch_user_host(showUiFlag);
        std::printf("Launch user host: %s\n", ok ? "OK" : "FAILED");
        rc = ok ? 0 : 1;
    } else if (stopServiceFlag) {
        bool ok = desk2xr::stop_system_service_sync(5000);
        std::printf("Stop service: %s\n", ok ? "OK" : "FAILED");
        rc = ok ? 0 : 1;
    } else if (uninstallServiceFlag) {
        bool ok = desk2xr::uninstall_system_service();
        std::printf("Uninstall service: %s\n", ok ? "OK" : "FAILED");
        rc = ok ? 0 : 1;
    } else if (installFlag) {
        std::wstring msg;
        bool ok = desk2xr::install_host_to_local_appdata(true, msg);
        std::printf("Install: %s\n", ok ? "OK" : "FAILED");
        rc = ok ? 0 : 1;
    } else if (uninstallFlag) {
        desk2xr::uninstall_host_from_local_appdata();
        std::printf("Uninstall: OK\n");
        rc = 0;
    } else if (restoreDisplays) {
        std::string dataDir = get_writable_data_dir(get_exe_dir());
        desk2xr::HostLogger::instance().init(dataDir);
        bool ok = desk2xr::recover_orphaned_host_os_state(
            dataDir,
            /*fromSystemAgent=*/false,
            /*ignoreRunningSingleton=*/true
        );
        std::printf("Restore displays: %s\n", ok ? "OK" : "FAILED");
        rc = ok ? 0 : 1;
    } else if (openLogFlag) {
        std::string dataDir = get_writable_data_dir(get_exe_dir());
        desk2xr::HostLogger::instance().init(dataDir);
        std::wstring logPath = desk2xr::HostLogger::instance().log_path_w();
        std::wstring quoted = L"\"" + logPath + L"\"";
        ShellExecuteW(nullptr, L"open", L"notepad.exe", quoted.c_str(), nullptr, SW_SHOWNORMAL);
        rc = 0;
    } else if (unregisterVrDriverFlag) {
        desk2xr::SteamVrPathHelper::unregister_driver(get_exe_dir());
        rc = 0;
    } else if (registerFirewallFlag) {
        desk2xr::HostLogger::instance().init(desk2xr::get_programdata_desk2xr_dir(), L"desk2xr-service");
        bool ok = desk2xr::register_windows_firewall_rules(desk2xr::utf8_to_wide(get_exe_dir()));
        std::printf("Register firewall: %s\n", ok ? "OK" : "FAILED");
        rc = ok ? 0 : 1;
    } else if (unregisterFirewallFlag) {
        desk2xr::HostLogger::instance().init(desk2xr::get_programdata_desk2xr_dir(), L"desk2xr-service");
        bool ok = desk2xr::unregister_windows_firewall_rules();
        std::printf("Unregister firewall: %s\n", ok ? "OK" : "FAILED");
        rc = ok ? 0 : 1;
    } else if (e2eTest) {
        rc = desk2xr::run_e2e_test();
    } else if (selfTest) {
        rc = desk2xr::run_self_test();
        if (rc == 0) {
            rc = desk2xr::run_e2e_test();
        }
    } else {
        {
            // Construct singletons BEFORE registering std::atexit so C++ LIFO destruction runs AFTER atexit.
            (void)desk2xr::HostLogger::instance();
            (void)desk2xr::BlackoutCursorManager::instance();
            (void)desk2xr::WindowStagingManager::instance();
            (void)desk2xr::WindowAntiOcclusionManager::instance();
            (void)desk2xr::CrashGuardManager::instance();

            desk2xr::BlackoutCursorManager::recover_stale_blank_on_boot();
            desk2xr::WindowStagingManager::recover_stale_on_boot();
            desk2xr::WindowAntiOcclusionManager::recover_stale_on_boot();
            desk2xr::ClearTypeGrayscaleGuard::recover_stale_on_boot();
            desk2xr::ScopedAudioEndpointSwitch::recover_stale_on_boot();
            std::atexit([]() {
                desk2xr::CrashGuardManager::instance().signal_clean_shutdown();
                desk2xr::BlackoutCursorManager::instance().set_physical_blackout_active(false);
                desk2xr::BlackoutCursorManager::instance().set_blanked(false);
                desk2xr::WindowStagingManager::instance().restore_all();
                desk2xr::WindowAntiOcclusionManager::instance().restore_all();
                desk2xr::ClearTypeGrayscaleGuard::recover_stale_on_boot();
                desk2xr::ScopedAudioEndpointSwitch::recover_stale_on_boot();
            });
            desk2xr::ensure_vdd_extra_resolutions_xml(true);
            std::string dataDir = get_writable_data_dir(get_exe_dir());
            desk2xr::HostLogger::instance().init(dataDir);
            DESK2XR_LOG_INFO("============================================================");
            DESK2XR_LOG_INFO("[boot] Desk2XR Host v%s starting | %s",
                             desk2xr::DESK2XR_HOST_VERSION,
                             desk2xr::HostLogger::detect_arch_summary().c_str());
            DESK2XR_LOG_INFO("[boot] data_dir=%s | headless=%d | minimized=%d",
                             dataDir.c_str(), headlessFlag ? 1 : 0, minimizedFlag ? 1 : 0);
            {
                auto sh = desk2xr::query_system_service_health();
                DESK2XR_LOG_INFO("[boot] exe=%s | sys_service(installed=%d running=%d path_match=%d)",
                                 sh.current_exe_utf8.c_str(),
                                 sh.installed ? 1 : 0,
                                 sh.running ? 1 : 0,
                                 sh.binary_matches_current_exe ? 1 : 0);
                if (!sh.installed || !sh.running || !sh.binary_matches_current_exe) {
                    DESK2XR_LOG_WARN("[boot] sys_service mismatch or not running (service_bin=%s)",
                                     sh.service_bin_utf8.c_str());
                }
            }
            std::string cfgPath = dataDir + "\\host_config.json";
            desk2xr::HostConfig cfg = desk2xr::load_or_init_config(cfgPath, pinOverride);
            desk2xr::CrashGuardManager::instance().start_if_service_absent(dataDir);
            bool startMin = minimizedFlag && !showUiFlag && !cfg.paired_tokens.empty();
            desk2xr::Desk2XRHostServer srv(cfg, dataDir, 49152, 49153);
            g_server = &srv;
            SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
            if (headlessFlag) {
                if (!srv.run()) rc = 1;
            } else {
                desk2xr::Desk2XRHostGui gui(srv, startMin);
                rc = gui.run();
            }
            g_server = nullptr;
            bool lingering = srv.has_lingering_client_threads();
            desk2xr::CrashGuardManager::instance().signal_clean_shutdown();
            desk2xr::BlackoutCursorManager::instance().set_physical_blackout_active(false);
            desk2xr::BlackoutCursorManager::instance().set_blanked(false);
            desk2xr::WindowStagingManager::instance().restore_all();
            desk2xr::WindowAntiOcclusionManager::instance().restore_all();
            desk2xr::ClearTypeGrayscaleGuard::recover_stale_on_boot();
            desk2xr::ScopedAudioEndpointSwitch::recover_stale_on_boot();
            if (singletonMutex) {
                CloseHandle(singletonMutex);
                singletonMutex = nullptr;
            }
            if (lingering) {
                DESK2XR_LOG_WARN("[shutdown] Client worker thread(s) still active after drain timeout; terminating cleanly before destructor/MFShutdown");
                desk2xr::HostLogger::instance().shutdown();
                timeEndPeriod(1);
                TerminateProcess(GetCurrentProcess(), static_cast<UINT>(rc));
            }
        }
    }

    desk2xr::HostLogger::instance().shutdown();
    Gdiplus::GdiplusShutdown(gdiplusToken);
    MFShutdown();
    WSACleanup();
    timeEndPeriod(1);
    return rc;
}
