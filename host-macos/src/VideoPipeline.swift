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
    let is10Bit: Bool
}

final class VideoStreamPipeline: NSObject, SCStreamOutput, SCStreamDelegate, @unchecked Sendable {
    static let supportsHevcMain10: Bool = {
        var session: VTCompressionSession?
        let spec: [CFString: Any] = [
            kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder: kCFBooleanTrue!
        ]
        let st = VTCompressionSessionCreate(
            allocator: kCFAllocatorDefault,
            width: 256,
            height: 256,
            codecType: kCMVideoCodecType_HEVC,
            encoderSpecification: spec as CFDictionary,
            imageBufferAttributes: nil,
            compressedDataAllocator: nil,
            outputCallback: nil,
            refcon: nil,
            compressionSessionOut: &session
        )
        guard st == noErr, let s = session else { return false }
        defer { VTCompressionSessionInvalidate(s) }
        let pSt = VTSessionSetProperty(
            s,
            key: kVTCompressionPropertyKey_ProfileLevel,
            value: kVTProfileLevel_HEVC_Main10_AutoLevel
        )
        return pSt == noErr
    }()

    private let displayID: CGDirectDisplayID
    private let windowID: CGWindowID?
    private let targetFps: Int
    private let targetBitrate: Int
    private let useHevc: Bool
    private var active10Bit: Bool
    private let maxEdge: Int
    private let onFrame: (EncodedVideoFrame) -> Void
    private let onError: (String) -> Void

    private let videoQueue = DispatchQueue(label: "com.k-root.desk2xr.video", qos: .userInteractive)
    private let stateLock = NSLock()

    @inline(__always)
    private func withStateLock<T>(_ body: () -> T) -> T {
        stateLock.lock()
        defer { stateLock.unlock() }
        return body()
    }
    private var scStream: SCStream?
    private var vtSession: VTCompressionSession?
    private var encWidth: Int = 0
    private var encHeight: Int = 0
    private var needKeyframe: Bool = true
    private var isStopped: Bool = false
    private var lastPixelBuffer: CVPixelBuffer?
    private var lastEncodeNs: UInt64 = 0
    private var staticRefreshTimer: DispatchSourceTimer?
    private var displayListenerId: UUID?
    private var lastObservedLogicalSize: CGSize = .zero
    private var lastObservedTargetSize: CGSize = .zero
    private var reconfigInFlight: Bool = false
    private var reconfigPending: Bool = false
    private var currentBitrate: Int
    private var isClientFocused: Bool = true
    private var unfocusedSinceNs: UInt64 = 0
    private var lastUserInputNs: UInt64 = DispatchTime.now().uptimeNanoseconds
    private var appliedBgThrottle: Bool = false
    private let startTimeNs: UInt64 = DispatchTime.now().uptimeNanoseconds

    init(
        displayID: CGDirectDisplayID,
        windowID: CGWindowID? = nil,
        fps: Int,
        bitrate: Int,
        useHevc: Bool,
        use10Bit: Bool = false,
        maxEdge: Int,
        onFrame: @escaping (EncodedVideoFrame) -> Void,
        onError: @escaping (String) -> Void
    ) {
        self.displayID = displayID
        self.windowID = windowID
        self.targetFps = max(15, min(120, fps))
        self.targetBitrate = max(2_000_000, min(120_000_000, bitrate))
        self.currentBitrate = self.targetBitrate
        self.useHevc = useHevc
        self.active10Bit = useHevc && use10Bit && Self.supportsHevcMain10
        self.maxEdge = maxEdge
        self.onFrame = onFrame
        self.onError = onError
        super.init()
    }

