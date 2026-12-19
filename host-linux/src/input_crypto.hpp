#pragma once
#include "wire_protocol.hpp"
#include <array>
#include <mutex>
#include <memory>
#include <string>
#include <vector>
#include <optional>

namespace d2x {

using Aes256Key = std::array<uint8_t, 32>;

std::string generateNonceHex();
std::optional<Aes256Key> deriveInputAes256Key(const std::string& authToken, const std::string& nonceHex);
std::optional<Aes256Key> deriveV2ChannelKey(const std::string& authToken, const std::string& nonceHex, uint8_t dir, uint8_t chan);

class ReplayWindow1024 {
public:
    void reset();
    bool canAccept(uint64_t seq) const;
    bool markAccepted(uint64_t seq);
private:
    uint64_t maxSeq_ = 0;
    std::array<uint64_t, 16> bits_{};
};

class InputAesGcmCipher {
public:
    static std::unique_ptr<InputAesGcmCipher> create(const std::string& authToken, const std::string& nonceHex);

    std::optional<std::vector<uint8_t>> encryptKde1(uint64_t seq, const uint8_t plain12[12]);
    std::optional<std::array<uint8_t, 12>> decryptKde1(const uint8_t* pkt40, size_t len);

    struct Kue1Result {
        uint64_t sessionKey;
        std::array<uint8_t, 12> plain12;
    };
    std::optional<std::vector<uint8_t>> encryptKue1(uint64_t sessionKey, uint32_t seq, const uint8_t plain12[12]);
    std::optional<Kue1Result> decryptKue1(const uint8_t* pkt44, size_t len);

private:
    explicit InputAesGcmCipher(const Aes256Key& k) : key_(k) {}
    Aes256Key key_;
    std::mutex mu_;
    uint64_t lastTcpSeq_ = 0;
    uint32_t lastUdpSeq_ = 0;
};

struct Kde2Header {
    uint32_t magic = WireMagic::KDE2;
    uint8_t ver = ProtoV2::VER2;
    uint8_t chan = 0;
    uint16_t type = 0;
    uint16_t payloadLen = 0;
    uint16_t flags = 0;
    uint64_t seq = 0;

    static std::optional<Kde2Header> parse(const uint8_t* data, size_t len);
    std::vector<uint8_t> encode() const;
};

struct Kue2Header {
    uint32_t magic = WireMagic::KUE2;
    uint64_t sessionKey = 0;
    uint8_t ver = ProtoV2::VER2;
    uint8_t chan = 0;
    uint16_t type = 0;
    uint16_t payloadLen = 0;
    uint16_t flags = 0;
    uint32_t seq = 0;

    static std::optional<Kue2Header> parse(const uint8_t* data, size_t len);
    std::vector<uint8_t> encode() const;
};

class V2ChannelCipher {
public:
    V2ChannelCipher(const Aes256Key& k, uint8_t dir, uint8_t chan) : key_(k), dir_(dir), chan_(chan) {}

    std::optional<std::vector<uint8_t>> encryptKde2(uint16_t type, uint16_t flags, uint64_t seq, const std::vector<uint8_t>& plain);
    std::optional<std::vector<uint8_t>> decryptKde2(const Kde2Header& hdr, const uint8_t* hdrRaw20, const uint8_t* ct, size_t ctLen, const uint8_t* tag16);

    std::optional<std::vector<uint8_t>> encryptKue2(uint64_t sessionKey, uint16_t type, uint16_t flags, uint32_t seq, const std::vector<uint8_t>& plain);
    std::optional<std::vector<uint8_t>> decryptKue2(const Kue2Header& hdr, const uint8_t* hdrRaw24, const uint8_t* ct, size_t ctLen, const uint8_t* tag16);

private:
    Aes256Key key_;
    uint8_t dir_;
    uint8_t chan_;
    std::mutex mu_;
    uint64_t lastTcpSeq_ = 0;
    ReplayWindow1024 udpReplay_;
};

class V2SessionCiphers {
public:
    static std::unique_ptr<V2SessionCiphers> create(const std::string& authToken, const std::string& nonceHex, uint8_t dir);
    V2ChannelCipher* channel(uint8_t ch);
private:
    std::vector<std::unique_ptr<V2ChannelCipher>> channels_;
};

struct D2xFeedbackPayload {
    uint32_t highestFrameId = 0;
    uint32_t rxBytesDelta = 0;
    uint16_t rxFramesDelta = 0;
    uint16_t decodeAvgUsDiv10 = 0;
    int32_t owdSlopeUsPerS = 0;
    uint16_t decodeQueueDepth = 0;
    uint16_t clientFlags = 0;
    uint32_t intervalMs = 0;

    static std::optional<D2xFeedbackPayload> parse(const uint8_t* data, size_t len);
};

class StreamAbrController {
public:
    StreamAbrController(int initialBps, bool isUsb, bool isTailscale);
    std::optional<int> onFeedback(const D2xFeedbackPayload& fb);
    uint8_t tier() const { return tier_; }
private:
    std::mutex mu_;
    int minBps_;
    int maxBps_;
    int currentBps_;
    uint8_t tier_;
    int stableTicks_ = 0;
};

} // namespace d2x
