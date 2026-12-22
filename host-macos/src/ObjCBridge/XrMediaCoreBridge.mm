#import "XrMediaCoreBridge.h"
#include "../../../host-windows/src/media_core.hpp"
#include <vector>

@implementation D2XMediaCoreBridge {
    desk2xr::ClockMapper _clock;
    desk2xr::AudioMixerCore _mixer;
}

- (instancetype)init {
    self = [super init];
    return self;
}

- (int64_t)mapVideoPts:(uint64_t)rawPtsUs arrivalUs:(int64_t)arrivalUs {
    return _clock.map_video_pts(rawPtsUs, arrivalUs);
}

- (int64_t)mapSameDomainAudioPts:(uint64_t)rawPtsUs arrivalUs:(int64_t)arrivalUs {
    return _clock.map_same_domain_audio_pts(rawPtsUs, arrivalUs);
}

+ (int64_t)steadyNowUs {
    return desk2xr::steady_now_us();
}

- (void)setChannelVolume:(int)ch percent:(int)percent {
    _mixer.set_channel_volume(ch, percent);
}

- (int)channelVolume:(int)ch {
    return _mixer.channel_volume(ch);
}

- (void)setChannelMuted:(int)ch muted:(BOOL)muted {
    _mixer.set_channel_muted(ch, muted ? true : false);
}

- (BOOL)channelMuted:(int)ch {
    return _mixer.channel_muted(ch) ? YES : NO;
}

- (void)setAvOffsetMs:(int)offsetMs {
    _mixer.set_av_offset_ms(offsetMs);
}

- (int)avOffsetMs {
    return _mixer.av_offset_ms();
}

- (int)mixMode {
    return _mixer.mix_mode();
}

- (float)channelLevelDb:(int)ch {
    auto m = _mixer.snapshot();
    if (ch < 0 || ch >= 3) return -50.0f;
    return m.ch[ch].meter * 50.0f - 50.0f;
}

- (float)masterLevelDb {
    auto m = _mixer.snapshot();
    return m.master_meter * 50.0f - 50.0f;
}

- (float)channelMeter:(int)ch {
    auto m = _mixer.snapshot();
    if (ch < 0 || ch >= 3) return 0.0f;
    return m.ch[ch].meter;
}

- (float)channelPeakHold:(int)ch {
    auto m = _mixer.snapshot();
    if (ch < 0 || ch >= 3) return 0.0f;
    return m.ch[ch].peak_hold;
}

- (BOOL)channelActive:(int)ch {
    auto m = _mixer.snapshot();
    if (ch < 0 || ch >= 3) return NO;
    return m.ch[ch].active ? YES : NO;
}

- (float)masterMeter {
    return _mixer.snapshot().master_meter;
}

- (float)masterPeakHold {
    return _mixer.snapshot().master_peak;
}

- (void)pushAuraUnifiedPcm:(NSData *)pcmData frames:(NSUInteger)frames channels:(uint16_t)channels flags:(uint16_t)flags hostUs:(int64_t)hostUs {
    if (pcmData.length == 0 || frames == 0) return;
    _mixer.push_aura_unified_pcm(reinterpret_cast<const int16_t *>(pcmData.bytes), frames, channels, flags, hostUs);
}

- (void)pushLegacyMicMono:(NSData *)pcmData frames:(NSUInteger)frames hostUs:(int64_t)hostUs {
    if (pcmData.length == 0 || frames == 0) return;
    _mixer.push_legacy_mic_mono(reinterpret_cast<const int16_t *>(pcmData.bytes), frames, hostUs);
}

- (void)pushPcLoopbackStereo:(NSData *)pcmData frames:(NSUInteger)frames hostUs:(int64_t)hostUs {
    if (pcmData.length == 0 || frames == 0) return;
    _mixer.push_pc_loopback_stereo(reinterpret_cast<const int16_t *>(pcmData.bytes), frames, hostUs);
}

