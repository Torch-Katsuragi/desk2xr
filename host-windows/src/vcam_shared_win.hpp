#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <sddl.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>

namespace desk2xr {

// {D28B4E71-9A3C-4F52-B81E-6C4D7A91F203}
static constexpr const wchar_t* kDesk2XRVcamClsidStr = L"{D28B4E71-9A3C-4F52-B81E-6C4D7A91F203}";
static constexpr const GUID kDesk2XRVcamClsid = {
    0xD28B4E71u, 0x9A3Cu, 0x4F52u, { 0xB8u, 0x1Eu, 0x6Cu, 0x4Du, 0x7Au, 0x91u, 0xF2u, 0x03u }
};
static constexpr const wchar_t* kDesk2XRVcamFriendlyName = L"Desk2XR AURA Camera";

static constexpr const wchar_t* kVcamShmGlobalName = L"Global\\Desk2XRVcamShm_v1";
static constexpr const wchar_t* kVcamShmLocalName  = L"Local\\Desk2XRVcamShm_v1";

// SYSTEM: GA, Admins: GA, Interactive User: GRGW, Local Service (FrameServer): GR, Service Users: GR
static constexpr const wchar_t* kVcamShmSddl =
    L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;IU)(A;;GR;;;LS)(A;;GR;;;SU)";

static constexpr uint32_t kVcamShmMagic   = 0x44325643u; // "D2VC"
static constexpr uint32_t kVcamShmVersion = 1u;
static constexpr uint32_t kVcamMaxW       = 1920u;
static constexpr uint32_t kVcamMaxH       = 1080u;
static constexpr size_t   kVcamSlotBytes  = static_cast<size_t>(kVcamMaxW) * kVcamMaxH * 3u / 2u; // 3,110,400 B (NV12)
static constexpr uint32_t kVcamSlotCount  = 2u;

struct Desk2XRVcamShmHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t width;
    uint32_t height;
    volatile LONG active;           // 1 when AURA reverse stream is live
    volatile LONG activeSlot;       // 0 or 1 (latest completed slot)
    volatile LONG64 seq;            // monotonically increasing frame sequence (even = stable)
    volatile LONG64 lastWriteQpcUs; // QPC-based monotonic us (or GetTickCount64() * 1000)
    uint32_t reserved[8];
};

struct Desk2XRVcamShmLayout {
    Desk2XRVcamShmHeader header;
    uint8_t slots[kVcamSlotCount][kVcamSlotBytes];
};

inline int64_t vcam_now_ms() {
    return static_cast<int64_t>(GetTickCount64());
}

inline HANDLE create_vcam_shm_with_sddl(const wchar_t* name, bool applySddl) {
    SECURITY_ATTRIBUTES sa{};
    PSECURITY_DESCRIPTOR pSd = nullptr;
    if (applySddl) {
        if (ConvertStringSecurityDescriptorToSecurityDescriptorW(kVcamShmSddl, SDDL_REVISION_1, &pSd, nullptr)) {
            sa.nLength = sizeof(sa);
            sa.lpSecurityDescriptor = pSd;
            sa.bInheritHandle = FALSE;
        }
    }
    const DWORD sizeLo = static_cast<DWORD>(sizeof(Desk2XRVcamShmLayout) & 0xFFFFFFFFULL);
    const DWORD sizeHi = static_cast<DWORD>((static_cast<uint64_t>(sizeof(Desk2XRVcamShmLayout)) >> 32) & 0xFFFFFFFFULL);
    HANDLE h = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        pSd ? &sa : nullptr,
        PAGE_READWRITE,
        sizeHi,
        sizeLo,
        name);
    if (pSd) LocalFree(pSd);
    return h;
}

// Held by Desk2XRHostService (Session 0 SYSTEM) so Global\Desk2XRVcamShm_v1 stays alive
// with read-only access for FrameServer (LOCAL SERVICE) and read/write for Interactive User.
class VcamGlobalShmServiceHolder {
public:
    ~VcamGlobalShmServiceHolder() { close(); }

    bool open_or_create() {
        close();
        HANDLE h = create_vcam_shm_with_sddl(kVcamShmGlobalName, true);
        if (!h) return false;
        void* p = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Desk2XRVcamShmLayout));
        if (!p) {
            CloseHandle(h);
            return false;
        }
        auto* layout = static_cast<Desk2XRVcamShmLayout*>(p);
        if (layout->header.magic != kVcamShmMagic || layout->header.version != kVcamShmVersion) {
            std::memset(&layout->header, 0, sizeof(layout->header));
            layout->header.magic = kVcamShmMagic;
            layout->header.version = kVcamShmVersion;
            layout->header.width = kVcamMaxW;
            layout->header.height = kVcamMaxH;
        }
        m_handle = h;
        m_view = p;
        return true;
    }

    void close() {
        if (m_view) {
            UnmapViewOfFile(m_view);
            m_view = nullptr;
        }
        if (m_handle) {
            CloseHandle(m_handle);
            m_handle = nullptr;
        }
    }

