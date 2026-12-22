#ifndef XrMediaCoreBridge_h
#define XrMediaCoreBridge_h

#import <Foundation/Foundation.h>
#include <stdint.h>

NS_ASSUME_NONNULL_BEGIN

// Objective-C++ bridge wrapping OS-independent C++20 media_core.hpp for macOS Host.
// Shares exact ClockMapper, AudioMixerCore, GopCache, and MpegTsMuxer math across 3 OSes.
@interface D2XMediaCoreBridge : NSObject

- (instancetype)init;

// ClockMapper
- (int64_t)mapVideoPts:(uint64_t)rawPtsUs arrivalUs:(int64_t)arrivalUs;
- (int64_t)mapSameDomainAudioPts:(uint64_t)rawPtsUs arrivalUs:(int64_t)arrivalUs;
+ (int64_t)steadyNowUs;

// AudioMixerCore (channel: 0=AURA App, 1=AURA Mic, 2=PC Sound [muted by default])
- (void)setChannelVolume:(int)ch percent:(int)percent;
- (int)channelVolume:(int)ch;
- (void)setChannelMuted:(int)ch muted:(BOOL)muted;
- (BOOL)channelMuted:(int)ch;
- (void)setAvOffsetMs:(int)offsetMs;
- (int)avOffsetMs;
- (int)mixMode;
- (float)channelLevelDb:(int)ch;
- (float)masterLevelDb;
- (float)channelMeter:(int)ch;
- (float)channelPeakHold:(int)ch;
- (BOOL)channelActive:(int)ch;
- (float)masterMeter;
- (float)masterPeakHold;

- (void)pushAuraUnifiedPcm:(NSData *)pcmData frames:(NSUInteger)frames channels:(uint16_t)channels flags:(uint16_t)flags hostUs:(int64_t)hostUs;
- (void)pushLegacyMicMono:(NSData *)pcmData frames:(NSUInteger)frames hostUs:(int64_t)hostUs;
- (void)pushPcLoopbackStereo:(NSData *)pcmData frames:(NSUInteger)frames hostUs:(int64_t)hostUs;
- (NSData *)popMixed20ms:(int64_t)nowUs hasSignal:(BOOL *)outHasSignal;
+ (NSData *)downsample48kStereoTo16kMono:(NSData *)stereo960Frames;
+ (NSData *)buildStreamingWavHeaderWithSampleRate:(uint32_t)sampleRate channels:(uint16_t)channels;

// H.264 Annex-B helper
+ (void)extractH264NalInfo:(NSData *)annexB sps:(NSData * _Nullable * _Nullable)outSps pps:(NSData * _Nullable * _Nullable)outPps hasIdr:(BOOL *)outHasIdr;

// MpegTsMuxer (per-client instance)
@end

@interface D2XMpegTsMuxerBridge : NSObject

- (instancetype)init;
- (NSData *)muxH264Au:(NSData *)annexB hostUs:(int64_t)hostUs isKey:(BOOL)isKey sps:(NSData *)sps pps:(NSData *)pps;
- (NSData *)muxAacFrame:(NSData *)rawAac hostUs:(int64_t)hostUs sampleRate:(uint32_t)sampleRate channels:(uint8_t)channels;

@end

NS_ASSUME_NONNULL_END

#endif
