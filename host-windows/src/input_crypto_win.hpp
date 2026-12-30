#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace desk2xr {

inline constexpr uint32_t KDE1_MAGIC = 0x4B444531u; // "KDE1"
inline constexpr uint32_t KUE1_MAGIC = 0x4B554531u; // "KUE1"
inline constexpr uint32_t KDE2_MAGIC = 0x4B444532u; // "KDE2"
inline constexpr uint32_t KUE2_MAGIC = 0x4B554532u; // "KUE2"
inline constexpr uint8_t  D2X_PROTO_VER_2 = 2u;
inline constexpr uint8_t  D2X_DIR_C2H = 0u;
inline constexpr uint8_t  D2X_DIR_H2C = 1u;
inline constexpr uint8_t  D2X_CHAN_INPUT    = 0u;
inline constexpr uint8_t  D2X_CHAN_FEEDBACK = 1u;
inline constexpr uint8_t  D2X_CHAN_DECK     = 2u;
inline constexpr uint8_t  D2X_CHAN_GAMEPAD  = 3u;
inline constexpr uint8_t  D2X_CHAN_CONTROL  = 4u;
inline constexpr uint8_t  D2X_CHAN_COUNT    = 5u;
inline constexpr uint16_t D2X_TYPE_FEEDBACK_METRICS    = 1u;
inline constexpr uint16_t D2X_TYPE_DECK_STATE          = 1u;
inline constexpr uint16_t D2X_TYPE_DECK_ACTION         = 2u;
inline constexpr uint16_t D2X_TYPE_GAMEPAD_STATE       = 1u;
inline constexpr uint16_t D2X_TYPE_GAMEPAD_FEEDBACK    = 2u;
inline constexpr uint16_t D2X_TYPE_CTRL_SET_WIN_H_HOOK = 1u;
inline constexpr uint16_t D2X_TYPE_CTRL_OPEN_AURA_VOICE = 2u;
inline constexpr uint16_t D2X_TYPE_CTRL_SHELL_VIEWPORT = 3u;
inline constexpr uint16_t D2X_TYPE_CTRL_SECURE_DESKTOP = 4u;
inline constexpr uint16_t D2X_TYPE_CTRL_WINDOWS_EPOCH     = 5u;
inline constexpr uint16_t D2X_TYPE_CTRL_IDLE_KEEPALIVE    = 6u;
inline constexpr uint16_t D2X_TYPE_CTRL_STREAM_FPS_CAP    = 7u;
inline constexpr uint16_t D2X_TYPE_CTRL_HOST_NOTIFICATION = 8u;
inline constexpr uint16_t D2X_TYPE_CTRL_STEREO_HINT       = 9u;
inline constexpr uint16_t D2X_TYPE_CTRL_VR_SESSION_CONFIG = 16u;
inline constexpr uint16_t D2X_TYPE_CTRL_VR_HMD_HAND_POSE  = 17u;
inline constexpr uint16_t D2X_TYPE_CTRL_VR_INPUT_STATE    = 18u;
inline constexpr uint16_t D2X_TYPE_CTRL_VR_FRAME_POSE_TAG = 19u;
inline constexpr uint8_t  D2X_STEREO_MODE_NONE            = 0u;
inline constexpr uint8_t  D2X_STEREO_MODE_HALF_SBS        = 1u;
inline constexpr uint8_t  D2X_STEREO_MODE_FULL_SBS        = 2u;
inline constexpr uint8_t  D2X_STEREO_MODE_HALF_TB         = 3u;
inline constexpr uint8_t  D2X_STEREO_MODE_FULL_TB         = 4u;
inline constexpr uint16_t D2X_STEREO_HINT_FLAG_TITLE       = 0x0001u;
inline constexpr uint16_t D2X_STEREO_HINT_FLAG_FULL_ASPECT = 0x0002u;
inline constexpr uint16_t D2X_FB_FLAG_DECODER_BACKLOG    = 0x0002u;
inline constexpr uint16_t D2X_FB_FLAG_IDLE_KEEPALIVE_ACK = 0x0004u;
inline constexpr uint8_t  D2X_GAMEPAD_STATUS_OK            = 0u;
inline constexpr uint8_t  D2X_GAMEPAD_STATUS_VIGEM_MISSING = 1u;
inline constexpr uint8_t  D2X_MOD_CTRL  = 0x01u;
inline constexpr uint8_t  D2X_MOD_SHIFT = 0x02u;
inline constexpr uint8_t  D2X_MOD_ALT   = 0x04u;
inline constexpr uint8_t  D2X_MOD_WIN   = 0x08u;
inline constexpr uint8_t  D2X_ACT_ESC          = 1u;
inline constexpr uint8_t  D2X_ACT_TAB          = 2u;
inline constexpr uint8_t  D2X_ACT_COPY         = 3u;
inline constexpr uint8_t  D2X_ACT_PASTE        = 4u;
inline constexpr uint8_t  D2X_ACT_CUT          = 5u;
inline constexpr uint8_t  D2X_ACT_UNDO         = 6u;
inline constexpr uint8_t  D2X_ACT_REDO         = 7u;
inline constexpr uint8_t  D2X_ACT_SELECT_ALL   = 8u;
inline constexpr uint8_t  D2X_ACT_ALT_TAB_STEP = 9u;
inline constexpr uint8_t  D2X_ACT_ALT_TAB_DONE = 10u;
inline constexpr uint8_t  D2X_ACT_SNIP         = 11u;
inline constexpr uint8_t  D2X_ACT_TASK_VIEW    = 12u;
inline constexpr uint8_t  D2X_ACT_ENTER        = 13u;
inline constexpr uint8_t  D2X_ACT_BACKSPACE    = 14u;
inline constexpr uint8_t  D2X_ACT_VOICE_TYPING = 15u;
inline constexpr uint8_t  D2X_ACT_LOCK_PC      = 16u;
inline constexpr size_t   D2X_V2_MAX_PAYLOAD = 1024u;