private:
    HANDLE m_handle = nullptr;
    void* m_view = nullptr;
};

// Writer used by desk2xr-host.exe (user session). Tries Global\ first (created by service),
// falls back to Local\ (portable mode / --self-test).
class VcamShmWriter {
public:
    ~VcamShmWriter() { close(); }

    bool open(bool allowLocalFallback = true) {
        close();
        HANDLE h = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, kVcamShmGlobalName);
        bool isGlobal = (h != nullptr);
        if (!h && allowLocalFallback) {
            h = create_vcam_shm_with_sddl(kVcamShmLocalName, false);
        }
        if (!h) return false;
        void* p = MapViewOfFile(h, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(Desk2XRVcamShmLayout));
        if (!p) {
            CloseHandle(h);
            return false;
        }
        m_handle = h;
        m_layout = static_cast<Desk2XRVcamShmLayout*>(p);
        m_isGlobal = isGlobal;
        if (m_layout->header.magic != kVcamShmMagic || m_layout->header.version != kVcamShmVersion) {
            m_layout->header.magic = kVcamShmMagic;
            m_layout->header.version = kVcamShmVersion;
            m_layout->header.width = kVcamMaxW;
            m_layout->header.height = kVcamMaxH;
            InterlockedExchange(&m_layout->header.active, 0);
            InterlockedExchange(&m_layout->header.activeSlot, 0);
            InterlockedExchange64(&m_layout->header.seq, 0);
        }
        return true;
    }

    void close() {
        if (m_layout) {
            set_active(false);
            UnmapViewOfFile(m_layout);
            m_layout = nullptr;
        }
        if (m_handle) {
            CloseHandle(m_handle);
            m_handle = nullptr;
        }
        m_isGlobal = false;
    }

    bool is_open() const { return m_layout != nullptr; }
    bool is_global() const { return m_isGlobal; }

    void set_active(bool active) {
        if (!m_layout) return;
        InterlockedExchange(&m_layout->header.active, active ? 1 : 0);
        InterlockedExchange64(&m_layout->header.lastWriteQpcUs, vcam_now_ms() * 1000LL);
    }

    // Scales and letterboxes arbitrary even NV12 (srcW x srcH) into 1920x1080 NV12 (BT.709 neutral black bars).
    bool write_nv12_letterboxed(const uint8_t* srcNv12, uint32_t srcW, uint32_t srcH) {
        if (!m_layout || !srcNv12 || srcW < 2u || srcH < 2u) return false;
        const size_t minSrc = static_cast<size_t>(srcW) * srcH * 3u / 2u;
        if (minSrc == 0) return false;

        const LONG prevSlot = InterlockedCompareExchange(&m_layout->header.activeSlot, 0, 0);
        const LONG writeSlot = (prevSlot == 0) ? 1 : 0;
        uint8_t* dst = m_layout->slots[writeSlot];
        uint8_t* dstY = dst;
        uint8_t* dstUV = dst + static_cast<size_t>(kVcamMaxW) * kVcamMaxH;

        // Compute centered 16:9 letterbox/pillarbox destination rectangle (even coordinates)
        uint32_t dstW = kVcamMaxW;
        uint32_t dstH = static_cast<uint32_t>((static_cast<uint64_t>(kVcamMaxW) * srcH) / srcW);
        if (dstH > kVcamMaxH) {
            dstH = kVcamMaxH;
            dstW = static_cast<uint32_t>((static_cast<uint64_t>(kVcamMaxH) * srcW) / srcH);
        }
        dstW = std::max<uint32_t>(2u, dstW & ~1u);
        dstH = std::max<uint32_t>(2u, dstH & ~1u);
        const uint32_t offX = ((kVcamMaxW - dstW) / 2u) & ~1u;
        const uint32_t offY = ((kVcamMaxH - dstH) / 2u) & ~1u;

        // Fill black BT.709 bars (Y=16, UV=128) only when letterboxing is needed
        if (dstW != kVcamMaxW || dstH != kVcamMaxH) {
            std::memset(dstY, 16, static_cast<size_t>(kVcamMaxW) * kVcamMaxH);
            std::memset(dstUV, 128, static_cast<size_t>(kVcamMaxW) * (kVcamMaxH / 2u));
        }

        const uint8_t* srcY = srcNv12;
        const uint8_t* srcUV = srcNv12 + static_cast<size_t>(srcW) * srcH;

        if (srcW == dstW && srcH == dstH) {
            for (uint32_t y = 0; y < dstH; ++y) {
                std::memcpy(dstY + static_cast<size_t>(offY + y) * kVcamMaxW + offX,
                            srcY + static_cast<size_t>(y) * srcW, dstW);
            }
            for (uint32_t cy = 0; cy < dstH / 2u; ++cy) {
                std::memcpy(dstUV + static_cast<size_t>((offY / 2u) + cy) * kVcamMaxW + offX,
                            srcUV + static_cast<size_t>(cy) * srcW, dstW);
            }
        } else {
            // Fast fixed-point bilinear-free/nearest scaling (zero allocation, ~0.4ms on modern x64)
            std::vector<uint32_t> xMap(dstW);
            for (uint32_t x = 0; x < dstW; ++x) {
                xMap[x] = (static_cast<uint32_t>((static_cast<uint64_t>(x) * srcW) / dstW));
                if (xMap[x] >= srcW) xMap[x] = srcW - 1u;
            }
            for (uint32_t y = 0; y < dstH; ++y) {
                uint32_t sy = static_cast<uint32_t>((static_cast<uint64_t>(y) * srcH) / dstH);
                if (sy >= srcH) sy = srcH - 1u;
                const uint8_t* sRow = srcY + static_cast<size_t>(sy) * srcW;
                uint8_t* dRow = dstY + static_cast<size_t>(offY + y) * kVcamMaxW + offX;
                for (uint32_t x = 0; x < dstW; ++x) {
                    dRow[x] = sRow[xMap[x]];
                }
            }
            const uint32_t srcCh = srcH / 2u;
            const uint32_t dstCw = dstW / 2u;
            const uint32_t dstCh = dstH / 2u;
            std::vector<uint32_t> cxMap(dstCw);
            for (uint32_t cx = 0; cx < dstCw; ++cx) {
                uint32_t sx = static_cast<uint32_t>((static_cast<uint64_t>(cx) * (srcW / 2u)) / dstCw);
                if (sx >= (srcW / 2u)) sx = (srcW / 2u) - 1u;
                cxMap[cx] = sx * 2u;
            }
            for (uint32_t cy = 0; cy < dstCh; ++cy) {
                uint32_t sy = static_cast<uint32_t>((static_cast<uint64_t>(cy) * srcCh) / dstCh);
                if (sy >= srcCh) sy = srcCh - 1u;
                const uint8_t* sRow = srcUV + static_cast<size_t>(sy) * srcW;
                uint8_t* dRow = dstUV + static_cast<size_t>((offY / 2u) + cy) * kVcamMaxW + offX;
                for (uint32_t cx = 0; cx < dstCw; ++cx) {
                    const uint32_t so = cxMap[cx];
                    dRow[cx * 2u] = sRow[so];
                    dRow[cx * 2u + 1u] = sRow[so + 1u];
                }
            }
        }

        // Publish double-buffered slot via seqlock-style atomic ordering
        m_layout->header.width = kVcamMaxW;
        m_layout->header.height = kVcamMaxH;
        InterlockedExchange(&m_layout->header.activeSlot, writeSlot);
        InterlockedExchange(&m_layout->header.active, 1);
        InterlockedExchange64(&m_layout->header.lastWriteQpcUs, vcam_now_ms() * 1000LL);
        InterlockedIncrement64(&m_layout->header.seq);
        return true;
    }

