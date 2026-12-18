import Foundation
import CoreAudio
import CoreMedia
import CoreGraphics
import ScreenCaptureKit

enum AudioWire {
    static let kda1Magic: UInt32 = 0x4B444131 // "KDA1"
    static let typeSpeaker: UInt16 = 1        // PCM16 48kHz Stereo (Host -> XR)
    static let typeMic: UInt16 = 2            // PCM16 48kHz Mono (XR -> Host)

    static func encodeHeader(type: UInt16, payloadLen: UInt16) -> Data {
        var data = Data(capacity: 8)
        var m = kda1Magic.littleEndian
        var t = type.littleEndian
        var l = payloadLen.littleEndian
        withUnsafeBytes(of: &m) { data.append(contentsOf: $0) }
        withUnsafeBytes(of: &t) { data.append(contentsOf: $0) }
        withUnsafeBytes(of: &l) { data.append(contentsOf: $0) }
        return data
    }
}

final class SystemMuteGuard {
    private var deviceId: AudioDeviceID = kAudioObjectUnknown
    private var previousMute: UInt32 = 0
    private var didMute: Bool = false

    func muteIfNeeded() {
        var devId = AudioDeviceID(kAudioObjectUnknown)
        var size = UInt32(MemoryLayout<AudioDeviceID>.size)
        var addr = AudioObjectPropertyAddress(
            mSelector: kAudioHardwarePropertyDefaultOutputDevice,
            mScope: kAudioObjectPropertyScopeGlobal,
            mElement: kAudioObjectPropertyElementMain
        )
        guard AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &addr, 0, nil, &size, &devId) == noErr,
              devId != kAudioObjectUnknown else { return }

        var muteAddr = AudioObjectPropertyAddress(
            mSelector: kAudioDevicePropertyMute,
            mScope: kAudioDevicePropertyScopeOutput,
            mElement: kAudioObjectPropertyElementMain
        )
        guard AudioObjectHasProperty(devId, &muteAddr) else { return }

        var curMute: UInt32 = 0
        var mSize = UInt32(MemoryLayout<UInt32>.size)
        if AudioObjectGetPropertyData(devId, &muteAddr, 0, nil, &mSize, &curMute) == noErr {
            previousMute = curMute
            deviceId = devId
            if curMute == 0 {
                var one: UInt32 = 1
                if AudioObjectSetPropertyData(devId, &muteAddr, 0, nil, mSize, &one) == noErr {
                    didMute = true
                }
            }
        }
    }

    func restore() {
        guard didMute, deviceId != kAudioObjectUnknown else { return }
        var muteAddr = AudioObjectPropertyAddress(
            mSelector: kAudioDevicePropertyMute,
            mScope: kAudioDevicePropertyScopeOutput,
            mElement: kAudioObjectPropertyElementMain
        )
        var val = previousMute
        let mSize = UInt32(MemoryLayout<UInt32>.size)
        _ = AudioObjectSetPropertyData(deviceId, &muteAddr, 0, nil, mSize, &val)
        didMute = false
    }

    deinit {
        restore()
    }
}

final class AudioStreamPipeline: NSObject, SCStreamOutput, SCStreamDelegate, @unchecked Sendable {
    private let onPcmChunk: (Data) -> Void
    private let onError: (String) -> Void
    private let audioQueue = DispatchQueue(label: "com.k-root.desk2xr.audio", qos: .userInteractive)
    private let stateLock = NSLock()
    private var scStream: SCStream?
    private var isStopped = false

    init(onPcmChunk: @escaping (Data) -> Void, onError: @escaping (String) -> Void) {
        self.onPcmChunk = onPcmChunk
        self.onError = onError
        super.init()
    }

    func start() async throws {
        let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
        guard let scDisplay = content.displays.first else {
            throw NSError(domain: "Desk2XR", code: 2, userInfo: [NSLocalizedDescriptionKey: "No display for audio capture"])
        }
        let filter = SCContentFilter(display: scDisplay, excludingWindows: [])
        let cfg = SCStreamConfiguration()
        cfg.width = 64
        cfg.height = 64
        cfg.minimumFrameInterval = CMTime(value: 1, timescale: 2)
        cfg.showsCursor = false
        cfg.capturesAudio = true
        cfg.excludesCurrentProcessAudio = true
        cfg.sampleRate = 48_000
        cfg.channelCount = 2

        let stream = SCStream(filter: filter, configuration: cfg, delegate: self)
        try stream.addStreamOutput(self, type: .audio, sampleHandlerQueue: audioQueue)
        self.scStream = stream
        try await stream.startCapture()
    }

    func stop() {
        stateLock.lock()
        if isStopped {
            stateLock.unlock()
            return
        }
        isStopped = true
        let stream = scStream
        scStream = nil
        stateLock.unlock()
        if let s = stream {
            Task { try? await s.stopCapture() }
        }
    }

