#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <tlhelp32.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>

#include "text_json_win.hpp"
#include "vr_shared_win.hpp"
#include "vr_input_mapper_win.hpp"
#include "input_crypto_win.hpp"
#include <shellapi.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace desk2xr {

inline bool vr_send_osc_udp_localhost(const std::vector<uint8_t>& pkt, uint16_t port = 9000u) {
    if (pkt.empty() || port == 0u) return false;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return false;
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const int sent = sendto(
        s,
        reinterpret_cast<const char*>(pkt.data()),
        static_cast<int>(pkt.size()),
        0,
        reinterpret_cast<const sockaddr*>(&dst),
        sizeof(dst));
    closesocket(s);
    return sent == static_cast<int>(pkt.size());
}

struct SteamVrPathHelper {
    static std::string quote_arg(const std::string& arg) {
        std::string out;
        out.reserve(arg.size() + 2);
        out.push_back('"');
        for (char c : arg) {
            if (c == '"') {
                out += "\\\"";
            } else {
                out.push_back(c);
            }
        }
        out.push_back('"');
        return out;
    }

    static std::string build_vrpathreg_command(
        const std::string& vrpathregPath,
        const std::string& driverDir,
        bool addDriver) {
        return quote_arg(vrpathregPath) + (addDriver ? " adddriver " : " removedriver ") + quote_arg(driverDir);
    }

    static std::string current_exe_dir() {
        wchar_t buf[MAX_PATH * 2]{};
        const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
        if (n == 0u || n >= static_cast<DWORD>(sizeof(buf) / sizeof(buf[0]))) return {};
        std::wstring w(buf, n);
        const size_t pos = w.find_last_of(L"\\/");
        if (pos != std::wstring::npos) w.resize(pos);
        return wide_to_utf8(w);
    }

    static std::string resolve_driver_dir(const std::string& exeDir) {
        if (exeDir.empty()) return {};
        std::string cand = exeDir;
        while (!cand.empty() && (cand.back() == '\\' || cand.back() == '/')) cand.pop_back();
        cand += "\\vrdriver\\desk2xr";
        std::wstring manifestW = utf8_to_wide(cand + "\\driver.vrdrivermanifest");
        if (!manifestW.empty() && GetFileAttributesW(manifestW.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return cand;
        }
        return {};
    }

    static std::string detect_vrpathreg_path() {
        auto checkSteamRoot = [](const std::wstring& root) -> std::string {
            if (root.empty()) return {};
            std::wstring r = root;
            for (auto& ch : r) {
                if (ch == L'/') ch = L'\\';
            }
            while (!r.empty() && r.back() == L'\\') r.pop_back();
            std::wstring cand = r + L"\\steamapps\\common\\SteamVR\\bin\\win64\\vrpathreg.exe";
            if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) {
                return wide_to_utf8(cand);
            }
            return {};
        };

        auto readRegString = [](HKEY hRoot, const wchar_t* subKey, const wchar_t* valueName) -> std::wstring {
            wchar_t buf[MAX_PATH * 2]{};
            DWORD bytes = sizeof(buf);
            DWORD type = 0;
            if (RegGetValueW(hRoot, subKey, valueName, RRF_RT_REG_SZ, &type, buf, &bytes) == ERROR_SUCCESS) {
                return std::wstring(buf);
            }
            return {};
        };

        if (auto p = checkSteamRoot(readRegString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath")); !p.empty()) {
            return p;
        }
        if (auto p = checkSteamRoot(readRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath")); !p.empty()) {
            return p;
        }
        if (auto p = checkSteamRoot(readRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath")); !p.empty()) {
            return p;
        }

        static constexpr const wchar_t* kDefaultRoots[] = {
            L"C:\\Program Files (x86)\\Steam",
            L"C:\\Program Files\\Steam",
        };
        for (const wchar_t* r : kDefaultRoots) {
            if (auto p = checkSteamRoot(r); !p.empty()) {
                return p;
            }
        }
        return {};
    }

    static bool run_vrpathreg(const std::string& vrpathregPath, const std::string& driverDir, bool addDriver, DWORD* outExitCode = nullptr) {
        if (vrpathregPath.empty() || driverDir.empty()) return false;
        std::wstring cmdW = utf8_to_wide(build_vrpathreg_command(vrpathregPath, driverDir, addDriver));
        std::wstring exeW = utf8_to_wide(vrpathregPath);
        if (cmdW.empty() || exeW.empty()) return false;

        std::vector<wchar_t> mutableCmd(cmdW.begin(), cmdW.end());
        mutableCmd.push_back(L'\0');

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(
                exeW.c_str(),
                mutableCmd.data(),
                nullptr,
                nullptr,
                FALSE,
                CREATE_NO_WINDOW,
                nullptr,
                nullptr,
                &si,
                &pi)) {
            return false;
        }
        const DWORD waitRc = WaitForSingleObject(pi.hProcess, 8000u);
        DWORD exitCode = 1u;
        if (waitRc == WAIT_OBJECT_0) {
            GetExitCodeProcess(pi.hProcess, &exitCode);
        } else {
            TerminateProcess(pi.hProcess, 1u);
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (outExitCode) *outExitCode = exitCode;
        return (waitRc == WAIT_OBJECT_0 && exitCode == 0u);
    }

    static std::string detect_steam_config_dir() {
        const std::string vrp = detect_vrpathreg_path();
        if (!vrp.empty()) {
            std::string norm = vrp;
            for (char& c : norm) {
                if (c == '/') c = '\\';
            }
            const std::string lower = ascii_lower_copy(norm);
            const size_t pos = lower.find("\\steamapps\\common\\steamvr\\");
            if (pos != std::string::npos) {
                const std::string cfgDir = norm.substr(0, pos) + "\\config";
                const std::wstring cfgW = utf8_to_wide(cfgDir);
                const DWORD attrs = cfgW.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(cfgW.c_str());
                if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0u) {
                    return cfgDir;
                }
            }
        }
        static constexpr const wchar_t* kDefaults[] = {
            L"C:\\Program Files (x86)\\Steam\\config",
            L"C:\\Program Files\\Steam\\config",
        };
        for (const wchar_t* d : kDefaults) {
            const DWORD attrs = GetFileAttributesW(d);
            if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0u) {
                return wide_to_utf8(d);
            }
        }
        return {};
    }

    static bool ensure_standing_chaperone_if_missing() {
        const std::string cfgDir = detect_steam_config_dir();
        if (cfgDir.empty()) return false;
        const std::string chapPath = cfgDir + "\\chaperone_info.vrchap";
        const std::wstring chapW = utf8_to_wide(chapPath);
        if (chapW.empty()) return false;
        if (GetFileAttributesW(chapW.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return true; // Preserve existing user room-scale / chaperone setup.
        }
        static constexpr const char* kDefaultStandingChapJson =
            "{\n"
            "  \"jsonid\": \"chaperone_info\",\n"
            "  \"version\": 5,\n"
            "  \"time\": \"Mon Dec 28 2026 00:00:00\",\n"
            "  \"universes\": [\n"
            "    {\n"
            "      \"universeID\": \"2\",\n"
            "      \"play_area\": [ 2.0, 2.0 ],\n"
            "      \"collision_bounds\": [\n"
            "        [ [ -1.0, 0.0, -1.0 ], [ -1.0, 2.43, -1.0 ], [ -1.0, 2.43, 1.0 ], [ -1.0, 0.0, 1.0 ] ],\n"
            "        [ [ -1.0, 0.0, 1.0 ], [ -1.0, 2.43, 1.0 ], [ 1.0, 2.43, 1.0 ], [ 1.0, 0.0, 1.0 ] ],\n"
            "        [ [ 1.0, 0.0, 1.0 ], [ 1.0, 2.43, 1.0 ], [ 1.0, 2.43, -1.0 ], [ 1.0, 0.0, -1.0 ] ],\n"
            "        [ [ 1.0, 0.0, -1.0 ], [ 1.0, 2.43, -1.0 ], [ -1.0, 2.43, -1.0 ], [ -1.0, 0.0, -1.0 ] ]\n"
            "      ],\n"
            "      \"standing\": {\n"
            "        \"translation\": [ 0.0, 0.0, 0.0 ],\n"
            "        \"universeID\": \"2\",\n"
            "        \"yaw\": 0.0\n"
            "      }\n"
            "    }\n"
            "  ]\n"
            "}\n";
        std::ofstream ofs(chapW, std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        ofs.write(kDefaultStandingChapJson, static_cast<std::streamsize>(std::strlen(kDefaultStandingChapJson)));
        return ofs.good();
    }

    static bool register_driver(const std::string& exeDir, DWORD* outExitCode = nullptr) {
        const bool ok = run_vrpathreg(detect_vrpathreg_path(), resolve_driver_dir(exeDir), true, outExitCode);
        if (ok) {
            ensure_standing_chaperone_if_missing();
        }
        return ok;
    }

    static bool unregister_driver(const std::string& exeDir, DWORD* outExitCode = nullptr) {
        return run_vrpathreg(detect_vrpathreg_path(), resolve_driver_dir(exeDir), false, outExitCode);
    }
};

struct VrIpcStatusSnapshot {
    bool running = false;
    bool connected = false;
    uint32_t driverPid = 0;
    uint32_t sceneAppPid = 0;
    uint32_t externalControllerCount = 0;
    bool virtualControllersActive = false;
    uint32_t swapSetCount = 0;
    uint64_t presentCount = 0;
    VrIpcPresentPayload lastPresent{};
    std::vector<VrIpcSwapSetPayload> swapSets;
};

class VrIpcServer {
public:
    using PresentCallback = std::function<void(const VrIpcPresentPayload&)>;
    using SceneAppCallback = std::function<void(uint32_t scenePid)>;

    ~VrIpcServer() { stop(); }

    void set_present_callback(PresentCallback cb) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_onPresent = std::move(cb);
    }

    void set_scene_app_callback(SceneAppCallback cb) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_onSceneApp = std::move(cb);
    }

    bool start(const wchar_t* pipeName = kVrIpcPipeName) {
        stop();
        if (!pipeName || !pipeName[0]) return false;
        m_pipeName = pipeName;
        m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!m_stopEvent) return false;
        m_stop.store(false, std::memory_order_release);
        m_running.store(true, std::memory_order_release);
        m_thread = std::thread(&VrIpcServer::serve_loop, this);
        return true;
    }

    void stop() {
        m_stop.store(true, std::memory_order_release);
        if (m_stopEvent) {
            SetEvent(m_stopEvent);
        }
        if (m_thread.joinable()) {
            m_thread.join();
        }
        if (m_stopEvent) {
            CloseHandle(m_stopEvent);
            m_stopEvent = nullptr;
        }
        m_running.store(false, std::memory_order_release);
        m_connected.store(false, std::memory_order_release);
    }

    VrIpcStatusSnapshot snapshot() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        VrIpcStatusSnapshot snap;
        snap.running = m_running.load(std::memory_order_acquire);
        snap.connected = m_connected.load(std::memory_order_acquire);
        snap.driverPid = m_driverPid;
        snap.sceneAppPid = m_sceneAppPid;
        snap.externalControllerCount = m_externalControllerCount;
        snap.virtualControllersActive = m_virtualControllersActive;
        snap.swapSetCount = static_cast<uint32_t>(m_swapSets.size());
        snap.presentCount = m_presentCount;
        snap.lastPresent = m_lastPresent;
        snap.swapSets = m_swapSets;
        return snap;
    }

    std::vector<uint32_t> swap_set_owner_pids() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        std::vector<uint32_t> out;
        for (const auto& ss : m_swapSets) {
            if (ss.ownerPid != 0u &&
                std::find(out.begin(), out.end(), ss.ownerPid) == out.end()) {
                out.push_back(ss.ownerPid);
            }
        }
        return out;
    }