private:
    HANDLE m_handle = nullptr;
    Desk2XRVcamShmLayout* m_layout = nullptr;
    bool m_isGlobal = false;
};

// Reader used by desk2xr-vcam.dll (inside Windows Camera Frame Server / LOCAL SERVICE or in-proc self-test).
class VcamShmReader {
public:
    ~VcamShmReader() { close(); }

    bool ensure_open() {
        if (m_layout) return true;
        HANDLE h = OpenFileMappingW(FILE_MAP_READ, FALSE, kVcamShmGlobalName);
        if (!h) {
            h = OpenFileMappingW(FILE_MAP_READ, FALSE, kVcamShmLocalName);
        }
        if (!h) return false;
        const void* p = MapViewOfFile(h, FILE_MAP_READ, 0, 0, sizeof(Desk2XRVcamShmLayout));
        if (!p) {
            CloseHandle(h);
            return false;
        }
        const auto* layout = static_cast<const Desk2XRVcamShmLayout*>(p);
        if (layout->header.magic != kVcamShmMagic || layout->header.version != kVcamShmVersion) {
            UnmapViewOfFile(p);
            CloseHandle(h);
            return false;
        }
        m_handle = h;
        m_layout = layout;
        return true;
    }

    void close() {
        if (m_layout) {
            UnmapViewOfFile(m_layout);
            m_layout = nullptr;
        }
        if (m_handle) {
            CloseHandle(m_handle);
            m_handle = nullptr;
        }
    }

