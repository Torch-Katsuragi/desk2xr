#include "input_crypto.hpp"
#include "config.hpp"
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/sha.h>
#include <algorithm>
#include <cmath>

namespace d2x {

static bool aes256GcmSeal(
    const Aes256Key& key,
    const uint8_t iv[12],
    const uint8_t* aad, size_t aadLen,
    const uint8_t* plain, size_t plainLen,
    uint8_t* ctOut,
    uint8_t tagOut[16]
) {
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;
    int len = 0;
    bool ok = EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1 &&
              EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) == 1 &&
              EVP_EncryptInit_ex(ctx, nullptr, nullptr, key.data(), iv) == 1;
    if (ok && aadLen > 0) ok = EVP_EncryptUpdate(ctx, nullptr, &len, aad, static_cast<int>(aadLen)) == 1;
    if (ok && plainLen > 0) ok = EVP_EncryptUpdate(ctx, ctOut, &len, plain, static_cast<int>(plainLen)) == 1;
    int finalLen = 0;
    if (ok) ok = EVP_EncryptFinal_ex(ctx, ctOut + len, &finalLen) == 1;
    if (ok) ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, tagOut) == 1;
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

static bool aes256GcmOpen(
    const Aes256Key& key,
    const uint8_t iv[12],
    const uint8_t* aad, size_t aadLen,
    const uint8_t* ct, size_t ctLen,
    const uint8_t tag[16],
    uint8_t* plainOut
) {
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;
    int len = 0;
    bool ok = EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1 &&
              EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) == 1 &&
              EVP_DecryptInit_ex(ctx, nullptr, nullptr, key.data(), iv) == 1;
    if (ok && aadLen > 0) ok = EVP_DecryptUpdate(ctx, nullptr, &len, aad, static_cast<int>(aadLen)) == 1;
    if (ok && ctLen > 0) ok = EVP_DecryptUpdate(ctx, plainOut, &len, ct, static_cast<int>(ctLen)) == 1;
    if (ok) {
        uint8_t tagCopy[16];
        std::memcpy(tagCopy, tag, 16);
        ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, tagCopy) == 1;
    }
    int finalLen = 0;
    if (ok) ok = EVP_DecryptFinal_ex(ctx, plainOut + len, &finalLen) > 0;
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

std::string generateNonceHex() { return ConfigStore::randomHex(16); }

std::optional<Aes256Key> deriveInputAes256Key(const std::string& authToken, const std::string& nonceHex) {
    if (authToken.empty() || nonceHex.empty()) return std::nullopt;
    std::string mat = "Desk2XR-Input-AES256GCM-v1|" + authToken + "|" + nonceHex;
    Aes256Key out{};
    SHA256(reinterpret_cast<const uint8_t*>(mat.data()), mat.size(), out.data());
    return out;
}

std::optional<Aes256Key> deriveV2ChannelKey(const std::string& authToken, const std::string& nonceHex, uint8_t dir, uint8_t chan) {
    if (authToken.empty() || nonceHex.empty()) return std::nullopt;
    std::string salt = "Desk2XR-v2-Salt|" + nonceHex;
    uint8_t prk[32]{};
    unsigned int prkLen = 0;
    if (!HMAC(EVP_sha256(), salt.data(), static_cast<int>(salt.size()),
              reinterpret_cast<const uint8_t*>(authToken.data()), authToken.size(), prk, &prkLen) || prkLen != 32) {
        return std::nullopt;
    }
    const uint8_t info[11] = {
        'd', '2', 'x', '/', 'v', '2', '|',
        static_cast<uint8_t>('0' + (dir % 10)), '|',
        static_cast<uint8_t>('0' + (chan % 10)), 0x01
    };
    Aes256Key okm{};
    unsigned int okmLen = 0;
    if (!HMAC(EVP_sha256(), prk, 32, info, sizeof(info), okm.data(), &okmLen) || okmLen != 32) {
        return std::nullopt;
    }
    return okm;
}

void ReplayWindow1024::reset() {
    maxSeq_ = 0;
    bits_.fill(0);
}

