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

#include <windows.h>
#include <sddl.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <winrt/base.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace desk2xr {

inline constexpr const wchar_t* SYS_SVC_NAME        = L"Desk2XRHostService";
inline constexpr const wchar_t* SYS_SVC_DISPLAY     = L"Desk2XR Host System Bridge";
inline constexpr const wchar_t* SYS_PIPE_NAME       = L"\\\\.\\pipe\\Desk2XRSysBridge";
inline constexpr const wchar_t* SYS_SHM_LOCAL_NAME  = L"Local\\Desk2XRSysDesktopShm";
inline constexpr const wchar_t* SYS_SHM_GLOBAL_NAME = L"Global\\Desk2XRSysDesktopShm";
inline constexpr const wchar_t* SYS_STOP_EVENT_NAME = L"Global\\Desk2XRSysAgentStop";

inline constexpr uint32_t SYS_SHM_MAGIC   = 0x52583244u; // "D2XR"
inline constexpr uint32_t SYS_INPUT_MAGIC = 0x504E4953u; // "SINP"
inline constexpr size_t   SYS_MAX_FRAME_W = 3840;
inline constexpr size_t   SYS_MAX_FRAME_H = 2160;
inline constexpr size_t   SYS_MAX_FRAME_BYTES = SYS_MAX_FRAME_W * SYS_MAX_FRAME_H * 4ull;

#pragma pack(push, 8)
struct SysDesktopShmHeader {
    uint32_t magic;
    uint32_t version;
    std::atomic<uint32_t> agentAliveTick;
    std::atomic<uint32_t> secureDesktopActive;
    std::atomic<uint64_t> frameSeq;
    int32_t capLeft;
    int32_t capTop;
    int32_t capWidth;
    int32_t capHeight;
    uint32_t strideBytes;
    uint8_t reserved[256 - 48];
};

struct SysInputMsg {
    uint32_t magic;
    uint32_t cmd; // 1 = SendInput batch, 2 = SetForegroundWindow
    uint64_t hwndVal;
    uint32_t count;
    uint32_t reserved;
    INPUT inputs[8];
};
#pragma pack(pop)

static_assert(sizeof(SysDesktopShmHeader) == 256, "SysDesktopShmHeader must be 256 bytes");

struct ScopedSddlSecurity {
    SECURITY_ATTRIBUTES sa{};
    PSECURITY_DESCRIPTOR sd = nullptr;
    bool valid = false;

    explicit ScopedSddlSecurity(const wchar_t* sddl = L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;IU)") {
        if (ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr)) {
            sa.nLength = sizeof(sa);
            sa.lpSecurityDescriptor = sd;
            sa.bInheritHandle = FALSE;
            valid = true;
        }
    }
    ~ScopedSddlSecurity() {
        if (sd) LocalFree(sd);
    }
    ScopedSddlSecurity(const ScopedSddlSecurity&) = delete;
    ScopedSddlSecurity& operator=(const ScopedSddlSecurity&) = delete;
};

inline bool letterbox_bgra_frame(
    const uint8_t* src, int srcW, int srcH, int srcStride,
    uint8_t* dst, int dstW, int dstH, RECT& outViewport
) {
    if (!src || !dst || srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0 || srcStride < srcW * 4) {
        return false;
    }
    if (srcW == dstW && srcH == dstH) {
        outViewport = { 0, 0, dstW, dstH };
        if (srcStride == dstW * 4) {
            std::memcpy(dst, src, static_cast<size_t>(dstW) * static_cast<size_t>(dstH) * 4ull);
        } else {
            for (int y = 0; y < dstH; ++y) {
                std::memcpy(dst + static_cast<size_t>(y) * dstW * 4,
                            src + static_cast<size_t>(y) * srcStride,
                            static_cast<size_t>(dstW) * 4);
            }
        }
        return true;
    }

    const size_t totalPx = static_cast<size_t>(dstW) * static_cast<size_t>(dstH);
    uint32_t* dst32 = reinterpret_cast<uint32_t*>(dst);
    std::fill(dst32, dst32 + totalPx, 0xFF000000u);

    double scale = std::min(
        static_cast<double>(dstW) / static_cast<double>(srcW),
        static_cast<double>(dstH) / static_cast<double>(srcH)
    );
    int vpW = std::clamp(static_cast<int>(srcW * scale + 0.5), 1, dstW);
    int vpH = std::clamp(static_cast<int>(srcH * scale + 0.5), 1, dstH);
    int vpX = (dstW - vpW) / 2;
    int vpY = (dstH - vpH) / 2;
    outViewport = { vpX, vpY, vpX + vpW, vpY + vpH };

    std::vector<int> xMap(static_cast<size_t>(vpW));
    for (int dx = 0; dx < vpW; ++dx) {
        int sx = static_cast<int>((static_cast<int64_t>(dx) * srcW) / vpW);
        xMap[static_cast<size_t>(dx)] = std::clamp(sx, 0, srcW - 1);
    }

    for (int dy = 0; dy < vpH; ++dy) {
        int sy = std::clamp(static_cast<int>((static_cast<int64_t>(dy) * srcH) / vpH), 0, srcH - 1);
        const uint32_t* sRow = reinterpret_cast<const uint32_t*>(src + static_cast<size_t>(sy) * srcStride);
        uint32_t* dRow = dst32 + static_cast<size_t>(vpY + dy) * dstW + vpX;
        for (int dx = 0; dx < vpW; ++dx) {
            dRow[dx] = sRow[xMap[static_cast<size_t>(dx)]];
        }
    }
    return true;
}

