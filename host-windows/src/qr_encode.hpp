#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace desk2xr {

struct QrMatrix {
    int size = 0;
    std::vector<uint8_t> modules; // 0 = light, 1 = dark

    bool get(int x, int y) const {
        if (x < 0 || y < 0 || x >= size || y >= size) return false;
        return modules[static_cast<size_t>(y * size + x)] != 0;
    }
};

namespace qr_detail {

struct VersionSpec {
    int version;
    int totalCodewords;
    int eccPerBlock;
    int g1Blocks;
    int g1DataCw;
    int g2Blocks;
    int g2DataCw;
    int alignCount;
    int alignCoords[4];
};

// ISO/IEC 18004 Versions 1..12, Error Correction Level M
constexpr VersionSpec kVersionSpecsM[] = {
    {  1,  26, 10, 1, 16, 0,  0, 0, { 0,  0,  0,  0 } },
    {  2,  44, 16, 1, 28, 0,  0, 2, { 6, 18,  0,  0 } },
    {  3,  70, 26, 1, 44, 0,  0, 2, { 6, 22,  0,  0 } },
    {  4, 100, 18, 2, 32, 0,  0, 2, { 6, 26,  0,  0 } },
    {  5, 134, 24, 2, 43, 0,  0, 2, { 6, 30,  0,  0 } },
    {  6, 172, 16, 4, 27, 0,  0, 2, { 6, 34,  0,  0 } },
    {  7, 196, 18, 4, 31, 0,  0, 3, { 6, 22, 38,  0 } },
    {  8, 242, 22, 2, 38, 2, 39, 3, { 6, 24, 42,  0 } },
    {  9, 292, 22, 3, 36, 2, 37, 3, { 6, 26, 46,  0 } },
    { 10, 346, 26, 4, 43, 1, 44, 3, { 6, 28, 50,  0 } },
    { 11, 404, 30, 1, 50, 4, 51, 3, { 6, 30, 54,  0 } },
    { 12, 466, 22, 6, 36, 2, 37, 3, { 6, 32, 58,  0 } },
};

inline uint8_t gf_mul(uint8_t a, uint8_t b) {
    uint8_t r = 0;
    for (int i = 0; i < 8; ++i) {
        if (b & 1) r ^= a;
        bool hi = (a & 0x80) != 0;
        a <<= 1;
        if (hi) a ^= 0x1D; // primitive poly x^8 + x^4 + x^3 + x^2 + 1 (0x11D)
        b >>= 1;
    }
    return r;
}

inline std::vector<uint8_t> rs_generator(int degree) {
    std::vector<uint8_t> gen(static_cast<size_t>(degree), 0);
    gen[static_cast<size_t>(degree - 1)] = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; ++i) {
        for (int j = 0; j < degree; ++j) {
            gen[static_cast<size_t>(j)] = gf_mul(gen[static_cast<size_t>(j)], root);
            if (j + 1 < degree) {
                gen[static_cast<size_t>(j)] ^= gen[static_cast<size_t>(j + 1)];
            }
        }
        root = gf_mul(root, 0x02);
    }
    return gen;
}

inline std::vector<uint8_t> rs_remainder(const std::vector<uint8_t>& data, const std::vector<uint8_t>& gen) {
    std::vector<uint8_t> rem(gen.size(), 0);
    for (uint8_t b : data) {
        uint8_t factor = b ^ rem[0];
        std::memmove(rem.data(), rem.data() + 1, rem.size() - 1);
        rem.back() = 0;
        for (size_t j = 0; j < gen.size(); ++j) {
            rem[j] ^= gf_mul(gen[j], factor);
        }
    }
    return rem;
}

inline void set_func(std::vector<uint8_t>& mod, std::vector<uint8_t>& isFunc, int sz, int x, int y, bool dark) {
    if (x < 0 || y < 0 || x >= sz || y >= sz) return;
    size_t idx = static_cast<size_t>(y * sz + x);
    mod[idx] = dark ? 1 : 0;
    isFunc[idx] = 1;
}

inline void draw_finder(std::vector<uint8_t>& mod, std::vector<uint8_t>& isFunc, int sz, int ox, int oy) {
    for (int dy = -1; dy <= 7; ++dy) {
        for (int dx = -1; dx <= 7; ++dx) {
            int x = ox + dx;
            int y = oy + dy;
            if (x < 0 || y < 0 || x >= sz || y >= sz) continue;
            int dist = std::max(std::abs(dx - 3), std::abs(dy - 3));
            bool dark = (dx >= 0 && dx <= 6 && dy >= 0 && dy <= 6) && (dist != 2);
            set_func(mod, isFunc, sz, x, y, dark);
        }
    }
}