bool ReplayWindow1024::canAccept(uint64_t seq) const {
    if (seq == 0) return false;
    if (maxSeq_ == 0 || seq > maxSeq_) return true;
    uint64_t diff = maxSeq_ - seq;
    if (diff >= 1024) return false;
    return ((bits_[diff / 64] >> (diff % 64)) & 1ULL) == 0;
}

bool ReplayWindow1024::markAccepted(uint64_t seq) {
    if (!canAccept(seq)) return false;
    if (maxSeq_ == 0) {
        maxSeq_ = seq;
        bits_.fill(0);
        bits_[0] = 1ULL;
        return true;
    }
    if (seq > maxSeq_) {
        uint64_t shift = seq - maxSeq_;
        if (shift >= 1024) {
            bits_.fill(0);
        } else {
            int wordShift = static_cast<int>(shift / 64);
            uint64_t bitShift = shift % 64;
            for (int i = 15; i >= 0; --i) {
                uint64_t v = 0;
                if (i >= wordShift) {
                    v = bits_[i - wordShift] << bitShift;
                    if (bitShift > 0 && (i - wordShift - 1) >= 0) {
                        v |= bits_[i - wordShift - 1] >> (64 - bitShift);
                    }
                }
                bits_[i] = v;
            }
        }
        maxSeq_ = seq;
        bits_[0] |= 1ULL;
        return true;
    }
    uint64_t diff = maxSeq_ - seq;
    bits_[diff / 64] |= (1ULL << (diff % 64));
    return true;
}

std::unique_ptr<InputAesGcmCipher> InputAesGcmCipher::create(const std::string& authToken, const std::string& nonceHex) {
    auto k = deriveInputAes256Key(authToken, nonceHex);
    if (!k) return nullptr;
    return std::unique_ptr<InputAesGcmCipher>(new InputAesGcmCipher(*k));
}

std::optional<std::vector<uint8_t>> InputAesGcmCipher::encryptKde1(uint64_t seq, const uint8_t plain12[12]) {
    if (seq == 0) return std::nullopt;
    std::vector<uint8_t> out;
    out.reserve(40);
    appendLE32(out, WireMagic::KDE1);
    appendLE64(out, seq);
    out.resize(40, 0);
    uint8_t iv[12] = {'T', 'C', 'P', '1'};
    for (int i = 0; i < 8; ++i) iv[4 + i] = static_cast<uint8_t>((seq >> (i * 8)) & 0xFF);
    if (!aes256GcmSeal(key_, iv, out.data(), 12, plain12, 12, out.data() + 12, out.data() + 24)) return std::nullopt;
    return out;
}

std::optional<std::array<uint8_t, 12>> InputAesGcmCipher::decryptKde1(const uint8_t* pkt40, size_t len) {
    if (len != 40 || readLE32(pkt40) != WireMagic::KDE1) return std::nullopt;
    uint64_t seq = readLE64(pkt40 + 4);
    if (seq == 0) return std::nullopt;
    std::lock_guard<std::mutex> lk(mu_);
    if (seq <= lastTcpSeq_) return std::nullopt;
    uint8_t iv[12] = {'T', 'C', 'P', '1'};
    for (int i = 0; i < 8; ++i) iv[4 + i] = static_cast<uint8_t>((seq >> (i * 8)) & 0xFF);
    std::array<uint8_t, 12> plain{};
    if (!aes256GcmOpen(key_, iv, pkt40, 12, pkt40 + 12, 12, pkt40 + 24, plain.data())) return std::nullopt;
    lastTcpSeq_ = seq;
    return plain;
}