inline void map_norm_through_letterbox_to_rect(
    float normX, float normY, int streamW, int streamH,
    const RECT& viewport, const RECT& capRect,
    float& outCapNormX, float& outCapNormY
) {
    float cx = std::clamp(normX, 0.0f, 1.0f);
    float cy = std::clamp(normY, 0.0f, 1.0f);
    int vpW = viewport.right - viewport.left;
    int vpH = viewport.bottom - viewport.top;
    if (streamW <= 0 || streamH <= 0 || vpW <= 0 || vpH <= 0 ||
        capRect.right <= capRect.left || capRect.bottom <= capRect.top) {
        outCapNormX = cx;
        outCapNormY = cy;
        return;
    }
    float px = cx * static_cast<float>(streamW);
    float py = cy * static_cast<float>(streamH);
    outCapNormX = std::clamp((px - static_cast<float>(viewport.left)) / static_cast<float>(vpW), 0.0f, 1.0f);
    outCapNormY = std::clamp((py - static_cast<float>(viewport.top)) / static_cast<float>(vpH), 0.0f, 1.0f);
}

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

inline bool ensure_vdd_extra_resolutions_xml(bool reloadPipeIfChanged, int customW = 0, int customH = 0, int customHz = 0) {
    const wchar_t* xmlPath = L"C:\\VirtualDisplayDriver\\vdd_settings.xml";
    FILE* f = _wfopen(xmlPath, L"rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    if (sz <= 0 || sz > 2 * 1024 * 1024) {
        std::fclose(f);
        return false;
    }
    std::fseek(f, 0, SEEK_SET);
    std::string xml(static_cast<size_t>(sz), '\0');
    size_t readN = std::fread(xml.data(), 1, static_cast<size_t>(sz), f);
    std::fclose(f);
    xml.resize(readN);

    if (xml.find("<global>") == std::string::npos || xml.find("</global>") == std::string::npos ||
        xml.find("<resolutions>") == std::string::npos || xml.find("</resolutions>") == std::string::npos) {
        return false;
    }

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
        // Extra ratios for dynamic window aspect adaptation (3:2 & 1:1)
        { 2880, 1920, 60 },
        { 1600, 1600, 72 },
    };

    const int landW = std::max(customW, customH);
    const int landH = std::min(customW, customH);

    const char* kMarker = "<!-- desk2xr-vdd-modes-v3 -->";
    std::string customNeedle;
    bool needCustom = false;
    if (landW >= 640 && landH >= 480) {
        customNeedle = "<width>" + std::to_string(landW) + "</width><height>" + std::to_string(landH) + "</height>";
        bool inBase = false;
        for (const auto& r : kBaseResolutions) {
            if (r.w == landW && r.h == landH) {
                inBase = true;
                break;
            }
        }
        if (!inBase && xml.find(customNeedle) == std::string::npos) {
            needCustom = true;
        }
    }

    const bool hasGlobalRates =
        xml.find("<g_refresh_rate>60</g_refresh_rate>") != std::string::npos &&
        xml.find("<g_refresh_rate>72</g_refresh_rate>") != std::string::npos &&
        xml.find("<g_refresh_rate>90</g_refresh_rate>") != std::string::npos &&
        xml.find("<g_refresh_rate>120</g_refresh_rate>") == std::string::npos &&
        xml.find("<g_refresh_rate>144</g_refresh_rate>") == std::string::npos &&
        xml.find("<g_refresh_rate>165</g_refresh_rate>") == std::string::npos &&
        xml.find("<g_refresh_rate>240</g_refresh_rate>") == std::string::npos;

    if (hasGlobalRates && xml.find(kMarker) != std::string::npos && !needCustom) {
        return true;
    }

    // Rewrite <global>...</global> with 3 refresh rates (60, 72, 90)
    // so 18 base resolutions generate 54 modes (< 64 IddCx mode buffer limit).
    size_t gOpen = xml.find("<global>");
    size_t gClose = xml.find("</global>", gOpen);
    if (gOpen == std::string::npos || gClose == std::string::npos) return false;
    std::string newGlobal =
        "<global>\r\n"
        "        <g_refresh_rate>60</g_refresh_rate>\r\n"
        "        <g_refresh_rate>72</g_refresh_rate>\r\n"
        "        <g_refresh_rate>90</g_refresh_rate>\r\n"
        "    </global>";
    xml.replace(gOpen, (gClose + std::strlen("</global>")) - gOpen, newGlobal);

    // Rewrite <resolutions>...</resolutions> with up to 19 curated resolutions (max 57 modes total)
    size_t rOpen = xml.find("<resolutions>");
    size_t rClose = xml.find("</resolutions>", rOpen);
    if (rOpen == std::string::npos || rClose == std::string::npos) return false;
    std::string newRes = "<resolutions>\r\n        " + std::string(kMarker) + "\r\n";
    for (const auto& er : kBaseResolutions) {
        newRes += "        <resolution><width>" + std::to_string(er.w) +
                  "</width><height>" + std::to_string(er.h) +
                  "</height><refresh_rate>" + std::to_string(er.hz) +
                  "</refresh_rate></resolution>\r\n";
    }
    if (landW >= 640 && landH >= 480) {
        bool inBase = false;
        for (const auto& r : kBaseResolutions) {
            if (r.w == landW && r.h == landH) {
                inBase = true;
                break;
            }
        }
        if (!inBase) {
            int safeHz = (customHz >= 30 && customHz <= 240) ? customHz : 72;
            newRes += "        <resolution><width>" + std::to_string(landW) +
                      "</width><height>" + std::to_string(landH) +
                      "</height><refresh_rate>" + std::to_string(safeHz) +
                      "</refresh_rate></resolution>\r\n";
        }
    }
    newRes += "    </resolutions>";
    xml.replace(rOpen, (rClose + std::strlen("</resolutions>")) - rOpen, newRes);

    FILE* fw = _wfopen(xmlPath, L"wb");
    if (!fw) return false;
    size_t written = std::fwrite(xml.data(), 1, xml.size(), fw);
    std::fclose(fw);
    if (written != xml.size()) return false;

    if (reloadPipeIfChanged && WaitNamedPipeW(L"\\\\.\\pipe\\MTTVirtualDisplayPipe", 500)) {
        HANDLE hPipe = CreateFileW(L"\\\\.\\pipe\\MTTVirtualDisplayPipe", GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hPipe != INVALID_HANDLE_VALUE) {
            const wchar_t* cmd = L"RELOAD_DRIVER";
            DWORD bw = 0;
            WriteFile(hPipe, cmd, static_cast<DWORD>((std::wcslen(cmd) + 1) * sizeof(wchar_t)), &bw, nullptr);
            FlushFileBuffers(hPipe);
            CloseHandle(hPipe);
            Sleep(3000);
            for (int i = 0; i < 20; ++i) {
                if (WaitNamedPipeW(L"\\\\.\\pipe\\MTTVirtualDisplayPipe", 200) && has_vdd_target_available_ccd()) {
                    Sleep(250);
                    break;
                }
                Sleep(300);
            }
        }
    }
    return true;
}

