import AppKit
import AudioToolbox
import AVFoundation
import CoreImage
import CoreMedia
import CoreVideo
import Darwin
import Foundation
import ImageIO
import UniformTypeIdentifiers
import VideoToolbox

// macOS reverse-streaming hub (AURA View -> PC).
// Reuses shared C++20 ClockMapper / AudioMixerCore / MpegTsMuxer via D2XMediaCoreBridge.
// Provides AppKit preview, 3-ch VU mixer, crash-resilient 2-track fMP4 (AVAssetWriter),
// and strict loopback HTTP API on 127.0.0.1:49164..49170 (no CMIOExtension virtual camera).
final class XrMediaHubMac: @unchecked Sendable {
    static let shared = XrMediaHubMac()

    private static let kdv1Magic: UInt32 = 0x4B445631
    private static let kdvFlagKeyframe: UInt16 = 0x0001
    private static let kdvFlagStop: UInt16 = 0x0010
    private static let kdvFlagAudioPcm: UInt16 = 0x0400
    private static let kdvFlagLangUtf8: UInt16 = 0x0800

    private let mediaCore = D2XMediaCoreBridge()
    private let previewWindow = XrViewWindowController()
    private let ciContext = CIContext(options: [.useSoftwareRenderer: false])

    private let stateLock = NSLock()
    private var mediaPort: UInt16 = 0
    private var listenFd: Int32 = -1
    private var httpRunning = false

    private var streamActive = false
    private var recordingActive = false
    private var pcMonitorEnabled = false
    private var measuredFps: UInt32 = 0
    private var genSeq: UInt32 = 0
    private var width: Int = 0
    private var height: Int = 0
    private var uiLang: String = HostI18n.isJapanese ? "ja" : "en"
    private var lastSavedPath: String = ""
    private var spsData = Data()
    private var ppsData = Data()
    private var activeStopFlag = false
    private var activePushFd: Int32 = -1
    private let pushSendLock = NSLock()
    private var pendingIdrRequest = false
    private var lastStatLine = ""
    private var peerHasStat = false

    // Latest decoded preview frame (for /frame.jpg and /mjpeg)
    private let frameLock = NSLock()
    private var latestPixelBuffer: CVPixelBuffer?
    private var latestFrameSeq: UInt64 = 0
    private let frameCond = NSCondition()
    private var snapshotLeaseUntilUs: Int64 = 0

    // Subscribers
    private let subsLock = NSLock()
    private var tsSubscribers: [UUID: TsClient] = [:]
    private var wavSubscribers: [UUID: WavClient] = [:]
    private var mjpegClientCount: Int = 0

    // 20ms mixer pump timer
    private var mixerTimer: DispatchSourceTimer?
    private var pcLoopbackPipe: AudioStreamPipeline?
    private var pcMonitorQueue: AudioQueueRef?
    private var monitorBuffers: [AudioQueueBufferRef] = []
    private let monitorLock = NSLock()
    private var monitorRing = Data()

    // AAC-LC encoder for MPEG-TS
    private var aacConverter: AudioConverterRef?
    private var aacPendingPcm = Data()
    private let aacLock = NSLock()

    // AVAssetWriter crash-resilient fMP4 recorder
    private let recLock = NSLock()
    private var assetWriter: AVAssetWriter?
    private var videoInput: AVAssetWriterInput?
    private var audioInput: AVAssetWriterInput?
    private var recStarted = false
    private var recFirstPtsUs: Int64 = 0
    private var recHasFirstPts = false
    private var recVideoFmtDesc: CMVideoFormatDescription?
    private var recLastAudioPts: CMTime = .zero
    private var recFrameCount: Int = 0
    private var recSampleRate: Double = 48000.0

    // VTDecompressionSession
    private var vtSession: VTDecompressionSession?
    private var vtFmtDesc: CMVideoFormatDescription?

    private final class TsClient: @unchecked Sendable {
        let fd: Int32
        let muxer = D2XMpegTsMuxerBridge()
        let sendLock = NSLock()
        var dead = false
        var waitingForIdr = true
        init(fd: Int32) { self.fd = fd }
    }

    private final class WavClient: @unchecked Sendable {
        let fd: Int32
        let rate: UInt32
        let sendLock = NSLock()
        var dead = false
        init(fd: Int32, rate: UInt32) {
            self.fd = fd
            self.rate = rate
        }
    }

    private init() {
        previewWindow.onToggleRecord = { [weak self] in
            self?.toggleRecording()
        }
        previewWindow.onOpenFolder = {
            let dir = Self.recordingsDirectory()
            try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
            NSWorkspace.shared.open(dir)
        }
        previewWindow.onMixerChanged = { [weak self] ch, pct, muted in
            guard let self = self else { return }
            self.mediaCore.setChannelVolume(Int32(ch), percent: Int32(pct))
            self.mediaCore.setChannelMuted(Int32(ch), muted: muted)
            self.updatePcLoopbackNeeded()
        }
        previewWindow.onPcMonitorChanged = { [weak self] enabled in
            self?.setPcMonitorEnabled(enabled)
        }
        previewWindow.onAvOffsetChanged = { [weak self] ms in
            self?.mediaCore.setAvOffsetMs(Int32(ms))
        }
        previewWindow.onHidePreview = {
            // Preview hidden cleanly; stream continues in background.
        }
        previewWindow.onQuerySnapshot = { [weak self] in
            guard let self = self else { return .init() }
            self.stateLock.lock()
            let rec = self.recordingActive
            let mon = self.pcMonitorEnabled
            let lang = self.uiLang
            self.stateLock.unlock()
            return XrViewWindowController.XrMixerUiSnapshot(
                vol: [
                    Int(self.mediaCore.channelVolume(0)),
                    Int(self.mediaCore.channelVolume(1)),
                    Int(self.mediaCore.channelVolume(2)),
                ],
                muted: [
                    self.mediaCore.channelMuted(0),
                    self.mediaCore.channelMuted(1),
                    self.mediaCore.channelMuted(2),
                ],
                meter: [
                    self.mediaCore.channelMeter(0),
                    self.mediaCore.channelMeter(1),
                    self.mediaCore.channelMeter(2),
                ],
                peak: [
                    self.mediaCore.channelPeakHold(0),
                    self.mediaCore.channelPeakHold(1),
                    self.mediaCore.channelPeakHold(2),
                ],
                active: [
                    self.mediaCore.channelActive(0),
                    self.mediaCore.channelActive(1),
                    self.mediaCore.channelActive(2),
                ],
                masterMeter: self.mediaCore.masterMeter(),
                masterPeak: self.mediaCore.masterPeakHold(),
                avOffsetMs: Int(self.mediaCore.avOffsetMs()),
                pcMonitor: mon,
                recording: rec,
                uiLang: lang
            )
        }
    }

    var boundPort: UInt16 {
        stateLock.lock()
        defer { stateLock.unlock() }
        return mediaPort
    }

    static func recordingsDirectory() -> URL {
        return FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Movies/Desk2XR", isDirectory: true)
    }

    static func makeDefaultRecordingURL() -> URL {
        let fmt = DateFormatter()
        fmt.dateFormat = "yyyyMMdd_HHmmss"
        let ts = fmt.string(from: Date())
        return recordingsDirectory().appendingPathComponent("Desk2XR_AURA_\(ts).mp4")
    }