#pragma pack(push, 1)
struct KdePacket {
    uint32_t magic;         // KDE1_MAGIC
    uint64_t seq;           // strictly monotonic >= 1
    uint8_t ciphertext[12]; // AES-256-GCM([cmd:2][button_or_delta:2][norm_x:4][norm_y:4])
    uint8_t tag[16];        // 128-bit GCM tag
};
static_assert(sizeof(KdePacket) == 40, "KdePacket must be 40 bytes");

struct KuePacket {
    uint32_t magic;         // KUE1_MAGIC
    uint64_t session_key;
    uint32_t seq;           // strictly monotonic >= 1
    uint8_t ciphertext[12]; // AES-256-GCM([cmd:2][button_or_delta:2][norm_x:4][norm_y:4])
    uint8_t tag[16];        // 128-bit GCM tag
};
static_assert(sizeof(KuePacket) == 44, "KuePacket must be 44 bytes");

struct Kde2Header {
    uint32_t magic;       // KDE2_MAGIC
    uint8_t  ver;         // D2X_PROTO_VER_2
    uint8_t  chan;        // D2X_CHAN_*
    uint16_t type;        // message subtype inside channel
    uint16_t payload_len; // ciphertext byte length (== plaintext byte length)
    uint16_t flags;       // reserved
    uint64_t seq;         // strictly monotonic >= 1 per (dir, chan)
};
static_assert(sizeof(Kde2Header) == 20, "Kde2Header must be 20 bytes");

struct Kue2Header {
    uint32_t magic;       // KUE2_MAGIC
    uint64_t session_key; // per-stream UDP key
    uint8_t  ver;         // D2X_PROTO_VER_2
    uint8_t  chan;        // D2X_CHAN_*
    uint16_t type;        // message subtype inside channel
    uint16_t payload_len; // ciphertext byte length (== plaintext byte length)
    uint16_t flags;       // reserved
    uint32_t seq;         // monotonic >= 1 per (dir, chan)
};
static_assert(sizeof(Kue2Header) == 24, "Kue2Header must be 24 bytes");

struct D2xFeedbackPayload {
    uint32_t highest_frame_id;
    uint32_t rx_bytes_delta;
    uint16_t rx_frames_delta;
    uint16_t decode_avg_us_div10;
    int32_t  owd_slope_us_per_s;
    uint16_t decode_queue_depth;
    uint16_t client_flags;
    uint32_t interval_ms;
};
static_assert(sizeof(D2xFeedbackPayload) == 24, "D2xFeedbackPayload must be 24 bytes");

inline bool is_feedback_liveness_ack(const D2xFeedbackPayload& fb) noexcept {
    return fb.rx_frames_delta > 0u ||
           ((fb.client_flags & D2X_FB_FLAG_IDLE_KEEPALIVE_ACK) != 0u);
}

struct D2xDeckPayload {
    uint8_t  latched_mods;
    uint8_t  locked_mods;
    uint8_t  action_id;
    uint8_t  reserved;
    int16_t  param1;
    uint16_t flags;
};
static_assert(sizeof(D2xDeckPayload) == 8, "D2xDeckPayload must be 8 bytes");

