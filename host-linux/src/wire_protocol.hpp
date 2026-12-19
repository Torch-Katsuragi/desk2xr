#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>
#include <optional>

namespace d2x {

namespace WireMagic {
    constexpr uint32_t KDV1 = 0x4B445631; // "KDV1"
    constexpr uint32_t KDV2 = 0x4B445632; // "KDV2"
    constexpr uint32_t KDI1 = 0x4B444931; // "KDI1"
    constexpr uint32_t KUI1 = 0x4B554931; // "KUI1"
    constexpr uint32_t KDE1 = 0x4B444531; // "KDE1"
    constexpr uint32_t KUE1 = 0x4B554531; // "KUE1"
    constexpr uint32_t KDE2 = 0x4B444532; // "KDE2"
    constexpr uint32_t KUE2 = 0x4B554532; // "KUE2"
    constexpr uint32_t KDA1 = 0x4B444131; // "KDA1"
    constexpr uint32_t KDK1 = 0x4B444B31; // "KDK1"
    constexpr uint32_t D2XF = 0x46583244; // "D2XF"
    constexpr uint32_t ENDF = 0x46444E45; // "ENDF"
}

namespace KdvFlag {
    constexpr uint16_t KEYFRAME                = 1;
    constexpr uint16_t RES_CHANGED             = 2;
    constexpr uint16_t HEVC                    = 4;
    constexpr uint16_t BIT10                   = 8;
    constexpr uint16_t HOST_SHUTDOWN           = 16;
    constexpr uint16_t HOST_SHUTDOWN_CANCELLED = 32;
    constexpr uint16_t AV1                     = 256;
    constexpr uint16_t CURSOR_LOCKED           = 512;
}

namespace KdiCmd {
    constexpr uint16_t REQUEST_IDR   = 1;
    constexpr uint16_t MOUSE_MOVE    = 2;
    constexpr uint16_t MOUSE_DOWN    = 3;
    constexpr uint16_t MOUSE_UP      = 4;
    constexpr uint16_t MOUSE_WHEEL   = 5;
    constexpr uint16_t WINDOW_FOCUS  = 6;
    constexpr uint16_t KEY_EVENT     = 7;
    constexpr uint16_t UNICODE_CHAR  = 8;
    constexpr uint16_t MOUSE_HWHEEL  = 9;
    constexpr uint16_t TOUCH_DOWN    = 10;
    constexpr uint16_t TOUCH_MOVE    = 11;
    constexpr uint16_t TOUCH_UP      = 12;
    constexpr uint16_t TOUCH_CANCEL  = 13;
    constexpr uint16_t MOUSE_REL     = 14;
    constexpr uint16_t TOUCH_FLUSH   = 0x0100;
}

namespace RelMouse {
    constexpr uint16_t BTN_MASK     = 0x001F;
    constexpr uint16_t HAS_BTN_MASK = 0x0020;
    constexpr uint16_t HWHEEL_FLAG  = 0x0040;
}

namespace AudioType {
    constexpr uint16_t SPEAKER = 1; // Host -> XR: 48kHz stereo S16LE
    constexpr uint16_t MIC     = 2; // XR -> Host: 48kHz mono S16LE
}

namespace ProtoV2 {
    constexpr uint8_t VER2 = 2;
    constexpr uint8_t DIR_C2H = 0;
    constexpr uint8_t DIR_H2C = 1;

    constexpr uint8_t CHAN_INPUT    = 0;
    constexpr uint8_t CHAN_FEEDBACK = 1;
    constexpr uint8_t CHAN_DECK     = 2;
    constexpr uint8_t CHAN_GAMEPAD  = 3;
    constexpr uint8_t CHAN_CONTROL  = 4;
    constexpr int     CHAN_COUNT    = 5;

    constexpr uint16_t TYPE_FEEDBACK_METRICS    = 1;
    constexpr uint16_t TYPE_DECK_STATE          = 1;
    constexpr uint16_t TYPE_DECK_ACTION         = 2;
    constexpr uint16_t TYPE_GAMEPAD_STATE       = 1;
    constexpr uint16_t TYPE_GAMEPAD_FEEDBACK    = 2;
    constexpr uint16_t TYPE_CTRL_SET_WIN_H_HOOK = 1;
    constexpr uint16_t TYPE_CTRL_OPEN_AURA_VOICE = 2;
    constexpr size_t   MAX_PAYLOAD              = 256;

