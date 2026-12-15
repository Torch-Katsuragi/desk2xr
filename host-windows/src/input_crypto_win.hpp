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
#pragma pack(pop)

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
