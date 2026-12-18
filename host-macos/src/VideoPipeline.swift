import Foundation
import AppKit
import CoreGraphics
import CoreMedia
import CoreVideo
import VideoToolbox
import ScreenCaptureKit

struct EncodedVideoFrame {
    let data: Data
    let width: Int
    let height: Int
    let ptsUs: UInt64
    let isKeyframe: Bool
    let isHevc: Bool
}

final class VideoStreamPipeline: NSObject, SCStreamOutput, SCStreamDelegate, @unchecked Sendable {
    private let displayID: CGDirectDisplayID
    private let windowID: CGWindowID?
    private let targetFps: Int
    private let targetBitrate: Int
    private let useHevc: Bool
    private let maxEdge: Int
    private let onFrame: (EncodedVideoFrame) -> Void
    private let onError: (String) -> Void

    private let videoQueue = DispatchQueue(label: "com.k-root.desk2xr.video", qos: .userInteractive)
    private let stateLock = NSLock()
    private var scStream: SCStream?
    private var vtSession: VTCompressionSession?
    private var encWidth: Int = 0
    private var encHeight: Int = 0
    private var needKeyframe: Bool = true
    private var isStopped: Bool = false
    private var lastPixelBuffer: CVPixelBuffer?
    private var lastEncodeNs: UInt64 = 0
    private var staticRefreshTimer: DispatchSourceTimer?
    private let startTimeNs: UInt64 = DispatchTime.now().uptimeNanoseconds

    init(
        displayID: CGDirectDisplayID,
        windowID: CGWindowID? = nil,
        fps: Int,
        bitrate: Int,
        useHevc: Bool,
        maxEdge: Int,
        onFrame: @escaping (EncodedVideoFrame) -> Void,
        onError: @escaping (String) -> Void
    ) {
        self.displayID = displayID
        self.windowID = windowID
        self.targetFps = max(15, min(120, fps))
        self.targetBitrate = max(2_000_000, min(120_000_000, bitrate))
        self.useHevc = useHevc
        self.maxEdge = maxEdge
        self.onFrame = onFrame
        self.onError = onError
        super.init()
    }

    func start() async throws -> (width: Int, height: Int) {
        let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
        let filter: SCContentFilter
        var w: Int
        var h: Int

        if let wid = windowID {
            guard let scWin = content.windows.first(where: { $0.windowID == wid }) else {
                throw NSError(domain: "Desk2XR", code: 1, userInfo: [NSLocalizedDescriptionKey: "Window not found"])
            }
            let scale = Int(NSScreen.main?.backingScaleFactor ?? 1.0)
            w = max(128, Int(scWin.frame.width.rounded()) * max(1, scale))
            h = max(128, Int(scWin.frame.height.rounded()) * max(1, scale))
            filter = SCContentFilter(desktopIndependentWindow: scWin)
        } else {
            guard let scDisplay = content.displays.first(where: { $0.displayID == displayID }) ?? content.displays.first else {
                throw NSError(domain: "Desk2XR", code: 1, userInfo: [NSLocalizedDescriptionKey: "Display not found"])
            }
            let mode = CGDisplayCopyDisplayMode(scDisplay.displayID)
            w = mode?.pixelWidth ?? scDisplay.width
            h = mode?.pixelHeight ?? scDisplay.height
            filter = SCContentFilter(display: scDisplay, excludingWindows: [])
        }

        if maxEdge >= 512 && max(w, h) > maxEdge {
            let scale = Double(maxEdge) / Double(max(w, h))
            w = Int((Double(w) * scale).rounded())
            h = Int((Double(h) * scale).rounded())
        }
        w = max(64, w & ~1)
        h = max(64, h & ~1)
        encWidth = w
        encHeight = h

        try createEncoder(width: w, height: h)
        let cfg = SCStreamConfiguration()
        cfg.width = w
        cfg.height = h
        cfg.pixelFormat = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange
        cfg.minimumFrameInterval = CMTime(value: 1, timescale: CMTimeScale(targetFps))
        cfg.queueDepth = 3
        cfg.showsCursor = true
        cfg.capturesAudio = false

        let stream = SCStream(filter: filter, configuration: cfg, delegate: self)
        try stream.addStreamOutput(self, type: .screen, sampleHandlerQueue: videoQueue)
        self.scStream = stream
        try await stream.startCapture()
        let timer = DispatchSource.makeTimerSource(queue: videoQueue)
        timer.schedule(deadline: .now() + 0.5, repeating: 0.5)
        timer.setEventHandler { [weak self] in
            self?.encodeStaticKeepaliveIfIdle()
        }
        setStaticRefreshTimer(timer)
        timer.resume()
        return (w, h)
    }