- (NSData *)popMixed20ms:(int64_t)nowUs hasSignal:(BOOL *)outHasSignal {
    desk2xr::AudioBlock blk;
    _mixer.pop_mixed_20ms(nowUs, blk);
    if (outHasSignal) *outHasSignal = blk.has_signal ? YES : NO;
    return [NSData dataWithBytes:blk.pcm.data() length:blk.pcm.size() * sizeof(int16_t)];
}

+ (NSData *)downsample48kStereoTo16kMono:(NSData *)stereo960Frames {
    desk2xr::AudioBlock blk;
    size_t copyBytes = std::min(stereo960Frames.length, blk.pcm.size() * sizeof(int16_t));
    if (copyBytes > 0) {
        std::memcpy(blk.pcm.data(), stereo960Frames.bytes, copyBytes);
    }
    int16_t mono[320]{};
    desk2xr::AudioMixerCore::downsample_48k_stereo_to_16k_mono(blk, mono);
    return [NSData dataWithBytes:mono length:sizeof(mono)];
}

+ (NSData *)buildStreamingWavHeaderWithSampleRate:(uint32_t)sampleRate channels:(uint16_t)channels {
    uint8_t hdr[44]{};
    desk2xr::AudioMixerCore::build_streaming_wav_header(sampleRate, channels, hdr);
    return [NSData dataWithBytes:hdr length:sizeof(hdr)];
}

+ (void)extractH264NalInfo:(NSData *)annexB sps:(NSData * _Nullable * _Nullable)outSps pps:(NSData * _Nullable * _Nullable)outPps hasIdr:(BOOL *)outHasIdr {
    std::vector<uint8_t> sps, pps;
    bool hasIdr = false;
    desk2xr::extract_h264_nal_info(reinterpret_cast<const uint8_t *>(annexB.bytes), annexB.length, sps, pps, hasIdr);
    if (outSps) *outSps = sps.empty() ? nil : [NSData dataWithBytes:sps.data() length:sps.size()];
    if (outPps) *outPps = pps.empty() ? nil : [NSData dataWithBytes:pps.data() length:pps.size()];
    if (outHasIdr) *outHasIdr = hasIdr ? YES : NO;
}

@end

@implementation D2XMpegTsMuxerBridge {
    desk2xr::MpegTsMuxer _mux;
}

- (instancetype)init {
    self = [super init];
    return self;
}

- (NSData *)muxH264Au:(NSData *)annexB hostUs:(int64_t)hostUs isKey:(BOOL)isKey sps:(NSData *)sps pps:(NSData *)pps {
    std::vector<uint8_t> sVec(static_cast<const uint8_t *>(sps.bytes), static_cast<const uint8_t *>(sps.bytes) + sps.length);
    std::vector<uint8_t> pVec(static_cast<const uint8_t *>(pps.bytes), static_cast<const uint8_t *>(pps.bytes) + pps.length);
    std::vector<uint8_t> out;
    _mux.mux_video_au(reinterpret_cast<const uint8_t *>(annexB.bytes), annexB.length, sVec, pVec, hostUs, isKey ? true : false, out);
    return [NSData dataWithBytes:out.data() length:out.size()];
}

- (NSData *)muxAacFrame:(NSData *)rawAac hostUs:(int64_t)hostUs sampleRate:(uint32_t)sampleRate channels:(uint8_t)channels {
    desk2xr::AacFrame af;
    af.raw_block = std::make_shared<const std::vector<uint8_t>>(
        static_cast<const uint8_t *>(rawAac.bytes),
        static_cast<const uint8_t *>(rawAac.bytes) + rawAac.length
    );
    af.host_us = hostUs;
    af.sample_rate = sampleRate;
    af.channels = channels;
    std::vector<uint8_t> out;
    _mux.mux_aac_frame(af, out);
    return [NSData dataWithBytes:out.data() length:out.size()];
}

@end