inline bool is_hwnd_elevated(HWND hw) {
    if (!hw || !IsWindow(hw)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(hw, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) return false;
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) {
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    HANDLE hTok = nullptr;
    bool elevated = false;
    if (OpenProcessToken(hProc, TOKEN_QUERY, &hTok)) {
        TOKEN_ELEVATION te{};
        DWORD cb = 0;
        if (GetTokenInformation(hTok, TokenElevation, &te, sizeof(te), &cb)) {
            elevated = (te.TokenIsElevated != 0);
        }
        CloseHandle(hTok);
    } else if (GetLastError() == ERROR_ACCESS_DENIED) {
        elevated = true;
    }
    CloseHandle(hProc);
    return elevated;
}

class SysBridgeClient {
public:
    static SysBridgeClient& instance() {
        static SysBridgeClient inst;
        return inst;
    }

    ~SysBridgeClient() {
        close_all();
    }

    bool is_available() {
        std::lock_guard<std::mutex> lk(m_mtx);
        ensure_connected_locked();
        return m_shmHdr != nullptr && m_pipe != INVALID_HANDLE_VALUE;
    }

    bool is_secure_desktop_active() {
        std::lock_guard<std::mutex> lk(m_mtx);
        ensure_shm_locked();
        if (m_shmHdr && m_shmHdr->magic == SYS_SHM_MAGIC) {
            return m_shmHdr->secureDesktopActive.load(std::memory_order_acquire) != 0;
        }
        return false;
    }

    bool is_point_or_fg_elevated(int px, int py) {
        if (is_secure_desktop_active()) return true;
        HWND fg = GetForegroundWindow();
        if (is_hwnd_elevated(fg)) return true;
        POINT pt{ px, py };
        HWND atPt = WindowFromPoint(pt);
        if (atPt) {
            HWND root = GetAncestor(atPt, GA_ROOT);
            if (is_hwnd_elevated(root ? root : atPt)) return true;
        }
        return false;
    }

    bool send_inputs(const INPUT* inps, uint32_t count) {
        if (!inps || count == 0) return false;
        std::lock_guard<std::mutex> lk(m_mtx);
        uint32_t offset = 0;
        while (offset < count) {
            uint32_t batch = std::min<uint32_t>(8u, count - offset);
            SysInputMsg msg{};
            msg.magic = SYS_INPUT_MAGIC;
            msg.cmd = 1;
            msg.count = batch;
            for (uint32_t i = 0; i < batch; ++i) {
                msg.inputs[i] = inps[offset + i];
            }
            if (!transact_msg_locked(msg)) return false;
            offset += batch;
        }
        return true;
    }

    bool focus_window(HWND hw) {
        if (!hw) return false;
        std::lock_guard<std::mutex> lk(m_mtx);
        SysInputMsg msg{};
        msg.magic = SYS_INPUT_MAGIC;
        msg.cmd = 2;
        msg.hwndVal = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hw));
        return transact_msg_locked(msg);
    }

    bool copy_secure_letterboxed(
        int dstW, int dstH,
        std::vector<uint8_t>& outBgra,
        uint64_t& outSeq,
        RECT& outViewport,
        RECT& outCapRect
    ) {
        std::lock_guard<std::mutex> lk(m_mtx);
        ensure_shm_locked();
        if (!m_shmHdr || m_shmHdr->magic != SYS_SHM_MAGIC) return false;
        if (m_shmHdr->secureDesktopActive.load(std::memory_order_acquire) == 0) return false;

        const uint8_t* shmPixels = reinterpret_cast<const uint8_t*>(m_shmHdr) + sizeof(SysDesktopShmHeader);
        for (int attempt = 0; attempt < 4; ++attempt) {
            uint64_t seq1 = m_shmHdr->frameSeq.load(std::memory_order_acquire);
            if ((seq1 & 1ULL) != 0 || seq1 == 0) {
                std::this_thread::yield();
                continue;
            }
            int cw = m_shmHdr->capWidth;
            int ch = m_shmHdr->capHeight;
            int cl = m_shmHdr->capLeft;
            int ct = m_shmHdr->capTop;
            uint32_t stride = m_shmHdr->strideBytes;
            if (cw <= 0 || ch <= 0 || cw > static_cast<int>(SYS_MAX_FRAME_W) ||
                ch > static_cast<int>(SYS_MAX_FRAME_H) || stride < static_cast<uint32_t>(cw) * 4u) {
                return false;
            }
            size_t copyBytes = static_cast<size_t>(stride) * static_cast<size_t>(ch);
            if (copyBytes > SYS_MAX_FRAME_BYTES) return false;

            m_scratchSrc.resize(copyBytes);
            std::memcpy(m_scratchSrc.data(), shmPixels, copyBytes);
            std::atomic_thread_fence(std::memory_order_acquire);
            uint64_t seq2 = m_shmHdr->frameSeq.load(std::memory_order_acquire);
            if (seq1 != seq2) continue;

            outBgra.resize(static_cast<size_t>(dstW) * static_cast<size_t>(dstH) * 4ull);
            if (!letterbox_bgra_frame(m_scratchSrc.data(), cw, ch, static_cast<int>(stride),
                                      outBgra.data(), dstW, dstH, outViewport)) {
                return false;
            }
            outSeq = seq1;
            outCapRect = { cl, ct, cl + cw, ct + ch };
            return true;
        }
        return false;
    }