private:
    bool read_exact_overlapped(HANDLE pipe, void* dst, DWORD len, HANDLE ioEvent) {
        uint8_t* p = static_cast<uint8_t*>(dst);
        DWORD total = 0;
        while (total < len && !m_stop.load(std::memory_order_acquire)) {
            ResetEvent(ioEvent);
            OVERLAPPED ov{};
            ov.hEvent = ioEvent;
            DWORD got = 0;
            BOOL ok = ReadFile(pipe, p + total, len - total, &got, &ov);
            if (!ok) {
                DWORD err = GetLastError();
                if (err != ERROR_IO_PENDING) return false;
                HANDLE waits[2] = { m_stopEvent, ioEvent };
                DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (wr != WAIT_OBJECT_0 + 1) {
                    CancelIo(pipe);
                    return false;
                }
                if (!GetOverlappedResult(pipe, &ov, &got, FALSE) || got == 0) {
                    return false;
                }
            } else if (got == 0) {
                return false;
            }
            total += got;
        }
        return total == len;
    }

    void handle_message(const VrIpcHeader& hdr, const std::vector<uint8_t>& payload) {
        PresentCallback cbCopy;
        SceneAppCallback sceneCbCopy;
        VrIpcPresentPayload presentCopy{};
        uint32_t scenePidCopy = 0u;
        bool invokeCb = false;
        bool invokeSceneCb = false;

        switch (static_cast<VrIpcMsgType>(hdr.type)) {
        case VrIpcMsgType::Hello:
            if (payload.size() == sizeof(VrIpcHelloPayload)) {
                VrIpcHelloPayload hello{};
                std::memcpy(&hello, payload.data(), sizeof(hello));
                std::lock_guard<std::mutex> lk(m_mtx);
                m_driverPid = hello.driverPid;
            }
            break;
        case VrIpcMsgType::SwapSetCreated:
            if (payload.size() == sizeof(VrIpcSwapSetPayload)) {
                VrIpcSwapSetPayload ss{};
                std::memcpy(&ss, payload.data(), sizeof(ss));
                std::lock_guard<std::mutex> lk(m_mtx);
                m_swapSets.push_back(ss);
            }
            break;
        case VrIpcMsgType::SwapSetDestroyed:
            if (payload.size() == sizeof(VrIpcSwapSetDestroyedPayload)) {
                VrIpcSwapSetDestroyedPayload sd{};
                std::memcpy(&sd, payload.data(), sizeof(sd));
                std::lock_guard<std::mutex> lk(m_mtx);
                if (sd.allForPid != 0u) {
                    m_swapSets.erase(
                        std::remove_if(m_swapSets.begin(), m_swapSets.end(),
                            [&](const VrIpcSwapSetPayload& x) { return x.ownerPid == sd.ownerPid; }),
                        m_swapSets.end());
                } else {
                    m_swapSets.erase(
                        std::remove_if(m_swapSets.begin(), m_swapSets.end(),
                            [&](const VrIpcSwapSetPayload& x) {
                                return x.handles[0] == sd.handle || x.handles[1] == sd.handle || x.handles[2] == sd.handle;
                            }),
                        m_swapSets.end());
                }
            }
            break;
        case VrIpcMsgType::PresentFrame:
            if (payload.size() == sizeof(VrIpcPresentPayload)) {
                std::memcpy(&presentCopy, payload.data(), sizeof(presentCopy));
                std::lock_guard<std::mutex> lk(m_mtx);
                m_lastPresent = presentCopy;
                ++m_presentCount;
                if (m_onPresent) {
                    cbCopy = m_onPresent;
                    invokeCb = true;
                }
            }
            break;
        case VrIpcMsgType::SceneAppChanged:
            if (payload.size() == sizeof(VrIpcSceneAppPayload)) {
                VrIpcSceneAppPayload sa{};
                std::memcpy(&sa, payload.data(), sizeof(sa));
                std::lock_guard<std::mutex> lk(m_mtx);
                m_sceneAppPid = sa.scenePid;
                if (m_onSceneApp) {
                    sceneCbCopy = m_onSceneApp;
                    scenePidCopy = sa.scenePid;
                    invokeSceneCb = true;
                }
            }
            break;
        case VrIpcMsgType::ControllerStatus:
            if (payload.size() == sizeof(VrIpcControllerStatusPayload)) {
                VrIpcControllerStatusPayload cs{};
                std::memcpy(&cs, payload.data(), sizeof(cs));
                std::lock_guard<std::mutex> lk(m_mtx);
                m_externalControllerCount = cs.externalControllerCount;
                m_virtualControllersActive = (cs.virtualControllersActive != 0u);
            }
            break;
        default:
            break;
        }

        if (invokeCb && cbCopy) {
            cbCopy(presentCopy);
        }
        if (invokeSceneCb && sceneCbCopy) {
            sceneCbCopy(scenePidCopy);
        }
    }

    void serve_loop() {
        HANDLE ioEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ioEvent) {
            m_running.store(false, std::memory_order_release);
            return;
        }

        VrScopedIpcSecurity pipeSec;
        while (!m_stop.load(std::memory_order_acquire)) {
            HANDLE pipe = CreateNamedPipeW(
                m_pipeName.c_str(),
                PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                1,
                65536,
                65536,
                0,
                pipeSec.valid ? &pipeSec.sa : nullptr);
            if (pipe == INVALID_HANDLE_VALUE && pipeSec.valid) {
                pipe = CreateNamedPipeW(
                    m_pipeName.c_str(),
                    PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                    PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                    1,
                    65536,
                    65536,
                    0,
                    nullptr);
            }
            if (pipe == INVALID_HANDLE_VALUE) {
                WaitForSingleObject(m_stopEvent, 200);
                continue;
            }

            ResetEvent(ioEvent);
            OVERLAPPED ov{};
            ov.hEvent = ioEvent;
            BOOL connected = ConnectNamedPipe(pipe, &ov);
            if (!connected) {
                DWORD err = GetLastError();
                if (err == ERROR_PIPE_CONNECTED) {
                    connected = TRUE;
                } else if (err == ERROR_IO_PENDING) {
                    HANDLE waits[2] = { m_stopEvent, ioEvent };
                    DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                    if (wr == WAIT_OBJECT_0 + 1) {
                        DWORD dummy = 0;
                        connected = GetOverlappedResult(pipe, &ov, &dummy, FALSE);
                    } else {
                        CancelIo(pipe);
                    }
                }
            }

            if (connected && !m_stop.load(std::memory_order_acquire)) {
                m_connected.store(true, std::memory_order_release);
                std::vector<uint8_t> payload;
                while (!m_stop.load(std::memory_order_acquire)) {
                    VrIpcHeader hdr{};
                    if (!read_exact_overlapped(pipe, &hdr, sizeof(hdr), ioEvent)) break;
                    if (hdr.magic != kVrIpcMagic || hdr.version != kVrIpcVersion || hdr.payloadLen > 65536u) break;
                    payload.resize(hdr.payloadLen);
                    if (hdr.payloadLen > 0 && !read_exact_overlapped(pipe, payload.data(), hdr.payloadLen, ioEvent)) break;
                    handle_message(hdr, payload);
                }
                m_connected.store(false, std::memory_order_release);
                SceneAppCallback sceneCbCopy;
                {
                    std::lock_guard<std::mutex> lk(m_mtx);
                    m_sceneAppPid = 0u;
                    m_externalControllerCount = 0u;
                    m_virtualControllersActive = false;
                    sceneCbCopy = m_onSceneApp;
                }
                if (sceneCbCopy) sceneCbCopy(0u);
                DisconnectNamedPipe(pipe);
            }
            CloseHandle(pipe);
        }

        CloseHandle(ioEvent);
        m_running.store(false, std::memory_order_release);
        m_connected.store(false, std::memory_order_release);
    }

    std::wstring m_pipeName;
    HANDLE m_stopEvent = nullptr;
    std::thread m_thread;
    std::atomic<bool> m_stop{ false };
    std::atomic<bool> m_running{ false };
    std::atomic<bool> m_connected{ false };

    mutable std::mutex m_mtx;
    uint32_t m_driverPid = 0;
    uint32_t m_sceneAppPid = 0;
    uint32_t m_externalControllerCount = 0;
    bool m_virtualControllersActive = false;
    uint64_t m_presentCount = 0;
    VrIpcPresentPayload m_lastPresent{};
    std::vector<VrIpcSwapSetPayload> m_swapSets;
    PresentCallback m_onPresent;
    SceneAppCallback m_onSceneApp;
};

struct VrRuntimeConfig {
    VrQualityTier qualityTier = VrQualityTier::Standard;
    float vrLuminance = 1.0f;
    uint32_t cutoutMode = 0u; // 0=Off, 1=Desk, 2=Floor
    bool testPattern = false;
    bool danceLock = false;
    bool vrTextMode = false;
    VrVirtualCtrlMode virtualCtrlMode = VrVirtualCtrlMode::Auto;
    VrInputProfile inputProfile = VrInputProfile::Auto;
    VrRightTurnMode rightTurnMode = VrRightTurnMode::FollowProfile;
    VrOpticsParams optics{};
};

class VrHostController {
public:
    VrHostController() {
        m_ipcServer.set_present_callback([this](const VrIpcPresentPayload& p) {
            const int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            m_lastPresentSteadyMs.store(nowMs, std::memory_order_release);
            std::lock_guard<std::mutex> lk(m_presentMtx);
            m_latestPresent = p;
            ++m_presentSeq;
            m_presentCv.notify_all();
        });
        m_ipcServer.set_scene_app_callback([this](uint32_t scenePid) {
            if (scenePid == 0u) {
                set_detected_vr_app_name("");
                return;
            }
            const std::string base = query_process_exe_basename(static_cast<DWORD>(scenePid));
            const std::string lower = ascii_lower_copy(base);
            if (!lower.empty() && !is_steamvr_system_exe_lower(lower)) {
                set_detected_vr_app_name(base);
            }
        });
    }

    ~VrHostController() {
        stop_pc_keyboard_hook();
        set_app_audio_muted(false);
        stop_session();
    }