    func updateBitrate(_ bps: Int) {
        let clamped = max(1_500_000, min(120_000_000, bps))
        stateLock.lock()
        let session = vtSession
        stateLock.unlock()
        if let s = session {
            VTSessionSetProperty(s, key: kVTCompressionPropertyKey_AverageBitRate, value: NSNumber(value: clamped))
            let bytesPerSec = max(250_000, clamped / 8)
            let limits: [NSNumber] = [NSNumber(value: bytesPerSec), NSNumber(value: 1)]
            VTSessionSetProperty(s, key: kVTCompressionPropertyKey_DataRateLimits, value: limits as CFArray)
        }
    }

    private func setStaticRefreshTimer(_ timer: DispatchSourceTimer) {
        stateLock.lock()
        staticRefreshTimer = timer
        stateLock.unlock()
    }

    private func encodeStaticKeepaliveIfIdle() {
        let nowNs = DispatchTime.now().uptimeNanoseconds
        stateLock.lock()
        let stopped = isStopped
        let pb = lastPixelBuffer
        let session = vtSession
        let elapsedMs = (nowNs &- lastEncodeNs) / 1_000_000
        let forceKey = needKeyframe
        if forceKey { needKeyframe = false }
        if !stopped && pb != nil && session != nil && elapsedMs >= 450 {
            lastEncodeNs = nowNs
        } else {
            stateLock.unlock()
            return
        }
        stateLock.unlock()

        guard let pixelBuf = pb, let vt = session else { return }
        let pts = CMTime(value: Int64(nowNs / 1000), timescale: 1_000_000)
        var frameProps: CFDictionary? = nil
        if forceKey {
            frameProps = [kVTEncodeFrameOptionKey_ForceKeyFrame: true] as CFDictionary
        }
        VTCompressionSessionEncodeFrame(vt, imageBuffer: pixelBuf, presentationTimeStamp: pts, duration: .invalid, frameProperties: frameProps, sourceFrameRefcon: nil, infoFlagsOut: nil)
    }

    func forceKeyframe() {
        stateLock.lock()
        needKeyframe = true
        stateLock.unlock()
    }

    func stop() {
        stateLock.lock()
        if isStopped {
            stateLock.unlock()
            return
        }
        isStopped = true
        let timer = staticRefreshTimer
        staticRefreshTimer = nil
        lastPixelBuffer = nil
        let stream = scStream
        scStream = nil
        let session = vtSession
        vtSession = nil
        stateLock.unlock()

        timer?.cancel()
        if let stream = stream {
            Task { try? await stream.stopCapture() }
        }
        if let session = session {
            VTCompressionSessionCompleteFrames(session, untilPresentationTimeStamp: .invalid)
            VTCompressionSessionInvalidate(session)
        }
    }