std::optional<std::vector<uint8_t>> InputAesGcmCipher::encryptKue1(uint64_t sessionKey, uint32_t seq, const uint8_t plain12[12]) {
    if (sessionKey == 0 || seq == 0) return std::nullopt;
    std::vector<uint8_t> out;
    out.reserve(44);
    appendLE32(out, WireMagic::KUE1);
    appendLE64(out, sessionKey);
    appendLE32(out, seq);
    out.resize(44, 0);
    uint8_t iv[12] = {'U', 'D', 'P', '1'};
    uint32_t low = static_cast<uint32_t>(sessionKey & 0xFFFFFFFFULL);
    for (int i = 0; i < 4; ++i) iv[4 + i] = static_cast<uint8_t>((low >> (i * 8)) & 0xFF);
    for (int i = 0; i < 4; ++i) iv[8 + i] = static_cast<uint8_t>((seq >> (i * 8)) & 0xFF);
    if (!aes256GcmSeal(key_, iv, out.data(), 16, plain12, 12, out.data() + 16, out.data() + 28)) return std::nullopt;
    return out;
}

std::optional<InputAesGcmCipher::Kue1Result> InputAesGcmCipher::decryptKue1(const uint8_t* pkt44, size_t len) {
    if (len != 44 || readLE32(pkt44) != WireMagic::KUE1) return std::nullopt;
    uint64_t sk = readLE64(pkt44 + 4);
    uint32_t seq = readLE32(pkt44 + 12);
    if (sk == 0 || seq == 0) return std::nullopt;
    std::lock_guard<std::mutex> lk(mu_);
    if (lastUdpSeq_ != 0 && static_cast<int32_t>(seq - lastUdpSeq_) <= 0) return std::nullopt;
    uint8_t iv[12] = {'U', 'D', 'P', '1'};
    uint32_t low = static_cast<uint32_t>(sk & 0xFFFFFFFFULL);
    for (int i = 0; i < 4; ++i) iv[4 + i] = static_cast<uint8_t>((low >> (i * 8)) & 0xFF);
    for (int i = 0; i < 4; ++i) iv[8 + i] = static_cast<uint8_t>((seq >> (i * 8)) & 0xFF);
    std::array<uint8_t, 12> plain{};
    if (!aes256GcmOpen(key_, iv, pkt44, 16, pkt44 + 16, 12, pkt44 + 28, plain.data())) return std::nullopt;
    lastUdpSeq_ = seq;
    return Kue1Result{sk, plain};
}

std::optional<Kde2Header> Kde2Header::parse(const uint8_t* data, size_t len) {
    if (len < 20 || readLE32(data) != WireMagic::KDE2) return std::nullopt;
    Kde2Header h;
    h.magic = WireMagic::KDE2;
    h.ver = data[4];
    h.chan = data[5];
    h.type = readLE16(data + 6);
    h.payloadLen = readLE16(data + 8);
    h.flags = readLE16(data + 10);
    h.seq = readLE64(data + 12);
    return h;
}

std::vector<uint8_t> Kde2Header::encode() const {
    std::vector<uint8_t> out;
    out.reserve(20);
    appendLE32(out, magic);
    out.push_back(ver);
    out.push_back(chan);
    appendLE16(out, type);
    appendLE16(out, payloadLen);
    appendLE16(out, flags);
    appendLE64(out, seq);
    return out;
}

std::optional<Kue2Header> Kue2Header::parse(const uint8_t* data, size_t len) {
    if (len < 24 || readLE32(data) != WireMagic::KUE2) return std::nullopt;
    Kue2Header h;
    h.magic = WireMagic::KUE2;
    h.sessionKey = readLE64(data + 4);
    h.ver = data[12];
    h.chan = data[13];
    h.type = readLE16(data + 14);
    h.payloadLen = readLE16(data + 16);
    h.flags = readLE16(data + 18);
    h.seq = readLE32(data + 20);
    return h;
}

std::vector<uint8_t> Kue2Header::encode() const {
    std::vector<uint8_t> out;
    out.reserve(24);
    appendLE32(out, magic);
    appendLE64(out, sessionKey);
    out.push_back(ver);
    out.push_back(chan);
    appendLE16(out, type);
    appendLE16(out, payloadLen);
    appendLE16(out, flags);
    appendLE32(out, seq);
    return out;
}