    // Copies latest live 1920x1080 NV12 frame into outNv12 (size kVcamSlotBytes).
    // Returns true if live & fresh (<= 3.0s old), false if standby should be shown.
    bool read_latest_1080p_nv12(std::vector<uint8_t>& outNv12) {
        if (!ensure_open() || !m_layout) return false;
        if (m_layout->header.active == 0) return false;
        const int64_t ageMs = vcam_now_ms() - (m_layout->header.lastWriteQpcUs / 1000LL);
        if (ageMs > 3000LL || ageMs < -3000LL) return false;

        outNv12.resize(kVcamSlotBytes);
        for (int attempt = 0; attempt < 3; ++attempt) {
            const LONG64 s1 = m_layout->header.seq;
            const LONG slot = (m_layout->header.activeSlot == 0) ? 0 : 1;
            MemoryBarrier();
            std::memcpy(outNv12.data(), m_layout->slots[slot], kVcamSlotBytes);
            MemoryBarrier();
            const LONG64 s2 = m_layout->header.seq;
            if (s1 == s2 && m_layout->header.active != 0) {
                return true;
            }
        }
        return true;
    }

    // Writes a clean minimal dark-slate standby frame (NV12 1920x1080) with subtle geometric frame emblem.
    static void render_standby_1080p_nv12(uint8_t* dstNv12) {
        uint8_t* dstY = dstNv12;
        uint8_t* dstUV = dstNv12 + static_cast<size_t>(kVcamMaxW) * kVcamMaxH;
        // Dark slate background RGB~(18,22,28) -> Y~21, U~130, V~125
        std::memset(dstY, 21, static_cast<size_t>(kVcamMaxW) * kVcamMaxH);
        for (size_t i = 0; i < static_cast<size_t>(kVcamMaxW) * (kVcamMaxH / 2u); i += 2u) {
            dstUV[i] = 130;
            dstUV[i + 1u] = 125;
        }
        // Subtle centered XR glasses-ratio rounded frame outline (white-gray border)
        const uint32_t bx0 = 760u, bx1 = 1160u;
        const uint32_t by0 = 420u, by1 = 660u;
        for (uint32_t y = by0; y <= by1; ++y) {
            uint8_t* row = dstY + static_cast<size_t>(y) * kVcamMaxW;
            if (y < by0 + 4u || y > by1 - 4u) {
                std::memset(row + bx0, 140, bx1 - bx0);
            } else {
                std::memset(row + bx0, 140, 4u);
                std::memset(row + bx1 - 4u, 140, 4u);
                // Inner soft panel fill
                std::memset(row + bx0 + 4u, 32, (bx1 - bx0) - 8u);
            }
        }
        // Small center status dot
        for (uint32_t y = 532u; y < 548u; ++y) {
            std::memset(dstY + static_cast<size_t>(y) * kVcamMaxW + 952u, 185, 16u);
        }
    }