struct D2xGamepadPayload {
    uint8_t  slot;          // 0..3
    uint8_t  active;        // 1 = active/plugged, 0 = unplug
    uint16_t buttons;       // XUSB_BUTTON bitmask
    uint8_t  left_trigger;  // 0..255
    uint8_t  right_trigger; // 0..255
    int16_t  thumb_lx;      // -32768..32767 (+right)
    int16_t  thumb_ly;      // -32768..32767 (+up)
    int16_t  thumb_rx;      // -32768..32767 (+right)
    int16_t  thumb_ry;      // -32768..32767 (+up)
    uint16_t reserved;
};
static_assert(sizeof(D2xGamepadPayload) == 16, "D2xGamepadPayload must be 16 bytes");

struct D2xVrSessionConfigPayload {
    uint8_t  quality_tier; // 0=Light, 1=Standard, 2=Native, 3=Smooth90
    uint8_t  cutout_mode;  // 0=Off, 1=Desk, 2=Floor
    uint8_t  test_pattern; // 0=live SteamVR, 1=synthetic stereo grid
    uint8_t  dance_lock;   // 0=normal, 1=locked
    float    vr_luminance; // 0.20..1.00
    uint16_t target_fps;   // optional override (0 = tier default)
    uint16_t reserved;
};
static_assert(sizeof(D2xVrSessionConfigPayload) == 12, "D2xVrSessionConfigPayload must be 12 bytes");

struct D2xVrHmdPosePayload {
    uint32_t pose_seq;
    uint64_t client_time_ns;
    float    hmd_pos[3];
    float    hmd_quat[4];
    float    hmd_ang_vel[3];
    float    hmd_lin_vel[3];
};
static_assert(sizeof(D2xVrHmdPosePayload) == 64, "D2xVrHmdPosePayload must be 64 bytes");

struct D2xVrInputStatePayload {
    uint8_t  side; // 0=left, 1=right
    uint8_t  flags;
    uint16_t reserved;
    float    aim_pose[7];
    float    grip_pose[7];
    float    trigger_val;
    float    grip_val;
    float    thumbstick[2];
    uint32_t buttons_mask;
    float    hand_confidence;
};
static_assert(sizeof(D2xVrInputStatePayload) == 84, "D2xVrInputStatePayload must be 84 bytes");

struct D2xGamepadFeedbackPayload {
    uint8_t slot;
    uint8_t status;       // D2X_GAMEPAD_STATUS_*
    uint8_t large_motor;  // 0..255
    uint8_t small_motor;  // 0..255
    uint8_t led_number;
    uint8_t reserved[3];
};
static_assert(sizeof(D2xGamepadFeedbackPayload) == 8, "D2xGamepadFeedbackPayload must be 8 bytes");

struct D2xShellViewportPayload {
    uint16_t mon_w;
    uint16_t mon_h;
    uint16_t systray_l;
    uint16_t systray_t;
    uint16_t systray_r;
    uint16_t systray_b;
    uint16_t flyout_l;
    uint16_t flyout_t;
    uint16_t flyout_r;
    uint16_t flyout_b;
};
static_assert(sizeof(D2xShellViewportPayload) == 20, "D2xShellViewportPayload must be 20 bytes");

struct D2xSecureDesktopPayload {
    uint8_t  active;
    uint16_t primary_w;
    uint16_t primary_h;
};
static_assert(sizeof(D2xSecureDesktopPayload) == 5, "D2xSecureDesktopPayload must be 5 bytes");

struct D2xWindowsEpochPayload {
    uint32_t epoch;
};
static_assert(sizeof(D2xWindowsEpochPayload) == 4, "D2xWindowsEpochPayload must be 4 bytes");

struct D2xStereoHintPayload {
    uint8_t  mode;        // D2X_STEREO_MODE_*
    uint8_t  confidence;  // 0..100
    uint16_t flags;       // D2X_STEREO_HINT_FLAG_*
    uint32_t reserved;    // 0
};
static_assert(sizeof(D2xStereoHintPayload) == 8, "D2xStereoHintPayload must be 8 bytes");
#pragma pack(pop)