std::optional<std::vector<uint8_t>> V2ChannelCipher::encryptKde2(uint16_t type, uint16_t flags, uint64_t seq, const std::vector<uint8_t>& plain) {
    if (seq == 0 || plain.size() > ProtoV2::MAX_PAYLOAD) return std::nullopt;
    Kde2Header hdr{WireMagic::KDE2, ProtoV2::VER2, chan_, type, static_cast<uint16_t>(plain.size()), flags, seq};
    auto aad = hdr.encode();
    uint8_t iv[12] = {'K', '2', dir_, chan_};
    for (int i = 0; i < 8; ++i) iv[4 + i] = static_cast<uint8_t>((seq >> (i * 8)) & 0xFF);
    std::vector<uint8_t> out(20 + plain.size() + 16);
    std::memcpy(out.data(), aad.data(), 20);
    if (!aes256GcmSeal(key_, iv, aad.data(), 20, plain.data(), plain.size(), out.data() + 20, out.data() + 20 + plain.size())) {
        return std::nullopt;
    }
    return out;
}

std::optional<std::vector<uint8_t>> V2ChannelCipher::decryptKde2(const Kde2Header& hdr, const uint8_t* hdrRaw20, const uint8_t* ct, size_t ctLen, const uint8_t* tag16) {
    if (hdr.magic != WireMagic::KDE2 || hdr.ver != ProtoV2::VER2 || hdr.chan != chan_ ||
        hdr.seq == 0 || hdr.payloadLen > ProtoV2::MAX_PAYLOAD || ctLen != hdr.payloadLen) {
        return std::nullopt;
    }
    std::lock_guard<std::mutex> lk(mu_);
    if (hdr.seq <= lastTcpSeq_) return std::nullopt;
    uint8_t iv[12] = {'K', '2', dir_, chan_};
    for (int i = 0; i < 8; ++i) iv[4 + i] = static_cast<uint8_t>((hdr.seq >> (i * 8)) & 0xFF);
    std::vector<uint8_t> plain(ctLen);
    if (!aes256GcmOpen(key_, iv, hdrRaw20, 20, ct, ctLen, tag16, plain.data())) return std::nullopt;
    lastTcpSeq_ = hdr.seq;
    return plain;
}

std::optional<std::vector<uint8_t>> V2ChannelCipher::encryptKue2(uint64_t sessionKey, uint16_t type, uint16_t flags, uint32_t seq, const std::vector<uint8_t>& plain) {
    if (seq == 0 || sessionKey == 0 || plain.size() > ProtoV2::MAX_PAYLOAD) return std::nullopt;
    Kue2Header hdr{WireMagic::KUE2, sessionKey, ProtoV2::VER2, chan_, type, static_cast<uint16_t>(plain.size()), flags, seq};
    auto aad = hdr.encode();
    uint8_t iv[12] = {'U', '2', dir_, chan_};
    uint32_t low = static_cast<uint32_t>(sessionKey & 0xFFFFFFFFULL);
    for (int i = 0; i < 4; ++i) iv[4 + i] = static_cast<uint8_t>((low >> (i * 8)) & 0xFF);
    for (int i = 0; i < 4; ++i) iv[8 + i] = static_cast<uint8_t>((seq >> (i * 8)) & 0xFF);
    std::vector<uint8_t> out(24 + plain.size() + 16);
    std::memcpy(out.data(), aad.data(), 24);
    if (!aes256GcmSeal(key_, iv, aad.data(), 24, plain.data(), plain.size(), out.data() + 24, out.data() + 24 + plain.size())) {
        return std::nullopt;
    }
    return out;
}