    private func createEncoder(width: Int, height: Int) throws {
        let codecType: CMVideoCodecType = useHevc ? kCMVideoCodecType_HEVC : kCMVideoCodecType_H264
        let encoderSpec: [CFString: Any] = [
            kVTVideoEncoderSpecification_EnableHardwareAcceleratedVideoEncoder: kCFBooleanTrue!
        ]
        var sessionOut: VTCompressionSession?
        let refcon = Unmanaged.passUnretained(self).toOpaque()
        let status = VTCompressionSessionCreate(
            allocator: kCFAllocatorDefault,
            width: Int32(width),
            height: Int32(height),
            codecType: codecType,
            encoderSpecification: encoderSpec as CFDictionary,
            imageBufferAttributes: nil,
            compressedDataAllocator: nil,
            outputCallback: Self.vtOutputCallback,
            refcon: refcon,
            compressionSessionOut: &sessionOut
        )
        guard status == noErr, let session = sessionOut else {
            throw NSError(domain: "Desk2XR", code: Int(status), userInfo: [NSLocalizedDescriptionKey: "VTCompressionSessionCreate failed (\(status))"])
        }

        VTSessionSetProperty(session, key: kVTCompressionPropertyKey_RealTime, value: kCFBooleanTrue)
        VTSessionSetProperty(session, key: kVTCompressionPropertyKey_AllowFrameReordering, value: kCFBooleanFalse)
        VTSessionSetProperty(session, key: kVTCompressionPropertyKey_ExpectedFrameRate, value: targetFps as CFNumber)
        VTSessionSetProperty(session, key: kVTCompressionPropertyKey_MaxKeyFrameInterval, value: (targetFps * 2) as CFNumber)
        VTSessionSetProperty(session, key: kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration, value: 2.0 as CFNumber)
        VTSessionSetProperty(session, key: kVTCompressionPropertyKey_AverageBitRate, value: targetBitrate as CFNumber)

        let bytesPerSec = max(250_000, targetBitrate / 8)
        let limits: [NSNumber] = [NSNumber(value: bytesPerSec * 2), NSNumber(value: 1)]
        VTSessionSetProperty(session, key: kVTCompressionPropertyKey_DataRateLimits, value: limits as CFArray)

        if useHevc {
            VTSessionSetProperty(session, key: kVTCompressionPropertyKey_ProfileLevel, value: kVTProfileLevel_HEVC_Main_AutoLevel)
        } else {
            VTSessionSetProperty(session, key: kVTCompressionPropertyKey_ProfileLevel, value: kVTProfileLevel_H264_High_AutoLevel)
        }

        VTCompressionSessionPrepareToEncodeFrames(session)
        stateLock.lock()
        vtSession = session
        stateLock.unlock()
    }

    func stream(_ stream: SCStream, didOutputSampleBuffer sampleBuffer: CMSampleBuffer, of type: SCStreamOutputType) {
        guard type == .screen else { return }
        guard sampleBuffer.isValid, let imageBuffer = CMSampleBufferGetImageBuffer(sampleBuffer) else { return }
        stateLock.lock()
        lastPixelBuffer = imageBuffer
        lastEncodeNs = DispatchTime.now().uptimeNanoseconds
        stateLock.unlock()

        stateLock.lock()
        if isStopped {
            stateLock.unlock()
            return
        }
        guard let session = vtSession else {
            stateLock.unlock()
            return
        }
        let forceKey = needKeyframe
        needKeyframe = false
        stateLock.unlock()

        let pts = CMSampleBufferGetPresentationTimeStamp(sampleBuffer)
        let dur = CMSampleBufferGetDuration(sampleBuffer)
        var frameProps: CFDictionary?
        if forceKey {
            let dict: [CFString: Any] = [kVTEncodeFrameOptionKey_ForceKeyFrame: kCFBooleanTrue!]
            frameProps = dict as CFDictionary
        }
        VTCompressionSessionEncodeFrame(
            session,
            imageBuffer: imageBuffer,
            presentationTimeStamp: pts,
            duration: dur,
            frameProperties: frameProps,
            sourceFrameRefcon: nil,
            infoFlagsOut: nil
        )
    }

    func stream(_ stream: SCStream, didStopWithError error: Error) {
        onError("SCStream stopped: \(error.localizedDescription)")
    }

    private static let vtOutputCallback: VTCompressionOutputCallback = { refcon, _, status, _, sampleBuffer in
        guard status == noErr, let refcon = refcon, let sb = sampleBuffer else { return }
        let pipeline = Unmanaged<VideoStreamPipeline>.fromOpaque(refcon).takeUnretainedValue()
        pipeline.handleEncodedSample(sb)
    }