    void set_mic_mute_sink(std::function<void(bool)> cb) {
        std::function<void(bool)> cbCopy;
        bool effectiveMuted = false;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_micMuteSink = std::move(cb);
            cbCopy = m_micMuteSink;
            effectiveMuted = (m_sessionActive && m_micMuted);
        }
        notify_mic_mute_sink(std::move(cbCopy), effectiveMuted);
    }

    void start_pc_keyboard_hook() {
        stop_pc_keyboard_hook();
        std::lock_guard<std::mutex> hookLk(m_kbHookMtx);
        if (m_kbHookThread.joinable()) return;
        HANDLE readyEvt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!readyEvt) return;
        m_kbHookReadyEvent = readyEvt;
        m_kbHookThreadId.store(0u, std::memory_order_release);
        m_kbHookStop.store(false, std::memory_order_release);
        kb_hook_owner().store(this, std::memory_order_release);
        m_kbHookThread = std::thread([this, readyEvt]() {
            MSG msg{};
            PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
            m_kbHookThreadId.store(GetCurrentThreadId(), std::memory_order_release);
            HHOOK hook = nullptr;
            if (!m_kbHookStop.load(std::memory_order_acquire)) {
                hook = SetWindowsHookExW(
                    WH_KEYBOARD_LL,
                    &VrHostController::low_level_kb_proc,
                    GetModuleHandleW(nullptr),
                    0);
            }
            SetEvent(readyEvt);
            if (hook) {
                while (!m_kbHookStop.load(std::memory_order_acquire)) {
                    const BOOL gm = GetMessageW(&msg, nullptr, 0, 0);
                    if (gm <= 0) break;
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                UnhookWindowsHookEx(hook);
            }
            m_kbHookThreadId.store(0u, std::memory_order_release);
        });
        WaitForSingleObject(readyEvt, 1500u);
        CloseHandle(readyEvt);
        m_kbHookReadyEvent = nullptr;
    }

    void stop_pc_keyboard_hook() {
        std::thread toJoin;
        {
            std::lock_guard<std::mutex> hookLk(m_kbHookMtx);
            m_kbHookStop.store(true, std::memory_order_release);
            VrHostController* expected = this;
            kb_hook_owner().compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
            const DWORD tid = m_kbHookThreadId.load(std::memory_order_acquire);
            if (tid != 0u) {
                PostThreadMessageW(tid, WM_QUIT, 0, 0);
            }
            if (m_kbHookThread.joinable()) {
                toJoin = std::move(m_kbHookThread);
            }
        }
        // Always join outside m_mtx so low_level_kb_proc -> on_pc_key_for_vr cannot deadlock.
        if (toJoin.joinable()) {
            toJoin.join();
        }
    }

    void ensure_standby_armed() {
        std::string exeDirCopy;
        bool needAutoReg = false;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (!m_experimentalEnabled || m_exeDir.empty()) return;
            if (!m_shmWriter.is_open()) {
                if (m_shmWriter.open(kVrStateShmLocalName)) {
                    const auto spec = vr_quality_tier_spec(m_runtimeCfg.qualityTier);
                    m_state.sessionFlags.hmdConnected = 1u;
                    m_state.sessionFlags.qualityTier = static_cast<uint32_t>(spec.tier);
                    m_state.sessionFlags.targetFps = spec.fps;
                    m_state.sessionFlags.micMuted = m_micMuted ? 1u : 0u;
                    pack_ctrl_mode_into_state_locked();
                    VrShmOpticsSnapshot optSnap{};
                    sync_optics_into_state_locked(optSnap);
                    m_shmWriter.write_state(m_state, optSnap.opticsGen > 0u ? &optSnap : nullptr);
                }
            }
            if (!m_ipcServer.snapshot().running) {
                m_ipcServer.start(kVrIpcPipeName);
            }
            exeDirCopy = m_exeDir;
            needAutoReg = !m_driverAutoRegistered;
        }
        if (needAutoReg) {
            if (SteamVrPathHelper::register_driver(exeDirCopy)) {
                std::lock_guard<std::mutex> lk(m_mtx);
                m_driverAutoRegistered = true;
            } else {
                SteamVrPathHelper::ensure_standing_chaperone_if_missing();
            }
        }
    }

    bool is_vr_streaming_active() const {
        if (!is_experimental_enabled()) return false;
        const auto snap = m_ipcServer.snapshot();
        if (!snap.connected || snap.presentCount == 0u) return false;
        const int64_t lastMs = m_lastPresentSteadyMs.load(std::memory_order_acquire);
        if (lastMs <= 0) return false;
        const int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        return (nowMs - lastMs) <= 5000;
    }

    static std::unordered_set<DWORD> collect_process_tree_pids(const std::vector<DWORD>& rootPids) {
        std::unordered_set<DWORD> result;
        if (rootPids.empty()) return result;
        std::unordered_map<DWORD, std::vector<DWORD>> children;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W pe{};
            pe.dwSize = sizeof(pe);
            if (Process32FirstW(snap, &pe)) {
                do {
                    if (pe.th32ProcessID != 0u && pe.th32ParentProcessID != 0u) {
                        children[pe.th32ParentProcessID].push_back(pe.th32ProcessID);
                    }
                } while (Process32NextW(snap, &pe));
            }
            CloseHandle(snap);
        }
        std::vector<DWORD> stack;
        for (DWORD rp : rootPids) {
            if (rp != 0u && result.insert(rp).second) {
                stack.push_back(rp);
            }
        }
        while (!stack.empty()) {
            const DWORD cur = stack.back();
            stack.pop_back();
            auto it = children.find(cur);
            if (it == children.end()) continue;
            for (DWORD child : it->second) {
                if (child != 0u && result.insert(child).second) {
                    stack.push_back(child);
                }
            }
        }
        return result;
    }

    void set_app_audio_muted(bool muted) {
        size_t count = 0;
        {
            std::lock_guard<std::mutex> lk(m_appAudioMtx);
            m_appAudioMuted = muted;
            if (muted) {
                apply_vr_app_audio_mute_locked();
                count = m_mutedVrAudioPids.size();
            } else {
                count = m_mutedVrAudioPids.size();
                restore_vr_app_audio_mute_locked();
            }
        }
        DESK2XR_LOG_INFO("[vr] per-app VR audio mute -> %s (pids=%zu)",
                         muted ? "MUTED" : "RESTORED", count);
    }

    bool is_app_audio_muted() const {
        std::lock_guard<std::mutex> lk(m_appAudioMtx);
        return m_appAudioMuted;
    }

    static bool is_vrchat_app_name(const std::string& name) {
        const std::string lower = ascii_lower_copy(name);
        return lower == "vrchat" || lower == "vrchat.exe";
    }

    void set_detected_vr_app_name(const std::string& appName) {
        if (appName.empty()) {
            m_detectedAppKnown.store(false, std::memory_order_release);
            m_detectedAppIsVrChat.store(false, std::memory_order_release);
        } else {
            m_detectedAppIsVrChat.store(is_vrchat_app_name(appName), std::memory_order_release);
            m_detectedAppKnown.store(true, std::memory_order_release);
        }
        std::lock_guard<std::mutex> lk(m_mtx);
        sync_wasd_profile_locked();
        if (m_sessionActive && m_shmWriter.is_open()) {
            m_wasd.apply_to_controllers(m_state.controllers, m_runtimeCfg.danceLock);
            m_shmWriter.write_state(m_state);
        }
    }

    std::string detect_active_vr_app_name() const {
        if (!is_vr_streaming_active()) return {};
        const int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        {
            std::lock_guard<std::mutex> clk(m_vrAppCacheMtx);
            if (!m_vrAppCacheName.empty() && (nowMs - m_vrAppCacheMs) <= 2000) {
                return m_vrAppCacheName;
            }
        }
        std::string found = "SteamVR";
        const auto rootPids = resolve_active_vr_scene_root_pids();
        if (!rootPids.empty()) {
            const std::string base = query_process_exe_basename(rootPids[0]);
            const std::string lower = ascii_lower_copy(base);
            if (lower == "vrchat.exe") found = "VRChat";
            else if (lower == "hlvr.exe") found = "Half-Life: Alyx";
            else if (lower == "beat saber.exe") found = "Beat Saber";
            else if (lower == "resonite.exe") found = "Resonite";
            else if (lower == "cluster.exe") found = "Cluster";
            else if (lower == "virtualcast.exe") found = "VirtualCast";
            else if (lower == "bonelab.exe") found = "BONELAB";
            else if (!base.empty()) {
                found = base;
                if (lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".exe") == 0) {
                    found.resize(found.size() - 4);
                }
            }
        }
        {
            std::lock_guard<std::mutex> clk(m_vrAppCacheMtx);
            m_vrAppCacheName = found;
            m_vrAppCacheMs = nowMs;
        }
        if (!found.empty() && found != "SteamVR") {
            m_detectedAppIsVrChat.store(is_vrchat_app_name(found), std::memory_order_release);
            m_detectedAppKnown.store(true, std::memory_order_release);
        }
        return found;
    }

    void configure(const std::string& exeDir, bool experimentalEnabled) {
        std::function<void(bool)> cbCopy;
        bool notifyStop = false;
        bool armStandby = false;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (exeDir != m_exeDir) {
                m_driverAutoRegistered = false;
            }
            m_exeDir = exeDir;
            m_experimentalEnabled = experimentalEnabled;
            if (!experimentalEnabled) {
                stop_session_locked(true);
                cbCopy = m_micMuteSink;
                notifyStop = true;
            } else if (!m_exeDir.empty()) {
                armStandby = true;
            }
        }
        if (notifyStop) {
            stop_pc_keyboard_hook();
            notify_mic_mute_sink(std::move(cbCopy), false);
        } else if (armStandby) {
            ensure_standby_armed();
        }
    }

    void set_experimental_enabled(bool enabled) {
        std::function<void(bool)> cbCopy;
        bool notifyStop = false;
        bool armStandby = false;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_experimentalEnabled = enabled;
            if (!enabled) {
                stop_session_locked(true);
                cbCopy = m_micMuteSink;
                notifyStop = true;
            } else if (!m_exeDir.empty()) {
                armStandby = true;
            }
        }
        if (notifyStop) {
            stop_pc_keyboard_hook();
            notify_mic_mute_sink(std::move(cbCopy), false);
        } else if (armStandby) {
            ensure_standby_armed();
        }
    }

    bool is_experimental_enabled() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_experimentalEnabled;
    }

    VrRuntimeConfig runtime_config() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_runtimeCfg;
    }

    void update_runtime_config(const VrRuntimeConfig& cfg) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_runtimeCfg = cfg;
        m_runtimeCfg.vrLuminance = std::clamp(m_runtimeCfg.vrLuminance, 0.05f, 1.00f);
        m_runtimeCfg.cutoutMode = std::min<uint32_t>(m_runtimeCfg.cutoutMode, 2u);
        m_wasd.set_dance_lock(m_runtimeCfg.danceLock);
        if (m_runtimeCfg.danceLock) {
            m_runtimeCfg.vrTextMode = false;
        }
        const auto spec = vr_quality_tier_spec(m_runtimeCfg.qualityTier);
        m_state.sessionFlags.qualityTier = static_cast<uint32_t>(spec.tier);
        m_state.sessionFlags.targetFps = spec.fps;
        m_state.sessionFlags.vrLuminance = m_runtimeCfg.vrLuminance;
        m_state.sessionFlags.cutoutMode = m_runtimeCfg.cutoutMode;
        m_state.sessionFlags.danceLockActive = m_runtimeCfg.danceLock ? 1u : 0u;
        m_state.sessionFlags.vrFocused = m_vrFocused ? 1u : 0u;
        m_state.sessionFlags.micMuted = m_micMuted ? 1u : 0u;
        VrShmOpticsSnapshot optSnap{};
        sync_optics_into_state_locked(optSnap);
        pack_ctrl_mode_into_state_locked();
        sync_wasd_profile_locked();
        m_wasd.apply_to_controllers(m_state.controllers, m_runtimeCfg.danceLock, 0ULL, m_state.hmdPose);
        if (m_shmWriter.is_open()) {
            m_shmWriter.write_state(m_state, optSnap.opticsGen > 0u ? &optSnap : nullptr);
        }
    }

    void set_vr_text_mode(bool enabled) {
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_runtimeCfg.vrTextMode = enabled;
            if (enabled) {
                m_wasd.reset_all();
                for (int i = 0; i < 2; ++i) {
                    m_state.controllers[i].thumbstick[0] = 0.0f;
                    m_state.controllers[i].thumbstick[1] = 0.0f;
                    m_state.controllers[i].buttonsMask = 0u;
                }
                if (m_sessionActive && m_shmWriter.is_open()) {
                    m_shmWriter.write_state(m_state);
                }
            }
        }
        DESK2XR_LOG_INFO("[vr] text_mode=%d", enabled ? 1 : 0);
    }

    bool is_vr_text_mode() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_runtimeCfg.vrTextMode;
    }

    void set_vr_focused(bool focused) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_vrFocused = focused;
        m_wasd.set_vr_focused(focused);
        m_state.sessionFlags.vrFocused = focused ? 1u : 0u;
        if (!focused) {
            m_runtimeCfg.vrTextMode = false;
            m_remoteCtrlDown = false;
            m_remoteLShiftDown = false;
            m_remoteRShiftDown = false;
            m_remoteAltDown = false;
            m_gamepadGripApplied[0] = false;
            m_gamepadGripApplied[1] = false;
            m_gamepadTrigApplied[0] = false;
            m_gamepadTrigApplied[1] = false;
            m_gamepadAppliedBtns[0] = 0u;
            m_gamepadAppliedBtns[1] = 0u;
            for (int i = 0; i < 2; ++i) {
                m_state.controllers[i].thumbstick[0] = 0.0f;
                m_state.controllers[i].thumbstick[1] = 0.0f;
                m_state.controllers[i].buttonsMask = 0u;
            }
        }
        if (m_sessionActive && m_shmWriter.is_open()) {
            m_shmWriter.write_state(m_state);
        }
    }

    void set_mic_muted(bool muted) {
        std::function<void(bool)> cbCopy;
        bool effectiveMuted = false;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_micMuted = muted;
            m_state.sessionFlags.micMuted = muted ? 1u : 0u;
            if (m_sessionActive && m_shmWriter.is_open()) {
                m_shmWriter.write_state(m_state);
            }
            cbCopy = m_micMuteSink;
            effectiveMuted = (m_sessionActive && m_micMuted);
        }
        notify_mic_mute_sink(std::move(cbCopy), effectiveMuted);
    }

    bool toggle_mic_muted() {
        bool result = false;
        std::function<void(bool)> cbCopy;
        bool effectiveMuted = false;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_micMuted = !m_micMuted;
            result = m_micMuted;
            m_state.sessionFlags.micMuted = m_micMuted ? 1u : 0u;
            if (m_sessionActive && m_shmWriter.is_open()) {
                m_shmWriter.write_state(m_state);
            }
            cbCopy = m_micMuteSink;
            effectiveMuted = (m_sessionActive && m_micMuted);
        }
        notify_mic_mute_sink(std::move(cbCopy), effectiveMuted);
        return result;
    }

    bool is_mic_muted() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_micMuted;
    }

    bool is_session_active() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_sessionActive;
    }

    void update_controller_input(uint8_t side, const VrControllerState& ctrl) {
        if (side > 1u) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_experimentalEnabled || !m_sessionActive || !m_shmWriter.is_open()) return;
        const uint64_t nowMs = vr_monotonic_now_ns() / 1000000ULL;
        m_wasd.tick_timers(nowMs);
        m_state.controllers[side] = ctrl;
        m_rawCtrlAimY[side] = ctrl.aimPose[1];
        m_rawCtrlGripY[side] = ctrl.gripPose[1];
        m_hasRawCtrl[side] = (ctrl.valid != 0u);
        if (m_hasRawCtrl[side]) {
            const float dy = effective_posture_delta_y_locked();
            m_state.controllers[side].aimPose[1] = std::max(0.04f, m_rawCtrlAimY[side] + dy);
            m_state.controllers[side].gripPose[1] = std::max(0.04f, m_rawCtrlGripY[side] + dy);
        }
        m_wasd.apply_to_controllers(m_state.controllers, m_runtimeCfg.danceLock, nowMs, m_state.hmdPose);
        m_shmWriter.write_state(m_state);
    }

    bool on_pc_turn_delta_for_vr(int16_t dx, int16_t dy, uint64_t nowMsOverride = 0ULL) {
        (void)dy;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_experimentalEnabled || !m_sessionActive || !m_shmWriter.is_open()) return false;
        const uint64_t nowMs = (nowMsOverride > 0ULL) ? nowMsOverride : (vr_monotonic_now_ns() / 1000000ULL);
        if (!m_wasd.on_mouse_turn_delta(dx, nowMs)) return false;
        m_wasd.apply_to_controllers(m_state.controllers, m_runtimeCfg.danceLock, nowMs, m_state.hmdPose);
        m_shmWriter.write_state(m_state);
        return true;
    }

    bool on_pc_mouse_buttons_for_vr(uint8_t btnMask, uint64_t nowMsOverride = 0ULL) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_experimentalEnabled || !m_sessionActive || !m_shmWriter.is_open() || m_runtimeCfg.vrTextMode) return false;
        const uint64_t nowMs = (nowMsOverride > 0ULL) ? nowMsOverride : (vr_monotonic_now_ns() / 1000000ULL);
        const bool shiftHeld = m_remoteLShiftDown || m_remoteRShiftDown ||
                               ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
        sync_wasd_profile_locked();
        if (!m_wasd.on_mouse_buttons(btnMask, nowMs, shiftHeld)) return false;
        m_wasd.apply_to_controllers(m_state.controllers, m_runtimeCfg.danceLock, nowMs, m_state.hmdPose);
        m_shmWriter.write_state(m_state);
        return true;
    }

    bool on_pc_mouse_wheel_for_vr(int16_t wheelSteps, uint64_t nowMsOverride = 0ULL) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_experimentalEnabled || !m_sessionActive || !m_shmWriter.is_open() || m_runtimeCfg.vrTextMode) return false;
        const uint64_t nowMs = (nowMsOverride > 0ULL) ? nowMsOverride : (vr_monotonic_now_ns() / 1000000ULL);
        sync_wasd_profile_locked();
        if (!m_wasd.on_mouse_wheel(wheelSteps, nowMs)) return false;
        m_wasd.apply_to_controllers(m_state.controllers, m_runtimeCfg.danceLock, nowMs, m_state.hmdPose);
        m_shmWriter.write_state(m_state);
        return true;
    }

    void apply_gamepad_to_vr(const D2xGamepadPayload& gp) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_experimentalEnabled || !m_sessionActive || !m_shmWriter.is_open()) return;
        if (!m_vrFocused || m_runtimeCfg.danceLock || gp.active == 0u) return;
        auto normAxis = [](int16_t v) -> float {
            const float f = static_cast<float>(v) / 32767.0f;
            return (std::fabs(f) < 0.08f) ? 0.0f : std::clamp(f, -1.0f, 1.0f);
        };
        m_state.controllers[0].thumbstick[0] = normAxis(gp.thumb_lx);
        m_state.controllers[0].thumbstick[1] = normAxis(gp.thumb_ly);
        m_state.controllers[1].thumbstick[0] = normAxis(gp.thumb_rx);
        m_state.controllers[1].thumbstick[1] = normAxis(gp.thumb_ry);
        const float trigL = static_cast<float>(gp.left_trigger) / 255.0f;
        const float trigR = static_cast<float>(gp.right_trigger) / 255.0f;
        if (trigL >= 0.75f) {
            m_state.controllers[0].triggerVal = std::max(m_state.controllers[0].triggerVal, trigL);
            m_state.controllers[0].buttonsMask |= (kVrBtnTriggerClick | kVrBtnTriggerTouch | kVrBtnTouchValid);
            m_gamepadTrigApplied[0] = true;
        } else if (m_gamepadTrigApplied[0]) {
            m_state.controllers[0].triggerVal = 0.0f;
            m_state.controllers[0].buttonsMask &= ~(kVrBtnTriggerClick | kVrBtnTriggerTouch);
            m_gamepadTrigApplied[0] = false;
        } else {
            m_state.controllers[0].triggerVal = std::max(m_state.controllers[0].triggerVal, trigL);
        }
        if (trigR >= 0.75f) {
            m_state.controllers[1].triggerVal = std::max(m_state.controllers[1].triggerVal, trigR);
            m_state.controllers[1].buttonsMask |= (kVrBtnTriggerClick | kVrBtnTriggerTouch | kVrBtnTouchValid);
            m_gamepadTrigApplied[1] = true;
        } else if (m_gamepadTrigApplied[1]) {
            m_state.controllers[1].triggerVal = 0.0f;
            m_state.controllers[1].buttonsMask &= ~(kVrBtnTriggerClick | kVrBtnTriggerTouch);
            m_gamepadTrigApplied[1] = false;
        } else {
            m_state.controllers[1].triggerVal = std::max(m_state.controllers[1].triggerVal, trigR);
        }
        const bool lbHeld = (gp.buttons & 0x0100u) != 0u;
        const bool rbHeld = (gp.buttons & 0x0200u) != 0u;
        if (lbHeld) {
            m_state.controllers[0].gripVal = 1.0f;
            m_state.controllers[0].buttonsMask |= (kVrBtnGripClick | kVrBtnGripTouch | kVrBtnTouchValid);
            m_gamepadGripApplied[0] = true;
        } else if (m_gamepadGripApplied[0]) {
            m_state.controllers[0].gripVal = 0.0f;
            m_state.controllers[0].buttonsMask &= ~(kVrBtnGripClick | kVrBtnGripTouch);
            m_gamepadGripApplied[0] = false;
        }
        if (rbHeld) {
            m_state.controllers[1].gripVal = 1.0f;
            m_state.controllers[1].buttonsMask |= (kVrBtnGripClick | kVrBtnGripTouch | kVrBtnTouchValid);
            m_gamepadGripApplied[1] = true;
        } else if (m_gamepadGripApplied[1]) {
            m_state.controllers[1].gripVal = 0.0f;
            m_state.controllers[1].buttonsMask &= ~(kVrBtnGripClick | kVrBtnGripTouch);
            m_gamepadGripApplied[1] = false;
        }
        uint32_t gpLeftBtns = 0u;
        uint32_t gpRightBtns = 0u;
        if (gp.buttons & 0x0010u) gpLeftBtns |= kVrBtnB;               // Start -> Left B (menu)
        if (gp.buttons & 0x0040u) gpLeftBtns |= kVrBtnThumbstickClick; // L3 -> Left Thumbstick click (sprint)
        if (gp.buttons & 0x4000u) gpLeftBtns |= kVrBtnA;               // X -> Left A (mute/interact)
        if (gp.buttons & 0x1000u) gpRightBtns |= kVrBtnA;              // A -> Right A (jump)
        if (gp.buttons & 0x2000u) gpRightBtns |= kVrBtnB;              // B -> Right B
        m_state.controllers[0].buttonsMask = (m_state.controllers[0].buttonsMask & ~m_gamepadAppliedBtns[0]) | gpLeftBtns;
        m_state.controllers[1].buttonsMask = (m_state.controllers[1].buttonsMask & ~m_gamepadAppliedBtns[1]) | gpRightBtns;
        m_gamepadAppliedBtns[0] = gpLeftBtns;
        m_gamepadAppliedBtns[1] = gpRightBtns;
        m_shmWriter.write_state(m_state);
    }

    bool send_vr_chatbox_osc(const std::string& text, bool immediate, bool notifySound = true, uint16_t port = 9000u) const {
        const auto pkt = vr_build_osc_chatbox_input_packet(text, immediate, notifySound);
        const bool ok = vr_send_osc_udp_localhost(pkt, port);
        DESK2XR_LOG_INFO("[vr] osc chatbox immediate=%d notify=%d bytes=%zu ok=%d",
                         immediate ? 1 : 0, notifySound ? 1 : 0, pkt.size(), ok ? 1 : 0);
        return ok;
    }

    bool set_vr_chatbox_typing_osc(bool typing, uint16_t port = 9000u) const {
        const auto pkt = vr_build_osc_chatbox_typing_packet(typing);
        return vr_send_osc_udp_localhost(pkt, port);
    }

    bool inject_vr_app_unicode_text(const std::string& utf8, bool pressEnter = false) const {
        HWND target = find_active_vr_app_hwnd();
        if (!target) return false;
        if (IsIconic(target)) {
            ShowWindow(target, SW_SHOWNOACTIVATE);
        }
        if (GetForegroundWindow() != target) {
            SetForegroundWindow(target);
        }
        const std::wstring wide = utf8_to_wide(utf8);
        std::vector<INPUT> inputs;
        inputs.reserve((wide.size() + (pressEnter ? 1u : 0u)) * 2u);
        auto appendVk = [&](WORD vk) {
            INPUT d{};
            d.type = INPUT_KEYBOARD;
            d.ki.wVk = vk;
            d.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
            INPUT u = d;
            u.ki.dwFlags = KEYEVENTF_KEYUP;
            inputs.push_back(d);
            inputs.push_back(u);
        };
        for (wchar_t ch : wide) {
            if (ch == L'\r') continue;
            if (ch == L'\n') {
                appendVk(VK_RETURN);
                continue;
            }
            INPUT d{};
            d.type = INPUT_KEYBOARD;
            d.ki.wScan = static_cast<WORD>(ch);
            d.ki.dwFlags = KEYEVENTF_UNICODE;
            INPUT u = d;
            u.ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
            inputs.push_back(d);
            inputs.push_back(u);
        }
        if (pressEnter) {
            appendVk(VK_RETURN);
        }
        if (inputs.empty()) return true;
        const UINT sent = SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
        DESK2XR_LOG_INFO("[vr] unicode-text len=%zu events=%u/%zu enter=%d",
                         wide.size(), sent, inputs.size(), pressEnter ? 1 : 0);
        return sent == static_cast<UINT>(inputs.size());
    }

    bool on_pc_key_for_vr(
        uint16_t vk,
        bool down,
        uint64_t nowMsOverride = 0ULL,
        bool isExt = false,
        bool fromLocalHook = false) {
        const auto ipcSnap = m_ipcServer.snapshot();
        bool consumed = false;
        bool micToggled = false;
        bool effectiveMuted = false;
        bool injectText = false;
        bool injectCombo = false;
        bool comboCtrl = false;
        bool comboShift = false;
        bool comboAlt = false;
        bool sendOscChatboxOpen = false;
        bool logKey = false;
        bool logDrop = false;
        bool dropFocused = false;
        bool dropDanceLock = false;
        bool dropActive = false;
        uint32_t logLBtn = 0u;
        uint32_t logRBtn = 0u;
        float logLTrig = 0.0f;
        float logLx = 0.0f;
        float logLy = 0.0f;
        float logPosture = 0.0f;
        std::function<void(bool)> cbCopy;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (!fromLocalHook) {
                if (vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL) {
                    m_remoteCtrlDown = down;
                } else if (vk == VK_LSHIFT) {
                    m_remoteLShiftDown = down;
                } else if (vk == VK_RSHIFT) {
                    m_remoteRShiftDown = down;
                } else if (vk == VK_SHIFT) {
                    m_remoteLShiftDown = down;
                    m_remoteRShiftDown = down;
                } else if (vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU) {
                    m_remoteAltDown = down;
                }
            }
            const bool ctrlHeld = fromLocalHook
                ? ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0)
                : m_remoteCtrlDown;
            const bool lShiftHeld = fromLocalHook
                ? ((GetAsyncKeyState(VK_LSHIFT) & 0x8000) != 0)
                : m_remoteLShiftDown;
            const bool rShiftHeld = fromLocalHook
                ? ((GetAsyncKeyState(VK_RSHIFT) & 0x8000) != 0)
                : m_remoteRShiftDown;
            const bool shiftHeld = lShiftHeld || rShiftHeld ||
                (fromLocalHook && ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0));
            const bool altHeld = fromLocalHook
                ? ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0)
                : m_remoteAltDown;

            if (!m_experimentalEnabled || !m_sessionActive || !m_shmWriter.is_open()) {
                logDrop = true;
                dropFocused = m_vrFocused;
                dropDanceLock = m_runtimeCfg.danceLock;
                dropActive = m_sessionActive;
            } else if (m_vrFocused && !m_runtimeCfg.danceLock && m_runtimeCfg.vrTextMode) {
                m_vrKeyEventCount += 1ULL;
                m_lastVrKeyVk = vk;
                injectText = true;
            } else if (m_vrFocused && !m_runtimeCfg.danceLock) {
                const uint64_t nowMs = (nowMsOverride > 0ULL) ? nowMsOverride : (vr_monotonic_now_ns() / 1000000ULL);
                sync_wasd_profile_locked();
                const bool effectiveGeneric = effective_is_generic_profile_locked();
                if (!effectiveGeneric) {
                    // VRChat 2D keybinds inside VR mode
                    if (vk == 'Y' && !ctrlHeld && !altHeld && !shiftHeld) {
                        consumed = true;
                        m_vrKeyEventCount += 1ULL;
                        m_lastVrKeyVk = vk;
                        if (down) {
                            sendOscChatboxOpen = true;
                        }
                    } else if (shiftHeld && !ctrlHeld && !altHeld && vk >= VK_F1 && vk <= VK_F8) {
                        consumed = true;
                        m_vrKeyEventCount += 1ULL;
                        m_lastVrKeyVk = vk;
                        if (down) {
                            const int side = (lShiftHeld && !rShiftHeld) ? 0 : 1;
                            if (vk == VK_F1) {
                                m_wasd.set_kb_gesture(side, VrChatHandGesture::None);
                            } else {
                                m_wasd.toggle_kb_gesture(side, VrWasdController::vrchat_gesture_for_fk(vk));
                            }
                            apply_posture_offset_to_pose_locked();
                            m_wasd.apply_to_controllers(m_state.controllers, m_runtimeCfg.danceLock, nowMs, m_state.hmdPose);
                            m_shmWriter.write_state(m_state);
                        }
                    } else if (!fromLocalHook && VrWasdController::is_vrchat_system_hotkey(vk, ctrlHeld, shiftHeld, altHeld)) {
                        consumed = true;
                        m_vrKeyEventCount += 1ULL;
                        m_lastVrKeyVk = vk;
                        if (down) {
                            injectCombo = true;
                            comboCtrl = ctrlHeld;
                            comboShift = shiftHeld;
                            comboAlt = altHeld;
                        }
                    } else {
                        consumed = m_wasd.on_key_event(vk, down, &micToggled, nowMs);
                        if (consumed) {
                            m_vrKeyEventCount += 1ULL;
                            m_lastVrKeyVk = vk;
                            if (micToggled) {
                                m_micMuted = !m_micMuted;
                                m_state.sessionFlags.micMuted = m_micMuted ? 1u : 0u;
                                cbCopy = m_micMuteSink;
                                effectiveMuted = (m_sessionActive && m_micMuted);
                            }
                            apply_posture_offset_to_pose_locked();
                            m_wasd.apply_to_controllers(m_state.controllers, m_runtimeCfg.danceLock, nowMs, m_state.hmdPose);
                            m_shmWriter.write_state(m_state);
                            if (down && (vk == VK_ESCAPE || vk == VK_TAB || vk == VK_RETURN || vk == 'R' ||
                                         vk == 'C' || vk == 'Z' || vk == 'M' || vk == 'V' || vk == VK_SPACE ||
                                         vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT)) {
                                logKey = true;
                                logLBtn = m_state.controllers[0].buttonsMask;
                                logRBtn = m_state.controllers[1].buttonsMask;
                                logLTrig = m_state.controllers[0].triggerVal;
                                logLx = m_state.controllers[0].thumbstick[0];
                                logLy = m_state.controllers[0].thumbstick[1];
                                logPosture = m_wasd.posture_offset_m();
                            }
                        }
                    }
                } else {
                    // Generic VR app profile: pass through raw keys when virtual controllers are OFF
                    // or when a key is not mapped by VrWasdController.
                    const bool virtualCtrlsOn =
                        (m_runtimeCfg.virtualCtrlMode != VrVirtualCtrlMode::Off) &&
                        (!ipcSnap.connected || ipcSnap.virtualControllersActive);
                    if (!virtualCtrlsOn) {
                        if (!fromLocalHook) {
                            consumed = true;
                            m_vrKeyEventCount += 1ULL;
                            m_lastVrKeyVk = vk;
                            injectText = true;
                        } else {
                            consumed = false;
                        }
                    } else {
                        consumed = m_wasd.on_key_event(vk, down, &micToggled, nowMs);
                        if (!consumed) {
                            if (!fromLocalHook) {
                                consumed = true;
                                m_vrKeyEventCount += 1ULL;
                                m_lastVrKeyVk = vk;
                                injectText = true;
                            }
                        } else {
                            m_vrKeyEventCount += 1ULL;
                            m_lastVrKeyVk = vk;
                            if (micToggled) {
                                m_micMuted = !m_micMuted;
                                m_state.sessionFlags.micMuted = m_micMuted ? 1u : 0u;
                                cbCopy = m_micMuteSink;
                                effectiveMuted = (m_sessionActive && m_micMuted);
                            }
                            apply_posture_offset_to_pose_locked();
                            m_wasd.apply_to_controllers(m_state.controllers, m_runtimeCfg.danceLock, nowMs, m_state.hmdPose);
                            m_shmWriter.write_state(m_state);
                        }
                    }
                }
            } else {
                logDrop = true;
                dropFocused = m_vrFocused;
                dropDanceLock = m_runtimeCfg.danceLock;
                dropActive = m_sessionActive;
            }
        }
        if (sendOscChatboxOpen) {
            send_vr_chatbox_osc("", false, false);
            return true;
        }
        if (injectCombo) {
            inject_vr_app_key_combo(vk, comboCtrl, comboShift, comboAlt, isExt);
            return true;
        }
        if (injectText) {
            const bool injOk = inject_vr_app_key(vk, down, isExt);
            if (down && (vk == VK_ESCAPE || vk == VK_TAB || vk == VK_RETURN || vk == VK_BACK ||
                         HostLogger::instance().should_log_throttled("vr_text_key", 500))) {
                DESK2XR_LOG_INFO("[vr] text-key vk=0x%02X down=%d ext=%d ok=%d",
                                 vk, down ? 1 : 0, isExt ? 1 : 0, injOk ? 1 : 0);
            }
            return true;
        }
        if (logDrop && HostLogger::instance().should_log_throttled("vr_key_drop", 2000)) {
            DESK2XR_LOG_INFO("[vr] key dropped vk=0x%02X down=%d active=%d focused=%d dance=%d",
                             vk, down ? 1 : 0, dropActive ? 1 : 0, dropFocused ? 1 : 0, dropDanceLock ? 1 : 0);
        }
        if (logKey) {
            DESK2XR_LOG_INFO("[vr] key vk=0x%02X down=%d lBtn=0x%X rBtn=0x%X lTrig=%.2f lStick=(%.2f,%.2f) posture=%.2f",
                             vk, down ? 1 : 0, logLBtn, logRBtn, logLTrig, logLx, logLy, logPosture);
        }
        if (micToggled) {
            notify_mic_mute_sink(std::move(cbCopy), effectiveMuted);
        }
        return consumed;
    }

    bool launch_steamvr_and_app(bool registerDriver, bool launchSteamVr, bool launchVrChat, std::string& outErr) {
        outErr.clear();
        std::string exeDirCopy;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (!m_experimentalEnabled) {
                outErr = "pcvr_experimental_disabled";
                return false;
            }
            exeDirCopy = m_exeDir;
        }
        if (SteamVrPathHelper::detect_vrpathreg_path().empty()) {
            outErr = "steamvr_not_installed";
            return false;
        }
        if (registerDriver) {
            if (!SteamVrPathHelper::register_driver(exeDirCopy)) {
                outErr = "register_driver_failed";
                return false;
            }
            std::lock_guard<std::mutex> lk(m_mtx);
            m_driverAutoRegistered = true;
        }
        if (launchVrChat) {
            // Default microphone ON when entering VR space (VR app applies its own mic brake).
            set_mic_muted(false);
        }
        if (launchSteamVr) {
            ShellExecuteW(nullptr, L"open", L"steam://rungameid/250820", nullptr, nullptr, SW_SHOWNORMAL);
        }
        if (launchSteamVr && launchVrChat) {
            // Give SteamVR time to activate driver_desk2xr.dll and begin presenting frames before VRChat probes OpenVR.
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(8000);
            while (std::chrono::steady_clock::now() < deadline) {
                const auto snap = m_ipcServer.snapshot();
                if (snap.connected && snap.presentCount > 0u) {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
            }
        }
        if (launchVrChat) {
            ShellExecuteW(nullptr, L"open", L"steam://rungameid/438100", nullptr, nullptr, SW_SHOWNORMAL);
        }
        return true;
    }

    bool start_session(VrQualityTier tier = VrQualityTier::Standard, uint64_t* outSessionGen = nullptr) {
        std::function<void(bool)> cbCopy;
        bool effectiveMuted = false;
        std::string exeDirCopy;
        bool needAutoReg = false;
        uint64_t startedGen = 0ULL;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (!m_experimentalEnabled) return false;
            if (!m_shmWriter.is_open() && !m_shmWriter.open(kVrStateShmLocalName)) {
                return false;
            }
            m_runtimeCfg.qualityTier = tier;
            const auto spec = vr_quality_tier_spec(tier);
            m_state = vr_make_default_state_slot(tier);
            m_rawHmdY = m_state.hmdPose[1];
            m_hasRawCtrl[0] = false;
            m_hasRawCtrl[1] = false;
            m_gamepadGripApplied[0] = false;
            m_gamepadGripApplied[1] = false;
            m_gamepadTrigApplied[0] = false;
            m_gamepadTrigApplied[1] = false;
            m_gamepadAppliedBtns[0] = 0u;
            m_gamepadAppliedBtns[1] = 0u;
            m_wasd.reset_posture();
            m_runtimeCfg.vrTextMode = false;
            m_state.sessionFlags.hmdConnected = 1u;
            m_state.sessionFlags.vrLuminance = m_runtimeCfg.vrLuminance;
            m_state.sessionFlags.cutoutMode = m_runtimeCfg.cutoutMode;
            m_state.sessionFlags.danceLockActive = m_runtimeCfg.danceLock ? 1u : 0u;
            m_state.sessionFlags.vrFocused = m_vrFocused ? 1u : 0u;
            m_state.sessionFlags.micMuted = m_micMuted ? 1u : 0u;
            VrShmOpticsSnapshot optSnap{};
            sync_optics_into_state_locked(optSnap);
            pack_ctrl_mode_into_state_locked();
            m_wasd.set_vr_focused(m_vrFocused);
            m_wasd.set_dance_lock(m_runtimeCfg.danceLock);
            sync_wasd_profile_locked();
            m_shmWriter.write_state(m_state, optSnap.opticsGen > 0u ? &optSnap : nullptr);
            if (!m_ipcServer.snapshot().running) {
                m_ipcServer.start(kVrIpcPipeName);
            }
            m_sessionActive = true;
            ++m_sessionGen;
            startedGen = m_sessionGen;
            if (outSessionGen) *outSessionGen = startedGen;
            cbCopy = m_micMuteSink;
            effectiveMuted = m_micMuted;
            exeDirCopy = m_exeDir;
            needAutoReg = (!m_exeDir.empty() && !m_driverAutoRegistered);
        }
        DESK2XR_LOG_INFO("[vr] session started gen=%llu tier=%u",
                         static_cast<unsigned long long>(startedGen),
                         static_cast<unsigned>(tier));
        set_app_audio_muted(false);
        notify_mic_mute_sink(std::move(cbCopy), effectiveMuted);
        if (needAutoReg && SteamVrPathHelper::register_driver(exeDirCopy)) {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_driverAutoRegistered = true;
        }
        return true;
    }

    void stop_session(uint64_t expectedSessionGen = 0ULL) {
        std::function<void(bool)> cbCopy;
        uint64_t activeGen = 0ULL;
        bool ignoredStale = false;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (expectedSessionGen != 0ULL && expectedSessionGen != m_sessionGen) {
                activeGen = m_sessionGen;
                ignoredStale = true;
            } else {
                const bool fullTeardown = (!m_experimentalEnabled || m_exeDir.empty());
                stop_session_locked(fullTeardown);
                cbCopy = m_micMuteSink;
                m_presentCv.notify_all();
            }
        }
        if (ignoredStale) {
            DESK2XR_LOG_INFO("[vr] stale session stop ignored (gen=%llu active_gen=%llu)",
                             static_cast<unsigned long long>(expectedSessionGen),
                             static_cast<unsigned long long>(activeGen));
            return;
        }
        stop_pc_keyboard_hook();
        notify_mic_mute_sink(std::move(cbCopy), false);
    }

    void update_pose(const VrStateSlot& slot) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_experimentalEnabled || !m_sessionActive || !m_shmWriter.is_open()) return;
        m_state = slot;
        m_state.sessionFlags.hmdConnected = 1u;
        m_shmWriter.write_state(m_state);
    }

    void update_hmd_pose(
        uint32_t poseSeq,
        const float pos[3],
        const float quat[4],
        const float angVel[3],
        const float linVel[3]) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_experimentalEnabled || !m_sessionActive || !m_shmWriter.is_open()) return;
        m_state.poseSeq = poseSeq;
        if (pos) {
            m_rawHmdY = pos[1];
            m_state.hmdPose[0] = pos[0];
            apply_posture_offset_to_pose_locked();
            m_state.hmdPose[2] = pos[2];
        }
        if (quat) {
            const VrQuat nq = vr_quat_normalize({ quat[0], quat[1], quat[2], quat[3] });
            m_state.hmdPose[3] = nq.x;
            m_state.hmdPose[4] = nq.y;
            m_state.hmdPose[5] = nq.z;
            m_state.hmdPose[6] = nq.w;
        }
        if (angVel) {
            m_state.hmdPose[7] = angVel[0];
            m_state.hmdPose[8] = angVel[1];
            m_state.hmdPose[9] = angVel[2];
        }
        if (linVel) {
            m_state.hmdPose[10] = linVel[0];
            m_state.hmdPose[11] = linVel[1];
            m_state.hmdPose[12] = linVel[2];
        }
        const uint64_t nowMs = vr_monotonic_now_ns() / 1000000ULL;
        if (m_wasd.tick_timers(nowMs)) {
            m_wasd.apply_to_controllers(m_state.controllers, m_runtimeCfg.danceLock, nowMs, m_state.hmdPose);
        }
        m_state.sessionFlags.hmdConnected = 1u;
        m_shmWriter.write_state(m_state);
    }

    VrStateSlot latest_state() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_state;
    }

    bool wait_for_present_until(
        uint64_t lastSeenSeq,
        std::chrono::steady_clock::time_point deadline,
        VrIpcPresentPayload& outPresent,
        uint64_t& outNewSeq) {
        std::unique_lock<std::mutex> lk(m_presentMtx);
        if (m_presentSeq == lastSeenSeq) {
            m_presentCv.wait_until(lk, deadline, [&]() {
                return m_presentSeq != lastSeenSeq;
            });
        }
        if (m_presentSeq != lastSeenSeq) {
            outPresent = m_latestPresent;
            outNewSeq = m_presentSeq;
            return true;
        }
        outNewSeq = lastSeenSeq;
        return false;
    }

    bool wait_for_present(
        uint64_t lastSeenSeq,
        uint32_t timeoutMs,
        VrIpcPresentPayload& outPresent,
        uint64_t& outNewSeq) {
        return wait_for_present_until(
            lastSeenSeq,
            std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs),
            outPresent,
            outNewSeq);
    }

    static bool is_vr_hook_vk(uint16_t vk) noexcept {
        switch (vk) {
        case 'W': case 'A': case 'S': case 'D':
        case 'Q': case 'E':
        case 'R':
        case 'C': case 'Z':
        case 'M': case 'V':
        case 'Y':
        case VK_F1: case VK_F2: case VK_F3: case VK_F4:
        case VK_F5: case VK_F6: case VK_F7: case VK_F8:
        case VK_SPACE:
        case VK_LEFT:
        case VK_RIGHT:
        case VK_ESCAPE:
        case VK_TAB:
        case VK_RETURN:
        case VK_SHIFT:
        case VK_LSHIFT:
        case VK_RSHIFT:
            return true;
        default:
            return false;
        }
    }

    static bool should_consume_hook_vk(uint16_t vk) noexcept {
        return vk != VK_SHIFT && vk != VK_LSHIFT && vk != VK_RSHIFT;
    }

    std::string status_json() const {
        std::string exeDirCopy;
        bool expEnabled = false;
        bool sessionActive = false;
        bool vrFocused = true;
        bool micMuted = false;
        uint64_t vrKeyCount = 0ULL;
        uint16_t lastVrKeyVk = 0u;
        uint32_t leftBtnsMask = 0u;
        uint32_t rightBtnsMask = 0u;
        float postureOffsetM = 0.0f;
        VrRuntimeConfig rcfg{};
        bool effectiveGeneric = false;
        bool effectiveRightStick = false;
        uint32_t eyeW = 0u;
        uint32_t eyeH = 0u;
        VrOpticsParams effOptics{};
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            exeDirCopy = m_exeDir;
            expEnabled = m_experimentalEnabled;
            sessionActive = m_sessionActive;
            vrFocused = m_vrFocused;
            micMuted = m_micMuted;
            vrKeyCount = m_vrKeyEventCount;
            lastVrKeyVk = m_lastVrKeyVk;
            leftBtnsMask = m_state.controllers[0].buttonsMask;
            rightBtnsMask = m_state.controllers[1].buttonsMask;
            postureOffsetM = m_wasd.posture_offset_m();
            rcfg = m_runtimeCfg;
            effOptics = vr_sanitize_optics(m_runtimeCfg.optics);
            vr_compute_optics_eye_resolution(m_runtimeCfg.qualityTier, effOptics, eyeW, eyeH);
            effectiveGeneric = effective_is_generic_profile_locked();
            effectiveRightStick = effective_right_turn_uses_stick_locked();
        }
        const bool driverPresent = !SteamVrPathHelper::resolve_driver_dir(exeDirCopy).empty();
        const bool steamvrDetected = !SteamVrPathHelper::detect_vrpathreg_path().empty();
        const auto ipcSnap = m_ipcServer.snapshot();
        const bool vrStreaming = is_vr_streaming_active();
        bool appAudioMutedNow = false;
        {
            std::lock_guard<std::mutex> alk(m_appAudioMtx);
            if (m_appAudioMuted) {
                if (!vrStreaming) {
                    m_appAudioMuted = false;
                    restore_vr_app_audio_mute_locked();
                } else {
                    apply_vr_app_audio_mute_locked();
                }
            }
            appAudioMutedNow = m_appAudioMuted;
        }
        const auto vrRootPids = vrStreaming ? resolve_active_vr_scene_root_pids() : std::vector<DWORD>{};
        const uint32_t vrAppPid = vrRootPids.empty() ? 0u : static_cast<uint32_t>(vrRootPids[0]);
        const std::string vrAppName = vrStreaming ? detect_active_vr_app_name() : std::string();

        std::ostringstream oss;
        oss << "{\"ok\":true"
            << ",\"experimental_enabled\":" << (expEnabled ? "true" : "false")
            << ",\"session_active\":" << (sessionActive ? "true" : "false")
            << ",\"driver_present\":" << (driverPresent ? "true" : "false")
            << ",\"steamvr_detected\":" << (steamvrDetected ? "true" : "false")
            << ",\"pipe_connected\":" << (ipcSnap.connected ? "true" : "false")
            << ",\"vr_streaming\":" << (vrStreaming ? "true" : "false")
            << ",\"vr_app_name\":\"" << json_escape(vrAppName) << "\""
            << ",\"vr_app_pid\":" << vrAppPid
            << ",\"app_audio_muted\":" << (appAudioMutedNow ? "true" : "false")
            << ",\"swap_set_count\":" << ipcSnap.swapSetCount
            << ",\"present_count\":" << ipcSnap.presentCount
            << ",\"quality_tier\":" << static_cast<uint32_t>(rcfg.qualityTier)
            << ",\"vr_luminance\":" << rcfg.vrLuminance
            << ",\"cutout_mode\":" << rcfg.cutoutMode
            << ",\"test_pattern\":" << (rcfg.testPattern ? "true" : "false")
            << ",\"dance_lock\":" << (rcfg.danceLock ? "true" : "false")
            << ",\"vr_focused\":" << (vrFocused ? "true" : "false")
            << ",\"mic_muted\":" << (micMuted ? "true" : "false")
            << ",\"vr_key_count\":" << vrKeyCount
            << ",\"last_vr_key_vk\":" << lastVrKeyVk
            << ",\"left_buttons_mask\":" << leftBtnsMask
            << ",\"right_buttons_mask\":" << rightBtnsMask
            << ",\"posture_offset_m\":" << postureOffsetM
            << ",\"vr_text_mode\":" << (rcfg.vrTextMode ? "true" : "false")
            << ",\"virtual_ctrl_mode\":" << static_cast<uint32_t>(rcfg.virtualCtrlMode)
            << ",\"input_profile\":" << static_cast<uint32_t>(rcfg.inputProfile)
            << ",\"effective_input_profile\":\"" << (effectiveGeneric ? "generic" : "vrchat") << "\""
            << ",\"right_turn_mode\":" << static_cast<uint32_t>(rcfg.rightTurnMode)
            << ",\"effective_right_turn_stick\":" << (effectiveRightStick ? "true" : "false")
            << ",\"external_controller_count\":" << ipcSnap.externalControllerCount
            << ",\"virtual_controllers_active\":" << (ipcSnap.virtualControllersActive ? "true" : "false")
            << ",\"optics_valid\":" << (effOptics.valid ? "true" : "false")
            << ",\"optics_eye_width\":" << eyeW
            << ",\"optics_eye_height\":" << eyeH
            << ",\"optics_ipd_mm\":" << (effOptics.ipdMeters * 1000.0f)
            << ",\"optics_hud_fit_scale\":" << effOptics.hudFitScale << "}";
        return oss.str();
    }