    func stream(_ stream: SCStream, didOutputSampleBuffer sampleBuffer: CMSampleBuffer, of type: SCStreamOutputType) {
        guard type == .audio, sampleBuffer.isValid else { return }
        stateLock.lock()
        let stopped = isStopped
        stateLock.unlock()
        if stopped { return }

        guard let fmtDesc = CMSampleBufferGetFormatDescription(sampleBuffer),
              let asbdPtr = CMAudioFormatDescriptionGetStreamBasicDescription(fmtDesc) else { return }
        let asbd = asbdPtr.pointee
        let numFrames = CMSampleBufferGetNumSamples(sampleBuffer)
        guard numFrames > 0 else { return }

        var blockBuffer: CMBlockBuffer?
        var neededSize = 0
        var status = CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(
            sampleBuffer,
            bufferListSizeNeededOut: &neededSize,
            bufferListOut: nil,
            bufferListSize: 0,
            blockBufferAllocator: nil,
            blockBufferMemoryAllocator: nil,
            flags: 0,
            blockBufferOut: nil
        )
        guard status == noErr, neededSize > 0 else { return }

        let rawMem = UnsafeMutableRawPointer.allocate(byteCount: neededSize, alignment: MemoryLayout<AudioBufferList>.alignment)
        defer { rawMem.deallocate() }
        let ablPtr = rawMem.assumingMemoryBound(to: AudioBufferList.self)

        status = CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(
            sampleBuffer,
            bufferListSizeNeededOut: nil,
            bufferListOut: ablPtr,
            bufferListSize: neededSize,
            blockBufferAllocator: nil,
            blockBufferMemoryAllocator: nil,
            flags: kCMSampleBufferFlag_AudioBufferList_Assure16ByteAlignment,
            blockBufferOut: &blockBuffer
        )
        guard status == noErr else { return }

        let buffers = UnsafeMutableAudioBufferListPointer(ablPtr)
        let isFloat = (asbd.mFormatFlags & kAudioFormatFlagIsFloat) != 0
        let isNonInterleaved = (asbd.mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0

        var pcm16 = [Int16](repeating: 0, count: numFrames * 2)

        @inline(__always)
        func floatToInt16(_ v: Float) -> Int16 {
            let clamped = max(-1.0, min(1.0, v))
            let scaled = clamped * 32767.0
            return Int16(max(-32768.0, min(32767.0, scaled)))
        }

        if isFloat && isNonInterleaved {
            if buffers.count >= 2,
               let lData = buffers[0].mData?.assumingMemoryBound(to: Float.self),
               let rData = buffers[1].mData?.assumingMemoryBound(to: Float.self) {
                for i in 0..<numFrames {
                    pcm16[i * 2]     = floatToInt16(lData[i])
                    pcm16[i * 2 + 1] = floatToInt16(rData[i])
                }
            } else if buffers.count == 1,
                      let mData = buffers[0].mData?.assumingMemoryBound(to: Float.self) {
                for i in 0..<numFrames {
                    let s = floatToInt16(mData[i])
                    pcm16[i * 2]     = s
                    pcm16[i * 2 + 1] = s
                }
            }
        } else if isFloat && !isNonInterleaved {
            if let fData = buffers[0].mData?.assumingMemoryBound(to: Float.self) {
                let ch = max(1, Int(asbd.mChannelsPerFrame))
                for i in 0..<numFrames {
                    let l = floatToInt16(fData[i * ch])
                    let r = (ch >= 2) ? floatToInt16(fData[i * ch + 1]) : l
                    pcm16[i * 2]     = l
                    pcm16[i * 2 + 1] = r
                }
            }
        } else {
            // Already Int16 PCM
            if let sData = buffers[0].mData?.assumingMemoryBound(to: Int16.self) {
                let ch = max(1, Int(asbd.mChannelsPerFrame))
                for i in 0..<numFrames {
                    let l = sData[i * ch]
                    let r = (ch >= 2) ? sData[i * ch + 1] : l
                    pcm16[i * 2]     = l
                    pcm16[i * 2 + 1] = r
                }
            }
        }

        let byteData = pcm16.withUnsafeBytes { Data($0) }
        // Split into chunks <= 3840 bytes (20ms @ 48kHz stereo PCM16) for smooth playback
        let chunkSize = 3840
        var offset = 0
        while offset < byteData.count {
            let end = min(byteData.count, offset + chunkSize)
            onPcmChunk(byteData.subdata(in: offset..<end))
            offset = end
        }
    }

    func stream(_ stream: SCStream, didStopWithError error: Error) {
        onError("Audio SCStream stopped: \(error.localizedDescription)")
    }
}