inline void draw_alignment(std::vector<uint8_t>& mod, std::vector<uint8_t>& isFunc, int sz, int cx, int cy) {
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            int dist = std::max(std::abs(dx), std::abs(dy));
            set_func(mod, isFunc, sz, cx + dx, cy + dy, dist != 1);
        }
    }
}

inline void draw_format_bits(std::vector<uint8_t>& mod, std::vector<uint8_t>& isFunc, int sz, int mask) {
    // ECC Level M = 00 -> data = (0 << 3) | mask = mask
    int data = (0 << 3) | (mask & 7);
    int rem = data;
    for (int i = 0; i < 10; ++i) {
        rem = (rem << 1) ^ (((rem >> 9) & 1) * 0x537);
    }
    int bits = ((data << 10) | rem) ^ 0x5412;

    for (int i = 0; i <= 5; ++i) {
        set_func(mod, isFunc, sz, 8, i, ((bits >> i) & 1) != 0);
    }
    set_func(mod, isFunc, sz, 8, 7, ((bits >> 6) & 1) != 0);
    set_func(mod, isFunc, sz, 8, 8, ((bits >> 7) & 1) != 0);
    set_func(mod, isFunc, sz, 7, 8, ((bits >> 8) & 1) != 0);
    for (int i = 9; i < 15; ++i) {
        set_func(mod, isFunc, sz, 14 - i, 8, ((bits >> i) & 1) != 0);
    }

    for (int i = 0; i < 8; ++i) {
        set_func(mod, isFunc, sz, sz - 1 - i, 8, ((bits >> i) & 1) != 0);
    }
    for (int i = 8; i < 15; ++i) {
        set_func(mod, isFunc, sz, 8, sz - 15 + i, ((bits >> i) & 1) != 0);
    }
    set_func(mod, isFunc, sz, 8, sz - 8, true);
}

inline void draw_version_bits(std::vector<uint8_t>& mod, std::vector<uint8_t>& isFunc, int sz, int version) {
    if (version < 7) return;
    int rem = version;
    for (int i = 0; i < 12; ++i) {
        rem = (rem << 1) ^ (((rem >> 11) & 1) * 0x1F25);
    }
    int bits = (version << 12) | rem;
    for (int i = 0; i < 18; ++i) {
        bool bit = ((bits >> i) & 1) != 0;
        int a = sz - 11 + (i % 3);
        int b = i / 3;
        set_func(mod, isFunc, sz, a, b, bit);
        set_func(mod, isFunc, sz, b, a, bit);
    }
}

inline int compute_penalty(const std::vector<uint8_t>& mod, int sz) {
    int penalty = 0;
    auto at = [&](int x, int y) -> int {
        return mod[static_cast<size_t>(y * sz + x)] ? 1 : 0;
    };

    // N1: 5+ consecutive same-color modules in rows/cols
    for (int y = 0; y < sz; ++y) {
        int runColor = at(0, y), runLen = 1;
        for (int x = 1; x < sz; ++x) {
            int c = at(x, y);
            if (c == runColor) {
                runLen++;
                if (runLen == 5) penalty += 3;
                else if (runLen > 5) penalty += 1;
            } else {
                runColor = c;
                runLen = 1;
            }
        }
    }
    for (int x = 0; x < sz; ++x) {
        int runColor = at(x, 0), runLen = 1;
        for (int y = 1; y < sz; ++y) {
            int c = at(x, y);
            if (c == runColor) {
                runLen++;
                if (runLen == 5) penalty += 3;
                else if (runLen > 5) penalty += 1;
            } else {
                runColor = c;
                runLen = 1;
            }
        }
    }

    // N2: 2x2 blocks of same color
    for (int y = 0; y < sz - 1; ++y) {
        for (int x = 0; x < sz - 1; ++x) {
            int c = at(x, y);
            if (c == at(x + 1, y) && c == at(x, y + 1) && c == at(x + 1, y + 1)) {
                penalty += 3;
            }
        }
    }

    // N3: 1:1:3:1:1 finder-like patterns (00001011101 or 10111010000)
    auto match_n3_row = [&](int y, int x) -> bool {
        if (x + 10 >= sz) return false;
        const uint8_t p1[11] = { 1,0,1,1,1,0,1,0,0,0,0 };
        const uint8_t p2[11] = { 0,0,0,0,1,0,1,1,1,0,1 };
        bool m1 = true, m2 = true;
        for (int k = 0; k < 11; ++k) {
            int v = at(x + k, y);
            if (v != p1[k]) m1 = false;
            if (v != p2[k]) m2 = false;
        }
        return m1 || m2;
    };
    auto match_n3_col = [&](int x, int y) -> bool {
        if (y + 10 >= sz) return false;
        const uint8_t p1[11] = { 1,0,1,1,1,0,1,0,0,0,0 };
        const uint8_t p2[11] = { 0,0,0,0,1,0,1,1,1,0,1 };
        bool m1 = true, m2 = true;
        for (int k = 0; k < 11; ++k) {
            int v = at(x, y + k);
            if (v != p1[k]) m1 = false;
            if (v != p2[k]) m2 = false;
        }
        return m1 || m2;
    };
    for (int y = 0; y < sz; ++y) {
        for (int x = 0; x < sz; ++x) {
            if (match_n3_row(y, x)) penalty += 40;
            if (match_n3_col(x, y)) penalty += 40;
        }
    }

    // N4: dark module ratio deviation from 50%
    int dark = 0;
    for (uint8_t m : mod) {
        if (m) dark++;
    }
    int total = sz * sz;
    int pct5 = std::abs(dark * 20 - total * 10) / total;
    penalty += pct5 * 10;
    return penalty;
}

} // namespace qr_detail