private:
    SysBridgeClient() = default;

    static int64_t now_ms() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()
        ).count();
    }

    void ensure_shm_locked() {
        if (m_shmHdr) return;
        int64_t now = now_ms();
        if (now - m_lastShmTryMs < 1500) return;
        m_lastShmTryMs = now;

        HANDLE hMap = OpenFileMappingW(FILE_MAP_READ, FALSE, SYS_SHM_LOCAL_NAME);
        if (!hMap) hMap = OpenFileMappingW(FILE_MAP_READ, FALSE, SYS_SHM_GLOBAL_NAME);
        if (!hMap) return;
        void* view = MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, sizeof(SysDesktopShmHeader) + SYS_MAX_FRAME_BYTES);
        if (!view) {
            CloseHandle(hMap);
            return;
        }
        m_hMap = hMap;
        m_shmHdr = reinterpret_cast<const SysDesktopShmHeader*>(view);
    }

    void ensure_pipe_locked() {
        if (m_pipe != INVALID_HANDLE_VALUE) return;
        int64_t now = now_ms();
        if (now - m_lastPipeTryMs < 1500) return;
        m_lastPipeTryMs = now;

        HANDLE h = CreateFileW(SYS_PIPE_NAME, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        DWORD mode = PIPE_READMODE_MESSAGE;
        SetNamedPipeHandleState(h, &mode, nullptr, nullptr);
        m_pipe = h;
    }

    void ensure_connected_locked() {
        ensure_shm_locked();
        ensure_pipe_locked();
    }

    bool transact_msg_locked(const SysInputMsg& msg) {
        ensure_pipe_locked();
        if (m_pipe == INVALID_HANDLE_VALUE) return false;
        DWORD bw = 0;
        DWORD br = 0;
        uint8_t ack = 0;
        if (!WriteFile(m_pipe, &msg, sizeof(msg), &bw, nullptr) || bw != sizeof(msg) ||
            !ReadFile(m_pipe, &ack, 1, &br, nullptr) || br != 1) {
            CloseHandle(m_pipe);
            m_pipe = INVALID_HANDLE_VALUE;
            m_lastPipeTryMs = 0;
            ensure_pipe_locked();
            if (m_pipe == INVALID_HANDLE_VALUE) return false;
            if (!WriteFile(m_pipe, &msg, sizeof(msg), &bw, nullptr) || bw != sizeof(msg) ||
                !ReadFile(m_pipe, &ack, 1, &br, nullptr) || br != 1) {
                CloseHandle(m_pipe);
                m_pipe = INVALID_HANDLE_VALUE;
                return false;
            }
        }
        return ack == 1;
    }

    void close_all() {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_pipe != INVALID_HANDLE_VALUE) {
            CloseHandle(m_pipe);
            m_pipe = INVALID_HANDLE_VALUE;
        }
        if (m_shmHdr) {
            UnmapViewOfFile(m_shmHdr);
            m_shmHdr = nullptr;
        }
        if (m_hMap) {
            CloseHandle(m_hMap);
            m_hMap = nullptr;
        }
    }

    std::mutex m_mtx;
    HANDLE m_hMap = nullptr;
    const SysDesktopShmHeader* m_shmHdr = nullptr;
    HANDLE m_pipe = INVALID_HANDLE_VALUE;
    int64_t m_lastShmTryMs = -2000;
    int64_t m_lastPipeTryMs = -2000;
    std::vector<uint8_t> m_scratchSrc;
};

namespace detail {

inline bool attach_thread_to_input_desktop() {
    HDESK hd = OpenInputDesktop(0, FALSE, GENERIC_ALL);
    if (!hd) return false;
    BOOL ok = SetThreadDesktop(hd);
    CloseDesktop(hd);
    return ok != FALSE;
}

class WinlogonCapturer {
public:
    ~WinlogonCapturer() { reset(); }

    void reset() {
        m_dup = nullptr;
        m_staging = nullptr;
        m_context = nullptr;
        m_device = nullptr;
        m_dupW = 0;
        m_dupH = 0;
        if (m_dibBmp) { DeleteObject(m_dibBmp); m_dibBmp = nullptr; }
        if (m_memDc) { DeleteDC(m_memDc); m_memDc = nullptr; }
        m_dibBits = nullptr;
        m_dibW = 0;
        m_dibH = 0;
    }

