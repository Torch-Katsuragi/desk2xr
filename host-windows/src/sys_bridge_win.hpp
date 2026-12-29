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
#include <dwmapi.h>
#include <wtsapi32.h>
#include <userenv.h>
#include <sddl.h>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "wtsapi32.lib")
#pragma comment(lib, "userenv.lib")
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dxgi1_5.h>
#include <winrt/base.h>

#include "logger_win.hpp"
#include "sources.hpp"
#include "text_json_win.hpp"
#include "vdd_config_win.hpp"
#include "vcam_shared_win.hpp"
#include "vcam_host_win.hpp"
#include "xr_broadcast_audio_win.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <queue>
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
inline constexpr DWORD SERVICE_CONTROL_LAUNCH_USER_HOST_MINIMIZED = 128;
inline constexpr DWORD SERVICE_CONTROL_LAUNCH_USER_HOST_SHOW_UI   = 129;

using SystemAgentOrphanHookFn = void(*)(bool initialBoot, HANDLE agentStopEv);
inline std::atomic<SystemAgentOrphanHookFn> g_systemAgentOrphanHook{ nullptr };

inline constexpr uint32_t SYS_SHM_MAGIC   = 0x52583244u; // "D2XR"
inline constexpr uint32_t SYS_INPUT_MAGIC = 0x504E4953u; // "SINP"
inline constexpr size_t   SYS_MAX_FRAME_W = 4096;
inline constexpr size_t   SYS_MAX_FRAME_H = 4096;
inline constexpr size_t   SYS_MAX_FRAME_BYTES = 4096ull * 2560ull * 4ull;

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
    uint32_t cmd; // 1 = SendInput batch, 2 = SetForegroundWindow (optional protected HWNDs packed in inputs[]), 3 = Duplicate SHM handle, 4 = Launch UIAccess blackout helper, 5 = SetWindowPos move/resize/optional z-order, 6 = Launch UIAccess input hook helper
    uint64_t hwndVal;
    uint32_t count;
    uint32_t reserved;
    INPUT inputs[8];
};

struct SysPipeReply {
    uint8_t ack;
    uint8_t reserved[7];
    uint64_t handleVal;
};
#pragma pack(pop)

static_assert(sizeof(SysDesktopShmHeader) == 256, "SysDesktopShmHeader must be 256 bytes");
static_assert(sizeof(SysPipeReply) == 16, "SysPipeReply must be 16 bytes");

inline constexpr const wchar_t* SYS_ADMIN_ONLY_SDDL  = L"D:(A;;GA;;;SY)(A;;GA;;;BA)";
inline constexpr const wchar_t* SYS_PIPE_CLIENT_SDDL = L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;AU)";
inline constexpr DWORD SYS_PIPE_MAX_INSTANCES = 32;

struct ScopedSddlSecurity {
    SECURITY_ATTRIBUTES sa{};
    PSECURITY_DESCRIPTOR sd = nullptr;
    bool valid = false;

    explicit ScopedSddlSecurity(const wchar_t* sddl = L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;AU)") {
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

inline bool is_pid_uipi_protected(DWORD pid) {
    if (pid == 0 || pid == GetCurrentProcessId()) return false;
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) {
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    HANDLE hTok = nullptr;
    bool protectedProc = false;
    if (OpenProcessToken(hProc, TOKEN_QUERY, &hTok)) {
        TOKEN_ELEVATION te{};
        DWORD cb = 0;
        if (GetTokenInformation(hTok, TokenElevation, &te, sizeof(te), &cb) && te.TokenIsElevated != 0) {
            protectedProc = true;
        }
        if (!protectedProc) {
            DWORD uiAcc = 0;
            cb = 0;
            if (GetTokenInformation(hTok, TokenUIAccess, &uiAcc, sizeof(uiAcc), &cb) && uiAcc != 0) {
                protectedProc = true;
            }
        }
        if (!protectedProc) {
            alignas(TOKEN_MANDATORY_LABEL) uint8_t ilBuf[256]{};
            cb = 0;
            if (GetTokenInformation(hTok, TokenIntegrityLevel, ilBuf, sizeof(ilBuf), &cb)) {
                const auto* tml = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(ilBuf);
                if (tml->Label.Sid && IsValidSid(tml->Label.Sid)) {
                    PUCHAR subCnt = GetSidSubAuthorityCount(tml->Label.Sid);
                    if (subCnt && *subCnt > 0) {
                        DWORD rid = *GetSidSubAuthority(tml->Label.Sid, static_cast<DWORD>(*subCnt - 1));
                        if (rid > SECURITY_MANDATORY_MEDIUM_RID) {
                            protectedProc = true;
                        }
                    }
                }
            }
        }
        CloseHandle(hTok);
    } else if (GetLastError() == ERROR_ACCESS_DENIED) {
        protectedProc = true;
    }
    CloseHandle(hProc);
    return protectedProc;
}

inline bool evaluate_point_or_cursor_or_fg_uipi(
    bool secureActive,
    bool fgProtected,
    bool destProtected,
    bool curCursorProtected
) {
    return secureActive || fgProtected || destProtected || curCursorProtected;
}

inline bool is_hwnd_elevated(HWND hw) {
    if (!hw || !IsWindow(hw)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(hw, &pid);
    return is_pid_uipi_protected(pid);
}

class HwndElevationCache {
public:
    static HwndElevationCache& instance() {
        static HwndElevationCache inst;
        return inst;
    }

    bool query(HWND hw, uint64_t nowTickMs, bool (*resolverFn)(HWND, DWORD) = nullptr) {
        if (!hw || !IsWindow(hw)) return false;
        DWORD pid = 0;
        GetWindowThreadProcessId(hw, &pid);
        if (pid == 0 || pid == GetCurrentProcessId()) return false;

        {
            std::lock_guard<std::mutex> lk(m_mtx);
            for (const auto& e : m_entries) {
                if (e.hwnd == hw && e.pid == pid && nowTickMs >= e.tickMs && (nowTickMs - e.tickMs) <= TTL_MS) {
                    return e.elevated;
                }
            }
        }

        bool elevated = resolverFn ? resolverFn(hw, pid) : query_pid_elevated(pid);
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            for (auto& e : m_entries) {
                if (e.hwnd == hw && e.pid == pid) {
                    e.elevated = elevated;
                    e.tickMs = nowTickMs;
                    return elevated;
                }
            }
            m_entries[m_nextSlot] = Entry{ hw, pid, nowTickMs, elevated };
            m_nextSlot = (m_nextSlot + 1u) % CACHE_SLOTS;
        }
        return elevated;
    }

    void clear() {
        std::lock_guard<std::mutex> lk(m_mtx);
        for (auto& e : m_entries) e = Entry{};
        m_nextSlot = 0;
    }

private:
    static constexpr size_t CACHE_SLOTS = 8;
    static constexpr uint64_t TTL_MS = 250;

    struct Entry {
        HWND hwnd = nullptr;
        DWORD pid = 0;
        uint64_t tickMs = 0;
        bool elevated = false;
    };

    static bool query_pid_elevated(DWORD pid) {
        return is_pid_uipi_protected(pid);
    }

    std::mutex m_mtx;
    Entry m_entries[CACHE_SLOTS]{};
    size_t m_nextSlot = 0;
};

inline bool is_hwnd_elevated_cached(HWND hw) {
    return HwndElevationCache::instance().query(hw, GetTickCount64());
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

    void set_secure_desktop_control_allowed(bool allowed) {
        m_allowSecureControl.store(allowed, std::memory_order_release);
    }

    bool is_secure_desktop_control_allowed() const {
        return m_allowSecureControl.load(std::memory_order_acquire);
    }

    bool is_raw_secure_desktop_active() {
        const SysDesktopShmHeader* fastHdr = m_fastShmHdr.load(std::memory_order_acquire);
        if (fastHdr && fastHdr->magic == SYS_SHM_MAGIC) {
            return fastHdr->secureDesktopActive.load(std::memory_order_acquire) != 0;
        }
        if (now_ms() < m_fastNextShmTryMs.load(std::memory_order_acquire)) {
            return false;
        }
        std::lock_guard<std::mutex> lk(m_mtx);
        ensure_shm_locked();
        if (m_shmHdr && m_shmHdr->magic == SYS_SHM_MAGIC) {
            return m_shmHdr->secureDesktopActive.load(std::memory_order_acquire) != 0;
        }
        return false;
    }

    bool is_secure_desktop_active() {
        if (!is_secure_desktop_control_allowed()) return false;
        return is_raw_secure_desktop_active();
    }

    bool is_fg_or_secure_elevated() {
        if (is_secure_desktop_active()) return true;
        return is_hwnd_elevated_cached(GetForegroundWindow());
    }

    bool is_point_or_fg_elevated(int px, int py) {
        const bool secActive = is_secure_desktop_active();
        if (secActive) return true;
        HWND fg = GetForegroundWindow();
        const bool fgProt = is_hwnd_elevated_cached(fg);
        if (evaluate_point_or_cursor_or_fg_uipi(secActive, fgProt, false, false)) return true;

        HWND destTarget = nullptr;
        POINT pt{ px, py };
        HWND atPt = WindowFromPoint(pt);
        if (atPt) {
            HWND root = GetAncestor(atPt, GA_ROOT);
            destTarget = root ? root : atPt;
            if (destTarget != fg && is_hwnd_elevated_cached(destTarget)) return true;
        }

        POINT curPt{};
        if (GetCursorPos(&curPt)) {
            HWND atCur = WindowFromPoint(curPt);
            if (atCur) {
                HWND curRoot = GetAncestor(atCur, GA_ROOT);
                HWND curTarget = curRoot ? curRoot : atCur;
                if (curTarget != fg && curTarget != destTarget && is_hwnd_elevated_cached(curTarget)) {
                    return true;
                }
            }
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

    bool focus_window(HWND hw, const std::vector<HWND>& protectedStreamHwnds = {}) {
        if (!hw) return false;
        std::lock_guard<std::mutex> lk(m_mtx);
        SysInputMsg msg{};
        msg.magic = SYS_INPUT_MAGIC;
        msg.cmd = 2;
        msg.hwndVal = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hw));
        static_assert(sizeof(msg.inputs) >= 16u * sizeof(uint64_t), "SysInputMsg::inputs must hold 16 HWNDs");
        uint32_t packed = 0;
        uint8_t* raw = reinterpret_cast<uint8_t*>(msg.inputs);
        for (HWND ph : protectedStreamHwnds) {
            if (!ph || packed >= 16u) continue;
            uint64_t hv = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(ph));
            std::memcpy(raw + static_cast<size_t>(packed) * sizeof(uint64_t), &hv, sizeof(uint64_t));
            packed++;
        }
        msg.count = packed;
        return transact_msg_locked(msg);
    }

    bool request_uiaccess_blackout() {
        std::lock_guard<std::mutex> lk(m_mtx);
        SysInputMsg msg{};
        msg.magic = SYS_INPUT_MAGIC;
        msg.cmd = 4;
        return transact_msg_locked(msg);
    }

    bool request_uiaccess_input_hook() {
        std::lock_guard<std::mutex> lk(m_mtx);
        SysInputMsg msg{};
        msg.magic = SYS_INPUT_MAGIC;
        msg.cmd = 6;
        return transact_msg_locked(msg);
    }

