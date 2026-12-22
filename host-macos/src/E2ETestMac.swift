import AVFoundation
import CoreMedia
import CoreVideo
import Darwin
import Foundation
import VideoToolbox

// Automated live-socket E2E test harness for macOS host (--e2e-test & invoked inside --self-test).
// Tests:
//   1. Live GET /xr_view?mode=push&headless=1 reverse stream (real VTCompressionSession H.264 + lang + stereo/mic sine PCM)
//   2. POST /api/xr_view/mixer (gain/offset/recording/record_path) & GET /api/xr_view/status
//   3. GET /api/xr_view/frame.jpg, GET /api/xr_view/stream.ts (0x47 sync), GET /api/xr_view/audio.wav (non-silent)
//   4. Live Desk2XRMcpServer (status, snapshot JPEG, non-silent audio_clip)
//   5. Reverse control line (STAT / IDR) & playable 2-track AVAssetWriter fMP4 (AVURLAsset)
//   6. Loopback Desk2XRHttpServer: GET /api/hello (recommended_codec) + dedicated GET /input encrypted KDE2 lane
func runE2eTest() -> Int32 {
    print("[e2e-test] Desk2XR macOS Host Live Socket E2E")

    // 1. Pre-encode real 320x240 H.264 Annex-B frames via VideoToolbox
    let vw = 320
    let vh = 240
    struct EncAu {
        let data: Data
        let isKey: Bool
    }
    var aus: [EncAu] = []
    let ausLock = NSLock()

    let encAttrs: [String: Any] = [
        kVTVideoEncoderSpecification_EnableHardwareAcceleratedVideoEncoder as String: true,
    ]
    var sessionOpt: VTCompressionSession?
    guard VTCompressionSessionCreate(
        allocator: kCFAllocatorDefault,
        width: Int32(vw),
        height: Int32(vh),
        codecType: kCMVideoCodecType_H264,
        encoderSpecification: encAttrs as CFDictionary,
        imageBufferAttributes: nil,
        compressedDataAllocator: nil,
        outputCallback: nil,
        refcon: nil,
        compressionSessionOut: &sessionOpt
    ) == noErr, let enc = sessionOpt else {
        fputs("FAIL [E2ELiveHarness]: VTCompressionSession H.264 create failed\n", stderr)
        return 1
    }
    VTSessionSetProperty(enc, key: kVTCompressionPropertyKey_RealTime, value: kCFBooleanTrue)
    VTSessionSetProperty(enc, key: kVTCompressionPropertyKey_AllowFrameReordering, value: kCFBooleanFalse)
    VTSessionSetProperty(enc, key: kVTCompressionPropertyKey_MaxKeyFrameInterval, value: 15 as CFNumber)
    VTSessionSetProperty(enc, key: kVTCompressionPropertyKey_AverageBitRate, value: 1_000_000 as CFNumber)
    VTCompressionSessionPrepareToEncodeFrames(enc)

    func avccSampleToAnnexB(_ sb: CMSampleBuffer, isKey: Bool) -> Data {
        var out = Data()
        let startCode: [UInt8] = [0, 0, 0, 1]
        if isKey, let fmt = CMSampleBufferGetFormatDescription(sb) {
            var psCount = 0
            var nalLen: Int32 = 0
            if CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fmt, parameterSetIndex: 0, parameterSetPointerOut: nil, parameterSetSizeOut: nil, parameterSetCountOut: &psCount, nalUnitHeaderLengthOut: &nalLen) == noErr {
                for idx in 0..<psCount {
                    var ptr: UnsafePointer<UInt8>?
                    var sz = 0
                    if CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fmt, parameterSetIndex: idx, parameterSetPointerOut: &ptr, parameterSetSizeOut: &sz, parameterSetCountOut: nil, nalUnitHeaderLengthOut: nil) == noErr,
                       let p = ptr, sz > 0 {
                        out.append(contentsOf: startCode)
                        out.append(p, count: sz)
                    }
                }
            }
        }
        guard let bb = CMSampleBufferGetDataBuffer(sb) else { return out }
        var totalLen = 0
        var dataPtrOpt: UnsafeMutablePointer<Int8>?
        guard CMBlockBufferGetDataPointer(bb, atOffset: 0, lengthAtOffsetOut: nil, totalLengthOut: &totalLen, dataPointerOut: &dataPtrOpt) == kCMBlockBufferNoErr,
              let dataPtr = dataPtrOpt else { return out }
        let raw = UnsafeRawPointer(dataPtr).assumingMemoryBound(to: UInt8.self)
        var off = 0
        while off + 4 <= totalLen {
            let nLen = (Int(raw[off]) << 24) | (Int(raw[off + 1]) << 16) | (Int(raw[off + 2]) << 8) | Int(raw[off + 3])
            off += 4
            guard nLen > 0 && off + nLen <= totalLen else { break }
            out.append(contentsOf: startCode)
            out.append(raw.advanced(by: off), count: nLen)
            off += nLen
        }
        return out
    }

    for i in 0..<45 {
        var pbOpt: CVPixelBuffer?
        let pbAttrs: [String: Any] = [
            kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA,
            kCVPixelBufferWidthKey as String: vw,
            kCVPixelBufferHeightKey as String: vh,
            kCVPixelBufferIOSurfacePropertiesKey as String: [:],
        ]
        guard CVPixelBufferCreate(kCFAllocatorDefault, vw, vh, kCVPixelFormatType_32BGRA, pbAttrs as CFDictionary, &pbOpt) == kCVReturnSuccess,
              let pb = pbOpt else { continue }
        CVPixelBufferLockBaseAddress(pb, [])
        if let base = CVPixelBufferGetBaseAddress(pb) {
            let stride = CVPixelBufferGetBytesPerRow(pb)
            for y in 0..<vh {
                let row = base.advanced(by: y * stride).assumingMemoryBound(to: UInt32.self)
                for x in 0..<vw {
                    row[x] = (y >= 40 && y < 200 && x >= 60 && x < 260) ? 0xFF28A0E8 : 0xFF102030
                }
            }
        }
        CVPixelBufferUnlockBaseAddress(pb, [])
        let pts = CMTime(value: Int64(i) * 33333, timescale: 1_000_000)
        let dur = CMTime(value: 33333, timescale: 1_000_000)
        let frameProps: CFDictionary? = (i % 15 == 0)
            ? ([kVTEncodeFrameOptionKey_ForceKeyFrame as String: true] as CFDictionary)
            : nil
        let sem = DispatchSemaphore(value: 0)
        VTCompressionSessionEncodeFrame(enc, imageBuffer: pb, presentationTimeStamp: pts, duration: dur, frameProperties: frameProps, infoFlagsOut: nil) { status, _, sbOpt in
            if status == noErr, let sb = sbOpt {
                var isKey = false
                if let arr = CMSampleBufferGetSampleAttachmentsArray(sb, createIfNecessary: false) as? [[CFString: Any]],
                   let d = arr.first {
                    let notSync = (d[kCMSampleAttachmentKey_NotSync] as? Bool) ?? false
                    isKey = !notSync
                } else {
                    isKey = true
                }
                let ab = avccSampleToAnnexB(sb, isKey: isKey)
                if !ab.isEmpty {
                    ausLock.lock()
                    aus.append(EncAu(data: ab, isKey: isKey))
                    ausLock.unlock()
                }
            }
            sem.signal()
        }
        _ = sem.wait(timeout: .now() + 2.0)
    }
    VTCompressionSessionCompleteFrames(enc, untilPresentationTimeStamp: .invalid)
    VTCompressionSessionInvalidate(enc)

    guard aus.count >= 4, aus[0].isKey else {
        fputs("FAIL [E2ELiveHarness]: insufficient VT H.264 AUs (\(aus.count))\n", stderr)
        return 1
    }

    // 2. Start loopback Desk2XRHttpServer (ephemeral port, no UDP Discovery bind collision) + XrMediaHubMac (ephemeral port)
    let hub = XrMediaHubMac.shared
    guard hub.startMediaHttpServer(preferredPort: 0, allowFallback: false) else {
        fputs("FAIL [E2ELiveHarness]: media hub bind failed\n", stderr)
        return 1
    }
    let mPort = hub.boundPort

    let httpSrv = Desk2XRHttpServer()
    guard httpSrv.start(preferredPort: 0, bindLoopbackOnly: true) else {
        hub.stopMediaHttpServer()
        fputs("FAIL [E2ELiveHarness]: loopback HTTP server bind failed\n", stderr)
        return 1
    }
    let hPort = httpSrv.tcpPort

    defer {
        httpSrv.stop()
        hub.stopMediaHttpServer()
    }

    func connectLoopback(port: UInt16, timeoutMs: Int = 2500) -> Int32 {
        let fd = Darwin.socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)
        guard fd >= 0 else { return -1 }
        var yes: Int32 = 1
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, socklen_t(MemoryLayout<Int32>.size))
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, socklen_t(MemoryLayout<Int32>.size))
        var tv = timeval(tv_sec: timeoutMs / 1000, tv_usec: Int32((timeoutMs % 1000) * 1000))
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))
        var addr = sockaddr_in()
        addr.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        addr.sin_family = sa_family_t(AF_INET)
        addr.sin_addr.s_addr = inet_addr("127.0.0.1")
        addr.sin_port = port.bigEndian
        let rc = withUnsafePointer(to: &addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                Darwin.connect(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
            }
        }
        if rc != 0 { Darwin.close(fd); return -1 }
        return fd
    }

    func sendAll(_ fd: Int32, _ data: Data) -> Bool {
        return data.withUnsafeBytes { ptr in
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

    func httpCall(port: UInt16, method: String, path: String, headers: [String: String] = [:], body: Data = Data(), contentType: String = "application/json", maxBody: Int = 512_000, timeoutMs: Int = 3000) -> (Int, [String: String], Data) {
        let fd = connectLoopback(port: port, timeoutMs: timeoutMs)
        guard fd >= 0 else { return (0, [:], Data()) }
        defer { Darwin.close(fd) }
        var req = "\(method) \(path) HTTP/1.1\r\nHost: 127.0.0.1:\(port)\r\n"
        for (k, v) in headers { req += "\(k): \(v)\r\n" }
        if !body.isEmpty {
            req += "Content-Type: \(contentType)\r\nContent-Length: \(body.count)\r\n"
        }
        req += "Connection: close\r\n\r\n"
        guard sendAll(fd, Data(req.utf8)), sendAll(fd, body) else { return (0, [:], Data()) }
        var raw = Data()
        var buf = [UInt8](repeating: 0, count: 4096)
        let sep = Data("\r\n\r\n".utf8)
        while raw.count < maxBody + 4096 {
            let n = Darwin.recv(fd, &buf, buf.count, 0)
            if n <= 0 { break }
            raw.append(buf, count: n)
            if let r = raw.range(of: sep) {
                let bLen = raw.count - r.upperBound
                if bLen >= maxBody { break }
            }
        }
        guard let r = raw.range(of: sep),
              let hdrStr = String(data: raw[..<r.lowerBound], encoding: .utf8) else { return (0, [:], Data()) }
        let lines = hdrStr.components(separatedBy: "\r\n")
        let code = lines.first?.split(separator: " ").dropFirst().first.flatMap { Int($0) } ?? 0
        var respHdrs: [String: String] = [:]
        for line in lines.dropFirst() {
            if let idx = line.firstIndex(of: ":") {
                respHdrs[line[..<idx].trimmingCharacters(in: .whitespaces).lowercased()] =
                    line[line.index(after: idx)...].trimmingCharacters(in: .whitespaces)
            }
        }
        return (code, respHdrs, Data(raw[r.upperBound...]))
    }

    // 3. Dedicated /input TCP lane + /api/info recommended_codec verification
    let testToken = ConfigStore.shared.registerEphemeralTestTokenForE2E()
    let (helloCode, _, helloBody) = httpCall(port: hPort, method: "GET", path: "/api/info", maxBody: 64)
    let helloStr = String(decoding: helloBody, as: UTF8.self)
    let expCodec = VideoStreamPipeline.supportsHevcMain10 ? "hevc10" : "hevc"
    let helloOk = (helloCode == 200 && helloStr.contains("\"recommended_codec\":\"\(expCodec)\""))

    let testSessKey: UInt64 = 0x2233445566778899
    let testTarget = UdpSessionTarget(
        key: testSessKey,
        authToken: testToken,
        bounds: CGRect(x: 0, y: 0, width: 1920, height: 1080),
        input: InputInjector(),
        v1Cipher: InputAesGcmCipher(authToken: testToken, nonceHex: ProtoV2.generateNonceHex()),
        v2Ciphers: nil
    )
    httpSrv.registerTestTarget(testTarget)
    let inFd = connectLoopback(port: hPort, timeoutMs: 2500)
    var inputLaneOk = false
    if inFd >= 0 {
        let keyHex = String(format: "%016llx", testSessKey)
        let inReq = "GET /input?key=\(keyHex) HTTP/1.1\r\n" +
            "Host: 127.0.0.1:\(hPort)\r\n" +
            "Authorization: Bearer \(testToken)\r\n" +
            "X-Desk2XR-Proto: 2\r\n" +
            "X-Desk2XR-Input-Enc: aes256gcm\r\n\r\n"
        _ = sendAll(inFd, Data(inReq.utf8))
        var inResp = Data()
        var b = [UInt8](repeating: 0, count: 512)
        let sep = Data("\r\n\r\n".utf8)
        while inResp.range(of: sep) == nil && inResp.count < 4096 {
            let n = Darwin.recv(inFd, &b, b.count, 0)
            if n <= 0 { break }
            inResp.append(b, count: n)
        }
        if let r = inResp.range(of: sep), let hs = String(data: inResp[..<r.lowerBound], encoding: .utf8) {
            var nonceHex = ""
            for l in hs.components(separatedBy: "\r\n") {
                if l.lowercased().hasPrefix("x-desk2xr-input-nonce:") {
                    nonceHex = String(l.dropFirst(22)).trimmingCharacters(in: .whitespaces)
                }
            }
            if hs.contains(" 200 ") && !nonceHex.isEmpty,
               let c2h = V2SessionCiphers(authToken: testToken, nonceHex: nonceHex, dir: ProtoV2.dirC2H),
               let ch = c2h.channel(ProtoV2.chanInput) {
                // Send encrypted KDE2 requestIdr-like noop (cmd=99 ignored safely by InputInjector)
                var plain12 = Data(repeating: 0, count: 12)
                plain12[0] = 99
                if let kde2 = ch.encryptKde2(type: 0, flags: 0, seq: 1, plain: plain12) {
                    inputLaneOk = sendAll(inFd, kde2)
                }
            }
        }
        usleep(40_000)
        Darwin.close(inFd)
    }
    testTarget.markDead()
    httpSrv.unregisterTestTarget(key: testSessKey)

    // 4. Connect synthetic Android XR /xr_view push client
    let pushFd = connectLoopback(port: hPort, timeoutMs: 3000)
    guard pushFd >= 0 else {
        fputs("FAIL [E2ELiveHarness]: push client connect failed\n", stderr)
        return 1
    }
    let pushReq = "GET /xr_view?mode=push&w=320&h=240&fps=30&lang=en&headless=1 HTTP/1.1\r\n" +
        "Host: 127.0.0.1:\(hPort)\r\n" +
        "Authorization: Bearer \(testToken)\r\n" +
        "X-Desk2XR-XrView-Client-Caps: audio1,stat1,idr1,lang1\r\n" +
        "Connection: keep-alive\r\n\r\n"
    _ = sendAll(pushFd, Data(pushReq.utf8))
    var pushResp = Data()
    var pb = [UInt8](repeating: 0, count: 512)
    let sep = Data("\r\n\r\n".utf8)
    while pushResp.range(of: sep) == nil && pushResp.count < 4096 {
        let n = Darwin.recv(pushFd, &pb, pb.count, 0)
        if n <= 0 { break }
        pushResp.append(pb, count: n)
    }
    let pushHdrStr = String(decoding: pushResp, as: UTF8.self).lowercased()
    guard pushHdrStr.contains(" 200 ") && pushHdrStr.contains("x-desk2xr-xrview-mode: push") && pushHdrStr.contains("audio1") else {
        Darwin.close(pushFd)
        fputs("FAIL [E2ELiveHarness]: bad /xr_view response headers\n", stderr)
        return 1
    }

    final class FlagBox: @unchecked Sendable {
        private let lock = NSLock()
        private var val = false
        func get() -> Bool { lock.lock(); defer { lock.unlock() }; return val }
        func set(_ v: Bool) { lock.lock(); val = v; lock.unlock() }
    }
    let clientDone = FlagBox()
    let gotCtrlLine = FlagBox()
    let rxSem = DispatchSemaphore(value: 0)
    DispatchQueue.global(qos: .utility).async {
        var acc = ""
        var rb = [UInt8](repeating: 0, count: 256)
        while !clientDone.get() {
            var pfd = pollfd(fd: pushFd, events: Int16(POLLIN), revents: 0)
            if Darwin.poll(&pfd, 1, 100) > 0 {
                let n = Darwin.recv(pushFd, &rb, rb.count, 0)
                if n <= 0 { break }
                acc += String(decoding: rb.prefix(n), as: UTF8.self)
                if acc.contains("STAT") || acc.contains("IDR") {
                    gotCtrlLine.set(true)
                }
            }
        }
        rxSem.signal()
    }

    let txLock = NSLock()
    func sendKdv1(flags: UInt16, w: UInt16, h: UInt16, reserved: UInt16, ptsUs: UInt64, payload: Data) {
        var hdr = Data(capacity: 24)
        var m = UInt32(0x4B445631).littleEndian
        var fl = flags.littleEndian
        var wl = w.littleEndian
        var hl = h.littleEndian
        var rl = reserved.littleEndian
        var pt = ptsUs.littleEndian
        var pl = UInt32(payload.count).littleEndian
        withUnsafeBytes(of: &m) { hdr.append(contentsOf: $0) }
        withUnsafeBytes(of: &fl) { hdr.append(contentsOf: $0) }
        withUnsafeBytes(of: &wl) { hdr.append(contentsOf: $0) }
        withUnsafeBytes(of: &hl) { hdr.append(contentsOf: $0) }
        withUnsafeBytes(of: &rl) { hdr.append(contentsOf: $0) }
        withUnsafeBytes(of: &pt) { hdr.append(contentsOf: $0) }
        withUnsafeBytes(of: &pl) { hdr.append(contentsOf: $0) }
        txLock.lock()
        _ = sendAll(pushFd, hdr)
        if !payload.isEmpty { _ = sendAll(pushFd, payload) }
        txLock.unlock()
    }

    sendKdv1(flags: 0x0800, w: 0, h: 0, reserved: 0, ptsUs: 0, payload: Data("ja".utf8))

    let pumpStop = FlagBox()
    let pumpSem = DispatchSemaphore(value: 0)
    DispatchQueue.global(qos: .userInitiated).async {
        var ptsUs: UInt64 = 100_000
        var auIdx = 0
        var audioPos: UInt64 = 0
        var tick = 0
        let twoPi = 6.283185307179586
        while !pumpStop.get() {
            var appStereo = Data(capacity: 960 * 4)
            var micMono = Data(capacity: 960 * 2)
            for i in 0..<960 {
                let t = Double(audioPos + UInt64(i)) / 48000.0
                var sa = Int16(10000.0 * sin(twoPi * 440.0 * t)).littleEndian
                var sm = Int16(6000.0 * sin(twoPi * 880.0 * t)).littleEndian
                withUnsafeBytes(of: &sa) { appStereo.append(contentsOf: $0); appStereo.append(contentsOf: $0) }
                withUnsafeBytes(of: &sm) { micMono.append(contentsOf: $0) }
            }
            audioPos += 960
            sendKdv1(flags: 0x0400, w: 48000, h: 2, reserved: 0x0001, ptsUs: ptsUs, payload: appStereo)
            sendKdv1(flags: 0x0400, w: 48000, h: 1, reserved: 0x0002, ptsUs: ptsUs, payload: micMono)
            if tick % 2 == 0 {
                let au = aus[auIdx % aus.count]
                sendKdv1(flags: au.isKey ? 0x0001 : 0x0000, w: UInt16(vw), h: UInt16(vh), reserved: 0, ptsUs: ptsUs, payload: au.data)
                auIdx += 1
            }
            ptsUs += 20_000
            tick += 1
            usleep(18_000)
        }
        pumpSem.signal()
    }

    usleep(350_000)
    let (c415, _, _) = httpCall(port: mPort, method: "POST", path: "/api/xr_view/mixer", body: Data("vol_aura_app=50".utf8), contentType: "text/plain", maxBody: 64)
    let mixPayload = "{\"vol_aura_app\":125,\"vol_aura_mic\":85,\"av_offset_ms\":20,\"recording\":true}"
    let (cMix, _, _) = httpCall(port: mPort, method: "POST", path: "/api/xr_view/mixer", body: Data(mixPayload.utf8), maxBody: 64)
    let (cStat, _, bStat) = httpCall(port: mPort, method: "GET", path: "/api/xr_view/status", maxBody: 64)
    let sStat = String(decoding: bStat, as: UTF8.self)
    let mixOk = (c415 == 415 && cMix == 200 && cStat == 200 &&
        sStat.contains("\"active\":true") &&
        sStat.contains("\"ui_lang\":\"ja\"") &&
        sStat.contains("\"vol_aura_app\":125") &&
        sStat.contains("\"vol_aura_mic\":85") &&
        sStat.contains("\"recording\":true"))

    var jpgRes: (Int, [String: String], Data) = (0, [:], Data())
    for _ in 0..<6 {
        jpgRes = httpCall(port: mPort, method: "GET", path: "/api/xr_view/frame.jpg?max_edge=320&quality=80", maxBody: 500_000, timeoutMs: 2000)
        if jpgRes.0 == 200 && jpgRes.2.count > 400 && jpgRes.2.first == 0xFF && jpgRes.2[jpgRes.2.startIndex + 1] == 0xD8 && jpgRes.2.last == 0xD9 {
            break
        }
        usleep(150_000)
    }
    let jpgOk = (jpgRes.0 == 200 && jpgRes.2.count > 400 && jpgRes.2.first == 0xFF && jpgRes.2.last == 0xD9)

    let (cTs, _, bTs) = httpCall(port: mPort, method: "GET", path: "/api/xr_view/stream.ts", maxBody: 564, timeoutMs: 3000)
    let tsBytes = [UInt8](bTs)
    let tsOk = (cTs == 200 && tsBytes.count >= 564 && tsBytes[0] == 0x47 && tsBytes[188] == 0x47 && tsBytes[376] == 0x47)

    let (cWav, _, bWav) = httpCall(port: mPort, method: "GET", path: "/api/xr_view/audio.wav?rate=16000", maxBody: 3244, timeoutMs: 3000)
    var maxAbsPcm = 0
    if cWav == 200 && bWav.count >= 3244 {
        bWav.dropFirst(44).withUnsafeBytes { raw in
            let p = raw.bindMemory(to: Int16.self)
            for i in 0..<p.count {
                let v = abs(Int(Int16(littleEndian: p[i])))
                if v > maxAbsPcm { maxAbsPcm = v }
            }
        }
    }
    let wavOk = (cWav == 200 && bWav.count >= 3244 && maxAbsPcm > 1000)

    let mcp = Desk2XRMcpServer(version: DESK2XR_HOST_VERSION, preferredPort: mPort)
    let mStat = mcp.handleMessage("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"desk2xr_xr_view_status\",\"arguments\":{}}}")
    let mSnap = mcp.handleMessage("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"desk2xr_xr_view_snapshot\",\"arguments\":{\"max_edge\":320,\"quality\":80}}}")
    let mAud = mcp.handleMessage("{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"desk2xr_xr_view_audio_clip\",\"arguments\":{\"duration_ms\":500,\"sample_rate\":16000}}}")
    var mcpRms = -120.0
    var mcpStatActive = false
    if let d = mStat.data(using: .utf8),
       let o = try? JSONSerialization.jsonObject(with: d) as? [String: Any],
       let r = o["result"] as? [String: Any],
       let c = r["content"] as? [[String: Any]],
       let t = c.first?["text"] as? String,
       let td = t.data(using: .utf8),
       let st = try? JSONSerialization.jsonObject(with: td) as? [String: Any] {
        mcpStatActive = (st["active"] as? Bool) == true
    }
    if let r = mAud.range(of: "rms_dbfs") {
        let tail = String(mAud[r.upperBound...])
        if let col = tail.firstIndex(of: ":") {
            let numStr = tail[tail.index(after: col)...].prefix { $0 == "-" || $0 == "." || $0.isNumber || $0 == " " }.trimmingCharacters(in: .whitespaces)
            mcpRms = Double(numStr) ?? -120.0
        }
    }
    let mcpSnapOk: Bool = {
        guard let d = mSnap.data(using: .utf8),
              let o = try? JSONSerialization.jsonObject(with: d) as? [String: Any],
              let r = o["result"] as? [String: Any],
              (r["isError"] as? Bool) != true,
              let c = r["content"] as? [[String: Any]] else { return false }
        return c.contains { ($0["type"] as? String) == "image" && ($0["mimeType"] as? String) == "image/jpeg" }
    }()
    let mcpAudOk: Bool = {
        guard let d = mAud.data(using: .utf8),
              let o = try? JSONSerialization.jsonObject(with: d) as? [String: Any],
              let r = o["result"] as? [String: Any],
              (r["isError"] as? Bool) != true,
              let c = r["content"] as? [[String: Any]] else { return false }
        for item in c {
            if (item["type"] as? String) == "text",
               let t = item["text"] as? String,
               let td = t.data(using: .utf8),
               let st = try? JSONSerialization.jsonObject(with: td) as? [String: Any],
               let wp = st["wav_path"] as? String {
                try? FileManager.default.removeItem(atPath: wp)
            }
        }
        return c.contains { ($0["type"] as? String) == "audio" }
    }()
    let mcpOk = mcpStatActive && mcpSnapOk && mcpAudOk && mcpRms > -45.0

    // Let recording capture >= 1s with keyframes + audio before stopping
    usleep(850_000)
    _ = httpCall(port: mPort, method: "POST", path: "/api/xr_view/mixer", body: Data("{\"recording\":false}".utf8), maxBody: 64)
    let (_, _, bEndStat) = httpCall(port: mPort, method: "GET", path: "/api/xr_view/status", maxBody: 64)
    let mp4Path: String = {
        guard let st = try? JSONSerialization.jsonObject(with: bEndStat) as? [String: Any],
              let p = st["last_saved_path"] as? String else { return "" }
        return p
    }()
    pumpStop.set(true)
    _ = pumpSem.wait(timeout: .now() + 2.0)
    sendKdv1(flags: 0x0010, w: 0, h: 0, reserved: 0, ptsUs: 0, payload: Data())
    clientDone.set(true)
    Darwin.shutdown(pushFd, SHUT_RDWR)
    Darwin.close(pushFd)
    _ = rxSem.wait(timeout: .now() + 2.0)

    let mp4Url = URL(fileURLWithPath: mp4Path)
    let mp4Data = mp4Path.isEmpty ? Data() : ((try? Data(contentsOf: mp4Url)) ?? Data())
    var mp4Ok = false
    if !mp4Path.isEmpty && mp4Data.count > 1024 &&
       mp4Data.range(of: Data("ftyp".utf8)) != nil &&
       mp4Data.range(of: Data("moov".utf8)) != nil {
        let asset = AVURLAsset(url: mp4Url)
        let tSem = DispatchSemaphore(value: 0)
        var vc = 0
        var ac = 0
        Task {
            vc = ((try? await asset.loadTracks(withMediaType: .video)) ?? []).count
            ac = ((try? await asset.loadTracks(withMediaType: .audio)) ?? []).count
            tSem.signal()
        }
        _ = tSem.wait(timeout: .now() + 5.0)
        mp4Ok = (vc >= 1 && ac >= 1)
    }
    if !mp4Path.isEmpty { try? FileManager.default.removeItem(at: mp4Url) }
    ConfigStore.shared.removeEphemeralTestTokenForE2E(testToken)

    let ctrlOk = gotCtrlLine.get()
    guard helloOk && inputLaneOk && mixOk && jpgOk && tsOk && wavOk && mcpOk && mp4Ok && ctrlOk else {
        fputs("FAIL [E2ELiveHarness]: info=\(helloOk) input=\(inputLaneOk) mix=\(mixOk) jpg=\(jpgOk)(\(jpgRes.2.count)) ts=\(tsOk)(\(tsBytes.count)) wav=\(wavOk)(peak=\(maxAbsPcm)) mcp=\(mcpOk)[s=\(mcpStatActive) i=\(mcpSnapOk) a=\(mcpAudOk)](rms=\(mcpRms)) mp4=\(mp4Ok)(\(mp4Data.count)) ctrl=\(ctrlOk)\n", stderr)
        return 1
    }

    print("PASS [E2ELiveHarness]: /api/info(\(expCodec)), /input(KDE2), /xr_view push, POST /mixer, JPEG(\(jpgRes.2.count)B), MPEG-TS, WAV(peak=\(maxAbsPcm)), live MCP(rms=\(String(format: "%.1f", mcpRms))dBFS), reverse STAT/IDR, and 2-track fMP4(\(mp4Data.count)B) verified")
    return 0
}