    bool capture_primary_bgra(std::vector<uint8_t>& outPixels, int& outW, int& outH) {
        if (capture_dxgi(outPixels, outW, outH)) {
            return true;
        }
        return capture_gdi(outPixels, outW, outH);
    }

private:
    bool ensure_dxgi() {
        if (m_dup) return true;
        winrt::com_ptr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.put())))) return false;

        for (UINT ai = 0; ; ++ai) {
            winrt::com_ptr<IDXGIAdapter1> adapter;
            if (factory->EnumAdapters1(ai, adapter.put()) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 ad{};
            if (FAILED(adapter->GetDesc1(&ad)) || (ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;

            for (UINT oi = 0; ; ++oi) {
                winrt::com_ptr<IDXGIOutput> output;
                if (adapter->EnumOutputs(oi, output.put()) == DXGI_ERROR_NOT_FOUND) break;
                DXGI_OUTPUT_DESC od{};
                if (FAILED(output->GetDesc(&od)) || !od.AttachedToDesktop) continue;
                if (od.DesktopCoordinates.left != 0 || od.DesktopCoordinates.top != 0) continue;

                D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
                D3D_FEATURE_LEVEL fl{};
                winrt::com_ptr<ID3D11Device> dev;
                winrt::com_ptr<ID3D11DeviceContext> ctx;
                if (FAILED(D3D11CreateDevice(adapter.get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                             D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, ARRAYSIZE(levels),
                                             D3D11_SDK_VERSION, dev.put(), &fl, ctx.put()))) {
                    continue;
                }
                winrt::com_ptr<IDXGIOutput1> out1;
                if (FAILED(output->QueryInterface(IID_PPV_ARGS(out1.put())))) continue;
                winrt::com_ptr<IDXGIOutputDuplication> dup;
                if (FAILED(out1->DuplicateOutput(dev.get(), dup.put()))) continue;

                m_device = dev;
                m_context = ctx;
                m_dup = dup;
                m_dupW = std::clamp<int>(od.DesktopCoordinates.right - od.DesktopCoordinates.left, 1, static_cast<int>(SYS_MAX_FRAME_W));
                m_dupH = std::clamp<int>(od.DesktopCoordinates.bottom - od.DesktopCoordinates.top, 1, static_cast<int>(SYS_MAX_FRAME_H));

                D3D11_TEXTURE2D_DESC td{};
                td.Width = static_cast<UINT>(m_dupW);
                td.Height = static_cast<UINT>(m_dupH);
                td.MipLevels = 1;
                td.ArraySize = 1;
                td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_STAGING;
                td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_staging.put()))) {
                    reset();
                    return false;
                }
                return true;
            }
        }
        return false;
    }

    bool capture_dxgi(std::vector<uint8_t>& outPixels, int& outW, int& outH) {
        if (!ensure_dxgi()) return false;
        DXGI_OUTDUPL_FRAME_INFO fi{};
        winrt::com_ptr<IDXGIResource> res;
        HRESULT hr = m_dup->AcquireNextFrame(16, &fi, res.put());
        if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) {
            m_dup = nullptr;
            m_staging = nullptr;
            return false;
        }
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            return false;
        }
        if (FAILED(hr) || !res) return false;

        winrt::com_ptr<ID3D11Texture2D> frameTex;
        bool ok = SUCCEEDED(res->QueryInterface(IID_PPV_ARGS(frameTex.put())));
        if (ok) {
            D3D11_TEXTURE2D_DESC fdesc{};
            frameTex->GetDesc(&fdesc);
            if (static_cast<int>(fdesc.Width) != m_dupW || static_cast<int>(fdesc.Height) != m_dupH) {
                m_dup->ReleaseFrame();
                m_dup = nullptr;
                m_staging = nullptr;
                return false;
            }
            m_context->CopyResource(m_staging.get(), frameTex.get());
        }
        m_dup->ReleaseFrame();
        if (!ok) return false;

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(m_context->Map(m_staging.get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;
        outW = m_dupW;
        outH = m_dupH;
        outPixels.resize(static_cast<size_t>(outW) * static_cast<size_t>(outH) * 4ull);
        for (int y = 0; y < outH; ++y) {
            std::memcpy(outPixels.data() + static_cast<size_t>(y) * outW * 4,
                        static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch,
                        static_cast<size_t>(outW) * 4);
        }
        m_context->Unmap(m_staging.get(), 0);
        overlay_software_cursor(outPixels.data(), outW, outH);
        return true;
    }

    static void overlay_software_cursor(uint8_t* bgra, int w, int h) {
        CURSORINFO ci{};
        ci.cbSize = sizeof(ci);
        if (!GetCursorInfo(&ci) || (ci.flags & CURSOR_SHOWING) == 0) return;
        int cx = ci.ptScreenPos.x;
        int cy = ci.ptScreenPos.y;
        for (int dy = 0; dy < 16; ++dy) {
            int py = cy + dy;
            if (py < 0 || py >= h) continue;
            int rowMax = std::min(12, dy + 1);
            for (int dx = 0; dx < rowMax; ++dx) {
                int px = cx + dx;
                if (px < 0 || px >= w) continue;
                bool border = (dx == 0 || dx == rowMax - 1 || dy == 15);
                uint32_t col = border ? 0xFF000000u : 0xFFFFFFFFu;
                reinterpret_cast<uint32_t*>(bgra)[static_cast<size_t>(py) * w + px] = col;
            }
        }
    }

    bool capture_gdi(std::vector<uint8_t>& outPixels, int& outW, int& outH) {
        int pw = std::clamp(GetSystemMetrics(SM_CXSCREEN), 1, static_cast<int>(SYS_MAX_FRAME_W));
        int ph = std::clamp(GetSystemMetrics(SM_CYSCREEN), 1, static_cast<int>(SYS_MAX_FRAME_H));
        HDC scrDc = GetDC(nullptr);
        if (!scrDc) return false;
        if (!m_memDc || m_dibW != pw || m_dibH != ph) {
            if (m_dibBmp) { DeleteObject(m_dibBmp); m_dibBmp = nullptr; }
            if (m_memDc) { DeleteDC(m_memDc); m_memDc = nullptr; }
            m_memDc = CreateCompatibleDC(scrDc);
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = pw;
            bmi.bmiHeader.biHeight = -ph;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            m_dibBmp = CreateDIBSection(scrDc, &bmi, DIB_RGB_COLORS, &m_dibBits, nullptr, 0);
            if (!m_memDc || !m_dibBmp || !m_dibBits) {
                ReleaseDC(nullptr, scrDc);
                reset();
                return false;
            }
            SelectObject(m_memDc, m_dibBmp);
            m_dibW = pw;
            m_dibH = ph;
        }
        BOOL ok = BitBlt(m_memDc, 0, 0, pw, ph, scrDc, 0, 0, SRCCOPY | CAPTUREBLT);
        ReleaseDC(nullptr, scrDc);
        if (!ok) return false;

        CURSORINFO ci{};
        ci.cbSize = sizeof(ci);
        if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && ci.hCursor) {
            ICONINFO ii{};
            if (GetIconInfo(ci.hCursor, &ii)) {
                DrawIconEx(m_memDc, ci.ptScreenPos.x - static_cast<int>(ii.xHotspot),
                           ci.ptScreenPos.y - static_cast<int>(ii.yHotspot),
                           ci.hCursor, 0, 0, 0, nullptr, DI_NORMAL);
                if (ii.hbmMask) DeleteObject(ii.hbmMask);
                if (ii.hbmColor) DeleteObject(ii.hbmColor);
            }
        }
        outW = pw;
        outH = ph;
        outPixels.resize(static_cast<size_t>(pw) * static_cast<size_t>(ph) * 4ull);
        std::memcpy(outPixels.data(), m_dibBits, outPixels.size());
        return true;
    }

    winrt::com_ptr<ID3D11Device> m_device;
    winrt::com_ptr<ID3D11DeviceContext> m_context;
    winrt::com_ptr<IDXGIOutputDuplication> m_dup;
    winrt::com_ptr<ID3D11Texture2D> m_staging;
    int m_dupW = 0;
    int m_dupH = 0;
    HDC m_memDc = nullptr;
    HBITMAP m_dibBmp = nullptr;
    void* m_dibBits = nullptr;
    int m_dibW = 0;
    int m_dibH = 0;
};