inline bool hmac_sha256_bcrypt(
    const void* key, size_t keyLen,
    const void* data, size_t dataLen,
    std::array<uint8_t, 32>& outMac
) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0) {
        return false;
    }
    DWORD objSize = 0, cbData = 0, hashLen = 0;
    bool ok = false;
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objSize), sizeof(objSize), &cbData, 0) == 0 &&
        BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashLen), sizeof(hashLen), &cbData, 0) == 0 &&
        objSize > 0 && hashLen == 32) {
        std::vector<uint8_t> hashObj(objSize);
        uint8_t dummyKey = 0;
        PUCHAR kPtr = (key && keyLen > 0) ? reinterpret_cast<PUCHAR>(const_cast<void*>(key)) : &dummyKey;
        if (BCryptCreateHash(hAlg, &hHash, hashObj.data(), objSize, kPtr, static_cast<ULONG>(keyLen), 0) == 0) {
            uint8_t dummyData = 0;
            PUCHAR dPtr = (data && dataLen > 0) ? reinterpret_cast<PUCHAR>(const_cast<void*>(data)) : &dummyData;
            if (BCryptHashData(hHash, dPtr, static_cast<ULONG>(dataLen), 0) == 0 &&
                BCryptFinishHash(hHash, outMac.data(), static_cast<ULONG>(outMac.size()), 0) == 0) {
                ok = true;
            }
            BCryptDestroyHash(hHash);
        }
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
}

inline bool derive_v2_channel_aes256_key(
    const std::string& authToken,
    const std::string& nonceHex,
    uint8_t dir,
    uint8_t chan,
    std::array<uint8_t, 32>& outKey
) {
    if (authToken.empty() || nonceHex.empty()) return false;
    std::string salt = "Desk2XR-v2-Salt|" + nonceHex;
    std::array<uint8_t, 32> prk{};
    if (!hmac_sha256_bcrypt(salt.data(), salt.size(), authToken.data(), authToken.size(), prk)) {
        return false;
    }
    uint8_t info[11] = {
        'd', '2', 'x', '/', 'v', '2', '|',
        static_cast<uint8_t>('0' + (dir % 10)), '|',
        static_cast<uint8_t>('0' + (chan % 10)), 0x01u
    };
    bool ok = hmac_sha256_bcrypt(prk.data(), prk.size(), info, sizeof(info), outKey);
    std::fill(prk.begin(), prk.end(), 0);
    return ok;
}

class ReplayWindow1024 {
public:
    void reset() {
        m_maxSeq = 0;
        m_bits.fill(0);
    }

    bool can_accept(uint64_t seq) const {
        if (seq == 0) return false;
        if (m_maxSeq == 0 || seq > m_maxSeq) return true;
        uint64_t diff = m_maxSeq - seq;
        if (diff >= 1024u) return false;
        return ((m_bits[diff / 64u] >> (diff % 64u)) & 1ULL) == 0ULL;
    }

    bool mark_accepted(uint64_t seq) {
        if (!can_accept(seq)) return false;
        if (m_maxSeq == 0) {
            m_maxSeq = seq;
            m_bits.fill(0);
            m_bits[0] = 1ULL;
            return true;
        }
        if (seq > m_maxSeq) {
            uint64_t shift = seq - m_maxSeq;
            if (shift >= 1024u) {
                m_bits.fill(0);
            } else {
                size_t wordShift = static_cast<size_t>(shift / 64u);
                size_t bitShift = static_cast<size_t>(shift % 64u);
                for (int i = 15; i >= 0; --i) {
                    uint64_t v = 0;
                    if (i >= static_cast<int>(wordShift)) {
                        v = m_bits[static_cast<size_t>(i) - wordShift] << bitShift;
                        if (bitShift > 0 && (i - static_cast<int>(wordShift) - 1) >= 0) {
                            v |= m_bits[static_cast<size_t>(i) - wordShift - 1] >> (64u - bitShift);
                        }
                    }
                    m_bits[static_cast<size_t>(i)] = v;
                }
            }
            m_maxSeq = seq;
            m_bits[0] |= 1ULL;
            return true;
        }
        uint64_t diff = m_maxSeq - seq;
        m_bits[diff / 64u] |= (1ULL << (diff % 64u));
        return true;
    }

private:
    uint64_t m_maxSeq = 0;
    std::array<uint64_t, 16> m_bits{};
};

class V2ChannelCipher {
public:
    V2ChannelCipher() = default;
    ~V2ChannelCipher() { reset(); }

    V2ChannelCipher(const V2ChannelCipher&) = delete;
    V2ChannelCipher& operator=(const V2ChannelCipher&) = delete;