    private func computeDisplayCaptureDimensions(scDisplay: SCDisplay) -> (width: Int, height: Int, sourceRect: CGRect, rawTarget: CGSize) {
        let bounds = CGDisplayBounds(scDisplay.displayID)
        let logicalW = bounds.width > 0 ? bounds.width : CGFloat(scDisplay.width)
        let logicalH = bounds.height > 0 ? bounds.height : CGFloat(scDisplay.height)
        let srcRect = CGRect(x: 0, y: 0, width: logicalW, height: logicalH)

        var w: Int
        var h: Int
        if let vt = DisplayManager.shared.virtualTargetResolution(displayID: scDisplay.displayID) {
            w = vt.width
            h = vt.height
        } else {
            let mode = CGDisplayCopyDisplayMode(scDisplay.displayID)
            w = mode?.pixelWidth ?? scDisplay.width
            h = mode?.pixelHeight ?? scDisplay.height
        }
        let rawTarget = CGSize(width: w, height: h)
        if maxEdge >= 512 && max(w, h) > maxEdge {
            let scale = Double(maxEdge) / Double(max(w, h))
            w = Int((Double(w) * scale).rounded())
            h = Int((Double(h) * scale).rounded())
        }
        w = max(64, w & ~1)
        h = max(64, h & ~1)
        return (w, h, srcRect, rawTarget)
    }

    private func makeStreamConfiguration(width: Int, height: Int, sourceRect: CGRect?) -> SCStreamConfiguration {
        let cfg = SCStreamConfiguration()
        cfg.width = width
        cfg.height = height
        if let sr = sourceRect, sr.width > 0, sr.height > 0 {
            cfg.sourceRect = sr
            cfg.destinationRect = CGRect(x: 0, y: 0, width: CGFloat(width), height: CGFloat(height))
        }
        if useHevc && withStateLock({ active10Bit }) {
            cfg.pixelFormat = kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange
            cfg.colorSpaceName = CGColorSpace.itur_709
        } else {
            cfg.pixelFormat = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange
        }
        cfg.minimumFrameInterval = CMTime(value: 1, timescale: CMTimeScale(targetFps))
        cfg.queueDepth = 3
        cfg.showsCursor = true
        cfg.capturesAudio = false
        return cfg
    }

    func start() async throws -> (width: Int, height: Int) {
        let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
        let filter: SCContentFilter
        var w: Int
        var h: Int
        var srcRect: CGRect? = nil

        if let wid = windowID {
            guard let scWin = content.windows.first(where: { $0.windowID == wid }) else {
                throw NSError(domain: "Desk2XR", code: 1, userInfo: [NSLocalizedDescriptionKey: "Window not found"])
            }
            let scale = Int(NSScreen.main?.backingScaleFactor ?? 1.0)
            w = max(128, Int(scWin.frame.width.rounded()) * max(1, scale))
            h = max(128, Int(scWin.frame.height.rounded()) * max(1, scale))
            if maxEdge >= 512 && max(w, h) > maxEdge {
                let s = Double(maxEdge) / Double(max(w, h))
                w = Int((Double(w) * s).rounded())
                h = Int((Double(h) * s).rounded())
            }
            w = max(64, w & ~1)
            h = max(64, h & ~1)
            filter = SCContentFilter(desktopIndependentWindow: scWin)
        } else {
            guard let scDisplay = content.displays.first(where: { $0.displayID == displayID }) ?? content.displays.first else {
                throw NSError(domain: "Desk2XR", code: 1, userInfo: [NSLocalizedDescriptionKey: "Display not found"])
            }
            let dims = computeDisplayCaptureDimensions(scDisplay: scDisplay)
            w = dims.width
            h = dims.height
            srcRect = dims.sourceRect
            withStateLock {
                lastObservedLogicalSize = dims.sourceRect.size
                lastObservedTargetSize = dims.rawTarget
            }
            filter = SCContentFilter(display: scDisplay, excludingWindows: [])
        }

        encWidth = w
        encHeight = h

        try createEncoder(width: w, height: h)
        let cfg = makeStreamConfiguration(width: w, height: h, sourceRect: srcRect)

        let stream = SCStream(filter: filter, configuration: cfg, delegate: self)
        try stream.addStreamOutput(self, type: .screen, sampleHandlerQueue: videoQueue)
        self.scStream = stream
        try await stream.startCapture()

        if windowID == nil {
            let targetDid = self.displayID
            let lid = DisplayManager.shared.addDisplayChangeListener { [weak self] changedDid in
                if changedDid == targetDid {
                    self?.scheduleDisplayReconfigure()
                }
            }
            withStateLock {
                displayListenerId = lid
            }
        }

        let timer = DispatchSource.makeTimerSource(queue: videoQueue)
        timer.schedule(deadline: .now() + 0.25, repeating: 0.25)
        timer.setEventHandler { [weak self] in
            self?.checkDisplayGeometryAndKeepalive()
        }
        setStaticRefreshTimer(timer)
        timer.resume()
        return (w, h)
    }