inline void handle_sys_pipe_client(HANDLE hPipe) {
    SysInputMsg msg{};
    DWORD br = 0;
    while (ReadFile(hPipe, &msg, sizeof(msg), &br, nullptr)) {
        if (br != sizeof(msg) || msg.magic != SYS_INPUT_MAGIC) break;
        uint8_t ack = 0;
        attach_thread_to_input_desktop();
        if (msg.cmd == 1 && msg.count >= 1 && msg.count <= 8) {
            SendInput(msg.count, msg.inputs, sizeof(INPUT));
            ack = 1;
        } else if (msg.cmd == 2 && msg.hwndVal != 0) {
            HWND hw = reinterpret_cast<HWND>(static_cast<uintptr_t>(msg.hwndVal));
            if (IsWindow(hw)) {
                SetForegroundWindow(hw);
                ack = 1;
            }
        }
        DWORD bw = 0;
        if (!WriteFile(hPipe, &ack, 1, &bw, nullptr)) break;
    }
    FlushFileBuffers(hPipe);
    DisconnectNamedPipe(hPipe);
    CloseHandle(hPipe);
}

} // namespace detail

inline int run_system_agent() {
    ScopedSddlSecurity sec;
    LPSECURITY_ATTRIBUTES psa = sec.valid ? &sec.sa : nullptr;

    HANDLE hStop = CreateEventW(psa, TRUE, FALSE, SYS_STOP_EVENT_NAME);
    if (hStop) ResetEvent(hStop);

    const size_t shmSize = sizeof(SysDesktopShmHeader) + SYS_MAX_FRAME_BYTES;
    HANDLE hMap = CreateFileMappingW(
        INVALID_HANDLE_VALUE, psa, PAGE_READWRITE,
        static_cast<DWORD>(shmSize >> 32), static_cast<DWORD>(shmSize & 0xFFFFFFFFu),
        SYS_SHM_LOCAL_NAME
    );
    if (!hMap) {
        if (hStop) CloseHandle(hStop);
        return 1;
    }
    void* shmRaw = MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, shmSize);
    if (!shmRaw) {
        CloseHandle(hMap);
        if (hStop) CloseHandle(hStop);
        return 1;
    }
    std::memset(shmRaw, 0, sizeof(SysDesktopShmHeader));
    auto* hdr = reinterpret_cast<SysDesktopShmHeader*>(shmRaw);
    hdr->magic = SYS_SHM_MAGIC;
    hdr->version = 1;
    hdr->agentAliveTick.store(1, std::memory_order_release);
    uint8_t* shmPixels = reinterpret_cast<uint8_t*>(shmRaw) + sizeof(SysDesktopShmHeader);

    std::atomic<bool> running{ true };
    std::thread pipeServer([&]() {
        while (running.load()) {
            HANDLE hPipe = CreateNamedPipeW(
                SYS_PIPE_NAME,
                PIPE_ACCESS_DUPLEX,
                PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                PIPE_UNLIMITED_INSTANCES,
                4096, 4096, 0, psa
            );
            if (hPipe == INVALID_HANDLE_VALUE) {
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
                continue;
            }
            BOOL connected = ConnectNamedPipe(hPipe, nullptr) ? TRUE : (GetLastError() == ERROR_PIPE_CONNECTED);
            if (connected && running.load()) {
                std::thread(detail::handle_sys_pipe_client, hPipe).detach();
            } else {
                CloseHandle(hPipe);
            }
        }
    });

    detail::WinlogonCapturer cap;
    std::vector<uint8_t> capBuf;
    uint32_t tick = 1;
    while (running.load()) {
        if (hStop && WaitForSingleObject(hStop, 0) == WAIT_OBJECT_0) {
            break;
        }
        hdr->agentAliveTick.store(++tick, std::memory_order_release);

        bool isSecure = false;
        HDESK hd = OpenInputDesktop(0, FALSE, GENERIC_ALL);
        if (hd) {
            wchar_t deskName[128]{};
            DWORD needed = 0;
            if (GetUserObjectInformationW(hd, UOI_NAME, deskName, sizeof(deskName), &needed)) {
                isSecure = (_wcsicmp(deskName, L"Default") != 0);
            }
            if (isSecure) {
                SetThreadDesktop(hd);
            }
            CloseDesktop(hd);
        }

        if (!isSecure) {
            hdr->secureDesktopActive.store(0, std::memory_order_release);
            cap.reset();
            std::this_thread::sleep_for(std::chrono::milliseconds(120));
            continue;
        }

        hdr->secureDesktopActive.store(1, std::memory_order_release);
        int cw = 0, ch = 0;
        if (cap.capture_primary_bgra(capBuf, cw, ch) && !capBuf.empty()) {
            uint64_t seq = hdr->frameSeq.load(std::memory_order_relaxed);
            if ((seq & 1ULL) != 0) seq++;
            hdr->frameSeq.store(seq + 1, std::memory_order_release);
            hdr->capLeft = 0;
            hdr->capTop = 0;
            hdr->capWidth = cw;
            hdr->capHeight = ch;
            hdr->strideBytes = static_cast<uint32_t>(cw * 4);
            std::memcpy(shmPixels, capBuf.data(), std::min(capBuf.size(), SYS_MAX_FRAME_BYTES));
            std::atomic_thread_fence(std::memory_order_release);
            hdr->frameSeq.store(seq + 2, std::memory_order_release);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }

    running.store(false);
    // Wake ConnectNamedPipe by briefly touching the pipe if waiting
    HANDLE hWake = CreateFileW(SYS_PIPE_NAME, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hWake != INVALID_HANDLE_VALUE) CloseHandle(hWake);
    if (pipeServer.joinable()) pipeServer.join();

    UnmapViewOfFile(shmRaw);
    CloseHandle(hMap);
    if (hStop) CloseHandle(hStop);
    return 0;
}

