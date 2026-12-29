#pragma once

#include <cstdint>

namespace desk2xr {

#pragma pack(push, 1)
struct KdvHeader {
    uint32_t magic;       // 0x4B445631 ("KDV1")
    uint16_t flags;       // bit0: keyframe, bit1: resolution changed
    uint16_t width;
    uint16_t height;
    uint16_t reserved;
    uint64_t pts_us;
    uint32_t payload_len;
};
static_assert(sizeof(KdvHeader) == 24, "KdvHeader must be 24 bytes");

struct Kdv2Header {
    uint32_t magic;            // 0x4B445632 ("KDV2")
    uint16_t flags;            // bit0..5 same as KdvHeader; bit8: av1
    uint16_t width;
    uint16_t height;
    uint8_t  codec_id;         // 0=h264, 1=hevc, 2=hevc10, 3=av1
    uint8_t  abr_tier;         // 0=USB, 1=LAN, 2=Tailscale/Direct, 3=WAN/Relay
    uint32_t frame_id;         // monotonic >= 1
    uint64_t pts_us;           // capture/encode timestamp
    uint64_t host_send_ts_us;  // steady clock microseconds before send
    uint32_t payload_len;
};
static_assert(sizeof(Kdv2Header) == 36, "Kdv2Header must be 36 bytes");

struct KdiPacket {
    uint32_t magic;       // 0x4B444931 ("KDI1")
    uint16_t cmd;
    int16_t button_or_delta;
    float norm_x;
    float norm_y;
};
static_assert(sizeof(KdiPacket) == 16, "KdiPacket must be 16 bytes");

struct KuiPacket {
    uint32_t magic;       // 0x4B554931 ("KUI1")
    uint64_t session_key;
    uint32_t seq;
    KdiPacket kdi;
};
static_assert(sizeof(KuiPacket) == 32, "KuiPacket must be 32 bytes");

struct KdvVrHeader {
    uint32_t magic;        // 0x4B445652 ("KDVR")
    uint16_t flags;        // KDVR_FLAG_*
    uint16_t width;        // total SBS width
    uint16_t height;       // SBS height
    uint8_t  codec_id;     // 0=h264, 1=hevc, 2=hevc10, 3=av1
    uint8_t  quality_tier; // 0=Light, 1=Standard, 2=Native, 3=Smooth90
    uint32_t frame_id;     // monotonic >= 1
    uint32_t pose_seq;     // source HMD poseSeq used for rendering
    float    hmd_quat[4];  // {x, y, z, w} source HMD orientation
    float    hmd_pos[3];   // {x, y, z} source HMD position (meters)
    uint64_t pts_us;
    uint32_t payload_len;
    uint32_t reserved;
};
static_assert(sizeof(KdvVrHeader) == 64, "KdvVrHeader must be 64 bytes");
#pragma pack(pop)

inline constexpr uint32_t KDV1_MAGIC = 0x4B445631u;
inline constexpr uint32_t KDV2_MAGIC = 0x4B445632u;
inline constexpr uint32_t KDVR_MAGIC = 0x4B445652u;
inline constexpr uint32_t KDI1_MAGIC = 0x4B444931u;
inline constexpr uint32_t KUI1_MAGIC = 0x4B554931u;
inline constexpr uint16_t KDVR_FLAG_KEYFRAME       = 0x0001u;
inline constexpr uint16_t KDVR_FLAG_RES_CHANGED    = 0x0002u;
inline constexpr uint16_t KDVR_FLAG_IDLE_KEEPALIVE = 0x0004u;
inline constexpr uint16_t KDVR_FLAG_TEST_PATTERN   = 0x0008u;
inline constexpr uint16_t KDV_FLAG_IDLE_KEEPALIVE          = 0x0004u;
inline constexpr uint16_t KDV_FLAG_AV1                     = 0x0100u;
inline constexpr uint16_t KDV_FLAG_CURSOR_LOCKED           = 0x0200u;
inline constexpr uint16_t KDV_FLAG_HOST_SHUTDOWN           = 0x0010u;
inline constexpr uint16_t KDV_FLAG_HOST_SHUTDOWN_CANCELLED = 0x0020u;
inline constexpr uint16_t KDV_FLAG_XRVIEW_EXCL_CAPTURE     = 0x0040u;
inline constexpr uint16_t KDV_FLAG_XRVIEW_EXCL_VALID       = 0x0080u;
// When set on KDV1 over /xr_view?mode=push:
//   width    = sample rate Hz (48000)
//   height   = channel count (2 = stereo interleaved PCM16LE, 1 = mono PCM16LE)
//   reserved = source bitmask (0x0001 = AudioPlaybackCapture, 0x0002 = AURA Mic)
//   pts_us   = CLOCK_MONOTONIC timestamp in microseconds (matches MediaCodec video pts_us)
inline constexpr uint16_t KDV_FLAG_XRVIEW_AUDIO_PCM        = 0x0400u;
// Control packet on /xr_view?mode=push: UTF-8 language code (e.g. "en", "ja", "zh-CN")
inline constexpr uint16_t KDV_FLAG_XRVIEW_LANG_UTF8        = 0x0800u;
// Set on /stream KDV1/KDV2 placeholder keepalive frames when Windows is on a
// secure desktop (Winlogon / UAC) that SysBridge cannot currently capture.
inline constexpr uint16_t KDV_FLAG_SECURE_DESKTOP_BLOCKED  = 0x1000u;
// Set on /stream?type=shell&id=taskbar frames while Start Menu, Search,
// Quick Settings, Notification Center, Jump List, or Tray popup is uncloaked.
inline constexpr uint16_t KDV_FLAG_SHELL_FLYOUT_OPEN       = 0x2000u;
// Set immediately on /stream KDV1/KDV2 frames whenever Windows is on a
// secure desktop (Winlogon / UAC / Lock screen), regardless of whether
// SysBridge is capturing it or the stream is a window/shell placeholder.
inline constexpr uint16_t KDV_FLAG_SECURE_DESKTOP_ACTIVE   = 0x4000u;
// Control packet (payload_len == 0) telling the client that an ephemeral
// stream (shell:flyout or secure:desktop) has completed and must close now.
inline constexpr uint16_t KDV_FLAG_EPHEMERAL_STREAM_CLOSE  = 0x8000u;

} // namespace desk2xr