    bool init(const std::array<uint8_t, 32>& keyBytes, uint8_t dir, uint8_t chan) {
        std::lock_guard<std::mutex> lk(m_mtx);
        reset_locked();
        m_dir = dir;
        m_chan = chan;

        if (BCryptOpenAlgorithmProvider(&m_hAlg, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) {
            return false;
        }
        if (BCryptSetProperty(m_hAlg, BCRYPT_CHAINING_MODE,
                              reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                              sizeof(BCRYPT_CHAIN_MODE_GCM), 0) != 0) {
            reset_locked();
            return false;
        }
        DWORD objLen = 0, cbData = 0;
        if (BCryptGetProperty(m_hAlg, BCRYPT_OBJECT_LENGTH,
                              reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &cbData, 0) != 0 || objLen == 0) {
            reset_locked();
            return false;
        }
        m_keyObj.resize(objLen);
        if (BCryptGenerateSymmetricKey(m_hAlg, &m_hKey, m_keyObj.data(), objLen,
                                       const_cast<PUCHAR>(keyBytes.data()),
                                       static_cast<ULONG>(keyBytes.size()), 0) != 0) {
            reset_locked();
            return false;
        }
        m_ready = true;
        return true;
    }

    bool encrypt_kde2(
        uint16_t type,
        uint16_t flags,
        uint64_t seq,
        const uint8_t* plain,
        uint16_t plainLen,
        std::vector<uint8_t>& outFrame
    ) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_ready || seq == 0 || plainLen > D2X_V2_MAX_PAYLOAD) return false;
        if (plainLen > 0 && !plain) return false;

        Kde2Header hdr{};
        hdr.magic = KDE2_MAGIC;
        hdr.ver = D2X_PROTO_VER_2;
        hdr.chan = m_chan;
        hdr.type = type;
        hdr.payload_len = plainLen;
        hdr.flags = flags;
        hdr.seq = seq;

        uint8_t iv[12]{ 'K', '2', m_dir, m_chan };
        std::memcpy(iv + 4, &seq, 8);

        outFrame.resize(sizeof(Kde2Header) + plainLen + 16u);
        std::memcpy(outFrame.data(), &hdr, sizeof(hdr));
        uint8_t* ct = outFrame.data() + sizeof(Kde2Header);
        uint8_t* tag = ct + plainLen;
        if (!crypt_var(true, iv, reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr), plain, ct, plainLen, tag)) {
            outFrame.clear();
            return false;
        }
        return true;
    }

    bool decrypt_kde2(
        const Kde2Header& hdr,
        const uint8_t* ct,
        const uint8_t tag16[16],
        std::vector<uint8_t>& outPlain
    ) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_ready || hdr.magic != KDE2_MAGIC || hdr.ver != D2X_PROTO_VER_2 ||
            hdr.chan != m_chan || hdr.seq == 0 || hdr.payload_len > D2X_V2_MAX_PAYLOAD) {
            return false;
        }
        if (hdr.seq <= m_lastTcpSeq) return false;
        if (hdr.payload_len > 0 && !ct) return false;

        uint8_t iv[12]{ 'K', '2', m_dir, m_chan };
        std::memcpy(iv + 4, &hdr.seq, 8);
        outPlain.resize(hdr.payload_len);
        if (!crypt_var(false, iv, reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr),
                       ct, outPlain.data(), hdr.payload_len, const_cast<uint8_t*>(tag16))) {
            outPlain.clear();
            return false;
        }
        m_lastTcpSeq = hdr.seq;
        return true;
    }

    bool encrypt_kue2(
        uint64_t sessionKey,
        uint16_t type,
        uint16_t flags,
        uint32_t seq,
        const uint8_t* plain,
        uint16_t plainLen,
        std::vector<uint8_t>& outFrame
    ) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_ready || seq == 0 || sessionKey == 0 || plainLen > D2X_V2_MAX_PAYLOAD) return false;
        if (plainLen > 0 && !plain) return false;

        Kue2Header hdr{};
        hdr.magic = KUE2_MAGIC;
        hdr.session_key = sessionKey;
        hdr.ver = D2X_PROTO_VER_2;
        hdr.chan = m_chan;
        hdr.type = type;
        hdr.payload_len = plainLen;
        hdr.flags = flags;
        hdr.seq = seq;

        uint8_t iv[12]{ 'U', '2', m_dir, m_chan };
        uint32_t lowKey = static_cast<uint32_t>(sessionKey & 0xFFFFFFFFu);
        std::memcpy(iv + 4, &lowKey, 4);
        std::memcpy(iv + 8, &seq, 4);

        outFrame.resize(sizeof(Kue2Header) + plainLen + 16u);
        std::memcpy(outFrame.data(), &hdr, sizeof(hdr));
        uint8_t* ct = outFrame.data() + sizeof(Kue2Header);
        uint8_t* tag = ct + plainLen;
        if (!crypt_var(true, iv, reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr), plain, ct, plainLen, tag)) {
            outFrame.clear();
            return false;
        }
        return true;
    }

    bool decrypt_kue2(
        const Kue2Header& hdr,
        const uint8_t* ct,
        const uint8_t tag16[16],
        std::vector<uint8_t>& outPlain
    ) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_ready || hdr.magic != KUE2_MAGIC || hdr.ver != D2X_PROTO_VER_2 ||
            hdr.chan != m_chan || hdr.seq == 0 || hdr.session_key == 0 || hdr.payload_len > D2X_V2_MAX_PAYLOAD) {
            return false;
        }
        if (!m_udpReplay.can_accept(hdr.seq)) return false;
        if (hdr.payload_len > 0 && !ct) return false;

        uint8_t iv[12]{ 'U', '2', m_dir, m_chan };
        uint32_t lowKey = static_cast<uint32_t>(hdr.session_key & 0xFFFFFFFFu);
        std::memcpy(iv + 4, &lowKey, 4);
        std::memcpy(iv + 8, &hdr.seq, 4);

        outPlain.resize(hdr.payload_len);
        if (!crypt_var(false, iv, reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr),
                       ct, outPlain.data(), hdr.payload_len, const_cast<uint8_t*>(tag16))) {
            outPlain.clear();
            return false;
        }
        return m_udpReplay.mark_accepted(hdr.seq);
    }

    void reset() {
        std::lock_guard<std::mutex> lk(m_mtx);
        reset_locked();
    }