inline int run_system_service() {
    struct SvcCtx {
        SERVICE_STATUS_HANDLE ssh = nullptr;
        HANDLE stopEv = nullptr;
        HANDLE globalAgentStop = nullptr;
    };
    static SvcCtx g_ctx;

    auto reportStatus = [](DWORD state, DWORD exitCode, DWORD waitHint) {
        if (!g_ctx.ssh) return;
        SERVICE_STATUS ss{};
        ss.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
        ss.dwCurrentState = state;
        ss.dwWin32ExitCode = exitCode;
        ss.dwWaitHint = waitHint;
        if (state == SERVICE_RUNNING) {
            ss.dwControlsAccepted = SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN;
        }
        SetServiceStatus(g_ctx.ssh, &ss);
    };

    static auto ctrlHandler = [](DWORD ctrl, DWORD, LPVOID, LPVOID) -> DWORD {
        if (ctrl == SERVICE_CONTROL_STOP || ctrl == SERVICE_CONTROL_SHUTDOWN) {
            if (g_ctx.globalAgentStop) SetEvent(g_ctx.globalAgentStop);
            if (g_ctx.stopEv) SetEvent(g_ctx.stopEv);
            return NO_ERROR;
        }
        return ERROR_CALL_NOT_IMPLEMENTED;
    };

    static auto svcMain = [](DWORD, LPWSTR*) {
        ScopedSddlSecurity sec;
        g_ctx.ssh = RegisterServiceCtrlHandlerExW(SYS_SVC_NAME, ctrlHandler, nullptr);
        if (!g_ctx.ssh) return;

        g_ctx.stopEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_ctx.globalAgentStop = CreateEventW(sec.valid ? &sec.sa : nullptr, TRUE, FALSE, SYS_STOP_EVENT_NAME);
        if (g_ctx.globalAgentStop) ResetEvent(g_ctx.globalAgentStop);

        SERVICE_STATUS ss{};
        ss.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
        ss.dwCurrentState = SERVICE_RUNNING;
        ss.dwControlsAccepted = SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN;
        SetServiceStatus(g_ctx.ssh, &ss);

        ensure_vdd_extra_resolutions_xml(false);

        wchar_t exePath[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);

        HANDLE childProc = nullptr;
        DWORD childSession = 0xFFFFFFFFu;

        auto stopChild = [&]() {
            if (g_ctx.globalAgentStop) SetEvent(g_ctx.globalAgentStop);
            if (childProc) {
                if (WaitForSingleObject(childProc, 1500) == WAIT_TIMEOUT) {
                    TerminateProcess(childProc, 0);
                }
                CloseHandle(childProc);
                childProc = nullptr;
            }
            childSession = 0xFFFFFFFFu;
        };

        while (WaitForSingleObject(g_ctx.stopEv, 800) == WAIT_TIMEOUT) {
            DWORD sid = WTSGetActiveConsoleSessionId();
            if (childProc && WaitForSingleObject(childProc, 0) == WAIT_OBJECT_0) {
                CloseHandle(childProc);
                childProc = nullptr;
                childSession = 0xFFFFFFFFu;
            }
            if (sid == 0 || sid == 0xFFFFFFFFu) continue;

            if (!childProc || childSession != sid) {
                stopChild();
                if (g_ctx.globalAgentStop) ResetEvent(g_ctx.globalAgentStop);

                HANDLE hSelfTok = nullptr;
                HANDLE hDupTok = nullptr;
                if (OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY | TOKEN_QUERY, &hSelfTok)) {
                    if (DuplicateTokenEx(hSelfTok, MAXIMUM_ALLOWED, nullptr, SecurityImpersonation, TokenPrimary, &hDupTok)) {
                        if (SetTokenInformation(hDupTok, TokenSessionId, &sid, sizeof(sid))) {
                            std::wstring cmdLine = L"\"" + std::wstring(exePath) + L"\" --system-agent";
                            STARTUPINFOW si{};
                            si.cb = sizeof(si);
                            wchar_t desk[] = L"winsta0\\default";
                            si.lpDesktop = desk;
                            PROCESS_INFORMATION pi{};
                            if (CreateProcessAsUserW(hDupTok, exePath, cmdLine.data(), nullptr, nullptr, FALSE,
                                                     CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
                                CloseHandle(pi.hThread);
                                childProc = pi.hProcess;
                                childSession = sid;
                            }
                        }
                        CloseHandle(hDupTok);
                    }
                    CloseHandle(hSelfTok);
                }
            }
        }

        stopChild();
        if (g_ctx.stopEv) CloseHandle(g_ctx.stopEv);
        if (g_ctx.globalAgentStop) CloseHandle(g_ctx.globalAgentStop);

        SERVICE_STATUS ssDone{};
        ssDone.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
        ssDone.dwCurrentState = SERVICE_STOPPED;
        SetServiceStatus(g_ctx.ssh, &ssDone);
    };

    (void)reportStatus;
    wchar_t nameBuf[] = L"Desk2XRHostService";
    SERVICE_TABLE_ENTRYW tbl[] = {
        { nameBuf, svcMain },
        { nullptr, nullptr }
    };
    return StartServiceCtrlDispatcherW(tbl) ? 0 : 1;
}