    constexpr uint8_t GAMEPAD_STATUS_OK     = 0;
    constexpr uint8_t GAMEPAD_STATUS_MISSING = 1;

    constexpr uint8_t MOD_CTRL  = 0x01;
    constexpr uint8_t MOD_SHIFT = 0x02;
    constexpr uint8_t MOD_ALT   = 0x04;
    constexpr uint8_t MOD_WIN   = 0x08;

    constexpr uint8_t ACT_ESC          = 1;
    constexpr uint8_t ACT_TAB          = 2;
    constexpr uint8_t ACT_COPY         = 3;
    constexpr uint8_t ACT_PASTE        = 4;
    constexpr uint8_t ACT_CUT          = 5;
    constexpr uint8_t ACT_UNDO         = 6;
    constexpr uint8_t ACT_REDO         = 7;
    constexpr uint8_t ACT_SELECT_ALL   = 8;
    constexpr uint8_t ACT_ALT_TAB_STEP = 9;
    constexpr uint8_t ACT_ALT_TAB_DONE = 10;
    constexpr uint8_t ACT_SNIP         = 11;
    constexpr uint8_t ACT_TASK_VIEW    = 12;
    constexpr uint8_t ACT_ENTER        = 13;
    constexpr uint8_t ACT_BACKSPACE    = 14;
    constexpr uint8_t ACT_VOICE_TYPING = 15;
}

inline void appendLE16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}
inline void appendLE32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
}
inline void appendLE64(std::vector<uint8_t>& out, uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
}

inline uint16_t readLE16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}
inline int16_t readLE16S(const uint8_t* p) {
    return static_cast<int16_t>(readLE16(p));
}
inline uint32_t readLE32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
inline int32_t readLE32S(const uint8_t* p) {
    return static_cast<int32_t>(readLE32(p));
}
inline uint64_t readLE64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= (static_cast<uint64_t>(p[i]) << (i * 8));
    return v;
}
inline float readLEFloat(const uint8_t* p) {
    uint32_t bits = readLE32(p);
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(float));
    return f;
}

struct KdvHeader {
    static constexpr size_t BYTE_SIZE = 24;
    uint16_t flags = 0;
    uint16_t width = 0;
    uint16_t height = 0;
    uint64_t ptsUs = 0;
    uint32_t payloadLen = 0;

    std::vector<uint8_t> encode() const {
        std::vector<uint8_t> out;
        out.reserve(BYTE_SIZE);
        appendLE32(out, WireMagic::KDV1);
        appendLE16(out, flags);
        appendLE16(out, width);
        appendLE16(out, height);
        appendLE16(out, 0);
        appendLE64(out, ptsUs);
        appendLE32(out, payloadLen);
        return out;
    }
};

inline std::vector<uint8_t> encodeKdv2Header(
    uint16_t flags, uint16_t width, uint16_t height,
    uint8_t codecId, uint8_t abrTier, uint32_t frameId,
    uint64_t ptsUs, uint64_t hostSendTsUs, uint32_t payloadLen
) {
    std::vector<uint8_t> out;
    out.reserve(36);
    appendLE32(out, WireMagic::KDV2);
    appendLE16(out, flags);
    appendLE16(out, width);
    appendLE16(out, height);
    out.push_back(codecId);
    out.push_back(abrTier);
    appendLE32(out, frameId);
    appendLE64(out, ptsUs);
    appendLE64(out, hostSendTsUs);
    appendLE32(out, payloadLen);
    return out;
}

struct KdiPacket {
    static constexpr size_t BYTE_SIZE = 16;
    uint32_t magic = WireMagic::KDI1;
    uint16_t cmd = 0;
    int16_t buttonOrDelta = 0;
    float normX = 0.0f;
    float normY = 0.0f;

    static std::optional<KdiPacket> decode(const uint8_t* data, size_t len, size_t offset = 0) {
        if (len < offset + BYTE_SIZE) return std::nullopt;
        const uint8_t* p = data + offset;
        uint32_t m = readLE32(p);
        if (m != WireMagic::KDI1) return std::nullopt;
        KdiPacket pkt;
        pkt.magic = m;
        pkt.cmd = readLE16(p + 4);
        pkt.buttonOrDelta = readLE16S(p + 6);
        pkt.normX = readLEFloat(p + 8);
        pkt.normY = readLEFloat(p + 12);
        return pkt;
    }