private:
    void reset_locked() {
        m_ready = false;
        m_lastTcpSeq = 0;
        m_udpReplay.reset();
        if (m_hKey) {
            BCryptDestroyKey(m_hKey);
            m_hKey = nullptr;
        }
        if (m_hAlg) {
            BCryptCloseAlgorithmProvider(m_hAlg, 0);
            m_hAlg = nullptr;
        }
        std::fill(m_keyObj.begin(), m_keyObj.end(), 0);
        m_keyObj.clear();
    }

    bool crypt_var(
        bool encrypt,
        const uint8_t iv12[12],
        const uint8_t* aad,
        ULONG aadLen,
        const uint8_t* inBuf,
        uint8_t* outBuf,
        uint16_t len,
        uint8_t tag16[16]
    ) {
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
        BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
        authInfo.pbNonce = const_cast<PUCHAR>(iv12);
        authInfo.cbNonce = 12;
        authInfo.pbAuthData = const_cast<PUCHAR>(aad);
        authInfo.cbAuthData = aadLen;
        authInfo.pbTag = tag16;
        authInfo.cbTag = 16;

        uint8_t dummy = 0;
        PUCHAR inPtr = (len > 0 && inBuf) ? const_cast<PUCHAR>(inBuf) : &dummy;
        PUCHAR outPtr = (len > 0 && outBuf) ? outBuf : &dummy;
        ULONG outLen = 0;
        NTSTATUS st = encrypt
            ? BCryptEncrypt(m_hKey, inPtr, len, &authInfo, nullptr, 0, outPtr, len, &outLen, 0)
            : BCryptDecrypt(m_hKey, inPtr, len, &authInfo, nullptr, 0, outPtr, len, &outLen, 0);
        return st == 0 && outLen == len;
    }

    std::mutex m_mtx;
    BCRYPT_ALG_HANDLE m_hAlg = nullptr;
    BCRYPT_KEY_HANDLE m_hKey = nullptr;
    std::vector<uint8_t> m_keyObj;
    uint8_t m_dir = 0;
    uint8_t m_chan = 0;
    uint64_t m_lastTcpSeq = 0;
    ReplayWindow1024 m_udpReplay;
    bool m_ready = false;
};

class V2SessionCiphers {
public:
    bool init(const std::string& authToken, const std::string& nonceHex, uint8_t dir) {
        bool allOk = true;
        for (uint8_t ch = 0; ch < D2X_CHAN_COUNT; ++ch) {
            std::array<uint8_t, 32> key{};
            if (!derive_v2_channel_aes256_key(authToken, nonceHex, dir, ch, key) ||
                !m_chans[ch].init(key, dir, ch)) {
                allOk = false;
            }
            std::fill(key.begin(), key.end(), 0);
            if (!allOk) {
                reset();
                return false;
            }
        }
        m_ready = true;
        return true;
    }

    bool is_ready() const { return m_ready; }

    V2ChannelCipher* channel(uint8_t chan) {
        if (!m_ready || chan >= D2X_CHAN_COUNT) return nullptr;
        return &m_chans[chan];
    }

    void reset() {
        m_ready = false;
        for (auto& c : m_chans) c.reset();
    }

private:
    std::array<V2ChannelCipher, D2X_CHAN_COUNT> m_chans;
    bool m_ready = false;
};