private:
    static std::atomic<VrHostController*>& kb_hook_owner() noexcept {
        static std::atomic<VrHostController*> owner{ nullptr };
        return owner;
    }

    static LRESULT CALLBACK low_level_kb_proc(int nCode, WPARAM wParam, LPARAM lParam) {
        if (nCode == HC_ACTION && lParam != 0) {
            const KBDLLHOOKSTRUCT* ks = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
            if ((ks->flags & LLKHF_INJECTED) == 0u) {
                const bool isDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
                const bool isUp = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
                if (isDown || isUp) {
                    const uint16_t vk = static_cast<uint16_t>(ks->vkCode);
                    if (is_vr_hook_vk(vk)) {
                        const bool hasMod = isDown && (
                            (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 ||
                            (GetAsyncKeyState(VK_MENU) & 0x8000) != 0 ||
                            (GetAsyncKeyState(VK_LWIN) & 0x8000) != 0 ||
                            (GetAsyncKeyState(VK_RWIN) & 0x8000) != 0);
                        if (!hasMod) {
                            if (VrHostController* owner = kb_hook_owner().load(std::memory_order_acquire)) {
                                if (owner->on_pc_key_for_vr(vk, isDown, 0ULL, false, true) && should_consume_hook_vk(vk)) {
                                    return 1;
                                }
                            }
                        }
                    }
                }
            }
        }
        return CallNextHookEx(nullptr, nCode, wParam, lParam);
    }

    static void notify_mic_mute_sink(std::function<void(bool)> cb, bool effectiveMuted) {
        if (cb) cb(effectiveMuted);
    }

    struct ScopedComInit {
        HRESULT hr = E_FAIL;
        ScopedComInit() { hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED); }
        ~ScopedComInit() {
            if (hr == S_OK || hr == S_FALSE) {
                CoUninitialize();
            }
        }
        ScopedComInit(const ScopedComInit&) = delete;
        ScopedComInit& operator=(const ScopedComInit&) = delete;
    };

    static bool is_steamvr_system_exe_lower(const std::string& lower) {
        return lower == "vrserver.exe" || lower == "vrcompositor.exe" ||
               lower == "vrmonitor.exe" || lower == "vrdashboard.exe" ||
               lower == "vrwebhelper.exe" || lower == "vrstartup.exe" ||
               lower == "vrmedia.exe" || lower == "steam.exe" ||
               lower == "steamwebhelper.exe" || lower == "desk2xr-host.exe";
    }

    static bool is_known_vr_exe_lower(const std::string& lower) {
        return lower == "vrchat.exe" || lower == "resonite.exe" || lower == "cluster.exe" ||
               lower == "virtualcast.exe" || lower == "hlvr.exe" ||
               lower == "beat saber.exe" || lower == "bonelab.exe";
    }

    static bool is_common_non_vr_exe_lower(const std::string& lower) {
        return lower == "chrome.exe" || lower == "msedge.exe" || lower == "firefox.exe" ||
               lower == "discord.exe" || lower == "spotify.exe" || lower == "explorer.exe";
    }

    static std::string query_process_exe_basename(DWORD pid) {
        if (pid == 0u) return {};
        HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!hProc) return {};
        wchar_t buf[MAX_PATH * 2]{};
        DWORD sz = static_cast<DWORD>(sizeof(buf) / sizeof(buf[0]));
        std::string out;
        if (QueryFullProcessImageNameW(hProc, 0, buf, &sz) && sz > 0u) {
            std::wstring w(buf, sz);
            const size_t pos = w.find_last_of(L"\\/");
            if (pos != std::wstring::npos) w.erase(0, pos + 1);
            out = wide_to_utf8(w);
        }
        CloseHandle(hProc);
        return out;
    }

    static bool process_loads_vr_runtime_dll(DWORD pid) {
        if (pid == 0u) return false;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
        if (snap == INVALID_HANDLE_VALUE) return false;
        bool found = false;
        MODULEENTRY32W me{};
        me.dwSize = sizeof(me);
        if (Module32FirstW(snap, &me)) {
            do {
                const std::string lower = ascii_lower_copy(wide_to_utf8(me.szModule));
                if (lower == "openvr_api.dll" || lower == "steamxr_win64.dll" || lower == "openxr_loader.dll") {
                    found = true;
                    break;
                }
            } while (Module32NextW(snap, &me));
        }
        CloseHandle(snap);
        return found;
    }

    static std::vector<DWORD> list_active_render_audio_pids() {
        ScopedComInit com;
        std::vector<DWORD> out;
        const DWORD selfPid = GetCurrentProcessId();
        IMMDeviceEnumerator* en = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en))) || !en) {
            return out;
        }
        IMMDeviceCollection* col = nullptr;
        if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) && col) {
            UINT devCount = 0;
            col->GetCount(&devCount);
            for (UINT i = 0; i < devCount; ++i) {
                IMMDevice* dev = nullptr;
                if (FAILED(col->Item(i, &dev)) || !dev) continue;
                IAudioSessionManager2* mgr = nullptr;
                if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                            reinterpret_cast<void**>(&mgr))) && mgr) {
                    IAudioSessionEnumerator* se = nullptr;
                    if (SUCCEEDED(mgr->GetSessionEnumerator(&se)) && se) {
                        int sc = 0;
                        se->GetCount(&sc);
                        for (int j = 0; j < sc; ++j) {
                            IAudioSessionControl* ctrl = nullptr;
                            if (FAILED(se->GetSession(j, &ctrl)) || !ctrl) continue;
                            AudioSessionState st = AudioSessionStateInactive;
                            ctrl->GetState(&st);
                            if (st != AudioSessionStateExpired) {
                                IAudioSessionControl2* ctrl2 = nullptr;
                                if (SUCCEEDED(ctrl->QueryInterface(__uuidof(IAudioSessionControl2),
                                                                   reinterpret_cast<void**>(&ctrl2))) && ctrl2) {
                                    DWORD pid = 0u;
                                    if (SUCCEEDED(ctrl2->GetProcessId(&pid)) && pid != 0u && pid != selfPid) {
                                        if (std::find(out.begin(), out.end(), pid) == out.end()) {
                                            out.push_back(pid);
                                        }
                                    }
                                    ctrl2->Release();
                                }
                            }
                            ctrl->Release();
                        }
                        se->Release();
                    }
                    mgr->Release();
                }
                dev->Release();
            }
            col->Release();
        }
        en->Release();
        return out;
    }

    std::vector<DWORD> resolve_active_vr_scene_root_pids() const {
        // Tier 1: OpenVR driver VREvent_SceneApplicationChanged PID.
        const auto snap = m_ipcServer.snapshot();
        if (snap.sceneAppPid != 0u) {
            const std::string lower = ascii_lower_copy(query_process_exe_basename(snap.sceneAppPid));
            if (!lower.empty() && !is_steamvr_system_exe_lower(lower)) {
                return { static_cast<DWORD>(snap.sceneAppPid) };
            }
        }
        // Tier 2: Direct-mode swap-set owner PIDs reported by OpenVR driver.
        const auto owners = m_ipcServer.swap_set_owner_pids();
        if (!owners.empty()) {
            std::vector<DWORD> valid;
            for (uint32_t op : owners) {
                const std::string lower = ascii_lower_copy(query_process_exe_basename(op));
                if (!lower.empty() && !is_steamvr_system_exe_lower(lower)) {
                    valid.push_back(static_cast<DWORD>(op));
                }
            }
            if (!valid.empty()) return valid;
        }
        // Tier 3: Active eRender audio sessions loading OpenVR/OpenXR DLLs (works without SteamVR restart).
        const auto audioPids = list_active_render_audio_pids();
        if (!audioPids.empty()) {
            std::vector<DWORD> matched;
            for (DWORD pid : audioPids) {
                const std::string lower = ascii_lower_copy(query_process_exe_basename(pid));
                if (lower.empty() || is_steamvr_system_exe_lower(lower) || is_common_non_vr_exe_lower(lower)) {
                    continue;
                }
                if (is_known_vr_exe_lower(lower) || process_loads_vr_runtime_dll(pid)) {
                    matched.push_back(pid);
                }
            }
            if (!matched.empty()) return matched;
        }
        // Tier 4: Known VR executable fallback.
        std::vector<DWORD> fallback;
        HANDLE psnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (psnap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W pe{};
            pe.dwSize = sizeof(pe);
            if (Process32FirstW(psnap, &pe)) {
                do {
                    const std::string lower = ascii_lower_copy(wide_to_utf8(pe.szExeFile));
                    if (is_known_vr_exe_lower(lower)) {
                        fallback.push_back(pe.th32ProcessID);
                    }
                } while (Process32NextW(psnap, &pe));
            }
            CloseHandle(psnap);
        }
        return fallback;
    }

    void apply_vr_app_audio_mute_locked() const {
        const auto rootPids = resolve_active_vr_scene_root_pids();
        if (rootPids.empty()) return;
        const auto treePids = collect_process_tree_pids(rootPids);
        if (treePids.empty()) return;

        ScopedComInit com;
        IMMDeviceEnumerator* en = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en))) || !en) {
            return;
        }
        IMMDeviceCollection* col = nullptr;
        if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) && col) {
            UINT devCount = 0;
            col->GetCount(&devCount);
            for (UINT i = 0; i < devCount; ++i) {
                IMMDevice* dev = nullptr;
                if (FAILED(col->Item(i, &dev)) || !dev) continue;
                IAudioSessionManager2* mgr = nullptr;
                if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                            reinterpret_cast<void**>(&mgr))) && mgr) {
                    IAudioSessionEnumerator* se = nullptr;
                    if (SUCCEEDED(mgr->GetSessionEnumerator(&se)) && se) {
                        int sc = 0;
                        se->GetCount(&sc);
                        for (int j = 0; j < sc; ++j) {
                            IAudioSessionControl* ctrl = nullptr;
                            if (FAILED(se->GetSession(j, &ctrl)) || !ctrl) continue;
                            AudioSessionState st = AudioSessionStateInactive;
                            ctrl->GetState(&st);
                            if (st != AudioSessionStateExpired) {
                                IAudioSessionControl2* ctrl2 = nullptr;
                                if (SUCCEEDED(ctrl->QueryInterface(__uuidof(IAudioSessionControl2),
                                                                   reinterpret_cast<void**>(&ctrl2))) && ctrl2) {
                                    DWORD pid = 0u;
                                    if (SUCCEEDED(ctrl2->GetProcessId(&pid)) && treePids.count(pid) > 0) {
                                        ISimpleAudioVolume* vol = nullptr;
                                        if (SUCCEEDED(ctrl->QueryInterface(__uuidof(ISimpleAudioVolume),
                                                                           reinterpret_cast<void**>(&vol))) && vol) {
                                            BOOL wasMuted = FALSE;
                                            if (SUCCEEDED(vol->GetMute(&wasMuted)) && !wasMuted) {
                                                if (SUCCEEDED(vol->SetMute(TRUE, nullptr))) {
                                                    m_mutedVrAudioPids.insert(pid);
                                                }
                                            }
                                            vol->Release();
                                        }
                                    }
                                    ctrl2->Release();
                                }
                            }
                            ctrl->Release();
                        }
                        se->Release();
                    }
                    mgr->Release();
                }
                dev->Release();
            }
            col->Release();
        }
        en->Release();
    }

    void restore_vr_app_audio_mute_locked() const {
        if (m_mutedVrAudioPids.empty()) return;
        ScopedComInit com;
        IMMDeviceEnumerator* en = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en))) || !en) {
            m_mutedVrAudioPids.clear();
            return;
        }
        IMMDeviceCollection* col = nullptr;
        if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) && col) {
            UINT devCount = 0;
            col->GetCount(&devCount);
            for (UINT i = 0; i < devCount; ++i) {
                IMMDevice* dev = nullptr;
                if (FAILED(col->Item(i, &dev)) || !dev) continue;
                IAudioSessionManager2* mgr = nullptr;
                if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                            reinterpret_cast<void**>(&mgr))) && mgr) {
                    IAudioSessionEnumerator* se = nullptr;
                    if (SUCCEEDED(mgr->GetSessionEnumerator(&se)) && se) {
                        int sc = 0;
                        se->GetCount(&sc);
                        for (int j = 0; j < sc; ++j) {
                            IAudioSessionControl* ctrl = nullptr;
                            if (FAILED(se->GetSession(j, &ctrl)) || !ctrl) continue;
                            IAudioSessionControl2* ctrl2 = nullptr;
                            if (SUCCEEDED(ctrl->QueryInterface(__uuidof(IAudioSessionControl2),
                                                               reinterpret_cast<void**>(&ctrl2))) && ctrl2) {
                                DWORD pid = 0u;
                                if (SUCCEEDED(ctrl2->GetProcessId(&pid)) && m_mutedVrAudioPids.count(pid) > 0) {
                                    ISimpleAudioVolume* vol = nullptr;
                                    if (SUCCEEDED(ctrl->QueryInterface(__uuidof(ISimpleAudioVolume),
                                                                       reinterpret_cast<void**>(&vol))) && vol) {
                                        vol->SetMute(FALSE, nullptr);
                                        vol->Release();
                                    }
                                }
                                ctrl2->Release();
                            }
                            ctrl->Release();
                        }
                        se->Release();
                    }
                    mgr->Release();
                }
                dev->Release();
            }
            col->Release();
        }
        en->Release();
        m_mutedVrAudioPids.clear();
    }

    HWND find_active_vr_app_hwnd() const {
        std::vector<DWORD> pids = resolve_active_vr_scene_root_pids();
        if (pids.empty()) return nullptr;

        struct EnumCtx {
            const std::vector<DWORD>* pids;
            HWND bestHwnd = nullptr;
            LONG bestArea = -1;
        } ctx{ &pids, nullptr, -1 };

        EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<EnumCtx*>(lp);
            DWORD pid = 0u;
            GetWindowThreadProcessId(hwnd, &pid);
            if (std::find(c->pids->begin(), c->pids->end(), pid) == c->pids->end()) return TRUE;
            if (!IsWindowVisible(hwnd)) return TRUE;
            if (GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;
            RECT rc{};
            if (!GetWindowRect(hwnd, &rc)) return TRUE;
            const LONG w = std::max<LONG>(0, rc.right - rc.left);
            const LONG h = std::max<LONG>(0, rc.bottom - rc.top);
            const LONG area = (IsIconic(hwnd) ? 1 : (w * h));
            if (area > c->bestArea) {
                c->bestArea = area;
                c->bestHwnd = hwnd;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));
        return ctx.bestHwnd;
    }

    bool inject_vr_app_key(uint16_t vk, bool down, bool isExt) const {
        HWND target = find_active_vr_app_hwnd();
        if (!target) return false;
        if (IsIconic(target)) {
            ShowWindow(target, SW_SHOWNOACTIVATE);
        }
        if (GetForegroundWindow() != target) {
            SetForegroundWindow(target);
        }
        INPUT inp{};
        inp.type = INPUT_KEYBOARD;
        inp.ki.wVk = vk;
        inp.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
        inp.ki.dwFlags = (down ? 0u : KEYEVENTF_KEYUP) | (isExt ? KEYEVENTF_EXTENDEDKEY : 0u);
        return SendInput(1, &inp, sizeof(INPUT)) == 1u;
    }

    bool inject_vr_app_key_combo(uint16_t vk, bool ctrl, bool shift, bool alt, bool isExt = false) const {
        HWND target = find_active_vr_app_hwnd();
        if (!target) return false;
        if (IsIconic(target)) {
            ShowWindow(target, SW_SHOWNOACTIVATE);
        }
        if (GetForegroundWindow() != target) {
            SetForegroundWindow(target);
        }
        std::vector<INPUT> inputs;
        inputs.reserve(8u);
        auto pushKey = [&](WORD k, bool up, bool ext) {
            INPUT inp{};
            inp.type = INPUT_KEYBOARD;
            inp.ki.wVk = k;
            inp.ki.wScan = static_cast<WORD>(MapVirtualKeyW(k, MAPVK_VK_TO_VSC));
            inp.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0u) | (ext ? KEYEVENTF_EXTENDEDKEY : 0u);
            inputs.push_back(inp);
        };
        if (ctrl) pushKey(VK_CONTROL, false, false);
        if (shift) pushKey(VK_SHIFT, false, false);
        if (alt) pushKey(VK_MENU, false, false);
        pushKey(vk, false, isExt);
        pushKey(vk, true, isExt);
        if (alt) pushKey(VK_MENU, true, false);
        if (shift) pushKey(VK_SHIFT, true, false);
        if (ctrl) pushKey(VK_CONTROL, true, false);
        return SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT)) ==
               static_cast<UINT>(inputs.size());
    }

    void stop_session_locked(bool fullTeardown) {
        if (fullTeardown) {
            if (m_shmWriter.is_open()) {
                m_state.sessionFlags.hmdConnected = 0u;
                m_shmWriter.write_state(m_state);
                m_shmWriter.close();
            }
            m_ipcServer.stop();
        }
        m_runtimeCfg.vrTextMode = false;
        m_remoteCtrlDown = false;
        m_remoteLShiftDown = false;
        m_remoteRShiftDown = false;
        m_remoteAltDown = false;
        m_hasRawCtrl[0] = false;
        m_hasRawCtrl[1] = false;
        m_gamepadGripApplied[0] = false;
        m_gamepadGripApplied[1] = false;
        m_gamepadTrigApplied[0] = false;
        m_gamepadTrigApplied[1] = false;
        m_gamepadAppliedBtns[0] = 0u;
        m_gamepadAppliedBtns[1] = 0u;
        m_sessionActive = false;
    }

    float effective_posture_delta_y_locked() const noexcept {
        const float effHmdY = std::max(0.55f, m_rawHmdY + m_wasd.posture_offset_m());
        return effHmdY - m_rawHmdY;
    }

    void apply_posture_offset_to_pose_locked() noexcept {
        const float effHmdY = std::max(0.55f, m_rawHmdY + m_wasd.posture_offset_m());
        const float dy = effHmdY - m_rawHmdY;
        m_state.hmdPose[1] = effHmdY;
        for (int i = 0; i < 2; ++i) {
            if (m_hasRawCtrl[i]) {
                m_state.controllers[i].aimPose[1] = std::max(0.04f, m_rawCtrlAimY[i] + dy);
                m_state.controllers[i].gripPose[1] = std::max(0.04f, m_rawCtrlGripY[i] + dy);
            }
        }
    }

    mutable std::mutex m_mtx;
    std::string m_exeDir;
    bool m_experimentalEnabled = false;
    bool m_driverAutoRegistered = false;
    bool m_sessionActive = false;
    uint64_t m_sessionGen = 0ULL;
    VrRuntimeConfig m_runtimeCfg{};
    bool m_vrFocused = true;
    bool m_micMuted = false;
    bool m_remoteCtrlDown = false;
    bool m_remoteLShiftDown = false;
    bool m_remoteRShiftDown = false;
    bool m_remoteAltDown = false;
    float m_rawHmdY = 1.55f;
    float m_rawCtrlAimY[2] = { 1.15f, 1.15f };
    float m_rawCtrlGripY[2] = { 1.15f, 1.15f };
    bool m_hasRawCtrl[2] = { false, false };
    bool m_gamepadGripApplied[2] = { false, false };
    bool m_gamepadTrigApplied[2] = { false, false };
    uint32_t m_gamepadAppliedBtns[2] = { 0u, 0u };
    uint64_t m_vrKeyEventCount = 0ULL;
    uint16_t m_lastVrKeyVk = 0u;
    std::function<void(bool)> m_micMuteSink;
    VrWasdController m_wasd;
    VrStateSlot m_state = vr_make_default_state_slot();
    VrShmWriter m_shmWriter;
    VrIpcServer m_ipcServer;

    std::mutex m_kbHookMtx;
    std::thread m_kbHookThread;
    std::atomic<bool> m_kbHookStop{ false };
    std::atomic<DWORD> m_kbHookThreadId{ 0u };
    HANDLE m_kbHookReadyEvent = nullptr;

    std::mutex m_presentMtx;
    std::condition_variable m_presentCv;
    uint64_t m_presentSeq = 0;
    VrIpcPresentPayload m_latestPresent{};
    std::atomic<int64_t> m_lastPresentSteadyMs{ 0 };

    mutable std::mutex m_vrAppCacheMtx;
    mutable int64_t m_vrAppCacheMs = 0;
    mutable std::string m_vrAppCacheName;

    void pack_ctrl_mode_into_state_locked() noexcept {
        m_state.reserved0 = (m_state.reserved0 & ~kVrSlotCtrlModeMask) |
            (static_cast<uint32_t>(m_runtimeCfg.virtualCtrlMode) & kVrSlotCtrlModeMask);
    }

    bool effective_is_generic_profile_locked() const noexcept {
        switch (m_runtimeCfg.inputProfile) {
        case VrInputProfile::VrChat:
            return false;
        case VrInputProfile::Generic:
            return true;
        case VrInputProfile::Auto:
        default:
            return m_detectedAppKnown.load(std::memory_order_acquire) &&
                   !m_detectedAppIsVrChat.load(std::memory_order_acquire);
        }
    }

    bool effective_right_turn_uses_stick_locked() const noexcept {
        switch (m_runtimeCfg.rightTurnMode) {
        case VrRightTurnMode::RightStickX:
            return true;
        case VrRightTurnMode::HmdYaw:
            return false;
        case VrRightTurnMode::FollowProfile:
        default:
            return effective_is_generic_profile_locked();
        }
    }

    void sync_wasd_profile_locked() noexcept {
        const float prevPosture = m_wasd.posture_offset_m();
        m_wasd.set_generic_profile(effective_is_generic_profile_locked());
        if (std::fabs(m_wasd.posture_offset_m() - prevPosture) > 1e-4f) {
            apply_posture_offset_to_pose_locked();
        }
    }

    void sync_optics_into_state_locked(VrShmOpticsSnapshot& outSnap) noexcept {
        m_runtimeCfg.optics = vr_sanitize_optics(m_runtimeCfg.optics);
        uint32_t eyeW = 0u;
        uint32_t eyeH = 0u;
        vr_compute_optics_eye_resolution(m_runtimeCfg.qualityTier, m_runtimeCfg.optics, eyeW, eyeH);
        m_state.sessionFlags.eyeWidth = eyeW;
        m_state.sessionFlags.eyeHeight = eyeH;

        const VrProjectionResult proj = vr_compute_projection_from_optics(m_runtimeCfg.optics, m_runtimeCfg.qualityTier);
        const float projH = 0.5f * (proj.leftEye[1] - proj.leftEye[0]);
        const float projU = proj.leftEye[3];
        const float projD = -proj.leftEye[2];
        const float ipd = proj.ipdMeters;
        const bool shouldPublish = m_runtimeCfg.optics.valid ||
            (std::fabs(m_runtimeCfg.optics.hudFitScale - 1.0f) > 1e-3f) ||
            (m_opticsGen > 0u);
        if (shouldPublish) {
            const bool changed = (m_opticsGen == 0u) ||
                (std::fabs(projH - m_lastOpticsSnap.projTanHalfH) > 1e-4f) ||
                (std::fabs(projU - m_lastOpticsSnap.projTanUp) > 1e-4f) ||
                (std::fabs(projD - m_lastOpticsSnap.projTanDown) > 1e-4f) ||
                (std::fabs(ipd - m_lastOpticsSnap.ipdMeters) > 1e-4f);
            if (changed) {
                ++m_opticsGen;
            }
            outSnap.opticsGen = m_opticsGen;
            outSnap.projTanHalfH = projH;
            outSnap.projTanUp = projU;
            outSnap.projTanDown = projD;
            outSnap.ipdMeters = ipd;
            m_lastOpticsSnap = outSnap;
        } else {
            outSnap = VrShmOpticsSnapshot{};
        }
    }

    mutable std::mutex m_appAudioMtx;
    mutable bool m_appAudioMuted = false;
    mutable std::unordered_set<DWORD> m_mutedVrAudioPids;
    mutable std::atomic<bool> m_detectedAppKnown{ false };
    mutable std::atomic<bool> m_detectedAppIsVrChat{ false };
    uint32_t m_opticsGen = 0u;
    VrShmOpticsSnapshot m_lastOpticsSnap{};
};

} // namespace desk2xr