    func startMediaHttpServer(preferredPort: UInt16 = 49164, allowFallback: Bool = true) -> Bool {
        stateLock.lock()
        if httpRunning {
            stateLock.unlock()
            return true
        }
        stateLock.unlock()

        signal(SIGPIPE, SIG_IGN)
        let candidates: [UInt16] = allowFallback
            ? [preferredPort] + (UInt16(49164)...UInt16(49170)).filter { $0 != preferredPort }
            : [preferredPort]

        var boundFd: Int32 = -1
        var boundPort: UInt16 = 0
        for p in candidates {
            let fd = Darwin.socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)
            guard fd >= 0 else { continue }
            var yes: Int32 = 1
            setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, socklen_t(MemoryLayout<Int32>.size))
            var addr = sockaddr_in()
            addr.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
            addr.sin_family = sa_family_t(AF_INET)
            addr.sin_addr.s_addr = inet_addr("127.0.0.1")
            addr.sin_port = p.bigEndian
            let rc = withUnsafePointer(to: &addr) {
                $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                    Darwin.bind(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
                }
            }
            if rc == 0 && Darwin.listen(fd, 16) == 0 {
                boundFd = fd
                if p == 0 {
                    var actual = sockaddr_in()
                    var alen = socklen_t(MemoryLayout<sockaddr_in>.size)
                    _ = withUnsafeMutablePointer(to: &actual) { ptr in
                        ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                            Darwin.getsockname(fd, $0, &alen)
                        }
                    }
                    boundPort = UInt16(bigEndian: actual.sin_port)
                } else {
                    boundPort = p
                }
                break
            }
            Darwin.close(fd)
        }
        guard boundFd >= 0 else {
            HostLogger.shared.warn("[xr_hub] Failed to bind loopback media hub port \(preferredPort)")
            return false
        }

        stateLock.lock()
        listenFd = boundFd
        mediaPort = boundPort
        httpRunning = true
        stateLock.unlock()

        startMixerTimer()
        HostLogger.shared.info("[xr_hub] Loopback media hub listening on http://127.0.0.1:\(boundPort)")

        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            self?.acceptLoop(listenFd: boundFd)
        }
        return true
    }

    func stopMediaHttpServer() {
        stopActiveStream()
        stopMixerTimer()
        stopPcLoopback()
        stopPcMonitorOutput()
        stopAacEncoder()

        stateLock.lock()
        httpRunning = false
        let lfd = listenFd
        listenFd = -1
        mediaPort = 0
        stateLock.unlock()

        if lfd >= 0 {
            Darwin.close(lfd)
        }
        previewWindow.hide()
    }

    func stopActiveStream() {
        stateLock.lock()
        activeStopFlag = true
        let fd = activePushFd
        stateLock.unlock()
        if fd >= 0 {
            sendControlLine("STOP\n", fd: fd)
            Darwin.shutdown(fd, SHUT_RDWR)
        }
        stopRecording()
    }

    func pushLegacyMicPcm16(_ data: Data) {
        guard !data.isEmpty else { return }
        let frames = data.count / 2
        if frames > 0 {
            mediaCore.pushLegacyMicMono(data, frames: UInt(frames), hostUs: D2XMediaCoreBridge.steadyNowUs())
        }
    }

    private func acceptLoop(listenFd: Int32) {
        while true {
            var caddr = sockaddr_in()
            var clen = socklen_t(MemoryLayout<sockaddr_in>.size)
            let cfd = withUnsafeMutablePointer(to: &caddr) { ptr in
                ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                    Darwin.accept(listenFd, $0, &clen)
                }
            }
            if cfd < 0 {
                stateLock.lock()
                let alive = httpRunning
                stateLock.unlock()
                if !alive { break }
                continue
            }
            var yes: Int32 = 1
            setsockopt(cfd, SOL_SOCKET, SO_NOSIGPIPE, &yes, socklen_t(MemoryLayout<Int32>.size))
            setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &yes, socklen_t(MemoryLayout<Int32>.size))
            DispatchQueue.global(qos: .userInitiated).async { [weak self] in
                self?.handleMediaClient(fd: cfd)
            }
        }
    }

    static func verifyRequestSecurity(headers: [String: String], boundPort: UInt16) -> (Bool, Int, String) {
        let host = (headers["host"] ?? "").trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        let allowedHosts: Set<String> = [
            "127.0.0.1:\(boundPort)",
            "localhost:\(boundPort)",
            "[::1]:\(boundPort)",
            "127.0.0.1",
            "localhost",
        ]
        if host.isEmpty || !allowedHosts.contains(host) {
            return (false, 421, "Misdirected Request")
        }
        if let origin = headers["origin"], !origin.trimmingCharacters(in: .whitespaces).isEmpty {
            return (false, 403, "Forbidden")
        }
        if let sfs = headers["sec-fetch-site"]?.lowercased(), !sfs.isEmpty, sfs != "none" {
            return (false, 403, "Forbidden")
        }
        return (true, 200, "OK")
    }

    private func handleMediaClient(fd: Int32) {
        defer { Darwin.close(fd) }
        guard let (method, target, headers, bodyData) = readHttpRequest(fd: fd) else { return }

        let (secOk, secCode, secReason) = Self.verifyRequestSecurity(headers: headers, boundPort: boundPort)
        if !secOk {
            sendJson(fd: fd, status: secCode, reason: secReason, json: "{\"ok\":false,\"error\":\"\(secReason.lowercased().replacingOccurrences(of: " ", with: "_"))\"}")
            return
        }

        let path = target.split(separator: "?", maxSplits: 1).first.map(String.init) ?? target

        if method == "GET" && path == "/api/xr_view/status" {
            sendJson(fd: fd, status: 200, reason: "OK", json: buildStatusJson())
            return
        }

        if (method == "POST" && path == "/api/xr_view/mixer") {
            let ct = (headers["content-type"] ?? "").lowercased()
            guard ct.contains("application/json") else {
                sendJson(fd: fd, status: 415, reason: "Unsupported Media Type", json: "{\"ok\":false,\"error\":\"json_content_type_required\"}")
                return
            }
            handleMixerPost(fd: fd, body: bodyData)
            return
        }

        if method == "GET" && path == "/api/xr_view/frame.jpg" {
            let maxEdge = max(256, min(1920, Int(queryVal(target, "max_edge")) ?? 1280))
            let quality = max(30, min(95, Int(queryVal(target, "quality")) ?? Int(queryVal(target, "q")) ?? 80))
            acquireSnapshotLease()
            guard let jpeg = captureLatestJpeg(maxEdge: maxEdge, quality: quality, waitMs: 800) else {
                let hdr = "HTTP/1.1 204 No Content\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n"
                _ = sendAll(fd: fd, data: Data(hdr.utf8))
                return
            }
            let hdr = "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: \(jpeg.count)\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n"
            _ = sendAll(fd: fd, data: Data(hdr.utf8))
            _ = sendAll(fd: fd, data: jpeg)
            return
        }

        if method == "GET" && path == "/api/xr_view/mjpeg" {
            let maxEdge = max(256, min(1920, Int(queryVal(target, "max_edge")) ?? 1280))
            let quality = max(30, min(95, Int(queryVal(target, "quality")) ?? Int(queryVal(target, "q")) ?? 75))
            let hdr = "HTTP/1.1 200 OK\r\nContent-Type: multipart/x-mixed-replace; boundary=desk2xr\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n"
            guard sendAll(fd: fd, data: Data(hdr.utf8)) else { return }
            subsLock.lock(); mjpegClientCount += 1; subsLock.unlock()
            defer { subsLock.lock(); mjpegClientCount = max(0, mjpegClientCount - 1); subsLock.unlock() }
            var lastSeq: UInt64 = 0
            while true {
                frameCond.lock()
                if latestFrameSeq == lastSeq {
                    _ = frameCond.wait(until: Date().addingTimeInterval(0.5))
                }
                let seq = latestFrameSeq
                frameCond.unlock()
                if seq == lastSeq {
                    if !isStreamActive() { break }
                    continue
                }
                lastSeq = seq
                if let jpeg = captureLatestJpeg(maxEdge: maxEdge, quality: quality, waitMs: 0) {
                    let part = "--desk2xr\r\nContent-Type: image/jpeg\r\nContent-Length: \(jpeg.count)\r\n\r\n"
                    if !sendAll(fd: fd, data: Data(part.utf8)) || !sendAll(fd: fd, data: jpeg) || !sendAll(fd: fd, data: Data("\r\n".utf8)) {
                        break
                    }
                }
            }
            return
        }

        if method == "GET" && path == "/api/xr_view/audio.wav" {
            let reqRate = Int(queryVal(target, "rate")) ?? 48000
            let rate: UInt32 = (reqRate == 16000) ? 16000 : 48000
            let ch: UInt16 = (rate == 16000) ? 1 : 2
            let wavHdr = D2XMediaCoreBridge.buildStreamingWavHeader(withSampleRate: rate, channels: ch)
            let hdr = "HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n"
            guard sendAll(fd: fd, data: Data(hdr.utf8)), sendAll(fd: fd, data: wavHdr) else { return }

            let id = UUID()
            let client = WavClient(fd: fd, rate: rate)
            subsLock.lock()
            wavSubscribers[id] = client
            subsLock.unlock()
            defer {
                subsLock.lock()
                wavSubscribers.removeValue(forKey: id)
                subsLock.unlock()
            }
            var pollFd = pollfd(fd: fd, events: Int16(POLLIN), revents: 0)
            while !client.dead {
                let rc = Darwin.poll(&pollFd, 1, 100)
                if rc > 0 {
                    var b: UInt8 = 0
                    let r = Darwin.recv(fd, &b, 1, MSG_PEEK)
                    if r <= 0 { break }
                }
            }
            return
        }

        if method == "GET" && path == "/api/xr_view/stream.ts" {
            let hdr = "HTTP/1.1 200 OK\r\nContent-Type: video/mp2t\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n"
            guard sendAll(fd: fd, data: Data(hdr.utf8)) else { return }
            let id = UUID()
            let client = TsClient(fd: fd)
            subsLock.lock()
            tsSubscribers[id] = client
            subsLock.unlock()
            requestIdrFromActivePeer()
            defer {
                subsLock.lock()
                tsSubscribers.removeValue(forKey: id)
                subsLock.unlock()
            }
            var pollFd = pollfd(fd: fd, events: Int16(POLLIN), revents: 0)
            while !client.dead {
                let rc = Darwin.poll(&pollFd, 1, 100)
                if rc > 0 {
                    var b: UInt8 = 0
                    let r = Darwin.recv(fd, &b, 1, MSG_PEEK)
                    if r <= 0 { break }
                }
            }
            return
        }

        sendJson(fd: fd, status: 404, reason: "Not Found", json: "{\"ok\":false,\"error\":\"not_found\"}")
    }

    private func handleMixerPost(fd: Int32, body: Data) {
        if let obj = (try? JSONSerialization.jsonObject(with: body) as? [String: Any]) {
            if let v = obj["vol_aura_app"] as? Int { mediaCore.setChannelVolume(0, percent: Int32(max(0, min(200, v)))) }
            if let v = obj["vol_aura_mic"] as? Int { mediaCore.setChannelVolume(1, percent: Int32(max(0, min(200, v)))) }
            if let v = obj["vol_pc_audio"] as? Int { mediaCore.setChannelVolume(2, percent: Int32(max(0, min(200, v)))) }
            if let m = obj["mute_aura_app"] as? Bool { mediaCore.setChannelMuted(0, muted: m) }
            if let m = obj["mute_aura_mic"] as? Bool { mediaCore.setChannelMuted(1, muted: m) }
            if let m = obj["mute_pc_audio"] as? Bool { mediaCore.setChannelMuted(2, muted: m) }
            if let off = obj["av_offset_ms"] as? Int { mediaCore.setAvOffsetMs(Int32(max(-100, min(200, off)))) }
            if let mon = obj["pc_monitor"] as? Bool { setPcMonitorEnabled(mon) }
            if let rec = obj["recording"] as? Bool {
                if rec {
                    startRecording()
                } else {
                    stopRecording()
                }
            }
            updatePcLoopbackNeeded()
        }
        sendJson(fd: fd, status: 200, reason: "OK", json: buildStatusJson())
    }

    func buildStatusJson() -> String {
        stateLock.lock()
        let active = streamActive
        let gen = genSeq
        let w = width
        let h = height
        let fps = measuredFps
        let rec = recordingActive
        let savedPath = lastSavedPath
        let mon = pcMonitorEnabled
        let lang = uiLang
        let port = mediaPort
        stateLock.unlock()

        subsLock.lock()
        let tsCnt = tsSubscribers.count
        let wavCnt = wavSubscribers.count
        let mjCnt = mjpegClientCount
        subsLock.unlock()

        return "{\"ok\":true," +
            "\"active\":\(active ? "true" : "false")," +
            "\"gen\":\(gen)," +
            "\"width\":\(w)," +
            "\"height\":\(h)," +
            "\"fps\":\(fps)," +
            "\"recording\":\(rec ? "true" : "false")," +
            "\"last_saved_path\":\"\(jsonEscape(savedPath))\"," +
            "\"vcam_active\":false," +
            "\"broadcast_mic_ready\":false," +
            "\"broadcast_mic_name\":\"\"," +
            "\"pc_monitor\":\(mon ? "true" : "false")," +
            "\"spout_active\":false," +
            "\"ts_clients\":\(tsCnt)," +
            "\"mjpeg_clients\":\(mjCnt)," +
            "\"wav_clients\":\(wavCnt)," +
            "\"raw_consumers\":\(mjCnt > 0 ? 1 : 0)," +
            "\"aac_consumers\":\(tsCnt > 0 ? 1 : 0)," +
            "\"audio_mix_mode\":\(mediaCore.mixMode())," +
            "\"vol_aura_app\":\(mediaCore.channelVolume(0))," +
            "\"vol_aura_mic\":\(mediaCore.channelVolume(1))," +
            "\"vol_pc_audio\":\(mediaCore.channelVolume(2))," +
            "\"mute_aura_app\":\(mediaCore.channelMuted(0) ? "true" : "false")," +
            "\"mute_aura_mic\":\(mediaCore.channelMuted(1) ? "true" : "false")," +
            "\"mute_pc_audio\":\(mediaCore.channelMuted(2) ? "true" : "false")," +
            "\"av_offset_ms\":\(mediaCore.avOffsetMs())," +
            "\"ui_lang\":\"\(jsonEscape(lang))\"," +
            "\"media_port\":\(port)}"
    }

    func isStreamActive() -> Bool {
        stateLock.lock()
        defer { stateLock.unlock() }
        return streamActive
    }

    // Handles GET /xr_view?mode=push reverse stream from Android XR.
    func handlePushSession(fd: Int32, target: String, headers: [String: String] = [:], clientIp: String) {
        let reqW = max(160, min(3840, Int(queryVal(target, "w")) ?? 1280))
        let reqH = max(120, min(2160, Int(queryVal(target, "h")) ?? 800))
        let reqLang = queryVal(target, "lang")
        let initLang = reqLang.isEmpty ? (HostI18n.isJapanese ? "ja" : "en") : reqLang
        let headless = (queryVal(target, "headless") == "1") && (clientIp == "127.0.0.1" || clientIp == "::1")
        let clientCaps = (headers["x-desk2xr-xrview-client-caps"] ?? "").lowercased()
        let hasStat = clientCaps.contains("stat1")

        let okHdr = "HTTP/1.1 200 OK\r\n" +
            "Content-Type: application/octet-stream\r\n" +
            "Cache-Control: no-cache\r\n" +
            "X-Desk2XR-XrView-Mode: push\r\n" +
            "X-Desk2XR-XrView-Caps: audio1,stat1,idr1,lang1\r\n\r\n"
        guard sendAll(fd: fd, data: Data(okHdr.utf8)) else { return }

        stateLock.lock()
        genSeq &+= 1
        let myGen = genSeq
        streamActive = true
        activeStopFlag = false
        activePushFd = fd
        peerHasStat = hasStat
        lastStatLine = ""
        width = reqW
        height = reqH
        uiLang = initLang
        spsData.removeAll()
        ppsData.removeAll()
        stateLock.unlock()

        HostLogger.shared.info("[xr_view] START push from \(clientIp) gen=\(myGen) \(reqW)x\(reqH) headless=\(headless ? 1 : 0)")
        if !headless {
            previewWindow.show(width: reqW, height: reqH, lang: initLang)
        }
        updatePcLoopbackNeeded()

        defer {
            stateLock.lock()
            if activePushFd == fd {
                activePushFd = -1
                streamActive = false
                measuredFps = 0
            }
            stateLock.unlock()
            stopRecording()
            teardownDecoder()
            previewWindow.hide()
            HostLogger.shared.info("[xr_view] END push from \(clientIp) gen=\(myGen)")
        }

        var frameCounter: UInt32 = 0
        var fpsWindowStart = DispatchTime.now().uptimeNanoseconds

        while true {
            stateLock.lock()
            let stopNow = activeStopFlag
            let sendIdr = pendingIdrRequest
            pendingIdrRequest = false
            stateLock.unlock()
            if stopNow { break }
            if sendIdr {
                sendControlLine("IDR\n", fd: fd)
            }
            maybeSendStatLine(fd: fd)

            guard let hdr = recvExact(fd: fd, count: 24) else { break }
            let magic = hdr.withUnsafeBytes { UInt32(littleEndian: $0.loadUnaligned(fromByteOffset: 0, as: UInt32.self)) }
            guard magic == Self.kdv1Magic else { break }
            let flags = hdr.withUnsafeBytes { UInt16(littleEndian: $0.loadUnaligned(fromByteOffset: 4, as: UInt16.self)) }
            let fw = Int(hdr.withUnsafeBytes { UInt16(littleEndian: $0.loadUnaligned(fromByteOffset: 6, as: UInt16.self)) })
            let fh = Int(hdr.withUnsafeBytes { UInt16(littleEndian: $0.loadUnaligned(fromByteOffset: 8, as: UInt16.self)) })
            let reserved = hdr.withUnsafeBytes { UInt16(littleEndian: $0.loadUnaligned(fromByteOffset: 10, as: UInt16.self)) }
            let ptsUs = hdr.withUnsafeBytes { UInt64(littleEndian: $0.loadUnaligned(fromByteOffset: 12, as: UInt64.self)) }
            let payLen = Int(hdr.withUnsafeBytes { UInt32(littleEndian: $0.loadUnaligned(fromByteOffset: 20, as: UInt32.self)) })

            if (flags & Self.kdvFlagStop) != 0 {
                break
            }
            guard payLen >= 0 && payLen <= 16 * 1024 * 1024 else { break }
            let payload: Data
            if payLen > 0 {
                guard let p = recvExact(fd: fd, count: payLen) else { break }
                payload = p
            } else {
                payload = Data()
            }

            if (flags & Self.kdvFlagLangUtf8) != 0 {
                if let langStr = String(data: payload, encoding: .utf8), !langStr.isEmpty {
                    let clean = langStr.trimmingCharacters(in: .whitespacesAndNewlines)
                    stateLock.lock(); uiLang = clean; stateLock.unlock()
                    previewWindow.updateLanguage(clean)
                }
                continue
            }

            if (flags & Self.kdvFlagAudioPcm) != 0 {
                // Wire format matching XrViewShareService.kt:
                // width=sampleRate, height=channels(1|2), reserved=srcMask(1=playback,2=mic), payload=raw PCM16LE.
                let ch: UInt16 = (fh == 1) ? 1 : 2
                let srcMask: UInt16 = reserved
                let frames = payload.count / (Int(ch) * 2)
                if frames > 0 {
                    let mappedUs = mediaCore.mapSameDomainAudioPts(ptsUs, arrivalUs: D2XMediaCoreBridge.steadyNowUs())
                    mediaCore.pushAuraUnifiedPcm(payload, frames: UInt(frames), channels: ch, flags: srcMask, hostUs: mappedUs)
                }
                continue
            }

            // Video H.264 Annex-B AU
            guard !payload.isEmpty else { continue }
            if fw > 0 && fh > 0 {
                stateLock.lock(); width = fw; height = fh; stateLock.unlock()
            }
            let hostUs = mediaCore.mapVideoPts(ptsUs, arrivalUs: D2XMediaCoreBridge.steadyNowUs())

            var optSps: NSData?
            var optPps: NSData?
            var hasIdr: ObjCBool = false
            D2XMediaCoreBridge.extractH264NalInfo(payload, sps: &optSps, pps: &optPps, hasIdr: &hasIdr)
            let isKey = ((flags & Self.kdvFlagKeyframe) != 0) || hasIdr.boolValue

            stateLock.lock()
            if let s = optSps as Data?, !s.isEmpty { spsData = s }
            if let p = optPps as Data?, !p.isEmpty { ppsData = p }
            let curSps = spsData
            let curPps = ppsData
            stateLock.unlock()

            // Fan out to MPEG-TS subscribers
            fanOutTsVideo(annexB: payload, hostUs: hostUs, isKey: isKey, sps: curSps, pps: curPps)

            // Decode for preview & snapshot cache + feed AVAssetWriter recording
            decodeAndPresentH264(annexB: payload, sps: curSps, pps: curPps, hostUs: hostUs, isKey: isKey)

            frameCounter &+= 1
            let nowNs = DispatchTime.now().uptimeNanoseconds
            let elapsedNs = nowNs &- fpsWindowStart
            if elapsedNs >= 1_000_000_000 {
                let fps = UInt32(min(240, Double(frameCounter) * 1_000_000_000.0 / Double(elapsedNs)))
                stateLock.lock(); measuredFps = fps; stateLock.unlock()
                frameCounter = 0
                fpsWindowStart = nowNs
            }
        }
    }

    private func sendControlLine(_ line: String, fd: Int32) {
        pushSendLock.lock()
        defer { pushSendLock.unlock() }
        _ = sendAll(fd: fd, data: Data(line.utf8))
    }

    private func requestIdrFromActivePeer() {
        stateLock.lock()
        pendingIdrRequest = true
        let fd = activePushFd
        stateLock.unlock()
        if fd >= 0 {
            sendControlLine("IDR\n", fd: fd)
        }
    }

    private func maybeSendStatLine(fd: Int32) {
        stateLock.lock()
        let sendStat = peerHasStat
        stateLock.unlock()
        guard sendStat else { return }
        subsLock.lock()
        let needRaw = mjpegClientCount > 0
        let needTs = !tsSubscribers.isEmpty
        subsLock.unlock()
        let leased = snapshotLeaseUntilUs > D2XMediaCoreBridge.steadyNowUs()
        let line = "STAT raw=\((needRaw || leased) ? 1 : 0) ts=\(needTs ? 1 : 0)\n"
        stateLock.lock()
        let changed = (line != lastStatLine)
        if changed { lastStatLine = line }
        stateLock.unlock()
        if changed {
            sendControlLine(line, fd: fd)
        }
    }

    private func acquireSnapshotLease() {
        stateLock.lock()
        snapshotLeaseUntilUs = D2XMediaCoreBridge.steadyNowUs() + 3_000_000
        stateLock.unlock()
    }

    private func fanOutTsVideo(annexB: Data, hostUs: Int64, isKey: Bool, sps: Data, pps: Data) {
        subsLock.lock()
        let clients = Array(tsSubscribers.values)
        subsLock.unlock()
        guard !clients.isEmpty else { return }
        for c in clients {
            if c.dead { continue }
            if c.waitingForIdr {
                if !isKey { continue }
                c.waitingForIdr = false
            }
            let ts = c.muxer.muxH264Au(annexB, hostUs: hostUs, isKey: isKey, sps: sps, pps: pps)
            if !ts.isEmpty {
                c.sendLock.lock()
                let ok = sendAll(fd: c.fd, data: ts)
                c.sendLock.unlock()
                if !ok { c.dead = true }
            }
        }
    }

    private func fanOutTsAac(rawAac: Data, hostUs: Int64) {
        subsLock.lock()
        let clients = Array(tsSubscribers.values)
        subsLock.unlock()
        guard !clients.isEmpty else { return }
        for c in clients {
            if c.dead || c.waitingForIdr { continue }
            let ts = c.muxer.muxAacFrame(rawAac, hostUs: hostUs, sampleRate: 48000, channels: 2)
            if !ts.isEmpty {
                c.sendLock.lock()
                let ok = sendAll(fd: c.fd, data: ts)
                c.sendLock.unlock()
                if !ok { c.dead = true }
            }
        }
    }

    // MARK: - H.264 Annex-B -> AVCC -> VTDecompressionSession / AVAssetWriter
    private static func splitAnnexBNals(_ data: Data) -> [Data] {
        var nals: [Data] = []
        let bytes = [UInt8](data)
        let n = bytes.count
        var i = 0
        var nalStart = -1
        while i < n {
            if i + 3 < n && bytes[i] == 0 && bytes[i+1] == 0 && bytes[i+2] == 0 && bytes[i+3] == 1 {
                if nalStart >= 0 && i > nalStart {
                    nals.append(Data(bytes[nalStart..<i]))
                }
                i += 4
                nalStart = i
            } else if i + 2 < n && bytes[i] == 0 && bytes[i+1] == 0 && bytes[i+2] == 1 {
                if nalStart >= 0 && i > nalStart {
                    nals.append(Data(bytes[nalStart..<i]))
                }
                i += 3
                nalStart = i
            } else {
                i += 1
            }
        }
        if nalStart >= 0 && n > nalStart {
            nals.append(Data(bytes[nalStart..<n]))
        }
        return nals
    }

    private static func stripStartCode(_ nal: Data) -> Data {
        let bytes = [UInt8](nal)
        if bytes.count >= 4 && bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 0 && bytes[3] == 1 {
            return Data(bytes.dropFirst(4))
        }
        if bytes.count >= 3 && bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 1 {
            return Data(bytes.dropFirst(3))
        }
        return nal
    }

    private static func makeH264FormatDesc(sps: Data, pps: Data) -> CMVideoFormatDescription? {
        let spsRaw = stripStartCode(sps)
        let ppsRaw = stripStartCode(pps)
        guard !spsRaw.isEmpty && !ppsRaw.isEmpty else { return nil }
        var desc: CMVideoFormatDescription?
        let status: OSStatus = spsRaw.withUnsafeBytes { sPtr in
            ppsRaw.withUnsafeBytes { pPtr in
                guard let sb = sPtr.baseAddress?.assumingMemoryBound(to: UInt8.self),
                      let pb = pPtr.baseAddress?.assumingMemoryBound(to: UInt8.self) else {
                    return -1
                }
                let ptrs: [UnsafePointer<UInt8>] = [sb, pb]
                let sizes: [Int] = [spsRaw.count, ppsRaw.count]
                return ptrs.withUnsafeBufferPointer { pp in
                    sizes.withUnsafeBufferPointer { sp in
                        CMVideoFormatDescriptionCreateFromH264ParameterSets(
                            allocator: kCFAllocatorDefault,
                            parameterSetCount: 2,
                            parameterSetPointers: pp.baseAddress!,
                            parameterSetSizes: sp.baseAddress!,
                            nalUnitHeaderLength: 4,
                            formatDescriptionOut: &desc
                        )
                    }
                }
            }
        }
        return status == noErr ? desc : nil
    }

    private static func buildAvccSampleBuffer(annexB: Data, fmtDesc: CMVideoFormatDescription, ptsUs: Int64, isKey: Bool) -> CMSampleBuffer? {
        let nals = splitAnnexBNals(annexB).filter { nal in
            guard let first = nal.first else { return false }
            let t = first & 0x1F
            return t != 7 && t != 8 && t != 9 // Exclude SPS/PPS/AUD for AVCC sample
        }
        guard !nals.isEmpty else { return nil }
        var avcc = Data()
        for nal in nals {
            var lenBE = UInt32(nal.count).bigEndian
            withUnsafeBytes(of: &lenBE) { avcc.append(contentsOf: $0) }
            avcc.append(nal)
        }
        var blockBuf: CMBlockBuffer?
        let allocRes = CMBlockBufferCreateWithMemoryBlock(
            allocator: kCFAllocatorDefault,
            memoryBlock: nil,
            blockLength: avcc.count,
            blockAllocator: kCFAllocatorDefault,
            customBlockSource: nil,
            offsetToData: 0,
            dataLength: avcc.count,
            flags: 0,
            blockBufferOut: &blockBuf
        )
        guard allocRes == kCMBlockBufferNoErr, let bb = blockBuf else { return nil }
        let replaceRes = avcc.withUnsafeBytes { ptr -> OSStatus in
            guard let base = ptr.baseAddress else { return -1 }
            return CMBlockBufferReplaceDataBytes(with: base, blockBuffer: bb, offsetIntoDestination: 0, dataLength: avcc.count)
        }
        guard replaceRes == kCMBlockBufferNoErr else { return nil }

        var timing = CMSampleTimingInfo(
            duration: CMTime(value: 1, timescale: 60),
            presentationTimeStamp: CMTime(value: ptsUs, timescale: 1_000_000),
            decodeTimeStamp: .invalid
        )
        var sb: CMSampleBuffer?
        var sampleSize = avcc.count
        let sRes = CMSampleBufferCreateReady(
            allocator: kCFAllocatorDefault,
            dataBuffer: bb,
            formatDescription: fmtDesc,
            sampleCount: 1,
            sampleTimingEntryCount: 1,
            sampleTimingArray: &timing,
            sampleSizeEntryCount: 1,
            sampleSizeArray: &sampleSize,
            sampleBufferOut: &sb
        )
        guard sRes == noErr, let out = sb else { return nil }
        if let arr = CMSampleBufferGetSampleAttachmentsArray(out, createIfNecessary: true) as? [NSMutableDictionary],
           let dict = arr.first {
            dict[kCMSampleAttachmentKey_NotSync] = !isKey
        }
        return out
    }

    private func decodeAndPresentH264(annexB: Data, sps: Data, pps: Data, hostUs: Int64, isKey: Bool) {
        guard !sps.isEmpty && !pps.isEmpty else { return }
        if vtFmtDesc == nil || isKey {
            if let fd = Self.makeH264FormatDesc(sps: sps, pps: pps) {
                if vtSession == nil || vtFmtDesc == nil || !CMFormatDescriptionEqual(fd, otherFormatDescription: vtFmtDesc!) {
                    teardownDecoder()
                    vtFmtDesc = fd
                    var callback = VTDecompressionOutputCallbackRecord(
                        decompressionOutputCallback: { refcon, _, status, _, imageBuffer, _, _ in
                            guard status == noErr, let img = imageBuffer, let ref = refcon else { return }
                            let hub = Unmanaged<XrMediaHubMac>.fromOpaque(ref).takeUnretainedValue()
                            hub.handleDecodedFrame(img)
                        },
                        decompressionOutputRefCon: Unmanaged.passUnretained(self).toOpaque()
                    )
                    let dstAttrs: [String: Any] = [
                        kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA
                    ]
                    var session: VTDecompressionSession?
                    if VTDecompressionSessionCreate(
                        allocator: kCFAllocatorDefault,
                        formatDescription: fd,
                        decoderSpecification: nil,
                        imageBufferAttributes: dstAttrs as CFDictionary,
                        outputCallback: &callback,
                        decompressionSessionOut: &session
                    ) == noErr {
                        vtSession = session
                    }
                }
            }
        }
        guard let fmt = vtFmtDesc, let sb = Self.buildAvccSampleBuffer(annexB: annexB, fmtDesc: fmt, ptsUs: hostUs, isKey: isKey) else { return }
        previewWindow.enqueueSampleBuffer(sb)
        appendVideoToRecording(sampleBuffer: sb, fmtDesc: fmt, hostUs: hostUs, isKey: isKey)

        if let session = vtSession {
            var flagsOut = VTDecodeInfoFlags()
            VTDecompressionSessionDecodeFrame(session, sampleBuffer: sb, flags: [._EnableAsynchronousDecompression], frameRefcon: nil, infoFlagsOut: &flagsOut)
        }
    }

    private func handleDecodedFrame(_ pixelBuffer: CVPixelBuffer) {
        frameCond.lock()
        latestPixelBuffer = pixelBuffer
        latestFrameSeq &+= 1
        frameCond.broadcast()
        frameCond.unlock()
    }

    private func teardownDecoder() {
        if let s = vtSession {
            VTDecompressionSessionInvalidate(s)
            vtSession = nil
        }
        vtFmtDesc = nil
    }

    private func captureLatestJpeg(maxEdge: Int, quality: Int, waitMs: Int) -> Data? {
        var pb: CVPixelBuffer?
        frameCond.lock()
        pb = latestPixelBuffer
        if pb == nil && waitMs > 0 {
            _ = frameCond.wait(until: Date().addingTimeInterval(Double(waitMs) / 1000.0))
            pb = latestPixelBuffer
        }
        frameCond.unlock()
        guard let pixelBuf = pb else { return nil }

        let w = CVPixelBufferGetWidth(pixelBuf)
        let h = CVPixelBufferGetHeight(pixelBuf)
        guard w > 0 && h > 0 else { return nil }
        let ci = CIImage(cvPixelBuffer: pixelBuf)
        let scale = min(1.0, CGFloat(maxEdge) / CGFloat(max(w, h)))
        let scaled = scale < 0.999 ? ci.transformed(by: CGAffineTransform(scaleX: scale, y: scale)) : ci
        guard let cg = ciContext.createCGImage(scaled, from: scaled.extent) else { return nil }

        let out = NSMutableData()
        guard let dest = CGImageDestinationCreateWithData(out, UTType.jpeg.identifier as CFString, 1, nil) else { return nil }
        let opts: [CFString: Any] = [kCGImageDestinationLossyCompressionQuality: Double(quality) / 100.0]
        CGImageDestinationAddImage(dest, cg, opts as CFDictionary)
        guard CGImageDestinationFinalize(dest) else { return nil }
        return out as Data
    }

    // MARK: - Crash-resilient 2-track fMP4 recording via AVAssetWriter
    func toggleRecording() {
        stateLock.lock()
        let active = recordingActive
        stateLock.unlock()
        if active { stopRecording() } else { startRecording() }
    }

    func startRecording(customURL: URL? = nil) {
        recLock.lock()
        defer { recLock.unlock() }
        if assetWriter != nil { return }
        let url = customURL ?? Self.makeDefaultRecordingURL()
        try? FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        try? FileManager.default.removeItem(at: url)
        recStarted = false
        recHasFirstPts = false
        recFirstPtsUs = 0
        recLastAudioPts = .zero
        recFrameCount = 0
        stateLock.lock()
        lastSavedPath = url.path
        recordingActive = true
        stateLock.unlock()
        previewWindow.setRecording(true)
        requestIdrFromActivePeer()
        HostLogger.shared.info("[xr_view_rec] Armed fMP4 recording -> \(url.path)")
    }

    private func ensureWriterStartedLocked(url: URL, videoFmt: CMVideoFormatDescription, firstPtsUs: Int64) -> Bool {
        if assetWriter != nil { return true }
        guard let writer = try? AVAssetWriter(outputURL: url, fileType: .mp4) else { return false }
        // Fragmented MP4 for crash resilience (1.0s fragments)
        writer.movieFragmentInterval = CMTime(seconds: 1.0, preferredTimescale: 600)

        let vInput = AVAssetWriterInput(mediaType: .video, outputSettings: nil, sourceFormatHint: videoFmt)
        vInput.expectsMediaDataInRealTime = true
        if writer.canAdd(vInput) { writer.add(vInput) }

        let aSettings: [String: Any] = [
            AVFormatIDKey: kAudioFormatMPEG4AAC,
            AVSampleRateKey: 48000,
            AVNumberOfChannelsKey: 2,
            AVEncoderBitRateKey: 128000,
        ]
        let aInput = AVAssetWriterInput(mediaType: .audio, outputSettings: aSettings)
        aInput.expectsMediaDataInRealTime = true
        if writer.canAdd(aInput) { writer.add(aInput) }

        guard writer.startWriting() else {
            HostLogger.shared.warn("[xr_view_rec] startWriting failed: \(writer.error?.localizedDescription ?? "unknown")")
            return false
        }
        let startTime = CMTime(value: firstPtsUs, timescale: 1_000_000)
        writer.startSession(atSourceTime: startTime)
        assetWriter = writer
        videoInput = vInput
        audioInput = aInput
        recVideoFmtDesc = videoFmt
        recFirstPtsUs = firstPtsUs
        recHasFirstPts = true
        recStarted = true
        return true
    }

    private func appendVideoToRecording(sampleBuffer: CMSampleBuffer, fmtDesc: CMVideoFormatDescription, hostUs: Int64, isKey: Bool) {
        recLock.lock()
        defer { recLock.unlock() }
        stateLock.lock()
        let active = recordingActive
        let path = lastSavedPath
        stateLock.unlock()
        guard active else { return }

        if !recStarted {
            guard isKey else { return }
            if !ensureWriterStartedLocked(url: URL(fileURLWithPath: path), videoFmt: fmtDesc, firstPtsUs: hostUs) {
                stateLock.lock(); recordingActive = false; stateLock.unlock()
                previewWindow.setRecording(false)
                return
            }
        }
        if let vIn = videoInput, vIn.isReadyForMoreMediaData {
            if vIn.append(sampleBuffer) {
                recFrameCount += 1
            }
        }
    }

    private func appendAudioPcmToRecording(pcm: Data, hostUs: Int64) {
        recLock.lock()
        defer { recLock.unlock() }
        guard recStarted, let aIn = audioInput, aIn.isReadyForMoreMediaData, hostUs >= recFirstPtsUs else { return }
        var asbd = AudioStreamBasicDescription(
            mSampleRate: 48000,
            mFormatID: kAudioFormatLinearPCM,
            mFormatFlags: kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked,
            mBytesPerPacket: 4,
            mFramesPerPacket: 1,
            mBytesPerFrame: 4,
            mChannelsPerFrame: 2,
            mBitsPerChannel: 16,
            mReserved: 0
        )
        var fmt: CMAudioFormatDescription?
        guard CMAudioFormatDescriptionCreate(allocator: kCFAllocatorDefault, asbd: &asbd, layoutSize: 0, layout: nil, magicCookieSize: 0, magicCookie: nil, extensions: nil, formatDescriptionOut: &fmt) == noErr,
              let audioFmt = fmt else { return }

        let frames = pcm.count / 4
        var blockBuf: CMBlockBuffer?
        guard CMBlockBufferCreateWithMemoryBlock(allocator: kCFAllocatorDefault, memoryBlock: nil, blockLength: pcm.count, blockAllocator: kCFAllocatorDefault, customBlockSource: nil, offsetToData: 0, dataLength: pcm.count, flags: 0, blockBufferOut: &blockBuf) == kCMBlockBufferNoErr,
              let bb = blockBuf else { return }
        let rep = pcm.withUnsafeBytes { ptr -> OSStatus in
            guard let base = ptr.baseAddress else { return -1 }
            return CMBlockBufferReplaceDataBytes(with: base, blockBuffer: bb, offsetIntoDestination: 0, dataLength: pcm.count)
        }
        guard rep == kCMBlockBufferNoErr else { return }

        let pts = CMTime(value: hostUs, timescale: 1_000_000)
        if CMTimeCompare(pts, recLastAudioPts) <= 0 && recLastAudioPts != .zero { return }
        recLastAudioPts = pts

        var sb: CMSampleBuffer?
        let status = CMAudioSampleBufferCreateReadyWithPacketDescriptions(
            allocator: kCFAllocatorDefault,
            dataBuffer: bb,
            formatDescription: audioFmt,
            sampleCount: frames,
            presentationTimeStamp: pts,
            packetDescriptions: nil,
            sampleBufferOut: &sb
        )
        if status == noErr, let out = sb {
            _ = aIn.append(out)
        }
    }

    func stopRecording() {
        recLock.lock()
        let writer = assetWriter
        let vIn = videoInput
        let aIn = audioInput
        let frames = recFrameCount
        let path = lastSavedPath
        assetWriter = nil
        videoInput = nil
        audioInput = nil
        recStarted = false
        recHasFirstPts = false
        recFrameCount = 0
        recLock.unlock()

        stateLock.lock()
        recordingActive = false
        stateLock.unlock()
        previewWindow.setRecording(false)

        if let w = writer {
            vIn?.markAsFinished()
            aIn?.markAsFinished()
            let sem = DispatchSemaphore(value: 0)
            w.finishWriting { sem.signal() }
            _ = sem.wait(timeout: .now() + 5.0)
            HostLogger.shared.info("[xr_view_rec] SAVED \(frames) frames -> \(path)")
        }
    }

    // MARK: - 20ms Mixer Pump + WAV + MPEG-TS AAC + PC Monitor
    private func startMixerTimer() {
        stopMixerTimer()
        let t = DispatchSource.makeTimerSource(queue: DispatchQueue.global(qos: .userInteractive))
        t.schedule(deadline: .now() + 0.02, repeating: 0.02, leeway: .milliseconds(2))
        t.setEventHandler { [weak self] in
            self?.tickMixer20ms()
        }
        t.resume()
        mixerTimer = t
    }

    private func stopMixerTimer() {
        mixerTimer?.cancel()
        mixerTimer = nil
    }

    private func tickMixer20ms() {
        let nowUs = D2XMediaCoreBridge.steadyNowUs()
        var hasSig: ObjCBool = false
        let stereo48k = mediaCore.popMixed20ms(nowUs, hasSignal: &hasSig)
        let active = isStreamActive()

        // Always pump /audio.wav subscribers (silence while idle so MCP audio_clip never stalls)
        subsLock.lock()
        let wavs = Array(wavSubscribers.values)
        let hasTs = !tsSubscribers.isEmpty
        subsLock.unlock()

        if !wavs.isEmpty {
            var mono16k: Data?
            for c in wavs {
                if c.dead { continue }
                let payload: Data
                if c.rate == 16000 {
                    if mono16k == nil {
                        mono16k = D2XMediaCoreBridge.downsample48kStereoTo16kMono(stereo48k)
                    }
                    payload = mono16k!
                } else {
                    payload = stereo48k
                }
                c.sendLock.lock()
                let ok = sendAll(fd: c.fd, data: payload)
                c.sendLock.unlock()
                if !ok { c.dead = true }
            }
        }

        if active {
            appendAudioPcmToRecording(pcm: stereo48k, hostUs: nowUs)
            if pcMonitorEnabled {
                feedPcMonitor(stereo48k)
            }
            if hasTs {
                encodeAndFanOutAac(stereo48k: stereo48k, hostUs: nowUs)
            }
        }
    }

    // MARK: - Optional PC Loopback (ch3) via ScreenCaptureKit
    private func updatePcLoopbackNeeded() {
        let wantPc = isStreamActive() && (!mediaCore.channelMuted(2) || pcMonitorEnabled)
        if wantPc && pcLoopbackPipe == nil && CGPreflightScreenCaptureAccess() {
            let pipe = AudioStreamPipeline(onPcmChunk: { [weak self] data in
                let frames = data.count / 4
                if frames > 0 {
                    self?.mediaCore.pushPcLoopbackStereo(data, frames: UInt(frames), hostUs: D2XMediaCoreBridge.steadyNowUs())
                }
            }, onError: { _ in })
            pcLoopbackPipe = pipe
            Task { try? await pipe.start() }
        } else if !wantPc && pcLoopbackPipe != nil {
            stopPcLoopback()
        }
    }

    private func stopPcLoopback() {
        pcLoopbackPipe?.stop()
        pcLoopbackPipe = nil
    }

    // MARK: - Optional PC Monitor Output via AudioQueue
    private func setPcMonitorEnabled(_ enabled: Bool) {
        stateLock.lock()
        pcMonitorEnabled = enabled
        stateLock.unlock()
        if enabled {
            startPcMonitorOutput()
        } else {
            stopPcMonitorOutput()
        }
        updatePcLoopbackNeeded()
    }

    private func startPcMonitorOutput() {
        guard pcMonitorQueue == nil else { return }
        var asbd = AudioStreamBasicDescription(
            mSampleRate: 48000,
            mFormatID: kAudioFormatLinearPCM,
            mFormatFlags: kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked,
            mBytesPerPacket: 4,
            mFramesPerPacket: 1,
            mBytesPerFrame: 4,
            mChannelsPerFrame: 2,
            mBitsPerChannel: 16,
            mReserved: 0
        )
        var q: AudioQueueRef?
        let ref = Unmanaged.passUnretained(self).toOpaque()
        let st = AudioQueueNewOutput(&asbd, { userData, queue, buf in
            guard let ud = userData else { return }
            let hub = Unmanaged<XrMediaHubMac>.fromOpaque(ud).takeUnretainedValue()
            let need = Int(buf.pointee.mAudioDataBytesCapacity)
            hub.monitorLock.lock()
            let take = min(need, hub.monitorRing.count)
            if take > 0 {
                hub.monitorRing.copyBytes(to: buf.pointee.mAudioData.assumingMemoryBound(to: UInt8.self), count: take)
                hub.monitorRing.removeFirst(take)
            }
            hub.monitorLock.unlock()
            if take < need {
                memset(buf.pointee.mAudioData.advanced(by: take), 0, need - take)
            }
            buf.pointee.mAudioDataByteSize = UInt32(need)
            AudioQueueEnqueueBuffer(queue, buf, 0, nil)
        }, ref, nil, nil, 0, &q)
        guard st == noErr, let queue = q else { return }
        pcMonitorQueue = queue
        monitorBuffers.removeAll()
        for _ in 0..<3 {
            var buf: AudioQueueBufferRef?
            if AudioQueueAllocateBuffer(queue, 3840, &buf) == noErr, let b = buf {
                memset(b.pointee.mAudioData, 0, 3840)
                b.pointee.mAudioDataByteSize = 3840
                AudioQueueEnqueueBuffer(queue, b, 0, nil)
                monitorBuffers.append(b)
            }
        }
        AudioQueueStart(queue, nil)
    }

    private func feedPcMonitor(_ data: Data) {
        monitorLock.lock()
        monitorRing.append(data)
        if monitorRing.count > 3840 * 8 {
            monitorRing.removeFirst(monitorRing.count - 3840 * 4)
        }
        monitorLock.unlock()
    }

    private func stopPcMonitorOutput() {
        if let q = pcMonitorQueue {
            AudioQueueStop(q, true)
            AudioQueueDispose(q, true)
            pcMonitorQueue = nil
        }
        monitorBuffers.removeAll()
        monitorLock.lock()
        monitorRing.removeAll()
        monitorLock.unlock()
    }

    // MARK: - AAC-LC Encoder for MPEG-TS (AudioConverterNew)
    private func ensureAacEncoder() -> AudioConverterRef? {
        if let c = aacConverter { return c }
        var inDesc = AudioStreamBasicDescription(
            mSampleRate: 48000,
            mFormatID: kAudioFormatLinearPCM,
            mFormatFlags: kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked,
            mBytesPerPacket: 4,
            mFramesPerPacket: 1,
            mBytesPerFrame: 4,
            mChannelsPerFrame: 2,
            mBitsPerChannel: 16,
            mReserved: 0
        )
        var outDesc = AudioStreamBasicDescription(
            mSampleRate: 48000,
            mFormatID: kAudioFormatMPEG4AAC,
            mFormatFlags: 0,
            mBytesPerPacket: 0,
            mFramesPerPacket: 1024,
            mBytesPerFrame: 0,
            mChannelsPerFrame: 2,
            mBitsPerChannel: 0,
            mReserved: 0
        )
        var conv: AudioConverterRef?
        guard AudioConverterNew(&inDesc, &outDesc, &conv) == noErr, let c = conv else { return nil }
        var br: UInt32 = 128000
        AudioConverterSetProperty(c, kAudioConverterEncodeBitRate, UInt32(MemoryLayout<UInt32>.size), &br)
        aacConverter = c
        return c
    }

    private func stopAacEncoder() {
        aacLock.lock()
        if let c = aacConverter {
            AudioConverterDispose(c)
            aacConverter = nil
        }
        aacPendingPcm.removeAll()
        aacLock.unlock()
    }

    private func encodeAndFanOutAac(stereo48k: Data, hostUs: Int64) {
        aacLock.lock()
        defer { aacLock.unlock() }
        aacPendingPcm.append(stereo48k)
        let frameBytes = 1024 * 4
        while aacPendingPcm.count >= frameBytes {
            let chunk = aacPendingPcm.prefix(frameBytes)
            let chunkData = Data(chunk)
            aacPendingPcm.removeFirst(frameBytes)
            guard let conv = ensureAacEncoder() else { return }

            var outBuf = [UInt8](repeating: 0, count: 2048)
            var pktDesc = AudioStreamPacketDescription()
            var ioPackets: UInt32 = 1
            final class FeedBox {
                let ptr: UnsafeMutableRawPointer
                let byteCount: Int
                var consumed = false
                init(_ d: Data) {
                    self.byteCount = d.count
                    self.ptr = UnsafeMutableRawPointer.allocate(byteCount: max(1, d.count), alignment: 2)
                    if d.count > 0 {
                        d.copyBytes(to: self.ptr.assumingMemoryBound(to: UInt8.self), count: d.count)
                    }
                }
                deinit {
                    ptr.deallocate()
                }
            }
            let box = FeedBox(chunkData)
            let status = outBuf.withUnsafeMutableBytes { rawOut -> OSStatus in
                var abl = AudioBufferList(
                    mNumberBuffers: 1,
                    mBuffers: AudioBuffer(mNumberChannels: 2, mDataByteSize: UInt32(rawOut.count), mData: rawOut.baseAddress)
                )
                return AudioConverterFillComplexBuffer(conv, { _, ioNumberDataPackets, ioData, _, userData in
                    guard let ud = userData else { return -1 }
                    let fb = Unmanaged<FeedBox>.fromOpaque(ud).takeUnretainedValue()
                    if fb.consumed {
                        ioNumberDataPackets.pointee = 0
                        return -50
                    }
                    fb.consumed = true
                    ioNumberDataPackets.pointee = UInt32(fb.byteCount / 4)
                    ioData.pointee.mNumberBuffers = 1
                    ioData.pointee.mBuffers.mNumberChannels = 2
                    ioData.pointee.mBuffers.mDataByteSize = UInt32(fb.byteCount)
                    ioData.pointee.mBuffers.mData = fb.ptr
                    return noErr
                }, Unmanaged.passUnretained(box).toOpaque(), &ioPackets, &abl, &pktDesc)
            }
            if status == noErr && ioPackets > 0 && pktDesc.mDataByteSize > 0 {
                let aac = Data(outBuf[Int(pktDesc.mStartOffset)..<Int(pktDesc.mStartOffset + Int64(pktDesc.mDataByteSize))])
                fanOutTsAac(rawAac: aac, hostUs: hostUs)
            }
        }
    }

    // MARK: - Self-Test Helper (2-track AVAssetWriter fMP4 + AVURLAsset verify)
    /// The preview copy must be shown on arrival, and the sample shared with the recorder must stay unchanged.
    static func runLivePreviewSampleSelfTest() -> Bool {
        let sps = Data([0x67, 0x42, 0x00, 0x1E, 0x95, 0xA8, 0x28, 0x0F, 0x64])
        let pps = Data([0x68, 0xCE, 0x3C, 0x80])
        let idr = Data([0, 0, 0, 1, 0x65, 0x88, 0x84, 0x00])
        guard let fmt = makeH264FormatDesc(sps: sps, pps: pps),
              let src = buildAvccSampleBuffer(annexB: idr, fmtDesc: fmt, ptsUs: 5_000_000, isKey: false),
              let live = XrViewWindowController.makeLivePreviewSample(src) else { return false }
        func flag(_ sb: CMSampleBuffer, _ key: CFString) -> Bool {
            let arr = CMSampleBufferGetSampleAttachmentsArray(sb, createIfNecessary: false) as? [[CFString: Any]]
            return (arr?.first?[key] as? Bool) ?? false
        }
        return flag(live, kCMSampleAttachmentKey_DisplayImmediately)
            && !flag(src, kCMSampleAttachmentKey_DisplayImmediately)
            && flag(live, kCMSampleAttachmentKey_NotSync) == flag(src, kCMSampleAttachmentKey_NotSync)
            && CMSampleBufferGetPresentationTimeStamp(live) == CMSampleBufferGetPresentationTimeStamp(src)
    }

    static func runAvAssetWriterSelfTest() -> Bool {
        let tmp = FileManager.default.temporaryDirectory.appendingPathComponent("desk2xr_mac_av_selftest_\(getpid()).mp4")
        defer { try? FileManager.default.removeItem(at: tmp) }
        try? FileManager.default.removeItem(at: tmp)

        guard let writer = try? AVAssetWriter(outputURL: tmp, fileType: .mp4) else { return false }
        writer.movieFragmentInterval = CMTime(seconds: 0.5, preferredTimescale: 600)
        let vSettings: [String: Any] = [
            AVVideoCodecKey: AVVideoCodecType.h264,
            AVVideoWidthKey: 320,
            AVVideoHeightKey: 240,
        ]
        let vIn = AVAssetWriterInput(mediaType: .video, outputSettings: vSettings)
        let aSettings: [String: Any] = [
            AVFormatIDKey: kAudioFormatMPEG4AAC,
            AVSampleRateKey: 48000,
            AVNumberOfChannelsKey: 2,
            AVEncoderBitRateKey: 96000,
        ]
        let aIn = AVAssetWriterInput(mediaType: .audio, outputSettings: aSettings)
        guard writer.canAdd(vIn), writer.canAdd(aIn) else { return false }
        writer.add(vIn)
        writer.add(aIn)
        let adaptor = AVAssetWriterInputPixelBufferAdaptor(
            assetWriterInput: vIn,
            sourcePixelBufferAttributes: [
                kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA,
                kCVPixelBufferWidthKey as String: 320,
                kCVPixelBufferHeightKey as String: 240,
            ]
        )
        guard writer.startWriting() else { return false }
        writer.startSession(atSourceTime: .zero)

        for i in 0..<6 {
            var pb: CVPixelBuffer?
            CVPixelBufferCreate(kCFAllocatorDefault, 320, 240, kCVPixelFormatType_32BGRA, nil, &pb)
            if let buf = pb {
                while !vIn.isReadyForMoreMediaData { usleep(2000) }
                _ = adaptor.append(buf, withPresentationTime: CMTime(value: Int64(i), timescale: 30))
            }
        }
        var asbd = AudioStreamBasicDescription(
            mSampleRate: 48000,
            mFormatID: kAudioFormatLinearPCM,
            mFormatFlags: kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked,
            mBytesPerPacket: 4,
            mFramesPerPacket: 1,
            mBytesPerFrame: 4,
            mChannelsPerFrame: 2,
            mBitsPerChannel: 16,
            mReserved: 0
        )
        var aFmt: CMAudioFormatDescription?
        CMAudioFormatDescriptionCreate(allocator: kCFAllocatorDefault, asbd: &asbd, layoutSize: 0, layout: nil, magicCookieSize: 0, magicCookie: nil, extensions: nil, formatDescriptionOut: &aFmt)
        if let af = aFmt {
            let pcm = Data(repeating: 0, count: 960 * 4)
            for i in 0..<10 {
                var bb: CMBlockBuffer?
                CMBlockBufferCreateWithMemoryBlock(allocator: kCFAllocatorDefault, memoryBlock: nil, blockLength: pcm.count, blockAllocator: kCFAllocatorDefault, customBlockSource: nil, offsetToData: 0, dataLength: pcm.count, flags: 0, blockBufferOut: &bb)
                if let blk = bb {
                    pcm.withUnsafeBytes { p in
                        if let base = p.baseAddress {
                            CMBlockBufferReplaceDataBytes(with: base, blockBuffer: blk, offsetIntoDestination: 0, dataLength: pcm.count)
                        }
                    }
                    var sb: CMSampleBuffer?
                    CMAudioSampleBufferCreateReadyWithPacketDescriptions(allocator: kCFAllocatorDefault, dataBuffer: blk, formatDescription: af, sampleCount: 960, presentationTimeStamp: CMTime(value: Int64(i * 960), timescale: 48000), packetDescriptions: nil, sampleBufferOut: &sb)
                    if let s = sb {
                        while !aIn.isReadyForMoreMediaData { usleep(2000) }
                        _ = aIn.append(s)
                    }
                }
            }
        }
        vIn.markAsFinished()
        aIn.markAsFinished()
        let sem = DispatchSemaphore(value: 0)
        writer.finishWriting { sem.signal() }
        _ = sem.wait(timeout: .now() + 5.0)
        guard writer.status == .completed else { return false }

        let asset = AVURLAsset(url: tmp)
        var vidCount = 0
        var audCount = 0
        let tSem = DispatchSemaphore(value: 0)
        Task {
            let vt = (try? await asset.loadTracks(withMediaType: .video)) ?? []
            let at = (try? await asset.loadTracks(withMediaType: .audio)) ?? []
            vidCount = vt.count
            audCount = at.count
            tSem.signal()
        }
        _ = tSem.wait(timeout: .now() + 5.0)
        return vidCount >= 1 && audCount >= 1
    }

    // MARK: - Socket & HTTP helpers
    private func readHttpRequest(fd: Int32) -> (String, String, [String: String], Data)? {
        var buf = Data()
        var tmp = [UInt8](repeating: 0, count: 4096)
        let deadline = Date().addingTimeInterval(3.0)
        let sep = Data([13, 10, 13, 10])
        var sepRange: Range<Data.Index>?
        while Date() < deadline && buf.count < 65536 {
            let n = Darwin.recv(fd, &tmp, tmp.count, 0)
            if n <= 0 { return nil }
            buf.append(tmp, count: n)
            if let r = buf.range(of: sep) {
                sepRange = r
                break
            }
        }
        guard let sr = sepRange,
              let headStr = String(data: buf[..<sr.lowerBound], encoding: .utf8) else { return nil }
        let lines = headStr.components(separatedBy: "\r\n")
        guard let first = lines.first else { return nil }
        let parts = first.split(separator: " ", maxSplits: 2)
        guard parts.count >= 2 else { return nil }
        let method = String(parts[0])
        let target = String(parts[1])
        var headers: [String: String] = [:]
        for line in lines.dropFirst() {
            if let idx = line.firstIndex(of: ":") {
                let k = line[..<idx].trimmingCharacters(in: .whitespaces).lowercased()
                let v = line[line.index(after: idx)...].trimmingCharacters(in: .whitespaces)
                headers[k] = v
            }
        }
        let contentLen = max(0, min(65536, Int(headers["content-length"] ?? "0") ?? 0))
        var body = Data(buf[sr.upperBound...])
        while body.count < contentLen {
            let n = Darwin.recv(fd, &tmp, min(tmp.count, contentLen - body.count), 0)
            if n <= 0 { break }
            body.append(tmp, count: n)
        }
        if body.count > contentLen {
            body = Data(body.prefix(contentLen))
        }
        return (method, target, headers, body)
    }

    private func sendJson(fd: Int32, status: Int, reason: String, json: String) {
        let body = Data(json.utf8)
        let hdr = "HTTP/1.1 \(status) \(reason)\r\nContent-Type: application/json\r\nContent-Length: \(body.count)\r\nConnection: close\r\n\r\n"
        _ = sendAll(fd: fd, data: Data(hdr.utf8))
        _ = sendAll(fd: fd, data: body)
    }

    private func sendAll(fd: Int32, data: Data) -> Bool {
        if data.isEmpty { return true }
        return data.withUnsafeBytes { ptr -> Bool in
            guard let base = ptr.baseAddress else { return true }
            var sent = 0
            while sent < data.count {
                let n = Darwin.send(fd, base.advanced(by: sent), data.count - sent, 0)
                if n <= 0 { return false }
                sent += n
            }
            return true
        }
    }

    private func recvExact(fd: Int32, count: Int) -> Data? {
        var out = Data(count: count)
        var got = 0
        let ok = out.withUnsafeMutableBytes { ptr -> Bool in
            guard let base = ptr.baseAddress else { return false }
            while got < count {
                let n = Darwin.recv(fd, base.advanced(by: got), count - got, 0)
                if n <= 0 { return false }
                got += n
            }
            return true
        }
        return ok ? out : nil
    }

    private func queryVal(_ target: String, _ key: String) -> String {
        guard let q = target.firstIndex(of: "?") else { return "" }
        let qs = target[target.index(after: q)...]
        for pair in qs.split(separator: "&") {
            let kv = pair.split(separator: "=", maxSplits: 1)
            if kv.count == 2 && String(kv[0]) == key {
                return String(kv[1]).removingPercentEncoding ?? String(kv[1])
            }
        }
        return ""
    }

    private func jsonEscape(_ s: String) -> String {
        return s.replacingOccurrences(of: "\\", with: "\\\\")
            .replacingOccurrences(of: "\"", with: "\\\"")
            .replacingOccurrences(of: "\n", with: "\\n")
            .replacingOccurrences(of: "\r", with: "\\r")
    }
}