inline bool generate_random_nonce_hex(std::string& outHex) {
    outHex.clear();
    uint8_t raw[16]{};
    if (BCryptGenRandom(nullptr, raw, sizeof(raw), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        return false;
    }
    static constexpr char kHex[] = "0123456789abcdef";
    outHex.reserve(32);
    for (uint8_t b : raw) {
        outHex.push_back(kHex[(b >> 4) & 0xF]);
        outHex.push_back(kHex[b & 0xF]);
    }
    return true;
}

inline bool derive_input_aes256_key(
    const std::string& authToken,
    const std::string& nonceHex,
    std::array<uint8_t, 32>& outKey
) {
    if (authToken.empty() || nonceHex.empty()) return false;
    std::string material = "Desk2XR-Input-AES256GCM-v1|" + authToken + "|" + nonceHex;

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        return false;
    }
    DWORD objSize = 0, cbData = 0, hashLen = 0;
    bool ok = false;
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objSize), sizeof(objSize), &cbData, 0) == 0 &&
        BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashLen), sizeof(hashLen), &cbData, 0) == 0 &&
        objSize > 0 && hashLen == 32) {
        std::vector<uint8_t> hashObj(objSize);
        if (BCryptCreateHash(hAlg, &hHash, hashObj.data(), objSize, nullptr, 0, 0) == 0) {
            if (BCryptHashData(hHash, reinterpret_cast<PUCHAR>(material.data()),
                               static_cast<ULONG>(material.size()), 0) == 0 &&
                BCryptFinishHash(hHash, outKey.data(), static_cast<ULONG>(outKey.size()), 0) == 0) {
                ok = true;
            }
            BCryptDestroyHash(hHash);
        }
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    std::fill(material.begin(), material.end(), '\0');
    return ok;
}

class InputAesGcmCipher {
public:
    InputAesGcmCipher() = default;
    ~InputAesGcmCipher() { reset(); }

    InputAesGcmCipher(const InputAesGcmCipher&) = delete;
    InputAesGcmCipher& operator=(const InputAesGcmCipher&) = delete;

    bool init(const std::array<uint8_t, 32>& keyBytes) {
        std::lock_guard<std::mutex> lk(m_mtx);
        reset_locked();

        if (BCryptOpenAlgorithmProvider(&m_hAlg, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) {
            return false;
        }
        if (BCryptSetProperty(m_hAlg, BCRYPT_CHAINING_MODE,
                              reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                              sizeof(BCRYPT_CHAIN_MODE_GCM), 0) != 0) {
            reset_locked();
            return false;
        }
        DWORD objLen = 0, cbData = 0;
        if (BCryptGetProperty(m_hAlg, BCRYPT_OBJECT_LENGTH,
                              reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &cbData, 0) != 0 || objLen == 0) {
            reset_locked();
            return false;
        }
        m_keyObj.resize(objLen);
        if (BCryptGenerateSymmetricKey(m_hAlg, &m_hKey, m_keyObj.data(), objLen,
                                       const_cast<PUCHAR>(keyBytes.data()),
                                       static_cast<ULONG>(keyBytes.size()), 0) != 0) {
            reset_locked();
            return false;
        }
        m_lastTcpSeq = 0;
        m_lastUdpSeq = 0;
        m_ready = true;
        return true;
    }

    bool is_ready() const { return m_ready; }

    static void make_tcp_iv(uint64_t seq, uint8_t outIv[12]) {
        outIv[0] = 'T'; outIv[1] = 'C'; outIv[2] = 'P'; outIv[3] = '1';
        std::memcpy(outIv + 4, &seq, 8);
    }

    static void make_udp_iv(uint64_t sessionKey, uint32_t seq, uint8_t outIv[12]) {
        outIv[0] = 'U'; outIv[1] = 'D'; outIv[2] = 'P'; outIv[3] = '1';
        uint32_t lowKey = static_cast<uint32_t>(sessionKey & 0xFFFFFFFFu);
        std::memcpy(outIv + 4, &lowKey, 4);
        std::memcpy(outIv + 8, &seq, 4);
    }

    bool encrypt_kde(uint64_t seq, const uint8_t plain12[12], KdePacket& outPkt) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_ready || seq == 0) return false;
        outPkt.magic = KDE1_MAGIC;
        outPkt.seq = seq;

        uint8_t iv[12]{};
        make_tcp_iv(seq, iv);
        uint8_t aad[12]{};
        std::memcpy(aad, &outPkt.magic, 4);
        std::memcpy(aad + 4, &outPkt.seq, 8);