    bool set_window_pos(HWND hw, int x, int y, int cx, int cy, UINT uFlags) {
        if (!hw) return false;
        std::lock_guard<std::mutex> lk(m_mtx);
        SysInputMsg msg{};
        msg.magic = SYS_INPUT_MAGIC;
        msg.cmd = 5;
        msg.count = 0;
        msg.hwndVal = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hw));
        msg.reserved = static_cast<uint32_t>(uFlags);
        msg.inputs[0].type = INPUT_MOUSE;
        msg.inputs[0].mi.dx = x;
        msg.inputs[0].mi.dy = y;
        msg.inputs[1].type = INPUT_MOUSE;
        msg.inputs[1].mi.dx = cx;
        msg.inputs[1].mi.dy = cy;
        return transact_msg_locked(msg);
    }

    bool set_window_pos_z(HWND hw, HWND insertAfter, int x, int y, int cx, int cy, UINT uFlags) {
        if (!hw) return false;
        std::lock_guard<std::mutex> lk(m_mtx);
        SysInputMsg msg{};
        msg.magic = SYS_INPUT_MAGIC;
        msg.cmd = 5;
        msg.count = 2;
        msg.hwndVal = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hw));
        msg.reserved = static_cast<uint32_t>(uFlags);
        msg.inputs[0].type = INPUT_MOUSE;
        msg.inputs[0].mi.dx = x;
        msg.inputs[0].mi.dy = y;
        msg.inputs[1].type = INPUT_MOUSE;
        msg.inputs[1].mi.dx = cx;
        msg.inputs[1].mi.dy = cy;
        DWORD zCode = 0;
        if (insertAfter == HWND_TOP) zCode = 1;
        else if (insertAfter == HWND_BOTTOM) zCode = 2;
        else if (insertAfter == HWND_NOTOPMOST) zCode = 3;
        else if (insertAfter == HWND_TOPMOST) zCode = 4;
        else if (insertAfter != nullptr) {
            zCode = 5;
            uint64_t iaVal = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(insertAfter));
            std::memcpy(&msg.inputs[2].mi.dx, &iaVal, sizeof(uint64_t));
        }
        msg.inputs[2].mi.dwFlags = zCode;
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
        if (m_shmHdr->secureDesktopActive.load(std::memory_order_acquire) == 0) {
            reset_cached_secure_frame_locked();
            return false;
        }

        const uint64_t curSeq = m_shmHdr->frameSeq.load(std::memory_order_acquire);
        if (curSeq == 0) {
            reset_cached_secure_frame_locked();
            return false;
        }
        if ((curSeq & 1ULL) == 0 && curSeq == m_cachedShmSeq &&
            !m_scratchSrc.empty() && m_cachedCapW > 0 && m_cachedCapH > 0) {
            outBgra.resize(static_cast<size_t>(dstW) * static_cast<size_t>(dstH) * 4ull);
            if (!letterbox_bgra_frame(m_scratchSrc.data(), m_cachedCapW, m_cachedCapH,
                                      static_cast<int>(m_cachedStride),
                                      outBgra.data(), dstW, dstH, outViewport)) {
                return false;
            }
            outSeq = m_cachedShmSeq;
            outCapRect = { m_cachedCapLeft, m_cachedCapTop,
                           m_cachedCapLeft + m_cachedCapW, m_cachedCapTop + m_cachedCapH };
            return true;
        }

        const uint8_t* shmPixels = reinterpret_cast<const uint8_t*>(m_shmHdr) + sizeof(SysDesktopShmHeader);
        for (int attempt = 0; attempt < 8; ++attempt) {
            uint64_t seq1 = m_shmHdr->frameSeq.load(std::memory_order_acquire);
            if (seq1 == 0) {
                reset_cached_secure_frame_locked();
                return false;
            }
            if ((seq1 & 1ULL) != 0) {
                if (m_cachedShmSeq > 0 && !m_scratchSrc.empty() && attempt >= 2) {
                    break;
                }
                if (attempt < 2) {
                    SwitchToThread();
                } else {
                    Sleep(1);
                }
                continue;
            }
            int cw = m_shmHdr->capWidth;
            int ch = m_shmHdr->capHeight;
            int cl = m_shmHdr->capLeft;
            int ct = m_shmHdr->capTop;
            uint32_t stride = m_shmHdr->strideBytes;
            if (cw <= 0 || ch <= 0 || cw > static_cast<int>(SYS_MAX_FRAME_W) ||
                ch > static_cast<int>(SYS_MAX_FRAME_H) || stride < static_cast<uint32_t>(cw) * 4u) {
                break;
            }
            size_t copyBytes = static_cast<size_t>(stride) * static_cast<size_t>(ch);
            if (copyBytes > SYS_MAX_FRAME_BYTES) break;

            m_tempReadBuf.resize(copyBytes);
            std::memcpy(m_tempReadBuf.data(), shmPixels, copyBytes);
            std::atomic_thread_fence(std::memory_order_acquire);
            uint64_t seq2 = m_shmHdr->frameSeq.load(std::memory_order_acquire);
            if (seq1 != seq2) {
                if (m_cachedShmSeq > 0 && !m_scratchSrc.empty()) {
                    break;
                }
                Sleep(1);
                continue;
            }

            m_scratchSrc.swap(m_tempReadBuf);
            m_cachedShmSeq = seq1;
            m_cachedCapLeft = cl;
            m_cachedCapTop = ct;
            m_cachedCapW = cw;
            m_cachedCapH = ch;
            m_cachedStride = stride;
            break;
        }

        if (m_cachedShmSeq > 0 && !m_scratchSrc.empty() && m_cachedCapW > 0 && m_cachedCapH > 0) {
            outBgra.resize(static_cast<size_t>(dstW) * static_cast<size_t>(dstH) * 4ull);
            if (!letterbox_bgra_frame(m_scratchSrc.data(), m_cachedCapW, m_cachedCapH,
                                      static_cast<int>(m_cachedStride),
                                      outBgra.data(), dstW, dstH, outViewport)) {
                return false;
            }
            outSeq = m_cachedShmSeq;
            outCapRect = { m_cachedCapLeft, m_cachedCapTop,
                           m_cachedCapLeft + m_cachedCapW, m_cachedCapTop + m_cachedCapH };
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

    bool ensure_shm_locked() {
        if (m_shmHdr) return true;
        int64_t now = now_ms();
        if (now - m_lastShmTryMs < 800) return false;
        m_lastShmTryMs = now;
        m_fastNextShmTryMs.store(now + 800, std::memory_order_release);

        ensure_pipe_locked();
        if (m_pipe == INVALID_HANDLE_VALUE) return false;

        SysInputMsg msg{};
        msg.magic = SYS_INPUT_MAGIC;
        msg.cmd = 3; // Request duplicated read-only handle to unnamed SHM
        uint64_t hVal = 0;
        if (!transact_msg_raw_locked(msg, &hVal) || hVal == 0) {
            return false;
        }
        HANDLE hMap = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(hVal));
        void* view = MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, sizeof(SysDesktopShmHeader) + SYS_MAX_FRAME_BYTES);
        if (!view) {
            CloseHandle(hMap);
            return false;
        }
        auto* hdr = reinterpret_cast<const SysDesktopShmHeader*>(view);
        if (hdr->magic != SYS_SHM_MAGIC) {
            UnmapViewOfFile(view);
            CloseHandle(hMap);
            return false;
        }
        m_hMap = hMap;
        m_shmHdr = hdr;
        m_fastShmHdr.store(hdr, std::memory_order_release);
        return true;
    }

    void reset_cached_secure_frame_locked() {
        m_cachedShmSeq = 0;
        m_cachedCapLeft = 0;
        m_cachedCapTop = 0;
        m_cachedCapW = 0;
        m_cachedCapH = 0;
        m_cachedStride = 0;
    }

    void close_shm_locked() {
        m_fastShmHdr.store(nullptr, std::memory_order_release);
        m_fastNextShmTryMs.store(0, std::memory_order_release);
        reset_cached_secure_frame_locked();
        if (m_shmHdr) {
            UnmapViewOfFile(m_shmHdr);
            m_shmHdr = nullptr;
        }
        if (m_hMap) {
            CloseHandle(m_hMap);
            m_hMap = nullptr;
        }
        m_lastShmTryMs = -2000;
    }

    void ensure_pipe_locked() {
        if (m_pipe != INVALID_HANDLE_VALUE) return;
        int64_t now = now_ms();
        if (now - m_lastPipeTryMs < 800) return;
        m_lastPipeTryMs = now;

        HANDLE h = CreateFileW(SYS_PIPE_NAME, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        DWORD mode = PIPE_READMODE_MESSAGE;
        SetNamedPipeHandleState(h, &mode, nullptr, nullptr);
        m_pipe = h;
    }

    void ensure_connected_locked() {
        ensure_pipe_locked();
        ensure_shm_locked();
    }

    bool transact_msg_raw_locked(const SysInputMsg& msg, uint64_t* outHandleVal = nullptr) {
        if (m_pipe == INVALID_HANDLE_VALUE) return false;
        DWORD bw = 0;
        DWORD br = 0;
        SysPipeReply rep{};
        if (!WriteFile(m_pipe, &msg, sizeof(msg), &bw, nullptr) || bw != sizeof(msg) ||
            !ReadFile(m_pipe, &rep, sizeof(rep), &br, nullptr) || br != sizeof(rep)) {
            CloseHandle(m_pipe);
            m_pipe = INVALID_HANDLE_VALUE;
            close_shm_locked();
            m_lastPipeTryMs = -2000;
            ensure_pipe_locked();
            if (m_pipe == INVALID_HANDLE_VALUE) return false;
            if (!WriteFile(m_pipe, &msg, sizeof(msg), &bw, nullptr) || bw != sizeof(msg) ||
                !ReadFile(m_pipe, &rep, sizeof(rep), &br, nullptr) || br != sizeof(rep)) {
                CloseHandle(m_pipe);
                m_pipe = INVALID_HANDLE_VALUE;
                close_shm_locked();
                return false;
            }
        }
        if (outHandleVal) *outHandleVal = rep.handleVal;
        return rep.ack == 1;
    }

    bool transact_msg_locked(const SysInputMsg& msg, uint64_t* outHandleVal = nullptr) {
        ensure_pipe_locked();
        return transact_msg_raw_locked(msg, outHandleVal);
    }

    void close_all() {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_pipe != INVALID_HANDLE_VALUE) {
            CloseHandle(m_pipe);
            m_pipe = INVALID_HANDLE_VALUE;
        }
        close_shm_locked();
    }

    std::atomic<bool> m_allowSecureControl{ true };
    std::atomic<const SysDesktopShmHeader*> m_fastShmHdr{ nullptr };
    std::atomic<int64_t> m_fastNextShmTryMs{ 0 };
    std::mutex m_mtx;
    HANDLE m_hMap = nullptr;
    const SysDesktopShmHeader* m_shmHdr = nullptr;
    HANDLE m_pipe = INVALID_HANDLE_VALUE;
    int64_t m_lastShmTryMs = -2000;
    int64_t m_lastPipeTryMs = -2000;
    std::vector<uint8_t> m_scratchSrc;
    std::vector<uint8_t> m_tempReadBuf;
    uint64_t m_cachedShmSeq = 0;
    int m_cachedCapLeft = 0;
    int m_cachedCapTop = 0;
    int m_cachedCapW = 0;
    int m_cachedCapH = 0;
    uint32_t m_cachedStride = 0;
};

namespace detail {

inline bool attach_thread_to_input_desktop(std::wstring* outDeskName = nullptr) {
    HDESK hd = OpenInputDesktop(0, FALSE, GENERIC_ALL);
    if (!hd) return false;
    if (outDeskName) {
        wchar_t deskName[128]{};
        DWORD needed = 0;
        if (GetUserObjectInformationW(hd, UOI_NAME, deskName, sizeof(deskName), &needed)) {
            *outDeskName = deskName;
        }
    }
    BOOL ok = SetThreadDesktop(hd);
    CloseDesktop(hd);
    return ok != FALSE;
}

inline bool query_current_input_desktop_name(std::wstring& outName, bool& outIsSecure, DWORD* outErr = nullptr) {
    outName.clear();
    outIsSecure = false;
    if (outErr) *outErr = ERROR_SUCCESS;
    HDESK hd = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS | DESKTOP_SWITCHDESKTOP);
    if (!hd) hd = OpenInputDesktop(0, FALSE, GENERIC_READ);
    if (!hd) {
        if (outErr) *outErr = GetLastError();
        return false;
    }
    wchar_t deskName[128]{};
    DWORD needed = 0;
    bool ok = GetUserObjectInformationW(hd, UOI_NAME, deskName, sizeof(deskName), &needed) != FALSE;
    DWORD infoErr = ok ? ERROR_SUCCESS : GetLastError();
    CloseDesktop(hd);
    if (!ok) {
        if (outErr) *outErr = infoErr;
        return false;
    }
    outName = deskName;
    outIsSecure = (_wcsicmp(deskName, L"Default") != 0);
    return true;
}

inline bool is_exe_basename_lock_cover(const wchar_t* path) {
    if (!path || !*path) return false;
    const wchar_t* base = path;
    for (const wchar_t* p = path; *p; ++p) {
        if (*p == L'\\' || *p == L'/') {
            base = p + 1;
        }
    }
    return (_wcsicmp(base, L"LockApp.exe") == 0 ||
            _wcsicmp(base, L"LogonUI.exe") == 0);
}

inline bool is_exe_basename_credential_ui(const wchar_t* path) {
    if (!path || !*path) return false;
    const wchar_t* base = path;
    for (const wchar_t* p = path; *p; ++p) {
        if (*p == L'\\' || *p == L'/') {
            base = p + 1;
        }
    }
    return (_wcsicmp(base, L"CredentialUIBroker.exe") == 0);
}

inline bool is_exe_basename_security_or_lock_ui(const wchar_t* path) {
    if (is_exe_basename_lock_cover(path)) return true;
    if (is_exe_basename_credential_ui(path)) return true;
    if (!path || !*path) return false;
    const wchar_t* base = path;
    for (const wchar_t* p = path; *p; ++p) {
        if (*p == L'\\' || *p == L'/') {
            base = p + 1;
        }
    }
    return (_wcsicmp(base, L"consent.exe") == 0);
}

inline bool is_credential_ui_class_w(const wchar_t* cls) {
    if (!cls || !*cls) return false;
    return (_wcsicmp(cls, L"Credential Dialog Xaml Host") == 0);
}

inline bool is_security_or_lock_ui_class_w(const wchar_t* cls) {
    if (is_credential_ui_class_w(cls)) return true;
    if (!cls || !*cls) return false;
    return (_wcsicmp(cls, L"LogonUI Logon Window") == 0);
}

inline bool is_hwnd_credential_ui(HWND hw) {
    if (!hw || !IsWindow(hw)) return false;
    wchar_t clsBuf[96]{};
    if (GetClassNameW(hw, clsBuf, ARRAYSIZE(clsBuf)) > 0 &&
        is_credential_ui_class_w(clsBuf)) {
        return true;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hw, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) return false;
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return false;
    wchar_t exePath[MAX_PATH * 2]{};
    DWORD cch = ARRAYSIZE(exePath);
    bool match = false;
    if (QueryFullProcessImageNameW(hProc, 0, exePath, &cch)) {
        match = is_exe_basename_credential_ui(exePath);
    }
    CloseHandle(hProc);
    return match;
}

inline bool is_hwnd_security_or_lock_ui(HWND hw) {
    if (!hw || !IsWindow(hw)) return false;
    wchar_t clsBuf[96]{};
    if (GetClassNameW(hw, clsBuf, ARRAYSIZE(clsBuf)) > 0 &&
        is_security_or_lock_ui_class_w(clsBuf)) {
        return true;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hw, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) return false;
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return false;
    wchar_t exePath[MAX_PATH * 2]{};
    DWORD cch = ARRAYSIZE(exePath);
    bool match = false;
    if (QueryFullProcessImageNameW(hProc, 0, exePath, &cch)) {
        match = is_exe_basename_security_or_lock_ui(exePath);
    }
    CloseHandle(hProc);
    if (match) return true;
    return is_hwnd_default_desktop_security_prompt(hw, false);
}

inline bool is_default_interactive_desktop_name(const std::wstring& deskName) {
    return !deskName.empty() && _wcsicmp(deskName.c_str(), L"Default") == 0;
}