    private func scheduleDisplayReconfigure() {
        stateLock.lock()
        if isStopped {
            stateLock.unlock()
            return
        }
        if reconfigInFlight {
            reconfigPending = true
            stateLock.unlock()
            return
        }
        reconfigInFlight = true
        reconfigPending = false
        stateLock.unlock()

        Task { [weak self] in
            await self?.runDisplayReconfigureLoop()
        }
    }

    private func runDisplayReconfigureLoop() async {
        while true {
            try? await Task.sleep(nanoseconds: 80_000_000)
            await performSingleDisplayReconfigure()
            let shouldContinue = withStateLock { () -> Bool in
                if reconfigPending && !isStopped {
                    reconfigPending = false
                    return true
                }
                reconfigInFlight = false
                return false
            }
            if !shouldContinue {
                return
            }
        }
    }

    private func performSingleDisplayReconfigure() async {
        let snap = withStateLock { () -> (stopped: Bool, stream: SCStream?, prevW: Int, prevH: Int) in
            if isStopped || windowID != nil {
                return (true, nil, 0, 0)
            }
            return (false, scStream, encWidth, encHeight)
        }
        if snap.stopped { return }
        guard let stream = snap.stream else { return }
        let prevW = snap.prevW
        let prevH = snap.prevH

        do {
            let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
            guard let scDisplay = content.displays.first(where: { $0.displayID == displayID }) else { return }
            let dims = computeDisplayCaptureDimensions(scDisplay: scDisplay)
            let newW = dims.width
            let newH = dims.height

            if newW != prevW || newH != prevH {
                let oldSession = withStateLock { () -> VTCompressionSession? in
                    let old = vtSession
                    vtSession = nil
                    lastPixelBuffer = nil
                    encWidth = newW
                    encHeight = newH
                    needKeyframe = true
                    return old
                }
                if let old = oldSession {
                    VTCompressionSessionInvalidate(old)
                }
                try createEncoder(width: newW, height: newH)
            } else {
                withStateLock {
                    lastPixelBuffer = nil
                    needKeyframe = true
                }
            }

            let newFilter = SCContentFilter(display: scDisplay, excludingWindows: [])
            let newCfg = makeStreamConfiguration(width: newW, height: newH, sourceRect: dims.sourceRect)
            do {
                try await stream.updateContentFilter(newFilter)
                try await stream.updateConfiguration(newCfg)
            } catch {
                try? await stream.stopCapture()
                let replacement = SCStream(filter: newFilter, configuration: newCfg, delegate: self)
                try replacement.addStreamOutput(self, type: .screen, sampleHandlerQueue: videoQueue)
                try await replacement.startCapture()
                let wasStopped = withStateLock { () -> Bool in
                    if !isStopped {
                        scStream = replacement
                        return false
                    }
                    return true
                }
                if wasStopped {
                    try? await replacement.stopCapture()
                }
            }

            withStateLock {
                lastObservedLogicalSize = dims.sourceRect.size
                lastObservedTargetSize = dims.rawTarget
                needKeyframe = true
            }
            HostLogger.shared.info("[video] Reconfigured SCStream display=\(displayID) enc=\(newW)x\(newH) srcPt=\(Int(dims.sourceRect.width))x\(Int(dims.sourceRect.height))")
        } catch {
            HostLogger.shared.warn("[video] Display reconfigure failed: \(error.localizedDescription)")
        }
    }