std::optional<std::vector<uint8_t>> V2ChannelCipher::decryptKue2(const Kue2Header& hdr, const uint8_t* hdrRaw24, const uint8_t* ct, size_t ctLen, const uint8_t* tag16) {
    if (hdr.magic != WireMagic::KUE2 || hdr.ver != ProtoV2::VER2 || hdr.chan != chan_ ||
        hdr.seq == 0 || hdr.sessionKey == 0 || hdr.payloadLen > ProtoV2::MAX_PAYLOAD || ctLen != hdr.payloadLen) {
        return std::nullopt;
    }
    std::lock_guard<std::mutex> lk(mu_);
    if (!udpReplay_.canAccept(hdr.seq)) return std::nullopt;
    uint8_t iv[12] = {'U', '2', dir_, chan_};
    uint32_t low = static_cast<uint32_t>(hdr.sessionKey & 0xFFFFFFFFULL);
    for (int i = 0; i < 4; ++i) iv[4 + i] = static_cast<uint8_t>((low >> (i * 8)) & 0xFF);
    for (int i = 0; i < 4; ++i) iv[8 + i] = static_cast<uint8_t>((hdr.seq >> (i * 8)) & 0xFF);
    std::vector<uint8_t> plain(ctLen);
    if (!aes256GcmOpen(key_, iv, hdrRaw24, 24, ct, ctLen, tag16, plain.data())) return std::nullopt;
    udpReplay_.markAccepted(hdr.seq);
    return plain;
}

std::unique_ptr<V2SessionCiphers> V2SessionCiphers::create(const std::string& authToken, const std::string& nonceHex, uint8_t dir) {
    auto inst = std::unique_ptr<V2SessionCiphers>(new V2SessionCiphers());
    for (int ch = 0; ch < ProtoV2::CHAN_COUNT; ++ch) {
        auto k = deriveV2ChannelKey(authToken, nonceHex, dir, static_cast<uint8_t>(ch));
        if (!k) return nullptr;
        inst->channels_.push_back(std::make_unique<V2ChannelCipher>(*k, dir, static_cast<uint8_t>(ch)));
    }
    return inst;
}

V2ChannelCipher* V2SessionCiphers::channel(uint8_t ch) {
    if (ch >= channels_.size()) return nullptr;
    return channels_[ch].get();
}

std::optional<D2xFeedbackPayload> D2xFeedbackPayload::parse(const uint8_t* data, size_t len) {
    if (len != 24) return std::nullopt;
    D2xFeedbackPayload fb;
    fb.highestFrameId = readLE32(data + 0);
    fb.rxBytesDelta = readLE32(data + 4);
    fb.rxFramesDelta = readLE16(data + 8);
    fb.decodeAvgUsDiv10 = readLE16(data + 10);
    fb.owdSlopeUsPerS = readLE32S(data + 12);
    fb.decodeQueueDepth = readLE16(data + 16);
    fb.clientFlags = readLE16(data + 18);
    fb.intervalMs = readLE32(data + 20);
    return fb;
}

StreamAbrController::StreamAbrController(int initialBps, bool isUsb, bool isTailscale) {
    maxBps_ = std::max(initialBps, 2000000);
    minBps_ = isUsb ? 4000000 : 1500000;
    currentBps_ = initialBps;
    tier_ = isUsb ? 0 : (isTailscale ? 2 : 1);
}

std::optional<int> StreamAbrController::onFeedback(const D2xFeedbackPayload& fb) {
    std::lock_guard<std::mutex> lk(mu_);
    // Guard against Wi-Fi background scan jitter on low-traffic / empty-pipe intervals
    bool hasLoad = (fb.rxBytesDelta >= 16384u) && (fb.rxFramesDelta >= 4u);
    bool queueBacklog = (fb.decodeQueueDepth >= 4u);
    bool slopeCongested = hasLoad && (fb.owdSlopeUsPerS > 4000) && (fb.decodeQueueDepth >= 2u || fb.rxBytesDelta >= 65536u);
    if (queueBacklog || slopeCongested) {
        stableTicks_ = 0;
        int next = std::max(minBps_, static_cast<int>(currentBps_ * 0.80));
        if (std::abs(next - currentBps_) >= 300000) {
            currentBps_ = next;
            return currentBps_;
        }
        return std::nullopt;
    }
    stableTicks_ += 1;
    if (stableTicks_ >= 4 && currentBps_ < maxBps_) {
        stableTicks_ = 0;
        int next = std::min(maxBps_, static_cast<int>(currentBps_ * 1.12));
        if (std::abs(next - currentBps_) >= 300000) {
            currentBps_ = next;
            return currentBps_;
        }
    }
    return std::nullopt;
}

} // namespace d2x