inline bool is_hwnd_on_current_thread_desktop(HWND hw) {
    if (!hw || !IsWindow(hw)) return false;
    HWND root = GetAncestor(hw, GA_ROOT);
    if (!root) root = hw;
    HDESK curDesk = GetThreadDesktop(GetCurrentThreadId());
    if (!curDesk) return false;
    struct SearchCtx {
        HWND target;
        bool found;
    } ctx{ root, false };
    EnumDesktopWindows(curDesk, [](HWND cand, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<SearchCtx*>(lp);
        if (cand == c->target) {
            c->found = true;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

inline bool is_hwnd_uncloaked_lock_cover(HWND hw) {
    if (!hw || !IsWindow(hw) || !IsWindowVisible(hw) || IsIconic(hw)) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hw, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }
    RECT rc{};
    if (!GetWindowRect(hw, &rc) || (rc.right - rc.left) < 400 || (rc.bottom - rc.top) < 300) {
        return false;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hw, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) return false;
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return false;
    wchar_t exePath[MAX_PATH * 2]{};
    DWORD cch = ARRAYSIZE(exePath);
    bool match = false;
    if (QueryFullProcessImageNameW(hProc, 0, exePath, &cch)) {
        match = is_exe_basename_lock_cover(exePath);
    }
    CloseHandle(hProc);
    return match;
}

inline bool is_lock_cover_active_on_current_thread_desktop() {
    HWND fg = GetForegroundWindow();
    if (fg) {
        if (is_hwnd_uncloaked_lock_cover(fg)) return true;
        HWND root = GetAncestor(fg, GA_ROOT);
        if (root && root != fg && is_hwnd_uncloaked_lock_cover(root)) return true;
    }
    // Fallback for transient null foreground while lock/wake focus settles.
    const wchar_t* kClasses[] = { L"Windows.UI.Core.CoreWindow", L"ApplicationFrameWindow", L"LogonUI Logon Window" };
    for (const wchar_t* cls : kClasses) {
        HWND cur = nullptr;
        for (int i = 0; i < 32; ++i) {
            cur = FindWindowExW(nullptr, cur, cls, nullptr);
            if (!cur) break;
            if (is_hwnd_uncloaked_lock_cover(cur)) return true;
        }
    }
    return false;
}

inline bool is_hwnd_uncloaked_default_desktop_security_prompt(HWND hw) {
    if (!hw || !IsWindow(hw) || !IsWindowVisible(hw) || IsIconic(hw)) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hw, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }
    RECT rc{};
    if (!GetWindowRect(hw, &rc) || (rc.right - rc.left) < 120 || (rc.bottom - rc.top) < 80) {
        return false;
    }
    return is_hwnd_default_desktop_security_prompt(hw, false) || is_hwnd_credential_ui(hw);
}

inline HWND find_active_default_desktop_security_prompt_hwnd() {
    HWND fg = GetForegroundWindow();
    if (fg) {
        if (is_hwnd_uncloaked_default_desktop_security_prompt(fg)) return fg;
        HWND root = GetAncestor(fg, GA_ROOT);
        if (root && root != fg && is_hwnd_uncloaked_default_desktop_security_prompt(root)) return root;
    }
    HDESK curDesk = GetThreadDesktop(GetCurrentThreadId());
    if (!curDesk) return nullptr;
    struct ScanCtx {
        int checkedVisible = 0;
        HWND found = nullptr;
    } ctx{};
    EnumDesktopWindows(curDesk, [](HWND cand, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<ScanCtx*>(lp);
        if (!IsWindowVisible(cand) || IsIconic(cand)) return TRUE;
        if (c->checkedVisible >= 80) return FALSE;
        ++c->checkedVisible;
        if (is_hwnd_uncloaked_default_desktop_security_prompt(cand)) {
            c->found = cand;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

inline bool is_default_desktop_security_prompt_active_on_current_thread_desktop() {
    return find_active_default_desktop_security_prompt_hwnd() != nullptr;
}

struct SysBridgeDesktopPollState {
    bool isActive = false;
    int consecutiveDefaultTicks = 0;
    int consecutiveFailTicks = 0;

    bool step(
        bool queryOk,
        DWORD err,
        bool queriedIsSecure,
        const std::wstring& queriedName,
        std::wstring& ioActiveDeskName
    ) {
        if (queryOk && queriedIsSecure) {
            consecutiveDefaultTicks = 0;
            consecutiveFailTicks = 0;
            ioActiveDeskName = queriedName.empty() ? L"Winlogon" : queriedName;
            isActive = true;
            return true;
        }
        if (queryOk && !queriedIsSecure) {
            consecutiveFailTicks = 0;
            if (isActive) {
                ++consecutiveDefaultTicks;
                if (consecutiveDefaultTicks >= 2) {
                    isActive = false;
                    consecutiveDefaultTicks = 0;
                    ioActiveDeskName.clear();
                }
            }
            return isActive;
        }
        // !queryOk: OpenInputDesktop transiently returned NULL (e.g., during DXGI / LockWorkStation transition).
        consecutiveDefaultTicks = 0;
        ++consecutiveFailTicks;
        if (isActive) {
            if (err != ERROR_ACCESS_DENIED && consecutiveFailTicks > 160) {
                isActive = false;
                consecutiveFailTicks = 0;
                ioActiveDeskName.clear();
            }
            return isActive;
        }
        if (err == ERROR_ACCESS_DENIED && consecutiveFailTicks >= 2) {
            isActive = true;
            ioActiveDeskName = L"Winlogon";
            return true;
        }
        return false;
    }
};

inline bool verify_and_open_pipe_client(HANDLE hPipe, HANDLE& outClientProc, ULONG* outClientPid = nullptr) {
    outClientProc = nullptr;
    if (outClientPid) *outClientPid = 0;
    ULONG clientPid = 0;
    if (!GetNamedPipeClientProcessId(hPipe, &clientPid) || clientPid == 0) {
        return false;
    }
    DWORD clientSid = 0;
    DWORD selfSid = 0;
    if (!ProcessIdToSessionId(clientPid, &clientSid) ||
        !ProcessIdToSessionId(GetCurrentProcessId(), &selfSid) ||
        clientSid != selfSid) {
        return false;
    }
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_DUP_HANDLE | SYNCHRONIZE, FALSE, clientPid);
    if (!hProc) {
        return false;
    }
    wchar_t clientPath[MAX_PATH * 2]{};
    DWORD clientCch = ARRAYSIZE(clientPath);
    wchar_t selfPath[MAX_PATH * 2]{};
    DWORD selfCch = ARRAYSIZE(selfPath);
    bool match = QueryFullProcessImageNameW(hProc, 0, clientPath, &clientCch) &&
                 QueryFullProcessImageNameW(GetCurrentProcess(), 0, selfPath, &selfCch) &&
                 (_wcsicmp(clientPath, selfPath) == 0);
    if (!match) {
        if (HostLogger::instance().should_log_throttled("sys_pipe_reject:" + std::to_string(clientPid), 5000)) {
            DESK2XR_LOG_WARN("[sys_bridge] Pipe client rejected (pid=%lu exe=%s)",
                             static_cast<unsigned long>(clientPid), wide_to_utf8(clientPath).c_str());
        }
        CloseHandle(hProc);
        return false;
    }
    outClientProc = hProc;
    if (outClientPid) *outClientPid = clientPid;
    return true;
}

inline void enable_privilege_on_process_token(HANDLE hTok, const wchar_t* privName) {
    TOKEN_PRIVILEGES tp{};
    if (LookupPrivilegeValueW(nullptr, privName, &tp.Privileges[0].Luid)) {
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(hTok, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    }
}

inline bool launch_uiaccess_blackout_for_client(HANDLE hClientProc, ULONG clientPid) {
    if (!hClientProc || clientPid == 0) return false;

    wchar_t selfPath[MAX_PATH * 2]{};
    DWORD n = GetModuleFileNameW(nullptr, selfPath, ARRAYSIZE(selfPath));
    if (n == 0 || n >= ARRAYSIZE(selfPath)) return false;

    HANDLE hSelfTok = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hSelfTok)) {
        enable_privilege_on_process_token(hSelfTok, L"SeTcbPrivilege");
        enable_privilege_on_process_token(hSelfTok, L"SeAssignPrimaryTokenPrivilege");
        enable_privilege_on_process_token(hSelfTok, L"SeIncreaseQuotaPrivilege");
        CloseHandle(hSelfTok);
    }

    HANDLE hUserTok = nullptr;
    if (!OpenProcessToken(hClientProc, TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY | TOKEN_QUERY, &hUserTok)) {
        DESK2XR_LOG_WARN("[sys_bridge] OpenProcessToken(client pid=%lu) failed err=%lu",
                         static_cast<unsigned long>(clientPid), GetLastError());
        return false;
    }

    HANDLE hUiTok = nullptr;
    BOOL dupOk = DuplicateTokenEx(hUserTok, MAXIMUM_ALLOWED, nullptr, SecurityImpersonation, TokenPrimary, &hUiTok);
    DWORD dupErr = GetLastError();
    CloseHandle(hUserTok);
    if (!dupOk || !hUiTok) {
        DESK2XR_LOG_WARN("[sys_bridge] DuplicateTokenEx(client pid=%lu) failed err=%lu",
                         static_cast<unsigned long>(clientPid), dupErr);
        return false;
    }

    DWORD uiAccess = 1;
    if (!SetTokenInformation(hUiTok, TokenUIAccess, &uiAccess, sizeof(uiAccess))) {
        DESK2XR_LOG_WARN("[sys_bridge] SetTokenInformation(TokenUIAccess) failed err=%lu", GetLastError());
        CloseHandle(hUiTok);
        return false;
    }

    std::wstring cmdLine = L"\"" + std::wstring(selfPath, n) + L"\" --uiaccess-blackout " +
                           std::to_wstring(static_cast<unsigned long>(clientPid));
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    wchar_t desk[] = L"winsta0\\default";
    si.lpDesktop = desk;
    PROCESS_INFORMATION pi{};
    BOOL launched = CreateProcessAsUserW(
        hUiTok, selfPath, cmdLine.data(), nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi
    );
    DWORD createErr = GetLastError();
    CloseHandle(hUiTok);
    if (!launched) {
        DESK2XR_LOG_WARN("[sys_bridge] CreateProcessAsUserW(--uiaccess-blackout) failed err=%lu", createErr);
        return false;
    }
    DESK2XR_LOG_INFO("[sys_bridge] Launched uiaccess-blackout helper for host pid=%lu (helper_pid=%lu)",
                     static_cast<unsigned long>(clientPid), static_cast<unsigned long>(pi.dwProcessId));
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

inline bool launch_uiaccess_input_hook_for_client(HANDLE hClientProc, ULONG clientPid) {
    if (!hClientProc || clientPid == 0) return false;

    wchar_t selfPath[MAX_PATH * 2]{};
    DWORD n = GetModuleFileNameW(nullptr, selfPath, ARRAYSIZE(selfPath));
    if (n == 0 || n >= ARRAYSIZE(selfPath)) return false;

    HANDLE hSelfTok = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hSelfTok)) {
        enable_privilege_on_process_token(hSelfTok, L"SeTcbPrivilege");
        enable_privilege_on_process_token(hSelfTok, L"SeAssignPrimaryTokenPrivilege");
        enable_privilege_on_process_token(hSelfTok, L"SeIncreaseQuotaPrivilege");
        CloseHandle(hSelfTok);
    }

    HANDLE hUserTok = nullptr;
    if (!OpenProcessToken(hClientProc, TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY | TOKEN_QUERY, &hUserTok)) {
        DESK2XR_LOG_WARN("[sys_bridge] OpenProcessToken(input-hook client pid=%lu) failed err=%lu",
                         static_cast<unsigned long>(clientPid), GetLastError());
        return false;
    }

    HANDLE hUiTok = nullptr;
    BOOL dupOk = DuplicateTokenEx(hUserTok, MAXIMUM_ALLOWED, nullptr, SecurityImpersonation, TokenPrimary, &hUiTok);
    DWORD dupErr = GetLastError();
    CloseHandle(hUserTok);
    if (!dupOk || !hUiTok) {
        DESK2XR_LOG_WARN("[sys_bridge] DuplicateTokenEx(input-hook client pid=%lu) failed err=%lu",
                         static_cast<unsigned long>(clientPid), dupErr);
        return false;
    }

    DWORD uiAccess = 1;
    if (!SetTokenInformation(hUiTok, TokenUIAccess, &uiAccess, sizeof(uiAccess))) {
        DESK2XR_LOG_WARN("[sys_bridge] SetTokenInformation(TokenUIAccess for input-hook) failed err=%lu", GetLastError());
        CloseHandle(hUiTok);
        return false;
    }

    SID_IDENTIFIER_AUTHORITY sia = SECURITY_MANDATORY_LABEL_AUTHORITY;
    PSID highSid = nullptr;
    if (AllocateAndInitializeSid(&sia, 1, SECURITY_MANDATORY_HIGH_RID, 0, 0, 0, 0, 0, 0, 0, &highSid) && highSid) {
        DWORD sidLen = GetLengthSid(highSid);
        std::vector<uint8_t> tmlBuf(sizeof(TOKEN_MANDATORY_LABEL) + sidLen, 0u);
        auto* tml = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(tmlBuf.data());
        tml->Label.Attributes = SE_GROUP_INTEGRITY;
        PSID sidCopy = reinterpret_cast<PSID>(tmlBuf.data() + sizeof(TOKEN_MANDATORY_LABEL));
        CopySid(sidLen, sidCopy, highSid);
        tml->Label.Sid = sidCopy;
        if (!SetTokenInformation(hUiTok, TokenIntegrityLevel, tml, static_cast<DWORD>(tmlBuf.size()))) {
            DESK2XR_LOG_WARN("[sys_bridge] SetTokenInformation(TokenIntegrityLevel=HIGH for input-hook) failed err=%lu",
                             GetLastError());
        }
        FreeSid(highSid);
    }

    std::wstring cmdLine = L"\"" + std::wstring(selfPath, n) + L"\" --uiaccess-input-hook " +
                           std::to_wstring(static_cast<unsigned long>(clientPid));
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    wchar_t desk[] = L"winsta0\\default";
    si.lpDesktop = desk;
    PROCESS_INFORMATION pi{};
    BOOL launched = CreateProcessAsUserW(
        hUiTok, selfPath, cmdLine.data(), nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi
    );
    DWORD createErr = GetLastError();
    CloseHandle(hUiTok);
    if (!launched) {
        DESK2XR_LOG_WARN("[sys_bridge] CreateProcessAsUserW(--uiaccess-input-hook) failed err=%lu", createErr);
        return false;
    }
    DESK2XR_LOG_INFO("[sys_bridge] Launched uiaccess-input-hook helper for host pid=%lu (helper_pid=%lu)",
                     static_cast<unsigned long>(clientPid), static_cast<unsigned long>(pi.dwProcessId));
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

inline RECT query_hwnd_visible_rect(HWND hw) {
    RECT rc{};
    if (!hw || !IsWindow(hw)) return rc;
    if (FAILED(DwmGetWindowAttribute(hw, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)))) {
        GetWindowRect(hw, &rc);
    }
    return rc;
}

inline bool is_non_occluding_system_or_overlay_hwnd(HWND hw) {
    if (!hw || !IsWindow(hw) || !IsWindowVisible(hw) || IsIconic(hw)) return true;
    if (is_hwnd_security_or_lock_ui(hw)) return true;
    const LONG_PTR exStyle = GetWindowLongPtrW(hw, GWL_EXSTYLE);
    if ((exStyle & (WS_EX_LAYERED | WS_EX_TRANSPARENT)) == (WS_EX_LAYERED | WS_EX_TRANSPARENT)) {
        return true;
    }
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hw, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return true;
    }
    wchar_t clsBuf[96]{};
    if (GetClassNameW(hw, clsBuf, ARRAYSIZE(clsBuf)) > 0) {
        if (_wcsicmp(clsBuf, L"Shell_TrayWnd") == 0 ||
            _wcsicmp(clsBuf, L"Shell_SecondaryTrayWnd") == 0 ||
            _wcsicmp(clsBuf, L"Progman") == 0 ||
            _wcsicmp(clsBuf, L"WorkerW") == 0 ||
            _wcsicmp(clsBuf, L"Windows.UI.Core.CoreWindow") == 0 ||
            _wcsicmp(clsBuf, L"XamlExplorerHostIslandWindow") == 0 ||
            _wcsicmp(clsBuf, L"TopLevelWindowForOverflowXamlIsland") == 0 ||
            _wcsicmp(clsBuf, L"ForegroundStaging") == 0 ||
            _wcsicmp(clsBuf, L"IME") == 0 ||
            _wcsicmp(clsBuf, L"MSCTFIME UI") == 0 ||
            _wcsicmp(clsBuf, L"tooltips_class32") == 0 ||
            _wcsicmp(clsBuf, L"CursorWindow") == 0 ||
            _wcsicmp(clsBuf, L"LogonUI Logon Window") == 0 ||
            _wcsicmp(clsBuf, L"Credential Dialog Xaml Host") == 0 ||
            _wcsicmp(clsBuf, L"Desk2XRPhysicalBlackoutWnd") == 0 ||
            _wcsicmp(clsBuf, L"Desk2XR_BlackoutOverlay") == 0 ||
            _wcsicmp(clsBuf, L"Desk2XR_HandwritingCanvas") == 0 ||
            _wcsicmp(clsBuf, L"Desk2XR_StagingOpaqueBarrier") == 0 ||
            _wcsicmp(clsBuf, L"Desk2XRImeCaptureWnd") == 0) {
            return true;
        }
    }
    return false;
}

inline bool does_hwnd_belong_to_focus_root(HWND cand, HWND rootTarget) {
    if (!cand || !rootTarget || !IsWindow(cand) || !IsWindow(rootTarget)) return false;
    if (cand == rootTarget) return true;
    HWND candRoot = GetAncestor(cand, GA_ROOT);
    if (!candRoot) candRoot = cand;
    if (candRoot == rootTarget) return true;
    HWND cur = candRoot;
    HWND ultimateOwner = nullptr;
    for (int d = 0; d < 8 && cur; ++d) {
        HWND owner = GetWindow(cur, GW_OWNER);
        if (!owner) break;
        HWND ownerRoot = GetAncestor(owner, GA_ROOT);
        if (!ownerRoot) ownerRoot = owner;
        if (owner == rootTarget || ownerRoot == rootTarget) return true;
        ultimateOwner = ownerRoot;
        cur = ownerRoot;
    }
    if (ultimateOwner && ultimateOwner != rootTarget) {
        return false;
    }
    if (GetAncestor(candRoot, GA_ROOTOWNER) == rootTarget) return true;

    DWORD candPid = 0;
    DWORD targetPid = 0;
    GetWindowThreadProcessId(candRoot, &candPid);
    GetWindowThreadProcessId(rootTarget, &targetPid);
    if (candPid != 0 && candPid == targetPid) {
        wchar_t clsBuf[96]{};
        if (GetClassNameW(candRoot, clsBuf, ARRAYSIZE(clsBuf)) > 0) {
            if (_wcsicmp(clsBuf, L"#32768") == 0 ||
                _wcsicmp(clsBuf, L"ComboLBox") == 0 ||
                _wcsicmp(clsBuf, L"Auto-Suggest Dropdown") == 0 ||
                _wcsicmp(clsBuf, L"tooltips_class32") == 0 ||
                _wcsicmp(clsBuf, L"Xaml_WindowedPopupClass") == 0 ||
                _wcsicmp(clsBuf, L"PopupHost") == 0 ||
                _wcsicmp(clsBuf, L"Microsoft.UI.Content.PopupWindowSiteBridge") == 0) {
                return true;
            }
        }
        const LONG_PTR style = GetWindowLongPtrW(candRoot, GWL_STYLE);
        const LONG_PTR exStyle = GetWindowLongPtrW(candRoot, GWL_EXSTYLE);
        if (((exStyle & WS_EX_APPWINDOW) == 0) &&
            ((style & WS_CAPTION) != WS_CAPTION) &&
            (((style & WS_POPUP) != 0) ||
             ((exStyle & WS_EX_TOOLWINDOW) != 0) ||
             ((exStyle & WS_EX_NOACTIVATE) != 0))) {
            return true;
        }
    }
    return false;
}

inline bool is_hwnd_above_target_in_z_order(HWND cand, HWND focusHwnd, HWND targetRoot) {
    if (!cand || !IsWindow(cand)) return false;
    bool seenCand = false;
    int steps = 0;
    for (HWND cur = GetTopWindow(nullptr); cur && steps < 512; cur = GetWindow(cur, GW_HWNDNEXT), ++steps) {
        if (cur == focusHwnd || cur == targetRoot) return seenCand;
        if (cur == cand) seenCand = true;
    }
    return false;
}

inline bool find_non_overlapping_relocate_pos(
    HWND occ,
    const RECT& protectRc,
    HMONITOR focusMon,
    int& outX,
    int& outY
) {
    RECT occOuter{};
    if (!GetWindowRect(occ, &occOuter)) return false;
    const RECT occVis = query_hwnd_visible_rect(occ);
    const int ow = std::max<int>(1, static_cast<int>(occVis.right - occVis.left));
    const int oh = std::max<int>(1, static_cast<int>(occVis.bottom - occVis.top));
    const int dxLeft = static_cast<int>(occOuter.left - occVis.left);
    const int dyTop = static_cast<int>(occOuter.top - occVis.top);

    std::vector<std::pair<HMONITOR, RECT>> works;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hm, HDC, LPRECT, LPARAM lp) -> BOOL {
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(hm, &mi) && mi.rcWork.right > mi.rcWork.left && mi.rcWork.bottom > mi.rcWork.top) {
            reinterpret_cast<std::vector<std::pair<HMONITOR, RECT>>*>(lp)->emplace_back(hm, mi.rcWork);
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&works));

    // Prefer another active monitor that does not contain the focused window.
    for (const auto& [hm, wr] : works) {
        if (hm == focusMon) continue;
        RECT cand{ wr.left, wr.top, wr.left + ow, wr.top + oh };
        RECT inter{};
        if (!IntersectRect(&inter, &cand, &protectRc)) {
            outX = static_cast<int>(wr.left) + dxLeft;
            outY = static_cast<int>(wr.top) + dyTop;
            return true;
        }
    }
    // Fall back to a non-overlapping free region on the same monitor if one fits.
    for (const auto& [hm, wr] : works) {
        if (hm != focusMon) continue;
        const int maxX = static_cast<int>(wr.right) - ow;
        const int maxY = static_cast<int>(wr.bottom) - oh;
        const int cands[4][2] = {
            { static_cast<int>(protectRc.right) + 8, static_cast<int>(wr.top) },
            { static_cast<int>(protectRc.left) - ow - 8, static_cast<int>(wr.top) },
            { static_cast<int>(wr.left), static_cast<int>(protectRc.bottom) + 8 },
            { static_cast<int>(wr.left), static_cast<int>(protectRc.top) - oh - 8 },
        };
        for (const auto& c : cands) {
            if (c[0] < wr.left || c[0] > maxX || c[1] < wr.top || c[1] > maxY) continue;
            RECT cand{ c[0], c[1], c[0] + ow, c[1] + oh };
            RECT inter{};
            if (!IntersectRect(&inter, &cand, &protectRc)) {
                outX = c[0] + dxLeft;
                outY = c[1] + dyTop;
                return true;
            }
        }
    }
    return false;
}

