#pragma once

// Zero-dependency pure C++20 ISO-BMFF 2-track Fragmented MP4 (fMP4) muxer.
// Writes ftyp + moov/mvex (avc1/avcC + optional mp4a/esds) on first IDR keyframe,
// then flushes self-contained moof + mdat fragments on every IDR (crash-resilient).
// Shared identically between Windows (host-windows) and Linux (host-linux).

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace desk2xr_fmp4 {

class Fmp4Muxer {
public:
    ~Fmp4Muxer() { close(true); }

    bool open(const std::string& path,
              uint32_t width, uint32_t height, uint32_t fps,
              const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps,
              bool hasAudio,
              uint32_t audioSampleRate, uint16_t audioChannels,
              const std::vector<uint8_t>& audioAsc) {
        std::lock_guard<std::mutex> lk(mu_);
        closeLocked(false);
        if (sps.empty() || pps.empty()) return false;
        fp_ = std::fopen(path.c_str(), "wb");
        if (!fp_) return false;
        pathUtf8_ = path;
        return initLocked(width, height, fps, sps, pps, hasAudio, audioSampleRate, audioChannels, audioAsc);
    }

#if defined(_WIN32)
    bool open(const std::wstring& pathW,
              uint32_t width, uint32_t height, uint32_t fps,
              const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps,
              bool hasAudio,
              uint32_t audioSampleRate, uint16_t audioChannels,
              const std::vector<uint8_t>& audioAsc) {
        std::lock_guard<std::mutex> lk(mu_);
        closeLocked(false);
        if (sps.empty() || pps.empty()) return false;
        fp_ = _wfopen(pathW.c_str(), L"wb");
        if (!fp_) return false;
        pathUtf8_.clear();
        return initLocked(width, height, fps, sps, pps, hasAudio, audioSampleRate, audioChannels, audioAsc);
    }
#endif

    bool writeVideoAnnexB(const uint8_t* data, size_t len, uint64_t ptsUs, bool isKey) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!opened_ || !fp_ || !data || len == 0) return false;
        std::vector<uint8_t> avcc = annexBToAvcc(data, len);
        if (avcc.empty()) return false;

        if (isKey && !vidSamples_.empty()) {
            flushFragmentLocked();
        }
        const uint32_t defaultDur = kVideoTimescale / fps_;
        Sample s;
        s.data = std::move(avcc);
        s.isKey = isKey;
        s.ptsUs = ptsUs;
        s.dur = defaultDur;
        if (!vidSamples_.empty()) {
            auto& prev = vidSamples_.back();
            if (ptsUs > prev.ptsUs) {
                uint64_t dt = ((ptsUs - prev.ptsUs) * kVideoTimescale) / 1000000ULL;
                prev.dur = static_cast<uint32_t>(std::clamp<uint64_t>(dt, 100ULL, kVideoTimescale));
            }
        }
        vidSamples_.push_back(std::move(s));
        ++videoFrames_;
        return true;
    }

    bool writeAudioRawAac(const uint8_t* data, size_t len, uint64_t /*ptsUs*/) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!opened_ || !fp_ || !hasAudio_ || !data || len == 0) return false;
        Sample s;
        s.data.assign(data, data + len);
        s.isKey = true;
        s.dur = 1024u;
        audSamples_.push_back(std::move(s));
        ++audioFrames_;
        return true;
    }

    void flushFragment() {
        std::lock_guard<std::mutex> lk(mu_);
        if (opened_) flushFragmentLocked();
    }

    // Closes the file without flushing pending samples (simulates abrupt process crash).
    void simulateCrashClose() {
        std::lock_guard<std::mutex> lk(mu_);
        closeLocked(false);
    }

    void close(bool flushRemaining = true) {
        std::lock_guard<std::mutex> lk(mu_);
        closeLocked(flushRemaining);
    }

    bool isOpen() const {
        std::lock_guard<std::mutex> lk(mu_);
        return opened_;
    }

    uint64_t videoFrameCount() const {
        std::lock_guard<std::mutex> lk(mu_);
        return videoFrames_;
    }

    uint64_t audioFrameCount() const {
        std::lock_guard<std::mutex> lk(mu_);
        return audioFrames_;
    }

    uint32_t fragmentsWritten() const {
        std::lock_guard<std::mutex> lk(mu_);
        return (seqNum_ > 1u) ? (seqNum_ - 1u) : 0u;
    }

    const std::string& path() const { return pathUtf8_; }

    static std::vector<uint8_t> buildDefaultAacLcAsc(uint32_t sampleRate, uint16_t channels) {
        static constexpr uint32_t kRates[] = {
            96000, 88200, 64000, 48000, 44100, 32000,
            24000, 22050, 16000, 12000, 11025, 8000, 7350
        };
        uint8_t freqIdx = 3u; // 48kHz
        for (uint8_t i = 0; i < 13u; ++i) {
            if (kRates[i] == sampleRate) { freqIdx = i; break; }
        }
        const uint8_t objType = 2u; // AAC-LC
        const uint8_t chanCfg = static_cast<uint8_t>(std::clamp<int>(channels, 1, 7));
        const uint8_t b0 = static_cast<uint8_t>((objType << 3) | ((freqIdx >> 1) & 0x07u));
        const uint8_t b1 = static_cast<uint8_t>(((freqIdx & 0x01u) << 7) | ((chanCfg & 0x0Fu) << 3));
        return { b0, b1 };
    }