    func setWindowFocused(_ focused: Bool) {
        let nowNs = DispatchTime.now().uptimeNanoseconds
        let targetBg: Bool? = withStateLock {
            isClientFocused = focused
            if focused {
                unfocusedSinceNs = 0
                lastUserInputNs = nowNs
                if appliedBgThrottle {
                    appliedBgThrottle = false
                    needKeyframe = true
                    return false
                }
            } else if unfocusedSinceNs == 0 {
                unfocusedSinceNs = nowNs
            }
            return nil
        }
        if let bg = targetBg {
            applyBitrateToSession(isBg: bg)
        }
    }

    func noteUserInput() {
        let nowNs = DispatchTime.now().uptimeNanoseconds
        let restoreFg: Bool = withStateLock {
            lastUserInputNs = nowNs
            if appliedBgThrottle {
                appliedBgThrottle = false
                needKeyframe = true
                return true
            }
            return false
        }
        if restoreFg {
            applyBitrateToSession(isBg: false)
        }
    }

    private func evaluateBackgroundThrottle(nowNs: UInt64) -> Bool {
        let transition: Bool? = withStateLock {
            let elapsedUnfocus = (unfocusedSinceNs > 0 && nowNs >= unfocusedSinceNs) ? (nowNs - unfocusedSinceNs) : 0
            let elapsedInput = (nowNs >= lastUserInputNs) ? (nowNs - lastUserInputNs) : 0
            let wantBg = !isClientFocused && unfocusedSinceNs > 0 &&
                elapsedUnfocus >= 1_500_000_000 && elapsedInput >= 3_000_000_000
            if wantBg != appliedBgThrottle {
                appliedBgThrottle = wantBg
                if !wantBg {
                    needKeyframe = true
                }
                return wantBg
            }
            return nil
        }
        if let bg = transition {
            applyBitrateToSession(isBg: bg)
        }
        return withStateLock { appliedBgThrottle }
    }

    private func applyBitrateToSession(isBg: Bool) {
        let snap = withStateLock { () -> (VTCompressionSession?, Int, Int) in
            let effBr = isBg ? min(currentBitrate, 8_000_000) : currentBitrate
            let effFps = isBg ? min(targetFps, 20) : targetFps
            return (vtSession, effBr, effFps)
        }
        guard let s = snap.0 else { return }
        let effBr = snap.1
        let effFps = snap.2
        VTSessionSetProperty(s, key: kVTCompressionPropertyKey_ExpectedFrameRate, value: NSNumber(value: effFps))
        VTSessionSetProperty(s, key: kVTCompressionPropertyKey_AverageBitRate, value: NSNumber(value: effBr))
        let bytesPerSec = max(250_000, effBr / 8)
        let limits: [NSNumber] = [NSNumber(value: bytesPerSec * (isBg ? 1 : 2)), NSNumber(value: 1)]
        VTSessionSetProperty(s, key: kVTCompressionPropertyKey_DataRateLimits, value: limits as CFArray)
    }

    func updateBitrate(_ bps: Int) {
        let clamped = max(1_500_000, min(120_000_000, bps))
        let bg = withStateLock { () -> Bool in
            currentBitrate = clamped
            return appliedBgThrottle
        }
        applyBitrateToSession(isBg: bg)
    }

    private func setStaticRefreshTimer(_ timer: DispatchSourceTimer) {
        stateLock.lock()
        staticRefreshTimer = timer
        stateLock.unlock()
    }