inline void demote_occluding_topmost_above_target(
    HWND focusHwnd,
    bool minimizeStubbornPostRaise,
    const std::vector<HWND>* protectedStreamHwnds = nullptr
) {
    if (!focusHwnd || !IsWindow(focusHwnd)) return;
    HWND targetRoot = GetAncestor(focusHwnd, GA_ROOT);
    if (!targetRoot) targetRoot = focusHwnd;
    if (!is_hwnd_on_current_thread_desktop(targetRoot)) return;
    if (is_hwnd_security_or_lock_ui(targetRoot)) return;
    HWND ultimateOwner = targetRoot;
    for (int d = 0; d < 8 && ultimateOwner; ++d) {
        HWND ow = GetWindow(ultimateOwner, GW_OWNER);
        if (!ow || !IsWindow(ow) || !IsWindowVisible(ow)) break;
        HWND owRoot = GetAncestor(ow, GA_ROOT);
        ultimateOwner = owRoot ? owRoot : ow;
    }

    RECT protectRc = query_hwnd_visible_rect(targetRoot);
    if (ultimateOwner && ultimateOwner != targetRoot && IsWindowVisible(ultimateOwner) && !IsIconic(ultimateOwner)) {
        RECT ownerRc = query_hwnd_visible_rect(ultimateOwner);
        if ((ownerRc.right - ownerRc.left) > 4 && (ownerRc.bottom - ownerRc.top) > 4) {
            RECT uRc{};
            UnionRect(&uRc, &protectRc, &ownerRc);
            protectRc = uRc;
        }
    }
    if ((protectRc.right - protectRc.left) <= 4 || (protectRc.bottom - protectRc.top) <= 4) {
        return;
    }

    const bool targetIsTopmost = ((GetWindowLongPtrW(targetRoot, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
    std::vector<HWND> occluders;
    bool foundTargetInZWalk = false;
    int steps = 0;
    for (HWND cur = GetTopWindow(nullptr); cur && steps < 512; cur = GetWindow(cur, GW_HWNDNEXT), ++steps) {
        if (cur == focusHwnd || cur == targetRoot) {
            foundTargetInZWalk = true;
            break;
        }
        if (is_non_occluding_system_or_overlay_hwnd(cur)) continue;
        if (does_hwnd_belong_to_focus_root(cur, targetRoot)) continue;
        if (ultimateOwner != targetRoot && does_hwnd_belong_to_focus_root(cur, ultimateOwner)) continue;
        RECT curRc = query_hwnd_visible_rect(cur);
        RECT inter{};
        if (!IntersectRect(&inter, &curRc, &protectRc)) continue;
        occluders.push_back(cur);
    }
    if (!foundTargetInZWalk) {
        return;
    }

    auto isProtected = [&](HWND hw) -> bool {
        if (!protectedStreamHwnds || protectedStreamHwnds->empty()) return false;
        HWND r = GetAncestor(hw, GA_ROOT);
        if (!r) r = hw;
        for (HWND p : *protectedStreamHwnds) {
            if (p && (p == hw || p == r)) return true;
        }
        return false;
    };
    HMONITOR focusMon = MonitorFromWindow(targetRoot, MONITOR_DEFAULTTONEAREST);

    for (HWND occ : occluders) {
        if (!IsWindow(occ) || IsIconic(occ)) continue;
        const bool occIsTopmost = ((GetWindowLongPtrW(occ, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
        if (!minimizeStubbornPostRaise) {
            if (!targetIsTopmost && occIsTopmost) {
                SetWindowPos(occ, HWND_NOTOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
            }
        } else {
            if (!targetIsTopmost && occIsTopmost) {
                SetWindowPos(occ, HWND_NOTOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                SetWindowPos(focusHwnd, HWND_TOP, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
            if (is_hwnd_above_target_in_z_order(occ, focusHwnd, targetRoot)) {
                wchar_t clsBuf[64]{};
                GetClassNameW(occ, clsBuf, ARRAYSIZE(clsBuf));
                if (isProtected(occ)) {
                    int dstX = 0, dstY = 0;
                    if (find_non_overlapping_relocate_pos(occ, protectRc, focusMon, dstX, dstY)) {
                        const UINT asyncFlag = IsHungAppWindow(occ) ? SWP_ASYNCWINDOWPOS : 0u;
                        SetWindowPos(occ, nullptr, dstX, dstY, 0, 0,
                                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | asyncFlag);
                        if (HostLogger::instance().should_log_throttled("sys_reloc_occ:" + std::to_string(reinterpret_cast<uintptr_t>(occ)), 1500)) {
                            DESK2XR_LOG_INFO("[sys_bridge] Relocated protected streamed occluder hwnd=0x%llX cls='%s' to (%d,%d) instead of minimizing",
                                             static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(occ)),
                                             wide_to_utf8(clsBuf).c_str(), dstX, dstY);
                        }
                        continue;
                    }
                    if (HostLogger::instance().should_log_throttled("sys_min_protected_occ:" + std::to_string(reinterpret_cast<uintptr_t>(occ)), 2000)) {
                        DESK2XR_LOG_INFO("[sys_bridge] No free monitor/region for protected topmost occluder hwnd=0x%llX cls='%s'; minimizing to prevent click absorption",
                                         static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(occ)),
                                         wide_to_utf8(clsBuf).c_str());
                    }
                }
                ShowWindowAsync(occ, SW_MINIMIZE);
                if (HostLogger::instance().should_log_throttled("sys_min_occ:" + std::to_string(reinterpret_cast<uintptr_t>(occ)), 1500)) {
                    DESK2XR_LOG_INFO("[sys_bridge] Minimized stubborn occluder hwnd=0x%llX cls='%s' above target=0x%llX (likely ZBID_UIACCESS/elevated topmost)",
                                     static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(occ)),
                                     wide_to_utf8(clsBuf).c_str(),
                                     static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(targetRoot)));
                }
            }
        }
    }
}

class DesktopInputDispatcher {
public:
    ~DesktopInputDispatcher() { stop(); }

    void stop() {
        std::thread toJoin;
        {
            std::lock_guard<std::mutex> lk(m_execMtx);
            stop_worker_locked(toJoin);
        }
        if (toJoin.joinable()) toJoin.join();
    }

    bool dispatch(const SysInputMsg& msg) {
        std::lock_guard<std::mutex> execLk(m_execMtx);
        std::wstring curDesk;
        bool isSec = false;
        query_current_input_desktop_name(curDesk, isSec);

        if (!m_workerThread.joinable() || (!curDesk.empty() && _wcsicmp(curDesk.c_str(), m_workerDesk.c_str()) != 0)) {
            std::thread oldThread;
            stop_worker_locked(oldThread);
            if (oldThread.joinable()) oldThread.join();
            start_worker_locked(curDesk);
        }

        auto runOnce = [&]() -> std::pair<bool, bool> {
            std::unique_lock<std::mutex> lk(m_mtx);
            m_req = msg;
            m_hasReq = true;
            m_done = false;
            m_resultAck = false;
            m_needReattach = false;
            m_cvReq.notify_one();
            m_cvDone.wait(lk, [&]() { return m_done || m_workerStop; });
            return { m_resultAck, m_needReattach };
        };

        auto [ack, needReattach] = runOnce();
        if (needReattach) {
            std::thread oldThread;
            stop_worker_locked(oldThread);
            if (oldThread.joinable()) oldThread.join();
            query_current_input_desktop_name(curDesk, isSec);
            start_worker_locked(curDesk);
            ack = runOnce().first;
        }
        return ack;
    }

private:
    void stop_worker_locked(std::thread& outThread) {
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_workerStop = true;
            m_hasReq = false;
            m_cvReq.notify_all();
        }
        if (m_workerThread.joinable()) {
            outThread = std::move(m_workerThread);
        }
    }

    void start_worker_locked(const std::wstring& deskName) {
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_workerStop = false;
            m_hasReq = false;
            m_done = false;
            m_workerDesk = deskName;
        }
        m_workerThread = std::thread([this]() { worker_loop(); });
    }

    void worker_loop() {
        std::wstring attachedDesk;
        attach_thread_to_input_desktop(&attachedDesk);

        for (;;) {
            SysInputMsg req{};
            {
                std::unique_lock<std::mutex> lk(m_mtx);
                m_cvReq.wait(lk, [&]() { return m_workerStop || m_hasReq; });
                if (m_workerStop) {
                    m_done = true;
                    m_cvDone.notify_all();
                    break;
                }
                req = m_req;
                m_hasReq = false;
            }

            std::wstring curDesk;
            bool okAck = false;
            bool reattachNeeded = false;
            if (!attach_thread_to_input_desktop(&curDesk)) {
                reattachNeeded = true;
            } else if (!attachedDesk.empty() && !curDesk.empty() &&
                       _wcsicmp(attachedDesk.c_str(), curDesk.c_str()) != 0) {
                reattachNeeded = true;
            } else {
                attachedDesk = curDesk;
                if (req.cmd == 1 && req.count >= 1 && req.count <= 8) {
                    UINT sent = SendInput(req.count, req.inputs, sizeof(INPUT));
                    okAck = (sent > 0);
                    if (!okAck && HostLogger::instance().should_log_throttled("sys_sendinput_fail", 2000)) {
                        DESK2XR_LOG_WARN("[sys_bridge] SendInput failed (count=%u err=%lu desk=%s)",
                                         req.count, GetLastError(), wide_to_utf8(curDesk).c_str());
                    }
                } else if (req.cmd == 2 && req.hwndVal != 0) {
                    HWND hw = reinterpret_cast<HWND>(static_cast<uintptr_t>(req.hwndVal));
                    const bool secureOrLocked = !is_default_interactive_desktop_name(curDesk) ||
                                                is_lock_cover_active_on_current_thread_desktop() ||
                                                is_default_desktop_security_prompt_active_on_current_thread_desktop();
                    if (secureOrLocked) {
                        if (HostLogger::instance().should_log_throttled("sys_focus_blocked_secure", 2000)) {
                            DESK2XR_LOG_INFO("[sys_bridge] Blocked focus cmd=2 for hwnd=0x%llX during secure/lock desktop (desk=%s)",
                                             static_cast<unsigned long long>(req.hwndVal),
                                             wide_to_utf8(curDesk).c_str());
                        }
                    } else if (IsWindow(hw) && is_hwnd_on_current_thread_desktop(hw) && !is_hwnd_security_or_lock_ui(hw)) {
                        HWND targetRoot = GetAncestor(hw, GA_ROOT);
                        if (!targetRoot) targetRoot = hw;
                        if (!is_hwnd_security_or_lock_ui(targetRoot)) {
                        HWND ultimateOwner = targetRoot;
                        for (int d = 0; d < 8 && ultimateOwner; ++d) {
                            HWND ow = GetWindow(ultimateOwner, GW_OWNER);
                            if (!ow || !IsWindow(ow) || !IsWindowVisible(ow)) break;
                            HWND owRoot = GetAncestor(ow, GA_ROOT);
                            ultimateOwner = owRoot ? owRoot : ow;
                        }
                        if (IsIconic(targetRoot)) {
                            ShowWindowAsync(targetRoot, SW_RESTORE);
                        }
                        if (hw != targetRoot && IsIconic(hw)) {
                            ShowWindowAsync(hw, SW_RESTORE);
                        }
                        for (int waitIdx = 0; waitIdx < 9 && IsIconic(targetRoot); ++waitIdx) {
                            Sleep(5);
                        }
                        std::vector<HWND> protectedHwnds;
                        if (req.count > 0) {
                            const uint32_t cnt = std::min<uint32_t>(req.count, 16u);
                            const uint8_t* raw = reinterpret_cast<const uint8_t*>(req.inputs);
                            protectedHwnds.reserve(cnt);
                            for (uint32_t i = 0; i < cnt; ++i) {
                                uint64_t hv = 0;
                                std::memcpy(&hv, raw + static_cast<size_t>(i) * sizeof(uint64_t), sizeof(uint64_t));
                                if (hv != 0) protectedHwnds.push_back(reinterpret_cast<HWND>(static_cast<uintptr_t>(hv)));
                            }
                        }
                        demote_occluding_topmost_above_target(hw, /*minimizeStubbornPostRaise=*/false, &protectedHwnds);
                        HWND fg = GetForegroundWindow();
                        const DWORD myTid = GetCurrentThreadId();
                        const DWORD fgTid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
                        const DWORD hwTid = GetWindowThreadProcessId(hw, nullptr);
                        const bool attFg = (fgTid != 0 && fgTid != myTid) && (AttachThreadInput(myTid, fgTid, TRUE) != FALSE);
                        const bool attHw = (hwTid != 0 && hwTid != myTid && hwTid != fgTid) && (AttachThreadInput(myTid, hwTid, TRUE) != FALSE);
                        AllowSetForegroundWindow(ASFW_ANY);
                        if (ultimateOwner && ultimateOwner != hw && IsWindow(ultimateOwner)) {
                            SetWindowPos(ultimateOwner, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                        }
                        if (targetRoot && targetRoot != hw && IsWindow(targetRoot)) {
                            SetWindowPos(targetRoot, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                        }
                        BringWindowToTop(hw);
                        SetWindowPos(hw, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
                        SetForegroundWindow(hw);
                        SetActiveWindow(hw);
                        HWND curFg = GetForegroundWindow();
                        if (curFg != hw && GetAncestor(curFg, GA_ROOT) != hw) {
                            INPUT unlockInp{};
                            unlockInp.type = INPUT_MOUSE;
                            unlockInp.mi.dwFlags = MOUSEEVENTF_MOVE;
                            SendInput(1, &unlockInp, sizeof(INPUT));
                            BringWindowToTop(hw);
                            SetWindowPos(hw, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
                            SetForegroundWindow(hw);
                            SetActiveWindow(hw);
                        }
                        if (attHw) AttachThreadInput(myTid, hwTid, FALSE);
                        if (attFg) AttachThreadInput(myTid, fgTid, FALSE);
                        demote_occluding_topmost_above_target(hw, /*minimizeStubbornPostRaise=*/true, &protectedHwnds);
                        curFg = GetForegroundWindow();
                        okAck = (curFg == hw) || (GetAncestor(curFg, GA_ROOT) == hw);
                        }
                    }
                } else if (req.cmd == 5 && req.hwndVal != 0) {
                    HWND hw = reinterpret_cast<HWND>(static_cast<uintptr_t>(req.hwndVal));
                    if (!is_default_interactive_desktop_name(curDesk)) {
                        if (HostLogger::instance().should_log_throttled("sys_swp_blocked_nondefault", 2000)) {
                            DESK2XR_LOG_INFO("[sys_bridge] Blocked SetWindowPos cmd=5 for hwnd=0x%llX on non-Default desktop (desk=%s)",
                                             static_cast<unsigned long long>(req.hwndVal),
                                             wide_to_utf8(curDesk).c_str());
                        }
                    } else if (IsWindow(hw) && is_hwnd_on_current_thread_desktop(hw) && !is_hwnd_security_or_lock_ui(hw)) {
                        const UINT safeMask = SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS | SWP_SHOWWINDOW;
                        UINT flags = (static_cast<UINT>(req.reserved) & safeMask) | SWP_NOACTIVATE;
                        HWND insertAfter = nullptr;
                        bool hasValidZ = false;
                        if (req.count == 2) {
                            const DWORD zCode = req.inputs[2].mi.dwFlags;
                            if (zCode == 1) { insertAfter = HWND_TOP; hasValidZ = true; }
                            else if (zCode == 2) { insertAfter = HWND_BOTTOM; hasValidZ = true; }
                            else if (zCode == 3) { insertAfter = HWND_NOTOPMOST; hasValidZ = true; }
                            else if (zCode == 4) { insertAfter = HWND_TOPMOST; hasValidZ = true; }
                            else if (zCode == 5) {
                                uint64_t iaVal = 0;
                                std::memcpy(&iaVal, &req.inputs[2].mi.dx, sizeof(uint64_t));
                                HWND cand = reinterpret_cast<HWND>(static_cast<uintptr_t>(iaVal));
                                if (cand && IsWindow(cand) &&
                                    is_hwnd_on_current_thread_desktop(cand) &&
                                    !is_hwnd_security_or_lock_ui(cand)) {
                                    insertAfter = cand;
                                    hasValidZ = true;
                                }
                            }
                        }
                        if (!hasValidZ) {
                            flags |= SWP_NOZORDER;
                        } else {
                            flags &= ~static_cast<UINT>(SWP_NOZORDER);
                        }
                        const int x = static_cast<int>(req.inputs[0].mi.dx);
                        const int y = static_cast<int>(req.inputs[0].mi.dy);
                        const int cx = static_cast<int>(req.inputs[1].mi.dx);
                        const int cy = static_cast<int>(req.inputs[1].mi.dy);
                        okAck = (SetWindowPos(hw, insertAfter, x, y, cx, cy, flags) != FALSE);
                    }
                }
            }

            {
                std::lock_guard<std::mutex> lk(m_mtx);
                m_resultAck = okAck;
                m_needReattach = reattachNeeded;
                m_done = true;
            }
            m_cvDone.notify_all();
        }
    }

    std::mutex m_execMtx;
    std::mutex m_mtx;
    std::condition_variable m_cvReq;
    std::condition_variable m_cvDone;
    std::thread m_workerThread;
    std::wstring m_workerDesk;
    SysInputMsg m_req{};
    bool m_hasReq = false;
    bool m_done = false;
    bool m_resultAck = false;
    bool m_needReattach = false;
    bool m_workerStop = false;
};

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
        m_dupLeft = 0;
        m_dupTop = 0;
        m_stagingFmt = DXGI_FORMAT_UNKNOWN;
        m_lastBasePixels.clear();
        m_lastW = 0;
        m_lastH = 0;
        m_lastLeft = 0;
        m_lastTop = 0;
        m_dxgiNoFrameTicks = 0;
        m_sentInitialNudge = false;
        if (m_dibBmp) { DeleteObject(m_dibBmp); m_dibBmp = nullptr; }
        if (m_memDc) { DeleteDC(m_memDc); m_memDc = nullptr; }
        m_dibBits = nullptr;
        m_dibW = 0;
        m_dibH = 0;
    }

    static bool is_bgra_mostly_nonblack(const uint8_t* bgra, int w, int h, size_t strideBytes) {
        if (!bgra || w <= 0 || h <= 0 || strideBytes < static_cast<size_t>(w) * 4u) return false;
        int litCount = 0;
        const int cols = 24;
        const int rows = 16;
        for (int ry = 0; ry < rows; ++ry) {
            int y = (ry * h + h / 2) / rows;
            y = std::clamp(y, 0, h - 1);
            const uint8_t* row = bgra + static_cast<size_t>(y) * strideBytes;
            for (int rx = 0; rx < cols; ++rx) {
                int x = (rx * w + w / 2) / cols;
                x = std::clamp(x, 0, w - 1);
                const uint8_t* px = row + static_cast<size_t>(x) * 4u;
                if (px[0] > 4 || px[1] > 4 || px[2] > 4) {
                    if (++litCount >= 3) return true;
                }
            }
        }
        // Fallback: densely sample the center credential area so dark password prompts on black wallpapers pass.
        const int cx0 = (w * 30) / 100;
        const int cxSpan = std::max(1, (w * 40) / 100);
        const int cy0 = (h * 25) / 100;
        const int cySpan = std::max(1, (h * 50) / 100);
        const int cCols = 16;
        const int cRows = 16;
        for (int ry = 0; ry < cRows; ++ry) {
            int y = cy0 + (ry * cySpan + cRows / 2) / cRows;
            y = std::clamp(y, 0, h - 1);
            const uint8_t* row = bgra + static_cast<size_t>(y) * strideBytes;
            for (int rx = 0; rx < cCols; ++rx) {
                int x = cx0 + (rx * cxSpan + cCols / 2) / cCols;
                x = std::clamp(x, 0, w - 1);
                const uint8_t* px = row + static_cast<size_t>(x) * 4u;
                if (px[0] > 4 || px[1] > 4 || px[2] > 4) {
                    if (++litCount >= 3) return true;
                }
            }
        }
        return false;
    }

    static bool should_nudge_dxgi_wait_tick(int noFrameTicks) noexcept {
        if (noFrameTicks < 0) return false;
        if (noFrameTicks < 16) return (noFrameTicks % 4) == 3;
        return (noFrameTicks % 12) == 0;
    }

    bool capture_primary_bgra(
        std::vector<uint8_t>& outPixels,
        int& outW,
        int& outH,
        int& outLeft,
        int& outTop,
        bool* outWasTimeoutCached = nullptr
    ) {
        if (outWasTimeoutCached) *outWasTimeoutCached = false;
        if (capture_dxgi(outPixels, outW, outH, outLeft, outTop, outWasTimeoutCached)) {
            m_dxgiNoFrameTicks = 0;
            return true;
        }
        if (m_dup) {
            const int prevTicks = m_dxgiNoFrameTicks;
            m_dxgiNoFrameTicks = (m_dxgiNoFrameTicks >= 1000000) ? 16 : (m_dxgiNoFrameTicks + 1);
            if (prevTicks < 16) {
                // Wait for DXGI initial frame instead of falling back to blank GDI BitBlt on Lock/LogonUI
                return false;
            }
        }
        return capture_gdi(outPixels, outW, outH, outLeft, outTop);
    }

    HRESULT last_dxgi_hr() const { return m_lastHr; }
    bool has_dxgi() const { return m_dup != nullptr; }

private:
    bool create_staging_for_format(DXGI_FORMAT fmt, int w, int h) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(w);
        td.Height = static_cast<UINT>(h);
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = fmt;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_STAGING;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        m_staging = nullptr;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, m_staging.put()))) {
            m_stagingFmt = DXGI_FORMAT_UNKNOWN;
            return false;
        }
        m_stagingFmt = fmt;
        return true;
    }

    bool try_duplicate_with_adapter(IDXGIAdapter1* devAdapter, IDXGIOutput* targetOut, HRESULT& outHr) {
        outHr = E_FAIL;
        if (!devAdapter || !targetOut) return false;

        D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
        D3D_FEATURE_LEVEL fl{};
        winrt::com_ptr<ID3D11Device> dev;
        winrt::com_ptr<ID3D11DeviceContext> ctx;
        HRESULT hr = D3D11CreateDevice(
            devAdapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, ARRAYSIZE(levels),
            D3D11_SDK_VERSION, dev.put(), &fl, ctx.put()
        );
        if (FAILED(hr) || !dev) {
            outHr = hr;
            return false;
        }

        winrt::com_ptr<IDXGIOutputDuplication> dup;
        winrt::com_ptr<IDXGIOutput5> out5;
        if (SUCCEEDED(targetOut->QueryInterface(IID_PPV_ARGS(out5.put())))) {
            const DXGI_FORMAT fmts[] = { DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM };
            hr = out5->DuplicateOutput1(dev.get(), 0, ARRAYSIZE(fmts), fmts, dup.put());
        } else {
            hr = E_NOINTERFACE;
        }
        if (FAILED(hr) || !dup) {
            winrt::com_ptr<IDXGIOutput1> out1;
            HRESULT hr1 = targetOut->QueryInterface(IID_PPV_ARGS(out1.put()));
            if (SUCCEEDED(hr1) && out1) {
                hr = out1->DuplicateOutput(dev.get(), dup.put());
            } else if (SUCCEEDED(hr)) {
                hr = hr1;
            }
        }
        if (FAILED(hr) || !dup) {
            outHr = hr;
            return false;
        }

        m_device = dev;
        m_context = ctx;
        m_dup = dup;
        outHr = S_OK;
        return true;
    }

    bool ensure_dxgi() {
        if (m_dup) return true;
        winrt::com_ptr<IDXGIFactory1> factory;
        HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(factory.put()));
        if (FAILED(hr)) {
            m_lastHr = hr;
            return false;
        }

        struct AdapterCand {
            winrt::com_ptr<IDXGIAdapter1> adapter;
            DXGI_ADAPTER_DESC1 desc{};
            SIZE_T score = 0;
        };
        struct OutputCand {
            winrt::com_ptr<IDXGIAdapter1> owner;
            DXGI_ADAPTER_DESC1 ownerDesc{};
            winrt::com_ptr<IDXGIOutput> output;
            DXGI_OUTPUT_DESC desc{};
            bool containsOrigin = false;
        };

        std::vector<AdapterCand> adapters;
        std::vector<OutputCand> outputs;

        for (UINT ai = 0; ; ++ai) {
            winrt::com_ptr<IDXGIAdapter1> adapter;
            if (factory->EnumAdapters1(ai, adapter.put()) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 ad{};
            if (FAILED(adapter->GetDesc1(&ad)) || (ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;

            bool knownGpuVendor = (ad.VendorId == 0x10DE || ad.VendorId == 0x1002 || ad.VendorId == 0x8086 ||
                                   ad.VendorId == 0x5143 || ad.VendorId == 0x17CB || ad.VendorId == 0x4D4F4351);
            SIZE_T score = (ad.DedicatedVideoMemory > 0)
                ? ad.DedicatedVideoMemory
                : (knownGpuVendor ? (ad.SharedSystemMemory / 4 + 1) : 1);
            adapters.push_back({ adapter, ad, score });

            for (UINT oi = 0; ; ++oi) {
                winrt::com_ptr<IDXGIOutput> output;
                if (adapter->EnumOutputs(oi, output.put()) == DXGI_ERROR_NOT_FOUND) break;
                DXGI_OUTPUT_DESC od{};
                if (FAILED(output->GetDesc(&od)) || !od.AttachedToDesktop) continue;
                bool orig = (od.DesktopCoordinates.left <= 0 && od.DesktopCoordinates.right > 0 &&
                             od.DesktopCoordinates.top <= 0 && od.DesktopCoordinates.bottom > 0);
                outputs.push_back({ adapter, ad, output, od, orig });
            }
        }

        if (outputs.empty() || adapters.empty()) {
            m_lastHr = DXGI_ERROR_NOT_FOUND;
            return false;
        }

        std::stable_sort(adapters.begin(), adapters.end(), [](const AdapterCand& a, const AdapterCand& b) {
            return a.score > b.score;
        });
        std::stable_sort(outputs.begin(), outputs.end(), [](const OutputCand& a, const OutputCand& b) {
            if (a.containsOrigin != b.containsOrigin) return a.containsOrigin && !b.containsOrigin;
            return false;
        });

        auto sameLuid = [](const LUID& a, const LUID& b) {
            return a.LowPart == b.LowPart && a.HighPart == b.HighPart;
        };

        HRESULT tryHr = E_FAIL;
        bool ready = false;
        bool usedRenderFallback = false;
        DXGI_OUTPUT_DESC chosenOutDesc{};
        DXGI_ADAPTER_DESC1 chosenAdapterDesc{};

        auto tryCandidate = [&](IDXGIAdapter1* devAdapter, const DXGI_ADAPTER_DESC1& devDesc,
                                const OutputCand& outCand, bool isFallback) -> bool {
            HRESULT candHr = E_FAIL;
            if (!try_duplicate_with_adapter(devAdapter, outCand.output.get(), candHr)) {
                tryHr = candHr;
                return false;
            }
            int cw = std::clamp<int>(outCand.desc.DesktopCoordinates.right - outCand.desc.DesktopCoordinates.left,
                                     1, static_cast<int>(SYS_MAX_FRAME_W));
            int ch = std::clamp<int>(outCand.desc.DesktopCoordinates.bottom - outCand.desc.DesktopCoordinates.top,
                                     1, static_cast<int>(SYS_MAX_FRAME_H));
            if (!create_staging_for_format(DXGI_FORMAT_B8G8R8A8_UNORM, cw, ch)) {
                m_dup = nullptr;
                m_staging = nullptr;
                m_context = nullptr;
                m_device = nullptr;
                m_stagingFmt = DXGI_FORMAT_UNKNOWN;
                tryHr = E_FAIL;
                return false;
            }
            chosenOutDesc = outCand.desc;
            chosenAdapterDesc = devDesc;
            usedRenderFallback = isFallback;
            m_dupLeft = outCand.desc.DesktopCoordinates.left;
            m_dupTop = outCand.desc.DesktopCoordinates.top;
            m_dupW = cw;
            m_dupH = ch;
            return true;
        };

        for (const auto& outCand : outputs) {
            if (tryCandidate(outCand.owner.get(), outCand.ownerDesc, outCand, false)) {
                ready = true;
                break;
            }
            for (const auto& adCand : adapters) {
                if (sameLuid(adCand.desc.AdapterLuid, outCand.ownerDesc.AdapterLuid)) continue;
                if (tryCandidate(adCand.adapter.get(), adCand.desc, outCand, true)) {
                    ready = true;
                    break;
                }
            }
            if (ready) break;
        }

        if (!ready) {
            m_lastHr = tryHr;
            if (HostLogger::instance().should_log_throttled("sys_dxgi_init_fail", 3000)) {
                DESK2XR_LOG_WARN("[sys_bridge] WinlogonCapturer ensure_dxgi failed (outputs=%zu adapters=%zu hr=0x%08lX)",
                                 outputs.size(), adapters.size(), static_cast<unsigned long>(tryHr));
            }
            return false;
        }

        (void)chosenOutDesc;
        m_sentInitialNudge = false;
        m_lastHr = S_OK;
        DESK2XR_LOG_INFO("[sys_bridge] WinlogonCapturer DXGI ready (%dx%d at %d,%d cross_adapter=%d adapter=\"%s\")",
                         m_dupW, m_dupH, m_dupLeft, m_dupTop, usedRenderFallback ? 1 : 0,
                         wide_to_utf8(chosenAdapterDesc.Description).c_str());
        return true;
    }

    static void send_zero_net_dxgi_nudge() {
        INPUT nudges[2]{};
        nudges[0].type = INPUT_MOUSE;
        nudges[0].mi.dx = 1;
        nudges[0].mi.dy = 0;
        nudges[0].mi.dwFlags = MOUSEEVENTF_MOVE;
        nudges[1].type = INPUT_MOUSE;
        nudges[1].mi.dx = -1;
        nudges[1].mi.dy = 0;
        nudges[1].mi.dwFlags = MOUSEEVENTF_MOVE;
        SendInput(2, nudges, sizeof(INPUT));
    }

    bool capture_dxgi(
        std::vector<uint8_t>& outPixels,
        int& outW,
        int& outH,
        int& outLeft,
        int& outTop,
        bool* outWasTimeoutCached = nullptr
    ) {
        if (!ensure_dxgi()) return false;
        if (!m_sentInitialNudge) {
            m_sentInitialNudge = true;
            send_zero_net_dxgi_nudge();
        }
        DXGI_OUTDUPL_FRAME_INFO fi{};
        winrt::com_ptr<IDXGIResource> res;
        HRESULT hr = m_dup->AcquireNextFrame(25, &fi, res.put());
        m_lastHr = hr;
        if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) {
            m_dup = nullptr;
            m_staging = nullptr;
            m_stagingFmt = DXGI_FORMAT_UNKNOWN;
            return false;
        }
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            if (!m_lastBasePixels.empty() && m_lastW > 0 && m_lastH > 0) {
                outW = m_lastW;
                outH = m_lastH;
                outLeft = m_lastLeft;
                outTop = m_lastTop;
                outPixels = m_lastBasePixels;
                overlay_software_cursor(outPixels.data(), outW, outH, outLeft, outTop);
                if (outWasTimeoutCached) *outWasTimeoutCached = true;
                return true;
            }
            if (should_nudge_dxgi_wait_tick(m_dxgiNoFrameTicks)) {
                send_zero_net_dxgi_nudge();
            }
            return false;
        }
        if (FAILED(hr) || !res) return false;

        winrt::com_ptr<ID3D11Texture2D> frameTex;
        bool ok = SUCCEEDED(res->QueryInterface(IID_PPV_ARGS(frameTex.put())));
        DXGI_FORMAT srcFmt = m_stagingFmt;
        if (ok) {
            D3D11_TEXTURE2D_DESC fdesc{};
            frameTex->GetDesc(&fdesc);
            if (static_cast<int>(fdesc.Width) != m_dupW || static_cast<int>(fdesc.Height) != m_dupH) {
                m_dup->ReleaseFrame();
                m_dup = nullptr;
                m_staging = nullptr;
                m_stagingFmt = DXGI_FORMAT_UNKNOWN;
                return false;
            }
            srcFmt = fdesc.Format;
            if (srcFmt != m_stagingFmt && !create_staging_for_format(srcFmt, m_dupW, m_dupH)) {
                m_dup->ReleaseFrame();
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
        outLeft = m_dupLeft;
        outTop = m_dupTop;
        const size_t totalBytes = static_cast<size_t>(outW) * static_cast<size_t>(outH) * 4ull;
        m_lastBasePixels.resize(totalBytes);
        bool isRgba = (srcFmt == DXGI_FORMAT_R8G8B8A8_UNORM || srcFmt == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
        for (int y = 0; y < outH; ++y) {
            const uint8_t* srcRow = static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch;
            uint8_t* dstRow = m_lastBasePixels.data() + static_cast<size_t>(y) * outW * 4;
            if (!isRgba) {
                std::memcpy(dstRow, srcRow, static_cast<size_t>(outW) * 4);
            } else {
                for (int x = 0; x < outW; ++x) {
                    dstRow[x * 4 + 0] = srcRow[x * 4 + 2];
                    dstRow[x * 4 + 1] = srcRow[x * 4 + 1];
                    dstRow[x * 4 + 2] = srcRow[x * 4 + 0];
                    dstRow[x * 4 + 3] = srcRow[x * 4 + 3];
                }
            }
        }
        m_context->Unmap(m_staging.get(), 0);
        m_lastW = outW;
        m_lastH = outH;
        m_lastLeft = outLeft;
        m_lastTop = outTop;
        outPixels = m_lastBasePixels;
        overlay_software_cursor(outPixels.data(), outW, outH, outLeft, outTop);
        return true;
    }

    static void overlay_software_cursor(uint8_t* bgra, int w, int h, int capLeft, int capTop) {
        CURSORINFO ci{};
        ci.cbSize = sizeof(ci);
        if (!GetCursorInfo(&ci) || (ci.flags & CURSOR_SHOWING) == 0) return;
        int cx = ci.ptScreenPos.x - capLeft;
        int cy = ci.ptScreenPos.y - capTop;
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

    bool capture_gdi(std::vector<uint8_t>& outPixels, int& outW, int& outH, int& outLeft, int& outTop) {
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
        if (!is_bgra_mostly_nonblack(static_cast<const uint8_t*>(m_dibBits), pw, ph, static_cast<size_t>(pw) * 4u)) {
            return false;
        }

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
        outLeft = 0;
        outTop = 0;
        outPixels.resize(static_cast<size_t>(pw) * static_cast<size_t>(ph) * 4ull);
        std::memcpy(outPixels.data(), m_dibBits, outPixels.size());
        return true;
    }

    winrt::com_ptr<ID3D11Device> m_device;
    winrt::com_ptr<ID3D11DeviceContext> m_context;
    winrt::com_ptr<IDXGIOutputDuplication> m_dup;
    winrt::com_ptr<ID3D11Texture2D> m_staging;
    DXGI_FORMAT m_stagingFmt = DXGI_FORMAT_UNKNOWN;
    int m_dupW = 0;
    int m_dupH = 0;
    int m_dupLeft = 0;
    int m_dupTop = 0;
    std::vector<uint8_t> m_lastBasePixels;
    int m_lastW = 0;
    int m_lastH = 0;
    int m_lastLeft = 0;
    int m_lastTop = 0;
    int m_dxgiNoFrameTicks = 0;
    bool m_sentInitialNudge = false;
    HRESULT m_lastHr = S_OK;
    HDC m_memDc = nullptr;
    HBITMAP m_dibBmp = nullptr;
    void* m_dibBits = nullptr;
    int m_dibW = 0;
    int m_dibH = 0;
};

inline void handle_sys_pipe_client(HANDLE hPipe, HANDLE hShmMap, DesktopInputDispatcher* dispatcher) {
    HANDLE hClientProc = nullptr;
    ULONG clientPid = 0;
    if (!verify_and_open_pipe_client(hPipe, hClientProc, &clientPid)) {
        DisconnectNamedPipe(hPipe);
        CloseHandle(hPipe);
        return;
    }

    SysInputMsg msg{};
    DWORD br = 0;
    while (ReadFile(hPipe, &msg, sizeof(msg), &br, nullptr)) {
        if (br != sizeof(msg) || msg.magic != SYS_INPUT_MAGIC) break;
        SysPipeReply rep{};
        if (msg.cmd == 3 && hShmMap) {
            HANDLE dupMap = nullptr;
            if (DuplicateHandle(GetCurrentProcess(), hShmMap, hClientProc, &dupMap, FILE_MAP_READ, FALSE, 0) && dupMap) {
                rep.ack = 1;
                rep.handleVal = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(dupMap));
            }
        } else if (msg.cmd == 4) {
            rep.ack = launch_uiaccess_blackout_for_client(hClientProc, clientPid) ? 1 : 0;
        } else if (msg.cmd == 6) {
            rep.ack = launch_uiaccess_input_hook_for_client(hClientProc, clientPid) ? 1 : 0;
        } else if ((msg.cmd == 1 || msg.cmd == 2 || msg.cmd == 5) && dispatcher) {
            rep.ack = dispatcher->dispatch(msg) ? 1 : 0;
        }
        DWORD bw = 0;
        if (!WriteFile(hPipe, &rep, sizeof(rep), &bw, nullptr) || bw != sizeof(rep)) break;
    }
    FlushFileBuffers(hPipe);
    DisconnectNamedPipe(hPipe);
    CloseHandle(hPipe);
    CloseHandle(hClientProc);
}

} // namespace detail

inline bool test_secure_shm_seqlock_and_dark_prompt_guard() {
    const int w = 640;
    const int h = 360;
    const size_t stride = static_cast<size_t>(w) * 4u;
    std::vector<uint8_t> buf(stride * static_cast<size_t>(h), 0u);
    if (detail::WinlogonCapturer::is_bgra_mostly_nonblack(buf.data(), w, h, stride)) {
        return false;
    }
    // Simulate a dark password prompt box (80x28) centered on a solid black background.
    for (int y = 166; y < 194; ++y) {
        for (int x = 280; x < 360; ++x) {
            uint8_t* px = buf.data() + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4u;
            px[0] = 0x1Eu;
            px[1] = 0x1Eu;
            px[2] = 0x1Eu;
            px[3] = 0xFFu;
        }
    }
    for (int y = 172; y < 188; ++y) {
        uint8_t* px = buf.data() + static_cast<size_t>(y) * stride + static_cast<size_t>(300) * 4u;
        px[0] = 0xDCu;
        px[1] = 0xDCu;
        px[2] = 0xDCu;
        px[3] = 0xFFu;
    }
    return detail::WinlogonCapturer::is_bgra_mostly_nonblack(buf.data(), w, h, stride);
}

inline bool test_winlogon_capturer_dxgi_once(
    int& outW,
    int& outH,
    bool& outNonBlack,
    bool& outTimeoutCachedOk,
    long& outHr
) {
    outW = 0;
    outH = 0;
    outNonBlack = false;
    outTimeoutCachedOk = false;
    outHr = 0;
    detail::WinlogonCapturer cap;
    std::vector<uint8_t> buf;
    int cl = 0, ct = 0;
    for (int i = 0; i < 20; ++i) {
        bool cached = false;
        if (cap.capture_primary_bgra(buf, outW, outH, cl, ct, &cached) && !buf.empty()) {
            outNonBlack = detail::WinlogonCapturer::is_bgra_mostly_nonblack(
                buf.data(), outW, outH, static_cast<size_t>(outW) * 4u);
            if (outNonBlack) break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    outHr = static_cast<long>(cap.last_dxgi_hr());
    if (!cap.has_dxgi() || outW <= 0 || outH <= 0) {
        return false;
    }
    // Verify subsequent WAIT_TIMEOUT returns cached frame instead of overwriting with black GDI
    std::vector<uint8_t> buf2;
    int w2 = 0, h2 = 0, l2 = 0, t2 = 0;
    bool cached2 = false;
    if (cap.capture_primary_bgra(buf2, w2, h2, l2, t2, &cached2) && !buf2.empty() && w2 == outW && h2 == outH) {
        outTimeoutCachedOk = detail::WinlogonCapturer::is_bgra_mostly_nonblack(
            buf2.data(), w2, h2, static_cast<size_t>(w2) * 4u);
    }
    return outNonBlack && outTimeoutCachedOk;
}

inline int run_system_agent() {
    DESK2XR_LOG_INFO("[sys_bridge] System agent starting (pid=%lu)", GetCurrentProcessId());
    ScopedSddlSecurity stopSec(SYS_ADMIN_ONLY_SDDL);
    ScopedSddlSecurity pipeSec(SYS_PIPE_CLIENT_SDDL);
    LPSECURITY_ATTRIBUTES pStopSa = stopSec.valid ? &stopSec.sa : nullptr;
    LPSECURITY_ATTRIBUTES psa = pipeSec.valid ? &pipeSec.sa : nullptr;

    HANDLE hStop = CreateEventW(pStopSa, TRUE, FALSE, SYS_STOP_EVENT_NAME);
    if (hStop) ResetEvent(hStop);

    const size_t shmSize = sizeof(SysDesktopShmHeader) + SYS_MAX_FRAME_BYTES;
    HANDLE hMap = CreateFileMappingW(
        INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
        static_cast<DWORD>(shmSize >> 32), static_cast<DWORD>(shmSize & 0xFFFFFFFFu),
        nullptr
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

    detail::DesktopInputDispatcher inputDispatcher;
    std::atomic<bool> running{ true };
    std::thread pipeServer([&]() {
        while (running.load()) {
            HANDLE hPipe = CreateNamedPipeW(
                SYS_PIPE_NAME,
                PIPE_ACCESS_DUPLEX,
                PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                SYS_PIPE_MAX_INSTANCES,
                4096, 4096, 0, psa
            );
            if (hPipe == INVALID_HANDLE_VALUE) {
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
                continue;
            }
            BOOL connected = ConnectNamedPipe(hPipe, nullptr) ? TRUE : (GetLastError() == ERROR_PIPE_CONNECTED);
            if (connected && running.load()) {
                std::thread(detail::handle_sys_pipe_client, hPipe, hMap, &inputDispatcher).detach();
            } else {
                CloseHandle(hPipe);
            }
        }
    });

    std::atomic<bool> capStop{ false };
    std::thread capThread;
    std::wstring capDeskName;
    auto stopCapThread = [&](bool clearShmActive = true) {
        bool wasActive = capThread.joinable();
        std::wstring oldDesk = capDeskName;
        capStop.store(true);
        if (capThread.joinable()) capThread.join();
        capStop.store(false);
        if (clearShmActive) {
            if (wasActive && !oldDesk.empty()) {
                DESK2XR_LOG_INFO("[sys_bridge] Secure desktop EXIT (was \"%s\") -> Default",
                                 wide_to_utf8(oldDesk).c_str());
            }
            capDeskName.clear();
            hdr->secureDesktopActive.store(0, std::memory_order_release);
            hdr->frameSeq.store(0, std::memory_order_release);
        } else if (wasActive && !oldDesk.empty()) {
            capDeskName.clear();
        }
    };

    auto isUserHostAliveFast = []() -> bool {
        HANDLE h = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\Desk2XRHostSingleton");
        if (h) {
            CloseHandle(h);
            return true;
        }
        return GetLastError() == ERROR_ACCESS_DENIED;
    };

    std::atomic<bool> orphanWorkerBusy{ false };
    std::atomic<bool> orphanRecheckPending{ false };
    std::thread orphanWorker;
    auto triggerOrphanHookAsync = [&](bool initialBoot) {
        SystemAgentOrphanHookFn fn = g_systemAgentOrphanHook.load(std::memory_order_acquire);
        if (!fn) return;
        bool expected = false;
        if (!orphanWorkerBusy.compare_exchange_strong(expected, true)) {
            if (!initialBoot) {
                orphanRecheckPending.store(true, std::memory_order_release);
            }
            return;
        }
        if (orphanWorker.joinable()) orphanWorker.join();
        orphanWorker = std::thread([fn, initialBoot, hStop, &orphanWorkerBusy, &orphanRecheckPending]() {
            bool bootPhase = initialBoot;
            do {
                orphanRecheckPending.store(false, std::memory_order_release);
                fn(bootPhase, hStop);
                bootPhase = false;
            } while (orphanRecheckPending.exchange(false, std::memory_order_acq_rel) &&
                     (!hStop || WaitForSingleObject(hStop, 0) != WAIT_OBJECT_0));
            orphanWorkerBusy.store(false, std::memory_order_release);
        });
    };

    bool prevUserHostAlive = isUserHostAliveFast();
    if (!prevUserHostAlive) {
        // Boot-time rescue: if a prior BSOD/power loss left physical displays disabled in CCD DB, restore immediately.
        triggerOrphanHookAsync(true);
    }

    detail::SysBridgeDesktopPollState deskPollState;
    std::wstring debouncedDeskName;
    bool pollAttachedDefault = false;
    uint32_t tick = 1;
    while (running.load()) {
        if (hStop && WaitForSingleObject(hStop, 0) == WAIT_OBJECT_0) {
            break;
        }
        hdr->agentAliveTick.store(++tick, std::memory_order_release);

        bool nowUserHostAlive = isUserHostAliveFast();
        if (prevUserHostAlive && !nowUserHostAlive) {
            DESK2XR_LOG_WARN("[sys_bridge] Detected Desk2XRHostSingleton disappearance -> scheduling orphan state check");
            triggerOrphanHookAsync(false);
        }
        prevUserHostAlive = nowUserHostAlive;

        std::wstring activeDesk;
        bool isSecureQueried = false;
        DWORD deskErr = ERROR_SUCCESS;
        bool queryOk = detail::query_current_input_desktop_name(activeDesk, isSecureQueried, &deskErr);
        static HWND lastRecenteredSecHwnd = nullptr;
        if (queryOk && !isSecureQueried) {
            if (!pollAttachedDefault) {
                std::wstring td;
                if (detail::attach_thread_to_input_desktop(&td) && _wcsicmp(td.c_str(), L"Default") == 0) {
                    pollAttachedDefault = true;
                }
            }
            if (pollAttachedDefault && detail::is_lock_cover_active_on_current_thread_desktop()) {
                isSecureQueried = true;
                activeDesk = L"Default:LockApp";
                lastRecenteredSecHwnd = nullptr;
            } else if (pollAttachedDefault) {
                HWND secHw = detail::find_active_default_desktop_security_prompt_hwnd();
                if (secHw) {
                    isSecureQueried = true;
                    activeDesk = L"Default:SecurityPrompt";
                    if (secHw != lastRecenteredSecHwnd) {
                        lastRecenteredSecHwnd = secHw;
                        RECT wrc{};
                        HMONITOR priMon = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
                        MONITORINFO pmi{};
                        pmi.cbSize = sizeof(pmi);
                        if (priMon && GetWindowRect(secHw, &wrc) && GetMonitorInfoW(priMon, &pmi)) {
                            const LONG cx = (wrc.left + wrc.right) / 2;
                            const LONG cy = (wrc.top + wrc.bottom) / 2;
                            POINT cpt{ cx, cy };
                            if (!PtInRect(&pmi.rcMonitor, cpt)) {
                                const LONG ww = wrc.right - wrc.left;
                                const LONG wh = wrc.bottom - wrc.top;
                                const LONG nx = pmi.rcWork.left + std::max<LONG>(0, ((pmi.rcWork.right - pmi.rcWork.left) - ww) / 2);
                                const LONG ny = pmi.rcWork.top + std::max<LONG>(0, ((pmi.rcWork.bottom - pmi.rcWork.top) - wh) / 2);
                                SetWindowPos(secHw, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                                DESK2XR_LOG_INFO("[sys_bridge] Recentered Default:SecurityPrompt hwnd=%p from (%ld,%ld) to (%ld,%ld)",
                                                 secHw, wrc.left, wrc.top, nx, ny);
                            }
                        }
                    }
                } else {
                    lastRecenteredSecHwnd = nullptr;
                }
            } else {
                lastRecenteredSecHwnd = nullptr;
            }
        } else {
            lastRecenteredSecHwnd = nullptr;
        }
        bool isSecure = deskPollState.step(queryOk, deskErr, isSecureQueried, activeDesk, debouncedDeskName);

        if (!isSecure) {
            if (capThread.joinable()) {
                stopCapThread(true);
            } else {
                hdr->secureDesktopActive.store(0, std::memory_order_release);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }

        const std::wstring targetDesk = debouncedDeskName.empty() ? L"Winlogon" : debouncedDeskName;
        if (!capThread.joinable() || _wcsicmp(targetDesk.c_str(), capDeskName.c_str()) != 0) {
            const std::wstring prevDesk = capDeskName;
            const bool isHandoff = capThread.joinable() && !prevDesk.empty();
            stopCapThread(/*clearShmActive=*/false);
            capDeskName = targetDesk;
            if (isHandoff) {
                DESK2XR_LOG_INFO("[sys_bridge] Secure desktop HANDOFF: \"%s\" -> \"%s\"",
                                 wide_to_utf8(prevDesk).c_str(), wide_to_utf8(targetDesk).c_str());
            } else {
                DESK2XR_LOG_INFO("[sys_bridge] Secure desktop ENTER: \"%s\"",
                                 wide_to_utf8(targetDesk).c_str());
            }
            hdr->secureDesktopActive.store(1, std::memory_order_release);
            capThread = std::thread([&]() {
                detail::attach_thread_to_input_desktop();
                detail::WinlogonCapturer cap;
                std::vector<uint8_t> capBuf;
                while (running.load() && !capStop.load()) {
                    int cw = 0, ch = 0, cl = 0, ct = 0;
                    if (cap.capture_primary_bgra(capBuf, cw, ch, cl, ct) && !capBuf.empty()) {
                        uint64_t seq = hdr->frameSeq.load(std::memory_order_relaxed);
                        if ((seq & 1ULL) != 0) seq++;
                        hdr->frameSeq.store(seq + 1, std::memory_order_release);
                        hdr->capLeft = cl;
                        hdr->capTop = ct;
                        hdr->capWidth = cw;
                        hdr->capHeight = ch;
                        hdr->strideBytes = static_cast<uint32_t>(cw * 4);
                        std::memcpy(shmPixels, capBuf.data(), std::min(capBuf.size(), SYS_MAX_FRAME_BYTES));
                        std::atomic_thread_fence(std::memory_order_release);
                        hdr->frameSeq.store(seq + 2, std::memory_order_release);
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(16));
                }
            });
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }

    running.store(false);
    stopCapThread(true);
    if (orphanWorker.joinable()) orphanWorker.join();
    inputDispatcher.stop();
    // Wake ConnectNamedPipe by briefly touching the pipe if waiting
    HANDLE hWake = CreateFileW(SYS_PIPE_NAME, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hWake != INVALID_HANDLE_VALUE) CloseHandle(hWake);
    if (pipeServer.joinable()) pipeServer.join();

    UnmapViewOfFile(shmRaw);
    CloseHandle(hMap);
    if (hStop) CloseHandle(hStop);
    DESK2XR_LOG_INFO("[sys_bridge] System agent exited cleanly");
    return 0;
}

inline int run_system_service() {
    struct SvcCtx {
        SERVICE_STATUS_HANDLE ssh = nullptr;
        HANDLE stopEv = nullptr;
        HANDLE wakeEv = nullptr;
        HANDLE globalAgentStop = nullptr;
        std::atomic<int> pendingUserLaunchMode{ 0 }; // 1 = --minimized, 2 = --show-ui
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
        if (ctrl == SERVICE_CONTROL_LAUNCH_USER_HOST_MINIMIZED ||
            ctrl == SERVICE_CONTROL_LAUNCH_USER_HOST_SHOW_UI) {
            g_ctx.pendingUserLaunchMode.store(
                (ctrl == SERVICE_CONTROL_LAUNCH_USER_HOST_SHOW_UI) ? 2 : 1,
                std::memory_order_release
            );
            if (g_ctx.wakeEv) SetEvent(g_ctx.wakeEv);
            return NO_ERROR;
        }
        return ERROR_CALL_NOT_IMPLEMENTED;
    };

    static auto svcMain = [](DWORD, LPWSTR*) {
        ScopedSddlSecurity stopSec(SYS_ADMIN_ONLY_SDDL);
        g_ctx.ssh = RegisterServiceCtrlHandlerExW(SYS_SVC_NAME, ctrlHandler, nullptr);
        if (!g_ctx.ssh) return;

        g_ctx.stopEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_ctx.wakeEv = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        g_ctx.globalAgentStop = CreateEventW(stopSec.valid ? &stopSec.sa : nullptr, TRUE, FALSE, SYS_STOP_EVENT_NAME);
        if (g_ctx.globalAgentStop) ResetEvent(g_ctx.globalAgentStop);

        SERVICE_STATUS ss{};
        ss.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
        ss.dwCurrentState = SERVICE_RUNNING;
        ss.dwControlsAccepted = SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN;
        SetServiceStatus(g_ctx.ssh, &ss);
        DESK2XR_LOG_INFO("[service] Desk2XRHostService running (pid=%lu)", GetCurrentProcessId());

        ensure_vdd_extra_resolutions_xml(true);

        VcamGlobalShmServiceHolder vcamShmHolder;
        if (vcamShmHolder.open_or_create()) {
            DESK2XR_LOG_INFO("[service] Virtual camera shared memory active (%ls)", kVcamShmGlobalName);
        } else {
            DESK2XR_LOG_WARN("[service] Failed to create virtual camera shared memory");
        }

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

        auto launchUserHostInSession = [&](DWORD sid, int mode) {
            if (sid == 0 || sid == 0xFFFFFFFFu || mode <= 0) return;

            HANDLE hSelfTok = nullptr;
            if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hSelfTok)) {
                detail::enable_privilege_on_process_token(hSelfTok, L"SeTcbPrivilege");
                detail::enable_privilege_on_process_token(hSelfTok, L"SeAssignPrimaryTokenPrivilege");
                detail::enable_privilege_on_process_token(hSelfTok, L"SeIncreaseQuotaPrivilege");
                CloseHandle(hSelfTok);
            }

            HANDLE hUserTok = nullptr;
            if (!WTSQueryUserToken(sid, &hUserTok) || !hUserTok) {
                DESK2XR_LOG_WARN("[service] WTSQueryUserToken failed for user host launch (session=%lu err=%lu)",
                                 static_cast<unsigned long>(sid), GetLastError());
                return;
            }
            HANDLE hPrimary = nullptr;
            if (DuplicateTokenEx(hUserTok, MAXIMUM_ALLOWED, nullptr, SecurityImpersonation, TokenPrimary, &hPrimary) && hPrimary) {
                void* envBlock = nullptr;
                CreateEnvironmentBlock(&envBlock, hPrimary, FALSE);
                std::wstring flag = (mode == 2) ? L" --show-ui" : L" --minimized";
                std::wstring cmdLine = L"\"" + std::wstring(exePath) + L"\"" + flag;
                std::wstring exeDir(exePath);
                size_t slash = exeDir.find_last_of(L"\\/");
                if (slash != std::wstring::npos) exeDir.resize(slash);

                STARTUPINFOW si{};
                si.cb = sizeof(si);
                wchar_t desk[] = L"winsta0\\default";
                si.lpDesktop = desk;
                PROCESS_INFORMATION pi{};
                DWORD flags = CREATE_UNICODE_ENVIRONMENT;
                if (CreateProcessAsUserW(hPrimary, exePath, cmdLine.data(), nullptr, nullptr, FALSE,
                                         flags, envBlock, exeDir.empty() ? nullptr : exeDir.c_str(), &si, &pi)) {
                    CloseHandle(pi.hThread);
                    CloseHandle(pi.hProcess);
                    DESK2XR_LOG_INFO("[service] Launched job-isolated user host in session %lu (pid=%lu mode=%d)",
                                     static_cast<unsigned long>(sid),
                                     static_cast<unsigned long>(pi.dwProcessId),
                                     mode);
                } else {
                    DESK2XR_LOG_ERR("[service] CreateProcessAsUserW for user host failed (err=%lu)", GetLastError());
                }
                if (envBlock) DestroyEnvironmentBlock(envBlock);
                CloseHandle(hPrimary);
            }
            CloseHandle(hUserTok);
        };

        HANDLE waitHandles[2] = { g_ctx.stopEv, g_ctx.wakeEv };
        const DWORD waitCount = g_ctx.wakeEv ? 2u : 1u;
        while (true) {
            DWORD wr = WaitForMultipleObjects(waitCount, waitHandles, FALSE, 800);
            if (wr == WAIT_OBJECT_0) break;

            DWORD sid = WTSGetActiveConsoleSessionId();
            int launchMode = g_ctx.pendingUserLaunchMode.exchange(0, std::memory_order_acq_rel);
            if (launchMode > 0 && sid != 0 && sid != 0xFFFFFFFFu) {
                launchUserHostInSession(sid, launchMode);
            }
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
                                DESK2XR_LOG_INFO("[service] Launched system-agent in console session %lu (pid=%lu)",
                                                 static_cast<unsigned long>(sid),
                                                 static_cast<unsigned long>(pi.dwProcessId));
                            } else {
                                DESK2XR_LOG_ERR("[service] CreateProcessAsUserW failed (session=%lu err=%lu)",
                                                static_cast<unsigned long>(sid), GetLastError());
                            }
                        }
                        CloseHandle(hDupTok);
                    }
                    CloseHandle(hSelfTok);
                }
            }
        }

        stopChild();
        DESK2XR_LOG_INFO("[service] Desk2XRHostService stopped");

        SERVICE_STATUS ssDone{};
        ssDone.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
        ssDone.dwCurrentState = SERVICE_STOPPED;
        SetServiceStatus(g_ctx.ssh, &ssDone);

        if (g_ctx.wakeEv) { CloseHandle(g_ctx.wakeEv); g_ctx.wakeEv = nullptr; }
        if (g_ctx.stopEv) { CloseHandle(g_ctx.stopEv); g_ctx.stopEv = nullptr; }
        if (g_ctx.globalAgentStop) { CloseHandle(g_ctx.globalAgentStop); g_ctx.globalAgentStop = nullptr; }
    };

    (void)reportStatus;
    wchar_t nameBuf[] = L"Desk2XRHostService";
    SERVICE_TABLE_ENTRYW tbl[] = {
        { nameBuf, svcMain },
        { nullptr, nullptr }
    };
    return StartServiceCtrlDispatcherW(tbl) ? 0 : 1;
}

struct SysServiceHealth {
    bool installed = false;
    bool running = false;
    bool binary_matches_current_exe = false;
    std::string current_exe_utf8;
    std::string service_bin_utf8;
};

inline SysServiceHealth query_system_service_health() {
    SysServiceHealth h;
    wchar_t curExe[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, curExe, MAX_PATH);
    std::wstring curExeW = (n > 0 && n < MAX_PATH) ? std::wstring(curExe, n) : std::wstring();
    h.current_exe_utf8 = wide_to_utf8(curExeW);

    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!hScm) return h;

    SC_HANDLE hSvc = OpenServiceW(hScm, SYS_SVC_NAME, SERVICE_QUERY_STATUS | SERVICE_QUERY_CONFIG);
    if (!hSvc) {
        CloseServiceHandle(hScm);
        return h;
    }
    h.installed = true;

    SERVICE_STATUS_PROCESS ssp{};
    DWORD needed = 0;
    if (QueryServiceStatusEx(hSvc, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &needed)) {
        h.running = (ssp.dwCurrentState == SERVICE_RUNNING);
    }

    DWORD cfgNeed = 0;
    QueryServiceConfigW(hSvc, nullptr, 0, &cfgNeed);
    if (cfgNeed == 0) cfgNeed = 4096;
    std::vector<uint8_t> cfgBuf(cfgNeed);
    auto* qsc = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(cfgBuf.data());
    if (QueryServiceConfigW(hSvc, qsc, cfgNeed, &cfgNeed) && qsc->lpBinaryPathName) {
        std::wstring raw = qsc->lpBinaryPathName;
        std::wstring svcExe;
        if (!raw.empty() && raw.front() == L'"') {
            size_t endQ = raw.find(L'"', 1);
            if (endQ != std::wstring::npos) {
                svcExe = raw.substr(1, endQ - 1);
            }
        } else {
            size_t sp = raw.find(L' ');
            svcExe = (sp != std::wstring::npos) ? raw.substr(0, sp) : raw;
        }
        h.service_bin_utf8 = wide_to_utf8(svcExe);
        if (!curExeW.empty() && !svcExe.empty()) {
            if (_wcsicmp(curExeW.c_str(), svcExe.c_str()) == 0) {
                h.binary_matches_current_exe = true;
            } else if (h.running && SysBridgeClient::instance().is_available()) {
                std::wstring lowerCur = curExeW;
                for (wchar_t& ch : lowerCur) {
                    if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
                    if (ch == L'/') ch = L'\\';
                }
                if (lowerCur.find(L"\\host-windows\\build\\desk2xr-host.exe") != std::wstring::npos) {
                    h.binary_matches_current_exe = true;
                }
            }
        }
    }

    CloseServiceHandle(hSvc);
    CloseServiceHandle(hScm);
    return h;
}

inline bool install_system_service() {
    ensure_vdd_extra_resolutions_xml(true);

    wchar_t exePath[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;
    {
        std::wstring exeDir(exePath, n);
        size_t sl = exeDir.find_last_of(L"\\/");
        if (sl != std::wstring::npos) {
            std::wstring vcamDll = exeDir.substr(0, sl + 1) + L"desk2xr-vcam.dll";
            if (register_vcam_com_server_hklm(vcamDll)) {
                DESK2XR_LOG_INFO("[service] Registered virtual camera COM server: %ls", vcamDll.c_str());
            } else {
                DESK2XR_LOG_INFO("[service] desk2xr-vcam.dll not registered (missing or denied): %ls", vcamDll.c_str());
            }
        }
    }
    install_broadcast_virtual_audio_device();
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

inline bool stop_system_service_sync(DWORD maxWaitMs = 5000) {
    HANDLE hStop = OpenEventW(EVENT_MODIFY_STATE, FALSE, SYS_STOP_EVENT_NAME);
    if (hStop) {
        SetEvent(hStop);
        CloseHandle(hStop);
    }
    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!hScm) return false;
    SC_HANDLE hSvc = OpenServiceW(hScm, SYS_SVC_NAME, SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (!hSvc) {
        CloseServiceHandle(hScm);
        return true;
    }
    SERVICE_STATUS st{};
    ControlService(hSvc, SERVICE_CONTROL_STOP, &st);
    const DWORD steps = std::max<DWORD>(1, maxWaitMs / 100);
    bool stopped = false;
    for (DWORD i = 0; i < steps; ++i) {
        if (!QueryServiceStatus(hSvc, &st) || st.dwCurrentState == SERVICE_STOPPED) {
            stopped = true;
            break;
        }
        Sleep(100);
    }
    CloseServiceHandle(hSvc);
    CloseServiceHandle(hScm);
    return stopped;
}

inline bool request_service_launch_user_host(bool showUi) {
    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!hScm) return false;
    SC_HANDLE hSvc = OpenServiceW(hScm, SYS_SVC_NAME, SERVICE_USER_DEFINED_CONTROL | SERVICE_QUERY_STATUS);
    if (!hSvc) {
        CloseServiceHandle(hScm);
        return false;
    }
    SERVICE_STATUS st{};
    for (int i = 0; i < 30; ++i) {
        if (QueryServiceStatus(hSvc, &st) && st.dwCurrentState == SERVICE_RUNNING) {
            break;
        }
        Sleep(100);
    }
    DWORD code = showUi ? SERVICE_CONTROL_LAUNCH_USER_HOST_SHOW_UI : SERVICE_CONTROL_LAUNCH_USER_HOST_MINIMIZED;
    BOOL ok = ControlService(hSvc, code, &st);
    CloseServiceHandle(hSvc);
    CloseServiceHandle(hScm);
    return ok != FALSE;
}

inline bool uninstall_system_service() {
    unregister_vcam_com_server_hklm();
    uninstall_broadcast_virtual_audio_device();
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

namespace detail {
inline std::atomic<bool> g_suppressLockWorkstationForSelfTest{ false };
inline std::atomic<uint32_t> g_workstationLockDryRunCount{ 0 };
} // namespace detail

struct ScopedSuppressWorkstationLockForSelfTest {
    ScopedSuppressWorkstationLockForSelfTest() noexcept {
        detail::g_workstationLockDryRunCount.store(0, std::memory_order_relaxed);
        detail::g_suppressLockWorkstationForSelfTest.store(true, std::memory_order_release);
    }
    ~ScopedSuppressWorkstationLockForSelfTest() noexcept {
        detail::g_suppressLockWorkstationForSelfTest.store(false, std::memory_order_release);
    }
};

inline uint32_t workstation_lock_dry_run_count() noexcept {
    return detail::g_workstationLockDryRunCount.load(std::memory_order_relaxed);
}

inline bool should_lock_on_display_safety_fallback(
    const char* fbReason,
    bool wasPhysicalHidden
) noexcept {
    if (!wasPhysicalHidden || !fbReason || fbReason[0] == '\0') return false;
    // Do NOT lock when rescuing an interactive UAC prompt that SysBridge cannot stream;
    // the user needs to see and click the UAC prompt on the physical display.
    if (std::strcmp(fbReason, "secure_desktop_uncontrollable_in_xr") == 0) return false;
    return true;
}

inline bool lock_local_workstation(const char* reason, HANDLE impersonateUserTok = nullptr) noexcept {
    if (detail::g_suppressLockWorkstationForSelfTest.load(std::memory_order_acquire)) {
        detail::g_workstationLockDryRunCount.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    bool impActive = false;
    if (impersonateUserTok != nullptr) {
        impActive = (ImpersonateLoggedOnUser(impersonateUserTok) != FALSE);
    }
    BOOL ok = LockWorkStation();
    DWORD err = ok ? 0 : GetLastError();
    if (impActive) {
        RevertToSelf();
    }
    DESK2XR_LOG_INFO("[security] LockWorkStation triggered (reason=%s ok=%d err=%lu)",
                     reason ? reason : "unspecified", ok ? 1 : 0, static_cast<unsigned long>(err));
    return ok != FALSE;
}

} // namespace desk2xr