private:
    static constexpr uint32_t kVideoTimescale = 90000u;

    struct Sample {
        std::vector<uint8_t> data;
        bool isKey = false;
        uint64_t ptsUs = 0;
        uint32_t dur = 1500u;
    };

    bool initLocked(uint32_t width, uint32_t height, uint32_t fps,
                    const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps,
                    bool hasAudio,
                    uint32_t audioSampleRate, uint16_t audioChannels,
                    const std::vector<uint8_t>& audioAsc) {
        width_ = std::max<uint32_t>(16u, width);
        height_ = std::max<uint32_t>(16u, height);
        fps_ = std::max<uint32_t>(1u, fps);
        sps_ = stripStartCode(sps);
        pps_ = stripStartCode(pps);
        audioRate_ = (audioSampleRate > 0) ? audioSampleRate : 48000u;
        audioCh_ = (audioChannels > 0) ? audioChannels : 2u;
        audioAsc_.clear();
        if (hasAudio) {
            if (audioAsc.size() >= 14u) {
                // Strip Windows MF HEAACWAVEINFO 12-byte header before AudioSpecificConfig.
                audioAsc_.assign(audioAsc.begin() + 12, audioAsc.end());
            } else if (!audioAsc.empty()) {
                audioAsc_ = audioAsc;
            } else {
                audioAsc_ = buildDefaultAacLcAsc(audioRate_, audioCh_);
            }
        }
        hasAudio_ = hasAudio && !audioAsc_.empty();
        seqNum_ = 1u;
        bytesWritten_ = 0;
        vidBaseTime_ = 0;
        audBaseTime_ = 0;
        videoFrames_ = 0;
        audioFrames_ = 0;
        vidSamples_.clear();
        audSamples_.clear();

        std::vector<uint8_t> initSeg;
        appendFtyp(initSeg);
        appendMoov(initSeg);
        if (!writeAllLocked(initSeg.data(), initSeg.size())) {
            closeLocked(false);
            return false;
        }
        std::fflush(fp_);
        opened_ = true;
        return true;
    }

    bool writeAllLocked(const void* data, size_t len) {
        if (!fp_) return false;
        if (len == 0) return true;
        if (std::fwrite(data, 1, len, fp_) != len) return false;
        bytesWritten_ += len;
        return true;
    }

    static void putU16(std::vector<uint8_t>& b, uint16_t v) {
        b.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
        b.push_back(static_cast<uint8_t>(v & 0xFFu));
    }
    static void putU24(std::vector<uint8_t>& b, uint32_t v) {
        b.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
        b.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
        b.push_back(static_cast<uint8_t>(v & 0xFFu));
    }
    static void putU32(std::vector<uint8_t>& b, uint32_t v) {
        b.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
        b.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
        b.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
        b.push_back(static_cast<uint8_t>(v & 0xFFu));
    }
    static void putU64(std::vector<uint8_t>& b, uint64_t v) {
        putU32(b, static_cast<uint32_t>((v >> 32) & 0xFFFFFFFFULL));
        putU32(b, static_cast<uint32_t>(v & 0xFFFFFFFFULL));
    }
    static void put4cc(std::vector<uint8_t>& b, const char cc[4]) {
        b.insert(b.end(), cc, cc + 4);
    }
    static void patchU32(std::vector<uint8_t>& b, size_t off, uint32_t v) {
        b[off + 0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
        b[off + 1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
        b[off + 2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        b[off + 3] = static_cast<uint8_t>(v & 0xFFu);
    }
    static size_t beginBox(std::vector<uint8_t>& b, const char cc[4]) {
        size_t pos = b.size();
        putU32(b, 0);
        put4cc(b, cc);
        return pos;
    }
    static void endBox(std::vector<uint8_t>& b, size_t pos) {
        patchU32(b, pos, static_cast<uint32_t>(b.size() - pos));
    }
    static void putIdentityMatrix(std::vector<uint8_t>& b) {
        putU32(b, 0x00010000u); putU32(b, 0); putU32(b, 0);
        putU32(b, 0); putU32(b, 0x00010000u); putU32(b, 0);
        putU32(b, 0); putU32(b, 0); putU32(b, 0x40000000u);
    }

    static std::vector<uint8_t> stripStartCode(const std::vector<uint8_t>& nal) {
        size_t off = 0;
        if (nal.size() >= 4 && nal[0] == 0 && nal[1] == 0 && nal[2] == 0 && nal[3] == 1) off = 4;
        else if (nal.size() >= 3 && nal[0] == 0 && nal[1] == 0 && nal[2] == 1) off = 3;
        return std::vector<uint8_t>(nal.begin() + static_cast<std::ptrdiff_t>(off), nal.end());
    }

    static std::vector<uint8_t> annexBToAvcc(const uint8_t* data, size_t len) {
        std::vector<uint8_t> out;
        out.reserve(len + 16);
        auto findSc = [&](size_t from, size_t& scPos, size_t& scLen) -> bool {
            for (size_t k = from; k + 2 < len; ++k) {
                if (data[k] == 0 && data[k + 1] == 0) {
                    if (data[k + 2] == 1) { scPos = k; scLen = 3; return true; }
                    if (k + 3 < len && data[k + 2] == 0 && data[k + 3] == 1) { scPos = k; scLen = 4; return true; }
                }
            }
            return false;
        };
        size_t p = 0, sl = 0;
        if (!findSc(0, p, sl)) {
            if (len > 0) {
                putU32(out, static_cast<uint32_t>(len));
                out.insert(out.end(), data, data + len);
            }
            return out;
        }
        while (p < len) {
            size_t nalStart = p + sl;
            size_t np = len, nsl = 0;
            bool hasNext = findSc(nalStart, np, nsl);
            size_t nalEnd = hasNext ? np : len;
            if (nalEnd > nalStart) {
                uint8_t nt = data[nalStart] & 0x1Fu;
                // Keep VCL + SEI; skip AUD/SPS/PPS inside samples (SPS/PPS are stored in avcC).
                if (nt != 9u && nt != 7u && nt != 8u) {
                    putU32(out, static_cast<uint32_t>(nalEnd - nalStart));
                    out.insert(out.end(), data + nalStart, data + nalEnd);
                }
            }
            if (!hasNext) break;
            p = np; sl = nsl;
        }
        return out;
    }

    void appendFtyp(std::vector<uint8_t>& b) const {
        size_t box = beginBox(b, "ftyp");
        put4cc(b, "isom");
        putU32(b, 0x00000200u);
        put4cc(b, "isom");
        put4cc(b, "iso5");
        put4cc(b, "avc1");
        put4cc(b, "mp41");
        endBox(b, box);
    }

    void appendMoov(std::vector<uint8_t>& b) const {
        size_t moov = beginBox(b, "moov");
        {
            size_t mvhd = beginBox(b, "mvhd");
            putU32(b, 0);
            putU32(b, 0); putU32(b, 0);
            putU32(b, 1000u);
            putU32(b, 0);
            putU32(b, 0x00010000u);
            putU16(b, 0x0100u);
            putU16(b, 0); putU32(b, 0); putU32(b, 0);
            putIdentityMatrix(b);
            for (int i = 0; i < 6; ++i) putU32(b, 0);
            putU32(b, hasAudio_ ? 3u : 2u);
            endBox(b, mvhd);
        }
        appendVideoTrak(b);
        if (hasAudio_) appendAudioTrak(b);
        {
            size_t mvex = beginBox(b, "mvex");
            appendTrex(b, 1u);
            if (hasAudio_) appendTrex(b, 2u);
            endBox(b, mvex);
        }
        endBox(b, moov);
    }

    void appendTrex(std::vector<uint8_t>& b, uint32_t trackId) const {
        size_t trex = beginBox(b, "trex");
        putU32(b, 0);
        putU32(b, trackId);
        putU32(b, 1u);
        putU32(b, 0);
        putU32(b, 0);
        putU32(b, 0);
        endBox(b, trex);
    }

    void appendEmptyStbl(std::vector<uint8_t>& b, bool isVideo) const {
        size_t stbl = beginBox(b, "stbl");
        {
            size_t stsd = beginBox(b, "stsd");
            putU32(b, 0);
            putU32(b, 1u);
            if (isVideo) {
                size_t avc1 = beginBox(b, "avc1");
                for (int i = 0; i < 6; ++i) b.push_back(0);
                putU16(b, 1u);
                putU16(b, 0); putU16(b, 0);
                putU32(b, 0); putU32(b, 0); putU32(b, 0);
                putU16(b, static_cast<uint16_t>(width_));
                putU16(b, static_cast<uint16_t>(height_));
                putU32(b, 0x00480000u); putU32(b, 0x00480000u);
                putU32(b, 0); putU16(b, 1u);
                for (int i = 0; i < 32; ++i) b.push_back(0);
                putU16(b, 0x0018u); putU16(b, 0xFFFFu);
                {
                    size_t avcc = beginBox(b, "avcC");
                    const uint8_t profileIdc = (sps_.size() > 1) ? sps_[1] : 0x64u;
                    b.push_back(1u);
                    b.push_back(profileIdc);
                    b.push_back(sps_.size() > 2 ? sps_[2] : 0x00u);
                    b.push_back(sps_.size() > 3 ? sps_[3] : 0x32u);
                    b.push_back(0xFFu); // lengthSizeMinusOne = 3
                    b.push_back(0xE1u); // 1 SPS
                    putU16(b, static_cast<uint16_t>(sps_.size()));
                    b.insert(b.end(), sps_.begin(), sps_.end());
                    b.push_back(0x01u); // 1 PPS
                    putU16(b, static_cast<uint16_t>(pps_.size()));
                    b.insert(b.end(), pps_.begin(), pps_.end());
                    // Mandatory ISO/IEC 14496-15 extension tail for High/10/4:2:2/4:4:4 profiles.
                    if (profileIdc == 100u || profileIdc == 110u ||
                        profileIdc == 122u || profileIdc == 244u) {
                        b.push_back(0xFDu); // chroma_format_idc = 1 (4:2:0)
                        b.push_back(0xF8u); // bit_depth_luma_minus8 = 0
                        b.push_back(0xF8u); // bit_depth_chroma_minus8 = 0
                        b.push_back(0x00u); // numOfSequenceParameterSetExt = 0
                    }
                    endBox(b, avcc);
                }
                endBox(b, avc1);
            } else {
                size_t mp4a = beginBox(b, "mp4a");
                for (int i = 0; i < 6; ++i) b.push_back(0);
                putU16(b, 1u);
                putU32(b, 0); putU32(b, 0);
                putU16(b, audioCh_);
                putU16(b, 16u);
                putU16(b, 0); putU16(b, 0);
                putU32(b, audioRate_ << 16);
                {
                    size_t esds = beginBox(b, "esds");
                    putU32(b, 0);
                    uint8_t dsiLen = static_cast<uint8_t>(audioAsc_.size());
                    b.push_back(0x03u); b.push_back(static_cast<uint8_t>(23u + dsiLen));
                    putU16(b, 2u); b.push_back(0);
                    b.push_back(0x04u); b.push_back(static_cast<uint8_t>(15u + dsiLen));
                    b.push_back(0x40u); // MPEG-4 Audio
                    b.push_back(0x15u); // AudioStream
                    putU24(b, 0);
                    putU32(b, 160000u);
                    putU32(b, 160000u);
                    b.push_back(0x05u); b.push_back(dsiLen);
                    b.insert(b.end(), audioAsc_.begin(), audioAsc_.end());
                    b.push_back(0x06u); b.push_back(0x01u); b.push_back(0x02u);
                    endBox(b, esds);
                }
                endBox(b, mp4a);
            }
            endBox(b, stsd);
        }
        auto emptyFull = [&](const char cc[4]) {
            size_t x = beginBox(b, cc);
            putU32(b, 0); putU32(b, 0);
            endBox(b, x);
        };
        emptyFull("stts");
        emptyFull("stsc");
        {
            size_t stsz = beginBox(b, "stsz");
            putU32(b, 0); putU32(b, 0); putU32(b, 0);
            endBox(b, stsz);
        }
        emptyFull("stco");
        endBox(b, stbl);
    }

    void appendVideoTrak(std::vector<uint8_t>& b) const {
        size_t trak = beginBox(b, "trak");
        {
            size_t tkhd = beginBox(b, "tkhd");
            putU32(b, 0x00000003u);
            putU32(b, 0); putU32(b, 0);
            putU32(b, 1u); putU32(b, 0); putU32(b, 0);
            putU32(b, 0); putU32(b, 0);
            putU16(b, 0); putU16(b, 0); putU16(b, 0); putU16(b, 0);
            putIdentityMatrix(b);
            putU32(b, width_ << 16);
            putU32(b, height_ << 16);
            endBox(b, tkhd);
        }
        {
            size_t mdia = beginBox(b, "mdia");
            {
                size_t mdhd = beginBox(b, "mdhd");
                putU32(b, 0); putU32(b, 0); putU32(b, 0);
                putU32(b, kVideoTimescale); putU32(b, 0);
                putU16(b, 0x55C4u); putU16(b, 0);
                endBox(b, mdhd);
            }
            {
                size_t hdlr = beginBox(b, "hdlr");
                putU32(b, 0); putU32(b, 0);
                put4cc(b, "vide");
                putU32(b, 0); putU32(b, 0); putU32(b, 0);
                const char name[] = "VideoHandler";
                b.insert(b.end(), name, name + sizeof(name));
                endBox(b, hdlr);
            }
            {
                size_t minf = beginBox(b, "minf");
                {
                    size_t vmhd = beginBox(b, "vmhd");
                    putU32(b, 1u); putU16(b, 0); putU16(b, 0); putU16(b, 0); putU16(b, 0);
                    endBox(b, vmhd);
                }
                {
                    size_t dinf = beginBox(b, "dinf");
                    size_t dref = beginBox(b, "dref");
                    putU32(b, 0); putU32(b, 1u);
                    size_t url = beginBox(b, "url ");
                    putU32(b, 1u);
                    endBox(b, url);
                    endBox(b, dref);
                    endBox(b, dinf);
                }
                appendEmptyStbl(b, true);
                endBox(b, minf);
            }
            endBox(b, mdia);
        }
        endBox(b, trak);
    }

    void appendAudioTrak(std::vector<uint8_t>& b) const {
        size_t trak = beginBox(b, "trak");
        {
            size_t tkhd = beginBox(b, "tkhd");
            putU32(b, 0x00000003u);
            putU32(b, 0); putU32(b, 0);
            putU32(b, 2u); putU32(b, 0); putU32(b, 0);
            putU32(b, 0); putU32(b, 0);
            putU16(b, 0); putU16(b, 0); putU16(b, 0x0100u); putU16(b, 0);
            putIdentityMatrix(b);
            putU32(b, 0); putU32(b, 0);
            endBox(b, tkhd);
        }
        {
            size_t mdia = beginBox(b, "mdia");
            {
                size_t mdhd = beginBox(b, "mdhd");
                putU32(b, 0); putU32(b, 0); putU32(b, 0);
                putU32(b, audioRate_); putU32(b, 0);
                putU16(b, 0x55C4u); putU16(b, 0);
                endBox(b, mdhd);
            }
            {
                size_t hdlr = beginBox(b, "hdlr");
                putU32(b, 0); putU32(b, 0);
                put4cc(b, "soun");
                putU32(b, 0); putU32(b, 0); putU32(b, 0);
                const char name[] = "SoundHandler";
                b.insert(b.end(), name, name + sizeof(name));
                endBox(b, hdlr);
            }
            {
                size_t minf = beginBox(b, "minf");
                {
                    size_t smhd = beginBox(b, "smhd");
                    putU32(b, 0); putU16(b, 0); putU16(b, 0);
                    endBox(b, smhd);
                }
                {
                    size_t dinf = beginBox(b, "dinf");
                    size_t dref = beginBox(b, "dref");
                    putU32(b, 0); putU32(b, 1u);
                    size_t url = beginBox(b, "url ");
                    putU32(b, 1u);
                    endBox(b, url);
                    endBox(b, dref);
                    endBox(b, dinf);
                }
                appendEmptyStbl(b, false);
                endBox(b, minf);
            }
            endBox(b, mdia);
        }
        endBox(b, trak);
    }

    void flushFragmentLocked() {
        if (!fp_ || (vidSamples_.empty() && audSamples_.empty())) return;
        const bool hasV = !vidSamples_.empty();
        const bool hasA = hasAudio_ && !audSamples_.empty();
        const uint64_t moofOffset = bytesWritten_;

        std::vector<uint8_t> moof;
        size_t moofBox = beginBox(moof, "moof");
        {
            size_t mfhd = beginBox(moof, "mfhd");
            putU32(moof, 0);
            putU32(moof, seqNum_++);
            endBox(moof, mfhd);
        }
        size_t vidDataOffPatch = 0;
        size_t audDataOffPatch = 0;
        uint32_t vidBytesTotal = 0;
        for (const auto& s : vidSamples_) vidBytesTotal += static_cast<uint32_t>(s.data.size());

        if (hasV) {
            size_t traf = beginBox(moof, "traf");
            {
                size_t tfhd = beginBox(moof, "tfhd");
                // base-data-offset-present (0x1) | sample-description-index-present (0x2)
                putU32(moof, 0x00000003u);
                putU32(moof, 1u);
                putU64(moof, moofOffset);
                putU32(moof, 1u);
                endBox(moof, tfhd);
            }
            {
                size_t tfdt = beginBox(moof, "tfdt");
                putU32(moof, 0x01000000u);
                putU64(moof, vidBaseTime_);
                endBox(moof, tfdt);
            }
            {
                size_t trun = beginBox(moof, "trun");
                putU32(moof, 0x00000701u); // data-offset | dur | size | flags
                putU32(moof, static_cast<uint32_t>(vidSamples_.size()));
                vidDataOffPatch = moof.size();
                putU32(moof, 0);
                for (const auto& s : vidSamples_) {
                    putU32(moof, s.dur);
                    putU32(moof, static_cast<uint32_t>(s.data.size()));
                    putU32(moof, s.isKey ? 0x02000000u : 0x00010000u);
                    vidBaseTime_ += s.dur;
                }
                endBox(moof, trun);
            }
            endBox(moof, traf);
        }
        if (hasA) {
            size_t traf = beginBox(moof, "traf");
            {
                size_t tfhd = beginBox(moof, "tfhd");
                putU32(moof, 0x00000003u);
                putU32(moof, 2u);
                putU64(moof, moofOffset);
                putU32(moof, 1u);
                endBox(moof, tfhd);
            }
            {
                size_t tfdt = beginBox(moof, "tfdt");
                putU32(moof, 0x01000000u);
                putU64(moof, audBaseTime_);
                endBox(moof, tfdt);
            }
            {
                size_t trun = beginBox(moof, "trun");
                putU32(moof, 0x00000301u); // data-offset | dur | size
                putU32(moof, static_cast<uint32_t>(audSamples_.size()));
                audDataOffPatch = moof.size();
                putU32(moof, 0);
                for (const auto& s : audSamples_) {
                    putU32(moof, s.dur);
                    putU32(moof, static_cast<uint32_t>(s.data.size()));
                    audBaseTime_ += s.dur;
                }
                endBox(moof, trun);
            }
            endBox(moof, traf);
        }
        endBox(moof, moofBox);

        const uint32_t moofSize = static_cast<uint32_t>(moof.size());
        if (hasV) patchU32(moof, vidDataOffPatch, moofSize + 8u);
        if (hasA) patchU32(moof, audDataOffPatch, moofSize + 8u + vidBytesTotal);

        uint32_t audBytesTotal = 0;
        for (const auto& s : audSamples_) audBytesTotal += static_cast<uint32_t>(s.data.size());
        std::vector<uint8_t> mdatHdr;
        putU32(mdatHdr, 8u + vidBytesTotal + audBytesTotal);
        put4cc(mdatHdr, "mdat");

        writeAllLocked(moof.data(), moof.size());
        writeAllLocked(mdatHdr.data(), mdatHdr.size());
        for (const auto& s : vidSamples_) writeAllLocked(s.data.data(), s.data.size());
        for (const auto& s : audSamples_) writeAllLocked(s.data.data(), s.data.size());
        std::fflush(fp_);

        vidSamples_.clear();
        audSamples_.clear();
    }

    void closeLocked(bool flushRemaining) {
        if (fp_) {
            if (flushRemaining) flushFragmentLocked();
            std::fclose(fp_);
            fp_ = nullptr;
        }
        opened_ = false;
        vidSamples_.clear();
        audSamples_.clear();
    }

    mutable std::mutex mu_;
    FILE* fp_ = nullptr;
    bool opened_ = false;
    std::string pathUtf8_;
    uint32_t width_ = 1920u;
    uint32_t height_ = 1200u;
    uint32_t fps_ = 60u;
    std::vector<uint8_t> sps_;
    std::vector<uint8_t> pps_;
    bool hasAudio_ = false;
    uint32_t audioRate_ = 48000u;
    uint16_t audioCh_ = 2u;
    std::vector<uint8_t> audioAsc_;
    uint32_t seqNum_ = 1u;
    uint64_t bytesWritten_ = 0;
    uint64_t vidBaseTime_ = 0;
    uint64_t audBaseTime_ = 0;
    uint64_t videoFrames_ = 0;
    uint64_t audioFrames_ = 0;
    std::vector<Sample> vidSamples_;
    std::vector<Sample> audSamples_;
};

} // namespace desk2xr_fmp4