    private func checkDisplayGeometryAndKeepalive() {
        _ = evaluateBackgroundThrottle(nowNs: DispatchTime.now().uptimeNanoseconds)
        if windowID == nil {
            let b = CGDisplayBounds(displayID)
            let vt = DisplayManager.shared.virtualTargetResolution(displayID: displayID)
            let curTarget = vt.map { CGSize(width: $0.width, height: $0.height) } ?? lastObservedTargetSize
            stateLock.lock()
            let stopped = isStopped
            let inFlight = reconfigInFlight
            let geomChanged = !stopped && !inFlight && b.width > 0 && b.height > 0 &&
                (b.size != lastObservedLogicalSize || (vt != nil && curTarget != lastObservedTargetSize))
            stateLock.unlock()
            if geomChanged {
                scheduleDisplayReconfigure()
                return
            }
        }
        encodeStaticKeepaliveIfIdle()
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
        let lid = displayListenerId
        displayListenerId = nil
        lastPixelBuffer = nil
        let stream = scStream
        scStream = nil
        let session = vtSession
        vtSession = nil
        stateLock.unlock()

        if let lid = lid {
            DisplayManager.shared.removeDisplayChangeListener(lid)
        }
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

        stateLock.lock()
        let activeBitrate = currentBitrate
        stateLock.unlock()
        VTSessionSetProperty(session, key: kVTCompressionPropertyKey_RealTime, value: kCFBooleanTrue)
        VTSessionSetProperty(session, key: kVTCompressionPropertyKey_AllowFrameReordering, value: kCFBooleanFalse)
        VTSessionSetProperty(session, key: kVTCompressionPropertyKey_ExpectedFrameRate, value: targetFps as CFNumber)
        VTSessionSetProperty(session, key: kVTCompressionPropertyKey_MaxKeyFrameInterval, value: (targetFps * 2) as CFNumber)
        VTSessionSetProperty(session, key: kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration, value: 2.0 as CFNumber)
        VTSessionSetProperty(session, key: kVTCompressionPropertyKey_AverageBitRate, value: activeBitrate as CFNumber)

        let bytesPerSec = max(250_000, activeBitrate / 8)
        let limits: [NSNumber] = [NSNumber(value: bytesPerSec * 2), NSNumber(value: 1)]
        VTSessionSetProperty(session, key: kVTCompressionPropertyKey_DataRateLimits, value: limits as CFArray)

        if useHevc {
            let want10 = withStateLock { active10Bit }
            if want10 {
                let pSt = VTSessionSetProperty(session, key: kVTCompressionPropertyKey_ProfileLevel, value: kVTProfileLevel_HEVC_Main10_AutoLevel)
                if pSt == noErr {
                    VTSessionSetProperty(session, key: kVTCompressionPropertyKey_ColorPrimaries, value: kCVImageBufferColorPrimaries_ITU_R_709_2)
                    VTSessionSetProperty(session, key: kVTCompressionPropertyKey_TransferFunction, value: kCVImageBufferTransferFunction_ITU_R_709_2)
                    VTSessionSetProperty(session, key: kVTCompressionPropertyKey_YCbCrMatrix, value: kCVImageBufferYCbCrMatrix_ITU_R_709_2)
                } else {
                    HostLogger.shared.warn("[video] HEVC Main10 unavailable (status=\(pSt)); falling back to HEVC 8-bit")
                    withStateLock { active10Bit = false }
                    VTSessionSetProperty(session, key: kVTCompressionPropertyKey_ProfileLevel, value: kVTProfileLevel_HEVC_Main_AutoLevel)
                }
            } else {
                VTSessionSetProperty(session, key: kVTCompressionPropertyKey_ProfileLevel, value: kVTProfileLevel_HEVC_Main_AutoLevel)
            }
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
        let pbW = CVPixelBufferGetWidth(imageBuffer)
        let pbH = CVPixelBufferGetHeight(imageBuffer)

        let nowNs = DispatchTime.now().uptimeNanoseconds
        let bgThrottled = evaluateBackgroundThrottle(nowNs: nowNs)

        stateLock.lock()
        if isStopped {
            stateLock.unlock()
            return
        }
        if pbW != encWidth || pbH != encHeight {
            stateLock.unlock()
            return
        }
        lastPixelBuffer = imageBuffer
        if bgThrottled && !needKeyframe && (nowNs &- lastEncodeNs) < 48_000_000 {
            stateLock.unlock()
            return
        }
        lastEncodeNs = nowNs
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
        let is10 = withStateLock { active10Bit }
        onFrame(EncodedVideoFrame(
            data: annexB,
            width: w,
            height: h,
            ptsUs: ptsUs,
            isKeyframe: isKey,
            isHevc: useHevc,
            is10Bit: is10
        ))
    }
}