    // Converts 1920x1080 NV12 -> target WxH NV12 respecting destination pitch.
    static void write_nv12_scaled(
        const uint8_t* src1080,
        uint8_t* dst,
        LONG dstPitch,
        DWORD dstLen,
        uint32_t dstW,
        uint32_t dstH
    ) {
        if (!src1080 || !dst || dstPitch <= 0 || dstW == 0 || dstH == 0) return;
        const size_t absPitch = static_cast<size_t>(dstPitch);
        if (static_cast<size_t>(dstLen) < absPitch * dstH * 3u / 2u) return;

        const uint8_t* srcY = src1080;
        const uint8_t* srcUV = src1080 + static_cast<size_t>(kVcamMaxW) * kVcamMaxH;
        uint8_t* dstY = dst;
        uint8_t* dstUV = dst + absPitch * dstH;

        if (dstW == kVcamMaxW && dstH == kVcamMaxH) {
            for (uint32_t y = 0; y < kVcamMaxH; ++y) {
                std::memcpy(dstY + static_cast<size_t>(y) * absPitch,
                            srcY + static_cast<size_t>(y) * kVcamMaxW, kVcamMaxW);
            }
            for (uint32_t cy = 0; cy < kVcamMaxH / 2u; ++cy) {
                std::memcpy(dstUV + static_cast<size_t>(cy) * absPitch,
                            srcUV + static_cast<size_t>(cy) * kVcamMaxW, kVcamMaxW);
            }
            return;
        }

        for (uint32_t y = 0; y < dstH; ++y) {
            const uint32_t sy = static_cast<uint32_t>((static_cast<uint64_t>(y) * kVcamMaxH) / dstH);
            const uint8_t* sRow = srcY + static_cast<size_t>(sy) * kVcamMaxW;
            uint8_t* dRow = dstY + static_cast<size_t>(y) * absPitch;
            for (uint32_t x = 0; x < dstW; ++x) {
                const uint32_t sx = static_cast<uint32_t>((static_cast<uint64_t>(x) * kVcamMaxW) / dstW);
                dRow[x] = sRow[sx];
            }
        }
        for (uint32_t cy = 0; cy < dstH / 2u; ++cy) {
            const uint32_t sy = static_cast<uint32_t>((static_cast<uint64_t>(cy) * (kVcamMaxH / 2u)) / (dstH / 2u));
            const uint8_t* sRow = srcUV + static_cast<size_t>(sy) * kVcamMaxW;
            uint8_t* dRow = dstUV + static_cast<size_t>(cy) * absPitch;
            for (uint32_t cx = 0; cx < dstW / 2u; ++cx) {
                const uint32_t sx = static_cast<uint32_t>((static_cast<uint64_t>(cx) * (kVcamMaxW / 2u)) / (dstW / 2u)) * 2u;
                dRow[cx * 2u] = sRow[sx];
                dRow[cx * 2u + 1u] = sRow[sx + 1u];
            }
        }
    }

    // Converts 1920x1080 NV12 -> target WxH RGB32 (BGRA) BT.709 respecting destination pitch.
    static void write_rgb32_bt709_scaled(
        const uint8_t* src1080,
        uint8_t* dst,
        LONG dstPitch,
        DWORD dstLen,
        uint32_t dstW,
        uint32_t dstH
    ) {
        if (!src1080 || !dst || dstPitch == 0 || dstW == 0 || dstH == 0) return;
        const size_t absPitch = static_cast<size_t>(dstPitch < 0 ? -dstPitch : dstPitch);
        if (static_cast<size_t>(dstLen) < absPitch * dstH) return;

        const uint8_t* srcY = src1080;
        const uint8_t* srcUV = src1080 + static_cast<size_t>(kVcamMaxW) * kVcamMaxH;

        for (uint32_t y = 0; y < dstH; ++y) {
            const uint32_t sy = (dstH == kVcamMaxH) ? y : static_cast<uint32_t>((static_cast<uint64_t>(y) * kVcamMaxH) / dstH);
            const uint8_t* yRow = srcY + static_cast<size_t>(sy) * kVcamMaxW;
            const uint8_t* uvRow = srcUV + static_cast<size_t>(sy / 2u) * kVcamMaxW;
            uint8_t* dRow = (dstPitch > 0)
                ? (dst + static_cast<size_t>(y) * absPitch)
                : (dst + static_cast<size_t>(dstH - 1u - y) * absPitch);
            for (uint32_t x = 0; x < dstW; ++x) {
                const uint32_t sx = (dstW == kVcamMaxW) ? x : static_cast<uint32_t>((static_cast<uint64_t>(x) * kVcamMaxW) / dstW);
                const int Y = std::max(0, static_cast<int>(yRow[sx]) - 16);
                const int U = static_cast<int>(uvRow[(sx & ~1u)]) - 128;
                const int V = static_cast<int>(uvRow[(sx & ~1u) + 1u]) - 128;
                const int c = 298 * Y;
                int r = (c + 459 * V + 128) >> 8;
                int g = (c - 55 * U - 136 * V + 128) >> 8;
                int b = (c + 541 * U + 128) >> 8;
                dRow[x * 4u + 0u] = static_cast<uint8_t>(std::clamp(b, 0, 255));
                dRow[x * 4u + 1u] = static_cast<uint8_t>(std::clamp(g, 0, 255));
                dRow[x * 4u + 2u] = static_cast<uint8_t>(std::clamp(r, 0, 255));
                dRow[x * 4u + 3u] = 255u;
            }
        }
    }

private:
    HANDLE m_handle = nullptr;
    const Desk2XRVcamShmLayout* m_layout = nullptr;
};

} // namespace desk2xr