inline bool install_system_service() {
    ensure_vdd_extra_resolutions_xml(false);

    wchar_t exePath[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;
    std::wstring binPath = L"\"" + std::wstring(exePath, n) + L"\" --service";

    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
    if (!hScm) return false;

    SC_HANDLE hSvc = OpenServiceW(hScm, SYS_SVC_NAME, SERVICE_ALL_ACCESS);
    if (hSvc) {
        SERVICE_STATUS st{};
        ControlService(hSvc, SERVICE_CONTROL_STOP, &st);
        for (int i = 0; i < 20; ++i) {
            if (!QueryServiceStatus(hSvc, &st) || st.dwCurrentState == SERVICE_STOPPED) break;
            Sleep(150);
        }
        ChangeServiceConfigW(
            hSvc, SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL,
            binPath.c_str(), nullptr, nullptr, nullptr, nullptr, nullptr, SYS_SVC_DISPLAY
        );
    } else {
        hSvc = CreateServiceW(
            hScm, SYS_SVC_NAME, SYS_SVC_DISPLAY,
            SERVICE_ALL_ACCESS, SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL,
            binPath.c_str(), nullptr, nullptr, nullptr, nullptr, nullptr
        );
    }
    if (!hSvc) {
        CloseServiceHandle(hScm);
        return false;
    }

    SERVICE_DESCRIPTIONW desc{};
    wchar_t descStr[] = L"Allows Desk2XR Host to display and control elevated administrator windows and UAC prompts in Android XR.";
    desc.lpDescription = descStr;
    ChangeServiceConfig2W(hSvc, SERVICE_CONFIG_DESCRIPTION, &desc);

    BOOL started = StartServiceW(hSvc, 0, nullptr);
    bool ok = (started != FALSE) || (GetLastError() == ERROR_SERVICE_ALREADY_RUNNING);

    CloseServiceHandle(hSvc);
    CloseServiceHandle(hScm);
    return ok;
}

inline bool uninstall_system_service() {
    HANDLE hStop = OpenEventW(EVENT_MODIFY_STATE, FALSE, SYS_STOP_EVENT_NAME);
    if (hStop) {
        SetEvent(hStop);
        CloseHandle(hStop);
    }
    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
    if (!hScm) return false;
    SC_HANDLE hSvc = OpenServiceW(hScm, SYS_SVC_NAME, SERVICE_ALL_ACCESS);
    if (!hSvc) {
        CloseServiceHandle(hScm);
        return true;
    }
    SERVICE_STATUS st{};
    ControlService(hSvc, SERVICE_CONTROL_STOP, &st);
    for (int i = 0; i < 20; ++i) {
        if (!QueryServiceStatus(hSvc, &st) || st.dwCurrentState == SERVICE_STOPPED) break;
        Sleep(150);
    }
    BOOL del = DeleteService(hSvc);
    CloseServiceHandle(hSvc);
    CloseServiceHandle(hScm);
    return del != FALSE;
}

} // namespace desk2xr