inline bool encode_qr_byte_mode(const std::string& data, QrMatrix& out) {
    using namespace qr_detail;
    const VersionSpec* spec = nullptr;
    for (const auto& s : kVersionSpecsM) {
        int dataCapBytes = s.g1Blocks * s.g1DataCw + s.g2Blocks * s.g2DataCw;
        int ccBits = (s.version <= 9) ? 8 : 16;
        int headerBits = 4 + ccBits;
        int availDataBytes = (dataCapBytes * 8 - headerBits) / 8;
        if (static_cast<int>(data.size()) <= availDataBytes) {
            spec = &s;
            break;
        }
    }
    if (!spec) return false;

    const int dataCapBytes = spec->g1Blocks * spec->g1DataCw + spec->g2Blocks * spec->g2DataCw;
    std::vector<uint8_t> bitBuf;
    bitBuf.reserve(static_cast<size_t>(dataCapBytes * 8));
    auto append_bits = [&](uint32_t val, int n) {
        for (int i = n - 1; i >= 0; --i) {
            bitBuf.push_back(static_cast<uint8_t>((val >> i) & 1u));
        }
    };

    // Mode: Byte (0100) + Character Count Indicator + Payload
    append_bits(0b0100, 4);
    append_bits(static_cast<uint32_t>(data.size()), spec->version <= 9 ? 8 : 16);
    for (unsigned char ch : data) {
        append_bits(ch, 8);
    }

    const int capBits = dataCapBytes * 8;
    const int termLen = std::min(4, capBits - static_cast<int>(bitBuf.size()));
    append_bits(0, termLen);
    while ((bitBuf.size() % 8) != 0) bitBuf.push_back(0);

    std::vector<uint8_t> dataCw;
    dataCw.reserve(static_cast<size_t>(dataCapBytes));
    for (size_t i = 0; i < bitBuf.size(); i += 8) {
        uint8_t b = 0;
        for (int k = 0; k < 8; ++k) b = static_cast<uint8_t>((b << 1) | bitBuf[i + k]);
        dataCw.push_back(b);
    }
    const uint8_t padBytes[2] = { 0xEC, 0x11 };
    int padIdx = 0;
    while (static_cast<int>(dataCw.size()) < dataCapBytes) {
        dataCw.push_back(padBytes[padIdx & 1]);
        padIdx++;
    }

    // Split into blocks and compute Reed-Solomon ECC
    std::vector<uint8_t> gen = rs_generator(spec->eccPerBlock);
    const int totalBlocks = spec->g1Blocks + spec->g2Blocks;
    std::vector<std::vector<uint8_t>> dataBlocks(static_cast<size_t>(totalBlocks));
    std::vector<std::vector<uint8_t>> eccBlocks(static_cast<size_t>(totalBlocks));
    size_t offset = 0;
    for (int b = 0; b < totalBlocks; ++b) {
        int bLen = (b < spec->g1Blocks) ? spec->g1DataCw : spec->g2DataCw;
        dataBlocks[static_cast<size_t>(b)].assign(dataCw.begin() + offset, dataCw.begin() + offset + bLen);
        offset += static_cast<size_t>(bLen);
        eccBlocks[static_cast<size_t>(b)] = rs_remainder(dataBlocks[static_cast<size_t>(b)], gen);
    }

    // Interleave data + ECC codewords
    std::vector<uint8_t> finalCw;
    finalCw.reserve(static_cast<size_t>(spec->totalCodewords));
    int maxDataCw = std::max(spec->g1DataCw, spec->g2DataCw);
    for (int i = 0; i < maxDataCw; ++i) {
        for (int b = 0; b < totalBlocks; ++b) {
            if (i < static_cast<int>(dataBlocks[static_cast<size_t>(b)].size())) {
                finalCw.push_back(dataBlocks[static_cast<size_t>(b)][static_cast<size_t>(i)]);
            }
        }
    }
    for (int i = 0; i < spec->eccPerBlock; ++i) {
        for (int b = 0; b < totalBlocks; ++b) {
            finalCw.push_back(eccBlocks[static_cast<size_t>(b)][static_cast<size_t>(i)]);
        }
    }

    const int sz = 17 + 4 * spec->version;
    std::vector<uint8_t> baseMod(static_cast<size_t>(sz * sz), 0);
    std::vector<uint8_t> isFunc(static_cast<size_t>(sz * sz), 0);

    // Timing patterns
    for (int i = 0; i < sz; ++i) {
        set_func(baseMod, isFunc, sz, 6, i, (i % 2) == 0);
        set_func(baseMod, isFunc, sz, i, 6, (i % 2) == 0);
    }
    // Finder patterns + separators
    draw_finder(baseMod, isFunc, sz, 0, 0);
    draw_finder(baseMod, isFunc, sz, sz - 7, 0);
    draw_finder(baseMod, isFunc, sz, 0, sz - 7);
    // Alignment patterns
    for (int i = 0; i < spec->alignCount; ++i) {
        for (int j = 0; j < spec->alignCount; ++j) {
            bool inTopLeft = (i == 0 && j == 0);
            bool inTopRight = (i == spec->alignCount - 1 && j == 0);
            bool inBotLeft = (i == 0 && j == spec->alignCount - 1);
            if (!inTopLeft && !inTopRight && !inBotLeft) {
                draw_alignment(baseMod, isFunc, sz, spec->alignCoords[i], spec->alignCoords[j]);
            }
        }
    }
    // Format & Version info placeholders (mask 0 temporarily)
    draw_format_bits(baseMod, isFunc, sz, 0);
    draw_version_bits(baseMod, isFunc, sz, spec->version);

    // Place data bits in zig-zag order
    size_t bitIdx = 0;
    const size_t totalDataBits = finalCw.size() * 8;
    for (int right = sz - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < sz; ++vert) {
            bool upward = ((right + 1) & 2) == 0;
            int y = upward ? (sz - 1 - vert) : vert;
            for (int j = 0; j < 2; ++j) {
                int x = right - j;
                size_t idx = static_cast<size_t>(y * sz + x);
                if (!isFunc[idx]) {
                    bool dark = false;
                    if (bitIdx < totalDataBits) {
                        uint8_t cw = finalCw[bitIdx >> 3];
                        dark = ((cw >> (7 - (bitIdx & 7))) & 1) != 0;
                        bitIdx++;
                    }
                    baseMod[idx] = dark ? 1 : 0;
                }
            }
        }
    }

    // Evaluate all 8 masks and choose lowest penalty
    int bestMask = 0;
    int bestPenalty = 0x7FFFFFFF;
    std::vector<uint8_t> bestMod;
    for (int mask = 0; mask < 8; ++mask) {
        std::vector<uint8_t> cand = baseMod;
        for (int y = 0; y < sz; ++y) {
            for (int x = 0; x < sz; ++x) {
                size_t idx = static_cast<size_t>(y * sz + x);
                if (isFunc[idx]) continue;
                bool inv = false;
                switch (mask) {
                    case 0: inv = ((x + y) % 2) == 0; break;
                    case 1: inv = (y % 2) == 0; break;
                    case 2: inv = (x % 3) == 0; break;
                    case 3: inv = ((x + y) % 3) == 0; break;
                    case 4: inv = ((x / 3 + y / 2) % 2) == 0; break;
                    case 5: inv = ((x * y) % 2 + (x * y) % 3) == 0; break;
                    case 6: inv = (((x * y) % 2 + (x * y) % 3) % 2) == 0; break;
                    case 7: inv = (((x + y) % 2 + (x * y) % 3) % 2) == 0; break;
                }
                if (inv) cand[idx] ^= 1;
            }
        }
        draw_format_bits(cand, isFunc, sz, mask);
        int pen = compute_penalty(cand, sz);
        if (pen < bestPenalty) {
            bestPenalty = pen;
            bestMask = mask;
            bestMod = std::move(cand);
        }
    }

    out.size = sz;
    out.modules = std::move(bestMod);
    return true;
}

} // namespace desk2xr