    private func handleEncodedSample(_ sampleBuffer: CMSampleBuffer) {
        stateLock.lock()
        let stopped = isStopped
        let w = encWidth
        let h = encHeight
        stateLock.unlock()
        if stopped { return }

        var isKey = false
        if let attachments = CMSampleBufferGetSampleAttachmentsArray(sampleBuffer, createIfNecessary: false) as? [[CFString: Any]],
           let first = attachments.first {
            let notSync = (first[kCMSampleAttachmentKey_NotSync] as? Bool) ?? false
            isKey = !notSync
        }

        guard let dataBuffer = CMSampleBufferGetDataBuffer(sampleBuffer) else { return }
        var totalLen: Int = 0
        var rawPtr: UnsafeMutablePointer<CChar>?
        guard CMBlockBufferGetDataPointer(dataBuffer, atOffset: 0, lengthAtOffsetOut: nil, totalLengthOut: &totalLen, dataPointerOut: &rawPtr) == kCMBlockBufferNoErr,
              let ptr = rawPtr, totalLen > 0 else { return }

        var annexB = Data(capacity: totalLen + 128)
        let startCode: [UInt8] = [0x00, 0x00, 0x00, 0x01]

        if isKey, let fmtDesc = CMSampleBufferGetFormatDescription(sampleBuffer) {
            if useHevc {
                var paramCount: Int = 0
                CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(fmtDesc, parameterSetIndex: 0, parameterSetPointerOut: nil, parameterSetSizeOut: nil, parameterSetCountOut: &paramCount, nalUnitHeaderLengthOut: nil)
                for idx in 0..<paramCount {
                    var psPtr: UnsafePointer<UInt8>?
                    var psSize: Int = 0
                    if CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(fmtDesc, parameterSetIndex: idx, parameterSetPointerOut: &psPtr, parameterSetSizeOut: &psSize, parameterSetCountOut: nil, nalUnitHeaderLengthOut: nil) == noErr,
                       let p = psPtr, psSize > 0 {
                        annexB.append(contentsOf: startCode)
                        annexB.append(p, count: psSize)
                    }
                }
            } else {
                var paramCount: Int = 0
                CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fmtDesc, parameterSetIndex: 0, parameterSetPointerOut: nil, parameterSetSizeOut: nil, parameterSetCountOut: &paramCount, nalUnitHeaderLengthOut: nil)
                for idx in 0..<paramCount {
                    var psPtr: UnsafePointer<UInt8>?
                    var psSize: Int = 0
                    if CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fmtDesc, parameterSetIndex: idx, parameterSetPointerOut: &psPtr, parameterSetSizeOut: &psSize, parameterSetCountOut: nil, nalUnitHeaderLengthOut: nil) == noErr,
                       let p = psPtr, psSize > 0 {
                        annexB.append(contentsOf: startCode)
                        annexB.append(p, count: psSize)
                    }
                }
            }
        }

        let u8Ptr = UnsafeRawPointer(ptr).assumingMemoryBound(to: UInt8.self)
        var offset = 0
        while offset + 4 <= totalLen {
            let nalLen = (Int(u8Ptr[offset]) << 24) |
                         (Int(u8Ptr[offset + 1]) << 16) |
                         (Int(u8Ptr[offset + 2]) << 8) |
                         Int(u8Ptr[offset + 3])
            offset += 4
            if nalLen <= 0 || offset + nalLen > totalLen { break }
            annexB.append(contentsOf: startCode)
            annexB.append(u8Ptr.advanced(by: offset), count: nalLen)
            offset += nalLen
        }

        guard !annexB.isEmpty else { return }
        let ptsUs = (DispatchTime.now().uptimeNanoseconds - startTimeNs) / 1000
        onFrame(EncodedVideoFrame(
            data: annexB,
            width: w,
            height: h,
            ptsUs: ptsUs,
            isKeyframe: isKey,
            isHevc: useHevc
        ))
    }
}