    static KdiPacket decodePlain12(const uint8_t* p12) {
        KdiPacket pkt;
        pkt.magic = WireMagic::KDI1;
        pkt.cmd = readLE16(p12);
        pkt.buttonOrDelta = readLE16S(p12 + 2);
        pkt.normX = readLEFloat(p12 + 4);
        pkt.normY = readLEFloat(p12 + 8);
        return pkt;
    }
};

struct KuiPacket {
    static constexpr size_t BYTE_SIZE = 32;
    uint32_t magic = WireMagic::KUI1;
    uint64_t sessionKey = 0;
    uint32_t seq = 0;
    KdiPacket kdi;

    static std::optional<KuiPacket> decode(const uint8_t* data, size_t len) {
        if (len != BYTE_SIZE) return std::nullopt;
        if (readLE32(data) != WireMagic::KUI1) return std::nullopt;
        auto inner = KdiPacket::decode(data, len, 16);
        if (!inner) return std::nullopt;
        KuiPacket kui;
        kui.sessionKey = readLE64(data + 4);
        kui.seq = readLE32(data + 12);
        kui.kdi = *inner;
        return kui;
    }
};

struct D2xDeckPayload {
    uint8_t  latchedMods = 0;
    uint8_t  lockedMods = 0;
    uint8_t  actionId = 0;
    uint8_t  reserved = 0;
    int16_t  param1 = 0;
    uint16_t flags = 0;

    static std::optional<D2xDeckPayload> parse(const uint8_t* data, size_t len) {
        if (len != 8) return std::nullopt;
        D2xDeckPayload p;
        p.latchedMods = data[0];
        p.lockedMods = data[1];
        p.actionId = data[2];
        p.reserved = data[3];
        p.param1 = readLE16S(data + 4);
        p.flags = readLE16(data + 6);
        return p;
    }
};

struct D2xGamepadPayload {
    uint8_t  slot = 0;
    uint8_t  active = 0;
    uint16_t buttons = 0;
    uint8_t  leftTrigger = 0;
    uint8_t  rightTrigger = 0;
    int16_t  thumbLx = 0;
    int16_t  thumbLy = 0;
    int16_t  thumbRx = 0;
    int16_t  thumbRy = 0;
    uint16_t reserved = 0;

    static std::optional<D2xGamepadPayload> parse(const uint8_t* data, size_t len) {
        if (len != 16) return std::nullopt;
        D2xGamepadPayload p;
        p.slot = data[0];
        p.active = data[1];
        p.buttons = readLE16(data + 2);
        p.leftTrigger = data[4];
        p.rightTrigger = data[5];
        p.thumbLx = readLE16S(data + 6);
        p.thumbLy = readLE16S(data + 8);
        p.thumbRx = readLE16S(data + 10);
        p.thumbRy = readLE16S(data + 12);
        p.reserved = readLE16(data + 14);
        return p;
    }

    std::vector<uint8_t> encode() const {
        std::vector<uint8_t> out;
        out.reserve(16);
        out.push_back(slot);
        out.push_back(active);
        appendLE16(out, buttons);
        out.push_back(leftTrigger);
        out.push_back(rightTrigger);
        appendLE16(out, static_cast<uint16_t>(thumbLx));
        appendLE16(out, static_cast<uint16_t>(thumbLy));
        appendLE16(out, static_cast<uint16_t>(thumbRx));
        appendLE16(out, static_cast<uint16_t>(thumbRy));
        appendLE16(out, reserved);
        return out;
    }
};

struct D2xGamepadFeedbackPayload {
    uint8_t slot = 0;
    uint8_t status = 0;
    uint8_t largeMotor = 0;
    uint8_t smallMotor = 0;
    uint8_t ledNumber = 0;
    uint8_t reserved[3] = {0, 0, 0};

    std::vector<uint8_t> encode() const {
        return {slot, status, largeMotor, smallMotor, ledNumber, 0, 0, 0};
    }
};

inline std::vector<uint8_t> encodeKda1Header(uint16_t type, uint16_t payloadLen) {
    std::vector<uint8_t> out;
    out.reserve(8);
    appendLE32(out, WireMagic::KDA1);
    appendLE16(out, type);
    appendLE16(out, payloadLen);
    return out;
}

} // namespace d2x