        return crypt_12(true, iv, aad, sizeof(aad), plain12, outPkt.ciphertext, outPkt.tag);
    }

    bool decrypt_kde(const KdePacket& pkt, uint8_t outPlain12[12]) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_ready || pkt.magic != KDE1_MAGIC || pkt.seq == 0) return false;
        if (pkt.seq <= m_lastTcpSeq) return false;

        uint8_t iv[12]{};
        make_tcp_iv(pkt.seq, iv);
        uint8_t aad[12]{};
        std::memcpy(aad, &pkt.magic, 4);
        std::memcpy(aad + 4, &pkt.seq, 8);

        if (!crypt_12(false, iv, aad, sizeof(aad), pkt.ciphertext, outPlain12,
                      const_cast<uint8_t*>(pkt.tag))) {
            return false;
        }
        m_lastTcpSeq = pkt.seq;
        return true;
    }

    bool encrypt_kue(uint64_t sessionKey, uint32_t seq, const uint8_t plain12[12], KuePacket& outPkt) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_ready || seq == 0) return false;
        outPkt.magic = KUE1_MAGIC;
        outPkt.session_key = sessionKey;
        outPkt.seq = seq;

        uint8_t iv[12]{};
        make_udp_iv(sessionKey, seq, iv);
        uint8_t aad[16]{};
        std::memcpy(aad, &outPkt.magic, 4);
        std::memcpy(aad + 4, &outPkt.session_key, 8);
        std::memcpy(aad + 12, &outPkt.seq, 4);

        return crypt_12(true, iv, aad, sizeof(aad), plain12, outPkt.ciphertext, outPkt.tag);
    }

    bool decrypt_kue(const KuePacket& pkt, uint8_t outPlain12[12]) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_ready || pkt.magic != KUE1_MAGIC || pkt.seq == 0) return false;
        if (pkt.seq <= m_lastUdpSeq) return false;

        uint8_t iv[12]{};
        make_udp_iv(pkt.session_key, pkt.seq, iv);
        uint8_t aad[16]{};
        std::memcpy(aad, &pkt.magic, 4);
        std::memcpy(aad + 4, &pkt.session_key, 8);
        std::memcpy(aad + 12, &pkt.seq, 4);

        if (!crypt_12(false, iv, aad, sizeof(aad), pkt.ciphertext, outPlain12,
                      const_cast<uint8_t*>(pkt.tag))) {
            return false;
        }
        m_lastUdpSeq = pkt.seq;
        return true;
    }

    void reset() {
        std::lock_guard<std::mutex> lk(m_mtx);
        reset_locked();
    }

private:
    void reset_locked() {
        m_ready = false;
        m_lastTcpSeq = 0;
        m_lastUdpSeq = 0;
        if (m_hKey) {
            BCryptDestroyKey(m_hKey);
            m_hKey = nullptr;
        }
        if (m_hAlg) {
            BCryptCloseAlgorithmProvider(m_hAlg, 0);
            m_hAlg = nullptr;
        }
        std::fill(m_keyObj.begin(), m_keyObj.end(), 0);
        m_keyObj.clear();
    }

    bool crypt_12(
        bool encrypt,
        const uint8_t iv12[12],
        const uint8_t* aad,
        ULONG aadLen,
        const uint8_t in12[12],
        uint8_t out12[12],
        uint8_t tag16[16]
    ) {
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
        BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
        authInfo.pbNonce = const_cast<PUCHAR>(iv12);
        authInfo.cbNonce = 12;
        authInfo.pbAuthData = const_cast<PUCHAR>(aad);
        authInfo.cbAuthData = aadLen;
        authInfo.pbTag = tag16;
        authInfo.cbTag = 16;

        ULONG outLen = 0;
        NTSTATUS st = encrypt
            ? BCryptEncrypt(m_hKey, const_cast<PUCHAR>(in12), 12, &authInfo,
                            nullptr, 0, out12, 12, &outLen, 0)
            : BCryptDecrypt(m_hKey, const_cast<PUCHAR>(in12), 12, &authInfo,
                            nullptr, 0, out12, 12, &outLen, 0);
        return st == 0 && outLen == 12;
    }

    std::mutex m_mtx;
    BCRYPT_ALG_HANDLE m_hAlg = nullptr;
    BCRYPT_KEY_HANDLE m_hKey = nullptr;
    std::vector<uint8_t> m_keyObj;
    uint64_t m_lastTcpSeq = 0;
    uint32_t m_lastUdpSeq = 0;
    bool m_ready = false;
};

} // namespace desk2xr
